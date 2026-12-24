# spdlog —— 高性能 C++ 日志库：优势、原理与学习样例

`spdlog` 是广泛使用的 C++ 日志库（本目录保留 **v1.17.0** 上游源码快照于 `spdlog/`）。
与 `component/` 下其他手写组件不同，这里重点不是“自己实现一个日志库”，而是
**阅读一个成熟库的设计**：理解它为什么快、抽象怎么分层、多线程与异步怎么组织。
`demo/` 中提供 5 个由浅入深的学习样例，覆盖 logger 创建、sink、格式化、
异步日志与刷新策略。本文以**优势与原理**为主，用法只做极简速览。

| 项 | 说明 |
|----|------|
| 语言 / 平台 | C++11+（学习样例使用 C++17）/ spdlog 本身跨平台；样例在 Linux 虚拟机中构建验证 |
| 源码 | `spdlog/`：spdlog v1.17.0 上游源码（header-only 或编译为库两种形态） |
| 依赖 | fmt（默认打包在 `include/spdlog/fmt/bundled/`，也可改用外部 fmt 或 C++20 `std::format`） |
| 学习样例 | `demo/`：5 个独立可执行文件，见下文“样例一览” |
| 构建 | CMake ≥ 3.16，`find_package(spdlog CONFIG REQUIRED)`，链接 `spdlog::spdlog` |

---

## 1. spdlog 的优势

- **高性能**：
  - `{}` 格式化基于 fmt，格式串是字面量时可在**编译期检查**，避免 printf 式的类型错配；
  - pattern 在 `set_pattern` 时一次性**编译**成格式化器链，而不是每条日志重新解析；
  - 时间戳按秒缓存（`full_formatter`），同一秒内只拼一次日期时间前缀，v1.17 还把
    连续的时间标识合并成 `cached_datetime_formatter` 复用缓冲；
  - 异步模式用**有界队列 + 后台线程**把耗时 I/O 移出业务线程；
  - 单线程场景可选用 `_st` 版本 sink，直接用 `null_mutex` 省掉锁开销；
  - 文件 sink 可选自定义用户态 `setvbuf` 缓冲，配合批量 flush 减少系统调用。
- **抽象清晰、职责单一**：`logger` 决定“要不要记、分给谁”，`sink` 负责“记到哪里、
  怎么加锁、怎么格式化”，`formatter` 负责“长什么样”，`registry` 负责“全局命名与
  统一管理”，`factory` 负责“创建 + 初始化 + 注册”，`thread_pool` 负责“异步落盘”。
- **线程安全且可选择**：logger 级别检查用原子变量；`_mt` sink 用 `std::mutex`
  保护写入，`_st` sink 不加锁；registry 有锁保护；异步队列是 MPMC 阻塞队列。
- **扩展点丰富**：
  - 自定义 sink：继承 `base_sink<Mutex>` 只写 `sink_it_` / `flush_`；
  - 自定义格式化：继承 `custom_flag_formatter` 并通过 `pattern_formatter::add_flag`
    注册新的 `%x` 标识；
  - 自定义工厂：`*_logger_mt` 的 `Factory` 是模板参数；
  - 自定义异步溢出策略、错误处理回调、sink 级 level 与 pattern。
- **开箱即用的 sink 生态**：控制台彩色、普通文件、按大小/按天/按小时轮转、
  `dist_sink` 分流、`dup_filter_sink` 去重、`ringbuffer_sink` 回溯、`callback_sink`
  接 lambda、`ostream_sink` 接任意 `std::ostream`、`msvc_sink`、syslog、UDP/TCP 等。
- **健壮性与易用性**：构造失败抛 `spdlog_ex`，运行期写日志异常被捕获并交给
  error handler（默认限速打印到 stderr），不会把异常从 `logger->info()` 抛给业务；
  支持 header-only 与编译库两种集成方式，CMake target 开箱可用。
- **附加能力**：backtrace 环形缓冲、MDC 上下文、限流/节流宏（`rate_limit.h`）、
  `stopwatch`、编译期裁剪日志宏（`SPDLOG_ACTIVE_LEVEL`）等。

