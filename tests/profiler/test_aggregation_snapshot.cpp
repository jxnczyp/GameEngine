// =============================================================================
// tests/profiler/test_aggregation_snapshot.cpp — PF-C 聚合与快照叶子单测
// 唯一真值：docs/profiler/aggregation_snapshot_detailed_design.md §8 单元测试清单
//           + §2 对外公开 API 契约（引用计数快照槽池 / 双缓冲交换 / 帧历史环形）。
//
// 编译（主会话执行）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/profiler/test_aggregation_snapshot.cpp -o test_aggregation_snapshot
// 闸门（主会话执行）：
//   python3 tools/gate.py fast profiler/aggregation_snapshot   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full profiler/aggregation_snapshot   # 全闸门：DEBUG+RELEASE+trap 三态并行（收官）
// 执行（一律经 run_test.sh 限时；任何 TIMEOUT 视为失败）：
//   tools/run_test.sh ./test_aggregation_snapshot              # 整进程限时（TIMEOUT 默认 60s）
//   tools/run_test.sh ./test_aggregation_snapshot --per-case   # 逐用例隔离（30s/用例）
//   整进程运行必须带 --order decl（陷阱10：本文件用例共享进程级模块态——
//   AggPrealloc 幂等一次成型、注册表只增不回收；每用例经 EnsureReady() 自持
//   初始化，--per-case 每用例独立进程运行亦成立）。
// 压力分档（陷阱14）：[stress] 用例规模由常量 STRESS_SCALE 控制（调试档默认千级，
//   -DSTRESS_FULL 切全量档）；全部等待/轮询循环一律带 steady_clock 截止时间。
//
// 进程内不可测项登记（不属缺陷，供主会话对账）：
//   - KASSERT 违约路径（HistoryWindow 跨交换点持有 / 非法句柄 Release /
//     未预分配 SwapPointExecute / Zone 名 ≥64 截断断言）= std::abort 类，
//     进程内不可测；本文件仅覆盖合法路径，违约断言由 gate 三态与代码评审承接
//     （PFC-T3 方案 A：Release 侧无检测属登记权衡，详设 §9）。
//   - CpuTick 回退记录（聚合侧二次校验丢弃）：PF-B 写侧原语自动取单调钟，
//     无注入接缝，进程内不可达；由 PF-B 叶测试与代码评审承接。
//   - 嵌套深度 32 设施侧截断：Core diag 设施职责（core diag 叶覆盖），
//     PF-C 聚合面为登记序平面归并、无嵌套概念。
//   - 合规行（零 std::thread/事件总线/业务符号、零 new/delete、零 IO 通道、
//     快照就地改写零出现）= 静态符号扫描职责（gate 批执行），非运行时用例。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include "core/containers.hpp" // 主会话直修：kErrorCoreOutOfMemory 宿主
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "core/memory.hpp"
#include "profiler/aggregation_snapshot.hpp"
#include "profiler/collection.hpp"

using namespace engine::profiler;
namespace core = engine::core; // 主会话直修：core 别名缺失

