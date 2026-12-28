# AutoDRRT_comm Benchmark Report

This document summarizes cross-process zero-copy benchmarks of **AutoDRRT_comm** across multiple middleware stacks (**ROS 2**, **Agnocast**, **Fast DDS SHM**, and **Cyclone DDS + iceoryx PSMX**) and **GPU Unified Memory zero-copy** on real embedded hardware.

> **Methodology & Fairness Notes**
> - **Latency measurement**: Pure transport one-way latency — the publisher embeds a `CLOCK_MONOTONIC` timestamp right before `publish()` (after payload fill), and the subscriber records `now()` at callback entry.
> - **Clock governor conditions**: The ROS 2 / Agnocast comparison (§1) was collected under default `schedutil` frequency scaling; the Fast DDS (§2) and Cyclone DDS (§3) comparisons were collected with CPU frequency pinned via the `performance` governor (2.2 GHz). Avoid comparing absolute microsecond values directly across different governor settings; compare within each table.
> - **Edition scope**: The POSIX `mqueue` + ROS 2 path is available in the free Community Edition (up to 1 active topic per UID). The Fast DDS / Cyclone DDS hybrid notification adapters and GPU unified memory zero-copy extensions are available in the Commercial Edition.

---

## Test Environment

| Component | Orin Testbed | RK3588 Testbed |
| --- | --- | --- |
| Hardware | NVIDIA Jetson AGX Orin (64 GB, `aarch64`, Ampere `sm_87`, `integrated=1`) | Rockchip RK3588 (`aarch64`) |
| OS | Ubuntu 22.04 LTS (`aarch64`) | Ubuntu 22.04 LTS (`aarch64`) |
| ROS 2 | ROS 2 Humble (`rmw_fastrtps_cpp`) | — (Standalone C++ SDK) |
| Fast DDS | Fast DDS 3.6.2 (explicit SHM transport) | — |
| Cyclone DDS | Cyclone DDS 11.0.1 + iceoryx 2.0.8 (`libpsmx_iox.so` PSMX plugin) | — |
| CUDA | CUDA 12.6 | — |

---

## 1. AutoDRRT_comm vs Native ROS 2 (`rmw_fastrtps_cpp`) vs Agnocast

- **Paths compared**:
  - **ROS 2 / DDS**: Native `rclcpp` + `rmw_fastrtps_cpp` (default configuration, no custom datasharing tuning).
  - **Agnocast**: ROS 2 + Agnocast (`agnocast.ko` kernel module + `LD_PRELOAD=libagnocast_heaphook.so`, `AGNOCAST_BRIDGE_MODE=off`).
  - **AutoDRRT_comm**: Shared-memory zero-copy arena + POSIX `mqueue` notification (pure user space, zero kernel modules).
- **Hardware**: NVIDIA Jetson AGX Orin (64 GB, `schedutil`), 100 messages per tier.

### 1.1 Payload Sweep (1 KiB – 16 MiB, 100 Hz)

