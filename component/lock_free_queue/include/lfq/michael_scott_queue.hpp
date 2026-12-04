#ifndef LFQ_MICHAEL_SCOTT_QUEUE_HPP
#define LFQ_MICHAEL_SCOTT_QUEUE_HPP

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#include "lfq/spinlock.hpp"

namespace lfq {
  
  template <typename T>
  class MichaelScottQueue {
  public:
    MichaelScottQueue() {
      Node *dummy = new Node();
      head_.store(dummy, std::memory_order_relaxed);
      tail_.store(dummy, std::memory_order_relaxed);
    }

    ~MichaelScottQueue() {
      Node *node = head_.load(std::memory_order_relaxed);

      while(node != nullptr) {
        Node *next = node->next.load(std::memory_order_relaxed);
        delete node;
        node = next;
      }

      for(Node *retire : retired_) {
        delete retire;
      }
    }

    MichaelScottQueue(const MichaelScottQueue&) = delete;
    MichaelScottQueue& operator=(const MichaelScottQueue&) = delete;
    
    void push (T value) {
      Node *node = new Node(std::move(value));

      for(; ;) {
        Node *tail = tail_.load(std::memory_order_acquire);
        Node *next = tail->next.load(std::memory_order_acquire);

        if(tail != tail_.load(std::memory_order_acquire)) {
          continue;
        }

        if(next == nullptr) {
          if(tail->next.compare_exchange_weak(next, node,
                                              std::memory_order_acq_rel, std::memory_order_acquire)) {
            tail_.compare_exchange_strong(tail, node,
                                          std::memory_order_acq_rel, std::memory_order_acquire);
            return;
          }
        } else {
          tail_.compare_exchange_strong(tail, next,
                                        std::memory_order_acq_rel, std::memory_order_acquire);
        }
      }
    }

    bool try_pop (T &out) {
      for(; ;) {    
        Node *head = head_.load(std::memory_order_acquire);
        Node *next = head->next.load(std::memory_order_acquire);
        Node *tail = tail_.load(std::memory_order_acquire);

        if(head != head_.load(std::memory_order_acquire)) {
          continue;
        }

        if(head == tail) {
          if(next == nullptr) {
            return false;
          }

          tail_.compare_exchange_strong(tail, next,
                                        std::memory_order_acq_rel, std::memory_order_acquire);
        } else {
          if(head_.compare_exchange_weak(head, next,
                                         std::memory_order_acq_rel, std::memory_order_acquire)) {
            out = std::move(*next->value);
            next->value.reset();
            retire(head);
            return true;
          }
        }
      }
    }
     
  private:
    struct Node {
      std::optional<T> value;
      std::atomic<Node*> next{nullptr};

      Node() = default;
      explicit Node (T v) : value(std::move(v)) {}
    };

    void retire (Node *node) {
      std::lock_guard<SpinLock> guard(retire_lock_);
      retired_.push_back(node);
    }
    
    alignas(64) std::atomic<Node*> head_{nullptr};
    alignas(64) std::atomic<Node*> tail_{nullptr};

    SpinLock retire_lock_;
    std::vector<Node*> retired_;
  };
}

#endif
