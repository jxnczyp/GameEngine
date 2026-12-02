// =============================================================================
// Scene S-2 实例化（instantiate）· 单元测试（test_instantiate.cpp）
// 依据：docs/scene/instantiate_detailed_design.md §8 单元测试清单（权威，逐条覆盖）
// 被测面：include/scene/instantiate.hpp 公共契约（InstantiateLevel/DestroyLevel/
//       BuildEntitiesFromIR/LevelHandle/kErrorSceneNotReady）+
//       src/scene/instantiate_internal.hpp 供给缝（StoreLevelIr/DropLevelIr/
//       FindLevelIr——S-6 loader 侧对接缝，测试经此注入 IR）
// harness 风格：同构 tests/scene/test_level_ops.cpp（ScopedEcs 守卫 / --order decl /
//       注册一次性幂等守卫 / Flush=ExecuteCommands+EndFrame 帧末快照口径 /
//       CompactDeadRoots 直写 RootSet 单例）
// Asset 替身 TU（四件套纪律）：Asset 真实实现未落盘（契约头先行）——本测试文件
//       内嵌替身定义（唯一 TU 承载，instantiate.cpp 隐式实例化经本 TU 链出）：
//       ① GetLoadState 可控注入（g_testLoadState 全局可控 + RAII 恢复守卫）；
//       ② SubmitRefDeltas 批次观察（逐条记录，§8 守恒对账 = 净额/正负条数核验）；
//       ③ prefab A/B 缝替身：本叶无 prefab 消费面（S-3 职责），不适用；
//       ④ StoreLevelIr 缝注入 IR（经 codec DecodeText 文本通道构建 TreeNode 视图）。
//
// ============================ 运行说明（强制） ==============================
// 1. 顺序约束：ECS 单实例生命周期为进程级全局 + 组件注册表进程级保留 + 本叶
//    会话/IR 登记表为进程级 static——主口径 --order decl 声明序运行；每用例自持
//    Init/Shutdown（ScopedEcs 守卫）+ 独立句柄号段（t02=1xx/t03=2xx/t04=3xx/
//    t05=4xx/t06=5xx）+ 用例内自毁（DestroyLevel/DropLevelIr/CompactDeadRoots），
//    禁跨用例隐式依赖（陷阱-10）。
//    --order rand 兼容性（返修单 #1 验收口径）：不可逆面清单唯一 = 组件注册表
//    进程级保留（重复注册 = ECS DuplicateName 显式失败，hierarchy.cpp:376-389
//    "幂等由调用方保证"）——由 g_regOnce 序无关一次性守卫消解；其余进程级面均
//    用例内自复位：instantiate 会话/IR 登记表（每用例 DestroyLevel 移除会话 +
//    ScopedLevelIr 析构 DropLevelIr）、asset::g_testLoadState（LoadStateGuard RAII
//    恢复 Ready）、DeltaLog（每用例入口 ClearDeltas）、World/RootSet（ECS::Shutdown
//    重建 + CompactDeadRoots 压实）。故 rand 序全用例状态完整可复位。
// 2. 时间限制（强制）：全部执行经 tools/run_test.sh 限时；并发/轮询循环一律
//    steady_clock 截止时间退出（reader 1.5s / stress 全程 25s），无无限阻塞等待；
//    任何 TIMEOUT 视为测试失败：
//      tools/run_test.sh ./test_instantiate --order decl      # 整进程 60s
//      tools/run_test.sh ./test_instantiate --per-case        # 逐用例 30s
// 3. 压力分档（v1.10）：[stress] 用例规模 = 文件内常量 STRESS_SCALE（调试档千级，
//    -DSTRESS_FULL 切全量档）；快闸门跑调试档，终局全闸门 -DSTRESS_FULL 跑全量。
//
// ============================ 编译命令（主会话执行） =========================
// 派发契约命令（骨架，须补链实现 TU——含被测叶与全部依赖叶，
//   与 tests/scene/test_level_ops.cpp 头注编译命令同口径；Asset 替身 TU = 本测试
//   文件内嵌 stub 定义，无 src/asset 实现）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/scene/test_instantiate.cpp -o test_instantiate
// 补链有效命令：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/scene/test_instantiate.cpp \
//     src/scene/*.cpp src/ecs/*.cpp src/core/*.cpp src/core/*/*.cpp \
//     -o test_instantiate
//
// 主会话闸门命令：
//   python3 tools/gate.py fast scene/instantiate   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full scene/instantiate   # 全闸门：DEBUG+RELEASE+trap 三态并行
//
// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常：InstantiateLevel 全量正确性（实体数/组件写入/层级挂接与 IR 对账）+
//       BuildEntitiesFromIR 复用面 → t02
// 边界：空 IR（0 实体）/单实体 Level/重复 InstantiateLevel 多实例共存/重复销毁/
//       Null 句柄/未登记 IR → t03；多实例 A/B 单活跃假设销毁口径 → t03(f)
// 异常：NotReady 即返（0x0008_0001，限时断言 <1s）/IR 结构非法中途失败（零命令
//       入队 + 会话零残留）/钩子缺失跳过（未注册组件 → 实体仍建）/供给缝防御
//       （非法登记拒绝/覆盖登记终态）→ t04
// 并发：[Game] 单线程口径（无并发实例化入口——结构面仅主线程命令通道，t06 注记）；
//       DestroyLevel 与 [Any] 查询并发代际句柄安全 → t06
// 引用守恒：关卡切换 STRESS_SCALE 次净额守恒（P1-6）+ 实例化-销毁往返 delta
//       按次对账 → t05
// 合规：编译单元零 Renderer/RAHI/Physics 符号（X08）——本 TU 仅 include
//       scene/ecs/core/asset 契约面，符号扫描由 gate 承担（DEP-R04/R06/R07）；
//       serializer 钩子外直读组件布局扫描登记归 S-6（详设 §8 合规行）→ t01 锚点
//
// ================== 缺陷/口径登记（比对设计契约 vs 实现） ====================
// 登记-1（口径注记·建议契约注记收口，非缺陷）：§8 异常行「IR 结构非法中途失败 +
//   已入队命令处置语义」的「入队后失败」路径在公共面不可达——BuildEntitiesFromIR
//   两遍式失败恒为零命令入队；CollectGuidRefs 深度护栏 kMaxWalkDepth=256 与
//   DispatchLevelIr kMaxIrDepth=256 同值（level_ops.cpp:38）且解码侧 codec
//   kMaxParseDepth=64 先行兜底 → 深度护栏路径不可达；Guid 收集/会话登记 OOM 无
//   公共注入缝。已覆盖可达子集：失败零命令入队 + 会话零残留 + 守恒不破坏（t04b）。
//   「已入队命令处置权归调用方」语义（instantiate.cpp:466-471 注释）建议详设补
//   可达口径注记。
// 登记-2（口径注记·非缺陷）：§8 异常行「引用 delta 提交失败不静默」——
//   SubmitRefDeltas void 契约无失败态（asset.h:66）；本侧失败路径 = delta 批量
//   构建 OOM（instantiate.cpp:289-297），无公共注入缝不可达。已覆盖行为级观测面：
//   实例化 +1 批次被替身逐条观测、条数与 IR 引用按次精确对账（t02/t05）。
// 登记-3（口径注记·非缺陷）：DestroyLevel 销毁遍历 = GetRootEntities 全根集快照
//   （instantiate.cpp:510-513），非按会话筛选——多实例共存下 DestroyLevel(A) 会
//   销毁 B 的实体（契约 §2 已声明「单活跃 Level 假设下由调用方约束，本叶不设限」）。
//   测试按该口径断言（t03f）并验证 B 会话守恒仍闭合（B guid 净额 0）。
// 比对结论：未发现实现与契约行为性不一致（v1-frozen 签名/NotReady=0x0008_0001 即返
//   不阻塞/未登记显式 InvalidParam/未登记会话销毁零处置/批量提交按次守恒均与
//   §2 契约及 §8 清单一致；kErrorSceneNotReady 镜像常量与 scene_errors.h 唯一定义
//   点口径一致，零私增编号）。
//
// ============================ 返修记录 ================================
// 返修单 #1（2026-12-02，fast 5/6 失败归因）：
//   ① TextReader 零拷贝悬垂（tw 侧缺陷）：ScopedLevelIr 构造器内联临时 string
//     绑定 string_view，语句末析构 → DecodeText 读悬垂视图（t03/t04/t05/t06
//     四用例同一载体单点根因）——改具名 string 承载（单点修四用例全修）。
//   ② t02 终态 DeltaNet(gA)==-1（tw 侧时序缺陷，非实现重复提交）：BuildEntitiesFromIR
//     前的 ClearDeltas() 在 §8 终态守恒对账前抹掉实例化 +1 批（gA×1/gB×2），
//     DestroyLevel -1 批落入空日志 → 净额 -1。实现侧 DestroyLevel 重复销毁零处置
//     正确、+1 批为实例化闭合所需均实证无误。改快照对账（deltasBeforeReuse），
//     全量日志留给终态 ±1 按次对账。
//
// 返修单 #2（2026-12-02，fast 复跑 3/6 归因）——三处均 tw 侧，无实现返修项：
//   ① t03(e) RootCount==roots0+2 笔误（两次实例化各 2 根 = +4）→ 改 roots0+4。
//   ② t04 FindLevelIr 地址恒等断言契约过严（internal.hpp:6-8 未承诺返回登记原
//     结构地址；实现侧轻结构值登记、tree*/arena* 指针原样保留）→ 改语义等价
//     断言（tree/arena 指针）；覆盖登记终态断言同口径自查（含 found->tree != v1）。
//   ③ t05 DeltaNet==used[k] 断言口径混用（"累计实例化次数" vs "在飞净额"——每轮
//     销毁后净额归 0，第 2 轮起在飞净额恒 1；实测 1==2 完全吻合该口径，非实现
//     缺发 delta）。实现侧取证：SubmitRefBatch(collected,...) 仅提交本次新增段
//     （instantiate.cpp:334，非整区间重提交）→ 累计口径改 DeltaPosCount（==used[k]）、
//     在飞口径改 DeltaNet==1，销毁后补 DeltaNegCount==used[k]。无替身 dump 必要
//     （静态证据链闭合：i=4 时 used[1]=2/净额=1 与"仅新增段提交 + 净额对消"精确一致）。
//
// 返修单 #3（2026-12-02，fast 复跑 5/6，仅余 t03(e) :714）——tw 侧（三候选中 (c) 实证）：
//   根因 = DestroyLevel/Flush 后死根残留于 RootSet 单例（销毁命令不动单例，S-1 自愈
//   延迟语义；t05 因每轮压实通过、t03(d) 未压实 → (d) 残留 1 死根进入 (e)）。
//   RootCount 为含死根口径 → (e) 实测 5 = roots0(0) + 1 残留死根 + 4 新根。
//   (a)/(b) 静态排除：DispatchLevelIr 仅对 parent<0 的 count==2 实体挂根（精确 2 根/
//   次），r2.value==2 已断言；第二次实例化区间接续由 existing->end=collected.end
//   （instantiate.cpp:337）合并、实体数 2+2 精确。候选 (c) 与观测值精确吻合。
//   :716 entityCount==ents0+4 为活体口径（QueryStats 活体统计），与死根不同源，不改。
//   修复：t03 各段销毁 Flush 后 CompactDeadRoots 压实 + 段首 RequireAllRootsAlive
//   诊断锚（残留死根在根位 i 显式失败，替代逐根 dump）。
//
// 返修单 #4（2026-12-02，-O2 闸门口径，fast 5/6 仅余 t06 :sawDead）——tw 侧
//   （时序敏感断言面；sampling 叶 #2 同主题先例；orchestrator 裁定 gate -O2 真值）：
//   根因 = REQUIRE(sawDead) 依赖"销毁 Flush 后"悬垂窗口的必然观测——-O2 下执行序
//   变快，reader 轮询可错过窗口。返修口径 1（降级软观测 + 契约牙齿硬化）：
//   ① sawDead → WARN 软观测（悬垂窗口为概率面，非契约承诺）；
//   ② 硬断言新增无竞态锚点：主线程 Flush 后 postFlush.store（seq_cst release 点）
//     → reader 先 acquire 再读 IsAlive，post 后活体读 = 旧句柄复活违约 →
//     REQUIRE_FALSE(sawLiveAfterPost)（acquire/release 保证销毁写入可见，档位无关）；
//   ③ 既有牙齿保留：destroyed==3 / readerFailed false（零崩溃 + 截止收敛）/
//     主线程 IsAlive(root0)==false（旧句柄不复活）/ 重复销毁零处置。
//   全文件 -O2 口径"必然观测窗口"类断言扫描：仅 t06 sawDead 一处命中；t04 elapsed
//   上限断言、t05/t06 deadline 截止断言均为上限型（更快执行不触发），档位安全。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <format>
#include <span>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "scene/instantiate.hpp"

