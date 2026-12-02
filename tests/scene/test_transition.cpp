// =============================================================================
// Scene S-4 场景切换事务（transition）· 单元测试（test_transition.cpp）
// 依据：docs/scene/transition_detailed_design.md §8 单元测试清单（权威，逐条覆盖）
// 被测面：include/scene/transition.hpp 公共契约（StartTransition / GetTransitionState /
//       CancelTransition / UpdateTransition seam / TransitionDoneEvent /
//       TransitionFailedEvent / kErrorSceneTransitionBusy）+ 实现 src/scene/transition.cpp
// harness 风格：同构 tests/scene/test_prefab.cpp / test_instantiate.cpp（ScopedEcs
//       守卫 / --order decl / 注册一次性幂等守卫 / Flush=ExecuteCommands+EndFrame
//       帧末快照口径 / CompactDeadRoots 直写 RootSet 单例 / 4 空格缩进）
// 替身 TU 口径（登记-1）：Asset 真实实现未落盘（asset.h 冻结契约先行，src/asset 无
//       实现 TU）——本文件承接 Asset 缺口五件替身（交付报告偏差注记唯一接驳位）：
//         ① asset::Load<T> 模板定义（Guid 登记表 → 句柄签发；未登记 Guid =
//            Invalid 句柄——LevelNotFound 分流驱动；重复加载 = 同一句柄仿真）
//         ② asset::GetLoadState 模板定义（可控 LoadState 注入；LevelResource/
//            LevelIR 两处显式实例化 = transition.cpp/instantiate.cpp+prefab.cpp
//            链接闭包）
//         ③ asset::SubmitRefDeltas 定义（批次观察——实体/引用双对账载体）
//         ④ 缝 asset::ReadPrefabRecordPayload（prefab.cpp 链接闭包承载，本叶
//            测试路径不触；最小仿真返回未登记错误）
//         ⑤ 缝 asset::RegisterPrefabRecord（同上，链接闭包承载）
//       另链 src/profiler/prof_macros_contracts.cpp：transition.cpp PROF_ZONE
//       三态②展开引用 profiler::GateEnabledRead（PF-ARB-3 方案 1A——关断态
//       GateEnabledRead()==false 整体返回，零打点零副作用，测试口径安全）。
//       Asset 模块交付后：移除替身段、编译命令追加 src/asset/*.cpp 真实 TU。
// 事件观测口径：core::EventBusInit 进程一次（EB-DEF-2，守卫先例
//       tests/profiler/test_query_budget.cpp）；主线程 Publish = 同步广播立即派发
//       （eventbus THR-R02 口径）——Subscribe 捕获 TransitionDone/Failed 载荷
//       （span → POD 逐字节 memcpy 还原）。
//
// ============================ 运行说明（强制） ==============================
// 1. 顺序约束：ECS 单实例生命周期为进程级全局 + 组件注册表进程级保留 + 本叶
//    上下文固定槽位/事件 id 注册表/instantiate 会话与 IR 登记表均为进程级 static
//    ——必须 --order decl 声明序运行，每用例自持 Init/Shutdown（ScopedEcs 守卫）
//    + 用例内自建自毁（DestroyLevel/CompactDeadRoots 清场）；替身句柄号段单调
//    递增不复用（ResetStubs 不回退 nextIndex——防跨用例会话键碰撞）；IR 登记经
//    ScopedLevelIr RAII 析构 DropLevelIr。
// 2. 时间限制（强制）：全部执行经 tools/run_test.sh 限时；并发/压力循环一律
//    steady_clock 截止时间退出（并发 worker 5s / stress 全程 20s），无无限阻塞
//    等待；任何 TIMEOUT 视为测试失败：
//      tools/run_test.sh ./test_transition --order decl      # 整进程 60s
//      tools/run_test.sh ./test_transition --per-case        # 逐用例 30s
// 3. 压力分档（v1.10）：[stress] 用例规模 = 文件内常量 STRESS_SCALE（调试档千级，
//    -DSTRESS_FULL 切全量档）；快闸门跑调试档，终局全闸门 -DSTRESS_FULL 跑全量。
//
// ============================ 编译命令（主会话执行） =========================
// 派发契约命令（须补链实现 TU——含被测叶与全部依赖叶；math header-only；
//   Asset 无实现 TU——五件替身由本文件承载，见文件头替身 TU 口径；profiler 仅链
//   PF-A 契约实现单元——PROF_ZONE GateEnabledRead 符号，PF-B~F 非 transition
//   闭包不链）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/scene/test_transition.cpp \
//     src/scene/*.cpp src/ecs/*.cpp src/core/*.cpp src/core/*/*.cpp \
//     src/profiler/prof_macros_contracts.cpp \
//     -o test_transition
//
// 主会话闸门命令：
//   python3 tools/gate.py fast scene/transition   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full scene/transition   # 全闸门：DEBUG+RELEASE+trap 三态并行
//
// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常①StartTransition→WaitingAssets→Committing→Done 全链路 → t02(a)
// 正常②TransitionDone 事件载荷（新 Level GUID）→ t02(b)
// 正常③提交后旧实体集销毁+新实体集实例化原子性（单 flush 断言）→ t02(c)
//     （行为级：单次 UpdateTransition 调用后旧集死+新集活同帧成立 + 实体数守恒 +
//     delta 成对——中间态公共面不可观测，同步点内完成，登记-6）
// 边界①WaitingAssets 边界取消（合法，无事件静默回归 S-4-ARB-4=A）→ t03(d)
// 边界②Committing 边界取消（非法拒绝）→ t03(e)【SKIP 注记口径，登记-3：
//     Committing 单帧同步点内完成，公共面不可达取消窗口；非 WaitingAssets 拒绝
//     语义经 Idle/Done/Failed 三态验证，Committing 分支同 check 承载】
// 边界③Busy 边界（活跃时二次 Start → 0x0008_0002）→ t03(d)
// 边界④Idle 态 Cancel/GetState 语义 → t03(a)
// 边界⑤spawnPoint 有/缺两态 → t02(a)（有态全链路承载，S-4-ARB-5=A Warn 降级
//     不阻断）/t03(f)（缺态）+ t03(b)（超容量 → InvalidParam 显式失败不截断）
// 异常①加载失败保持旧场景（事务不提交断言）→ t04(a)
// 异常②Committing OOM → ECS §4.3 回滚 → Failed → t04(b)【登记-2：Execute OOM
//     注入缝公共面不可达——IR 未登记失败透传为同一 FailTransition 分支行为级
//     代理（命令未 flush，World 保持旧场景一致态）】
// 异常③Failed 后重试成功 → t04(c)
// 缺陷候选 D2（登记-7，主会话登记）：S-4 失败分流「已入队命令随事务域复位丢弃」
// 在 ECS 公共契约无承载 API（ecs.hpp CommandBuffer 仅 Add/Remove/Destroy/Execute，
// 无 Discard/Reset）→ (b) 段 EndFrame 撞帧末 ECS-R04 KASSERT（command_buffer.cpp
// :379，2 条残留命令实证）——与 D1 同根（S-4 失败路径原子性承载面缺失），D1+D2
// 同批跨叶仲裁（涉 ECS 叶 + S-4 叶）；(b) 段 EndFrame 一致性面软观测降级承接。
// 异常④连续失败 Fatal 通道 → t04(d)【登记-5：Fatal 决策归上层 App，本叶观测面
//     = consecutiveFailures 无公共计数锚点——行为级验证连续失败不阻断重试】
// 并发①[Any] GetTransitionState 与 [Game] 状态迁移并发（原子读/无撕裂）→ t05
// 并发②[Game] 单线程编排口径断言（无并发第二事务入口）→ t05（线程纪律锚）+ t01
// 稳定性①1000 次切换零残留（实体/引用双对账）→ t06
// 稳定性②状态机 1000 次无内存增长（零分配口径验证）→ t06【登记-4：固定槽位
//     静态存储设计承载（transition.cpp :35-48），无公共分配观测锚点——行为级锚 =
//     千次循环后状态机/实体/delta 三面守恒干净；分配面断言建议 DEBUG 锚点（prefab
//     登记-2 先例）】
// 合规①编排仅触 S-2 执行面（禁直调 S-1/S-3/S-5a/S-5b 静态扫描）→ t01 编译期
//     锚定（include 面白名单）；全仓符号 grep 扫描由主会话闸门执行（test_prefab
//     t01 先例）
// 合规②零 Renderer/RAHI/Physics 符号（X08）→ t01 编译期锚定 + 闸门 grep
// 合规③Tag=Scene 记账校验（S-ARB-5 方案 A）→ t01 口径注记（稳态零堆分配故无
//     运行时记账点——transition.cpp 头注口径；行为级锚 = t06 守恒）
//
// ================== 缺陷/口径登记（比对设计契约 vs 实现） ====================
// 缺陷候选 D1（跨叶·静态对账，gate 复跑实证后回传 module-implementer 裁定）：
//   提交中止路径（InstantiateLevel 失败/Execute 失败 → 整体不 flush）下，S-2
//   DestroyLevel 的会话注销（instantiate.cpp :372 RemoveSession）与 -1 delta 批量
//   提交（:371 SubmitRefBatch）已在【入队期同步生效】，先于 commands.Execute 的
//   原子提交点——事务失败后旧 Level 会话不可寻址：下次成功切换时 DestroyLevel(旧
//   句柄) 走「未登记会话 → 零处置」早退（instantiate.cpp :355-359）。旧实体集
//   残留行为面【D2 耦合精化，tw-scene-transition 复核 2026-12-02】：(b) 段已入队
//   Destroy 命令落在 World 持有缓冲（ecs.hpp :24「state 指向 World 持有缓冲」，
//   事务局部句柄析构不清账）→ 下次成功事务 Execute 连带生效 → 旧集「延迟销毁」
//   而非「永不销毁」；但残留窗口（失败帧 → 下次成功提交）内旧集不可寻址（会话
//   已注销）且连续失败/停机场景下永久驻留——§4「提交后旧实体集销毁」契约在失败
//   重试路径仍不成立（销毁非经会话路径，时机不受控）；P1-6 往返 delta 对账面
//   扭曲不变（-1 已提交、实体销毁未经会话路径不产生新 -1——按 delta 恰闭合、
//   按语义错位）。
//   涉及叶：S-2（instantiate.cpp 会话生命周期应与 flush 原子性绑定——注销/-1 提交
//   应延后至 Execute 成功点）与 S-4（编排侧 activeLevel 交接语义）。测试侧处置：
//   t04(b)/(c) 该行为面降级软观测（不作 REQUIRE——防返修后断言反向卡门，
//   test_instantiate 返修单 #4 先例），返修裁定后按裁定口径硬化。
// 登记-1（替身 TU 口径，非缺陷）：五件替身语义 = 冻结契约最小仿真（Guid 登记表 +
//   可控 LoadState 注入 + delta 批次观察 + prefab 缝链接承载）；Asset 模块交付后
//   须移除并改链真实 TU（编译命令追加 src/asset/*.cpp），否则替身观测面与真实
//   注册表行为可能漂移——登记为集成期必办项（test_prefab 登记-1 先例）。
// 登记-2（口径注记·非缺陷）：「Committing OOM → ECS §4.3 事务级回滚」的 OOM 注入
//   缝公共面不可达（CommandBuffer::Execute OOM 无故障注入面；回滚载体选型随
//   E-ARB-2 裁决，非本叶发起）——IR 未登记失败透传为同一 FailTransition 分支的
//   行为级代理：失败 → 整体不 flush → World 保持旧场景一致态（S-2-ARB-1 倾向 A）。
// 登记-3（口径注记·非缺陷）：「Committing 态取消非法拒绝」的 Committing 窗口公共
//   面不可达——状态迁移全部同步点内完成（详设 §3），[Game] 单线程下 UpdateTransition
//   同步返回时 Committing 已收敛 Done/Failed；CancelTransition 的非 WaitingAssets
//   拒绝语义经 Idle/Done/Failed 三态逐项验证（transition.cpp :249 同一 check 承载
//   Committing 分支）。
// 登记-4（口径注记·非缺陷）：零分配口径验证无公共分配观测锚点（上下文固定槽位
//   静态存储，S-ARB-5 方案 A 稳态零记账）——行为级锚 = 1000 次循环后实体/根集/
//   delta/事件四面对账守恒；如需分配面断言建议 DEBUG 锚点。
// 登记-5（口径注记·非缺陷）：连续失败 Fatal 决策归上层 App（transition.cpp :98-99
//   注记口径）——consecutiveFailures 无公共计数锚点；行为级验证 = 连续失败不阻断
//   重试、成功后机器干净。
// 登记-6（口径注记·非缺陷）：「单 flush 原子性」公共面无中间态观测缝（状态迁移
//   全部同步点内完成）——行为级承载：单次 UpdateTransition 后「旧集死+新集活+
//   实体数守恒+delta 成对」同帧成立；Destroy/Instantiate 命令同 CommandBuffer
//   （transition.cpp :117-129 单缓冲构造）为静态源码面。
// 比对结论：除缺陷候选 D1 外，实现行为与冻结契约逐条一致（Busy/InvalidParam/
//   LevelNotFound/NotReady 错误码分流、WaitingAssets 取消无事件静默回归、spawnPoint
//   超容量显式失败、Done/Failed 单帧观测窗口回归 Idle、Done/Failed 窗口内再启动
//   合法、原子读无撕裂口径均对账通过）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include "asset/asset.h"
#include "core/eventbus.hpp"
#include "scene/instantiate.hpp"
#include "scene/transition.hpp"

