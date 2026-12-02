// =============================================================================
// Scene S-3 Prefab（prefab）· 单元测试（test_prefab.cpp）
// 依据：docs/scene/prefab_detailed_design.md §8 单元测试清单（权威，逐条覆盖）
// 被测面：include/scene/prefab.hpp 公共契约（InstantiatePrefab /
//       CreatePrefabFromEntities / PrefabHandle / kErrorSceneNotReady）
// harness 风格：同构 tests/scene/test_level_ops.cpp（ScopedEcs 守卫 / --order decl /
//       组件名全局唯一 / 注册一次性幂等守卫 / 4 空格缩进）
// 替身 TU 口径：Asset 真实实现未落盘（asset.h 冻结契约先行，src/asset 无 asset TU）
//       ——本文件承载 Asset 缺口的四件替身（交付报告偏差注记⑥ 唯一接驳位）：
//         ① asset::GetLoadState 模板定义（可控 LoadState 注入；LevelIR/
//            LevelResource 两处特化 = prefab.cpp/instantiate.cpp 链接闭包）
//         ② asset::SubmitRefDeltas 定义（批次观察）
//         ③ 缝 A asset::ReadPrefabRecordPayload（Prefab 记录载荷读出，代际校验 +
//            失败注入）
//         ④ 缝 B asset::RegisterPrefabRecord（运行时注册，失败注入 + 批次观察）
//       载荷驱动（返修单 #3，M6 容器定案 v2）：payload 统一经
//       CreatePrefabFromEntities 公共面产出 v2 包裹容器（loader 生产编排口径）——
//       v1 裸 SerializeLevel 文档驱动（SaveText/RegisterPrefabText）已弃用删除；
//       空 Prefab（0 成员容器）因 Create 空集拒绝契约不可经公共面产出，由
//       BuildEmptyContainer 按 BuildPrefabContainer 同构镜像经 codec.hpp 公共
//       设施替身构造（登记-7）。
//       Asset 模块交付后：移除本替身段、编译命令追加 src/asset/*.cpp 真实 TU。
//
// ============================ 运行说明（强制） ==============================
// 1. 顺序约束：ECS 单实例生命周期为进程级全局 + 组件注册表/替身载荷注册表进程级
//    保留——必须 --order decl 声明序运行，每用例自持 Init/Shutdown（ScopedEcs
//    守卫）+ 用例内自建自毁（陷阱清单 #10）；EnsureRegistered() 幂等守卫适配
//    整进程/逐用例（--per-case）两种口径。
// 2. 时间限制（强制）：全部执行经 tools/run_test.sh 限时；并发/压力循环一律
//    steady_clock 截止时间退出，无无限阻塞等待；任何 TIMEOUT 视为测试失败：
//      tools/run_test.sh ./test_prefab --order decl      # 整进程 60s
//      tools/run_test.sh ./test_prefab --per-case        # 逐用例 30s
// 3. 压力分档（v1.10）：[stress] 用例规模 = 文件内常量 STRESS_SCALE（调试档千级，
//    -DSTRESS_FULL 切全量档）；快闸门跑调试档，终局全闸门 -DSTRESS_FULL 跑全量。
//
// ============================ 编译命令（主会话执行） =========================
// 派发契约命令（须补链实现 TU——含被测叶与全部依赖叶，与
//   tests/scene/test_level_ops.cpp 头注编译命令同口径；math header-only；
//   Asset 无实现 TU——四件替身由本文件承载，见文件头替身 TU 口径）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/scene/test_prefab.cpp \
//     src/scene/*.cpp src/ecs/*.cpp src/core/*.cpp src/core/*/*.cpp \
//     -o test_prefab
//
// 主会话闸门命令：
//   python3 tools/gate.py fast scene/prefab   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full scene/prefab   # 全闸门：DEBUG+RELEASE+trap 三态并行
//
// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常①扁平实例化正确性（实体数/组件/层级与 Prefab 数据对账）→ t02
// 正常②CreatePrefabFromEntities 往返全等 → t03（单根全等 + 多根文档首根语义）
// 正常③根实体 TransformPayload 应用正确（Remove→Add 覆盖序）→ t02/t03
// 边界：空 Prefab（0 实体 0 命令 Ok(Null)——v2 0 成员容器替身构造，登记-7b）→
//   t04；输入 span 空集拒绝 → t04；
//   嵌套深度 64/65 边界（防护生效，64 通过 65 拒绝）→ t06；重复实例化同 Prefab
//   （多实例共存）→ t04
// 异常：Prefab NotReady 即返（0x0008_0001，先于缝 A 读出）→ t05；嵌套超深 →
//   InvalidParam（告警面行为级）→ t06；悬垂输入实体集合整体拒绝（不部分生成）→
//   t05；Asset 注册失败无半成品句柄 → t05；追加面：非法句柄（Null）→ t05、
//   悬垂代际句柄 → t05、缝 A 读出失败透传 → t05；RootSet 单例未物化显式失败
//   （偏差注记③口径）→ SKIP 注记口径（物化态进程级不可逆，进程内不可验证——
//   返修单 #1(一)/登记-6a，gate/独立构建承接）
// 并发：[Game] 单线程口径（主线程唯一写入者，THR-R02 行为面）→ t07；
//   CreatePrefabFromEntities 与 [Any] 查询并发的代际句柄安全 → t07
// 合规：零 Renderer/RAHI/Physics/Editor/App 符号（X08）→ t01 编译期锚定（include
//   面白名单 + 镜像 static_assert）；全仓符号 grep 扫描由主会话闸门执行
//   （test_scene_hierarchy t07 先例）；禁覆盖 patch/嵌套实例提前实现（S-ARB-2
//   冻结口径扫描）→ 闸门 grep（测试内锚定：公共面仅两冻结函数 + t01 类型恒等）
// 压力分档：[stress] 实例化/销毁千级循环稳态（实体/根集/注册守恒）→ t08
//
// ================== 缺陷/口径登记（比对设计契约 vs 实现） ====================
// 比对结论：零缺陷——实现行为与冻结契约逐条一致（错误码/即返口径/空 Prefab/
//   集合整体拒绝/注册失败无半成品/深度防护 64/65 全部对账通过）。
// 登记-1（替身 TU 口径，非缺陷）：Asset 四件替身语义 = 冻结契约最小仿真
//   （core::Handle 代际校验 + 显式失败注入 + 批次观察计数）；Asset 模块交付后
//   须移除并改链真实 TU（编译命令追加 src/asset/*.cpp），否则替身观测面与真实
//   注册表行为可能漂移——登记为集成期必办项。
// 登记-2（低风险·建议 DEBUG 观测锚点）：「嵌套超深 → InvalidParam + 告警」的
//   告警面（prefab.cpp core::Log(LogLevel::Warn)）无公共计数锚点——本测试行为级
//   验证（返回 InvalidParam，且告警不改变失败语义）。如需计数断言，建议仿
//   scene_hierarchy DebugDanglingSkipCount 先例提供 DEBUG 锚点。
// 登记-3（口径注记·非缺陷）：「实例化未产出根实体」分支（prefab.cpp
//   ：275-278 "载荷文档结构异常"）经公共面不可达——DeserializeLevel 两遍式校验
//   保证非空载荷至少产出 1 根（level_ops t08 空树 Ok(0) 口径仅在载荷为空串时
//   走 Ok(Null) 早退，详设 §8 空 Prefab 边界）。该防御分支留待 S-6 编排故障注入。
// 登记-4（口径注记·非缺陷）：CreatePrefabFromEntities 的 commands 参数为
//   v1-frozen 签名承载、M6 不消费（交付报告偏差注记⑧）——无 pending-count 公共
//   观测面，本测试以零结构变更行为级锚定（调用后实体/根集不变）。
// 登记-5（口径注记·非缺陷）：多根 Prefab 实例化时传入 TransformPayload 仅应用
//   于返回根（首文档根，prefab.cpp ：284-285），其余根保留数据自带变换——详设
//   §2「根实体应用传入 TransformPayload」单数语义的 M6 口径，测试按此对账。
// 登记-6（返修单 #1 · 2026-12-02 测试侧修整记录，实现零返修项；断言语义均不放宽）：
//   (a) t04「RootSet 未物化 → InvalidParam」子断言改 SKIP 注记口径——RootSet
//       单例一经物化即进程级不可逆（ECS-7 SingletonAdd 伪实体无拆除面），
//       「未物化」= 进程首次使用前一次性态，顺序执行/随机序均不可进程内验证；
//       gate/独立构建承接；【移除条件】S-6 编排故障注入面落地后恢复该断言。
//   (b) payloads 绝对断言改基线差值口径（t08 收口 + t04 空集段——返修单 #1(二)/
//       #2(一)）——载荷注册表追加式不收缩（登记-1 设计注记），前序用例/前序子段
//       累计使绝对值断言顺序敏感。
//   (c) ResetStubs 补全复位面（payloads/gens 可清面清空；跨用例句柄不复用）+
//       每用例开头复位后断言 stub 全零态（state/failRegister/failRead 注入残留
//       曾在顺序跑污染后续用例实例化路径——防回灌收口）。
// 登记-7（返修单 #3 · 2026-12-02 M6 容器定案 v2 适配，替身侧改造）：
//   (a) 载荷驱动改造：RegisterPrefabText(SaveText(...)) 裸文档链弃用删除 →
//       RegisterPrefabFromTree 经 CreatePrefabFromEntities 公共面产出 v2 包裹
//       容器（版本头 + root 壳树 + member/data 块，S-6 loader 生产编排口径）；
//       t02/t04/t05/t07/t08 全部调用点迁移。对账断言本就以"实体/变换/Guid 位
//       对账"承载（v1 即如此），语义等价无迁移损失；t03 往返链原生走 Create 面，
//       v2 下自然成立。
//   (b) 空 Prefab 载荷形态：0 成员容器（版本头 + 空 root 壳树 → prefab.cpp
//       members==0 → Ok(Null)）——Create 公共面因空集拒绝（契约行为）不可达，
//       BuildEmptyContainer 按 BuildPrefabContainer 同构镜像经 codec.hpp 公共
//       设施替身构造（该构造为替身唯一非公共面 payload 产出口，已在此登记）。
//   (c) 语义迁移增量：原裸文档驱动面迁移为负向防护用例（t05「v2 容器格式防护」
//       ——裸 Scene 文档载荷 → InvalidParam，prefab.cpp:204-209 静默吞防护）。
//   (d) 注入目标映射自查完成：failRegister = Create 面缝 B；failRead/悬垂代际 =
//       Instantiate 面缝 A；NotReady 4 态 = LoadState 查询面（t05 头注登记）。
//       t06 深度 65 拒绝现仍在 Create 面（prefab.cpp:309-316），断言位置正确。
// =============================================================================
#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include "asset/asset.h"
#include "scene/codec.hpp"
#include "scene/instantiate.hpp"
#include "scene/prefab.hpp"

