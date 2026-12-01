// =============================================================================
// Core/jobs 叶子：入队选路与节点终结（internal 面；公共契约 include/core/jobs.hpp）
// 详设锚点 v1.2 §3 登记协议 / §4.2 依赖计数调度 / §4.3 强制打破 / §9 JB-1/JB-5。
// =============================================================================

#include "jobs_internal.hpp"

#include <mutex>
#include <thread>
#include <utility>

namespace engine::core {
namespace detail {

// 入队选路（§3/JB-1）：worker/inline 线程 → 本地 SPSC（fork/join 连续性热点）；
// 外部提交线程 → 每 worker MPSC 轮询选路（生产端任意线程，chan §2 口径）。
// 有界重试（平台事实：轮询一律有界）：容量不变量下健康队列恒有空位；持续失败 =
// 队列构造失效（chan DEBUG 断言口径）——有界退避后 Error 日志丢弃条目，节点滞留
// Pending 由 watchdog 兜底（禁无界自旋）。
void ScheduleReady(u32 idx) noexcept {
  JobSystem& sys = Sys();
  sys.scheduled.fetch_add(1, std::memory_order_relaxed);
  if (IsInWorkerOrInlineLocal()) {
    for (u32 attempt = 0; attempt < kEnqueueMaxSweeps; ++attempt) {
      if (LocalReady().TryPush(idx)) {
        return;
      }
      std::this_thread::yield(); // 短暂满载即被本线程等待/排空路径消化；有界退避
    }
    KASSERT(false, "jobs: 本地就绪队列持续不可入队（容量不变量被破坏，capacity={}）",
            kQueueCap);
    sys.scheduled.fetch_sub(1, std::memory_order_relaxed);
    Log(LogLevel::Error, "core.jobs",
        "ScheduleReady: 本地队列持续不可入队（idx={}）——条目丢弃，watchdog 兜底", idx);
    return;
  }
  const u32 threads = sys.thread_count.load(std::memory_order_acquire);
  const u32 start = sys.rr_cursor.fetch_add(1, std::memory_order_relaxed);
  for (u32 sweep = 0; sweep < kEnqueueMaxSweeps; ++sweep) {
    for (u32 k = 0; k < threads; ++k) {
      const u32 target = (start + k) % threads;
      if (sys.parallel_in[target]->TryPush(idx)) {
        std::lock_guard<std::mutex> lock(sys.wake_mutex[target]);
        sys.wake_cv[target].notify_all(); // 唤醒目标 worker（防空等滞留）
        return;
      }
    }
    std::this_thread::yield(); // 有界退避重试
  }
  sys.scheduled.fetch_sub(1, std::memory_order_relaxed);
  KASSERT(false, "jobs: MPSC 入站队列持续不可入队（容量不变量被破坏）");
  Log(LogLevel::Error, "core.jobs",
      "ScheduleReady: 入站队列持续不可入队（idx={}）——节点滞留 Pending，watchdog 兜底", idx);
}

// 节点终结 + 级联（同步 worklist 迭代，禁递归——§4.2/§4.3）。
// 协议：终结状态存储与依赖边快照/清零在 edge_mutex 同临界区（与 Submit 登记
// 互斥 ⇒ 无丢失边，边清零防节点回收后迟到登记）；终结后唤醒 Wait 等待者；
// Done → 逐边递减依赖计数（归零涌现 ⇒ 调度，§4.2）；Cancelled/Failed → 级联
// 取消 Pending 依赖（JB-6：Failed 同样级联——错误码通道语义，§5）。
// 每节点至多入 worklist 一次（级联经 CAS 单向转移 ⇒ 深度上界 = kMaxNodes）。
void FinalizeNode(u32 idx, u32 final_state) noexcept {
  JobSystem& sys = Sys();
  u32 worklist[kMaxNodes];
  u32 wl_count = 0;
  worklist[wl_count++] = (final_state << 16) | idx;
  while (wl_count != 0) {
    const u32 item = worklist[--wl_count];
    Node& n = sys.nodes[item & 0xFFFFu];
    const u32 fs = item >> 16;
    u32 snapshot[kMaxDependents];
    u32 count = 0;
    bool transitioned = false;
    {
      std::lock_guard<std::mutex> lock(n.edge_mutex);
      // 条件转移：仅自活跃非终态（Pending/Running）单向转入终态。旧「无条件
      // exchange」存在 TOCTOU——调用方（ForceBreakWaiters jobs_api.cpp /
      // ForceCancelAll / 级联 worklist）均先 load 判定再调本函数，节点可在
      // 该窗口被 SweepCompleted 回收（终态+无等待者+无租约 → StFree）：
      //   DEBUG：prev==StFree 命中 KASSERT → std::abort()——第 3 轮回归
      //     SIGABRT(134) 精确根因（watchdog 打破/关停强杀与清扫并发交错）；
      //   RELEASE：对空闲节点置终态 = 状态机污染——节点同时挂空闲链与终态
      //     （AllocNode 不查状态，弹出后 Submit 在终态上发布）、active_count
      //     错账、陈旧反向边快照向任意下标级联/调度（ASAN 轮 SEGV 0x0 /
      //     bad_function_call 的上游污染源）。
      // 收敛 DEF-1：既有终态不被后续终态覆盖——watchdog/关停 Cancelled 预
      // 标记对等待者/句柄保持可见，RunOne 收尾 Done/Failed 仅幂等记账。
      for (;;) {
        u32 prev = n.state.load(std::memory_order_acquire);
        if (prev == StFree) {
          break; // 已回收：无事。防御路径静默返回（旧 KASSERT 崩溃口径废止）
        }
        if (IsFinalState(prev)) {
          break; // 已终态：保留首个终态（幂等守卫同旧 transitioned=false 口径）
        }
        if (n.state.compare_exchange_strong(prev, fs, std::memory_order_acq_rel,
                                            std::memory_order_acquire)) {
          transitioned = true;
          break;
        }
      }
      if (fs == StCancelled) {
        n.cancel_flag.store(true, std::memory_order_relaxed); // ShouldCancel 载体
      }
      if (transitioned) {
        count = n.dependents_count.load(std::memory_order_relaxed);
        for (u32 k = 0; k < count; ++k) {
          snapshot[k] = n.dependent_next[k];
        }
        n.dependents_count.store(0, std::memory_order_relaxed); // 边已消费
      }
    }
    n.wait_cv.notify_all(); // 唤醒 Wait 阻塞等待者（幂等路径同样补唤醒）
    if (!transitioned) {
      continue;
    }
    sys.active_count.fetch_sub(1, std::memory_order_relaxed);
    sys.progress.fetch_add(1, std::memory_order_relaxed);
    const bool propagate = (fs != StDone); // JB-6：Failed 同样级联取消依赖
    for (u32 k = 0; k < count; ++k) {
      Node& d = sys.nodes[snapshot[k]];
      if (propagate) {
        // 级联取消：CAS 一次性尝试在 RunOne 租约守卫回退（jobs_api.cpp
        // dep-guard：陈旧执行者短暂 Running 后回退 Pending）面前会丢失取消——
        // CAS 失败时目标可能正处于「将快速回退」的 Running 窗（其 dep_count
        // ≥1 保证持有者不能进入 fn，只会 revert/revert-fail），回退后滞留
        // Pending 且依赖已终态非 Done、dep_count 永不归零 → 节点滞留 +
        // active_count 泄漏（清扫不可达，唯 watchdog/关停强杀兜底）。有界重试
        // 覆盖该快速回退窗（轮询一律有界，复用 kEnqueueMaxSweeps 上界）；重试
        // 耗尽或目标已终态则放弃——其自身终结路径/ watchdog 按语义兜底。
        u32 expect = StPending;
        bool cascaded = d.state.compare_exchange_strong(
            expect, StCancelled, std::memory_order_acq_rel,
            std::memory_order_acquire);
        u32 retry = 0;
        while (!cascaded && d.state.load(std::memory_order_acquire) == StRunning &&
               retry < kEnqueueMaxSweeps) {
          std::this_thread::yield(); // 等待持有者回退（有界，禁无界自旋）
          expect = StPending;
          cascaded = d.state.compare_exchange_strong(
              expect, StCancelled, std::memory_order_acq_rel,
              std::memory_order_acquire);
          ++retry;
        }
        if (cascaded) {
          sys.active_count.fetch_sub(1, std::memory_order_relaxed);
          sys.progress.fetch_add(1, std::memory_order_relaxed);
          d.cancel_flag.store(true, std::memory_order_relaxed);
          worklist[wl_count++] = (StCancelled << 16) | snapshot[k]; // 迭代终结
        }
        // CAS 失败 = 依赖已运行中（持有者将自行终结/回退后由上述重试命中）或
        // 已终结——其自身终结路径按直连依赖语义处理
      } else if (d.dep_count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        // 最后一条依赖满足 ⇒ 可调度（§4.2）。单源调度协议（jobs_api.cpp
        // SubmitInternal）：依赖方提交时于发布前判定 dep_count 终值——全部
        // 递减先于此读 ⇒ 本处见 StFree（未发布）跳过，发布方判定 0 负责调度；
        // 本读先于全部递减 ⇒ 判定非 0 不调度，末位递减方（本处）见已发布
        // ⇒ 调度。此处仅入队已发布（非 StFree）节点，恰一方调度，无重复条目。
        if (d.state.load(std::memory_order_acquire) != StFree) {
          ScheduleReady(snapshot[k]);
        }
      }
    }
  }
}

} // namespace detail
} // namespace engine::core
