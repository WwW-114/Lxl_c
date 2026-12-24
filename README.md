# cpp_internet_study —— Linux 下的 C/C++ 网络编程学习

记录在 **Linux** 系统上学习 **C/C++ 网络编程** 的过程。主线是：从裸 socket 出发，
经过 IO 多路复用（epoll），再到应用层协议（HTTP）、可靠 UDP（KCP）、协程化网络 I/O，
以及基于 **io_uring** 的完成式异步 I/O。
除保留的第三方 `NtyCo-master`、`DPDK/Ustack` 使用 Makefile，`netio/io_uring`
使用 gcc + 自带的 liburing 源码，以及 `test/` 使用 gcc + pthread 外，其余子项目
统一使用 **CMake** 构建。

此外还有一个 **DPDK 用户态协议栈**分支（`DPDK/Ustack`）：用 DPDK 接管虚拟网卡，
在用户态轮询收包、解析 Ethernet/IPv4/UDP/TCP/ICMP 并回显给发送端，同时实现 ARP
应答器和 ICMP Echo Reply（支持 ping），使用 Makefile + pkg-config 构建。

此外，`component/` 是池化结构、用户态缓冲区与并发组件的学习分支，当前包含线程池、
内存池、同步 / 异步 MySQL 连接池、基于时间轮 + timerfd 的多线程定时器、用
CAS / 原子 / 内存序手写的无锁队列、从 `tcp_p2p` 抽出的用户态网络字节缓冲区、
基于有向图等待关系与独立检测线程的死锁检测、基于条件编译宏改写与哈希记录表的
C/C++ 内存泄漏检测，以及第三方日志库 spdlog 的源码阅读与学习样例。它们大多与
网络主线相对独立，其中 `user_net_buffer` 由 `tcp_p2p` 通过 CMake 链接复用。

此外，`protobuf_study/` 是 **Protocol Buffers（protobuf）** 学习分支：在 Linux 虚拟机中
用 C++17 + CMake 学习 proto3 的 `.proto` 编写、`protoc` 编译与 CMake 集成、序列化 /
反序列化 API、wire format 编码、`package` 与 C++ 命名空间以及字段兼容性等工程实践，
包含 3 个示例和 1 个 `ctest` 测试。它依赖虚拟机中已安装的 protobuf（`protoc` +
`libprotobuf`），与网络主线相对独立。

---

## 目录结构

```
cpp_internet_study/
├── netio/                        网络 IO
│   ├── multi_io/                 [C++17] 完整的 Reactor 网络库 + HTTP 服务器
│   ├── Mymulti_io/               [C++17] 对照 multi_io 手写的练习版（进行中）
│   ├── tcp_p2p/                  [C11]   Reactor + TCP 点对点通信；收发缓冲抽离到 component/；可选 KV 服务器变体
│   ├── udp_kcp/                  [C++17] 基于 KCP 的 UDP 聊天室
│   └── io_uring/                 [C]     基于 liburing 的 TCP Echo Server（SQ/CQ 完成通知）
├── project/                      综合项目
│   └── kvstore/                  [C11/C++17] 行文本协议内存 KV 存储（数组/红黑树/哈希后端）+ tcp_p2p 网络化
├── coroutine/                    [C++17 / C] 基于 ucontext + epoll 的协程网络 I/O 框架
│   └── NtyCo-master/             [C]     第三方 NtyCo 源码快照（参考实现，Makefile 构建）
├── test/                         [C]     TCP 回显服务器 QPS 压测客户端（多线程 / 多连接 / pipeline）
├── protobuf_study/               [C++17] protobuf 学习：proto3 编写 / protoc + CMake / 序列化与 wire format（CMake）
├── component/                    组件与缓冲区（非网络主线）
│   ├── threadpool/               [C11] 队列与线程池分离的有界阻塞线程池（CMake）
│   ├── Timer/                    [C++17+C11] 时间轮 + timerfd/epoll 多线程定时器（复用 threadpool，Linux）
│   ├── mempool/                  [C11] 固定大小块内存池：侵入式空闲链表 + chunk 扩容（CMake）
│   ├── mysqlconnection/          [C++17] 同步 / 异步 MySQL 连接池（Linux/libmysqlclient）
│   ├── lock_free_queue/          [C++17] 自旋锁 + SPSC / MPMC 无锁队列（CAS / 内存序）
│   ├── user_net_buffer/          [C11] 用户态字节缓冲区：Original / Ring / Chain 三后端
│   ├── deadlock_detect/          [C++17] 有向图等待关系 + 独立检测线程定时死锁检测（跨平台）
│   ├── memleak_detect/           [C11/C++17] 条件编译 + 宏改写的 C/C++ 内存泄漏检测（跨平台）
│   └── spdlog/                   [C++17] spdlog v1.17.0 源码快照 + logger/sink/格式化/异步/刷新学习样例
└── DPDK/                         DPDK 用户态协议栈
    └── Ustack/                   [C]     轮询 vmxnet3，解析 IPv4 + UDP/TCP，Makefile 构建
```

---

## 子项目一览

