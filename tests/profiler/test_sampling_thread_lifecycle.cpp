// =============================================================================
// tests/profiler/test_sampling_thread_lifecycle.cpp
// 被测叶：profiler/sampling_thread_lifecycle（采样线程与模块生命周期）
// 唯一真值：docs/profiler/sampling_thread_lifecycle_detailed_design.md §8 单元测试清单
//           + include/profiler/sampling_thread_lifecycle.hpp（v1-frozen API 契约）
//
// 编译命令（主会话执行）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/profiler/test_sampling_thread_lifecycle.cpp -o test_sampling_thread_lifecycle
//
// 主会话闸门命令：
//   python3 tools/gate.py fast profiler/sampling_thread_lifecycle   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full profiler/sampling_thread_lifecycle   # 全闸门：DEBUG+RELEASE+trap 三态并行（收官）
//
// 执行纪律（强制）：
//   - 一律经 tools/run_test.sh 限时运行：整进程 tools/run_test.sh <bin>（TIMEOUT 默认 60s）；
//     逐用例隔离 tools/run_test.sh <bin> --per-case（PER_CASE_TIMEOUT 默认 30s/用例）。
//   - Catch2 v3.11 默认执行序为随机序：本文件全部用例自持状态（用例内 Init/Shutdown
//     自建自毁，SessionGuard 清理），推荐 --order decl 运行但不依赖声明序。
//   - 时间限制：所有轮询/等待循环一律带 steady_clock 截止时间（超时置失败后退出），
//     禁止无限阻塞等待；任何 TIMEOUT 视为测试失败。
//   - 压力分档：压力/并发类用例标 [stress]，迭代规模 = 文件内常量 STRESS_SCALE
//     （调试档默认千级；-DSTRESS_FULL 切全量档）。
//   - 缩进：4 空格，禁 Tab。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <array>
#include <chrono>
#include <span>
#include <string_view>
#include <thread>
#include <vector>

#include "profiler/sampling_thread_lifecycle.hpp"

using namespace engine::profiler;
namespace core = engine::core;  // 主会话直修：core:: 限定面（collection 先例同口径）

// ---- 压力分档常量（陷阱 14：调试档千级，-DSTRESS_FULL 切全量档）--------------

#ifdef STRESS_FULL
inline constexpr unsigned STRESS_SCALE = 100000;
#else
inline constexpr unsigned STRESS_SCALE = 1000;
#endif

namespace {

// ---- 工具：带 steady_clock 截止时间的谓词等待（禁无限阻塞）--------------------

template <typename Pred>
bool WaitFor(Pred pred, double timeoutSec) {
    const auto deadline = std::chrono::steady_clock::now() +
        std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(timeoutSec));
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::yield();
    }
    return pred();
}

// ---- 工具：会话守卫（用例自持状态；析构无条件 Shutdown——幂等 no-op 安全）------

class SessionGuard {
public:
    explicit SessionGuard(const ProfilerConfig& cfg) : ok_(!Init(cfg).IsErr()) {}
    ~SessionGuard() { Shutdown(); }
    bool ok() const { return ok_; }
    SessionGuard(const SessionGuard&) = delete;
    SessionGuard& operator=(const SessionGuard&) = delete;

private:
    bool ok_;
};

// ---- 工具：出厂默认配置（enabledOnStart=false 出厂零开销口径）-----------------

ProfilerConfig MakeConfig(bool enabledOnStart = false, bool autoExport = false) {
    ProfilerConfig cfg{};
    cfg.frameRecordCapacity = 256;
    cfg.zoneTableCapacity = 256;
    cfg.threadSlotCapacity = 16;
    cfg.historyFrames = 64;
    cfg.enabledOnStart = enabledOnStart;
    cfg.autoExportOnShutdown = autoExport;
    // budgets 默认空表（预算注入失败不失败——仅关断预警比对降级口径）。
    return cfg;
}

// THR-R08 关停 5 秒截止口径；实现有界 join 上限 4s + 导出截止 3s 均在其内。
constexpr double kShutdownDeadlineSec = 4.8;

} // namespace