namespace ecs = engine::ecs;
namespace scene = engine::scene;
namespace core = engine::core;
namespace asset = engine::asset;
namespace math = engine::math;
using engine::core::u32;
using engine::core::u64;
using engine::core::u8;

// =============================================================================
// 冻结面编译期镜像（比对基准 = 派发提示词内联 §2 契约 + 磁盘契约头）
// =============================================================================
static_assert(scene::kErrorSceneNotReady == 0x0008'0001,
              "错误码镜像：Scene 段 NotReady（唯一定义点 scene_errors.h）");
static_assert(scene::kErrorSceneInvalidParam == 0x0001'0002,
              "错误码镜像：Core 通用段 InvalidParam（scene_hierarchy.h 先例）");
static_assert(std::is_same_v<scene::PrefabHandle, asset::AssetHandle<scene::LevelIR>>,
              "类型恒等：PrefabHandle = Asset 句柄（资源类型 \"Prefab\"，v1-frozen）");
static_assert(std::is_same_v<asset::AssetHandle<scene::LevelIR>, core::Handle<scene::LevelIR>>,
              "类型恒等：AssetHandle<T> = core::Handle<T>（MEM-R04 代际票据）");
static_assert(std::is_trivially_copyable_v<scene::PrefabHandle>,
              "句柄值语义：trivially copyable（asset_handle.h 契约）");
static_assert(sizeof(scene::TransformPayload) == 48 && alignof(scene::TransformPayload) == 16,
              "布局镜像：TransformPayload 48B/16（S-1 冻结面）");
static_assert(sizeof(scene::HierarchyPayload) == 28 && alignof(scene::HierarchyPayload) == 4,
              "布局镜像：HierarchyPayload 28B/4（S1-DEF-1）");
static_assert(scene::kRootSetCapacity == 1024, "RootSet 容量锚定 1024");

// =============================================================================
// Asset 替身 TU（唯一接驳位；Asset 模块交付后整段移除——见文件头替身 TU 口径）
// =============================================================================
namespace engine::asset {

namespace prefab_stub {

// ---- 替身注册表（载荷持续存活；索引单调递增不收缩，跨用例句柄不碰撞）----------
struct Registry {
    std::vector<std::string> payloads; // index → "Prefab" 记录载荷（文本文档序列）
    std::vector<u32> gens;             // index → 代际（悬垂票据判定依据）
    std::atomic<LoadState> state{LoadState::Unloaded}; // GetLoadState 可控注入
    std::atomic<int> failRegister{0};  // 缝 B 注册失败注入（>0 消耗一次 → OOM）
    std::atomic<int> failRead{0};      // 缝 A 读出失败注入（>0 消耗一次 → OOM）
    std::atomic<int> registerCalls{0}; // 缝 B 批次观察（含失败尝试）
    std::atomic<int> readCalls{0};     // 缝 A 批次观察
    std::vector<RefDelta> submitted;   // SubmitRefDeltas 批次观察
};

Registry& R() {
    static Registry r;
    r.payloads.reserve(4096); // 防重分配（返回 string_view 指向堆缓冲，SSO 亦稳）
    return r;
}

// 链接锚点：显式触发 GetLoadState 两处特化实例化（prefab.cpp→LevelIR /
// instantiate.cpp→LevelResource；本 TU 为该模板唯一定义点）。
void TouchInstantiations() {
    core::Handle<scene::LevelIR> h1{};
    h1.index = 1u;
    h1.generation = 1u;
    (void)GetLoadState(h1);
    core::Handle<scene::LevelResource> h2{};
    h2.index = 1u;
    h2.generation = 1u;
    (void)GetLoadState(h2);
}

} // namespace prefab_stub

// ---- 替身①：GetLoadState（[Any] O(1) 可控注入）------------------------------
template <typename T>
LoadState GetLoadState(AssetHandle<T>) noexcept {
    return asset::prefab_stub::R().state.load(std::memory_order_relaxed);
}

// ---- 替身②：SubmitRefDeltas（[Game] void 契约无失败态；批次观察）------------
void SubmitRefDeltas(std::span<RefDelta> deltas) noexcept {
    for (const RefDelta& d : deltas) {
        asset::prefab_stub::R().submitted.push_back(d);
    }
}

// ---- 替身③：缝 A——Prefab 记录载荷读出（代际校验 + 失败注入）-----------------
core::Result<std::string_view> ReadPrefabRecordPayload(
    AssetHandle<engine::scene::LevelIR> handle) {
    asset::prefab_stub::Registry& r = asset::prefab_stub::R();
    r.readCalls.fetch_add(1, std::memory_order_relaxed);
    if (r.failRead.load(std::memory_order_relaxed) > 0) {
        r.failRead.fetch_sub(1, std::memory_order_relaxed);
        return core::MakeErr<std::string_view>(ecs::kErrorOutOfMemory, "替身注入：缝 A 读出失败");
    }
    if (!handle.IsValid()) {
        return core::MakeErr<std::string_view>(scene::kErrorSceneInvalidParam,
                                               "替身：句柄非法（Null 票据）");
    }
    if (handle.index >= r.payloads.size() || r.gens[handle.index] != handle.generation) {
        return core::MakeErr<std::string_view>(scene::kErrorSceneInvalidParam,
                                               "替身：悬垂票据（代际不匹配/越界）");
    }
    return core::MakeOk<std::string_view>(std::string_view(r.payloads[handle.index]));
}

// ---- 替身④：缝 B——运行时 Prefab 数据注册（载荷所有权移交 + 失败注入）--------
core::Result<AssetHandle<engine::scene::LevelIR>> RegisterPrefabRecord(
    std::string_view payload) {
    asset::prefab_stub::Registry& r = asset::prefab_stub::R();
    r.registerCalls.fetch_add(1, std::memory_order_relaxed);
    if (r.failRegister.load(std::memory_order_relaxed) > 0) {
        r.failRegister.fetch_sub(1, std::memory_order_relaxed);
        return core::MakeErr<AssetHandle<engine::scene::LevelIR>>(
            ecs::kErrorOutOfMemory, "替身注入：Asset 注册失败（OOM）");
    }
    r.payloads.emplace_back(payload);
    r.gens.push_back(1u); // 代际 0 保留 Null 语义（MEM-R04）
    core::Handle<engine::scene::LevelIR> h{};
    h.index = static_cast<u32>(r.payloads.size() - 1);
    h.generation = 1u;
    return core::MakeOk<AssetHandle<engine::scene::LevelIR>>(h);
}

// 主会话直修：显式实例化定义（强制外部链接符号）——-O2 下 TouchInstantiations
// 调用链被内联吸收，隐式实例化符号 internal 化（-g 有 T / -O2 零符号，gate fast
// 链接实证），instantiate.cpp/prefab.cpp 的外部引用无法解析。test_instantiate.cpp
// :203 同款写法先例。
template LoadState GetLoadState<scene::LevelResource>(AssetHandle<scene::LevelResource>) noexcept;
template LoadState GetLoadState<scene::LevelIR>(AssetHandle<scene::LevelIR>) noexcept;

} // namespace engine::asset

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

