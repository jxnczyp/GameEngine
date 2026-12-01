// =============================================================================
// RAHI-3 帧槽与同步 · internal 头（叶子内部消费面）
// 详设路径：docs/rahi/framesync_detailed_design.md（v1.0，已冻结落卷 2026-11-29）
// 层内边集（权威）：{RAHI-3→RAHI-1, RAHI-3→RAHI-2}——本头仅依赖 abi/backend/
// device_internal/resource_internal + Core。**CPU 等待点语义不外泄**（详设 §1.3）。
// 帧尾安全队列：排空触发归本叶 FrameEnd（单向 3→2，数据归 RAHI-2）。
// MemTag：fence/semaphore 池等自有内存 Tag=RAHI（R-ARB-6，MEM-R01）。
// =============================================================================

#pragma once

#include "rahi/rahi_abi.h"
#include "rahi_backend.h"
#include "rahi_device_internal.h"
#include "rahi_resource_internal.h"

namespace engine::rahi {

// per-slot semaphore 对（Submit 消费；O(1) 获取）
struct SemaphorePair {
  GpuSemaphoreRef imageAvailable{}; // AcquireImage 等待信号
  GpuSemaphoreRef renderFinished{}; // Submit 信号 → Present 等待
};

// ---- 装配钩子（RAHI-1 触发；详设 §4.1）---------------------------------------
core::ErrorCode FrameSync_Init(RhiDevice* device, const AssembleContext& ctx);
void FrameSync_Teardown(RhiDevice* device);

// ---- 帧节拍（公共 FrameBegin/FrameEnd/FlushIdle 的本叶实现）-------------------
[[nodiscard]] FrameBeginResult FrameSync_FrameBegin(RhiDevice* device, u32 frameSlot);
void FrameSync_FrameEnd(RhiDevice* device);
[[nodiscard]] core::ErrorCode FrameSync_FlushIdle(RhiDevice* device); // THR-R09 白名单

// ---- RAHI-4 消费面（fence/semaphore 供给）-------------------------------------
[[nodiscard]] GpuFenceRef FrameSync_Fence_Get(RhiDevice* device, u32 frameSlot); // GPU-R04 校验
[[nodiscard]] SemaphorePair FrameSync_SemaphorePair_Acquire(RhiDevice* device, u32 frameSlot);
[[nodiscard]] bool FrameSync_Semaphore_NoOpBridge(const RhiDevice* device); // §5.4 退化标记

// ---- RAHI-7 拉取面（数据置备 = 拉取口径；FSY-2 顺序契约：排空之后置备）--------
[[nodiscard]] bool FrameSync_GpuStats_Dirty(const RhiDevice* device);
void FrameSync_ClearDirty(RhiDevice* device);
[[nodiscard]] f64 FrameSync_Timestamp_Frame_Get(const RhiDevice* device); // timestamp 结果供给

} // namespace engine::rahi
