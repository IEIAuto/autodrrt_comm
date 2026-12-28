#include "autodrrt_comm/autodrrt_comm.hpp"
#include "rclcpp/rclcpp.hpp"
#include "rclcpp/serialization.hpp"
#include "rosbag2_cpp/reader.hpp"
#include "rosbag2_cpp/writer.hpp"
#include "sensor_msgs/msg/image.hpp"
#include "sensor_msgs/msg/imu.hpp"
#include "sensor_msgs/msg/laser_scan.hpp"
#include "sensor_msgs/msg/point_cloud2.hpp"
#include "std_msgs/msg/float64_multi_array.hpp"
#include "std_msgs/msg/string.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Serialized = std::shared_ptr<rclcpp::SerializedMessage>;
template<class T> struct Tag { using Type = T; };

// Only these typed adapters interpret native shared objects. Never cast an
// unknown message layout or save native pointers as an on-disk format.
template<class F> auto WithType(const std::string& name, F&& f)
    -> decltype(f(Tag<std_msgs::msg::String>{})) {
#define TYPE(NAME, CPP) if (name == NAME) return f(Tag<CPP>{});
  TYPE("std_msgs/msg/String", std_msgs::msg::String)
  TYPE("std_msgs/msg/Float64MultiArray", std_msgs::msg::Float64MultiArray)
  TYPE("sensor_msgs/msg/Image", sensor_msgs::msg::Image)
  TYPE("sensor_msgs/msg/PointCloud2", sensor_msgs::msg::PointCloud2)
  TYPE("sensor_msgs/msg/LaserScan", sensor_msgs::msg::LaserScan)
  TYPE("sensor_msgs/msg/Imu", sensor_msgs::msg::Imu)
#undef TYPE
  throw std::invalid_argument("unsupported message type: " + name);
}

struct Config {
  std::string command, path, prefix = "/replay", scope;
  bool set_scope = false;
  std::vector<std::pair<std::string, std::string>> topics;
  double duration = 0, rate = 1, startup_delay = 2;
  uint64_t queue_bytes = 64ULL << 20, queue_messages = 1024;
  uint64_t min_free = 1ULL << 30, split_bytes = 1ULL << 30;
  autodrrt_comm::Options arena;
};

