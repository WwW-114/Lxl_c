#ifndef DEADLOCK_DETECT_DEADLOCK_DETECTOR_H
#define DEADLOCK_DETECT_DEADLOCK_DETECTOR_H

#include "DirectedGraph.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace deadlock {

// ============================================================
// 死锁检测器（学习用途，非生产级）
//
// 职责划分：
//   - DirectedGraph 只负责有向图本身（顶点、邻接表、增删边、DFS 找环）；
//   - DeadlockDetector 负责业务语义：线程/锁节点的元数据、等待边与持有边的
//     更新规则、以及独立的定时检测线程。
//
// 关系图模型：
//   - 线程节点 --等待--> 锁节点     （线程正在等待某把锁）
//   - 锁节点   --持有者--> 线程节点 （锁当前被某线程持有）
//
// 线程模型：
//
//   工作线程（lock/unlock 时更新图）
//        │  onLockWait / onLockAcquired / onLockReleased
//        ▼
//   DeadlockDetector 的关系表（tableMutex_ 同时保护 graph_ 与 nodes_）
//        ▲
//        │  定时拷贝快照，再在锁外调用 DirectedGraph::findCycles()
//   检测线程（独立线程，按 scanInterval 周期运行）
//
// 说明：
//   - 检测线程先在 tableMutex_ 内拷贝“图 + 元数据”快照，再在表锁外找环，
//     避免长时间阻塞工作线程；
//   - 图顶点与 nodes_ 元数据按下标一一对应：nodes_[id] 描述顶点 id 的业务信息；
//   - 工作线程建议先调用 registerCurrentThread() 登记名字，
//     若未登记，TrackedMutex 会自动登记为 unnamed；
//   - abortAllWaiters() 用于演示结束时唤醒所有阻塞在
//     TrackedMutex::lock() 上的线程，让它们返回 false 并优雅退出；
//   - 只处理单实例互斥锁的等待图检测，不涉及多实例资源、读写锁等。
// ============================================================
   class DeadlockDetector {
   public:
      explicit DeadlockDetector(
        std::chrono::milliseconds scanInterval = std::chrono::milliseconds(300));
    ~DeadlockDetector();

    DeadlockDetector(const DeadlockDetector&) = delete;
    DeadlockDetector& operator=(const DeadlockDetector&) = delete;
    DeadlockDetector(DeadlockDetector&&) = delete;
    DeadlockDetector& operator=(DeadlockDetector&&) = delete;

    // 启动 / 停止独立检测线程；重复调用无副作用
    void start();
    void stop();

    // 注册一个线程节点，返回节点 ID
    int registerThread(const std::string& name);

    // 注册线程节点并把节点 ID 绑定到当前线程（thread_local）
    int registerCurrentThread(const std::string& name);

    // 当前线程若未注册则自动注册为 unnamed，返回线程节点 ID
    int ensureCurrentThread();

    // 当前线程绑定的线程节点 ID，未注册时返回 -1
    int currentThreadNodeId() const;

    // 注册 / 注销锁节点（由 TrackedMutex 构造与析构时调用）。
    // waker 用于 abortAllWaiters() 时唤醒该锁上等待线程的条件变量。
    int registerLock(const std::string& name, std::function<void()> waker);
    void unregisterLock(int lockId);

    // 以下接口由 TrackedMutex 调用，内部加锁更新有向图
    void onLockWait(int threadId, int lockId);
    void onLockWaitCancelled(int threadId, int lockId);
    void onLockAcquired(int threadId, int lockId);
    void onLockReleased(int threadId, int lockId);

    // 让所有等待中的 TrackedMutex 解除阻塞：置位 abort 标志并唤醒条件变量
    void abortAllWaiters();
    bool isAborted() const { return aborted_.load(std::memory_order_acquire); }

    // 阻塞等待检测线程发现第一次死锁；超时返回 false
    bool waitForDeadlock(std::chrono::milliseconds timeout);

    bool deadlockDetected() const;

    // 立即扫描一次（也可由外部手动调用）；返回是否发现环
    bool detectOnce();

    // 已完成的扫描次数
    std::size_t scanCount() const {
        return scanCount_.load(std::memory_order_relaxed);
    }
   private:
      enum class NodeKind {Thread, Lock};

      struct NodeInfo {
         NodeKind kind;
         std::string name;
         int waitFor; // 仅线程节点使用：正在等待的锁节点 ID，-1 表示未等待
         int owner;   // 仅锁节点使用：当前持有者的线程节点 ID，-1 表示空闲

         NodeInfo(NodeKind nodekind, const std::string &n)
                  : kind(nodekind), name(n), waitFor(-1), owner(-1) {}
      };

      struct Snapshot {
         DirectedGraph graph;
         std::vector<NodeInfo> nodes; 
      };

      // 要求调用方已持有 tableMutex_
      int addNodeLocked(NodeKind kind, const std::string& name);

      // 在 tableMutex_ 内拷贝图与元数据快照
      Snapshot takeSnapshot();

      // 检测线程主循环
      void loop();

      // 格式化并打印一次扫描结果
      void formatAndPrint(const Snapshot& snapshot,
                       const std::vector<std::vector<int>>& cycles,
                       std::size_t scanNo);

      std::chrono::milliseconds scanInterval_;

       mutable std::mutex tableMutex_;
       DirectedGraph graph_;
       std::vector<NodeInfo> nodes_;
       std::unordered_map<int, std::function<void()>> lockWakers_;

       std::mutex lifecycleMutex_;
       std::thread thread_;
       std::atomic<bool> running_{false};
       std::atomic<bool> aborted_{false};
       std::atomic<std::size_t> scanCount_{0};

       std::mutex sleepMutex_;
       std::condition_variable sleepCv_;

       std::mutex detectMutex_;
       std::condition_variable detectCv_;
       std::atomic<bool> deadlockDetected_{false};

       std::mutex outputMutex_;
   };
}

#endif
