# protobuf —— Protocol Buffers 序列化、协议编写与 C++ 使用学习

`protobuf_study` 是在 Linux 虚拟机上用 **C++17 + CMake** 学习 Google
**Protocol Buffers（protobuf）** 的独立学习项目，使用 proto3 语法，重点是：

- `.proto` 协议文件的编写、`protoc` 编译流程与 CMake 集成；
- C++ 序列化 / 反序列化 API 与生成代码的使用方式；
- wire format（二进制线格式）编码规则；
- `package`、`import` 与 C++ 命名空间的对应关系；
- 字段编号、兼容性与协议演进等工程经验。

项目提供 3 个由浅入深的示例和 1 个基于 `ctest` 的断言测试，**仅用于学习**，
不追求生产级封装。

| 项 | 说明 |
|----|------|
| 语言 / 平台 | C++17 / Linux 虚拟机（protobuf 本身跨平台；样例仅在 Linux 验证） |
| 依赖 | protobuf：`protoc` 编译器 + `libprotobuf` 运行库；Ubuntu 安装包为 `protobuf-compiler`、`libprotobuf-dev`；已验证版本 **3.21.12** |
| 构建 | CMake ≥ 3.16；优先 `find_package(protobuf CONFIG QUIET)`，找不到回退 `find_package(Protobuf REQUIRED)`（当前虚拟机走的是 FindProtobuf 模块） |
| 代码生成 | `protoc --cpp_out` 生成到 `build/generated/`，与生成代码一起编成静态库 `pb_protos` |
| 测试 | `ctest --test-dir build --output-on-failure`（自写断言，无第三方测试框架） |

---

## 1. 目录结构

```text
protobuf_study/
├── CMakeLists.txt               protoc 代码生成 + 静态库 pb_protos + 示例 + ctest
├── proto/
│   └── study/
│       ├── basic/v1/basic.proto    package study.basic.v1：基础标量消息 + EncodingLab
│       ├── common/v1/common.proto  package study.common.v1：公共 UserSummary（跨文件引用）
│       └── chat/v1/chat.proto      package study.chat.v1：枚举、嵌套消息、oneof、map 等综合消息
├── src/
│   ├── demo_util.h                 十六进制打印与简单断言工具
│   ├── ex01_basic.cpp              基础序列化/反序列化、默认值、文件读写
│   ├── ex02_full.cpp               ChatMessage 综合字段的构造、修改与往返校验
│   └── ex03_wire_format.cpp        编码规则逐字节对照 + 手写最小 wire 解码器
├── tests/
│   └── test_serialization.cpp      12 组断言，通过 ctest 运行
└── README.md                       本文档
```

构建后还会生成 `build/`（其中 `build/generated/` 是 protoc 的输出目录），可随时删除重建。

---

## 2. protobuf 是什么

Protocol Buffers 是 Google 开源的**接口定义语言（IDL）+ 二进制序列化**方案：
先用 `.proto` 描述数据结构（schema），再由 `protoc` 生成目标语言的类，程序通过这些类
读写对象，序列化结果是不含字段名的紧凑二进制字节流。

**核心特点**

- **schema 驱动**：二进制里只有字段编号和类型信息，字段名不参与编码；
  收发双方依赖同一份 `.proto` 解释字节。
- **语言、平台无关**：同一份 `.proto` 可以生成 C++、Java、Python、Go 等代码。
- **向后 / 向前兼容**：新增字段老代码会忽略并保留为 unknown field（C++ 实现会原样带回）；
  只要不修改已有字段的编号和线类型（wire type），新老程序可以混跑。
- **紧凑、解析快**：字段用编号 + varint/定长/长度前缀表示；默认值不写入字节流。

**它不负责什么（常见误区）**

- 不负责传输：protobuf 没有定义会话、重传、连接管理，需要配合 TCP/UDP/HTTP 等使用。
- **不是自定界（self-delimiting）**：一条消息序列化后没有长度头，直接拼接两条消息的
  字节，解析时会按“合并（merge）”语义处理。网络传输多条消息时必须自己做分帧
  （如 4 字节长度前缀或 varint 长度），这正是 `netio/` 里粘包/拆包要解决的问题。
