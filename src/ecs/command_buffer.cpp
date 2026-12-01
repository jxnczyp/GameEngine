// =============================================================================
// ECS-7 结构变更命令缓冲与同步点（command_buffer）—— 实现
// 详设：docs/ecs/command_buffer_detailed_design.md（v1 冻结）；split_L1 §3 ECS-7
// 每帧时序（详设 §4.2，节拍由 App 驱动）：
//   [S1] Execute（消费累积结构变更）→ RunSystems(PrePhysics) → Physics 步进
//   → RunSystems(PostPhysics) → [S2] Execute → RunSystems(PreRender)
//   → 帧末：统计落账 + 未 flush 残留命令 DEBUG 断言
// =============================================================================

#include "command_buffer.hpp"

#include "../include/ecs/ecs.hpp" // 公共门面（CommandBuffer / detail 后端声明）
#include "core/memory.hpp"

#include <cstring>

namespace engine::ecs {

namespace {
// ---- 变长字节池追加（命令值 / undo 素材共用原语；扩容翻倍，失败保持原池）------
bool PoolAppend(u8** pool, u32* cap, u32* len, const void* data, u32 bytes) noexcept {
    if (*len + bytes > *cap) {
        u32 newCap = *cap == 0 ? 4096 : *cap * 2;
        while (newCap < *len + bytes) {
            newCap *= 2;
        }
        auto* next = static_cast<u8*>(core::MemAlloc(newCap, 64, core::MemTag::ECS));
        if (next == nullptr) {
            return false;
        }
        if (*len != 0) {
            std::memcpy(next, *pool, *len); // 0 长度跳过：memcpy 实参禁 null（UB 面）
        }
        core::MemFree(*pool);
        *pool = next;
        *cap = newCap;
    }
    std::memcpy(*pool + *len, data, bytes);
    *len += bytes;
    return true;
}

// ---- undo recorder 汇聚点（ECS-5 上报 → 本叶池化缓冲持有；ECS-1 装配注入）------
void UndoSink(void* userData, const UndoRecord& record, const void* payload, u32 payloadSize) {
    auto* state = static_cast<CommandBufferState*>(userData);
    if (state->recorderSuspended) {
        return; // 回滚路径不产生新记录
    }
    u32 offset = state->undoLen;
    if (payloadSize > 0 && !PoolAppend(&state->undoPayload, &state->undoCap, &state->undoLen,
                                       payload, payloadSize)) {
        core::Log(core::LogLevel::Error, "ecs.cmdbuffer", "undo payload 池扩容 OOM——记录丢弃（事务将失败回滚）");
        return;
    }
    UndoRecord copy = record;
    copy.payloadOffset = offset;
    copy.payloadSize = payloadSize;
    if (!state->undoStack.Push(copy)) {
        core::Log(core::LogLevel::Error, "ecs.cmdbuffer", "undo 栈扩容 OOM——事务将失败回滚");
    }
}

void Enqueue(CommandBufferState& state, CommandRecord::Kind kind, Entity entity,
             ComponentId component, const void* payload, u32 payloadSize) {
    u32 offset = state.payloadLen;
    if (payloadSize > 0 && !PoolAppend(&state.payload, &state.payloadCap, &state.payloadLen,
                                       payload, payloadSize)) {
        core::Log(core::LogLevel::Error, "ecs.cmdbuffer", "命令 payload 池扩容 OOM——命令丢弃（上层转 Result/OOM 路径）");
        return;
    }
    if (!state.cmds.Push(CommandRecord{kind, entity, component, offset, payloadSize})) {
        core::Log(core::LogLevel::Error, "ecs.cmdbuffer", "命令队列扩容 OOM——命令丢弃");
    }
}
} // namespace

core::Result<void> CommandBufferState::Init() {
    payload = static_cast<u8*>(core::MemAlloc(4096, 64, core::MemTag::ECS));
    undoPayload = static_cast<u8*>(core::MemAlloc(4096, 64, core::MemTag::ECS));
    if (payload == nullptr || undoPayload == nullptr) {
        return core::MakeErr<void>(kErrorOutOfMemory, "command_buffer 缓冲池");
    }
    payloadCap = 4096;
    undoCap = 4096;
    return core::MakeOk();
}

void CommandBufferState::Shutdown() {
    if (!cmds.Empty()) {
        core::Log(core::LogLevel::Warn, "ecs.cmdbuffer", "Shutdown 清空命令缓冲：{} 条未执行结构变更（父 §4.4）",
                  cmds.Size());
    }
    cmds.Clear();
    undoStack.Clear();
    payloadLen = 0;
    undoLen = 0;
    core::MemFree(payload);
    core::MemFree(undoPayload);
    payload = nullptr;
    undoPayload = nullptr;
}

void CmdBufferAttachWorld(CommandBufferState& state, const CommandWorldContext& context) noexcept {
    state.context = &context;
}

void CmdBufferInstallUndoRecorder(CommandBufferState& state, ArchetypeTable& archetypes) {
    archetypes.SetUndoRecorder(&UndoSink, &state); // 单向接口装配（ECS-1 §4.1 装配序）
}

bool CmdBufferInSyncPoint(const CommandBufferState& state) noexcept { return state.executing; }

Entity CmdBufferEnqueueCreate(CommandBufferState& state) {
    Entity placeholder = state.context->directory.CreateReserved(); // 占位语义（§2.3）
    if (placeholder.IsValid()) {
        Enqueue(state, CommandRecord::Kind::Create, placeholder, 0, nullptr, 0);
    }
    return placeholder;
}

void CmdBufferEnqueueCreateActivated(CommandBufferState& state, Entity entity) {
    // 仅登记记账记录：实体已激活，flush 时走 ApplyOne Create 幂等路径（已激活 → Ok）
    Enqueue(state, CommandRecord::Kind::Create, entity, 0, nullptr, 0);
}

void CmdBufferEnqueueAdd(CommandBufferState& state, Entity entity, ComponentId component,
                         const void* value, u32 size) {
#ifndef NDEBUG
    if (!state.context->directory.IsAlive(entity)) {
        core::Log(core::LogLevel::Warn, "ecs.cmdbuffer", "Add 入队引用死实体/占位（index={} gen={}）——flush 将跳过",
                  entity.index, entity.gen);
    }
#endif
    Enqueue(state, CommandRecord::Kind::Add, entity, component, value, size);
}

void CmdBufferEnqueueRemove(CommandBufferState& state, Entity entity, ComponentId component) {
    Enqueue(state, CommandRecord::Kind::Remove, entity, component, nullptr, 0);
}

void CmdBufferEnqueueDestroyRow(CommandBufferState& state, Entity entity) {
    Enqueue(state, CommandRecord::Kind::DestroyRow, entity, 0, nullptr, 0);
}

void CmdBufferEnqueueSingletonAdd(CommandBufferState& state, ComponentId component,
                                  const void* value, u32 size) {
    Enqueue(state, CommandRecord::Kind::SingletonAdd, Entity::Null(), component, value, size);
}

void CmdBufferEnqueueSingletonRemove(CommandBufferState& state, ComponentId component) {
    Enqueue(state, CommandRecord::Kind::SingletonRemove, Entity::Null(), component, nullptr, 0);
}

namespace {
// ---- 单命令执行（成功 → 返回 Ok；undo 记录经 recorder 实时入栈）----------------
core::Result<void> ApplyOne(CommandBufferState& state, const CommandRecord& cmd) {
    const CommandWorldContext& world = *state.context;
    switch (cmd.kind) {
    case CommandRecord::Kind::Create: {
        if (world.directory.IsAlive(cmd.entity)) {
            return core::MakeOk(); // 重试幂等：已激活（失败保留命令重试口径，父 §5）
        }
        if (!world.directory.CommitReserved(cmd.entity)) {
            return core::MakeErr<void>(kErrorEcsInvalidState, "占位实体激活失败");
        }
        // DEF-4 第三路 Bind：占位激活与 World::Create 同口径——惰性绑定空组件集
        // archetype（哨兵行号 = 无物理行；首 Add 经 AddColumn 哨兵路径分配真实行）
        Archetype* empty = world.archetypes.FindOrInsert(ComponentIdSet{});
        if (empty == nullptr ||
            !world.directory.Bind(cmd.entity, DirectoryRecord{empty, kInvalidRow})) {
            return core::MakeErr<void>(kErrorOutOfMemory, "占位实体空组件集绑定失败");
        }
        return core::MakeOk();
    }
    case CommandRecord::Kind::Add: {
        if (!world.directory.IsAlive(cmd.entity)) {
            return core::MakeOk(); // 死实体：上层统一跳过计数（不中断事务，§5）
        }
        auto r = world.archetypes.AddColumn(cmd.entity, cmd.component, state.payload + cmd.payloadOffset);
        if (r.IsErr()) {
            return core::MakeErr<void>(r.error, "Add 迁移失败");
        }
        return core::MakeOk();
    }
    case CommandRecord::Kind::Remove: {
        if (!world.directory.IsAlive(cmd.entity)) {
            return core::MakeOk();
        }
        auto r = world.archetypes.RemoveColumn(cmd.entity, cmd.component);
        if (r.IsErr()) {
            return core::MakeErr<void>(r.error, "Remove 迁移失败");
        }
        return core::MakeOk();
    }
    case CommandRecord::Kind::DestroyRow: {
        if (!world.directory.IsAlive(cmd.entity)) {
            return core::MakeOk();
        }
        // 撤销素材：整行快照先入 undo 池（ECS-5 CaptureRow），再移除行 + 回收身份
        u8 snapshot[16384];
        u32 written = 0;
        if (!world.archetypes.CaptureRow(cmd.entity, snapshot, sizeof(snapshot), &written)) {
            return core::MakeErr<void>(kErrorOutOfMemory, "DestroyRow 行快照失败");
        }
        // DEF-4：销毁前位置记录随快照入 undo（零组件实体 = 空组件集哨兵记录，
        // 回滚时无逆迁移可重放——直接重绑该记录，见 RollbackOne RowCaptured）
        DirectoryRecord before{};
        if (const DirectoryRecord* rec = world.directory.Locate(cmd.entity)) {
            before = *rec;
        }
        UndoRecord captured{UndoRecord::Kind::RowCaptured, cmd.entity, 0, before, 0, 0, 0};
        UndoSink(&state, captured, snapshot, written);
        world.archetypes.RemoveRow(cmd.entity);
        const core::ErrorCode code = world.directory.Destroy(cmd.entity);
        if (code != kErrorOk) {
            return core::MakeErr<void>(code, "DestroyRow 身份回收失败");
        }
        return core::MakeOk();
    }
    case CommandRecord::Kind::SingletonAdd:
    case CommandRecord::Kind::SingletonRemove: {
        // ID 空间口径（ECS-3 §2.5 F3-1 候选 A）：单例 = 挂伪实体的普通组件——
        // WorldSingletonId 与 ComponentId 同池注册、同值（FNV-1a16 u16 哈希）。cmd.component
        // 身兼两职：先作 WorldSingletonId 索引伪实体表（65536 槽，u16 恒越界安全），
        // 再作 ComponentId 驱动迁移/位集（u16 全空间键域）；二者严禁拆分为两套 ID。
        const bool add = cmd.kind == CommandRecord::Kind::SingletonAdd;
        if (cmd.component >= world.singletonEntities.count) {
            return core::MakeOk(); // 防御性越界守卫（u16 键域恒小于槽数）
        }
        Entity pseudo = world.singletonEntities[cmd.component];
        if ((!pseudo.IsValid() || !world.directory.IsAlive(pseudo)) && add) {
            // DEF-5 伪实体惰性挂载（同步点内）：同池注册制（ECS-3 §2.5 F3-1 候选 A）
            // 下，单例组件与普通组件同通道注册（RegisterComponent 同值即注册），
            // RegisterSingletonSlot 的注册期预挂载可能从未发生——伪实体挂载变更
            // 语义归 ECS-7（ECS-3 §2.5），此处惰性补挂：目录建槽 + 空组件集哨兵
            // 绑定（与注册期挂载同口径，kInvalidRow = 无物理行）+ 伪实体表回写，
            // 闭合 GetSingleton「sid → 伪实体 → 目录记录 → 列指针」定位链。
            // 回滚口径：惰性挂载不产生 undo 记录——中途失败回滚后伪实体以「已挂载
            // 未加列」态残留（= 合法的「注册后未挂载」世界态，同锚 2 挂载前面语义；
            // 仅目录存活计数 +1，无结构不一致）。
            pseudo = world.directory.Create();
            if (!pseudo.IsValid()) {
                return core::MakeErr<void>(kErrorOutOfMemory, "SingletonAdd 伪实体惰性挂载（目录建槽）");
            }
            Archetype* empty = world.archetypes.FindOrInsert(ComponentIdSet{});
            if (empty == nullptr ||
                !world.directory.Bind(pseudo, DirectoryRecord{empty, kInvalidRow})) {
                return core::MakeErr<void>(kErrorOutOfMemory, "SingletonAdd 伪实体惰性挂载（哨兵绑定）");
            }
            world.singletonEntities[cmd.component] = pseudo;
        }
        if (!pseudo.IsValid() || !world.directory.IsAlive(pseudo)) {
            core::Log(core::LogLevel::Warn, "ecs.cmdbuffer", "单例组件未注册/伪实体缺失（key={}）——命令跳过",
                      cmd.component);
            return core::MakeOk(); // 仅 SingletonRemove 可达：未挂载单例移除 = no-op
        }
        auto r = add ? world.archetypes.AddColumn(pseudo, cmd.component, state.payload + cmd.payloadOffset)
                     : world.archetypes.RemoveColumn(pseudo, cmd.component);
        if (r.IsErr()) {
            return core::MakeErr<void>(r.error, "SingletonAdd/Remove 迁移失败");
        }
        return core::MakeOk();
    }
    }
    return core::MakeErr<void>(kErrorEcsInvalidState, "未知命令类型");
}

// ---- 单条 undo 记录逆执行（回滚编排：本叶持有日志、驱动 ECS-5 逆迁移）----------
void RollbackOne(CommandBufferState& state, const UndoRecord& rec) {
    const CommandWorldContext& world = *state.context;
    const u8* payload = state.undoPayload + rec.payloadOffset;
    switch (rec.kind) {
    case UndoRecord::Kind::ColumnAdded: // 逆操作 = 移除该列（Restore 回迁移前 archetype）
        static_cast<void>(world.archetypes.RemoveColumn(rec.entity, rec.component));
        break;
    case UndoRecord::Kind::ColumnRemoved: // 逆操作 = 加回旧值
        static_cast<void>(world.archetypes.AddColumn(rec.entity, rec.component, payload));
        break;
    case UndoRecord::Kind::RowCaptured: // 逆操作 = 身份复原 + 整行重放
        if (world.directory.Resurrect(rec.entity)) {
            u16 compCount = 0; // 快照首字段 = 组件计数（CaptureRow 恒写入，payload ≥ 2B）
            std::memcpy(&compCount, payload, sizeof(compCount));
            if (compCount == 0) {
                // DEF-4 零组件实体（空组件集哨兵记录）：无逆迁移可重放——直接
                // 回滚位置记录（Destroy 前快照），保持「实体恒属恰一个 archetype」
                static_cast<void>(world.directory.Bind(rec.entity, rec.before));
            } else {
                static_cast<void>(
                    world.archetypes.RestoreRow(rec.entity, payload, rec.payloadSize));
            }
        } else {
            core::Log(core::LogLevel::Error, "ecs.cmdbuffer", "Rollback RowCaptured 身份复原失败（index={}）",
                      rec.entity.index);
        }
        break;
    case UndoRecord::Kind::ChunkBatchMoved: { // 逆操作 = 逐对逆序移除（批内单组件口径）
        struct Pair {
            DirectoryRecord before;
            Entity entity;
        };
        const auto* pairs = reinterpret_cast<const Pair*>(payload);
        for (u32 i = rec.batchCount; i-- > 0;) {
            static_cast<void>(world.archetypes.RemoveColumn(pairs[i].entity, rec.component));
        }
        break;
    }
    }
}
} // namespace

core::Result<void> CmdBufferExecute(CommandBufferState& state) {
    if (state.executing) {
        KASSERT(false, "Execute 重入（同步点事务不可嵌套）");
        return core::MakeErr<void>(kErrorEcsInvalidState, "Execute 重入");
    }
    state.executing = true; // 同步点窗口开启（ECS-5 迁移守卫上下文，第二道防线）
    state.undoStack.Clear();
    state.undoLen = 0;

    core::Result<void> outcome = core::MakeOk();
    u64 applied = 0;
    for (u64 i = 0; i < state.cmds.Size(); ++i) {
        const CommandRecord& cmd = state.cmds[i];
        // 死实体跳过口径（详设 §5）仅适用于实体键命令；Create 恒执行（占位激活/
        // 重试幂等），SingletonAdd/SingletonRemove 以 Entity::Null() 为占位（键 =
        // component，伪实体存活判定在 ApplyOne 内按 component 键执行）——二者不入
        // 死实体预跳过，否则单例命令被 IsAlive(Null)==false 恒静默吞掉
        const bool entityKeyed = cmd.kind == CommandRecord::Kind::Add ||
                                 cmd.kind == CommandRecord::Kind::Remove ||
                                 cmd.kind == CommandRecord::Kind::DestroyRow;
        if (entityKeyed && !state.context->directory.IsAlive(cmd.entity)) {
            ++state.deadEntitySkips; // 死实体命令静默跳过 + Warn 计数（父 §5）
            continue;
        }
        outcome = ApplyOne(state, cmd);
        if (outcome.IsErr()) {
            core::Log(core::LogLevel::Error, "ecs.cmdbuffer", "flush 中途失败（code={:#x}）——启动 undo 逆序回滚",
                      outcome.error);
            break;
        }
        ++applied;
    }

    if (outcome.IsErr()) {
        state.recorderSuspended = true; // 回滚不产生新记录
        for (u64 i = state.undoStack.Size(); i-- > 0;) {
            RollbackOne(state, state.undoStack[i]);
        }
        state.recorderSuspended = false;
        state.executing = false;
        state.undoStack.Clear();
        state.undoLen = 0;
        // 命令保留（下一帧重试口径，父 §5）；连续失败 → Fatal 日志
        if (++state.consecutiveOom >= 3) {
            core::Log(core::LogLevel::Fatal, "ecs.cmdbuffer", "结构变更 flush 连续 3 次失败——进程终止（父 §5）");
        }
        return outcome; // World 保持 flush 前一致（ECS-7 事务契约）
    }

    state.structuralChanges += applied; // 帧内 flush 计数（ECS-10 快照源，W5 口径）
    state.consecutiveOom = 0;
    state.cmds.Clear();
    state.payloadLen = 0;
    state.undoStack.Clear();
    state.undoLen = 0;
    state.executing = false;
    state.context->epoch.fetch_add(1, std::memory_order_relaxed); // 纪元递增（写侧唯一）
    if (state.deadEntitySkips > 0) {
        core::Log(core::LogLevel::Warn, "ecs.cmdbuffer", "本次 flush 跳过 {} 条死实体命令", state.deadEntitySkips);
        state.deadEntitySkips = 0;
    }
    return core::MakeOk();
}

void CmdBufferDrainForShutdown(CommandBufferState& state) { state.Shutdown(); }

void CmdBufferDebugAssertDrained(const CommandBufferState& state) {
    KASSERT(state.cmds.Empty(), "帧末残留未 flush 结构变更命令（{} 条）——S1/S2 同步点契约违规（ECS-R04）",
            state.cmds.Size());
}

u64 CmdBufferStructuralChanges(const CommandBufferState& state) noexcept { return state.structuralChanges; }

void CmdBufferResetFrameCounter(CommandBufferState& state) noexcept { state.structuralChanges = 0; }

bool CmdBufferIsPending(const CommandBufferState& state, Entity entity) noexcept {
    for (u64 i = 0; i < state.cmds.Size(); ++i) {
        // const 只读下标：core::Vector 无 const operator[]（containers.hpp v1.1
        // 冻结面）——const_cast 仅消解 const 性，值语义不变（[Any] 只读路径）
        const CommandRecord& cmd = const_cast<core::Vector<CommandRecord>&>(state.cmds)[i];
        if (cmd.kind == CommandRecord::Kind::Create && cmd.entity == entity) {
            return true; // 占位实体（flush 前 IsAlive=false 口径）
        }
    }
    return false;
}

// =============================================================================
// 公共门面模板后端（CommandBuffer；定义对应 include/ecs/ecs.hpp detail 声明）
// =============================================================================
namespace detail {

CommandBufferState* RequireState(CommandBuffer& buffer, const char* api) noexcept {
    auto* state = static_cast<CommandBufferState*>(CommandBufferAccess::State(buffer));
    if (state == nullptr) {
        KASSERT(false, "{} 经由未装配的 CommandBuffer 调用（经 World::Commands() 获取）", api);
        core::Log(core::LogLevel::Error, "ecs.cmdbuffer", "{} 于未装配 CommandBuffer——拒绝（空操作）", api);
    }
    return state;
}

void CmdBufferAddImpl(CommandBuffer& buffer, Entity entity, ComponentId component,
                      const void* value, u32 size) {
    if (CommandBufferState* state = RequireState(buffer, "CommandBuffer::Add")) {
        CmdBufferEnqueueAdd(*state, entity, component, value, size);
    }
}

Entity CmdBufferCreateImpl(CommandBuffer& buffer) {
    if (CommandBufferState* state = RequireState(buffer, "CommandBuffer::CreateEntity")) {
        return CmdBufferEnqueueCreate(*state);
    }
    return Entity::Null();
}

void CmdBufferRemoveImpl(CommandBuffer& buffer, Entity entity, ComponentId component) {
    if (CommandBufferState* state = RequireState(buffer, "CommandBuffer::Remove")) {
        CmdBufferEnqueueRemove(*state, entity, component);
    }
}

void CmdBufferDestroyImpl(CommandBuffer& buffer, Entity entity) {
    if (CommandBufferState* state = RequireState(buffer, "CommandBuffer::Destroy")) {
        CmdBufferEnqueueDestroyRow(*state, entity);
    }
}

void CmdBufferSingletonAddImpl(CommandBuffer& buffer, ComponentId component, const void* value,
                               u32 size) {
    if (CommandBufferState* state = RequireState(buffer, "CommandBuffer::SingletonAdd")) {
        CmdBufferEnqueueSingletonAdd(*state, component, value, size);
    }
}

void CmdBufferSingletonRemoveImpl(CommandBuffer& buffer, ComponentId component) {
    if (CommandBufferState* state = RequireState(buffer, "CommandBuffer::SingletonRemove")) {
        CmdBufferEnqueueSingletonRemove(*state, component);
    }
}

core::Result<void> CmdBufferExecuteImpl(CommandBuffer& buffer, World& world) {
    CommandBufferState* state = RequireState(buffer, "CommandBuffer::Execute");
    if (state == nullptr || state->context == nullptr || WorldAccess::State(world) == nullptr) {
        return core::MakeErr<void>(kErrorEcsInvalidState, "CommandBuffer/World 未装配");
    }
    return CmdBufferExecute(*state);
}

void CommandBufferAccess::AttachState(CommandBuffer& buffer, void* state) noexcept {
    buffer.state_ = state;
}
void* CommandBufferAccess::State(const CommandBuffer& buffer) noexcept { return buffer.state_; }

} // namespace detail

// ---- CommandBuffer 公共方法（公共门面类方法定义落点）---------------------------
Entity CommandBuffer::CreateEntity() { return detail::CmdBufferCreateImpl(*this); }
void CommandBuffer::Destroy(Entity entity) { detail::CmdBufferDestroyImpl(*this, entity); }
core::Result<void> CommandBuffer::Execute(World& world) { return detail::CmdBufferExecuteImpl(*this, world); }

} // namespace engine::ecs
