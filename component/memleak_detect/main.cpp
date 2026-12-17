#include "module_a.h"
#include "module_b.h"
#include "module_c.h"

#include <cstdio>

// 必须放在所有头文件之后：内部会把 new 改写成 new(__FILE__, __LINE__)
#include "MemLeakDetect.h"

namespace {
// 防止优化器把“分配后没有读取”的代码优化掉
void* volatile g_sink = nullptr;
}

int main() {
#ifdef MEMLEAK_DETECT_ENABLE
    std::printf("运行内存泄漏检测演示：检测已开启（退出时自动输出报告）\n");
#else
    std::printf("运行内存泄漏检测演示：检测已关闭（无任何检测开销）\n");
#endif

    module_a_run();
    module_b_run();
    module_c_run();

    // 演示 main.cpp 自身的泄漏：new[] 之后没有 delete[]
    int* leaked = new int[16];
    leaked[0] = 123;
    g_sink = leaked;

    std::printf("main() 即将返回。\n");
    return 0;
}
