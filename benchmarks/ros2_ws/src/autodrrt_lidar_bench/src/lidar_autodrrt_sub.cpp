// autodrrt_comm PointCloud2 subscriber (zero-copy).
//
//   lidar_autodrrt_sub <count> <timeout_s> <topic> <csv> [label] [statsfile] [block_size]

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>

#include "autodrrt_comm/autodrrt_comm.hpp"
#include "pc2_common.hpp"
#include "autodrrt_comm/bench_common.hpp"

int main(int argc, char** argv) {
  tb::InstallStopHandler();
  tb::CpuSample t0 = tb::SampleCpu();

  uint64_t count = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 100;
  uint64_t timeout_s = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 60;
  std::string topic = argc > 3 ? argv[3] : "/bench/lidar_pc2";
  std::string csv = argc > 4 ? argv[4] : "";
  std::string label = argc > 5 ? argv[5] : "lidar_autodrrt";
  std::string statsfile = argc > 6 ? argv[6] : "";
  uint64_t block_size = argc > 7 ? std::strtoull(argv[7], nullptr, 10) : 0;

  tb::Stats stats;
  stats.label = label;
  std::mutex m;
  std::condition_variable cv;
  bool done = false;

  autodrrt_comm::Options opts;
  opts.block_num = 8;
  opts.block_size = block_size ? block_size : (64 << 20);

  auto sub = autodrrt_comm::create_subscription<sensor_msgs::msg::PointCloud2>(
      topic,
      [&](const autodrrt_comm::ipc_shared_ptr<
          const sensor_msgs::msg::PointCloud2>& msg) {
        uint64_t rx = pc2::NowNs();
        stats.message_bytes = msg->data.size();
        stats.Record(static_cast<double>(rx - pc2::StampNs(*msg)) / 1000.0,
                     rx, static_cast<double>(pc2::SeqMarker(*msg)));
        if (stats.Received() >= count) {
          std::lock_guard<std::mutex> lk(m);
          done = true;
          cv.notify_all();
        }
      },
      opts);

  std::unique_lock<std::mutex> lk(m);
  auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_s);
  while (!done && !tb::StopFlag().load() &&
         std::chrono::steady_clock::now() < deadline) {
    cv.wait_for(lk, std::chrono::milliseconds(200));
  }

  if (!statsfile.empty()) {
    stats.pub.Load(statsfile, 3000);
  }
  tb::CpuSample t1 = tb::SampleCpu();
  stats.cpu_user_s = t1.user_s - t0.user_s;
  stats.cpu_sys_s = t1.sys_s - t0.sys_s;
  stats.wall_s = (t1.wall_ns - t0.wall_ns) / 1e9;
  stats.rss_kb = tb::ReadVmHWMKB();
  stats.PrintSummary();
  if (!csv.empty()) {
    stats.WriteCsvRow(csv);
  }
  return 0;
}
