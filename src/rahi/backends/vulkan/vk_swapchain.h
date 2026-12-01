// =============================================================================
// VK-4 Vulkan 交换链与呈现 · 叶子头（split_L2 §3）
// 详设路径：docs/rahi/vk_swapchain_detailed_design.md（v1.1 已冻结）
// 职责：surface 创建（授权窗口句柄执行侧消费）、swapchain 创建/重建执行、
//       AcquireImage / vkQueuePresentKHR 执行与原始结果码透传（零处置，GPU-R06）、
//       images 列表供给（VKS-1 定稿：门面中转 RAHI-2 注册）。
// 层内边集：{VK-4→VK-1}；零 Profiler 符号（V-1）；呈现模式执行侧按能力映射
// （VKS-2 open：v1 FIFO 保守）。
// =============================================================================

#pragma once

#include "vk_common.h"

namespace engine::rahi {

// ---- IBackend Swapchain_* 门面落点 --------------------------------------------
[[nodiscard]] core::Result<BackendSwapchainRef> VkSwp_Create(const VkCtxView&, core::OpaqueHandle window,
                                                             u32 width, u32 height);
[[nodiscard]] core::Result<BackendSwapchainRef> VkSwp_Recreate(const VkCtxView&, BackendSwapchainRef,
                                                               u32 width, u32 height);
void VkSwp_Destroy(const VkCtxView&, BackendSwapchainRef);
[[nodiscard]] core::Result<u32> VkSwp_Acquire(const VkCtxView&, BackendSwapchainRef, BackendSemaphoreRef);
[[nodiscard]] PresentRaw VkSwp_Present(const VkCtxView&, BackendSwapchainRef, u32 imageIndex,
                                       BackendSemaphoreRef);
// VKS-1：images 列表（span 有效期至下次 recreate/destroy；值 = VkImage u64 编码）
[[nodiscard]] std::span<const BackendEntityRef> VkSwp_ImagesGet(const VkCtxView&, BackendSwapchainRef);

} // namespace engine::rahi
