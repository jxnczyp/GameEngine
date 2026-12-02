// =============================================================================
// Asset/gpu_assembly 叶（AS-5 GPU 装配面）实现
// 详设路径：docs/asset/gpu_assembly_detailed_design.md（v1.0 冻结；唯一真值）
// 线程：编排面 [Game]；上传完成/失败编排 [RAHI 回调线程]（翻转经 AS-2 原子 CAS，
//       AssetLoaded 发布转投 [Game] 队列——详设 §9 GA-5 方案 A）；钩子调用 [Game]
//       （线程契约逐字对齐 asset_type_hooks.h）。
// 内存：MEM-R01 全量 Tag=Asset；MEM-R05 装配路径稳态零堆分配（槽位池 Init 预分配
//       固化、批暂存走 FrameArena）；GPU-R05 分块 ≤16MB（rahi::kUploadMaxChunkBytes）。
// =============================================================================
#include "asset/gpu_assembly.hpp"

#include <cstdio>
#include <cstring>
#include <memory>

namespace engine::asset {

namespace {

constexpr double kAssemblyBudgetMs = 1.0; // ASSET-R06/PERF-R04（§6 计费口径 = GA-4 方案 A）
constexpr core::u32 kConsecutiveOverBudgetWarn = 2;

} // namespace

// ---- 生命周期（详设 §4 初始化/销毁行）------------------------------------------

core::ErrorCode GpuAssembly::Init(const GpuAssemblyConfig& config) {
    KASSERT(config.registry != nullptr, "GpuAssembly::Init Registry 缺失（AS-2 写面必需）");
    KASSERT(config.max_in_flight > 0, "GpuAssembly::Init max_in_flight 非法");
    if (config.registry == nullptr || config.max_in_flight == 0) {
        return kErrorAssetInvalidParam; // 装配缺陷不静默（API-R04）
    }
    registry_ = config.registry;
    device_ = config.device;
    poll_batch_ = config.poll_batch;
    poll_user_data_ = config.poll_user_data;
    retry_resubmit_ = config.retry_resubmit;
    retry_user_data_ = config.retry_user_data;
    kick_eviction_ = config.kick_eviction;
    kick_user_data_ = config.kick_user_data;
    max_in_flight_ = config.max_in_flight;

    // 槽位池一次性预分配（§3 自有数据；容量固化 → 槽位指针稳定，可安全入回调 userData）
    if (!entries_.Reserve(max_in_flight_) || !pending_.Reserve(max_in_flight_) ||
        !free_slots_.Reserve(max_in_flight_)) {
        return kErrorAssetOutOfMemory;
    }
    // 【D-G6】entries_ 槽位实体构造（主会话直修 2026-12-02，t02 首执行暴露）：Reserve
    // 仅扩容不增 Size——AcquireInFlight 经 free_slots_ 弹槽后 entries_[slot] 索引
    // 空 Size 容器（KASSERT index 0 size 0）。槽位池 = 固化 Size 的实体数组，Init 期
    // 默认构造满员（in_use=false 起步），Shutdown 复位复用。
    for (core::u32 i = 0; i < max_in_flight_; ++i) {
        if (!entries_.Push(InFlightEntry{})) { // 默认成员初始化（in_use=false/owner=nullptr）
            return kErrorAssetOutOfMemory;
        }
    }
    for (core::u32 i = max_in_flight_; i > 0; --i) { free_slots_.Push(i - 1); } // 空闲链：尾弹出槽位复用

    asset_loaded_event_id_ = core::RegisterEvent(kAssetLoadedEventName); // [Game]（仅装配期）
    if (asset_loaded_event_id_ == core::kInvalidEventId) {
        return kErrorAssetInvalidParam; // eventbus 未初始化（Init 时序违例，不静默）
    }
    consecutive_over_budget_ = 0;
    return core::kErrorOk;
}

void GpuAssembly::Shutdown() noexcept {
    {
        const std::lock_guard<std::mutex> guard(mutex_);
        for (core::u64 i = 0; i < entries_.Size(); ++i) {
            entries_[i].in_use = false; // 在途登记清空（§4 销毁行）；其后到达的回调按
        }                               // in_use=false 静默丢弃（§5 关停行，不崩溃）
        free_slots_.Clear();
        for (core::u32 i = max_in_flight_; i > 0; --i) { free_slots_.Push(i - 1); }
        pending_.Clear(); // 未发布完成项丢弃（Record 已由管线关停标 Cancelled/Failed）
    }
    retry_bits_.Clear(); // 重试去重位随 Record 终态清空（§3）
}

GpuAssembly::~GpuAssembly() {
    Shutdown(); // 幂等兜底
}

// ---- 每帧装配编排（详设 §4.2 装配段）-------------------------------------------

AssemblyConsumeReport GpuAssembly::ProcessAssemblyBudget(const GpuAssemblyFrameCtx& frame_ctx) {
    const core::u64 t0 = core::CpuTick();
    core::u32 consumed = 0;
    frame_publish_count_ = 0; // 帧界复位（载荷环覆盖检测，D-G3 裁定承载）

    DrainPendingReady(); // 先排水回调积累的完成项（[Game] 写面 + 发布）

    if (poll_batch_ == nullptr || frame_ctx.frame == nullptr) {
        core::Log(core::LogLevel::Warn, "asset.gpu_assembly",
                  "AS-3 桥接或 FrameArena 缺失——本帧装配顺延（不静默，MEM-R02 帧界约束）");
    } else {
        void* stage_mem = frame_ctx.frame->Alloc(
            sizeof(GpuAssemblyMessage) * kGpuAssemblyMaxCommitBatch, alignof(GpuAssemblyMessage));
        if (stage_mem == nullptr) {
            core::Log(core::LogLevel::Warn, "asset.gpu_assembly", "帧暂存分配失败——本帧装配顺延（进度不回退，§5）");
        } else {
            auto* batch = static_cast<GpuAssemblyMessage*>(stage_mem);
            for (core::u32 i = 0; i < kGpuAssemblyMaxCommitBatch; ++i) {
                std::construct_at(batch + i); // construct_at 返回指针——经指针使用（陷阱 #3）
            }
            const core::u32 count = poll_batch_(batch, kGpuAssemblyMaxCommitBatch, poll_user_data_);
            for (core::u32 i = 0; i < count; ++i) {
                const core::ErrorCode err = AssemblyCommitOne(batch[i]); // 逐条编排（详设 §4.2）
                if (err != core::kErrorOk) {
                    core::Log(core::LogLevel::Warn, "asset.gpu_assembly",
                              "装配消息消费失败（code={:#x}，链入失败传播不静默）", err);
                }
                std::destroy_at(batch + i); // 未移交的 cpuBlob 所有权安全回收
            }
            for (core::u32 i = count; i < kGpuAssemblyMaxCommitBatch; ++i) {
                std::destroy_at(batch + i); // 未填充槽位兜底析构
            }
            consumed = count;
        }
    }

    AssemblyConsumeReport report{};
    report.consumed = consumed;
    report.assemblyMs = core::CpuTickToSeconds(core::CpuTick() - t0) * 1000.0;
    if (report.assemblyMs > kAssemblyBudgetMs) {
        ++consecutive_over_budget_;
        if (consecutive_over_budget_ >= kConsecutiveOverBudgetWarn) {
            core::Log(core::LogLevel::Warn, "asset.gpu_assembly",
                      "装配主线程等待 {:.3f}ms 超 1ms 预算（连续 {} 帧）——PERF-R04 告警流程",
                      report.assemblyMs, consecutive_over_budget_);
        }
    } else {
        consecutive_over_budget_ = 0;
    }
    return report;
}

// ---- 单消息编排（详设 §2/§4.2）-------------------------------------------------

core::ErrorCode GpuAssembly::AssemblyCommitOne(GpuAssemblyMessage& message) {
    if (!message.record.IsValid()) { return kErrorAssetStateConflict; } // 失效票据（O(1) 校验，零分配）
    const LoadState state = registry_->ReadLoadState(message.record);
    if (state == LoadState::Failed) {
        // 重试再提交链（§4 失败行）：Failed → Loading 重入（PublishFailure 已发布不可变）
        const core::ErrorCode rearm = registry_->Transition(message.record, LoadState::Failed, LoadState::Loading);
        if (rearm != core::kErrorOk) {
            return rearm; // Conflict：关停/驱逐竞争，顺延丢弃
        }
    } else if (state != LoadState::Loading) {
        return kErrorAssetStateConflict; // Ready/Evicting/Unloaded：重复/非法提交丢弃（§5）
    }

    if (IsCpuOnlyPassthrough(message.type)) {
        return CommitCpuOnly(message); // T-1 直通（§5 结论，零新增机制）
    }

    ResourceTypeDesc* desc = registry_->LookupTypeDesc(message.type);
    if (desc == nullptr || desc->gpuAssembler == nullptr) {
        // GA-1 歧义组合（非 0.0 份额 + 空 assembler）= 类型装配配置缺陷：失败行不静默
        return PublishHookFailure(message.record, "gpuAssembler 钩子缺失（类型装配配置缺陷）");
    }

    registry_->SetCpuBlob(message.record, std::move(message.cpuBlob)); // 解码产物一次性移交（§3）
    const DecodeContext hook_ctx{registry_->ViewCpuBlob(message.record), message.flags, message.scratch};
    GpuAssemblyHookOutput hook_out{};
    desc->gpuAssembler(hook_ctx, &hook_out); // [Game] 钩子调用（线程契约逐字对齐）
    if (hook_out.errorCtx.IsEmpty() && hook_out.handleCount == 0) {
        hook_out.errorCtx.Set("gpuAssembler 零句柄产出（钩子契约违例）");
    }
    if (!hook_out.errorCtx.IsEmpty()) {
        return PublishHookFailure(message.record, hook_out.errorCtx.View()); // §5 钩子失败行（链入 AS-3 失败传播）
    }

    InFlightEntry* entry = nullptr;
    {
        const std::lock_guard<std::mutex> guard(mutex_);
        entry = AcquireInFlight();
        if (entry != nullptr) {
            entry->in_use = true;
            entry->owner = this; // D-G5：静态 trampoline 实例反查位
            entry->record = message.record;
            entry->type = message.type;
            entry->ticket = registry_->AllocErasedHandle(message.record); // [Game]（GA-2 方案 A 事件载荷票据）
            entry->handleCount = hook_out.handleCount;
            std::memcpy(entry->gpuHandles, hook_out.gpuHandles, sizeof(core::u64) * hook_out.handleCount);
        }
    }
    if (entry == nullptr) { return PublishHookFailure(message.record, "上传在途登记表耗尽（max_in_flight 不足）"); }

    rahi::UploadDesc upload = hook_out.upload;
    upload.srcData = registry_->ViewCpuBlob(message.record); // 上传源数据 = 解码产物（§3）
    const core::ErrorCode err = EnqueueAndArmUpload(message.record, upload);
    if (err != core::kErrorOk) {
        OnUploadFailed(message.record, err); // 排队失败视同上传失败（OOM/队满同径，§5）
        return kErrorAssetUploadFailed; // 【D-GA-7】提交面统一资产域失败码（主会话裁定 2026-12-02，t08/t08b/t10 暴露）：PublishFailure{UploadFailed} 是失败事实唯一资产域承载，RAHI 原始码仅诊断（OnUploadFailed 参数 + Log，不静默）不跨域直传
    }
    return core::kErrorOk;
}

// ---- CPU-only 直通（T-1 表达位，详设 §5 结论①②）--------------------------------

bool GpuAssembly::IsCpuOnlyPassthrough(ResourceTypeId type_id) {
    const ResourceTypeDesc* desc = registry_->LookupTypeDesc(type_id); // [Game] Hook 指针读面
    return desc != nullptr && desc->gpuAssembler == nullptr &&
           registry_->LookupTypeShare(type_id) == 0.0f; // 双条件数据驱动（GA-1 方案 A）
}

core::ErrorCode GpuAssembly::CommitCpuOnly(GpuAssemblyMessage& message) {
    if (!message.record.IsValid()) {
        return kErrorAssetStateConflict;
    }
    registry_->SetCpuBlob(message.record, std::move(message.cpuBlob)); // 解码产物落 Record.cpuBlob（无 gpuHandles 写入）
    const ErasedLoadHandle ticket = registry_->AllocErasedHandle(message.record); // [Game]
    const core::ErrorCode err = registry_->Transition(message.record, LoadState::Loading, LoadState::Ready);
    if (err != core::kErrorOk) {
        return err; // CAS 丢弃（关停/驱逐竞争，§5）
    }
    {
        const std::lock_guard<std::mutex> guard(mutex_);
        retry_bits_.Remove(RetryKey(message.record)); // 重试链成功终态清位（§3）
    }
    PublishAssetLoaded(ticket); // 统一发布点（不因直通分叉）
    return core::kErrorOk;
}

// ---- 上传编排（详设 §2 上传段；GPU-R05 分块）------------------------------------

core::ErrorCode GpuAssembly::EnqueueAndArmUpload(RecordRef record, const rahi::UploadDesc& upload) {
    if (device_ == nullptr) {
        return rahi::kErrorRhiInvalidHandle; // RAHI 通道未桥接（Init 装配缺陷，经失败行不静默）
    }
    InFlightEntry* entry = nullptr;
    {
        const std::lock_guard<std::mutex> guard(mutex_);
        entry = FindInFlight(record);
    }
    if (entry == nullptr) {
        return kErrorAssetStateConflict; // 未登记（提交编排违例）
    }

    const std::span<const core::u8> src = upload.srcData;
    const core::u64 chunk_bytes = rahi::kUploadMaxChunkBytes; // GPU-R05 单块 ≤16MB
    const core::u32 chunks =
        src.empty() ? 1u : static_cast<core::u32>((src.size() + chunk_bytes - 1) / chunk_bytes);
    {
        const std::lock_guard<std::mutex> guard(mutex_);
        entry->pendingChunks = chunks; // 先武装计数（回调可早于剩余块入队到达）
    }

    rahi::UploadDesc chunk = upload;
    chunk.onComplete = &GpuAssembly::UploadTrampoline;
    chunk.userData = entry; // 槽位指针稳定（Init 预分配固化，不迁移）
    core::u64 offset = 0;
    for (core::u32 i = 0; i < chunks; ++i) {
        const core::u64 len = (chunk_bytes < src.size() - offset) ? chunk_bytes : (src.size() - offset);
        chunk.srcData = src.empty() ? src : src.subspan(offset, len);
        const core::Result<rahi::UploadTicket> queued = rahi::EnqueueUpload(device_, chunk); // 入队即拷贝（§3.3）
        if (queued.IsErr()) {
            OnUploadFailed(record, queued.error); // §5 上传失败行（OOM/队满/参数非法同径）
            return queued.error;
        }
        if (i == 0) {
            const std::lock_guard<std::mutex> guard(mutex_);
            if (entry->in_use) {
                entry->firstTicket = queued.value; // 首块票据登记（诊断位）
            }
        }
        offset += len;
    }
    return core::kErrorOk;
}

void GpuAssembly::UploadTrampoline(rahi::UploadTicket ticket, core::ErrorCode result, void* user_data) noexcept {
    (void)ticket; // 票据↔条目由 userData 配对承载（槽位指针稳定 + in_use 校验）
    auto* entry = static_cast<InFlightEntry*>(user_data);
    if (entry == nullptr || !entry->in_use || entry->owner == nullptr) {
        return; // 关停/未知票据：静默丢弃（§5 关停行"回调到达 CAS 不匹配"，不崩溃）
    }
    const RecordRef record = entry->record;
    if (result == core::kErrorOk) {
        bool done = false;
        {
            const std::lock_guard<std::mutex> guard(entry->owner->mutex_);
            if (entry->in_use && entry->pendingChunks > 0 && --entry->pendingChunks == 0) {
                done = true; // 末块完成
            }
        }
        if (done) {
            entry->owner->OnUploadComplete(record); // §4 上传完成行
        }
        return;
    }
    entry->owner->OnUploadFailed(record, result); // 任一块失败 → §5 失败行
}

void GpuAssembly::OnUploadComplete(RecordRef record) {
    PendingReady item{};
    {
        const std::lock_guard<std::mutex> guard(mutex_);
        InFlightEntry* entry = FindInFlight(record);
        if (entry == nullptr) {
            return; // 关停/CAS 丢弃后到达：静默（§5）
        }
        item.record = entry->record;
        item.ticket = entry->ticket;
        item.handleCount = entry->handleCount;
        std::memcpy(item.gpuHandles, entry->gpuHandles, sizeof(core::u64) * entry->handleCount);
        ReleaseInFlight(entry); // 登记销毁先行（D-GA-1 契约序：登记销毁 → Ready 翻转 → 转投）
        retry_bits_.Remove(RetryKey(record)); // 成功 → 重试去重位清除（§3 随终态清除）
    }
    // D-GA-1 翻转先行：CAS 成功才转投；失败（驱逐/失效票据竞争）不 Push，D-G4 承接（AS-11 对账）
    if (registry_->Transition(record, LoadState::Loading, LoadState::Ready) != core::kErrorOk) {
        core::Log(core::LogLevel::Warn, "asset.gpu_assembly",
                  "上传完成翻转失败（驱逐/失效票据竞争）——句柄账本丢弃（D-G4，不静默）");
        return;
    }
    {
        const std::lock_guard<std::mutex> guard(mutex_);
        if (!pending_.Push(item)) { // 翻转成功后转投（GA-5 方案 A：[Game] 帧界排水执行）
            core::Log(core::LogLevel::Warn, "asset.gpu_assembly", "待发布队列推入失败——句柄账本丢弃（D-G4，不静默）");
        }
    }
}

void GpuAssembly::OnUploadFailed(RecordRef record, core::ErrorCode rahi_error) {
    {
        const std::lock_guard<std::mutex> guard(mutex_);
        InFlightEntry* entry = FindInFlight(record);
        if (entry != nullptr) {
            ReleaseInFlight(entry); // 登记随失败销毁（§3）；句柄值丢弃（RAHI 资源账本归 AS-4 evictor）
        }
    }
    if (registry_->ReadLoadState(record) == LoadState::Unloaded) {
        return; // 失效票据（关停/驱逐后代际失效）：静默丢弃（§5 关停行）
    }
    // D-GA-2 重试链上下文判别（判别源 = 重试去重位）：位已置 ⇒ 再提交通道的二次失败
    bool already_retried = false;
    {
        const std::lock_guard<std::mutex> guard(mutex_);
        already_retried = retry_bits_.Find(RetryKey(record)) != nullptr;
    }
    if (already_retried) {
        // 再败（D-GA-2 裁定 3）：跳过 PublishFailure（registry「此后不可变」冻结契约）；
        // 仅 Failed 翻转（failure_published 已置位，配对守卫满足）+ Error 不静默（API-R04）；
        // 不再 Kick、不再武装重试（重试恰 1 次；详设 §4 行 91「再失败保持 Failed{UploadFailed}」逐字）
        if (registry_->Transition(record, LoadState::Loading, LoadState::Failed) != core::kErrorOk) {
            core::Log(core::LogLevel::Warn, "asset.gpu_assembly", "二次失败翻转未生效（CAS 丢弃语义，不静默）");
        }
        core::Log(core::LogLevel::Error, "asset.gpu_assembly",
                  "上传重试二次失败（rahi={:#x}）——保持 Failed{{UploadFailed}} 首发布语义（D-GA-2）", rahi_error);
        return;
    }
    // 首败（D-GA-2 裁定 2）：现行链保持——PublishFailure 先行（Transition to==Failed 顺序契约，registry §2）
    FailureInfo info{};
    info.code = kErrorAssetUploadFailed;
    char text[160];
    std::snprintf(text, sizeof(text), "UploadFailed: rahi=0x%08X（驱逐一轮+AS-3 再提交 1 次）",
                  static_cast<core::u32>(rahi_error));
    info.message.Set(text);
    registry_->PublishFailure(record, info); // 原因链不静默（API-R04）
    if (registry_->Transition(record, LoadState::Loading, LoadState::Failed) != core::kErrorOk) {
        core::Log(core::LogLevel::Warn, "asset.gpu_assembly", "失败翻转未生效（CAS 丢弃语义，不静默）");
    }
    if (kick_eviction_ != nullptr) {
        kick_eviction_(kick_user_data_); // AS-4 投递语义（[Game] 帧界代执行，§4 失败行）
    }
    {
        const std::lock_guard<std::mutex> guard(mutex_);
        retry_bits_.Insert(RetryKey(record), 1); // 武装重试去重位（前置 Find 已排除已置位，必成功）
    }
    if (retry_resubmit_ != nullptr) {
        retry_resubmit_(record, retry_user_data_); // AS-3 再提交通道恰 1 次（投递语义，[Game] 帧界代执行）
    }
}

// ---- [Game] 排水与发布（GA-5 方案 A 转投承载）-----------------------------------

void GpuAssembly::DrainPendingReady() {
    for (;;) {
        PendingReady item{};
        {
            const std::lock_guard<std::mutex> guard(mutex_);
            if (pending_.Empty()) {
                return;
            }
            item = pending_[pending_.Size() - 1];
            pending_.Pop();
            retry_bits_.Remove(RetryKey(item.record)); // 终态清位（§3）
        }
        if (registry_->ReadLoadState(item.record) == LoadState::Ready) {
            registry_->WriteGpuHandles(item.record, // gpuHandles 落 Record（AS-2 写面 [Game]，写侧 AS-5）
                                       std::span<const core::u64>(item.gpuHandles, item.handleCount));
            PublishAssetLoaded(item.ticket); // AssetLoaded 唯一发布点（全模块唯一，§8 合规断言）
        }
        // 非 Ready（CAS 丢弃后到达/驱逐竞争）：静默丢弃（§5；RAHI 侧回收归帧尾队列）
    }
}

void GpuAssembly::PublishAssetLoaded(ErasedLoadHandle ticket) {
    // GA-2 方案 A：载荷 = 句柄票据（消费方经 ValidateErasedHandle 反查 Record）；环槽承载"发布者至帧末有效"契约
    if (frame_publish_count_ >= kGpuAssemblyPayloadRingSlots) {
        core::Log(core::LogLevel::Error, "asset.gpu_assembly", "AssetLoaded 载荷环溢出——覆盖未派发载荷（不静默）");
    }
    ErasedLoadHandle& slot = payload_ring_[frame_publish_count_ % kGpuAssemblyPayloadRingSlots];
    slot = ticket;
    core::Event event{};
    event.id = asset_loaded_event_id_;
    event.typeTag = kAssetLoadedEventTypeTag;
    event.payload = std::span<const core::u8>(reinterpret_cast<const core::u8*>(&slot), sizeof(ErasedLoadHandle));
    ++frame_publish_count_;
    core::Publish(event); // [Game]（同步广播；发布点全模块唯一——详设 §1.4/§8 合规断言）
}

core::ErrorCode GpuAssembly::PublishHookFailure(RecordRef record, std::string_view ctx_text) {
    FailureInfo info{};
    info.code = kErrorAssetDecodeFailed; // Core §7 终态锚定（asset_errors.h 0005 DecodeFailed；D-G2 升格终态）
    info.message.Set(ctx_text);
    registry_->PublishFailure(record, info); // 先发布（Transition to==Failed 顺序契约）
    const core::ErrorCode err = registry_->Transition(record, LoadState::Loading, LoadState::Failed);
    if (err != core::kErrorOk) {
        core::Log(core::LogLevel::Warn, "asset.gpu_assembly", "钩子失败翻转未生效（code={:#x}，CAS 丢弃语义）", err);
    }
    core::Log(core::LogLevel::Error, "asset.gpu_assembly", "gpuAssembler 钩子失败（{}）——原因链不静默", ctx_text);
    return info.code;
}

// ---- internal 工具（前置：mutex_ 持锁）------------------------------------------

auto GpuAssembly::FindInFlight(RecordRef record) noexcept -> InFlightEntry* {
    for (core::u64 i = 0; i < entries_.Size(); ++i) {
        InFlightEntry& candidate = entries_[i];
        if (candidate.in_use && candidate.record.index == record.index &&
            candidate.record.generation == record.generation) {
            return &candidate;
        }
    }
    return nullptr;
}

auto GpuAssembly::AcquireInFlight() noexcept -> InFlightEntry* {
    if (free_slots_.Empty()) {
        return nullptr;
    }
    const core::u32 slot = free_slots_[free_slots_.Size() - 1];
    free_slots_.Pop();
    return &entries_[slot];
}

void GpuAssembly::ReleaseInFlight(InFlightEntry* entry) noexcept {
    entry->in_use = false;
    free_slots_.Push(static_cast<core::u32>(entry - entries_.Data())); // 容量=容量池，必成功
}

core::u64 GpuAssembly::RetryKey(RecordRef record) noexcept {
    return (static_cast<core::u64>(record.index) << 32) | record.generation; // 代际入键（BumpGeneration 隔离旧位）
}

} // namespace engine::asset