| Payload | ROS 2 p50 / p99 (µs) | Agnocast p50 / p99 (µs) | AutoDRRT p50 / p99 (µs) | Speedup vs ROS 2 (p50) | Speedup vs Agnocast (p50) | Sub CPU / RSS (ROS 2 → Agnocast → AutoDRRT) |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| 1 KiB | 751.9 / 1,612.5 | 303.0 / 699.4 | **46.0 / 564.7** | 16.4× | 6.6× | 0.28s / 19.8 MB → 0.09s / 21.1 MB → **0.01s / 1.7 MB** |
| 4 KiB | 700.0 / 1,341.3 | 284.4 / 691.5 | **41.2 / 192.7** | 17.0× | 6.9× | 0.27s / 19.8 MB → 0.09s / 21.1 MB → **0.01s / 1.7 MB** |
| 16 KiB | 738.8 / 1,496.2 | 288.9 / 621.5 | **72.5 / 554.0** | 10.2× | 4.0× | 0.26s / 20.0 MB → 0.10s / 21.1 MB → **0.01s / 1.7 MB** |
| 64 KiB | 782.6 / 1,458.3 | 334.5 / 967.3 | **43.2 / 620.0** | 18.1× | 7.7× | 0.31s / 20.1 MB → 0.10s / 21.1 MB → **0.01s / 1.7 MB** |
| 256 KiB | 1,105.8 / 1,623.8 | 400.2 / 1,043.9 | **88.3 / 531.8** | 12.5× | 4.5× | 0.31s / 20.5 MB → 0.11s / 21.1 MB → **0.01s / 1.7 MB** |
| 512 KiB | 1,273.4 / 13,099.0 | 540.8 / 1,082.6 | **62.7 / 577.5** | 20.3× | 8.6× | 0.33s / 22.4 MB → 0.13s / 21.1 MB → **0.01s / 1.7 MB** |
| 1 MiB | 2,253.8 / 14,925.5 | 366.0 / 1,075.1 | **81.1 / 663.6** | 27.8× | 4.5× | 0.41s / 24.2 MB → 0.11s / 21.1 MB → **0.01s / 1.7 MB** |
| 2 MiB | 5,012.5 / 13,842.6 | 333.8 / 920.6 | **173.2 / 627.6** | 28.9× | 1.9× | 0.66s / 44.3 MB → 0.12s / 21.1 MB → **0.01s / 1.7 MB** |
| 4 MiB | 10,554.7 / 56,252.3 | 481.9 / 1,186.3 | **78.8 / 715.1** | 133.9× | 6.1× | 0.98s / 60.2 MB → 0.12s / 21.1 MB → **0.01s / 1.7 MB** |
| 8 MiB | 21,071.8 / 32,378.0 | 516.7 / 1,154.4 | **120.8 / 677.3** | 174.5× | 4.3× | 1.68s / 116.4 MB → 0.13s / 21.1 MB → **0.01s / 1.7 MB** |
| 16 MiB | 27,821.4 / 54,995.7 | 497.0 / 1,332.1 | **138.1 / 694.1** | **201.4×** | **3.6×** | 2.68s / 212.6 MB → 0.15s / 21.1 MB → **0.01s / 1.7 MB** |

*0 packet loss and 0 reordering across all 15 payload tiers for all three stacks.*

### 1.2 Autonomous Driving Sensor Scenarios (LiDAR 10 Hz & Camera 30 Hz)

| Scenario | Payload | ROS 2 p50 / p99 (µs) | Agnocast p50 / p99 (µs) | AutoDRRT p50 / p99 (µs) | Speedup vs ROS 2 (p50) | Sub CPU / RSS (ROS 2 → AutoDRRT) |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| `lidar_vlp16` (30,720 pts) | 480 KB | 3,997.5 / 5,188 | 439.0 / 938 | **425.4 / 856** | 9.4× | 3.52s / 22.1 MB → **0.02s / 1.7 MB** |
| `lidar_rs32` (65,536 pts)† | 1 MB | 7,595.2 / 19,957 | 510.9 / 1,192 | **502.1 / 978** | 15.1× | 3.83s / 23.4 MB → **0.03s / 1.7 MB** |
| `lidar_os1_64` (131,072 pts) | 2 MB | 14,006.7 / 35,672 | 493.1 / 1,168 | **447.7 / 913** | 31.3× | 4.37s / 26.2 MB → **0.02s / 1.7 MB** |
| `lidar_rs128` (524,288 pts) | 8 MB | 54,003.3 / 63,269 | 501.7 / 939 | **484.7 / 917** | **111.4×** | 5.31s / 44.4 MB → **0.02s / 1.7 MB** |
| `cam_200w` (1920×1080 rgb8) | 5.9 MB | 37,646.6 / 44,807 | 418.3 / 839 | **310.4 / 875** | **121.3×** | 3.52s / 38.2 MB → **0.02s / 1.7 MB** |
| `cam_500w` (2592×1944 rgb8) | 14.4 MB | 52,143.7 / 85,640 | 502.4 / 673 | **389.3 / 896** | **134.0×** | 4.98s / 63.6 MB → **0.02s / 1.7 MB** |
| `cam_800w` (3264×2448 rgb8) | 22.9 MB | 54,043.7 / 84,622 | 537.8 / 1,222 | **406.5 / 1,015** | **132.9×** | 5.19s / 88.7 MB → **0.02s / 1.7 MB** |

