# lock_free_queue —— 用 CAS / 原子 / 内存序手写的无锁消息队列

用 C++17 从零实现四个最小可运行的无锁结构，目标不是生产可用，而是把
**CAS、原子性、内存序** 三个概念落到能编译、能压测、能用 TSan 检查的代码上。

与 [`../threadpool/`](../threadpool/) 的阻塞队列对照：那里用 mutex + 条件变量
让线程睡眠等待；这里用原子操作轮询队列，空/满时由调用方决定自旋还是退让。
前者关心唤醒延迟，后者关心缓存一致性流量和 CPU 占用。

| 项 | 说明 |
|----|------|
| 语言 / 平台 | C++17 / Windows（MSVC）与 Linux（GCC/Clang） |
| 构建 | CMake ≥ 3.16，纯头文件库 |
| 依赖 | 标准库 `<atomic>` `<thread>`，无第三方库 |
| 测试 | 自带 CHECK 宏 + CTest；可选 ThreadSanitizer |

## 1. 学习路线

| 阶段 | 文件 | 结构 | 重点 |
|------|------|------|------|
| 0 | `include/lfq/spinlock.hpp` | 自旋锁 | CAS 基本形态、`compare_exchange_weak/strong`、acquire/release 最小用法 |
| 1 | `include/lfq/spsc_ring.hpp` | SPSC 有界环形队列 | 单写者不需要 CAS；release/acquire 发布数据；false sharing |
| 2 | `include/lfq/mpmc_bounded_ring.hpp` | MPMC 有界环形队列（Vyukov） | CAS 抢位置；每槽 seq 状态机；relaxed 何时够用；ABA-free |
| 3 | `include/lfq/michael_scott_queue.hpp` | MPMC 无界链表队列（Michael–Scott） | 双 CAS 与 helping；dummy 哨兵；ABA 与内存回收 |

四个结构按顺序仿写。每个阶段先保证正确，再做“改内存序看会不会坏”的实验。

## 2. 目录结构

```text
lock_free_queue/
├── CMakeLists.txt
├── README.md
├── include/lfq/
│   ├── spinlock.hpp
│   ├── spsc_ring.hpp
│   ├── mpmc_bounded_ring.hpp
│   └── michael_scott_queue.hpp
└── tests/
    ├── check.hpp
    ├── test_spinlock.cpp
    ├── test_spsc_ring.cpp
    ├── test_mpmc_bounded_ring.cpp
    └── test_michael_scott_queue.cpp
```

## 3. 三个概念

### 3.1 原子性

`std::atomic<T>` 保证：

- `load` / `store` 不会读到“写了一半”的值（无撕裂）；
- `fetch_add`、`exchange`、`compare_exchange` 是读-改-写（RMW），整体原子；
- 原子操作自身不会形成数据竞争。

但原子性不等于可见性，也不保护别的普通变量。普通数据能跨线程安全读写，
靠的是 release/acquire 建立 happens-before，而不是“用了 atomic 就万事大吉”。

### 3.2 CAS

```cpp
bool compare_exchange_weak(T& expected, T desired,
                           memory_order success,
                           memory_order failure);
```

- 若当前值等于 `expected`，写入 `desired`，返回 `true`；
- 否则把当前值写回 `expected`，返回 `false`；
- `weak` 允许伪失败（值相等也可能返回 `false`），适合放在循环里，
  ARM 等 LL/SC 架构上比 `strong` 更自然；一次性判断用 `strong`；
- `expected` 是**输入输出参数**，失败后它就是最新值——这正好让 CAS 循环
  不需要额外 load。

### 3.3 内存序

| 序 | 能做什么 | 典型用途 |
|----|----------|----------|
| `relaxed` | 只保证原子性与同一原子对象的修改顺序 | 计数器、位置编号 |
| `acquire` | 读操作；后面的读写不能重排到它之前 | 消费者读“已发布”标志 |
| `release` | 写操作；前面的读写不能重排到它之后 | 生产者发布数据 |
| `acq_rel` | RMW 同时具备两者 | 既读又写的 CAS |
| `seq_cst` | 所有 `seq_cst` 操作存在全局全序 | 默认值，最保守 |

关键规则：**release store 被 acquire load 读到，两者就 synchronizes-with**，
release 之前的所有写在 acquire 之后都可见。

## 4. 各结构的设计

### 4.1 SpinLock

`lock()` = CAS 把 false 改成 true；`unlock()` = release store false。
内层先用 relaxed load 自旋（test-and-test-and-set），减少 RMW 总线的争抢。

`memory_order_acquire` 用在加锁成功的一侧：临界区里的读写不能重排到
“已经拿到锁”之前；`release` 用在解锁：临界区里的写不能漏到解锁之后。
这两条合起来保证同一把锁保护的普通变量在临界区之间正确传递。

### 4.2 SPSC 环形队列

`head_` 只由生产者写，`tail_` 只由消费者写，所以不需要 CAS：

- 生产者写槽 → `head_.store(release)` 发布；
- 消费者 `head_.load(acquire)` 拿到数据；
- 消费者读走槽 → `tail_.store(release)` 归还；
- 生产者 `tail_.load(acquire)` 确认槽可复用。

容量取 2 的幂，`index & (capacity - 1)` 代替取模；`head_`/`tail_` 用
`alignas(64)` 分开，避免 false sharing。

### 4.3 Vyukov 有界 MPMC 队列

每个槽有一个 `seq`：

```text
seq == pos              空槽，等位置 pos 的生产者
seq == pos + 1          已写入，等位置 pos 的消费者
seq == pos + capacity   已取走，等下一轮生产者
```

