#ifndef TIMER_TIMER_SCHEDULER_H
#define TIMER_TIMER_SCHEDULER_H

#include "TimeWheel.h"
#include "threadpool.h"   // 复用 component/threadpool 中的 C 线程池

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>

namespace timer {

// ============================================================
// 多线程定时器调度器（复用手写 C 线程池）
//
// 线程模型（1 个事件线程 + N 个线程池工作线程）：
//
//     timerfd（周期 = tick）
//         │ 到期可读
//         ▼
//   epoll_wait（事件线程）
//         │ read 出到期次数
//         ▼
//   TimeWheel::tick()  →  取出到期任务
//         │
//         ▼
//   threadpool_add()  →  C 线程池工作线程执行用户回调
//
// 说明：
//   - timerfd 负责“驱动时间前进”（CLOCK_MONOTONIC，不受系统改时间影响）；
//   - 时间轮负责“判断哪些定时器到期”；
//   - C 线程池负责“在哪里执行回调”，慢回调不会阻塞时间轮推进；
//   - eventfd 用于 stop() 唤醒阻塞在 epoll_wait 的事件线程。
//
// 注意（学习用途，非生产级）：
//   - 回调并发执行，周期定时器相邻两次回调可能重叠；
//   - 计时精度受 tick 粒度限制（默认 100ms）；
//   - 进程挂起后恢复时，会按 timerfd 记录的到期次数追赶（catch-up）；
//   - C 线程池的队列有界，队列满时 threadpool_add 会阻塞投递方
//     （这里是事件线程），因此 queueCapacity 不宜设置太小。
// ============================================================
  class TimerScheduler {
  public:
    using TimerId = TimeWheel::TimerId;
    using Task = TimeWheel::Task;

    explicit TimerScheduler(
        std::size_t slotCount = 60,
        std::chrono::milliseconds tick = std::chrono::milliseconds(100),
        std::size_t workerThreads = 4,
        std::size_t queueCapacity = 4096);
    ~TimerScheduler();

    TimerScheduler(const TimerScheduler&) = delete;
    TimerScheduler& operator=(const TimerScheduler&) = delete;
    TimerScheduler(TimerScheduler&&) = delete;
    TimerScheduler& operator=(TimerScheduler&&) = delete;

    // 启动事件线程；重复调用无副作用
    void start();

    // 停止事件线程并关闭 fd；可从任意线程调用（包括定时器回调）
    void stop();

    // 以下接口线程安全，可从任意线程（包括回调内部）调用
    TimerId addTimer(std::chrono::milliseconds delay, Task task);
    TimerId addRepeatingTimer(std::chrono::milliseconds interval, Task task);
    bool cancelTimer(TimerId id);

    bool isRunning() const { return running_.load(); }

    std::size_t pendingCount() const { return wheel_.pendingCount(); }
    
  private:
    void eventLoop();
    void handleExpirations(std::uint64_t count);
    void closeFds();

    void submitTask(Task task);

    TimeWheel wheel_;
    threadpool_t *pool_ = nullptr;

    int timerfd_ = -1;
    int epollfd_ = -1;
    int eventfd_ = -1;

    std::thread loopThread_;
    std::atomic<bool> running_{false};

    std::mutex lifecycleMutex_;
  };
}

#endif
