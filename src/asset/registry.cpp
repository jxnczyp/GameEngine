// =============================================================================
// Asset/registry 叶（AS-2 注册表与生命周期核心）· 实现（registry.cpp）
// 详设路径：docs/asset/registry_detailed_design.md（v1.0，冻结落卷 2026-11-29 批次 3）
// 契约锚点：详设 §2 公开 API 契约（签名逐字）/§3 数据模型与所有权/§4 关键时序/
//           §5 异常失败表（Conflict CAS 路径/发布契约/0.0 份额 T-1 结论/增长面）/
//           §6 性能预算（Lookup/Validate O(1)、RefDelta O(批量) 零分配、
//           常驻 ≤16MB @1 万条）。宪法 ASSET-R03/R04/R05 · MEM-R01/R05/R07 ·
//           THR-R03 · API-R04 · T-1 硬性义务。
// 线程：写面 [Game]（Transition/PublishFailure 另许 [IO 回调线程]）；读面 [Any]
//       无锁（state/generation/refcount 原子承载，THR-R03）；主索引/类型表
//       [Game] 单写者（core::HashMap 非并发契约）。
// 内存：全量 MemTag=Asset（MEM-R01/R07）；每帧读路径与 RefDelta 结算稳态零堆
//       分配（MEM-R05——结算经 FrameArena bump，帧界 Reset 回收）；增长面
//       （段扩容/deps 拷贝/gpuHandles 覆盖写）= §5 非稳态路径。
// 【R-S5 回填锚点（guardian #11，禁复制扩散）】ViewDeps/ViewGpuHandles 的
//       const_cast 承接 = core::Vector 无 const Data() 读通道的暂缝——Core 契约
//       扩面（const Data 增通道，§2.9 先例 ARB）落位后本两处回归直读并删除
//       const_cast；下游消费面禁复制此 workaround，直读通道以 Core 头为准。
// =============================================================================
#include "asset/registry.hpp"

#include <cstring>
#include <functional>
#include <memory>
#include <new>
#include <utility>

namespace engine::asset {

// internal：GuidKey 哈希/相等承接（core::HashMap 契约要求 K 可 std::hash 且可 ==；
// Guid 契约面无 operator==——键包装零 ODR 风险，不触碰 asset.h 唯一定义点）；
// 确定性哈希、仅进程内语义（主索引与结算池探测共用）。
core::u64 GuidKeyHash(const GuidKey& k) noexcept {
    core::u64 x = k.guid.hi ^ (k.guid.lo + 0x9E3779B97F4A7C15ULL + (k.guid.hi << 6) + (k.guid.hi >> 2));
    x ^= x >> 33;
    x *= 0xFF51AFD7ED558CCDULL;
    x ^= x >> 33;
    return x;
}

[[nodiscard]] constexpr bool operator==(const GuidKey& a, const GuidKey& b) noexcept {
    return a.guid.hi == b.guid.hi && a.guid.lo == b.guid.lo;
} // operator!= 经 C++20 相等运算符重写合成

// R-S8 打包位工具（registry.cpp 内部；位布局契约见 registry.hpp Record 注记）：
// 低 8 位 = LoadState，高位 = 票据代际（0 保留 Null）。
constexpr core::u64 kStateGenStateMask = 0xFFu;
inline core::u32 GenOf(core::u64 w) noexcept { return static_cast<core::u32>(w >> 8); }
inline core::u8 StateOf(core::u64 w) noexcept { return static_cast<core::u8>(w & kStateGenStateMask); }
inline core::u64 PackStateGen(core::u32 gen, core::u8 st) noexcept {
    return (core::u64{gen} << 8) | static_cast<core::u64>(st);
}

} // namespace engine::asset

namespace std {
template <> struct hash<engine::asset::GuidKey> {
    std::size_t operator()(const engine::asset::GuidKey& k) const noexcept {
        return static_cast<std::size_t>(engine::asset::GuidKeyHash(k));
    }
};
} // namespace std

