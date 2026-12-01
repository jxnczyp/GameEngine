// =============================================================================
// Core/jobs 叶子单元测试：Submit/Wait/WaitAll / fork-join / watchdog / 关停两段
// （详设 docs/core/jobs_detailed_design.md v1.2 §8 单元测试清单，簇批 core-E，
// 叶 core/jobs）
// 契约锚点：详设 §2 对外 API / §3 数据模型 / §4.1~§4.4 时序 / §5 失败表 / §8 清单；
//           rules/engine_rules.yaml（THR-R06 / THR-R08 / C-ARB-1 / JB-6）
// 被测头（只读，本文件禁止改动）：include/core/jobs.hpp（include 根 = 项目根，
//           一律 "core/jobs.hpp" 形式）；
// 实现：src/core/jobs/jobs_core.cpp / jobs_sched.cpp / jobs_api.cpp（internal 面
//       不直接触碰；仅经公开 API + detail::JobSetFailed 失败注入装配面）。
//
// ============================ 运行说明（强制） ==============================
// 1. 顺序约束：Catch2 v3.11 默认执行序为随机序（2026-11-30 eventbus/platform
//    实测确认）；jobs 单实例生命周期（JobInit/JobShutdown）为进程级全局状态
//    ——必须 --order decl 声明序运行，且声明序下每用例自持状态（用例内自行
//    Init/Shutdown，经 ScopedJobs 守卫保证清理），禁跨用例隐式依赖。
// 2. 时间限制（强制）：所有用例在限定时间内完成——多线程/轮询/Wait 一律带
//    steady_clock 截止时间（超时置失败标志后退出），禁止无限阻塞等待；
//    watchdog 类用例禁止等待真实 10s 阈值（见 GAP-1，强制打破路径无外部触发
//    点，仅做生命周期侧面覆盖）。执行一律经 tools/run_test.sh 限时运行：
//      tools/run_test.sh build/test_jobs --order decl              # 整进程 60s
//      tools/run_test.sh build/test_jobs --per-case --order decl   # 逐用例 30s
//    任何 TIMEOUT 视为测试失败。
// 3. DEBUG 断言陷阱段（本文件末尾 #if defined(JOBS_TEST_ASSERT_TRAP)）：fork
//    深度超 64 / JobInit 越界 / 空 fn / 嵌套 Wait 死锁断言等会 std::abort()，
//    不能与正常用例同进程运行。验证方式：独立编译（不定义 NDEBUG）+ 逐用例
//    名过滤单独运行（abort 终止进程，退出码 134 / 信号 -6 = 通过）：
//      ./build/test_jobs_asserts "trap: <用例名>"
//
// 编译预期（主会话执行；clang++ 口径；非 header-only，需链接实现与依赖叶）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/core/test_jobs.cpp \
//     src/core/jobs/jobs_core.cpp src/core/jobs/jobs_sched.cpp \
//     src/core/jobs/jobs_api.cpp src/core/chan/chan.cpp \
//     src/core/containers/containers.cpp src/core/memory/memory.cpp \
//     src/core/base_types.cpp src/core/platform/platform.cpp \
//     src/core/eventbus.cpp -o build/test_jobs
//   （Catch2 v3 amalgamated 自带 main；正常用例不触发任何 trap 断言，可安全
//     一次全量运行。）
//   trap 段（非 NDEBUG，逐用例运行，期望 SIGABRT）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -DJOBS_TEST_ASSERT_TRAP \
//     <同上全部源文件> -o build/test_jobs_asserts
//
// 实现偏差复述（按实现现状验证，文件头登记；详见下方逐条）：
//   - Fatal 日志以 Error + "[FATAL]" 前缀承载（jobs_api.cpp:13-15 自登记；
//     base_types LogWrite(Fatal)=abort 与详设 §4.3「不进程级 panic」冲突）；
//   - JobInit 失败码 0x0015 占位（jobs_api.cpp:33，guardian 闸门登记未闭环
//     —— DEF-2）；
//   - WorkerCount 越界 KASSERT + 钳位 [1,16]（jobs_api.cpp:498-501，trap 段
//     覆盖两条越界路径）；
//   - MPSC 满载有界重试后丢弃条目（jobs_sched.cpp:30-35/50-53，容量不变量下
//     不可达防御路径）；
//   - watchdog 强制打破只 Cancel 携带等待者的节点（jobs_api.cpp:85-98）；
//   - 关停后触碰句柄经 initialized 门卫返回 Ok（jobs_api.cpp:105-107，用例
//     「运行中关停」覆盖）。
//
// 缺陷/覆盖缺口登记（比对详设契约 vs 实现，逐条回传 module-implementer）：
//   DEF-1（低·契约偏差待裁决）终结终态无条件 exchange 覆盖预标记 Cancelled：
//     jobs_sched.cpp:76 `n.state.exchange(fs)` 于 prev 已为终态（watchdog
//     ForceBreakWaiters jobs_api.cpp:88-97 / 关停 ForceCancelAll
//     jobs_api.cpp:380-390 预标记 StCancelled）时虽 transitioned=false 不重复
//     记账，但状态仍被覆写为回调收尾终态（RunOne jobs_api.cpp:369
//     FinalizeNode(Done/Failed)）。契约：详设 §4.4「超时项强制标记 Cancelled」
//     + §2 Wait「被取消 → Cancelled」。后果：被强制取消的 Running 任务若随后
//     自然完成，其句柄 Wait 返回 Ok 而非 Cancelled。缓解：等待者已解阻（强制
//     打破目的达成）、任务实际完成 → Done 语义可辩护 → 低危，语义取舍登记回
//     传裁决。测试侧注：公开面无法在时限内构造稳定复现（需 watchdog 10s 或
//     关停竞态窄窗），代码级比对登记。
//   DEF-2（低·登记缺位）JobInit 失败占位码 0x0015 未完成 guardian 闸门登记：
//     jobs_api.cpp:33（kErrorJobsInfra=0x0015）；base_types.hpp:46-48 分段登
//     记表不含 0x0014/0x0015 段；详设 §2 JobInit 注记「正式登记走父 §2.2
//     guardian 闸门」未闭环。行为按现状覆盖（重复 Init → Err 0x0015）。
//   GAP-1  watchdog 10s 强制打破路径无外部触发点：kWatchdogPeriod=10.0 固定
//     （jobs_internal.hpp:44，JB-4 A 叶内取定）+ ForceBreakWaiters 匿名命名
//     空间（jobs_api.cpp:85）→ 真实触发需 ≥10s 无进展，超出本文件时限红线
//     （禁等真实 10s）。本文件仅覆盖 watchdog 生命周期侧面（Init 启动 /
//     Shutdown 有界停机，经「运行中关停」用例 JobShutdown Ok 隐含验证）。
//     建议回传：watchdog 周期可注入或 detail 测试钩子。
//   GAP-2  详设 §8 契约「Job 内创建线程 DEBUG 断言（THR-R06）」：实现无 Job
//     内线程创建检测设施/断言（对照 memory 叶 FrameArena owner_ 断言先例），
//     无注入点，本文件无法覆盖，回传 module-implementer。
//   GAP-3  详设 §8 契约「无完成回调接口符号扫描零导出（C-ARB-1）」「Job 边界
//     无 try/catch 包边界扫描（JB-6，-fno-exceptions 编译验证联动）」为静态
//     审计/构建定义联动项，非运行时用例；本文件以 THR-R08 签名级 static_assert
//     覆盖契约行中可编译验证部分（测试 21）。
//   注记-1（时限缩减口径）详设 §8 并发「8 线程 × 10^6 Submit 无丢失」超时限
//     → 缩减 8×2000=16000 等比验证无丢失（测试 15）；「4 线程 fork/join 往返
//     <10µs 基准」CI 抖动敏感 → 宽容上界（均值 <1ms/往返）断言 + 实测值输出，
//     严格 <10µs 预算归独立基准验收（测试 16）。
//   注记-2（合理取定，非缺陷）Fatal 日志以 Error+[FATAL] 前缀承载（见上复述
//     第一条）：判定合理——保「Fatal 语义可见性」同时不进程级 panic。
//   注记-3（合理取定，非缺陷）WorkerCount 越界 KASSERT+钳位 [1,16]（见上复述
//     第三条）：详设 §8 边界行未规定越界行为，DEBUG 断言口径与 §5 fork 深度
//     一致；trap 段覆盖。
//   注记-4（合理取定，非缺陷）队列满载有界重试后丢弃条目（见上复述第四条）：
//     容量不变量（jobs_internal.hpp:12-13 kQueueCap > kMaxNodes）下不可达，
//     防御路径注记。
//   注记-5（与契约一致）关停后触碰句柄经 initialized 门卫返回 Ok（见上复述
//     第六条）：与详设 §2 Wait「句柄失效（已回收代际）→ Ok（已完成语义）」
//     一致；用例覆盖。
//   注记-6（性能注记，非契约违约）Submit 路径 std::function 拷贝（jobs_api.cpp:255）
//     在非小对象闭包时堆分配，与 jobs_core.cpp「运行时零分配（MEM-R05）」注释
//     口径存在张力——回传性能注记。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <span>
#include <thread>
#include <type_traits>
#include <vector>

