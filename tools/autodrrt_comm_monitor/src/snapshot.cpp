#include "autodrrt_comm_monitor/snapshot.hpp"
#include <set>
namespace autodrrt_comm_monitor {
Observation Tracker::Observe(const Topic& topic, double now) {
  Observation observation;
  auto found = previous_.find(topic.path);
  if (found == previous_.end() || found->second.device != topic.device || found->second.inode != topic.inode ||
      now <= found->second.time || topic.borrow_seq < found->second.seq || topic.drop_count < found->second.drops) {
    previous_[topic.path] = {topic.device, topic.inode, topic.borrow_seq, topic.drop_count, now, now, now, topic.NoCandidate()};
    return observation;
  }
  auto& old = found->second;
  observation.rate_valid = true;
  observation.borrow_hz = (topic.borrow_seq - old.seq) / (now - old.time);
  observation.drop_delta = topic.drop_count - old.drops;
  if (topic.borrow_seq != old.seq) old.unchanged_since = now;
  observation.idle_seconds = now - old.unchanged_since;
  if (topic.NoCandidate()) {
    if (!old.blocked) old.blocked_since = now;
    observation.blocked_seconds = now - old.blocked_since;
  }
  old = {topic.device, topic.inode, topic.borrow_seq, topic.drop_count, now, old.unchanged_since, old.blocked_since, topic.NoCandidate()};
  return observation;
}
void Tracker::Prune(const std::vector<Topic>& topics) {
  std::set<std::string> paths;
  for (const auto& topic : topics) paths.insert(topic.path);
  for (auto it = previous_.begin(); it != previous_.end();) {
    if (!paths.count(it->first)) it = previous_.erase(it); else ++it;
  }
}
}  // namespace autodrrt_comm_monitor
