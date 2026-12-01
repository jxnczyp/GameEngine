// =============================================================================
// RAHI-2 资源句柄与生命周期 · 叶子实现（resource.cpp）
// 详设路径：docs/rahi/resource_detailed_design.md（v1.0 已冻结）——逐节对账
// 职责：四类句柄表 O(1) Create/Destroy、gen 递增立即失效（MEM-R04）、帧尾安全
//       队列数据与释放执行（MEM-R06，排空触发归 RAHI-3）、占用账本（MEM-R07
//       数据源）、录制引用集登记数据（断言执行归 RAHI-4）、backbuffer 注册。
// 实现说明（裁剪预案 §1.4 泛型表收拢）：四类合一泛型 ResourceEntry 表（单实例
// 四份），O(1) 索引直达 + 空闲链；表内存 MemAlloc Tag=RAHI / 64B 对齐 / 启动期
// 定容（默认 8192/类）。注：Core HandleTable 为 Owner 线程绑定语义（base_types
// 冻结面），与本叶 [Game] 写 / [Render] 读无锁模型不兼容，故叶内按详设 §3.2
// 自实现槽位表（Handle 值语义 8B/{index,gen}/代际失效仍锚定 Core 冻结面）。
// =============================================================================

#include "rahi/rahi_abi.h"
#include "rahi_backend.h"
#include "rahi_device_internal.h"
#include "rahi_resource_internal.h"

#include "core/memory.hpp"

#include <atomic>
#include <cstring>
#include <new>

namespace engine::rahi {
namespace {

inline constexpr u32 kTableCapacityDefault = 8192;  // 启动期配置默认（详设 §3.1）
inline constexpr u32 kSafeQueueCapacity = 65536;    // 帧尾安全队列环容量（风暴上界）
inline constexpr u32 kDrainPerFrameCap = 4096;      // R-ARB-2 单帧释放上限（溢出分批）
inline constexpr u32 kMaxTrackedCmdBufs = 64;       // 引用集登记槽（帧内 CB 上界内）
inline constexpr u32 kMaxRefsPerCmdBuf = 128;       // 单 CB 引用上限（溢出 Warn）
inline constexpr u32 kInvalidFree = 0xFFFFFFFFu;

// ---- 通用资源条目（四表合一；字段按 kind 解释）--------------------------------
struct ResourceEntry {
  BackendEntityRef entity = 0;
  u64 bytes = 0;                                  // 显存账本字节（Pipeline/Sampler = 0）
  MemoryClass memClass = MemoryClass::DeviceLocal;
  u32 a = 0;                                      // tex:width / buf:sizeLo
  u32 b = 0;                                      // tex:height / buf:sizeHi
  u32 c = 1;                                      // tex:depth
  u32 format = 0;                                 // TextureFormat 下标
  u32 usage = 0;
  u32 mips = 1;
  u32 flags = 0;                                  // bit0 = isBackbuffer
};

struct ResourceSlot {
  ResourceEntry value{};
  u32 generation = 1; // 代际 0 保留 Null 语义（MEM-R04）
  u32 nextFree = kInvalidFree;
  bool alive = false;
};

// ---- O(1) 定容槽位表（Tag=RAHI / 64B 对齐；写 [Game]/Drain [Render] 不重叠——
//      FrameEnd 单线程同步点契约，详设 §8 并发用例）-----------------------------
class ResourceTable {
public:
  bool Init(u32 capacity) {
    capacity_ = capacity;
    slots_ = static_cast<ResourceSlot*>(
        core::MemAlloc(sizeof(ResourceSlot) * capacity, 64, MemTag::RAHI));
    if (slots_ == nullptr) {
      return false;
    }
    for (u32 i = 0; i < capacity; ++i) {
      slots_[i] = ResourceSlot{};
    }
    return true;
  }

  void Shutdown() {
    core::MemFree(slots_);
    slots_ = nullptr;
    capacity_ = 0;
  }

