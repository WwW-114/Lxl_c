# user_net_buffer —— 用户态网络字节缓冲区

从 [`netio/tcp_p2p/`](../../netio/tcp_p2p/) 的 `peer` 收发路径中抽离出来的
**独立 C11 字节缓冲区组件**：把“应用层如何保存未发完的字节、如何缓存未解析完的
字节”从连接状态机里拆出来，单独用一个静态库实现和对照。

它不依赖 `peer.h`、`reactor.h` 或任何 socket 接口，只依赖 C 标准库的
`malloc/free/memcpy/memmove/memchr`。`tcp_p2p` 通过 CMake 链接它，`peer_t`
只负责保存两个 `peer_buffer_t`，不再自己管理 `recv_buff` / `send_buff` 的
扩容、压缩和消费。

> 这不是生产级缓冲区库。目标是学习：字节流与消息边界的区别、环形缓冲区和
> 链式缓冲区的取舍、运行时扩缩容、非阻塞 `recv/send` 下的半包和短写处理。
> 当前实现已在 `tcp_p2p` 中完成联调验证；第 7 节保留可重复执行的回归清单和
> 本次排错记录，后续修改缓冲区或 `peer.c` 时按同样步骤回归。

---

## 1. 为什么是“字节缓冲区”，不是“消息队列”

TCP 是字节流：

- 一次 `recv()` 可能读到半帧，也可能读到多帧；
- 一次 `send()` 可能只写出一部分，剩下的必须由应用排队；
- `recv` / `send` 的边界和业务消息的边界没有对应关系。

因此缓冲区只保存**字节**，不保存“消息对象”。“一条消息从哪里开始、到哪里结束”
由应用层协议决定。`tcp_p2p` 使用的是最简行协议：`\n` 是一行的结束符。
`user_net_buffer` 只提供：

- 写入、读取、窥视、消费字节；
- 查找某个字节（例如 `\n`）；
- 容量增长和收缩。

分帧、粘包、半包处理留在 `peer.c` 的 `peer_process_lines()` 里，缓冲区不替它
做协议判断。这是本项目最重要的分层。

---

## 2. 目录结构

```text
component/user_net_buffer/
├── CMakeLists.txt
├── README.md
├── include/unb/
│   └── peer_buffer.h        # 对外 API 与三种后端的结构体布局
└── src/
    └── peer_buffer.c        # original / ring / chain 三套实现
```

三种后端通过编译宏互斥选择：

| 宏 | 后端 | 说明 |
|----|------|------|
| `PEER_BUFFER_ORIGINAL` | 原有缓冲区 | `tcp_p2p` 原来的定长接收数组 + 动态发送缓冲 |
| `PEER_BUFFER_RING` | RingBuffer | 单块连续环形缓冲，扩容/缩容时搬移可读数据 |
| `PEER_BUFFER_CHAIN` | ChainBuffer | 多块链式缓冲，追加不搬旧数据，消费后释放块 |

`peer_buffer.h` 中 `peer_buffer_t` 的字段布局由这三个宏决定。由于
`peer_t` 直接内嵌 `peer_buffer_t`，**所有 include `peer.h` 的编译单元必须看到
同一个宏**。CMake 里通过 `target_compile_definitions(... PUBLIC ...)` 传播，
不要在 `tcp_p2p` 目标上再单独定义一份。

---

## 3. API 速查

统一前缀 `peer_buffer_`：

| 函数 | 作用 |
|------|------|
| `peer_buffer_init_recv()` | 初始化接收缓冲；original 后端会使用调用方提供的固定数组 |
| `peer_buffer_init_send()` | 初始化发送缓冲 |
| `peer_buffer_destroy()` | 释放内部块/动态数组 |
| `peer_buffer_writable()` | 返回一段连续可写区间，供 `recv()` 直接写入 |
| `peer_buffer_commit(n)` | 提交实际写入的字节数 |
| `peer_buffer_append()` | 追加字节；必要时扩容，超过上限返回 -1 |
| `peer_buffer_can_accept()` | 再追加 `n` 字节是否超过 `max_cap` |
| `peer_buffer_readable()` | 当前可读字节数 |
| `peer_buffer_capacity()` | 当前已分配容量 |
| `peer_buffer_max_capacity()` | 容量上限 |
| `peer_buffer_readable_span()` | 返回一段连续可读区间，供 `send()` 直接发送 |
| `peer_buffer_peek()` | 不消费地拷贝，支持 `offset` |
| `peer_buffer_consume()` | 消费 `n` 字节 |
| `peer_buffer_read()` | 拷贝并消费 |
| `peer_buffer_find()` | 查找字节（例如 `\n`），返回相对偏移 |
| `peer_buffer_clear()` | 丢弃全部数据 |
| `peer_buffer_maybe_shrink()` | 按水位线尝试缩容 |
| `peer_buffer_block_count()` | Ring/original 返回 1，Chain 返回当前块数 |
| `peer_buffer_grow_count()` | 扩容/新块分配次数 |
| `peer_buffer_shrink_count()` | 缩容/块释放次数 |
| `peer_buffer_bytes_moved()` | 扩容、缩容、压缩搬移的字节数 |
| `peer_buffer_kind()` | 返回 `"original"` / `"ring"` / `"chain"` |

