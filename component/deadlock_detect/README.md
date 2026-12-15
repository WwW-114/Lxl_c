# deadlock_detect —— 基于有向图 + 独立检测线程的死锁检测

用 **C++17** 编写的学习型死锁检测演示：把线程与锁之间的“等待 / 持有”关系
维护在一张有向图（资源分配图）中，由**独立检测线程**周期性扫描有向图并用
**DFS 三色标记**寻找有向环；演示程序复现 `deadlock.c` 中 4 个线程、4 把锁的
环形等待场景，检测到死锁后唤醒并释放所有阻塞线程，程序优雅退出。
学习用途，非生产级。

| 项 | 说明 |
|----|------|
| 语言 / 平台 | C++17 / Windows、Linux（仅标准库线程设施，无 POSIX 专用接口；当前在 Linux 虚拟机中验证） |
| 构建 | CMake ≥ 3.10，`find_package(Threads)` |
| 测试环境 | Linux 虚拟机（Windows 宿主机无 WSL，代码在虚拟机中编译运行） |
| 演示规模 | 4 个工作线程 × 4 把互斥锁；独立检测线程每 300ms 扫描一次等待图 |
| 已解决演示 | 约 1.2s 发现死锁环路，随后中止等待并正常退出，无 `std::terminate` |

---

## 1. 特性

- **有向图独立成通用数据结构**：`DirectedGraph` 只负责顶点、邻接表、增删查边和
  DFS 找环，不包含任何“线程 / 锁 / 死锁”语义，可单独复用。
- **线程与锁的关系用有向图表示**：
  - 线程节点 `--等待-->` 锁节点（线程正在 `lock()` 某把锁）；
  - 锁节点 `--持有者-->` 线程节点（锁当前被该线程持有）。
- **独立检测线程**：`DeadlockDetector::loop()` 按固定周期运行，先在表锁内拷贝
  “图 + 元数据”快照，再在表锁外调用 `DirectedGraph::findCycles()`，避免长时间
  阻塞工作线程。
- **可追踪互斥锁**：`TrackedMutex` 在加锁 / 等待 / 解锁时自动维护有向图中的边；
  内部使用 `std::mutex + std::condition_variable` 实现，等待过程可以被中止。
- **死锁通知与优雅退出**：检测到环后唤醒 `waitForDeadlock()`；主线程调用
  `abortAllWaiters()` 后，阻塞在第二把锁上的线程从 `lock()` 返回 `false`，
  释放第一把锁并退出，`detector.stop()` 正确 join 检测线程。
- **保留原始参考代码**：`deadlock.c` 是最初用 POSIX `pthread_mutex_t` 模拟
  死锁的参考代码（含未启用的 `dlsym` hook 草稿），保持原样，不参与 CMake 编译。

不包含：多实例资源（银行家算法）、读写锁 / 递归锁等待图、死锁自动恢复策略、
生产级性能与大规模图优化。

---

## 2. 目录结构

```text
deadlock_detect/
├── DirectedGraph.h        通用有向图：邻接表、增删查边、DFS 三色找环
├── DirectedGraph.cpp
├── DeadlockDetector.h     死锁检测器：线程/锁元数据、等待图维护、检测线程
├── DeadlockDetector.cpp
├── TrackedMutex.h         可被检测器追踪的互斥锁（等待可中止）
├── TrackedMutex.cpp
├── main.cpp               4 线程 × 4 锁环形等待演示
├── deadlock.c             原始 POSIX pthread 死锁模拟参考（不参与构建）
├── CMakeLists.txt         CMake 构建
├── README.md              本文档
└── build/                 CMake 构建产物（可删除）
```

依赖方向：

```text
main.cpp
  ├── TrackedMutex ──► DeadlockDetector ──► DirectedGraph
  └── DeadlockDetector
```

`DirectedGraph` 不依赖其他项目模块；`DeadlockDetector` 使用 `DirectedGraph`
保存等待关系；`TrackedMutex` 只通过 `DeadlockDetector` 的公开接口上报事件。

---

## 3. 整体架构

