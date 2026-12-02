// =============================================================================
// Scene S-5b 序列化编排/迁移/快照（level_ops）· 单元测试（test_level_ops.cpp）
// 依据：docs/scene/level_ops_detailed_design.md §8 单元测试清单（权威，逐条覆盖）
// 被测面：include/scene/level_ops.hpp 公共契约（SerializeLevel/DeserializeLevel/
//       SnapshotWorld/RestoreWorld/RegisterMigrator/DispatchLevelIr/LevelIR）
// harness 风格：同构 tests/scene/test_scene_hierarchy.cpp（ScopedEcs 守卫 /
//       --order decl / 组件名全局唯一 / 注册一次性幂等守卫 / 陷阱段独立编译）
//
// ============================ 运行说明（强制） ==============================
// 1. 顺序约束：ECS 单实例生命周期为进程级全局 + 组件/迁移器注册表进程级保留
//    ——必须 --order decl 声明序运行，每用例自持 Init/Shutdown（ScopedEcs 守卫）。
//    【注册一次性】"Scene.*" 冻结名与 "SceneTest.*" 组件名二次注册 = DEBUG
//    DuplicateName 终止（test_scene_hierarchy.cpp 注记-1 先例）——EnsureRegistered()
//    幂等守卫适配整进程/逐用例（--per-case）两种口径。
//    【迁移器注册顺序】t04 自持：先"链缺失"断言（注册表尚无 (0,1) 迁移器）→
//    注册 → 链执行/幂等/失败注入；注册表进程级存续（详设 §4.4），t04 之后的用例
//    携带 (0,1) 迁移器不影响 v1 记录加载（版本相等零迁移直通）。
// 2. 时间限制（强制）：全部执行经 tools/run_test.sh 限时；并发/压力循环一律
//    steady_clock 截止时间退出，无无限阻塞等待；任何 TIMEOUT 视为测试失败：
//      tools/run_test.sh ./test_level_ops --order decl      # 整进程 60s
//      tools/run_test.sh ./test_level_ops --per-case        # 逐用例 30s
// 3. 压力分档（v1.10）：[stress] 用例规模 = 文件内常量 STRESS_SCALE（调试档千级，
//    -DSTRESS_FULL 切全量档）；快闸门跑调试档，终局全闸门 -DSTRESS_FULL 跑全量。
// 4. DEBUG 断言陷阱段（文件尾 #if defined(LEVEL_OPS_TEST_ASSERT_TRAP)）：迁移器
//    注册表初始化期单线程断言（level_ops.cpp RegisterMigrator NDEBUG 包夹）会
//    std::abort()，不能与正常用例同进程。独立编译 + 用例名过滤运行（退出码 134 /
//    信号 -6 = 通过）：
//      ./test_level_ops_asserts "trap: RegisterMigrator 跨线程调用 DEBUG KASSERT 终止"
//
// ============================ 编译命令（主会话执行） =========================
// 派发契约命令（须补链实现 TU——含被测叶与全部依赖叶，与
//   tests/scene/test_scene_hierarchy.cpp 头注编译命令同口径；math header-only）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/scene/test_level_ops.cpp \
//     src/scene/*.cpp src/ecs/*.cpp src/core/*.cpp src/core/*/*.cpp \
//     -o test_level_ops
// 陷阱段（同上追加 -DLEVEL_OPS_TEST_ASSERT_TRAP -o test_level_ops_asserts）
//
// 主会话闸门命令：
//   python3 tools/gate.py fast scene/level_ops   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full scene/level_ops   # 全闸门：DEBUG+RELEASE+trap 三态并行
//
// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常①迁移链 → t04（可达子集 v0→v1 单级链/逐级不跳步/整链幂等/重复加载单次
//   迁移；多级链 v1→v2→v3 在 kSceneFormatVersion=1 冻结值下不可达——登记-1）
// 正常②双格式往返 → t02；正常③Guid 经钩子分发往返 → t02；正常④Math POD 位
//   精确（二进制 memcmp 含 -0.0f/2^24+1 位型）→ t02
// 边界：空集全跳过 → t05；rootScope 非根子树限定 → t02；版本相等零迁移直通 →
//   t03；重复注册拒绝 → t04
// 异常：链缺失 MigratorMissing → t04；失败注入失败码透传 → t04；未注册组件跳过
//   +Warn（行为级）→ t08；损坏位翻转/截断 → t03；Restore OOM 事务回滚（P1-5，
//   可达注入点=RootSet 容量预检）→ t05（登记-3）；快照还原全等 → t05；非序列化
//   组件（体力值）不还原声明验证 → t05
// 并发：[IO] 编解码隔离口径 → t06；Restore 期间 QueryStats 读一致性 → t06；
//   注册表初始化期单线程断言 → trap 段
// CI 联动：迁移链闭合（当前版本图闭合直通 + 注册面拒绝非相邻级）→ t03/t04
//
// ================== 缺陷/口径登记（比对设计契约 vs 实现） ====================
// 登记-1（口径缺口·建议详设/实现收口）：§8「多级链 v1→v2→v3 逐级执行」与「跳级
//   缺中间级」不可达——kSceneFormatVersion=1（codec.hpp:50 v1-frozen）且
//   DeserializeLevelCommon 对 version>current 先返 VersionMismatch（level_ops.cpp
//   :694），CheckMigrationChain 只在 version<current 时进入且最多单级。多级迁移
//   路径（ApplyMigrationChain 多轮循环）当前为死代码，直至版本常量升级。已覆盖
//   可达子集（v0→v1）。建议：版本常量升 2+ 时补齐清单，或详设 §8 注记可达口径。
// 登记-2（口径注记·建议契约措辞收口）：level_ops.hpp:184「迁移器作用于解码后
//   NodeTree（原地变换）」与 codec.hpp:114-115「解码产物 build_arena=null，构建面
//   调用一律返回 false/nullptr」矛盾——解码产物上 Set*/AddChild 全部失败，原地
//   变换不可行；迁移器唯一可行路径 = 经 arena 重建子树并重赋 ir.root（本测试按
//   此口径实现并验证）。建议契约头措辞修正或 codec 放开解码产物构建面（二选一）。
// 登记-3（口径注记·非缺陷）：P1-5「RestoreWorld 中途 OOM → 事务回滚」的真实
//   中途注入点在 ECS-7 CommandBuffer::Execute undo 载体内部（level_ops.cpp:834-836
//   直通复用），公共面唯一可达注入点 = DispatchLevelIr RootSet 容量预检（flush
//   前失败、零命令入队）。本测试覆盖该可达点 + 播放前状态保持 + 快照可重试；
//   flush 途中 OOM 回滚归 ECS-7 叶测试。
// 登记-4（低风险·建议 DEBUG 观测锚点）：UnserializedWarn 计数器
//   g_unserializedSkipCount（level_ops.cpp:247）为 internal 无公共观测口——「未
//   注册组件跳过 + Warn 计数」只能行为级验证（跳过不失败）。如需计数断言，建议
//   仿 scene_hierarchy DebugDanglingSkipCount 先例提供 DEBUG 锚点。
// 登记-5（返修单 2026-12-01 · 测试侧修整记录，断言语义均不放宽）：
//   (a) QueryStats 帧末快照口径（ECS-10：首次 EndFrame 前统计 = Init 零快照，
//       tests/ecs 统计锚先例）——Flush 入口统一追加 world.EndFrame()，全部
//       entityCount 断言经此取得本帧快照（存活实体数语义不变）。
//   (b) QueryView 过期 KASSERT 触发类消除：t07 悬垂自愈改本地死根压实
//       CompactDeadRoots（直写 RootSet 单例，level_ops WriteRoots 段先例同口径）。
//       依据：RepairDanglingHierarchy 的 g_hierarchyQuery 为进程级 static（注册
//       会话作用域，hierarchy 注记-2），跨 Init/Shutdown 会话复用 = 空视图
//       token=0 → ChunkCount KASSERT；t05 全文零 Query/QueryView 使用（grep 证实）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <span>
#include <string>
#include <thread>
#include <initializer_list>
#include <string_view>
#include <vector>

#include "scene/level_ops.hpp"

namespace ecs = engine::ecs;
namespace scene = engine::scene;
namespace core = engine::core;
namespace math = engine::math;
using engine::core::u32;
using engine::core::u8;

// =============================================================================
// 冻结面编译期镜像（比对基准 = 派发提示词内联 §2 契约 + 磁盘契约头）
// =============================================================================
static_assert(scene::kErrorSceneMigratorMissing == 0x0008'0003,
              "错误码镜像：Scene 段 MigratorMissing（唯一定义点 scene_errors.h）");