需要注意的取舍：同步模式下 sink 的 I/O 会阻塞调用线程；异步模式的 `flush()`
只是把一条 flush 消息排进队列，**返回不代表已经落盘**；`flush` 最终调用的是
`fflush`（用户态缓冲 → 内核页缓存），与 `fsync` 落盘不是一回事；MDC 依赖线程局部
存储，异步模式下不适用。

---

## 2. 核心原理

### 2.1 整体分层

```text
用户调用 logger->info("value={}", v)
    │
    ▼
logger
  ├─ should_log(level)            原子 level 比较，不通过直接返回
  ├─ 格式化参数 → log_msg         记录 time / thread_id / source_loc / payload(view)
  └─ 遍历 sinks_
        │
        ▼
sink（base_sink<Mutex>）
  ├─ 加锁（std::mutex 或 null_mutex）
  ├─ should_log(level)           sink 级过滤
  └─ sink_it_(msg)
        ├─ formatter_->format(msg, memory_buf_t)   每个 sink 持有独立 formatter
        └─ 写目的地（FILE* / 控制台 / 内存 / 回调 ...）
  └─ 若 should_flush_(msg) → flush_() → 各 sink flush()
```

外围由 `registry` 管理全局默认 logger、已命名 logger 表、全局 formatter/level/
flush 级别、共享线程池与周期刷新线程；`factory` 负责把 sink 和 logger 组装起来并
注册进 registry。

### 2.2 三个核心对象

**logger（`logger.h` / `logger-inl.h`）**

- 持有一个名字、一组 `sink_ptr`、原子 `level_`、原子 `flush_level_`、错误回调和
  backtracer；
- `log_it_()` 先做级别判断，再构造 `details::log_msg`，逐个调用 sink；
  全部 sink 写完后再判断 `should_flush_(msg)` 决定是否触发 `flush_()`；
- 默认构造的 logger 级别为 `info`、`flush_level_` 为 `off`；
- `set_formatter()` 把 formatter **move 给最后一个 sink、clone 给其余 sink**，
  因此每个 sink 拥有独立的 formatter 实例，可以各自 `set_pattern`。

**sink（`sinks/sink.h`、`sinks/base_sink.h`）**

- 接口只有 `log` / `flush` / `set_pattern` / `set_formatter` 和 level 过滤；
- `base_sink<Mutex>` 用**模板参数选择锁策略**：`std::mutex` 对应 `_mt`，
  `details::null_mutex` 对应 `_st`；基类统一负责加锁和 formatter 管理，
  具体 sink 只需覆盖 `sink_it_(msg)` 和 `flush_()`；
- `sink_it_` 拿到的是**未格式化的 `log_msg`**，由 sink 自己用 `formatter_` 格式化，
  这是“不同目的地不同格式”的基础。

**formatter（`pattern_formatter.h` / `-inl.h`）**

- `set_pattern` 时调用 `compile_pattern_()` 把 pattern 字符串解析并编译成
  `vector<unique_ptr<flag_formatter>>`，之后每条日志只是顺序调用各 flag 的
  `format(msg, tm, dest)`；
- 支持对齐与截断（`%8l` 右对齐、`%-8n` 左对齐、`%=8n` 居中、`%5!n` 截断）、
  局部时间 / UTC 时间、颜色范围 `%^...%$`（在 `log_msg` 上记录 `color_range_start/end`，
  彩色 sink 据此插入 ANSI 序列，普通 sink 忽略）、源码位置 `%@/%s/%g/%#/%!`；
- `%+` 是默认完整格式，对应内置 `full_formatter`；它按秒缓存日期时间部分，
  同一秒内只重写毫秒数，减少重复拼接；
- 自定义标识通过 `pattern_formatter::add_flag<T>('*')` 注册；解析 pattern 时
  先查 `custom_handlers_`，命中后 **clone** 一份 `custom_flag_formatter` 放进
  formatter 链。因为 formatter 会继续 clone 给每个 sink，**带状态的自定义标识
  每个 sink 各有一份独立状态**；宽度信息通过 `set_padding_info` 传给 `padinfo_`，
  需要自定义标识自己处理对齐。

**log_msg 与异步拷贝**

- `details::log_msg` 是轻量视图：logger 名、payload 都是 `string_view`，
  `source_loc` 保存文件名/行号/函数名指针，**不拥有字符串内存**；
- 同步路径中 `logger->info()` 在调用栈内立刻格式化和写入，视图有效；
- 异步路径中消息要跨线程排队，因此会转换为 `log_msg_buffer`，把字符串内容
  **深拷贝**到自己的缓冲区，避免悬垂引用。

