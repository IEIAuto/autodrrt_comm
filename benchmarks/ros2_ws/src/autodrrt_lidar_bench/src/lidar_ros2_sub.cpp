// ROS 2 (rclcpp, DDS) PointCloud2 subscriber.
//
//   lidar_ros2_sub <count> <timeout_s> <topic> <csv> [label] [statsfile]

#include <chrono>
#include <cstdio>
#include <memory>
#include <string>

#include "rclcpp/rclcpp.hpp"

#include "pc2_common.hpp"
#include "autodrrt_comm/bench_common.hpp"

int main(int argc, char** argv) {
  tb::InstallStopHandler();
  tb::CpuSample t0 = tb::SampleCpu();

  uint64_t count = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 100;
  uint64_t timeout_s = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 60;
  std::string topic = argc > 3 ? argv[3] : "/bench/lidar_pc2";
  std::string csv = argc > 4 ? argv[4] : "";
  std::string label = argc > 5 ? argv[5] : "lidar_ros2_dds";
  std::string statsfile = argc > 6 ? argv[6] : "";

  rclcpp::init(argc, argv);
  auto node = std::make_shared<rclcpp::Node>("lidar_ros2_sub");

  tb::Stats stats;
  stats.label = label;

  auto sub = node->create_subscription<sensor_msgs::msg::PointCloud2>(
      topic, rclcpp::QoS(10),
      [&](sensor_msgs::msg::PointCloud2::UniquePtr msg) {
        uint64_t rx = pc2::NowNs();
        stats.message_bytes = msg->data.size();
        stats.Record(static_cast<double>(rx - pc2::StampNs(*msg)) / 1000.0,
                     rx, static_cast<double>(pc2::SeqMarker(*msg)));
        if (stats.Received() >= count && rclcpp::ok()) {
          rclcpp::shutdown();
        }
      });

  auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(timeout_s);
  while (rclcpp::ok() && std::chrono::steady_clock::now() < deadline) {
    rclcpp::spin_some(node);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if (tb::StopFlag().load() || stats.Received() >= count) {
      break;
    }
  }

  if (rclcpp::ok()) {
    rclcpp::shutdown();
  }
  if (!statsfile.empty()) {
    stats.pub.Load(statsfile, 3000);
  }
  tb::CpuSample t1 = tb::SampleCpu();
  stats.cpu_user_s = t1.user_s - t0.user_s;
  stats.cpu_sys_s = t1.sys_s - t0.sys_s;
  stats.wall_s = (t1.wall_ns - t0.wall_ns) / 1e9;
  stats.rss_kb = tb::ReadVmHWMKB();
  stats.PrintSummary();
  if (!csv.empty()) {
    stats.WriteCsvRow(csv);
  }
  return 0;
}
