// =============================================================================
// Asset/asset·persistence 叶（AS-9）：实现
// 详设路径：docs/asset/persistence_detailed_design.md（v1.1，冻结落卷 2026-11-29）
// 契约锚点：persistence.hpp 头注全量（承载偏差登记 D1~D6 同口径）；
//           宪法 ASSET-R01 / MEM-R01（MemTag=Asset）/ THR-R04（全读写面 [IO]）/
//           API-R04（失败不静默）/ A-ARB-1（散文件默认形态，切换位本叶内部）。
// 合规自检：零第三方（DEP-R08）/ 零 Renderer/ECS/Scene/RAHI 符号（§1.4）/
//           零 new·delete 直呼（MEM-R01——对象构造经 std::construct_at）/
//           错误码零私增（NotChunked = W-A2 决议 A；CorruptData = 申请记法【D2】）。
// 清单文本格式（PS-5 方案 A，本叶格式权威，A-ARB-1 散文件形态；文件 = <root>/
// manifest.txt，行式空白分词，'#' 注释）：首有效行 = "kasset-manifest v1"；
// format <hex> / version <dec>；asset <guid32> file <名> offset <dec> length <dec>
// hash <hex16>；block <guid32> index <dec> offset <dec> length <dec> checksum
// <hex16>（块行须紧跟其资产行——分组序约束，index 严格单调）。.guid 元文件单行 =
// "<guid32> <chk16>"，chk = AssetContentHash(guid 文本)。分块判定 = 清单内该 guid
// 存在 ≥1 条 block 行（"0 块声明"形式不存在——§8 边界用例以非分块资产请求块表
// 覆盖 0x0005'0009 行）。容器形态（A-ARB-1 切换位）改动仅落本文件内部。
// =============================================================================
#include "asset/persistence.hpp"

#include "core/containers.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>

