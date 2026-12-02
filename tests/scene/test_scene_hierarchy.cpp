// =============================================================================
// Scene S-1 层级组织（hierarchy）· 单元测试（test_scene_hierarchy.cpp）
// 依据：docs/scene/hierarchy_detailed_design.md §8 单元测试清单（权威，逐条覆盖）
// 被测面：include/scene/scene_hierarchy.h 公共契约 + src/scene/hierarchy_internal.hpp
//       内部单元锚点（RepairDanglingHierarchy/DebugDanglingSkipCount——详设 §8
//       「自愈重挂」用例唯一驱动入口）
// harness 风格：同构 tests/ecs/test_ecs.cpp（ScopedEcs 守卫 / --order decl /
//       组件名全局唯一 / DEBUG 断言陷阱段独立编译口径 / 文件头运行说明）
//
// ============================ 运行说明（强制） ==============================
// 1. 顺序约束：ECS 单实例生命周期为进程级全局——必须 --order decl 声明序运行，
//    每用例自持 Init/Shutdown（ScopedEcs 守卫），禁跨用例隐式依赖。
//    【本叶特有口径·注册一次性】组件注册表进程级保留 + 冻结名
//    "Scene.Transform"/"Scene.Hierarchy"/"Scene.RootSet" 二次注册 = DEBUG
//    DuplicateName KASSERT 终止（component_registry.cpp:49，tests/ecs DEF-3 先例）
//    ——同进程 RegisterHierarchyComponents 只可调用一次。以 EnsureRegistered()
//    幂等守卫适配两种口径：整进程 = 仅 t01 注册，后续用例复用注册条目 +
//    SingletonAdd 惰性伪实体挂载补 RootSet；--per-case = 每用例独立进程各自注册。
//    悬垂自愈依赖注册会话内登记的查询句柄（hierarchy.cpp g_hierarchyQuery）→
//    自愈用例固定落位声明序首用例 t01 的注册会话内。
// 2. 时间限制（强制）：全部执行经 tools/run_test.sh 限时；多线程用例
//    steady_clock 截止时间有界循环 + 有界 join，无无限阻塞等待：
//      tools/run_test.sh ./test_scene_hierarchy --order decl     # 整进程 60s
//      tools/run_test.sh ./test_scene_hierarchy --per-case       # 逐用例 30s
//    任何 TIMEOUT 视为测试失败。
// 3. DEBUG 断言陷阱段（文件尾 #if defined(SCENE_TEST_ASSERT_TRAP)）：SetParent
//    非法 child（DEBUG KASSERT，hierarchy.cpp NDEBUG 包夹）与冻结名重复注册会
//    std::abort()，不能与正常用例同进程。验证：独立编译（不定义 NDEBUG）+
//    逐用例名过滤运行（退出码 134 / 信号 -6 = 通过）：
//      ./test_scene_hierarchy_asserts "trap: SetParent 非法 child 句柄 DEBUG KASSERT 终止"
//      ./test_scene_hierarchy_asserts "trap: RegisterHierarchyComponents 冻结名重复注册 DEBUG 终止"
//
// ============================ 编译命令（主会话执行） =========================
// 正常档（DEBUG，不定义 NDEBUG）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/scene/test_scene_hierarchy.cpp \
//     src/scene/hierarchy.cpp src/ecs/*.cpp src/core/*.cpp src/core/*/*.cpp \
//     -o test_scene_hierarchy
// 陷阱段（同上追加 -DSCENE_TEST_ASSERT_TRAP -o test_scene_hierarchy_asserts）
// （math 为 header-only 无源文件）
//
// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常行：SetParent 挂接/重挂（邻接链一致性）→ t02；64 层 golden → t03 块 C；
//   GetRootEntities 快照 → t04；兄弟遍历序稳定 → t02/t04（链 + 根集两面）
// 边界行：挂接至自身 → t05；根 SetParent(null) 脱离/幂等 → t05；depth=0 根断言
//   → t02/t05；span 过期失效语义 → t04
// 异常行：环检测 InvalidParam 且零状态变更 → t05；父销毁子树重挂根 → t01；
//   悬垂跳过+计数+自愈重挂 → t01（重挂侧）/t03 块 E（读侧）；容量耗尽 OOM → t05
// 并发行：GetWorldTransform vs SetParent 并发 → t06；GetRootEntities span 并发 → t06
// 合规行：注册名冻结/serializer 钩子面 → t01/t07；布局镜像 + memcpy 往返 → 文件尾
//   static_assert + t01；零 Asset/Profiler 符号扫描 = 测试内锚定可编译期部分，
//   全仓 grep 扫描由主会话闸门执行；serializer 钩子外直读扫描归 S-6（详设原文）
//
// ================== 缺陷/口径登记（比对详设契约 vs 实现） ====================
// 注记-1（口径，非缺陷，S-6 集成须知晓）：冻结名注册与 ECS 注册表进程级保留交互
//   ——同进程二次 Init 后再调 RegisterHierarchyComponents = DEBUG DuplicateName
//   终止；v1 由 S-6 Init 编排保证一次性，测试以 EnsureRegistered 幂等守卫绕行。
// 注记-2（低风险·建议返修收口）：RepairDanglingHierarchy 的 g_hierarchyQuery
//   （hierarchy.cpp:59）为进程级 static，跨 Init/Shutdown 会话不复位；二次会话内
//   调用将命中 QueryView 过期 → DEBUG ChunkCount KASSERT 终止（:362 仅判 IsValid，
//   无法识别跨会话残留）。v1 契约「初始化期注册窗口内」隐含同会话使用，测试遵守；
//   建议实现侧登记会话归属约束或复位机制。
// 注记-3（观测口径，非缺陷）：DEBUG GetRootEntities 对每个死根调用
//   DanglingSkipWarn（:318-324），计数器按调用次膨胀——本文件计数断言一律取
//   前后差值，不依赖绝对值。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <thread>
#include <vector>

#include "scene/scene_hierarchy.h"
#include "../../src/scene/hierarchy_internal.hpp"

namespace ecs = engine::ecs;
namespace scene = engine::scene;
namespace core = engine::core;
namespace math = engine::math;
using engine::core::u32;