#include "../../src/scene/instantiate_internal.hpp" // 供给缝（src 内部头相对路径；hierarchy_internal.hpp 先例同口径）

namespace ecs = engine::ecs;
namespace scene = engine::scene;
namespace core = engine::core;
namespace math = engine::math;  // 主会话直修：math:: 别名缺失（TransformPayload 构造面）
namespace asset = engine::asset;
using engine::core::u32;
using engine::core::u64;

// =============================================================================
// 冻结面编译期镜像（比对基准 = 派发提示词内联 §2 契约 + 磁盘契约头）
// =============================================================================
static_assert(scene::kErrorSceneNotReady == 0x0008'0001,
              "错误码镜像：Scene 段 NotReady（唯一定义点 scene_errors.h，零私增）");
static_assert(scene::kErrorSceneInvalidParam == 0x0001'0002,
              "错误码镜像：Core 通用段 InvalidParam（scene_hierarchy.h 先例）");
static_assert(ecs::kErrorOutOfMemory == 0x0001'0001, "错误码镜像：Core 段 OOM");
static_assert(sizeof(scene::LevelHandle) == 8 && alignof(scene::LevelHandle) == 4,
              "LevelHandle = AssetHandle<LevelResource> = core::Handle<T>：8B/4（v1-frozen）");
static_assert(std::is_trivially_copyable_v<scene::LevelHandle>,
              "LevelHandle 弱票据 trivially copyable（MEM-R04）");
static_assert(sizeof(scene::TransformPayload) == 48 && alignof(scene::TransformPayload) == 16,
              "布局镜像：TransformPayload 48B/16（S-1 冻结面）");
static_assert(sizeof(scene::HierarchyPayload) == 28 && alignof(scene::HierarchyPayload) == 4,
              "布局镜像：HierarchyPayload 28B/4（S1-DEF-1）");
static_assert(scene::kSceneSchemaId == 0x0003 && scene::kSceneFormatVersion == 1,
              "格式版本唯一锚点 = codec.hpp");
static_assert(sizeof(asset::Guid) == 16, "Guid 契约：128-bit POD");

// =============================================================================
// Asset 替身 TU（观察记录面，先于替身定义；[Game] 单线程口径，无锁）
// =============================================================================
namespace {

struct DeltaKey {
    u64 hi;
    u64 lo;
    bool operator<(const DeltaKey& o) const { return hi != o.hi ? hi < o.hi : lo < o.lo; }
};

struct DeltaEntry {
    asset::Guid guid;
    int delta = 0;
};

std::vector<DeltaEntry>& DeltaLog() {
    static std::vector<DeltaEntry> log;
    return log;
}

void ClearDeltas() { DeltaLog().clear(); }

long long DeltaNet(u64 hi, u64 lo) {
    long long net = 0;
    for (const DeltaEntry& e : DeltaLog()) {
        if (e.guid.hi == hi && e.guid.lo == lo) {
            net += e.delta;
        }
    }
    return net;
}

long long DeltaPosCount(u64 hi, u64 lo) {
    long long n = 0;
    for (const DeltaEntry& e : DeltaLog()) {
        if (e.guid.hi == hi && e.guid.lo == lo && e.delta > 0) {
            ++n;
        }
    }
    return n;
}

long long DeltaNegCount(u64 hi, u64 lo) {
    long long n = 0;
    for (const DeltaEntry& e : DeltaLog()) {
        if (e.guid.hi == hi && e.guid.lo == lo && e.delta < 0) {
            ++n;
        }
    }
    return n;
}

} // namespace

// =============================================================================
// Asset 替身 TU（Asset 真实实现未落盘——契约头先行；替身口径链接）。
// ① GetLoadState 可控注入：主模板定义于本 TU（instantiate.cpp 调用点仅见声明，
//    隐式实例化符号经本 TU 显式实例化链出）。
// ② SubmitRefDeltas 批次观察：逐条记录，守恒对账（§8）由断言面核验。
// =============================================================================
namespace engine::asset {

LoadState g_testLoadState = LoadState::Ready; // 可控注入（默认 Ready）

template <typename T>
LoadState GetLoadState(AssetHandle<T> handle) noexcept {
    (void)handle;
    return g_testLoadState;
}

// 本叶唯一实例化点（instantiate.cpp 调用 GetLoadState<LevelResource>）
template LoadState GetLoadState<scene::LevelResource>(AssetHandle<scene::LevelResource>) noexcept;

void SubmitRefDeltas(std::span<RefDelta> deltas) noexcept {
    for (const RefDelta& d : deltas) {
        DeltaLog().push_back(DeltaEntry{d.guid, d.delta});
    }
}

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

// ---- GetLoadState 注入恢复守卫（RAII；NotReady 枚举用例逐项切换）----------------
struct LoadStateGuard {
    asset::LoadState saved;
    LoadStateGuard() : saved(asset::g_testLoadState) {}
    ~LoadStateGuard() { asset::g_testLoadState = saved; }
    LoadStateGuard(const LoadStateGuard&) = delete;
    LoadStateGuard& operator=(const LoadStateGuard&) = delete;
};

// ---- 注册一次性幂等守卫（组件注册表进程级保留）--------------------------------
bool g_regOnce = false;

void EnsureRegistered() {
    if (g_regOnce) {
        return;
    }
    REQUIRE(scene::RegisterHierarchyComponents().IsOk());
    g_regOnce = true;
}

void Flush(ecs::World& world) {
    REQUIRE(world.ExecuteCommands().IsOk());
    // ECS-10 帧末快照口径：QueryStats 仅反映 EndFrame 时的统计快照（test_level_ops
    // Flush 先例同口径）——本文件全部 entityCount 断言经本入口取得本帧快照。
    world.EndFrame();
}

// RootSet 会话内补挂（SingletonAdd 惰性伪实体挂载路径，test_scene_hierarchy 先例）
void SeedRootSet(ecs::World& world) {
    auto cmds = world.Commands();
    cmds.SingletonAdd(scene::RootSetPayload{});
    Flush(world);
}

// ---- 读回辅助（全部经 World 公共只读面）---------------------------------------
scene::RootSetPayload RootsCopy(ecs::World& world) {
    const scene::RootSetPayload* rs = world.GetSingletonRead<scene::RootSetPayload>();
    return rs != nullptr ? *rs : scene::RootSetPayload{};
}

u32 RootCount(ecs::World& world) { return RootsCopy(world).count; }

// 返修单 #3 诊断锚（替代逐根 dump）：RootSet 为含死根口径（DestroyLevel/Flush 后
// 死根残留至 S-1 自愈）——段首断言根集全活，残留死根在根位 i 显式失败定位。
void RequireAllRootsAlive(ecs::World& world) {
    const scene::RootSetPayload rs = RootsCopy(world);
    for (u32 i = 0; i < rs.count; ++i) {
        REQUIRE(world.IsAlive(rs.roots[i]));
    }
}

scene::TransformPayload MakeXf(float x, float y, float z) {
    scene::TransformPayload t{};
    t.position = math::Vec3{x, y, z};
    t.scale = math::Vec3{1.0f, 1.0f, 1.0f};
    return t; // rotation = Quat{} 默认（两侧同字节）
}

bool SameXfBits(const scene::TransformPayload& a, const scene::TransformPayload& b) {
    return std::memcmp(&a, &b, sizeof(scene::TransformPayload)) == 0;
}

// 死根压实（直写 RootSet 单例——test_level_ops CompactDeadRoots 先例同口径；不使用
// RepairDanglingHierarchy：其查询为注册会话作用域，跨 Init/Shutdown 复用命中
// QueryView 过期 KASSERT）。压力循环每轮销毁后必须压实，防 RootSet 1024 容量耗尽。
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

// ---- Guid 规范文本（8-4-4-4-12 连字符十六进制；ParseGuidText nib 分割同构：------
// hi = 前 16 个十六进制位（8+4+4），lo = 后 16 位（4+12））------------------------
asset::Guid MakeGuid(u64 hi, u64 lo) { return asset::Guid{hi, lo}; }

std::string GuidText(asset::Guid g) {
    const u64 g0 = g.hi >> 32;
    const u64 g1 = (g.hi >> 16) & 0xFFFFu;
    const u64 g2 = g.hi & 0xFFFFu;
    const u64 g3 = g.lo >> 48;
    const u64 g4 = g.lo & 0xFFFFFFFFFFFFull;
    return std::format("{:08x}-{:04x}-{:04x}-{:04x}-{:012x}", g0, g1, g2, g3, g4);
}

std::string HexOf(const void* data, size_t n) {
    static const char* kHex = "0123456789abcdef";
    const unsigned char* p = static_cast<const unsigned char*>(data);
    std::string s;
    s.reserve(n * 2);
    for (size_t i = 0; i < n; ++i) {
        s.push_back(kHex[p[i] >> 4]);
        s.push_back(kHex[p[i] & 0xF]);
    }
    return s;
}

// ---- IR 规格与文本构建（实体节点 = "entity"；组件 = "component" 子节点 +--------
// 匿名 kv 块 id + data 字节块；Guid 引用 = 实体节点 kv 块 ref 键——CollectGuidRefs
// 消费面（IR 键值文本规范形式，codec §2 ASSET-R01 承载位））-----------------------
struct IrEntitySpec {
    bool hasXf = false;
    u64 xfSizeOverride = 0;  // 非 0 = 非法块长注入（结构非法用例，如 47B）
    bool hasUnknown = false; // 未注册组件注入（钩子缺失跳过用例）
    scene::TransformPayload xf{};
    std::vector<std::string> refs; // Guid 规范文本（引用守恒用例）
    std::vector<IrEntitySpec> children;
};

void EmitEntityText(std::string& out, const IrEntitySpec& e, int depth) {
    const std::string pad(static_cast<size_t>(depth) * 2, ' ');
    out += pad + "{\n";
    out += pad + "  \"name\": \"entity\"";
    if (!e.refs.empty()) {
        out += ",\n" + pad + "  \"kv\": [";
        for (size_t i = 0; i < e.refs.size(); ++i) {
            if (i != 0) {
                out += ", ";
            }
            out += std::format("{{\"name\": \"\", \"ref\": \"{}\"}}", e.refs[i]);
        }
        out += "]";
    }
    std::vector<std::string> kids;
    if (e.hasXf) {
        const size_t blobSize = e.xfSizeOverride != 0
                                    ? static_cast<size_t>(e.xfSizeOverride)
                                    : sizeof(scene::TransformPayload);
        std::string comp;
        comp += pad + "    {\n";
        comp += pad + "      \"name\": \"component\",\n";
        comp += pad + "      \"kv\": [{\"name\": \"\", \"id\": \"" +
                std::to_string(ecs::ComponentTraits<scene::TransformPayload>::kId) + "\"}],\n";
        comp += pad + "      \"blob\": [{\"name\": \"data\", \"pod\": 0, \"data\": \"" +
                HexOf(&e.xf, blobSize) + "\"}]\n";
        comp += pad + "    }";
        kids.push_back(std::move(comp));
    }
    if (e.hasUnknown) {
        const char unknown[8] = {'U', 'N', 'K', 'N', '0', '0', '0', '0'};
        std::string comp;
        comp += pad + "    {\n";
        comp += pad + "      \"name\": \"component\",\n";
        comp += pad + "      \"kv\": [{\"name\": \"\", \"id\": \"31466\"}],\n"; // 0x7AAA 未注册
        comp += pad + "      \"blob\": [{\"name\": \"data\", \"pod\": 0, \"data\": \"" +
                HexOf(unknown, sizeof(unknown)) + "\"}]\n";
        comp += pad + "    }";
        kids.push_back(std::move(comp));
    }
    for (const IrEntitySpec& c : e.children) {
        std::string childText;
        EmitEntityText(childText, c, depth + 2);
        kids.push_back(std::move(childText));
    }
    if (!kids.empty()) {
        out += ",\n" + pad + "  \"children\": [\n";
        for (size_t i = 0; i < kids.size(); ++i) {
            if (i != 0) {
                out += ",\n";
            }
            out += kids[i];
        }
        out += "\n" + pad + "  ]";
    }
    out += "\n" + pad + "}";
}

std::string BuildLevelText(const std::vector<IrEntitySpec>& entities) {
    std::string out = "{\"schema_id\": \"3\", \"version\": \"1\"}\n{\n";
    out += "  \"name\": \"root\"";
    if (!entities.empty()) {
        out += ",\n  \"children\": [\n";
        for (size_t i = 0; i < entities.size(); ++i) {
            if (i != 0) {
                out += ",\n";
            }
            std::string childText;
            EmitEntityText(childText, entities[i], 2);
            out += childText;
        }
        out += "\n  ]";
    }
    out += "\n}";
    return out;
}

// ---- 供给缝注入载体：文本 → DecodeText → LevelIR → StoreLevelIr（覆盖登记 =----
// 热重载终态口径）。arena/IR 生命周期 = 本守卫存续期（IR 只读消费归调用方 arena）。
struct ScopedLevelIr {
    core::FrameArena arena;
    scene::NodeTree tree{};
    scene::LevelIR ir{};
    scene::LevelHandle handle{};

    ScopedLevelIr(const std::vector<IrEntitySpec>& entities, u32 handleIndex) {
        REQUIRE(arena.Init(core::u64{1} << 20));
        // 返修单 #1-①：TextReader 为零拷贝 string_view 绑定（codec.hpp:184-189 视图
        // 生命周期 ≤ 底层缓冲）——内联临时 string 语句末析构致悬垂，须具名承载。
        const std::string levelText = BuildLevelText(entities);
        scene::TextReader reader(levelText);
        const core::Result<scene::NodeTree> decoded = scene::DecodeText(reader, arena);
        REQUIRE(decoded.IsOk());
        tree = decoded.value;
        ir.header = core::VersionedHeader{scene::kSceneSchemaId, scene::kSceneFormatVersion};
        ir.tree = &tree;
        ir.arena = &arena;
        handle.index = handleIndex;
        handle.generation = 1;
        scene::StoreLevelIr(handle, ir);
        REQUIRE(scene::FindLevelIr(handle) != nullptr);
    }

    ~ScopedLevelIr() {
        scene::DropLevelIr(handle);
        arena.Shutdown();
    }

    ScopedLevelIr(const ScopedLevelIr&) = delete;
    ScopedLevelIr& operator=(const ScopedLevelIr&) = delete;
};

} // namespace

// =============================================================================
// t01 —— 注册会话与冻结面锚点（合规行运行期可达锚）
// =============================================================================
TEST_CASE("scene_in.t01 注册会话与冻结面锚点") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();

    // 冻结面运行期锚点（编译期 static_assert 已覆盖；此处锚定注册条目可达）
    const ecs::ComponentInfo* ti =
        ecs::Describe(ecs::ComponentTraits<scene::TransformPayload>::kId);
    REQUIRE(ti != nullptr);
    REQUIRE(ti->size == sizeof(scene::TransformPayload));
    const ecs::ComponentInfo* hi =
        ecs::Describe(ecs::ComponentTraits<scene::HierarchyPayload>::kId);
    REQUIRE(hi != nullptr);
    REQUIRE(hi->size == sizeof(scene::HierarchyPayload));

    // Asset 替身注入面可达（NotReady 用例前置）
    REQUIRE(asset::g_testLoadState == asset::LoadState::Ready);

    // X08（编译单元零 Renderer/RAHI/Physics 符号）：本 TU 仅 include scene/ecs/core/
    // asset 契约面（见头注），符号扫描由 gate 承担（DEP-R04/R06/R07 pattern 面）。
    // serializer 钩子外直读组件布局扫描：登记归 S-6（详设 §8 合规行口径），
    // 本 TU 组件读回全部经 World 公共只读面，零直读组件存储布局。
}

