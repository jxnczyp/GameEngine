// =============================================================================
// tests/profiler/test_export_chain.cpp — PF-F 导出链叶子单测
// 唯一真值：docs/profiler/export_chain_detailed_design.md §8 测试清单 + §2 API 契约
//           （派发提示词内联副本，零再读纪律）。
// 编译（主会话执行）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/profiler/test_export_chain.cpp -o test_export_chain
// 闸门（主会话执行）：
//   python3 tools/gate.py fast profiler/export_chain   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full profiler/export_chain   # 全闸门：DEBUG+RELEASE+trap 三态并行（收官）
// 执行（一律经 run_test.sh 限时；任何 TIMEOUT 视为失败）：
//   tools/run_test.sh ./test_export_chain              # 整进程限时（TIMEOUT 默认 60s）
//   tools/run_test.sh ./test_export_chain --per-case   # 逐用例隔离（30s/用例）
//   整进程必须带 --order decl（陷阱10）：单飞行/关停收口态为进程级状态机，
//   关停组用例置于文件末尾；各用例自持状态（自建临时目录自毁、事件基线对账、
//   用例首 ReleasePendingChain 兜底排空、注册表断言全量增量口径），
//   --per-case 独立进程运行亦成立。返修单#1 口径注记：
//   a) SwapPointExecute 返回值为排空记录数 drained，帧号一律经 DoSwap()（返回
//      NextFrame 值）获取；
//   b) 单飞行释放仅发生在回执终态收口（ExportFinalize→ResetChain）——ResetChain
//      为 export_chain.cpp internal 无测试可见复位 API，兜底面 = ReleasePendingChain
//      （经公开 API 驱动待决链至终态）；全链关键用例改为「收口后解析」，REQUIRE
//      中途失败不残留单飞行（「已组装未投递」中间态进程内不可外部复位=测试可见
//      性注记）；
//   c) g_shutdownSettled 为进程级一次性状态机（ExportExecuteForShutdown 入口无条件
//      置位、ExportProfile → 0x0010_0002）——关停三出口（Completed/FailedSettled/
//      Unconfirmed）整进程跑仅「首个到达」用例执行全路径，其余降级为幂等收口
//      验证；全部 ExportProfile 面用例带 SkipIfSettled 卫兵（rand 序保险），
//      三出口全路径由 --per-case 独立进程逐个承接。
// 压力分档（陷阱14）：[stress] 规模由 STRESS_SCALE 控制（调试档千级，-DSTRESS_FULL
//   切全量档）；全部等待/轮询一律带 steady_clock 截止时间。
// 口径登记（供主会话对账，非缺陷）：
//   - 满容量导出按绑定容量 600 帧全量执行（与 ProfilerConfig.historyFrames 默认值
//     同构；AggPrealloc 历史环形预分配 30000 以兼容溢出注入窗口需求）。
//   - 「组装段失败」唯一进程内可达注入 = 组装缓冲溢出：绑定 26215 帧 × 40B >
//     1MiB 预分配组装缓冲。
//   - 「磁盘满」无注入接缝，进程内不可测；通道 Err 透传路径由无效文件系统路径
//     用例同构承接（WriteFileBlocking → kErrNotFound → ErrDone → ok=false）。
//   - 投递发起失败（满载 Busy）用真实通道注入：16 槽全占 → 第 17 单 0x0001_0008。
//   - 合规行（零落盘符号直调/零 std::thread/零 Asset 符号/零 sink 符号/裁剪态
//     PROF_GUARDED_EXPR 替身零残留/Tag=Profiler 记账/零业务符号）= 静态符号扫描
//     职责（gate 批执行 + 裁剪构建编译面），非运行时用例；本文件泵驱动写盘全部
//     经 Core §2.9 通道真实载体（零替身），线程均为测试侧自建。
//   - 关停 watchdog（THR-R08 Core 平台独立监督）归 core/platform 叶测试。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <span>
#include <cstddef>
#include <string>
#include <thread>
#include <vector>

#include "core/eventbus.hpp"
#include "core/platform.hpp"
#include "profiler/aggregation_snapshot.hpp"
#include "profiler/collection.hpp"
#include "profiler/export_chain.hpp"
#include "profiler/prof_macros_contracts.hpp"

using namespace engine::profiler;
namespace core = engine::core;
namespace fs = std::filesystem;

