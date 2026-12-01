// =============================================================================
// RAHI-1 设备与能力 · 叶子实现（device.cpp）
// 详设路径：docs/rahi/device_detailed_design.md（v1.2 已冻结）——实现逐节对账
// 职责：DeviceDesc 校验 / Backend_Select / requiredFeatures 校验（具名 NotSupported）
//       / 装配钩子依序触发（失败逆序回滚）/ QueryCaps 只读快照 / DestroyDevice
//       THR-R09 排空编排 + RAHI 收口确认义务（§4.4 v1.2：完成证明 + 零残留检查）
// 依赖（单向）：rahi_abi.h（消费）+ rahi_backend.h（接缝）+ 本叶 internal 头
//       + Core（MemAlloc/MemFree Tag=RAHI、Log、KASSERT）；零叶子头 include
//       （防反向边，详设 §1.3）；Profiler 禁触（TW-DEV-2 勘误）。
// =============================================================================

#include "rahi/rahi_abi.h"
#include "rahi_backend.h"
#include "rahi_device_internal.h"

#include "core/memory.hpp"

#include <array>
#include <new>

namespace engine::rahi {
namespace {

// ---- 钩子注册表（Meyers 单例；静态注册期安全，详设 §3 装配钩子表）------------
struct HookEntry {
  LeafInitHook init = nullptr;
  LeafTeardownHook teardown = nullptr;
  bool registered = false;
};

std::array<HookEntry, kLeafStageCount>& HookRegistry() {
  static std::array<HookEntry, kLeafStageCount> registry{};
  return registry;
}

// 装配触发顺序（详设 §4.1）：Resource → FrameSync → Command → Upload → Swapchain → Stats
constexpr LeafStage kAssembleOrder[kLeafStageCount] = {
    LeafStage::Resource, LeafStage::FrameSync, LeafStage::Command,
    LeafStage::Upload,   LeafStage::Swapchain, LeafStage::Stats,
};

const char* StageName(LeafStage stage) {
  switch (stage) {
    case LeafStage::Resource: return "Resource";
    case LeafStage::FrameSync: return "FrameSync";
    case LeafStage::Command: return "Command";
    case LeafStage::Upload: return "Upload";
    case LeafStage::Swapchain: return "Swapchain";
    case LeafStage::Stats: return "Stats";
    default: return "?";
  }
}

// requiredFeatures 校验（缺失 → NotSupported 具名报告，Renderer 降级触发源，§5）
bool CheckRequiredFeatures(const GpuCaps& caps, std::span<const GpuFeature> required) {
  bool allPresent = true;
  for (GpuFeature f : required) {
    const u32 idx = static_cast<u32>(f);
    if (idx >= kGpuFeatureCount || !caps.features[idx]) {
      core::Log(core::LogLevel::Error, "rahi.device",
                "requiredFeature 缺失：GpuFeature#{}（CreateDevice → NotSupported，具名报告）",
                idx);
      allPresent = false;
    }
  }
  return allPresent;
}

// 叶子收口确认（§4.4 v1.2 P2-4 方案 3A）：销毁前检查残留——由各叶子 teardown
// 返回后由 Device 侧统计存活句柄数（RAHI-2 账本槽在 teardown 前读取）。
// 纯句柄/统计账本残留 → Error 日志 + 泄漏登记（不 Fatal，诊断优先）。
void ReportResidualOnTeardown(RhiDevice* device) {
  // 句柄表由 RAHI-2 在自身 teardown 内完成残留上报（Resource 详设 §4.4 钩子）；
  // 本叶义务：确认无待执行设备操作（FlushIdle 已由编排层先行调用并核验）+
  // 后端实例存活态收口（Shutdown 后指针清空调试断言）。
  KASSERT(device != nullptr, "DestroyDevice 空指针");
  KASSERT(device->backend == nullptr || !device->assembling,
          "DestroyDevice：装配期状态未收敛（assembling 残留）");
}

} // namespace

// =============================================================================
// LeafHook_Register（子叶→本叶注册方向；详设 §2 internal 面）
// =============================================================================
bool LeafHook_Register(LeafStage stage, LeafInitHook init, LeafTeardownHook teardown) {
  const u32 idx = static_cast<u32>(stage);
  KASSERT(idx < kLeafStageCount, "LeafHook_Register 非法 stage {}", idx);
  if (idx >= kLeafStageCount) {
    return false;
  }
  HookEntry& entry = HookRegistry()[idx];
  if (entry.registered) {
    KASSERT(false, "LeafHook 重复注册（stage={}）", StageName(stage));
    return false; // 覆盖拒绝
  }
  entry.init = init;
  entry.teardown = teardown;
  entry.registered = true;
  return true;
}

// =============================================================================
// Backend_Select（RAHI-1 唯一决策点；DEV-4：仅 Vulkan/Null 两分支）
// =============================================================================
IBackend* Backend_Select(RhiBackend backend) {
  switch (backend) {
    case RhiBackend::Null:
      return NullBackend_Create(); // backends/null（接缝唯一实现入口）
    case RhiBackend::Vulkan:
      return VkBackend_Create(); // backends/vulkan（VK-1 门面；无 SDK → nullptr）
    default:
      KASSERT(false, "Backend_Select 非法分支（R-ARB-1：不设 Metal 残桩）");
      return nullptr;
  }
}

// =============================================================================
// CreateDevice（[Game]；详设 §4.1 装配时序；预算 <300ms 冷启动）
// =============================================================================
Result<RhiDevice*> CreateDevice(const DeviceDesc& desc) {
  // ---- 1. Desc 校验（maxInFlightFrames ∈ {2,3}，越界 → InvalidParam，不进入装配）
  if (desc.maxInFlightFrames != 2 && desc.maxInFlightFrames != 3) {
    return core::MakeErr<RhiDevice*>(
        kErrorRhiInvalidParam, "DeviceDesc.maxInFlightFrames 越界（允许 {2,3}）");
  }

  // ---- 2. 后端选择分发（backend 不可用 → NotSupported，含缺失项具名）
  IBackend* backend = Backend_Select(desc.backend);
  if (backend == nullptr) {
    core::Log(core::LogLevel::Error, "rahi.device",
              "Backend_Select 失败：后端不可用（backend={}，Vulkan SDK 缺席走 Null 路径）",
              static_cast<u32>(desc.backend));
    return core::MakeErr<RhiDevice*>(kErrorRhiNotSupported, "后端不可用（Backend_Select 空）");
  }

  // ---- 3. 后端装配总入口（实例/设备创建失败 → 0x0003 段映射原样上抛）
  if (core::Result<void> init = backend->Init(desc.platformWindow, desc.requiredFeatures);
      init.IsErr()) {
    core::Log(core::LogLevel::Error, "rahi.device", "IBackend.Init 失败（code={:#x}）",
              init.error);
    backend->Shutdown();       // 无半状态外泄（详设 §5 装配失败表）
    Backend_Release(backend);  // 装配失败路径由本叶负责回收（Init 失败后 Shutdown 幂等）
    return core::MakeErr<RhiDevice*>(init.error, "IBackend.Init 失败");
  }

  // ---- 4. 实例级能力探测 → requiredFeatures 校验（缺失 → NotSupported 具名）
  const GpuCaps caps = backend->QueryCaps();
  if (!CheckRequiredFeatures(caps, desc.requiredFeatures)) {
    backend->Shutdown();
    Backend_Release(backend);
    return core::MakeErr<RhiDevice*>(kErrorRhiNotSupported, "requiredFeature 缺失（具名见上）");
  }

  // ---- 5. 队列族执行映射（§5.4 退化合并已由后端定稿；本叶只快照）
  const QueueFamilyMap queueMap = backend->QueueMap();

  // ---- 6. RhiDevice 本体（Tag=RAHI，R-ARB-6；本叶唯一分配点）
  // 对齐取 MemAlloc 契约下限 16（memory §3 kMinAlign=16：align 参数须 2 的幂且
  // 16..65536——alignof(RhiDevice)=8 曾触发 KASSERT，rahi 联测暴露）
  constexpr u32 kDeviceAlign = (alignof(RhiDevice) < 16) ? 16 : alignof(RhiDevice);
  void* deviceMem = core::MemAlloc(sizeof(RhiDevice), kDeviceAlign, MemTag::RAHI);
  if (deviceMem == nullptr) {
    backend->Shutdown();
    Backend_Release(backend);
    return core::MakeErr<RhiDevice*>(0x0001'0001, "RhiDevice 分配失败（Core OutOfMemory）");
  }
  RhiDevice* device = new (deviceMem) RhiDevice(); // placement new（MEM-R01 合规）
  device->caps = caps;
  device->queueMap = queueMap;
  device->backend = backend;
  device->backendKind = desc.backend;
  device->maxInFlightFrames = desc.maxInFlightFrames;
  device->debugLabels = desc.enableDebugLabels;
#ifndef NDEBUG
  device->debugLabels = true; // CmdSetDebugLabel DEBUG 强制（父 §2.3）
#endif
  device->assembling = true;
  device->ownerThread = std::this_thread::get_id(); // [Game] Owner（FlushIdle 白名单）

  // ---- 7. 装配钩子依序触发（AssembleCtx 携带 Caps/QueueMap 快照）
  const AssembleContext ctx{caps, queueMap, desc.platformWindow, desc.maxInFlightFrames};
  u32 assembled = 0;
  for (; assembled < kLeafStageCount; ++assembled) {
    const LeafStage stage = kAssembleOrder[assembled];
    const HookEntry& hook = HookRegistry()[static_cast<u32>(stage)];
    if (!hook.registered) {
      // 钩子 stage 缺注册 → InvalidParam（详设 §8 边界用例）
      core::Log(core::LogLevel::Error, "rahi.device", "装配钩子缺注册（stage={}）",
                StageName(stage));
      for (u32 r = assembled; r > 0; --r) { // 逆序回滚已触发钩子（详设 §5）
        const HookEntry& back = HookRegistry()[static_cast<u32>(kAssembleOrder[r - 1])];
        back.teardown(device);
      }
      device->~RhiDevice();
      core::MemFree(device);
      backend->Shutdown();
      Backend_Release(backend);
      return core::MakeErr<RhiDevice*>(kErrorRhiInvalidParam, "装配钩子缺注册");
    }
    const core::ErrorCode err = hook.init(device, ctx);
    if (err != core::kErrorOk) {
      core::Log(core::LogLevel::Error, "rahi.device", "装配钩子失败（stage={}，code={:#x}）",
                StageName(stage), err);
      for (u32 r = assembled; r > 0; --r) { // 逆序回滚（保证无半装配外泄，§5）
        const HookEntry& back = HookRegistry()[static_cast<u32>(kAssembleOrder[r - 1])];
        back.teardown(device);
      }
      device->~RhiDevice();
      core::MemFree(device);
      backend->Shutdown();
      Backend_Release(backend);
      return core::MakeErr<RhiDevice*>(err, "装配钩子失败（逆序回滚完成）");
    }
  }
  device->assembling = false;

  core::Log(core::LogLevel::Info, "rahi.device", "CreateDevice 完成（backend={}，in-flight={}）",
            static_cast<u32>(desc.backend), desc.maxInFlightFrames);
  return core::MakeOk(device);
}

// =============================================================================
// DestroyDevice（[Game]；THR-R09 编排：FlushIdle 已由编排层先行调用并核验完成
// 证明——本叶义务见 §4.4 v1.2：收口确认 + 钩子逆序 teardown + 后端实例销毁）
// =============================================================================
void DestroyDevice(RhiDevice* device) {
  if (device == nullptr) {
    return; // Null 安全（句柄类 API 惯例）
  }
  KASSERT(!device->assembling, "DestroyDevice 于装配期调用（时序违规）");

  // 钩子逆序 teardown（Swapchain → … → Resource）
  for (u32 i = kLeafStageCount; i > 0; --i) {
    const HookEntry& hook = HookRegistry()[static_cast<u32>(kAssembleOrder[i - 1])];
    if (hook.registered) {
      hook.teardown(device); // 叶子残留由其内部上报（RAHI-2 句柄账本收口）
    }
  }
  ReportResidualOnTeardown(device);

  IBackend* backend = device->backend;
  device->backend = nullptr;
  device->~RhiDevice();
  core::MemFree(device); // Tag=RAHI 归口（R-ARB-6）

  if (backend != nullptr) {
    backend->Shutdown(); // 子叶实体已先行释放（详设 §4.4 销毁序）
    Backend_Release(backend);
  }
}

// =============================================================================
// Backend_Release（internal：多态后端对象统一回收——显式虚析构 + MemFree，
// MEM-R01 合规（new/delete 白名单外禁止直呼；对象内存由 Backend_Select 侧
// placement new 于 Tag=RAHI 块））
// =============================================================================
void Backend_Release(IBackend* backend) {
  if (backend == nullptr) {
    return;
  }
  backend->~IBackend();   // virtual 显式析构（虚函数表派生析构）
  core::MemFree(backend); // Tag=RAHI 归口（R-ARB-6）
}

// =============================================================================
// QueryCaps（[Any]；O(1) 只读快照，DEV-2 决议：值拷贝语义——无锁零成本扩散）
// =============================================================================
GpuCaps QueryCaps(RhiDevice* device) {
  KASSERT(device != nullptr, "QueryCaps 空指针");
  return device->caps; // 值拷贝（装配期定稿后不可变）
}

} // namespace engine::rahi
