#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "autodrrt_comm/autodrrt_comm.hpp"
#include "std_msgs/msg/float64_multi_array.hpp"

#include "autodrrt_comm/bench_common.hpp"

int main(int argc, char** argv) {
  tb::InstallStopHandler();
  tb::CpuSample t0 = tb::SampleCpu();
  uint64_t fill_ns_total = 0;

  uint64_t elements = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 128;
  uint64_t period_ms = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 10;
  uint64_t count = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 100;
  std::string topic = argc > 4 ? argv[4] : "/bench/three_way";
  std::string statsfile = argc > 5 ? argv[5] : "";

  autodrrt_comm::Options opts;
  opts.block_num = 8;
  opts.block_size = (elements * sizeof(double) * 3 / 2 + (4 << 20)) & ~4095ULL;
  auto pub =
      autodrrt_comm::create_publisher<std_msgs::msg::Float64MultiArray>(topic, opts);

  for (uint64_t seq = 0; seq < count && !tb::StopFlag().load(); ++seq) {
    auto loan = pub->borrow_loaned_message();
    if (!loan) {
      std::this_thread::sleep_for(std::chrono::milliseconds(period_ms));
      continue;
    }
    loan->data.resize(elements < 3 ? 3 : elements);
    uint64_t f0 = tb::NowNs();
    tb::FillPayload(loan->data, seq);
    fill_ns_total += tb::NowNs() - f0;
    try {
      pub->publish(std::move(loan));
    } catch (const autodrrt_comm::PublishError& e) {
      std::fprintf(stderr, "[tb_autodrrt_pub] publish failed: %s\n", e.what());
    }
    if (period_ms > 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(period_ms));
    }
  }

  tb::CpuSample t1 = tb::SampleCpu();
  double cpu = (t1.user_s - t0.user_s) + (t1.sys_s - t0.sys_s);
  double fill_us = fill_ns_total / static_cast<double>(count ? count : 1) / 1000.0;
  std::printf("[tb_autodrrt_pub] cpu=%.2fs fill=%.2fus rss=%lluKB drops=%llu\n",
              cpu, fill_us,
              static_cast<unsigned long long>(tb::ReadVmHWMKB()),
              static_cast<unsigned long long>(pub->DropCount()));
  if (!statsfile.empty()) {
    tb::PubStatsFile().Save(statsfile, cpu, fill_us, tb::ReadVmHWMKB());
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  return 0;
}
