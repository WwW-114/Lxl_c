#ifndef MEMLEAK_DETECT_H
#define MEMLEAK_DETECT_H

/*
 * 内存泄漏检测组件（学习用途，非生产级）
 *
 * 用法：
 *   1. CMake 配置时传 -DMEMLEAK_DETECT=ON，会定义 MEMLEAK_DETECT_ENABLE
 *      并把 MemLeakDetect.cpp 加入编译；默认 OFF 时组件完全不参与编译。
 *   2. 需要检测的 .c / .cpp 文件，把 #include "MemLeakDetect.h" 放在
 *      所有其他头文件之后：它会将 new / malloc 等改写成带 __FILE__/__LINE__
 *      的调用，放在前面会干扰标准库头文件的声明。
 *   3. 程序退出时自动调用 memleak_report_leaks() 打印泄漏报告；
 *      也可以在检查点手动调用（打印后会清空当前记录）。
 *
 * 已知范围：只检测包含本头文件的“自己的业务代码”；
 *           第三方库、标准库容器内部、placement new、over-aligned new 不检测。
 */

#ifdef MEMLEAK_DETECT_ENABLE

#include <stddef.h>

#ifdef __cplusplus
#include <cstddef>
#include <new>
extern "C" {
#endif
  void* memleak_malloc(size_t size, const char *file, int line);
  void* memleak_calloc(size_t count, size_t size, const char *file, int line);
  void* memleak_realloc(void *ptr, size_t size, const char *file, int line);
  void memleak_free(void *ptr, const char *file, int line);

  /* 打印并清空当前未释放的内存记录，返回本次报告的泄漏条数 */
  int memleak_report_leaks(void);

#ifdef __cplusplus
}

/* 带位置参数的 operator new / delete 重载，用来接收宏传入的 __FILE__ / __LINE__ */
void* operator new(std::size_t size, const char* file, int line);
void* operator new[](std::size_t size, const char* file, int line);
void operator delete(void* ptr, const char* file, int line) noexcept;
void operator delete[](void* ptr, const char* file, int line) noexcept;

#endif //extern "C"

/* 实现文件会定义 MEMLEAK_DETECT_IMPL，跳过下面的宏改写，避免改写自身实现 */
#if !defined(MEMLEAK_DETECT_IMPL)

/* C 风格分配函数：把调用点替换成带文件 / 行号的包装函数 */
#define malloc(size)        memleak_malloc((size), __FILE__, __LINE__)
#define calloc(count, size) memleak_calloc((count), (size), __FILE__, __LINE__)
#define realloc(ptr, size)  memleak_realloc((ptr), (size), __FILE__, __LINE__)
#define free(ptr)           memleak_free((ptr), __FILE__, __LINE__)

#ifdef __cplusplus
/* C++ 的 new：借助 placement new 语法把 __FILE__ / __LINE__ 传给重载的 operator new */
#define new new(__FILE__, __LINE__)
#endif

#endif /* !MEMLEAK_DETECT_IMPL */
#endif //MEMLEAK_DETECT_ENABLE
#endif //MEMLEAK_DETECT_H
