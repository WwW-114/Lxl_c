#include "module_c.h"

#include <string.h>
#include <stdlib.h>

/* 必须放在所有标准库头文件之后：之后出现的 malloc/calloc/realloc/free 都会被改写 */
#include "MemLeakDetect.h"

static void* volatile g_sink = NULL;

void module_c_run(void) {
    /* 故意泄漏：malloc 后忘记 free */
    char* leaked = (char*)malloc(32);
    if (leaked != NULL) {
        strcpy(leaked, "module_c leak");
        g_sink = leaked;
    }

    /* 正常分配并释放：不应出现在报告中 */
    int* temp = (int*)calloc(4, sizeof(int));
    if (temp != NULL) {
        g_sink = temp;
        free(temp);
    }

    /* realloc 也走检测：先摘除旧地址记录，再记录新地址，最后正确释放 */
    char* growing = (char*)malloc(8);
    if (growing != NULL) {
        char* bigger = (char*)realloc(growing, 32);
        if (bigger != NULL) {
            growing = bigger;
        }
        free(growing);
    }
}