// ---- 替身状态复位（返修单 #1(三)：复位面补全 + 全零态断言）--------------------
// payloads/gens = 注册表可清面（跨用例句柄不复用——每用例经 ResetStubs 后重建
// 句柄），用例间清空防前序句柄/代际残留；registerCalls/readCalls/state/失败注入
// 计数一律归零。复位后断言全零态：任一非零 = 前序用例复位面缺失（防注入残留
// 回灌污染后续用例——failRegister/failRead/state 残留曾致顺序跑 t03/t06 实例化
// 路径误拒，返修单 #1 取证口径）。
void ResetStubs() {
    asset::prefab_stub::TouchInstantiations(); // 链接锚（两处 GetLoadState 特化）
    asset::prefab_stub::Registry& r = asset::prefab_stub::R();
    r.state.store(asset::LoadState::Unloaded, std::memory_order_relaxed);
    r.failRegister.store(0, std::memory_order_relaxed);
    r.failRead.store(0, std::memory_order_relaxed);
    r.registerCalls.store(0, std::memory_order_relaxed);
    r.readCalls.store(0, std::memory_order_relaxed);
    r.payloads.clear(); // 可清面：跨用例句柄不复用（登记-1 追加式注记的测试侧收口）
    r.gens.clear();
    r.submitted.clear();
    // 全零态断言（每用例开头执行，返修单 #1(三) 验收口径）
    REQUIRE(r.state.load(std::memory_order_relaxed) == asset::LoadState::Unloaded);
    REQUIRE(r.failRegister.load(std::memory_order_relaxed) == 0);
    REQUIRE(r.failRead.load(std::memory_order_relaxed) == 0);
    REQUIRE(r.registerCalls.load(std::memory_order_relaxed) == 0);
    REQUIRE(r.readCalls.load(std::memory_order_relaxed) == 0);
    REQUIRE(r.payloads.empty());
    REQUIRE(r.gens.empty());
    REQUIRE(r.submitted.empty());
}

// ---- 测试组件（Guid 往返用）---------------------------------------------------
struct TestGuidPayload {
    scene::Guid guid;
    core::u32 tag;
};
static_assert(std::is_trivially_copyable_v<TestGuidPayload>, "ECS-R02");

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
    g_regOnce = true;
}

void Flush(ecs::World& world) {
    REQUIRE(world.ExecuteCommands().IsOk());
    // ECS-10 帧末快照口径：entityCount 断言经 EndFrame 取本帧快照（level_ops 先例）
    world.EndFrame();
}

// RootSet 会话内预物化（cb.SingletonAdd(RootSetPayload{}) + Execute——impl 交付
// 报告口径；S-6 SceneInit 编排前置的测试侧等价物）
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
    Flush(world); // 同步点契约：World::Add 只入队不执行，组件生效须 flush
}

void AddGuid(ecs::World& world, ecs::Entity e, const TestGuidPayload& g) {
    REQUIRE(world.Add<TestGuidPayload>(e, g) == core::kErrorOk);
    Flush(world);
}

void SetParentOk(ecs::World& world, ecs::Entity child, ecs::Entity parent) {
    auto cmds = world.Commands();
    REQUIRE(scene::SetParent(child, parent, cmds) == core::kErrorOk);
    Flush(world);
}

void DestroyAll(ecs::World& world, const std::vector<ecs::Entity>& es) {
    auto cmds = world.Commands();
    for (const ecs::Entity e : es) {
        cmds.Destroy(e);
    }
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

// 死根压实（直写 RootSet 单例——level_ops CompactDeadRoots 同口径）
void CompactDeadRoots(ecs::World& world) {
    if (scene::RootSetPayload* rs = world.GetSingleton<scene::RootSetPayload>();
        rs != nullptr) {
        u32 w = 0;
        for (u32 i = 0; i < rs->count; ++i) {
            if (world.IsAlive(rs->roots[i])) {
                rs->roots[w++] = rs->roots[i];
            }
        }
        rs->count = w;
    }
}

// ---- 谓词收敛（REQUIRE 内禁 &&，陷阱清单 #11 同源纪律）------------------------
bool SameXfBits(const scene::TransformPayload& a, const scene::TransformPayload& b) {
    return std::memcmp(&a, &b, sizeof(scene::TransformPayload)) == 0;
}
bool SameGuidBits(const TestGuidPayload& a, const TestGuidPayload& b) {
    return std::memcmp(&a, &b, sizeof(TestGuidPayload)) == 0;
}

// ---- Prefab 载荷生产辅助（返修单 #3：v2 容器定案适配）--------------------------
// v2 载荷 = 单文档包裹容器（版本头 + root 壳树 + member/data 块承载 SerializeLevel
// 原文）——替身 payload 必须经 CreatePrefabFromEntities 公共面产出容器（S-6 loader
// 生产编排口径：loader 注册的就是 Create 产出容器）；裸 SerializeLevel 文档在 v2
// Instantiate 侧容器校验（prefab.cpp:204-209 版本头缺失 → InvalidParam）下不可达
// Ready 路径——v1 时代 SaveText/RegisterPrefabText 直存裸文档驱动已弃用删除。

// 源实体子树 → CreatePrefabFromEntities（替身④缝 B，payload = v2 容器）→ 句柄。
// state 注入由用例显式执行（本助手不设 state——NotReady 等非 Ready 态用例前置）。
scene::PrefabHandle RegisterPrefabFromTree(ecs::World& world,
                                           std::span<const ecs::Entity> tops) {
    auto cmds = world.Commands(); // Create 反向生成零结构变更（偏差注记⑧，v1-frozen 签名）
    const core::Result<scene::PrefabHandle> r = scene::CreatePrefabFromEntities(tops, cmds);
    REQUIRE(r.IsOk());
    REQUIRE(r.value.IsValid());
    return r.value;
}

// 空 Prefab（0 成员容器）替身构造：Create 公共面因空集拒绝（契约行为本身）不可达，
// 空容器 = 版本头 + 空 root 壳树——经 codec.hpp 公共设施按 BuildPrefabContainer
// 同构镜像手工产出（prefab.cpp:270-271 members==0 → Ok(Null) 路径覆盖；登记-7）。
std::string BuildEmptyContainer() {
    core::FrameArena arena;
    if (!arena.Init(core::u64{2} << 20)) {
        FAIL("替身：空容器瞬态 arena 初始化失败");
    }
    scene::TreeNode* container = scene::TreeNode::Create(arena, "root");
    if (container == nullptr) {
        arena.Shutdown();
        FAIL("替身：空容器根壳节点 arena 分配失败");
    }
    // codec #1 主会话直修接续：0 member 二分判据——替身空容器须带根壳专属标记
    // （与 BuildPrefabContainer 产出侧同口径），否则 InstantiatePrefab 判非容器格式。
    if (!container->SetU64("prefab_container", 0x50524643u)) {
        arena.Shutdown();
        FAIL("替身：空容器根壳标记写入失败");
    }
    scene::TextWriter w{core::MemTag::Serialization};
    const core::Result<void> h = scene::WriteSchemaVersionHeader(w, scene::SchemaVersionFields{});
    const core::Result<void> e = scene::EncodeText(scene::NodeTree{container, &arena}, w);
    arena.Shutdown();
    if (h.IsErr()) {
        FAIL("替身：空容器版本头写出失败");
    }
    if (e.IsErr()) {
        FAIL("替身：空容器编码失败");
    }
    return std::string(w.View());
}

// 源子树构建：root(tA + guid) ⊃ child(tB)；返回 {root, child}
struct SrcTree {
    ecs::Entity root;
    ecs::Entity child;
};

SrcTree BuildSrcTree(ecs::World& world, const scene::TransformPayload& tA,
                     const scene::TransformPayload& tB, const TestGuidPayload& g1) {
    SrcTree s{};
    s.root = world.Create();
    s.child = world.Create();
    AddXf(world, s.root, tA);
    AddGuid(world, s.root, g1);
    AddXf(world, s.child, tB);
    SetParentOk(world, s.child, s.root);
    return s;
}

} // namespace