原始缓冲区、Ring、Chain 的接口完全一致，`peer.c` 的高层逻辑不需要为后端写
三套分支；差异只在 `peer_buffer.c` 的内部实现。

---

## 4. 扩缩容策略

### 4.1 RingBuffer

- 初始容量 `initial_cap`，上限 `max_cap`；
- 追加空间不足时容量按 2 倍增长，直到满足需求或达到上限；
- 读取位置用 `% cap` 回绕，数据可能跨物理末尾；
- 需要在尾部连续写入但空间不够时，先分配新数组并线性化；
- 消费后如果可读字节低于容量的 25%，且缩容目标不超过当前容量一半，
  才缩到 `max(min_cap, 2 * readable)`；
- “至少缩小一半”的水位阈值用于避免频繁 grow/shrink 抖动。

### 4.2 ChainBuffer

- 初始分配一个 `initial_chunk` 大小的块，之后按 `2x` 增长到 `max_chunk_size`；
- 追加时先填尾块，填满后挂新块，**不搬移旧数据**；
- 消费时推进头块 `begin`，头块消费完立即释放，`cap` 和 `block_count` 下降；
- 数据全部消费完后重置为一个初始块；
- 低水位时可以把剩余数据压缩到更少的块里，但会搬移一次数据；
- 缩容由 `peer_buffer_maybe_shrink()` 触发，适合观察“释放空块”和
  “压缩搬移”两种缩容成本。

### 4.3 Original

- 接收缓冲是调用方提供的固定数组，不扩容，保留一个字节给 `'\0'`；
- 发送缓冲从空开始，按 2 倍 `realloc` 到 `max_cap`；
- 发送前把已经发出的前缀 `memmove` 到头部，再追加新数据；
- 不主动缩容，行为与抽离前的 `tcp_p2p` 一致。

---

## 5. 与 `tcp_p2p` 的集成

`tcp_p2p` 不再编译自己的 `peer_buffer.c`，而是在 CMake 中：

```cmake
add_subdirectory(
    "${CMAKE_CURRENT_SOURCE_DIR}/../../component/user_net_buffer"
    "${CMAKE_CURRENT_BINARY_DIR}/user_net_buffer"
)

target_link_libraries(tcp_p2p PRIVATE user_net_buffer)
target_link_libraries(tcp_p2p_kv PRIVATE kvstore_core user_net_buffer)
```

`peer_t` 中：

```c
#if defined(PEER_BUFFER_ORIGINAL)
  char recv_storage[BUFFER_SIZE];
#endif

  peer_buffer_t recv_buf;
  peer_buffer_t send_buf;
```

原来的 `recv_buff`、`recv_len`、`send_buff`、`send_len`、`send_sent`、
`send_cap` 全部删除。所有 API 调用必须传结构体地址，例如：

```c
peer_buffer_readable(&conn->recv_buf)
peer_buffer_readable_span(&conn->send_buf, &len)
peer_buffer_consume(&conn->send_buf, (size_t)n)
```

接收路径：

1. `do_read()` 调 `peer_buffer_writable(&conn->recv_buf, &space)`；
2. `read()` 直接写入这段连续区间；
3. `peer_buffer_commit()` 提交；
4. `peer_process_lines()` 用 `peer_buffer_find(...'\n')` 切行，
   用 `peer_buffer_peek()` 取行内容，用 `peer_buffer_consume()` 消费整行。

发送路径：

1. `peer_queue()` 用 `peer_buffer_can_accept()` 预检查；
2. `peer_buffer_append()` 追加数据和 `'\n'`；
3. `do_write()` 用 `peer_buffer_readable_span()` 取连续待发区间；
4. `send()` 短写后只 `consume()` 实际发出的字节数，剩余数据等 `EPOLLOUT`
   继续发送。

`/status` 会输出：

```text
[Buffer] ring recv readable=... cap=... blocks=... grow=... shrink=... moved=...
[Buffer] ring send readable=... cap=... blocks=... grow=... shrink=... moved=...
```

可以直接观察三种后端的容量、块数和扩缩容行为。

---

## 6. 构建

### 6.1 单独构建组件

```bash
cd component/user_net_buffer

cmake -S . -B build-orig  -DUNB_BUFFER_BACKEND=original
cmake --build build-orig  -j

cmake -S . -B build-ring  -DUNB_BUFFER_BACKEND=ring
cmake --build build-ring  -j

cmake -S . -B build-chain -DUNB_BUFFER_BACKEND=chain
cmake --build build-chain -j
```

产物是对应后端的静态库，例如 `build-ring/libuser_net_buffer.a`。

### 6.2 通过 tcp_p2p 联调

