#ifndef TIMER_TIME_WHEEL_H
#define TIMER_TIME_WHEEL_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace timer {
  // ============================================================
// 时间轮（Time Wheel）
//
// 结构：
//   - slotCount 个槽位排成一个环，时间每前进一个 tick，
//     当前槽位向后移动一格；
//   - 每个槽位上挂一条链表，存放落在该槽位上的定时器节点；
//   - 节点的 rounds 表示“还需要转多少圈才触发”：
//       * 延迟不足一圈时 rounds == 0，到达槽位即触发；
//       * 延迟超过一圈时，每次经过该槽位 rounds 减 1，
//         减到 0 的那个 tick 才真正触发。
//
// 插入位置与圈数：
//   设延迟折算为 ticks 个 tick，槽位数为 N，当前槽位为 cur：
//       slotIndex = (cur + ticks) % N
//       rounds    = (ticks - 1) / N
//   tick() 中的规则是“rounds > 0 则先减 1 并保留，否则触发”，
//   代入可以验证：无论 ticks 是否超过一圈，定时器都会恰好在
//   第 ticks 次 tick 时触发（ticks >= 1）。
//
// 线程安全：
//   - 所有公开接口内部用 mutex_ 保护，可被任意线程调用；
//   - tick() 只“收集”到期回调，返回后由调用者在锁外执行，
//     避免持锁执行用户代码导致死锁；
//   - 回调可能在线程池中并发执行，周期定时器相邻两次回调
//     不保证串行（学习用途，不做生产级保证）。
// ============================================================

  class TimeWheel {
  public:
    using TimerId = std::uint64_t;
    using Task = std::function<void()>;

    explicit TimeWheel(std::size_t slotCount = 60,
                          std::chrono::milliseconds tick = std::chrono::milliseconds(100));
    ~TimeWheel() = default;

    TimeWheel(const TimeWheel&) = delete;
    TimeWheel& operator=(const TimeWheel&) = delete;
    TimeWheel(TimeWheel&&) = delete;
    TimeWheel& operator=(TimeWheel&&) = delete;

    // 添加一次性定时器：delay 之后触发一次
    TimerId addTimer(std::chrono::milliseconds delay, Task task);

    // 添加周期定时器：每隔 interval 触发一次，直到 cancelTimer
    TimerId addRepeatingTimer(std::chrono::milliseconds interval, Task task);

    // 取消定时器：成功返回 true；
    // 若定时器已经触发、已过期或已被取消，返回 false
    bool cancelTimer(TimerId id);

    // 时间轮前进一个 tick，返回本周期的所有到期任务。
    // 返回的任务由调用者在锁外执行。
    std::vector<Task> tick();

    std::size_t slotCount() const { return slotCount_; }
    std::chrono::milliseconds tickInterval() const { return tick_; }

    // 当前尚未触发的定时器数量（包括周期定时器）
    std::size_t pendingCount() const;
    
  private:
    struct TimerNode;
    using TimerNodePtr = std::shared_ptr<TimerNode>;
    using Slot = std::list<TimerNodePtr>;

    struct TimerNode {
      TimerId id = 0;
      Task task;
      bool repeat = false;
      std::size_t slotIndex;
      std::size_t rounds = 0;
      std::chrono::milliseconds interval{0}; // 周期定时器的触发间隔
      Slot::iterator pos; // 在槽链表中的位置（O(1) 删除）
    };

    // 下面两个函数调用前必须已经持有 mutex_
    TimerId insertLocked(std::chrono::milliseconds delay, std::chrono::milliseconds interval,
                          Task task, bool repeat);

    std::size_t toTicksLocked(std::chrono::milliseconds delay) const;

    std::size_t slotCount_;
    std::chrono::milliseconds tick_;
    std::vector<Slot> slots_;
    std::unordered_map<TimerId, TimerNodePtr> activeTimers_;
    std::size_t currentSlot_ = 0; // 最近一次处理过的槽位
    TimerId nextId_ = 1;
    mutable std::mutex mutex_;    
  };   
}

#endif