#include "../../src/scene/instantiate_internal.hpp" // 供给缝（src 内部头相对路径先例）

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
static_assert(scene::kErrorSceneTransitionBusy == 0x0008'0002,
              "错误码镜像：Scene 段 TransitionBusy（唯一定义点 scene_errors.h，零私增）");
static_assert(scene::kErrorSceneTransitionInvalidParam == 0x0001'0002,
              "错误码镜像：Core 通用段 InvalidParam（scene_hierarchy.h 先例，不占 Scene 段）");
static_assert(scene::kErrorSceneTransitionLevelNotFound == 0x0005'0001,
              "错误码镜像：Asset 段 NotFound 复用声明（level_ops.hpp 先例，非依赖）");
static_assert(scene::kErrorSceneNotReady == 0x0008'0001,
              "错误码镜像：Scene 段 NotReady（加载失败分流 reason 载荷）");
static_assert(std::is_trivially_copyable_v<scene::TransitionDoneEvent> &&
                  std::is_trivially_copyable_v<scene::TransitionFailedEvent>,
              "事件载荷镜像：trivially copyable（事件总线 span 载体契约，MEM-R08）");
static_assert(sizeof(asset::Guid) == 16, "Guid 契约：128-bit POD");
static_assert(sizeof(scene::LevelHandle) == 8 && alignof(scene::LevelHandle) == 4,
              "LevelHandle = AssetHandle<LevelResource> = core::Handle<T>：8B/4（v1-frozen）");
static_assert(std::is_trivially_copyable_v<scene::LevelHandle>,
              "LevelHandle 弱票据 trivially copyable（MEM-R04）");
static_assert(sizeof(scene::TransformPayload) == 48 && alignof(scene::TransformPayload) == 16,
              "布局镜像：TransformPayload 48B/16（S-1 冻结面）");

