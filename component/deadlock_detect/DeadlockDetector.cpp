#include "DeadlockDetector.h"

#include <cassert>
#include <iostream>
#include <sstream>
#include <utility>

namespace {

// 当前线程的线程节点 ID。
// 学习版简化：假设一个进程里只有一个 DeadlockDetector 实例。
thread_local int g_currentThreadNode = -1;

} // namespace

namespace deadlock {

  DeadlockDetector::DeadlockDetector(std::chrono::milliseconds scanInterval)
      : scanInterval_(scanInterval.count() > 0 ? scanInterval
                                               : std::chrono::milliseconds(1)) {}

  DeadlockDetector::~DeadlockDetector() {
      stop();
  }

  void DeadlockDetector::start() {
    std::lock_guard<std::mutex> lock(lifecycleMutex_);

    if (running_.load(std::memory_order_acquire)) {
      return;
    }
    
    {
      std::lock_guard<std::mutex> lock(detectMutex_);
      deadlockDetected_.store(false, std::memory_order_release);
    }
    aborted_.store(false, std::memory_order_release);

    running_.store(true, std::memory_order_release);
    thread_ = std::thread(&DeadlockDetector::loop, this);
  }

  void DeadlockDetector::stop() {
    std::lock_guard<std::mutex> lock(lifecycleMutex_);

    {
      std::lock_guard<std::mutex> lock(sleepMutex_);
      running_.store(false, std::memory_order_release);
      sleepCv_.notify_all();
    }

    if (thread_.joinable()) {
      thread_.join();
    }
  }

  void DeadlockDetector::loop() {
    while (running_.load(std::memory_order_acquire)) {
      {
        std::unique_lock<std::mutex> lock(sleepMutex_);
        if (sleepCv_.wait_for(lock, scanInterval_, [this] {
            return !running_.load(std::memory_order_acquire);
                              })) {
          break;
        }
      }

      if (!running_.load(std::memory_order_acquire)) {
        break;
      }

      detectOnce();
    }
  }

  int DeadlockDetector::registerThread(const std::string& name) {
    std::lock_guard<std::mutex> lock(tableMutex_);
    return addNodeLocked(NodeKind::Thread, name);
  }

  int DeadlockDetector::registerCurrentThread(const std::string& name) {
    const int id = registerThread(name);
    g_currentThreadNode = id;
    return id;
  }

  int DeadlockDetector::ensureCurrentThread() {
    if (g_currentThreadNode < 0) {
        return registerCurrentThread("unnamed");
    }
    return g_currentThreadNode;
  }

  int DeadlockDetector::currentThreadNodeId() const {
    return g_currentThreadNode;
  }

  int DeadlockDetector::registerLock(const std::string& name,
                                   std::function<void()> waker) {
    std::lock_guard<std::mutex> lock(tableMutex_);
    const int id = addNodeLocked(NodeKind::Lock, name);
    lockWakers_.emplace(id, std::move(waker));
    return id;
  }

  void DeadlockDetector::unregisterLock(int lockId) {
    std::lock_guard<std::mutex> lock(tableMutex_);
    lockWakers_.erase(lockId);
  }

  void DeadlockDetector::onLockWait(int threadId, int lockId) {
    std::lock_guard<std::mutex> lock(tableMutex_);

    NodeInfo &nodeinfo = nodes_[static_cast<std::size_t>(threadId)];
    if (nodeinfo.waitFor != -1) {
      graph_.removeEdge(threadId, nodeinfo.waitFor);
    }

    nodeinfo.waitFor = lockId;
    graph_.addEdge(threadId, lockId);
  }

  void DeadlockDetector::onLockWaitCancelled(int threadId, int lockId) {
    std::lock_guard<std::mutex> lock(tableMutex_);

    NodeInfo &nodeinfo = nodes_[static_cast<std::size_t>(threadId)];

    if (nodeinfo.waitFor == lockId) {
      graph_.removeEdge(threadId, lockId);
      nodeinfo.waitFor = -1;
    }
  }

  void DeadlockDetector::onLockAcquired(int threadId, int lockId) {
    std::lock_guard<std::mutex> lock(tableMutex_);

    NodeInfo &threadnode = nodes_[static_cast<std::size_t>(threadId)];
    if (threadnode.waitFor != -1) {
      graph_.removeEdge(threadId, threadnode.waitFor);
      threadnode.waitFor = -1;
    }

    NodeInfo &locknode = nodes_[static_cast<std::size_t>(lockId)];
    if (locknode.owner != -1) {
      graph_.removeEdge(lockId, locknode.owner);
    }

    locknode.owner = threadId;
    graph_.addEdge(lockId, threadId);
  }

