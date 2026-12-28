# 根据日志判断节点是否正常工作

接收端退出后持续 `borrow_empty` / 空 loan 的专项分析与原送测库 Orin 对照，见 [2026-11-27 退出回收分析](troubleshooting/2026-11-27-borrow-after-reader-exit.md)。
池几何正常不代表有可写块；需结合只读块状态脚本检查 writing、pending、readers 和拥有者进程。

适用范围：0.3.0 客户调试版及 0.4.x 的默认 mqueue 通路。本文使用的事件名与包内实现一致。
日志开关与详细限制见 [DEBUGGING.md](DEBUGGING.md)，安装方法见
[CUSTOMER_QUICKSTART.md](CUSTOMER_QUICKSTART.md)。

## 1. 先确定“正常”指什么

**进程存在、创建成功、发布返回、通知送达、回调完成是不同的观察结果。**
按下面层次逐级确认，不能跳过发送端直接认定订阅端有问题。

| 要确认的事情 | 应观察的日志 | 能得出的结论 |
|---|---|---|
| 发布对象已创建 | `publisher_ready` | 创建完成；不能证明业务触发过发送 |
| 订阅对象已创建且派发线程已启动 | `subscription_ready`；debug 下还有 `dispatch_start` | 初始化完成；不能证明已收到消息 |
| 发布操作正常返回 | `publish_return` | 本次 API 返回了 seq；`delivery_ack=false` 明确表示没有接收确认 |
| 通知发送成功 | `notify_sent`，摘要中 `notified` 增加 | 对应订阅者队列接受了通知；不能证明读块或回调成功 |
| 订阅进程收到通知 | `notify_received` | 通知已取出；仍可能读块失败 |
| 共享块取得成功 | `read_acquired` | 已取得本次读句柄，准备交给回调 |
| 进入客户回调 | `callback_begin` | 回调即将执行，尚未确认完成 |
| 客户回调正常返回 | 同一条消息的 `callback_end` | 回调同步执行部分正常返回；不等于业务数据正确或异步下游完成 |

有限批次测试中，要同时核对实际发布数、目标订阅者的回调完成数，以及应用层的数据校验结果。
“没有 error/warn”“进程没有退出”“库的 received 计数增加”都不能单独证明节点正常。

## 2. 收集一组可比较的日志

两个终端均 source 同一套新工作区。先启动订阅端，再启动发布端；每次测试使用新日志文件。

```bash
# 订阅端：-v 让示例输出每帧业务接收记录
AUTODRRT_COMM_LOG_LEVEL=debug \
  ros2 run autodrrt_comm ros_listener -v 2>&1 | tee sub.log
```

```bash
# 发布端：128 个 double，间隔 100 ms，共尝试 20 次
AUTODRRT_COMM_LOG_LEVEL=debug \
  ros2 run autodrrt_comm ros_talker 128 100 20 2>&1 | tee pub.log
```

发布端结束后，等待订阅端处理完毕，再在订阅终端按 Ctrl+C 保存末尾统计。
`20` 是示例的发送尝试数，仍须查看最终 `published`，不能直接当作成功发布数。
自有业务程序替换上述包名、可执行文件和参数即可。

检查日志确实开启：

```bash
grep -E 'event=(publisher_ready|borrow_begin|publish_return) ' pub.log
grep -E 'event=(subscription_ready|dispatch_start|callback_end) ' sub.log
```

如果完全没有新增事件，依次确认：环境变量传到了实际业务进程、值是小写 `debug`、
客户节点已使用新头文件重新编译、运行时加载的是配套新库。启动前设置后重启进程，
不要只在另一个终端 export。`info/warn/error` 不输出逐帧 debug 事件。
ROS 的 `--log-level debug` 不能替代 `AUTODRRT_COMM_LOG_LEVEL=debug`。
日志默认到 stderr，因此必须保留 `2>&1`。

可辅助核对安装与进程状态：

```bash
ros2 pkg prefix autodrrt_comm
ps -p <实际节点PID> -o pid,stat,etime,args
```

这些命令只证明环境或进程状态。`ros2 topic list/echo/hz` 不能直接查看这条共享内存通路。
还应保存退出码、异常和系统崩溃信息；使用管道时，`tee` 的退出码不等于节点退出码。