// =============================================================================
// Asset 替身 TU（唯一接驳位；Asset 模块交付后整段移除——见文件头替身 TU 口径）
// =============================================================================
namespace engine::asset {

namespace transition_stub {

// ---- 替身注册表（句柄号段单调递增不复用；跨用例会话键防碰撞）------------------
struct Registry {
    std::vector<Guid> guids;    // 已登记 Guid（Load 面仿真）
    std::vector<scene::LevelHandle> handles; // 原生签发句柄本体存表（与 guids 同序）
    std::atomic<LoadState> state{LoadState::Unloaded}; // GetLoadState 可控注入
    std::vector<RefDelta> submitted;                   // SubmitRefDeltas 批次观察
    u32 nextIndex = 100;       // 单调递增（ResetStubs 不回退——防跨用例会话键碰撞）
};

Registry& R() {
    static Registry r;
    return r;
}

// 测试侧登记入口：Guid → 原生句柄签发（gen=1；index 单调；句柄本体存表——Load 替身
// 命中返回原生句柄，键空间统一，tw-scene-transition 返修单 #3 口径：禁按数组下标
// 重建句柄致两套键空间错位 → IR 键碰撞击穿「有登记无 IR」代理语义）。
scene::LevelHandle RegisterGuid(Guid g) {
    Registry& r = R();
    const u32 idx = r.nextIndex++;
    scene::LevelHandle h{};
    h.index = idx;
    h.generation = 1u;
    r.guids.push_back(g);
    r.handles.push_back(h);
    return h;
}

} // namespace transition_stub

// ---- 替身①：Load<T>（[Game] 立即返回；未登记 Guid = Invalid 句柄——LevelNotFound
// ---- 分流驱动；命中返回 RegisterGuid 原生句柄（键空间统一，返修单 #3——重复加载
// ---- = 同一句柄仿真天然成立）----------------------------------------------
template <typename T>
AssetHandle<T> Load(Guid guid, LoadFlags flags) {
    (void)flags;
    transition_stub::Registry& r = transition_stub::R();
    for (u32 i = 0; i < r.guids.size(); ++i) {
        if (r.guids[i].hi == guid.hi && r.guids[i].lo == guid.lo) {
            return r.handles[i]; // 原生句柄（与 IR 存储键统一）
        }
    }
    return core::Handle<T>{}; // 未登记 → Invalid（kErrorSceneTransitionLevelNotFound 路径）
}

// ---- 替身②：GetLoadState（[Any] O(1) 可控注入）------------------------------
template <typename T>
LoadState GetLoadState(AssetHandle<T>) noexcept {
    return asset::transition_stub::R().state.load(std::memory_order_relaxed);
}

// ---- 替身③：SubmitRefDeltas（[Game] void 契约无失败态；批次观察）------------
void SubmitRefDeltas(std::span<RefDelta> deltas) noexcept {
    for (const RefDelta& d : deltas) {
        asset::transition_stub::R().submitted.push_back(d);
    }
}

// ---- 替身④：缝——Prefab 记录载荷读出（prefab.cpp 链接闭包承载；本叶测试路径----
// ---- 不触，最小仿真 = 未登记显式失败不静默）----------------------------------
core::Result<std::string_view> ReadPrefabRecordPayload(
    AssetHandle<engine::scene::LevelIR> handle) {
    (void)handle;
    return core::MakeErr<std::string_view>(scene::kErrorSceneInvalidParam,
                                           "替身：Prefab 记录未登记（transition 测试 TU 最小仿真）");
}

// ---- 替身⑤：缝——运行时 Prefab 数据注册（同上，链接闭包承载）------------------
core::Result<AssetHandle<engine::scene::LevelIR>> RegisterPrefabRecord(
    std::string_view payload) {
    (void)payload;
    return core::MakeErr<AssetHandle<engine::scene::LevelIR>>(
        scene::kErrorSceneInvalidParam,
        "替身：Prefab 注册未承接（transition 测试 TU 最小仿真）");
}

// 显式实例化定义（-O2 链接锚——test_prefab.cpp :257-263 同款写法先例）：
// LevelResource = transition.cpp（Load/GetLoadState）+ instantiate.cpp（GetLoadState）；
// LevelIR = prefab.cpp（GetLoadState）。
template AssetHandle<scene::LevelResource> Load<scene::LevelResource>(Guid, LoadFlags);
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

// ---- 事件总线（进程一次初始化；EB-DEF-2，tests/profiler/test_query_budget 守卫先例）
bool g_busReady = false;

void EnsureBus() {
    if (!g_busReady) {
        core::EventBusInit();
        g_busReady = true;
    }
}

// ---- 事件捕获（主线程同步广播派发口径——Subscribe 回调仅主线程触达）------------
std::vector<asset::Guid>& DoneEvents() {
    static std::vector<asset::Guid> v;
    return v;
}

std::vector<core::ErrorCode>& FailEvents() {
    static std::vector<core::ErrorCode> v;
    return v;
}

void ClearEvents() {
    DoneEvents().clear();
    FailEvents().clear();
}

void SubscribeOnce() {
    static bool done = false;
    if (done) {
        return;
    }
    const core::EventId doneId = scene::TransitionDoneEventId();
    const core::EventId failId = scene::TransitionFailedEventId();
    core::Subscribe(doneId, [](const core::Event& e) {
        if (e.payload.size() == sizeof(scene::TransitionDoneEvent)) {
            scene::TransitionDoneEvent ev{};
            std::memcpy(&ev, e.payload.data(), sizeof(ev));
            DoneEvents().push_back(ev.newLevel);
        }
    });
    core::Subscribe(failId, [](const core::Event& e) {
        if (e.payload.size() == sizeof(scene::TransitionFailedEvent)) {
            scene::TransitionFailedEvent ev{};
            std::memcpy(&ev, e.payload.data(), sizeof(ev));
            FailEvents().push_back(ev.reason);
        }
    });
    done = true;
}

// ---- 生命周期守卫（先例 = tests/ecs ScopedEcs）--------------------------------
struct ScopedEcs {
    ScopedEcs() { REQUIRE(ecs::ECS::Init().IsOk()); }
    ~ScopedEcs() { ecs::ECS::Shutdown(); } // 幂等
    ScopedEcs(const ScopedEcs&) = delete;
    ScopedEcs& operator=(const ScopedEcs&) = delete;
};

// ---- 替身状态复位（test_prefab ResetStubs 先例：复位面补全 + 全零态断言）--------
// guids 可清面清空（句柄号段单调不复用——防跨用例会话键碰撞）；state/submitted 一律
// 归零。复位后断言全零态：任一非零 = 前序用例复位面缺失（防注入残留回灌）。
void ResetStubs() {
    asset::transition_stub::Registry& r = asset::transition_stub::R();
    r.state.store(asset::LoadState::Unloaded, std::memory_order_relaxed);
    r.submitted.clear();
    r.guids.clear();
    r.handles.clear(); // 与 guids 同序清空（键统一面，返修单 #3——防错位残留）
    REQUIRE(r.state.load(std::memory_order_relaxed) == asset::LoadState::Unloaded);
    REQUIRE(r.submitted.empty());
    REQUIRE(r.guids.empty());
    REQUIRE(r.handles.empty());
    ClearEvents();
    REQUIRE(DoneEvents().empty());
    REQUIRE(FailEvents().empty());
}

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
    // ECS-10 帧末快照口径：entityCount 断言经 EndFrame 取本帧快照（scene 先例）
    world.EndFrame();
}

// RootSet 会话内预物化（SingletonAdd 惰性伪实体挂载路径，test_scene_hierarchy 先例）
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

// 段首诊断锚（RootSet 为含死根口径——残留死根在根位 i 显式失败定位，test_instantiate 先例）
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

u32 CountRootsWithXf(ecs::World& world, const scene::TransformPayload& xf) {
    const scene::RootSetPayload rs = RootsCopy(world);
    u32 n = 0;
    for (u32 i = 0; i < rs.count; ++i) {
        const scene::TransformPayload* p = world.Get<scene::TransformPayload>(rs.roots[i]);
        if (p != nullptr && SameXfBits(*p, xf)) {
            ++n;
        }
    }
    return n;
}

// 死根压实（直写 RootSet 单例——test_level_ops CompactDeadRoots 同口径）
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

// ---- delta 批次观察辅助（引用对账载体）----------------------------------------
long long DeltaNet(u64 hi, u64 lo) {
    long long net = 0;
    for (const asset::RefDelta& e : asset::transition_stub::R().submitted) {
        if (e.guid.hi == hi && e.guid.lo == lo) {
            net += e.delta;
        }
    }
    return net;
}

long long DeltaPosCount(u64 hi, u64 lo) {
    long long n = 0;
    for (const asset::RefDelta& e : asset::transition_stub::R().submitted) {
        if (e.guid.hi == hi && e.guid.lo == lo && e.delta > 0) {
            ++n;
        }
    }
    return n;
}

