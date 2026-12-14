# Timer —— 基于时间轮 + timerfd 的多线程定时器

用 **C++17** 编写的学习型定时器：用**时间轮（Time Wheel）**判断“什么时候触发”，
用 Linux **timerfd + epoll** 驱动时间前进，到期回调交给同级
[`../threadpool/`](../threadpool/) 的手写 C 线程池执行。学习用途，非生产级。

| 项 | 说明 |
|----|------|
| 语言 / 平台 | C++17 + C11 / Linux（timerfd、epoll、eventfd、pthread） |
| 构建 | CMake ≥ 3.10（同时启用 C 与 CXX） |
| 测试环境 | Linux 虚拟机（Windows 宿主机无 WSL，代码在虚拟机中编译运行） |
| 演示规模 | 60 槽 × 100ms/tick 时间轮；4 个工作线程；一次性/周期定时器 + 跨圈 + 慢任务 + stop |

---

## 1. 特性

- **单层时间轮**：`slotCount` 个槽位排成环，每 tick 前进一格；节点用 `rounds`
  记录“还需要转多少圈”，支持超过一圈的延迟。
- **timerfd 驱动**：`timerfd_create(CLOCK_MONOTONIC, ...)` 周期到期，事件线程阻塞在
  `epoll_wait`；`read` 返回累计到期次数，按次数逐 tick 推进时间轮。
- **1 个事件线程 + N 个工作线程**：事件线程只负责推进时间轮和投递任务；工作线程
  由复用的 C 线程池提供，真正执行用户回调，慢回调不会阻塞时间轮。
- **复用 `../threadpool`**：CMake 直接编译 `threadpool.c` 与 `task_queue.c`，
  不复制源码；通过 `PoolTask` 结构体把 `std::function<void()>` 适配成
  C 线程池要求的 `void (*)(void*)`。
- **优雅停止**：`eventfd` 唤醒 `epoll_wait`；`lifecycleMutex_` 串行化 `start()` /
  `stop()`；析构时先停事件循环，再用 `threadpool_destroy(pool_, 1)` 排空已入队回调。
- **线程安全的定时器操作**：`addTimer` / `addRepeatingTimer` / `cancelTimer`
  内部加锁，可从任意线程（包括回调内部）调用。
- **锁外执行回调**：`TimeWheel::tick()` 只收集到期 `Task` 的副本，不持锁执行用户代码，
  避免回调里再次调用 `addTimer` / `cancelTimer` 造成死锁。
- **异常隔离**：C 线程池工作线程里调用的适配函数用 `try/catch (...)` 兜底，
  用户回调抛出的异常不会穿过 C 栈帧导致 `std::terminate`。

不包含：多级时间轮、动态扩缩容、定时器持久化、取消正在执行的回调、生产级精度/吞吐保证。

---

## 2. 目录结构

```text
Timer/
├── TimeWheel.h        时间轮数据结构声明
├── TimeWheel.cpp      时间轮实现（槽位链表、rounds、取消、tick）
├── TimerScheduler.h   timerfd/epoll/eventfd + 时间轮 + C 线程池调度器
├── TimerScheduler.cpp
├── main.cpp           演示程序
├── CMakeLists.txt     CMake 构建（复用 ../threadpool 的 .c 源码）
├── README.md          本文档
└── build/             CMake 构建产物（可删除）
```

依赖方向：

```text
main.cpp
  └── TimerScheduler
        ├── TimeWheel
        └── ../threadpool（threadpool.c + task_queue.c）
```

`Timer/` 必须与 `threadpool/` 位于同一级目录；如果移动了位置，用
`-DTHREADPOOL_DIR=...` 重新指定。

---

## 3. 整体架构

```text
              timerfd（周期 = tick，默认 100ms）
                  │ 可读
                  ▼
          epoll_wait（事件线程）
                  │ read 出 expirations
                  ▼
          TimeWheel::tick() × expirations ──► 本 tick 到期的 std::function 列表
                  │
                  ▼
          TimerScheduler::submitTask()
                  │ new PoolTask{task}
                  ▼
          threadpool_add(pool_, runPollTask, holder)
                  │
                  ▼
          C 线程池工作线程：runPollTask → task() → delete holder
```

线程模型：