*† Median of 3 re-runs for `lidar_rs32` after discarding an initial discovery-warmup outlier on native ROS 2.*
*At 30 fps (33 ms frame budget), native ROS 2 exceeds budget on all three camera tiers, whereas AutoDRRT_comm stays at ~1.0 ms p99 (>30× headroom).*

---

## 2. AutoDRRT_comm (Fast DDS Hybrid) vs Native Fast DDS 3.6.2 SHM

- **Paths compared**:
  - **AutoDRRT (Fast DDS)**: Zero-copy arena payload + ~32 B `NotifySample` over Fast DDS SHM notification plane.
  - **Fast DDS SHM**: Native Fast DDS 3.6.2 pub/sub with explicit SHM transport (CDR serialize → SHM segment copy → deserialize).
- **Hardware**: NVIDIA Jetson AGX Orin (64 GB, CPU pinned at 2.2 GHz `performance` governor), 100 messages per tier.

### 2.1 Payload Sweep (1 KB – 16 MB, 100 Hz)

| Payload | AutoDRRT p50 / p99 (µs) | Fast DDS SHM p50 / p99 (µs) | Speedup (p50) | Sub CPU (AutoDRRT / Fast DDS) | Sub Peak RSS (AutoDRRT / Fast DDS) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1 KB | 54.2 / 287.3 | 33.0 / 248.0 | 0.61× | 0.02s / 0.01s | 16.2 MB / 485.2 MB |
| 16 KB | 50.5 / 394.5 | 60.0 / 237.0 | 1.19× | 0.02s / 0.01s | 16.2 MB / 486.8 MB |
| 64 KB | 61.0 / 260.5 | 71.0 / 258.0 | 1.16× | 0.02s / 0.02s | 16.2 MB / 490.0 MB |
| 128 KB | 54.4 / 173.6 | 120.0 / 286.0 | 2.21× | 0.02s / 0.02s | 16.2 MB / 485.9 MB |
| 512 KB | 54.9 / 315.6 | 317.0 / 781.0 | 5.77× | 0.02s / 0.03s | 16.2 MB / 487.3 MB |
| 1 MB | 67.0 / 175.8 | 590.0 / 1,335.0 | 8.81× | 0.02s / 0.05s | 16.2 MB / 489.4 MB |
| 2 MB | 101.9 / 204.2 | 1,208.0 / 2,582.0 | 11.85× | 0.03s / 0.08s | 16.2 MB / 493.6 MB |
| 4 MB | 85.4 / 260.6 | 2,508.0 / 5,167.0 | 29.37× | 0.02s / 0.16s | 16.2 MB / 501.9 MB |
| 8 MB | 130.2 / 419.7 | 5,119.0 / 10,316.0 | 39.32× | 0.02s / 0.29s | 16.2 MB / 518.3 MB |
| 16 MB | **108.7 / 300.0** | 10,377.0 / 22,024.0 | **95.47×** | **0.02s / 0.58s (29×)** | **16.2 MB / 551.1 MB (34×)** |

### 2.2 Sensor Scenarios (LiDAR 10 Hz & Camera 30 Hz)

| Scenario | Payload | AutoDRRT p50 / p99 (µs) | Fast DDS SHM p50 / p99 (µs) | Speedup (p50) | Sub CPU (AutoDRRT / Fast DDS) | Sub Peak RSS (AutoDRRT / Fast DDS) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `lidar_vlp16` | 480 KB | 288.3 / 574.5 | 404.6 / 819.8 | 1.40× | 0.04s / 0.05s | 16.2 MB / 487.3 MB |
| `lidar_rs32` | 1 MB | 277.2 / 511.7 | 704.6 / 1,581.6 | 2.54× | 0.04s / 0.06s | 16.2 MB / 489.4 MB |
| `lidar_os1_64` | 2 MB | 269.8 / 379.6 | 1,266.6 / 2,732.5 | 4.69× | 0.04s / 0.10s | 16.2 MB / 493.6 MB |
| `lidar_rs128` | 8 MB | **238.7 / 430.8** | 5,119.6 / 10,239.9 | **21.45×** | 0.05s / 0.32s | 16.3 MB / 518.3 MB |
| `cam_200w` | 5 MB | **166.6 / 286.7** | 3,820.3 / 7,710.0 | **22.93×** | 0.03s / 0.23s | 16.2 MB / 509.9 MB |
| `cam_500w` | 14 MB | **179.1 / 565.5** | 9,162.9 / 18,361.1 | **51.16×** | 0.03s / 0.54s | 16.2 MB / 544.4 MB |
| `cam_800w` | 22 MB | **273.3 / 490.3** | 14,906.5 / 29,874.8 | **54.54×** | **0.03s / 0.87s (29×)** | **16.2 MB / 579.1 MB (36×)** |