static_assert(scene::kErrorSceneVersionMismatch == 0x0005'0003,
              "错误码镜像：Asset 段 VersionMismatch 复用声明（非依赖）");
static_assert(scene::kErrorSceneInvalidParam == 0x0001'0002,
              "错误码镜像：Core 通用段 InvalidParam（scene_hierarchy.h 先例）");
static_assert(ecs::kErrorOutOfMemory == 0x0001'0001, "错误码镜像：Core 段 OOM");
static_assert(scene::kSceneSchemaId == 0x0003 && scene::kSceneFormatVersion == 1,
              "格式版本唯一锚点 = codec.hpp（文本与二进制共用）");
static_assert(sizeof(scene::TransformPayload) == 48 && alignof(scene::TransformPayload) == 16,
              "布局镜像：TransformPayload 48B/16（S-1 冻结面）");
static_assert(sizeof(scene::HierarchyPayload) == 28 && alignof(scene::HierarchyPayload) == 4,
              "布局镜像：HierarchyPayload 28B/4（S1-DEF-1）");
static_assert(scene::kRootSetCapacity == 1024, "RootSet 容量锚定 1024");
static_assert(sizeof(scene::Guid) == 16, "Guid 契约：128-bit POD");
static_assert(sizeof(scene::SchemaVersionFields) == 4, "版本头字段布局 v1-frozen：{u16, u16}");

namespace {

// ---- 压力分档常量（v1.10：调试档千级，-DSTRESS_FULL 切全量档）----------------
#if defined(STRESS_FULL)
inline constexpr u32 STRESS_SCALE = 10000;
#else
inline constexpr u32 STRESS_SCALE = 1000;
#endif

// ---- 生命周期守卫（先例 = tests/ecs ScopedEcs）--------------------------------
struct ScopedEcs {
    ScopedEcs() { REQUIRE(ecs::ECS::Init().IsOk()); }
    ~ScopedEcs() { ecs::ECS::Shutdown(); } // 幂等
    ScopedEcs(const ScopedEcs&) = delete;
    ScopedEcs& operator=(const ScopedEcs&) = delete;
};

// ---- 测试组件（声明式集合/非序列化组件/Guid 往返用）---------------------------
struct TestGuidPayload { // 序列化组件（提供 serializer 钩子）
    scene::Guid guid;
    core::u32 tag;
};
struct TestStamina { // 非序列化组件（详设 §8「Physics 体力值」同构）
    core::u32 hp;
};
static_assert(std::is_trivially_copyable_v<TestGuidPayload>, "ECS-R02");
static_assert(std::is_trivially_copyable_v<TestStamina>, "ECS-R02");

const ecs::FieldAccessor kGuidFields[] = {
    {"guid", 0, 16, ecs::FieldKind::Other},
    {"tag", 16, 4, ecs::FieldKind::U32},
};
const ecs::ComponentSerializerHooks kGuidHooks{
    2, ecs::Span<const ecs::FieldAccessor>{kGuidFields, 2}};

// ---- 注册一次性幂等守卫（组件注册表进程级保留）--------------------------------
bool g_regOnce = false;

void EnsureRegistered() {
    if (g_regOnce) {
        return;
    }
    REQUIRE(scene::RegisterHierarchyComponents().IsOk());
    REQUIRE(ecs::RegisterComponent<TestGuidPayload>("SceneTest.GuidRef", &kGuidHooks).IsOk());
    REQUIRE(ecs::RegisterComponent<TestStamina>("SceneTest.Stamina").IsOk());
    g_regOnce = true;
}

void Flush(ecs::World& world) {
    REQUIRE(world.ExecuteCommands().IsOk());
    // ECS-10 帧末快照口径：QueryStats 仅反映 EndFrame 时的统计快照（首次 EndFrame
    // 前 = Init 零快照，tests/ecs/test_ecs.cpp 统计锚先例同口径）——本文件全部
    // entityCount 断言经本入口取得本帧快照；断言语义（存活实体数）不放宽。
    world.EndFrame();
}

// RootSet 会话内补挂（SingletonAdd 惰性伪实体挂载路径，test_scene_hierarchy 先例）
void SeedRootSet(ecs::World& world) {
    auto cmds = world.Commands();
    cmds.SingletonAdd(scene::RootSetPayload{});
    Flush(world);
}

// ---- 组件写入辅助（[Game] 守卫入口 + 同步点）----------------------------------
scene::TransformPayload MakeXf(float x, float y, float z) {
    scene::TransformPayload t{};
    t.position = math::Vec3{x, y, z};
    t.scale = math::Vec3{1.0f, 1.0f, 1.0f};
    return t; // rotation = Quat{} 默认（两侧同字节）
}

void AddXf(ecs::World& world, ecs::Entity e, const scene::TransformPayload& t) {
    REQUIRE(world.Add<scene::TransformPayload>(e, t) == core::kErrorOk);
    Flush(world); // 同步点契约：World::Add 只入队不执行（world_facade.cpp
                  // WorldGuardedAdd），组件生效须 flush；对空缓冲幂等安全
}
void AddGuid(ecs::World& world, ecs::Entity e, const TestGuidPayload& g) {
    REQUIRE(world.Add<TestGuidPayload>(e, g) == core::kErrorOk);
    Flush(world); // 同步点契约（同上）
}
void AddStam(ecs::World& world, ecs::Entity e, core::u32 hp) {
    REQUIRE(world.Add<TestStamina>(e, TestStamina{hp}) == core::kErrorOk);
    Flush(world); // 同步点契约（同上）
}

void SetParentOk(ecs::World& world, ecs::Entity child, ecs::Entity parent) {
    auto cmds = world.Commands();
    REQUIRE(scene::SetParent(child, parent, cmds) == core::kErrorOk);
    Flush(world);
}

// ---- 读回辅助（缺组件 = nullptr；全部经 World 公共只读面）----------------------
const scene::TransformPayload* XformOf(ecs::World& world, ecs::Entity e) {
    return world.Get<scene::TransformPayload>(e);
}
const TestGuidPayload* GuidOf(ecs::World& world, ecs::Entity e) {
    return world.Get<TestGuidPayload>(e);
}
scene::HierarchyPayload HierarchyOf(ecs::World& world, ecs::Entity e) {
    static const scene::HierarchyPayload kZero{};
    const scene::HierarchyPayload* h = world.Get<scene::HierarchyPayload>(e);
    return h != nullptr ? *h : kZero;
}
scene::RootSetPayload RootsCopy(ecs::World& world) {
    const scene::RootSetPayload* rs = world.GetSingletonRead<scene::RootSetPayload>();
    return rs != nullptr ? *rs : scene::RootSetPayload{};
}
u32 RootCount(ecs::World& world) { return RootsCopy(world).count; }
ecs::Entity LastRoot(ecs::World& world) {
    const scene::RootSetPayload rs = RootsCopy(world);
    return rs.count > 0 ? rs.roots[rs.count - 1] : ecs::Entity::Null();
}

// 死根压实（直写 RootSet 单例——src/scene/level_ops.cpp WriteRoots 段先例同口径）。
// 不使用 RepairDanglingHierarchy：其 g_hierarchyQuery 为进程级 static（注册会话
// 作用域），跨 Init/Shutdown 会话复用将命中 QueryView 过期 KASSERT
//（test_scene_hierarchy.cpp 注记-2 口径——自愈仅限注册会话内使用；本文件 t07 非
// 注册会话）。本辅助仅压实死根（实体侧悬垂修复不在范围：t07 销毁为整树销毁）。
void CompactDeadRoots(ecs::World& world) {
    if (scene::RootSetPayload* rs = world.GetSingleton<scene::RootSetPayload>();
        rs != nullptr) {
        core::u32 w = 0;
        for (core::u32 i = 0; i < rs->count; ++i) {
            if (world.IsAlive(rs->roots[i])) {
                rs->roots[w++] = rs->roots[i]; // 保序压实（同 RepairDanglingHierarchy §5）
            }
        }
        rs->count = w;
    }
}

// ---- 谓词收敛（REQUIRE 内禁 &&）-----------------------------------------------
bool SameXfBits(const scene::TransformPayload& a, const scene::TransformPayload& b) {
    return std::memcmp(&a, &b, sizeof(scene::TransformPayload)) == 0;
}
bool SameGuidBits(const TestGuidPayload& a, const TestGuidPayload& b) {
    return std::memcmp(&a, &b, sizeof(TestGuidPayload)) == 0;
}

// ---- 序列化/装载辅助（双载体对称；调用方负责 flush）---------------------------
std::string SaveText(ecs::Entity root) {
    scene::TextWriter w(core::MemTag::Serialization, 0);
    REQUIRE(scene::SerializeLevel(root, w, scene::FormatKind::TextDebug).IsOk());
    return std::string(w.View());
}

std::vector<u8> SaveBinary(ecs::Entity root) {
    core::BinaryWriter w(core::MemTag::Serialization, 0);
    REQUIRE(scene::SerializeLevel(root, w, scene::FormatKind::BinaryRuntime).IsOk());
    core::BinaryBuffer buf = w.TakeBuffer();
    REQUIRE(buf.size > 0);
    return std::vector<u8>(buf.data, buf.data + buf.size);
}

core::Result<core::u32> LoadText(ecs::World& world, std::string_view text) {
    scene::TextReader reader(text);
    ecs::CommandBuffer cmds = world.Commands();
    return scene::DeserializeLevel(reader, cmds);
}

core::Result<core::u32> LoadBinary(ecs::World& world, const std::vector<u8>& bytes) {
    core::BinaryReader reader(std::span<const u8>{bytes.data(), bytes.size()});
    ecs::CommandBuffer cmds = world.Commands();
    return scene::DeserializeLevel(reader, cmds);
}

core::Result<void> RestoreFromBytes(const std::vector<u8>& bytes) {
    core::BinaryReader reader(std::span<const u8>{bytes.data(), bytes.size()});
    return scene::RestoreWorld(reader);
}

// ---- 手工 IR 构建（TreeNode 构建面 = codec 唯一通道）---------------------------
struct ScopedArena {
    core::FrameArena arena;
    ScopedArena() { REQUIRE(arena.Init(core::u64{1} << 20)); }
    ~ScopedArena() { arena.Shutdown(); }
    ScopedArena(const ScopedArena&) = delete;
    ScopedArena& operator=(const ScopedArena&) = delete;
};

scene::TreeNode* AddEntityNode(scene::TreeNode* parent, core::FrameArena& arena,
                               std::string_view name) {
    return parent->AddChild(arena, name);
}

scene::TreeNode* AddComponentNode(scene::TreeNode* entityNode, core::FrameArena& arena,
                                  core::u64 id, const void* data, core::u64 size) {
    scene::TreeNode* comp = entityNode->AddChild(arena, "component");
    if (comp == nullptr || !comp->SetU64("id", id)) {
        return nullptr;
    }
    if (size > 0 && (data == nullptr || !comp->SetBlock("data", data, size))) {
        return nullptr;
    }
    return comp;
}

// 标准记录：版本头(schema,version) + root + entity(a) ⊃ entity(b)（entityName 支持
// v0 口径 "ent"）；failMarker = 追加 id 0xE001 数据块前缀 "FAIL"（失败注入标记）。
std::vector<u8> MakeBinaryRecord(core::u16 schema, core::u16 version,
                                 const scene::TransformPayload& a,
                                 const scene::TransformPayload& b,
                                 std::string_view entityName, bool failMarker) {
    ScopedArena sa;
    scene::TreeNode* root = scene::TreeNode::Create(sa.arena, "root");
    REQUIRE(root != nullptr);
    scene::TreeNode* e1 = AddEntityNode(root, sa.arena, entityName);
    REQUIRE(e1 != nullptr);
    REQUIRE(AddComponentNode(e1, sa.arena, ecs::ComponentTraits<scene::TransformPayload>::kId,
                             &a, sizeof(a)) != nullptr);
    if (failMarker) {
        const u8 marker[8] = {'F', 'A', 'I', 'L', 0, 0, 0, 0};
        REQUIRE(AddComponentNode(e1, sa.arena, 0xE001, marker, sizeof(marker)) != nullptr);
    }
    scene::TreeNode* e2 = AddEntityNode(e1, sa.arena, entityName);
    REQUIRE(e2 != nullptr);
    REQUIRE(AddComponentNode(e2, sa.arena, ecs::ComponentTraits<scene::TransformPayload>::kId,
                             &b, sizeof(b)) != nullptr);
    core::BinaryWriter w(core::MemTag::Serialization, 0);
    REQUIRE(scene::WriteSchemaVersionHeader(w, scene::SchemaVersionFields{schema, version}).IsOk());
    REQUIRE(scene::EncodeBinary(scene::NodeTree{root, &sa.arena}, w).IsOk());
    core::BinaryBuffer buf = w.TakeBuffer();
    REQUIRE(buf.size > 0);
    return std::vector<u8>(buf.data, buf.data + buf.size);
}

// 扁平宽快照：版本头(3,1) + root + rootCount 个空实体节点（RestoreWorld 容量预检
// OOM 注入载体）。
std::vector<u8> MakeWideRecord(core::u32 rootCount) {
    ScopedArena sa;
    scene::TreeNode* root = scene::TreeNode::Create(sa.arena, "root");
    REQUIRE(root != nullptr);
    for (u32 i = 0; i < rootCount; ++i) {
        REQUIRE(AddEntityNode(root, sa.arena, "entity") != nullptr);
    }
    core::BinaryWriter w(core::MemTag::Serialization, 0);
    REQUIRE(scene::WriteSchemaVersionHeader(w, scene::SchemaVersionFields{0x0003, 1}).IsOk());
    REQUIRE(scene::EncodeBinary(scene::NodeTree{root, &sa.arena}, w).IsOk());
    core::BinaryBuffer buf = w.TakeBuffer();
    REQUIRE(buf.size > 0);
    return std::vector<u8>(buf.data, buf.data + buf.size);
}

} // namespace

// =============================================================================
// 组件类型轨（全局作用域显式特化——scene_hierarchy.h 文件尾同口径）
// =============================================================================
ECS_COMPONENT_TRAITS(TestGuidPayload, "SceneTest.GuidRef")
ECS_COMPONENT_TRAITS(TestStamina, "SceneTest.Stamina")

// =============================================================================
// scene_lv.t01 —— 注册会话与合规锚点（错误码/布局镜像 + 序列化面声明）
// =============================================================================
TEST_CASE("scene_lv.t01 注册会话与合规锚点") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();

    // 镜像错误码运行期可达（常量面已 static_assert，此处锚定注册条目）
    const ecs::ComponentInfo* ti =
        ecs::Describe(ecs::ComponentTraits<scene::TransformPayload>::kId);
    REQUIRE(ti != nullptr);
    REQUIRE(ti->serializable); // S-1 钩子提供侧
    const ecs::ComponentInfo* ri =
        ecs::Describe(ecs::ComponentTraits<scene::RootSetPayload>::kId);
    REQUIRE(ri != nullptr);
    REQUIRE(ri->isSingleton);
    REQUIRE(!ri->serializable); // RootSet 派生结构不参与序列化

    // 测试组件序列化面：GuidPayload 有钩子（可序列化）；Stamina 无钩子（不可序列
    // 化——详设 §8「非序列化组件不还原」声明验证的物理前提）
    const ecs::ComponentInfo* gi = ecs::Describe(ecs::ComponentTraits<TestGuidPayload>::kId);
    REQUIRE(gi != nullptr);
    REQUIRE(gi->size == 24); // Guid 16B（8 对齐）+ u32 + 4B 尾填充
    REQUIRE(gi->serializable);
    const ecs::ComponentInfo* si = ecs::Describe(ecs::ComponentTraits<TestStamina>::kId);
    REQUIRE(si != nullptr);
    REQUIRE(si->size == 4);
    REQUIRE(!si->serializable);

    SeedRootSet(world);
    REQUIRE(world.IsAlive(world.Create())); // World 基线可用性锚点
}

