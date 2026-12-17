/*
 * 实现文件：
 *   先定义 MEMLEAK_DETECT_IMPL，让头文件只提供声明、不展开 new / malloc 宏，
 *   否则内部的 std::malloc / operator new 定义本身会被宏改写。
 *   再主动定义 MEMLEAK_DETECT_ENABLE，保证脱离 CMake 单独编译时也能拿到声明。
 */
#ifndef MEMLEAK_DETECT_ENABLE
#define MEMLEAK_DETECT_ENABLE
#endif
#define MEMLEAK_DETECT_IMPL
#include "MemLeakDetect.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>

namespace {
  constexpr std::size_t kMaxRecords = 65536;
  constexpr std::size_t kBucketCount = 4096;
  constexpr std::size_t kMaxPrintEntries = 64;

  struct AllocRecord {
    void *ptr;
    std::size_t size;
    const char *file;
    int line;
    int next;
  };

  struct LeakEntry {
    void *ptr;
    std::size_t size;
    const char *file;
    int line;
  };

  /*
   * 记录表全部是静态数组 + 常量初始化，不依赖任何构造函数。
   * 这样即使别的全局对象在静态初始化阶段就调用 new，表也已经可用，
   * 避免“静态初始化顺序”问题。
   * 下标 0 保留表示“空”，有效槽位是 1..kMaxRecords。
   */
  AllocRecord g_records[kMaxRecords + 1];
  int g_buckets[kBucketCount];
  std::size_t g_nextFresh = 1;
  int g_freeHead = 0;
  std::size_t g_overflowCount = 0;

  // 用自旋锁保护记录表：临界区只做几个指针操作，不会调用 malloc，也就不会重入
  alignas(64) std::atomic<bool> g_tableLock{false};

  class TableLockGuard {
  public:
    TableLockGuard() {
        while (g_tableLock.exchange(true, std::memory_order_acquire)) {
            // 自旋等待
        }
    }
    ~TableLockGuard() {
        g_tableLock.store(false, std::memory_order_release);
    }
    TableLockGuard(const TableLockGuard&) = delete;
    TableLockGuard& operator=(const TableLockGuard&) = delete;
  };

  std::size_t bucketOf(const void* ptr) {
    std::uint64_t x = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(ptr));
    // splitmix64 的混合步骤，把相邻地址打散，减少哈希冲突
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return static_cast<std::size_t>(x) & (kBucketCount - 1);
  }

  int allocSlotLocked() {
    if (g_nextFresh <= kMaxRecords) {
      return static_cast<int>(g_nextFresh++);
    }

    if(g_freeHead != 0) {
      const int index = g_freeHead;
      g_freeHead = g_records[index].next;
      return index;
    }

    return 0;
  }

  void recordAlloc(void *ptr, size_t size, const char *file, int line) {
    if (ptr == nullptr) {
      return;
    }

    TableLockGuard guard;
    const int index = allocSlotLocked();
    if (index == 0) {
      g_overflowCount++;
      return;
    }

    const std::size_t bucket = bucketOf(ptr);
    g_records[index].ptr = ptr;
    g_records[index].size = size;
    g_records[index].file = file;
    g_records[index].line = line;
    g_records[index].next = g_buckets[bucket];
    g_buckets[bucket]     = index;
  }

  void recordFree(void *ptr) {
    if (ptr == nullptr) {
      return;
    }

    TableLockGuard guard;
    const std::size_t buckets = bucketOf(ptr);
    int *link = &g_buckets[buckets];

    while(*link != 0) {
      const int index = *link;

      if(g_records[index].ptr == ptr) {
        *link = g_records[index].next;
        g_records[index].next = g_freeHead;
        g_freeHead = index;
        return;
      }

      link = &g_records[index].next;
    }
  }
  
  struct LeakAutoReporter {
    ~LeakAutoReporter() {
        memleak_report_leaks();
    }
  };

  // 程序正常退出（main 返回或 exit）时，静态对象析构自动输出泄漏报告
  LeakAutoReporter g_autoReporter;
}

/* ==================== C 风格分配函数包装 ==================== */

extern "C" void* memleak_malloc(std::size_t size, const char* file, int line) {
  void *ptr = std::malloc(size);
  if (ptr != nullptr) {
    recordAlloc(ptr, size, file, line);
  }

  return ptr;
}

extern "C" void* memleak_calloc(std::size_t count, std::size_t size,
                                const char* file, int line) {
    void* ptr = std::calloc(count, size);
    if (ptr != nullptr) {
        recordAlloc(ptr, count * size, file, line);
    }
    return ptr;
}