```text
工作线程                                         独立检测线程（每 300ms）
  │                                               │ wait_for(scanInterval)
  │ TrackedMutex::lock()/unlock()                ▼
  │   onLockWait / onLockAcquired / onLockReleased   takeSnapshot()
  │   onLockWaitCancelled                          │  tableMutex_ 内拷贝
  ▼                                               │  Snapshot{graph_, nodes_}
DeadlockDetector 的关系表                         ▼
  ├── DirectedGraph graph_      ◄── tableMutex_  ──  snapshot.graph.findCycles()
  └── vector<NodeInfo> nodes_                       （表锁外 DFS 找环）
                                                    │
                                                    ▼
                                         formatAndPrint()（outputMutex_）
                                                    │ 发现环
                                                    ▼
                                         deadlockDetected_ = true
                                         detectCv_.notify_all()
                                                    │
主线程 waitForDeadlock(5s) ◄────────────────────────┘
  │
  ▼
abortAllWaiters() ──► 唤醒 TrackedMutex 条件变量
  │
  ▼
阻塞线程 lock() 返回 false → 释放第一把锁 → 退出 → join → detector.stop()
```

线程模型：

- **N 个工作线程**（演示中 4 个）：调用 `registerCurrentThread()` 登记名字，
  通过 `TrackedMutex::lock()/unlock()` 触发有向图边更新；
- **1 个检测线程**：`DeadlockDetector::loop()`，周期到达后调用 `detectOnce()`；
- **主线程**：创建检测器、锁和工作线程，等待死锁通知后中止等待者、join 工作
  线程并停止检测线程。

---

## 4. 有向图设计：`DirectedGraph`

### 4.1 数据结构

```cpp
class DirectedGraph {
    std::vector<std::vector<int>> adj_;  // 邻接表：adj_[u] 保存 u 的所有出边终点
};
```

- 顶点编号由 `addNode()` 顺序分配，范围 `[0, nodeCount())`；
- `addEdge(from, to)` 自动去重，顶点不存在或边已存在时返回 `false`；
- `removeEdge(from, to)` 用 `std::find + erase` 删除边；
- `neighbors(nodeId)` 返回该顶点邻接表的只读引用，非法顶点由 `vector::at`
  抛出 `std::out_of_range`；
- `DirectedGraph` 本身**不加锁**，不是线程安全的；由调用方保证对图的互斥访问。

### 4.2 DFS 三色找环

`findCycles()` 返回 DFS 过程中由“回边”发现的简单环：

```text
颜色 0 白：未访问
颜色 1 灰：在当前 DFS 递归路径 path 上
颜色 2 黑：已搜索完成

DFS(u):
    color[u] = 1; path.push_back(u)
    对每个邻居 v:
        color[v] == 0  → dfs(v)
        color[v] == 1  → v 仍在当前路径上，path 中从 v 到 u 的部分
                         加上回边 u -> v 构成一个环
    path.pop_back(); color[u] = 2
```

每个环按边的方向排列，末尾不重复首顶点。在互斥锁的等待图中，每个节点出度
至多 1，因此每个死锁恰好对应一个环，不会重复报告；对一般有向图，该实现只
保证找出由 DFS 回边确定的简单环，不枚举所有初等环，也不做环的规范化去重。

---

## 5. 死锁检测器设计：`DeadlockDetector`

### 5.1 图顶点与业务元数据

`DirectedGraph` 只保存顶点编号与边；死锁检测器用

```cpp
struct NodeInfo {
    NodeKind kind;   // Thread 或 Lock
    std::string name;
    int waitFor;     // 线程节点：正在等待的锁节点 ID，-1 表示未等待
    int owner;       // 锁节点：当前持有者线程节点 ID，-1 表示空闲
};

DirectedGraph graph_;          // 等待关系有向图
std::vector<NodeInfo> nodes_;  // 下标与图顶点 ID 一一对应
```

保存业务语义。`tableMutex_` 同时保护 `graph_` 与 `nodes_`，保证边与元数据在
同一次加锁中一起更新。

### 5.2 边更新规则

| 事件 | 调用 | 图与元数据变化 |
|------|------|----------------|
| 线程开始等待锁 | `onLockWait(t, l)` | 若 `t` 已有旧 `waitFor` 先删除旧等待边；设置 `waitFor = l`；添加边 `t -> l`（等待） |
| 等待被中止 | `onLockWaitCancelled(t, l)` | 若 `waitFor == l`：删除边 `t -> l`，`waitFor = -1` |
| 线程取得锁 | `onLockAcquired(t, l)` | 删除 `t` 的等待边（如有）；清理 `l` 的旧持有边（防御性）；设置 `owner = t`；添加边 `l -> t`（持有者） |
| 线程释放锁 | `onLockReleased(t, l)` | 若 `owner == t`：删除边 `l -> t`，`owner = -1` |