- **1 个事件线程**：`TimerScheduler::eventLoop()`，阻塞在 `epoll_wait` 上；
  - `timerfd_` 可读：读出到期次数，逐 tick 调用 `TimeWheel::tick()` 并投递任务；
  - `eventfd_` 可读：`stop()` 写入计数后退出事件循环。
- **N 个线程池工作线程**（默认 4）：由 `threadpool_create(threadNum, queueNum)` 创建，
  从有界任务队列取任务执行。

---

## 4. 时间轮设计

### 4.1 数据结构

```cpp
using TimerId = std::uint64_t;
using Task = std::function<void()>;

struct TimerNode {
    TimerId id = 0;
    Task task;
    bool repeat = false;
    std::size_t slotIndex;                  // 当前所在槽位
    std::size_t rounds = 0;                 // 还需要转多少圈
    std::chrono::milliseconds interval{0};  // 周期定时器的间隔
    Slot::iterator pos;                     // 在槽链表中的位置（O(1) 删除）
};

std::vector<Slot> slots_;                                  // 每个槽位一条 std::list
std::unordered_map<TimerId, TimerNodePtr> activeTimers_;   // id -> 节点，用于取消
std::size_t currentSlot_ = 0;                              // 最近一次处理过的槽位
```

- 槽位链表保存 `std::shared_ptr<TimerNode>`；节点内记录链表的 `pos` 迭代器，
  `cancelTimer(id)` 通过 `activeTimers_` 找到节点后，直接在对应槽位链表中 O(1) `erase`。
- 所有公开接口内部用 `mutex_` 保护；`tick()` 返回 `std::vector<Task>`（回调副本），
  调用者在锁外执行。

### 4.2 插入位置与圈数

设延迟折算成 `ticks` 个 tick（至少为 1），槽位数为 `N`，当前槽位为 `cur`：

```text
slotIndex = (cur + ticks) % N
rounds    = (ticks - 1) / N
```

`tick()` 的推进规则：

1. `currentSlot_ = (currentSlot_ + 1) % N`；
2. 遍历当前槽位：
   - `rounds > 0`：`--rounds`，节点留在原槽位；
   - `rounds == 0`：到期，从链表摘下并收集回调。

代入可验证：无论 `ticks` 是否超过一圈，定时器都会恰好在第 `ticks` 次 tick 时触发。
例如 `N = 60`：

- 500ms = 5 ticks：`slot = 5`，`rounds = 0`，5 个 tick 后到槽位 5 触发；
- 7000ms = 70 ticks：`slot = 10`，`rounds = 1`；第 10 个 tick 第一次经过槽位 10 时
  `rounds` 从 1 减到 0 并保留，第 70 个 tick 第二次经过时触发。

毫秒到 tick 的换算在 `TimeWheel::toTicksLocked()` 中做**向上取整**：

```cpp
if (delay.count() <= 0) {
    return 1;
}
const auto tickMs = tick_.count();
return static_cast<std::size_t>((delay.count() + tickMs - 1) / tickMs);
```

### 4.3 周期定时器

- 周期定时器与一次性定时器共用 `TimerNode`，`repeat = true`，`interval` 记录周期。
- 到期时先把回调副本放入返回列表，然后以当前槽位为基准重新计算槽位和圈数，
  把**同一个节点**插回槽位链表，**ID 保持不变**，因此之后仍可用原 ID 取消。
- `cancelTimer(id)` 对已经触发的一次性定时器、已取消的定时器返回 `false`；
  对于已经到期并投递到线程池的周期回调，取消只能阻止后续触发，不能撤回已排队的回调。

### 4.4 锁的边界

- `tick()` 内部持锁遍历槽位、收集回调副本并完成周期节点重插；返回后释放锁。
- 事件线程拿到回调列表后再调用 `submitTask()` 投递，回调执行时与时间轮锁无关。
- 因此回调内部可以安全调用 `scheduler.addTimer` / `cancelTimer` / `stop()`。

---

## 5. timerfd / epoll 事件循环

`TimerScheduler::start()` 的初始化顺序：

1. `timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC)`；
2. 用 `itimerspec` 设置周期定时：
   `it_value = tick`，`it_interval = tick`（每 tick 毫秒到期一次）；
   注意 `CLOCK_MONOTONIC` 不受系统时间调整影响；
