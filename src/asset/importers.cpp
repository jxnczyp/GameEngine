// =============================================================================
// Asset/asset·importers 叶（AS-10 导入器）：实现体
// 详设：docs/asset/importers_detailed_design.md（v1.0 冻结落卷 2026-11-29 批次 3）
// 契约面：include/asset/importers.hpp（本叶唯一定义点；签名/所有权/线程标注逐条
//         对齐详设 §2/§3，禁私增对外接口）。
// 【IM-1 缝登记】stb 解码核库形式经 src/asset/decode_internal.hpp 承载（解码核物理
//         落 src/asset/loaders/ 目录——DEP-R08 stb 唯一落点；接口缝限 src/asset/
//         内编译单元共享，即 IM-1 方案 A 现行形态；guardian 边集追加登记待批，
//         方案 B fallback）。
// 【IM-2 口径登记】tinygltf 未随库 vendored（DEP-R08 白名单含本叶目录，仓库无第三
//         方源码；IM-2 全量/裁剪权衡挂起）。v1 以叶内自足最小 glTF 2.0 解析器承载
//         （手写确定性解析：零第三方符号、零平台宏、零 locale/strtod/随机源依赖；
//         数字/字符串解析逐字节确定；\u 转义/外部 buffer URI 裁剪 = 具名诊断），
//         tinygltf 引入后经本文件内部缝替换，对外接口面不变。
// 【GUID 碰撞告警口径】"同 Guid 不同源路径名"告警（详设 §5）需跨会话 (Guid→源路径)
//         账本，与 §3"无进程级运行时状态/无跨会话缓存"禁令冲突 → 告警归 assetc
//         编排侧（本叶产出已含 guid 要素供编排层比对），本叶零进程级状态。
// 【回滚删除缺原语】.guid 固化失败的"已写格式文件回滚删除"（详设 §5）缺平台删除
//         原语（FileSystem 无 DeleteFileBlocking）→ 具名诊断上抛 + 申请 platform
//         增补删除原语（记法上报主会话，guardian 闸门）。
// 【paramBlock/clipTable 内部布局】KmatLayout.paramBlock / KanimLayout.clipTable
//         段内布局 AS-9 未登记 → v1 惯例承载（本文件常量注释为唯一口径；AS-9 演进
//         归一时字段只增不改位宽同守）——缺陷候选登记。
// 幂等红线（详设 §6 硬指标）：Debug 双跑 diff 断言（IM-3 方案 A）落 ImportGltf/
//         ImportTexture；输出零时间戳/随机源/地址渗入；零无序容器遍历（仅数组序
//         顺序遍历——定序红线，违规扫描项）；GLB 内嵌缓冲/data:base64 逐字节确定。
// 内存：全部分配 MemTag=Asset（MEM-R01；core::Vector 引擎 allocator 绑定 + MemAlloc
//         直配，零 malloc/new）。行数登记：预估 320 详设口径以 tinygltf vendored 为
//         前提；IM-2 未决 + 叶内解析承载 → 超 500 软目标，触发行数裁定登记。
// 线程：触盘面 [IO]（THR-R01，同 AS-9 读/写面口径）；纯决策面 [Any]；零共享可变态
//         （§8 并发用例——多资产并行导入由 assetc 编排，本叶实例无跨调用状态）。
// 【返修轮 2026-12-02（IM-D1~D7，tw 测试期代码行级实证，实现叶重开）】
//   D1 OfflineTextureDecide 产物头校验重写：AS-6 统一 ktex 产物布局（width@0/
//      height@4/pixelFormat@8/mipCount@12/mip0{offset@16,size@24}/像素@32）——原
//      magic@0 校验错位撤除（合法图像源恒 CorruptData 缺陷；t18 PIN 翻转）。
//   D2 ImportTexture runtimeFormat 补封 AS-9 VersionedAssetHeader（四格式同构；
//      mip 表 AS-9 整理面归 decoders.cpp 直通分支，本叶仅头封装）。
//   D3 失败路径 Result<ImportOutput> 结构化承载：Session 累积诊断 + guidMetaPath
//      （已写路径承载；t12/t14/t16 PIN 翻转）。
//   D6 BuildKanim clip 表布局对齐 KanimLayout 契约头：计数由 clipCount/reserved 承载，
//      表内记录 rel 0 起排（offset 不含布局头），clipTableLength 按实际字节数
//      （原表头双计 +8 错位撤除；t09 PIN 翻转）。
//   D4 MipChainCount 改契约公式 floor(log2(max(w,h)))+1（NPOT 链长修正）。
//   D5 裁定 a：diagnosticsTruncated 单次导入恒 0 合法（阈值服务 assetc 长会话编排，
//      §8 边界行注记消解；tw 恒 0 锚定）。
//   D7 bufferView.byteLength 声明长度 vs 缓冲区实际长度核对 + accessor 视图边界收紧
//      （写盘前全量校验闭环）。
// =============================================================================

#include "asset/importers.hpp"

#include "asset/guid.hpp"
#include "asset/persistence.hpp"
#include "core/containers.hpp"

#include "decode_internal.hpp" // IM-1 方案 A 缝（AS-6 解码核库形式；边集登记待批）

#include <cstring>

namespace engine::asset {

namespace {

constexpr core::u32 kNoIdx = 0xFFFFFFFFu;
constexpr core::u32 kMaxGltfBuffers = 4, kMaxGltfViews = 4096, kMaxGltfAccessors = 8192;
constexpr core::u32 kMaxGltfPrimitives = 4096, kMaxGltfMaterials = 4096;
constexpr core::u32 kMaxGltfAnimations = 256, kMaxGltfSamplers = 4096, kMaxGltfChannels = 8192;
constexpr core::u32 kMaxGltfDepth = 64;
constexpr core::u32 kKmeshHeaderBytes = 72, kKmatHeaderBytes = 32, kKmatEntryBytes = 48;
constexpr core::u32 kKanimHeaderBytes = 40, kKanimClipRecBytes = 40;
constexpr core::u32 kKanimSamplerRecBytes = 32, kKanimChannelRecBytes = 16;
constexpr char kGuidMetaSuffix[] = ".guid";

// ---- 会话诊断累积（详设 §3"诊断累积缓冲（会话内）"；满载截断具名标记——§8 边界用例）----
struct Session {
    ImportDiagnostic diags[kMaxImportDiagnostics] = {};
    core::u32 count = 0;
    bool truncated = false;
    void Add(core::ErrorCode code, std::string_view msg) noexcept {
        if (count >= kMaxImportDiagnostics) { truncated = true; return; }
        ImportDiagnostic& d = diags[count];
        const core::u32 n = msg.size() < sizeof(d.message) ? core::u32(msg.size()) : 191u;
        if (n > 0 && msg.data() != nullptr) { std::memcpy(d.message, msg.data(), n); }
        d.message[n] = '\0'; // 截断保留头部语义段（D-4 同族）
        d.code = code;
        d.messageSize = n;
        ++count;
    }
};

// ---- 输出缓冲顺序写（小端逐字段 memcpy——LE 主机基线，禁整体 cast，MEM-R08）----
struct Blob {
    core::OwnedBuffer buf;
    core::u64 pos = 0;
    bool Alloc(core::u64 bytes) noexcept {
        if (bytes == 0) { return true; } // 空段合法（0 索引网格/空场景极小样本，§8 边界）
        buf.data = static_cast<core::u8*>(core::MemAlloc(bytes, 16, core::MemTag::Asset));
        if (buf.data == nullptr) { return false; }
        buf.size = bytes;
        buf.tag = core::MemTag::Asset;
        pos = 0;
        std::memset(buf.data, 0, std::size_t(bytes));
        return true;
    }
    void U32(core::u32 v) noexcept { std::memcpy(buf.data + pos, &v, 4); pos += 4; }
    void U64(core::u64 v) noexcept { std::memcpy(buf.data + pos, &v, 8); pos += 8; }
    void F32(float v) noexcept { std::memcpy(buf.data + pos, &v, 4); pos += 4; }
    void Bytes(const void* p, core::u64 n) noexcept { std::memcpy(buf.data + pos, p, std::size_t(n)); pos += n; }
};

// ---- 最小 glTF JSON 解析器（手写确定性；IM-2 口径登记）------------------------
enum class JsonKind : core::u8 { Null, Bool, Num, Str, Arr, Obj };
struct JsonNode { // 索引树：Vector 扩容下指针失效 → 子孙以索引承载
    JsonKind kind = JsonKind::Null;
    core::u32 firstChild = kNoIdx, lastChild = kNoIdx, nextSibling = kNoIdx;
    std::string_view key, text; // key = Obj 成员键；text = Str 值（源切片或转义解码切片）
    double num = 0.0;
    bool flag = false;
};

struct JsonParser {
    const char* p = nullptr;
    const char* end = nullptr;
    core::Vector<JsonNode>* nodes = nullptr;
    core::Vector<char>* scratch = nullptr; // 转义解码暂存（一次性预留，指针稳定）
    bool ok = true;
    core::u32 depth = 0;