  // 耗尽 → 无效 ref + Warn（详设 §5 表耗尽行：Null 句柄 + 告警）
  [[nodiscard]] GenericResourceRef Acquire() {
    u32 index;
    if (freeHead_ != kInvalidFree) {
      index = freeHead_;
      freeHead_ = slots_[index].nextFree;
      slots_[index].alive = true; // 代际已在 Release 递增
    } else if (count_ >= capacity_) {
      core::Log(core::LogLevel::Warn, "rahi.resource", "句柄表耗尽（{} 槽位）→ Null 句柄",
                capacity_);
      return GenericResourceRef{core::kHandleInvalidIndex, 0, kind_, {}}; // index=INVALID 且 gen=0 = 失败
    } else {
      index = count_++;
      slots_[index] = ResourceSlot{};
      slots_[index].alive = true;
    }
    ++aliveCount_;
    return GenericResourceRef{index, slots_[index].generation, kind_, {}};
  }

  // 代际递增立即失效（MEM-R04）；重复/失效释放 = DEBUG 告警 + no-op
  void Release(GenericResourceRef ref) {
    if (ref.index >= count_) {
      KASSERT(false, "Release 越界句柄（index={}）", ref.index);
      return;
    }
    ResourceSlot& s = slots_[ref.index];
    if (!s.alive || s.generation != ref.generation) {
      core::Log(core::LogLevel::Warn, "rahi.resource", "Destroy 已失效句柄（no-op）");
      return; // 不崩溃、不重复释放（详设 §5）
    }
    s.generation = (s.generation == 0xFFFFFFFFu) ? 1u : s.generation + 1u;
    s.alive = false;
    s.nextFree = freeHead_;
    freeHead_ = ref.index;
    --aliveCount_;
  }

  [[nodiscard]] ResourceEntry* TryGet(GenericResourceRef ref) noexcept {
    if (ref.index >= count_) {
      return nullptr;
    }
    ResourceSlot& s = slots_[ref.index];
    if (!s.alive || s.generation != ref.generation) {
      return nullptr; // 代际失效（MEM-R04）
    }
    return &s.value;
  }

  [[nodiscard]] bool IsAlive(GenericResourceRef ref) noexcept {
    return TryGet(ref) != nullptr;
  }

  [[nodiscard]] u32 AliveCount() const noexcept { return aliveCount_; }

  void SetKind(u8 kind) { kind_ = kind; }

