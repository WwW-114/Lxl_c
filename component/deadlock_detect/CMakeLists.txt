cmake_minimum_required(VERSION 3.10)

project(deadlock_detect_demo LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)

add_executable(deadlock_detect_demo
    main.cpp
    DeadlockDetector.cpp
    DirectedGraph.cpp
    TrackedMutex.cpp
)

target_include_directories(deadlock_detect_demo PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

if(MSVC)
    # 源码注释是 UTF-8，避免 MSVC 按本地代码页解析
    target_compile_options(deadlock_detect_demo PRIVATE /utf-8)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(deadlock_detect_demo PRIVATE -Wall -Wextra -pthread)
endif()

target_link_libraries(deadlock_detect_demo PRIVATE Threads::Threads)
