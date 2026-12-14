#include "TimerScheduler.h"

#include <chrono>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

namespace {
  const auto g_startTime = std::chrono::steady_clock::now();
  std::mutex g_logMutex;

  // 在毫秒时间戳前打印当前线程 ID，方便观察回调在哪个工作线程执行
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
}

int main() {
    using namespace std::chrono_literals;

    // 60 个槽位，每个 tick 100ms：
    //   时间轮转一圈 = 60 * 100ms = 6000ms
    // 4 个工作线程：回调在线程池中并发执行
    timer::TimerScheduler scheduler(60, 100ms, 4);
    scheduler.start();
    log("定时器启动：60 槽 × 100ms/tick，4 个工作线程");

    // 1. 一次性定时器：500ms
    scheduler.addTimer(500ms, [] {
        log("A 一次性定时器：500ms 到，触发");
    });

    // 2. 一次性定时器：3200ms
    scheduler.addTimer(3200ms, [] {
        log("B 一次性定时器：3200ms 到，触发");
    });

    // 3. 一次性定时器：7000ms
    //    时间轮一圈 6000ms，这次需要跨圈（70 个 tick）
    scheduler.addTimer(7000ms, [] {
        log("C 一次性定时器：7000ms 到，跨圈触发");
    });

    // 4. 周期定时器：每 1000ms 触发一次，稍后取消
    const auto repeatId = scheduler.addRepeatingTimer(1000ms, [] {
        log("D 周期定时器：每 1000ms 触发");
    });

    scheduler.addTimer(3200ms, [&scheduler, repeatId] {
        const bool ok = scheduler.cancelTimer(repeatId);
        log(std::string("取消周期定时器 D：") + (ok ? "成功" : "失败"));
    });

    // 5. 周期定时器：每 2000ms 触发一次，不取消，随程序结束
    scheduler.addRepeatingTimer(2000ms, [] {
        log("E 周期定时器：每 2000ms 触发");
    });

    // 6. 慢任务：证明回调在线程池中执行，不会卡住时间轮
    scheduler.addTimer(4500ms, [] {
        log("F 慢任务：开始，sleep 1500ms（只占用一个工作线程）");
        std::this_thread::sleep_for(1500ms);
        log("F 慢任务：结束");
    });

    // 7. 8500ms 后调用 stop() 停止事件循环（在工作线程中调用）
    scheduler.addTimer(8500ms, [&scheduler] {
        log("到达 8500ms，调用 stop() 停止事件循环");
        scheduler.stop();
    });

    // 主线程等待事件循环退出
    while (scheduler.isRunning()) {
        std::this_thread::sleep_for(50ms);
    }

    log("事件循环已退出，timer_demo 结束");

    // scheduler 析构：
    //   1) stop() 幂等，事件线程已经退出，直接返回；
    //   2) pool_.stop() 等待已排队任务执行完毕。
    return 0;
}