namespace {

// ---- 共享预分配参数（进程级一次成型）------------------------------------------
constexpr core::u32 kZoneCap = 64;
constexpr core::u32 kPoolSlots = 8;
constexpr core::u32 kBudgetSlots = 8;
constexpr core::u32 kHistCapPrealloc = 30000;
constexpr core::u32 kHistBindDefault = 8;
constexpr core::u32 kHistBindFull = 600;
constexpr core::u32 kHistBindOverflow = 26215; // 26215×40B > 1MiB 组装缓冲
constexpr core::u32 kFrameRecCap = 8192;
constexpr core::u32 kThreadSlots = 32;
constexpr core::u32 kPathBytesLimit = 1024;
constexpr core::ErrorCode kBusyPending = 0x0001'0008u;
constexpr core::ErrorCode kErrInvalidParamCore = 0x0001'0002u;
constexpr core::u32 kBinaryV1Magic = 0x5845'4650u;
constexpr core::u16 kBinaryV1SchemaId = 0x0005;
constexpr core::u16 kBinaryV1SchemaVersion = 1;
constexpr core::u64 kTickFrequencyHz = 1'000'000'000u;
constexpr core::u64 kFrameRecordMarker = 0x314D'5246u;
constexpr core::u16 kExportFinishedTypeTag = 1;

#ifdef STRESS_FULL
constexpr core::u32 STRESS_SCALE = 10000;
constexpr core::u32 kConcWindowMs = 2000;
#else
constexpr core::u32 STRESS_SCALE = 1000;
constexpr core::u32 kConcWindowMs = 800;
#endif

// 性能预算（M7 回归基准为 RELEASE 档；DEBUG 放宽仅冒烟防劣化）
#ifdef NDEBUG
constexpr double kChainBudgetMs = 1.0;
constexpr double kAssembleBudgetUs = 200.0;
constexpr double kSubmitBudgetUs = 20.0;
#else
constexpr double kChainBudgetMs = 5.0;
constexpr double kAssembleBudgetUs = 2000.0;
constexpr double kSubmitBudgetUs = 100.0;
#endif

using SteadyClock = std::chrono::steady_clock;

double MsSince(SteadyClock::time_point t0) {
    return std::chrono::duration<double, std::milli>(SteadyClock::now() - t0).count();
}
double UsSince(SteadyClock::time_point t0) {
    return std::chrono::duration<double, std::micro>(SteadyClock::now() - t0).count();
}

// ---- 进程级状态（每用例自持增量；--order decl 编排）---------------------------
bool g_ready = false;
core::u32 g_regCount = 0;
core::u32 g_frameCursor = 900000;

core::u32 NextFrame() {
    return ++g_frameCursor;
}

// ---- 终态事件汇（回调仅主线程触发：主线程 Publish 同步派发 / 非主线程 Publish
// ---- 入队由主线程 DispatchPending 排空后进入本汇）------------------------------
struct ExportEventRecord {
    bool ok = false;
    std::string path;
    core::ErrorCode code = core::kErrorOk;
};
std::mutex g_eventsMu;
std::vector<ExportEventRecord> g_events;
core::EventId g_eventId = core::kInvalidEventId;

void OnExportEvent(const core::Event& ev) {
    if (ev.id != g_eventId || ev.typeTag != kExportFinishedTypeTag ||
        ev.payload.size() != sizeof(ProfileExportFinished)) {
        return;
    }
    ProfileExportFinished p{};
    std::memcpy(&p, ev.payload.data(), sizeof(ProfileExportFinished));
    const std::lock_guard<std::mutex> lock(g_eventsMu);
    g_events.push_back(ExportEventRecord{p.ok, std::string(p.path), p.code});
}

size_t EventCount() {
    const std::lock_guard<std::mutex> lock(g_eventsMu);
    return g_events.size();
}

std::vector<ExportEventRecord> EventsSince(size_t base) {
    const std::lock_guard<std::mutex> lock(g_eventsMu);
    return std::vector<ExportEventRecord>(g_events.begin() + static_cast<ptrdiff_t>(base),
                                          g_events.end());
}

void DrainEvents(double timeoutSec) { // 主线程 S0 派发排空（deadline 有界）
    const auto deadline = SteadyClock::now() +
        std::chrono::duration_cast<SteadyClock::duration>(std::chrono::duration<double>(timeoutSec));
    while (core::DispatchPending() > 0) {
        if (SteadyClock::now() > deadline) {
            break;
        }
    }
}

// ---- 装配（幂等；--per-case 每进程独立成型）------------------------------------
void ReleasePendingChain(); // 前置声明（定义见链驱动助手区；用例首兜底收口）

void EnsureBus() {
    static bool done = false;
    if (done) {
        return;
    }
    core::EventBusInit(8192); // 并发用例终态事件入队上界（chan pow2 约束；防满载丢事件假失败）
    g_eventId = core::RegisterEvent("profiler.export.finished");
    core::Subscribe(g_eventId, &OnExportEvent);
    detail::BindExportFinishedEvent(g_eventId); // PF-E 装配期注入（幂等覆盖）
    core::platform_detail::MarkCurrentThreadAsIO(); // 主线程承担泵驱动写盘面（THR-R04 断言豁免）
    GateFlip(true);
    done = true;
}

void EnsureReady() {
    EnsureBus();
    ReleasePendingChain(); // 缺陷②：用例首兜底排空前序残留待决链（防 0x0010_0004 连锁）
    static bool ready = false;
    if (ready) {
        return;
    }
    REQUIRE(CollectPrealloc(kFrameRecCap, kThreadSlots).IsOk());
    REQUIRE(AggPrealloc(kZoneCap, kPoolSlots, kHistCapPrealloc, kBudgetSlots).IsOk());
    detail::BindExportSessionInfo(kFrameRecCap, kZoneCap, kThreadSlots, kHistBindDefault);
    ready = true;
}

ZoneId RegZone(const char* name) {
    const core::Result<ZoneId> r = ZoneRegisterBody(name);
    REQUIRE(r.IsOk());
    ++g_regCount;
    return r.value;
}

core::u32 DoSwap() { // 返回帧号（SwapPointExecute 返回值为排空记录数 drained，勿作帧号用）
    const core::u32 frameIdx = NextFrame();
    (void)SwapPointExecute(frameIdx);
    return frameIdx;
}

// ---- 临时目录（每用例自建自毁）--------------------------------------------------
fs::path CaseDir(const char* name) {
    std::error_code ec;
    fs::path root = fs::temp_directory_path(ec);
    REQUIRE_FALSE(ec);
    root /= "kestrel_export_chain_tests";
    root /= name;
    fs::create_directories(root, ec);
    REQUIRE_FALSE(ec);
    return root;
}

void RemoveDir(const fs::path& dir) {
    std::error_code ec;
    fs::remove_all(dir, ec);
}

bool ReadAllBytes(const fs::path& p, std::vector<core::u8>& out) {
    std::error_code ec;
    if (!fs::exists(p, ec) || ec) {
        return false;
    }
    std::ifstream f(p, std::ios::binary);
    if (!f.is_open()) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

// ---- IO 通道泵（有界轮询至票据终态；调用线程须已 MarkCurrentThreadAsIO）--------
bool PumpUntilTerminal(core::IoSubmitToken tok, double timeoutSec) {
    const auto deadline = SteadyClock::now() +
        std::chrono::duration_cast<SteadyClock::duration>(std::chrono::duration<double>(timeoutSec));
    for (;;) {
        (void)core::platform_detail::IoChannelPump(4);
        if (core::IoSubmitPoll(tok) != kBusyPending) {
            return true;
        }
        if (SteadyClock::now() > deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
}

// ---- 链驱动（pending 已登记前提；组装→投递→泵→回执终态）------------------------
bool DrivePendingChain(const std::string& path) {
    const AssembledPayload p = ExportAssemble();
    if (!p.ok || p.bytes.empty()) {
        return false;
    }
    const ReceiptHandle tok = ExportSubmitToChannel(p, path);
    if (!tok.IsValid()) {
        return false;
    }
    if (!PumpUntilTerminal(tok, 2.0)) {
        return false;
    }
    ExportFinalize(tok);
    return true;
}

bool RunFullChain(const std::string& path) {
    if (!ExportProfile(path, ExportFormat::BinaryV1).IsOk()) {
        return false;
    }
    return DrivePendingChain(path);
}

// ---- 单飞行兜底收口（返修单#1 缺陷②）------------------------------------------
// ResetChain 为 export_chain.cpp internal，测试可见面无直接复位 API；兜底面 =
// 经公开 API 驱动残留待决链至终态收口（无 pending → 空载荷快速返回，零副作用）。
// 用例首（EnsureReady 内）必调；并发用例收尾对账后再调一次作卫生兜底。
// 注：REQUIRE 中途失败遗留「已组装未投递/已投递未回执」中间态时，进程内不可
// 外部复位（属测试可见性注记）——全链关键用例已改为收口后解析（见缺陷②用例）。
void ReleasePendingChain() {
    static const fs::path scratchDir = CaseDir("chain_scratch");
    // 主会话直修：DoSwap 保底以 PF-B 预分配状态为守卫（CollectSlotCapacity()==0 =
    // 未 AggPrealloc）——首用例 EnsureReady 先排空后建会话，无守卫则 DoSwap 撞
    // aggregation_snapshot.cpp:300「SwapPointExecute 于 AggPrealloc 之前」KASSERT。
    if (CollectSlotCapacity() != 0) {
        (void)DoSwap(); // 返修单#3①：口径对齐 + 快照新鲜度保底（实现核实：组装不经交换点，
                        // g_pending 仅 ExportProfile 登记 / ExportAssemble 消费 / 关停读取）
    }
    const AssembledPayload p = ExportAssemble(); // 「已触发未组装」→ 消费排空；无 pending → ok=false
    if (!p.ok) {
        // 「已组装未投递」（pending 已被消费、inFlight 仍持）为进程内不可经公开 API
        // 复位的中间态（g_assembled 无公开读面）——已修复唯一缝隙源（满容量导出用例
        // 第二链未收口），其余用例均完整驱动至终态；此分支仅覆盖「已触发未组装」。
        return;
    }
    const std::string scratch = (scratchDir / "leftover.pfex").string();
    const ReceiptHandle tok = ExportSubmitToChannel(p, scratch);
    if (tok.IsValid()) {
        (void)PumpUntilTerminal(tok, 2.0);
        ExportFinalize(tok);
    }
}

// ---- 关停态探测（返修：g_shutdownSettled 为进程级一次性状态机，置位不可逆）------
// 门控常开前提下，ExportProfile 返回 0x0010_0002 即 settled 探测成立。
// 整进程 decl/rand 跑仅「首个到达」的关停用例执行全路径，其余关停用例自动降级为
// 幂等收口验证；三出口（Completed/FailedSettled/Unconfirmed）全路径由 --per-case
// 独立进程逐个承接（口径注记，非缺陷）。
bool IsProcessSettled(const std::string& probePath) {
    (void)DoSwap(); // front 快照保底（进程首用例探测链组装不触 SnapshotFrameStats 非法句柄 DEBUG 断言）
    const core::Result<void> r = ExportProfile(probePath, ExportFormat::BinaryV1);
    if (r.IsOk()) {
        ReleasePendingChain(); // 未关停：排空探测链恢复空闲，进入全路径
        return false;
    }
    return r.error == kProfilerErrorNotEnabled;
}

// rand 序保险：settled 进程内所有 ExportProfile 面用例统一降级跳过（避免
// 关停用例先行收口后连锁 0x0010_0002 假失败）；未关停时探测链已排空，零残留。
bool SkipIfSettled(const fs::path& dir) {
    if (IsProcessSettled((dir / "settled_probe.pfex").string())) {
        RemoveDir(dir);
        return true;
    }
    return false;
}

// ---- BinaryV1 自解析（POD 流直写布局镜像；头段/注册表段/逐帧记录段/统计摘要段）--
struct SummaryRec {
    core::u64 counterTotal = 0;
    f64 totalMs = 0.0;
    core::u32 zoneId = 0;
    core::u32 callCount = 0;
};
struct FrameRecordRec {
    core::u64 marker = 0;
    FrameStats stats;
};

struct ParsedPayload {
    core::u32 magic = 0;
    core::u16 schemaId = 0;
    core::u16 schemaVersion = 0;
    core::u64 tickFrequency = 0;
    core::u32 frameRecordCapacity = 0;
    core::u32 zoneTableCapacity = 0;
    core::u32 threadSlotCapacity = 0;
    core::u32 historyFrames = 0;
    core::u32 registryCount = 0;
    core::u32 frameCount = 0;
    core::u32 summaryCount = 0;
    core::u32 flags = 0;
    std::vector<std::string> registryNames;
    std::vector<FrameStats> frames;
    FrameStats frontStats;
    std::vector<SummaryRec> summary;
    size_t consumed = 0;
};

bool ParseBinaryV1(const core::u8* data, size_t size, ParsedPayload& out) {
    size_t off = 0;
    const auto rd = [&](void* dst, size_t n) -> bool {
        if (off + n > size) {
            return false;
        }
        std::memcpy(dst, data + off, n);
        off += n;
        return true;
    };
    if (!rd(&out.magic, 4) || !rd(&out.schemaId, 2) || !rd(&out.schemaVersion, 2) ||
        !rd(&out.tickFrequency, 8)) {
        return false;
    }
    if (!rd(&out.frameRecordCapacity, 4) || !rd(&out.zoneTableCapacity, 4) ||
        !rd(&out.threadSlotCapacity, 4) || !rd(&out.historyFrames, 4) ||
        !rd(&out.registryCount, 4) || !rd(&out.frameCount, 4) ||
        !rd(&out.summaryCount, 4) || !rd(&out.flags, 4)) {
        return false;
    }
    for (core::u32 i = 0; i < out.registryCount; ++i) {
        core::u32 id = 0;
        core::u32 nameLen = 0;
        if (!rd(&id, 4) || !rd(&nameLen, 4) || nameLen > 4096) {
            return false;
        }
        std::string name(nameLen, '\0');
        if (nameLen > 0 && !rd(name.data(), nameLen)) {
            return false;
        }
        out.registryNames.push_back(name);
    }
    for (core::u32 i = 0; i < out.frameCount; ++i) {
        FrameRecordRec rec;
        if (!rd(&rec, sizeof(FrameRecordRec)) || rec.marker != kFrameRecordMarker) {
            return false;
        }
        out.frames.push_back(rec.stats);
    }
    if (!rd(&out.frontStats, sizeof(FrameStats))) {
        return false;
    }
    for (core::u32 i = 0; i < out.summaryCount; ++i) {
        SummaryRec e;
        if (!rd(&e, sizeof(SummaryRec))) {
            return false;
        }
        out.summary.push_back(e);
    }
    out.consumed = off;
    return true;
}

// 帧界标记全量流式读取（跨段一致性：注册表名缓存 + 记录 marker 全校验）

} // namespace

// =============================================================================
// 边界：文本摘要（空态渲染合法；登记序渲染）
// =============================================================================

TEST_CASE("文本摘要空态与登记序渲染", "[edge]") {
    EnsureReady();
    DoSwap(); // 空态快照（零登记零记录）
    const TextSummary t = TextSummaryRender(SummaryKind::Tree);
    REQUIRE(t.ok);
    REQUIRE(t.text.size() > 0);
    REQUIRE(t.text.substr(0, 15) == "[export] frame=");
    const TextSummary c = TextSummaryRender(SummaryKind::Csv);
    REQUIRE(c.ok);
    REQUIRE(c.text.substr(0, 43) == "zoneId,name,totalMs,callCount,counterTotal\n");
    if (RegistrySnapshot().entries.empty()) { // 空态：无条目行（声明序首用例；随机序降级为渲染冒烟）
        CHECK(t.text.find("  [") == std::string_view::npos);
        CHECK(c.text.find('\n', c.text.find('\n') + 1) == std::string_view::npos);
    }
    // 登记 Zone 后：登记序渲染 + 名字回查（LookupName 经 RegistrySnapshot）
    const ZoneId z = RegZone("exp.summary.zone");
    CHECK(z >= 1);
    DoSwap();
    const TextSummary t2 = TextSummaryRender(SummaryKind::Tree);
    REQUIRE(t2.ok);
    CHECK(t2.text.find("exp.summary.zone") != std::string_view::npos);
    const TextSummary c2 = TextSummaryRender(SummaryKind::Csv);
    REQUIRE(c2.ok);
    CHECK(c2.text.find(",exp.summary.zone,") != std::string_view::npos);
    CHECK(RegistrySnapshot().entries.size() >= 1);
}

// =============================================================================
// 正常：导出全链自解析回读校验（①组装段 + ②投递段两段链）
// =============================================================================

TEST_CASE("导出全链自解析回读校验", "[normal]") {
    EnsureReady();
    const fs::path dir = CaseDir("full_chain");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    const core::u32 regBase = g_regCount; // 缺陷③：注册表进程级（无重置面），断言改增量口径
    const ZoneId za = RegZone("exp.alpha");
    const ZoneId zb = RegZone("exp.beta");
    const ZoneId zc = RegZone("exp.gamma");
    // 提交记录 → 交换点 → 组装段读取 front 快照 + RegistrySnapshot + HistoryWindow
    for (int i = 0; i < 5; ++i) {
        const core::u64 t0 = ZoneTickBegin(za);
        ZoneTickEnd(za, t0);
    }
    for (int i = 0; i < 3; ++i) {
        const core::u64 t0 = ZoneTickBegin(zb);
        ZoneTickEnd(zb, t0);
    }
    for (int i = 0; i < 2; ++i) {
        const core::u64 t0 = ZoneTickBegin(zc);
        ZoneTickEnd(zc, t0);
    }
    const core::u32 frameIdx = DoSwap();
    detail::BindExportSessionInfo(kFrameRecCap, kZoneCap, kThreadSlots, kHistBindDefault);

    const std::string path = (dir / "export_full.pfex").string();
    const size_t evBase = EventCount();
    REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
    const AssembledPayload p = ExportAssemble();
    REQUIRE(p.ok);
    REQUIRE_FALSE(p.bytes.empty());
    const std::vector<core::u8> payloadCopy(p.bytes.begin(), p.bytes.end()); // 快照载荷（组装缓冲复用安全）
    // ② 投递段先行收口（缺陷②返修：链收口后再解析，REQUIRE 失败不残留单飞行态）
    const ReceiptHandle tok = ExportSubmitToChannel(p, path);
    REQUIRE(tok.IsValid());
    REQUIRE(PumpUntilTerminal(tok, 2.0));
    REQUIRE(core::IoSubmitPoll(tok) == core::kErrorOk);
    ExportFinalize(tok);
    REQUIRE(EventCount() == evBase + 1); // API-R04：终态事件恰好一次覆盖 ①+②
    const std::vector<ExportEventRecord> evs = EventsSince(evBase);
    CHECK(evs[0].ok);
    CHECK(evs[0].code == core::kErrorOk);
    CHECK(evs[0].path == path);
    std::vector<core::u8> fileBytes;
    REQUIRE(ReadAllBytes(fs::path(path), fileBytes));
    REQUIRE(fileBytes.size() == payloadCopy.size());
    CHECK(std::equal(fileBytes.begin(), fileBytes.end(), payloadCopy.begin()));
    // ① 组装段逐段解析（收口后进行）：头段 / 注册表段 / 逐帧记录段 / 统计摘要段
    ParsedPayload pp;
    REQUIRE(ParseBinaryV1(payloadCopy.data(), payloadCopy.size(), pp));
    CHECK(pp.consumed == payloadCopy.size());
    CHECK(pp.magic == kBinaryV1Magic);
    CHECK(pp.schemaId == kBinaryV1SchemaId);
    CHECK(pp.schemaVersion == kBinaryV1SchemaVersion);
    CHECK(pp.tickFrequency == kTickFrequencyHz);
    CHECK(pp.frameRecordCapacity == kFrameRecCap);
    CHECK(pp.zoneTableCapacity == kZoneCap);
    CHECK(pp.threadSlotCapacity == kThreadSlots);
    CHECK(pp.historyFrames == kHistBindDefault);
    CHECK(pp.registryCount == regBase + 3); // 缺陷③：增量口径
    // 返修单#3②：历史环形含卫兵保底 DoSwap 等前序帧残留 → 快照 frames = 环形窗口
    // 全量；frameCount/frames.size() 按环形实况口径（≥1 且 ≤ 窗口绑定容量），
    // 本帧逐字段断言以 frameIndex==frameIdx 定位。
    CHECK(pp.frameCount >= 1);
    CHECK(pp.frameCount <= kHistBindDefault);
    CHECK(pp.frameCount == pp.frames.size());
    CHECK(pp.summaryCount == regBase + 3);
    CHECK(pp.flags == 0);
    REQUIRE(pp.registryNames.size() == regBase + 3);
    CHECK(pp.registryNames[regBase + 0] == "exp.alpha"); // 3 个新名位于尾部（登记序）
    CHECK(pp.registryNames[regBase + 1] == "exp.beta");
    CHECK(pp.registryNames[regBase + 2] == "exp.gamma");
    const FrameStats* mine = nullptr;  // 主会话直修：pp.frames 元素类型为 FrameStats（tw 返修 #3 循环类型笔误）
    core::u32 prevFrame = 0;
    bool frameSeqMonotonic = true;
    for (const FrameStats& fr : pp.frames) { // 帧序单调（登记序稳定）+ 本帧定位
        if (prevFrame != 0 && fr.frameIndex <= prevFrame) {
            frameSeqMonotonic = false;
        }
        prevFrame = fr.frameIndex;
        if (fr.frameIndex == frameIdx) {
            mine = &fr;
        }
    }
    CHECK(frameSeqMonotonic);
    REQUIRE(mine != nullptr); // 本帧位于环形窗口
    CHECK(mine->zoneRecordCount == 10);
    CHECK(mine->droppedSamples == 0);
    CHECK(mine->threadSlotUsed >= 1);
    CHECK(mine->zoneRegistered == regBase + 3);
    CHECK(pp.frames.back().frameIndex == frameIdx); // 窗口最新帧 = 本帧
    CHECK(pp.frontStats.frameIndex == frameIdx);
    REQUIRE(pp.summary.size() == regBase + 3);
    CHECK(pp.summary[regBase + 0].zoneId == za);
    CHECK(pp.summary[regBase + 0].callCount == 5);
    CHECK(pp.summary[regBase + 1].zoneId == zb);
    CHECK(pp.summary[regBase + 1].callCount == 3);
    CHECK(pp.summary[regBase + 2].zoneId == zc);
    CHECK(pp.summary[regBase + 2].callCount == 2);
    CHECK(pp.summary[regBase + 0].totalMs >= 0.0);
    CHECK(pp.summary[regBase + 0].counterTotal == 0);
    RemoveDir(dir);
}

// =============================================================================
// 正常：终态事件 ok=true 全链对账（API-R04 ①+②）与单飞行释放
// =============================================================================

TEST_CASE("终态事件全链对账与单飞行释放", "[normal]") {
    EnsureReady();
    const fs::path dir = CaseDir("reconcile");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    const std::string path = (dir / "reconcile.pfex").string();
    DoSwap();
    const size_t evBase = EventCount();
    REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
    // ① 组装段完成、② 投递发起完成：均无终态事件（显式终态仅在回执到达时发布）
    const AssembledPayload p = ExportAssemble();
    REQUIRE(p.ok);
    CHECK(EventCount() == evBase);
    const ReceiptHandle tok = ExportSubmitToChannel(p, path);
    REQUIRE(tok.IsValid());
    CHECK(EventCount() == evBase);
    REQUIRE(PumpUntilTerminal(tok, 2.0));
    ExportFinalize(tok);
    REQUIRE(EventCount() == evBase + 1);
    const std::vector<ExportEventRecord> evs = EventsSince(evBase);
    CHECK(evs[0].ok);
    CHECK(evs[0].code == core::kErrorOk);
    CHECK(evs[0].path == path);
    // 回执即终态用毕失效：单飞行释放，下一触发可进
    REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
    REQUIRE(DrivePendingChain(path));
    RemoveDir(dir);
}

// =============================================================================
// 异常：关断态（门控关闭）导出请求 → 0x0010_0002
// =============================================================================

TEST_CASE("关断态门控关闭导出请求拒绝", "[exception]") {
    EnsureReady();
    const fs::path dir = CaseDir("gate_off");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    const std::string path = (dir / "gate_off.pfex").string();
    GateFlip(false); // 关断态（可 SetEnabled/GateFlip(true) 后重试）
    const core::Result<void> r = ExportProfile(path, ExportFormat::BinaryV1);
    REQUIRE(r.IsErr());
    CHECK(r.error == kProfilerErrorNotEnabled); // 0x0010_0002
    GateFlip(true);
    // 无状态扰动：恢复后触发/全链正常
    DoSwap();
    REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
    REQUIRE(DrivePendingChain(path));
    RemoveDir(dir);
}

// =============================================================================
// 并发 [stress]：[Game] 触发 × [Profiler] 组装/投递/回执驱动 × 引用计数快照读者
// =============================================================================

TEST_CASE("触发组装回执全链并发与快照隔离", "[normal][stress]") {
    EnsureReady();
    const fs::path dir = CaseDir("conc");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    std::atomic<bool> gameDone{false};
    std::atomic<core::u32> successes{0};
    std::atomic<core::u32> conflicts{0};
    std::atomic<core::u32> completed{0};
    std::atomic<core::u32> finalized{0};
    std::atomic<core::u32> chainFails{0};
    std::atomic<core::u32> frames{0};
    std::atomic<core::u64> rcOps{0};

    const auto window = std::chrono::milliseconds(kConcWindowMs);
    const auto gameDeadline = SteadyClock::now() + window;
    const auto hardDeadline = gameDeadline + std::chrono::milliseconds(2500);

    // [Profiler] 采样线程执行面模拟：组装/投递发起/泵/回执消费 + 交换点（同序单飞行）
    std::thread sampler([&]() {
        core::platform_detail::MarkCurrentThreadAsIO();
        core::u32 iter = 0;
        while (SteadyClock::now() < hardDeadline) {
            if (gameDone.load(std::memory_order_seq_cst) &&
                successes.load(std::memory_order_seq_cst) == completed.load(std::memory_order_seq_cst)) {
                break;
            }
            const AssembledPayload p = ExportAssemble(); // 空转 ok=false 快速返回
            if (p.ok) {
                const core::u32 idx = completed.fetch_add(1, std::memory_order_relaxed);
                const std::string path =
                    (dir / ("conc_" + std::to_string(idx) + ".pfex")).string();
                const ReceiptHandle tok = ExportSubmitToChannel(p, path);
                if (tok.IsValid() && PumpUntilTerminal(tok, 2.0)) {
                    ExportFinalize(tok);
                    finalized.fetch_add(1, std::memory_order_relaxed);
                } else {
                    chainFails.fetch_add(1, std::memory_order_relaxed);
                }
            }
            if (++iter % 16 == 0) {
                SwapPointExecute(frames.fetch_add(1, std::memory_order_relaxed) + 1000000);
            }
            std::this_thread::sleep_for(std::chrono::microseconds(150));
        }
    });
    // [Any] 引用计数快照读者 ×2（读侧取得与写侧交换并发安全——引用计数隔离验证）
    std::thread readerA([&]() {
        while (SteadyClock::now() < gameDeadline) {
            const SnapshotHandle h = SnapshotAcquire();
            if (h.IsValid()) {
                (void)SnapshotFrameStats(h);
                (void)SnapshotZoneTree(h);
                SnapshotRelease(h);
                rcOps.fetch_add(1, std::memory_order_relaxed);
            }
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    });
    std::thread readerB = std::thread([&]() {
        while (SteadyClock::now() < gameDeadline) {
            const SnapshotHandle h = SnapshotAcquire();
            if (h.IsValid()) {
                (void)SnapshotFrameStats(h);
                SnapshotRelease(h);
                rcOps.fetch_add(1, std::memory_order_relaxed);
            }
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    });
    // [Game] 触发面（路径名序 = 组装消费序：单 pending 槽严格序；链数上限防事件队列满载）
    const core::u32 maxChains = STRESS_SCALE >= 10000 ? 2000u : 500u;
    std::thread game([&]() {
        core::u32 mySuccess = 0;
        while (SteadyClock::now() < gameDeadline && mySuccess < maxChains) {
            const std::string path = (dir / ("conc_" + std::to_string(mySuccess) + ".pfex")).string();
            if (ExportProfile(path, ExportFormat::BinaryV1).IsOk()) {
                successes.fetch_add(1, std::memory_order_relaxed);
                ++mySuccess;
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            } else {
                conflicts.fetch_add(1, std::memory_order_relaxed);
                std::this_thread::sleep_for(std::chrono::microseconds(50));
            }
        }
        gameDone.store(true, std::memory_order_seq_cst);
    });

    game.join();
    sampler.join();
    readerA.join();
    readerB.join();
    DrainEvents(2.0); // 非主线程 Publish 入队 → 主线程 S0 派发排空

    CHECK(successes.load() >= 1);
    CHECK(completed.load() == successes.load()); // 每个 Ok 待决请求恰好组装一次
    CHECK(finalized.load() == successes.load()); // 每链恰好一次终态回执消费
    CHECK(chainFails.load() == 0);
    const std::vector<ExportEventRecord> evs = EventsSince(0);
    size_t okCnt = 0;
    size_t failCnt = 0;
    for (const ExportEventRecord& e : evs) {
        if (e.ok && e.path.find("conc_") != std::string::npos) {
            ++okCnt;
        } else if (!e.ok) {
            ++failCnt;
        }
    }
    CHECK(okCnt == finalized.load());
    CHECK(failCnt == 0);
    CHECK(AggResidueStats().snapshotPoolLeak == 0); // 引用计数无泄漏（快照隔离干净）
    CHECK(rcOps.load() > 0);
    ReleasePendingChain(); // 缺陷②：收尾兜底排空（对账成立时为无操作）
    RemoveDir(dir);
}

// =============================================================================
// 边界：0 记录帧导出（空态记录段合法）
// =============================================================================

TEST_CASE("零记录帧导出空态记录段合法", "[edge]") {
    EnsureReady();
    const fs::path dir = CaseDir("zero_frame");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    detail::BindExportSessionInfo(kFrameRecCap, kZoneCap, kThreadSlots, 1);
    const core::u32 idx = DoSwap(); // 本帧零记录（自上次交换后无提交）
    const std::string path = (dir / "zero.pfex").string();
    REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
    const AssembledPayload p = ExportAssemble();
    REQUIRE(p.ok);
    ParsedPayload pp;
    REQUIRE(ParseBinaryV1(p.bytes.data(), p.bytes.size(), pp));
    CHECK(pp.frameCount == 1);
    CHECK(pp.historyFrames == 1);
    REQUIRE(pp.frames.size() == 1);
    CHECK(pp.frames[0].frameIndex == idx);
    CHECK(pp.frames[0].zoneRecordCount == 0);
    CHECK(pp.frames[0].droppedSamples == 0);
    CHECK(pp.summaryCount == g_regCount);
    // 全链落盘成立（空态记录段合法且可投递）
    const ReceiptHandle tok = ExportSubmitToChannel(p, path);
    REQUIRE(tok.IsValid());
    REQUIRE(PumpUntilTerminal(tok, 2.0));
    ExportFinalize(tok);
    std::vector<core::u8> fileBytes;
    REQUIRE(ReadAllBytes(fs::path(path), fileBytes));
    CHECK(fileBytes.size() == p.bytes.size());
    detail::BindExportSessionInfo(kFrameRecCap, kZoneCap, kThreadSlots, kHistBindDefault);
    RemoveDir(dir);
}

// =============================================================================
// 边界：历史环形恰好满容量导出（绑定容量 600 帧全量 + 淘汰推进）
// =============================================================================

TEST_CASE("历史环形恰好满容量导出与淘汰推进", "[edge]") {
    EnsureReady();
    const fs::path dir = CaseDir("full_hist");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    const ZoneId za = RegZone("exp.full.a");
    detail::BindExportSessionInfo(kFrameRecCap, kZoneCap, kThreadSlots, kHistBindFull);
    const core::u32 base = g_frameCursor + 1;
    for (core::u32 i = 0; i < kHistBindFull; ++i) { // 600 帧 × 每帧 1 记录
        const core::u64 t0 = ZoneTickBegin(za);
        ZoneTickEnd(za, t0);
        SwapPointExecute(base + i);
    }
    g_frameCursor = base + kHistBindFull - 1;
    const std::string path = (dir / "full600.pfex").string();
    REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
    const AssembledPayload p = ExportAssemble();
    REQUIRE(p.ok);
    ParsedPayload pp;
    REQUIRE(ParseBinaryV1(p.bytes.data(), p.bytes.size(), pp));
    CHECK(pp.frameCount == kHistBindFull); // 恰好满容量
    CHECK(pp.historyFrames == kHistBindFull);
    REQUIRE(pp.frames.size() == kHistBindFull);
    for (core::u32 i = 0; i < kHistBindFull; ++i) { // 登记序稳定 + 帧序单调
        CHECK(pp.frames[i].frameIndex == base + i);
        CHECK(pp.frames[i].zoneRecordCount == 1);
    }
    const ReceiptHandle tok = ExportSubmitToChannel(p, path);
    REQUIRE(tok.IsValid());
    REQUIRE(PumpUntilTerminal(tok, 2.0));
    ExportFinalize(tok);
    // 再推进一帧：最旧淘汰、窗口仍满容量（环形翻转点）
    const core::u64 t0 = ZoneTickBegin(za);
    ZoneTickEnd(za, t0);
    SwapPointExecute(base + kHistBindFull);
    g_frameCursor = base + kHistBindFull;
    const std::string path2 = (dir / "full601.pfex").string();
    REQUIRE(ExportProfile(path2, ExportFormat::BinaryV1).IsOk());
    const AssembledPayload p2 = ExportAssemble();
    REQUIRE(p2.ok);
    ParsedPayload pp2;
    REQUIRE(ParseBinaryV1(p2.bytes.data(), p2.bytes.size(), pp2));
    CHECK(pp2.frameCount == kHistBindFull);
    REQUIRE(pp2.frames.size() == kHistBindFull);
    CHECK(pp2.frames[0].frameIndex == base + 1); // base 帧已淘汰
    CHECK(pp2.frames.back().frameIndex == base + kHistBindFull);
    // 返修单#3① 根因修复：第二链必须驱动至终态收口（否则「已组装未投递」态
    // inFlight 卡死 → 后续用例 ExportProfile 连锁 0x0010_0004）
    const ReceiptHandle tok2 = ExportSubmitToChannel(p2, path2);
    REQUIRE(tok2.IsValid());
    REQUIRE(PumpUntilTerminal(tok2, 2.0));
    ExportFinalize(tok2);
    detail::BindExportSessionInfo(kFrameRecCap, kZoneCap, kThreadSlots, kHistBindDefault);
    RemoveDir(dir);
}

// =============================================================================
// 边界：导出路径极长 / 特殊字符 / 空路径 / 超长拒绝（通道侧路径语义联测）
// =============================================================================

TEST_CASE("导出路径极长与特殊字符边界", "[edge]") {
    EnsureReady();
    const fs::path dir = CaseDir("longpath");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    DoSwap();
    // 空路径 → 0x0010_0001（路径非法）
    {
        const core::Result<void> r = ExportProfile(std::string_view{}, ExportFormat::BinaryV1);
        REQUIRE(r.IsErr());
        CHECK(r.error == kProfilerErrorExportFailed);
    }
    // 超长（size == kPathBytes）→ 0x0010_0001（路径非法或超长；CAS 之前拒绝，零状态扰动）
    {
        const std::string over(kPathBytesLimit, 'a');
        const core::Result<void> r = ExportProfile(over, ExportFormat::BinaryV1);
        REQUIRE(r.IsErr());
        CHECK(r.error == kProfilerErrorExportFailed);
    }
    // 极长合法路径（~900 字节，组件 ≤255）+ 特殊字符（空格 + UTF-8）全链落盘
    std::string special = "exp chain 特殊字符 ✦.pfex";
    fs::path deep = dir;
    std::string longPathStr;
    {
        fs::path cur = deep;
        while (cur.string().size() < 820) {
            cur /= std::string(200, 'd'); // 组件 200 字节（≤255 组件上限）
        }
        cur /= special;
        longPathStr = cur.string();
    }
    REQUIRE(longPathStr.size() < kPathBytesLimit);
    std::error_code ec;
    fs::create_directories(fs::path(longPathStr).parent_path(), ec);
    REQUIRE_FALSE(ec);
    const size_t evBase = EventCount();
    REQUIRE(ExportProfile(longPathStr, ExportFormat::BinaryV1).IsOk());
    const AssembledPayload p = ExportAssemble();
    REQUIRE(p.ok);
    const ReceiptHandle tok = ExportSubmitToChannel(p, longPathStr);
    REQUIRE(tok.IsValid());
    REQUIRE(PumpUntilTerminal(tok, 2.0));
    ExportFinalize(tok);
    REQUIRE(EventCount() == evBase + 1);
    const std::vector<ExportEventRecord> evs = EventsSince(evBase);
    CHECK(evs[0].ok);
    CHECK(evs[0].path == longPathStr); // 终态事件路径回传逐字一致（槽位环形承载）
    std::vector<core::u8> fileBytes;
    REQUIRE(ReadAllBytes(fs::path(longPathStr), fileBytes));
    CHECK(fileBytes.size() == p.bytes.size());
    CHECK(std::equal(fileBytes.begin(), fileBytes.end(), p.bytes.begin()));
    // 恢复默认绑定（无状态遗留）后单飞行可复用
    REQUIRE(ExportProfile((dir / "after_long.pfex").string(), ExportFormat::BinaryV1).IsOk());
    REQUIRE(DrivePendingChain((dir / "after_long.pfex").string()));
    RemoveDir(dir);
}

// =============================================================================
// 异常：并发导出冲突 0x0010_0004（直接失败不排队）
// =============================================================================

TEST_CASE("并发导出冲突直接失败不排队", "[exception]") {
    EnsureReady();
    const fs::path dir = CaseDir("conflict");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    DoSwap();
    const std::string p1 = (dir / "c1.pfex").string();
    const std::string p2 = (dir / "c2.pfex").string();
    const std::string p3 = (dir / "c3.pfex").string();
    REQUIRE(ExportProfile(p1, ExportFormat::BinaryV1).IsOk());
    // 主线程后续请求直接失败
    {
        const core::Result<void> r = ExportProfile(p2, ExportFormat::BinaryV1);
        REQUIRE(r.IsErr());
        CHECK(r.error == kProfilerErrorExportInProgress); // 0x0010_0004
    }
    // 异线程并发请求同样直接失败（不排队）
    std::atomic<core::ErrorCode> remoteCode{core::kErrorOk};
    std::thread t([&]() {
        const core::Result<void> r = ExportProfile(p3, ExportFormat::BinaryV1);
        remoteCode.store(r.error, std::memory_order_release);
    });
    t.join();
    CHECK(remoteCode.load(std::memory_order_acquire) == kProfilerErrorExportInProgress);
    // 全链收口后单飞行释放，重试成功
    REQUIRE(DrivePendingChain(p1));
    REQUIRE(ExportProfile(p2, ExportFormat::BinaryV1).IsOk());
    REQUIRE(DrivePendingChain(p2));
    RemoveDir(dir);
}

// =============================================================================
// 并发 [stress]：单飞行标志并发置位竞态（多 [Game] 同拍触发——仅一者成功）
// =============================================================================

TEST_CASE("单飞行并发置位竞态同拍仅一者成功", "[concurrency][stress]") {
    EnsureReady();
    const fs::path dir = CaseDir("race");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    DoSwap();
    constexpr core::u32 kThreads = 8;
    const core::u32 rounds = STRESS_SCALE / 16; // 调试档 62 轮/线程（500 尝试）；全量档 625（5000 尝试，事件队列 8192 承载内）
    struct ThreadStat {
        std::atomic<core::u32> ok{0};
        std::atomic<core::u32> conflict{0};
        std::atomic<core::u32> disabled{0};
        std::atomic<core::u32> other{0};
    };
    std::vector<ThreadStat> stats(kThreads);
    std::atomic<core::u32> chainFails{0};
    const size_t evBase = EventCount();
    std::vector<std::thread> threads;
    for (core::u32 t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t]() {
            core::platform_detail::MarkCurrentThreadAsIO(); // 竞得链后需泵驱动写盘
            for (core::u32 r = 0; r < rounds; ++r) {
                const std::string path =
                    (dir / ("race_" + std::to_string(t) + "_" + std::to_string(r) + ".pfex")).string();
                const core::Result<void> res = ExportProfile(path, ExportFormat::BinaryV1);
                if (res.IsOk()) {
                    stats[t].ok.fetch_add(1, std::memory_order_relaxed);
                    const AssembledPayload p = ExportAssemble();
                    const ReceiptHandle tok =
                        p.ok ? ExportSubmitToChannel(p, path) : ReceiptHandle{};
                    if (tok.IsValid() && PumpUntilTerminal(tok, 2.0)) {
                        ExportFinalize(tok);
                    } else {
                        chainFails.fetch_add(1, std::memory_order_relaxed);
                    }
                } else if (res.error == kProfilerErrorExportInProgress) {
                    stats[t].conflict.fetch_add(1, std::memory_order_relaxed);
                } else if (res.error == kProfilerErrorNotEnabled) {
                    stats[t].disabled.fetch_add(1, std::memory_order_relaxed);
                } else {
                    stats[t].other.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }
    for (std::thread& th : threads) {
        th.join();
    }
    DrainEvents(2.0);
    core::u32 totalOk = 0;
    core::u32 totalConflict = 0;
    core::u32 totalOther = 0;
    core::u32 totalDisabled = 0;
    for (const ThreadStat& s : stats) {
        totalOk += s.ok.load();
        totalConflict += s.conflict.load();
        totalOther += s.other.load();
        totalDisabled += s.disabled.load();
    }
    CHECK(totalOk >= 1);
    CHECK(totalOther == 0);   // 不允许出现 0x0010_0001 等非预期码
    CHECK(totalDisabled == 0);
    CHECK(chainFails.load() == 0);
    CHECK(totalOk + totalConflict == kThreads * rounds); // 全部请求均被单飞行约束判定
    // 每个成功链恰好一个 ok=true 终态事件（单飞行全链约束的并发一致性）
    const std::vector<ExportEventRecord> evs = EventsSince(evBase);
    size_t okCnt = 0;
    for (const ExportEventRecord& e : evs) {
        if (e.ok && e.path.find("race_") != std::string::npos) {
            ++okCnt;
        }
    }
    CHECK(okCnt == totalOk);
    RemoveDir(dir);
}

// =============================================================================
// 并发：Pending 非终态保持与单飞行保持（PF-F 4A 回执契约 + 0x0001_0008 三态）
// =============================================================================

TEST_CASE("Pending非终态保持与单飞行保持", "[concurrency]") {
    EnsureReady();
    const fs::path dir = CaseDir("pending");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    DoSwap();
    const std::string p1 = (dir / "pending.pfex").string();
    REQUIRE(ExportProfile(p1, ExportFormat::BinaryV1).IsOk());
    const AssembledPayload p = ExportAssemble();
    REQUIRE(p.ok);
    const ReceiptHandle tok = ExportSubmitToChannel(p, p1);
    REQUIRE(tok.IsValid());
    // 未泵驱动：IoSubmitPoll = 0x0001_0008（Pending 承载；含取消请求已发出未停止态）
    CHECK(core::IoSubmitPoll(tok) == kBusyPending);
    const size_t evBase = EventCount();
    ExportFinalize(tok); // Pending → 非终态返回，无事件发布
    CHECK(EventCount() == evBase);
    // 单飞行保持：在飞链未收口，后续请求冲突
    {
        const core::Result<void> r =
            ExportProfile((dir / "next.pfex").string(), ExportFormat::BinaryV1);
        REQUIRE(r.IsErr());
        CHECK(r.error == kProfilerErrorExportInProgress);
    }
    // 泵驱动写盘 → Done → 终态消费 → 释放
    REQUIRE(PumpUntilTerminal(tok, 2.0));
    CHECK(core::IoSubmitPoll(tok) == core::kErrorOk);
    ExportFinalize(tok);
    REQUIRE(EventCount() == evBase + 1);
    CHECK(EventsSince(evBase)[0].ok);
    REQUIRE(ExportProfile(p1, ExportFormat::BinaryV1).IsOk());
    REQUIRE(DrivePendingChain(p1));
    RemoveDir(dir);
}

// =============================================================================
// 异常：投递段无效载荷 / 空路径 → 0x0010_0001 终态失败收口
// =============================================================================

TEST_CASE("投递段无效载荷与空路径终态失败", "[exception]") {
    EnsureReady();
    const fs::path dir = CaseDir("invalid_submit");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    DoSwap();
    const size_t evBase = EventCount();
    // 无效载荷（ok=false 空载荷）→ 终态失败 + 无效票据（非终态零后台工作）
    {
        const ReceiptHandle tok = ExportSubmitToChannel(AssembledPayload{}, "ignored.pfex");
        CHECK_FALSE(tok.IsValid());
        REQUIRE(EventCount() == evBase + 1);
        const std::vector<ExportEventRecord> evs = EventsSince(evBase);
        CHECK_FALSE(evs[0].ok);
        CHECK(evs[0].code == kProfilerErrorExportFailed); // 0x0010_0001
    }
    // 有效载荷 + 空路径 → 终态失败 + 链收口（ResetChain：单飞行释放）
    {
        const std::string path = (dir / "valid_payload.pfex").string();
        REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
        const AssembledPayload p = ExportAssemble();
        REQUIRE(p.ok);
        const ReceiptHandle tok = ExportSubmitToChannel(p, std::string_view{});
        CHECK_FALSE(tok.IsValid());
        REQUIRE(EventCount() == evBase + 2);
        CHECK_FALSE(EventsSince(evBase)[1].ok);
        CHECK(EventsSince(evBase)[1].code == kProfilerErrorExportFailed);
        // 链已收口：下一触发可进（无半开状态遗留）
        REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
        REQUIRE(DrivePendingChain(path));
    }
    RemoveDir(dir);
}

// =============================================================================
// 异常：回执失败路径（通道 Err 透传 → ok=false 无半写残留）
// =============================================================================

TEST_CASE("回执失败路径通道错误透传无半写", "[exception]") {
    EnsureReady();
    const fs::path dir = CaseDir("receipt_err");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    DoSwap();
    const std::string badPath = "/kestrel_no_such_dir_4A/export_fail.pfex"; // 写盘必败（无目录）
    const size_t evBase = EventCount();
    REQUIRE(ExportProfile(badPath, ExportFormat::BinaryV1).IsOk());
    const AssembledPayload p = ExportAssemble();
    REQUIRE(p.ok);
    const ReceiptHandle tok = ExportSubmitToChannel(p, badPath); // 投递发起成功（通道接受）
    REQUIRE(tok.IsValid());
    REQUIRE(PumpUntilTerminal(tok, 2.0));
    const core::ErrorCode st = core::IoSubmitPoll(tok);
    CHECK(st != core::kErrorOk);
    CHECK(st != kBusyPending); // Err 终态（错误码透传，含失败清理完成后发布）
    ExportFinalize(tok);
    REQUIRE(EventCount() == evBase + 1);
    const std::vector<ExportEventRecord> evs = EventsSince(evBase);
    CHECK_FALSE(evs[0].ok);
    CHECK(evs[0].code == kProfilerErrorExportFailed); // 失败 → 0x0010_0001 + ok=false
    CHECK(evs[0].path == badPath);
    // 无半写残留：目标文件不存在
    std::error_code ec;
    CHECK_FALSE(fs::exists(fs::path(badPath), ec));
    // 链收口：重试可进
    REQUIRE(ExportProfile((dir / "retry.pfex").string(), ExportFormat::BinaryV1).IsOk());
    REQUIRE(DrivePendingChain((dir / "retry.pfex").string()));
    RemoveDir(dir);
}

// =============================================================================
// 异常：IoSubmit 通道真实面（三态 / 满载 Busy / InvalidParam / 泵驱动写盘 / 导出链满载）
// =============================================================================

TEST_CASE("IO投递通道真实面与导出链满载失败", "[exception]") {
    EnsureReady();
    const fs::path dir = CaseDir("io_channel");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    // 1) 16 槽全占（通道深度 16）——零替身真实投递
    std::vector<core::IoSubmitToken> toks;
    std::vector<std::vector<core::u8>> contents;
    for (core::u32 i = 0; i < 16; ++i) {
        std::vector<core::u8> content(i + 1, static_cast<core::u8>(0x40 + i));
        const std::string path = (dir / ("slot_" + std::to_string(i) + ".pfex")).string();
        const core::Result<core::IoSubmitToken> r =
            core::IoSubmitWrite(path, std::span<const core::u8>(content));
        REQUIRE(r.IsOk());
        REQUIRE(r.value.IsValid());
        toks.push_back(r.value);
        contents.push_back(std::move(content));
    }
    CHECK(core::IoSubmitPoll(toks[0]) == kBusyPending); // 已接单未取走 = Pending
    // 2) 第 17 单 → 满载 Busy 0x0001_0008（不静默丢弃）
    {
        const std::vector<core::u8> extra{core::u8{1}, core::u8{2}};
        const core::Result<core::IoSubmitToken> r =
            core::IoSubmitWrite((dir / "overflow.pfex").string(), std::span<const core::u8>(extra));
        REQUIRE(r.IsErr());
        CHECK(r.error == kBusyPending);
    }
    // 3) 超限投递 → InvalidParam 0x0001_0002（未获票据的投递失败零后台工作）
    {
        const std::string over(kPathBytesLimit, 'p');
        const core::Result<core::IoSubmitToken> r1 =
            core::IoSubmitWrite(over, std::span<const core::u8>(contents[0]));
        REQUIRE(r1.IsErr());
        CHECK(r1.error == kErrInvalidParamCore);
        std::vector<core::u8> big((size_t{1} << 20) + 1, core::u8{7}); // 通道单块峰值 1 MiB + 1
        const core::Result<core::IoSubmitToken> r2 =
            core::IoSubmitWrite((dir / "big.pfex").string(), std::span<const core::u8>(big));
        REQUIRE(r2.IsErr());
        CHECK(r2.error == kErrInvalidParamCore);
    }
    // 4) 失效票据轮询 → Busy 承载（代际/越界防护）
    CHECK(core::IoSubmitPoll(core::IoSubmitToken{}) == kBusyPending);
    CHECK(core::IoSubmitPoll(core::IoSubmitToken{9999u, 1u}) == kBusyPending);
    // 5) 导出链投递发起遇真实满载 → 0x0010_0001 终态失败 + 无效票据 + 链收口
    std::string pendingPath;
    {
        const size_t evBase = EventCount();
        const std::string path = (dir / "chain_busy.pfex").string();
        REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
        const AssembledPayload p = ExportAssemble();
        REQUIRE(p.ok);
        const ReceiptHandle tok = ExportSubmitToChannel(p, path);
        CHECK_FALSE(tok.IsValid()); // 通道拒绝 → 无效票据（未获票据的投递失败零后台工作）
        REQUIRE(EventCount() == evBase + 1);
        CHECK_FALSE(EventsSince(evBase)[0].ok);
        CHECK(EventsSince(evBase)[0].code == kProfilerErrorExportFailed);
        // 失败分支已 ResetChain → 链收口：下一触发直接成功（预登记 pending，
        // 待第 6 步通道排空后由第 8 步驱动收尾）
        pendingPath = path;
        REQUIRE(ExportProfile(pendingPath, ExportFormat::BinaryV1).IsOk());
    }
    // 6) 泵驱动写盘：有界步进 + FIFO + 文件内容逐字节一致
    {
        core::u32 pumped = 0;
        const auto deadline = SteadyClock::now() + std::chrono::seconds(5);
        for (;;) {
            const core::u32 n = core::platform_detail::IoChannelPump(4);
            pumped += n;
            if (n == 0) {
                break;
            }
            REQUIRE(SteadyClock::now() < deadline); // 截止时间兜底（无无限泵）
        }
        CHECK(pumped == 16);
        CHECK(core::IoSubmitPoll(toks[0]) == core::kErrorOk); // Done（文件提交完成）
        for (core::u32 i = 0; i < 16; ++i) {
            std::vector<core::u8> fileBytes;
            REQUIRE(ReadAllBytes(
                dir / ("slot_" + std::to_string(i) + ".pfex"), fileBytes));
            CHECK(fileBytes == contents[i]);
        }
    }
    // 7) 排空后重试投递成功（下帧重试口径）
    {
        const std::vector<core::u8> retry{core::u8{9}};
        const core::Result<core::IoSubmitToken> r =
            core::IoSubmitWrite((dir / "retry.pfex").string(), std::span<const core::u8>(retry));
        REQUIRE(r.IsOk());
        REQUIRE(PumpUntilTerminal(r.value, 2.0));
        std::vector<core::u8> fileBytes;
        REQUIRE(ReadAllBytes(dir / "retry.pfex", fileBytes));
        CHECK(fileBytes == retry);
    }
    // 8) 通道排空后导出链恢复：先驱动第 5 步预登记的 pending，再全链复用
    DoSwap();
    REQUIRE(DrivePendingChain(pendingPath));
    REQUIRE(ExportProfile((dir / "final.pfex").string(), ExportFormat::BinaryV1).IsOk());
    REQUIRE(DrivePendingChain((dir / "final.pfex").string()));
    RemoveDir(dir);
}

// =============================================================================
// 异常：组装缓冲溢出 → 0x0010_0001（帧历史撑爆 1MiB 预分配组装缓冲）
// =============================================================================

TEST_CASE("组装缓冲溢出终态失败可重试", "[exception]") {
    EnsureReady();
    const fs::path dir = CaseDir("overflow");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    DoSwap(); // 确保 front 快照有效
    detail::BindExportSessionInfo(kFrameRecCap, kZoneCap, kThreadSlots, kHistBindOverflow);
    // 推进历史环形至窗口 ≥ 26215 帧（有界循环 + deadline）
    const auto deadline = SteadyClock::now() + std::chrono::seconds(20);
    while (AggResidueStats().historyUsed < kHistBindOverflow) {
        DoSwap();
        REQUIRE(SteadyClock::now() < deadline);
    }
    const std::string path = (dir / "overflow.pfex").string();
    const size_t evBase = EventCount();
    REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
    const AssembledPayload p = ExportAssemble(); // 组装段失败：ok=false 空载荷
    CHECK_FALSE(p.ok);
    CHECK(p.bytes.empty());
    REQUIRE(EventCount() == evBase + 1); // ① 组装段失败 → 终态事件 ok=false
    const std::vector<ExportEventRecord> evs = EventsSince(evBase);
    CHECK_FALSE(evs[0].ok);
    CHECK(evs[0].code == kProfilerErrorExportFailed); // 0x0010_0001
    // 可重试：链已收口（ResetChain），恢复小窗口后全链成功
    detail::BindExportSessionInfo(kFrameRecCap, kZoneCap, kThreadSlots, kHistBindDefault);
    const std::string path2 = (dir / "recovered.pfex").string();
    REQUIRE(ExportProfile(path2, ExportFormat::BinaryV1).IsOk());
    const AssembledPayload p2 = ExportAssemble();
    REQUIRE(p2.ok);
    CHECK(p2.bytes.size() < 1024u * 1024u);
    const ReceiptHandle tok = ExportSubmitToChannel(p2, path2);
    REQUIRE(tok.IsValid());
    REQUIRE(PumpUntilTerminal(tok, 2.0));
    ExportFinalize(tok);
    REQUIRE(EventCount() == evBase + 2);
    CHECK(EventsSince(evBase)[1].ok);
    RemoveDir(dir);
}

// =============================================================================
// 并发：回执消费与终态事件发布一致性——路径槽位环形隔离（6 链 > 4 槽）
// =============================================================================

TEST_CASE("终态事件路径槽位环形隔离一致性", "[concurrency]") {
    EnsureReady();
    const fs::path dir = CaseDir("ring");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    DoSwap();
    const size_t evBase = EventCount();
    for (core::u32 i = 0; i < 6; ++i) { // 6 链 > 4 环形槽：游标回绕不覆盖未消费路径
        const std::string path = (dir / ("ring_" + std::to_string(i) + ".pfex")).string();
        REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
        const AssembledPayload p = ExportAssemble();
        REQUIRE(p.ok);
        const ReceiptHandle tok = ExportSubmitToChannel(p, path);
        REQUIRE(tok.IsValid());
        REQUIRE(PumpUntilTerminal(tok, 2.0));
        ExportFinalize(tok); // 主线程同步派发：事件在下一链覆盖槽位前已被消费
        REQUIRE(EventCount() == evBase + i + 1);
        CHECK(EventsSince(evBase)[i].ok);
        CHECK(EventsSince(evBase)[i].path == path);
        CHECK(EventsSince(evBase)[i].code == core::kErrorOk);
    }
    RemoveDir(dir);
}

// =============================================================================
// 性能：导出全链链路验收（M7 回归基准）
// =============================================================================

TEST_CASE("导出全链链路验收", "[perf]") {
    EnsureReady();
    const fs::path dir = CaseDir("perf_chain");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    DoSwap();
    const core::u32 chains = STRESS_SCALE >= 10000 ? 500u : 200u;
    for (core::u32 i = 0; i < chains; ++i) {
        const std::string path = (dir / ("perf_" + std::to_string(i) + ".pfex")).string();
        const auto t0 = SteadyClock::now();
        REQUIRE(RunFullChain(path));
        const double ms = MsSince(t0);
        if (ms > kChainBudgetMs) {
            FAIL("全链超预算：ms=" + std::to_string(ms));
        }
    }
    RemoveDir(dir);
}

// =============================================================================
// 性能：组装段 O(历史帧数+记录数) 微基准
// =============================================================================

TEST_CASE("组装段微基准", "[perf]") {
    EnsureReady();
    const fs::path dir = CaseDir("perf_assemble");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    DoSwap();
    const core::u32 chains = STRESS_SCALE >= 10000 ? 500u : 200u;
    for (core::u32 i = 0; i < chains; ++i) {
        const std::string path = (dir / ("pa_" + std::to_string(i) + ".pfex")).string();
        REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
        const auto t0 = SteadyClock::now();
        const AssembledPayload p = ExportAssemble(); // 仅测组装段（零落盘）
        const double us = UsSince(t0);
        REQUIRE(p.ok);
        if (us > kAssembleBudgetUs) {
            FAIL("组装段超预算：us=" + std::to_string(us));
        }
        const ReceiptHandle tok = ExportSubmitToChannel(p, path);
        REQUIRE(tok.IsValid());
        REQUIRE(PumpUntilTerminal(tok, 2.0));
        ExportFinalize(tok);
    }
    RemoveDir(dir);
}

// =============================================================================
// 性能：投递发起 O(1) 验证
// =============================================================================

TEST_CASE("投递发起O(1)验证", "[perf]") {
    EnsureReady();
    const fs::path dir = CaseDir("perf_submit");
    if (SkipIfSettled(dir)) { return; } // 关停态卫兵（rand 序保险；未关停时探测链已排空零残留）
    DoSwap();
    const core::u32 chains = STRESS_SCALE >= 10000 ? 500u : 200u;
    for (core::u32 i = 0; i < chains; ++i) {
        const std::string path = (dir / ("ps_" + std::to_string(i) + ".pfex")).string();
        REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
        const AssembledPayload p = ExportAssemble();
        REQUIRE(p.ok);
        const auto t0 = SteadyClock::now();
        const ReceiptHandle tok = ExportSubmitToChannel(p, path); // O(1) 入队，零阻塞
        const double us = UsSince(t0);
        REQUIRE(tok.IsValid());
        if (us > kSubmitBudgetUs) {
            FAIL("投递发起超预算：us=" + std::to_string(us));
        }
        REQUIRE(PumpUntilTerminal(tok, 2.0));
        ExportFinalize(tok);
    }
    RemoveDir(dir);
}

// =============================================================================
// 关停组（返修注记：g_shutdownSettled 为进程级一次性状态机，置位不可逆——
// 整进程 decl/rand 跑仅「首个到达」的关停用例执行全路径，其余经 IsSettledProbe
// 降级为幂等收口验证；三出口全路径由 --per-case 独立进程逐个承接）
// =============================================================================

TEST_CASE("关停最终导出Completed执行体", "[normal]") {
    EnsureReady();
    const fs::path dir = CaseDir("shutdown_completed");
    if (IsProcessSettled((dir / "probe.pfex").string())) { // rand 序下前序关停用例已收口
        CHECK(ExportExecuteForShutdown(MonotonicDeadline{core::NowSeconds() + 1.0}) ==
              ExportShutdownOutcome::Completed);
        RemoveDir(dir);
        return;
    }
    DoSwap();
    const std::string path = (dir / "shutdown_ok.pfex").string();
    const size_t evBase = EventCount();
    REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk()); // 在飞链待决请求
    // 泵线程模拟 Asset IO 线程驱动（deadline 有界）
    std::atomic<bool> pumpStop{false};
    std::thread pump([&]() {
        core::platform_detail::MarkCurrentThreadAsIO();
        const auto dl = SteadyClock::now() + std::chrono::seconds(10);
        while (!pumpStop.load(std::memory_order_relaxed) && SteadyClock::now() < dl) {
            (void)core::platform_detail::IoChannelPump(4);
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    });
    const ExportShutdownOutcome outcome =
        ExportExecuteForShutdown(MonotonicDeadline{core::NowSeconds() + 5.0});
    pumpStop.store(true, std::memory_order_relaxed);
    pump.join();
    CHECK(outcome == ExportShutdownOutcome::Completed); // 已确认收口（组装退出 + 票据终态）
    REQUIRE(EventCount() == evBase + 1);
    CHECK(EventsSince(evBase)[0].ok);
    CHECK(EventsSince(evBase)[0].path == path);
    std::vector<core::u8> fileBytes;
    REQUIRE(ReadAllBytes(fs::path(path), fileBytes));
    CHECK(fileBytes.size() > 0);
    RemoveDir(dir);
}

TEST_CASE("关停最终导出FailedSettled收口", "[exception]") {
    EnsureReady();
    const fs::path dir = CaseDir("shutdown_failed");
    if (IsProcessSettled((dir / "probe.pfex").string())) { // 关停态一次性：降级为幂等收口验证
        CHECK(ExportExecuteForShutdown(MonotonicDeadline{core::NowSeconds() + 1.0}) ==
              ExportShutdownOutcome::Completed);
        RemoveDir(dir);
        return;
    }
    DoSwap();
    const std::string badPath = "/kestrel_no_such_dir_4A/shutdown_fail.pfex";
    const size_t evBase = EventCount();
    // 预置终态失败回执（写盘必败路径：泵驱动后 ErrDone）
    REQUIRE(ExportProfile(badPath, ExportFormat::BinaryV1).IsOk());
    const AssembledPayload p = ExportAssemble();
    REQUIRE(p.ok);
    const ReceiptHandle tok = ExportSubmitToChannel(p, badPath);
    REQUIRE(tok.IsValid());
    REQUIRE(PumpUntilTerminal(tok, 2.0));
    CHECK(core::IoSubmitPoll(tok) != core::kErrorOk);
    // 关停执行体：IO 终态失败收口 → FailedSettled（单飞行标志清位兜底）
    const ExportShutdownOutcome outcome =
        ExportExecuteForShutdown(MonotonicDeadline{core::NowSeconds() + 5.0});
    CHECK(outcome == ExportShutdownOutcome::FailedSettled);
    REQUIRE(EventCount() == evBase + 1);
    CHECK_FALSE(EventsSince(evBase)[0].ok);
    CHECK(EventsSince(evBase)[0].code == kProfilerErrorExportFailed);
    std::error_code ec;
    CHECK_FALSE(fs::exists(fs::path(badPath), ec));
    RemoveDir(dir);
}

TEST_CASE("关停最终导出Unconfirmed与确认收口续跑", "[exception]") {
    EnsureReady();
    const fs::path dir = CaseDir("shutdown_unconf");
    if (IsProcessSettled((dir / "probe.pfex").string())) { // 关停态一次性：降级为幂等收口验证
        CHECK(ExportExecuteForShutdown(MonotonicDeadline{core::NowSeconds() + 1.0}) ==
              ExportShutdownOutcome::Completed);
        RemoveDir(dir);
        return;
    }
    DoSwap();
    const std::string path = (dir / "unconf.pfex").string();
    const size_t evBase = EventCount();
    // 预置 Pending 回执（不泵驱动）→ 截止时间已过 → Unconfirmed（Pending 不计为完成）
    REQUIRE(ExportProfile(path, ExportFormat::BinaryV1).IsOk());
    const AssembledPayload p = ExportAssemble();
    REQUIRE(p.ok);
    const ReceiptHandle tok = ExportSubmitToChannel(p, path);
    REQUIRE(tok.IsValid());
    const ExportShutdownOutcome outcome =
        ExportExecuteForShutdown(MonotonicDeadline{core::NowSeconds() - 1.0});
    CHECK(outcome == ExportShutdownOutcome::Unconfirmed);
    CHECK(EventCount() == evBase); // 无终态事件
    // 仅已确认收口可继续：泵驱动 + 截止时间内收口 → Completed（单飞行清位兜底）
    std::atomic<bool> pumpStop{false};
    std::thread pump([&]() {
        core::platform_detail::MarkCurrentThreadAsIO();
        const auto dl = SteadyClock::now() + std::chrono::seconds(10);
        while (!pumpStop.load(std::memory_order_relaxed) && SteadyClock::now() < dl) {
            (void)core::platform_detail::IoChannelPump(4);
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    });
    const ExportShutdownOutcome outcome2 =
        ExportExecuteForShutdown(MonotonicDeadline{core::NowSeconds() + 5.0});
    pumpStop.store(true, std::memory_order_relaxed);
    pump.join();
    CHECK(outcome2 == ExportShutdownOutcome::Completed);
    REQUIRE(EventCount() == evBase + 1);
    CHECK(EventsSince(evBase)[0].ok);
    std::vector<core::u8> fileBytes;
    REQUIRE(ReadAllBytes(fs::path(path), fileBytes));
    CHECK(fileBytes.size() > 0);
    RemoveDir(dir);
}

TEST_CASE("关断态请求拒收与收口幂等清位兜底", "[exception]") {
    EnsureReady();
    const fs::path dir = CaseDir("shutdown_reject");
    // 空链收口一次进入关停态（g_shutdownSettled 置位）
    const ExportShutdownOutcome o1 =
        ExportExecuteForShutdown(MonotonicDeadline{core::NowSeconds() + 1.0});
    CHECK(o1 == ExportShutdownOutcome::Completed);
    // 关断态导出请求 → 0x0010_0002（组装/投递链零启动）
    {
        const core::Result<void> r =
            ExportProfile((dir / "rejected.pfex").string(), ExportFormat::BinaryV1);
        REQUIRE(r.IsErr());
        CHECK(r.error == kProfilerErrorNotEnabled);
    }
    // 收口幂等 + 单飞行标志泄漏清位兜底（空链 → Completed，无悬挂票据）
    const ExportShutdownOutcome o2 =
        ExportExecuteForShutdown(MonotonicDeadline{core::NowSeconds() + 1.0});
    CHECK(o2 == ExportShutdownOutcome::Completed);
    CHECK(AggResidueStats().snapshotPoolLeak == 0);
    RemoveDir(dir);
}

