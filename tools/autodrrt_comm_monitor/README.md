# autodrrt_comm_monitor 0.3.0

V3/V4 共享池只读监测节点。本版配套 0.5.0 SDK，必须使用同一架构的配套头文件/库，不解码旧 V2。
只读元数据，不消费消息、不建立业务订阅/租约、不创建共享池、不回收、不重启进程。

## 仓库职责与版本

本目录是独立 Git 仓库，与 `autodrrt_comm_unified`、`autodrrt_comm_bag`、`autodrrt_bench` 并列。监测实现、配置及测试在本仓库维护，核心只提供诊断 API，不再编译本仓库源码。拆分保留了原监测子目录的提交历史，没有把核心实现或授权签发代码复制进来。

| 监测版本 | 配套核心 | 说明 |
| --- | --- | --- |
| 当前 0.3.0 | 0.5.0 / SONAME 1 | 通过公开 API 观察 V3/V4，不能直接链接旧 0.4.1 SDK |
| 历史交付 0.1.0 | 客户 0.4.1 | 使用已交付的独立源码压缩包，原包保持不变 |

业务录制与回放由独立 [bag 仓库](../autodrrt_comm_bag/README.md) 提供；核心构建与 ABI 约束见 [核心 README](../autodrrt_comm_unified/README.md)。仓库之间通过已安装的配套 SDK 依赖，不要求监测源码位于核心树内。

```text
autodrrt_comm_monitor/
├── CMakeLists.txt、package.xml
├── src/          只读快照跟踪与 ROS2 节点
├── include/      监测层接口
├── config/       启动配置
└── test/         合成快照、真实池与 ROS2 集成测试
```

## 构建与运行

与相邻核心源码一起编译时，在本仓库目录执行：

```bash
source /opt/ros/humble/setup.bash
colcon build --base-paths ../autodrrt_comm_unified/ros2/autodrrt_comm .
source install/setup.bash
ros2 run autodrrt_comm_monitor monitor_node
ros2 topic echo /autodrrt_comm/diagnostics
```

使用已安装的 0.5.0 SDK 时，先 source SDK 工作区。本仓库可以直接作为包构建，也可以放到新工作区 src 下；在本仓库目录执行：

```bash
source /opt/ros/humble/setup.bash
source /你的SDK工作区/install/setup.bash
colcon build --packages-select autodrrt_comm_monitor
source install/setup.bash
ros2 run autodrrt_comm_monitor monitor_node --ros-args \
  -p 'expected_topics:=[/sensing/lidar/free/scan_front]' \
  -p comm_namespace:="" -p period_sec:=1.0 -p blocked_after_sec:=3.0
```

也可使用安装后的 config/monitor.yaml。必须与业务使用相同 UID、共享内存和 PID 可见环境。
默认 comm_namespace 继承 AUTODRRT_COMM_NAMESPACE；显式参数/YAML 覆盖它，空字符串只监测默认资源命名空间。
参数在启动时读取；修改后重启监测节点。

## 输出含义

发布 diagnostic_msgs/msg/DiagnosticArray 到 /autodrrt_comm/diagnostics（可配置），默认每秒一次。
整体状态、每个可读话题、缺失期望话题和读取错误分别报告。

- 池块数、每块大小、free/writing/reader/pending 块数，以及 DROP_OLDEST 可回收候选。
- 活跃/退订但仍持引用的订阅槽、PID 与存活状态；死亡/未知写入者数量。
- borrow_seq、观察到的借块计数变化率、原始库 drop 计数及增量。
- 连续无可回收候选达到 blocked_after_sec 后报告 ERROR；瞬时无候选或仅无空闲块报告 WARN。
- idle_after_sec 默认 0（关闭）；启用后仅对 expected_topics 检查借块计数长时间不变。
- max_topics 默认 256，达到上限明确报告扫描不完整；shm_directory 默认 /dev/shm。

这些是并发、尽力读取的快照：计数/位图短暂不一致可能是采样交错，不直接认定损坏。
borrow_seq 在借块时增长，不等于发布成功数；observed_borrow_hz 不是发布或接收频率。
drop_count 是库内部计数，不直接等于丢失消息数；mapping_ref_count_raw 也不是发布者数量。
池存在、PID 活着、诊断 OK 都不保证业务消息正确送达。当前协议没有完整发布者/类型注册表。

本节点提供元数据诊断，不提供业务 echo、接收 hz 或 bag。已有的业务录制/回放功能见 [bag 仓库](../autodrrt_comm_bag/README.md)。
监测会消耗少量 CPU/文件读取/ROS 诊断流量，不承诺零开销。它不触发业务停机或自动修复。

## 出现异常时如何排查

