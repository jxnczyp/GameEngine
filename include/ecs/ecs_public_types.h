// =============================================================================
// ECS 模块级契约头 ecs_public_types.h —— 对外公共类型唯一物理定义点
// 详设路径：docs/ecs/split_L1.md（§1.4 冻结面归属表、§4 契约头唯一定义点口径）
//           + docs/ecs/world_facade_detailed_design.md §1.2（维护责任归 ECS-1，
//           其余叶只消费，不修改；语义归属按 §1.2 权威归属表，不随物理位置漂移）
// 线程标注口径：THR-R02 v2（E-ARB-5 方案 A，2026-11-28）——结构变更仅 [Game] 同步点
//           （S1/S2，ECS-R04 唯一归属 ECS-7）；组件值按 System 声明读写集可并行写；
//           只读查询 [Any]。
// 本头文件禁令（split_L1 §5 统一禁令 + ECS-1/ECS-3/ECS-10 特化）：
//   禁止 include 任何领域模块头（P1-1/DEP-R02，禁 Scene）；禁止渲染/资源/Profiler
//   符号（X02 关联）；禁止 *Internal/Impl* 命名（API-R02）；公共类型全部为纯值类型
//   或 token 不透明引用（API-R01：零内部裸指针返回）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"

#include <atomic>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <utility>

// ---- 前置声明（core FrameTime 前向声明，避免契约头拉入 core/runtime.hpp 全量）---
namespace engine::core {
struct FrameTime;
}

namespace engine::ecs {

using engine::core::ErrorCode;
using engine::core::kErrorOk;
using engine::core::u8;
using engine::core::u16;
using engine::core::u32;
using engine::core::u64;

// ---- ECS 错误段 0x0004（component_registry 详设 §2.1，v1-frozen）--------------
// 0001/0002/0003/0004 为冻结码；0005（NotFound）/0006（InvalidState）取 F2-2/F9-4
// 未落定项的「ECS 段扩充」候选口径（变更须 guardian 权衡工单收口）。
inline constexpr ErrorCode kErrorEcsDuplicateName = 0x0004'0001;          // 重名注册
inline constexpr ErrorCode kErrorEcsInvalidComponentLayout = 0x0004'0002;  // 非法组件布局
inline constexpr ErrorCode kErrorEcsWriterSetIncomplete = 0x0004'0003;     // 读写集声明层违规
inline constexpr ErrorCode kErrorEcsDuplicateId = 0x0004'0004;             // ComponentId 哈希碰撞
inline constexpr ErrorCode kErrorEcsNotFound = 0x0004'0005;                // 死实体/Null/未注册
inline constexpr ErrorCode kErrorEcsInvalidState = 0x0004'0006;            // 时序/状态违规
// OOM 统一复用 Core 段 0x0001_0001（core/containers 先例同口径；镜像常量避免全叶
// 拉入 containers.hpp，权威定义 = core::kErrorCoreOutOfMemory）。
inline constexpr ErrorCode kErrorOutOfMemory = 0x0001'0001;

// ---- Entity（v1-frozen：8B = u32 index + u32 gen，Core Handle 语义同构）--------
// 布局/代际语义唯一归属 ECS-1（split_L1 §1.4 表）；行为实现归 ECS-2。
struct Entity {
    u32 index = 0xFFFFFFFFu;
    u32 gen = 0; // 代际 0 保留给 Null 语义（MEM-R04 同构）

    [[nodiscard]] bool IsValid() const noexcept { return index != 0xFFFFFFFFu && gen != 0; }
    static constexpr Entity Null() noexcept { return Entity{}; }
    friend constexpr bool operator==(Entity, Entity) = default;
};
static_assert(sizeof(Entity) == 8 && alignof(Entity) == 4 &&
                  std::is_trivially_copyable_v<Entity>,
              "Entity 契约：8 bytes / align 4 / trivially copyable（v1-frozen）");

using ComponentId = u16;       // 注册制/哈希分配/碰撞=启动失败语义唯一归属 ECS-3
using WorldSingletonId = u16;  // 单例注册制语义唯一归属 ECS-3（类型行物理落点 = 本头）

// ---- 句柄式 Id（纯值；0 = 无效，注册自 1 起）---------------------------------
struct QueryId {
    u32 value = 0;
    [[nodiscard]] bool IsValid() const noexcept { return value != 0; }
    friend constexpr bool operator==(QueryId, QueryId) = default;
};
struct SystemId {
    u32 value = 0;
    [[nodiscard]] bool IsValid() const noexcept { return value != 0; }
    friend constexpr bool operator==(SystemId, SystemId) = default;
};

// ---- StructureEpoch（结构变更纪元计数器类型；读侧 ECS-6 / 写侧唯一 ECS-7）------
// F1-4 位宽未落定：本实现取 u64 无回绕候选口径（ECS-1 契约头维护，变更须 guardian）。
using StructureEpoch = u64;

// ---- SystemStage（v1-frozen 三阶段；类型行物理落点 = 本头，语义唯一归属 ECS-9）--
enum class SystemStage : u8 { PrePhysics = 0, PostPhysics, PreRender };

// ---- Span 值视图（公共契约面纯数据视图；有效期按所属接口契约）-----------------
template <typename T>
struct Span {
    T* data = nullptr;
    u64 count = 0;

