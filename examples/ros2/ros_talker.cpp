// ROS 2 zero-copy talker (autodrrt_comm wrapper API).
//
//   ros2 run autodrrt_comm ros_talker [elements] [period_ms] [count]
//
// Publishes std_msgs/msg/Float64MultiArray with a dynamic payload; the
// vector is allocated inside shared memory by the heaphook, subscribers
// read it in place. data[0] carries the send timestamp (ns) for latency
// measurement.

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>

#include "rclcpp/rclcpp.hpp"
#include "std_msgs/msg/float64_multi_array.hpp"

#include "autodrrt_comm/autodrrt_comm.hpp"

int main(int argc, char** argv) {
  rclcpp::init(argc, argv);

  uint64_t elements = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : (1 << 20);
  uint64_t period_ms = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 100;
  uint64_t count = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 100;
  if (elements < 2) {
    elements = 2;
  }

  autodrrt_comm::Options opts;
  opts.block_num = 8;
  // payload + headroom for allocator headers
  opts.block_size = ((elements * sizeof(double)) + (1 << 20)) & ~4095ULL;
  opts.overflow = autodrrt_comm::OverflowPolicy::DROP_OLDEST;

  auto pub = autodrrt_comm::create_publisher<std_msgs::msg::Float64MultiArray>(
      "/autodrrt_comm/chatter", opts);
  RCLCPP_INFO(rclcpp::get_logger("ros_talker"),
              "topic=/autodrrt_comm/chatter elements=%llu (%.1f MiB) block_num=%llu "
              "block_size=%llu",
              static_cast<unsigned long long>(elements),
              elements * sizeof(double) / 1048576.0,
              static_cast<unsigned long long>(opts.block_num),
              static_cast<unsigned long long>(opts.block_size));

  uint64_t published = 0;
  uint64_t seq = 0;
  for (uint64_t i = 0; i < count; ++i) {
    auto loan = pub->borrow_loaned_message();
    if (!loan) {
      RCLCPP_WARN(rclcpp::get_logger("ros_talker"), "borrow failed, skipping");
      std::this_thread::sleep_for(std::chrono::milliseconds(period_ms));
      continue;
    }
    loan->data.resize(elements);
    loan->data[0] = static_cast<double>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    for (uint64_t k = 1; k < elements; ++k) {
      loan->data[k] = static_cast<double>((seq + k) % 997);
    }
    try {
      pub->publish(std::move(loan));
      ++published;
    } catch (const autodrrt_comm::PublishError& e) {
      RCLCPP_WARN(rclcpp::get_logger("ros_talker"), "publish failed: %s", e.what());
    }
    ++seq;
    std::this_thread::sleep_for(std::chrono::milliseconds(period_ms));
  }

  RCLCPP_INFO(rclcpp::get_logger("ros_talker"), "published=%llu drops=%llu",
              static_cast<unsigned long long>(published),
              static_cast<unsigned long long>(pub->DropCount()));
  rclcpp::shutdown();
  return 0;
}