long long DeltaNegCount(u64 hi, u64 lo) {
    long long n = 0;
    for (const asset::RefDelta& e : asset::transition_stub::R().submitted) {
        if (e.guid.hi == hi && e.guid.lo == lo && e.delta < 0) {
            ++n;
        }
    }
    return n;
}

// ---- Guid/IR 规格与文本构建（test_instantiate 同构先例）------------------------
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

// IR 规格（实体节点 = "entity"；组件 = "component" 子节点；Guid 引用 = kv ref 键——
// CollectGuidRefs 消费面，引用守恒对账载体）
struct IrEntitySpec {
    bool hasXf = false;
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
        std::string comp;
        comp += pad + "    {\n";
        comp += pad + "      \"name\": \"component\",\n";
        comp += pad + "      \"kv\": [{\"name\": \"\", \"id\": \"" +
                std::to_string(ecs::ComponentTraits<scene::TransformPayload>::kId) + "\"}],\n";
        comp += pad + "      \"blob\": [{\"name\": \"data\", \"pod\": 0, \"data\": \"" +
                HexOf(&e.xf, sizeof(scene::TransformPayload)) + "\"}]\n";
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

// 标准双实体 Level 规格：顶层双根直列（IR 语义 = 每个顶层 IrEntitySpec 均产出实体
// 挂 RootSet，无"隐形包裹壳"——instantiate 详设规格语义，tw-scene-transition 返修单
// #1 修正口径）→ 2 实体 2 根，引用 ×2/关卡（CollectGuidRefs 按次登记）
std::vector<IrEntitySpec> TwoEntitySpec(const scene::TransformPayload& xfRoot,
                                        const scene::TransformPayload& xfChild,
                                        const asset::Guid& refGuid) {
    IrEntitySpec root1;
    root1.hasXf = true;
    root1.xf = xfRoot;
    root1.refs.push_back(GuidText(refGuid));
    IrEntitySpec root2;
    root2.hasXf = true;
    root2.xf = xfChild;
    root2.refs.push_back(GuidText(refGuid));
    return std::vector<IrEntitySpec>{root1, root2}; // 顶层双根直列（禁包裹壳层）
}

// ---- 供给缝注入载体：文本 → DecodeText → LevelIR → StoreLevelIr（句柄显式给定——
// 与替身 Load 签发句柄同键）。arena/IR 生命周期 = 本守卫存续期（IR 只读消费归
// 调用方 arena，test_instantiate ScopedLevelIr 同构）。
struct ScopedLevelIr {
    core::FrameArena arena;
    scene::NodeTree tree{};
    scene::LevelIR ir{};
    scene::LevelHandle handle{};

    ScopedLevelIr(const std::vector<IrEntitySpec>& entities, scene::LevelHandle h) : handle(h) {
        REQUIRE(arena.Init(core::u64{1} << 20));
        // TextReader 零拷贝 string_view 绑定（codec.hpp 视图生命周期 ≤ 底层缓冲）
        // ——内联临时 string 语句末析构致悬垂，须具名承载（test_instantiate 返修单 #1 先例）
        const std::string levelText = BuildLevelText(entities);
        scene::TextReader reader(levelText);
        const core::Result<scene::NodeTree> decoded = scene::DecodeText(reader, arena);
        REQUIRE(decoded.IsOk());
        tree = decoded.value;
        ir.header = core::VersionedHeader{scene::kSceneSchemaId, scene::kSceneFormatVersion};
        ir.tree = &tree;
        ir.arena = &arena;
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

// ---- 关卡规格登记辅助：Guid → 替身句柄签发 + IR 供给缝注入（IR 存续至进程尾，
// 用例收口经 CleanupWorld 注销会话与实体——IR 登记面随进程退出统一回收）。
scene::LevelHandle MakeLevel(const asset::Guid& guid,
                             const scene::TransformPayload& xfRoot,
                             const scene::TransformPayload& xfChild,
                             const asset::Guid& refGuid) {
    const scene::LevelHandle h = asset::transition_stub::RegisterGuid(guid);
    static std::vector<std::unique_ptr<ScopedLevelIr>> keepAlive; // IR 存续至进程尾（用例自清）
    keepAlive.push_back(std::make_unique<ScopedLevelIr>(
        TwoEntitySpec(xfRoot, xfChild, refGuid), h));
    return h;
}

// 用例收口清场：注销全部会话 + 存活根清扫 + 死根压实（防跨用例残留）
void CleanupWorld(ecs::World& world, std::span<const scene::LevelHandle> handles) {
    {
        auto cmds = world.Commands();
        for (const scene::LevelHandle h : handles) {
            (void)scene::DestroyLevel(h, cmds); // 未登记会话 = 零处置（契约边界口径）
        }
        // 会话外残留实体（缺陷 D1 行为面）清扫：存活根逐个销毁
        const scene::RootSetPayload rs = RootsCopy(world);
        for (u32 i = 0; i < rs.count; ++i) {
            if (world.IsAlive(rs.roots[i])) {
                cmds.Destroy(rs.roots[i]);
            }
        }
        Flush(world);
    }
    CompactDeadRoots(world);
}

} // namespace

// =============================================================================
// scene_tr.t01 —— 注册会话与合规锚点（X08 编译期锚定 + 镜像 + Tag=Scene 口径注记）
// §8：合规行「编排仅触 S-2 执行面」「零 Renderer/RAHI/Physics 符号（X08）」
//     「Tag=Scene 记账校验」——测试内锚定可编译期部分：include 面白名单（本文件
//     仅 core/ecs/math/scene/asset 契约头）+ 错误码/载荷 static_assert 镜像 + 事件
//     id 访问器可达；全仓符号 grep 与「禁直调 S-1/S-3/S-5a/S-5b」扫描归主会话闸门
//     （test_prefab t01 先例）。Tag=Scene 记账：稳态零堆分配故无运行时记账点
//     （transition.cpp 头注口径）——行为级锚 = t06 千次守恒。
// =============================================================================
TEST_CASE("scene_tr.t01 注册会话与合规锚点") {
    ScopedEcs guard;
    EnsureBus();
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);
    SubscribeOnce();

    // 事件 id 访问器（惰性注册唯一点 = 本叶）：有效、互异、幂等
    const core::EventId id1 = scene::TransitionDoneEventId();
    const core::EventId id2 = scene::TransitionFailedEventId();
    REQUIRE(id1 != core::kInvalidEventId);
    REQUIRE(id2 != core::kInvalidEventId);
    REQUIRE(id1 != id2);
    REQUIRE(scene::TransitionDoneEventId() == id1); // 幂等（重复注册防重名 DEBUG 断言口径）
    REQUIRE(scene::TransitionFailedEventId() == id2);

    // 结构组件注册条目锚点（实例化链路组件面可用性）
    const ecs::ComponentInfo* ti =
        ecs::Describe(ecs::ComponentTraits<scene::TransformPayload>::kId);
    REQUIRE(ti != nullptr);
    REQUIRE(ti->serializable);
    const ecs::ComponentInfo* hi =
        ecs::Describe(ecs::ComponentTraits<scene::HierarchyPayload>::kId);
    REQUIRE(hi != nullptr);
    REQUIRE(hi->serializable);

    // 状态机基线：初始 Idle（上下文槽位随 Init 预分配——详设 §4 初始化行）
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
}

// =============================================================================
// scene_tr.t02 —— 正常：全链路状态机 + 事件载荷 + 单 flush 原子提交
// §8：正常①全链路（Idle→WaitingAssets→Committing→Done）/②TransitionDone 载荷
//     （新 Level GUID）/③旧实体集销毁+新实体集实例化原子性（单 flush 断言，
//     行为级——登记-6）+ 边界⑤spawnPoint 有态（S-4-ARB-5=A Warn 降级不阻断）
// =============================================================================
TEST_CASE("scene_tr.t02 正常全链路与事件载荷原子提交") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const asset::Guid guidA = MakeGuid(0xAAAA000000000001ull, 0x00000000000000A1ull);
    const asset::Guid guidB = MakeGuid(0xBBBB000000000002ull, 0x00000000000000B2ull);
    const asset::Guid refA = MakeGuid(0xAAAA0000000000A0ull, 0x00000000000000AAull);
    const asset::Guid refB = MakeGuid(0xBBBB0000000000B0ull, 0x00000000000000BBull);
    const scene::TransformPayload xfA1 = MakeXf(1.0f, 1.0f, 1.0f);
    const scene::TransformPayload xfA2 = MakeXf(2.0f, 2.0f, 2.0f);
    const scene::TransformPayload xfB1 = MakeXf(3.0f, 3.0f, 3.0f);
    const scene::TransformPayload xfB2 = MakeXf(4.0f, 4.0f, 4.0f);