// =============================================================================
// t02 —— 正常：InstantiateLevel 全量正确性（实体数/组件写入/层级挂接与 IR 对账）
//         + BuildEntitiesFromIR 复用面（S-3 消费路径）
// =============================================================================
TEST_CASE("scene_in.t02 InstantiateLevel 全量正确性与 BuildEntitiesFromIR 复用") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);
    ClearDeltas();

    const asset::Guid gA = MakeGuid(0xA000000000000001ull, 0x00000000000000A1ull);
    const asset::Guid gB = MakeGuid(0xB000000000000002ull, 0x00000000000000B2ull);

    IrEntitySpec child;
    child.hasXf = true;
    child.xf = MakeXf(4.0f, 5.0f, 6.0f);
    child.refs.push_back(GuidText(gB)); // 重复引用：gB 第二次出现

    IrEntitySpec e1;
    e1.hasXf = true;
    e1.xf = MakeXf(1.0f, 2.0f, 3.0f);
    e1.refs.push_back(GuidText(gA));
    e1.refs.push_back(GuidText(gB));
    e1.children.push_back(child);

    IrEntitySpec e3; // 无组件无引用（纯实体节点）

    const scene::TransformPayload xf1 = e1.xf;
    const scene::TransformPayload xf2 = child.xf;

    ScopedLevelIr lev({e1, e3}, 101);

    const u32 roots0 = RootCount(world);
    const u64 ents0 = world.QueryStats().entityCount;

    auto cmds = world.Commands();
    const core::Result<u32> r = scene::InstantiateLevel(lev.handle, cmds);
    REQUIRE(r.IsOk());
    REQUIRE(r.value == 3); // 实例化实体数 = IR 实体节点数
    Flush(world);

    REQUIRE(RootCount(world) == roots0 + 2); // e1/e3 挂根，e2 为子实体
    REQUIRE(world.QueryStats().entityCount == ents0 + 3);

    // 引用 delta：+1 按次提交（gA×1，gB×2——重复引用按次登记）
    REQUIRE(DeltaPosCount(gA.hi, gA.lo) == 1);
    REQUIRE(DeltaPosCount(gB.hi, gB.lo) == 2);
    REQUIRE(DeltaNegCount(gA.hi, gA.lo) == 0);
    REQUIRE(DeltaNet(gA.hi, gA.lo) == 1);
    REQUIRE(DeltaNet(gB.hi, gB.lo) == 2);

    // 层级/组件与 IR 对账（挂接序 = IR children 序）
    const scene::RootSetPayload rs = RootsCopy(world);
    const ecs::Entity rootE1 = rs.roots[roots0];
    const ecs::Entity rootE3 = rs.roots[roots0 + 1];
    REQUIRE(world.IsAlive(rootE1));
    REQUIRE(world.IsAlive(rootE3));

    const scene::TransformPayload* x1 = world.Get<scene::TransformPayload>(rootE1);
    REQUIRE(x1 != nullptr);
    REQUIRE(SameXfBits(*x1, xf1)); // 组件 POD 位精确写入（钩子通用路径）

    const scene::HierarchyPayload* h1 = world.Get<scene::HierarchyPayload>(rootE1);
    REQUIRE(h1 != nullptr);
    REQUIRE(h1->parent == ecs::Entity::Null());
    REQUIRE(h1->depth == 0);
    const ecs::Entity childE2 = h1->firstChild;
    REQUIRE(childE2.IsValid());
    REQUIRE(world.IsAlive(childE2));

    const scene::TransformPayload* x2 = world.Get<scene::TransformPayload>(childE2);
    REQUIRE(x2 != nullptr);
    REQUIRE(SameXfBits(*x2, xf2));

    const scene::HierarchyPayload* h2 = world.Get<scene::HierarchyPayload>(childE2);
    REQUIRE(h2 != nullptr);
    REQUIRE(h2->parent == rootE1);
    REQUIRE(h2->depth == 1);
    REQUIRE(h2->next == ecs::Entity::Null());
    REQUIRE(h2->firstChild == ecs::Entity::Null());

    REQUIRE(world.Get<scene::TransformPayload>(rootE3) == nullptr); // e3 无组件
    const scene::HierarchyPayload* h3 = world.Get<scene::HierarchyPayload>(rootE3);
    REQUIRE(h3 != nullptr);
    REQUIRE(h3->depth == 0);
    REQUIRE(h3->firstChild == ecs::Entity::Null());

    // ---- BuildEntitiesFromIR 复用面（S-3 消费路径）：直建实体、零 Asset 结算 ----
    // 返修单 #1-②（tw 侧缺陷，非实现缺陷）：此处原为 ClearDeltas()——在终态 §8
    // 守恒对账前抹掉实例化 +1 批（gA×1/gB×2），随后 DestroyLevel -1 批落入空日志，
    // 终态净额 -1。改为快照对账：复用面零新增条目，全量日志留给终态往返对账。
    const size_t deltasBeforeReuse = DeltaLog().size();
    auto cmds2 = world.Commands();
    const core::Result<u32> rb = scene::BuildEntitiesFromIR(lev.ir, cmds2);
    REQUIRE(rb.IsOk());
    REQUIRE(rb.value == 3);
    Flush(world);
    REQUIRE(RootCount(world) == roots0 + 4);
    REQUIRE(world.QueryStats().entityCount == ents0 + 6);
    REQUIRE(DeltaLog().size() == deltasBeforeReuse); // 复用面不经 Asset 引用结算（会话/提交唯一归属 InstantiateLevel）

    // ---- 清理：销毁往返（返回数 = 全根集实体总数；单活跃 Level 口径）-----------
    const u32 destroyed = scene::DestroyLevel(lev.handle, cmds2);
    Flush(world);
    REQUIRE(destroyed == 6);
    REQUIRE_FALSE(world.IsAlive(rootE1)); // 代际语义：销毁后句柄死亡
    REQUIRE(scene::DestroyLevel(lev.handle, cmds2) == 0); // 重复销毁零处置

    // 往返守恒对账（§8）：+1 按次 − 1 按次 = 0
    REQUIRE(DeltaNet(gA.hi, gA.lo) == 0);
    REQUIRE(DeltaNet(gB.hi, gB.lo) == 0);
    REQUIRE(DeltaPosCount(gA.hi, gA.lo) == 1);
    REQUIRE(DeltaNegCount(gA.hi, gA.lo) == 1);
    REQUIRE(DeltaPosCount(gB.hi, gB.lo) == 2);
    REQUIRE(DeltaNegCount(gB.hi, gB.lo) == 2);
}

