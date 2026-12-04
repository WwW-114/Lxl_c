#ifndef LFQ_SPINLOCK_HPP
#define LFQ_SPINLOCK_HPP

#include <atomic>

namespace lfq {
  class SpinLock {
  public:
    SpinLock() = default;
    SpinLock(const SpinLock&) = delete;
    SpinLock& operator=(const SpinLock&) = delete;

    void lock() noexcept {
      bool expected = false;

      while (!locked_.compare_exchange_weak(expected, true,
            std::memory_order_acquire, std::memory_order_relaxed)) {
        expected = false;

        while(locked_.load(std::memory_order_relaxed)) {}
      }
    }

    void unlock() noexcept {
      locked_.store(false, std::memory_order_release);
    }

    bool try_lock() noexcept {
      bool expected = false;
      return locked_.compare_exchange_strong(expected, true,
                                             std::memory_order_acquire, std::memory_order_relaxed);
    }

  private:
    std::atomic<bool> locked_{false};
  };
}

#endif