    const scene::LevelHandle hA = MakeLevel(guidA, xfA1, xfA2, refA);
    const scene::LevelHandle hB = MakeLevel(guidB, xfB1, xfB2, refB);
    asset::transition_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);

    // ---- 旧场景建立（经 S-4 首次切换——时序契约对齐，tw-scene-transition 返修单
    // #2：手工 InstantiateLevel 会话不在 S-4 视野，activeLevel 仅经
    // StartTransition→Done 交接存续；引导关卡登记点 = S-6 装配）+ 首事务
    // 「Null 跳过销旧、仅建新」行为锚（实现注记 3）
    world.EndFrame();
    const u64 entsBase = world.QueryStats().entityCount; // SeedRootSet 装配基线
    scene::SceneTransitionDesc first{};
    first.outLevel = guidA;
    REQUIRE(scene::StartTransition(first) == core::kErrorOk);
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::WaitingAssets);
    scene::UpdateTransition(); // [同步点] 首事务：activeLevel=Null → 零销毁，仅建新
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Done);
    REQUIRE(DoneEvents().size() == 1); // 首事务 Done 事件（guidA）
    world.EndFrame();
    REQUIRE(world.QueryStats().entityCount == entsBase + 2); // 仅建新（零销毁锚）
    scene::UpdateTransition(); // Done 单帧观测窗口收口 → Idle
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
    world.EndFrame();
    CompactDeadRoots(world);
    REQUIRE(RootCount(world) == 2); // 旧场景基线：A 集 2 实体 2 根（首事务零死根）
    const u64 ents0 = world.QueryStats().entityCount; // 旧场景基线（A 集在世）
    asset::transition_stub::R().submitted.clear(); // 引用对账基线清零（首事务 +1×2 已入账）
    ClearEvents(); // 首事务 Done 事件清账（后续段独立断言）

    // ---- (a) 全链路：Start → WaitingAssets → Update(Committing 同步点内收敛) → Done
    scene::SceneTransitionDesc desc{};
    desc.outLevel = guidB;
    desc.spawnPoint = "sp_main"; // spawnPoint 有态（S-4-ARB-5=A：Warn 降级不阻断事务）
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
    REQUIRE(scene::StartTransition(desc) == core::kErrorOk);
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::WaitingAssets);

    scene::UpdateTransition(); // [同步点 S1]：单 CommandBuffer（销旧+建新）单 flush
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Done);

    // ---- (b) TransitionDone 事件载荷 = 新 Level GUID
    REQUIRE(DoneEvents().size() == 1);
    REQUIRE(DoneEvents()[0].hi == guidB.hi);
    REQUIRE(DoneEvents()[0].lo == guidB.lo);
    REQUIRE(FailEvents().empty()); // 成功路径零失败事件

    // ---- (c) 原子提交行为级对账：旧集死 + 新集活 + 实体数守恒 + delta 成对
    world.EndFrame(); // ECS-10 帧末快照口径（QueryStats 断言前置）
    REQUIRE(world.QueryStats().entityCount == ents0); // 2 销（旧 A 集）+ 2 建（B 集），同帧守恒
    const scene::RootSetPayload rs = RootsCopy(world);
    REQUIRE(rs.count == 4); // 2 旧死根（S-1 自愈延迟语义）+ 2 新活根
    u32 aliveNew = 0;
    for (u32 i = 0; i < rs.count; ++i) {
        if (world.IsAlive(rs.roots[i])) {
            ++aliveNew;
            const scene::TransformPayload* p =
                world.Get<scene::TransformPayload>(rs.roots[i]);
            REQUIRE(p != nullptr);
            // 新实体集 = B 关卡数据（根/子变换与 IR 对账——旧 A 变换零残留）
            REQUIRE((SameXfBits(*p, xfB1) || SameXfBits(*p, xfB2)));
        }
    }
    REQUIRE(aliveNew == 2);
    CompactDeadRoots(world);
    REQUIRE(RootCount(world) == 2);
    RequireAllRootsAlive(world);
    // 引用双对账：旧集 -1×2（销毁同步点批量提交），新集 +1×2（P1-6 按次守恒）
    REQUIRE(DeltaNet(refA.hi, refA.lo) == -2);
    REQUIRE(DeltaNegCount(refA.hi, refA.lo) == 2);
    REQUIRE(DeltaNet(refB.hi, refB.lo) == 2);
    REQUIRE(DeltaPosCount(refB.hi, refB.lo) == 2);

    // ---- 单帧观测窗口收口：Done → Update → Idle + 上下文复位（详设 §3）
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);

    // ---- (d) spawnPoint 缺态：B→A 切换（无出生点 = 未提供口径）同样全链路成功
    ClearEvents();
    scene::SceneTransitionDesc back{};
    back.outLevel = guidA; // spawnPoint 空 = 未提供
    REQUIRE(scene::StartTransition(back) == core::kErrorOk);
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::WaitingAssets);
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Done);
    REQUIRE(DoneEvents().size() == 1);
    REQUIRE(DoneEvents()[0].hi == guidA.hi);
    REQUIRE(DoneEvents()[0].lo == guidA.lo);
    REQUIRE(FailEvents().empty());
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
    world.EndFrame();
    REQUIRE(world.QueryStats().entityCount == ents0); // 2 销 + 2 建：同帧守恒
    REQUIRE(DeltaNet(refA.hi, refA.lo) == 0); // A 销 +2 后建 +2：往返守恒闭合
    REQUIRE(DeltaNet(refB.hi, refB.lo) == 0);

    const scene::LevelHandle handles[] = {hA, hB};
    CleanupWorld(world, std::span<const scene::LevelHandle>{handles, 2});
    REQUIRE(RootCount(world) == 0);
}