- 不保证安全：不加密、不压缩、不做签名；不可信输入需要在解析后自行校验业务字段。
- 不适合超大单条消息：经验上单条消息超过 1MB 就要考虑拆分或流式方案。

**版本背景**：本项目使用 `syntax = "proto3";`。更早的 proto2 有 `required`、显式默认值、
扩展（extensions）和 group；新版本 protobuf 还引入了 editions（`edition = "2023"`），
初学阶段先掌握 proto3 即可，proto2 语法在旧项目中仍会遇到。

---

## 3. `.proto` 文件编写（proto3）

### 3.1 文件骨架

```proto
syntax = "proto3";              // 第一条非注释语句；不写默认按 proto2 解析
package study.chat.v1;          // 决定 proto 全限定名，也决定生成的 C++ 命名空间

import "study/common/v1/common.proto";      // 路径相对于 protoc 的 -I 根目录
import "google/protobuf/timestamp.proto";   // 官方 well-known type

message ChatMessage { ... }
```

### 3.2 字段声明：类型 名字 = 编号

```proto
string username = 1;      // = 1 是字段编号，不是默认值
bool   remember_me = 4;
```

| proto 类型 | C++ 类型 | wire type | 说明 |
|------------|----------|-----------|------|
| `int32` / `int64` / `uint32` / `uint64` | `int32_t` / `int64_t` / `uint32_t` / `uint64_t` | 0（varint） | 负数 `int32`/`int64` 固定占 10 字节 |
| `sint32` / `sint64` | `int32_t` / `int64_t` | 0（varint） | ZigZag 编码，适合可能为负的字段 |
| `bool` | `bool` | 0（varint） | 0 / 1 |
| `enum` | 枚举类型 | 0（varint） | proto3 第一个枚举值必须为 0 |
| `fixed32` / `sfixed32` | `uint32_t` / `int32_t` | 5（32 位定长） | 固定 4 字节小端 |
| `fixed64` / `sfixed64` | `uint64_t` / `int64_t` | 1（64 位定长） | 固定 8 字节小端 |
| `float` / `double` | `float` / `double` | 5 / 1 | IEEE-754 小端 |
| `string` | `std::string` | 2（LEN） | UTF-8 文本 |
| `bytes` | `std::string` | 2（LEN） | 任意二进制，可包含 `'\0'` |

**字段编号规则**

- 范围 1 ~ 536,870,911（2²⁹−1）；19000~19999 保留给 protobuf 实现，不能使用。
- 1~15 的 tag 只占 1 字节，16~2047 占 2 字节；高频字段优先用小编号。
- 同一 message 内编号不能重复；编号是二进制格式的唯一标识，上线后不能改。
- 删除字段用 `reserved 5, 6;` / `reserved "legacy_payload";` 保留编号和名字
  （proto3 中一条 `reserved` 不能同时混写编号和名字），防止后续误复用。

**默认值与 presence**

- proto3 标量默认值：`0`、`false`、空串、空 bytes；枚举默认是第一个值（必须为 0）。
- 默认值不会写入字节流（这就是“空消息序列化后 0 字节”的原因）。
- 消息字段、oneof 成员有显式存在性（`has_xxx()` / `xxx_case()`）。
- proto3 标量默认没有 presence；需要区分“未设置”和“设置为 0”时用 `optional` 关键字
  （protoc ≥ 3.15；3.12~3.14 需要加 `--experimental_allow_proto3_optional`），
  生成 `has_xxx()`，显式设置成默认值也会编码。

### 3.3 复合类型

- **`repeated`**：如 `repeated string mentions = 12;`。proto3 中数值 / bool / enum 的
  repeated 默认 packed，可用 `[packed = false]` 关闭；string / bytes / 子消息不能 packed；
  解析器必须同时接受 packed 与 unpacked 两种写法。
- **`map`**：如 `map<string, string> headers = 13;`，本质是 `repeated MapEntry { key = 1; value = 2; }`；
  键只能是整数 / bool / string 类型（不能是浮点、bytes、枚举、消息）；不能与 `repeated` 连用；
  序列化和遍历顺序不保证。
- **`oneof`**：同一时刻只有一个成员生效，设置一个分支会清掉其它分支；用 `content_case()`
  查询当前分支；oneof 内不能放 `repeated` 或 `map`。
