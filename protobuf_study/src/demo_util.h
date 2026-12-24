#pragma once

// 学习示例共用的小工具：十六进制打印与简单断言。
// 只用于示例/测试，不参与业务逻辑。

#include <cstddef>
#include <cstdio>
#include <string>

// 二进制串 -> "08 96 01" 形式，方便和手算结果逐字节对比
inline std::string hex_str(const std::string& data) {
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(data.size() * 3);
    for (unsigned char c : data) {
      if (!out.empty()) out.push_back(' ');
      out.push_back(kHex[c >> 4]);
      out.push_back(kHex[c & 0x0f]);
    }
    return out;
}

// 每行 16 字节打印
inline void hex_dump(const std::string& data, const char* title = nullptr) {
  if (title != nullptr) {
     std::printf("%s (%zu bytes):\n", title, data.size());
  }

  if (data.empty()) {
    std::printf("  <empty>\n");
    return;
  }

  for(std::size_t i = 0; i < data.size(); ++i) {
    std::printf("%02x ", static_cast<unsigned char>(data[i]));
    if ((i + 1) % 16 == 0 || (i + 1) == data.size()) std::printf("\n");
  }
}

// 打印一行通过/失败，返回 1 表示失败，便于累加到 failed 计数
inline int check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? " OK " : "FAIL", what);
    return ok ? 0 : 1;
}

// 直接把序列化结果和手工计算的十六进制串比较
inline int expect_hex(const char* what, const std::string& bin, const char* expected_hex) {
  const std::string actual = hex_str(bin);
  if(actual == expected_hex) {
    std::printf("[ OK ] %s: %s\n", what, actual.c_str());
    return 0;
  }
  std::printf("[FAIL] %s\n  实际: %s\n  期望: %s\n", what, actual.c_str(), expected_hex);
  return 1;
}