// =============================================================================
// scene_lv.t02 —— 双格式往返 + Guid/Math POD 经分发链往返 + 裸实体 +
//                 rootScope 子树限定 + 悬垂/Null/格式档位失败面
// §8：正常②③④ + 边界「rootScope 非根实体」
// =============================================================================
TEST_CASE("scene_lv.t02 双格式往返与子树限定") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const scene::TransformPayload tA = MakeXf(1.0f, 2.0f, 3.0f);
    const scene::TransformPayload tB = MakeXf(4.0f, 5.0f, 6.0f);
    const scene::TransformPayload tC = MakeXf(7.0f, 8.0f, 9.0f);
    const TestGuidPayload g1{scene::Guid{0x1122334455667788ull, 0x99AABBCCDDEEFF00ull}, 42u};

    ecs::Entity root = world.Create();
    ecs::Entity c1 = world.Create();
    ecs::Entity c2 = world.Create();
    ecs::Entity bare = world.Create();
    AddXf(world, root, tA);
    AddGuid(world, root, g1);
    AddStam(world, root, 77u);
    AddXf(world, c1, tB);
    AddStam(world, c1, 88u);
    AddXf(world, c2, tC);
    AddXf(world, bare, tA); // 裸实体（无层级组件）
    SetParentOk(world, c1, root);
    SetParentOk(world, c2, c1);

    // ---- 文本往返（含 3 实体链 + Guid/Stamina 声明过滤）------------------------
    {
        const std::string text = SaveText(root);
        const u32 rootsBefore = RootCount(world);
        const core::Result<core::u32> r = LoadText(world, text);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 3); // 实体数 = root/c1/c2
        Flush(world);
        REQUIRE(RootCount(world) == rootsBefore + 1);

        const ecs::Entity nr = LastRoot(world);
        REQUIRE(world.IsAlive(nr));
        const scene::TransformPayload* nx = XformOf(world, nr);
        REQUIRE(nx != nullptr);
        REQUIRE(nx->position.x == tA.position.x);
        REQUIRE(nx->position.y == tA.position.y);
        REQUIRE(nx->position.z == tA.position.z);
        const TestGuidPayload* ng = GuidOf(world, nr);
        REQUIRE(ng != nullptr);
        REQUIRE(ng->guid.hi == g1.guid.hi); // Guid 文本引用经钩子分发往返
        REQUIRE(ng->guid.lo == g1.guid.lo);
        REQUIRE(ng->tag == g1.tag);
        REQUIRE(!world.Has<TestStamina>(nr)); // 非序列化组件不进文件

        const scene::HierarchyPayload h = HierarchyOf(world, nr);
        const ecs::Entity nc1 = h.firstChild;
        REQUIRE(world.IsAlive(nc1));
        REQUIRE(HierarchyOf(world, nc1).parent == nr);
        REQUIRE(HierarchyOf(world, nc1).depth == 1);
        const scene::TransformPayload* n1 = XformOf(world, nc1);
        REQUIRE(n1 != nullptr);
        REQUIRE(n1->position.x == tB.position.x);
        REQUIRE(n1->position.z == tB.position.z);
        REQUIRE(!world.Has<TestStamina>(nc1));
        const ecs::Entity nc2 = HierarchyOf(world, nc1).firstChild;
        REQUIRE(world.IsAlive(nc2));
        REQUIRE(HierarchyOf(world, nc2).parent == nc1);
        REQUIRE(HierarchyOf(world, nc2).depth == 2);
        REQUIRE(HierarchyOf(world, nc2).next == ecs::Entity::Null());
        const scene::TransformPayload* n2 = XformOf(world, nc2);
        REQUIRE(n2 != nullptr);
        REQUIRE(n2->position.y == tC.position.y);
    }

    // ---- 二进制往返（Math POD 位精确：-0.0f / 2^24+1 位型 + Guid memcmp）--------
    {
        ecs::Entity bitEnt = world.Create(); // 独立实体（避免对既有实体重复挂组件）
        scene::TransformPayload tBit = MakeXf(0.0f, 0.0f, 0.0f);
        tBit.position.x = -0.0f;
        tBit.position.z = 16777217.0f; // 2^24+1：f32 精确可表示位型
        AddXf(world, bitEnt, tBit);
        AddGuid(world, bitEnt, g1);

        const std::vector<u8> bin = SaveBinary(bitEnt);
        const u32 rootsBefore = RootCount(world);
        const core::Result<core::u32> r = LoadBinary(world, bin);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 1); // 裸实体子树 = 自身（无层级链）
        Flush(world);
        REQUIRE(RootCount(world) == rootsBefore + 1);

        const ecs::Entity nb = LastRoot(world);
        const scene::TransformPayload* bx = XformOf(world, nb);
        REQUIRE(bx != nullptr);
        REQUIRE(SameXfBits(*bx, tBit)); // 位精确（memcmp 全 48B）
        const TestGuidPayload* bg = GuidOf(world, nb);
        REQUIRE(bg != nullptr);
        REQUIRE(SameGuidBits(*bg, g1)); // Guid POD 位精确（二进制路径）
        REQUIRE(world.Has<scene::HierarchyPayload>(nb)); // 结构面经冻结布局重建
        REQUIRE(HierarchyOf(world, nb).depth == 0);
    }

    // ---- rootScope 非根实体：子树限定（c1 → c1/c2 两实体）----------------------
    {
        const std::string text = SaveText(c1);
        const u32 rootsBefore = RootCount(world);
        const core::Result<core::u32> r = LoadText(world, text);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 2);
        Flush(world);
        REQUIRE(RootCount(world) == rootsBefore + 1);
        const ecs::Entity nc1 = LastRoot(world);
        REQUIRE(HierarchyOf(world, nc1).parent == ecs::Entity::Null()); // 子树根
        const ecs::Entity nc2 = HierarchyOf(world, nc1).firstChild;
        REQUIRE(world.IsAlive(nc2));
        REQUIRE(HierarchyOf(world, nc2).parent == nc1);
    }

    // ---- 失败面：悬垂/Null rootScope → InvalidParam；Writer 形态与档位不一致 ----
    {
        ecs::Entity dead = world.Create();
        {
            auto cmds = world.Commands();
            cmds.Destroy(dead);
            Flush(world);
        }
        scene::TextWriter tw1(core::MemTag::Serialization, 0);
        REQUIRE(scene::SerializeLevel(dead, tw1, scene::FormatKind::TextDebug).error ==
                scene::kErrorSceneInvalidParam);
        scene::TextWriter tw2(core::MemTag::Serialization, 0);
        REQUIRE(scene::SerializeLevel(ecs::Entity::Null(), tw2, scene::FormatKind::TextDebug)
                    .error == scene::kErrorSceneInvalidParam);
        scene::TextWriter tw3(core::MemTag::Serialization, 0);
        REQUIRE(scene::SerializeLevel(root, tw3, scene::FormatKind::BinaryRuntime).error ==
                scene::kErrorSceneInvalidParam); // 文本端 × BinaryRuntime
        core::BinaryWriter bw(core::MemTag::Serialization, 0);
        REQUIRE(scene::SerializeLevel(root, bw, scene::FormatKind::TextDebug).error ==
                scene::kErrorSceneInvalidParam); // 二进制端 × TextDebug
    }
}

