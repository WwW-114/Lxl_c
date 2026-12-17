# memleak_detect —— 基于条件编译 + 宏改写的内存泄漏检测

用 **C11 / C++17** 编写的学习型内存泄漏检测组件：默认关闭检测，先按正常方式运行程序；
怀疑有内存泄漏时，重新配置 CMake 打开 `MEMLEAK_DETECT` 开关，组件通过宏改写把
`new/delete` 与 `malloc/calloc/realloc/free` 的调用点附带上 `__FILE__` 和 `__LINE__`，
记录到固定大小的哈希表中，程序退出时自动打印仍未释放的内存及其**具体文件与行号**。
学习用途，非生产级。

| 项 | 说明 |
|----|------|
| 语言 / 平台 | C11 + C++17 / Linux（已验证）、Windows（MSVC 分支已配置 `/utf-8`，未实测） |
| 构建 | CMake ≥ 3.16，`LANGUAGES C CXX` |
| 测试环境 | Linux 虚拟机，GCC |
| 检测开关 | CMake 选项 `MEMLEAK_DETECT`（默认 `OFF`），开启时定义 `MEMLEAK_DETECT_ENABLE` |
| 演示文件 | `module_a.cpp`、`module_b.cpp`、`module_c.c`、`main.cpp` 跨 C / C++ 多文件 |
| 已测试结果 | OFF 正常编译运行且无检测开销；ON 退出时报告 4 处泄漏（含具体文件与行号），合计 164 字节 |

---

## 1. 特性

- **条件编译开关**：`-DMEMLEAK_DETECT=OFF`（默认）时不定义 `MEMLEAK_DETECT_ENABLE`、
  不编译 `MemLeakDetect.cpp`，`MemLeakDetect.h` 展开为空，业务代码零开销；
  配置为 `ON` 后才启用宏改写和检测实现。
- **C 与 C++ 双路径检测**：
  - C++：`#define new new(__FILE__, __LINE__)`，通过重载
    `operator new(size, file, line)` / `operator new[](size, file, line)` 拿到调用位置；
    同时替换 `operator delete`（含带 size 的版本与配对 placement delete）。
  - C：`malloc/calloc/realloc/free` 改写为 `memleak_*` 包装函数，同样传入
    `__FILE__` / `__LINE__`；纯 `.c` 翻译单元同样可用。
- **多文件精确定位**：每个包含 `MemLeakDetect.h` 的源文件各自展开 `__FILE__` / `__LINE__`，
  报告中能区分不同文件、不同行号的分配点。
- **固定大小记录表**：静态数组 + 哈希桶 + 空闲槽位回收，不在钩子内部调用
  `malloc/new`，避免递归；全部常量初始化，避开静态初始化顺序问题。
- **线程安全**：用 `std::atomic<bool>` 自旋锁保护记录表的插入与删除，临界区只做指针操作。
- **退出自动报告**：实现文件中的静态对象 `LeakAutoReporter` 在程序正常退出时析构并调用
  `memleak_report_leaks()`；也可在检查点手动调用（打印后清空当前记录）。
- **保留原始演示**：`module_a.cpp`（`new[]` 泄漏）、`module_b.cpp`（`new` 泄漏）、
  `module_c.c`（`malloc` 泄漏及 `calloc`/`realloc`/`free` 正常路径）、
  `main.cpp`（调用方自身泄漏）共同验证跨文件定位。

不包含：第三方库 / 标准库容器内部的分配追踪、`LD_PRELOAD` / `dlsym` 级别的全局
`malloc` 拦截、调用栈回溯、placement new、`new (std::nothrow)`、C++17 over-aligned new、
`abort` / `_exit` 等非正常退出路径。

---

## 2. 目录结构

```text
memleak_detect/
├── MemLeakDetect.h        对外接口 + 条件编译宏改写（new / malloc 等）
├── MemLeakDetect.cpp      检测实现：哈希记录表、C/C++ 分配钩子、泄漏报告、退出自动报告
├── module_a.h / .cpp      C++ 演示：new[] 泄漏 + 正常 delete
├── module_b.h / .cpp      C++ 演示：new 泄漏 + 正常 new[]/delete[]
├── module_c.h / .c        纯 C 演示：malloc 泄漏 + 正常 calloc/realloc/free
├── main.cpp               多文件演示入口：汇总调用并演示 main 自身泄漏
├── CMakeLists.txt         CMake 构建与 MEMLEAK_DETECT 开关
├── README.md              本文档
└── build*/                CMake 构建产物（可删除）
```

