// =============================================================================
// VK-3 Vulkan 命令与同步 · 叶子实现（vk_command.cpp）
// 详设路径：docs/rahi/vk_command_detailed_design.md（v1.0 已冻结）——逐节对账
// 实现口径：per-slot per-queue 命令池（槽位回收由 RAHI-3 FrameBegin 驱动）；
// CB 池取还（id = 下标 + 1；复用时先释放旧 VkCommandBuffer——稳态零泄漏）；
// fence/semaphore 固定槽登记表（id = 下标 + 1；批次 fence 同表分配，pairTag
// 仅诊断）；timestamp query pool per-slot 环（VKC-1 方案 A 登记）；Shared 退化
// 跨族 semaphore no-op 执行（§5.4 同队自然有序）。Submit 失败 → DeviceLost 映射。
// =============================================================================

#include "vk_command.h"

#if defined(VKR_VULKAN_AVAILABLE)

#include "core/memory.hpp"

#include <cstring>

#include <vulkan/vulkan.h>

namespace engine::rahi {
namespace {

inline constexpr u32 kMaxSlots = 3;
inline constexpr u32 kMaxFences = 256;
inline constexpr u32 kMaxSemaphores = 256;
inline constexpr u32 kCbPool = 128; // CB 池容量（帧内 ≤16 CB × 槽 × 队假设内）
inline constexpr u32 kTimestampQueriesPerSlot = 64;

struct CbSlot {
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  u32 frameSlot = 0;
  u8 queue = 0;
  bool allocated = false;
};

struct CommandReg {
  VkDevice device = VK_NULL_HANDLE;
  VkCommandPool pools[kMaxSlots][3] = {}; // [slot][QueueType]（Tag=RAHI 池语义归 RAHI-4）
  CbSlot cbs[kCbPool] = {};
  VkFence fences[kMaxFences] = {};
  bool fenceUsed[kMaxFences] = {};
  VkSemaphore semaphores[kMaxSemaphores] = {};
  bool semUsed[kMaxSemaphores] = {};
  VkQueryPool queryPools[kMaxSlots] = {}; // timestamp（VKC-1 per-slot 环）
  u32 timestampCursor[kMaxSlots] = {};
  u32 slotCount = 1;
  bool initialized = false;
};

CommandReg g_reg;

[[nodiscard]] CbSlot* FindCb(BackendCmdBufferRef ref) noexcept {
  if (ref.id == 0 || ref.id > kCbPool) {
    return nullptr;
  }
  CbSlot* cb = &g_reg.cbs[ref.id - 1];
  return cb->allocated ? cb : nullptr;
}

[[nodiscard]] VkCommandPool PoolOf(u32 slot, u32 queue) noexcept {
  return g_reg.pools[slot][queue];
}

// 实体还原：BackendEntityRef = 原生句柄 u64（vk_resource.h 契约登记）——按调用
// 类型直接 reinterpret，零平级依赖（VK-3 不 include 任何兄弟叶头）
template <typename T>
[[nodiscard]] T Native(BackendEntityRef entity) noexcept {
  return reinterpret_cast<T>(entity);
}

[[nodiscard]] core::ErrorCode AllocCommandBuffer(u32 slot, u32 queue, VkCommandBuffer* out) {
  VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  ai.commandPool = PoolOf(slot, queue);
  ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  ai.commandBufferCount = 1;
  return vkAllocateCommandBuffers(g_reg.device, &ai, out) == VK_SUCCESS
             ? core::kErrorOk
             : kErrorRhiOutOfDeviceMemory;
}

void ReleaseCommandBuffer(VkCommandBuffer cmd, u32 slot, u32 queue) {
  vkFreeCommandBuffers(g_reg.device, PoolOf(slot, queue), 1, &cmd);
}

[[nodiscard]] VkPipelineStageFlags ToStage(u32 stage) {
  switch (stage) {
    case 0: return VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    case 1: return VK_PIPELINE_STAGE_TRANSFER_BIT;
    case 2: return VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
    case 3: return VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    case 4: return VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    case 5: return VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    default: return VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  }
}

[[nodiscard]] VkAccessFlags ToAccess(u32 access) {
  switch (access) {
    case 0: return 0;
    case 1: return VK_ACCESS_TRANSFER_WRITE_BIT;
    case 2: return VK_ACCESS_SHADER_READ_BIT;
    case 3: return VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    case 4: return VK_ACCESS_HOST_WRITE_BIT;
    default: return VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
  }
}

} // namespace

core::ErrorCode Vk_Command_Init(const VkCtxView& ctx) {
  g_reg = CommandReg{};
  g_reg.device = reinterpret_cast<VkDevice>(ctx.device);
  g_reg.slotCount = 1; // 抽象面槽数不可见；池按最大槽数预建（kMaxSlots 上界内）
  for (u32 s = 0; s < kMaxSlots; ++s) {
    for (u32 q = 0; q < 3; ++q) {
      VkCommandPoolCreateInfo ci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
      ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
      ci.queueFamilyIndex = ctx.queueMap.family[q];
      if (vkCreateCommandPool(g_reg.device, &ci, nullptr, &g_reg.pools[s][q]) != VK_SUCCESS) {
        Vk_Command_Shutdown(ctx);
        return kErrorRhiDeviceLost;
      }
    }
    // timestamp query pool（per-slot 环；能力缺失时创建空池 no-op 一致）
    VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = kTimestampQueriesPerSlot;
    if (vkCreateQueryPool(g_reg.device, &qi, nullptr, &g_reg.queryPools[s]) != VK_SUCCESS) {
      g_reg.queryPools[s] = VK_NULL_HANDLE;
    }
  }
  g_reg.initialized = true;
  return core::kErrorOk;
}

void Vk_Command_Shutdown(const VkCtxView& ctx) {
  (void)ctx;
  for (u32 i = 0; i < kCbPool; ++i) {
    if (g_reg.cbs[i].allocated && g_reg.cbs[i].cmd != VK_NULL_HANDLE) {
      ReleaseCommandBuffer(g_reg.cbs[i].cmd, g_reg.cbs[i].frameSlot, g_reg.cbs[i].queue);
    }
  }
  for (u32 i = 0; i < kMaxFences; ++i) {
    if (g_reg.fenceUsed[i]) {
      vkDestroyFence(g_reg.device, g_reg.fences[i], nullptr);
    }
  }
  for (u32 i = 0; i < kMaxSemaphores; ++i) {
    if (g_reg.semUsed[i]) {
      vkDestroySemaphore(g_reg.device, g_reg.semaphores[i], nullptr);
    }
  }
  for (u32 s = 0; s < kMaxSlots; ++s) {
    for (u32 q = 0; q < 3; ++q) {
      if (g_reg.pools[s][q] != VK_NULL_HANDLE) {
        vkDestroyCommandPool(g_reg.device, g_reg.pools[s][q], nullptr);
      }
    }
    if (g_reg.queryPools[s] != VK_NULL_HANDLE) {
      vkDestroyQueryPool(g_reg.device, g_reg.queryPools[s], nullptr);
    }
  }
  g_reg = CommandReg{};
}

BackendCmdBufferRef VkCmd_Acquire(const VkCtxView&, u32 frameSlot, QueueType queue) {
  KASSERT(frameSlot < kMaxSlots, "VkCmd_Acquire 槽位越界（{} >= {}）", frameSlot, kMaxSlots);
  const u32 slot = frameSlot < kMaxSlots ? frameSlot : 0;
  const u32 q = static_cast<u32>(queue) < 3 ? static_cast<u32>(queue) : 0;
  for (u32 i = 0; i < kCbPool; ++i) {
    if (!g_reg.cbs[i].allocated) {
      VkCommandBuffer cmd = VK_NULL_HANDLE;
      if (AllocCommandBuffer(slot, q, &cmd) != core::kErrorOk) {
        return BackendCmdBufferRef{};
      }
      g_reg.cbs[i] = CbSlot{cmd, slot, static_cast<u8>(q), true};
      return BackendCmdBufferRef{i + 1ull};
    }
  }
  KASSERT(false, "VK-3 CB 池耗尽（{}）", kCbPool);
  return BackendCmdBufferRef{};
}

void VkCmd_Begin(const VkCtxView&, BackendCmdBufferRef ref) {
  CbSlot* cb = FindCb(ref);
  KASSERT(cb != nullptr, "VkCmd_Begin 悬亡 CB（跨帧缓存违约，父 §3.3）");
  if (cb == nullptr) {
    return;
  }
  VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  const VkResult r = vkBeginCommandBuffer(cb->cmd, &bi);
  KASSERT(r == VK_SUCCESS, "vkBeginCommandBuffer 失败（{}）", static_cast<int>(r));
}

void VkCmd_End(const VkCtxView&, BackendCmdBufferRef ref) {
  CbSlot* cb = FindCb(ref);
  KASSERT(cb != nullptr, "VkCmd_End 悬亡 CB");
  if (cb == nullptr) {
    return;
  }
  const VkResult r = vkEndCommandBuffer(cb->cmd);
  KASSERT(r == VK_SUCCESS, "vkEndCommandBuffer 失败（{}）", static_cast<int>(r));
}

void VkCmd_Release(const VkCtxView&, BackendCmdBufferRef ref) {
  // M6-EVO-20261201 弃用归还原语（Abort 链路；归还口径与 Submit 池回收镜像）：
  // 槽位归 CbSlot{} + vkFreeCommandBuffers；幂等容错（悬亡/重复归还 no-op）。
  if (ref.id == 0 || ref.id > kCbPool) {
    return;
  }
  CbSlot& cb = g_reg.cbs[ref.id - 1];
  if (!cb.allocated) {
    return;
  }
  ReleaseCommandBuffer(cb.cmd, cb.frameSlot, cb.queue);
  cb = CbSlot{};
}

void VkCmd_RecordBindPipeline(const VkCtxView&, BackendCmdBufferRef ref, BackendPipelineHandle p) {
  CbSlot* cb = FindCb(ref);
  if (cb != nullptr && p.id != 0) {
    vkCmdBindPipeline(cb->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      reinterpret_cast<VkPipeline>(p.id));
  }
}

void VkCmd_RecordBindVertexBuffers(const VkCtxView&, BackendCmdBufferRef ref,
                                   std::span<const BackendEntityRef> buffers) {
  CbSlot* cb = FindCb(ref);
  if (cb == nullptr || buffers.empty()) {
    return;
  }
  VkBuffer vkBuffers[16];
  VkDeviceSize offsets[16] = {};
  const u32 n = buffers.size() < 16 ? static_cast<u32>(buffers.size()) : 16;
  for (u32 i = 0; i < n; ++i) {
    vkBuffers[i] = Native<VkBuffer>(buffers[i]);
  }
  vkCmdBindVertexBuffers(cb->cmd, 0, n, vkBuffers, offsets);
}

void VkCmd_RecordBindIndexBuffer(const VkCtxView&, BackendCmdBufferRef ref, BackendEntityRef b,
                                 u32 fmt) {
  CbSlot* cb = FindCb(ref);
  if (cb != nullptr) {
    vkCmdBindIndexBuffer(cb->cmd, Native<VkBuffer>(b), 0,
                         fmt == 0 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
  }
}

void VkCmd_RecordSetViewport(const VkCtxView&, BackendCmdBufferRef ref, const Rect& r) {
  CbSlot* cb = FindCb(ref);
  if (cb != nullptr) {
    VkViewport vp{static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.width),
                  static_cast<float>(r.height), 0.0f, 1.0f};
    vkCmdSetViewport(cb->cmd, 0, 1, &vp);
  }
}

void VkCmd_RecordSetScissor(const VkCtxView&, BackendCmdBufferRef ref, const Rect& r) {
  CbSlot* cb = FindCb(ref);
  if (cb != nullptr) {
    VkRect2D sc{VkOffset2D{r.x, r.y}, VkExtent2D{r.width, r.height}};
    vkCmdSetScissor(cb->cmd, 0, 1, &sc);
  }
}

void VkCmd_RecordDraw(const VkCtxView&, BackendCmdBufferRef ref, u32 vc, u32 ic, u32 fv, u32 fi) {
  CbSlot* cb = FindCb(ref);
  if (cb != nullptr) {
    vkCmdDraw(cb->cmd, vc, ic, fv, fi);
  }
}

void VkCmd_RecordDrawIndexed(const VkCtxView&, BackendCmdBufferRef ref, u32 ic, u32 inst, u32 fi,
                             s32 vo, u32 fii) {
  CbSlot* cb = FindCb(ref);
  if (cb != nullptr) {
    vkCmdDrawIndexed(cb->cmd, ic, inst, fi, vo, fii);
  }
}

void VkCmd_RecordBindResources(const VkCtxView&, BackendCmdBufferRef,
                               std::span<const ResourceBinding>) {
  // R-ARB-3 占位：绑定模型执行形态 open（VKP-1）；落定前登记不实现直映/自管任一形态
}

void VkCmd_RecordCopyBuffer(const VkCtxView&, BackendCmdBufferRef ref, BackendEntityRef d,
                            BackendEntityRef s, u64 o1, u64 o2, u64 n) {
  CbSlot* cb = FindCb(ref);
  if (cb == nullptr) {
    return;
  }
  VkBufferCopy region{o2, o1, n};
  vkCmdCopyBuffer(cb->cmd, Native<VkBuffer>(s), Native<VkBuffer>(d), 1, &region);
}

void VkCmd_RecordCopyTexture(const VkCtxView&, BackendCmdBufferRef ref, BackendEntityRef d,
                             BackendEntityRef s) {
  CbSlot* cb = FindCb(ref);
  if (cb == nullptr) {
    return;
  }
  VkImageCopy region{};
  region.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  region.srcSubresource.layerCount = 1;
  region.dstSubresource = region.srcSubresource;
  region.extent = VkExtent3D{1, 1, 1}; // 深拷贝参数 open（UPL-4 联动）：v1 全图占位
  vkCmdCopyImage(cb->cmd, Native<VkImage>(s),
                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 Native<VkImage>(d),
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}

void VkCmd_RecordBarrier(const VkCtxView&, BackendCmdBufferRef ref, const BarrierDesc& d,
                         BackendEntityRef imageEntity) {
  CbSlot* cb = FindCb(ref);
  if (cb == nullptr) {
    return;
  }
  // GPU-R03 授权调用链末端（名单校验在 RAHI-4，本叶只执行合法到达——详设 §1.2）
  VkImageMemoryBarrier imgBarrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  VkMemoryBarrier memBarrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
  if (imageEntity != 0) {
    imgBarrier.srcAccessMask = ToAccess(d.srcAccess);
    imgBarrier.dstAccessMask = ToAccess(d.dstAccess);
    imgBarrier.oldLayout = static_cast<VkImageLayout>(d.oldLayout);
    imgBarrier.newLayout = static_cast<VkImageLayout>(d.newLayout);
    imgBarrier.image = Native<VkImage>(imageEntity);
    imgBarrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1};
    vkCmdPipelineBarrier(cb->cmd, ToStage(d.srcStage), ToStage(d.dstStage), 0, 0, nullptr, 0,
                         nullptr, 1, &imgBarrier);
  } else {
    memBarrier.srcAccessMask = ToAccess(d.srcAccess);
    memBarrier.dstAccessMask = ToAccess(d.dstAccess);
    vkCmdPipelineBarrier(cb->cmd, ToStage(d.srcStage), ToStage(d.dstStage), 0, 1, &memBarrier, 0,
                         nullptr, 0, nullptr);
  }
}

void VkCmd_RecordTimestamp(const VkCtxView&, BackendCmdBufferRef ref, u64) {
  CbSlot* cb = FindCb(ref);
  if (cb == nullptr || g_reg.queryPools[cb->frameSlot] == VK_NULL_HANDLE) {
    return;
  }
  const u32 slot = cb->frameSlot;
  const u32 query = g_reg.timestampCursor[slot] % kTimestampQueriesPerSlot;
  ++g_reg.timestampCursor[slot];
  vkCmdWriteTimestamp(cb->cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_reg.queryPools[slot],
                      query);
}

void VkCmd_RecordDebugLabel(const VkCtxView&, BackendCmdBufferRef ref, std::string_view label) {
  CbSlot* cb = FindCb(ref);
  if (cb == nullptr || label.empty()) {
    return;
  }
  char buf[64] = {};
  const u32 n = label.size() < 63 ? static_cast<u32>(label.size()) : 63;
  std::memcpy(buf, label.data(), n);
  VkDebugUtilsLabelEXT vkLabel{VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT};
  vkLabel.pLabelName = buf;
  vkCmdInsertDebugUtilsLabelEXT(cb->cmd, &vkLabel);
}

void VkCmd_RecordPushConstants(const VkCtxView&, BackendCmdBufferRef ref,
                               std::span<const u8> data, u32 layoutOffset) {
  CbSlot* cb = FindCb(ref);
  if (cb == nullptr) {
    return;
  }
  // 管线布局归属 open（VKP-1/R-ARB-3 联动）：BackendPipelineHandle 仅承载
  // VkPipeline，布局回取需 VK-5 私有个体表——v1 在执行侧防御跳过（不落非法句柄）；
  // 随绑定模型落定经协作分发补全（PushConstantsLayout_Get 面已就绪）
  core::Log(core::LogLevel::Warn, "rahi.vk.command",
            "vk push constants 执行待绑定模型落定（R-ARB-3/VKP-1 登记项）：执行侧跳过");
  (void)layoutOffset;
  (void)data;
}

core::Result<void> VkCmd_Submit(const VkCtxView& ctx, BackendCmdBufferRef ref,
                                std::span<const BackendSemaphoreRef> waits,
                                std::span<const BackendSemaphoreRef> signals,
                                BackendFenceRef fence) {
  CbSlot* cb = FindCb(ref);
  if (cb == nullptr) {
    return core::MakeErr<void>(kErrorRhiInvalidHandle, "Submit 悬亡 CB");
  }
  VkSemaphore waitSems[16];
  VkPipelineStageFlags waitStages[16];
  VkSemaphore signalSems[16];
  const u32 nw = waits.size() < 16 ? static_cast<u32>(waits.size()) : 16;
  const u32 ns = signals.size() < 16 ? static_cast<u32>(signals.size()) : 16;
  for (u32 i = 0; i < nw; ++i) {
    waitSems[i] = g_reg.semaphores[waits[i].id - 1];
    waitStages[i] = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  }
  for (u32 i = 0; i < ns; ++i) {
    signalSems[i] = g_reg.semaphores[signals[i].id - 1];
  }
  VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  si.waitSemaphoreCount = nw;
  si.pWaitSemaphores = waitSems;
  si.pWaitDstStageMask = waitStages;
  si.commandBufferCount = 1;
  si.pCommandBuffers = &cb->cmd;
  si.signalSemaphoreCount = ns;
  si.pSignalSemaphores = signalSems;
  VkQueue queue = reinterpret_cast<VkQueue>(ctx.queues[cb->queue]);
  const VkResult r = vkQueueSubmit(queue, 1, &si, g_reg.fences[fence.id - 1]);
  // CB 池归还（复用时重新分配；帧内引用随 Submit 结束）
  ReleaseCommandBuffer(cb->cmd, cb->frameSlot, cb->queue);
  *cb = CbSlot{};
  if (r != VK_SUCCESS) {
    core::Log(core::LogLevel::Error, "rahi.vk.command", "vkQueueSubmit 失败（{}）→ DeviceLost 映射",
              static_cast<int>(r));
    return core::MakeErr<void>(kErrorRhiDeviceLost, "vkQueueSubmit 失败");
  }
  return core::MakeOk();
}

BackendFenceRef VkCmd_FenceCreate(const VkCtxView&, u32) {
  for (u32 i = 0; i < kMaxFences; ++i) {
    if (!g_reg.fenceUsed[i]) {
      VkFenceCreateInfo ci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
      ci.flags = VK_FENCE_CREATE_SIGNALED_BIT; // 契约：初始已信号（首帧零等待）
      if (vkCreateFence(g_reg.device, &ci, nullptr, &g_reg.fences[i]) != VK_SUCCESS) {
        return BackendFenceRef{};
      }
      g_reg.fenceUsed[i] = true;
      return BackendFenceRef{i + 1ull};
    }
  }
  KASSERT(false, "VK-3 fence 池耗尽（{}）", kMaxFences);
  return BackendFenceRef{};
}

void VkCmd_FenceDestroy(const VkCtxView&, BackendFenceRef ref) {
  if (ref.id == 0 || ref.id > kMaxFences || !g_reg.fenceUsed[ref.id - 1]) {
    return;
  }
  vkDestroyFence(g_reg.device, g_reg.fences[ref.id - 1], nullptr);
  g_reg.fenceUsed[ref.id - 1] = false;
  g_reg.fences[ref.id - 1] = VK_NULL_HANDLE;
}

core::ErrorCode VkCmd_FenceWait(const VkCtxView&, BackendFenceRef ref, u64 timeoutNs) {
  if (ref.id == 0 || ref.id > kMaxFences || !g_reg.fenceUsed[ref.id - 1]) {
    return kErrorRhiInvalidFence;
  }
  const VkResult r =
      vkWaitForFences(g_reg.device, 1, &g_reg.fences[ref.id - 1], VK_TRUE, timeoutNs);
  if (r == VK_SUCCESS) {
    return core::kErrorOk;
  }
  if (r == VK_TIMEOUT) {
    return 0x0001'0003; // Core 通用段 Timeout（背压/处置归 RAHI-3）
  }
  return kErrorRhiDeviceLost;
}

bool VkCmd_FenceIsSignaled(const VkCtxView&, BackendFenceRef ref) {
  if (ref.id == 0 || ref.id > kMaxFences || !g_reg.fenceUsed[ref.id - 1]) {
    return false;
  }
  return vkGetFenceStatus(g_reg.device, g_reg.fences[ref.id - 1]) == VK_SUCCESS;
}

void VkCmd_FenceReset(const VkCtxView&, BackendFenceRef ref) {
  if (ref.id != 0 && ref.id <= kMaxFences && g_reg.fenceUsed[ref.id - 1]) {
    vkResetFences(g_reg.device, 1, &g_reg.fences[ref.id - 1]);
  }
}

BackendSemaphoreRef VkCmd_SemaphoreCreate(const VkCtxView&, u32) {
  for (u32 i = 0; i < kMaxSemaphores; ++i) {
    if (!g_reg.semUsed[i]) {
      VkSemaphoreCreateInfo ci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
      if (vkCreateSemaphore(g_reg.device, &ci, nullptr, &g_reg.semaphores[i]) != VK_SUCCESS) {
        return BackendSemaphoreRef{};
      }
      g_reg.semUsed[i] = true;
      return BackendSemaphoreRef{i + 1ull};
    }
  }
  KASSERT(false, "VK-3 semaphore 池耗尽（{}）", kMaxSemaphores);
  return BackendSemaphoreRef{};
}

void VkCmd_SemaphoreDestroy(const VkCtxView&, BackendSemaphoreRef ref) {
  if (ref.id == 0 || ref.id > kMaxSemaphores || !g_reg.semUsed[ref.id - 1]) {
    return;
  }
  vkDestroySemaphore(g_reg.device, g_reg.semaphores[ref.id - 1], nullptr);
  g_reg.semUsed[ref.id - 1] = false;
  g_reg.semaphores[ref.id - 1] = VK_NULL_HANDLE;
}

// 原语句柄槽跨子叶还原（登记备查：VK-3 为 fence/semaphore 唯一宿主；VK-4
// Acquire/Present 执行侧消费。越界/未用返回 nullptr，调用方防御）
VkSemaphore* VkCmd_SemaphoreSlot(u64 id) {
  if (id == 0 || id > kMaxSemaphores || !g_reg.semUsed[id - 1]) {
    return nullptr;
  }
  return &g_reg.semaphores[id - 1];
}

u64 VkCmd_TimestampRawRead(const VkCtxView&) {
  // V-1 供给：返回自装配累计的 query 游标原始计数（timestampPeriod 换算归 RAHI-3/
  // RAHI-7 上游口径 STS-2 open）；vkGetQueryPoolResults 回填属采样口径定稿点。
  u64 acc = 0;
  for (u32 s = 0; s < kMaxSlots; ++s) {
    acc += g_reg.timestampCursor[s];
  }
  return acc;
}

// =============================================================================
// VK-6 消费面（后端内唯一平级边：上传 Copy 录制 / Transfer 提交执行）
// =============================================================================
core::ErrorCode VkCmd_UploadCopy(const VkCtxView&, BackendCmdBufferRef ref, BackendEntityRef dst,
                                 std::span<const VkCopyItem> items) {
  CbSlot* cb = FindCb(ref);
  if (cb == nullptr) {
    return kErrorRhiInvalidHandle;
  }
  // 行距对齐执行（VKU-2 open：v1 按紧密打包经 vkCmdCopyBufferToImage 承载；
  // 线性纹理特性/CPU 重排路径待权衡）
  for (const VkCopyItem& item : items) {
    const UploadCopyRegion& region = item.region;
    if (item.srcBuffer == 0) {
      KASSERT(false, "UploadCopy 空源缓冲（VK-6 块账解析违约）");
      return kErrorRhiInternalUnexpected;
    }
    if (region.dstIsTexture) {
      VkBufferImageCopy copy{};
      copy.bufferRowLength = 0; // 紧密打包（rowAlignment 已在抽象面切分语义内）
      copy.bufferImageHeight = 0;
      copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      copy.imageSubresource.mipLevel = static_cast<u32>(region.dstOffset);
      copy.imageSubresource.layerCount = 1;
      copy.imageExtent = VkExtent3D{1, 1, 1}; // mip 尺寸经 dst 实体元数据回填 open
      vkCmdCopyBufferToImage(cb->cmd, reinterpret_cast<VkBuffer>(item.srcBuffer),
                             Native<VkImage>(dst), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                             &copy);
    } else {
      VkBufferCopy copy{region.srcOffset, region.dstOffset, region.sizeBytes};
      vkCmdCopyBuffer(cb->cmd, reinterpret_cast<VkBuffer>(item.srcBuffer),
                      Native<VkBuffer>(dst), 1, &copy);
    }
  }
  return core::kErrorOk;
}

core::Result<void> VkCmd_TransferSubmit(const VkCtxView& ctx, BackendCmdBufferRef ref,
                                        BackendSemaphoreRef graphicsSignalSem) {
  VkSemaphore signal = VK_NULL_HANDLE;
  u32 signalCount = 0;
  if (graphicsSignalSem.id != 0 && graphicsSignalSem.id <= kMaxSemaphores &&
      g_reg.semUsed[graphicsSignalSem.id - 1]) {
    signal = g_reg.semaphores[graphicsSignalSem.id - 1]; // GPU-R02 Graphics 衔接
    signalCount = 1;
  }
  CbSlot* cb = FindCb(ref);
  if (cb == nullptr) {
    return core::MakeErr<void>(kErrorRhiInvalidHandle, "TransferSubmit 悬亡 CB");
  }
  VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  si.commandBufferCount = 1;
  si.pCommandBuffers = &cb->cmd;
  si.signalSemaphoreCount = signalCount;
  si.pSignalSemaphores = &signal;
  VkQueue transfer = reinterpret_cast<VkQueue>(ctx.queues[static_cast<u32>(QueueType::Transfer)]);
  const VkResult r = vkQueueSubmit(transfer, 1, &si, VK_NULL_HANDLE);
  ReleaseCommandBuffer(cb->cmd, cb->frameSlot, cb->queue);
  *cb = CbSlot{};
  if (r != VK_SUCCESS) {
    return core::MakeErr<void>(kErrorRhiDeviceLost, "Transfer vkQueueSubmit 失败");
  }
  return core::MakeOk();
}

} // namespace engine::rahi

