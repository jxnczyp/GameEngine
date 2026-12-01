// =============================================================================
// VK 后端共享 internal 头（vk_common.h）—— split_L2 条款④：平级文件共享头
// 内容：VkCtxView 装配发布视图（void*/u64 封装，零 Vulkan 类型——头文件 SDK 无关，
// DEP-R04 扫描面友好）+ 跨子叶句柄编码约定。
// 门控说明：本目录实现文件以编译期 VKR_VULKAN_AVAILABLE 门控（定义该宏且
// Vulkan SDK 可用时编译真实实现；否则叶体降级 stub + 静态断言登记，不破坏
// 其余叶编译——批次编码任务书门控决策，2026-11-30）。
// =============================================================================

#pragma once

#include "../../rahi_backend.h"

namespace engine::rahi {

// ---- 装配发布视图（VK-1 装配期冻结发布；子叶只读消费，值拷贝语义）------------
// Vulkan 句柄一律以 u64 编码（VK_DEFINE_HANDLE 为指针型句柄，uintptr 往返无损；
// VK_DEFINE_NON_DISPATCHABLE_HANDLE 64 位整型同域）——头文件零 SDK 依赖。
struct VkCtxView {
  u64 instance = 0;
  u64 physicalDevice = 0;
  u64 device = 0;
  u64 allocator = 0; // VMA 类分配器实例（opaque；VKD-3 open：自研最小封装）
  u64 queues[3] = {}; // 按 QueueType 索引（Shared 退化下三族同值，§5.4）
  QueueFamilyMap queueMap{};
  core::OpaqueHandle window{};
  u32 apiVersion = 0;
};

// ---- 跨子叶 API 句柄编码 ------------------------------------------------------
// 命令缓冲执行记录（VK-3 持有；VK-6 消费面入参）
struct VkCbRecord {
  u64 cmdBuffer = 0;
  u32 frameSlot = 0;
  u8 queue = 0; // QueueType
  bool used = false;
};

// 实体引用 = 后端记账 id（VK-2/VK-5 登记表键）；VkImage/VkBuffer 等原生句柄
// 仅在子叶 .cpp 内部流转，不出 vk 目录（DEP-R04）。

// ---- VK-6→VK-3 消费对（上传 Copy 执行面：源缓冲由 VK-6 私有块账解析后下发）----
struct VkCopyItem {
  u64 srcBuffer = 0; // staging 块对应 VkBuffer（u64 编码；VK-6 块账解析产物）
  UploadCopyRegion region{};
};

} // namespace engine::rahi