// =============================================================================
// 冻结布局镜像（S1-DEF-1：父详设 "→pad 32B" 系笔误，契约头 28B/align4；偏移
// 0/8/16/24 = 块拷贝 MEM-R08 锚点——测试侧编译期镜像）
// =============================================================================
static_assert(sizeof(scene::HierarchyPayload) == 28, "S1-DEF-1 镜像：28B（无尾随填充）");
static_assert(alignof(scene::HierarchyPayload) == 4, "S1-DEF-1 镜像：align 4");
static_assert(offsetof(scene::HierarchyPayload, parent) == 0, "S1-DEF-1 镜像：parent@0");
static_assert(offsetof(scene::HierarchyPayload, next) == 8, "S1-DEF-1 镜像：next@8");
static_assert(offsetof(scene::HierarchyPayload, firstChild) == 16, "S1-DEF-1 镜像：firstChild@16");
static_assert(offsetof(scene::HierarchyPayload, depth) == 24, "S1-DEF-1 镜像：depth@24");
static_assert(sizeof(scene::TransformPayload) == 48, "布局镜像：TransformPayload 48B");
static_assert(alignof(scene::TransformPayload) == 16, "布局镜像：TransformPayload align16");
static_assert(scene::kErrorSceneInvalidParam == 0x0001'0002, "错误码镜像：Core 段 InvalidParam");
static_assert(ecs::kErrorOutOfMemory == 0x0001'0001, "错误码镜像：Core 段 OOM");
static_assert(scene::kRootSetCapacity == 1024, "RootSet 容量锚定 1024");

namespace {

constexpr u32 kNotFound = 0xFFFFFFFFu;

// ---- 生命周期守卫（先例 = tests/ecs ScopedEcs）--------------------------------
struct ScopedEcs {
    ScopedEcs() { REQUIRE(ecs::ECS::Init().IsOk()); }
    ~ScopedEcs() { ecs::ECS::Shutdown(); } // 幂等
    ScopedEcs(const ScopedEcs&) = delete;
    ScopedEcs& operator=(const ScopedEcs&) = delete;
};

// ---- 注册一次性幂等守卫（见文件头「注册一次性口径」）--------------------------
bool g_hierarchyRegistered = false;

void EnsureRegistered() {
    if (!g_hierarchyRegistered) {
        REQUIRE(scene::RegisterHierarchyComponents().IsOk());
        g_hierarchyRegistered = true;
    }
}

void Flush(ecs::World& world) {
    REQUIRE(world.ExecuteCommands().IsOk());
}

// RootSet 会话内补挂（SingletonAdd 惰性伪实体挂载路径，command_buffer.cpp:241）
void SeedRootSet(ecs::World& world) {
    auto cmds = world.Commands();
    cmds.SingletonAdd(scene::RootSetPayload{});
    Flush(world);
}

// ---- 组件写入 / SetParent 成功路径辅助（[Game] 守卫入口 + 同步点）--------------
scene::TransformPayload MakeXform(float x, float y, float z) {
    scene::TransformPayload t{};
    t.position = math::Vec3{x, y, z};
    t.rotation = math::Identity();
    t.scale = math::Vec3{1.0f, 1.0f, 1.0f};
    return t;
}

void AddXform(ecs::World& world, ecs::Entity e, const scene::TransformPayload& t) {
    REQUIRE(world.Add<scene::TransformPayload>(e, t) == core::kErrorOk);
}

void AddHier(ecs::World& world, ecs::Entity e, const scene::HierarchyPayload& h) {
    REQUIRE(world.Add<scene::HierarchyPayload>(e, h) == core::kErrorOk);
}

// SetParent 经具名 CommandBuffer 调用（SetParent 形参为非 const 左值引用——
// world.Commands() 返回值临时不可绑定，先例 tests/ecs/test_ecs.cpp:412 同口径）
core::ErrorCode SetParentViaCb(ecs::World& world, ecs::Entity c, ecs::Entity p) {
    auto cb = world.Commands();
    return scene::SetParent(c, p, cb);
}

void SetParentOk(ecs::World& world, ecs::Entity child, ecs::Entity parent) {
    auto cmds = world.Commands();
    REQUIRE(scene::SetParent(child, parent, cmds) == core::kErrorOk);
    Flush(world);
}

// ---- 读回辅助（缺组件 = 零值镜像；全部经 World::Get 只读公共面）----------------
scene::HierarchyPayload HierarchyOf(ecs::World& world, ecs::Entity e) {
    static const scene::HierarchyPayload kZero{};
    const scene::HierarchyPayload* h = world.Get<scene::HierarchyPayload>(e);
    return h != nullptr ? *h : kZero;
}

scene::RootSetPayload RootsCopy(ecs::World& world) {
    const scene::RootSetPayload* rs = world.GetSingletonRead<scene::RootSetPayload>();
    return rs != nullptr ? *rs : scene::RootSetPayload{};
}

u32 RootCount(ecs::World& world) {
    return RootsCopy(world).count;
}

u32 RootIndexOf(ecs::World& world, ecs::Entity e) {
    const scene::RootSetPayload rs = RootsCopy(world);
    for (u32 i = 0; i < rs.count; ++i) {
        if (rs.roots[i] == e) {
            return i;
        }
    }
    return kNotFound;
}

// ---- 逐字节/容差辅助（REQUIRE 内禁 && → 谓词收敛为单一 bool）-------------------
bool SameHierarchy(const scene::HierarchyPayload& a, const scene::HierarchyPayload& b) {
    return std::memcmp(&a, &b, sizeof(scene::HierarchyPayload)) == 0;
}

bool SameRoots(const scene::RootSetPayload& a, const scene::RootSetPayload& b) {
    return std::memcmp(&a, &b, sizeof(scene::RootSetPayload)) == 0;
}

bool SamePayloadBytes(const scene::HierarchyPayload& a, const scene::HierarchyPayload& b) {
    unsigned char ba[sizeof(scene::HierarchyPayload)];
    unsigned char bb[sizeof(scene::HierarchyPayload)];
    std::memcpy(ba, &a, sizeof(ba));
    std::memcpy(bb, &b, sizeof(bb));
    return std::memcmp(ba, bb, sizeof(ba)) == 0;
}

bool ColNear(const math::Vec4& a, const math::Vec4& b, float tol) {
    return std::fabs(a.x - b.x) <= tol && std::fabs(a.y - b.y) <= tol &&
           std::fabs(a.z - b.z) <= tol && std::fabs(a.w - b.w) <= tol;
}

bool MatNear(const math::Mat4& a, const math::Mat4& b, float tol) {
    const float* pa = &a.c0.x; // Mat4 = 4×Vec4 连续 64B（列主序）
    const float* pb = &b.c0.x;
    for (u32 i = 0; i < 16; ++i) {
        if (std::fabs(pa[i] - pb[i]) > tol) {
            return false;
        }
    }
    return true;
}

bool MatFinite(const math::Mat4& m) {
    const float* p = &m.c0.x;
    for (u32 i = 0; i < 16; ++i) {
        if (!std::isfinite(p[i])) {
            return false;
        }
    }
    return true;
}

// golden 独立折叠（world = L_root × … × L_leaf，列主序乘序同 math::Mul 约定；
// 与被测实现的链上溯路径解耦，仅共享 math 公共函数）
math::Mat4 FoldWorld(const std::vector<scene::TransformPayload>& topDown) {
    math::Mat4 acc = math::Mat4::Identity();
    for (const scene::TransformPayload& t : topDown) {
        acc = math::Mul(acc, math::Transform(t.position, t.rotation, t.scale));
    }
    return acc;
}

std::vector<scene::TransformPayload> RepeatXform(u32 n, float x, float y, float z) {
    return std::vector<scene::TransformPayload>(n, MakeXform(x, y, z));
}

} // namespace

// =============================================================================
// scene.t01 —— 注册会话：冻结名 / 布局镜像 / 块拷贝往返 / 悬垂自愈重挂
// §8：异常行「父销毁子树重挂根」「悬垂跳过+计数+自愈重挂」（重挂侧）；合规行
//     「注册名冻结 + serializer 钩子提供侧」；S1-DEF-1 块拷贝语义
// =============================================================================
TEST_CASE("scene.t01 注册冻结名与布局镜像 + 悬垂自愈重挂（注册会话内）") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();

    // ---- 注册名冻结 + serializer 钩子提供侧锚点 --------------------------------
    const ecs::ComponentInfo* ti = ecs::Describe(ecs::ComponentTraits<scene::TransformPayload>::kId);
    REQUIRE(ti != nullptr);
    REQUIRE(ti->size == 48);
    REQUIRE(ti->align == 16);
    REQUIRE(ti->serializable); // kTransformSerializer 已登记

    const ecs::ComponentInfo* hi = ecs::Describe(ecs::ComponentTraits<scene::HierarchyPayload>::kId);
    REQUIRE(hi != nullptr);
    REQUIRE(hi->size == 28); // S1-DEF-1：28B（父详设 32B 系笔误）
    REQUIRE(hi->align == 4);
    REQUIRE(hi->serializable); // kHierarchySerializer 已登记

    const ecs::ComponentInfo* ri = ecs::Describe(ecs::ComponentTraits<scene::RootSetPayload>::kId);
    REQUIRE(ri != nullptr);
    REQUIRE(ri->size == 8196); // 1024×8B + 4B count
    REQUIRE(ri->align == 4);
    REQUIRE(ri->isSingleton); // 伪实体单例挂载（S-1-ARB-2 倾向 A 落位）
    REQUIRE(!ri->serializable); // RootSet 派生结构不参与序列化

    // ---- S1-DEF-1 块拷贝语义：写入值后 memcpy 往返一致 -------------------------
    {
        scene::HierarchyPayload src{};
        src.parent = ecs::Entity{7u, 2u};
        src.next = ecs::Entity{8u, 3u};
        src.firstChild = ecs::Entity{9u, 4u};
        src.depth = 5u;
        unsigned char bytes[sizeof(scene::HierarchyPayload)];
        std::memcpy(bytes, &src, sizeof(bytes));
        scene::HierarchyPayload back{};
        std::memcpy(&back, bytes, sizeof(bytes));
        REQUIRE(SamePayloadBytes(src, back));
        REQUIRE(back.parent == ecs::Entity{7u, 2u});
        REQUIRE(back.next == ecs::Entity{8u, 3u});
        REQUIRE(back.firstChild == ecs::Entity{9u, 4u});
        REQUIRE(back.depth == 5u);
    }
    {
        scene::TransformPayload src = MakeXform(1.5f, -2.5f, 3.5f);
        src.rotation = math::FromAxisAngle(math::Vec3::UnitY(), 0.5f);
        unsigned char bytes[48];
        std::memcpy(bytes, &src, sizeof(bytes));
        scene::TransformPayload back{};
        std::memcpy(&back, bytes, sizeof(bytes));
        REQUIRE(std::memcmp(&src, &back, sizeof(bytes)) == 0);
    }

    // ---- 异常行：父销毁子树重挂根（RepairDanglingHierarchy 驱动）---------------
    SeedRootSet(world);

    ecs::Entity r = world.Create();
    ecs::Entity c = world.Create();
    ecs::Entity g = world.Create();
    ecs::Entity x = world.Create();
    REQUIRE(r.IsValid());
    REQUIRE(c.IsValid());
    REQUIRE(g.IsValid());
    REQUIRE(x.IsValid());

    AddXform(world, r, MakeXform(10.0f, 0.0f, 0.0f));
    AddXform(world, c, MakeXform(5.0f, 0.0f, 0.0f));
    AddXform(world, g, MakeXform(0.0f, 6.0f, 0.0f));
    AddXform(world, x, MakeXform(1.0f, 1.0f, 1.0f));

    // 结构：r(根) → c → g；x 挂 c 再脱离（构造随后死亡的死根样本）
    SetParentOk(world, c, r);
    SetParentOk(world, g, c);
    SetParentOk(world, x, c);
    SetParentOk(world, x, ecs::Entity::Null());
    REQUIRE(RootCount(world) == 1); // 根集 = [x]

    // 外部销毁（ECS-R04 命令通道）：r 死 → c 悬垂；x 死 → 根集死句柄
    {
        auto cmds = world.Commands();
        cmds.Destroy(r);
        cmds.Destroy(x);
        Flush(world);
    }
    REQUIRE(!world.IsAlive(r));
    REQUIRE(!world.IsAlive(x));

    // 自愈：悬垂跳过 + 计数 + 子树重挂根 + 死根压实（保序）
    const u32 before = scene::DebugDanglingSkipCount();
    {
        auto cmds = world.Commands();
        scene::RepairDanglingHierarchy(cmds);
        Flush(world);
    }
    const u32 after = scene::DebugDanglingSkipCount();
    REQUIRE(after - before == 2); // 1 = c 悬垂重挂；1 = 死根 x 压实

    // 重挂后读回：c → 根（parent/next 清零、depth 归零、firstChild 保留），
    // g 级联归位（depth 2→1），RootSet 压实后仅存活根 c
    const scene::HierarchyPayload hc = HierarchyOf(world, c);
    REQUIRE(hc.parent == ecs::Entity::Null());
    REQUIRE(hc.next == ecs::Entity::Null());
    REQUIRE(hc.firstChild == g);
    REQUIRE(hc.depth == 0);

    const scene::HierarchyPayload hg = HierarchyOf(world, g);
    REQUIRE(hg.parent == c);
    REQUIRE(hg.depth == 1);
    REQUIRE(hg.next == ecs::Entity::Null());

    REQUIRE(RootCount(world) == 1);
    REQUIRE(RootIndexOf(world, c) == 0);
    REQUIRE(RootIndexOf(world, x) == kNotFound); // 死根已压实

    // 自愈幂等：二次修复零悬垂、零计数增量
    {
        auto cmds = world.Commands();
        scene::RepairDanglingHierarchy(cmds);
        Flush(world);
    }
    REQUIRE(scene::DebugDanglingSkipCount() == after);

    // 自愈后世界变换恢复正确（c 为根；g = c × g，单位旋转 → 平移相加）
    REQUIRE(ColNear(scene::GetWorldTransform(c).c3, math::Vec4{5.0f, 0.0f, 0.0f, 1.0f}, 1e-4f));
    REQUIRE(ColNear(scene::GetWorldTransform(g).c3, math::Vec4{5.0f, 6.0f, 0.0f, 1.0f}, 1e-4f));
}

// =============================================================================
// scene.t02 —— SetParent 挂接/重挂邻接链一致性 + depth 级联 + 兄弟序稳定
// §8：正常行「SetParent 挂接/重挂正确」「兄弟遍历序稳定」；「depth=0 根断言」
// =============================================================================
TEST_CASE("scene.t02 SetParent 挂接重挂 depth 级联与兄弟序稳定") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    ecs::Entity p = world.Create();
    ecs::Entity q = world.Create();
    ecs::Entity a = world.Create();
    ecs::Entity b = world.Create();
    ecs::Entity c = world.Create();
    ecs::Entity gnode = world.Create();
    ecs::Entity r = world.Create();

    // ---- 挂接：p ← a/b/c（兄弟链），c ← gnode；父为裸实体（无 Hierarchy）------
    SetParentOk(world, a, p);
    SetParentOk(world, b, p);
    SetParentOk(world, c, p);
    SetParentOk(world, gnode, c);

    // 邻接链一致性：firstChild 头插 + next 尾 Null + parent 回指
    const scene::HierarchyPayload hp = HierarchyOf(world, p);
    REQUIRE(hp.parent == ecs::Entity::Null());
    REQUIRE(hp.firstChild == a); // 头插序
    REQUIRE(hp.depth == 0); // depth=0 根断言（裸实体升级为父 = 隐式根）

    REQUIRE(HierarchyOf(world, a).next == b);
    REQUIRE(HierarchyOf(world, b).next == c);
    REQUIRE(HierarchyOf(world, c).next == ecs::Entity::Null());
    REQUIRE(HierarchyOf(world, a).parent == p);
    REQUIRE(HierarchyOf(world, a).depth == 1);
    REQUIRE(HierarchyOf(world, b).depth == 1);
    REQUIRE(HierarchyOf(world, c).depth == 1);
    REQUIRE(HierarchyOf(world, gnode).depth == 2);
    REQUIRE(HierarchyOf(world, gnode).parent == c);

    // depth=0 根断言（未挂接裸实体：无 Hierarchy = 隐式根读回零值）
    const scene::HierarchyPayload hq = HierarchyOf(world, q);
    REQUIRE(hq.parent == ecs::Entity::Null());
    REQUIRE(hq.depth == 0);

    // ---- depth 级联（即时级联）：q ← r；c 子树（depth1/2）重挂到 r 下 ----------
    SetParentOk(world, r, q); // r depth 1
    SetParentOk(world, c, r); // c 子树整体 +1：c→2，gnode→3

    REQUIRE(HierarchyOf(world, r).firstChild == c);
    REQUIRE(HierarchyOf(world, r).depth == 1);
    REQUIRE(HierarchyOf(world, c).depth == 2);
    REQUIRE(HierarchyOf(world, c).parent == r);
    REQUIRE(HierarchyOf(world, gnode).depth == 3);
    REQUIRE(HierarchyOf(world, b).next == ecs::Entity::Null()); // 旧链摘除断链
    REQUIRE(HierarchyOf(world, a).next == b); // 前驱回填保链

    // ---- 重挂回 p：级联回落（c→1，gnode→2）+ 尾插保序（S1-DEF-3）---------------
    // p 链当前 [a,b]（c 于 429 摘除）；c 尾插回 → p:[a,b,c]
    SetParentOk(world, c, p);
    REQUIRE(HierarchyOf(world, c).depth == 1);
    REQUIRE(HierarchyOf(world, gnode).depth == 2);
    REQUIRE(HierarchyOf(world, p).firstChild == a); // 尾插保序：链首不变
    REQUIRE(HierarchyOf(world, a).next == b);
    REQUIRE(HierarchyOf(world, b).next == c); // 尾插新兄弟恒为链尾
    REQUIRE(HierarchyOf(world, r).firstChild == ecs::Entity::Null());

    // ---- 兄弟遍历序稳定：detach 中段兄弟 + 重挂（尾插保序，S1-DEF-3）-----------
    SetParentOk(world, b, ecs::Entity::Null()); // b 脱离 → 入根集
    REQUIRE(HierarchyOf(world, b).parent == ecs::Entity::Null());
    REQUIRE(HierarchyOf(world, b).depth == 0); // 脱离后 depth 归零
    REQUIRE(HierarchyOf(world, a).next == c); // 链收缩 p:[a,c]（b 摘除前驱回填）
    REQUIRE(RootCount(world) == 1);
    REQUIRE(RootIndexOf(world, b) == 0); // 根集保序追加

    SetParentOk(world, b, p); // 重挂 → 尾插 p:[a,c,b]；根集回落空
    REQUIRE(HierarchyOf(world, p).firstChild == a); // 链首不变（保序）
    REQUIRE(HierarchyOf(world, a).next == c);
    REQUIRE(HierarchyOf(world, c).next == b);
    REQUIRE(HierarchyOf(world, b).next == ecs::Entity::Null());
    REQUIRE(RootCount(world) == 0);
}

