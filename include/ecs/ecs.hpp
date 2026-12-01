// =============================================================================
// ECS 模块公共门面头 —— World API / 生命周期 / 注册入口（ECS-1 world_facade）
// 详设路径：docs/ecs/world_facade_detailed_design.md（§2 对外公开 API 契约，
//           v1-frozen）+ docs/ecs/split_L1.md §3 ECS-1
// 契约锚点：父详设 §2.1/§2.3 门面方法集（签名逐字一致，实现直通下游叶）；
//           THR-R02 v2 线程标注（E-ARB-5 方案 A）；ECS-R04 同步点契约（ECS-7）
// 公共头合规（split_L1 §5 统一禁令）：零内部布局暴露（World/CommandBuffer 均为
// 不透明 state 承载，API-R01/R02）；无 Scene/渲染/Profiler 符号；无 std::thread。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "core/runtime.hpp"

#include "ecs/ecs_public_types.h" // 契约头物理落 include/（DEP-R12，唯一定义点语义不变）

#include <type_traits>
#include <utility>

namespace engine::ecs {

class World;        // 定义于本头（State 为 internal 不透明承载）
class CommandBuffer; // 定义于本头（轻量句柄；state 指向 World 持有缓冲）

// =============================================================================
// 组件注册制（语义权威归 ECS-3 component_registry；[Game] 初始化期注册窗口）
// =============================================================================

// [Game] 初始化期；失败路径统一 Result（0001 重名 / 0002 非法布局 / 0004 碰撞）。
[[nodiscard]] core::Result<ComponentId> RegisterComponent(const ComponentDesc& desc);

// [Game] 类型化便捷入口：size/align 由 T 静态推导 + ECS-R02 注册期门槛静态断言
// （trivially copyable & destructible——父 §7 保证 #2 块拷贝 + MEM-R08）。
template <typename T>
[[nodiscard]] core::Result<ComponentId> RegisterComponent(std::string_view name,
                                                          const ComponentSerializerHooks* serializer = nullptr,
                                                          bool isTag = false) {
    static_assert(std::is_trivially_copyable_v<T>,
                  "ECS-R02：组件须 trivially copyable（父 §7 保证 #2 块拷贝门槛）");
    static_assert(std::is_trivially_destructible_v<T>, "ECS-R02：组件须 trivially destructible（MEM-R08）");
    static_assert(sizeof(T) <= 0xFFFF && alignof(T) <= 0xFFFF, "组件 size/align 须适配 u16 描述域");
    return RegisterComponent(ComponentDesc{name, static_cast<u16>(sizeof(T)), static_cast<u16>(alignof(T)),
                                           serializer, isTag});
}

// [Game] 单例组件注册（挂伪实体口径，语义归属 ECS-3；伪实体挂载变更归 ECS-7）。
[[nodiscard]] core::Result<WorldSingletonId> RegisterSingletonSlot(std::string_view name, u16 size,
                                                                   u16 align,
                                                                   const ComponentSerializerHooks* serializer);
template <typename T>
[[nodiscard]] core::Result<WorldSingletonId> RegisterSingleton(std::string_view name,
                                                               const ComponentSerializerHooks* serializer = nullptr) {
    static_assert(std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>,
                  "ECS-R02：单例组件同门槛");
    return RegisterSingletonSlot(name, static_cast<u16>(sizeof(T)), static_cast<u16>(alignof(T)), serializer);
}

[[nodiscard]] const ComponentInfo* Describe(ComponentId component) noexcept; // [Any]
[[nodiscard]] bool IsRegistered(ComponentId component) noexcept;             // [Any]
[[nodiscard]] u32 RegisteredCount() noexcept;                                // [Any]

// =============================================================================
// 模板后端前置声明（定义于各叶 .cpp；须在类内模板定义点前可见——两阶段名字查找）
// =============================================================================
namespace detail {
// CommandBuffer 模板后端（定义于 command_buffer.cpp，ECS-7）
void CmdBufferAddImpl(CommandBuffer& buffer, Entity entity, ComponentId component,
                      const void* value, u32 size);
[[nodiscard]] Entity CmdBufferCreateImpl(CommandBuffer& buffer);
void CmdBufferRemoveImpl(CommandBuffer& buffer, Entity entity, ComponentId component);
void CmdBufferDestroyImpl(CommandBuffer& buffer, Entity entity);
void CmdBufferSingletonAddImpl(CommandBuffer& buffer, ComponentId component, const void* value,
                               u32 size);
void CmdBufferSingletonRemoveImpl(CommandBuffer& buffer, ComponentId component);
[[nodiscard]] core::Result<void> CmdBufferExecuteImpl(CommandBuffer& buffer, World& world);
struct CommandBufferAccess { // 定义于 command_buffer.cpp（内部装配/转发用）
    static void AttachState(CommandBuffer& buffer, void* state) noexcept;
    static void* State(const CommandBuffer& buffer) noexcept;
};
// World 内部状态访问（internal 叶间转发用；定义于 world_facade.cpp；World 友元）
struct WorldAccess {
    static void* State(World& world) noexcept;
    static const void* StateConst(const World& world) noexcept;
    static void SetState(World& world, void* state) noexcept; // ECS::Init/Shutdown 装配
};
} // namespace detail

// ---- World 模板后端（定义于 world_facade.cpp；门面转发，本叶零二次校验口径 §5）----
[[nodiscard]] void* WorldFieldRead(const World& world, Entity entity, ComponentId component,
                                   u32 size) noexcept;
[[nodiscard]] void* WorldFieldWrite(World& world, Entity entity, ComponentId component,
                                    u32 size) noexcept;
[[nodiscard]] bool WorldHasComponent(const World& world, Entity entity, ComponentId component) noexcept;
[[nodiscard]] core::ErrorCode WorldGuardedAdd(World& world, Entity entity, ComponentId component,
                                              const void* value, u32 size);
[[nodiscard]] core::ErrorCode WorldGuardedRemove(World& world, Entity entity, ComponentId component);
[[nodiscard]] void* WorldSingletonField(World& world, WorldSingletonId singleton, u32 size) noexcept;
[[nodiscard]] const void* WorldSingletonFieldRead(const World& world, WorldSingletonId singleton,
                                                  u32 size) noexcept;

// =============================================================================
// CommandBuffer（ECS-7；结构变更唯一合法通道 ECS-R04；内存归 World，Tag=ECS）
// 线程：[Game]（系统内累积，S1/S2 同步点 flush——执行编排经 World::ExecuteCommands）
// =============================================================================
class CommandBuffer {
public:
    // O(1) 入队；返回占位 Entity（flush 前不可用，IsAlive=false 口径，ECS-7 §2.3）。
    [[nodiscard]] Entity CreateEntity();
    template <typename T>
    void Add(Entity entity, T value) { // O(1) 入队（值按值拷入命令记录）
        static_assert(std::is_trivially_copyable_v<T>, "ECS-R02");
        detail::CmdBufferAddImpl(*this, entity, ComponentTraits<T>::kId, &value, sizeof(T));
    }
    template <typename T>
    void Remove(Entity entity) {
        detail::CmdBufferRemoveImpl(*this, entity, ComponentTraits<T>::kId);
    }
    void Destroy(Entity entity); // O(1) 入队
    template <typename T>
    void SingletonAdd(T value) {
        static_assert(std::is_trivially_copyable_v<T>, "ECS-R02");
        detail::CmdBufferSingletonAddImpl(*this, ComponentTraits<T>::kId, &value, sizeof(T));
    }
    template <typename T>
    void SingletonRemove() {
        detail::CmdBufferSingletonRemoveImpl(*this, ComponentTraits<T>::kId);
    }
    // 同步点事务执行（[Game]；单次 flush 原子性：OOM → undo 逆序回滚，返回
    // OutOfMemory，World 保持 flush 前一致——ECS-7 §4.3）。正常由 App 经
    // World::ExecuteCommands 驱动；直接持有 CommandBuffer 的调用方（批量结构变更
    // 事务场景）可用本入口显式执行。
    [[nodiscard]] core::Result<void> Execute(World& world);

private:
    void* state_ = nullptr; // internal：CommandBufferState 不透明承载（ECS-7；零暴露）
    friend struct detail::CommandBufferAccess;
};

// =============================================================================
// World 门面（ECS-1；聚合下游叶实例，State 定义于 src/ecs/world_state.hpp——
// 公共头零布局暴露；实例由 ECS::Init/Shutdown 装配，禁止自行构造/销毁）
// =============================================================================
class World {
public:
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    // ---- 实体生命周期（→ ECS-2 / ECS-7）----
    [[nodiscard]] Entity Create();                 // [Game]；O(1) 摊还
    [[nodiscard]] core::ErrorCode Destroy(Entity); // [Game]；死实体/Null → NotFound
    [[nodiscard]] bool IsAlive(Entity) const;      // [Any]；O(1)；Null/占位 → false