锁都是单实例资源（同一时刻只有一个持有者），因此图中出现有向环等价于环上
线程互相等待、发生死锁。

### 5.3 快照与锁边界

`detectOnce()` 的流程：

1. 在 `tableMutex_` 内拷贝 `Snapshot{graph_, nodes_}`（`DirectedGraph` 可拷贝）；
2. 释放 `tableMutex_`，在快照上调用 `snapshot.graph.findCycles()`；
3. 在 `outputMutex_` 保护下打印结果；
4. 若有环，在 `detectMutex_` 保护下置位 `deadlockDetected_` 并
   `detectCv_.notify_all()`。

由于 DFS 和格式化都在表锁外执行，检测线程不会长时间阻塞工作线程更新图；
快照内部的图与元数据在同一把表锁下拷贝，二者保持一致。

### 5.4 检测线程生命周期

- `start()`：在 `lifecycleMutex_` 内检查 `running_`，重置检测标志与 `aborted_`，
  置位 `running_ = true`，启动 `loop()`；
- `loop()`：每轮在 `sleepMutex_` 上用 `sleepCv_.wait_for(scanInterval_)` 等待，
  被 `stop()` 唤醒则退出，否则调用 `detectOnce()`；
- `stop()`：在 `sleepMutex_` 内置位 `running_ = false` 并 `notify_all()`（避免
  等待谓词与真正睡眠之间丢失通知），然后只要 `thread_.joinable()` 就 `join()`；
- 析构函数调用 `stop()`，保证检测线程在对象销毁前结束。

### 5.5 中止等待与优雅退出

死锁线程会永久阻塞在 `TrackedMutex::lock()` 中，因此需要显式中止：

1. `abortAllWaiters()` 置位 `aborted_`，在 `tableMutex_` 内拷贝所有锁注册的
   waker 回调，释放表锁后逐个调用；
2. 每个锁的 waker 是 `TrackedMutex::wakeWaiters()`：先锁住该锁内部的 `mutex_`，
   再 `cv_.notify_all()`，避免“检查谓词后、进入等待前”丢失唤醒；
3. 被唤醒的等待线程看到 `aborted_` 或 `locked_` 仍为 `true`，调用
   `onLockWaitCancelled()` 撤销等待边，`lock()` 返回 `false`；
4. 工作线程释放第一把锁（`unlock()` 删除持有边），正常退出。

### 5.6 `TrackedMutex` 的锁顺序与状态转换

- 内部状态：`std::mutex mutex_` + `std::condition_variable cv_` + `bool locked_`；
- 快速路径：`locked_` 为 `false` 时直接持有并登记持有边；
- 慢速路径：先登记等待边，再 `cv_.wait(lk, !locked_ || isAborted())`；
- 锁顺序固定为：**`TrackedMutex::mutex_` → `DeadlockDetector::tableMutex_`**。
  `abortAllWaiters()` 在持有 `tableMutex_` 时只拷贝 waker，释放表锁后才调用，
  不会形成反向锁序；
- `unlock()` 在内部 `mutex_` 保护下先调用 `onLockReleased()` 删除持有边，再置
  `locked_ = false`，最后 `notify_one()`，避免其他线程看到空闲状态时图中还残留
  旧持有边。

---

## 6. 公共 API 摘要

```cpp
namespace deadlock {

class DirectedGraph {
public:
    int addNode();
    int nodeCount() const;
    bool hasNode(int nodeId) const;

    bool addEdge(int from, int to);
    bool removeEdge(int from, int to);
    bool hasEdge(int from, int to) const;
    std::size_t edgeCount() const;
    const std::vector<int>& neighbors(int nodeId) const;

    std::vector<std::vector<int>> findCycles() const;
    bool hasCycle() const;
    void clear();
};

class DeadlockDetector {
public:
    explicit DeadlockDetector(
        std::chrono::milliseconds scanInterval = std::chrono::milliseconds(300));

    void start();
    void stop();

    int registerThread(const std::string& name);
    int registerCurrentThread(const std::string& name);
    int ensureCurrentThread();
    int currentThreadNodeId() const;

    int registerLock(const std::string& name, std::function<void()> waker);
    void unregisterLock(int lockId);

    void onLockWait(int threadId, int lockId);
    void onLockWaitCancelled(int threadId, int lockId);
    void onLockAcquired(int threadId, int lockId);
    void onLockReleased(int threadId, int lockId);

    void abortAllWaiters();
    bool isAborted() const;

    bool waitForDeadlock(std::chrono::milliseconds timeout);
    bool deadlockDetected() const;
    bool detectOnce();
    std::size_t scanCount() const;
};

class TrackedMutex {
public:
    TrackedMutex(DeadlockDetector& detector, const std::string& name);
    ~TrackedMutex();

    bool lock();      // 返回 false 表示等待被中止，未拿到锁
    bool tryLock();
    void unlock();

    int id() const;
    const std::string& name() const;
};

} // namespace deadlock
```

