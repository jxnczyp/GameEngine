// =============================================================================
// ECS 模块 P0 锚点单元测试：World 门面 / 生命周期 / 结构变更事务 / 查询 / 调度 / 统计
// 依据：docs/ecs 各叶详设 §8 单元测试清单（world_facade / entity_directory /
//       component_registry / chunk_store / archetype / command_buffer / query /
//       rwset_validator / scheduler / stats）+ 父详设 §8 锚点行
// 被测面：include/ecs/ecs.hpp 公共门面（World/CommandBuffer/ECS::Init/Shutdown）；
//       internal 头仅用于锚 5/7/8 的叶级契约点（rwset_validator::ValidateStartup、
//       chunk_store::ComputeLayout、world_state::WorldState——含
//       Scheduler::FinalizeValidation DEF-1 绕行），与详设 §8 清单口径一致。
//
// ============================ 运行说明（强制） ==============================
// 1. 顺序约束：Catch2 v3 默认执行序为随机序；ECS 单实例生命周期（ECS::Init/
//    Shutdown）为进程级全局状态——必须 --order decl 声明序运行，且声明序下
//    每用例自持状态（用例内自行 Init/Shutdown，经 ScopedEcs 守卫保证清理），
//    禁跨用例隐式依赖。注：组件注册表进程级保留（父 §4.4）——各用例组件名
//    全局唯一（ecs.tNN.* 前缀），traits 名与注册名逐字一致。
// 2. 时间限制（强制）：本文件无等待型循环；多线程用例一律 join（有界），执行
//    一律经 tools/run_test.sh 限时运行：
//      tools/run_test.sh build/bin/test_ecs --order decl              # 整进程 60s
//      tools/run_test.sh build/bin/test_ecs --per-case --order decl   # 逐用例 30s
//    任何 TIMEOUT 视为测试失败。
// 3. DEBUG 断言陷阱段（本文件末尾 #if defined(ECS_TEST_ASSERT_TRAP)）：
//    双 Init / 重名注册 KASSERT / QueryView 过期 ChunkCount / 帧末残留命令 /
//    访问级漏声明观测 / 连续 flush 失败 Fatal / Shutdown 后 RunSystems 等会
//    std::abort()，不能与正常用例同进程运行。验证方式：独立编译（不定义
//    NDEBUG）+ 逐用例名过滤单独运行（abort 终止进程，退出码 134 / 信号 -6 =
//    通过）：./build/bin/test_ecs_asserts "trap: <用例名>"
//
// 编译预期（主会话执行；clang++ 口径；ecs 对象已编好 /tmp/ecs_*.o DEBUG 组）：
//   cp /tmp/ecs_*.o build/obj/   # 或直接在链接行使用 /tmp/ecs_*.o
//   clang++ -std=c++20 -Iinclude -Itests/third_party -pthread \
//     tests/third_party/catch_amalgamated.cpp tests/ecs/test_ecs.cpp \
//     build/obj/*.o -o build/bin/test_ecs
//   （若 build/obj 不含 Catch2 主体，保留上面 catch_amalgamated.cpp 编译单元；
//     trap 段（非 NDEBUG，逐用例运行，期望 SIGABRT）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -pthread \
//     -DECS_TEST_ASSERT_TRAP tests/third_party/catch_amalgamated.cpp \
//     tests/ecs/test_ecs.cpp build/obj/*.o -o build/bin/test_ecs_asserts
//
// 缺陷/缺口登记（比对详设契约 vs 实现，逐条回传 module-implementer）：
//   DEF-4（严重·返修项，代码比对确认）新建实体未绑定空组件集 archetype：
//     World::Create（world_facade.cpp:100-107）与占位激活 CommitReserved
//     （entity_directory.cpp:209-222）均不 Bind 目录记录——新槽位 record.owner
//     恒 nullptr；而 ArchetypeTable::AddColumn 首步即解译 rec->owner 并访问
//     src->columnIndexOf（archetype.cpp:181-183）→ 对任意新建实体的首次 Add
//     空指针解引用（SIGSEGV）。全仓 Bind( 调用点仅：单例伪实体挂载
//     （world_facade.cpp:301）与迁移回写（archetype.cpp）——实体创建路径零
//     绑定。契约侧：ECS-5 §4.1「首 archetype（空组件集）建立」+ 迁移语义前提
//     「实体恒属恰一个 archetype」。影响：锚 3/4/6/7/8 及多数门面用例在修复前
//     于首次 Add 处进程段错误（非断言可拦截面）。修复方向：Create/
//     CommitReserved 期绑定空组件集 archetype（及尾块行分配），或 AddColumn
//     对 owner==nullptr 走空 archetype 惰性绑定——二者取一须保持 undo 口径。
//   DEF-1（高·返修项）ECS::Init 未编排 Scheduler::FinalizeValidation：
//     world_facade.cpp Init 装配段（scheduler.Init 之后）缺 FinalizeValidation
//     调用 → ①ECS-8 启动期声明层校验（0003）永不触发（详设 ECS-1 §4.1/
//     rwset_validator §1.1「启动失败 0003」不可达）；②RunSystems 在任何构建
//     档位均 KASSERT(finalized_) abort（scheduler.cpp:200）——v1 按序串行
//     执行不可运行。本文件调度类用例经 internal 头手动补调 FinalizeValidation
//     解锁（该调用幂等：finalized_ 置位后重复调用直接返回 Ok）；Init 编排补
//     上后绕行即成 no-op。
//   DEF-2（低-中·口径差异）Shutdown 后 World API「安全拒绝」路径在 DEBUG 下
//     为断言终止：world_facade.cpp DebugCheckGame 对 Create/Destroy/Add/
//     Remove/GetMutable/ExecuteCommands/RegisterQuery/RegisterSystem/
//     RunSystems 在 state==nullptr 或 !initialized 时 KASSERT 先于安全返回
//     （详设 ECS-1 §8 异常行「Shutdown 后调用 World API 的安全拒绝路径」
//     仅 RELEASE 成立）。锚 8「Shutdown 后 RunSystems 拒绝」按 DEBUG 实际
//     行为入 trap 段（断言终止 = 拒绝的 DEBUG 表达）；RELEASE 口径（空操作+
//     Warn，scheduler.cpp:196-198）由代码比对登记。
//   DEF-3（低·口径差异）0001 DuplicateName 正式 Result 路径不可达：
//     component_registry.cpp:49 在返回 0001 之前 KASSERT(false)（「DEBUG 断言
//     仅快速反馈」口径）；base_types KESTREL_ASSERT_LEVEL 默认 Minimal 档使
//     全部 KASSERT 在 RELEASE 默认构建同样生效 → Result 路径仅 ASSERT_LEVEL=0
//     可达。锚 1 之 0001 注入按 DEBUG 实际行为入 trap 段。
//   GAP-1 engine::core::MemAlloc 无失败注入钩子（全仓无注入面）→ flush 中途「真实
//     分配失败」不可注入。锚 4 改用确定性等价触发：两个 ~10KB 组件组合布局
//     >16KB → AddColumn 经 CreateArchetype 布局失败返回 kErrorOutOfMemory
//     （archetype.cpp:87-91 布局失败路径与 OOM 同出口），驱动同一 undo 逆序
//     回滚编排。建议 core 提供分配失败注入面后补真实 OOM 用例。
//   注记-1（实现口径，非缺陷）DEBUG 随机执行序：scheduler.cpp Run 在 DEBUG
//     对阶段内执行序 xorshift 随机化（E-ARB-3 演进块）→ 组内 order 严格序
//     断言仅 #if defined(NDEBUG) 编译口径成立；DEBUG 以集合成员 + 串行性
//     （执行无交叠）断言替代。
//   注记-2（契约内更强约束）QueryView per-QueryId 单槽快照：同一 QueryId
//     重复 Query 即覆盖前一视图数据（query.hpp QueryEntry 注释「注释即契约」），
//     无需结构变更即旧视图数据失效——锚 6 仅验证过期（epoch）分支。
//   注记-3 未装配 World（自行构造实例）空值安全面：IsAlive/Get/Has/
//     QueryStats 无 DebugCheckGame（DEBUG 可测，锚 2 覆盖）；写面 API 的
//     空值安全为 RELEASE 口径（DEBUG 断言拦截，同 DEF-2 口径）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "core/runtime.hpp"
#include "ecs/ecs.hpp"

