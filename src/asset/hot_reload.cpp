// =============================================================================
// Asset/hot_reload 叶（AS-8 热重载）实现
// 详设路径：docs/asset/hot_reload_detailed_design.md（冻结落卷 2026-11-29 批次 3）
// 契约锚点：详设 §2.6（变更→重载时序逐字）/§4/§5/§6；宪法 ASSET-R05 · MEM-R06 ·
//           THR-R03；HR-1~HR-5 方案 A（同帧去抖/同帧合并/资产级粒度/复用 evictor
//           钩子面/编译期裁剪+运行时具名拒绝）；集成缝 H-S1~H-S7（见头注）。
// 线程（THR-R01）：OnWatchEvent [Core Watch 回调线程] 仅入队；其余编排 [Game]；
//           MPSC 消费端 [Game] 单消费者（chan DEBUG 线程绑定，Pump/Stop 同面）。
// 内存（MEM-R01/R05）：全量 Tag=Asset；Init 期一次性预分配；每帧 Pump 稳态零堆
//           分配（合并暂存 FrameArena bump 承载，MEM-R02 帧内有效）。
// =============================================================================

#include "asset/hot_reload.hpp"

#include <utility>

namespace engine::asset {

// ---- internal：同帧合并去重集（FrameArena bump 承载，H-S7）------------------------
// 开放寻址 + 线性探测；槽位容量 kHotReloadDedupSlots ≥ 队列容量上界 → 单帧不可能满表。

core::u64 HotReload::DedupHash(Guid guid) noexcept {
    core::u64 h = guid.hi ^ (guid.lo * 0x9E3779B97F4A7C15ull); // 黄金比率混合
    h ^= h >> 29;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 32;
    return h;
}

// 返回 true = 首次插入（需触发）；false = 已存在（同帧同 Guid 合并，HR-2 方案 A）。
bool HotReload::DedupInsert(DedupSlot* table, Guid guid) noexcept {
    KASSERT(!IsNull(guid), "DedupInsert Null Guid（反查后已拒，不可达）");
    constexpr core::u64 kMask = kHotReloadDedupSlots - 1u;
    core::u64 idx = DedupHash(guid) & kMask;
    for (core::u32 probe = 0; probe < kHotReloadDedupSlots; ++probe) {
        DedupSlot& slot = table[idx];
        if (slot.hi == 0 && slot.lo == 0) {
            slot.hi = guid.hi;
            slot.lo = guid.lo;
            return true;
        }
        if (slot.hi == guid.hi && slot.lo == guid.lo) {
            return false;
        }
        idx = (idx + 1u) & kMask;
    }
    return false; // 不可达兜底（容量守恒）：按合并丢弃（不静默由调用方计数）
}

// ---- 生命周期（详设 §4 初始化/关停时序）-------------------------------------------

core::ErrorCode HotReload::Init(const HotReloadConfig& config) {
    KASSERT(!initialized_, "HotReload 重复 Init（装配期一次性，详设 §4）");
    if (initialized_) {
        return kErrorAssetInvalidParam;
    }
    KASSERT(config.registry != nullptr, "HotReload::Init 缺 Registry（AS-2 写/读面必填）");
    if (config.registry == nullptr || config.max_in_flight == 0) {
        core::Log(core::LogLevel::Error, "asset.hot_reload",
                  "Init 参数非法（registry/max_in_flight）——具名失败（API-R04 不静默）");
        return kErrorAssetInvalidParam;
    }
    config_ = config;
    // 槽位池实体化（D-G6 教训：Reserve≠Size——固化 Size 实体数组，槽位指针稳定）
    for (core::u32 i = 0; i < config_.max_in_flight; ++i) {
        if (!in_flight_.Push(InFlightReload{})) {
            core::Log(core::LogLevel::Error, "asset.hot_reload",
                      "Init 在途登记池分配失败（max={}）", config_.max_in_flight);
            in_flight_.Clear();
            return kErrorAssetOutOfMemory;
        }
    }
    for (core::u32 i = config_.max_in_flight; i > 0; --i) {
        in_flight_free_.Push(i - 1u); // 空闲链（栈式弹槽）
    }
    deferred_.Reserve(kHotReloadMaxDeferred); // 排队向量容量预留（增长期分配，§5 非稳态路径）
    // AssetReloaded 事件登记（GA-2 方案 A 同构；RegisterEvent [Game] 装配期一次性）
    reloaded_event_id_ = core::RegisterEvent(kAssetReloadedEventName);
    initialized_ = true;
    return core::kErrorOk;
}

void HotReload::Shutdown() noexcept {
    if (!initialized_) {
        return; // 幂等
    }
    HotReloadStop(); // 订阅拆除 + 队列清空（计数上报）+ 在途登记清除（tokens/deferred 已清）
    reloaded_event_id_ = core::kInvalidEventId;
    frame_publish_count_ = 0;
    config_ = HotReloadConfig{};
    initialized_ = false;
}

HotReload::~HotReload() {
    Shutdown(); // 兜底（幂等，详设 §4 关停行）
}

// ---- 订阅生命周期（HR-5 方案 A 双层；详设 §5 watchRoots 非法行）--------------------

void HotReload::UnwatchAll() noexcept {
    for (core::u64 i = 0; i < watch_tokens_.Size(); ++i) { core::FileSystem::Unwatch(watch_tokens_[i]); } // [Game] 幂等（详设 §3）
    watch_tokens_.Clear();
}

core::ErrorCode HotReload::HotReloadStart(std::span<const std::string_view> watch_roots) {
    if (!initialized_) {
        core::Log(core::LogLevel::Error, "asset.hot_reload", "HotReloadStart 未 Init——具名失败");
        return kErrorAssetInvalidParam;
    }
    if (!kHotReloadCompiledIn) {
        // HR-5 方案 A 第二层：编译期裁剪后运行时具名拒绝兜底（防漏，详设 §5 发布构建行）
        core::Log(core::LogLevel::Error, "asset.hot_reload",
                  "发布构建热重载被编译期裁剪（KESTREL_HOT_RELOAD_DISABLED）——具名 NotSupported 拒绝（HR-5 A）");
        return kErrorHotReloadNotSupported;
    }
    KASSERT(!started_, "HotReloadStart 重复调用（Start 建/Stop 拆，详设 §3 生命周期）");
    if (started_) {
        return kErrorAssetInvalidParam;
    }
    if (watch_roots.empty()) {
        core::Log(core::LogLevel::Warn, "asset.hot_reload",
                  "HotReloadStart 空根集——具名失败（不静默空订阅，详设 §5）");
        return kErrorAssetInvalidParam;
    }
    for (const std::string_view root : watch_roots) {
        // 回调仅转投入队（零业务处理，THR-R03）；按值捕获 this（陷阱 #8：无引用悬垂）。
        // 空路径根经 FileSystem::Watch Null 票据同径具名失败（不单列分支）。
        const core::WatchToken token = core::FileSystem::Watch(
            root, [this](core::WatchEvent event) { OnWatchEvent(std::move(event)); });
        if (!token.IsValid()) {
            UnwatchAll(); // Null 票据 = 后端不可用/路径非法（platform §5）——回滚 + 具名失败
            core::Log(core::LogLevel::Warn, "asset.hot_reload",
                      "HotReloadStart 订阅失败（root={}）——具名失败并回滚（不静默空订阅）", root);
            return kErrorAssetInvalidParam;
        }
        if (!watch_tokens_.Push(token)) {
            UnwatchAll();
            return kErrorAssetOutOfMemory;
        }
    }
    started_ = true;
    frame_publish_count_ = 0;
    return core::kErrorOk;
}

void HotReload::HotReloadStop() noexcept {
    if (!started_) {
        return; // 幂等（详设 §4 关停行）
    }
    UnwatchAll(); // 订阅拆除（此后不再投递，详设 §3）
    started_ = false;
    // 队列清空：未处理事件丢弃并计数上报（详设 §4 关停行逐字）
    core::u64 dropped = 0;
    while (auto event = queue_.Pop()) {
        (void)event; // WatchEvent RAII 释放路径字符串
        ++dropped;
    }
    dropped_events_total_ += dropped;
    if (dropped != 0) {
        core::Log(core::LogLevel::Warn, "asset.hot_reload",
                  "HotReloadStop 丢弃未处理 Watch 事件 {} 条（计数上报，详设 §4 关停行）", dropped);
    }
    // 在途登记清除（Cancelled 标记执行面 = AS-3 PipelineDrainAndStop，H-S6——本叶
    // 仅登记面清除，不代行 AS-3 关停语义）
    for (core::u64 i = 0; i < in_flight_.Size(); ++i) {
        if (in_flight_[i].in_use) { ReleaseInFlight(&in_flight_[i]); }
    }
    deferred_.Clear();
    frame_publish_count_ = 0;
}

// ---- Watch 事件链（详设 §2：OnWatchEvent 仅入队，零业务处理）------------------------

void HotReload::OnWatchEvent(core::WatchEvent event) {
    if (!started_) { // 防御面：订阅已拆除后的迟到投递——丢弃 + 计数（不静默，API-R04）
        ++dropped_events_total_;
        return;
    }
    if (!queue_.TryPush(std::move(event))) {
        // 满载合并丢弃 + 告警（HR-1 方案 A：本叶队列去抖，Core Watch 原语保持最小）
        ++dropped_events_total_;
        core::Log(core::LogLevel::Warn, "asset.hot_reload",
                  "Watch 事件队列满载（cap={}）——事件合并丢弃（HR-1 方案 A，THR-R03 有界）",
                  kHotReloadQueueCapacity);
    }
}

// ---- 重载触发（详设 §4 变更→重载时序；不并发同 Guid）--------------------------------

HotReload::InFlightReload* HotReload::FindInFlight(Guid guid) noexcept {
    for (core::u64 i = 0; i < in_flight_.Size(); ++i) {
        InFlightReload& entry = in_flight_[i];
        if (entry.in_use && GuidEquals(entry.guid, guid)) {
            return &entry;
        }
    }
    return nullptr;
}

HotReload::InFlightReload* HotReload::AcquireInFlight() noexcept {
    if (in_flight_free_.Empty()) {
        return nullptr; // 槽位耗尽（调用方具名失败，不静默）
    }
    const core::u32 slot = in_flight_free_[in_flight_free_.Size() - 1];
    (void)in_flight_free_.Pop(); // 空闲链弹槽（栈式）
    return &in_flight_[slot];
}

void HotReload::ReleaseInFlight(InFlightReload* entry) noexcept {
    KASSERT(entry != nullptr && entry->in_use, "ReleaseInFlight 非在途槽位（终态清除四径内部契约）");
    if (entry == nullptr || !entry->in_use) {
        return; // Off 档防御
    }
    const core::u32 index = static_cast<core::u32>(entry - in_flight_.Data());
    *entry = InFlightReload{};
    in_flight_free_.Push(index);
}

void HotReload::ClearInFlightByRecord(core::u32 record_index) noexcept {
    for (core::u64 i = 0; i < in_flight_.Size(); ++i) {
        InFlightReload& entry = in_flight_[i];
        if (entry.in_use && entry.record.index == record_index) {
            ReleaseInFlight(&entry); // 随终态清除（详设 §3）
            return;
        }
    }
}

void HotReload::SweepStaleInFlight() noexcept {
    // 终态清扫（H-1 裁定 a，2026-12-02：Failed 纳入可重建终态——与 LP-S6「仅
    // Failed 态重入」口径对齐，ResubmitForReload 自 Failed→Loading 重走全链）：
    // Unloaded（驱逐完成/关停编排）、Failed（管线中段失败 PublishAndFlip 终态，
    // 滞留将致同 Guid 永久排队 + AbortReload 二次发布 abort 面）或票据代际失效
    // （Bump/驱逐竞争）→ 登记清除，触发面由下一 Watch 事件重建。
    for (core::u64 i = 0; i < in_flight_.Size(); ++i) {
        InFlightReload& entry = in_flight_[i];
        if (!entry.in_use) { continue; }
        const LoadState state = config_.registry->ReadLoadState(entry.record); // 状态字单读（R-S8）
        const bool stale = state == LoadState::Unloaded || state == LoadState::Failed ||
                           !config_.registry->ValidateErasedHandle(entry.ticket).IsValid();
        if (stale) {
            core::Log(core::LogLevel::Warn, "asset.hot_reload",
                      "在途重载登记终态清扫（guid hi={} lo={}）——登记清除（Failed/Unloaded/票据失效）", entry.guid.hi, entry.guid.lo);
            ReleaseInFlight(&entry);
        }
    }
}

core::Result<SubmitTicket> HotReload::ResubmitBridge(Guid guid) {
    if (!initialized_) {
        return core::MakeErr<SubmitTicket>(kErrorAssetInvalidParam, "ResubmitBridge: 未 Init");
    }
    if (!kHotReloadCompiledIn) {
        return core::MakeErr<SubmitTicket>(kErrorHotReloadNotSupported,
                                           "ResubmitBridge: 发布构建热重载裁剪（HR-5 A）");
    }
    if (IsNull(guid)) {
        return core::MakeErr<SubmitTicket>(kErrorAssetInvalidParam, "ResubmitBridge: Null Guid");
    }
    if (config_.pipeline == nullptr) { // H-S2 未注入 = 装配缺陷——具名失败不静默（API-R04）
        return core::MakeErr<SubmitTicket>(kErrorAssetInvalidParam, "ResubmitBridge: AS-3 管线实例未注入（H-S2）");
    }
    if (FindInFlight(guid) != nullptr) {
        // 不并发重载（详设 §2/§5）：同 Guid 在途 = StateConflict 具名上抛（排队
        // 编排归 PumpReloadQueue 在途去重面）
        return core::MakeErr<SubmitTicket>(kErrorAssetStateConflict,
                                           "ResubmitBridge: 同 Guid 在途重载（不并发）");
    }
    InFlightReload* slot = AcquireInFlight();
    if (slot == nullptr) {
        return core::MakeErr<SubmitTicket>(kErrorAssetOutOfMemory, "ResubmitBridge: 在途登记耗尽");
    }
    const SubmitRequest request{guid, LoadFlags{}, PipelinePriority::Normal}; // H-S2 冻结契约
    core::Result<SubmitTicket> res = config_.pipeline->ResubmitForReload(guid, request); // 重走 Loading→Ready 全链（不另建第二管线）
    if (!res.IsOk()) {
        ReleaseInFlight(slot);
        return res; // MakeErr 已 Error 日志（AS-3 NotFound/DependencyCycle 语义上抛）
    }
    slot->in_use = true;
    slot->guid = guid;
    slot->ticket = res.value;
    slot->record = config_.registry->LookupTypeByGuid(guid); // [Game] 主索引（未登记 → Null 票据，终态清扫承接）
    slot->stage = ReloadStage::Triggered;
    return res;
}

void HotReload::TriggerReload(Guid guid, ReloadPumpReport& report) {
    if (FindInFlight(guid) != nullptr) {
        // 在途重载同 Guid → 排队（登记表去重，不并发重载，详设 §5）；在途完成后
        // 下一帧 Pump 消化（ProcessDeferred）
        if (deferred_.Size() < kHotReloadMaxDeferred) { (void)deferred_.Push(guid); ++report.deferred; } else {
            ++report.dropped;
            core::Log(core::LogLevel::Warn, "asset.hot_reload",
                      "重载排队满载（cap={}）——变更丢弃（HR-1 满载合并丢弃口径）", kHotReloadMaxDeferred);
        }
        return;
    }
    const core::Result<SubmitTicket> res = ResubmitBridge(guid);
    if (res.IsOk()) {
        ++report.triggered;
    } else {
        ++report.dropped; // ResubmitBridge/MakeErr 已 Error 日志（API-R04 不静默）
    }
}

// ---- 每帧消费（详设 §4 时序：排队消化 → 出队 → 反查 → 合并 → 触发）------------------

void HotReload::ProcessDeferred(DedupSlot* dedup_table, ReloadPumpReport& report) {
    // 在途完成后消化排队项（详设 §5「在途完成后处理下一事件」）；erase-remove 惯用
    // 法（陷阱 #7：core::Vector 无 remove_if）。
    core::u64 write = 0;
    for (core::u64 read = 0; read < deferred_.Size(); ++read) {
        const Guid guid = deferred_[read];
        bool keep = false;
        if (FindInFlight(guid) != nullptr) {
            keep = true; // 仍在途 → 留队下帧再试
        } else {
            TriggerReload(guid, report);
            if (dedup_table != nullptr) { (void)DedupInsert(dedup_table, guid); } // 本帧单次尝试口径（HR-2 合并语义）
        }
        if (keep) {
            deferred_[write++] = guid;
        }
    }
    while (deferred_.Size() > write) {
        (void)deferred_.Pop();
    }
}

ReloadPumpReport HotReload::PumpReloadQueue(const HotReloadFrameCtx& frame_ctx) {
    ReloadPumpReport report{};
    if (!initialized_ || !started_) {
        return report; // 关停态请求：空报表（不崩溃，详设 §5 降级面）
    }
    frame_publish_count_ = 0; // 帧界复位（载荷环游标，gpu_assembly 先例同构）
    SweepStaleInFlight();

    // 同帧合并暂存（详设 §3 自有数据；FrameArena bump 承载，H-S7/MEM-R02）：
    // 去重集 + 唯一 Guid 收集数组；arena 缺席/分配失败 → 逐事件直触发降级
    // （合并面缺失不产生并发同 Guid——在途登记去重兜底）。
    DedupSlot* dedup_table = nullptr;
    Guid* uniques = nullptr;
    core::u32 unique_count = 0;
    const bool dedup_ready = frame_ctx.frame != nullptr;
    if (dedup_ready) {
        dedup_table = static_cast<DedupSlot*>(frame_ctx.frame->Alloc(
            sizeof(DedupSlot) * kHotReloadDedupSlots, alignof(DedupSlot)));
        uniques = static_cast<Guid*>(frame_ctx.frame->Alloc(
            sizeof(Guid) * kHotReloadQueueCapacity, alignof(Guid)));
        if (dedup_table == nullptr || uniques == nullptr) {
            core::Log(core::LogLevel::Warn, "asset.hot_reload",
                      "PumpReloadQueue 合并暂存分配失败——逐事件直触发降级（H-S7）");
            dedup_table = nullptr;
            uniques = nullptr;
        }
    }

    ProcessDeferred(dedup_table, report); // 在途完成后消化排队项（详设 §5）

    while (auto event = queue_.Pop()) { // [Game] 单消费者（chan DEBUG 绑定）；空队列 O(1)
        ++report.consumed;
        if (config_.resolve_path == nullptr) {
            ++report.dropped; // H-S1 桥接未注入：反查读面缺失，事件丢弃不静默
            core::Log(core::LogLevel::Warn, "asset.hot_reload",
                      "路径→GUID 反查桥接未注入（H-S1）——事件丢弃（API-R04 不静默）");
            continue;
        }
        const core::Result<Guid> resolved =
            config_.resolve_path(event->path, config_.resolve_user_data);
        if (resolved.IsErr() || IsNull(resolved.value)) {
            ++report.dropped;
            core::Log(core::LogLevel::Warn, "asset.hot_reload",
                      "路径→GUID 反查失败（err={:#x}）——事件丢弃不静默（AS-9 读面 NotFound 链）",
                      resolved.error);
            continue;
        }
        const Guid guid = resolved.value;
        if (dedup_table != nullptr && !DedupInsert(dedup_table, guid)) {
            ++report.merged; // 同帧同 Guid 合并去重（HR-2 方案 A）
            continue;
        }
        if (uniques != nullptr) {
            if (unique_count < kHotReloadQueueCapacity) {
                uniques[unique_count++] = guid; // 收集后统一触发（合并完成序）
            }
        } else {
            TriggerReload(guid, report); // 降级径：逐事件直触发
        }
    }
    for (core::u32 i = 0; i < unique_count; ++i) {
        TriggerReload(uniques[i], report);
    }
    return report;
}

// ---- Ready 原子替换（ASSET-R05；详设 §2 CommitAtomicReplace/§5 竞争行）--------------

core::ErrorCode HotReload::CommitAtomicReplace(RecordRef record, core::OwnedBuffer&& new_content) {
    if (!initialized_ || !record.IsValid()) {
        KASSERT(record.IsValid(), "CommitAtomicReplace 失效票据（index={}）", record.index);
        return kErrorAssetInvalidParam; // new_content RAII 释放（新产物丢弃）
    }
    // Ready CAS 状态校验（详设 §5 竞争行：Evicting 态替换拒绝并重排队——重排队归
    // 调用方；R-S8 单字 CAS 口径，票据校验与状态校验单点合并）
    const core::ErrorCode cas =
        config_.registry->Transition(record, LoadState::Ready, LoadState::Ready);
    if (cas != core::kErrorOk) {
        core::Log(core::LogLevel::Warn, "asset.hot_reload",
                  "CommitAtomicReplace Ready CAS 失败（index={}，err={:#x}）——替换拒绝，"
                  "重排队归调用方（详设 §5 竞争行）", record.index, cas);
        return kErrorAssetStateConflict; // new_content RAII 丢弃（旧版本保持原样）
    }
    // 旧内容 GPU 侧释放经 evictor 钩子面（HR-4 方案 A 单点；MEM-R06 帧尾安全队列
    // 语义在钩子/AS-4 侧，本叶零 RAHI 符号——详设 §1.4 禁令）
    const ResourceTypeId type = config_.registry->ReadType(record);
    ResourceTypeDesc* desc =
        (type != kResourceTypeInvalid) ? config_.registry->LookupTypeDesc(type) : nullptr;
    const core::u64 gpu_bytes = config_.registry->ReadGpuResidency(record);
    const bool need_gpu_release =
        !config_.registry->ViewGpuHandles(record).empty() || gpu_bytes != 0;
    if (need_gpu_release && (desc == nullptr || desc->evictor == nullptr)) {
        // 不静默（API-R04）：旧 GPU 内容释放单点缺失 = 装配缺陷——替换拒绝（保持
        // 旧版，零泄漏：旧内容仍归 Record）
        core::Log(core::LogLevel::Error, "asset.hot_reload",
                  "旧 GPU 内容 evictor 钩子不可用（type={}，index={}）——替换拒绝（H-S4）",
                  type, record.index);
        return kErrorAssetEvictFailed;
    }
    if (desc != nullptr && desc->evictor != nullptr) {
        // 钩子票据位 = 旧解码块身份（ViewCpuBlob 当次调用语义；释放本体 = 下方
        // SetCpuBlob move-assign 单点）——eviction 叶 R-S5 同构，禁扩散
        const std::span<const core::u8> old_blob = config_.registry->ViewCpuBlob(record);
        desc->evictor(const_cast<core::u8*>(old_blob.data())); // [Game] 钩子契约（RAHI Destroy 入帧尾队列）
    }
    // 原子替换：SetCpuBlob 一次性移交（OwnedBuffer move-assign 先 Free 旧 → CPU 侧
    // 旧内容直接释放单点，详设 §3 所有权行）
    config_.registry->SetCpuBlob(record, std::move(new_content));
    // version+1（单调递增，仅成功替换 +1；代际不变、句柄不变——ASSET-R05/AS-2 语义）
    config_.registry->SetVersion(record, config_.registry->ReadVersion(record) + 1u);
    ClearInFlightByRecord(record.index); // 在途登记随终态清除（详设 §3）
    return core::kErrorOk;
}

// ---- 发布与失败编排（详设 §2 PublishReloaded/AbortReload；§5 失败行）-----------------

void HotReload::PublishReloaded(Guid guid, core::u32 new_version) {
    KASSERT(initialized_, "PublishReloaded 未 Init（装配期一次性事件登记）");
    if (!initialized_ || reloaded_event_id_ == core::kInvalidEventId) {
        return; // Off 档防御：发布面缺失，不静默面归 Init 具名失败
    }
    if (frame_publish_count_ >= kHotReloadPayloadRingSlots) {
        core::Log(core::LogLevel::Error, "asset.hot_reload",
                  "AssetReloaded 载荷环溢出——覆盖未派发载荷（不静默）"); // gpu_assembly 先例同构
    }
    ReloadedPayload& slot = payload_ring_[frame_publish_count_ % kHotReloadPayloadRingSlots];
    slot.guid = guid;
    slot.version = new_version;
    core::Event event{};
    event.id = reloaded_event_id_;
    event.typeTag = kAssetReloadedEventTypeTag;
    event.payload =
        std::span<const core::u8>(reinterpret_cast<const core::u8*>(&slot), sizeof(ReloadedPayload));
    ++frame_publish_count_;
    core::Publish(event); // [Game] 同步广播；AssetReloaded 唯一发布点（详设 §1.4 双发布禁令）
}

void HotReload::AbortReload(RecordRef record, const FailureInfo& failure) {
    KASSERT(initialized_ && record.IsValid(), "AbortReload 前置失守（initialized_={}，index={}）",
            initialized_, record.index);
    if (!initialized_ || !record.IsValid()) {
        return; // Off 档防御：无登记可清，旧版本语义天然保持
    }
    // 发布契约冻结序（registry）：to==Failed 必须先 PublishFailure（顺序违例 =
    // 契约违例）；failure 与 state 配对发布 → Failed 记录可查（API-R04）
    config_.registry->PublishFailure(record, failure);
    const core::ErrorCode err =
        config_.registry->Transition(record, LoadState::Loading, LoadState::Failed);
    if (err != core::kErrorOk) {
        // 状态不匹配（竞争/终态已至）→ Warn 不静默；旧版本保持原样语义不受影响
        core::Log(core::LogLevel::Warn, "asset.hot_reload",
                  "AbortReload Loading→Failed 翻转冲突（index={}，err={:#x}）——不静默",
                  record.index, err);
    }
    ClearInFlightByRecord(record.index); // 在途登记随终态清除（详设 §3）
    // 版本号不递增 / Record 内容字段零触碰（新产物丢弃 + 旧版本保持原样，ASSET-R05）
}

} // namespace engine::asset
