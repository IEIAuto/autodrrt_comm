#ifndef AUTODRRT_COMM_OPTIONS_HPP_
#define AUTODRRT_COMM_OPTIONS_HPP_

#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>

#include "autodrrt_comm/export.hpp"

namespace autodrrt_comm {

enum class OverflowPolicy : int {
  DISCARD_NEW = 0,  // borrow fails when the pool is exhausted
  DROP_OLDEST = 1,  // reclaim the oldest unread pending block
};

// Optional per-topic creation controls. Zero-valued VA fields use defaults.
// Set require_geometry_match=true to reject adoption when an existing topic
// segment has different block_num/block_size.
struct SegmentOptions {
  uint64_t va_base_address{0};
  uint64_t va_slot_size{0};
  uint64_t va_capacity{0};
  bool require_geometry_match{false};
};

// Subscriber-side lightweight QoS controls.
struct QosOptions {
  uint32_t deadline_ms = 0;  // 0 disables deadline monitoring
  bool retain_last = false;  // replay newest message to late subscribers
  std::function<void(const std::string& reason)> on_violation;
};

struct Options {
  uint64_t block_num = 16;                   // blocks in the topic pool
  uint64_t block_size = 4ULL * 1024 * 1024;  // must cover largest dynamic message
  OverflowPolicy overflow = OverflowPolicy::DROP_OLDEST;
  uint32_t notify_depth = 16;                // subscriber notification queue depth
  SegmentOptions segment;
  QosOptions qos;
};

class AUTODRRT_API PublishError : public std::runtime_error {
 public:
  explicit PublishError(const std::string& what) : std::runtime_error(what) {}
};

// Safely collect idle IPC resources for the current UID/namespace.
// Returns false when active leases are present (never deletes active pools).
AUTODRRT_API bool CollectIdleResources();

}  // namespace autodrrt_comm

#endif  // AUTODRRT_COMM_OPTIONS_HPP_
