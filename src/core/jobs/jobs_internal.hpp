// =============================================================================
// Core/jobs 叶子：internal 共享定义（非对外契约；公共面 = include/core/jobs.hpp）
// 仅限 src/core/jobs/ 三个实现 TU 包含（jobs_core.cpp / jobs_sched.cpp /
// jobs_api.cpp）。
// 详设锚点：docs/core/jobs_detailed_design.md v1.2 §2/§3/§4/§5/§9。
// 实现口径登记（§9 待权衡项叶内取定，内部选择，不改对外契约）：
//   JB-1→B 变体：每 worker chan MPSC 入站队列（生产端任意/消费端该 worker 单绑定）
//          + worker/inline 线程本地 chan SPSC（fork/join 连续性，生产=消费同线程）；
//   JB-3→A：共享 worker 集，Parallel 优先、Background 次级（双队列分立隔离）；
//   JB-5→A：节点内原子依赖计数 + 反向依赖边（edge_mutex 登记协议）；
//   JB-2/JB-4→A：忙等 64µs / watchdog 10s 固定。
// 容量不变量（THR-R03）：kQueueCap > kMaxNodes ≥ 在飞上界 ⇒ 队列入队恒有空位
//（取消级联经 FinalizeNode 同步 worklist 迭代完成，不占用队列条目 ⇒ 不变量严格成立）。
// =============================================================================

#pragma once

#include "core/jobs.hpp"
#include "core/chan.hpp"
#include "core/memory.hpp"
#include "core/platform.hpp"

#include <array>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <thread>