- **嵌套消息**：如 `ChatMessage.ClientInfo`，C++ 类型是 `ChatMessage::ClientInfo`。
- **枚举**：枚举值名属于所在作用域（顶层枚举属于 package 作用域），同一作用域内不同枚举的
  值名不能重复，所以约定加枚举名前缀（`MESSAGE_TYPE_`）；proto3 是开放枚举，未知值会按数值保留。
- **well-known types**：`google.protobuf.Timestamp`（seconds + nanos）、`Duration`、`Empty`、
  `Any`、`Struct` 以及包装类型（`Int32Value` 等）。本项目的 `ChatMessage.sent_at` 使用了
  `Timestamp`，在 C++ 中需要从 `std::chrono` 转换秒和纳秒。
- **其它**：`import public` 用于转发导出，`import weak` 已废弃；字段选项如
  `[deprecated = true]`、`[packed = false]`；文件选项如 `optimize_for = LITE_RUNTIME`。

### 3.4 命名与目录约定

- 文件名 `lower_snake_case.proto`；message / service / rpc 类型用 `PascalCase`；
  字段 `lower_snake_case`，repeated 字段用复数；枚举类型 `PascalCase`，枚举值
  `UPPER_SNAKE_CASE` 且加枚举名前缀。
- 避免使用 C++ 关键字作为字段名（如 `class`、`new`），避免与生成的方法名冲突。
- **目录结构对齐 package**：`proto/study/chat/v1/chat.proto` ↔ `package study.chat.v1`，
  生成头文件路径与之一一对应，避免不同包的同名 `.proto` 生成出重名头文件。

### 3.5 字段兼容性（协议演进）

- **可新增字段**：老代码忽略并保留为 unknown field（C++ 实现 3.5+ 支持），重新序列化时原样带出。
- **不可修改编号、不可复用已删除编号**；删除先 `reserved`。
- **修改类型**只有同一 wire type 家族内二进制兼容（`int32/uint32/int64/uint64/bool`；
  `sint32/sint64`；`fixed32/sfixed32/float`；`fixed64/sfixed64/double`；`string/bytes`
  在合法 UTF-8 时），且语义可能变化；`int32` ↔ `sint32` 虽然 wire type 都是 varint，
  但数值解释不同，属于不兼容修改。
- **字段重命名**二进制兼容，但会破坏 TextFormat / JSON / 反射等按名访问的方式。
- **枚举只增不改语义**，0 值保留为 `UNSPECIFIED`；老代码读到未知枚举值时按未知处理。
- 不兼容改动应开新版本包（如 `study.chat.v2`），而不是修改 `v1` 的旧字段。

---

## 4. protoc 编译与 CMake 集成

### 4.1 编译流程

```text
proto/**/*.proto
   │  protoc -I proto --cpp_out=build/generated ...
   ▼
build/generated/study/chat/v1/chat.pb.h / chat.pb.cc   （+ 其它 .proto 的生成文件）
   │  与 protobuf::libprotobuf 一起编译链接
   ▼
静态库 pb_protos ──► ex01_basic / ex02_full / ex03_wire_format / test_serialization
```

不经过 CMake 的手写命令：

```bash
cd protobuf_study
mkdir -p gen
protoc -I proto --cpp_out=gen \
  proto/study/basic/v1/basic.proto \
  proto/study/common/v1/common.proto \
  proto/study/chat/v1/chat.proto
find gen -type f
```

- `-I`（或 `--proto_path`）指定 import 的根目录；`import "study/common/v1/common.proto"`
  相对这个根目录解析，不是相对当前 `.proto` 文件。
- 生成路径 = `.proto` 相对 `-I` 的路径，扩展名换成 `.pb.h` / `.pb.cc`；
  C++ 中按生成路径包含：`#include "study/chat/v1/chat.pb.h"`。
- 生成代码自带序列化后的 descriptor 数据，运行期不再读取 `.proto`；`.proto` 只在编译期
  和调试工具（`protoc --decode`）中使用。
- 生成文件不要手改，也不要提交到源码目录；改 `.proto` 后重新构建会自动重新生成。

### 4.2 生成代码命名规则

以 `study.chat.v1` 为例：