// =============================================================================
// 组件类型轨（全局作用域显式特化——test_level_ops.cpp 同口径）
// =============================================================================
ECS_COMPONENT_TRAITS(TestGuidPayload, "SceneTest.GuidRef")

// =============================================================================
// scene_pf.t01 —— 注册会话与合规锚点（X08 编译期锚定 + 镜像 + S-ARB-2 登记口径）
// §8：合规行「零 Renderer/RAHI/Physics/Editor/App 符号（X08）」「禁覆盖 patch/
//     嵌套实例提前实现（S-ARB-2 冻结口径扫描）」——测试内锚定可编译期部分：
//     include 面白名单（本文件仅 core/ecs/math/scene/asset 契约头，prefab.hpp
//     同面）+ 错误码/布局 static_assert 镜像 + PrefabHandle 类型恒等；全仓符号
//     grep 与 S-ARB-2 禁提前实现扫描归主会话闸门（scene_hierarchy t07 先例）。
// =============================================================================
TEST_CASE("scene_pf.t01 注册会话与合规锚点") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();

    // 结构组件注册条目锚点（S-1 冻结名 + serializer 钩子提供侧）
    const ecs::ComponentInfo* ti =
        ecs::Describe(ecs::ComponentTraits<scene::TransformPayload>::kId);
    REQUIRE(ti != nullptr);
    REQUIRE(ti->size == 48);
    REQUIRE(ti->serializable);
    const ecs::ComponentInfo* hi =
        ecs::Describe(ecs::ComponentTraits<scene::HierarchyPayload>::kId);
    REQUIRE(hi != nullptr);
    REQUIRE(hi->serializable);
    const ecs::ComponentInfo* ri =
        ecs::Describe(ecs::ComponentTraits<scene::RootSetPayload>::kId);
    REQUIRE(ri != nullptr);
    REQUIRE(ri->isSingleton);
    REQUIRE(!ri->serializable); // RootSet 派生结构不参与序列化
    const ecs::ComponentInfo* gi = ecs::Describe(ecs::ComponentTraits<TestGuidPayload>::kId);
    REQUIRE(gi != nullptr);
    REQUIRE(gi->serializable); // Guid 钩子提供侧（Prefab 往返组件对账载体）

    // X08 编译期锚定：本 TU include 白名单内符号可解析（prefab.hpp 公共面仅
    // asset/core/ecs/scene 契约依赖——<Renderer/Rahi/Physics/Editor/App> 零命中
    // 由闸门 grep 复核；此处锚定 Registry/singleton 基线可用性）
    SeedRootSet(world);
    REQUIRE(RootCount(world) == 0); // 空 RootSet 基线
    REQUIRE(world.IsAlive(world.Create()));
    const ecs::EcsStats st = world.QueryStats();
    REQUIRE(st.entityCount >= 1);
}

// =============================================================================
// scene_pf.t02 —— 扁平实例化正确性 + 根实体 TransformPayload 覆盖应用
// §8：正常①（实体数/组件/层级与 Prefab 数据对账）+ 正常③（Remove→Add 覆盖序，
//     调用方变换优先于数据自带变换；子实体保持 Prefab 数据）
// =============================================================================
TEST_CASE("scene_pf.t02 扁平实例化正确性与根变换覆盖") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const scene::TransformPayload tA = MakeXf(1.0f, 2.0f, 3.0f);
    const scene::TransformPayload tB = MakeXf(4.0f, 5.0f, 6.0f);
    const scene::TransformPayload tOv = MakeXf(9.0f, 9.0f, 9.0f);
    const TestGuidPayload g1{scene::Guid{0x1122334455667788ull, 0x99AABBCCDDEEFF00ull}, 42u};

    SrcTree src = BuildSrcTree(world, tA, tB, g1);
    const scene::PrefabHandle h = RegisterPrefabFromTree(world, std::span<const ecs::Entity>{&src.root, 1});
    asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);

    const u32 roots0 = RootCount(world);
    const u64 entities0 = world.QueryStats().entityCount;

    auto cmds = world.Commands();
    const core::Result<ecs::Entity> r = scene::InstantiatePrefab(h, tOv, cmds);
    REQUIRE(r.IsOk());
    REQUIRE(r.value.IsValid());
    Flush(world);

    // ---- 实体数/根集对账（1 根 + 1 子，0 多余）----------------------------------
    REQUIRE(RootCount(world) == roots0 + 1);
    REQUIRE(world.QueryStats().entityCount == entities0 + 2);
    const ecs::Entity nr = r.value;
    REQUIRE(world.IsAlive(nr));
    const scene::RootSetPayload rs = RootsCopy(world);
    REQUIRE(rs.count == roots0 + 1);
    REQUIRE(rs.roots[roots0] == nr); // 返回根 = 追加序首根

    // ---- 层级对账（与 Prefab 数据一致）------------------------------------------
    const scene::HierarchyPayload hn = HierarchyOf(world, nr);
    REQUIRE(hn.parent == ecs::Entity::Null());
    REQUIRE(hn.depth == 0);
    const ecs::Entity nc = hn.firstChild;
    REQUIRE(world.IsAlive(nc));
    REQUIRE(HierarchyOf(world, nc).parent == nr);
    REQUIRE(HierarchyOf(world, nc).depth == 1);
    REQUIRE(HierarchyOf(world, nc).next == ecs::Entity::Null()); // 恰 1 子

    // ---- 组件对账：根 = 调用方变换覆盖（Remove→Add 覆盖序，非数据 tA）-----------
    const scene::TransformPayload* xr = XformOf(world, nr);
    REQUIRE(xr != nullptr);
    REQUIRE(SameXfBits(*xr, tOv));
    // 子实体 = Prefab 数据自带变换（tB）
    const scene::TransformPayload* xc = XformOf(world, nc);
    REQUIRE(xc != nullptr);
    REQUIRE(SameXfBits(*xc, tB));
    // 序列化组件经 Prefab 数据往返（Guid）
    const TestGuidPayload* ng = GuidOf(world, nr);
    REQUIRE(ng != nullptr);
    REQUIRE(SameGuidBits(*ng, g1));
}