*Key insight: For tiny payloads (≤32 KB), native Fast DDS SHM and AutoDRRT_comm have comparable fixed overhead; starting at ≥128 KB, AutoDRRT_comm maintains O(1) latency (~55–130 µs) and O(1) subscriber footprint (~16 MB RSS).*

---

## 3. AutoDRRT_comm (Cyclone DDS Hybrid) vs Native Cyclone DDS 11.0.1 + iceoryx PSMX

- **Paths compared**:
  - **AutoDRRT (Cyclone DDS)**: Zero-copy arena payload + ~36 B `NotifySample` over Cyclone DDS notification plane.
  - **Cyclone DDS + iceoryx**: Native Cyclone DDS 11.0.1 with `libpsmx_iox.so` PSMX shared-memory plugin (`iox-roudi` v2.0.8).
- **Hardware**: NVIDIA Jetson AGX Orin (64 GB, CPU pinned at 2.2 GHz `performance` governor), 100 messages per tier.

### 3.1 Payload Sweep (1 KB – 16 MB, 100 Hz)

| Payload | AutoDRRT (Cyclone) p50 / p99 (µs) | Cyclone DDS + iox p50 / p99 (µs) | Speedup (p50) | Sub CPU (AutoDRRT / Cyclone) | CPU Ratio |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1 KB | 40.1 / 413.9 | 29.1 / 299.2 | 0.73× | 0.01s / 0.01s | 1.00× |
| 16 KB | 109.9 / 378.0 | 38.6 / 86.8 | 0.35× | 0.01s / 0.01s | 1.00× |
| 64 KB | 97.7 / 417.8 | 102.5 / 168.7 | 1.05× | 0.01s / 0.01s | 1.00× |
| 128 KB | 64.2 / 290.5 | 117.0 / 337.3 | 1.82× | 0.01s / 0.02s | 2.00× |
| 256 KB† | 40.2 / 291.4 | 254.9 / 571.4 | 6.34× | 0.01s / 0.02s | 2.00× |
| 512 KB† | 49.9 / 331.6 | 380.5 / 716.0 | 7.63× | 0.01s / 0.04s | 4.00× |
| 1 MB† | 85.4 / 341.3 | 798.9 / 1,330.0 | 9.36× | 0.01s / 0.08s | 8.00× |
| 2 MB | 125.4 / 372.2 | 1,501.3 / 2,426.9 | 11.97× | 0.02s / 0.14s | 7.00× |
| 4 MB | 110.4 / 218.2 | 2,943.1 / 5,018.3 | 26.66× | 0.01s / 0.26s | 26.00× |
| 8 MB | 88.6 / 308.3 | 6,046.0 / 11,836.9 | 68.25× | 0.01s / 0.51s | 51.00× |
| 16 MB | **131.4 / 211.6** | 12,224.0 / 25,180.9 | **93.04×** | **0.02s / 1.03s** | **51.50×** |

*† Cyclone DDS 256 KB / 512 KB / 1 MB values reflect the median of 3 re-runs.*

### 3.2 Sensor Scenarios (LiDAR 10 Hz & Camera 30 Hz)

