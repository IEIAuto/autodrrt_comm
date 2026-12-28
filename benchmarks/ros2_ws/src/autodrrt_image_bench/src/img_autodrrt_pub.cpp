#include "autodrrt_comm/bench_schedule.hpp"
// autodrrt_comm sensor_msgs/msg/Image publisher (zero-copy, shm).
//
//   img_autodrrt_pub <width> <height> <period_ms> <count> <topic> [statsfile]

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "autodrrt_comm/autodrrt_comm.hpp"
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

  autodrrt_comm::Options opts;
  opts.block_num = 8;
  const uint64_t payload = static_cast<uint64_t>(width) * height * 3 + 4096;
  opts.block_size = ((payload * 3 / 2) + (4 << 20)) & ~4095ULL;

  auto pub = autodrrt_comm::create_publisher<sensor_msgs::msg::Image>(topic, opts);

  uint64_t fill_ns_total = 0;
  tb::PublishSchedule schedule(period_ms);
  for (uint64_t seq = 0; seq < count && !tb::StopFlag().load(); ++seq) {
    auto loan = pub->borrow_loaned_message();
    if (!loan) {
      schedule.WaitNext();
      continue;
    }
    uint64_t f0 = img::NowNs();
    img::BuildImage(*loan, width, height, "rgb8", seq);
    fill_ns_total += img::NowNs() - f0;
    try {
      pub->publish(std::move(loan));
      schedule.MarkPublished();
    } catch (const autodrrt_comm::PublishError& e) {
      std::fprintf(stderr, "[img_autodrrt_pub] publish failed: %s\n", e.what());
    }
    schedule.WaitNext();
  }

  std::printf("[schedule] sent=%llu actual_hz=%.6f elapsed_s=%.6f\n", static_cast<unsigned long long>(schedule.PublishedCount()), schedule.ActualHz(), schedule.ElapsedSeconds());
  tb::CpuSample t1 = tb::SampleCpu();
  double cpu = (t1.user_s - t0.user_s) + (t1.sys_s - t0.sys_s);
  double fill_us =
      fill_ns_total / static_cast<double>(count ? count : 1) / 1000.0;
  std::printf("[img_autodrrt_pub] cpu=%.2fs fill=%.2fus rss=%lluKB "
              "drops=%llu %ux%u\n",
              cpu, fill_us, static_cast<unsigned long long>(tb::ReadVmHWMKB()),
              static_cast<unsigned long long>(pub->DropCount()),
              width, height);
  if (!statsfile.empty()) {
    tb::PubStatsFile().Save(statsfile, cpu, fill_us, tb::ReadVmHWMKB());
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  return 0;
}
