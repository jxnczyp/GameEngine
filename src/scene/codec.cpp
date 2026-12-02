// =============================================================================
// Scene/codec 叶子实现：S-5a 双格式纯编解码器（include/scene/codec.hpp 契约实现）
// 详设路径：docs/scene/codec_detailed_design.md（v1.1，已冻结落卷 2026-11-29）
// 实现要点：
//   - 全部 [Game]（与调用方同线程）；无全局态、无跨调用状态（不同实例可并发）。
//   - 所有解析产物字符串/数组一律拷入调用方 arena（§3 指针约束：禁止本叶内部分配
//     后外借堆内存）；解析期仅复用单一 Temp 临时缓冲（近零分配口径，MEM-R05）。
//   - 错误码复用 Core 通用段 0x0001 段（详设 §2：不新增 Scene 段编号，零私增）。
//   - 文本格式（缩进 JSON 超集，S-5a-ARB-1=A 严格 parser，超集外全拒）：
//       {
//         "name": "<节点名>",                    —— 节点 = 实体占位
//         "kv": [ { "name": "<块名>",
//                   "<key>": "<value>", ... },   —— 键值块 = 组件占位（字段级
//                 ... ],                            未知键值原样透传，§5 不丢弃）
//         "blob": [ { "name": "<块名>", "pod": 0|1,
//                     "data": "<hex>" }, ... ],  —— 字节块（pod=1 承载 Math POD）
//         "children": [ { ... }, ... ]           —— 子树递归
//       }
//     键值一律字符串（最小转义：\\ 与 \"）；"pod" 为裸 0/1；严格拒绝：尾随逗号/
//     注释/未加引号键/结构级未知键/重复键；结构级未知键显式失败（字段级透传）。
//   - 二进制格式（固定 little-endian，S-5a-ARB-3=A；S-5a-ARB-2=B 无 checksum 字段）：
//       {u16 schemaId, u16 version}（4B）然后按节点递归：
//       u16 nameLen, name; u16 kvCount, {u16 kLen, k, u16 vLen, v}*;
//       u16 blobCount, {u16 nameLen, name, u8 podFlag, u32 dataLen,
//                       [8B 绝对偏移对齐填充（恒 0x00）], data}*;
//       u16 childCount, 子节点递归*
//     对齐填充按流绝对偏移（含 4B 版本头）计算；解码校验填充恒 0（对齐违规注入
//     显式失败）；嵌套深度上限 kMaxParseDepth（超限显式失败，防解析栈溢出）。
// =============================================================================

#include "scene/codec.hpp"

#include <cstring>
#include <format>
#include <string_view>

