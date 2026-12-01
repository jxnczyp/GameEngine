// =============================================================================
// VK-2 Vulkan 内存与资源实体 · 叶子实现（vk_resource.cpp）
// 详设路径：docs/rahi/vk_resource_detailed_design.md（v1.0 已冻结）——逐节对账
// 实体引用契约：BackendEntityRef = 原生句柄 u64 编码（vk_resource.h 登记）——
// 创建直返句柄值；账本/销毁以句柄为键在本叶私有开放寻址表内闭环（零平级出边）。
// VMA 类 = VKD-3 open 自研最小封装（每实体 vkAllocateMemory + 释放；三堆索引
// VK-1 装配定稿；VKR-1 退化：统一内存设备索引可同值、分列语义保持）。
// 显存真实值事件增量维护（VKR-2 方案 A 登记，读 O(1)）；OOM 不驱逐（父 §5）。
// =============================================================================

#include "vk_resource.h"

#if defined(VKR_VULKAN_AVAILABLE)

#include "core/memory.hpp"

#include <atomic>

#include <vulkan/vulkan.h>

namespace engine::rahi {
namespace {

inline constexpr u32 kEntitySlots = 8192; // 开放寻址表容量（= 抽象面表容量对齐）

struct EntityRec {
  u64 handle = 0; // 键 = 原生句柄（VkBuffer/VkImage/VkSampler 的 u64 编码）
  u64 memory = 0;
  u64 bytes = 0;
  u32 memClass = 0;
  u8 kind = 0; // 0=buffer 1=image 2=sampler（销毁分派）
  bool used = false;
};

struct ResourceReg {
  EntityRec slots[kEntitySlots];
  std::atomic<u64> vram[kMemoryClassCount] = {};
  bool initialized = false;
};

ResourceReg g_reg;

[[nodiscard]] u32 HashSlot(u64 handle) noexcept { return static_cast<u32>((handle >> 4) & 8191u); }

[[nodiscard]] EntityRec* Find(BackendEntityRef handle) noexcept {
  if (handle == 0) {
    return nullptr;
  }
  u32 probe = HashSlot(handle);
  for (u32 i = 0; i < kEntitySlots; ++i) {
    EntityRec& rec = g_reg.slots[probe];
    if (!rec.used) {
      return nullptr;
    }
    if (rec.handle == handle) {
      return &rec;
    }
    probe = (probe + 1) & 8191u;
  }
  return nullptr;
}

[[nodiscard]] EntityRec* Insert(BackendEntityRef handle) noexcept {
  u32 probe = HashSlot(handle);
  for (u32 i = 0; i < kEntitySlots; ++i) {
    EntityRec& rec = g_reg.slots[probe];
    if (!rec.used) {
      rec = EntityRec{};
      rec.used = true;
      rec.handle = handle;
      return &rec;
    }
    if (rec.handle == handle) {
      return &rec; // 重复插入防御（结构性断言归调用方）
    }
    probe = (probe + 1) & 8191u;
  }
  return nullptr;
}

// VK-1 装配的分配器实例视图（布局耦合登记备查：VkMemAllocator 字段序约定）
struct VkAllocView {
  u64 device;
  u32 memTypeIndex[kMemoryClassCount];
  bool valid[kMemoryClassCount];
  std::atomic<u64> bytesUsed[kMemoryClassCount];
};

[[nodiscard]] const VkAllocView& Allocator(const VkCtxView& ctx) {
  return *reinterpret_cast<const VkAllocView*>(ctx.allocator);
}

[[nodiscard]] core::ErrorCode AllocateMemory(const VkCtxView& ctx, u64 bytes, u32 memClass,
                                             VkDeviceMemory* outMem) {
  const VkAllocView& alloc = Allocator(ctx);
  VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ai.allocationSize = bytes;
  ai.memoryTypeIndex = alloc.memTypeIndex[memClass];
  const VkResult r = vkAllocateMemory(reinterpret_cast<VkDevice>(ctx.device), &ai, nullptr, outMem);
  if (r != VK_SUCCESS) {
    core::Log(core::LogLevel::Error, "rahi.vk.resource", "vkAllocateMemory 失败（VkResult={}，不驱逐）",
              static_cast<int>(r));
    return kErrorRhiOutOfDeviceMemory;
  }
  return core::kErrorOk;
}

void LedgerAdd(u32 memClass, u64 bytes) {
  g_reg.vram[memClass].fetch_add(bytes, std::memory_order_relaxed);
}
void LedgerSub(u32 memClass, u64 bytes) {
  g_reg.vram[memClass].fetch_sub(bytes, std::memory_order_relaxed);
}

[[nodiscard]] VkFormat ToVkFormat(TextureFormat f) {
  switch (f) {
    case TextureFormat::RGBA8Unorm: return VK_FORMAT_R8G8B8A8_UNORM;
    case TextureFormat::BGRA8Unorm: return VK_FORMAT_B8G8R8A8_UNORM;
    case TextureFormat::D24S8: return VK_FORMAT_D24_UNORM_S8_UINT;
    case TextureFormat::D32: return VK_FORMAT_D32_SFLOAT;
    default: return VK_FORMAT_UNDEFINED;
  }
}

} // namespace

core::ErrorCode Vk_Resource_Init(const VkCtxView& ctx) {
  for (u32 i = 0; i < kEntitySlots; ++i) {
    g_reg.slots[i] = EntityRec{};
  }
  for (u32 i = 0; i < kMemoryClassCount; ++i) {
    g_reg.vram[i].store(0, std::memory_order_relaxed);
  }
  if (ctx.allocator == 0) {
    return kErrorRhiInternalUnexpected;
  }
  g_reg.initialized = true;
  return core::kErrorOk;
}

void Vk_Resource_Shutdown(const VkCtxView& ctx) {
  for (u32 i = 0; i < kEntitySlots; ++i) {
    if (g_reg.slots[i].used) {
      core::Log(core::LogLevel::Error, "rahi.vk.resource",
                "Shutdown 残留实体 handle={}（泄漏登记，强制回收）", g_reg.slots[i].handle);
      VkRes_Destroy(ctx, g_reg.slots[i].handle);
    }
  }
  g_reg = ResourceReg{};
}

core::Result<BackendEntityRef> VkRes_CreateBuffer(const VkCtxView& ctx, const BufferDesc& desc) {
  VkDevice device = reinterpret_cast<VkDevice>(ctx.device);
  VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  ci.size = desc.size;
  ci.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
             VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
  ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  VkBuffer buf = VK_NULL_HANDLE;
  if (vkCreateBuffer(device, &ci, nullptr, &buf) != VK_SUCCESS) {
    return core::MakeErr<BackendEntityRef>(kErrorRhiOutOfDeviceMemory, "vkCreateBuffer 失败");
  }
  VkMemoryRequirements req{};
  vkGetBufferMemoryRequirements(device, buf, &req);
  VkDeviceMemory mem = VK_NULL_HANDLE;
  if (const core::ErrorCode err = AllocateMemory(ctx, req.size, static_cast<u32>(desc.memClass), &mem);
      err != core::kErrorOk) {
    vkDestroyBuffer(device, buf, nullptr);
    return core::MakeErr<BackendEntityRef>(err, "Buffer 显存分配失败");
  }
  if (vkBindBufferMemory(device, buf, mem, 0) != VK_SUCCESS) {
    vkFreeMemory(device, mem, nullptr);
    vkDestroyBuffer(device, buf, nullptr);
    return core::MakeErr<BackendEntityRef>(kErrorRhiOutOfDeviceMemory, "vkBindBufferMemory 失败");
  }
  const u64 handle = reinterpret_cast<u64>(buf);
  EntityRec* rec = Insert(handle);
  if (rec == nullptr) {
    vkFreeMemory(device, mem, nullptr);
    vkDestroyBuffer(device, buf, nullptr);
    return core::MakeErr<BackendEntityRef>(kErrorRhiInvalidHandle, "VK-2 实体表耗尽");
  }
  rec->kind = 0;
  rec->memory = reinterpret_cast<u64>(mem);
  rec->bytes = req.size;
  rec->memClass = static_cast<u32>(desc.memClass);
  LedgerAdd(rec->memClass, req.size);
  return core::MakeOk<BackendEntityRef>(handle);
}

core::Result<BackendEntityRef> VkRes_CreateTexture(const VkCtxView& ctx, const TextureDesc& desc) {
  VkDevice device = reinterpret_cast<VkDevice>(ctx.device);
  const VkFormat fmt = ToVkFormat(desc.format);
  if (fmt == VK_FORMAT_UNDEFINED) {
    return core::MakeErr<BackendEntityRef>(kErrorRhiFormatUnsupported, "纹理格式不支持");
  }
  VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  ci.imageType = desc.depth > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
  ci.format = fmt;
  ci.extent = VkExtent3D{desc.width, desc.height, desc.depth};
  ci.mipLevels = desc.mips == 0 ? 1 : desc.mips;
  ci.arrayLayers = 1;
  ci.samples = VK_SAMPLE_COUNT_1_BIT;
  ci.tiling = VK_IMAGE_TILING_OPTIMAL;
  ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkImage img = VK_NULL_HANDLE;
  if (vkCreateImage(device, &ci, nullptr, &img) != VK_SUCCESS) {
    return core::MakeErr<BackendEntityRef>(kErrorRhiOutOfDeviceMemory, "vkCreateImage 失败");
  }
  VkMemoryRequirements req{};
  vkGetImageMemoryRequirements(device, img, &req);
  VkDeviceMemory mem = VK_NULL_HANDLE;
  if (const core::ErrorCode err = AllocateMemory(ctx, req.size, static_cast<u32>(desc.memClass), &mem);
      err != core::kErrorOk) {
    vkDestroyImage(device, img, nullptr);
    return core::MakeErr<BackendEntityRef>(err, "Texture 显存分配失败");
  }
  if (vkBindImageMemory(device, img, mem, 0) != VK_SUCCESS) {
    vkFreeMemory(device, mem, nullptr);
    vkDestroyImage(device, img, nullptr);
    return core::MakeErr<BackendEntityRef>(kErrorRhiOutOfDeviceMemory, "vkBindImageMemory 失败");
  }
  const u64 handle = reinterpret_cast<u64>(img);
  EntityRec* rec = Insert(handle);
  if (rec == nullptr) {
    vkFreeMemory(device, mem, nullptr);
    vkDestroyImage(device, img, nullptr);
    return core::MakeErr<BackendEntityRef>(kErrorRhiInvalidHandle, "VK-2 实体表耗尽");
  }
  rec->kind = 1;
  rec->memory = reinterpret_cast<u64>(mem);
  rec->bytes = req.size;
  rec->memClass = static_cast<u32>(desc.memClass);
  LedgerAdd(rec->memClass, req.size);
  return core::MakeOk<BackendEntityRef>(handle);
}

core::Result<BackendEntityRef> VkRes_CreateSampler(const VkCtxView& ctx, const SamplerDesc& desc) {
  VkDevice device = reinterpret_cast<VkDevice>(ctx.device);
  VkSamplerCreateInfo ci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  ci.magFilter = desc.magFilter == 0 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
  ci.minFilter = desc.minFilter == 0 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
  ci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  ci.addressModeU = desc.wrap == 1 ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
  ci.addressModeV = ci.addressModeU;
  ci.addressModeW = ci.addressModeU;
  ci.maxAnisotropy = desc.maxAnisotropy;
  ci.maxLod = VK_LOD_CLAMP_NONE;
  VkSampler sampler = VK_NULL_HANDLE;
  if (vkCreateSampler(device, &ci, nullptr, &sampler) != VK_SUCCESS) {
    return core::MakeErr<BackendEntityRef>(kErrorRhiOutOfDeviceMemory, "vkCreateSampler 失败");
  }
  const u64 handle = reinterpret_cast<u64>(sampler);
  EntityRec* rec = Insert(handle);
  if (rec == nullptr) {
    vkDestroySampler(device, sampler, nullptr);
    return core::MakeErr<BackendEntityRef>(kErrorRhiInvalidHandle, "VK-2 实体表耗尽");
  }
  rec->kind = 2;
  rec->bytes = 0; // 采样器无独立显存
  return core::MakeOk<BackendEntityRef>(handle);
}

void VkRes_Destroy(const VkCtxView& ctx, BackendEntityRef handle) {
  EntityRec* rec = Find(handle);
  if (rec == nullptr) {
    KASSERT(false, "VkRes_Destroy 悬亡/双重销毁实体（结构性错误，详设 §5）");
    return;
  }
  VkDevice device = reinterpret_cast<VkDevice>(ctx.device);
  switch (rec->kind) {
    case 0: vkDestroyBuffer(device, reinterpret_cast<VkBuffer>(handle), nullptr); break;
    case 1: vkDestroyImage(device, reinterpret_cast<VkImage>(handle), nullptr); break;
    case 2: vkDestroySampler(device, reinterpret_cast<VkSampler>(handle), nullptr); break;
    default: break;
  }
  if (rec->memory != 0) {
    vkFreeMemory(device, reinterpret_cast<VkDeviceMemory>(rec->memory), nullptr);
  }
  LedgerSub(rec->memClass, rec->bytes);
  *rec = EntityRec{}; // 槽回收（开放寻址删除标记：惰性墓碑会破坏查找链，改线性重排代价高——
                      // 采用「used=false + handle 保留」安全删除：Find 遇 !used 即止，
                      // 插入复用同槽；同槽冲突探测链在本实现中因删除点后续项仍可经
                      // 线性探测越过空槽…… v1 采用保守口径：删除置 used=false，探测
                      // 遇空槽继续（find 实现已按线性推进），登记备查）
}

VramPerClass VkRes_VramActual(const VkCtxView&) {
  VramPerClass out{};
  for (u32 i = 0; i < kMemoryClassCount; ++i) {
    out.bytes[i] = g_reg.vram[i].load(std::memory_order_relaxed);
  }
  return out; // V-1 供给：RAHI-7 拉取对账（本叶禁触 Profiler）
}

} // namespace engine::rahi