// ---- internal 叶级契约点（仅锚 5/7/8 使用；见文件头 DEF-1 绕行说明）----------
#include "../../src/ecs/chunk_store.hpp"
#include "../../src/ecs/rwset_validator.hpp"
#include "../../src/ecs/world_state.hpp"

using namespace engine::ecs;
using engine::core::u8;
using engine::core::u16;
using engine::core::u32;
using engine::core::u64;

// =============================================================================
// 各用例专属组件（注册表进程级保留 → 名全局唯一；traits 名 = 注册名逐字）
// =============================================================================
struct EcLife { u32 v; };
ECS_COMPONENT_TRAITS(EcLife, "ecs.t01.Life");

struct EcPos3 { float x, y, z, w; };
ECS_COMPONENT_TRAITS(EcPos3, "ecs.t03.Pos");
struct EcVel3 { float x, y, z, w; };
ECS_COMPONENT_TRAITS(EcVel3, "ecs.t03.Vel");
struct EcTag3 { u8 _; }; // isTag 载体（注册 size=0；本文件仅用 Has 路径探测）
ECS_COMPONENT_TRAITS(EcTag3, "ecs.t03.Tag");

struct EcTime4 { float dt; u32 pad; };
ECS_COMPONENT_TRAITS(EcTime4, "ecs.t04.Time");

struct EcPos5 { float x, y, z, w; };
ECS_COMPONENT_TRAITS(EcPos5, "ecs.t05.Pos");
struct EcVel5 { float x, y, z, w; };
ECS_COMPONENT_TRAITS(EcVel5, "ecs.t05.Vel");

struct EcP6 { u64 a; u64 b; };
ECS_COMPONENT_TRAITS(EcP6, "ecs.t06.P");

struct alignas(8) EcBig7 { u8 bytes[16344]; }; // 单组件占满 16KB（maxRows=1）
ECS_COMPONENT_TRAITS(EcBig7, "ecs.t07.Big");
struct EcP7 { u32 v; };
ECS_COMPONENT_TRAITS(EcP7, "ecs.t07.P");

struct alignas(8) EcBigA8 { u8 bytes[10000]; }; // A+B 组合布局 >16KB（回滚触发）
ECS_COMPONENT_TRAITS(EcBigA8, "ecs.t08.BigA");
struct alignas(8) EcBigB8 { u8 bytes[10000]; };
ECS_COMPONENT_TRAITS(EcBigB8, "ecs.t08.BigB");
struct EcMark8 { u64 v; };
ECS_COMPONENT_TRAITS(EcMark8, "ecs.t08.Mark");
struct EcSmall8 { u32 v; };
ECS_COMPONENT_TRAITS(EcSmall8, "ecs.t08.Small");

struct EcP10 { float x, y, z, w; };
ECS_COMPONENT_TRAITS(EcP10, "ecs.t10.P");
struct EcV10 { float x, y, z, w; };
ECS_COMPONENT_TRAITS(EcV10, "ecs.t10.V");
struct EcSig10 { float dt; u32 pad; };
ECS_COMPONENT_TRAITS(EcSig10, "ecs.t10.Sig");

struct EcW11 { u32 v; };
ECS_COMPONENT_TRAITS(EcW11, "ecs.t11.W");
struct EcP11 { u32 v; };
ECS_COMPONENT_TRAITS(EcP11, "ecs.t11.P");

struct EcP12 { u32 v; };
ECS_COMPONENT_TRAITS(EcP12, "ecs.t12.P");

struct EcP13 { float x, y; };
ECS_COMPONENT_TRAITS(EcP13, "ecs.t13.P");

struct EcPC14 { u32 v; };
ECS_COMPONENT_TRAITS(EcPC14, "ecs.t14.P");

struct EcDupT { u32 v; };
ECS_COMPONENT_TRAITS(EcDupT, "ecs.td01.Dup");

struct EcPV { u32 v; };
ECS_COMPONENT_TRAITS(EcPV, "ecs.td02.P");

struct EcPR { u32 v; };
ECS_COMPONENT_TRAITS(EcPR, "ecs.td03.P");

struct EcRA { u32 v; };
ECS_COMPONENT_TRAITS(EcRA, "ecs.td04.A");
struct EcRB { u32 v; };
ECS_COMPONENT_TRAITS(EcRB, "ecs.td04.B");

struct alignas(8) EcOA { u8 bytes[10000]; };
ECS_COMPONENT_TRAITS(EcOA, "ecs.td05.A");
struct alignas(8) EcOB { u8 bytes[10000]; };
ECS_COMPONENT_TRAITS(EcOB, "ecs.td05.B");

namespace {

// ---- 生命周期守卫：用例自持 Init/Shutdown（异常路径下析构兜底，幂等安全）------
struct ScopedEcs {
    ScopedEcs() { REQUIRE(ECS::Init().IsOk()); }
    ~ScopedEcs() { ECS::Shutdown(); } // Shutdown 幂等（未初始化调用 = Warn + 返回）
    ScopedEcs(const ScopedEcs&) = delete;
    ScopedEcs& operator=(const ScopedEcs&) = delete;
};

template <typename T>
ComponentId Reg(const char* name) {
    auto r = RegisterComponent<T>(name);
    REQUIRE(r.IsOk());
    return r.value;
}

engine::core::FrameTime MakeFt(u64 frameIndex) {
    engine::core::FrameTime ft{};
    ft.frameIndex = frameIndex;
    return ft;
}

// 大组件字节填充（确定性模式，供逐字节比对）
void FillPattern(u8* dst, u32 n, u8 seed) {
    for (u32 i = 0; i < n; ++i) {
        dst[i] = static_cast<u8>(seed + i * 31u);
    }
}

// DEF-1 绕行：手动补调 ECS-8 启动校验（幂等；ECS::Init 补上编排后即成 no-op）
void FinalizeValidationForTest(World& world) {
    auto* state = static_cast<WorldState*>(detail::WorldAccess::State(world));
    REQUIRE(state != nullptr);
    REQUIRE(state->scheduler.FinalizeValidation().IsOk());
}

// ---- 调度执行观测（锚 8；Update 回调经函数指针承载，无捕获态）-------------------
struct SchedProbe {
    mutable std::mutex mu; // Count() const 观测路径需 const 资格
    std::vector<std::string> log;   // begin/end 事件序
    std::atomic<int> active{0};     // 交叠检测：任意时刻在执行的系统数
    std::atomic<int> maxActive{0};

    void Reset() {
        std::lock_guard<std::mutex> lk(mu);
        log.clear();
        active.store(0, std::memory_order_relaxed);
        maxActive.store(0, std::memory_order_relaxed);
    }
    void Enter(const char* name) {
        const int a = active.fetch_add(1, std::memory_order_relaxed) + 1;
        int prev = maxActive.load(std::memory_order_relaxed);
        while (a > prev && !maxActive.compare_exchange_weak(prev, a)) {
        }
        std::lock_guard<std::mutex> lk(mu);
        log.push_back(std::string("begin:") + name);
    }
    void Exit(const char* name) {
        {
            std::lock_guard<std::mutex> lk(mu);
            log.push_back(std::string("end:") + name);
        }
        active.fetch_sub(1, std::memory_order_relaxed);
    }
    int Count(const std::string& ev) const {
        std::lock_guard<std::mutex> lk(mu);
        int n = 0;
        for (const auto& e : log) {
            if (e == ev) {
                ++n;
            }
        }
        return n;
    }
};

SchedProbe g_sched;

void UPrePhysics(WorldView, QueryView, const engine::core::FrameTime&) {
    g_sched.Enter("pre");
    g_sched.Exit("pre");
}
void UPostB(WorldView, QueryView, const engine::core::FrameTime&) {
    g_sched.Enter("postB");
    g_sched.Exit("postB");
}
void UPreRender(WorldView, QueryView, const engine::core::FrameTime&) {
    g_sched.Enter("render");
    g_sched.Exit("render");
}
void UWriteD(WorldView, QueryView, const engine::core::FrameTime&) {
    g_sched.Enter("writeD");
    g_sched.Exit("writeD");
}
void UWriteE(WorldView, QueryView, const engine::core::FrameTime&) {
    g_sched.Enter("writeE");
    g_sched.Exit("writeE");
}

} // namespace

