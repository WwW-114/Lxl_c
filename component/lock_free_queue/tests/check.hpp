#ifndef LFQ_TESTS_CHECK_HPP
#define LFQ_TESTS_CHECK_HPP

#include <cstdlib>
#include <iostream>

// 极简检查宏：失败时打印表达式与位置，然后以非 0 退出。
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::cerr << "CHECK failed: " #cond << " @ " << __FILE__       \
                      << ':' << __LINE__ << std::endl;                     \
            std::exit(1);                                                  \
        }                                                                  \
    } while (0)

#endif // LFQ_TESTS_CHECK_HPP