extern "C" void* memleak_realloc(void* ptr, std::size_t size,
                                 const char* file, int line) {
  void *oldPtr = ptr;
  void *newPtr = std::realloc(ptr, size);

  if (newPtr == nullptr) {
    if (size == 0) {
      recordFree(oldPtr);
    }

    return nullptr;
  }

  recordFree(oldPtr);
  recordAlloc(newPtr, size, file, line);
  return newPtr;
}

extern "C" void memleak_free(void* ptr, const char* file, int line) {
    (void)file;
    (void)line;
    recordFree(ptr);
    std::free(ptr);
}

/* ==================== C++ new / delete 替换 ==================== */

// 普通 new / delete：即使某个翻译单元没有包含 MemLeakDetect.h，
// 走普通 new/delete 时也会落到这里，保证分配和释放路径一致。
void* operator new(std::size_t size) {
  if(size == 0) {
    size = 1;
  }

  void* ptr = std::malloc(size);
  if (ptr == nullptr) {
    throw std::bad_alloc();
  }

  return ptr;
}

void* operator new[](std::size_t size) {
    return ::operator new(size);
}

void operator delete(void* ptr) noexcept {
    if (ptr == nullptr) {
        return;
    }
    recordFree(ptr);
    std::free(ptr);
}

void operator delete[](void* ptr) noexcept {
    ::operator delete(ptr);
}

// C++14 起编译器可能调用带 size 的 operator delete
void operator delete(void* ptr, std::size_t) noexcept {
    ::operator delete(ptr);
}

void operator delete[](void* ptr, std::size_t) noexcept {
    ::operator delete(ptr);
}

void* operator new(std::size_t size, const char* file, int line) {
  if (size == 0) {
    size = 1;
  }

  void *ptr = std::malloc(size);
  if (ptr == nullptr) {
    throw std::bad_alloc();
  }

  recordAlloc(ptr, size, file, line);
  return ptr;
}

void* operator new[](std::size_t size, const char* file, int line) {
    return ::operator new(size, file, line);
}

// 构造函数抛异常时，编译器会用相同的 file/line 参数调用配对的 placement delete
void operator delete(void* ptr, const char* file, int line) noexcept {
    (void)file;
    (void)line;
    if (ptr == nullptr) {
        return;
    }
    recordFree(ptr);
    std::free(ptr);
}

void operator delete[](void* ptr, const char* file, int line) noexcept {
    ::operator delete(ptr, file, line);
}

/* ==================== 泄漏报告 ==================== */

extern "C" int memleak_report_leaks(void) {
    LeakEntry shown[kMaxPrintEntries];
    std::size_t shownCount = 0;
    std::size_t totalCount = 0;
    std::size_t totalBytes = 0;
    std::size_t overflow   = 0;

    {
        // 只在锁内做“拷贝 + 清空”，打印放到锁外
        TableLockGuard guard;
        for (std::size_t b = 0; b < kBucketCount; ++b) {
            int index = g_buckets[b];
            while (index != 0) {
                const AllocRecord& rec = g_records[index];
                if (shownCount < kMaxPrintEntries) {
                    shown[shownCount].ptr  = rec.ptr;
                    shown[shownCount].size = rec.size;
                    shown[shownCount].file = rec.file;
                    shown[shownCount].line = rec.line;
                    ++shownCount;
                }
                ++totalCount;
                totalBytes += rec.size;
                index = rec.next;
            }
            g_buckets[b] = 0; // 清空桶：本次报告消费掉这些记录
        }
        g_nextFresh = 1;
        g_freeHead  = 0;
        overflow    = g_overflowCount;
        g_overflowCount = 0;
    }

    std::printf("\n========== 内存泄漏检测报告 ==========\n");
    if (totalCount == 0) {
        std::printf("未发现未释放的内存。\n");
    } else {
        std::printf("共发现 %zu 处未释放的内存，合计 %zu 字节：\n",
                    totalCount, totalBytes);
        for (std::size_t i = 0; i < shownCount; ++i) {
            const LeakEntry& e = shown[i];
            std::printf("  [%zu] 地址=%p  大小=%zu 字节  分配位置=%s:%d\n",
                        i + 1, e.ptr, e.size,
                        e.file != nullptr ? e.file : "<unknown>", e.line);
        }
        if (totalCount > shownCount) {
            std::printf("  ... 还有 %zu 处未显示（单次最多打印 %zu 条）\n",
                        totalCount - shownCount, kMaxPrintEntries);
        }
    }
    if (overflow != 0) {
        std::printf("警告：记录表已满，有 %zu 次分配没有被记录，报告可能不完整。\n",
                    overflow);
    }
    std::printf("======================================\n");
    std::fflush(stdout);
    return static_cast<int>(totalCount);
}
