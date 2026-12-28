# autodrrt_comm_bag 0.1.0

独立的业务消息录制/回放工具，与 `autodrrt_comm_monitor` 解耦。通过公开收发 API 访问消息，使用 ROS2 Humble rosbag2/SQLite3 保存标准 CDR 数据，不导出共享内存指针，也不需要开放核心库源码。

与只读 monitor 不同，本工具是实际订阅者/发布者，会占用订阅槽，订阅尚不存在的话题时也可能创建共享池。序列化与写盘有开销，不能保证零丢失。客户业务消息定义、SDK、UID、资源 namespace 和共享内存/PID 环境必须匹配。

## 仓库职责与兼容性

本目录是独立 Git 仓库，与核心、监测和评测仓库并列。工具只通过公开收发 API 链接已安装的 SDK，不复制或编译核心实现，不依赖 monitor。核心构建见 [核心 README](../autodrrt_comm_unified/README.md)，只读诊断见 [监测 README](../autodrrt_comm_monitor/README.md)。

当前工具为 0.1.0，已分别配套原客户 0.4.1 TRIAL SDK 与内部 0.5.0/V4 SDK 验证。源码可以分别编译配套两版；一套可执行文件不能因此跨 ABI 混用。完整记录见 [录制/回放验证](docs/validation/2026-12-15-bag.md)。

```text
autodrrt_comm_bag/
├── CMakeLists.txt、package.xml
├── src/bag.cpp       record / info / play 与显式类型适配
├── test/             动态消息夹具及隔离端到端回归
└── docs/validation/  工具验证与边界
```

## 构建

先加载 ROS2 Humble 和配套 SDK 工作区。本仓库根目录就是 ament 包，可以直接在此构建，也可以放进新工作区的 `src/`：

```bash
source /opt/ros/humble/setup.bash
source /你的SDK工作区/install/setup.bash
colcon build --packages-select autodrrt_comm_bag
source install/setup.bash
ros2 run autodrrt_comm_bag bag --help
```

若要从相邻核心源码开始，请先在核心仓库运行 `colcon build --base-paths ros2/autodrrt_comm`，再加载该构建的 install/setup.bash；bag 不自动查找相邻核心源码或替换已安装 SDK。

依赖 `rclcpp`、`std_msgs`、`sensor_msgs`、`rosbag2_cpp`、`rosbag2_storage` 和 SQLite3 存储插件。源码使用公开收发接口；应针对客户实际 SDK/架构重编译，不能直接拷贝其他架构的可执行文件或混装核心库。

2026-12-15 已在 Orin/Humble 分别针对原客户 0.4.1 TRIAL SDK 和内部 0.5.0/V4 SDK 编译并通过 13 项端到端检查。两套构建各自加载配套核心，未替换原 SDK，也未续期授权。

## 录制业务消息

```bash
ros2 run autodrrt_comm_bag bag record \
  --output /data/bags/lidar_case_001 \
  --topic /sensing/lidar/scan=sensor_msgs/msg/LaserScan \
  --duration 60
```

`--output` 必须是尚不存在的目录。多个话题重复填写 `--topic`，最多 32 个；当前没有可靠的全量类型注册表，不提供自动识别任意类型的 `-a`。

首版适配类型：`std_msgs/msg/String`、`std_msgs/msg/Float64MultiArray`、`sensor_msgs/msg/Image`、`sensor_msgs/msg/PointCloud2`、`sensor_msgs/msg/LaserScan`、`sensor_msgs/msg/Imu`。自定义消息需要使用匹配的消息包，并在类型适配表中显式增加类型。类型名填错可能造成错误解释原生对象，必须与业务定义核对。

先启动录制，看到 `READY record` 后再启动测试发送端；已经发出的历史消息不会自动补齐。记录时间是录制端回调入口的系统时间，消息内原有 header 时间戳保持不变。

| 参数 | 默认值 | 作用 |
| --- | --- | --- |
| `--duration` | 0 | 秒；0 表示持续到 Ctrl-C、写盘错误或空间不足 |
| `--queue-bytes` | 67108864 | 序列化私有队列容量；按缓冲容量计，不含线程/队列节点等额外内存 |
| `--queue-messages` | 1024 | 队列条数上限 |
| `--split-bytes` | 1073741824 | 单个数据库文件分卷阈值；0 关闭分卷，不是全部历史文件容量上限 |
| `--min-free-bytes` | 1073741824 | 写入前检查的磁盘可用空间下限；低于阈值停止，不删除历史包 |
| `--namespace` | 继承环境 | 设置本进程 `AUTODRRT_COMM_NAMESPACE` |
| `--block-num` | 16 | 创建新共享池时的块数 |
| `--block-size` | 4194304 | 创建新共享池时的块大小；需覆盖完整动态消息 |
| `--notify-depth` | 16 | 录制订阅者的通知队列深度，受系统 mqueue 限制 |

