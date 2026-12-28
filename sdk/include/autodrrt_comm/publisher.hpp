#ifndef AUTODRRT_COMM_PUBLISHER_HPP_
#define AUTODRRT_COMM_PUBLISHER_HPP_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <utility>

#include "autodrrt_comm/export.hpp"
#include "autodrrt_comm/options.hpp"

namespace autodrrt_comm {

namespace internal {
struct PublisherAccess;
}

namespace detail {

class AUTODRRT_API PublisherHandle {
 public:
  using DestroyFn = void (*)(void*) noexcept;

  static std::shared_ptr<PublisherHandle> Create(
      const std::string& topic_name, const Options& options);

  ~PublisherHandle();
  PublisherHandle(const PublisherHandle&) = delete;
  PublisherHandle& operator=(const PublisherHandle&) = delete;

  bool BorrowRaw(size_t obj_size, size_t obj_align, void** out_obj,
                 uint64_t* out_block_index, uint64_t* out_seq);
  void AbortBorrow(uint64_t block_index, bool constructor_failed) noexcept;
  void DiscardLoan(uint64_t block_index, uint64_t seq, void* obj,
                   DestroyFn destroy_fn) noexcept;
  [[noreturn]] void RejectInvalidPublish(bool empty_loan);
  uint64_t PublishRaw(uint64_t block_index, uint64_t seq, void* obj,
                      DestroyFn destroy_fn, bool* out_consumed);

  uint64_t BlockNum() const noexcept;
  uint64_t BlockSize() const noexcept;
  uint64_t DropCount() const noexcept;
  const std::string& TopicName() const noexcept;

 private:
  struct Impl;
  explicit PublisherHandle(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;

  friend struct ::autodrrt_comm::internal::PublisherAccess;
};

}  // namespace detail

// RAII handle of a borrowed shared-memory message. Dropping without publishing
// destroys the message and releases the block back to the pool.
template <typename MessageT>
class LoanedMessage {
 public:
  LoanedMessage() = default;
  LoanedMessage(MessageT* msg, std::shared_ptr<detail::PublisherHandle> handle,
                uint64_t block_index, uint64_t seq)
      : msg_(msg),
        handle_(std::move(handle)),
        block_index_(block_index),
        seq_(seq),
        valid_(true) {}

  LoanedMessage(LoanedMessage&& other) noexcept { *this = std::move(other); }

  LoanedMessage& operator=(LoanedMessage&& other) noexcept {
    if (this != &other) {
      Release();
      msg_ = other.msg_;
      handle_ = std::move(other.handle_);
      block_index_ = other.block_index_;
      seq_ = other.seq_;
      valid_ = other.valid_;
      other.valid_ = false;
      other.msg_ = nullptr;
    }
    return *this;
  }

  LoanedMessage(const LoanedMessage&) = delete;
  LoanedMessage& operator=(const LoanedMessage&) = delete;

  ~LoanedMessage() { Release(); }

  MessageT* get() const { return msg_; }
  MessageT* operator->() const { return msg_; }
  MessageT& operator*() const { return *msg_; }
  explicit operator bool() const { return valid_; }

  uint64_t seq() const { return seq_; }

  void Release() {
    if (valid_ && msg_) {
      if (handle_) {
        handle_->DiscardLoan(block_index_, seq_, msg_, &DestroyObject);
      } else {
        DestroyObject(msg_);
      }
    }
    valid_ = false;
    msg_ = nullptr;
  }

  void MarkPublished() {
    valid_ = false;
    msg_ = nullptr;
  }

 private:
  static void DestroyObject(void* ptr) noexcept {
    static_cast<MessageT*>(ptr)->~MessageT();
  }

  MessageT* msg_{nullptr};
  std::shared_ptr<detail::PublisherHandle> handle_;
  uint64_t block_index_{0};
  uint64_t seq_{0};
  bool valid_{false};

  template <typename T>
  friend class Publisher;
};

// Zero-copy shared-memory publisher.
//
//   auto pub = create_publisher<sensor_msgs::msg::Image>("/camera", opts);
//   auto loan = pub->borrow_loaned_message();
//   if (loan) {
//     loan->data.resize(n);
//     pub->publish(std::move(loan));
//   }
template <typename MessageT>
class Publisher {
 public:
  static std::shared_ptr<Publisher> Create(const std::string& topic_name,
                                           const Options& options = Options()) {
    autodrrt_comm_sdk_init();
    auto handle = detail::PublisherHandle::Create(topic_name, options);
    return std::shared_ptr<Publisher>(new Publisher(std::move(handle)));
  }

  ~Publisher() = default;
  Publisher(const Publisher&) = delete;
  Publisher& operator=(const Publisher&) = delete;

  LoanedMessage<MessageT> borrow_loaned_message() {
    void* obj = nullptr;
    uint64_t index = 0;
    uint64_t seq = 0;
    if (!handle_->BorrowRaw(sizeof(MessageT), alignof(MessageT), &obj, &index,
                            &seq)) {
      return LoanedMessage<MessageT>();
    }
    MessageT* msg = nullptr;
    try {
      msg = new (obj) MessageT();
    } catch (...) {
      handle_->AbortBorrow(index, true);
      throw;
    }
    return LoanedMessage<MessageT>(msg, handle_, index, seq);
  }

  uint64_t publish(LoanedMessage<MessageT>&& loan) {
    if (!loan.valid_ || !loan.msg_) {
      handle_->RejectInvalidPublish(true);
    }
    if (loan.handle_ != handle_) {
      handle_->RejectInvalidPublish(false);
    }
    bool consumed = false;
    try {
      const uint64_t seq = handle_->PublishRaw(
          loan.block_index_, loan.seq_, loan.msg_, &DestroyObject, &consumed);
      loan.MarkPublished();
      return seq;
    } catch (...) {
      if (consumed) {
        loan.MarkPublished();
      }
      throw;
    }
  }

  uint64_t BlockNum() const noexcept { return handle_->BlockNum(); }
  uint64_t BlockSize() const noexcept { return handle_->BlockSize(); }
  uint64_t DropCount() const noexcept { return handle_->DropCount(); }
  const std::string& TopicName() const noexcept { return handle_->TopicName(); }

 private:
  static void DestroyObject(void* ptr) noexcept {
    static_cast<MessageT*>(ptr)->~MessageT();
  }

  explicit Publisher(std::shared_ptr<detail::PublisherHandle> handle)
      : handle_(std::move(handle)) {}

  std::shared_ptr<detail::PublisherHandle> handle_;

  friend struct ::autodrrt_comm::internal::PublisherAccess;
};

template <typename MessageT>
std::shared_ptr<Publisher<MessageT>> create_publisher(
    const std::string& topic_name, const Options& options = Options()) {
  return Publisher<MessageT>::Create(topic_name, options);
}

}  // namespace autodrrt_comm

#endif  // AUTODRRT_COMM_PUBLISHER_HPP_