namespace engine::asset {

// ---- 构造/析构/销毁编排（详设 §4 Init/Shutdown）--------------------------------

Registry::Registry(core::u64 max_records, core::FrameArena* settlement_pool) noexcept
    : guid_index_(core::MemTag::Asset, max_records), settlement_pool_(settlement_pool) {
    core::u32 need = static_cast<core::u32>((max_records + kRecordsPerSegment - 1) / kRecordsPerSegment);
    if (need > kMaxSegments) { // 上限钳制 + Warn（不静默，§5 增长面口径）
        need = kMaxSegments;
        core::Log(core::LogLevel::Warn, "asset.registry", "池预分配上限钳制至 {}×{}（§5）", max_records,
                  kMaxSegments);
    }
    for (core::u32 i = 0; i < need; ++i) { (void)EnsureSegment(i); } // 失败已 Warn——懒扩容兜底（nodiscard 显式吞败）
}

Registry::~Registry() {
    Shutdown();
    for (core::u32 i = 0; i < segment_count_; ++i) { core::MemFree(segments_[i]); segments_[i] = nullptr; }
    segment_count_ = 0;
}

void Registry::Shutdown() noexcept { // [Game] 详设 §4：清空记录池与主索引（CPU 残余释放）
    for (core::u32 i = 0; i < record_count_; ++i) { std::destroy_at(&RecordAt(i)); } // 向量/cpuBlob 随析构归还
    record_count_ = 0;
    guid_index_.Clear();
}

// ---- internal：段式池与解析 ----------------------------------------------------

bool Registry::EnsureSegment(core::u32 segment_index) noexcept { // [Game] 增长面（§5 非稳态路径）
    if (segment_index >= kMaxSegments) { return false; }
    if (segments_[segment_index] != nullptr) { return true; }
    void* raw = core::MemAlloc(sizeof(Record) * kRecordsPerSegment, 16, core::MemTag::Asset);
    if (raw == nullptr) {
        core::Log(core::LogLevel::Warn, "asset.registry", "记录段分配失败（segment={} OOM）", segment_index);
        return false;
    }
    segments_[segment_index] = static_cast<core::u8*>(raw);
    if (segment_index + 1 > segment_count_) { segment_count_ = segment_index + 1; }
    return true;
}

Registry::Record& Registry::RecordAt(core::u32 index) const noexcept { // index < record_count_ 前置
    auto* base = reinterpret_cast<Record*>(segments_[index / kRecordsPerSegment]);
    return base[index % kRecordsPerSegment];
}

// [Any] 代际校验解析：失效票据 → nullptr（旧句柄失效语义，详设 §2）
Registry::Record* Registry::Resolve(RecordRef record) const noexcept {
    if (!record.IsValid() || record.index >= record_count_) {
        return nullptr;
    }
    Record& r = RecordAt(record.index);
    return GenOf(r.state_gen.load(std::memory_order_acquire)) == record.generation ? &r : nullptr;
}

// ---- Record 生命周期与状态翻转（详设 §2 逐字）-----------------------------------

RecordRef Registry::RecordCreate(asset::Guid guid, std::span<const asset::Guid> deps,
                                 LoadFlags flags) { // [Game] O(1) 摊还
    (void)flags; // 位面承载随 asset-E 演进（详设 §2.2 LoadFlags 位面 v1-evolving 只增）
    if (IsNull(guid)) {
        core::Log(core::LogLevel::Warn, "asset.registry", "RecordCreate Null Guid 拒绝（不静默）");
        return RecordRef::Null();
    }
    if (RecordRef* existing = guid_index_.Find(GuidKey{guid})) {
        // 已存在 = 既有 Record（重复 Load 计数语义数据位）；按当前代际重铸（D-R1：
        // 驱逐代际递增后 GUID 仍可重载，§2/§3——索引位仅身份位，不落创建期代际）
        return CoinTicket(existing->index);
    }
    const core::u32 index = record_count_;
    if (!EnsureSegment(index / kRecordsPerSegment)) { // §5 增长面拒绝（不静默）
        core::Log(core::LogLevel::Warn, "asset.registry", "RecordCreate 记录池耗尽（index={}）", index);
        return RecordRef::Null();
    }
    Record* r = &RecordAt(index);
    std::construct_at(r); // state=Unloaded、generation=1（代际 0 保留 Null 语义）
    for (const asset::Guid d : deps) {
        if (!r->deps.Push(d)) { // OOM：回滚不入账（槽位可复用，API-R04 不静默）
            std::destroy_at(r);
            core::Log(core::LogLevel::Warn, "asset.registry", "RecordCreate deps 拷贝 OOM（guid 回滚）");
            return RecordRef::Null();
        }
    }
    if (!guid_index_.Insert(GuidKey{guid}, RecordRef{index, 1})) {
        std::destroy_at(r);
        core::Log(core::LogLevel::Warn, "asset.registry", "RecordCreate 主索引 OOM（guid 回滚）");
        return RecordRef::Null();
    }
    record_count_ = index + 1;
    return RecordRef{index, 1};
}

core::ErrorCode Registry::Transition(RecordRef record, LoadState from, LoadState to) { // [Game]/[IO 回调线程]
    if (!record.IsValid() || record.index >= record_count_) {
        return kErrorAssetStateConflict; // 失效票据 = Conflict 承载（空值域无崩溃）
    }
    Record& r = RecordAt(record.index);
    core::u64 w = r.state_gen.load(std::memory_order_acquire);
    if (GenOf(w) != record.generation) {
        return kErrorAssetStateConflict; // 失效票据（旧句柄——R-S8 单字：代际校验与状态 CAS 同原子）
    }
    if (to == LoadState::Failed && !r.failure_published.load(std::memory_order_acquire)) {
        // 发布契约违例：PublishFailure→Failed 严格配对（详设 §4/§5 行 2——
        // DEBUG 断言拦截；RELEASE 按"先发布后翻转"硬拒绝保证）。
        KASSERT(false, "Transition→Failed 前未 PublishFailure（顺序违例，index={}）", record.index);
        return kErrorAssetStateConflict;
    }
    if (StateOf(w) != static_cast<core::u8>(from)) {
        return kErrorAssetStateConflict; // from 不匹配（Evicting→Load 中断重入仲裁位等）
    }
    const core::u64 nw = (w & ~kStateGenStateMask) | static_cast<core::u8>(to);
    if (!r.state_gen.compare_exchange_strong(w, nw,
                                             std::memory_order_acq_rel, std::memory_order_acquire)) {
        return kErrorAssetStateConflict; // 并发迁移/代际递增（R-S8 单字 CAS 仲裁位）
    }
    return core::kErrorOk;
}

void Registry::PublishFailure(RecordRef record, FailureInfo info) { // [Game]/[IO 回调线程]
    Record* r = Resolve(record);
    KASSERT(r != nullptr, "PublishFailure 失效票据（index={}）", record.index);
    if (r == nullptr) { return; }
    if (r->failure_published.load(std::memory_order_acquire)) {
        KASSERT(false, "PublishFailure 二次写入被拒（发布契约：此后不可变，index={}）", record.index);
        return; // RELEASE：拒绝（不可变契约）
    }
    r->failure = info; // 先写（Failed 翻转前的发布契约配对，详设 §4）
    r->failure_published.store(true, std::memory_order_release);
}

LoadState Registry::ReadLoadState(RecordRef record) const noexcept { // [Any] O(1) 原子读零分配
    const Record* r = Resolve(record);
    return r != nullptr ? static_cast<LoadState>(StateOf(r->state_gen.load(std::memory_order_acquire)))
                        : LoadState::Unloaded; // 失效票据 → Unloaded（空值域承载）
}

FailureInfo Registry::ReadFailure(RecordRef record) const noexcept { // [Any]；未 Failed → 空可选值
    const Record* r = Resolve(record);
    if (r == nullptr ||
        static_cast<LoadState>(StateOf(r->state_gen.load(std::memory_order_acquire))) != LoadState::Failed) {
        return FailureInfo{};
    }
    return r->failure; // 发布契约配对：state==Failed（acquire）→ failure 写可见
}

// ---- 双句柄代际（R-1 方案 A：单代际表 + 票据双形态，[Any] 校验 O(1)）-------------

AssetHandle<void> Registry::AllocHandle(RecordRef record) { // [Game]
    const Record* r = Resolve(record);
    KASSERT(r != nullptr, "AllocHandle 失效票据（index={}）", record.index);
    return r != nullptr ? AssetHandle<void>{record.index, GenOf(r->state_gen.load(std::memory_order_acquire))}
                        : AssetHandle<void>::Null();
}

ErasedLoadHandle Registry::AllocErasedHandle(RecordRef record) { // [Game] 同表代际，票据位区分
    const Record* r = Resolve(record);
    KASSERT(r != nullptr, "AllocErasedHandle 失效票据（index={}）", record.index);
    return r != nullptr ? ErasedLoadHandle{record.index, GenOf(r->state_gen.load(std::memory_order_acquire))}
                        : ErasedLoadHandle::Null();
}

RecordRef Registry::ValidateTicket(core::u32 index, core::u32 generation) const noexcept { // [Any]
    if (generation == 0 || index >= record_count_) {
        return RecordRef::Null();
    }
    const core::u32 cur = GenOf(RecordAt(index).state_gen.load(std::memory_order_acquire));
    return cur == generation ? RecordRef{index, cur} : RecordRef::Null(); // 代际不符 → 旧句柄失效
}

RecordRef Registry::CoinTicket(core::u32 index) const noexcept { // internal 重铸（D-R1，[Game] 查找路径）
    if (index >= record_count_) {
        return RecordRef::Null();
    }
    const core::u32 cur = GenOf(RecordAt(index).state_gen.load(std::memory_order_acquire));
    return cur != 0 ? RecordRef{index, cur} : RecordRef::Null(); // 代际 0 保留 Null 语义
}

RecordRef Registry::ValidateHandle(AssetHandle<void> handle) const noexcept { // [Any]
    return handle.IsValid() ? ValidateTicket(handle.index, handle.generation) : RecordRef::Null();
}

RecordRef Registry::ValidateErasedHandle(ErasedLoadHandle handle) const noexcept { // [Any] 同一代际表
    return handle.IsValid() ? ValidateTicket(handle.index, handle.generation) : RecordRef::Null();
}

void Registry::BumpGeneration(RecordRef record) noexcept { // [Game]（驱逐序，详设 §4）
    Record* r = Resolve(record);
    KASSERT(r != nullptr, "BumpGeneration 失效票据（index={}）", record.index);
    if (r == nullptr) { return; }
    // R-S8 单字 CAS：代际 +1 与状态保持合并为单原子——与 Transition 的单字 CAS
    // 配对后，「票据校验（代际）」与「状态翻转」对并发观察者恒为同一原子时刻，
    // 调用方 TOCTOU 幻影态（旧代际 × 新状态）彻底不可构造。
    core::u64 w = r->state_gen.load(std::memory_order_acquire);
    for (;;) {
        const core::u32 cur = GenOf(w);
        if (cur == 0xFFFFFFFFu) { // 代际回绕：0 保留 Null 语义，重置为 1（告警不中断）
            core::Log(core::LogLevel::Warn, "asset.registry", "记录代际回绕（index={}）", record.index);
        }
        const core::u64 nw = PackStateGen(cur == 0xFFFFFFFFu ? 1u : cur + 1u, StateOf(w));
        if (r->state_gen.compare_exchange_weak(w, nw,
                                               std::memory_order_acq_rel, std::memory_order_acquire)) {
            break; // 状态位原样保留（并发 Transition 的最新态胜出承接）
        }
    }
    // 主索引不回写：索引位仅承载身份位，代际以记录单点承载；查找路径经 CoinTicket
    // 重铸（D-R1）——"两种票据旧句柄全部失效；GUID 仍可重载"（详设 §2）。
}

RecordRef Registry::RevalidateByIndex(core::u32 index) noexcept { // [Game] R-S7 票据重铸缝
    if (index >= record_count_) {
        return RecordRef::Null(); // 越界 → Null（空值域承载，无 KASSERT——防御面）
    }
    return RecordRef{index, GenOf(RecordAt(index).state_gen.load(std::memory_order_acquire))};
}

// ---- 引用计数与 RefDelta（详设 §2.4/§2.5 语义逐字）-------------------------------

void Registry::RetainInternal(RecordRef record) noexcept { // [Game] +1
    Mutate(record, "RetainInternal", [](Record& r) { r.refcount.fetch_add(1, std::memory_order_relaxed); });
}

void Registry::ReleaseInternal(RecordRef record) noexcept { // [Game] -1；瞬时负值合法
    Mutate(record, "ReleaseInternal", [](Record& r) { r.refcount.fetch_sub(1, std::memory_order_relaxed); });
}

void Registry::ApplyDelta(const RefDelta& delta) noexcept { // [Game] 逐项净结算（降级路径）
    if (IsNull(delta.guid)) { // 空身份非法输入（不静默）
        core::Log(core::LogLevel::Warn, "asset.registry", "RefDelta Null Guid 拒绝（不静默）");
        return;
    }
    RecordRef* rec = guid_index_.Find(GuidKey{delta.guid});
    if (rec == nullptr) {
        core::Log(core::LogLevel::Warn, "asset.registry", "RefDelta 未登记 Guid（hi={} lo={}）——丢弃不静默",
                  delta.guid.hi, delta.guid.lo);
        return;
    }
    Mutate(CoinTicket(rec->index), "ApplyDelta", [&delta](Record& r) { // 重铸承载（D-R1）
        r.refcount.fetch_add(delta.delta, std::memory_order_relaxed);
    });
}

// [Game] FrameArena 结算池路径（R-5 方案 A）：bump 分配开放寻址合并表，帧界 Reset
// 统一回收——稳态零堆分配（MEM-R05）；同帧同资源多 delta 合并后单次落地。
// 返回 false = 池耗尽（§5：不崩溃，调用方逐项降级，净效应等效）。
bool Registry::MergeAndSettle(std::span<const RefDelta> deltas) noexcept {
    core::u64 cap = 16;
    while (cap < static_cast<core::u64>(deltas.size()) * 2) {
        cap <<= 1;
    }
    void* raw = settlement_pool_->Alloc(cap * sizeof(MergeEntry), alignof(MergeEntry));
    if (raw == nullptr) {
        return false;
    }
    auto* table = static_cast<MergeEntry*>(raw);
    std::memset(table, 0, static_cast<std::size_t>(cap) * sizeof(MergeEntry)); // guid{0,0} = 空槽
    const core::u64 mask = cap - 1;
    for (const RefDelta& d : deltas) {
        if (IsNull(d.guid)) { continue; } // 空身份非法输入（语义与逐项路径一致）
        core::u64 idx = GuidKeyHash(GuidKey{d.guid}) & mask;
        while (table[idx].guid.hi != 0 || table[idx].guid.lo != 0) {
            if (table[idx].guid.hi == d.guid.hi && table[idx].guid.lo == d.guid.lo) { break; } // 同资源合并
            idx = (idx + 1) & mask;
        }
        MergeEntry& e = table[idx];
        if (e.guid.hi == 0 && e.guid.lo == 0) { // 新资源：解析主索引（未登记不占位）
            RecordRef* rec = guid_index_.Find(GuidKey{d.guid});
            if (rec == nullptr) {
                core::Log(core::LogLevel::Warn, "asset.registry",
                          "RefDelta 未登记 Guid（hi={} lo={}）——丢弃不静默", d.guid.hi, d.guid.lo);
                continue;
            }
            e.guid = d.guid;
            e.rec_index = rec->index;
        }
        e.net += d.delta;
    }
    for (core::u64 i = 0; i < cap; ++i) {
        if (table[i].guid.hi != 0 || table[i].guid.lo != 0) {
            RecordAt(table[i].rec_index).refcount.fetch_add(table[i].net, std::memory_order_relaxed);
        }
    }
    return true;
}

void Registry::SubmitRefDeltaBatch(std::span<const RefDelta> deltas) noexcept { // [Game]
    if (deltas.empty()) {
        return;
    }
    if (settlement_pool_ != nullptr && MergeAndSettle(deltas)) {
        return; // 结算池路径（合并语义，R-5 方案 A）
    }
    for (const RefDelta& d : deltas) {
        ApplyDelta(d); // 降级/无池：逐项 O(1) 净结算（净效应 = 合并等效，零堆分配）
    }
}

std::int32_t Registry::ReadRefcount(RecordRef record) const noexcept { // [Any]
    const Record* r = Resolve(record);
    return r != nullptr ? r->refcount.load(std::memory_order_relaxed) : 0;
}

// ---- 类型注册表存储（v1-evolving；仅存 Hook 指针，本叶不调用，详设 §1.4）----------

core::Result<ResourceTypeId> Registry::RegisterTypeStorage(const ResourceTypeDesc& desc) { // [Game]
    if (desc.name.empty() || desc.name.size() >= kMaxTypeNameBytes) {
        return core::MakeErr<ResourceTypeId>(kErrorAssetTypeInvalidParam, "类型名非法/超长（≥64 字节）");
    }
    for (core::u32 i = 0; i < type_count_; ++i) {
        if (types_[i].name == desc.name) { // name 全局唯一（具名失败）
            return core::MakeErr<ResourceTypeId>(kErrorAssetTypeDuplicateName, "类型名全局唯一冲突");
        }
    }
    if (type_count_ >= kMaxResourceTypes) {
        return core::MakeErr<ResourceTypeId>(kErrorAssetTypeInvalidParam, "类型表容量耗尽");
    }
    if (desc.memoryBudgetShare < 0.0f || desc.memoryBudgetShare > 1.0f) { // 0.0 合法（T-1 表达位）
        return core::MakeErr<ResourceTypeId>(kErrorAssetTypeBudgetInvalid, "memoryBudgetShare 越界（[0,1] 外）");
    }
    if (share_total_ + desc.memoryBudgetShare > 1.0f + kBudgetTolerance) { // 合计越顶（1.001 拒绝）
        return core::MakeErr<ResourceTypeId>(kErrorAssetTypeBudgetInvalid, "memoryBudgetShare 合计越顶（>1.0+1e-4）");
    }
    char* dst = &name_pool_[type_count_ * kMaxTypeNameBytes]; // name 副本入稳定池（0.0 分量合法 = T-1）
    std::memcpy(dst, desc.name.data(), desc.name.size());
    dst[desc.name.size()] = '\0';
    types_[type_count_] = desc;
    types_[type_count_].name = std::string_view(dst, desc.name.size());
    share_total_ += desc.memoryBudgetShare;
    return core::MakeOk(++type_count_); // 存储位从 1 起（0 = kResourceTypeInvalid）
}

bool Registry::ValidateBudgetTotal() const noexcept { // [Game] §4 Init 合计=1.0 终验（R-S4）
    return share_total_ >= 1.0f - kBudgetTolerance && share_total_ <= 1.0f + kBudgetTolerance;
}

RecordRef Registry::LookupTypeByGuid(asset::Guid guid) noexcept { // [Game] 主索引 O(1) 摊还
    if (IsNull(guid)) {
        return RecordRef::Null();
    }
    RecordRef* rec = guid_index_.Find(GuidKey{guid});
    return rec != nullptr ? CoinTicket(rec->index)  // 命中按记录当前代际重铸（D-R1）
                          : RecordRef::Null();      // 未登记 → 空可选值承载
}

ResourceTypeDesc* Registry::LookupTypeDesc(ResourceTypeId type) noexcept { // [Any]（LP-S8 放宽，口径见 hpp 注记）Hook 指针读面
    return (type == kResourceTypeInvalid || type > type_count_) ? nullptr
                                                                : &types_[type - 1]; // 当次调用语义
}

float Registry::LookupTypeShare(ResourceTypeId type) const noexcept { // [Game]（AS-4 按 share>0 过滤）
    return (type == kResourceTypeInvalid || type > type_count_)
               ? 0.0f                             // 无效类型 → 0.0f（T-1 联动位：不入 GPU 账本分列）
               : types_[type - 1].memoryBudgetShare;
}

// ---- Record 字段细粒度写/读面（R-2 方案 A：细粒度 + 写侧叶归属登记）---------------

void Registry::SetType(RecordRef record, ResourceTypeId type) noexcept { // 写侧 AS-3 [Game]
    Mutate(record, "SetType", [type](Record& r) { r.type = type; });
}

ResourceTypeId Registry::ReadType(RecordRef record) const noexcept { // 读侧 AS-4（R-S6：R-2 配对补全）
    const Record* r = Resolve(record);
    return r != nullptr ? r->type : kResourceTypeInvalid; // 失效票据 → Invalid（空值域承载）
}

void Registry::NoteGpuResidency(RecordRef record, core::u64 gpuBytes) noexcept { // 写侧 AS-5/AS-11 [Game]（R-S6）
    Mutate(record, "NoteGpuResidency", [gpuBytes](Record& r) { r.gpuResidencyBytes = gpuBytes; }); // 覆盖写
}

void Registry::SetCpuBlob(RecordRef record, core::OwnedBuffer&& blob) noexcept { // 写侧 AS-3 [Game]
    Mutate(record, "SetCpuBlob", [&blob](Record& r) { r.cpuBlob = std::move(blob); }); // 一次性所有权移交
}

void Registry::SetVersion(RecordRef record, core::u32 version) noexcept { // 写侧 AS-8 [Game]
    Mutate(record, "SetVersion", [version](Record& r) { r.version = version; }); // 热重载：代际不递增（ASSET-R05）
}

void Registry::SetLastUseFrame(RecordRef record, core::u64 frame) noexcept { // 写侧 AS-4 [Game]
    Mutate(record, "SetLastUseFrame", [frame](Record& r) { r.lastUseFrame = frame; });
}

void Registry::SetPinned(RecordRef record, bool pinned) noexcept { // 写侧 AS-11 [Game]
    Mutate(record, "SetPinned", [pinned](Record& r) { r.pinned = pinned; }); // 解除拒绝判定执行面 = AS-11
}

void Registry::FreeCpuBlob(RecordRef record) noexcept { // 驱逐序 AS-4 [Game]（详设 §4 驱逐时序）
    Mutate(record, "FreeCpuBlob", [](Record& r) { r.cpuBlob.Free(); }); // 幂等（OwnedBuffer 契约）
}

void Registry::WriteGpuHandles(RecordRef record, std::span<const core::u64> handles) { // 写侧 AS-5 [Game]
    Mutate(record, "WriteGpuHandles", [handles, record](Record& r) {
        r.gpuHandles.Clear();
        for (const core::u64 h : handles) {
            if (!r.gpuHandles.Push(h)) { // 扩容失败 = §5 非稳态增长面（部分写入 + Warn，不静默）
                core::Log(core::LogLevel::Warn, "asset.registry",
                          "WriteGpuHandles 增长失败（index={}，部分写入）", record.index);
                return;
            }
        }
    });
}

std::span<const asset::Guid> Registry::ViewDeps(RecordRef record) const noexcept { // 读侧 AS-3
    const Record* r = Resolve(record);
    if (r == nullptr) { return {}; }
    // R-S5 缝适配（主会话直修）：core::Vector 契约面无 const Data() 读通道（containers.hpp
    // :77 仅 T* Data() noexcept，Core tested 免改面）——const Record 读侧经 const_cast
    // 承接（Data() noexcept 零副作用，只读访问已知非可变容器，安全域）——缺口入
    // guardian 队列，Core 扩面后本处回归直读。
    return {const_cast<core::Vector<asset::Guid>&>(r->deps).Data(),
            static_cast<std::size_t>(r->deps.Size())}; // 当次调用语义（R-S5 缝适配，见上）
}

std::span<const core::u8> Registry::ViewCpuBlob(RecordRef record) const noexcept { // 读侧 AS-5
    const Record* r = Resolve(record);
    if (r == nullptr || r->cpuBlob.data == nullptr) { return {}; }
    return {r->cpuBlob.data, static_cast<std::size_t>(r->cpuBlob.size)}; // 禁跨同步点缓存内部指针（§3）
}

std::span<const core::u64> Registry::ViewGpuHandles(RecordRef record) const noexcept { // 读侧 AS-4
    const Record* r = Resolve(record);
    if (r == nullptr || r->gpuHandles.Size() == 0) { return {}; }
    return {const_cast<core::Vector<core::u64>&>(r->gpuHandles).Data(), // R-S5 同上
            static_cast<std::size_t>(r->gpuHandles.Size())};
}

core::u32 Registry::ReadVersion(RecordRef record) const noexcept { // 读侧 AS-8
    const Record* r = Resolve(record);
    return r != nullptr ? r->version : 0;
}

core::u64 Registry::ReadLastUseFrame(RecordRef record) const noexcept { // 读侧 AS-4（LRU 键）
    const Record* r = Resolve(record);
    return r != nullptr ? r->lastUseFrame : 0;
}

core::u64 Registry::ReadGpuResidency(RecordRef record) const noexcept { // 读侧 AS-4（R-S6：驱逐出账对账源）
    const Record* r = Resolve(record);
    return r != nullptr ? r->gpuResidencyBytes : 0; // 失效票据 → 0（空值域承载）
}

bool Registry::IsPinned(RecordRef record) const noexcept { // 读侧 AS-4/AS-11
    const Record* r = Resolve(record);
    return r != nullptr && r->pinned;
}

} // namespace engine::asset
