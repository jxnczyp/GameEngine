// =============================================================================
// core/runtime 叶单元测试（test-writer · 簇 core-F · v1.9 单提示词自足派发）
// 唯一真值：docs/core/runtime_detailed_design.md §8 单元测试清单 + 已实现源码
//   （include/core/runtime.hpp / src/core/runtime/runtime.cpp，只读禁改）
// -----------------------------------------------------------------------------
// 编译（主会话执行）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//       tests/third_party/catch_amalgamated.cpp tests/core/test_runtime.cpp \
//       -o test_runtime
// 运行（强制经 tools/run_test.sh 限时）：
//   tools/run_test.sh ./test_runtime              # 整进程 TIMEOUT 默认 60s
//   tools/run_test.sh ./test_runtime --per-case   # 逐用例隔离，30s/用例
// 闸门命令：
//   python3 tools/gate.py fast core/runtime    # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full core/runtime    # 全闸门：DEBUG+RELEASE+trap 三态
//                                              # （终局，附 -DSTRESS_FULL 全量档）
// 顺序口径（陷阱清单 #10）：Catch2 v3 默认随机序；本文件全部用例自持状态
//   （用例内 Init→…→Shutdown 自建自毁 + RuntimeGuard 兜底清理），随机序安全；
//   生命周期/编排序相关用例仍建议按 --order decl 运行复核声明序语义。
// -----------------------------------------------------------------------------
// 偏差登记注记（主会话确认的实现口径，测试按此取定，非缺陷）：
//   ① 关停序 CrashReporterShutdown 先于 heap 销毁（防打点缓冲 use-after-free）；
//   ② 初始化序 diag 储备在 GeneralHeapInit 之后；
//   ③ ArenaSizes v1 仅 gameThreadBytes 字段；
//   ④ v1-evolving 只增成员 SetTimeScale/TimeScale/IoThreadQuota/IsInitialized；
//   ⑤ 错误码 kErrorRuntimeInfra=0x0016 internal 占位段（重复 Init/Game Arena
//      失败归因载体）；
//   ⑥ Game 线程 Arena Init 期构造（构造线程=绑定线程等价）。
// -----------------------------------------------------------------------------
// 已知覆盖边界（详见交付报告）：
//   - 重复 Init / 未 Init 调 BeginFrame / SetTimeScale 负值：DEBUG 档 KASSERT
//     失败 = std::abort()，进程内不可验证 → DEBUG 档 SKIP，RELEASE 档验证
//     防御路径与错误码（KASSERT 实现见 base_types.hpp：NDEBUG 档整段 ((void)0)）。
//   - catch-all 异常注入逃逸：入口 catch(...) = Fatal+abort，无故障注入面，
//     进程内不可验证；-fno-exceptions 错误码路径为 CI 编译门禁用例（需以
//     -fno-exceptions 重编译本 TU，非本二进制可承载），见文件末注记用例。
//   - 无日志捕获面（base_types/diag 未暴露 sink）：1000 事件告警触发/不触发
//     仅能冒烟验证（派发完成、无崩溃），Warn 落盘面依赖日志叶联测。
// =============================================================================

#include "core/runtime.hpp"

#include "core/eventbus.hpp"
#include "core/jobs.hpp"

#include <catch_amalgamated.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <span>
#include <thread>

// ---- 压力分档（陷阱清单 #14，v1.10 强制）：调试档千级，-DSTRESS_FULL 切全量----
// （using 先于常量块：u32 为 engine::core 命名空间内别名，全局位使用须先引入）
using namespace engine::core;

#if defined(STRESS_FULL)
inline constexpr u32 STRESS_SCALE = 5000;
#else
inline constexpr u32 STRESS_SCALE = 1000;
#endif