  // backbuffer 槽扫描（低频：重建/销毁；RAHI-6 注销协作）
  template <typename Fn>
  void ForEachBackbuffer(Fn&& fn) {
    for (u32 i = 0; i < count_; ++i) {
      if (slots_[i].alive && (slots_[i].value.flags & 1u) != 0) {
        fn(GenericResourceRef{i, slots_[i].generation, kind_, {}});
      }
    }
  }

private:
  ResourceSlot* slots_ = nullptr;
  u32 capacity_ = 0;
  u32 count_ = 0;
  u32 freeHead_ = kInvalidFree;
  u32 aliveCount_ = 0;
  u8 kind_ = 0;
};

// ---- 帧尾安全队列环（MEM-R06 数据所有权归本叶）--------------------------------
struct SafeQueueEntry {
  GenericResourceRef ref{};
  BackendEntityRef entity = 0; // 释放执行目标（防槽位重占后悬亡）
  u32 frameSlot = 0;
  MemoryClass memClass = MemoryClass::DeviceLocal; // 入队时快照（Release 后表内已失读面）
  u64 bytes = 0;
  bool used = false;
};

// ---- 引用集登记（数据归本叶；断言执行归 RAHI-4——详设 §1.2/§9 RES-3）----------
struct RefSetSlot {
  u64 cmdBufId = 0;
  u32 count = 0;
  bool used = false;
  GenericResourceRef refs[kMaxRefsPerCmdBuf];
};

struct ResourceState {
  ResourceTable tables[static_cast<u32>(ResourceKind::Count_)];
  SafeQueueEntry* safeQueue = nullptr;
  u32 sqHead = 0; // 最老未释放
  u32 sqTail = 0; // 下一个入队
  u32 sqLength = 0;
  RefSetSlot refSets[kMaxTrackedCmdBufs];
  std::atomic<u64> occupancy[kMemoryClassCount] = {}; // 账本（[Game] 增 / Drain 减）
  std::atomic<u32> liveHandles{0};
};

[[nodiscard]] ResourceState* State(RhiDevice* device) noexcept {
  return static_cast<ResourceState*>(LeafState_Get(device, LeafStage::Resource));
}

GenericResourceRef ToGeneric(TexHandle h) { return {h.index, h.generation, static_cast<u8>(ResourceKind::Texture), {}}; }
GenericResourceRef ToGeneric(BufHandle h) { return {h.index, h.generation, static_cast<u8>(ResourceKind::Buffer), {}}; }
GenericResourceRef ToGeneric(PipeHandle h) { return {h.index, h.generation, static_cast<u8>(ResourceKind::Pipeline), {}}; }
GenericResourceRef ToGeneric(SamplerHandle h) { return {h.index, h.generation, static_cast<u8>(ResourceKind::Sampler), {}}; }

// 显存字节估算（账本口径：mips 几何级数求和）
[[nodiscard]] u64 EstimateTextureBytes(const TextureDesc& d) {
  // v1 保守格式表（rahi_abi.h §2.3：RGBA8/BGRA8/D24S8/D32）全部 4B/texel；
  // BC7/ASTC 仅为 GpuFeature 能力位（§2.1），不进入 TextureFormat 保守表——
  // 新增格式时须在此维护字节/texel 映射。
  const u32 bpp = 4u;
  u64 total = 0;
  u64 w = d.width, h = d.height, depth = d.depth;
  const u32 mips = d.mips == 0 ? 1 : d.mips;
  for (u32 i = 0; i < mips && (w || h); ++i) {
    total += (w ? w : 1) * (h ? h : 1) * (depth ? depth : 1) * bpp;
    w = w > 1 ? w / 2 : (w ? 1 : 0);
    h = h > 1 ? h / 2 : (h ? 1 : 0);
    depth = depth > 1 ? depth / 2 : (depth ? 1 : 0);
  }
  return total;
}

void LedgerAdd(ResourceState* st, MemoryClass mc, u64 bytes) {
  if (bytes != 0) {
    st->occupancy[static_cast<u32>(mc)].fetch_add(bytes, std::memory_order_relaxed);
  }
}

void LedgerSub(ResourceState* st, MemoryClass mc, u64 bytes) {
  if (bytes != 0) {
    st->occupancy[static_cast<u32>(mc)].fetch_sub(bytes, std::memory_order_relaxed);
  }
}

// ---- 后端实体销毁分派（Pipeline 走管线面，其余走资源面）------------------------
void DestroyBackendEntity(RhiDevice* device, const GenericResourceRef& ref, BackendEntityRef entity) {
  if (entity == 0) {
    return;
  }
  if (ref.kind == static_cast<u8>(ResourceKind::Pipeline)) {
    device->backend->PipelineDestroy(entity);
  } else {
    device->backend->DestroyEntity(entity);
  }
}

// ---- 创建公共尾段：表登记 + 账本增 -------------------------------------------
template <typename HandleT>
[[nodiscard]] Result<HandleT> RegisterCreated(RhiDevice* device, ResourceState* st,
                                              ResourceKind kind, BackendEntityRef entity,
                                              ResourceEntry entry) {
  ResourceTable& table = st->tables[static_cast<u32>(kind)];
  const GenericResourceRef ref = table.Acquire();
  if (ref.index == core::kHandleInvalidIndex) { // Acquire 耗尽哨兵
    DestroyBackendEntity(device, {0, 0, static_cast<u8>(kind), {}}, entity); // 回滚后端实体
    return core::MakeErr<HandleT>(kErrorRhiInvalidHandle, "句柄表耗尽（Null 句柄）");
  }
  ResourceEntry* slot = table.TryGet(ref);
  *slot = entry; // 账本/元数据落槽（bytes/memClass/desc 字段）
  slot->entity = entity;
  HandleT out;
  out.index = ref.index;
  out.generation = ref.generation;
  st->liveHandles.fetch_add(1, std::memory_order_relaxed);
  return core::MakeOk(out);
}

// ---- Destroy 全链（公共四重载共用）：gen 递增 + 入安全队列 --------------------
void DestroyGeneric(RhiDevice* device, GenericResourceRef ref) {
  ResourceState* st = State(device);
  ResourceTable& table = st->tables[ref.kind];
  ResourceEntry* entry = table.TryGet(ref);
  if (entry == nullptr) {
    core::Log(core::LogLevel::Warn, "rahi.resource", "Destroy 失效/非法句柄（no-op + DEBUG 告警）");
    return; // 失效句柄 no-op（详设 §5）
  }
  const BackendEntityRef entity = entry->entity;
  const MemoryClass mc = entry->memClass;
  const u64 bytes = entry->bytes;
  table.Release(ref); // gen 递增：立即失效（MEM-R06 第一步）

  // 入帧尾安全队列（槽位语义归 RAHI-3：currentFrameSlot 由 FrameBegin 维护）
  if (st->sqLength >= kSafeQueueCapacity) {
    // 结构性压力（单帧销毁风暴超环容量）：告警 + 立即后端销毁（违安全时序，登记）
    KASSERT(false, "帧尾安全队列溢出（>{}）：立即销毁最老项（违 MEM-R06 时序，需 guardian 复核）",
            kSafeQueueCapacity);
    core::Log(core::LogLevel::Error, "rahi.resource", "安全队列溢出：强制后端销毁（entity={:#x}）", entity);
    DestroyBackendEntity(device, ref, entity);
    LedgerSub(st, mc, bytes);
    return;
  }
  SafeQueueEntry& slot = st->safeQueue[st->sqTail];
  slot.ref = ref;
  slot.entity = entity;
  slot.frameSlot = device->currentFrameSlot;
  slot.memClass = mc;
  slot.bytes = bytes;
  slot.used = true;
  st->sqTail = (st->sqTail + 1) % kSafeQueueCapacity;
  ++st->sqLength;
}

// ---- 引用集槽查找（无则分配）-------------------------------------------------
RefSetSlot* FindOrCreateRefSet(ResourceState* st, u64 cmdBufId) {
  RefSetSlot* freeSlot = nullptr;
  for (u32 i = 0; i < kMaxTrackedCmdBufs; ++i) {
    if (st->refSets[i].used && st->refSets[i].cmdBufId == cmdBufId) {
      return &st->refSets[i];
    }
    if (!st->refSets[i].used && freeSlot == nullptr) {
      freeSlot = &st->refSets[i];
    }
  }
  if (freeSlot == nullptr) {
    KASSERT(false, "引用集登记槽耗尽（{}）——帧内 CB 数超假设", kMaxTrackedCmdBufs);
    return nullptr;
  }
  freeSlot->cmdBufId = cmdBufId;
  freeSlot->count = 0;
  freeSlot->used = true;
  return freeSlot;
}

void TrackGeneric(RhiDevice* device, u64 cmdBufId, GenericResourceRef ref) {
  ResourceState* st = State(device);
  RefSetSlot* set = FindOrCreateRefSet(st, cmdBufId);
  if (set == nullptr) {
    return;
  }
  for (u32 i = 0; i < set->count; ++i) { // 去重
    const GenericResourceRef& r = set->refs[i];
    if (r.index == ref.index && r.generation == ref.generation && r.kind == ref.kind) {
      return;
    }
  }
  if (set->count >= kMaxRefsPerCmdBuf) {
    core::Log(core::LogLevel::Warn, "rahi.resource", "引用集超限（{}）——溢出引用不入集", kMaxRefsPerCmdBuf);
    return;
  }
  set->refs[set->count++] = ref;
}

} // namespace {（internal helper 段结束；以下为 internal 头声明的外部链接实现）

// =============================================================================
// 装配钩子（RAHI-1 触发；详设 §4.1：四表构造 → 安全队列构造 → 账本清零）
// =============================================================================
core::ErrorCode Resource_Init(RhiDevice* device, const AssembleContext& /*ctx*/) {
  void* mem = core::MemAlloc(sizeof(ResourceState), 64, MemTag::RAHI);
  if (mem == nullptr) {
    return 0x0001'0001; // Core OutOfMemory
  }
  ResourceState* st = new (mem) ResourceState();

  for (u32 k = 0; k < static_cast<u32>(ResourceKind::Count_); ++k) {
    st->tables[k].SetKind(static_cast<u8>(k));
    if (!st->tables[k].Init(kTableCapacityDefault)) {
      for (u32 j = 0; j < k; ++j) {
        st->tables[j].Shutdown();
      }
      st->~ResourceState();
      core::MemFree(st);
      return 0x0001'0001;
    }
  }
  st->safeQueue = static_cast<SafeQueueEntry*>(
      core::MemAlloc(sizeof(SafeQueueEntry) * kSafeQueueCapacity, 64, MemTag::RAHI));
  if (st->safeQueue == nullptr) {
    for (u32 k = 0; k < static_cast<u32>(ResourceKind::Count_); ++k) {
      st->tables[k].Shutdown();
    }
    st->~ResourceState();
    core::MemFree(st);
    return 0x0001'0001;
  }
  for (u32 i = 0; i < kSafeQueueCapacity; ++i) {
    st->safeQueue[i] = SafeQueueEntry{};
  }
  LeafState_Set(device, LeafStage::Resource, st);
  core::Log(core::LogLevel::Info, "rahi.resource", "Resource 装配完成（表容量 {}）", kTableCapacityDefault);
  return core::kErrorOk;
}

void Resource_Teardown(RhiDevice* device) {
  ResourceState* st = State(device);
  if (st == nullptr) {
    return;
  }
  // 全量排空（FlushIdle 后全部槽位视为已信号；device 详设 §4.4 编排保证）
  u32 totalReleased = 0;
  u32 released = 0;
  do { // 分批循环直至清空（Drain 单帧上限不适用销毁路径）
    released = Resource_SafeQueue_Drain(device, std::span<const u32>{});
    totalReleased += released;
  } while (released != 0);

  // 收口确认（device 详设 §4.4 v1.2：纯句柄残留 = Error + 泄漏登记）
  const u32 residual = st->liveHandles.load(std::memory_order_relaxed);
  if (residual != 0) {
    core::Log(core::LogLevel::Error, "rahi.resource",
              "DestroyDevice 收口：句柄表残留 {} 个存活句柄（泄漏登记）", residual);
  }

  core::MemFree(st->safeQueue);
  for (u32 k = 0; k < static_cast<u32>(ResourceKind::Count_); ++k) {
    st->tables[k].Shutdown();
  }
  st->~ResourceState();
  core::MemFree(st);
  LeafState_Set(device, LeafStage::Resource, nullptr);
  (void)totalReleased;
}

// =============================================================================
// 帧尾安全队列排空（RAHI-3 FrameEnd 触发；详设 §2/§4.3/§9 RES-1）
// signaledSlots 为空 span = 全量排空（销毁路径）；单帧释放上限 4096 分批
// =============================================================================
u32 Resource_SafeQueue_Drain(RhiDevice* device, std::span<const u32> signaledSlots) {
  ResourceState* st = State(device);
  if (st == nullptr || st->sqLength == 0) {
    return 0;
  }
  const bool drainAll = signaledSlots.empty();
  u32 released = 0;
  while (st->sqLength > 0 && released < kDrainPerFrameCap) {
    SafeQueueEntry& entry = st->safeQueue[st->sqHead];
    bool signaled = drainAll;
    if (!signaled) {
      for (u32 slot : signaledSlots) {
        if (slot == entry.frameSlot) {
          signaled = true;
          break;
        }
      }
    }
    if (!signaled) {
      break; // 队首未信号：MEM-R06 保序（队首阻塞后续同槽位项检查由循环保证）
    }
    // 执行后端实体销毁 + 账本扣减（账本字段为入队快照；表槽已代际失效不再读）
    DestroyBackendEntity(device, entry.ref, entry.entity);
    LedgerSub(st, entry.memClass, entry.bytes);
    st->liveHandles.fetch_sub(1, std::memory_order_relaxed);
    entry.used = false;
    st->sqHead = (st->sqHead + 1) % kSafeQueueCapacity;
    --st->sqLength;
    ++released;
  }
  if (st->sqLength > kDrainPerFrameCap) { // R-ARB-2 溢出：跨帧分批 + 告警（详设 §5）
    core::Log(core::LogLevel::Warn, "rahi.resource",
              "帧尾安全队列积压 {} 项（>{}）：跨帧分批释放中", st->sqLength, kDrainPerFrameCap);
  }
  return released;
}

// =============================================================================
// 引用集登记实现（数据面；断言执行在 RAHI-4）
// =============================================================================
void Resource_RefSet_Track(RhiDevice* d, u64 id, TexHandle h) noexcept { TrackGeneric(d, id, ToGeneric(h)); }
void Resource_RefSet_Track(RhiDevice* d, u64 id, BufHandle h) noexcept { TrackGeneric(d, id, ToGeneric(h)); }
void Resource_RefSet_Track(RhiDevice* d, u64 id, PipeHandle h) noexcept { TrackGeneric(d, id, ToGeneric(h)); }
void Resource_RefSet_Track(RhiDevice* d, u64 id, SamplerHandle h) noexcept { TrackGeneric(d, id, ToGeneric(h)); }

void UntrackGeneric(RhiDevice* device, u64 cmdBufId, GenericResourceRef ref) noexcept {
  ResourceState* st = State(device);
  for (u32 i = 0; i < kMaxTrackedCmdBufs; ++i) {
    RefSetSlot& set = st->refSets[i];
    if (!set.used || set.cmdBufId != cmdBufId) {
      continue;
    }
    for (u32 r = 0; r < set.count; ++r) {
      if (set.refs[r].index == ref.index && set.refs[r].generation == ref.generation &&
          set.refs[r].kind == ref.kind) {
        set.refs[r] = set.refs[set.count - 1];
        --set.count;
        return;
      }
    }
    return;
  }
}

void Resource_RefSet_Untrack(RhiDevice* device, u64 cmdBufId, TexHandle h) noexcept {
  UntrackGeneric(device, cmdBufId, ToGeneric(h));
}

void Resource_RefSet_Untrack(RhiDevice* device, u64 cmdBufId, BufHandle h) noexcept {
  UntrackGeneric(device, cmdBufId, ToGeneric(h));
}

u32 Resource_RefSet_CountDead(RhiDevice* device, u64 cmdBufId) noexcept {
  ResourceState* st = State(device);
  for (u32 i = 0; i < kMaxTrackedCmdBufs; ++i) {
    const RefSetSlot& set = st->refSets[i];
    if (!set.used || set.cmdBufId != cmdBufId) {
      continue;
    }
    u32 dead = 0;
    for (u32 r = 0; r < set.count; ++r) {
      if (!st->tables[set.refs[r].kind].IsAlive(set.refs[r])) {
        ++dead; // 录制中销毁引用资源（断言数据，RAHI-4 执行）
      }
    }
    return dead;
  }
  return 0;
}

void Resource_RefSet_Clear(RhiDevice* device, u64 cmdBufId) noexcept {
  ResourceState* st = State(device);
  for (u32 i = 0; i < kMaxTrackedCmdBufs; ++i) {
    if (st->refSets[i].used && st->refSets[i].cmdBufId == cmdBufId) {
      st->refSets[i].used = false;
      st->refSets[i].count = 0;
      return;
    }
  }
}

// =============================================================================
// 有效性/实体解析（O(1) 无锁读；RAHI-4/RAHI-5 消费）
// =============================================================================
bool Resource_IsAlive(RhiDevice* d, TexHandle h) noexcept { return State(d)->tables[0].IsAlive(ToGeneric(h)); }
bool Resource_IsAlive(RhiDevice* d, BufHandle h) noexcept { return State(d)->tables[1].IsAlive(ToGeneric(h)); }
bool Resource_IsAlive(RhiDevice* d, PipeHandle h) noexcept { return State(d)->tables[2].IsAlive(ToGeneric(h)); }
bool Resource_IsAlive(RhiDevice* d, SamplerHandle h) noexcept { return State(d)->tables[3].IsAlive(ToGeneric(h)); }

BackendEntityRef Resource_Resolve(RhiDevice* d, TexHandle h) noexcept {
  ResourceEntry* e = State(d)->tables[0].TryGet(ToGeneric(h));
  return e != nullptr ? e->entity : 0;
}
BackendEntityRef Resource_Resolve(RhiDevice* d, BufHandle h) noexcept {
  ResourceEntry* e = State(d)->tables[1].TryGet(ToGeneric(h));
  return e != nullptr ? e->entity : 0;
}
BackendEntityRef Resource_Resolve(RhiDevice* d, PipeHandle h) noexcept {
  ResourceEntry* e = State(d)->tables[2].TryGet(ToGeneric(h));
  return e != nullptr ? e->entity : 0;
}
BackendEntityRef Resource_Resolve(RhiDevice* d, SamplerHandle h) noexcept {
  ResourceEntry* e = State(d)->tables[3].TryGet(ToGeneric(h));
  return e != nullptr ? e->entity : 0;
}

bool Resource_LookupTexture(RhiDevice* device, TexHandle h, TextureMeta& out) noexcept {
  ResourceEntry* e = State(device)->tables[0].TryGet(ToGeneric(h));
  if (e == nullptr) {
    return false;
  }
  out.width = e->a;
  out.height = e->b;
  out.depth = e->c;
  out.format = e->format;
  out.mips = e->mips;
  out.rowPitchBytes = 0; // 行距由 RAHI-5 按 Caps.texelRowAlignment 计算（能力值归 RAHI-1）
  return true;
}

// =============================================================================
// 观测数据供给（RAHI-7 拉取；原子宽快照——偶发偏旧口径，详设 §9 RES-4 登记）
// =============================================================================
VramPerClass Resource_Occupancy_Snapshot(RhiDevice* device) noexcept {
  ResourceState* st = State(device);
  VramPerClass out{};
  for (u32 i = 0; i < kMemoryClassCount; ++i) {
    out.bytes[i] = st->occupancy[i].load(std::memory_order_relaxed);
  }
  return out;
}

u32 Resource_LiveHandleCount(RhiDevice* device) noexcept {
  return State(device)->liveHandles.load(std::memory_order_relaxed);
}

// =============================================================================
// 交换链 backbuffer 登记协作（RAHI-6；VKS-1 路线③：列表经门面中转注册）
// =============================================================================
TexHandle Resource_RegisterBackbuffer(RhiDevice* device, BackendEntityRef entity,
                                      const TextureDesc& desc) {
  ResourceState* st = State(device);
  ResourceTable& table = st->tables[static_cast<u32>(ResourceKind::Texture)];
  const GenericResourceRef ref = table.Acquire();
  TexHandle out{};
  if (ref.index == core::kHandleInvalidIndex) {
    core::Log(core::LogLevel::Error, "rahi.resource", "backbuffer 注册失败：句柄表耗尽");
    return out; // Null
  }
  ResourceEntry* e = table.TryGet(ref);
  e->entity = entity;
  e->bytes = EstimateTextureBytes(desc);
  e->memClass = MemoryClass::DeviceLocal;
  e->a = desc.width;
  e->b = desc.height;
  e->c = desc.depth;
  e->format = static_cast<u32>(desc.format);
  e->mips = desc.mips;
  e->flags = 1u; // isBackbuffer
  LedgerAdd(st, e->memClass, e->bytes); // occupancy 账本同步（MEM-R07 唯一口径：
  // backbuffer 占 DeviceLocal，不入账则 GpuStats 显存分列漏报——2026-12-01
  // DEF-RAHI-1 返修后全装配用例激活暴露，随 M6-ARB-20261201 收口）
  st->liveHandles.fetch_add(1, std::memory_order_relaxed);
  out.index = ref.index;
  out.generation = ref.generation;
  return out;
}

void Resource_UnregisterBackbuffers(RhiDevice* device) {
  ResourceState* st = State(device);
  // 低频路径（重建/销毁，非帧热点）：扫描注销 isBackbuffer 槽位；实体销毁归 VK-4
  st->tables[static_cast<u32>(ResourceKind::Texture)].ForEachBackbuffer([st](GenericResourceRef ref) {
    auto& table = st->tables[static_cast<u32>(ResourceKind::Texture)];
    if (ResourceEntry* e = table.TryGet(ref)) {
      LedgerSub(st, e->memClass, e->bytes); // 账本出账（与 RegisterBackbuffer 入账配对）
    }
    table.Release(ref);
    st->liveHandles.fetch_sub(1, std::memory_order_relaxed);
  });
}

// =============================================================================
// GpuBytes（[Any]；失效 → 0 + DEBUG 告警）
// =============================================================================
u64 Resource_GpuBytes(RhiDevice* d, TexHandle h) noexcept {
  ResourceEntry* e = State(d)->tables[0].TryGet(ToGeneric(h));
#ifndef NDEBUG
  if (e == nullptr && h.IsValid()) {
    core::Log(core::LogLevel::Warn, "rahi.resource", "GpuBytes 失效句柄（返回 0）");
  }
#endif
  return e != nullptr ? e->bytes : 0;
}
u64 Resource_GpuBytes(RhiDevice* d, BufHandle h) noexcept {
  ResourceEntry* e = State(d)->tables[1].TryGet(ToGeneric(h));
  return e != nullptr ? e->bytes : 0;
}
u64 Resource_GpuBytes(RhiDevice* d, PipeHandle h) noexcept {
  ResourceEntry* e = State(d)->tables[2].TryGet(ToGeneric(h));
  return e != nullptr ? e->bytes : 0;
}
u64 Resource_GpuBytes(RhiDevice* d, SamplerHandle h) noexcept {
  ResourceEntry* e = State(d)->tables[3].TryGet(ToGeneric(h));
  return e != nullptr ? e->bytes : 0;
}

// =============================================================================
// 公共 API 实现（rahi_abi.h 契约；[Game] 写）
// =============================================================================
Result<BufHandle> CreateBuffer(RhiDevice* device, const BufferDesc& desc) {
  if (desc.size == 0) {
    return core::MakeErr<BufHandle>(kErrorRhiInvalidParam, "BufferDesc.size == 0");
  }
  auto entity = device->backend->CreateBuffer(desc);
  if (entity.IsErr()) {
    return core::MakeErr<BufHandle>(entity.error, "CreateBuffer 后端失败（不驱逐，Asset LRU 协作）");
  }
  ResourceState* st = State(device);
  ResourceEntry entry{};
  entry.bytes = desc.size;
  entry.memClass = desc.memClass;
  entry.a = static_cast<u32>(desc.size & 0xFFFFFFFFu);
  entry.b = static_cast<u32>(desc.size >> 32);
  entry.usage = desc.usage;
  Result<BufHandle> out = RegisterCreated<BufHandle>(device, st, ResourceKind::Buffer, entity.value, entry);
  if (out.IsOk()) {
    LedgerAdd(st, desc.memClass, desc.size);
  }
  return out;
}

Result<TexHandle> CreateTexture(RhiDevice* device, const TextureDesc& desc) {
  if (desc.width == 0 || desc.height == 0) {
    return core::MakeErr<TexHandle>(kErrorRhiInvalidParam, "TextureDesc 尺寸为 0");
  }
  auto entity = device->backend->CreateTexture(desc);
  if (entity.IsErr()) {
    return core::MakeErr<TexHandle>(entity.error, "CreateTexture 后端失败（不驱逐）");
  }
  ResourceState* st = State(device);
  ResourceEntry entry{};
  entry.bytes = EstimateTextureBytes(desc);
  entry.memClass = desc.memClass;
  entry.a = desc.width;
  entry.b = desc.height;
  entry.c = desc.depth;
  entry.format = static_cast<u32>(desc.format);
  entry.usage = desc.usage;
  entry.mips = desc.mips;
  Result<TexHandle> out = RegisterCreated<TexHandle>(device, st, ResourceKind::Texture, entity.value, entry);
  if (out.IsOk()) {
    LedgerAdd(st, desc.memClass, entry.bytes);
  }
  return out;
}

Result<PipeHandle> CreatePipeline(RhiDevice* device, const PipelineDesc& desc) {
  auto entity = device->backend->PipelineCreate(desc);
  if (entity.IsErr()) {
    return core::MakeErr<PipeHandle>(entity.error, "PipelineCreate 失败（含日志，Renderer fallback 归模块外）");
  }
  ResourceState* st = State(device);
  Result<PipeHandle> out = RegisterCreated<PipeHandle>(device, st, ResourceKind::Pipeline, entity.value, {});
  return out;
}

Result<SamplerHandle> CreateSampler(RhiDevice* device, const SamplerDesc& desc) {
  auto entity = device->backend->CreateSampler(desc);
  if (entity.IsErr()) {
    return core::MakeErr<SamplerHandle>(entity.error, "CreateSampler 后端失败");
  }
  ResourceState* st = State(device);
  return RegisterCreated<SamplerHandle>(device, st, ResourceKind::Sampler, entity.value, {});
}

void Destroy(RhiDevice* device, BufHandle h) { DestroyGeneric(device, ToGeneric(h)); }
void Destroy(RhiDevice* device, TexHandle h) { DestroyGeneric(device, ToGeneric(h)); }
void Destroy(RhiDevice* device, PipeHandle h) { DestroyGeneric(device, ToGeneric(h)); }
void Destroy(RhiDevice* device, SamplerHandle h) { DestroyGeneric(device, ToGeneric(h)); }

u64 GpuBytes(RhiDevice* device, BufHandle h) { return Resource_GpuBytes(device, h); }
u64 GpuBytes(RhiDevice* device, TexHandle h) { return Resource_GpuBytes(device, h); }

// 装配钩子静态注册（TW-DEV-1 方案 A：子叶→本叶单向）
[[maybe_unused]] const bool kResourceHookRegistered =
    LeafHook_Register(LeafStage::Resource, &Resource_Init, &Resource_Teardown);

} // namespace engine::rahi