依赖方向：

```text
main.cpp ──► module_a.cpp / module_b.cpp / module_c.c
                  │
                  └──► MemLeakDetect.h（宏改写）
                            │
                            ▼
                     MemLeakDetect.cpp（记录表 / 分配钩子 / 报告）
```

`MemLeakDetect.h` 在 `MEMLEAK_DETECT_ENABLE` 未定义时为空；
`MemLeakDetect.cpp` 定义 `MEMLEAK_DETECT_IMPL` 跳过宏改写，只使用其中的声明。
演示模块只调用 `new/delete` 或 `malloc/free`，不直接依赖检测实现。

---

## 3. 整体架构

```text
业务代码（包含 MemLeakDetect.h，且放在所有标准库头文件之后）
  │  new T          ──宏改写──►  new(__FILE__, __LINE__) T
  │                                └─► operator new(size, file, line)
  │  malloc(n)      ──宏改写──►  memleak_malloc(n, __FILE__, __LINE__)
  │  free(p)        ──宏改写──►  memleak_free(p, __FILE__, __LINE__)
  ▼
MemLeakDetect.cpp
  ├── recordAlloc(ptr, size, file, line) ──► 自旋锁 ──► 哈希桶链表
  ├── recordFree(ptr)                    ──► 自旋锁 ──► 摘除记录、回收槽位
  └── LeakAutoReporter 析构 / 手动 memleak_report_leaks()
        └─► 锁内拷贝前 64 条并清空记录表 ──► 锁外 printf 泄漏报告
```

线程模型：组件自身不创建线程；记录表和自旋锁对多线程调用安全。
演示程序为单线程，退出时由静态对象 `LeakAutoReporter` 触发报告。

---

## 4. 核心设计

### 4.1 条件编译与头文件顺序

- `CMakeLists.txt` 中 `option(MEMLEAK_DETECT "..." OFF)`：
  - `OFF`：不添加 `MemLeakDetect.cpp`，不定义 `MEMLEAK_DETECT_ENABLE`；
  - `ON`：把 `MemLeakDetect.cpp` 加入目标并定义 `MEMLEAK_DETECT_ENABLE`。
- `MemLeakDetect.h` 用 `#ifdef MEMLEAK_DETECT_ENABLE` 包裹全部内容，
  关闭时对业务代码完全透明。
- **`MemLeakDetect.h` 必须放在所有标准库头文件之后**：它会把后续出现的
  `new` / `malloc` / `calloc` / `realloc` / `free` 等 token 全部改写；
  若放在 `<stdlib.h>`、`<new>` 等之前，会污染标准库声明。示例：

```c
#include "module_c.h"

#include <string.h>
#include <stdlib.h>            /* 标准库头文件在前 */

#include "MemLeakDetect.h"     /* 检测头文件必须放最后 */
```

- 实现文件顶部先定义 `MEMLEAK_DETECT_IMPL` 再包含 `MemLeakDetect.h`，
  头文件因此只提供声明、不展开宏，避免把实现内部的 `std::malloc` 和
  `operator new` 定义自身改写出错。

### 4.2 记录表与哈希

```cpp
constexpr std::size_t kMaxRecords      = 65536; // 最多同时跟踪 65536 块未释放内存
constexpr std::size_t kBucketCount     = 4096;  // 哈希桶数量（2 的幂）
constexpr std::size_t kMaxPrintEntries = 64;    // 单次报告最多打印条数
```

- `AllocRecord { ptr, size, file, line, next }`，`file` 直接保存 `__FILE__`
  指向的字符串字面量（静态存储期，无需复制字符串）。
- 槽位下标 `0` 保留为“空”，有效槽位 `1..kMaxRecords`；优先从
  `g_nextFresh` 顺序分配，已释放槽位通过 `g_freeHead` 空闲链表复用。
- `bucketOf()` 用 splitmix64 混合指针值后对桶数取模（位与），把相邻地址打散。
- 记录表全部是静态数组 + 常量初始化，不依赖构造函数；即使其他全局对象在
  静态初始化阶段就调用 `new`，记录表也已可用。
- 表满时内存照常返回，只累加 `g_overflowCount`，报告末尾给出警告。

### 4.3 C++ 分配钩子

