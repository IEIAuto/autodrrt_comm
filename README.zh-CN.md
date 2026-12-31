# AutoDRRT_comm（社区版）

本仓库为 [AutoDRRT](https://github.com/IEIAuto/AutoDRRT) 的子仓库。

[English](README.md) | [简体中文](README.zh-CN.md)

**面向 ROS 2、Fast DDS 与 Cyclone DDS 的跨进程纯用户态真零拷贝共享内存发布/订阅中间件——无需自定义内核模块。**

AutoDRRT_comm 使同一主机上的 C++、ROS 2 与 DDS 进程能够直接交换动态大小消息（`std::vector`、`std::string`、`sensor_msgs::msg::Image`、`PointCloud2`、`LaserScan` 等），全程**无负载序列化、无数据拷贝**，并具备进程崩溃自动回收与无泄漏生命周期管理能力。

> **开源与授权说明**：本仓库中的所有外围工具（`autodrrt_comm_monitor`、`autodrrt_comm_bag`）、ROS 2 示例、`rclcpp` 执行器桥接、公开 SDK 头文件与可复现基准测试套件均以 **Apache-2.0 协议开源**（见 [LICENSE](LICENSE)）。核心共享内存运行时库（`libautodrrt_comm.so` 与 `libautodrrt_comm_heaphook.so`）通过 GitHub Releases 以**免费社区版预编译二进制**形式发布（见 [LICENSE-SDK](LICENSE-SDK)）。

---

## 核心特性

- **动态 C++ / ROS 2 / DDS 消息真零拷贝**：消息对象及其动态缓冲区（`std::vector` / `std::string`）直接构造在跨进程统一虚拟地址映射的共享内存 Arena 中，1 KB 至 23 MB+ 实现 **O(1) 级恒定传输延时**。
- **可插拔多中间件通知平面**：所有通知平面共享同一零拷贝共享内存 Arena 与内存块生命周期管理：
  - **POSIX `mqueue` + ROS 2 (`rclcpp_bridge`)** *（社区版内置）*
  - **Fast DDS (3.6.x) 混合通知** *（商业版）* — 共享内存零拷贝负载 + ~32 B `NotifySample` 走 Fast DDS SHM
  - **Cyclone DDS (11.x) 混合通知** *（商业版）* — 共享内存零拷贝负载 + ~36 B `NotifySample` 走 Cyclone DDS
- **GPU 统一内存零拷贝** *（商业版）*：在统一内存 SoC（如 NVIDIA Jetson AGX Orin）上，CUDA 核函数通过 `cudaHostRegisterMapped` 原地读写共享内存负载，覆盖全部三种通知平面（比 `cudaMemcpy H2D + kernel` 快 **2.13×–2.39×**）。
- **纯用户态运行**：无需内核模块，兼容标准 Linux 内核（`x86_64` 与 `aarch64`，包括 NVIDIA Jetson Orin / Thor、地平线 J6、瑞芯微 RK3588）。
- **崩溃安全自动回收**：基于内核租约与健壮元数据恢复机制，发布者或订阅者异常退出或收到 `SIGKILL` 时自动回收资源。
- **完备的可观测性与工具链**：
  - `tools/autodrrt_comm_monitor`：只读 ROS 2 诊断节点（`diagnostic_msgs/DiagnosticArray`），监控内存池使用率、订阅者存活性与分阶段指标。
  - `tools/autodrrt_comm_bag`：基于标准 `rosbag2`（SQLite3 / CDR）录制与回放 AutoDRRT_comm 业务话题。
  - `benchmarks/`：可复现的 1 KB – 16 MB 延时 / P99 / RSS / CPU 扫频测试与 ROS 2 对比基准。

---

## 实测性能参考（真实硬件）

完整 15 档负载扫频、7 类激光雷达/相机场景与测试方法详见 [**docs/BENCHMARKS.md**](docs/BENCHMARKS.md)。

### 1. 多中间件综合对比（NVIDIA Jetson AGX Orin 64 GB）

| 对比组 | 负载 / 场景 | AutoDRRT_comm | 基准方案 | 优势 |
| --- | --- | --- | --- | --- |
| **vs ROS 2 (`rmw_fastrtps`)** *（默认调频）* | 16 MiB 扫频 | **138.1 µs** p50 · 0.01s CPU · 1.7 MB RSS | 27,821 µs p50 · 2.68s CPU · 212.6 MB RSS | **快 201.4×** · RSS 降 125× |
| **vs Agnocast** *（默认调频）* | 16 MiB 扫频 | **138.1 µs** p50 · 1.7 MB RSS（纯用户态） | 497.0 µs p50 · 21.1 MB RSS（需 `agnocast.ko`） | **快 3.6×** · 无内核模块 |
| **vs ROS 2（800W 相机，30 Hz）** *（默认调频）* | 22.9 MB (`rgb8`) | **406.5 µs** p50 · **1.02 ms** p99 | 54.04 ms p50 · 84.62 ms p99 | **快 132.9×** · >30× 帧裕量 |
| **vs Fast DDS 3.6.2 SHM** *（锁频 2.2 GHz）* | 16 MB 扫频 | **108.7 µs** p50 · 0.02s CPU · 16.2 MB RSS | 10,377 µs p50 · 0.58s CPU · 551.1 MB RSS | **快 95.5×** · CPU 降 29× · RSS 降 34× |
| **vs Fast DDS 3.6.2 SHM** *（锁频 2.2 GHz）* | 800W 相机（22 MB） | **273.3 µs** p50 · **490 µs** p99 | 14.91 ms p50 · 29.87 ms p99 | **快 54.5×** · p99 降 61× |
| **vs Cyclone DDS 11 + iceoryx PSMX** *（锁频 2.2 GHz）* | 16 MB 扫频 | **131.4 µs** p50 · 0.02s CPU | 12,224 µs p50 · 1.03s CPU | **快 93.0×** · CPU 降 51.5× |
| **vs Cyclone DDS 11 + iceoryx PSMX** *（锁频 2.2 GHz）* | 800W 相机（22 MB） | **222.6 µs** p50 · **345 µs** p99 · 0.02s CPU | 17.48 ms p50 · 26.45 ms p99 · 1.45s CPU | **快 78.5×** · CPU 降 72.5× |
| **Orin GPU 统一内存零拷贝** | 8 MB（20 轮） | **1.14 ms/轮**（~7.4 GB/s，直读共享内存） | 2.73 ms/轮（~3.1 GB/s，`cudaMemcpy H2D`） | **快 2.39×**（mqueue/Cyclone/Fast DDS 全验证） |

### 2. RK3588 原生实测（Ubuntu 22.04，1 对 1 跨进程，100 Hz）

| 负载大小 | 平均延时 (µs) | P99 延时 (µs) | 订阅端峰值 RSS (MB) | 订阅端 CPU (µs/条) |
| --- | ---: | ---: | ---: | ---: |
| 1 KB | 50.00 | 65.62 | 3.99 | 119.73 |
| 64 KB | 51.68 | 73.79 | 3.99 | 121.26 |
| 1 MB | 58.12 | 81.08 | 3.97 | 130.78 |
| 4 MB | 95.34 | 132.42 | 3.99 | 163.78 |
| 16 MB | 103.71 | 139.12 | 3.98 | 248.97 |

*从 1 KB 到 16 MB，订阅端峰值内存始终稳定在 ~4 MB。*

### 3. NVIDIA Jetson AGX Orin 多订阅者扇出（ROS 2 Humble，v0.5.0 V4）

| 订阅者数 | 发布者数 | 发布 P99 (µs) | 接收 P99 (µs) |
| ---: | ---: | ---: | ---: |
| 1 | 1 | 29.66 | 339.57 |
| 8 | 1 | 86.88 | 373.30 |
| 32 | 1 | 305.77 | 349.87 |
| 64 | 1 | 571.35 | 530.23 |

---

## 社区版与商业版对比

社区版**不做任何性能限速或降级**，可体验 **100% 全速真零拷贝能力**。

| 能力项 | 社区版（免费） | 商业版 |
| --- | --- | --- |
| 零拷贝核心性能 | **100% 全速** | **100% 全速** |
| 同 UID 并发活跃话题数 | **同时 1 个活跃话题**（不限发布/订阅者数，退出自动释放） | **无限制**（可配虚拟地址槽位） |
| 中间件集成 | POSIX `mqueue` + ROS 2 (`rclcpp_bridge`) | POSIX `mqueue` + ROS 2 + **Fast DDS 与 Cyclone DDS 混合通知** |
| GPU 统一内存零拷贝 | — | **内置**（支持 mqueue / Fast DDS / Cyclone DDS） |
| 开源 Monitor、Bag 与 Benchmarks | 包含（Apache-2.0） | 包含 |
| 目标平台 | 标准 Ubuntu 22.04 / 24.04 (`x86_64`, `aarch64`) | 定制 ARM64 / RK3588 / Orin / Thor / J6 / 旧 GLIBC / RT 内核 |
| 商业量产授权与 SLA | 仅限非商业 / 评估使用 | 完整商业授权与工程技术支持 |

---

## 3 分钟快速开始

### 1. 安装预编译社区版 SDK

从 GitHub Releases 下载 `autodrrt_comm_v0.5.0_<arch>_community.tar.gz`，将其中的 `prebuilt/` 动态库放入 `sdk/prebuilt/`，然后安装：

```bash
cmake -S sdk -B build/sdk -DCMAKE_INSTALL_PREFIX="$PWD/install" -DCMAKE_INSTALL_LIBDIR=lib
cmake --build build/sdk -j4
cmake --install build/sdk
```

验证安装：

```bash
./install/lib/autodrrt_comm/autodrrt_comm_test_public_sdk
```

### 2. 运行 1 KB – 16 MB 零拷贝延时基准

```bash
cmake -S benchmarks -B build/bench -DCMAKE_PREFIX_PATH="$PWD/install"
cmake --build build/bench -j4
python3 benchmarks/run_sweep.py --binary build/bench/bench_latency_sweep --count 200 --hz 100
```

### 3. 编译 ROS 2 示例、监控与录包工具（ROS 2 Humble）

```bash
source /opt/ros/humble/setup.bash
colcon build --base-paths sdk tools/autodrrt_comm_monitor tools/autodrrt_comm_bag \
  --cmake-args -DAUTODRRT_PACKAGE_ROS2=ON
source install/setup.bash

# 终端 1 & 2：零拷贝 ROS 2 talker / listener
ros2 run autodrrt_comm ros_talker
ros2 run autodrrt_comm ros_listener

# 终端 3：只读内存池诊断监控
ros2 run autodrrt_comm_monitor monitor_node
ros2 topic echo /autodrrt_comm/diagnostics
```

### 4. 极简 C++ 用法

```cpp
#include "autodrrt_comm/autodrrt_comm.hpp"

struct Frame {
  uint64_t seq{0};
  std::vector<uint8_t> data;
};

// 发布者
auto pub = autodrrt_comm::create_publisher<Frame>("/camera/image");
auto loan = pub->borrow_loaned_message();
if (loan) {
  loan->seq = 1;
  loan->data.resize(1920 * 1080 * 3);  // 直接在共享内存中分配
  pub->publish(std::move(loan));
}

// 订阅者
auto sub = autodrrt_comm::create_subscription<Frame>(
    "/camera/image",
    [](const autodrrt_comm::ipc_shared_ptr<const Frame>& msg) {
      // 原地直读 msg->data（零拷贝、零反序列化）
    });
```

---

## 目录结构

```text
.
├── sdk/                          # 公开 SDK 头文件、CMake/ament 配置与公开测试
├── examples/ros2/                # ROS 2 零拷贝 talker、listener 与 rclcpp_bridge 示例
├── tools/
│   ├── autodrrt_comm_monitor/    # 只读 ROS 2 诊断监控节点
│   └── autodrrt_comm_bag/        # 标准 rosbag2 业务话题录制与回放工具
├── benchmarks/                   # 1 KB - 16 MB 独立扫频与 ROS 2 对比基准
├── docker/                       # 开箱即用的 ROS 2 Humble 容器定义
└── docs/                         # 性能基准、调试、生命周期、背压与诊断指南
```

## 容器部署说明

跨容器使用共享内存通信时，需要共享同一 `/dev/shm`、IPC 命名空间（`--ipc=host` 或 `--ipc=container:<name>`）、PID 命名空间（`--pid=host`）以及相同的有效 UID。

## 商业咨询

如需不限并发话题数、**Fast DDS / Cyclone DDS 混合通知**、**GPU 统一内存零拷贝**、定制硬件适配（RK3588 / Orin / Thor / J6 / 旧版 GLIBC）或商业量产授权，欢迎提交 Issue 或联系 AutoDRRT 团队。
