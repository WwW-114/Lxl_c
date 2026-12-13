# 可被 tcp_p2p 通过 add_subdirectory 引入，也可以单独构建静态库。
cmake_minimum_required(VERSION 3.16)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(user_net_buffer LANGUAGES C)
endif()

# ---- 缓冲区后端选择 ----
# original : peer 原有的固定 recv 数组 + 动态 send 缓冲
# ring     : RingBuffer
# chain    : ChainBuffer
set(UNB_BUFFER_BACKEND "original" CACHE STRING
    "user_net_buffer backend: original | ring | chain")
set_property(CACHE UNB_BUFFER_BACKEND
             PROPERTY STRINGS original ring chain)

if(UNB_BUFFER_BACKEND STREQUAL "original")
    set(UNB_BUFFER_DEF PEER_BUFFER_ORIGINAL=1)
elseif(UNB_BUFFER_BACKEND STREQUAL "ring")
    set(UNB_BUFFER_DEF PEER_BUFFER_RING=1)
elseif(UNB_BUFFER_BACKEND STREQUAL "chain")
    set(UNB_BUFFER_DEF PEER_BUFFER_CHAIN=1)
else()
    message(FATAL_ERROR
        "UNB_BUFFER_BACKEND must be original, ring or chain, got: '${UNB_BUFFER_BACKEND}'")
endif()

message(STATUS "user_net_buffer backend: ${UNB_BUFFER_BACKEND}")

add_library(user_net_buffer STATIC
    src/peer_buffer.c
)

target_include_directories(user_net_buffer PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(user_net_buffer PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)

# 关键：必须是 PUBLIC。
# peer.h 里的 peer_t 直接内嵌 peer_buffer_t，结构体布局由这个宏决定；
# 任何 include peer.h 的目标必须看到同一个宏，否则 tcp_p2p 与静态库
# 对 peer_t 的布局理解不一致，会出现难以定位的问题。
target_compile_definitions(user_net_buffer PUBLIC
    ${UNB_BUFFER_DEF}
)

if(MSVC)
    target_compile_options(user_net_buffer PRIVATE
        /W4
        /utf-8
    )
else()
    target_compile_options(user_net_buffer PRIVATE
        -Wall
        -Wextra
        -Wpedantic
    )
endif()