| `.proto` 定义 | 生成的 C++（`study::chat::v1` 命名空间下） |
|---------------|---------------------------------------------|
| `package study.chat.v1;` | `namespace study::chat::v1`（C++ 嵌套命名空间） |
| `message ChatMessage` | `ChatMessage`（final 类，继承 `google::protobuf::Message`） |
| 嵌套 `message ClientInfo` | `ChatMessage::ClientInfo` |
| `uint64 msg_id = 1;` 等标量 / `string` / `bytes` | `msg_id()`、`set_msg_id()`、`mutable_msg_id()`、`clear_msg_id()` |
| 子消息 `UserSummary sender = 2;` | `has_sender()`、`sender()`、`mutable_sender()`、`clear_sender()`、`release_sender()` |
| `repeated string mentions = 12;` | `mentions_size()`、`mentions(i)`、`add_mentions()`、`mutable_mentions()` |
| `map<string, string> headers = 13;` | `headers_size()`、`headers()`、`mutable_headers()`（`google::protobuf::Map<std::string, std::string>`） |
| `oneof content { TextContent text = 10; ImageContent image = 11; }` | `ChatMessage::ContentCase`：`kText` / `kImage` / `CONTENT_NOT_SET`；`content_case()`、`has_text()`、`text()`、`mutable_text()` |
| `enum MessageType` | 常量 `MESSAGE_TYPE_TEXT` 等（3.21.12 生成，见下方版本差异）；辅助函数 `MessageType_IsValid()`、`MessageType_Name()`、`MessageType_Parse()`、`MessageType_descriptor()` |
| `google.protobuf.Timestamp sent_at = 4;` | `has_sent_at()`、`sent_at()`、`mutable_sent_at()`，类型为 `google::protobuf::Timestamp` |

> **枚举值命名的版本差异**：本项目的 proto 里枚举值本身带 `MESSAGE_TYPE_` 前缀。
> 在验证版本 protobuf 3.21.12 上，生成头文件里的枚举常量就是 `MESSAGE_TYPE_TEXT`、
> `MESSAGE_TYPE_IMAGE` 等，直接位于包命名空间中；较老的 protobuf 3.x 会在前面再加
> 枚举类型名，生成 `MessageType_MESSAGE_TYPE_TEXT`。写代码前先打开
> `build/generated/.../*.pb.h` 确认实际常量名（或 `grep MESSAGE_TYPE_ build/generated/...`）。

### 4.3 CMake 集成

`CMakeLists.txt` 做了四件事：

1. **查找 protobuf**：先用 `find_package(protobuf CONFIG QUIET)` 尝试 protobuf 自带的
   CMake config 包（较新的 protobuf 4.x/5.x 依赖 absl，推荐走 config 包传递依赖）；
   如果没找到 `protobuf::libprotobuf` 目标，再 `find_package(Protobuf REQUIRED)` 使用
   CMake 自带的 FindProtobuf 模块（当前虚拟机的 3.21.12 没有 config 包，走的是回退路径）。
2. **定位 protoc**：依次使用 `$<TARGET_FILE:protobuf::protoc>`、
   `Protobuf_PROTOC_EXECUTABLE`、`find_program(protoc)`，保证 protoc 与库来自同一套安装。
3. **生成代码**：`add_custom_command` 一次调用 protoc 生成全部 3 个 `.proto`，输出写到
   `build/generated/`，`DEPENDS` 列出全部 `.proto`，任一 `.proto` 改变都会触发重新生成；
   生成文件与 `protobuf::libprotobuf` 一起编进静态库 `pb_protos`，并以 `PUBLIC`
   导出生成头目录和 protobuf 依赖。
4. **示例与测试**：`pb_add_exe()` 统一链接 `pb_protos` 并开启 `-Wall -Wextra`；
   `include(CTest)` 后注册 `protobuf_serialization` 测试。

> 这里没有使用 FindProtobuf 的 `protobuf_generate_cpp()` 快捷函数，而是把 `-I`
> 根目录、import 路径、输出目录和依赖关系显式写出来，便于看清 protoc 的调用方式；
> 实际项目用 `protobuf_generate_cpp()` 或 protobuf 的 `protobuf_generate()` 也可以。

### 4.4 版本一致性