生产者先 CAS `enqueue_` 抢到唯一位置 `pos`，写数据，
`seq.store(pos + 1, release)` 发布；消费者 CAS `dequeue_` 抢位置，
`seq.load(acquire)` 确认数据就绪后取走。

位置 CAS 用 `relaxed` 就够：位置只负责编号，数据交接全部由每槽 `seq` 完成。
`seq` 单调增长，不会回到旧值，因此没有 ABA。

### 4.4 Michael–Scott 无界链表队列

- `head_` 永远指向 dummy 哨兵，真正的队头是 `head_->next`；
- push 两次 CAS：先把自己挂到 `tail->next`，再推进 `tail_`；推进失败无害，
  其他线程会帮忙（helping）；
- pop 先读 `head_` / `tail_` / `next`，`head == tail` 时为空或帮助推进 tail；
  否则 CAS 把 `head_` 移到 `next`，成功者独占 `next` 的值；
- 旧 head 不能立刻 delete：其他线程可能还持有指针。教学版把旧 head 放进
  `retired_`（用 SpinLock 保护），析构时统一释放。节点地址不复用，
  物理上避免 ABA，但内存不回收——生产级需要 hazard pointer / epoch。

## 5. API

| 类型 | 方法 | 语义 |
|------|------|------|
| `SpinLock` | `lock()` / `unlock()` / `try_lock()` | 标准 BasicLockable，可配 `std::lock_guard` |
| `SpscRingQueue<T>` | `try_push(T)` / `try_pop(T&)` | 单生产者 / 单消费者；满/空返回 false |
| `MpmcBoundedRing<T>` | `try_push(T)` / `try_pop(T&)` | 多生产者 / 多消费者有界队列 |
| `MichaelScottQueue<T>` | `push(T)` / `try_pop(T&)` | 无界 MPMC；`push` 不失败，`try_pop` 空时返回 false |

所有 `try_*` 都是非阻塞的，不会睡眠、不会等待。

## 6. 构建与运行

### Windows（MSVC / Visual Studio 生成器）

```powershell
cd D:\daimacheshi\cpp_internet_study\component\lock_free_queue
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

### Linux（GCC/Clang）

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

### ThreadSanitizer（Linux，验证数据竞争）

```bash
cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=Debug -DLFQ_TSAN=ON
cmake --build build-tsan -j
ctest --test-dir build-tsan --output-on-failure
```

如果 TSan 在新内核上报 `unexpected memory mapping`：

```bash
setarch "$(uname -m)" -R ./build-tsan/test_spsc_ring
```

## 7. 预期输出

```text
SpinLock counter test passed: 800000
SpinLock try_lock test passed
test_spinlock: PASS
test_spsc_ring: PASS (1000000 items, FIFO order verified)
test_mpmc_bounded_ring: PASS (200000 ids, each consumed exactly once)
MichaelScottQueue basic test passed
test_michael_scott_queue: PASS (100000 ids, each consumed exactly once)
```

## 8. 限制（这不是生产级实现）

- 只有 `try_push` / `try_pop`，没有阻塞、超时、关闭语义；满/空时由调用方
  自旋或退避，因此会占 CPU。
- Michael–Scott 的节点运行期不释放，内存随运行时间增长；退休链表用了
  SpinLock，严格说整个结构不是完全 lock-free。
- 没有异常安全处理：`new` 失败或 `T` 的构造/移动抛异常时可能泄漏节点。
- 没有针对伪共享、NUMA、缓存行大小的自适应；`alignas(64)` 只是常见值。
- 没有做吞吐优化：没有 pause 指令、指数退避、批量入队/出队。
- `SpscRingQueue` 要求容量为 2 的幂；误用线程角色（多生产者调 SPSC）
  会产生数据竞争，接口无法在运行时检查。

## 9. 常见错误

| 现象 | 排查方向 |
|------|----------|
| CAS 循环永远失败 | `expected` 是否在每轮重置为期望值；是否误把成功序写成 release 而失败序写得更强 |
| 测试偶发崩溃/读到垃圾 | 是否把 `release`/`acquire` 改成了 `relaxed`；是否漏掉槽数据的发布 |
| MPMC 测试卡死 / 超时 | 出队完成后是否把 `pos + capacity` 写回 `cell->seq`，而不是误写进 `dequeue_`；槽不释放会让生产者和消费者同时停在“满/空” |
| 只有一个线程能入队 | CAS 的 `expected` 没有随失败更新（用了 `strong` 却手动重置成旧值） |
| Michael–Scott 偶发 use-after-free | 是否提前 delete 了旧 head；教学版必须延后释放 |
| 吞吐反而比 mutex 低 | 竞争激烈时自旋浪费 CPU；真实场景应加 `pause`、退避或改用阻塞队列 |
| TSan 报数据竞争 | 检查普通变量是否通过原子 release/acquire 传递；槽是否在发布前被写 |

## 10. 可继续扩展

- 把 `MpmcBoundedRing` 的取模换成 mask（容量限制为 2 的幂）。
- 增加 MPSC 版本：多生产者 CAS `head_`，单消费者只读写 `tail_`。
- 给 MS 队列实现 hazard pointer 或 epoch 回收，去掉退休链表的锁。
- 加一个 `bench_compare.cpp`：无锁队列 vs `threadpool/task_queue` 的
  吞吐 / CPU 占用对比。
- 增加退避策略（`_mm_pause` / `std::this_thread::yield` / 指数退避）。
- 把无锁队列接入线程池，替换阻塞任务队列，观察任务延迟分布。