    bool PushCh(char c) { if (scratch->Push(c)) { return true; } ok = false; return false; }
    void SkipWs() noexcept { while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) { ++p; } }
    bool Take(char c) { SkipWs(); if (p < end && *p == c) { ++p; return true; } ok = false; return false; }
    core::u32 Emit(const JsonNode& n) { if (nodes->Push(n)) { return core::u32(nodes->Size() - 1); } ok = false; return kNoIdx; }
    void Link(core::u32 parent, core::u32 child) {
        JsonNode& pn = (*nodes)[parent];
        if (pn.firstChild == kNoIdx) { pn.firstChild = child; } else { (*nodes)[pn.lastChild].nextSibling = child; }
        pn.lastChild = child;
    }
    core::u32 ParseValue() {
        if (depth >= kMaxGltfDepth) { ok = false; return kNoIdx; }
        SkipWs();
        if (p >= end) { ok = false; return kNoIdx; }
        switch (*p) {
            case '{': return ParseContainer(JsonKind::Obj, '{', '}');
            case '[': return ParseContainer(JsonKind::Arr, '[', ']');
            case '"': { JsonNode n; n.kind = JsonKind::Str; n.text = ParseStringText(); return ok ? Emit(n) : kNoIdx; }
            default: return ParseLiteral();
        }
    }
    core::u32 ParseContainer(JsonKind kind, char open, char close) { // Obj/Arr 共构
        ++depth;
        JsonNode n;
        n.kind = kind;
        const core::u32 idx = Emit(n);
        if (ok && Take(open)) {
            SkipWs();
            if (p < end && *p == close) { ++p; }
            else {
                while (ok) {
                    std::string_view key;
                    if (kind == JsonKind::Obj) {
                        key = ParseStringText();
                        if (!ok || !Take(':')) { break; }
                    }
                    const core::u32 v = ParseValue();
                    if (!ok) { break; }
                    if (kind == JsonKind::Obj) { (*nodes)[v].key = key; }
                    Link(idx, v);
                    SkipWs();
                    if (p < end && *p == ',') { ++p; continue; }
                    if (p < end && *p == close) { ++p; break; }
                    ok = false;
                    break;
                }
            }
        }
        --depth;
        return ok ? idx : kNoIdx;
    }
    std::string_view ParseStringText() {
        SkipWs();
        if (p >= end || *p != '"') { ok = false; return {}; }
        ++p;
        const char* start = p;
        while (p < end && *p != '"' && *p != '\\') { ++p; }
        if (p >= end) { ok = false; return {}; }
        if (*p == '"') { const std::string_view s(start, std::size_t(p - start)); ++p; return s; }
        const core::u64 base = scratch->Size(); // 转义路径：解码入预留 scratch（容量 ≥ 源字节数）
        bool closed = false;
        while (p < end) {
            const char c = *p++;
            if (c == '"') { closed = true; break; }
            if (c != '\\') { if (!PushCh(c)) { return {}; } continue; }
            if (p >= end) { ok = false; return {}; }
            const char e = *p++;
            char out = 0;
            switch (e) { // \u 转义 v1 裁剪（IM-2 登记面；命中 = 具名诊断）
                case '"': out = '"'; break;
                case '\\': out = '\\'; break;
                case '/': out = '/'; break;
                case 'b': out = '\b'; break;
                case 'f': out = '\f'; break;
                case 'n': out = '\n'; break;
                case 'r': out = '\r'; break;
                case 't': out = '\t'; break;
                default: ok = false; return {};
            }
            if (!PushCh(out)) { return {}; }
        }
        if (!closed) { ok = false; return {}; }
        return std::string_view(scratch->Data() + base, scratch->Size() - base);
    }
    bool MatchLit(const char* lit, core::u32 n) {
        if (end - p >= std::ptrdiff_t(n) && std::memcmp(p, lit, n) == 0) { p += n; return true; }
        return false;
    }
    core::u32 ParseLiteral() { // 数字手写解析（同源逐字节确定——无 locale/strtod 依赖）
        JsonNode n;
        if (MatchLit("null", 4)) { n.kind = JsonKind::Null; return Emit(n); }
        if (MatchLit("true", 4)) { n.kind = JsonKind::Bool; n.flag = true; return Emit(n); }
        if (MatchLit("false", 5)) { n.kind = JsonKind::Bool; return Emit(n); }
        bool neg = false;
        if (p < end && *p == '-') { neg = true; ++p; }
        double v = 0.0;
        bool any = false;
        while (p < end && *p >= '0' && *p <= '9') { v = v * 10.0 + double(*p - '0'); ++p; any = true; }
        if (p < end && *p == '.') {
            ++p;
            double w = 0.1;
            while (p < end && *p >= '0' && *p <= '9') { v += double(*p - '0') * w; w *= 0.1; ++p; any = true; }
        }
        if (!any) { ok = false; return kNoIdx; }
        if (p < end && (*p == 'e' || *p == 'E')) {
            ++p;
            bool eneg = false;
            if (p < end && (*p == '+' || *p == '-')) { eneg = *p == '-'; ++p; }
            int e = 0;
            bool eany = false;
            while (p < end && *p >= '0' && *p <= '9') { e = e * 10 + (*p - '0'); ++p; eany = true; }
            if (!eany) { ok = false; return kNoIdx; }
            for (int i = 0; i < e && i < 64; ++i) { v = eneg ? v / 10.0 : v * 10.0; }
        }
        n.kind = JsonKind::Num;
        n.num = neg ? -v : v;
        return Emit(n);
    }
};

core::u32 JsonFind(core::Vector<JsonNode>& nodes, core::u32 obj, std::string_view key) {
    if (obj == kNoIdx) { return kNoIdx; }
    for (core::u32 c = nodes[obj].firstChild; c != kNoIdx; c = nodes[c].nextSibling) {
        if (nodes[c].key == key) { return c; }
    }
    return kNoIdx;
}
core::u32 JsonChildCount(core::Vector<JsonNode>& nodes, core::u32 idx) {
    core::u32 n = 0;
    for (core::u32 c = idx != kNoIdx ? nodes[idx].firstChild : kNoIdx; c != kNoIdx; c = nodes[c].nextSibling) { ++n; }
    return n;
}
bool NodeToU32(const JsonNode& n, core::u32& v) {
    if (n.kind != JsonKind::Num || n.num < 0.0 || n.num > 4294967040.0) { return false; }
    v = core::u32(n.num);
    return true;
}

// ---- glTF 数据模型（元数据定容数组 + 数据 span 借用；上限具名诊断）------------
struct GltfAccessor { core::u32 view = kNoIdx; core::u64 offset = 0; core::u32 compType = 0, comps = 0, count = 0; };
struct GltfView { core::u32 buffer = kNoIdx; core::u64 offset = 0, length = 0; };
struct GltfModel {
    core::Vector<GltfAccessor> accessors;
    core::Vector<GltfView> views;
    std::span<const core::u8> bufferData[kMaxGltfBuffers] = {};
    core::OwnedBuffer decoded[kMaxGltfBuffers]; // data:base64 解码宿主（值语义自动归还）
    core::u32 bufferCount = 0;
    GltfModel() : accessors(core::MemTag::Asset, 256), views(core::MemTag::Asset, 256) {}
};

core::u64 CompSize(core::u32 t) noexcept {
    switch (t) {
        case 5120u: case 5121u: return 1;
        case 5122u: case 5123u: return 2;
        case 5125u: case 5126u: return 4;
        default: return 0;
    }
}
core::u32 CompsForType(std::string_view t) noexcept {
    if (t == "SCALAR") { return 1; }
    if (t == "VEC2") { return 2; }
    if (t == "VEC3") { return 3; }
    if (t == "VEC4") { return 4; }
    return 0; // MAT4 等 v1 不支持（提取位具名诊断）
}

// ---- data:base64 解码（标准表 + '=' 填充截断；确定性）--------------------------
bool DecodeBase64(std::string_view in, core::OwnedBuffer& out) noexcept {
    const auto Val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') { return c - 'A'; }
        if (c >= 'a' && c <= 'z') { return c - 'a' + 26; }
        if (c >= '0' && c <= '9') { return c - '0' + 52; }
        return c == '+' ? 62 : c == '/' ? 63 : -1;
    };
    if (in.empty()) { return true; }
    out.data = static_cast<core::u8*>(core::MemAlloc(in.size() / 4 * 3 + 3, 16, core::MemTag::Asset));
    if (out.data == nullptr) { return false; }
    out.tag = core::MemTag::Asset;
    core::u64 w = 0;
    core::u32 val = 0;
    int valb = -8;
    for (char c : in) {
        if (c == '=') { break; }
        const int v = Val(c);
        if (v < 0) { out.Free(); return false; }
        val = (val << 6) | core::u32(v);
        valb += 6;
        if (valb >= 0) { out.data[w++] = core::u8((val >> valb) & 0xFF); valb -= 8; }
    }
    out.size = w;
    return true;
}

