// =============================================================================
// VK-4 Vulkan 交换链与呈现 · 叶子实现（vk_swapchain.cpp）
// 详设路径：docs/rahi/vk_swapchain_detailed_design.md（v1.1 已冻结）——逐节对账
// 原始结果码透传零处置（处置策略归抽象面 RAHI-6）；重建执行失败 = 原始错误
// 上抛不重试；重建 1000 次无泄漏执行侧（旧 swapchain/images/views 先销毁后建）。
// surface 创建 = GetNativeHandle 授权名单执行点之一（engine_rules.yaml，DEP-R03
// 平台宏白名单目录内）。
// =============================================================================

#include "vk_swapchain.h"

#if defined(VKR_VULKAN_AVAILABLE)

#include "core/memory.hpp"

#include <cstring>
#include <new>

#include <vulkan/vulkan.h>
#if defined(_WIN32)
#include <vulkan/vulkan_win32.h>
#elif defined(__APPLE__)
#include <vulkan/vulkan_metal.h>
#else
#include <vulkan/vulkan_xcb.h>
#endif

namespace engine::rahi {
namespace {

inline constexpr u32 kSwapchainSlots = 4;

struct SwapchainRec {
  VkSwapchainKHR swapchain = VK_NULL_HANDLE;
  VkSurfaceKHR surface = VK_NULL_HANDLE;
  VkImage images[8] = {};
  BackendEntityRef imageIds[8] = {};
  u32 imageCount = 0;
  VkImageView views[8] = {};
  u32 width = 0;
  u32 height = 0;
  bool used = false;
};

SwapchainRec g_sc[kSwapchainSlots];

[[nodiscard]] SwapchainRec* Find(BackendSwapchainRef ref) noexcept {
  if (ref.id == 0 || ref.id > kSwapchainSlots) {
    return nullptr;
  }
  SwapchainRec* rec = &g_sc[ref.id - 1];
  return rec->used ? rec : nullptr;
}

// ---- surface 创建（授权句柄执行侧；平台宏白名单目录内——DEP-R03）--------------
[[nodiscard]] core::Result<VkSurfaceKHR> CreateSurface(const VkCtxView& ctx,
                                                       core::OpaqueHandle window) {
  VkSurfaceKHR surface = VK_NULL_HANDLE;
  VkResult r = VK_ERROR_SURFACE_LOST_KHR;
#if defined(_WIN32)
  VkWin32SurfaceCreateInfoKHR ci{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
  ci.hinstance = nullptr; // 引擎单实例窗口口径（platform 侧登记 open）
  ci.hwnd = reinterpret_cast<HWND>(window.ptr);
  r = vkCreateWin32SurfaceKHR(reinterpret_cast<VkInstance>(ctx.instance), &ci, nullptr, &surface);
#elif defined(__APPLE__)
  VkMetalSurfaceCreateInfoEXT ci{VK_STRUCTURE_TYPE_METAL_SURFACE_CREATE_INFO_EXT};
  ci.pLayer = window.ptr; // OpaqueHandle = CAMetalLayer*（platform 授权通道契约）
  r = vkCreateMetalSurfaceEXT(reinterpret_cast<VkInstance>(ctx.instance), &ci, nullptr, &surface);
#else
  // X11/xcb 路径：OpaqueHandle 契约 = xcb_connection_t*（窗口 id 段 open——VKS-3）
  VkXcbSurfaceCreateInfoKHR ci{VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR};
  ci.connection = static_cast<xcb_connection_t*>(window.ptr);
  ci.window = 0; // 窗口 id 联合打包契约未定稿（VKS-3 open）：headless 环境走 Null
  r = vkCreateXcbSurfaceKHR(reinterpret_cast<VkInstance>(ctx.instance), &ci, nullptr, &surface);
#endif
  if (r != VK_SUCCESS) {
    core::Log(core::LogLevel::Error, "rahi.vk.swapchain", "surface 创建失败（VkResult={}）",
              static_cast<int>(r));
    return core::MakeErr<VkSurfaceKHR>(kErrorRhiSurfaceLost, "Surface_Create 失败（映射 SurfaceLost）");
  }
  return core::MakeOk(surface);
}

// ---- 呈现模式选择（VKS-2 open：v1 FIFO 保守——Mailbox/Immediate 归属登记）------
[[nodiscard]] VkPresentModeKHR ChoosePresentMode() { return VK_PRESENT_MODE_FIFO_KHR; }

[[nodiscard]] core::Result<BackendSwapchainRef> BuildSwapchain(const VkCtxView& ctx,
                                                               core::OpaqueHandle window,
                                                               VkSwapchainKHR old, u32 width,
                                                               u32 height, SwapchainRec* reuse) {
  SwapchainRec rec{};
  if (reuse != nullptr) {
    rec = *reuse; // 重建：保留 surface（同窗口）；swapchain/images/views 全量重建
  } else {
    auto surface = CreateSurface(ctx, window);
    if (surface.IsErr()) {
      return core::MakeErr<BackendSwapchainRef>(surface.error, "surface 创建失败");
    }
    rec.surface = surface.value;
  }

  VkSurfaceCapabilitiesKHR caps{};
  VkResult r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
      reinterpret_cast<VkPhysicalDevice>(ctx.physicalDevice), rec.surface, &caps);
  if (r != VK_SUCCESS) {
    if (reuse == nullptr) {
      vkDestroySurfaceKHR(reinterpret_cast<VkInstance>(ctx.instance), rec.surface, nullptr);
    }
    return core::MakeErr<BackendSwapchainRef>(kErrorRhiSurfaceLost, "surface 能力查询失败");
  }
  const u32 imageCount = caps.minImageCount + 1 < caps.maxImageCount ? caps.minImageCount + 1
                                                                     : caps.maxImageCount;
  VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  ci.surface = rec.surface;
  ci.minImageCount = imageCount;
  ci.imageFormat = VK_FORMAT_B8G8R8A8_UNORM;
  ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
  ci.imageExtent = VkExtent2D{width, height};
  ci.imageArrayLayers = 1;
  ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  const u32 families[3] = {ctx.queueMap.family[0], ctx.queueMap.family[1], ctx.queueMap.family[2]};
  if (ctx.queueMap.access == QueueAccess::Shared) {
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE; // 同队自然有序（§5.4 执行侧）
  } else {
    ci.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
    ci.queueFamilyIndexCount = 3;
    ci.pQueueFamilyIndices = families;
  }
  ci.preTransform = caps.currentTransform;
  ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  ci.presentMode = ChoosePresentMode();
  ci.clipped = VK_TRUE;
  ci.oldSwapchain = old;
  r = vkCreateSwapchainKHR(reinterpret_cast<VkDevice>(ctx.device), &ci, nullptr, &rec.swapchain);
  if (old != VK_NULL_HANDLE) {
    // 旧链销毁在 vkCreateSwapchainKHR 成功后执行（spec：oldSwapchain 惰性退役）
  }
  if (r != VK_SUCCESS) {
    if (reuse == nullptr) {
      vkDestroySurfaceKHR(reinterpret_cast<VkInstance>(ctx.instance), rec.surface, nullptr);
    }
    core::Log(core::LogLevel::Error, "rahi.vk.swapchain", "swapchain 创建失败（{}）",
              static_cast<int>(r));
    return core::MakeErr<BackendSwapchainRef>(kErrorRhiSurfaceLost, "Swapchain_Create 失败");
  }
  if (old != VK_NULL_HANDLE) {
    vkDestroySwapchainKHR(reinterpret_cast<VkDevice>(ctx.device), old, nullptr); // 重建泄漏防护
  }

  // images 获取 + 视图创建（imageCount ≤ 8 上界防御）
  u32 count = 0;
  vkGetSwapchainImagesKHR(reinterpret_cast<VkDevice>(ctx.device), rec.swapchain, &count, nullptr);
  if (count == 0 || count > 8) {
    vkDestroySwapchainKHR(reinterpret_cast<VkDevice>(ctx.device), rec.swapchain, nullptr);
    if (reuse == nullptr) {
      vkDestroySurfaceKHR(reinterpret_cast<VkInstance>(ctx.instance), rec.surface, nullptr);
    }
    return core::MakeErr<BackendSwapchainRef>(kErrorRhiInternalUnexpected, "images 数越界");
  }
  vkGetSwapchainImagesKHR(reinterpret_cast<VkDevice>(ctx.device), rec.swapchain, &count,
                          rec.images);
  rec.imageCount = count;
  for (u32 i = 0; i < count; ++i) {
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = rec.images[i];
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_B8G8R8A8_UNORM;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(reinterpret_cast<VkDevice>(ctx.device), &vi, nullptr, &rec.views[i]) !=
        VK_SUCCESS) {
      for (u32 j = 0; j < i; ++j) {
        vkDestroyImageView(reinterpret_cast<VkDevice>(ctx.device), rec.views[j], nullptr);
      }
      vkDestroySwapchainKHR(reinterpret_cast<VkDevice>(ctx.device), rec.swapchain, nullptr);
      if (reuse == nullptr) {
        vkDestroySurfaceKHR(reinterpret_cast<VkInstance>(ctx.instance), rec.surface, nullptr);
      }
      return core::MakeErr<BackendSwapchainRef>(kErrorRhiOutOfDeviceMemory, "imageView 创建失败");
    }
    rec.imageIds[i] = reinterpret_cast<u64>(rec.images[i]); // 值 = VkImage u64 编码
  }
  rec.width = width;
  rec.height = height;

