// =============================================================================
// Asset/asset·guid 叶（AS-1 GUID 基元）：实现
// 详设路径：docs/asset/guid_detailed_design.md（v1.0，冻结落卷 2026-11-29，批次 3）
// 冻结算法（详设 §3 ③，升级走仲裁）：GenerateGuidFromContent = 对 content 的两次
//   独立域分隔 FNV-1a 64 哈希（hi/lo 各带域标签基值）+ splitmix64 终混
//   （分布质量：§6 哈希均匀性，支撑 AS-2 HashMap 摊还 O(1)）+ Null 逃逸确定性偏移。
// 合规自检：零第三方（DEP-R08）/ 零 IO·线程·时钟·随机源（幂等纯函数红线）/
//   零堆分配（MEM-R05）/ 零 RAHI·Math·Profiler·Scene 符号（§1.4）。
// =============================================================================
#include "asset/guid.hpp"

#include <cstdint>

namespace engine::asset {

namespace {

// ---- 域分隔哈希常量（全部冻结入详设 §3，改动 = 破坏既有 .guid，仲裁级）--------
inline constexpr core::u64 kFnvPrime = 0x0000'0100'0000'01b3ULL;
inline constexpr core::u64 kFnvOffsetBasis = 0xcbf2'9ce4'8422'2325ULL;
inline constexpr core::u64 kDomainTagHi = 0x04b6'f2d1'e3a9'c758ULL; // hi 域标签
inline constexpr core::u64 kDomainTagLo = 0x7d1a'3f8e'5c2b'9406ULL; // lo 域标签
inline constexpr core::u64 kNullEscapeXor = 0x9e37'79b9'7f4a'7c15ULL; // Null 逃逸偏移

// 单字节 FNV-1a 混入（确定性，无随机源——幂等红线）。
constexpr core::u64 FnvMix(core::u64 state, core::u8 byte) noexcept {
    return (state ^ static_cast<core::u64>(byte)) * kFnvPrime;
}

// splitmix64 终混：补足 FNV 低位雪崩，保证 128 位值域近似均匀（§6 哈希质量项）。
constexpr core::u64 Avalanche(core::u64 x) noexcept {
    x ^= x >> 30;
    x *= 0xbf58'476d'1ce4'e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d0'49bb'1331'11ebULL;
    x ^= x >> 31;
    return x;
}

constexpr char kHexLower[] = "0123456789abcdef";

// hex 半字节解析：数字/小写/大写均接受（详设 §2.1 大小写规范化口径）。
constexpr bool HexNibble(char c, core::u8& nibble) noexcept {
    if (c >= '0' && c <= '9') {
        nibble = static_cast<core::u8>(c - '0');
        return true;
    }
    if (c >= 'a' && c <= 'f') {
        nibble = static_cast<core::u8>(c - 'a' + 10);
        return true;
    }
    if (c >= 'A' && c <= 'F') {
        nibble = static_cast<core::u8>(c - 'A' + 10);
        return true;
    }
    return false;
}

} // namespace

// ---- GuidToString：MSB 优先逐半字节查表，32 小写 hex，零分配（§6 热点）--------
FixedStr16 GuidToString(Guid guid) noexcept {
    FixedStr16 out;
    std::size_t pos = 0;
    for (const core::u64 word : {guid.hi, guid.lo}) {
        for (int shift = 60; shift >= 0; shift -= 4) {
            out.text[pos++] = kHexLower[(word >> shift) & 0xFu];
        }
    }
    return out;
}

// ---- GuidFromString：严格 32 hex；失败显式上抛不静默（§5，防 Null 误吞错误）----
core::Result<Guid> GuidFromString(std::string_view text) noexcept {
    if (text.size() != FixedStr16::kLength) {
        return core::MakeErr<Guid>(kErrorGuidInvalidParam,
                                   "guid GuidFromString 长度非 32 hex 字符（详设 §2.1 严格校验）");
    }
    core::u64 words[2] = {0, 0};
    for (std::size_t i = 0; i < text.size(); ++i) {
        core::u8 nibble = 0;
        if (!HexNibble(text[i], nibble)) {
            return core::MakeErr<Guid>(kErrorGuidInvalidParam,
                                       "guid GuidFromString 含非 hex 字符（分隔符/空白拒绝，详设 G-2 口径 A）");
        }
        core::u64& word = words[i < 16 ? 0 : 1]; // 前 16 字符 → hi，后 16 → lo
        word = (word << 4) | static_cast<core::u64>(nibble);
    }
    return core::MakeOk(Guid{words[0], words[1]}); // "000...0" → Guid::Null（可往返）
}

// ---- GenerateGuidFromContent：双域单遍哈希 + 终混 + Null 逃逸（幂等根基，§3）----
Guid GenerateGuidFromContent(std::span<const std::byte> content) noexcept {
    core::u64 hi = kFnvOffsetBasis ^ kDomainTagHi;
    core::u64 lo = kFnvOffsetBasis ^ kDomainTagLo;
    for (const std::byte byte : content) { // 只读借用，单遍 O(n)（§6 吞吐口径）
        const auto value = static_cast<core::u8>(byte);
        hi = FnvMix(hi, value);
        lo = FnvMix(lo, value);
    }
    hi = Avalanche(hi);
    lo = Avalanche(lo);
    if (hi == 0 && lo == 0) {
        hi ^= kNullEscapeXor; // 值域排除 Null：确定性单次偏移（§3 ②，不破坏幂等）
    }
    return Guid{hi, lo};
}

} // namespace engine::asset
