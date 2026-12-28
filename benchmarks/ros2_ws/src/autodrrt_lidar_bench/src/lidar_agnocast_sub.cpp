// Agnocast PointCloud2 subscriber.
//
//   lidar_agnocast_sub <count> <timeout_s> <topic> <csv> [label] [statsfile]

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

#include "agnocast/agnocast.hpp"
#include "rclcpp/rclcpp.hpp"

#include "pc2_common.hpp"
#include "autodrrt_comm/bench_common.hpp"

class LidarAgnocastSub : public rclcpp::Node {
 public:
  LidarAgnocastSub(uint64_t count, uint64_t timeout_s, std::string topic,
                   std::string csv, std::string label, std::string statsfile)
      : Node("lidar_agnocast_sub"),
        count_(count),
        timeout_s_(timeout_s),
        topic_(std::move(topic)),
        csv_(std::move(csv)),
        statsfile_(std::move(statsfile)) {
    stats_.label = std::move(label);

    auto group =
        create_callback_group(rclcpp::CallbackGroupType::MutuallyExclusive);
    agnocast::SubscriptionOptions options;
    options.callback_group = group;
    sub_ = agnocast::create_subscription<sensor_msgs::msg::PointCloud2>(
        this, topic_, 10,
        std::bind(&LidarAgnocastSub::on_message, this, std::placeholders::_1),
        options);

    watchdog_ = std::thread([this] {
      for (uint64_t i = 0; i < timeout_s_ * 10 && rclcpp::ok(); ++i) {
        if (tb::StopFlag().load() || stats_.Received() >= count_) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
      if (rclcpp::ok()) rclcpp::shutdown();
    });
    watchdog_.detach();
  }

 private:
  void on_message(
      const agnocast::ipc_shared_ptr<sensor_msgs::msg::PointCloud2>& msg) {
    uint64_t rx = pc2::NowNs();
    stats_.message_bytes = msg->data.size();
    stats_.Record(static_cast<double>(rx - pc2::StampNs(*msg)) / 1000.0, rx,
                  static_cast<double>(pc2::SeqMarker(*msg)));
    if (stats_.Received() >= count_) {
      finalize();
      if (rclcpp::ok()) rclcpp::shutdown();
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
  agnocast::Subscription<sensor_msgs::msg::PointCloud2>::SharedPtr sub_;
  std::thread watchdog_;
};

int main(int argc, char** argv) {
  if (argc < 5) {
    std::fprintf(stderr,
                 "usage: %s <count> <timeout_s> <topic> <csv> [label] [statsfile]\n",
                 argv[0]);
    return 2;
  }
  rclcpp::init(argc, argv);
  tb::InstallStopHandler();
  agnocast::SingleThreadedAgnocastExecutor executor;
  auto node = std::make_shared<LidarAgnocastSub>(
      std::strtoull(argv[1], nullptr, 10), std::strtoull(argv[2], nullptr, 10),
      argv[3], argv[4], argc > 5 ? argv[5] : "lidar_agnocast",
      argc > 6 ? argv[6] : "");
  executor.add_node(node);
  executor.spin();
  if (rclcpp::ok()) rclcpp::shutdown();
  return 0;
}
