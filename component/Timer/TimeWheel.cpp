#include "TimeWheel.h"

#include <iterator>
#include <utility>

namespace timer {
  TimeWheel::TimeWheel(std::size_t slotCount, std::chrono::milliseconds tick)
              : slotCount_(slotCount == 0 ? 1 : slotCount),
                tick_(tick.count() > 0 ? tick : std::chrono::milliseconds(1)) {
                  slots_.resize(slotCount_);
                }

  TimeWheel:: TimerId TimeWheel::addTimer(std::chrono::milliseconds delay, Task task) {
    std::lock_guard<std::mutex> lock(mutex_);
    return insertLocked(delay, std::chrono::milliseconds(0), std::move(task), false);
  }

  TimeWheel:: TimerId TimeWheel::addRepeatingTimer(std::chrono::milliseconds interval, Task task) {
    std::lock_guard<std::mutex> lock(mutex_);

    if (interval.count() <= 0) {
      interval = tick_;
    }

    return insertLocked(interval, interval, std::move(task), true);
  }

  bool TimeWheel::cancelTimer(TimerId id) {
    std::lock_guard<std::mutex> lock(mutex_);

    auto it = activeTimers_.find(id);
    if (it == activeTimers_.end()) {
      return false;
    }

    auto node = it->second;
    activeTimers_.erase(it);
    slots_[node->slotIndex].erase(node->pos);
    return true;
  }

  std::vector<TimeWheel::Task> TimeWheel::tick() {
    std::vector<Task> expired;

    std::lock_guard<std::mutex> lock(mutex_);

    currentSlot_ = (currentSlot_ + 1) % slotCount_;
    Slot& slot = slots_[currentSlot_];

    std::vector<TimerNodePtr> due;
    for(auto it = slot.begin(); it != slot.end(); ) {
      TimerNodePtr node = *it;

      if (node->rounds > 0) {
        node->rounds--;
        it++;
      } else {
        it = slot.erase(it);
        due.push_back(node);
      }
    }

    for (const TimerNodePtr &node : due) {
      expired.push_back(node->task);

      if (!node->repeat) {
        activeTimers_.erase(node->id);
        continue;
      }

      const std::size_t ticks = toTicksLocked(node->interval);
      node->slotIndex = (currentSlot_ + ticks) % slotCount_;
      node->rounds = (ticks - 1) / slotCount_;

      Slot& target = slots_[node->slotIndex];
      target.push_back(node);
      node->pos = std::prev(target.end());
    }
    
    return expired;
  }

  std::size_t TimeWheel::pendingCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return activeTimers_.size();
  }

  TimeWheel::TimerId TimeWheel::insertLocked(std::chrono::milliseconds delay,
                                           std::chrono::milliseconds interval,
                                           Task task,
                                           bool repeat) {
    const std::size_t ticks = toTicksLocked(delay);

    auto node = std::make_shared<TimerNode>();
    node->id = nextId_++;
    node->interval = interval;
    node->repeat = repeat;
    node->task = std::move(task);
    node->slotIndex = (currentSlot_ + ticks) % slotCount_;
    node->rounds = (ticks - 1) / slotCount_;

    Slot& slot = slots_[node->slotIndex];
    slot.push_back(node);
    node->pos = std::prev(slot.end());

    activeTimers_[node->id] = node;
    return node->id;
  }

  std::size_t TimeWheel::toTicksLocked(std::chrono::milliseconds delay) const {
    if (delay.count() <= 0) {
      return 1;
    }

    const auto tickMs = tick_.count();

    return static_cast<std::size_t>((delay.count() + tickMs - 1) / tickMs);
  }
}