namespace engine::core::detail {

// ---- 容量与周期常量（internal）----------------------------------------------
inline constexpr u32 kMaxNodes = 2048;    // 节点池上界（Tag=Temp 记账，§3；父 §6 ≤8MB）
inline constexpr u32 kMaxDependents = 32; // 每节点反向依赖边上界（溢出 → Submit 回滚失败）
inline constexpr u32 kMaxForkDepth = 64;  // fork 深度上限（§2/§5）
inline constexpr u32 kMaxWorkers = 16;    // worker ≤16 核假设（父 §6）
inline constexpr u32 kQueueCap = 4096;    // chan 队列容量（2 的幂；> kMaxNodes）
inline constexpr u32 kEnqueueMaxSweeps = 64; // 入队有界重试上界（平台事实：轮询一律有界）
inline constexpr u32 kWorkerIdleSpinRounds = 64; // worker 空闲有界忙等轮数（消除突发期
// cv 唤醒时延——cv 谓词仅 exit_flag，入队通知无法提前唤醒，唤醒依赖 1ms 超时；
// 持续空闲仍转 1ms cv 等待让出 CPU，THR-R03 有界口径同 kWaitSpinSeconds 64µs 先例）
inline constexpr u64 kArenaBytes = 128u << 10; // 每 worker 线程本地 FrameArena（§4.1）
inline constexpr double kWaitSpinSeconds = 64e-6;   // Wait 忙等上限 64µs（§6/JB-2 A）
inline constexpr double kWatchdogPeriod = 10.0;     // 无进展周期 10s（§4.3/JB-4 A）
inline constexpr double kWatchdogPollSeconds = 0.2; // watchdog 轮询步长（有界）
inline constexpr double kShutdownPhase1Seconds = 5.0; // 关停第一段（§4.4）
inline constexpr double kShutdownPhase2Seconds = 2.0; // 关停第二段有界 join（§4.4）

// ---- 节点状态机（internal；atomic<u32> 承载）---------------------------------
inline constexpr u32 StFree = 0;      // 池空闲
inline constexpr u32 StPending = 1;   // 已提交（依赖未满足/已入队）
inline constexpr u32 StRunning = 2;   // 回调执行中
inline constexpr u32 StDone = 3;      // 正常完成
inline constexpr u32 StCancelled = 4; // watchdog 强制打破/取消传播/关停超时项
inline constexpr u32 StFailed = 5;    // JB-6 错误码通道失败终结

[[nodiscard]] constexpr bool IsFinalState(u32 s) noexcept { return s >= StDone; }

// ---- 空闲链打包（u64 头 = {tag:32, index:32}；每次 CAS 成功 tag 递增 ⇒ 无 ABA；
//      tag 回绕需 2^32 次复用，规模不可达——HandleTable 代际回绕同口径注记）------
inline constexpr u32 kFreeNone = 0xFFFFFFFFu;
[[nodiscard]] constexpr u64 PackFree(u32 tag, u32 idx) noexcept {
  return (static_cast<u64>(tag) << 32) | static_cast<u64>(idx);
}
[[nodiscard]] constexpr u32 FreeIndexOf(u64 head) noexcept { return static_cast<u32>(head); }
[[nodiscard]] constexpr u32 FreeTagOf(u64 head) noexcept { return static_cast<u32>(head >> 32); }

// ---- 任务图节点（§3：节点由内部池持有，Tag=Temp 记账；状态位 = 错误码通道载体）--
struct Node {
  std::atomic<u32> state{StFree};
  std::atomic<bool> cancel_flag{false};    // ShouldCancel 载体（watchdog/关停广播）
  std::atomic<u32> dep_count{0};           // JB-5 A：未满足依赖计数（0 = 可调度）
  std::atomic<u32> dependents_count{0};    // 反向依赖边数（edge_mutex 保护）
  std::atomic<u32> waiters{0};             // Wait 阻塞等待者数（清扫判定）
  // RunOne 回调租约（计数制；force-cancel 后防清扫与回调收尾竞态——节点生命周期
  // 护栏）。协议：执行者先 fetch_add(1) 立据再 CAS(Pending→Running)，CAS 失败/
  // 依赖回退路径对称 fetch_sub(1) 减回——失败方只销自己的 +1，胜方租约不被覆写。
  // 旧 bool 盲写（败方 store(false)）在同索引并发执行者（重复/陈旧调度条目来源）
  // 下会清零胜方租约，致清扫于回调中途回收节点、复用覆写 fn（ASAN bad_function_
  // call/SEGV 0x0/free 非堆地址报告根因）。清扫判 ==0（acquire 配对收尾方 release
  // 减回 ⇒ fn 置空等收尾写全可见）。
  std::atomic<u32> run_lease{0};
  // 句柄代际（MEM-R04；回池时递增——仅并发清扫回收路径 ReleaseNode 声明成功
  // 后递增；SubmitInternal 回滚路径 ReleaseUnpublishedNode 不递增：无在飞句柄
  // 可失效，论证见 jobs_core.cpp）。atomic 必要：ReleaseNode 于 edge_mutex 外
  // 递增（空闲链声明独占），而 WaitUntilHandle/SubmitInternal 发布复核在无锁
  // 路径读代际——裸 u32 构成数据竞争（UB），原子化消竞争（internal 布局，详设
  // §2 ABI 档位 internal 允许；初始值 1 不变，句柄失效语义不变）。
  std::atomic<u32> generation{1};
  u32 depth = 0;                           // fork 深度（上限 64）
  JobQueue queue = JobQueue::Parallel;     // 诊断保留（入队选路在 Submit 完成）
  std::string_view tag{};                  // 仅诊断用，不持久化（§3/§7）
  std::function<void(JobContext&)> fn;     // 回调（§2；执行后置空防悬挂捕获）
  u32 dependent_next[kMaxDependents] = {}; // 反向依赖边表（edge_mutex 保护）
  u32 free_next = kFreeNone;               // Treiber 空闲链 next
  bool failed = false;                     // JB-6 失败标志位（回调线程独占写）
  ErrorCode fail_code = 0;                 // 失败码（诊断保留；Wait 映射 InternalFatal）
  std::mutex edge_mutex;                   // 依赖登记/终结快照互斥（§3 登记协议）
  std::condition_variable wait_cv;         // Wait 阻塞等待（§6：忙等 64µs 后转此）
};

// ---- 调度器（internal；所有权归本叶，随 JobInit/JobShutdown 生命周期）--------
struct JobSystem {
  Node* nodes = nullptr; // 节点池（MemAlloc 一次性分配，运行时零分配——MEM-R05）
  std::atomic<u64> free_head_raw{0}; // Treiber 空闲链头（JobInit 期初始化）

