// =============================================================================
// VK-1 Vulkan 设备上下文 · 叶子实现（vk_device.cpp）
// 详设路径：docs/rahi/vk_device_detailed_design.md（v1.1 已冻结）——逐节对账
// 门控：VKR_VULKAN_AVAILABLE 定义时编译真实实现；否则 stub + 静态断言登记。
// 门面分发表（详设 §4.2 唯一分发权威，VK-5 协作分发显式登记）：
//   init/caps/queuemap → 本叶；resource.* → VK-2；cmd.* → VK-3；
//   swapchain.* → VK-4；pipeline.create → VK-5；cmd.bind_pipeline/push_constants
//   实体解析 → VK-5（执行协作分发路径）；upload.* → VK-6。
// =============================================================================

#include "vk_device.h"

#if defined(VKR_VULKAN_AVAILABLE)

#include "vk_command.h"
#include "vk_pipeline.h"
#include "vk_resource.h"
#include "vk_swapchain.h"
#include "vk_upload.h"

// （vk_swapchain.h 于下方门面 Swapchain_* 分发落点必需）

#include "core/memory.hpp"

#include <atomic>
#include <new>
#include <vector>

#include <vulkan/vulkan.h>

namespace engine::rahi {
namespace {

// ---- VMA 类分配器（VKD-3 open：自研最小封装——三堆内存类型索引 + 字节账本）----
struct VkMemAllocator {
  VkDevice device = VK_NULL_HANDLE;
  u32 memTypeIndex[kMemoryClassCount] = {};
  bool valid[kMemoryClassCount] = {};
  std::atomic<u64> bytesUsed[kMemoryClassCount] = {};
};

// ---- 装配态（门面实例持有；随 Init/Shutdown 生命周期）------------------------
struct VkDeviceState {
  VkInstance instance = VK_NULL_HANDLE;
  VkPhysicalDevice physical = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  VkMemAllocator allocator{};
  VkCtxView view{};
  bool initialized = false;
};

VkDeviceState g_state; // 门面单例装配态（Init 前零初始化；DEP-R04 目录内静态持有）

// ---- 失败映射（详设 §5：0x0003 段映射表叶内落点）------------------------------
[[nodiscard]] core::ErrorCode MapVkResult(VkResult r, const char* what) {
  switch (r) {
    case VK_SUCCESS: return core::kErrorOk;
    case VK_ERROR_OUT_OF_DEVICE_MEMORY:
    case VK_ERROR_OUT_OF_HOST_MEMORY:
      return kErrorRhiOutOfDeviceMemory;
    case VK_ERROR_SURFACE_LOST_KHR: return kErrorRhiSurfaceLost;
    case VK_ERROR_EXTENSION_NOT_PRESENT: return kErrorRhiExtensionMissing;
    case VK_ERROR_DEVICE_LOST: return kErrorRhiDeviceLost;
    default:
      core::Log(core::LogLevel::Error, "rahi.vk.device", "{} 失败（VkResult={}）", what, static_cast<int>(r));
      return kErrorRhiDeviceLost; // 其余设备级失败按 DeviceLost 上抛（详设 §5）
  }
}

// ---- 实例创建（扩展/校验层 DEBUG；headless 探测可容忍缺失扩展）----------------
[[nodiscard]] VkResult CreateInstance(VkInstance* out) {
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.apiVersion = VK_API_VERSION_1_2;
  const char* layers[] = {"VK_LAYER_KHRONOS_validation"};
  const char* exts[] = {"VK_KHR_surface"};
#ifdef __APPLE__
  const char* macExts[] = {"VK_KHR_surface", "VK_EXT_metal_surface"};
  VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  ci.pApplicationInfo = &app;
  ci.enabledExtensionCount = 2;
  ci.ppEnabledExtensionNames = macExts;
#ifndef NDEBUG
  ci.enabledLayerCount = 1;
  ci.ppEnabledLayerNames = layers;
#endif
  return vkCreateInstance(&ci, nullptr, out);
#else
  VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  ci.pApplicationInfo = &app;
  ci.enabledExtensionCount = 1;
  ci.ppEnabledExtensionNames = exts;
#ifndef NDEBUG
  ci.enabledLayerCount = 1;
  ci.ppEnabledLayerNames = layers;
#endif
  return vkCreateInstance(&ci, nullptr, out);
#endif
}

// ---- 物理设备选择与队列族探测（requiredFeatures 探测执行，DEV-3 兜底：首个
// 满足图形族设备；异常族数时最小可用映射——详设 §9 VKD-4 登记）----------------
struct PhysPick {
  VkPhysicalDevice device = VK_NULL_HANDLE;
  u32 graphicsFamily = 0xFFFFFFFFu;
  u32 transferFamily = 0xFFFFFFFFu;
  u32 computeFamily = 0xFFFFFFFFu;
  bool supportsFeatures = false;
};

[[nodiscard]] bool PickPhysicalDevice(VkInstance inst, std::span<const GpuFeature> required,
                                      PhysPick* out) {
  u32 count = 0;
  vkEnumeratePhysicalDevices(inst, &count, nullptr);
  if (count == 0) {
    return false;
  }
  std::vector<VkPhysicalDevice> devices(count);
  vkEnumeratePhysicalDevices(inst, &count, devices.data());
  for (VkPhysicalDevice pd : devices) {
    u32 qCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &qCount, nullptr);
    if (qCount == 0) {
      continue; // DEV-3 兜底：异常族数跳过
    }
    std::vector<VkQueueFamilyProperties> qf(qCount);
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &qCount, qf.data());
    PhysPick pick{};
    pick.device = pd;
    for (u32 i = 0; i < qCount; ++i) {
      if ((qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0 && pick.graphicsFamily == 0xFFFFFFFFu) {
        pick.graphicsFamily = i;
      }
      if ((qf[i].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0 && pick.computeFamily == 0xFFFFFFFFu &&
          i != pick.graphicsFamily) {
        pick.computeFamily = i;
      }
      if ((qf[i].queueFlags & VK_QUEUE_TRANSFER_BIT) != 0 && pick.transferFamily == 0xFFFFFFFFu &&
          i != pick.graphicsFamily) {
        pick.transferFamily = i;
      }
    }
    if (pick.computeFamily == 0xFFFFFFFFu) {
      pick.computeFamily = pick.graphicsFamily; // 无独立 Compute：退化（AsyncCompute=false）
    }
    if (pick.transferFamily == 0xFFFFFFFFu) {
      pick.transferFamily = pick.graphicsFamily; // 无独立 Transfer：退化（§5.4）
    }
    if (pick.graphicsFamily == 0xFFFFFFFFu) {
      continue; // 无图形族：非渲染适配设备
    }
    // requiredFeatures 探测（具名缺失 → NotSupported 由调用方登记）
    VkPhysicalDeviceFeatures f{};
    vkGetPhysicalDeviceFeatures(pd, &f);
    bool ok = true;
    for (GpuFeature feat : required) {
      switch (feat) {
        case GpuFeature::AsyncCompute: ok = ok && (pick.computeFamily != pick.graphicsFamily); break;
        case GpuFeature::Timestamps: ok = ok && f.pipelineStatisticsQuery; break;
        case GpuFeature::BC7: ok = ok && f.textureCompressionBC; break;
        case GpuFeature::ASTC: ok = ok && f.textureCompressionASTC_LDR; break;
        case GpuFeature::RayTracingQuery: ok = false; break; // 预留：v1 不支持
        default: break;
      }
    }
    pick.supportsFeatures = ok;
    *out = pick;
    return true; // 取首个可渲染设备（多 GPU 策略属抽象面，登记 open）
  }
  return false;
}

// ---- 能力表填充（实例级探测执行 → GpuCaps 快照）------------------------------
[[nodiscard]] GpuCaps BuildCaps(const PhysPick& pick) {
  GpuCaps caps{};
  VkPhysicalDeviceProperties props{};
  vkGetPhysicalDeviceProperties(pick.device, &props);
  caps.maxTextureSize = props.limits.maxImageDimension2D;
  caps.maxPushConstantsSize = props.limits.maxPushConstantsSize;
  caps.texelRowAlignment =
      props.limits.optimalBufferCopyRowPitchAlignment != 0
          ? static_cast<u32>(props.limits.optimalBufferCopyRowPitchAlignment)
          : 4; // MoltenVK 非 4 对齐契约（父 §3.2）
  caps.minUniformOffsetAlignment = static_cast<u32>(props.limits.minUniformBufferOffsetAlignment);
  caps.timestampPeriod = props.limits.timestampPeriod;
  VkPhysicalDeviceFeatures f{};
  vkGetPhysicalDeviceFeatures(pick.device, &f);
  caps.features[static_cast<u32>(GpuFeature::AsyncCompute)] =
      pick.computeFamily != pick.graphicsFamily;
  caps.features[static_cast<u32>(GpuFeature::Timestamps)] = f.pipelineStatisticsQuery;
  caps.features[static_cast<u32>(GpuFeature::BC7)] = f.textureCompressionBC;
  caps.features[static_cast<u32>(GpuFeature::ASTC)] = f.textureCompressionASTC_LDR;
  caps.supportedFormatsMask = (1ull << static_cast<u32>(TextureFormat::RGBA8Unorm)) |
                              (1ull << static_cast<u32>(TextureFormat::BGRA8Unorm)) |
                              (1ull << static_cast<u32>(TextureFormat::D24S8)) |
                              (1ull << static_cast<u32>(TextureFormat::D32));
  caps.queueMap.family[0] = pick.graphicsFamily;
  caps.queueMap.family[1] = pick.transferFamily;
  caps.queueMap.family[2] = pick.computeFamily;
  // §5.4 执行映射：三族物理同族 → Shared 退化标记（上层契约不变）
  caps.queueMap.access = (pick.graphicsFamily == pick.transferFamily &&
                          pick.transferFamily == pick.computeFamily)
                             ? QueueAccess::Shared
                             : QueueAccess::Exclusive;
  return caps;
}

// ---- 三堆内存类型索引选择（VKR-1 退化：统一内存设备三索引可同值，分列语义保持）
void SelectMemoryTypes(VkPhysicalDevice pd, VkMemAllocator* alloc) {
  VkPhysicalDeviceMemoryProperties mp{};
  vkGetPhysicalDeviceMemoryProperties(pd, &mp);
  auto pick = [&](VkMemoryPropertyFlags want) -> u32 {
    for (u32 i = 0; i < mp.memoryTypeCount; ++i) {
      if ((mp.memoryTypes[i].propertyFlags & want) == want) {
        return i;
      }
    }
    return 0xFFFFFFFFu;
  };
  const u32 deviceLocal = pick(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  const u32 hostVisible = pick(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  const u32 hostCached = pick(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
  alloc->memTypeIndex[static_cast<u32>(MemoryClass::DeviceLocal)] =
      deviceLocal != 0xFFFFFFFFu ? deviceLocal : 0;
  alloc->memTypeIndex[static_cast<u32>(MemoryClass::UploadHostVisible)] =
      hostVisible != 0xFFFFFFFFu ? hostVisible : alloc->memTypeIndex[0];
  alloc->memTypeIndex[static_cast<u32>(MemoryClass::ReadbackHostVisible)] =
      hostCached != 0xFFFFFFFFu ? hostCached
                                : alloc->memTypeIndex[static_cast<u32>(MemoryClass::UploadHostVisible)];
  for (u32 i = 0; i < kMemoryClassCount; ++i) {
    alloc->valid[i] = true;
  }
}

// =============================================================================
// VkBackend：IBackend 门面唯一实现（细粒度多接口分发；VKD-1 冻结形态）
// =============================================================================
class VkBackend final : public IBackend {
public:
  core::Result<void> Init(core::OpaqueHandle window,
                          std::span<const GpuFeature> requiredFeatures) override {
    if (g_state.initialized) {
      return core::MakeErr<void>(kErrorRhiInvalidParam, "VkBackend 重复 Init");
    }
    VkResult r = CreateInstance(&g_state.instance);
    if (r != VK_SUCCESS) {
      return core::MakeErr<void>(MapVkResult(r, "vkCreateInstance"), "实例创建失败");
    }
    PhysPick pick{};
    if (!PickPhysicalDevice(g_state.instance, requiredFeatures, &pick) ||
        !pick.supportsFeatures) {
      vkDestroyInstance(g_state.instance, nullptr);
      g_state.instance = VK_NULL_HANDLE;
      // required 缺失具名报告由 RAHI-1 承担；此处区分无设备 vs 能力缺失
      return core::MakeErr<void>(
          kErrorRhiNotSupported,
          pick.device == VK_NULL_HANDLE ? "无可用物理设备" : "requiredFeatures 探测缺失");
    }
    g_state.physical = pick.device;

    // 逻辑设备（队列创建三族；扩展：swapchain）
    const float prio = 1.0f;
    u32 families[3] = {pick.graphicsFamily, pick.transferFamily, pick.computeFamily};
    VkDeviceQueueCreateInfo qci[3]{};
    u32 uniqueCount = 0;
    u32 unique[3];
    for (u32 i = 0; i < 3; ++i) {
      bool dup = false;
      for (u32 j = 0; j < uniqueCount; ++j) {
        dup = dup || unique[j] == families[i];
      }
      if (!dup) {
        unique[uniqueCount++] = families[i];
      }
    }
    for (u32 i = 0; i < uniqueCount; ++i) {
      qci[i] = VkDeviceQueueCreateInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
      qci[i].queueFamilyIndex = unique[i];
      qci[i].queueCount = 1;
      qci[i].pQueuePriorities = &prio;
    }
    const char* devExts[] = {"VK_KHR_swapchain"};
    VkPhysicalDeviceFeatures feats{};
    feats.textureCompressionBC = VK_TRUE;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = uniqueCount;
    dci.pQueueCreateInfos = qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = devExts;
    dci.pEnabledFeatures = &feats;
    r = vkCreateDevice(g_state.physical, &dci, nullptr, &g_state.device);
    if (r != VK_SUCCESS) {
      vkDestroyInstance(g_state.instance, nullptr);
      g_state.instance = VK_NULL_HANDLE;
      return core::MakeErr<void>(MapVkResult(r, "vkCreateDevice"), "逻辑设备创建失败");
    }
    for (u32 q = 0; q < 3; ++q) {
      vkGetDeviceQueue(g_state.device, families[q], 0,
                       reinterpret_cast<VkQueue*>(&g_state.view.queues[q]));
    }
    g_state.view.queueMap = BuildCaps(pick).queueMap;

    // VMA 类分配器装配（唯一实例归本叶；子叶只读引用）
    g_state.allocator.device = g_state.device;
    SelectMemoryTypes(g_state.physical, &g_state.allocator);
    g_state.view.instance = reinterpret_cast<u64>(g_state.instance);
    g_state.view.physicalDevice = reinterpret_cast<u64>(g_state.physical);
    g_state.view.device = reinterpret_cast<u64>(g_state.device);
    g_state.view.allocator = reinterpret_cast<u64>(&g_state.allocator);
    g_state.view.window = window;
    g_state.view.apiVersion = VK_API_VERSION_1_2;

    // 子叶装配（拓扑序 L1：resource/command/pipeline/upload；VK-4 无独立装配）
    if (core::ErrorCode err = Vk_Resource_Init(g_state.view); err != core::kErrorOk) {
      Shutdown();
      return core::MakeErr<void>(err, "VK-2 装配失败");
    }
    if (core::ErrorCode err = Vk_Pipeline_Init(g_state.view); err != core::kErrorOk) {
      Vk_Resource_Shutdown(g_state.view);
      Shutdown();
      return core::MakeErr<void>(err, "VK-5 装配失败");
    }
    if (core::ErrorCode err = Vk_Command_Init(g_state.view); err != core::kErrorOk) {
      Vk_Pipeline_Shutdown(g_state.view);
      Vk_Resource_Shutdown(g_state.view);
      Shutdown();
      return core::MakeErr<void>(err, "VK-3 装配失败");
    }
    if (core::ErrorCode err = Vk_Upload_Init(g_state.view); err != core::kErrorOk) {
      Vk_Command_Shutdown(g_state.view);
      Vk_Pipeline_Shutdown(g_state.view);
      Vk_Resource_Shutdown(g_state.view);
      Shutdown();
      return core::MakeErr<void>(err, "VK-6 装配失败");
    }
    g_state.initialized = true;
    core::Log(core::LogLevel::Info, "rahi.vk.device", "Vulkan 装配完成（device={}）",
              reinterpret_cast<void*>(g_state.device));
    return core::MakeOk();
  }

  void Shutdown() override {
    if (g_state.initialized) {
      Vk_Upload_Shutdown(g_state.view);
      Vk_Command_Shutdown(g_state.view);
      Vk_Pipeline_Shutdown(g_state.view);
      Vk_Resource_Shutdown(g_state.view);
    }
    if (g_state.device != VK_NULL_HANDLE) {
      vkDeviceWaitIdle(g_state.device);
      vkDestroyDevice(g_state.device, nullptr);
      g_state.device = VK_NULL_HANDLE;
    }
    if (g_state.instance != VK_NULL_HANDLE) {
      vkDestroyInstance(g_state.instance, nullptr);
      g_state.instance = VK_NULL_HANDLE;
    }
    g_state = VkDeviceState{};
  }

  [[nodiscard]] GpuCaps QueryCaps() override {
    PhysPick pick{};
    pick.device = g_state.physical;
    pick.graphicsFamily = g_state.view.queueMap.family[0];
    pick.transferFamily = g_state.view.queueMap.family[1];
    pick.computeFamily = g_state.view.queueMap.family[2];
    GpuCaps caps = BuildCaps(pick);
    caps.queueMap = g_state.view.queueMap;
    return caps;
  }

  [[nodiscard]] QueueFamilyMap QueueMap() override { return g_state.view.queueMap; }

  // ---- 门面分发：资源面 → VK-2 ------------------------------------------------
  [[nodiscard]] core::Result<BackendEntityRef> CreateBuffer(const BufferDesc& d) override {
    return VkRes_CreateBuffer(g_state.view, d);
  }
  [[nodiscard]] core::Result<BackendEntityRef> CreateTexture(const TextureDesc& d) override {
    return VkRes_CreateTexture(g_state.view, d);
  }
  [[nodiscard]] core::Result<BackendEntityRef> CreateSampler(const SamplerDesc& d) override {
    return VkRes_CreateSampler(g_state.view, d);
  }
  void DestroyEntity(BackendEntityRef ref) override { VkRes_Destroy(g_state.view, ref); }
  [[nodiscard]] VramPerClass VramActual() const override { return VkRes_VramActual(g_state.view); }

  // ---- 门面分发：管线面 → VK-5（VK-5 协作分发路径显式登记，详设 §4.2）--------
  [[nodiscard]] core::Result<BackendEntityRef> PipelineCreate(const PipelineDesc& d) override {
    return VkPlp_Create(g_state.view, d);
  }
  void PipelineDestroy(BackendEntityRef ref) override { VkPlp_Destroy(g_state.view, ref); }
  [[nodiscard]] BackendPipelineHandle BindEntityResolve(BackendEntityRef ref) override {
    return VkPlp_Resolve(g_state.view, ref); // cmd.bind_pipeline 实体解析中转
  }
  [[nodiscard]] bool PushConstantsLayout_Get(BackendEntityRef ref, u32& outOffset,
                                             u32& outSize) const override {
    return VkPlp_PushConstantsLayout(g_state.view, ref, outOffset, outSize);
  }
  [[nodiscard]] core::ErrorCode BindShape_Register(u32 shape) override {
    return VkPlp_BindShapeRegister(g_state.view, shape); // R-ARB-3 占位
  }

  // ---- 门面分发：命令面 → VK-3 ------------------------------------------------
  [[nodiscard]] BackendCmdBufferRef CmdAcquire(u32 frameSlot, QueueType queue) override {
    return VkCmd_Acquire(g_state.view, frameSlot, queue);
  }
  void CmdBegin(BackendCmdBufferRef cb) override { VkCmd_Begin(g_state.view, cb); }
  void CmdEnd(BackendCmdBufferRef cb) override { VkCmd_End(g_state.view, cb); }
  void CmdRelease(BackendCmdBufferRef cb) override { VkCmd_Release(g_state.view, cb); }
  void RecordBindPipeline(BackendCmdBufferRef cb, BackendPipelineHandle p) override {
    VkCmd_RecordBindPipeline(g_state.view, cb, p);
  }
  void RecordBindVertexBuffers(BackendCmdBufferRef cb, std::span<const BackendEntityRef> b) override {
    VkCmd_RecordBindVertexBuffers(g_state.view, cb, b);
  }
  void RecordBindIndexBuffer(BackendCmdBufferRef cb, BackendEntityRef b, u32 fmt) override {
    VkCmd_RecordBindIndexBuffer(g_state.view, cb, b, fmt);
  }
  void RecordSetViewport(BackendCmdBufferRef cb, const Rect& r) override {
    VkCmd_RecordSetViewport(g_state.view, cb, r);
  }
  void RecordSetScissor(BackendCmdBufferRef cb, const Rect& r) override {
    VkCmd_RecordSetScissor(g_state.view, cb, r);
  }
  void RecordDraw(BackendCmdBufferRef cb, u32 vc, u32 ic, u32 fv, u32 fi) override {
    VkCmd_RecordDraw(g_state.view, cb, vc, ic, fv, fi);
  }
  void RecordDrawIndexed(BackendCmdBufferRef cb, u32 ic, u32 inst, u32 fi, s32 vo, u32 fii) override {
    VkCmd_RecordDrawIndexed(g_state.view, cb, ic, inst, fi, vo, fii);
  }
  void RecordBindResources(BackendCmdBufferRef cb, std::span<const ResourceBinding> b) override {
    VkCmd_RecordBindResources(g_state.view, cb, b);
  }
  void RecordCopyBuffer(BackendCmdBufferRef cb, BackendEntityRef d, BackendEntityRef s, u64 o1,
                        u64 o2, u64 n) override {
    VkCmd_RecordCopyBuffer(g_state.view, cb, d, s, o1, o2, n);
  }
  void RecordCopyTexture(BackendCmdBufferRef cb, BackendEntityRef d, BackendEntityRef s) override {
    VkCmd_RecordCopyTexture(g_state.view, cb, d, s);
  }
  void RecordBarrier(BackendCmdBufferRef cb, const BarrierDesc& d,
                     BackendEntityRef imageEntity) override {
    VkCmd_RecordBarrier(g_state.view, cb, d, imageEntity);
  }
  void RecordTimestamp(BackendCmdBufferRef cb, u64 nameHash) override {
    VkCmd_RecordTimestamp(g_state.view, cb, nameHash);
  }
  void RecordDebugLabel(BackendCmdBufferRef cb, std::string_view label) override {
    VkCmd_RecordDebugLabel(g_state.view, cb, label);
  }
  void RecordPushConstants(BackendCmdBufferRef cb, std::span<const u8> data, u32 layoutOffset) override {
    VkCmd_RecordPushConstants(g_state.view, cb, data, layoutOffset);
  }
  [[nodiscard]] core::Result<void> Submit(BackendCmdBufferRef cb,
                                          std::span<const BackendSemaphoreRef> waits,
                                          std::span<const BackendSemaphoreRef> signals,
                                          BackendFenceRef fence) override {
    return VkCmd_Submit(g_state.view, cb, waits, signals, fence);
  }

  // ---- 门面分发：同步原语面 → VK-3 --------------------------------------------
  [[nodiscard]] BackendFenceRef FenceCreate(u32 slotTag) override {
    return VkCmd_FenceCreate(g_state.view, slotTag);
  }
  void FenceDestroy(BackendFenceRef f) override { VkCmd_FenceDestroy(g_state.view, f); }
  [[nodiscard]] core::ErrorCode FenceWait(BackendFenceRef f, u64 timeoutNs) override {
    return VkCmd_FenceWait(g_state.view, f, timeoutNs);
  }
  [[nodiscard]] bool FenceIsSignaled(BackendFenceRef f) const override {
    return VkCmd_FenceIsSignaled(g_state.view, f);
  }
  void FenceReset(BackendFenceRef f) override { VkCmd_FenceReset(g_state.view, f); }
  [[nodiscard]] BackendSemaphoreRef SemaphoreCreate(u32 pairTag) override {
    return VkCmd_SemaphoreCreate(g_state.view, pairTag);
  }
  void SemaphoreDestroy(BackendSemaphoreRef s) override {
    VkCmd_SemaphoreDestroy(g_state.view, s);
  }
  [[nodiscard]] u64 TimestampRawRead() override { return VkCmd_TimestampRawRead(g_state.view); }

  // ---- 门面分发：交换链面 → VK-4 ----------------------------------------------
  [[nodiscard]] core::Result<BackendSwapchainRef> SwapchainCreate(core::OpaqueHandle w, u32 wd,
                                                                  u32 h) override {
    return VkSwp_Create(g_state.view, w, wd, h);
  }
  [[nodiscard]] core::Result<BackendSwapchainRef> SwapchainRecreate(BackendSwapchainRef s, u32 wd,
                                                                    u32 h) override {
    return VkSwp_Recreate(g_state.view, s, wd, h);
  }
  void SwapchainDestroy(BackendSwapchainRef s) override { VkSwp_Destroy(g_state.view, s); }
  [[nodiscard]] core::Result<u32> AcquireImage(BackendSwapchainRef s, BackendSemaphoreRef sem) override {
    return VkSwp_Acquire(g_state.view, s, sem);
  }
  [[nodiscard]] PresentRaw PresentExecute(BackendSwapchainRef s, u32 idx, BackendSemaphoreRef sem) override {
    return VkSwp_Present(g_state.view, s, idx, sem);
  }
  [[nodiscard]] std::span<const BackendEntityRef> ImagesGet(BackendSwapchainRef s) override {
    return VkSwp_ImagesGet(g_state.view, s); // VKS-1：列表经门面中转 RAHI-2 注册
  }

  // ---- 门面分发：上传面 → VK-6 ------------------------------------------------
  [[nodiscard]] core::Result<u64> StagingAcquireBlock(u64 size) override {
    return VkUpl_StagingAcquire(g_state.view, size);
  }
  [[nodiscard]] void* StagingBlockPtr(u64 block) override {
    return VkUpl_StagingPtr(g_state.view, block);
  }
  void StagingReleaseBlock(u64 block) override { VkUpl_StagingRelease(g_state.view, block); }
  [[nodiscard]] core::Result<void> UploadCopyRecord(BackendCmdBufferRef cb, BackendEntityRef dst,
                                                    std::span<const UploadCopyRegion> regions) override {
    return VkUpl_CopyRecord(g_state.view, cb, dst, regions);
  }
  [[nodiscard]] core::Result<void> UploadTransferSubmit(BackendCmdBufferRef cb,
                                                        BackendSemaphoreRef graphicsSem) override {
    return VkUpl_TransferSubmit(g_state.view, cb, graphicsSem);
  }
};

} // namespace

const VkCtxView* Vk_CtxView() { return &g_state.view; }

IBackend* VkBackend_Create() {
  // 对齐取 MemAlloc 契约下限 16（memory §3 kMinAlign=16；同 null_backend 修正口径）
  constexpr u32 kBackendAlign = (alignof(VkBackend) < 16) ? 16 : alignof(VkBackend);
  void* mem = core::MemAlloc(sizeof(VkBackend), kBackendAlign, core::MemTag::RAHI);
  if (mem == nullptr) {
    return nullptr;
  }
  return new (mem) VkBackend();
}

} // namespace engine::rahi

#else // !VKR_VULKAN_AVAILABLE —— 叶体降级 stub + 静态断言登记（任务书门控决策）

#include "core/base_types.hpp"

namespace engine::rahi {

// 静态断言登记：Vulkan SDK 缺席，vk_* 叶体降级为 stub（不破坏其余叶编译；
// 装配期 Backend_Select(Vulkan) → VkBackend_Create 返回 nullptr → RAHI-1
// NotSupported 具名报告 → Renderer 走 Null 后端降级路径）
static_assert(true, "[VKR] VKR_VULKAN_AVAILABLE 未定义：vk_device 叶体为 stub");

const VkCtxView* Vk_CtxView() { return nullptr; }

IBackend* VkBackend_Create() { return nullptr; }

// 子叶装配钩子的 stub 定义归属各子叶 .cpp（vk_resource/vk_command/vk_pipeline/
// vk_upload 各自双分支带定义）——本叶 stub 不再重复定义（重复符号防线）。

} // namespace engine::rahi

#endif // VKR_VULKAN_AVAILABLE