已有池按核心 API 的兼容规则处理几何参数。应优先让业务发布者使用正确配置建池，尤其是大消息场景。

回调只在序列化期间持有共享读引用；私有队列满时丢弃新录制项并计数，不等待磁盘。队列之外还存在每个并发回调的临时序列化缓冲和一个写盘项，不能把 queue-bytes 当作整进程内存上限。

正常 Ctrl-C 会停止订阅、排空已接纳队列、关闭 bag 并写摘要。强杀/断电不能保证完成 metadata 或摘要；这不提供事务持久化承诺。磁盘空间检查存在并发变化窗口，实际写盘失败会记录并停止。

## 查看与回放

```bash
ros2 run autodrrt_comm_bag bag info --input /data/bags/lidar_case_001
ros2 bag info /data/bags/lidar_case_001

# 回到 autodrrt_comm：默认发布到 /replay + 原话题名，按录制间隔回放。
ros2 run autodrrt_comm_bag bag play \
  --input /data/bags/lidar_case_001 --rate 1 --startup-delay 2

# 发布到标准 ROS2/DDS，方便已有 ROS2 工具读取。
ros2 bag play /data/bags/lidar_case_001
```

本工具 `play` 的默认前缀为 `/replay`；如需原话题名，可显式传入 `--prefix ''`。先启动接收端，再开始回放；startup-delay 是启动等待，不是发现所有订阅者或消费 ACK。`--rate 2` 为两倍速，系统调度或发布耗时可能使实际回放滞后。

录制时间来自系统时钟，不是设备硬件时间；系统校时可能影响时间间隔。回放按 bag 中的读取顺序和时间差调度，负间隔立即处理，不提供跨设备时钟同步或严格业务因果顺序保证。

回放重新在共享块内构造消息，动态成员深拷贝进当前借用窗口。header 时间戳不改写，不发布 `/clock`，不提供暂停、seek、循环或严格实时调度。借块/发布失败计入 errors，继续后续消息，返回非零状态。

## 添加自定义消息类型

当前工具使用编译时类型适配表。仅在命令行填写新的类型名不会自动获得支持；需要增加消息依赖和类型表项，再重新编译工具。录制、回放共用适配表，不需要修改核心库、monitor 或原有业务算法。

下面以 `my_msgs/msg/TrackedObjects` 为示例。请替换成客户实际的消息包、类型名和生成头文件；该示例类型不包含在本源码包中。

### 1. 准备匹配的消息开发包

需要该消息包源码，或为目标平台/ROS2 版本构建的开发安装包，包括生成头文件、CMake 配置和类型支持库。只有 `.msg` 文件或一个类型名称，不足以直接编译工具。

消息定义、嵌套消息依赖、生成代码及相关 ABI 必须与业务端匹配。核心目前不会通过类型指纹验证录制端填写的类型，类型不匹配可能导致错误读取，不能用“编译通过”代替兼容性检查。客户无需提供业务算法源码。

### 2. 在 package.xml 添加依赖

在本包 `package.xml` 的其他 `<depend>` 附近加入：

```xml
<depend>my_msgs</depend>
```

### 3. 在 CMakeLists.txt 添加消息包

在其他 `find_package` 附近加入：

```cmake
find_package(my_msgs REQUIRED)
```

修改已有的 `ament_target_dependencies(bag ...)`，将 `my_msgs` 加入列表：

```cmake
ament_target_dependencies(bag
  autodrrt_comm rclcpp std_msgs sensor_msgs
  rosbag2_cpp rosbag2_storage my_msgs)
```

### 4. 在 src/bag.cpp 注册类型

在头文件区域加入生成头文件。ROS2 的 `TrackedObjects` 通常对应 `tracked_objects.hpp`，以消息包实际生成文件为准：

```cpp
#include "my_msgs/msg/tracked_objects.hpp"
```

找到 `WithType()`，在其他 `TYPE(...)` 后、`#undef TYPE` 前添加：

```cpp
TYPE("my_msgs/msg/TrackedObjects", my_msgs::msg::TrackedObjects)
```

字符串是 CLI/bag 使用的 ROS 类型名，右侧是生成的 C++ 类型。该注册项同时启用录制序列化和回放适配。常规 ROS2 生成消息的字符串、数组和嵌套消息由通用路径处理，不需要逐个手写字段转换。

回放路径依赖消息可默认构造并深拷贝赋值；动态成员必须满足核心借用窗口的共享分配要求。不要把带任意私有指针、普通 shared_ptr、文件句柄或自定义资源管理逻辑的普通 C++ 类直接注册成 ROS 消息。

### 5. 加载消息环境并重新编译

若消息包已经在另一工作区编译安装，在 bag 工具工作区执行：

