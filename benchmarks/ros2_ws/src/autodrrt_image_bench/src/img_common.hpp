#ifndef AUTODRRT_IMAGE_BENCH_IMG_COMMON_HPP_
#define AUTODRRT_IMAGE_BENCH_IMG_COMMON_HPP_

// sensor_msgs/msg/Image helpers for the Autoware-shape camera bench.
//
// Shape mirrors a typical Autoware camera driver output: rgb8/bgr8 3-channel
// image, step = width * 3, no padding.
//
// Timestamp / seq placement mirrors the lidar bench:
//  * latency: header.stamp = system_clock::now() at publish;
//  * loss/ooo: frame_id = "img_bench_seq_<seq>".

#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>

#include "sensor_msgs/msg/image.hpp"
#include "std_msgs/msg/header.hpp"

namespace img {

inline uint64_t NowNs() {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::system_clock::now().time_since_epoch())
          .count());
}

inline void SetStamp(sensor_msgs::msg::Image& msg, uint64_t ns) {
  msg.header.stamp.sec = static_cast<int32_t>(ns / 1000000000ULL);
  msg.header.stamp.nanosec = static_cast<uint32_t>(ns % 1000000000ULL);
}

inline uint64_t StampNs(const sensor_msgs::msg::Image& msg) {
  return static_cast<uint64_t>(static_cast<uint32_t>(msg.header.stamp.sec)) *
             1000000000ULL +
         static_cast<uint64_t>(msg.header.stamp.nanosec);
}

inline void SetSeqMarker(sensor_msgs::msg::Image& msg, uint64_t seq) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "img_bench_seq_%llu",
                static_cast<unsigned long long>(seq));
  msg.header.frame_id = buf;
}

inline uint64_t SeqMarker(const sensor_msgs::msg::Image& msg) {
  const std::string& fid = msg.header.frame_id;
  const std::string prefix = "img_bench_seq_";
  if (fid.compare(0, prefix.size(), prefix) != 0) {
    return 0;
  }
  return std::strtoull(fid.c_str() + prefix.size(), nullptr, 10);
}

// Build an rgb8 image with a gradient pattern. step = width * 3.
inline void BuildImage(sensor_msgs::msg::Image& msg, uint32_t width,
                       uint32_t height, const std::string& encoding,
                       uint64_t seq) {
  msg.width = width;
  msg.height = height;
  msg.encoding = encoding;
  msg.is_bigendian = false;
  msg.step = width * 3;  // rgb8 / bgr8
  msg.data.resize(static_cast<size_t>(msg.step) * msg.height);

  // Cheap but non-trivial pattern: horizontal gradient + vertical ramp.
  // Avoids pathological DDS compression paths without costing real CPU.
  for (uint32_t y = 0; y < height; ++y) {
    uint8_t* row = msg.data.data() + static_cast<size_t>(y) * msg.step;
    const uint8_t base = static_cast<uint8_t>((y + seq) & 0xff);
    for (uint32_t x = 0; x < width; ++x) {
      uint8_t* p = row + static_cast<size_t>(x) * 3;
      p[0] = static_cast<uint8_t>(base + (x & 0xff));
      p[1] = static_cast<uint8_t>(base + ((x >> 2) & 0xff));
      p[2] = static_cast<uint8_t>(base + ((y >> 2) & 0xff));
    }
  }

  SetStamp(msg, NowNs());
  SetSeqMarker(msg, seq);
}

}  // namespace img

#endif  // AUTODRRT_IMAGE_BENCH_IMG_COMMON_HPP_
