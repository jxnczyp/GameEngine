// =============================================================================
// RAHI-2 资源句柄与生命周期 · internal 头（叶子内部消费面）
// 详设路径：docs/rahi/resource_detailed_design.md（v1.0，已冻结落卷 2026-11-29）
// 层内边集（权威）：{RAHI-2→RAHI-1}——本头仅依赖 abi/backend/device_internal + Core。
// 帧尾安全队列：数据与释放执行归本叶；排空触发归 RAHI-3 FrameEnd（单向 3→2）。
// MemTag：句柄表/安全队列/账本自有内存一律 Tag=RAHI（R-ARB-6，MEM-R01，64B 对齐）。
// 线程：写操作 [Game]；TryGet/校验/GpuBytes/快照读 [Render]/[Any] 无锁安全。
// =============================================================================

#pragma once

#include "rahi/rahi_abi.h"
#include "rahi_backend.h"
#include "rahi_device_internal.h"

#include <span>

namespace engine::rahi {

// ---- 句柄类编码（type-erased 引用集/安全队列统一登记载体）--------------------
enum class ResourceKind : u8 {
  Texture = 0,
  Buffer = 1,
  Pipeline = 2,
  Sampler = 3,
  Count_
};

struct GenericResourceRef { // 12B 紧凑登记单元（引用集/安全队列共用）
  u32 index = 0;
  u32 generation = 0;
  u8 kind = 0; // ResourceKind
  u8 reserved[3] = {};
};

// ---- 元数据查询（RAHI-5 上传拆分消费：mip 尺寸/格式）-------------------------
struct TextureMeta {
  u32 width = 0;
  u32 height = 0;
  u32 depth = 1;
  u32 format = 0; // TextureFormat 下标
  u32 mips = 1;
  u64 rowPitchBytes = 0; // 按 texelRowAlignment 计算的最小行距
};

// =============================================================================
// internal 消费面（消费者→本叶，均为层内权威边集内单向）
// =============================================================================

// 装配钩子（RAHI-1 触发；ctx 携带 Caps/QueueMap 快照）
core::ErrorCode Resource_Init(RhiDevice* device, const AssembleContext& ctx);
void Resource_Teardown(RhiDevice* device);

// 有效性/实体解析（RAHI-4 录制校验、RAHI-5 上传校验；O(1) 无锁读）
[[nodiscard]] bool Resource_IsAlive(RhiDevice*, TexHandle) noexcept;
[[nodiscard]] bool Resource_IsAlive(RhiDevice*, BufHandle) noexcept;
[[nodiscard]] bool Resource_IsAlive(RhiDevice*, PipeHandle) noexcept;
[[nodiscard]] bool Resource_IsAlive(RhiDevice*, SamplerHandle) noexcept;
[[nodiscard]] BackendEntityRef Resource_Resolve(RhiDevice*, TexHandle) noexcept;
[[nodiscard]] BackendEntityRef Resource_Resolve(RhiDevice*, BufHandle) noexcept;
[[nodiscard]] BackendEntityRef Resource_Resolve(RhiDevice*, PipeHandle) noexcept;
[[nodiscard]] BackendEntityRef Resource_Resolve(RhiDevice*, SamplerHandle) noexcept;
[[nodiscard]] bool Resource_LookupTexture(RhiDevice*, TexHandle, TextureMeta& out) noexcept;

// 录制引用集登记（数据归本叶；断言执行归 RAHI-4，详设 §1.2）。
// cmdBufId 由 RAHI-4 分配（单调递增）；单 CB 引用上限内 O(1)。
void Resource_RefSet_Track(RhiDevice*, u64 cmdBufId, TexHandle) noexcept;
void Resource_RefSet_Track(RhiDevice*, u64 cmdBufId, BufHandle) noexcept;
void Resource_RefSet_Track(RhiDevice*, u64 cmdBufId, PipeHandle) noexcept;
void Resource_RefSet_Track(RhiDevice*, u64 cmdBufId, SamplerHandle) noexcept;
void Resource_RefSet_Untrack(RhiDevice*, u64 cmdBufId, TexHandle) noexcept;
void Resource_RefSet_Untrack(RhiDevice*, u64 cmdBufId, BufHandle) noexcept;
// 校验：返回引用集中已失效句柄数（RAHI-4 End 时断言 0——录制中销毁引用资源）
[[nodiscard]] u32 Resource_RefSet_CountDead(RhiDevice*, u64 cmdBufId) noexcept;
void Resource_RefSet_Clear(RhiDevice*, u64 cmdBufId) noexcept;

// 帧尾安全队列：Destroy 内部入队（槽位 = device->currentFrameSlot，语义归 RAHI-3）
// Drain 由 RAHI-3 FrameEnd 触发：仅对已信号槽位项执行后端销毁 + 账本扣减 + 表槽回收；
// 返回本帧释放数；单帧释放上限 4096（R-ARB-2 溢出跨帧分批，详设 §5/§9 RES-1）
[[nodiscard]] u32 Resource_SafeQueue_Drain(RhiDevice*, std::span<const u32> signaledSlots);

// 观测数据供给（RAHI-7 拉取；MEM-R07 数据源，无自主预算决策）
[[nodiscard]] VramPerClass Resource_Occupancy_Snapshot(RhiDevice*) noexcept;
[[nodiscard]] u32 Resource_LiveHandleCount(RhiDevice*) noexcept;

// 交换链 backbuffer 登记协作（RAHI-6；VKS-1：句柄注册归 RAHI-2，实体归 VK-4）
[[nodiscard]] TexHandle Resource_RegisterBackbuffer(RhiDevice*, BackendEntityRef entity,
                                                    const TextureDesc& desc);
void Resource_UnregisterBackbuffers(RhiDevice*); // 重建/销毁：句柄全量注销（实体不销毁）

// 公共 GpuBytes 本叶实现（[Any]；失效 → 0 + DEBUG 告警，MEM-R04 风格）
[[nodiscard]] u64 Resource_GpuBytes(RhiDevice*, TexHandle) noexcept;
[[nodiscard]] u64 Resource_GpuBytes(RhiDevice*, BufHandle) noexcept;
[[nodiscard]] u64 Resource_GpuBytes(RhiDevice*, PipeHandle) noexcept;
[[nodiscard]] u64 Resource_GpuBytes(RhiDevice*, SamplerHandle) noexcept;

} // namespace engine::rahi
