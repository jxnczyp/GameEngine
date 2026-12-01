// =============================================================================
// RAHI 模块 · 后端接缝唯一 internal 定义点（rahi_backend.h，非叶子，不计行数）
// 形态权威：docs/rahi/vk_device_detailed_design.md §2（VKD-1 已落定）——
//           **细粒度多接口分发**（工单包⑦ 路线③ 决议，2026-11-28，接缝冻结）；
//           images→backbuffer 登记 = Images_Get 列表经门面中转（VKS-1 路线③，
//           登记回调方案关闭）。粗粒度上下文透传方案关闭（split_L1 §2 注记）。
// 档位：internal（父详设 §2.8）；形态变更不构成兼容承诺但须同步 RAHI-B2 镜像（NB-3）。
// 禁令：后端子叶仅经此接缝被抽象面触达；后端零层内出边（对抽象面）；
//       抽象面叶子仅经此接缝触达后端；本头零 Vulkan 符号（DEP-R04，Vk 类型
//       一律 void*/u64 封装，vk_* 实现文件内部还原）。
// =============================================================================

#pragma once

#include "rahi/rahi_abi.h"

#include <span>

namespace engine::rahi {

// ---- 后端 opaque 数值引用（纯数值 id，非指针；§3.3 后端原生对象不出 RAHI 边界）----
struct BackendCmdBufferRef {
  u64 id = 0;
  [[nodiscard]] bool IsValid() const noexcept { return id != 0; }
};
using BackendEntityRef = u64; // 0 = null；Buffer/Texture/Sampler/Pipeline 实体统一编码
struct BackendFenceRef {
  u64 id = 0;
  [[nodiscard]] bool IsValid() const noexcept { return id != 0; }
};
struct BackendSemaphoreRef {
  u64 id = 0;
  [[nodiscard]] bool IsValid() const noexcept { return id != 0; }
};
struct BackendSwapchainRef {
  u64 id = 0;
  [[nodiscard]] bool IsValid() const noexcept { return id != 0; }
};
struct BackendPipelineHandle {
  u64 id = 0; // BindEntity_Resolve 产物（vk_pipeline §2）
  [[nodiscard]] bool IsValid() const noexcept { return id != 0; }
};

// 上传拷贝区域（RAHI-5 拆分后的块执行载体；行距对齐值随区域下发）
struct UploadCopyRegion {
  u64 stagingBlock = 0; // 块票据（后端面解析块 → 原生缓冲；0 = 无块）
  u64 dstOffset = 0;    // buffer 字节偏移 / 纹理 mip 下标（dstIsTexture 时 = mip index）
  u64 srcOffset = 0;    // staging 块内偏移
  u64 sizeBytes = 0;
  u32 rowAlignment = 4; // RAHI-1 Caps 下沉值（texelRowAlignment）
  bool dstIsTexture = false;
};

// =============================================================================
// IBackend：细粒度多接口分发（唯一权威形态；能力面落点注释映射 split_L2 §3）
// =============================================================================
class IBackend {
public:
  virtual ~IBackend() = default;

  // ---- 生命周期/能力面（落点 VK-1 本叶）------------------------------------
  // [Game] 装配总入口；失败 → 0x0003 段映射（DeviceLost/NotSupported/ExtensionMissing）
  virtual core::Result<void> Init(core::OpaqueHandle window,
                                  std::span<const GpuFeature> requiredFeatures) = 0;
  virtual void Shutdown() = 0;                 // [Game] RAHI-1 编排销毁后端实例
  [[nodiscard]] virtual GpuCaps QueryCaps() = 0;        // [Any] 实例级探测执行
  [[nodiscard]] virtual QueueFamilyMap QueueMap() = 0;  // [Game] §5.4 执行侧映射

  // ---- 资源面（落点 VK-2；IBackend Resource_* 条目）-------------------------
  [[nodiscard]] virtual core::Result<BackendEntityRef> CreateBuffer(const BufferDesc&) = 0;
  [[nodiscard]] virtual core::Result<BackendEntityRef> CreateTexture(const TextureDesc&) = 0;
  [[nodiscard]] virtual core::Result<BackendEntityRef> CreateSampler(const SamplerDesc&) = 0;
  virtual void DestroyEntity(BackendEntityRef ref) = 0; // MEM-R06 后端段：真实释放
  [[nodiscard]] virtual VramPerClass VramActual() const = 0; // V-1 供给：对账唯一供给点

