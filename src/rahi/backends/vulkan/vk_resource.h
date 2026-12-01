// =============================================================================
// VK-2 Vulkan 内存与资源实体 · 叶子头（split_L2 §3）
// 详设路径：docs/rahi/vk_resource_detailed_design.md（v1.0 已冻结）
// 职责：三堆策略执行 / Buffer·Texture·Sampler GPU 实体创建销毁 / 显存真实值
//       供给（V-1：仅经门面输出，RAHI-7 拉取聚合；本叶禁触 Profiler）/
//       行距对齐查询（Entity_AlignmentQuery 父 §3.2）。
// 层内边集：{VK-2→VK-1}；零 Profiler 符号（V-1）；零通用堆分配（MEM-R01，
// 登记表 MemAlloc Tag=RAHI；VMA 最小封装经 Core 原语记账）。
// =============================================================================

#pragma once

#include "vk_common.h"

namespace engine::rahi {

core::ErrorCode Vk_Resource_Init(const VkCtxView& ctx);   // 登记表/三堆策略（vk_device 编排）
void Vk_Resource_Shutdown(const VkCtxView& ctx);

// ---- IBackend Resource_* 门面落点 --------------------------------------------
[[nodiscard]] core::Result<BackendEntityRef> VkRes_CreateBuffer(const VkCtxView&, const BufferDesc&);
[[nodiscard]] core::Result<BackendEntityRef> VkRes_CreateTexture(const VkCtxView&, const TextureDesc&);
[[nodiscard]] core::Result<BackendEntityRef> VkRes_CreateSampler(const VkCtxView&, const SamplerDesc&);
void VkRes_Destroy(const VkCtxView&, BackendEntityRef ref); // MEM-R06 后端段：真实释放 + 账本减
[[nodiscard]] VramPerClass VkRes_VramActual(const VkCtxView&); // V-1 供给（对账唯一供给点）

// 实体引用契约（vk 目录内部约定，登记备查）：BackendEntityRef = 原生句柄 u64
// 编码（VkBuffer/VkImage/VkSampler——创建叶直返句柄值并持账本登记；消费叶
// （VK-3）按调用类型直接还原，零平级依赖（split_L2 层内边集 {VK-6→VK-3} 唯一
// 平级边不变）；账本/销毁以句柄值为键在本叶私有个体表内闭环）。

} // namespace engine::rahi
