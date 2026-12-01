// =============================================================================
// Core/jobs 叶子：公共 API / JobContext / worker 主循环 / watchdog / 关停序列
// 公共契约 = include/core/jobs.hpp；详设锚点 v1.2：
//   §2 对外 API（Submit/Wait/WaitAll/WorkerCount/IsInWorkerThread/JobContext；
//              THR-R08 Wait timeout_ms 必填无默认值）；
//   §4.1 启动（workerCount-1 线程 + 线程本地 Arena + watchdog）；
//   §4.3 watchdog 周期（10s 无进展强制打破，不进程级 panic）；
//   §4.4 关停两段序列（v1.2：detach 废止，第二段 join 失败 → ProcessTerminate(3)）；
//   §5 失败表 / §8 用例面。
// 规则锚点：THR-R06（worker 线程创建仅限 src/core/jobs/——本 TU 唯一落位）/
//           THR-R08（等待一律有界）/ JB-6（错误码通道，Job 边界无 try/catch 包
//           边界）/ C-ARB-1（无完成回调——结果传递一律经依赖句柄链）。
// 日志级别偏差登记：详设两处「Fatal 日志」（§4.3/§4.4）以 LogLevel::Error +
// 「[FATAL]」前缀承载——base_types LogWrite(Fatal) = 终止进程，与 §4.3
// 「不进程级 panic」冲突（§4.4 处进程终止由 ProcessTerminate(3) 显式执行）。
// =============================================================================

#include "jobs_internal.hpp"

#include <chrono>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <utility>

