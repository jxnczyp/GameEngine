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

// ---- 持独占权入空闲链（共享内部原语；Treiber push，release/acquire 配对）-----
// 前置：调用方对该节点持独占权——或刚经 AllocNode 弹出（回滚路径），或已成功
// CAS 声明回收（清扫路径胜方）——即全系统无任何他方并发触及本节点 free_next。
// 头 CAS（acq_rel）发布链结构；出链者 AllocNode 以 acquire 读头获取护栏。
// 注意：此原语不做任何状态/代际副作用，双调用方语义各自由外层函数保证。
void PushFreeExclusive(u32 idx) noexcept {
  JobSystem& sys = Sys();
  Node& n = sys.nodes[idx];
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

// 并发清扫回收（唯一入口 = SweepCompleted，可能多线程并发命中同一节点）：
// 声明制——以「CAS 终态→StFree 成功」为回收的唯一胜者证明。
// 缺陷注记（详设 §6 回收协议收敛；高并发 Submit 用例形态 A/B/C 根因）：旧实现
// 把「入参非终态」统一穿透到入链，而 CAS 败方经 compare_exchange_strong 回写
// 恰得 st==StFree ⇒ 败方/后来者跳过 CAS 后仍无条件 generation++ 并再次入链
// ——两个并发 SweepCompleted 调用方对同一 Done 节点各推一次（高频 Submit→池
// 耗尽→kEnqueueMaxSweeps 轮重试下并发清扫密集，8 线程 x2000 缩减口径必现）。
// 双推后果链：(a) 两个 AllocNode 别名同一 idx ⇒ 两个 Submit 共写一节点（fn
// 覆写、StPending 双发布、双队列条目）⇒ 一个任务 fn 被另一覆盖 = 执行丢失而
// 其句柄仍见终态/Done ⇒ WaitUntilHandle 假绿 Ok（观测计数 ≈ 真值/线程数）；
// (b) fn 覆写发生于回调执行中 ⇒ bad_function_call ⇒ std::terminate（SIGABRT）；
// (c) 双推并发写 free_next + 基于 stale head 的 PackFree ⇒ 空闲链丢节点/成环/
// 脏 idx（SIGSEGV）。修复（声明制论证）：非终态入参（StFree=他方已声明 /
// Pending/Running=不可回收）与 CAS 失败一律直接返回，禁止再触 generation/free
// 链；仅唯一胜者继续。胜者独占后代际先递增（MEM-R04：使在飞句柄失效）——
// 节点尚不在空闲链，无并发访问者；relaxed 足够：生命周期护栏经随后的
// free_head CAS（release/acquire）建立，代际仅作句柄比对值；StFree 已于声明
// CAS（release）发布，出链者经 free_head acquire 可见。
void ReleaseNode(u32 idx) noexcept {
  JobSystem& sys = Sys();
  Node& n = sys.nodes[idx];
  u32 st = n.state.load(std::memory_order_acquire);
  if (!IsFinalState(st)) {
    return; // StFree = 他方清扫已声明回收；Pending/Running = 不可回收
  }
  if (!n.state.compare_exchange_strong(st, StFree, std::memory_order_acq_rel,
                                       std::memory_order_acquire)) {
    return; // CAS 败方：他方已声明，禁止再触 generation/free 链（防双推）
  }
  n.generation.fetch_add(1, std::memory_order_relaxed);
  PushFreeExclusive(idx); // 胜者独占，无并发入链竞争
}

// 独占回滚（唯一入口 = SubmitInternal 依赖反向边溢出回滚，jobs_api.cpp）：
// 与清扫回收语义分立（结构性根源注记：旧实现以同一函数承载两条互斥语义——
// 声明制 vs 无条件入链，回滚路径绕开声明守卫即污染声明不变量）。前置：节点
// 刚由本线程 AllocNode 自空闲链弹出、StFree 未发布（state.store(StPending)
// 在回滚点之后）、句柄从未发出，RollbackDepEdges 已同步摘除本提交登记的反向
// 边 ⇒ 本线程独占，无任何并发访问者，无条件入链安全。
// 代际不递增（MEM-R04 口径论证）：MEM-R04 的目的是回池时递增使在飞句柄失效、
// 阻断旧句柄对新占用者的别名。本路径 (a) 本次分配从未发布句柄 ⇒ 当前代际下
// 无任何在飞句柄可失效；(b) 历史上以此 idx 发布过的句柄必然记录更旧的代际，
// 且「已发布（generation==G 句柄在手）」的分配不会走到本回滚路径 ⇒ 节点回到
// 空闲链时代际保持 G，旧 G 句柄依旧失配 ⇒ 下一次 AllocNode 复用后若发布句柄，
// 必先经清扫路径胜方递增或经本路径（仍不发布），同代双活句柄不可能成立。
// 递增在此为正确性空操作，故不递增（保持原语无隐藏副作用）。
void ReleaseUnpublishedNode(u32 idx) noexcept {
  PushFreeExclusive(idx); // 独占，无并发入链竞争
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
