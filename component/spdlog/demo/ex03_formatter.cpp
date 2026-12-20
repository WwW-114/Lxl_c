#include <spdlog/pattern_formatter.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <cctype>
#include <cstddef>
#include <cstdio>
#include <ctime>
#include <memory>
#include <string>

namespace {
  // 自定义标识 %*：把级别名转成大写并补齐到 8 字符
  class UpperLevelFlagFormatter final : public spdlog::custom_flag_formatter {
  public:
    void format(const spdlog::details::log_msg &msg,
                const std::tm &/*tm_time*/,
                spdlog::memory_buf_t &dest) override {
      const auto level_text = spdlog::level::to_string_view(msg.level);
      const char *data = level_text.data();
      std::size_t i = 0;
      for(; i < level_text.size(); ++i) {
        dest.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(data[i]))));
      }

      for(; i < 8; ++i) {
        dest.push_back(' ');
      }
    }

    // pattern_formatter 会把 formatter clone 给每个 sink，clone 必须返回新对象
    std::unique_ptr<spdlog::custom_flag_formatter> clone() const override {
        return std::make_unique<UpperLevelFlagFormatter>();
    }
  };

  // 自定义标识 %?：输出递增序号 #000001、#000002 ...
  // 带状态的标识要注意：每个 clone 各自维护自己的 seq_，多个 sink 之间互不影响。
  class SeqFlagFormatter final : public spdlog::custom_flag_formatter {
  public:
    void format(const spdlog::details::log_msg & /*msg*/,
                const std::tm & /*tm_time*/,
                spdlog::memory_buf_t &dest) override {
        char buf[32];
        const auto seq = ++seq_;
        const int len = std::snprintf(buf, sizeof(buf), "#%06llu", seq);
        if (len > 0) {
            dest.append(buf, buf + len);
        }
    }
    
    std::unique_ptr<spdlog::custom_flag_formatter> clone() const override {
        // 返回全新对象：seq_ 从 0 开始，不复制旧状态
        return std::make_unique<SeqFlagFormatter>();
    }
  private:
    unsigned long long seq_ = 0;
  };

  void demo_pattern() {
    std::printf("=== 1. set_pattern：全局 / 单 logger / 单 sink ===\n");

    // 全局 set_pattern：设置 registry 的全局 formatter（会 clone 给所有已注册 logger 的每个 sink），
    // 之后经工厂或 initialize_logger 创建的 logger 也会继承。
    spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%z] [%^%l%$] [%n] [t=%t] %v");
    spdlog::info("全局 set_pattern：%^%l%$ 之间的内容会被染成级别颜色");
    spdlog::set_pattern("%+");
    spdlog::info("set_pattern(\"%+\") 恢复默认完整格式");

    // 单 sink 模式：每个 sink 独立设置 pattern，适合不同目的地要不同格式
    auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    auto file_sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(
        "logs/ex03_pattern.log", true);
    console_sink->set_pattern("[console] [%^%l%$] %v");
    file_sink->set_pattern("[file] [%Y-%m-%d %H:%M:%S.%e] [%n] [%l] [%s:%# %!] %v");

    auto logger = std::make_shared<spdlog::logger>(
        "fmt_demo", spdlog::sinks_init_list{console_sink, file_sink});
    logger->set_level(spdlog::level::trace);

    logger->info("普通 info：没有 source_loc，%s/%#/%! 不输出内容");
    SPDLOG_LOGGER_INFO(logger, "SPDLOG_LOGGER_INFO：宏会自动带上 __FILE__/__LINE__/__func__");
    logger->log(spdlog::source_loc{__FILE__, __LINE__, __func__}, spdlog::level::info,
                "手动传 source_loc：x={}", 42);

    // logger->set_pattern：覆盖该 logger 所有 sink 的 pattern（每个 sink 得到一份 clone）
    logger->set_pattern("[%-10n][%8l][%5!n][%-6L] %v");
    logger->info("填充与截断：%-10n 左对齐、%8l 右对齐、%5!n 截断、%-6L 短级别左对齐");

    // pattern_time_type::utc：时间相关标识按 UTC 取，%z 变成 +00:00
    logger->set_pattern("[%Y-%m-%d %H:%M:%S %z] %v", spdlog::pattern_time_type::utc);
    logger->info("同一时刻按 UTC 输出");
  }

  void demo_custom_flags() {
    std::printf("=== 2. 扩展标识：custom_flag_formatter + add_flag ===\n");

    auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    console_sink->set_level(spdlog::level::warn);  // 故意让两个 sink 收到的条数不同
    auto file_sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(
        "logs/ex03_custom_flag.log", true);

    auto logger = std::make_shared<spdlog::logger>(
        "flag_demo", spdlog::sinks_init_list{console_sink, file_sink});
    logger->set_level(spdlog::level::trace);

    auto formatter = std::make_unique<spdlog::pattern_formatter>();
    formatter->add_flag<UpperLevelFlagFormatter>('*').add_flag<SeqFlagFormatter>('?')
                .set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%*] [%-10n] [seq=%?] %v");

    // logger->set_formatter 会把 formatter clone 给每个 sink，各自的 SeqFlagFormatter 状态独立
    logger->set_formatter(std::move(formatter));
    // 如果希望所有已注册 logger 都生效，可用：spdlog::set_formatter(std::move(formatter));

    logger->info("info：file 收到的第 1 条，seq=#000001；console 级别是 warn 收不到");
    logger->warn("warn：file 第 2 条 seq=#000002；console 第 1 条 seq=#000001");
    logger->debug("debug：file 第 3 条 seq=#000003；console 收不到");

    // 自定义标识如果写成 %8* 这样的带宽度形式，formatter 需要自己处理 padinfo_
    // （add_flag 时基类会通过 set_padding_info 传进来，protected 成员 padinfo_ 可用）
        
  }
}

int main() {
    try {
        demo_pattern();
        demo_custom_flags();
        spdlog::shutdown();
        std::printf("ex03 完成，日志文件见运行目录下的 logs/\n");
    } catch (const spdlog::spdlog_ex &ex) {
        std::printf("spdlog 异常：%s\n", ex.what());
        return 1;
    }
    return 0;
}
