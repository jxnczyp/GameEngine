// =============================================================================
// RAHI-6 交换链 · 叶子实现（swapchain.cpp）
// 详设路径：docs/rahi/swapchain_detailed_design.md（v1.1 已冻结）——逐节对账
// 职责：初始创建（装配钩子）、AcquireBackbuffer、Outdated/SurfaceLost 处置
//       策略（重试状态机 {Idle, RebuildPending, Rebuilding, RetryWait}）、
//       RecreateSwapchain、SwapchainRecreated 事件发布（GPU-R06，Core 总线）。
// 重建期 backbuffer 句柄语义（SWP-3 已裁定方案 A=立即失效，2026-12-01 追认归档
// M6-ARB-20261201）：重建成功即注册新句柄、旧句柄经 RAHI-2 注销立即失效。
// 单交换链假设（R-ARB-4 预留扩展点，SWP-1：多实例化改造点 = SwapchainState）。
// =============================================================================

#include "rahi/rahi_abi.h"
#include "rahi_backend.h"
#include "rahi_device_internal.h"
#include "rahi_resource_internal.h"
#include "rahi_swapchain_internal.h"

#include "core/eventbus.hpp"
#include "core/memory.hpp"

#include <new>

namespace engine::rahi {
namespace {

inline constexpr u32 kMaxConsecutiveRecreateFailures = 8; // SWP-2 open：上限后交上层 Fatal
inline constexpr u32 kBackbufferMax = 8; // 交换链 image 数上界（VkSurfaceCapabilities 常规）

// 重试状态机（详设 §3；自有内存 Tag=RAHI）
enum class RebuildState : u8 { Idle, RebuildPending, Rebuilding, RetryWait };

struct SwapchainState {
  BackendSwapchainRef swapchain{};
  TexHandle backbuffers[kBackbufferMax];
  u32 backbufferCount = 0;
  u32 currentImageIndex = 0;
  u32 width = 0;
  u32 height = 0;
  RebuildState state = RebuildState::Idle;
  u32 consecutiveFailures = 0;
  core::EventId recreatedEvent = core::kInvalidEventId; // "rahi.swapchain.recreated"
  core::OpaqueHandle window{};     // 授权句柄仅转发（不驻留原生句柄副本出接缝）
  BackendSemaphoreRef acquireSems[3] = {}; // acquire 配对信号量（每槽位一枚）
  // RAHI-6 偏差已复核采纳（方案 A 追认，2026-12-01，归档 M6-ARB-20261201）：
  // vks 详设 §3「ImageIndex 环与 semaphore 消费衔接（RAHI-3 供给的 sem 经门面）」
  // 与 swapchain 详设 §1.3「禁 RAHI-3 反向」存在消费面 tension——6→3 禁边约束
  // 下叶内消化：acquire 配对信号量归交换链配对状态自持（经接缝原语面创建/销毁，
  // 生命周期随 swapchain；不触碰 RAHI-3 fence/semaphore 槽位语义）。
  // vks 详设已同步补注记勘误（docs/rahi/vk_swapchain_detailed_design.md）。
};

[[nodiscard]] SwapchainState* State(const RhiDevice* device) noexcept {
  return static_cast<SwapchainState*>(
      LeafState_Get(const_cast<RhiDevice*>(device), LeafStage::Swapchain));
}

// images→backbuffer 登记协作（VKS-1 路线③定稿：Images_Get 列表经门面中转 RAHI-2）
core::ErrorCode RegisterImages(RhiDevice* device, SwapchainState* st) {
  const std::span<const BackendEntityRef> images = device->backend->ImagesGet(st->swapchain);
  if (images.empty() || images.size() > kBackbufferMax) {
    core::Log(core::LogLevel::Error, "rahi.swapchain",
              "Images_Get 列表异常（size={}）——结构性错误", images.size());
    return kErrorRhiInternalUnexpected; // 防御：后端违反 VKS-1 协作契约
  }
  TextureDesc desc{};
  desc.width = st->width;
  desc.height = st->height;
  desc.format = TextureFormat::BGRA8Unorm; // v1-evolving：真值经后端 Caps（SWP-4）
  for (u32 i = 0; i < images.size(); ++i) {
    st->backbuffers[i] = Resource_RegisterBackbuffer(device, images[i], desc);
    if (!st->backbuffers[i].IsValid()) {
      return kErrorRhiInvalidHandle; // 句柄表耗尽 → 注册失败回滚（详设 §8）
    }
  }
  st->backbufferCount = static_cast<u32>(images.size());
  return core::kErrorOk;
}

void UnregisterImages(SwapchainState* st) {
  for (u32 i = 0; i < st->backbufferCount; ++i) {
    st->backbuffers[i] = TexHandle::Null();
  }
  st->backbufferCount = 0;
}

// SwapchainRecreated 事件发布（GPU-R06：Core 事件总线；Renderer 任意 Pass 边界消费）
void PublishRecreated(RhiDevice* device, SwapchainState* st) {
  if (st->recreatedEvent == core::kInvalidEventId) {
    return;
  }
  struct Payload { // v1-evolving（SWP-4：新尺寸/格式；本帧末有效零拷贝）
    u32 width;
    u32 height;
    u32 format;
  } payload{st->width, st->height, static_cast<u32>(TextureFormat::BGRA8Unorm)};
  core::Publish(core::Event{st->recreatedEvent, 1,
                            std::span<const u8>(reinterpret_cast<const u8*>(&payload),
                                                sizeof(Payload))});
  core::Log(core::LogLevel::Info, "rahi.swapchain", "SwapchainRecreated 已发布（{}x{}）",
            st->width, st->height);
  (void)device;
}

// 重建执行（接缝下沉 VK-4；失败 = false 待重试，计数 +1——详设 §5）
bool ExecuteRecreate(RhiDevice* device, SwapchainState* st) {
  st->state = RebuildState::Rebuilding;
  const auto result = device->backend->SwapchainRecreate(st->swapchain, st->width, st->height);
  if (result.IsErr() || !result.value.IsValid()) {
    st->state = RebuildState::RetryWait;
    ++st->consecutiveFailures;
    if (st->consecutiveFailures >= kMaxConsecutiveRecreateFailures) {
      core::Log(core::LogLevel::Error, "rahi.swapchain",
                "重建连续失败 {} 次达上限（Fatal 决策归上层编排）", st->consecutiveFailures);
    } else {
      core::Log(core::LogLevel::Warn, "rahi.swapchain", "RecreateSwapchain 失败（第 {} 次，待重试）",
                st->consecutiveFailures);
    }
    return false;
  }
  // 成功：旧句柄全量注销（SWP-3 语义 A：立即失效）→ 新句柄注册 → 事件发布
  Resource_UnregisterBackbuffers(device);
  UnregisterImages(st);
  st->swapchain = result.value;
  if (const core::ErrorCode err = RegisterImages(device, st); err != core::kErrorOk) {
    core::Log(core::LogLevel::Error, "rahi.swapchain", "重建后 images 注册失败（code={:#x}）", err);
    st->state = RebuildState::RetryWait;
    return false;
  }
  st->state = RebuildState::Idle;
  st->consecutiveFailures = 0;
  PublishRecreated(device, st);
  return true;
}

} // namespace

// =============================================================================
// 装配钩子（详设 §4.1：surface/swapchain 初始创建 → images 登记 → Ready）
// =============================================================================
core::ErrorCode Swapchain_Init(RhiDevice* device, const AssembleContext& ctx) {
  void* mem = core::MemAlloc(sizeof(SwapchainState), 64, MemTag::RAHI);
  if (mem == nullptr) {
    return 0x0001'0001;
  }
  SwapchainState* st = new (mem) SwapchainState();
  st->window = ctx.window;
  st->width = 1280;  // 初始默认尺寸（v1-evolving：窗口尺寸联动归 platform 事件消费侧）
  st->height = 720;
  st->recreatedEvent = core::RegisterEvent("rahi.swapchain.recreated");

  const auto created = device->backend->SwapchainCreate(ctx.window, st->width, st->height);
  if (created.IsErr() || !created.value.IsValid()) {
    core::Log(core::LogLevel::Error, "rahi.swapchain",
              "初始交换链创建失败（code={:#x}）——Result 原始失败返回，不重试", created.error);
    st->~SwapchainState();
    core::MemFree(st);
    return created.IsErr() ? created.error : kErrorRhiSurfaceLost;
  }
  st->swapchain = created.value;
  // acquire 配对信号量组（自持语义见 SwapchainState 偏差登记；槽位数 = in-flight 上界）
  for (u32 i = 0; i < 3; ++i) {
    st->acquireSems[i] = device->backend->SemaphoreCreate(0xFFFFFF00u + i);
    if (!st->acquireSems[i].IsValid()) {
      core::Log(core::LogLevel::Error, "rahi.swapchain", "acquire 信号量创建失败（{}）", i);
      Swapchain_Teardown(device);
      return kErrorRhiDeviceLost;
    }
  }
  if (const core::ErrorCode err = RegisterImages(device, st); err != core::kErrorOk) {
    // DEF-RAHI-5（rahi 联测暴露，swapchain 详设 §5「无半装配状态外泄」）：
    // 失败回滚路径须销毁已创建的 acquire 配对信号量组（Swapchain_Teardown 有
    // 清理而本路径此前遗漏——Null 后端实例随弃无实际泄漏，vk 后端 = 真实
    // semaphore 泄漏）。
    for (u32 i = 0; i < 3; ++i) {
      if (st->acquireSems[i].IsValid()) {
        device->backend->SemaphoreDestroy(st->acquireSems[i]);
        st->acquireSems[i] = BackendSemaphoreRef{}; // 失效防双销
      }
    }
    device->backend->SwapchainDestroy(st->swapchain);
    st->~SwapchainState();
    core::MemFree(st);
    return err;
  }
  LeafState_Set(device, LeafStage::Swapchain, st);
  core::Log(core::LogLevel::Info, "rahi.swapchain", "Swapchain 装配完成（{}x{}，images={}）",
            st->width, st->height, st->backbufferCount);
  return core::kErrorOk;
}

void Swapchain_Teardown(RhiDevice* device) {
  SwapchainState* st = State(device);
  if (st == nullptr) {
    return;
  }
  Resource_UnregisterBackbuffers(device); // backbuffer 句柄全量注销（实体归后端销毁）
  UnregisterImages(st);
  for (u32 i = 0; i < 3; ++i) {
    if (st->acquireSems[i].IsValid()) {
      device->backend->SemaphoreDestroy(st->acquireSems[i]); // 配对状态随链销毁
      st->acquireSems[i] = BackendSemaphoreRef{};
    }
  }
  if (st->swapchain.IsValid()) {
    device->backend->SwapchainDestroy(st->swapchain);
    st->swapchain = BackendSwapchainRef{};
  }
  st->~SwapchainState();
  core::MemFree(st);
  LeafState_Set(device, LeafStage::Swapchain, nullptr);
}

// =============================================================================
// AcquireBackbuffer（[Render] O(1)；Outdated → 置 RebuildPending + 触发重建流程）
// =============================================================================
Result<TexHandle> AcquireBackbuffer(RhiDevice* device) {
  SwapchainState* st = State(device);
  if (!st->swapchain.IsValid()) {
    return core::MakeErr<TexHandle>(kErrorRhiSurfaceLost, "交换链不可用（SurfaceLost 重试中）");
  }
  if (st->state == RebuildState::RebuildPending || st->state == RebuildState::RetryWait) {
    ExecuteRecreate(device, st); // 重建流程触发（本帧跳 present 由调用方配合）
    if (st->state != RebuildState::Idle) {
      return core::MakeErr<TexHandle>(kErrorRhiSurfaceLost, "重建进行中（本帧跳 present）");
    }
  }
  // AcquireImage 执行（等待信号量 = 交换链自持配对状态；槽位取当前帧槽模数）
  const u32 semSlot = device->currentFrameSlot < 3 ? device->currentFrameSlot : 0;
  const auto acquired =
      device->backend->AcquireImage(st->swapchain, st->acquireSems[semSlot]);
  if (acquired.IsErr()) {
    // 原始结果：OutOfDate → 重建流程；SurfaceLost/DeviceLost → 原样上抛
    if (acquired.error == kErrorRhiSurfaceLost || acquired.error == kErrorRhiDeviceLost) {
      return core::MakeErr<TexHandle>(acquired.error, "AcquireImage 失败（原始结果上抛）");
    }
    st->state = RebuildState::RebuildPending; // Outdated 映射（后端约定：非 Lost 错误 = Outdated）
    ExecuteRecreate(device, st);
    return core::MakeErr<TexHandle>(kErrorRhiSurfaceLost, "AcquireImage Outdated → 重建流程");
  }
  if (acquired.value >= st->backbufferCount) {
    KASSERT(false, "AcquireImage 索引越界（{} >= {}）", acquired.value, st->backbufferCount);
    return core::MakeErr<TexHandle>(kErrorRhiInternalUnexpected, "imageIndex 越界");
  }
  st->currentImageIndex = acquired.value;
  return core::MakeOk(st->backbuffers[acquired.value]);
}

// =============================================================================
// RecreateSwapchain（[Render]；Renderer 触发；false = 失败待重试——详设 §2）
// =============================================================================
bool RecreateSwapchain(RhiDevice* device) {
  SwapchainState* st = State(device);
  st->state = RebuildState::RebuildPending;
  return ExecuteRecreate(device, st);
}

// =============================================================================
// RAHI-4 消费面
// =============================================================================
void Swapchain_PresentRaw_Consume(RhiDevice* device, PresentRaw raw) {
  SwapchainState* st = State(device);
  if (raw == PresentRaw::OutOfDate) {
    st->state = RebuildState::RebuildPending; // Outdated → 触发重建流程（GPU-R06）
    core::Log(core::LogLevel::Info, "rahi.swapchain", "Present OutOfDate → RebuildPending");
  } else if (raw == PresentRaw::SurfaceLost) {
    st->state = RebuildState::RetryWait; // SurfaceLost → 重试循环（跳 present/重录空帧配合）
    ++st->consecutiveFailures;
    core::Log(core::LogLevel::Warn, "rahi.swapchain", "Present SurfaceLost → RetryWait（{}）",
              st->consecutiveFailures);
    if (st->consecutiveFailures >= kMaxConsecutiveRecreateFailures) {
      core::Log(core::LogLevel::Error, "rahi.swapchain",
                "SurfaceLost 连续失败 {} 次达上限（Fatal 决策归上层）", st->consecutiveFailures);
    }
  }
  // Ok / DeviceLost：无处置（DeviceLost 已由 RAHI-4 帧标记失败路径处理）
}

BackendSwapchainRef Swapchain_CurrentRef(RhiDevice* device) {
  return State(device)->swapchain;
}

u32 Swapchain_CurrentImageIndex(RhiDevice* device) {
  return State(device)->currentImageIndex;
}

bool Swapchain_RebuildFlag_Get(const RhiDevice* device) {
  const SwapchainState* st = State(device);
  return st->state == RebuildState::RebuildPending || st->state == RebuildState::RetryWait;
}

[[maybe_unused]] const bool kSwapchainHookRegistered =
    LeafHook_Register(LeafStage::Swapchain, &Swapchain_Init, &Swapchain_Teardown);

} // namespace engine::rahi