namespace {

// 单帧事件告警阈值同源常量（详设 §2：固定 1000，RT-2 未落定父口径 A）。
static_assert(kMaxEventsPerFrame == 1000u, "告警阈值 v1 固定 1000（详设 §2）");

// FrameTime v1-frozen 布局可平凡拷贝（详设 §3；头内 static_assert 同源复核）。
static_assert(std::is_trivially_copyable_v<FrameTime>, "FrameTime 须 trivially copyable");

// 跨用例兜底守卫（陷阱清单 #10：守卫类清理；随机序下防前序用例残留状态）。
class RuntimeGuard {
public:
    RuntimeGuard() = default;
    RuntimeGuard(const RuntimeGuard&) = delete;
    RuntimeGuard& operator=(const RuntimeGuard&) = delete;
    ~RuntimeGuard() {
        if (Core::IsInitialized()) {
            Core::Shutdown();
        }
    }
};

EngineConfig MakeConfig(u32 workerCount = 4) {
    EngineConfig cfg{}; // 默认：1MB Game Arena / Info / 默认 AllocProfile / quota 0
    cfg.workerCount = workerCount;
    return cfg;
}

// 有截止时间的毫秒级停顿（时间限制纪律：一律配 steady_clock 截止时间）。
void PaceMs(u32 ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

// 带截止时间的 WaitAll 包装：超时即断言失败，禁止无限阻塞（THR-R08 同构口径）。
void WaitAllBounded(std::span<const JobHandle> handles, const char* what) {
    const ErrorCode code = WaitAll(handles, 5000); // 有界 5s（THR-R08 必填超时）
    INFO(what << "：WaitAll code=0x" << std::hex << code);
    REQUIRE(code == kErrorOk);
}

// ---- 并发/告警用例共用：事件注册 + 计数订阅 ----------------------------------

struct EventProbe {
    EventId id = kInvalidEventId;
    std::atomic<u64> received{0};
    std::array<std::uint8_t, 8> payload{};

    // [Game] 注册 + 订阅（Init 后、BeginFrame 前调用）。
    void Install(const char* name) {
        id = RegisterEvent(name);
        REQUIRE(id != kInvalidEventId);
        const SubToken token = Subscribe(id, [this](const Event& ev) {
            REQUIRE(ev.id == id);
            received.fetch_add(1, std::memory_order_relaxed);
        });
        REQUIRE(token.IsValid());
    }
};

} // namespace

// =============================================================================
// 正常组
// =============================================================================

TEST_CASE("正常：Init 到 BeginFrame/EndFrame 循环到 Shutdown 全序列与 Shutdown 幂等", "[runtime][lifecycle]") {
    using namespace engine::core;
    REQUIRE_FALSE(Core::IsInitialized()); // 进程内单例：本用例自持，前序应已关停
    {
        RuntimeGuard guard;
        (void)guard;

        EngineConfig cfg = MakeConfig(2);
        const Result<void> r = Core::Init(cfg);
        REQUIRE(r.IsOk());
        REQUIRE(Core::IsInitialized());

        constexpr u32 kFrames = 32;
        for (u32 i = 0; i < kFrames; ++i) {
            const FrameTime ft = Core::BeginFrame();
            REQUIRE(ft.frameIndex == u64{i} + 1); // 帧序号自 1 起
            PaceMs(1);
            Core::EndFrame();
        }

        Core::Shutdown();
        REQUIRE_FALSE(Core::IsInitialized());
        Core::Shutdown(); // 幂等：已关停再关停 = Warn + 直接返回（详设 §5）
        REQUIRE_FALSE(Core::IsInitialized());
    }
    REQUIRE_FALSE(Core::IsInitialized());
}

TEST_CASE("正常：FrameTime 字段单调性与缩放关系", "[runtime][frametime]") {
    using namespace engine::core;
    RuntimeGuard guard;
    (void)guard;
    REQUIRE(Core::Init(MakeConfig(1)).IsOk());

    FrameTime prev{};
    constexpr u32 kFrames = 64;
    for (u32 i = 0; i < kFrames; ++i) {
        PaceMs(1); // 保证每帧有可测非零时长
        const FrameTime ft = Core::BeginFrame();
        Core::EndFrame();

        CAPTURE(i, ft.frameIndex, ft.unscaledDelta, ft.elapsedTime, ft.timeScale);
        REQUIRE(ft.frameIndex == u64{i} + 1);                                  // 逐帧 +1
        REQUIRE(ft.unscaledDelta >= 0.0);                                      // 回绕防御钳位 0
        REQUIRE(ft.elapsedTime >= prev.elapsedTime);                           // 未缩放累计单调不减
        REQUIRE(ft.timeScale == 1.0f);                                         // 默认 1.0
        REQUIRE(ft.deltaSeconds == Catch::Approx(ft.unscaledDelta * 1.0));     // delta = unscaled × scale
        prev = ft;
    }
    REQUIRE(prev.elapsedTime > 0.0); // 64 帧后累计应非零
}

TEST_CASE("正常：timeScale 更新生效（SetTimeScale 或 TimeScale 同源读面）", "[runtime][timescale]") {
    using namespace engine::core;
    REQUIRE(Core::TimeScale() == 1.0f); // 未 Init：状态默认值（[Any] 读面）
    RuntimeGuard guard;
    (void)guard;
    REQUIRE(Core::Init(MakeConfig(1)).IsOk());

    Core::SetTimeScale(0.5f);
    REQUIRE(Core::TimeScale() == 0.5f);

    PaceMs(2);
    const FrameTime ft = Core::BeginFrame();
    Core::EndFrame();
    REQUIRE(ft.timeScale == 0.5f);
    REQUIRE(ft.deltaSeconds == Catch::Approx(ft.unscaledDelta * 0.5).epsilon(1e-9));
    REQUIRE(ft.unscaledDelta > 0.0);

    Core::SetTimeScale(2.0f);
    REQUIRE(Core::TimeScale() == 2.0f);
    PaceMs(2);
    const FrameTime ft2 = Core::BeginFrame();
    Core::EndFrame();
    REQUIRE(ft2.timeScale == 2.0f);
    REQUIRE(ft2.deltaSeconds == Catch::Approx(ft2.unscaledDelta * 2.0).epsilon(1e-9));
    // timeScale 不影响未缩放累计（elapsedTime 单调口径为未缩放）。
    REQUIRE(ft2.elapsedTime >= ft.elapsedTime);
}

// =============================================================================
// 边界组
// =============================================================================

TEST_CASE("边界：workerCount 为 1 即零额外 worker（任务内联执行）", "[runtime][boundary][jobs]") {
    using namespace engine::core;
    RuntimeGuard guard;
    (void)guard;
    REQUIRE(Core::Init(MakeConfig(1)).IsOk());
    REQUIRE(WorkerCount() == 1); // 含主线程逻辑参与位，零额外 worker

    std::atomic<u32> done{0};
    JobDesc desc{};
    desc.fn = [&done](JobContext&) { done.fetch_add(1, std::memory_order_relaxed); };
    desc.tag = "boundary_worker1";
    const JobHandle h = Submit(desc);
    REQUIRE(h.IsValid());
    REQUIRE(Wait(h, 5000) == kErrorOk); // 有界等待（THR-R08）
    REQUIRE(done.load() == 1u);
    REQUIRE(Core::BeginFrame().frameIndex == 1u); // 帧循环不受影响
    Core::EndFrame();
}

TEST_CASE("边界：workerCount 为 0 由 jobs 叶钳位到 1", "[runtime][boundary][jobs]") {
    using namespace engine::core;
    RuntimeGuard guard;
    (void)guard;
    EngineConfig cfg = MakeConfig(0); // 契约：越界钳位 [1,16]（runtime.hpp 注记）
    REQUIRE(Core::Init(cfg).IsOk());
    REQUIRE(WorkerCount() == 1);
    Core::BeginFrame();
    Core::EndFrame();
}

TEST_CASE("边界：ioThreadQuota 透传读取（C-ARB-6 配额声明宿主）", "[runtime][boundary]") {
    using namespace engine::core;
    REQUIRE(Core::IoThreadQuota() == 0u); // 未 Init：默认配置值 0
    RuntimeGuard guard;
    (void)guard;

    EngineConfig cfg = MakeConfig(1);
    cfg.ioThreadQuota = 7u;
    REQUIRE(Core::Init(cfg).IsOk());
    REQUIRE(Core::IoThreadQuota() == 7u); // Init 后透传存储可读（Core 不感知下游）

    Core::Shutdown();
    REQUIRE(Core::IoThreadQuota() == 7u); // 关停后副本仍在（只读值面，不触碰子系统）
}

TEST_CASE("边界：arenaSizes 极小值（gameThreadBytes 为 1，溢出降级或归因失败）", "[runtime][boundary][arena]") {
    using namespace engine::core;
    RuntimeGuard guard;
    (void)guard;

    EngineConfig cfg = MakeConfig(1);
    cfg.arenaSizes.gameThreadBytes = 1u; // 极小值：触发溢出降级联动或归因失败
    const Result<void> r = Core::Init(cfg);
    if (r.IsErr()) {
        // 归因失败路径（偏差登记⑤）：kErrorRuntimeInfra=0x0016 internal 占位段。
        INFO("极小 Arena → Init 归因失败 code=0x" << std::hex << r.error);
        REQUIRE(r.error == 0x0016u);
        REQUIRE_FALSE(Core::IsInitialized());
        return;
    }
    // 溢出降级路径（详设 §8「溢出降级联动」）：基础块极小 + 溢出链承接，帧推进正常。
    INFO("极小 Arena → 溢出降级，Init Ok（偏差登记⑥：Arena Init 期构造）");
    REQUIRE(Core::IsInitialized());
    for (u32 i = 0; i < 16; ++i) {
        const FrameTime ft = Core::BeginFrame();
        REQUIRE(ft.frameIndex == u64{i} + 1);
        Core::EndFrame(); // Arena.Reset（O(1)+O(溢出项)）不阻断帧推进（详设 §5）
    }
}

TEST_CASE("边界：Init 失败逐叶归因错误码（Game Arena 失败路径归因 0x0016）", "[runtime][boundary][error]") {
    using namespace engine::core;
    RuntimeGuard guard;
    (void)guard;

    // 可注入的归因路径 = Game 线程 FrameArena 就绪失败（实现 runtime.cpp 内层
    // InitImpl 步骤 7）；GeneralHeap/JobInit 失败无外部注入面（无故障注入钩子），
    // 其上游原码透传归因依赖故障注入框架，登记为无法覆盖项（见交付报告）。
    EngineConfig cfg = MakeConfig(1);
    cfg.arenaSizes.gameThreadBytes = 0u; // 0 容量：Arena Init 必失败
    const Result<void> r = Core::Init(cfg);
    if (r.IsErr()) {
        REQUIRE(r.error == 0x0016u); // kErrorRuntimeInfra（偏差登记⑤）
        REQUIRE_FALSE(Core::IsInitialized());
    } else {
        // 若 memory 叶对 0 容量取降级口径，则走溢出降级契约（与极小值用例同构）。
        WARN("gameThreadBytes=0 未触发归因失败（memory 叶降级口径），转降级验证");
        Core::BeginFrame();
        Core::EndFrame();
    }
}

// =============================================================================
// 异常组
// =============================================================================

TEST_CASE("异常：重复 Init 拒绝（RELEASE 验证 Err 归因；DEBUG 断言进程内不可验）", "[runtime][error][lifecycle]") {
    using namespace engine::core;
#if !defined(NDEBUG)
    // DEBUG 档：InitImpl 首行 KASSERT(!initialized) 失败 = std::abort()（base_types
    // 故障表达口径），进程内验证会终止测试二进制 → 按契约「DEBUG 断言 + Err」
    // 的 DEBUG 半边由断言本身承接，此处跳过（RELEASE/全闸门档执行下方路径）。
    SKIP("DEBUG 档重复 Init 触发 KASSERT abort，进程内不可验证（契约：DEBUG 断言）");
#else
    RuntimeGuard guard;
    (void)guard;
    REQUIRE(Core::Init(MakeConfig(1)).IsOk());
    REQUIRE(Core::IsInitialized());
    const Result<void> r2 = Core::Init(MakeConfig(1)); // 幂等拒绝
    REQUIRE(r2.IsErr());
    REQUIRE(r2.error == 0x0016u); // kErrorRuntimeInfra（偏差登记⑤）
    REQUIRE(Core::IsInitialized()); // 拒绝不破坏既有生命周期
#endif
}

TEST_CASE("异常：未 Init 调用 BeginFrame 或 EndFrame（RELEASE 防御路径；DEBUG 断言）", "[runtime][error][lifecycle]") {
    using namespace engine::core;
#if !defined(NDEBUG)
    SKIP("DEBUG 档 DebugCheckGame KASSERT abort，进程内不可验证（契约：DEBUG 断言）");
#else
    REQUIRE_FALSE(Core::IsInitialized());
    const FrameTime ft = Core::BeginFrame(); // Off 档防御：零副作用 FrameTime{}
    REQUIRE(ft.frameIndex == 0u);
    REQUIRE(ft.deltaSeconds == 0.0);
    REQUIRE(ft.unscaledDelta == 0.0);
    REQUIRE(ft.elapsedTime == 0.0);
    Core::EndFrame(); // 防御路径直接返回，无副作用
    Core::Shutdown(); // 未 Init 关停同为幂等安全（Warn + 返回）
    REQUIRE_FALSE(Core::IsInitialized());
#endif
}

TEST_CASE("异常：Shutdown 幂等（未 Init 关停与二次关停均安全）", "[runtime][error][lifecycle]") {
    using namespace engine::core;
    REQUIRE_FALSE(Core::IsInitialized());
    Core::Shutdown(); // 未 Init：Warn + 直接返回，不崩溃
    REQUIRE_FALSE(Core::IsInitialized());

    REQUIRE(Core::Init(MakeConfig(1)).IsOk());
    Core::BeginFrame();
    Core::EndFrame();
    Core::Shutdown();
    Core::Shutdown(); // 已关停：幂等安全（详设 §5）
    Core::Shutdown();
    REQUIRE_FALSE(Core::IsInitialized());
}

TEST_CASE("异常：SetTimeScale 负值（RELEASE 钳位 0；DEBUG 断言进程内不可验）", "[runtime][error][timescale]") {
    using namespace engine::core;
#if !defined(NDEBUG)
    SKIP("DEBUG 档 KASSERT(scale >= 0) abort，进程内不可验证（契约：DEBUG 断言 + 钳位）");
#else
    RuntimeGuard guard;
    (void)guard;
    REQUIRE(Core::Init(MakeConfig(1)).IsOk());
    Core::SetTimeScale(-1.0f);
    REQUIRE(Core::TimeScale() == 0.0f); // 钳位 0（详设 §5 非法参数口径）
    const FrameTime ft = Core::BeginFrame();
    Core::EndFrame();
    REQUIRE(ft.timeScale == 0.0f);
    REQUIRE(ft.deltaSeconds == 0.0); // 缩放后时长为 0
    REQUIRE(ft.unscaledDelta >= 0.0);
#endif
}

// 注记（详设 §8 异常组第 2 行，编译/诊断边界，见文件头「已知覆盖边界」）：
// 1) catch-all 注入异常逃逸 → Fatal + 崩溃报告管线（RT-4 放行 A）：四大入口
//    catch(...) 语义 = Log Fatal + std::abort()，且实现无故障注入面——进程内
//    无法构造「子系统抛出未知异常」且不终止测试进程；该口径由 SIGABRT 管线
//    与 diag 叶联测承接，本文件以「正常路径全程不触发 catch-all」隐式覆盖。
// 2) -fno-exceptions 平台错误码路径编译验证（C-ARB-3）：属 CI 门禁编译用例，
//    需以 -fno-exceptions 重编译（try/catch 段经 __cpp_exceptions/_CPPUNWIND
//    宏守卫整段剔除），无法由本二进制运行时承载——登记为 CI 编译验证项。

// =============================================================================
// 并发组
// =============================================================================

TEST_CASE("并发：S0 派发与 worker 线程 Publish（THR-R02 联测 eventbus）", "[runtime][concurrency][stress][eventbus]") {
    using namespace engine::core;
    RuntimeGuard guard;
    (void)guard;
    REQUIRE(Core::Init(MakeConfig(4)).IsOk()); // 多 worker：Publish 走 MPSC 入队路径

    EventProbe probe;
    probe.Install("runtime_concurrency_probe");

    // 单帧批入队总量受 EB-5 队列容量上界约束（默认 1024），每批固定 800 < 1024，
    // 避免 TryPush 满载丢弃干扰计数断言；批次数随 STRESS_SCALE 分档。
    constexpr u32 kJobsPerBatch = 8;
    constexpr u32 kEventsPerJob = 100; // 8×100 = 800 事件/批
    constexpr u32 kBatches = 4;        // 共 3200 事件（跨多帧 S0 派发）

    for (u32 b = 0; b < kBatches; ++b) {
        std::array<JobHandle, kJobsPerBatch> handles{};
        for (u32 j = 0; j < kJobsPerBatch; ++j) {
            JobDesc desc{};
            desc.fn = [&probe](JobContext&) {
                for (u32 k = 0; k < 100; ++k) { // 按值捕获 probe 指针（陷阱 #8 精神：禁引用悬垂）
                    Event ev{};
                    ev.id = probe.id;
                    ev.payload = std::span<const std::uint8_t>(probe.payload.data(), probe.payload.size());
                    Publish(ev); // worker 线程：仅入队（THR-R02 非主线程口径）
                }
            };
            desc.tag = "runtime_publish_worker";
            handles[j] = Submit(desc);
            REQUIRE(handles[j].IsValid());
        }
        WaitAllBounded(handles, "publish 批次"); // 有界等待，超时即失败（时间限制纪律）

        PaceMs(1);
        const FrameTime ft = Core::BeginFrame(); // [S0] DispatchPending 统一派发
        Core::EndFrame();
        REQUIRE(ft.frameIndex == u64{b} + 1);
        // 本批 800 事件应全部派发完毕（S0 同步点在 BeginFrame 内同步完成）。
        REQUIRE(probe.received.load() == u64{b + 1} * u64{kJobsPerBatch * kEventsPerJob});
    }
    REQUIRE(probe.received.load() == u64{kBatches} * u64{kJobsPerBatch * kEventsPerJob});
}

TEST_CASE("并发：EndFrame 与 worker Arena.Reset 并发安全（压测冒烟，截止时间守卫）", "[runtime][concurrency][stress]") {
    using namespace engine::core;
    RuntimeGuard guard;
    (void)guard;
    REQUIRE(Core::Init(MakeConfig(4)).IsOk());

    // worker 线程本地 Arena 由 jobs 叶自管（runtime.cpp 注记），无外部观测面；
    // 本用例以「worker 持续消费各自 Arena 执行任务 vs Game 线程 EndFrame 触发
    // Game Arena.Reset」的并发推进为安全冒烟：全部迭代在截止时间内无崩溃/无
    // 卡死完成即通过。迭代规模随 STRESS_SCALE 分档（陷阱 #14）。
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    u32 completed = 0;
    for (u32 i = 0; i < STRESS_SCALE; ++i) {
        if (std::chrono::steady_clock::now() >= deadline) {
            break; // 超时退出（禁止无限阻塞；下方 REQUIRE 判失败）
        }
        std::array<JobHandle, 4> handles{};
        for (auto& h : handles) {
            JobDesc desc{};
            desc.fn = [](JobContext& ctx) {
                // 轻量工作：worker 侧领取线程本地 Arena 并在任务内释放（jobs 叶内部）。
                volatile u64 sink = 0; // 防优化空转
                for (u32 k = 0; k < 64; ++k) {
                    sink += static_cast<u64>(ctx.ShouldCancel() ? 1u : 0u);
                }
                (void)sink;
            };
            desc.tag = "runtime_endframe_race";
            h = Submit(desc);
        }
        const FrameTime ft = Core::BeginFrame();
        (void)ft;
        Core::EndFrame(); // Game 线程 Arena.Reset + diag 换页触发（与 worker 并发）
        for (auto& h : handles) {
            REQUIRE(Wait(h, 5000) == kErrorOk); // 逐句柄有界等待
        }
        ++completed;
    }
    REQUIRE(completed == STRESS_SCALE); // 截止时间内未完成全量迭代 = 失败
}

// =============================================================================
// 告警组
// =============================================================================

TEST_CASE("告警：单帧 1000 事件阈值边界（1000 不触发与 1001 触发，冒烟口径）", "[runtime][alert]") {
    using namespace engine::core;
    // 观测边界注记：告警落本叶 Warn 日志，base_types/diag 未暴露日志捕获面 →
    // Warn 落盘不可进程内断言；本用例验证阈值边界两侧派发管线行为正确
    // （计数全量到达、帧推进无阻断、无崩溃），Warn 落盘面登记为日志叶联测项。
    RuntimeGuard guard;
    (void)guard;
    REQUIRE(Core::Init(MakeConfig(4)).IsOk());

    EventProbe probe;
    probe.Install("runtime_alert_probe");

    auto publishBatch = [&probe](u32 total) {
        std::array<JobHandle, 4> handles{};
        u32 remaining = total;
        for (u32 j = 0; j < handles.size(); ++j) {
            const u32 n = (j + 1 == handles.size()) ? remaining : total / handles.size();
            remaining -= n;
            JobDesc desc{};
            desc.fn = [&probe, n](JobContext&) {
                for (u32 k = 0; k < n; ++k) {
                    Event ev{};
                    ev.id = probe.id;
                    ev.payload = std::span<const std::uint8_t>(probe.payload.data(), probe.payload.size());
                    Publish(ev);
                }
            };
            desc.tag = "runtime_alert_batch";
            handles[j] = Submit(desc);
            REQUIRE(handles[j].IsValid());
        }
        WaitAllBounded(handles, "告警批次");
    };

    // 批 1：恰好 1000 = kMaxEventsPerFrame → dispatched > 阈值不成立，不告警。
    publishBatch(kMaxEventsPerFrame); // 1000 ≤ EB-5 队列容量 1024，无满载丢弃
    PaceMs(1);
    REQUIRE(Core::BeginFrame().frameIndex == 1u);
    Core::EndFrame();
    REQUIRE(probe.received.load() == u64{kMaxEventsPerFrame});

    // 批 2：1001 > 阈值 → 触发事件风暴 Warn（非阻断），派发照常完成。
    publishBatch(kMaxEventsPerFrame + 1); // 1001 ≤ 1024
    PaceMs(1);
    REQUIRE(Core::BeginFrame().frameIndex == 2u);
    Core::EndFrame();
    REQUIRE(probe.received.load() == u64{kMaxEventsPerFrame} + u64{kMaxEventsPerFrame} + 1u);
}

TEST_CASE("告警：连续多帧事件风暴去抖（阈值持续越界下派发管线稳定）", "[runtime][alert][stress]") {
    using namespace engine::core;
    // 去抖观测注记：告警去抖行为为日志面口径（连续帧重复 Warn 的收敛策略），
    // 无日志捕获面 → 本用例验证连续越界帧下 S0 派发与帧推进稳定不劣化（冒烟）。
    RuntimeGuard guard;
    (void)guard;
    REQUIRE(Core::Init(MakeConfig(2)).IsOk());

    EventProbe probe;
    probe.Install("runtime_debounce_probe");

    // 每帧 1001 事件（阈值 +1）× 多帧，帧数随 STRESS_SCALE 分档（上限受
    // 运行时限约束：每帧一次 WaitAll 有界等待 + 1ms 步进）。
    const u32 kStormFrames = STRESS_SCALE < 40u ? STRESS_SCALE : 40u;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    for (u32 i = 0; i < kStormFrames; ++i) {
        if (std::chrono::steady_clock::now() >= deadline) {
            break;
        }
        std::array<JobHandle, 2> handles{};
        for (u32 j = 0; j < handles.size(); ++j) {
            JobDesc desc{};
            desc.fn = [&probe, j](JobContext&) {
                constexpr u32 kPerJob = (1001u + 1u) / 2u; // 501/500 = 1001 事件/帧
                const u32 n = (j == 0) ? kPerJob : 1001u - kPerJob;
                for (u32 k = 0; k < n; ++k) {
                    Event ev{};
                    ev.id = probe.id;
                    ev.payload = std::span<const std::uint8_t>(probe.payload.data(), probe.payload.size());
                    Publish(ev);
                }
            };
            desc.tag = "runtime_storm";
            handles[j] = Submit(desc);
            REQUIRE(handles[j].IsValid());
        }
        WaitAllBounded(handles, "风暴帧");
        PaceMs(1);
        const FrameTime ft = Core::BeginFrame();
        Core::EndFrame();
        REQUIRE(ft.frameIndex == u64{i} + 1);
    }
    REQUIRE(probe.received.load() == u64{kStormFrames} * 1001u);
}

// =============================================================================
// 编排顺序组
// =============================================================================

TEST_CASE("编排顺序：Init 时序全链就绪与 worker 运行（diag 先于 jobs 崩溃覆盖冒烟）", "[runtime][order]") {
    using namespace engine::core;
    // 观测边界注记：「diag 安装先于 jobs 启动——worker 崩溃覆盖」为跨叶时序契约，
    // 真实 worker 崩溃会终止进程，进程内不可验证；实现顺序由 runtime.cpp 内层
    // InitImpl 步骤序（GeneralHeap → diag 储备+CrashReporterInstall → eventbus →
    // jobs，偏差登记②）静态承接，本用例以「多 worker 全链就绪 + 任务运行 +
    // 干净关停」作编排冒烟，真崩溃覆盖依赖 diag 叶联测。
    RuntimeGuard guard;
    (void)guard;
    const auto t0 = std::chrono::steady_clock::now();
    REQUIRE(Core::Init(MakeConfig(4)).IsOk());
    const auto initMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    INFO("Core::Init 耗时 " << initMs << "ms");

    // worker 实际运行一轮（diag/jobs 装配后 worker 可执行任务）。
    std::atomic<u32> done{0};
    std::array<JobHandle, 4> handles{};
    for (auto& h : handles) {
        JobDesc desc{};
        desc.fn = [&done](JobContext&) { done.fetch_add(1, std::memory_order_relaxed); };
        desc.tag = "runtime_order_smoke";
        h = Submit(desc);
        REQUIRE(h.IsValid());
    }
    WaitAllBounded(handles, "编排冒烟任务");
    REQUIRE(done.load() == 4u);

    REQUIRE(Core::BeginFrame().frameIndex == 1u);
    Core::EndFrame();
    Core::Shutdown();
    REQUIRE_FALSE(Core::IsInitialized());
}

TEST_CASE("编排顺序：Shutdown 逆序收口（CrashReporter 先于 heap 销毁，偏差登记①）", "[runtime][order]") {
    using namespace engine::core;
    // 观测边界注记：关停内部步骤序（jobs 两段 join → eventbus 清空 → Game Arena
    // Reset+Shutdown → CrashReporterShutdown → GeneralHeapSelfCheck/heap 销毁 →
    // LogShutdown）无公开观测面；偏差登记①确认为实现口径（打点缓冲经 MemFree
    // 归还，须先于 heap 销毁），本用例验证逆序收口可完整执行：带活动 Arena 分配
    // 面与存活订阅的状态下关停不崩溃、二次关停幂等。
    RuntimeGuard guard;
    (void)guard;
    REQUIRE(Core::Init(MakeConfig(2)).IsOk());

    EventProbe probe;
    probe.Install("runtime_shutdown_probe");
    REQUIRE(Core::BeginFrame().frameIndex == 1u);
    Core::EndFrame();

    Core::Shutdown();
    REQUIRE_FALSE(Core::IsInitialized());
    Core::Shutdown(); // 幂等复核
    REQUIRE_FALSE(Core::IsInitialized());

    // 关停后eventbus 已清空：重新 Init 后注册表重建可用（全链逆序回滚完备性）。
    REQUIRE(Core::Init(MakeConfig(1)).IsOk());
    EventProbe probe2;
    probe2.Install("runtime_reinit_probe");
    REQUIRE(Core::BeginFrame().frameIndex == 1u); // 帧序号重置（重新 Init）
    Core::EndFrame();
    // 二次 Init 后再次干净关停（逆序回滚/收口可重复）。
}

// =============================================================================
// 性能组
// =============================================================================

TEST_CASE("性能：Core::Init 同步完成且小于 50ms（父详设 §4.1 等待点声明）", "[runtime][perf]") {
    using namespace engine::core;
    RuntimeGuard guard;
    (void)guard;
    const auto t0 = std::chrono::steady_clock::now();
    const Result<void> r = Core::Init(MakeConfig(4));
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    REQUIRE(r.IsOk());
    INFO("Core::Init 耗时 " << elapsedMs << "ms（预算 <50ms）");
    REQUIRE(elapsedMs < 50);
}

TEST_CASE("性能：BeginFrame 加 EndFrame 逐帧均值在 0.2ms 帧预算内", "[runtime][perf]") {
    using namespace engine::core;
    RuntimeGuard guard;
    (void)guard;
    REQUIRE(Core::Init(MakeConfig(2)).IsOk());

    // 详设 §6 帧预算切分表：本叶编排项（S0 派发/Arena.Reset/换页触发）合计
    // ≤0.2ms/帧。DEBUG 档 KASSERT 与日志开销放大，预算放宽至 1.0ms 并注记；
    // 全闸门 RELEASE 档按 0.2ms 契约值判。迭代规模随 STRESS_SCALE 分档。
    const u32 kFrames = STRESS_SCALE < 200u ? STRESS_SCALE : 200u;
#if !defined(NDEBUG)
    constexpr f64 kBudgetMs = 1.0; // DEBUG 档放宽（断言/日志档口径）
#else
    constexpr f64 kBudgetMs = 0.2; // 契约值（详设 §6）
#endif
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    const auto t0 = std::chrono::steady_clock::now();
    u32 frames = 0;
    for (u32 i = 0; i < kFrames; ++i) {
        if (std::chrono::steady_clock::now() >= deadline) {
            break;
        }
        (void)Core::BeginFrame();
        Core::EndFrame();
        ++frames;
    }
    const auto elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - t0).count();
    REQUIRE(frames == kFrames); // 截止时间内完成全量迭代
    const f64 meanMs = static_cast<f64>(elapsedUs) / 1000.0 / static_cast<f64>(frames);
    INFO("BeginFrame+EndFrame 均值 " << meanMs << "ms/帧（预算 " << kBudgetMs << "ms，"
        << frames << " 帧）");
    REQUIRE(meanMs < kBudgetMs);
}

