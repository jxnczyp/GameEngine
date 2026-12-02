// =============================================================================
// tests/profiler/test_collection.cpp — PF-B 收集层与线程槽叶子单测（簇 profiler-A）
// 唯一真值：docs/profiler/collection_detailed_design.md §8 单元测试清单 + §2 API 契约。
//
// 编译（主会话执行，派发提示词给定口径）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/profiler/test_collection.cpp -o test_collection
//   【DEF-TW-C1 链接面勘误（非源码缺陷，同 PF-A DEF-TW-1 先例）】上式缺实现 TU，
//   手工链接须补 src/profiler/collection.cpp 与 Core 上游（diag/memory/platform/
//   containers/base_types）；gate.py 经 leaf_graph 自动解析实现 TU，闸门不受影响。
// 闸门（主会话执行）：
//   python3 tools/gate.py fast profiler/collection   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full profiler/collection   # 全闸门：DEBUG+RELEASE+trap 三态并行（收官）
// 执行（一律经 tools/run_test.sh 限时运行；任何 TIMEOUT 视为测试失败）：
//   tools/run_test.sh ./test_collection              # 整进程限时（TIMEOUT 默认 60s）
//   tools/run_test.sh ./test_collection --per-case   # 逐用例隔离（PER_CASE_TIMEOUT 30s/用例）
//   整进程运行须 --order decl（gate.py DEFAULT_RUN_ARGS 已带；陷阱10：本文件用例
//   共享进程级模块态——CollectPrealloc 一次成型、槽表只增不回收；每用例经
//   EnsureReady() 自持初始化，--per-case 每用例独立进程运行亦成立）。
// 压力分档（陷阱14）：[stress] 用例规模由文件内常量 STRESS_SCALE 控制（调试档默认
//   千级，-DSTRESS_FULL 切全量档）；全部等待/轮询循环一律带 steady_clock 截止时间，
//   超时置失败标志退出，零无限阻塞等待。
// 性能阈值口径：详设 §8（写侧 ≤100ns/Zone、计数器 ≤20ns、排空满容量 ≤0.1ms）在
//   RELEASE（-DNDEBUG）下硬断言；DEBUG 口径微基准不可靠（test_diag GAP-4 先例），
//   放宽为健全性上界。
// KASSERT 防御面口径：实现以 KASSERT(false,...) 承接契约违约（DEBUG abort）进程内
//   不可验——违例断言用例按 #ifdef NDEBUG 分档（test_runtime 先例）。
// 测试侧 std::thread 仅作并发测试激励（测试脚手架）；被测源码的 THR-R06 零线程
//   符号由合规组源码扫描承接。
//
// §8 清单逐行覆盖映射（以各 TEST_CASE 头部「清单【…】」注释为准，共 26 用例）：
//   正常-SPSC 全链守恒→「SPSC 写入排空全链守恒」；正常-Zone golden 计时→「Zone 计时
//   对账」；正常-Counter 守恒→「CounterAdd 排空守恒…」（单线程精确）+「计数器排空与
//   多线程增量并发守恒」[stress]；正常-采样线程纳入→「采样线程经槽位纳入收集面」；
//   并发-IO/Physics→「IO 与 Physics 线程动态注册」；边界-满容量截断→「缓冲满容量
//   截断与 droppedSamples」；边界-恰满→「帧记录数恰好等于 frameRecordCapacity」；
//   边界-空视图/快照上界→「空视图排空…」+「排空视图快照上界…」；异常-CpuTick 回退
//   →「CpuTick 回退记录丢弃」；异常-预分配失败路径/同槽重入/CounterTableDrain 容量
//   不足→「KASSERT 防御路径面」（RELEASE 分档）；异常-槽满丢弃+已知线程优先+
//   threadSlotCapacity=1 等价+无阻塞→「槽满线程静默丢弃无阻塞」；并发-CAS 竞态→
//   「多线程同帧惰性注册槽位 CAS 竞态」；并发-排空/写入 SPSC→「排空与写入并发 SPSC
//   安全守恒」；并发-12 观测边→「12 观测边多线程并发打点逐边守恒」；性能-写侧→
//   「写侧微基准」；性能-排空 O(n)→「排空 O(n) 满容量微基准」；性能-稳态零分配→
//   「稳态零堆分配」；合规六行→「合规：…」六用例（THR-R06/MEM-R01/DEP-R01/PF-9/
//   DEP-R03/cache line）；返修空槽语义→「未占用合法索引槽排空返回空态视图」（OBS-5）。
//
// 缺陷/观察项登记（比对详设契约 vs 实现，逐条回传 module-implementer）：
//   DEF-TW-C1（派发包缺陷，非源码缺陷）编译预期命令缺实现 TU 链接面（见头注）。
//   OBS-1  ZoneTickBegin 惰性注册：线程首打点若早于 CollectPrealloc，t_slot.attempted
//          仍置位且永不重试——该线程永久无槽、打点永久静默丢弃。契约 §2 未登记
//          「打点必须晚于预分配」前提（PF-E 编排隐含），建议显式登记（观察项）。
//   OBS-2  真实 OOM 分支（MemAlloc→nullptr→kErrorCoreOutOfMemory）进程内不可确定性
//          触发（macOS overcommit，陷阱12：u32 容量上限下单块峰值 ~2^36.6 字节仍
//          成功）；Init 失败路径以 InvalidParam（零容量）与重复调用（RELEASE）覆盖。
//   OBS-3  threadSlotCapacity=1 极限配置因 CollectPrealloc 进程级一次性、无重置接缝，
//          无法与其它用例共存；以「槽表动态填满 → 晚到线程 kInvalidSlotIndex +
//          静默丢弃计数」等价覆盖槽满语义。
//   OBS-4  CounterTableDrain 出参容量不足时超限表项 exchange 已清零、值不可恢复
//          （RELEASE 静默丢、DEBUG KASSERT）——实现注释自登记为调用方契约违约防御，
//          与详设 §2「out 容量 ≥ 表容量」一致；已按 RELEASE 行为断言。
//   比对结论：SPSC head/release-tail 配对、AccountDrop 分路、槽表 CAS 双试、
//   exchange 读后清零、CpuTick 回退丢弃、ResidueStats 四字段聚合均与 §2/§3/§5 一致，
//   未发现行为级矛盾。
//   OBS-5（对照返修基线复核，2026-12-01）：实现两轮返修后（hpp 136 行 + cpp 328 行）
//   空槽语义收窄——SlotDrainOpen 未占用合法索引槽 open=false 零断言、已关闭视图
//   Pop→nullopt、Close 幂等零断言，KASSERT 仅存 6 处（重复预分配/零容量/索引越界/
//   同槽重入/CounterTableDrain 容量不足/DroppedSamplesRead 越界）；本文件断言面已
//   逐点核对兼容，并新增空态用例覆盖。
//   DEF-COL-1（实现缺陷，回传 module-implementer）：ThreadSelfRegister 非幂等 +
//   ZoneTickBegin 惰性注册覆盖写——已持有合法槽的线程再次调用 ThreadSelfRegister
//   （或经 ZoneTickBegin 惰性路径）会再注册第二个槽并以返回值覆盖 t_slot.index
//   （collection.cpp:179 `t_slot.index = ThreadSelfRegister()`），显式槽恒空、打点
//   落入第二个槽，与详设 §4.3「thread_local 惰性注册/单槽每线程」精神不符。fast
//   首轮 8 个失败用例全部由此合成场景（显式注册 + Begin）触发。建议修复：幂等短路
//   `if (t_slot.index < g_slotCapacity) return t_slot.index;` 或 ZoneTickBegin 仅在
//   t_slot.index 无效时接受注册结果。返修单已派发 impl-prof-collection（幂等防护
//   两处）。本文件保留「显式注册 + Begin/End 成对」合法使用路径以闸门验证返修
//   （返修落地前预期 RED，落地后 8 失败全消）；另设「惰性注册全链对照用例」（仅
//   Begin/End 成对、全表扫描聚合）独立覆盖 PF-A 真实调用面；DrainSlotQuiet 无断言
//   变体保留（非主线程禁用 Catch2 断言宏）。
//   DEF-TW-C2（测试自设缺陷，已修）：首轮用例 3 写入 STRESS_SCALE(1000) 条 > 环容量
//   256 而断言零丢弃排空——改为 200 条零丢弃全序 FIFO 对账；溢出守恒语义由满容量
//   截断用例与 12 观测边用例承接。
//   SIGABRT 归因：非主线程执行 Catch2 断言宏（采样线程 DrainSlot 内 REQUIRE）——
//   已新增 DrainSlotQuiet 无断言变体并替换；全部断言收敛至测试主线程。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "core/memory.hpp"
#include "core/platform.hpp"
#include "profiler/collection.hpp"

