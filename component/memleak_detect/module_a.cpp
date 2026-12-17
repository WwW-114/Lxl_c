#include "module_a.h"

#include <cstring>

// 必须放在所有标准库头文件之后：开启检测时，它会把 new 改写成 new(__FILE__, __LINE__)
#include "MemLeakDetect.h"

namespace {

// 防止优化器判断“指针没被使用”而把整段分配代码优化掉
void* volatile g_sink = nullptr;

void leak_array() {
    char* buffer = new char[64];
    std::strcpy(buffer, "module_a leak");
    g_sink = buffer;          // 故意泄漏：没有 delete[] buffer;
}

void no_leak_object() {
    int* value = new int(42);
    g_sink = value;
    delete value;             // 正常释放，不应出现在报告中
}

} // namespace

void module_a_run() {
    leak_array();
    no_leak_object();
}
