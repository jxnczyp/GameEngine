// =============================================================================
// Scene S-1 层级组织（hierarchy）· 内部头（hierarchy_internal.hpp）
// 权威契约 = docs/scene/hierarchy_detailed_design.md（v1，已冻结落卷）；
// 本头为叶内实现单元的声明落点（详设 §2：「depth 级联更新、RootSet 维护、悬垂
// 自愈为内部实现单元，不单列公共签名」）——非对外公共 API 面，仅供本叶实现与
// 测试锚点（详设 §8 异常行）及下游 [Game] 路径（S-2 销毁后收敛）按需调用。
// 公共契约唯一定义点 = include/scene/scene_hierarchy.h，本头不得复述公共签名。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "ecs/ecs.hpp"

namespace engine::scene {

// [Game] 悬垂结构自愈（详设 §4/§5：遍历路径惰性触发——父句柄代际失效 → 跳过 +
// DEBUG 告警计数 → 子树重挂根）。全量扫描 Hierarchy 组件（ECS 查询快照，遍历只读
// 不受入队影响），逐悬垂项重挂：parent/next 清零、depth 级联归零、RootSet 追加 +
// 死根句柄压实（保序）。命令一律入队，结构生效 = 调用方 flush 同步点。
// 容量耗尽（RootSet 满）时该悬垂项保持跳过语义 + DEBUG 告警计数（显式降级，
// 不崩溃——代际句柄保证），其余项照常收敛。
void RepairDanglingHierarchy(ecs::CommandBuffer& commands);

// DEBUG 告警计数读回（详设 §5「DEBUG 告警计数」的可观测锚点；叶内状态仅此一项
// 计数器，无常驻容器；S-6 统计聚合的登记点，非对外契约面）。
[[nodiscard]] core::u32 DebugDanglingSkipCount() noexcept;

} // namespace engine::scene
