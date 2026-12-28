#ifndef AUTODRRT_COMM_SUBSCRIPTION_HPP_
#define AUTODRRT_COMM_SUBSCRIPTION_HPP_

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "autodrrt_comm/export.hpp"
#include "autodrrt_comm/ipc_ptr.hpp"
#include "autodrrt_comm/options.hpp"

namespace autodrrt_comm {

namespace detail {

class AUTODRRT_API SubscriptionHandle {
 public:
  using RawCallback =
      std::function<void(const void* msg_ptr, std::shared_ptr<void> hold)>;

  static std::shared_ptr<SubscriptionHandle> Create(
      const std::string& topic_name, RawCallback callback,
      const Options& options);

  ~SubscriptionHandle();
  SubscriptionHandle(const SubscriptionHandle&) = delete;
  SubscriptionHandle& operator=(const SubscriptionHandle&) = delete;

  int32_t SubId() const noexcept;
  uint64_t MessageCount() const noexcept;

 private:
  struct Impl;
  explicit SubscriptionHandle(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

}  // namespace detail

// Zero-copy shared-memory subscription.
// Callbacks receive ipc_shared_ptr<const MessageT> pointing directly into
// shared memory; the block remains protected while any copy stays alive.
template <typename MessageT>
class Subscription {
 public:
  using Callback = std::function<void(const ipc_shared_ptr<const MessageT>&)>;

  static std::shared_ptr<Subscription> Create(
      const std::string& topic_name, Callback callback,
      const Options& options = Options()) {
    auto cb = std::make_shared<Callback>(std::move(callback));
    auto raw_cb = [cb](const void* msg_ptr, std::shared_ptr<void> hold) {
      ipc_shared_ptr<const MessageT> shared(
          std::move(hold), static_cast<const MessageT*>(msg_ptr));
      (*cb)(shared);
    };
    auto handle = detail::SubscriptionHandle::Create(
        topic_name, std::move(raw_cb), options);
    return std::shared_ptr<Subscription>(new Subscription(std::move(handle)));
  }

  ~Subscription() = default;
  Subscription(const Subscription&) = delete;
  Subscription& operator=(const Subscription&) = delete;

  int32_t SubId() const noexcept { return handle_->SubId(); }
  uint64_t MessageCount() const noexcept { return handle_->MessageCount(); }

 private:
  explicit Subscription(std::shared_ptr<detail::SubscriptionHandle> handle)
      : handle_(std::move(handle)) {}

  std::shared_ptr<detail::SubscriptionHandle> handle_;
};

template <typename MessageT>
std::shared_ptr<Subscription<MessageT>> create_subscription(
    const std::string& topic_name,
    typename Subscription<MessageT>::Callback callback,
    const Options& options = Options()) {
  return Subscription<MessageT>::Create(topic_name, std::move(callback),
                                        options);
}

}  // namespace autodrrt_comm

#endif  // AUTODRRT_COMM_SUBSCRIPTION_HPP_
