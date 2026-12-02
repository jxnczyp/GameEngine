// =============================================================================
// Asset/asset·importers 叶（AS-10 导入器）：工具侧导入编排支撑库 公共契约头
// 详设路径：docs/asset/importers_detailed_design.md（v1.0，评审通过+冻结落卷
//           2026-11-29 批次 3；sha256 前16位 a29b98b3fa0851bd）
// 契约锚点：asset 模块详设 §1.3（tinygltf 目录边界）/ §7 GUID 稳定性段 /
//           §6 压测（导入器幂等）/ §2.3 memoryBudgetShare 离线决策来源侧；
//           宪法 DEP-R08（tinygltf 限本叶目录与 tools/）/ ASSET-R01 / DEP-R12；
//           硬性边界 = 零运行时入边（运行时叶 AS-2~AS-8/AS-11 禁止 include 本叶，
//           依赖方向单向：仅本叶→AS-1/AS-9）。
// 消费方 = tools/assetc（工具进程）；零运行时消费方（§1.4 跨运行时叶禁令）。
// 本头签名全部 v1-evolving/internal（不进 ABI 冻结面；asset.h 不聚合本叶签名）。
// 线程（THR-R01）：无运行时线程契约——工具进程内同步执行；触盘面 [IO]（与 AS-9
//           读/写面及 Core FileSystem 阻塞原语同口径，调用线程须为登记 IO 线程，
//           assetc 装配期经 platform_detail::MarkCurrentThreadAsIO 登记）；
//           纯决策面 [Any]。实现体无共享可变态（多资产并行导入由 assetc 编排，
//           §8 并发用例 TSAN 干净）。
// 所有权（详设 §3）：ImportOutput.runtimeFormat 一次性移交调用方（OwnedBuffer 值
//           语义，析构即归还 MemTag=Asset 账面）；ImportDesc.outputPath 为借用
//           （仅调用期有效）；会话级生命周期，无跨会话缓存（幂等红线——任何会话间
//           缓存都可能引入非确定性）。
// 幂等红线（详设 §6 硬指标）：同源输入字节 → 同输出字节 → 同 Guid；输出零时间戳/
//           随机源/地址渗入；Debug 双跑 diff 断言（IM-3 方案 A）落实现体。
// 【缺陷候选登记（交付报告同源）】
//   ① GUID 碰撞告警（详设 §5"同 Guid 不同源路径名"）需跨会话 (Guid→源路径) 账本，
//     与 §3"无进程级运行时状态/无跨会话缓存"禁令冲突 → 告警归 assetc 编排侧
//     （本叶产出已含 guid 要素供编排层比对），本叶不建进程级状态。
//   ② .guid 固化失败的"已写格式文件回滚删除"（详设 §5）缺平台删除原语
//     （FileSystem 无 DeleteFileBlocking）→ 现行口径 = 具名诊断上抛，申请
//     platform 增补删除原语（记法上报主会话，guardian 闸门）。
// =============================================================================
#pragma once

#include "asset/asset.h"
#include "core/base_types.hpp"
#include "core/platform.hpp"

#include <span>
#include <string_view>

namespace engine::asset {

// ---- 单会话诊断容量（v1-evolving 具象化：详设 §2"诊断累积缓冲（会话内）"以输出
//      值内联定长数组承载，零堆；满载置 diagnosticsTruncated 具名标记——§8 边界
//      用例"诊断缓冲满载截断"的观测位）------------------------------------------
inline constexpr core::u32 kMaxImportDiagnostics = 16;

// ---- 导入目标类型（ImportDesc.targetType 值域；v1-evolving 只增）--------------
enum class ImportTargetType : core::u8 { Ktex = 0, Kmesh = 1, Kmat = 2, Kanim = 3 };

// ---- 纹理像素格式登记（导入器侧离线决策元数据；运行时只按元数据执行——非 AS-9
//      schema 定义权，布局字段归 TextureImportMeta v1-evolving 只增）------------
enum class TexturePixelFormat : core::u8 { R8G8B8A8 = 0 };

// ---- 离线纹理决策元数据（详设 §1.2/§2.3 来源侧：mip 链/格式/压缩离线决策）----
struct TextureImportMeta {
    core::u32 width = 0;
    core::u32 height = 0;
    core::u32 mipCount = 0; // 满链 = floor(log2(max(w,h))) + 1（0 级/满级边界由调用方裁剪）
    TexturePixelFormat format = TexturePixelFormat::R8G8B8A8;
    bool srgb = false;
    core::u8 compressMode = 0; // 0 = 无压缩（v1 占位；压缩位随离线决策演进只增）
};

// ---- 导入描述（v1-evolving：字段只增）----------------------------------------
struct ImportDesc {
    ImportTargetType targetType = ImportTargetType::Ktex;
    TextureImportMeta textureDecide{}; // 人工终审覆写入口（hasTextureDecide=true 时生效）
    bool hasTextureDecide = false;
    std::string_view outputPath; // 借用（仅调用期有效）：非空 = 写运行时格式文件 +
                                 // .guid 固化（详设 §4 时序）；空 = 仅移交缓冲，
                                 // 写盘义务归工具侧编排（详设 §3）
};

// ---- 结构化导入诊断（IM-5 方案 A：assetc UI 可编程消费；消息 192 截断保留头部
//      语义段——D-4 同族截断规则；code 复用 Core/Asset 段既有编号，禁私增）--------
struct ImportDiagnostic {
    core::ErrorCode code = 0;
    core::u32 messageSize = 0;
    char message[192] = {};

