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
  rclcpp::init(argc, argv);
  tb::InstallStopHandler();

  uint64_t count = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 100;
  uint64_t timeout_s = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 60;
  std::string topic = argc > 3 ? argv[3] : TB_DEFAULT_TOPIC;
  std::string csv = argc > 4 ? argv[4] : "";
  std::string label = argc > 5 ? argv[5] : "ros2_dds";
  std::string statsfile = argc > 6 ? argv[6] : "";

  tb::Stats stats;
  stats.label = label;

  auto node = rclcpp::Node::make_shared("tb_ros2_sub");
  auto sub = node->create_subscription<std_msgs::msg::Float64MultiArray>(
      topic, 10, [&](const std_msgs::msg::Float64MultiArray& msg) {
        if (msg.data.size() < 2 || msg.data[0] == 0.0) return;
        uint64_t rx = tb::NowNs();
        stats.message_bytes = msg.data.size() * sizeof(double);
        stats.Record((static_cast<double>(rx) - msg.data[0]) / 1000.0, rx,
                     msg.data[1]);
        if (stats.Received() >= count) rclcpp::shutdown();
      });

  auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(timeout_s);
  while (rclcpp::ok() && !tb::StopFlag().load() &&
         std::chrono::steady_clock::now() < deadline) {
    rclcpp::spin_some(node);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }

  if (!statsfile.empty()) stats.pub.Load(statsfile, 3000);
  tb::CpuSample t1 = tb::SampleCpu();
  stats.cpu_user_s = t1.user_s - t0.user_s;
  stats.cpu_sys_s = t1.sys_s - t0.sys_s;
  stats.wall_s = (t1.wall_ns - t0.wall_ns) / 1e9;
  stats.rss_kb = tb::ReadVmHWMKB();
  stats.PrintSummary();
  if (!csv.empty()) stats.WriteCsvRow(csv);
  rclcpp::shutdown();
  return 0;
}