    [[nodiscard]] T& operator[](u64 i) const noexcept { return data[i]; }
    [[nodiscard]] T* begin() const noexcept { return data; }
    [[nodiscard]] T* end() const noexcept { return data + count; }
    [[nodiscard]] bool Empty() const noexcept { return data == nullptr || count == 0; }
};

// ---- 序列化钩子类型（语义唯一归属 ECS-3，父 §7 保证 #3 遍历契约载体）----------
// 函数指针填充结构；领域模块注册期提供，Scene 按钩子遍历；ECS 不理解字段语义
// （P1-1：本头禁止 include Scene 或任何领域模块头）。
enum class FieldKind : u8 {
    F32,
    F64,
    I32,
    U32,
    U64,
    Bool,
    Vec2F,
    Vec3F,
    Vec4F,
    Mat4F,
    Handle,  // 引擎句柄类（纯数据票据，无裸所有权语义）
    Entity,  // ECS Entity 句柄
    Other    // 纯数据兜底类别（F3-2 粒度未落定，最小类别口径）
};

struct FieldAccessor {
    std::string_view name;
    u16 offset = 0;
    u16 size = 0;
    FieldKind kind = FieldKind::Other;
};

struct ComponentSerializerHooks {
    u32 fieldCount = 0;
    Span<const FieldAccessor> fields; // 指向注册方静态存储（进程生命周期承诺，ECS-3 §3）
};

// ---- EcsConfig（v1-evolving 字段，仅现两字段——ECS-1 §9-1）---------------------
struct EcsConfig {
    u32 expectedEntities = 65536;    // 目录预分配/容量规划口径（F1-1/F2-1 未落定）
    u16 componentCapacity = 256;     // 组件容量规划口径（F3-3 未落定）
};

// ---- EcsStats（字段 v1-evolving，语义唯一归属 ECS-10）-------------------------
struct EcsStats {
    u64 entityCount = 0;                // ← ECS-2 目录
    u64 archetypeCount = 0;             // ← ECS-5 archetype 表
    u32 chunkCount = 0;                 // ← ECS-5 chunk 列表（ECS-4 句柄计数）
    u64 structuralChangesThisFrame = 0; // ← ECS-7 flush 计数（帧末快照归零口径，W5）
    u64 queryTimeNs = 0;                // ← ECS-6 计时埋点（ECS-10→ECS-6 只读消费边）
};

// ---- QueryDesc（ECS-6 §2.1，v1-frozen 注册语义）--------------------------------
// with/without 过滤语义权威归 ECS-6；read/write 为 SystemDecl 权威声明源（W2 已放行
// 口径，归 ECS-9 注册链）的消费派生副本——本叶不作为权威源。
struct QueryDesc {
    Span<const ComponentId> read;
    Span<const ComponentId> write;
    Span<const ComponentId> with;
    Span<const ComponentId> without;
};

// ---- SystemDecl（ECS-8 §2.1；W2 已放行：权威读写集声明源，归 ECS-9 注册链）-----
struct SystemDecl {
    SystemId systemId;
    Span<const ComponentId> read;
    Span<const ComponentId> write;
    Span<const WorldSingletonId> singletonRead;
    Span<const WorldSingletonId> singletonWrite;
};

// ---- ComponentInfo（ECS-3 §2.5 Describe 返回；注册后指针恒有效承诺）------------
struct ComponentInfo {
    u16 size = 0;
    u16 align = 0;
    bool isTag = false;
    bool isSingleton = false;
    bool serializable = false;
};

// ---- ComponentTraits：组件类型 → ComponentId 编译期映射 ------------------------
// id = FNV-1a(name) 截断 u16，与注册分配算法同源（ECS-3 §2.2 强稳定语义）；领域
// 模块经 ECS_COMPONENT_TRAITS(T, "Name") 特化（Name 必须与注册名逐字一致）。
namespace detail {
[[nodiscard]] constexpr u32 Fnv1a32(std::string_view name) noexcept {
    u32 hash = 2166136261u;
    for (char c : name) {
        hash ^= static_cast<u8>(c);
        hash *= 16777619u;
    }
    return hash;
}
[[nodiscard]] constexpr ComponentId Fnv1a16(std::string_view name) noexcept {
    return static_cast<u16>(Fnv1a32(name) & 0xFFFFu); // 截断 u16（无探测/避让，ECS-3 §2.2）
}
} // namespace detail

template <typename T>
struct ComponentTraits {
    static constexpr ComponentId kId = 0; // 未特化哨兵（Get/Add 路径 DEBUG 断言拦截）
};

#define ECS_COMPONENT_TRAITS(T, NAME)                                                             \
    template <>                                                                                   \
    struct ::engine::ecs::ComponentTraits<T> {                                                    \
        static constexpr ::engine::ecs::ComponentId kId = ::engine::ecs::detail::Fnv1a16(NAME);   \
    };

// =============================================================================
// detail：契约头内联模板的后端实现前置声明（定义于各叶子 .cpp；非对外契约面）
// =============================================================================
// ---- 后端视图唯一权威类型前置声明（外层 engine::ecs 命名空间；2026-11-30 编译
// 第二轮修正：detail 内禁止重复前向声明同名类——未限定名曾解析出 detail::ChunkView/
// detail::QueryView 第二条类型轨，与外层 v1-frozen 权威类型不符，全量引用统一
// 限定为 engine::ecs::ChunkView / QueryView / WorldView）----
class ChunkView;
class QueryView;
class WorldView;

namespace detail {

// ---- 纪元读侧（写侧唯一 = ECS-7 flush；源经 SetEpochSourceImpl 装配注入）--------
void SetEpochSourceImpl(const std::atomic<StructureEpoch>* src) noexcept;
[[nodiscard]] StructureEpoch QueryCurrentEpochImpl() noexcept;

// ---- QueryView/ChunkView 后端（定义于 query.cpp，ECS-6）------------------------
[[nodiscard]] u32 QueryViewChunkCountImpl(u64 snapshotToken, StructureEpoch snapshotEpoch) noexcept;
[[nodiscard]] bool QueryViewChunkAtImpl(u64 snapshotToken, u32 index, u64* chunkTokenOut,
                                        u32* rowCountOut) noexcept;
[[nodiscard]] Span<const Entity> ChunkEntitiesImpl(u64 chunkToken) noexcept;
// 返回值 nullptr = 列不存在；countOut = 行数（SOA 列连续，stride = 组件 size）。
[[nodiscard]] void* ChunkFieldImpl(u64 chunkToken, ComponentId component, u64* countOut) noexcept;

struct ChunkViewAccess { // 方法定义于 query.cpp（ECS-6）
    // out 参数口径：契约头内联调用点（QueryView::ForEachChunk）对 ChunkView 的使用
    // 经 out 参数解耦；参数类型一律限定 engine::ecs::ChunkView（唯一权威类型轨）
    static void Make(u64 chunkToken, u32 rowCount, const SystemDecl* observeDecl,
                     engine::ecs::ChunkView* out) noexcept;
};
struct QueryViewAccess { // 方法定义于 query.cpp（ECS-6）
    static void SetSnapshot(engine::ecs::QueryView& view, u64 snapshotToken, StructureEpoch epoch,
                            const SystemDecl* observeDecl) noexcept;
    static void SetObserveDecl(engine::ecs::QueryView& view,
                               const SystemDecl* observeDecl) noexcept;
};

// ---- DEBUG 运行期读写观测（ECS-8 ObserveRwsetAccess 转发；定义于 rwset_validator.
// cpp——契约头内联调用方（ChunkView::FieldImpl）不产生 ECS-6→ECS-8 include 边）------
void ObserveRwsetAccessImpl(const SystemDecl& decl, ComponentId component, bool isWrite) noexcept;

// ---- WorldView 后端（方法定义于 world_facade.cpp，ECS-1 门面）-------------------
// 访问器结构本处完整声明（方法定义仍在 world_facade.cpp）——ECS-9 调度执行面
// 经契约头消费本结构，须见完整类型方可调用 Make/Token（同 detail::WorldAccess/
// CommandBufferAccess 于公共门面的先例）；WorldView 为前置声明的权威外层类型，
// 按值返回/引用参数声明点不要求类型完备（定义点位于 world_facade.cpp）。
struct WorldViewAccess {
    [[nodiscard]] static WorldView Make(u64 worldToken) noexcept;   // 定义于 world_facade.cpp
    [[nodiscard]] static u64 Token(const WorldView& view) noexcept; // 定义于 world_facade.cpp
};
[[nodiscard]] Entity WorldViewCreateImpl(u64 worldToken);
void WorldViewAddImpl(u64 worldToken, Entity entity, ComponentId component, const void* value,
                      u32 size);
void WorldViewRemoveImpl(u64 worldToken, Entity entity, ComponentId component);
void WorldViewDestroyImpl(u64 worldToken, Entity entity);
void WorldViewQueryImpl(u64 worldToken, QueryId query, engine::ecs::QueryView* out);

} // namespace detail

// ---- ChunkView / QueryView（v1-frozen 语义唯一归属 ECS-6）----------------------
// token 承载 internal 快照/chunk 引用（detail 命名空间编解码；公共面零裸指针——
// API-R01）。有效性：构造时至下次结构变更 flush（ECS-R04 同步点契约，ECS-7 归属）。
class ChunkView {
public:
    // SOA 列访问（写面：系统 Update 内经声明读写集授权——E-ARB-5 方案 A；未含组件
    // → DEBUG 断言 + RELEASE 空 span）。
    template <typename T>
    [[nodiscard]] Span<T> Field(ComponentId id) const noexcept {
        return FieldImpl<T>(id, false);
    }
    // 只读列访问（[Any] 语义）。
    template <typename T>
    [[nodiscard]] Span<const T> FieldRead(ComponentId id) const noexcept {
        return FieldImpl<const T>(id, true);
    }
    [[nodiscard]] Span<const Entity> Entities() const noexcept {
        return detail::ChunkEntitiesImpl(chunkToken_);
    }
    [[nodiscard]] u32 RowCount() const noexcept { return rowCount_; }

private:
    template <typename T>
    [[nodiscard]] Span<T> FieldImpl(ComponentId id, bool readOnly) const noexcept {
        static_assert(std::is_const_v<T> || !readOnly, "Field/FieldRead 类型-只读一致性");
        u64 n = 0;
        void* p = detail::ChunkFieldImpl(chunkToken_, id, &n);
        if (p == nullptr) {
            KASSERT(false, "ChunkView::Field 请求未含组件（column key={}）", id);
            return {};
        }
#ifndef NDEBUG
        if (observeDecl_ != nullptr) {
            detail::ObserveRwsetAccessImpl(*observeDecl_, id, !std::is_const_v<T>);
        }
#else
        (void)readOnly;
#endif
        return Span<T>{static_cast<T*>(p), n};
    }