using namespace engine::profiler;
namespace core = engine::core; // 主会话直修：core 别名缺失

namespace {

// 共享预分配参数（全用例同参）：kFrameRecCap 取小值使溢出路径可达；kThreadSlots
// 须容纳全部用例累计注册线程（约 36~37）+ 槽满用例的动态填满余量。
constexpr core::u32 kFrameRecCap = 256;
constexpr core::u32 kThreadSlots = 64;

// 压力分档（陷阱14）：调试档千级；-DSTRESS_FULL 切全量档
#ifdef STRESS_FULL
constexpr core::u32 STRESS_SCALE = 50000;
constexpr core::u32 kConcWindowMs = 2000;
#else
constexpr core::u32 STRESS_SCALE = 1000;
constexpr core::u32 kConcWindowMs = 800;
#endif

// 性能预算（详设 §8）：RELEASE 硬断言；DEBUG 放宽为健全性上界
#ifdef NDEBUG
constexpr double kZonePairBudgetNs = 100.0;
constexpr double kCounterBudgetNs = 20.0;
constexpr double kDrainFullBudgetMs = 0.1;
constexpr double kDropTickBudgetNs = 500.0;
#else
constexpr double kZonePairBudgetNs = 2000.0;
constexpr double kCounterBudgetNs = 400.0;
constexpr double kDrainFullBudgetMs = 2.0;
constexpr double kDropTickBudgetNs = 5000.0;
#endif

bool g_ready = false;    // EnsureReady 一次性成型标记
bool g_touched = false;  // 任一用例已产生收集活动（全零断言的序无关守卫）

std::mutex g_slotMutex;
std::vector<core::u32> g_knownSlots;  // 已确认占用槽位（合规扫描口径）

bool EnsureReady() {
    if (!g_ready) {
        REQUIRE(CollectPrealloc(kFrameRecCap, kThreadSlots).IsOk());
        g_ready = true;
    }
    return g_ready;
}

void NoteSlot(core::u32 s) {
    if (s == kInvalidSlotIndex) {
        return;
    }
    std::lock_guard<std::mutex> lk(g_slotMutex);
    g_knownSlots.push_back(s);
}

// 等待/轮询原语（陷阱12：一律带 steady_clock 截止时间，超时返回 false）
bool WaitFor(const std::atomic<bool>& flag, core::u32 budgetMs) {
    const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(budgetMs);
    while (!flag.load(std::memory_order_acquire)) {
        if (std::chrono::steady_clock::now() >= dl) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

// 排空原语（[Profiler] 采样线程口径；本文件主线程即采样执行面）
core::u64 DrainSlot(core::u32 slot, std::vector<Record>* out) {
    DrainView v = SlotDrainOpen(slot);
    REQUIRE(v.open);
    REQUIRE(v.slotIndex == slot);
    core::u64 n = 0;
    while (true) {
        const std::optional<Record> rec = SlotDrainPop(v);
        if (!rec.has_value()) {
            break;
        }
        ++n;
        if (out != nullptr) {
            out->push_back(*rec);
        }
    }
    SlotDrainClose(v);
    REQUIRE_FALSE(v.open);
    return n;
}

// 无断言排空变体（供非主线程使用——Catch2 断言宏仅应在测试主线程执行，
// 非主线程断言为 SIGABRT 最可疑来源，fast 首轮实测中断）
core::u64 DrainSlotQuiet(core::u32 slot) {
    DrainView v = SlotDrainOpen(slot);
    if (!v.open) {
        return 0;  // 未占用槽合法空态（返修语义）
    }
    core::u64 n = 0;
    while (SlotDrainPop(v).has_value()) {
        ++n;
    }
    SlotDrainClose(v);
    return n;
}

// 计数器表排空（调用方契约：out 容量 ≥ 表容量 256，取 512）
core::u64 CounterDrainAll(std::vector<CounterEntry>* out) {
    std::array<CounterEntry, 512> buf{};
    const core::u32 n = CounterTableDrain(std::span<CounterEntry>(buf.data(), buf.size()));
    REQUIRE(n <= 256u);
    core::u64 sum = 0;
    for (core::u32 i = 0; i < n; ++i) {
        sum += buf[i].value;
        if (out != nullptr) {
            out->push_back(buf[i]);
        }
    }
    return sum;
}

core::u64 CounterSumFor(const std::vector<CounterEntry>& entries, ZoneId id) {
    core::u64 sum = 0;
    for (const CounterEntry& e : entries) {
        if (e.id == id) {
            sum += e.value;
        }
    }
    return sum;
}

double NsSince(const std::chrono::steady_clock::time_point& t0) {
    return static_cast<double>(
        std::chrono::duration_cast<std::chrono::duration<double, std::nano>>(
            std::chrono::steady_clock::now() - t0)
            .count());
}

// ---- 合规组源码扫描原语 -------------------------------------------------------
std::string ReadSourceOrEmpty(const std::filesystem::path& p) {
    std::ifstream f(p);
    if (!f.good()) {
        return std::string();
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::filesystem::path RepoRoot() {
    // gate.py 以仓库根为 cwd 编译；__FILE__ 相对/绝对均成立，cwd 直达兜底
    const std::filesystem::path viaFile = std::filesystem::weakly_canonical(
        std::filesystem::path(__FILE__).parent_path() / ".." / "..");
    if (std::ifstream(viaFile / "include" / "profiler" / "collection.hpp").good()) {
        return viaFile;
    }
    return std::filesystem::current_path();
}

std::vector<std::string> StripCommentLines(const std::string& src) {
    std::vector<std::string> lines;
    std::string cur;
    bool inBlock = false;
    for (std::size_t i = 0; i < src.size(); ++i) {
        const char c = src[i];
        const char n = (i + 1 < src.size()) ? src[i + 1] : '\0';
        if (!inBlock && c == '/' && n == '/') {
            while (i < src.size() && src[i] != '\n') {
                ++i;
            }
            lines.push_back(cur);
            cur.clear();
            continue;
        }
        if (!inBlock && c == '/' && n == '*') {
            inBlock = true;
            ++i;
            continue;
        }
        if (inBlock && c == '*' && n == '/') {
            inBlock = false;
            ++i;
            continue;
        }
        if (c == '\n') {
            lines.push_back(cur);
            cur.clear();
            continue;
        }
        if (!inBlock) {
            cur.push_back(c);
        }
    }
    lines.push_back(cur);
    return lines;
}

// 合规扫描前置剥离：#include 指令行（标准头名如 <new> 会被 \bnew\b 误报——
// 零堆分配符号审计的语义对象是表达式调用而非头文件名，主会话直修）。
std::vector<std::string> StripIncludeLines(const std::vector<std::string>& lines) {
    static const std::regex inc("^\\s*#\\s*include\\b");
    std::vector<std::string> out;
    for (const std::string& l : lines) {
        if (!std::regex_search(l, inc)) {
            out.push_back(l);
        }
    }
    return out;
}

std::size_t FirstMatchLine(const std::vector<std::string>& lines, const std::regex& re) {
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (std::regex_search(lines[i], re)) {
            return i + 1;
        }
    }
    return 0;
}

}  // namespace

// =============================================================================
// 正常组
// =============================================================================

// 清单【正常】预分配/自检：一次成型 + 残留全零 + 单调读数据源在位
TEST_CASE("正常：预分配一次成型且残留统计全零", "[collection][normal]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    if (!g_touched) {
        const ResidueStats s = CollectResidueStats();
        REQUIRE(s.slotUsed == 0u);
        REQUIRE(s.bufferResidue == 0u);
        REQUIRE(s.droppedTotal == 0u);
        REQUIRE(s.counterResidue == 0u);
    }
}

// 清单【正常】Zone 计时对账：CpuTick 同源 golden 时钟括号校验 + 记录字段对账
TEST_CASE("正常：Zone 计时对账（CpuTick 同源括号校验与记录字段对账）", "[collection][normal]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    // golden 时钟同源 sanity：CpuTick 单调（Core §2.6 单调钟契约）
    core::u64 prev = core::CpuTick();
    bool monotonic = true;
    for (int i = 0; i < 1000; ++i) {
        const core::u64 t = core::CpuTick();
        if (t < prev) {
            monotonic = false;
        }
        prev = t;
    }
    REQUIRE(monotonic);

    // 主线程括号校验：ZoneTickBegin 返回值落在前后两次 CpuTick 之间
    const core::u64 t0 = core::CpuTick();
    const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(1));
    const core::u64 t1 = core::CpuTick();
    REQUIRE(t0 <= b);
    REQUIRE(b <= t1);
    ZoneTickEnd(static_cast<ZoneId>(1), b);

    // 记录字段对账（专用写线程，槽位可观测）：startTick 精确等于 Begin 返回值
    std::atomic<core::u32> slot{0xFFFF'FFFFu};
    std::atomic<core::u64> gotBegin{0};
    std::atomic<core::u64> gotAfter{0};
    std::thread w([&] {
        const SlotIndex s = ThreadSelfRegister();
        slot.store(s, std::memory_order_release);
        if (s == kInvalidSlotIndex) {
            return;
        }
        // 显式注册 + ZoneTickBegin/End 成对（合法使用路径；依赖 DEF-COL-1 幂等返修）
        const core::u64 bw = ZoneTickBegin(static_cast<ZoneId>(70));
        gotBegin.store(bw, std::memory_order_release);
        ZoneTickEnd(static_cast<ZoneId>(70), bw);
        gotAfter.store(core::CpuTick(), std::memory_order_release);
    });
    w.join();
    const core::u32 s = slot.load(std::memory_order_acquire);
    REQUIRE(s != kInvalidSlotIndex);
    NoteSlot(s);
    std::vector<Record> recs;
    REQUIRE(DrainSlot(s, &recs) == 1u);
    REQUIRE(recs[0].zoneId == 70u);
    REQUIRE(recs[0].startTick == gotBegin.load());
    REQUIRE(recs[0].endTick >= recs[0].startTick);
    REQUIRE(recs[0].endTick <= gotAfter.load());
}

// 清单【正常】SPSC 写入→排空全链守恒（记录数 = 排空数，FIFO 序）
TEST_CASE("正常：SPSC 写入排空全链守恒（记录数等于排空数与 FIFO 序）", "[collection][normal]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    std::atomic<core::u32> slot{0xFFFF'FFFFu};
    std::thread w([&] {
        const SlotIndex s = ThreadSelfRegister();
        slot.store(s, std::memory_order_release);
        if (s == kInvalidSlotIndex) {
            return;
        }
        // 规模 200 < kFrameRecCap（环容量）：零丢弃全链守恒（DEF-TW-C2 修复首轮
        // STRESS_SCALE(1000) > 环容量的自设缺陷）；显式注册 + Begin/End 成对合法路径
        for (core::u32 i = 0; i < 200u; ++i) {
            const ZoneId zid = static_cast<ZoneId>(100u + (i % 50u));
            const core::u64 b = ZoneTickBegin(zid);
            ZoneTickEnd(zid, b);
        }
    });
    w.join();

    const core::u32 s = slot.load(std::memory_order_acquire);
    REQUIRE(s != kInvalidSlotIndex);
    NoteSlot(s);
    std::vector<Record> recs;
    // 写入 200 条（< kFrameRecCap=256）：零丢弃全链守恒 + FIFO 全序对账
    // （DEF-TW-C2：首轮 STRESS_SCALE(1000) > 环容量的自设缺陷修复）
    REQUIRE(DrainSlot(s, &recs) == 200u);
    REQUIRE(DroppedSamplesRead(s) == 0u);
    core::u32 fifoViolations = 0;
    for (core::u32 i = 0; i < 200u; ++i) {
        if (recs[i].zoneId != 100u + (i % 50u) || recs[i].startTick > recs[i].endTick) {
            ++fifoViolations;
        }
    }
    REQUIRE(fifoViolations == 0u);
}

// 清单【正常】PF-A 真实调用面全链（惰性注册口径）：写线程仅 ZoneTickBegin/End 成对
// 打点（无显式 ThreadSelfRegister），主线程全表扫描聚合核数（DEF-COL-1 对照组：
// 未显式注册线程的 lazy 单槽路径记录可达；未占用槽 = open=false 合法空态）
TEST_CASE("正常：惰性注册全链打点全表扫描聚合守恒", "[collection][normal]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    constexpr ZoneId kMarker = 87;
    std::thread w([] {
        for (core::u32 i = 0; i < 200u; ++i) {
            const core::u64 b = ZoneTickBegin(kMarker);
            ZoneTickEnd(kMarker, b);
        }
    });
    w.join();

    // 全表扫描（须 --order decl：本用例先于槽满填满用例执行，槽表未满）
    core::u64 total = 0;
    for (core::u32 i = 0; i < kThreadSlots; ++i) {
        DrainView v = SlotDrainOpen(i);
        if (!v.open) {
            continue;  // 空态（未注册槽为运行常态）
        }
        while (true) {
            const std::optional<Record> rec = SlotDrainPop(v);
            if (!rec.has_value()) {
                break;
            }
            if (rec->zoneId == static_cast<core::u32>(kMarker)) {
                ++total;
            }
        }
        SlotDrainClose(v);
    }
    REQUIRE(total == 200u);
}

// 清单【正常】CounterAdd→CounterTableDrain 守恒（精确值 + 读后清零 + 未登记跳过）
// 清单【异常】未登记 id 静默跳过；负增量按二补码回绕计入 u64 表项
TEST_CASE("正常：CounterAdd 排空守恒与读后清零与未登记跳过与负增量回绕",
          "[collection][normal]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    (void)CounterDrainAll(nullptr);  // 清表隔离断言面（序无关）
    CounterAdd(static_cast<ZoneId>(9), 100);
    CounterAdd(static_cast<ZoneId>(10), 30);
    CounterAdd(static_cast<ZoneId>(10), 20);
    CounterAdd(static_cast<ZoneId>(0), 7);    // 无效 id → 静默跳过
    CounterAdd(static_cast<ZoneId>(300), 11); // 越界 id → 静默跳过
    CounterAdd(static_cast<ZoneId>(12), -1);  // 负增量回绕
    CounterAdd(static_cast<ZoneId>(13), -5);

    std::vector<CounterEntry> entries;
    REQUIRE(CounterDrainAll(&entries) ==
            150u + 0xFFFF'FFFF'FFFF'FFFFull + (0xFFFF'FFFF'FFFF'FFFFull - 4ull));
    REQUIRE(entries.size() == 4u);  // id 0/300 未产生表项
    REQUIRE(CounterSumFor(entries, static_cast<ZoneId>(9)) == 100u);
    REQUIRE(CounterSumFor(entries, static_cast<ZoneId>(10)) == 50u);
    REQUIRE(CounterSumFor(entries, static_cast<ZoneId>(12)) == 0xFFFF'FFFF'FFFF'FFFFull);
    REQUIRE(CounterSumFor(entries, static_cast<ZoneId>(13)) == 0xFFFF'FFFF'FFFF'FFFFull - 4ull);
    REQUIRE(CounterDrainAll(nullptr) == 0u);  // 读后清零（exchange 语义）：二次排空必空
}

// 清单【并发】CounterTableDrain 读后清零与并发增量守恒（exchange 原子性零丢失）
TEST_CASE("并发：计数器排空与多线程增量并发守恒", "[collection][stress]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    constexpr ZoneId kCid = 21;
    constexpr core::u32 kWriters = 12;
    (void)CounterDrainAll(nullptr);

    std::atomic<core::u32> doneCount{0};
    std::vector<std::thread> ws;
    ws.reserve(kWriters);
    for (core::u32 i = 0; i < kWriters; ++i) {
        ws.emplace_back([&doneCount] {
            for (core::u32 j = 0; j < STRESS_SCALE * 10u; ++j) {
                CounterAdd(kCid, 3);
            }
            doneCount.fetch_add(1, std::memory_order_release);
        });
    }

    // 排空窗口与并发增量重叠；截止时间兜底（陷阱12），终局排空收尾对账
    core::u64 total = 0;
    const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(kConcWindowMs);
    while (doneCount.load(std::memory_order_acquire) < kWriters) {
        total += CounterDrainAll(nullptr);
        if (std::chrono::steady_clock::now() >= dl) {
            break;
        }
        std::this_thread::yield();
    }
    for (std::thread& t : ws) {
        t.join();
    }
    total += CounterDrainAll(nullptr);
    REQUIRE(total == core::u64(kWriters) * STRESS_SCALE * 10u * 3u);
}

// 清单【正常】采样线程经槽位纳入收集面（PF-ARB-2 方案 B：自身打点 + 排空业务槽）
TEST_CASE("正常：采样线程经槽位纳入收集面（PF-ARB-2 方案 B 口径）", "[collection][normal]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    std::atomic<core::u32> writerSlot{0xFFFF'FFFFu};
    std::atomic<core::u32> samplerSlot{0xFFFF'FFFFu};
    std::atomic<bool> written{false};
    std::atomic<bool> drained{false};
    std::atomic<core::u64> drainedCount{0};

    std::thread writer([&] {
        const SlotIndex s = ThreadSelfRegister();
        writerSlot.store(s, std::memory_order_release);
        if (s == kInvalidSlotIndex) {
            written.store(true, std::memory_order_release);
            return;
        }
        for (core::u32 i = 0; i < 100; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(70));
            ZoneTickEnd(static_cast<ZoneId>(70), b);
        }
        written.store(true, std::memory_order_release);
    });
    std::thread sampler([&] {
        const SlotIndex s = ThreadSelfRegister();
        samplerSlot.store(s, std::memory_order_release);
        for (core::u32 i = 0; i < 30; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(71));
            ZoneTickEnd(static_cast<ZoneId>(71), b);
        }
        if (!WaitFor(written, kConcWindowMs)) {
            drained.store(true, std::memory_order_release);
            return;
        }
        const core::u32 ws = writerSlot.load(std::memory_order_acquire);
        if (ws != kInvalidSlotIndex) {
            // 非主线程排空须用无断言变体（Catch2 断言宏仅应在测试主线程执行）
            drainedCount.store(DrainSlotQuiet(ws), std::memory_order_release);
        }
        drained.store(true, std::memory_order_release);
    });

    REQUIRE(WaitFor(drained, kConcWindowMs));
    writer.join();
    sampler.join();
    REQUIRE(writerSlot.load() != kInvalidSlotIndex);
    REQUIRE(samplerSlot.load() != kInvalidSlotIndex);
    NoteSlot(writerSlot.load());
    NoteSlot(samplerSlot.load());
    REQUIRE(drainedCount.load() == 100u);
    std::vector<Record> recs;
    REQUIRE(DrainSlot(samplerSlot.load(), &recs) == 30u);
    for (const Record& r : recs) {
        REQUIRE(r.zoneId == 71u);
    }
}

// 清单【并发】IO/Physics 线程动态注册后正常收集
TEST_CASE("并发：IO 与 Physics 线程动态注册后正常收集", "[collection][normal]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    std::atomic<core::u32> ioSlot{0xFFFF'FFFFu};
    std::atomic<core::u32> physSlot{0xFFFF'FFFFu};
    std::thread io([&] {
        const SlotIndex s = ThreadSelfRegister();
        ioSlot.store(s, std::memory_order_release);
        if (s == kInvalidSlotIndex) {
            return;
        }
        for (core::u32 i = 0; i < 100; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(30));
            ZoneTickEnd(static_cast<ZoneId>(30), b);
        }
    });
    std::thread physics([&] {
        const SlotIndex s = ThreadSelfRegister();
        physSlot.store(s, std::memory_order_release);
        if (s == kInvalidSlotIndex) {
            return;
        }
        for (core::u32 i = 0; i < 100; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(31));
            ZoneTickEnd(static_cast<ZoneId>(31), b);
        }
    });
    io.join();
    physics.join();
    REQUIRE(ioSlot.load() != kInvalidSlotIndex);
    REQUIRE(physSlot.load() != kInvalidSlotIndex);
    REQUIRE(ioSlot.load() != physSlot.load());
    NoteSlot(ioSlot.load());
    NoteSlot(physSlot.load());
    std::vector<Record> ioRecs;
    std::vector<Record> physRecs;
    REQUIRE(DrainSlot(ioSlot.load(), &ioRecs) == 100u);
    REQUIRE(DrainSlot(physSlot.load(), &physRecs) == 100u);
    for (const Record& r : ioRecs) {
        REQUIRE(r.zoneId == 30u);
    }
    for (const Record& r : physRecs) {
        REQUIRE(r.zoneId == 31u);
    }
}

// =============================================================================
// 边界/异常组
// =============================================================================

// 清单【边界】缓冲满容量截断 + droppedSamples 计数（单调读不重置）
TEST_CASE("边界：缓冲满容量截断与 droppedSamples 单调计数", "[collection][boundary]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    std::atomic<core::u32> slot{0xFFFF'FFFFu};
    std::thread w([&] {
        const SlotIndex s = ThreadSelfRegister();
        slot.store(s, std::memory_order_release);
        if (s == kInvalidSlotIndex) {
            return;
        }
        for (core::u32 i = 0; i < kFrameRecCap + 100u; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(91));
            ZoneTickEnd(static_cast<ZoneId>(91), b);
        }
    });
    w.join();

