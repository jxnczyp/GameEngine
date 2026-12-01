// =============================================================================
// VK-6 Vulkan 上传执行 · 叶子头（split_L2 §3；后端内唯一平级边 VK-6→VK-3）
// 详设路径：docs/rahi/vk_upload_detailed_design.md（v1.0 已冻结）
// 职责：host-visible staging 分块分配与复用执行（Tag=RAHI，R-ARB-6）、Copy 命令
//       录制（经 VK-3 执行面——不自研直译）、Transfer 提交与 Graphics semaphore
//       衔接执行（GPU-R02）、16MB 拆分执行侧承载。
// 层内边集：{VK-6→VK-1, VK-6→VK-3}；零 Profiler 符号（V-1）；回调缓存语义零
// 配合实现（父 §3.3 回调即失权——块归还即映射解除）。
// =============================================================================

#pragma once

#include "vk_common.h"

namespace engine::rahi {

core::ErrorCode Vk_Upload_Init(const VkCtxView& ctx); // staging 块池构造 + 预热
void Vk_Upload_Shutdown(const VkCtxView& ctx);

// ---- IBackend Upload_* 门面落点 -----------------------------------------------
[[nodiscard]] core::Result<u64> VkUpl_StagingAcquire(const VkCtxView&, u64 sizeBytes);
[[nodiscard]] void* VkUpl_StagingPtr(const VkCtxView&, u64 blockId);
void VkUpl_StagingRelease(const VkCtxView&, u64 blockId);
// Copy 录制执行：块 id → VkCopyItem（VK-6 私有块账解析）→ VK-3 执行面
[[nodiscard]] core::Result<void> VkUpl_CopyRecord(const VkCtxView&, BackendCmdBufferRef cb,
                                                  BackendEntityRef dst,
                                                  std::span<const UploadCopyRegion> regions);
[[nodiscard]] core::Result<void> VkUpl_TransferSubmit(const VkCtxView&, BackendCmdBufferRef cb,
                                                      BackendSemaphoreRef graphicsSignalSem);

} // namespace engine::rahi
