// =============================================================================
// Asset/eviction 叶（AS-4 LRU 驱逐与账本）· 实现（eviction.cpp）
// 详设路径：docs/asset/eviction_detailed_design.md（v1.0，冻结落卷 2026-11-29 批次 3）
// 契约锚点：详设 §2 公开 API 契约（签名逐字）/§3 数据模型与所有权/§4 关键时序
//           （§4.3 单资源驱逐全链）/§5 异常失败表（Pinned 全额/钩子失败重试/
//           Delta 不配对/悬垂节点）/§6 性能预算（检查 O(1)、选择摊还 O(1)/条、
//           快照 O(类型数) 零分配、分批上限隔离）。
// 宪法：ASSET-R03（只驱逐临时态）· MEM-R01/R04/R05/R06/R07 · THR-R01/R03 ·
//       API-R04（不静默）· A-ARB-7（分母常量单点 = asset/eviction.hpp）。
// 线程：账本累计 [Game 提交点] 多写者原子；时间轮/驱逐编排/重试 [Game 提交点]
//       单线程；快照账本读 [Any] 原子（arena 承载须在绑定线程）。
// 【D-1 撤销（2026-12-02 主会话裁定，t15 Phase C 50 轮上传 vs 驱逐 CAS 竞争实测
//       证伪「无观察者」前提——Bump 与终态翻转两步窗口内，持旧票据的外部观察者
//       （真实系统 = RAHI 上传完成回调线程的 Unloaded→Ready CAS，D-G4 同场景）可
//       成功翻转，随后 Bump 落地 → Record 终态 Ready 但 GPU 句柄已被钩子销毁，
//       契约危害非净效应等价）】恢复详设 §4.3 字面序：BumpGeneration 先行，经
//       registry R-S7 票据重铸缝 RevalidateByIndex 重铸票据后执行
//       Transition(Evicting→Unloaded)；窗口闭合 = Bump 先行后状态仍为 Evicting，
//       旧票据 Unloaded→Ready CAS 因代际失效 + 状态不匹配双重失败（双保险）。
// =============================================================================
#include "asset/eviction.hpp"

