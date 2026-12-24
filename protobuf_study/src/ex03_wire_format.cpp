#include <cstdint>
#include <cstdio>
#include <string>

#include "demo_util.h"
#include "study/basic/v1/basic.pb.h"
#include "study/chat/v1/chat.pb.h"

namespace basic = study::basic::v1;
namespace chat  = study::chat::v1;

// ---------------------------------------------------------------------------
// 一个最小的 wire format 解码器：
// 不依赖任何 .proto，只按照“tag -> 线类型 -> 值”的规则把字节流拆开。
// 目的不是替代 protobuf，而是让你亲眼看到二进制里到底有什么。
// ---------------------------------------------------------------------------
static bool read_varint(const std::string& data, std::size_t& pos, std::uint64_t& value) {
  value = 0;
  int shift = 0;
  while(pos < data.size()) {
    const std::uint8_t byte = static_cast<std::uint8_t>(data[pos++]);
    value |= static_cast<std::uint64_t>(byte & 0x7f) << shift;

    if((byte & 0x80) == 0) {
      return true;
    }

    shift += 7;
    if(shift >= 70) {
      return false;
    }
  }

  return false;   // 数据在半途结束，varint 不完整
}

static void dump_wire(const std::string& data) {
  std::size_t pos = 0;
  while(pos < data.size()) {
    std::uint64_t tag = 0;
    if(!read_varint(data, pos, tag)) {
      std::printf("  <tag 读取失败>\n");
      return;
    }
    
    const std::uint32_t field = static_cast<std::uint32_t>(tag >> 3);
    const std::uint32_t wire = static_cast<std::uint32_t>(tag & 0x07u);
    std::printf("  field=%-3u wire=%u  ", field, wire);

    switch (wire) {
      case 0: {   // VARINT
        std::uint64_t v = 0;
        if (!read_varint(data, pos, v)) {
          std::printf("<varint 截断>\n");
          return;
        }
        std::printf("varint=%llu (0x%llx)\n",
        static_cast<unsigned long long>(v),
        static_cast<unsigned long long>(v));
        break;
      }
      case 1: {   // 64 位定长，小端
        if (pos + 8 > data.size()) {
          std::printf("<64 位定长截断>\n");
          return;
        }
        std::uint64_t v = 0;
        for (int i = 0; i < 8; ++i) {
          v |= static_cast<std::uint64_t>(
                static_cast<unsigned char>(data[pos + i]))
                << (8 * i);
        }
        pos += 8;
        std::printf("fixed64=0x%llx\n", static_cast<unsigned long long>(v));
        break;
      }
      case 2: {   // LEN：varint 长度 + 内容
        std::uint64_t len = 0;
        if (!read_varint(data, pos, len)) {
          std::printf("<长度读取失败>\n");
          return;
        }
        if (len > data.size() - pos) {
          std::printf("<len=%llu 超出剩余字节>\n",
                        static_cast<unsigned long long>(len));
          return;
        }
        const std::string payload = data.substr(pos, static_cast<std::size_t>(len));
        pos += static_cast<std::size_t>(len);
        std::printf("len=%llu bytes=[%s]",
                      static_cast<unsigned long long>(len),
                      hex_str(payload).c_str());
        bool printable = !payload.empty();
        for (unsigned char c : payload) {
          if (c < 0x20 || c > 0x7e) {
            printable = false;
            break;
          }
        }
        if (printable) {
          std::printf("  ascii=\"%s\"", payload.c_str());
        }
        std::printf("\n");
        break;
      }
      case 5: {   // 32 位定长，小端
        if (pos + 4 > data.size()) {
          std::printf("<32 位定长截断>\n");
          return;
        }
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
          v |= static_cast<std::uint32_t>(
                static_cast<unsigned char>(data[pos + i]))
                << (8 * i);
        }
        pos += 4;
        std::printf("fixed32=0x%x\n", v);
        break;
      }
      default:
      std::printf("wire type %u 未定义/已废弃，停止解析\n", wire);
      return;
    }  
  }
}

