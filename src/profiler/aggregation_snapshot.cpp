// =============================================================================
// Profiler/PF-C 实现：聚合与快照（aggregation_snapshot）
// 唯一真值：docs/profiler/aggregation_snapshot_detailed_design.md（v1.0 冻结）。
// 产物布局：include/profiler/aggregation_snapshot.hpp（契约头）+ 本实现单元。
// 双缓冲唯一写者接缝 = g_frontPacked（[Profiler] 采样线程单飞行写 / [Any] 读，
// THR-R03 双缓冲交换合法通道）；快照槽池引用计数制（R2 P2-3）；PFC-T1=A
// （登记序数组归并）/ PFC-T2=A（固定预分配，耗尽降级复用）/ PFC-T3=A（交换点
// 代际戳 + DEBUG 断言）。稳态零堆分配（MEM-R05）：全部内存在 AggPrealloc 一次
// 成型（Tag=Profiler，PF-ARB-1 方案 A）；块生命周期 = 进程期，随模块整体释放
// （PF-E 编排，详设 §4；本叶无 Shutdown 契约 API）。
// =============================================================================
#include "profiler/aggregation_snapshot.hpp"

#include "core/containers.hpp"
#include "core/memory.hpp"
#include "core/platform.hpp"
#include "profiler/collection.hpp"

#include <cstring>
#include <memory>
#include <new>
#include <optional>
#include <span>