#else // !VKR_VULKAN_AVAILABLE —— stub + 静态断言登记

#include "core/base_types.hpp"

namespace engine::rahi {

static_assert(true, "[VKR] VKR_VULKAN_AVAILABLE 未定义：vk_command 叶体为 stub");

core::ErrorCode Vk_Command_Init(const VkCtxView&) { return kErrorRhiNotSupported; }
void Vk_Command_Shutdown(const VkCtxView&) {}
BackendCmdBufferRef VkCmd_Acquire(const VkCtxView&, u32, QueueType) { return {}; }
void VkCmd_Begin(const VkCtxView&, BackendCmdBufferRef) {}
void VkCmd_End(const VkCtxView&, BackendCmdBufferRef) {}
void VkCmd_Release(const VkCtxView&, BackendCmdBufferRef) {} // stub：无 SDK 档 no-op
void VkCmd_RecordBindPipeline(const VkCtxView&, BackendCmdBufferRef, BackendPipelineHandle) {}
void VkCmd_RecordBindVertexBuffers(const VkCtxView&, BackendCmdBufferRef,
                                   std::span<const BackendEntityRef>) {}
void VkCmd_RecordBindIndexBuffer(const VkCtxView&, BackendCmdBufferRef, BackendEntityRef, u32) {}
void VkCmd_RecordSetViewport(const VkCtxView&, BackendCmdBufferRef, const Rect&) {}
void VkCmd_RecordSetScissor(const VkCtxView&, BackendCmdBufferRef, const Rect&) {}
void VkCmd_RecordDraw(const VkCtxView&, BackendCmdBufferRef, u32, u32, u32, u32) {}
void VkCmd_RecordDrawIndexed(const VkCtxView&, BackendCmdBufferRef, u32, u32, u32, s32, u32) {}
void VkCmd_RecordBindResources(const VkCtxView&, BackendCmdBufferRef,
                               std::span<const ResourceBinding>) {}
void VkCmd_RecordCopyBuffer(const VkCtxView&, BackendCmdBufferRef, BackendEntityRef,
                            BackendEntityRef, u64, u64, u64) {}
void VkCmd_RecordCopyTexture(const VkCtxView&, BackendCmdBufferRef, BackendEntityRef,
                             BackendEntityRef) {}
void VkCmd_RecordBarrier(const VkCtxView&, BackendCmdBufferRef, const BarrierDesc&,
                         BackendEntityRef) {}
void VkCmd_RecordTimestamp(const VkCtxView&, BackendCmdBufferRef, u64) {}
void VkCmd_RecordDebugLabel(const VkCtxView&, BackendCmdBufferRef, std::string_view) {}
void VkCmd_RecordPushConstants(const VkCtxView&, BackendCmdBufferRef, std::span<const u8>, u32) {}
core::Result<void> VkCmd_Submit(const VkCtxView&, BackendCmdBufferRef,
                                std::span<const BackendSemaphoreRef>,
                                std::span<const BackendSemaphoreRef>, BackendFenceRef) {
  return core::MakeErr<void>(kErrorRhiNotSupported, "vk stub");
}
BackendFenceRef VkCmd_FenceCreate(const VkCtxView&, u32) { return {}; }
void VkCmd_FenceDestroy(const VkCtxView&, BackendFenceRef) {}
core::ErrorCode VkCmd_FenceWait(const VkCtxView&, BackendFenceRef, u64) {
  return kErrorRhiNotSupported;
}
bool VkCmd_FenceIsSignaled(const VkCtxView&, BackendFenceRef) { return false; }
void VkCmd_FenceReset(const VkCtxView&, BackendFenceRef) {}
BackendSemaphoreRef VkCmd_SemaphoreCreate(const VkCtxView&, u32) { return {}; }
void VkCmd_SemaphoreDestroy(const VkCtxView&, BackendSemaphoreRef) {}
u64 VkCmd_TimestampRawRead(const VkCtxView&) { return 0; }
core::ErrorCode VkCmd_UploadCopy(const VkCtxView&, BackendCmdBufferRef, BackendEntityRef,
                                 std::span<const VkCopyItem>) {
  return kErrorRhiNotSupported;
}
core::Result<void> VkCmd_TransferSubmit(const VkCtxView&, BackendCmdBufferRef,
                                        BackendSemaphoreRef) {
  return core::MakeErr<void>(kErrorRhiNotSupported, "vk stub");
}

} // namespace engine::rahi

#endif // VKR_VULKAN_AVAILABLE
