// =============================================================================
// ECS-10 统计与观测（stats）—— internal 叶头
// 详设路径：docs/ecs/stats_detailed_design.md（v1.1 冻结落卷 2026-11-29；
//           W5 已放行注记：structuralChangesThisFrame 唯一来源 = ECS-7 S1/S2
//           同步点 flush 落账，无旁路观测面）
// 单一职责：EcsStats 只读聚合（entityCount ← ECS-2 / archetypeCount + chunkCount
//           ← ECS-5 / structuralChangesThisFrame ← ECS-7 / queryTimeNs ← ECS-6）
//           供性能面板与红线监控；不做任何决策逻辑
// 依赖：ECS-2/ECS-5/ECS-7/ECS-6 只读计数消费（单向）+ 契约头（EcsStats v1-evolving）
//       ——计数源经 Init 参数注入（不 include WorldState 聚合，DAG 闭合）
// 线程：Snapshot [Any]（帧末快照值返回，不阻塞计数叶）；EndFrame [Game]
// 特化禁令：禁止写入任何叶的内部计数器（只读聚合）；禁止决策逻辑；
//       禁止统计口径与实际状态不一致的静默放行（父 §8 一致性测试为验收项）
// =============================================================================

#pragma once

#include "ecs/ecs_public_types.h"

#include "core/base_types.hpp"

#include <atomic>

namespace engine::ecs {

class EntityDirectory;
class ArchetypeTable;
struct CommandBufferState;
class QueryRegistry;

class StatsCollector {
public:
    // [Game] ECS::Init 装配段：计数器句柄登记；句柄缺失 → Err（启动失败，不静默）
    core::Result<void> Init(const EntityDirectory& directory, const ArchetypeTable& archetypes,
                            const CommandBufferState& commands, const QueryRegistry& queries);

    // [Any] O(1) 快照返回（最近帧末快照；<100ns 预算，详设 §6）
    [[nodiscard]] EcsStats Snapshot() const noexcept { return last_; }

    // [Game] 帧末：结构变更计数快照 + 归零（与 ECS-7 帧末统计落账同一时序，父 §4.2）
    void EndFrame(const ArchetypeTable& archetypes, CommandBufferState& commands) noexcept;

private:
    // 计数器句柄（各归属叶就地维护，本叶只读；archetypeCount 帧末直读表尺寸）
    const std::atomic<u64>* entityCount_ = nullptr;
    const std::atomic<u32>* chunkCount_ = nullptr;
    const u64* structuralChanges_ = nullptr; // ECS-7 flush 计数（[Game] 写，帧末快照读）
    const std::atomic<u64>* queryTimeNs_ = nullptr;
    EcsStats last_; // 帧末快照值对象（无内部指针，API-R01）
};

} // namespace engine::ecs
