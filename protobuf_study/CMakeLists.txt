cmake_minimum_required(VERSION 3.16)
project(protobuf_study LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 优先用 protobuf 自带的 CMake config 包（文件名是小写 protobuf-config.cmake）。
# protobuf 4.x/5.x 必须走它，因为要靠它把 absl 等依赖传递进来；
# 找不到再退回 CMake 自带的 FindProtobuf 模块（apt 安装的 3.x 两种都能走）。
find_package(protobuf CONFIG QUIET)
if(NOT TARGET protobuf::libprotobuf)
  find_package(Protobuf REQUIRED)
endif()

if(DEFINED protobuf_VERSION)
  message(STATUS "Protobuf version: ${protobuf_VERSION}")
elseif(DEFINED Protobuf_VERSION)
  message(STATUS "Protobuf version: ${Protobuf_VERSION}")
endif()

# protoc 可执行文件：优先用 imported target，避免 PATH 里的 protoc 和库版本不一致
if(TARGET protobuf::protoc)
  set(PB_PROTOC "$<TARGET_FILE:protobuf::protoc>")
elseif(Protobuf_PROTOC_EXECUTABLE)
  set(PB_PROTOC "${Protobuf_PROTOC_EXECUTABLE}")
else()
  find_program(PB_PROTOC NAMES protoc)
  if(NOT PB_PROTOC)
    message(FATAL_ERROR "找不到 protoc，请安装 protobuf-compiler")
  endif()
endif()

# ---------------------------------------------------------------------------
# 1) protoc 生成 C++ 代码
#    手写 add_custom_command 而不是用 protobuf_generate_cpp，是为了把
#    “-I 根目录、import 路径、生成目录”三者的关系摊开看清楚。
# ---------------------------------------------------------------------------
set(PB_PROTO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/proto")
set(PB_GEN_DIR    "${CMAKE_CURRENT_BINARY_DIR}/generated")

# 所有 proto 一次交给 protoc：文件之间有 import 时依赖关系最简单可靠。
set(PB_PROTOS
  study/basic/v1/basic.proto
  study/common/v1/common.proto
  study/chat/v1/chat.proto
)

set(PB_SRCS)
set(PB_HDRS)
set(PB_PROTO_FILES)
foreach(_p IN LISTS PB_PROTOS)
  get_filename_component(_dir  "${_p}" DIRECTORY)   # study/chat/v1
  get_filename_component(_name "${_p}" NAME_WE)     # chat
  set(_out_dir "${PB_GEN_DIR}/${_dir}")
  file(MAKE_DIRECTORY "${_out_dir}")                # 先把输出子目录建好，不依赖 protoc 自己创建

  list(APPEND PB_SRCS        "${_out_dir}/${_name}.pb.cc")
  list(APPEND PB_HDRS        "${_out_dir}/${_name}.pb.h")
  list(APPEND PB_PROTO_FILES "${PB_PROTO_ROOT}/${_p}")
endforeach()

add_custom_command(
  OUTPUT ${PB_SRCS} ${PB_HDRS}
  COMMAND ${PB_PROTOC}
          --cpp_out=${PB_GEN_DIR}
          -I${PB_PROTO_ROOT}
          ${PB_PROTO_FILES}
  DEPENDS ${PB_PROTO_FILES}
  COMMENT "用 protoc 生成 .pb.h / .pb.cc"
  VERBATIM
)

# 生成代码 + protobuf 运行库打成一个静态库，示例和测试统一链接它。
# 生成的头文件在 PB_GEN_DIR 下，所以包含方式是 "study/chat/v1/chat.pb.h"。
add_library(pb_protos STATIC ${PB_SRCS} ${PB_HDRS})
target_include_directories(pb_protos PUBLIC "${PB_GEN_DIR}")
target_link_libraries(pb_protos PUBLIC protobuf::libprotobuf)

# ---------------------------------------------------------------------------
# 2) 示例程序
# ---------------------------------------------------------------------------
function(pb_add_exe target)
  add_executable(${target} ${ARGN})
  target_link_libraries(${target} PRIVATE pb_protos)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(${target} PRIVATE -Wall -Wextra)
  endif()
endfunction()

pb_add_exe(ex01_basic       src/ex01_basic.cpp)
pb_add_exe(ex02_full        src/ex02_full.cpp)
pb_add_exe(ex03_wire_format src/ex03_wire_format.cpp)

# ---------------------------------------------------------------------------
# 3) 测试（ctest）
# ---------------------------------------------------------------------------
include(CTest)
if(BUILD_TESTING)
  pb_add_exe(test_serialization tests/test_serialization.cpp)
  add_test(NAME protobuf_serialization COMMAND test_serialization)
endif()
