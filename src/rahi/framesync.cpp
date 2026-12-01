// =============================================================================
// RAHI-3 帧槽与同步 · 叶子实现（framesync.cpp）
// 详设路径：docs/rahi/framesync_detailed_design.md（v1.0 已冻结）——逐节对账
// 职责：帧槽环 / FrameBegin（GPU-R01 唯一合法 CPU 等待点）/ FrameEnd（排空触发
//       3→2 + GpuStats 置备）/ FlushIdle（THR-R09 白名单）/ fence/semaphore 池 /
//       Shared 退化 no-op 标记 / 背压探测（>4ms×3 帧告警，FSY-1 硬编码口径）。
// =============================================================================

#include "rahi/rahi_abi.h"
#include "rahi_backend.h"
#include "rahi_device_internal.h"
#include "rahi_framesync_internal.h"
#include "rahi_resource_internal.h"

#include "core/memory.hpp"
#include "core/platform.hpp" // NowSeconds（背压窗口计时）

#include <chrono>
#include <new>
#include <thread>

namespace engine::rahi {
namespace {

inline constexpr u32 kBackpressureWindowFrames = 3;   // FSY-1：告警线（宪法口径硬编码）
inline constexpr double kBackpressureThresholdMs = 4.0;
inline constexpr u64 kFenceWaitTimeoutNs = 5ull * 1000 * 1000 * 1000; // 单 fence 有界 5s
inline constexpr u32 kMaxConsecutiveDeviceLost = 3;   // 连续丢失告警线（Fatal 决策归上层）

struct FrameSlot {
  BackendFenceRef fence{};
  BackendSemaphoreRef imageAvailable{};
  BackendSemaphoreRef renderFinished{};
};

struct FrameSyncState {
  FrameSlot* slots = nullptr;
  u32 slotCount = 0;
  u32 backpressureStreak = 0; // 背压窗口（滚动 3 帧）
  u32 consecutiveDeviceLost = 0;
  bool gpuStatsDirty = false; // FSY-2：FrameEnd 排空之后置备
  u64 prevTimestampRaw = 0;
  f64 lastFrameGpuMs = 0.0;
};

[[nodiscard]] FrameSyncState* State(const RhiDevice* device) noexcept {
  // 拉取面只读消费（[Any]）：const 语义下槽位访问——写路径仍受 [Render]/[Game] 约束
  return static_cast<FrameSyncState*>(
      LeafState_Get(const_cast<RhiDevice*>(device), LeafStage::FrameSync));
}

} // namespace

// =============================================================================
// 装配钩子（详设 §4.1：帧槽环构造 → per-slot fence/semaphore 创建 → no-op 标记）
// =============================================================================
core::ErrorCode FrameSync_Init(RhiDevice* device, const AssembleContext& ctx) {
  void* mem = core::MemAlloc(sizeof(FrameSyncState), 64, MemTag::RAHI);
  if (mem == nullptr) {
    return 0x0001'0001;
  }
  FrameSyncState* st = new (mem) FrameSyncState();
  st->slotCount = device->maxInFlightFrames;
  st->slots = static_cast<FrameSlot*>(
      core::MemAlloc(sizeof(FrameSlot) * st->slotCount, 64, MemTag::RAHI));
  if (st->slots == nullptr) {
    st->~FrameSyncState();
    core::MemFree(st);
    return 0x0001'0001;
  }
  for (u32 i = 0; i < st->slotCount; ++i) {
    st->slots[i] = FrameSlot{};
    st->slots[i].fence = device->backend->FenceCreate(i);
    st->slots[i].imageAvailable = device->backend->SemaphoreCreate(i * 2);
    st->slots[i].renderFinished = device->backend->SemaphoreCreate(i * 2 + 1);
    if (!st->slots[i].fence.IsValid() || !st->slots[i].imageAvailable.IsValid() ||
        !st->slots[i].renderFinished.IsValid()) {
      core::Log(core::LogLevel::Error, "rahi.framesync", "帧槽同步原语创建失败（slot={}）", i);
      FrameSync_Teardown(device);
      return kErrorRhiDeviceLost; // 结构性失败：按设备级失败映射上抛
    }
  }
  // 契约：FenceCreate 初始为已信号状态（首帧 FrameBegin 零等待通过）
  LeafState_Set(device, LeafStage::FrameSync, st);
  core::Log(core::LogLevel::Info, "rahi.framesync", "FrameSync 装配完成（slots={}，access={}）",
            st->slotCount, static_cast<u32>(device->queueMap.access));
  (void)ctx;
  return core::kErrorOk;
}

void FrameSync_Teardown(RhiDevice* device) {
  FrameSyncState* st = State(device);
  if (st == nullptr) {
    return;
  }
  // THR-R09 配合：FlushIdle 已由编排层先行调用；此处原语销毁（结构性残留断言）
  if (st->slots != nullptr) {
    for (u32 i = 0; i < st->slotCount; ++i) {
      if (st->slots[i].imageAvailable.IsValid()) {
        device->backend->SemaphoreDestroy(st->slots[i].imageAvailable);
      }
      if (st->slots[i].renderFinished.IsValid()) {
        device->backend->SemaphoreDestroy(st->slots[i].renderFinished);
      }
      if (st->slots[i].fence.IsValid()) {
        device->backend->FenceDestroy(st->slots[i].fence);
      }
    }
    core::MemFree(st->slots);
  }
  st->~FrameSyncState();
  core::MemFree(st);
  LeafState_Set(device, LeafStage::FrameSync, nullptr);
}

// =============================================================================
// FrameBegin（[Render]；GPU-R01 唯一合法 CPU 等待点：等待并回收该 slot fence）
// =============================================================================
FrameBeginResult FrameSync_FrameBegin(RhiDevice* device, u32 frameSlot) {
  FrameSyncState* st = State(device);
  // 越界断言（禁静默容忍，详设 §5）；RELEASE 钳制 + 告警
  KASSERT(frameSlot < st->slotCount, "frameSlot 越界（{} >= {}）", frameSlot, st->slotCount);
  if (frameSlot >= st->slotCount) {
    core::Log(core::LogLevel::Error, "rahi.framesync", "frameSlot 越界钳制（{} → 0）", frameSlot);
    frameSlot = 0;
  }

  FrameBeginResult result{};
  const double waitStart = core::NowSeconds();
  const core::ErrorCode waitErr = device->backend->FenceWait(st->slots[frameSlot].fence, kFenceWaitTimeoutNs);
  const double waitedMs = (core::NowSeconds() - waitStart) * 1000.0;
  result.gpuBackpressureMs = static_cast<float>(waitedMs);

  if (waitErr != core::kErrorOk) {
    // DeviceLost → 隔离帧（跳本帧渲染，Game 线程照常）；连续 N 帧 → 上层 Fatal（模块外）
    result.error = waitErr;
    result.frameFailed = true;
    if (++st->consecutiveDeviceLost >= kMaxConsecutiveDeviceLost) {
      core::Log(core::LogLevel::Error, "rahi.framesync",
                "连续 {} 帧 DeviceLost（Fatal 决策归上层编排）", st->consecutiveDeviceLost);
    }
    return result;
  }
  st->consecutiveDeviceLost = 0;
  device->backend->FenceReset(st->slots[frameSlot].fence); // 回收槽位：fence 复位待本帧提交

  // 背压探测（>4ms×3 帧告警，不阻塞；FSY-1 硬编码口径）
  if (waitedMs > kBackpressureThresholdMs) {
    if (++st->backpressureStreak >= kBackpressureWindowFrames) {
      core::Log(core::LogLevel::Warn, "rahi.framesync",
                "GPU 背压：FrameBegin 等待 {:.2f}ms 连续 {} 帧（>4ms×3 告警线）", waitedMs,
                st->backpressureStreak);
    }
  } else {
    st->backpressureStreak = 0;
  }

  // 帧计数推进 + 当前槽位登记（RAHI-2 安全队列记账消费；屏障令牌代际输入）
  device->frameCounter.fetch_add(1, std::memory_order_relaxed);
  device->currentFrameSlot = frameSlot;
  return result;
}

// =============================================================================
// FrameEnd（[Render]；FSY-2 顺序契约：先 SafeQueue_Drain（3→2），后置备标记）
// =============================================================================
void FrameSync_FrameEnd(RhiDevice* device) {
  FrameSyncState* st = State(device);

  // timestamp 汇总（能力缺失 → 0，RAHI-4 no-op 上游一致）
  if (device->caps.features[static_cast<u32>(GpuFeature::Timestamps)]) {
    const u64 raw = device->backend->TimestampRawRead();
    if (st->prevTimestampRaw != 0 && raw > st->prevTimestampRaw) {
      st->lastFrameGpuMs =
          static_cast<f64>(raw - st->prevTimestampRaw) * device->caps.timestampPeriod / 1.0e6;
    }
    st->prevTimestampRaw = raw;
  }

  // 排空帧尾安全队列已信号项（触发侧；数据与执行归 RAHI-2）
  u32 signaled[kLeafStageCount];
  u32 signaledCount = 0;
  for (u32 i = 0; i < st->slotCount; ++i) {
    if (device->backend->FenceIsSignaled(st->slots[i].fence)) {
      signaled[signaledCount++] = i;
    }
  }
  const u32 released = Resource_SafeQueue_Drain(device, std::span<const u32>(signaled, signaledCount));
  core::Log(core::LogLevel::Trace, "rahi.framesync", "FrameEnd 排空安全队列 {} 项", released);

  // GpuStats 置备（FSY-2：排空之后；RAHI-7 拉取口径——读 Dirty 触发聚合）
  st->gpuStatsDirty = true;
}

// =============================================================================
// FlushIdle（[Game]；THR-R09 关停白名单：全量 fence 有界等待；非白名单拒绝）
// =============================================================================
core::ErrorCode FrameSync_FlushIdle(RhiDevice* device) {
  if (device == nullptr) {
    return kErrorRhiInvalidHandle;
  }
  // 白名单口径（FSY-3 登记：Owner 线程 + 关停编排段）：非 [Game] Owner 调用拒绝
  if (std::this_thread::get_id() != device->ownerThread) {
    KASSERT(false, "FlushIdle 白名单外调用（非 [Game] Owner 线程）");
    return kErrorRhiInvalidParam; // 拒绝 + DEBUG 断言（详设 §5）
  }
  FrameSyncState* st = State(device);
  for (u32 i = 0; i < st->slotCount; ++i) {
    const core::ErrorCode err = device->backend->FenceWait(st->slots[i].fence, kFenceWaitTimeoutNs);
    if (err != core::kErrorOk) {
      core::Log(core::LogLevel::Error, "rahi.framesync",
                "FlushIdle fence 等待失败（slot={}，code={:#x}）——编排层上报 App", i, err);
      return err; // 超时/丢失：编排层终止决策（详设 §4.4）
    }
  }
  return core::kErrorOk; // 成功证明：本轮已提交 GPU 工作全部完成
}

// =============================================================================
// RAHI-4 消费面（O(1) 供给）
// =============================================================================
GpuFenceRef FrameSync_Fence_Get(RhiDevice* device, u32 frameSlot) {
  FrameSyncState* st = State(device);
  KASSERT(frameSlot < st->slotCount, "Fence_Get 越界（{}）", frameSlot);
  if (frameSlot >= st->slotCount) {
    return {};
  }
  return GpuFenceRef{st->slots[frameSlot].fence.id}; // GPU-R04 校验真值源
}

SemaphorePair FrameSync_SemaphorePair_Acquire(RhiDevice* device, u32 frameSlot) {
  FrameSyncState* st = State(device);
  KASSERT(frameSlot < st->slotCount, "SemaphorePair_Acquire 越界（{}）", frameSlot);
  SemaphorePair pair{};
  if (frameSlot < st->slotCount) {
    pair.imageAvailable = GpuSemaphoreRef{st->slots[frameSlot].imageAvailable.id};
    pair.renderFinished = GpuSemaphoreRef{st->slots[frameSlot].renderFinished.id};
  }
  return pair;
}

bool FrameSync_Semaphore_NoOpBridge(const RhiDevice* device) {
  return device->queueMap.access == QueueAccess::Shared; // §5.4：跨族 semaphore no-op 化
}

// =============================================================================
// RAHI-7 拉取面
// =============================================================================
bool FrameSync_GpuStats_Dirty(const RhiDevice* device) {
  return State(device)->gpuStatsDirty;
}

void FrameSync_ClearDirty(RhiDevice* device) {
  State(device)->gpuStatsDirty = false;
}

f64 FrameSync_Timestamp_Frame_Get(const RhiDevice* device) {
  return State(device)->lastFrameGpuMs;
}

// =============================================================================
// 公共 API 实现（rahi_abi.h 契约）
// =============================================================================
FrameBeginResult FrameBegin(RhiDevice* device, u32 frameSlot) {
  return FrameSync_FrameBegin(device, frameSlot);
}

void FrameEnd(RhiDevice* device) {
  FrameSync_FrameEnd(device);
}

core::ErrorCode FlushIdle(RhiDevice* device) {
  return FrameSync_FlushIdle(device);
}

[[maybe_unused]] const bool kFrameSyncHookRegistered =
    LeafHook_Register(LeafStage::FrameSync, &FrameSync_Init, &FrameSync_Teardown);

} // namespace engine::rahi