// ---- GLB 容器拆分 / .gltf 纯 JSON 回退 ----------------------------------------
bool SplitGltf(std::span<const core::u8> file, Session& s, std::span<const core::u8>& json,
               std::span<const core::u8>& bin, bool& isGlb) {
    isGlb = false;
    if (file.size() < 12 || detail::ReadU32(file.data()) != 0x46546C67u) { json = file; return true; } // .gltf
    isGlb = true;
    if (detail::ReadU32(file.data() + 4) != 2u) { s.Add(kErrorAssetCorruptData, "GLB 版本非 2（v1 仅 glTF 2.0）"); return false; }
    const core::u32 total = detail::ReadU32(file.data() + 8);
    if (total < 12u || total > file.size()) { s.Add(kErrorAssetCorruptData, "GLB 总长越界（截断/损坏）"); return false; }
    std::span<const core::u8> rest = file.subspan(12, std::size_t(total) - 12);
    while (!rest.empty()) {
        if (rest.size() < 8) { s.Add(kErrorAssetCorruptData, "GLB 块头截断"); return false; }
        const core::u32 clen = detail::ReadU32(rest.data()), ctype = detail::ReadU32(rest.data() + 4);
        if (clen < 8u || clen > rest.size()) { s.Add(kErrorAssetCorruptData, "GLB 块长越界"); return false; }
        const std::span<const core::u8> payload = rest.subspan(8, std::size_t(clen) - 8);
        if (ctype == 0x4E4F534Au && json.empty()) { json = payload; } // "JSON"
        else if (ctype == 0x004E4942u && bin.empty()) { bin = payload; } // "BIN\0"
        rest = rest.subspan(std::size_t(clen));
    }
    if (json.empty()) { s.Add(kErrorAssetCorruptData, "GLB 缺 JSON 块"); return false; }
    return true;
}

// ---- glTF 元数据提取（buffers/bufferViews/accessors；写盘前全量校验，零半成品 §5）----
bool ExtractBuffers(core::Vector<JsonNode>& nodes, core::u32 root, bool isGlb,
                    std::span<const core::u8> bin, GltfModel& m, Session& s) {
    const core::u32 arr = JsonFind(nodes, root, "buffers");
    if (JsonChildCount(nodes, arr) > kMaxGltfBuffers) { s.Add(kErrorAssetInvalidParam, "glTF buffers 超上限（v1 ≤ 4）"); return false; }
    for (core::u32 ci = arr != kNoIdx ? nodes[arr].firstChild : kNoIdx; ci != kNoIdx; ci = nodes[ci].nextSibling) {
        const core::u32 bi = m.bufferCount;
        const core::u32 uriIdx = JsonFind(nodes, ci, "uri");
        if (uriIdx != kNoIdx && nodes[uriIdx].kind == JsonKind::Str) {
            const std::string_view uri = nodes[uriIdx].text;
            const std::size_t b64 = uri.find(";base64,");
            if (uri.substr(0, 5) != "data:" || b64 == std::string_view::npos) {
                s.Add(kErrorAssetInvalidParam, "glTF 外部 buffer URI 不支持（v1：GLB 内嵌 / data:base64）");
                return false;
            }
            if (!DecodeBase64(uri.substr(b64 + 8), m.decoded[bi])) {
                s.Add(kErrorAssetCorruptData, "glTF buffer data:base64 解码失败");
                return false;
            }
            m.bufferData[bi] = {m.decoded[bi].data, std::size_t(m.decoded[bi].size)};
        } else if (uriIdx == kNoIdx && isGlb && bi == 0 && !bin.empty()) {
            m.bufferData[bi] = bin; // GLB 内嵌二进制块（借用调用期源缓冲）
        } else {
            s.Add(kErrorAssetCorruptData, "glTF buffer 无可用数据（缺 uri/内嵌块）");
            return false;
        }
        ++m.bufferCount;
    }
    return true;
}

bool ExtractViews(core::Vector<JsonNode>& nodes, core::u32 root, GltfModel& m, Session& s) {
    const core::u32 arr = JsonFind(nodes, root, "bufferViews");
    const core::u32 count = JsonChildCount(nodes, arr);
    if (count > kMaxGltfViews) { s.Add(kErrorAssetInvalidParam, "glTF bufferViews 超上限"); return false; }
    if (!m.views.Reserve(count)) { s.Add(kErrorAssetOutOfMemory, "bufferViews 元数据预留失败"); return false; }
    for (core::u32 ci = arr != kNoIdx ? nodes[arr].firstChild : kNoIdx; ci != kNoIdx; ci = nodes[ci].nextSibling) {
        GltfView v;
        core::u32 len32 = 0, off32 = 0;
        const core::u32 bufIdx = JsonFind(nodes, ci, "buffer"), lenIdx = JsonFind(nodes, ci, "byteLength");
        const core::u32 offIdx = JsonFind(nodes, ci, "byteOffset");
        if (bufIdx == kNoIdx || !NodeToU32(nodes[bufIdx], v.buffer) || lenIdx == kNoIdx ||
            !NodeToU32(nodes[lenIdx], len32) || (offIdx != kNoIdx && !NodeToU32(nodes[offIdx], off32))) {
            s.Add(kErrorAssetCorruptData, "bufferView 字段非法（buffer/byteOffset/byteLength）");
            return false;
        }
        v.length = len32;
        v.offset = off32;
        // D7：bufferView 声明长度 vs 缓冲区实际长度核对（写盘前全量校验闭环）
        if (v.buffer >= m.bufferCount || v.length > m.bufferData[v.buffer].size()) {
            s.Add(kErrorAssetCorruptData, "bufferView 声明越界（buffer 索引无效 / byteLength > 缓冲区实际长度）");
            return false;
        }
        if (!m.views.Push(v)) { s.Add(kErrorAssetOutOfMemory, "bufferViews 元数据累积失败"); return false; }
    }
    return true;
}