// =============================================================================
// scene.t03 —— GetWorldTransform：golden（含 64 层）/ 千级深度截断 [stress] /
//              惰性悬垂跳过计数 / Null-死实体中性值
// §8：正常行「GetWorldTransform 深链正确性（64 层 golden）」；异常行「悬垂父引用
//     跳过 + 计数」（读侧惰性；重挂侧在 t01）；固定栈零堆分配千级链验证
// =============================================================================
TEST_CASE("scene.t03 GetWorldTransform 深链 golden 与千级截断 stress") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();

    // ---- 块 A：Null / 死实体 → 单位阵中性值（不崩溃，详设 §5 当帧有效值语义）--
    REQUIRE(MatNear(scene::GetWorldTransform(ecs::Entity::Null()), math::Mat4::Identity(), 0.0f));
    {
        ecs::Entity dead = world.Create();
        auto cmds = world.Commands();
        cmds.Destroy(dead);
        Flush(world);
        REQUIRE(!world.IsAlive(dead));
        REQUIRE(MatNear(scene::GetWorldTransform(dead), math::Mat4::Identity(), 0.0f));
    }

    // ---- 块 B：三级链 golden（含旋转；expected 测试侧独立折叠 + 手工锚点）------
    {
        ecs::Entity r0 = world.Create();
        ecs::Entity m0 = world.Create();
        ecs::Entity leaf = world.Create();
        AddXform(world, r0, MakeXform(1.0f, 0.0f, 0.0f));
        scene::TransformPayload mt = MakeXform(0.0f, 2.0f, 0.0f);
        const math::Quat qy = math::FromAxisAngle(math::Vec3::UnitY(), 1.5707963f); // ≈90°Y
        mt.rotation = qy;
        AddXform(world, m0, mt);
        AddXform(world, leaf, MakeXform(3.0f, 0.0f, 0.0f));
        SetParentOk(world, m0, r0);
        SetParentOk(world, leaf, m0);

        const math::Mat4 wLeaf = scene::GetWorldTransform(leaf);
        std::vector<scene::TransformPayload> topDown;
        topDown.push_back(MakeXform(1.0f, 0.0f, 0.0f));
        topDown.push_back(mt);
        topDown.push_back(MakeXform(3.0f, 0.0f, 0.0f));
        REQUIRE(MatNear(wLeaf, FoldWorld(topDown), 1e-4f));

        // 手工锚点（独立于矩阵折叠路径）：world 平移 = r0.t + m0.t + R(qy)·leaf.t
        const math::Vec3 rotated = math::Mul(qy, math::Vec3{3.0f, 0.0f, 0.0f});
        const math::Vec4 anchor{1.0f + rotated.x, 2.0f + rotated.y, rotated.z, 1.0f};
        REQUIRE(ColNear(wLeaf.c3, anchor, 1e-4f));

        // 中间层 golden
        std::vector<scene::TransformPayload> mid;
        mid.push_back(MakeXform(1.0f, 0.0f, 0.0f));
        mid.push_back(mt);
        REQUIRE(MatNear(scene::GetWorldTransform(m0), FoldWorld(mid), 1e-4f));
    }

    // ---- 块 B2：链中缺 Transform = 恒等贡献（结构合法态）-----------------------
    {
        ecs::Entity a0 = world.Create();
        ecs::Entity b0 = world.Create();
        AddXform(world, a0, MakeXform(5.0f, 5.0f, 5.0f));
        SetParentOk(world, b0, a0); // b0 有 Hierarchy 无 Transform
        REQUIRE(ColNear(scene::GetWorldTransform(b0).c3, math::Vec4{5.0f, 5.0f, 5.0f, 1.0f}, 1e-4f));
    }

    // ---- 块 C：64 层深链 golden（SetParent 正规路径逐级挂接）--------------------
    {
        constexpr u32 kChain = 64;
        std::vector<ecs::Entity> nodes;
        nodes.reserve(kChain);
        for (u32 i = 0; i < kChain; ++i) {
            ecs::Entity e = world.Create();
            AddXform(world, e, MakeXform(1.0f, 1.0f, 1.0f));
            nodes.push_back(e);
        }
        for (u32 i = 1; i < kChain; ++i) {
            SetParentOk(world, nodes[i], nodes[i - 1]);
        }
        for (u32 i = 0; i < kChain; ++i) {
            REQUIRE(HierarchyOf(world, nodes[i]).depth == i); // 根 0 → 叶 63
        }
        // golden：64 层单位平移累积 → 平移列 (64,64,64,1)，旋转/缩放恒等
        const math::Mat4 w64 = scene::GetWorldTransform(nodes[kChain - 1]);
        REQUIRE(ColNear(w64.c3, math::Vec4{64.0f, 64.0f, 64.0f, 1.0f}, 1e-3f));
        REQUIRE(MatNear(w64, FoldWorld(RepeatXform(kChain, 1.0f, 1.0f, 1.0f)), 1e-3f));
    }

    // ---- 块 D：千级深度链截断 [stress]（固定栈；>64 截断 + 告警计数）------------
    {
        constexpr u32 kStress = 1000;
        std::vector<ecs::Entity> nodes;
        nodes.reserve(kStress);
        ecs::Entity prev = world.Create();
        AddXform(world, prev, MakeXform(1.0f, 1.0f, 1.0f));
        nodes.push_back(prev);
        for (u32 i = 1; i < kStress; ++i) {
            ecs::Entity e = world.Create();
            AddXform(world, e, MakeXform(1.0f, 1.0f, 1.0f));
            scene::HierarchyPayload h{};
            h.parent = prev;
            h.depth = i;
            AddHier(world, e, h); // 测试侧直构链（批量单 flush；SetParent 路径块 C 已覆盖）
            nodes.push_back(e);
            prev = e;
        }
        Flush(world);
        REQUIRE(HierarchyOf(world, nodes[500]).depth == 500);

        const u32 before = scene::DebugDanglingSkipCount();
        const math::Mat4 w = scene::GetWorldTransform(nodes[kStress - 1]);
        const u32 after = scene::DebugDanglingSkipCount();
        // 截断语义：收集链 = 叶 + 63 最近祖先（64 实体上限）→ 平移累积 (64,64,64,1)
        REQUIRE(ColNear(w.c3, math::Vec4{64.0f, 64.0f, 64.0f, 1.0f}, 1e-3f));
        REQUIRE(after - before == 1); // 超限截断告警计数（契约头 §2 注记）
    }

    // ---- 块 E：悬垂父引用读侧惰性跳过 + 计数（重挂前语义，不崩溃）--------------
    {
        ecs::Entity p2 = world.Create();
        ecs::Entity c2 = world.Create();
        AddXform(world, p2, MakeXform(2.0f, 2.0f, 2.0f));
        AddXform(world, c2, MakeXform(3.0f, 0.0f, 0.0f));
        SetParentOk(world, c2, p2);
        {
            auto cmds = world.Commands();
            cmds.Destroy(p2); // 父销毁（外部路径，S-2 未收敛前结构悬垂）
            Flush(world);
        }
        const u32 before = scene::DebugDanglingSkipCount();
        const math::Mat4 w = scene::GetWorldTransform(c2);
        const u32 after = scene::DebugDanglingSkipCount();
        REQUIRE(after - before == 1); // 悬垂父句柄跳过 + 计数（world-transform 路径）
        // 悬垂按根处理：world = 自身局部（单位旋转 → 平移列原样）
        REQUIRE(ColNear(w.c3, math::Vec4{3.0f, 0.0f, 0.0f, 1.0f}, 1e-4f));
        REQUIRE(MatFinite(w));
    }
}