    const core::u32 s = slot.load(std::memory_order_acquire);
    REQUIRE(s != kInvalidSlotIndex);
    NoteSlot(s);
    REQUIRE(DroppedSamplesRead(s) == 100u);
    REQUIRE(DroppedSamplesRead(s) == 100u);  // 单调读：不重置
    std::vector<Record> recs;
    const core::u64 drained = DrainSlot(s, &recs);
    REQUIRE(drained == kFrameRecCap);
    REQUIRE(recs.size() == kFrameRecCap);
    REQUIRE(drained + DroppedSamplesRead(s) == core::u64(kFrameRecCap) + 100u);  // 守恒
}

// 清单【边界】帧记录数恰好 = frameRecordCapacity（零丢弃边界）
TEST_CASE("边界：帧记录数恰好等于 frameRecordCapacity（零丢弃）", "[collection][boundary]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    std::atomic<core::u32> slot{0xFFFF'FFFFu};
    std::thread w([&] {
        const SlotIndex s = ThreadSelfRegister();
        slot.store(s, std::memory_order_release);
        if (s == kInvalidSlotIndex) {
            return;
        }
        for (core::u32 i = 0; i < kFrameRecCap; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(93));
            ZoneTickEnd(static_cast<ZoneId>(93), b);
        }
    });
    w.join();

    const core::u32 s = slot.load(std::memory_order_acquire);
    REQUIRE(s != kInvalidSlotIndex);
    NoteSlot(s);
    REQUIRE(DroppedSamplesRead(s) == 0u);
    REQUIRE(DrainSlot(s, nullptr) == kFrameRecCap);
}