// =============================================================================
// 正常场景
// =============================================================================

TEST_CASE("Init 全链——默认关断态与采样线程启动", "[sampling][normal]") {
    SessionGuard session(MakeConfig());
    REQUIRE(session.ok());

    // enabledOnStart 默认 false——出厂零开销口径。
    REQUIRE_FALSE(IsEnabled());
    // [Profiler] 采样线程已启动且存活标志自维护（PF-ARB-2 方案 B）。
    REQUIRE(WaitFor([] { return SamplerThreadHealthProbe(); }, 5.0));
}

TEST_CASE("Init 预算空表不失败——降级口径", "[sampling][normal]") {
    // 预算注入失败（空表）不失败——仅关断预警比对（详设 §5 降级口径）。
    SessionGuard session(MakeConfig());
    REQUIRE(session.ok());
    REQUIRE(WaitFor([] { return SamplerThreadHealthProbe(); }, 5.0));
}

TEST_CASE("Init 预算值拷贝转交——源 span 栈上临时即可失效", "[sampling][normal]") {
    // R2 P2-4：budgets 源 span 不保留，Init 期一次性值拷贝登记。
    std::array<BudgetEntry, 4> budgets{};
    for (std::size_t i = 0; i < budgets.size(); ++i) {
        budgets[i].metricId = static_cast<core::u32>(i + 1);
        budgets[i].warnValue = 1.5 * static_cast<double>(i + 1);
    }
    ProfilerConfig cfg = MakeConfig();
    cfg.budgets = std::span<const BudgetEntry>{budgets.data(), budgets.size()};

    SessionGuard session(cfg);
    REQUIRE(session.ok());
    REQUIRE(WaitFor([] { return SamplerThreadHealthProbe(); }, 5.0));
    // Init 返回后源数组可安全失效（值拷贝语义）——此处清零不产生 UB。
    for (BudgetEntry& entry : budgets) {
        entry = BudgetEntry{};
    }
}

TEST_CASE("Init 重复调用返回错误且既有会话不受影响", "[sampling][normal]") {
    SessionGuard session(MakeConfig());
    REQUIRE(session.ok());

    const core::Result<void> second = Init(MakeConfig());
    REQUIRE(second.IsErr());
    // 既有会话继续可用（重复 Init 不污染门控镜像与采样线程存活面）。
    REQUIRE_FALSE(IsEnabled());
    REQUIRE(SamplerThreadHealthProbe());
}

TEST_CASE("enabledOnStart 为 true 启动即开启", "[sampling][normal]") {
    SessionGuard session(MakeConfig(true, false));
    REQUIRE(session.ok());
    REQUIRE(IsEnabled());
    REQUIRE(WaitFor([] { return SamplerThreadHealthProbe(); }, 5.0));
}

TEST_CASE("SetEnabled 翻转即时生效——GateFlip 门控镜像同步", "[sampling][normal]") {
    SessionGuard session(MakeConfig());
    REQUIRE(session.ok());

    SetEnabled(true);
    REQUIRE(IsEnabled());
    SetEnabled(false);
    REQUIRE_FALSE(IsEnabled());
    SetEnabled(true);
    REQUIRE(IsEnabled());
    SetEnabled(false);
    REQUIRE_FALSE(IsEnabled());
}

TEST_CASE("BeginFrameSample 与 EndFrameSample 帧界序位与微秒级", "[sampling][normal]") {
    SessionGuard session(MakeConfig());
    REQUIRE(session.ok());
    REQUIRE(WaitFor([] { return SamplerThreadHealthProbe(); }, 5.0));

    // 帧界开测/收口（关断态下通知仍执行——采样线程交换点空转口径）。
    BeginFrameSample(1);
    EndFrameSample();
    BeginFrameSample(2);
    EndFrameSample();

    // [Game] 帧界移交微秒级：1000 帧均摊 < 20us（聚合执行面已移入采样线程）。
    constexpr unsigned kFrames = 1000;
    const auto start = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < kFrames; ++i) {
        BeginFrameSample(i);
        EndFrameSample();
    }
    const auto elapsedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    CHECK(elapsedMs / static_cast<double>(kFrames) < 0.02); // 均摊 20us
}

