# component —— 池化结构、缓冲区与并发组件学习

记录用 C/C++ 实现和学习各种“池”的结构与并发模式、用户态字节缓冲区，
以及与之对照的并发原语。大多数组件与 `netio/` 的网络 IO 主线相对独立；
`user_net_buffer` 则是从 `tcp_p2p` 抽出、又被 `tcp_p2p` 复用的共享缓冲区。
这里关注的是**资源复用、缓冲区管理与并发调度**：线程池、内存池、连接池、
对象池、用户态网络字节缓冲区、基于时间轮 + timerfd 的多线程定时器、
用 CAS / 原子 / 内存序手写的无锁队列，基于有向图等待关系与独立检测
线程的死锁检测，以及基于条件编译宏改写与哈希记录表的内存泄漏检测。
此外还有一处第三方库学习：`spdlog/` 保留 spdlog v1.17.0 上游源码，并由 `demo/`
提供 logger 创建、sink、格式化、异步日志与刷新策略五个学习样例（非手写组件，
重点在阅读成熟日志库的优势与原理）。

池化的核心问题可以概括为：

- 资源创建/销毁的代价高，如何复用？
- 多个线程如何安全地共享同一个资源池？
- 池满、池空、关闭时，生产者和消费者如何等待与唤醒？
- 如何在不无限堆积的前提下做背压？
- 关闭时，排队中的资源和正在使用的资源分别怎么处理？

---

## 目录结构

```text
component/
├── threadpool/       [C11] 有界阻塞队列 + 固定工作线程池（Linux/pthread）
├── Timer/            [C++17+C11] 时间轮 + timerfd/epoll 多线程定时器（复用 threadpool，Linux）
├── mempool/          [C11] 固定大小块内存池 + 侵入式空闲链表（Windows/Linux）
├── mysqlconnection/  [C++17] 同步 / 异步 MySQL 连接池（Linux/libmysqlclient）
├── lock_free_queue/  [C++17] 自旋锁 + SPSC / MPMC 无锁队列（CAS / 内存序，跨平台）
├── user_net_buffer/  [C11] 用户态字节缓冲区：Original / Ring / Chain 三后端（CMake）
├── deadlock_detect/  [C++17] 有向图等待关系 + 独立线程定时死锁检测（跨平台）
├── memleak_detect/   [C11/C++17] 条件编译 + 宏改写的 C/C++ 内存泄漏检测（跨平台）
└── spdlog/           [C++17] spdlog v1.17.0 源码快照 + 五个学习样例（Linux，依赖已安装 spdlog）
```

---

## 当前子项目

| 目录 | 语言 | 平台 | 构建 | 说明 |
|------|------|------|------|------|
| [`threadpool/`](threadpool/) | C11 | Linux | CMake | 队列与线程池分离的有界阻塞线程池：mutex + 条件变量、背压、优雅/立即关闭、pending 统计 |
| [`Timer/`](Timer/) | C++17 + C11 | Linux | CMake | 单层时间轮（`rounds` 跨圈）+ timerfd/epoll/eventfd 驱动，1 个事件线程 + 复用 C 线程池工作线程执行回调；学习用途，非生产级 |
| [`mempool/`](mempool/) | C11 | Windows / Linux | CMake | 固定大小块内存池：侵入式空闲链表、chunk 批量申请、对齐、扩容上限、统计；基础版单线程 |
| [`mysqlconnection/`](mysqlconnection/) | C++17 | Linux | CMake | 同步 + 异步 MySQL 连接池：RAII 借还、健康检查、空闲回收、有界任务队列、future/回调、统计；当前提供静态库 |
| [`lock_free_queue/`](lock_free_queue/) | C++17 | Windows / Linux | CMake | 自旋锁 + SPSC 环形队列 + Vyukov 有界 MPMC + Michael–Scott 无界 MPMC：CAS、原子性、内存序学习；header-only，非生产级 |
| [`user_net_buffer/`](user_net_buffer/) | C11 | Windows / Linux（核心）；tcp_p2p 集成仅 Linux | CMake | 从 `netio/tcp_p2p` 抽离的字节缓冲区静态库：Original / Ring / Chain 三后端、扩缩容、非阻塞 recv/send 的半包与短写支持；已在 tcp_p2p 中联调通过，非生产级 |
| [`deadlock_detect/`](deadlock_detect/) | C++17 | Linux / Windows（MSVC 分支未实测） | CMake | 基于有向图等待关系的死锁检测：`DirectedGraph` 邻接表 + DFS 三色找环、`DeadlockDetector` 独立线程定时扫描、`TrackedMutex` 事件追踪与可中止等待；复现 4 线程 × 4 锁环形等待并优雅退出，非生产级 |
| [`memleak_detect/`](memleak_detect/) | C11 / C++17 | Linux（已验证）/ Windows（MSVC 未实测） | CMake | 条件编译开关控制的学习型内存泄漏检测：宏改写 `new` / `malloc` 等记录 `__FILE__` / `__LINE__`，固定哈希记录表 + 自旋锁，退出自动输出泄漏报告；跨 C / C++ 多文件定位到具体文件与行号，非生产级 |
| [`spdlog/`](spdlog/) | C++17 | Linux（样例已验证；spdlog 本身跨平台） | CMake（`find_package(spdlog CONFIG REQUIRED)`） | 第三方日志库学习：`spdlog/` 为 v1.17.0 上游源码快照，`demo/` 含 logger 创建、内置/自定义 sink、pattern/自定义标识、异步日志与溢出策略、刷新策略 5 个样例；非生产级 |

