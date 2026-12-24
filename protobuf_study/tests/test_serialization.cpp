// 不依赖第三方测试框架：每个测试函数只做断言，失败时打印文件与行号，
// main 汇总后返回非 0，交给 ctest 判定失败。
#include <cstdio>
#include <string>

#include "study/basic/v1/basic.pb.h"
#include "study/chat/v1/chat.pb.h"
#include "study/common/v1/common.pb.h"

namespace basic  = study::basic::v1;
namespace common = study::common::v1;
namespace chat   = study::chat::v1;

static int g_failed = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::printf("    [FAIL] %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            ++g_failed;                                                        \
        }                                                                      \
    } while (0)

static void test_basic_roundtrip() {
    basic::LoginRequest req;
    req.set_username("lxl");
    req.set_password("123456");
    req.set_client_version(3);

    std::string raw;
    CHECK(req.SerializeToString(&raw));
    CHECK(!raw.empty());
    CHECK(raw.size() == req.ByteSizeLong());

    basic::LoginRequest out;
    CHECK(out.ParseFromString(raw));
    CHECK(out.username() == "lxl");
    CHECK(out.password() == "123456");
    CHECK(out.client_version() == 3);
    CHECK(out.remember_me() == false);   // 没设置的字段读出来是类型默认值
}

static void test_default_values_are_not_serialized() {
    basic::LoginRequest empty;
    std::string raw = "脏数据";
    CHECK(empty.SerializeToString(&raw));
    CHECK(raw.empty());                  // proto3 标量默认值不写入字节流

    basic::LoginRequest out;
    out.set_username("will-be-cleared");
    CHECK(out.ParseFromString(raw));
    CHECK(out.username().empty());       // ParseFromString 会先清空再解析
}

static void test_manual_bytes_parse() {
    // LoginRequest { username: "lxl", client_version: 3 }
    // 0a 03 6c 78 6c = field1 string "lxl"；18 03 = field3 varint 3
    const std::string manual =
        std::string("\x0a\x03", 2) + "lxl" + std::string("\x18\x03", 2);
    basic::LoginRequest req;
    CHECK(req.ParseFromString(manual));
    CHECK(req.username() == "lxl");
    CHECK(req.client_version() == 3);
    CHECK(req.password().empty());
}

static void test_varint_and_fixed_encoding() {
    std::string raw;

    {
        basic::EncodingLab m;
        m.set_a(150);
        CHECK(m.SerializeToString(&raw));
        CHECK(raw == std::string("\x08\x96\x01", 3));
    }
    {
        basic::EncodingLab m;
        m.set_a(-1);
        CHECK(m.SerializeToString(&raw));
        // tag 0x08 + 9 个 0xff + 0x01，共 11 字节
        std::string expected("\x08", 1);
        expected.append(9, '\xff');
        expected.push_back('\x01');
        CHECK(raw == expected);
    }
    {
        basic::EncodingLab m;
        m.set_b(-1);    // sint32：ZigZag(-1) = 1
        CHECK(m.SerializeToString(&raw));
        CHECK(raw == std::string("\x10\x01", 2));

        m.set_b(1);     // ZigZag(1) = 2
        CHECK(m.SerializeToString(&raw));
        CHECK(raw == std::string("\x10\x02", 2));
    }
    {
        basic::EncodingLab m;
        m.set_c(0x12345678u);   // fixed32：小端
        CHECK(m.SerializeToString(&raw));
        CHECK(raw == std::string("\x1d\x78\x56\x34\x12", 5));
    }
    {
        basic::EncodingLab m;
        m.set_big(300);         // 多字节 varint：300 = 0x12c -> ac 02
        CHECK(m.SerializeToString(&raw));
        CHECK(raw == std::string("\x30\xac\x02", 3));
    }
}

static void test_repeated_packed_and_unpacked() {
    basic::EncodingLab packed;
    packed.add_nums(1);
    packed.add_nums(2);
    packed.add_nums(3);
    std::string raw;
    CHECK(packed.SerializeToString(&raw));
    CHECK(raw == std::string("\x2a\x03\x01\x02\x03", 5));

    // unpacked 写法：每个元素都带自己的 tag 0x28
    const std::string unpacked("\x28\x01\x28\x02\x28\x03", 6);
    basic::EncodingLab out;
    CHECK(out.ParseFromString(unpacked));
    CHECK(out.nums_size() == 3);
    CHECK(out.nums(0) == 1 && out.nums(1) == 2 && out.nums(2) == 3);
}

static void fill_full_message(chat::ChatMessage& msg) {
    msg.set_msg_id(1001);
    common::UserSummary* sender = msg.mutable_sender();
    sender->set_uid(42);
    sender->set_nickname("小明");
    sender->set_avatar_url("https://example.com/a.png");
    msg.set_type(chat::MESSAGE_TYPE_TEXT);

    msg.mutable_sent_at()->set_seconds(1700000000);
    msg.mutable_sent_at()->set_nanos(123456789);

    chat::ChatMessage::ClientInfo* client = msg.mutable_client();
    client->set_platform("linux");
    client->set_app_version("1.0.0");

    msg.mutable_text()->set_text("你好，protobuf！");

    msg.add_mentions("小红");
    msg.add_mentions("小刚");
    (*msg.mutable_headers())["trace-id"] = "abc-123";
    (*msg.mutable_headers())["from"] = "linux";
    msg.set_extra(std::string("\x01\x02\x00\xff", 4));
}

static void test_full_message_roundtrip() {
    chat::ChatMessage msg;
    fill_full_message(msg);

    std::string raw;
    CHECK(msg.SerializeToString(&raw));
    CHECK(raw.size() == msg.ByteSizeLong());

    chat::ChatMessage out;
    CHECK(out.ParseFromString(raw));
    CHECK(out.msg_id() == 1001);
    CHECK(out.has_sender());
    CHECK(out.sender().uid() == 42);
    CHECK(out.sender().nickname() == "小明");
    CHECK(out.sender().avatar_url() == "https://example.com/a.png");
    CHECK(out.type() == chat::MESSAGE_TYPE_TEXT);
    CHECK(out.has_sent_at());
    CHECK(out.sent_at().seconds() == 1700000000);
    CHECK(out.sent_at().nanos() == 123456789);
    CHECK(out.has_client());
    CHECK(out.client().platform() == "linux");
    CHECK(out.client().app_version() == "1.0.0");
    CHECK(out.content_case() == chat::ChatMessage::kText);
    CHECK(out.text().text() == "你好，protobuf！");
    CHECK(out.mentions_size() == 2);
    CHECK(out.mentions(0) == "小红");
    CHECK(out.mentions(1) == "小刚");
    CHECK(out.headers_size() == 2);
    const auto& headers = out.headers();
    const auto it = headers.find("trace-id");
    CHECK(it != headers.end());
    if (it != headers.end()) {
        CHECK(it->second == "abc-123");
    }
    const auto from_it = headers.find("from");
    CHECK(from_it != headers.end());
    if (from_it != headers.end()) {
        CHECK(from_it->second == "linux");
    }
    CHECK(out.extra() == std::string("\x01\x02\x00\xff", 4));
}

static void test_oneof_behavior() {
    chat::ChatMessage msg;
    msg.mutable_text()->set_text("hello");
    CHECK(msg.content_case() == chat::ChatMessage::kText);

    // 设置 image 分支会自动清掉 text 分支
    msg.mutable_image()->set_url("https://example.com/cat.png");
    CHECK(msg.content_case() == chat::ChatMessage::kImage);
    CHECK(msg.text().text().empty());

    std::string raw;
    CHECK(msg.SerializeToString(&raw));
    chat::ChatMessage out;
    CHECK(out.ParseFromString(raw));
    CHECK(out.content_case() == chat::ChatMessage::kImage);
    CHECK(out.image().url() == "https://example.com/cat.png");

    // 手工拼一段“两个 oneof 分支都出现”的字节：text="hi" 后跟 image.url="a"
    // 52 04 0a 02 68 69 = text("hi")；5a 03 0a 01 61 = image{url:"a"}
    const std::string two_branches(
        "\x52\x04\x0a\x02\x68\x69\x5a\x03\x0a\x01\x61", 11);
    chat::ChatMessage last;
    CHECK(last.ParseFromString(two_branches));
    CHECK(last.content_case() == chat::ChatMessage::kImage);   // 后出现的生效
    CHECK(last.image().url() == "a");
    CHECK(last.text().text().empty());
}

static void test_map_encoding() {
    chat::ChatMessage msg;
    (*msg.mutable_headers())["k"] = "v";
    std::string raw;
    CHECK(msg.SerializeToString(&raw));
    CHECK(raw == std::string("\x6a\x06\x0a\x01\x6b\x12\x01\x76", 8));

    chat::ChatMessage out;
    CHECK(out.ParseFromString(std::string("\x6a\x06\x0a\x01\x6b\x12\x01\x76", 8)));
    CHECK(out.headers_size() == 1);
    CHECK(out.headers().at("k") == "v");
}

static void test_unknown_fields_preserved() {
    basic::LoginRequest req;
    req.set_username("lxl");
    std::string raw;
    CHECK(req.SerializeToString(&raw));

    // 模拟“新版 proto 新增了字段 99（varint）”，旧代码不认识它：
    // tag = (99 << 3) | 0 = 792 -> varint 98 06；值 42 -> 2a
    const std::string future_field("\x98\x06\x2a", 3);
    raw += future_field;

    basic::LoginRequest out;
    CHECK(out.ParseFromString(raw));
    CHECK(out.username() == "lxl");

    // 旧代码重新序列化时会把未知字段原样带回去（C++ 实现从 protobuf 3.5 起支持）
    std::string reserialized;
    CHECK(out.SerializeToString(&reserialized));
    CHECK(reserialized.find(future_field) != std::string::npos);
    CHECK(reserialized.size() == raw.size());
}

static void test_concatenated_messages_merge() {
    chat::ChatMessage a;
    a.set_msg_id(1);
    a.add_mentions("a");
    chat::ChatMessage b;
    b.set_msg_id(2);
    b.add_mentions("b");

    std::string raw_a;
    std::string raw_b;
    CHECK(a.SerializeToString(&raw_a));
    CHECK(b.SerializeToString(&raw_b));

    // 两条消息的序列化结果首尾拼接后，按解析规则等价于 Merge：
    // 标量字段后出现的覆盖先出现的，repeated 两边追加。
    chat::ChatMessage out;
    CHECK(out.ParseFromString(raw_a + raw_b));
    CHECK(out.msg_id() == 2);
    CHECK(out.mentions_size() == 2);
    CHECK(out.mentions(0) == "a");
    CHECK(out.mentions(1) == "b");
}

static void test_enum_helpers() {
    CHECK(chat::MessageType_IsValid(chat::MESSAGE_TYPE_TEXT));
    CHECK(chat::MessageType_IsValid(0));
    CHECK(!chat::MessageType_IsValid(99));
    CHECK(std::string(chat::MessageType_Name(chat::MESSAGE_TYPE_IMAGE)) ==
          "MESSAGE_TYPE_IMAGE");

    chat::ChatMessage msg;
    CHECK(msg.type() == chat::MESSAGE_TYPE_UNSPECIFIED);
}

static void test_malformed_input() {
    basic::LoginRequest out;
    CHECK(!out.ParseFromString(std::string("\x08", 1)));           // 有 tag 没有值
    CHECK(!out.ParseFromString(std::string("\x0a\x05" "ab", 4)));  // 声明长度 5 但只有 2 字节
    CHECK(!out.ParseFromString(std::string("\x00", 1)));           // 字段编号 0 非法
}

int main() {
    struct Case {
        const char* name;
        void (*fn)();
    };
    const Case cases[] = {
        {"基础序列化与反序列化", test_basic_roundtrip},
        {"proto3 默认值不参与序列化", test_default_values_are_not_serialized},
        {"手工字节流解析", test_manual_bytes_parse},
        {"varint / ZigZag / fixed32 编码", test_varint_and_fixed_encoding},
        {"repeated packed 与 unpacked", test_repeated_packed_and_unpacked},
        {"完整 ChatMessage 往返", test_full_message_roundtrip},
        {"oneof 语义", test_oneof_behavior},
        {"map 编码", test_map_encoding},
        {"未知字段保留", test_unknown_fields_preserved},
        {"拼接消息的合并语义", test_concatenated_messages_merge},
        {"枚举辅助函数", test_enum_helpers},
        {"非法输入返回失败", test_malformed_input},
    };

    for (const Case& c : cases) {
        const int before = g_failed;
        c.fn();
        std::printf("[%s] %s\n", g_failed == before ? " OK " : "FAIL", c.name);
    }

    if (g_failed == 0) {
        std::printf("全部测试通过\n");
        return 0;
    }
    std::printf("共有 %d 处断言失败\n", g_failed);
    return 1;
}
