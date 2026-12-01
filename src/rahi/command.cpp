// =============================================================================
// RAHI-4 命令录制与提交 · 叶子实现（command.cpp）
// 详设路径：docs/rahi/command_detailed_design.md（v1.0 已冻结）——逐节对账
// 职责：per-slot 命令池与 CmdBuffer 池取还（O(1)）、录制 API 分派与校验、
//       引用跟踪断言（数据自 RAHI-2，End 时校验）、Submit（GPU-R04 fence 校验）、
//       Present 执行点 + PresentRaw 上报（CMD-2 方案 B）、屏障授权链（GPU-R03）。
// 裁剪预案（§1.4 分派表数据化）未触发：录制方法经 vtable 直通后端 Record_*。
// =============================================================================

#include "rahi/rahi_abi.h"
#include "rahi_backend.h"
#include "rahi_command_internal.h"
#include "rahi_device_internal.h"
#include "rahi_framesync_internal.h"
#include "rahi_resource_internal.h"
#include "rahi_swapchain_internal.h"

#include "core/memory.hpp"

#include <functional>
#include <new>

namespace engine::rahi {
namespace {

inline constexpr u32 kMaxCmdBuffersPerSlot = 16; // 提交假设 ≤16 CB/槽（详设 §4.1）
inline constexpr u32 kMaxVertexBuffers = 16;

// ---- CmdBuffer 池对象（opaque 接口对象实现；API-R01）--------------------------
class CommandBufferImpl final : public CmdBuffer {
public:
  void ResetForAcquire(RhiDevice* device, QueueType queue, u32 frameSlot, u64 cmdBufId,
                       BackendCmdBufferRef backendCb) {
    device_ = device;
    queue_ = queue;
    frameSlot_ = frameSlot;
    cmdBufId_ = cmdBufId;
    backendCb_ = backendCb;
    recording_ = false;
    ended_ = false;
  }

  u64 CmdBufId() const noexcept { return cmdBufId_; }
  u32 FrameSlot() const noexcept { return frameSlot_; }
  QueueType Queue() const noexcept { return queue_; }
  BackendCmdBufferRef BackendCb() const noexcept { return backendCb_; }
  bool HasEnded() const noexcept { return ended_; }

  void Begin() override {
    KASSERT(!recording_ && !ended_, "CmdBuffer 重复 Begin（生命周期 = 帧 slot，§3.3）");
    device_->backend->CmdBegin(backendCb_);
    recording_ = true;
  }

  void End() override {
    KASSERT(recording_, "CmdBuffer End 于非录制态");
    // 引用集校验：录制中销毁引用资源 = 违规断言（数据自 RAHI-2，详设 §5）
    const u32 dead = Resource_RefSet_CountDead(device_, cmdBufId_);
    KASSERT(dead == 0, "录制中销毁引用资源 {} 个（MEM-R06 断言数据）", dead);
    device_->backend->CmdEnd(backendCb_);
    recording_ = false;
    ended_ = true;
  }

  void CmdBindPipeline(PipeHandle pipeline) override {
    CheckRecording();
    if (!EnsureAlive(pipeline)) {
      return;
    }
    const BackendEntityRef entity = Resource_Resolve(device_, pipeline);
    Resource_RefSet_Track(device_, cmdBufId_, pipeline);
    // 实体解析经 IBackend 协作分发（VK-1 门面 → VK-5，guardian 意见3）
    device_->backend->RecordBindPipeline(backendCb_, device_->backend->BindEntityResolve(entity));
  }

  void CmdBindVertexBuffers(std::span<const BufHandle> buffers) override {
    CheckRecording();
    BackendEntityRef entities[kMaxVertexBuffers];
    const u32 n = buffers.size() < kMaxVertexBuffers ? static_cast<u32>(buffers.size())
                                                     : kMaxVertexBuffers;
    for (u32 i = 0; i < n; ++i) {
      if (EnsureAlive(buffers[i])) {
        entities[i] = Resource_Resolve(device_, buffers[i]);
        Resource_RefSet_Track(device_, cmdBufId_, buffers[i]);
      } else {
        entities[i] = 0;
      }
    }
    device_->backend->RecordBindVertexBuffers(backendCb_, std::span<const BackendEntityRef>(entities, n));
  }