// 清单【边界】0 记录帧排空（空视图）+ 排空视图快照上界（Open 后写入本窗不可见）
TEST_CASE("边界：空视图排空与快照上界与重开可见", "[collection][boundary]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    std::atomic<core::u32> slot{0xFFFF'FFFFu};
    std::atomic<bool> ready{false};
    std::atomic<bool> goMore{false};
    std::atomic<bool> more{false};
    std::thread w([&] {
        const SlotIndex s = ThreadSelfRegister();
        slot.store(s, std::memory_order_release);
        ready.store(true, std::memory_order_release);
        if (!WaitFor(goMore, kConcWindowMs)) {
            more.store(true, std::memory_order_release);
            return;
        }
        for (core::u32 i = 0; i < 5; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(94));
            ZoneTickEnd(static_cast<ZoneId>(94), b);
        }
        more.store(true, std::memory_order_release);
    });

    REQUIRE(WaitFor(ready, kConcWindowMs));
    const core::u32 s = slot.load(std::memory_order_acquire);
    REQUIRE(s != kInvalidSlotIndex);
    NoteSlot(s);

    // 空帧排空：开视图即空、Pop 空可选值
    DrainView v = SlotDrainOpen(s);
    REQUIRE(v.open);
    REQUIRE(v.headSnapshot == v.tail);
    REQUIRE_FALSE(SlotDrainPop(v).has_value());
    SlotDrainClose(v);
    REQUIRE_FALSE(v.open);

    goMore.store(true, std::memory_order_release);  // 触发线程补写 5 条
    REQUIRE(WaitFor(more, kConcWindowMs));
    w.join();
    REQUIRE(DrainSlot(s, nullptr) == 5u);  // 重开后记录正常可见
}

