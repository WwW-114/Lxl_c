#pragma once

#include <spdlog/details/log_msg.h>
#include <spdlog/sinks/base_sink.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace logdemo {
  class MemorySink final : public spdlog::sinks::base_sink<std::mutex> {
    using Base = spdlog::sinks::base_sink<std::mutex>;
  public:
    explicit MemorySink(std::size_t max_lines = 16) : max_lines_(max_lines) {}

    // 下面这些接口由调用线程访问，要与 sink_it_/flush_ 共用基类的 mutex_
    std::vector<std::string> drain_lines() {
      std::lock_guard<std::mutex> lock(Base::mutex_);
      std::vector<std::string> out(lines_.begin(), lines_.end());
      lines_.clear();
      return out;
    }

    std::size_t flush_count() {
        std::lock_guard<std::mutex> lock(Base::mutex_);
        return flush_count_;
    }

    std::size_t count(spdlog::level::level_enum level) {
      std::lock_guard<std::mutex> lock(Base::mutex_);
      return level_counts_[static_cast<std::size_t>(level)];
    }
  protected:
    // 参数是“还没格式化”的 log_msg；格式化交给 sink 自己的 formatter_ 完成，
    // 这样每个 sink 可以有各自的 pattern。
    void sink_it_(const spdlog::details::log_msg &msg) override {
      spdlog::memory_buf_t formatted;
      Base::formatter_->format(msg, formatted);

      ++level_counts_[static_cast<std::size_t>(msg.level)];
      if (max_lines_ == 0) {
        return;
      }

      if (lines_.size() == max_lines_) {
        lines_.pop_front();
      }

      lines_.emplace_back(formatted.data(), formatted.size());
    }
    
    // 这个 sink 没有真正的 I/O，flush_ 只做计数，方便观察“什么时候触发了 flush”
    void flush_() override { ++flush_count_; }
  private:
    std::size_t max_lines_;
    std::deque<std::string> lines_;
    std::array<std::size_t, static_cast<std::size_t>(spdlog::level::n_levels)> level_counts_{};
    std::size_t flush_count_ = 0;
  };

  
  // 自定义 sink 2：每条日志故意睡一小会儿，模拟慢磁盘 / 慢网络。
  // 配合异步 logger 使用时，可以直观看到“生产者只入队，慢操作在后台线程执行”。
  class SlowSink final : public spdlog::sinks::base_sink<std::mutex> {
    using Base = spdlog::sinks::base_sink<std::mutex>;

  public:
    explicit SlowSink(std::chrono::milliseconds delay) : delay_(delay) {}

    std::size_t processed() {
        std::lock_guard<std::mutex> lock(Base::mutex_);
        return processed_;
    }

    std::size_t flush_count() {
        std::lock_guard<std::mutex> lock(Base::mutex_);
        return flush_count_;
    }

    std::thread::id last_thread_id() {
        std::lock_guard<std::mutex> lock(Base::mutex_);
        return last_thread_id_;
    }

    std::string last_line() {
        std::lock_guard<std::mutex> lock(Base::mutex_);
        return last_line_;
    }
    
  protected:
    void sink_it_(const spdlog::details::log_msg &msg) override {
      std::this_thread::sleep_for(delay_);

      spdlog::memory_buf_t formatted;
      Base::formatter_->format(msg, formatted);
      last_line_.assign(formatted.data(), formatted.size());
      last_thread_id_ = std::this_thread::get_id();
      ++processed_;
    }

    void flush_() override { ++flush_count_; }
  private:
    std::chrono::milliseconds delay_;
    std::size_t processed_ = 0;
    std::size_t flush_count_ = 0;
    std::thread::id last_thread_id_{};
    std::string last_line_;
  };
}