详细设计、API、并发分析和测试方法见各自的 README：

- [`threadpool/README.md`](threadpool/README.md)
- [`Timer/README.md`](Timer/README.md)
- [`mempool/README.md`](mempool/README.md)
- [`mysqlconnection/README.md`](mysqlconnection/README.md)
- [`lock_free_queue/README.md`](lock_free_queue/README.md)
- [`user_net_buffer/README.md`](user_net_buffer/README.md)
- [`deadlock_detect/README.md`](deadlock_detect/README.md)
- [`memleak_detect/README.md`](memleak_detect/README.md)
- [`spdlog/README.md`](spdlog/README.md)

---

## 快速开始

### threadpool

```bash
cd threadpool
cmake -S . -B build
cmake --build build -j
./build/threadpool_demo
```

预期：4 个工作线程并发处理 12 个任务，队列容量为 4，最终累计完成 12 个任务并优雅关闭。

### Timer

```bash
cd Timer
cmake -S . -B build
cmake --build build -j
./build/timer_demo
```

预期：60 槽 × 100ms 时间轮，4 个工作线程；A 约 0.5s，D 约 1/2/3s（3.2s 取消），
B 与取消操作约 3.2s，E 约 2/4/6/8s，F 慢任务约 4.5s 开始约 6s 结束（期间 E 不被阻塞），
C 约 7s 跨圈触发，约 8.5s 调用 `stop()` 停止事件循环；各时间点误差不超过一个 tick（100ms）。
`Timer/` 复用同级的 `threadpool/` 源码，需保持两者的相对位置。

### mempool

```bash
cd mempool
cmake -S . -B build
cmake --build build -j
./build/mempool_demo
```

预期：请求块大小 32、每 chunk 8 块、最多 2 个 chunk；演示容量从 8 扩容到 16，
释放后按 LIFO 复用，达到上限后 `alloc` 返回 `NULL`，全部释放后统计归零。

### mysqlconnection

```bash
cd mysqlconnection
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
```

构建产物是静态库 `build/libmysqlpool.a`，需要本机可访问的 MySQL/MariaDB 服务端
以及 `libmysqlclient` / `libmariadb` 开发包。当前子项目只提供核心库，最小同步/
异步使用示例、数据库准备和手工验证步骤见
[`mysqlconnection/README.md`](mysqlconnection/README.md)。

### lock_free_queue

```bash
cd lock_free_queue
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

预期：4 个测试全部通过——SpinLock 计数、SPSC 严格 FIFO、Vyukov 有界 MPMC
20 万个 id 恰好消费一次、Michael–Scott 队列 10 万个 id 恰好消费一次。
Windows 下用 MSVC / Visual Studio 生成器构建时，构建和测试命令要加
`--config Release` / `-C Release`。

### user_net_buffer

```bash
cd user_net_buffer

# 三种缓冲区后端分别构建；静态库一次只能选一种
cmake -S . -B build-orig  -DUNB_BUFFER_BACKEND=original
cmake --build build-orig  -j

cmake -S . -B build-ring  -DUNB_BUFFER_BACKEND=ring
cmake --build build-ring  -j