// =============================================================================
// scene_lv.t03 —— 版本头边界：版本相等零迁移直通（CI 链闭合）/ 文件版本新 /
//                 schemaId 非法 / 损坏（截断 + 位翻转）失败且世界不变
// §8：边界「版本号相等（零迁移直通）」+ 异常「损坏 Level（位翻转）」+ CI 联动
// =============================================================================
TEST_CASE("scene_lv.t03 版本头校验边界与损坏输入") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    ecs::Entity root = world.Create();
    const scene::TransformPayload tA = MakeXf(1.0f, 1.0f, 1.0f);
    AddXf(world, root, tA);

    const std::vector<u8> valid = SaveBinary(root);
    const u32 roots0 = RootCount(world);
    const core::u64 entities0 = world.QueryStats().entityCount;

    // ---- 版本相等（=1）：零迁移直通；此刻注册表无迁移器 = 当前版本图闭合（CI）--
    {
        const core::Result<core::u32> r = LoadBinary(world, valid);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 1);
        Flush(world);
        REQUIRE(RootCount(world) == roots0 + 1);
        const scene::TransformPayload* x = XformOf(world, LastRoot(world));
        REQUIRE(x != nullptr);
        REQUIRE(SameXfBits(*x, tA));
    }

    // ---- 文件版本新于运行时（v2 > 1）→ VersionMismatch（0x0005_0003 复用）------
    {
        const std::vector<u8> v2 = MakeBinaryRecord(0x0003, 2, tA, tA, "entity", false);
        REQUIRE(LoadBinary(world, v2).error == scene::kErrorSceneVersionMismatch);
    }

    // ---- schemaId 非 Scene 段 → InvalidParam -----------------------------------
    {
        const std::vector<u8> bad = MakeBinaryRecord(0x0002, 1, tA, tA, "entity", false);
        REQUIRE(LoadBinary(world, bad).error == scene::kErrorSceneInvalidParam);
    }

    // ---- 损坏 A：截断 → 显式失败（不产出半截实体集）----------------------------
    {
        REQUIRE(valid.size() > 48);
        const std::vector<u8> cut(valid.begin(), valid.end() - 32);
        REQUIRE(LoadBinary(world, cut).IsErr());
    }

    // ---- 损坏 B：位翻转（版本头后结构区翻转）→ 显式失败 ------------------------
    {
        std::vector<u8> flipped = valid;
        for (std::size_t i = 4; i < flipped.size() && i < 36; ++i) {
            flipped[i] = static_cast<u8>(flipped[i] ^ 0xFFu);
        }
        REQUIRE(LoadBinary(world, flipped).IsErr());
    }

    // ---- 全部失败路径后世界不变（无结构变更落盘）--------------------------------
    REQUIRE(RootCount(world) == roots0 + 1);
    REQUIRE(world.QueryStats().entityCount == entities0 + 1);
}