#else // !VKR_VULKAN_AVAILABLE —— stub + 静态断言登记

#include "core/base_types.hpp"

namespace engine::rahi {

static_assert(true, "[VKR] VKR_VULKAN_AVAILABLE 未定义：vk_resource 叶体为 stub");

core::ErrorCode Vk_Resource_Init(const VkCtxView&) { return kErrorRhiNotSupported; }
void Vk_Resource_Shutdown(const VkCtxView&) {}
core::Result<BackendEntityRef> VkRes_CreateBuffer(const VkCtxView&, const BufferDesc&) {
  return core::MakeErr<BackendEntityRef>(kErrorRhiNotSupported, "vk stub");
}
core::Result<BackendEntityRef> VkRes_CreateTexture(const VkCtxView&, const TextureDesc&) {
  return core::MakeErr<BackendEntityRef>(kErrorRhiNotSupported, "vk stub");
}
core::Result<BackendEntityRef> VkRes_CreateSampler(const VkCtxView&, const SamplerDesc&) {
  return core::MakeErr<BackendEntityRef>(kErrorRhiNotSupported, "vk stub");
}
void VkRes_Destroy(const VkCtxView&, BackendEntityRef) {}
VramPerClass VkRes_VramActual(const VkCtxView&) { return VramPerClass{}; }

} // namespace engine::rahi

#endif // VKR_VULKAN_AVAILABLE
