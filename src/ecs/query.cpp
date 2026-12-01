// =============================================================================
// ECS-6 查询（query）—— 实现 + 契约头 detail 后端（QueryView/ChunkView/纪元读侧）
// 详设：docs/ecs/query_detailed_design.md（v1.2 冻结）；split_L1 §3 ECS-6
// 预算：Query 构造 O(archetype 数)（经 ECS-5 Match）；迭代 O(实体数) chunk 级批量
//       ——10 万实体全遍历 <1.5ms 进回归基准（父 §6）
// =============================================================================

#include "query.hpp"

#include <cstring>

// 注：detail::ObserveRwsetAccessImpl（ECS-8 DEBUG 观测转发）定义于 rwset_validator.cpp
// ——本叶不 include ECS-8 叶头（split_L1 §4 依赖图：ECS-6 → ECS-5 + 契约头，闭合）

namespace engine::ecs {

// =============================================================================
// 契约头 detail 后端（纪元源 + 视图后端 + DEBUG 观测转发）
// =============================================================================
namespace detail {
namespace {
const std::atomic<StructureEpoch>* g_epochSource = nullptr; // ECS::Init 装配注入
}

void SetEpochSourceImpl(const std::atomic<StructureEpoch>* src) noexcept { g_epochSource = src; }

StructureEpoch QueryCurrentEpochImpl() noexcept {
    return g_epochSource != nullptr ? g_epochSource->load(std::memory_order_relaxed) : 0;
}

namespace {
// token 编码口径：QueryView token = engine::ecs::QueryEntry*（per-QueryId 单槽快照
// 内嵌于注册表槽位——槽位地址随注册表生命周期稳定；detail 后端按 entry 布局解译）。
inline QueryEntry* EntryOf(u64 token) noexcept { return reinterpret_cast<QueryEntry*>(token); }
}

u32 QueryViewChunkCountImpl(u64 snapshotToken, StructureEpoch snapshotEpoch) noexcept {
    if (snapshotToken == 0 || snapshotEpoch != QueryCurrentEpochImpl()) {
        return 0; // 过期/空：RELEASE 空视图口径（详设 §5）
    }
    return EntryOf(snapshotToken)->snapshotCount;
}

bool QueryViewChunkAtImpl(u64 snapshotToken, u32 index, u64* chunkTokenOut,
                          u32* rowCountOut) noexcept {
    if (snapshotToken == 0 || chunkTokenOut == nullptr || rowCountOut == nullptr) {
        return false;
    }
    const QueryEntry* entry = EntryOf(snapshotToken);
    if (index >= entry->snapshotCount) {
        return false;
    }
    Chunk* chunk = entry->snapshot[index];
    *chunkTokenOut = reinterpret_cast<u64>(chunk);
    *rowCountOut = chunk->usedRows;
    return true;
}

Span<const Entity> ChunkEntitiesImpl(u64 chunkToken) noexcept {
    if (chunkToken == 0) {
        return {};
    }
    auto* chunk = reinterpret_cast<Chunk*>(chunkToken);
    const Span<Entity> entities = ChunkEntities(*chunk);
    // Span<T> 为聚合（data/count 字段口径）：T* → const T* 无隐式转换，逐字段重建
    return Span<const Entity>{entities.data, entities.count};
}

void* ChunkFieldImpl(u64 chunkToken, ComponentId component, u64* countOut) noexcept {
    if (countOut != nullptr) {
        *countOut = 0;
    }
    if (chunkToken == 0) {
        return nullptr;
    }
    auto* chunk = reinterpret_cast<Chunk*>(chunkToken);
    const ChunkLayout* layout = chunk->layout;
    if (layout == nullptr) {
        return nullptr;
    }
    for (u32 col = 0; col < layout->columnCount; ++col) { // 线性查列（列数小，O(列数)）
        if (layout->keys[col] == component) {
            if (countOut != nullptr) {
                *countOut = chunk->usedRows;
            }
            return chunk->payload + layout->offsets[col];
        }
    }
    return nullptr; // 未含组件（调用方 DEBUG 断言 + RELEASE 空 span）
}

void QueryViewAccess::SetObserveDecl(engine::ecs::QueryView& view,
                                     const SystemDecl* observeDecl) noexcept {
    view.observeDecl_ = observeDecl; // ECS-9 观测插桩（DEBUG 生效面在 ChunkView::FieldImpl）
}

void ChunkViewAccess::Make(u64 chunkToken, u32 rowCount, const SystemDecl* observeDecl,
                           engine::ecs::ChunkView* out) noexcept {
    out->chunkToken_ = chunkToken;
    out->rowCount_ = rowCount;
    out->observeDecl_ = observeDecl;
}

void QueryViewAccess::SetSnapshot(engine::ecs::QueryView& view, u64 snapshotToken,
                                  StructureEpoch epoch, const SystemDecl* observeDecl) noexcept {
    view.snapshotToken_ = snapshotToken;
    view.epoch_ = epoch;
    view.observeDecl_ = observeDecl;
}

} // namespace detail

// =============================================================================
// QueryRegistry
// =============================================================================

core::Result<void> QueryRegistry::Init(ArchetypeTable& table) {
    table_ = &table;
    entries_ = static_cast<QueryEntry*>(
        core::MemAlloc(sizeof(QueryEntry) * kMaxQueries, 64, core::MemTag::ECS));
    if (entries_ == nullptr) {
        return core::MakeErr<void>(kErrorOutOfMemory, "query 注册表分配");
    }
    for (u32 i = 0; i < kMaxQueries; ++i) {
        entries_[i] = QueryEntry{}; // 平凡聚合：清零即初始化
    }
    return core::MakeOk();
}

void QueryRegistry::Shutdown() {
    if (entries_ != nullptr) {
        for (u32 i = 0; i < count_; ++i) {
            core::MemFree(entries_[i].snapshot);
        }
        core::MemFree(entries_);
        entries_ = nullptr;
    }
    count_ = 0;
}

core::Result<QueryId> QueryRegistry::Register(const QueryDesc& desc) {
    if (count_ >= kMaxQueries) {
        return core::MakeErr<QueryId>(kErrorEcsInvalidState, "查询注册表耗尽");
    }
    if (desc.read.count > kMaxQueryDeclIds || desc.write.count > kMaxQueryDeclIds ||
        desc.with.count > kMaxQueryDeclIds || desc.without.count > kMaxQueryDeclIds) {
        return core::MakeErr<QueryId>(kErrorEcsInvalidState, "查询声明超容量上限");
    }
    QueryEntry& entry = entries_[count_];
    entry.readCount = static_cast<u32>(desc.read.count);
    entry.writeCount = static_cast<u32>(desc.write.count);
    entry.withCount = static_cast<u32>(desc.with.count);
    entry.withoutCount = static_cast<u32>(desc.without.count);
    // 0 长度跳过拷贝：Span 空视图为 data=nullptr——memcpy 实参禁 null（UB 面，
    // ASan 拦截器对 memcpy(_, nullptr, 0) 同样报错）
    if (desc.read.count != 0) {
        std::memcpy(entry.read, desc.read.data, desc.read.count * sizeof(ComponentId));
    }
    if (desc.write.count != 0) {
        std::memcpy(entry.write, desc.write.data, desc.write.count * sizeof(ComponentId));
    }
    if (desc.with.count != 0) {
        std::memcpy(entry.with, desc.with.data, desc.with.count * sizeof(ComponentId));
    }
    if (desc.without.count != 0) {
        std::memcpy(entry.without, desc.without.data, desc.without.count * sizeof(ComponentId));
    }
    const QueryId id{count_ + 1}; // 0 保留无效
    ++count_;
    return core::MakeOk(id);
}

void QueryRegistry::SyncDerivedRw(QueryId query, Span<const ComponentId> read,
                                  Span<const ComponentId> write) {
    if (!query.IsValid() || query.value > count_ || entries_ == nullptr) {
        KASSERT(false, "SyncDerivedRw 非法 QueryId（一致性主责在 ECS-9 注册链，W2 口径）");
        return;
    }
    QueryEntry& entry = entries_[query.value - 1];
    if (read.count > kMaxQueryDeclIds || write.count > kMaxQueryDeclIds) {
        KASSERT(false, "SyncDerivedRw 声明超容量");
        return;
    }
    entry.readCount = static_cast<u32>(read.count);
    entry.writeCount = static_cast<u32>(write.count);
    if (read.count != 0) { // 0 长度跳过：memcpy 实参禁 null（UB 面）
        std::memcpy(entry.read, read.data, read.count * sizeof(ComponentId));
    }
    if (write.count != 0) {
        std::memcpy(entry.write, write.data, write.count * sizeof(ComponentId));
    }
}

QueryView QueryRegistry::Query(QueryId query) const noexcept {
    QueryView view;
    if (!query.IsValid() || query.value > count_ || entries_ == nullptr || table_ == nullptr) {
        return view; // 空视图（匹配结果为空合法口径，详设 §5）
    }
    QueryEntry& entry = entries_[query.value - 1];
    // 过滤掩码（with/without 过滤语义权威归本叶）
    ComponentIdSet withMask;
    ComponentIdSet withoutMask;
    for (u32 i = 0; i < entry.withCount; ++i) {
        withMask.Set(entry.with[i]);
    }
    for (u32 i = 0; i < entry.withoutCount; ++i) {
        withoutMask.Set(entry.without[i]);
    }
    // Match 收集 chunk 集（ECS-5 [Any 只读]；快照 per-QueryId 单槽重建覆盖）
    u32 needed = 0;
    table_->Match(withMask, withoutMask, [&](const Archetype& arch) {
        needed += static_cast<u32>(arch.chunks.Size());
    });
    if (needed > entry.snapshotCap) { // 增长期扩容（稳态零分配 MEM-R05）
        core::MemFree(entry.snapshot);
        entry.snapshotCap = needed + kSnapshotGrowChunk;
        entry.snapshot = static_cast<Chunk**>(
            core::MemAlloc(entry.snapshotCap * sizeof(Chunk*), 64, core::MemTag::ECS));
        if (entry.snapshot == nullptr) {
            entry.snapshotCap = 0;
            return view; // OOM：空视图（不静默——计数缺额由一致性测试兜底）
        }
    }
    entry.snapshotCount = 0;
    table_->Match(withMask, withoutMask, [&](const Archetype& arch) {
        for (u64 c = 0; c < arch.chunks.Size(); ++c) {
            // const 只读下标：core::Vector 无 const operator[]（containers.hpp v1.1
            // 冻结面）——const_cast 仅消解 const 性，值语义不变（[Any] 只读路径）
            Chunk* chunk = const_cast<core::Vector<Chunk*>&>(arch.chunks)[c];
            if (chunk->usedRows > 0) { // 空 chunk 不进视图（迭代零成本）
                entry.snapshot[entry.snapshotCount++] = chunk;
            }
        }
    });
    // 快照 token = QueryEntry*（槽位地址稳定）；epoch 快照供过期检测（v1-frozen
    // 有效性语义：有效至下次结构变更 flush——ECS-7 flush 递增纪元，读侧唯一 = 本叶）
    detail::QueryViewAccess::SetSnapshot(view, reinterpret_cast<u64>(&entry),
                                         detail::QueryCurrentEpochImpl(), nullptr);
    return view;
}

} // namespace engine::ecs