// =============================================================================
// scene.t04 —— GetRootEntities 根集快照 / 保序 / span 当帧纪律（不跨帧缓存）
// §8：正常行「GetRootEntities 根集快照」「兄弟遍历序稳定」根集侧；边界行「span
//     当帧过期后访问的失效语义」（重新调用为准）
// =============================================================================
TEST_CASE("scene.t04 GetRootEntities 快照与 span 纪律") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    // 空集快照安全
    {
        const ecs::Span<const ecs::Entity> span = scene::GetRootEntities();
        REQUIRE(span.count == 0);
    }

    ecs::Entity p = world.Create();
    ecs::Entity a = world.Create();
    ecs::Entity b = world.Create();
    ecs::Entity c = world.Create();

    // 依次脱离 → 根集按脱离序追加 [a, b, c]（保序语义）
    SetParentOk(world, a, p);
    SetParentOk(world, b, p);
    SetParentOk(world, c, p);
    SetParentOk(world, a, ecs::Entity::Null());
    SetParentOk(world, b, ecs::Entity::Null());
    SetParentOk(world, c, ecs::Entity::Null());

    {
        const ecs::Span<const ecs::Entity> span = scene::GetRootEntities();
        REQUIRE(span.count == 3);
        REQUIRE(span[0] == a);
        REQUIRE(span[1] == b);
        REQUIRE(span[2] == c);
    }

    // 中段脱离 → O(根数) 保序移除 [a, c]
    SetParentOk(world, b, p);
    {
        const ecs::Span<const ecs::Entity> span = scene::GetRootEntities();
        REQUIRE(span.count == 2);
        REQUIRE(span[0] == a);
        REQUIRE(span[1] == c);
    }

    // 重挂再脱离 → 保序追加至尾部 [a, c, b]
    SetParentOk(world, b, p);
    SetParentOk(world, b, ecs::Entity::Null());
    {
        const ecs::Span<const ecs::Entity> span = scene::GetRootEntities();
        REQUIRE(span.count == 3);
        REQUIRE(span[0] == a);
        REQUIRE(span[1] == c);
        REQUIRE(span[2] == b);
    }

    // ---- span 当帧纪律：快照直返 RootSet 单例存储（无缓存/无重分配落点）--------
    const ecs::Span<const ecs::Entity> stale = scene::GetRootEntities();
    REQUIRE(stale.count == 3);
    SetParentOk(world, b, p); // 结构变更 + flush → 旧 span 视为失效（有效期 = 至下次
                              // 结构变更 flush；不得再解引用，以重新调用为准——此处
                              // 仅比对元数据，不读旧内容实体值）
    const ecs::Span<const ecs::Entity> fresh = scene::GetRootEntities();
    REQUIRE(fresh.count == 2); // 重新调用反映新结构
    REQUIRE(fresh[0] == a);
    REQUIRE(fresh[1] == c);
    REQUIRE(fresh.data == stale.data); // 同一单例存储落点（直返语义，非缓存副本）
}

