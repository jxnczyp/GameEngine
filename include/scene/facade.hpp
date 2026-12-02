// =============================================================================
// Scene S-6 模块门面与观测（facade）· 契约头（facade.hpp）
// 详设路径：docs/scene/facade_detailed_design.md（v1.1，评审通过批次 2 叶子评审
//           2026-11-28，已冻结落卷 2026-11-29）——逐条实现，不裁剪不改写。
// 契约锚点：父详设 docs/scene_module_detailed_design.md §2.5 全部（SceneStats/
//           QuerySceneStats/错误码子表）、§2.6（ABI 稳定性总表模块级登记——本叶
//           维护）、§4.1（初始化全部）、§4.4（关停编排段）、§6（常驻 ≤4MB 汇总
//           口径）、§8（合规行）；docs/scene/split_L1.md §3 S-6 行（App 只读查询
//           面唯一声明口径）、§4 依赖子图（拓扑序第 7 位，触 S-1/S-4/S-5b）、
//           §5 特化禁令（禁外泄写通道/禁错误码私增）。
// ABI 档位：SceneInit/SceneShutdown/QuerySceneStats 签名 v1-frozen（模块级 ABI
//           总表登记归本叶维护）；SceneStats 字段 v1-evolving；SceneConfig
//           v1-evolving（S-6-ARB-3 方案 A：v1 空结构占位）。
// 依赖边界（详设 §1.3）：模块内 S-1/S-4/S-5b 桥接面；模块级 ECS/Asset/Core。
//           **零 Profiler 符号（S-6-ARB-2 方案 B，2026-11-28——打点产生侧归 S-4，
//           lastTransitionCommitMs 经 S-4 打点产物直读聚合）**；禁 Renderer/
//           RAHI/Physics/Editor/App 一切符号（X08 合规扫描口径登记点）。
// 线程标注：SceneInit/SceneShutdown [Game]；QuerySceneStats [Any]。
// 错误码：Scene 段唯一定义点 = scene_errors.h（本叶维护者——非私增者，编号增补
//         须经父详设 §2.5 表 + ARB 流程）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"

namespace engine::scene {

// =============================================================================
// SceneConfig（v1-evolving；S-6-ARB-3 方案 A：v1 空结构占位——预留字段随 S-3/S-1
// 可配置项需求立项，经本承载点统一登记）
// =============================================================================
struct SceneConfig {};

// =============================================================================
// SceneStats（v1-evolving；详设 §2 四字段聚合口径）
// =============================================================================
struct SceneStats {
    core::u64 entityCount = 0;            // 聚合自 S-1/ECS 遍历口径
    core::u32 hierarchyDepthMax = 0;      // 聚合自 S-1（RootSet 根子树深度遍历）
    core::u32 activeTransitions = 0;      // 聚合自 S-4（单活跃事务互斥口径）
    core::u64 lastTransitionCommitMs = 0; // 消费 S-4 提交耗时打点产物（S-6-ARB-2 方案 B）
};

// =============================================================================
// 模块生命周期门面（签名 v1-frozen）
// =============================================================================

// [Game] 装配期由 App 调用；预算 <10ms（父详设 §4.1），O(注册项数)。
// 编排（详设 §4）：注册 Hierarchy/RootSet 组件（经 S-1 提供侧，钩子归 ECS 注册表
// 口径）→ 向 Asset 注册 "Level"/"Prefab" 资源类型（loader=文本/二进制反序列化钩子
// 桥接 S-5b [IO] 执行；gpuAssembler=空实现——CPU-only blob 不入 GPU 账本，
// S-6-ARB-1 经 AS-5 回填可表达；evictor=释放反序列化块；memoryBudgetShare=0.0）
// → 错误码/ABI 模块级登记生效。重复 Init / 注册冲突失败 → 具名拒绝（详设 §5，
// 装配中止，失败码透传缺哪项报告哪项）。
[[nodiscard]] core::Result<void> SceneInit(SceneConfig config = {});

// [Game] 停产帧编排（THR-R09 段内）；O(活跃 Level 数)。取消活跃 transition（仅
// WaitingAssets 窗口；Committing 态取消非法——编排等待而非强杀）→ 全部 Level 实体
// Destroy（命令缓冲 flush）→ 各 Level 引用结算（Asset §2.5 SubmitRefDeltas）→
// 迁移器注册表保留（S-5b，进程级）→ 桥接拆除。关停后一切 API 调用拒绝（详设 §3
// 生命周期口径；void/值返回契约无 Result 通道——具名错误经日志通道承载）。
void SceneShutdown() noexcept;

// [Any] 按需查询（无每帧轮询义务，详设 §4；S-6-ARB-5 方案 A：调用即聚合，无缓存
// 一致性负担）。四字段聚合；悬垂聚合代际失效跳过（同 S-1 自愈口径，不崩溃）；
// 关停/未初始化态 → 零值快照 + 具名日志（API-R04 不静默）。
[[nodiscard]] SceneStats QuerySceneStats() noexcept;

// =============================================================================
// App 只读查询面（APP-4 依赖面，02 层契约 + App split_L1 v1.2 APP4-T4 口径）
// ——唯一声明口径（S-6-ARB-4 方案 A 冻结二项）：
//   { GetTransitionState（S-4 提供，声明归本叶维护的 scene.h 聚合面）,
//     QuerySceneStats（本叶提供） }
// 一切写通道（StartTransition/CancelTransition/InstantiateLevel/DestroyLevel/
// InstantiatePrefab/CreatePrefabFromEntities/SerializeLevel/DeserializeLevel/
// SnapshotWorld/RestoreWorld/SetParent 及全部变更 API）不得出现在 App 依赖面声明
// ——变更通道属 Game 插件 [Game] 面（详设 §8 App 只读查询面外泄扫描口径）。
// =============================================================================
// scene.h：公共 API 聚合头（仅聚合，不改档位、不新增语义）——本叶维护（详设 §2）。
// scene_errors.h：错误码 Scene 段 0x0008_xxxx 唯一定义点——本叶维护（详设 §2）。

}  // namespace engine::scene