// =============================================================================
// t03 —— 边界：Null 句柄/未登记 IR/空 IR/单实体/重复实例化/多实例共存与重复销毁
// =============================================================================
TEST_CASE("scene_in.t03 边界：空 IR 与单实体与多实例与重复销毁") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);
    ClearDeltas();
    CompactDeadRoots(world); // 段间死根防线入口（ECS::Shutdown 已重建 World，跨用例无残留）

    const u32 roots0 = RootCount(world);
    const u64 ents0 = world.QueryStats().entityCount;
    auto cmds = world.Commands();

    // ---- (a) Null 句柄：InstantiateLevel InvalidParam / DestroyLevel 零处置 ----
    const scene::LevelHandle nullH = scene::LevelHandle::Null();
    const core::Result<u32> rn = scene::InstantiateLevel(nullH, cmds);
    REQUIRE(rn.IsErr());
    REQUIRE(rn.error == scene::kErrorSceneInvalidParam);
    REQUIRE(scene::DestroyLevel(nullH, cmds) == 0);
    Flush(world);
    REQUIRE(world.QueryStats().entityCount == ents0);

    // ---- (b) 合法句柄 + Ready 但 IR 未登记（供给缝未挂接）→ InvalidParam -------
    scene::LevelHandle unreg{};
    unreg.index = 201;
    unreg.generation = 1;
    const core::Result<u32> ru = scene::InstantiateLevel(unreg, cmds);
    REQUIRE(ru.IsErr());
    REQUIRE(ru.error == scene::kErrorSceneInvalidParam);
    REQUIRE(scene::DestroyLevel(unreg, cmds) == 0);
    Flush(world);
    REQUIRE(world.QueryStats().entityCount == ents0);

    // ---- (c) 空 IR（0 实体）：Ok(0)、零结构变更、销毁往返零处置 -----------------
    {
        ScopedLevelIr empty({}, 202);
        const core::Result<u32> r = scene::InstantiateLevel(empty.handle, cmds);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 0);
        Flush(world);
        REQUIRE(RootCount(world) == roots0);
        REQUIRE(world.QueryStats().entityCount == ents0);
        REQUIRE(DeltaLog().empty()); // 空 IR 零引用提交（n==0 路径）
        REQUIRE(scene::DestroyLevel(empty.handle, cmds) == 0); // 空会话销毁
        Flush(world);
        REQUIRE(scene::DestroyLevel(empty.handle, cmds) == 0); // 重复销毁零处置
    }

    // ---- (d) 单实体 Level：实例化 1 / 销毁 1 / 守恒闭合 --------------------------
    {
        const asset::Guid gC = MakeGuid(0xC000000000000004ull, 0x00000000000000C4ull);
        RequireAllRootsAlive(world); // 返修单 #3 诊断锚：段间无死根残留
        IrEntitySpec e;
        e.hasXf = true;
        e.xf = MakeXf(7.0f, 8.0f, 9.0f);
        e.refs.push_back(GuidText(gC));
        ScopedLevelIr one({e}, 203);
        const core::Result<u32> r = scene::InstantiateLevel(one.handle, cmds);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 1);
        Flush(world);
        REQUIRE(RootCount(world) == roots0 + 1);
        const scene::RootSetPayload rs = RootsCopy(world);
        const ecs::Entity e0 = rs.roots[rs.count - 1];
        REQUIRE(world.IsAlive(e0));
        REQUIRE(DeltaPosCount(gC.hi, gC.lo) == 1);
        REQUIRE(scene::DestroyLevel(one.handle, cmds) == 1);
        Flush(world);
        CompactDeadRoots(world); // 返修单 #3：销毁后死根残留于 RootSet 单例（S-1 自愈延迟），压实防污染后段
        REQUIRE_FALSE(world.IsAlive(e0));
        REQUIRE(DeltaNet(gC.hi, gC.lo) == 0);
    }

    // ---- (e) 重复 InstantiateLevel 同 Level（多实例共存——本叶不设限口径）--------
    {
        const asset::Guid gD = MakeGuid(0xD000000000000005ull, 0x00000000000000D5ull);
        RequireAllRootsAlive(world); // 返修单 #3 诊断锚：段间无死根残留
        IrEntitySpec a;
        a.refs.push_back(GuidText(gD));
        IrEntitySpec b;
        b.refs.push_back(GuidText(gD)); // 重复引用按次登记
        ScopedLevelIr two({a, b}, 204);
        const core::Result<u32> r1 = scene::InstantiateLevel(two.handle, cmds);
        REQUIRE(r1.IsOk());
        REQUIRE(r1.value == 2);
        Flush(world);
        const core::Result<u32> r2 = scene::InstantiateLevel(two.handle, cmds);
        REQUIRE(r2.IsOk());
        REQUIRE(r2.value == 2); // 第二次实例化不设限
        Flush(world);
        REQUIRE(RootCount(world) == roots0 + 4); // 返修单 #2-①：两次实例化各 2 根（笔误 +2 → +4）
        REQUIRE(world.QueryStats().entityCount == ents0 + 4);
        REQUIRE(DeltaPosCount(gD.hi, gD.lo) == 4); // 2 实体 × 2 次 × 1 引用
        REQUIRE(DeltaNet(gD.hi, gD.lo) == 4);
        REQUIRE(scene::DestroyLevel(two.handle, cmds) == 4); // 合并区间整体 -1
        Flush(world);
        CompactDeadRoots(world); // 返修单 #3：销毁后死根压实（防污染 (f) 段根集断言）
        REQUIRE(scene::DestroyLevel(two.handle, cmds) == 0);
        REQUIRE(DeltaNet(gD.hi, gD.lo) == 0); // 往返对账闭合
    }

    // ---- (f) 多实例 A/B 共存 + 单活跃 Level 假设销毁口径（登记-3）---------------
    {
        const asset::Guid gA = MakeGuid(0xA000000000000006ull, 0x00000000000000A6ull);
        const asset::Guid gB = MakeGuid(0xB000000000000007ull, 0x00000000000000B7ull);
        IrEntitySpec ea;
        ea.refs.push_back(GuidText(gA));
        IrEntitySpec eb;
        eb.refs.push_back(GuidText(gB));
        ScopedLevelIr levA({ea}, 205);
        ScopedLevelIr levB({eb}, 206);
        RequireAllRootsAlive(world); // 返修单 #3 诊断锚：段间无死根残留
        REQUIRE(scene::InstantiateLevel(levA.handle, cmds).IsOk());
        Flush(world);
        REQUIRE(scene::InstantiateLevel(levB.handle, cmds).IsOk());
        Flush(world);
        REQUIRE(RootCount(world) == roots0 + 2);
        // DestroyLevel(A)：全根集遍历（单活跃 Level 假设——契约 §2 口径），
        // A/B 两实体均入销毁命令，返回 2；B 会话守恒仍闭合。
        REQUIRE(scene::DestroyLevel(levA.handle, cmds) == 2);
        Flush(world);
        CompactDeadRoots(world); // 返修单 #3：销毁后死根压实（销毁遍历全根集快照含死根跳过语义不受影响）
        REQUIRE(scene::DestroyLevel(levB.handle, cmds) == 0); // 根集已空
        Flush(world);
        REQUIRE(DeltaNet(gA.hi, gA.lo) == 0);
        REQUIRE(DeltaNet(gB.hi, gB.lo) == 0);
        REQUIRE(world.QueryStats().entityCount == ents0);
    }
}

