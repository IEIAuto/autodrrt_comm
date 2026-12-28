# AutoDRRT_comm (Community Edition)

**Cross-process true zero-copy shared-memory pub/sub middleware for ROS 2 — pure user space, zero kernel modules required.**

AutoDRRT_comm enables ROS 2 / C++ processes on the same machine to exchange dynamically sized messages (`std::vector`, `std::string`, `sensor_msgs::msg::Image`, `PointCloud2`, `LaserScan`, etc.) with **no payload serialization and no payload copying**, while maintaining automatic crash recovery and leak-free lifecycle management.

> **Transparency on Licensing**: All peripheral tooling (`autodrrt_comm_monitor`, `autodrrt_comm_bag`), ROS 2 examples, `rclcpp` executor bridge, public SDK headers, and reproducible benchmark suites in this repository are **open source under Apache-2.0** ([LICENSE](LICENSE)). The core shared-memory runtime libraries (`libautodrrt_comm.so` & `libautodrrt_comm_heaphook.so`) are distributed as **free Community Edition prebuilt binaries** via GitHub Releases under [LICENSE-SDK](LICENSE-SDK).

---

## Highlights

- **True Zero-Copy for Dynamic C++ / ROS 2 Messages**: Messages and their dynamic buffers (`std::vector` / `std::string`) are constructed directly inside a shared-memory pool mapped at globally consistent virtual addresses across processes.
- **Pure User Space**: No custom Linux kernel module required. Works on standard Linux kernels (`x86_64` and `aarch64`, including NVIDIA Jetson Orin and RK3588).
- **Crash-Safe Automatic Recovery**: Kernel-backed leases and robust metadata recovery automatically reclaim resources when publishers or subscribers exit or receive `SIGKILL`.
- **Full Observability & Tooling Included**:
  - `tools/autodrrt_comm_monitor`: Read-only ROS 2 diagnostics (`diagnostic_msgs/DiagnosticArray`) for pool usage, subscriber liveness, and opt-in stage metrics.
  - `tools/autodrrt_comm_bag`: Record and replay AutoDRRT_comm business topics using standard `rosbag2` (SQLite3 / CDR).
  - `benchmarks/`: Reproducible 1 KB – 16 MB latency / P99 / RSS / CPU sweep and ROS 2 comparison benchmarks.

---

## Reference Performance (Real Hardware)

### 1. RK3588 (Ubuntu 22.04, 1-to-1 Cross-Process, 100 Hz)

| Payload | Mean Latency (us) | P99 Latency (us) | Subscriber Peak RSS (MB) | Subscriber CPU (us/msg) |
| --- | ---: | ---: | ---: | ---: |
| 1 KB | 50.00 | 65.62 | 3.99 | 119.73 |
| 64 KB | 51.68 | 73.79 | 3.99 | 121.26 |
| 1 MB | 58.12 | 81.08 | 3.97 | 130.78 |
| 4 MB | 95.34 | 132.42 | 3.99 | 163.78 |
| 16 MB | 103.71 | 139.12 | 3.98 | 248.97 |

*Notice that subscriber Peak RSS stays flat at ~4 MB from 1 KB all the way to 16 MB.*

### 2. NVIDIA Jetson AGX Orin (Ubuntu 22.04 / ROS 2 Humble, Multi-Subscriber Fanout, V4)

| Subscribers | Publishers | Publish P99 (us) | Receive P99 (us) |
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
| Open-Source Monitor, Bag & Benchmarks | Included (Apache-2.0) | Included |
| Target Platforms | Standard Ubuntu 22.04 / 24.04 (`x86_64`, `aarch64`) | Custom ARM64 / RK3588 / Orin / legacy GLIBC / RT kernels |
| DDS Hybrid Transport & GPU Zero-Copy | — | Available |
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
└── docs/                         # Usage, debugging, lifecycle & diagnostics guides
```

## Container Note

When running multiple containers that communicate via shared memory, share the same `/dev/shm`, IPC namespace (`--ipc=host` or `--ipc=container:<name>`), PID namespace (`--pid=host`), and effective UID.

## Commercial Inquiries

Need unlimited concurrent topics, custom platform adaptation (RK3588 / Orin / older GLIBC), DDS hybrid notification, GPU zero-copy, or commercial production licensing? Open an issue or reach out to the AutoDRRT team.