// =============================================================================
// scene_lv.t04 —— 迁移器注册表语义 + 链缺失 MigratorMissing + v0→v1 链执行/
//                 整链幂等 + 失败注入失败码透传
// §8：正常①（可达子集）+ 边界「重复注册拒绝」+ 异常「链缺失/失败注入」
// =============================================================================
namespace {
core::u32 g_migrateCalls = 0;
std::vector<u8> firstRootBytes;   // t04 首载产物比对基准（整链幂等）
std::vector<u8> firstChildBytes;

// v0→v1 迁移器：实体节点名 "ent" → "entity"（arena 重建子树后重赋 ir.root——
// 解码产物 build_arena=null 只读，原地构建面不可用，见文件头登记-2）；
// 数据块前缀 "FAIL" = 结构非法失败注入点（失败码经 Result 透传）。
scene::TreeNode* RebuildEntityV0(const scene::TreeNode& src, scene::TreeNode* dstParent,
                                 core::FrameArena& arena, bool* fail) {
    scene::TreeNode* node = dstParent->AddChild(arena, "entity");
    if (node == nullptr) {
        return nullptr;
    }
    for (const scene::TreeNode* child : src.children) {
        const std::string_view n = child->Name();
        if (n == "ent") {
            if (RebuildEntityV0(*child, node, arena, fail) == nullptr) {
                return nullptr;
            }
        } else if (n == "component") {
            core::u64 id = 0;
            if (!child->FindU64("id", &id)) {
                *fail = true;
                return nullptr;
            }
            core::u64 blockSize = 0;
            const void* block = child->FindBlock("data", &blockSize);
            scene::TreeNode* comp = node->AddChild(arena, "component");
            if (comp == nullptr || !comp->SetU64("id", id)) {
                return nullptr;
            }
            if (block != nullptr) {
                if (blockSize >= 4 && std::memcmp(block, "FAIL", 4) == 0) {
                    *fail = true; // 失败注入标记（结构非法）
                    return nullptr;
                }
                if (!comp->SetBlock("data", block, blockSize)) {
                    return nullptr;
                }
            }
        }
        // v0 其余未知节点：迁移语义自定（透传丢弃不影响本链用例断言）
    }
    return node;
}

core::Result<void> MigrateV0ToV1(scene::NodeTree& ir, core::FrameArena& arena) {
    ++g_migrateCalls;
    const scene::TreeNode* oldRoot = ir.root;
    if (oldRoot == nullptr) {
        return core::MakeOk();
    }
    bool fail = false;
    scene::TreeNode* newRoot = scene::TreeNode::Create(arena, "root");
    if (newRoot == nullptr) {
        return core::MakeErr<void>(ecs::kErrorOutOfMemory, "迁移器重建 OOM");
    }
    for (const scene::TreeNode* child : oldRoot->children) {
        if (child->Name() == "ent") {
            if (RebuildEntityV0(*child, newRoot, arena, &fail) == nullptr) {
                break;
            }
        }
    }
    if (fail) {
        return core::MakeErr<void>(scene::kErrorSceneInvalidParam,
                                   "注入失败：v0 结构非法（FAIL 标记）");
    }
    ir.root = newRoot; // 重赋根视图（NodeTree 字段可写）
    return core::MakeOk();
}
} // namespace

TEST_CASE("scene_lv.t04 迁移器注册表与链执行") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const scene::TransformPayload t1 = MakeXf(10.0f, 0.0f, 0.0f);
    const scene::TransformPayload t2 = MakeXf(0.0f, 20.0f, 0.0f);
    const std::vector<u8> v0 = MakeBinaryRecord(0x0003, 0, t1, t2, "ent", false);

    // ---- 注册面拒绝语义（fn 空/schemaId 非段/非相邻级）--------------------------
    REQUIRE(scene::RegisterMigrator(scene::kSceneSchemaId, 0, 1, nullptr).error ==
            scene::kErrorSceneInvalidParam);
    REQUIRE(scene::RegisterMigrator(0x0002, 0, 1, &MigrateV0ToV1).error ==
            scene::kErrorSceneInvalidParam);
    REQUIRE(scene::RegisterMigrator(scene::kSceneSchemaId, 1, 1, &MigrateV0ToV1).error ==
            scene::kErrorSceneInvalidParam); // fromVer >= toVer
    REQUIRE(scene::RegisterMigrator(scene::kSceneSchemaId, 1, 3, &MigrateV0ToV1).error ==
            scene::kErrorSceneInvalidParam); // 跳级（注册面同约束——无断链可能）
    REQUIRE(scene::RegisterMigrator(scene::kSceneSchemaId, 2, 1, &MigrateV0ToV1).error ==
            scene::kErrorSceneInvalidParam); // 倒序

    // ---- 链缺失（注册前）：v0 记录 → MigratorMissing（不静默降级）---------------
    {
        const u32 roots0 = RootCount(world);
        const core::u64 entities0 = world.QueryStats().entityCount;
        REQUIRE(LoadBinary(world, v0).error == scene::kErrorSceneMigratorMissing);
        REQUIRE(RootCount(world) == roots0); // 失败零结构变更
        REQUIRE(world.QueryStats().entityCount == entities0);
    }

    // ---- 注册成功 + 重复注册同 (schemaId,fromVer,toVer) → 拒绝 ------------------
    REQUIRE(scene::RegisterMigrator(scene::kSceneSchemaId, 0, 1, &MigrateV0ToV1).IsOk());
    REQUIRE(scene::RegisterMigrator(scene::kSceneSchemaId, 0, 1, &MigrateV0ToV1).error ==
            scene::kErrorSceneInvalidParam);

    // ---- 链执行：v0 → v1（逐级不跳步·可达单级），实体数/值/层级 -----------------
    {
        const u32 calls0 = g_migrateCalls;
        const u32 roots0 = RootCount(world);
        const core::Result<core::u32> r = LoadBinary(world, v0);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 2);
        Flush(world);
        REQUIRE(g_migrateCalls - calls0 == 1); // 整链恰好执行一次（不二次迁移）
        REQUIRE(RootCount(world) == roots0 + 1);

        const ecs::Entity nr = LastRoot(world);
        const scene::TransformPayload* x1 = XformOf(world, nr);
        REQUIRE(x1 != nullptr);
        REQUIRE(SameXfBits(*x1, t1)); // 迁移器搬运组件块原样
        const ecs::Entity nc = HierarchyOf(world, nr).firstChild;
        REQUIRE(world.IsAlive(nc));
        REQUIRE(HierarchyOf(world, nc).parent == nr);
        REQUIRE(HierarchyOf(world, nc).depth == 1);
        const scene::TransformPayload* x2 = XformOf(world, nc);
        REQUIRE(x2 != nullptr);
        REQUIRE(SameXfBits(*x2, t2));
        // 记录首载产物（幂等比对基准）
        firstRootBytes.assign(reinterpret_cast<const u8*>(x1),
                              reinterpret_cast<const u8*>(x1) + sizeof(*x1));
        firstChildBytes.assign(reinterpret_cast<const u8*>(x2),
                               reinterpret_cast<const u8*>(x2) + sizeof(*x2));
    }

    // ---- 整链幂等：重复加载同 Record → 各载一次迁移、产物全等 -------------------
    {
        const u32 calls0 = g_migrateCalls;
        const core::Result<core::u32> r = LoadBinary(world, v0);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 2);
        Flush(world);
        REQUIRE(g_migrateCalls - calls0 == 1);

        const ecs::Entity nr = LastRoot(world);
        const scene::TransformPayload* x1 = XformOf(world, nr);
        const ecs::Entity nc = HierarchyOf(world, nr).firstChild;
        const scene::TransformPayload* x2 = XformOf(world, nc);
        REQUIRE(x1 != nullptr);
        REQUIRE(x2 != nullptr);
        REQUIRE(std::memcmp(x1, firstRootBytes.data(), sizeof(*x1)) == 0);
        REQUIRE(std::memcmp(x2, firstChildBytes.data(), sizeof(*x2)) == 0);
    }

    // ---- 链完整执行失败注入（结构非法）→ 失败码透传 + 世界不变 ------------------
    {
        const std::vector<u8> v0bad = MakeBinaryRecord(0x0003, 0, t1, t2, "ent", true);
        const u32 calls0 = g_migrateCalls;
        const u32 roots0 = RootCount(world);
        const core::u64 entities0 = world.QueryStats().entityCount;
        REQUIRE(LoadBinary(world, v0bad).error == scene::kErrorSceneInvalidParam);
        REQUIRE(g_migrateCalls - calls0 == 1); // 迁移器确实执行后显式失败
        REQUIRE(RootCount(world) == roots0);   // 失败零结构变更
        REQUIRE(world.QueryStats().entityCount == entities0);
    }
}

