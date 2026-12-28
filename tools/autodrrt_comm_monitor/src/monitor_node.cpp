#include "autodrrt_comm_monitor/snapshot.hpp"
#include "autodrrt_comm/metrics.hpp"
#include "diagnostic_msgs/msg/diagnostic_array.hpp"
#include "rclcpp/rclcpp.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <set>
#include <sstream>
#include <stdexcept>
namespace {
using Status = diagnostic_msgs::msg::DiagnosticStatus;
void Add(Status& status, const std::string& key, const std::string& value) {
  diagnostic_msgs::msg::KeyValue item; item.key = key; item.value = value; status.values.push_back(std::move(item));
}
template<class T> void Add(Status& status, const std::string& key, T value) { Add(status, key, std::to_string(value)); }
void Warn(Status& status, const std::string& reason, uint8_t level = Status::WARN) {
  status.level = std::max(status.level, level);
  if (status.message == "metadata snapshot available") status.message.clear();
  if (!status.message.empty()) status.message += "; ";
  status.message += reason;
}
class Monitor : public rclcpp::Node {
 public:
  Monitor() : Node("autodrrt_comm_monitor") {
    const char* scope = std::getenv("AUTODRRT_COMM_NAMESPACE");
    config_.comm_namespace = declare_parameter<std::string>("comm_namespace", scope ? scope : "");
    config_.directory = declare_parameter<std::string>("shm_directory", "/dev/shm");
    const auto limit = declare_parameter<int64_t>("max_topics", 256);
    const auto period = declare_parameter<double>("period_sec", 1.0);
    blocked_after_ = declare_parameter<double>("blocked_after_sec", 3.0);
    idle_after_ = declare_parameter<double>("idle_after_sec", 0.0);
    if (limit < 1 || limit > 4096 || !std::isfinite(period) || period < .1 || period > 60 ||
        !std::isfinite(blocked_after_) || blocked_after_ < 0 || !std::isfinite(idle_after_) || idle_after_ < 0)
      throw std::invalid_argument("invalid monitor limits or timing parameters");
    config_.max_topics = static_cast<size_t>(limit);
    expected_ = declare_parameter<std::vector<std::string>>("expected_topics", std::vector<std::string>{});
    const auto output = declare_parameter<std::string>("diagnostic_topic", "/autodrrt_comm/diagnostics");
    publisher_ = create_publisher<diagnostic_msgs::msg::DiagnosticArray>(output, rclcpp::QoS(1).reliable().transient_local());
    timer_ = create_wall_timer(std::chrono::duration<double>(period), [this] { Tick(); });
    // Validate scope now, before reporting that the observer started.
    (void)autodrrt_comm_monitor::Read(config_);
    RCLCPP_INFO(get_logger(), "read-only V3/V4 observer uid=%u namespace='%s' period=%.3fs output=%s; borrow rate is not publish rate",
                static_cast<unsigned>(config_.uid), config_.comm_namespace.c_str(), period, output.c_str());
  }
 private:
  void Tick() {
    diagnostic_msgs::msg::DiagnosticArray output; output.header.stamp = now();
    const auto now_steady = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    Status overall; overall.name = "autodrrt_comm_monitor/observer"; overall.hardware_id = Hardware();
    overall.level = Status::OK; overall.message = "metadata snapshot available";
    try {
      const auto scan = autodrrt_comm_monitor::Read(config_);
      const auto metrics = autodrrt_comm::diagnostics::ReadMetrics(config_);
      Add(overall, "metrics_process_count", metrics.processes.size());
      Add(overall, "metrics_scan_truncated", metrics.truncated ? 1 : 0);
      if (metrics.truncated) Warn(overall, "metrics scan limit reached");
      if (!metrics.issues.empty()) Warn(overall, "metrics read errors; inspect diagnostics");
      for (const auto& issue : metrics.issues) {
        Status error; error.name = "autodrrt_comm_monitor/metrics_error/" + issue.path;
        error.hardware_id = Hardware(); error.level = Status::WARN; error.message = issue.reason;
        output.status.push_back(std::move(error));
      }
      for (const auto& process : metrics.processes) {
        namespace diag = autodrrt_comm::diagnostics;
        Status status; status.name = "autodrrt_comm_monitor/process/" + std::to_string(process.pid) + "/" + std::to_string(process.start_time);
        status.hardware_id = Hardware(); status.level = Status::OK;
        status.message = "process-wide counters across topics; best-effort snapshot; no delivery ACK";
        Add(status, "pid", process.pid); Add(status, "start_time", process.start_time);
        Add(status, "scope", std::string("process-wide; mqueue notification/callback counters"));
        if (process.process != autodrrt_comm::ProcessStatus::Alive)
          Warn(status, process.process == autodrrt_comm::ProcessStatus::Dead ? "process exited; final counters may be incomplete" : "process identity unknown");
        for (size_t i=0; i<diag::kCounterCount; ++i)
          Add(status, diag::Name(static_cast<diag::Counter>(i)), process.counters[i]);
        for (size_t i=0; i<diag::kTimingCount; ++i) {
          const auto prefix = std::string(diag::Name(static_cast<diag::Timing>(i)));
          const auto& time = process.timings[i];
          Add(status, prefix + "_samples", time.samples);
          Add(status, prefix + "_total_ns", time.total_ns);
          Add(status, prefix + "_max_ns", time.max_ns);
        }
        overall.level = std::max(overall.level, status.level);
        output.status.push_back(std::move(status));
      }
      tracker_.Prune(scan.topics);
      Add(overall, "pool_count", scan.topics.size()); Add(overall, "read_errors", scan.issues.size());
      Add(overall, "uid", config_.uid); Add(overall, "comm_namespace", config_.comm_namespace);
      Add(overall, "observation", std::string("read-only metadata; payload and publisher health are not verified"));
      Add(overall, "scan_truncated", scan.truncated ? 1 : 0);
      if (scan.truncated) Warn(overall, "scan limit reached; increase max_topics");
      if (scan.topics.empty()) Warn(overall, "no readable V3/V4 pools in this scope");
      std::set<std::string> found;
      for (const auto& topic : scan.topics) {
        found.insert(topic.name);
        const auto observation = tracker_.Observe(topic, now_steady);
        Status status; status.name = "autodrrt_comm_monitor/topic/" + topic.name + "@" + std::to_string(topic.device) + ":" + std::to_string(topic.inode); status.hardware_id = Hardware();
        status.level = Status::OK; status.message = "metadata snapshot available";
        Add(status, "topic", topic.name); Add(status, "path", topic.path); Add(status, "inode", topic.inode);
        Add(status, "block_count", topic.blocks); Add(status, "block_size", topic.block_size);
        Add(status, "free_blocks", topic.free_blocks); Add(status, "drop_oldest_candidates", topic.drop_candidates);
        Add(status, "writing_blocks", topic.writing_blocks); Add(status, "reader_blocks", topic.reader_blocks); Add(status, "pending_blocks", topic.pending_blocks);
        Add(status, "active_subscriptions", topic.active_subscribers); Add(status, "retired_subscriptions", topic.retired_subscribers);
        Add(status, "dead_subscriptions", topic.dead_subscribers); Add(status, "unknown_subscriptions", topic.unknown_subscribers);
        Add(status, "dead_writer_blocks", topic.dead_writer_blocks); Add(status, "unknown_writer_blocks", topic.unknown_writer_blocks);
        Add(status, "mapping_ref_count_raw", topic.mapping_refs); Add(status, "borrow_seq", topic.borrow_seq);
        Add(status, "borrow_rate_valid", observation.rate_valid ? 1 : 0);
        Add(status, "observed_borrow_hz", observation.borrow_hz); Add(status, "library_drop_count_raw", topic.drop_count);
        Add(status, "library_drop_delta", observation.drop_delta); Add(status, "observed_idle_seconds", observation.idle_seconds);
        Add(status, "no_candidate_seconds", observation.blocked_seconds); Add(status, "inconsistent_blocks", topic.inconsistent_blocks);
        Add(status, "concurrent_snapshot", topic.concurrent ? 1 : 0);
        std::ostringstream owners;
        for (const auto& sub : topic.subscribers) {
          const char* state = sub.process == autodrrt_comm::ProcessStatus::Alive ? "alive" :
                              sub.process == autodrrt_comm::ProcessStatus::Dead ? "dead" : "unknown";
          owners << "slot=" << sub.slot << ",pid=" << sub.pid << ",id=" << sub.id << ",active=" << sub.active << ",state=" << state << "; ";
        }
        Add(status, "subscription_owners", owners.str());
        if (topic.dead_subscribers || topic.dead_writer_blocks) Warn(status, "recorded process is dead; observer does not reclaim it");
        if (topic.unknown_subscribers || topic.unknown_writer_blocks) Warn(status, "some process identities cannot be confirmed");
        if (topic.inconsistent_blocks) Warn(status, "count/mask mismatch in best-effort snapshot; check repeated samples");
        if (topic.NoCandidate()) {
          const bool persistent = observation.rate_valid && observation.blocked_seconds >= blocked_after_;
          Warn(status, persistent ? "pool has no writable or DROP_OLDEST candidates for threshold duration" : "pool currently has no writable or DROP_OLDEST candidates",
               persistent ? Status::ERROR : Status::WARN);
        } else if (topic.free_blocks == 0) {
          Warn(status, "no free blocks; DROP_OLDEST has candidates, actual publisher policy is unknown");
        }
        if (idle_after_ > 0 && observation.rate_valid && observation.idle_seconds >= idle_after_ &&
            std::find(expected_.begin(), expected_.end(), topic.name) != expected_.end())
          Warn(status, "borrow counter unchanged for expected topic; this is not a receive-timeout measurement");
        overall.level = std::max(overall.level, status.level);
        output.status.push_back(std::move(status));
      }
      for (const auto& expected : expected_) if (!found.count(expected)) {
        Status missing; missing.name = "autodrrt_comm_monitor/missing/" + expected; missing.hardware_id = Hardware();
        missing.level = Status::WARN; missing.message = scan.truncated ? "expected topic not observed; scan is truncated" : "expected topic has no readable pool in selected scope";
        Add(missing, "topic", expected); output.status.push_back(std::move(missing));
        overall.level = std::max(overall.level, static_cast<uint8_t>(Status::WARN));
      }
      for (const auto& issue : scan.issues) {
        Status error; error.name = "autodrrt_comm_monitor/read_error/" + issue.path; error.hardware_id = Hardware();
        error.level = Status::WARN; error.message = issue.reason; Add(error, "path", issue.path);
        output.status.push_back(std::move(error)); overall.level = std::max(overall.level, static_cast<uint8_t>(Status::WARN));
      }
      if (overall.level != Status::OK && overall.message == "metadata snapshot available") overall.message = "inspect topic and read-error diagnostics";
    } catch (const std::exception& error) { Warn(overall, error.what(), Status::ERROR); }
    output.status.insert(output.status.begin(), std::move(overall)); publisher_->publish(output);
  }
  std::string Hardware() const { return "uid=" + std::to_string(config_.uid) + ",ns=" + config_.comm_namespace; }
  autodrrt_comm_monitor::Config config_;
  autodrrt_comm_monitor::Tracker tracker_;
  std::vector<std::string> expected_;
  double blocked_after_{}, idle_after_{};
  rclcpp::Publisher<diagnostic_msgs::msg::DiagnosticArray>::SharedPtr publisher_;
  rclcpp::TimerBase::SharedPtr timer_;
};
}  // namespace
int main(int argc, char** argv) {
  rclcpp::init(argc, argv);
  int result = 0;
  try { auto node = std::make_shared<Monitor>(); rclcpp::spin(node); }
  catch (const std::exception& error) { RCLCPP_ERROR(rclcpp::get_logger("autodrrt_comm_monitor"), "%s", error.what()); result = 1; }
  rclcpp::shutdown(); return result;
}