- `protoc` 与 `libprotobuf` 的头文件 / 库必须是同一版本（至少来自同一发行版同源安装）。
  生成的头文件开头会用 `PROTOBUF_VERSION` 检查，不一致会在编译或链接阶段报错。
- 用 `protoc --version`、`pkg-config --modversion protobuf`、`ldd build/ex01_basic | grep protobuf`
  核对版本与链接的库。
- 不要混用 conda、源码安装、系统 apt 的多套 protobuf。

---

## 5. C++ 序列化与反序列化 API

### 5.1 常用读写接口

| 接口 | 作用 |
|------|------|
| `bool SerializeToString(std::string* out) const` | 序列化到 `std::string`，**覆盖**原有内容 |
| `bool ParseFromString(const std::string& in)` | 从字符串解析，解析前会先 `Clear()` |
| `size_t ByteSizeLong() const` | 返回序列化后的字节数，可用于预分配缓冲 |
| `bool SerializeToArray(void* buf, int size) const` / `bool ParseFromArray(const void* buf, int size)` | 直接读写内存缓冲，避免中间 `std::string` 拷贝 |
| `bool SerializeToOstream(std::ostream*) const` / `bool ParseFromIstream(std::istream*)` | 流读写；文件请以 `std::ios::binary` 打开 |
| `bool MergeFromString(const std::string&)` / `void MergeFrom(const Message&)` | 合并而非覆盖：标量覆盖、repeated 追加 |
| `std::string DebugString() const` | 调试打印文本格式，**仅供日志/调试，不要反解析** |

- proto3 下 `SerializeToString` 一般不会失败（没有 required 字段），但仍要检查返回值；
  `ParseFromString` 遇到截断、非法 tag、错误 UTF-8 时会返回 `false`。
- 解析失败时对象可能处于半解析状态：解析到新对象上，确认成功后再使用。
- 两条消息的序列化字节直接首尾拼接后再解析，等价于 merge：标量后者覆盖前者，repeated 追加。
  这也是“protobuf 不自定界、网络传输需要分帧”的原因。

最小示例：

```cpp
#include "study/chat/v1/chat.pb.h"

study::chat::v1::ChatMessage msg;
msg.set_msg_id(1001);
msg.mutable_sender()->set_uid(42);
msg.mutable_text()->set_text("你好");
msg.add_mentions("小红");
(*msg.mutable_headers())["trace-id"] = "abc-123";

std::string raw;
if (!msg.SerializeToString(&raw)) { /* 处理失败 */ }

study::chat::v1::ChatMessage recv;
if (!recv.ParseFromString(raw)) { /* 处理失败 */ }
// recv.msg_id() == 1001，recv.content_case() == ChatMessage::kText
```

### 5.2 访问器与内存所有权

- 标量 / string / bytes：`xxx()`、`set_xxx()`、`mutable_xxx()`、`clear_xxx()`。
- 子消息：`xxx()`（不存在时返回默认实例）、`mutable_xxx()`（不存在则创建并返回指针）、
  `has_xxx()`、`clear_xxx()`、`release_xxx()`（交出所有权）、`set_allocated_xxx()`（接管所有权）。
- `mutable_xxx()` 返回的指针归父消息所有，**不要 delete**。
- repeated：`xxx_size()`、`xxx(i)`、`add_xxx()`、`mutable_xxx()`；消息类型的 repeated 用
  `add_xxx()` 返回指针。
- map：`xxx_size()`、`xxx()`、`mutable_xxx()`；读取用 `.at(key)` / `.find(key)`，
  写入用 `(*mutable_xxx())[key] = value`。
- oneof：用 `xxx_case()` 判断分支，`mutable_xxx()` 设置分支并清空其它分支。
- 顶层枚举辅助：`Enum_IsValid(int)`、`Enum_Name(v)`、`Enum_Parse(name, &v)`。
- 生成的消息对象不是 POD：不能 `memcpy`，拷贝请用拷贝构造 / 赋值。消息对象不是线程安全的：
  只读共享可以，多线程并发写需要各自持有对象或加锁。
- 一般不需要动态 `new` 生成的消息对象，栈对象或 `std::unique_ptr` 均可。

### 5.3 文件读写示例（ex01_basic）

