#ifndef LFQ_MPMC_BOUNDED_RING_HPP
#define LFQ_MPMC_BOUNDED_RING_HPP

#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <memory>
#include <utility>

namespace lfq {
  // 有界 MPMC 环形队列（Dmitry Vyukov 的经典设计）。
  //
  // 每个槽维护一个 seq 序号，它同时是状态和版本号：
  //   seq == pos             槽空，等待位置 pos 的生产者
  //   seq == pos + 1         槽已写入，等待位置 pos 的消费者
  //   seq == pos + capacity  槽已取走，等待下一轮的生产者复用
  // 因为 seq 单调增长、永不回到旧值，这个算法天然免疫 ABA。
  template <typename T>
  class MpmcBoundedRing {
  public:
    explicit MpmcBoundedRing (size_t capacity)
    : capacity_(capacity),
      buffer_(std::make_unique<Cell[]>(capacity)) {
      assert(capacity >= 2);
      for(std::size_t i  = 0; i < capacity_; ++i) {
        buffer_[i].seq.store(i, std::memory_order_relaxed);
      }
    }

    MpmcBoundedRing(const MpmcBoundedRing&) = delete;
    MpmcBoundedRing& operator=(const MpmcBoundedRing&) = delete;
    
    bool try_push (T value) {
      std::size_t pos = enquque_.load(std::memory_order_relaxed);
      Cell *cell = nullptr;

      for(; ;) {
        cell = &buffer_[pos % capacity_];
        const std::size_t seq = cell->seq.load(std::memory_order_acquire);
        const std::intptr_t diff = static_cast<intptr_t>(seq) - static_cast<intptr_t>(pos);

        if(diff == 0) {
          if(enquque_.compare_exchange_weak(pos, pos + 1,
                                            std::memory_order_relaxed, std::memory_order_relaxed)) {
            break;
          }
        } else if(diff < 0) {
          return false;
        } else {
          pos = enquque_.load(std::memory_order_relaxed);
        }
      }

      cell->value.emplace(std::move(value));

      cell->seq.store(pos + 1, std::memory_order_release);
      return true;
    }

    bool try_pop (T &out) {
      std::size_t pos = dequque_.load(std::memory_order_relaxed);
      Cell *cell = nullptr;

      for (; ;) {
        cell = &buffer_[pos % capacity_];
        const std::size_t seq = cell->seq.load(std::memory_order_acquire);
        const std::intptr_t diff = static_cast<intptr_t>(seq) - static_cast<intptr_t>(pos + 1);

        if (diff == 0) {
          if(dequque_.compare_exchange_weak(pos, pos + 1,
                                            std::memory_order_relaxed, std::memory_order_relaxed)) {
            break;
          }
        } else if (diff < 0) {
          return false;
        } else {
          pos = dequque_.load(std::memory_order_relaxed);
        }
      }

      out = std::move(*cell->value);
      cell->value.reset();

      cell->seq.store(pos + capacity_, std::memory_order_release);
      return true;
    }
    
    std::size_t capacity () const noexcept { return capacity_; }
  private:
    struct Cell {
      std::atomic<std::size_t> seq{0};
      std::optional<T> value; 
    };

    const std::size_t capacity_;
    std::unique_ptr<Cell[]> buffer_;

    alignas(64) std::atomic<std::size_t> enquque_{0}; 
    alignas(64) std::atomic<std::size_t> dequque_{0};
  }; 
}

#endif
