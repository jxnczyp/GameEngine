// =============================================================================
// ECS WorldState —— 内部状态聚合（internal 档；World::state_ 承载，API-R01/R02）
// 详设锚点：world_facade 详设 §3（World 聚合下游叶实例 + 所有权：chunk/目录页/
//           命令缓冲/undo 日志内存归 World，Tag=ECS，PoolAllocator 分配）
// 本头为 internal 聚合点：公共头（include/ecs/ecs.hpp）零布局暴露，仅叶实现 .cpp
// 经 detail::WorldAccess 解译
// =============================================================================

#pragma once

#include "archetype.hpp"
#include "chunk_store.hpp"
#include "command_buffer.hpp"
#include "component_registry.hpp"
#include "entity_directory.hpp"
#include "query.hpp"
#include "scheduler.hpp"
#include "stats.hpp"

#include <atomic>
#include <thread>

namespace engine::ecs {

struct WorldState {
    EntityDirectory directory;
    ChunkPool chunkPool;
    ArchetypeTable archetypes;
    QueryRegistry queries;
    CommandBufferState commands;
    Scheduler scheduler;
    StatsCollector stats;
    ComponentRegistry& registry = ComponentRegistry::Get(); // 进程级（父 §4.4 保留）
    std::atomic<StructureEpoch> epoch{0}; // 结构变更纪元（写侧唯一 = ECS-7 flush）
    // 单例伪实体表（WorldSingletonId 同池注册口径 F3-1 候选 A；伪实体挂载变更归 ECS-7）
    Entity singletonEntities[kMaxRegisteredComponents] = {};
    std::thread::id owner; // [Game] 主控线程（ECS::Init 装配线程，DEBUG 写侧断言）
    bool initialized = false;
};

} // namespace engine::ecs