| Scenario | Payload | AutoDRRT (Cyclone) p50 / p99 (µs) | Cyclone DDS + iox p50 / p99 (µs) | Speedup (p50) | Sub CPU (AutoDRRT / Cyclone) | CPU Ratio |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `lidar_vlp16` | 480 KB | 188.8 / 426.9 | 486.6 / 705.3 | 2.58× | 0.03s / 0.06s | 2.00× |
| `lidar_rs32` | 1 MB | 215.0 / 425.6 | 951.4 / 1,585.0 | 4.43× | 0.03s / 0.10s | 3.33× |
| `lidar_os1_64` | 2 MB | 224.1 / 321.6 | 1,739.3 / 2,528.3 | 7.76× | 0.03s / 0.15s | 5.00× |
| `lidar_rs128` | 8 MB | **263.7 / 502.7** | 6,252.9 / 10,161.4 | **23.70×** | 0.03s / 0.53s | 17.67× |
| `cam_200w` | 5 MB | **208.7 / 272.5** | 4,635.7 / 7,219.1 | **22.21×** | 0.02s / 0.39s | 19.50× |
| `cam_500w` | 14 MB | **224.7 / 284.7** | 11,222.0 / 17,982.6 | **49.94×** | 0.02s / 0.94s | 47.00× |
| `cam_800w` | 22 MB | **222.6 / 345.4** | 17,478.9 / 26,452.0 | **78.52×** | **0.02s / 1.45s** | **72.50×** |

---

## 4. GPU Unified Memory Zero-Copy (NVIDIA Jetson AGX Orin)

On Unified Memory SoCs (such as Jetson AGX Orin, `integrated=1`), CPU and GPU share physical LPDDR5. AutoDRRT_comm shared-memory arena pages (`tmpfs`) can be registered via `cudaHostRegister(cudaHostRegisterMapped)` in 2 MB chunks (cached after first registration), allowing CUDA kernels to read and mutate payloads directly in shared memory with **zero `cudaMemcpy`**.

### 4.1 Verification Across All Three Notification Planes

| Notification Plane | Zero-Copy GPU Read (512 KB × 10) | Zero-Copy In-Place GPU Write (128 KB) | Speedup vs `cudaMemcpy H2D + kernel` (8 MB × 20 iters) |
| --- | :---: | :---: | ---: |
| **POSIX `mqueue`** | 10 / 10 PASS | PASS | **2.38×** |
| **Cyclone DDS** | 10 / 10 PASS | PASS | **2.37×** |
| **Fast DDS** | 10 / 10 PASS | PASS | **2.13×** |

### 4.2 8 MB Payload Detail (Orin, CUDA 12.6, 20 iterations)

| Path | Mechanism | Time / Iter | Effective Bandwidth |
| --- | --- | ---: | ---: |
| **AutoDRRT GPU Zero-Copy** | CUDA kernel reads mapped shm pointer directly | **1.14 ms** | **~7.4 GB/s** |
| Traditional `cudaMemcpy` | Explicit H2D copy to device buffer + kernel read | 2.73 ms | ~3.1 GB/s |

*Result: End-to-end "Sensor → Shared Memory → GPU Kernel" zero-copy pipeline delivering **2.39×** speedup over explicit H2D copy.*

---

## 5. Embedded ARM64 & High-Fanout Benchmarks (v0.5.0 / V4)

### 5.1 RK3588 Native (Ubuntu 22.04, 1-to-1 Cross-Process, 100 Hz)

| Payload | Mean Latency (µs) | P99 Latency (µs) | Subscriber Peak RSS (MB) | Subscriber CPU (µs/msg) |
| --- | ---: | ---: | ---: | ---: |
| 1 KB | 50.00 | 65.62 | 3.99 | 119.73 |
| 64 KB | 51.68 | 73.79 | 3.99 | 121.26 |
| 1 MB | 58.12 | 81.08 | 3.97 | 130.78 |
| 4 MB | 95.34 | 132.42 | 3.99 | 163.78 |
| 16 MB | 103.71 | 139.12 | 3.98 | 248.97 |

### 5.2 Jetson AGX Orin Multi-Subscriber Fanout (ROS 2 Humble, v0.5.0 V4)

| Subscribers | Publishers | Publish P99 (µs) | Receive P99 (µs) |
| ---: | ---: | ---: | ---: |
| 1 | 1 | 29.66 | 339.57 |
| 8 | 1 | 86.88 | 373.30 |
| 32 | 1 | 305.77 | 349.87 |
| 64 | 1 | 571.35 | 530.23 |
