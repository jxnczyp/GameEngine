// =============================================================================
// VK-5 Vulkan 管线与绑定 · 叶子头（split_L2 §3）
// 详设路径：docs/rahi/vk_pipeline_detailed_design.md（v1.0 已冻结）
// 职责：SPIR-V 字节码消费（只消费不编译，父 §1.2 / ARB-D11 边界不变）、
//       layout/graphics pipeline 创建、ShaderCompileFailed(含日志) 映射、
//       BindEntityResolve 执行协作（经 VK-1 门面分发，VK-3 不直连本叶）、
//       绑定形态占位（R-ARB-3 open：BindShape_Register 登记不实现）。
// 层内边集：{VK-5→VK-1}；零 Profiler 符号（V-1）；字节码不驻留副本（只消费）。
// =============================================================================

#pragma once

#include "vk_common.h"

namespace engine::rahi {

core::ErrorCode Vk_Pipeline_Init(const VkCtxView& ctx); // 实体表
void Vk_Pipeline_Shutdown(const VkCtxView& ctx);

// ---- IBackend Pipeline_* 门面落点 ---------------------------------------------
[[nodiscard]] core::Result<BackendEntityRef> VkPlp_Create(const VkCtxView&, const PipelineDesc&);
void VkPlp_Destroy(const VkCtxView&, BackendEntityRef);
// 执行协作分发承接（guardian 意见3 路径）：VK-3 经门面到达，不直连
[[nodiscard]] BackendPipelineHandle VkPlp_Resolve(const VkCtxView&, BackendEntityRef);
[[nodiscard]] bool VkPlp_PushConstantsLayout(const VkCtxView&, BackendEntityRef, u32& outOffset,
                                             u32& outSize);
[[nodiscard]] core::ErrorCode VkPlp_BindShapeRegister(const VkCtxView&, u32 shape); // R-ARB-3 占位

} // namespace engine::rahi