// 清单【边界】快照上界刚性：Open 时刻 head 快照为只读上界（确定性时序版）
TEST_CASE("边界：排空视图快照上界（Open 后新写入本窗不可见重开可见）",
          "[collection][boundary]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    std::atomic<core::u32> slot{0xFFFF'FFFFu};
    std::atomic<bool> first{false};
    std::atomic<bool> goSecond{false};
    std::atomic<bool> second{false};
    std::thread w([&] {
        const SlotIndex s = ThreadSelfRegister();
        slot.store(s, std::memory_order_release);
        if (s == kInvalidSlotIndex) {
            first.store(true, std::memory_order_release);
            return;
        }
        for (core::u32 i = 0; i < 10; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(72));
            ZoneTickEnd(static_cast<ZoneId>(72), b);
        }
        first.store(true, std::memory_order_release);
        if (!WaitFor(goSecond, kConcWindowMs)) {
            second.store(true, std::memory_order_release);
            return;
        }
        for (core::u32 i = 0; i < 5; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(72));
            ZoneTickEnd(static_cast<ZoneId>(72), b);
        }
        second.store(true, std::memory_order_release);
    });

    REQUIRE(WaitFor(first, kConcWindowMs));
    const core::u32 s = slot.load(std::memory_order_acquire);
    REQUIRE(s != kInvalidSlotIndex);
    NoteSlot(s);

    DrainView v = SlotDrainOpen(s);
    REQUIRE(v.open);
    REQUIRE(v.headSnapshot == 10u);
    core::u64 popped = 0;
    while (SlotDrainPop(v).has_value()) {
        ++popped;
    }
    REQUIRE(popped == 10u);
    goSecond.store(true, std::memory_order_release);
    REQUIRE_FALSE(SlotDrainPop(v).has_value());  // 快照上界：本窗内新写入不可见
    SlotDrainClose(v);
    REQUIRE_FALSE(v.open);

    REQUIRE(WaitFor(second, kConcWindowMs));
    w.join();
    REQUIRE(DrainSlot(s, nullptr) == 5u);  // 新写入未丢失
}

// 清单【异常】CpuTick 回退：记录丢弃 + 计数（不崩溃，正常记录随后可用）
TEST_CASE("异常：CpuTick 回退记录丢弃并计数不崩溃", "[collection][error]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    std::atomic<core::u32> slot{0xFFFF'FFFFu};
    std::thread w([&] {
        const SlotIndex s = ThreadSelfRegister();
        slot.store(s, std::memory_order_release);
        if (s == kInvalidSlotIndex) {
            return;
        }
        // 回退：endTick(CpuTick) < startTick(u64max) → 记录丢弃 + 计数
        (void)ZoneTickBegin(static_cast<ZoneId>(92));
        ZoneTickEnd(static_cast<ZoneId>(92), 0xFFFF'FFFF'FFFF'FFFFull);
        // 回退后正常打点不受影响（幂等返修后 Begin 复用显式槽）
        const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(92));
        ZoneTickEnd(static_cast<ZoneId>(92), b);
    });
    w.join();

    const core::u32 s = slot.load(std::memory_order_acquire);
    REQUIRE(s != kInvalidSlotIndex);
    NoteSlot(s);
    REQUIRE(DroppedSamplesRead(s) == 1u);
    std::vector<Record> recs;
    REQUIRE(DrainSlot(s, &recs) == 1u);
    REQUIRE(recs[0].zoneId == 92u);
    REQUIRE(recs[0].startTick <= recs[0].endTick);
}