| 项目 | 语言 | 平台 | 构建 | 一句话说明 |
|------|------|------|------|-----------|
| [`netio/multi_io`](netio/multi_io/) | C++17 | Linux / Windows | CMake | select / poll / epoll 三种后端统一抽象，上面架 Reactor 的 `TcpServer`，再往上是自写的 HTTP 服务器 |
| [`netio/Mymulti_io`](netio/Mymulti_io/) | C++17 | Linux | 暂无 | 不看原码、照着自己的理解重写 `multi_io`，用来检验是否真的掌握了 |
| [`netio/tcp_p2p`](netio/tcp_p2p/) | C11 | Linux | CMake | 用 C 写的 epoll reactor，上面做一个**对等**的 TCP 通信程序，两端都能监听也能连接；收发缓冲抽离为 `component/user_net_buffer`，可选 Original / Ring / Chain 三后端；同一份网络层还通过 `TCP_P2P_KVSTORE` 条件编译提供多客户端 KV 服务器变体 |
| [`netio/udp_kcp`](netio/udp_kcp/) | C++17 | Linux | CMake | 基于 skywind3000 的 KCP 实现的文字聊天室：昵称登录、群聊广播、心跳断线检测 |
| [`netio/io_uring`](netio/io_uring/) | C | Linux（内核 ≥ 5.6） | gcc + 仓库内 liburing | 用 liburing 的 accept/recv/send 实现 TCP 回显；单次 shot 模型，演示 SQE/CQE、`user_data` 编码、短写与缓冲区生命周期 |
| [`project/kvstore`](project/kvstore/) | C11 / C++17 | 核心跨平台；网络版 Linux | CMake（随 tcp_p2p 构建） | 行文本协议内存 KV 存储：`SET/GET/MOD/DEL`；存储层在可变长数组 / 红黑树 / 哈希表之间由 CMake 条件编译选择；核心可独立 stdin demo，也可接入 `netio/tcp_p2p` 的 epoll reactor 变成多客户端 TCP KV 服务器 |
| [`test`](test/) | C | Linux | gcc + pthread | 面向 `io_uring/echo_server` 的 QPS 压测客户端：v1 一线程一连接同步发收；v2 多线程 × 多连接 × pipeline、应用层分帧，统计 QPS / RTT / 吞吐并验证拆包与粘包 |
| [`coroutine`](coroutine/) | C++17 | Linux | CMake | 用 ucontext 保存协程栈、epoll 唤醒协程，把同步写法跑在非阻塞 socket 上 |
| [`coroutine/NtyCo-master`](coroutine/NtyCo-master/) | C | Linux | Makefile | 第三方 NtyCo 源码快照：ucontext 协程 + epoll + dlsym hook，附 echo / HTTP / WebSocket / MySQL / Redis / 压测示例，作为自写框架的参考实现 |
| [`component/threadpool`](component/threadpool/) | C11 | Linux | CMake | 队列与线程池分离的有界阻塞线程池：mutex + 条件变量、背压、优雅/立即关闭、pending 统计 |
| [`component/Timer`](component/Timer/) | C++17 + C11 | Linux | CMake | 单层时间轮（`rounds` 跨圈）+ timerfd/epoll/eventfd 驱动，1 个事件线程 + 复用 C 线程池工作线程执行回调；学习用途，非生产级 |
| [`component/mempool`](component/mempool/) | C11 | Windows / Linux | CMake | 固定大小块内存池：侵入式空闲链表、chunk 批量申请、对齐、扩容上限、统计；基础版单线程 |
| [`component/mysqlconnection`](component/mysqlconnection/) | C++17 | Linux | CMake | 同步 + 异步 MySQL 连接池：RAII 借还、健康检查、空闲回收、有界任务队列、future/回调、统计；当前提供静态库 |
| [`component/lock_free_queue`](component/lock_free_queue/) | C++17 | Windows / Linux | CMake | 自旋锁 + SPSC / Vyukov 有界 MPMC / Michael–Scott 无界 MPMC：CAS、原子性与内存序学习；header-only，非生产级 |
| [`component/user_net_buffer`](component/user_net_buffer/) | C11 | Windows / Linux（核心）；tcp_p2p 联调仅 Linux | CMake | 从 `tcp_p2p` 抽出的字节缓冲区静态库：Original / Ring / Chain 三后端、扩缩容、非阻塞 recv/send 的半包与短写支持；已在 tcp_p2p 中联调通过，非生产级 |
| [`component/deadlock_detect`](component/deadlock_detect/) | C++17 | Linux / Windows（MSVC 未实测） | CMake | 基于有向图等待关系的死锁检测：`DirectedGraph` 邻接表 + DFS 三色找环、`DeadlockDetector` 独立线程定时扫描、`TrackedMutex` 事件追踪与可中止等待；复现 4 线程 × 4 锁环形等待并优雅退出，非生产级 |
| [`component/memleak_detect`](component/memleak_detect/) | C11 / C++17 | Linux（已验证）/ Windows（MSVC 未实测） | CMake | 条件编译开关控制的学习型内存泄漏检测：宏改写 `new` / `malloc` 等记录 `__FILE__` / `__LINE__`，固定哈希记录表 + 自旋锁，退出自动输出泄漏报告；跨 C / C++ 多文件定位到具体文件与行号，非生产级 |
| [`component/spdlog`](component/spdlog/) | C++17 | Linux（样例已验证；spdlog 本身跨平台） | CMake | 第三方日志库 spdlog v1.17.0 学习：上游源码快照 + 5 个样例（logger 创建与工厂、内置/自定义 sink、pattern/自定义标识、异步日志与溢出策略、刷新策略），讲清优势与原理；非生产级 |
| [`protobuf_study`](protobuf_study/) | C++17 | Linux（虚拟机已验证，protobuf 3.21.12） | CMake | 第三方序列化库 protobuf 学习：3 个 `.proto`（基础消息、公共类型、综合聊天消息）+ 3 个示例 + `ctest`，覆盖 proto3 语法、`protoc` 编译与 CMake 集成、序列化/反序列化 API、wire format 编码、`package`/命名空间与字段兼容性；非生产级 |
| [`DPDK/Ustack`](DPDK/Ustack/) | C | Linux（VMware 虚拟机） | Makefile | DPDK 24.11.7 接管 vmxnet3，轮询收包，解析 Ethernet/IPv4/UDP/TCP/ICMP，打印 payload 并回显；实现 ARP 应答器和 ICMP Echo Reply（ping）；含大页、vfio、VMnet、ARP 动态解析的完整排错记录 |