// =============================================================================
// t04 —— 异常：NotReady 即返（限时断言）/ IR 结构非法中途失败 / 钩子缺失跳过 /
//         供给缝防御（非法登记拒绝/覆盖登记终态/Drop 后未挂接显式失败）
// =============================================================================
TEST_CASE("scene_in.t04 异常：NotReady 即返与 IR 非法与钩子缺失与缝防御") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);
    ClearDeltas();

    const u32 roots0 = RootCount(world);
    const u64 ents0 = world.QueryStats().entityCount;
    auto cmds = world.Commands();

    // ---- (a) NotReady 即返：全未 Ready 状态枚举（0x0008_0001，不阻塞等待）------
    {
        IrEntitySpec e;
        e.hasXf = true;
        e.xf = MakeXf(1.0f, 1.0f, 1.0f);
        ScopedLevelIr lev({e}, 301);
        const asset::LoadState states[] = {asset::LoadState::Unloaded, asset::LoadState::Loading,
                                           asset::LoadState::Failed, asset::LoadState::Evicting};
        for (const asset::LoadState st : states) {
            LoadStateGuard guardState;
            asset::g_testLoadState = st;
            ClearDeltas();
            const auto t0 = std::chrono::steady_clock::now();
            const core::Result<u32> r = scene::InstantiateLevel(lev.handle, cmds);
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0);
            REQUIRE(r.IsErr());
            REQUIRE(r.error == scene::kErrorSceneNotReady);
            REQUIRE(elapsed.count() < 1000); // 即返无阻塞等待断言（实际 ~µs 级）
            REQUIRE(scene::DestroyLevel(lev.handle, cmds) == 0); // 会话零残留
            Flush(world);
            REQUIRE(world.QueryStats().entityCount == ents0); // 零命令入队
            REQUIRE(DeltaLog().empty()); // 零引用提交
        }
        REQUIRE(asset::g_testLoadState == asset::LoadState::Ready); // RAII 恢复
    }

    // ---- (b) IR 结构非法（Transform 块长 47B ≠ 48B）中途失败：零命令入队 +------
    // 会话零残留 + 守恒不破坏（两遍式校验先于任何入队；登记-1 可达口径）
    {
        const asset::Guid gF = MakeGuid(0xF000000000000008ull, 0x00000000000000F8ull);
        IrEntitySpec bad;
        bad.hasXf = true;
        bad.xfSizeOverride = 47;
        bad.refs.push_back(GuidText(gF));
        ScopedLevelIr badLev({bad}, 302);
        const core::Result<u32> r = scene::InstantiateLevel(badLev.handle, cmds);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == scene::kErrorSceneInvalidParam);
        Flush(world); // 处置权归调用方：flush 零变更（不产出半截实体集）
        REQUIRE(RootCount(world) == roots0);
        REQUIRE(world.QueryStats().entityCount == ents0);
        REQUIRE(scene::DestroyLevel(badLev.handle, cmds) == 0); // 失败路径会话零残留
        Flush(world);
        REQUIRE(DeltaLog().empty()); // 引用收集未达（构建失败即返）
    }

    // ---- (c) 钩子缺失跳过：未注册组件 id → 跳过 + Warn（不失败），实体仍建 -----
    {
        IrEntitySpec e;
        e.hasUnknown = true;
        ScopedLevelIr lev({e}, 303);
        const core::Result<u32> r = scene::InstantiateLevel(lev.handle, cmds);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 1);
        Flush(world);
        REQUIRE(RootCount(world) == roots0 + 1);
        const scene::RootSetPayload rs = RootsCopy(world);
        const ecs::Entity e0 = rs.roots[rs.count - 1];
        REQUIRE(world.IsAlive(e0));
        REQUIRE(scene::DestroyLevel(lev.handle, cmds) == 1);
        Flush(world);
    }

    // ---- (d) 供给缝防御：非法登记拒绝不静默（StoreLevelIr 校验面）---------------
    {
        IrEntitySpec e;
        e.hasXf = true;
        e.xf = MakeXf(2.0f, 2.0f, 2.0f);
        ScopedLevelIr lev({e}, 304);
        // 返修单 #2-②：FindLevelIr 契约不承诺返回登记原结构地址（值登记语义）——
        // 地址恒等改语义等价断言（视图指针/arena 指针原样保留 = "IR 归调用方 arena"）。
        const scene::LevelIR* before = scene::FindLevelIr(lev.handle);
        REQUIRE(before != nullptr);
        REQUIRE(before->tree == lev.ir.tree);
        REQUIRE(before->arena == lev.ir.arena);

        // 非法句柄登记：拒绝 no-op
        scene::LevelHandle bad{};
        scene::StoreLevelIr(bad, lev.ir);
        REQUIRE(scene::FindLevelIr(bad) == nullptr);

        // 非法 IR 视图（tree=nullptr）登记：拒绝 no-op（既有登记不被破坏）
        scene::LevelIR bogus{};
        scene::StoreLevelIr(lev.handle, bogus);
        REQUIRE(scene::FindLevelIr(lev.handle) == before);

        // DropLevelIr 非法句柄：no-op
        scene::DropLevelIr(scene::LevelHandle::Null());
        REQUIRE(scene::FindLevelIr(lev.handle) == before);

        // Drop 后：未挂接状态显式 InvalidParam（不静默）
        scene::DropLevelIr(lev.handle);
        REQUIRE(scene::FindLevelIr(lev.handle) == nullptr);
        const core::Result<u32> r = scene::InstantiateLevel(lev.handle, cmds);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == scene::kErrorSceneInvalidParam);
        Flush(world);
        REQUIRE(world.QueryStats().entityCount == ents0);
        // 析构 DropLevelIr 幂等 no-op
    }

    // ---- (e) 覆盖登记终态（热重载/重解码口径）：同句柄重复登记 = 覆盖 -----------
    {
        IrEntitySpec v1e;
        v1e.refs.push_back(GuidText(MakeGuid(0x1100000000000000ull, 0x0000000000000011ull)));
        ScopedLevelIr v1({v1e}, 305);
        IrEntitySpec v2a;
        IrEntitySpec v2b; // v2 = 2 实体（无引用）
        ScopedLevelIr v2({v2a, v2b}, 305); // 构造即覆盖登记（同句柄 305）
        scene::LevelHandle h{};
        h.index = 305;
        h.generation = 1;
        // 返修单 #2-② 同口径：覆盖登记 = 语义等价断言（指向 v2 视图而非 v1）
        const scene::LevelIR* found = scene::FindLevelIr(h);
        REQUIRE(found != nullptr);
        REQUIRE(found->tree == v2.ir.tree);
        REQUIRE(found->tree != v1.ir.tree);
        REQUIRE(found->arena == v2.ir.arena);
        const core::Result<u32> r = scene::InstantiateLevel(h, cmds);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 2); // 实例化消费覆盖后 IR
        Flush(world);
        REQUIRE(scene::DestroyLevel(h, cmds) == 2);
        Flush(world);
        REQUIRE(DeltaLog().empty()); // v2 零引用 → 零提交
    }
}