  // ---- 管线面（落点 VK-5；VK-1 分表面显式登记）------------------------------
  [[nodiscard]] virtual core::Result<BackendEntityRef> PipelineCreate(const PipelineDesc&) = 0;
  virtual void PipelineDestroy(BackendEntityRef ref) = 0;
  // 执行协作分发路径（guardian 意见3）：VK-3 录制期经 VK-1 门面到达，不直连
  [[nodiscard]] virtual BackendPipelineHandle BindEntityResolve(BackendEntityRef ref) = 0;
  [[nodiscard]] virtual bool PushConstantsLayout_Get(BackendEntityRef ref, u32& outOffset,
                                                     u32& outSize) const = 0;
  [[nodiscard]] virtual core::ErrorCode BindShape_Register(u32 shape) = 0; // R-ARB-3 占位

  // ---- 命令面（落点 VK-3；IBackend Cmd_* 条目）------------------------------
  [[nodiscard]] virtual BackendCmdBufferRef CmdAcquire(u32 frameSlot, QueueType queue) = 0;
  virtual void CmdBegin(BackendCmdBufferRef cb) = 0;
  virtual void CmdEnd(BackendCmdBufferRef cb) = 0;
  // M6-EVO-20261201（值序只增演进，用户决议）：弃用路径记账归还原语——Abort 等
  // 不经 Submit 的 CB 生命周期终点须归还后端记账槽（v1 冻结接口无归还面，null
  // 记账槽沿 Abort 流单调泄漏，联测实测耗尽）。实现须幂等容错：悬亡/重复归还
  // no-op，不落断言。
  virtual void CmdRelease(BackendCmdBufferRef cb) = 0;
  virtual void RecordBindPipeline(BackendCmdBufferRef cb, BackendPipelineHandle pipeline) = 0;
  virtual void RecordBindVertexBuffers(BackendCmdBufferRef cb, std::span<const BackendEntityRef>) = 0;
  virtual void RecordBindIndexBuffer(BackendCmdBufferRef cb, BackendEntityRef, u32 indexFormat) = 0;
  virtual void RecordSetViewport(BackendCmdBufferRef cb, const Rect&) = 0;
  virtual void RecordSetScissor(BackendCmdBufferRef cb, const Rect&) = 0;
  virtual void RecordDraw(BackendCmdBufferRef cb, u32 vertexCount, u32 instanceCount,
                          u32 firstVertex, u32 firstInstance) = 0;
  virtual void RecordDrawIndexed(BackendCmdBufferRef cb, u32 indexCount, u32 instanceCount,
                                 u32 firstIndex, s32 vertexOffset, u32 firstInstance) = 0;
  // 绑定模型执行形态占位（v1-evolving【R-ARB-3】；落定前登记不实现）
  virtual void RecordBindResources(BackendCmdBufferRef cb,
                                   std::span<const ResourceBinding>) = 0;
  virtual void RecordCopyBuffer(BackendCmdBufferRef cb, BackendEntityRef dst, BackendEntityRef src,
                                u64 dstOffset, u64 srcOffset, u64 size) = 0;
  virtual void RecordCopyTexture(BackendCmdBufferRef cb, BackendEntityRef dst,
                                 BackendEntityRef src) = 0;
  // GPU-R03 末端；imageEntity = BarrierDesc.image 的实体解析（RAHI-4 侧解析，
  // 0 = 全局内存屏障——后端零抽象面句柄语义）
  virtual void RecordBarrier(BackendCmdBufferRef cb, const BarrierDesc&, BackendEntityRef imageEntity) = 0;
  virtual void RecordTimestamp(BackendCmdBufferRef cb, u64 nameHash) = 0;
  virtual void RecordDebugLabel(BackendCmdBufferRef cb, std::string_view label) = 0;
  virtual void RecordPushConstants(BackendCmdBufferRef cb, std::span<const u8> data,
                                   u32 layoutOffset) = 0;
  // GPU-R04 执行侧（fence 绑定校验已由 RAHI-4 完成）
  [[nodiscard]] virtual core::Result<void> Submit(BackendCmdBufferRef cb,
                                                  std::span<const BackendSemaphoreRef> waitSems,
                                                  std::span<const BackendSemaphoreRef> signalSems,
                                                  BackendFenceRef fence) = 0;