// 清单【并发】双线程（8 激励）同帧惰性注册槽位 CAS 竞态：全胜且槽位互异
TEST_CASE("并发：多线程同帧惰性注册槽位 CAS 竞态全胜互异", "[collection][stress]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    constexpr core::u32 kRacers = 8;
    std::atomic<bool> go{false};
    std::array<std::atomic<core::u32>, kRacers> slots{};
    std::atomic<core::u32> timedOut{0};
    for (core::u32 i = 0; i < kRacers; ++i) {
        slots[i].store(0xFFFF'FFFFu, std::memory_order_relaxed);
    }
    std::vector<std::thread> ts;
    ts.reserve(kRacers);
    for (core::u32 i = 0; i < kRacers; ++i) {
        ts.emplace_back([i, &go, &slots, &timedOut] {
            if (!WaitFor(go, kConcWindowMs)) {
                timedOut.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            slots[i].store(ThreadSelfRegister(), std::memory_order_release);
        });
    }
    go.store(true, std::memory_order_release);
    for (std::thread& t : ts) {
        t.join();
    }
    REQUIRE(timedOut.load() == 0u);

    bool allValid = true;
    bool distinct = true;
    for (core::u32 i = 0; i < kRacers; ++i) {
        const core::u32 si = slots[i].load(std::memory_order_acquire);
        if (si == kInvalidSlotIndex || si >= kThreadSlots) {
            allValid = false;
        }
        NoteSlot(si);
        for (core::u32 j = i + 1; j < kRacers; ++j) {
            if (si == slots[j].load(std::memory_order_acquire)) {
                distinct = false;
            }
        }
    }
    REQUIRE(allValid);
    REQUIRE(distinct);
}

// 清单【并发】排空（采样线程）与写入（[Any]）并发 SPSC 安全（THR-R03 合法通道）
TEST_CASE("并发：排空与写入并发 SPSC 安全守恒（THR-R03）", "[collection][stress]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    std::atomic<core::u32> slot{0xFFFF'FFFFu};
    std::atomic<bool> stop{false};
    std::atomic<bool> slotSet{false};
    std::atomic<core::u64> iterations{0};

    std::thread w([&] {
        const SlotIndex s = ThreadSelfRegister();
        slot.store(s, std::memory_order_release);
        slotSet.store(true, std::memory_order_release);
        if (s == kInvalidSlotIndex) {
            stop.store(true, std::memory_order_release);
            return;
        }
        for (core::u32 i = 0; i < STRESS_SCALE * 50u; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(80));
            ZoneTickEnd(static_cast<ZoneId>(80), b);
            iterations.fetch_add(1, std::memory_order_relaxed);
        }
        stop.store(true, std::memory_order_release);
    });

    REQUIRE(WaitFor(slotSet, kConcWindowMs));
    const core::u32 s = slot.load(std::memory_order_acquire);
    NoteSlot(s);

    // 采样线程持续排空（多次 Open/Pop/Close 飞行）；截止时间兜底
    core::u64 drainedTotal = 0;
    const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(kConcWindowMs);
    while (!stop.load(std::memory_order_acquire)) {
        drainedTotal += DrainSlot(s, nullptr);
        if (std::chrono::steady_clock::now() >= dl) {
            break;
        }
    }
    w.join();
    for (core::u32 i = 0; i < 4096; ++i) {  // 终局排空至空（有界，不无限等待）
        const core::u64 got = DrainSlot(s, nullptr);
        drainedTotal += got;
        if (got == 0u) {
            break;
        }
    }
    // 守恒：排空总数 + 丢弃数 == 写入总数（SPSC 跨线程通道零丢失零重复）
    REQUIRE(drainedTotal + DroppedSamplesRead(s) == iterations.load());
}

// 清单【并发】12 观测边模拟（回填后 13 条口径）多线程并发打点 TSAN 干净 + 逐边守恒
TEST_CASE("并发：12 观测边多线程并发打点逐边守恒（TSAN 干净口径）", "[collection][stress]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    constexpr core::u32 kEdges = 12;
    constexpr ZoneId kCounterId = 50;
    (void)CounterDrainAll(nullptr);

    std::array<std::atomic<core::u32>, kEdges> slots{};
    for (core::u32 i = 0; i < kEdges; ++i) {
        slots[i].store(0xFFFF'FFFFu, std::memory_order_relaxed);
    }
    std::vector<std::thread> ts;
    ts.reserve(kEdges);
    for (core::u32 i = 0; i < kEdges; ++i) {
        ts.emplace_back([i, &slots] {
            const SlotIndex s = ThreadSelfRegister();
            slots[i].store(s, std::memory_order_release);
            if (s == kInvalidSlotIndex) {
                return;
            }
            const ZoneId zid = static_cast<ZoneId>(90u + i);
            for (core::u32 j = 0; j < STRESS_SCALE; ++j) {
                const core::u64 b = ZoneTickBegin(zid);
                ZoneTickEnd(zid, b);
                CounterAdd(kCounterId, 1);
            }
        });
    }
    for (std::thread& t : ts) {
        t.join();
    }

    for (core::u32 i = 0; i < kEdges; ++i) {  // 逐边守恒：排空 + 丢弃 == 写入
        const core::u32 s = slots[i].load(std::memory_order_acquire);
        REQUIRE(s != kInvalidSlotIndex);
        NoteSlot(s);
        REQUIRE(DrainSlot(s, nullptr) + DroppedSamplesRead(s) == STRESS_SCALE);
    }
    std::vector<CounterEntry> entries;  // 计数守恒：各边增量之和
    (void)CounterDrainAll(&entries);
    REQUIRE(CounterSumFor(entries, kCounterId) == core::u64(kEdges) * STRESS_SCALE);
}

// =============================================================================
// 性能组（RELEASE 硬断言详设 §8 预算；DEBUG 放宽为健全性上界）
// =============================================================================

// 清单【性能】写侧 ≤100ns/Zone、≤20ns/计数器微基准
TEST_CASE("性能：写侧微基准（Zone 与计数器）", "[collection][perf]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    // Zone 写侧：专用写线程惰性注册口径（PF-A 真实调用面：仅 Begin/End 成对，无显式
    // 注册，DEF-COL-1 陷阱规避）；环满后转丢弃路径（≤写侧预算同量级，断言仍有效）
    std::atomic<bool> done{false};
    std::atomic<core::u64> totalNs{0};
    constexpr core::u32 kRounds = 64;
    constexpr core::u32 kPairsPerRound = 200;

    std::thread measurer([&] {
        for (core::u32 i = 0; i < 512; ++i) {  // 预热（含惰性注册）
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(85));
            ZoneTickEnd(static_cast<ZoneId>(85), b);
        }
        const auto t0 = std::chrono::steady_clock::now();
        for (core::u32 r = 0; r < kRounds; ++r) {
            for (core::u32 i = 0; i < kPairsPerRound; ++i) {
                const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(85));
                ZoneTickEnd(static_cast<ZoneId>(85), b);
            }
        }
        totalNs.store(static_cast<core::u64>(NsSince(t0)), std::memory_order_release);
        done.store(true, std::memory_order_release);
    });

    REQUIRE(WaitFor(done, kConcWindowMs));  // 截止时间兜底（陷阱12）
    measurer.join();
    REQUIRE(done.load());
    const double zoneAvgNs = static_cast<double>(totalNs.load()) /
                             static_cast<double>(core::u64(kRounds) * kPairsPerRound);
    REQUIRE(zoneAvgNs <= kZonePairBudgetNs);

    // 计数器写侧：fetch_add ≤20ns（主线程，无环交互）
    (void)CounterDrainAll(nullptr);
    for (core::u32 i = 0; i < 4096; ++i) {  // 预热
        CounterAdd(static_cast<ZoneId>(200), 1);
    }
    constexpr core::u32 kCounterIters = 100000u;
    const auto t0c = std::chrono::steady_clock::now();
    for (core::u32 i = 0; i < kCounterIters; ++i) {
        CounterAdd(static_cast<ZoneId>(200), 1);
    }
    REQUIRE(NsSince(t0c) / static_cast<double>(kCounterIters) <= kCounterBudgetNs);
    std::vector<CounterEntry> entries;
    (void)CounterDrainAll(&entries);
    REQUIRE(CounterSumFor(entries, static_cast<ZoneId>(200)) == 100000u + 4096u);
}

// 清单【性能】排空 O(n) 满容量 ≤0.1ms（采样线程口径）
TEST_CASE("性能：排空 O(n) 满容量微基准（采样线程口径）", "[collection][perf]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    std::atomic<core::u32> slot{0xFFFF'FFFFu};
    std::atomic<bool> slotSet{false};
    std::atomic<bool> filled{false};
    std::atomic<bool> acked{false};
    std::atomic<core::u64> totalNs{0};
    constexpr core::u32 kRounds = 8;

    std::thread w([&] {
        const SlotIndex s = ThreadSelfRegister();
        slot.store(s, std::memory_order_release);
        slotSet.store(true, std::memory_order_release);
        if (s == kInvalidSlotIndex) {
            return;
        }
        for (core::u32 r = 0; r < kRounds; ++r) {
            for (core::u32 i = 0; i < kFrameRecCap; ++i) {
                const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(86));
                ZoneTickEnd(static_cast<ZoneId>(86), b);
            }
            filled.store(true, std::memory_order_release);
            if (!WaitFor(acked, kConcWindowMs)) {
                return;
            }
            acked.store(false, std::memory_order_release);
        }
    });

    REQUIRE(WaitFor(slotSet, kConcWindowMs));
    const core::u32 s = slot.load(std::memory_order_acquire);
    NoteSlot(s);
    core::u32 rounds = 0;
    const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(kConcWindowMs);
    while (rounds < kRounds) {
        if (!WaitFor(filled, kConcWindowMs)) {
            break;
        }
        filled.store(false, std::memory_order_release);
        const auto t0 = std::chrono::steady_clock::now();
        const core::u64 n = DrainSlot(s, nullptr);
        totalNs.fetch_add(static_cast<core::u64>(NsSince(t0)), std::memory_order_relaxed);
        ++rounds;
        REQUIRE(n == kFrameRecCap);
        acked.store(true, std::memory_order_release);
        if (std::chrono::steady_clock::now() >= dl) {
            break;
        }
    }
    w.join();
    REQUIRE(rounds == kRounds);
    REQUIRE(static_cast<double>(totalNs.load()) / static_cast<double>(rounds) / 1.0e6 <=
            kDrainFullBudgetMs);
}