namespace engine::profiler {
namespace {

constexpr core::u32 kZoneNameMax = 64;          // Zone 名存储上限（截断 + DEBUG 断言）
constexpr core::u32 kAggFrameRecordCap = 4096;  // 聚合记录容量硬顶（ProfilerConfig v1 默认值）
constexpr core::u32 kAggThreadSlotScan = 32;    // 排空扫描默认硬顶（运行时以 PF-B CollectSlotCapacity 为准）
constexpr core::u32 kRcSentinel = 0xFFFF'FFFFu; // 槽池驻留标记（引用计数状态字）
constexpr core::u32 kMinAlign = 16;             // MemAlloc 契约对齐下限（陷阱④：16 非 8）

// 快照槽布局：头部 + 后随聚合条目区（entriesOff 对齐起）；槽池化预分配，
// 引用计数归零归还池（稳态零堆分配，MEM-R05）。
struct SlotHeader {
    std::atomic<core::u32> refCount; // 0=front 零读者 / kRcSentinel=池驻留 / >0=读者数
    core::u32 nextFree = kInvalidSnapshotSlot;
    core::u32 frameIndex = 0;
    core::u32 entryCount = 0;
    FrameStats stats{};
};

struct RegistrySlot {
    ZoneId id = kInvalidZoneId;
    core::u32 nameLen = 0;
    char name[kZoneNameMax] = {};
};

// 聚合累积器（[Profiler] 交换点私有；快照构建时归零——降级帧保留累积守恒）
struct AggAccum {
    core::u64 totalNs = 0;
    core::u64 callCount = 0;
};

constexpr core::u64 AlignUp(core::u64 v, core::u64 a) noexcept { return (v + a - 1) / a * a; }

// ---- 模块态（AggPrealloc 一次成型；除注记外仅 [Profiler] 交换点单飞行写）------
std::atomic<core::u64> g_frontPacked{0}; // 高32=交换代际（自1递增）低32=槽位；0=未发布
core::u64 g_swapSeq = 0;                 // 交换点序号（含降级帧；HistoryWindow 代际戳基准）
core::u8* g_slotBase = nullptr;
core::u64 g_slotStride = 0;
core::u32 g_slotCount = 0;
core::u32 g_entryCap = 0;
core::u32 g_freeHead = kInvalidSnapshotSlot; // 槽池空闲链（唯一写者 = 交换点单飞行/预分配）

RegistrySlot* g_registry = nullptr;
core::u32 g_registryCap = 0;
core::u32 g_registryUsed = 0;                // [Game] 注册窗口写（启动期只增）
RegistryEntry* g_registryView = nullptr;

FrameStats* g_history = nullptr;
core::u32 g_historyCap = 0;
core::u32 g_historyUsed = 0;

std::atomic<core::u64>* g_counters = nullptr; // [Any] 原子读 / [Profiler] 交换点 fetch_add
CounterEntry* g_counterScratch = nullptr;
AggAccum* g_accum = nullptr;
BudgetEntry* g_budgetMem = nullptr;     // 预算表内存面（值拷贝写入接口归 PF-D）
core::u32 g_budgetSlots = 0;

core::u64 g_lastSwapTick = 0;
core::u64 g_anomalyDropped = 0;  // CpuTick 回退记录（聚合侧二次校验丢弃 + 计数）
core::u64 g_unknownZone = 0;     // 未登记 id 打点（静默跳过 + 计数）
core::u64 g_stormTruncated = 0;  // 记录风暴容量硬顶截断计数
core::u32 g_swapDegrade = 0;     // 槽池耗尽降级（不阻塞采样线程）计数

#ifndef NDEBUG
core::u32 g_histStampGen = 0;    // HistoryWindow 代际戳（PFC-T3 方案 A，降级 Warn 口径）
bool g_histStampSet = false;
#endif

SlotHeader* SlotHdr(core::u32 i) noexcept {
    return std::launder(reinterpret_cast<SlotHeader*>(g_slotBase + i * g_slotStride));
}

ZoneReportEntry* SlotEntries(core::u32 i) noexcept {
    constexpr core::u64 kEntriesOff = AlignUp(sizeof(SlotHeader), alignof(ZoneReportEntry));
    return std::launder(
        reinterpret_cast<ZoneReportEntry*>(g_slotBase + i * g_slotStride + kEntriesOff));
}

// 槽池归还（调用面 = 交换点单飞行与 AggPrealloc，非并发链操作）
void PoolLink(core::u32 i) noexcept {
    SlotHeader* h = SlotHdr(i);
    h->refCount.store(kRcSentinel, std::memory_order_release);
    h->nextFree = g_freeHead;
    g_freeHead = i;
}

// 槽池取出：CAS(SENTINEL→0) 兜底幻影读者瞬持（失效 front 重试路径），跳过不摘链
core::u32 PoolPop() noexcept {
    core::u32 prev = kInvalidSnapshotSlot;
    core::u32 cur = g_freeHead;
    while (cur != kInvalidSnapshotSlot) {
        SlotHeader* h = SlotHdr(cur);
        core::u32 expected = kRcSentinel;
        if (h->refCount.compare_exchange_strong(expected, 0, std::memory_order_acq_rel,
                                                std::memory_order_acquire)) {
            const core::u32 next = h->nextFree;
            if (prev == kInvalidSnapshotSlot) {
                g_freeHead = next;
            } else {
                SlotHdr(prev)->nextFree = next;
            }
            return cur;
        }
        prev = cur;
        cur = h->nextFree;
    }
    return kInvalidSnapshotSlot;
}

// 交换点全槽扫描兜底归还（读者释放迟到的零引用槽；O(槽池) 恒定；front 槽跳过）
void SwapReclaimPool(core::u32 frontSlot) noexcept {
    for (core::u32 i = 0; i < g_slotCount; ++i) {
        if (i == frontSlot) {
            continue;
        }
        SlotHeader* h = SlotHdr(i);
        core::u32 expected = 0;
        if (h->refCount.compare_exchange_strong(expected, kRcSentinel,
                                                std::memory_order_acq_rel,
                                                std::memory_order_acquire)) {
            h->nextFree = g_freeHead;
            g_freeHead = i;
        }
    }
}

// PF-A RegisterZone 转发接缝登记体（detail::BindZoneRegisterBody 契约签名）；
// 此处 ZoneRegisterBody 经外层 engine::profiler 作用域解析至契约头声明
// （外部链接，定义与本文件末段/hpp 一致——禁在匿名命名空间内重复声明，
// 否则形成两个不同符号、本调用绑定无定义的 internal 版本，链接期必炸）。
core::ErrorCode ZoneRegisterTrampoline(std::string_view name, ZoneId& out) noexcept {
    const core::Result<ZoneId> r = ZoneRegisterBody(name);
    if (r.IsOk()) {
        out = r.value;
        return core::kErrorOk;
    }
    return r.error;
}

// 预分配回滚（OOM 路径；块内对象均平凡可析，整块 MemFree 即可）
void AggTeardown() noexcept {
    core::MemFree(g_slotBase);
    core::MemFree(g_registry);
    core::MemFree(g_registryView);
    core::MemFree(g_history);
    core::MemFree(g_counters);
    core::MemFree(g_counterScratch);
    core::MemFree(g_accum);
    core::MemFree(g_budgetMem);
    g_slotBase = nullptr;
    g_registry = nullptr;
    g_registryView = nullptr;
    g_history = nullptr;
    g_counters = nullptr;
    g_counterScratch = nullptr;
    g_accum = nullptr;
    g_budgetMem = nullptr;
    g_slotCount = 0;
    g_entryCap = 0;
    g_registryCap = 0;
    g_historyCap = 0;
    g_budgetSlots = 0;
    g_freeHead = kInvalidSnapshotSlot;
    g_frontPacked.store(0, std::memory_order_relaxed);
}

} // namespace

// ---- 预分配与自检（PF-E 编排调用，[Game]）--------------------------------------

[[nodiscard]] core::Result<void> AggPrealloc(core::u32 zoneTableCapacity, core::u32 snapshotPoolSlots,
                                             core::u32 historyFrames, core::u32 budgetSlots) {
    if (g_slotBase != nullptr) { // 幂等 no-op（重复 Init 拒绝口径，Warn 不致命）
        core::Log(core::LogLevel::Warn, "profiler.agg",
                  "AggPrealloc 重复调用（已初始化），忽略");
        return core::MakeOk();
    }
    // PF-C→PF-A 集成接缝唯一写点：登记体注入（幂等覆盖，详设 §2.3）
    detail::BindZoneRegisterBody(&ZoneRegisterTrampoline);

    g_entryCap = zoneTableCapacity;
    g_registryCap = zoneTableCapacity;
    g_historyCap = historyFrames;
    g_budgetSlots = budgetSlots;
    constexpr core::u64 kEntriesOff = AlignUp(sizeof(SlotHeader), alignof(ZoneReportEntry));
    g_slotStride = kEntriesOff +
                   AlignUp(core::u64{zoneTableCapacity} * sizeof(ZoneReportEntry), kMinAlign);
    g_slotCount = snapshotPoolSlots;

    const auto TryAlloc = [tag = core::MemTag::Profiler](core::u64 bytes) noexcept {
        return bytes == 0 ? nullptr
                          : core::MemAlloc(bytes, kMinAlign, tag); // Tag 记账无旁路
    };
    g_slotBase = static_cast<core::u8*>(TryAlloc(g_slotStride * g_slotCount));
    g_registry = static_cast<RegistrySlot*>(TryAlloc(core::u64{g_registryCap} * sizeof(RegistrySlot)));
    g_registryView = static_cast<RegistryEntry*>(TryAlloc(core::u64{g_registryCap} * sizeof(RegistryEntry)));
    g_history = static_cast<FrameStats*>(TryAlloc(core::u64{g_historyCap} * sizeof(FrameStats)));
    g_counters = static_cast<std::atomic<core::u64>*>(TryAlloc(core::u64{g_registryCap} * sizeof(std::atomic<core::u64>)));
    g_counterScratch = static_cast<CounterEntry*>(TryAlloc(core::u64{g_registryCap} * sizeof(CounterEntry)));
    g_accum = static_cast<AggAccum*>(TryAlloc(core::u64{g_registryCap} * sizeof(AggAccum)));
    g_budgetMem = static_cast<BudgetEntry*>(TryAlloc(core::u64{g_budgetSlots} * sizeof(BudgetEntry)));
    if ((g_slotCount != 0 && g_slotBase == nullptr) ||
        (g_registryCap != 0 && (g_registry == nullptr || g_registryView == nullptr ||
                                g_counters == nullptr || g_counterScratch == nullptr ||
                                g_accum == nullptr)) ||
        (g_historyCap != 0 && g_history == nullptr) ||
        (g_budgetSlots != 0 && g_budgetMem == nullptr)) {
        AggTeardown();
        return core::MakeErr<void>(core::kErrorCoreOutOfMemory,
                                   "AggPrealloc 预分配 OOM（Core 通用段，Init 失败）");
    }
    for (core::u32 i = 0; i < g_registryCap; ++i) { // 计数器原子表 value-init（零）
        std::construct_at(g_counters + i);
    }
    for (core::u32 i = 0; i < g_slotCount; ++i) { // 快照槽成型并入池（rc=SENTINEL）
        std::construct_at(SlotHdr(i));
        PoolLink(i);
    }
    return core::MakeOk();
}

[[nodiscard]] AggResidueReport AggResidueStats() {
    AggResidueReport r{};
    r.registryUsed = g_registryUsed;
    r.historyUsed = g_historyUsed;
    if (g_slotBase != nullptr) {
        for (core::u32 i = 0; i < g_slotCount; ++i) {
            const core::u32 rc = SlotHdr(i)->refCount.load(std::memory_order_acquire);
            if (rc != 0 && rc != kRcSentinel) {
                ++r.snapshotPoolLeak; // 读者持有残留（PF-E 判定 Error，详设 §4.4）
            }
        }
    }
    return r;
}

// ---- Zone 注册表（[Game] 注册窗口；经 PF-A 接缝转发）---------------------------

[[nodiscard]] core::Result<ZoneId> ZoneRegisterBody(std::string_view name) {
    if (g_registry == nullptr || g_registryCap == 0) {
        KASSERT(false, "ZoneRegisterBody 于 AggPrealloc 之前调用（PF-E Init 编排违约）");
        return core::MakeErr<ZoneId>(kProfilerErrorZoneTableFull, "注册表未初始化");
    }
    if (g_registryUsed >= g_registryCap) { // 表满 → 0x0010_0003（PF-A 映射面）
        return core::MakeErr<ZoneId>(kProfilerErrorZoneTableFull, "Zone 注册表满");
    }
    RegistrySlot& s = g_registry[g_registryUsed];
    s.id = static_cast<ZoneId>(g_registryUsed + 1); // ZoneId 稳定枚举值语义；0=无效
    s.nameLen = static_cast<core::u32>(name.size() < kZoneNameMax ? name.size() : kZoneNameMax - 1);
    if (s.nameLen != 0) {
        std::memcpy(s.name, name.data(), s.nameLen); // 拷贝入稳定存储（进程期不回收）
    }
    s.name[s.nameLen] = '\0';
#ifndef NDEBUG
    KASSERT(name.size() < kZoneNameMax, "Zone 名超长截断（kZoneNameMax=64）");
#endif
    ++g_registryUsed;
    return core::MakeOk(s.id);
}

[[nodiscard]] RegistryView RegistrySnapshot() {
    if (g_registryView == nullptr) {
        return RegistryView{};
    }
    for (core::u32 i = 0; i < g_registryUsed; ++i) {
        const RegistrySlot& s = g_registry[i];
        g_registryView[i] = RegistryEntry{s.id, std::string_view(s.name, s.nameLen)};
    }
    return RegistryView{std::span<const RegistryEntry>(g_registryView, g_registryUsed)};
}

// ---- 交换点执行序列（[Profiler] 采样线程单飞行——全模块唯一 front 写者）----------

core::u32 SwapPointExecute(core::u32 frameIndex) {
    if (g_slotBase == nullptr) { // 未预分配：空转（DEBUG 断言编排违约）
        KASSERT(false, "SwapPointExecute 于 AggPrealloc 之前调用（PF-E 编排违约）");
        return 0;
    }
    const core::u64 t0 = core::CpuTick();
    core::u32 drained = 0;
    core::u32 threadUsed = 0;
    core::u32 aggregated = 0;
    core::u64 droppedSum = 0;

    // 1) 计数器表读侧排空（读后清零 exchange 语义——PF-B 契约），增量并入当前值表
    if (g_counterScratch != nullptr && g_registryCap != 0) {
        const core::u32 n =
            CounterTableDrain(std::span<CounterEntry>(g_counterScratch, g_registryCap));
        for (core::u32 k = 0; k < n; ++k) {
            const CounterEntry& e = g_counterScratch[k];
            if (e.id >= 1 && e.id <= g_registryCap) {
                g_counters[e.id - 1].fetch_add(e.value, std::memory_order_relaxed);
            }
        }
    }

    // 2) 逐槽排空（O(本帧记录数)，容量硬顶）+ Zone 聚合（登记序归并 + 异常二次校验）
    // 扫描上界 = 运行时实际槽容量（PF-B CollectSlotCapacity 只增通道，返修单 #1），
    // 以 kAggThreadSlotScan 为硬顶；capacity=0（未预分配）→ 循环零迭代提前空转。
    const core::u32 slotCap = kAggThreadSlotScan < CollectSlotCapacity()
                                  ? kAggThreadSlotScan
                                  : CollectSlotCapacity();
    for (core::u32 slot = 0; slot < slotCap; ++slot) {
        DrainView view = SlotDrainOpen(slot);
        if (!view.open) {
            continue; // 未注册/无消费视图槽
        }
        bool hadRecord = false;
        for (;;) {
            std::optional<Record> rec = SlotDrainPop(view);
            if (!rec.has_value()) {
                break;
            }
            ++drained;
            hadRecord = true;
            if (rec->endTick < rec->startTick) { // CpuTick 回退：聚合侧二次校验丢弃
                ++g_anomalyDropped;
                continue;
            }
            if (rec->zoneId == kInvalidZoneId || rec->zoneId > g_registryUsed) {
                ++g_unknownZone; // 未登记 id：静默跳过 + 计数
                continue;
            }
            if (aggregated >= kAggFrameRecordCap) { // 记录风暴容量硬顶截断
                ++g_stormTruncated;
                continue;
            }
            AggAccum& a = g_accum[rec->zoneId - 1];
            a.totalNs += rec->endTick - rec->startTick;
            ++a.callCount;
            ++aggregated;
        }
        droppedSum += DroppedSamplesRead(slot); // 单调计数（单一真值源，PF-B 供数）
        if (hadRecord) {
            ++threadUsed;
        }
        SlotDrainClose(view);
    }

    FrameStats fs{};
    fs.frameIndex = frameIndex;
    fs.frameMs = g_lastSwapTick != 0
                     ? core::CpuTickToSeconds(t0 - g_lastSwapTick) * 1000.0 // 交换点间隔
                     : 0.0;
    fs.zoneRecordCount = drained;
    fs.droppedSamples = droppedSum >= 0xFFFF'FFFFull ? 0xFFFF'FFFFu : static_cast<core::u32>(droppedSum);
    fs.threadSlotUsed = threadUsed;
    fs.zoneRegistered = g_registryUsed;

    // 3) 新快照构建（只存聚合值——原始 tick 记录不进快照）→ 原子交换 front 指针
    const core::u32 newSlot = PoolPop();
#ifndef NDEBUG
    const core::u32 retiredGen = static_cast<core::u32>(g_swapSeq); // DEBUG 代际戳基准
#endif
    if (newSlot != kInvalidSnapshotSlot) {
        SlotHeader* h = SlotHdr(newSlot);
        h->frameIndex = frameIndex;
        h->entryCount = g_registryUsed;
        h->stats = fs;
        ZoneReportEntry* es = SlotEntries(newSlot);
        for (core::u32 i = 0; i < g_registryUsed; ++i) {
            es[i].zoneId = static_cast<ZoneId>(i + 1); // 登记序（PFC-T1=A，PF-F 还原树）
            es[i].totalMs = core::CpuTickToSeconds(g_accum[i].totalNs) * 1000.0;
            es[i].callCount = g_accum[i].callCount >= 0xFFFF'FFFEull ? 0xFFFF'FFFEu
                                                                     : static_cast<core::u32>(g_accum[i].callCount);
            es[i].counterTotal = g_counters[i].load(std::memory_order_relaxed);
            g_accum[i] = AggAccum{}; // 归零累积器（降级帧保留累积守恒，见下）
        }
        ++g_swapSeq;
        g_frontPacked.store((core::u64{static_cast<core::u64>(g_swapSeq)} << 32) | newSlot,
                            std::memory_order_release); // 双缓冲唯一写者接缝（release）
    } else {
        ++g_swapSeq;
        ++g_swapDegrade; // 槽池耗尽降级：front 保持，累积器保留（不阻塞采样线程）
        core::Log(core::LogLevel::Warn, "profiler.agg",
                  "SwapPointExecute 快照槽池耗尽，本帧降级（累计 {} 次）", g_swapDegrade);
    }

    // 4) 旧/迟到零引用槽扫描归还（front 槽跳过）→ 帧历史环形推进（淘汰最旧）
    const core::u32 curFront =
        static_cast<core::u32>(g_frontPacked.load(std::memory_order_acquire) & 0xFFFF'FFFFull);
    SwapReclaimPool(curFront);
    if (g_history != nullptr && g_historyCap != 0) { // HistoryWindow 窗口翻转点
        if (g_historyUsed < g_historyCap) {
            g_history[g_historyUsed++] = fs;
        } else {
            std::memmove(g_history, g_history + 1,
                         (core::u64{g_historyCap} - 1) * sizeof(FrameStats));
            g_history[g_historyCap - 1] = fs;
        }
    }
    g_lastSwapTick = t0;
#ifndef NDEBUG
    if (g_histStampSet && g_histStampGen != retiredGen) {
        // PFC-T3 方案 A 违约线索（R2 P2-4 跨帧缓存嫌疑）。裁决注记：详设未覆盖
        // 「读者合法跳帧」退役态——POD span 无退役 API，旧 stamp 无法区分违约持有
        // 与未再查询，DEBUG 崩溃会误伤合法跳帧读者。降级为一次性 Warn + 重置；
        // 强检测语义回归候选登记 guardian 队列（PFC-T3 实现语义仲裁工单）。
        core::Log(core::LogLevel::Warn, "profiler.agg",
                  "HistoryWindow 代际戳跨交换点未刷新（跨帧缓存嫌疑，降级警告）");
        g_histStampSet = false;
    }
#endif
    return drained;
}

// ---- 快照持权读取（引用计数制；[Any]）-------------------------------------------

[[nodiscard]] SnapshotHandle SnapshotAcquire() {
    for (core::u32 attempt = 0; attempt < 64; ++attempt) {
        const core::u64 packed = g_frontPacked.load(std::memory_order_acquire);
        if (packed == 0) {
            return SnapshotHandle{}; // 未发布（未预分配空态）
        }
        const core::u32 slot = static_cast<core::u32>(packed & 0xFFFF'FFFFull);
        SlotHeader* h = SlotHdr(slot);
        const core::u32 rc = h->refCount.fetch_add(1, std::memory_order_acquire);
        if (rc >= kRcSentinel) { // 幻影读者瞬持（池驻留/失效槽）：撤销重试
            h->refCount.fetch_sub(1, std::memory_order_release);
            continue;
        }
        if (g_frontPacked.load(std::memory_order_acquire) != packed) { // 尾窗失效
            h->refCount.fetch_sub(1, std::memory_order_release);
            continue;
        }
        return SnapshotHandle{slot}; // 持有期内绝对有效（引用计数兜底，无尾窗竞态）
    }
    KASSERT(false, "SnapshotAcquire 重试耗尽（持续交换风暴）");
    return SnapshotHandle{};
}

void SnapshotRelease(SnapshotHandle h) {
    if (!h.IsValid() || g_slotBase == nullptr || h.slot >= g_slotCount) {
        KASSERT(false, "SnapshotRelease 非法句柄（slot={}）", h.slot);
        return;
    }
    SlotHeader* hd = SlotHdr(h.slot);
    const core::u32 prev = hd->refCount.fetch_sub(1, std::memory_order_release);
    KASSERT(prev != 0 && prev < kRcSentinel, "SnapshotRelease 重复释放/池驻留槽（slot={}）",
            h.slot);
    // 归零槽由交换点扫描归还池（本叶槽池归还唯一写者 = 交换点单飞行）
}

[[nodiscard]] FrameStats SnapshotFrameStats(SnapshotHandle h) {
    if (!h.IsValid() || g_slotBase == nullptr || h.slot >= g_slotCount) {
        KASSERT(false, "SnapshotFrameStats 非法句柄（slot={}）", h.slot);
        return FrameStats{};
    }
    return SlotHdr(h.slot)->stats;
}

[[nodiscard]] ZoneReportView SnapshotZoneTree(SnapshotHandle h) {
    if (!h.IsValid() || g_slotBase == nullptr || h.slot >= g_slotCount) {
        KASSERT(false, "SnapshotZoneTree 非法句柄（slot={}）", h.slot);
        return ZoneReportView{};
    }
    const SlotHeader* hd = SlotHdr(h.slot);
    return ZoneReportView{std::span<const ZoneReportEntry>(SlotEntries(h.slot), hd->entryCount)};
}

[[nodiscard]] core::u64 SnapshotCounterValue(ZoneId id) {
    if (g_counters == nullptr || id == kInvalidZoneId || id > g_registryCap) {
        return 0; // 未登记 id：静默 0（与 PF-B 跳过语义对齐）
    }
    return g_counters[id - 1].load(std::memory_order_acquire);
}

[[nodiscard]] std::span<const FrameStats> HistoryWindow(core::u32 count) {
    if (g_history == nullptr || g_historyUsed == 0 || count == 0) {
        return {};
    }
    if (count > g_historyUsed) {
        count = g_historyUsed;
    }
#ifndef NDEBUG
    g_histStampGen = static_cast<core::u32>(g_swapSeq); // 代际戳（PFC-T3 方案 A）
    g_histStampSet = true;
#endif
    const core::u32 start = g_historyUsed - count;
    return std::span<const FrameStats>(g_history + start, count);
}

} // namespace engine::profiler