// =============================================================================
// scene.t05 —— SetParent 环检测 / 边界 / 失败路径零状态变更 / 容量耗尽 OOM
// §8：边界行「挂接至自身」「根实体 SetParent(null)」「depth=0 根断言」；异常行
//     「环检测 → InvalidParam 且零状态变更（详设 §2 硬契约）」；契约锚定
//     「RootSet 容量耗尽 = ecs::kErrorOutOfMemory」
// =============================================================================
TEST_CASE("scene.t05 SetParent 环检测边界与零状态变更") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    ecs::Entity p = world.Create();
    ecs::Entity a = world.Create();
    ecs::Entity b = world.Create();
    ecs::Entity c = world.Create();
    ecs::Entity d = world.Create();

    SetParentOk(world, a, p);
    SetParentOk(world, b, a);
    SetParentOk(world, c, b);
    SetParentOk(world, d, c);
    // 结构：p ← a ← b ← c ← d（depth 0..4）

    // ---- 自环（单节点环）：InvalidParam 且零状态变更 ---------------------------
    const scene::HierarchyPayload sa = HierarchyOf(world, a);
    const scene::HierarchyPayload sb = HierarchyOf(world, b);
    const scene::HierarchyPayload sc = HierarchyOf(world, c);
    const scene::RootSetPayload roots0 = RootsCopy(world);
    REQUIRE(SetParentViaCb(world, b, b) == scene::kErrorSceneInvalidParam);
    REQUIRE(SameHierarchy(HierarchyOf(world, b), sb));
    REQUIRE(SameHierarchy(HierarchyOf(world, a), sa));
    REQUIRE(SameRoots(RootsCopy(world), roots0));

    // ---- 父链闭环（后代挂回祖先）：InvalidParam 且零状态变更 -------------------
    REQUIRE(SetParentViaCb(world, a, c) == scene::kErrorSceneInvalidParam);
    REQUIRE(SetParentViaCb(world, b, c) == scene::kErrorSceneInvalidParam);
    REQUIRE(SetParentViaCb(world, b, d) == scene::kErrorSceneInvalidParam);
    REQUIRE(SameHierarchy(HierarchyOf(world, a), sa));
    REQUIRE(SameHierarchy(HierarchyOf(world, b), sb));
    REQUIRE(SameHierarchy(HierarchyOf(world, c), sc));
    REQUIRE(SameRoots(RootsCopy(world), roots0));
    // 失败后全量结构读回：链未破坏（详设 §2 硬契约）
    REQUIRE(HierarchyOf(world, a).firstChild == b);
    REQUIRE(HierarchyOf(world, b).firstChild == c);
    REQUIRE(HierarchyOf(world, c).firstChild == d);

    // ---- 悬垂父句柄：显式失败（先于环检测快败）且零状态变更 --------------------
    {
        ecs::Entity dead = world.Create();
        auto cmds = world.Commands();
        cmds.Destroy(dead);
        Flush(world);
        REQUIRE(SetParentViaCb(world, b, dead) == scene::kErrorSceneInvalidParam);
        REQUIRE(SameHierarchy(HierarchyOf(world, b), sb));
        REQUIRE(SameRoots(RootsCopy(world), roots0));
    }

    // ---- 脱离父（SetParent(child, Null)）：摘除/根集/depth 级联全链 -------------
    SetParentOk(world, c, ecs::Entity::Null());
    const scene::HierarchyPayload hc = HierarchyOf(world, c);
    REQUIRE(hc.parent == ecs::Entity::Null());
    REQUIRE(hc.next == ecs::Entity::Null());
    REQUIRE(hc.firstChild == d); // 子树结构保留
    REQUIRE(hc.depth == 0); // 脱离后 depth=0 根断言
    REQUIRE(HierarchyOf(world, d).depth == 1); // 级联 -1
    REQUIRE(HierarchyOf(world, b).next == ecs::Entity::Null()); // 旧链断开
    REQUIRE(RootCount(world) == 1);
    REQUIRE(RootIndexOf(world, c) == 0);

    // ---- 根实体 SetParent(null)：幂等 no-op（Ok，零状态变更）--------------------
    const scene::RootSetPayload roots1 = RootsCopy(world);
    REQUIRE(SetParentViaCb(world, c, ecs::Entity::Null()) == core::kErrorOk);
    REQUIRE(SameHierarchy(HierarchyOf(world, c), hc));
    REQUIRE(SameRoots(RootsCopy(world), roots1)); // 根集无重复追加
    REQUIRE(RootCount(world) == 1);

    // ---- RootSet 容量耗尽 = kErrorOutOfMemory（显式失败，不静默截断）------------
    {
        scene::RootSetPayload full{};
        full.count = scene::kRootSetCapacity;
        // 注记修正（S1-DEF-2 同口径）：单例已存在时 SingletonAdd = 结构原语 no-op
        //（v1-frozen），值注入须直写（[Game] GetSingleton）
        *world.GetSingleton<scene::RootSetPayload>() = full;
        REQUIRE(RootCount(world) == scene::kRootSetCapacity);

        ecs::Entity f = world.Create();
        ecs::Entity e = world.Create();
        SetParentOk(world, e, f); // e depth 1，脱离 e 需根集空位
        const scene::HierarchyPayload se = HierarchyOf(world, e);
        const scene::HierarchyPayload sf = HierarchyOf(world, f);
        const scene::RootSetPayload rootsFull = RootsCopy(world);
        REQUIRE(SetParentViaCb(world, e, ecs::Entity::Null()) == ecs::kErrorOutOfMemory);
        // 失败路径零状态变更：入队前容量预检（hierarchy.cpp:199-202 顺序保证）
        REQUIRE(SameHierarchy(HierarchyOf(world, e), se));
        REQUIRE(SameHierarchy(HierarchyOf(world, f), sf));
        REQUIRE(SameRoots(RootsCopy(world), rootsFull));
        REQUIRE(RootCount(world) == scene::kRootSetCapacity);
    }
}