bool ExtractAccessors(core::Vector<JsonNode>& nodes, core::u32 root, GltfModel& m, Session& s) {
    const core::u32 arr = JsonFind(nodes, root, "accessors");
    const core::u32 count = JsonChildCount(nodes, arr);
    if (count > kMaxGltfAccessors) { s.Add(kErrorAssetInvalidParam, "glTF accessors 超上限"); return false; }
    if (!m.accessors.Reserve(count)) { s.Add(kErrorAssetOutOfMemory, "accessors 元数据预留失败"); return false; }
    for (core::u32 ci = arr != kNoIdx ? nodes[arr].firstChild : kNoIdx; ci != kNoIdx; ci = nodes[ci].nextSibling) {
        GltfAccessor a;
        core::u32 off32 = 0;
        const core::u32 viewIdx = JsonFind(nodes, ci, "bufferView"), ctIdx = JsonFind(nodes, ci, "componentType");
        const core::u32 cntIdx = JsonFind(nodes, ci, "count"), typeIdx = JsonFind(nodes, ci, "type");
        const core::u32 offIdx = JsonFind(nodes, ci, "byteOffset");
        if (viewIdx == kNoIdx || !NodeToU32(nodes[viewIdx], a.view) || ctIdx == kNoIdx ||
            !NodeToU32(nodes[ctIdx], a.compType) || cntIdx == kNoIdx || !NodeToU32(nodes[cntIdx], a.count) ||
            typeIdx == kNoIdx || nodes[typeIdx].kind != JsonKind::Str ||
            (offIdx != kNoIdx && !NodeToU32(nodes[offIdx], off32))) {
            s.Add(kErrorAssetCorruptData, "accessor 字段非法（bufferView/componentType/count/type/byteOffset）");
            return false;
        }
        a.offset = off32;
        a.comps = CompsForType(nodes[typeIdx].text);
        if (a.comps == 0) { s.Add(kErrorAssetInvalidParam, "accessor type 不支持（v1：SCALAR/VEC2/VEC3/VEC4）"); return false; }
        if (!m.accessors.Push(a)) { s.Add(kErrorAssetOutOfMemory, "accessors 元数据累积失败"); return false; }
    }
    return true;
}

// accessor 数据面解析（bufferView/buffer 边界全量校验——写盘前校验）
bool ResolveAccessor(GltfModel& m, core::u32 idx, Session& s, std::span<const core::u8>& out) {
    if (idx >= m.accessors.Size()) { s.Add(kErrorAssetCorruptData, "accessor 索引越界"); return false; }
    const GltfAccessor a = m.accessors[idx];
    if (a.view >= m.views.Size()) { s.Add(kErrorAssetCorruptData, "accessor bufferView 索引越界"); return false; }
    const GltfView v = m.views[a.view];
    if (v.buffer >= m.bufferCount) { s.Add(kErrorAssetCorruptData, "bufferView buffer 索引越界"); return false; }
    const core::u64 elem = CompSize(a.compType) * a.comps;
    if (elem == 0 || a.count == 0) { s.Add(kErrorAssetCorruptData, "accessor 组件/计数非法"); return false; }
    const std::span<const core::u8> src = m.bufferData[v.buffer];
    const core::u64 total = elem * a.count;
    // D7 收紧：accessor 数据面以 bufferView 声明长度为第一边界，缓冲区实际长度兜底
    if (a.offset + total > v.length || v.offset + a.offset + total > src.size()) {
        s.Add(kErrorAssetCorruptData, "accessor 数据越界（bufferView 声明长度 / 缓冲区边界）");
        return false;
    }
    out = src.subspan(std::size_t(v.offset + a.offset), std::size_t(total));
    return true;
}

// ---- .kmesh 转换（顶点流 = POSITION float32×3，stride 12；索引流 = uint32）------
struct PrimPlan { core::u32 posAcc = kNoIdx, idxAcc = kNoIdx, vertexCount = 0; bool indexed = false; };

bool BuildKmesh(core::Vector<JsonNode>& nodes, core::u32 root, GltfModel& m, Session& s, core::OwnedBuffer& out) {
    const core::u32 meshes = JsonFind(nodes, root, "meshes");
    if (meshes == kNoIdx) { s.Add(kErrorAssetCorruptData, "glTF 无 meshes（Kmesh 目标）"); return false; }
    core::Vector<PrimPlan> prims(core::MemTag::Asset, 64);
    core::u64 vertexTotal = 0, indexTotal = 0;
    for (core::u32 mi = nodes[meshes].firstChild; mi != kNoIdx; mi = nodes[mi].nextSibling) { // 第一遍：全量校验+计数
        const core::u32 primArr = JsonFind(nodes, mi, "primitives");
        for (core::u32 pi = primArr != kNoIdx ? nodes[primArr].firstChild : kNoIdx; pi != kNoIdx; pi = nodes[pi].nextSibling) {
            if (prims.Size() >= kMaxGltfPrimitives) { s.Add(kErrorAssetInvalidParam, "glTF primitives 超上限"); return false; }
            PrimPlan plan;
            const core::u32 pos = JsonFind(nodes, JsonFind(nodes, pi, "attributes"), "POSITION");
            const core::u32 ind = JsonFind(nodes, pi, "indices");
            if (pos == kNoIdx || !NodeToU32(nodes[pos], plan.posAcc) || plan.posAcc >= m.accessors.Size()) {
                s.Add(kErrorAssetCorruptData, "primitive 缺 POSITION / accessor 索引越界（Kmesh 必需）");
                return false;
            }
            const GltfAccessor pa = m.accessors[plan.posAcc];
            if (pa.comps != 3 || pa.compType != 5126u) { s.Add(kErrorAssetCorruptData, "POSITION 非 VEC3 float32"); return false; }
            if (pa.count == 0) { s.Add(kErrorAssetCorruptData, "POSITION count 为 0（glTF 规范 count ≥ 1）"); return false; }
            plan.vertexCount = pa.count;
            if (ind != kNoIdx && NodeToU32(nodes[ind], plan.idxAcc)) {
                if (plan.idxAcc >= m.accessors.Size()) { s.Add(kErrorAssetCorruptData, "indices accessor 索引越界"); return false; }
                const GltfAccessor ia = m.accessors[plan.idxAcc];
                if (ia.comps != 1 || (ia.compType != 5123u && ia.compType != 5125u)) {
                    s.Add(kErrorAssetCorruptData, "indices 非 uint16/uint32 SCALAR");
                    return false;
                }
                plan.indexed = true;
                if (ia.count == 0) { s.Add(kErrorAssetCorruptData, "indices count 为 0（glTF 规范 count ≥ 1）"); return false; }
                indexTotal += ia.count;
            } else {
                indexTotal += pa.count; // 非索引 primitive → 顺序索引展开（确定性）
            }
            vertexTotal += pa.count;
            if (vertexTotal > 0xFFFFFFF0u || indexTotal > 0xFFFFFFF0u) { s.Add(kErrorAssetInvalidParam, "顶点/索引规模越界（u32 字段承载）"); return false; }
            if (!prims.Push(plan)) { s.Add(kErrorAssetOutOfMemory, "primitive 计划累积失败"); return false; }
        }
    }
    const core::u64 vertexBytes = vertexTotal * 12, indexBytes = indexTotal * 4;
    Blob b;
    if (!b.Alloc(kKmeshHeaderBytes + vertexBytes + indexBytes)) { s.Add(kErrorAssetOutOfMemory, "Kmesh 输出缓冲分配失败"); return false; }
    // AS-9 KmeshLayout 逐字段写出（小端）
    b.U32(kKmeshMagic); b.U32(kKmeshSchemaId); b.U32(kKmeshVersionCurrent); b.U32(0);
    b.U64(kKmeshHeaderBytes); b.U64(vertexBytes); b.U32(core::u32(vertexTotal)); b.U32(12);
    b.U64(kKmeshHeaderBytes + vertexBytes); b.U64(indexBytes); b.U32(core::u32(indexTotal)); b.U32(4);
    b.U64(0); // meshletReserved 预留段（IM-4 方案 A：v1 预留空段，AS-6 D-5 对偶）
    for (const PrimPlan& plan : prims) { // 第二遍：顶点流（数组序遍历——定序红线）
        std::span<const core::u8> posData;
        if (!ResolveAccessor(m, plan.posAcc, s, posData)) { return false; }
        b.Bytes(posData.data(), core::u64(posData.size()));
    }
    core::u32 vertexBase = 0;
    for (const PrimPlan& plan : prims) { // 第三遍：索引流（uint16→uint32 展开/顺序展开，逐 primitive 重基）
        if (plan.indexed) {
            std::span<const core::u8> idxData;
            if (!ResolveAccessor(m, plan.idxAcc, s, idxData)) { return false; }
            const GltfAccessor ia = m.accessors[plan.idxAcc];
            const core::u32 width = ia.compType == 5123u ? 2u : 4u;
            for (core::u32 k = 0; k < ia.count; ++k) {
                core::u32 v32 = 0;
                std::memcpy(&v32, idxData.data() + k * width, width);
                b.U32(vertexBase + v32);
            }
        } else {
            for (core::u32 k = 0; k < plan.vertexCount; ++k) { b.U32(vertexBase + k); }
        }
        vertexBase += plan.vertexCount;
    }
    out = std::move(b.buf);
    return true;
}