// =============================================================================
// scene_lv.t05 —— SnapshotWorld/RestoreWorld：声明式集合 + 非序列化组件不还原 +
//                 空集边界 + 失败面（版本/schemaId/损坏）+ OOM 注入事务回滚（P1-5）
// §8：边界「空集」+ 异常「Restore OOM 回滚 / 快照还原全等 / 非序列化组件不还原」
// =============================================================================
TEST_CASE("scene_lv.t05 Snapshot Restore 原子性与声明式集合") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const scene::TransformPayload tA = MakeXf(1.0f, 2.0f, 3.0f);
    const scene::TransformPayload tB = MakeXf(4.0f, 5.0f, 6.0f);
    const TestGuidPayload g1{scene::Guid{0x0102030405060708ull, 0x090A0B0C0D0E0F10ull}, 7u};

    ecs::Entity oldRoot = world.Create();
    ecs::Entity oldChild = world.Create();
    AddXf(world, oldRoot, tA);
    AddGuid(world, oldRoot, g1);
    AddStam(world, oldRoot, 100u);
    AddXf(world, oldChild, tB);
    AddStam(world, oldChild, 200u);
    SetParentOk(world, oldChild, oldRoot);
    // 挂根走 S-1 合法「从有父脱离」通道：SetParent(null) 对无父实体为幂等无操作
    //（hierarchy.cpp:233 冻结语义；先例 test_scene_hierarchy.cpp 无裸实体首次挂根
    // 用法）——先入临时锚层级，再脱离重挂根。
    ecs::Entity tmpAnchor = world.Create();
    SetParentOk(world, oldRoot, tmpAnchor);           // oldRoot 入层级（临时锚下）
    SetParentOk(world, oldRoot, ecs::Entity::Null()); // 从有父脱离 → 挂根（RootSet 登记）
    { // 临时锚清理：结构变更唯一合法通道 = CommandBuffer（ECS-R04）
        auto cmds = world.Commands();
        cmds.Destroy(tmpAnchor);
        Flush(world);
    }

    // ---- 声明式集合快照（{Transform, GuidPayload}；Stamina 集合外）--------------
    {
        const ecs::ComponentId set[] = {ecs::ComponentTraits<scene::TransformPayload>::kId,
                                        ecs::ComponentTraits<TestGuidPayload>::kId};
        core::BinaryWriter w(core::MemTag::Serialization, 0);
        REQUIRE(scene::SnapshotWorld(std::span<const ecs::ComponentId>{set, 2}, w).IsOk());
        core::BinaryBuffer buf = w.TakeBuffer();
        REQUIRE(buf.size > 0);
        const std::vector<u8> snap(buf.data, buf.data + buf.size);
        const core::u64 entities0 = world.QueryStats().entityCount;
        const u32 roots0 = RootCount(world);

        REQUIRE(RestoreFromBytes(snap).IsOk()); // 内部单 CommandBuffer flush
        world.EndFrame(); // ECS-10 帧末快照刷新（RestoreWorld 内部 flush 不触发帧末）

        // 快照还原对比全等：新实体集逐字段/逐位与快照源一致
        REQUIRE(RootCount(world) == roots0 + 1); // 增量重建：追加 1 快照根
        REQUIRE(world.QueryStats().entityCount == entities0 + 2); // root + child
        const ecs::Entity nr = LastRoot(world);
        REQUIRE(world.IsAlive(nr));
        const scene::TransformPayload* nx = XformOf(world, nr);
        REQUIRE(nx != nullptr);
        REQUIRE(SameXfBits(*nx, tA));
        const TestGuidPayload* ng = GuidOf(world, nr);
        REQUIRE(ng != nullptr);
        REQUIRE(SameGuidBits(*ng, g1));
        REQUIRE(!world.Has<TestStamina>(nr)); // 集合外组件不进快照、不还原
        const ecs::Entity nc = HierarchyOf(world, nr).firstChild;
        REQUIRE(world.IsAlive(nc));
        const scene::TransformPayload* nxb = XformOf(world, nc);
        REQUIRE(nxb != nullptr);
        REQUIRE(SameXfBits(*nxb, tB));
        REQUIRE(!world.Has<TestStamina>(nc));
        // 增量重建不触碰既有实体：播放期实体与组件值原样保留
        REQUIRE(world.IsAlive(oldRoot));
        REQUIRE(SameXfBits(*XformOf(world, oldRoot), tA));
        REQUIRE(SameXfBits(*XformOf(world, oldChild), tB));
    }

    // ---- 空集边界：全跳过（产物仅结构面，无值组件）+ 全量告警清单 ----------------
    {
        core::BinaryWriter w(core::MemTag::Serialization, 0);
        REQUIRE(scene::SnapshotWorld(std::span<const ecs::ComponentId>{}, w).IsOk());
        core::BinaryBuffer buf = w.TakeBuffer();
        REQUIRE(buf.size > 0);
        const std::vector<u8> snap(buf.data, buf.data + buf.size);
        const u32 roots0 = RootCount(world);

        REQUIRE(RestoreFromBytes(snap).IsOk());
        world.EndFrame(); // ECS-10 帧末快照刷新（同上）
        REQUIRE(RootCount(world) > roots0); // 实体节点仍重建（仅结构）
        const ecs::Entity nr = LastRoot(world);
        REQUIRE(world.IsAlive(nr));
        REQUIRE(world.Has<scene::HierarchyPayload>(nr)); // 结构面重建
        REQUIRE(!world.Has<scene::TransformPayload>(nr)); // 空集 = 全跳过
        REQUIRE(!world.Has<TestGuidPayload>(nr));
        REQUIRE(!world.Has<TestStamina>(nr));
        REQUIRE(HierarchyOf(world, nr).depth == 0);
    }

    // ---- 失败面：快照版本/schemaId/损坏 → 显式失败且世界不变 --------------------
    {
        const u32 roots0 = RootCount(world);
        const core::u64 entities0 = world.QueryStats().entityCount;
        // 版本 0 ≠ 运行时 1（非持久化产物禁跨版本——零迁移直通口径不执行迁移链）
        {
            const std::vector<u8> v0 = MakeBinaryRecord(0x0003, 0, tA, tB, "entity", false);
            REQUIRE(RestoreFromBytes(v0).error == scene::kErrorSceneVersionMismatch);
        }
        // schemaId 非 Scene 段
        {
            const std::vector<u8> bad = MakeBinaryRecord(0x0002, 1, tA, tB, "entity", false);
            REQUIRE(RestoreFromBytes(bad).error == scene::kErrorSceneInvalidParam);
        }
        // 损坏快照（截断）
        {
            const std::vector<u8> snap = SaveBinary(oldRoot);
            REQUIRE(snap.size() > 48);
            const std::vector<u8> cut(snap.begin(), snap.end() - 32);
            REQUIRE(RestoreFromBytes(cut).IsErr());
        }
        REQUIRE(RootCount(world) == roots0); // 全部失败路径零结构变更
        REQUIRE(world.QueryStats().entityCount == entities0);
    }

    // ---- OOM 注入（RootSet 容量预检，flush 前失败）→ 播放前状态保持 + 可重试 ----
    {
        const u32 roots0 = RootCount(world);
        const core::u64 entities0 = world.QueryStats().entityCount;
        const std::vector<u8> wide = MakeWideRecord(scene::kRootSetCapacity + 64);
        REQUIRE(RestoreFromBytes(wide).error == ecs::kErrorOutOfMemory);
        REQUIRE(RootCount(world) == roots0); // 事务回滚口径：flush 前零命令入队
        REQUIRE(world.QueryStats().entityCount == entities0);
        REQUIRE(RestoreFromBytes(wide).error == ecs::kErrorOutOfMemory); // 快照可重试
        REQUIRE(RootCount(world) == roots0);
    }
}