// =============================================================================
// scene.t06 —— 并发：[Any] GetWorldTransform/GetRootEntities 与 [Game] SetParent
// §8：并发行「代际句柄失效路径不崩溃、无撕裂读断言」「GetRootEntities span 与
//     结构变更并发」（一致性口径随 ECS-R04 查询语义）
// 线程纪律：worker 仅调 [Any] 只读 API（WorldFieldRead/GetSingletonRead 无主控
//     线程断言——world_facade.cpp:213/290 实证）；[Game] 写面全部留主线程；
//     Catch2 断言非线程安全 → worker 内只记 atomic 标志，join 后主线程断言。
// 时间纪律：worker 循环 steady_clock 截止（2s）+ stop 标志；join 有界。
// =============================================================================
TEST_CASE("scene.t06 并发 Any 读与 Game 结构变更") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    ecs::Entity p = world.Create();
    ecs::Entity c = world.Create();
    AddXform(world, p, MakeXform(1.0f, 2.0f, 3.0f));
    AddXform(world, c, MakeXform(4.0f, 5.0f, 6.0f));
    SetParentOk(world, c, p);

    std::atomic<bool> stop{false};
    std::atomic<u32> reads{0};
    std::atomic<bool> bad{false};

    // worker：只读 [Any] 面——世界变换有限性（无撕裂读 NaN/inf）+ 根集 span 上界
    auto worker = [&]() {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!stop.load(std::memory_order_relaxed)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                break; // 截止时间退出（时间限制纪律：无无限等待）
            }
            const math::Mat4 m = scene::GetWorldTransform(c);
            if (!MatFinite(m)) {
                bad.store(true, std::memory_order_relaxed);
            }
            const ecs::Span<const ecs::Entity> span = scene::GetRootEntities();
            if (span.count > scene::kRootSetCapacity) {
                bad.store(true, std::memory_order_relaxed);
            }
            reads.fetch_add(1, std::memory_order_relaxed);
        }
    };
    std::thread th(worker);

    // 主线程：[Game] 写面——attach/detach 交替（结构变更经命令通道 flush）
    for (int i = 0; i < 300; ++i) {
        auto cmds = world.Commands();
        const bool detach = (i % 2) == 0;
        const ecs::ErrorCode rc = detach ? scene::SetParent(c, ecs::Entity::Null(), cmds)
                                         : scene::SetParent(c, p, cmds);
        REQUIRE(rc == core::kErrorOk);
        Flush(world);
    }

    // 有界 join：stop 置位后 worker 受自身 2s 截止约束退出
    stop.store(true, std::memory_order_relaxed);
    const auto joinDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (th.joinable() && std::chrono::steady_clock::now() < joinDeadline) {
        break; // join 阻塞上界 = worker 截止（≤2s），无需轮询
    }
    th.join();

    // join 后主线程断言（并发期只记录，不落 Catch2 断言）
    REQUIRE(!bad.load());
    REQUIRE(reads.load() > 0);

    // join 后最终一致性：末轮为 attach（i=299）→ C 回到 P 下，根集空
    REQUIRE(HierarchyOf(world, c).parent == p);
    REQUIRE(HierarchyOf(world, c).depth == 1);
    REQUIRE(RootCount(world) == 0);
    REQUIRE(MatNear(scene::GetWorldTransform(c),
                    FoldWorld(std::vector<scene::TransformPayload>{
                        MakeXform(1.0f, 2.0f, 3.0f), MakeXform(4.0f, 5.0f, 6.0f)}),
                    1e-4f));
}

