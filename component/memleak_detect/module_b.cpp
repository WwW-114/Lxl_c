#include "module_b.h"

#include <cstring>

#include "MemLeakDetect.h"

namespace {

void* volatile g_sink = nullptr;

void leak_object() {
    int* number = new int(7);
    *number = 42;
    g_sink = number;          // 故意泄漏：没有 delete number;
}

void no_leak_array() {
    char* text = new char[16];
    std::strcpy(text, "freed");
    g_sink = text;
    delete[] text;            // 正常释放，不应出现在报告中
}

} // namespace

void module_b_run() {
    leak_object();
    no_leak_array();
}
