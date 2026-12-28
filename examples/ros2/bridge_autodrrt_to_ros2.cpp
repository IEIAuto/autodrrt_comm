// autodrrt_comm → ROS 2/DDS bridge (P3).
//
//   ros2 run autodrrt_comm bridge_autodrrt_to_ros2 <in_topic> <out_topic> [block_size]
//
// Subscribes to an autodrrt_comm zero-copy topic, copies each message out of
// the shared block into a plain rclcpp message, and republishes on a normal
// ROS 2 topic. This is the single crossing point back into the DDS world:
// once messages are on a DDS topic they work with `ros2 topic echo`,
// `rosbag2 record`, rviz and — crucially — cross-host transports.
//
// The copy IS a copy (O(payload)): it exists only once per message at the
// domain boundary instead of per subscriber per hop, which is what plain
// DDS would do for every consumer.
//
// Message type is std_msgs/msg/Float64MultiArray (the type used by the
// benches and ros_talker/ros_listener samples). Extend by copying the file
// with your own message type — the autodrrt_comm side is type-templated, the
// rclcpp side is whatever you declare.

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "rclcpp/rclcpp.hpp"
#include "std_msgs/msg/float64_multi_array.hpp"

#include "autodrrt_comm/autodrrt_comm.hpp"

int main(int argc, char** argv) {
  rclcpp::init(argc, argv);

  std::string in_topic = argc > 1 ? argv[1] : "/autodrrt_comm/chatter";
  std::string out_topic = argc > 2 ? argv[2] : "/autodrrt_comm/bridge_out";
  uint64_t block_size = argc > 3 ? std::strtoull(argv[3], nullptr, 10)
                                 : (64ULL << 20);

  auto node = std::make_shared<rclcpp::Node>("autodrrt_to_ros2_bridge");
  auto ros_pub =
      node->create_publisher<std_msgs::msg::Float64MultiArray>(out_topic, 10);

  autodrrt_comm::Options opts;
  opts.block_num = 8;
  opts.block_size = block_size;

  std::atomic<uint64_t> bridged{0};
  auto sub = autodrrt_comm::create_subscription<std_msgs::msg::Float64MultiArray>(
      in_topic,
      [&](const autodrrt_comm::ipc_shared_ptr<
          const std_msgs::msg::Float64MultiArray>& m) {
        // Deep-copy out of the arena BEFORE the read hold drops. Then the
        // message is safe to hand to DDS / rosbag / remote processes.
        auto out = std_msgs::msg::Float64MultiArray();
        out.layout = m->layout;
        out.data.assign(m->data.begin(), m->data.end());
        ros_pub->publish(out);
        uint64_t n = ++bridged;
        if (n <= 3 || n % 100 == 0) {
          RCLCPP_INFO(node->get_logger(),
                      "bridged #%llu bytes=%zu %s -> %s",
                      static_cast<unsigned long long>(n),
                      out.data.size() * sizeof(double), in_topic.c_str(),
                      out_topic.c_str());
        }
      },
      opts);

  RCLCPP_INFO(node->get_logger(),
              "bridge up: %s (autodrrt_comm) -> %s (ROS 2/DDS)",
              in_topic.c_str(), out_topic.c_str());
  rclcpp::spin(node);

  RCLCPP_INFO(node->get_logger(), "bridge down, bridged=%llu",
              static_cast<unsigned long long>(bridged.load()));
  rclcpp::shutdown();
  return 0;
}