    u64 chunkToken_ = 0; // internal：Chunk* 不透明编码（禁止外部解引用/缓存跨同步点）
    u32 rowCount_ = 0;
    const SystemDecl* observeDecl_ = nullptr; // DEBUG 观测插桩（ECS-9 就地注入，无副本持有）

    friend struct detail::ChunkViewAccess;
    friend class QueryView;
};

class QueryView {
public:
    [[nodiscard]] u32 ChunkCount() const noexcept {
#ifndef NDEBUG
        KASSERT(!IsExpired(), "QueryView 过期使用（结构变更 flush 后未重建）");
#else
        if (IsExpired()) {
            return 0; // RELEASE：空视图口径（ECS-6 §5）
        }
#endif
        return detail::QueryViewChunkCountImpl(snapshotToken_, epoch_);
    }
    [[nodiscard]] bool IsExpired() const noexcept {
        return snapshotToken_ == 0 || epoch_ != detail::QueryCurrentEpochImpl();
    }
    // 逐 chunk SOA 批量访问（缓存友好主迭代面）。
    template <typename F>
    void ForEachChunk(F&& fn) const {
        const u32 n = ChunkCount();
        for (u32 i = 0; i < n; ++i) {
            u64 chunkToken = 0;
            u32 rowCount = 0;
            if (!detail::QueryViewChunkAtImpl(snapshotToken_, i, &chunkToken, &rowCount)) {
                break;
            }
            ChunkView chunk; // 完整定义见上文；out 参数就地构造（完备性不依赖声明点）
            detail::ChunkViewAccess::Make(chunkToken, rowCount, observeDecl_, &chunk);
            fn(chunk);
        }
    }
    // 逐实体便利形式（单组件；闭包 fn(Entity, T&)——RELEASE 内联验证口径 ECS-6 §6）。
    template <typename T, typename F>
    void ForEach(F&& fn) const {
        static_assert(!std::is_const_v<T>, "ForEach 写面组件类型须非 const（只读用 ForEachRead）");
        ForEachChunk([&](ChunkView chunk) {
            Span<const Entity> entities = chunk.Entities();
            Span<T> column = chunk.Field<T>(ComponentTraits<T>::kId);
            for (u32 r = 0; r < chunk.RowCount(); ++r) {
                fn(entities[r], column[r]);
            }
        });
    }
    template <typename T, typename F>
    void ForEachRead(F&& fn) const {
        ForEachChunk([&](ChunkView chunk) {
            Span<const Entity> entities = chunk.Entities();
            Span<const T> column = chunk.FieldRead<T>(ComponentTraits<T>::kId);
            for (u32 r = 0; r < chunk.RowCount(); ++r) {
                fn(entities[r], column[r]);
            }
        });
    }

private:
    u64 snapshotToken_ = 0; // internal：查询快照不透明编码（per-QueryId 单槽，重建即失效）
    StructureEpoch epoch_ = 0;
    const SystemDecl* observeDecl_ = nullptr; // DEBUG 观测插桩（ECS-9 注入权威声明只读指针）