cmake -S . -B build-chain -DUNB_BUFFER_BACKEND=chain
cmake --build build-chain -j
```

产物是静态库，本身没有 demo；实际联调在
[`../netio/tcp_p2p/`](../netio/tcp_p2p/) 中进行：

```bash
cd ../../netio/tcp_p2p
cmake -S . -B build-ring -DUNB_BUFFER_BACKEND=ring
cmake --build build-ring -j
./build-ring/tcp_p2p -l 9001
```

三种后端均已完成构建与基础收发验证；`peer.c` 通过
`peer_buffer_t recv_buf/send_buf` 使用该库，`/status` 会显示当前后端与扩缩容统计。
后续修改缓冲区或 `peer.c` 时，仍应分别构建、运行三种后端做回归。

### deadlock_detect

```bash
cd deadlock_detect
cmake -S . -B build
cmake --build build -j
./build/deadlock_detect_demo
```

预期：4 个线程 × 4 把锁（`t1: mtx1→mtx2`、`t2: mtx2→mtx3`、`t3: mtx3→mtx4`、
`t4: mtx4→mtx1`），检测线程每 300ms 扫描一次有向图；约 1.2s 时检测线程用
DFS 发现包含 8 个顶点的死锁环路并打印，主线程收到通知后调用
`abortAllWaiters()`，四个阻塞线程释放第一把锁并正常退出。`deadlock.c` 是原始
POSIX 参考代码，不参与 CMake 构建。

### memleak_detect

```bash
cd memleak_detect

# 正常模式：检测关闭，MemLeakDetect.cpp 不参与编译
cmake -S . -B build -DMEMLEAK_DETECT=OFF
cmake --build build -j
./build/memleak_detect_demo

# 怀疑有泄漏时开启检测（切换开关后必须重新执行 cmake 配置）
cmake -S . -B build -DMEMLEAK_DETECT=ON
cmake --build build -j
./build/memleak_detect_demo
```

预期：OFF 时输出两行普通日志并正常退出，没有任何检测代码参与编译；ON 时程序退出后
自动打印 4 处泄漏——`module_a.cpp:14`（64 字节）、`module_b.cpp:12`（4 字节）、
`module_c.c:13`（32 字节）、`main.cpp:27`（64 字节），合计 164 字节，条目顺序由哈希桶
决定。`module_c.c` 中 `calloc` / `realloc` 的块已正常释放，不会出现在报告中。
`module_c.c` 必须自行包含 `<stdlib.h>`，且 `MemLeakDetect.h` 要放在所有标准库头文件之后。

### spdlog

`spdlog/` 是 v1.17.0 上游源码快照，学习样例在 `spdlog/demo/`。前置条件：虚拟机中
已编译安装 spdlog（默认前缀 `/usr/local`；自定义前缀配置时加
`-DCMAKE_PREFIX_PATH=/your/prefix`），样例用 `find_package(spdlog CONFIG REQUIRED)`
链接 `spdlog::spdlog`：

```bash
cd spdlog/demo
cmake -S . -B build
cmake --build build -j