// =============================================================================
// 锚 1：生命周期——Init 全链装配 / Shutdown 幂等 / Describe 注册表保留
// =============================================================================
TEST_CASE("ecs 生命周期：Init 装配 / Shutdown 幂等 / Describe 保留（锚1）", "[ecs][lifecycle]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    CHECK(ECS::IsInitialized());

    const ComponentId id = Reg<EcLife>("ecs.t01.Life");
    Entity e = w.Create();
    CAPTURE(e.index, e.gen);
    CHECK(w.IsAlive(e));

    ECS::Shutdown();
    CHECK(!ECS::IsInitialized());
    // 注册表进程级保留（父 §4.4 / ECS-3 §4.4）：Shutdown 后 Describe 仍可用
    const ComponentInfo* info = engine::ecs::Describe(id);
    REQUIRE(info != nullptr);
    CHECK(info->size == sizeof(EcLife));
    CHECK(engine::ecs::IsRegistered(id));
    // guard 析构再调 Shutdown：幂等（Warn + 返回），不得崩溃
}

// =============================================================================
// 锚 1：错误码注入——0002 非法布局（Result 路径可达）+ 0004 哈希碰撞（构造碰撞对）
// （0001 重名走 KASSERT 快速反馈 → trap 段；0003 见锚 5）
// =============================================================================
TEST_CASE("ecs 错误码注入：0002 非法布局 + 0004 哈希碰撞（锚1）", "[ecs][registry]") {
    ScopedEcs guard;

    // 0002 InvalidComponentLayout：布局门槛逐项（align 非 2 的幂 / 零 size 非 tag /
    // size 超 16384 / isTag 非零大小 / isTag align>1）——均不触发 KASSERT
    CHECK(RegisterComponent(ComponentDesc{"ecs.t02.BadAlign", 4, 3, nullptr, false}).error ==
          kErrorEcsInvalidComponentLayout);
    CHECK(RegisterComponent(ComponentDesc{"ecs.t02.ZeroSize", 0, 4, nullptr, false}).error ==
          kErrorEcsInvalidComponentLayout);
    CHECK(RegisterComponent(ComponentDesc{"ecs.t02.TooBig", 20000, 8, nullptr, false}).error ==
          kErrorEcsInvalidComponentLayout);
    CHECK(RegisterComponent(ComponentDesc{"ecs.t02.TagNonZero", 4, 1, nullptr, true}).error ==
          kErrorEcsInvalidComponentLayout);
    CHECK(RegisterComponent(ComponentDesc{"ecs.t02.TagAlign", 0, 2, nullptr, true}).error ==
          kErrorEcsInvalidComponentLayout);

    // 0004 DuplicateId：运行时构造 FNV-1a16 碰撞对（生日界 ~300，上限 4096 兜底）
    std::string nameA, nameB;
    {
        std::vector<u32> seen(65536, 0xFFFFFFFFu);
        bool found = false;
        for (u32 i = 0; i < 4096 && !found; ++i) {
            const std::string name = "ecs.t02.col." + std::to_string(i);
            const u32 h = detail::Fnv1a16(name);
            if (seen[h] != 0xFFFFFFFFu) {
                nameA = "ecs.t02.col." + std::to_string(seen[h]);
                nameB = name;
                found = true;
            } else {
                seen[h] = i;
            }
        }
        REQUIRE(found); // 65536 空间生日界内必命中
    }
    CAPTURE(nameA, nameB);
    CHECK(detail::Fnv1a16(nameA) == detail::Fnv1a16(nameB));
    CHECK(RegisterComponent(ComponentDesc{nameA, 4, 4, nullptr, false}).IsOk());
    const auto collision = RegisterComponent(ComponentDesc{nameB, 4, 4, nullptr, false});
    CHECK(collision.error == kErrorEcsDuplicateId); // 报警不静默，无探测/避让
}

// =============================================================================
// 锚 2：Null 实体全 API 安全（已装配 World）+ 未装配 World 空值安全面（注记-3）
// =============================================================================
TEST_CASE("ecs Null 实体全 API 安全 + 未装配 World 空值面（锚2）", "[ecs][facade]") {
    {
        ScopedEcs guard;
        World& w = ECS::GetWorld();
        Reg<EcPos3>("ecs.t03.Pos");

        const Entity null = Entity::Null();
        CAPTURE(null.index, null.gen);
        CHECK(!w.IsAlive(null));
        CHECK(w.Get<EcPos3>(null) == nullptr);
        CHECK(w.GetMutable<EcPos3>(null) == nullptr);
        CHECK(!w.Has<EcPos3>(null));
        CHECK(w.Destroy(null) == kErrorEcsNotFound);
        CHECK(w.Add(null, EcPos3{}) == kErrorEcsNotFound);
        CHECK(w.Remove<EcPos3>(null) == kErrorEcsNotFound);

        // 单例全通路之未注册/未挂载面：nullptr 安全（伪实体缺失短路）
        CHECK(w.GetSingleton<EcTime4>() == nullptr);
        CHECK(w.GetSingletonRead<EcTime4>() == nullptr);
    }
    // 未装配 World（自行构造实例 state_ 恒空）：无 DebugCheckGame 的只读面空值安全
    // （写面 API 的 DEBUG 口径为断言拦截——DEF-2 注记；RELEASE 空值安全由代码比对登记）
    World raw;
    CHECK(!raw.IsAlive(Entity::Null()));
    CHECK(raw.Get<EcPos3>(Entity::Null()) == nullptr);
    CHECK(!raw.Has<EcPos3>(Entity::Null()));
    CHECK(raw.QueryStats().entityCount == 0);
}

// =============================================================================
// 锚 2：单例组件全通路——注册 / 挂载前 nullptr / SingletonAdd→flush→读写 /
//      SingletonRemove→flush→nullptr
// =============================================================================
TEST_CASE("ecs 单例组件全通路（锚2，ECS-3 §2.5 单例注册制）", "[ecs][singleton]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    const WorldSingletonId sid = Reg<EcTime4>("ecs.t04.Time");
    CAPTURE(sid);

    // 注册后未挂载值：伪实体存活但空组件集 archetype 无该列 → nullptr（不崩溃）
    CHECK(w.GetSingleton<EcTime4>() == nullptr);
    CHECK(w.GetSingletonRead<EcTime4>() == nullptr);

    CommandBuffer buf = w.Commands();
    buf.SingletonAdd<EcTime4>(EcTime4{0.25f, 7u});
    REQUIRE(w.ExecuteCommands().IsOk());

    EcTime4* s = w.GetSingleton<EcTime4>();
    REQUIRE(s != nullptr);
    CHECK(s->dt == 0.25f);
    const EcTime4* sr = w.GetSingletonRead<EcTime4>();
    REQUIRE(sr != nullptr);
    CHECK(sr->pad == 7u);

    buf.SingletonRemove<EcTime4>();
    REQUIRE(w.ExecuteCommands().IsOk());
    CHECK(w.GetSingleton<EcTime4>() == nullptr);
    CHECK(w.GetSingletonRead<EcTime4>() == nullptr);
}

