// =============================================================================
// Scene/codec 叶子实现：S-5a 双格式纯编解码器（include/scene/codec.hpp 契约实现）
// 详设：docs/scene/codec_detailed_design.md v1.1（冻结落卷 2026-11-29）。
// 全部 [Game]；无全局态；解析/构建产物一律承载于调用方 arena（§3 禁本叶堆内存
// 外借）；解析期仅单一 Temp 临时缓冲复用（近零分配，MEM-R05）；错误码复用 Core
// 通用段 0x0001（详设 §2 零私增）；S-5a-ARB-1=A 严格 parser / ARB-2=B 无
// checksum / ARB-3=A 固定 little-endian。
// 文本格式（缩进 JSON 超集，2 空格逐层缩进；键值均为字符串，最小转义 \\ 与 \"；
// "pod" 为裸 0/1；严格拒绝：尾随逗号/注释/未加引号键/结构级未知键/重复键）：
//   版本头对象（独立顶层对象，恰两键）：{"schema_id": "<十进制>", "version": "<十进制>"}
//   节点对象：
//   { "name": "<节点名>",                             —— 节点 = 实体占位
//     "kv": [ { "name": "<块名>", "<k>": "<v>", ... },  —— 键值块 = 组件占位，
//             ... ],                                     字段级未知键值原样透传（§5）
//     "blob": [ { "name": "<块名>", "pod": 0|1, "data": "<hex>" }, ... ],
//     "children": [ { ... }, ... ] }                   —— 字节块/子树递归
//   节点级 u64 键值（SetU64 构建通道）承载于匿名键值块（块名 ""）十进制文本。
// 二进制格式（固定 LE；字节块数据段按流绝对偏移（含 4B 版本头）8B 对齐，填充恒
// 0x00；解码校验填充非零/位翻转/截断/字段非法一律显式失败；嵌套上限 kMaxParseDepth）：
//   {u16 schemaId, u16 version}（调用方经 WriteSchemaVersionHeader 写出）后接：
//   节点递归：u16 nameLen, name; u16 kvCount, {u16 kLen,k,u16 vLen,v}*;
//             u16 blobCount, {u16 nameLen,name, u8 podFlag, u32 dataLen, [pad8], data}*;
//             u16 childCount, 子节点*
// 消费组合口径（§4）：编码 = WriteSchemaVersionHeader → Encode*；解码 =
// ReadSchemaVersionHeader → Decode*（DecodeText 对流首版本头对象自动跳过；
// DecodeBinary 严格要求版本头已被调用方消费）。
// =============================================================================

#include "scene/codec.hpp"

#include <charconv>
#include <cstring>
#include <format>
#include <string_view>