  void CmdBindIndexBuffer(BufHandle buffer, IndexFormat format) override {
    CheckRecording();
    if (!EnsureAlive(buffer)) {
      return;
    }
    Resource_RefSet_Track(device_, cmdBufId_, buffer);
    device_->backend->RecordBindIndexBuffer(backendCb_, Resource_Resolve(device_, buffer),
                                            static_cast<u32>(format));
  }

  void CmdSetViewport(const Rect& rect) override {
    CheckRecording();
    device_->backend->RecordSetViewport(backendCb_, rect);
  }

  void CmdSetScissor(const Rect& rect) override {
    CheckRecording();
    device_->backend->RecordSetScissor(backendCb_, rect);
  }

  void CmdDraw(u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance) override {
    CheckRecording();
    device_->backend->RecordDraw(backendCb_, vertexCount, instanceCount, firstVertex, firstInstance);
  }

  void CmdDrawIndexed(u32 indexCount, u32 instanceCount, u32 firstIndex, s32 vertexOffset,
                      u32 firstInstance) override {
    CheckRecording();
    device_->backend->RecordDrawIndexed(backendCb_, indexCount, instanceCount, firstIndex,
                                        vertexOffset, firstInstance);
  }

  void CmdBindResources(std::span<const ResourceBinding> bindings) override {
    CheckRecording(); // 绑定类组 v1-evolving【R-ARB-3】：透传后端执行形态占位
    device_->backend->RecordBindResources(backendCb_, bindings);
  }

  void CmdCopyBuffer(BufHandle dst, BufHandle src, u64 dstOffset, u64 srcOffset, u64 size) override {
    CheckRecording();
    if (!EnsureAlive(dst) || !EnsureAlive(src)) {
      return;
    }
    Resource_RefSet_Track(device_, cmdBufId_, dst);
    Resource_RefSet_Track(device_, cmdBufId_, src);
    device_->backend->RecordCopyBuffer(backendCb_, Resource_Resolve(device_, dst),
                                       Resource_Resolve(device_, src), dstOffset, srcOffset, size);
  }

  void CmdCopyTexture(TexHandle dst, TexHandle src) override {
    CheckRecording();
    if (!EnsureAlive(dst) || !EnsureAlive(src)) {
      return;
    }
    Resource_RefSet_Track(device_, cmdBufId_, dst);
    Resource_RefSet_Track(device_, cmdBufId_, src);
    device_->backend->RecordCopyTexture(backendCb_, Resource_Resolve(device_, dst),
                                        Resource_Resolve(device_, src));
  }

  core::ErrorCode CmdPipelineBarrierExplicit(const BarrierDesc& desc, BarrierAuthToken auth) override {
    CheckRecording();
    // GPU-R03：当帧授权令牌校验（伪造/跨帧/跨设备 → 拒绝 + DEBUG 断言）
    const BarrierAuthToken expected = Command_BarrierAuth_Mint(device_);
    if (!auth.IsValid() || auth.value != expected.value) {
      KASSERT(false, "CmdPipelineBarrierExplicit 未授权调用（GPU-R03 名单外）");
      return kErrorRhiBarrierUnauthorized; // 名单外调用拒绝（详设 §5）
    }
    // 屏障纹理实体解析（抽象面职责；后端零句柄语义）+ 引用跟踪
    BackendEntityRef imageEntity = 0;
    if (desc.image.IsValid()) {
      if (!EnsureAlive(desc.image)) {
        return kErrorRhiInvalidHandle;
      }
      Resource_RefSet_Track(device_, cmdBufId_, desc.image);
      imageEntity = Resource_Resolve(device_, desc.image);
    }
    device_->backend->RecordBarrier(backendCb_, desc, imageEntity);
    return core::kErrorOk;
  }

  void CmdTimestamp(std::string_view name) override {
    CheckRecording();
    if (!device_->caps.features[static_cast<u32>(GpuFeature::Timestamps)]) {
      return; // 能力缺失 no-op（CMD-4：查询槽预留退化口径）
    }
    device_->backend->RecordTimestamp(backendCb_, std::hash<std::string_view>{}(name));
  }

  void CmdSetDebugLabel(std::string_view label) override {
    CheckRecording();
    if (!device_->debugLabels) {
      return;
    }
    device_->backend->RecordDebugLabel(backendCb_, label); // DEBUG 强制（device 装配定档）
  }

