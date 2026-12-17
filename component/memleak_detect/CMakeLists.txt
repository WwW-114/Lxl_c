cmake_minimum_required(VERSION 3.16)

project(memleak_detect_demo LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 条件编译开关：
#   默认 OFF —— 先按正常方式运行程序，检测组件完全不参与编译；
#   怀疑有内存泄漏时重新配置为 ON —— 定义 MEMLEAK_DETECT_ENABLE 并加入实现文件。
option(MEMLEAK_DETECT "开启内存泄漏检测组件" OFF)

add_executable(memleak_detect_demo
    main.cpp
    module_a.cpp
    module_b.cpp
    module_c.c
)

target_include_directories(memleak_detect_demo PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

if(MEMLEAK_DETECT)
    target_sources(memleak_detect_demo PRIVATE MemLeakDetect.cpp)
    target_compile_definitions(memleak_detect_demo PRIVATE MEMLEAK_DETECT_ENABLE)
    message(STATUS "内存泄漏检测：已开启 (MEMLEAK_DETECT_ENABLE)")
else()
    message(STATUS "内存泄漏检测：已关闭（可用 -DMEMLEAK_DETECT=ON 开启）")
endif()

if(MSVC)
    # 源码注释是 UTF-8，避免 MSVC 按本地代码页解析
    target_compile_options(memleak_detect_demo PRIVATE /utf-8 /W4)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(memleak_detect_demo PRIVATE -Wall -Wextra)
endif()
