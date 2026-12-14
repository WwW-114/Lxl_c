cmake_minimum_required(VERSION 3.10)

# 需要 C 语言：直接编译 ../threadpool 下已有的 C 线程池源码
project(timer_demo LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)

# 复用的 C 线程池目录（与 Timer 同级）。
# 如果以后移动了目录，改这里或者配置时 -DTHREADPOOL_DIR=...
set(THREADPOOL_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/../threadpool"
    CACHE PATH "Path to the existing C threadpool directory")

add_executable(timer_demo
    main.cpp
    TimeWheel.cpp
    TimerScheduler.cpp
    ${THREADPOOL_DIR}/threadpool.c
    ${THREADPOOL_DIR}/task_queue.c
)

target_include_directories(timer_demo PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${THREADPOOL_DIR}
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(timer_demo PRIVATE -Wall -Wextra -pthread)
endif()

target_link_libraries(timer_demo PRIVATE Threads::Threads)