cd build
./ex01_logger      # 工厂创建 / registry / 自定义创建 logger
./ex02_sink        # 内置 sink 组合 + 自定义 MemorySink
./ex03_formatter   # set_pattern、对齐截断、源码位置、自定义标识 %* / %?
./ex04_async       # 异步 logger、block 背压、overrun_oldest / discard_new
./ex05_flush       # 手动 flush、flush_on、文件缓冲、flush_every、异步 flush
```

预期：5 个可执行文件均正常退出，日志文件生成在 `build/logs/`；`ex01` 演示重复
同名抛 `spdlog_ex`、`drop` 后可重建；`ex02` 的 `MemorySink` 只保留最近 3 行并按
级别计数；`ex04` 中 100 条消息在队列 8 + 每条 2ms 的限制下呈现背压，`SlowSink`
在后台线程执行，`shutdown()` 后队列内剩余消息全部处理完；`ex05` 中缓冲文件
flush 前为 0 字节、flush 后大于 0，`flush_every(200ms)` 约触发 3 次，异步 flush
在 `shutdown()` 后计数为 2。各样例详细输出与原理见
[`spdlog/README.md`](spdlog/README.md)。

> `mempool`、`lock_free_queue`、`user_net_buffer`、`deadlock_detect` 与
> `memleak_detect` 的核心不依赖 POSIX 专用接口，Windows 下也可以用
> CMake/Visual Studio 构建；`lock_free_queue` 的 TSan 选项仅在 GCC/Clang 下可用；
> `deadlock_detect` 只使用 C++17 标准库线程设施，`memleak_detect` 使用 C11/C++17
> 标准库原子操作与 C 标准库；两者当前在 Linux 虚拟机中验证，MSVC 分支已配置
> `/utf-8` 但未实测。`threadpool`、`Timer` 与 `mysqlconnection` 依赖 Linux/POSIX 接口
> （`Timer` 还使用 Linux 专有的 timerfd / epoll / eventfd），建议在 Linux 虚拟机
> 或 WSL 中运行；`user_net_buffer` 与 `tcp_p2p` 的联调也在 Linux 虚拟机中进行。
> `spdlog/demo` 只依赖已安装的 spdlog 与标准库，本身没有 POSIX 专有调用，当前在
> Linux 虚拟机中构建验证。

---

## 设计关注点

### threadpool

- **模块边界**：任务队列（`task_queue`）与线程池（`threadpool`）分离，
  队列只认识 `void *`，可独立复用。
- **生产者-消费者**：`mutex` + `not_empty` / `not_full` 两个条件变量。
- **背压**：有界队列满时阻塞提交者，而不是无限堆积任务。
- **完成等待**：`pending` 统计“已提交但未完成”，`all_idle` 条件变量唤醒 `wait`。
- **关闭语义**：优雅关闭排空队列；立即关闭丢弃排队任务，但不取消正在执行的任务。
- **锁顺序**：队列锁与线程池锁不嵌套，避免死锁。
- **同步原语选择**：阻塞队列使用 `mutex + 条件变量`；自旋锁只适合极短、
  不可睡眠的临界区，不适合等待任务/等待空位的场景。

### Timer

- **定位**：用时间轮负责“什么时候触发”，timerfd + epoll 负责“驱动时间前进”，
  复用的 C 线程池负责“在哪里执行回调”；学习用途，非生产级。
- **单层时间轮**：`slotIndex = (cur + ticks) % N`，`rounds = (ticks - 1) / N`；
  `tick()` 中 `rounds > 0` 先减 1 保留，否则触发；延迟毫秒到 tick 用
  `(delay + tickMs - 1) / tickMs` 向上取整。
- **timerfd 事件线程**：`CLOCK_MONOTONIC` 周期 timerfd 注册到 epoll；`read` 出累计
  到期次数后逐 tick 推进时间轮；只遍历 `epoll_wait` 返回的 `ready` 个有效事件。
- **锁外执行回调**：`TimeWheel::tick()` 只返回 `std::function` 副本，事件线程在释放
  时间轮锁之后再投递任务，回调里可安全调用 `addTimer` / `cancelTimer` / `stop`。
- **C 线程池适配**：`PoolTask` 包装 `std::function`，工作线程执行 `runPollTask`
  并 `delete`；`threadpool_add` 失败时投递方自行释放；异常在适配函数内捕获，
  不让异常穿过 C 栈帧。
- **停止与析构**：`eventfd` 唤醒 `epoll_wait`；`lifecycleMutex_` 串行化 `start/stop`；
  析构先停事件循环，再 `threadpool_destroy(pool_, 1)` 排空已入队回调。
- **易错点**：tick 换算误用 `%` 会让所有定时器挤到同一 tick 集中触发；`epoll_wait`
  后必须按返回值遍历事件数组；`eventfd` 的读写必须使用对应的 fd；C 线程池队列有界，
  队列满时 `threadpool_add` 会阻塞投递方。

### mempool

- **模块边界**：`free_list` 只负责空闲块的 LIFO 链表，`mempool` 负责 chunk 扩容、
  对齐、生命周期和统计；`mempool.h` 不暴露 `free_list`。
- **批量申请**：一个 chunk 只调用一次 `malloc`，内部切成固定大小块；
  空闲链表非空时，分配路径不再调用 `malloc`。
- **侵入式空闲链表**：空闲块的前几个字节存放 `next`，没有每块头部；
  块分配出去后整块都是负载。
- **对齐**：块大小和块区偏移按 `_Alignof(max_align_t)` 向上取整。
- **统计不变式**：`used + available == capacity`，容量与 chunk 数同步增长。
- **基础版单线程**：线程安全版本作为后续扩展，不把锁和空闲链表耦合在一起。

### mysqlconnection

- **模块边界**：`MysqlConn` 只负责一条物理连接的建立、查询和重连；
  `SyncConnectionPool` 只负责借还、等待、超时和空闲回收；
  `AsyncConnectionPool` 只在同步池之上增加任务队列和工作线程，不重复实现
  连接管理。
- **同步池**：`mutex` + 条件变量 + 空闲 FIFO。池满时阻塞等待；需要扩容时先在
  锁内预留名额，再在锁外执行 `mysql_real_connect()`，避免并发扩容超过
  `max_size`。
- **RAII 借还**：`ConnGuard` 析构自动归还，异常展开也不会漏还；借出前可选
  `mysql_ping` 健康检查，失败时先关闭并按保存的配置重连，重连仍失败才销毁槽位。
- **维护与关闭**：后台线程按 `idle_timeout` / `max_lifetime` 回收空闲连接并
  补足 `min_size`；关闭时先停止借出，再等待在途连接归还，最后统一关闭物理连接。
- **异步池**：libmysqlclient 的普通 C API 是阻塞的，异步池用固定 worker +
  有界任务队列 + `std::future` 把阻塞 I/O 移出调用线程；队列满时快速失败，
  形成背压。
- **关闭语义**：异步池先拒绝新任务，再排空队列、join worker，最后关闭同步池。
- **易错点**：重连会丢会话状态；`ConnGuard` 不能比池活得久；异步回调运行在
  worker 上，不能长阻塞，也不能在回调里调用 `shutdown()`。

### lock_free_queue

- **定位**：不做生产级无锁队列，而是用四个由浅入深的结构训练 **CAS、原子性、
  内存序**：SpinLock（CAS 入门）→ SPSC 环形队列（单写者，无 CAS）→ Vyukov
  有界 MPMC（每槽 `seq` 状态机）→ Michael–Scott 无界 MPMC（双 CAS + 内存回收）。
- **SPSC**：`head_` 只有生产者写、`tail_` 只有消费者写，用 release/acquire
  发布槽数据，不需要 CAS；`head_` / `tail_` 用 `alignas(64)` 分开避免 false sharing。
- **Vyukov 有界 MPMC**：每个槽的 `seq` 同时表示“空 / 已写 / 可复用”三种状态；
  生产者/消费者只用 CAS 抢 `enqueue_` / `dequeue_` 位置，位置 CAS 用 `relaxed`，
  数据交接全部由每槽 `seq` 的 release/acquire 完成；`seq` 单调增长，天然免疫 ABA。
- **Michael–Scott 无界 MPMC**：dummy 哨兵、双 CAS 与 helping；旧 head 不能立即
  delete，教学版延迟到 `retired_`、析构时统一释放，从物理上避免 ABA，代价是
  内存不回收；退休链表用自旋锁，严格说整个结构不是完全 lock-free。
- **非阻塞接口**：只提供 `try_push` / `try_pop`，满/空时立即返回，由调用方自旋或
  退让；这与 `threadpool` 的阻塞队列形成对照。
- **验证**：自写 CHECK 断言 + CTest；4 个测试覆盖计数、SPSC FIFO、MPMC 恰好一次
  消费；Linux 下可开 ThreadSanitizer。

### user_net_buffer

- **定位**：从 `netio/tcp_p2p` 的 `peer` 收发路径抽出的独立 C11 静态库，
  只依赖 `malloc/memcpy/memmove/memchr`，不依赖 `peer.h`、`reactor.h` 或 socket。
- **字节而非消息**：缓冲区只保存字节；`\n` 切行、半包/粘包处理仍留在
  `peer.c` 的 `peer_process_lines()`，避免把协议逻辑耦合进存储结构。
- **三后端**：`PEER_BUFFER_ORIGINAL`（旧的定长 recv + 动态 send）、
  `PEER_BUFFER_RING`（连续环形缓冲）、`PEER_BUFFER_CHAIN`（分块链）。
- **扩缩容**：Ring 按 2 倍扩容、低水位缩容并带迟滞；Chain 追加新块不搬旧数据，
  消费后释放空块，低水位时压缩；Original 保持旧行为。
- **非阻塞收发**：`peer_buffer_writable/commit` 支持 `recv` 直接写入，
  `peer_buffer_readable_span/consume` 支持 `send` 短写后只消费已发字节。
- **布局一致性**：`peer_t` 内嵌 `peer_buffer_t`，后端宏必须由组件以 `PUBLIC`
  方式传播给 `tcp_p2p`，不能在两个目标上各定义一次。
- **验证**：没有独立测试框架；三种后端 × 基础/KV 的构建与拆包、粘包、长行、
  `/disconnect`、KV 冒烟测试已通过；后续修改按组件 README 的回归清单执行，
  ASan/UBSan 作为建议的额外检查项。

### deadlock_detect

- **模块边界**：`DirectedGraph` 只实现通用有向图（顶点、邻接表、增删查边、
  DFS 三色找环），不含线程 / 锁语义且自身不加锁；`DeadlockDetector` 维护
  “图 + 顶点元数据”关系表，并运行独立检测线程；`TrackedMutex` 只负责在
  加锁 / 等待 / 解锁时上报事件。
- **等待图模型**：顶点分为线程节点和锁节点，边有“线程 `--等待-->` 锁”
  与“锁 `--持有者-->` 线程”两种；单实例锁场景下，图中有向环等价于死锁。
- **定时检测与快照**：检测线程每隔 `scanInterval`（默认 300ms）在 `tableMutex_`
  内拷贝 `Snapshot{graph_, nodes_}`，释放表锁后调用 `findCycles()`，避免 DFS
  阻塞工作线程更新图。
- **DFS 三色找环**：白（未访问）/ 灰（当前递归路径）/ 黑（已完成）；遇到灰色
  邻居说明存在回边，从当前路径截取从该邻居到当前顶点的部分作为环。
- **可中止等待与优雅退出**：`TrackedMutex` 用 `std::mutex + std::condition_variable`
  实现，锁顺序固定为“锁内部 `mutex_` → `tableMutex_`”；`abortAllWaiters()`
  拷贝 waker 后在表锁外唤醒所有等待者，死锁线程从 `lock()` 返回 `false` 并
  释放已持有的第一把锁。
- **易错点**：`start()` 必须置位 `running_ = true`；`stop()` 即使 `running_`
  为 `false` 也要 join `thread_`，否则 `std::thread` 析构触发 `std::terminate`；
  有向图 `addEdge()` 的去重条件不要写反；中止等待时 notify 需与等待谓词同步，
  避免丢失唤醒。

### memleak_detect

- **定位**：学习型内存泄漏检测，用**条件编译开关 + 宏改写 + 固定哈希记录表**实现；
  不做第三方库 / 全局 `malloc` 拦截，非生产级。
- **条件编译**：CMake `option(MEMLEAK_DETECT ... OFF)`；OFF 时不编译
  `MemLeakDetect.cpp`、不定义 `MEMLEAK_DETECT_ENABLE`，`MemLeakDetect.h` 展开为空；
  ON 时才启用宏改写与实现文件。切换开关后必须重新执行 `cmake -S . -B build` 配置。
- **多文件定位**：C++ 用 `#define new new(__FILE__, __LINE__)` 调用重载的
  `operator new(size, file, line)`，C 用宏把 `malloc/calloc/realloc/free` 改写为
  带 `__FILE__` / `__LINE__` 的 `memleak_*` 包装函数；每个翻译单元各自记录调用位置。