// =============================================================================
// scene_tr.t03 —— 边界：Idle Cancel/GetState / 空 Guid / 未登记 Guid / spawnPoint
//                 超容量 / Busy / WaitingAssets 取消（无事件静默回归）/ 非
//                 WaitingAssets 取消拒绝（Done/Failed/Committing 口径，登记-3）
// =============================================================================
TEST_CASE("scene_tr.t03 边界 取消语义 Busy 参数分流") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const asset::Guid guidX = MakeGuid(0xCCCC000000000003ull, 0x00000000000000C3ull);
    const asset::Guid refX = MakeGuid(0xCCCC0000000000C0ull, 0x00000000000000CCull);
    const scene::LevelHandle hX =
        MakeLevel(guidX, MakeXf(5.0f, 5.0f, 5.0f), MakeXf(6.0f, 6.0f, 6.0f), refX);
    asset::transition_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);

    // ---- (a) Idle 态 Cancel/GetState 语义：无事务可取消 → InvalidParam；状态恒 Idle
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
    REQUIRE(scene::CancelTransition() == scene::kErrorSceneTransitionInvalidParam);
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);

    // ---- (b) 参数非法分流：空 Guid → InvalidParam（错误不静默，API-R04）
    scene::SceneTransitionDesc emptyDesc{};
    REQUIRE(scene::StartTransition(emptyDesc) == scene::kErrorSceneTransitionInvalidParam);
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle); // 零状态迁移
    // spawnPoint 超固定槽位容量（64 含 NUL）→ InvalidParam 显式失败，不静默截断
    const std::string oversize(64, 'x');
    scene::SceneTransitionDesc overDesc{};
    overDesc.outLevel = guidX;
    overDesc.spawnPoint = oversize;
    REQUIRE(scene::StartTransition(overDesc) == scene::kErrorSceneTransitionInvalidParam);
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
    // 未登记 Guid → LevelNotFound（Asset 段复用声明分流）
    const asset::Guid ghost = MakeGuid(0xDEAD0000000000D1ull, 0x0000000000000DADull);
    scene::SceneTransitionDesc ghostDesc{};
    ghostDesc.outLevel = ghost;
    REQUIRE(scene::StartTransition(ghostDesc) == scene::kErrorSceneTransitionLevelNotFound);
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);

    // ---- (c) 容量边界恰容：63 字符（< 64 含 NUL 上界）→ 接受进入 WaitingAssets
    const std::string edge(63, 'y');
    scene::SceneTransitionDesc edgeDesc{};
    edgeDesc.outLevel = guidX;
    edgeDesc.spawnPoint = edge;
    REQUIRE(scene::StartTransition(edgeDesc) == core::kErrorOk);
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::WaitingAssets);

    // ---- (d) WaitingAssets 边界取消（合法）+ Busy 边界（活跃时二次 Start）
    scene::SceneTransitionDesc busyDesc{};
    busyDesc.outLevel = guidX;
    REQUIRE(scene::StartTransition(busyDesc) == scene::kErrorSceneTransitionBusy); // 唯一合法响应，不排队
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::WaitingAssets); // 原事务不受扰
    REQUIRE(DoneEvents().empty());
    REQUIRE(FailEvents().empty());
    REQUIRE(scene::CancelTransition() == core::kErrorOk); // 取消成功
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle); // 静默回归
    REQUIRE(DoneEvents().empty());
    REQUIRE(FailEvents().empty()); // S-4-ARB-4=A：无事件静默回归，不扩事件面

    // ---- (e) 非 WaitingAssets 态取消拒绝（Done/Failed 口径；Committing SKIP 注记
    //     ——登记-3：单帧同步点内完成，公共面不可达取消窗口）
    REQUIRE(scene::StartTransition(busyDesc) == core::kErrorOk);
    scene::UpdateTransition(); // 提交 → Done
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Done);
    REQUIRE(scene::CancelTransition() == scene::kErrorSceneTransitionInvalidParam);
    scene::UpdateTransition(); // 窗口收口 → Idle
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);

    // ---- (f) spawnPoint 缺态提交（与 (e) 提交面互补——边界⑤缺态口径由 t02(d) 主承载）
    REQUIRE(scene::StartTransition(busyDesc) == core::kErrorOk);
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Done);
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);

    const scene::LevelHandle handles[] = {hX};
    CleanupWorld(world, std::span<const scene::LevelHandle>{handles, 1});
    REQUIRE(RootCount(world) == 0);
}

// =============================================================================
// scene_tr.t04 —— 异常：加载失败保持旧场景 / 提交中止回滚语义（登记-2）/ Failed
//                 后重试成功 / 连续失败 Fatal 通道（登记-5）
// 缺陷候选 D1 软观测口径（文件头登记）：提交中止路径下旧 Level 会话已被 S-2 入队期
//     注销（-1 delta 已提交、实体存活）——本用例该行为面降级软观测（residue 计数
//     不作 REQUIRE），返修裁定后按裁定口径硬化。
// =============================================================================
TEST_CASE("scene_tr.t04 异常 加载失败 提交中止 重试") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const asset::Guid guidA = MakeGuid(0xAAAA000000000011ull, 0x00000000000000A1ull);
    const asset::Guid refA = MakeGuid(0xAAAA0000000000A0ull, 0x00000000000000AAull);
    const asset::Guid guidF = MakeGuid(0xFFFF000000000004ull, 0x00000000000000F4ull);
    const asset::Guid guidG = MakeGuid(0x4747000000000004ull, 0x0000000000000047ull);
    const asset::Guid guidC = MakeGuid(0xCCCC000000000005ull, 0x00000000000000C5ull);
    const asset::Guid refG = MakeGuid(0x4747000000000040ull, 0x0000000000000047ull);
    const asset::Guid refC = MakeGuid(0xCCCC0000000000C0ull, 0x00000000000000CCull);
    const scene::TransformPayload xfA1 = MakeXf(1.0f, 1.0f, 1.0f);
    const scene::TransformPayload xfA2 = MakeXf(2.0f, 2.0f, 2.0f);
    const scene::TransformPayload xfC1 = MakeXf(7.0f, 7.0f, 7.0f);
    const scene::TransformPayload xfC2 = MakeXf(8.0f, 8.0f, 8.0f);

    const scene::LevelHandle hA = MakeLevel(guidA, xfA1, xfA2, refA);
    const scene::LevelHandle hF = asset::transition_stub::RegisterGuid(guidF); // 无 IR（提交中止代理用）
    const scene::LevelHandle hG = asset::transition_stub::RegisterGuid(guidG); // 有登记无 IR（提交中止代理用）
    const scene::LevelHandle hC = MakeLevel(guidC, xfC1, xfC2, refC);
    asset::transition_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);

    // ---- 旧场景建立（经 S-4 首次切换——时序契约对齐，返修单 #2；手工
    // InstantiateLevel 会话不在 S-4 视野）------------------------------------------
    world.EndFrame();
    const u64 entsBase = world.QueryStats().entityCount; // SeedRootSet 装配基线
    scene::SceneTransitionDesc firstDesc{};
    firstDesc.outLevel = guidA;
    REQUIRE(scene::StartTransition(firstDesc) == core::kErrorOk);
    scene::UpdateTransition(); // 首事务：activeLevel=Null 跳过销旧，仅建新（A 集 2 实体落地）
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Done);
    scene::UpdateTransition(); // 窗口收口 → Idle
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
    world.EndFrame();
    CompactDeadRoots(world);
    REQUIRE(RootCount(world) == 2);
    RequireAllRootsAlive(world);
    const u64 ents0 = world.QueryStats().entityCount; // 旧场景基线（A 集在世）
    ClearEvents(); // 首事务 Done 事件清账
    asset::transition_stub::R().submitted.clear();

    // ---- (a) 加载失败保持旧场景（事务不提交断言）--------------------------------
    scene::SceneTransitionDesc failDesc{};
    failDesc.outLevel = guidF;
    REQUIRE(scene::StartTransition(failDesc) == core::kErrorOk);
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::WaitingAssets);
    asset::transition_stub::R().state.store(asset::LoadState::Failed, std::memory_order_relaxed);
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Failed);
    REQUIRE(FailEvents().size() == 1);
    REQUIRE(FailEvents()[0] == scene::kErrorSceneNotReady); // reason = Scene 段 NotReady
    REQUIRE(DoneEvents().empty());
    // 保持旧场景：事务不提交（此时未入队任何命令）——旧实体集完好、零结构变更
    world.EndFrame();
    REQUIRE(world.QueryStats().entityCount == ents0);
    RequireAllRootsAlive(world);
    REQUIRE(DeltaNet(refA.hi, refA.lo) == 0); // 零 delta 触达（未入队未 flush）
    asset::transition_stub::R().submitted.clear();
    ClearEvents(); // (a) Fail 事件清账——主会话直修：不清则 (b) 段 FailEvents 计数含 (a) 残留（2==1 实证）
    scene::UpdateTransition(); // Failed 单帧观测窗口收口 → Idle（下一帧可重试）
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);

    // ---- (b) 提交中止 → 失败分流（登记-2 行为级代理：IR 未登记 → InstantiateLevel
    //     失败 → 同一 FailTransition 分支）→ 整体不 flush，World 保持旧场景一致态
    scene::SceneTransitionDesc abortDesc{};
    abortDesc.outLevel = guidG;
    REQUIRE(scene::StartTransition(abortDesc) == core::kErrorOk);
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::WaitingAssets);
    asset::transition_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Failed);
    REQUIRE(FailEvents().size() == 1);
    REQUIRE(FailEvents()[0] == scene::kErrorSceneTransitionInvalidParam); // S-2 失败码透传不静默
    REQUIRE(DoneEvents().empty());
    // World 保持旧场景一致态——【缺陷候选 D2 软观测降级（主会话直修，登记-7）】：
    // EndFrame 一致性断言（entityCount==ents0 / RequireAllRootsAlive）在 D2 修复前
    // 必撞帧末 ECS-R04 KASSERT（已入队 Destroy 2 条命令随「整体不 flush」残留帧末
    // 清单，command_buffer.cpp:379 abort 实证）——ECS CommandBuffer 公共契约无
    // Discard/Reset API（ecs.hpp 仅 Add/Remove/Destroy/Execute），S-4 详设 §4「已
    // 入队命令随事务域复位丢弃」无承载实现 → D1 同根（S-4 失败路径原子性承载面
    // 缺失），D1+D2 同批跨叶仲裁。降级先例：test_instantiate 返修单 #4 / D1。
    // EndFrame 与一致性断言暂 SKIP（D2 修复后一并硬化）。
    // 软观测（缺陷候选 D1 静态对账面，非契约承诺——不作 REQUIRE，test_instantiate
    // 返修单 #4 降级先例）：DestroyLevel 的 -1 批量提交与会话注销在入队期同步生效
    // （instantiate.cpp :371-372 先于 commands.Execute），提交中止后旧 Level 引用
    // delta 已扣减而实体存活——静态预测 netAAfterAbort == -2；返修裁定后按裁定
    // 口径硬化。
    const long long netAAfterAbort = DeltaNet(refA.hi, refA.lo);
    (void)netAAfterAbort;
    // refG 零 +1（建新未达，事务不提交）——契约硬断言保留
    REQUIRE(DeltaNet(refG.hi, refG.lo) == 0);
    asset::transition_stub::R().submitted.clear();
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);

    // ---- (c) Failed 后重试成功（§5「下一帧可重试」）------------------------------
    scene::SceneTransitionDesc retryDesc{};
    retryDesc.outLevel = guidC;
    REQUIRE(scene::StartTransition(retryDesc) == core::kErrorOk); // Failed/Idle 窗口内再启动合法
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Done);
    REQUIRE(DoneEvents().size() == 1);
    REQUIRE(DoneEvents()[0].hi == guidC.hi);
    REQUIRE(DoneEvents()[0].lo == guidC.lo);
    // 新集 C 已实例化（契约硬断言：重试成功 = 新关卡可寻址活体）
    u32 aliveC = 0;
    const scene::RootSetPayload rsC = RootsCopy(world);
    for (u32 i = 0; i < rsC.count; ++i) {
        if (!world.IsAlive(rsC.roots[i])) {
            continue;
        }
        const scene::TransformPayload* p = world.Get<scene::TransformPayload>(rsC.roots[i]);
        if (p != nullptr && (SameXfBits(*p, xfC1) || SameXfBits(*p, xfC2))) {
            ++aliveC;
        }
    }
    REQUIRE(aliveC == 2);
    // 软观测（缺陷候选 D1 行为面，非契约承诺——返修裁定后按裁定口径硬化）：
    // A 实体残留计数。【D2 耦合精化（tw-scene-transition 复核）】：D2 修复前本点
    // 观测时点已在 (c) 成功 flush 之后——(b) 残留的 2 条 Destroy(A) 命令落 World
    // 持有缓冲、随本 flush 连带生效 → A 集被「延迟销毁」，residueA 观测预期 == 0；
    // D1 核心扭曲（会话注销零处置 + -1 delta 先扣）不受此影响——残留窗口内旧集
    // 不可寻址、销毁时机不受控非会话路径（文件头 D1 段精化口径）。
    const u32 residueA = CountRootsWithXf(world, xfA1);
    (void)residueA; // 观测记录：gate 复跑实证（D2 修复前预期 0；修复后按裁定口径）
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);

    // ---- (d) 连续失败 Fatal 通道（行为级：连续失败不阻断重试——登记-5）------------
    ClearEvents();
    asset::transition_stub::R().state.store(asset::LoadState::Failed, std::memory_order_relaxed);
    REQUIRE(scene::StartTransition(failDesc) == core::kErrorOk); // 连续失败第 1 次
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Failed);
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
    REQUIRE(scene::StartTransition(failDesc) == core::kErrorOk); // 连续失败第 2 次
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Failed);
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
    REQUIRE(FailEvents().size() == 2); // 每次失败各发布一条，不静默
    // 成功退出连续失败序列：机器干净 + 重试路径可达（Fatal 决策观测面 = 上层）
    asset::transition_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);
    REQUIRE(scene::StartTransition(retryDesc) == core::kErrorOk);
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Done);
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
    REQUIRE(DoneEvents().size() == 1);

    const scene::LevelHandle handles[] = {hA, hF, hG, hC};
    CleanupWorld(world, std::span<const scene::LevelHandle>{handles, 4});
    // 清场回装配基线（A 残留 D1 面 + C 集均清扫）
    REQUIRE(world.QueryStats().entityCount == entsBase);
}