- `operator new(size)` / `operator new[](size)`：走 `std::malloc`，保持普通
  `new` 路径可用；它们不记录文件行号（通常来自未包含检测头文件的代码）。
- `operator new(size, file, line)` / `operator new[](size, file, line)`：
  宏改写后的入口，分配成功后 `recordAlloc(ptr, size, file, line)`。
- `operator delete(void*)`、`operator delete(void*, size_t)` 以及对应数组版本：
  先 `recordFree(ptr)` 再 `std::free(ptr)`，保证正常释放不会残留记录。
- `operator delete(ptr, file, line)` / 数组版本：构造函数抛异常时编译器调用配对
  placement delete，同样摘除记录并释放。
- 拒绝分配时抛出 `std::bad_alloc`；`size == 0` 时按 1 字节申请。

### 4.4 C 分配包装函数

- `memleak_malloc` / `memleak_calloc`：调用 `std::malloc` / `std::calloc`，
  成功后记录实际地址和大小。
- `memleak_realloc`：先保存 `oldPtr`，调用 `std::realloc(ptr, size)`：
  - 成功：`recordFree(oldPtr)` 摘除旧记录，`recordAlloc(newPtr, size, file, line)`
    记录**新地址**（即使原地扩容也正确）；
  - 失败且 `size > 0`：原块仍有效，保留旧记录；
  - `size == 0` 且返回空：按常见实现视为释放，摘除旧记录。
- `memleak_free`：`recordFree(ptr)` 后 `std::free(ptr)`。
- 所有内部实现统一使用 `std::malloc` / `std::calloc` / `std::realloc` / `std::free`，
  不依赖编译器是否把 C 函数名放进全局命名空间。

### 4.5 泄漏报告与自动触发

- 锁内遍历所有桶，把前 64 条记录拷贝到栈上数组，并统计总条数与总字节数；
  随后清空所有桶并重置槽位分配器（**报告即消费记录**）。
- 锁外 `std::printf` 输出 `地址 / 大小 / 文件:行号`，最后 `fflush(stdout)`。
- `LeakAutoReporter` 静态对象的析构函数在 `main` 返回或 `exit()` 时调用
  `memleak_report_leaks()`；若业务代码已手动调用过，退出时再次调用只会报告
  “未发现未释放的内存”。
- 记录表的插入、删除与报告清空都由同一把自旋锁保护；报告条目顺序取决于哈希桶
  遍历顺序，不保证与分配顺序一致。

---

## 5. 快速开始

```bash
cd component/memleak_detect

# 1. 正常模式：检测关闭，组件不参与编译
cmake -S . -B build -DMEMLEAK_DETECT=OFF
cmake --build build -j
./build/memleak_detect_demo

# 2. 怀疑有泄漏时开启检测（在已有 build 目录重新配置即可）
cmake -S . -B build -DMEMLEAK_DETECT=ON
cmake --build build -j
./build/memleak_detect_demo
```

> 切换 `MEMLEAK_DETECT` 后必须**重新执行一次 `cmake -S . -B build` 配置**；
> 只运行 `cmake --build build` 会继续使用 `CMakeCache.txt` 中缓存的旧值。

关闭时预期输出：

```text
运行内存泄漏检测演示：检测已关闭（无任何检测开销）
main() 即将返回。
```

开启时预期输出（条目顺序与地址因哈希和 ASLR 可能不同）：

```text
运行内存泄漏检测演示：检测已开启（退出时自动输出报告）
main() 即将返回。

========== 内存泄漏检测报告 ==========
共发现 4 处未释放的内存，合计 164 字节：
  [1] 地址=0x...  大小=64 字节  分配位置=.../module_a.cpp:14
  [2] 地址=0x...  大小=4 字节   分配位置=.../module_b.cpp:12
  [3] 地址=0x...  大小=32 字节  分配位置=.../module_c.c:13
  [4] 地址=0x...  大小=64 字节  分配位置=.../main.cpp:27
======================================
```

`module_c.c` 中 `calloc` / `realloc` 的块均已正常释放，不会出现在报告中；
`module_a.cpp` / `module_b.cpp` 中正常 `delete` / `delete[]` 的对象也不会出现。

---

## 6. 接入自己的项目

