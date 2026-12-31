# AutoDRRT_comm (Community Edition)

This repository is a sub-repository of [AutoDRRT](https://github.com/IEIAuto/AutoDRRT).

[English](README.md) | [简体中文](README.zh-CN.md)

**Cross-process true zero-copy shared-memory pub/sub middleware for ROS 2, Fast DDS, and Cyclone DDS — pure user space, zero kernel modules required.**

AutoDRRT_comm enables C++, ROS 2, and DDS processes on the same host to exchange dynamically sized messages (`std::vector`, `std::string`, `sensor_msgs::msg::Image`, `PointCloud2`, `LaserScan`, etc.) with **no payload serialization and no payload copying**, while maintaining automatic crash recovery and leak-free lifecycle management.

> **Transparency on Licensing**: All peripheral tooling (`autodrrt_comm_monitor`, `autodrrt_comm_bag`), ROS 2 examples, `rclcpp` executor bridge, public SDK headers, and reproducible benchmark suites in this repository are **open source under Apache-2.0** ([LICENSE](LICENSE)). The core shared-memory runtime libraries (`libautodrrt_comm.so` & `libautodrrt_comm_heaphook.so`) are distributed as **free Community Edition prebuilt binaries** via GitHub Releases under [LICENSE-SDK](LICENSE-SDK).

---

## Highlights

- **True Zero-Copy for Dynamic C++ / ROS 2 / DDS Messages**: Messages and their dynamic buffers (`std::vector` / `std::string`) are constructed directly inside a shared-memory arena mapped at globally consistent virtual addresses across processes — achieving **O(1) transport latency** from 1 KB to 23 MB+.
- **Pluggable Multi-Middleware Notification Architecture**: All notification planes share the same zero-copy shared-memory arena and block lifecycle:
  - **POSIX `mqueue` + ROS 2 (`rclcpp_bridge`)** *(included in Community Edition)*
  - **Fast DDS (3.6.x) Hybrid Notification** *(Commercial Edition)* — zero-copy arena payload + ~32 B `NotifySample` over Fast DDS SHM
  - **Cyclone DDS (11.x) Hybrid Notification** *(Commercial Edition)* — zero-copy arena payload + ~36 B `NotifySample` over Cyclone DDS
- **GPU Unified Memory Zero-Copy** *(Commercial Edition)*: On Unified Memory SoCs (e.g., NVIDIA Jetson AGX Orin), CUDA kernels read and write shared-memory payloads in place via `cudaHostRegisterMapped` across all three notification planes (**2.13×–2.39×** faster than `cudaMemcpy H2D + kernel`).
- **Pure User Space**: No custom Linux kernel module required. Works on standard Linux kernels (`x86_64` and `aarch64`, including NVIDIA Jetson Orin/Thor and RK3588).
- **Crash-Safe Automatic Recovery**: Kernel-backed leases and robust metadata recovery automatically reclaim resources when publishers or subscribers exit or receive `SIGKILL`.
- **Full Observability & Tooling Included**:
  - `tools/autodrrt_comm_monitor`: Read-only ROS 2 diagnostics (`diagnostic_msgs/DiagnosticArray`) for pool usage, subscriber liveness, and opt-in stage metrics.
  - `tools/autodrrt_comm_bag`: Record and replay AutoDRRT_comm business topics using standard `rosbag2` (SQLite3 / CDR).
  - `benchmarks/`: Reproducible 1 KB – 16 MB latency / P99 / RSS / CPU sweep and ROS 2 comparison benchmarks.

---

## Reference Performance (Real Hardware)

Full 15-tier payload sweeps, 7-scenario LiDAR/Camera benchmarks, and methodology details are documented in [**docs/BENCHMARKS.md**](docs/BENCHMARKS.md).

### 1. Multi-Middleware Comparison Summary (NVIDIA Jetson AGX Orin 64 GB)

| Comparison Suite | Payload / Scenario | AutoDRRT_comm | Baseline | Advantage |
| --- | --- | --- | --- | --- |
| **vs ROS 2 (`rmw_fastrtps`)** *(schedutil)* | 16 MiB sweep | **138.1 µs** p50 · 0.01s CPU · 1.7 MB RSS | 27,821 µs p50 · 2.68s CPU · 212.6 MB RSS | **201.4× faster** · 125× lower RSS |
| **vs Agnocast** *(schedutil)* | 16 MiB sweep | **138.1 µs** p50 · 1.7 MB RSS (user space) | 497.0 µs p50 · 21.1 MB RSS (`agnocast.ko`) | **3.6× faster** · no kernel module |
| **vs ROS 2 (800W Camera, 30 Hz)** *(schedutil)* | 22.9 MB (`rgb8`) | **406.5 µs** p50 · **1.02 ms** p99 | 54.04 ms p50 · 84.62 ms p99 | **132.9× faster** · >30× frame headroom |
| **vs Fast DDS 3.6.2 SHM** *(2.2 GHz)* | 16 MB sweep | **108.7 µs** p50 · 0.02s CPU · 16.2 MB RSS | 10,377 µs p50 · 0.58s CPU · 551.1 MB RSS | **95.5× faster** · 29× CPU · 34× RSS |
| **vs Fast DDS 3.6.2 SHM** *(2.2 GHz)* | 800W Camera (22 MB) | **273.3 µs** p50 · **490 µs** p99 | 14.91 ms p50 · 29.87 ms p99 | **54.5× faster** · 61× lower p99 |
| **vs Cyclone DDS 11 + iceoryx PSMX** *(2.2 GHz)* | 16 MB sweep | **131.4 µs** p50 · 0.02s CPU | 12,224 µs p50 · 1.03s CPU | **93.0× faster** · 51.5× lower CPU |
| **vs Cyclone DDS 11 + iceoryx PSMX** *(2.2 GHz)* | 800W Camera (22 MB) | **222.6 µs** p50 · **345 µs** p99 · 0.02s CPU | 17.48 ms p50 · 26.45 ms p99 · 1.45s CPU | **78.5× faster** · 72.5× lower CPU |
| **Orin GPU Unified Memory Zero-Copy** | 8 MB (20 iters) | **1.14 ms/iter** (~7.4 GB/s, direct shm read) | 2.73 ms/iter (~3.1 GB/s, `cudaMemcpy H2D`) | **2.39× faster** (verified on mqueue / Cyclone / Fast DDS) |

### 2. RK3588 Native (Ubuntu 22.04, 1-to-1 Cross-Process, 100 Hz)

| Payload | Mean Latency (µs) | P99 Latency (µs) | Subscriber Peak RSS (MB) | Subscriber CPU (µs/msg) |
| --- | ---: | ---: | ---: | ---: |
| 1 KB | 50.00 | 65.62 | 3.99 | 119.73 |
| 64 KB | 51.68 | 73.79 | 3.99 | 121.26 |
| 1 MB | 58.12 | 81.08 | 3.97 | 130.78 |
| 4 MB | 95.34 | 132.42 | 3.99 | 163.78 |
| 16 MB | 103.71 | 139.12 | 3.98 | 248.97 |

*Notice that subscriber Peak RSS stays flat at ~4 MB from 1 KB all the way to 16 MB.*

### 3. NVIDIA Jetson AGX Orin Multi-Subscriber Fanout (ROS 2 Humble, v0.5.0 V4)

| Subscribers | Publishers | Publish P99 (µs) | Receive P99 (µs) |
| ---: | ---: | ---: | ---: |
| 1 | 1 | 29.66 | 339.57 |
| 8 | 1 | 86.88 | 373.30 |
| 32 | 1 | 305.77 | 349.87 |
| 64 | 1 | 571.35 | 530.23 |

---

## Community Edition vs Commercial Edition

We do **not** throttle or degrade performance in the Community Edition—you experience **100% full zero-copy speed**.

| Capability | Community Edition (Free) | Commercial Edition |
| --- | --- | --- |
| Zero-Copy Core Performance | **100% Full Speed** | **100% Full Speed** |
| Concurrent Active Topics (per UID) | **1 active topic at a time** (unlimited pubs/subs on that topic; auto-released on exit) | **Unlimited** (configurable VA slots) |
| Middleware Integration | POSIX `mqueue` + ROS 2 (`rclcpp_bridge`) | POSIX `mqueue` + ROS 2 + **Fast DDS & Cyclone DDS Hybrid Notification** |
| GPU Unified Memory Zero-Copy | — | **Included** (verified on mqueue, Fast DDS & Cyclone DDS) |
| Open-Source Monitor, Bag & Benchmarks | Included (Apache-2.0) | Included |
| Target Platforms | Standard Ubuntu 22.04 / 24.04 (`x86_64`, `aarch64`) | Custom ARM64 / RK3588 / Orin / Thor / J6 / legacy GLIBC / RT kernels |
| Commercial Production License & SLA | Non-commercial / evaluation only | Full commercial license & engineering support |

---

## Quick Start (3 Minutes)

### 1. Install the Prebuilt Community SDK

Download `autodrrt_comm_v0.5.0_<arch>_community.tar.gz` from GitHub Releases and place its `prebuilt/` libraries into `sdk/prebuilt/`, then install:

```bash
cmake -S sdk -B build/sdk -DCMAKE_INSTALL_PREFIX="$PWD/install" -DCMAKE_INSTALL_LIBDIR=lib
cmake --build build/sdk -j4
cmake --install build/sdk
```

Verify the installed SDK:

```bash
./install/lib/autodrrt_comm/autodrrt_comm_test_public_sdk
```

### 2. Run the 1 KB – 16 MB Zero-Copy Benchmark

```bash
cmake -S benchmarks -B build/bench -DCMAKE_PREFIX_PATH="$PWD/install"
cmake --build build/bench -j4
python3 benchmarks/run_sweep.py --binary build/bench/bench_latency_sweep --count 200 --hz 100
```

### 3. Build ROS 2 Examples, Monitor & Bag (ROS 2 Humble)

```bash
source /opt/ros/humble/setup.bash
colcon build --base-paths sdk tools/autodrrt_comm_monitor tools/autodrrt_comm_bag \
  --cmake-args -DAUTODRRT_PACKAGE_ROS2=ON
source install/setup.bash

# Terminal 1 & 2: zero-copy ROS 2 talker / listener
ros2 run autodrrt_comm ros_talker
ros2 run autodrrt_comm ros_listener

# Terminal 3: read-only pool diagnostics
ros2 run autodrrt_comm_monitor monitor_node
ros2 topic echo /autodrrt_comm/diagnostics
```

### 4. Minimal C++ Usage

```cpp
#include "autodrrt_comm/autodrrt_comm.hpp"

struct Frame {
  uint64_t seq{0};
  std::vector<uint8_t> data;
};

// Publisher
auto pub = autodrrt_comm::create_publisher<Frame>("/camera/image");
auto loan = pub->borrow_loaned_message();
if (loan) {
  loan->seq = 1;
  loan->data.resize(1920 * 1080 * 3);  // allocated directly in shared memory
  pub->publish(std::move(loan));
}

// Subscriber
auto sub = autodrrt_comm::create_subscription<Frame>(
    "/camera/image",
    [](const autodrrt_comm::ipc_shared_ptr<const Frame>& msg) {
      // Read msg->data directly in place (zero copy, zero deserialize)
    });
```

---

## Repository Layout

```text
.
├── sdk/                          # Thin public SDK headers, CMake/ament config & public tests
├── examples/ros2/                # ROS 2 zero-copy talker, listener & rclcpp_bridge examples
├── tools/
│   ├── autodrrt_comm_monitor/    # Read-only ROS 2 diagnostics node
│   └── autodrrt_comm_bag/        # Standard rosbag2 business recorder & player
├── benchmarks/                   # 1 KB - 16 MB standalone sweep + ROS 2 comparison suites
├── docker/                       # Turnkey ROS 2 Humble container definition
└── docs/                         # Benchmarks, debugging, lifecycle, backpressure & diagnostics guides
```

## Container Note

When running multiple containers that communicate via shared memory, share the same `/dev/shm`, IPC namespace (`--ipc=host` or `--ipc=container:<name>`), PID namespace (`--pid=host`), and effective UID.

## Commercial Inquiries

Need unlimited concurrent topics, **Fast DDS / Cyclone DDS hybrid notification**, **GPU unified memory zero-copy**, custom platform adaptation (RK3588 / Orin / Thor / J6 / older GLIBC), or commercial production licensing? Open an issue or reach out to the AutoDRRT team.
