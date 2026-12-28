#include "autodrrt_comm/bench_schedule.hpp"
// Agnocast PointCloud2 publisher.
//
//   lidar_agnocast_pub <points> <period_ms> <count> <topic> [statsfile]
//
// Needs (enforced by the run script):
//   sudo insmod .../agnocast.ko
//   LD_PRELOAD=.../libagnocast_heaphook.so AGNOCAST_BRIDGE_MODE=off

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

#include "agnocast/agnocast.hpp"
#include "rclcpp/rclcpp.hpp"

#include "pc2_common.hpp"
#include "autodrrt_comm/bench_common.hpp"

class LidarAgnocastPub : public rclcpp::Node {
 public:
  LidarAgnocastPub(uint64_t points, uint64_t period_ms, uint64_t count,
                   std::string topic, std::string statsfile)
      : Node("lidar_agnocast_pub"),
        points_(points),
        period_ms_(period_ms),
        count_(count),
        topic_(std::move(topic)),
        statsfile_(std::move(statsfile)) {
    pub_ = agnocast::create_publisher<sensor_msgs::msg::PointCloud2>(
        this, topic_, 10);
    timer_ = create_wall_timer(
        tb::PublishPeriod(std::max<uint64_t>(period_ms_, 1)),
        std::bind(&LidarAgnocastPub::on_timer, this));
  }

  ~LidarAgnocastPub() { finish(true); }

 private:
  void on_timer() {
    if (seq_ >= count_ || tb::StopFlag().load()) {
      finish(false);
      return;
    }
    auto msg = pub_->borrow_loaned_message();
    uint64_t f0 = pc2::NowNs();
    pc2::BuildPc2(*msg, points_, seq_);
    fill_ns_total_ += pc2::NowNs() - f0;
    pub_->publish(std::move(msg));
    ++seq_;
  }

  void finish(bool dtor) {
    if (finished_) return;
    finished_ = true;
    if (timer_) timer_->cancel();
    tb::CpuSample t1 = tb::SampleCpu();
    double cpu = (t1.user_s - t0_.user_s) + (t1.sys_s - t0_.sys_s);
    double fill_us =
        fill_ns_total_ / static_cast<double>(seq_ ? seq_ : 1) / 1000.0;
    std::printf("[lidar_agnocast_pub] cpu=%.2fs fill=%.2fus rss=%lluKB "
                "points=%llu\n", cpu, fill_us,
                static_cast<unsigned long long>(tb::ReadVmHWMKB()),
                static_cast<unsigned long long>(points_));
    if (!statsfile_.empty()) {
      tb::PubStatsFile().Save(statsfile_, cpu, fill_us, tb::ReadVmHWMKB());
    }
    if (!dtor && rclcpp::ok()) {
      rclcpp::shutdown();
    }
  }

  uint64_t points_, period_ms_, count_, seq_{0};
  uint64_t fill_ns_total_{0};
  bool finished_{false};
  std::string topic_, statsfile_;
  tb::CpuSample t0_ = tb::SampleCpu();
  agnocast::Publisher<sensor_msgs::msg::PointCloud2>::SharedPtr pub_;
  rclcpp::TimerBase::SharedPtr timer_;
};

int main(int argc, char** argv) {
  if (argc < 5) {
    std::fprintf(stderr,
                 "usage: %s <points> <period_ms> <count> <topic> [statsfile]\n",
                 argv[0]);
    return 2;
  }
  rclcpp::init(argc, argv);
  tb::InstallStopHandler();
  agnocast::SingleThreadedAgnocastExecutor executor;
  auto node = std::make_shared<LidarAgnocastPub>(
      std::strtoull(argv[1], nullptr, 10), std::strtoull(argv[2], nullptr, 10),
      std::strtoull(argv[3], nullptr, 10), argv[4],
      argc > 5 ? argv[5] : "");
  executor.add_node(node);
  executor.spin();
  if (rclcpp::ok()) rclcpp::shutdown();
  return 0;
}
