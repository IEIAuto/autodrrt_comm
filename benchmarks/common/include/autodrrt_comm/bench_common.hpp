#ifndef AUTODRRT_COMM_BENCH_COMMON_HPP_
#define AUTODRRT_COMM_BENCH_COMMON_HPP_

// Canonical, installable copy of the benchmark helpers shared by
// autodrrt_comm/samples/bench_* and three_way_bench/tb_*.
//
// P2 changes vs the previous per-package duplicates:
//  * FillPayload() memcpy's from a thread-local pre-filled tile instead of
//    per-element std::fill —- publisher fill cost stops dominating the
//    "burst throughput" measurement and the bench becomes transport-bound.
//  * CSV gains an rx_thr_mibs column computed subscriber-side as
//    count*size / (last_rx - first_rx), giving an end-to-end throughput
//    that is directly comparable across paths.
//  * The header is installed with libautodrrt_comm; out-of-tree benches
//    only need find_package(autodrrt_comm).

#include <sys/resource.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace tb {

inline uint64_t NowNs() {
  return static_cast<uint64_t>(
      std::chrono::steady_clock::now().time_since_epoch().count());
}

// Graceful-stop support: SIGINT/SIGTERM set a flag so binaries can flush
// summaries and clean up instead of dying instantly.
inline std::atomic<bool>& StopFlag() {
  static std::atomic<bool> flag{false};
  return flag;
}
inline void InstallStopHandler() {
  std::signal(SIGINT, [](int) { StopFlag().store(true); });
  std::signal(SIGTERM, [](int) { StopFlag().store(true); });
}

// 8 MiB .bss tile of constant pattern. Lives in the binary's data segment,
// NOT in any heap — a heap-allocated tile created inside a heaphook borrow
// window would point into shared memory and crash at thread exit when its
// destructor called free() on an arena pointer.
inline const double* PrefillTile(size_t* tile_len) {
  static double tile[1 << 20];        // 8 MiB in .bss, zero pages until used
  static std::once_flag once;
  std::call_once(once, [] {
    for (size_t i = 0; i < (1 << 20); ++i) tile[i] = 42.0;
  });
  *tile_len = 1 << 20;
  return tile;
}

// Cheap fill: memcpy the pre-built tile (transport-bound, like Agnocast's
// bench), then stamp seq + timestamp in slots the subscriber actually reads.
inline void FillPayload(std::vector<double>& data, uint64_t seq) {
  if (data.size() < 2) return;
  size_t tile_len = 0;
  const double* tile = PrefillTile(&tile_len);
  size_t copied = 0;
  while (copied < data.size()) {
    const size_t chunk = std::min(tile_len, data.size() - copied);
    std::memcpy(data.data() + copied, tile, chunk * sizeof(double));
    copied += chunk;
  }
  data[1] = static_cast<double>(seq);
  data[0] = static_cast<double>(NowNs());
}

struct CpuSample {
  double user_s{0}, sys_s{0};
  uint64_t wall_ns{0};
};

inline CpuSample SampleCpu() {
  CpuSample s;
  struct rusage ru {};
  if (getrusage(RUSAGE_SELF, &ru) == 0) {
    s.user_s = ru.ru_utime.tv_sec + ru.ru_utime.tv_usec / 1e6;
    s.sys_s = ru.ru_stime.tv_sec + ru.ru_stime.tv_usec / 1e6;
  }
  s.wall_ns = NowNs();
  return s;
}

inline uint64_t ReadVmHWMKB() {
  std::ifstream f("/proc/self/status");
  std::string line;
  while (std::getline(f, line)) {
    if (line.rfind("VmHWM:", 0) == 0) {
      return std::strtoull(line.c_str() + 6, nullptr, 10);
    }
  }
  return 0;
}

