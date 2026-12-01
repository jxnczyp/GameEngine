// =============================================================================
// ECS-6 查询（query）—— internal 叶头
// 详设路径：docs/ecs/query_detailed_design.md（v1.2 冻结落卷 2026-11-29；
//           v1.2 修订批：QueryView = 声明派生受限访问面口径登记）
// 单一职责：QueryDesc 注册（with/without 过滤权威归本叶；read/write 为
//           SystemDecl 权威源的消费派生副本——W2 已放行口径）、QueryView/ChunkView
//           迭代语义、QueryView 有效性（StructureEpoch 过期检测——读侧唯一）
// 依赖：ECS-5（Match 收集）+ 契约头（StructureEpoch 只读）
// 线程：Query/QueryView 全部 [Any 只读]（并行 Job 可用）；RegisterQuery 仅
//       [Game] 初始化期；纪元写侧唯一 = ECS-7（本叶只读，单写者可静态审计）
// 禁令（split_L1 §5 特化）：本叶任何路径禁止对 World/组件写入（THR-R02 v2）；
//       禁止跨同步点缓存 archetype 内部指针（API-R06——视图缓冲仅持 ECS-4
//       ChunkHandle 级指针，快照重建即失效）；with/without 过滤语义冻结不得改写
// =============================================================================

#pragma once

#include "ecs/ecs_public_types.h"

#include "archetype.hpp"
#include "core/base_types.hpp"
#include "core/memory.hpp"

#include <atomic>

namespace engine::ecs {

inline constexpr u32 kMaxQueries = 1024;         // 查询注册上限（internal 候选口径）
inline constexpr u32 kMaxQueryDeclIds = 64;      // 声明副本容量（read/write/with/without 各）
inline constexpr u32 kSnapshotGrowChunk = 64;    // 快照缓冲增长粒度

struct QueryEntry {
    // 声明副本（read/write 为 SystemDecl 权威声明的消费派生副本——W2 口径；副本
    // 仅支撑匹配与呈现，一致性主责随 ECS-9 注册链，详设 §3）
    u32 readCount = 0;
    u32 writeCount = 0;
    u32 withCount = 0;
    u32 withoutCount = 0;
    ComponentId read[kMaxQueryDeclIds];
    ComponentId write[kMaxQueryDeclIds];
    ComponentId with[kMaxQueryDeclIds];
    ComponentId without[kMaxQueryDeclIds];
    // 视图快照（per-QueryId 单槽：Query() 重建覆盖——前一视图立即失效，口径同
    // 「有效至下次结构变更 flush」的更强约束，注释即契约）
    Chunk** snapshot = nullptr;
    u32 snapshotCap = 0;
    u32 snapshotCount = 0;
};

class QueryRegistry {
public:
    core::Result<void> Init(ArchetypeTable& table); // 计数源挂接
    void Shutdown(); // 注册表与快照缓冲归还（Tag=ECS）

    // [Game] 初始化期；O(1) 注册；重复语义允许（各自 QueryId，详设 §5）
    [[nodiscard]] core::Result<QueryId> Register(const QueryDesc& desc);
    // [Any 只读]：快照 StructureEpoch → Match 收集 chunk 集 → 视图可用
    [[nodiscard]] QueryView Query(QueryId query) const noexcept;

    // W2 口径：注册链（ECS-9）就地将权威 SystemDecl 读写集派生副本同步进注册表
    void SyncDerivedRw(QueryId query, Span<const ComponentId> read, Span<const ComponentId> write);

    // ---- queryTimeNs 计时埋点（ECS-10→ECS-6 只读消费边，split_L1 缺边补登）----
    void NoteQueryTimeNs(u64 ns) noexcept {
        queryTimeNs_.fetch_add(ns, std::memory_order_relaxed);
    }
    [[nodiscard]] u64 QueryTimeNs() const noexcept {
        return queryTimeNs_.load(std::memory_order_relaxed);
    }
    // ECS-10 计数器句柄（只读引用；queryTimeNs 埋点只读消费——split_L1 缺边补登边）
    [[nodiscard]] const std::atomic<u64>& QueryTimeNsRef() const noexcept { return queryTimeNs_; }
    [[nodiscard]] u32 Count() const noexcept { return count_; }

    QueryRegistry() noexcept = default;
    QueryRegistry(const QueryRegistry&) = delete;
    QueryRegistry& operator=(const QueryRegistry&) = delete;

private:
    ArchetypeTable* table_ = nullptr;
    QueryEntry* entries_ = nullptr; // MemAlloc Tag=ECS（kMaxQueries 槽位）
    u32 count_ = 0;
    std::atomic<u64> queryTimeNs_{0};
};

} // namespace engine::ecs
