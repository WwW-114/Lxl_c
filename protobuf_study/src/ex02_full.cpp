#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>

#include "demo_util.h"
#include "study/chat/v1/chat.pb.h"
#include "study/common/v1/common.pb.h"

// 生成的 C++ 命名空间 = proto 里的 package（点换成 ::）。
// 用命名空间别名而不是 using namespace，避免把一堆生成类型引入全局作用域。
namespace chat = study::chat::v1;
namespace common = study::common::v1;

static const char* case_name(chat::ChatMessage::ContentCase c) {
    switch (c) {
        case chat::ChatMessage::kText: return "kText";
        case chat::ChatMessage::kImage: return "kImage";
        case chat::ChatMessage::CONTENT_NOT_SET: return "CONTENT_NOT_SET";
    }
    return "unknown";
}

int main() {
  int failed = 0;
  chat::ChatMessage msg;

  // ---- 1. 标量、子消息、枚举、well-known type、嵌套消息 ----
  msg.set_msg_id(1001);

  // 子消息字段用 mutable_xxx() 拿到“被父消息持有”的指针，不要 delete 它
  common::UserSummary *sender = msg.mutable_sender();
  sender->set_uid(42);
  sender->set_nickname("小明");
  sender->set_avatar_url("https://example.com/avatar.png");

  // 这个版本的 protoc 生成的顶层枚举值不带类型前缀，直接用 proto 里的名字；
  // 老版本 protobuf 3.x 会生成 MessageType_MESSAGE_TYPE_TEXT 这种带前缀的名字。
  msg.set_type(chat::MESSAGE_TYPE_TEXT);

  // std::chrono -> google.protobuf.Timestamp（seconds + nanos）
  const auto since_epoch = std::chrono::system_clock::now().time_since_epoch();
  const auto secs = std::chrono::duration_cast<std::chrono::seconds>(since_epoch);
  const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(since_epoch - secs);
  msg.mutable_sent_at()->set_seconds(secs.count());
  msg.mutable_sent_at()->set_nanos(static_cast<std::int32_t>(nanos.count()));

  // 嵌套消息的类型名：ChatMessage::ClientInfo
  chat::ChatMessage::ClientInfo *client = msg.mutable_client();
  client->set_platform("linux");
  client->set_app_version("1.0.0");

  // ---- 2. oneof：同一时刻只有一个分支生效 ----
  msg.mutable_text()->set_text("你好，protobuf！");
  std::cout << "设置 text 后 content_case = " << case_name(msg.content_case()) << "\n";

  msg.mutable_image()->set_url("https://example.com/cat.png");
  msg.mutable_image()->set_width(640);
  msg.mutable_image()->set_height(480);
  std::cout << "改设 image 后 content_case = " << case_name(msg.content_case())
            << "，之前的 text 已被清空（text=\"" << msg.text().text() << "\"）\n";
  failed += check(msg.content_case() == chat::ChatMessage::kImage, "oneof 只有最后一个分支生效");
  failed += check(msg.text().text().empty(), "切换 oneof 分支会清空旧分支");

  // 切回 text，作为最后要发送的内容
  msg.mutable_text()->set_text("你好，protobuf！");

  // ---- 3. repeated / map / bytes ----
  msg.add_mentions("小红");
  msg.add_mentions("小刚");
  (*msg.mutable_headers())["trace-id"] = "abc-123";
  (*msg.mutable_headers())["from"] = "linux";
  msg.set_extra(std::string("\x01\x02\x00\xff", 4));     // bytes 可以包含 '\0'

  // ---- 4. 序列化 ----
  std::string raw;
  failed += check(msg.SerializeToString(&raw), "SerializeToString 成功");
  std::cout << "大小: raw=" << raw.size() << "  ByteSizeLong=" << msg.ByteSizeLong() << "\n";
  hex_dump(raw, "ChatMessage 序列化结果");

  // ---- 5. 反序列化并逐项校验 ----
  chat::ChatMessage recv;
  failed += check(recv.ParseFromString(raw), "ParseFromString 成功");

  failed += check(recv.msg_id() == 1001, "msg_id");
  failed += check(recv.has_sender() && recv.sender().uid() == 42 &&
                    recv.sender().nickname() == "小明" &&
                    recv.sender().avatar_url() == "https://example.com/avatar.png",
                    "子消息 sender");
  failed += check(recv.type() == chat::MESSAGE_TYPE_TEXT, "枚举 type");
  failed += check(recv.has_sent_at() &&
                    recv.sent_at().seconds() == msg.sent_at().seconds() &&
                    recv.sent_at().nanos() == msg.sent_at().nanos(),
                    "Timestamp sent_at");
  failed += check(recv.has_client() && recv.client().platform() == "linux" &&
                    recv.client().app_version() == "1.0.0",
                    "嵌套消息 client");
  failed += check(recv.content_case() == chat::ChatMessage::kText &&
                    recv.text().text() == "你好，protobuf！",
                    "oneof content");
  failed += check(recv.mentions_size() == 2 && recv.mentions(0) == "小红" &&
                    recv.mentions(1) == "小刚",
                    "repeated mentions");
  failed += check(recv.headers_size() == 2 &&
                    recv.headers().at("trace-id") == "abc-123" &&
                    recv.headers().at("from") == "linux",
                    "map headers");
  failed += check(recv.extra() == std::string("\x01\x02\x00\xff", 4), "bytes extra");

  // 枚举辅助函数：Name / IsValid 都是按枚举类型名生成的
  std::cout << "\n--- 反序列化后的枚举名 ---\n";
  std::cout << "type = " << std::string(chat::MessageType_Name(recv.type())) << "\n";

  // 遍历 repeated / map 的写法
  std::cout << "mentions: ";
  for (int i = 0; i < recv.mentions_size(); ++i) {
    std::cout << recv.mentions(i) << (i + 1 < recv.mentions_size() ? ", " : "\n");
  }

  std::cout << "headers: ";
  for (const auto &kv : recv.headers()) {
    std::cout << kv.first << "=" << kv.second << " ";
  }
  std::cout << "\n";

  std::cout << (failed == 0 ? "\n全部通过\n" : "\n存在失败项\n");
  return failed == 0 ? 0 : 1;
}
