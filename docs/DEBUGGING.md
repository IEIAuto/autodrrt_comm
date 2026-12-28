# 收发无数据时的调试日志

本功能用于统一仓库 0.3.0 及 0.4.0 开发版。历史 v0.2.1 客户包没有这个开关。
要根据日志判断节点状态、定位中断阶段并统计实际收发记录，见 [日志分析指南](LOG_ANALYSIS.md)。
更新时使用配套的新头文件、核心库和 heaphook 库，并重新编译收发节点：
收发 API 是模板，仅替换 `.so` 无法补上旧可执行文件中的日志观察点。
日志功能本身不改变 `publish()` 的返回语义。0.4.0 新增的 v3 生命周期协议另有布局升级，见 [RESOURCE_LIFECYCLE.md](RESOURCE_LIFECYCLE.md)。

## 开启与收集

日志级别通过 `AUTODRRT_COMM_LOG_LEVEL` 配置，进程首次在借用窗口外使用日志功能时读取一次。
必须在启动进程前设置；修改后重启进程。支持小写 `off`、`error`、`warn`、`info`、`debug`，
未设置、空值或其他值均按 `off` 处理。级别包含比自己更严重的日志。

```bash
# 先启动订阅端，在另一个终端启动发布端。替换实际包名、程序名和参数。
AUTODRRT_COMM_LOG_LEVEL=debug ros2 run <包名> <订阅程序> <参数> 2>&1 | tee sub.log
AUTODRRT_COMM_LOG_LEVEL=debug ros2 run <包名> <发布程序> <参数> 2>&1 | tee pub.log
```

直接运行二进制、通过 launch 或服务启动时，同样把环境变量传给实际收发进程。
默认输出到 **stderr**，没有单独的库日志文件，不依赖 ROS 日志级别；
已有的初始化错误输出保持原行为，`off` 不屏蔽原有的 stderr 错误。

如果进程在第一条业务/库日志前就段错误退出，先区分启动崩溃与订阅初始化异常。
旧系统上的 heaphook 分配函数解析重入已有修复与回归，见 [RK3588 原生测试记录](validation/2026-11-19-rk3588-native.md)。
开启 debug 不能记录尚未运行到的代码；需保留退出信号和调用跟踪。

| 级别 | 新增日志内容 |
|---|---|
| error | 创建失败、发布拒绝、接收系统调用异常、回调抛异常 |
| warn | 无可写块、无有效订阅者、通知打开/发送失败、非法通知尺寸或读块参数 |
| info | 创建请求、段打开/复用、实际块池配置、队列深度回退、订阅就绪和对象退出 |
| debug | 借用开始和取得块、loan 未发布释放、发布返回、通知发送/接收、读块结果、回调进入/退出 |

日志格式示例（示意值）：

```text
[autodrrt_comm] mono=123.456000000 level=debug pid=100 tid=101 event=publish_notify_summary topic='/camera' seq=8 subscribers=1 notified=1 failed=0 transport=mqueue
```

`mono` 是本机单调时钟秒数，`pid/tid` 标识进程与线程；用同一话题的 `seq`
关联通知与回调。seq 在借用时预留，seq 有缺口不单独证明通知丢失。
库不会记录消息载荷，也不知道业务发送入口是否执行或业务填充是否正确。

## 从哪里断开

1. 两端应先看到 `publisher_ready`、`subscription_ready`，核对完整话题字符串、
   实际 `blocks/block_size`。`segment_reused` 还会显示请求配置，便于发现旧池几何被沿用。
   共享内存和消息队列须处于同一 IPC 环境；两端均使用相同消息定义和配套库。
2. 发布端应看到 `borrow_begin`、`borrow_acquired`。`borrow_empty` 表示没有可写块，
   检查未释放的借用/读句柄、处理积压和块池配置；`borrow_failed` 表示借用准备失败。
3. 之后应看到 `publish_begin`。`borrow_acquired` 仅表示取得块，发生在 hook 开窗及
   消息构造前，不能证明填充成功。没有后续发布时，检查客户代码提前返回、异常、阻塞或进程崩溃。
   `loan_discarded` 表示 loan 被释放而未完成发布；`publish_failed` 给出可记录的拒绝原因，
   如 `empty_loan` 或 `borrow_window_exhausted`。
4. 查看 `publish_notify_summary` 的 `subscribers/notified/failed`。
   `publish_no_subscribers` 表示本次没有有效订阅者；`notify_open_failed` 或
   `notify_send_failed` 会附队列名、对端 PID、sub_id 和 **原始 errno 数值**。
   Linux 常见值：2/ENOENT 队列不存在，13/EACCES 权限不足，11/EAGAIN 队列满。
   `publish_return` 带 `delivery_ack=false`：返回 seq 不是接收确认。
5. 订阅端依次应看到 `notify_received`、`read_acquired`、`callback_begin`、`callback_end`。
   `read_rejected` 的 `no_pending_share` 表示没有可认领份额（可能被回收、重复通知或未分配份额）；
   `sequence_mismatch` 表示块序号已变化，日志包含实际序号。
   有 `callback_begin`、没有 `callback_end` 时，检查回调阻塞、崩溃或异常；
   可捕获的 C++ 异常记录为 `callback_exception`，随后继续按原语义抛出，
   派发线程中未处理的异常仍可能终止进程。

开 debug 后先以小消息、1 Hz、独立新话题复现；先运行原版示例，再换客户节点。
保留日志及运行命令后再考虑停止所有相关进程、清理残留资源，避免清理运行中业务。
`ros2 topic list/echo/hz` 不能直接观察本共享内存通路。

## 借用窗口与性能边界

新增日志使用固定栈缓冲区和单次 `write(2)`，每条最多 2047 字节，超长部分截断。
保持调用线程的 errno。默认关闭时不格式化日志，也不求值宏中的参数。
为避免日志格式化干扰 heaphook，当前线程处于借用窗口时抑制新增日志（直接调用日志函数也一样）。
因此嵌套借用、把 loan 交给错误 publisher 等在活动窗口内发生的错误，仍须由应用在
loan 释放后捕获/记录异常；不能保证每一个失败都有独立日志。
业务填充异常也应由应用记录，库最多能看到未发布 loan 的释放。

debug 是逐消息日志，没有采样或限流；大量日志和慢 stderr 接收端会影响时序甚至阻塞，
不能用开启 debug 的结果作为性能基准。完成排查后恢复 `off`，或按需使用 `warn`。
即使使用 warn，持续队列满或无订阅者也可能高频输出。
Fast DDS/Cyclone DDS 当前仅增加共享段发布摘要和读块诊断，DDS 自身的发现/匹配及收发
诊断仍需对应适配层与运行环境；完整上述收发观察点面向默认 mqueue 路径。

## 本机验证

```bash
cmake -S . -B build -DAUTODRRT_LICENSE_MODE=UNLICENSED
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

`logging` 回归实际触发空 loan、无订阅者、队列满、队列不存在、读块拒绝和容量不足，
验证日志级别、errno 保持和借用窗口不受影响；`core_debug` 验证开启日志后的核心及跨进程收发。
