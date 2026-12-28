// Standalone cross-process zero-copy latency/RSS/CPU sweep (1 KB - 16 MB).
// Uses ONLY the public AutoDRRT_comm SDK header.
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

#include "autodrrt_comm/autodrrt_comm.hpp"

namespace {

struct SweepMsg {
  uint64_t seq{0};
  int64_t send_ns{0};
  std::vector<uint8_t> data;
};

int64_t SteadyNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

double ProcessCpuSeconds() {
  struct rusage ru {};
  if (getrusage(RUSAGE_SELF, &ru) != 0) return 0.0;
  return (ru.ru_utime.tv_sec + ru.ru_utime.tv_usec * 1e-6) +
         (ru.ru_stime.tv_sec + ru.ru_stime.tv_usec * 1e-6);
}

double PeakRssMiB() {
  std::ifstream f("/proc/self/status");
  std::string line;
  while (std::getline(f, line)) {
    if (line.rfind("VmHWM:", 0) == 0) {
      unsigned long kb = 0;
      if (std::sscanf(line.c_str(), "VmHWM: %lu kB", &kb) == 1) {
        return static_cast<double>(kb) / 1024.0;
      }
    }
  }
  struct rusage ru {};
  if (getrusage(RUSAGE_SELF, &ru) == 0) {
    return static_cast<double>(ru.ru_maxrss) / 1024.0;
  }
  return 0.0;
}

uint64_t RoundUpPage(uint64_t n) { return (n + 4095ULL) & ~4095ULL; }

autodrrt_comm::Options MakeOpts(uint64_t payload_bytes, uint64_t block_num) {
  autodrrt_comm::Options opts;
  opts.block_num = block_num;
  const uint64_t wanted = RoundUpPage(payload_bytes + (1ULL << 20));
  opts.block_size = std::max<uint64_t>(wanted, 4ULL << 20);
  opts.overflow = autodrrt_comm::OverflowPolicy::DROP_OLDEST;
  opts.notify_depth = 16;
  return opts;
}

int RunSubscriber(const std::string& topic, uint64_t payload_bytes, int warmup,
                  int count, uint64_t block_num, bool touch_payload) {
  auto opts = MakeOpts(payload_bytes, block_num);
  const int total = warmup + count;
  std::vector<double> latencies_us;
  latencies_us.reserve(static_cast<size_t>(count));
  std::atomic<int> received{0};
  std::atomic<int> bad{0};
  double cpu_start = 0.0;

  auto sub = autodrrt_comm::create_subscription<SweepMsg>(
      topic,
      [&](const autodrrt_comm::ipc_shared_ptr<const SweepMsg>& msg) {
        const int64_t now = SteadyNs();
        const int idx = received.fetch_add(1);
        if (idx == warmup) {
          cpu_start = ProcessCpuSeconds();
        }
        if (msg->data.size() != payload_bytes) {
          bad.fetch_add(1);
        } else if (payload_bytes > 0) {
          const uint8_t expected = static_cast<uint8_t>(msg->seq & 0xFF);
          if (msg->data.front() != expected || msg->data.back() != expected) {
            bad.fetch_add(1);
          }
          if (touch_payload) {
            volatile uint8_t sink = 0;
            for (size_t i = 0; i < payload_bytes; i += 4096) {
              sink ^= msg->data[i];
            }
            (void)sink;
          }
        }
        if (idx >= warmup && idx < total) {
          latencies_us.push_back(static_cast<double>(now - msg->send_ns) / 1000.0);
        }
      },
      opts);

  std::puts("READY");
  std::fflush(stdout);

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(std::max(30, total / 10 + 15));
  while (received.load() < total && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  const double cpu_elapsed = std::max(0.0, ProcessCpuSeconds() - cpu_start);
  const double rss_mb = PeakRssMiB();

  if (latencies_us.empty()) {
    std::fprintf(stderr, "ERROR: no measured messages received (got %d / %d)\n",
                 received.load(), total);
    return 1;
  }

  std::vector<double> sorted = latencies_us;
  std::sort(sorted.begin(), sorted.end());
  const double mean =
      std::accumulate(latencies_us.begin(), latencies_us.end(), 0.0) /
      static_cast<double>(latencies_us.size());
  double var = 0.0;
  for (double v : latencies_us) {
    const double d = v - mean;
    var += d * d;
  }
  const double stddev = std::sqrt(var / static_cast<double>(latencies_us.size()));
  const size_t p50_idx = static_cast<size_t>(0.50 * (sorted.size() - 1));
  const size_t p99_idx = static_cast<size_t>(0.99 * (sorted.size() - 1));
  const double cpu_per_msg_us =
      (cpu_elapsed * 1e6) / static_cast<double>(latencies_us.size());

  std::printf(
      "RESULT payload=%llu count=%zu expected=%d bad=%d mean_us=%.2f p50_us=%.2f "
      "p99_us=%.2f std_us=%.2f sub_cpu_s=%.4f cpu_us_per_msg=%.2f sub_rss_mb=%.2f\n",
      static_cast<unsigned long long>(payload_bytes), latencies_us.size(), count,
      bad.load(), mean, sorted[p50_idx], sorted[p99_idx], stddev, cpu_elapsed,
      cpu_per_msg_us, rss_mb);
  std::fflush(stdout);
  return bad.load() == 0 ? 0 : 2;
}

int RunPublisher(const std::string& topic, uint64_t payload_bytes, int warmup,
                 int count, double hz, uint64_t block_num) {
  auto opts = MakeOpts(payload_bytes, block_num);
  auto pub = autodrrt_comm::create_publisher<SweepMsg>(topic, opts);
  const int total = warmup + count;
  const auto period = std::chrono::nanoseconds(
      static_cast<int64_t>(1e9 / std::max(1.0, hz)));
  auto next_tick = std::chrono::steady_clock::now();

  for (int i = 0; i < total; ++i) {
    auto loan = pub->borrow_loaned_message();
    if (!loan) {
      std::fprintf(stderr, "WARN: borrow_loaned_message empty at %d\n", i);
      continue;
    }
    loan->seq = static_cast<uint64_t>(i + 1);
    loan->data.resize(payload_bytes);
    if (payload_bytes > 0) {
      const uint8_t tag = static_cast<uint8_t>(loan->seq & 0xFF);
      loan->data.front() = tag;
      loan->data.back() = tag;
    }
    loan->send_ns = SteadyNs();
    pub->publish(std::move(loan));
    next_tick += period;
    std::this_thread::sleep_until(next_tick);
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr,
                 "usage: %s <pub|sub> <payload_bytes> [count=200] [hz=100] "
                 "[warmup=20] [block_num=8] [touch=0]\n",
                 argv[0]);
    return 2;
  }
  const std::string role = argv[1];
  const uint64_t payload_bytes = std::strtoull(argv[2], nullptr, 10);
  const int count = argc > 3 ? std::atoi(argv[3]) : 200;
  const double hz = argc > 4 ? std::atof(argv[4]) : 100.0;
  const int warmup = argc > 5 ? std::atoi(argv[5]) : 20;
  const uint64_t block_num = argc > 6 ? std::strtoull(argv[6], nullptr, 10) : 8;
  const bool touch = argc > 7 && std::atoi(argv[7]) != 0;
  const std::string topic = "/bench/zero_copy_sweep";

  try {
    if (role == "sub") {
      return RunSubscriber(topic, payload_bytes, warmup, count, block_num, touch);
    }
    if (role == "pub") {
      return RunPublisher(topic, payload_bytes, warmup, count, hz, block_num);
    }
  } catch (const std::exception& e) {
    std::fprintf(stderr, "ERROR: %s\n", e.what());
    return 1;
  }
  return 2;
}
