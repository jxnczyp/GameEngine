// =============================================================================
// ECS-1 World 门面与模块生命周期（world_facade）—— 实现
// 详设：docs/ecs/world_facade_detailed_design.md（v1.2 冻结）；split_L1 §3 ECS-1
// 三件事且仅三件事（详设 §1.1）：①契约头唯一定义点（ecs_public_types.h 维护）；
// ②Init/Shutdown 生命周期编排（§4.1/§4.4）；③World 门面对外 API 纯转发委派
// 初始化装配序（§4.1）：目录页预分配 → chunk 池预分配 → 注册窗口开启 → undo
//   recorder 单向接口注入（ECS-7→ECS-5）→ 计数器句柄登记 → 返回 Result（<10ms）
// 销毁序（§4.4）：拒绝新系统执行 → 清空命令缓冲（残留记 Warn）→ 逐 archetype
//   释放 chunk → Tag=ECS 归零校验 → 组件注册表保留至进程退出
// =============================================================================

#include "../include/ecs/ecs.hpp" // 公共门面（模板后端声明）
#include "command_buffer.hpp"
#include "world_state.hpp"

#include "core/memory.hpp"

#include <memory> // std::construct_at / std::destroy_at（MEM-R01：禁裸 new）
#include <thread>

namespace engine::ecs {

namespace {
World g_world; // 模块级单实例承载（Init 装配 / Shutdown 回收；门面不持有下游裸指针）

void DebugCheckGame(const WorldState* state, const char* api) noexcept {
#ifndef NDEBUG
    KASSERT(state != nullptr && state->initialized && std::this_thread::get_id() == state->owner,
            "{} 必须在 ECS::Init 后由 [Game] 主控线程调用（THR-R02 v2）", api);
#else
    (void)state;
    (void)api;
#endif
}

// World::state_ 私有访问统一经友元 detail::WorldAccess（API-R01/R02 零泄漏口径）
WorldState* StateOf(World& world) noexcept {
    return static_cast<WorldState*>(detail::WorldAccess::State(world));
}
const WorldState* StateOf(const World& world) noexcept {
    return static_cast<const WorldState*>(detail::WorldAccess::StateConst(world));
}

// DEF-4 第三路 Bind：实体创建期惰性绑定空组件集 archetype（全仓 Bind 调用点
// 仅单例伪实体挂载与迁移回写两路——本函数补创建/占位激活路）。哨兵行号
// kInvalidRow = 无物理行：实体恒属恰一个 archetype（ECS-5 §4.1 首 archetype
// 前提 + 迁移语义前提），首 Add 经 AddColumn 哨兵路径分配真实行；undo 对偶
// （ColumnAdded ↔ ColumnRemoved 哨兵重绑）保证回滚可逆（ECS-R04 事务口径）
void BindEmptyArchetype(WorldState& state, Entity entity) noexcept {
    Archetype* empty = state.archetypes.FindOrInsert(ComponentIdSet{});
    if (empty == nullptr ||
        !state.directory.Bind(entity, DirectoryRecord{empty, kInvalidRow})) {
        core::Log(core::LogLevel::Error, "ecs.world", "新建实体空组件集绑定失败（index={}）",
                  entity.index);
    }
}
} // namespace

// =============================================================================
// detail 访问器与 WorldView 后端（契约头声明落点）
// =============================================================================
namespace detail {

void* WorldAccess::State(World& world) noexcept { return world.state_; }
const void* WorldAccess::StateConst(const World& world) noexcept { return world.state_; }
void WorldAccess::SetState(World& world, void* state) noexcept { world.state_ = state; }

WorldView WorldViewAccess::Make(u64 worldToken) noexcept {
    WorldView view;
    view.worldToken_ = worldToken;
    return view;
}
u64 WorldViewAccess::Token(const WorldView& view) noexcept { return view.worldToken_; }

Entity WorldViewCreateImpl(u64 worldToken) {
    auto* state = reinterpret_cast<WorldState*>(worldToken);
    DebugCheckGame(state, "WorldView::CreateEntity");
    return CmdBufferEnqueueCreate(state->commands);
}
void WorldViewAddImpl(u64 worldToken, Entity entity, ComponentId component, const void* value,
                      u32 size) {
    auto* state = reinterpret_cast<WorldState*>(worldToken);
    CmdBufferEnqueueAdd(state->commands, entity, component, value, size);
}
void WorldViewRemoveImpl(u64 worldToken, Entity entity, ComponentId component) {
    auto* state = reinterpret_cast<WorldState*>(worldToken);
    CmdBufferEnqueueRemove(state->commands, entity, component);
}
void WorldViewDestroyImpl(u64 worldToken, Entity entity) {
    auto* state = reinterpret_cast<WorldState*>(worldToken);
    CmdBufferEnqueueDestroyRow(state->commands, entity);
}
void WorldViewQueryImpl(u64 worldToken, QueryId query, engine::ecs::QueryView* out) {
    auto* state = reinterpret_cast<WorldState*>(worldToken);
    if (out != nullptr) {
        *out = state->queries.Query(query);
    }
}

} // namespace detail

// WorldView 公共方法
Entity WorldView::CreateEntity() { return detail::WorldViewCreateImpl(worldToken_); }
void WorldView::Destroy(Entity entity) { detail::WorldViewDestroyImpl(worldToken_, entity); }
QueryView WorldView::Query(QueryId query) const {
    QueryView out;
    detail::WorldViewQueryImpl(worldToken_, query, &out);
    return out;
}

// =============================================================================
// World 门面方法（纯转发委派——本叶零存储/迁移/校验逻辑，详设 §1.1）
// =============================================================================
Entity World::Create() {
    WorldState* state = StateOf(*this);
    DebugCheckGame(state, "World::Create");
    if (state == nullptr) {
        return Entity::Null(); // 未装配 World 安全拒绝（详设 §8）
    }
    Entity e = state->directory.Create(); // → ECS-2
    if (e.IsValid()) {
        BindEmptyArchetype(*state, e); // DEF-4：创建期绑定空组件集 archetype（第三路）
        // Create 计入结构变更：登记 Create 记录，使同步点 flush 落账覆盖 Create
        // （ECS-10 §8「structuralChangesThisFrame 与 flush 命令数一致」+ W5 口径：
        // 计数唯一来源 = ECS-7 flush 落账，无旁路计数面）。flush 执行经 ApplyOne
        // Create 幂等路径（已激活 → Ok，零副作用）——实体即时可用语义不变。
        CmdBufferEnqueueCreateActivated(state->commands, e);
    }
    return e;
}

core::ErrorCode World::Destroy(Entity entity) {
    WorldState* state = StateOf(*this);
    DebugCheckGame(state, "World::Destroy");
    if (state == nullptr || !state->directory.IsAlive(entity)) {
        return kErrorEcsNotFound; // 死实体/Null/未装配 → NotFound（ECS-2 语义，详设 §5）
    }
    // 身份回收 + 行清扫统一经同步点 flush 执行（ECS-R04 唯一合法通道；flush 时
    // ECS-7 驱动 ECS-5 行移除 + ECS-2 身份回收，事务性可回滚）
    CmdBufferEnqueueDestroyRow(state->commands, entity);
    return kErrorOk;
}

bool World::IsAlive(Entity entity) const {
    const WorldState* state = StateOf(*this);
    if (state == nullptr) {
        return false; // 全 API 空值安全（Null 实体口径）
    }
    return state->directory.IsAlive(entity); // → ECS-2 [Any]
}

CommandBuffer World::Commands() noexcept {
    CommandBuffer buffer;
    WorldState* state = StateOf(*this);
    detail::CommandBufferAccess::AttachState(buffer, state != nullptr ? &state->commands : nullptr);
    return buffer;
}

core::Result<void> World::ExecuteCommands() {
    WorldState* state = StateOf(*this);
    DebugCheckGame(state, "World::ExecuteCommands");
    if (state == nullptr) {
        return core::MakeErr<void>(kErrorEcsInvalidState, "World 未装配（ECS::Init 未调用）");
    }
    return CmdBufferExecute(state->commands); // → ECS-7（S1/S2 同步点事务）
}

core::Result<QueryId> World::RegisterQuery(const QueryDesc& desc) {
    WorldState* state = StateOf(*this);
    DebugCheckGame(state, "World::RegisterQuery");
    if (state == nullptr) {
        return core::MakeErr<QueryId>(kErrorEcsInvalidState, "World 未装配（ECS::Init 未调用）");
    }
    return state->queries.Register(desc); // → ECS-6
}

core::Result<SystemId> World::RegisterSystem(const SystemDesc& desc) {
    WorldState* state = StateOf(*this);
    DebugCheckGame(state, "World::RegisterSystem");
    if (state == nullptr) {
        return core::MakeErr<SystemId>(kErrorEcsInvalidState, "World 未装配（ECS::Init 未调用）");
    }
    return state->scheduler.Register(desc); // → ECS-9（权威声明源落位，W2 口径）
}

void World::RunSystems(SystemStage stage, const core::FrameTime& frameTime) {
    WorldState* state = StateOf(*this);
    DebugCheckGame(state, "World::RunSystems");
    if (state == nullptr) {
        core::Log(core::LogLevel::Warn, "ecs.world", "RunSystems 于未装配 World——拒绝执行");
        return;
    }
    state->scheduler.Run(*this, stage, frameTime); // → ECS-9（节拍由 App 驱动，本叶零决策）
}

void World::EndFrame() noexcept {
    WorldState* state = StateOf(*this);
    if (state == nullptr) {
        return;
    }
    state->stats.EndFrame(state->archetypes, state->commands); // → ECS-10 帧末统计快照
    CmdBufferDebugAssertDrained(state->commands); // 帧末残留命令 DEBUG 断言（ECS-7 §4.2）
}

EcsStats World::QueryStats() const noexcept {
    const WorldState* state = StateOf(*this);
    return state != nullptr ? state->stats.Snapshot() : EcsStats{}; // → ECS-10 [Any]
}

// =============================================================================
// World 模板后端（公共门面转发函数；签名见 include/ecs/ecs.hpp）
// =============================================================================
void* WorldFieldRead(const World& world, Entity entity, ComponentId component, u32 size) noexcept {
    const WorldState* state = StateOf(world);
    if (state == nullptr) {
        return nullptr;
    }
    const DirectoryRecord* rec = state->directory.Locate(entity);
    if (rec == nullptr) {
        return nullptr; // 悬垂/Null → nullptr（ECS-R03）
    }
    const Archetype* arch = ArchetypeTable::FromRecord(*rec);
#ifndef NDEBUG
    const ComponentInfo* info = state->registry.Describe(component);
    KASSERT(info != nullptr && info->size == size, "Get 组件未注册或 size 不符（id={} size={}）",
            component, size);
#endif
    return state->archetypes.FieldPtr(*arch, component, rec->row); // Get 热点第二跳（ECS-5/ECS-4 路径）
}

void* WorldFieldWrite(World& world, Entity entity, ComponentId component, u32 size) noexcept {
    WorldState* state = StateOf(world);
    if (state == nullptr) {
        return nullptr;
    }
    DebugCheckGame(state, "World::GetMutable");
    return WorldFieldRead(world, entity, component, size); // [Game]；M8 语义注记见头
}

bool WorldHasComponent(const World& world, Entity entity, ComponentId component) noexcept {
    const WorldState* state = StateOf(world);
    if (state == nullptr) {
        return false;
    }
    const DirectoryRecord* rec = state->directory.Locate(entity);
    if (rec == nullptr) {
        return false;
    }
    const Archetype* arch = ArchetypeTable::FromRecord(*rec);
    return arch->columnIndexOf[component] != Archetype::kInvalidColumnIndex;
}

core::ErrorCode WorldGuardedAdd(World& world, Entity entity, ComponentId component,
                                const void* value, u32 size) {
    WorldState* state = StateOf(world);
    DebugCheckGame(state, "World::Add");
    if (state == nullptr || !state->directory.IsAlive(entity)) {
        return kErrorEcsNotFound; // 入队时 DEBUG 校验口径的快速失败面（ECS-7 §5）
    }
    CmdBufferEnqueueAdd(state->commands, entity, component, value, size); // → ECS-7 守卫入口
    return kErrorOk;
}

core::ErrorCode WorldGuardedRemove(World& world, Entity entity, ComponentId component) {
    WorldState* state = StateOf(world);
    DebugCheckGame(state, "World::Remove");
    if (state == nullptr || !state->directory.IsAlive(entity)) {
        return kErrorEcsNotFound;
    }
    CmdBufferEnqueueRemove(state->commands, entity, component);
    return kErrorOk;
}

// ID 空间口径（ECS-3 §2.5 F3-1 候选 A）：WorldSingletonId 与 ComponentId 同池注册、
// 同值（FNV-1a16 u16 哈希）——singleton 仅用于伪实体表索引（65536 槽），查得伪实体
// 后列存取以同一值作 ComponentId（u16 全空间键域），无第二套 ID 解析。
void* WorldSingletonField(World& world, WorldSingletonId singleton, u32 size) noexcept {
    WorldState* state = StateOf(world);
    if (state == nullptr || singleton >= kSingletonEntitySlots) {
        return nullptr;
    }
    DebugCheckGame(state, "World::GetSingleton");
    const Entity pseudo = state->singletonEntities[singleton];
    if (!pseudo.IsValid()) {
        return nullptr; // 单例未注册
    }
    return WorldFieldRead(world, pseudo, static_cast<ComponentId>(singleton), size);
}

const void* WorldSingletonFieldRead(const World& world, WorldSingletonId singleton,
                                    u32 size) noexcept {
    const WorldState* state = StateOf(world);
    if (state == nullptr || singleton >= kSingletonEntitySlots) {
        return nullptr;
    }
    const Entity pseudo = state->singletonEntities[singleton];
    if (!pseudo.IsValid()) {
        return nullptr;
    }
    return WorldFieldRead(world, pseudo, static_cast<ComponentId>(singleton), size);
}

// =============================================================================
// 组件注册制转发（ECS-3；[Game] 初始化期注册窗口）
// =============================================================================
core::Result<ComponentId> RegisterComponent(const ComponentDesc& desc) {
    return ComponentRegistry::Get().Register(desc);
}

core::Result<WorldSingletonId> RegisterSingletonSlot(std::string_view name, u16 size, u16 align,
                                                     const ComponentSerializerHooks* serializer) {
    auto result = ComponentRegistry::Get().RegisterSingleton(
        ComponentDesc{name, size, align, serializer, false});
    if (result.IsErr()) {
        return result;
    }
    const WorldSingletonId id = result.value;
    WorldState* state = StateOf(g_world);
    if (state == nullptr) {
        return core::MakeErr<WorldSingletonId>(kErrorEcsInvalidState, "RegisterSingleton 须在 ECS::Init 后");
    }
    DebugCheckGame(state, "RegisterSingleton");
    // 伪实体挂载（语义归属 ECS-3 注册；挂载变更执行归 ECS-7——伪实体创建为注册期
    // 一次性装配，行数据变更仍经命令通道）
    const Entity pseudo = state->directory.Create();
    Archetype* empty = state->archetypes.FindOrInsert(ComponentIdSet{}); // 空组件集首块外 archetype
    // DEF-4：哨兵行号 = 无物理行（与实体创建期绑定同口径；伪实体首 SingletonAdd
    // 经 AddColumn 哨兵路径分配真实行）
    if (empty == nullptr || !state->directory.Bind(pseudo, DirectoryRecord{empty, kInvalidRow})) {
        return core::MakeErr<WorldSingletonId>(kErrorOutOfMemory, "单例伪实体挂载");
    }
    state->singletonEntities[id] = pseudo;
    return core::MakeOk<WorldSingletonId>(id);
}

const ComponentInfo* Describe(ComponentId component) noexcept {
    return ComponentRegistry::Get().Describe(component);
}
bool IsRegistered(ComponentId component) noexcept {
    return ComponentRegistry::Get().IsRegistered(component);
}
u32 RegisteredCount() noexcept { return ComponentRegistry::Get().RegisteredCount(); }

// =============================================================================
// 模块生命周期（ECS::Init / Shutdown / GetWorld）
// =============================================================================
namespace ECS {

core::Result<void> Init(const EcsConfig& config) {
    if (detail::WorldAccess::State(g_world) != nullptr) {
        KASSERT(false, "ECS::Init 重复调用（双 Init 拒绝）");
        return core::MakeErr<void>(kErrorEcsInvalidState, "ECS::Init 重复调用");
    }
    void* mem = core::MemAlloc(sizeof(WorldState), 64, core::MemTag::ECS);
    if (mem == nullptr) {
        return core::MakeErr<void>(kErrorOutOfMemory, "WorldState 分配");
    }
    auto* state = std::construct_at(reinterpret_cast<WorldState*>(mem));
    state->owner = std::this_thread::get_id();
    // 装配序（详设 §4.1）：目录页预分配 → chunk 池预分配（Tag=ECS）
    auto fail = [&](const char* what, core::ErrorCode code) {
        core::Log(core::LogLevel::Error, "ecs.init", "ECS::Init 失败于 {}（code={:#x}）——逆序回收", what,
                  code);
        state->scheduler.Shutdown();
        state->commands.Shutdown();
        state->queries.Shutdown();
        state->archetypes.Shutdown();
        state->directory.Shutdown();
        std::destroy_at(state);
        core::MemFree(state);
        return core::MakeErr<void>(code, what);
    };
    if (auto r = state->directory.Init(config.expectedEntities); r.IsErr()) {
        return fail("directory.Init", r.error);
    }
    const u32 preallocChunks = config.expectedEntities / 256 < 128 ? config.expectedEntities / 256 : 128;
    if (auto r = state->chunkPool.Init(preallocChunks); r.IsErr()) {
        return fail("chunkPool.Init", r.error);
    }
    if (auto r = state->archetypes.Init(state->directory, state->chunkPool); r.IsErr()) {
        return fail("archetypes.Init", r.error);
    }
    if (auto r = state->queries.Init(state->archetypes); r.IsErr()) {
        return fail("queries.Init", r.error);
    }
    if (auto r = state->commands.Init(); r.IsErr()) {
        return fail("commands.Init", r.error);
    }
    CmdBufferAttachWorld(state->commands, state->context); // ECS-7 事务上下文装配
    state->archetypes.AttachSyncFlag(&state->commands.executing); // 同步点守卫上下文
    CmdBufferInstallUndoRecorder(state->commands, state->archetypes); // 单向接口注入
    if (auto r = state->scheduler.Init(state->queries); r.IsErr()) {
        return fail("scheduler.Init", r.error);
    }
    if (auto r = state->stats.Init(state->directory, state->archetypes, state->commands,
                                   state->queries);
        r.IsErr()) {
        return fail("stats.Init（计数器句柄缺失，不静默）", r.error);
    }
    detail::SetEpochSourceImpl(&state->epoch); // 纪元读侧装配（写侧唯一 = ECS-7）
    state->registry.OpenRegistration();        // 组件注册窗口开启（装配序后）
    // DEF-1：ECS-8 启动校验编排（scheduler.hpp 装配段契约——收集权威声明 →
    // ValidateStartup → 固化执行序）：失败 = 0003 启动失败 → 返回错误 + 逆序回滚
    // （fail 路径）；成功 = FinalizeValidation 固化执行序。零系统 = 合法空结论，
    // 不闩锁注册窗（系统注册经门面发生于 ECS::Init 之后，首次 RunSystems 惰性
    // 固化——见 scheduler.cpp Run/FinalizeValidation 口径注记）
    if (auto r = state->scheduler.FinalizeValidation(); r.IsErr()) {
        return fail("FinalizeValidation（ECS-8 启动校验 0003）", r.error);
    }
    state->initialized = true;
    detail::WorldAccess::SetState(g_world, state);
    return core::MakeOk();
}

void Shutdown() noexcept {
    WorldState* state = StateOf(g_world);
    if (state == nullptr) {
        core::Log(core::LogLevel::Warn, "ecs.init", "ECS::Shutdown 于未初始化状态（幂等返回）");
        return;
    }
    // 销毁序（详设 §4.4）
    state->scheduler.Shutdown();          // ①拒绝新系统执行
    CmdBufferDrainForShutdown(state->commands); // ②清空命令缓冲（残留记 Warn）
    state->archetypes.Shutdown();         // ③逐 archetype 释放 chunk
    state->queries.Shutdown();
    state->directory.Shutdown();
    state->registry.FreezeRegistration(); // ④注册表冻结只读（保留至进程退出，父 §4.4）
    state->registry.ShutdownDebugCheck();
    // Tag=ECS 归零校验（注册表为静态存储零 Tag 记账，不在对账面）
    const core::MemStats stats = core::MemQueryStats(core::MemTag::ECS);
    if (stats.liveCount != 0) {
        core::Log(core::LogLevel::Error, "ecs.init", "Tag=ECS 残留分配（{} 次 / {} 字节）——泄漏对账",
                  stats.liveCount, stats.liveBytes);
    }
    state->initialized = false;
    detail::WorldAccess::SetState(g_world, nullptr);
    std::destroy_at(state); // chunkPool 析构归还池块
    core::MemFree(state);
}

bool IsInitialized() noexcept { return detail::WorldAccess::State(g_world) != nullptr; }

World& GetWorld() {
    KASSERT(detail::WorldAccess::State(g_world) != nullptr,
            "ECS::GetWorld 于未初始化状态（ECS-R03 无崩溃面：DEBUG 拦截）");
    return g_world;
}

} // namespace ECS

} // namespace engine::ecs