- **记录表**：`AllocRecord { ptr, size, file, line, next }` 组成 4096 桶哈希表，
  静态数组 65536 槽位 + 空闲链表复用，全部常量初始化；`file` 直接保存 `__FILE__`
  字符串字面量指针；`std::atomic<bool>` 自旋锁保护插入 / 删除，钩子内部不调用
  `malloc/new`，不会递归。
- **C++ 配对释放**：同时替换普通 `new/delete`、C++14 带 size 的 delete、数组版本与
  placement delete（构造函数抛异常时配对清理），保证正常释放能摘除记录。
- **易错点**：`MemLeakDetect.h` 必须放在所有标准库头文件之后（宏会改写后续 token）；
  实现文件用 `MEMLEAK_DETECT_IMPL` 跳过宏展开；`realloc` 成功后必须记录 `newPtr`
  而不是旧的 `ptr`；OFF 模式下 C 文件仍需自行包含 `<stdlib.h>` 声明 `malloc/free`；
  报告会清空当前记录，退出自动报告受静态对象析构顺序影响。

### spdlog

- **定位**：第三方日志库学习，不是手写组件。`spdlog/` 是 v1.17.0 上游源码快照
  （不按本仓库风格改写），`demo/` 是 5 个学习样例，重点理解 spdlog 的优势与原理。
