// =============================================================================
// tests/profiler/test_query_budget.cpp — PF-D 查询面与预算预警叶子单测
// 唯一真值：docs/profiler/query_budget_detailed_design.md §8 单元测试清单
//           + §2 对外公开 API 契约（Query* 四跨模块公开面 / BudgetTableRegister /
//             BudgetCompareExecute；PerfBudgetBreach 经 Core 事件总线单向发布——
//             DEP-R09；值拷贝登记契约 R2 P2-4）。
//
// 编译（主会话执行）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/profiler/test_query_budget.cpp -o test_query_budget
// 闸门（主会话执行）：
//   python3 tools/gate.py fast profiler/query_budget   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full profiler/query_budget   # 全闸门：DEBUG+RELEASE+trap 三态并行（收官）
// 执行（一律经 run_test.sh 限时；任何 TIMEOUT 视为失败）：
//   tools/run_test.sh ./test_query_budget              # 整进程限时（TIMEOUT 默认 60s）
//   tools/run_test.sh ./test_query_budget --per-case   # 逐用例隔离（30s/用例）
//   整进程运行必须带 --order decl（陷阱10）：本文件用例共享进程级模块态——
//   CollectPrealloc/AggPrealloc 幂等一次成型、Zone 注册表只增不回收、门控字/
//   预算表/事件总线锚点均为进程级全局；每用例经 EnsureReady() + 显式门控置位
//   自持初始化，--per-case 每用例独立进程运行亦成立。
//
// 压力分档（陷阱14）：[stress] 用例规模由常量 STRESS_SCALE 控制（调试档默认千级，
//   -DSTRESS_FULL 切全量档）；全部等待/轮询/并发窗口一律带 steady_clock 截止
//   时间（超时置失败后退出，禁无限阻塞）。
//
// 测试侧角色模拟说明（被测源码零线程符号——THR-R06 不受影响）：
//   - 门控翻转经 GateFlip 直呼（PF-E SetEnabled 的唯一写面底座；PF-E 未链入
//     本叶测试二进制，避免拖入采样线程符号面）。
//   - [Profiler] 采样线程交换点执行面由测试线程模拟（SwapPointExecute 直呼，
//     PF-C 叶测试同口径）。
//   - PerfBudgetBreach 订阅锚点：EnsureReady 先行空表登记（契约合法——空表
//     登记成功，同时触发 "profiler.perf_budget_breach" 事件注册），随后登记
//     探针事件；锚点 EventId = 探针 id - 1（EventId 自 1 起顺序分配，本测试
//     二进制唯一注册面下确定性成立）。订阅必须在 BudgetTableRegister 之后
//     （Subscribe DEBUG 校验 id < next_id）。
//
// 进程内不可测项登记（不属缺陷，供主会话对账）：
//   - ZoneReportHandle 释后解引用 / 重复释放 / 非法句柄 Release = PF-C
//     SnapshotRelease 侧 KASSERT（std::abort 类），进程内不可测；违约断言由
//     gate 三态与代码评审承接（PF-C 槽池复用语义，PF-D 门面无独立检测面——
//     详设 §3.5 禁持条款）。
//   - QueryFrameHistory 跨交换点持有违约：PF-C PFC-T3 实现落点为一次性 DEBUG
//     Warn（aggregation_snapshot.cpp 代际戳——非断言，强检测语义仲裁工单已
//     登记），进程内不可断言；本文件并发用例按 R2 P2-4 契约约束读侧（并发
//     交换窗口内不取 QueryFrameHistory 窗口），违约面由代码评审承接。
//   - 合规行（零 std::thread / 零直接 new/delete / 零 IO 通道符号 / 零 front
//     指针直取与槽池布局触碰 / 零业务模块符号含 Editor 绘制语义 / 零红线升级
//     触发符号 / DEP-R12）= 静态符号扫描职责（gate 批执行），非运行时用例。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/eventbus.hpp"
#include "core/memory.hpp"
#include "profiler/aggregation_snapshot.hpp"
#include "profiler/collection.hpp"
#include "profiler/query_budget.hpp"

using namespace engine::profiler;
namespace core = engine::core;