## 3. 一帧正常收发应有什么事件

下面省略时间、PID/TID、块号等字段，只展示单发布者、单订阅者的一帧示意：

```text
# pub.log
event=publisher_ready topic='/autodrrt_comm/chatter' ...
event=borrow_begin topic='/autodrrt_comm/chatter'
event=borrow_acquired topic='/autodrrt_comm/chatter' seq=1 ...
event=publish_begin topic='/autodrrt_comm/chatter' seq=1 ...
event=notify_sent topic='/autodrrt_comm/chatter' seq=1 peer_pid=200 sub_id=1 ...
event=publish_notify_summary topic='/autodrrt_comm/chatter' seq=1 subscribers=1 notified=1 failed=0 transport=mqueue
event=publish_return topic='/autodrrt_comm/chatter' seq=1 ... delivery_ack=false

# sub.log
event=subscription_ready topic='/autodrrt_comm/chatter' sub_id=1 slot=0 ...
event=dispatch_start topic='/autodrrt_comm/chatter' sub_id=1
event=notify_received topic='/autodrrt_comm/chatter' sub_id=1 seq=1 ...
event=read_acquired topic='/autodrrt_comm/chatter' seq=1 slot=0 ...
event=callback_begin topic='/autodrrt_comm/chatter' sub_id=1 seq=1 ...
event=callback_end topic='/autodrrt_comm/chatter' sub_id=1 seq=1
```

正常日志有这些特点：

- 创建阶段，两端话题一致，实际 `blocks/block_size` 满足消息规格；队列名的命名空间一致。
- 稳定运行后，目标订阅者对应的通知成功，`failed=0`；订阅端相应 seq 的回调能返回。
- 有限批次结束并排空后，发布记录与目标订阅者的完成记录能对应；业务校验也通过。
- 正常停止时可看到 `publisher_stop`、`subscription_stop_begin`、`dispatch_stop`、
  `subscription_stopped`。`subscription_stop_begin` 后迟迟没有 `subscription_stopped`，
  应检查是否在等待未退出的回调线程。

**不要要求两份日志严格按上述文字顺序出现。** 派发线程与启动线程可能交错；
`mq_send` 成功后，订阅端可能已开始处理，而发布端尚未打印 `notify_sent` 或 `publish_return`。
正常收发应按同一轮测试中的话题、seq 和订阅身份关联。

## 4. 看字段时注意什么

| 字段 | 解释与用法 |
|---|---|
| `mono` | 本机单调时间，秒.纳秒；可用于同机本轮测试的时间关联，不是日期时间 |
| `pid/tid` | 打印日志的进程/线程；可识别节点重启、回调线程与业务线程 |
| `topic` | 实际传入库的话题字符串，必须完全一致 |
| `seq` | 话题段在借用时预留的序号；未发布借用也会消耗序号，缺号不能直接算丢包 |
| `block` | 块池中的槽位，会循环复用；同一块号不表示同一条消息 |
| `peer_pid/sub_id` | 发送目标身份；与订阅端日志的 PID、sub_id 核对 |
| `slot` | 共享段中的订阅槽位；从 `subscription_ready` 对应到 `read_acquired/read_rejected` |
| `subscribers/notified/failed` | 本次有效订阅者数、成功入队通知数、通知失败数；不是消息接收确认数 |
| `blocks/block_size` | 实际使用的池配置；`requested_*` 只是请求值，已有段可能沿用旧配置 |
| `used_bytes/bytes` | 借用窗口占用或通知携带的数据大小，包含对象和分配开销，不等于业务载荷字节数 |
| `received` | 库进入回调前增加的计数，不能作为业务处理成功计数 |

同一进程中的不同订阅可共享 PID，需继续区分 sub_id/slot。节点重启、话题段重建、
最新帧回放或多个订阅都会影响 seq/计数的对应方式，不要合并几轮日志直接比较总数。

## 5. 按最后通过的阶段定位问题