TEST_CASE("Shutdown 幂等——未初始化态与二次关停均为 no-op", "[sampling][normal]") {
    // 未初始化态关停（随机序下可能先于其他用例执行——必须安全）。
    Shutdown();
    REQUIRE_FALSE(SamplerThreadHealthProbe());
    REQUIRE_FALSE(IsEnabled());

    SessionGuard session(MakeConfig());
    REQUIRE(session.ok());
    Shutdown();
    Shutdown(); // 二次关停幂等 no-op
    REQUIRE_FALSE(SamplerThreadHealthProbe());
    REQUIRE_FALSE(IsEnabled());
}

TEST_CASE("Shutdown 后可二次 Init 重启装配", "[sampling][normal]") {
    {
        SessionGuard session(MakeConfig());
        REQUIRE(session.ok());
    }
    // App 裁量重启装配（§5 不可用态恢复口径）：二次 Init 成功且状态干净。
    SessionGuard session(MakeConfig());
    REQUIRE(session.ok());
    REQUIRE_FALSE(IsEnabled());
    REQUIRE(WaitFor([] { return SamplerThreadHealthProbe(); }, 5.0));
}

// =============================================================================
// 边界场景
// =============================================================================

TEST_CASE("Init 预算小于 10ms——纯预分配无 IO", "[sampling][boundary]") {
    const auto start = std::chrono::steady_clock::now();
    SessionGuard session(MakeConfig());
    const auto elapsedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    REQUIRE(session.ok());
    // 详设 §4.1：Init 预算 <10ms（纯预分配，无 IO 无依赖加载）。
    CHECK(elapsedMs < 10.0);
}

TEST_CASE("极限配置下预分配成功——台账对账面", "[sampling][boundary]") {
    ProfilerConfig cfg{};
    cfg.frameRecordCapacity = 4096;
    cfg.zoneTableCapacity = 1024;
    cfg.threadSlotCapacity = 64;
    cfg.historyFrames = 4096;
    SessionGuard session(cfg);
    REQUIRE(session.ok());
    REQUIRE(WaitFor([] { return SamplerThreadHealthProbe(); }, 5.0));
    // 极限配置下会话完整可用（预分配台账登记与核账供数在档）。
    SetEnabled(true);
    REQUIRE(IsEnabled());
}

TEST_CASE("autoExportOnShutdown 为 true 关停最终导出在截止内收口", "[sampling][boundary]") {
    SessionGuard session(MakeConfig(true, true));
    REQUIRE(session.ok());

    BeginFrameSample(7);
    EndFrameSample();
    // 最终导出由 [Profiler] 采样线程执行 ExportExecuteForShutdown（PFE-T3=A
    // 固定截止 < 有界 join 上限），全程落在 THR-R08 关停 5 秒截止内。
    const auto start = std::chrono::steady_clock::now();
    Shutdown();
    const auto elapsedSec = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - start).count();
    CHECK(elapsedSec < kShutdownDeadlineSec);
    REQUIRE_FALSE(SamplerThreadHealthProbe());
}

// =============================================================================
// 异常场景
// =============================================================================

TEST_CASE("RequestExportAssemble 空路径与超长路径截断不崩溃", "[sampling][exception]") {
    SessionGuard session(MakeConfig());
    REQUIRE(session.ok());

    detail::RequestExportAssemble(std::string_view{}); // 空路径
    const std::string longPathStr(256, 'p');               // 256 字节
    detail::RequestExportAssemble(std::string_view{longPathStr});  // 主会话直修：string_view 无 (count,ch) 构造
    const std::string hugePathStr(1024, 'q');              // 超固定缓冲 512 截断
    detail::RequestExportAssemble(std::string_view{hugePathStr});  // 主会话直修：同上
    // 截断/空路径均为静默值拷贝路径（零堆分配），会话仍健康。
    REQUIRE(SamplerThreadHealthProbe());
}

