// =============================================================================
// RAHI-6 交换链 · internal 头（叶子内部消费面）
// 详设路径：docs/rahi/swapchain_detailed_design.md（v1.1，已冻结落卷 2026-11-29）
// 层内边集（权威）：{RAHI-6→RAHI-1, RAHI-6→RAHI-2}——本头仅依赖 abi/backend/
// device_internal/resource_internal + Core（事件总线）。
// 处置/执行切分（GPU-R06）：Outdated/SurfaceLost 处置策略归本叶；Present 执行与
// 重建执行经接缝下沉；原始结果由 RAHI-4 经 PresentRaw_Consume 上行（4→6 合法边）。
// MemTag：重试状态机/计数器/事件载荷暂存 Tag=RAHI（R-ARB-6，MEM-R01）。
// =============================================================================

#pragma once

#include "rahi/rahi_abi.h"
#include "rahi_backend.h"
#include "rahi_device_internal.h"
#include "rahi_resource_internal.h"

namespace engine::rahi {

// ---- 装配钩子（RAHI-1 触发；详设 §4.1：初始 surface/swapchain 创建）----------
// SurfaceLost 初始失败 → 返回错误（Result 原始失败，不重试——详设 §5）
core::ErrorCode Swapchain_Init(RhiDevice* device, const AssembleContext& ctx);
void Swapchain_Teardown(RhiDevice* device);

// ---- RAHI-4 消费面 ------------------------------------------------------------
void Swapchain_PresentRaw_Consume(RhiDevice* device, PresentRaw raw); // 唯一上报消费点
[[nodiscard]] BackendSwapchainRef Swapchain_CurrentRef(RhiDevice* device); // Present 执行目标
[[nodiscard]] u32 Swapchain_CurrentImageIndex(RhiDevice* device); // Acquire 配对索引
[[nodiscard]] bool Swapchain_RebuildFlag_Get(const RhiDevice* device); // RAHI-4 下帧消费

// ---- 公共 API 本叶实现 ---------------------------------------------------------
[[nodiscard]] bool RecreateSwapchain(RhiDevice* device);  // false = 待重试
[[nodiscard]] Result<TexHandle> AcquireBackbuffer(RhiDevice* device);

} // namespace engine::rahi