| 日志现象 | 当前能确认什么 | 下一步操作 |
|---|---|---|
| 有 `publisher_create`，无 `publisher_ready` | 创建没有完整完成 | 找创建失败日志、授权错误、映射错误或异常；保留完整 stderr |
| 有 `subscription_create`，无 `subscription_ready` | 订阅初始化未完整完成 | 查 `subscription_queue_failed`、`subscription_pipe_failed`、`subscription_registry_full` 或抛出的异常 |
| 有 `publisher_ready`，始终无 `borrow_begin` | 尚未观察到借用调用 | 核对业务发送条件、定时器、上游输入；先确认 debug 确实生效 |
| `borrow_empty` 持续出现 | 没有取得可写块，本次未发布 | 查未释放句柄、订阅积压及块数；不要直接认定通知层故障 |
| `borrow_recovery_checked` | V3 已在元数据锁内检查死进程份额并校正计数 | `removed_subscribers` 表示移除数量，后续 `borrow_acquired` 才证明借块成功 |
| `borrow_pool_exhausted` | 恢复检查后仍无可用块 | 查看 writing/reader/pending 块数；活跃读引用不能强制覆盖，各类块数可能重叠 |
| `borrow_failed` | 借用准备失败 | 按 reason 查 heaphook 链接或消息对象大小 |
| 有 `borrow_acquired`，无 `publish_begin` | 只确认取得块，尚未观察到发布准备完成 | 查构造/填充异常、提前返回、阻塞、崩溃；取得块不代表消息已填好 |
| `loan_discarded` | 借用被释放，未完成发布 | 查业务放弃发送路径；也可能是容量不足导致库主动丢弃，结合 `publish_failed` |
| `publish_failed reason=borrow_window_exhausted` | 消息未按要求完整放入共享块，本次被拒绝 | 统计完整消息占用和动态分配，调整块大小或填充方式；不要移动普通堆消息整体入 loan |
| `publish_no_subscribers` 或摘要 `subscribers=0` | 本次没有有效订阅者 | 先确认订阅已就绪且对象仍存活，再核对话题、命名空间、IPC 环境和权限 |
| `notify_open_failed` | 目标队列未能打开 | 按 errno 检查队列是否存在、订阅是否退出或权限是否一致 |
| `notify_send_failed` | 本次目标通知未成功发送 | `EAGAIN` 优先查队列积压、回调阻塞、订阅线程停止或处理速度不足 |
| 有 `notify_sent`，目标订阅端无 `notify_received` | 队列已接受通知，但还未观察到取出 | 先核对 peer_pid/sub_id、队列和命名空间；查派发线程、回调是否卡住及日志是否完整 |
| 有 `notify_received`，随后 `read_rejected` | 通知到达，但共享块未交付回调 | 按 reason 检查过期/重复通知、块被复用或参数异常；不能再说“通知没到” |
| 有 `callback_begin`，无对应 `callback_end` | 回调尚未被观察到正常返回 | 查日志末尾是否截断、回调阻塞、进程退出或崩溃；出现 `callback_exception` 时查 what |
| 回调持续完成，客户仍说没有业务数据 | 通路已到达回调，业务结果尚未确认 | 查消息内容、过滤条件、业务计数、异步队列及下游接口 |

Linux 上常见 errno：`2/ENOENT` 队列不存在，`13/EACCES` 权限不足，`11/EAGAIN` 队列满。
`22/EINVAL` 可能是队列参数或系统限额问题，需结合具体失败事件判断。

`read_rejected reason=no_pending_share` 表示没有可认领份额，可能是回收、重复通知或本就没有份额；
`sequence_mismatch` 表示块的实际序号已改变。DROP_OLDEST 下积压通知被淘汰可能出现这两类事件，
应结合业务丢帧要求判断，不能仅凭该事件断定共享内存损坏。

## 6. 不要把可恢复事件当成节点故障

- `notify_depth_fallback` 后出现 `subscription_ready`：第一次队列深度请求被拒绝后，
  已按日志所示深度成功重试。应记录最终深度，而不是只看到 errno=22 就判启动失败。
- `segment_reused` 或采用已有几何：可能是正常复用；检查实际容量是否足够。
  修改配置不会自动扩大已有池。需要重建时先停止全部相关业务再处理旧资源。
- 订阅启动前的 `publish_no_subscribers`：本次消息确实没有目标订阅者，但不代表之后也无法通信。
  要观察订阅就绪后是否持续发生。