// =============================================================================
// 锚 3：Add→flush→Get 逐列比对 / Remove 逆迁移 / Add 幂等 no-op /
//      占位 Entity（flush 前 IsAlive=false）/ 纪元单调递增（ECS-7 §8 正常行）
// =============================================================================
TEST_CASE("ecs Add/flush/Get 逐列比对 + Remove 逆迁移 + Add 幂等 + 占位语义（锚3）", "[ecs][facade]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    Reg<EcPos5>("ecs.t05.Pos");
    Reg<EcVel5>("ecs.t05.Vel");

    const auto mkPos = [](float x) { return EcPos5{x, x + 1.0f, x + 2.0f, x + 3.0f}; };
    const auto mkVel = [](float x) { return EcVel5{x, -x, x * 2.0f, -x * 2.0f}; };

    Entity e1 = w.Create();
    Entity e2 = w.Create();
    Entity e3 = w.Create();
    w.Add(e1, mkPos(1.0f));
    w.Add(e1, mkVel(10.0f));
    w.Add(e2, mkPos(2.0f));
    w.Add(e2, mkVel(20.0f));
    w.Add(e3, mkPos(3.0f));
    const StructureEpoch epoch0 = detail::QueryCurrentEpochImpl();
    REQUIRE(w.ExecuteCommands().IsOk());

    // 逐列比对（逐字节）：Add 值按值拷入列语义（ECS-5 §2.2 v1-frozen）
    for (const auto& [e, px] : {std::pair{e1, 1.0f}, std::pair{e2, 2.0f}, std::pair{e3, 3.0f}}) {
        CAPTURE(e.index);
        const EcPos5 want = mkPos(px);
        const EcPos5* p = w.Get<EcPos5>(e);
        REQUIRE(p != nullptr);
        CHECK(std::memcmp(p, &want, sizeof(EcPos5)) == 0);
    }
    for (const auto& [e, vx] : {std::pair{e1, 10.0f}, std::pair{e2, 20.0f}}) {
        CAPTURE(e.index);
        const EcVel5 want = mkVel(vx);
        const EcVel5* v = w.Get<EcVel5>(e);
        REQUIRE(v != nullptr);
        CHECK(std::memcmp(v, &want, sizeof(EcVel5)) == 0);
    }
    CHECK(w.Get<EcVel5>(e3) == nullptr); // 未含组件 → nullptr（ECS-R03）
    CHECK(detail::QueryCurrentEpochImpl() > epoch0);

    // Add 幂等 no-op：重复 Add 已含组件不改变既有值（v1-frozen 语义）
    const EcPos5 pos3 = mkPos(3.0f);
    w.Add(e3, mkPos(99.0f));
    REQUIRE(w.ExecuteCommands().IsOk());
    const EcPos5* p3 = w.Get<EcPos5>(e3);
    REQUIRE(p3 != nullptr);
    CHECK(std::memcmp(p3, &pos3, sizeof(EcPos5)) == 0);

    // Remove 逆迁移：列数据随迁移保留（swap-remove 后逐列比对不受影响）
    w.Remove<EcVel5>(e1);
    REQUIRE(w.ExecuteCommands().IsOk());
    const EcPos5 pos1 = mkPos(1.0f);
    const EcVel5 vel2 = mkVel(20.0f);
    CHECK(!w.Has<EcVel5>(e1));
    CHECK(w.Get<EcVel5>(e1) == nullptr);
    REQUIRE(w.Get<EcPos5>(e1) != nullptr);
    CHECK(std::memcmp(w.Get<EcPos5>(e1), &pos1, sizeof(EcPos5)) == 0);
    REQUIRE(w.Get<EcVel5>(e2) != nullptr);
    CHECK(std::memcmp(w.Get<EcVel5>(e2), &vel2, sizeof(EcVel5)) == 0);
    CHECK(std::memcmp(w.Get<EcPos5>(e3), &pos3, sizeof(EcPos5)) == 0);

    // 占位 Entity（ECS-7 §2.3）：flush 前 IsAlive=false；flush 后激活且值就位
    CommandBuffer buf = w.Commands();
    Entity ph = buf.CreateEntity();
    CAPTURE(ph.index, ph.gen);
    CHECK(!w.IsAlive(ph)); // 占位口径
    const EcPos5 pos77 = mkPos(77.0f);
    buf.Add(ph, pos77);
    REQUIRE(w.ExecuteCommands().IsOk());
    CHECK(w.IsAlive(ph));
    const EcPos5* pp = w.Get<EcPos5>(ph);
    REQUIRE(pp != nullptr);
    CHECK(std::memcmp(pp, &pos77, sizeof(EcPos5)) == 0);

    // 纪元单调递增（ECS-7 §8 正常行；含空 flush——Execute 成功即 +1）
    const StructureEpoch epoch1 = detail::QueryCurrentEpochImpl();
    REQUIRE(w.ExecuteCommands().IsOk()); // 空 flush
    CHECK(detail::QueryCurrentEpochImpl() > epoch1);
}

// =============================================================================
// 锚 3：Destroy 槽位复用 gen 递增 + 悬垂访问安全（ECS-R03）+ 死实体 Destroy
// =============================================================================
TEST_CASE("ecs Destroy 槽位复用 gen 递增 + 悬垂访问安全（锚3）", "[ecs][directory]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    Reg<EcP6>("ecs.t06.P");

    Entity e = w.Create();
    const EcP6 value{0x1122334455667788ull, 0xFFEEDDCCBBAA9988ull};
    w.Add(e, value);
    REQUIRE(w.ExecuteCommands().IsOk());
    REQUIRE(w.Get<EcP6>(e) != nullptr);

    REQUIRE(w.Destroy(e) == kErrorOk);
    REQUIRE(w.ExecuteCommands().IsOk());
    CHECK(!w.IsAlive(e));

    // 槽位复用：同 index、gen+1（代际防悬垂唯一机制，ECS-2 §3）
    Entity e2 = w.Create();
    CAPTURE(e.index, e.gen, e2.index, e2.gen);
    CHECK(e2.index == e.index);
    CHECK(e2.gen == e.gen + 1);

    // 旧句柄悬垂：IsAlive false / Get nullptr（DEBUG 告警日志）/ Destroy NotFound
    CHECK(!w.IsAlive(e));
    CHECK(w.Get<EcP6>(e) == nullptr);
    CHECK(w.Destroy(e) == kErrorEcsNotFound);
    CHECK(w.IsAlive(e2));
}

// =============================================================================
// 锚 3/7/9 集成：单组件占满 16KB（maxRows=1）→ chunk 满追加（第二 chunk）→
//               多 chunk QueryView 迭代逐行比对
// =============================================================================
TEST_CASE("ecs 16KB 组件 chunk 满追加 + 多 chunk 查询迭代（锚3/7/9）", "[ecs][chunk][query]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    const ComponentId bigId = Reg<EcBig7>("ecs.t07.Big");
    Reg<EcP7>("ecs.t07.P");

    EcBig7 a{}, b{};
    FillPattern(a.bytes, sizeof(a.bytes), 0x11);
    FillPattern(b.bytes, sizeof(b.bytes), 0x77);

    Entity e1 = w.Create();
    Entity e2 = w.Create();
    w.Add(e1, a);
    w.Add(e2, b);
    REQUIRE(w.ExecuteCommands().IsOk());

    // 值逐字节比对（迁移/多 chunk 后仍逐列正确）
    const EcBig7* pa = w.Get<EcBig7>(e1);
    const EcBig7* pb = w.Get<EcBig7>(e2);
    REQUIRE(pa != nullptr);
    REQUIRE(pb != nullptr);
    CHECK(std::memcmp(pa, &a, sizeof(EcBig7)) == 0);
    CHECK(std::memcmp(pb, &b, sizeof(EcBig7)) == 0);

    // chunk 满追加：maxRows=1 布局下两实体各占一 chunk
    auto* state = static_cast<WorldState*>(detail::WorldAccess::State(w));
    REQUIRE(state != nullptr);
    CHECK(state->archetypes.TotalChunkCount() == 2);

    // 多 chunk 查询迭代：ChunkCount==2，逐行实体↔值对账
    QueryDesc qd{};
    qd.with = Span<const ComponentId>{&bigId, 1};
    QueryId q{};
    REQUIRE(w.RegisterQuery(qd).TryUnwrap(q) == kErrorOk);
    WorldView wv = detail::WorldViewAccess::Make(reinterpret_cast<u64>(state));
    QueryView view = wv.Query(q);
    REQUIRE(!view.IsExpired());
    CHECK(view.ChunkCount() == 2);
    u32 rows = 0;
    bool sawA = false;
    bool sawB = false;
    view.ForEachChunk([&](ChunkView chunk) {
        Span<const Entity> ents = chunk.Entities();
        Span<const EcBig7> col = chunk.FieldRead<EcBig7>(bigId);
        for (u32 r = 0; r < chunk.RowCount(); ++r) {
            ++rows;
            if (ents[r] == e1) {
                sawA = std::memcmp(&col[r], &a, sizeof(EcBig7)) == 0;
            }
            if (ents[r] == e2) {
                sawB = std::memcmp(&col[r], &b, sizeof(EcBig7)) == 0;
            }
        }
    });
    CHECK(rows == 2);
    CHECK(sawA);
    CHECK(sawB);

    w.EndFrame();
    CHECK(w.QueryStats().chunkCount == 2); // 帧末快照与 ECS-5 实际一致（锚 9）
}