```cpp
std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
req.SerializeToOstream(&ofs);

std::ifstream ifs(path, std::ios::binary);
LoginRequest from_file;
from_file.ParseFromIstream(&ifs);
```

文件内容就是裸的 protobuf 二进制，没有魔数或长度头，可以用 `xxd` 或
`protoc --decode` 验证。不要用文本模式打开（Windows 下会把 `\n` 转换掉）。

---

## 6. wire format 编码规则

### 6.1 tag 与 wire type

每个字段编码为 `tag + value`，tag 本身是 varint：

```text
tag = (field_number << 3) | wire_type
```

| wire type | 含义 | 对应类型 |
|:---------:|------|----------|
| 0 | varint | `int32` / `int64` / `uint32` / `uint64` / `sint32` / `sint64` / `bool` / `enum` |
| 1 | 64 位定长（小端） | `fixed64` / `sfixed64` / `double` |
| 2 | 长度前缀（varint 长度 + 字节） | `string` / `bytes` / 子消息 / packed repeated / map entry |
| 5 | 32 位定长（小端） | `fixed32` / `sfixed32` / `float` |
| 3 / 4 | 已废弃的 group | 不使用 |

### 6.2 各类型编码

- **varint**：每字节低 7 位为数据，最高位为续位，低位组在前；64 位整数最多 10 字节。
- **负数**：`int32` / `int64` 的负数先符号扩展到 64 位再编码，固定占 10 字节；
  `sint32` / `sint64` 用 ZigZag 映射（0→0，−1→1，1→2，−2→3，2→4 …），负数只占 1 字节。
- **fixed32 / fixed64 / float / double**：小端固定宽度，无长度前缀。
- **string / bytes / 子消息**：`tag(wire=2) + 长度(varint) + 内容`；子消息内部继续按
  tag / 值递归。
- **packed repeated**：`tag(wire=2) + 总长度 + 各元素编码拼接`，元素不再带 tag；
  proto3 数值类型默认如此。解析器对可打包类型必须同时接受 packed 和 unpacked
  （每个元素都带 tag）。
- **map**：每个 entry 是 `key = 1, value = 2` 的子消息，map 字段本身是 repeated entry；
  entry 顺序与序列化顺序不保证；重复 key 后者覆盖前者。
- **oneof**：线格式上没有特殊标记，各分支就是各自编号的普通字段；解析时后出现的分支
  清掉先出现的分支；未识别的编号进入 unknown fields。
- **默认值不编码**：proto3 标量等于默认值时不写出，所以空消息是 0 字节。
- **未知字段**：解析时遇到不认识的字段编号会按 wire type 跳过并保留（C++ 3.5+），
  重新序列化时原样输出。

### 6.3 本项目的逐字节对照（ex03_wire_format 验证）

| 消息 / 设置 | 序列化字节 | 说明 |
|-------------|------------|------|
| `EncodingLab { a = 150 }` | `08 96 01` | tag `(1<<3)\|0 = 0x08`；150 → `96 01` |
| `EncodingLab { a = -1 }` | `08 ff ff ff ff ff ff ff ff ff 01` | int32 负数符号扩展到 64 位，10 字节 |
| `EncodingLab { b = -1 }`（sint32） | `10 01` | ZigZag(−1) = 1 |
| `EncodingLab { c = 0x12345678 }` | `1d 78 56 34 12` | fixed32 小端 |
| `EncodingLab { d = "hi" }` | `22 02 68 69` | string：tag `0x22` + 长度 `02` + `'h'` `'i'` |
| `EncodingLab { nums = {1,2,3} }` | `2a 03 01 02 03` | packed repeated |
| 同上但 unpacked 写法 | `28 01 28 02 28 03` | 解析器同样接受 |
| `EncodingLab { big = 300 }` | `30 ac 02` | 300 = 0x12c |
| `ChatMessage { sender.uid = 42 }` | `12 02 08 2a` | 子消息：tag `0x12` + 长度 `02` + `08 2a` |
| `ChatMessage { headers["k"] = "v" }` | `6a 06 0a 01 6b 12 01 76` | map entry：key `0a 01 6b`，value `12 01 76` |
| `ChatMessage { text = "hi" }` | `52 04 0a 02 68 69` | oneof text 字段 10；内部 `TextContent.text` |
| `LoginRequest { username="lxl", client_version=3 }` | `0a 03 6c 78 6c 18 03` | 基础字段示例 |