3. `epoll_create1(EPOLL_CLOEXEC)` 创建 epoll；
4. `eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)` 创建停止唤醒 fd；
5. 把 `timerfd_` 与 `eventfd_` 都注册到 `epollfd_`（`EPOLLIN`）；
6. 置 `running_ = true` 并启动 `eventLoop()` 事件线程。

`eventLoop()` 要点：

- `epoll_wait` 返回 `ready` 后，**只遍历 `i < ready` 个有效事件**（`events` 数组本身未初始化，
  绝不能按 `kMaxEvents` 遍历）；
- `timerfd_` 可读：`read` 出 `uint64_t expirations`，调用
  `handleExpirations(expirations)`：`for (i < expirations && running_)` 每次调用一次
  `TimeWheel::tick()`，把任务投递到线程池；
- `eventfd_` 可读：读 `eventfd_` 后直接 `return`，事件线程结束。

停止与析构：

- `stop()`：加 `lifecycleMutex_` → `running_ = false` → 向 `eventfd_` 写 1 唤醒
  `epoll_wait` → join 事件线程 → 关闭 fd。可从任意线程调用（包括回调）。
- `lifecycleMutex_` 防止两个线程同时 `join` 同一个 `std::thread`；
- 析构函数：`stop()` 先停事件循环、不再产生新任务，然后
  `threadpool_destroy(pool_, 1)`，`graceful = 1` 会排空队列中已入队的回调，
  等工作线程执行完后 join。

---

## 6. 复用 `../threadpool` 的 C 线程池

使用的 C API（声明在 `../threadpool/threadpool.h`，带 `extern "C"` 保护）：

```c
threadpool_t* threadpool_create(int thread_num, int queue_num);
int           threadpool_add(threadpool_t *pool, task_fn_t func, void *arg); // void (*)(void*)
void          threadpool_destroy(threadpool_t *pool, int graceful);
```

C 线程池只接受 `void (*)(void*) + void*`，而时间轮的任务是 `std::function<void()>`。
`TimerScheduler.cpp` 中用一个很小的适配层完成转换：

```cpp
struct PoolTask {
    TimeWheel::Task func;
};

void runPollTask(void* arg) {
    auto* task = static_cast<PoolTask*>(arg);
    try {
        task->func();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "[TimerScheduler] 回调抛出异常: %s\n", e.what());
    } catch (...) {
        std::fprintf(stderr, "[TimerScheduler] 回调抛出未知异常\n");
    }
    delete task;
}

void TimerScheduler::submitTask(Task task) {
    if (pool_ == nullptr) {
        return;
    }
    auto* holder = new PoolTask{std::move(task)};
    if (threadpool_add(pool_, &runPollTask, holder) != 0) {
        delete holder;   // 投递失败（线程池关闭/内存不足），回调不会执行，自己释放
    }
}
```

生命周期约定：

- `threadpool_add` 成功后，`holder` 由工作线程执行 `runPollTask` 时 `delete`；
- `threadpool_add` 返回非 0 时，调用方立刻 `delete holder`；
- C 线程池的队列是**有界**的（`queueCapacity`，默认 4096；传 0 时使用 64），
  队列满时 `threadpool_add()` 内部会阻塞投递方（这里是事件线程），形成背压；
- C 线程池源码未做任何修改。

> 注意：有界队列在极端情况下存在死锁风险——如果队列已满、事件线程阻塞在
> `threadpool_add()`，同时所有工作线程都在执行回调并调用 `scheduler.stop()`
> 等待 join 事件线程，则无人消费队列。演示场景任务量很小不会触发；生产实现
> 通常用非阻塞投递或独立的分发线程来解耦。

---

## 7. 公共 API

```cpp
namespace timer {

class TimerScheduler {
public:
    using TimerId = TimeWheel::TimerId;   // std::uint64_t
    using Task = TimeWheel::Task;         // std::function<void()>

    explicit TimerScheduler(
        std::size_t slotCount = 60,
        std::chrono::milliseconds tick = std::chrono::milliseconds(100),
        std::size_t workerThreads = 4,
        std::size_t queueCapacity = 4096);
    ~TimerScheduler();

    void start();
    void stop();

    TimerId addTimer(std::chrono::milliseconds delay, Task task);
    TimerId addRepeatingTimer(std::chrono::milliseconds interval, Task task);
    bool cancelTimer(TimerId id);

    bool isRunning() const;
    std::size_t pendingCount() const;
};

} // namespace timer
```