`DirectedGraph` 可以脱离死锁检测单独使用，例如：

```cpp
deadlock::DirectedGraph graph;
int a = graph.addNode();
int b = graph.addNode();
graph.addEdge(a, b);
graph.addEdge(b, a);
auto cycles = graph.findCycles();   // [[0, 1]]
```

---

## 7. 演示程序与运行结果

`main.cpp` 复现 `deadlock.c` 的环形等待场景：

| 线程 | 第一把锁 | sleep 1s 后请求的第二把锁 |
|------|----------|---------------------------|
| `t1` | `mtx1` | `mtx2` |
| `t2` | `mtx2` | `mtx3` |
| `t3` | `mtx3` | `mtx4` |
| `t4` | `mtx4` | `mtx1` |

时间线：

1. **0ms**：四个线程分别持有 `mtx1` ~ `mtx4`，图中只有 4 条持有边
   （`锁 -> 线程`）；检测线程每 300ms 扫描，前几次扫描未发现环；
2. **约 1.0s**：四个线程睡醒，各自请求下一把锁，阻塞并登记 4 条等待边
   （`线程 -> 锁`）；此时 8 个顶点、8 条边形成完整有向环；
3. **约 1.2s**：检测线程第 4 次左右扫描调用 `findCycles()` 找到该环，打印
   死锁环路并唤醒主线程；
4. 主线程调用 `abortAllWaiters()`，四个工作线程从第二把锁的等待中返回
   `false`，释放第一把锁并退出；
5. 主线程 join 四个工作线程，调用 `detector.stop()` join 检测线程，程序结束。

一次实际运行输出（线程 ID 与扫描次数受调度影响会略有差异）：

```text
[     0 ms][tid=...] 演示开始：4 个线程 × 4 把锁，复现环形等待死锁
[     0 ms][tid=...] 死锁检测线程已启动（每 300ms 扫描一次等待图）
[     0 ms][tid=...] t4 尝试获取 mtx4
[     0 ms][tid=...] t4 持有 mtx4
...
[detector][tid=...] 第 1 次扫描：未发现死锁
  当前等待图（有向图）的边：
    锁[mtx1] --持有者--> 线程[t1]
    锁[mtx2] --持有者--> 线程[t2]
    锁[mtx3] --持有者--> 线程[t3]
    锁[mtx4] --持有者--> 线程[t4]
...
[  1014 ms][tid=...] t4 尝试获取 mtx1
[  1014 ms][tid=...] t1 尝试获取 mtx2
[  1015 ms][tid=...] t3 尝试获取 mtx4
[  1015 ms][tid=...] t2 尝试获取 mtx3
[detector][tid=...] 第 4 次扫描：发现 1 个死锁环路！
  死锁环路：线程[t1] --等待--> 锁[mtx2] --持有者--> 线程[t2] --等待--> 锁[mtx3] --持有者--> 线程[t3] --等待--> 锁[mtx4] --持有者--> 线程[t4] --等待--> 锁[mtx1] --持有者--> 线程[t1]
[  1205 ms][tid=...] 主线程收到通知：检测线程已发现死锁
[  1205 ms][tid=...] 主线程调用 abortAllWaiters() 解除阻塞
[  1206 ms][tid=...] t3 等待 mtx4 被中止，释放 mtx3
[  1206 ms][tid=...] t3 退出
...
[  1206 ms][tid=...] 演示结束
```

---

## 8. 构建与运行

只依赖 C++17 标准库线程设施，无第三方库；Linux 与 Windows 的 CMake 命令相同。

```bash
cd deadlock_detect
cmake -S . -B build
cmake --build build -j
./build/deadlock_detect_demo
```

- `CMakeLists.txt` 使用 `project(deadlock_detect_demo LANGUAGES CXX)`，编译
  `main.cpp`、`DeadlockDetector.cpp`、`DirectedGraph.cpp`、`TrackedMutex.cpp`；
