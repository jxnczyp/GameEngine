// =============================================================================
// Core/jobs 叶子：调度核心（单例/线程本地/空闲链）——internal 面，
// 公共契约见 include/core/jobs.hpp。详设锚点 v1.2 §3/§4.2/§6/§9。
// 规则锚点：MEM-R01（禁 new/delete 直呼）/ MEM-R05 运行时零分配 / THR-R03 有界。
// 实现口径（§9 叶内取定）：JB-1→B 变体（worker MPSC 入站 + 本地 SPSC）；
// JB-3→A（共享 worker 集，双队列分立）；JB-5→A（节点内原子依赖计数）；
// JB-2/JB-4→A（忙等 64µs / watchdog 10s 固定）。
// =============================================================================

#include "jobs_internal.hpp"

namespace engine::core {
namespace detail {

// 单例（internal；资源显式回收于 JobShutdown 证明完成后，见 jobs_api.cpp）。
JobSystem& Sys() noexcept {
  static JobSystem s;
  return s;
}

thread_local bool t_is_worker = false;

// 每 worker 本地就绪队列（chan SPSC；生产者=消费者同线程——chan §2 单线程绑定
// 语义天然满足；容量不变量 kQueueCap > kMaxNodes ⇒ TryPush 恒有空位）。
SPSCQueue<u32>& LocalReady() noexcept {
  thread_local SPSCQueue<u32> ready(kQueueCap);
  return ready;
}

// 线程本地 Arena 存储（命名空间作用域 thread_local——TeardownThreadArena 需
// 复位 tried 标志，故不入函数局部 static）。
thread_local std::optional<FrameArena> t_arena;
thread_local bool t_arena_tried = false;

// 每 worker 线程本地 FrameArena（memory 叶，惰性创建 + 每 Job Reset——MEM-R02；
// §4.1「每 worker 领取线程本地 FrameArena」落位）。
std::optional<FrameArena>& ThreadArena() noexcept {
  if (!t_arena_tried) {
    t_arena_tried = true;
    t_arena.emplace(); // 构造线程 = 绑定线程（memory §3.4 单线程约束）
    if (!t_arena->Init(kArenaBytes)) {
      t_arena.reset(); // 分配失败降级为无 Arena（§5 降级；回调不依赖 Arena 存在）
    }
  }
  return t_arena;
}

// 关停期回收当前线程本地 Arena（JobShutdown 清理段调用；复位 tried 标志，
// 下次 JobInit 后同线程可重新惰性领取）。
void TeardownThreadArena() noexcept {
  if (t_arena) {
    t_arena->Shutdown(); // 前后两端显式（memory §2）；释放基础块 + 溢出项
    t_arena.reset();
  }
  t_arena_tried = false;
}

bool IsInWorkerOrInlineLocal() noexcept {
  return t_is_worker || Sys().thread_count.load(std::memory_order_acquire) == 0;
}

// ---- 空闲链（Treiber 栈，u64 打 tag 头；O(1) 摊还，MEM-R05 运行时零分配）-----
// 头 = {tag:32, index:32}，每次 CAS 成功 tag 递增 ⇒ 无 ABA；tag 回绕需 2^32 次
// 复用，规模不可达（HandleTable 代际回绕同口径注记）。
u32 AllocNode() noexcept {
  JobSystem& sys = Sys();
  u64 head = sys.free_head_raw.load(std::memory_order_acquire);
  for (;;) {
    const u32 idx = FreeIndexOf(head);
    if (idx == kFreeNone) {
      return kFreeNone;
    }
    const u64 desired = PackFree(FreeTagOf(head) + 1, sys.nodes[idx].free_next);
    if (sys.free_head_raw.compare_exchange_weak(head, desired,
                                                std::memory_order_acq_rel,
                                                std::memory_order_acquire)) {
      return idx;
    }
  }
}

// 回池（并发清扫安全）：
// 1) 终结态入参：CAS 声明 终结态→StFree（仅一方成功 ⇒ 并发 SweepCompleted 防双推）；
// 2) StFree 入参（Submit 回滚路径）：节点刚由本线程自空闲链弹出，独占无竞争。
// 代际先递增（MEM-R04：使在飞句柄失效）——节点尚不在空闲链，无并发访问者；
// relaxed 足够：生命周期护栏经随后的 free_head CAS（release/acquire）建立，
// 代际仅作句柄比对值；状态以 StFree 于声明时（release）发布，出链者经
// free_head acquire 可见。
void ReleaseNode(u32 idx) noexcept {
  JobSystem& sys = Sys();
  Node& n = sys.nodes[idx];
  u32 st = n.state.load(std::memory_order_acquire);
  if (IsFinalState(st)) {
    if (!n.state.compare_exchange_strong(st, StFree, std::memory_order_acq_rel,
                                         std::memory_order_acquire)) {
      return; // 他方清扫已回收（幂等守卫）
    }
  }
  n.generation.fetch_add(1, std::memory_order_relaxed);
  u64 head = sys.free_head_raw.load(std::memory_order_acquire);
  for (;;) {
    n.free_next = FreeIndexOf(head);
    const u64 desired = PackFree(FreeTagOf(head) + 1, idx);
    if (sys.free_head_raw.compare_exchange_weak(head, desired,
                                                std::memory_order_acq_rel,
                                                std::memory_order_acquire)) {
      return;
    }
  }
}

// 节点池耗尽时的一次有界清扫（O(节点数)，摊还进 Submit——§6）：回收无等待者、
// 无回调租约的终结态节点。有界、无分配；并发清扫由 ReleaseNode 内 CAS 声明
// 互斥；run_lease 计数 ==0 排除 force-cancel（Running 被标 Cancelled）后回调
// 收尾仍触及节点字段的窗口（收尾方 release 减回 ⇒ fn 置空等写对 acquire 读
// 全可见；计数 >0 即有执行者持有，并发执行者的失败减回不影响胜方——见
// jobs_api.cpp RunOne 租约协议）。
void SweepCompleted() noexcept {
  JobSystem& sys = Sys();
  for (u32 i = 0; i < kMaxNodes; ++i) {
    Node& n = sys.nodes[i];
    if (IsFinalState(n.state.load(std::memory_order_acquire)) &&
        n.waiters.load(std::memory_order_acquire) == 0 &&
        n.run_lease.load(std::memory_order_acquire) == 0) {
      ReleaseNode(i);
    }
  }
}

} // namespace detail
} // namespace engine::core