uint64_t Unsigned(const std::string& text) {
  if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos)
    throw std::invalid_argument("expected unsigned integer: " + text);
  size_t end = 0;
  auto n = std::stoull(text, &end);
  if (end != text.size()) throw std::invalid_argument("invalid integer");
  return n;
}
double Number(const std::string& text) {
  size_t end = 0;
  const double n = std::stod(text, &end);
  if (end != text.size() || !std::isfinite(n) || n < 0)
    throw std::invalid_argument("expected finite nonnegative number: " + text);
  return n;
}
bool TopicName(const std::string& name) {
  static const std::regex valid("(/[A-Za-z_][A-Za-z0-9_]*)+");
  return std::regex_match(name, valid);
}
void Usage() {
  std::cout << "autodrrt_comm_bag 0.1.0\n"
    "  bag record --output NEW_DIR --topic /name=package/msg/Type [--topic ...]\n"
    "  bag info --input DIR\n"
    "  bag play --input DIR [--prefix /replay] [--rate 1] [--startup-delay 2]\n"
    "record: --duration SEC --queue-bytes N --queue-messages N\n"
    "        --min-free-bytes N --split-bytes N\n"
    "record/play: --namespace NAME --block-num N --block-size N --notify-depth N\n"
    "prefix may be empty to use recorded topic names; times are reception times.\n";
}
Config Parse(int argc, char** argv) {
  if (argc < 2) throw std::invalid_argument("missing record/info/play command");
  Config c; c.command = argv[1];
  if (c.command != "record" && c.command != "info" && c.command != "play")
    throw std::invalid_argument("unknown command: " + c.command);
  std::set<std::string> names, flags;
  for (int i = 2; i < argc; ++i) {
    const std::string key = argv[i];
    if (++i == argc) throw std::invalid_argument("missing value for " + key);
    const std::string value = argv[i];
    if (key != "--topic" && !flags.insert(key).second)
      throw std::invalid_argument("duplicate option: " + key);
    if (key == "--output" && c.command == "record") c.path = value;
    else if (key == "--input" && c.command != "record") c.path = value;
    else if (key == "--topic" && c.command == "record") {
      const auto split = value.find('=');
      if (split == std::string::npos || !TopicName(value.substr(0, split)))
        throw std::invalid_argument("expected --topic /name=package/msg/Type");
      auto topic = value.substr(0, split), type = value.substr(split + 1);
      WithType(type, [](auto) { return 0; });
      if (!names.insert(topic).second) throw std::invalid_argument("duplicate topic: " + topic);
      c.topics.emplace_back(topic, type);
    } else if (key == "--prefix" && c.command == "play") c.prefix = value;
    else if (key == "--rate" && c.command == "play") c.rate = Number(value);
    else if (key == "--startup-delay" && c.command == "play") c.startup_delay = Number(value);
    else if (key == "--duration" && c.command == "record") c.duration = Number(value);
    else if (key == "--queue-bytes" && c.command == "record") c.queue_bytes = Unsigned(value);
    else if (key == "--queue-messages" && c.command == "record") c.queue_messages = Unsigned(value);
    else if (key == "--min-free-bytes" && c.command == "record") c.min_free = Unsigned(value);
    else if (key == "--split-bytes" && c.command == "record") c.split_bytes = Unsigned(value);
    else if (key == "--namespace" && c.command != "info") { c.scope = value; c.set_scope = true; }
    else if (key == "--block-num" && c.command != "info") c.arena.block_num = Unsigned(value);
    else if (key == "--block-size" && c.command != "info") c.arena.block_size = Unsigned(value);
    else if (key == "--notify-depth" && c.command != "info") {
      auto n = Unsigned(value);
      if (n > 1024) throw std::invalid_argument("notify-depth exceeds 1024");
      c.arena.notify_depth = static_cast<uint32_t>(n);
    } else throw std::invalid_argument("unknown or inapplicable option: " + key);
  }
  if (c.path.empty() || !c.rate || !c.queue_bytes || !c.queue_messages ||
      c.arena.block_num < 1 || c.arena.block_num > 65536 ||
      c.arena.block_size < 4096 || c.arena.block_size > (1ULL << 30) ||
      c.arena.notify_depth < 1 || c.topics.size() > 32 ||
      (c.command == "record" && c.topics.empty()) ||
      (!c.prefix.empty() && !TopicName(c.prefix)) || c.startup_delay > 3600)
    throw std::invalid_argument("invalid path, topic count or resource/timing limits");
  return c;
}