// ---- .kmat 转换（参数块 = 定长 48B 材质条目数组；glTF 默认值逐 glTF 2.0 规范）----
float ArrF32(core::Vector<JsonNode>& nodes, core::u32 arrIdx, core::u32 at, float fallback) {
    core::u32 i = 0;
    for (core::u32 c = arrIdx != kNoIdx ? nodes[arrIdx].firstChild : kNoIdx; c != kNoIdx;
         c = nodes[c].nextSibling, ++i) {
        if (i == at && nodes[c].kind == JsonKind::Num) { return float(nodes[c].num); }
    }
    return fallback;
}

bool BuildKmat(core::Vector<JsonNode>& nodes, core::u32 root, GltfModel& m, Session& s, core::OwnedBuffer& out) {
    (void)m; // 参数块不消费 accessor 数据面（统一签名形态）
    const core::u32 mats = JsonFind(nodes, root, "materials");
    const core::u32 count = JsonChildCount(nodes, mats); // 0 合法（空参数块）
    if (count > kMaxGltfMaterials) { s.Add(kErrorAssetInvalidParam, "glTF materials 超上限"); return false; }
    Blob b;
    if (!b.Alloc(kKmatHeaderBytes + kKmatEntryBytes * count)) { s.Add(kErrorAssetOutOfMemory, "Kmat 输出缓冲分配失败"); return false; }
    b.U32(kKmatMagic); b.U32(kKmatSchemaId); b.U32(kKmatVersionCurrent); b.U32(0);
    b.U64(kKmatHeaderBytes); b.U64(kKmatEntryBytes * count); // paramBlockOffset/Length
    for (core::u32 ci = mats != kNoIdx ? nodes[mats].firstChild : kNoIdx; ci != kNoIdx; ci = nodes[ci].nextSibling) {
        const core::u32 pbr = JsonFind(nodes, ci, "pbrMetallicRoughness");
        const core::u32 baseArr = JsonFind(nodes, pbr, "baseColorFactor"), emisArr = JsonFind(nodes, ci, "emissiveFactor");
        const core::u32 metIdx = JsonFind(nodes, pbr, "metallicFactor"), rghIdx = JsonFind(nodes, pbr, "roughnessFactor");
        // 条目布局（v1 惯例，48B）：baseColor 4×f32 + metallic + roughness + emissive 3×f32 + flags + reserved
        b.F32(ArrF32(nodes, baseArr, 0, 1.0f)); b.F32(ArrF32(nodes, baseArr, 1, 1.0f));
        b.F32(ArrF32(nodes, baseArr, 2, 1.0f)); b.F32(ArrF32(nodes, baseArr, 3, 1.0f));
        b.F32(metIdx != kNoIdx && nodes[metIdx].kind == JsonKind::Num ? float(nodes[metIdx].num) : 1.0f);
        b.F32(rghIdx != kNoIdx && nodes[rghIdx].kind == JsonKind::Num ? float(nodes[rghIdx].num) : 1.0f);
        b.F32(ArrF32(nodes, emisArr, 0, 0.0f)); b.F32(ArrF32(nodes, emisArr, 1, 0.0f));
        b.F32(ArrF32(nodes, emisArr, 2, 0.0f));
        b.U32(0); // flags：纹理引用位 v1 未承载（缺陷候选登记）
        b.U64(0); // reserved（8 对齐尾垫）
    }
    out = std::move(b.buf);
    return true;
}

// ---- .kanim 转换（clip 表 = 记录 + 采样器 + 通道 + 名字/数据区，v1 惯例承载）----
struct SamplerPlan { std::span<const core::u8> times, values; core::u32 timeCount = 0, valueComps = 0; };
struct ClipPlan {
    std::string_view name;
    core::u32 samplerFirst = 0, samplerCount = 0, channelFirst = 0, channelCount = 0;
    float duration = 0.0f;
};
struct ChannelPlan { core::u32 sampler = kNoIdx, node = kNoIdx, path = 0; }; // path: 0/1/2/3 = translation/rotation/scale/weights

