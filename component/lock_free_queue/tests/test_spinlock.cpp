#include "lfq/spinlock.hpp"

#include <iostream>
#include <vector>
#include <mutex>
#include <thread>

#include "check.hpp"

int main() {
  using lfq::SpinLock;

  constexpr int kThreads = 8;
  constexpr int kPerThread = 100000;

  {
    SpinLock lock;
    long counter = 0;
    std::vector<std::thread> threads;
    threads.reserve(kThreads);

    for(int i = 0; i < kThreads; ++i) {
      threads.emplace_back([&lock, &counter] {
      for(int j = 0; j < kPerThread; ++j) {
        std::lock_guard<SpinLock> guard(lock);
        ++counter;
      }});
    }
    
    for(auto &t : threads) {
      t.join();
    }
    
    CHECK(counter == static_cast<long>(kThreads) * kPerThread);
    std::cout << "SpinLock counter test passed: " << counter << '\n';
  }

  {
    SpinLock lock;
    CHECK(lock.try_lock());
    CHECK(!lock.try_lock());  // 同一线程不能重复加锁
    lock.unlock();
    CHECK(lock.try_lock());
    lock.unlock();
    std::cout << "SpinLock try_lock test passed\n";
  }

  std::cout << "test_spinlock: PASS\n";
  return 0;
}
