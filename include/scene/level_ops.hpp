// =============================================================================
// Scene S-5b 序列化编排/迁移/快照（level_ops）· 契约头（level_ops.hpp）
// 详设路径：docs/scene/level_ops_detailed_design.md（v1.1，评审通过批次 2 叶子评审
//           2026-11-28，已冻结落卷 2026-11-29）——逐条实现，不裁剪不改写。
// 契约锚点：父详设 docs/scene_module_detailed_design.md §2.4（四 API）/§4.1（钩子
//           归属=登记侧）/§4.4（迁移器注册表保留）/§5（失败行）/§6（往返预算）/
//           §7 全部/§8（迁移链用例）；docs/scene/split_L1.md §3 S-5b 行（解码 IR
//           唯一定义点）、§4 依赖子图（本叶无任何向下游出边——S-5b→S-2 反向出边
//           禁令维持，S-5b-ARB-4 共享分发器唯一归属本叶无出边侧）。
// 上游依赖（单向）：模块内 S-5a codec（Reader/Writer/NodeTree/版本头字段原语，
//           契约头 include/scene/codec.hpp 已交付——类型均在 engine::scene 命名
//           空间，本头直接消费不带模块前缀）；模块级 ECS（World 遍历/
//           CommandBuffer/serializer 钩子）；模块内 S-1（HierarchyPayload 冻结
//           布局/RootSet）；Core（Result/arena/binser 版本头，序列化临时经调用方
//           arena——MEM-R05）。禁止 Renderer/RAHI/Physics/Editor/App/Asset 一切
//           符号（详设 §1.3）。
// 错误码：MigratorMissing=0x0008_0003（Scene 段）、VersionMismatch=0x0005_0003
//           （Asset 段复用声明，非依赖）——唯一定义点 = scene_errors.h（S-6 维护），
//           本头为镜像常量（scene_hierarchy.h kErrorSceneInvalidParam 先例），
//           零私增编号；迁移执行失败 = 失败码透传（S-5b-ARB-1 倾向 A 未走 ARB 前
//           不单方增补编号，原因链保留最深失败）。
// 格式版本：schemaId/version 唯一定义点 = codec.hpp（kSceneSchemaId=0x0003 /
//           kSceneFormatVersion=1，文本与二进制共用——codec 叶契约对齐基准）。
// 内存：序列化/解码临时内存全部经调用方 arena（本头 API 内部为瞬态 arena，MEM-R02
//           用完即弃）；迁移器注册表为进程级存续（详设 §4.4 关停后保留）。
// 线程：全部 [Game]（结构变更经 CommandBuffer，ECS-R04）；迁移器注册 [Game] 初始化期。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "core/binser.hpp"
#include "core/memory.hpp"
#include "ecs/ecs.hpp"
#include "scene/codec.hpp"
#include "scene/scene_hierarchy.h"

#include <span>
#include <string_view>