| 诊断现象 | 含义与下一步 |
| --- | --- |
| expected topic 缺失 | 先查业务进程、UID、AUTODRRT_COMM_NAMESPACE 与共享内存/PID 可见性；没有池不直接等于发送 API 失败。 |
| borrow_seq 持续不变 | 观察期没有借块计数增长；结合发送端 debug 日志判断发送分支是否执行、借块是否失败。 |
| reader_blocks 接近 block_count | 接收端持有共享指针，检查回调、缓存队列和异步处理何时释放引用。 |
| 无候选持续 ERROR | 持续占用导致观察不到可借块；结合 writing/reader/pending 和进程存活信息定位。正常业务长期持有也会触发，并不单独证明死锁。 |
| dead_subscriptions 或 dead_writer_blocks 非零 | 记录的进程已退出或身份不匹配；监测节点只报告。V3 的后续业务操作负责触发相应恢复，不应依靠监测节点清理。 |
| free_blocks=0，但 drop_oldest_candidates>0 | DROP_OLDEST 可以有回收候选，DISCARD_NEW 仍可能借块失败；核对发布端 overflow 配置。 |
| inconsistent_blocks 非零 | 并发采样可能交错；先看连续多次，持续存在时保留快照和两端日志。 |
| 诊断 OK 但业务没收到 | 检查发布返回值、通知发送结果、订阅匹配和回调日志；元数据 OK 不等于消息送达。 |

建议采集启动参数、实际加载库版本、两端 PID/UID 与环境、故障时间，以及连续诊断输出：

```bash
# 在故障前启动，故障后 Ctrl-C；长时间采集请自行轮转或限制时长。
ros2 topic echo /autodrrt_comm/diagnostics > comm_diagnostics.yaml
# 库日志需在业务节点启动前设置，并重定向实际业务进程的 stderr。
export AUTODRRT_COMM_LOG_LEVEL=debug
```

诊断消息保留最后一条（reliable + transient_local），监测节点不写无限增长的本地日志。
当前只输出诊断消息与启动/致命错误日志，告警变化应从诊断话题采集。

## 开发验证

拆分后，原核心中的真实池监测回归归属本仓库。启用 BUILD_TESTING 时，本包 CTest 包含 monitor_snapshot（合成元数据与异常输入）和 monitor_live（隔离 namespace 的真实池、活跃/退订引用、只读性及自动回收）。核心可以在不检出本仓库时独立构建；移出一项核心测试不表示取消该覆盖。

```bash
colcon build --packages-select autodrrt_comm_monitor --cmake-args -DBUILD_TESTING=ON
source install/setup.bash
colcon test --packages-select autodrrt_comm_monitor
colcon test-result --verbose
```

无需 ROS2 时，也可以仅使用已安装的 0.5.0 原生核心测试快照层；在本仓库目录执行：

```bash
cmake -S . -B build -DAUTODRRT_MONITOR_BUILD_ROS2=OFF \
  -DCMAKE_PREFIX_PATH=/配套核心安装前缀
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

原生 CMake 和 colcon 构建应使用不同输出目录；此模式不构建 ROS2 节点。
`test/integration.py` 用于已 source 环境的隔离回归，参数为核心构建的
`autodrrt_comm_reader_exit_fixture` 路径和输出目录；它会启动并强杀自己的测试接收端，
验证 ERROR、死亡进程告警、发布者恢复和缺失话题，不能对业务进程使用。

## P0 新增进程诊断

0.2.0 通过核心的 `diagnostics.hpp` / `metrics.hpp` 读取快照，节点和指标计算不再解析
Segment 内部布局。旧 0.4.1 SDK 没有新符号，不能用于构建本版；旧 0.1.0 增量包保持原样。

业务进程启动前设置 `AUTODRRT_COMM_METRICS=1`，才能看到 `autodrrt_comm_monitor/process/<pid>/<start>`。
默认关闭。监测节点本身无需设置；只读采集不会创建统计文件或业务租约。
进程项是该进程所有话题的累计统计，**不能当作当前某个话题的计数或频率**。
V1 的通知/回调计数覆盖默认 mqueue 通路，可选 DDS 通知与回调不声明完整覆盖。

输出含借块/发布/通知/读取/回调/恢复阶段的计数，以及锁等待、持锁、通知、恢复和回调
的 samples/total_ns/max_ns。累计均值可由 total_ns/samples 计算，不提供 p99，
并发快照的多字段不是同一原子时刻。publish_committed 不等于通知全部成功或业务接收确认。

正常退出删除进程统计文件；强杀后可能保留并报告死亡进程。监测节点不自动删除。
进程文件缺失不能区分未开启、初始化失败与已正常退出。启用请求是否成功可通过业务进程的
`MetricsAvailable()` 检查。完整语义、开销及测试方法见核心仓库 [DIAGNOSTICS.md](../autodrrt_comm_unified/docs/DIAGNOSTICS.md)。

## P2 / V4 兼容性

0.3.0 需要 0.5.0 核心（SONAME 1），可以只读观察旧 V3 和新 V4 池；业务参与者仍必须处在同一协议域。
状态名附加 device/inode 标识，区分同话题的两套资源；topic 字段仍在 values 内。
V4 的通知固定计入 writing_blocks，可能与 reader_blocks 重叠，不应相加当作互斥状态。
载荷提交后允许读者消费，通知路径后来抛异常也可能已部分交付；进程 committed/exception 不互斥。
原 0.1.0/0.2.0 源码包与客户 SDK 保持原样，不能只换 so 或混用头文件。详见核心仓库 [P2 说明](../autodrrt_comm_unified/docs/P2.md)。
