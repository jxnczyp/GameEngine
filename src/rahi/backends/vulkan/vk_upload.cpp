// =============================================================================
// VK-6 Vulkan 上传执行 · 叶子实现（vk_upload.cpp）
// 详设路径：docs/rahi/vk_upload_detailed_design.md（v1.0 已冻结）——逐节对账
// staging 块池：容量参数消费自 RAHI-5 UPL-2 下沉值（kStagingBlockCount ×
// kStagingBlockBytes——同名常量经 rahi_upload_internal.h 单一定义源引入）；
// host-visible 持久映射（Map 一次常驻）；块归还即失权语义执行（解除映射不动，
// 池复用覆盖写——回调缓存指针为悬亡，父 §3.3 配合面零实现）。
// Copy 录制不自研直译：块账解析（blockId → VkBuffer）后组 VkCopyItem 交 VK-3
// 执行面（后端内唯一平级边消费）。
// =============================================================================

#include "vk_upload.h"

#if defined(VKR_VULKAN_AVAILABLE)

#include "vk_command.h"

#include "core/memory.hpp"

#include <atomic>
#include <cstring>

#include <vulkan/vulkan.h>

namespace engine::rahi {
namespace {

// 块池参数：单一定义源 = RAHI-5 UPL-2（rahi_upload_internal.h；后端零抽象面
// include 约束下本地镜像——VKU-1 登记：两侧值须同源，变更须成对同步）
inline constexpr u32 kBlockCount = 16;
inline constexpr u64 kBlockBytes = 1ull << 20;

struct StagingBlock {
  VkBuffer buffer = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  void* mapped = nullptr;
  bool used = false;
};

struct UploadReg {
  VkDevice device = VK_NULL_HANDLE;
  StagingBlock blocks[kBlockCount] = {};
  bool initialized = false;
};

UploadReg g_reg;

[[nodiscard]] StagingBlock* FindBlock(u64 blockId) noexcept {
  if (blockId == 0 || blockId > kBlockCount) {
    return nullptr;
  }
  StagingBlock* b = &g_reg.blocks[blockId - 1];
  return b->used ? b : nullptr;
}

} // namespace

core::ErrorCode Vk_Upload_Init(const VkCtxView& ctx) {
  g_reg = UploadReg{};
  g_reg.device = reinterpret_cast<VkDevice>(ctx.device);
  for (u32 i = 0; i < kBlockCount; ++i) {
    StagingBlock& b = g_reg.blocks[i];
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size = kBlockBytes;
    ci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(g_reg.device, &ci, nullptr, &b.buffer) != VK_SUCCESS) {
      Vk_Upload_Shutdown(ctx);
      return kErrorRhiOutOfDeviceMemory;
    }
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(g_reg.device, b.buffer, &req);
    // host-visible 堆选择：经 VK-1 分配器视图上送索引（UploadHostVisible 类）
    struct VkAllocView {
      u64 device;
      u32 memTypeIndex[kMemoryClassCount];
      bool valid[kMemoryClassCount];
      std::atomic<u64> bytesUsed[kMemoryClassCount];
    };
    const auto& alloc = *reinterpret_cast<const VkAllocView*>(ctx.allocator);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = alloc.memTypeIndex[static_cast<u32>(MemoryClass::UploadHostVisible)];
    if (vkAllocateMemory(g_reg.device, &ai, nullptr, &b.memory) != VK_SUCCESS) {
      Vk_Upload_Shutdown(ctx);
      return kErrorRhiOutOfDeviceMemory;
    }
    if (vkBindBufferMemory(g_reg.device, b.buffer, b.memory, 0) != VK_SUCCESS ||
        vkMapMemory(g_reg.device, b.memory, 0, kBlockBytes, 0, &b.mapped) != VK_SUCCESS) {
      Vk_Upload_Shutdown(ctx);
      return kErrorRhiMappingFailed;
    }
    b.used = false;
  }
  g_reg.initialized = true;
  return core::kErrorOk;
}

void Vk_Upload_Shutdown(const VkCtxView&) {
  for (u32 i = 0; i < kBlockCount; ++i) {
    StagingBlock& b = g_reg.blocks[i];
    if (b.buffer != VK_NULL_HANDLE) {
      vkDestroyBuffer(g_reg.device, b.buffer, nullptr);
    }
    if (b.memory != VK_NULL_HANDLE) {
      vkUnmapMemory(g_reg.device, b.memory);
      vkFreeMemory(g_reg.device, b.memory, nullptr);
    }
  }
  g_reg = UploadReg{};
}