    [[nodiscard]] std::string_view View() const noexcept { return {message, messageSize}; }
};

// ---- 导入产出（§2 契约类型具象化：diagnostics 以会话内定长数组内联承载，span 经
//      Diagnostics() 取用——禁止把 span 缓存超出本对象生命周期）------------------
struct ImportOutput {
    core::OwnedBuffer runtimeFormat; // Tag=Asset；按 AS-9 asset_formats.h 契约头布局
                                     // 写出；一次性移交调用方（值语义析构归还）
    Guid guid{};                     // GenerateGuidFromContent(runtimeFormat)（AS-1，幂等）
    core::u32 guidMetaPathSize = 0;
    char guidMetaPath[384] = {};     // outputPath 非空时 = outputPath + ".guid"（AS-9 固化落点）
    ImportDiagnostic diagnostics[kMaxImportDiagnostics] = {};
    core::u32 diagnosticCount = 0;
    bool diagnosticsTruncated = false;

    // [Any] 会话诊断视图（元素序 = 产生序）
    [[nodiscard]] std::span<const ImportDiagnostic> Diagnostics() const noexcept {
        return {diagnostics, diagnosticCount};
    }
};

// ---- 导入编排入口（[IO] 同步）：Ktex → ImportTexture，Kmesh/Kmat/Kanim → ImportGltf；
//      失败 = 具名诊断上抛（API-R04 不静默），不产半成品文件（写盘前全量校验）----
[[nodiscard]] core::Result<ImportOutput> ImportSource(std::string_view srcPath, const ImportDesc& desc);

// [IO] glTF 2.0 源 → .kmesh/.kmat/.kanim 转换编排（详设 §1.2；tinygltf 解析面限
//      本叶——DEP-R08；v1 以叶内自足最小解析承载，引入后经内部缝替换，接口面不变）
[[nodiscard]] core::Result<ImportOutput> ImportGltf(std::string_view srcPath, const ImportDesc& desc);

// [IO] stb 编码图像源 → .ktex（经 AS-6 解码核库形式——IM-1 方案 A 缝：
//      src/asset/decode_internal.hpp 解码核接口，guardian 边集登记待批）
[[nodiscard]] core::Result<ImportOutput> ImportTexture(std::string_view srcPath, const ImportDesc& desc);

// ---- GUID 生成/固化桥（AS-1/AS-9 原语编排；详设 §2）---------------------------
// [IO] GenerateGuidFromContent（AS-1）→ WriteGuidMeta（AS-9，outputPath 即 .guid
//      元文件路径）；同 content 恒同 Guid（幂等红线）；固化失败 = 具名错误码上抛。
[[nodiscard]] core::Result<Guid> GenerateAndSolidify(std::string_view outputPath,
                                                     std::span<const core::u8> content);

// ---- 离线决策执行位（详设 §1.2/§2.3 来源侧；运行时只按元数据执行）--------------
// [IO] mip 链/格式/压缩离线决策：源解码探察 → 元数据产出（memoryBudgetShare 离线
//      决策来源侧配套）；失败 = 解码失败链具名上抛。
[[nodiscard]] core::Result<TextureImportMeta> OfflineTextureDecide(std::string_view srcPath);

// [Any] memoryBudgetShare 离线建议值（人工终审后入 ResourceTypeDesc——非自动生效，
//      详设 §2"离线建议"口径）；未知类型 → 0（调用方终审兜底）。
[[nodiscard]] float OfflineBudgetShareSuggest(ImportTargetType type) noexcept;

// ---- 迁移器首版产出（与 AS-7 方案 B 时序对齐；v1 格式随导入器落地）--------------
// 初版布局经 AS-9 契约头登记（非 schema 定义权——本叶按契约头写出）：产出 = 对应
// 子格式 VersionedAssetHeader 模板块（magic/schemaId/vCurrent/flags=0，AS-9 常量）；
// 未知 schemaId → InvalidParam 具名上抛（登记表 = asset/persistence.hpp）。
struct FirstVersionArtifact {
    core::u32 schemaId = 0;
    core::u32 version = 0;
    core::OwnedBuffer headerTemplate; // 16B 模板块（Tag=Asset；一次性移交调用方）
};

[[nodiscard]] core::Result<FirstVersionArtifact> EmitFirstVersionSchema(core::u32 schemaId);

} // namespace engine::asset