namespace engine::asset {

namespace {

using core::u8;
using core::u64;

constexpr const char* kChannel = "asset.persistence";

// hash/checksum 算法常量（登记注记见 persistence.hpp；与 AS-1 guid 叶同源）。
constexpr u64 kFnvPrime = 0x0000'0100'0000'01b3ULL;
constexpr u64 kFnvOffsetBasis = 0xcbf2'9ce4'8422'2325ULL;

constexpr std::string_view kManifestFileName = "manifest.txt";
constexpr u64 kGuidTextLength = FixedStr16::kLength; // 32 hex

constexpr bool IsBlank(char c) noexcept { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

constexpr bool HexNibble(char c, u8& n) noexcept {
    n = static_cast<u8>(c <= '9' ? c - '0' : (c | 32) - 'a' + 10); // 非法字符 n 任意值，以返回值裁决
    return (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'f');
}

// hex 解析（exact16 = 恰 16 位校验值文本；否则可选 0x 前缀、≤16 位）。
bool ParseHex(std::string_view t, u64& out, bool exact16) noexcept {
    if (exact16) {
        if (t.size() != 16) return false;
    } else {
        if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) t.remove_prefix(2);
        if (t.empty() || t.size() > 16) return false;
    }
    u64 v = 0;
    for (const char c : t) { u8 n = 0; if (!HexNibble(c, n)) return false; v = (v << 4) | n; }
    out = v;
    return true;
}

bool ParseDecU64(std::string_view t, u64& out) noexcept {
    if (t.empty() || t.size() > 20) return false;
    u64 v = 0;
    for (const char c : t) { if (c < '0' || c > '9') return false; v = v * 10u + static_cast<u64>(c - '0'); }
    out = v;
    return true;
}

// 空白分词；返回实际 token 数（>max_toks 时返回 max_toks+1，调用方判非法）。
u64 Tokenize(std::string_view line, std::string_view* toks, u64 max_toks) noexcept {
    u64 count = 0, i = 0;
    while (i < line.size()) {
        while (i < line.size() && IsBlank(line[i])) ++i;
        if (i >= line.size()) break;
        const u64 start = i;
        while (i < line.size() && !IsBlank(line[i])) ++i;
        if (count < max_toks) toks[count++] = line.substr(start, i - start); else return max_toks + 1;
    }
    return count;
}

void WriteHex16(char* out, u64 value) noexcept {
    for (int i = 15; i >= 0; --i) { out[i] = "0123456789abcdef"[value & 0xFu]; value >>= 4; }
}

// root/name → "root/name"（Temp 记账临时串；false = 缓冲分配失败 → OOM 上抛）。
bool JoinPath(std::string_view root, std::string_view name, core::String& out) {
    return out.Assign(root) && out.Append("/") && out.Append(name) &&
           out.Size() == root.size() + 1 + name.size();
}

// 清单读入缓冲兜底归还（OwnedBuffer 移动承载，防早退泄漏）。
struct BufferGuard {
    core::OwnedBuffer buffer;
    ~BufferGuard() { buffer.Free(); }
};

} // namespace

// ---- 算法登记原语（persistence.hpp 单点登记注记；FNV-1a 64 同源）--------------
core::u64 AssetContentHash(std::span<const core::u8> bytes) noexcept {
    u64 hash = kFnvOffsetBasis;
    for (const u8 byte : bytes) hash = (hash ^ byte) * kFnvPrime;
    return hash;
}

// ---- 清单驻留态（internal，D3/D5；开启后不可变 → 只读共享并发安全）------------
namespace persistence_detail {

struct ManifestEntry {
    Guid guid{};
    u64 offset = 0, length = 0, contentHash = 0; // 散文件形态 offset = 0（容器切换位）
    core::u32 blockFirst = 0, blockCount = 0;          // 驻留块表区间；0 = 非分块（→ NotChunked）
    core::String fileName;                       // 散文件寻址（root 相对名；容器切换位 = 包路径）
    ManifestEntry() noexcept : fileName(core::MemTag::Asset, 0) {}
};

struct ManifestState {
    ManifestState() noexcept
        : root(core::MemTag::Asset, 0), entries(core::MemTag::Asset, 0), blocks(core::MemTag::Asset, 0) {}
    core::String root;
    core::Vector<ManifestEntry> entries; // guid 字典序冻结（Open 后只读）
    core::Vector<BlockEntry> blocks;     // 全量驻留（PS-2 方案 A）；清单序
};

} // namespace persistence_detail

namespace {

using persistence_detail::ManifestEntry;
using persistence_detail::ManifestState;

constexpr bool GuidLess(Guid a, Guid b) noexcept { return a.hi != b.hi ? a.hi < b.hi : a.lo < b.lo; }

// 二分查找（O(log n)，§6 热点 p99 <1µs；经 Data() 裸序访问绕开迭代失效守卫——
// 开启后冻结只读，并发安全）。
const ManifestEntry* FindEntry(const ManifestState& state, Guid guid) noexcept {
    // R-S5 缝适配（主会话直修，同 registry 先例）：core::Vector 无 const Data() 读
    // 通道（containers.hpp:77）——const 读侧 const_cast 承接（Data() noexcept 零副
    // 作用安全域）；Core 扩面后回归直读（guardian #11 回填锚）。
    const ManifestEntry* entries = const_cast<core::Vector<ManifestEntry>&>(state.entries).Data();
    u64 lo = 0, hi = state.entries.Size();
    while (lo < hi) {
        const u64 mid = lo + (hi - lo) / 2;
        const ManifestEntry& entry = entries[mid];
        if (GuidLess(guid, entry.guid)) hi = mid;
        else if (GuidLess(entry.guid, guid)) lo = mid + 1;
        else return &entry;
    }
    return nullptr;
}

// 读包原语共用前置：句柄校验 + 索引定位 + 路径拼装（失败经 err 具名上抛）。
const ManifestEntry* ResolveEntryPath(ManifestHandle manifest, Guid guid,
                                      core::String& path, core::ErrorCode& err) {
    if (!manifest.IsValid()) { err = kErrorAssetInvalidParam; return nullptr; }
    const ManifestEntry* entry = FindEntry(*manifest.state, guid);
    if (entry == nullptr) { err = kErrorAssetNotFound; return nullptr; } // 0x0005'0001 NotFound 链
    if (!JoinPath(manifest.state->root.View(), entry->fileName.View(), path)) {
        err = kErrorAssetOutOfMemory;
        return nullptr;
    }
    return entry;
}

// ---- 清单解析（[IO]；单线程 OpenManifest/扫描编排内）--------------------------
core::ErrorCode ParseManifest(std::string_view root, ManifestState& out) {
    core::String path(core::MemTag::Temp, 0);
    if (!JoinPath(root, kManifestFileName, path)) return kErrorAssetOutOfMemory;
    core::Result<core::OwnedBuffer> file = core::FileSystem::ReadFileBlocking(path.View(), core::MemTag::Temp);
    if (file.IsErr()) return file.error; // 清单缺失/读失败上抛（§5：Init 失败，不降级）
    BufferGuard guard{std::move(file.value)};
    const std::string_view text(reinterpret_cast<const char*>(guard.buffer.data), guard.buffer.size);
    bool sawHeader = false, sawFormat = false, sawVersion = false;
    ManifestEntry* current = nullptr;
    core::u32 lastBlockIndex = 0;
    u64 lineNo = 0, pos = 0;
    const auto malformed = [&](std::string_view why) {
        core::Log(core::LogLevel::Error, kChannel, "清单解析失败（行 {}）：{}（详设 §5，显式上抛）", lineNo, why);
        return kErrorAssetInvalidParam;
    };
    while (pos < text.size()) {
        const u64 nl = text.find('\n', pos);
        std::string_view line = text.substr(pos, (nl == std::string_view::npos ? text.size() : nl) - pos);
        pos = (nl == std::string_view::npos) ? text.size() : nl + 1; ++lineNo;
        while (!line.empty() && IsBlank(line.back())) line.remove_suffix(1);
        std::string_view toks[10];
        const u64 tokCount = Tokenize(line, toks, 10);
        if (tokCount == 0 || toks[0][0] == '#') continue; // 空行/注释行
        if (!sawHeader) {
            if (tokCount != 2 || toks[0] != "kasset-manifest" || toks[1] != "v1")
                return malformed("清单魔数头非法（期望 kasset-manifest v1）");
            sawHeader = true;
            continue;
        }
        if (toks[0] == "format") {
            u64 schema = 0;
            if (tokCount != 2 || !ParseHex(toks[1], schema, false) || schema != kManifestSchemaId)
                return malformed("format schemaId 不匹配（期望 0x00020100）");
            sawFormat = true;
        } else if (toks[0] == "version") {
            u64 version = 0;
            if (tokCount != 2 || !ParseDecU64(toks[1], version)) return malformed("version 行非法");
            if (version > kManifestVersionCurrent) {
                core::Log(core::LogLevel::Error, kChannel,
                          "清单版本不支持（文件 {} > 运行时 {}）→ VersionMismatch（详设 §5）",
                          version, kManifestVersionCurrent);
                return kErrorAssetVersionMismatch;
            }
            if (version == 0) return malformed("version 0 非法");
            sawVersion = true;
        } else if (toks[0] == "asset") {
            if (tokCount != 10 || toks[2] != "file" || toks[4] != "offset" || toks[6] != "length" || toks[8] != "hash")
                return malformed("asset 行字段非法");
            core::Result<Guid> parsed = GuidFromString(toks[1]);
            u64 offset = 0, length = 0, hash = 0;
            if (parsed.IsErr() || !ParseDecU64(toks[5], offset) || !ParseDecU64(toks[7], length) || !ParseHex(toks[9], hash, true))
                return malformed("asset 行 Guid/数值非法（Guid 经 AS-1 严格校验）");
            ManifestEntry entry;
            entry.guid = parsed.value; entry.offset = offset; entry.length = length; entry.contentHash = hash;
            if (!entry.fileName.Assign(toks[3]) || !out.entries.Push(std::move(entry)))
                return kErrorAssetOutOfMemory;
            current = out.entries.Data() + out.entries.Size() - 1;
            lastBlockIndex = 0;
        } else if (toks[0] == "block") {
            if (current == nullptr) return malformed("block 行先于资产行（分组序约束）");
            if (tokCount != 10 || toks[2] != "index" || toks[4] != "offset" || toks[6] != "length" || toks[8] != "checksum")
                return malformed("block 行字段非法");
            core::Result<Guid> owner = GuidFromString(toks[1]);
            if (owner.IsErr() || !GuidEquals(owner.value, current->guid))
                return malformed("block 行未紧跟其资产行（分组序约束）");
            u64 index = 0, offset = 0, length = 0, checksum = 0;
            if (!ParseDecU64(toks[3], index) || !ParseDecU64(toks[5], offset) ||
                !ParseDecU64(toks[7], length) || !ParseHex(toks[9], checksum, true))
                return malformed("block 行数值非法");
            if (index <= lastBlockIndex) return malformed("块序号单调破坏（详设 §4 序号单调校验）");
            if (length == 0 || length > kMaxBlockBytes)
                return malformed("块长非法（0 块拒绝 / 超 GPU-R05 16MB 上限）");
            if (offset + length > current->length) return malformed("块范围越界于资产登记长度");
            BlockEntry block;
            block.index = static_cast<core::u32>(index); block.offset = offset;
            block.length = static_cast<core::u32>(length); block.checksum = checksum; block.asset = current->guid;
            if (current->blockCount == 0) current->blockFirst = static_cast<core::u32>(out.blocks.Size());
            if (!out.blocks.Push(block)) return kErrorAssetOutOfMemory;
            ++current->blockCount;
            lastBlockIndex = block.index;
        } else {
            return malformed("未知清单行");
        }
    }
    if (!sawHeader || !sawFormat || !sawVersion) return malformed("清单头缺失（kasset-manifest/format/version）");
    // guid 字典序冻结 + 重复检测（排序后相邻比对，万级条目 O(n log n)）。
    ManifestEntry* entries = out.entries.Data();
    std::sort(entries, entries + out.entries.Size(),
              [](const ManifestEntry& a, const ManifestEntry& b) noexcept { return GuidLess(a.guid, b.guid); });
    for (u64 i = 1; i < out.entries.Size(); ++i) { if (GuidEquals(entries[i - 1].guid, entries[i].guid)) return malformed("asset Guid 重复登记"); }
    if (out.entries.Size() == 0) core::Log(core::LogLevel::Warn, kChannel, "清单零资产条目（空包放行——Init 编排侧裁决）");
    return core::kErrorOk;
}

} // namespace

// ---- OpenManifest/CloseManifest（[IO]；清单句柄生命周期 Init→Shutdown，§3/§4）--
core::Result<ManifestHandle> OpenManifest(std::string_view root) {
    if (root.empty()) return core::MakeErr<ManifestHandle>(kErrorAssetInvalidParam, "OpenManifest root 为空");
    void* raw = core::MemAlloc(sizeof(persistence_detail::ManifestState),
                               core::ContainerAlign<persistence_detail::ManifestState>(), core::MemTag::Asset); // 主会话直修（gate）：alignof=8 违反 MemAlloc 契约（kMinAlign=16）→ ContainerAlign 口径（containers.hpp 先例）
    if (raw == nullptr) return core::MakeErr<ManifestHandle>(kErrorAssetOutOfMemory, "ManifestState 驻留分配失败");
    persistence_detail::ManifestState* state =
        std::construct_at(static_cast<persistence_detail::ManifestState*>(raw));
    const core::ErrorCode parseErr = state->root.Assign(root) ? ParseManifest(root, *state) : kErrorAssetOutOfMemory;
    if (parseErr != core::kErrorOk) {
        std::destroy_at(state);
        core::MemFree(raw);
        return core::MakeErr<ManifestHandle>(parseErr, "清单开启失败（缺失/损坏/版本不支持——详设 §5）");
    }
    return core::MakeOk(ManifestHandle{state});
}

void CloseManifest(ManifestHandle manifest) noexcept {
    if (!manifest.IsValid()) return; // 幂等（Null 句柄 no-op）
    std::destroy_at(manifest.state);
    core::MemFree(manifest.state);
}

// ---- 索引解析面（[IO·只读索引]；开启后驻留态不可变 → 多 IO 线程并发安全）------
core::Result<AssetEntry> ResolveAsset(ManifestHandle manifest, Guid guid) {
    if (!manifest.IsValid()) return core::MakeErr<AssetEntry>(kErrorAssetInvalidParam, "ResolveAsset 句柄无效");
    const ManifestEntry* entry = FindEntry(*manifest.state, guid);
    if (entry == nullptr)
        return core::MakeErr<AssetEntry>(kErrorAssetNotFound,
                                         "Guid 未登记——ResolveAsset 空可选承载（0x0005'0001 NotFound 链）");
    AssetEntry out;
    out.guid = entry->guid; out.offset = entry->offset; out.length = entry->length; out.contentHash = entry->contentHash;
    return core::MakeOk(out);
}

core::Result<BlockTable> ResolveBlockTable(ManifestHandle manifest, Guid guid) {
    if (!manifest.IsValid()) return core::MakeErr<BlockTable>(kErrorAssetInvalidParam, "ResolveBlockTable 句柄无效");
    const ManifestEntry* entry = FindEntry(*manifest.state, guid);
    if (entry == nullptr) return core::MakeErr<BlockTable>(kErrorAssetNotFound, "Guid 未登记（0x0005'0001 NotFound 链）");
    if (entry->blockCount == 0)
        // 0x0005'0009 NotChunked【W-A2 决议 A 已落定占用】：失败原因链文本以"非分块
        // 形态"区分于 Guid 未登记（详设 §7 注记；AS-3 LoadChunked 分流）。
        return core::MakeErr<BlockTable>(kErrorAssetNotChunked,
                                         "非分块形态——请求块表拒绝（0x0005'0009 NotChunked，W-A2 决议 A）");
#ifndef NDEBUG
    const BlockEntry* blocks = manifest.state->blocks.Data() + entry->blockFirst;
    for (core::u32 i = 1; i < entry->blockCount; ++i) { KASSERT(blocks[i].index > blocks[i - 1].index, "块表序号单调断言破坏（详设 §8）"); }
#endif
    return core::MakeOk(BlockTable{manifest.state->blocks.Data() + entry->blockFirst, entry->blockCount});
}

// ---- 读包原语（[IO]；整文件阻塞原语读入，切片/校验在内存完成【D6】）----------
core::Result<core::OwnedBuffer> ReadBlock(ManifestHandle manifest, BlockEntry block) {
    core::ErrorCode err = core::kErrorOk;
    core::String path(core::MemTag::Temp, 0);
    const ManifestEntry* entry = ResolveEntryPath(manifest, block.asset, path, err);
    if (entry == nullptr) return core::MakeErr<core::OwnedBuffer>(err, "ReadBlock 前置失败（句柄/索引/路径）");
    if (block.length == 0 || block.length > kMaxBlockBytes || block.offset + block.length > entry->length)
        return core::MakeErr<core::OwnedBuffer>(kErrorAssetInvalidParam, "块描述非法（0 块/超 16MB/越界登记长度）");
    core::Result<core::OwnedBuffer> file = core::FileSystem::ReadFileBlocking(path.View(), core::MemTag::Asset);
    if (file.IsErr()) return core::MakeErr<core::OwnedBuffer>(file.error, "块读资产文件失败（显式上抛，不静默）");
    if (block.offset + block.length > file.value.size) { file.value.Free(); return core::MakeErr<core::OwnedBuffer>(kErrorAssetCorruptData, "块范围越界于实际文件（CorruptData 语义）"); }
    void* slice = core::MemAlloc(block.length, 16, core::MemTag::Asset);
    if (slice == nullptr) { file.value.Free(); return core::MakeErr<core::OwnedBuffer>(kErrorAssetOutOfMemory, "块切片缓冲分配失败"); }
    std::memcpy(slice, file.value.data + block.offset, block.length);
    file.value.Free();
    if (AssetContentHash(std::span<const u8>(static_cast<const u8*>(slice), block.length)) != block.checksum) {
        core::MemFree(slice);
        return core::MakeErr<core::OwnedBuffer>(kErrorAssetCorruptData, "块 checksum 校验失败（CorruptData 语义上抛——AS-3 分流，不静默）");
    }
    core::OwnedBuffer out;
    out.data = static_cast<u8*>(slice); out.size = block.length; out.tag = core::MemTag::Asset;
    return core::MakeOk(out);
}

core::Result<core::OwnedBuffer> ReadAssetBlob(ManifestHandle manifest, Guid guid) {
    core::ErrorCode err = core::kErrorOk;
    core::String path(core::MemTag::Temp, 0);
    const ManifestEntry* entry = ResolveEntryPath(manifest, guid, path, err);
    if (entry == nullptr) return core::MakeErr<core::OwnedBuffer>(err, "ReadAssetBlob 前置失败（句柄/索引/路径）");
    core::Result<core::OwnedBuffer> file = core::FileSystem::ReadFileBlocking(path.View(), core::MemTag::Asset);
    if (file.IsErr()) return core::MakeErr<core::OwnedBuffer>(file.error, "整资产文件读取失败（显式上抛，不静默）");
    if (file.value.size != entry->length) { file.value.Free(); return core::MakeErr<core::OwnedBuffer>(kErrorAssetCorruptData, "资产实际长度与清单登记不符（CorruptData 语义）"); }
    if (AssetContentHash(std::span<const u8>(file.value.data, file.value.size)) != entry->contentHash) {
        file.value.Free();
        return core::MakeErr<core::OwnedBuffer>(kErrorAssetCorruptData, "资产 hash 校验失败（CorruptData 语义上抛——AS-3 分流，不静默）");
    }
    return core::MakeOk(std::move(file.value)); // 所有权一次性移交（AS-3 迁移/解码链）
}

// ---- .guid 元文件读写（[IO]；单行文本 = "<guid32> <chk16>"，PS-3 方案 A）------
core::Result<Guid> ReadGuidMeta(std::string_view path) {
    core::Result<core::OwnedBuffer> file = core::FileSystem::ReadFileBlocking(path, core::MemTag::Temp);
    if (file.IsErr()) return core::MakeErr<Guid>(file.error, ".guid 元文件读取失败（显式上抛，不静默）");
    BufferGuard guard{std::move(file.value)};
    const std::string_view text(reinterpret_cast<const char*>(guard.buffer.data), guard.buffer.size);
    std::string_view toks[3];
    if (Tokenize(text, toks, 3) != 2)
        return core::MakeErr<Guid>(kErrorAssetCorruptData,
                                   ".guid 文本损坏（期望单行 guid32 chk16）——禁止改 .guid 修复（详设 §7 禁令）");
    core::Result<Guid> parsed = GuidFromString(toks[0]);
    if (parsed.IsErr())
        return core::MakeErr<Guid>(kErrorAssetCorruptData, ".guid Guid 文本非法——禁止改 .guid 修复（详设 §7 禁令）");
    u64 expected = 0; if (!ParseHex(toks[1], expected, true)) return core::MakeErr<Guid>(kErrorAssetCorruptData, ".guid 校验位文本非法");
    if (AssetContentHash(std::span<const u8>(reinterpret_cast<const u8*>(toks[0].data()), toks[0].size())) != expected)
        return core::MakeErr<Guid>(kErrorAssetCorruptData,
                                   ".guid 校验位不匹配（位翻转/误编辑）——禁止改 .guid 修复，失败显式上抛（详设 §7 禁令）");
    return core::MakeOk(parsed.value);
}

core::ErrorCode WriteGuidMeta(std::string_view path, Guid guid) {
#ifndef NDEBUG
    // 写面单线程断言（详设 §8 并发行：WriteGuidMeta 并发调用拒绝）。
    static std::atomic<bool> writeBusy{false};
    KASSERT(!writeBusy.exchange(true), "WriteGuidMeta 并发调用拒绝（写面单线程契约）");
    struct BusyReset {
        ~BusyReset() { writeBusy.store(false); }
    } busyReset;
#endif
    const FixedStr16 text = GuidToString(guid); // AS-1 文本规范产出（ASSET-R01 往返闭环）
    char line[kGuidTextLength + 1 + 16 + 1];
    std::memcpy(line, text.text, kGuidTextLength);
    line[kGuidTextLength] = ' ';
    WriteHex16(line + kGuidTextLength + 1,
               AssetContentHash(std::span<const u8>(reinterpret_cast<const u8*>(text.text), kGuidTextLength)));
    line[kGuidTextLength + 17] = '\n';
    return core::FileSystem::WriteFileBlocking(
        path, std::span<const u8>(reinterpret_cast<const u8*>(line), sizeof(line)));
}

// ---- Init 扫描（[IO]；扫描根 = AssetsRoot 具象化；AS-11 编排消费，§3 零留存）----
namespace {

// GuidIndex 移交装载（MemAlloc 单块 + 拷贝；本叶零留存——扫描缓冲即焚）。
core::Result<GuidIndex> MoveOutGuidIndex(const core::Vector<Guid>& guids) {
    GuidIndex out;
    if (guids.Size() == 0) return core::MakeOk(out); // 空索引合法（空包/空目录）
    void* raw = core::MemAlloc(guids.Size() * sizeof(Guid), core::ContainerAlign<Guid>(), core::MemTag::Asset); // 主会话直修（gate）：alignof(Guid)=8 < kMinAlign=16 → ContainerAlign 口径
    if (raw == nullptr) return core::MakeErr<GuidIndex>(kErrorAssetOutOfMemory, "GuidIndex 移交缓冲分配失败");
    std::memcpy(raw, const_cast<core::Vector<Guid>&>(guids).Data(), guids.Size() * sizeof(Guid)); // R-S5 缝适配（同上）
    out.guids = static_cast<Guid*>(raw); out.count = guids.Size();
    return core::MakeOk(out);
}

// 清单在席扫描（Dev 重建位 / Shipping 索引构建共用解析入口）。
core::ErrorCode ScanFromManifest(std::string_view root, RegistryScanMode mode, core::Vector<Guid>& guids) {
    ManifestState state;
    if (core::ErrorCode err = ParseManifest(root, state); err != core::kErrorOk) return err; // §5 不降级
    core::String nameBuf(core::MemTag::Temp, 0), pathBuf(core::MemTag::Temp, 0), assetBuf(core::MemTag::Temp, 0);
    // pathBuf = <file>.guid 元文件路径（恒定）；assetBuf = 资产文件路径（仅重建分支读源）。
    // DEF-1 返修（tw-asset-persistence 回传）：重建写目标必须为 .guid 元文件——资产文件
    // 是只读数据源（§3 禁写穿透；原实现 pathBuf 复用致 WriteGuidMeta 覆盖资产本体）。
    // R-S5 缝适配（主会话直修，同 registry 先例）：core::Vector 无 const Data() 读
    // 通道（containers.hpp:77）——const 读侧 const_cast 承接（Data() noexcept 零副
    // 作用安全域）；Core 扩面后回归直读（guardian #11 回填锚）。
    const ManifestEntry* entries = const_cast<core::Vector<ManifestEntry>&>(state.entries).Data();
    for (u64 i = 0; i < state.entries.Size(); ++i) {
        const ManifestEntry& entry = entries[i];
        if (mode == RegistryScanMode::Shipping) {
            if (!guids.Push(entry.guid)) return kErrorAssetOutOfMemory; // 清单为唯一真值，不重建（§5）
            continue;
        }
        if (!nameBuf.Assign(entry.fileName.View()) || !nameBuf.Append(".guid") ||
            !JoinPath(root, nameBuf.View(), pathBuf))
            return kErrorAssetOutOfMemory;
        const core::Result<core::FileInfo> metaInfo = core::FileSystem::QueryFileInfo(pathBuf.View());
        if (!metaInfo.IsErr() && !metaInfo.value.isDir) {
            const core::Result<Guid> meta = ReadGuidMeta(pathBuf.View());
            if (meta.IsErr()) return meta.error; // 校验位不匹配/损坏 → CorruptData 链上抛（§5）
            if (!GuidEquals(meta.value, entry.guid))
                core::Log(core::LogLevel::Warn, kChannel,
                          "开发期 .guid 与清单登记 Guid 不一致（file={}）——采用元文件值（偏差提示）", entry.fileName.View());
            if (!guids.Push(meta.value)) return kErrorAssetOutOfMemory;
        } else if (!JoinPath(root, entry.fileName.View(), assetBuf)) {
            return kErrorAssetOutOfMemory; // 开发期 .guid 缺失重建位（详设 §8 显式提示路径）
        } else {
            core::Result<core::OwnedBuffer> asset = core::FileSystem::ReadFileBlocking(assetBuf.View(), core::MemTag::Temp);
            if (asset.IsErr()) return asset.error; // 重建数据源失败 → 显式上抛（零静默降级）
            BufferGuard assetGuard{std::move(asset.value)};
            const Guid rebuilt = GenerateGuidFromContent(std::span<const std::byte>(reinterpret_cast<const std::byte*>(assetGuard.buffer.data), assetGuard.buffer.size));
            if (!GuidEquals(rebuilt, entry.guid)) return kErrorAssetCorruptData; // 内容哈希与清单不一致 = 数据面破坏
            if (core::ErrorCode err = WriteGuidMeta(pathBuf.View(), rebuilt); err != core::kErrorOk) return err; // 写 <file>.guid 元文件（DEF-1 返修：资产文件逐字节不动）
            core::Log(core::LogLevel::Warn, kChannel, "开发期 .guid 缺失重建（详设 §8 显式提示路径）：file={}",
                      entry.fileName.View());
            if (!guids.Push(rebuilt)) return kErrorAssetOutOfMemory;
        }
    }
    return core::kErrorOk;
}

// 清单缺席：纯 .guid 元文件枚举（ListDirectory 字节块布局见 core/platform.hpp §2.2）。
core::ErrorCode ScanGuidFilesOnly(std::string_view root, core::Vector<Guid>& guids) {
    core::Result<core::OwnedBuffer> listing = core::FileSystem::ListDirectory(root, core::MemTag::Temp);
    if (listing.IsErr()) return listing.error;
    BufferGuard guard{std::move(listing.value)};
    const u8* cursor = guard.buffer.data;
    const u8* end = cursor + guard.buffer.size;
    if (guard.buffer.size < sizeof(core::u32)) return kErrorAssetCorruptData;
    core::u32 count = 0;
    std::memcpy(&count, cursor, sizeof(core::u32));
    cursor += sizeof(core::u32);
    for (core::u32 i = 0; i < count && cursor + 17 <= end; ++i) {
        cursor += 16; // size/mtime 字段直通跳过（本扫描不消费）
        const u8 isDir = *cursor++;
        core::u32 nameLen = 0;
        std::memcpy(&nameLen, cursor, sizeof(core::u32));
        cursor += sizeof(core::u32);
        if (cursor + nameLen > end) return kErrorAssetCorruptData; // 目录枚举块损坏（Core 契约布局破坏）
        const std::string_view name(reinterpret_cast<const char*>(cursor), nameLen);
        cursor += nameLen;
        if (isDir != 0 || name.size() <= 5 || name.substr(name.size() - 5) != ".guid") continue;
        core::String path(core::MemTag::Temp, 0);
        if (!JoinPath(root, name, path)) return kErrorAssetOutOfMemory;
        const core::Result<Guid> meta = ReadGuidMeta(path.View());
        if (meta.IsErr()) return meta.error; // 校验位不匹配/损坏 → 显式上抛（零静默降级）
        if (!guids.Push(meta.value)) return kErrorAssetOutOfMemory;
    }
    return core::kErrorOk;
}

} // namespace

core::Result<GuidIndex> ScanGuidRegistry(RegistryScanMode mode) {
    const std::string_view root = core::Paths::AssetsRoot(); // [Any]；扫描根具象化（详设 §4.1）
    if (root.empty()) return core::MakeErr<GuidIndex>(kErrorAssetInvalidParam, "AssetsRoot 为空——扫描根未定位");
    core::Vector<Guid> guids(core::MemTag::Asset, 0);
    core::String manifestPath(core::MemTag::Temp, 0); // 临时串分开声明（Init 编排持有量小）
    if (!JoinPath(root, kManifestFileName, manifestPath))
        return core::MakeErr<GuidIndex>(kErrorAssetOutOfMemory, "扫描清单路径承载失败");
    const core::Result<core::FileInfo> info = core::FileSystem::QueryFileInfo(manifestPath.View());
    core::ErrorCode err = core::kErrorOk;
    if (info.IsOk() && !info.value.isDir) {
        err = ScanFromManifest(root, mode, guids); // Dev 重建位 / Shipping 索引构建
    } else if (mode == RegistryScanMode::Shipping) {
        return core::MakeErr<GuidIndex>(kErrorAssetNotFound, "发布期清单缺失——Init 失败（详设 §5，不降级）");
    } else {
        err = ScanGuidFilesOnly(root, guids); // 清单缺席：纯 .guid 元文件枚举（重建位无数据源，§5 注记）
    }
    if (err != core::kErrorOk) return core::MakeErr<GuidIndex>(err, "Init 扫描失败（显式上抛，AS-11 编排终止链）");
    return MoveOutGuidIndex(guids); // 移交后本叶零留存（§3）
}

// ---- GuidIndex 移交面（[Any]；MemFree 幂等，OwnedBuffer 先例同口径）-----------
void GuidIndex::Free() noexcept {
    core::MemFree(guids);
    guids = nullptr;
    count = 0;
}

} // namespace engine::asset