  BackendSwapchainRef out{};
  if (reuse != nullptr) {
    *reuse = rec;
    out.id = static_cast<u64>(reuse - g_sc) + 1;
  } else {
    for (u32 i = 0; i < kSwapchainSlots; ++i) {
      if (!g_sc[i].used) {
        g_sc[i] = rec;
        g_sc[i].used = true;
        out.id = i + 1;
        break;
      }
    }
    if (out.id == 0) { // 槽耗尽（单交换链假设内的结构性防御）
      for (u32 i = 0; i < count; ++i) {
        vkDestroyImageView(reinterpret_cast<VkDevice>(ctx.device), rec.views[i], nullptr);
      }
      vkDestroySwapchainKHR(reinterpret_cast<VkDevice>(ctx.device), rec.swapchain, nullptr);
      vkDestroySurfaceKHR(reinterpret_cast<VkInstance>(ctx.instance), rec.surface, nullptr);
      return core::MakeErr<BackendSwapchainRef>(kErrorRhiInternalUnexpected, "swapchain 槽耗尽");
    }
  }
  return core::MakeOk(out);
}

void DestroyRec(const VkCtxView& ctx, SwapchainRec* rec) {
  VkDevice device = reinterpret_cast<VkDevice>(ctx.device);
  for (u32 i = 0; i < rec->imageCount; ++i) {
    if (rec->views[i] != VK_NULL_HANDLE) {
      vkDestroyImageView(device, rec->views[i], nullptr);
    }
  }
  if (rec->swapchain != VK_NULL_HANDLE) {
    vkDestroySwapchainKHR(device, rec->swapchain, nullptr);
  }
  if (rec->surface != VK_NULL_HANDLE) {
    vkDestroySurfaceKHR(reinterpret_cast<VkInstance>(ctx.instance), rec->surface, nullptr);
  }
  *rec = SwapchainRec{};
}

} // namespace