// =============================================================================
// scene.t07 —— 合规锚点：冻结注册名 / 序列化钩子面 / 特化禁令可测部分
// §8：合规行「组件布局访问仅经自身注册组件」（钩子外直读扫描登记在 S-6，详设
//     原文；零 Asset/Profiler 全仓符号 grep 由主会话闸门执行——测试内锚定可编译
//     期部分：冻结名注册条目在案 + 布局 static_assert 镜像 + 本文件 include
//     白名单仅 core/ecs/math/scene 契约头）
// =============================================================================
TEST_CASE("scene.t07 合规锚点 冻结名与序列化钩子面") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();

    // 三组件冻结名 → ComponentId 编译期映射与注册条目逐字一致（ECS-3 名字冻结）
    REQUIRE(ecs::IsRegistered(ecs::ComponentTraits<scene::TransformPayload>::kId));
    REQUIRE(ecs::IsRegistered(ecs::ComponentTraits<scene::HierarchyPayload>::kId));
    REQUIRE(ecs::IsRegistered(ecs::ComponentTraits<scene::RootSetPayload>::kId));

    // 序列化面：值组件可序列化（钩子提供侧）；RootSet 派生结构不可序列化
    const ecs::ComponentInfo* ti = ecs::Describe(ecs::ComponentTraits<scene::TransformPayload>::kId);
    const ecs::ComponentInfo* hi = ecs::Describe(ecs::ComponentTraits<scene::HierarchyPayload>::kId);
    const ecs::ComponentInfo* ri = ecs::Describe(ecs::ComponentTraits<scene::RootSetPayload>::kId);
    REQUIRE(ti != nullptr);
    REQUIRE(hi != nullptr);
    REQUIRE(ri != nullptr);
    REQUIRE(ti->serializable);
    REQUIRE(hi->serializable);
    REQUIRE(!ri->serializable);
    REQUIRE(!ri->isTag);
    REQUIRE(ti->isTag == false);
    REQUIRE(hi->isTag == false);
}