namespace {

// ---- 共享预分配参数（全用例同参：整进程首调成型，后续幂等 no-op，口径一致）----
constexpr core::u32 kZoneCap = 64;        // zoneTableCapacity（注册表/聚合条目/计数器表）
constexpr core::u32 kPoolSlots = 8;       // snapshotPoolSlots（快照槽池）
constexpr core::u32 kHistFrames = 8;      // historyFrames（历史环形容量）
constexpr core::u32 kBudgetSlots = 8;     // budgetSlots（预算表内存面）
constexpr core::u32 kFrameRecCap = 8192;  // CollectPrealloc 帧记录容量（容纳风暴用例 4160 条）
constexpr core::u32 kThreadSlots = 32;    // CollectPrealloc 线程槽容量（与 kAggThreadSlotScan 对齐）
constexpr core::u32 kAggRecordCap = 4096; // 聚合记录容量硬顶（实现 kAggFrameRecordCap 契约值）

// 压力分档（陷阱14）：调试档千级；-DSTRESS_FULL 切全量档
#ifdef STRESS_FULL
constexpr core::u32 STRESS_SCALE = 10000;
constexpr core::u32 kConcWindowMs = 2000;
#else
constexpr core::u32 STRESS_SCALE = 2000;
constexpr core::u32 kConcWindowMs = 800;
#endif

// 性能预算口径：详设 §8 性能行（聚合 ≤0.1ms@满容量、Acquire/Release O(1)）
// 为 M7 回归基准（RELEASE 口径）；DEBUG 档放宽量级仅作冒烟防劣化。
#ifdef NDEBUG
constexpr double kAcquireBudgetUs = 0.5;
constexpr double kFullCapBudgetMs = 0.1;
#else
constexpr double kAcquireBudgetUs = 5.0;
constexpr double kFullCapBudgetMs = 10.0;
#endif

// ---- 进程级对账计数（每用例自持增量口径，跨用例序无关）------------------------
bool g_ready = false;       // 本进程预分配完成标记（EnsureReady 一次性成型）
core::u32 g_regCount = 0;   // 本进程累计成功登记 Zone 数
core::u32 g_swapCount = 0;  // 本进程累计交换点执行次数

bool EnsureReady() {
    if (!g_ready) {
        REQUIRE(CollectPrealloc(kFrameRecCap, kThreadSlots).IsOk());
        REQUIRE(AggPrealloc(kZoneCap, kPoolSlots, kHistFrames, kBudgetSlots).IsOk());
        g_ready = true;
    }
    return g_ready;
}

ZoneId RegZone(const std::string& name) {
    const core::Result<ZoneId> r = ZoneRegisterBody(name);
    // 随机序整进程运行导致注册表被提前填满时在此失败——须 --order decl（见文件头）
    REQUIRE(r.IsOk());
    ++g_regCount;
    return r.value;
}

core::u32 DoSwap(core::u32 frameIndex) {
    const core::u32 drained = SwapPointExecute(frameIndex);
    ++g_swapCount;
    return drained;
}

void SubmitTicks(ZoneId zid, core::u32 n) {
    for (core::u32 i = 0; i < n; ++i) {
        const core::u64 t0 = ZoneTickBegin(zid);
        ZoneTickEnd(zid, t0);
    }
}

const ZoneReportEntry* FindEntry(const ZoneReport& tree, ZoneId zid) {
    for (const ZoneReportEntry& e : tree.entries) {
        if (e.zoneId == zid) {
            return &e;
        }
    }
    return nullptr;
}

// 并发用例写侧：[Profiler] 采样线程执行面模拟（deadline + 迭代双界，零无限等待）
void RunSwapWriter(std::atomic<bool>& stop, std::atomic<core::u32>& nextFrame,
                   std::atomic<core::u32>& swaps, core::u32 windowMs) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(windowMs);
    while (!stop.load(std::memory_order_relaxed) && swaps.load(std::memory_order_relaxed) < STRESS_SCALE) {
        if (std::chrono::steady_clock::now() > deadline) {
            break;
        }
        SwapPointExecute(nextFrame.fetch_add(1, std::memory_order_relaxed));
        swaps.fetch_add(1, std::memory_order_relaxed);
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
}

using SteadyClock = std::chrono::steady_clock;

} // namespace

// =============================================================================
// 正常场景
// =============================================================================

TEST_CASE("AggPrealloc 幂等与残留自检初值", "[normal]") {
    REQUIRE(EnsureReady());
    // 重复调用幂等 no-op（Ok，不致命）
    REQUIRE(AggPrealloc(kZoneCap, kPoolSlots, kHistFrames, kBudgetSlots).IsOk());
    const AggResidueReport r = AggResidueStats();
    REQUIRE(r.snapshotPoolLeak == 0);
    REQUIRE(r.registryUsed == g_regCount);
    REQUIRE(r.historyUsed == std::min<core::u32>(kHistFrames, g_swapCount));
}

TEST_CASE("Zone 注册表登记与 ZoneId 稳定映射", "[normal]") {
    REQUIRE(EnsureReady());
    const ZoneId a = RegZone("agg.alpha");
    const ZoneId b = RegZone("agg.beta");
    REQUIRE(a != kInvalidZoneId);
    REQUIRE(b != kInvalidZoneId);
    REQUIRE(a != b);
    REQUIRE(a >= 1);
    REQUIRE(b >= 1);
    // RegistrySnapshot：登记序稳定，重复快照映射一致（PF-F 还原树依据）
    const RegistryView v1 = RegistrySnapshot();
    const RegistryView v2 = RegistrySnapshot();
    REQUIRE(v1.entries.size() == g_regCount);
    REQUIRE(v2.entries.size() == v1.entries.size());
    bool foundA = false;
    bool foundB = false;
    for (const RegistryEntry& e : v2.entries) {
        if (e.id == a) {
            REQUIRE(e.name == "agg.alpha");
            foundA = true;
        }
        if (e.id == b) {
            REQUIRE(e.name == "agg.beta");
            foundB = true;
        }
    }
    REQUIRE(foundA);
    REQUIRE(foundB);
}

