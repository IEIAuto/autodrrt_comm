#ifndef AUTODRRT_LIDAR_BENCH_PC2_COMMON_HPP_
#define AUTODRRT_LIDAR_BENCH_PC2_COMMON_HPP_

// PointCloud2 helpers for the Autoware-shape lidar bench.
//
// Message shape mirrors Autoware lidar driver output (e.g. Nebula / Velodyne
// drivers): sensor_msgs/msg/PointCloud2 with 4 FLOAT32 fields (x,y,z,intensity),
// point_step=16, row_step = 16 * width, height=1, is_bigendian=false.
//
// Timestamp / seq placement (no payload corruption):
//  * latency: header.stamp is set to std::chrono::system_clock::now() at
//    publish; subscribers compute now - stamp. Same-machine system clock is
//    shared across processes, which is sufficient for same-host benches.
//  * loss/out-of-order: frame_id encodes "pc2_bench_seq_<seq>" so the
//    subscriber can measure gaps without touching the point data.

#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>

#include "sensor_msgs/msg/point_cloud2.hpp"
#include "sensor_msgs/msg/point_field.hpp"
#include "std_msgs/msg/header.hpp"

namespace pc2 {

inline uint64_t NowNs() {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::system_clock::now().time_since_epoch())
          .count());
}

inline void SetStamp(sensor_msgs::msg::PointCloud2& msg, uint64_t ns) {
  msg.header.stamp.sec = static_cast<int32_t>(ns / 1000000000ULL);
  msg.header.stamp.nanosec = static_cast<uint32_t>(ns % 1000000000ULL);
}

inline uint64_t StampNs(const sensor_msgs::msg::PointCloud2& msg) {
  return static_cast<uint64_t>(static_cast<uint32_t>(msg.header.stamp.sec)) *
             1000000000ULL +
         static_cast<uint64_t>(msg.header.stamp.nanosec);
}

inline void SetSeqMarker(sensor_msgs::msg::PointCloud2& msg, uint64_t seq) {
  // Cheap, non-destructive seq marker: frame_id suffix.
  char buf[64];
  std::snprintf(buf, sizeof(buf), "pc2_bench_seq_%llu",
                static_cast<unsigned long long>(seq));
  msg.header.frame_id = buf;
}

inline uint64_t SeqMarker(const sensor_msgs::msg::PointCloud2& msg) {
  const std::string& fid = msg.header.frame_id;
  const std::string prefix = "pc2_bench_seq_";
  if (fid.compare(0, prefix.size(), prefix) != 0) {
    return 0;  // not a bench frame — treat as sequence 0
  }
  return std::strtoull(fid.c_str() + prefix.size(), nullptr, 10);
}

// Fill a PointCloud2 with `n` synthetic XYZI points (point_step=16).
// Uses a trivial repeated pattern; the point payload is transport filler.
inline void BuildPc2(sensor_msgs::msg::PointCloud2& msg, uint64_t n_points,
                     uint64_t seq) {
  msg.fields.resize(4);
  const char* names[4] = {"x", "y", "z", "intensity"};
  for (int i = 0; i < 4; ++i) {
    msg.fields[i].name = names[i];
    msg.fields[i].offset = static_cast<uint32_t>(i * 4);
    msg.fields[i].datatype = sensor_msgs::msg::PointField::FLOAT32;
    msg.fields[i].count = 1;
  }
  msg.height = 1;
  msg.width = static_cast<uint32_t>(n_points);
  msg.point_step = 16;
  msg.row_step = msg.point_step * msg.width;
  msg.is_bigendian = false;
  msg.is_dense = true;
  msg.data.resize(static_cast<size_t>(msg.row_step));

  // Cheap fill: repeated byte pattern (like the .bss tile in bench_common).
  std::memset(msg.data.data(), 0x5a, msg.data.size());
  // Distinct first point so readers can sanity-check the frame.
  if (msg.data.size() >= 16) {
    float v = static_cast<float>(seq % 8192);
    std::memcpy(msg.data.data(), &v, 4);
    std::memcpy(msg.data.data() + 4, &v, 4);
    std::memcpy(msg.data.data() + 8, &v, 4);
    std::memcpy(msg.data.data() + 12, &v, 4);
  }

  SetStamp(msg, NowNs());
  SetSeqMarker(msg, seq);
}

}  // namespace pc2

#endif  // AUTODRRT_LIDAR_BENCH_PC2_COMMON_HPP_
