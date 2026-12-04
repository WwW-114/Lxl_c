#include "lfq/michael_scott_queue.hpp"

#include <atomic>
#include <cstddef>
#include <iostream>
#include <memory>
#include <thread>
#include <vector>

#include "check.hpp"

int main() {
    using lfq::MichaelScottQueue;

    // 0. 单线程基本语义
    {
        MichaelScottQueue<int> queue;
        int value = 0;
        CHECK(!queue.try_pop(value));   // 空队列
        queue.push(42);
        CHECK(queue.try_pop(value));
        CHECK(value == 42);
        CHECK(!queue.try_pop(value));   // 再次为空
        std::cout << "MichaelScottQueue basic test passed\n";
    }

    // 1. MPMC：所有 id 恰好被消费一次
    constexpr int kProducers = 4;
    constexpr int kConsumers = 4;
    constexpr int kPerProducer = 25000;
    constexpr int kTotal = kProducers * kPerProducer;

    MichaelScottQueue<long> queue;

    std::unique_ptr<std::atomic<int>[]> seen(new std::atomic<int>[kTotal]);
    for (int i = 0; i < kTotal; ++i) {
        seen[i].store(0, std::memory_order_relaxed);
    }

    std::atomic<long> consumed{0};

    std::vector<std::thread> producers;
    producers.reserve(kProducers);
    for (int p = 0; p < kProducers; ++p) {
        producers.emplace_back([&queue, p] {
            for (int i = 0; i < kPerProducer; ++i) {
                queue.push(static_cast<long>(p) * kPerProducer + i);
            }
        });
    }

    std::vector<std::thread> consumers;
    consumers.reserve(kConsumers);
    for (int c = 0; c < kConsumers; ++c) {
        consumers.emplace_back([&] {
            long id = 0;
            while (consumed.load(std::memory_order_relaxed) < kTotal) {
                if (queue.try_pop(id)) {
                    CHECK(id >= 0 && id < kTotal);
                    seen[static_cast<std::size_t>(id)].fetch_add(
                        1, std::memory_order_relaxed);
                    consumed.fetch_add(1, std::memory_order_relaxed);
                } else {
                    std::this_thread::yield();
                }
            }
        });
    }

    for (auto& t : producers) t.join();
    for (auto& t : consumers) t.join();

    long missing = 0;
    long duplicated = 0;
    for (int i = 0; i < kTotal; ++i) {
        const int count = seen[i].load(std::memory_order_relaxed);
        if (count == 0) ++missing;
        else if (count > 1) ++duplicated;
    }
    CHECK(missing == 0);
    CHECK(duplicated == 0);
    CHECK(consumed.load() == kTotal);

    std::cout << "test_michael_scott_queue: PASS (" << kTotal
              << " ids, each consumed exactly once)\n";
    return 0;
}