TEST_CASE("排空-聚合树-front 交换全链记录守恒", "[normal]") {
    REQUIRE(EnsureReady());
    const ZoneId za = RegZone("agg.chain.a");
    const ZoneId zb = RegZone("agg.chain.b");
    const ZoneId zc = RegZone("agg.chain.c");
    const ZoneId zd = RegZone("agg.chain.idle"); // 登记后本帧零提交
    SubmitTicks(za, 3);
    SubmitTicks(zb, 2);
    SubmitTicks(zc, 1);
    // 采样线程交换点：排空数 = 聚合记录数（记录守恒）
    const core::u32 drained = DoSwap(10001);
    REQUIRE(drained == 6);
    const SnapshotHandle h = SnapshotAcquire();
    REQUIRE(h.IsValid());
    const FrameStats fs = SnapshotFrameStats(h);
    REQUIRE(fs.frameIndex == 10001);
    REQUIRE(fs.zoneRecordCount == 6);
    REQUIRE(fs.droppedSamples == 0);
    REQUIRE(fs.threadSlotUsed >= 1);
    REQUIRE(fs.zoneRegistered == g_regCount);
    const ZoneReport tree = SnapshotZoneTree(h);
    REQUIRE(tree.entries.size() == g_regCount);
    const ZoneReportEntry* ea = FindEntry(tree, za);
    REQUIRE(ea != nullptr);
    REQUIRE(ea->callCount == 3);
    REQUIRE(ea->totalMs >= 0.0);
    const ZoneReportEntry* eb = FindEntry(tree, zb);
    REQUIRE(eb != nullptr);
    REQUIRE(eb->callCount == 2);
    const ZoneReportEntry* ec = FindEntry(tree, zc);
    REQUIRE(ec != nullptr);
    REQUIRE(ec->callCount == 1);
    // 未提交 zone：登记序归并保留零值条目（树还原一致性）
    const ZoneReportEntry* ed = FindEntry(tree, zd);
    REQUIRE(ed != nullptr);
    REQUIRE(ed->callCount == 0);
    REQUIRE(ed->totalMs == 0.0);
    SnapshotRelease(h);
    REQUIRE(AggResidueStats().snapshotPoolLeak == 0);
}

TEST_CASE("连续 N 帧快照序号守恒", "[normal]") {
    REQUIRE(EnsureReady());
    const ZoneId z = RegZone("agg.frames.seq");
    const core::u32 base = 11000 + g_swapCount;
    std::vector<core::u32> seq;
    for (core::u32 i = 1; i <= 8; ++i) {
        SubmitTicks(z, i); // 帧界通知（[Game]）→ 采样线程交换点（执行面模拟）
        const core::u32 fi = base + i;
        seq.push_back(fi);
        const core::u32 drained = DoSwap(fi);
        REQUIRE(drained == i);
        const SnapshotHandle h = SnapshotAcquire();
        REQUIRE(h.IsValid());
        const FrameStats fs = SnapshotFrameStats(h);
        REQUIRE(fs.frameIndex == fi); // 帧界语义：最近一次已完成交换点产物
        REQUIRE(fs.zoneRecordCount == i);
        REQUIRE(fs.droppedSamples == 0);
        SnapshotRelease(h);
    }
    // 历史环形尾段 = 本用例 8 帧，交接无帧丢失
    const auto win = HistoryWindow(8);
    REQUIRE(win.size() == 8);
    for (core::u32 i = 0; i < 8; ++i) {
        REQUIRE(win[i].frameIndex == seq[i]);
    }
}

