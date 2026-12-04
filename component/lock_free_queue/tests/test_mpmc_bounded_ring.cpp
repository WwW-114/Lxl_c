#include "lfq/mpmc_bounded_ring.hpp"

#include <atomic>
#include <cstddef>
#include <iostream>
#include <memory>
#include <thread>
#include <vector>

#include "check.hpp"

int main() {
    using lfq::MpmcBoundedRing;

    constexpr int kProducers = 4;
    constexpr int kConsumers = 4;
    constexpr int kPerProducer = 50000;
    constexpr int kTotal = kProducers * kPerProducer;
    constexpr std::size_t kCapacity = 1000;  // 故意不用 2 的幂，验证取模版本

    MpmcBoundedRing<long> queue(kCapacity);

    // seen[id] 记录该 id 被消费的次数，期望恰好为 1。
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
                const long id = static_cast<long>(p) * kPerProducer + i;
                while (!queue.try_push(id)) {
                    std::this_thread::yield();
                }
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

    // 每个 id 恰好一次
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

    std::cout << "test_mpmc_bounded_ring: PASS (" << kTotal
              << " ids, each consumed exactly once)\n";
    return 0;
}