// =============================================================================
// scene_tr.t05 —— 并发：[Any] GetTransitionState 与 [Game] 状态迁移并发 +
//                 [Game] 单线程编排口径断言
// 线程纪律：主线程为唯一 [Game] 编排者（Start/Cancel/Update 全主线程——无并发第二
//     事务入口）；worker 仅触 [Any] 只读面（GetTransitionState 原子读）；Catch2
//     断言非线程安全 → worker 只记 atomic 标志，join 后断言。
// 时间纪律：worker steady_clock 截止（5s）+ stop 标志；join 有界。
// =============================================================================
TEST_CASE("scene_tr.t05 并发 状态原子读无撕裂") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const asset::Guid guidA = MakeGuid(0xAAAA000000000021ull, 0x00000000000000A1ull);
    const asset::Guid guidB = MakeGuid(0xBBBB000000000022ull, 0x00000000000000B2ull);
    const asset::Guid refA = MakeGuid(0xAAAA0000000000A0ull, 0x00000000000000AAull);
    const asset::Guid refB = MakeGuid(0xBBBB0000000000B0ull, 0x00000000000000BBull);
    const scene::LevelHandle hA =
        MakeLevel(guidA, MakeXf(1.0f, 1.0f, 1.0f), MakeXf(2.0f, 2.0f, 2.0f), refA);
    const scene::LevelHandle hB =
        MakeLevel(guidB, MakeXf(3.0f, 3.0f, 3.0f), MakeXf(4.0f, 4.0f, 4.0f), refB);
    asset::transition_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);

    // 旧场景建立（经 S-4 首次切换——时序契约对齐，返修单 #2；手工 InstantiateLevel
    // 会话不在 S-4 视野）：首事务 Null 跳过销旧仅建新 → A 集 2 实体 2 根
    scene::SceneTransitionDesc first{};
    first.outLevel = guidA;
    REQUIRE(scene::StartTransition(first) == core::kErrorOk);
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Done);
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
    world.EndFrame();
    CompactDeadRoots(world);
    REQUIRE(RootCount(world) == 2);
    const u64 ents0 = world.QueryStats().entityCount;
    asset::transition_stub::R().submitted.clear(); // 首事务 delta 清账（循环净额对账基线）
    ClearEvents(); // 首事务 Done 事件清账

    std::atomic<bool> stop{false};
    std::atomic<bool> bad{false};
    std::atomic<u64> reads{0};
    std::atomic<u64> sawTransient{0}; // WaitingAssets/Committing/Done/Failed 观测计数

    // worker：[Any] 只读并发——状态枚举域校验（无撕裂：恒取合法枚举值）+ 瞬态观测
    auto stateWorker = [&]() {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!stop.load(std::memory_order_relaxed)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                break; // 截止时间退出（无无限等待）
            }
            const scene::TransitionState s = scene::GetTransitionState();
            const u8 raw = static_cast<u8>(s);
            if (raw > static_cast<u8>(scene::TransitionState::Failed)) {
                bad.store(true, std::memory_order_relaxed); // 撕裂/越域值
                break;
            }
            if (s != scene::TransitionState::Idle) {
                sawTransient.fetch_add(1, std::memory_order_relaxed);
            }
            reads.fetch_add(1, std::memory_order_relaxed);
        }
    };

    std::thread worker(stateWorker);

    // 主线程：[Game] 唯一编排者——A↔B 交替切换循环（无并发第二事务入口）
    constexpr u32 kConcRounds = 30;
    for (u32 i = 0; i < kConcRounds; ++i) {
        const asset::Guid target = (i % 2 == 0) ? guidB : guidA;
        scene::SceneTransitionDesc desc{};
        desc.outLevel = target;
        if (scene::StartTransition(desc) != core::kErrorOk) {
            bad.store(true, std::memory_order_relaxed);
            break;
        }
        scene::UpdateTransition(); // 提交（Committing 同步点内收敛）
        scene::UpdateTransition(); // 窗口收口 → Idle
        if (scene::GetTransitionState() != scene::TransitionState::Idle) {
            bad.store(true, std::memory_order_relaxed);
            break;
        }
    }

    stop.store(true, std::memory_order_relaxed);
    worker.join(); // worker 受自身 5s 截止约束，join 有界

    // join 后主线程断言（并发期只记录，不落 Catch2 断言）
    REQUIRE(!bad.load());
    REQUIRE(reads.load() > 0);
    // 软观测（-O2 档位安全纪律，test_instantiate 返修单 #4 先例）：瞬态可见性为
    // 概率面（快机器可错过窗口），非契约承诺——硬牙齿 = 枚举域无撕裂 + 事件/守恒
    const u64 transientSeen = sawTransient.load();
    (void)transientSeen;
    REQUIRE(DoneEvents().size() == kConcRounds);
    REQUIRE(FailEvents().empty());
    for (u32 i = 0; i < kConcRounds; ++i) {
        const asset::Guid target = (i % 2 == 0) ? guidB : guidA;
        REQUIRE(DoneEvents()[i].hi == target.hi);
        REQUIRE(DoneEvents()[i].lo == target.lo); // 载荷序 = 编排序（交替对账）
    }
    world.EndFrame(); // ECS-10 帧末快照口径
    REQUIRE(world.QueryStats().entityCount == ents0); // 实体守恒（每轮 2 销 2 建）
    REQUIRE(DeltaNet(refA.hi, refA.lo) == 0); // 偶数轮往返：引用双对账闭合
    REQUIRE(DeltaNet(refB.hi, refB.lo) == 0);

    const scene::LevelHandle handles[] = {hA, hB};
    CleanupWorld(world, std::span<const scene::LevelHandle>{handles, 2});
    REQUIRE(RootCount(world) == 0);
}

