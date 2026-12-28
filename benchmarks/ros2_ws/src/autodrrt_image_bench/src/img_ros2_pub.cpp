#include "autodrrt_comm/bench_schedule.hpp"
// ROS 2 (rclcpp, DDS) sensor_msgs/msg/Image publisher.
//
//   img_ros2_pub <width> <height> <period_ms> <count> <topic> [statsfile]

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

#include "rclcpp/rclcpp.hpp"

#include "img_common.hpp"
#include "autodrrt_comm/bench_common.hpp"

int main(int argc, char** argv) {
  tb::InstallStopHandler();
  tb::CpuSample t0 = tb::SampleCpu();

  uint32_t width = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 1920;
  uint32_t height = argc > 2 ? std::strtoul(argv[2], nullptr, 10) : 1080;
  uint64_t period_ms = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 33;
  uint64_t count = argc > 4 ? std::strtoull(argv[4], nullptr, 10) : 100;
  std::string topic = argc > 5 ? argv[5] : "/bench/image_rgb";
  std::string statsfile = argc > 6 ? argv[6] : "";

  rclcpp::init(argc, argv);
  auto node = std::make_shared<rclcpp::Node>("img_ros2_pub");
  auto pub = node->create_publisher<sensor_msgs::msg::Image>(topic,
                                                             rclcpp::QoS(10));

  tb::PublishSchedule schedule(period_ms);
  for (uint64_t seq = 0; seq < count && !tb::StopFlag().load(); ++seq) {
    auto msg = std::make_unique<sensor_msgs::msg::Image>();
    img::BuildImage(*msg, width, height, "rgb8", seq);
    pub->publish(std::move(msg));
    schedule.MarkPublished();
    schedule.WaitNext();
  }

  std::printf("[schedule] sent=%llu actual_hz=%.6f elapsed_s=%.6f\n", static_cast<unsigned long long>(schedule.PublishedCount()), schedule.ActualHz(), schedule.ElapsedSeconds());
  tb::CpuSample t1 = tb::SampleCpu();
  double cpu = (t1.user_s - t0.user_s) + (t1.sys_s - t0.sys_s);
  std::printf("[img_ros2_pub] cpu=%.2fs rss=%lluKB %ux%u\n", cpu,
              static_cast<unsigned long long>(tb::ReadVmHWMKB()), width, height);
  if (!statsfile.empty()) {
    tb::PubStatsFile().Save(statsfile, cpu, 0.0, tb::ReadVmHWMKB());
  }
  rclcpp::shutdown();
  return 0;
}