    // ---- 结构变更守卫入口（→ ECS-7；[Game]；同步点契约 ECS-R04）----
    // 语义：O(1) 入队 World 命令缓冲，经 S1/S2 flush 执行（ECS-7 守卫层——同步点外
    // 直改结构的旁路在 ECS-5 迁移入口 DEBUG 断言拦截，第二道防线）。
    template <typename T>
    [[nodiscard]] core::ErrorCode Add(Entity entity, T value) {
        static_assert(std::is_trivially_copyable_v<T>, "ECS-R02");
        return WorldGuardedAdd(*this, entity, ComponentTraits<T>::kId, &value, sizeof(T));
    }
    template <typename T>
    [[nodiscard]] core::ErrorCode Remove(Entity entity) {
        return WorldGuardedRemove(*this, entity, ComponentTraits<T>::kId);
    }

    // ---- 组件存取（→ ECS-5/ECS-4 只读路径；指针有效期 = 至下次结构变更 flush）----
    // [Any]（同步点窗口内）；未含组件/悬垂 → nullptr（ECS-R03 无崩溃）。
    template <typename T>
    [[nodiscard]] const T* Get(Entity entity) const {
        return static_cast<const T*>(WorldFieldRead(*this, entity, ComponentTraits<T>::kId, sizeof(T)));
    }
    // [Game]；M8 后语义 = 仅系统执行上下文、按已声明读写集授权（E-ARB-5 方案 A；
    // v1 串行执行下自然成立）；指针有效期同 Get。
    template <typename T>
    [[nodiscard]] T* GetMutable(Entity entity) {
        return static_cast<T*>(WorldFieldWrite(*this, entity, ComponentTraits<T>::kId, sizeof(T)));
    }
    template <typename T>
    [[nodiscard]] bool Has(Entity entity) const { // [Any]
        return WorldHasComponent(*this, entity, ComponentTraits<T>::kId);
    }