1. 复制 `MemLeakDetect.h` 与 `MemLeakDetect.cpp`。
2. CMake 中增加同样的开关：

   ```cmake
   option(MEMLEAK_DETECT "开启内存泄漏检测组件" OFF)
   if(MEMLEAK_DETECT)
       target_sources(你的目标 PRIVATE path/to/MemLeakDetect.cpp)
       target_compile_definitions(你的目标 PRIVATE MEMLEAK_DETECT_ENABLE)
   endif()
   ```

3. 在每个需要检测的 `.c` / `.cpp` 中，**先包含所有需要的标准库头文件**
   （C 使用 `malloc/free` 时必须包含 `<stdlib.h>`，C++ 使用 `malloc/free` 时
   包含 `<cstdlib>`），再把 `#include "MemLeakDetect.h"` 放在最后。
4. 正常构建运行；确认有疑似泄漏后重新配置 `-DMEMLEAK_DETECT=ON` 并重建。
5. 如需中途检查点，在业务代码中直接调用 `memleak_report_leaks()`。

---

## 7. 调试记录与易错点

1. **OFF 模式下 `module_c.c` 报 `implicit declaration of function 'malloc'`**
   - 原因：OFF 时 `MemLeakDetect.h` 展开为空，而 `module_c.c` 只包含了
     `<string.h>`，没有包含 `<stdlib.h>`；C11/GCC 把隐式函数声明当作错误。
   - 修复：在 `MemLeakDetect.h` 之前补上 `#include <stdlib.h>`。
   - 结论：检测头文件不能代替业务代码自己的标准库声明，且必须最后包含。
2. **`memleak_realloc` 记录成了旧指针**
   - 早期实现写成 `recordAlloc(ptr, size, file, line)`。当 `realloc` 移动内存块时，
     旧记录已摘除，却又以旧地址插入新记录，导致后续 `free(newPtr)` 摘不到记录，
     退出时在 `realloc` 行误报一条“假泄漏”。
   - 修复：改为 `recordAlloc(newPtr, size, file, line)`。
3. **切换开关后没有生效**
   - `CMakeCache.txt` 会缓存 `MEMLEAK_DETECT:BOOL=OFF`，仅 `cmake --build`
     不会重新开启检测；必须重新执行 `cmake -S . -B build -DMEMLEAK_DETECT=ON`，
     并确认 `flags.make` 中出现 `-DMEMLEAK_DETECT_ENABLE`。
4. **演示中的分配被优化器删除**
   - 演示模块把分配结果写入 `void* volatile g_sink`，强制指针“逃逸”，
     避免编译器把“分配后未读取”的代码连同泄漏一起优化掉。
5. **实现文件的宏递归**
   - `MemLeakDetect.cpp` 通过 `MEMLEAK_DETECT_IMPL` 跳过宏改写，否则
     `std::malloc` 调用和 `operator new` 定义会被 `#define malloc/new` 改坏。

---

## 8. 已知限制

- 只检测包含 `MemLeakDetect.h` 的翻译单元；第三方库、标准库容器内部、
  系统调用分配不追踪，也不会误报（普通 `operator delete` 对未记录指针只做释放）。
- 不支持 placement new（`new (buf) T` 会被 `#define new` 破坏）、
  `new (std::nothrow)`、C++17 over-aligned new（缺少带 `std::align_val_t` 的重载）。
- 记录表容量固定为 65536 条，超出后丢失记录并打印溢出警告；单次报告最多打印 64 条。
- `memleak_report_leaks()` 会清空当前记录，适合在程序静止（无线程并发分配）时作为
  检查点调用；退出自动报告受静态对象析构顺序影响，若其他全局对象在报告之后才释放
  内存，可能被计为泄漏。
- `#define malloc / free / new` 只适合放在源文件所有标准库头文件之后；
  如果包含该头文件后再引入其他系统头文件，可能产生宏污染。
- 目前仅在 Linux（GCC）下完成构建与运行验证；Windows/MSVC 的 `/utf-8` 选项已在
  CMake 中配置，但尚未实测。

---

## 9. 后续方向

- 用 `LD_PRELOAD` / `dlsym` hook `malloc/free` 替代宏改写，覆盖未包含头文件的
  第三方分配（同时保留文件/行号的获取策略讨论）。
- 记录调用栈（`backtrace` / `CaptureStackBackTrace`）以区分直接泄漏点和调用链。
- 动态扩容记录表、按文件/行号聚合统计泄漏次数与字节数。
- 导出机器可读报告（JSON/CSV），便于对比两次运行结果。
- 增加 MSVC 实测与多线程并发分配/释放测试。
