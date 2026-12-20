#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/daily_file_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <cstdio>
#include <memory>
#include <string>
#include <utility>

namespace {

// 自定义工厂：用来理解 *_logger_mt 背后的 Factory 模板参数。
// spdlog 默认的 synchronous_factory 做三件事：
//   1) make_shared<Sink>(sink_args...) 创建 sink；
//   2) make_shared<logger>(name, sink) 用 sink 包出 logger；
//   3) registry.initialize_logger(logger)：套用全局 pattern/level/flush_on 并自动注册。

  struct TaggedFactory {
    template <typename Sink, typename ... SinkArgs>
    static std::shared_ptr<spdlog::logger> create(std::string logger_name, SinkArgs &&... args) {
      auto sink = std::make_shared<Sink>(std::forward<SinkArgs>(args)...);
      auto logger = std::make_shared<spdlog::logger>(std::move(logger_name), std::move(sink));
      logger->set_pattern("[%n] [%L] %v");
      spdlog::register_logger(logger);
      return logger;
    }
  };

  void demo_factory_loggers() {
    std::printf("=== 1. 工厂方式创建 logger ===\n");

    auto console = spdlog::stdout_color_mt("ex01_console");
    console->info("stdout_color_mt：控制台彩色输出");

    auto basic = spdlog::basic_logger_mt("ex01_basic", "logs/ex01_basic.log", true);
    basic->info("basic_logger_mt：单个文件，truncate=true 表示启动时清空");

    // 旋转文件：单文件上限 512 字节、最多保留 2 个旧文件（ex01_rotating.1.log 等）
    auto rotating = spdlog::rotating_logger_mt("ex01_rotating", "logs/ex01_rotating.log", 512, 2);
    for (int i = 0; i < 12; ++i) {
        rotating->info("轮转测试 #{}：写长一点，让单条日志超过 100 字节，便于触发切分", i);
    }

    // 按天切分：文件名自动变成 ex01_daily_YYYY-MM-DD.log，每天 00:00 切换
    auto daily = spdlog::daily_logger_format_mt("ex01_daily", "logs/ex01_daily.log", 0, 0);
    daily->info("daily_logger_mt：每天 0 点切分文件");

    // 通用工厂：直接指定 Sink 类型，参数原样转发给 Sink 构造函数
    auto generic = spdlog::create<spdlog::sinks::basic_file_sink_mt>(
                            "ex01_create", "logs/ex01_create.log", true);
    generic->info("spdlog::create<basic_file_sink_mt>：显式指定 Sink 类型");

    // 把自定义工厂作为模板参数传给便捷工厂
    auto tagged = spdlog::basic_logger_mt<TaggedFactory>("ex01_tagged", "logs/ex01_tagged.log", true);
    tagged->info("通过自定义 Factory 模板参数创建的 logger");

    // 单线程版本：sink 使用 null_mutex 不加锁；只在确定没有并发写时使用
    auto single = spdlog::basic_logger_st("ex01_single", "logs/ex01_single.log", true);
    single->info("basic_logger_st：单线程 logger，sink 不加锁");
  }

  void demo_registry() {
    std::printf("=== 2. registry 与默认 logger ===\n");

    // 工厂创建后自动注册在全局 registry 中，按名字取回同一个 shared_ptr
    auto basic = spdlog::get("ex01_basic");
    if (basic) {
      basic->info("spdlog::get(\"ex01_basic\") 取回已注册的 logger");
    }

    // 同名 logger 不能重复注册：会抛出 spdlog::spdlog_ex
    try {
      auto dup = spdlog::stdout_color_mt("ex01_console");
      (void)dup;
    } catch (const spdlog::spdlog_ex &ex) {
      std::printf("重复创建同名 logger 捕获到 spdlog_ex：%s\n", ex.what());
    }

    // drop 后名字释放，可以重新创建
    spdlog::drop("ex01_console");
    auto console = spdlog::stdout_color_mt("ex01_console");
    console->info("drop 之后可以用同一个名字重新创建 logger");
    
    auto old_default = spdlog::default_logger();
    auto file_default = spdlog::basic_logger_mt("ex01_default", "logs/ex01_default.log", true);
    spdlog::set_default_logger(file_default);
    spdlog::info("这条通过 spdlog::info() 默认接口写入文件");
    spdlog::set_default_logger(old_default);

    spdlog::apply_all([](std::shared_ptr<spdlog::logger> logger) {
                      logger->info("apply_all：给所有已注册 logger 统一打一条日志");  
                      });
  }

  void demo_custom_logger() {
    std::printf("=== 3. 自定义创建 logger ===\n");

    // 不经过工厂，自己创建 sink，再交给 logger 管理
    auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    console_sink->set_level(spdlog::level::warn);

    auto file_sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>("logs/ex01_custom.log", true);
    file_sink->set_level(spdlog::level::trace);

    auto custom = std::make_shared<spdlog::logger>("ex01_custom",
                                            spdlog::sinks_init_list{console_sink, file_sink});
    custom->set_level(spdlog::level::debug);
    custom->set_pattern("[%H:%M:%S.%e] [%n] [%^%l%$] %v");

    // 直接 make_shared<logger> 不会套用全局配置、也不会自动注册；
    // 要放进 registry 需手动 register_logger（或改用 initialize_logger 继承全局配置）
    spdlog::register_logger(custom);

    custom->debug("debug：console sink 级别是 warn，所以只写进文件");
    custom->warn("warn：console 和文件都会输出");

    // 完全局部的 logger：不注册也能写日志，logger 析构时连 sink 一起释放
    auto local_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    spdlog::logger local_logger("local_only", local_sink);
    local_logger.set_level(spdlog::level::info);
    local_logger.info("未注册的局部 logger 也能直接用，只是 spdlog::get 找不到它"); 
  }
}

int main() {
  try {
    // 全局配置：之后通过工厂 / initialize_logger 创建的 logger 会继承这些设置
    spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%n] [%^%L%$] [t=%t] %v");
    spdlog::set_level(spdlog::level::debug);

    demo_factory_loggers();
    demo_registry();
    demo_custom_logger();
  } catch (const spdlog::spdlog_ex &ex) {
    std::printf("spdlog 初始化失败：%s\n", ex.what());
    return 1;
  }
  
  return 0;
}