#include "core/jobs.hpp"

using namespace engine::core;

namespace {

// ---- 时限辅助（强制口径：一切循环带 steady_clock 截止时间，超时置失败标志）--
using Clock = std::chrono::steady_clock;

[[nodiscard]] Clock::time_point Deadline(double seconds) noexcept {
  return Clock::now() +
         std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
}
[[nodiscard]] bool PastDeadline(Clock::time_point dl) noexcept { return Clock::now() >= dl; }
[[nodiscard]] double ElapsedSince(Clock::time_point t0) noexcept {
  return std::chrono::duration<double>(Clock::now() - t0).count();
}

// ---- 生命周期守卫：用例内自行 Init/Shutdown（自持状态，禁跨用例隐式依赖）----
class ScopedJobs {
public:
  explicit ScopedJobs(u32 worker_count) : init_ok_(JobInit(worker_count).IsOk()) {}
  ~ScopedJobs() {
    if (init_ok_) {
      (void)JobShutdown(); // 幂等（未初始化/已关停 → Ok）；析构内不做断言
    }
  }
  ScopedJobs(const ScopedJobs&) = delete;
  ScopedJobs& operator=(const ScopedJobs&) = delete;
  [[nodiscard]] bool ok() const noexcept { return init_ok_; }

private:
  bool init_ok_;
};

// ---- 跨线程/回调共享状态（namespace 级，规避 std::function 捕获生命周期竞态；
//      Catch2 断言仅主线程使用，回调内只记原子数据）--------------------------
std::atomic<bool> g_gate{false};             // 测试放行门（spin 类任务退出条件）
std::atomic<bool> g_spin_done{false};        // spin 任务退出可见性
std::atomic<u32> g_counter{0};               // 通用完成计数
std::atomic<bool> g_should_cancel_seen{false}; // ShouldCancel 生效观测
std::atomic<bool> g_submit_null_seen{false};   // 关停中 Submit 返 Null 观测
std::atomic<bool> g_submit_loop_timeout{false}; // 并发 Submit 循环超时失败标志
std::atomic<u32> g_chain_seq{0};               // fork 深度链序号
std::array<std::atomic<bool>, 65> g_chain_valid{}; // 深度链各层句柄有效性
std::atomic<bool> g_inline_ctx_flag{false};    // inline 模式 IsInWorkerThread 观测
std::atomic<bool> g_worker_ctx_flag{false};    // worker 模式 IsInWorkerThread 观测
std::atomic<bool> g_dep_a_done{false};         // 汇聚用：A 完成观测（C 回调读取）
std::atomic<bool> g_dep_b_done{false};
std::atomic<bool> g_c_saw_a{false};            // C 运行时读到的 A 状态
std::atomic<bool> g_c_saw_b{false};
JobHandle g_t5_h2{};                           // trap 死锁用例 j2 句柄（flag 保护发布）
std::atomic<bool> g_t5_ready{false};

void ResetSharedState() noexcept {
  g_gate.store(false, std::memory_order_release);
  g_spin_done.store(false, std::memory_order_release);
  g_counter.store(0, std::memory_order_release);
  g_should_cancel_seen.store(false, std::memory_order_release);
  g_submit_null_seen.store(false, std::memory_order_release);
  g_submit_loop_timeout.store(false, std::memory_order_release);
  g_chain_seq.store(0, std::memory_order_release);
  for (auto& v : g_chain_valid) {
    v.store(false, std::memory_order_release);
  }
  g_inline_ctx_flag.store(false, std::memory_order_release);
  g_worker_ctx_flag.store(false, std::memory_order_release);
  g_dep_a_done.store(false, std::memory_order_release);
  g_dep_b_done.store(false, std::memory_order_release);
  g_c_saw_a.store(false, std::memory_order_release);
  g_c_saw_b.store(false, std::memory_order_release);
  g_t5_ready.store(false, std::memory_order_release);
}

// spin 类任务公用回调体：等门 / 取消信号 / 自身截止，三者任一即退出（有界）。
void SpinUntilGateOrCancel(JobContext& ctx, double max_seconds) noexcept {
  const auto dl = Deadline(max_seconds);
  while (!g_gate.load(std::memory_order_acquire) && !ctx.ShouldCancel() && !PastDeadline(dl)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  if (ctx.ShouldCancel()) {
    g_should_cancel_seen.store(true, std::memory_order_release);
  }
  g_spin_done.store(true, std::memory_order_release);
}

// 有界睡眠（等待类任务体；带截止时间，禁无限阻塞）。
void BoundedSleep(double seconds) noexcept {
  const auto dl = Deadline(seconds);
  while (!PastDeadline(dl)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
}

} // namespace

// =============================================================================
// 正常场景
// =============================================================================

TEST_CASE("jobs: 错误码常量登记 0x0001_0003/0004/0009", "[jobs][contract]") {
  static_assert(kJobsErrorTimeout == 0x00010003u, "详设 §2：Wait 超时码");
  static_assert(kJobsErrorCancelled == 0x00010004u, "详设 §2：watchdog/关停取消码");
  static_assert(kJobsErrorInternalFatal == 0x00010009u, "详设 §2：JB-6 错误码通道失败码");
  CHECK(kJobsErrorTimeout == 0x00010003u);
  CHECK(kJobsErrorCancelled == 0x00010004u);
  CHECK(kJobsErrorInternalFatal == 0x00010009u);
  CHECK(kErrorOk == 0u);
}

TEST_CASE("jobs: JobInit/JobShutdown 生命周期往返与 WorkerCount", "[jobs][lifecycle]") {
  ResetSharedState();
  REQUIRE(JobInit(4).IsOk());
  CHECK(WorkerCount() == 4u); // JobInit 入参原样返回（§2）

  // 基础往返（worker 模式）：
  std::atomic<bool> ran{false};
  JobDesc d{};
  d.fn = [&ran](JobContext&) { ran.store(true, std::memory_order_release); };
  d.tag = "roundtrip";
  const JobHandle h = Submit(d);
  REQUIRE(h.IsValid());
  CHECK(Wait(h, 1000) == kErrorOk);
  CHECK(ran.load(std::memory_order_acquire));

  REQUIRE(JobShutdown().IsOk());
  CHECK(WorkerCount() == 0u); // 已关停返回 0（§2）

  // 重复生命周期（re-init 循环）：
  REQUIRE(JobInit(2).IsOk());
  CHECK(WorkerCount() == 2u);
  const JobHandle h2 = Submit(d);
  REQUIRE(h2.IsValid());
  CHECK(Wait(h2, 1000) == kErrorOk);
  REQUIRE(JobShutdown().IsOk());
  CHECK(WorkerCount() == 0u);
}

TEST_CASE("jobs: 重复 Init 拒绝（占位码 0x0015）", "[jobs][lifecycle][boundary]") {
  ResetSharedState();
  ScopedJobs jobs(2);
  REQUIRE(jobs.ok());
  const Result<void> again = JobInit(2);
  REQUIRE(again.IsErr());
  CHECK(again.error == 0x0015u); // 实现偏差现状（DEF-2：登记缺位）
  CHECK(again.error != kErrorOk);
}

TEST_CASE("jobs: 未初始化态口径（WorkerCount=0/Submit 拒/Wait Ok/Shutdown 幂等）",
          "[jobs][lifecycle][boundary]") {
  ResetSharedState();
  REQUIRE(JobShutdown().IsOk()); // 幂等：未初始化/已关停 → Ok（§4.4）
  CHECK(WorkerCount() == 0u);

  JobDesc d{};
  d.fn = [](JobContext&) { g_counter.fetch_add(1, std::memory_order_relaxed); };
  CHECK(!Submit(d).IsValid()); // 未初始化 Submit 被拒（Null + Warn）
  CHECK(Wait(JobHandle::Null(), 0) == kErrorOk); // 门卫已完成语义
  REQUIRE(JobShutdown().IsOk()); // 二次调用仍幂等 Ok
}

TEST_CASE("jobs: Submit/Wait 正常往返（inline 模式）与已完成句柄 Wait(h,0)",
          "[jobs][normal]") {
  ResetSharedState();
  ScopedJobs jobs(1); // workerCount=1 → 0 额外 worker，任务完成链内联执行（§4.1/§8 边界）
  REQUIRE(jobs.ok());
  CHECK(WorkerCount() == 1u);

  JobDesc d{};
  d.fn = [](JobContext&) { g_counter.fetch_add(1, std::memory_order_acq_rel); };
  const JobHandle h = Submit(d);
  REQUIRE(h.IsValid());
  CHECK(Wait(h, 1000) == kErrorOk);
  CHECK(g_counter.load(std::memory_order_acquire) == 1u);
  // 已完成句柄：timeout=0 亦 Ok（立即判定路径）
  CHECK(Wait(h, 0) == kErrorOk);
  CHECK(Wait(h, 1000) == kErrorOk); // 重复 Wait 幂等 Ok
}

TEST_CASE("jobs: Wait timeout=0 立即判定与超时不取消（THR-R08/详设 §5）", "[jobs][boundary]") {
  ResetSharedState();
  ScopedJobs jobs(2);
  REQUIRE(jobs.ok());

  JobDesc d{};
  d.fn = [](JobContext& ctx) { SpinUntilGateOrCancel(ctx, 5.0); };
  const JobHandle h = Submit(d);
  REQUIRE(h.IsValid());

  // timeout=0：立即判定（任务仍在运行 → Timeout，非阻塞）
  const auto t0 = Clock::now();
  CHECK(Wait(h, 0) == kJobsErrorTimeout);
  CHECK(ElapsedSince(t0) < 0.5);
  // 小额超时：Timeout，且 Job 继续运行不取消（§5：超时返回 Timeout 不取消）
  CHECK(Wait(h, 10) == kJobsErrorTimeout);
  CHECK(Wait(h, 10) != kJobsErrorCancelled); // 超时路径不得标记取消

  g_gate.store(true, std::memory_order_release); // 放行
  CHECK(Wait(h, 2000) == kErrorOk);
  CHECK(Wait(h, 0) == kErrorOk); // 完成后 timeout=0 → Ok
}

TEST_CASE("jobs: WaitAll 空集/正常/共享截止超时", "[jobs][normal][boundary]") {
  ResetSharedState();
  ScopedJobs jobs(2);
  REQUIRE(jobs.ok());

  const std::span<const JobHandle> empty{};
  CHECK(WaitAll(empty, 0) == kErrorOk); // 空集 → Ok

  JobDesc slow{};
  slow.fn = [](JobContext&) { BoundedSleep(0.12); };
  slow.tag = "slow-a";
  const JobHandle a = Submit(slow);
  JobDesc slow2{};
  slow2.fn = [](JobContext&) { BoundedSleep(0.12); };
  slow2.tag = "slow-b";
  const JobHandle b = Submit(slow2);
  REQUIRE(a.IsValid());
  REQUIRE(b.IsValid());

  // 共享同一绝对截止时间：小额预算 → Timeout（不取消，§5）
  const std::array<JobHandle, 2> pair{a, b};
  const auto t0 = Clock::now();
  CHECK(WaitAll(std::span<const JobHandle>(pair), 20) == kJobsErrorTimeout);
  const double elapsed = ElapsedSince(t0);
  CHECK(elapsed >= 0.015); // 确实等满预算（非提前误判）
  CHECK(elapsed < 1.0);    // 有界及时返回

  // 预算充足 → 全部 Ok
  const std::array<JobHandle, 2> pair2{a, b};
  CHECK(WaitAll(std::span<const JobHandle>(pair2), 2000) == kErrorOk);
}

TEST_CASE("jobs: WaitAll 失败立即返回 InternalFatal（JB-6 错误码通道）", "[jobs][error]") {
  ResetSharedState();
  ScopedJobs jobs(2);
  REQUIRE(jobs.ok());

  JobDesc fail{};
  fail.fn = [](JobContext& ctx) {
    detail::JobSetFailed(ctx, kJobsErrorInternalFatal); // internal 装配面注入
  };
  fail.tag = "failed";
  const JobHandle hf = Submit(fail);
  REQUIRE(hf.IsValid());
  CHECK(Wait(hf, 2000) == kJobsErrorInternalFatal);

  // 未完成的长任务（等待门）排在失败句柄之后——WaitAll 应立即返回，不等它
  JobDesc pending{};
  pending.fn = [](JobContext& ctx) { SpinUntilGateOrCancel(ctx, 3.0); };
  pending.tag = "pending";
  const JobHandle hp = Submit(pending);
  REQUIRE(hp.IsValid());

  const std::array<JobHandle, 2> handles{hf, hp}; // 失败句柄在前
  const auto t0 = Clock::now();
  CHECK(WaitAll(std::span<const JobHandle>(handles), 10000) == kJobsErrorInternalFatal);
  CHECK(ElapsedSince(t0) < 1.0); // InternalFatal 立即返回（§2 WaitAll 注记）

  g_gate.store(true, std::memory_order_release); // 清理：放行 pending
  CHECK(Wait(hp, 5000) == kErrorOk);
}

// =============================================================================
// fork/join 与依赖计数
// =============================================================================

TEST_CASE("jobs: 多依赖汇聚 fork/join（依赖计数调度，详设 §4.2）", "[jobs][forkjoin]") {
  ResetSharedState();
  ScopedJobs jobs(2);
  REQUIRE(jobs.ok());

  JobDesc a{};
  a.fn = [](JobContext&) { g_dep_a_done.store(true, std::memory_order_release); };
  const JobHandle ha = Submit(a);
  JobDesc b{};
  b.fn = [](JobContext&) { g_dep_b_done.store(true, std::memory_order_release); };
  const JobHandle hb = Submit(b);
  REQUIRE(ha.IsValid());
  REQUIRE(hb.IsValid());

  const std::array<JobHandle, 2> deps{ha, hb};
  JobDesc c{};
  c.fn = [](JobContext&) {
    // 依赖计数保证：C 运行时 A/B 必已终结（§4.2 次序由依赖计数保证）
    g_c_saw_a.store(g_dep_a_done.load(std::memory_order_acquire), std::memory_order_release);
    g_c_saw_b.store(g_dep_b_done.load(std::memory_order_acquire), std::memory_order_release);
  };
  c.deps = std::span<const JobHandle>(deps);
  c.tag = "join";
  const JobHandle hc = Submit(c);
  REQUIRE(hc.IsValid());

  const std::array<JobHandle, 3> all{ha, hb, hc};
  CHECK(WaitAll(std::span<const JobHandle>(all), 2000) == kErrorOk);
  CHECK(g_c_saw_a.load(std::memory_order_acquire));
  CHECK(g_c_saw_b.load(std::memory_order_acquire));
}

TEST_CASE("jobs: JobContext::Sub fan-out/join（fork/join 上下文，inline 递进）",
          "[jobs][forkjoin]") {
  ResetSharedState();
  ScopedJobs jobs(1); // inline 模式：Sub 入本地就绪队列，Wait 完成链内联推进（确定性）
  REQUIRE(jobs.ok());

  std::atomic<u32> kids{0};
  std::atomic<bool> all_valid{true};
  JobDesc parent{};
  parent.fn = [&kids, &all_valid](JobContext& ctx) {
    for (u32 i = 0; i < 3; ++i) {
      JobDesc child{};
      child.fn = [&kids](JobContext&) { kids.fetch_add(1, std::memory_order_acq_rel); };
      child.tag = "fanout-child";
      const JobHandle ch = ctx.Sub(child);
      if (!ch.IsValid()) {
        all_valid.store(false, std::memory_order_release);
      } else {
        CHECK(Wait(ch, 1000) == kErrorOk); // join：父任务内等待子任务（主线程 inline）
      }
    }
  };
  parent.tag = "fanout-parent";
  const JobHandle hp = Submit(parent);
  REQUIRE(hp.IsValid());
  CHECK(Wait(hp, 2000) == kErrorOk);
  CHECK(kids.load(std::memory_order_acquire) == 3u);
  CHECK(all_valid.load(std::memory_order_acquire));
}

TEST_CASE("jobs: 失败级联——SetFailed→InternalFatal、依赖链 Cancelled（JB-6/详设 §5）",
          "[jobs][error]") {
  ResetSharedState();
  ScopedJobs jobs(2);
  REQUIRE(jobs.ok());

  JobDesc a{};
  a.fn = [](JobContext& ctx) { detail::JobSetFailed(ctx, kJobsErrorInternalFatal); };
  a.tag = "root-fail";
  const JobHandle ha = Submit(a);
  REQUIRE(ha.IsValid());
  CHECK(Wait(ha, 2000) == kJobsErrorInternalFatal); // 失败码落句柄状态（0x0001_0009）

  // B 依赖已失败 A → 级联取消（FinalizeNode：Failed 同样级联，jobs_sched.cpp:100）
  const std::array<JobHandle, 1> dep_a{ha};
  JobDesc b{};
  b.fn = [](JobContext&) { g_counter.fetch_add(1, std::memory_order_relaxed); };
  b.deps = std::span<const JobHandle>(dep_a);
  b.tag = "child-of-fail";
  const JobHandle hb = Submit(b);
  REQUIRE(hb.IsValid());
  CHECK(Wait(hb, 1000) == kJobsErrorCancelled); // 0x0001_0004
  CHECK(g_counter.load(std::memory_order_acquire) == 0u); // 被取消任务回调不得执行

  // C 依赖已取消 B → 级联继续
  const std::array<JobHandle, 1> dep_b{hb};
  JobDesc c{};
  c.fn = [](JobContext&) { g_counter.fetch_add(1, std::memory_order_relaxed); };
  c.deps = std::span<const JobHandle>(dep_b);
  c.tag = "grandchild";
  const JobHandle hc = Submit(c);
  REQUIRE(hc.IsValid());
  CHECK(Wait(hc, 1000) == kJobsErrorCancelled);
  CHECK(g_counter.load(std::memory_order_acquire) == 0u);
}

// =============================================================================
// 关停序列（§4.4 两段有界 join）与关停中 Submit
// =============================================================================

TEST_CASE("jobs: 运行中关停——取消广播/ShouldCancel/两段有界 join/关停中 Submit 返 Null",
          "[jobs][shutdown][concurrency]") {
  ResetSharedState();
  ScopedJobs jobs(4);
  REQUIRE(jobs.ok());

  // Background 长任务：等取消广播 / 门 / 自身 20s 兜底截止（禁止无限阻塞）
  JobDesc blocker{};
  blocker.fn = [](JobContext& ctx) { SpinUntilGateOrCancel(ctx, 20.0); };
  blocker.queue = JobQueue::Background;
  blocker.tag = "shutdown-blocker";
  const JobHandle hblock = Submit(blocker);
  REQUIRE(hblock.IsValid());

  // 并发提交线程：循环 Submit 直至遇 Null（关停中 → Null + Warn，§5）
  std::thread submitter([] {
    const auto dl = Deadline(15.0);
    while (!PastDeadline(dl)) {
      JobDesc d{};
      d.fn = [](JobContext&) { g_counter.fetch_add(1, std::memory_order_relaxed); };
      const JobHandle h = Submit(d);
      if (!h.IsValid()) {
        g_submit_null_seen.store(true, std::memory_order_release);
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    g_submit_loop_timeout.store(true, std::memory_order_release); // 截止仍未见 Null = 失败标志
  });

  // 关停：第一段 5s 等活动 Job（blocker 持续运行 → 走满）→ 超时项强制标记
  // Cancelled + 取消广播（blocker 经 ShouldCancel 观测并退出）→ 第二段有界 join
  const auto t0 = Clock::now();
  const Result<void> r = JobShutdown();
  const double elapsed = ElapsedSince(t0);
  submitter.join();

  CHECK(r.IsOk());                    // 两段 join 全部成功 = 退出唯一证明
  CHECK(elapsed > 4.0);               // 第一段确实等待活动 Job（未提前空过）
  CHECK(elapsed < 15.0);              // 5s + 2s 有界内完成
  CHECK(g_should_cancel_seen.load(std::memory_order_acquire)); // 取消广播经 ShouldCancel 生效
  CHECK(g_spin_done.load(std::memory_order_acquire));
  CHECK(g_submit_null_seen.load(std::memory_order_acquire));   // 关停中 Submit 返 Null
  CHECK(!g_submit_loop_timeout.load(std::memory_order_acquire));

  // 关停后触碰句柄：initialized 门卫 → Ok（注记-5，已完成语义）
  CHECK(Wait(hblock, 0) == kErrorOk);
  CHECK(WorkerCount() == 0u);
}

// =============================================================================
// 边界 case
// =============================================================================

// fork 深度链公用回调：每节点 Sub 下一层直至 my==63（子层 = 深度 64，恰达上限）。
// 深度 64 节点（my==64）不得再 Sub（超限 KASSERT 属 trap 段口径）。
const std::function<void(JobContext&)> g_chain_fn = [](JobContext& ctx) {
  const u32 my = g_chain_seq.fetch_add(1, std::memory_order_acq_rel);
  if (my < 64u) {
    JobDesc child{};
    child.fn = g_chain_fn;
    child.tag = "chain";
    const JobHandle ch = ctx.Sub(child);
    g_chain_valid[my].store(ch.IsValid(), std::memory_order_release);
    if (ch.IsValid()) {
      (void)Wait(ch, 500);
    }
  }
};

TEST_CASE("jobs: fork 深度恰 64 层链（上限内全通过，inline 递进）", "[jobs][boundary]") {
  ResetSharedState();
  ScopedJobs jobs(1);
  REQUIRE(jobs.ok());

  JobDesc root{};
  root.fn = g_chain_fn;
  root.tag = "chain-root";
  const JobHandle hr = Submit(root);
  REQUIRE(hr.IsValid());
  CHECK(Wait(hr, 2000) == kErrorOk);

  CHECK(g_chain_seq.load(std::memory_order_acquire) == 65u); // 根 + 64 层 Sub 全执行
  for (u32 i = 0; i < 64; ++i) {
    if (!g_chain_valid[i].load(std::memory_order_acquire)) {
      FAIL("fork 深度链第 " << i << " 层 Sub 返回 Null（上限内不应拒绝）");
    }
  }
}

TEST_CASE("jobs: Parallel/Background 双队列隔离（双双完成）", "[jobs][normal]") {
  ResetSharedState();
  ScopedJobs jobs(2);
  REQUIRE(jobs.ok());

  std::atomic<u32> par{0};
  std::atomic<u32> bkg{0};
  std::vector<JobHandle> handles;
  handles.reserve(40);
  for (u32 i = 0; i < 20; ++i) {
    JobDesc d{};
    d.fn = [&par](JobContext&) { par.fetch_add(1, std::memory_order_acq_rel); };
    d.queue = JobQueue::Parallel;
    d.tag = "par";
    const JobHandle h = Submit(d);
    REQUIRE(h.IsValid());
    handles.push_back(h);
  }
  for (u32 i = 0; i < 20; ++i) {
    JobDesc d{};
    d.fn = [&bkg](JobContext&) { bkg.fetch_add(1, std::memory_order_acq_rel); };
    d.queue = JobQueue::Background;
    d.tag = "bkg";
    const JobHandle h = Submit(d);
    REQUIRE(h.IsValid());
    handles.push_back(h);
  }
  const auto dl = Deadline(10.0);
  CHECK(WaitAll(handles, 10000) == kErrorOk); // 共享 10s 截止（有界）
  CHECK(!PastDeadline(dl));
  CHECK(par.load(std::memory_order_acquire) == 20u);
  CHECK(bkg.load(std::memory_order_acquire) == 20u);
}

TEST_CASE("jobs: 句柄失效语义（Null/越界/代际失配 → Ok 已完成语义）", "[jobs][boundary]") {
  ResetSharedState();
  CHECK(Wait(JobHandle::Null(), 0) == kErrorOk);           // IsValid=false → Ok
  CHECK(Wait(JobHandle{0xFFFFFFFFu, 1u}, 0) == kErrorOk);  // index=INVALID → Ok
  CHECK(Wait(JobHandle{99999u, 1u}, 0) == kErrorOk);       // 越界（≥kMaxNodes）→ Ok

  ScopedJobs jobs(1);
  REQUIRE(jobs.ok());
  // 新鲜节点 0 代际 = 1（jobs_core.cpp JobInit 初始化口径，internal 假设注记）
  // → 代际失配句柄按「已回收复用 = 原任务已终结」返回 Ok（jobs_api.cpp:112-114）
  CHECK(Wait(JobHandle{0u, 0x7FFFFFFFu}, 0) == kErrorOk);
}

TEST_CASE("jobs: 节点池耗尽 → Null 句柄（边界，kMaxNodes=2048 internal 上界）",
          "[jobs][boundary]") {
  ResetSharedState();
  ScopedJobs jobs(4);
  REQUIRE(jobs.ok());

  // 未完成任务体：等门/取消/自身 6s 兜底截止（有界）
  std::vector<JobHandle> handles;
  handles.reserve(2600);
  bool sweep_timeout = false;
  const auto dl = Deadline(10.0);
  JobDesc spin{};
  spin.fn = [](JobContext& ctx) { SpinUntilGateOrCancel(ctx, 6.0); };
  spin.tag = "pool-spin";
  while (handles.size() < 2600u) {
    if (PastDeadline(dl)) {
      sweep_timeout = true;
      break;
    }
    const JobHandle h = Submit(spin);
    if (!h.IsValid()) {
      break; // 节点池耗尽（有界清扫后仍无空位）→ Null + Warn
    }
    handles.push_back(h);
  }
  REQUIRE(!sweep_timeout);
  REQUIRE(!handles.empty());
  CHECK(handles.size() >= 2048u); // 节点池上界前必有空位；上界处开始返回 Null
  CHECK(handles.size() < 2600u);  // 确实触达耗尽（而非循环上界自然结束）

  g_gate.store(true, std::memory_order_release); // 放行全部 spin 任务
  CHECK(WaitAll(handles, 15000) == kErrorOk);    // 全部完成（15s 有界）
  // 耗尽释放后 Submit 恢复正常（节点复用/代际递增路径）
  JobDesc post{};
  post.fn = [](JobContext&) { g_counter.fetch_add(1, std::memory_order_relaxed); };
  const JobHandle hpost = Submit(post);
  CHECK(hpost.IsValid());
  CHECK(Wait(hpost, 2000) == kErrorOk);
}

TEST_CASE("jobs: 反向依赖边 32 上界溢出回滚 Null（边界，kMaxDependents=32 internal）",
          "[jobs][boundary]") {
  ResetSharedState();
  ScopedJobs jobs(2);
  REQUIRE(jobs.ok());

  JobDesc root{};
  root.fn = [](JobContext& ctx) { SpinUntilGateOrCancel(ctx, 10.0); };
  root.tag = "dep-root";
  const JobHandle hr = Submit(root);
  REQUIRE(hr.IsValid());

  // 恰 32 个依赖者：全部成功登记
  std::vector<JobHandle> kids;
  kids.reserve(33);
  bool reg_timeout = false;
  const auto dl = Deadline(10.0);
  for (u32 i = 0; i < 32u; ++i) {
    if (PastDeadline(dl)) {
      reg_timeout = true;
      break;
    }
    const std::array<JobHandle, 1> dep{hr};
    JobDesc kid{};
    kid.fn = [](JobContext&) { g_counter.fetch_add(1, std::memory_order_relaxed); };
    kid.deps = std::span<const JobHandle>(dep);
    kid.tag = "kid";
    const JobHandle hk = Submit(kid);
    REQUIRE(hk.IsValid());
    kids.push_back(hk);
  }
  REQUIRE(!reg_timeout);

  // 第 33 个依赖者：反向边溢出 → 整体回滚 → Null（jobs_api.cpp:292-306）
  const std::array<JobHandle, 1> dep{hr};
  JobDesc extra{};
  extra.fn = [](JobContext&) { g_counter.fetch_add(1, std::memory_order_relaxed); };
  extra.deps = std::span<const JobHandle>(dep);
  extra.tag = "overflow";
  CHECK(!Submit(extra).IsValid());
  CHECK(!Submit(extra).IsValid()); // 持续拒绝

  g_gate.store(true, std::memory_order_release);
  kids.push_back(hr);
  CHECK(WaitAll(kids, 10000) == kErrorOk); // root + 32 kids 全部完成
}

// =============================================================================
// 并发
// =============================================================================

TEST_CASE("jobs: 高并发 Submit 无丢失（8 线程缩减口径 8x2000，注记-1）",
          "[jobs][concurrency]") {
  ResetSharedState();
  ScopedJobs jobs(4);
  REQUIRE(jobs.ok());

  constexpr u32 kThreads = 8;
  constexpr u32 kPerThread = 2000; // 详设 §8 口径 10^6/线程超时限，等比缩减
  std::vector<std::vector<JobHandle>> per_thread(kThreads);
  std::vector<std::thread> producers;
  producers.reserve(kThreads);
  for (u32 t = 0; t < kThreads; ++t) {
    producers.emplace_back([t, &per_thread] {
      per_thread[t].reserve(kPerThread);
      const auto dl = Deadline(15.0);
      for (u32 i = 0; i < kPerThread; ++i) {
        if (PastDeadline(dl)) { // 截止超时置失败标志后退出（禁无限循环）
          g_submit_loop_timeout.store(true, std::memory_order_release);
          return;
        }
        JobDesc d{};
        d.fn = [](JobContext&) { g_counter.fetch_add(1, std::memory_order_acq_rel); };
        d.tag = "burst";
        const JobHandle h = Submit(d);
        if (!h.IsValid()) { // 无丢失口径：句柄不允许 Null
          g_submit_loop_timeout.store(true, std::memory_order_release);
          return;
        }
        per_thread[t].push_back(h);
      }
    });
  }
  for (auto& th : producers) {
    th.join();
  }
  REQUIRE(!g_submit_loop_timeout.load(std::memory_order_acquire));

  std::vector<JobHandle> all;
  all.reserve(kThreads * kPerThread);
  for (auto& v : per_thread) {
    all.insert(all.end(), v.begin(), v.end());
  }
  CHECK(all.size() == static_cast<size_t>(kThreads) * kPerThread);
  const auto dl = Deadline(20.0);
  CHECK(WaitAll(all, 18000) == kErrorOk); // 18s 有界共享截止
  CHECK(g_counter.load(std::memory_order_acquire) == kThreads * kPerThread); // 无丢失
  CHECK(!PastDeadline(dl));
}

TEST_CASE("jobs: 4 线程 fork/join 往返基准（缩减口径，宽容上界，注记-1）",
          "[jobs][concurrency][benchmark]") {
  ResetSharedState();
  ScopedJobs jobs(4);
  REQUIRE(jobs.ok());

  constexpr u32 kThreads = 4;
  constexpr u32 kRoundTripsPerThread = 250; // 合计 1000 次往返
  std::atomic<bool> wait_timeout{false};
  const auto t0 = Clock::now();
  std::vector<std::thread> bench;
  bench.reserve(kThreads);
  for (u32 t = 0; t < kThreads; ++t) {
    bench.emplace_back([&wait_timeout] {
      const auto dl = Deadline(20.0); // 线程级截止（超时置失败标志）
      for (u32 i = 0; i < kRoundTripsPerThread; ++i) {
        if (PastDeadline(dl)) {
          wait_timeout.store(true, std::memory_order_release);
          return;
        }
        JobDesc d{};
        d.fn = [](JobContext&) { g_counter.fetch_add(1, std::memory_order_acq_rel); };
        d.tag = "rt";
        const JobHandle h = Submit(d);
        if (!h.IsValid() || Wait(h, 2000) != kErrorOk) {
          wait_timeout.store(true, std::memory_order_release);
          return;
        }
      }
    });
  }
  for (auto& th : bench) {
    th.join();
  }
  const double total = ElapsedSince(t0);
  REQUIRE(!wait_timeout.load(std::memory_order_acquire));
  CHECK(g_counter.load(std::memory_order_acquire) == kThreads * kRoundTripsPerThread);

  const double avg_us_per_roundtrip =
      total * 1e6 / static_cast<double>(kThreads * kRoundTripsPerThread);
  UNSCOPED_INFO("fork/join 往返均值（4 线程并行口径）: " << avg_us_per_roundtrip << " us");
  // 宽容上界（CI 抖动防误报）：严格 <10µs 预算（详设 §6 父 §6 M0 验收）归独立
  // 基准验收，不在功能测试内断言（注记-1）。
  CHECK(avg_us_per_roundtrip < 1000.0);
  CHECK(total < 20.0); // 整体截止
}

// =============================================================================
// 契约 / 查询面
// =============================================================================

TEST_CASE("jobs: IsInWorkerThread 口径（worker=true / inline=false / 主线程=false）",
          "[jobs][contract]") {
  ResetSharedState();
  CHECK(!IsInWorkerThread()); // 未初始化主线程

  // inline 模式（workerCount=1，主线程逻辑参与位）：主线程执行回调 → 仍为 false
  {
    ScopedJobs jobs(1);
    REQUIRE(jobs.ok());
    JobDesc d{};
    d.fn = [](JobContext&) {
      g_inline_ctx_flag.store(IsInWorkerThread(), std::memory_order_release);
    };
    const JobHandle h = Submit(d);
    REQUIRE(h.IsValid());
    CHECK(Wait(h, 1000) == kErrorOk);
    CHECK(!g_inline_ctx_flag.load(std::memory_order_acquire));
    CHECK(!IsInWorkerThread());
  }
  // worker 模式：Job 内嵌套 Wait 合法性检查用（§2）→ worker 线程内为 true
  {
    ScopedJobs jobs(2);
    REQUIRE(jobs.ok());
    JobDesc d{};
    d.fn = [](JobContext&) {
      g_worker_ctx_flag.store(IsInWorkerThread(), std::memory_order_release);
    };
    const JobHandle h = Submit(d);
    REQUIRE(h.IsValid());
    CHECK(Wait(h, 1000) == kErrorOk);
    CHECK(g_worker_ctx_flag.load(std::memory_order_acquire));
    CHECK(!IsInWorkerThread()); // 主线程始终 false
  }
}

TEST_CASE("jobs: THR-R08 Wait 必填超时参数签名级编译验证", "[jobs][contract]") {
  // Wait 无默认值：单参调用不可行（签名级编译验证，详设 §8 契约行）
  static_assert(!std::is_invocable_v<decltype(&Wait), JobHandle>,
                "THR-R08：Wait timeout_ms 必填（无默认值）");
  static_assert(std::is_invocable_v<decltype(&Wait), JobHandle, u32>,
                "Wait(JobHandle, u32) 合法调用面");
  static_assert(!std::is_invocable_v<decltype(&Submit), const JobDesc&, u32>,
                "Submit 无多余参数面");
  static_assert(std::is_invocable_v<decltype(&WaitAll), std::span<const JobHandle>, u32>,
                "WaitAll(span, u32) 合法调用面");
  CHECK(true);
}

// =============================================================================
// DEBUG 断言陷阱段（独立编译 + 逐用例名过滤运行；见文件头运行说明 3）
// =============================================================================
#if defined(JOBS_TEST_ASSERT_TRAP)

namespace {

// trap 链回调：达深度 64 的节点再 Sub → 深度 65 > 64 → DEBUG KASSERT abort（§5）。
const std::function<void(JobContext&)> g_chain_trap_fn = [](JobContext& ctx) {
  const u32 my = g_chain_seq.fetch_add(1, std::memory_order_acq_rel);
  if (my < 64u) {
    JobDesc child{};
    child.fn = g_chain_trap_fn;
    child.tag = "chain-trap";
    const JobHandle ch = ctx.Sub(child);
    g_chain_valid[my].store(ch.IsValid(), std::memory_order_release);
    if (ch.IsValid()) {
      (void)Wait(ch, 500);
    }
  } else {
    JobDesc child{};
    child.fn = g_chain_trap_fn;
    child.tag = "chain-overflow";
    (void)ctx.Sub(child); // 深度 65 超上限 → KASSERT abort（期望不可达下行）
    CHECK(false);         // 可达 = 深度断言未触发（trap 失败可见）
  }
};

} // namespace

TEST_CASE("trap: JobContext::Sub fork 深度超 64（详设 §5 DEBUG 断言）", "[jobs][trap]") {
  ResetSharedState();
  ScopedJobs jobs(1);
  REQUIRE(jobs.ok());
  JobDesc root{};
  root.fn = g_chain_trap_fn;
  root.tag = "chain-trap-root";
  const JobHandle hr = Submit(root);
  REQUIRE(hr.IsValid());
  (void)Wait(hr, 2000); // 链推进至深度 64 节点 → abort
}

TEST_CASE("trap: JobInit workerCount=0 越界 KASSERT 钳位（详设 §8 边界）", "[jobs][trap]") {
  (void)JobShutdown(); // 自持状态
  (void)JobInit(0);    // 越界 → KASSERT abort（DEBUG）
  CHECK(false);        // 期望不可达
}

TEST_CASE("trap: JobInit workerCount=17 越界 KASSERT 钳位（详设 §8 边界）", "[jobs][trap]") {
  (void)JobShutdown();
  (void)JobInit(17); // 越界（>kMaxWorkers=16）→ KASSERT abort（DEBUG）
  CHECK(false);
}

TEST_CASE("trap: Submit 空 fn 拒绝（详设 §2 DEBUG 断言）", "[jobs][trap]") {
  ResetSharedState();
  ScopedJobs jobs(1);
  REQUIRE(jobs.ok());
  JobDesc d{}; // fn 为空
  (void)Submit(d); // KASSERT abort（DEBUG）
  CHECK(false);
}

TEST_CASE("trap: 嵌套 Wait 全 worker 阻塞死锁断言（详设 §5 DEBUG 违规断言）",
          "[jobs][trap]") {
  ResetSharedState();
  // JobInit(2) = 1 个 worker：worker 在 j1 内嵌套 Wait(j2)，j2 Pending（deps{j1}
  // 永不满足）→ waiting_workers==thread_count && scheduled==0 && active>0 → KASSERT
  ScopedJobs jobs(2);
  REQUIRE(jobs.ok());
  JobDesc j1{};
  j1.fn = [](JobContext&) {
    const auto dl = Deadline(3.0);
    while (!g_t5_ready.load(std::memory_order_acquire) && !PastDeadline(dl)) {
      std::this_thread::yield();
    }
    (void)Wait(g_t5_h2, 5000); // j2 永不满足 → 全 worker 阻塞 → 断言 abort
  };
  j1.tag = "deadlock-j1";
  const JobHandle h1 = Submit(j1);
  REQUIRE(h1.IsValid());
  const std::array<JobHandle, 1> dep{h1};
  JobDesc j2{};
  j2.fn = [](JobContext&) {};
  j2.deps = std::span<const JobHandle>(dep);
  j2.tag = "deadlock-j2";
  g_t5_h2 = Submit(j2);
  g_t5_ready.store(true, std::memory_order_release);
  // DEBUG：worker 在嵌套 Wait 处 abort（进程终止，下行不可达）。
  // 若断言未触发（口径漂移），有界等待后正常收尾使失败可见。
  const auto dl = Deadline(5.0);
  while (!PastDeadline(dl)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  (void)JobShutdown();
  CHECK(false); // 可达 = 死锁断言未触发（trap 失败可见）
}

#endif // JOBS_TEST_ASSERT_TRAP