bool BuildKanim(core::Vector<JsonNode>& nodes, core::u32 root, GltfModel& m, Session& s, core::OwnedBuffer& out) {
    const core::u32 anims = JsonFind(nodes, root, "animations");
    if (JsonChildCount(nodes, anims) > kMaxGltfAnimations) { s.Add(kErrorAssetInvalidParam, "glTF animations 超上限"); return false; }
    core::Vector<SamplerPlan> samplers(core::MemTag::Asset, 64);
    core::Vector<ClipPlan> clips(core::MemTag::Asset, 16);
    core::Vector<ChannelPlan> channels(core::MemTag::Asset, 64);
    for (core::u32 ai = anims != kNoIdx ? nodes[anims].firstChild : kNoIdx; ai != kNoIdx; ai = nodes[ai].nextSibling) { // 第一遍：全量校验+计划
        ClipPlan cp;
        const core::u32 nameIdx = JsonFind(nodes, ai, "name");
        if (nameIdx != kNoIdx && nodes[nameIdx].kind == JsonKind::Str) { cp.name = nodes[nameIdx].text; }
        cp.samplerFirst = core::u32(samplers.Size());
        const core::u32 sampArr = JsonFind(nodes, ai, "samplers");
        for (core::u32 si = sampArr != kNoIdx ? nodes[sampArr].firstChild : kNoIdx; si != kNoIdx; si = nodes[si].nextSibling) {
            if (samplers.Size() >= kMaxGltfSamplers) { s.Add(kErrorAssetInvalidParam, "glTF animation samplers 超上限"); return false; }
            const core::u32 inIdx = JsonFind(nodes, si, "input"), outIdx = JsonFind(nodes, si, "output");
            core::u32 inAcc = kNoIdx, outAcc = kNoIdx;
            if (inIdx == kNoIdx || !NodeToU32(nodes[inIdx], inAcc) || outIdx == kNoIdx || !NodeToU32(nodes[outIdx], outAcc)) {
                s.Add(kErrorAssetCorruptData, "animation sampler 缺 input/output");
                return false;
            }
            if (inAcc >= m.accessors.Size() || outAcc >= m.accessors.Size()) { s.Add(kErrorAssetCorruptData, "sampler accessor 索引越界"); return false; }
            const GltfAccessor ia = m.accessors[inAcc], oa = m.accessors[outAcc];
            if (ia.compType != 5126u || ia.comps != 1 || oa.compType != 5126u || oa.comps == 0 || oa.comps > 4) {
                s.Add(kErrorAssetCorruptData, "animation sampler 非 float32 SCALAR/VEC2/3/4");
                return false;
            }
            SamplerPlan sp;
            if (!ResolveAccessor(m, inAcc, s, sp.times) || !ResolveAccessor(m, outAcc, s, sp.values)) { return false; }
            sp.timeCount = ia.count;
            sp.valueComps = oa.comps;
            if (sp.timeCount > 0) { // duration = 末采样时刻（数组序确定性）
                float last = 0.0f;
                std::memcpy(&last, sp.times.data() + (sp.timeCount - 1) * 4, 4);
                if (last > cp.duration) { cp.duration = last; }
            }
            if (!samplers.Push(sp)) { s.Add(kErrorAssetOutOfMemory, "sampler 计划累积失败"); return false; }
        }
        cp.samplerCount = core::u32(samplers.Size()) - cp.samplerFirst;
        cp.channelFirst = core::u32(channels.Size());
        const core::u32 chanArr = JsonFind(nodes, ai, "channels");
        for (core::u32 hi = chanArr != kNoIdx ? nodes[chanArr].firstChild : kNoIdx; hi != kNoIdx; hi = nodes[hi].nextSibling) {
            if (channels.Size() >= kMaxGltfChannels) { s.Add(kErrorAssetInvalidParam, "glTF animation channels 超上限"); return false; }
            ChannelPlan ch;
            const core::u32 sampIdx = JsonFind(nodes, hi, "sampler");
            const core::u32 target = JsonFind(nodes, hi, "target");
            const core::u32 nodeIdx = JsonFind(nodes, target, "node"), pathIdx = JsonFind(nodes, target, "path");
            if (sampIdx == kNoIdx || !NodeToU32(nodes[sampIdx], ch.sampler)) {
                s.Add(kErrorAssetCorruptData, "animation channel 缺 sampler");
                return false;
            }
            if (nodeIdx != kNoIdx) { NodeToU32(nodes[nodeIdx], ch.node); }
            if (pathIdx != kNoIdx && nodes[pathIdx].kind == JsonKind::Str) {
                const std::string_view path = nodes[pathIdx].text;
                ch.path = path == "translation" ? 0u : path == "rotation" ? 1u : path == "scale" ? 2u : path == "weights" ? 3u : 4u;
                if (ch.path == 4u) { s.Add(kErrorAssetInvalidParam, "animation target.path 不支持"); return false; }
            }
            if (!channels.Push(ch)) { s.Add(kErrorAssetOutOfMemory, "channel 计划累积失败"); return false; }
        }
        cp.channelCount = core::u32(channels.Size()) - cp.channelFirst;
        if (!clips.Push(cp)) { s.Add(kErrorAssetOutOfMemory, "clip 计划累积失败"); return false; }
    }
    // 尺寸合计（D6：clip 表段内布局 v1 惯例——[ClipRec×N][SamplerRec×S][ChannelRec×C]
    // [names][times/values]，记录自 clipTable 起点 rel 0 排布；clipCount/reserved 由
    // KanimLayout 契约头承载，全部 offset 相对 clipTable 起点且不含布局头）
    core::u64 namesBytes = 0, dataBytes = 0;
    for (const ClipPlan& c : clips) { namesBytes += c.name.size(); }
    for (const SamplerPlan& sp : samplers) { dataBytes += sp.times.size() + sp.values.size(); }
    const core::u64 clipBytes = kKanimClipRecBytes * clips.Size();
    const core::u64 sampBytes = kKanimSamplerRecBytes * samplers.Size();
    const core::u64 chanBytes = kKanimChannelRecBytes * channels.Size();
    const core::u64 tableBytes = clipBytes + sampBytes + chanBytes + namesBytes + dataBytes;
    Blob b;
    if (!b.Alloc(kKanimHeaderBytes + tableBytes)) { s.Add(kErrorAssetOutOfMemory, "Kanim 输出缓冲分配失败"); return false; }
    b.U32(kKanimMagic); b.U32(kKanimSchemaId); b.U32(kKanimVersionCurrent); b.U32(0);
    b.U64(kKanimHeaderBytes); b.U64(tableBytes); // clipTableOffset/Length（AS-9 KanimLayout）
    b.U32(core::u32(clips.Size())); b.U32(0); // clipCount/reserved（契约头字段，非表内段）
    const core::u64 nameBase = clipBytes + sampBytes + chanBytes, dataBase = nameBase + namesBytes;
    core::u64 nameCursor = nameBase, dataCursor = dataBase;
    for (const ClipPlan& c : clips) {
        b.U32(core::u32(c.name.size())); b.U32(c.samplerCount); b.U32(c.channelCount); b.F32(c.duration);
        b.U64(nameCursor); // nameOffset
        b.U64(clipBytes + core::u64(c.samplerFirst) * kKanimSamplerRecBytes); // samplerOffset
        b.U64(clipBytes + sampBytes + core::u64(c.channelFirst) * kKanimChannelRecBytes); // channelOffset
        nameCursor += c.name.size();
    }
    for (const SamplerPlan& sp : samplers) {
        b.U32(sp.timeCount); b.U32(sp.valueComps); b.U32(core::u32(sp.values.size())); b.U32(0);
        b.U64(dataCursor); // timesOffset
        b.U64(dataCursor + sp.times.size()); // valuesOffset
        dataCursor += sp.times.size() + sp.values.size();
    }
    for (const ChannelPlan& ch : channels) { b.U32(ch.sampler); b.U32(ch.node); b.U32(ch.path); b.U32(0); }
    for (const ClipPlan& c : clips) { if (!c.name.empty()) { b.Bytes(c.name.data(), core::u64(c.name.size())); } }
    for (const SamplerPlan& sp : samplers) {
        b.Bytes(sp.times.data(), core::u64(sp.times.size()));
        b.Bytes(sp.values.data(), core::u64(sp.values.size()));
    }
    out = std::move(b.buf);
    return true;
}

// ---- glTF 全链转换（容器拆分 → 解析 → 元数据 → 目标格式构建；纯函数化——
//      Debug 双跑 diff 断言以同参重入实现，IM-3 方案 A）---------------------------
bool ConvertGltf(std::span<const core::u8> file, const ImportDesc& desc, Session& s, core::OwnedBuffer& out) {
    std::span<const core::u8> json, bin;
    bool isGlb = false;
    if (!SplitGltf(file, s, json, bin, isGlb)) { return false; }
    core::Vector<JsonNode> nodes(core::MemTag::Asset, 4096);
    core::Vector<char> scratch(core::MemTag::Asset, 256);
    if (!scratch.Reserve(json.size() + 1)) { // 转义解码上限 = 源字节数（指针稳定前提）
        s.Add(kErrorAssetOutOfMemory, "glTF 解析暂存预留失败");
        return false;
    }
    JsonParser parser;
    parser.p = reinterpret_cast<const char*>(json.data());
    parser.end = parser.p + json.size();
    parser.nodes = &nodes;
    parser.scratch = &scratch;
    const core::u32 root = parser.ParseValue();
    parser.SkipWs();
    if (!parser.ok || root == kNoIdx || parser.p != parser.end) {
        s.Add(kErrorAssetCorruptData, "glTF JSON 解析失败（截断/非法结构）");
        return false;
    }
    GltfModel model;
    if (!ExtractBuffers(nodes, root, isGlb, bin, model, s) || !ExtractViews(nodes, root, model, s) ||
        !ExtractAccessors(nodes, root, model, s)) {
        return false;
    }
    switch (desc.targetType) {
        case ImportTargetType::Kmesh: return BuildKmesh(nodes, root, model, s, out);
        case ImportTargetType::Kmat: return BuildKmat(nodes, root, model, s, out);
        case ImportTargetType::Kanim: return BuildKanim(nodes, root, model, s, out);
        default: break;
    }
    s.Add(kErrorAssetInvalidParam, "ImportGltf 目标类型非法（Ktex 应走 ImportTexture）");
    return false;
}