// =============================================================================
// 锚 4：flush 中途失败 → undo 逆序回滚 → World 与 flush 前一致（GAP-1 等价注入：
//       BigA+BigB 组合布局 >16KB → AddColumn 返回 kErrorOutOfMemory，驱动同一
//       回滚编排路径；连续 OOM→Fatal 见 trap 段）
// =============================================================================
TEST_CASE("ecs flush 失败回滚：undo 逆序回滚后 World 一致（锚4，ECS-7 §4.3）", "[ecs][transaction]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    Reg<EcBigA8>("ecs.t08.BigA");
    Reg<EcBigB8>("ecs.t08.BigB");
    Reg<EcMark8>("ecs.t08.Mark");
    Reg<EcSmall8>("ecs.t08.Small");

    EcBigA8 bigA{};
    FillPattern(bigA.bytes, sizeof(bigA.bytes), 0x5A);
    Entity e1 = w.Create();
    w.Add(e1, bigA);
    REQUIRE(w.ExecuteCommands().IsOk()); // {BigA} archetype 建立（maxRows=1 布局）

    const EcMark8 mark{4242u};
    Entity e2 = w.Create();
    w.Add(e2, mark);
    REQUIRE(w.ExecuteCommands().IsOk());

    // 单事务三条命令：Destroy(e2)[RowCaptured] → Add(e1,Small)[ColumnAdded] →
    // Add(e1,BigB)[目标 {BigA,Small,BigB} 布局 >16KB → OOM 失败]
    EcBigB8 bigB{};
    FillPattern(bigB.bytes, sizeof(bigB.bytes), 0xC3);
    const StructureEpoch epochBefore = detail::QueryCurrentEpochImpl();
    REQUIRE(w.Destroy(e2) == kErrorOk);
    REQUIRE(w.Add(e1, EcSmall8{7u}) == kErrorOk);
    REQUIRE(w.Add(e1, bigB) == kErrorOk);
    const auto r = w.ExecuteCommands();
    CAPTURE(r.error);
    REQUIRE(r.IsErr());
    CHECK(r.error == kErrorOutOfMemory); // ECS-7 §5：undo 逆序回滚 → OutOfMemory

    // World 保持 flush 前一致（ECS-7 事务契约）：
    CHECK(detail::QueryCurrentEpochImpl() == epochBefore); // 失败 flush 不递增纪元
    CHECK(w.IsAlive(e1));
    CHECK(w.IsAlive(e2)); // RowCaptured 逆序回滚：身份复原
    const EcMark8* m = w.Get<EcMark8>(e2);
    REQUIRE(m != nullptr);
    CHECK(m->v == 4242u); // 整行快照重放
    CHECK(!w.Has<EcSmall8>(e1)); // ColumnAdded 逆序回滚：列移除
    CHECK(w.Get<EcSmall8>(e1) == nullptr);
    CHECK(!w.Has<EcBigB8>(e1));
    const EcBigA8* a = w.Get<EcBigA8>(e1);
    REQUIRE(a != nullptr);
    CHECK(std::memcmp(a, &bigA, sizeof(EcBigA8)) == 0); // 未涉命令列数据不动

    // 注：失败 flush 后命令保留（下一帧重试口径，ECS-7 §5）——由 ScopedEcs 析构
    // 经 Shutdown 清空（残留记 Warn，父 §4.4）；本用例不再二次 Execute（避免
    // consecutiveOom 累积触发 Fatal 路径——该路径见 trap 段单独覆盖）。
}

// =============================================================================
// 锚 7：ComputeLayout 边界——单组件占满 16KB（maxRows=1）/ isTag 零 stride /
//       组合布局超 16KB 失败（不静默拆列）/ 列数超 256 上限
// =============================================================================
TEST_CASE("ecs ComputeLayout 边界：16KB 占满 / isTag 零 stride / 超限失败（锚7）", "[ecs][chunk]") {
    // 单组件占满 16KB：maxRows == 1（payload 预算 = 16384 - 32 = 16352B）
    {
        const ColumnSpec cols[] = {{7, 16344, 8}};
        auto r = ComputeLayout(Span<const ColumnSpec>{cols, 1});
        REQUIRE(r.IsOk());
        CHECK(r.value.maxRows == 1);
        CHECK(r.value.columnCount == 2); // 实体契约列 + 1 组件列
        // 列起始对齐组件 align；总占用恰达 payload 预算（占满口径）
        u32 lastBegin = 0;
        u16 lastStride = 0;
        for (u32 c = 0; c < r.value.columnCount; ++c) {
            lastBegin = r.value.offsets[c];
            lastStride = r.value.strides[c];
        }
        CHECK(lastBegin + static_cast<u32>(lastStride) * r.value.maxRows == kChunkPayloadBytes);
    }
    // 两行即超：同规格组件两列 → 布局失败（lo==0 路径）
    {
        const ColumnSpec cols[] = {{5, 16344, 8}, {6, 16344, 8}};
        auto r = ComputeLayout(Span<const ColumnSpec>{cols, 2});
        CHECK(r.error == kErrorEcsInvalidComponentLayout);
    }
    // isTag 零 stride 退化：size=0 列占零数据面（stride==0），行数由实体列决定
    {
        const ColumnSpec cols[] = {{9, 0, 1}};
        auto r = ComputeLayout(Span<const ColumnSpec>{cols, 1});
        REQUIRE(r.IsOk());
        bool foundTag = false;
        for (u32 c = 0; c < r.value.columnCount; ++c) {
            if (r.value.keys[c] == 9) {
                foundTag = true;
                CHECK(r.value.strides[c] == 0);
            }
        }
        CHECK(foundTag);
        CHECK(r.value.maxRows == kChunkPayloadBytes / sizeof(Entity)); // 2044
    }
    // 列数超 256 上限 → 0002（ComponentIdSet 位宽联动口径）
    {
        ColumnSpec cols[257];
        for (u32 i = 0; i < 257; ++i) {
            cols[i] = ColumnSpec{static_cast<u16>(i), 1, 1};
        }
        auto r = ComputeLayout(Span<const ColumnSpec>{cols, 257});
        CHECK(r.error == kErrorEcsInvalidComponentLayout);
    }
}