// =============================================================================
// scene_pf.t03 —— CreatePrefabFromEntities 往返全等 + 多根文档首根语义
// §8：正常②（编辑器反向生成 → 实例化往返，组件/层级/变换全等）+ 登记-5 口径
//     （多根 Prefab：传入变换仅应用返回根，其余根保留数据自带变换）
// =============================================================================
TEST_CASE("scene_pf.t03 CreatePrefabFromEntities 往返全等") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const scene::TransformPayload tA = MakeXf(11.0f, 22.0f, 33.0f);
    const scene::TransformPayload tB = MakeXf(44.0f, 55.0f, 66.0f);
    const TestGuidPayload g1{scene::Guid{0x0F0E0D0C0B0A0908ull, 0x0706050403020100ull}, 7u};

    // ---- 单根往返：Create → Register 观察 → Instantiate → 逐位对账 --------------
    {
        SrcTree src = BuildSrcTree(world, tA, tB, g1);
        const int regBefore = asset::prefab_stub::R().registerCalls.load(std::memory_order_relaxed);
        auto cmds = world.Commands();
        const core::Result<scene::PrefabHandle> r =
            scene::CreatePrefabFromEntities(std::span<const ecs::Entity>{&src.root, 1}, cmds);
        REQUIRE(r.IsOk());
        REQUIRE(r.value.IsValid());
        REQUIRE(asset::prefab_stub::R().registerCalls.load(std::memory_order_relaxed) ==
                regBefore + 1); // 恰一次 Asset 注册
        REQUIRE(!asset::prefab_stub::R().payloads.empty());
        REQUIRE(!asset::prefab_stub::R().payloads.back().empty()); // 产出非空 Prefab 数据
        Flush(world); // 反向生成无结构变更（偏差注记⑧行为级锚）
        REQUIRE(RootCount(world) == 0);

        asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
        const core::Result<ecs::Entity> ri = scene::InstantiatePrefab(r.value, tA, cmds);
        REQUIRE(ri.IsOk());
        Flush(world);

        const ecs::Entity nr = ri.value;
        REQUIRE(world.IsAlive(nr));
        const scene::TransformPayload* xr = XformOf(world, nr);
        REQUIRE(xr != nullptr);
        REQUIRE(SameXfBits(*xr, tA)); // 传入变换 = 源根变换 → 往返全等
        const TestGuidPayload* ng = GuidOf(world, nr);
        REQUIRE(ng != nullptr);
        REQUIRE(SameGuidBits(*ng, g1));
        const ecs::Entity nc = HierarchyOf(world, nr).firstChild;
        REQUIRE(world.IsAlive(nc));
        REQUIRE(HierarchyOf(world, nc).parent == nr);
        REQUIRE(HierarchyOf(world, nc).depth == 1);
        const scene::TransformPayload* xc = XformOf(world, nc);
        REQUIRE(xc != nullptr);
        REQUIRE(SameXfBits(*xc, tB));
    }

    // ---- 多根文档：两独立根 → 2 文档连续序列 → 返回首根（追加序稳定）------------
    {
        ecs::Entity rA = world.Create();
        ecs::Entity rB = world.Create();
        AddXf(world, rA, tA);
        AddXf(world, rB, tB);
        const ecs::Entity roots[2] = {rA, rB};
        const u32 roots0 = RootCount(world);
        auto cmds = world.Commands();
        const core::Result<scene::PrefabHandle> r =
            scene::CreatePrefabFromEntities(std::span<const ecs::Entity>{roots, 2}, cmds);
        REQUIRE(r.IsOk());
        asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
        const scene::TransformPayload tOv = MakeXf(7.0f, 7.0f, 7.0f);
        const core::Result<ecs::Entity> ri = scene::InstantiatePrefab(r.value, tOv, cmds);
        REQUIRE(ri.IsOk());
        Flush(world);

        REQUIRE(RootCount(world) == roots0 + 2); // 两根均实例化
        const scene::RootSetPayload rs = RootsCopy(world);
        REQUIRE(rs.roots[roots0] == ri.value); // 返回根 = 首文档根（span 首实体）
        const scene::TransformPayload* x1 = XformOf(world, rs.roots[roots0]);
        const scene::TransformPayload* x2 = XformOf(world, rs.roots[roots0 + 1]);
        REQUIRE(x1 != nullptr);
        REQUIRE(x2 != nullptr);
        REQUIRE(SameXfBits(*x1, tOv)); // 首根：调用方变换覆盖（登记-5 口径）
        REQUIRE(SameXfBits(*x2, tB));  // 次根：数据自带变换保留
    }
}

// =============================================================================
// scene_pf.t04 —— 边界：空 Prefab（0 实体）/ 空集拒绝 / 重复实例化多实例共存
// §8：边界行「空 Prefab」「输入 span 空集拒绝」「重复实例化同 Prefab」
// 【SKIP 注记】「RootSet 编排前置缺失显式失败」（偏差注记③口径）子断言改 SKIP
//     ——RootSet 物化态进程级不可逆，进程内不可验证（返修单 #1(一)，登记-6a）
// =============================================================================
TEST_CASE("scene_pf.t04 边界 空Prefab 空集 多实例共存") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    // 「未物化」前置态进程内不可验证（RootSet 物化进程级不可逆）——SKIP 注记
    // 口径见下方登记，本用例直接进入可验证子面前置

    const scene::TransformPayload tA = MakeXf(1.0f, 1.0f, 1.0f);
    const scene::TransformPayload tB = MakeXf(2.0f, 2.0f, 2.0f);
    const TestGuidPayload g1{scene::Guid{0xA1A1A1A1A1A1A1A1ull, 0xB2B2B2B2B2B2B2B2ull}, 5u};

    // ---- RootSet 未物化 → InvalidParam：SKIP 注记口径（返修单 #1(一)，登记-6a）--
    // 契约面：合法句柄 + Ready + RootSet 单例未物化 → InvalidParam（偏差注记③，
    // prefab.cpp:245-249 显式失败不静默；结构保障 = 物化检查位于缝 A 读出后，
    // 未物化路径零命令入队、零结构变更）。进程内不可验证：RootSet 单例一经物化
    // 即进程级不可逆（ECS-7 SingletonAdd 伪实体无拆除面），「未物化」= 进程首次
    // 使用前一次性态——顺序执行/随机序均无法保证该前置，本断言面按 SKIP 注记
    // 口径移除（KASSERT 防御面同先例：gate/独立构建承接）。
    // 【移除条件】S-6 编排故障注入面落地后恢复（登记-6a）。

    SeedRootSet(world); // RootSet 物化后本用例其余子面（空 Prefab/空集/多实例）

    // ---- 空 Prefab（0 实体）：Ok(Null)、0 实体 0 命令（详设 §8 边界用例）---------
    {
        // 空 Prefab = 0 成员容器（v2 形态；Create 公共面空集拒绝不可达，替身构造——登记-7）
        const core::Result<scene::PrefabHandle> rEmpty =
            asset::RegisterPrefabRecord(BuildEmptyContainer());
        REQUIRE(rEmpty.IsOk());
        const scene::PrefabHandle hEmpty = rEmpty.value;
        asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
        const u32 roots0 = RootCount(world);
        const u64 entities0 = world.QueryStats().entityCount;
        auto cmds = world.Commands();
        const core::Result<ecs::Entity> r = scene::InstantiatePrefab(hEmpty, tA, cmds);
        REQUIRE(r.IsOk());
        REQUIRE(!r.value.IsValid()); // Ok(Null)
        Flush(world);
        REQUIRE(RootCount(world) == roots0);
        REQUIRE(world.QueryStats().entityCount == entities0);
    }

    // ---- 输入 span 空集拒绝：InvalidParam、零注册尝试（不部分生成）--------------
    {
        const int reg0 = asset::prefab_stub::R().registerCalls.load(std::memory_order_relaxed);
        const std::size_t payloads0 = asset::prefab_stub::R().payloads.size(); // 基线差值口径（返修单 #2①）
        auto cmds = world.Commands();
        const core::Result<scene::PrefabHandle> r =
            scene::CreatePrefabFromEntities(std::span<const ecs::Entity>{}, cmds);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == scene::kErrorSceneInvalidParam);
        REQUIRE(asset::prefab_stub::R().registerCalls.load(std::memory_order_relaxed) == reg0);
        REQUIRE(asset::prefab_stub::R().payloads.size() == payloads0); // 空集零注册语义
    }

    // ---- 重复实例化同 Prefab：多实例共存，值全等、实体互异 -----------------------
    {
        SrcTree src = BuildSrcTree(world, tA, tB, g1);
        const scene::PrefabHandle h = RegisterPrefabFromTree(world, std::span<const ecs::Entity>{&src.root, 1});
        asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
        DestroyAll(world, {src.root, src.child}); // 源回收（Prefab 数据已注册）

        const u32 roots0 = RootCount(world);
        const u64 entities0 = world.QueryStats().entityCount;
        auto cmds = world.Commands();
        const core::Result<ecs::Entity> r1 = scene::InstantiatePrefab(h, tA, cmds);
        REQUIRE(r1.IsOk());
        Flush(world);
        const ecs::Entity a1 = r1.value;
        const ecs::Entity c1 = HierarchyOf(world, a1).firstChild;
        const core::Result<ecs::Entity> r2 = scene::InstantiatePrefab(h, tA, cmds);
        REQUIRE(r2.IsOk());
        Flush(world);
        const ecs::Entity a2 = r2.value;
        const ecs::Entity c2 = HierarchyOf(world, a2).firstChild;

        REQUIRE(RootCount(world) == roots0 + 2); // 两实例根共存
        REQUIRE(world.QueryStats().entityCount == entities0 + 4);
        REQUIRE(world.IsAlive(a1));
        REQUIRE(world.IsAlive(a2));
        REQUIRE(!(a1 == a2)); // 实体互异
        REQUIRE(world.IsAlive(c1));
        REQUIRE(world.IsAlive(c2));
        REQUIRE(!(c1 == c2));
        const scene::TransformPayload* x1 = XformOf(world, a1);
        const scene::TransformPayload* x2 = XformOf(world, a2);
        REQUIRE(x1 != nullptr);
        REQUIRE(x2 != nullptr);
        REQUIRE(SameXfBits(*x1, *x2)); // 两实例逐位全等
        REQUIRE(HierarchyOf(world, c1).parent == a1);
        REQUIRE(HierarchyOf(world, c2).parent == a2);

        DestroyAll(world, {a1, c1, a2, c2});
        CompactDeadRoots(world);
        REQUIRE(RootCount(world) == roots0);
    }
}