class Recorder {
  struct Item { Serialized data; std::string topic, type; int64_t stamp; size_t bytes; };
 public:
  explicit Recorder(const Config& c) : c_(c) {
    if (fs::exists(c.path)) throw std::invalid_argument("output already exists: " + c.path);
    fs::create_directories(fs::absolute(c.path).parent_path());
    if (fs::space(fs::absolute(c.path).parent_path()).available < c.min_free)
      throw std::runtime_error("insufficient free disk space before recording");
    rosbag2_storage::StorageOptions storage;
    storage.uri = c.path; storage.storage_id = "sqlite3";
    storage.max_bagfile_size = c.split_bytes;
    storage.max_cache_size = 0;  // Our bounded queue is the only write cache.
    writer_.open(storage);
    for (const auto& topic : c.topics) {
      rosbag2_storage::TopicMetadata meta;
      meta.name = topic.first; meta.type = topic.second; meta.serialization_format = "cdr";
      writer_.create_topic(meta);
    }
    worker_ = std::thread([this] { WriteLoop(); });
  }
  ~Recorder() { Stop(); }
  void Start() {
    for (const auto& spec : c_.topics) {
      auto sub = WithType(spec.second, [&](auto tag) -> std::shared_ptr<void> {
        using T = typename decltype(tag)::Type;
        return autodrrt_comm::create_subscription<T>(spec.first,
          [this, spec](const autodrrt_comm::ipc_shared_ptr<const T>& msg) {
            if (failed_.load()) return;
            ++received_;
            const auto stamp = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            try {
              auto serialized = std::make_shared<rclcpp::SerializedMessage>();
              rclcpp::Serialization<T> serialization;
              serialization.serialize_message(msg.get(), serialized.get());
              // The queue contains private serialized data, never an IPC read hold.
              const size_t bytes = serialized->capacity();
              std::lock_guard<std::mutex> lock(mutex_);
              if (stopping_ || failed_.load()) { ++dropped_; return; }
              if (bytes > c_.queue_bytes || queued_bytes_ > c_.queue_bytes - bytes ||
                  queue_.size() >= c_.queue_messages) { ++dropped_; return; }
              queue_.push_back({serialized, spec.first, spec.second, stamp, bytes});
              queued_bytes_ += bytes;
              peak_bytes_ = std::max(peak_bytes_, queued_bytes_);
              condition_.notify_one();
            } catch (const std::exception& e) { ++dropped_; Fail(std::string("serialization/enqueue: ") + e.what()); }
          }, c_.arena);
      });
      subscriptions_.push_back(std::move(sub));
    }
    std::cout << "READY record topics=" << subscriptions_.size()
              << " output=" << c_.path << " timestamp=reception_system_time_ns" << std::endl;
  }
  void Stop() noexcept {
    if (closed_) return;
    subscriptions_.clear();  // Join callbacks before shutting down the queue.
    { std::lock_guard<std::mutex> lock(mutex_); stopping_ = true; }
    condition_.notify_all();
    if (worker_.joinable()) worker_.join();
    try { writer_.close(); } catch (const std::exception& e) { Fail(e.what()); }
    closed_ = true;
  }
  bool Failed() const { return failed_.load(); }
  int Summary() {
    Stop();
    std::ostringstream text;
    text << "received=" << received_ << " saved=" << saved_ << " dropped=" << dropped_
         << " errors=" << errors_ << " queue_peak_bytes=" << peak_bytes_ << '\n';
    for (const auto& spec : c_.topics) text << "topic=" << spec.first << " type=" << spec.second << '\n';
    text << "timestamp=reception_system_time_ns\n"
         << "not_a_delivery_ACK=true\nupstream_loss=unknown\n";
    { std::lock_guard<std::mutex> lock(error_mutex_); if (!error_.empty()) text << "error=" << error_ << '\n'; }
    std::cout << text.str() << std::flush;
    std::ofstream summary(fs::path(c_.path) / "autodrrt_bag_summary.txt");
    summary << text.str(); summary.close();
    if (!summary) { std::cerr << "failed to write summary\n"; return 2; }
    return failed_.load() || dropped_.load() ? 2 : 0;
  }
 private:
  void Fail(const std::string& text) {
    ++errors_;
    { std::lock_guard<std::mutex> lock(error_mutex_); if (error_.empty()) error_ = text; }
    failed_.store(true); condition_.notify_all();
  }
  void WriteLoop() {
    try {
      for (;;) {
        Item item;
        {
          std::unique_lock<std::mutex> lock(mutex_);
          condition_.wait(lock, [this] { return stopping_ || failed_.load() || !queue_.empty(); });
          if (failed_.load()) { dropped_ += queue_.size(); queue_.clear(); queued_bytes_ = 0; return; }
          if (queue_.empty()) return;
          item = std::move(queue_.front()); queue_.pop_front(); queued_bytes_ -= item.bytes;
        }
        try {
          if (fs::space(c_.path).available < c_.min_free)
            throw std::runtime_error("disk free space below min-free-bytes; recording stopped");
          writer_.write(item.data, item.topic, item.type, rclcpp::Time(item.stamp));
          ++saved_;
        } catch (...) { ++dropped_; throw; }
      }
    } catch (const std::exception& e) {
      Fail(std::string("bag write: ") + e.what());
      std::lock_guard<std::mutex> lock(mutex_);
      dropped_ += queue_.size(); queue_.clear(); queued_bytes_ = 0;
    }
  }
  Config c_;
  rosbag2_cpp::Writer writer_;
  std::vector<std::shared_ptr<void>> subscriptions_;
  std::deque<Item> queue_;
  std::mutex mutex_, error_mutex_;
  std::condition_variable condition_;
  uint64_t queued_bytes_ = 0, peak_bytes_ = 0;
  bool stopping_ = false, closed_ = false;
  std::atomic<bool> failed_{false};
  std::atomic<uint64_t> received_{0}, saved_{0}, dropped_{0}, errors_{0};
  std::string error_;
  std::thread worker_;
};

