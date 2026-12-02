// =============================================================================
// Asset 错误码唯一定义点（模块级契约头；维护者 = AS-11 facade 叶——scene_errors.h
// 唯一定义点模式先例。编号增补须经 Core §7 分段登记表 + ARB 流程，禁止任何叶
// 私增编号；本头落位后各叶镜像常量降级 include 承接，禁止两处真值）。
// 落位裁定（主会话 2026-12-02，asset-C 波次前统一裁定——pipeline_status #M12/#M14
// 撞号消弊 + orchestrator asset_errors.h 裁定建议执行）：asset-C 三叶交付暴露
// 0x0005 段四处镜像互撞（registry 0002/0004/0007/0008 自拟 vs persistence 000A
// vs migrator 0007/0008 vs eviction 000A），据 docs/core_module_detailed_design.md
// §2.2 冻结分段登记表归一如下。
// Asset 段 0x0005_xxxx（Core §7 终态，0001~0009 逐条有据）：
//   0001 NotFound        —— Guid 未登记/资源缺失（persistence/transition 复用声明）
//   0002 CorruptData     —— checksum/校验位失败（原 persistence 000A 申请记法撤销，
//                           归位 Core §7 终态）
//   0003 VersionMismatch —— 清单/schema 版本不支持
//   0004 DependencyCycle —— 依赖环整链取消（ASSET-R04）
//   0005 DecodeFailed    —— 解码失败 + 原始错误上下文（API-R04；gpu_assembly
//                           D-G2 升格终态裁定同源）
//   0006 UploadFailed    —— 上传失败（RAHI OOM；AS-5 详设 §2/§5 给定）
//   0007 MigratorMissing —— 迁移链缺失（AS-7 详设冻结指定）
//   0008 MigrationFailed —— 链完整执行失败（AS-7 详设冻结指定）
//   0009 NotChunked      —— 非分块资产请求块表/块表不可用【W-A2 决议 A，
//                           BATCH3-WA-EDGZ-20261129 归档】
// Asset 叶专属申请记法（Core §7 无适用语义；自 000A 起顺位承接，guardian 闸门
// 待批批注——batch 后归档 Core §7 增补通道）：
//   000A EvictFailed        —— 驱逐执行失败：evictor 钩子不可用/Destroy 投递失败
//                              （AS-4 详设 §5；Record 保持 Evicting 待重试，账本未出账）
//   000B StateConflict      —— Transition from 不匹配/CAS 失败/失效票据（AS-2）；
//                              原镜像 0002 弃用——0002 = CorruptData Core §7 终态
//   000C TypeDuplicateName  —— 类型名全局唯一冲突（AS-2）；原镜像 0007 弃用——
//                              0007 = MigratorMissing Core §7 终态
//   000D TypeBudgetInvalid  —— share 越界/合计越顶（AS-2）；原镜像 0008 弃用——
//                              0008 = MigrationFailed Core §7 终态
//   000E TypeInvalidParam   —— 类型名非法/超长/类型表容量耗尽（AS-2）；原镜像
//                              0004 弃用——0004 = DependencyCycle Core §7 终态
// Core 通用段复用镜像（0x0001_xxxx，Core §2.2 通用段；Asset 前缀名承载先例）：
//   0x0001'0001 OutOfMemory / 0x0001'0002 InvalidParam
// =============================================================================
#pragma once
#include "core/base_types.hpp"

namespace engine::asset {

// ---- Core 通用段复用镜像 -------------------------------------------------------
inline constexpr core::ErrorCode kErrorAssetOutOfMemory  = 0x0001'0001;
inline constexpr core::ErrorCode kErrorAssetInvalidParam = 0x0001'0002;

// ---- Asset 段 0x0005：Core §7 终态（0001~0009）--------------------------------
inline constexpr core::ErrorCode kErrorAssetNotFound        = 0x0005'0001;
inline constexpr core::ErrorCode kErrorAssetCorruptData     = 0x0005'0002;
inline constexpr core::ErrorCode kErrorAssetVersionMismatch = 0x0005'0003;
inline constexpr core::ErrorCode kErrorAssetDependencyCycle = 0x0005'0004;
inline constexpr core::ErrorCode kErrorAssetDecodeFailed    = 0x0005'0005;
inline constexpr core::ErrorCode kErrorAssetUploadFailed    = 0x0005'0006;
inline constexpr core::ErrorCode kErrorAssetMigratorMissing = 0x0005'0007;
inline constexpr core::ErrorCode kErrorAssetMigrationFailed = 0x0005'0008;
inline constexpr core::ErrorCode kErrorAssetNotChunked      = 0x0005'0009;

// ---- Asset 段 0x0005：叶专属申请记法（guardian 待批批）--------------------------
inline constexpr core::ErrorCode kErrorAssetEvictFailed       = 0x0005'000A;
inline constexpr core::ErrorCode kErrorAssetStateConflict     = 0x0005'000B;
inline constexpr core::ErrorCode kErrorAssetTypeDuplicateName = 0x0005'000C;
inline constexpr core::ErrorCode kErrorAssetTypeBudgetInvalid = 0x0005'000D;
inline constexpr core::ErrorCode kErrorAssetTypeInvalidParam  = 0x0005'000E;
inline constexpr core::ErrorCode kErrorAssetCancelled         = 0x0005'000F;

}  // namespace engine::asset