// =============================================================================
// scene_pf.t05 —— 异常面：NotReady 即返 / 非法句柄 / 悬垂代际句柄 / 缝 A 失败
//                 透传 / v2 容器格式防护 / 悬垂实体集合整体拒绝 / 注册失败无半成品
// §8：异常行「Prefab NotReady 即返（0x0008_0001）」「悬垂输入实体集合整体拒绝」
//     「Asset 注册失败无半成品句柄」+ 追加面（句柄形状/代际/读出透传/容器格式）
// 注入目标映射（返修单 #3 时序自查口径）：failRegister 打在 Create 面的替身④缝 B
//     （v2 下 Prefab 注册仅经 CreatePrefabFromEntities 公共面）；failRead 与悬垂
//     代际票据打在 Instantiate 面的缝 A 读出；NotReady 4 态打在 Instantiate 面
//     LoadState 查询（先于缝 A，顺序锚断言承接）。前置注册统一经
//     RegisterPrefabFromTree（v2 容器载荷）。
// =============================================================================
TEST_CASE("scene_pf.t05 异常面 NotReady 悬垂拒绝 注册失败") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const scene::TransformPayload tA = MakeXf(1.0f, 2.0f, 3.0f);
    const scene::TransformPayload tB = MakeXf(4.0f, 5.0f, 6.0f);
    const TestGuidPayload g1{scene::Guid{0x1234567890ABCDEFull, 0xFEDCBA0987654321ull}, 9u};

    // ---- NotReady 即返：不阻塞等待、先于缝 A 读出、零结构变更 -------------------
    {
        SrcTree src = BuildSrcTree(world, tA, tB, g1);
        const scene::PrefabHandle h = RegisterPrefabFromTree(world, std::span<const ecs::Entity>{&src.root, 1});
        const u32 roots0 = RootCount(world);
        const u64 entities0 = world.QueryStats().entityCount;
        for (const asset::LoadState st :
             {asset::LoadState::Unloaded, asset::LoadState::Loading, asset::LoadState::Failed,
              asset::LoadState::Evicting}) {
            asset::prefab_stub::R().state.store(st, std::memory_order_relaxed);
            const int reads0 = asset::prefab_stub::R().readCalls.load(std::memory_order_relaxed);
            auto cmds = world.Commands();
            const core::Result<ecs::Entity> r = scene::InstantiatePrefab(h, tA, cmds);
            REQUIRE(r.IsErr());
            REQUIRE(r.error == scene::kErrorSceneNotReady);
            // 顺序锚：LoadState 查询先于缝 A 读出（非 Ready 即返，零读出尝试）
            REQUIRE(asset::prefab_stub::R().readCalls.load(std::memory_order_relaxed) == reads0);
        }
        Flush(world);
        REQUIRE(RootCount(world) == roots0);
        REQUIRE(world.QueryStats().entityCount == entities0);
        DestroyAll(world, {src.root, src.child});
    }

    // ---- 非法句柄（Null 票据）→ InvalidParam（句柄形状校验先于一切）--------------
    {
        asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
        const scene::PrefabHandle nullHandle{};
        const u32 roots0 = RootCount(world);
        auto cmds = world.Commands();
        const core::Result<ecs::Entity> r = scene::InstantiatePrefab(nullHandle, tA, cmds);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == scene::kErrorSceneInvalidParam);
        Flush(world);
        REQUIRE(RootCount(world) == roots0);
    }

    // ---- 悬垂代际句柄：缝 A 代际校验拒绝 → InvalidParam 透传 --------------------
    {
        SrcTree src = BuildSrcTree(world, tA, tB, g1);
        const scene::PrefabHandle h = RegisterPrefabFromTree(world, std::span<const ecs::Entity>{&src.root, 1});
        asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
        // 模拟注册表代际递增（热重载/驱逐后旧票据失效——MEM-R04/ASSET-R05 语义）
        asset::prefab_stub::R().gens[h.index] += 1;
        const u32 roots0 = RootCount(world);
        const u64 entities0 = world.QueryStats().entityCount;
        auto cmds = world.Commands();
        const core::Result<ecs::Entity> r = scene::InstantiatePrefab(h, tA, cmds);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == scene::kErrorSceneInvalidParam);
        Flush(world);
        REQUIRE(RootCount(world) == roots0);
        REQUIRE(world.QueryStats().entityCount == entities0);
        asset::prefab_stub::R().gens[h.index] -= 1; // 复原（本用例后续子块不受污染）
        DestroyAll(world, {src.root, src.child});
    }

    // ---- 缝 A 读出失败：失败码透传（API-R04 不静默、不重映射）-------------------
    {
        SrcTree src = BuildSrcTree(world, tA, tB, g1);
        const scene::PrefabHandle h = RegisterPrefabFromTree(world, std::span<const ecs::Entity>{&src.root, 1});
        asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
        asset::prefab_stub::R().failRead.store(1, std::memory_order_relaxed);
        const u32 roots0 = RootCount(world);
        auto cmds = world.Commands();
        const core::Result<ecs::Entity> r = scene::InstantiatePrefab(h, tA, cmds);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == ecs::kErrorOutOfMemory); // 替身注入码逐字透传
        Flush(world);
        REQUIRE(RootCount(world) == roots0);
        asset::prefab_stub::R().failRead.store(0, std::memory_order_relaxed);
        DestroyAll(world, {src.root, src.child});
    }

    // ---- v2 容器格式防护：裸 Scene 文档载荷 → InvalidParam（返修单 #3 语义迁移）--
    // v1 时代替身直存裸 SerializeLevel 文档（无容器版本头）；v2 定案下该形态在
    // Instantiate 侧容器校验（prefab.cpp:204-209 版本头缺失/格式不符 → InvalidParam，
    // 静默吞防护——API-R04）显式失败。原裸文档驱动链迁移为负向防护用例。
    {
        SrcTree src = BuildSrcTree(world, tA, tB, g1);
        scene::TextWriter w{core::MemTag::Serialization};
        REQUIRE(scene::SerializeLevel(src.root, w, scene::FormatKind::TextDebug).IsOk());
        const core::Result<scene::PrefabHandle> rBare =
            asset::RegisterPrefabRecord(std::string(w.View())); // 非容器格式载荷
        REQUIRE(rBare.IsOk());
        asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
        const u32 roots0 = RootCount(world);
        const u64 entities0 = world.QueryStats().entityCount;
        auto cmds = world.Commands();
        const core::Result<ecs::Entity> r = scene::InstantiatePrefab(rBare.value, tA, cmds);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == scene::kErrorSceneInvalidParam);
        Flush(world);
        REQUIRE(RootCount(world) == roots0); // 零命令入队生效
        REQUIRE(world.QueryStats().entityCount == entities0);
        DestroyAll(world, {src.root, src.child});
    }

    // ---- 悬垂输入实体集合：整体拒绝、不部分生成（零注册尝试）--------------------
    {
        asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
        ecs::Entity e1 = world.Create();
        ecs::Entity e2 = world.Create();
        AddXf(world, e1, tA);
        AddXf(world, e2, tB);
        const int reg0 = asset::prefab_stub::R().registerCalls.load(std::memory_order_relaxed);

        // 子块 A：集合含悬垂实体（销毁后复用句柄）
        auto cmds = world.Commands();
        cmds.Destroy(e2);
        Flush(world);
        const ecs::Entity dangling[2] = {e1, e2};
        const core::Result<scene::PrefabHandle> rd =
            scene::CreatePrefabFromEntities(std::span<const ecs::Entity>{dangling, 2}, cmds);
        REQUIRE(rd.IsErr());
        REQUIRE(rd.error == scene::kErrorSceneInvalidParam);
        REQUIRE(asset::prefab_stub::R().registerCalls.load(std::memory_order_relaxed) == reg0);
        REQUIRE(world.IsAlive(e1)); // 存活成员不受整体拒绝牵连

        // 子块 B：集合含 Null 实体
        const ecs::Entity withNull[2] = {e1, ecs::Entity::Null()};
        const core::Result<scene::PrefabHandle> rn =
            scene::CreatePrefabFromEntities(std::span<const ecs::Entity>{withNull, 2}, cmds);
        REQUIRE(rn.IsErr());
        REQUIRE(rn.error == scene::kErrorSceneInvalidParam);
        REQUIRE(asset::prefab_stub::R().registerCalls.load(std::memory_order_relaxed) == reg0);
        DestroyAll(world, {e1});
    }

    // ---- Asset 注册失败：错误上抛、无半成品句柄、载荷登记零残留（详设 §5）--------
    {
        asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
        ecs::Entity e1 = world.Create();
        AddXf(world, e1, tA);
        const std::size_t payloads0 = asset::prefab_stub::R().payloads.size();
        const int reg0 = asset::prefab_stub::R().registerCalls.load(std::memory_order_relaxed);
        asset::prefab_stub::R().failRegister.store(1, std::memory_order_relaxed);
        auto cmds = world.Commands();
        const core::Result<scene::PrefabHandle> r =
            scene::CreatePrefabFromEntities(std::span<const ecs::Entity>{&e1, 1}, cmds);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == ecs::kErrorOutOfMemory);
        REQUIRE(!r.value.IsValid()); // 不产出半成品句柄
        REQUIRE(asset::prefab_stub::R().payloads.size() == payloads0); // 载荷零残留
        REQUIRE(asset::prefab_stub::R().registerCalls.load(std::memory_order_relaxed) == reg0 + 1);
        asset::prefab_stub::R().failRegister.store(0, std::memory_order_relaxed);
        DestroyAll(world, {e1});
    }
}

