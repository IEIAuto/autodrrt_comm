#include "autodrrt_comm/autodrrt_comm.hpp"
#include "sensor_msgs/msg/laser_scan.hpp"
#include "sensor_msgs/msg/image.hpp"
#include "sensor_msgs/msg/point_cloud2.hpp"
#include "sensor_msgs/msg/imu.hpp"
#include "std_msgs/msg/float64_multi_array.hpp"
#include "std_msgs/msg/string.hpp"
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

template<class T> void Fill(T&, int);
template<> void Fill(std_msgs::msg::String& msg, int i) {
  msg.data = std::to_string(i) + ":" + std::string(8192, static_cast<char>('a' + i % 26));
}
template<> void Fill(sensor_msgs::msg::LaserScan& msg, int i) {
  msg.header.frame_id = "laser_" + std::to_string(i);
  msg.header.stamp.sec = i;
  msg.ranges.resize(4096); msg.intensities.resize(4096);
  for (size_t j = 0; j < msg.ranges.size(); ++j) {
    msg.ranges[j] = static_cast<float>(i) + static_cast<float>(j) / 4;
    msg.intensities[j] = static_cast<float>(j) / 2;
  }
}
template<> void Fill(std_msgs::msg::Float64MultiArray& msg, int i) {
  msg.layout.data_offset = i;
  msg.layout.dim.resize(1); msg.layout.dim[0].label = "dimension_" + std::to_string(i);
  msg.layout.dim[0].size = 2048; msg.layout.dim[0].stride = 2048;
  msg.data.resize(2048);
  for (size_t j = 0; j < msg.data.size(); ++j) msg.data[j] = i + static_cast<double>(j) / 4;
}
template<> void Fill(sensor_msgs::msg::Image& msg, int i) {
  msg.header.frame_id = "camera_" + std::to_string(i); msg.header.stamp.sec = i;
  msg.width = 64; msg.height = 64; msg.step = 192; msg.encoding = "rgb8";
  msg.data.resize(msg.step * msg.height);
  for (size_t j = 0; j < msg.data.size(); ++j) msg.data[j] = static_cast<uint8_t>((i + j) % 251);
}
template<> void Fill(sensor_msgs::msg::PointCloud2& msg, int i) {
  msg.header.frame_id = "cloud_" + std::to_string(i); msg.header.stamp.sec = i;
  msg.width = 1024; msg.height = 1; msg.point_step = 4; msg.row_step = 4096;
  msg.is_dense = true; msg.fields.resize(1); msg.fields[0].name = "intensity";
  msg.fields[0].datatype = 7; msg.fields[0].count = 1;
  msg.data.resize(msg.row_step);
  for (size_t j = 0; j < msg.data.size(); ++j) msg.data[j] = static_cast<uint8_t>((i + j) % 251);
}
template<> void Fill(sensor_msgs::msg::Imu& msg, int i) {
  msg.header.frame_id = "imu_" + std::to_string(i); msg.header.stamp.sec = i;
  msg.orientation.w = 1; msg.angular_velocity.x = i; msg.linear_acceleration.z = 9.75;
  for (size_t j = 0; j < 9; ++j) {
    msg.orientation_covariance[j] = i + j;
    msg.angular_velocity_covariance[j] = i + 2 * j;
    msg.linear_acceleration_covariance[j] = i + 3 * j;
  }
}
template<class T> int Run(const std::string& mode, const std::string& topic,
                          int count, const std::string& output) {
  if (mode == "send") {
    auto pub = autodrrt_comm::create_publisher<T>(topic);
    std::cout << "READY send" << std::endl;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    for (int i = 0; i < count; ++i) {
      auto loan = pub->borrow_loaned_message();
      if (!loan) throw std::runtime_error("fixture borrow failed");
      Fill(*loan, i);
      pub->publish(std::move(loan));
      std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    return 0;
  }
  std::atomic<int> received{0}, bad{0};
  autodrrt_comm::ipc_shared_ptr<const T> held;
  autodrrt_comm::Options options;
  if (mode == "hold") options.block_num = 1;
  auto sub = autodrrt_comm::create_subscription<T>(topic,
    [&](const autodrrt_comm::ipc_shared_ptr<const T>& msg) {
      const auto index = received.fetch_add(1);
      T expected; Fill(expected, index);
      if (*msg != expected) ++bad;
      if (mode == "hold") held = msg;
    }, options);
  std::cout << "READY recv" << std::endl;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
  while (received < count && std::chrono::steady_clock::now() < deadline)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  if (mode == "hold") std::this_thread::sleep_for(std::chrono::seconds(3));
  sub.reset();
  std::ofstream report(output);
  report << "{\"received\":" << received << ",\"bad\":" << bad << "}\n";
  return received == count && bad == 0 ? 0 : 2;
}
int main(int argc, char** argv) {
  try {
    if (argc != 6) return 1;
    const auto count = std::stoi(argv[4]);
    if (std::string(argv[3]) == "string")
      return Run<std_msgs::msg::String>(argv[1], argv[2], count, argv[5]);
    if (std::string(argv[3]) == "array")
      return Run<std_msgs::msg::Float64MultiArray>(argv[1], argv[2], count, argv[5]);
    if (std::string(argv[3]) == "image")
      return Run<sensor_msgs::msg::Image>(argv[1], argv[2], count, argv[5]);
    if (std::string(argv[3]) == "cloud")
      return Run<sensor_msgs::msg::PointCloud2>(argv[1], argv[2], count, argv[5]);
    if (std::string(argv[3]) == "imu")
      return Run<sensor_msgs::msg::Imu>(argv[1], argv[2], count, argv[5]);
    return Run<sensor_msgs::msg::LaserScan>(argv[1], argv[2], count, argv[5]);
  } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