### 2.3 registry 与工厂模式

- `details::registry` 是单例，内部保存 `loggers_` 映射、`default_logger_`、
  全局 `formatter_`、`global_log_level_`、`flush_level_`、共享 `thread_pool`、
  `periodic_flusher_` 等；
- 默认 logger 是名为 `""` 的 `stdout_color_sink_mt` logger，`spdlog::info(...)`
  等自由函数直接走它；
- `synchronous_factory::create<Sink>(name, sink_args...)` 三步：
  1. `make_shared<Sink>(sink_args...)` 创建 sink；
  2. `make_shared<logger>(name, sink)` 包成 logger；
  3. `registry::initialize_logger()`：把全局 formatter `clone()` 进去、应用默认
     level、`flush_on`、error handler，并**自动注册**；同名 logger 已存在时抛
     `spdlog_ex`；
- `stdout_color_mt`、`basic_logger_mt`、`rotating_logger_mt` 等便捷函数都是
  `Factory::create<Sink>` 的薄封装，`Factory` 是模板参数，默认
  `synchronous_factory`，也可以传自定义工厂或 `async_factory`；
- 直接 `make_shared<logger>` 绕开了第 3 步：不套用全局配置、不自动注册；
  想纳入 registry 用 `register_logger`（保留自己的设置）或 `initialize_logger`
  （套用全局设置并注册）。

### 2.4 异步日志原理

```text
业务线程                                  后台线程（spdlog::details::thread_pool）
logger->info()                            worker_loop_()
  └─ async_logger::sink_it_                 └─ dequeue(async_msg)
       └─ pool->post_log(logger, msg, policy)      ├─ log   → backend_sink_it_()
            └─ mpmc_blocking_queue（有界）         │           └─ 各 sink->log()
                 └─ 存入 log_msg_buffer            │           └─ should_flush_ → backend_flush_()
                  + shared_ptr<async_logger>       ├─ flush → backend_flush_()
                                                   └─ terminate → 退出
```

- `init_thread_pool(q_size, threads)` 创建**全局共享线程池**；所有 `async_factory`
  创建的 logger 共用它。`async_logger` 内部保存的是 `weak_ptr<thread_pool>`，
  而队列里的每条 `async_msg` 持有 `shared_ptr<async_logger>`，因此 logger 在
  待处理消息没排空前不会被析构；
- 底层队列是 `mpmc_blocking_queue`（`mutex` + 两个条件变量 + `circular_q` 环形队列），
  队列容量固定；
- 三种溢出策略（`async_overflow_policy`）：
  - `block`：队列满时阻塞生产者（背压，`create_async` / `async_factory` 默认）；
  - `overrun_oldest`：队列满时覆盖最旧消息，`overrun_counter` 递增
    （`create_async_nb` / `async_factory_nonblock`）；
  - `discard_new`：队列满时丢弃新消息，`discard_counter` 递增；
- 线程池析构时向队列投递 `terminate` 消息（`block` 策略）再 `join`；队列 FIFO，
  所以终止消息之前排队的日志都会先被处理完，**`shutdown()` 返回时队列已排空**。
  Windows 下全局静态对象析构顺序不确定，因此异步日志必须在退出前显式
  `spdlog::shutdown()`；
- 异步模式下 `flush()` 也只是投递一条 flush 消息，排在它之前的日志之后执行，
  调用返回不代表已经完成刷盘；`flush_on(level)` 则由后台线程在处理每条消息后
  通过 `backend_sink_it_` 判断并调用 `backend_flush_`；
- 不想共享全局池时，也可以自己构造 `details::thread_pool` 直接传给 `async_logger`。

### 2.5 刷新策略原理

- 刷新分三层：`sink::flush()`（实际 I/O 刷新）→ `logger::flush()`（遍历该 logger
  所有 sink）→ `registry::flush_all()`（遍历**已注册** logger）；
- `flush_on(level)`：logger 在 `log_it_` / 异步后台处理完一条消息后，若
  `msg.level >= flush_level_` 就调用 `flush_()`；默认 `off`，即不自动刷新。
  全局 `spdlog::flush_on(level)` 会更新已注册 logger，并成为之后
  `initialize_logger` 的默认值；