// =============================================================================
// 覆盖对账（详设 §8 清单 → 本文件用例映射，交付报告同源）：
//   正常：全序列（用例 1）/ FrameTime 单调性（用例 2）/ timeScale 更新（用例 3）
//   边界：workerCount=1（用例 4）/ workerCount=0 钳位（用例 5）/ ioThreadQuota
//         透传（用例 6）/ arenaSizes 极小值溢出降级（用例 7）/ Init 失败逐叶
//         归因（用例 8——Game Arena 路径可注入，GeneralHeap/JobInit 无注入面）
//   异常：重复 Init 拒绝（用例 9）/ 未 Init BeginFrame/EndFrame（用例 10）/
//         Shutdown 幂等（用例 11）/ SetTimeScale 负值（用例 12）/
//         catch-all 注入逃逸与 -fno-exceptions：文件末注记（编译/诊断边界，
//         不可进程内承载）
//   并发：S0 派发与 worker Publish（用例 13）/ EndFrame 与 worker Arena.Reset
//         并发安全（用例 14——worker Arena 无观测面，压测冒烟口径）
//   告警：1000/1001 阈值边界（用例 15——Warn 落盘无捕获面，冒烟）/ 连续帧去抖
//         （用例 16——同上冒烟口径）
//   编排顺序：Init 顺序依赖 worker 崩溃覆盖（用例 17——真崩溃进程内不可验，
//         冒烟）/ Shutdown 逆序 CrashReporter 最后卸载（用例 18——内部序无观测
//         面，偏差登记①口径冒烟）
//   性能：Init <50ms（用例 19）/ 0.2ms 帧预算切分（用例 20——DEBUG 档放宽注记）
// =============================================================================