// =============================================================================
// scene_pf.t06 —— 嵌套深度 64/65 边界（结构性防护，S-3-ARB-3=A 硬上限）
// §8：边界「嵌套深度 64/65 边界（防护生效）」+ 异常「嵌套超深 → InvalidParam +
//     告警（行为级，登记-2）」；64 通过（含实例化全链还原）/ 65 拒绝
// v2 口径（返修单 #3 自查）：65 拒绝发生在 Create 面（prefab.cpp:309-316 嵌套
//     深度防护，先于顶层归并归约与容器产出）——断言位置 = Create 返回处，无需
//     前移；64 实例化 = 容器 member 切片逐文档解码（S-5a kMaxParseDepth=64 含
//     边界通过）。
// =============================================================================
TEST_CASE("scene_pf.t06 嵌套深度 64 65 边界") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const scene::TransformPayload tA = MakeXf(1.0f, 0.0f, 0.0f);

    // 深链构建：chain[0] 为根，SetParent 逐级挂链
    auto BuildChain = [&](u32 n) -> std::vector<ecs::Entity> {
        std::vector<ecs::Entity> chain;
        chain.reserve(n);
        for (u32 i = 0; i < n; ++i) {
            ecs::Entity e = world.Create();
            REQUIRE(world.IsAlive(e));
            chain.push_back(e);
        }
        AddXf(world, chain[0], tA);
        for (u32 i = 1; i < n; ++i) {
            SetParentOk(world, chain[i], chain[i - 1]);
        }
        return chain;
    };

    // ---- 深度 64：CreatePrefabFromEntities 通过 → 实例化全链还原 ----------------
    {
        const std::vector<ecs::Entity> chain64 = BuildChain(64);
        REQUIRE(HierarchyOf(world, chain64[63]).depth == 63);
        asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
        const u32 roots0 = RootCount(world);
        auto cmds = world.Commands();
        const core::Result<scene::PrefabHandle> r = scene::CreatePrefabFromEntities(
            std::span<const ecs::Entity>{chain64.data(), chain64.size()}, cmds);
        REQUIRE(r.IsOk()); // 64 恰在硬上限内（>64 才拒绝）
        REQUIRE(r.value.IsValid());
        const core::Result<ecs::Entity> ri = scene::InstantiatePrefab(r.value, tA, cmds);
        REQUIRE(ri.IsOk());
        Flush(world);
        REQUIRE(RootCount(world) == roots0 + 1);
        const ecs::Entity nr = ri.value;
        REQUIRE(world.IsAlive(nr));
        REQUIRE(HierarchyOf(world, nr).depth == 0);
        // 全链深度还原：firstChild 下行走到底 = 63 层（64 实体；有界防护 128）
        ecs::Entity parent = nr;
        ecs::Entity cur = HierarchyOf(world, nr).firstChild;
        u32 levels = 0;
        while (cur.IsValid() && levels < 128u) {
            REQUIRE(HierarchyOf(world, cur).parent == parent);
            REQUIRE(HierarchyOf(world, cur).depth == levels + 1);
            ++levels;
            parent = cur;
            cur = HierarchyOf(world, cur).firstChild;
        }
        REQUIRE(levels == 63);
        REQUIRE(!cur.IsValid());

        // 清理：源链 + 实例链回收（firstChild 下行收集 + 死根压实，有界防护）
        DestroyAll(world, chain64);
        std::vector<ecs::Entity> inst;
        cur = HierarchyOf(world, nr).firstChild;
        while (cur.IsValid() && inst.size() < 128u) {
            inst.push_back(cur);
            cur = HierarchyOf(world, cur).firstChild;
        }
        DestroyAll(world, inst);
        DestroyAll(world, {nr}); // codec #1 主会话直修：实例根 nr 本体回收（下行收集不含根，免档转绿后清理段首次可达即暴露）
        CompactDeadRoots(world);
        REQUIRE(RootCount(world) == roots0);
    }

    // ---- 深度 65：InvalidParam + 告警（行为级，登记-2）、零注册、零结构变更 -----
    {
        const std::vector<ecs::Entity> chain65 = BuildChain(65);
        REQUIRE(HierarchyOf(world, chain65[64]).depth == 64);
        asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
        const u32 roots0 = RootCount(world);
        const u64 entities0 = world.QueryStats().entityCount;
        const int reg0 = asset::prefab_stub::R().registerCalls.load(std::memory_order_relaxed);
        auto cmds = world.Commands();
        const core::Result<scene::PrefabHandle> r = scene::CreatePrefabFromEntities(
            std::span<const ecs::Entity>{chain65.data(), chain65.size()}, cmds);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == scene::kErrorSceneInvalidParam); // 结构性防护显式失败
        REQUIRE(!r.value.IsValid()); // 不产出半成品句柄
        REQUIRE(asset::prefab_stub::R().registerCalls.load(std::memory_order_relaxed) == reg0);
        Flush(world);
        REQUIRE(RootCount(world) == roots0);
        REQUIRE(world.QueryStats().entityCount == entities0);
        DestroyAll(world, chain65);
        CompactDeadRoots(world);
        REQUIRE(RootCount(world) == roots0);
    }
}

