#include "TimerScheduler.h"

#include <cerrno>
#include <cstdio>
#include <ctime>
#include <exception>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <unistd.h>

namespace timer {

  namespace {
    // C 线程池的回调签名是 void (*)(void*)，
    // 用这个小结构体把 std::function 及其堆生命周期管理包起来。
    struct PoolTask {
      TimeWheel::Task func;
    };

    void runPollTask(void *arg) {
      auto task = static_cast<PoolTask*>(arg);

      try {
        task->func();
      } catch (const std::exception &e) {
        std::fprintf(stderr, "[TimerScheduler] 回调抛出异常: %s\n", e.what());
      } catch (...) {
        std::fprintf(stderr, "[TimerScheduler] 回调抛出未知异常\n");
      }
      
      delete task;
    }
     
  }

  TimerScheduler::TimerScheduler(std::size_t slotCount, std::chrono::milliseconds tick,
                                  std::size_t workThreads, std::size_t queueCapacity)
  : wheel_(slotCount, tick)
  {
    const int threadNum = static_cast<int>(workThreads == 0 ? 1 : workThreads);
    const int queueNum = static_cast<int>(queueCapacity == 0 ? 64 : queueCapacity);

    pool_ = threadpool_create(threadNum, queueNum);
    if (pool_ == nullptr) {
      throw std::runtime_error("TimerScheduler: 创建 C 线程池失败");
    }
  }

  TimerScheduler::~TimerScheduler() {
    stop();

    if (pool_ != nullptr) {
      threadpool_destroy(pool_, 1);
      pool_ = nullptr;
    }
  }

  void TimerScheduler::start() {
    std::lock_guard<std::mutex> lock(lifecycleMutex_);

    if (running_.load()) {
      return;
    }

    timerfd_ = ::timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (timerfd_ < 0) {
      std::perror("timerfd_create");
      return;
    }

    const auto tickMs = wheel_.tickInterval().count();

    struct itimerspec spec {};
    spec.it_value.tv_sec = static_cast<time_t>(tickMs / 1000);
    spec.it_value.tv_nsec = static_cast<long>((tickMs % 1000) * 1000000L);
    spec.it_interval = spec.it_value;

    if (::timerfd_settime(timerfd_, 0, &spec, nullptr) < 0) {
      std::perror("timerfd_settime");
      closeFds();
      return;
    }

    epollfd_ = ::epoll_create1(EPOLL_CLOEXEC);
    if (epollfd_ < 0) {
      std::perror("epoll_create1");
      closeFds();
      return;
    }

    eventfd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (eventfd_ < 0) {
      std::perror("eventfd");
      closeFds();
      return;
    }

    struct epoll_event ev {};
    ev.data.fd = timerfd_;
    ev.events = EPOLLIN;
    if (::epoll_ctl(epollfd_, EPOLL_CTL_ADD, timerfd_, &ev) < 0) {
      std::perror("epoll_ctl(timerfd)");
      closeFds();
      return;
    }

    ev.data.fd = eventfd_;
    if (::epoll_ctl(epollfd_, EPOLL_CTL_ADD, eventfd_, &ev) < 0) {
      std::perror("epoll_ctl(eventfd)");
      closeFds();
      return;
    }

    running_.store(true);
    try {
      loopThread_ = std::thread(&TimerScheduler::eventLoop, this);
    } catch (const std::system_error &e) {
      std::fprintf(stderr, "创建事件线程失败: %s\n", e.what());
      running_.store(false);
      closeFds();
    }
  }

  void TimerScheduler::stop() {
    std::lock_guard<std::mutex> lock(lifecycleMutex_);

    running_.store(false);

    if (eventfd_ >= 0) {
      const std::uint64_t one = 1;
      const ssize_t ret = ::write(eventfd_, &one, sizeof(one));
      (void)ret;
    }

    if (loopThread_.joinable()) {
      loopThread_.join();
    }

    closeFds();
  }

  TimerScheduler::TimerId TimerScheduler::addTimer(std::chrono::milliseconds delay,
                                                 Task task) {
    return wheel_.addTimer(delay, std::move(task));
  }

  TimerScheduler::TimerId TimerScheduler::addRepeatingTimer(
    std::chrono::milliseconds interval, Task task) {
    return wheel_.addRepeatingTimer(interval, std::move(task));
  }

  bool TimerScheduler::cancelTimer(TimerId id) {
    return wheel_.cancelTimer(id);
  }

  void TimerScheduler::submitTask(Task task) {
    if (pool_ == nullptr) {
      return;
    }

    auto *holder = new PoolTask{std::move(task)};

    if (threadpool_add(pool_, &runPollTask, holder) != 0) {
      delete holder;
    }
  }

  void TimerScheduler::eventLoop() {
    constexpr int kMaxEvents = 8;
    struct epoll_event events[kMaxEvents];

    while(running_.load()) {
      const int ready = ::epoll_wait(epollfd_, events, kMaxEvents, -1);
      if (ready < 0) {
        if (errno == EINTR) {
          continue;
        }
        std::perror("epoll_wait");
        running_.store(false);
        break;
      }

      for (int i = 0; i < ready; ++i) {
        if (!running_.load()) {
          return;
        }
        
        int fd = events[i].data.fd;

        if (fd == eventfd_) {
          std::uint64_t value = 0;
          const ssize_t ret = ::read(eventfd_, &value, sizeof(value));
          (void)ret;
          return;
        }

        if (fd == timerfd_) {
          std::uint64_t expirations = 0;
          const ssize_t n = ::read(timerfd_, &expirations, sizeof(expirations));

          if (n != static_cast<ssize_t>(sizeof(expirations))) {
            if (errno == EAGAIN || errno == EINTR) {
              continue;
            }
            std::perror("read(timerfd)");
            continue;
          }

          handleExpirations(expirations);
        }
      }
    }
  }

  void TimerScheduler::handleExpirations(std::uint64_t count) {
    for(std::uint64_t i = 0; i < count && running_.load(); ++i) {
      std::vector<Task> tasks = wheel_.tick();
      for (Task &task : tasks) {
        submitTask(std::move(task));
      }
    }
  }
  
  void TimerScheduler::closeFds() {
    if (timerfd_ >= 0) {
        ::close(timerfd_);
        timerfd_ = -1;
    }
    if (eventfd_ >= 0) {
        ::close(eventfd_);
        eventfd_ = -1;
    }
    if (epollfd_ >= 0) {
        ::close(epollfd_);
        epollfd_ = -1;
    }
  }
}