- `subscribers_reaped`：表示移除了已退出订阅者的记录，不表示所有共享内存已清空。
- `block_reclaimed`：DROP_OLDEST 正在回收待处理的旧块，提示积压/容量问题，不是可靠重传。

## 7. 统计一轮测试的阶段数与消息对应关系

以下命令只适合 **同一轮、一个发布者、一个目标订阅者、没有重启、没有 retain 回放**，
并假定 `pub.log/sub.log` 包含完整 debug 输出。先让有限批次发送结束、回调排空再统计。
多个订阅、合并日志或截断日志，必须先按 PID、sub_id、话题和测试轮次拆分。

将 TOPIC 改为客户实际传入的完整话题；示例话题如下：

```bash
TOPIC=/autodrrt_comm/chatter python3 - <<'PY'
import collections
import os
import re

topic = os.environ['TOPIC']

def read(path):
    records = []
    with open(path, encoding='utf-8', errors='replace') as stream:
        for line in stream:
            if not line.startswith('[autodrrt_comm] mono='):
                continue
            t = re.search(r"\btopic='([^']*)'", line)
            e = re.search(r'\bevent=(\w+)\b', line)
            s = re.search(r'\bseq=(\d+)\b', line)
            if t and e and t.group(1) == topic:
                records.append((e.group(1), int(s.group(1)) if s else None))
    return records

tx, rx = read('pub.log'), read('sub.log')
for name, records, stages in (
    ('TX', tx, ['borrow_begin', 'borrow_acquired', 'borrow_empty',
                'loan_discarded', 'publish_failed', 'publish_return',
                'publish_no_subscribers', 'notify_sent',
                'notify_open_failed', 'notify_send_failed']),
    ('RX', rx, ['notify_received', 'read_acquired', 'read_rejected',
                'callback_begin', 'callback_end', 'callback_exception']),
):
    counts = collections.Counter(event for event, seq in records)
    print(name, ' '.join(f'{event}={counts[event]}' for event in stages))

published = {seq for event, seq in tx if event == 'publish_return'}
completed = {seq for event, seq in rx if event == 'callback_end'}
print('publish_return 唯一seq数:', len(published))
print('callback_end 唯一seq数:', len(completed))
print('已发布但未观察到回调完成的seq（最多30个）:', sorted(published - completed)[:30])
print('回调已完成但发布日志中未匹配的seq（最多30个）:', sorted(completed - published)[:30])
PY
```

在本文的 20 次示例中，正常应看到 `publish_return=20`、`notify_sent=20`、
`callback_begin=20`、`callback_end=20`，两端唯一 seq 集合一致；最终业务统计为
`published=20 drops=0` 和 `listener: received=20`。仍需核对业务数据校验结果。

如果发布返回 20、目标回调完成 0，不能仅依据发布返回声称“发送端正常”：
继续查看是否 `subscribers=0`、通知失败或读块被拒绝。
计数相等但唯一 seq 数较少可能存在重复或多轮混合；计数总和本身不足以判定正常。
异步业务还需另外统计其入队、出队和最终处理结果。

## 8. 日志能证明的边界与反馈材料

库不知道业务是否应当发送、填充的数据是否符合客户语义，也不会校验消息载荷。
当前线程处于活动借用窗口时抑制新增日志；部分错误会通过异常向应用返回而没有独立日志，
业务应在 loan 释放后记录异常。因此日志缺少某个事件只表示未观察到，不能替代异常与进程检查。
日志文件也可能因截断、磁盘满或收集不完整缺少结尾。

debug 会增加 I/O 和时序开销，慢日志接收端甚至可能阻塞；只用它定位功能问题，不作性能基准。
判断频率与回调耗时时，需记录目标规格并考虑日志开销；不能从某个时间间隔武断判定是否达标。

反馈时附上：包内 manifest、两端完整启动命令、从启动到停止的 stdout/stderr、
话题与消息类型、预期发送数/频率/载荷、最终发布/接收统计，以及进程退出码或崩溃信息。
保留现场后再考虑清理。0.4.0 使用租约保护的安全工具，活跃会话拒绝清理；见 [RESOURCE_LIFECYCLE.md](RESOURCE_LIFECYCLE.md)。旧版脚本的全局删除仍只能在全部旧业务停止后执行。