// ---- D3：失败路径结构化承载（契约 §2「导入失败具名诊断（结构化承载）」）----------
// Result 错误值携带 Session 累积诊断 + guidMetaPath（已写路径承载，调用方可定位
// 主文件残留——assetc 编排处置面）。
core::Result<ImportOutput> FailOutput(Session& s, core::ErrorCode code, const char* ctx) {
    auto r = core::MakeErr<ImportOutput>(code, ctx);
    for (core::u32 i = 0; i < s.count; ++i) { r.value.diagnostics[i] = s.diags[i]; }
    r.value.diagnosticCount = s.count;
    r.value.diagnosticsTruncated = s.truncated;
    return r;
}

// ---- 收尾：GUID 生成（AS-1）→ 可选写盘 + .guid 固化（AS-9）→ 诊断汇总（详设 §4）----
core::Result<ImportOutput> Finalize(Session& s, core::OwnedBuffer&& blob, const ImportDesc& desc) {
    ImportOutput out;
    out.guid = GenerateGuidFromContent({reinterpret_cast<const std::byte*>(blob.data), std::size_t(blob.size)});
    if (!desc.outputPath.empty()) {
        if (desc.outputPath.size() + (sizeof(kGuidMetaSuffix) - 1) > sizeof(out.guidMetaPath)) {
            s.Add(kErrorAssetInvalidParam, "outputPath 超长（.guid 元文件路径承载上限）");
            return FailOutput(s, kErrorAssetInvalidParam, "importers.Finalize outputPath 超长");
        }
        const core::ErrorCode wec = core::FileSystem::WriteFileBlocking(
            desc.outputPath, {blob.data, std::size_t(blob.size)});
        if (wec != core::kErrorOk) {
            s.Add(wec, "运行时格式文件写盘失败（未固化 .guid——无主文件零残留）");
            return FailOutput(s, wec, "importers.Finalize 格式文件写盘失败");
        }
        std::memcpy(out.guidMetaPath, desc.outputPath.data(), desc.outputPath.size());
        std::memcpy(out.guidMetaPath + desc.outputPath.size(), kGuidMetaSuffix, sizeof(kGuidMetaSuffix) - 1);
        out.guidMetaPathSize = core::u32(desc.outputPath.size()) + core::u32(sizeof(kGuidMetaSuffix) - 1);
        const core::ErrorCode mec = WriteGuidMeta({out.guidMetaPath, out.guidMetaPathSize}, out.guid);
        if (mec != core::kErrorOk) {
            // 回滚删除缺平台原语（文件头注缺陷候选②）：具名诊断上抛 + D3 结构化承载
            // （主文件留存 + guidMetaPath 路径交付调用方——t14 翻转面）
            s.Add(mec, ".guid 固化失败（已写格式文件路径经 guidMetaPath 承载，assetc 编排处置）");
            auto r = FailOutput(s, mec, "importers.Finalize .guid 固化失败");
            r.value.guid = out.guid;
            r.value.guidMetaPathSize = out.guidMetaPathSize;
            std::memcpy(r.value.guidMetaPath, out.guidMetaPath, sizeof(r.value.guidMetaPath));
            return r;
        }
    }
    out.runtimeFormat = std::move(blob);
    for (core::u32 i = 0; i < s.count; ++i) { out.diagnostics[i] = s.diags[i]; }
    out.diagnosticCount = s.count;
    // D5 裁定 a：单次导入面诊断 ≤ 上限恒不截断（truncated 恒 0 合法——阈值服务
    // assetc 长会话编排，详设 §8 边界行注记消解；tw 恒 0 锚定）
    out.diagnosticsTruncated = s.truncated;
    return core::MakeOk(std::move(out));
}

core::u32 MipChainCount(core::u32 w, core::u32 h) noexcept { // D4：契约公式 floor(log2(max))+1
    if (w == 0 || h == 0) { return 1; }
    core::u32 m = w > h ? w : h;
    core::u32 n = 1;
    while (m > 1) { m >>= 1; ++n; }
    return n;
}

} // namespace

// ---- [IO] 导入编排分流入口（详设 §2）------------------------------------------
core::Result<ImportOutput> ImportSource(std::string_view srcPath, const ImportDesc& desc) {
    switch (desc.targetType) {
        case ImportTargetType::Ktex: return ImportTexture(srcPath, desc);
        case ImportTargetType::Kmesh:
        case ImportTargetType::Kmat:
        case ImportTargetType::Kanim: return ImportGltf(srcPath, desc);
        default: break;
    }
    return core::MakeErr<ImportOutput>(kErrorAssetInvalidParam, "ImportSource targetType 非法");
}

// ---- [IO] glTF → .kmesh/.kmat/.kanim 编排 -------------------------------------
core::Result<ImportOutput> ImportGltf(std::string_view srcPath, const ImportDesc& desc) {
    Session s;
    const core::Result<core::OwnedBuffer> file = core::FileSystem::ReadFileBlocking(srcPath, core::MemTag::Asset);
    if (file.IsErr()) {
        s.Add(file.error, "源文件读取失败（工具进程同步 [IO]）");
        return FailOutput(s, file.error, "importers.ImportGltf 源读取失败");
    }
    const std::span<const core::u8> src{file.value.data, std::size_t(file.value.size)};
    core::OwnedBuffer blob;
    if (!ConvertGltf(src, desc, s, blob)) {
        const core::ErrorCode code = s.count > 0 ? s.diags[0].code : kErrorAssetDecodeFailed;
        return FailOutput(s, code, "importers.ImportGltf 转换失败");
    }
#ifndef NDEBUG
    // 幂等红线（详设 §6 硬指标 / IM-3 方案 A）：Debug 双跑 diff 断言
    Session s2;
    core::OwnedBuffer blob2;
    const bool again = ConvertGltf(src, desc, s2, blob2);
    const bool same = again && blob2.size == blob.size &&
                      (blob.size == 0 || std::memcmp(blob2.data, blob.data, std::size_t(blob.size)) == 0);
    KASSERT(same, "导入幂等红线破坏：同源双跑输出不一致（详设 §6）");
    if (!same) {
        s.Add(kErrorAssetDecodeFailed, "Debug 双跑 diff 断言失败（输出非确定）");
        return core::MakeErr<ImportOutput>(kErrorAssetDecodeFailed, "importers.ImportGltf 幂等断言失败");
    }
#endif
    return Finalize(s, std::move(blob), desc);
}

