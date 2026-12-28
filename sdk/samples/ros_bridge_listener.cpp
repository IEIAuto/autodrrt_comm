// P3 Route-A demo: listen on an autodrrt_comm zero-copy topic THROUGH the
// rclcpp executor bridge. The callback runs on the rclcpp executor thread,
// so it can freely use the full rclcpp API — here it even republishes.
//
//   ros2 run autodrrt_comm ros_bridge_listener [topic] [drain_us] [-v]
//
// Pair with:  ros2 run autodrrt_comm ros_talker 2048 100 10
//
// Watch that the callback now lives inside the rclcpp executor by tracing
// (ros2_tracing) or simply by the "[bridge] callback on executor thread
// <id>" messages, and by observing rclcpp publisher created *inside* the
// message callback without any locking.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

#include "rclcpp/rclcpp.hpp"
#include "std_msgs/msg/float64_multi_array.hpp"

#include "autodrrt_comm/rclcpp_bridge.hpp"

int main(int argc, char** argv) {
  rclcpp::init(argc, argv);

  std::string topic = argc > 1 ? argv[1] : "/autodrrt_comm/chatter";
  uint64_t drain_us = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1000;
  bool verbose = argc > 3 && std::string(argv[3]) == "-v";

  auto node = std::make_shared<rclcpp::Node>("ros_bridge_listener");

  // A normal rclcpp publisher we will use FROM INSIDE the bridge callback —
  // something that requires executor-context safety to do correctly.
  auto echo_pub = node->create_publisher<std_msgs::msg::Float64MultiArray>(
      "/autodrrt_comm/bridge_echo", 10);

  std::atomic<uint64_t> received{0};
  std::atomic<uint64_t> latency_sum_us{0};
  std::atomic<uint64_t> latency_max_us{0};

  typename autodrrt_comm::rclcpp_bridge::BridgeSubscription<
      std_msgs::msg::Float64MultiArray>::Config cfg;
  cfg.arena.block_num = 8;
  cfg.arena.block_size = 64 << 20;  // listener adopts actual geometry anyway
  cfg.drain_period = std::chrono::milliseconds(drain_us / 1000);
  auto bridge = autodrrt_comm::rclcpp_bridge::create_bridge_subscription<
      std_msgs::msg::Float64MultiArray>(
      node, topic,
      [&](const autodrrt_comm::ipc_shared_ptr<
          const std_msgs::msg::Float64MultiArray>& msg) {
        const uint64_t rx =
            static_cast<uint64_t>(std::chrono::steady_clock::now()
                                      .time_since_epoch()
                                      .count());
        const double latency_us =
            (static_cast<double>(rx) - msg->data[0]) / 1000.0;
        uint64_t n = received.fetch_add(1) + 1;
        latency_sum_us.fetch_add(static_cast<uint64_t>(latency_us));
        uint64_t prev = latency_max_us.load();
        while (static_cast<uint64_t>(latency_us) > prev &&
               !latency_max_us.compare_exchange_weak(
                   prev, static_cast<uint64_t>(latency_us))) {
        }

        // Full rclcpp API is legal here: we are on the executor thread.
        auto echo = std_msgs::msg::Float64MultiArray();
        echo.data = {msg->data[1], latency_us};
        echo_pub->publish(echo);

        if (verbose || n <= 5 || n % 50 == 0) {
          auto tid = std::hash<std::thread::id>{}(std::this_thread::get_id());
          RCLCPP_INFO(node->get_logger(),
                      "#%llu size=%zu latency=%.1f us "
                      "(callback on executor thread %zu, echo re-published)",
                      static_cast<unsigned long long>(n), msg->data.size(),
                      latency_us, static_cast<size_t>(tid & 0xffff));
        }
      },
      cfg);

  // Heartbeat to prove the same executor also schedules ordinary timers.
  auto hb = node->create_wall_timer(std::chrono::seconds(1), [&] {
    auto tid = std::hash<std::thread::id>{}(std::this_thread::get_id());
    RCLCPP_INFO(node->get_logger(),
                "executor alive (thread %zu): received=%llu enqueued=%llu "
                "delivered=%llu dropped=%llu peak_pending=%llu",
                static_cast<size_t>(tid & 0xffff),
                static_cast<unsigned long long>(received.load()),
                static_cast<unsigned long long>(bridge->EnqueuedCount()),
                static_cast<unsigned long long>(bridge->DeliveredCount()),
                static_cast<unsigned long long>(bridge->DroppedCount()),
                static_cast<unsigned long long>(bridge->PeakPending()));
  });
  (void)hb;

  RCLCPP_INFO(node->get_logger(),
              "bridge listener up: %s (drain=%llums) -> echo on "
              "/autodrrt_comm/bridge_echo",
              topic.c_str(), static_cast<unsigned long long>(drain_us / 1000));
  rclcpp::spin(node);

  const uint64_t n = received.load();
  const uint64_t delivered = bridge->DeliveredCount();
  const uint64_t dropped = bridge->DroppedCount();
  const double avg = n ? latency_sum_us.load() / static_cast<double>(n) : 0.0;
  const uint64_t max_us = latency_max_us.load();

  // Lifecycle rule: destroy rclcpp objects (timer first) BEFORE
  // rclcpp::shutdown(). Destroying TimerBase after the context is down is
  // what crashed the earlier static-lifetime version.
  hb.reset();
  bridge.reset();

  std::printf(
      "bridge listener: received=%llu delivered=%llu dropped=%llu "
      "avg=%.1f us max=%llu us\n",
      static_cast<unsigned long long>(n),
      static_cast<unsigned long long>(delivered),
      static_cast<unsigned long long>(dropped), avg,
      static_cast<unsigned long long>(max_us));
  rclcpp::shutdown();
  return 0;
}