```bash
cd ../../netio/tcp_p2p

cmake -S . -B build-orig  -DUNB_BUFFER_BACKEND=original
cmake --build build-orig  -j

cmake -S . -B build-ring  -DUNB_BUFFER_BACKEND=ring
cmake --build build-ring  -j

cmake -S . -B build-chain -DUNB_BUFFER_BACKEND=chain
cmake --build build-chain -j
```

KV 变体：

```bash
cmake -S . -B build-ring-kv \
  -DUNB_BUFFER_BACKEND=ring \
  -DTCP_P2P_KVSTORE=ON
cmake --build build-ring-kv -j
```

三种后端必须分别构建、分别运行；`user_net_buffer` 是静态库，一次配置只编译
一种后端。

---

## 7. 回归验证清单

当前项目没有独立单元测试框架，下面的构建与手工收发测试已在 `tcp_p2p` 联调中
执行通过；修改缓冲区、`peer.c` 或 CMake 后，建议按同样顺序回归：

### 7.1 编译矩阵

- `original` / `ring` / `chain` 三种后端；
- 每种后端分别构建基础版和 `TCP_P2P_KVSTORE=ON`；
- 共 6 个构建目录，全部要求 `-Wall -Wextra -Wpedantic` 无错误；
- 当前三种后端均已完成构建与基础收发验证。

### 7.2 静态检查

```bash
# peer.c / peer.h 中不应再出现旧字段
grep -nE 'conn->(recv_buff|send_buff|recv_len|send_len|send_sent|send_cap)' \
    netio/tcp_p2p/peer.c netio/tcp_p2p/peer.h

# 所有 peer_buffer_* 调用都应传 &conn->recv_buf / &conn->send_buf
grep -nE 'peer_buffer_[a-z_]+\(conn->' netio/tcp_p2p/peer.c
```

两条命令都应无输出。

### 7.3 运行时检查

1. 两个 `tcp_p2p` 互连，发送完整行、不带换行的半行、一次多个换行的多行；
2. 发送超过初始容量的长行，观察 `/status` 的 `grow`、`blocks`；
3. 对端暂停读取，连续发送大量数据，验证发送缓冲增长和 `EPOLLOUT`；
4. 发送待发数据后立即 `/disconnect`，验证数据先 flush 再关闭；
5. KV 模式下验证拆包/粘包、`\r\n`、超长行 `TOOLONG`、含 NUL 的请求；
6. 三种后端用相同输入，输出必须一致；
7. 用 ASan/UBSan 再跑一遍上述冒烟测试。

### 7.4 联调记录（已修复的典型问题）

- `peer_buffer_*` 函数接收 `peer_buffer_t *`，不是 `char *`；
  调用必须写 `&conn->recv_buf` / `&conn->send_buf`。
- `peer_buffer_readable()` 返回 `size_t`；曾经把它写成 `< 0` 判断“还有待发数据”，
  导致 flush 循环不执行，正确条件应是 `> 0`。
- 默认构建只编译 `original` 后端；Ring/Chain 的语法和逻辑错误在默认构建中
  不会暴露，因此三种后端都必须分别构建验证。
- `PEER_BUFFER_*` 宏必须由 `user_net_buffer` 以 `PUBLIC` 方式传播，
  否则 `peer_t` 的布局在静态库和 `peer.c` 之间不一致。
- 抽离初期 `peer.h` 还保留了旧的 `recv_buff` / `send_buff` 字段，导致
  `incompatible pointer type`；修复方式是删除旧字段，改用
  `peer_buffer_t recv_buf / send_buf`，而不是只给旧字段加 `&`。

---

## 8. 限制（非生产级）

- 单线程使用：`peer_buffer_t` 本身没有加锁，只适合 `tcp_p2p` 的单 reactor 线程；
- 没有内存池：Ring 扩容和 Chain 新块都直接 `malloc`；
- Ring 扩容/线性化会搬移全部可读数据，大缓冲区缩容有 O(n) 成本；
- Chain 的跨块 `peek` 需要 gather，帧特别大时可能多次 `memcpy`；
- 没有 `writev`/`sendmsg` 的 scatter-gather 发送；
- 没有完整异常安全、溢出保护和 fuzz 验证；
- `original` 后端保留固定 4 KiB 接收上限，行为与旧版一致；
- 没有为 `peek(offset)` 做状态机缓存，半帧会重复扫描头部。

---

## 9. 可扩展方向

- ChainBuffer 用 `writev` / `sendmsg` 直接发送多个块，减少 gather 拷贝；
- 有状态帧解码器，缓存帧头，避免重复 `peek`；
- RingBuffer 改为 2 的幂容量 + `& mask`；
- 为 Chain 块引入固定大小内存池；
- 增加 SPSC 版本，与 `component/lock_free_queue` 对照；
- 增加 CTest 单元测试和随机 oracle；
- 将同一缓冲区组件用于 `multi_io` 或 `io_uring` 的连接对象。