namespace engine::scene {

namespace {

// ---- 错误码（详设 §2：复用 Core 通用段；常量宿主 = base_types/binser 叶）------
constexpr ErrorCode kErrInvalidParam = 0x0001'0002; // 结构损坏/解析失败/格式非法
constexpr ErrorCode kErrOutOfMemory = 0x0001'0001;  // arena/写出端分配失败透传

// ---- internal：失败构造（MakeErr 经 Log 输出，API-R04 错误不静默）--------------
template <typename T>
[[nodiscard]] Result<T> Fail(ErrorCode code, std::string_view what) {
    return core::MakeErr<T>(code, what);
}

// 解析失败：带行列定位建议信息（详设 §5 信息通道）。
template <typename T>
[[nodiscard]] Result<T> ParseErr(const TextReader& in, std::string_view what) {
    return Fail<T>(kErrInvalidParam,
                   std::format("codec DecodeText @{}:{} {}", in.Line(), in.Col(), what));
}

// 上游/子调用失败的静默透传（错误已由首个 MakeErr 记录，不重复记日志）。
template <typename T, typename U>
[[nodiscard]] Result<T> Propagate(const Result<U>& r) {
    return Result<T>{r.error, T{}};
}

// Result<void> 特化（void{} 非法，聚合初始化仅取错误码）。
template <typename U>
[[nodiscard]] Result<void> PropagateVoid(const Result<U>& r) {
    return Result<void>{r.error};
}

// ---- internal：文本游标空白跳过 ------------------------------------------------
void SkipWs(TextReader& in) {
    for (;;) {
        const char c = in.Peek();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            in.Advance();
        } else {
            return;
        }
    }
}

// ---- internal：十六进制值；非十六进制返回 -1 -----------------------------------
int HexVal(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

// ---- internal：arena 承载字符串（全部字符串拷入 arena，§3）----------------------
// 单一 Temp 临时缓冲跨全解析复用（Clear 保留缓冲，非逐串堆分配，MEM-R05）。
using StrScratch = core::Vector<char>;

Result<std::string_view> ParseString(TextReader& in, core::FrameArena& arena, StrScratch& scratch) {
    if (in.Peek() != '"') {
        return ParseErr<std::string_view>(in, "期望字符串字面量");
    }
    in.Advance();
    scratch.Clear();
    for (;;) {
        if (in.Exhausted()) {
            return ParseErr<std::string_view>(in, "字符串未闭合");
        }
        const char c = in.Peek();
        in.Advance();
        if (c == '"') {
            break; // 闭合引号已消费
        }
        if (c == '\\') {
            if (in.Exhausted()) {
                return ParseErr<std::string_view>(in, "字符串未闭合（悬挂转义）");
            }
            const char e = in.Peek();
            in.Advance();
            if (e != '"' && e != '\\') {
                return ParseErr<std::string_view>(in, "非法转义（严格 parser：仅支持 \\\" 与 \\\\）");
            }
            if (!scratch.Push(e)) {
                return Fail<std::string_view>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
            }
        } else if (!scratch.Push(c)) {
            return Fail<std::string_view>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
        }
    }
    const core::u64 n = scratch.Size();
    // 对齐契约 = 16（memory 叶 MemAlloc 契约下限，陷阱清单 #4）；n==0 时占位 1 字节
    //（arena.Alloc(0) 返回 nullptr 契约，视图仍合法指向 arena 内存）。
    char* dst = static_cast<char*>(arena.Alloc(n > 0 ? n : 1, 16));
    if (dst == nullptr && n > 0) {
        return Fail<std::string_view>(kErrOutOfMemory,
                                      "codec DecodeText arena 分配失败（透传调用方 arena）");
    }
    if (n > 0) {
        std::memcpy(dst, scratch.Data(), static_cast<size_t>(n));
    }
    return core::MakeOk(std::string_view(dst, static_cast<size_t>(n)));
}

// ---- internal：临时数组 → arena 连续数组（span 视图，§3 指针约束）--------------
template <typename T>
Result<std::span<const T>> ArenaSpan(core::Vector<T>& src, core::FrameArena& arena) {
    const core::u64 n = src.Size();
    if (n == 0) {
        return core::MakeOk(std::span<const T>{});
    }
    void* dst = arena.Alloc(n * sizeof(T), 16);
    if (dst == nullptr) {
        return Fail<std::span<const T>>(kErrOutOfMemory,
                                        "codec DecodeText arena 分配失败（透传调用方 arena）");
    }
    std::memcpy(dst, src.Data(), static_cast<size_t>(n * sizeof(T)));
    return core::MakeOk(
        std::span<const T>{static_cast<const T*>(dst), static_cast<size_t>(n)});
}

// ---- internal：文本解析——单个键值块对象 ----------------------------------------
Result<NodeBlock> ParseKvBlock(TextReader& in, core::FrameArena& arena, StrScratch& scratch) {
    if (in.Peek() != '{') {
        return ParseErr<NodeBlock>(in, "期望键值块对象 '{'");
    }
    in.Advance();
    NodeBlock blk{};
    bool has_name = false;
    bool first_k = true;
    core::Vector<NodeKVEntry> entries{core::MemTag::Temp, 0};
    for (;;) {
        SkipWs(in);
        if (in.Exhausted()) {
            return ParseErr<NodeBlock>(in, "键值块对象未闭合");
        }
        if (in.Peek() == '}') {
            in.Advance();
            break;
        }
        if (!first_k) {
            if (in.Peek() != ',') {
                return ParseErr<NodeBlock>(in, "期望 ',' 分隔（严格 parser）");
            }
            in.Advance();
            SkipWs(in);
            if (in.Peek() == '}') {
                return ParseErr<NodeBlock>(in, "尾随逗号（严格 parser：超集外全拒）");
            }
        }
        first_k = false;
        auto key = ParseString(in, arena, scratch);
        if (key.IsErr()) {
            return Propagate<NodeBlock>(key);
        }
        SkipWs(in);
        if (in.Peek() != ':') {
            return ParseErr<NodeBlock>(in, "期望 ':'");
        }
        in.Advance();
        SkipWs(in);
        if (!has_name) {
            if (key.value != "name") {
                return ParseErr<NodeBlock>(in, "键值块首个键必须为 \"name\"（严格 parser）");
            }
            has_name = true;
            auto v = ParseString(in, arena, scratch);
            if (v.IsErr()) {
                return Propagate<NodeBlock>(v);
            }
            blk.name = v.value;
        } else {
            // 字段级键值：原样透传（未知键不丢弃，§5 字段只增原则承载侧）。
            for (core::u64 i = 0; i < entries.Size(); ++i) {
                if (entries.Data()[i].key == key.value) {
                    return ParseErr<NodeBlock>(in, "键值块内重复键（严格 parser）");
                }
            }
            auto v = ParseString(in, arena, scratch);
            if (v.IsErr()) {
                return Propagate<NodeBlock>(v);
            }
            if (!entries.Push(NodeKVEntry{key.value, v.value})) {
                return Fail<NodeBlock>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
            }
        }
    }
    auto span = ArenaSpan(entries, arena);
    if (span.IsErr()) {
        return Propagate<NodeBlock>(span);
    }
    blk.entries = span.value;
    return core::MakeOk(blk);
}

// ---- internal：文本解析——单个字节块对象 ----------------------------------------
Result<NodeBlob> ParseBlob(TextReader& in, core::FrameArena& arena, StrScratch& scratch) {
    if (in.Peek() != '{') {
        return ParseErr<NodeBlob>(in, "期望字节块对象 '{'");
    }
    in.Advance();
    NodeBlob blob{};
    bool has_name = false, has_pod = false, has_data = false;
    core::Vector<core::u8> data{core::MemTag::Temp, 0};
    bool first_k = true;
    for (;;) {
        SkipWs(in);
        if (in.Exhausted()) {
            return ParseErr<NodeBlob>(in, "字节块对象未闭合");
        }
        if (in.Peek() == '}') {
            in.Advance();
            break;
        }
        if (!first_k) {
            if (in.Peek() != ',') {
                return ParseErr<NodeBlob>(in, "期望 ',' 分隔（严格 parser）");
            }
            in.Advance();
            SkipWs(in);
            if (in.Peek() == '}') {
                return ParseErr<NodeBlob>(in, "尾随逗号（严格 parser：超集外全拒）");
            }
        }
        first_k = false;
        auto key = ParseString(in, arena, scratch);
        if (key.IsErr()) {
            return Propagate<NodeBlob>(key);
        }
        SkipWs(in);
        if (in.Peek() != ':') {
            return ParseErr<NodeBlob>(in, "期望 ':'");
        }
        in.Advance();
        SkipWs(in);
        if (key.value == "name") {
            if (has_name) {
                return ParseErr<NodeBlob>(in, "字节块重复键 \"name\"（严格 parser）");
            }
            has_name = true;
            auto v = ParseString(in, arena, scratch);
            if (v.IsErr()) {
                return Propagate<NodeBlob>(v);
            }
            blob.name = v.value;
        } else if (key.value == "pod") {
            if (has_pod) {
                return ParseErr<NodeBlob>(in, "字节块重复键 \"pod\"（严格 parser）");
            }
            has_pod = true;
            if (in.Peek() != '0' && in.Peek() != '1') {
                return ParseErr<NodeBlob>(in, "\"pod\" 取值须为裸 0/1（严格 parser）");
            }
            blob.math_pod = in.Peek() == '1';
            in.Advance();
        } else if (key.value == "data") {
            if (has_data) {
                return ParseErr<NodeBlob>(in, "字节块重复键 \"data\"（严格 parser）");
            }
            has_data = true;
            auto v = ParseString(in, arena, scratch);
            if (v.IsErr()) {
                return Propagate<NodeBlob>(v);
            }
            if ((v.value.size() & core::u64{1}) != 0) {
                return ParseErr<NodeBlob>(in, "hex 长度须为偶数");
            }
            for (core::u64 i = 0; i + 1 < v.value.size(); i += 2) {
                const int hi = HexVal(v.value[static_cast<size_t>(i)]);
                const int lo = HexVal(v.value[static_cast<size_t>(i + 1)]);
                if (hi < 0 || lo < 0) {
                    return ParseErr<NodeBlob>(in, "非法十六进制字符");
                }
                if (!data.Push(static_cast<core::u8>((hi << 4) | lo))) {
                    return Fail<NodeBlob>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
                }
            }
        } else {
            return ParseErr<NodeBlob>(
                in, std::format("字节块未知键 \"{}\"（严格 parser：仅 name/pod/data）", key.value));
        }
    }
    if (!has_name || !has_pod || !has_data) {
        return ParseErr<NodeBlob>(in, "字节块缺失必需键（name/pod/data）");
    }
    const core::u64 n = data.Size();
    // Math POD 块对齐 16（Vec4/Quat/Mat4 布局，MEM-R08 位精确）；其余 16 下限统一。
    core::u8* dst = static_cast<core::u8*>(arena.Alloc(n > 0 ? n : 1, 16));
    if (dst == nullptr && n > 0) {
        return Fail<NodeBlob>(kErrOutOfMemory,
                              "codec DecodeText arena 分配失败（透传调用方 arena）");
    }
    if (n > 0) {
        std::memcpy(dst, data.Data(), static_cast<size_t>(n));
    }
    blob.bytes = std::span<const core::u8>{dst, static_cast<size_t>(n)};
    return core::MakeOk(blob);
}

// ---- internal：文本解析——节点（递归）-------------------------------------------
Result<TreeNode> ParseNode(TextReader& in, core::FrameArena& arena, StrScratch& scratch,
                           core::u32 depth) {
    if (depth >= kMaxParseDepth) {
        return ParseErr<TreeNode>(in, "嵌套深度超限（解析栈上限 = kMaxParseDepth，显式失败）");
    }
    SkipWs(in);
    if (in.Peek() != '{') {
        return ParseErr<TreeNode>(in, "期望节点对象 '{'");
    }
    in.Advance();

    TreeNode node{};
    bool has_name = false, has_kv = false, has_blob = false, has_children = false;
    core::Vector<NodeBlock> blocks{core::MemTag::Temp, 0};
    core::Vector<NodeBlob> blobs{core::MemTag::Temp, 0};
    core::Vector<TreeNode> children{core::MemTag::Temp, 0};

    bool first = true;
    for (;;) {
        SkipWs(in);
        if (in.Exhausted()) {
            return ParseErr<TreeNode>(in, "节点对象未闭合");
        }
        if (in.Peek() == '}') {
            in.Advance();
            break;
        }
        if (!first) {
            if (in.Peek() != ',') {
                return ParseErr<TreeNode>(in, "期望 ',' 分隔（严格 parser）");
            }
            in.Advance();
            SkipWs(in);
            if (in.Peek() == '}') {
                return ParseErr<TreeNode>(in, "尾随逗号（严格 parser：超集外全拒）");
            }
        }
        first = false;

        auto key = ParseString(in, arena, scratch);
        if (key.IsErr()) {
            return Propagate<TreeNode>(key);
        }
        SkipWs(in);
        if (in.Peek() != ':') {
            return ParseErr<TreeNode>(in, "期望 ':'");
        }
        in.Advance();
        SkipWs(in);

        if (key.value == "name") {
            if (has_name) {
                return ParseErr<TreeNode>(in, "节点重复键 \"name\"（严格 parser）");
            }
            has_name = true;
            auto v = ParseString(in, arena, scratch);
            if (v.IsErr()) {
                return Propagate<TreeNode>(v);
            }
            node.name = v.value;
        } else if (key.value == "kv" || key.value == "blob" || key.value == "children") {
            const bool is_kv = key.value == "kv";
            const bool is_blob = key.value == "blob";
            if ((is_kv && has_kv) || (!is_kv && is_blob && has_blob) ||
                (key.value == "children" && has_children)) {
                return ParseErr<TreeNode>(in, "节点重复键（严格 parser）");
            }
            if (is_kv) {
                has_kv = true;
            } else if (is_blob) {
                has_blob = true;
            } else {
                has_children = true;
            }
            if (in.Peek() != '[') {
                return ParseErr<TreeNode>(in, "期望数组 '['");
            }
            in.Advance();
            bool first_e = true;
            for (;;) {
                SkipWs(in);
                if (in.Exhausted()) {
                    return ParseErr<TreeNode>(in, "数组未闭合");
                }
                if (in.Peek() == ']') {
                    in.Advance();
                    break;
                }
                if (!first_e) {
                    if (in.Peek() != ',') {
                        return ParseErr<TreeNode>(in, "期望 ',' 分隔（严格 parser）");
                    }
                    in.Advance();
                    SkipWs(in);
                    if (in.Peek() == ']') {
                        return ParseErr<TreeNode>(in, "尾随逗号（严格 parser：超集外全拒）");
                    }
                }
                first_e = false;
                if (is_kv) {
                    auto b = ParseKvBlock(in, arena, scratch);
                    if (b.IsErr()) {
                        return Propagate<TreeNode>(b);
                    }
                    if (!blocks.Push(b.value)) {
                        return Fail<TreeNode>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
                    }
                } else if (is_blob) {
                    auto b = ParseBlob(in, arena, scratch);
                    if (b.IsErr()) {
                        return Propagate<TreeNode>(b);
                    }
                    if (!blobs.Push(b.value)) {
                        return Fail<TreeNode>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
                    }
                } else {
                    auto c = ParseNode(in, arena, scratch, depth + 1);
                    if (c.IsErr()) {
                        return Propagate<TreeNode>(c);
                    }
                    if (!children.Push(c.value)) {
                        return Fail<TreeNode>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
                    }
                }
            }
        } else {
            return ParseErr<TreeNode>(
                in, std::format("结构级未知键 \"{}\"（严格 parser：结构键仅 name/kv/blob/"
                                "children；字段级未知键请置于 kv 块透传）",
                                key.value));
        }
    }

    auto kv_s = ArenaSpan(blocks, arena);
    if (kv_s.IsErr()) {
        return Propagate<TreeNode>(kv_s);
    }
    node.kv_blocks = kv_s.value;
    auto blob_s = ArenaSpan(blobs, arena);
    if (blob_s.IsErr()) {
        return Propagate<TreeNode>(blob_s);
    }
    node.blobs = blob_s.value;
    auto child_s = ArenaSpan(children, arena);
    if (child_s.IsErr()) {
        return Propagate<TreeNode>(child_s);
    }
    node.children = child_s.value;
    return core::MakeOk(node);
}

// ---- internal：文本写出原语 -----------------------------------------------------
bool WriteJsonStr(TextWriter& out, std::string_view s) {
    if (!out.AppendChar('"')) {
        return false;
    }
    for (const char c : s) {
        if (c == '"' || c == '\\') {
            if (!out.AppendChar('\\') || !out.AppendChar(c)) {
                return false;
            }
        } else if (!out.AppendChar(c)) {
            return false;
        }
    }
    return out.AppendChar('"');
}

bool WriteIndent(TextWriter& out, core::u32 spaces) {
    for (core::u32 i = 0; i < spaces; ++i) {
        if (!out.AppendChar(' ')) {
            return false;
        }
    }
    return true;
}

Result<void> WriteFail() {
    return Fail<void>(kErrOutOfMemory, "codec EncodeText 写出失败（透传写出端扩容失败）");
}

// ---- internal：文本节点写出（缩进 = 2 空格逐层递进）-----------------------------
Result<void> WriteTextNode(const TreeNode& node, TextWriter& out, core::u32 depth) {
    if (depth >= kMaxParseDepth) {
        return Fail<void>(kErrInvalidParam, "codec EncodeText 嵌套深度超限（与解析上限对称）");
    }
    const core::u32 base = depth * 2;
    if (!WriteIndent(out, base) || !out.Append("{\n") || !WriteIndent(out, base + 2) ||
        !out.Append("\"name\": ") || !WriteJsonStr(out, node.name)) {
        return WriteFail();
    }
    if (!node.kv_blocks.empty()) {
        if (!out.Append(",\n") || !WriteIndent(out, base + 2) || !out.Append("\"kv\": [")) {
            return WriteFail();
        }
        for (size_t i = 0; i < node.kv_blocks.size(); ++i) {
            const NodeBlock& b = node.kv_blocks[i];
            if (i != 0 && !out.AppendChar(',')) {
                return WriteFail();
            }
            if (!out.Append("\n") || !WriteIndent(out, base + 4) || !out.Append("{\n") ||
                !WriteIndent(out, base + 6) || !out.Append("\"name\": ") ||
                !WriteJsonStr(out, b.name)) {
                return WriteFail();
            }
            for (const NodeKVEntry& e : b.entries) {
                if (!out.Append(",\n") || !WriteIndent(out, base + 6) ||
                    !WriteJsonStr(out, e.key) || !out.Append(": ") ||
                    !WriteJsonStr(out, e.value)) {
                    return WriteFail();
                }
            }
            if (!out.Append("\n") || !WriteIndent(out, base + 4) || !out.Append("}")) {
                return WriteFail();
            }
        }
        if (!out.Append("\n") || !WriteIndent(out, base + 2) || !out.Append("]")) {
            return WriteFail();
        }
    }
    if (!node.blobs.empty()) {
        if (!out.Append(",\n") || !WriteIndent(out, base + 2) || !out.Append("\"blob\": [")) {
            return WriteFail();
        }
        for (size_t i = 0; i < node.blobs.size(); ++i) {
            const NodeBlob& b = node.blobs[i];
            if (i != 0 && !out.AppendChar(',')) {
                return WriteFail();
            }
            if (!out.Append("\n") || !WriteIndent(out, base + 4) || !out.Append("{\n") ||
                !WriteIndent(out, base + 6) || !out.Append("\"name\": ") ||
                !WriteJsonStr(out, b.name) || !out.Append(",\n") ||
                !WriteIndent(out, base + 6) || !out.Append("\"pod\": ") ||
                !out.AppendChar(b.math_pod ? '1' : '0') || !out.Append(",\n") ||
                !WriteIndent(out, base + 6) || !out.Append("\"data\": \"")) {
                return WriteFail();
            }
            constexpr char kDigits[] = "0123456789abcdef";
            for (const core::u8 byte : b.bytes) {
                if (!out.AppendChar(kDigits[byte >> 4]) || !out.AppendChar(kDigits[byte & 0x0F])) {
                    return WriteFail();
                }
            }
            if (!out.Append("\"\n") || !WriteIndent(out, base + 4) || !out.Append("}")) {
                return WriteFail();
            }
        }
        if (!out.Append("\n") || !WriteIndent(out, base + 2) || !out.Append("]")) {
            return WriteFail();
        }
    }
    if (!node.children.empty()) {
        if (!out.Append(",\n") || !WriteIndent(out, base + 2) || !out.Append("\"children\": [")) {
            return WriteFail();
        }
        for (size_t i = 0; i < node.children.size(); ++i) {
            if (i != 0 && !out.AppendChar(',')) {
                return WriteFail();
            }
            if (!out.Append("\n")) {
                return WriteFail();
            }
            auto c = WriteTextNode(node.children[i], out, depth + 1);
            if (c.IsErr()) {
                return PropagateVoid(c);
            }
        }
        if (!out.Append("\n") || !WriteIndent(out, base + 2) || !out.Append("]")) {
            return WriteFail();
        }
    }
    if (!out.Append("\n") || !WriteIndent(out, base) || !out.Append("}")) {
        return WriteFail();
    }
    return core::MakeOk();
}

// ---- internal：二进制偏移账本（流绝对偏移，含 4B 版本头；8B 对齐承载）------------
struct BinOffset {
    core::u64 offset = 0;
};

Result<void> BinWriteFail() {
    return Fail<void>(kErrOutOfMemory, "codec EncodeBinary 写出失败（透传写出端扩容失败）");
}

bool WriteLen16(core::BinaryWriter& out, BinOffset& off, core::u16 v) {
    if (!out.WriteScalar(v)) {
        return false;
    }
    off.offset += 2;
    return true;
}

bool WriteStr16(core::BinaryWriter& out, BinOffset& off, std::string_view s) {
    if (s.size() > 0xFFFF) {
        return false; // 调用方已先行显式失败（长度超 u16 域），此处兜底拒绝写出
    }
    if (!WriteLen16(out, off, static_cast<core::u16>(s.size()))) {
        return false;
    }
    const auto bytes =
        std::span<const core::u8>{reinterpret_cast<const core::u8*>(s.data()), s.size()};
    if (!bytes.empty() && !out.WritePodBlock<core::u8>(bytes)) {
        return false;
    }
    off.offset += bytes.size();
    return true;
}

bool WritePad8(core::BinaryWriter& out, BinOffset& off) {
    const core::u64 pad = (8 - (off.offset % 8)) % 8;
    for (core::u64 i = 0; i < pad; ++i) {
        if (!out.WriteScalar<core::u8>(0)) {
            return false;
        }
    }
    off.offset += pad;
    return true;
}

bool WriteBlobBytes(core::BinaryWriter& out, BinOffset& off, std::span<const core::u8> bytes) {
    if (!bytes.empty() && !out.WritePodBlock<core::u8>(bytes)) {
        return false;
    }
    off.offset += bytes.size();
    return true;
}

Result<void> WriteBinNode(const TreeNode& node, core::BinaryWriter& out, BinOffset& off,
                          core::u32 depth) {
    if (depth >= kMaxParseDepth) {
        return Fail<void>(kErrInvalidParam, "codec EncodeBinary 嵌套深度超限（与解析上限对称）");
    }
    if (node.name.size() > 0xFFFF) {
        return Fail<void>(kErrInvalidParam, "codec EncodeBinary 节点名长度超 u16 域");
    }
    if (!WriteStr16(out, off, node.name)) {
        return BinWriteFail();
    }
    if (node.kv_blocks.size() > 0xFFFF || node.blobs.size() > 0xFFFF ||
        node.children.size() > 0xFFFF) {
        return Fail<void>(kErrInvalidParam, "codec EncodeBinary 计数超 u16 域");
    }
    // 块名/键/值/字节块名长度域预检（u16 长度前缀格式约束，显式失败而非 OOM 误报）。
    for (const NodeBlock& b : node.kv_blocks) {
        if (b.name.size() > 0xFFFF) {
            return Fail<void>(kErrInvalidParam, "codec EncodeBinary 键值块名长度超 u16 域");
        }
        if (b.entries.size() > 0xFFFF) {
            return Fail<void>(kErrInvalidParam, "codec EncodeBinary 键值块条目计数超 u16 域");
        }
        for (const NodeKVEntry& e : b.entries) {
            if (e.key.size() > 0xFFFF || e.value.size() > 0xFFFF) {
                return Fail<void>(kErrInvalidParam, "codec EncodeBinary 键/值长度超 u16 域");
            }
        }
    }
    for (const NodeBlob& b : node.blobs) {
        if (b.name.size() > 0xFFFF) {
            return Fail<void>(kErrInvalidParam, "codec EncodeBinary 字节块名长度超 u16 域");
        }
    }
    if (!WriteLen16(out, off, static_cast<core::u16>(node.kv_blocks.size()))) {
        return BinWriteFail();
    }
    for (const NodeBlock& b : node.kv_blocks) {
        if (!WriteStr16(out, off, b.name) || b.entries.size() > 0xFFFF ||
            !WriteLen16(out, off, static_cast<core::u16>(b.entries.size()))) {
            return BinWriteFail();
        }
        for (const NodeKVEntry& e : b.entries) {
            if (!WriteStr16(out, off, e.key) || !WriteStr16(out, off, e.value)) {
                return BinWriteFail();
            }
        }
    }
    if (!WriteLen16(out, off, static_cast<core::u16>(node.blobs.size()))) {
        return BinWriteFail();
    }
    for (const NodeBlob& b : node.blobs) {
        if (!WriteStr16(out, off, b.name) || !out.WriteScalar<core::u8>(b.math_pod ? 1 : 0)) {
            return BinWriteFail();
        }
        off.offset += 1;
        if (!out.WriteScalar<core::u32>(static_cast<core::u32>(b.bytes.size()))) {
            return BinWriteFail();
        }
        off.offset += 4;
        if (!WritePad8(out, off) || !WriteBlobBytes(out, off, b.bytes)) {
            return BinWriteFail();
        }
    }
    if (!WriteLen16(out, off, static_cast<core::u16>(node.children.size()))) {
        return BinWriteFail();
    }
    for (const TreeNode& c : node.children) {
        auto r = WriteBinNode(c, out, off, depth + 1);
        if (r.IsErr()) {
            return PropagateVoid(r);
        }
    }
    return core::MakeOk();
}

// ---- internal：二进制读取原语（事务性由 Reader 承载：失败游标不动）--------------
Result<core::u16> ReadLen16(core::BinaryReader& in, BinOffset& off) {
    auto r = in.ReadScalar<core::u16>();
    if (r.IsOk()) {
        off.offset += 2;
    }
    return r;
}

// 读入 arena 缓冲；返回错误码（kErrorOk = 成功）。
ErrorCode ReadInto(core::BinaryReader& in, BinOffset& off, std::span<core::u8> dst) {
    const ErrorCode ec = in.ReadPodBlock<core::u8>(dst);
    if (ec == kErrorOk) {
        off.offset += dst.size();
    }
    return ec;
}

// 读入 arena 字符串（长度前缀已读）。
Result<std::string_view> ReadStrBody(core::BinaryReader& in, BinOffset& off, core::u64 len,
                                     core::FrameArena& arena, std::string_view what) {
    char* dst = static_cast<char*>(arena.Alloc(len > 0 ? len : 1, 16));
    if (dst == nullptr && len > 0) {
        return Fail<std::string_view>(kErrOutOfMemory,
                                      "codec DecodeBinary arena 分配失败（透传调用方 arena）");
    }
    const ErrorCode ec =
        ReadInto(in, off, std::span<core::u8>{reinterpret_cast<core::u8*>(dst),
                                              static_cast<size_t>(len)});
    if (ec != kErrorOk) {
        return Fail<std::string_view>(ec, std::format("codec DecodeBinary {}（截断/损坏注入）", what));
    }
    return core::MakeOk(std::string_view(dst, static_cast<size_t>(len)));
}

Result<TreeNode> ReadBinNode(core::BinaryReader& in, core::FrameArena& arena, BinOffset& off,
                             core::u32 depth) {
    if (depth >= kMaxParseDepth) {
        return Fail<TreeNode>(kErrInvalidParam,
                              "codec DecodeBinary 嵌套深度超限（解析栈上限，显式失败）");
    }
    auto name_len = ReadLen16(in, off);
    if (name_len.IsErr()) {
        return Propagate<TreeNode>(name_len);
    }
    auto name = ReadStrBody(in, off, name_len.value, arena, "节点名读取越界");
    if (name.IsErr()) {
        return Propagate<TreeNode>(name);
    }
    TreeNode node{};
    node.name = name.value;

    auto kv_count = ReadLen16(in, off);
    if (kv_count.IsErr()) {
        return Propagate<TreeNode>(kv_count);
    }
    core::Vector<NodeBlock> blocks{core::MemTag::Temp, 0};
    for (core::u16 i = 0; i < kv_count.value; ++i) {
        auto bname_len = ReadLen16(in, off);
        if (bname_len.IsErr()) {
            return Propagate<TreeNode>(bname_len);
        }
        auto bname = ReadStrBody(in, off, bname_len.value, arena, "键值块名读取越界");
        if (bname.IsErr()) {
            return Propagate<TreeNode>(bname);
        }
        auto ecount = ReadLen16(in, off);
        if (ecount.IsErr()) {
            return Propagate<TreeNode>(ecount);
        }
        NodeBlock blk{};
        blk.name = bname.value;
        core::Vector<NodeKVEntry> entries{core::MemTag::Temp, 0};
        for (core::u16 j = 0; j < ecount.value; ++j) {
            auto klen = ReadLen16(in, off);
            if (klen.IsErr()) {
                return Propagate<TreeNode>(klen);
            }
            auto key = ReadStrBody(in, off, klen.value, arena, "键值块键读取越界");
            if (key.IsErr()) {
                return Propagate<TreeNode>(key);
            }
            auto vlen = ReadLen16(in, off);
            if (vlen.IsErr()) {
                return Propagate<TreeNode>(vlen);
            }
            auto val = ReadStrBody(in, off, vlen.value, arena, "键值块值读取越界");
            if (val.IsErr()) {
                return Propagate<TreeNode>(val);
            }
            if (!entries.Push(NodeKVEntry{key.value, val.value})) {
                return Fail<TreeNode>(kErrOutOfMemory, "codec DecodeBinary 临时缓冲扩容失败");
            }
        }
        auto es = ArenaSpan(entries, arena);
        if (es.IsErr()) {
            return Propagate<TreeNode>(es);
        }
        blk.entries = es.value;
        if (!blocks.Push(blk)) {
            return Fail<TreeNode>(kErrOutOfMemory, "codec DecodeBinary 临时缓冲扩容失败");
        }
    }
    auto bs = ArenaSpan(blocks, arena);
    if (bs.IsErr()) {
        return Propagate<TreeNode>(bs);
    }
    node.kv_blocks = bs.value;

    auto blob_count_r = ReadLen16(in, off);
    if (blob_count_r.IsErr()) {
        return Propagate<TreeNode>(blob_count_r);
    }
    core::Vector<NodeBlob> blobs{core::MemTag::Temp, 0};
    for (core::u16 i = 0; i < blob_count_r.value; ++i) {
        auto bname_len = ReadLen16(in, off);
        if (bname_len.IsErr()) {
            return Propagate<TreeNode>(bname_len);
        }
        auto bname = ReadStrBody(in, off, bname_len.value, arena, "字节块名读取越界");
        if (bname.IsErr()) {
            return Propagate<TreeNode>(bname);
        }
        auto pod = in.ReadScalar<core::u8>();
        if (pod.IsErr()) {
            return Propagate<TreeNode>(pod);
        }
        off.offset += 1;
        if (pod.value > 1) {
            return Fail<TreeNode>(kErrInvalidParam,
                                  "codec DecodeBinary 字节块 pod 标志非法（损坏注入）");
        }
        auto dlen = in.ReadScalar<core::u32>();
        if (dlen.IsErr()) {
            return Propagate<TreeNode>(dlen);
        }
        off.offset += 4;
        const core::u64 pad = (8 - (off.offset % 8)) % 8;
        for (core::u64 p = 0; p < pad; ++p) {
            auto pv = in.ReadScalar<core::u8>();
            if (pv.IsErr()) {
                return Propagate<TreeNode>(pv);
            }
            if (pv.value != 0) {
                return Fail<TreeNode>(kErrInvalidParam,
                                      "codec DecodeBinary 对齐违规注入（对齐填充非零，显式失败）");
            }
        }
        off.offset += pad;
        core::u8* dst = static_cast<core::u8*>(
            arena.Alloc(dlen.value > 0 ? dlen.value : 1, 16)); // Math POD 对齐 16（MEM-R08）
        if (dst == nullptr && dlen.value > 0) {
            return Fail<TreeNode>(kErrOutOfMemory,
                                  "codec DecodeBinary arena 分配失败（透传调用方 arena）");
        }
        const ErrorCode ec = ReadInto(
            in, off,
            std::span<core::u8>{dst, static_cast<size_t>(dlen.value)});
        if (ec != kErrorOk) {
            return Fail<TreeNode>(ec, "codec DecodeBinary 字节块数据读取越界（截断/损坏注入）");
        }
        NodeBlob blob{};
        blob.name = bname.value;
        blob.bytes = std::span<const core::u8>{dst, static_cast<size_t>(dlen.value)};
        blob.math_pod = pod.value == 1;
        if (!blobs.Push(blob)) {
            return Fail<TreeNode>(kErrOutOfMemory, "codec DecodeBinary 临时缓冲扩容失败");
        }
    }
    auto blobs_s = ArenaSpan(blobs, arena);
    if (blobs_s.IsErr()) {
        return Propagate<TreeNode>(blobs_s);
    }
    node.blobs = blobs_s.value;

    auto child_count = ReadLen16(in, off);
    if (child_count.IsErr()) {
        return Propagate<TreeNode>(child_count);
    }
    core::Vector<TreeNode> children{core::MemTag::Temp, 0};
    for (core::u16 i = 0; i < child_count.value; ++i) {
        auto c = ReadBinNode(in, arena, off, depth + 1);
        if (c.IsErr()) {
            return Propagate<TreeNode>(c);
        }
        if (!children.Push(c.value)) {
            return Fail<TreeNode>(kErrOutOfMemory, "codec DecodeBinary 临时缓冲扩容失败");
        }
    }
    auto child_s = ArenaSpan(children, arena);
    if (child_s.IsErr()) {
        return Propagate<TreeNode>(child_s);
    }
    node.children = child_s.value;
    return core::MakeOk(node);
}

// ---- internal：Math POD 块位精确拷贝（同名路径配对，MEM-R08）--------------------
// NodeTree 视图 const 限定仅为只读 Encode 语义；dst 内存归调用方 arena（本质可写），
// 位精确覆写为其契约用途——此处受控 const_cast，无堆指针逃逸（§3）。
Result<void> CopyPodNode(const TreeNode& s, TreeNode& d) {
    if (s.name != d.name) {
        return Fail<void>(kErrInvalidParam,
                          "codec CopyMathPodBlocks 节点路径不齐（同名逐层配对要求，位精确）");
    }
    if (s.children.size() != d.children.size()) {
        return Fail<void>(kErrInvalidParam, "codec CopyMathPodBlocks 子树结构不一致（配对要求）");
    }
    for (const NodeBlob& sb : s.blobs) {
        if (!sb.math_pod) {
            continue; // 非 Math POD 块不动
        }
        NodeBlob* db = nullptr;
        for (const NodeBlob& ob : d.blobs) {
            if (ob.name == sb.name) {
                db = &const_cast<NodeBlob&>(ob);
                break;
            }
        }
        if (db == nullptr) {
            return Fail<void>(
                kErrInvalidParam,
                std::format("codec CopyMathPodBlocks dst 缺同名 Math POD 块 \"{}\"（节点 \"{}\"）",
                            sb.name, s.name));
        }
        if (db->bytes.size() != sb.bytes.size()) {
            return Fail<void>(kErrInvalidParam,
                              "codec CopyMathPodBlocks Math POD 块字节数不等（位精确要求布局一致）");
        }
        if (!sb.bytes.empty()) {
            std::memcpy(const_cast<core::u8*>(db->bytes.data()), sb.bytes.data(),
                        static_cast<size_t>(sb.bytes.size()));
        }
    }
    for (size_t i = 0; i < s.children.size(); ++i) {
        auto r = CopyPodNode(s.children[i], const_cast<TreeNode&>(d.children[i]));
        if (r.IsErr()) {
            return r;
        }
    }
    return core::MakeOk();
}

} // namespace

// ---- §2/§3 TextWriter（[Game]；缓冲经 Vector 绑定引擎 allocator，MEM-R01）-------
TextWriter::TextWriter(core::MemTag tag, core::u64 initial_capacity) noexcept
    : buf_(tag, initial_capacity) {}

bool TextWriter::Append(std::string_view text) {
    for (const char c : text) {
        if (!buf_.Push(c)) {
            return false; // 扩容失败：已写内容完好（事务性 §5）
        }
    }
    return true;
}

bool TextWriter::AppendChar(char c) {
    return buf_.Push(c);
}

std::string_view TextWriter::View() const noexcept {
    // Vector::Data() 无 const 限定（containers 叶契约）；此处只读消费，
    // const_cast 不构成写通道（当次调用语义，API-R01）。
    return std::string_view(const_cast<core::Vector<char>&>(buf_).Data(),
                            static_cast<size_t>(buf_.Size()));
}

// ---- §2/§3 TextReader（[Game]；零拷贝绑定，不持所有权）--------------------------
TextReader::TextReader(std::string_view text) noexcept : text_(text) {}

char TextReader::Peek() const noexcept {
    return cursor_ < text_.size() ? text_[static_cast<size_t>(cursor_)] : '\0';
}

void TextReader::Advance() noexcept {
    if (cursor_ < text_.size()) {
        const char c = text_[static_cast<size_t>(cursor_)];
        ++cursor_;
        if (c == '\n') {
            ++line_;
            col_ = 1;
        } else {
            ++col_;
        }
    }
}

bool TextReader::Exhausted() const noexcept {
    return cursor_ >= text_.size();
}

core::u32 TextReader::Line() const noexcept {
    return line_;
}

core::u32 TextReader::Col() const noexcept {
    return col_;
}

// ---- §2 对外 API：文本编解码 -----------------------------------------------------
Result<void> EncodeText(const NodeTree& tree, TextWriter& out) {
    return WriteTextNode(tree.root, out, 0);
}

Result<NodeTree> DecodeText(TextReader& in, core::FrameArena& arena) {
    StrScratch scratch{core::MemTag::Temp, 0}; // 单一临时缓冲跨全解析复用（近零分配）
    auto root = ParseNode(in, arena, scratch, 0);
    if (root.IsErr()) {
        return Propagate<NodeTree>(root);
    }
    SkipWs(in);
    if (!in.Exhausted()) {
        return ParseErr<NodeTree>(in, "根节点后存在尾随内容（严格 parser：显式失败）");
    }
    return core::MakeOk(NodeTree{root.value, &arena});
}

// ---- §2 对外 API：二进制编解码 ---------------------------------------------------
Result<void> EncodeBinary(const NodeTree& tree, core::BinaryWriter& out) {
    auto h = WriteSchemaVersionHeader(out, SchemaVersionFields{});
    if (h.IsErr()) {
        return PropagateVoid(h);
    }
    BinOffset off{4}; // 版本头 {u16, u16} = 4B
    return WriteBinNode(tree.root, out, off, 0);
}

Result<NodeTree> DecodeBinary(core::BinaryReader& in, core::FrameArena& arena) {
    // 解码时序（§4）：ReadSchemaVersionHeader（仅字段读出）→ 结构解析。
    auto h = ReadSchemaVersionHeader(in);
    if (h.IsErr()) {
        return Propagate<NodeTree>(h);
    }
    BinOffset off{4};
    auto root = ReadBinNode(in, arena, off, 0);
    if (root.IsErr()) {
        return Propagate<NodeTree>(root);
    }
    if (in.Remaining() != 0) {
        return Fail<NodeTree>(kErrInvalidParam,
                              "codec DecodeBinary 根节点后存在尾随字节（截断/损坏注入，显式失败）");
    }
    return core::MakeOk(NodeTree{root.value, &arena});
}

// ---- §2 对外 API：Guid 文本引用（ASSET-R01）--------------------------------------
Result<void> EncodeGuidRef(Guid guid, TextWriter& out) {
    constexpr char kDigits[] = "0123456789abcdef";
    char buf[36];
    core::u32 p = 0;
    for (int i = 15; i >= 0; --i) {
        buf[p++] = kDigits[(guid.hi >> (i * 4)) & 0xF];
        if (p == 8 || p == 13 || p == 18 || p == 23) {
            buf[p++] = '-';
        }
    }
    for (int i = 15; i >= 0; --i) {
        buf[p++] = kDigits[(guid.lo >> (i * 4)) & 0xF];
        if (p == 13 || p == 18 || p == 23) {
            buf[p++] = '-';
        }
    }
    if (!out.Append(std::string_view{buf, 36})) {
        return Fail<void>(kErrOutOfMemory, "codec EncodeGuidRef 写出失败（透传写出端扩容失败）");
    }
    return core::MakeOk();
}

Result<Guid> DecodeGuidRef(std::string_view text) {
    // 规范形式：8-4-4-4-8 十六进制 + 连字符（36 字符）；编码恒小写，解码接受大小写。
    if (text.empty()) {
        return Fail<Guid>(kErrInvalidParam, "codec DecodeGuidRef 空输入（不产出空 Guid，显式失败）");
    }
    if (text.size() != 36) {
        return Fail<Guid>(kErrInvalidParam,
                          "codec DecodeGuidRef 长度非法（规范形式 = 36 字符）");
    }
    Guid g{};
    for (size_t i = 0; i < 36; ++i) {
        const char c = text[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') {
                return Fail<Guid>(kErrInvalidParam,
                                  "codec DecodeGuidRef 连字符位置非法（规范形式 8-4-4-4-8）");
            }
            continue;
        }
        const int v = HexVal(c);
        if (v < 0) {
            return Fail<Guid>(kErrInvalidParam, "codec DecodeGuidRef 非法十六进制字符");
        }
        if (i < 18) {
            g.hi = (g.hi << 4) | static_cast<core::u64>(v);
        } else {
            g.lo = (g.lo << 4) | static_cast<core::u64>(v);
        }
    }
    return core::MakeOk(g);
}

// ---- §2 对外 API：Math POD 块拷贝（MEM-R08 位精确）-------------------------------
Result<void> CopyMathPodBlocks(const NodeTree& src, NodeTree& dst) {
    return CopyPodNode(src.root, dst.root);
}

// ---- §2 对外 API：版本头字段原语（只读写字段本身；校验/迁移决策归 S-5b）----------
Result<SchemaVersionFields> ReadSchemaVersionHeader(core::BinaryReader& in) {
    auto r = in.ReadVersionedHeader();
    if (r.IsErr()) {
        return Propagate<SchemaVersionFields>(r); // 字段读取失败透传 Core 段错误码
    }
    return core::MakeOk(SchemaVersionFields{r.value.schemaId, r.value.version});
}

Result<void> WriteSchemaVersionHeader(core::BinaryWriter& out, SchemaVersionFields fields) {
    if (!out.WriteVersionedHeader(fields.schema_id, fields.version)) {
        return Fail<void>(kErrOutOfMemory,
                          "codec WriteSchemaVersionHeader 写出失败（透传写出端扩容失败）");
    }
    return core::MakeOk();
}

} // namespace engine::scene
