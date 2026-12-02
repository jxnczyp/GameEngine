// =============================================================================
// Profiler/PF-F 叶子：导出链（export_chain）实现
// 详设路径：docs/profiler/export_chain_detailed_design.md（v1.0，冻结落卷
//           2026-11-29）；契约头 = include/profiler/export_chain.hpp。
// 执行面：组装/投递发起/回执消费/文本摘要全部 [Profiler] 采样线程（PF-ARB-2
//           方案 B）；触发面 ExportProfile [Game]；投递执行归 Core §2.9 通道
//           载体（PF-ARB-9 方案②——本文件零 FileSystem/WriteFileBlocking 调用）。
// 内存：运行期堆分配零出现——组装缓冲/文本缓冲/路径槽位全部静态存储预分配
//           （split_L1 PF-F 权威口径，记账 Tag=Profiler）；BinaryV1 POD 流直写
//           （MEM-R08，static_assert 逐结构零填充核验）。
// 线程：零 std::thread 符号（THR-R06）；跨线程移交仅经原子标志（pending 单向
//           [Game]→[Profiler]，release/acquire 配对——THR-R03 双缓冲交换同构）。
// =============================================================================

#include "profiler/export_chain.hpp"

#include <atomic>
#include <cstring>
#include <format>
#include <string>
#include <type_traits>

// 主会话直修：PF-C 持权 API（SnapshotHandle/RegistrySnapshot/SnapshotAcquire/
// SnapshotFrameStats/HistoryWindow）经 agg 契约头——簇编译暴露漏 include。
#include "profiler/aggregation_snapshot.hpp"

namespace engine::profiler {
namespace {

// ---- BinaryV1 常量与 POD 布局（v1-evolving：字段只增不改位宽，详设 §7）--------
constexpr core::u32 kBinaryV1Magic = 0x5845'4650u;      // 'P','F','E','X'（LE）
constexpr core::u16 kBinaryV1SchemaId = 0x0005;         // Core §7 schemaId 登记（PF-ARB-6）
constexpr core::u16 kBinaryV1SchemaVersion = 1;
constexpr core::u64 kTickFrequencyHz = 1'000'000'000u;  // Core §2.6 CpuTick = steady 纳秒（同源换算率）
constexpr core::u64 kFrameRecordMarker = 0x314D'5246u;  // 'F','R','M','1'（LE）帧界标记
constexpr core::u16 kExportFinishedTypeTag = 1;         // ProfileExportFinished 载荷类型标记
constexpr core::ErrorCode kIoSubmitPending = 0x0001'0008; // Core §2.9 通用段 Busy 承载 Pending（PF-F 4A 回执契约）

constexpr size_t kPathSlotCount = 4;               // 终态事件 payload 路径环形槽（S0 派发前不被覆盖）
constexpr size_t kPathBytes = 1024;                // 单路径存储上限（含 NUL 余量；极长路径边界用例）
constexpr size_t kAssembleBufferBytes = 1u << 20;  // 组装缓冲（采样线程预分配面，Tag=Profiler）
constexpr size_t kTextBufferBytes = 16u * 1024;    // 文本摘要缓冲（组装缓冲同面）

// 头段（magic/schemaVersion/tickFrequency/会话元数据——详设 §7；零填充 POD 直写）。
struct BinaryV1Header {
    core::u32 magic;
    core::u16 schemaId;
    core::u16 schemaVersion;
    core::u64 tickFrequency;
    core::u32 frameRecordCapacity;
    core::u32 zoneTableCapacity;
    core::u32 threadSlotCapacity;
    core::u32 historyFrames;
    core::u32 registryCount;
    core::u32 frameCount;
    core::u32 summaryCount;
    core::u32 flags;
};

// 逐帧记录段记录（trivially copyable POD 记录流 + 帧界标记——详设 §7；PF-C 原始
// tick 记录不进快照，v1 逐帧记录 = FrameStats 帧统计流）。
struct FrameRecord {
    core::u64 marker;
    FrameStats stats;
};

// 统计摘要段聚合条目（登记序，解析侧据此还原树——详设 §7；字段序排布零填充）。
struct SummaryEntry {
    core::u64 counterTotal;
    f64 totalMs;
    core::u32 zoneId;
    core::u32 callCount;
};

static_assert(sizeof(FrameStats) == 32 && std::is_trivially_copyable_v<FrameStats>,
              "MEM-R08: FrameStats 必须零填充 trivially copyable");
static_assert(sizeof(BinaryV1Header) == 48, "BinaryV1 头段必须零填充（POD 流直写）");
static_assert(sizeof(FrameRecord) == 40, "BinaryV1 逐帧记录必须零填充（POD 流直写）");
static_assert(sizeof(SummaryEntry) == 24, "BinaryV1 摘要条目必须零填充（POD 流直写）");

// ---- 预分配面（静态存储，零运行期堆分配；记账 Tag=Profiler——PF-ARB-1 方案 A）--
alignas(8) core::u8 g_assembleBuffer[kAssembleBufferBytes];
char g_textBuffer[kTextBufferBytes];
char g_pathSlots[kPathSlotCount][kPathBytes];

// ---- 叶内状态（单飞行链；pending/inFlight 为唯一跨线程面，余者仅 [Profiler]
// ---- 组装/收口面触碰，或 [Game] 装配期写定后只读）----------------------------
std::atomic<bool> g_inFlight{false};        // 单飞行标志（触发起至终态释放——详设 §3 生命周期）
std::atomic<bool> g_pending{false};         // [Game] ExportProfile 登记 → [Profiler] 组装段消费
std::atomic<bool> g_shutdownSettled{false}; // 关停收口启动后拒收新外部请求（详设 §4.4）
std::atomic<bool> g_internalShutdownSubmit{false}; // 关停段兜底排空的内部投递放行标志
                                                   //（详设 §4.4：settled 拒收面 = ExportProfile
                                                   // 外部新登记；ExecForShutdown 循环内投递必须
                                                   // 放行——执行体存在意义，作用域内单飞行单写者）
std::atomic<core::EventId> g_exportFinishedEvent{core::kInvalidEventId}; // PF-E 装配期注入
std::atomic<core::u32> g_requestCursor{0};  // 路径槽位环形游标（终态事件 payload 生命周期隔离）
std::atomic<core::u32> g_activeSlot{0};     // 当前请求路径槽位（release/acquire 于 pending 配对可见）
std::atomic<core::u32> g_sessionCaps[4] = {0, 0, 0, 0}; // 会话元数据（装配期写，采样期只读）
ProfileExportFinished g_finishedSlots[kPathSlotCount];  // 终态事件 payload 静态槽承载（与路径槽
                                                        // 同槽索引环形——事件总线非主线程 Publish
                                                        // 仅入队值拷贝 Event 结构，span 指针原样
                                                        // 保留延迟派发；栈上局部对象 = 派发期悬垂，
                                                        // 静态槽生命周期 = 进程驻留 ≥ 任意派发时点）
AssembledPayload g_assembled{};             // 已组装待投递（组装段产出至通道投递完成）
ReceiptHandle g_outstanding{};              // 已接单回执（投递发起至回执到达）
bool g_hasReceipt = false;

// ---- 序列化写原语（越界 → 整体失败，不留半段产物——详设 §5 无半写残留口径）----
struct ByteWriter {
    core::u8* base;
    size_t cap;
    size_t pos = 0;
    bool ok = true;

