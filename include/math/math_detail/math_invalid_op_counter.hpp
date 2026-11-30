// =============================================================================
// Math 叶子：numeric 私有设施 —— MathInvalidOpCounter（模块内零依赖异常计数设施）
// 详设路径：docs/math/numeric_detailed_design.md §2.3/§3/§5/§6（v1.0，冻结落卷批次 2026-11-29）
// 决议锚点：M-ARB-5 方案 A（模块内零依赖设施；方案 B=Math→Core 受控边永久否决，
//           归档 docs/arbitration_records/M-ARB-5.md；split_L1 §1 第 5 条 / §5 统一禁令）。
// 私有面边界：本头位于 math_detail/，不进公共 API 面——
//   仅模块内叶子（vec：Normalize 零向量 / mat：奇异求逆）的 DEBUG 失败路径可 include；
//   打点/面板层消费方必须且只能经公共查询门面 numeric.hpp::MathInvalidOpQuery()（详设 §2.3 合规项）。
// 依赖：零模块内依赖；外部仅标准库 <atomic>/<cstdint>；零引擎 include（含 Core）、零平台 OS 宏（DEP-R03）。
// 线程：写入 = thread_local 槽位认领 + 静态存储期计数块无竞争递增（线程退出后计数仍可聚合读取，
//       详设 §8 并发行）；查询 = 遍历注册链 atomic 聚合（详设 §3 全局可变状态唯一例外）。
// 开销：DEBUG 写入 O(1) thread_local；RELEASE 零开销（详设 §6 计数设施开销行）。
// =============================================================================

#pragma once

#include <atomic>
#include <cstdint>

namespace engine::math::detail {

// 异常类别（详设 §2.3 私有设施面）；unscoped enum，取值即计数块槽位下标
enum InvalidOpKind { NormalizeZero, SingularInverse };

// ---- 计数块与注册链（静态存储期，无堆分配；详设 §3/§8 并发行）----------------
// 计数槽使用 relaxed 原子量：单线程内无竞争递增；查询期跨线程读取无数据竞争
// （"查询期 atomic 聚合"，详设 §3/§2.3）。u64 溢出按 IEEE 语义回绕 wrap（详设 §5）。
struct MathInvalidOpCounterBlock {
  std::atomic<std::uint64_t> counts[2]{0, 0};
  MathInvalidOpCounterBlock* next = nullptr; // 注册链侵入式前向指针（指向静态存储，非堆）
};

// 固定槽位注册表：块内存位于静态存储期，永不回收——线程退出后计数块仍有效，
// 聚合查询可继续读取（详设 §8 并发行："多线程并发 Inc 后经公共查询门面聚合查询计数准确"）。
// 容量上限 256 块 * 24B ≈ 6KB 静态存储；诊断用途，超过上限进入退化语义（见 ThreadCounterBlock）。
inline constexpr unsigned kMaxCounterBlocks = 256;
inline MathInvalidOpCounterBlock g_blocks[kMaxCounterBlocks]; // NSDMI 保证零初值
inline std::atomic<unsigned> g_blockTop{0};                   // 槽位认领游标（单调递增）

// 全部线程计数块的单链表头（原子 CAS 头插，注册无锁；全局可变状态唯一例外，详设 §3）
inline std::atomic<MathInvalidOpCounterBlock*> g_counterChainHead{nullptr};

inline void RegisterThreadCounterBlock(MathInvalidOpCounterBlock& block) noexcept {
  // CAS 头插：并发注册是常态路径（多线程同时首次打点），单次 load+store 会丢节点，
  // 必须循环重试保证每个新鲜槽位恰好入链一次。
  MathInvalidOpCounterBlock* head = g_counterChainHead.load(std::memory_order_relaxed);
  do {
    block.next = head;
  } while (!g_counterChainHead.compare_exchange_weak(head, &block,
                                                     std::memory_order_release,
                                                     std::memory_order_relaxed));
}

inline MathInvalidOpCounterBlock& ThreadCounterBlock() noexcept {
  // 每线程经 thread_local 游标认领一个固定槽位（惰性，首次打点时执行）；
  // 块本体在静态存储 g_blocks 中，线程退出后不回收，计数仍可聚合读取（详设 §8 并发行）。
  // 退化语义（诊断登记）：槽位耗尽（>256 线程）后全部钳制复用末槽 g_blocks[255]，
  // 计数合并（atomic 累加，无数据竞争但失去线程隔离）；末槽由认领 slot==255 的线程
  // 正常入链一次，溢出线程仅复用、不再头插（避免自环）。仅诊断用途，不影响数值正确性契约。
  thread_local const unsigned slot = g_blockTop.fetch_add(1, std::memory_order_relaxed);
  const unsigned use = slot < kMaxCounterBlocks ? slot : kMaxCounterBlocks - 1;
  if (slot < kMaxCounterBlocks) {
    RegisterThreadCounterBlock(g_blocks[use]); // 仅新鲜槽位入链，恰好一次
  }
  return g_blocks[use];
}

// ---- 私有设施：DEBUG 失败路径打点（消费方 = vec/mat 叶子）----------------------
inline void MathInvalidOpInc(InvalidOpKind kind) noexcept {
#if !defined(NDEBUG) // DEBUG 构建生效；RELEASE 编译为空 = 零开销（详设 §6；DEBUG 判定用标准 NDEBUG，非平台 OS 宏）
  ThreadCounterBlock().counts[kind].fetch_add(1, std::memory_order_relaxed);
#else
  (void)kind;
#endif
}

// ---- 查询门面内部聚合实现（详设 §2.3：退化为门面内部实现，不对外单独暴露）------
// 仅由公共门面 numeric.hpp::MathInvalidOpQuery() 调用；返回指定类别全线程计数总和。
inline std::uint64_t MathInvalidOpQueryAggregated(InvalidOpKind kind) noexcept {
  std::uint64_t sum = 0;
  for (MathInvalidOpCounterBlock* b = g_counterChainHead.load(std::memory_order_acquire);
       b != nullptr; b = b->next) {
    sum += b->counts[kind].load(std::memory_order_relaxed);
  }
  return sum;
}

} // namespace engine::math::detail