```bash
source /opt/ros/humble/setup.bash
source /你的SDK工作区/install/setup.bash
source /你的消息工作区/install/setup.bash

colcon build --packages-select autodrrt_comm_bag
source install/setup.bash
```

若 `my_msgs` 源码和本工具在同一个新工作区，可以先 source ROS2 与配套 SDK，再执行 `colcon build --packages-select my_msgs autodrrt_comm_bag`，最后 source 该工作区的 install/setup.bash。嵌套依赖也需要预先安装，或在构建时选中相应源码包。

录制、回放和标准 ROS2 工具运行时也应加载消息包的安装环境，确保能找到类型支持库。

### 6. 录制与回放

以下话题名同样只是示例：

```bash
ros2 run autodrrt_comm_bag bag record \
  --output /data/bags/objects_001 \
  --topic /perception/objects=my_msgs/msg/TrackedObjects \
  --duration 60

ros2 run autodrrt_comm_bag bag info --input /data/bags/objects_001

# 接收端应订阅 /replay/perception/objects，并使用匹配的消息类型。
ros2 run autodrrt_comm_bag bag play \
  --input /data/bags/objects_001 --rate 1 --startup-delay 2
```

新增类型较大时，应重新评估块大小、动态分配累计开销和录制队列容量。设置 `--block-size` 不会自动扩容已经存在的业务共享池，应与发布端配置一起确认。

### 7. 验证及常见问题

使用独立测试话题完成“业务发送 → 录制 → 回放 → 接收”闭环，比较消息 ID、全部字段、字符串和数组内容；覆盖空数组、长字符串、嵌套成员及最大预期载荷。现有 13 项回归只覆盖六种内置类型，不会因为增加表项就自动验证新增类型；可在 `test/fixture.cpp` 和 `test/integration.py` 中扩展相应数据生成、类型列表和结果断言。

| 现象 | 检查内容 |
| --- | --- |
| CMake 找不到 my_msgs | 是否先编译并 source 消息包安装环境；包名与 CMake 名是否一致 |
| 找不到头文件或 C++ 类型 | 生成头文件名称、消息命名空间，以及目标依赖是否填写正确 |
| `unsupported message type` | 是否把类型加入 WithType、重新编译，并加载了新工作区；CLI 类型字符串是否完全一致 |
| 运行时找不到消息类型支持库 | 消息包安装文件是否完整，运行前是否 source 了匹配环境 |
| 数据异常或进程崩溃 | 先核对真实消息定义、实际加载的核心/消息库、ABI 和类型名；停止该错误适配，不能只反复重试 |
| 回放借块失败或窗口容量不足 | 检查池占用、读引用、完整动态消息大小及构造分配开销；不要只按 sizeof 设置块大小 |

## 结果与故障分析

录制结束输出并保存 `autodrrt_bag_summary.txt`：`received` 表示进入录制回调的数量，`saved` 表示 writer 接受的写入数量，`dropped` 表示工具已知的队列拒绝/未写入项，`errors` 表示序列化或写盘等错误。

即使 dropped/errors 都为 0，也不能证明上游到录制端没有损失；通知溢出、核心丢旧或业务漏发需要发送端消息 ID 对账。saved 不等同于断电后一定落盘。回放 published 也不是接收 ACK。

退出码：0 正常结束且无工具已知丢弃；1 参数/初始化等错误；2 已知丢弃、写盘/序列化或回放发布失败。应同时保存 stdout/stderr、摘要与发送端消息记录，不只发送数据库单文件。

## 同时记录 monitor 诊断

monitor 继续发布标准诊断话题。可用另一个 rosbag2 录制进程保存，业务 bag 与诊断 bag 分目录：

```bash
ros2 bag record -o /data/bags/diagnostics_case_001 /autodrrt_comm/diagnostics
```

两份记录通过时间线关联。业务日志 stderr 不会自动进入业务 bag；需要启动脚本单独保存。这样 monitor、业务录制与日志采集可独立启停。

实现依据：[Humble rosbag2 Writer](https://github.com/ros2/rosbag2/blob/humble/rosbag2_cpp/include/rosbag2_cpp/writer.hpp)、[Reader](https://github.com/ros2/rosbag2/blob/humble/rosbag2_cpp/include/rosbag2_cpp/reader.hpp)。本工具不修改业务共享协议或核心授权。

## 开发验证

启用 `BUILD_TESTING` 后可执行 `colcon test --packages-select autodrrt_comm_bag`。回归在随机资源 namespace 中启动自己的测试进程，验证六种类型的全部字段及动态载荷、分卷、标准 bag 信息读取、池耗尽、参数拒绝、队列拒绝计数和正常中断收尾；不接入现有业务话题。

Orin/Humble 验证不替代客户 RK3588 原生环境、实际消息定义、真实频率与磁盘性能验收。核心 SDK 与授权应继续使用客户配套版本，不因安装本包而替换。