    bool Append(const void* data, size_t n) {
        if (!ok || pos + n > cap) {
            ok = false;
            return false;
        }
        std::memcpy(base + pos, data, n);
        pos += n;
        return true;
    }
    template <typename T>
    bool AppendPod(const T& v) {
        static_assert(std::is_trivially_copyable_v<T>, "MEM-R08: 序列化类型必须 trivially copyable");
        return Append(&v, sizeof(T));
    }
};

// 文本摘要写原语（越界 → 整体失败降级；std::format_to_n 返回未截断总长，据此判定）。
struct TextWriter {
    char* base;
    size_t cap;
    size_t pos = 0;
    bool ok = true;

    template <typename... Args>
    void AppendFmt(std::format_string<Args...> fmt, Args&&... args) {
        if (!ok || pos + 1 >= cap) {
            ok = false;
            return;
        }
        const auto r = std::format_to_n(base + pos, cap - pos - 1, fmt, std::forward<Args>(args)...);
        if (static_cast<size_t>(r.size) >= cap - pos - 1) {
            ok = false;
            return;
        }
        pos += static_cast<size_t>(r.size);
    }
};

std::string_view LookupName(const RegistryView& registry, ZoneId id) {
    for (const RegistryEntry& e : registry.entries) {
        if (e.id == id) {
            return e.name;
        }
    }
    return {};
}

// 终态事件单向发布（API-R04 显式终态；DEP-R09 单向发布；payload 与路径同槽索引
// 环形隔离——发布入队至 S0 派发消费期不被后续导出覆盖；队列满载丢弃场景槽复用
// 安全，丢弃 = 无派发）。
void PublishFinished(bool ok, core::ErrorCode code, core::u32 slot) {
    const core::EventId id = g_exportFinishedEvent.load(std::memory_order_acquire);
    if (id == core::kInvalidEventId) {
        core::Log(core::LogLevel::Error, "profiler.export",
                  "ProfileExportFinished 事件未注册（PF-E 装配期未注入）——终态事件丢弃 ok={} code={:#x}",
                  ok, code);
        return;
    }
    static_assert(std::is_trivially_copyable_v<ProfileExportFinished>, "事件载荷须 trivially copyable");
    g_finishedSlots[slot] = ProfileExportFinished{ok, std::string_view{g_pathSlots[slot], std::strlen(g_pathSlots[slot])}, code};
    core::Publish(core::Event{id, kExportFinishedTypeTag,
                              std::span<const core::u8>{reinterpret_cast<const core::u8*>(&g_finishedSlots[slot]),
                                                        sizeof(ProfileExportFinished)}});
}

// 单飞行周期终点收口（回执即终态用毕失效；in_flight release 清位——下一触发 CAS 可见）。
void ResetChain() noexcept {
    g_assembled = AssembledPayload{};
    g_hasReceipt = false;
    g_outstanding = ReceiptHandle{};
    g_inFlight.store(false, std::memory_order_release);
}

} // namespace

// ── 触发面 [Game]（单飞行约束自此生效；并发 → 0x0010_0004；关断态 → 0x0010_0002）─
core::Result<void> ExportProfile(std::string_view path, ExportFormat format) {
    if (g_shutdownSettled.load(std::memory_order_acquire)) {
        return core::MakeErr<void>(kProfilerErrorNotEnabled, "ExportProfile 于关停收口后请求（拒收新外部请求）");
    }
    if (!GateEnabledRead()) { // 单门控点（详设 §1.5 硬红线②——关断态请求直接拒绝）
        return core::MakeErr<void>(kProfilerErrorNotEnabled, "ExportProfile 于关断态请求（可 SetEnabled(true) 后重试）");
    }
    if (path.empty() || path.size() >= kPathBytes) {
        return core::MakeErr<void>(kProfilerErrorExportFailed, "ExportProfile 路径非法或超长");
    }
    bool expected = false;
    if (!g_inFlight.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return core::MakeErr<void>(kProfilerErrorExportInProgress, "并发导出冲突（单飞行全链约束，不排队）");
    }
    // 请求登记：路径拷入环形槽位（[Game]→[Profiler] 移交；pending release 发布）。
    const core::u32 slot = g_requestCursor.fetch_add(1, std::memory_order_relaxed) % kPathSlotCount;
    std::memcpy(g_pathSlots[slot], path.data(), path.size());
    g_pathSlots[slot][path.size()] = '\0';
    g_activeSlot.store(slot, std::memory_order_relaxed);
    (void)format; // v1 仅 BinaryV1（ExportFormat v1-evolving 单值——schemaId 0x0005 承接）
    g_pending.store(true, std::memory_order_release);
    return core::MakeOk();
}

// ── 组装段 [Profiler]（PFF-T2=A 单次持权一次组装；零落盘）──────────────────────
AssembledPayload ExportAssemble() {
    AssembledPayload out{};
    if (!g_pending.exchange(false, std::memory_order_acq_rel)) {
        return out; // 无待决请求 → 空载荷（空转非错误，调用方跳过投递段）
    }
    const core::u32 slot = g_activeSlot.load(std::memory_order_relaxed);
    SnapshotHandle h = SnapshotAcquire(); // 引用计数持权（持有期内绝对有效）
    const RegistryView registry = RegistrySnapshot();
    const std::span<const FrameStats> history =
        HistoryWindow(g_sessionCaps[3].load(std::memory_order_relaxed));
    const ZoneReportView tree = SnapshotZoneTree(h);

    ByteWriter w{g_assembleBuffer, kAssembleBufferBytes};
    BinaryV1Header hdr{};
    hdr.magic = kBinaryV1Magic;
    hdr.schemaId = kBinaryV1SchemaId;
    hdr.schemaVersion = kBinaryV1SchemaVersion;
    hdr.tickFrequency = kTickFrequencyHz;
    hdr.frameRecordCapacity = g_sessionCaps[0].load(std::memory_order_relaxed);
    hdr.zoneTableCapacity = g_sessionCaps[1].load(std::memory_order_relaxed);
    hdr.threadSlotCapacity = g_sessionCaps[2].load(std::memory_order_relaxed);
    hdr.historyFrames = g_sessionCaps[3].load(std::memory_order_relaxed);
    hdr.registryCount = static_cast<core::u32>(registry.entries.size());
    hdr.frameCount = static_cast<core::u32>(history.size());
    hdr.summaryCount = static_cast<core::u32>(tree.entries.size());
    hdr.flags = 0;
    w.AppendPod(hdr);
    for (const RegistryEntry& e : registry.entries) { // 注册表段：登记序稳定（解析侧还原树）
        const core::u32 nameLen = static_cast<core::u32>(e.name.size());
        w.AppendPod(e.id);
        w.AppendPod(nameLen);
        w.Append(e.name.data(), e.name.size());
    }
    for (const FrameStats& fs : history) { // 逐帧记录段：POD 记录流直写（MEM-R08 热点）
        w.AppendPod(FrameRecord{kFrameRecordMarker, fs});
    }
    w.AppendPod(SnapshotFrameStats(h)); // 统计摘要段：front 帧统计 + 聚合树（登记序）
    for (const ZoneReportEntry& e : tree.entries) {
        w.AppendPod(SummaryEntry{e.counterTotal, e.totalMs, e.zoneId, e.callCount});
    }
    SnapshotRelease(h); // 持权窗口结束即释放（禁止持有引用跨出组装期——详设 §3）
    if (!w.ok) { // ① 组装段失败 → 0x0010_0001 + 终态事件 ok=false，可重试
        core::Log(core::LogLevel::Error, "profiler.export", "组装缓冲溢出（导出数据超预分配容量）");
        PublishFinished(false, kProfilerErrorExportFailed, slot);
        ResetChain();
        return out;
    }
    out.bytes = std::span<const core::u8>{g_assembleBuffer, w.pos};
    out.ok = true;
    g_assembled = out;
    return out;
}

// ── 投递落盘段 [Profiler]（唯一 Core §2.9 接缝；零 FileSystem/WriteFileBlocking）─
ReceiptHandle ExportSubmitToChannel(AssembledPayload payload, std::string_view path) {
    const ReceiptHandle invalid{};
    const core::u32 slot = g_activeSlot.load(std::memory_order_relaxed);
    if ((g_shutdownSettled.load(std::memory_order_acquire) &&
         !g_internalShutdownSubmit.load(std::memory_order_acquire)) ||
        !payload.ok || payload.bytes.empty() || path.empty()) {
        PublishFinished(false, kProfilerErrorExportFailed, slot); // 投递段非法进入 → 终态失败收口
        ResetChain();
        return invalid;
    }
    const core::Result<core::IoSubmitToken> sub = core::IoSubmitWrite(path, payload.bytes); // ② 投递发起（O(1)）
    if (sub.IsErr()) { // 投递发起失败（队列满载等）→ 0x0010_0001 + 终态事件 ok=false
        core::Log(core::LogLevel::Error, "profiler.export", "IO 投递通道拒绝（code={:#x}）", sub.error);
        PublishFinished(false, kProfilerErrorExportFailed, slot);
        ResetChain();
        return invalid;
    }
    g_outstanding = sub.value;
    g_hasReceipt = true;
    return sub.value;
}

// ── 回执消费面 [Profiler]（Pending → 非终态保持；终态 → 事件发布 + 清位）────────
void ExportFinalize(ReceiptHandle receipt) {
    const core::ErrorCode st = core::IoSubmitPoll(receipt);
    if (st == kIoSubmitPending) {
        return; // Pending（含取消请求已发出未停止——PF-F 4A 回执契约）不计为完成
    }
    const core::u32 slot = g_activeSlot.load(std::memory_order_relaxed);
    if (st == core::kErrorOk) {
        PublishFinished(true, core::kErrorOk, slot); // ② 投递回执成功 → ok=true 终态
    } else { // 回执失败（路径无效/磁盘满）→ 0x0010_0001 + ok=false（通道侧原子写语义承接）
        core::Log(core::LogLevel::Error, "profiler.export", "投递回执失败（channel code={:#x}）", st);
        PublishFinished(false, kProfilerErrorExportFailed, slot);
    }
    ResetChain();
}

// ── 关停期最终导出执行体 [Profiler]（4A 收口；THR-R08 有界——共享关停截止时间）──
ExportShutdownOutcome ExportExecuteForShutdown(MonotonicDeadline deadline) {
    g_shutdownSettled.store(true, std::memory_order_release); // 拒收新外部请求（详设 §4.4）
    bool anyFailure = false;
    for (;;) {
        if (g_pending.load(std::memory_order_acquire)) {
            if (!ExportAssemble().ok) { // 在飞组装段收口（失败已发终态事件并清位）
                anyFailure = true;
            }
        } else if (g_assembled.ok && !g_hasReceipt) {
            const core::u32 slot = g_activeSlot.load(std::memory_order_relaxed);
            g_internalShutdownSubmit.store(true, std::memory_order_relaxed); // 兜底排空放行（详设 §4.4）
            const ReceiptHandle r =
                ExportSubmitToChannel(g_assembled, std::string_view{g_pathSlots[slot]});
            g_internalShutdownSubmit.store(false, std::memory_order_relaxed);
            if (!r.IsValid()) { // 内部投递发起失败（终态事件已由本叶发布）——FailedSettled 对账
                anyFailure = true;
            }
        } else if (g_hasReceipt) {
            const core::ErrorCode st = core::IoSubmitPoll(g_outstanding);
            if (st == kIoSubmitPending) {
                if (core::NowSeconds() >= deadline.seconds) {
                    return ExportShutdownOutcome::Unconfirmed; // Pending 回执不计为完成
                }
                continue; // 有界轮询（THR-R08：截止时间兜底，无无限等待）
            }
            ExportFinalize(g_outstanding);
            if (st != core::kErrorOk) {
                anyFailure = true;
            }
        } else {
            // 确认组装已退出且全部已接单 IO 票据终态 → 已确认收口（单飞行标志清位兜底）
            ResetChain();
            return anyFailure ? ExportShutdownOutcome::FailedSettled : ExportShutdownOutcome::Completed;
        }
        if (core::NowSeconds() >= deadline.seconds) {
            return ExportShutdownOutcome::Unconfirmed; // 截止未确认收口（App §4.5 终止进程）
        }
    }
}

// ── 文本摘要 [Profiler]（internal 诊断产物；空态渲染合法）──────────────────────
TextSummary TextSummaryRender(SummaryKind kind) {
    TextSummary out{};
    SnapshotHandle h = SnapshotAcquire();
    const RegistryView registry = RegistrySnapshot();
    const ZoneReportView tree = SnapshotZoneTree(h);
    const FrameStats front = SnapshotFrameStats(h);
    TextWriter w{g_textBuffer, kTextBufferBytes};
    if (kind == SummaryKind::Csv) {
        w.AppendFmt("zoneId,name,totalMs,callCount,counterTotal\n");
    } else {
        w.AppendFmt("[export] frame={} frameMs={:.3f} records={} dropped={} zones={}\n",
                    front.frameIndex, front.frameMs, front.zoneRecordCount, front.droppedSamples,
                    static_cast<unsigned long long>(tree.entries.size()));
    }
    for (const ZoneReportEntry& e : tree.entries) {
        const std::string_view name = LookupName(registry, e.zoneId);
        if (kind == SummaryKind::Csv) {
            w.AppendFmt("{},{},{:.6f},{},{}\n", e.zoneId, name, e.totalMs, e.callCount,
                        static_cast<unsigned long long>(e.counterTotal));
        } else {
            w.AppendFmt("  [{}] {} totalMs={:.3f} calls={} counter={}\n", e.zoneId, name, e.totalMs,
                        e.callCount, static_cast<unsigned long long>(e.counterTotal));
        }
    }
    SnapshotRelease(h);
    if (!w.ok) { // 诊断产物截断降级（非兼容承诺接口，不触导出失败路径）
        core::Log(core::LogLevel::Error, "profiler.export", "文本摘要缓冲溢出（诊断产物降级为空）");
        return out;
    }
    out.text = std::string_view{g_textBuffer, w.pos};
    out.ok = true;
    return out;
}

// ---- internal（PF-E 装配期注入接缝；PF-A detail::BindZoneRegisterBody 同构先例）─
namespace detail {

void BindExportFinishedEvent(core::EventId id) noexcept {
    g_exportFinishedEvent.store(id, std::memory_order_release); // 幂等覆盖
}

void BindExportSessionInfo(core::u32 frameRecordCapacity, core::u32 zoneTableCapacity,
                           core::u32 threadSlotCapacity, core::u32 historyFrames) noexcept {
    g_sessionCaps[0].store(frameRecordCapacity, std::memory_order_relaxed); // 装配期写、采样期只读
    g_sessionCaps[1].store(zoneTableCapacity, std::memory_order_relaxed);
    g_sessionCaps[2].store(threadSlotCapacity, std::memory_order_relaxed);
    g_sessionCaps[3].store(historyFrames, std::memory_order_relaxed);
}

} // namespace detail

} // namespace engine::profiler
