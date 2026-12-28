// ROS 2 zero-copy listener (autodrrt_comm wrapper API).
//
//   ros2 run autodrrt_comm ros_listener [verbose]
//
// Receives std_msgs/msg/Float64MultiArray published by ros_talker via
// shared memory; the callback reads the publisher's buffer directly.
// Prints end-to-end latency (borrow->callback) and a payload checksum.

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "rclcpp/rclcpp.hpp"
#include "std_msgs/msg/float64_multi_array.hpp"

#include "autodrrt_comm/autodrrt_comm.hpp"

int main(int argc, char** argv) {
  rclcpp::init(argc, argv);
  bool verbose = argc > 1 && std::string(argv[1]) == "-v";

  autodrrt_comm::Options opts;
  opts.block_num = 8;
  opts.block_size = 64 << 20;  // generous default; first creator defines real geometry

  uint64_t received = 0;
  double latency_sum_us = 0.0;
  double latency_max_us = 0.0;

  auto sub = autodrrt_comm::create_subscription<std_msgs::msg::Float64MultiArray>(
      "/autodrrt_comm/chatter",
      [&](const autodrrt_comm::ipc_shared_ptr<const std_msgs::msg::Float64MultiArray>& msg) {
        auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        double latency_us = (static_cast<double>(now) - msg->data[0]) / 1000.0;
        uint64_t sum = 0;
        for (size_t k = 1; k < msg->data.size(); ++k) {
          sum += static_cast<uint64_t>(msg->data[k]);
        }
        ++received;
        latency_sum_us += latency_us;
        if (latency_us > latency_max_us) {
          latency_max_us = latency_us;
        }
        if (verbose || received % 10 == 1) {
          RCLCPP_INFO(rclcpp::get_logger("ros_listener"),
                      "#%llu size=%zu latency=%.1f us avg=%.1f us max=%.1f us "
                      "checksum=%llu (zero-copy: ptr=%p)",
                      static_cast<unsigned long long>(received), msg->data.size(),
                      latency_us, latency_sum_us / static_cast<double>(received),
                      latency_max_us, static_cast<unsigned long long>(sum),
                      static_cast<const void*>(&msg->data[1]));
        }
      },
      opts);

  RCLCPP_INFO(rclcpp::get_logger("ros_listener"),
              "listening on /autodrrt_comm/chatter (sub_id=%d)", sub->SubId());

  rclcpp::WallRate rate(1.0);
  while (rclcpp::ok()) {
    rate.sleep();
  }
  rclcpp::shutdown();
  std::printf("listener: received=%llu avg_latency=%.1f us max=%.1f us\n",
              static_cast<unsigned long long>(received),
              received ? latency_sum_us / static_cast<double>(received) : 0.0,
              latency_max_us);
  return 0;
}