namespace {

// ---- 共享预分配参数（全用例同参：整进程首调成型，后续幂等 no-op，口径一致）----
constexpr core::u32 kZoneCap = 512;      // zoneTableCapacity（容纳预算表 128+129 项满载用例）
constexpr core::u32 kPoolSlots = 8;      // snapshotPoolSlots（快照槽池）
constexpr core::u32 kHistFrames = 1;     // historyFrames（详设 §8 边界行：historyFrames=1 极限窗口）
constexpr core::u32 kBudgetSlots = 128;  // budgetSlots（PF-C 内存面入参；实现自承载内界同口径）
constexpr core::u32 kFrameRecCap = 8192; // CollectPrealloc 帧记录容量
constexpr core::u32 kThreadSlots = 32;   // CollectPrealloc 线程槽容量

// 预算表内界（实现 internal 固定容量顶 = kBudgetTableSlots 128；实现交付报告
// 同款偏差登记：PF-C 未暴露预算表内存面访问接口，本叶以固定容量静态存储自承载
// ——测试按 128 口径验证「恰内界满登记无截断 / 恰超内界 1 项截断」）。
constexpr core::u32 kBudgetTableSlots = 128;

// 压力分档（陷阱14）：调试档千级；-DSTRESS_FULL 切全量档
#ifdef STRESS_FULL
constexpr core::u32 STRESS_SCALE = 10000;
constexpr core::u32 kConcWindowMs = 2000;
#else
constexpr core::u32 STRESS_SCALE = 2000;
constexpr core::u32 kConcWindowMs = 800;
#endif

// 预算比对并发用例发布轮数（< 事件队列容量 1024，发布-派发计数可精确对账）
constexpr core::u32 kCompareIters = 900;

// 性能预算口径（详设 §8 性能行：查询 O(1) / 比对计入交换点 ≤0.1ms 为 M7 回归
// 基准 RELEASE 口径；DEBUG 档放宽量级仅作冒烟防劣化）。
#ifdef NDEBUG
constexpr double kQueryBudgetUs = 1.0;
constexpr double kZoneReportBudgetUs = 1.0;
constexpr double kCompareBudgetMs = 0.1;
#else
constexpr double kQueryBudgetUs = 8.0;
constexpr double kZoneReportBudgetUs = 8.0;
constexpr double kCompareBudgetMs = 10.0;
#endif

using SteadyClock = std::chrono::steady_clock;

// ---- 进程级对账计数（每用例自持增量口径，跨用例序无关）------------------------
bool g_ready = false;       // 本进程预分配完成标记（EnsureReady 一次性成型）
bool g_busReady = false;    // 事件总线初始化标记（EventBusInit 重复初始化 DEBUG 断言防护）
bool g_anchorReady = false; // breach 事件锚点登记标记
core::u32 g_regCount = 0;   // 本进程累计成功登记 Zone 数
core::u32 g_swapCount = 0;  // 本进程累计交换点执行次数

// PerfBudgetBreach 捕获（含 Event ABI 元数据对账）
struct CapturedBreach {
    PerfBudgetBreach payload;
    core::EventId eventId = core::kInvalidEventId;
    core::u16 typeTag = 0;
};
core::EventId g_breachEventId = core::kInvalidEventId; // 锚点（探针 id - 1）
core::SubToken g_breachSub = core::SubToken::Null();
std::vector<CapturedBreach> g_breaches;

// ---- 用例隔离守卫（顺序污染治理：2026-12-01 fast 归因返修单 #1）----------------
void ClearBreaches(); // 前置声明（定义在订阅设施段；守卫先于其使用）
// 污染面 = 用例间共享 EventBus 会话/订阅 + g_breaches 静态累计 + 跨线程 Publish
// 队列残留。统一模式（对照 test_aggregation_snapshot.cpp 用例自持先例）：
//   开头归零面（EnsureReady 开头逐用例执行）：退订 → 清捕获 → 排空队列到零；
//   收尾三件套（每用例结尾 EndCaseGuard）：退订 → 排空队列到零 → 清捕获。
void UnsubscribeBreach() {
    if (g_breachSub.IsValid()) {
        core::Unsubscribe(g_breachSub);
        g_breachSub = core::SubToken::Null();
    }
}

void DrainEventQueueToZero() {
    // 主线程统一派发排队事件（跨线程 Publish 残留/前序用例残留）；单轮次内全量
    // TryPop，排空至零返回（有界队列，必收敛）
    while (core::DispatchPending() != 0) {
    }
}

void BeginCaseGuard() {
    UnsubscribeBreach();     // 防御：前序用例遗留订阅（否则残留事件会污染本用例捕获）
    ClearBreaches();
    DrainEventQueueToZero(); // 无订阅状态下排空：残留事件静默丢弃
}

void EndCaseGuard() {
    UnsubscribeBreach();     // 先退订：排空阶段本用例捕获面不吞残留
    DrainEventQueueToZero();
    ClearBreaches();
}

bool EnsureReady() {
    if (!g_busReady) {
        // [Game] 主线程绑定（Catch2 主线程执行；重复初始化 DEBUG 断言 → 进程级单次）
        core::EventBusInit();
        g_busReady = true;
    }
    BeginCaseGuard(); // 开头归零面（EnsureReady 仅在各用例开头调用，逐用例执行）
    if (!g_ready) {
        REQUIRE(CollectPrealloc(kFrameRecCap, kThreadSlots).IsOk());
        REQUIRE(AggPrealloc(kZoneCap, kPoolSlots, kHistFrames, kBudgetSlots).IsOk());
        g_ready = true;
    }
    if (!g_anchorReady) {
        // 空表登记（契约合法——仅关断预警比对降级）：触发 breach 事件一次性注册
        REQUIRE(BudgetTableRegister(std::span<const BudgetEntry>{}).IsOk());
        // 探针事件：锚点 = 探针 id - 1（顺序分配，唯一注册面下确定性成立）
        const core::EventId probe = core::RegisterEvent("qb.probe.event.anchor");
        REQUIRE(probe > 1);
        g_breachEventId = probe - 1;
        REQUIRE(g_breachEventId != core::kInvalidEventId);
        g_anchorReady = true;
    }
    return true;
}

void SubscribeBreach() {
    if (!g_breachSub.IsValid()) {
        g_breaches.clear();
        // 回调仅在主线程执行（主线程 Publish 同步广播 / DispatchPending 统一派发）
        g_breachSub = core::Subscribe(g_breachEventId, [](const core::Event& e) {
            if (e.payload.size() != sizeof(PerfBudgetBreach) || e.payload.data() == nullptr) {
                return;
            }
            CapturedBreach c;
            c.eventId = e.id;
            c.typeTag = e.typeTag;
            std::memcpy(&c.payload, e.payload.data(), sizeof(PerfBudgetBreach));
            g_breaches.push_back(c);
        });
        REQUIRE(g_breachSub.IsValid());
    }
}

void ClearBreaches() {
    g_breaches.clear();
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

core::Result<void> RegisterBudgets(const std::vector<BudgetEntry>& entries) {
    return BudgetTableRegister(std::span<const BudgetEntry>(entries.data(), entries.size()));
}

const ZoneReportEntry* FindEntry(const ZoneReport& tree, ZoneId zid) {
    for (const ZoneReportEntry& e : tree.entries) {
        if (e.zoneId == zid) {
            return &e;
        }
    }
    return nullptr;
}

bool FrameEq(const FrameStats& a, const FrameStats& b) {
    return a.frameIndex == b.frameIndex && a.frameMs == b.frameMs &&
           a.zoneRecordCount == b.zoneRecordCount && a.droppedSamples == b.droppedSamples &&
           a.threadSlotUsed == b.threadSlotUsed && a.zoneRegistered == b.zoneRegistered;
}

bool FrameZero(const FrameStats& fs) {
    return fs.frameIndex == 0 && fs.frameMs == 0.0 && fs.zoneRecordCount == 0 &&
           fs.droppedSamples == 0 && fs.threadSlotUsed == 0 && fs.zoneRegistered == 0;
}

// 并发用例写侧：[Profiler] 采样线程执行面模拟（deadline + 迭代双界，零无限等待）
void RunSwapWriter(std::atomic<bool>& stop, std::atomic<core::u32>& nextFrame,
                   std::atomic<core::u32>& swaps, core::u32 windowMs) {
    const auto deadline = SteadyClock::now() + std::chrono::milliseconds(windowMs);
    while (!stop.load(std::memory_order_relaxed) && swaps.load(std::memory_order_relaxed) < STRESS_SCALE) {
        if (SteadyClock::now() > deadline) {
            break;
        }
        SwapPointExecute(nextFrame.fetch_add(1, std::memory_order_relaxed));
        swaps.fetch_add(1, std::memory_order_relaxed);
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
}

} // namespace

// =============================================================================
// 正常场景
// =============================================================================

TEST_CASE("QueryFrameStats与front快照对账", "[normal]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId za = RegZone("qb.stats.a");
    const ZoneId zb = RegZone("qb.stats.b");
    SubmitTicks(za, 3);
    SubmitTicks(zb, 2);
    const core::u32 fi = 13000 + g_swapCount;
    DoSwap(fi);
    // 直接面真值：SnapshotAcquire + SnapshotFrameStats（PF-C 值语义封装）
    const SnapshotHandle hd = SnapshotAcquire();
    REQUIRE(hd.IsValid());
    const FrameStats expected = SnapshotFrameStats(hd);
    SnapshotRelease(hd);
    // 门面读取与直接面逐字段对账（帧序号/记录数/droppedSamples 单一真值源）
    const FrameStats q = QueryFrameStats();
    REQUIRE(FrameEq(q, expected));
    REQUIRE(q.frameIndex == fi);
    REQUIRE(q.zoneRecordCount == 5);
    REQUIRE(q.droppedSamples == 0);
    REQUIRE(q.zoneRegistered == g_regCount);
    REQUIRE(q.threadSlotUsed >= 1);
    // 重复读取稳定性（无锁快照读，值语义）
    REQUIRE(FrameEq(QueryFrameStats(), q));
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("QueryZoneReport持权读取树聚合一致", "[normal]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z1 = RegZone("qb.tree.one");
    const ZoneId z2 = RegZone("qb.tree.two");
    SubmitTicks(z1, 4);
    SubmitTicks(z2, 1);
    const core::u32 fi = 13100 + g_swapCount;
    DoSwap(fi);
    // 门面持权交付：句柄有效 + 树内容与交换点聚合一致
    const ZoneReportHandle h = QueryZoneReport();
    REQUIRE(h.IsValid());
    const ZoneReport tree = SnapshotZoneTree(h);
    REQUIRE(tree.entries.size() == g_regCount);
    const ZoneReportEntry* e1 = FindEntry(tree, z1);
    REQUIRE(e1 != nullptr);
    REQUIRE(e1->callCount == 4);
    REQUIRE(e1->totalMs >= 0.0);
    const ZoneReportEntry* e2 = FindEntry(tree, z2);
    REQUIRE(e2 != nullptr);
    REQUIRE(e2->callCount == 1);
    // 独立句柄交叉对账（两路树内容一致）
    {
        const SnapshotHandle hd = SnapshotAcquire();
        REQUIRE(hd.IsValid());
        const ZoneReport treeD = SnapshotZoneTree(hd);
        REQUIRE(treeD.entries.size() == tree.entries.size());
        for (const ZoneReportEntry& e : tree.entries) {
            const ZoneReportEntry* d = FindEntry(treeD, e.zoneId);
            REQUIRE(d != nullptr);
            REQUIRE(d->callCount == e.callCount);
            REQUIRE(d->counterTotal == e.counterTotal);
        }
        SnapshotRelease(hd);
    }
    // 持权跨交换点合法（引用计数兜底）：旧快照内容不可变
    DoSwap(fi + 1);
    const ZoneReport treeHeld = SnapshotZoneTree(h);
    REQUIRE(treeHeld.entries.size() == tree.entries.size());
    for (size_t i = 0; i < tree.entries.size(); ++i) {
        REQUIRE(treeHeld.entries[i].zoneId == tree.entries[i].zoneId);
        REQUIRE(treeHeld.entries[i].callCount == tree.entries[i].callCount);
    }
    REQUIRE(SnapshotFrameStats(h).frameIndex == fi); // 持权句柄帧界停留在取得时版本
    ZoneReportRelease(h);
    REQUIRE(AggResidueStats().snapshotPoolLeak == 0);
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("QueryCounterValue原子读守恒与未登记静默", "[normal]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z = RegZone("qb.counter.main");
    REQUIRE(QueryCounterValue(z) == 0); // 新登记 Zone 计数初值 0
    CounterAdd(z, 42);
    CounterAdd(kInvalidZoneId, 999);                 // 未登记 id：静默跳过
    CounterAdd(static_cast<ZoneId>(0xFFFF'FFF0u), 999); // 超界 id：静默跳过
    DoSwap(13200 + g_swapCount);
    // 原子读守恒：累加值经交换点进入当前值表
    REQUIRE(QueryCounterValue(z) == 42);
    REQUIRE(QueryCounterValue(kInvalidZoneId) == 0);
    REQUIRE(QueryCounterValue(static_cast<ZoneId>(0xFFFF'FFF0u)) == 0);
    // 增量再对账（读侧零消费：连续读不改变计数值）
    REQUIRE(QueryCounterValue(z) == 42);
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("QueryFrameHistory窗口序列与最新帧对账", "[normal]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z = RegZone("qb.hist.seq");
    const core::u32 base = 13300 + g_swapCount;
    // 极限环形（historyFrames=1）：逐帧交换后窗口 = 最新 1 帧
    for (core::u32 i = 1; i <= 12; ++i) {
        SubmitTicks(z, 1);
        const core::u32 fi = base + i;
        DoSwap(fi);
        const auto win = QueryFrameHistory(1);
        REQUIRE(win.size() == 1);
        REQUIRE(win[0].frameIndex == fi); // 窗口序列 = 历史环形最新 count 帧
        REQUIRE(win[0].zoneRecordCount == 1);
    }
    // count=0 空 span 合法（契约逐字）
    REQUIRE(QueryFrameHistory(0).empty());
    // count 超容量钳制到有效帧数（=1）
    const auto clamped = QueryFrameHistory(64);
    REQUIRE(clamped.size() == 1);
    REQUIRE(clamped[0].frameIndex == base + 12);
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("预算登记比对超线事件全链与值拷贝语义", "[normal]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z = RegZone("qb.breach.chain");
    // 1) 值拷贝登记（R2 P2-4）：源 span 允许栈上临时，登记后源即可失效
    std::vector<BudgetEntry> src;
    src.push_back(BudgetEntry{z, 7.0});
    REQUIRE(RegisterBudgets(src).IsOk());
    // 2) 源 span 失效化（覆写栈源——登记后 Profiler 不保留调用方指针/引用）
    src[0].metricId = 0xFFFF'FFF0u;
    src[0].warnValue = 100.0;
    // 3) 计数超线 + 交换点发布 front 快照
    CounterAdd(z, 10);
    const core::u32 fi = 13400 + g_swapCount;
    DoSwap(fi);
    // 4) 零订阅者比对（DEP-R09 单向发布：发布者零订阅者感知——不崩溃、无回调）
    BudgetCompareExecute();
    // 5) 订阅后比对 → PerfBudgetBreach 载荷对账
    SubscribeBreach();
    ClearBreaches();
    BudgetCompareExecute();
    REQUIRE(g_breaches.size() == 1);
    const CapturedBreach& c = g_breaches[0];
    REQUIRE(c.eventId == g_breachEventId);       // 经注册制事件通道发布
    REQUIRE(c.typeTag == 0);                     // Event ABI v1-frozen typeTag 预留位
    REQUIRE(c.payload.metricId == z);            // 比对用登记副本而非失效源
    REQUIRE(c.payload.value == 10.0);            // front 快照当前值
    REQUIRE(c.payload.warnValue == 7.0);         // 值拷贝语义：源失效后仍按登记阈值比对
    // 6) 重复比对稳定发布（value 仍超线 → 每轮各发布 1 条，无累积/无丢失）
    ClearBreaches();
    BudgetCompareExecute(); // value(10) 仍 > 7 → 仍发布 1 条
    REQUIRE(g_breaches.size() == 1);
    // 7) 未超线项零发布（计数 0 < warn 100；发布判据 = 严格大于 warnValue）
    const ZoneId z2 = RegZone("qb.breach.under");
    std::vector<BudgetEntry> src2;
    src2.push_back(BudgetEntry{z2, 100.0}); // 计数 0，永不超线
    REQUIRE(RegisterBudgets(src2).IsOk());
    ClearBreaches();
    BudgetCompareExecute();
    REQUIRE(g_breaches.empty());
    // 8) value == warnValue 边界：发布判据 = 严格大于 warnValue（恰等不发布）
    CounterAdd(z2, 4);
    DoSwap(13401 + g_swapCount);
    std::vector<BudgetEntry> src3;
    src3.push_back(BudgetEntry{z2, 4.0}); // warn 恰等于当前计数
    REQUIRE(RegisterBudgets(src3).IsOk());
    ClearBreaches();
    BudgetCompareExecute();
    REQUIRE(g_breaches.empty());
    CounterAdd(z2, 1);
    DoSwap(13402 + g_swapCount); // value = 5 > warn 4
    BudgetCompareExecute();
    REQUIRE(g_breaches.size() == 1);
    REQUIRE(g_breaches[0].payload.value == 5.0);
    REQUIRE(g_breaches[0].payload.warnValue == 4.0);
    EndCaseGuard();
    GateFlip(false);
}

// =============================================================================
// 边界场景
// =============================================================================

TEST_CASE("预算表恰满内界128项无截断", "[boundary]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    // 登记 128 个计数 Zone（表项 metricId = ZoneId）
    std::vector<ZoneId> ids;
    std::vector<BudgetEntry> entries;
    for (core::u32 i = 0; i < kBudgetTableSlots; ++i) {
        const ZoneId z = RegZone("qb.full." + std::to_string(i));
        ids.push_back(z);
        CounterAdd(z, 1); // 计数 1 > warn 0 → 每项均超线
        entries.push_back(BudgetEntry{z, 0.0});
    }
    REQUIRE(RegisterBudgets(entries).IsOk());
    DoSwap(14000 + g_swapCount);
    SubscribeBreach();
    ClearBreaches();
    BudgetCompareExecute();
    // 无截断：恰内界 128 项全部参与比对，128 条事件全部发布且 metricId 集合一致
    REQUIRE(g_breaches.size() == kBudgetTableSlots);
    std::vector<core::u32> expectIds;
    std::vector<core::u32> gotIds;
    for (const ZoneId z : ids) {
        expectIds.push_back(z);
    }
    for (const CapturedBreach& c : g_breaches) {
        REQUIRE(c.payload.value == 1.0);
        REQUIRE(c.payload.warnValue == 0.0);
        gotIds.push_back(c.payload.metricId);
    }
    std::sort(expectIds.begin(), expectIds.end());
    std::sort(gotIds.begin(), gotIds.end());
    REQUIRE(gotIds == expectIds);
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("预算表恰超内界1项截断降级", "[boundary]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    // 129 项（恰超内界 1 项）：登记 Ok（降级非失败 + DEBUG 告警），第 129 项截断。
    // 表项构造（计数面容量守恒口径：本进程 ZoneId 全程 < kCounterTableCapacity
    // 256——交付报告同款跨叶注记：PF-C 注册表容量可大于 PF-B 计数器表容量，
    // 超界 id 计数静默丢弃，测试侧须自守恒）：
    //   槽 0..126 = zoneNoBreach（warn 100，计数 5，永不超线）
    //   槽 127    = zoneLastSlot（warn 0，计数 1，超线——证明内界末位参与比对）
    //   槽 128    = zoneTruncated（warn 0，计数 1，若未截断必超线——零事件证截断）
    const ZoneId zoneNoBreach = RegZone("qb.over.nobreach");
    const ZoneId zoneLastSlot = RegZone("qb.over.lastslot");
    const ZoneId zoneTruncated = RegZone("qb.over.truncated");
    CounterAdd(zoneNoBreach, 5);
    CounterAdd(zoneLastSlot, 1);
    CounterAdd(zoneTruncated, 1);
    std::vector<BudgetEntry> entries;
    for (core::u32 i = 0; i < kBudgetTableSlots - 1; ++i) {
        entries.push_back(BudgetEntry{zoneNoBreach, 100.0});
    }
    entries.push_back(BudgetEntry{zoneLastSlot, 0.0});  // 槽 127（内界末位）
    entries.push_back(BudgetEntry{zoneTruncated, 0.0}); // 槽 128（截断项）
    REQUIRE(entries.size() == kBudgetTableSlots + 1);
    REQUIRE(RegisterBudgets(entries).IsOk()); // 截断 + DEBUG 告警（降级行，非失败）
    DoSwap(14100 + g_swapCount);
    SubscribeBreach();
    ClearBreaches();
    BudgetCompareExecute();
    // 截断生效：恰 1 条事件（槽 127 的 zoneLastSlot）；截断项（槽 128）零事件
    REQUIRE(g_breaches.size() == 1);
    REQUIRE(g_breaches[0].payload.metricId == zoneLastSlot);
    REQUIRE(g_breaches[0].payload.value == 1.0);
    REQUIRE(g_breaches[0].payload.warnValue == 0.0);
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("historyFrames1极限窗口与0帧空窗", "[boundary]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z = RegZone("qb.hist.limits");
    SubmitTicks(z, 1);
    const core::u32 fi = 14200 + g_swapCount;
    DoSwap(fi);
    // 极限窗口 = 1 帧：窗口恰为最新交换点产物
    const auto win = QueryFrameHistory(1);
    REQUIRE(win.size() == 1);
    REQUIRE(win[0].frameIndex == fi);
    // 0 帧：空 span 合法（零值空态口径，非错误）
    REQUIRE(QueryFrameHistory(0).empty());
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("零记录帧空态快照查询", "[boundary]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId zIdle = RegZone("qb.idle.zone"); // 登记后本帧零提交
    const core::u32 fi = 14300 + g_swapCount;
    const core::u32 drained = DoSwap(fi);
    REQUIRE(drained == 0); // 零记录帧：排空守恒
    const FrameStats q = QueryFrameStats();
    REQUIRE(q.frameIndex == fi);
    REQUIRE(q.zoneRecordCount == 0);
    REQUIRE(q.droppedSamples == 0);
    REQUIRE(q.frameMs >= 0.0);
    // 聚合树：登记序归并保留零值条目
    const ZoneReportHandle h = QueryZoneReport();
    REQUIRE(h.IsValid());
    const ZoneReport tree = SnapshotZoneTree(h);
    const ZoneReportEntry* e = FindEntry(tree, zIdle);
    REQUIRE(e != nullptr);
    REQUIRE(e->callCount == 0);
    REQUIRE(e->totalMs == 0.0);
    ZoneReportRelease(h);
    REQUIRE(AggResidueStats().snapshotPoolLeak == 0);
    EndCaseGuard();
    GateFlip(false);
}

// =============================================================================
// 异常场景
// =============================================================================

TEST_CASE("关断态四查询零值空态与比对跳过", "[error]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z = RegZone("qb.off.queries");
    CounterAdd(z, 9);            // 开态打点入表（CounterAdd = 门控零写入面，关断态打点不入表）
    DoSwap(15000 + g_swapCount); // 交换点发布 front（计数 9 已入表）
    REQUIRE(QueryCounterValue(z) == 9); // 开态读数取证
    // 关断态：四查询 API 零值空态一致性（非错误口径——数据仍在表，仅查询面屏蔽）
    GateFlip(false);
    const FrameStats q = QueryFrameStats();
    REQUIRE(FrameZero(q));                          // ① FrameStats{} 零值
    const ZoneReportHandle h = QueryZoneReport();
    REQUIRE_FALSE(h.IsValid());                     // ② 空句柄（不释放——非法句柄 Release 为违约面）
    REQUIRE(QueryCounterValue(z) == 0);             // ③ 0
    REQUIRE(QueryFrameHistory(1).empty());          // ④ 空 span
    // 预算比对关断态跳过（空转联动）：计数 9 > warn 0 满足超线条件，关断态零发布
    std::vector<BudgetEntry> entries;
    entries.push_back(BudgetEntry{z, 0.0});
    REQUIRE(RegisterBudgets(entries).IsOk());
    SubscribeBreach();
    ClearBreaches();
    BudgetCompareExecute();
    REQUIRE(g_breaches.empty());
    REQUIRE(AggResidueStats().snapshotPoolLeak == 0);
    EndCaseGuard();
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("门控翻转后查询恢复与关断态释放", "[error]") {
    REQUIRE(EnsureReady());
    GateFlip(false);
    const ZoneId z = RegZone("qb.flip.recover");
    // 段一：关断态四查询零值空态（尚无任何打点写入）
    REQUIRE(QueryCounterValue(z) == 0);
    REQUIRE(FrameZero(QueryFrameStats()));
    REQUIRE_FALSE(QueryZoneReport().IsValid());
    REQUIRE(QueryFrameHistory(1).empty());
    // 段二：开态打点（CounterAdd = 门控零写入面——移至 GateFlip(true) 之后）+
    // 交换点入表，开态读数取证
    GateFlip(true);
    CounterAdd(z, 7);
    const core::u32 fi = 15100 + g_swapCount;
    DoSwap(fi);
    REQUIRE(QueryCounterValue(z) == 7);
    REQUIRE(QueryFrameStats().frameIndex == fi);
    // 段三：翻转关断 → 查询零值屏蔽（数据仍在表，仅查询面零值化）→ 翻转开启
    // 恢复读 7（GateFlip = PF-E SetEnabled 唯一写面底座；无状态重建，即刻恢复）
    GateFlip(false);
    REQUIRE(QueryCounterValue(z) == 0);
    REQUIRE(FrameZero(QueryFrameStats()));
    REQUIRE_FALSE(QueryZoneReport().IsValid());
    GateFlip(true);
    REQUIRE(QueryCounterValue(z) == 7);
    REQUIRE(QueryFrameStats().frameIndex == fi);
    // 持权期间翻回关断态：ZoneReportRelease 不查门控——释放无条件生效（不泄漏）
    const ZoneReportHandle h = QueryZoneReport();
    REQUIRE(h.IsValid());
    GateFlip(false);
    ZoneReportRelease(h);
    REQUIRE(AggResidueStats().snapshotPoolLeak == 0);
    EndCaseGuard();
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("预算表空注入比对整体跳过", "[error]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z = RegZone("qb.empty.inject");
    CounterAdd(z, 5);
    DoSwap(15200 + g_swapCount);
    // 空表登记成功（不失败——观测能力降级非功能失效）
    REQUIRE(RegisterBudgets(std::vector<BudgetEntry>{}).IsOk());
    SubscribeBreach();
    ClearBreaches();
    BudgetCompareExecute();
    REQUIRE(g_breaches.empty()); // 空表：比对整体跳过（计数 5 超任何正阈值也不发布）
    // 空表 → 非空表重登记：比对恢复（登记面可重入）
    std::vector<BudgetEntry> entries;
    entries.push_back(BudgetEntry{z, 0.0});
    REQUIRE(RegisterBudgets(entries).IsOk());
    BudgetCompareExecute();
    REQUIRE(g_breaches.size() == 1);
    REQUIRE(g_breaches[0].payload.metricId == z);
    REQUIRE(g_breaches[0].payload.value == 5.0);
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("畸形metricId静默跳过不影响其余项", "[error]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId good = RegZone("qb.malformed.good");
    // 畸形项（无对应打点，超界 id）+ 合法项混排
    std::vector<BudgetEntry> entries;
    entries.push_back(BudgetEntry{static_cast<ZoneId>(0xFFFF'FFF0u), 5.0}); // 畸形：未登记
    entries.push_back(BudgetEntry{good, 0.0});                              // 合法：计数 3 超线
    REQUIRE(RegisterBudgets(entries).IsOk());
    CounterAdd(good, 3);
    DoSwap(15300 + g_swapCount);
    SubscribeBreach();
    ClearBreaches();
    BudgetCompareExecute();
    // 畸形项静默跳过（SnapshotCounterValue 未登记 id → 0，正阈值下永不超线）；
    // 其余项不受影响：恰 1 条合法项事件
    REQUIRE(g_breaches.size() == 1);
    REQUIRE(g_breaches[0].payload.metricId == good);
    REQUIRE(g_breaches[0].payload.value == 3.0);
    REQUIRE(g_breaches[0].payload.warnValue == 0.0);
    // 重复比对稳定性（畸形项持续跳过，不累积、不崩溃）
    ClearBreaches();
    BudgetCompareExecute();
    REQUIRE(g_breaches.size() == 1);
    REQUIRE(g_breaches[0].payload.metricId == good);
    EndCaseGuard();
    GateFlip(false);
}

// =============================================================================
// 并发场景（测试侧线程仅用于驱动契约角色，被测源码零线程符号——THR-R06 不受影响）
// =============================================================================

TEST_CASE("多线程并发Query混合面无竞态", "[concurrency][stress]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z = RegZone("qb.conc.queries");
    CounterAdd(z, 3);
    const core::u32 f0 = 16000 + g_swapCount;
    DoSwap(f0); // front 已发布；本用例并发窗口内零交换（窗口序列读侧契约保持）
    const core::u32 regSnapshot = g_regCount;
    std::atomic<bool> stop{false};
    std::atomic<core::u32> errs{0};
    // 读侧①：FrameStats 帧界稳定（无交换 → front 不变）
    std::thread t1([&stop, &errs, f0]() {
        const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
        core::u32 iters = 0;
        while (!stop.load(std::memory_order_relaxed) && iters < STRESS_SCALE &&
               SteadyClock::now() < deadline) {
            if (QueryFrameStats().frameIndex != f0) {
                errs.fetch_add(1, std::memory_order_relaxed);
            }
            ++iters;
        }
    });
    // 读侧②：ZoneReport 持权取得 + 树读取 + 释放（引用计数制跨线程安全）
    std::thread t2([&stop, &errs, regSnapshot]() {
        const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
        core::u32 iters = 0;
        while (!stop.load(std::memory_order_relaxed) && iters < STRESS_SCALE &&
               SteadyClock::now() < deadline) {
            const ZoneReportHandle h = QueryZoneReport();
            if (!h.IsValid()) {
                errs.fetch_add(1, std::memory_order_relaxed);
            } else {
                if (SnapshotZoneTree(h).entries.size() != regSnapshot) {
                    errs.fetch_add(1, std::memory_order_relaxed);
                }
                ZoneReportRelease(h);
            }
            ++iters;
        }
    });
    // 读侧③：计数器原子读 + 极限窗口（无并发交换，窗口读取契约合法）
    std::thread t3([&stop, &errs, z, f0]() {
        const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
        core::u32 iters = 0;
        while (!stop.load(std::memory_order_relaxed) && iters < STRESS_SCALE &&
               SteadyClock::now() < deadline) {
            if (QueryCounterValue(z) != 3) {
                errs.fetch_add(1, std::memory_order_relaxed);
            }
            const auto win = QueryFrameHistory(1);
            if (win.size() != 1 || win[0].frameIndex != f0) {
                errs.fetch_add(1, std::memory_order_relaxed);
            }
            ++iters;
        }
    });
    // 主线程（Game 角色亦为 [Any] 合法读侧）并发读取
    const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
    core::u32 iters = 0;
    while (!stop.load(std::memory_order_relaxed) && iters < STRESS_SCALE &&
           SteadyClock::now() < deadline) {
        const FrameStats q = QueryFrameStats();
        if (q.frameIndex != f0) {
            errs.fetch_add(1, std::memory_order_relaxed);
        }
        ++iters;
    }
    stop.store(true, std::memory_order_relaxed);
    t1.join();
    t2.join();
    t3.join();
    REQUIRE(errs.load() == 0);
    REQUIRE(AggResidueStats().snapshotPoolLeak == 0);
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("查询与交换点并发一致性持权跨交换", "[concurrency][stress]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z = RegZone("qb.conc.swap");
    SubmitTicks(z, 2);
    CounterAdd(z, 2); // 读侧③计数守恒断言供数（QueryCounterValue 读计数器面）
    const core::u32 f0 = 16100 + g_swapCount;
    DoSwap(f0);
    std::atomic<bool> stop{false};
    std::atomic<core::u32> nextFrame{f0 + 1};
    std::atomic<core::u32> swaps{0};
    std::atomic<core::u32> errs{0};
    std::thread writer([&stop, &nextFrame, &swaps]() {
        RunSwapWriter(stop, nextFrame, swaps, kConcWindowMs);
    });
    // 持权跨交换点：旧快照引用计数兜底，持有期内绝对有效、内容不可变
    const ZoneReportHandle held = QueryZoneReport();
    REQUIRE(held.IsValid());
    const core::u32 heldFrame = SnapshotFrameStats(held).frameIndex;
    // 读侧①：front 单调推进 + 持权旧快照不可变（查询与交换并发安全）
    std::thread r1([&stop, &errs, held, heldFrame]() {
        const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
        core::u32 lastSeen = heldFrame;
        core::u32 iters = 0;
        while (!stop.load(std::memory_order_relaxed) && iters < STRESS_SCALE &&
               SteadyClock::now() < deadline) {
            const FrameStats q = QueryFrameStats();
            if (q.frameIndex < lastSeen) {
                errs.fetch_add(1, std::memory_order_relaxed);
            }
            lastSeen = std::max(lastSeen, q.frameIndex);
            if (SnapshotFrameStats(held).frameIndex != heldFrame) {
                errs.fetch_add(1, std::memory_order_relaxed); // 旧快照不可变
            }
            ++iters;
        }
    });
    // 读侧②：树句柄反复取得/释放与交换点并发（无尾窗竞态）。帧内容随交换演化
    // （聚合树空 zone 剔除语义下 entries 规模跨帧可变）——不做跨帧内容恒等断言
    // （返修单 #1 真缺陷②：heldTree 取自首交换点、新 front 帧零记录，size 恒等
    // 断言恒真错，非竞态）；旧快照不可变性已由读侧① heldFrame 校验覆盖
    std::thread r2([&stop, &errs]() {
        const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
        core::u32 iters = 0;
        while (!stop.load(std::memory_order_relaxed) && iters < STRESS_SCALE &&
               SteadyClock::now() < deadline) {
            const ZoneReportHandle h = QueryZoneReport();
            if (!h.IsValid()) {
                errs.fetch_add(1, std::memory_order_relaxed);
            } else {
                (void)SnapshotZoneTree(h); // 仅验证视图可读不崩（内容演化合法）
                ZoneReportRelease(h);
            }
            ++iters;
        }
    });
    // 读侧③（主线程）：计数器原子读与交换点排空并发（守恒）
    const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
    core::u32 iters = 0;
    while (!stop.load(std::memory_order_relaxed) && iters < STRESS_SCALE &&
           SteadyClock::now() < deadline) {
        if (QueryCounterValue(z) < 2) {
            errs.fetch_add(1, std::memory_order_relaxed); // 计数单调不减（守恒）
        }
        ++iters;
    }
    stop.store(true, std::memory_order_relaxed);
    writer.join();
    r1.join();
    r2.join();
    REQUIRE(swaps.load() > 0);
    REQUIRE(errs.load() == 0);
    ZoneReportRelease(held);
    REQUIRE(AggResidueStats().snapshotPoolLeak == 0);
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("BudgetCompareExecute与持权读取并发", "[concurrency][stress]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z = RegZone("qb.conc.compare");
    CounterAdd(z, 2); // 每轮比对均超线（warn 0）→ 每轮 1 条事件
    std::vector<BudgetEntry> entries;
    entries.push_back(BudgetEntry{z, 0.0});
    REQUIRE(RegisterBudgets(entries).IsOk());
    const core::u32 f0 = 16200 + g_swapCount;
    DoSwap(f0);
    std::atomic<bool> stop{false};
    std::atomic<core::u32> errs{0};
    // [Profiler] 执行面模拟：比对线程单飞行（Publish 非主线程 → 仅入队）
    std::atomic<core::u32> compares{0};
    std::thread comparer([&stop, &compares]() {
        for (core::u32 i = 0; i < kCompareIters; ++i) {
            if (stop.load(std::memory_order_relaxed)) {
                break;
            }
            BudgetCompareExecute();
            compares.fetch_add(1, std::memory_order_relaxed);
        }
    });
    // 持权读取并发（无竞态 + 计数守恒）
    std::thread r1([&stop, &errs]() {
        const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
        core::u32 iters = 0;
        while (!stop.load(std::memory_order_relaxed) && iters < STRESS_SCALE &&
               SteadyClock::now() < deadline) {
            const ZoneReportHandle h = QueryZoneReport();
            if (h.IsValid()) {
                (void)SnapshotFrameStats(h);
                ZoneReportRelease(h);
            } else {
                errs.fetch_add(1, std::memory_order_relaxed);
            }
            ++iters;
        }
    });
    std::thread r2([&stop, &errs, z]() {
        const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
        core::u32 iters = 0;
        while (!stop.load(std::memory_order_relaxed) && iters < STRESS_SCALE &&
               SteadyClock::now() < deadline) {
            if (QueryCounterValue(z) < 2) {
                errs.fetch_add(1, std::memory_order_relaxed);
            }
            ++iters;
        }
    });
    // 主线程读侧
    const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
    core::u32 iters = 0;
    while (!stop.load(std::memory_order_relaxed) && iters < STRESS_SCALE &&
           SteadyClock::now() < deadline) {
        (void)QueryFrameStats();
        ++iters;
    }
    // 比对线程收尾后统一派发（单轮派发：入队轮次与派发轮次一致，payload 契约合法）
    comparer.join();
    stop.store(true, std::memory_order_relaxed);
    r1.join();
    r2.join();
    REQUIRE(compares.load() == kCompareIters);
    SubscribeBreach();
    ClearBreaches();
    const core::u32 dispatched = core::DispatchPending();
    REQUIRE(dispatched == kCompareIters); // 队列容量 1024 > 轮数：零丢弃精确对账
    REQUIRE(g_breaches.size() == kCompareIters);
    for (const CapturedBreach& c : g_breaches) {
        REQUIRE(c.eventId == g_breachEventId);
        REQUIRE(c.payload.metricId == z);
        REQUIRE(c.payload.value == 2.0);
        REQUIRE(c.payload.warnValue == 0.0);
    }
    REQUIRE(errs.load() == 0);
    REQUIRE(AggResidueStats().snapshotPoolLeak == 0);
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("查询与ZoneReportRelease并发引用计数守恒", "[concurrency][stress]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z = RegZone("qb.conc.release");
    SubmitTicks(z, 1);
    DoSwap(16300 + g_swapCount);
    // 跨线程持权移交：线程 A 取得 → 队列移交 → 线程 B 释放（Release [Any]）
    std::mutex mu;
    std::deque<ZoneReportHandle> handoff;
    std::atomic<core::u32> acquired{0};
    std::atomic<core::u32> released{0};
    std::atomic<bool> stop{false};
    std::thread producer([&stop, &mu, &handoff, &acquired]() {
        const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
        while (!stop.load(std::memory_order_relaxed) &&
               acquired.load(std::memory_order_relaxed) < STRESS_SCALE &&
               SteadyClock::now() < deadline) {
            const ZoneReportHandle h = QueryZoneReport();
            if (h.IsValid()) {
                {
                    std::lock_guard<std::mutex> lk(mu);
                    handoff.push_back(h);
                }
                acquired.fetch_add(1, std::memory_order_relaxed);
            }
        }
    });
    std::thread consumer([&stop, &mu, &handoff, &released]() {
        const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
        while (SteadyClock::now() < deadline &&
               (released.load(std::memory_order_relaxed) < STRESS_SCALE)) {
            ZoneReportHandle h;
            {
                std::lock_guard<std::mutex> lk(mu);
                if (handoff.empty()) {
                    continue;
                }
                h = handoff.front();
                handoff.pop_front();
            }
            ZoneReportRelease(h);
            released.fetch_add(1, std::memory_order_relaxed);
        }
    });
    const auto deadline = SteadyClock::now() + std::chrono::milliseconds(kConcWindowMs);
    while (SteadyClock::now() < deadline &&
           acquired.load(std::memory_order_relaxed) < STRESS_SCALE / 2) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    stop.store(true, std::memory_order_relaxed);
    producer.join();
    // 排空移交队列（有界：队列尺寸有限，逐条释放带截止时间）
    for (;;) {
        ZoneReportHandle h;
        {
            std::lock_guard<std::mutex> lk(mu);
            if (handoff.empty()) {
                break;
            }
            h = handoff.front();
            handoff.pop_front();
        }
        ZoneReportRelease(h);
        released.fetch_add(1, std::memory_order_relaxed);
    }
    consumer.join();
    REQUIRE(acquired.load() == released.load()); // 引用计数守恒（取得数 = 释放数）
    REQUIRE(AggResidueStats().snapshotPoolLeak == 0);
    // 槽池仍可用：交换点推进 + 持权读取正常
    DoSwap(16301 + g_swapCount);
    const ZoneReportHandle h = QueryZoneReport();
    REQUIRE(h.IsValid());
    ZoneReportRelease(h);
    EndCaseGuard();
    GateFlip(false);
}

// =============================================================================
// 性能场景（M7 回归基准；DEBUG 档放宽仅作冒烟防劣化）
// =============================================================================

TEST_CASE("Query面O1微基准", "[perf][stress]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z = RegZone("qb.perf.query");
    CounterAdd(z, 1);
    DoSwap(17000 + g_swapCount);
    // QueryFrameStats O(1)：单次开销均值预算
    core::u32 n = STRESS_SCALE;
    {
        const auto t0 = SteadyClock::now();
        core::u64 acc = 0;
        for (core::u32 i = 0; i < n; ++i) {
            acc += QueryFrameStats().frameIndex;
        }
        const auto us = std::chrono::duration<double, std::micro>(SteadyClock::now() - t0).count();
        REQUIRE(acc == static_cast<core::u64>(n) * (17000 + g_swapCount - 1));
        REQUIRE(us / static_cast<double>(n) < kQueryBudgetUs);
    }
    // QueryCounterValue O(1)
    {
        const auto t0 = SteadyClock::now();
        core::u64 acc = 0;
        for (core::u32 i = 0; i < n; ++i) {
            acc += QueryCounterValue(z);
        }
        const auto us = std::chrono::duration<double, std::micro>(SteadyClock::now() - t0).count();
        REQUIRE(acc == static_cast<core::u64>(n));
        REQUIRE(us / static_cast<double>(n) < kQueryBudgetUs);
    }
    // QueryZoneReport 取得 + 树视图 + 释放 O(1)
    n = STRESS_SCALE / 2;
    {
        const auto t0 = SteadyClock::now();
        core::u32 okCount = 0;
        for (core::u32 i = 0; i < n; ++i) {
            const ZoneReportHandle h = QueryZoneReport();
            if (h.IsValid()) {
                (void)SnapshotZoneTree(h);
                ZoneReportRelease(h);
                ++okCount;
            }
        }
        const auto us = std::chrono::duration<double, std::micro>(SteadyClock::now() - t0).count();
        REQUIRE(okCount == n);
        REQUIRE(us / static_cast<double>(n) < kZoneReportBudgetUs);
    }
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("预算比对128项0.1ms基准", "[perf][stress]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z = RegZone("qb.perf.compare");
    CounterAdd(z, 5); // 全表 128 项均超线（每轮比对 128 次发布——零订阅者同步广播）
    std::vector<BudgetEntry> entries;
    for (core::u32 i = 0; i < kBudgetTableSlots; ++i) {
        entries.push_back(BudgetEntry{z, 0.0});
    }
    REQUIRE(RegisterBudgets(entries).IsOk());
    DoSwap(17100 + g_swapCount);
    // 摘除订阅（若前序用例已挂）：基准口径 = 纯比对 + 发布执行开销
    if (g_breachSub.IsValid()) {
        core::Unsubscribe(g_breachSub);
        g_breachSub = core::SubToken::Null();
    }
    constexpr core::u32 kPerfIters = 256;
    const auto t0 = SteadyClock::now();
    for (core::u32 i = 0; i < kPerfIters; ++i) {
        BudgetCompareExecute();
        if (SteadyClock::now() - t0 > std::chrono::seconds(20)) {
            FAIL("预算比对基准超时（截止时间护栏）");
            break;
        }
    }
    const auto ms = std::chrono::duration<double, std::milli>(SteadyClock::now() - t0).count();
    REQUIRE(ms / static_cast<double>(kPerfIters) < kCompareBudgetMs); // 计入交换点 ≤0.1ms 口径
    EndCaseGuard();
    GateFlip(false);
}

TEST_CASE("稳态零分配比对与交换循环", "[perf][stress]") {
    REQUIRE(EnsureReady());
    GateFlip(true);
    const ZoneId z = RegZone("qb.perf.zeroalloc");
    std::vector<BudgetEntry> entries;
    entries.push_back(BudgetEntry{z, 0.0});
    REQUIRE(RegisterBudgets(entries).IsOk());
    CounterAdd(z, 1);
    DoSwap(17200 + g_swapCount);
    // 摘除订阅：发布零订阅者同步广播（DEP-R09 单向面，测试侧零分配路径）
    if (g_breachSub.IsValid()) {
        core::Unsubscribe(g_breachSub);
        g_breachSub = core::SubToken::Null();
    }
    ClearBreaches();
    // 稳态进入：先空转两轮排空噪声
    DoSwap(17201 + g_swapCount);
    BudgetCompareExecute();
    const core::MemStats s0 = core::MemQueryStats(core::MemTag::Profiler);
    constexpr core::u32 kSteadyIters = 64;
    for (core::u32 i = 0; i < kSteadyIters; ++i) {
        CounterAdd(z, 1);
        DoSwap(17210 + i); // 交换点全序列（排空/聚合/快照/交换/环形推进）
        BudgetCompareExecute(); // 超线发布（静态槽载荷，零堆分配载体——MEM-R05）
    }
    const core::MemStats s1 = core::MemQueryStats(core::MemTag::Profiler);
    REQUIRE(s1.liveCount == s0.liveCount); // MEM-R05：稳态 0 堆分配（Profiler Tag 记账）
    REQUIRE(s1.liveBytes == s0.liveBytes);
    EndCaseGuard();
    GateFlip(false);
}
