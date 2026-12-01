// =============================================================================
// RAHI-7 统计与观测 · 叶子实现（stats_obs.cpp）
// 详设路径：docs/rahi/stats_obs_detailed_design.md（v1.1 已冻结）——逐节对账
// 职责：GpuStats 聚合（三数据源拉取）、双缓冲无锁快照（[Any] Query O(1)）、
//       Profiler 上报（低侵入单次快照写；模块级 →Profiler 唯一出口）。
// 数据流：FrameEnd（RAHI-3）置 Dirty → QueryGpuStats（[Any]）拉取触发置备
// （置备-拉取-上报节拍，详设 §4.2；STS-1 触发方式 open——取内联拉取口径）。
// =============================================================================

#include "rahi/rahi_abi.h"
#include "rahi_device_internal.h"
#include "rahi_framesync_internal.h"
#include "rahi_resource_internal.h"
#include "rahi_stats_internal.h"
#include "rahi_upload_internal.h"

#include "core/memory.hpp"

#include <atomic>
#include <new>

namespace engine::rahi {
namespace {

struct StatsState {
  GpuStats buffers[2]{};           // 聚合双缓冲（Init 期预分配，稳态零分配）
  std::atomic<u32> readIndex{0};   // 读侧当前快照下标
  std::atomic<bool> provisioning{false}; // CAS 防并发重入（[Any] 多调方）
  // timestamp 分桶表（详设 §3「分桶预分配；name 桶上限溢出合并为 OTHER」；
  // GAP-2 闭环【M6-ARB-20261201 方案 A】：Init 期随 StatsState 块预分配，
  // 置备期写入、稳态零堆分配；本帧聚合值按帧聚合桶累计，name 级细分待
  // VK-3 RecordTimestamp nameHash 供给接缝开通后扩容——v1-evolving 注记）
  struct Bucket {
    u64 nameHash = 0;
    f64 totalMs = 0.0;
    u32 hits = 0;
  };
  static constexpr u32 kBucketCapacity = 16; // name 桶上限（溢出合并 OTHER）
  Bucket buckets[kBucketCapacity]{};
  Bucket other{}; // 溢出合并桶（OTHER，详设 §5「分桶溢出」降级路径）
  u32 bucketCount = 0;
};

// 分桶累计（详设 §3/§5：name 命中既有桶则累加；容量满则合并 OTHER 桶 + DEBUG 告警）
void BucketAccumulate(StatsState* st, u64 nameHash, f64 deltaMs) {
  for (u32 i = 0; i < st->bucketCount; ++i) {
    if (st->buckets[i].nameHash == nameHash) {
      st->buckets[i].totalMs += deltaMs;
      ++st->buckets[i].hits;
      return;
    }
  }
  if (st->bucketCount < StatsState::kBucketCapacity) {
    st->buckets[st->bucketCount] = StatsState::Bucket{nameHash, deltaMs, 1u};
    ++st->bucketCount;
    return;
  }
  st->other.totalMs += deltaMs; // 溢出合并 OTHER（不丢弃统计，详设 §5）
  ++st->other.hits;
#ifndef NDEBUG
  core::Log(core::LogLevel::Debug, "rahi.stats", "分桶溢出合并 OTHER（桶上限 {}）",
            StatsState::kBucketCapacity);
#endif
}

[[nodiscard]] StatsState* State(RhiDevice* device) noexcept {
  return static_cast<StatsState*>(LeafState_Get(device, LeafStage::Stats));
}

// 上报通道全局登记槽（Profiler 单实例；Init 期登记，方向 Profiler→RAHI 注册、
// RAHI→Profiler 数据流经回调——DAG 显式边的执行期表达，登记备查）
std::atomic<GpuStatsReportFn>& HookSlot() {
  static std::atomic<GpuStatsReportFn> slot{nullptr};
  return slot;
}

void ReportToProfiler(const GpuStats& snapshot) {
  // 低侵入：单快照写（STS-1 open；未登记 = no-op，Profiler 缺席不破坏 RAHI）
  const GpuStatsReportFn hook = HookSlot().load(std::memory_order_acquire);
  if (hook != nullptr) {
    hook(snapshot);
  }
}

} // namespace

// =============================================================================
// 装配钩子（详设 §4.1：双缓冲构造 + 分桶表预分配 + 上报通道登记）
// 分桶表预分配【GAP-2 闭环，M6-ARB-20261201 方案 A】：桶表随 StatsState 块一次
// 分配（Tag=RAHI），Init 即预置完毕，置备期仅写入（稳态 0 堆分配，MEM-R05）。
// =============================================================================
core::ErrorCode Stats_Init(RhiDevice* device, const AssembleContext& /*ctx*/) {
  void* mem = core::MemAlloc(sizeof(StatsState), 64, MemTag::RAHI);
  if (mem == nullptr) {
    return 0x0001'0001;
  }
  StatsState* st = new (mem) StatsState();
  LeafState_Set(device, LeafStage::Stats, st);
  core::Log(core::LogLevel::Info, "rahi.stats",
            "Stats 装配完成（双缓冲 + 分桶表 ×{} 预分配，Tag=RAHI）",
            StatsState::kBucketCapacity);
  return core::kErrorOk;
}

void Stats_Teardown(RhiDevice* device) {
  StatsState* st = State(device);
  if (st == nullptr) {
    return;
  }
  HookSlot().store(nullptr, std::memory_order_release); // 上报通道注销（§4.4：零外调）
  st->~StatsState();
  core::MemFree(st);
  LeafState_Set(device, LeafStage::Stats, nullptr);
}

// =============================================================================
// 数据置备（拉取口径：读 Dirty → 三源拉取 → 聚合写写侧缓冲 → CAS 交换 → 上报）
// =============================================================================
void Stats_ProvisionIfDirty(RhiDevice* device) {
  StatsState* st = State(device);
  if (st == nullptr || !FrameSync_GpuStats_Dirty(device)) {
    return; // 无置备需求：读侧沿用上一帧快照（详设 §8 边界）
  }
  bool expected = false;
  if (!st->provisioning.compare_exchange_strong(expected, true, std::memory_order_acquire)) {
    return; // 他线程置备中：读侧取现快照（无锁，无撕裂）
  }

  GpuStats aggregated{};
  // 数据源 1：RAHI-2 占用账本 + 存活句柄（MEM-R07 唯一口径）
  const VramPerClass occupancy = Resource_Occupancy_Snapshot(device);
  for (u32 i = 0; i < kMemoryClassCount; ++i) {
    aggregated.vramUsedBytes[i] = occupancy.bytes[i];
  }
  aggregated.liveHandles = Resource_LiveHandleCount(device);
  // 数据源 2：RAHI-3 timestamp 汇总（能力缺失 → 0 上游一致）
  aggregated.lastFrameGpuMs = FrameSync_Timestamp_Frame_Get(device);
  // 分桶累计（GAP-2 闭环【M6-ARB-20261201 方案 A】：本帧聚合值按帧聚合桶写入
  // 预分配桶表；name 级细分待 VK-3 RecordTimestamp nameHash 供给接缝开通后接入）
  if (aggregated.lastFrameGpuMs > 0.0) {
    BucketAccumulate(st, 0x46'52'41'4D'45ull /*"FRAME"*/, aggregated.lastFrameGpuMs);
  }
  // 数据源 3：RAHI-5 队列深度
  aggregated.uploadQueueDepth = Upload_QueueDepth(device);

  const u32 readIdx = st->readIndex.load(std::memory_order_relaxed);
  const u32 writeIdx = readIdx ^ 1u;
  st->buffers[writeIdx] = aggregated; // 写侧缓冲聚合（单写者：CAS 令牌保证）
  st->readIndex.store(writeIdx, std::memory_order_release);

  FrameSync_ClearDirty(device); // 置备完成（FSY-2 顺序契约的下游确认）
  st->provisioning.store(false, std::memory_order_release);

  ReportToProfiler(aggregated); // 上报随置备节拍（STS-1 open：内联拉取口径）
}

// =============================================================================
// QueryGpuStats（[Any]；O(1) 无锁快照读；数据源缺失 → 保守 0 + DEBUG 告警）
// =============================================================================
GpuStats QueryGpuStats(RhiDevice* device) {
  if (device == nullptr) {
    KASSERT(false, "QueryGpuStats 空指针");
    return GpuStats{};
  }
  StatsState* st = State(device);
  if (st == nullptr) {
#ifndef NDEBUG
    core::Log(core::LogLevel::Warn, "rahi.stats", "数据源失效（Stats 未装配）→ 保守 0 值");
#endif
    return GpuStats{};
  }
  Stats_ProvisionIfDirty(device); // 拉取口径置备（Dirty 时；[Any] 触发，CAS 防重入）
  return st->buffers[st->readIndex.load(std::memory_order_acquire)];
}

// =============================================================================
// Profiler 上报面（v1-evolving；模块级 →Profiler 显式边唯一出口）
// =============================================================================
void Stats_ProfilerHook_Register(GpuStatsReportFn fn) {
  // 单进程全局登记（Profiler 单实例模块；重复登记 DEBUG 断言 + 覆盖拒绝）
  GpuStatsReportFn expected = nullptr;
  if (fn == nullptr || !HookSlot().compare_exchange_strong(expected, fn)) {
    KASSERT(fn == nullptr, "Stats_ProfilerHook 重复登记（覆盖拒绝）");
  }
}

[[maybe_unused]] const bool kStatsHookRegistered =
    LeafHook_Register(LeafStage::Stats, &Stats_Init, &Stats_Teardown);

} // namespace engine::rahi