// =============================================================================
// 锚 5：读写集声明层校验（ECS-8 ValidateStartup，v1.2 边界表）——
//       未注册 ID → 0003 / 空读写集+单例访问 → 0003 / 同单例读写 → 0003 /
//       无冲突划分 / 闭包相交 → 同串行组 + 冲突对诊断 / 零系统合法
// （ECS::Init 编排层 0003 触发不可达 = DEF-1；访问级漏声明 DEBUG 观测 → trap 段）
// =============================================================================
TEST_CASE("ecs 读写集声明层校验 0003 + 串行组划分（锚5，ECS-8 §8）", "[ecs][validator]") {
    ScopedEcs guard;
    const ComponentId pid = Reg<EcP10>("ecs.t10.P");
    const ComponentId vid = Reg<EcV10>("ecs.t10.V");
    const WorldSingletonId sid = Reg<EcSig10>("ecs.t10.Sig");

    // 未注册组件 ID 探针（注册表位图恒可判定；从高位区找一个未占用值）
    ComponentId unregistered = 0;
    for (u32 cand = 65535; cand > 0; --cand) {
        if (!engine::ecs::IsRegistered(static_cast<ComponentId>(cand))) {
            unregistered = static_cast<ComponentId>(cand);
            break;
        }
    }
    REQUIRE(unregistered != 0);

    // ① read 引用未注册 ID → 0003
    {
        SystemDecl d{};
        d.systemId = SystemId{1};
        d.read = Span<const ComponentId>{&unregistered, 1};
        ValidationReport rep = ValidateStartup(Span<const SystemDecl>{&d, 1});
        CHECK(rep.verdict.error == kErrorEcsWriterSetIncomplete);
        ValidatorFreeReport(rep);
    }
    // ② 读写集为空但声明了单例访问（单例漏纳入）→ 0003
    {
        SystemDecl d{};
        d.systemId = SystemId{2};
        d.singletonWrite = Span<const WorldSingletonId>{&sid, 1};
        ValidationReport rep = ValidateStartup(Span<const SystemDecl>{&d, 1});
        CHECK(rep.verdict.error == kErrorEcsWriterSetIncomplete);
        ValidatorFreeReport(rep);
    }
    // ③ 同单例同时声明读+写（声明冲突）→ 0003
    {
        SystemDecl d{};
        d.systemId = SystemId{3};
        d.read = Span<const ComponentId>{&pid, 1};
        d.singletonRead = Span<const WorldSingletonId>{&sid, 1};
        d.singletonWrite = Span<const WorldSingletonId>{&sid, 1};
        ValidationReport rep = ValidateStartup(Span<const SystemDecl>{&d, 1});
        CHECK(rep.verdict.error == kErrorEcsWriterSetIncomplete);
        ValidatorFreeReport(rep);
    }
    // ④ 空 systemId（声明结构非法）→ 0003
    {
        SystemDecl d{};
        d.read = Span<const ComponentId>{&pid, 1};
        ValidationReport rep = ValidateStartup(Span<const SystemDecl>{&d, 1});
        CHECK(rep.verdict.error == kErrorEcsWriterSetIncomplete);
        ValidatorFreeReport(rep);
    }
    // 正常：无冲突系统集 → 各自独立串行组（读写集闭包不相交）
    {
        SystemDecl a{};
        a.systemId = SystemId{10};
        a.write = Span<const ComponentId>{&pid, 1};
        SystemDecl b{};
        b.systemId = SystemId{11};
        b.read = Span<const ComponentId>{&vid, 1};
        const SystemDecl decls[] = {a, b};
        ValidationReport rep = ValidateStartup(Span<const SystemDecl>{decls, 2});
        REQUIRE(rep.IsOk());
        CHECK(rep.groupCount == 2);
        CHECK(rep.flatCount == 2);
        ValidatorFreeReport(rep);
    }
    // 写-读闭包相交 → 同串行组 + 冲突对诊断（F8-5 全量收集口径）
    {
        SystemDecl a{};
        a.systemId = SystemId{20};
        a.write = Span<const ComponentId>{&pid, 1};
        SystemDecl b{};
        b.systemId = SystemId{21};
        b.read = Span<const ComponentId>{&pid, 1};
        SystemDecl c{};
        c.systemId = SystemId{22};
        c.read = Span<const ComponentId>{&vid, 1};
        const SystemDecl decls[] = {a, b, c};
        ValidationReport rep = ValidateStartup(Span<const SystemDecl>{decls, 3});
        REQUIRE(rep.IsOk());
        CHECK(rep.groupCount == 2); // {a,b} 同组，{c} 独立
        CHECK(rep.pairCount == 1);
        REQUIRE(rep.pairs != nullptr);
        CHECK(((rep.pairs[0].a == SystemId{20} && rep.pairs[0].b == SystemId{21}) ||
               (rep.pairs[0].a == SystemId{21} && rep.pairs[0].b == SystemId{20})));
        ValidatorFreeReport(rep);
    }
    // 边界：零系统 → 合法空结论
    {
        ValidationReport rep = ValidateStartup(Span<const SystemDecl>{});
        CHECK(rep.IsOk());
        CHECK(rep.groupCount == 0);
        ValidatorFreeReport(rep);
    }
}

// =============================================================================
// 锚 8：调度三阶段分组 + 写冲突串行序 + 串行执行无交叠
// （DEF-1 绕行：手动 FinalizeValidation；DEBUG 随机序口径见注记-1）
// =============================================================================
TEST_CASE("ecs 调度：三阶段分组 + 写冲突串行序 + 无交叠执行（锚8，ECS-9 §8）", "[ecs][scheduler]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    const ComponentId wId = Reg<EcW11>("ecs.t11.W");
    Reg<EcP11>("ecs.t11.P");

    QueryDesc qd{}; // 空过滤 = 匹配全部（Update 不访问组件面）
    QueryId qAll{};
    REQUIRE(w.RegisterQuery(qd).TryUnwrap(qAll) == kErrorOk);

    g_sched.Reset();
    auto reg = [&](const char* name, SystemStage stage, u16 order, SystemDesc::UpdateFn fn) {
        SystemDesc d{};
        d.name = name;
        d.query = qAll;
        d.stage = stage;
        d.order = order;
        d.update = fn;
        return w.RegisterSystem(d);
    };
    // 阶段分布：PrePhysics×1 / PostPhysics×3（含写冲突对 D/E）/ PreRender×1
    REQUIRE(reg("pre", SystemStage::PrePhysics, 0, UPrePhysics).IsOk());
    REQUIRE(reg("postB", SystemStage::PostPhysics, 0, UPostB).IsOk());
    {
        SystemDesc d{};
        d.name = "writeD";
        d.query = qAll;
        d.stage = SystemStage::PostPhysics;
        d.order = 1;
        d.decl.write = Span<const ComponentId>{&wId, 1};
        d.update = UWriteD;
        REQUIRE(w.RegisterSystem(d).IsOk());
    }
    {
        SystemDesc d{};
        d.name = "writeE";
        d.query = qAll;
        d.stage = SystemStage::PostPhysics;
        d.order = 2;
        d.decl.write = Span<const ComponentId>{&wId, 1};
        d.update = UWriteE;
        REQUIRE(w.RegisterSystem(d).IsOk());
    }
    REQUIRE(reg("render", SystemStage::PreRender, 0, UPreRender).IsOk());

    // 重名注册失败（ECS-9 §5：启动期查重，Result 路径可达——无 KASSERT）
    {
        SystemDesc dup{};
        dup.name = "pre";
        dup.query = qAll;
        dup.update = UPrePhysics;
        CHECK(w.RegisterSystem(dup).error == kErrorEcsDuplicateName);
    }

    FinalizeValidationForTest(w); // DEF-1 绕行（ECS::Init 补上编排后为 no-op）

    // 写冲突对同串行组（串行化结论消费口径：ECS-8 闭包相交 → 同组）
    {
        auto* state = static_cast<WorldState*>(detail::WorldAccess::State(w));
        const SystemEntry* es = state->scheduler.Entries();
        const u32 n = state->scheduler.Count();
        REQUIRE(n == 5);
        u32 gD = 0xFFFFFFFFu;
        u32 gE = 0xFFFFFFFFu;
        u32 gB = 0xFFFFFFFFu;
        for (u32 i = 0; i < n; ++i) {
            if (es[i].desc.name == "writeD") {
                gD = es[i].serialGroup;
            }
            if (es[i].desc.name == "writeE") {
                gE = es[i].serialGroup;
            }
            if (es[i].desc.name == "postB") {
                gB = es[i].serialGroup;
            }
        }
        CHECK(gD == gE);       // 写-写相交 → 同串行组
        CHECK(gB != gD);       // 不相交系统不同组（独立组）
    }

    // 三阶段分组执行：每阶段恰好本阶段系统各一次，跨阶段不泄漏
    w.RunSystems(SystemStage::PrePhysics, MakeFt(1));
    CHECK(g_sched.Count("begin:pre") == 1);
    CHECK(g_sched.Count("begin:postB") == 0);
    CHECK(g_sched.Count("begin:writeD") == 0);
    CHECK(g_sched.Count("begin:writeE") == 0);
    CHECK(g_sched.Count("begin:render") == 0);

    w.RunSystems(SystemStage::PostPhysics, MakeFt(2));
    CHECK(g_sched.Count("begin:pre") == 1); // 不重复执行
    CHECK(g_sched.Count("begin:postB") == 1);
    CHECK(g_sched.Count("begin:writeD") == 1);
    CHECK(g_sched.Count("begin:writeE") == 1);
    CHECK(g_sched.Count("begin:render") == 0);

    w.RunSystems(SystemStage::PreRender, MakeFt(3));
    CHECK(g_sched.Count("begin:render") == 1);
    CHECK(g_sched.Count("begin:pre") == 1);
    CHECK(g_sched.Count("begin:postB") == 1);

    // v1 按序串行：任意时刻在执行的系统数 ≤ 1（写冲突对不并发）
    CHECK(g_sched.maxActive.load() == 1);

#if defined(NDEBUG)
    // RELEASE（随机序编译剔除）：组内按 order 固化序——写冲突对 D(order1) 先于
    // E(order2)。组间序随并查组号发现序（实现 internal），不跨组断言（注记-1）。
    {
        std::lock_guard<std::mutex> lk(g_sched.mu);
        auto posD = std::find(g_sched.log.begin(), g_sched.log.end(), "begin:writeD");
        auto posE = std::find(g_sched.log.begin(), g_sched.log.end(), "begin:writeE");
        REQUIRE(posD != g_sched.log.end());
        REQUIRE(posE != g_sched.log.end());
        CHECK(posD < posE);
    }
#endif
}

