#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "demo_util.h"
#include "study/basic/v1/basic.pb.h"

namespace basic = study::basic::v1;

int main() {
  int failed = 0;

  // 1) 构造并填充消息
  basic::LoginRequest req;
  req.set_username("lxl");
  req.set_password("123456");
  req.set_client_version(3);
  // remember_me 不设置：proto3 里它就是默认值 false，不会写进字节流

  std::cout << "--- DebugString()（只用于调试/打日志，不要用它做序列化）---\n"
            << req.DebugString();

  // 2) 序列化：对象 -> 字节串
  std::string raw;
  failed += check(req.SerializeToString(&raw), "SerializeToString 成功");
  std::cout << "ByteSizeLong() = " << req.ByteSizeLong()
            << ", raw.size() = " << raw.size() << "\n";
  hex_dump(raw, "LoginRequest 序列化结果");

  // 3) 反序列化：字节串 -> 对象
  basic::LoginRequest recv;
  failed += check(recv.ParseFromString(raw), "ParseFromString 成功");
  failed += check(recv.username() == "lxl", "username 还原正确");
  failed += check(recv.password() == "123456", "password 还原正确");
  failed += check(recv.client_version() == 3, "client_version 还原正确");
  failed += check(recv.remember_me() == false, "未设置的字段读出来是默认值 false");

  // 4) 空消息：proto3 默认值不写入字节流，所以是 0 字节
  basic::LoginRequest empty;
  std::string empty_raw;
  empty.SerializeToString(&empty_raw);
  failed += check(empty_raw.empty(), "空消息序列化后是 0 字节");
  basic::LoginRequest empty_recv;
  failed += check(empty_recv.ParseFromString(empty_raw), "空字节串也能解析（全为默认值）");

  // 5) 文件读写：SerializeToOstream / ParseFromIstream
  const std::filesystem::path file =
      std::filesystem::temp_directory_path() / "pb_login_demo.bin";

  {
    std::ofstream ofs(file.c_str(), std::ios::binary | std::ios::trunc);
    failed += check(static_cast<bool>(ofs),  "打开输出文件");
    failed += check(req.SerializeToOstream(&ofs), "SerializeToOstream 成功"); 
  }

  {
    std::ifstream ifs(file.c_str(), std::ios::binary);
    basic::LoginRequest from_file;
    failed += check(ifs.good(), "打开输入文件");
    failed += check(from_file.ParseFromIstream(&ifs), "ParseFromIstream 成功");
    failed += check(from_file.username() == "lxl", "文件读回的数据正确");
  }
  std::cout << "已写入文件: " << file.string() << "\n";

  std::cout << (failed == 0 ? "\n全部通过\n" : "\n存在失败项\n");
  return failed == 0 ? 0 : 1;
}
