// =============================================================================
// Asset/load_pipeline 叶（AS-3 异步加载管线）实现
// 详设路径：docs/asset/load_pipeline_detailed_design.md（v1.0 冻结；唯一真值）
// 线程：Submit*/Cancel/Resubmit/PipelineStart/DrainAndStop [Game]；PollAssemblyBatch
//       [Game 提交点]；IO 段 [IO 线程]（模块自建，C-ARB-6——线程创建取花括号初始化
//       形态，profiler sampling_thread_lifecycle 先例；THR-R06 allowed_dirs
//       src/asset/io/ 目录口径提请主会话登记）；RetryResubmitTrampoline 投递语义
//       [RAHI 回调线程]（LP-S6，[Game 提交点] 帧界代执行）。
// 内存：MEM-R01 全量 Tag=Asset；MEM-R05 稳态提交/轮询/消费路径零堆分配（槽位池/
//       MPSC/guid 反查表构造期预分配固化）；增长面 = 非稳态路径。
// =============================================================================
#include "asset/load_pipeline.hpp"

#include <chrono>
#include <cstring>
#include <string_view>

namespace engine::asset {

namespace {

constexpr double kAssemblyBudgetMs = 1.0;      // ASSET-R06/PERF-R04（P-3 方案 A 硬截断）
constexpr core::u32 kIoChannelPumpEntries = 8; // 单轮泵步进（platform §2.9 有界）
constexpr core::u32 kIoWorkerIdleSleepUs = 200; // 空闲退避（有界，THR-R08 口径）
constexpr core::u32 kDrainLoopGuard = 10000;   // 关停排空轮次护栏（THR-R08 有界等待）

} // namespace

// ---- 生命周期（详设 §4 初始化/销毁行）------------------------------------------

void LoadPipeline::AttachConfig(const LoadPipelineConfig& config) noexcept {
    // LP-S12：Start 前配置预注入（未启动面失败路径的 registry 承载备胎）；幂等覆盖。
    config_ = config;
}

core::ErrorCode LoadPipeline::PipelineStart(const LoadPipelineConfig& config) {
    config_ = config; // 全量缓存（LP-S12：Stop 后重启/复用面同源）
    KASSERT(config.registry != nullptr, "LoadPipeline::PipelineStart Registry 缺失（AS-2 写面必需）");
    KASSERT(config.manifest.IsValid(), "LoadPipeline::PipelineStart Manifest 缺失（AS-9 读面必需）");
    if (config.registry == nullptr || !config.manifest.IsValid()) {
        return kErrorAssetInvalidParam; // 装配缺陷不静默（API-R04）
    }
    if (started_.exchange(true, std::memory_order_acq_rel)) {
        core::Log(core::LogLevel::Warn, "asset.pipeline", "PipelineStart 重复启动拒绝");
        return kErrorAssetInvalidParam;
    }
    registry_ = config.registry;
    manifest_ = config.manifest;
    schema_bindings_ = config.schemaBindings;
    core::u32 quota = config.ioThreadQuota != 0 ? config.ioThreadQuota : kPipelineDefaultIoThreads;
    if (quota > kPipelineMaxIoWorkers) {
        core::Log(core::LogLevel::Warn, "asset.pipeline", "IO 线程配额 {} 超上限，收敛为 {}", quota, kPipelineMaxIoWorkers);
        quota = kPipelineMaxIoWorkers;
    }
    // 槽位池固化 Size 实体数组（D-G6 教训：Reserve≠Size——AcquireSlot 弹槽后必须有
    // 实体；槽位指针稳定不迁移，可安全入 IO 工作项）。
    for (core::u32 i = 0; i < kPipelineMaxSubmissions; ++i) {
        slots_[i].inUse.store(false, std::memory_order_relaxed);
    }
    if (!free_slots_.Reserve(kPipelineMaxSubmissions)) {
        started_.store(false, std::memory_order_release);
        return kErrorAssetOutOfMemory;
    }
    free_slots_.Clear();
    for (core::u32 i = kPipelineMaxSubmissions; i > 0; --i) {
        if (!free_slots_.Push(i - 1)) { // 空闲链：尾弹出槽位复用
            started_.store(false, std::memory_order_release);
            return kErrorAssetOutOfMemory;
        }
    }
    worker_count_ = quota;
    alive_workers_.store(quota, std::memory_order_release);
    stopping_.store(false, std::memory_order_release);
    warmup_paused_.store(false, std::memory_order_release);
    starvation_warned_.store(false, std::memory_order_release);
    next_worker_.store(0, std::memory_order_relaxed);
    dropped_by_workers_.store(0, std::memory_order_relaxed); // LP-S11 自排残计数复位（重启可复用）
    for (core::u32 i = 0; i < quota; ++i) {
        workers_[i] = std::thread{[this, i] { IoWorkerMain(i); }}; // 花括号形态（THR-R06 扫描口径 +
                                                                   // profiler 先例；按值捕获陷阱⑧）
    }
    return core::kErrorOk;
}

DrainReport LoadPipeline::PipelineDrainAndStop() noexcept {
    DrainReport report{};
    if (!started_.exchange(false, std::memory_order_acq_rel)) {
        return report; // 幂等（§4.4）
    }
    stopping_.store(true, std::memory_order_release);
    // 排空解阻塞：持续取走装配消息，防 BlockingPush 等待者死锁（THR-R08 有界等待；
    // 轮次护栏 + 平台关停 watchdog 5s 截止时间兜底）。
    for (core::u32 guard = 0; guard < kDrainLoopGuard; ++guard) {
        DrainAssemblyResidual(report.droppedMessages);
        if (alive_workers_.load(std::memory_order_acquire) == 0) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    for (core::u32 i = 0; i < worker_count_; ++i) {
        if (workers_[i].joinable()) {
            workers_[i].join(); // 线程 join（§4.4）
        }
    }
    DrainAssemblyResidual(report.droppedMessages);
    // 残留清点：worker 队列残项由绑定线程自排（LP-S11——chan 单消费者绑定契约，
    // 主线程 TryPop 必 abort），此处仅汇总其原子计数；再提交请求清点（消费端恒
    // [Game]，主线程自排合法）。未完成槽位标 Cancelled 于下方槽位遍历统一落账。
    report.droppedMessages += dropped_by_workers_.load(std::memory_order_relaxed);
    RecordRef pending{};
    while (retry_queue_.TryPop(pending)) {
        ++report.droppedMessages;
    }
    // 在途槽位：未完成标 Cancelled（§4.4——使用方句柄进入可查终态；Cancelled 不覆盖
    // 已 Ready 翻转，§8 并发行——PublishAndFlip 仅翻 Loading/Unloaded 节点）。
    const std::lock_guard<std::mutex> guard(slot_mutex_);
    for (core::u32 i = 0; i < kPipelineMaxSubmissions; ++i) {
        Submission& s = slots_[i];
        if (!s.inUse.load(std::memory_order_acquire)) {
            continue;
        }
        FinalizeChain(s, kErrorAssetCancelled, "关停排空：未完成整链标 Cancelled（ASSET-R04）");
        ++report.cancelledCount;
        s.inUse.store(false, std::memory_order_release);
        (void)free_slots_.Push(i);
    }
    return report;
}

LoadPipeline::~LoadPipeline() {
    if (started_.load(std::memory_order_acquire)) {
        (void)PipelineDrainAndStop(); // 兜底关停（§4.4 销毁行）
    }
}

// ---- [Game] 提交面（详设 §2）----------------------------------------------------

core::Result<SubmitTicket> LoadPipeline::SubmitLoad(const SubmitRequest& request) {
    return SubmitInternal(request, false, false);
}

core::Result<SubmitTicket> LoadPipeline::SubmitLoadChunked(const SubmitRequest& request) {
    return SubmitInternal(request, true, false); // ST-ARB-4 同链零分叉（仅 IO 段分流）
}

core::Result<SubmitTicket> LoadPipeline::ResubmitForReload(asset::Guid guid, const SubmitRequest& request) {
    SubmitRequest req = request; // [Game]（§4 热重载：同链重走全链，不另建第二管线）
    req.guid = guid;
    return SubmitInternal(req, false, true);
}

core::Result<SubmitTicket> LoadPipeline::SubmitInternal(const SubmitRequest& request, bool chunked,
                                                        bool force_restart) {
    if (!started_.load(std::memory_order_acquire)) {
        return core::MakeErr<SubmitTicket>(kErrorAssetInvalidParam, "管线未启动（PipelineStart 前置）");
    }
    CheckStarvation(); // >512 告警 + PriorityHigh 插队 + Warmup 降级暂停（§4/§5）
    Submission* slot = AcquireSlot();
    if (slot == nullptr) {
        return core::MakeErr<SubmitTicket>(kErrorAssetOutOfMemory, "提交槽位耗尽（kPipelineMaxSubmissions）");
    }
    slot->rootGuid = request.guid;
    slot->flags = request.flags;
    slot->priority = request.priority;
    slot->root = registry_->LookupTypeByGuid(request.guid);
    if (!slot->root.IsValid()) {
        ReleaseSlot(slot);
        return core::MakeErr<SubmitTicket>(kErrorAssetNotFound, "Guid 未登记（AS-2 查空上抛）"); // §2 逐字
    }
    // 重复提交 = 复用在途 Record（计数语义数据位在 AS-2，§2 逐字）。
    const LoadState root_state = registry_->ReadLoadState(slot->root);
    if (!force_restart && (root_state == LoadState::Loading || root_state == LoadState::Ready)) {
        const SubmitTicket ticket = registry_->AllocErasedHandle(slot->root);
        ReleaseSlot(slot);
        return core::MakeOk(ticket);
    }
    guid_by_record_.Insert(slot->root.index, request.guid); // record→guid 反查承载（LP-S6）
    const core::ErrorCode expand = ExpandChain(*slot, request.guid); // DFS + 环检测同趟（§6）
    if (expand != core::kErrorOk) {
        if (expand == kErrorAssetDependencyCycle) {
            FinalizeChain(*slot, kErrorAssetDependencyCycle, "依赖环整链取消（ASSET-R04）"); // 整链取消
        }
        ReleaseSlot(slot);
        return core::MakeErr<SubmitTicket>(expand, expand == kErrorAssetDependencyCycle ? "依赖环整链取消"
                                                                                        : "依赖图登记失败");
    }
    for (core::u32 i = 0; i < slot->nodeCount; ++i) {
        slot->nodeCancel[i].store(0, std::memory_order_relaxed);
    }
    // 逐节点翻转 + 入队：逆拓扑序（子先于父，§8 拓扑序用例；严格门控随 AS-11 依赖面演进）。
    core::u32 queued = 0;
    for (core::u32 i = slot->nodeCount; i > 0; --i) {
        const core::u16 idx = static_cast<core::u16>(i - 1);
        const LoadState st = registry_->ReadLoadState(slot->nodes[idx]);
        if (!force_restart && (st == LoadState::Loading || st == LoadState::Ready)) {
            continue; // 复用在途/已就绪（重复提交语义）
        }
        if (registry_->Transition(slot->nodes[idx], st, LoadState::Loading) != core::kErrorOk) {
            core::Log(core::LogLevel::Warn, "asset.pipeline", "节点 {} 翻转 Loading 冲突（CAS 竞争不静默）", idx);
            continue; // Evicting 竞争等——不静默（API-R04）
        }
        if (EnqueueNode(*slot, idx, chunked ? kItemChunked : kItemSingle, request.priority)) {
            ++queued;
        }
    }
    const SubmitTicket ticket = registry_->AllocErasedHandle(slot->root);
    if (queued == 0) {
        ReleaseSlot(slot); // 全部节点在途/翻转冲突——复用面，零在途工作
    }
    return core::MakeOk(ticket);
}

core::Result<CpuBlobRef> LoadPipeline::SubmitLoadSync(const SubmitRequest& request) {
    // [Game] 同步执行体（ASSET-R02 白名单专用；调用点合法性核对归 AS-11，§2）：只产
    // CPU 块，不走装配消息、不建 Record。LP-S7 口径缝：本路径于 [Game] 直调 AS-9
    // [IO] 读面（白名单执行体豁免位），与 persistence/FileSystem DEBUG IO 线程断言
    // 的裁定提请主会话登记（头注 LP-S7）。LP-S12：无启动守卫的 Start 前可达路径，
    // registry 经 config 备胎承载（双空 = 具名 InvalidParam 上抛，不静默）。
    Registry* reg = registry_ != nullptr ? registry_ : config_.registry;
    if (reg == nullptr) {
        return core::MakeErr<CpuBlobRef>(kErrorAssetInvalidParam, "管线未启动且无 config 承载（LP-S12 防御位）");
    }
    const RecordRef rec = reg->LookupTypeByGuid(request.guid);
    if (!rec.IsValid()) {
        return core::MakeErr<CpuBlobRef>(kErrorAssetNotFound, "Guid 未登记（AS-2 查空上抛）");
    }
    const core::Result<core::OwnedBuffer> blob = ReadAssetBlob(manifest_, request.guid);
    if (blob.IsErr()) {
        return core::Result<CpuBlobRef>{blob.error, CpuBlobRef{}};
    }
    core::u32 schema_id = 0, version = 0;
    if (!TryParseAssetHeader(std::span<const core::u8>{blob.value.data, blob.value.size}, schema_id, version)) {
        return core::Result<CpuBlobRef>{kErrorAssetVersionMismatch, CpuBlobRef{}};
    }
    const ResourceTypeId type = ResolveType(schema_id);
    if (type == kResourceTypeInvalid) {
        return core::Result<CpuBlobRef>{kErrorAssetVersionMismatch, CpuBlobRef{}};
    }
    const core::Result<core::OwnedBuffer> migrated = RunMigrationChain(schema_id, version, std::move(blob.value));
    if (migrated.IsErr()) {
        return core::Result<CpuBlobRef>{migrated.error, CpuBlobRef{}}; // AS-7 终态原样上抛
    }
    const ResourceTypeDesc* desc = reg->LookupTypeDesc(type); // LP-S8 口径缝（头注）
    if (desc == nullptr || desc->loader == nullptr) {
        return core::Result<CpuBlobRef>{kErrorAssetDecodeFailed, CpuBlobRef{}};
    }
    const DecodeContext ctx{std::span<const core::u8>{migrated.value.data, migrated.value.size}, request.flags,
                            nullptr}; // LoadSync 无任务 arena（LP-S1 同口径）
    DecodeResult res = desc->loader(ctx);
    if (!res.errorCtx.IsEmpty()) {
        core::Log(core::LogLevel::Error, "asset.pipeline", "LoadSync 解码失败 ctx={}（原始上下文透传）", res.errorCtx.View());
        return core::Result<CpuBlobRef>{kErrorAssetDecodeFailed, CpuBlobRef{}};
    }
    return core::MakeOk(std::move(res.cpuBlob));
}

void LoadPipeline::SubmitWarmup(std::span<const SubmitRequest> requests) noexcept {
    // [Game]（§2）：低优先级批量；失败仍生成可查终态 Record（API-R04），不计入
    // Failed 告警面板（预热失败非用户路径——面板计数归 AS-11）。
    for (const SubmitRequest& req : requests) {
        SubmitRequest warm = req;
        warm.priority = PipelinePriority::Warmup;
        const core::Result<SubmitTicket> res = SubmitInternal(warm, false, false);
        if (!res.IsErr()) {
            continue;
        }
        Registry* reg = registry_ != nullptr ? registry_ : config_.registry; // LP-S12：Start 前经 config 承载
        if (reg == nullptr) {
            core::Log(core::LogLevel::Warn, "asset.pipeline", "Warmup 失败路径无 registry 承载（双空，跳过不静默）");
            continue; // 防御位：无法生成可查终态 Record
        }
        RecordRef rec = reg->LookupTypeByGuid(req.guid);
        if (!rec.IsValid()) {
            rec = reg->RecordCreate(req.guid, {}, req.flags); // 未登记：仍生成 Record
        }
        if (rec.IsValid()) {
            const std::lock_guard<std::mutex> guard(publish_mutex_);
            PublishAndFlip(rec, res.error, "Warmup 提交失败（预热失败非用户路径，API-R04）");
        }
        core::Log(core::LogLevel::Warn, "asset.pipeline", "Warmup 提交失败 code={:#x}（不静默）", res.error);
    }
}

void LoadPipeline::CancelByTicket(SubmitTicket ticket) noexcept {
    // [Game]（ASSET-R04）：标记取消位，终态由 IO 段于阶段边界整链广播（Cancelled
    // 不覆盖已 Ready 翻转）；依赖者自身 Retain 释放归调用方（LP-S10）。
    if (!ticket.IsValid()) {
        core::Log(core::LogLevel::Warn, "asset.pipeline", "CancelByTicket 非法票据（不静默）");
        return;
    }
    if (registry_ == nullptr) {
        core::Log(core::LogLevel::Warn, "asset.pipeline", "CancelByTicket 未启动无注册面承载（LP-S12 防御位）");
        return;
    }
    const RecordRef record = registry_->ValidateErasedHandle(ticket);
    if (!record.IsValid()) {
        core::Log(core::LogLevel::Warn, "asset.pipeline", "CancelByTicket 票据代际失效（index={}，不静默）", ticket.index);
        return;
    }
    const std::lock_guard<std::mutex> guard(slot_mutex_);
    for (core::u32 i = 0; i < kPipelineMaxSubmissions; ++i) {
        Submission& s = slots_[i];
        if (!s.inUse.load(std::memory_order_acquire)) {
            continue;
        }
        for (core::u32 n = 0; n < s.nodeCount; ++n) {
            if (s.nodes[n].index == record.index) {
                s.cancelled.store(true, std::memory_order_release); // 整链广播于 IO 段执行
                return;
            }
        }
    }
    core::Log(core::LogLevel::Warn, "asset.pipeline", "CancelByTicket 无在途提交（index={}，终态可查）", record.index);
}

// ---- [Game] 槽位池与依赖 DFS -----------------------------------------------------

LoadPipeline::Submission* LoadPipeline::AcquireSlot() noexcept {
    const std::lock_guard<std::mutex> guard(slot_mutex_);
    if (free_slots_.Empty()) {
        KASSERT(false, "提交槽位池耗尽（kPipelineMaxSubmissions={}）", kPipelineMaxSubmissions);
        core::Log(core::LogLevel::Warn, "asset.pipeline", "提交槽位池耗尽（在途上限拒绝，不静默）");
        return nullptr;
    }
    const core::u32 idx = free_slots_[free_slots_.Size() - 1];
    (void)free_slots_.Pop();
    Submission& s = slots_[idx];
    s.inUse.store(true, std::memory_order_release);
    s.cancelled.store(false, std::memory_order_relaxed);
    s.chainFinalized.store(false, std::memory_order_relaxed);
    s.pendingItems.store(0, std::memory_order_relaxed);
    s.root = RecordRef::Null();
    s.rootGuid = asset::Guid::Null();
    s.nodeCount = 0;
    s.blockCursor = 0;
    s.blockTotal = 0;
    s.schemaId = 0;
    s.version = 0;
    s.typeId = kResourceTypeInvalid;
    return &s;
}

void LoadPipeline::ReleaseSlot(Submission* slot) noexcept {
    const core::u32 idx = static_cast<core::u32>(slot - slots_);
    KASSERT(idx < kPipelineMaxSubmissions, "ReleaseSlot 槽位越界（idx={}）", idx);
    const std::lock_guard<std::mutex> guard(slot_mutex_);
    slot->inUse.store(false, std::memory_order_release);
    (void)free_slots_.Push(idx);
}

RecordRef LoadPipeline::EnsureChainRecord(asset::Guid guid, LoadFlags flags) noexcept {
    RecordRef existing = registry_->LookupTypeByGuid(guid);
    if (existing.IsValid()) {
        guid_by_record_.Insert(existing.index, guid); // 已存在：反查表补账（幂等）
        return existing;
    }
    const RecordRef created = registry_->RecordCreate(guid, {}, flags); // [Game] O(1) 摊还
    if (created.IsValid()) {
        guid_by_record_.Insert(created.index, guid);
    }
    return created;
}

core::ErrorCode LoadPipeline::ExpandChain(Submission& slot, asset::Guid root_guid) {
    // 依赖 DFS（O(V+E)/提交，环检测同趟完成，§6）：显式栈帧 + 灰/黑着色；deps 浅拷贝
    // （ViewDeps 当次调用语义——帧创建时立即拷入固定缓冲，§3）。
    struct Frame {
        asset::Guid guid{};
        core::u16 node = 0;
        core::u32 depIdx = 0, depCount = 0;
        asset::Guid deps[kPipelineMaxFrameDeps] = {};
    };
    Frame frames[kPipelineMaxChainNodes];
    bool done[kPipelineMaxChainNodes] = {};
    core::u32 fp = 0;
    auto push_frame = [&](asset::Guid g, core::u16 parent) -> core::ErrorCode {
        for (core::u32 i = 0; i < slot.nodeCount; ++i) {
            if (slot.nodeGuids[i].hi == g.hi && slot.nodeGuids[i].lo == g.lo) {
                return done[i] ? core::kErrorOk : kErrorAssetDependencyCycle; // 黑=菱形/灰=环
            }
        }
        for (core::u32 i = 0; i < fp; ++i) { // 灰节点回边 → 环（2/3/自环同趟检出）
            if (frames[i].guid.hi == g.hi && frames[i].guid.lo == g.lo) {
                return kErrorAssetDependencyCycle;
            }
        }
        if (slot.nodeCount >= kPipelineMaxChainNodes) {
            core::Log(core::LogLevel::Warn, "asset.pipeline", "依赖链超限截断（{}，随 AS-11 依赖面演进）",
                      kPipelineMaxChainNodes);
            return core::kErrorOk; // 截断容忍（Warn 不静默）
        }
        const RecordRef rec = EnsureChainRecord(g, slot.flags);
        if (!rec.IsValid()) {
            return kErrorAssetOutOfMemory; // RecordCreate 失败不静默（API-R04）
        }
        const core::u16 idx = slot.nodeCount++;
        slot.nodes[idx] = rec;
        slot.nodeGuids[idx] = g;
        slot.nodeParents[idx] = parent;
        Frame& f = frames[fp++];
        f.guid = g;
        f.node = idx;
        f.depIdx = 0;
        const std::span<const asset::Guid> deps = registry_->ViewDeps(rec); // 浅拷贝源（当次调用语义）
        f.depCount = deps.size() > kPipelineMaxFrameDeps ? kPipelineMaxFrameDeps
                                                         : static_cast<core::u32>(deps.size());
        if (deps.size() > kPipelineMaxFrameDeps) {
            core::Log(core::LogLevel::Warn, "asset.pipeline", "节点依赖数超帧缓冲截断（{}）", deps.size());
        }
        for (core::u32 k = 0; k < f.depCount; ++k) {
            f.deps[k] = deps[k];
        }
        return core::kErrorOk;
    };
    core::ErrorCode err = push_frame(root_guid, kNoParent);
    while (err == core::kErrorOk && fp > 0) {
        Frame& f = frames[fp - 1];
        if (f.depIdx < f.depCount) {
            err = push_frame(f.deps[f.depIdx++], f.node);
        } else {
            done[f.node] = true; // 黑着色（后序完成）
            --fp;
        }
    }
    return err;
}

// ---- 失败/取消终态面（registry 冻结契约：PublishFailure 先行，Transition 随后）----

void LoadPipeline::PublishAndFlip(RecordRef record, core::ErrorCode code, std::string_view ctx) noexcept {
    // 前置：持 publish_mutex_。仅翻 Loading/Unloaded 节点——Cancelled 不覆盖已 Ready
    // 翻转（§8 并发行）；PublishFailure 先行于 Transition（registry §2 逐字）。
    if (!record.IsValid()) {
        return;
    }
    // LP-S12 备胎穿透：未启动面（Start 前 Warmup 失败）registry_ 为 nullptr，经
    // config 承载（体内表达式零扰动——worker/关停调用点 registry_ 恒非空）。
    Registry* reg = registry_ != nullptr ? registry_ : config_.registry;
    if (reg == nullptr) {
        core::Log(core::LogLevel::Warn, "asset.pipeline", "PublishAndFlip 无 registry 承载（双空，丢弃不静默）");
        return;
    }
    const LoadState st = reg->ReadLoadState(record);
    if (st != LoadState::Loading && st != LoadState::Unloaded) {
        return; // 已翻转终态（竞争面），不覆盖不重复发布
    }
    // LP-S13 双读去重：终态去重面 = 状态字 + 发布账双读（单读有缝——首发 Failed 后
    // 经 ResubmitForReload 翻回 Loading 再败，状态守卫放行即双发布）。ReadFailure 为
    // 状态门控读面（Loading 态恒空值），承载取 AS-5 D-GA-2 同族叶内发布账位。命中 =
    // 再败保持首发失败信息（failure 此后不可变——registry 发布契约），仅 Failed 翻转
    // （failure_published 已置位，配对守卫满足）+ 日志，不双发布（LP-S6「再败保持
    // Failed」语义完整承载：不再提交 + 不双发布 + 终态可查）。
    const core::u64 ledger_key = (static_cast<core::u64>(record.index) << 32) | record.generation;
    if (published_failure_.Find(ledger_key) != nullptr) {
        if (reg->Transition(record, st, LoadState::Failed) != core::kErrorOk) {
            core::Log(core::LogLevel::Warn, "asset.pipeline", "record {} 再败翻转 Failed 冲突（CAS 竞争不静默）",
                      record.index);
        }
        core::Log(core::LogLevel::Info, "asset.pipeline", "record {} 再败保持首发失败信息（不双发布，LP-S13）",
                  record.index);
        return;
    }
    FailureInfo info{};
    info.code = code;
    info.message.Set(ctx);
    reg->PublishFailure(record, info);
    if (!published_failure_.Insert(ledger_key, 1)) { // 发布即入账（账簿 OOM 不静默——RELEASE 侧
        core::Log(core::LogLevel::Error, "asset.pipeline", "发布账入账 OOM（index={}，回归 registry 忽略兜底）",
                  record.index); // registry 二次写入忽略语义兜底）
    }
    if (reg->Transition(record, st, LoadState::Failed) != core::kErrorOk) {
        core::Log(core::LogLevel::Warn, "asset.pipeline", "record {} 翻转 Failed 冲突（CAS 竞争不静默）", record.index);
    }
}

void LoadPipeline::FinalizeChain(Submission& slot, core::ErrorCode code, std::string_view ctx) noexcept {
    // 整链终态（取消/环/关停）：一次性守卫 + 全节点终态 + 取消位广播。
    if (slot.chainFinalized.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    const std::lock_guard<std::mutex> guard(publish_mutex_);
    for (core::u32 i = 0; i < slot.nodeCount; ++i) {
        slot.nodeCancel[i].store(1, std::memory_order_relaxed);
        PublishAndFlip(slot.nodes[i], code, ctx);
    }
}

// ---- [Game] 优先级调度与饥饿（§4/§5）--------------------------------------------

core::u64 LoadPipeline::PendingSubmissions() const noexcept {
    core::u64 total = 0;
    for (core::u32 i = 0; i < worker_count_; ++i) {
        total += worker_queues_[i].produced.load(std::memory_order_relaxed) -
                 worker_queues_[i].consumed.load(std::memory_order_relaxed);
    }
    return total;
}

void LoadPipeline::CheckStarvation() noexcept {
    if (PendingSubmissions() <= kPipelineStarvationThreshold) {
        return;
    }
    if (!starvation_warned_.exchange(true, std::memory_order_acq_rel)) {
        core::Log(core::LogLevel::Warn, "asset.pipeline", "IO 队列饥饿（>{}）：PriorityHigh 插队 + Warmup 降级暂停（§5）",
                  kPipelineStarvationThreshold);
    }
    warmup_paused_.store(true, std::memory_order_release);
}

void LoadPipeline::CheckStarvationRecovery() noexcept {
    if (!warmup_paused_.load(std::memory_order_relaxed) || PendingSubmissions() > kPipelineResumeThreshold) {
        return;
    }
    warmup_paused_.store(false, std::memory_order_release);
    starvation_warned_.store(false, std::memory_order_relaxed);
    core::Log(core::LogLevel::Info, "asset.pipeline", "饥饿恢复：Warmup 队列续跑（§5）");
}

bool LoadPipeline::EnqueueNode(Submission& slot, core::u16 node, core::u8 kind, PipelinePriority priority) noexcept {
    const WorkItem item{&slot, node, kind};
    const core::u32 w = next_worker_.fetch_add(1, std::memory_order_relaxed) % worker_count_;
    WorkerQueues& q = worker_queues_[w];
    core::MPSCQueue<WorkItem>* target = priority == PipelinePriority::PriorityHigh
                                            ? &q.high
                                            : (priority == PipelinePriority::Warmup ? &q.warmup : &q.normal);
    if (!target->BlockingPush(item)) { // 满载阻塞背压（有界 1024，THR-R03）；false = 关停态
        core::Log(core::LogLevel::Warn, "asset.pipeline", "工作项投递失败（关停态，不静默）");
        return false;
    }
    q.produced.fetch_add(1, std::memory_order_relaxed);
    slot.pendingItems.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// ---- [Game 提交点] 装配消费与再提交排水（LP-S2/LP-S6）----------------------------

void LoadPipeline::DrainRetryQueue() noexcept {
    // [Game 提交点] 帧界代执行（G-S2 投递语义收敛点）。去重判别与 gpu_assembly
    // D-GA-2 对齐：仅 Failed 态请求重走全链（首败武装恰 1 次——AS-5 retry_bits）；
    // Loading/Ready 态请求跳过（再败保持 Failed 不再提交——D-GA-2 双径）。
    RecordRef record{};
    while (retry_queue_.TryPop(record)) {
        if (registry_ == nullptr) {
            continue; // LP-S12 防御位：未启动无注册面承载，请求丢弃不处理
        }
        if (!record.IsValid() || registry_->ReadLoadState(record) != LoadState::Failed) {
            continue; // 去重位判别口径（LP-S6 注记）
        }
        const asset::Guid* guid = guid_by_record_.Find(record.index);
        if (guid == nullptr) {
            core::Log(core::LogLevel::Warn, "asset.pipeline", "再提交请求缺 guid 反查承载（record={}，不静默）",
                      record.index);
            continue;
        }
        SubmitRequest req;
        req.guid = *guid;
        req.flags = LoadFlags{};
        req.priority = PipelinePriority::PriorityHigh; // 重试插队（上传失败重试编排，§5）
        const core::Result<SubmitTicket> res = SubmitInternal(req, false, true);
        if (res.IsErr()) {
            core::Log(core::LogLevel::Warn, "asset.pipeline", "再提交入队失败 code={:#x}（不静默）", res.error);
        }
    }
}

core::u32 LoadPipeline::PollAssemblyBatch(GpuAssemblyMessage* out, core::u32 max) noexcept {
    KASSERT(out != nullptr || max == 0, "PollAssemblyBatch out 缺失（max={}）", max);
    if (max == 0) {
        return 0;
    }
    DrainRetryQueue();         // LP-S6：再提交通道 [Game 提交点] 帧界代执行
    CheckStarvationRecovery(); // 恢复自动续跑（§5）
    const core::u64 start = core::CpuTick();
    core::u32 count = 0;
    while (count < max) {
        GpuAssemblyMessage msg;
        if (!assembly_.TryPop(msg)) {
            break; // 队列空：超额留队语义天然满足（进度不回退，§4）
        }
        assembly_consumed_.fetch_add(1, std::memory_order_relaxed);
        registry_->SetType(msg.record, msg.type); // 写侧 AS-3 [Game] 面归位（registry §4）
        out[count] = std::move(msg);
        ++count;
        if (core::CpuTickToSeconds(core::CpuTick() - start) * 1000.0 >= kAssemblyBudgetMs) {
            break; // 1ms 硬截断，剩余留队下帧（P-3 方案 A）
        }
    }
    return count;
}

core::u32 LoadPipeline::PollBatchTrampoline(GpuAssemblyMessage* out, core::u32 max, void* user_data) noexcept {
    auto* self = static_cast<LoadPipeline*>(user_data);
    KASSERT(self != nullptr, "PollBatchTrampoline user_data 缺失（AS-11 Init 接线缺陷）");
    return self != nullptr ? self->PollAssemblyBatch(out, max) : 0;
}

void LoadPipeline::RetryResubmitTrampoline(RecordRef record, void* user_data) noexcept {
    // 【LP-S6 线程契约注记（主会话注入义务，2026-12-02）】
    //   线程契约：[RAHI 回调线程] 可调 = 投递语义（仅入队请求，零 registry 写面、
    //   零阻塞等待）；实际再提交于 [Game 提交点] 帧界代执行（PollAssemblyBatch
    //   入口排水——AS-3 内部链含 [Game] 单写者面，不可回调线程直调，G-S2 口径）。
    //   去重判别口径（与 gpu_assembly D-GA-2 对齐）：首败武装恰 1 次再提交（AS-5
    //   retry_bits 单次武装后置位）；本叶排水时仅 Failed 态请求执行 Failed→Loading
    //   翻转 + 全链重走；Loading/Ready 态请求跳过——再败保持 Failed 不再提交
    //   （D-GA-2 双径 + registry「failure 此后不可变」冻结契约双锚）。
    auto* self = static_cast<LoadPipeline*>(user_data);
    KASSERT(self != nullptr, "RetryResubmitTrampoline user_data 缺失（AS-11 Init 接线缺陷）");
    if (self == nullptr) {
        core::Log(core::LogLevel::Error, "asset.pipeline", "再提交通道 user_data 缺失（请求丢弃）");
        return;
    }
    if (!self->retry_queue_.TryPush(record)) {
        core::Log(core::LogLevel::Warn, "asset.pipeline", "再提交请求队列满载（容量={}），请求丢弃不静默",
                  kPipelineRetryQueueCapacity);
    }
}

// ---- [IO] 执行段（THR-R04：产物经装配消息交主线程；禁触 ECS/Renderer）------------

void LoadPipeline::IoWorkerMain(core::u32 index) noexcept {
    core::platform_detail::MarkCurrentThreadAsIO(); // THR-R04 登记入口（platform §2.9 接缝）
    core::FrameArena scratch;
    const bool scratch_ok = scratch.Init(kPipelineIoScratchBytes); // 逐任务 Reset（MEM-R02 帧界口径）
    WorkerQueues& q = worker_queues_[index];
    for (;;) {
        core::platform_detail::IoChannelPump(kIoChannelPumpEntries); // §2.9 统一 IO 投递通道泵
                                                                     //（C-ARB-6：Asset IO 线程驱动）
        WorkItem item{};
        if (PopWork(q, item)) {
            if (scratch_ok) {
                scratch.Reset();
            }
            ProcessItem(item, scratch_ok ? &scratch : nullptr);
            FinishItem(item.slot);
            continue;
        }
        if (stopping_.load(std::memory_order_acquire)) {
            break; // 停产：退出前自排残项（LP-S11，见下方自排段）
        }
        std::this_thread::sleep_for(std::chrono::microseconds(kIoWorkerIdleSleepUs)); // 有界空闲退避
    }
    // LP-S11 关停自排残：MPSC 消费端绑定的队列，排残必须由绑定线程自清（主线程
    // 跨线程 TryPop 在 DEBUG 必 abort）。残项仅计数丢弃、不触 ProcessItem（其槽位
    // 取消终态由 PipelineDrainAndStop 在途槽位遍历 FinalizeChain 承载）；置 stopping_
    // 后零新增投递（SubmitInternal 已被 started_=false 拒绝），排空收敛有界。
    core::u32 dropped = 0;
    WorkItem drain{};
    while (q.high.TryPop(drain) || q.normal.TryPop(drain) || q.warmup.TryPop(drain)) {
        ++dropped;
    }
    dropped_by_workers_.fetch_add(dropped, std::memory_order_relaxed);
    if (scratch_ok) {
        scratch.Shutdown();
    }
    alive_workers_.fetch_sub(1, std::memory_order_acq_rel);
}

bool LoadPipeline::PopWork(WorkerQueues& queues, WorkItem& out) noexcept {
    core::MPSCQueue<WorkItem>* order[3] = {&queues.high, &queues.normal, &queues.warmup};
    for (core::u32 k = 0; k < 3; ++k) {
        if (k == 2 && warmup_paused_.load(std::memory_order_relaxed)) {
            continue; // Warmup 降级暂停（§5；PriorityHigh/Normal 出队序 = 插队承载）
        }
        if (order[k]->TryPop(out)) {
            queues.consumed.fetch_add(1, std::memory_order_relaxed);
            CheckStarvationRecovery(); // 恢复后自动续跑（§5）
            return true;
        }
    }
    return false;
}

bool LoadPipeline::ShouldAbort(const Submission& slot, core::u16 node) const noexcept {
    return stopping_.load(std::memory_order_acquire) || slot.cancelled.load(std::memory_order_relaxed) ||
           slot.nodeCancel[node].load(std::memory_order_relaxed);
}

void LoadPipeline::ProcessItem(const WorkItem& item, core::FrameArena* scratch) noexcept {
    Submission& slot = *item.slot;
    if (ShouldAbort(slot, item.node)) {
        if (slot.cancelled.load(std::memory_order_relaxed) || stopping_.load(std::memory_order_acquire)) {
            FinalizeChain(slot, kErrorAssetCancelled, "关停/取消：未完成整链标 Cancelled（ASSET-R04）");
        }
        return; // 节点取消位命中：失败已随链传播（FailNode），仅归还
    }
    if (item.kind == kItemChunked) {
        ProcessChunked(slot, item.node, scratch);
    } else {
        ProcessSingle(slot, item.node, scratch); // ST-D-R2=A：普通资产整读路径
    }
}

void LoadPipeline::FailNode(Submission& slot, core::u16 node, core::ErrorCode code, std::string_view ctx) noexcept {
    // 失败传播（P-5 方案 A 即时传播）：故障节点自身失败码 = 最深失败码，沿 DFS 逆边
    // （parent 链）向依赖者广播同一原因链（保留最深失败码，§4/§5）。
    const std::lock_guard<std::mutex> guard(publish_mutex_);
    PublishAndFlip(slot.nodes[node], code, ctx);
    for (core::u16 anc = slot.nodeParents[node]; anc != kNoParent && anc < slot.nodeCount;
         anc = slot.nodeParents[anc]) {
        slot.nodeCancel[anc].store(1, std::memory_order_relaxed); // 依赖者在途工作项失效
        PublishAndFlip(slot.nodes[anc], code, ctx);
    }
}

bool LoadPipeline::PublishAssemblyMessage(Submission& slot, GpuAssemblyMessage&& msg) noexcept {
    // ③ [IO→MPSC] 装配消息投递（§4 时序）：满载阻塞背压（有界 1024，THR-R03）。
    if (stopping_.load(std::memory_order_acquire) || slot.cancelled.load(std::memory_order_relaxed)) {
        FinalizeChain(slot, kErrorAssetCancelled, "关停/取消：未完成整链标 Cancelled（ASSET-R04）");
        return false; // msg 析构释放解码产物（所有权不跨关停泄漏）
    }
    if (!assembly_.BlockingPush(std::move(msg))) {
        core::Log(core::LogLevel::Warn, "asset.pipeline", "装配消息投递失败（关停态，不静默）");
        return false;
    }
    assembly_produced_.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool LoadPipeline::DecodeAndPublish(Submission& slot, core::u16 node, core::u32 schema_id, core::u32 version,
                                    core::OwnedBuffer&& blob, core::FrameArena* scratch) noexcept {
    // 迁移链（AS-7）→ loader 解码（Hook [IO]）→ 装配投递（§4 时序 ②~③ 共享段）。
    const ResourceTypeId type = ResolveType(schema_id);
    if (type == kResourceTypeInvalid) {
        FailNode(slot, node, kErrorAssetVersionMismatch, "schemaId 未登记类型绑定（AS-11 桥接缝，LP-S3）");
        return false;
    }
    slot.typeId = type;
    const core::Result<core::OwnedBuffer> migrated = RunMigrationChain(schema_id, version, std::move(blob));
    if (migrated.IsErr()) {
        FailNode(slot, node, migrated.error, "迁移链终态原样上抛（AS-7，不静默降级）");
        return false;
    }
    const ResourceTypeDesc* desc = registry_->LookupTypeDesc(type); // LP-S8 口径缝（头注）
    if (desc == nullptr || desc->loader == nullptr) {
        FailNode(slot, node, kErrorAssetDecodeFailed, "loader 钩子缺失（类型注册面缺陷）");
        return false;
    }
    const DecodeContext ctx{std::span<const core::u8>{migrated.value.data, migrated.value.size}, slot.flags, scratch};
    DecodeResult res = desc->loader(ctx); // Hook [IO]（asset_type_hooks.h 契约）
    if (!res.errorCtx.IsEmpty()) {
        core::Log(core::LogLevel::Error, "asset.pipeline", "解码失败 ctx={}（原始上下文透传）", res.errorCtx.View());
        FailNode(slot, node, kErrorAssetDecodeFailed, res.errorCtx.View()); // 原始错误上下文透传（§5）
        return false;
    }
    GpuAssemblyMessage msg;
    msg.record = slot.nodes[node];
    msg.type = type;
    msg.cpuBlob = std::move(res.cpuBlob); // 解码产物一次性移交（§3 所有权链）
    msg.flags = slot.flags;
    msg.scratch = nullptr;                // LP-S1：IO 绑定 arena 禁跨线程移交
    return PublishAssemblyMessage(slot, std::move(msg));
}

void LoadPipeline::ProcessSingle(Submission& slot, core::u16 node, core::FrameArena* scratch) noexcept {
    // ② [IO] 读包 → hash 校验（AS-9 内建，CorruptData 分流）→ 迁移 → 解码 → ③ 投递。
    core::Result<core::OwnedBuffer> blob = ReadAssetBlob(manifest_, slot.nodeGuids[node]); // [IO] AS-9
    if (blob.IsErr()) {
        FailNode(slot, node, blob.error, "ReadAssetBlob 失败（AS-9 读包/hash 校验分流）");
        return;
    }
    core::u32 schema_id = 0;
    core::u32 version = 0;
    if (!TryParseAssetHeader(std::span<const core::u8>{blob.value.data, blob.value.size}, schema_id, version)) {
        FailNode(slot, node, kErrorAssetVersionMismatch, "资产头缺失/魔数未登记（§4 泛化分流）");
        return;
    }
    slot.schemaId = schema_id;
    slot.version = version;
    (void)DecodeAndPublish(slot, node, schema_id, version, std::move(blob.value), scratch);
}

void LoadPipeline::ProcessChunked(Submission& slot, core::u16 node, core::FrameArena* scratch) noexcept {
    // 分块渐进路径（ST-D-R2=A；P-4 方案 A 串行逐块；LP-S9 粒度缝）：块表解析 →
    // 块序列逐块走 读块→迁移→解码→装配（渐进）→ 全块完成 = Ready（进度仅轮询可见）。
    const core::Result<BlockTable> table = ResolveBlockTable(manifest_, slot.nodeGuids[node]); // [IO] AS-9
    if (table.IsErr()) {
        FailNode(slot, node, table.error, table.error == kErrorAssetNotChunked ? "非分块形态（W-A2 决议 A 原因链）"
                                                                               : "块表解析失败（块表缺失/损坏）");
        return;
    }
    if (table.value.count == 0 || table.value.blocks == nullptr) {
        FailNode(slot, node, kErrorAssetCorruptData, "空块表（声明分块但块表损坏，§4 分流）");
        return;
    }
    slot.blockTotal = static_cast<core::u32>(table.value.count);
    for (core::u64 i = 0; i < table.value.count; ++i) {
        if (ShouldAbort(slot, node)) {
            FinalizeChain(slot, kErrorAssetCancelled, "关停/取消：未完成整链标 Cancelled（ASSET-R04）");
            return;
        }
        core::Result<core::OwnedBuffer> block = ReadBlock(manifest_, table.value.blocks[i]); // [IO]
        if (block.IsErr()) {
            FailNode(slot, node, block.error, "块读取/checksum 失败（AS-9 CorruptData 分流）");
            return;
        }
        if (i == 0) { // 首块头解析 → schema/版本/类型绑定（LP-S9）
            core::u32 schema_id = 0;
            core::u32 version = 0;
            if (!TryParseAssetHeader(std::span<const core::u8>{block.value.data, block.value.size}, schema_id,
                                     version)) {
                FailNode(slot, node, kErrorAssetCorruptData, "首块头缺失/魔数未登记（块表损坏语义）");
                return;
            }
            slot.schemaId = schema_id;
            slot.version = version;
        }
        if (!DecodeAndPublish(slot, node, slot.schemaId, slot.version, std::move(block.value), scratch)) {
            return; // 关停/取消：产物已随链终态收敛
        }
        slot.blockCursor = static_cast<core::u32>(i + 1); // 渐进游标单调不回退（P-4 A）
    }
}

void LoadPipeline::FinishItem(Submission* slot) noexcept {
    if (slot->pendingItems.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        ReleaseSlot(slot); // 依赖图快照随提交完成释放（§3 生命周期）
    }
}

ResourceTypeId LoadPipeline::ResolveType(core::u32 schema_id) const noexcept {
    for (const LoadPipelineSchemaBinding& b : schema_bindings_) {
        if (b.schemaId == schema_id) {
            return b.typeId;
        }
    }
    return kResourceTypeInvalid;
}

bool LoadPipeline::TryParseAssetHeader(std::span<const core::u8> blob, core::u32& schema_id,
                                       core::u32& version) noexcept {
    if (blob.size() < sizeof(VersionedAssetHeader)) {
        return false;
    }
    VersionedAssetHeader header{};
    std::memcpy(&header, blob.data(), sizeof(header)); // 非对齐安全（trivially copyable，MEM-R08）
    const bool known = header.magic == kKtexMagic || header.magic == kKmeshMagic ||
                       header.magic == kKmatMagic || header.magic == kKanimMagic;
    if (!known) {
        return false;
    }
    schema_id = header.schemaId;
    version = header.version;
    return true;
}

void LoadPipeline::DrainAssemblyResidual(core::u32& dropped) noexcept {
    GpuAssemblyMessage msg;
    while (assembly_.TryPop(msg)) {
        assembly_consumed_.fetch_add(1, std::memory_order_relaxed);
        ++dropped; // CPU 残余清点（msg 析构释放解码产物——§4.4）
    }
}

} // namespace engine::asset
