#pragma once
#include "autodrrt_comm/diagnostics.hpp"
#include <map>
namespace autodrrt_comm_monitor {
using autodrrt_comm::diagnostics::Config;
using autodrrt_comm::diagnostics::Topic;
using autodrrt_comm::diagnostics::Read;
struct Observation {
  bool rate_valid{};
  double borrow_hz{}, idle_seconds{}, blocked_seconds{};
  uint64_t drop_delta{};
};
class Tracker {
 public:
  Observation Observe(const Topic& topic, double steady_seconds);
  void Prune(const std::vector<Topic>& topics);
 private:
  struct Previous {
    uint64_t device{}, inode{}, seq{}, drops{};
    double time{}, unchanged_since{}, blocked_since{};
    bool blocked{};
  };
  std::map<std::string, Previous> previous_;
};
}  // namespace autodrrt_comm_monitor
