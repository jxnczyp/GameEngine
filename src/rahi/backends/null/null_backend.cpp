// =============================================================================
// RAHI-B2 Null 后端 · 叶子实现（null_backend.cpp）
// 详设路径：docs/rahi/null_backend_detailed_design.md（v1.1 已冻结）——§2 清单
// 逐项镜像：Init 恒成功（features 全接受）/ Caps 全 false / 记账透传（递增 id）/
// QueueMap 三族→单虚拟队列 Shared / 全 no-op 提交呈现 / FrameBegin 零阻塞 /
// fence 立即信号（NB-1 方案 A）/ Timestamp 恒 0 / VramActual 全 0。
// 失败码映射表空集：结构性不可达路径 DEBUG 断言兜底（详设 §5）。
// 线程：镜像接缝标注；本叶无自有线程。每帧空跑 ≤10µs 目标（全 O(1) no-op）。
// =============================================================================

#include "null_backend.h"

#include "core/memory.hpp"

#include <array>
#include <new>

namespace engine::rahi {
namespace {

class NullBackend final : public IBackend {
public:
  // ---- 生命周期/能力面（恒成功；全 false 保守能力表）-----------------------
  core::Result<void> Init(core::OpaqueHandle /*window*/,
                          std::span<const GpuFeature> /*required*/) override {
    // 哑 staging 缓冲（16MB 全覆盖单块上限；载荷写即弃——空跑无 GPU 消费方，NB-2）
    if (dummyStaging_ == nullptr) {
      dummyStaging_ = static_cast<unsigned char*>(core::MemAlloc(
          kDummyStagingBytes, 64, core::MemTag::RAHI));
      if (dummyStaging_ == nullptr) {
        return core::MakeErr<void>(0x0001'0001, "Null staging 哑缓冲分配失败");
      }
    }
    return core::MakeOk();
  }

  void Shutdown() override {
    core::MemFree(dummyStaging_);
    dummyStaging_ = nullptr;
  }

  [[nodiscard]] GpuCaps QueryCaps() override {
    GpuCaps caps{}; // 全 false（{AsyncCompute=false, Timestamps=false, BC7=false, ASTC=false…}）
    caps.maxTextureSize = 4096;
    caps.maxPushConstantsSize = 0; // 保守：PushConstants 全拒绝（能力 0）
    caps.texelRowAlignment = 4;
    caps.minUniformOffsetAlignment = 256;
    caps.timestampPeriod = 0.0;
    caps.supportedFormatsMask = (1ull << static_cast<u32>(TextureFormat::RGBA8Unorm)) |
                                (1ull << static_cast<u32>(TextureFormat::BGRA8Unorm));
    // queueFamilies：三族 → 单虚拟队列（0 号），QueueAccess=Shared（§5.4 退化）
    caps.queueMap.family[static_cast<u32>(QueueType::Graphics)] = 0;
    caps.queueMap.family[static_cast<u32>(QueueType::Transfer)] = 0;
    caps.queueMap.family[static_cast<u32>(QueueType::Compute)] = 0;
    caps.queueMap.access = QueueAccess::Shared;
    return caps;
  }

  [[nodiscard]] QueueFamilyMap QueueMap() override { return QueryCaps().queueMap; }

  // ---- 资源面（记账透传：恒成功 + 递增 id；不做任何分配）---------------------
  [[nodiscard]] core::Result<BackendEntityRef> CreateBuffer(const BufferDesc& desc) override {
    (void)desc;
    return core::MakeOk<BackendEntityRef>(NextEntityId());
  }
  [[nodiscard]] core::Result<BackendEntityRef> CreateTexture(const TextureDesc& desc) override {
    (void)desc;
    return core::MakeOk<BackendEntityRef>(NextEntityId());
  }
  [[nodiscard]] core::Result<BackendEntityRef> CreateSampler(const SamplerDesc& desc) override {
    (void)desc;
    return core::MakeOk<BackendEntityRef>(NextEntityId());
  }
  void DestroyEntity(BackendEntityRef /*ref*/) override {} // no-op；记账注销透传（RAHI-2 账本扣减触发）
  [[nodiscard]] VramPerClass VramActual() const override { return VramPerClass{}; } // 全 0（对账基线）

  // ---- 管线面 ----------------------------------------------------------------
  [[nodiscard]] core::Result<BackendEntityRef> PipelineCreate(const PipelineDesc& desc) override {
    (void)desc;
    return core::MakeOk<BackendEntityRef>(NextEntityId());
  }
  void PipelineDestroy(BackendEntityRef /*ref*/) override {}
  [[nodiscard]] BackendPipelineHandle BindEntityResolve(BackendEntityRef ref) override {
    return BackendPipelineHandle{ref}; // 记账透传：handle = 实体 id
  }
  [[nodiscard]] bool PushConstantsLayout_Get(BackendEntityRef, u32& outOffset, u32& outSize) const override {
    outOffset = 0;
    outSize = 0; // 能力 0：上层 PushConstants 全拒绝（与 Caps 一致）
    return false;
  }
  [[nodiscard]] core::ErrorCode BindShape_Register(u32 /*shape*/) override {
    return core::kErrorOk; // R-ARB-3 占位 no-op 镜像
  }

  // ---- 命令面（全 no-op；CB 记账槽独立 id 空间）-------------------------------
  // 记账口径（M6-EVO-20261201 接口演进后）：弃用路径经 CmdRelease 归还（Abort
  // 链路闭环）；取「首空槽优先 + 全占轮转覆盖兜底」——兜底为防御纵深（正常
  // 往返永不触达），no-op 镜像下 id 仅诊断记账，覆盖安全。
  [[nodiscard]] BackendCmdBufferRef CmdAcquire(u32 frameSlot, QueueType queue) override {
    (void)frameSlot;
    (void)queue;
    for (u32 i = 0; i < kHandleSlots; ++i) {
      if (!cbUsed_[i]) {
        cbUsed_[i] = true;
        return BackendCmdBufferRef{i + 1ull};
      }
    }
    const u32 idx = cbCursor_++ % kHandleSlots; // 全占兜底：轮转覆盖最旧槽
    cbUsed_[idx] = true;
    return BackendCmdBufferRef{idx + 1ull};
  }
  void CmdRelease(BackendCmdBufferRef cb) override {
    if (cb.id != 0 && cb.id <= kHandleSlots) { // 幂等容错（悬亡/重复归还 no-op）
      cbUsed_[cb.id - 1] = false; // 弃用路径归还（M6-EVO-20261201 记账闭环）
    }
  }
  void CmdBegin(BackendCmdBufferRef) override {}
  void CmdEnd(BackendCmdBufferRef) override {}
  void RecordBindPipeline(BackendCmdBufferRef, BackendPipelineHandle) override {}
  void RecordBindVertexBuffers(BackendCmdBufferRef, std::span<const BackendEntityRef>) override {}
  void RecordBindIndexBuffer(BackendCmdBufferRef, BackendEntityRef, u32) override {}
  void RecordSetViewport(BackendCmdBufferRef, const Rect&) override {}
  void RecordSetScissor(BackendCmdBufferRef, const Rect&) override {}
  void RecordDraw(BackendCmdBufferRef, u32, u32, u32, u32) override {}
  void RecordDrawIndexed(BackendCmdBufferRef, u32, u32, u32, s32, u32) override {}
  void RecordBindResources(BackendCmdBufferRef, std::span<const ResourceBinding>) override {}
  void RecordCopyBuffer(BackendCmdBufferRef, BackendEntityRef, BackendEntityRef, u64, u64, u64) override {}
  void RecordCopyTexture(BackendCmdBufferRef, BackendEntityRef, BackendEntityRef) override {}
  void RecordBarrier(BackendCmdBufferRef, const BarrierDesc&, BackendEntityRef) override {}
  void RecordTimestamp(BackendCmdBufferRef, u64) override {}
  void RecordDebugLabel(BackendCmdBufferRef, std::string_view) override {}
  void RecordPushConstants(BackendCmdBufferRef, std::span<const u8>, u32) override {}

  // ---- 提交（立即完成；fence 立即信号候选语义，NB-1 方案 A）-------------------
  [[nodiscard]] core::Result<void> Submit(BackendCmdBufferRef cb,
                                          std::span<const BackendSemaphoreRef>,
                                          std::span<const BackendSemaphoreRef>,
                                          BackendFenceRef fence) override {
    MarkSignaled(fence); // fence 立即信号（Drain 全量触发语义的数据侧支撑）
    if (cb.id != 0 && cb.id <= kHandleSlots) {
      cbUsed_[cb.id - 1] = false; // CB 记账注销（Submit 后回收——池语义空跑镜像）
    }
    return core::MakeOk();
  }

  // ---- 同步原语（立即信号语义，NB-1；fence/semaphore 独立槽位 id 空间）--------
  [[nodiscard]] BackendFenceRef FenceCreate(u32 slotTag) override {
    (void)slotTag;
    for (u32 i = 0; i < kFenceSlots; ++i) {
      if (!fenceUsed_[i]) {
        fenceUsed_[i] = true;
        signaled_[i] = true; // 初始已信号（首帧 FrameBegin 零阻塞通过）
        return BackendFenceRef{i + 1ull};
      }
    }
    KASSERT(false, "Null fence 槽耗尽（{}）", kFenceSlots);
    return BackendFenceRef{};
  }
  void FenceDestroy(BackendFenceRef ref) override {
    if (ref.id != 0 && ref.id <= kFenceSlots) {
      fenceUsed_[ref.id - 1] = false;
      signaled_[ref.id - 1] = false;
    }
  }
  [[nodiscard]] core::ErrorCode FenceWait(BackendFenceRef ref, u64 /*timeoutNs*/) override {
    // GPU-R01 零阻塞退化：立即通过（已信号断言防御——结构性不可达即本叶缺陷）
    KASSERT(IsSignaled(ref), "Null 后端 fence 未信号（结构性不可达路径断言，详设 §5）");
    return core::kErrorOk;
  }
  [[nodiscard]] bool FenceIsSignaled(BackendFenceRef ref) const override { return IsSignaled(ref); }
  void FenceReset(BackendFenceRef ref) override {
    if (ref.id == 0 || ref.id > kFenceSlots || !fenceUsed_[ref.id - 1]) {
      KASSERT(false, "Null fence id 越界/悬亡");
      return;
    }
    signaled_[ref.id - 1] = false; // 复位后由 Submit 立即重信号（同帧提交语义）
  }
  [[nodiscard]] BackendSemaphoreRef SemaphoreCreate(u32 /*pairTag*/) override {
    for (u32 i = 0; i < kHandleSlots; ++i) {
      if (!semUsed_[i]) {
        semUsed_[i] = true;
        return BackendSemaphoreRef{i + 1ull};
      }
    }
    KASSERT(false, "Null semaphore 槽耗尽");
    return BackendSemaphoreRef{};
  }
  void SemaphoreDestroy(BackendSemaphoreRef ref) override {
    if (ref.id != 0 && ref.id <= kHandleSlots) {
      semUsed_[ref.id - 1] = false;
    }
  }
  [[nodiscard]] u64 TimestampRawRead() override { return 0; } // Timestamps=false 一致

  // ---- 交换链面（DEF-RAHI-1 决议方案 B，2026-12-01：ImagesGet 返回 1 枚稳定
  // 伪实体——同时满足 swapchain RegisterImages 非空校验与 AcquireBackbuffer 索引
  // 面（AcquireImage 恒 0 槽位 = 本实体）；NB-3「空列表透传」口径废止留档，
  // 两冻结详设契约冲突经叶内收口，归档 M6-ARB-20261201）----------------------
  [[nodiscard]] core::Result<BackendSwapchainRef> SwapchainCreate(core::OpaqueHandle, u32, u32) override {
    return core::MakeOk<BackendSwapchainRef>(BackendSwapchainRef{NextEntityId()});
  }
  [[nodiscard]] core::Result<BackendSwapchainRef> SwapchainRecreate(BackendSwapchainRef old, u32, u32) override {
    return core::MakeOk<BackendSwapchainRef>(old);
  }
  void SwapchainDestroy(BackendSwapchainRef) override {}
  [[nodiscard]] core::Result<u32> AcquireImage(BackendSwapchainRef, BackendSemaphoreRef) override {
    return core::MakeOk<u32>(0u); // 恒 0 槽位（= ImagesGet 唯一伪实体）
  }
  [[nodiscard]] PresentRaw PresentExecute(BackendSwapchainRef, u32, BackendSemaphoreRef) override {
    return PresentRaw::Ok; // 恒成功（原始结果零处置透传口径的基线）
  }
  [[nodiscard]] std::span<const BackendEntityRef> ImagesGet(BackendSwapchainRef) override {
    return std::span<const BackendEntityRef>(&pseudoImage_, 1);
  }

  // ---- 上传面（staging 记账透传；Null 无载荷语义：写指针 = 静态哑缓冲）--------
  [[nodiscard]] core::Result<u64> StagingAcquireBlock(u64 /*sizeBytes*/) override {
    for (u32 i = 0; i < kHandleSlots; ++i) {
      if (!stagingUsed_[i]) {
        stagingUsed_[i] = true;
        return core::MakeOk<u64>(i + 1ull);
      }
    }
    return core::MakeErr<u64>(kErrorRhiStagingExhausted, "Null staging 记账槽耗尽");
  }
  [[nodiscard]] void* StagingBlockPtr(u64 /*blockId*/) override {
    return dummyStaging_; // 哑缓冲：空跑期载荷可写即弃（NB-2 口径：拷贝立即完成）
  }
  void StagingReleaseBlock(u64 blockId) override {
    if (blockId != 0 && blockId <= kHandleSlots) {
      stagingUsed_[blockId - 1] = false;
    }
  }
  [[nodiscard]] core::Result<void> UploadCopyRecord(BackendCmdBufferRef, BackendEntityRef,
                                                    std::span<const UploadCopyRegion>) override {
    return core::MakeOk();
  }
  [[nodiscard]] core::Result<void> UploadTransferSubmit(BackendCmdBufferRef,
                                                        BackendSemaphoreRef) override {
    return core::MakeOk();
  }

private:
  // Null 无实体驻留：实体 id 单调透传（记账语义，详设 §3）；其余句柄空间独立
  // 槽位分配（id = 槽位 + 1，代际防误用由各槽 used 位承担）
  static constexpr u32 kHandleSlots = 256;
  static constexpr u32 kFenceSlots = 64; // = 帧槽 fence + 上传批次 fence 上界内

  [[nodiscard]] u64 NextEntityId() noexcept { return nextEntityId_++; }
  [[nodiscard]] bool IsSignaled(BackendFenceRef ref) const noexcept {
    return ref.id != 0 && ref.id <= kFenceSlots && signaled_[ref.id - 1];
  }
  void MarkSignaled(BackendFenceRef ref) noexcept {
    if (ref.id != 0 && ref.id <= kFenceSlots) {
      signaled_[ref.id - 1] = true;
    }
  }

  u64 nextEntityId_ = 1;
  // DEF-RAHI-1 方案 B（M6-ARB-20261201 附修正裁决）：交换链伪实体——构造期从
  // 统一记账计数器取号（NSDMI 声明序保证先于一切 Create 调用），入单调 id 账；
  // 禁固定值（曾用 1，与首笔 Create* 必撞号——BackendEntityRef 五类共用记账
  // id 空间，撞号污染 RAHI-2 配平）。生命周期随后端实例，无独立注销面。
  BackendEntityRef pseudoImage_ = BackendEntityRef{nextEntityId_++};
  std::array<bool, kFenceSlots> signaled_{};
  std::array<bool, kFenceSlots> fenceUsed_{};
  std::array<bool, kHandleSlots> semUsed_{};
  std::array<bool, kHandleSlots> cbUsed_{};
  u32 cbCursor_ = 0; // CB 记账轮转游标（CmdAcquire 叶内口径，见命令面注记）
  std::array<bool, kHandleSlots> stagingUsed_{};
  static constexpr u64 kDummyStagingBytes = 16ull << 20; // 全覆盖单块 16MB 上限
  unsigned char* dummyStaging_ = nullptr; // Init 期分配 / Shutdown 释放（Tag=RAHI）
};

} // namespace

// =============================================================================
// 工厂（Backend_Select 消费；Tag=RAHI placement new，MEM-R01 合规）
// =============================================================================
IBackend* NullBackend_Create() {
  // 对齐取 MemAlloc 契约下限 16（memory §3 kMinAlign=16：align 参数须 2 的幂且
  // 16..65536——alignof(NullBackend)=8 曾触发 KASSERT，core-F 期 rahi 联测暴露）
  constexpr u32 kBackendAlign = (alignof(NullBackend) < 16) ? 16 : alignof(NullBackend);
  void* mem = core::MemAlloc(sizeof(NullBackend), kBackendAlign, core::MemTag::RAHI);
  if (mem == nullptr) {
    return nullptr; // OOM → Backend_Select NotSupported 路径
  }
  return new (mem) NullBackend();
}

} // namespace engine::rahi