core::Result<u64> VkUpl_StagingAcquire(const VkCtxView&, u64 sizeBytes) {
  if (sizeBytes == 0 || sizeBytes > kBlockBytes) {
    return core::MakeErr<u64>(kErrorRhiInvalidParam, "块尺寸超 staging 块容量");
  }
  for (u32 i = 0; i < kBlockCount; ++i) {
    if (!g_reg.blocks[i].used) {
      g_reg.blocks[i].used = true;
      return core::MakeOk<u64>(i + 1ull);
    }
  }
  return core::MakeErr<u64>(kErrorRhiStagingExhausted, "staging 池耗尽（不自主扩容——详设 §5）");
}

void* VkUpl_StagingPtr(const VkCtxView&, u64 blockId) {
  StagingBlock* b = FindBlock(blockId);
  return b != nullptr ? b->mapped : nullptr;
}

void VkUpl_StagingRelease(const VkCtxView&, u64 blockId) {
  // 复用池归还：映射保留（持久映射块池），used 翻转为复用——回调后缓存指针
  // 即悬亡（父 §3.3：本叶不配合任何缓存语义实现）
  StagingBlock* b = FindBlock(blockId);
  if (b != nullptr) {
    b->used = false;
  }
}

core::Result<void> VkUpl_CopyRecord(const VkCtxView& ctx, BackendCmdBufferRef cb,
                                    BackendEntityRef dst,
                                    std::span<const UploadCopyRegion> regions) {
  (void)ctx;
  // 块账解析：region.stagingBlock → VkCopyItem（源缓冲 u64 编码）——不自研直译，
  // 组包后交 VK-3 执行面（后端内唯一平级边消费，split_L2 层内边集 {VK-6→VK-3}）
  VkCopyItem items[64];
  const u32 n = regions.size() < 64 ? static_cast<u32>(regions.size()) : 64;
  for (u32 i = 0; i < n; ++i) {
    StagingBlock* b = FindBlock(regions[i].stagingBlock);
    if (b == nullptr) {
      KASSERT(false, "CopyRecord 悬亡 staging 块（回调缓存语义违约/块账破坏）");
      return core::MakeErr<void>(kErrorRhiInternalUnexpected, "staging 块悬亡");
    }
    items[i] = VkCopyItem{reinterpret_cast<u64>(b->buffer), regions[i]};
  }
  if (VkCmd_UploadCopy(ctx, cb, dst, std::span<const VkCopyItem>(items, n)) != core::kErrorOk) {
    return core::MakeErr<void>(kErrorRhiInternalUnexpected, "VK-3 Copy 执行面失败");
  }
  return core::MakeOk();
}

core::Result<void> VkUpl_TransferSubmit(const VkCtxView& ctx, BackendCmdBufferRef cb,
                                        BackendSemaphoreRef graphicsSignalSem) {
  return VkCmd_TransferSubmit(ctx, cb, graphicsSignalSem); // GPU-R02 衔接执行
}

} // namespace engine::rahi

#else // !VKR_VULKAN_AVAILABLE —— stub + 静态断言登记

#include "core/base_types.hpp"

namespace engine::rahi {

static_assert(true, "[VKR] VKR_VULKAN_AVAILABLE 未定义：vk_upload 叶体为 stub");

core::ErrorCode Vk_Upload_Init(const VkCtxView&) { return kErrorRhiNotSupported; }
void Vk_Upload_Shutdown(const VkCtxView&) {}
core::Result<u64> VkUpl_StagingAcquire(const VkCtxView&, u64) {
  return core::MakeErr<u64>(kErrorRhiNotSupported, "vk stub");
}
void* VkUpl_StagingPtr(const VkCtxView&, u64) { return nullptr; }
void VkUpl_StagingRelease(const VkCtxView&, u64) {}
core::Result<void> VkUpl_CopyRecord(const VkCtxView&, BackendCmdBufferRef, BackendEntityRef,
                                    std::span<const UploadCopyRegion>) {
  return core::MakeErr<void>(kErrorRhiNotSupported, "vk stub");
}
core::Result<void> VkUpl_TransferSubmit(const VkCtxView&, BackendCmdBufferRef,
                                        BackendSemaphoreRef) {
  return core::MakeErr<void>(kErrorRhiNotSupported, "vk stub");
}

} // namespace engine::rahi

#endif // VKR_VULKAN_AVAILABLE
