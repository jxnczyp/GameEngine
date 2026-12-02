// =============================================================================
// Scene 模块公共 API 聚合头（scene.h）——S-6 facade 叶维护（详设 §2 唯一声明口径）
// 仅聚合：不改档位、不新增语义（split_L1 §3 S-6 行）；消费方 = App 装配/查询面。
// App 只读查询面（APP-4）唯一声明口径 = { GetTransitionState（S-4 提供）,
//   QuerySceneStats（S-6 提供） }——S-6-ARB-4 方案 A 冻结二项；一切写通道
// （StartTransition/CancelTransition/InstantiateLevel/DestroyLevel/
// InstantiatePrefab/CreatePrefabFromEntities/SerializeLevel/DeserializeLevel/
// SnapshotWorld/RestoreWorld/SetParent 及全部变更 API）不得出现在 App 依赖面声明
// ——变更通道属 Game 插件 [Game] 面（详设 §8 App 只读查询面外泄扫描口径）。
// =============================================================================
#pragma once

#include "scene/codec.hpp"
#include "scene/facade.hpp"
#include "scene/instantiate.hpp"
#include "scene/level_ops.hpp"
#include "scene/prefab.hpp"
#include "scene/scene_errors.h"
#include "scene/scene_hierarchy.h"
#include "scene/transition.hpp"
