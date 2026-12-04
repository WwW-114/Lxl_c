#ifndef LFQ_SPSC_RING_HPP
#define LFQ_SPSC_RING_HPP

#include <cassert>
#include <optional>
#include <utility>
#include <cstddef>
#include <atomic>
#include <memory>

namespace lfq {
  // 单生产者 / 单消费者有界环形队列。
  //
  // 这是全套实现里唯一不需要 CAS 的队列：
  //   head_ 只有生产者写，tail_ 只有消费者写；
  //   各自读对方的索引用 acquire，写自己的索引用 release。
  // 数据槽本身是普通对象，靠索引上的 release/acquire 建立 happens-before。
  template <typename T>
  class SpscRingQueue {
  public:
    explicit SpscRingQueue (std::size_t capacity)
      : capacity_(capacity), mask_(capacity - 1),
      buffer_(std::make_unique<std::optional<T>[]>(capacity)) {
        assert(capacity >= 2 && (capacity & (capacity - 1)) == 0);
    }

    SpscRingQueue(const SpscRingQueue&) = delete;
    SpscRingQueue& operator=(const SpscRingQueue&) = delete;

    bool try_push (T value) {
      const std::size_t head = head_.load(std::memory_order_relaxed);
      const std::size_t tail = tail_.load(std::memory_order_acquire);

      if(head - tail + 1 >= capacity_) {
        return false;
      }

      buffer_[head & mask_].emplace(std::move(value));

      head_.store(head + 1, std::memory_order_release);
      return true;
    }

    bool try_pop (T &out) {
      const std::size_t tail = tail_.load(std::memory_order_relaxed);
      const std::size_t head = head_.load(std::memory_order_acquire);

      if(tail == head) {
        return false;
      }

      out = std::move(*buffer_[tail & mask_]);
      buffer_[tail & mask_].reset();

      tail_.store(tail + 1, std::memory_order_release);
      return true;
    }

    std::size_t capacity() const noexcept { return capacity_; } 
    
  private:
    const std::size_t capacity_;
    const std::size_t mask_;
    std::unique_ptr<std::optional<T>[]> buffer_;

    alignas(64) std::atomic<std::size_t> head_{0};
    alignas(64) std::atomic<std::size_t> tail_{0};
  };
}

#endif
