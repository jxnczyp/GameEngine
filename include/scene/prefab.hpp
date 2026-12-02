// =============================================================================
// Scene S-3 Prefab（prefab）· 契约头（prefab.hpp）
// 详设路径：docs/scene/prefab_detailed_design.md（v1.1，评审通过批次 2 叶子评审
//           2026-11-28，已冻结落卷 2026-11-29）——逐条实现，不裁剪不改写。
// 契约锚点：父详设 docs/scene_module_detailed_design.md §2.3 全部（Prefab 行：实例化
//           语义 v1-frozen / 嵌套覆盖 v1-evolving——S-ARB-2 立项后演进，签名不变）/
//           §3（所有权：Prefab 数据归 Asset Record、实例化产物 Entity 归 ECS World）/
//           §5（Prefab 未 Ready 行、嵌套超深行）/§7（schemaId=0x0003、.kprefab 文本
//           调试态）/§8 Prefab 类测试点（含 CreatePrefabFromEntities 往返）；
//           docs/scene/split_L1.md §3 S-3 行、§4 依赖子图（拓扑序 S-2→S-3，依赖单向
//           S-3→S-2）、§5 特化禁令（禁反向依赖 S-2）。
// 上游依赖（单向）：模块内 S-2（实例化核心复用——经 S-5b 公开反序列化链消费同一共享
//           分发器实现单元，S-5b-ARB-4 口径，交付报告偏差注记 ②）、S-5b（LevelIR/
//           SerializeLevel/DeserializeLevel，契约头 include/scene/level_ops.hpp 已交付）；
//           模块级 ECS（CommandBuffer）、Asset（PrefabHandle/LoadState）、Core（Result）、
//           Math（TransformPayload——布局唯一定义点 S-1 契约头，本叶仅消费不重复定义）。
// 禁边：Renderer/RAHI/Physics/Editor/App 一切符号（X08）；S-2 反向调用点（禁 S-2→S-3）；
//           事务状态机直调（S-4）；缓存 Entity/组件指针。
// 【交付注记】include/asset/asset_handle.h 按 Asset 冻结契约物理落位引用（DEP-R12：
//           include/ 根，契约头归属 include/）；Asset 模块交付前为编译缺口（交付报告
//           偏差注记 ⑥——集成缝 A/B 与本 include 同批裁决）。
// 错误码：NotReady=0x0008_0001（镜像常量，level_ops.hpp MigratorMissing 先例——
//           Scene 段编号唯一定义点 = scene_errors.h，S-6 维护，本叶零私增）；
//           嵌套超深/输入非法 = InvalidParam（Core 通用段 0x0001_0002，镜像 =
//           scene_hierarchy.h kErrorSceneInvalidParam）。
// 线程：全部 [Game]（结构变更唯一合法通道 = CommandBuffer，ECS-R04）。
// 内存：序列化临时经 TextWriter（Tag=Serialization，低频路径）；实例化解码/分发临时
//           经 S-5b 内部瞬态 arena；本叶零常驻容器（MEM-R05）。
// 签名落位注记（交付报告偏差注记 ①）：详设伪码 "-> Entity" 为成功值域描述，NotReady
//           经 "Result 通道" 上抛（详设 §2/§5 两处明示）——按 API-R04 显式成功/失败
//           终态口径落位为 Result<Entity>；CreatePrefabFromEntities = Result<PrefabHandle>
//           （伪码逐字）。两签名 v1-frozen。
// =============================================================================

#pragma once

#include "asset/asset_handle.h"
#include "core/base_types.hpp"
#include "ecs/ecs.hpp"
#include "scene/level_ops.hpp"
#include "scene/scene_hierarchy.h"

#include <span>
#include <string_view>

#include "scene/scene_errors.h"
namespace engine::scene {

// ---- PrefabHandle（v1-frozen；"Prefab" 资源句柄 = Asset 句柄）--------------------
// "Prefab" 资源类型由 S-6 注册（CPU-only 直通：解码产物落 Record 后即 Ready——
// docs/asset/gpu_assembly_detailed_design.md §5 T-1 表达位）；解码产物 = Scene 文档
// 序列（详设 §7 共用格式 schemaId=0x0003），句柄载荷类型落位 LevelIR（解码 IR 唯一
// 定义点 = S-5b 契约头，本叶仅消费）。
using PrefabHandle = asset::AssetHandle<LevelIR>;


// =============================================================================
// §2 对外公开 API（签名 v1-frozen；全部 [Game]）
// =============================================================================

// [Game] 扁平实例化（M6 口径；嵌套实例与覆盖 patch = S-ARB-2 挂起，本叶不实现）。
// 时序：LoadState 查询（未 Ready → kErrorSceneNotReady 即返，不阻塞等待）→ Prefab
// 包裹容器（单文档；每顶层成员一 "member" 子节点，"data" 块承载该成员标准 Scene
// 单文档——M6 容器定案 v2）逐成员切片经 S-5b 反序列化链写入 CommandBuffer（共享
// 分发器 = S-2 实例化核心同源实现单元，S-5b-ARB-4；结构变更全部入队，flush 归调用
// 方）→ 根实体应用传入 TransformPayload（经 S-1 挂接规则：根 = RootSet 挂根 + 邻接
// 链冻结布局重建；调用方变换以 Remove→Add 覆盖序生效）→ 返回根实体句柄（span 首
// 顶层实体对应实例；flush 前为占位语义，ECS-7 §2.3 值语义）。
// 嵌套深度防护：解码侧 codec kMaxParseDepth=64 先行兜底（超深显式失败——前瞻防护
// 口径，S-ARB-2 立项即生效）。
// 空 Prefab（0 文档）边界：返回 Ok(Null)（0 实体 0 命令，详设 §8 边界用例）。
[[nodiscard]] core::Result<ecs::Entity> InstantiatePrefab(PrefabHandle prefab,
                                                          TransformPayload rootTransform,
                                                          ecs::CommandBuffer& commands);

// [Game] 编辑器用反向生成：实体集校验（空集拒绝；悬垂/非法实体集合整体拒绝，不部分
// 生成）→ 嵌套深度防护（>64 → InvalidParam + 告警，S-3-ARB-3=A 硬上限）→ 顶层归并
// 归约（去重 + 剔除其他成员后代——scope=实体集仅顶层实体产出成员文档）→ 经 S-5b
// 序列化路径（SerializeLevel 同链路）产出 Prefab 包裹容器（单文档，.kprefab 文本
// 调试态，schemaId=0x0003——M6 容器定案 v2）→ Asset 注册返回 PrefabHandle
//（S-3-ARB-2=A 经 Asset 公共 API 注册调用）。序列化路径失败显式上抛（钩子缺失/
// 编码失败无静默降级）；Asset 注册失败不产出半成品句柄（详设 §5）。
[[nodiscard]] core::Result<PrefabHandle> CreatePrefabFromEntities(
    std::span<const ecs::Entity> entities, ecs::CommandBuffer& commands);

} // namespace engine::scene