- **分层与职责**：`logger` 做级别判断、构造 `log_msg` 并分发给 sink；`sink`
  （`base_sink<Mutex>`）负责加锁与格式化并写入目的地；`pattern_formatter` 把
  pattern 编译成 `flag_formatter` 链；`registry` 单例管理命名 logger、默认 logger、
  全局 formatter/level/flush 级别与共享线程池；`factory` 完成“创建 sink → 包装
  logger → `initialize_logger` 套全局配置并自动注册”。
- **线程安全与锁策略**：`_mt` sink 用 `std::mutex`，`_st` sink 用 `null_mutex`
  不加锁；logger 的 level / flush level 是原子变量；每个 sink 持有独立的 formatter
  clone，因此可以各自 `set_pattern`、`set_level`；`logger->set_pattern` 会覆盖该
  logger 所有 sink 的 pattern。
- **格式化**：pattern 在设置时编译；`%+` 走按秒缓存时间的 `full_formatter`，
  连续时间标识可合并缓存；`%^...%$` 只记录颜色范围偏移，由彩色 sink 决定是否着色；
  `%@/%s/%g/%#/%!` 依赖 `source_loc`（由 `SPDLOG_LOGGER_*` 宏或显式
  `logger->log(source_loc{...}, ...)` 提供）；自定义标识继承 `custom_flag_formatter`，
  需实现 `format` 与 `clone`，带状态标识在多个 sink 间各自独立。
