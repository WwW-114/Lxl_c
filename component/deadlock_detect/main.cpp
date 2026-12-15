#include "DeadlockDetector.h"
#include "TrackedMutex.h"

#include <chrono>
#include <functional>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

using namespace std::chrono_literals;

namespace {
  const auto g_startTime = std::chrono::steady_clock::now();
  std::mutex g_logMutex;

  // 打印相对时间与线程 ID，方便观察工作线程与检测线程的时序
  void log(const std::string& message) {
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - g_startTime)
                               .count();

    std::ostringstream oss;
    oss << '[' << std::setw(6) << elapsedMs << " ms]"
        << "[tid=" << std::this_thread::get_id() << "] " << message;

    std::lock_guard<std::mutex> lock(g_logMutex);
    std::cout << oss.str() << std::endl;
  }

  // 复现 deadlock.c 的环形等待场景：
  //   t1: mtx1 -> mtx2
  //   t2: mtx2 -> mtx3
  //   t3: mtx3 -> mtx4
  //   t4: mtx4 -> mtx1
  // 每个线程先锁住第一把锁，sleep 1s 后再锁第二把锁，
  // 四个线程最终互相等待对方手里的锁。
  void worker(const std::string& name,
            deadlock::DeadlockDetector& detector,
            deadlock::TrackedMutex& first,
            deadlock::TrackedMutex& second) {
    detector.registerCurrentThread(name);

    log(name + " 尝试获取 " + first.name());
    if (!first.lock()) {
        log(name + " 获取 " + first.name() + " 被中止");
        return;
    }
    log(name + " 持有 " + first.name());

    std::this_thread::sleep_for(1s);

    log(name + " 尝试获取 " + second.name());
    if (!second.lock()) {
        log(name + " 等待 " + second.name() + " 被中止，释放 " + first.name());
        first.unlock();
        log(name + " 退出");
        return;
    }

    // 正常完成路径（死锁场景下不会走到这里）
    log(name + " 持有 " + second.name());
    second.unlock();
    first.unlock();
    log(name + " 完成并释放全部锁");
  }

} // namespace

int main() {
    log("演示开始：4 个线程 × 4 把锁，复现环形等待死锁");

    // 检测线程每 300ms 扫描一次等待图
    deadlock::DeadlockDetector detector(300ms);

    // 锁节点在构造时注册进检测器；锁对象必须晚于检测器析构
    deadlock::TrackedMutex mtx1(detector, "mtx1");
    deadlock::TrackedMutex mtx2(detector, "mtx2");
    deadlock::TrackedMutex mtx3(detector, "mtx3");
    deadlock::TrackedMutex mtx4(detector, "mtx4");

    detector.start();
    log("死锁检测线程已启动（每 300ms 扫描一次等待图）");

    std::thread t1(worker, "t1", std::ref(detector), std::ref(mtx1),
                   std::ref(mtx2));
    std::thread t2(worker, "t2", std::ref(detector), std::ref(mtx2),
                   std::ref(mtx3));
    std::thread t3(worker, "t3", std::ref(detector), std::ref(mtx3),
                   std::ref(mtx4));
    std::thread t4(worker, "t4", std::ref(detector), std::ref(mtx4),
                   std::ref(mtx1));

    if (detector.waitForDeadlock(5s)) {
        log("主线程收到通知：检测线程已发现死锁");
    } else {
        log("主线程等待超时：5s 内未检测到死锁");
    }

    // 解除四个工作线程在 TrackedMutex::lock() 上的阻塞，使其优雅退出
    log("主线程调用 abortAllWaiters() 解除阻塞");
    detector.abortAllWaiters();

    t1.join();
    t2.join();
    t3.join();
    t4.join();

    detector.stop();
    log("演示结束");
    return 0;
}