// =============================================================================
// scene_lv.t06 —— 并发：[IO] 纯编解码隔离 + Restore/装载期间 QueryStats/根集读
// §8：并发行「loader 钩子 [IO] 与 [Game] World 隔离口径」「Restore 期间
//     QuerySceneStats（S-6）读一致性」
// 线程纪律：worker 仅触 [Any] 只读面与纯 codec（零 World 结构接触）；[Game] 写面
//     全部留主线程；Catch2 断言非线程安全 → worker 只记 atomic 标志，join 后断言。
// 时间纪律：worker steady_clock 截止（5s）+ stop 标志；join 有界。
// =============================================================================
TEST_CASE("scene_lv.t06 并发 IO 隔离与读一致性") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    ecs::Entity root = world.Create();
    ecs::Entity c = world.Create();
    AddXf(world, root, MakeXf(1.0f, 2.0f, 3.0f));
    AddXf(world, c, MakeXf(4.0f, 5.0f, 6.0f));
    SetParentOk(world, c, root);
    const std::string textRecord = SaveText(root);

    std::atomic<bool> stop{false};
    std::atomic<bool> bad{false};
    std::atomic<u32> ioIters{0};
    std::atomic<u32> statIters{0};

    // worker A：[IO] 口径——纯编解码自持 arena（零 World 接触，THR-R04 隔离）
    auto ioWorker = [&]() {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!stop.load(std::memory_order_relaxed)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                break; // 截止时间退出（无无限等待）
            }
            core::FrameArena arena;
            if (!arena.Init(core::u64{1} << 20)) {
                bad.store(true, std::memory_order_relaxed);
                break;
            }
            scene::TextReader reader(textRecord);
            const core::Result<scene::NodeTree> decoded = scene::DecodeText(reader, arena);
            if (decoded.IsErr() || decoded.value.root == nullptr) {
                bad.store(true, std::memory_order_relaxed);
                arena.Shutdown();
                break;
            }
            core::BinaryWriter w(core::MemTag::Serialization, 0);
            if (scene::EncodeBinary(decoded.value, w).IsErr()) {
                bad.store(true, std::memory_order_relaxed);
                arena.Shutdown();
                break;
            }
            arena.Shutdown(); // 钩子产物瞬态 arena 用完即弃（MEM-R02）
            ioIters.fetch_add(1, std::memory_order_relaxed);
        }
    };

    // worker B：Restore/装载期间 QueryStats（S-6）+ 根集 span 只读一致性
    auto statWorker = [&]() {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!stop.load(std::memory_order_relaxed)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                break;
            }
            const ecs::EcsStats st = world.QueryStats(); // [Any] 只读聚合
            if (st.entityCount > 1000000ull) {
                bad.store(true, std::memory_order_relaxed);
            }
            const ecs::Span<const ecs::Entity> span = scene::GetRootEntities(); // [Any]
            if (span.count > scene::kRootSetCapacity) {
                bad.store(true, std::memory_order_relaxed);
            }
            statIters.fetch_add(1, std::memory_order_relaxed);
        }
    };

    std::thread thA(ioWorker);
    std::thread thB(statWorker);

    // 主线程：[Game] 装载循环（实体写入仅经 CommandBuffer，ECS-R04）
    const u32 roots0 = RootCount(world);
    for (int i = 0; i < 30; ++i) {
        const core::Result<core::u32> r = LoadText(world, textRecord);
        if (r.IsErr() || r.value != 2) {
            bad.store(true, std::memory_order_relaxed);
            break;
        }
        Flush(world);
    }
    REQUIRE(RootCount(world) == roots0 + 30);

    stop.store(true, std::memory_order_relaxed);
    thA.join(); // worker 受自身 5s 截止约束，join 有界
    thB.join();

    // join 后主线程断言（并发期只记录，不落 Catch2 断言）
    REQUIRE(!bad.load());
    REQUIRE(ioIters.load() > 0);
    REQUIRE(statIters.load() > 0);

    // join 后最终一致性：末轮装载产物结构完整
    const ecs::Entity nr = LastRoot(world);
    const ecs::Entity nc = HierarchyOf(world, nr).firstChild;
    REQUIRE(world.IsAlive(nr));
    REQUIRE(world.IsAlive(nc));
    REQUIRE(HierarchyOf(world, nc).parent == nr);
}

// =============================================================================
// scene_lv.t07 —— [stress]：千级实体树往返 + 重复加载幂等循环
// §8：压力分档（v1.10）——规模 = STRESS_SCALE（调试档千级 / -DSTRESS_FULL 全量档）
// =============================================================================
TEST_CASE("scene_lv.t07 stress 千级树往返与重复加载幂等", "[stress]") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    // ---- 块 A：root + STRESS_SCALE 子实体树（SetParent 正规路径）→ 往返 ----------
    {
        const u32 n = STRESS_SCALE;
        ecs::Entity root = world.Create();
        AddXf(world, root, MakeXf(0.0f, 0.0f, 0.0f));
        std::vector<ecs::Entity> nodes;
        nodes.reserve(n);
        for (u32 i = 0; i < n; ++i) {
            ecs::Entity e = world.Create();
            AddXf(world, e, MakeXf(static_cast<float>(i), 1.0f, 2.0f));
            nodes.push_back(e);
        }
        for (u32 i = 0; i < n; ++i) {
            SetParentOk(world, nodes[i], root);
        }
        REQUIRE(HierarchyOf(world, nodes[n / 2]).depth == 1);

        const std::vector<u8> bin = SaveBinary(root);
        const core::Result<core::u32> r = LoadBinary(world, bin);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == n + 1);
        Flush(world);
        const ecs::Entity nr = LastRoot(world);
        const ecs::Entity nsample = HierarchyOf(world, nr).firstChild; // 首子 = nodes[0]
        const scene::TransformPayload* xs = XformOf(world, nsample);
        REQUIRE(xs != nullptr);
        REQUIRE(xs->position.x == 0.0f);
        REQUIRE(HierarchyOf(world, nsample).depth == 1);

        // 清理：销毁重建实体 + 死根压实（保持后续用例容量余量）
        {
            auto cmds = world.Commands();
            cmds.Destroy(root);
            for (const ecs::Entity e : nodes) {
                cmds.Destroy(e);
            }
            Flush(world);
        }
        CompactDeadRoots(world);
    }

    // ---- 块 B：重复加载幂等循环（每次装载 + 校验 + 销毁回收，根集守恒）-----------
    {
        const scene::TransformPayload t1 = MakeXf(11.0f, 22.0f, 33.0f);
        const scene::TransformPayload t2 = MakeXf(44.0f, 55.0f, 66.0f);
        const std::vector<u8> rec = MakeBinaryRecord(0x0003, 1, t1, t2, "entity", false);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        bool timedOut = false;
        for (u32 i = 0; i < STRESS_SCALE; ++i) {
            if (std::chrono::steady_clock::now() >= deadline) {
                timedOut = true; // 截止时间纪律：超时置失败标志后退出
                break;
            }
            const core::Result<core::u32> r = LoadBinary(world, rec);
            if (r.IsErr() || r.value != 2) {
                REQUIRE(r.IsOk());
                REQUIRE(r.value == 2);
            }
            Flush(world);
            const ecs::Entity nr = LastRoot(world);
            const scene::TransformPayload* x1 = XformOf(world, nr);
            const ecs::Entity nc = HierarchyOf(world, nr).firstChild;
            const scene::TransformPayload* x2 = XformOf(world, nc);
            if (x1 == nullptr || x2 == nullptr || !SameXfBits(*x1, t1) ||
                !SameXfBits(*x2, t2)) {
                FAIL("重复加载幂等被破坏：恢复产物与快照源位不等");
            }
            // 回收本轮实体 + 死根压实（根集容量守恒，重复加载不耗尽 1024 容量）
            auto cmds = world.Commands();
            cmds.Destroy(nr);
            cmds.Destroy(nc);
            Flush(world);
            CompactDeadRoots(world);
        }
        REQUIRE(!timedOut);
    }
}