TEST_CASE("关停期拒收外部导出且会话可重启", "[sampling][exception]") {
    {
        SessionGuard session(MakeConfig());
        REQUIRE(session.ok());
        Shutdown();
        // 关停期调用 = 拒收外部导出（§4.4，Warn 日志）——不崩溃、无副作用外溢。
        detail::RequestExportAssemble("reject_after_shutdown.bin");
        REQUIRE_FALSE(SamplerThreadHealthProbe());
    }
    // 拒收后重启装配正常（无残留导出请求污染新会话）。
    SessionGuard session(MakeConfig());
    REQUIRE(session.ok());
    REQUIRE(WaitFor([] { return SamplerThreadHealthProbe(); }, 5.0));
}

TEST_CASE("帧界通知丢失 N 帧兜底——连发通知后关停排空收口", "[sampling][exception]") {
    SessionGuard session(MakeConfig(true, false));
    REQUIRE(session.ok());
    REQUIRE(WaitFor([] { return SamplerThreadHealthProbe(); }, 5.0));

    // 连发 N 帧通知不等待消费（轮询序号对账天然承接丢帧兜底；采样线程关停段
    // 量产帧界通知兜底消费）。
    for (core::u32 i = 0; i < 100; ++i) {
        BeginFrameSample(i);
        EndFrameSample();
    }
    // 关停段兜底排空：有界 join 在截止内收口（线程退出证明 = join 成功）。
    const auto start = std::chrono::steady_clock::now();
    Shutdown();
    const auto elapsedSec = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - start).count();
    CHECK(elapsedSec < kShutdownDeadlineSec);
    REQUIRE_FALSE(SamplerThreadHealthProbe());
}

// =============================================================================
// 并发场景（[stress] 分档）
// =============================================================================

TEST_CASE("IsEnabled 与 SetEnabled 并发——原子读语义一致", "[sampling][concurrency][stress]") {
    SessionGuard session(MakeConfig());
    REQUIRE(session.ok());

    constexpr unsigned kWriters = 4;
    std::vector<std::thread> writers;
    writers.reserve(kWriters);
    for (unsigned t = 0; t < kWriters; ++t) {
        writers.emplace_back([t] {
            for (unsigned i = 0; i < STRESS_SCALE; ++i) {
                SetEnabled((i + t) % 2 == 0);
            }
        });
    }
    // 读者并发验证原子读语义（布尔读永不撕裂；读者与写者全程不阻塞写者——
    // 截止时间防卡死，写者 join 前读者不退出）。
    std::thread reader([] {
        const auto deadline = std::chrono::steady_clock::now() +
            std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline) {
            (void)IsEnabled(); // [Any] 原子读
        }
    });
    for (std::thread& w : writers) {
        w.join();
    }
    reader.join();
    REQUIRE(SamplerThreadHealthProbe());
}

TEST_CASE("SetEnabled 单写者终态一致——GateFlip 唯一写面", "[sampling][concurrency][stress]") {
    SessionGuard session(MakeConfig());
    REQUIRE(session.ok());

    // 单写者（[Game] 写点口径）翻转 STRESS_SCALE 次，终值为 false（偶数次）。
    std::thread writer([] {
        for (unsigned i = 0; i < STRESS_SCALE; ++i) {
            SetEnabled(i % 2 == 0);
        }
        SetEnabled(false); // 定版终值
    });
    // 并发读者持续观测（翻转过程读值任意，但不崩溃不撕裂）。
    std::atomic<bool> observed{false};
    std::thread reader([&observed] {
        const auto deadline = std::chrono::steady_clock::now() +
            std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline) {
            if (IsEnabled()) {
                observed.store(true, std::memory_order_relaxed);
            }
        }
    });
    writer.join();
    reader.join();
    // 写者结束后门控镜像必须精确等于最后写值（单写者可见性——THR-R03）。
    REQUIRE_FALSE(IsEnabled());
}