> 精确字节比较只对“单字段消息”或“单条 map entry”成立。多字段消息的序列化顺序在规范中
> 不保证（protobuf 实现通常按字段编号顺序输出，map 顺序不保证），解析方不能依赖顺序。

### 6.4 用 protoc 命令行查看编码

```bash
# 带 schema 解码为文本格式（字段名 + 值）
protoc -I proto --decode=study.basic.v1.LoginRequest \
  proto/study/basic/v1/basic.proto < /tmp/pb_login_demo.bin

# 不带 schema：只显示字段编号和值，适合抓包/排查二进制
protoc --decode_raw < /tmp/pb_login_demo.bin

# 文本格式 -> 二进制
printf 'username: "lxl"\npassword: "123456"\nclient_version: 3\n' \
  | protoc -I proto --encode=study.basic.v1.LoginRequest \
      proto/study/basic/v1/basic.proto > /tmp/encoded.bin

xxd /tmp/encoded.bin     # 没有 xxd 可用 od -An -tx1 /tmp/encoded.bin
```

---

## 7. package 与 C++ 命名空间

- `package study.chat.v1;` → C++ 嵌套命名空间 `study::chat::v1`，点换成 `::`。
  C++ 没有单独覆盖命名空间的选项（Java 有 `java_package`、Go 有 `go_package`，
  C++ 只能通过 `package` 决定）。
- 跨 package 引用要在 `.proto` 里写全限定名：`study.common.v1.UserSummary sender = 2;`。
- `import` 只影响 proto 编译，不会在 C++ 里引入对方命名空间；C++ 中写全限定名或使用别名：

  ```cpp
  namespace chat   = study::chat::v1;
  namespace common = study::common::v1;

  common::UserSummary* sender = msg.mutable_sender();
  ```

- 嵌套消息：`ChatMessage::ClientInfo`；嵌套枚举的生成命名以生成头文件为准（不同版本有差异）。
- oneof 生成 `ChatMessage::ContentCase` 枚举与 `content_case()`。
- 生成头文件路径与 proto 相对 `-I` 的路径一致：`study/chat/v1/chat.pb.h`，
  include 时带上这个路径。
- 同一 package 下不同 `.proto` 里的 message / enum 不能重名（都会落在同一个 C++ 命名空间）；
  不同 package 下即使 message 同名也没问题。
- `using namespace` 只建议在 `.cpp` 的局部范围使用，头文件里用全限定名或命名空间别名，
  避免污染。

---

## 8. 示例与测试

### 8.1 文件职责

| 文件 | 说明 |
|------|------|
| `proto/study/basic/v1/basic.proto` | `LoginRequest` / `LoginResponse` 基础标量消息；`EncodingLab` 用于观察各种编码 |
| `proto/study/common/v1/common.proto` | 公共 `UserSummary`，演示跨文件 `import` 与跨 package 引用 |
| `proto/study/chat/v1/chat.proto` | `ChatMessage`：嵌套消息、枚举、`Timestamp`、oneof、repeated、map、bytes、reserved |
| `src/ex01_basic.cpp` | 构造 / 序列化 / 反序列化、默认值、空消息、`SerializeToOstream` 文件读写 |
| `src/ex02_full.cpp` | 综合消息各字段的赋值、oneof 切换语义、`DebugString()`、反序列化校验、枚举 `Name()` |
| `src/ex03_wire_format.cpp` | 编码逐字节核对、手工拼字节流解析、最小 wire 解码器 `dump_wire` |
| `tests/test_serialization.cpp` | 12 组断言：基础往返、默认值、手工字节解析、varint/ZigZag/fixed、packed/unpacked、完整消息、oneof、map、未知字段、拼接合并、枚举辅助、非法输入 |

### 8.2 构建、运行与测试

前置条件：Ubuntu 虚拟机已安装 protobuf（`protobuf-compiler`、`libprotobuf-dev`，
已验证 3.21.12）。

```bash
cd protobuf_study
cmake -S . -B build
cmake --build build -j

ctest --test-dir build --output-on-failure
./build/ex01_basic
./build/ex02_full
./build/ex03_wire_format
```

