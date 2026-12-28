#include "autodrrt_comm/bench_schedule.hpp"
#include "tb_topic.hpp"
#include <chrono>
#include <memory>
#include <string>
#include <thread>

#include "rclcpp/rclcpp.hpp"
#include "std_msgs/msg/float64_multi_array.hpp"

#include "autodrrt_comm/bench_common.hpp"

int main(int argc, char** argv) {
  tb::CpuSample t0 = tb::SampleCpu();
  uint64_t fill_ns_total = 0;
  rclcpp::init(argc, argv);
  tb::InstallStopHandler();

  uint64_t elements = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 128;
  uint64_t period_ms = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 10;
  uint64_t count = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 100;
  std::string topic = argc > 4 ? argv[4] : TB_DEFAULT_TOPIC;
  std::string statsfile = argc > 5 ? argv[5] : "";

  auto node = rclcpp::Node::make_shared("tb_ros2_pub");
  auto pub = node->create_publisher<std_msgs::msg::Float64MultiArray>(topic, 10);

  std_msgs::msg::Float64MultiArray msg;
  msg.data.resize(elements < 3 ? 3 : elements);
  for (uint64_t i = 0; i < 20 && rclcpp::ok(); ++i) {
    pub->publish(msg);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }

  tb::PublishSchedule schedule(period_ms);
  for (uint64_t seq = 0; seq < count && !tb::StopFlag().load() && rclcpp::ok(); ++seq) {
    uint64_t f0 = tb::NowNs();
    tb::FillPayload(msg.data, seq);
    fill_ns_total += tb::NowNs() - f0;
    pub->publish(msg);
    schedule.WaitNext();
  }

  std::printf("[schedule] sent=%llu actual_hz=%.6f elapsed_s=%.6f\n", static_cast<unsigned long long>(schedule.PublishedCount()), schedule.ActualHz(), schedule.ElapsedSeconds());
  tb::CpuSample t1 = tb::SampleCpu();
  double cpu = (t1.user_s - t0.user_s) + (t1.sys_s - t0.sys_s);
  double fill_us = fill_ns_total / static_cast<double>(count ? count : 1) / 1000.0;
  std::printf("[tb_ros2_pub] cpu=%.2fs fill=%.2fus rss=%lluKB\n", cpu, fill_us,
              static_cast<unsigned long long>(tb::ReadVmHWMKB()));
  if (!statsfile.empty()) {
    tb::PubStatsFile().Save(statsfile, cpu, fill_us, tb::ReadVmHWMKB());
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  rclcpp::shutdown();
  return 0;
}
