#ifndef AUTODRRT_COMM_RCLCPP_BRIDGE_HPP_
#define AUTODRRT_COMM_RCLCPP_BRIDGE_HPP_

// Route-A rclcpp executor integration (P3).
//
// Today every autodrrt_comm::Subscription spawns its own dispatch thread and
// invokes the user callback there. That means the callback runs *outside* the
// rclcpp executor: no callback-group semantics, no executor priorities /
// affinities, no ros2_tracing visibility, and touching rclcpp APIs (timers,
// publishers, parameters...) from the callback requires manual locking.
//
// This header adds a forwarding bridge. The autodrrt dispatch thread keeps
// doing the O(1) work (poll mqueue, validate seq, take the read hold) and
// just ENQUEUES the ipc_shared_ptr into a bounded thread-safe queue. A small
// rclcpp wall timer drains the queue on the executor's own thread and calls
// the user callback there.
//
// Properties:
//   * payload stays zero-copy end to end — the queue moves only the
//     ipc_shared_ptr (a handle); not a single byte of the message body is
//     copied;
//   * one extra scheduling hop: nominal queue-drain interval = drain_period
//     (default 1 ms); executor load and callback duration can delay it further;
//   * back-pressure: a positive max_pending caps the queue and drops old
//     queued handles. Queued/in-flight/external read holds can still exhaust
//     the arena; DROP_OLDEST cannot overwrite active readers;
//   * the user callback now runs under full rclcpp rules: it may publish,
//     set parameters, call services, and it is visible to ros2_tracing and
//     to executor-side scheduling options.
//
// NOTE: deliberately NOT included from autodrrt_comm/autodrrt_comm.hpp so
// that rclcpp stays an optional dependency of pure-core consumers. Include
// this header explicitly in bridge nodes.
//
// LIFECYCLE RULE: destroy the BridgeSubscription BEFORE rclcpp::shutdown().
// It owns an rclcpp wall timer; destroying a TimerBase after the context is
// down is undefined (we hit a real segfault from a static-lifetime bridge
// that was destroyed at exit, after shutdown). Locals + explicit reset()
// before shutdown is the safe pattern; see samples/ros_bridge_listener.cpp.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include "rclcpp/rclcpp.hpp"

#include "autodrrt_comm/ipc_ptr.hpp"
#include "autodrrt_comm/publisher.hpp"   // Options
#include "autodrrt_comm/subscription.hpp"

namespace autodrrt_comm {
namespace rclcpp_bridge {

template <typename MessageT>
class BridgeSubscription
    : public std::enable_shared_from_this<BridgeSubscription<MessageT>> {
 public:
  using IpcCallback =
      std::function<void(const ipc_shared_ptr<const MessageT>&)>;

  struct Config {
    // Geometry / QoS-lite of the underlying arena subscription.
    autodrrt_comm::Options arena;
    // Soft cap of undrained messages. Read holds pin their blocks, so the
    // entries can also be replayed handles; this cap only bounds
    // the deque. 0 = unbounded.
    size_t max_pending = 64;
    // Wall-timer period with which the executor drains the queue. Added
    // latency also depends on executor scheduling and callbacks.
    std::chrono::milliseconds drain_period{1};
  };

  static std::shared_ptr<BridgeSubscription> Create(
      ::rclcpp::Node::SharedPtr node, const std::string& topic_name,
      IpcCallback callback, const Config& config = Config()) {
    if (!node) {
      throw PublishError("rclcpp_bridge: null node");
    }
    auto bs = std::shared_ptr<BridgeSubscription>(
        new BridgeSubscription(std::move(node), std::move(callback), config));
    // Weak self in both closures: the bridge may be destroyed while timers
    // and the arena dispatch thread are still alive.
    std::weak_ptr<BridgeSubscription> weak = bs;
    bs->arena_sub_ = autodrrt_comm::create_subscription<MessageT>(
        topic_name,
        [weak](const ipc_shared_ptr<const MessageT>& msg) {
          if (auto p = weak.lock()) {
            p->Enqueue(msg);
          }
        },
        config.arena);
    bs->timer_ = bs->node_->create_wall_timer(bs->drain_period_, [weak] {
      if (auto p = weak.lock()) {
        p->Drain();
      }
    });
    return bs;
  }

  BridgeSubscription(const BridgeSubscription&) = delete;
  BridgeSubscription& operator=(const BridgeSubscription&) = delete;
  ~BridgeSubscription() = default;

  uint64_t EnqueuedCount() const { return enqueued_.load(); }
  uint64_t DeliveredCount() const { return delivered_.load(); }
  // Messages discarded because the executor fell behind the soft cap.
  uint64_t DroppedCount() const { return dropped_.load(); }
  size_t PendingCount() const {
    std::lock_guard<std::mutex> lk(m_);
    return q_.size();
  }
  // Deepest backlog seen so far (tuning hint for drain_period).
  uint64_t PeakPending() const { return peak_pending_.load(); }

 private:
  BridgeSubscription(::rclcpp::Node::SharedPtr node, IpcCallback callback,
                     Config config)
      : node_(std::move(node)),
        cb_(std::move(callback)),
        max_pending_(config.max_pending),
        drain_period_(config.drain_period) {}

  // Arena-side callback: the O(1) hot path on the autodrrt dispatch thread.
  // Never call rclcpp APIs here.
  void Enqueue(const ipc_shared_ptr<const MessageT>& msg) {
    std::lock_guard<std::mutex> lk(m_);
    if (max_pending_ > 0 && q_.size() >= max_pending_) {
      q_.pop_front();  // drop oldest; its read hold frees with the handle
      dropped_.fetch_add(1);
    }
    q_.push_back(msg);
    enqueued_.fetch_add(1);
    if (q_.size() > peak_pending_.load()) {
      peak_pending_.store(q_.size());
    }
  }

  // Executor-side drain via wall timer. The user callback runs WITHOUT the
  // queue lock so rclcpp API calls inside it are safe.
  void Drain() {
    for (;;) {
      ipc_shared_ptr<const MessageT> msg;
      {
        std::lock_guard<std::mutex> lk(m_);
        if (q_.empty()) {
          return;
        }
        msg = std::move(q_.front());
        q_.pop_front();
      }
      cb_(msg);
      delivered_.fetch_add(1);
    }
  }

  ::rclcpp::Node::SharedPtr node_;
  std::shared_ptr<autodrrt_comm::Subscription<MessageT>> arena_sub_;
  IpcCallback cb_;
  size_t max_pending_;
  std::chrono::milliseconds drain_period_;
  ::rclcpp::TimerBase::SharedPtr timer_;

  mutable std::mutex m_;
  std::deque<ipc_shared_ptr<const MessageT>> q_;
  std::atomic<uint64_t> enqueued_{0};
  std::atomic<uint64_t> delivered_{0};
  std::atomic<uint64_t> dropped_{0};
  std::atomic<uint64_t> peak_pending_{0};
};

template <typename MessageT>
std::shared_ptr<BridgeSubscription<MessageT>> create_bridge_subscription(
    ::rclcpp::Node::SharedPtr node, const std::string& topic_name,
    typename BridgeSubscription<MessageT>::IpcCallback callback,
    const typename BridgeSubscription<MessageT>::Config& config =
        typename BridgeSubscription<MessageT>::Config()) {
  return BridgeSubscription<MessageT>::Create(std::move(node), topic_name,
                                              std::move(callback), config);
}

}  // namespace rclcpp_bridge
}  // namespace autodrrt_comm

#endif  // AUTODRRT_COMM_RCLCPP_BRIDGE_HPP_
