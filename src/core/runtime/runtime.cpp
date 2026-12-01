// =============================================================================
// Core/runtime 叶子实现：Core::Init/Shutdown/BeginFrame/EndFrame 编排唯一落点
// 唯一真值 = docs/core/runtime_detailed_design.md（v1.2，已冻结落卷 2026-11-29）
// 契约锚点：详设 §4.1 初始化时序 / §4.2 每帧更新 / §4.3 关停（v1.2 两段 join +
//           ProcessTerminate(3) 进程级终止兜底）/ §4.4 四大入口最小 catch-all
//           （RT-4 已放行 A 口径）/ §5 失败表；
//           C-ARB-3（-fno-exceptions 平台错误码路径编译验证）/ C-ARB-6
//           （ioThreadQuota 配额透传）。
// 实现注记（internal 选择，不改对外契约）：
//   - 全局生命周期状态 = 函数内 static 单例（namespace 级），[Game] 单线程
//     访问（DEBUG 断言）；Game 线程 FrameArena 以 std::optional 在 Init 期
//     （Game 线程）构造——FrameArena 构造线程即绑定线程（memory §3.4），
//     Init 期创建可纳入失败归因与逆序回滚路径（§5「Init 失败逐叶归因」）。
//   - 关停序细节：CrashReporterShutdown 编排于 GeneralHeapSelfCheck 之前——
//     打点缓冲经 MemFree 归还，必须先于 heap 销毁（memory §4.4「返回后 heap
//     随即销毁」两叶销毁时序契约；详设 §4.3 列表「diag 最后卸载」指信号处理
//     器卸载在 diag 叶内部步骤中最末，heap 销毁为全 Core 最末的内存侧动作）。
//   - 关停兜底：JobShutdown 返回 Err = 两段 join 未确认线程退出——按详设
//     §4.3 v1.2 本叶不再返回：记 Fatal 日志 → platform 叶 ProcessTerminate(3)
//     进程级终止（App §4.5 登记的唯一入口调用方之一；detach 废止口径）。
//   - catch-all：try/catch 段仅存在于四大入口，且以
//     __cpp_exceptions/_CPPUNWIND 宏守卫——-fno-exceptions 平台整段编译期
//     剔除（UE 方向口径：引擎代码不抛异常，错误走返回值/错误码通道）。
// =============================================================================

#include "core/runtime.hpp"

#include "core/diag.hpp"
#include "core/eventbus.hpp"
#include "core/jobs.hpp"
#include "core/platform.hpp"

#include <atomic>
#include <cstdlib>
#include <optional>
#include <thread>