bool WaitUntil(Clock::time_point target) {
  while (rclcpp::ok() && Clock::now() < target)
    std::this_thread::sleep_for(std::min(std::chrono::milliseconds(20),
      std::chrono::duration_cast<std::chrono::milliseconds>(target - Clock::now()) + std::chrono::milliseconds(1)));
  return rclcpp::ok();
}
int PlayOrInfo(const Config& c) {
  rosbag2_cpp::Reader reader; reader.open(c.path);
  const auto topics = reader.get_all_topics_and_types();
  if (c.command == "info") {
    const auto& meta = reader.get_metadata();
    std::cout << "storage=" << meta.storage_identifier << " messages=" << meta.message_count << '\n';
    for (const auto& topic : topics) std::cout << topic.name << " " << topic.type << " " << topic.serialization_format << '\n';
    return 0;
  }
  // Validate every adapter before creating any publishers.
  for (const auto& topic : topics) {
    if (!TopicName(topic.name) || topic.serialization_format != "cdr")
      throw std::invalid_argument("unsupported topic name/serialization: " + topic.name);
    WithType(topic.type, [](auto) { return 0; });
  }
  std::map<std::string, std::function<void(Serialized)>> publishers;
  for (const auto& topic : topics) {
    publishers.emplace(topic.name, WithType(topic.type, [&](auto tag) -> std::function<void(Serialized)> {
      using T = typename decltype(tag)::Type;
      auto pub = autodrrt_comm::create_publisher<T>(c.prefix + topic.name, c.arena);
      return [pub](Serialized bytes) {
        // Deserialize to a private message before opening the thread-local arena.
        T message; rclcpp::Serialization<T> serialization;
        serialization.deserialize_message(bytes.get(), &message);
        auto loan = pub->borrow_loaned_message();
        if (!loan) throw std::runtime_error("no writable block for playback");
        *loan = message;  // Deep-copy dynamic members into the current arena.
        pub->publish(std::move(loan));
      };
    }));
  }
  std::cout << "READY play prefix='" << c.prefix << "' rate=" << c.rate << std::endl;
  if (!WaitUntil(Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(c.startup_delay)))) return 0;
  const auto start = Clock::now();
  int64_t first_stamp = 0;
  bool first = true;
  uint64_t published = 0, errors = 0;
  while (rclcpp::ok() && reader.has_next()) {
    const auto msg = reader.read_next();
    if (first) { first_stamp = msg->time_stamp; first = false; }
    const long double seconds = (static_cast<long double>(msg->time_stamp) - first_stamp) / 1.0e9L / c.rate;
    // Bound the conversion before adding to steady_clock's finite time range.
    const auto available = std::chrono::duration<long double>(Clock::time_point::max() - start).count();
    if (seconds > available / 2) throw std::runtime_error("playback interval exceeds clock range");
    const auto target = start + std::chrono::duration_cast<Clock::duration>(
        std::chrono::duration<long double>(std::max(0.0L, seconds)));
    if (!WaitUntil(target)) break;
    try {
      auto bytes = std::make_shared<rclcpp::SerializedMessage>(*msg->serialized_data);
      publishers.at(msg->topic_name)(std::move(bytes)); ++published;
    } catch (const std::exception& e) { ++errors; std::cerr << "play_failed topic=" << msg->topic_name << " reason=" << e.what() << '\n'; }
  }
  std::cout << "published=" << published << " errors=" << errors << " delivery_ACK=false\n";
  return errors ? 2 : 0;
}

int main(int argc, char** argv) {
  if (argc == 2 && std::string(argv[1]) == "--help") { Usage(); return 0; }
  try {
    const auto config = Parse(argc, argv);
    if (config.set_scope && setenv("AUTODRRT_COMM_NAMESPACE", config.scope.c_str(), 1))
      throw std::runtime_error("cannot set resource namespace");
    rclcpp::init(0, nullptr);
    int result;
    if (config.command == "record") {
      Recorder recorder(config); recorder.Start();
      const auto start = Clock::now();
      while (rclcpp::ok() && !recorder.Failed() &&
             (!config.duration || std::chrono::duration<double>(Clock::now() - start).count() < config.duration))
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
      result = recorder.Summary();
    } else result = PlayOrInfo(config);
    rclcpp::shutdown(); return result;
  } catch (const std::exception& e) {
    std::cerr << "autodrrt_comm_bag: " << e.what() << '\n';
    if (rclcpp::ok()) rclcpp::shutdown();
    return 1;
  }
}