// =============================================================================
// DEBUG 断言陷阱段（独立编译口径，见文件头运行说明 #3；期望 SIGABRT/134 = 通过）
// =============================================================================
#if defined(SCENE_TEST_ASSERT_TRAP)

TEST_CASE("trap: SetParent 非法 child 句柄 DEBUG KASSERT 终止") {
    ScopedEcs guard; // GetWorld DEBUG 未初始化断言要求先 Init
    auto cmds = ecs::ECS::GetWorld().Commands();
    // child = Null（非法句柄）：DEBUG KASSERT(child.IsValid()) → abort
    // （RELEASE/ASSERT_LEVEL=0 口径 = 显式返错 kErrorSceneInvalidParam，不中断）
    (void)scene::SetParent(ecs::Entity::Null(), ecs::Entity::Null(), cmds);
}

TEST_CASE("trap: RegisterHierarchyComponents 冻结名重复注册 DEBUG 终止") {
    ScopedEcs guard;
    REQUIRE(scene::RegisterHierarchyComponents().IsOk());
    // 同进程二次注册冻结名：DEBUG DuplicateName 快速反馈 KASSERT → abort
    // （ECS 注册表进程级保留——见文件头注记-1；本陷阱即注册一次性口径的实证）
    (void)scene::RegisterHierarchyComponents();
}

#endif // SCENE_TEST_ASSERT_TRAP