namespace engine::core {

namespace {

// ---- internal 占位错误码（Init 重复/Game Arena 失败路径；memory kErrorMemoryInfra=
//      0x0014 / jobs kJobsError* 段先例同构——正式登记走父详设 §2.2 guardian 闸门，
//      非新段私设；Init 子系统失败归因优先透传上游 r.error 原码）--------------
constexpr ErrorCode kErrorRuntimeInfra = 0x0016u;

// ---- 全局生命周期状态（详设 §3；[Game] 单线程访问，DEBUG 断言）---------------
struct RuntimeState {
    std::atomic<bool> initialized{false};
    std::thread::id game_thread;       // Init 期绑定（[Game] 基准）
    EngineConfig config{};             // Init 后持有副本（纯值 POD，§3）
    std::optional<FrameArena> game_arena; // Game 线程 Arena（§4.2 本叶编排项）
    f32 time_scale = 1.0f;             // timeScale 当前值（SetTimeScale 更新）
    u64 frame_index = 0;               // 帧序号（自 1 起）
    f64 elapsed = 0.0;                 // 未缩放累计时长（单调不减）
    f64 last_frame_seconds = 0.0;      // 上一帧时钟采样（NowSeconds 单调口径）
};

RuntimeState& State() noexcept {
    static RuntimeState state;
    return state;
}

// [Game] 入口的 DEBUG 线程/生命周期断言（DEBUG-only 口径；RELEASE 由调用点
// 防御分支兜底——详设 §5「BeginFrame 前调用（未 Init）：DEBUG 断言」）。
void DebugCheckGame(const RuntimeState& s, const char* api) {
#ifndef NDEBUG
    KASSERT(s.initialized.load(std::memory_order_relaxed),
            "{} 于未 Init/已关停状态调用（详设 §3/§5：Core 子系统不可用）", api);
    KASSERT(std::this_thread::get_id() == s.game_thread,
            "{} 必须在 [Game] 主控线程调用（详设 §2 线程标注，THR-R01）", api);
#else
    (void)s;
    (void)api;
#endif
}

// ---- §4.1 初始化实现（catch-all 内层；返回码逐子系统归因）--------------------
Result<void> InitImpl(const EngineConfig& config) {
    RuntimeState& s = State();
#ifndef NDEBUG
    // DEBUG 断言口径；RELEASE Minimal（KESTREL_ASSERT_LEVEL 默认 1）下由下方
    // 防御分支返 kErrorRuntimeInfra（详设 §5「重复 Init 拒绝」双档语义：
    // DEBUG=断言 / RELEASE=错误码，eventbus 叶先例同构）——无包夹时 RELEASE
    // Minimal 档 KASSERT 先于错误码路径 abort，违背用例预期。
    KASSERT(!s.initialized.load(std::memory_order_acquire), "Core::Init 重复调用（详设 §5）");
#endif
    if (s.initialized.load(std::memory_order_acquire)) {
        return MakeErr<void>(kErrorRuntimeInfra, "Core::Init 重复调用（幂等拒绝）");
    }
    s.game_thread = std::this_thread::get_id();
    s.config = config;

    // 1. base_types：日志后端就绪（logLevel；文件后端未配置，失败仅降级控制台
    //    ——非 Fatal，详设 §5）。
    (void)LogInit(config.logLevel);

    // 2. memory：GeneralHeap 就绪（含 16MB 应急分区预扣固化，MEM-3 已放行口径）；
    //    失败 = 基础设施不可用（唯一 Fatal 路径归因）。时序注记：须先于 diag
    //    储备登记（memory↔diag 两叶接口时序契约 DG-5+MEM-3：GeneralHeapInit
    //    预扣固化 → diag 储备登记 → CrashReporterInstall）。
    if (Result<void> r = GeneralHeapInit(config.allocProfile); r.IsErr()) {
        LogShutdown(); // 逆序回滚已启动子系统（RT-5 取候选 A 口径）
        return MakeErr<void>(r.error, "Core::Init：GeneralHeap 就绪失败（基础设施不可用，详设 §4.1）");
    }

    // 3. diag：应急储备登记 → CrashReporterInstall（先于 jobs 启动——worker
    //    崩溃覆盖用例，详设 §8 编排顺序组；安装后信号上下文 ReserveEmergency
    //    = O(1) 划拨零分配零锁）。
    CrashReserveRegister();
    CrashReporterInstall();

    // 4. platform：Paths 惰性定位预热（EngineRoot 等；时钟基元无状态无需编排）。
    (void)Paths::EngineRoot();

    // 5. eventbus：注册表清空 + 跨线程队列容量构造（EB-5 口径默认 1000，与
    //    本叶告警阈值一致）。
    EventBusInit();

    // 6. jobs：JobInit(workerCount)——最后启动（diag 安装已覆盖 worker 崩溃，
    //    详设 §4.1）；失败 = 基础设施不可用（原码透传归因）。
    //    workerCount 越界由编排层先行钳位 [1,16]（runtime.hpp §2 契约注记）——
    //    jobs 叶 JobInit 对越界入参为 DEBUG KASSERT abort 口径（详设 §8 边界），
    //    编排层透传 0 会把「配置越界」升级为进程终止；钳位后 WorkerCount()
    //    返回钳位值（jobs 叶语义不变）。
    u32 worker_count = config.workerCount;
    if (worker_count < 1) {
        worker_count = 1;
    } else if (worker_count > 16) {
        worker_count = 16; // jobs internal kMaxWorkers（父 §6 ≤16 核假设）
    }
    if (Result<void> r = JobInit(worker_count); r.IsErr()) {
        EventBusShutdown();
        CrashReporterShutdown();
        (void)GeneralHeapSelfCheck(); // 残留自检 + heap 销毁 + 应急核销（§4.4）
        LogShutdown();
        return MakeErr<void>(r.error, "Core::Init：JobInit 失败（基础设施不可用，详设 §4.1）");
    }

    // 7. Game 线程 FrameArena 就绪（详设 §4.2「本叶仅编排 Game 线程项」；
    //    worker 线程本地 Arena 由 jobs 叶自管，容量为其 internal 参数）。
    s.game_arena.emplace(); // Game 线程构造 = 绑定线程（memory §3.4 单线程约束）
    if (!s.game_arena->Init(config.arenaSizes.gameThreadBytes)) {
        (void)JobShutdown();
        EventBusShutdown();
        CrashReporterShutdown();
        (void)GeneralHeapSelfCheck();
        LogShutdown();
        return MakeErr<void>(kErrorRuntimeInfra,
                             "Core::Init：Game 线程 FrameArena 就绪失败（基础设施不可用）");
    }

    // 帧时钟初始化（首个 BeginFrame 的 delta 自 Init 完成时刻起算）。
    s.time_scale = 1.0f;
    s.frame_index = 0;
    s.elapsed = 0.0;
    s.last_frame_seconds = NowSeconds();
    s.initialized.store(true, std::memory_order_release);
    Log(LogLevel::Info, "core.runtime",
        "Core::Init 完成（workerCount={} gameArena={}B ioThreadQuota={}）",
        config.workerCount, config.arenaSizes.gameThreadBytes, config.ioThreadQuota);
    return MakeOk();
}

// ---- §4.3 关停实现（catch-all 内层；非 noexcept——异常须可达外层边界拦截）----
void ShutdownImpl() {
    RuntimeState& s = State();
    if (!s.initialized.load(std::memory_order_acquire)) {
        // 幂等安全（详设 §5「Shutdown 后再 Shutdown | 幂等安全」）；未 Init 调用
        // 同为契约外使用，Warn 不升级。
        Log(LogLevel::Warn, "core.runtime", "Core::Shutdown 于未 Init/已关停状态调用——幂等返回");
        return;
    }

    // 1. jobs：两段有界 join（5s 等待活动 Job → 超时项 Cancelled 广播；2s join
    //    全部 worker——join 成功 = 线程退出唯一证明，v1.2 detach 废止）。
    //    失败（仍有 worker 未退出）= 本叶不再返回：记 Fatal 日志 → platform 叶
    //    ProcessTerminate(3) 进程级终止（详设 §4.3 v1.2 逐字口径；App §4.5
    //    登记的唯一入口调用方之一）。join 未确认前严禁继续后续步（eventbus
    //    清空与 diag/memory 析构将与 worker 构成数据竞态）。
    if (Result<void> r = JobShutdown(); r.IsErr()) {
        Log(LogLevel::Fatal, "core.runtime",
            "JobShutdown Err code={:#x}——worker 未全部退出，进程级终止兜底（详设 §4.3 v1.2）",
            r.error);
        ProcessTerminate(3); // [[noreturn]]（Log Fatal 通常已先行终止；显式调用
                             // 为详设逐字契约兜底，防日志后端降级路径绕过）
    }

    // 2. eventbus：拒绝新订阅 → 清空队列（仅 jobs join 确认后执行，详设 §4.3）。
    EventBusShutdown();

    // 3. Game 线程 FrameArena：Reset + Shutdown（memory §4.4「各线程自负责」的
    //    Game 线程项；Reset 回收溢出链表，Shutdown 释放基础块）。
    if (s.game_arena.has_value()) {
        s.game_arena->Reset();
        s.game_arena->Shutdown();
        s.game_arena.reset();
    }

    // 4. diag：打点缓冲统一回收 + 信号处理器卸载——必须先于 heap 销毁（缓冲经
    //    MemFree 归还；详设 §4.3 步骤序在两叶 §4.4 销毁时序契约下收口）。
    CrashReporterShutdown();

    // 5. memory：MemTag 逐项残留自检（非零残留 Error 日志，不阻塞退出）+ 应急
    //    归还核销 + GeneralHeap 销毁。
    (void)GeneralHeapSelfCheck();

    // 6. base_types：日志 flush 后关闭（全程最末——残留自检与关停诊断可观测；
    //    base_types 头对编排时机无约束，取诊断优先口径）。
    LogShutdown();

    s.initialized.store(false, std::memory_order_release);
}

// ---- §4.2 帧起点实现（catch-all 内层）----------------------------------------
FrameTime BeginFrameImpl() {
    RuntimeState& s = State();
    DebugCheckGame(s, "BeginFrame");
    if (!s.initialized.load(std::memory_order_acquire)) {
        return FrameTime{}; // Off 档防御路径（契约外使用的零副作用兜底）
    }

    // [同步点 S0] 派发上一帧累积跨线程 Publish；单帧 ≤1000 事件告警阈值判定
    // （告警落本叶，防 eventbus→diag 成环；RT-2 未落定 = 固定阈值父口径）。
    const u32 dispatched = DispatchPending();
    if (dispatched > kMaxEventsPerFrame) {
        Log(LogLevel::Warn, "core.runtime",
            "单帧派发事件 {} 超阈值 {}——事件风暴告警（非阻断；上游发布方治理，详设 §5）",
            dispatched, kMaxEventsPerFrame);
    }

    // timeScale/delta 更新（NowSeconds 单调 steady 口径，PLT-5 候选 A）。
    const f64 now = NowSeconds();
    f64 unscaled = now - s.last_frame_seconds;
    if (unscaled < 0.0) {
        unscaled = 0.0; // 回绕防御（steady 理论不回绕；契约外时序异常的降级兜底）
    }
    s.last_frame_seconds = now;
    s.elapsed += unscaled;
    ++s.frame_index;
    const f64 scaled = unscaled * static_cast<f64>(s.time_scale);
    return FrameTime{s.frame_index, scaled, unscaled, s.time_scale, s.elapsed};
}

// ---- §4.2 帧末实现（catch-all 内层；非 noexcept——异常须可达外层边界拦截）----
void EndFrameImpl() {
    RuntimeState& s = State();
    DebugCheckGame(s, "EndFrame");
    if (!s.initialized.load(std::memory_order_acquire)) {
        return; // Off 档防御路径
    }
    // Game 线程 Arena.Reset（O(1)+O(溢出项数)：复位 bump + 统一回收溢出链表，
    // Tag=PerFrame；溢出回收失败经 memory 叶 Error 日志，不阻断帧推进——§5；
    // RT-1 取候选 A：各线程自触发本线程 Arena，本叶仅编排 Game 线程项）。
    if (s.game_arena.has_value()) {
        s.game_arena->Reset();
    }
    // diag 打点缓冲换页触发 + Arena 溢出统计轮询打点（详设 §4.2/§6：两原语
    // 常态开销 ≈0，帧预算份额可忽略）。
    ZonesEndFramePageFlip();
    DiagPollOverflowStats();
}

} // namespace

// ---- §2/§4.4 四大入口（公共边界 catch-all 唯四拦截点，RT-4 已放行 A 口径）----
// 拦截未知异常逃逸 → Fatal 日志 → std::abort()（崩溃报告由 diag SIGABRT 管线
// 承接，C-ARB-3）；-fno-exceptions 平台 try/catch 段经 __cpp_exceptions/
// _CPPUNWIND 宏守卫整段剔除，以错误码路径编译（CI 门禁编译验证口径）。

Result<void> Core::Init(const EngineConfig& config) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
        return InitImpl(config);
    } catch (...) {
        Log(LogLevel::Fatal, "core.runtime", "未知异常逃逸至 Core::Init 边界（API-R04/C-ARB-3）");
        std::abort(); // 双保险（Log Fatal 已在 LogWrite 内终止进程）
    }