> `coroutine/` 目录还保留了 `setjmp/longjmp` 与 `ucontext` 的最小实验，作为理解协程切换的前置材料，详见它自己的 README。
>
> `coroutine/` 下有两套实现：主线是自己用 C++17 写的框架（显式 `co::` API、每协程独立栈）；
> `NtyCo-master/` 是原样保留的第三方 C 参考实现（`dlsym` hook libc、调度器共享栈、红黑树定时器）。
> 两者解决同一个问题，取舍不同，详见各自的 README。

### 组件与缓冲区（`component/`）

`component/` 与网络主线相对独立，关注资源复用、缓冲区管理与并发调度：

- [`component/threadpool`](component/threadpool/)：有界阻塞队列 + 固定工作线程池，
  mutex/条件变量、背压、优雅/立即关闭、pending 统计；Linux/pthread。
- [`component/Timer`](component/Timer/)：单层时间轮 + timerfd/epoll/eventfd 多线程
  定时器，1 个事件线程负责推进时间轮，复用 `threadpool` 的工作线程执行回调，
  支持一次性/周期定时器与跨圈；Linux。
- [`component/mempool`](component/mempool/)：固定大小块内存池，侵入式空闲链表 +
  chunk 批量申请、对齐、扩容上限和统计；Windows/Linux，无外部依赖。
- [`component/mysqlconnection`](component/mysqlconnection/)：同步 + 异步 MySQL
  连接池，连接复用、RAII 借还、健康检查、空闲回收、有界任务队列和
  future/回调；需要 libmysqlclient / libmariadb 与可访问的 MySQL 服务端。
- [`component/lock_free_queue`](component/lock_free_queue/)：自旋锁与三种无锁队列
  （SPSC 环形、Vyukov 有界 MPMC、Michael–Scott 无界 MPMC），用 `try_push/try_pop`
  对照线程池的阻塞队列，重点学习 CAS、原子性和内存序；header-only，跨平台。
- [`component/user_net_buffer`](component/user_net_buffer/)：从 `netio/tcp_p2p`
  的 `peer` 收发路径抽出的字节缓冲区静态库，提供 Original / Ring / Chain 三种
  后端，学习环形缓冲、链式分块、扩缩容、非阻塞 `recv/send` 的半包和短写处理；
  三种后端一次构建选一种，通过 `/status` 观察容量和扩缩容统计。三种后端均已
  在 `tcp_p2p` 中完成构建与基础收发验证。
- [`component/deadlock_detect`](component/deadlock_detect/)：把线程与锁之间的
  “等待 / 持有”关系维护为有向图（`DirectedGraph` 邻接表），由独立检测线程每
  300ms 拷贝快照并用 DFS 三色标记找环；`TrackedMutex` 在加锁/解锁时更新图，
  并支持中止等待；演示复现 `deadlock.c` 的 4 线程 × 4 锁环形等待并在检测后
  优雅退出；Windows/Linux，仅依赖 C++17 标准库线程设施。
- [`component/memleak_detect`](component/memleak_detect/)：学习型 C/C++ 内存泄漏
  检测组件。通过 CMake 选项 `MEMLEAK_DETECT`（默认 OFF）做条件编译开关：关闭时
  组件不参与编译、无开销；开启后 `MemLeakDetect.h` 把 `new` 改写为
  `new(__FILE__, __LINE__)` 并调用重载的 `operator new(size, file, line)`，
  把 C 的 `malloc/calloc/realloc/free` 改写为带位置参数的包装函数，记录到
  4096 桶 × 65536 槽位的固定哈希表（自旋锁保护），程序退出时自动打印未释放内存的
  文件、行号与大小；演示跨 `module_a.cpp` / `module_b.cpp` / `module_c.c` /
  `main.cpp` 定位 4 处泄漏；Windows/Linux，只依赖 C11/C++17 标准库，非生产级。
- [`component/spdlog`](component/spdlog/)：第三方日志库 spdlog v1.17.0 学习分支。
  `spdlog/` 保留上游源码快照，`demo/` 编写 5 个学习样例，分别演示工厂/自定义
  创建 logger、内置 sink 与自定义 `MemorySink`/`SlowSink`、`set_pattern` 与
  自定义格式化标识、异步 logger（`block` 背压、`overrun_oldest`、`discard_new`）、
  以及 `flush_on` / `flush_every` / 文件缓冲 / 异步 flush 等刷新策略；
  重点在理解 spdlog 的优势与原理，非生产级。

详细设计见 [`component/README.md`](component/README.md)；MySQL 连接池的 API、构建和
手工验证见 [`component/mysqlconnection/README.md`](component/mysqlconnection/README.md)；
定时器的设计、事件循环与演示见 [`component/Timer/README.md`](component/Timer/README.md)；
无锁队列的学习路线、内存序推导与验证方法见
[`component/lock_free_queue/README.md`](component/lock_free_queue/README.md)；
用户态缓冲区的 API、三后端对比和 `tcp_p2p` 联调见
[`component/user_net_buffer/README.md`](component/user_net_buffer/README.md)；
死锁检测的有向图设计、检测线程、调试记录与已知限制见
[`component/deadlock_detect/README.md`](component/deadlock_detect/README.md)；
内存泄漏检测的条件编译开关、宏改写原理、调试记录与已知限制见
[`component/memleak_detect/README.md`](component/memleak_detect/README.md)；
spdlog 的优势、核心原理、样例一览与源码阅读路径见
[`component/spdlog/README.md`](component/spdlog/README.md)。

---

## 六条学习主线

按推荐阅读顺序，每一层解决上一层留下的问题：

