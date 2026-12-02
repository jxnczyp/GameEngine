// =============================================================================
// Scene S-2 实例化（instantiate）· 契约头（instantiate.hpp）
// 详设路径：docs/scene/instantiate_detailed_design.md（v1.1，评审通过批次 2 叶子
//           评审 2026-11-28，已冻结落卷 2026-11-29）——逐条实现，不裁剪不改写。
// 契约锚点：父详设 docs/scene_module_detailed_design.md §2.1（InstantiateLevel/
//           DestroyLevel 签名 v1-frozen）/§3（所有权条目）/§4.3（引用结算段）/
//           §5（NotReady 行）/§6（InstantiateLevel 预算）/§8（实例化用例、引用
//           守恒行）；docs/scene/split_L1.md §3 S-2 行、§4 依赖子图
//           （S-5a→S-5b→S-1→S-2→S-3→S-4→S-6）、§5 特化禁令。
// 职责："编目数据 → 活实体"的唯一执行者：Level 解码 IR → 实体与组件（钩子分发
//           经 S-5b 共享分发器 DispatchLevelIr——S-5b-ARB-4 落定，单向消费，禁
//           S-5b→S-2 反向出边）；Level 实体集销毁 + Asset §2.5 SubmitRefDeltas
//           批量引用结算（P1-6 协作契约）。
// 上游依赖（单向）：模块内 S-5b（LevelIR 类型 + 共享分发器）、S-1（RootSet 结构
//           读面 + 悬垂自愈承接）；模块级 ECS（World/CommandBuffer）、Asset
//           （GetLoadState 查询 / SubmitRefDeltas 批量结算——模块级允许边 §1.3）、
//           Core（Result/Handle）、Math（TransformPayload POD 经钩子块拷贝写入，
//           本叶零字段感知）。禁止 Renderer/RAHI/Physics/Editor/App 一切符号
//           （X08：组件 Payload 一律经 serializer 钩子通用路径写入，不感知
//           RigidBody/Mesh 字段）。
// 错误码：NotReady=0x0008_0001（Scene 段）；构建中途失败 → InvalidParam（Core
//           通用段，复用 scene_hierarchy.h kErrorSceneInvalidParam 镜像）。
//           唯一定义点 = scene_errors.h（S-6 维护），本头镜像常量零私增编号。
// 所有权：Level/Prefab 数据归 Asset Record（资源）；实例化后的 Entity 归 ECS
//           World；本叶不持有实体数据；IR 只读消费不缓存（归调用方 arena）；
//           会话登记（本 Level 引用的资源 Guid 集合）生命周期 = Level 实体集
//           存续期（Tag=Scene 引擎容器承载，MEM-R01）。
// 线程：全部 [Game]（结构变更唯一合法通道 = CommandBuffer 入队，ECS-R04）。
// =============================================================================

#pragma once

#include "asset/asset.h" // Asset 冻结契约聚合头（唯一声明点：AssetHandle/LoadState/RefDelta/GetLoadState/SubmitRefDeltas）——上游实现可尚未落盘，v1.7 口径按冻结契约编码，集成正确性由簇级编译验证兜底
#include "core/base_types.hpp"
#include "ecs/ecs.hpp"
#include "scene/level_ops.hpp" // LevelIR 唯一定义点 + DispatchLevelIr 共享分发器（S-2→S-5b 单向消费边）

#include "scene/scene_errors.h"
namespace engine::scene {


// ---- LevelHandle（v1-frozen：Asset 句柄，资源类型 "Level"）--------------------
// 【落位注记】父详设 §2.1 记 LevelHandle 为模块级 v1-frozen 类型（模块聚合归属
// S-6 登记）；本簇机读产物布局指定本叶公共头单文件，类型落位于此——S-6 聚合登记
// 时迁出（偏差登记见交付报告，level_ops.hpp LevelIR 落位注记同口径先例）。
// 类型参数 = 场景侧资源类型标记（Audio ClipHandle→AssetHandle<AudioClip> 先例
// 同构；Asset 契约：AssetHandle<T> = core::Handle<T> 弱票据，Owner=Asset 注册表）。
struct LevelResource {}; // 资源类型 "Level" 场景侧标记（零成员——纯类型轨）
using LevelHandle = asset::AssetHandle<LevelResource>;

// =============================================================================
// §2 对外公开 API 契约（InstantiateLevel/DestroyLevel 签名 v1-frozen，详设 §2.6）
// =============================================================================

// [Game] Level 解码 IR → 活实体（返回实例化实体数）。
// 时序（详设 §4）：LoadState 查询（未 Ready → Result{0x0008_0001 NotReady}，立即
// 返回，不阻塞等待）→ IR→实体构建核心 BuildEntitiesFromIR（钩子分发经 S-5b 共享
// 分发器，含 Renderer/Physics 注册组件 Payload——经钩子通用路径，X08 合规；层级/
// 根集经 S-1 冻结布局重建）→ 本 Level 引用的资源 Guid 集合随实例化登记 + 经
// Asset §2.5 SubmitRefDeltas 批量提交 +1 delta（P1-6 引用守恒——§8 往返 delta
// 对账闭合；批量接口，禁逐实体提交，split_L1 §8.2）。
// 构建中途失败（IR 结构非法/钩子错误）：立即停止追加命令返回错误码；已入队命令
// 处置权归调用方（S-2-ARB-1 倾向 A——S-4 编排同一 flush 原子事务，失败即整体不
// flush；编辑器路径经命令缓冲丢弃）。
[[nodiscard]] core::Result<core::u32> InstantiateLevel(LevelHandle level, ecs::CommandBuffer& commands);

// [Game] Level 实体集销毁（返回销毁实体数）。
// 时序（详设 §4）：实体集销毁命令（CommandBuffer，经 S-1 RootSet 子树遍历——
// 单活跃 Level 假设下调用方约束，本叶不设限，§8 边界口径）→ 引用 delta 计算
//（实例化登记的 Guid 集合）→ Asset §2.5 SubmitRefDeltas 批量提交 -1 delta
//（销毁同步点，P1-6 协作契约）→ 返回销毁实体数。
// 未登记会话（未实例化/重复销毁）→ 零处置返回 0（不崩溃，§8 边界用例）。
// RootSet 残留死句柄由 S-1 悬垂自愈收敛（S-1 契约内建，本叶不重写结构数据）。
[[nodiscard]] core::u32 DestroyLevel(LevelHandle level, ecs::CommandBuffer& commands);

// =============================================================================
// 模块内复用面（S-3 InstantiatePrefab 消费；不列入模块对外聚合头——聚合归属
// S-6 登记，DispatchLevelIr 头内复用面同口径先例）。
// =============================================================================

// [Game] IR→实体构建核心（S-3 复用）：视图预检（tree/root 空 = 结构非法显式失败）
// → S-5b 共享分发器 DispatchLevelIr（S-5b-ARB-4 落定——与 DeserializeLevel 同一
// 实现单元，本叶单向消费，禁 S-5b→S-2 反向出边；UE 共享实例化路径同构）。
[[nodiscard]] core::Result<core::u32> BuildEntitiesFromIR(const LevelIR& ir, ecs::CommandBuffer& commands);

} // namespace engine::scene