namespace engine::scene {
namespace {

constexpr core::ErrorCode kErrInvalidParam = 0x0001'0002; // 结构损坏/解析失败/格式非法
constexpr core::ErrorCode kErrOutOfMemory = 0x0001'0001;  // arena/写出端分配失败透传

template <typename T>
[[nodiscard]] core::Result<T> Fail(core::ErrorCode code, std::string_view what) {
    return core::MakeErr<T>(code, what); // Log 输出（API-R04 错误不静默）
}
template <typename T>
[[nodiscard]] core::Result<T> PErr(const TextReader& in, std::string_view what) {
    return Fail<T>(kErrInvalidParam,
                   std::format("codec DecodeText @{}:{} {}", in.Line(), in.Col(), what));
}
template <typename T, typename U>
[[nodiscard]] core::Result<T> Prop(const core::Result<U>& r) { // 静默透传（错误已记录，不重复记日志）
    return core::Result<T>{r.error, T{}};
}
template <typename U>
[[nodiscard]] core::Result<void> PropV(const core::Result<U>& r) {
    return core::Result<void>{r.error};
}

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

int HexVal(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

// 解析期单一临时字符串缓冲（Clear 保留缓冲，非逐串堆分配，MEM-R05）。
using StrScratch = core::Vector<char>;

// arena 字符串拷贝（对齐契约 16，陷阱清单 #4；n==0 占位 1 字节——arena.Alloc(0)
// 返回 nullptr 契约）。
char* ArenaStrCopy(core::FrameArena& arena, std::string_view s) {
    char* dst = static_cast<char*>(arena.Alloc(s.size() > 0 ? s.size() : 1, 16));
    if (dst == nullptr && !s.empty()) {
        return nullptr;
    }
    if (!s.empty()) {
        std::memcpy(dst, s.data(), s.size());
    }
    return dst;
}

// 解析字符串字面量 → 临时缓冲（即用即弃；版本头对象无 arena 驻留需求共用）。
core::Result<std::string_view> ParseStringRaw(TextReader& in, StrScratch& sc) {
    if (in.Peek() != '"') {
        return PErr<std::string_view>(in, "期望字符串字面量");
    }
    in.Advance();
    sc.Clear();
    for (;;) {
        if (in.Exhausted()) {
            return PErr<std::string_view>(in, "字符串未闭合");
        }
        const char c = in.Peek();
        in.Advance();
        if (c == '"') {
            break;
        }
        if (c == '\\') {
            if (in.Exhausted()) {
                return PErr<std::string_view>(in, "字符串未闭合（悬挂转义）");
            }
            const char e = in.Peek();
            in.Advance();
            if (e != '"' && e != '\\') {
                return PErr<std::string_view>(in, "非法转义（严格 parser：仅支持 \\\" 与 \\\\）");
            }
            if (!sc.Push(e)) {
                return Fail<std::string_view>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
            }
        } else if (!sc.Push(c)) {
            return Fail<std::string_view>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
        }
    }
    return core::MakeOk(std::string_view(sc.Data(), static_cast<size_t>(sc.Size())));
}

// 解析字符串 → arena 拷贝（全部字符串归 arena，§3）。
core::Result<std::string_view> ParseString(TextReader& in, core::FrameArena& arena, StrScratch& sc) {
    auto raw = ParseStringRaw(in, sc);
    if (raw.IsErr()) {
        return raw;
    }
    char* dst = ArenaStrCopy(arena, raw.value);
    if (dst == nullptr && !raw.value.empty()) {
        return Fail<std::string_view>(kErrOutOfMemory, "codec DecodeText arena 分配失败（透传调用方 arena）");
    }
    return core::MakeOk(std::string_view(dst, raw.value.size()));
}

// 严格十进制无符号文本解析（FindU64/文本版本头共用；溢出/非法字符 = false）。
bool ParseU64Text(std::string_view s, core::u64* out) {
    if (s.empty()) {
        return false;
    }
    core::u64 v = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') {
            return false;
        }
        const core::u64 d = static_cast<core::u64>(c - '0');
        if (v > (static_cast<core::u64>(-1) - d) / 10) {
            return false;
        }
        v = v * 10 + d;
    }
    if (out != nullptr) {
        *out = v;
    }
    return true;
}

// 临时数组 → arena 连续数组（值视图，§3 指针约束）。
template <typename T>
core::Result<std::span<const T>> ArenaSpan(core::Vector<T>& src, core::FrameArena& arena) {
    const core::u64 n = src.Size();
    if (n == 0) {
        return core::MakeOk(std::span<const T>{});
    }
    void* dst = arena.Alloc(n * sizeof(T), 16);
    if (dst == nullptr) {
        return Fail<std::span<const T>>(kErrOutOfMemory, "codec DecodeText arena 分配失败（透传调用方 arena）");
    }
    std::memcpy(dst, src.Data(), static_cast<size_t>(n * sizeof(T)));
    return core::MakeOk(std::span<const T>{static_cast<const T*>(dst), static_cast<size_t>(n)});
}

// 临时指针数组 → arena 连续数组（子节点指针视图）。
core::Result<std::span<TreeNode* const>> ArenaPtrSpan(core::Vector<TreeNode*>& src, core::FrameArena& arena) {
    const core::u64 n = src.Size();
    if (n == 0) {
        return core::MakeOk(std::span<TreeNode* const>{});
    }
    void* dst = arena.Alloc(n * sizeof(TreeNode*), 16);
    if (dst == nullptr) {
        return Fail<std::span<TreeNode* const>>(kErrOutOfMemory, "codec DecodeText arena 分配失败（透传调用方 arena）");
    }
    std::memcpy(dst, src.Data(), static_cast<size_t>(n * sizeof(TreeNode*)));
    return core::MakeOk(std::span<TreeNode* const>{static_cast<TreeNode**>(dst), static_cast<size_t>(n)});
}

// arena 节点分配（零初始化 + 名称 arena 拷贝；构建通道宿主由调用方回填）。
TreeNode* AllocNode(core::FrameArena& arena, std::string_view name) {
    TreeNode* n = static_cast<TreeNode*>(arena.Alloc(sizeof(TreeNode), 16));
    if (n == nullptr) {
        return nullptr;
    }
    *n = TreeNode{};
    char* nm = ArenaStrCopy(arena, name);
    if (nm == nullptr && !name.empty()) {
        return nullptr;
    }
    n->name = std::string_view(nm, name.size());
    return n;
}

// ---- 严格对象/数组遍历器（统一逗号规则/尾随逗号拒绝/闭合判定）-------------------
struct ObjScan {
    bool first = true;
};
// Ok(true)=取得键值对（键存 *key，':' 已消费，值游标就绪）；Ok(false)=对象闭合。
core::Result<bool> NextKey(ObjScan& os, TextReader& in, core::FrameArena& arena, StrScratch& sc,
                     std::string_view* key) {
    SkipWs(in);
    if (in.Exhausted()) {
        return PErr<bool>(in, "对象未闭合");
    }
    if (in.Peek() == '}') {
        // 闭合无条件放行：正常闭合（已消费 ≥1 键值对后回到循环顶）与空对象 {} 均合法；
        // 尾随逗号的严格拒绝由下方逗号分支覆盖（',' 消费后再遇 '}' = 显式失败）。
        // （测试闸门缺陷修正：原 !first 检查为逻辑反转——把正常闭合误判为尾随逗号。）
        in.Advance();
        return core::MakeOk(false);
    }
    if (!os.first) {
        if (in.Peek() != ',') {
            return PErr<bool>(in, "期望 ',' 分隔（严格 parser）");
        }
        in.Advance();
        SkipWs(in);
        if (in.Peek() == '}') {
            return PErr<bool>(in, "尾随逗号（严格 parser：超集外全拒）");
        }
    }
    os.first = false;
    auto k = ParseString(in, arena, sc);
    if (k.IsErr()) {
        return Prop<bool>(k);
    }
    SkipWs(in);
    if (in.Peek() != ':') {
        return PErr<bool>(in, "期望 ':'");
    }
    in.Advance();
    SkipWs(in);
    *key = k.value;
    return core::MakeOk(true);
}

struct ArrScan {
    bool first = true;
};
// Ok(true)=进入下一元素；Ok(false)=数组闭合（']' 已消费）。
core::Result<bool> NextItem(ArrScan& as, TextReader& in) {
    SkipWs(in);
    if (in.Exhausted()) {
        return PErr<bool>(in, "数组未闭合");
    }
    if (in.Peek() == ']') {
        // 闭合无条件放行（与 NextKey 同纪律：尾随逗号由逗号分支拒绝）。
        in.Advance();
        return core::MakeOk(false);
    }
    if (!as.first) {
        if (in.Peek() != ',') {
            return PErr<bool>(in, "期望 ',' 分隔（严格 parser）");
        }
        in.Advance();
        SkipWs(in);
        if (in.Peek() == ']') {
            return PErr<bool>(in, "尾随逗号（严格 parser：超集外全拒）");
        }
    }
    as.first = false;
    return core::MakeOk(true);
}

core::Result<NodeBlock> ParseKvBlock(TextReader& in, core::FrameArena& arena, StrScratch& sc) {
    if (in.Peek() != '{') {
        return PErr<NodeBlock>(in, "期望键值块对象 '{'");
    }
    in.Advance();
    NodeBlock blk{};
    bool has_name = false;
    core::Vector<NodeKVEntry> entries{core::MemTag::Temp, 0};
    ObjScan os{};
    std::string_view key;
    for (;;) {
        auto more = NextKey(os, in, arena, sc, &key);
        if (more.IsErr()) {
            return Prop<NodeBlock>(more);
        }
        if (!more.value) {
            break;
        }
        if (!has_name) {
            if (key != "name") {
                return PErr<NodeBlock>(in, "键值块首个键必须为 \"name\"（严格 parser）");
            }
            has_name = true;
            auto v = ParseString(in, arena, sc);
            if (v.IsErr()) {
                return Prop<NodeBlock>(v);
            }
            blk.name = v.value;
        } else { // 字段级键值：原样透传（未知键不丢弃，§5 字段只增原则承载侧）
            for (core::u64 i = 0; i < entries.Size(); ++i) {
                if (entries.Data()[i].key == key) {
                    return PErr<NodeBlock>(in, "键值块内重复键（严格 parser）");
                }
            }
            auto v = ParseString(in, arena, sc);
            if (v.IsErr()) {
                return Prop<NodeBlock>(v);
            }
            if (!entries.Push(NodeKVEntry{key, v.value})) {
                return Fail<NodeBlock>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
            }
        }
    }
    auto es = ArenaSpan(entries, arena);
    if (es.IsErr()) {
        return Prop<NodeBlock>(es);
    }
    blk.entries = es.value;
    return core::MakeOk(blk);
}

core::Result<NodeBlob> ParseBlob(TextReader& in, core::FrameArena& arena, StrScratch& sc) {
    if (in.Peek() != '{') {
        return PErr<NodeBlob>(in, "期望字节块对象 '{'");
    }
    in.Advance();
    NodeBlob blob{};
    bool has[3] = {false, false, false}; // name/pod/data
    core::Vector<core::u8> data{core::MemTag::Temp, 0};
    ObjScan os{};
    std::string_view key;
    for (;;) {
        auto more = NextKey(os, in, arena, sc, &key);
        if (more.IsErr()) {
            return Prop<NodeBlob>(more);
        }
        if (!more.value) {
            break;
        }
        if (key == "name") {
            if (has[0]) {
                return PErr<NodeBlob>(in, "字节块重复键 \"name\"（严格 parser）");
            }
            has[0] = true;
            auto v = ParseString(in, arena, sc);
            if (v.IsErr()) {
                return Prop<NodeBlob>(v);
            }
            blob.name = v.value;
        } else if (key == "pod") {
            if (has[1]) {
                return PErr<NodeBlob>(in, "字节块重复键 \"pod\"（严格 parser）");
            }
            has[1] = true;
            if (in.Peek() != '0' && in.Peek() != '1') {
                return PErr<NodeBlob>(in, "\"pod\" 取值须为裸 0/1（严格 parser）");
            }
            blob.math_pod = in.Peek() == '1';
            in.Advance();
        } else if (key == "data") {
            if (has[2]) {
                return PErr<NodeBlob>(in, "字节块重复键 \"data\"（严格 parser）");
            }
            has[2] = true;
            auto v = ParseString(in, arena, sc);
            if (v.IsErr()) {
                return Prop<NodeBlob>(v);
            }
            if ((v.value.size() & core::u64{1}) != 0) {
                return PErr<NodeBlob>(in, "hex 长度须为偶数");
            }
            for (core::u64 i = 0; i + 1 < v.value.size(); i += 2) {
                const int hi = HexVal(v.value[static_cast<size_t>(i)]);
                const int lo = HexVal(v.value[static_cast<size_t>(i + 1)]);
                if (hi < 0 || lo < 0) {
                    return PErr<NodeBlob>(in, "非法十六进制字符");
                }
                if (!data.Push(static_cast<core::u8>((hi << 4) | lo))) {
                    return Fail<NodeBlob>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
                }
            }
        } else {
            return PErr<NodeBlob>(
                in, std::format("字节块未知键 \"{}\"（严格 parser：仅 name/pod/data）", key));
        }
    }
    if (!has[0] || !has[1] || !has[2]) {
        return PErr<NodeBlob>(in, "字节块缺失必需键（name/pod/data）");
    }
    const core::u64 n = data.Size();
    core::u8* dst = static_cast<core::u8*>(arena.Alloc(n > 0 ? n : 1, 16)); // Math POD 对齐 16（MEM-R08）
    if (dst == nullptr && n > 0) {
        return Fail<NodeBlob>(kErrOutOfMemory, "codec DecodeText arena 分配失败（透传调用方 arena）");
    }
    if (n > 0) {
        std::memcpy(dst, data.Data(), static_cast<size_t>(n));
    }
    blob.bytes = std::span<const core::u8>{dst, static_cast<size_t>(n)};
    return core::MakeOk(blob);
}

// 节点解析（is_header 出参：顶层对象仅含 schema_id/version 两键 = 文本版本头）。
core::Result<TreeNode*> ParseNode(TextReader& in, core::FrameArena& arena, StrScratch& sc,
                            core::u32 depth, bool top_level, bool* is_header) {
    if (depth > kMaxParseDepth) { // root 免档（codec #1 主会话接手）：深度按实体嵌套计——文档树深上限 = kMaxParseDepth+1，实体嵌套预算 = kMaxParseDepth（详设 §6 :194 主语=实体嵌套）
        return PErr<TreeNode*>(in, "嵌套深度超限（解析栈上限 = kMaxParseDepth，显式失败）");
    }
    SkipWs(in);
    if (in.Peek() != '{') {
        return PErr<TreeNode*>(in, "期望节点对象 '{'");
    }
    in.Advance();
    TreeNode* node = AllocNode(arena, {});
    if (node == nullptr) {
        return Fail<TreeNode*>(kErrOutOfMemory, "codec DecodeText arena 分配失败（透传调用方 arena）");
    }
    bool seen[6] = {false, false, false, false, false, false}; // name/kv/blob/children/schema_id/version
    core::Vector<NodeBlock> blocks{core::MemTag::Temp, 0};
    core::Vector<NodeBlob> blobs{core::MemTag::Temp, 0};
    core::Vector<TreeNode*> children{core::MemTag::Temp, 0};
    ObjScan os{};
    std::string_view key;
    for (;;) {
        auto more = NextKey(os, in, arena, sc, &key);
        if (more.IsErr()) {
            return Prop<TreeNode*>(more);
        }
        if (!more.value) {
            break;
        }
        int idx = -1;
        if (key == "name") {
            idx = 0;
        } else if (key == "kv") {
            idx = 1;
        } else if (key == "blob") {
            idx = 2;
        } else if (key == "children") {
            idx = 3;
        } else if (top_level && (key == "schema_id" || key == "version")) {
            idx = key == "schema_id" ? 4 : 5; // 版本头键仅顶层对象合法（严格 parser）
        }
        if (idx < 0) { // 结构级未知键显式失败；字段级未知键置 kv 块透传
            return PErr<TreeNode*>(
                in, std::format("结构级未知键 \"{}\"（严格 parser：节点键 name/kv/blob/children{}）",
                                key, top_level ? "；顶层版本头键 schema_id/version" : ""));
        }
        if (seen[idx]) {
            return PErr<TreeNode*>(in, "节点重复键（严格 parser）");
        }
        seen[idx] = true;
        if (idx == 0) {
            auto v = ParseString(in, arena, sc);
            if (v.IsErr()) {
                return Prop<TreeNode*>(v);
            }
            node->name = v.value;
            continue;
        }
        if (idx == 4 || idx == 5) { // 版本头字段值：十进制文本（合法性归调用方判定侧）
            auto v = ParseString(in, arena, sc);
            if (v.IsErr()) {
                return Prop<TreeNode*>(v);
            }
            continue;
        }
        if (in.Peek() != '[') {
            return PErr<TreeNode*>(in, "期望数组 '['");
        }
        in.Advance();
        ArrScan as{};
        for (;;) {
            auto item = NextItem(as, in);
            if (item.IsErr()) {
                return Prop<TreeNode*>(item);
            }
            if (!item.value) {
                break;
            }
            if (idx == 1) {
                auto b = ParseKvBlock(in, arena, sc);
                if (b.IsErr() || !blocks.Push(b.value)) {
                    return b.IsErr() ? Prop<TreeNode*>(b)
                                     : Fail<TreeNode*>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
                }
            } else if (idx == 2) {
                auto b = ParseBlob(in, arena, sc);
                if (b.IsErr() || !blobs.Push(b.value)) {
                    return b.IsErr() ? Prop<TreeNode*>(b)
                                     : Fail<TreeNode*>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
                }
            } else {
                auto c = ParseNode(in, arena, sc, depth + 1, false, nullptr);
                if (c.IsErr() || !children.Push(c.value)) {
                    return c.IsErr() ? Prop<TreeNode*>(c)
                                     : Fail<TreeNode*>(kErrOutOfMemory, "codec DecodeText 临时缓冲扩容失败");
                }
            }
        }
    }
    if ((seen[4] || seen[5]) && !(seen[4] && seen[5] && !seen[0] && !seen[1] && !seen[2] && !seen[3])) {
        return PErr<TreeNode*>(in,
                               "版本头对象非法（须恰含 schema_id/version 两键，不得混入节点键）");
    }
    if (is_header != nullptr) {
        *is_header = seen[4] && seen[5];
    }
    auto bs = ArenaSpan(blocks, arena);
    if (bs.IsErr()) {
        return Prop<TreeNode*>(bs);
    }
    node->kv_blocks = bs.value;
    auto blobs_s = ArenaSpan(blobs, arena);
    if (blobs_s.IsErr()) {
        return Prop<TreeNode*>(blobs_s);
    }
    node->blobs = blobs_s.value;
    auto cs = ArenaPtrSpan(children, arena);
    if (cs.IsErr()) {
        return Prop<TreeNode*>(cs);
    }
    node->children = cs.value;
    return core::MakeOk(node);
}

// ---- 文本写出原语（缩进 = 2 空格逐层递进；写出失败统一 OOM 透传）----------------
bool WJsonStr(TextWriter& out, std::string_view s) {
    if (!out.AppendChar('"')) {
        return false;
    }
    for (const char c : s) {
        if ((c == '"' || c == '\\') && !out.AppendChar('\\')) {
            return false;
        }
        if (!out.AppendChar(c)) {
            return false;
        }
    }
    return out.AppendChar('"');
}

bool WIndent(TextWriter& out, core::u32 spaces) {
    for (core::u32 i = 0; i < spaces; ++i) {
        if (!out.AppendChar(' ')) {
            return false;
        }
    }
    return true;
}

core::Result<void> WFail() {
    return Fail<void>(kErrOutOfMemory, "codec EncodeText 写出失败（透传写出端扩容失败）");
}

core::Result<void> WriteTextNode(const TreeNode* node, TextWriter& out, core::u32 depth) {
    if (depth > kMaxParseDepth) { // root 免档（codec #1 主会话接手）：深度按实体嵌套计——文档树深上限 = kMaxParseDepth+1，实体嵌套预算 = kMaxParseDepth（详设 §6 :194 主语=实体嵌套）
        return Fail<void>(kErrInvalidParam, "codec EncodeText 嵌套深度超限（与解析上限对称）");
    }
    const core::u32 base = depth * 2;
    if (!WIndent(out, base) || !out.Append("{\n") || !WIndent(out, base + 2) ||
        !out.Append("\"name\": ") || !WJsonStr(out, node->name)) {
        return WFail();
    }
    if (!node->kv_blocks.empty()) {
        if (!out.Append(",\n") || !WIndent(out, base + 2) || !out.Append("\"kv\": [")) {
            return WFail();
        }
        for (size_t i = 0; i < node->kv_blocks.size(); ++i) {
            const NodeBlock& b = node->kv_blocks[i];
            if (i != 0 && !out.AppendChar(',')) {
                return WFail();
            }
            if (!out.Append("\n") || !WIndent(out, base + 4) || !out.Append("{\n") ||
                !WIndent(out, base + 6) || !out.Append("\"name\": ") || !WJsonStr(out, b.name)) {
                return WFail();
            }
            for (const NodeKVEntry& e : b.entries) {
                if (!out.Append(",\n") || !WIndent(out, base + 6) || !WJsonStr(out, e.key) ||
                    !out.Append(": ") || !WJsonStr(out, e.value)) {
                    return WFail();
                }
            }
            if (!out.Append("\n") || !WIndent(out, base + 4) || !out.Append("}")) {
                return WFail();
            }
        }
        if (!out.Append("\n") || !WIndent(out, base + 2) || !out.Append("]")) {
            return WFail();
        }
    }
    if (!node->blobs.empty()) {
        if (!out.Append(",\n") || !WIndent(out, base + 2) || !out.Append("\"blob\": [")) {
            return WFail();
        }
        constexpr char kDigits[] = "0123456789abcdef";
        for (size_t i = 0; i < node->blobs.size(); ++i) {
            const NodeBlob& b = node->blobs[i];
            if (i != 0 && !out.AppendChar(',')) {
                return WFail();
            }
            if (!out.Append("\n") || !WIndent(out, base + 4) || !out.Append("{\n") ||
                !WIndent(out, base + 6) || !out.Append("\"name\": ") || !WJsonStr(out, b.name) ||
                !out.Append(",\n") || !WIndent(out, base + 6) || !out.Append("\"pod\": ") ||
                !out.AppendChar(b.math_pod ? '1' : '0') || !out.Append(",\n") ||
                !WIndent(out, base + 6) || !out.Append("\"data\": \"")) {
                return WFail();
            }
            for (const core::u8 byte : b.bytes) {
                if (!out.AppendChar(kDigits[byte >> 4]) || !out.AppendChar(kDigits[byte & 0x0F])) {
                    return WFail();
                }
            }
            if (!out.Append("\"\n") || !WIndent(out, base + 4) || !out.Append("}")) {
                return WFail();
            }
        }
        if (!out.Append("\n") || !WIndent(out, base + 2) || !out.Append("]")) {
            return WFail();
        }
    }
    if (!node->children.empty()) {
        if (!out.Append(",\n") || !WIndent(out, base + 2) || !out.Append("\"children\": [")) {
            return WFail();
        }
        for (size_t i = 0; i < node->children.size(); ++i) {
            if ((i != 0 && !out.AppendChar(',')) || !out.Append("\n")) {
                return WFail();
            }
            auto c = WriteTextNode(node->children[i], out, depth + 1);
            if (c.IsErr()) {
                return PropV(c);
            }
        }
        if (!out.Append("\n") || !WIndent(out, base + 2) || !out.Append("]")) {
            return WFail();
        }
    }
    if (!out.Append("\n") || !WIndent(out, base) || !out.Append("}")) {
        return WFail();
    }
    return core::MakeOk();
}

// ---- 二进制写出（BinOffset = 流绝对偏移账本，含 4B 版本头对齐基准）--------------
struct BinOffset {
    core::u64 offset = 0;
};

core::Result<void> BWFail() {
    return Fail<void>(kErrOutOfMemory, "codec EncodeBinary 写出失败（透传写出端扩容失败）");
}

bool WLen16(core::BinaryWriter& out, BinOffset& off, core::u16 v) {
    if (!out.WriteScalar(v)) {
        return false;
    }
    off.offset += 2;
    return true;
}

bool WStr16(core::BinaryWriter& out, BinOffset& off, std::string_view s) {
    if (s.size() > 0xFFFF) {
        return false; // 超长由调用方预检显式失败，此处兜底拒绝写出
    }
    if (!WLen16(out, off, static_cast<core::u16>(s.size()))) {
        return false;
    }
    const auto bytes = std::span<const core::u8>{reinterpret_cast<const core::u8*>(s.data()), s.size()};
    if (!bytes.empty() && !out.WritePodBlock<core::u8>(bytes)) {
        return false;
    }
    off.offset += bytes.size();
    return true;
}

bool WPad8(core::BinaryWriter& out, BinOffset& off) {
    const core::u64 pad = (8 - (off.offset % 8)) % 8;
    for (core::u64 i = 0; i < pad; ++i) {
        if (!out.WriteScalar<core::u8>(0)) {
            return false;
        }
    }
    off.offset += pad;
    return true;
}

core::Result<void> WriteBinNode(const TreeNode* node, core::BinaryWriter& out, BinOffset& off, core::u32 depth) {
    if (depth > kMaxParseDepth) { // root 免档（codec #1 主会话接手）：深度按实体嵌套计——文档树深上限 = kMaxParseDepth+1，实体嵌套预算 = kMaxParseDepth（详设 §6 :194 主语=实体嵌套）
        return Fail<void>(kErrInvalidParam, "codec EncodeBinary 嵌套深度超限（与解析上限对称）");
    }
    // 长度域预检（u16 长度前缀格式约束：超长显式失败而非 OOM 误报）。
    if (node->name.size() > 0xFFFF || node->kv_blocks.size() > 0xFFFF ||
        node->blobs.size() > 0xFFFF || node->children.size() > 0xFFFF) {
        return Fail<void>(kErrInvalidParam, "codec EncodeBinary 名称长度/计数超 u16 域");
    }
    for (const NodeBlock& b : node->kv_blocks) {
        if (b.name.size() > 0xFFFF || b.entries.size() > 0xFFFF) {
            return Fail<void>(kErrInvalidParam, "codec EncodeBinary 键值块名长度/条目计数超 u16 域");
        }
        for (const NodeKVEntry& e : b.entries) {
            if (e.key.size() > 0xFFFF || e.value.size() > 0xFFFF) {
                return Fail<void>(kErrInvalidParam, "codec EncodeBinary 键/值长度超 u16 域");
            }
        }
    }
    for (const NodeBlob& b : node->blobs) {
        if (b.name.size() > 0xFFFF) {
            return Fail<void>(kErrInvalidParam, "codec EncodeBinary 字节块名长度超 u16 域");
        }
    }
    if (!WStr16(out, off, node->name)) {
        return BWFail();
    }
    if (!WLen16(out, off, static_cast<core::u16>(node->kv_blocks.size()))) {
        return BWFail();
    }
    for (const NodeBlock& b : node->kv_blocks) {
        if (!WStr16(out, off, b.name) ||
            !WLen16(out, off, static_cast<core::u16>(b.entries.size()))) {
            return BWFail();
        }
        for (const NodeKVEntry& e : b.entries) {
            if (!WStr16(out, off, e.key) || !WStr16(out, off, e.value)) {
                return BWFail();
            }
        }
    }
    if (!WLen16(out, off, static_cast<core::u16>(node->blobs.size()))) {
        return BWFail();
    }
    for (const NodeBlob& b : node->blobs) {
        if (!WStr16(out, off, b.name) || !out.WriteScalar<core::u8>(b.math_pod ? 1 : 0) ||
            !out.WriteScalar<core::u32>(static_cast<core::u32>(b.bytes.size()))) {
            return BWFail();
        }
        off.offset += 5; // podFlag u8 + dataLen u32（须先记账，WPad8 依当前绝对偏移计算）
        if (!WPad8(out, off)) {
            return BWFail();
        }
        const auto bytes = b.bytes;
        if (!bytes.empty() && !out.WritePodBlock<core::u8>(bytes)) {
            return BWFail();
        }
        off.offset += bytes.size();
    }
    if (!WLen16(out, off, static_cast<core::u16>(node->children.size()))) {
        return BWFail();
    }
    for (const TreeNode* c : node->children) {
        auto r = WriteBinNode(c, out, off, depth + 1);
        if (r.IsErr()) {
            return PropV(r);
        }
    }
    return core::MakeOk();
}

// ---- 二进制读取（失败即中止，事务性游标由 Reader 承载；错误码经 ec 汇聚）--------
// RStr：读 u16 长度前缀 + 定长体 → arena 字符串。
std::string_view RStr(core::BinaryReader& in, BinOffset& off, core::FrameArena& arena, core::ErrorCode& ec) {
    ec = core::kErrorOk;
    auto len = in.ReadScalar<core::u16>();
    if (len.IsErr()) {
        ec = len.error;
        return {};
    }
    off.offset += 2;
    char* buf = static_cast<char*>(arena.Alloc(len.value > 0 ? len.value : 1, 16));
    if (buf == nullptr && len.value > 0) {
        ec = kErrOutOfMemory;
        return {};
    }
    ec = in.ReadPodBlock<core::u8>(
        std::span<core::u8>{reinterpret_cast<core::u8*>(buf), static_cast<size_t>(len.value)});
    if (ec != core::kErrorOk) {
        return {};
    }
    off.offset += len.value;
    return std::string_view(buf, static_cast<size_t>(len.value));
}

template <typename T>
T RS(core::BinaryReader& in, BinOffset& off, core::ErrorCode& ec) {
    auto r = in.ReadScalar<T>();
    if (r.IsErr()) {
        ec = r.error;
        return T{};
    }
    off.offset += sizeof(T);
    return r.value;
}

core::Result<TreeNode*> ReadBinNode(core::BinaryReader& in, core::FrameArena& arena, BinOffset& off, core::u32 depth) {
    if (depth > kMaxParseDepth) { // root 免档（codec #1 主会话接手）：深度按实体嵌套计——文档树深上限 = kMaxParseDepth+1，实体嵌套预算 = kMaxParseDepth（详设 §6 :194 主语=实体嵌套）
        return Fail<TreeNode*>(kErrInvalidParam, "codec DecodeBinary 嵌套深度超限（解析栈上限，显式失败）");
    }
    core::ErrorCode ec = core::kErrorOk;
    auto name = RStr(in, off, arena, ec);
    if (ec != core::kErrorOk) {
        return Fail<TreeNode*>(ec, "codec DecodeBinary 节点名读取失败（截断/损坏注入，arena 耗尽透传）");
    }
    TreeNode* node = AllocNode(arena, name);
    if (node == nullptr) {
        return Fail<TreeNode*>(kErrOutOfMemory, "codec DecodeBinary arena 分配失败（透传调用方 arena）");
    }

    const core::u16 kv_count = RS<core::u16>(in, off, ec);
    core::Vector<NodeBlock> blocks{core::MemTag::Temp, 0};
    for (core::u16 i = 0; ec == core::kErrorOk && i < kv_count; ++i) {
        NodeBlock blk{};
        blk.name = RStr(in, off, arena, ec);
        const core::u16 ecount = ec == core::kErrorOk ? RS<core::u16>(in, off, ec) : 0;
        core::Vector<NodeKVEntry> entries{core::MemTag::Temp, 0};
        for (core::u16 j = 0; ec == core::kErrorOk && j < ecount; ++j) {
            const auto k = RStr(in, off, arena, ec);
            const auto v = ec == core::kErrorOk ? RStr(in, off, arena, ec) : std::string_view{};
            if (ec == core::kErrorOk && !entries.Push(NodeKVEntry{k, v})) {
                ec = kErrOutOfMemory;
            }
        }
        if (ec != core::kErrorOk) {
            return Fail<TreeNode*>(ec, "codec DecodeBinary 键值块读取失败（截断/损坏注入，arena 耗尽透传）");
        }
        auto es = ArenaSpan(entries, arena);
        if (es.IsErr()) {
            return Prop<TreeNode*>(es);
        }
        blk.entries = es.value;
        if (!blocks.Push(blk)) {
            return Fail<TreeNode*>(kErrOutOfMemory, "codec DecodeBinary 临时缓冲扩容失败");
        }
    }
    if (ec != core::kErrorOk) {
        return Fail<TreeNode*>(ec, "codec DecodeBinary 键值块计数读取失败（截断/损坏注入）");
    }
    auto bs = ArenaSpan(blocks, arena);
    if (bs.IsErr()) {
        return Prop<TreeNode*>(bs);
    }
    node->kv_blocks = bs.value;

    const core::u16 blob_count = RS<core::u16>(in, off, ec);
    core::Vector<NodeBlob> blobs{core::MemTag::Temp, 0};
    for (core::u16 i = 0; ec == core::kErrorOk && i < blob_count; ++i) {
        NodeBlob blob{};
        blob.name = RStr(in, off, arena, ec);
        const core::u8 pod = ec == core::kErrorOk ? RS<core::u8>(in, off, ec) : 0;
        if (ec == core::kErrorOk && pod > 1) {
            return Fail<TreeNode*>(kErrInvalidParam, "codec DecodeBinary 字节块 pod 标志非法（损坏注入）");
        }
        blob.math_pod = pod == 1;
        const core::u32 dlen = ec == core::kErrorOk ? RS<core::u32>(in, off, ec) : 0;
        for (core::u64 p = (8 - (off.offset % 8)) % 8; ec == core::kErrorOk && p > 0; --p) {
            if (RS<core::u8>(in, off, ec) != 0) {
                return Fail<TreeNode*>(kErrInvalidParam,
                                       "codec DecodeBinary 对齐违规注入（对齐填充非零，显式失败）");
            }
        }
        core::u8* dst = ec == core::kErrorOk
                            ? static_cast<core::u8*>(arena.Alloc(dlen > 0 ? dlen : 1, 16))
                            : nullptr;
        if (dst == nullptr && dlen > 0) {
            ec = kErrOutOfMemory;
        }
        if (ec == core::kErrorOk &&
            in.ReadPodBlock<core::u8>(std::span<core::u8>{dst, static_cast<size_t>(dlen)}) != core::kErrorOk) {
            ec = kErrInvalidParam;
        }
        if (ec == core::kErrorOk) {
            off.offset += dlen;
            blob.bytes = std::span<const core::u8>{dst, static_cast<size_t>(dlen)};
            if (!blobs.Push(blob)) {
                ec = kErrOutOfMemory;
            }
        }
        if (ec != core::kErrorOk) {
            return Fail<TreeNode*>(ec, "codec DecodeBinary 字节块读取失败（截断/损坏/对齐注入，arena 耗尽透传）");
        }
    }
    auto blobs_s = ArenaSpan(blobs, arena);
    if (blobs_s.IsErr()) {
        return Prop<TreeNode*>(blobs_s);
    }
    node->blobs = blobs_s.value;
    if (ec != core::kErrorOk) { // blob_count 读取失败在此收口（子节点段不再消费已失效游标）
        return Fail<TreeNode*>(ec, "codec DecodeBinary 字节块计数读取失败（截断/损坏注入）");
    }

    const core::u16 child_count = RS<core::u16>(in, off, ec);
    core::Vector<TreeNode*> children{core::MemTag::Temp, 0};
    for (core::u16 i = 0; ec == core::kErrorOk && i < child_count; ++i) {
        auto c = ReadBinNode(in, arena, off, depth + 1);
        if (c.IsErr() || !children.Push(c.value)) {
            return c.IsErr() ? Prop<TreeNode*>(c)
                             : Fail<TreeNode*>(kErrOutOfMemory, "codec DecodeBinary 临时缓冲扩容失败");
        }
    }
    if (ec != core::kErrorOk) {
        return Fail<TreeNode*>(ec, "codec DecodeBinary 子节点计数读取失败（截断/损坏注入）");
    }
    auto cs = ArenaPtrSpan(children, arena);
    if (cs.IsErr()) {
        return Prop<TreeNode*>(cs);
    }
    node->children = cs.value;
    return core::MakeOk(node);
}

// Math POD 块位精确拷贝（同名路径配对；NodeTree 视图 const 仅为只读 Encode 语义，
// dst 内存归调用方 arena 本质可写——受控 const_cast，无堆指针逃逸，§3）。
core::Result<void> CopyPodNode(const TreeNode* s, TreeNode* d) {
    if (s->name != d->name || s->children.size() != d->children.size()) {
        return Fail<void>(kErrInvalidParam,
                          "codec CopyMathPodBlocks 节点路径不齐/子树结构不一致（同名逐层配对，位精确）");
    }
    for (const NodeBlob& sb : s->blobs) {
        if (!sb.math_pod) {
            continue; // 非 Math POD 块不动
        }
        NodeBlob* db = nullptr;
        for (const NodeBlob& ob : d->blobs) {
            if (ob.name == sb.name) {
                db = &const_cast<NodeBlob&>(ob);
                break;
            }
        }
        if (db == nullptr) {
            return Fail<void>(kErrInvalidParam,
                              std::format("codec CopyMathPodBlocks dst 缺同名 Math POD 块 \"{}\"（节点 \"{}\"）",
                                          sb.name, s->name));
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
    for (size_t i = 0; i < s->children.size(); ++i) {
        // children 元素为 TreeNode* const（指针 const、节点可变）：dst 侧直接可写
        auto r = CopyPodNode(s->children[i], d->children[i]);
        if (r.IsErr()) {
            return r;
        }
    }
    return core::MakeOk();
}

// ---- 构建面增量数组（arena 倍增拷贝，无释放——frame arena 语义；摊还 O(n) 拷贝）--
template <typename T>
T* PushValArray(std::span<const T>& span, core::u32& cap, core::FrameArena& arena) {
    const core::u64 n = span.size();
    T* base;
    if (n < cap) {
        base = const_cast<T*>(span.data());
    } else {
        const core::u32 new_cap = cap == 0 ? 4 : cap * 2;
        base = static_cast<T*>(arena.Alloc(new_cap * sizeof(T), 16));
        if (base == nullptr) {
            return nullptr;
        }
        if (n > 0) {
            std::memcpy(base, span.data(), static_cast<size_t>(n * sizeof(T)));
        }
        cap = new_cap;
    }
    span = std::span<const T>{base, static_cast<size_t>(n + 1)};
    return base + n;
}

TreeNode** PushPtrArray(std::span<TreeNode* const>& span, core::u32& cap, core::FrameArena& arena) {
    const core::u64 n = span.size();
    TreeNode** base;
    if (n < cap) {
        base = const_cast<TreeNode**>(span.data());
    } else {
        const core::u32 new_cap = cap == 0 ? 4 : cap * 2;
        base = static_cast<TreeNode**>(arena.Alloc(new_cap * sizeof(TreeNode*), 16));
        if (base == nullptr) {
            return nullptr;
        }
        if (n > 0) {
            std::memcpy(base, span.data(), static_cast<size_t>(n * sizeof(TreeNode*)));
        }
        cap = new_cap;
    }
    span = std::span<TreeNode* const>{base, static_cast<size_t>(n + 1)};
    return base + n;
}

// 文本十进制写出（无堆分配；u16 域）。
bool WDec16(TextWriter& out, core::u16 v) {
    char tmp[8];
    const auto tc = std::to_chars(tmp, tmp + sizeof(tmp), v);
    return out.Append(std::string_view(tmp, static_cast<size_t>(tc.ptr - tmp)));
}

} // namespace

// ---- §3 构建面实现（[Game]；主节点指针别名稳定：子节点 arena 独立分配）----------
TreeNode* TreeNode::Create(core::FrameArena& arena, std::string_view name) {
    TreeNode* n = AllocNode(arena, name);
    if (n != nullptr) {
        n->build_arena = &arena;
    }
    return n;
}

TreeNode* TreeNode::AddChild(core::FrameArena& arena, std::string_view name) {
    if (build_arena != &arena) {
        return nullptr; // 解码产物（只读视图）或 arena 不匹配：构建面拒绝
    }
    TreeNode* child = AllocNode(arena, name);
    if (child == nullptr) {
        return nullptr;
    }
    child->build_arena = &arena;
    TreeNode** slot = PushPtrArray(children, child_cap, arena);
    if (slot == nullptr) {
        return nullptr;
    }
    *slot = child;
    return child;
}

bool TreeNode::SetU64(std::string_view key, core::u64 value) {
    if (build_arena == nullptr) {
        return false;
    }
    core::FrameArena& arena = *build_arena;
    NodeBlock* anon = nullptr;
    for (const NodeBlock& b : kv_blocks) {
        if (b.name.empty()) {
            anon = const_cast<NodeBlock*>(&b);
            break;
        }
    }
    if (anon == nullptr) {
        anon = PushValArray(kv_blocks, block_cap, arena);
        if (anon == nullptr) {
            return false;
        }
        *anon = NodeBlock{};
    }
    char tmp[24];
    const auto tc = std::to_chars(tmp, tmp + sizeof(tmp), value); // 十进制文本（无堆分配）
    char* vcopy = ArenaStrCopy(arena, std::string_view(tmp, static_cast<size_t>(tc.ptr - tmp)));
    if (vcopy == nullptr) {
        return false;
    }
    const std::string_view val{vcopy, static_cast<size_t>(tc.ptr - tmp)};
    char* kcopy = ArenaStrCopy(arena, key);
    if (kcopy == nullptr && !key.empty()) {
        return false;
    }
    const std::string_view key_view{kcopy, key.size()};
    for (core::u64 i = 0; i < anon->entries.size(); ++i) { // upsert：同键覆盖
        if (anon->entries[i].key == key_view) {
            const_cast<NodeKVEntry&>(anon->entries[i]).value = val;
            return true;
        }
    }
    NodeKVEntry* slot = PushValArray(anon->entries, anon->entries_cap, arena);
    if (slot == nullptr) {
        return false;
    }
    *slot = NodeKVEntry{key_view, val};
    return true;
}

bool TreeNode::SetBlock(std::string_view name, const void* data, core::u64 size, bool math_pod) {
    if (build_arena == nullptr || (data == nullptr && size > 0)) {
        return false;
    }
    core::FrameArena& arena = *build_arena;
    for (const NodeBlob& b : blobs) { // 同名 upsert：换新缓冲（旧缓冲 arena 承载，Reset 回收）
        if (b.name == name) {
            core::u8* copy = static_cast<core::u8*>(arena.Alloc(size > 0 ? size : 1, 16));
            if (copy == nullptr && size > 0) {
                return false;
            }
            if (size > 0) {
                std::memcpy(copy, data, static_cast<size_t>(size));
            }
            NodeBlob* mb = const_cast<NodeBlob*>(&b);
            mb->bytes = std::span<const core::u8>{copy, static_cast<size_t>(size)};
            mb->math_pod = math_pod;
            return true;
        }
    }
    char* ncopy = ArenaStrCopy(arena, name);
    if (ncopy == nullptr && !name.empty()) {
        return false;
    }
    core::u8* copy = static_cast<core::u8*>(arena.Alloc(size > 0 ? size : 1, 16));
    if (copy == nullptr && size > 0) {
        return false;
    }
    if (size > 0) {
        std::memcpy(copy, data, static_cast<size_t>(size));
    }
    NodeBlob* slot = PushValArray(blobs, blob_cap, arena);
    if (slot == nullptr) {
        return false;
    }
    *slot = NodeBlob{std::string_view(ncopy, name.size()),
                     std::span<const core::u8>{copy, static_cast<size_t>(size)}, math_pod};
    return true;
}

const TreeNode* TreeNode::Child(core::u32 index) const noexcept {
    return index < children.size() ? children[index] : nullptr;
}

bool TreeNode::FindU64(std::string_view key, core::u64* out) const {
    for (const NodeBlock& b : kv_blocks) {
        if (!b.name.empty()) {
            continue; // 仅匿名键值块承载节点级 u64（SetU64 通道）
        }
        for (const NodeKVEntry& e : b.entries) {
            if (e.key != key) {
                continue;
            }
            return ParseU64Text(e.value, out);
        }
    }
    return false;
}

const void* TreeNode::FindBlock(std::string_view name, core::u64* out_size) const {
    for (const NodeBlob& b : blobs) {
        if (b.name == name) {
            if (out_size != nullptr) {
                *out_size = b.bytes.size();
            }
            return b.bytes.data();
        }
    }
    return nullptr;
}

// ---- §2/§3 TextWriter（缓冲经 Vector 绑定引擎 allocator，MEM-R01）---------------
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
    // Vector::Data() 无 const 限定（containers 叶契约）；只读消费，不构成写通道（API-R01）。
    return std::string_view(const_cast<core::Vector<char>&>(buf_).Data(),
                            static_cast<size_t>(buf_.Size()));
}

// ---- §2/§3 TextReader（零拷贝绑定，不持所有权；行列定位）------------------------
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
core::Result<void> EncodeText(const NodeTree& tree, TextWriter& out) {
    if (tree.root == nullptr) {
        return Fail<void>(kErrInvalidParam, "codec EncodeText 根节点为空（显式失败）");
    }
    return WriteTextNode(tree.root, out, 0);
}

core::Result<NodeTree> DecodeText(TextReader& in, core::FrameArena& arena) {
    StrScratch sc{core::MemTag::Temp, 0}; // 单一临时缓冲跨全解析复用（近零分配）
    bool is_header = false;
    auto first = ParseNode(in, arena, sc, 0, true, &is_header);
    if (first.IsErr()) {
        return Prop<NodeTree>(first);
    }
    const TreeNode* root = first.value;
    if (is_header) { // 流首完整版本头对象自界定自动跳过（§4 组合口径）
        SkipWs(in);
        auto node = ParseNode(in, arena, sc, 0, false, nullptr);
        if (node.IsErr()) {
            return Prop<NodeTree>(node);
        }
        root = node.value;
    }
    SkipWs(in);
    if (!in.Exhausted()) {
        return PErr<NodeTree>(in, "根节点后存在尾随内容（严格 parser：显式失败）");
    }
    return core::MakeOk(NodeTree{root, &arena});
}

// ---- §2 对外 API：二进制编解码（版本头由调用方组合，见契约头口径）----------------
core::Result<void> EncodeBinary(const NodeTree& tree, core::BinaryWriter& out) {
    if (tree.root == nullptr) {
        return Fail<void>(kErrInvalidParam, "codec EncodeBinary 根节点为空（显式失败）");
    }
    BinOffset off{4}; // 前置条件：4B 版本头已由调用方写出（8B 对齐基准含版本头）
    return WriteBinNode(tree.root, out, off, 0);
}

core::Result<NodeTree> DecodeBinary(core::BinaryReader& in, core::FrameArena& arena) {
    BinOffset off{4}; // 前置条件：版本头已由调用方 ReadSchemaVersionHeader 消费
    auto root = ReadBinNode(in, arena, off, 0);
    if (root.IsErr()) {
        return Prop<NodeTree>(root);
    }
    if (in.Remaining() != 0) {
        return Fail<NodeTree>(kErrInvalidParam,
                              "codec DecodeBinary 根节点后存在尾随字节（截断/损坏注入，显式失败）");
    }
    return core::MakeOk(NodeTree{root.value, &arena});
}

// ---- §2 对外 API：Guid 文本引用（ASSET-R01）--------------------------------------
// 规范形式：8-4-4-4-12 十六进制 + 连字符（36 字符）；编码恒小写，解码接受大小写。
core::Result<void> EncodeGuidRef(Guid guid, TextWriter& out) {
    constexpr char kDigits[] = "0123456789abcdef";
    char buf[36];
    core::u32 p = 0;
    const core::u64 words[2] = {guid.hi, guid.lo}; // 8-4-4-4-8 分段跨 hi/lo 联合 nibble 流
    for (int w = 0; w < 2; ++w) {
        for (int i = 15; i >= 0; --i) {
            buf[p++] = kDigits[(words[w] >> (i * 4)) & 0xF];
            if (p == 8 || p == 13 || p == 18 || p == 23) {
                buf[p++] = '-';
            }
        }
    }
    if (!out.Append(std::string_view{buf, 36})) {
        return Fail<void>(kErrOutOfMemory, "codec EncodeGuidRef 写出失败（透传写出端扩容失败）");
    }
    return core::MakeOk();
}

core::Result<Guid> DecodeGuidRef(std::string_view text) {
    if (text.empty()) {
        return Fail<Guid>(kErrInvalidParam, "codec DecodeGuidRef 空输入（不产出空 Guid，显式失败）");
    }
    if (text.size() != 36) {
        return Fail<Guid>(kErrInvalidParam, "codec DecodeGuidRef 长度非法（规范形式 = 36 字符）");
    }
    Guid g{};
    for (size_t i = 0; i < 36; ++i) {
        const char c = text[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') {
                return Fail<Guid>(kErrInvalidParam,
                                  "codec DecodeGuidRef 连字符位置非法（规范形式 8-4-4-4-12）");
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
core::Result<void> CopyMathPodBlocks(const NodeTree& src, NodeTree& dst) {
    if (src.root == nullptr || dst.root == nullptr) {
        return Fail<void>(kErrInvalidParam, "codec CopyMathPodBlocks 根节点为空（显式失败）");
    }
    // NodeTree.root 仅为 const 视图限定；dst 内存归调用方 arena 本质可写（§3）。
    return CopyPodNode(src.root, const_cast<TreeNode*>(dst.root));
}

// ---- §2 对外 API：版本头字段原语（只读写字段本身；校验/迁移决策归 S-5b 判定侧）----
core::Result<SchemaVersionFields> ReadSchemaVersionHeader(core::BinaryReader& in) {
    auto r = in.ReadVersionedHeader();
    if (r.IsErr()) {
        return Prop<SchemaVersionFields>(r); // 字段读取失败透传 Core 段错误码
    }
    return core::MakeOk(SchemaVersionFields{r.value.schemaId, r.value.version});
}

core::Result<void> WriteSchemaVersionHeader(core::BinaryWriter& out, SchemaVersionFields fields) {
    if (!out.WriteVersionedHeader(fields.schema_id, fields.version)) {
        return Fail<void>(kErrOutOfMemory, "codec WriteSchemaVersionHeader 写出失败（透传写出端扩容失败）");
    }
    return core::MakeOk();
}

// 文本重载：独立版本头对象 {"schema_id": "<dec>", "version": "<dec>"}（恰两键严格）。
core::Result<void> WriteSchemaVersionHeader(TextWriter& out, SchemaVersionFields fields) {
    if (!out.Append("{\"schema_id\": \"") || !WDec16(out, fields.schema_id) ||
        !out.Append("\", \"version\": \"") || !WDec16(out, fields.version) || !out.Append("\"}")) {
        return Fail<void>(kErrOutOfMemory, "codec WriteSchemaVersionHeader 写出失败（透传写出端扩容失败）");
    }
    return core::MakeOk();
}

core::Result<SchemaVersionFields> ReadSchemaVersionHeader(TextReader& in) {
    SkipWs(in);
    if (in.Peek() != '{') {
        return PErr<SchemaVersionFields>(in, "版本头对象须以 '{' 起始");
    }
    in.Advance();
    StrScratch sc{core::MemTag::Temp, 0}; // 版本头键/值即用即弃，无 arena 驻留需求
    bool has_s = false;
    bool has_v = false;
    core::u64 s = 0;
    core::u64 v = 0;
    bool first = true;
    for (;;) {
        SkipWs(in);
        if (in.Exhausted()) {
            return PErr<SchemaVersionFields>(in, "版本头对象未闭合");
        }
        if (in.Peek() == '}') {
            // 闭合无条件放行（与 NextKey 同纪律）；空对象 {} 闭合后由
            // "缺失必需键" 检查显式失败（版本头须恰含 schema_id/version 两键）。
            in.Advance();
            break;
        }
        if (!first) {
            if (in.Peek() != ',') {
                return PErr<SchemaVersionFields>(in, "期望 ',' 分隔（严格 parser）");
            }
            in.Advance();
            SkipWs(in);
            if (in.Peek() == '}') {
                return PErr<SchemaVersionFields>(in, "尾随逗号（严格 parser：超集外全拒）");
            }
        }
        first = false;
        auto k = ParseStringRaw(in, sc);
        if (k.IsErr()) {
            return Prop<SchemaVersionFields>(k);
        }
        SkipWs(in);
        if (in.Peek() != ':') {
            return PErr<SchemaVersionFields>(in, "期望 ':'");
        }
        in.Advance();
        SkipWs(in);
        // 生命周期纪律：ParseStringRaw 返回的视图指向 sc 缓冲，下一次 ParseStringRaw
        // 会 Clear+覆写——键名判定/去重/未知键报错必须全部先行于 value 解析
        // （测试闸门缺陷：值先行解析致键名视图损坏，"schema_id" 被覆写为 "3chema_id"）。
        int field = 0; // 1 = schema_id, 2 = version
        if (k.value == "schema_id") {
            if (has_s) {
                return PErr<SchemaVersionFields>(in, "版本头重复键 \"schema_id\"（严格 parser）");
            }
            has_s = true;
            field = 1;
        } else if (k.value == "version") {
            if (has_v) {
                return PErr<SchemaVersionFields>(in, "版本头重复键 \"version\"（严格 parser）");
            }
            has_v = true;
            field = 2;
        } else {
            return PErr<SchemaVersionFields>(
                in, std::format("版本头未知键 \"{}\"（严格 parser：仅 schema_id/version）", k.value));
        }
        auto val = ParseStringRaw(in, sc);
        if (val.IsErr()) {
            return Prop<SchemaVersionFields>(val);
        }
        core::u64 num = 0;
        if (!ParseU64Text(val.value, &num)) { // val 视图仅在此处消费（无后续解析覆写）
            return PErr<SchemaVersionFields>(in, "版本头字段值须为十进制 u16 文本");
        }
        if (field == 1) {
            s = num;
        } else {
            v = num;
        }
    }
    if (!has_s || !has_v) {
        return PErr<SchemaVersionFields>(in, "版本头缺失必需键（schema_id/version）");
    }
    if (s > 0xFFFF || v > 0xFFFF) {
        return PErr<SchemaVersionFields>(in, "版本头字段值超 u16 域");
    }
    return core::MakeOk(
        SchemaVersionFields{static_cast<core::u16>(s), static_cast<core::u16>(v)});
}

} // namespace engine::scene