所有示例和测试应全部输出通过；`ex01_basic` 会把序列化结果写到
`/tmp/pb_login_demo.bin`，供上面的 `protoc --decode` / `--decode_raw` 练习。

---

## 9. 常见问题与排查

| 现象 | 原因与处理 |
|------|------------|
| `Could NOT find Protobuf` | 未安装 `libprotobuf-dev`，或安装在自定义前缀：配置时加 `-DCMAKE_PREFIX_PATH=/path/to/prefix` |
| `protoc: command not found` | 未安装 `protobuf-compiler` |
| `This file was generated by a newer/older version of protoc...` | `protoc` 与 `libprotobuf` 版本不一致；统一安装来源，查 `protoc --version` 与 `ldd build/ex01_basic \| grep protobuf` |
| `...proto: File not found` / import 找不到 | `-I` 根目录不对；import 路径必须相对于 `-I` 根（这里是 `proto/`） |
| `Import "google/protobuf/timestamp.proto" was not found` | 缺 protobuf 标准 proto 文件（`libprotobuf-dev`），或 protoc 装在自定义前缀：给 protoc 加对应 `-I`（如 `/usr/include`） |
| `'MessageType_MESSAGE_TYPE_TEXT' is not a member of ...` | 枚举常量命名随 protobuf 版本不同：3.21.12 生成 `MESSAGE_TYPE_TEXT`，较老的 3.x 生成 `MessageType_MESSAGE_TYPE_TEXT`；打开 `build/generated/.../*.pb.h` 确认 |
| `Field numbers 19000 through 19999 are reserved` | 字段编号落入保留区间，换编号 |
| `Explicit 'optional' labels are disallowed in the Proto3 syntax` | protoc 小于 3.15；升级 protoc 或去掉 `optional`（3.12~3.14 可加 `--experimental_allow_proto3_optional`） |
| 修改代码后测试行为没变化 / 报错行号对不上 | 没有重新编译，或共享目录 hgfs 上时间戳未触发 make：先 `cmake --build build -j`；仍不重编时删除对应 `.o` / 可执行文件或 `cmake --build build --clean-first` |
| 链接报 `undefined reference to google::protobuf::...` | 没链接 `protobuf::libprotobuf`，或混用了不同版本 / 不同 ABI 的 protobuf（如 conda 与系统包） |
| 序列化结果为空串 | 所有字段都是默认值；proto3 默认值不编码，属正常现象 |

> 提醒：`ctest` 只运行 `build/` 里已经编译好的测试程序，不会自动触发编译；
> 改完源码先 `cmake --build build -j` 再 `ctest`。

---

## 10. 学习边界与后续方向

- 本项目只用于学习 protobuf 的基础用法和编码原理，不追求生产级封装；`src/demo_util.h`
  中的检查、打印工具都只是为了演示和测试。
- 未覆盖的内容：
  - `service` / `rpc` 与 gRPC（`.proto` 定义服务需要用 `grpc_cpp_plugin` 生成桩代码）；
  - JSON 互转（`google/protobuf/util/json_util.h` 的 `MessageToJsonString` /
    `JsonStringToMessage`，新版 protobuf 对 absl 链接有额外要求）；
  - TextFormat 解析、反射（`Descriptor` / `Reflection`）与动态消息；
  - Arena 内存池、proto2 扩展 / group、editions；
  - `Any` / `Struct` / `Duration` 等其它 well-known types。
- 可继续做的练习：
  1. 在 `ChatMessage` 里新增字段，用旧版 `.proto` 解析再序列化，观察未知字段保留；
  2. 把某字段编号改到 16 以上，观察 tag 从 1 字节变成 2 字节（例如字段 16 varint 的 tag 为 `80 01`）；
  3. 使用 `optional` 字段观察 `has_xxx()` 与“显式设置为 0 也会编码”的行为；
  4. 用 `protoc --decode_raw` 对照 `ex03_wire_format` 的自写解码器；
  5. 把 protobuf 消息接入 `netio/` 的 TCP 通信，自行设计长度前缀分帧，体会“protobuf 不自定界”；
  6. 给 `.proto` 写 `service`，用 gRPC 工具链生成代码，了解 RPC 场景下的 protobuf。
