#include "autodrrt_comm/bench_schedule.hpp"
// ROS 2 (rclcpp, DDS) PointCloud2 publisher.
//
//   lidar_ros2_pub <points> <period_ms> <count> <topic> [statsfile]
//
// Payload shape matches Autoware lidar driver output (XYZI float32).

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

#include "rclcpp/rclcpp.hpp"

#include "pc2_common.hpp"
#include "autodrrt_comm/bench_common.hpp"

int main(int argc, char** argv) {
  tb::InstallStopHandler();
  tb::CpuSample t0 = tb::SampleCpu();

  uint64_t points = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 131072;
  uint64_t period_ms = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 10;
  uint64_t count = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 100;
  std::string topic = argc > 4 ? argv[4] : "/bench/lidar_pc2";
  std::string statsfile = argc > 5 ? argv[5] : "";

  rclcpp::init(argc, argv);
  auto node = std::make_shared<rclcpp::Node>("lidar_ros2_pub");
  auto pub =
      node->create_publisher<sensor_msgs::msg::PointCloud2>(topic, rclcpp::QoS(10));

  tb::PublishSchedule schedule(period_ms);
  for (uint64_t seq = 0; seq < count && !tb::StopFlag().load(); ++seq) {
    auto msg = std::make_unique<sensor_msgs::msg::PointCloud2>();
    pc2::BuildPc2(*msg, points, seq);
    pub->publish(std::move(msg));
    schedule.MarkPublished();
    schedule.WaitNext();
  }

  std::printf("[schedule] sent=%llu actual_hz=%.6f elapsed_s=%.6f\n", static_cast<unsigned long long>(schedule.PublishedCount()), schedule.ActualHz(), schedule.ElapsedSeconds());
  tb::CpuSample t1 = tb::SampleCpu();
  double cpu = (t1.user_s - t0.user_s) + (t1.sys_s - t0.sys_s);
  std::printf("[lidar_ros2_pub] cpu=%.2fs rss=%lluKB points=%llu\n", cpu,
              static_cast<unsigned long long>(tb::ReadVmHWMKB()),
              static_cast<unsigned long long>(points));
  if (!statsfile.empty()) {
    tb::PubStatsFile().Save(statsfile, cpu, 0.0, tb::ReadVmHWMKB());
  }
  rclcpp::shutdown();
  return 0;
}