- `find_package(Threads REQUIRED)` 并链接 `Threads::Threads`；
- GCC/Clang 下添加 `-Wall -Wextra -pthread`；MSVC 下添加 `/utf-8`（源码与注释
  为 UTF-8）；
- Windows 下若使用 Visual Studio 多配置生成器，构建和运行时按需加
  `--config <Config>`（如 `--config Debug`）。

---

## 9. 调试记录：首次运行修复的问题

代码写完首次编译运行后出现“检测线程无任何扫描输出、主线程 5s 超时、结束时
`terminate called without an active exception`”的现象，定位与修复如下：

| 位置 | 原问题 | 修复 |
|------|--------|------|
| `DeadlockDetector::start()` | 启动检测线程前误写 `running_.store(false)`，`loop()` 立即退出，检测线程从未扫描 | 改为 `running_.store(true)` |
| `DirectedGraph::addEdge()` | 去重条件取反：`find(...) == end()` 时反而 `return false`，导致任何新边都加不进图 | 改为 `!= end()` 时返回 `false`（边已存在），否则插入 |
| `DeadlockDetector::stop()` | `running_` 为 `false` 时直接 `return`，`thread_` 保持 joinable；析构时 `std::thread` 析构函数触发 `std::terminate` | 去掉提前返回，只要 `thread_.joinable()` 就 `join()` |
| `DeadlockDetector::onLockWait()` | 清理旧等待边时误删新传入的 `lockId`，而不是旧的 `nodeinfo.waitFor` | 改为 `removeEdge(threadId, nodeinfo.waitFor)` |

修复后运行稳定：检测线程按 300ms 周期输出等待图，约 1.2s 报告 1 个死锁环路，
主线程中止等待者后全部线程正常退出，无 `terminate`。

---

## 10. 注意事项与已知限制（学习用途）

- **单实例锁假设**：只处理互斥锁这类单实例资源，有向环即死锁；不处理可重入
  资源计数、读写锁、信号量等多实例场景。
- **每个进程一个检测器**：线程节点 ID 保存在 `thread_local g_currentThreadNode`
  中，学习版假设一个进程只有一个 `DeadlockDetector` 实例；多实例需要把绑定
  改成按检测器区分。
- **对象生命周期**：`TrackedMutex` 必须在 `DeadlockDetector` 之后创建、之前
  销毁；所有使用锁的工作线程必须在锁对象和检测器销毁前 join；`abortAllWaiters()`
  会一直保持中止状态，直到下一次 `start()` 重置。
- **锁节点的注销**：`TrackedMutex` 析构时只从 `lockWakers_` 移除唤醒回调，
  不从 `DirectedGraph` 删除顶点（删除顶点会导致编号变化）；演示中锁的生命周期
  覆盖整个检测过程。
- **有向图性能**：删边使用 `std::find + erase`，邻接表按边数线性扫描，适合学习
  与小规模演示，不追求大规模图性能；`findCycles()` 只报告 DFS 回边构成的简单环。
- **检测语义**：检测依赖 `TrackedMutex` 的显式事件上报；直接使用原始
  `std::mutex` 或 `pthread_mutex_t` 的锁不会进入等待图，也不会被检测。
- **中止语义**：`abortAllWaiters()` 是演示用的“全局解除阻塞”，不是生产级的
  取消机制；被中止的线程需要检查 `lock()` 的返回值并自行释放已持有的锁。
- 本项目仅用于学习有向图、等待图与独立线程定时检测，不追求生产级吞吐、精度
  与容错。

---

## 11. 后续方向

- 有向图算法扩展：Tarjan 强连通分量、拓扑排序判环、环的规范化去重与可视化输出；
- 为 `DirectedGraph` 编写独立单元测试，覆盖自环、多环、多个不相交环、无效顶点
  和边的增删边界；
- 多实例资源死锁检测（银行家算法）与读写锁 / 条件变量等待关系建模；
- 死锁预防：全局锁顺序检查、按资源编号有序加锁；
- 检测到死锁后的恢复策略：选择牺牲线程、回滚并释放其持有的锁；
- 用 `LD_PRELOAD` / `dlsym` hook `pthread_mutex_lock/unlock`（参考 `deadlock.c`
  里的草稿）替代 `TrackedMutex` 包装，在不改业务代码的前提下采集等待图；
- 使用 ASan / TSan 检查并发路径，并补充 `stop()` / `start()`、超时中止等边界测试。