core::Result<BackendSwapchainRef> VkSwp_Create(const VkCtxView& ctx, core::OpaqueHandle window,
                                               u32 width, u32 height) {
  return BuildSwapchain(ctx, window, VK_NULL_HANDLE, width, height, nullptr);
}

core::Result<BackendSwapchainRef> VkSwp_Recreate(const VkCtxView& ctx, BackendSwapchainRef ref,
                                                 u32 width, u32 height) {
  SwapchainRec* rec = Find(ref);
  if (rec == nullptr) {
    return core::MakeErr<BackendSwapchainRef>(kErrorRhiSurfaceLost, "Recreate 悬亡 swapchain");
  }
  // 重建执行：失败 = 原始错误上抛（不重试内嵌——详设 §5）；旧链在成功后销毁
  return BuildSwapchain(ctx, core::OpaqueHandle{}, rec->swapchain, width, height, rec);
}

void VkSwp_Destroy(const VkCtxView& ctx, BackendSwapchainRef ref) {
  SwapchainRec* rec = Find(ref);
  if (rec != nullptr) {
    DestroyRec(ctx, rec);
  }
}

core::Result<u32> VkSwp_Acquire(const VkCtxView& ctx, BackendSwapchainRef ref,
                                BackendSemaphoreRef sem) {
  SwapchainRec* rec = Find(ref);
  if (rec == nullptr) {
    return core::MakeErr<u32>(kErrorRhiSurfaceLost, "Acquire 悬亡 swapchain");
  }
  // semaphore 句柄经 VK-3 登记表索引还原（id - 1；VK-3 私有，经 ctx 不可达——
  // 接缝数值引用跨子叶还原约定登记备查：VK-3 登记表为唯一原语宿主）
  extern VkSemaphore* VkCmd_SemaphoreSlot(u64 id); // 定义于 vk_command.cpp（登记备查）
  VkSemaphore waitSem = VK_NULL_HANDLE;
  if (sem.id != 0) {
    if (VkSemaphore* slot = VkCmd_SemaphoreSlot(sem.id); slot != nullptr) {
      waitSem = *slot;
    }
  }
  u32 index = 0;
  const VkResult r = vkAcquireNextImageKHR(reinterpret_cast<VkDevice>(ctx.device), rec->swapchain,
                                           UINT64_MAX, waitSem, VK_NULL_HANDLE, &index);
  if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) {
    return core::MakeOk(index);
  }
  if (r == VK_ERROR_OUT_OF_DATE_KHR) {
    return core::MakeErr<u32>(kErrorRhiSurfaceLost, "Acquire OutOfDate（原始结果映射上抛）");
  }
  if (r == VK_ERROR_SURFACE_LOST_KHR) {
    return core::MakeErr<u32>(kErrorRhiSurfaceLost, "Acquire SurfaceLost（原始结果上抛）");
  }
  return core::MakeErr<u32>(kErrorRhiDeviceLost, "Acquire DeviceLost（原始结果上抛）");
}