简单用法：

```cpp
using namespace std::chrono_literals;

timer::TimerScheduler scheduler(60, 100ms, 4);   // 60 槽 × 100ms，4 个工作线程
scheduler.start();

auto id = scheduler.addRepeatingTimer(1000ms, [] {
    // 周期回调，运行在线程池工作线程
});

scheduler.addTimer(3200ms, [&scheduler, id] {
    scheduler.cancelTimer(id);
});

scheduler.addTimer(8500ms, [&scheduler] {
    scheduler.stop();
});

while (scheduler.isRunning()) {
    std::this_thread::sleep_for(50ms);
}
```

`TimeWheel` 也可以单独使用（`addTimer` / `addRepeatingTimer` / `cancelTimer` / `tick` /
`pendingCount`），适合理解时间轮本身；`tick()` 由调用者按 tick 频率驱动，并自行执行返回的任务。

---

## 8. 演示程序与运行结果

`main.cpp` 创建 `TimerScheduler(60, 100ms, 4)`：时间轮一圈 = 60 × 100ms = 6000ms，
4 个线程池工作线程。演示内容：

| 标识 | 定时器 | 预期时间 |
|------|--------|----------|
| A | 一次性 500ms | 约 0.5s |
| B | 一次性 3200ms | 约 3.2s |
| C | 一次性 7000ms（跨圈，70 ticks） | 约 7.0s |
| D | 周期 1000ms，3200ms 时取消 | 约 1s、2s、3s，之后不再触发 |
| 取消 | 一次性 3200ms，取消 D | 约 3.2s，输出“成功” |
| E | 周期 2000ms，不取消 | 约 2s、4s、6s、8s |
| F | 一次性 4500ms，回调内 sleep 1500ms | 约 4.5s 开始，约 6.0s 结束；期间 E 不被阻塞 |
| stop | 一次性 8500ms | 约 8.5s 停止事件循环 |

一次实际运行输出（时间与线程 ID 受调度影响会略有差异）：

```text
[     0 ms][tid=140262004496256] 定时器启动：60 槽 × 100ms/tick，4 个工作线程
[   516 ms][tid=140261988492992] A 一次性定时器：500ms 到，触发
[  1003 ms][tid=140261980100288] D 周期定时器：每 1000ms 触发
[  2006 ms][tid=140261971707584] E 周期定时器：每 2000ms 触发
[  2007 ms][tid=140261996885696] D 周期定时器：每 1000ms 触发
[  3006 ms][tid=140261988492992] D 周期定时器：每 1000ms 触发
[  3206 ms][tid=140261980100288] B 一次性定时器：3200ms 到，触发
[  3206 ms][tid=140261971707584] 取消周期定时器 D：成功
[  4008 ms][tid=140261996885696] E 周期定时器：每 2000ms 触发
[  4514 ms][tid=140261988492992] F 慢任务：开始，sleep 1500ms（只占用一个工作线程）
[  6012 ms][tid=140261980100288] E 周期定时器：每 2000ms 触发
[  6021 ms][tid=140261988492992] F 慢任务：结束
[  7015 ms][tid=140261971707584] C 一次性定时器：7000ms 到，跨圈触发
[  8015 ms][tid=140261996885696] E 周期定时器：每 2000ms 触发
[  8510 ms][tid=140261980100288] 到达 8500ms，调用 stop() 停止事件循环
[  8517 ms][tid=140262004496256] 事件循环已退出，timer_demo 结束
```

从输出可以观察到：

- 每个定时器与目标时间相差不超过一个 tick（约 100ms）；
- 不同回调运行在不同的线程 ID 上，说明回调由 4 个线程池工作线程并发执行；
- F sleep 1500ms 期间，E 仍在 6012ms 正常触发，说明慢回调不会阻塞时间轮；
- D 被取消后不再触发，跨圈的 C 在约 7s 触发，`stop()` 后事件循环退出。

---

