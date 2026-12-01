// =============================================================================
// RAHI-4 命令录制与提交 · internal 头（叶子内部消费面）
// 详设路径：docs/rahi/command_detailed_design.md（v1.0，已冻结落卷 2026-11-29）
// 层内边集（权威）：{RAHI-4→RAHI-1, RAHI-4→RAHI-2, RAHI-4→RAHI-3, RAHI-4→RAHI-6}
// 授权名单登记点：CmdPipelineBarrierExplicit——allowed_callers=[RAHI.internal,
// Renderer.FrameGraph]（GPU-R03，ARB-D07 机读规则对账；运行时令牌校验）。
// MemTag：命令池/CmdBuffer 池内存 Tag=RAHI（R-ARB-6，MEM-R01）。
// =============================================================================

#pragma once

#include "rahi/rahi_abi.h"
#include "rahi_backend.h"
#include "rahi_device_internal.h"
#include "rahi_framesync_internal.h"
#include "rahi_resource_internal.h"
#include "rahi_swapchain_internal.h"

namespace engine::rahi {

// ---- 装配钩子（RAHI-1 触发；详设 §4.1）---------------------------------------
core::ErrorCode Command_Init(RhiDevice* device, const AssembleContext& ctx);
void Command_Teardown(RhiDevice* device);

// ---- 录制面 ------------------------------------------------------------------
// [Render] O(1) 池取；frameSlot ∈ [0, maxInFlightFrames)；跨 slot 取池 = 违规断言
[[nodiscard]] CmdBuffer* Command_Acquire(RhiDevice* device, QueueType queue, u32 frameSlot);

// ---- TransferFace（RAHI-5 上传流专用消费面；GPU-R02 衔接；独立入口便于断言）
[[nodiscard]] CmdBuffer* Command_TransferFace_Acquire(RhiDevice* device, u32 frameSlot);
[[nodiscard]] core::Result<void> Command_TransferFace_Submit(
    RhiDevice* device, CmdBuffer* cb, GpuFenceRef batchFence,
    std::span<const GpuSemaphoreRef> signalSems);
// 录制中止归还（上传 Copy 装配失败路径：CB 未提交即回池——池生命周期守恒）
void Command_TransferFace_Abort(RhiDevice* device, CmdBuffer* cb);
// CB 的后端执行引用（RAHI-5 上传 Copy 录制载体；opaque 接口对象解缝唯一入口）
[[nodiscard]] BackendCmdBufferRef Command_CmdBufferBackendRef(const CmdBuffer* cb);

// ---- GPU-R02 衔接转发面（RAHI-5 经本叶面触达 RAHI-3 供给——保持 5→4→3 合法链，
// 禁 RAHI-5 直依赖 RAHI-3，upload 详设 §1.3）--------------------------------------
[[nodiscard]] SemaphorePair Command_SemaphorePair_Acquire(RhiDevice* device, u32 frameSlot);
[[nodiscard]] bool Command_Semaphore_NoOpBridge(const RhiDevice* device);

// ---- Submit（公共面实现；GPU-R04：fence 仅接受帧槽自有 fence）-----------------
[[nodiscard]] core::Result<void> Command_Submit(
    RhiDevice* device, CmdBuffer* cb, std::span<const GpuSemaphoreRef> waitSems,
    std::span<const GpuSemaphoreRef> signalSems, GpuFenceRef fence);

// ---- Present 执行点（原始结果上报 RAHI-6；CMD-2 方案 B：显式上报接口）----------
[[nodiscard]] core::Result<void> Command_Present(RhiDevice* device, GpuSemaphoreRef imageReadySem);
void Command_PresentRaw_Report(RhiDevice* device, PresentRaw raw); // 唯一上报通道

// ---- GPU-R03 授权链 ------------------------------------------------------------
// RAHI.internal 内置屏障固定点（present/upload 固定屏障）：经本入口录制即视为
// 授权调用（名单条目 [RAHI.internal]）；令牌由本叶按当帧代际铸造。
[[nodiscard]] core::ErrorCode Command_Barrier_RecordAuthorized(RhiDevice* device, CmdBuffer* cb,
                                                               const BarrierDesc& desc);
// 当帧屏障令牌（[Render] 有效；帧末随 frameCounter 递增作废——GPU-R03）
[[nodiscard]] BarrierAuthToken Command_BarrierAuth_Mint(RhiDevice* device);

} // namespace engine::rahi
