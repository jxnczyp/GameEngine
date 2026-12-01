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
      const u32 prev = n.state.exchange(fs, std::memory_order_acq_rel);
      if (prev == StFree) {
        KASSERT(false, "jobs: FinalizeNode 于已回收节点（前置条件被破坏，idx={}）",
                item & 0xFFFFu);
        continue; // 防御路径：清扫互斥前置条件下不可达
      }
      transitioned = !IsFinalState(prev); // 幂等守卫：watchdog 预标记不重复记账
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
        u32 expect = StPending;
        if (d.state.compare_exchange_strong(expect, StCancelled,
                                            std::memory_order_acq_rel,
                                            std::memory_order_acquire)) {
          sys.active_count.fetch_sub(1, std::memory_order_relaxed);
          sys.progress.fetch_add(1, std::memory_order_relaxed);
          d.cancel_flag.store(true, std::memory_order_relaxed);
          worklist[wl_count++] = (StCancelled << 16) | snapshot[k]; // 迭代终结
        }
        // CAS 失败 = 依赖已运行中/已终结——其自身终结路径按直连依赖语义处理
      } else if (d.dep_count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        ScheduleReady(snapshot[k]); // 最后一条依赖满足 ⇒ 可调度（§4.2）
      }
    }
  }
}

} // namespace detail
} // namespace engine::core
