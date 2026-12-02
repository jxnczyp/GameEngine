// =============================================================================
// Asset/asset·guid 叶（AS-1 GUID 基元）：公共契约头
// 详设路径：docs/asset/guid_detailed_design.md（v1.0，评审通过+冻结落卷 2026-11-29，
//           批次 3；sha256 前16位 2b05ef2f528d947b）
// 契约锚点：asset 模块详设 §2.1（Guid/文本往返逐字）/ §7 GUID 稳定性（哈希生成幂等）；
//           宪法 ASSET-R01（资源引用一律 Guid 文本）/ DEP-R08（第三方白名单不含本叶）/
//           API-R04（错误不静默）/ THR-R01（线程标注）
// 冻结面：Guid 16B POD 布局与 Null 常量值、FixedStr16 文本格式（32 小写 hex，无分隔符）、
//         全组纯函数语义 —— 文本往返/生成算法为 .guid 固化与导入幂等的共同根基，
//         任何算法/格式变更 = 破坏既有 .guid，属破坏性变更走仲裁（详设 §2/§3）。
// Guid 唯一定义点注记：本叶详设口径 = 模块级契约头（asset_guid.h）；当前磁盘状态为
//         v1-frozen 门面 asset/asset.h 已先行承载 Guid/Null（scene-B 簇编译解锁落位，
//         逐字同详设 §2.1）——本头经 include 承接该唯一定义点，禁止重复定义（ODR 纪律），
//         偏差（guid.hpp vs asset_guid.h 物理落位）已报主会话登记。
// FixedStr16 承载注记：Core 侧 FixedStr16 契约头尚未落位（上游叶未实现），按 v1.7
//         并行派发口径以详设指定名在本命名空间承载 16B Guid 文本值类型；Core 落位后
//         切换为别名（内部改动，接口面/文本格式不变）。
// 线程：全组 [Any]（零状态纯函数，无共享可变态；并发同输入结果逐字节一致 = 幂等红线）。
// 合规：零第三方 include（DEP-R08）；零文件 IO/线程/时钟/随机源（幂等纯函数红线）；
//       零 RAHI/Math/Profiler/Scene 等符号（详设 §1.4 禁止清单）；零堆分配（MEM-R05）。
// =============================================================================
#pragma once

#include "asset/asset.h"
#include "core/base_types.hpp"

#include <cstddef>
#include <span>
#include <string_view>
#include <type_traits>

namespace engine::asset {

// ---- 错误码（复用 Core 通用段 InvalidParam 语义，详设 §2：不私增 0x0005 段）----
// 分段登记表宿主 = core base_types 叶（0x0001_0002 权威值）；镜像常量先例 =
// binser.hpp kErrorCoreInvalidParam / rahi_abi.h kErrorRhiInvalidParam /
// scene_hierarchy.h InvalidParam（避免全叶拉入 binser 实现头）。
inline constexpr core::ErrorCode kErrorGuidInvalidParam = 0x0001'0002;

// ---- Guid 文本形式载体 FixedStr16（v1-frozen 格式权威，ASSET-R01）--------------
// 16 字节 Guid → 恰好 32 个小写 hex 字符、无分隔符、零分配 POD 值类型。
struct FixedStr16 {
    static constexpr std::size_t kLength = 32;

    char text[kLength] = {};

    [[nodiscard]] const char* data() const noexcept { return text; }                       // [Any]
    [[nodiscard]] constexpr std::size_t size() const noexcept { return kLength; }          // [Any]
    [[nodiscard]] std::string_view View() const noexcept { return {text, kLength}; }       // [Any]
};

[[nodiscard]] constexpr bool operator==(const FixedStr16& a, const FixedStr16& b) noexcept {
    for (std::size_t i = 0; i < FixedStr16::kLength; ++i) {
        if (a.text[i] != b.text[i]) {
            return false;
        }
    }
    return true;
} // operator!= 经 C++20 相等运算符重写合成

// ---- 文本往返（v1-frozen，详设 §2.1 逐字）--------------------------------------
// [Any] O(1) 零分配：输出 32 小写 hex 字符（"0123456789abcdef0123456789abcdef" 形式）。
// Null 合法输入（"000...0" 可往返）；调试日志/序列化高频路径（§6 热点）。
[[nodiscard]] FixedStr16 GuidToString(Guid guid) noexcept;

// [Any] 严格 32 hex 校验：大小写均接受，输出统一小写规范化；长度≠32 / 非 hex 字符 /
// 空串 → Result 失败（Core 通用段 InvalidParam 语义），不静默返回 Null（§5：防 Null
// 误吞真实错误）。消费方 = AS-9 清单解析 / 开发期输入。
[[nodiscard]] core::Result<Guid> GuidFromString(std::string_view text) noexcept;

// ---- Null 语义谓词（v1-frozen）-------------------------------------------------
// [Any] Null 判定（拒绝语义归 AS-11/AS-2，本叶只提供谓词）。constexpr inline 纯函数。
[[nodiscard]] constexpr bool IsNull(Guid guid) noexcept { return guid.hi == 0 && guid.lo == 0; }

// [Any] 相等判定；Null 参与：Null==Null 为真。constexpr inline 纯函数。
[[nodiscard]] constexpr bool GuidEquals(Guid a, Guid b) noexcept {
    return a.hi == b.hi && a.lo == b.lo;
}

// ---- 导入期内容哈希生成（v1-evolving；仅 AS-10/assetc 消费）---------------------
// [Any]（工具线程安全）O(n) 纯函数：相同 content 必产相同 Guid（幂等红线，§7）；
// 空 content 合法（产确定值）；值域排除 Guid::Null（恰为 Null 时确定性单次偏移，
// 偏移规则冻结于实现注释，详设 §3 ③——算法升级 = 破坏既有 .guid，走仲裁）。
// 输入 span 只读借用，返回后调用方不得再解引用（§3 所有权约束）。
[[nodiscard]] Guid GenerateGuidFromContent(std::span<const std::byte> content) noexcept;

// ---- ABI/布局静态断言（05 §2.4 锚定：16B POD 值语义）---------------------------
static_assert(sizeof(Guid) == 16 && alignof(Guid) == 8 &&
                  std::is_trivially_copyable_v<Guid>,
              "Guid 契约：16 bytes POD 值语义（详设 §2.1 v1-frozen）");
static_assert(sizeof(FixedStr16) == FixedStr16::kLength,
              "FixedStr16 契约：恰 32 字节文本载荷，无填充（详设 §2.1）");
static_assert(IsNull(Guid::Null()) && GuidEquals(Guid::Null(), Guid{0, 0}),
              "Null 常量契约：{0, 0}（详设 §2.1 v1-frozen）");

} // namespace engine::asset