  // ---- 同步原语面（落点 VK-3；RAHI-3 生命周期镜像执行）------------------------
  [[nodiscard]] virtual BackendFenceRef FenceCreate(u32 slotTag) = 0;
  virtual void FenceDestroy(BackendFenceRef) = 0;
  [[nodiscard]] virtual core::ErrorCode FenceWait(BackendFenceRef, u64 timeoutNs) = 0; // GPU-R01 末端
  [[nodiscard]] virtual bool FenceIsSignaled(BackendFenceRef) const = 0;
  virtual void FenceReset(BackendFenceRef) = 0;
  [[nodiscard]] virtual BackendSemaphoreRef SemaphoreCreate(u32 pairTag) = 0;
  virtual void SemaphoreDestroy(BackendSemaphoreRef) = 0;
  [[nodiscard]] virtual u64 TimestampRawRead() = 0; // V-1 供给：仅供给不上报

  // ---- 交换链面（落点 VK-4；IBackend Swapchain_* 条目）------------------------
  [[nodiscard]] virtual core::Result<BackendSwapchainRef> SwapchainCreate(core::OpaqueHandle window,
                                                                          u32 width, u32 height) = 0;
  [[nodiscard]] virtual core::Result<BackendSwapchainRef> SwapchainRecreate(BackendSwapchainRef,
                                                                            u32 width, u32 height) = 0;
  virtual void SwapchainDestroy(BackendSwapchainRef) = 0;
  [[nodiscard]] virtual core::Result<u32> AcquireImage(BackendSwapchainRef, BackendSemaphoreRef) = 0;
  // 原始结果码透传，零处置（处置归 RAHI-6，GPU-R06）
  [[nodiscard]] virtual PresentRaw PresentExecute(BackendSwapchainRef, u32 imageIndex,
                                                  BackendSemaphoreRef) = 0;
  // VKS-1 定稿：images 列表经门面中转 RAHI-2 注册（span 有效期至下次 recreate/destroy）
  [[nodiscard]] virtual std::span<const BackendEntityRef> ImagesGet(BackendSwapchainRef) = 0;

  // ---- 上传面（落点 VK-6；IBackend Upload_* 条目）----------------------------
  [[nodiscard]] virtual core::Result<u64> StagingAcquireBlock(u64 sizeBytes) = 0; // blockId
  [[nodiscard]] virtual void* StagingBlockPtr(u64 blockId) = 0; // 持久映射 host 指针
  virtual void StagingReleaseBlock(u64 blockId) = 0;
  [[nodiscard]] virtual core::Result<void> UploadCopyRecord(BackendCmdBufferRef cb,
                                                            BackendEntityRef dst,
                                                            std::span<const UploadCopyRegion>) = 0;
  // Transfer 提交 + Graphics semaphore 衔接（GPU-R02）
  [[nodiscard]] virtual core::Result<void> UploadTransferSubmit(
      BackendCmdBufferRef cb, BackendSemaphoreRef graphicsSignalSem) = 0;
};

// 后端选择分发（RAHI-1 唯一决策点，DEV-4：仅 Vulkan/Null 两分支）。
// 对象内存由工厂 placement new 于 Tag=RAHI 块（MEM-R01 合规），回收统一经
// Backend_Release（显式虚析构 + MemFree）——禁止 delete 直呼。
[[nodiscard]] IBackend* Backend_Select(RhiBackend backend);
void Backend_Release(IBackend* backend);

// 后端工厂（Backend_Select 实现侧引用；null/vk 目录各自实现）
[[nodiscard]] IBackend* NullBackend_Create();
[[nodiscard]] IBackend* VkBackend_Create(); // 无 Vulkan SDK（未定义 VKR_VULKAN_AVAILABLE）→ nullptr

} // namespace engine::rahi
