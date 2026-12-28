> 当前开发版补充（0.5.0/V4）：只读 API V1 保持结构，解析可观察 V3/V4；通知固定计入 writing_blocks，可与读持有重叠。V4 在通知前提交可读载荷，异常可能发生在提交后，committed 与 exception 允许同时增长。使用本版监测 0.3.0 须配套 0.5.0，两库与参与者重编译。下文保留 P0 接口设计及原测试范围；协议变更见 [P2](P2.md)。

# P0 只读诊断与可选统计（0.4.2）

核心保持无 ROS 依赖，业务共享池继续采用 V3。监测包 0.2.0 只引用公开诊断头，
内部 State/BlockDesc 解析已移入核心，不要求公开核心实现。
正式客户 SDK 仍是 0.4.1；使用本版接口需配套构建/安装 0.4.2，不能只替换一个 so。
本次未签发授权、打包新的客户送测版或执行通知/锁协议性能优化。

## API 与兼容契约

```cpp
#include <autodrrt_comm/diagnostics.hpp>
#include <autodrrt_comm/metrics.hpp>
namespace diag = autodrrt_comm::diagnostics;
diag::Config config;
config.comm_namespace = "my_scope";  // 与业务资源命名空间一致；默认空
const auto pools = diag::ReadV1(config);
const auto metrics = diag::ReadMetricsV1(config);
```

Read/ReadMetrics 为当前 V1 的便利包装。V1 入口和结构冻结；不兼容字段/布局变更必须使用
新版本类型及入口，不能仅在旧结构后追加字段。API 使用 C++ 标准库类型，仍要求配套
编译 ABI/工具链；不承诺任意 C++ 标准库之间的二进制兼容。

Config 指定 UID、目录、命名空间、扫描上限；默认 max_topics=256（分别限制池和进程项）、
max_blocks=4096。无效配置抛 invalid_argument，文件级异常通过 issues 返回。
池 Scan 带 api_version=1；扫描上限通过 truncated 明确报告。

只读快照使用 O_RDONLY/pread，检查 UID/文件类型/布局/长度/身份，拒绝符号链接，
不创建业务池、不加入会话租约、不锁共享元数据、不消费载荷、不触发回收。
目录为空不会创建文件。快照为尽力并发采样，多字段不保证来自同一时刻；瞬时计数不一致
不直接证明损坏。其他进程退出、替换文件、初始化未完成均可能产生短暂读取错误。

## 开启与采集

业务进程启动前设置：

```bash
export AUTODRRT_COMM_METRICS=1
# 启动实际业务发布/订阅节点；只在进程首次使用统计时读取开关。
```

默认关闭；关闭时不创建诊断文件、不读取计时时钟，但埋点仍有函数/分支开销。
启用后初始化每进程独立的 4096 字节 mmap 统计文件：
`/dev/shm/autodrrt_metrics_v1_u<uid>_p<pid>_s<start>__<namespace>`，权限 0600。
记录不含消息载荷，生命周期独立于业务池，不改变 V3 State/BlockDesc 布局。
统计热路径使用原子累计；含进程身份检查及计时成本，不能宣称零开销。

初始化失败不抛出到业务路径、不覆盖既有同名文件；`MetricsAvailable()` 返回 false。
该值应在进程的正常初始化/业务上下文检查；不要把首次诊断初始化放到自建的裸 heaphook 窗口中。
正常退出尝试删除本进程统计文件，SIGKILL/_exit 等可能遗留最后快照。观察者报告 alive/dead/unknown，
不自动删除；同 UID 与命名空间可见性的要求与共享池观测相同。
业务使用 fork 时仍遵守核心的会话约束；统计不会让继承的子进程写入父进程记录，重新 exec 后才建立自身记录。

在同一共享内存/PID 可见环境和 UID 下启动监测：

```bash
ros2 run autodrrt_comm_monitor monitor_node --ros-args -p comm_namespace:=my_scope
ros2 topic echo /autodrrt_comm/diagnostics
```

未设置的配置不会自动采用 Config 中的环境命名空间；ROS 节点已有自己的环境/参数解析。
只读接口本身不受通信创建段授权门禁影响，也不授予发布/订阅权限。

## 指标语义

计数是**每进程、跨话题聚合**，不是每话题精确计数，也不是跨进程 ACK。