    friend struct detail::QueryViewAccess;
    friend struct detail::ChunkViewAccess;
};

// ---- WorldView（ECS-R05 v1.6 受限访问面；系统执行上下文唯一 World 入口）--------
// 仅暴露：结构命令缓冲提交 + 只读查询；组件值写 API 对系统上下文不可达（接口封闭，
// rwset_validator §2.6 权威细则）。经全局 World& 直调写 API = 违规访问（DEBUG 断言
// 拦截面归 ECS-1 装配扫描证据）。
class WorldView {
public:
    [[nodiscard]] Entity CreateEntity(); // [Game] 结构命令入队（占位语义，ECS-7 §2.3）
    template <typename T>
    void Add(Entity entity, T value) {
        static_assert(std::is_trivially_copyable_v<T>, "组件须 trivially copyable（ECS-R02）");
        detail::WorldViewAddImpl(worldToken_, entity, ComponentTraits<T>::kId, &value, sizeof(T));
    }
    template <typename T>
    void Remove(Entity entity) {
        detail::WorldViewRemoveImpl(worldToken_, entity, ComponentTraits<T>::kId);
    }
    void Destroy(Entity entity);
    [[nodiscard]] QueryView Query(QueryId query) const; // [Any 只读]

private:
    u64 worldToken_ = 0; // internal：WorldState* 不透明编码
    friend struct detail::WorldViewAccess;
};

// ---- SystemDesc（ECS-9 §2.1 注册；decl = 权威声明源宿主，W2 口径）--------------
// stage 字段为 v1-evolving 字段集（详设 §2.1 签名未含阶段字段，帧内三阶段分组必需，
// 字段集演进不触碰 RegisterSystem v1-frozen 语义——ABI 表 §2.4 口径）。
struct SystemDesc {
    using UpdateFn = void (*)(WorldView, QueryView, const engine::core::FrameTime&);
    std::string_view name;
    QueryId query;
    SystemDecl decl;
    SystemStage stage = SystemStage::PostPhysics;
    u16 order = 0;
    UpdateFn update = nullptr;
};

// ---- ComponentDesc（ECS-3 §2.1 注册载体）--------------------------------------
struct ComponentDesc {
    std::string_view name; // 全局唯一；重复 → 0x0004_0001（DEBUG 断言仅快速反馈）
    u16 size = 0;          // 由 T 静态推导（RegisterComponent<T>）；isTag 时允许 0
    u16 align = 0;         // 2 的幂且 ≤ 64（chunk 64B 对齐约束，ECS-4 复核门槛）
    const ComponentSerializerHooks* serializer = nullptr; // 空 = 不可序列化组件
    bool isTag = false;    // 零大小标签组件
};

} // namespace engine::ecs