- `flush_every(interval)`：registry 启动一个 `periodic_worker` 后台线程，
  用 `condition_variable::wait_for` 周期性调用 `flush_all()`；它**只刷新已注册
  logger**，且要求这些 logger 的 sink 线程安全；`shutdown()` 会析构该线程并 join；
- 文件 sink：`file_helper` 封装 `FILE*`，`flush()` 调用 `fflush`；构造或
  `set_buffer_size` 可指定 `buffer_size > 0`，通过 `setvbuf(..., _IOFBF, ...)`
  设置用户态全缓冲，减少系统调用；`fclose` 在 sink 析构时也会刷新 stdio 缓冲。
  注意 `fflush` 只把数据交给内核页缓存，真正落盘需要 `fsync`（`file_helper::sync()`
  存在但未暴露为 sink 接口）；
- 异步模式下批量处理 + 周期刷新可以把多次小写入合并，典型组合是
  `async logger + 缓冲文件 sink + flush_every`。

### 2.6 错误处理与线程模型

- 构造 logger / sink 失败会抛 `spdlog::spdlog_ex`，通常在启动阶段捕获；
- 运行期写日志时 sink 抛出的异常被 `SPDLOG_LOGGER_CATCH` 捕获并转给 error handler，
  默认 error handler 限速打印到 stderr，不会影响业务线程；也可通过
  `spdlog::set_error_handler` 自定义；
- logger 的 level 与 flush level 是原子变量；`_mt` sink 的 `log/flush/set_pattern/
  set_formatter` 都在 `base_sink<Mutex>` 里统一加锁；`_st` sink 完全不加锁；
- `set_default_logger` 不应与其它线程使用默认接口（`spdlog::info`）并发调用；
- 编译期日志宏（`SPDLOG_LOGGER_INFO` 等）受 `SPDLOG_ACTIVE_LEVEL` 控制，高于该级别
  的宏会被完全裁掉；低于该级别的宏展开为 `logger->log(...)` 调用，参数在运行期
  级别过滤之前就会被求值，因此不要在日志参数里写有副作用的耗时表达式。

---

## 3. 学习样例与极简用法

### 3.1 目录结构

```text
component/spdlog/
├── spdlog/                  spdlog v1.17.0 上游源码快照（include/、src/、example/ 等）
├── demo/                    学习样例（本仓库自己编写，非生产级）
│   ├── CMakeLists.txt
│   ├── custom_sink.h        MemorySink：内存环形缓冲 + 级别统计 + flush 计数
│   │                        SlowSink：sleep 模拟慢 I/O，观察异步后台线程与溢出
│   ├── ex01_logger.cpp      工厂创建 logger、registry、自定义创建 logger
│   ├── ex02_sink.cpp        内置 sink 组合、ringbuffer / callback / dist / ostream、
│   │                        自定义 MemorySink
│   ├── ex03_formatter.cpp   全局/单 logger/单 sink 的 set_pattern、填充截断、
│   │                        源码位置、UTC、自定义标识 %* 与 %?
│   ├── ex04_async.cpp       工厂异步创建、自定义 async_logger、block 背压、
│   │                        overrun_oldest / discard_new 溢出计数
│   ├── ex05_flush.cpp       手动 flush、flush_on、文件缓冲、flush_every、异步 flush
│   └── build/               CMake 构建产物与 logs/（可删除）
└── README.md                本文档
```

### 3.2 构建与运行

前置条件：虚拟机里已经 `cmake --build` + `cmake --install` 编译安装过 spdlog
（默认前缀 `/usr/local`；若装在自定义前缀，配置时加
`-DCMAKE_PREFIX_PATH=/your/prefix`）。样例通过 `find_package(spdlog CONFIG REQUIRED)`
链接 `spdlog::spdlog`，不需要联网。

```bash
cd component/spdlog/demo
cmake -S . -B build
cmake --build build -j

cd build
./ex01_logger
./ex02_sink
./ex03_formatter
./ex04_async
./ex05_flush
```

各样例预期要点：

- `ex01_logger`：工厂创建的 logger 自动注册；重复同名抛 `spdlog_ex`；`drop` 后可重建；
  自定义工厂 `TaggedFactory` 生效；自定义 logger 的 console sink 只收 `warn` 及以上；