// =============================================================================
// t05 —— 引用守恒 [stress]：关卡切换 STRESS_SCALE 次净额守恒（P1-6）+ 往返 delta
//         按次对账；全程 steady_clock 截止时间（25s）退出
// =============================================================================
TEST_CASE("scene_in.t05 关卡切换往返引用守恒对账", "[stress]") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);
    ClearDeltas();
    CompactDeadRoots(world); // 压实前序残留死根 → 稳定基线

    const u32 roots0 = RootCount(world);

    // 3 个 Level（3 个独立会话键）轮转切换；每 Level 单实体单引用
    const asset::Guid guids[3] = {MakeGuid(0x5A00000000000001ull, 0x0000000000000051ull),
                                  MakeGuid(0x5A00000000000002ull, 0x0000000000000052ull),
                                  MakeGuid(0x5A00000000000003ull, 0x0000000000000053ull)};
    IrEntitySpec s0;
    s0.refs.push_back(GuidText(guids[0]));
    IrEntitySpec s1;
    s1.refs.push_back(GuidText(guids[1]));
    IrEntitySpec s2;
    s2.refs.push_back(GuidText(guids[2]));
    ScopedLevelIr lv0({s0}, 401);
    ScopedLevelIr lv1({s1}, 402);
    ScopedLevelIr lv2({s2}, 403);
    const scene::LevelHandle handles[3] = {lv0.handle, lv1.handle, lv2.handle};

    long long used[3] = {0, 0, 0};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(25000);
    auto cmds = world.Commands();

    for (u32 i = 0; i < STRESS_SCALE; ++i) {
        REQUIRE(std::chrono::steady_clock::now() < deadline); // 截止时间退出（陷阱-12）
        const u32 k = i % 3;
        const core::Result<u32> r = scene::InstantiateLevel(handles[k], cmds);
        REQUIRE(r.IsOk());
        REQUIRE(r.value == 1);
        Flush(world);
        ++used[k];
        // 返修单 #2-③（tw 侧断言口径缺陷，非实现缺发 delta）：原断言
        // DeltaNet==used[k] 把"累计实例化次数"当"在飞净额"——每轮销毁后净额归 0
        // （DestroyLevel -1 批对消），故第 2 轮起在飞净额恒为 1（实测 1==2 与该
        // 口径完全吻合）。实现侧 SubmitRefBatch(collected,...) 仅提交本次新增段
        // （instantiate.cpp:334 collected={range.begin,pool.Size()}，非整区间重提交），
        // 累计口径用 DeltaPosCount 承载。
        REQUIRE(DeltaPosCount(guids[k].hi, guids[k].lo) == used[k]); // 累计 +1 按次（每次实例化恰一批）
        REQUIRE(DeltaNet(guids[k].hi, guids[k].lo) == 1); // 本轮在飞净额（前轮已 -1 对消）
        REQUIRE(scene::DestroyLevel(handles[k], cmds) == 1);
        Flush(world);
        CompactDeadRoots(world); // 防 RootSet 1024 容量耗尽（销毁残留死根）
        REQUIRE(RootCount(world) == roots0);
        REQUIRE(DeltaNet(guids[k].hi, guids[k].lo) == 0); // 往返净额守恒
        REQUIRE(DeltaNegCount(guids[k].hi, guids[k].lo) == used[k]); // 累计 -1 按次
    }

    // 终态：全 guid 净额 0、正负条数对称、总条目数 = 2×STRESS_SCALE
    for (u32 k = 0; k < 3; ++k) {
        REQUIRE(DeltaNet(guids[k].hi, guids[k].lo) == 0);
        REQUIRE(DeltaPosCount(guids[k].hi, guids[k].lo) == used[k]);
        REQUIRE(DeltaNegCount(guids[k].hi, guids[k].lo) == used[k]);
    }
    REQUIRE(DeltaLog().size() == static_cast<size_t>(2) * STRESS_SCALE);
    REQUIRE(RootCount(world) == roots0);
}

