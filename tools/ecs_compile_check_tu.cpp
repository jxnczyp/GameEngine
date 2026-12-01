// =============================================================================
// ECS 簇批合成编译验证 TU（非测试代码；不参与构建）
// 用途：clang++ -std=c++20 -Iinclude -Isrc -Wall -Wextra -Wpedantic -c 本文件 +
// 逐叶 .cpp，验证 include DAG 闭合与公共/内部头一致性（参照 core 簇批先例）
// =============================================================================

#include "ecs/ecs.hpp" // 公共门面（含契约头；-Iinclude）

// internal 叶头（include DAG 扫描面：仅允许 ecs 内部 + core；相对路径引用）
#include "../src/ecs/archetype.hpp"
#include "../src/ecs/chunk_store.hpp"
#include "../src/ecs/command_buffer.hpp"
#include "../src/ecs/component_registry.hpp"
#include "../src/ecs/entity_directory.hpp"
#include "../src/ecs/query.hpp"
#include "../src/ecs/rwset_validator.hpp"
#include "../src/ecs/scheduler.hpp"
#include "../src/ecs/stats.hpp"
#include "../src/ecs/world_state.hpp"

namespace {

// 组件/单例注册类型锚点（trivially copyable 门槛编译期验证）
struct Position {
    float x;
    float y;
    float z;
};
struct Velocity {
    float x;
    float y;
    float z;
};
struct StaticTag {};

} // namespace

ECS_COMPONENT_TRAITS(Position, "Position")
ECS_COMPONENT_TRAITS(Velocity, "Velocity")
ECS_COMPONENT_TRAITS(StaticTag, "StaticTag")

// 符号引用（防未使用告警 + 链接面验证）
void ecs_compile_check_anchor() {
    using namespace engine::ecs;
    (void)sizeof(World);
    (void)sizeof(CommandBuffer);
    (void)sizeof(QueryView);
    (void)sizeof(ChunkView);
    (void)sizeof(WorldView);
    (void)sizeof(EcsStats);
    (void)sizeof(ValidationReport);
    (void)sizeof(ComponentIdSet);
    (void)sizeof(ChunkLayout);
    (void)sizeof(UndoRecord);
    (void)sizeof(DirectoryRecord);
    (void)sizeof(QueryEntry);
    (void)sizeof(CommandBufferState);
    (void)sizeof(WorldState);
    (void)sizeof(EntityDirectory);
    (void)sizeof(ComponentRegistry);
    (void)sizeof(ChunkPool);
    (void)sizeof(ArchetypeTable);
    (void)sizeof(QueryRegistry);
    (void)sizeof(Scheduler);
    (void)sizeof(StatsCollector);
}