// =============================================================================
// scene_lv.t08 —— DispatchLevelIr 直测：共享分发器结构校验（S-5b-ARB-4）
// §8：异常「未注册组件跳过 + Warn」+ 两遍式「不产出半截实体集」+ 边界「空树」
// =============================================================================
TEST_CASE("scene_lv.t08 DispatchLevelIr 结构校验") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);
    const ecs::ComponentId tid = ecs::ComponentTraits<scene::TransformPayload>::kId;
    const ecs::ComponentId hid = ecs::ComponentTraits<scene::HierarchyPayload>::kId;

    // ---- 空 IR / 缺 arena / schemaId 非 Scene → InvalidParam --------------------
    {
        const scene::LevelIR empty{};
        auto cmds = world.Commands();
        REQUIRE(scene::DispatchLevelIr(empty, cmds).error == scene::kErrorSceneInvalidParam);
    }
    {
        ScopedArena sa;
        scene::TreeNode* root = scene::TreeNode::Create(sa.arena, "root");
        REQUIRE(root != nullptr);
        scene::NodeTree view{root, &sa.arena};
        auto cmds = world.Commands();
        // tree 非空但 arena 为空 → InvalidParam
        scene::LevelIR noArena{core::VersionedHeader{scene::kSceneSchemaId, 1}, &view, nullptr};
        REQUIRE(scene::DispatchLevelIr(noArena, cmds).error == scene::kErrorSceneInvalidParam);
        // schemaId 非 Scene 格式（IR 头直检）
        scene::LevelIR badSchema{core::VersionedHeader{0x0002, 1}, &view, &sa.arena};
        REQUIRE(scene::DispatchLevelIr(badSchema, cmds).error ==
                scene::kErrorSceneInvalidParam);
    }

    // 基准树构建器（局部 lambda）
    auto makeTree = [&](core::FrameArena& arena, std::initializer_list<core::u64> ids,
                        std::initializer_list<core::u64> sizes) -> scene::TreeNode* {
        scene::TreeNode* root = scene::TreeNode::Create(arena, "root");
        if (root == nullptr) {
            return nullptr;
        }
        scene::TreeNode* e = root->AddChild(arena, "entity");
        if (e == nullptr) {
            return nullptr;
        }
        auto itS = sizes.begin();
        for (const core::u64 id : ids) {
            const core::u64 sz = (itS != sizes.end()) ? *itS : 0;
            static u8 scratch[128] = {};
            if (AddComponentNode(e, arena, id, scratch, sz) == nullptr) {
                return nullptr;
            }
            if (itS != sizes.end()) {
                ++itS;
            }
        }
        return root;
    };

    // ---- 正常分发：占位实体 + 组件 + 层级/根集重建（两遍式）----------------------
    {
        ScopedArena sa;
        scene::TreeNode* root = makeTree(sa.arena, {core::u64{tid}}, {core::u64{sizeof(scene::TransformPayload)}});
        REQUIRE(root != nullptr);
        scene::LevelIR ir{core::VersionedHeader{scene::kSceneSchemaId, 1}, nullptr, &sa.arena};
        // NodeTree 视图须持稳 arena——构造于栈上独立结构
        scene::NodeTree view{root, &sa.arena};
        ir.tree = &view;
        const u32 roots0 = RootCount(world);
        auto cmds = world.Commands();
        const core::Result<core::u32> r = scene::DispatchLevelIr(ir, cmds);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 1);
        Flush(world);
        REQUIRE(RootCount(world) == roots0 + 1);
        const ecs::Entity nr = LastRoot(world);
        REQUIRE(world.IsAlive(nr));
        REQUIRE(world.Has<scene::TransformPayload>(nr));
        REQUIRE(HierarchyOf(world, nr).depth == 0);
    }

    // ---- 组件 id 非法（>0xFFFF）→ InvalidParam ----------------------------------
    {
        ScopedArena sa;
        scene::TreeNode* root = makeTree(sa.arena, {core::u64{0x10000}}, {core::u64{8}});
        REQUIRE(root != nullptr);
        scene::NodeTree view{root, &sa.arena};
        scene::LevelIR ir{core::VersionedHeader{scene::kSceneSchemaId, 1}, &view, &sa.arena};
        const u32 roots0 = RootCount(world);
        auto cmds = world.Commands();
        REQUIRE(scene::DispatchLevelIr(ir, cmds).error == scene::kErrorSceneInvalidParam);
        Flush(world); // Pass1 失败零命令入队——不产出半截实体集
        REQUIRE(RootCount(world) == roots0);
    }

    // ---- 结构组件禁入文件（Hierarchy 入文）→ InvalidParam ------------------------
    {
        ScopedArena sa;
        scene::TreeNode* root = makeTree(sa.arena, {core::u64{hid}}, {core::u64{28}});
        REQUIRE(root != nullptr);
        scene::NodeTree view{root, &sa.arena};
        scene::LevelIR ir{core::VersionedHeader{scene::kSceneSchemaId, 1}, &view, &sa.arena};
        auto cmds = world.Commands();
        REQUIRE(scene::DispatchLevelIr(ir, cmds).error == scene::kErrorSceneInvalidParam);
    }

    // ---- 块长不匹配（Transform 47B ≠ 48B）→ InvalidParam ------------------------
    {
        ScopedArena sa;
        scene::TreeNode* root = makeTree(sa.arena, {core::u64{tid}}, {core::u64{47}});
        REQUIRE(root != nullptr);
        scene::NodeTree view{root, &sa.arena};
        scene::LevelIR ir{core::VersionedHeader{scene::kSceneSchemaId, 1}, &view, &sa.arena};
        auto cmds = world.Commands();
        REQUIRE(scene::DispatchLevelIr(ir, cmds).error == scene::kErrorSceneInvalidParam);
    }

    // ---- 未注册组件：跳过 + Warn（不失败），实体仍创建 ---------------------------
    {
        ScopedArena sa;
        scene::TreeNode* root = makeTree(sa.arena, {core::u64{0x7AAA}}, {core::u64{8}});
        REQUIRE(root != nullptr);
        scene::NodeTree view{root, &sa.arena};
        scene::LevelIR ir{core::VersionedHeader{scene::kSceneSchemaId, 1}, &view, &sa.arena};
        const u32 roots0 = RootCount(world);
        auto cmds = world.Commands();
        const core::Result<core::u32> r = scene::DispatchLevelIr(ir, cmds);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 1);
        Flush(world);
        REQUIRE(RootCount(world) == roots0 + 1);
        const ecs::Entity nr = LastRoot(world);
        REQUIRE(world.IsAlive(nr));
        REQUIRE(!world.Has<scene::TransformPayload>(nr)); // 未注册组件跳过（丢数据显式化）
    }

    // ---- 两遍式：合法实体 + 非法实体混树 → 整体失败、零实体入队 ------------------
    {
        ScopedArena sa;
        scene::TreeNode* root = scene::TreeNode::Create(sa.arena, "root");
        REQUIRE(root != nullptr);
        scene::TreeNode* e1 = root->AddChild(sa.arena, "entity");
        scene::TreeNode* e2 = root->AddChild(sa.arena, "entity");
        REQUIRE(e1 != nullptr);
        REQUIRE(e2 != nullptr);
        static u8 scratch[48] = {};
        REQUIRE(AddComponentNode(e1, sa.arena, tid, scratch, sizeof(scratch)) != nullptr);
        REQUIRE(AddComponentNode(e2, sa.arena, core::u64{0x10000}, scratch, 8) != nullptr);
        scene::NodeTree view{root, &sa.arena};
        scene::LevelIR ir{core::VersionedHeader{scene::kSceneSchemaId, 1}, &view, &sa.arena};
        const u32 roots0 = RootCount(world);
        const core::u64 entities0 = world.QueryStats().entityCount;
        auto cmds = world.Commands();
        REQUIRE(scene::DispatchLevelIr(ir, cmds).error == scene::kErrorSceneInvalidParam);
        Flush(world);
        REQUIRE(RootCount(world) == roots0); // 校验先于任何入队（不产出半截实体集）
        REQUIRE(world.QueryStats().entityCount == entities0);
    }

    // ---- 空树（边界用例）→ Ok(0)、零结构变更 -------------------------------------
    {
        ScopedArena sa;
        scene::TreeNode* root = scene::TreeNode::Create(sa.arena, "root");
        REQUIRE(root != nullptr);
        scene::NodeTree view{root, &sa.arena};
        scene::LevelIR ir{core::VersionedHeader{scene::kSceneSchemaId, 1}, &view, &sa.arena};
        const u32 roots0 = RootCount(world);
        auto cmds = world.Commands();
        const core::Result<core::u32> r = scene::DispatchLevelIr(ir, cmds);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 0);
        Flush(world);
        REQUIRE(RootCount(world) == roots0);
    }
}

// =============================================================================
// DEBUG 断言陷阱段（独立编译口径，见文件头运行说明 #4；期望 SIGABRT/134 = 通过）
// =============================================================================
#if defined(LEVEL_OPS_TEST_ASSERT_TRAP)

TEST_CASE("trap: RegisterMigrator 跨线程调用 DEBUG KASSERT 终止") {
    scene::MigrateFn noop = +[](scene::NodeTree&, core::FrameArena&) {
        return core::MakeOk();
    };
    // 主线程首次注册：owner 线程锚定（初始化期单线程断言基线）
    REQUIRE(scene::RegisterMigrator(scene::kSceneSchemaId, 0, 1, noop).IsOk());
    // 非主线程注册：DEBUG KASSERT(owner 不匹配) → abort（join 不可达）
    // （RELEASE/ASSERT_LEVEL=0 口径 = 静默通过，本陷阱段仅 DEBUG 档运行）
    std::thread th([noop] { (void)scene::RegisterMigrator(scene::kSceneSchemaId, 1, 2, noop); });
    th.join();
}

#endif // LEVEL_OPS_TEST_ASSERT_TRAP
