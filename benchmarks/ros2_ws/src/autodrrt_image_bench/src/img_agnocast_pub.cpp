#include "autodrrt_comm/bench_schedule.hpp"
// Agnocast sensor_msgs/msg/Image publisher.
//
//   img_agnocast_pub <width> <height> <period_ms> <count> <topic> [statsfile]

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "agnocast/agnocast.hpp"
#include "rclcpp/rclcpp.hpp"

#include "img_common.hpp"
#include "autodrrt_comm/bench_common.hpp"

class ImgAgnocastPub : public rclcpp::Node {
 public:
  ImgAgnocastPub(uint32_t width, uint32_t height, uint64_t period_ms,
                 uint64_t count, std::string topic, std::string statsfile)
      : Node("img_agnocast_pub"),
        width_(width),
        height_(height),
        period_ms_(period_ms),
        count_(count),
        topic_(std::move(topic)),
        statsfile_(std::move(statsfile)) {
    pub_ = agnocast::create_publisher<sensor_msgs::msg::Image>(this, topic_, 10);
    timer_ = create_wall_timer(
        tb::PublishPeriod(std::max<uint64_t>(period_ms_, 1)),
        std::bind(&ImgAgnocastPub::on_timer, this));
  }

  ~ImgAgnocastPub() { finish(true); }

 private:
  void on_timer() {
    if (seq_ >= count_ || tb::StopFlag().load()) {
      finish(false);
      return;
    }
    auto msg = pub_->borrow_loaned_message();
    uint64_t f0 = img::NowNs();
    img::BuildImage(*msg, width_, height_, "rgb8", seq_);
    fill_ns_total_ += img::NowNs() - f0;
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
    std::printf("[img_agnocast_pub] cpu=%.2fs fill=%.2fus rss=%lluKB %ux%u\n",
                cpu, fill_us,
                static_cast<unsigned long long>(tb::ReadVmHWMKB()), width_,
                height_);
    if (!statsfile_.empty()) {
      tb::PubStatsFile().Save(statsfile_, cpu, fill_us, tb::ReadVmHWMKB());
    }
    if (!dtor && rclcpp::ok()) {
      rclcpp::shutdown();
    }
  }

  uint32_t width_, height_;
  uint64_t period_ms_, count_, seq_{0};
  uint64_t fill_ns_total_{0};
  bool finished_{false};
  std::string topic_, statsfile_;
  tb::CpuSample t0_ = tb::SampleCpu();
  agnocast::Publisher<sensor_msgs::msg::Image>::SharedPtr pub_;
  rclcpp::TimerBase::SharedPtr timer_;
};

int main(int argc, char** argv) {
  if (argc < 6) {
    std::fprintf(stderr,
                 "usage: %s <width> <height> <period_ms> <count> <topic> "
                 "[statsfile]\n",
                 argv[0]);
    return 2;
  }
  rclcpp::init(argc, argv);
  tb::InstallStopHandler();
  agnocast::SingleThreadedAgnocastExecutor executor;
  auto node = std::make_shared<ImgAgnocastPub>(
      std::strtoul(argv[1], nullptr, 10), std::strtoul(argv[2], nullptr, 10),
      std::strtoull(argv[3], nullptr, 10), std::strtoull(argv[4], nullptr, 10),
      argv[5], argc > 6 ? argv[6] : "");
  executor.add_node(node);
  executor.spin();
  if (rclcpp::ok()) rclcpp::shutdown();
  return 0;
}