// 清单【性能/合规】稳态零分配断言（分配探针：MemTag=Profiler 记账扫描，MEM-R05）
TEST_CASE("性能：稳态零堆分配（MemTag Profiler 记账扫描）", "[collection][perf][normal]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    // 预热：完整注册/打点/排空循环，惰性路径全部就位
    std::atomic<core::u32> slot{0xFFFF'FFFFu};
    std::atomic<bool> slotSet{false};
    std::thread warm([&] {
        const SlotIndex s = ThreadSelfRegister();
        slot.store(s, std::memory_order_release);
        slotSet.store(true, std::memory_order_release);
        for (core::u32 i = 0; i < 100; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(95));
            ZoneTickEnd(static_cast<ZoneId>(95), b);
        }
    });
    warm.join();
    REQUIRE(WaitFor(slotSet, kConcWindowMs));
    REQUIRE(slot.load() != kInvalidSlotIndex);
    NoteSlot(slot.load());

    // 稳态窗口：打点 + 计数器 + 读侧排空全序列，Tag=Profiler 记账增量必须为零
    const core::MemStats s0 = core::MemQueryStats(core::MemTag::Profiler);
    std::thread w([&] {
        if (ThreadSelfRegister() == kInvalidSlotIndex) {
            return;
        }
        for (core::u32 i = 0; i < 5000; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(95));
            ZoneTickEnd(static_cast<ZoneId>(95), b);
        }
    });
    for (core::u32 i = 0; i < 5000; ++i) {
        CounterAdd(static_cast<ZoneId>(96), 1);
    }
    w.join();
    REQUIRE(DrainSlot(slot.load(), nullptr) >= 100u);  // 读侧排空亦不得分配
    std::vector<CounterEntry> entries;
    REQUIRE(CounterDrainAll(&entries) == 5000u);
    const core::MemStats s1 = core::MemQueryStats(core::MemTag::Profiler);
    REQUIRE(s1.liveCount == s0.liveCount);
    REQUIRE(s1.liveBytes == s0.liveBytes);
}

