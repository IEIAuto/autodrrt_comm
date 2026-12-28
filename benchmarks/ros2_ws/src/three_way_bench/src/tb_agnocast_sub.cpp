#include <memory>
#include <string>
#include <thread>

#include "agnocast/agnocast.hpp"
#include "rclcpp/rclcpp.hpp"
#include "std_msgs/msg/float64_multi_array.hpp"

#include "autodrrt_comm/bench_common.hpp"

class TbAgnocastSub : public rclcpp::Node {
 public:
  TbAgnocastSub() : Node("tb_agnocast_sub") {
    count_ = static_cast<uint64_t>(declare_parameter<int64_t>("count", 100));
    timeout_s_ = static_cast<uint64_t>(declare_parameter<int64_t>("timeout_s", 60));
    topic_ = declare_parameter<std::string>("topic", "/bench/three_way");
    csv_ = declare_parameter<std::string>("csv", "");
    stats_.label = declare_parameter<std::string>("label", "agnocast");
    statsfile_ = declare_parameter<std::string>("statsfile", "");

    auto group = create_callback_group(rclcpp::CallbackGroupType::MutuallyExclusive);
    agnocast::SubscriptionOptions options;
    options.callback_group = group;
    sub_ = agnocast::create_subscription<std_msgs::msg::Float64MultiArray>(
        this, topic_, 10,
        std::bind(&TbAgnocastSub::on_message, this, std::placeholders::_1),
        options);

    watchdog_ = std::thread([this] {
      for (uint64_t i = 0; i < timeout_s_ * 10 && rclcpp::ok(); ++i) {
        if (tb::StopFlag().load()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
      if (rclcpp::ok()) rclcpp::shutdown();
    });
    watchdog_.detach();
  }

 private:
  void on_message(
      const agnocast::ipc_shared_ptr<std_msgs::msg::Float64MultiArray>& msg) {
    if (msg->data.size() < 2 || msg->data[0] == 0.0) return;
    uint64_t rx = tb::NowNs();
    stats_.message_bytes = msg->data.size() * sizeof(double);
    stats_.Record((static_cast<double>(rx) - msg->data[0]) / 1000.0, rx,
                  msg->data[1]);
    if (stats_.Received() >= count_) {
      finalize();
      rclcpp::shutdown();
    }
  }

  void finalize() {
    if (finalized_) return;
    finalized_ = true;
    if (!statsfile_.empty()) stats_.pub.Load(statsfile_, 3000);
    tb::CpuSample t1 = tb::SampleCpu();
    stats_.cpu_user_s = t1.user_s - t0_.user_s;
    stats_.cpu_sys_s = t1.sys_s - t0_.sys_s;
    stats_.wall_s = (t1.wall_ns - t0_.wall_ns) / 1e9;
    stats_.rss_kb = tb::ReadVmHWMKB();
    stats_.PrintSummary();
    if (!csv_.empty()) stats_.WriteCsvRow(csv_);
  }

  uint64_t count_, timeout_s_;
  bool finalized_{false};
  std::string topic_, csv_, statsfile_;
  tb::Stats stats_;
  tb::CpuSample t0_ = tb::SampleCpu();
  agnocast::Subscription<std_msgs::msg::Float64MultiArray>::SharedPtr sub_;
  std::thread watchdog_;
};

int main(int argc, char** argv) {
  rclcpp::init(argc, argv);
  tb::InstallStopHandler();
  agnocast::SingleThreadedAgnocastExecutor executor;
  auto node = std::make_shared<TbAgnocastSub>();
  executor.add_node(node);
  executor.spin();
  if (rclcpp::ok()) rclcpp::shutdown();
  return 0;
}