namespace engine::scene {

// ---- 错误码（镜像常量；唯一定义点 = scene_errors.h，本叶零私增编号）------------
// 迁移链缺失/中断（跳级缺中间级/末级缺）→ MigratorMissing（详设 §2/§5：不静默
// 跳过、不回退为未迁移装载）。
inline constexpr core::ErrorCode kErrorSceneMigratorMissing = 0x0008'0003;
// 版本头校验失败（不匹配/文件版本新于运行时）→ 复用 Asset 段 0x0005_0003
//（.kbin 与运行时资源格式同源——复用声明，非依赖；详设 §1.3/§2）。
inline constexpr core::ErrorCode kErrorSceneVersionMismatch = 0x0005'0003;

// =============================================================================
// 解码 IR（LevelIR）——本叶契约头唯一定义点，v1-evolving（演进须联动 S-2 消费面
// 评审，split_L1 §7 越界提示）。S-2 仅消费类型 + 共享分发器，无行为语义。
// 【落位注记】详设 §2 记契约头物理名 scene_level_ir.h；本簇机读产物布局契约
// （派发包「产物布局（机读契约，禁自创）」）指定本叶公共头 = include/scene/
// level_ops.hpp 单文件——IR 定义落位于此，偏差已登记交付报告（工单待确认）。
// IR 承载 = codec NodeTree 三层（codec 契约 §3 v1.1：root 主指针 + arena 回指，
// 构建面 = TreeNode 9 API，解码产物 build_arena=null 只读）：
//   实体节点 = TreeNode{name="entity"}；组件 = 实体节点子节点 {name="component",
//   kv 匿名块 {"id"=<ComponentId 十进制，SetU64/FindU64>} + 字节块 {"data"=<组件
//   POD 原始内存，SetBlock arena 拷贝，MEM-R08>}；子实体 = name="entity" 的
//   children 递归嵌套（= 层级，序 = AddChild 序）；未知节点/块/字段保留透传
//   （codec §5），分发器跳过不丢弃（迁移决策归本叶迁移器）。
//   版本头 = codec 双载体原语（WriteSchemaVersionHeader/ReadSchemaVersionHeader
//   的 Writer/Reader 双重载）——文本与二进制路径对称，详设 §4 时序全路径成立。
// =============================================================================
struct LevelIR {
    core::VersionedHeader header{}; // {schemaId=0x0003, version}（校验/迁移决策归本叶）
    const NodeTree* tree = nullptr; // 节点树视图（arena 承载，解码产物/调用方构建）
    core::FrameArena* arena = nullptr; // 承载 arena（生命周期须覆盖本 IR 消费窗）
};

// =============================================================================
// 共享钩子分发器实现单元（S-5b-ARB-4 已放行落定，UE 对标放行 16 单⑬，方案 A）：
// DeserializeLevel 与 S-2 InstantiateLevel 的实体构建共用同一实现单元；唯一归属
// 本叶（无出边侧），S-2 经既有 S-2→S-5b 单向边消费本入口；禁 S-5b→S-2 反向出边。
// [Game] 两遍式：先全树结构校验（未注册组件跳过 + Warn 计数——丢数据显式化；
// 块长/结构非法 → InvalidParam 显式失败），校验通过后才入队任何命令（不产出
// 半截实体集，详设 §5）。层级/根集为结构数据：按 children 嵌套重建
// HierarchyPayload + RootSet（Scene.Hierarchy/Scene.RootSet 结构组件不消费
// 字节块——结构面经冻结布局重建，详设 §1.2）。实体写入仅经 CommandBuffer
// 入队（ECS-R04），同步点 flush 归调用方。
// 返回：创建实体数。
// =============================================================================
[[nodiscard]] core::Result<core::u32> DispatchLevelIr(const LevelIR& ir, ecs::CommandBuffer& commands);

// =============================================================================
// §2 四 API（签名 v1-frozen；Writer/Reader 双形态 = 详设 §2 泛型 Writer&/Reader&
// 按格式落位为 codec 叶 TextWriter / core::BinaryWriter 重载，FormatKind 逐字保留）
// =============================================================================

// [Game] rootScope 子树遍历（含自身，经 S-1 层级结构只读访问）→ 逐组件钩子读出
// → S-5a EncodeText/EncodeBinary 写出。rootScope 悬垂/非法 → InvalidParam。
// 版本头经 S-5a WriteSchemaVersionHeader 先行写出（组合口径 §4，双载体对称）。
[[nodiscard]] core::Result<void> SerializeLevel(ecs::Entity rootScope, TextWriter& writer,
                                                FormatKind format);
[[nodiscard]] core::Result<void> SerializeLevel(ecs::Entity rootScope, core::BinaryWriter& writer,
                                                FormatKind format);

// [Game] 解码 → 迁移链自动执行（vN→vN+1→…→vCurrent 逐级不跳步；链闭合预检，
// 缺级 → MigratorMissing；执行失败 = 失败码透传）→ 逐实体逐组件经共享分发器写入
// CommandBuffer（调用方负责同步点 flush）。版本号相等 = 零迁移直通；文件版本新于
// 运行时 → VersionMismatch（0x0005_0003 复用）。版本头经 ReadSchemaVersionHeader
// 前置于解码（组合口径 §4；文本/二进制双载体对称——详设 §4 时序全路径成立）。
// 返回：实体数。
[[nodiscard]] core::Result<core::u32> DeserializeLevel(TextReader& reader, ecs::CommandBuffer& commands);
[[nodiscard]] core::Result<core::u32> DeserializeLevel(core::BinaryReader& reader, ecs::CommandBuffer& commands);

// [Game] Play 快照：声明式 serializableSet 集合过滤（非模块特判——物理与渲染态
// 不快照以集合声明实现）；遍历全根集子树；产物 = 内存 BinaryWriter（非持久化，
// 不承诺跨版本——禁跨版本承诺，split_L1 特化禁令）。空集显式传入 = 合法边界
// 用例（全跳过 + 全量告警清单）；S-5b-ARB-3 倾向 A（缺省=全已注册）未落定前
// 不增设缺省重载（签名 v1-frozen）。
[[nodiscard]] core::Result<void> SnapshotWorld(std::span<const ecs::ComponentId> serializableSet,
                                               core::BinaryWriter& writer);

// [Game] Play 快照还原：单 CommandBuffer flush 原子事务（唯一路径）；复用 ECS §4.3
// 事务级回滚载体（Execute OOM undo 逆序回滚，不自建快照回滚机制）。快照为非持久化
// 产物：版本必须与运行时逐字相等（零迁移直通口径，不执行迁移链）；中途失败 =
// 事务回滚至播放前状态 + 快照保留可重试（P1-5）。恢复语义 = 重建快照实体集
//（增量重建；播放期增量销毁的回收编排归 S-4 事务层，详设 §1.2 不做事务状态机）。
[[nodiscard]] core::Result<void> RestoreWorld(core::BinaryReader& reader);

// =============================================================================
// 迁移器注册表（Scene 自有、进程级存续，详设 §4.4 关停后保留；本叶唯一注册表，
// 禁第二注册表）。命名/签名与 Asset §2.9 双模块一致（v1-evolving 档位）。
// [Game] 初始化期（App 装配期经 S-6 桥接调用）；逐级注册（toVer = fromVer + 1，
// 链式不跳步口径在注册面同约束）与重复注册同 (schemaId,fromVer,toVer) → 拒绝
//（InvalidParam，详设 §8 边界拒绝语义）；DEBUG 初始化期单线程断言。
// 迁移器作用于解码后 NodeTree（原地变换，arena 承载）；失败码经 Result 透传。
// =============================================================================
using MigrateFn = core::Result<void> (*)(NodeTree& ir, core::FrameArena& arena);

[[nodiscard]] core::Result<void> RegisterMigrator(core::u16 schemaId, core::u16 fromVer,
                                                  core::u16 toVer, MigrateFn fn);

} // namespace engine::scene