#else
    return InitImpl(config); // -fno-exceptions：错误码路径（UE 方向口径）
#endif
}

void Core::Shutdown() noexcept {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
        ShutdownImpl();
    } catch (...) {
        // 关停路径 noexcept 承诺下不可达；catch-all 仅作边界拦截兜底（RT-4 A）。
        Log(LogLevel::Fatal, "core.runtime", "未知异常逃逸至 Core::Shutdown 边界（API-R04/C-ARB-3）");
        std::abort();
    }
#else
    ShutdownImpl();
#endif
}

FrameTime Core::BeginFrame() {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
        return BeginFrameImpl();
    } catch (...) {
        Log(LogLevel::Fatal, "core.runtime", "未知异常逃逸至 BeginFrame 边界（API-R04/C-ARB-3）");
        std::abort();
    }
#else
    return BeginFrameImpl();
#endif
}

void Core::EndFrame() noexcept {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
        EndFrameImpl();
    } catch (...) {
        Log(LogLevel::Fatal, "core.runtime", "未知异常逃逸至 EndFrame 边界（API-R04/C-ARB-3）");
        std::abort();
    }
#else
    EndFrameImpl();
#endif
}

// ---- v1-evolving 只增成员实现 -------------------------------------------------

void Core::SetTimeScale(f32 scale) noexcept {
    RuntimeState& s = State();
#ifndef NDEBUG
    // DEBUG 断言口径；RELEASE Minimal 由钳位分支兜底（详设 §5 非法参数双档
    // 语义：DEBUG=断言 / RELEASE=钳位 0，同 Init 重复调用处理注记）
    KASSERT(scale >= 0.0f, "SetTimeScale 负值（{}）——钳位 0（详设 §5 非法参数口径）", scale);
#endif
    s.time_scale = (scale < 0.0f) ? 0.0f : scale;
}

f32 Core::TimeScale() noexcept {
    return State().time_scale;
}

u32 Core::IoThreadQuota() noexcept {
    return State().config.ioThreadQuota;
}

bool Core::IsInitialized() noexcept {
    return State().initialized.load(std::memory_order_acquire);
}

} // namespace engine::core