TEST_CASE("EndFrameSample 与采样线程聚合交接无竞态", "[sampling][concurrency][stress]") {
    SessionGuard session(MakeConfig(true, false));
    REQUIRE(session.ok());
    REQUIRE(WaitFor([] { return SamplerThreadHealthProbe(); }, 5.0));

    // [Game] 单线程连续移交 STRESS_SCALE 帧（带截止时间防卡死）；并发 [Any]
    // 读者持续探测健康面与门控镜像。TSAN 干净口径 = 本用例在 gate 三态下运行。
    std::atomic<bool> handoffFailed{false};
    std::thread prober([&handoffFailed] {
        const auto deadline = std::chrono::steady_clock::now() +
            std::chrono::seconds(20);
        while (std::chrono::steady_clock::now() < deadline) {
            if (!SamplerThreadHealthProbe()) {
                // 关停未发起期间存活标志必须保持 true（异常检出供数）。
                handoffFailed.store(true, std::memory_order_relaxed);
                return;
            }
            (void)IsEnabled();
        }
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    for (core::u32 i = 0; i < static_cast<core::u32>(STRESS_SCALE); ++i) {
        if (std::chrono::steady_clock::now() > deadline) {
            FAIL("EndFrameSample 交接循环超时（15s 截止）");
            break;
        }
        BeginFrameSample(i);
        EndFrameSample();
    }
    prober.join();
    REQUIRE_FALSE(handoffFailed.load());
    REQUIRE(SamplerThreadHealthProbe());
}

TEST_CASE("导出请求与采样线程组装段并发一致", "[sampling][concurrency][stress]") {
    SessionGuard session(MakeConfig(true, false));
    REQUIRE(session.ok());
    REQUIRE(WaitFor([] { return SamplerThreadHealthProbe(); }, 5.0));

    // [Game] 触发面反复请求组装（单飞行覆盖面见 PF-F；路径值拷贝零堆分配），
    // 采样线程消费组装——全程健康标志保持，关停在截止内收口。
    for (unsigned i = 0; i < STRESS_SCALE / 4; ++i) {
        detail::RequestExportAssemble("stress_export_path.bin");
        BeginFrameSample(i);
        EndFrameSample();
    }
    const auto start = std::chrono::steady_clock::now();
    Shutdown();
    const auto elapsedSec = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - start).count();
    CHECK(elapsedSec < kShutdownDeadlineSec);
    REQUIRE_FALSE(SamplerThreadHealthProbe());
}

// =============================================================================
// 裁剪与合规说明（静态扫描面，非运行时可测——gate 符号扫描承接，此处登记口径）
// =============================================================================
// 以下清单条目属静态扫描/裁剪构建面，运行时测试无法直接构造，由主会话闸门
// 符号扫描承接（本文件不伪造运行时断言）：
//   1. 除 [Profiler] 采样线程外 std::thread 零引用（PF-ARB-2 方案 B——THR-R06
//      allowed_dirs src/profiler/ 机读核对）。
//   2. Init/Shutdown/SetEnabled/IsEnabled/BeginFrameSample/EndFrameSample 裁剪态
//      零符号残留（PROF_GUARDED/PROF_GUARDED_EXPR 空展开/替身 false——教训①）。
//   3. 裁剪构建本流程整体不存在（零符号）。
//   4. 零业务模块符号 / 零 FileSystem/WriteFileBlocking 直接调用 / 零事件总线直发 /
//      零直接 new/delete（MEM-R01）/ 平台宏零出现（DEP-R03）/ MemTag 记账仅
//      Tag=Profiler（v1.2 枚举合规扫描）。
//   5. 采样线程异常退出检出路径（存活标志 + 帧统计冻结于最后快照）与 Init
//      OOM/线程启动失败回收路径：实现侧无故障注入接缝，无法从外部构造线程死亡
//      或预分配 OOM，不做伪造注入（偏差注记已回报主会话）。
// =============================================================================
