// =============================================================================
// VK-1 Vulkan 设备上下文 · 叶子头（split_L2 §3；IBackend 门面唯一实现点）
// 详设路径：docs/rahi/vk_device_detailed_design.md（v1.1 已冻结）——VKD-1 落定
// 职责：门面分发（全接口入口 → 各子叶）+ 实例/物理/逻辑设备装配 + requiredFeatures
//       探测执行 + 队列族执行映射（§5.4）+ 分配器装配 + 授权窗口句柄接收。
// 层内边集：{VK-2/3/4/5/6→VK-1} 单向；本叶零层内出边。零 Profiler 符号（V-1）。
// =============================================================================

#pragma once

#include "vk_common.h"

namespace engine::rahi {

// IBackend 门面工厂（Backend_Select(Vulkan) 消费；无 SDK → nullptr）
[[nodiscard]] IBackend* VkBackend_Create();

// DeviceCtx 冻结发布（子叶只读消费；Init 完成后有效，Shutdown 后失效）
[[nodiscard]] const VkCtxView* Vk_CtxView();

// ---- 子叶装配/销毁钩子（门面 Init/Shutdown 编排调用）--------------------------
core::ErrorCode Vk_Resource_Init(const VkCtxView& ctx);   // VK-2 登记表/三堆策略
void Vk_Resource_Shutdown(const VkCtxView& ctx);
core::ErrorCode Vk_Command_Init(const VkCtxView& ctx);    // VK-3 per-slot 池/原语池
void Vk_Command_Shutdown(const VkCtxView& ctx);
core::ErrorCode Vk_Pipeline_Init(const VkCtxView& ctx);   // VK-5 实体表
void Vk_Pipeline_Shutdown(const VkCtxView& ctx);
core::ErrorCode Vk_Upload_Init(const VkCtxView& ctx);     // VK-6 staging 块池
void Vk_Upload_Shutdown(const VkCtxView& ctx);
// VK-4 无独立装配态（surface/swapchain 生命周期随创建/销毁调用）；交换链子叶
// 直接消费 Vk_CtxView（含授权窗口句柄透传）。

} // namespace engine::rahi
