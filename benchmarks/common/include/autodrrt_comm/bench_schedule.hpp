#pragma once
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <thread>
namespace tb {
inline std::chrono::nanoseconds PublishPeriod(uint64_t period_ms) {
  const char* configured = std::getenv("AUTODRRT_BENCH_HZ");
  if (!configured || !*configured)
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::milliseconds(period_ms));
  double hz = std::stod(configured);
  if (!std::isfinite(hz) || hz <= 0 || hz > 1e6)
    throw std::invalid_argument("AUTODRRT_BENCH_HZ must be positive, finite, and <= 1e6");
  return std::chrono::nanoseconds(static_cast<int64_t>(1e9 / hz));
}
class PublishSchedule {
 public:
  explicit PublishSchedule(uint64_t period_ms) : period_(PublishPeriod(period_ms)) {
    start_ = next_ = std::chrono::steady_clock::now();
  }
  void MarkPublished() {
    auto now = std::chrono::steady_clock::now();
    if (!published_) first_ = now;
    last_ = now;
    ++published_;
  }
  uint64_t PublishedCount() const { return published_; }
  double ActualHz() const {
    const double span = std::chrono::duration<double>(last_ - first_).count();
    return published_ > 1 && span > 0 ? (published_ - 1) / span : 0;
  }
  void WaitNext() {
    next_ += period_;
    std::this_thread::sleep_until(next_);
  }
  double ElapsedSeconds() const {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
  }
 private:
  std::chrono::nanoseconds period_;
  std::chrono::steady_clock::time_point start_, next_, first_, last_;
  uint64_t published_{0};
};
}