int main() {
    int failed = 0;
    std::string raw;

    // ---- 1. 最小 varint 字段 ----
    // EncodingLab.a 是 int32，字段编号 1，wire type 0：
    //   tag = (1 << 3) | 0 = 0x08
    //   150 = 0b1001_0110 -> 低 7 位 0x16 加续位 0x96，剩下 0x01
    {
        basic::EncodingLab m;
        m.set_a(150);
        m.SerializeToString(&raw);
        failed += expect_hex("int32 a=150", raw, "08 96 01");
    }

    // ---- 2. 负数：int32 与 sint32 的区别 ----
    {
        basic::EncodingLab m;
        m.set_a(-1);
        m.SerializeToString(&raw);
        // int32 负数会符号扩展到 64 位再按 varint 编码，固定占 10 字节
        failed += expect_hex("int32 a=-1（符号扩展，10 字节）", raw,
                             "08 ff ff ff ff ff ff ff ff ff 01");
    }
    {
        basic::EncodingLab m;
        m.set_b(-1);    // ZigZag: -1 -> 1
        m.SerializeToString(&raw);
        failed += expect_hex("sint32 b=-1（ZigZag 后为 1）", raw, "10 01");

        m.set_b(1);     // ZigZag: 1 -> 2
        m.SerializeToString(&raw);
        failed += expect_hex("sint32 b=1（ZigZag 后为 2）", raw, "10 02");
    }

    // ---- 3. fixed32：定长 4 字节，小端 ----
    {
        basic::EncodingLab m;
        m.set_c(0x12345678u);
        m.SerializeToString(&raw);
        failed += expect_hex("fixed32 c=0x12345678", raw, "1d 78 56 34 12");
    }

    // ---- 4. string：wire type 2 = varint 长度 + 字节 ----
    {
        basic::EncodingLab m;
        m.set_d("hi");
        m.SerializeToString(&raw);
        failed += expect_hex("string d=\"hi\"", raw, "22 02 68 69");
    }

    // ---- 5. repeated：proto3 默认 packed 编码 ----
    {
        basic::EncodingLab m;
        m.add_nums(1);
        m.add_nums(2);
        m.add_nums(3);
        m.SerializeToString(&raw);
        failed += expect_hex("repeated int32 nums={1,2,3}（packed）", raw,
                             "2a 03 01 02 03");
    }
    {
        // 手工按“未打包”写法拼：每个元素都带 tag 0x28（field 5, wire type 0）
        const std::string unpacked("\x28\x01\x28\x02\x28\x03", 6);
        basic::EncodingLab m;
        const bool ok = m.ParseFromString(unpacked);
        failed += check(ok && m.nums_size() == 3 && m.nums(0) == 1 &&
                        m.nums(1) == 2 && m.nums(2) == 3,
                        "解析器同样接受 unpacked 写法（协议要求两种都认）");
    }

    // ---- 6. int64 的多字节 varint ----
    // 300 = 0x12c -> 低 7 位 0x2c|0x80 = 0xac，高位 0x02
    {
        basic::EncodingLab m;
        m.set_big(300);
        m.SerializeToString(&raw);
        failed += expect_hex("int64 big=300", raw, "30 ac 02");
    }

    // ---- 7. 子消息、map、oneof 在线格式上的样子 ----
    {
        // sender 是字段 2 的子消息：tag=(2<<3)|2=0x12，后面是“长度 + 子消息字节”
        // 子消息里 uid=42：tag=(1<<3)|0=0x08，值 0x2a
        chat::ChatMessage m;
        m.mutable_sender()->set_uid(42);
        m.SerializeToString(&raw);
        failed += expect_hex("子消息 sender{uid=42}", raw, "12 02 08 2a");
    }
    {
        // map 字段 13：tag=(13<<3)|2=0x6a；每个 entry 是子消息：
        //   key 字段 1：0a 01 6b ("k")；value 字段 2：12 01 76 ("v")，共 6 字节
        chat::ChatMessage m;
        (*m.mutable_headers())["k"] = "v";
        m.SerializeToString(&raw);
        failed += expect_hex("map headers{\"k\":\"v\"}", raw,
                             "6a 06 0a 01 6b 12 01 76");
    }
    {
        // oneof 的 text 分支是字段 10：tag=(10<<3)|2=0x52
        // TextContent.text 是字段 1 的 string："hi" -> 0a 02 68 69（4 字节）
        chat::ChatMessage m;
        m.mutable_text()->set_text("hi");
        m.SerializeToString(&raw);
        failed += expect_hex("oneof text=\"hi\"", raw, "52 04 0a 02 68 69");
    }

    // ---- 8. 反过来：自己拼字节流，交给 ParseFromString ----
    {
        // LoginRequest { username = 1, client_version = 3 }
        // field 1 string "lxl": 0a 03 6c 78 6c
        // field 3 varint 3:     18 03
        const std::string manual =
            std::string("\x0a\x03", 2) + "lxl" + std::string("\x18\x03", 2);
        basic::LoginRequest req;
        const bool ok = req.ParseFromString(manual);
        failed += check(ok && req.username() == "lxl" && req.client_version() == 3 &&
                        req.password().empty(),
                        "手工拼字节流 -> ParseFromString 得到 LoginRequest");
    }

    // ---- 9. 用最小的解码器看一条完整 ChatMessage ----
    {
        chat::ChatMessage m;
        m.set_msg_id(1001);                 // 1001 -> varint e9 07
        m.mutable_sender()->set_uid(42);
        m.mutable_sender()->set_nickname("lxl");
        m.mutable_text()->set_text("hi");
        (*m.mutable_headers())["k"] = "v";
        m.SerializeToString(&raw);

        std::printf("\n--- ChatMessage 线格式（%zu 字节）---\n", raw.size());
        hex_dump(raw, "原始字节");
        std::printf("按 tag/wire_type 拆开：\n");
        dump_wire(raw);
        // 注意：wire type 只说明“怎么读这段字节”；LEN 到底是 string、bytes、
        // 子消息还是 packed 数组，必须结合 .proto 才知道 —— 这就是 schema 驱动的编码。
    }

    std::printf("\n%s\n", failed == 0 ? "全部通过" : "存在失败项");
    return failed == 0 ? 0 : 1;
}