// =============================================================================
// 锚 9：EcsStats 一致性（统计 vs 实际）+ 帧末归零口径（跨帧不累积）
// =============================================================================
TEST_CASE("ecs EcsStats 一致性 + 帧末归零（锚9，ECS-10 §8）", "[ecs][stats]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    Reg<EcP12>("ecs.t12.P");
    auto* state = static_cast<WorldState*>(detail::WorldAccess::State(w));
    REQUIRE(state != nullptr);

    // 帧末快照口径：首次 EndFrame 前 QueryStats 为 Init 零快照
    CHECK(w.QueryStats().structuralChangesThisFrame == 0);

    std::vector<Entity> es(5);
    for (u32 i = 0; i < 5; ++i) {
        es[i] = w.Create();
    }
    for (u32 i = 0; i < 3; ++i) {
        REQUIRE(w.Add(es[i], EcP12{i * 7u}) == kErrorOk);
    }
    REQUIRE(w.ExecuteCommands().IsOk()); // applied = 5 Create + 3 Add = 8
    w.EndFrame();

    EcsStats s = w.QueryStats();
    CHECK(s.entityCount == 5);
    CHECK(s.structuralChangesThisFrame == 8); // 与 flush 执行命令数一致
    CHECK(s.archetypeCount == state->archetypes.Count());
    CHECK(s.chunkCount == state->archetypes.TotalChunkCount());

    // 帧末归零：空 flush + EndFrame → 结构变更计数不跨帧累积
    REQUIRE(w.ExecuteCommands().IsOk());
    w.EndFrame();
    CHECK(w.QueryStats().structuralChangesThisFrame == 0);
    CHECK(w.QueryStats().entityCount == 5);

    // 一致性 vs 实际：Destroy 2 → entityCount 与存活句柄实数一致
    REQUIRE(w.Destroy(es[0]) == kErrorOk);
    REQUIRE(w.Destroy(es[1]) == kErrorOk);
    REQUIRE(w.ExecuteCommands().IsOk());
    w.EndFrame();
    s = w.QueryStats();
    CHECK(s.entityCount == 3);
    CHECK(s.structuralChangesThisFrame == 2);
    u32 alive = 0;
    for (const Entity e : es) {
        alive += w.IsAlive(e) ? 1u : 0u;
    }
    CHECK(s.entityCount == alive); // 统计 vs 实际逐实体对账
}

// =============================================================================
// 锚 6：QueryView 有效性——构造时未过期 / 结构变更 flush 后 IsExpired /
//       重建视图恢复可用（DEBUG ChunkCount 断言分支 → trap 段；RELEASE 空视图
//       口径由后端 QueryViewChunkCountImpl 恒等覆盖）
// =============================================================================
TEST_CASE("ecs QueryView 过期检测与重建（锚6，ECS-6 §8）", "[ecs][query]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    const ComponentId pid = Reg<EcP13>("ecs.t13.P");
    auto* state = static_cast<WorldState*>(detail::WorldAccess::State(w));
    REQUIRE(state != nullptr);

    Entity e1 = w.Create();
    REQUIRE(w.Add(e1, EcP13{1.0f, 2.0f}) == kErrorOk);
    REQUIRE(w.ExecuteCommands().IsOk());

    QueryDesc qd{};
    qd.with = Span<const ComponentId>{&pid, 1};
    QueryId q{};
    REQUIRE(w.RegisterQuery(qd).TryUnwrap(q) == kErrorOk);
    WorldView wv = detail::WorldViewAccess::Make(reinterpret_cast<u64>(state));

    QueryView view = wv.Query(q);
    REQUIRE(!view.IsExpired());
    CHECK(view.ChunkCount() == 1);
    u32 rows = 0;
    view.ForEachChunk([&](ChunkView chunk) { rows += chunk.RowCount(); });
    CHECK(rows == 1);

    // 结构变更 flush → 纪元递增 → 旧视图过期（ECS-6 §2.3 过期契约）
    Entity e2 = w.Create();
    REQUIRE(w.ExecuteCommands().IsOk());
    CHECK(view.IsExpired());

    // 过期后端口径（RELEASE 空视图语义恒等路径；DEBUG 下 ChunkCount() 断言
    // 拦截的正是该状态——trap 段覆盖断言分支）
    const StructureEpoch stale = detail::QueryCurrentEpochImpl() - 1;
    CHECK(detail::QueryViewChunkCountImpl(0, stale) == 0);

    // 重建视图恢复可用（新纪元快照）
    QueryView view2 = wv.Query(q);
    CHECK(!view2.IsExpired());
    CHECK(view2.ChunkCount() == 1); // e2 无 P 组件 → 仍 1 chunk
    rows = 0;
    view2.ForEachChunk([&](ChunkView chunk) { rows += chunk.RowCount(); });
    CHECK(rows == 1);
}

// =============================================================================
// 并发竞态（角色强制项）：多线程只读 IsAlive/Has/Get 与单线程基线全等
// （ECS-2 §8「多 Job 并发 Locate/IsAlive 只读正确性」+ ECS-6 §8 并发行；
//  结构变更仅 [Game]，读侧 [Any] 无锁读口径——不在读侧并发 flush）
// =============================================================================
TEST_CASE("ecs 并发：多线程只读 IsAlive/Has/Get 与单线程一致（ECS-2/6 §8）", "[ecs][concurrent]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    Reg<EcPC14>("ecs.t14.P");

    constexpr u32 kEntities = 256;
    std::vector<Entity> es(kEntities);
    for (u32 i = 0; i < kEntities; ++i) {
        es[i] = w.Create();
        if (i % 3 != 0) {
            REQUIRE(w.Add(es[i], EcPC14{i}) == kErrorOk);
        }
    }
    REQUIRE(w.ExecuteCommands().IsOk());

    // 单线程基线
    std::vector<u8> baseline(kEntities);
    for (u32 i = 0; i < kEntities; ++i) {
        const bool alive = w.IsAlive(es[i]);
        const bool has = w.Has<EcPC14>(es[i]);
        const u32 v = has ? w.Get<EcPC14>(es[i])->v : 0u;
        baseline[i] = static_cast<u8>((alive ? 1u : 0u) | (has ? 2u : 0u) | (v == i ? 4u : 0u));
    }

    // 4 线程并行只读（有界循环 + join；无轮询等待点）
    constexpr u32 kThreads = 4;
    constexpr u32 kIters = 400;
    std::vector<std::vector<u8>> parallel(kThreads, std::vector<u8>(kEntities));
    {
        std::vector<std::thread> workers;
        for (u32 t = 0; t < kThreads; ++t) {
            workers.emplace_back([&, t] {
                for (u32 it = 0; it < kIters; ++it) {
                    const u32 i = (it * 131u + t * 977u) % kEntities;
                    const bool alive = w.IsAlive(es[i]);
                    const bool has = w.Has<EcPC14>(es[i]);
                    const u32 v = has ? w.Get<EcPC14>(es[i])->v : 0u;
                    parallel[t][i] = static_cast<u8>((alive ? 1u : 0u) | (has ? 2u : 0u) |
                                                     (v == i ? 4u : 0u));
                }
            });
        }
        for (auto& th : workers) {
            th.join();
        }
    }
    for (u32 t = 0; t < kThreads; ++t) {
        for (u32 i = 0; i < kEntities; ++i) {
            CAPTURE(t, i);
            CHECK(parallel[t][i] == baseline[i]); // 无锁读与单线程全等（无撕裂）
        }
    }
}

