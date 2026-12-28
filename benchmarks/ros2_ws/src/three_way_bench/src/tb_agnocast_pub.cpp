#include "autodrrt_comm/bench_schedule.hpp"
#include <chrono>
#include <memory>
#include <string>

#include "agnocast/agnocast.hpp"
#include "rclcpp/rclcpp.hpp"
#include "std_msgs/msg/float64_multi_array.hpp"

#include "autodrrt_comm/bench_common.hpp"

class TbAgnocastPub : public rclcpp::Node {
 public:
  TbAgnocastPub() : Node("tb_agnocast_pub") {
    elements_ = declare_parameter<int64_t>("elements", 128);
    count_ = declare_parameter<int64_t>("count", 100);
    period_ms_ = declare_parameter<int64_t>("period_ms", 10);
    topic_ = declare_parameter<std::string>("topic", "/bench/three_way");
    statsfile_ = declare_parameter<std::string>("statsfile", "");

    pub_ = agnocast::create_publisher<std_msgs::msg::Float64MultiArray>(
        this, topic_, 10);
    timer_ = create_wall_timer(
        tb::PublishPeriod(std::max<int64_t>(period_ms_, 1)),
        std::bind(&TbAgnocastPub::on_timer, this));
  }

 private:
  void on_timer() {
    if (seq_ >= count_ || tb::StopFlag().load()) {
      finish();
      return;
    }
    auto msg = pub_->borrow_loaned_message();
    msg->data.resize(static_cast<size_t>(elements_ < 3 ? 3 : elements_));
    uint64_t f0 = tb::NowNs();
    tb::FillPayload(msg->data, static_cast<uint64_t>(seq_));
    fill_ns_total_ += tb::NowNs() - f0;
    pub_->publish(std::move(msg));
    ++seq_;
  }

  void finish() {
    timer_->cancel();
    tb::CpuSample t1 = tb::SampleCpu();
    double cpu = (t1.user_s - t0_.user_s) + (t1.sys_s - t0_.sys_s);
    double fill_us = fill_ns_total_ / static_cast<double>(count_) / 1000.0;
    std::printf("[tb_agnocast_pub] cpu=%.2fs fill=%.2fus rss=%lluKB\n", cpu,
                fill_us,
                static_cast<unsigned long long>(tb::ReadVmHWMKB()));
    if (!statsfile_.empty()) {
      tb::PubStatsFile().Save(statsfile_, cpu, fill_us, tb::ReadVmHWMKB());
    }
    rclcpp::shutdown();
  }

  int64_t elements_, count_, period_ms_, seq_{0};
  uint64_t fill_ns_total_{0};
  std::string topic_, statsfile_;
  tb::CpuSample t0_ = tb::SampleCpu();
  agnocast::Publisher<std_msgs::msg::Float64MultiArray>::SharedPtr pub_;
  rclcpp::TimerBase::SharedPtr timer_;
};

int main(int argc, char** argv) {
  rclcpp::init(argc, argv);
  tb::InstallStopHandler();
  agnocast::SingleThreadedAgnocastExecutor executor;
  auto node = std::make_shared<TbAgnocastPub>();
  executor.add_node(node);
  executor.spin();
  rclcpp::shutdown();
  return 0;
}
