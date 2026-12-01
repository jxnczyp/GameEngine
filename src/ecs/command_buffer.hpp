// =============================================================================
// ECS-7 结构变更命令缓冲与同步点（command_buffer）—— internal 叶头
// 详设路径：docs/ecs/command_buffer_detailed_design.md（v1，已冻结落卷 2026-11-29）
// 单一职责：结构变更唯一合法通道（ECS-R04）：入队（O(1)）、同步点 S1/S2 事务性
//           Execute、undo 日志持有与逆序回滚编排（E-ARB-2 当前默认方案）、纪元
//           计数器递增（写侧唯一）、同步点守卫（迁移入口 DEBUG 断言上下文）
// 冻结面：同步点契约 S1/S2（ECS-R04）唯一归属本叶——v1-frozen 语义解释/演进归本叶
// 依赖：ECS-2（实体创建/销毁/占位协作）、ECS-5（迁移执行 + undo 记录上报入口）+
//       契约头（StructureEpoch 写侧唯一）
// 线程：全部 [Game]（守卫层挂接 World 直接结构变更入口；同步点外直接结构变更
//       = 旁路，ECS-5 迁移入口 DEBUG 断言第二道防线）
// 特化禁令（split_L1 §5）：批量事务调用方语义归上层，本叶 API/注释一律中性表述；
//       undo 日志内存归 World 池化（Tag=ECS，稳态零分配 MEM-R05）
// =============================================================================

#pragma once

#include "ecs/ecs_public_types.h"

#include "archetype.hpp"          // UndoRecord / ArchetypeTable
#include "core/base_types.hpp"
#include "core/containers.hpp"
#include "entity_directory.hpp"

#include <atomic>

namespace engine::ecs {

// ---- CommandWorldContext：Execute 事务上下文（ECS-1 装配注入）-----------------
// 只读窄接口（ECS-7→ECS-2/ECS-5 沿 DAG 合法边；不感知 WorldState 聚合——避免
// ECS-7 文件级 include ECS-9/ECS-10 叶头，split_L1 §4 依赖图闭合）
struct CommandWorldContext {
    EntityDirectory& directory;
    ArchetypeTable& archetypes;
    Span<Entity> singletonEntities; // 伪实体表（WorldState 存储）
    std::atomic<StructureEpoch>& epoch; // 纪元写侧（本叶 flush 递增——写侧唯一）
};

// ---- 命令记录（池化缓冲元素；变长 payload 走独立字节池）------------------------
struct CommandRecord {
    enum class Kind : u8 { Create, Add, Remove, DestroyRow, SingletonAdd, SingletonRemove };
    Kind kind;
    Entity entity;      // Create 时 = 占位实体
    ComponentId component = 0;
    u32 payloadOffset = 0; // 命令 payload 池内偏移（Add 值字节）
    u32 payloadSize = 0;
};

// ---- CommandBufferState（World 聚合持有；公共 CommandBuffer 的 state 承载）------
struct CommandBufferState {
    core::Vector<CommandRecord> cmds{core::MemTag::ECS, 256};
    u8* payload = nullptr; // 命令值字节池（Add 按值拷入）
    u32 payloadCap = 0;
    u32 payloadLen = 0;
    // Tag/容量 DMI 必填（core::Vector 无默认构造；与 cmds 同口径 256 初始容量）——
    // 缺失将隐式删除 CommandBufferState 默认构造（WorldState 聚合成员初始化硬错误）
    core::Vector<UndoRecord> undoStack{core::MemTag::ECS, 256}; // undo 日志逆序栈（ECS-5 上报记录持有）
    u8* undoPayload = nullptr;          // undo payload 池（快照/批对表）
    u32 undoCap = 0;
    u32 undoLen = 0;
    u64 structuralChanges = 0; // flush 执行计数（ECS-10 帧末快照源，W5 口径）
    u32 deadEntitySkips = 0;   // 死实体命令跳过 Warn 计数（详设 §5）
    u32 consecutiveOom = 0;    // 连续 OOM → Fatal 日志（详设 §5）
    bool executing = false;    // 同步点窗口（ECS-5 迁移守卫上下文）
    bool recorderSuspended = false;
    const CommandWorldContext* context = nullptr; // Execute 事务上下文（ECS::Init 装配）

    core::Result<void> Init();
    void Shutdown(); // 清空（未执行结构变更记 Warn）→ 池归还（详设 §4.5）
    [[nodiscard]] bool IsDrained() const noexcept { return cmds.Empty(); }
};

// ---- 装配与守卫面（ECS::Init / World 门面内部使用）------------------------------
void CmdBufferAttachWorld(CommandBufferState& state, const CommandWorldContext& context) noexcept;
// ECS-1 装配段：undo recorder 单向接口注入（ECS-7→ECS-5，world_facade §4.1 装配序）
void CmdBufferInstallUndoRecorder(CommandBufferState& state, ArchetypeTable& archetypes);
[[nodiscard]] bool CmdBufferInSyncPoint(const CommandBufferState& state) noexcept;

// ---- 入队（O(1)，<100ns 级池化追加；[Game]）------------------------------------
[[nodiscard]] Entity CmdBufferEnqueueCreate(CommandBufferState& state);
// World::Create 直建口径（ECS-1 §2.2 → ECS-2）的 flush 记账登记：实体已由门面
// 即时创建激活，本条仅登记 Create 记录，使同步点 flush 的结构变更落账覆盖
// Create（ECS-10 §8「structuralChangesThisFrame 与 flush 命令数一致」+ W5 口径：
// 计数唯一来源 = flush 落账，无旁路计数面）；flush 执行经 ApplyOne Create 幂等
// 路径（已激活 → Ok，零副作用；失败保留命令重试口径同父 §5）
void CmdBufferEnqueueCreateActivated(CommandBufferState& state, Entity entity);
void CmdBufferEnqueueAdd(CommandBufferState& state, Entity entity, ComponentId component,
                         const void* value, u32 size);
void CmdBufferEnqueueRemove(CommandBufferState& state, Entity entity, ComponentId component);
void CmdBufferEnqueueDestroyRow(CommandBufferState& state, Entity entity);
void CmdBufferEnqueueSingletonAdd(CommandBufferState& state, ComponentId component, const void* value,
                                  u32 size);
void CmdBufferEnqueueSingletonRemove(CommandBufferState& state, ComponentId component);

// ---- 同步点事务执行（[Game]；单次 flush 原子性——OOM 中途失败 → undo 逆序回滚，
// 返回 OutOfMemory，World 保持 flush 前一致；成功 → 纪元递增（写侧唯一））----------
[[nodiscard]] core::Result<void> CmdBufferExecute(CommandBufferState& state);

// ---- 销毁 / 帧末 / 计数（ECS-1 编排 + ECS-10 只读消费）--------------------------
void CmdBufferDrainForShutdown(CommandBufferState& state);   // 清空 + 残留记 Warn
void CmdBufferDebugAssertDrained(const CommandBufferState& state); // 帧末残留 DEBUG 断言
[[nodiscard]] u64 CmdBufferStructuralChanges(const CommandBufferState& state) noexcept;
void CmdBufferResetFrameCounter(CommandBufferState& state) noexcept; // 帧末归零（快照后）
[[nodiscard]] bool CmdBufferIsPending(const CommandBufferState& state, Entity entity) noexcept;

} // namespace engine::ecs