  core::ErrorCode CmdPushConstants(std::span<const u8> data) override {
    CheckRecording();
    if (data.size() > device_->caps.maxPushConstantsSize) {
      core::Log(core::LogLevel::Warn, "rahi.command",
                "CmdPushConstants 超限（{} > 能力值 {}）→ InvalidParam", data.size(),
                device_->caps.maxPushConstantsSize);
      return kErrorRhiInvalidParam; // 超限拒绝（详设 §8 边界用例）
    }
    device_->backend->RecordPushConstants(backendCb_, data, 0);
    return core::kErrorOk;
  }

private:
  void CheckRecording() const noexcept {
    KASSERT(recording_ && !ended_, "录制 API 于非录制态调用（Begin/End 状态机违规）");
  }

  template <typename H>
  bool EnsureAlive(H handle) {
    if (!handle.IsValid() || !Resource_IsAlive(device_, handle)) {
      KASSERT(false, "录制引用失效/Null 句柄（RAHI-2 TryGet 校验）");
      return false;
    }
    return true;
  }

  RhiDevice* device_ = nullptr;
  BackendCmdBufferRef backendCb_{};
  u64 cmdBufId_ = 0;
  u32 frameSlot_ = 0;
  QueueType queue_ = QueueType::Graphics;
  bool recording_ = false;
  bool ended_ = false;
};

struct CommandState {
  CommandBufferImpl* pool = nullptr; // [slotCount][3][kMaxCmdBuffersPerSlot]
  bool* inUse = nullptr;             // 与 pool 同形
  u64 nextCmdBufId = 1;
  u32 slotCount = 0;
};

[[nodiscard]] CommandState* State(RhiDevice* device) noexcept {
  return static_cast<CommandState*>(LeafState_Get(device, LeafStage::Command));
}

[[nodiscard]] CommandBufferImpl* PoolAt(CommandState* st, u32 slot, u32 queue, u32 idx) noexcept {
  return &st->pool[(slot * 3 + queue) * kMaxCmdBuffersPerSlot + idx];
}

[[nodiscard]] bool* InUseAt(CommandState* st, u32 slot, u32 queue, u32 idx) noexcept {
  return &st->inUse[(slot * 3 + queue) * kMaxCmdBuffersPerSlot + idx];
}

} // namespace

// =============================================================================
// 装配钩子（详设 §4.1：per-slot 命令池构造 → 分派注册）
// =============================================================================
core::ErrorCode Command_Init(RhiDevice* device, const AssembleContext& ctx) {
  void* mem = core::MemAlloc(sizeof(CommandState), 64, MemTag::RAHI);
  if (mem == nullptr) {
    return 0x0001'0001;
  }
  CommandState* st = new (mem) CommandState();
  st->slotCount = device->maxInFlightFrames;
  const u64 poolCount = static_cast<u64>(st->slotCount) * 3 * kMaxCmdBuffersPerSlot;
  st->pool = static_cast<CommandBufferImpl*>(
      core::MemAlloc(sizeof(CommandBufferImpl) * poolCount, 64, MemTag::RAHI));
  st->inUse = static_cast<bool*>(core::MemAlloc(sizeof(bool) * poolCount, 64, MemTag::RAHI));
  if (st->pool == nullptr || st->inUse == nullptr) {
    core::MemFree(st->pool);
    core::MemFree(st->inUse);
    st->~CommandState();
    core::MemFree(st);
    return 0x0001'0001;
  }
  for (u64 i = 0; i < poolCount; ++i) {
    // DEF-RAHI-4（rahi 联测暴露）：CommandBufferImpl 为多态接口对象（API-R01
    // opaque 虚分发面）——MemAlloc 裸内存上多态赋值不写入 vptr（仅构造函数
    // 写入），池对象虚表指针 = 裸内存残留（新页清零档 = nullptr），Acquire 后
    // Begin/End 虚分发 SIGSEGV。placement-new 构造 vptr；销毁统一 Teardown
    // 显式析构（池整块 MemFree，无逐对象 delete）。
    new (st->pool + i) CommandBufferImpl();
    st->inUse[i] = false;
  }
  LeafState_Set(device, LeafStage::Command, st);
  core::Log(core::LogLevel::Info, "rahi.command",
            "Command 装配完成（slots={}，池容量/槽/队={}，Tag=RAHI）", st->slotCount,
            kMaxCmdBuffersPerSlot);
  (void)ctx;
  return core::kErrorOk;
}

void Command_Teardown(RhiDevice* device) {
  CommandState* st = State(device);
  if (st == nullptr) {
    return;
  }
  // 销毁前确保全部 CmdBuffer 已回收（详设 §4.4：FlushIdle 之后）
  const u64 poolCount = static_cast<u64>(st->slotCount) * 3 * kMaxCmdBuffersPerSlot;
  for (u64 i = 0; i < poolCount; ++i) {
    KASSERT(!st->inUse[i], "Command_Teardown：CmdBuffer 未回收（悬出池外，§3.3 禁令）");
  }
  for (u64 i = 0; i < poolCount; ++i) {
    st->pool[i].~CommandBufferImpl(); // placement-new 配对显式析构（DEF-RAHI-4：
                                      // fn 持捕获须释放，后随整块 MemFree）
  }
  core::MemFree(st->inUse);
  core::MemFree(st->pool);
  st->~CommandState();
  core::MemFree(st);
  LeafState_Set(device, LeafStage::Command, nullptr);
}

// =============================================================================
// AcquireCmdBuffer（[Render] O(1) 池取；跨 slot 取池 = 违规断言 GPU-R01）
// =============================================================================
CmdBuffer* Command_Acquire(RhiDevice* device, QueueType queue, u32 frameSlot) {
  CommandState* st = State(device);
  KASSERT(frameSlot < st->slotCount, "AcquireCmdBuffer 跨 slot 取池（{} >= {}，GPU-R01）",
          frameSlot, st->slotCount);
  if (frameSlot >= st->slotCount) {
    return nullptr;
  }
  const u32 q = static_cast<u32>(queue) < 3 ? static_cast<u32>(queue) : 0;
  for (u32 i = 0; i < kMaxCmdBuffersPerSlot; ++i) {
    if (!*InUseAt(st, frameSlot, q, i)) {
      *InUseAt(st, frameSlot, q, i) = true;
      CommandBufferImpl* cb = PoolAt(st, frameSlot, q, i);
      const BackendCmdBufferRef backendCb = device->backend->CmdAcquire(frameSlot, queue);
      cb->ResetForAcquire(device, queue, frameSlot, st->nextCmdBufId++, backendCb);
      return cb;
    }
  }
  KASSERT(false, "CmdBuffer 池耗尽（>{} CB/槽/队）——超提交假设", kMaxCmdBuffersPerSlot);
  return nullptr;
}

CmdBuffer* AcquireCmdBuffer(RhiDevice* device, QueueType queue, u32 frameSlot) {
  return Command_Acquire(device, queue, frameSlot);
}

// =============================================================================
// Submit（[Render]；GPU-R04：fence 仅接受帧槽自有 fence——Fence_Get 校验）
// =============================================================================
core::Result<void> Command_Submit(RhiDevice* device, CmdBuffer* cb,
                                  std::span<const GpuSemaphoreRef> waitSems,
                                  std::span<const GpuSemaphoreRef> signalSems, GpuFenceRef fence) {
  auto* impl = static_cast<CommandBufferImpl*>(cb);
  KASSERT(impl != nullptr && impl->HasEnded(), "Submit 未 End 的 CmdBuffer");
  const GpuFenceRef slotFence = FrameSync_Fence_Get(device, impl->FrameSlot());
  if (!fence.IsValid() || fence.id != slotFence.id) {
    KASSERT(false, "Submit fence 非帧槽自有 fence（GPU-R04 校验失败）");
    return core::MakeErr<void>(kErrorRhiInvalidFence, "Submit fence 校验失败（GPU-R04）");
  }
  // span 转 backend 数值引用（Gpu 引用 id 直通 backend 数值域）
  BackendSemaphoreRef waits[16];
  BackendSemaphoreRef signals[16];
  const u32 nw = waitSems.size() < 16 ? static_cast<u32>(waitSems.size()) : 16;
  const u32 ns = signalSems.size() < 16 ? static_cast<u32>(signalSems.size()) : 16;
  for (u32 i = 0; i < nw; ++i) {
    waits[i] = BackendSemaphoreRef{waitSems[i].id};
  }
  for (u32 i = 0; i < ns; ++i) {
    signals[i] = BackendSemaphoreRef{signalSems[i].id};
  }
  auto result = device->backend->Submit(impl->BackendCb(), std::span<const BackendSemaphoreRef>(waits, nw),
                                        std::span<const BackendSemaphoreRef>(signals, ns),
                                        BackendFenceRef{fence.id});
  Resource_RefSet_Clear(device, impl->CmdBufId()); // 引用集生命周期 = CB 生命周期
  // 池归还（O(1)：槽位定位原位归还；§3.3 禁跨帧缓存由池化保证）
  CommandState* st = State(device);
  const u32 q = static_cast<u32>(impl->Queue());
  for (u32 i = 0; i < kMaxCmdBuffersPerSlot; ++i) {
    if (PoolAt(st, impl->FrameSlot(), q, i) == impl) {
      *InUseAt(st, impl->FrameSlot(), q, i) = false;
      break;
    }
  }
  if (result.IsErr()) {
    core::Log(core::LogLevel::Error, "rahi.command", "Submit 失败（code={:#x}）——帧标记失败路径",
              result.error);
  }
  return result;
}

Result<void> Submit(RhiDevice* device, CmdBuffer* cb, std::span<const GpuSemaphoreRef> waitSems,
                    std::span<const GpuSemaphoreRef> signalSems, GpuFenceRef fence) {
  return Command_Submit(device, cb, waitSems, signalSems, fence);
}

// =============================================================================
// TransferFace（RAHI-5 上传流专用面；GPU-R02 衔接；等价 Acquire/Submit）
// =============================================================================
CmdBuffer* Command_TransferFace_Acquire(RhiDevice* device, u32 frameSlot) {
  return Command_Acquire(device, QueueType::Transfer, frameSlot);
}

core::Result<void> Command_TransferFace_Submit(RhiDevice* device, CmdBuffer* cb,
                                               GpuFenceRef batchFence,
                                               std::span<const GpuSemaphoreRef> signalSems) {
  auto* impl = static_cast<CommandBufferImpl*>(cb);
  KASSERT(impl != nullptr && impl->Queue() == QueueType::Transfer, "TransferFace 非 Transfer CB");
  KASSERT(impl->HasEnded(), "TransferFace_Submit 未 End");
  // 上传批次 fence 为 RAHI-5 自管 fence（非帧槽 fence）：GPU-R04 不适用，仅有效性校验
  if (!batchFence.IsValid()) {
    return core::MakeErr<void>(kErrorRhiInvalidFence, "TransferFace_Submit 无效 fence");
  }
  BackendSemaphoreRef signals[16];
  const u32 ns = signalSems.size() < 16 ? static_cast<u32>(signalSems.size()) : 16;
  for (u32 i = 0; i < ns; ++i) {
    signals[i] = BackendSemaphoreRef{signalSems[i].id};
  }
  auto result =
      device->backend->Submit(impl->BackendCb(), std::span<const BackendSemaphoreRef>{},
                              std::span<const BackendSemaphoreRef>(signals, ns),
                              BackendFenceRef{batchFence.id});
  Resource_RefSet_Clear(device, impl->CmdBufId());
  CommandState* st = State(device);
  const u32 tq = static_cast<u32>(QueueType::Transfer); // 池内 Transfer 列
  for (u32 i = 0; i < kMaxCmdBuffersPerSlot; ++i) {
    if (PoolAt(st, impl->FrameSlot(), tq, i) == impl) {
      *InUseAt(st, impl->FrameSlot(), tq, i) = false;
      break;
    }
  }
  if (result.IsErr()) {
    core::Log(core::LogLevel::Error, "rahi.command", "TransferFace_Submit 失败（code={:#x}）",
              result.error);
  }
  return result;
}

void Command_TransferFace_Abort(RhiDevice* device, CmdBuffer* cb) {
  auto* impl = static_cast<CommandBufferImpl*>(cb);
  KASSERT(impl != nullptr && impl->Queue() == QueueType::Transfer, "Abort 非 Transfer CB");
  CommandState* st = State(device);
  // 弃用路径记账归还（M6-EVO-20261201 CmdRelease 接口演进）：Abort 不经
  // Submit，v1 冻结接口下后端记账槽沿 Abort 流单调泄漏（null 侧帧循环哨兵
  // 用例实测耗尽）——归还原语闭合记账环。
  device->backend->CmdRelease(impl->BackendCb());
  const u32 tq = static_cast<u32>(QueueType::Transfer);
  for (u32 i = 0; i < kMaxCmdBuffersPerSlot; ++i) {
    if (PoolAt(st, impl->FrameSlot(), tq, i) == impl) {
      *InUseAt(st, impl->FrameSlot(), tq, i) = false;
      return;
    }
  }
  KASSERT(false, "TransferFace_Abort：CB 不在池中（池账本破坏）");
}

BackendCmdBufferRef Command_CmdBufferBackendRef(const CmdBuffer* cb) {
  return static_cast<const CommandBufferImpl*>(cb)->BackendCb();
}

SemaphorePair Command_SemaphorePair_Acquire(RhiDevice* device, u32 frameSlot) {
  return FrameSync_SemaphorePair_Acquire(device, frameSlot); // →RAHI-3 供给面（4→3 合法边）
}

bool Command_Semaphore_NoOpBridge(const RhiDevice* device) {
  return FrameSync_Semaphore_NoOpBridge(device);
}

// =============================================================================
// Present 执行点（[Render]；原始结果：OK 返回；Outdated/SurfaceLost 上报 RAHI-6
// （不做处置，CMD-2 方案 B）；DeviceLost → Result 错误（帧标记失败路径，§4.2））
// =============================================================================
core::Result<void> Command_Present(RhiDevice* device, GpuSemaphoreRef imageReadySem) {
  const BackendSwapchainRef swapchain = Swapchain_CurrentRef(device);
  if (!swapchain.IsValid()) {
    return core::MakeErr<void>(kErrorRhiSurfaceLost, "Present：交换链不可用（重建中）");
  }
  const u32 imageIndex = Swapchain_CurrentImageIndex(device);
  const PresentRaw raw =
      device->backend->PresentExecute(swapchain, imageIndex, BackendSemaphoreRef{imageReadySem.id});
  if (raw == PresentRaw::DeviceLost) {
    core::Log(core::LogLevel::Error, "rahi.command", "Present DeviceLost → 帧标记失败");
    return core::MakeErr<void>(kErrorRhiDeviceLost, "Present DeviceLost");
  }
  if (raw == PresentRaw::OutOfDate || raw == PresentRaw::SurfaceLost) {
    Command_PresentRaw_Report(device, raw); // 原始结果上报（处置归 RAHI-6）
  }
  return core::MakeOk();
}

Result<void> Present(RhiDevice* device, GpuSemaphoreRef imageReadySem) {
  return Command_Present(device, imageReadySem);
}

void Command_PresentRaw_Report(RhiDevice* device, PresentRaw raw) {
  Swapchain_PresentRaw_Consume(device, raw); // 4→6 边：唯一上报通道（消费点唯一）
}

// =============================================================================
// GPU-R03 屏障授权链（令牌 = device 盐 ⊕ 当帧计数；跨帧/跨设备即失效）
// =============================================================================
BarrierAuthToken Command_BarrierAuth_Mint(RhiDevice* device) {
  const u64 salt = reinterpret_cast<u64>(device) | 0x9E3779B97F4A7C15ull;
  u64 token = (salt << 32) ^ (salt >> 17) ^
              (static_cast<u64>(device->frameCounter.load(std::memory_order_relaxed)) * 0x2545F4914F6CDD1Dull);
  token = token == 0 ? 1 : token; // 0 保留 = 无效
  return BarrierAuthToken{token};
}

BarrierAuthToken BarrierAuth_Current(RhiDevice* device) {
  return Command_BarrierAuth_Mint(device); // 公开授权面（[Render]；名单机读登记 ARB-D07）
}

core::ErrorCode Command_Barrier_RecordAuthorized(RhiDevice* device, CmdBuffer* cb,
                                                 const BarrierDesc& desc) {
  // RAHI.internal 固定屏障点（present/upload 内置屏障）：名单条目 [RAHI.internal]
  return cb->CmdPipelineBarrierExplicit(desc, Command_BarrierAuth_Mint(device));
}

[[maybe_unused]] const bool kCommandHookRegistered =
    LeafHook_Register(LeafStage::Command, &Command_Init, &Command_Teardown);

} // namespace engine::rahi
