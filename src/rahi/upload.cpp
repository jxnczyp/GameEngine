// =============================================================================
// RAHI-5 上传队列 · 叶子实现（upload.cpp）
// 详设路径：docs/rahi/upload_detailed_design.md（v1.0 已冻结）——逐节对账
// 职责：O(1) 入队（16MB 拆分 + Warn）、UploadTicket 代际票据、仅未开始批次可
//       取消、staging 按块复用（Tag=RAHI，R-ARB-6）、Transfer CB 经 RAHI-4 面
//       录制提交（GPU-R02 衔接）、完成回调 [Game] 提交点单次触发（GPU-R05）、
//       错误归因边界（执行失败 = 0x0003 段；不抢注 Asset 0006 UploadFailed）。
// 线程：[Game] 入队/取消/提交点；TransferFace 提交经 RAHI-4（[Render] 适配段）。
// =============================================================================

#include "rahi/rahi_abi.h"
#include "rahi_backend.h"
#include "rahi_command_internal.h" // TransferFace + GPU-R02 转发面（5→4→3 合法链）
#include "rahi_device_internal.h"
#include "rahi_resource_internal.h"
#include "rahi_upload_internal.h"

#include "core/memory.hpp"

#include <cstring>
#include <new>

namespace engine::rahi {
namespace {

inline constexpr u32 kMaxChunksPerBatch = 64;  // 16MB 块上界（1GB 数据集 = 64 块）
inline constexpr u32 kMaxPendingBatches = 128; // 在途+未开始批次上界（排队不阻塞）

enum class BatchPhase : u8 { Queued, Recording, InFlight, Completing };

struct UploadChunk {
  u64 stagingBlock = 0; // 0 = 未占用
  u64 srcOffset = 0;    // 载荷在 srcData（紧密打包 mip 链）中的字节偏移
  u64 sizeBytes = 0;
  u64 dstOffset = 0;   // buffer 字节偏移 / 纹理 mip 下标
  bool dstIsTexture = false;
};

struct UploadBatch {
  UploadTicket ticket{};
  UploadDesc desc{}; // srcData 已拷贝入 staging，desc 仅留回调/目标语义
  UploadChunk chunks[kMaxChunksPerBatch];
  u32 chunkCount = 0;
  BackendFenceRef fence{};
  BatchPhase phase = BatchPhase::Queued;
  bool used = false;
};

struct UploadState {
  UploadBatch* batches = nullptr;
  u64 nextBatchId = 1; // 代际票据：单调不复用（防重放）
  u32 depth = 0;       // 未开始 + 在途队列深度（RAHI-7 拉取）
};

[[nodiscard]] UploadState* State(const RhiDevice* device) noexcept {
  return static_cast<UploadState*>(
      LeafState_Get(const_cast<RhiDevice*>(device), LeafStage::Upload));
}

// ---- staging 块池（块池本体归后端面管理：Acquire/Ptr/Release；本叶记账占用）----
// 块池复用语义在接缝两侧成对（RAHI-5 决策侧记账 / VK-6 执行侧分配）。

[[nodiscard]] UploadBatch* AllocBatch(UploadState* st) {
  for (u32 i = 0; i < kMaxPendingBatches; ++i) {
    if (!st->batches[i].used) {
      st->batches[i] = UploadBatch{};
      st->batches[i].used = true;
      ++st->depth;
      return &st->batches[i];
    }
  }
  return nullptr;
}

void ReleaseBatch(UploadState* st, UploadBatch* batch) {
  if (batch->used) {
    batch->used = false;
    --st->depth;
  }
}

// 纹理 mip 紧密布局字节数（行距对齐由 VK-6 执行侧处理；本叶按 texelRowAlignment
// 估算分块边界——mip 不可跨块拆分时走 InvalidParam 路径，详设 §5）
[[nodiscard]] u64 MipTightBytes(u32 width, u32 height, u32 depth, u32 format, u32 rowAlign) {
  // v1 保守格式表全部 4B/texel（BC7/ASTC 归 GpuFeature 能力位，不上 TextureFormat——
  // 与 RAHI-2 EstimateTextureBytes 同口径；新增格式时须按格式分派维护）。
  const u32 bpp = 4u;
  (void)format; // v1 统一 4B/texel；格式分派预留（避免 -Wunused-parameter）
  const u64 rowPitch = ((static_cast<u64>(width) * bpp + rowAlign - 1) / rowAlign) * rowAlign;
  return rowPitch * (height ? height : 1) * (depth ? depth : 1);
}

// 批次回收：staging 块归还（回调即失权——先于回调执行，§3.3）+ fence 销毁
void ReclaimBatch(RhiDevice* device, UploadBatch* batch) {
  for (u32 i = 0; i < batch->chunkCount; ++i) {
    if (batch->chunks[i].stagingBlock != 0) {
      device->backend->StagingReleaseBlock(batch->chunks[i].stagingBlock);
      batch->chunks[i].stagingBlock = 0;
    }
  }
  if (batch->fence.IsValid()) {
    device->backend->FenceDestroy(batch->fence);
    batch->fence = BackendFenceRef{};
  }
}

void FireCallback(UploadBatch* batch, core::ErrorCode result) {
  // 单次触发保证（调用点唯一：提交点回收路径）；只做状态翻转语义，重活转 Job（GPU-R05）
  if (batch->desc.onComplete != nullptr) {
    batch->desc.onComplete(batch->ticket, result, batch->desc.userData);
  }
}

} // namespace

// =============================================================================
// 装配钩子（详设 §4.1：staging 块池构造 → 票据代际器初始化）
// =============================================================================
core::ErrorCode Upload_Init(RhiDevice* device, const AssembleContext& /*ctx*/) {
  void* mem = core::MemAlloc(sizeof(UploadState), 64, MemTag::RAHI);
  if (mem == nullptr) {
    return 0x0001'0001;
  }
  UploadState* st = new (mem) UploadState();
  st->batches = static_cast<UploadBatch*>(
      core::MemAlloc(sizeof(UploadBatch) * kMaxPendingBatches, 64, MemTag::RAHI));
  if (st->batches == nullptr) {
    st->~UploadState();
    core::MemFree(st);
    return 0x0001'0001;
  }
  for (u32 i = 0; i < kMaxPendingBatches; ++i) {
    st->batches[i] = UploadBatch{};
  }
  LeafState_Set(device, LeafStage::Upload, st);
  core::Log(core::LogLevel::Info, "rahi.upload", "Upload 装配完成（staging {}x{}MB）",
            kStagingBlockCount, kStagingBlockBytes >> 20);
  return core::kErrorOk;
}

void Upload_Teardown(RhiDevice* device) {
  UploadState* st = State(device);
  if (st == nullptr) {
    return;
  }
  // 取消全部未开始批次（回调 Cancelled——0x0001 通用段，归因边界不抢注 Asset 0006）
  for (u32 i = 0; i < kMaxPendingBatches; ++i) {
    UploadBatch& batch = st->batches[i];
    if (batch.used && batch.phase == BatchPhase::Queued) {
      FireCallback(&batch, 0x0001'0004); // Cancelled（Core 通用段镜像口径）
      ReclaimBatch(device, &batch);
      ReleaseBatch(st, &batch);
    }
  }
  // 在途批次语义由编排层 FlushIdle 先行保证（详设 §4.4）
  core::MemFree(st->batches);
  st->~UploadState();
  core::MemFree(st);
  LeafState_Set(device, LeafStage::Upload, nullptr);
}

// =============================================================================
// EnqueueUpload（[Game] O(1)；>16MB 拆分 + Warn；不可拆 → InvalidParam）
// =============================================================================
Result<UploadTicket> EnqueueUpload(RhiDevice* device, const UploadDesc& desc) {
  UploadState* st = State(device);

  // ---- dst 句柄有效性校验（RAHI-2 TryGet 消费面）
  const bool toBuffer = desc.dstBuffer.IsValid();
  TextureMeta meta{};
  if (toBuffer) {
    if (!Resource_IsAlive(device, desc.dstBuffer)) {
      return core::MakeErr<UploadTicket>(kErrorRhiInvalidHandle, "EnqueueUpload dst buffer 失效");
    }
  } else if (desc.dstTexture.IsValid()) {
    if (!Resource_IsAlive(device, desc.dstTexture) ||
        !Resource_LookupTexture(device, desc.dstTexture, meta)) {
      return core::MakeErr<UploadTicket>(kErrorRhiInvalidHandle, "EnqueueUpload dst texture 失效");
    }
  } else {
    return core::MakeErr<UploadTicket>(kErrorRhiInvalidParam, "EnqueueUpload 无有效 dst 句柄");
  }
  if (desc.srcData.empty()) {
    return core::MakeErr<UploadTicket>(kErrorRhiInvalidParam, "EnqueueUpload 空载荷");
  }

  UploadBatch* batch = AllocBatch(st);
  if (batch == nullptr) {
    core::Log(core::LogLevel::Warn, "rahi.upload", "上传批次排队已满（{}）——入队拒绝",
              kMaxPendingBatches);
    // M6-ARB-20261201 方案 A：排队满 = backpressure 具名上报（0x0003'0010），
    // 不再借用 UnsupportedFeature（语义偏差废止，归档 M6-ARB-20261201）
    return core::MakeErr<UploadTicket>(kErrorRhiUploadQueueFull, "上传队列深度超限（排队满）");
  }
  batch->desc = desc;
  batch->ticket = UploadTicket{st->nextBatchId++};

  const u32 rowAlign = device->caps.texelRowAlignment == 0 ? 4 : device->caps.texelRowAlignment;
  const u64 total = desc.srcData.size();
  bool splitWarned = false;

  if (toBuffer) {
    // Buffer：按 16MB 连续切分（详设 §5：超限拆分 + Warn）
    if (total > kUploadMaxChunkBytes) {
      core::Log(core::LogLevel::Warn, "rahi.upload", "上传块 >16MB（{} 字节）：自动拆分", total);
      splitWarned = true;
    }
    (void)splitWarned;
    for (u64 off = 0; off < total && batch->chunkCount < kMaxChunksPerBatch;) {
      const u64 n = (total - off) < kUploadMaxChunkBytes ? (total - off) : kUploadMaxChunkBytes;
      UploadChunk& chunk = batch->chunks[batch->chunkCount++];
      chunk.srcOffset = off; // buffer 分块按字节序连续切分
      chunk.dstOffset = off;
      chunk.sizeBytes = n;
      chunk.dstIsTexture = false;
      off += n;
    }
  } else {
    // Texture：按 mip 链切分（mip 为最小不可拆单元；单 mip 超 16MB → InvalidParam）
    const u32 mipBase = desc.firstMip;
    u32 mipEnd = desc.mipCount == 0 ? meta.mips : desc.firstMip + desc.mipCount;
    if (mipEnd > meta.mips) {
      ReleaseBatch(st, batch);
      batch->used = false;
      return core::MakeErr<UploadTicket>(kErrorRhiInvalidParam, "mip 范围越界");
    }
    u64 mipOff = 0;
    for (u32 mip = 0; mip < mipEnd; ++mip) {
      const u32 w = meta.width >> mip;
      const u32 h = meta.height >> mip;
      const u32 d = meta.depth >> mip;
      const u64 mipBytes = MipTightBytes(w ? w : 1, h ? h : 1, d ? d : 1, meta.format, rowAlign);
      if (mipBytes > kUploadMaxChunkBytes) {
        core::Log(core::LogLevel::Error, "rahi.upload",
                  "单 mip 超 16MB 不可拆（{} 字节）→ InvalidParam", mipBytes);
        ReleaseBatch(st, batch);
        return core::MakeErr<UploadTicket>(kErrorRhiInvalidParam, "单 mip >16MB 不可拆");
      }
      if (mip >= mipBase) {
        if (batch->chunkCount >= kMaxChunksPerBatch) {
          core::Log(core::LogLevel::Warn, "rahi.upload", "纹理 mip 链超块数上界（{}）",
                    kMaxChunksPerBatch);
          mipOff += mipBytes;
          continue;
        }
        UploadChunk& chunk = batch->chunks[batch->chunkCount++];
        chunk.srcOffset = mipOff;
        chunk.dstOffset = mip;
        chunk.sizeBytes = mipBytes;
        chunk.dstIsTexture = true;
      }
      mipOff += mipBytes;
    }
    if (total > kUploadMaxChunkBytes) {
      core::Log(core::LogLevel::Warn, "rahi.upload", "上传载荷 >16MB（{} 字节）：按 mip 拆分", total);
    }
  }

  // ---- 载荷拷贝入 staging 块（入队即拷贝；回调即失权——详设 §3）
  for (u32 i = 0; i < batch->chunkCount; ++i) {
    UploadChunk& chunk = batch->chunks[i];
    const auto blockId = device->backend->StagingAcquireBlock(chunk.sizeBytes);
    if (blockId.IsErr() || blockId.value == 0) {
      // staging 池耗尽：回滚已占块，批次失败上抛（RAHI-5 侧排队/告警口径，详设 §5）
      core::Log(core::LogLevel::Warn, "rahi.upload", "staging 池耗尽（StagingExhausted）");
      for (u32 j = 0; j < i; ++j) {
        device->backend->StagingReleaseBlock(batch->chunks[j].stagingBlock);
      }
      ReleaseBatch(st, batch);
      return core::MakeErr<UploadTicket>(kErrorRhiStagingExhausted, "staging 池耗尽");
    }
    chunk.stagingBlock = blockId.value;
    void* dst = device->backend->StagingBlockPtr(chunk.stagingBlock);
    if (dst == nullptr) {
      device->backend->StagingReleaseBlock(chunk.stagingBlock);
      for (u32 j = 0; j < i; ++j) {
        device->backend->StagingReleaseBlock(batch->chunks[j].stagingBlock);
      }
      ReleaseBatch(st, batch);
      return core::MakeErr<UploadTicket>(kErrorRhiMappingFailed, "staging 映射失败");
    }
    // 调用方契约：srcData = 紧密打包（mip 链按 mipOff 索引；buffer 分块按 chunk 序）
    std::memcpy(dst, desc.srcData.data() + chunk.srcOffset, chunk.sizeBytes);
  }
  return core::MakeOk(batch->ticket);
}

// =============================================================================
// CancelUpload（[Game]；仅未开始（Queued）批次可取消；已开始 → false——§9 UPL-3
// 取消判定段位：入队→拆分→录制→提交四段，以「录制段起点」为界）
// =============================================================================
bool CancelUpload(RhiDevice* device, UploadTicket ticket) {
  UploadState* st = State(device);
  for (u32 i = 0; i < kMaxPendingBatches; ++i) {
    UploadBatch& batch = st->batches[i];
    if (batch.used && batch.ticket.batchId == ticket.batchId) {
      if (batch.phase != BatchPhase::Queued) {
        return false; // 已开始（录制/在途）不可取消
      }
      ReclaimBatch(device, &batch);
      ReleaseBatch(st, &batch);
      core::Log(core::LogLevel::Info, "rahi.upload", "批次取消（ticket={}）", ticket.batchId);
      return true;
    }
  }
  core::Log(core::LogLevel::Warn, "rahi.upload", "CancelUpload 票据不存在（代际防重放）");
  return false;
}

// =============================================================================
// Upload_SubmitPoint（[Game] 提交点；R-ARB-5 当前契约）
// =============================================================================
u32 Upload_SubmitPoint(RhiDevice* device) {
  UploadState* st = State(device);
  u32 callbacks = 0;

  // ---- 1. 未开始批次 → 录制提交（GPU-R02 衔接：Transfer 信号 Graphics semaphore）
  for (u32 i = 0; i < kMaxPendingBatches; ++i) {
    UploadBatch& batch = st->batches[i];
    if (!batch.used || batch.phase != BatchPhase::Queued) {
      continue;
    }
    // 执行前 dst 再校验（销毁后批次 → 取消 + 告警，不写悬亡句柄——详设 §5）
    const bool dstAlive = batch.desc.dstBuffer.IsValid()
                              ? Resource_IsAlive(device, batch.desc.dstBuffer)
                              : Resource_IsAlive(device, batch.desc.dstTexture);
    if (!dstAlive) {
      core::Log(core::LogLevel::Warn, "rahi.upload", "dst 执行前失效：批次取消（ticket={}）",
                batch.ticket.batchId);
      ReclaimBatch(device, &batch);
      ReleaseBatch(st, &batch);
      FireCallback(&batch, 0x0001'0004); // Cancelled
      ++callbacks;
      continue;
    }
    CmdBuffer* cb = Command_TransferFace_Acquire(device, device->currentFrameSlot);
    if (cb == nullptr) {
      core::Log(core::LogLevel::Warn, "rahi.upload", "TransferFace Acquire 失败：批次保留待下提交点");
      continue;
    }
    cb->Begin();
    batch.phase = BatchPhase::Recording;

    const BackendEntityRef dstEntity =
        batch.desc.dstBuffer.IsValid() ? Resource_Resolve(device, batch.desc.dstBuffer)
                                       : Resource_Resolve(device, batch.desc.dstTexture);
    UploadCopyRegion regions[kMaxChunksPerBatch];
    for (u32 c = 0; c < batch.chunkCount; ++c) {
      regions[c].stagingBlock = batch.chunks[c].stagingBlock;
      regions[c].dstOffset = batch.chunks[c].dstOffset;
      regions[c].srcOffset = 0; // 块内偏移（单块单 region，块 = 复用单元）
      regions[c].sizeBytes = batch.chunks[c].sizeBytes;
      regions[c].rowAlignment = device->caps.texelRowAlignment;
      regions[c].dstIsTexture = batch.chunks[c].dstIsTexture;
    }
    // Copy 录制载体 = TransferFace CB 的后端执行引用（opaque 接口对象解缝唯一入口）
    auto record = device->backend->UploadCopyRecord(
        Command_CmdBufferBackendRef(cb), dstEntity,
        std::span<const UploadCopyRegion>(regions, batch.chunkCount));
    if (record.IsErr()) {
      core::Log(core::LogLevel::Error, "rahi.upload", "UploadCopyRecord 失败（code={:#x}）",
                record.error);
      Command_TransferFace_Abort(device, cb); // 未提交 CB 回池（池生命周期守恒）
      batch.phase = BatchPhase::Queued;       // 保留批次待下提交点（排队语义）
      continue;
    }
    cb->End();

    // 批次 fence（RAHI-5 自管）+ GPU-R02 graphics semaphore 衔接（经 RAHI-4 转发面）
    batch.fence = device->backend->FenceCreate(0xFFFFFFFFu);
    const SemaphorePair sems = Command_SemaphorePair_Acquire(device, device->currentFrameSlot);
    const GpuSemaphoreRef signalSem = Command_Semaphore_NoOpBridge(device) ? GpuSemaphoreRef{}
                                                                           : sems.renderFinished;
    auto submitted = Command_TransferFace_Submit(device, cb, GpuFenceRef{batch.fence.id},
                                                 std::span<const GpuSemaphoreRef>{&signalSem, signalSem.IsValid() ? 1u : 0u});
    if (submitted.IsErr()) {
      core::Log(core::LogLevel::Error, "rahi.upload", "TransferFace_Submit 失败（code={:#x}）",
                submitted.error);
      FireCallback(&batch, submitted.error); // 执行失败 = 0x0003 段（归因边界）
      ReclaimBatch(device, &batch);
      ReleaseBatch(st, &batch);
      ++callbacks;
      continue;
    }
    batch.phase = BatchPhase::InFlight;
  }

  // ---- 2. 在途批次 fence 轮询（无 CPU 阻塞——GPU-R01：非等待点）→ 回调单次触发
  for (u32 i = 0; i < kMaxPendingBatches; ++i) {
    UploadBatch& batch = st->batches[i];
    if (!batch.used || batch.phase != BatchPhase::InFlight) {
      continue;
    }
    if (!device->backend->FenceIsSignaled(batch.fence)) {
      continue; // 未完成：下提交点再查
    }
    batch.phase = BatchPhase::Completing;
    ReclaimBatch(device, &batch); // staging 归还（回调即失权，先于回调）
    FireCallback(&batch, core::kErrorOk);
    ++callbacks;
    ReleaseBatch(st, &batch);
  }
  return callbacks;
}

// =============================================================================
// RAHI-7 拉取面
// =============================================================================
u32 Upload_QueueDepth(const RhiDevice* device) {
  return State(device)->depth;
}

// 装配钩子静态注册（TW-DEV-1 方案 A：子叶→本叶单向；与其余五叶同构）。
// DEF-RAHI-6（高，新登记，2026-12-01 联测暴露）：本叶此前缺静态注册——
// CreateDevice 全装配在 stage=Upload 以「装配钩子缺注册」InvalidParam 必败；
// 被 DEF-RAHI-1（Swapchain 段必败，装配序更早触发）长期掩盖（测试侧经
// internal 直组钩子亦未触达）。归档 M6-ARB-20261201。
[[maybe_unused]] const bool kUploadHookRegistered =
    LeafHook_Register(LeafStage::Upload, &Upload_Init, &Upload_Teardown);

} // namespace engine::rahi