    // ---- 单例组件（E-ARB-4 已决议；伪实体挂载）----
    template <typename T>
    [[nodiscard]] T* GetSingleton() { // [Game]
        return static_cast<T*>(WorldSingletonField(*this, ComponentTraits<T>::kId, sizeof(T)));
    }
    template <typename T>
    [[nodiscard]] const T* GetSingletonRead() const { // [Any] 只读（E-ARB-5⊃E-ARB-4）
        return static_cast<const T*>(WorldSingletonFieldRead(*this, ComponentTraits<T>::kId, sizeof(T)));
    }

    // ---- 批量结构变更事务入队面（[Game]；批量入队 + 单次 ExecuteCommands = 原子切换
    // 能力——调用方事务语义归上层，本叶只保证能力成立，ECS-7 §4.4）----
    // 值返回轻量句柄（state 指向 World 持有的缓冲；句柄无独立生命周期）
    [[nodiscard]] CommandBuffer Commands() noexcept;

    // ---- 同步点（[Game]；S1/S2 由 App 驱动——节拍决策不归本叶，ECS-1 §1.3）----
    [[nodiscard]] core::Result<void> ExecuteCommands(); // → ECS-7 事务性 flush

    // ---- 查询/系统注册（[Game] 初始化期；→ ECS-6 / ECS-9 注册链）----
    [[nodiscard]] core::Result<QueryId> RegisterQuery(const QueryDesc& desc);
    [[nodiscard]] core::Result<SystemId> RegisterSystem(const SystemDesc& desc);

    // ---- 系统执行（[Game]；每帧由 App 驱动，阶段语义 v1-frozen）----
    void RunSystems(SystemStage stage, const core::FrameTime& frameTime);

    // ---- 帧末（[Game]；帧末统计快照 ECS-10 + 残留命令 DEBUG 断言 ECS-7 §4.2；
    // 不含任何节拍决策）----
    void EndFrame() noexcept;

    // ---- 统计（[Any]；只读聚合，语义归 ECS-10）----
    [[nodiscard]] EcsStats QueryStats() const noexcept;

    // 构造/析构为 public 仅为静态承载（ECS::GetWorld 函数内 static World）——
    // 实例生命周期唯一合法路径 = ECS::Init/Shutdown 装配；自行构造的实例 state_
    // 恒空，全部 API 空值安全（Null 实体全 API 安全口径，父 §8）。
    World() = default;
    ~World() = default;

private:
    void* state_ = nullptr; // internal：WorldState 不透明承载（src/ecs/world_state.hpp）

    friend struct detail::WorldAccess;
    friend class CommandBuffer; // Execute(CommandBuffer → World) 内部协作
};

// =============================================================================
// 模块生命周期（ECS-1 §2.1；[Game]；Init 同步装配预算 <10ms，父 §4.1）
// =============================================================================
namespace ECS {

// 装配序（ECS-1 §4.1）：目录页/chunk 池预分配 → 注册窗口开启 → undo recorder 单向
// 接口注入（ECS-7→ECS-5）→ 计数器句柄登记校验（ECS-10）。双 Init 拒绝（0006）。
[[nodiscard]] core::Result<void> Init(const EcsConfig& config = {});
void Shutdown() noexcept; // §4.4：拒绝新系统执行 → 清空命令缓冲（残留记 Warn）→
                          // 逐 archetype 释放 chunk + Tag=ECS 归零校验 → 注册表保留
[[nodiscard]] bool IsInitialized() noexcept;
[[nodiscard]] World& GetWorld(); // DEBUG 未初始化断言

} // namespace ECS

} // namespace engine::ecs