| # | 项目 | 解决的问题 | 关键技术 |
|---|------|-----------|---------|
| 1 | `multi_io` | **一个线程怎么盯住成千上万条连接？** | 五种 IO 模型、select / poll / epoll、LT 与 ET、Reactor 模式 |
| 2 | `multi_io` 的 HTTP 层 | **TCP 是字节流，没有"消息"这个概念，协议怎么解析？** | 增量解析状态机、粘包/拆包、keep-alive、管线化、请求走私防护、静态文件安全 |
| 3 | `tcp_p2p` | **不用 C++ 的类，纯 C 怎么把 reactor 搭起来？两端对等又如何组织？** | 回调表（`slots[fd]`）、连接状态机、非阻塞 connect、stdin 也注册进事件循环 |
| 4 | `udp_kcp` | **UDP 不可靠，怎么做可靠传输？** | KCP 协议、ARQ 重传、`ikcp_check` 定时驱动、会话管理与心跳超时 |
| 5 | `coroutine` | **同步代码最好写，但一个线程阻塞一次就停住了，怎么兼顾？** | ucontext、协程栈切换、非抢占调度、非阻塞 socket、epoll 挂起/唤醒 |
| 6 | `io_uring` | **epoll 的「就绪通知」仍要应用自己发起 IO，能不能把操作本身交给内核？** | SQ/CQ 环形队列、SQE/CQE、`user_data`、完成通知、one-shot 与 multishot 的区别 |

`Mymulti_io` 不占主线，它是第 1、2 层学完之后的**自测**：

> 合上 `multi_io` 的代码，从零写一遍。写不出来的地方，就是没真懂的地方。

`project/kvstore` 则是在第 3 条主线之上再走一步：同一套 `reactor/peer` 通过
`TCP_P2P_KVSTORE` 条件编译接入行协议与内存存储，把“文本对聊”扩成多客户端
KV 服务器；存储层本身又用 `KVSTORE_TABLE_BACKEND` 在可变长数组、红黑树、
哈希表三种实现之间做编译期选择。它不新增第 7 条主线，而是第 3 条主线的应用层落点。

---

## protobuf 序列化学习（分支）

`protobuf_study/` 不占网络主线，是第三方序列化库 protobuf 的学习分支：用 C++17 +
CMake 练习 proto3 的 `.proto` 编写、`protoc` 编译、序列化 / 反序列化 API、
wire format 编码、`package` 与 C++ 命名空间以及字段编号与兼容性等工程实践。
`proto/` 下有三个协议文件（基础消息、跨文件引用的公共类型、包含嵌套消息 / 枚举 /
oneof / repeated / map / bytes / `Timestamp` 的综合聊天消息），`src/` 下有三个示例
（基础读写、综合消息、逐字节编码对照），`tests/` 下的断言通过 `ctest` 运行。
已在 Linux 虚拟机（protobuf 3.21.12）上构建并通过测试。

```bash
cd protobuf_study
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/ex01_basic && ./build/ex02_full && ./build/ex03_wire_format
```

完整知识整理、协议文件说明、编码规则与排错记录见
[`protobuf_study/README.md`](protobuf_study/README.md)。

---

## 压测验证（`test/`）

`test/` 不占学习主线，用来验证 `netio/io_uring/echo_server` 的回显性能，
也可以压任何“收到多少回显多少”的 TCP 服务：

| 文件 | 说明 |
|------|------|
| `test_qps_tcpclient.c` | v1 简单版：每个线程一条连接，同步 `send` 一包、`recv` 一包，`strcmp` 校验；只能做冒烟测试 |
| `test_qps_tcpclient_v2.c` | v2 完整版：多线程 × 多连接 × pipeline，12 字节帧头（magic/seq/len）+ 逐字节 payload 校验，处理短写、半包、`EAGAIN`、连接失败，统计 QPS / RTT / 吞吐 / 拆包次数 / 粘包批数 |

```bash
# 终端 1：服务端 stdout 必须重定向，否则测到的是终端 I/O 速度
cd netio/io_uring && ./echo_server > /dev/null

# 终端 2：编译并压测
cd test
gcc -O2 -Wall -Wextra -D_GNU_SOURCE -pthread \
    test_qps_tcpclient_v2.c -o test_qps_tcpclient_v2
./test_qps_tcpclient_v2 -s 127.0.0.1 -p 9999 -t 4 -c 64 -n 200000 -b 1920 -P 4
```

细节、参数、指标解释和拆包/粘包复现方法见 [`test/README.md`](test/README.md)。

---

## DPDK 用户态协议栈（分支）

`DPDK/Ustack` 是另一条线：不走内核协议栈，而是用 DPDK 把一块 VMware
`vmxnet3` 虚拟网卡绑定到用户态，轮询收包、解析 Ethernet II / IPv4 / UDP/TCP/ICMP，
把 payload 原样回显给发送端，实现 ARP 应答器（发送端可动态解析 MAC）
和 ICMP Echo Reply（发送端可以直接 ping）。
它和上面的 socket 项目形成对照：

> 上面的项目都在使用内核协议栈；这里把网卡从内核手里拿走，自己处理二层/三层/四层。

