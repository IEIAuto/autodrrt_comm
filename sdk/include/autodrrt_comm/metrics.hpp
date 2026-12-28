#pragma once
#include "autodrrt_comm/diagnostics.hpp"
#include "autodrrt_comm/export.hpp"
#include <array>

namespace autodrrt_comm::diagnostics {
// V1 IDs and layout are frozen; new schemas require a new version.
// Counters are process-wide. Notification/callback coverage is mqueue in V1.
enum class Counter : uint32_t {
  BorrowAttempt, BorrowAcquired, BorrowEmpty, HookFailure, ConstructorFailure,
  WindowExhausted, PublishAttempt, PublishCommitted, PublishException,
  NoSubscribers, NotifySuccess, NotifyQueueFull, NotifyPeerMissing, NotifyOtherFailure,
  ReadAcquired, ReadRejected, CallbackBegin, CallbackEnd, CallbackException,
  RecoveryAttempt, ReapedSubscribers, ReapedWriters, CountRepair, Count
};
enum class Timing : uint32_t { LockWait, LockHold, Notify, Recovery, Callback, Count };
inline constexpr size_t kCounterCount = static_cast<size_t>(Counter::Count);
inline constexpr size_t kTimingCount = static_cast<size_t>(Timing::Count);
struct Duration { uint64_t samples{}, total_ns{}, max_ns{}; };
struct ProcessMetrics {
  uint32_t api_version{kApiVersion};
  std::string path;
  int32_t pid{};
  uint64_t start_time{};
  ProcessStatus process{ProcessStatus::Unknown};
  std::array<uint64_t, kCounterCount> counters{};
  std::array<Duration, kTimingCount> timings{};
};
struct MetricsScan { std::vector<ProcessMetrics> processes; std::vector<Issue> issues; bool truncated{}; };
// O_RDONLY snapshots; no attachment, cleanup, or business IPC mutation.
AUTODRRT_API MetricsScan ReadMetricsV1(const Config& config);
inline MetricsScan ReadMetrics(const Config& config) { return ReadMetricsV1(config); }
AUTODRRT_API const char* Name(Counter counter) noexcept;
AUTODRRT_API const char* Name(Timing timing) noexcept;
// Enabled once per process by AUTODRRT_COMM_METRICS=1. No dynamic reconfiguration.
AUTODRRT_API bool MetricsAvailable() noexcept;
}  // namespace autodrrt_comm::diagnostics