// =============================================================================
// t06 —— 并发：[Game] 单线程口径（无并发实例化入口——结构面唯一合法通道 = 主线程
//         CommandBuffer 入队，ECS-R04，t02~t05 全部主线程执行即口径承载）；
//         DestroyLevel 与 [Any] 查询并发代际句柄安全（reader 线程带 steady_clock
//         截止时间退出，陷阱-12）
// =============================================================================
TEST_CASE("scene_in.t06 销毁与 Any 查询并发代际句柄安全") {
    ScopedEcs guard;
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);
    ClearDeltas();

    // IR：1 根实体 + 2 子实体 = 3 实体 1 根
    IrEntitySpec root;
    root.children.resize(2);
    ScopedLevelIr lev({root}, 501);

    const u32 roots0 = RootCount(world);
    const u64 ents0 = world.QueryStats().entityCount;

    auto cmds = world.Commands();
    const core::Result<u32> r = scene::InstantiateLevel(lev.handle, cmds);
    REQUIRE(r.IsOk());
    REQUIRE(r.value == 3);
    Flush(world);
    REQUIRE(world.QueryStats().entityCount == ents0 + 3);

    const scene::RootSetPayload rs = RootsCopy(world);
    REQUIRE(rs.count == roots0 + 1);
    const ecs::Entity root0 = rs.roots[rs.count - 1];
    REQUIRE(world.IsAlive(root0));

    // reader 线程：[Any] 只读查询面（IsAlive 代际校验 / GetSingletonRead /
    // GetRootEntities 根集快照），与主线程 DestroyLevel 并发——代际句柄语义下
    // 悬垂句柄查询安全（不崩溃、死亡即 false）。
    std::atomic<bool> stop{false};
    std::atomic<bool> readerFailed{false};
    std::atomic<bool> sawDead{false};
    // 返修单 #4（-O2 闸门口径）：sawDead 为悬垂窗口概率面（-O2 下销毁+Flush 执行序
    // 变快，reader 轮询可错过窗口）→ 降级软观测；契约牙齿改无竞态锚点硬化：
    // 主线程 Flush 后置 postFlush（seq_cst release 点），reader 先 acquire 该标志
    // 再读 IsAlive——post 后任何活体读 = 旧句柄复活违约（acquire/release 保证
    // 主线程销毁写入对 reader 可见，构建档位无关）→ sawLiveAfterPost 硬断言。
    std::atomic<bool> postFlush{false};
    std::atomic<bool> sawLiveAfterPost{false};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    std::thread reader([&]() {
        ecs::World& w = ecs::ECS::GetWorld(); // 按引用捕获，join 先于作用域退出（陷阱-8）
        while (!stop.load(std::memory_order_relaxed)) {
            if (std::chrono::steady_clock::now() > deadline) {
                readerFailed.store(true);
                break;
            }
            const bool post = postFlush.load(std::memory_order_acquire); // 先取 release 点
            const bool alive = w.IsAlive(root0); // [Any] 代际句柄查询（post 后须恒 false）
            const scene::RootSetPayload* rsp = w.GetSingletonRead<scene::RootSetPayload>();
            (void)rsp;
            const ecs::Span<const ecs::Entity> roots = scene::GetRootEntities(); // [Any]
            if (roots.count > 0) {
                (void)roots[roots.count - 1];
            }
            if (!alive) {
                sawDead.store(true); // 软观测（概率面）
            }
            if (post && alive) {
                sawLiveAfterPost.store(true); // 代际违约观测（硬断言锚）
            }
        }
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(10)); // 有界让位（THR-R08 无无限等待）
    const u32 destroyed = scene::DestroyLevel(lev.handle, cmds); // [Game] 主线程
    Flush(world);
    postFlush.store(true); // release 点：此后 reader 对旧句柄的活体读 = 契约违约
    stop.store(true);
    reader.join();

    // 契约牙齿（硬断言，无竞态锚点）：
    REQUIRE(destroyed == 3);
    REQUIRE_FALSE(readerFailed.load()); // reader 全程查询零崩溃 + 截止时间内收敛
    REQUIRE_FALSE(sawLiveAfterPost.load()); // 代际语义自洽：postFlush 后旧句柄不复活
    REQUIRE_FALSE(world.IsAlive(root0)); // 主线程代际语义：销毁后旧句柄死亡
    // sawDead 降级软观测（返修单 #4 口径 1）：悬垂窗口观测为概率面，非契约承诺——
    // 契约承诺面 = "销毁→旧句柄查询安全返回（不崩、不返回悬垂活体）"，由上行
    // 硬断言承载（WARN 不计入失败判据）。
    WARN("t06 sawDead=" << (sawDead.load() ? "true" : "false")
                        << "（悬垂窗口概率面软观测——返修单 #4 口径 1）");
    REQUIRE(scene::DestroyLevel(lev.handle, cmds) == 0); // 重复销毁零处置
    Flush(world);
}
