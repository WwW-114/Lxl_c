#include "custom_sink.h"

#include <spdlog/async.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/spdlog.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <memory>
#include <thread>

using namespace std::chrono_literals;

namespace {
  std::size_t file_size_of(const char *path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
      return 0;
    }

    const std::streampos pos = in.tellg();
    return pos > 0 ? static_cast<std::size_t>(pos) : 0;
  }

  // 1) 手动 flush：logger->flush() 与 spdlog::flush_all() 的区别
  void demo_manual_flush() {
    std::printf("=== 1. 手动 flush ===\n");

     auto memory = std::make_shared<logdemo::MemorySink>(16);
    auto logger = std::make_shared<spdlog::logger>("manual_flush", memory);
    logger->info("第一条：只写入 sink，不会自动 flush");
    std::printf("写入后 flush_count=%zu\n", memory->flush_count());

    logger->flush();  // 直接调用该 logger 所有 sink 的 flush()
    std::printf("logger->flush() 后 flush_count=%zu\n", memory->flush_count());

    // flush_all() 只遍历 registry 中已注册的 logger；没注册的 logger 不受影响
    spdlog::flush_all();
    std::printf("注册前 flush_all() 后 flush_count=%zu（仍不变）\n", memory->flush_count());

    spdlog::register_logger(logger);
    spdlog::flush_all();
    std::printf("注册后 flush_all() 后 flush_count=%zu（+1）\n", memory->flush_count());

    spdlog::drop("manual_flush");
  }

  // 2) flush_on(level)：级别 >= 阈值时自动 flush，低于阈值不刷
  void demo_flush_on() {
    std::printf("=== 2. flush_on(level)：达到阈值就自动 flush ===\n");

    auto memory = std::make_shared<logdemo::MemorySink>(16);
    auto logger = std::make_shared<spdlog::logger>("flush_on_demo", memory);
    logger->set_level(spdlog::level::trace);
    logger->flush_on(spdlog::level::err);

    logger->info("info：不 flush");
    logger->warn("warn：不 flush");
    logger->error("error：触发 flush #1");
    logger->critical("critical：触发 flush #2");
    std::printf("flush_on(err) 下写入 info/warn/error/critical，flush_count=%zu（期望 2）\n",
                memory->flush_count());

    // 全局 flush_on：更新 registry 中已有的 logger，并成为之后 initialize_logger 的默认值
    spdlog::flush_on(spdlog::level::warn);

    auto memory2 = std::make_shared<logdemo::MemorySink>(16);
    auto logger2 = std::make_shared<spdlog::logger>("flush_on_inherit", memory2);
    spdlog::initialize_logger(logger2);

     logger2->info("info：不 flush");
    logger2->warn("warn：继承全局 flush_on(warn)，触发 flush");
    std::printf("新 logger 继承全局 flush_on(warn) 后 flush_count=%zu（期望 1）\n",
                memory2->flush_count());

    spdlog::drop("flush_on_inherit");
  }

  // 3) 文件 sink 的用户态缓冲与 flush
  void demo_file_buffer() {
    std::printf("=== 3. 文件 sink 的缓冲与 flush ===\n");

    const char *path = "logs/ex05_buffered.log";
    // basic_file_sink 构造参数：filename, truncate, event_handlers, buffer_size
    // buffer_size > 0 时 file_helper 会调用 setvbuf(FILE*, 全缓冲) 使用这块用户态缓冲区
    auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(
        path, true, spdlog::file_event_handlers{}, 4096);
    auto logger = std::make_shared<spdlog::logger>("file_buffer", sink);
    logger->set_pattern("[%H:%M:%S.%e] [%l] %v");

    logger->info("这一行会先停留在 4096 字节的用户态 stdio 缓冲区里");
    std::printf("logger->flush() 之前，文件大小=%zu 字节\n", file_size_of(path));

    logger->flush();  // file_helper::flush() -> std::fflush(FILE*)
    std::printf("logger->flush() 之后，文件大小=%zu 字节\n", file_size_of(path));

    // 注意：fflush 只是把用户态缓冲交给内核页缓存，掉电 / 崩溃仍可能丢；
    // 真正落盘需要 fsync，spdlog 的 file_helper 有 sync()，但没暴露成 sink 接口。
  }

  // 4) 周期刷新：flush_every 起后台线程，每隔 interval 调一次 flush_all()
  void demo_periodic_flush() {
    std::printf("=== 4. flush_every：后台线程周期性 flush_all ===\n");

    auto memory = std::make_shared<logdemo::MemorySink>(16);
    auto logger = std::make_shared<spdlog::logger>("periodic_flush", memory);
    spdlog::register_logger(logger);  // flush_all 只遍历已注册的 logger

    // registry 内部创建一个 periodic_worker 线程，每隔 interval 调一次 flush_all()
    spdlog::flush_every(200ms);

    const std::size_t before = memory->flush_count();
    std::this_thread::sleep_for(700ms);
    const std::size_t after = memory->flush_count();
    std::printf("flush_every(200ms) 700ms 内触发 flush %zu 次（约 3 次）\n", after - before);

    // shutdown 会销毁 periodic_worker（析构时置位并 join），周期线程随之退出
    spdlog::shutdown();
  }

  // 5) 异步 logger 的刷新：flush 也是队列中的一条消息
  void demo_async_flush() {
    std::printf("=== 5. 异步 logger 的刷新 ===\n");

    spdlog::init_thread_pool(64, 1);
    auto memory = std::make_shared<logdemo::MemorySink>(16);
    auto logger = std::make_shared<spdlog::async_logger>(
        "async_flush", spdlog::sinks_init_list{memory}, spdlog::thread_pool(),
        spdlog::async_overflow_policy::block);
    logger->set_level(spdlog::level::trace);
    logger->flush_on(spdlog::level::err);

    logger->info("info 只入队，后台处理它时不触发 flush");
    logger->error("error 在后台处理到它时触发一次 flush");
    logger->flush();  // 再排一条 flush 消息，排在前面两条日志后面

    // 此时调用方已经返回，后台线程可能还没处理完，不能在这里断言 flush_count
    spdlog::shutdown();  // 线程池析构：处理完队列中剩余消息，再 join 后台线程
    std::printf("shutdown 后 flush_count=%zu（期望 2：error 触发 + 显式 flush），"
                "MemorySink 收到 info=%zu err=%zu\n",
                memory->flush_count(),
                memory->count(spdlog::level::info),
                memory->count(spdlog::level::err));
  }
}

int main() {
    try {
        demo_manual_flush();
        demo_flush_on();
        demo_file_buffer();
        demo_periodic_flush();
        demo_async_flush();
        std::printf("ex05 完成，日志文件见运行目录下的 logs/\n");
    } catch (const spdlog::spdlog_ex &ex) {
        std::printf("spdlog 异常：%s\n", ex.what());
        return 1;
    }
    return 0;
}