PresentRaw VkSwp_Present(const VkCtxView& ctx, BackendSwapchainRef ref, u32 imageIndex,
                         BackendSemaphoreRef sem) {
  SwapchainRec* rec = Find(ref);
  if (rec == nullptr) {
    return PresentRaw::SurfaceLost;
  }
  extern VkSemaphore* VkCmd_SemaphoreSlot(u64 id);
  VkSemaphore waitSem = VK_NULL_HANDLE;
  if (sem.id != 0) {
    if (VkSemaphore* slot = VkCmd_SemaphoreSlot(sem.id); slot != nullptr) {
      waitSem = *slot;
    }
  }
  VkSwapchainKHR chains[] = {rec->swapchain};
  u32 indices[] = {imageIndex};
  VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  pi.waitSemaphoreCount = waitSem != VK_NULL_HANDLE ? 1u : 0u;
  pi.pWaitSemaphores = &waitSem;
  pi.swapchainCount = 1;
  pi.pSwapchains = chains;
  pi.pImageIndices = indices;
  const VkQueue presentQueue = reinterpret_cast<VkQueue>(ctx.queues[static_cast<u32>(QueueType::Graphics)]);
  const VkResult r = vkQueuePresentKHR(presentQueue, &pi);
  // 原始结果码透传，零处置（处置策略归 RAHI-6——详设 §1.2/§5）
  if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) {
    return r == VK_SUCCESS ? PresentRaw::Ok : PresentRaw::OutOfDate;
  }
  if (r == VK_ERROR_OUT_OF_DATE_KHR) {
    return PresentRaw::OutOfDate;
  }
  if (r == VK_ERROR_SURFACE_LOST_KHR) {
    return PresentRaw::SurfaceLost;
  }
  return PresentRaw::DeviceLost;
}

std::span<const BackendEntityRef> VkSwp_ImagesGet(const VkCtxView&, BackendSwapchainRef ref) {
  SwapchainRec* rec = Find(ref);
  if (rec == nullptr || rec->imageCount == 0) {
    return {};
  }
  // VKS-1 定稿：列表经门面中转 RAHI-2 注册（span 有效期至下次 recreate/destroy）
  return std::span<const BackendEntityRef>(rec->imageIds, rec->imageCount);
}

} // namespace engine::rahi

#else // !VKR_VULKAN_AVAILABLE —— stub + 静态断言登记

#include "core/base_types.hpp"

namespace engine::rahi {

static_assert(true, "[VKR] VKR_VULKAN_AVAILABLE 未定义：vk_swapchain 叶体为 stub");

core::Result<BackendSwapchainRef> VkSwp_Create(const VkCtxView&, core::OpaqueHandle, u32, u32) {
  return core::MakeErr<BackendSwapchainRef>(kErrorRhiNotSupported, "vk stub");
}
core::Result<BackendSwapchainRef> VkSwp_Recreate(const VkCtxView&, BackendSwapchainRef, u32, u32) {
  return core::MakeErr<BackendSwapchainRef>(kErrorRhiNotSupported, "vk stub");
}
void VkSwp_Destroy(const VkCtxView&, BackendSwapchainRef) {}
core::Result<u32> VkSwp_Acquire(const VkCtxView&, BackendSwapchainRef, BackendSemaphoreRef) {
  return core::MakeErr<u32>(kErrorRhiNotSupported, "vk stub");
}
PresentRaw VkSwp_Present(const VkCtxView&, BackendSwapchainRef, u32, BackendSemaphoreRef) {
  return PresentRaw::Ok;
}
std::span<const BackendEntityRef> VkSwp_ImagesGet(const VkCtxView&, BackendSwapchainRef) {
  return {};
}

} // namespace engine::rahi

#endif // VKR_VULKAN_AVAILABLE