- **异步原理**：`init_thread_pool(q_size, threads)` 建全局线程池；`async_logger`
  存 `weak_ptr` 到池，`sink_it_` 把 `log_msg` 深拷贝为 `log_msg_buffer` 连同
  `shared_ptr<async_logger>` 投递到 `mpmc_blocking_queue`（mutex + 条件变量 +
  `circular_q` 环形队列）；后台线程处理 log / flush / terminate。溢出策略：
  `block`（阻塞生产者，默认）、`overrun_oldest`（覆盖最旧，`overrun_counter`）、
  `discard_new`（丢弃新消息，`discard_counter`）；线程池析构投递 `terminate` 并
  join，FIFO 保证此前排队的消息先处理完。
- **刷新原理**：logger 默认 `flush_level_ = off`；`flush_on(level)` 在消息级别达到
  阈值时触发 `flush_()`；`flush_all()` 与 `flush_every()` 只遍历**已注册** logger，
  `flush_every` 由 `periodic_worker` 线程周期调用；异步下 `flush()` 只是入队，
  返回不代表已刷盘；文件 sink 的 `buffer_size` 用 `setvbuf` 设置用户态全缓冲，
  `fflush` 只到内核页缓存，不等价于 `fsync`。
- **易错点**：异步日志退出前必须 `shutdown()`（Windows 尤其重要）；MDC（`%&`）基于
  TLS，异步模式不支持；`_st` sink 多线程共享会数据竞争；`%s`/`%#`/`%!` 普通调用
  为空；未注册 logger 不受 `flush_all` / 全局 `apply_all` 管理；写日志时 sink 抛出
  的异常由 error handler 兜底，构造失败才抛 `spdlog_ex`。

---

## 环境要求

- **threadpool**：Linux（pthread）、CMake ≥ 3.16、GCC/Clang、C11。
- **Timer**：Linux（timerfd / epoll / eventfd / pthread）、CMake ≥ 3.10、C++17 + C11、
  GCC/Clang；直接编译同级 `threadpool/` 的 `threadpool.c` 与 `task_queue.c`，不复制源码。
- **mempool**：Windows / Linux、CMake ≥ 3.16、支持 C11 的编译器；无外部依赖。
- **mysqlconnection**：Linux（pthread）、CMake ≥ 3.16、C++17、GCC/Clang，
  `libmysqlclient` 或 `libmariadb` 开发包，以及可访问的 MySQL/MariaDB 服务端。
- **lock_free_queue**：Windows / Linux、CMake ≥ 3.16、支持 C++17 的编译器；
  只用标准库 `<atomic>` / `<thread>`，无外部依赖；TSan 需 GCC/Clang。
- **user_net_buffer**：Windows / Linux、CMake ≥ 3.16、支持 C11 的编译器；
  核心只依赖 C 标准库，无外部依赖；与 `netio/tcp_p2p` 的联调仅 Linux。