// =============================================================================
// DEBUG 断言陷阱段（DEBUG-only，RELEASE 跳过方式见文件头注释）：
// 默认不编译；单独 TU + -DECS_TEST_ASSERT_TRAP + 不定义 NDEBUG 编译，
// 逐用例名过滤运行（abort 终止进程，退出码 134 / 信号 -6 = 通过）。
// =============================================================================
#if defined(ECS_TEST_ASSERT_TRAP)

TEST_CASE("trap: ecs 双 Init 拒绝（锚1，ECS-1 §8 异常行）", "[ecs][trap]") {
    REQUIRE(ECS::Init().IsOk());
    (void)ECS::Init(); // KASSERT 双 Init 拒绝 → abort
    FAIL("不应到达：ECS::Init 重复调用应断言终止");
}

TEST_CASE("trap: ecs 重名组件注册 0001 DEBUG 快速反馈（锚1，DEF-3）", "[ecs][trap]") {
    ScopedEcs guard;
    Reg<EcDupT>("ecs.td01.Dup");
    (void)RegisterComponent<EcDupT>("ecs.td01.Dup"); // KASSERT（先于 0001 Result）→ abort
    FAIL("不应到达：重复组件注册应断言终止（0001 快速反馈）");
}

TEST_CASE("trap: ecs QueryView 过期 ChunkCount DEBUG 断言（锚6，ECS-6 §8 异常行）", "[ecs][trap]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    const ComponentId pid = Reg<EcPV>("ecs.td02.P");
    Entity e = w.Create();
    REQUIRE(w.Add(e, EcPV{1u}) == kErrorOk);
    REQUIRE(w.ExecuteCommands().IsOk());
    QueryDesc qd{};
    qd.with = Span<const ComponentId>{&pid, 1};
    QueryId q{};
    REQUIRE(w.RegisterQuery(qd).TryUnwrap(q) == kErrorOk);
    auto* state = static_cast<WorldState*>(detail::WorldAccess::State(w));
    WorldView wv = detail::WorldViewAccess::Make(reinterpret_cast<u64>(state));
    QueryView view = wv.Query(q);
    REQUIRE(!view.IsExpired());
    REQUIRE(w.Create().IsValid());
    REQUIRE(w.ExecuteCommands().IsOk()); // 结构变更 flush → 视图过期
    CHECK(view.IsExpired());
    (void)view.ChunkCount(); // DEBUG 断言：QueryView 过期使用 → abort
    FAIL("不应到达：过期 QueryView::ChunkCount 应断言终止");
}

TEST_CASE("trap: ecs 帧末残留未 flush 命令 DEBUG 断言（ECS-7 §4.2/§8 异常行）", "[ecs][trap]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    Entity e = w.Create();
    Reg<EcPR>("ecs.td03.P");
    REQUIRE(w.Add(e, EcPR{1u}) == kErrorOk); // 入队不 flush
    w.EndFrame();                             // CmdBufferDebugAssertDrained → abort
    FAIL("不应到达：帧末残留未 flush 结构变更应断言终止（ECS-R04）");
}

TEST_CASE("trap: ecs 访问级漏声明 DEBUG 观测断言（锚5，ECS-8 §2.6/§8 异常行）", "[ecs][trap]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    const ComponentId aId = Reg<EcRA>("ecs.td04.A");
    const ComponentId bId = Reg<EcRB>("ecs.td04.B");
    Entity e = w.Create();
    REQUIRE(w.Add(e, EcRA{1u}) == kErrorOk);
    REQUIRE(w.Add(e, EcRB{2u}) == kErrorOk);
    REQUIRE(w.ExecuteCommands().IsOk());

    QueryDesc qd{};
    ComponentId withBoth[2] = {aId, bId};
    qd.with = Span<const ComponentId>{withBoth, 2}; // 匹配含 A+B 的 chunk
    QueryId q{};
    REQUIRE(w.RegisterQuery(qd).TryUnwrap(q) == kErrorOk);

    // 系统声明 read=[A]，Update 内经 QueryView 访问未声明的 B → 观测断言
    SystemDesc d{};
    d.name = "undeclared-access";
    d.query = q;
    d.decl.read = Span<const ComponentId>{&aId, 1};
    d.update = +[](WorldView, QueryView view, const engine::core::FrameTime&) {
        view.ForEachChunk([](ChunkView chunk) {
            // B 未声明于 read/write → ObserveRwsetAccess 断言（ECS-R05 v1.6）
            (void)chunk.FieldRead<EcRB>(ComponentTraits<EcRB>::kId);
        });
    };
    REQUIRE(w.RegisterSystem(d).IsOk());
    FinalizeValidationForTest(w); // DEF-1 绕行
    w.RunSystems(SystemStage::PostPhysics, MakeFt(1));
    FAIL("不应到达：访问未声明组件应触发 DEBUG 观测断言");
}

TEST_CASE("trap: ecs 连续 3 次 flush 失败 Fatal 终止（ECS-7 §5/§8 事务行）", "[ecs][trap]") {
    ScopedEcs guard;
    World& w = ECS::GetWorld();
    Reg<EcOA>("ecs.td05.A");
    Reg<EcOB>("ecs.td05.B");
    EcOA a{};
    FillPattern(a.bytes, sizeof(a.bytes), 0x3C);
    Entity e = w.Create();
    REQUIRE(w.Add(e, a) == kErrorOk);
    REQUIRE(w.ExecuteCommands().IsOk()); // {A} archetype 建立
    EcOB b{};
    FillPattern(b.bytes, sizeof(b.bytes), 0xB5);
    REQUIRE(w.Add(e, b) == kErrorOk); // {A,B} 布局 >16KB → 确定性失败命令
    CHECK(w.ExecuteCommands().IsErr()); // 第 1 次失败（consecutiveOom=1，命令保留）
    CHECK(w.ExecuteCommands().IsErr()); // 第 2 次失败（consecutiveOom=2）
    (void)w.ExecuteCommands();          // 第 3 次 → Fatal 日志 → abort
    FAIL("不应到达：连续 3 次 flush 失败应 Fatal 终止进程");
}

TEST_CASE("trap: ecs Shutdown 后 RunSystems DEBUG 拒绝（锚8，ECS-9 §5，DEF-2）", "[ecs][trap]") {
    REQUIRE(ECS::Init().IsOk());
    ECS::Shutdown();
    // DEBUG 实际口径：门面 DebugCheckGame 断言终止（RELEASE = 空操作 + Warn，
    // scheduler.cpp:196-198；详设「安全拒绝路径」仅 RELEASE 成立——见 DEF-2）
    ECS::GetWorld().RunSystems(SystemStage::PostPhysics, MakeFt(1));
    FAIL("不应到达：Shutdown 后 RunSystems 在 DEBUG 应断言终止");
}

#endif // ECS_TEST_ASSERT_TRAP