struct PubStatsFile {
  double cpu_s{-1}, fill_us{-1};
  uint64_t rss_kb{0};
  bool Load(const std::string& path, int max_wait_ms) {
    for (int waited = 0; waited < max_wait_ms; waited += 50) {
      std::ifstream f(path);
      if (f) {
        f >> cpu_s >> fill_us >> rss_kb;
        if (cpu_s >= 0) {
          return true;
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return false;
  }
  void Save(const std::string& path, double cpu, double fill, uint64_t rss) {
    std::ofstream f(path, std::ios::trunc);
    if (f) {
      f << cpu << " " << fill << " " << rss << "\n";
    }
  }
};

struct Stats {
  // Bounded-memory statistics for long-run stability:
  // - avg/jitter use Welford running estimators over ALL samples;
  // - percentiles come from a ring of the most recent BENCH_STATS_RING
  //   samples (default 262144 = 2 MiB). Short runs keep every sample,
  //   so results match the unbounded version exactly.
  std::string label;
  uint64_t message_bytes{0};
  std::vector<double> latency_us;  // ring buffer of recent samples
  uint64_t first_rx_ns{0}, last_rx_ns{0};
  uint64_t gaps{0}, ooo{0};
  double last_seq{-1};
  double cpu_user_s{-1}, cpu_sys_s{-1}, wall_s{-1};
  uint64_t rss_kb{0};
  PubStatsFile pub;

  uint64_t total_count{0};
  uint64_t ring_cap{0};
  uint64_t ring_idx{0};
  double run_sum{0};
  double run_m2{0};
  std::ofstream rx_log;  // optional per-message log (BENCH_RX_LOG=path)

  Stats() {
    const char* e = std::getenv("BENCH_STATS_RING");
    uint64_t cap = (e && *e) ? std::strtoull(e, nullptr, 10) : 262144;
    ring_cap = cap < 1024 ? 1024 : cap;
    latency_us.reserve(ring_cap < 65536 ? ring_cap : 65536);
    const char* rxp = std::getenv("BENCH_RX_LOG");
    if (rxp && *rxp) {
      rx_log.open(rxp, std::ios::out);
      if (rx_log.is_open()) rx_log << "seq,rx_ns,latency_us\n";
    }
  }

  uint64_t Received() const { return total_count; }

  void Record(double lat_us, uint64_t rx_ns, double seq) {
    if (first_rx_ns == 0) first_rx_ns = rx_ns;
    last_rx_ns = rx_ns;
    total_count++;
    if (total_count == 1) {
      run_sum = lat_us;
    } else {
      double prev_mean = run_sum / static_cast<double>(total_count - 1);
      run_sum += lat_us;
      double new_mean = run_sum / static_cast<double>(total_count);
      run_m2 += (lat_us - prev_mean) * (lat_us - new_mean);
    }
    if (latency_us.size() < ring_cap) {
      latency_us.push_back(lat_us);
    } else {
      latency_us[ring_idx % ring_cap] = lat_us;
    }
    ring_idx++;
    if (rx_log.is_open()) {
      rx_log << static_cast<uint64_t>(seq) << "," << rx_ns << "," << lat_us
             << "\n";
      if ((total_count & 0x3ff) == 0) rx_log.flush();
    }
    if (last_seq >= 0) {
      if (seq > last_seq + 1) {
        gaps += static_cast<uint64_t>(seq - last_seq - 1);
      } else if (seq < last_seq) {
        ooo++;
      }
    }
    last_seq = seq;
  }

  double Percentile(double p) const {
    if (latency_us.empty()) return 0.0;
    std::vector<double> s = latency_us;
    std::sort(s.begin(), s.end());
    return s[static_cast<size_t>(p / 100.0 * (s.size() - 1))];
  }

  double Avg() const {
    if (total_count == 0) return 0.0;
    return run_sum / static_cast<double>(total_count);
  }

  // Jitter: std deviation over ALL samples (Welford).
  double Jitter() const {
    if (total_count < 2) return 0.0;
    return std::sqrt(run_m2 / static_cast<double>(total_count));
  }

  double LossPct() const {
    uint64_t expected = total_count + gaps;
    return expected ? 100.0 * static_cast<double>(gaps) / expected : 0.0;
  }

  // ---- derived CPU efficiency columns (#4) -------------------------------
  // Total CPU seconds (user+sys) normalized per received message, in µs.
  // Comparable across different `count` values (raw CPU sums are not).
  double CpuPerMsgUs() const {
    if (total_count == 0 || cpu_user_s < 0 || cpu_sys_s < 0) {
      return 0.0;
    }
    return (cpu_user_s + cpu_sys_s) * 1e6 / static_cast<double>(total_count);
  }

  // Total CPU seconds normalized per delivered MiB of payload, in µs/MiB.
  // This is the transport efficiency: bytes pushed per CPU work. With the
  // same fill cost on every path, differences are the protocol itself.
  double CpuPerMiB() const {
    if (total_count == 0 || message_bytes == 0 || cpu_user_s < 0 ||
        cpu_sys_s < 0) {
      return 0.0;
    }
    const double total_mib =
        static_cast<double>(total_count) * static_cast<double>(message_bytes) /
        1048576.0;
    return (cpu_user_s + cpu_sys_s) * 1e6 / total_mib;
  }

  // End-to-end receive throughput: total payload bytes delivered divided by
  // the wall time between the first and the last received message.
  double RxThroughputMiBs() const {
    if (total_count < 2 || first_rx_ns == 0 || last_rx_ns <= first_rx_ns) {
      return 0.0;
    }
    const double elapsed_s =
        static_cast<double>(last_rx_ns - first_rx_ns) / 1e9;
    return static_cast<double>(total_count) *
           static_cast<double>(message_bytes) / (1048576.0 * elapsed_s);
  }

  void PrintSummary() const {
    std::printf(
        "[%s] count=%llu avg=%.2f jitter=%.2f min=%.2f p50=%.2f p99=%.2f "
        "max=%.2f rx_thr=%.2fMiB/s loss=%.2f%% ooo=%llu sub_cpu=%.2fs "
        "sub_rss=%lluKB pub_cpu=%.2fs pub_fill=%.2fus pub_rss=%lluKB "
        "cpu_per_msg=%.2fus cpu_per_MiB=%.2fus\n",
        label.c_str(), static_cast<unsigned long long>(total_count), Avg(),
        Jitter(), latency_us.empty() ? 0.0 : Percentile(0), Percentile(50),
        Percentile(99), Percentile(100), RxThroughputMiBs(), LossPct(),
        static_cast<unsigned long long>(ooo), cpu_user_s + cpu_sys_s,
        static_cast<unsigned long long>(rss_kb), pub.cpu_s, pub.fill_us,
        static_cast<unsigned long long>(pub.rss_kb), CpuPerMsgUs(),
        CpuPerMiB());
  }

  // 19 columns: the original 17 stay in place; the last two are appended so
  // existing awk/by-name consumers keep working (#4 additions at the tail).
  static std::string CsvHeader() {
    return "path,size_bytes,count,avg_us,jitter_us,min_us,p50_us,p99_us,max_us,"
           "rx_thr_mibs,loss_pct,ooo,sub_cpu_s,sub_rss_kb,pub_cpu_s,pub_fill_us,"
           "pub_rss_kb,sub_cpu_per_msg_us,sub_cpu_per_MiB";
  }

  void WriteCsvRow(const std::string& path) const {
    struct stat st {};
    bool fresh = (stat(path.c_str(), &st) != 0 || st.st_size == 0);
    std::ofstream f(path, std::ios::app);
    if (!f) return;
    if (fresh) f << CsvHeader() << "\n";
    char buf[768];
    std::snprintf(
        buf, sizeof(buf),
        "%s,%llu,%llu,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%llu,%.2f,%llu,"
        "%.2f,%.2f,%llu,%.2f,%.2f",
        label.c_str(), static_cast<unsigned long long>(message_bytes),
        static_cast<unsigned long long>(total_count), Avg(), Jitter(),
        latency_us.empty() ? 0.0 : Percentile(0), Percentile(50),
        Percentile(99), Percentile(100), RxThroughputMiBs(), LossPct(),
        static_cast<unsigned long long>(ooo), cpu_user_s + cpu_sys_s,
        static_cast<unsigned long long>(rss_kb), pub.cpu_s, pub.fill_us,
        static_cast<unsigned long long>(pub.rss_kb), CpuPerMsgUs(),
        CpuPerMiB());
    f << buf << "\n";
  }
};

}  // namespace tb

#endif  // AUTODRRT_COMM_BENCH_COMMON_HPP_