namespace engine::asset {

// ---- 构造/编排（详设 §4 Init/Shutdown）------------------------------------------

EvictionCoordinator::EvictionCoordinator(Registry& registry, core::FrameArena* staging_pool,
                                         core::u64 max_records, core::u32 max_types) noexcept
    : registry_(registry), staging_pool_(staging_pool),
      nodes_(core::MemTag::Asset, max_records),
      node_by_record_(core::MemTag::Asset, max_records),
      retry_stage_(core::MemTag::Asset, kEvictBatchPerFrame) {
    core::u32 cap = max_types;
    if (cap > kEvictionMaxTypes) {
        cap = kEvictionMaxTypes;
        core::Log(core::LogLevel::Warn, "asset.eviction", "账本槽位容量钳制至 {}（registry 类型容量同构）",
                  kEvictionMaxTypes);
    }
    type_capacity_ = cap;
    node_cap_ = max_records;
    if (max_records == 0) {
        core::Log(core::LogLevel::Warn, "asset.eviction", "时间轮容量 0——LRU 选择面停用（配置缺口，不静默）");
    } else if (!nodes_.Reserve(max_records)) { // 节点池一次预留（稳态 Push 零分配，MEM-R05）
        core::Log(core::LogLevel::Warn, "asset.eviction", "时间轮节点池预留失败——懒增长兜底（非稳态路径）");
    }
    if (!retry_stage_.Reserve(kEvictBatchPerFrame)) { // 暂缓面预留（每帧 ≤N 条）
        core::Log(core::LogLevel::Warn, "asset.eviction", "暂缓重试面预留失败——懒增长兜底（非稳态路径）");
    }
    for (core::u32 b = 0; b < kLruBucketCount; ++b) {
        bucket_head_[b] = kNodeNull;
        bucket_tail_[b] = kNodeNull;
    }
}

void EvictionCoordinator::FreezeLedgerSlots() noexcept { // [Game] §4：槽位冻结 + 份额缓存冻结
    for (core::u32 id = 1; id <= type_capacity_; ++id) {
        type_share_[id - 1u] = registry_.LookupTypeShare(id); // T-1 过滤判定源冻结
    }
    ledger_frozen_ = true;
}

void EvictionCoordinator::Shutdown() noexcept { // [Game]（AS-11 编排）§4 销毁时序
    const std::int64_t gpu = static_cast<std::int64_t>(gpu_total_.load(std::memory_order_acquire));
    const std::int64_t cpu = static_cast<std::int64_t>(cpu_total_.load(std::memory_order_acquire));
    if (gpu != 0 || cpu != 0) { // 对账差异 = Error 日志（不静默）；遍历清点复核归 AS-11 统计复核
        core::Log(core::LogLevel::Error, "asset.eviction",
                  "Shutdown 对账复核差异：gpuTotal={} cpuTotal={}（差异即 AS-11 统计复核数据源，§4）", gpu, cpu);
    } else {
        core::Log(core::LogLevel::Info, "asset.eviction", "Shutdown 账本清零复核通过（gpu=0 cpu=0）");
    }
    for (core::u32 i = 0; i < kEvictionMaxTypes; ++i) {
        gpu_by_type_[i].store(0, std::memory_order_release);
        type_share_[i] = 0.0f;
    }
    gpu_total_.store(0, std::memory_order_release);
    cpu_total_.store(0, std::memory_order_release);
    for (core::u32 b = 0; b < kLruBucketCount; ++b) {
        bucket_head_[b] = kNodeNull;
        bucket_tail_[b] = kNodeNull;
        bucket_count_[b] = 0;
    }
    node_by_record_.Clear();
    free_head_ = kNodeNull;
    nodes_.Clear(); // 时间轮节点随关停摘除（§3 生命周期）
    retry_stage_.Clear();
    ledger_frozen_ = false;
    last_frame_ = 0;
    retrying_ = false;
}

// ---- 账本累计（[Game 提交点] 多写者原子）----------------------------------------

void EvictionCoordinator::LedgerApplyGpuDelta(ResourceTypeId type_id, std::int64_t bytes) noexcept {
    if (type_id == kResourceTypeInvalid || type_id > type_capacity_) {
        core::Log(core::LogLevel::Warn, "asset.eviction",
                  "LedgerApplyGpuDelta 非法 typeId={}（capacity={}）——不入账（不静默）", type_id, type_capacity_);
        return;
    }
    // C++20：有符号→无符号转换 = 2 补码模 2^64（负增量回绕承载，读取侧还原）。
    const core::u64 raw = static_cast<core::u64>(bytes);
    gpu_by_type_[type_id - 1u].fetch_add(raw, std::memory_order_acq_rel);
    gpu_total_.fetch_add(raw, std::memory_order_acq_rel);
}

void EvictionCoordinator::LedgerApplyCpuDelta(std::int64_t bytes) noexcept {
    cpu_total_.fetch_add(static_cast<core::u64>(bytes), std::memory_order_acq_rel);
}

ResidencyStats EvictionCoordinator::LedgerSnapshot(core::FrameArena* arena) const noexcept {
    ResidencyStats s;
    const std::int64_t gpu_signed = static_cast<std::int64_t>(gpu_total_.load(std::memory_order_acquire));
    const std::int64_t cpu_signed = static_cast<std::int64_t>(cpu_total_.load(std::memory_order_acquire));
    // Delta 不配对（累计负值）→ 保守按高值钳 0（宁误驱逐不错记，§5）+ 不静默。
    s.gpuBytesTotal = gpu_signed > 0 ? static_cast<core::u64>(gpu_signed) : 0u;
    s.cpuBytesTotal = cpu_signed > 0 ? static_cast<core::u64>(cpu_signed) : 0u;
    if (gpu_signed < 0 || cpu_signed < 0) {
        core::Log(core::LogLevel::Warn, "asset.eviction", "账本 Delta 不配对（gpu={} cpu={}）——钳 0 保守高值（§5）",
                  gpu_signed, cpu_signed);
    }
    s.budgetUsagePct = static_cast<float>(static_cast<double>(s.gpuBytesTotal) * 100.0 /
                                          static_cast<double>(kManagedBudgetBytes));
    if (arena != nullptr && ledger_frozen_) {
        core::u32 count = 0;
        for (core::u32 id = 1; id <= type_capacity_; ++id) {
            if (type_share_[id - 1u] > 0.0f) { ++count; } // share==0.0 类型不入 GPU 分列（T-1 联动位）
        }
        if (count != 0) {
            auto* entries = static_cast<GpuBytesEntry*>(arena->Alloc(count * sizeof(GpuBytesEntry),
                                                                     alignof(GpuBytesEntry)));
            if (entries != nullptr) {
                core::u32 w = 0;
                for (core::u32 id = 1; id <= type_capacity_; ++id) {
                    if (type_share_[id - 1u] > 0.0f) {
                        const std::int64_t v = static_cast<std::int64_t>(
                            gpu_by_type_[id - 1u].load(std::memory_order_acquire));
                        entries[w].typeId = id;
                        entries[w].gpuBytes = v > 0 ? static_cast<core::u64>(v) : 0u; // 分列负值钳 0（§5）
                        ++w;
                    }
                }
                s.gpuBytesPerType = {entries, w};
            } else {
                core::Log(core::LogLevel::Warn, "asset.eviction", "快照分列承载失败——降级仅合计（不静默）");
            }
        }
    }
    return s;
}

ThresholdDirective EvictionCoordinator::CheckBudgetThresholds() const noexcept { // [Game 提交点] O(1) 双比较
    const core::u64 total = gpu_total_.load(std::memory_order_acquire);
    if (total >= kManagedBudgetBytes) { return ThresholdDirective::Hard; } // ≥100% 短路（防乘法溢出）
    if (total * 100u >= kHardPct * kManagedBudgetBytes) { return ThresholdDirective::Hard; } // 含等号
    if (total * 100u >= kSoftPct * kManagedBudgetBytes) { return ThresholdDirective::Soft; } // 含等号
    return ThresholdDirective::None;
}

// ---- LRU 增量时间轮（E-2 方案 A）-------------------------------------------------

void EvictionCoordinator::Touch(RecordRef record, core::u64 frame) noexcept { // [Game]
    if (!record.IsValid()) {
        KASSERT(false, "Touch 失效票据（index={}）", record.index);
        return;
    }
    registry_.SetLastUseFrame(record, frame); // lastUseFrame 写面（R-2 写侧 AS-4）
    if (frame > last_frame_) { last_frame_ = frame; }
    RehookNode(record, frame); // 时间轮重挂（增量维护——快照查询不重建，详设 §6 风险②闭环）
}

core::u32 EvictionCoordinator::BucketOf(core::u64 frame) const noexcept {
    return static_cast<core::u32>((frame / kLruBucketFrameStep) % kLruBucketCount);
}

void EvictionCoordinator::LinkNode(core::u32 node_index, core::u32 bucket) noexcept {
    WheelNode& n = nodes_[node_index];
    n.bucket = bucket;
    n.prev = bucket_tail_[bucket];
    n.next = kNodeNull;
    if (bucket_tail_[bucket] != kNodeNull) {
        nodes_[bucket_tail_[bucket]].next = node_index;
    } else {
        bucket_head_[bucket] = node_index;
    }
    bucket_tail_[bucket] = node_index;
    ++bucket_count_[bucket];
}

void EvictionCoordinator::UnlinkNode(core::u32 node_index) noexcept {
    WheelNode& n = nodes_[node_index];
    if (n.bucket == kNodeNull) { return; }
    const core::u32 b = n.bucket;
    if (n.prev != kNodeNull) {
        nodes_[n.prev].next = n.next;
    } else {
        bucket_head_[b] = n.next;
    }
    if (n.next != kNodeNull) {
        nodes_[n.next].prev = n.prev;
    } else {
        bucket_tail_[b] = n.prev;
    }
    --bucket_count_[b];
    n.bucket = kNodeNull;
    n.prev = kNodeNull;
    n.next = kNodeNull;
}

void EvictionCoordinator::FreeNode(core::u32 node_index) noexcept {
    nodes_[node_index].free_next = free_head_;
    free_head_ = node_index;
}

void EvictionCoordinator::RehookNode(RecordRef record, core::u64 frame) noexcept { // [Game] O(1) 摊还
    core::u32* found = node_by_record_.Find(record.index);
    core::u32 idx = kNodeNull;
    if (found != nullptr) {
        idx = *found;
        UnlinkNode(idx); // 重挂 = 旧定位 O(1) 摘除 + 新桶尾挂
    } else {
        if (free_head_ != kNodeNull) {
            idx = free_head_;
            free_head_ = nodes_[idx].free_next;
        } else if (nodes_.Size() < node_cap_) {
            if (!nodes_.Push(WheelNode{})) { // 预留命中时零分配（MEM-R05）
                core::Log(core::LogLevel::Warn, "asset.eviction", "时间轮节点分配失败（OOM）——本资源本帧不入轮（不静默）");
                return;
            }
            idx = static_cast<core::u32>(nodes_.Size() - 1);
        } else {
            core::Log(core::LogLevel::Warn, "asset.eviction",
                      "时间轮容量耗尽（cap={}）——本资源本帧不入轮（不静默）", node_cap_);
            return;
        }
        if (!node_by_record_.Insert(record.index, idx)) { // 容量/OOM 兜底
            FreeNode(idx);
            core::Log(core::LogLevel::Warn, "asset.eviction", "节点索引插入失败（index={}）——本资源本帧不入轮（不静默）",
                      record.index);
            return;
        }
    }
    WheelNode& n = nodes_[idx];
    n.ref = record;
    n.stamped_frame = frame;
    LinkNode(idx, BucketOf(frame));
}

void EvictionCoordinator::DetachWheelNode(core::u32 record_index) noexcept { // 驱逐后摘除（§3）
    core::u32* found = node_by_record_.Find(record_index);
    if (found == nullptr) { return; }
    const core::u32 idx = *found;
    UnlinkNode(idx);
    (void)node_by_record_.Remove(record_index);
    FreeNode(idx);
}

// ---- 候选选择（尾部起取；合格判定 = refcount≤0 && !pinned && Ready，§2.5）-------

core::u32 EvictionCoordinator::ScanCandidates(RecordRef* out, core::u32 max_out) noexcept { // [Game]
    core::u32 found = 0;
    const core::u32 last_bucket = BucketOf(last_frame_);
    for (core::u32 step = 0; step < kLruBucketCount && found < max_out; ++step) {
        const core::u32 dist = kLruBucketCount - 1u - step; // 桶距 63..0（0 = 当前定位桶最后扫）
        const core::u32 b = (last_bucket + kLruBucketCount - dist) % kLruBucketCount;
        core::u32 idx = bucket_head_[b];
        while (idx != kNodeNull && found < max_out) {
            const core::u32 nxt = nodes_[idx].next;
            WheelNode& n = nodes_[idx];
            if (n.stamped_frame != registry_.ReadLastUseFrame(n.ref)) {
                // 悬垂/陈旧节点：代际票据失效自动跳过并摘除回收（MEM-R04 对齐，§5 行 5）
                UnlinkNode(idx);
                (void)node_by_record_.Remove(n.ref.index);
                FreeNode(idx);
            } else if (registry_.ReadRefcount(n.ref) <= 0 && !registry_.IsPinned(n.ref) &&
                       registry_.ReadLoadState(n.ref) == LoadState::Ready) {
                out[found++] = n.ref; // 尾部起取（桶距即量化 LRU 序；桶内保持触达序）
            }
            idx = nxt;
        }
    }
    return found;
}

RecordRef EvictionCoordinator::SelectOneCandidate() noexcept { // 流式降级（staging_pool == nullptr）
    RecordRef r{};
    (void)ScanCandidates(&r, 1);
    return r;
}

std::span<const RecordRef> EvictionCoordinator::SelectEvictionCandidates(core::u32 max_count,
                                                                         core::FrameArena* arena) noexcept {
    if (max_count == 0 || arena == nullptr) {
        if (max_count != 0) {
            KASSERT(arena != nullptr, "SelectEvictionCandidates 需 FrameArena（零分配承载，MEM-R02）");
        }
        return {};
    }
    auto* out = static_cast<RecordRef*>(arena->Alloc(max_count * sizeof(RecordRef), alignof(RecordRef)));
    if (out == nullptr) {
        core::Log(core::LogLevel::Warn, "asset.eviction", "候选暂存分配失败（max_count={}）——本帧无候选（不静默）",
                  max_count);
        return {};
    }
    return {out, ScanCandidates(out, max_count)};
}

// ---- 驱逐执行编排（§4.3 全链 + §5 失败路径）--------------------------------------

core::ErrorCode EvictionCoordinator::EvictBody(RecordRef record, bool already_evicting) noexcept {
    if (!record.IsValid()) {
        core::Log(core::LogLevel::Warn, "asset.eviction", "EvictOne 失效票据（index={}）", record.index);
        return kErrorAssetStateConflict;
    }
    if (!already_evicting) {
        const core::ErrorCode terr = registry_.Transition(record, LoadState::Ready, LoadState::Evicting);
        if (terr != core::kErrorOk) { return terr; } // Conflict：from 不匹配/失效票据/中断重入仲裁位（§5）
    }
    // 数据源先行读取（Bump 前票据有效窗口；R-S6 读面）
    const ResourceTypeId type = registry_.ReadType(record);
    ResourceTypeDesc* desc = (type != kResourceTypeInvalid) ? registry_.LookupTypeDesc(type) : nullptr;
    const core::u64 gpu_bytes = registry_.ReadGpuResidency(record);
    const bool need_hook = !registry_.ViewGpuHandles(record).empty() || gpu_bytes != 0;
    if (need_hook && (desc == nullptr || desc->evictor == nullptr)) {
        // §5 行 3：不静默——告警；Record 保持 Evicting；下帧重试一次；账本未出账（无泄漏）
        core::Log(core::LogLevel::Warn, "asset.eviction",
                  "evictor 钩子不可用（type={}，index={}）——驱逐暂缓，Record 保持 Evicting（§5）", type, record.index);
        StageRetry(record);
        return kErrorAssetEvictFailed;
    }
    if (desc != nullptr && desc->evictor != nullptr) {
        // 钩子 = 类型 Owner 语义（§1.4：GPU 句柄销毁必须走 Hook）：RAHI Destroy
        // 入帧尾安全队列（MEM-R06）+ 类型内子资源释放；decodedBlock = 解码块身份
        // 票据（ViewCpuBlob 当次调用语义；释放本体归下方 FreeCpuBlob 单点）。
        const std::span<const core::u8> blob = registry_.ViewCpuBlob(record);
        desc->evictor(const_cast<core::u8*>(blob.data())); // 钩子契约 void* 票据位（R-S5 同构，禁扩散）
    }
    registry_.FreeCpuBlob(record);         // cpuBlob 释放步（R-2 写侧 AS-4 指定步）
    registry_.NoteGpuResidency(record, 0); // 清账面（R-S6；Bump 前票据有效）
    registry_.BumpGeneration(record);      // 双票据旧句柄全部失效（§4.3 字面序先行；窗口闭合：状态仍 Evicting，旧票据 Unloaded→Ready CAS 因代际失效+状态不匹配双重失败）
    // R-S7 票据重铸缝（D-1 撤销裁定）：Bump 后原票据失效，重铸后执行终态翻转
    const RecordRef rec2 = registry_.RevalidateByIndex(record.index);
    if (rec2.IsValid()) {
        const core::ErrorCode uerr = registry_.Transition(rec2, LoadState::Evicting, LoadState::Unloaded); // 留存元数据（字面序终态步）
        if (uerr != core::kErrorOk) {
            core::Log(core::LogLevel::Error, "asset.eviction",
                      "Evicting→Unloaded 翻转失败（index={}，err={:#x}）——不静默（API-R04）", rec2.index, uerr);
        }
    } else {
        // 防御面越界（正常数据链不可达）：记 Error 不静默，跳过翻转（记录已由 Shutdown/异常路径处理）
        core::Log(core::LogLevel::Error, "asset.eviction",
                  "RevalidateByIndex 重铸 Null（index={}）——跳过终态翻转（不静默）", record.index);
    }
    if (type != kResourceTypeInvalid || gpu_bytes != 0) {
        LedgerApplyGpuDelta(type, -static_cast<std::int64_t>(gpu_bytes)); // LedgerApply 释放对账（负 = 出账，守恒）
    }
    DetachWheelNode(record.index); // 时间轮节点随驱逐摘除（§3 指针/引用约束）
    return core::kErrorOk;
}

core::ErrorCode EvictionCoordinator::EvictOne(RecordRef record) noexcept { // [Game]
    return EvictBody(record, false);
}

void EvictionCoordinator::StageRetry(RecordRef record) noexcept { // [Game] §5 暂缓面
    if (retrying_) { return; } // 重试循环内已在案（终失败升级 Error 后出栈）
    for (core::u64 i = 0; i < retry_stage_.Size(); ++i) {
        const RecordRef& r = retry_stage_[i];
        if (r.index == record.index && r.generation == record.generation) { return; } // 已暂缓
    }
    if (!retry_stage_.Push(record)) {
        core::Log(core::LogLevel::Error, "asset.eviction", "暂缓面满（cap={}）——驱逐重试面溢出（index={}）",
                  kEvictBatchPerFrame, record.index);
    }
}

core::u32 EvictionCoordinator::RetryStagedOnce() noexcept { // [Game] §5：下帧重试一次，再失败升级 Error；返回本帧重试成功数（D-E1）
    core::u32 retried = 0;
    if (retry_stage_.Empty()) { return 0; }
    retrying_ = true; // 循环内 StageRetry 吞并（防重入自推）
    const core::u64 n = retry_stage_.Size();
    RecordRef* items = retry_stage_.Data();
    for (core::u64 i = 0; i < n; ++i) {
        const RecordRef r = items[i];
        if (registry_.ReadLoadState(r) != LoadState::Evicting) {
            // Evicting→Load 中断重入：状态已迁移，放弃本条（CAS 仲裁位，§5）
            core::Log(core::LogLevel::Warn, "asset.eviction", "暂缓重试放弃：记录状态已迁移（index={}）", r.index);
            continue;
        }
        if (EvictBody(r, true) == core::kErrorOk) {
            ++retried; // 重试成功 = 本帧实际驱逐数组成部分（详设 §2 契约计数，D-E1）
        } else {
            core::Log(core::LogLevel::Error, "asset.eviction",
                      "暂缓驱逐重试再失败（index={}）——升级 Error（§5），Record 保持 Evicting", r.index);
        }
    }
    retry_stage_.Clear();
    retrying_ = false;
    return retried;
}

core::u32 EvictionCoordinator::RunEvictRound() noexcept { // [Game] 单轮分批（≤kEvictBatchPerFrame 条）
    core::u32 evicted = 0;
    if (staging_pool_ != nullptr) { // §3 EvictionStaging 主路径（arena 承载，零堆分配）
        const std::span<const RecordRef> cands = SelectEvictionCandidates(kEvictBatchPerFrame, staging_pool_);
        for (const RecordRef& r : cands) {
            if (EvictBody(r, false) == core::kErrorOk) { ++evicted; }
        }
    } else { // 流式降级：逐条选逐条逐（净效应等效，不依赖暂存池）
        for (core::u32 i = 0; i < kEvictBatchPerFrame; ++i) {
            const RecordRef r = SelectOneCandidate();
            if (!r.IsValid()) { break; }
            if (EvictBody(r, false) == core::kErrorOk) { ++evicted; }
        }
    }
    return evicted;
}

core::u32 EvictionCoordinator::EvictBatch(ThresholdDirective directive) noexcept { // [Game]
    const core::u32 retried = RetryStagedOnce(); // 暂缓重试成功数计入返回（详设 §2「含暂缓重试成功数」，D-E1）
    if (directive == ThresholdDirective::None) { return retried; } // None 帧仅重试面产出
    return retried + RunEvictRound(); // Soft/Hard 同帧上限 N 作用于新选批量（E-3 方案 A：风暴 1000 条拆帧完成）
}

void EvictionCoordinator::KickRetryEvictionRound() noexcept { // [Game]（AS-5 上传失败触发）
    (void)RetryStagedOnce(); // 重试面照常执行（编排面无返回消费——腾预算语义，D-E1 计数仅 EvictBatch 消费）
    (void)RunEvictRound(); // 一轮 Soft 驱逐腾预算（仅一轮；重试编排归 AS-5）
}

} // namespace engine::asset