// ---- [IO] stb 源 → .ktex（经 AS-6 解码核库形式，IM-1 方案 A 缝）----------------
core::Result<ImportOutput> ImportTexture(std::string_view srcPath, const ImportDesc& desc) {
    Session s;
    const core::Result<core::OwnedBuffer> file = core::FileSystem::ReadFileBlocking(srcPath, core::MemTag::Asset);
    if (file.IsErr()) {
        s.Add(file.error, "源文件读取失败（工具进程同步 [IO]）");
        return FailOutput(s, file.error, "importers.ImportTexture 源读取失败");
    }
    const std::span<const core::u8> src{file.value.data, std::size_t(file.value.size)};
    core::u32 expectW = 0, expectH = 0;
    if (desc.hasTextureDecide) { expectW = desc.textureDecide.width; expectH = desc.textureDecide.height; } // 覆写位 expect 核对
    DecodeResult dec = detail::DecodeKtexStbImage(src, expectW, expectH);
    if (dec.cpuBlob.data == nullptr || dec.cpuBlob.size == 0) {
        s.Add(kErrorAssetDecodeFailed, dec.errorCtx.View()); // 诊断透传（错误上下文语义同 AS-6）
        return FailOutput(s, kErrorAssetDecodeFailed, "importers.ImportTexture 解码失败");
    }
#ifndef NDEBUG
    // 幂等红线：解码核同源双跑 diff（详设 §6 / IM-3 方案 A）
    const DecodeResult dec2 = detail::DecodeKtexStbImage(src, expectW, expectH);
    const bool same = dec2.cpuBlob.data != nullptr && dec2.cpuBlob.size == dec.cpuBlob.size &&
                      std::memcmp(dec2.cpuBlob.data, dec.cpuBlob.data, std::size_t(dec.cpuBlob.size)) == 0;
    KASSERT(same, "导入幂等红线破坏：解码核同源双跑输出不一致（详设 §6）");
    if (!same) {
        s.Add(kErrorAssetDecodeFailed, "Debug 双跑 diff 断言失败（解码核输出非确定）");
        return core::MakeErr<ImportOutput>(kErrorAssetDecodeFailed, "importers.ImportTexture 幂等断言失败");
    }
#endif
    // D2：runtimeFormat 补封 AS-9 VersionedAssetHeader（四格式同构；解码核统一产物
    // 布局 32B 头 + 像素区原样尾随——mip 表 AS-9 整理面归 decoders.cpp 直通分支）
    Blob b;
    if (!b.Alloc(sizeof(VersionedAssetHeader) + dec.cpuBlob.size)) {
        s.Add(kErrorAssetOutOfMemory, "ktex 封装头缓冲分配失败");
        return FailOutput(s, kErrorAssetOutOfMemory, "importers.ImportTexture 封装失败");
    }
    b.U32(kKtexMagic); b.U32(kKtexSchemaId); b.U32(kKtexVersionCurrent); b.U32(0);
    b.Bytes(dec.cpuBlob.data, dec.cpuBlob.size);
    return Finalize(s, std::move(b.buf), desc);
}

// ---- [IO] GUID 生成/固化桥（AS-1 → AS-9；同 content 恒同 Guid，幂等红线）--------
core::Result<Guid> GenerateAndSolidify(std::string_view outputPath, std::span<const core::u8> content) {
    const Guid guid = GenerateGuidFromContent({reinterpret_cast<const std::byte*>(content.data()), content.size()});
    const core::ErrorCode ec = WriteGuidMeta(outputPath, guid);
    if (ec != core::kErrorOk) {
        return core::MakeErr<Guid>(ec, "importers.GenerateAndSolidify .guid 固化失败");
    }
    return core::MakeOk(guid);
}

// ---- [IO] 离线纹理决策（mip 链/格式/压缩元数据产出；运行时只按元数据执行）--------
core::Result<TextureImportMeta> OfflineTextureDecide(std::string_view srcPath) {
    const core::Result<core::OwnedBuffer> file = core::FileSystem::ReadFileBlocking(srcPath, core::MemTag::Asset);
    if (file.IsErr()) {
        return core::MakeErr<TextureImportMeta>(file.error, "importers.OfflineTextureDecide 源读取失败");
    }
    const std::span<const core::u8> src{file.value.data, std::size_t(file.value.size)};
    const DecodeResult dec = detail::DecodeKtexStbImage(src, 0, 0);
    if (dec.cpuBlob.data == nullptr || dec.cpuBlob.size == 0) {
        return core::MakeErr<TextureImportMeta>(kErrorAssetDecodeFailed, "importers.OfflineTextureDecide 解码失败");
    }
    // D1：AS-6 统一 ktex 产物布局解析（width@0/height@4/pixelFormat@8/mipCount@12/
    // mip0{offset@16,size@24}/像素区@32——解码核内部态产物，无 AS-9 封装头；头封装
    // 在 ImportTexture runtimeFormat 面，D2）
    const core::u8* d = dec.cpuBlob.data;
    constexpr core::u64 kProductHeaderBytes = 32;
    if (dec.cpuBlob.size < kProductHeaderBytes || detail::ReadU32(d + 8) != 0u /*pixelFormat=R8G8B8A8*/) {
        return core::MakeErr<TextureImportMeta>(kErrorAssetCorruptData, "解码产物头与 AS-6 统一 ktex 布局对齐失败");
    }
    if (detail::ReadU64(d + 16) != 0u || kProductHeaderBytes + detail::ReadU64(d + 24) != dec.cpuBlob.size) {
        return core::MakeErr<TextureImportMeta>(kErrorAssetCorruptData, "解码产物 mip 表与像素区闭合校验失败");
    }
    TextureImportMeta meta;
    meta.width = detail::ReadU32(d);
    meta.height = detail::ReadU32(d + 4);
    meta.mipCount = MipChainCount(meta.width, meta.height); // D4 公式（0 级/满级边界调用方裁剪）
    meta.format = TexturePixelFormat::R8G8B8A8;
    meta.srgb = false;
    meta.compressMode = 0; // v1 无压缩占位
    return core::MakeOk(meta);
}

// ---- [Any] memoryBudgetShare 离线建议值（人工终审后入 ResourceTypeDesc，详设 §2）----
float OfflineBudgetShareSuggest(ImportTargetType type) noexcept {
    switch (type) {
        case ImportTargetType::Ktex: return 0.50f;
        case ImportTargetType::Kmesh: return 0.30f;
        case ImportTargetType::Kmat:
        case ImportTargetType::Kanim: return 0.10f;
        default: return 0.0f; // 未知类型 → 0（调用方终审兜底）
    }
}

// ---- 迁移器首版产出（v1 格式随导入器落地；AS-9 契约头登记，非 schema 定义权）----
core::Result<FirstVersionArtifact> EmitFirstVersionSchema(core::u32 schemaId) {
    FirstVersionArtifact artifact;
    artifact.schemaId = schemaId;
    core::u32 magic = 0;
    if (schemaId == kKtexSchemaId) { magic = kKtexMagic; artifact.version = kKtexVersionCurrent; }
    else if (schemaId == kKmeshSchemaId) { magic = kKmeshMagic; artifact.version = kKmeshVersionCurrent; }
    else if (schemaId == kKmatSchemaId) { magic = kKmatMagic; artifact.version = kKmatVersionCurrent; }
    else if (schemaId == kKanimSchemaId) { magic = kKanimMagic; artifact.version = kKanimVersionCurrent; }
    else {
        return core::MakeErr<FirstVersionArtifact>(kErrorAssetInvalidParam, "EmitFirstVersionSchema schemaId 非 AS-9 登记值");
    }
    artifact.headerTemplate.data = static_cast<core::u8*>(core::MemAlloc(sizeof(VersionedAssetHeader), 16, core::MemTag::Asset));
    if (artifact.headerTemplate.data == nullptr) {
        return core::MakeErr<FirstVersionArtifact>(kErrorAssetOutOfMemory, "EmitFirstVersionSchema 模板块分配失败");
    }
    artifact.headerTemplate.size = sizeof(VersionedAssetHeader);
    artifact.headerTemplate.tag = core::MemTag::Asset;
    core::u8* d = artifact.headerTemplate.data;
    detail::WriteU32(d, magic);
    detail::WriteU32(d + 4, schemaId);
    detail::WriteU32(d + 8, artifact.version);
    detail::WriteU32(d + 12, 0); // flags v1 = 0 保留（AS-9）
    return core::MakeOk(std::move(artifact));
}

} // namespace engine::asset