// =============================================================================
// scene_pf.t07 —— 并发：[Game] 单线程口径 + Create 与 [Any] 查询并发的代际句柄安全
// §8：并发行「[Game] 单线程口径断言」「CreatePrefabFromEntities 与 [Any] 查询
//     并发的代际句柄安全」。
// 线程纪律：主线程为唯一 [Game] 写入者（THR-R02 结构变更仅主线程）；worker 仅触
//     [Any] 只读面（QueryStats / GetRootEntities / GetLoadState 替身原子态）；
//     Catch2 断言非线程安全 → worker 只记 atomic 标志，join 后断言。
// 时间纪律：worker steady_clock 截止（5s）+ stop 标志；join 有界。
// =============================================================================
TEST_CASE("scene_pf.t07 并发 Any 查询与代际句柄安全") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const scene::TransformPayload tA = MakeXf(1.0f, 2.0f, 3.0f);
    const scene::TransformPayload tB = MakeXf(4.0f, 5.0f, 6.0f);
    const TestGuidPayload g1{scene::Guid{0xDEADBEEFDEADBEEFull, 0xCAFEBABECAFEBABEull}, 3u};

    // 预注册 Prefab（并发循环复用，避免注册表增长干扰观察）
    SrcTree src0 = BuildSrcTree(world, tA, tB, g1);
    const scene::PrefabHandle h = RegisterPrefabFromTree(world, std::span<const ecs::Entity>{&src0.root, 1});
    asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
    DestroyAll(world, {src0.root, src0.child});
    const u32 rootsBase = RootCount(world);
    const u64 entitiesBase = world.QueryStats().entityCount;

    std::atomic<bool> stop{false};
    std::atomic<bool> bad{false};
    std::atomic<u32> queryIters{0};

    // worker：[Any] 只读查询并发（QueryStats + 根集 span + 替身 LoadState 原子读）
    auto queryWorker = [&]() {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!stop.load(std::memory_order_relaxed)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                break; // 截止时间退出（无无限等待）
            }
            const ecs::EcsStats st = world.QueryStats(); // [Any] 只读聚合
            if (st.entityCount > 1000000ull) {
                bad.store(true, std::memory_order_relaxed);
            }
            const ecs::Span<const ecs::Entity> span = scene::GetRootEntities(); // [Any]
            if (span.count > scene::kRootSetCapacity) {
                bad.store(true, std::memory_order_relaxed);
            }
            // 代际句柄只读面：句柄票据恒有效（弱票据，跨线程传递合法）
            if (!h.IsValid() || h.generation == 0u) {
                bad.store(true, std::memory_order_relaxed);
            }
            if (asset::GetLoadState(h) != asset::LoadState::Ready) {
                bad.store(true, std::memory_order_relaxed);
            }
            queryIters.fetch_add(1, std::memory_order_relaxed);
        }
    };

    std::thread worker(queryWorker);

    // 主线程：[Game] 唯一写入者——Create/Instantiate/Destroy 交错循环
    constexpr u32 kConcRounds = 30;
    for (u32 i = 0; i < kConcRounds; ++i) {
        SrcTree src = BuildSrcTree(world, tA, tB, g1);
        auto cmds = world.Commands();
        const core::Result<scene::PrefabHandle> rc = scene::CreatePrefabFromEntities(
            std::span<const ecs::Entity>{&src.root, 1}, cmds);
        if (rc.IsErr() || !rc.value.IsValid()) {
            bad.store(true, std::memory_order_relaxed);
            break;
        }
        const core::Result<ecs::Entity> ri = scene::InstantiatePrefab(rc.value, tA, cmds);
        if (ri.IsErr()) {
            bad.store(true, std::memory_order_relaxed);
            break;
        }
        Flush(world);
        const ecs::Entity nr = ri.value;
        const ecs::Entity nc = HierarchyOf(world, nr).firstChild;
        if (!world.IsAlive(nr) || !world.IsAlive(nc) ||
            HierarchyOf(world, nc).parent != nr) {
            bad.store(true, std::memory_order_relaxed);
            break;
        }
        // 回收本轮源子树 + 实例（实体守恒，[Game] 唯一写入者口径）
        DestroyAll(world, {src.root, src.child, nr, nc});
        CompactDeadRoots(world);
    }

    stop.store(true, std::memory_order_relaxed);
    worker.join(); // worker 受自身 5s 截止约束，join 有界

    // join 后主线程断言（并发期只记录，不落 Catch2 断言）
    REQUIRE(!bad.load());
    REQUIRE(queryIters.load() > 0);

    // ---- 代际句柄安全：销毁实例 → 旧实体句柄失效 → 重实例化实体互异 --------------
    {
        auto cmds = world.Commands();
        const core::Result<ecs::Entity> r1 = scene::InstantiatePrefab(h, tA, cmds);
        REQUIRE(r1.IsOk());
        Flush(world);
        const ecs::Entity a1 = r1.value;
        const ecs::Entity c1 = HierarchyOf(world, a1).firstChild;
        REQUIRE(world.IsAlive(a1));
        DestroyAll(world, {a1, c1});
        CompactDeadRoots(world);
        REQUIRE(!world.IsAlive(a1)); // 旧实体句柄代际失效（ECS-R03 悬垂访问口径）

        const core::Result<ecs::Entity> r2 = scene::InstantiatePrefab(h, tA, cmds);
        REQUIRE(r2.IsOk());
        Flush(world);
        const ecs::Entity a2 = r2.value;
        REQUIRE(world.IsAlive(a2));
        REQUIRE(!(a1 == a2)); // 代际防护：无句柄混叠
        const scene::TransformPayload* x2 = XformOf(world, a2);
        REQUIRE(x2 != nullptr);
        REQUIRE(SameXfBits(*x2, tA)); // 重实例化值不漂移
        DestroyAll(world, {a2, HierarchyOf(world, a2).firstChild});
        CompactDeadRoots(world);
        REQUIRE(RootCount(world) == rootsBase);
        REQUIRE(world.QueryStats().entityCount == entitiesBase);
    }
}

// =============================================================================
// scene_pf.t08 —— [stress]：实例化/销毁千级循环稳态（-DSTRESS_FULL 切全量档）
// §8：压力分档（v1.10）——M6 扁平实例化稳态口径：实体/根集/Asset 注册守恒，
//     重复实例化零泄漏零漂移；steady_clock 截止（20s）纪律。
// =============================================================================
TEST_CASE("scene_pf.t08 stress 千级实例化稳态", "[stress]") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const scene::TransformPayload tA = MakeXf(1.0f, 2.0f, 3.0f);
    const scene::TransformPayload tB = MakeXf(4.0f, 5.0f, 6.0f);

    SrcTree src =
        BuildSrcTree(world, tA, tB, TestGuidPayload{scene::Guid{0x5A5A5A5A5A5A5A5Aull, 0x3C3C3C3C3C3C3C3Cull}, 1u});
    const scene::PrefabHandle h = RegisterPrefabFromTree(world, std::span<const ecs::Entity>{&src.root, 1});
    asset::prefab_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
    DestroyAll(world, {src.root, src.child});

    const u32 roots0 = RootCount(world);
    const u64 entities0 = world.QueryStats().entityCount;
    const int reg0 = asset::prefab_stub::R().registerCalls.load(std::memory_order_relaxed);
    const std::size_t payloads0 = asset::prefab_stub::R().payloads.size(); // 基线增量口径（返修单 #1(二)）

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    bool timedOut = false;
    for (u32 i = 0; i < STRESS_SCALE; ++i) {
        if (std::chrono::steady_clock::now() >= deadline) {
            timedOut = true; // 截止时间纪律：超时置失败标志后退出
            break;
        }
        auto cmds = world.Commands();
        const core::Result<ecs::Entity> r = scene::InstantiatePrefab(h, tA, cmds);
        if (r.IsErr()) {
            REQUIRE(r.IsOk());
        }
        Flush(world);
        const ecs::Entity nr = r.value;
        const ecs::Entity nc = HierarchyOf(world, nr).firstChild;
        if (!world.IsAlive(nr) || !world.IsAlive(nc)) {
            FAIL("stress：实例化产物不完整");
        }
        DestroyAll(world, {nr, nc});
        CompactDeadRoots(world);
    }
    REQUIRE(!timedOut);

    // 守恒收口：实体/根集回到基线，Asset 注册零新增（Prefab 注册仅 Create 路径）
    REQUIRE(RootCount(world) == roots0);
    REQUIRE(world.QueryStats().entityCount == entities0);
    REQUIRE(asset::prefab_stub::R().registerCalls.load(std::memory_order_relaxed) == reg0);
    REQUIRE(asset::prefab_stub::R().payloads.size() == payloads0); // 载荷基线守恒（实例化路径零注册）
}
