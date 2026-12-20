#include "custom_sink.h"

#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/callback_sink.h>
#include <spdlog/sinks/daily_file_sink.h>
#include <spdlog/sinks/dist_sink.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/sinks/ringbuffer_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <cstdio>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {
  void demo_internal_sinks() {
    std::printf("=== 1. 内置 sink 组合成多 sink logger ===\n");

    // 每个 sink 自己持有 formatter、level 和 mutex（*_mt 版本）
    auto console = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    console->set_level(spdlog::level::info);
    console->set_pattern("[console] [%^%l%$] %v");

    auto file = std::make_shared<spdlog::sinks::basic_file_sink_mt>(
        "logs/ex02_basic.log", true);
    file->set_level(spdlog::level::trace);
    file->set_pattern("[file %Y-%m-%d %H:%M:%S.%e] [%n] [%l] %v");

    // 按大小切分：单文件 512 字节，最多保留 2 个历史文件
    auto rotating = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
        "logs/ex02_rotate.log", 512, 2);
    rotating->set_pattern("[rotate] [%l] %v");

    // 按天切分：每天 0 点换文件，文件名形如 ex02_daily_YYYY-MM-DD.log
    auto daily = std::make_shared<spdlog::sinks::daily_file_sink_mt>(
        "logs/ex02_daily.log", 0, 0);

    auto logger = std::make_shared<spdlog::logger>(
        "ex02_internal", spdlog::sinks_init_list{console, file, rotating, daily});
    logger->set_level(spdlog::level::trace);

    logger->debug("debug：console 级别是 info，所以只出现在文件类 sink 里");
    logger->info("info：console 和文件类 sink 都会收到");
    for (int i = 0; i < 10; ++i) {
        logger->info("轮转测试 #{}：写长一点让单条日志超过 100 字节，便于触发切分", i);
    }
  }

  void demo_ringbuffer() {
    std::printf("=== 2. ringbuffer_sink：只保留最近 N 条 ===\n");

    auto ring = std::make_shared<spdlog::sinks::ringbuffer_sink_mt>(5);
    ring->set_pattern("[ring] [%l] %v");

    spdlog::logger logger("ex02_ring", ring);
    logger.set_level(spdlog::level::trace);
    for (int i = 1; i <= 10; ++i) {
        logger.info("第 {} 条", i);
    }

    auto tail = ring->last_formatted(3);
    std::printf("ringbuffer 容量 5，写入 10 条后最后 3 条：\n");
    for (const auto &line : tail) {
        std::printf("  %s", line.c_str());
    }
  }

  void demo_callback() {
    std::printf("=== 3. callback_sink：把日志交给 lambda ===\n");

    std::size_t count = 0;
    auto sink = std::make_shared<spdlog::sinks::callback_sink_mt>(
      [&count](const spdlog::details::log_msg &msg) {
        ++count;
        (void)msg;
      });

    spdlog::logger logger("ex02_callback", sink);
    logger.info("callback sink 收到第 1 条");
    logger.warn("callback sink 收到第 2 条");
    std::printf("callback_sink 被调用 %zu 次\n", count);
  }

  void demo_dist_and_ostream() {
    std::printf("=== 4. dist_sink 分流 + ostream_sink 捕获 ===\n");

    std::ostringstream captured;
    auto capture_sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured, true);
    auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    console_sink->set_pattern("[dist] [%l] %v");

    auto dist = std::make_shared<spdlog::sinks::dist_sink_mt>();
    dist->add_sink(capture_sink);
    dist->add_sink(console_sink);

    spdlog::logger logger("ex02_dist", dist);
    logger.info("通过 dist_sink 同时发往 console 和 ostringstream");

    std::printf("ostream_sink 捕获到的内容：%s", captured.str().c_str());
  }

  void demo_custom_sink() {
    std::printf("=== 5. 自定义 sink：MemorySink ===\n");

    auto console = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    console->set_level(spdlog::level::info);
    console->set_pattern("[console] [%^%l%$] %v");

    auto memory = std::make_shared<logdemo::MemorySink>(3);
    memory->set_pattern("[memory] [%l] %v");

    auto logger = std::make_shared<spdlog::logger>(
        "ex02_memory", spdlog::sinks_init_list{console, memory});
    logger->set_level(spdlog::level::trace);

    logger->debug("debug：console 不显示，但 MemorySink 会计数");
    logger->info("info：两个 sink 都收到");
    logger->warn("warn：两个 sink 都收到");
    logger->error("error：两个 sink 都收到；MemorySink 只保留最近 3 行");

    auto lines = memory->drain_lines();
     std::printf("MemorySink 最近 3 行：\n");
    for (const auto &line : lines) {
        std::printf("  %s", line.c_str());
    }
    std::printf("MemorySink 级别统计：debug=%zu info=%zu warn=%zu error=%zu\n",
                memory->count(spdlog::level::debug),
                memory->count(spdlog::level::info),
                memory->count(spdlog::level::warn),
                memory->count(spdlog::level::err));
  }
}

int main() {
  try {
      demo_internal_sinks();
      demo_ringbuffer();
      demo_callback();
      demo_dist_and_ostream();
      demo_custom_sink();

      spdlog::shutdown();
      std::printf("ex02 完成，日志文件见运行目录下的 logs/\n");
  } catch (const spdlog::spdlog_ex &ex) {
      std::printf("spdlog 异常：%s\n", ex.what());
      return 1;
  }
  return 0;
}