## 9. 构建与运行

仅支持 Linux（依赖 timerfd / epoll / eventfd / pthread），建议在 Linux 虚拟机或 WSL 中构建。
`Timer/` 需要与 `threadpool/` 同级存放。

```bash
cd Timer
cmake -S . -B build
cmake --build build -j
./build/timer_demo
```

- `CMakeLists.txt` 使用 `project(timer_demo LANGUAGES C CXX)`，直接编译
  `../threadpool/threadpool.c` 与 `../threadpool/task_queue.c`；
- 如果 `threadpool/` 不在同级目录，可指定：

```bash
cmake -S . -B build -DTHREADPOOL_DIR=/path/to/threadpool
```

- 编译选项包含 `-Wall -Wextra -pthread`，链接 `Threads::Threads`。

---

## 10. 调试记录：本次实现修复的问题

首次写出代码后运行出现“**所有定时器都在 9902ms 同时触发**”的现象，定位与修复如下：

| 位置 | 原问题 | 修复 |
|------|--------|------|
| `TimeWheel.cpp` `toTicksLocked()` | 向上取整写成了 `% tickMs`；所有延迟都是 100 的整数倍，`(delay + 99) % 100` 全等于 99，所有定时器都被放到 tick 99（槽 39、`rounds = 1`；第 39 个 tick 把 rounds 减到 0，第 99 个 tick = 9900ms 全部触发） | 改为 `/ tickMs` |
| `TimerScheduler.cpp` `eventLoop()` | 遍历事件写成 `for (i = 0; i < kMaxEvents; ++i)`，会读取未初始化的 `events[]` 栈内存，把垃圾数据当 fd | 改为 `i < ready` |
| `TimerScheduler.cpp` `eventLoop()` | `eventfd_` 分支误读 `timerfd_` | 改为 `::read(eventfd_, ...)` |
| `TimerScheduler.cpp` `start()` | 创建 `eventfd_` 后误判断 `epollfd_ < 0` | 改为 `if (eventfd_ < 0)` |
| `TimerScheduler.cpp` 构造函数 | `queueCapacity == 0` 时回退为 1，与 C 线程池 64 的默认语义不一致 | 改为 64 |

修复后重新运行得到第 8 节的正确输出。

---

## 11. 注意事项与已知限制（学习用途）

- **回调并发**：多个回调可能在不同工作线程同时执行；周期定时器的上一次回调如果
  执行时间超过周期，下一次回调仍会按时投递，可能重叠执行，不保证串行。
- **精度**：计时精度受 tick 粒度限制（默认 100ms），不支持毫秒以下精度。
- **catch-up 行为**：进程被长时间挂起（调试器暂停、系统休眠等）后恢复时，timerfd
  会累计到期次数，`handleExpirations()` 会逐 tick 追赶，导致错过时间的定时器在
  同一时刻集中触发、周期定时器连续补触发多次。当前实现未限制追赶次数。
- **有界队列背压**：`threadpool_add()` 在队列满时会阻塞事件线程；`queueCapacity`
  不宜设置太小。极端场景（队列满且所有工作线程都在回调里调用 `stop()`）存在死锁风险，
  如前述说明。
- **取消语义**：`cancelTimer()` 只能取消时间轮中尚未触发的节点；已到期的回调已经
  投递到线程池，无法撤回，取消返回 `false`。
- **对象生命周期**：回调可能由工作线程异步执行，回调中不要捕获已销毁对象的悬空引用；
  析构时会 `threadpool_destroy(pool_, 1)` 等待已入队回调执行完。
- 本项目仅用于学习时间轮与 timerfd/epoll/线程池协作，不追求生产级的吞吐、精度与容错。

---

## 12. 后续方向

- 多级时间轮（分层处理更长延迟）或与最小堆实现对比；
- 限制单次 catch-up 的 tick 数，避免挂起恢复后的回调风暴；
- 非阻塞任务投递 / 独立分发线程，消除有界队列对事件线程的阻塞；
- 为 `TimeWheel` 的 `rounds` 边界（`ticks = N`、`N+1`、`2N`）、取消、重复定时器
  编写测试，并在 ASan / TSan 下验证并发路径；
- 回调上下文、任务优先级、取消正在执行的任务等扩展。