- `ex02_sink`：`ringbuffer_sink` 只保留最近 5 条、取最后 3 条；`dist_sink` 同时写入
  console 与 `ostringstream`；自定义 `MemorySink` 保留最近 3 行并正确统计级别；
- `ex03_formatter`：普通调用 `%s/%#/%!` 无输出，宏/显式 `source_loc` 有输出；
  `%-10n`、`%8l`、`%5!n`、`%-6L` 对齐截断生效；`%*` 输出大写级别、`%?` 输出序号，
  file 与 console 的序号各自独立；
- `ex04_async`：block 策略下 100 条入队耗时明显受队列 8 + 每条 2ms 限制，
  `SlowSink` 在后台线程执行；`overrun_oldest` 与 `discard_new` 分别有挤出 / 丢弃计数，
  `shutdown()` 后队列内剩余消息全部处理完；
- `ex05_flush`：未注册 logger 不受 `flush_all()` 影响；`flush_on(err)` 触发 2 次，
  新 logger 继承全局 `flush_on(warn)` 触发 1 次；缓冲文件 flush 前为 0 字节、
  flush 后大于 0；`flush_every(200ms)` 在 700ms 内约触发 3 次；异步 logger 在
  `shutdown()` 后 flush 次数为 2。

### 3.3 极简用法

```cpp
#include <spdlog/spdlog.h>
#include <spdlog/sinks/basic_file_sink.h>

int main() {
    spdlog::info("hello {}", "spdlog");                       // 默认 logger
    auto file_logger = spdlog::basic_logger_mt("file", "logs/app.log", true);
    file_logger->warn("写入文件");                             // 工厂创建并注册
    file_logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");

    // 异步只需两步（退出前必须 shutdown）
    // spdlog::init_thread_pool(8192, 1);
    // auto async_logger = spdlog::basic_logger_mt<spdlog::async_factory>("async", "logs/async.log");
    spdlog::shutdown();
}
```

CMake 中只需：

```cmake
find_package(spdlog CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE spdlog::spdlog)
```

更完整的 API 用法集中在 `demo/*.cpp` 的注释中，尤其是 `ex01`～`ex05` 对应的源码
（logger 创建、sink 扩展、pattern/自定义标识、异步、flush）。

### 3.4 源码阅读路径

1. `include/spdlog/spdlog.h`、`details/registry-inl.h`：全局 API、默认 logger、
   registry 与 `initialize_logger` 流程；
2. `logger.h` / `logger-inl.h`：`log_it_`、`should_flush_`、`set_formatter`；
3. `sinks/base_sink.h` / `-inl.h`、`sinks/sink.h`：锁策略与 sink 接口；
4. `pattern_formatter.h` / `-inl.h`：pattern 编译、填充/截断、`full_formatter`、
   自定义标识扩展；
5. `async.h`、`async_logger-inl.h`、`details/thread_pool-inl.h`、
   `details/mpmc_blocking_q.h`、`details/circular_q.h`：异步队列、溢出策略、
   线程池析构与消息拷贝；
6. `details/file_helper-inl.h`、`sinks/basic_file_sink-inl.h`：文件打开、
   `setvbuf` 缓冲、`fflush`；
7. `details/periodic_worker.h`、`details/registry.h`：周期刷新线程与 shutdown。

---

## 4. 学习边界与后续方向

- 本目录的样例只用于学习 spdlog 的用法与内部机制，不追求生产级封装；
  `spdlog/` 内的源码是上游快照，不按本仓库风格改写。
- 未在样例中展开的能力：backtrace 环形缓冲、MDC（`%&`）、限流/节流宏
  （`spdlog/rate_limit.h`）、自定义 `spdlog::formatter` 子类、外部 fmt /
  `std::format` 切换、UDP/TCP/syslog 等平台 sink。
- 后续可扩展的练习：
  - 对比同步 logger 与异步 logger 在高并发下的吞吐 / 延迟（结合 `bench/`）；
  - 自定义 sink 做日志聚合/采样/异步发送，练习异常处理与错误回调；
  - 自定义工厂统一注入 pattern、level 与指标；
  - 结合 `flush_every` 与自定义缓冲 sink 观察背压和丢失边界；
  - 阅读 `tests/` 中 `test_async.cpp`、`test_pattern_formatter.cpp` 理解边界行为。