namespace engine::core {

namespace {

// ---- internal 占位错误码（JobInit 失败路径；memory kErrorMemoryInfra=0x0014
//      先例同构——正式登记走父详设 §2.2 guardian 闸门，非新段私设）--------------
constexpr ErrorCode kErrorJobsInfra = 0x0015u;

// 终结态 → Wait 返回码映射（§2 错误码/§5：Done=Ok / Cancelled / Failed→InternalFatal）。
ErrorCode MapFinalState(u32 st) noexcept {
  switch (st) {
    case detail::StDone:
      return kErrorOk;
    case detail::StCancelled:
      return kJobsErrorCancelled;
    case detail::StFailed:
      return kJobsErrorInternalFatal;
    default:
      return kErrorOk;
  }
}

// 排空当前线程本地就绪队列（inline 模式完成链内联推进 + fork/join 连续性；
// 迭代式消化，禁递归增长——回调内嵌套提交入队后由本循环继续）。
void DrainLocal() noexcept {
  u32 payload = 0;
  while (detail::LocalReady().TryPop(payload)) {
    detail::ProcessOneEntry(payload);
  }
}

// Submit 回滚：摘除本节点已登记的反向依赖边（反向边溢出路径，§3 登记协议；
// 节点尚未发布，无并发终结者；依赖节点可能已终结/回收——按代际幂等摘除）。
void RollbackDepEdges(detail::JobSystem& sys, u32 idx, const JobDesc& desc) noexcept {
  for (const JobHandle dep : desc.deps) {
    if (!dep.IsValid() || dep.index >= detail::kMaxNodes) {
      continue;
    }
    detail::Node& d = sys.nodes[dep.index];
    std::lock_guard<std::mutex> lock(d.edge_mutex);
    // edge_mutex 临界区内（与 ReleaseNode 代际递增的并发读——原子消竞争；
    // 锁内读 relaxed 即可，代际仅作比对值）
    if (d.generation.load(std::memory_order_relaxed) != dep.generation) {
      continue; // 已回收复用 → 边随终结快照消费，无需摘除
    }
    const u32 cnt = d.dependents_count.load(std::memory_order_relaxed);
    for (u32 k = 0; k < cnt; ++k) {
      if (d.dependent_next[k] == idx) {
        d.dependent_next[k] = d.dependent_next[cnt - 1]; // swap-remove
        d.dependents_count.store(cnt - 1, std::memory_order_relaxed);
        break;
      }
    }
  }
}

// watchdog 强制打破（§4.3）：Cancel 携带等待者的节点（Pending/Running 皆可）——
// 等待者经 Wait 收 Cancelled 解阻（真依赖环必然存在 Wait 等待者；无等待者的
// 长任务不受扰）。回调租约保证 Running 被标 Cancelled 后清扫不与回调收尾竞态。
// 返回是否发生了打破。
bool ForceBreakWaiters() noexcept {
  detail::JobSystem& sys = detail::Sys();
  bool broke = false;
  for (u32 i = 0; i < detail::kMaxNodes; ++i) {
    detail::Node& n = sys.nodes[i];
    const u32 st = n.state.load(std::memory_order_acquire);
    if ((st == detail::StPending || st == detail::StRunning) &&
        n.waiters.load(std::memory_order_acquire) != 0) {
      detail::FinalizeNode(i, detail::StCancelled);
      broke = true;
    }
  }
  return broke;
}

// Wait 内核：共享绝对截止时间版（WaitAll 复用；忙等 64µs 后转节点 cv 阻塞，
// 1ms 有界轮询兜丢失唤醒——终结持 edge_mutex 存状态 ⇒ 首醒即见终态）。
ErrorCode WaitUntilHandle(JobHandle handle, double deadline) noexcept {
  detail::JobSystem& sys = detail::Sys();
  // 句柄失效/越界/未初始化 → 已完成语义（详设 §2 Wait 注记）
  if (!handle.IsValid() || handle.index >= detail::kMaxNodes ||
      !sys.initialized.load(std::memory_order_acquire)) {
    return kErrorOk;
  }
  detail::Node& n = sys.nodes[handle.index];
  const double start = NowSeconds();
  for (;;) {
    // acquire 配对 ReleaseNode 声明期的 release（终态交换）——终结可见 ⇒ 代际
    // 递增亦可见；失配 = 已回收复用，原任务已终结。
    if (n.generation.load(std::memory_order_acquire) != handle.generation) {
      return kErrorOk; // 节点已回收复用 = 原任务已终结
    }
    const u32 st = n.state.load(std::memory_order_acquire);
    if (detail::IsFinalState(st)) {
      return MapFinalState(st);
    }
    const double now = NowSeconds();
    if (now >= deadline) {
      return kJobsErrorTimeout; // 超时：Job 继续运行不取消（§5）
    }
    if (detail::IsInWorkerOrInlineLocal()) {
      DrainLocal(); // 等待内协助推进（inline 完成链 + fork/join 连续性）
    }
    if (now - start < detail::kWaitSpinSeconds) {
      std::this_thread::yield(); // 忙等上限 64µs（§6/JB-2 A）
      continue;
    }
    // ---- 阻塞段（waiters 计数保护清扫互斥；DEBUG 嵌套 Wait 死锁断言 §5）----
    n.waiters.fetch_add(1, std::memory_order_acq_rel);
#ifndef NDEBUG
    const bool worker_waiter = detail::t_is_worker;
    if (worker_waiter) {
      sys.waiting_workers.fetch_add(1, std::memory_order_acq_rel);
    }
    // 全部 worker 阻塞于嵌套 Wait + 就绪队列空 + 在飞 > 0 = 死锁嫌疑（违规断言）
    KASSERT(!(sys.thread_count.load(std::memory_order_acquire) > 0 &&
              sys.waiting_workers.load(std::memory_order_acquire) ==
                  sys.thread_count.load(std::memory_order_acquire) &&
              sys.scheduled.load(std::memory_order_acquire) == 0 &&
              sys.active_count.load(std::memory_order_acquire) > 0),
            "jobs: 全部 worker 阻塞于嵌套 Wait 且就绪队列为空——回调内阻塞等待"
            "未提交依赖（违规断言，§5；RELEASE 由 watchdog 兜底）");
#endif
    {
      std::unique_lock<std::mutex> lock(n.edge_mutex);
      if (n.generation.load(std::memory_order_relaxed) == handle.generation &&
          !detail::IsFinalState(n.state.load(std::memory_order_acquire))) {
        n.wait_cv.wait_for(lock, std::chrono::milliseconds(1)); // 有界轮询
      }
    }
#ifndef NDEBUG
    if (worker_waiter) {
      sys.waiting_workers.fetch_sub(1, std::memory_order_acq_rel);
    }
#endif
    n.waiters.fetch_sub(1, std::memory_order_acq_rel);
  }
}

} // namespace

// ---- internal 装配面：JobContext 构造/成员访问（公开面见 include/core/jobs.hpp）--
class JobSystemAccessor {
public:
  static JobContext Make(void* sys, u32 node_index) noexcept {
    return JobContext(sys, node_index);
  }
  static void* SysOf(const JobContext& ctx) noexcept { return ctx.sys_; }
  static u32 IndexOf(const JobContext& ctx) noexcept { return ctx.node_index_; }
};

// ---- §2 JobContext（仅回调期间有效，返回即失效——§3 生命周期）------------------

JobContext::JobContext(void* sys, u32 node_index) noexcept
    : sys_(sys), node_index_(node_index) {}

// [回调线程内] 子任务 fork/join 提交；深度超 64 返回 Null 句柄（DEBUG 断言，§5）。
JobHandle JobContext::Sub(const JobDesc& desc) {
  if (sys_ == nullptr) {
    KASSERT(false, "JobContext 于回调期外使用（返回即失效，详设 §3 生命周期）");
    return JobHandle::Null();
  }
  detail::JobSystem& sys = *static_cast<detail::JobSystem*>(sys_);
  const detail::Node& n = sys.nodes[node_index_];
  if (n.depth + 1 > detail::kMaxForkDepth) {
    KASSERT(false, "fork 深度超上限 {}（详设 §2/§5；调用方拆分任务）",
            detail::kMaxForkDepth);
    return JobHandle::Null();
  }
  return detail::SubmitInternal(desc, n.depth + 1);
}

// [回调线程内] 取消标志查询：watchdog 强制打破 / 关停取消广播 / 节点级取消。
bool JobContext::ShouldCancel() const {
  if (sys_ == nullptr) {
    return true; // 失效上下文 = 违规使用，按取消语义 fail-closed
  }
  const detail::JobSystem& sys = *static_cast<const detail::JobSystem*>(sys_);
  const detail::Node& n = sys.nodes[node_index_];
  return n.cancel_flag.load(std::memory_order_relaxed) ||
         sys.global_cancel.load(std::memory_order_acquire);
}

namespace detail {

// JB-6 已放行口径：Job 内失败错误码通道载体（非完成回调，C-ARB-1 不受影响）——
// 失败标志位落 JobHandle 状态 → RunOne 终结 StFailed → Wait 返回 InternalFatal。
void JobSetFailed(JobContext& ctx, ErrorCode code) noexcept {
  void* sys_ptr = JobSystemAccessor::SysOf(ctx);
  if (sys_ptr == nullptr) {
    return;
  }
  JobSystem& sys = *static_cast<JobSystem*>(sys_ptr);
  Node& n = sys.nodes[JobSystemAccessor::IndexOf(ctx)];
  if (!n.failed) { // 首败生效（fail-first 语义）
    n.failed = true;
    n.fail_code = code;
  }
}

// ---- SubmitInternal（Submit/JobContext::Sub 共享内核；§3 登记协议）-------------
// 时序：分配节点 → 填充（未发布期独占）→ 持依赖节点 edge_mutex 登记反向边
//（与终结快照同锁 ⇒ 无丢失边）→ 发布前可调度判定（dep_count 终值，单源调度）
// → release 发布 StPending → 发布后复核级联取消（终结快照先于发布完成时
// CAS 失败的补漏）→ 判定为真即调度 / 否则由末位依赖递减方唯一调度。
JobHandle SubmitInternal(const JobDesc& desc, u32 depth) noexcept {
  JobSystem& sys = Sys();
  if (!sys.initialized.load(std::memory_order_acquire)) {
    Log(LogLevel::Warn, "core.jobs", "Submit 于未初始化态被拒（Null 句柄）");
    return JobHandle::Null();
  }
  if (sys.shutdown_flag.load(std::memory_order_acquire)) {
    Log(LogLevel::Warn, "core.jobs", "Submit 于关停中被拒（Null 句柄，详设 §5）");
    return JobHandle::Null(); // 提交时关停中：Null + Warn（§5）
  }
  if (depth > kMaxForkDepth) {
    KASSERT(false, "fork 深度 {} 超上限 {}（详设 §2/§5）", depth, kMaxForkDepth);
    return JobHandle::Null();
  }
  u32 idx = AllocNode();
  if (idx == kFreeNone) {
    // 节点池耗尽：有界协同清扫重试（O(节点数)/趟摊还进 Submit，§6）。首次清扫
    // 可能恰逢 worker 唤醒时延窗口（空闲等待有界 1ms——cv 谓词仅 exit_flag，入队
    // 通知不提前唤醒）：在飞任务已被 worker 批量终结但 Done 节点尚未回池（回池
    // 唯经 SweepCompleted），单次清扫即放弃会产生伪「耗尽」。退避重试让出 CPU
    // 并给予消费方推进窗口（微睡眠覆盖 1ms 唤醒周期）；真耗尽（在飞节点均不可
    // 回收）仍按 §5 Null + Warn，有界（轮询一律有界，平台事实）。
    for (u32 attempt = 0; attempt < kEnqueueMaxSweeps && idx == kFreeNone; ++attempt) {
      SweepCompleted();
      idx = AllocNode();
      if (idx == kFreeNone) {
        std::this_thread::yield(); // 让出 CPU 予 worker 消费在飞任务
        if ((attempt & 7u) == 7u) { // 每 8 趟追加微睡眠：覆盖 1ms cv 唤醒周期
          std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
      }
    }
    if (idx == kFreeNone) {
      Log(LogLevel::Warn, "core.jobs", "Submit: 节点池耗尽（{} 节点），返回 Null 句柄",
          kMaxNodes);
      return JobHandle::Null();
    }
  }
  Node& n = sys.nodes[idx];
  n.depth = depth;
  n.queue = desc.queue;
  n.tag = desc.tag; // 仅诊断，不持久化（§3/§7）
  n.fn = desc.fn;
  n.failed = false;
  n.fail_code = 0;
  n.cancel_flag.store(false, std::memory_order_relaxed);
  n.waiters.store(0, std::memory_order_relaxed);
  n.dependents_count.store(0, std::memory_order_relaxed);
  n.dep_count.store(0, std::memory_order_relaxed);

  // ---- 依赖登记（deps span 仅调用期有效 → 值语义拷贝为反向边，§3）----
  bool dep_cancelled = false;
  bool dep_overflow = false;
  for (const JobHandle dep : desc.deps) {
    if (!dep.IsValid() || dep.index >= kMaxNodes) {
      continue; // 失效句柄依赖 = 已完成语义（Wait 同口径）
    }
    Node& d = sys.nodes[dep.index];
    u32 st = d.state.load(std::memory_order_acquire);
    if (st == StDone) {
      continue;
    }
    if (IsFinalState(st)) {
      dep_cancelled = true;
      continue;
    }
    // Pending/Running：持 edge_mutex 复核后登记（与终结快照同锁 ⇒ 无丢失边）
    std::lock_guard<std::mutex> lock(d.edge_mutex);
    st = d.state.load(std::memory_order_relaxed);
    if (d.generation.load(std::memory_order_relaxed) != dep.generation) {
      continue; // 已回收复用 → 已完成语义
    }
    if (st == StDone) {
      continue;
    }
    if (IsFinalState(st)) {
      dep_cancelled = true;
      continue;
    }
    if (d.dependents_count.load(std::memory_order_relaxed) >= kMaxDependents) {
      dep_overflow = true; // 反向边上界溢出 → 整体回滚（§3 登记协议）
      break;
    }
    const u32 slot = d.dependents_count.fetch_add(1, std::memory_order_relaxed);
    d.dependent_next[slot] = idx;
    n.dep_count.fetch_add(1, std::memory_order_relaxed);
  }
  if (dep_overflow) {
    RollbackDepEdges(sys, idx, desc);
    Log(LogLevel::Warn, "core.jobs",
        "Submit: 依赖反向边溢出（上限 {}），返回 Null 句柄", kMaxDependents);
    ReleaseUnpublishedNode(idx); // 未发布节点，本线程独占回池（代际不递增，
                                 // 论证见 jobs_core.cpp——声明制清扫路径分立）
    return JobHandle::Null();
  }

  // ---- 可调度判定（发布前同线程程序序读）：依赖登记已完成 ⇒ dep_count 即终值。
  // 单源调度收敛——0 ⇒ 发布方调度；非 0 ⇒ 由末位依赖递减方（FinalizeNode 完成
  // 路径，jobs_sched.cpp）唯一调度。旧「发布后复核 dep_count==0」与递减方存在
  // 第三时序：末位递减落在「发布」与「复核读」之间 ⇒ 双方各调度一次 ⇒ 同代
  // 重复队列条目 ⇒ 同索引并发 RunOne 执行者（租约覆写/fn 中途覆写竞态来源）。
  // 时序全覆盖论证：递减全部先于本读 ⇒ 末位递减方彼时见 StFree（未发布）跳过，
  //   本读见 0 ⇒ 发布方调度；递减后于本读 ⇒ 本读非 0 不调度，递减方见已发布
  //   ⇒ 调度——恰一方。
  const bool schedule_now = (n.dep_count.load(std::memory_order_relaxed) == 0);

  // ---- 发布（release）：此后依赖终结/级联方可作用于本节点 ----
  n.state.store(StPending, std::memory_order_release);
  sys.active_count.fetch_add(1, std::memory_order_acq_rel);
  const JobHandle handle{idx, n.generation.load(std::memory_order_relaxed)};
  if (dep_cancelled) {
    FinalizeNode(idx, StCancelled); // 级联：已取消依赖 ⇒ 本任务取消（§4.2/§5）
    return handle;
  }
  // 发布后复核：终结快照先于发布完成时，级联 CAS（期望 StPending）落空的补漏——
  // 已取消/失败依赖不产生依赖计数递减，不复核则节点滞留 Pending（watchdog 前置兜底）。
  for (const JobHandle dep : desc.deps) {
    if (!dep.IsValid() || dep.index >= kMaxNodes) {
      continue;
    }
    Node& d = sys.nodes[dep.index];
    const u32 st = d.state.load(std::memory_order_acquire);
    if (d.generation.load(std::memory_order_acquire) == dep.generation &&
        IsFinalState(st) && st != StDone) {
      FinalizeNode(idx, StCancelled);
      return handle;
    }
  }
  if (schedule_now) {
    ScheduleReady(idx); // 无依赖/依赖全部先期完成 ⇒ 立即可调度（§4.2）
  }
  return handle;
}

// ---- RunOne（回调执行；终态统一走 FinalizeNode，§3 状态位 = 错误码通道载体）----
// run_lease 租约（计数制）：先 fetch_add(1) 立据再 CAS(Pending→Running)——立据
// 先于转 Running ⇒ force-cancel 观测到 Running 时租约必可见；CAS 失败/依赖回退
// 路径对称 fetch_sub(1) 减回（失败方只销自己的 +1，胜方租约不被覆写——旧 bool
// 盲写下并发执行者（重复/陈旧调度条目来源）的失败清零曾致清扫于回调中途回收
// 节点、复用覆写 fn 于调用进行中：ASAN bad_function_call / SEGV READ 0x0 /
// free 非堆地址报告根因）。租约释放于 FinalizeNode 之后——清扫在计数 >0 期
// 不得回收节点（jobs_core.cpp SweepCompleted 条件）。
void RunOne(u32 idx) noexcept {
  JobSystem& sys = Sys();
  Node& n = sys.nodes[idx];
  n.run_lease.fetch_add(1, std::memory_order_acq_rel);
  u32 expect = StPending;
  if (!n.state.compare_exchange_strong(expect, StRunning, std::memory_order_acq_rel,
                                       std::memory_order_acquire)) {
    n.run_lease.fetch_sub(1, std::memory_order_release);
    return; // 陈旧条目/已取消——CAS 失败即弃
  }
  if (n.dep_count.load(std::memory_order_acquire) != 0) {
    // 陈旧条目守卫：节点已被复用且依赖未满足——禁早期执行破坏 fork/join 次序；
    // 回退 Pending（依赖终结的末位递减方仍会调度它，jobs_sched.cpp）。
    expect = StRunning;
    const bool reverted =
        n.state.compare_exchange_strong(expect, StPending, std::memory_order_release,
                                        std::memory_order_acquire);
    n.run_lease.fetch_sub(1, std::memory_order_release);
    (void)reverted; // 回退失败 = 终结路径已转换（Cancelled）——同样丢弃
    return;
  }
  if (auto& arena = ThreadArena()) {
    arena->Reset(); // 每 Job 复位（MEM-R02 禁跨 Job 持有 Arena 内存）
  }
  {
    JobContext ctx = JobSystemAccessor::Make(&sys, idx);
    // 纵深防御闸：RunOne 为 noexcept 边界——bad_function_call（空 fn 调用）
    // 穿出 = std::terminate（SIGABRT 观测签名之一）。健康协议下本判定恒真
    // （CAS 门唯一胜者 + 发布 release→acquire 序保证 fn 写可见 + 租约清扫
    // 互斥保证无并发覆写）；此为协议外污染路径下的最后闸门，零成本分支。
    if (n.fn) {
      n.fn(ctx); // JB-6 已放行：Job 边界无 try/catch 包边界（不抛不捕）
    }
  }
  const bool failed = n.failed;
  n.fn = nullptr; // 执行后置空防悬挂捕获（§3）
  FinalizeNode(idx, failed ? StFailed : StDone);
  n.run_lease.fetch_sub(1, std::memory_order_release); // 租约释放：清扫方可回收
}

// ---- ProcessOneEntry（队列载荷消化；载荷 = 节点下标，无标记位）------------------
void ProcessOneEntry(u32 payload) noexcept {
  Sys().scheduled.fetch_sub(1, std::memory_order_relaxed);
  RunOne(payload);
}

// ---- ForceCancelAll（§4.4 关停超时项处置）：取消信号广播 + 全量强制标记 --------
void ForceCancelAll() noexcept {
  JobSystem& sys = Sys();
  sys.global_cancel.store(true, std::memory_order_release); // 广播（标志非退出证明）
  for (u32 i = 0; i < kMaxNodes; ++i) {
    Node& n = sys.nodes[i];
    const u32 st = n.state.load(std::memory_order_acquire);
    if (st == StPending || st == StRunning) {
      FinalizeNode(i, StCancelled); // 幂等：watchdog 预标记不重复记账
    }
  }
}

// ---- WorkerMain（worker 线程主体；THR-R06：仅 src/core/jobs/ 创建）--------------
// 选路优先级：本地 SPSC（fork/join 连续性 + 级联）→ Parallel 入站 → Background
// 入站（JB-3 A）；空闲时有界 cv 等待（1ms，平台事实：等待一律有界）。
void WorkerMain(u32 worker_index) noexcept {
  JobSystem& sys = Sys();
  t_is_worker = true;
  const u32 my = worker_index;
  (void)ThreadArena(); // §4.1：每 worker 领取线程本地 FrameArena（惰性创建）
  u32 idle_rounds = 0;  // 连续空闲轮数（有界忙等退避计数）
  for (;;) {
    if (sys.exit_flag.load(std::memory_order_acquire)) {
      break;
    }
    bool did = false;
    u32 payload = 0;
    while (LocalReady().TryPop(payload)) {
      ProcessOneEntry(payload);
      did = true;
    }
    if (sys.parallel_in[my]) {
      while (sys.parallel_in[my]->TryPop(payload)) { // Parallel 优先（JB-3 A）
        ProcessOneEntry(payload);
        did = true;
      }
    }
    if (sys.background_in[my]) {
      while (sys.background_in[my]->TryPop(payload)) { // Background 次级（JB-3 A）
        ProcessOneEntry(payload);
        did = true;
      }
    }
    if (did) {
      idle_rounds = 0;
      continue;
    }
    // ---- 空闲：有界忙等退避（消除突发期 cv 唤醒时延——下方 cv 谓词仅 exit_flag，
    // ScheduleReady 的入队通知无法提前唤醒，唤醒依赖 1ms 超时；突发提交期该时延
    // 足以让生产者掏空节点池并遭遇伪「耗尽」）。持续空闲仍转 1ms cv 有界等待
    // 让出 CPU（THR-R03 有界口径；64 轮 yield ≈ 64µs，同 kWaitSpinSeconds 先例）。
    ++idle_rounds;
    if (idle_rounds <= kWorkerIdleSpinRounds) {
      std::this_thread::yield();
      continue;
    }
    idle_rounds = 0;
    std::unique_lock<std::mutex> lock(sys.wake_mutex[my]);
    sys.wake_cv[my].wait_for(lock, std::chrono::milliseconds(1), [&] {
      return sys.exit_flag.load(std::memory_order_acquire);
    });
  }
  // 退出前排空（chan 销毁残留自检零残留；级联条目一并消化）
  u32 payload = 0;
  while (LocalReady().TryPop(payload)) {
    ProcessOneEntry(payload);
  }
  if (sys.parallel_in[my]) {
    while (sys.parallel_in[my]->TryPop(payload)) {
      ProcessOneEntry(payload);
    }
  }
  if (sys.background_in[my]) {
    while (sys.background_in[my]->TryPop(payload)) {
      ProcessOneEntry(payload);
    }
  }
  sys.exited_count.fetch_add(1, std::memory_order_acq_rel); // 退出计数（join 唯一证明）
}

// ---- WatchdogMain（§4.3：10s 无进展依赖环检测；platform::NowSeconds 计时）------
// 打破策略：仅 Cancel 携带等待者的节点（等待者解阻 ⇒ 恢复进展；无等待者的长任务
// 不受扰）。日志级别偏差见文件头注记。
void WatchdogMain() noexcept {
  JobSystem& sys = Sys();
  u64 watched = sys.progress.load(std::memory_order_relaxed);
  double stall = 0.0;
  while (!sys.watchdog_stop.load(std::memory_order_acquire)) {
    std::this_thread::sleep_for(std::chrono::duration<double>(kWatchdogPollSeconds));
    if (sys.watchdog_stop.load(std::memory_order_acquire)) {
      break;
    }
    const u64 p = sys.progress.load(std::memory_order_relaxed);
    if (p != watched) { // 有终结进展 ⇒ 无进展计时重置（§4.3）
      watched = p;
      stall = 0.0;
      continue;
    }
    if (sys.active_count.load(std::memory_order_acquire) == 0) {
      stall = 0.0;
      continue;
    }
    stall += kWatchdogPollSeconds;
    if (stall >= kWatchdogPeriod) {
      if (ForceBreakWaiters()) {
        Log(LogLevel::Error, "core.jobs",
            "[FATAL] watchdog: {:.0f}s 无进展（依赖环嫌疑）——强制打破等待，"
            "相关句柄标记 Cancelled（§4.3，不进程级 panic）",
            kWatchdogPeriod);
        DrainLocal(); // 级联终结在当前线程 worklist 内已同步完成；本地队列消化
      }
      stall = 0.0;
      watched = sys.progress.load(std::memory_order_relaxed);
    }
  }
  sys.watchdog_stopped.store(true, std::memory_order_release);
}

} // namespace detail

// ---- §4.1 启动原语（runtime Core::Init 编排调用）--------------------------------
// workerCount=1 → 0 额外 worker（§8 边界用例），任务经本地队列在 Submit/Wait
// 完成链上内联执行；重复 Init 拒绝（Err 占位码）；节点池分配失败 → Err。
Result<void> JobInit(u32 workerCount) {
  detail::JobSystem& sys = detail::Sys();
  bool expected = false;
  if (!sys.init_gate.compare_exchange_strong(expected, true, std::memory_order_acq_rel,
                                             std::memory_order_acquire)) {
    return Result<void>{kErrorJobsInfra}; // 重复 Init 拒绝（占位码，guardian 闸门待登记）
  }
  u32 count = workerCount;
  if (count < 1 || count > detail::kMaxWorkers) {
    KASSERT(false, "JobInit workerCount={} 越界，钳位 [1,{}]（详设 §8 边界）",
            workerCount, detail::kMaxWorkers);
    count = (count < 1) ? 1 : detail::kMaxWorkers;
  }
  const u32 threads = count - 1;
  // 节点池一次性分配（Tag=Temp 记账，§3；运行时零分配——MEM-R05/父 §6 ≤8MB）
  constexpr u64 kNodeAlign = (alignof(detail::Node) < 16) ? 16 : alignof(detail::Node);
  void* raw = MemAlloc(static_cast<u64>(detail::kMaxNodes) * sizeof(detail::Node),
                       kNodeAlign, MemTag::Temp);
  if (raw == nullptr) {
    sys.init_gate.store(false, std::memory_order_release);
    Log(LogLevel::Error, "core.jobs", "JobInit: 节点池分配失败（{} 节点）",
        detail::kMaxNodes);
    return Result<void>{kErrorJobsInfra};
  }
  sys.nodes = static_cast<detail::Node*>(raw);
  for (u32 i = 0; i < detail::kMaxNodes; ++i) {
    std::construct_at(&sys.nodes[i]);
    sys.nodes[i].free_next =
        (i + 1 < detail::kMaxNodes) ? i + 1 : detail::kFreeNone;
  }
  sys.free_head_raw.store(detail::PackFree(0, 0), std::memory_order_release);
  // 计数与标志复位（先于线程创建——worker 依赖 thread_count 选路）
  sys.worker_count.store(count, std::memory_order_relaxed);
  sys.thread_count.store(threads, std::memory_order_release);
  sys.active_count.store(0, std::memory_order_relaxed);
  sys.progress.store(0, std::memory_order_relaxed);
  sys.scheduled.store(0, std::memory_order_relaxed);
  sys.exited_count.store(0, std::memory_order_relaxed);
  sys.rr_cursor.store(0, std::memory_order_relaxed);
  sys.shutdown_flag.store(false, std::memory_order_relaxed);
  sys.global_cancel.store(false, std::memory_order_relaxed);
  sys.exit_flag.store(false, std::memory_order_relaxed);
  sys.watchdog_stop.store(false, std::memory_order_relaxed);
  sys.watchdog_stopped.store(false, std::memory_order_relaxed);
#ifndef NDEBUG
  sys.waiting_workers.store(0, std::memory_order_relaxed);
#endif
  // 队列组（chan MPSC 承载，§3/JB-1；TryPush 构造策略——满载走有界退避，§6 热点）
  for (u32 i = 0; i < threads; ++i) {
    sys.parallel_in[i].emplace(detail::kQueueCap, OverflowPolicy::TryPush);
    sys.background_in[i].emplace(detail::kQueueCap, OverflowPolicy::TryPush);
  }
  // worker 线程创建——THR-R06 白名单唯一落位 src/core/jobs/（§1.1）
  for (u32 i = 0; i < threads; ++i) {
    sys.workers[i] = std::thread([i] { detail::WorkerMain(i); });
  }
  // watchdog 线程（§4.1/§4.3；platform::NowSeconds 单调时钟计时）
  sys.watchdog = std::thread(detail::WatchdogMain);
  sys.initialized.store(true, std::memory_order_release); // 发布：Submit/Wait 可见
  return MakeOk();
}

// ---- §4.4 关停原语（v1.2：两段有界 join，detach 废止）---------------------------
// 第一段（5s 有界）→ 超时项强制标记 Cancelled + 取消广播 → watchdog 停机（有界）
// → 第二段（2s 有界）：exited_count 达标 = 退出唯一证明 → join → 返回 Ok；
// 失败 → Fatal 日志 → ProcessTerminate(3)（App §4.5；不返回——队列/节点池/线程
// 本地 Arena 全部交 OS 回收，永不销毁）。
Result<void> JobShutdown() {
  detail::JobSystem& sys = detail::Sys();
  if (!sys.initialized.load(std::memory_order_acquire)) {
    return MakeOk(); // 幂等：未初始化/已关停
  }
  sys.shutdown_flag.store(true, std::memory_order_release); // Submit 拒绝（§5）
  // ---- 第一段：等待全部活动 Job（有界 5s，§4.4）----
  const double p1_deadline = NowSeconds() + detail::kShutdownPhase1Seconds;
  while (sys.active_count.load(std::memory_order_acquire) != 0 &&
         NowSeconds() < p1_deadline) {
    DrainLocal();
    std::this_thread::sleep_for(std::chrono::milliseconds(1)); // 有界轮询
  }
  DrainLocal();
  // ---- 超时项强制标记 Cancelled + 取消信号广播（标志非退出证明，§4.4）----
  if (sys.active_count.load(std::memory_order_acquire) != 0) {
    detail::ForceCancelAll();
    DrainLocal();
  }
  // ---- watchdog 停机（有界；停机后无新增终结/级联推送源）----
  sys.watchdog_stop.store(true, std::memory_order_release);
  const double wd_deadline = NowSeconds() + detail::kShutdownPhase2Seconds;
  while (!sys.watchdog_stopped.load(std::memory_order_acquire) &&
         NowSeconds() < wd_deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  if (!sys.watchdog_stopped.load(std::memory_order_acquire)) {
    Log(LogLevel::Error, "core.jobs",
        "[FATAL] 关停：watchdog 未在第二段截止内退出——进程级终止兜底 "
        "ProcessTerminate(3)（§4.4 v1.2）");
    ProcessTerminate(3); // 不返回（平台原语，绕过退出钩子与析构）
  }
  sys.watchdog.join();
  // ---- 第二段：有界 join（2s）——全部 worker join 成功 = 退出唯一证明 ----
  sys.exit_flag.store(true, std::memory_order_release);
  const u32 threads = sys.thread_count.load(std::memory_order_acquire);
  for (u32 i = 0; i < threads; ++i) {
    std::lock_guard<std::mutex> lock(sys.wake_mutex[i]);
    sys.wake_cv[i].notify_all();
  }
  const double p2_deadline = NowSeconds() + detail::kShutdownPhase2Seconds;
  while (sys.exited_count.load(std::memory_order_acquire) < threads &&
         NowSeconds() < p2_deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  if (sys.exited_count.load(std::memory_order_acquire) < threads) {
    // v1.2 修订：detach 废止（detach 后线程仍运行、Fatal 日志非退出证明）——
    // 记 Fatal 日志 + 进程级终止兜底；worker 持有资源全部交 OS 回收（§4.4）
    Log(LogLevel::Error, "core.jobs",
        "[FATAL] 关停第二段有界 join 失败：{}/{} worker 未退出——"
        "ProcessTerminate(3)（detach 废止，§4.4 v1.2）",
        sys.exited_count.load(std::memory_order_acquire), threads);
    ProcessTerminate(3);
  }
  for (u32 i = 0; i < threads; ++i) {
    sys.workers[i].join(); // 退出计数已达 ⇒ join 即时返回（§4.4 退出唯一证明）
  }
  // ---- 全部 join 成功后方可触碰共享状态（§4.4）----
  detail::TeardownThreadArena(); // 当前（关停）线程本地 Arena
  DrainLocal();
  for (u32 i = 0; i < detail::kMaxNodes; ++i) {
    std::destroy_at(&sys.nodes[i]);
  }
  MemFree(sys.nodes);
  sys.nodes = nullptr;
  sys.free_head_raw.store(0, std::memory_order_relaxed);
  for (u32 i = 0; i < detail::kMaxWorkers; ++i) {
    sys.parallel_in[i].reset();  // MPSC 销毁残留自检（chan 契约；已排空 ⇒ 零残留）
    sys.background_in[i].reset();
  }
  sys.worker_count.store(0, std::memory_order_relaxed);
  sys.thread_count.store(0, std::memory_order_release);
  sys.active_count.store(0, std::memory_order_relaxed);
  sys.progress.store(0, std::memory_order_relaxed);
  sys.scheduled.store(0, std::memory_order_relaxed);
  sys.exited_count.store(0, std::memory_order_relaxed);
  sys.shutdown_flag.store(false, std::memory_order_relaxed);
  sys.global_cancel.store(false, std::memory_order_relaxed);
  sys.exit_flag.store(false, std::memory_order_relaxed);
  sys.watchdog_stop.store(false, std::memory_order_relaxed);
  sys.watchdog_stopped.store(false, std::memory_order_relaxed);
  sys.initialized.store(false, std::memory_order_release);
  sys.init_gate.store(false, std::memory_order_release);
  return MakeOk();
}

// ---- §2 对外公开 API（Submit/Wait 语义 v1-frozen）--------------------------------

// [Any] O(1) 摊还（§6 热点：节点池 CAS 弹出 + chan MPSC 入队 + 依赖登记）。
// 关停中/未初始化/池耗尽/依赖边溢出 → Null 句柄 + Warn（§5）。
JobHandle Submit(const JobDesc& desc) {
  DrainLocal(); // inline 模式：既有就绪任务完成链内联推进（§4.1 口径）
  if (!static_cast<bool>(desc.fn)) {
    KASSERT(false, "Submit: JobDesc.fn 为空（详设 §2）");
    Log(LogLevel::Warn, "core.jobs", "Submit: 空 fn 被拒（Null 句柄）");
    return JobHandle::Null();
  }
  return detail::SubmitInternal(desc, 0);
}

// [Any] timeout_ms 必填（无默认值，THR-R08 禁无界等待冻结语义，唯一归属本叶）。
ErrorCode Wait(JobHandle handle, u32 timeout_ms) {
  const double deadline = NowSeconds() + static_cast<double>(timeout_ms) * 1e-3;
  return WaitUntilHandle(handle, deadline);
}

// [Any] 逐句柄 Wait，共享同一绝对截止时间；Cancelled/InternalFatal/Timeout
// 立即返回（共享截止 ⇒ Timeout 语义一致）。
ErrorCode WaitAll(std::span<const JobHandle> handles, u32 timeout_ms) {
  const double deadline = NowSeconds() + static_cast<double>(timeout_ms) * 1e-3;
  for (const JobHandle h : handles) {
    const ErrorCode r = WaitUntilHandle(h, deadline);
    if (r != kErrorOk) {
      return r;
    }
  }
  return kErrorOk;
}

// [Any] 启动时确定（JobInit 入参钳位后原样返回；未初始化/已关停返回 0）。
u32 WorkerCount() {
  return detail::Sys().worker_count.load(std::memory_order_acquire);
}

// [Any] 当前线程是否为 worker 线程（Job 内嵌套 Wait 合法性检查用，§2）。
bool IsInWorkerThread() {
  return detail::t_is_worker;
}

} // namespace engine::core
