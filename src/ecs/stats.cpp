// =============================================================================
// ECS-10 统计与观测（stats）—— 实现
// 详设：docs/ecs/stats_detailed_design.md（v1.1 冻结，W5 口径）；split_L1 §3 ECS-10
// 口径：结构变更软目标 ≤1000 次/帧的超限计数呈现（07 R2 监控侧——只呈现，不触发
//       行为）；World 内存总账显示归面板消费（数据源 ECS-4 有效率经 ECS-5 汇入）
// =============================================================================

#include "stats.hpp"

#include "command_buffer.hpp" // 帧末计数快照/归零（W5 口径）
#include "query.hpp"          // QueryTimeNsRef（ECS-6 埋点只读消费）
#include "world_state.hpp"

namespace engine::ecs {

core::Result<void> StatsCollector::Init(const WorldState& world) {
    // 计数器句柄登记（各叶就地维护；句柄缺失 = 装配遗漏 → 启动失败，不静默）
    entityCount_ = &world.directory.AliveCountRef();
    chunkCount_ = &world.archetypes.TotalChunkCountRef();
    structuralChanges_ = &world.commands.structuralChanges;
    queryTimeNs_ = &world.queries.QueryTimeNsRef();
    if (entityCount_ == nullptr || chunkCount_ == nullptr || structuralChanges_ == nullptr ||
        queryTimeNs_ == nullptr) {
        return core::MakeErr<void>(kErrorEcsInvalidState, "EcsStats 计数器句柄登记缺失");
    }
    last_ = EcsStats{};
    return core::MakeOk();
}

void StatsCollector::EndFrame(WorldState& world) noexcept {
    // 帧末一致读（F10-2 当前默认口径）：结构变更快照 + 归零（跨帧不累积，详设 §8）
    last_.entityCount = entityCount_->load(std::memory_order_relaxed);
    last_.archetypeCount = world.archetypes.Count();
    last_.chunkCount = chunkCount_->load(std::memory_order_relaxed);
    last_.structuralChangesThisFrame = *structuralChanges_; // [Game] 帧末独占读点
    last_.queryTimeNs = queryTimeNs_->load(std::memory_order_relaxed);
    if (last_.structuralChangesThisFrame > 1000) { // 软目标超限呈现（不触发行为）
        core::Log(core::LogLevel::Warn, "ecs.stats", "结构变更超软目标：{} 次/帧（≤1000 口径，07 R2 监控侧）",
                  last_.structuralChangesThisFrame);
    }
    CmdBufferResetFrameCounter(world.commands);
}

} // namespace engine::ecs
