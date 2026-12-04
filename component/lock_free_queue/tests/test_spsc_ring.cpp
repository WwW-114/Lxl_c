#include "lfq/spsc_ring.hpp"

#include <cstdint>
#include <iostream>
#include <thread>

#include "check.hpp"

int main() {
    using lfq::SpscRingQueue;

    constexpr int kItems = 1000000;
    constexpr std::size_t kCapacity = 1024;

    SpscRingQueue<int> queue(kCapacity);

    // produced_sum 只由生产者写，consumed_sum 只由消费者写，
    // 主线程在 join 之后读取，因此没有数据竞争。
    std::uint64_t produced_sum = 0;
    std::uint64_t consumed_sum = 0;

    std::thread producer([&] {
        for (int i = 0; i < kItems; ++i) {
            produced_sum += static_cast<std::uint64_t>(i);
            // 队列满时自旋让出 CPU；这就是最原始的背压。
            while (!queue.try_push(i)) {
                std::this_thread::yield();
            }
        }
    });

    std::thread consumer([&] {
        int expected = 0;
        int value = 0;
        while (expected < kItems) {
            if (queue.try_pop(value)) {
                CHECK(value == expected);  // 严格 FIFO
                consumed_sum += static_cast<std::uint64_t>(value);
                ++expected;
            } else {
                std::this_thread::yield();
            }
        }
    });

    producer.join();
    consumer.join();

    CHECK(produced_sum == consumed_sum);
    std::cout << "test_spsc_ring: PASS (" << kItems
              << " items, FIFO order verified)\n";
    return 0;
}