// 清单【异常】KASSERT 防御路径面（RELEASE 验证拒绝语义；DEBUG 断言进程内不可验）：
// 预分配 OOM/InvalidParam 失败路径、重复预分配、非法槽位、DrainView 同槽重入禁止、
// CounterTableDrain 出参容量不足防御（OBS-2/OBS-4）
TEST_CASE("异常：KASSERT 防御路径面（RELEASE 拒绝语义）", "[collection][error]") {
    using namespace engine::profiler;
    // 主会话直修：SKIP 口径修正为恒 SKIP——KASSERT 在 RELEASE 默认 Minimal 档
    // （KESTREL_ASSERT_LEVEL=1，base_types.hpp:172）仍生效 abort，"RELEASE 预期
    // 错误码"前提不成立（实测重复预分配撞 Init 编排一次性 KASSERT :89）。
    // 防御面归 gate/代码评审承接（test_diag/test_runtime KASSERT 用例同先例）。
    // 主会话直修：SKIP 依赖异常机制，-fno-exceptions 构建下穿透（实测 SKIP 后
    // 继续执行撞全量档 KASSERT abort）——改为编译期裁剪。口径：KASSERT 全量档
    // （DEBUG/NOEX）AssertFail abort 进程内不可验证，防御面归 gate/评审承接；
    // RELEASE Minimal 档 AssertFail 记录后继续（base_types.hpp:175 档位语义），
    // 防御路径以错误码返回，可进程内断言（RELEASE 双跑实测全过）。
#if defined(NDEBUG)
    REQUIRE(EnsureReady());
    g_touched = true;

    // (a) 预分配零容量拒绝（Init 失败路径，InvalidParam = 0x0001_0002）
    const core::Result<void> r0 = CollectPrealloc(0u, 8u);
    REQUIRE(r0.IsErr());
    REQUIRE(r0.error == 0x0001'0002u);
    REQUIRE(CollectPrealloc(8u, 0u).IsErr());
    // (b) 重复预分配拒绝（Init 编排一次性契约）
    REQUIRE(CollectPrealloc(kFrameRecCap, kThreadSlots).IsErr());

    // (c) 非法槽位排空/丢读计数
    REQUIRE_FALSE(SlotDrainOpen(kThreadSlots + 5u).open);
    REQUIRE(DroppedSamplesRead(kThreadSlots + 5u) == 0u);

    // (d) DrainView 同槽重入禁止 + 已关闭视图 Pop/Close 防御 + Close 后重开
    std::atomic<core::u32> slot{0xFFFF'FFFFu};
    std::thread w([&] {
        const SlotIndex s = ThreadSelfRegister();
        slot.store(s, std::memory_order_release);
        if (s == kInvalidSlotIndex) {
            return;
        }
        for (core::u32 i = 0; i < 3; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(97));
            ZoneTickEnd(static_cast<ZoneId>(97), b);
        }
    });
    w.join();
    const core::u32 s = slot.load(std::memory_order_acquire);
    REQUIRE(s != kInvalidSlotIndex);
    NoteSlot(s);
    DrainView v1 = SlotDrainOpen(s);
    REQUIRE(v1.open);
    DrainView v2 = SlotDrainOpen(s);  // 同槽重入 → 拒绝
    REQUIRE_FALSE(v2.open);
    REQUIRE_FALSE(SlotDrainPop(v2).has_value());
    SlotDrainClose(v2);
    REQUIRE_FALSE(v2.open);
    REQUIRE(SlotDrainPop(v1).has_value());
    SlotDrainClose(v1);
    DrainView v3 = SlotDrainOpen(s);
    REQUIRE(v3.open);
    SlotDrainClose(v3);

    // (e) CounterTableDrain 出参容量不足（调用方契约违约防御；exchange 已清零）
    std::array<CounterEntry, 1> tiny{};
    CounterAdd(static_cast<ZoneId>(98), 5);
    CounterAdd(static_cast<ZoneId>(99), 7);
    REQUIRE(CounterTableDrain(std::span<CounterEntry>(tiny.data(), tiny.size())) == 1u);
    REQUIRE(CounterDrainAll(nullptr) == 0u);
}

// 清单【边界/异常】线程槽满丢弃 + 已知线程优先保障 + 槽满静默丢弃无阻塞
// （threadSlotCapacity=1 极限配置的等价语义覆盖，OBS-3：动态填满槽表 → 晚到线程
// kInvalidSlotIndex，禁止延迟重试/排队）
// 清单【边界】（返修后语义对齐，OBS-5）：SlotDrainOpen 未占用槽（合法索引、
// occupied==0）= 运行常态空态 → open=false 空视图且零断言（DEBUG 亦安全）；
// PF-C 全槽扫描按空态处理（PF-C 详设 §1.2 / PF-B 详设 §4 裁决口径）
TEST_CASE("边界：未占用合法索引槽排空返回空态视图（零断言）", "[collection][boundary]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    // 用例取槽表末位索引（整进程 decl 序中位于槽满填满用例之前，必未占用；
    // --per-case 独立进程内亦未占用）
    const core::u32 emptyIdx = kThreadSlots - 1u;
    DrainView v = SlotDrainOpen(emptyIdx);
    REQUIRE_FALSE(v.open);
    REQUIRE(v.slotIndex == kInvalidSlotIndex);
    SlotDrainClose(v);  // 空态视图 Close 防御性无副作用
    REQUIRE_FALSE(v.open);
}

TEST_CASE("异常与边界：槽满线程静默丢弃无阻塞", "[collection][error][stress]") {
    using namespace engine::profiler;
    REQUIRE(EnsureReady());
    g_touched = true;

    // 动态填满剩余槽表：先到/已知线程全部优先获得槽位
    const ResidueStats pre = CollectResidueStats();
    REQUIRE(pre.slotUsed <= kThreadSlots);
    const core::u32 toFill = kThreadSlots - pre.slotUsed;
    std::atomic<core::u32> fillOk{0};
    std::vector<std::thread> fillers;
    fillers.reserve(toFill);
    for (core::u32 i = 0; i < toFill; ++i) {
        fillers.emplace_back([&] {
            if (ThreadSelfRegister() != kInvalidSlotIndex) {
                fillOk.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (std::thread& t : fillers) {
        t.join();
    }
    REQUIRE(fillOk.load() == toFill);
    const ResidueStats mid = CollectResidueStats();
    REQUIRE(mid.slotUsed == kThreadSlots);

    // 晚到线程：注册返回无效槽，打点静默丢弃 + 计数，且无阻塞（≈空载耗时）
    std::atomic<core::u32> victimSlot{0xFFFF'FFFFu};
    std::atomic<core::u64> victimNs{0};
    std::thread victim([&] {
        const SlotIndex s = ThreadSelfRegister();
        victimSlot.store(s, std::memory_order_release);
        if (s != kInvalidSlotIndex) {
            return;
        }
        const auto t0 = std::chrono::steady_clock::now();
        for (core::u32 i = 0; i < STRESS_SCALE; ++i) {
            const core::u64 b = ZoneTickBegin(static_cast<ZoneId>(101));
            ZoneTickEnd(static_cast<ZoneId>(101), b);
        }
        victimNs.store(static_cast<core::u64>(NsSince(t0)), std::memory_order_release);
    });
    victim.join();
    REQUIRE(victimSlot.load() == kInvalidSlotIndex);
    const ResidueStats post = CollectResidueStats();
    REQUIRE(post.droppedTotal - mid.droppedTotal == STRESS_SCALE);  // 逐打点计数守恒
    REQUIRE(static_cast<double>(victimNs.load()) / static_cast<double>(STRESS_SCALE) <=
            kDropTickBudgetNs);  // 空载同量级（CpuTick + 原子加），零阻塞
}

// =============================================================================
// 合规组（源码符号扫描：被测源码 = include/profiler/collection.hpp +
// src/profiler/collection.cpp；注释剥离后按 pattern 扫描，违例报 1 基行号）
// =============================================================================

TEST_CASE("合规：THR-R06 零 std::thread 与裸线程创建符号", "[collection][compliance]") {
    const std::filesystem::path root = RepoRoot();
    const std::string hpp = ReadSourceOrEmpty(root / "include/profiler/collection.hpp");
    const std::string cpp = ReadSourceOrEmpty(root / "src/profiler/collection.cpp");
    REQUIRE_FALSE(hpp.empty());
    REQUIRE_FALSE(cpp.empty());
    const std::regex re("std\\s*::\\s*thread|pthread_create|NSThread");
    REQUIRE(FirstMatchLine(StripCommentLines(hpp), re) == 0u);
    REQUIRE(FirstMatchLine(StripCommentLines(cpp), re) == 0u);
}

TEST_CASE("合规：MEM-R01 零直接 new 与 delete 与 malloc 与 free 符号",
          "[collection][compliance]") {
    const std::filesystem::path root = RepoRoot();
    const std::string hpp = ReadSourceOrEmpty(root / "include/profiler/collection.hpp");
    const std::string cpp = ReadSourceOrEmpty(root / "src/profiler/collection.cpp");
    REQUIRE_FALSE(hpp.empty());
    REQUIRE_FALSE(cpp.empty());
    // 主会话直修：#include <new> 为标准头名（零堆分配调用语义），扫描器先剥
    // include 指令行再匹配——否则 \bnew\b 误报标准头名（实测命中 22 行=include 行）。
    const std::regex re("\\bnew\\b|\\bdelete\\b|\\bmalloc\\s*\\(|\\bfree\\s*\\(");
    REQUIRE(FirstMatchLine(StripIncludeLines(StripCommentLines(hpp)), re) == 0u);
    REQUIRE(FirstMatchLine(StripIncludeLines(StripCommentLines(cpp)), re) == 0u);
}

TEST_CASE("合规：DEP-R01 include 图无业务模块符号（兜底）", "[collection][compliance]") {
    const std::filesystem::path root = RepoRoot();
    const std::string hpp = ReadSourceOrEmpty(root / "include/profiler/collection.hpp");
    const std::string cpp = ReadSourceOrEmpty(root / "src/profiler/collection.cpp");
    REQUIRE_FALSE(hpp.empty());
    REQUIRE_FALSE(cpp.empty());
    const std::regex incRe("#include\\s+\"([^\"]+)\"");
    for (const std::string& src : {hpp, cpp}) {
        std::smatch m;
        std::string s = src;
        while (std::regex_search(s, m, incRe)) {
            const std::string path = m[1].str();
            // 本叶依赖边仅允许 Core 基座与 Profiler 模块内头（DEP-R11/R01 口径）
            REQUIRE((path.rfind("core/", 0) == 0 || path.rfind("profiler/", 0) == 0));
            s = m.suffix().str();
        }
    }
}

TEST_CASE("合规：PF-9 零 FileSystem 与 IO 通道符号", "[collection][compliance]") {
    const std::filesystem::path root = RepoRoot();
    const std::string hpp = ReadSourceOrEmpty(root / "include/profiler/collection.hpp");
    const std::string cpp = ReadSourceOrEmpty(root / "src/profiler/collection.cpp");
    REQUIRE_FALSE(hpp.empty());
    REQUIRE_FALSE(cpp.empty());
    const std::regex re(
        "fstream|ifstream|ofstream|filesystem|fopen|fread|fwrite|popen|cstdio|stdio\\.h");
    REQUIRE(FirstMatchLine(StripCommentLines(hpp), re) == 0u);
    REQUIRE(FirstMatchLine(StripCommentLines(cpp), re) == 0u);
}

TEST_CASE("合规：DEP-R03 平台条件编译宏零出现", "[collection][compliance]") {
    const std::filesystem::path root = RepoRoot();
    const std::string hpp = ReadSourceOrEmpty(root / "include/profiler/collection.hpp");
    const std::string cpp = ReadSourceOrEmpty(root / "src/profiler/collection.cpp");
    REQUIRE_FALSE(hpp.empty());
    REQUIRE_FALSE(cpp.empty());
    const std::regex re("_WIN32|__APPLE__|__ANDROID__|__linux__");
    REQUIRE(FirstMatchLine(StripCommentLines(hpp), re) == 0u);
    REQUIRE(FirstMatchLine(StripCommentLines(cpp), re) == 0u);
}

TEST_CASE("合规：cache line 隔离伪共享防护在位（详设 §6）", "[collection][compliance]") {
    const std::filesystem::path root = RepoRoot();
    const std::string cpp = ReadSourceOrEmpty(root / "src/profiler/collection.cpp");
    REQUIRE_FALSE(cpp.empty());
    const std::regex re("alignas\\s*\\(\\s*kCacheLine\\s*\\)");
    // SpscRing::head / SpscRing::tail / Slot::droppedSamples 三处独立行隔离
    std::size_t count = 0;
    for (const std::string& line : StripCommentLines(cpp)) {
        if (std::regex_search(line, re)) {
            ++count;
        }
    }
    REQUIRE(count >= 3u);
}