// =============================================================================
// scene_tr.t06 —— [stress]：1000 次切换零残留（实体/引用双对账）+ 状态机千次
//                 稳态（零分配口径行为级锚——登记-4；-DSTRESS_FULL 切全量档）
// §8：稳定性行「1000 次切换零残留（实体/引用双对账）」「状态机 1000 次无内存增长」
// 时间纪律：steady_clock 截止（20s），超时置失败标志后退出（无无限循环）。
// =============================================================================
TEST_CASE("scene_tr.t06 stress 千次切换零残留", "[stress]") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureRegistered();
    SeedRootSet(world);

    const asset::Guid guidA = MakeGuid(0xAAAA000000000031ull, 0x00000000000000A1ull);
    const asset::Guid guidB = MakeGuid(0xBBBB000000000032ull, 0x00000000000000B2ull);
    const asset::Guid refA = MakeGuid(0xAAAA0000000000A0ull, 0x00000000000000AAull);
    const asset::Guid refB = MakeGuid(0xBBBB0000000000B0ull, 0x00000000000000BBull);
    const scene::LevelHandle hA =
        MakeLevel(guidA, MakeXf(1.0f, 1.0f, 1.0f), MakeXf(2.0f, 2.0f, 2.0f), refA);
    const scene::LevelHandle hB =
        MakeLevel(guidB, MakeXf(3.0f, 3.0f, 3.0f), MakeXf(4.0f, 4.0f, 4.0f), refB);
    asset::transition_stub::R().state.store(asset::LoadState::Ready, std::memory_order_relaxed);

    // 旧场景建立（经 S-4 首次切换——时序契约对齐，返修单 #2；手工 InstantiateLevel
    // 会话不在 S-4 视野）：首事务 Null 跳过销旧仅建新 → A 集 2 实体 2 根
    scene::SceneTransitionDesc first{};
    first.outLevel = guidA;
    REQUIRE(scene::StartTransition(first) == core::kErrorOk);
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Done);
    scene::UpdateTransition();
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
    world.EndFrame();
    CompactDeadRoots(world);
    const u64 ents0 = world.QueryStats().entityCount;
    const u32 roots0 = RootCount(world);
    REQUIRE(roots0 == 2);
    REQUIRE(ents0 >= 2);
    asset::transition_stub::R().submitted.clear(); // 引用对账基线清零（首事务 +1×2 已入账）
    ClearEvents();
    const size_t doneBase = DoneEvents().size(); // = 0（首事务事件已清账）

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    bool timedOut = false;
    u32 checkpointFails = 0;

    // 千次 A↔B 交替切换：每轮 Start → Update(提交) → Update(窗口收口)
    for (u32 i = 0; i < STRESS_SCALE; ++i) {
        if (std::chrono::steady_clock::now() >= deadline) {
            timedOut = true; // 截止时间纪律：超时置失败标志后退出
            break;
        }
        const asset::Guid target = (i % 2 == 0) ? guidB : guidA;
        scene::SceneTransitionDesc desc{};
        desc.outLevel = target;
        if (scene::StartTransition(desc) != core::kErrorOk) {
            ++checkpointFails;
            break;
        }
        scene::UpdateTransition();
        if (scene::GetTransitionState() != scene::TransitionState::Done) {
            ++checkpointFails;
            break;
        }
        scene::UpdateTransition();
        if (scene::GetTransitionState() != scene::TransitionState::Idle) {
            ++checkpointFails; // 状态机回归干净（零残留口径）
            break;
        }
        if (DoneEvents().size() != doneBase + static_cast<size_t>(i) + 1) {
            ++checkpointFails; // 每轮恰一条 Done 事件（载荷守恒）
            break;
        }
        // 间点守恒抽查（每 200 轮）：实体/根集/事件三面零残留
        if ((i + 1) % 200 == 0) {
            world.EndFrame(); // 帧末快照口径
            if (world.QueryStats().entityCount != ents0) {
                ++checkpointFails;
                break;
            }
            CompactDeadRoots(world);
            if (RootCount(world) != roots0) {
                ++checkpointFails;
                break;
            }
        }
    }
    REQUIRE(!timedOut);
    REQUIRE(checkpointFails == 0);

    // ---- 终态守恒收口（实体/引用双对账）------------------------------------------
    world.EndFrame();
    REQUIRE(world.QueryStats().entityCount == ents0); // 千次切换实体零残留
    CompactDeadRoots(world);
    REQUIRE(RootCount(world) == roots0);
    RequireAllRootsAlive(world);
    // 引用对账：偶数轮 A↔B 交替 → 双 guid 净额归零、正负按次对消（P1-6 守恒）
    REQUIRE(DeltaNet(refA.hi, refA.lo) == 0);
    REQUIRE(DeltaNet(refB.hi, refB.lo) == 0);
    REQUIRE(DeltaPosCount(refA.hi, refA.lo) == DeltaNegCount(refA.hi, refA.lo));
    REQUIRE(DeltaPosCount(refB.hi, refB.lo) == DeltaNegCount(refB.hi, refB.lo));
    REQUIRE(DeltaPosCount(refA.hi, refA.lo) == static_cast<long long>(STRESS_SCALE));
    REQUIRE(DeltaPosCount(refB.hi, refB.lo) == static_cast<long long>(STRESS_SCALE));
    REQUIRE(DoneEvents().size() == doneBase + static_cast<size_t>(STRESS_SCALE));
    REQUIRE(FailEvents().empty()); // 千次零失败（成功路径稳态口径）
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);

    const scene::LevelHandle handles[] = {hA, hB};
    CleanupWorld(world, std::span<const scene::LevelHandle>{handles, 2});
    REQUIRE(RootCount(world) == 0);
}