  void DeadlockDetector::onLockReleased(int threadId, int lockId) {
    std::lock_guard<std::mutex> lock(tableMutex_);
    NodeInfo &nodeinfo = nodes_[static_cast<std::size_t>(lockId)];

    if (nodeinfo.owner == threadId) {
      graph_.removeEdge(lockId, threadId);
      nodeinfo.owner = -1;
    }
  }

  void DeadlockDetector::abortAllWaiters() {
    aborted_.store(true, std::memory_order_release);

    std::vector<std::function<void()>> wakers;

    {
      std::lock_guard<std::mutex> lock(tableMutex_);
      wakers.reserve(lockWakers_.size());
      for(const auto &entry : lockWakers_) {
        wakers.push_back(entry.second);
      }
    }

    for(const auto &waker : wakers) {
      if (waker) {
        waker();
      }
    }
  }

  bool DeadlockDetector::waitForDeadlock(std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(detectMutex_);
    return detectCv_.wait_for(lock, timeout, [this] {
        return deadlockDetected_.load(std::memory_order_acquire);
    });
  }

  bool DeadlockDetector::deadlockDetected() const {
    return deadlockDetected_.load(std::memory_order_acquire);
  }

  bool DeadlockDetector::detectOnce() {
    const std::size_t scanNo = scanCount_.fetch_add(1, std::memory_order_relaxed) + 1;

    Snapshot snapshot = takeSnapshot();

    std::vector<std::vector<int>> cycles = snapshot.graph.findCycles();

    formatAndPrint(snapshot, cycles, scanNo);

    if (!cycles.empty()) {
      {
        std::lock_guard<std::mutex> lock(detectMutex_);
        deadlockDetected_.store(true, std::memory_order_release);
      }
      detectCv_.notify_all();
      return true; 
    }
    return false;
  }

  int DeadlockDetector::addNodeLocked(NodeKind kind, const std::string &name) {
    const int graphNodeId = graph_.addNode();
    nodes_.emplace_back(kind, name);
    assert(graphNodeId == static_cast<int>(nodes_.size()) - 1);
    return graphNodeId;
  }

  DeadlockDetector::Snapshot DeadlockDetector::takeSnapshot() {
    std::lock_guard<std::mutex> lock(tableMutex_);

    Snapshot snapshot;
    snapshot.graph = graph_;
    snapshot.nodes = nodes_;
    return snapshot;
  }

  void DeadlockDetector::formatAndPrint(
    const Snapshot& snapshot,
    const std::vector<std::vector<int>>& cycles,
    std::size_t scanNo) {
    const std::vector<NodeInfo>& nodes = snapshot.nodes;
    const DirectedGraph& graph = snapshot.graph;

    auto nodeLabel = [&nodes](int nodeId) -> std::string {
        const NodeInfo& node = nodes[static_cast<std::size_t>(nodeId)];
        return std::string(node.kind == NodeKind::Thread ? "线程[" : "锁[") +
               node.name + "]";
    };

    auto edgeLabel = [&nodes](int from) -> const char* {
        return nodes[static_cast<std::size_t>(from)].kind == NodeKind::Thread
                   ? "等待"
                   : "持有者";
    };

    std::ostringstream oss;
    oss << "[detector][tid=" << std::this_thread::get_id() << "] 第 " << scanNo
        << " 次扫描：";

    if (cycles.empty()) {
        oss << "未发现死锁";

        // 打印当前图中存在的边，方便观察有向图逐步形成环的过程
        bool hasEdge = false;
        const int n = graph.nodeCount();
        for (int u = 0; u < n; ++u) {
            for (int to : graph.neighbors(u)) {
                if (!hasEdge) {
                    oss << "\n  当前等待图（有向图）的边：";
                    hasEdge = true;
                }
                oss << "\n    " << nodeLabel(u) << " --" << edgeLabel(u)
                    << "--> " << nodeLabel(to);
            }
        }
    } else {
        oss << "发现 " << cycles.size() << " 个死锁环路！";

        for (const auto& cycle : cycles) {
            oss << "\n  死锁环路：";
            for (std::size_t i = 0; i < cycle.size(); ++i) {
                const int from = static_cast<int>(cycle[i]);
                const int to =
                    static_cast<int>(cycle[(i + 1) % cycle.size()]);

                oss << nodeLabel(from) << " --" << edgeLabel(from) << "--> ";
                if (i + 1 == cycle.size()) {
                    oss << nodeLabel(to);
                }
            }
        }
    }

    std::lock_guard<std::mutex> lock(outputMutex_);
    std::cout << oss.str() << std::endl;
  }
}