| 指标 | 语义 |
| --- | --- |
| borrow_attempt/acquired/empty | 进入块获取、获得写块、未获得块；acquired 不表示对象已构造或提交 |
| hook_failure/constructor_failure/window_exhausted | 开启窗口失败、对象构造抛异常、发布检查发现窗口回退到私有堆 |
| publish_attempt/committed/exception | 进入 publish、块发布流程提交、publish 抛出异常；未发布 loan 不计 committed |
| no_subscribers | 发布时未发现活跃订阅份额；不表示 API 调用失败 |
| notify_success/queue_full/peer_missing/other_failure | mqueue 单个订阅通知结果；成功只表示入队，不代表回调完成 |
| read_acquired/rejected | 普通通知取得/未取得读持有；retain 回放不纳入该项 |
| callback_begin/end/exception | mqueue 回调开始、正常返回、抛出异常；回调结束不等于全部共享指针已释放 |
| recovery_attempt/reaped_subscribers/reaped_writers | ReapLocked 尝试次数及删除的死亡订阅者/写块数；尝试也发生于注册等路径 |
| count_repair | NormalizeCounts 中发现位图与标量计数需要校正的块次数，不等于消息丢失数 |

通知/回调覆盖默认 mqueue 通路。DDS 适配调用部分共用块获取/发布埋点，但 V1 不提供完整
DDS 通知/回调统计，不能将相应的零值理解为 DDS 没有通信。当前没有每话题阶段计数、
跨进程消费确认、最老读引用年龄、对象大小超限专门计数或硬实时延迟界限。

每项耗时输出 samples、total_ns、max_ns，使用 CLOCK_MONOTONIC：

- lock_wait：等待话题元数据锁的时间，包含返回错误的尝试。
- lock_hold：成功获得锁后的临界区时间，正常 owner-death 修复也计入；不包含 unlock 系统调用。
- notify：mqueue 单订阅通知的打开/发送/关闭路径，含失败。
- recovery：ReapLocked 扫描，不是整个耗尽借块的全部耗时。
- callback：用户回调及周边计数/日志；不包括外部共享指针持有到释放的时间。

持锁计时使用有界 TLS 记录，不扩展原 MetadataGuard 对象；超过 128 层嵌套或时钟读取失败可使样本缺失。
累计值不是区间速率。取区间差值时要按 PID+start 识别进程、处理重启/计数回退和并发快照。
max 是进程历史最大值，不能用 max 差值当作区间最大值；没有直方图，不推导 p99。

## 发布结果与一致性

原 publish 返回序号的签名保持不变。序号产生于借块，不能证明提交；committed 表示完成
块发布，不保证有订阅者、所有通知成功或业务已处理。部分通知失败可以与 committed 同时发生。
本版通过计数与明确语义定位问题，没有新增同步 ACK 或结构化 PublishResult 返回类型。

指标先后更新与观察读取可交错：例如 publish_attempt 暂时大于 committed+exception 是可能的；
不能对单次快照做精确等式断言来判定故障。计数依旧是尽力诊断，强杀时可能缺少末尾事件。

## 测试与开销测量

核心 CTest 含 metrics_on、metrics_off、metrics_init_failure：覆盖阶段计数、通知队列满/消失、
窗口耗尽、构造异常、只读采集、坏文件/符号链接、初始化失败不阻断通信。
monitor_snapshot 验证真实池的活跃与退订引用、自动回收和观察只读性。
ROS integration.py 额外校验进程统计及恢复计数可被独立监测节点读取。

```bash
python3 tests/benchmark_metrics.py --binary /path/to/autodrrt_comm_test_metrics \
  --output /path/to/benchmark.json
```

该微基准交替执行开关模式各 7 轮，每轮预热 1000 次、测量 100000 次。
场景是无订阅者、1×4 KiB 池、空 vector 消息，不含真实载荷填充或通知 fanout；
测量循环总耗时/消息数，不是端到端延迟分位数。未控制锁频/亲和性，不能外推到其他设备或业务。
默认关闭是必要设计选择，启用全量计数和计时时应按目标业务再评估。
最终实测值和环境见源码仓库的 `docs/validation/2026-12-11-p0-diagnostics.md`（SDK 文档不附内部验证目录）。