  // worker 集（THR-R06：线程创建仅限本目录）
  std::array<std::optional<MPSCQueue<u32>>, kMaxWorkers> parallel_in{};   // 全局并行队列组（chan MPSC，§3/JB-1）
  std::array<std::optional<MPSCQueue<u32>>, kMaxWorkers> background_in{}; // Background 队列组（JB-3 A）
  std::array<std::thread, kMaxWorkers - 1> workers{};                     // worker 线程（≤15）
  std::thread watchdog;                                                   // watchdog 线程（§4.3）
  std::array<std::mutex, kMaxWorkers> wake_mutex{};
  std::array<std::condition_variable, kMaxWorkers> wake_cv{};
  std::atomic<u32> rr_cursor{0}; // Submit 入队轮询游标（§6 热点）

  std::atomic<bool> init_gate{false};     // JobInit 重入闸门（initialized 发布前拒并发 Init）
  std::atomic<bool> initialized{false};
  std::atomic<bool> shutdown_flag{false}; // 关停中（Submit 拒绝，§5）
  std::atomic<bool> global_cancel{false}; // 取消信号广播（§4.4：标志非退出证明）
  std::atomic<bool> exit_flag{false};     // worker 退出信号（第二段有界 join）
  std::atomic<u32> exited_count{0};       // worker 退出计数（join 成功 = 退出唯一证明）
  std::atomic<bool> watchdog_stop{false};
  std::atomic<bool> watchdog_stopped{false};

  std::atomic<u32> worker_count{0}; // JobInit 入参（含主线程逻辑参与位，§4.1）
  std::atomic<u32> thread_count{0}; // 实建线程数 = worker_count - 1
  std::atomic<u32> active_count{0}; // 在飞节点数（watchdog/关停判定）
  std::atomic<u64> progress{0};     // 终结进度计数（watchdog 10s 无进展判定）
  std::atomic<u32> scheduled{0};    // 在队待运行条目数（DEBUG 死锁判定，§5）
#ifndef NDEBUG
  std::atomic<u32> waiting_workers{0}; // 嵌套 Wait 中 worker 数（DEBUG 死锁断言）
#endif
};

[[nodiscard]] JobSystem& Sys() noexcept;

// ---- 线程本地（worker 身份 / 本地就绪队列 / 线程本地 FrameArena，§4.1）--------
extern thread_local bool t_is_worker;

// 每 worker 本地就绪队列（chan SPSC；生产者=消费者同线程，chan §2 单线程绑定
// 语义天然满足；容量不变量 ⇒ TryPush 恒成功）。
[[nodiscard]] SPSCQueue<u32>& LocalReady() noexcept;

// 每 worker 线程本地 FrameArena（memory 叶惰性创建 + 每 Job Reset——MEM-R02
// 禁跨 Job 持有；§4.1「每 worker 领取线程本地 FrameArena」落位）。
[[nodiscard]] std::optional<FrameArena>& ThreadArena() noexcept;

// 关停期回收当前线程本地 Arena（JobShutdown 清理段调用；JobInit 重入可再领取）。
void TeardownThreadArena() noexcept;

[[nodiscard]] bool IsInWorkerOrInlineLocal() noexcept;

// ---- 跨 TU 内部原语声明（定义于 jobs_core.cpp / jobs_sched.cpp / jobs_api.cpp）--
[[nodiscard]] u32 AllocNode() noexcept;
// 并发清扫回收（声明制：CAS 终态→StFree 唯一胜者入链；败方/非终态入参直接
// 返回——双推缺陷收敛，见 jobs_core.cpp 注记）。
void ReleaseNode(u32 idx) noexcept;
// 独占回滚（SubmitInternal 依赖边溢出专用：节点未发布、本线程独占，无条件
// 入链；代际不递增论证见 jobs_core.cpp）。与 ReleaseNode 语义分立，禁止混用。
void ReleaseUnpublishedNode(u32 idx) noexcept;
void SweepCompleted() noexcept;
void FinalizeNode(u32 idx, u32 final_state) noexcept;
void ScheduleReady(u32 idx) noexcept;
void RunOne(u32 idx) noexcept;
void ProcessOneEntry(u32 payload) noexcept;
[[nodiscard]] JobHandle SubmitInternal(const JobDesc& desc, u32 depth) noexcept;
void WorkerMain(u32 worker_index) noexcept;
void WatchdogMain() noexcept;

} // namespace engine::core::detail