> **DPDK 核心概念**：EAL（环境抽象层）、lcore、hugepage（巨页）、mempool/mbuf、
> PMD（轮询驱动）、port/queue/descriptor、burst、IOVA（no-IOMMU 下用 PA）、
> promiscuous。完整说明见 [`DPDK/Ustack/README.md`](DPDK/Ustack/README.md#3-dpdk-基础知识)。

### 快速入口

```bash
# 每次开机：大页 + vfio（完整命令见 DPDK/Ustack/README.md）
echo 1024 | sudo tee /sys/kernel/mm/hugepages/hugepages-2048kB/nr_hugepages
sudo mkdir -p /mnt/huge && sudo mount -t hugetlbfs nodev /mnt/huge
sudo modprobe vfio-pci
echo 1 | sudo tee /sys/module/vfio/parameters/enable_unsafe_noiommu_mode
cd ~/dpdk-stable-24.11.7/usertools
sudo ./dpdk-devbind.py --bind=vfio-pci 0000:0b:00.0

# 编译与运行
cd /mnt/hgfs/daimacheshi/cpp_internet_study/DPDK/Ustack
make
sudo ./build/ustack --iova-mode=pa

# 发送端（另一台与 DPDK 网卡同一 VMnet 的 Linux 虚拟机）
sudo ip addr add 10.10.10.10/24 dev ens37; echo "rc=$?"
ip route get 10.10.10.100
sudo ip neigh flush dev ens37
printf 'hello-dpdk' | nc -u -w 1 10.10.10.100 9999
```

> ARP 由 ustack 应答，发送端不再需要静态邻居；第一次发送会自动解析 MAC。
> 单独验证 ARP 可用 `sudo arping -I ens37 -c 3 10.10.10.100`。
> 回显测试要绑定固定源端口并等待；`nc` 发完就退出，源端口关闭，收不到回显。
> 详见
> [`DPDK/Ustack/README.md` 第 6.6 节](DPDK/Ustack/README.md#66-udp-回显测试)。

TCP 回显测试（客户端先完成三次握手，再发数据）：

```python
import socket

s = socket.create_connection(("10.10.10.100", 9999), timeout=3)
s.sendall(b"hello-tcp")
print("echo:", s.recv(2048))
s.close()
```

详见 [`DPDK/Ustack/README.md` 第 6.7 节](DPDK/Ustack/README.md#67-tcp-回显测试)。

ICMP 测试（ping）：

```bash
sudo ip neigh flush dev ens37   # 可选：强制先走 ARP
ping -c 4 10.10.10.100
```

期望 4 个 reply；详见
[`DPDK/Ustack/README.md` 第 6.8 节](DPDK/Ustack/README.md#68-icmping测试)。

### 环境与路径

| 项 | 值 |
|----|----|
| DPDK 版本 / 源码路径 | 24.11.7 / `~/dpdk-stable-24.11.7` |
| 工具目录 | `~/dpdk-stable-24.11.7/usertools` |
| testpmd | `~/dpdk-stable-24.11.7/build/app/dpdk-testpmd` |
| 源码（VM 共享目录） | `/mnt/hgfs/daimacheshi/cpp_internet_study/DPDK/Ustack` |
| 源码（Windows） | `D:\daimacheshi\cpp_internet_study\DPDK\Ustack` |
| 网卡 PCI | `0000:0b:00.0`（按实际机器修改） |

### 必须记住的几点

1. **VMnet 比 IP 网段更重要**：发送端测试网卡和 DPDK 网卡必须在同一个
   VMware VMnet（同一个虚拟二层交换机）。NAT（VMnet8）和仅主机（VMnet1）
   是两个独立交换机，IP 同网段也收不到。
2. **ARP 已实现**：发送端内核通过 ARP Request/Reply 自动解析 DPDK 网卡 MAC，
   不再需要手工静态邻居；`arping` 只验证 ARP 应答，不写内核邻居表，
   要让内核学习请用 ping/UDP/TCP。
3. **发送端 IP 直接用 `ip addr add` 配**，不需要 nmcli，也不需要修改
   NetworkManager：
   ```bash
   sudo ip addr add 10.10.10.10/24 dev ens37; echo "rc=$?"
   ip -br addr show ens37   # ip -br link 不显示 IP
   ```
4. **必须加 `--iova-mode=pa`**：虚拟机 vfio 以 no-IOMMU 模式运行，网卡 DMA
   只能用物理地址。
5. **大页和 vfio 绑定每次开机都要重新做**。
6. **TCP 是最小实现**：单连接、按序数据、无重传/拥塞控制；客户端必须先完成
   三次握手才能发数据；SYN-ACK 的 IP/端口字节序和 TCP 校验和要正确，
   否则客户端会一直重传 SYN。

完整的 DPDK 基础、UDP/TCP 帧头解析、testpmd/内核 tcpdump 排错、
`ustack.c` 已修复 bug 总结，见 [`DPDK/Ustack/README.md`](DPDK/Ustack/README.md)。

---

## 构建方式

除 `NtyCo-master`、`DPDK/Ustack`、`netio/io_uring` 和 `test/` 外，其余子项目使用
**CMake** 构建（`Mymulti_io` 暂未提供 `CMakeLists.txt`），**在各自的子目录里**执行：

```bash
cd netio/<项目名>
cmake -S . -B build
cmake --build build -j
```

`component/` 下的 `threadpool`、`Timer`、`mempool`、`mysqlconnection`、
`lock_free_queue`、`user_net_buffer`、`deadlock_detect`、`memleak_detect`
也在各自子目录用同样的 CMake 命令构建；其中 `threadpool`、`Timer` 和
`mysqlconnection` 需要 Linux（pthread；`Timer` 还使用 timerfd / epoll / eventfd），
`mysqlconnection` 还需要 libmysqlclient / libmariadb 开发包和可访问的 MySQL 服务端，
`mempool`、`lock_free_queue`、`user_net_buffer`、`deadlock_detect` 与
`memleak_detect` 的核心在 Windows/Linux 均可构建。`component/spdlog` 略有不同：
`spdlog/` 是第三方源码快照，构建入口在 `spdlog/demo/`，需要虚拟机中已预先编译
安装 spdlog 1.17.0（`find_package(spdlog CONFIG REQUIRED)`，自定义前缀加
`-DCMAKE_PREFIX_PATH=...`），会生成 5 个示例可执行文件：

```bash
cd component/spdlog/demo
cmake -S . -B build
cmake --build build -j
./build/ex01_logger   # 其余：ex02_sink、ex03_formatter、ex04_async、ex05_flush
```

`protobuf_study` 在仓库根目录下，需要虚拟机中已安装 protobuf（Ubuntu：
`sudo apt install protobuf-compiler libprotobuf-dev`），用同样的 CMake 命令构建；
`CMakeLists.txt` 先用 `find_package(protobuf CONFIG QUIET)`，找不到再回退
`find_package(Protobuf REQUIRED)`（当前虚拟机的 3.21.12 走的是后者）：

```bash
cd protobuf_study
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/ex01_basic
./build/ex02_full
./build/ex03_wire_format
```

`.proto` 由 `protoc --cpp_out` 生成到 `build/generated/`，再与生成代码一起编进静态库
`pb_protos`；三个示例与一个测试均链接该库。详见
[`protobuf_study/README.md`](protobuf_study/README.md)。

`mysqlconnection` 当前构建产物是静态库 `libmysqlpool.a`，没有独立的
demo 可执行文件；`lock_free_queue` 是纯头文件库，测试用 `ctest` 运行：

```bash
cd component/lock_free_queue
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

`user_net_buffer` 是静态库，一次配置只能选择一种缓冲区后端；三种后端分别构建：

```bash
cd component/user_net_buffer
cmake -S . -B build-orig  -DUNB_BUFFER_BACKEND=original
cmake --build build-orig  -j
cmake -S . -B build-ring  -DUNB_BUFFER_BACKEND=ring
cmake --build build-ring  -j
cmake -S . -B build-chain -DUNB_BUFFER_BACKEND=chain
cmake --build build-chain -j
```

它由 `tcp_p2p` 通过 `add_subdirectory` 引入；实际联调在
`netio/tcp_p2p` 中完成，构建时同样传 `UNB_BUFFER_BACKEND`：

```bash
cd netio/tcp_p2p
cmake -S . -B build-ring -DUNB_BUFFER_BACKEND=ring
cmake --build build-ring -j
./build-ring/tcp_p2p -l 9001
```

`deadlock_detect` 是独立可执行 demo，复现 4 线程 × 4 锁的环形等待死锁，
约 1.2s 由独立检测线程发现并中止等待后退出：

```bash
cd component/deadlock_detect
cmake -S . -B build
cmake --build build -j
./build/deadlock_detect_demo
```

`memleak_detect` 是 C11 + C++17 的跨文件内存泄漏检测 demo，检测开关由 CMake 选项
`MEMLEAK_DETECT` 控制（默认 `OFF`）；切换开关后需要重新执行一次 CMake 配置：

```bash
cd component/memleak_detect

# 正常模式：检测关闭，MemLeakDetect.cpp 不参与编译
cmake -S . -B build -DMEMLEAK_DETECT=OFF
cmake --build build -j
./build/memleak_detect_demo

# 怀疑有泄漏时开启检测
cmake -S . -B build -DMEMLEAK_DETECT=ON
cmake --build build -j
./build/memleak_detect_demo
```

开启检测后程序退出时自动输出 4 处泄漏：`module_a.cpp:14`（64 字节）、
`module_b.cpp:12`（4 字节）、`module_c.c:13`（32 字节）、`main.cpp:27`（64 字节），
合计 164 字节，条目顺序由哈希桶决定；`calloc` / `realloc` 与正常 `delete` 的对象
不会出现在报告中。

`project/kvstore` 的核心不依赖网络，但存储层含 C++17 编译单元，不单独建顶层
CMake 项目，而是作为 `netio/tcp_p2p` 的可选目标构建。存储后端由
`KVSTORE_TABLE_BACKEND` 选择：`array`（默认）/ `rbtree` / `hash`：

```bash
cd netio/tcp_p2p

# 默认 array 后端：生成 tcp_p2p_kv 与 kvstore_demo
cmake -S . -B build-kv -DTCP_P2P_KVSTORE=ON
cmake --build build-kv -j
./build-kv/tcp_p2p_kv -l 9001
./build-kv/kvstore/kvstore_demo

# 切换到红黑树 / 哈希表后端
cmake -S . -B build-kv-rbtree -DTCP_P2P_KVSTORE=ON -DKVSTORE_TABLE_BACKEND=rbtree
cmake --build build-kv-rbtree -j

cmake -S . -B build-kv-hash -DTCP_P2P_KVSTORE=ON -DKVSTORE_TABLE_BACKEND=hash
cmake --build build-kv-hash -j
```

基础版 `tcp_p2p` 仍然用原来的 `cmake -S . -B build` 构建；不传
`UNB_BUFFER_BACKEND` 时使用 `original` 后端，行为与抽离缓冲区之前一致。
`tcp_p2p` 已通过 `add_subdirectory` 链接 `component/user_net_buffer`，因此
CMake 最低版本按组件要求提升到 3.16。

`coroutine` 在仓库根目录下，构建方式相同：

```bash
cd coroutine
cmake -S . -B build
cmake --build build -j
./build/test_coroutine
```

第三方快照 `coroutine/NtyCo-master` 使用 Makefile，不参与上面的 CMake 构建：

```bash
cd coroutine/NtyCo-master
make           # 生成 objs/*.o 与静态库 libntyco.a
make bin       # 生成 bin/ 下的全部示例
```

`make bin` 中的 MySQL / Redis / WebSocket 示例分别需要 `libmysqlclient-dev`、`hiredis`、
`libssl-dev`；只想跑基础示例时可以用 `make nty_server nty_client` 单独链接。
详见 [`coroutine/NtyCo-master/README.md`](coroutine/NtyCo-master/README.md)。

`DPDK/Ustack` 在 **虚拟机中的共享目录**里用 Makefile 构建（依赖 `pkg-config libdpdk`）：

```bash
cd /mnt/hgfs/daimacheshi/cpp_internet_study/DPDK/Ustack
make
sudo ./build/ustack --iova-mode=pa
```

> `Mymulti_io`、`netio/io_uring` 和 `test/` 没有 `CMakeLists.txt`：`Mymulti_io` 是手写练习，
> `netio/io_uring` 使用 gcc + liburing 直接构建，`test/` 使用 gcc + pthread 直接构建。

`netio/io_uring` 使用 gcc，并先把仓库内的 liburing 源码构建成静态库：

```bash
cd netio/io_uring
(cd liburing-master && ./configure && make -C src -j"$(nproc)")
gcc -O2 -Wall -Wextra -D_GNU_SOURCE \
    -I liburing-master/src/include \
    echo_server.c liburing-master/src/liburing.a \
    -o echo_server
./echo_server        # 另一个终端：nc 127.0.0.1 9999
```

需要 Linux 内核 ≥ 5.6；Windows / MSVC 无法编译。

`test/` 的两个压测客户端是单文件程序，用 gcc + pthread 编译：

```bash
cd test

# v2：多线程 / 多连接 / pipeline 压测（推荐）
gcc -O2 -Wall -Wextra -D_GNU_SOURCE -pthread \
    test_qps_tcpclient_v2.c -o test_qps_tcpclient_v2

# v1：简单同步版
gcc -O2 -Wall -Wextra -pthread \
    test_qps_tcpclient.c -o test_qps_tcpclient

# 运行（服务端需要先启动且 stdout 重定向）
./test_qps_tcpclient_v2 -s 127.0.0.1 -p 9999 -t 4 -c 64 -n 200000 -b 1920 -P 4
```

参数、指标含义与拆包/粘包复现方法见 [`test/README.md`](test/README.md)。

### 跨平台说明

| 项目 | Linux | Windows |
|------|:-----:|:-------:|
| `multi_io` | ✅ | ✅（MSVC，`select` 后端 + HTTP 层全部可用） |
| `Mymulti_io` | ✅ | ❌ |
| `tcp_p2p` | ✅ | ❌（直接依赖 `<sys/epoll.h>`） |
| `project/kvstore` | ✅（核心 demo + KV 服务器，需 C11 + C++17 编译器） | ✅（核心 demo；网络版依赖 epoll，仅 Linux） |
| `udp_kcp` | ✅ | ❌（POSIX socket；CMake 里有 `if(NOT UNIX)` 硬拦截） |
| `netio/io_uring` | ✅ | ❌（io_uring 是 Linux 内核接口） |
| `test` | ✅ | ❌（POSIX socket + pthread + poll） |
| `coroutine` | ✅ | ❌（`ucontext` + `epoll`，需走 WSL / Linux 机器） |
| `coroutine/NtyCo-master` | ✅ | ❌（`ucontext` + `epoll` + `dlsym`，仅 Linux） |
| `component/threadpool` | ✅ | ❌（POSIX pthread） |
| `component/Timer` | ✅（Linux 虚拟机已验证） | ❌（timerfd / epoll / eventfd / pthread） |
| `component/mempool` | ✅ | ✅（C11，无 pthread） |
| `component/mysqlconnection` | ✅（需 libmysqlclient / libmariadb + MySQL 服务端） | ❌（未验证） |
| `component/lock_free_queue` | ✅（GCC/Clang，可开 TSan） | ✅（标准库实现；MSVC 未实测，TSan 不可用） |
| `component/user_net_buffer` | ✅（三种后端 × 基础/KV 构建已验证） | ✅（C11 核心库；`tcp_p2p` 联调仅 Linux） |
| `component/deadlock_detect` | ✅（演示已通过） | ✅（C++17 标准库线程；MSVC 未实测） |
| `component/memleak_detect` | ✅（OFF / ON 均已验证） | ✅（C11/C++17 标准库；MSVC 未实测） |
| `component/spdlog` | ✅（Linux 虚拟机已验证，需已安装 spdlog 1.17.0） | ✅（spdlog 与样例代码跨平台；样例未实测） |
| `protobuf_study` | ✅（Linux 虚拟机已验证，需已安装 protobuf 3.21.12） | ✅（protobuf 与样例代码跨平台；样例未实测） |
| `DPDK/Ustack` | ✅（仅 VMware Ubuntu 虚拟机） | ❌（需要 vfio、大页和 Linux DPDK 环境） |

### 常见命令

```bash
# 带调试符号（配 gdb）
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug

# 查内存错误（udp_kcp 已内置该开关）
cmake -S . -B build-asan -DENABLE_ASAN=ON

# 换了 CMakeLists.txt 之后：重跑一次配置即可，不必删 build
cmake -S . -B build && cmake --build build -j

# 彻底重来
rm -rf build
```

### DPDK 相关常用命令

```bash
# 大页
grep Huge /proc/meminfo

# 网卡绑定状态
cd ~/dpdk-stable-24.11.7/usertools
sudo ./dpdk-devbind.py --status

# testpmd 收包验证
sudo ~/dpdk-stable-24.11.7/build/app/dpdk-testpmd \
  -l 0-1 -a 0000:0b:00.0 --iova-mode=pa -- -i --rxq=1 --txq=1 --disable-rss

# 发送端路由/邻居检查
ip -br addr show ens37
ip route get 10.10.10.100
ip neigh show 10.10.10.100
```

---

## 环境要求

| 项 | 版本 |
|----|------|
| 系统 | Linux（`multi_io` 额外支持 Windows + MSVC；`coroutine` 依赖 glibc 的 `ucontext` 与 `epoll`；`netio/io_uring` 需要内核 ≥ 5.6） |
| 编译器 | GCC / Clang，C++17 与 C11 |
| 构建 | CMake ≥ 3.13（`tcp_p2p`、`component/mysqlconnection`、`component/lock_free_queue`、`component/user_net_buffer`、`component/memleak_detect`、`component/spdlog/demo` 与 `protobuf_study` 要求 ≥ 3.16；`component/Timer` 与 `component/deadlock_detect` 要求 ≥ 3.10）；`NtyCo-master` 与 `DPDK/Ustack` 使用 Make；`netio/io_uring` 使用 gcc + 仓库内 liburing；`test/` 使用 gcc + pthread |
| 依赖 | 主线项目无第三方库。`udp_kcp` 自带的 `ikcp.c/h` 是 vendored 源码，不通过包管理器获取；`netio/io_uring` 的 `liburing-master`（v2.15）是随仓库提供的源码；`NtyCo-master` 的 WebSocket / MySQL / Redis 示例额外依赖 OpenSSL、libmysqlclient、hiredis；`test/` 只依赖 glibc 的 pthread/poll；`component/mysqlconnection` 额外依赖 libmysqlclient 或 libmariadb 开发包，以及可访问的 MySQL/MariaDB 服务端；`component/lock_free_queue` 只依赖标准库 `<atomic>` / `<thread>`；`component/user_net_buffer` 只依赖 C 标准库，无第三方库；`component/deadlock_detect` 只依赖 C++17 标准库线程设施（`<thread>` / `<mutex>` / `<condition_variable>` / `<atomic>`），无第三方库；`component/memleak_detect` 只依赖 C/C++ 标准库（C11 + C++17），无第三方库；`component/spdlog` 是第三方库学习分支，依赖 spdlog 1.17.0（需预先编译安装，内部使用打包的 fmt 源码，也支持外部 fmt / `std::format`）；`protobuf_study` 是第三方序列化库学习分支，依赖 protobuf（`protoc` + `libprotobuf`，虚拟机已验证 3.21.12；CMake 通过 `find_package(protobuf CONFIG)` / `find_package(Protobuf)` 查找） |
| io_uring | Linux 内核 ≥ 5.6；构建前在 `netio/io_uring/liburing-master` 执行 `./configure && make -C src` |
| DPDK | DPDK 24.11.7（`pkg-config libdpdk`），VMware 虚拟机，`vmxnet3` 网卡，vfio-pci + no-IOMMU + 大页 |

> **测试环境说明**：当前开发机是 **Windows**，没有安装 WSL，也没有本地 Linux 工具链。
> 源码在本机编写；`coroutine`、`tcp_p2p`、`udp_kcp`、`netio/io_uring`、`test` 等依赖
> Linux 系统调用的项目，以及 `component/threadpool`、`component/Timer`、
> `component/mysqlconnection`、`component/lock_free_queue`、
> `component/user_net_buffer` 的 tcp_p2p 联调、`component/deadlock_detect`、
> `component/memleak_detect`、`component/spdlog/demo` 与 `protobuf_study`，统一在
> **虚拟机中的 Linux** 上编译、运行和测试；`spdlog/demo` 还需要虚拟机中已编译安装
> spdlog 1.17.0，`protobuf_study` 需要虚拟机中已安装 protobuf（`protobuf-compiler` +
> `libprotobuf-dev`，已验证 3.21.12）；
> `mysqlconnection` 还需要在虚拟机中启动 MySQL/MariaDB 并准备测试库。
> `netio/io_uring` 还要求虚拟机内核 ≥ 5.6 且未通过 seccomp 禁用 io_uring。
> `test/` 的压测客户端同样在虚拟机中运行，并建议把服务端 stdout 重定向到
> `/dev/null` 后再测 QPS。
> `DPDK/Ustack` 还需要在虚拟机中完成大页分配、vfio 绑定和 VMnet 配置。

---

## 仓库约定

- **注释语言**：中文。解释「为什么这么做」而不只是「做了什么」。
- **构建产物**：CMake 项目一律生成在各自的 `build/` 子目录；`NtyCo-master` 保留原 Makefile 的
  `objs/`、`bin/` 布局（已在其 `.gitignore` 中忽略）；`DPDK/Ustack` 使用 `build/`；
  `netio/io_uring` 直接在目录下生成 `echo_server`，liburing 产物在 `liburing-master/src/`；
  `test/` 的可执行文件直接生成在 `test/` 目录下。
- **平台相关代码**：用 `if(UNIX)` / `if(WIN32)` 在 CMake 里隔离，或在源码里用 `#ifdef` 包住。
- **不引入外部依赖**：学习项目优先自己实现，能用标准库就不用第三方库。
  例外是 `netio/io_uring/liburing-master`（随仓库提供的 liburing 源码）、
  `udp_kcp` 自带的 `ikcp.c/h`、`component/mysqlconnection` 使用的
  libmysqlclient / libmariadb（连接池本身就是要学习客户端库的使用），
  以及 `component/spdlog`（以第三方日志库为学习对象，样例链接已安装的 spdlog）
  和 `protobuf_study`（以 protobuf 序列化库为学习对象，链接已安装的 libprotobuf 并用
  `protoc` 生成代码）。
- **protobuf 生成代码**：`protobuf_study` 的 `.pb.h` / `.pb.cc` 由 `protoc` 在构建时生成到
  `build/generated/`，不手工修改、不提交；`.proto` 源文件放在 `proto/` 下，目录结构与
  `package` 对齐（如 `proto/study/chat/v1/chat.proto` ↔ `package study.chat.v1`）。
- **第三方源码**：`coroutine/NtyCo-master/` 与 `component/spdlog/spdlog/` 是原样保留的
  第三方源码 / 参考实现，保留原有构建文件与外部依赖，不纳入主线的 CMake 构建，
  也不按本仓库的代码风格改写；spdlog 的学习样例单独放在 `component/spdlog/demo/`。
- **DPDK 实验**：`DPDK/Ustack/Makefile` 复制自 DPDK 官方示例
  `examples/helloworld/Makefile`，仅修改 `APP`（helloworld → ustack）和
  `SRCS-y`（main.c → ustack.c），并把 `ln -sf` 改为 `cp`——VMware 共享目录
  hgfs 不支持软链接（`ln: Operation not supported`）；编译/链接参数通过
  `pkg-config libdpdk` 获取。