TEST_CASE("计数器聚合与 SnapshotCounterValue 增量对账", "[normal]") {
    REQUIRE(EnsureReady());
    const ZoneId z = RegZone("agg.counter.z");
    const core::u64 c0 = SnapshotCounterValue(z);
    CounterAdd(z, 5);
    CounterAdd(z, 5);
    CounterAdd(z, 5);
    CounterAdd(kInvalidZoneId, 999);            // 未登记 id：静默跳过 + 计数
    CounterAdd(static_cast<ZoneId>(0xFFFF'FFFFu), 999); // 超界 id：静默跳过
    REQUIRE(SnapshotCounterValue(kInvalidZoneId) == 0);
    REQUIRE(SnapshotCounterValue(static_cast<ZoneId>(0xFFFF'FFFFu)) == 0);
    DoSwap(12001);
    REQUIRE(SnapshotCounterValue(z) == c0 + 15);
    const SnapshotHandle h = SnapshotAcquire();
    REQUIRE(h.IsValid());
    const ZoneReportEntry* e = FindEntry(SnapshotZoneTree(h), z);
    REQUIRE(e != nullptr);
    REQUIRE(e->counterTotal == c0 + 15);
    SnapshotRelease(h);
}

// =============================================================================
// 边界场景
// =============================================================================

TEST_CASE("0 记录帧空态快照与未发布空态", "[boundary]") {
    REQUIRE(EnsureReady());
    if (g_swapCount == 0) {
        // 未发布空态（本进程尚无交换点）：front 未发布 → 无效句柄 + 空窗口
        const SnapshotHandle h0 = SnapshotAcquire();
        REQUIRE_FALSE(h0.IsValid());
        REQUIRE(HistoryWindow(1).empty());
    }
    const core::u32 before = g_swapCount;
    const core::u32 drained = DoSwap(7000);
    REQUIRE(drained == 0); // 关断态零记录 → 空态快照正常构建交换（非错误）
    const SnapshotHandle h = SnapshotAcquire();
    REQUIRE(h.IsValid());
    const FrameStats fs = SnapshotFrameStats(h);
    REQUIRE(fs.frameIndex == 7000);
    REQUIRE(fs.zoneRecordCount == 0);
    REQUIRE(fs.droppedSamples == 0);
    if (before == 0) {
        REQUIRE(fs.frameMs == 0.0); // 首个交换点无前拍基准
    } else {
        REQUIRE(fs.frameMs >= 0.0);
    }
    const ZoneReport tree = SnapshotZoneTree(h);
    bool allIdle = true;
    for (const ZoneReportEntry& e : tree.entries) {
        if (e.callCount != 0 || e.totalMs != 0.0) {
            allIdle = false;
        }
    }
    REQUIRE(allIdle);
    SnapshotRelease(h);
    REQUIRE(AggResidueStats().snapshotPoolLeak == 0);
    // HistoryWindow 边界：count=0 空；count 超容量钳制到有效帧数
    REQUIRE(HistoryWindow(0).empty());
    REQUIRE(HistoryWindow(kHistFrames + 100).size() == std::min<core::u32>(kHistFrames, g_swapCount));
    REQUIRE(HistoryWindow(1).size() == 1);
}

TEST_CASE("HistoryWindow 窗口边界与满容量淘汰最旧", "[boundary]") {
    REQUIRE(EnsureReady());
    const ZoneId z = RegZone("agg.hist.ring");
    const core::u32 base = 20000 + g_swapCount;
    std::vector<core::u32> indices;
    for (core::u32 i = 1; i <= kHistFrames + 2; ++i) { // 容量+2 → 触发两次淘汰
        SubmitTicks(z, 1);
        const core::u32 fi = base + i;
        indices.push_back(fi);
        DoSwap(fi);
    }
    // 满容量后窗口 = 最近 kHistFrames 帧，最旧两帧被淘汰
    const auto win = HistoryWindow(static_cast<core::u32>(indices.size()));
    REQUIRE(win.size() == kHistFrames);
    const core::u32 startIdx = static_cast<core::u32>(indices.size()) - kHistFrames;
    for (core::u32 i = 0; i < kHistFrames; ++i) {
        REQUIRE(win[i].frameIndex == indices[startIdx + i]);
    }
    REQUIRE(win[0].frameIndex == indices[startIdx]); // 最旧存活帧
    REQUIRE(win[kHistFrames - 1].frameIndex == indices.back()); // 最新帧
    // 窗口内 frameIndex 严格按交换序单调递增（无重排/无丢失）
    for (core::u32 i = 1; i < kHistFrames; ++i) {
        REQUIRE(win[i].frameIndex > win[i - 1].frameIndex);
    }
}

TEST_CASE("Zone 名 63 字符登记边界", "[boundary]") {
    REQUIRE(EnsureReady());
    const std::string longName(63, 'x'); // kZoneNameMax=64 含 NUL：63 字符为合法上界
    const ZoneId z = RegZone(longName);
    const RegistryView v = RegistrySnapshot();
    bool found = false;
    for (const RegistryEntry& e : v.entries) {
        if (e.id == z) {
            REQUIRE(e.name.size() == 63);
            REQUIRE(e.name == longName);
            found = true;
        }
    }
    REQUIRE(found);
}

TEST_CASE("记录风暴容量硬顶截断", "[boundary][stress]") {
    REQUIRE(EnsureReady());
    const ZoneId z = RegZone("agg.storm.zone");
    constexpr core::u32 kStormRecords = kAggRecordCap + 64; // 超硬顶 64 条
    SubmitTicks(z, kStormRecords);
    const core::u32 drained = DoSwap(30001);
    REQUIRE(drained == kStormRecords); // 排空守恒（截断只作用于聚合面）
    const SnapshotHandle h = SnapshotAcquire();
    REQUIRE(h.IsValid());
    REQUIRE(SnapshotFrameStats(h).zoneRecordCount == kStormRecords);
    const ZoneReportEntry* e = FindEntry(SnapshotZoneTree(h), z);
    REQUIRE(e != nullptr);
    REQUIRE(e->callCount == kAggRecordCap); // 聚合硬顶截断
    SnapshotRelease(h);
}

// =============================================================================
// 异常场景
// =============================================================================

TEST_CASE("预分配 OOM 失败路径与回滚重初始化", "[error]") {
    if (!g_ready) {
        // 量级 ≈2^49 字节（陷阱12：≥2^45 才可靠触发失败而非 overcommit）
        const core::Result<void> r = AggPrealloc(0xFFFF'FFF0u, kPoolSlots, kHistFrames, kBudgetSlots);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == core::kErrorCoreOutOfMemory); // Core 通用段，Init 失败
        // 回滚干净后可重新初始化（Teardown 全量复位）
        REQUIRE(EnsureReady());
        const ZoneId z = RegZone("agg.oom.reinit");
        REQUIRE(z != kInvalidZoneId);
    } else {
        // 全进程 decl 序后段：已初始化 → 幂等 Ok（OOM 分支由 --per-case 独立进程承接）
        REQUIRE(AggPrealloc(kZoneCap, kPoolSlots, kHistFrames, kBudgetSlots).IsOk());
    }
}

TEST_CASE("快照槽池耗尽降级复用路径", "[error]") {
    REQUIRE(EnsureReady());
    std::vector<SnapshotHandle> held;
    const core::u32 base = 40000 + g_swapCount;
    for (core::u32 i = 0; i < kPoolSlots; ++i) {
        REQUIRE(DoSwap(base + i + 1) == 0);
        const SnapshotHandle h = SnapshotAcquire(); // 逐帧持有 → 池逐步耗尽
        REQUIRE(h.IsValid());
        held.push_back(h);
    }
    REQUIRE(AggResidueStats().snapshotPoolLeak == kPoolSlots); // 读者持权残留对账
    // 池耗尽：继续交换 → 降级（不阻塞采样线程），front 停留在最后一帧
    const core::u32 lastFi = base + kPoolSlots;
    DoSwap(lastFi + 1); // 降级帧
    {
        const SnapshotHandle h = SnapshotAcquire();
        REQUIRE(h.IsValid());
        REQUIRE(SnapshotFrameStats(h).frameIndex == lastFi);
        SnapshotRelease(h);
    }
    // 释放全部持权 → 交换点扫描归还槽池 → 复用后 front 恢复推进
    for (const SnapshotHandle h : held) {
        SnapshotRelease(h);
    }
    bool advanced = false;
    for (core::u32 i = 0; i < 3 && !advanced; ++i) { // ≤3 拍内恢复（归还扫描滞后一拍）
        DoSwap(lastFi + 2 + i);
        const SnapshotHandle h = SnapshotAcquire();
        REQUIRE(h.IsValid());
        advanced = SnapshotFrameStats(h).frameIndex > lastFi;
        SnapshotRelease(h);
    }
    REQUIRE(advanced);
    REQUIRE(AggResidueStats().snapshotPoolLeak == 0);
}

// =============================================================================
// 性能场景（M7 回归基准；DEBUG 档放宽仅作冒烟防劣化）
// =============================================================================

TEST_CASE("稳态零分配 Profiler Tag 记账", "[perf][stress]") {
    REQUIRE(EnsureReady());
    const ZoneId z = RegZone("agg.zeroalloc");
    SubmitTicks(z, 4);
    DoSwap(50001); // 稳态前先进入稳态（front 已发布、环形已满合理水位）
    const core::MemStats s0 = core::MemQueryStats(core::MemTag::Profiler);
    for (core::u32 i = 0; i < 64; ++i) {
        SubmitTicks(z, 4);
        DoSwap(50100 + i); // 交换点全序列：排空/聚合/快照构建/交换/环形推进
    }
    const core::MemStats s1 = core::MemQueryStats(core::MemTag::Profiler);
    REQUIRE(s1.liveCount == s0.liveCount); // MEM-R05：稳态 0 堆分配
    REQUIRE(s1.liveBytes == s0.liveBytes);
}

TEST_CASE("SnapshotAcquire Release O1 微基准", "[perf][stress]") {
    REQUIRE(EnsureReady());
    DoSwap(60001); // 确保 front 已发布
    const core::u32 n = STRESS_SCALE;
    const auto t0 = SteadyClock::now();
    core::u64 okCount = 0;
    for (core::u32 i = 0; i < n; ++i) {
        const SnapshotHandle h = SnapshotAcquire();
        if (h.IsValid()) {
            ++okCount;
        }
        SnapshotRelease(h);
    }
    const auto us = std::chrono::duration<double, std::micro>(SteadyClock::now() - t0).count();
    REQUIRE(okCount == n);
    REQUIRE(us / static_cast<double>(n) < kAcquireBudgetUs); // O(1) 单次开销
}

TEST_CASE("聚合满容量 0.1ms 基准", "[perf][stress]") {
    REQUIRE(EnsureReady());
    const ZoneId z = RegZone("agg.perf.fullcap");
    SubmitTicks(z, kAggRecordCap); // 恰满容量（无截断）
    const auto t0 = SteadyClock::now();
    const core::u32 drained = DoSwap(61001);
    const auto ms = std::chrono::duration<double, std::milli>(SteadyClock::now() - t0).count();
    REQUIRE(drained == kAggRecordCap);
    const SnapshotHandle h = SnapshotAcquire();
    REQUIRE(h.IsValid());
    const ZoneReportEntry* e = FindEntry(SnapshotZoneTree(h), z);
    REQUIRE(e != nullptr);
    REQUIRE(e->callCount == kAggRecordCap);
    SnapshotRelease(h);
    REQUIRE(ms < kFullCapBudgetMs); // 采样线程口径（RELEASE 基准 0.1ms）
}

// =============================================================================
// 并发场景（测试侧线程仅用于驱动契约角色，被测源码零线程符号——THR-R06 不受影响）
// =============================================================================

TEST_CASE("读侧持权跨交换点并发一致性", "[concurrency][stress]") {
    REQUIRE(EnsureReady());
    const ZoneId z = RegZone("agg.conc.read");
    SubmitTicks(z, 2);
    DoSwap(70001);
    std::atomic<bool> stop{false};
    std::atomic<core::u32> nextFrame{70002};
    std::atomic<core::u32> swaps{0};
    std::thread writer([&stop, &nextFrame, &swaps]() { // 按值/引用捕获均局部存活至 join（陷阱8）
        RunSwapWriter(stop, nextFrame, swaps, kConcWindowMs);
    });
    // 读侧持权跨交换点：旧快照引用计数兜底，持有期内绝对有效
    const SnapshotHandle held = SnapshotAcquire();
    REQUIRE(held.IsValid());
    const core::u32 heldFrame = SnapshotFrameStats(held).frameIndex;
    const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
    core::u32 lastSeen = heldFrame;
    core::u32 iters = 0;
    while (SteadyClock::now() < deadline && iters < STRESS_SCALE) {
        const SnapshotHandle h = SnapshotAcquire();
        REQUIRE(h.IsValid()); // 引用计数制：取得与写侧交换并发无尾窗竞态
        const core::u32 fi = SnapshotFrameStats(h).frameIndex;
        REQUIRE(fi >= lastSeen); // front 单调推进（可见版本 = 已完成交换点产物）
        lastSeen = std::max(lastSeen, fi);
        REQUIRE(SnapshotFrameStats(held).frameIndex == heldFrame); // 旧快照不可变
        SnapshotRelease(h);
        ++iters;
    }
    stop.store(true, std::memory_order_relaxed);
    writer.join();
    SnapshotRelease(held);
    REQUIRE(swaps.load() > 0);
    REQUIRE(AggResidueStats().snapshotPoolLeak == 0);
}

TEST_CASE("交换点与 RegistrySnapshot 并发隔离", "[concurrency][stress]") {
    REQUIRE(EnsureReady());
    const core::u32 regBefore = g_regCount;
    std::atomic<bool> stop{false};
    std::atomic<core::u32> nextFrame{72002};
    std::atomic<core::u32> swaps{0};
    std::thread writer([&stop, &nextFrame, &swaps]() {
        RunSwapWriter(stop, nextFrame, swaps, kConcWindowMs);
    });
    const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
    core::u32 iters = 0;
    while (SteadyClock::now() < deadline && iters < STRESS_SCALE) {
        // 导出组装读取（PF-F 口径）与交换点并发：注册表只读快照隔离
        const RegistryView v = RegistrySnapshot();
        REQUIRE(v.entries.size() == regBefore);
        if (!v.entries.empty()) {
            const std::string firstName(v.entries[0].name); // 视图缓冲即时拷贝
            const ZoneId firstId = v.entries[0].id;
            const RegistryView v2 = RegistrySnapshot();
            REQUIRE(v2.entries.size() == regBefore);
            REQUIRE(std::string(v2.entries[0].name) == firstName);
            REQUIRE(v2.entries[0].id == firstId);
        }
        const SnapshotHandle h = SnapshotAcquire();
        REQUIRE(h.IsValid());
        SnapshotFrameStats(h);
        SnapshotRelease(h);
        ++iters;
    }
    stop.store(true, std::memory_order_relaxed);
    writer.join();
    REQUIRE(swaps.load() > 0);
    REQUIRE(AggResidueStats().snapshotPoolLeak == 0);
}

TEST_CASE("HistoryWindow 稳态重取单线程压测", "[stress]") {
    REQUIRE(EnsureReady());
    const core::u32 base = 80000 + g_swapCount;
    for (core::u32 i = 0; i < 200; ++i) {
        const core::u32 fi = base + i;
        // 窗口取得于交换点前一拍：读取完成后再交换（窗口内读写侧结构性不相交）
        (void)HistoryWindow(4);
        DoSwap(fi);
        const auto win = HistoryWindow(4); // 下一交换点前重取（R2 P2-4 契约）
        REQUIRE(win.size() == std::min<core::u32>(4, g_swapCount));
        REQUIRE(win.back().frameIndex == fi);
    }
}

// 声明序末位：本用例填满注册表（整进程 --order decl 时其余用例登记已完成；
// --per-case 独立进程内自行填满），其后不再有依赖新登记的用例。
TEST_CASE("Zone 注册表表满 0x0010_0003", "[boundary]") {
    REQUIRE(EnsureReady());
    const AggResidueReport before = AggResidueStats();
    REQUIRE(before.registryUsed == g_regCount);
    REQUIRE(before.registryUsed <= kZoneCap);
    // 只增登记直至表满（启动期只增、进程期不回收）
    std::string filler = "agg.fill.";
    for (core::u32 i = g_regCount; i < kZoneCap; ++i) {
        const core::Result<ZoneId> r = ZoneRegisterBody(filler + std::to_string(i));
        REQUIRE(r.IsOk());
        ++g_regCount;
    }
    REQUIRE(g_regCount == kZoneCap);
    // 表满后续登记 → kProfilerErrorZoneTableFull（0x0010_0003，PF-A 映射面）
    const core::Result<ZoneId> r = ZoneRegisterBody("agg.overflow.after.full");
    REQUIRE(r.IsErr());
    REQUIRE(r.error == kProfilerErrorZoneTableFull);
    // 表满后注册表快照面保持自洽（已登记条目不受影响）
    const RegistryView v = RegistrySnapshot();
    REQUIRE(v.entries.size() == kZoneCap);
}
