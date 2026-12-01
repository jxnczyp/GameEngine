// =============================================================================
// VK-3 Vulkan 命令与同步 · 叶子头（split_L2 §3）
// 详设路径：docs/rahi/vk_command_detailed_design.md（v1.0 已冻结）
// 职责：per-slot 命令池执行 / 录制直译（Bind/Draw/Copy/Barrier/Label/Push）/
// Submit 执行（GPU-R04 执行侧）/ fence·semaphore 原语（Shared 退化 no-op 执行）/
// timestamp 采集供给（V-1 仅供给不上报）/ Copy 执行面（VK-6 唯一平级边消费）。
// 层内边集：{VK-3→VK-1}；VK-5 实体解析不直连（经 VK-1 门面协作分发）；
// 零 Profiler 符号（V-1）；命令池内存 Tag=RAHI（R-ARB-6）。
// =============================================================================

#pragma once

#include "vk_common.h"

namespace engine::rahi {

core::ErrorCode Vk_Command_Init(const VkCtxView& ctx); // per-slot 池/fence·sem 池/query pool
void Vk_Command_Shutdown(const VkCtxView& ctx);

// ---- IBackend Cmd_* 门面落点（VKCbRecord 索引型池取还；禁跨帧缓存父 §3.3）------
[[nodiscard]] BackendCmdBufferRef VkCmd_Acquire(const VkCtxView&, u32 frameSlot, QueueType);
void VkCmd_Begin(const VkCtxView&, BackendCmdBufferRef);
void VkCmd_End(const VkCtxView&, BackendCmdBufferRef);
void VkCmd_Release(const VkCtxView&, BackendCmdBufferRef); // M6-EVO-20261201 弃用归还原语
void VkCmd_RecordBindPipeline(const VkCtxView&, BackendCmdBufferRef, BackendPipelineHandle);
void VkCmd_RecordBindVertexBuffers(const VkCtxView&, BackendCmdBufferRef,
                                   std::span<const BackendEntityRef>);
void VkCmd_RecordBindIndexBuffer(const VkCtxView&, BackendCmdBufferRef, BackendEntityRef, u32);
void VkCmd_RecordSetViewport(const VkCtxView&, BackendCmdBufferRef, const Rect&);
void VkCmd_RecordSetScissor(const VkCtxView&, BackendCmdBufferRef, const Rect&);
void VkCmd_RecordDraw(const VkCtxView&, BackendCmdBufferRef, u32, u32, u32, u32);
void VkCmd_RecordDrawIndexed(const VkCtxView&, BackendCmdBufferRef, u32, u32, u32, s32, u32);
void VkCmd_RecordBindResources(const VkCtxView&, BackendCmdBufferRef,
                               std::span<const ResourceBinding>); // R-ARB-3 占位
void VkCmd_RecordCopyBuffer(const VkCtxView&, BackendCmdBufferRef, BackendEntityRef,
                            BackendEntityRef, u64, u64, u64);
void VkCmd_RecordCopyTexture(const VkCtxView&, BackendCmdBufferRef, BackendEntityRef,
                             BackendEntityRef);
void VkCmd_RecordBarrier(const VkCtxView&, BackendCmdBufferRef, const BarrierDesc&,
                         BackendEntityRef imageEntity); // GPU-R03 末端
void VkCmd_RecordTimestamp(const VkCtxView&, BackendCmdBufferRef, u64 nameHash);
void VkCmd_RecordDebugLabel(const VkCtxView&, BackendCmdBufferRef, std::string_view);
void VkCmd_RecordPushConstants(const VkCtxView&, BackendCmdBufferRef, std::span<const u8>, u32);
[[nodiscard]] core::Result<void> VkCmd_Submit(const VkCtxView&, BackendCmdBufferRef,
                                              std::span<const BackendSemaphoreRef>,
                                              std::span<const BackendSemaphoreRef>,
                                              BackendFenceRef);

// ---- 同步原语面（RAHI-3 生命周期镜像执行）--------------------------------------
[[nodiscard]] BackendFenceRef VkCmd_FenceCreate(const VkCtxView&, u32 slotTag); // 初始已信号
void VkCmd_FenceDestroy(const VkCtxView&, BackendFenceRef);
[[nodiscard]] core::ErrorCode VkCmd_FenceWait(const VkCtxView&, BackendFenceRef, u64 timeoutNs);
[[nodiscard]] bool VkCmd_FenceIsSignaled(const VkCtxView&, BackendFenceRef);
void VkCmd_FenceReset(const VkCtxView&, BackendFenceRef);
[[nodiscard]] BackendSemaphoreRef VkCmd_SemaphoreCreate(const VkCtxView&, u32 pairTag);
void VkCmd_SemaphoreDestroy(const VkCtxView&, BackendSemaphoreRef);
[[nodiscard]] u64 VkCmd_TimestampRawRead(const VkCtxView&); // V-1 供给

// ---- VK-6 消费面（后端内唯一平级边：上传 Copy 录制/Transfer 提交执行面）--------
[[nodiscard]] core::ErrorCode VkCmd_UploadCopy(const VkCtxView&, BackendCmdBufferRef cb,
                                               BackendEntityRef dst,
                                               std::span<const VkCopyItem> items);
[[nodiscard]] core::Result<void> VkCmd_TransferSubmit(const VkCtxView&, BackendCmdBufferRef cb,
                                                      BackendSemaphoreRef graphicsSignalSem);

} // namespace engine::rahi
