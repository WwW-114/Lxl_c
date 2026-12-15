#ifndef DEADLOCK_DETECT_TRACKED_MUTEX_H
#define DEADLOCK_DETECT_TRACKED_MUTEX_H

#include "DeadlockDetector.h"

#include <condition_variable>
#include <mutex>
#include <string>

namespace deadlock {

// ============================================================
// 可被死锁检测器追踪的互斥锁（学习用途，非生产级）
//
// 它把“等待 / 持有”事件登记到 DeadlockDetector 的有向图中：
//
//   lock():
//     1. 确保当前线程已在线程表里注册；
//     2. 锁空闲：直接持有，并在图中添加边 锁 --持有者--> 线程；
//     3. 锁被占用：
//          - 先在图中添加边 线程 --等待--> 锁；
//          - 阻塞在条件变量上等待；
//          - 正常拿到锁：删除等待边，添加持有边；
//          - 被 abortAllWaiters() 中止：删除等待边并返回 false。
//
//   unlock():
//     先在图中删除边 锁 --持有者--> 线程，再唤醒一个等待者。
//
// 为什么用 std::mutex + std::condition_variable 而不是直接包装
// std::mutex：
//   - 等待者可以被中止，演示结束时死锁线程能从 lock() 返回 false
//     并释放第一把锁，程序可以优雅退出；
//   - 同时能清楚地看到“登记等待边 -> 睡眠 -> 拿到锁后改边”的过程。
//
// 使用约定：
//   - 不支持递归加锁、超时加锁、读写锁；
//   - 锁对象必须在检测器之前构造、最后析构；
//   - 每个线程使用本锁前可调用 detector.registerCurrentThread()
//     登记名字，否则会被自动登记为 unnamed。
// ============================================================
  class TrackedMutex {
  public:
    TrackedMutex(DeadlockDetector& detector, const std::string& name);
    ~TrackedMutex();

    TrackedMutex(const TrackedMutex&) = delete;
    TrackedMutex& operator=(const TrackedMutex&) = delete;
    TrackedMutex(TrackedMutex&&) = delete;
    TrackedMutex& operator=(TrackedMutex&&) = delete;

    // 阻塞获取锁；返回 false 表示等待被检测器中止（没有拿到锁）
    bool lock();

    // 非阻塞尝试获取锁
    bool tryLock();

    void unlock();

    int id() const { return lockId_; }
    const std::string& name() const { return name_; }
    
  private:
    void wakeWaiters();

    DeadlockDetector &detector_;
    int lockId_;
    std::string name_;

    std::mutex mutex_;
    std::condition_variable cv_;
    bool locked_ = false;
  };

}

#endif
