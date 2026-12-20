#include "custom_sink.h"

#include <spdlog/async.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>

using namespace std::chrono_literals;

namespace {
  // 1) 工厂创建异步 logger：把 Factory 模板参数换成 async_factory
  void demo_factory() {
    std::printf("=== 1. 工厂创建异步 logger ===\n");

    // 全局线程池：队列容量 64，1 个后台线程。
    // 必须在创建 async logger 之前调用；所有 async logger 共享这个线程池。
    // 还支持 on_thread_start / on_thread_stop 回调，用于后台线程初始化 / 收尾。
    spdlog::init_thread_pool(64, 1);

    auto file_logger = spdlog::basic_logger_mt<spdlog::async_factory>(
      "ex04_async_file", "logs/ex04_async.log", true
    );
    file_logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%n] [t=%t] [%l] %v");

    // create_async<Sink>：自己指定 sink 类型，参数转发给 sink 构造函数
    auto console_logger = spdlog::create_async<spdlog::sinks::stdout_color_sink_mt>
                          ("ex04_async_console");
    // create_async_nb<Sink>：非阻塞版本，队列满时采用 overrun_oldest 策略
    auto nb_logger = spdlog::create_async_nb<spdlog::sinks::basic_file_sink_mt>
                    ("ex04_async_nb", "logs/ex04_async_nb.log", true);
    file_logger->info("工厂创建的异步日志 #{}", 1);
    console_logger->info("create_async 创建的异步日志");
    nb_logger->info("create_async_nb 创建的异步日志（溢出时挤掉最旧的）");

    // flush 也会排进队列，保证在它之前的消息先被后台处理
    file_logger->flush();

    // 关键：shutdown 会销毁线程池；线程池析构时先处理完队列中的剩余消息，再 join 后台线程
    spdlog::shutdown();
  }

  // 2) 自定义创建 async_logger：自己组装 sink 列表并指定溢出策略（block）
  //    如果不想用全局线程池，也可以自己 make_shared<spdlog::details::thread_pool>(q_size, threads)
  //    后直接传给 async_logger，避免和全局池共享队列。
  void demo_custom_block() {
    std::printf("=== 2. 自定义 async_logger + block 策略（背压） ===\n");

    // 队列只有 8 个位置，后台线程每条消息睡 2ms，生产者一定会被队列满挡住
    spdlog::init_thread_pool(8, 1);

    auto slow_sink = std::make_shared<logdemo::SlowSink>(2ms);
    slow_sink->set_pattern("[slow] [%n] %v");

    auto logger = std::make_shared<spdlog::async_logger>(
      "ex04_block", spdlog::sinks_init_list{slow_sink},
      spdlog::thread_pool(), // 传共享线程池（内部存 weak_ptr）
      spdlog::async_overflow_policy::block);

    logger->set_level(spdlog::level::trace);

    const auto begin = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; ++i) {
        logger->info("阻塞策略消息 #{}", i);
    }
    const auto enqueue_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - begin)
                                .count();

    // 生产者入队完成时，后台还在慢慢处理剩下的消息。
    // last_thread_id() 是 SlowSink 执行 sink_it_ 时所在线程，应与当前线程不同。
    const bool on_background_thread = slow_sink->last_thread_id() != std::this_thread::get_id();
    std::printf("100 条入队耗时 %lld ms（队列仅 8 个位置，生产者被背压阻塞）\n",
                static_cast<long long>(enqueue_ms));
    std::printf("SlowSink 在后台线程执行：%s\n", on_background_thread ? "是" : "否");
    std::printf("shutdown 前已处理 %zu 条，shutdown 会等队列剩余消息处理完\n",
                slow_sink->processed());

    spdlog::shutdown();
    std::printf("shutdown 后共处理 %zu 条，最后一条：%s", slow_sink->processed(),
                slow_sink->last_line().c_str());
  }

  // 3) 对比两种非阻塞溢出策略：overrun_oldest / discard_new
  void demo_overflow(const char *name, spdlog::async_overflow_policy policy) {
    std::printf("=== 3. 溢出策略 %s ===\n", name);

    // 队列 4 个位置，SlowSink 每条 2ms；快速塞 50 条，必然大量溢出
    spdlog::init_thread_pool(4, 1);

    auto slow_sink = std::make_shared<logdemo::SlowSink>(2ms);
    auto logger = std::make_shared<spdlog::async_logger>(
        name, spdlog::sinks_init_list{slow_sink}, spdlog::thread_pool(), policy);
    logger->set_level(spdlog::level::trace);

    auto pool = spdlog::thread_pool();
    for (int i = 0; i < 50; ++i) {
        logger->info("消息 #{}", i);
    }

    // 入队全部结束，两个溢出计数不会再变化；先读出来（shutdown 后就拿不到 pool 了）
    const std::size_t overrun = pool->overrun_counter();
    const std::size_t discarded = pool->discard_counter();
    pool.reset();  // 释放本地引用，保证 shutdown 能真正销毁线程池并 join

    spdlog::shutdown();

    std::printf("入队 50 条：后台最终处理 %zu 条，挤出最旧 %zu 条，丢弃新消息 %zu 条\n",
                slow_sink->processed(), overrun, discarded);
  }
}

int main() {
    try {
        demo_factory();
        demo_custom_block();
        demo_overflow("overrun_oldest", spdlog::async_overflow_policy::overrun_oldest);
        demo_overflow("discard_new", spdlog::async_overflow_policy::discard_new);
        std::printf("ex04 完成（注意：异步日志退出前必须 shutdown，Windows 下尤其重要）\n");
    } catch (const spdlog::spdlog_ex &ex) {
        std::printf("spdlog 异常：%s\n", ex.what());
        return 1;
    }
    return 0;
}
