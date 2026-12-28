#include "autodrrt_comm/bench_schedule.hpp"
// autodrrt_comm PointCloud2 publisher (zero-copy, shm).
//
//   lidar_autodrrt_pub <points> <period_ms> <count> <topic> [statsfile]
//
// The entire message object (header + fields vector + data vector) is built
// inside the heaphook borrow window and lands in shared memory; publish()
// only sends a 24-byte notify.

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "autodrrt_comm/autodrrt_comm.hpp"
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

  autodrrt_comm::Options opts;
  opts.block_num = 8;
  const uint64_t payload = points * 16 + 4096;  // payload + fields/header slack
  opts.block_size = ((payload * 3 / 2) + (4 << 20)) & ~4095ULL;

  auto pub =
      autodrrt_comm::create_publisher<sensor_msgs::msg::PointCloud2>(topic, opts);

  uint64_t fill_ns_total = 0;
  tb::PublishSchedule schedule(period_ms);
  for (uint64_t seq = 0; seq < count && !tb::StopFlag().load(); ++seq) {
    auto loan = pub->borrow_loaned_message();
    if (!loan) {
      schedule.WaitNext();
      continue;
    }
    uint64_t f0 = pc2::NowNs();
    pc2::BuildPc2(*loan, points, seq);
    fill_ns_total += pc2::NowNs() - f0;
    try {
      pub->publish(std::move(loan));
      schedule.MarkPublished();
    } catch (const autodrrt_comm::PublishError& e) {
      std::fprintf(stderr, "[lidar_autodrrt_pub] publish failed: %s\n", e.what());
    }
    schedule.WaitNext();
  }

  std::printf("[schedule] sent=%llu actual_hz=%.6f elapsed_s=%.6f\n", static_cast<unsigned long long>(schedule.PublishedCount()), schedule.ActualHz(), schedule.ElapsedSeconds());
  tb::CpuSample t1 = tb::SampleCpu();
  double cpu = (t1.user_s - t0.user_s) + (t1.sys_s - t0.sys_s);
  double fill_us =
      fill_ns_total / static_cast<double>(count ? count : 1) / 1000.0;
  std::printf("[lidar_autodrrt_pub] cpu=%.2fs fill=%.2fus rss=%lluKB "
              "drops=%llu points=%llu\n",
              cpu, fill_us, static_cast<unsigned long long>(tb::ReadVmHWMKB()),
              static_cast<unsigned long long>(pub->DropCount()),
              static_cast<unsigned long long>(points));
  if (!statsfile.empty()) {
    tb::PubStatsFile().Save(statsfile, cpu, fill_us, tb::ReadVmHWMKB());
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  return 0;
}
