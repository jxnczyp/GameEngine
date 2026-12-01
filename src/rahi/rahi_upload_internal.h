// =============================================================================
// RAHI-5 上传队列 · internal 头（叶子内部消费面）
// 详设路径：docs/rahi/upload_detailed_design.md（v1.0，已冻结落卷 2026-11-29）
// 层内边集（权威）：{RAHI-5→RAHI-2, RAHI-5→RAHI-4}——本头仅依赖 abi/backend/
// device_internal/resource_internal/command_internal + Core（Job/内存原语）。
// 回调上下文：当前契约 [Game] 提交点（R-ARB-5 登记）；单次触发保证；回调即失权
// （staging 指针于回调前归还池，§3.3）。
// staging 块池参数单一定义源（UPL-2 叶内参数；VK-6 只消费不下定义）。
// MemTag：staging 块池 Tag=RAHI（R-ARB-6）；上传载荷 MemTag 遵循调用方。
// =============================================================================

#pragma once

#include "rahi/rahi_abi.h"
#include "rahi_backend.h"
#include "rahi_command_internal.h"
#include "rahi_device_internal.h"
#include "rahi_resource_internal.h"

namespace engine::rahi {

// ---- staging 块池参数（UPL-2 单一定义源；执行侧 VK-6 经接缝消费）--------------
inline constexpr u64 kStagingBlockBytes = 1ull << 20; // 1MB 复用块（64B 对齐）
inline constexpr u32 kStagingBlockCount = 16;         // 常驻 16MB（≤64MB RAHI 预算内）

// ---- 装配钩子 -----------------------------------------------------------------
core::ErrorCode Upload_Init(RhiDevice* device, const AssembleContext& ctx);
void Upload_Teardown(RhiDevice* device);

// ---- [Game] 提交点（R-ARB-5 当前契约；runtime/App 编排调用）-------------------
// 流水线：未开始批次 → dst 校验 → TransferFace 录制提交（GPU-R02 衔接）
//         → 在途批次 fence 轮询 → staging 归还 → 完成回调（单次触发）
// 返回本提交点触发的回调数（状态翻转/计数只做，重活转 Job——GPU-R05）
[[nodiscard]] u32 Upload_SubmitPoint(RhiDevice* device);

// ---- RAHI-7 拉取面 ------------------------------------------------------------
[[nodiscard]] u32 Upload_QueueDepth(const RhiDevice* device);

} // namespace engine::rahi
