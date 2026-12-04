cmake_minimum_required(VERSION 3.16)

project(lock_free_queue LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)

option(LFQ_TSAN "Build with ThreadSanitizer (GCC/Clang only)" OFF)

if(MSVC)
  set(LFQ_COMMON_FLAGS /W4 /utf-8)
else()
  set(LFQ_COMMON_FLAGS -Wall -Wextra -Wpedantic -g)
endif()

if(LFQ_TSAN)
  if(MSVC)
    message(FATAL_ERROR "LFQ_TSAN is only supported by GCC/Clang")
  endif()
  add_compile_options(-fsanitize=thread -fno-omit-frame-pointer -O1)
  add_link_options(-fsanitize=thread)
endif()

# 纯头文件库：只承载 include 路径、线程库和警告选项
add_library(lfq INTERFACE)
target_include_directories(lfq INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(lfq INTERFACE Threads::Threads)
target_compile_options(lfq INTERFACE ${LFQ_COMMON_FLAGS})

enable_testing()

set(LFQ_TESTS
    test_spinlock
    test_spsc_ring
    test_mpmc_bounded_ring
    test_michael_scott_queue
)

foreach(test_name IN LISTS LFQ_TESTS)
    add_executable(${test_name} tests/${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE lfq)
    add_test(NAME ${test_name} COMMAND ${test_name})
    set_tests_properties(${test_name} PROPERTIES TIMEOUT 60)
endforeach()