- **deadlock_detect**：Windows / Linux、CMake ≥ 3.10、支持 C++17 的编译器；
  只依赖标准库线程设施（`<thread>` / `<mutex>` / `<condition_variable>` /
  `<atomic>`），无第三方依赖；当前在 Linux 虚拟机中编译和验证。
- **memleak_detect**：Windows / Linux、CMake ≥ 3.16、支持 C11 与 C++17 的编译器；
  只依赖 C/C++ 标准库，无第三方依赖；当前在 Linux 虚拟机中编译和验证。
- **spdlog**：Linux（样例在 Linux 虚拟机中验证；spdlog 本身跨平台）、CMake ≥ 3.16、
  C++17；需要预先编译安装 spdlog 1.17.0（`find_package(spdlog CONFIG REQUIRED)`，
  默认前缀 `/usr/local`，自定义前缀通过 `-DCMAKE_PREFIX_PATH` 指定），依赖 fmt
  （默认使用 spdlog 打包的 fmt 源码，也支持外部 fmt / `std::format`）。
- 当前开发机是 Windows，没有 WSL；threadpool、Timer、mysqlconnection、
  lock_free_queue、deadlock_detect、memleak_detect 与 spdlog 样例在 Linux 虚拟机中
  编译和验证；mempool 可在 Windows 或 Linux 下构建，lock_free_queue、
  user_net_buffer、deadlock_detect 与 memleak_detect 的核心也不依赖 POSIX，
  面向 Windows / Linux 双平台；user_net_buffer 的 tcp_p2p 集成测试仍在 Linux
  虚拟机中进行。

---

## 后续方向

- 对象池：在固定块内存池之上增加构造/析构回调。
- 连接池增强：prepared statement、流式结果、多结果集、事务守卫、
  动态扩缩容、指标导出。
- 非阻塞 MySQL 驱动 / 协程化异步池：用事件循环替代固定 worker 阻塞等待。
- 动态线程池：按队列长度扩缩容，空闲线程超时退出。
- 线程安全内存池：池级 mutex 或 per-thread cache，回答“多线程共享资源池”的问题。
- 内存池 size class：多个固定块池组合，支持一组常用尺寸。
- 无锁队列进阶：MPSC 版本、Michael–Scott 的 hazard pointer / epoch 回收、
  退避与 `pause` 优化，以及与 `threadpool` 阻塞队列的吞吐 / CPU 占用对比实验。
- 无锁队列与线程池结合：用 `try_push/try_pop` 替换阻塞任务队列，观察任务延迟分布。
- 任务优先级、延迟任务、任务取消与 cleanup 回调。
- 定时器进阶：多级时间轮、与最小堆对照、限制 catch-up 次数、非阻塞任务投递、
  `TimeWheel` 的 `rounds` 边界与取消测试。
- 缓冲区单元测试：为 Ring/Chain 增加随机 oracle、CTest 和 ASan/TSan。
- ChainBuffer 的 `writev`/`sendmsg` 分散发送，减少跨块 gather 拷贝。
- RingBuffer 改为 2 的幂容量 + mask，并比较 `% cap` 与位运算的差异。
- 把 `user_net_buffer` 接入 `multi_io` 或 `io_uring` 的连接对象，复用同一套收发缓冲。
- 死锁检测进阶：为 `DirectedGraph` 增加 Tarjan 强连通分量 / 拓扑排序和单元测试，
  比较 DFS 回边法与 SCC 判环；支持多实例资源（银行家算法）、读写锁等待关系，
  以及死锁恢复策略（选择牺牲线程并释放其持有的锁）。
- 采集方式进阶：用 `LD_PRELOAD` / `dlsym` hook `pthread_mutex_lock/unlock`
  替代 `TrackedMutex` 包装，在不改业务代码的情况下构建等待图。
- 内存泄漏检测进阶：支持调用栈回溯、记录表动态扩容、按文件/行号聚合统计、
  导出机器可读报告，并补充多线程并发分配/释放测试与 MSVC 实测。
- spdlog 学习进阶：对照 `spdlog/bench/` 做同步/异步吞吐与延迟对比；尝试自定义
  `formatter`、自定义工厂统一注入配置、基于 `callback_sink` 做采样/聚合；
  补充 backtrace、MDC、限流宏与多线程池配置练习。
