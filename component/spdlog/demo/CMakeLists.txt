cmake_minimum_required(VERSION 3.16)

project(spdlog_demo LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 虚拟机里已编译安装 spdlog（默认装到 /usr/local）。
# 如果装在自定义前缀，配置时加：cmake -S . -B build -DCMAKE_PREFIX_PATH=/your/prefix
find_package(spdlog CONFIG REQUIRED)

set(SPDLOG_DEMOS
    ex01_logger
    ex02_sink
    ex03_formatter
    ex04_async
    ex05_flush
)

foreach(demo IN LISTS SPDLOG_DEMOS)
    add_executable(${demo} ${demo}.cpp)

    # 打开 TRACE 级别，SPDLOG_DEBUG / SPDLOG_LOGGER_INFO 等宏才不会被编译期裁掉
    target_compile_definitions(${demo} PRIVATE SPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_TRACE)

    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${demo} PRIVATE -Wall -Wextra)
    endif()

    # spdlog::spdlog 是编译库目标（内部已带上 fmt 依赖和头文件路径）；
    # 想用纯头文件模式可改成 spdlog::spdlog_header_only
    target_link_libraries(${demo} PRIVATE spdlog::spdlog)
endforeach()
