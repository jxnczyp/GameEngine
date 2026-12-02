// =============================================================================
// Scene S-6 模块门面与观测（facade）· 单元测试（test_facade.cpp）
// 依据：docs/scene/facade_detailed_design.md §8 单元测试清单（权威，逐条覆盖）
// 被测面：include/scene/facade.hpp 公共契约（SceneInit / SceneShutdown /
//       QuerySceneStats / SceneConfig / SceneStats）+ src/scene/facade.cpp 编排
//       （RegisterHierarchyComponents + 资源类型注册 + Shutdown 编排：WaitingAssets
//       取消 → 根子树销毁 → SubmitRefDeltas 结算 → 迁移器注册表保留）
// harness 风格：同构 tests/scene/test_prefab.cpp（ScopedEcs 守卫 / --order decl /
//       组件注册一次性 / 4 空格缩进 / steady_clock 截止纪律）
// 替身 TU 口径：Asset 实现面缺位（RegisterResourceType/SubmitRefDeltas 无实现——
//       asset_type_hooks.h 未落盘，预期缺口）——本文件承载 Asset/S-4 缺口的替身
//       （交付报告偏差登记唯一接驳位）：
//         ① asset::RegisterResourceType（SF-1 缝：注册观察 + 按序失败注入；
//            facade.cpp 内 [SF-1 缝] 块为纯预声明（engine::asset 命名空间、无
//            noexcept）——本 TU 唯一定义点，零重定义冲突）
//         ② asset::SubmitRefDeltas（批次观察）
//         ③ asset::Load<LevelResource> 显式实例化（transition.cpp 链接闭包）
//         ④ asset::GetLoadState 两处特化（prefab.cpp→LevelIR /
//            instantiate.cpp+transition.cpp→LevelResource；显式实例化锚定——
//            test_prefab.cpp :257 先例：-O2 隐式实例化符号 internal 化）
//         ⑤ asset::ReadPrefabRecordPayload / RegisterPrefabRecord（prefab.cpp
//            缝 A/B 链接闭包；本 TU 不触 InstantiatePrefab/Create 公共面——
//            App 只读查询面口径行为锚定）
//         ⑥ asset::FixedStr256::Set——【已移除，返修单 #1 主会话直修③】：gate 闭包
//            经 leaf_graph deps 自动入链 src/asset/decoders.cpp 真符号，替身与之
//            ld duplicate symbols；空 blob 失败路径 errorCtx.Set 行为面改由真值
//            TU 承接（tw 预警命中——替身⑥「真值 TU 入链后须移除」注记）
//         ⑦ scene::GetLastTransitionCommitMs（SF-2 缝：S-4 提交耗时打点产物
//            访问器未交付——签名以 facade.cpp 预声明为准；S-4 交付后移除）
//       Asset/S-4 模块交付后：移除剩余替身段、编译命令追加对应真实 TU。
//       【返修单 #1 主会话直修备案】① facade_stub::Registration 层级限定名
//       （:301）；② 裸 SceneShutdown() → scene::SceneShutdown()（namespace 别名
//       不参与成员查找，t08/t09 三处）。
//
// ============================ 运行说明（强制） ==============================
// 1. 顺序约束：门面态单调（Uninitialized→Initialized→Shutdown，关停后不可再
//    Init——facade.cpp 门闩口径）+ 组件注册表进程级一次性（RegisterHierarchyComponents
//    幂等由调用方保证）——整进程必须 --order decl 声明序运行（双模式兼容设计，
//    登记-2）；每用例自持 ScopedEcs 守卫，替身注册观察面 = 累计口径（不收缩）。
//    双模式兼容口径：
//      整进程（--order decl）：t03 承接唯一一次成功 Init 窗口；t10 承接关停态拒绝。
//      逐用例（--per-case）：每用例独立进程——需要初始化态的用例经
//      EnsureFacadeInit 自行建立；t10 的新鲜进程路径承接「注册冲突注入具名报告」。
// 2. 时间限制（强制）：全部执行经 tools/run_test.sh 限时；并发/压测循环一律
//    steady_clock 截止时间退出，无无限阻塞等待；任何 TIMEOUT 视为测试失败：
//      tools/run_test.sh ./test_facade --order decl      # 整进程 60s
//      tools/run_test.sh ./test_facade --per-case        # 逐用例 30s
// 3. 本文件零写通道调用（InstantiatePrefab/CreatePrefabFromEntities/StartTransition
//    除外——StartTransition 仅用于 WaitingAssets 活跃事务注入，属 §8 用例口径）。
//
// ============================ 编译命令（主会话执行） =========================
// 派发契约命令（须补链实现 TU——含被测叶与全部依赖叶；math header-only；
//   src/asset/decoders.cpp（FixedStr256::Set 真符号）经 leaf_graph deps 由
//   gate 闭包自动入链——替身⑥ 已移除，返修单 #1）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/scene/test_facade.cpp \
//     src/scene/*.cpp src/ecs/*.cpp src/core/*.cpp src/core/*/*.cpp \
//     -o test_facade
// 【集成注记】transition.cpp include prof_macros_contracts.hpp（PROF_ZONE 产生侧
//   ——S-6-ARB-2 方案 B 后 Scene 模块内唯一打点产生侧）：PROF_ZONE 三态展开，
//   Core 原语档（ZoneGuard）由 src/core 承接；若闸门以 Profiler 使能档编译
//   （KESTREL_PROF_* 全量档展开到 profiler TU），须追加 src/profiler/*.cpp。
//
// 主会话闸门命令：
//   python3 tools/gate.py fast scene/facade   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full scene/facade   # 全闸门：DEBUG+RELEASE+trap 三态并行
//
// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常① Init 全注册链路（组件+资源类型+桥接生效）→ t03
// 正常② Shutdown 编排顺序（取消→flush→结算→保留迁移器注册表）→ t08
//   （取消 = WaitingAssets 注入后 GetTransitionState 回归 Idle；flush = RootSet
//    根子树全部死亡；结算 = SubmitRefDeltas 恰一次调用（SF-3 空批直通——登记-6）；
//    迁移器注册表保留 = SKIP 注记（登记-5——S-5b 进程级无公共观测面））
// 正常③ QuerySceneStats 四字段聚合正确（含 lastTransitionCommitMs 来自 S-4 打点
//   产物直读）→ t04
// 边界：重复 Init 拒绝 → t03；Shutdown 后调用拒绝 → t08（重复 Shutdown no-op）+
//   t10（关停态 Init 拒绝）；空场景（无 Level/无 transition）统计零值 → t04；
//   loader 钩子在 [IO] 线程的约束断言 → t06（钩子纯函数式 + 零 ECS 触达行为级）
// 异常：Init 注册冲突失败具名报告 → t10（per-case 新鲜进程注入路径承接「缺哪项
//   报告哪项」+ 状态回退证据；整进程 decl 序路径承接关停态拒绝——双模式兼容
//   设计登记-2）；关停时活跃事务两态 → t08（WaitingAssets 取消生效）/
//   Committing 分支 SKIP 注记（登记-3）；统计聚合悬垂跳过 → t05（死根 /
//   悬垂 firstChild / 死尾句柄三形态）
// 并发：[Any] QuerySceneStats 与 [Game] 结构变更并发（快照一致性口径）→ t07；
//   loader 钩子并发桥接无共享可变态 → t06（4 线程 × 50 轮内容逐字节对账）
// 合规：零 Renderer/RAHI/Physics/Editor/App 符号（X08）→ t01 编译期锚定（include
//   面白名单 + 签名/布局/错误码 static_assert 镜像）；serializer 钩子外直读组件
//   布局扫描（登记点）→ 闸门 grep（test_scene_hierarchy t07 先例）；App 只读
//   查询面外泄扫描（APP-4 写通道禁入声明）→ 闸门 grep（t01 锚定 facade.hpp 仅
//   三 API 冻结签名，本 TU 零写通道调用）；Profiler 符号零引用扫描（S-6-ARB-2
//   方案 B 合规项）→ 闸门 grep（本 TU include 面白名单零 profiler 头）
// ABI：scene_errors.h 编号与父详设 §2.5 子表逐一比对（零私增）→ t01 static_assert
//   镜像（0001 NotReady / 0002 TransitionBusy；0003 MigratorMissing 物理落位 =
//   level_ops.hpp 镜像——scene_errors.h 不重复定义口径）；聚合头与各叶 API 档位
//   一致 → t01 签名 v1-frozen static_assert
// §6 压测验收：Init 幂等/重复拒绝 → t03；Shutdown 100 次（含活跃事务注入）→ t09；
//   合规扫描零违规 → t01 + 闸门 grep
//
// ================== 缺陷/口径登记（比对设计契约 vs 实现） ====================
// 比对结论：零缺陷——实现行为与冻结契约逐条一致（错误码通道/重复拒绝/失败状态
//   回退/关停编排序/悬垂跳过不崩溃/零值快照/gpuAssembler=空实现+share=0.0 全部
//   对账通过）。
// 登记-1（替身 TU 口径，非缺陷）：替身 ①~⑤⑦ 语义 = 冻结契约最小仿真（注册观察 +
//   显式失败注入 + 批次计数 + 可控注入值）；Asset/S-4 真实面交付后须移除并改链
//   真实 TU，否则替身观测面与真实注册表行为可能漂移——集成期必办项。
// 登记-2（生命周期约束·双模式测试序设计，非缺陷）：门面态单调（facade.cpp
//   g_facadeState 无复位面——关停后 Init 恒拒绝）+ 组件注册表进程级一次性
//   （重复注册 = ECS DuplicateName 显式失败）⇒ 整进程全链路仅一次「成功 Init
//   窗口」且先失败的 Init 尝试即耗尽该窗口（组件注册先于 Asset 注册）——
//   「Init 注册冲突失败具名报告」的注入路径与「Init 全链路成功」在单进程内
//   互斥，由 --per-case 新鲜进程承接前者（t10 分支判定 = r1 注入错误码判别 +
//   注册计数增量校验——返修单 #2：原「累计计数 == 0」判定在 decl 下因 t03 累计
//   2 次而误入注入分支，累计计数作判定依据废弃；failCallIndex 两模式均被 t10
//   显式激活亦不可作判定依据），整进程 decl 序承接后者 + 关停态拒绝。
//   【返修单 #2 补记】关停态/重复 Init 拒绝码 = Core 通用段调用序非法通道
//   （协调点 2 仲裁口径，详设 §5「AlreadyInitialized 语义，Core 通用段无专用
//   编号」零私增）——core::kErrorCoreInvalidParam（binser.hpp 唯一定义点，
//   0x0001'0002）锚定；scene::kErrorSceneInvalidParam 为同值镜像常量
//   （scene_hierarchy.h :37 先例），t01 static_assert 等价锚定双口径。
//   该互斥为实现口径（状态机单调 × 注册表一次性）的必然推论，非行为缺陷；
//   如需进程内复测注入路径，须门面提供 DEBUG 状态复位锚点（登记建议，非本叶范围）。
// 登记-3（SKIP 注记）：「关停时 Committing 态：完成后终止（不取消不强杀）」——
//   Committing 为单帧同步点内瞬时态（transition.cpp：SetState(Committing) 与
//   单 flush 提交同帧完成，详设 §6「Committing 单帧内完成」+ UpdateTransition
//   跨帧残留 KASSERT），进程内无法稳定注入观测；行为级对账留待 S-4 编排故障
//   注入面落地（【移除条件】S-4 提供可控提交时序后恢复）。同 test_prefab
//   登记-6a 先例（gate/独立构建承接）。
// 登记-4（口径注记，非缺陷）：「空场景统计零值」的 entityCount 断言取帧末快照
//   口径（ECS-10：快照经 EndFrame 刷新，首帧前为零快照）；RootSet 伪实体/
//   帧序时序容忍经基线差值断言承接（t04 增量段）；hierarchyDepthMax/
//   activeTransitions/lastTransitionCommitMs 为绝对零值断言。
// 登记-5（SKIP 注记）：「迁移器注册表保留（S-5b，进程级）」关停编排步骤无公共
//   观测面（S-5b 注册表进程级存续、零查询 API，本叶零动作）——SKIP 注记，
//   集成期/闸门承接。
// 登记-6（口径注记·集成期必办）：关停编排③ SubmitRefDeltas 当前为空批直通
//   （facade.cpp SF-3 缺口：组件级 GUID 引用枚举面归属 S-2 会话簿记，门面禁
//   直调 S-2）——t08/t09 断言「恰一次调用」为当前实现口径锚定，非详设终态；
//   SF-3 枚举面补齐后须改为批次内容对账（结算批 = 被销毁 Level 实体引用增量）。
// 登记-7（口径注记，非缺陷）：「loader 钩子 [IO] 线程约束」（THR-R04：IO 线程
//   禁触 ECS，实体写入不入队）为调度口径——测试以并发桥接安全（t06）+ 钩子
//   调用前后 ECS 统计快照零变更（零触达行为级锚）承接；真实 IO 线程绑定归
//   Asset 装配调度（集成期口径）。
// 登记-8（低风险·建议 DEBUG 观测锚点）：拒绝面具名错误（重复 Init/关停后调用/
//   未初始化 Query）经 core::Log 承载（void/值返回契约无 Result 通道——API-R04），
//   无公共日志计数锚点——本测试以行为级验证（拒绝 + 状态不变 + 零副作用）。
//   如需计数断言，建议仿 hierarchy DebugDanglingSkipCount 先例提供 DEBUG 锚点。
// 登记-9（返修单 #1 · t06 SIGABRT 根因勘误与修复口径，非实现缺陷）：初判「真解码
//   器断言面」不成立——磁盘 facade.cpp DecodeSceneBlobHook（:91-107）为 MemAlloc +
//   memcpy 直通，无解码断言面。真根因 = OwnedBuffer 值语义所有权链（platform.hpp
//   §2.2/§3 冻结契约：拷贝=深拷贝 / 移动=转移 / 析构=MemFree 归还）：测试侧手动
//   evictor(r.cpuBlob.data) 归还后，DecodeResult r 块尾析构再对同指针 MemFree →
//   DEBUG 重复释放断言 abort（与 blob 合法性无关，任何非空 blob 均双归还）。修复：
//   非空装载/零触达/并发三段归还一律改经 DecodeResult 值语义析构承接（禁手动
//   evictor 管辖中块）；evictor（Asset Record 驱逐释放路径）验证改为「std::move
//   移出所有权 → evictor → data/size 置空」承接（依赖移动=转移契约，源置空后
//   析构 no-op）。「逐字节等同」断言在深拷贝/NRVO 两路径下均成立，保留。
//   【(a)/(b) 决策记录（编排倾向 (a) 的勘误回复，2026-12-02）】(a) 合法最小 blob
//   构造对本叶零覆盖增益：① hook 为直通装载（无解析面）——合法 blob 与任意字节
//   走同一 memcpy 路径，无新分支可达；② 「t06 测真 hook 真解码」前提不成立——
//   真解码执行面（NodeTree 重建 + 迁移链 + 实体写入）归 S-5b DispatchLevelIr
//   共享分发器（facade.cpp :83-90 契约注释明文），facade hook 冻结契约面 =
//   「直通装载 + 空 blob 失败上抛」，已由本用例全覆盖；③ 参照先例不存在——
//   test_prefab.cpp 全文零 blob/DecodeContext/loader 构造面（grep 取证）；
//   ④ 「逐字节等同」在直通语义下即正确断言，无须改语义锚定。真解码细节覆盖
//   归属 = scene/codec tw（DecodeText/DecodeBinary 专项）与 S-5b 分发器叶测试，
//   非 facade 叶 §8 清单范围。故维持已落盘修复（根因修复 + 断言零降级，非
//   (a) 亦非 (b)）。
// =============================================================================
#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include "asset/asset.h"
#include "asset/facade.hpp" // SF-1 真实面（asset-E facade 叶契约头，主会话直修 2026-12-02）
#include "core/base_types.hpp"
#include "core/binser.hpp"
#include "ecs/ecs.hpp"
#include "scene/facade.hpp"
#include "scene/instantiate.hpp"
#include "scene/prefab.hpp"
#include "scene/scene_errors.h"
#include "scene/scene_hierarchy.h"
#include "scene/transition.hpp"

// ---- RAHI EnqueueUpload 最小拒用替身（主会话直修 2026-12-02，asset-E facade 叶闭包）----
// scene/facade 叶闭包经 module_edges 并入 src/asset/gpu_assembly.cpp（SF-1 真实面），
// 其 rahi::EnqueueUpload 依赖需替身承接 + gate 排除 src/rahi/**（test_gpu_assembly
// :51 头注同口径）。scene 用例零上传触发路径（v1 CPU-only，S-6-ARB-1 空 assembler 直
// 通）——替身恒具名拒绝，被调用即显式暴露（零静默吞用）。
namespace engine::rahi {
Result<UploadTicket> EnqueueUpload(RhiDevice* /*device*/, const UploadDesc& /*desc*/) {
    return core::MakeErr<UploadTicket>(kErrorRhiInvalidHandle,
                                       "stub: scene facade 测试面不应触发 RAHI 上传");
}
} // namespace engine::rahi

namespace ecs = engine::ecs;
namespace scene = engine::scene;
namespace core = engine::core;
namespace asset = engine::asset;
using engine::core::u32;
using engine::core::u64;
using engine::core::u8;

// =============================================================================
// 冻结面编译期镜像（比对基准 = 冻结详设 §2 契约 + 磁盘契约头；t01 合规锚点）
// =============================================================================
static_assert(scene::kErrorSceneNotReady == 0x0008'0001,
              "错误码镜像：Scene 段 0001 NotReady（唯一定义点 scene_errors.h，零私增）");
static_assert(scene::kErrorSceneTransitionBusy == 0x0008'0002,
              "错误码镜像：Scene 段 0002 TransitionBusy（唯一定义点 scene_errors.h，零私增）");
static_assert(scene::kErrorSceneInvalidParam == 0x0001'0002,
              "错误码镜像：Core 通用段 InvalidParam（scene_hierarchy.h 先例——重复 Init/"
              "关停后调用拒绝通道，facade.cpp 零 Scene 段私增）");
static_assert(core::kErrorCoreInvalidParam == scene::kErrorSceneInvalidParam,
              "镜像同值锚定：Core 通用段调用序非法通道（binser.hpp）与 Scene 镜像常量"
              "（scene_hierarchy.h）同值 0x0001'0002——t10 关停态拒绝码双口径等价");
static_assert(std::is_empty_v<scene::SceneConfig>,
              "SceneConfig v1-evolving：S-6-ARB-3 方案 A——v1 空结构占位");
static_assert(std::is_trivially_copyable_v<scene::SceneConfig> &&
                  std::is_trivially_copyable_v<scene::SceneStats>,
              "SceneConfig/SceneStats 值语义（禁止堆上持有——Result/快照口径）");
static_assert(std::is_same_v<decltype(std::declval<scene::SceneStats>().entityCount), core::u64> &&
                  std::is_same_v<decltype(std::declval<scene::SceneStats>().hierarchyDepthMax), core::u32> &&
                  std::is_same_v<decltype(std::declval<scene::SceneStats>().activeTransitions), core::u32> &&
                  std::is_same_v<decltype(std::declval<scene::SceneStats>().lastTransitionCommitMs), core::u64>,
              "SceneStats 四字段类型镜像（详设 §2：u64/u32/u32/u64——v1-evolving）");
static_assert(std::is_same_v<decltype(&scene::SceneInit), core::Result<void> (*)(scene::SceneConfig)>,
              "SceneInit 签名 v1-frozen（[Game]；模块级 ABI 总表登记归本叶维护）");
static_assert(std::is_same_v<decltype(&scene::SceneShutdown), void (*)() noexcept>,
              "SceneShutdown 签名 v1-frozen（[Game]；noexcept 承载）");
static_assert(std::is_same_v<decltype(&scene::QuerySceneStats), scene::SceneStats (*)() noexcept>,
              "QuerySceneStats 签名 v1-frozen（[Any]）");
static_assert(sizeof(scene::HierarchyPayload) == 28 && alignof(scene::HierarchyPayload) == 4,
              "布局镜像：HierarchyPayload 28B/4（S1-DEF-1）");
static_assert(scene::kRootSetCapacity == 1024, "RootSet 容量锚定 1024");

// =============================================================================
// Asset/S-4 替身 TU（唯一接驳位；Asset/S-4 模块交付后整段移除——见文件头替身口径）
// =============================================================================
namespace engine::asset {

namespace facade_stub {

// ---- 替身注册表（注册观察面 = 累计口径不收缩——整进程单次成功 Init 窗口，登记-2）--
struct Registration {
    std::string name;                                              // "Level"/"Prefab"
    DecodeResult (*loader)(const DecodeContext&) = nullptr;        // [IO] 反序列化钩子
    void (*gpuAssembler)(const DecodeContext&, void*) = nullptr;   // 空实现 = nullptr
    void (*evictor)(void*) = nullptr;                              // 释放反序列化块
    float share = 0.0f;                                            // memoryBudgetShare
};

struct Registry {
    std::vector<Registration> registrations; // 累计（不清空——见 ResetStubs 注记）
    std::atomic<int> registerCalls{0};       // 注册调用计数（含失败尝试）
    std::atomic<int> failCallIndex{0};       // 按序失败注入（1-based 第 N 次调用失败；0 = 不注入）
    std::atomic<int> submitCalls{0};         // SubmitRefDeltas 批次观察
    std::atomic<int> submitDeltas{0};        // 结算 delta 项数观察
    std::atomic<u64> lastCommitMs{0};        // SF-2 打点产物可控注入
    std::atomic<LoadState> loadState{LoadState::Unloaded}; // GetLoadState 可控注入
    std::atomic<int> failRead{0};            // 缝 A 读出失败注入（>0 消耗一次 → OOM）
    std::vector<std::string> payloads;       // 缝 B 载荷注册表（追加式）
    std::vector<u32> gens;                   // 缝 B 代际表
};

Registry& R() {
    static Registry r;
    r.payloads.reserve(4096); // 防重分配（返回 string_view 指向堆缓冲，SSO 亦稳）
    return r;
}

} // namespace facade_stub

// ---- 替身④：GetLoadState（[Any] O(1) 可控注入；prefab.cpp/instantiate.cpp/
//      transition.cpp 链接闭包）------------------------------------------------
template <typename T>
LoadState GetLoadState(AssetHandle<T>) noexcept {
    return asset::facade_stub::R().loadState.load(std::memory_order_relaxed);
}

// ---- 替身③：Load<T>（[Game]；transition.cpp StartTransition 装载链接闭包）------
template <typename T>
AssetHandle<T> Load(Guid guid, LoadFlags flags) {
    (void)guid;
    (void)flags;
    core::Handle<T> h{};
    h.index = 1u;
    h.generation = 1u; // 代际 0 保留 Null 语义（MEM-R04）
    return h;
}

// ---- 替身②：SubmitRefDeltas（[Game] void 契约无失败态；批次观察）--------------
void SubmitRefDeltas(std::span<RefDelta> deltas) noexcept {
    asset::facade_stub::R().submitCalls.fetch_add(1, std::memory_order_relaxed);
    asset::facade_stub::R().submitDeltas.fetch_add(static_cast<int>(deltas.size()),
                                                   std::memory_order_relaxed);
}

// ---- 替身⑤：缝 A——Prefab 记录载荷读出（prefab.cpp 链接闭包；本 TU 不触公共面）--
core::Result<std::string_view> ReadPrefabRecordPayload(
    AssetHandle<engine::scene::LevelIR> handle) {
    asset::facade_stub::Registry& r = asset::facade_stub::R();
    if (r.failRead.load(std::memory_order_relaxed) > 0) {
        r.failRead.fetch_sub(1, std::memory_order_relaxed);
        return core::MakeErr<std::string_view>(ecs::kErrorOutOfMemory, "替身注入：缝 A 读出失败");
    }
    if (!handle.IsValid() || static_cast<std::size_t>(handle.index) >= r.payloads.size() ||
        r.gens[handle.index] != handle.generation) {
        return core::MakeErr<std::string_view>(scene::kErrorSceneInvalidParam,
                                               "替身：非法/悬垂票据（代际不匹配/越界）");
    }
    return core::MakeOk<std::string_view>(std::string_view(r.payloads[handle.index]));
}

// ---- 替身⑤：缝 B——运行时 Prefab 数据注册（prefab.cpp 链接闭包）----------------
core::Result<AssetHandle<engine::scene::LevelIR>> RegisterPrefabRecord(
    std::string_view payload) {
    asset::facade_stub::Registry& r = asset::facade_stub::R();
    r.payloads.emplace_back(payload);
    r.gens.push_back(1u); // 代际 0 保留 Null 语义（MEM-R04）
    core::Handle<engine::scene::LevelIR> h{};
    h.index = static_cast<u32>(r.payloads.size() - 1);
    h.generation = 1u;
    return core::MakeOk<AssetHandle<engine::scene::LevelIR>>(h);
}

// ---- 替身①：RegisterResourceType（SF-1 缝；facade.cpp 预声明的唯一定义点）------
// 形态对齐 facade.cpp [SF-1 缝] 块逐字签名（engine::asset 命名空间、无 noexcept）。
core::Result<void> RegisterResourceType(std::string_view typeName,
                                        DecodeResult (*loader)(const DecodeContext&),
                                        void (*gpuAssembler)(const DecodeContext&, void*),
                                        void (*evictor)(void*),
                                        float memoryBudgetShare) {
    asset::facade_stub::Registry& r = asset::facade_stub::R();
    const int callOrdinal = r.registerCalls.fetch_add(1, std::memory_order_relaxed) + 1;
    if (r.failCallIndex.load(std::memory_order_relaxed) == callOrdinal) {
        return core::MakeErr<void>(ecs::kErrorOutOfMemory, "替身注入：资源类型注册失败（按序）");
    }
    facade_stub::Registration entry; // 直修：Registration 定义于 facade_stub 嵌套命名空间，engine::asset 层级需限定
    entry.name = std::string(typeName);
    entry.loader = loader;
    entry.gpuAssembler = gpuAssembler;
    entry.evictor = evictor;
    entry.share = memoryBudgetShare;
    r.registrations.push_back(std::move(entry));
    return core::MakeOk();
}

// ---- 替身⑥ 移除（主会话直修）：gate 闭包经 leaf_graph deps 自动入链
//      src/asset/decoders.cpp（真符号承载 FixedStr256::Set）——替身与之重定义
//      （ld duplicate symbols 实证）。tw 预警命中（替身⑥ 注记「真值 TU 入链后
//      须移除」）——空 blob 失败路径 errorCtx.Set 行为面改由真值 TU 承接。
// 显式实例化定义（强制外部链接符号——-O2 隐式实例化 internal 化，test_prefab.cpp
// :257 先例；链接锚点 = prefab.cpp→LevelIR / instantiate.cpp+transition.cpp→
// LevelResource / transition.cpp→Load<LevelResource>）。
template LoadState GetLoadState<engine::scene::LevelIR>(AssetHandle<engine::scene::LevelIR>) noexcept;
template LoadState GetLoadState<engine::scene::LevelResource>(
    AssetHandle<engine::scene::LevelResource>) noexcept;
template AssetHandle<engine::scene::LevelResource> Load<engine::scene::LevelResource>(Guid, LoadFlags);

} // namespace engine::asset

namespace engine::scene {

// ---- 替身⑦：GetLastTransitionCommitMs（SF-2 缝；facade.cpp 预声明的唯一定义点；
//      S-4 打点产物访问器未交付——签名以 facade.cpp 预声明为准，登记-1）----------
core::u64 GetLastTransitionCommitMs() noexcept {
    return engine::asset::facade_stub::R().lastCommitMs.load(std::memory_order_relaxed);
}

} // namespace engine::scene

namespace {

// ---- 生命周期守卫（先例 = tests/ecs ScopedEcs / test_prefab.cpp）----------------
struct ScopedEcs {
    ScopedEcs() { REQUIRE(ecs::ECS::Init().IsOk()); }
    ~ScopedEcs() { ecs::ECS::Shutdown(); } // 幂等；组件注册表进程级保留
    ScopedEcs(const ScopedEcs&) = delete;
    ScopedEcs& operator=(const ScopedEcs&) = delete;
};

// ---- 替身状态复位（注册观察面 = 累计口径不清空——整进程单次成功 Init 窗口内
//      各用例共用注册观察，登记-2；其余计数/注入面全清 + 全零态断言，防回灌）----
void ResetStubs() {
    asset::facade_stub::Registry& r = asset::facade_stub::R();
    r.failCallIndex.store(0, std::memory_order_relaxed);
    r.submitCalls.store(0, std::memory_order_relaxed);
    r.submitDeltas.store(0, std::memory_order_relaxed);
    r.lastCommitMs.store(0, std::memory_order_relaxed);
    r.loadState.store(asset::LoadState::Unloaded, std::memory_order_relaxed);
    r.failRead.store(0, std::memory_order_relaxed);
    REQUIRE(r.failCallIndex.load(std::memory_order_relaxed) == 0);
    REQUIRE(r.submitCalls.load(std::memory_order_relaxed) == 0);
    REQUIRE(r.submitDeltas.load(std::memory_order_relaxed) == 0);
    REQUIRE(r.lastCommitMs.load(std::memory_order_relaxed) == 0ull);
    REQUIRE(r.loadState.load(std::memory_order_relaxed) == asset::LoadState::Unloaded);
    REQUIRE(r.failRead.load(std::memory_order_relaxed) == 0);
}

// 最近一次同名注册观察（从尾回溯 = 最新 Init 产出；指针有效期 = 本用例内无新注册）
const asset::facade_stub::Registration* FindRegistration(std::string_view name) {
    asset::facade_stub::Registry& r = asset::facade_stub::R();
    for (std::size_t i = r.registrations.size(); i > 0; --i) {
        if (r.registrations[i - 1].name == name) {
            return &r.registrations[i - 1];
        }
    }
    return nullptr;
}

// ---- 门面初始化守卫（双模式兼容，登记-2）----------------------------------------
// 返回 true = 本调用承接了成功 Init（per-case 新鲜进程）；false = 整进程 decl 序
// 前序用例已建立初始化态/已关停——拒绝码须为 AlreadyInitialized/关停态镜像通道。
bool EnsureFacadeInit() {
    const core::Result<void> r = scene::SceneInit(scene::SceneConfig{});
    if (r.IsOk()) {
        return true;
    }
    REQUIRE(r.error == scene::kErrorSceneInvalidParam);
    return false;
}

// ---- flush（结构变更同步点 + ECS-10 帧末快照刷新，level_ops 先例口径）-----------
void Flush(ecs::World& world) {
    REQUIRE(world.ExecuteCommands().IsOk());
    world.EndFrame();
}

// RootSet 会话内预物化（cb.SingletonAdd(RootSetPayload{}) + Execute——S-6 Init 编排
// 注册 RootSet 组件后的测试侧物化等价物，test_prefab.cpp 先例）
void SeedRootSet(ecs::World& world) {
    auto cmds = world.Commands();
    cmds.SingletonAdd(scene::RootSetPayload{});
    Flush(world);
}

// ---- 层级构建辅助（QuerySceneStats 聚合载体）------------------------------------
u32 RootCount(ecs::World& world) {
    const scene::RootSetPayload* rs = world.GetSingletonRead<scene::RootSetPayload>();
    return rs != nullptr ? rs->count : 0u;
}

void SetParentOk(ecs::World& world, ecs::Entity child, ecs::Entity parent) {
    auto cmds = world.Commands();
    REQUIRE(scene::SetParent(child, parent, cmds) == core::kErrorOk);
    Flush(world);
}

// 摘除入根集的根子树：链 e0 ⊃ e1 ⊃ ... ⊃ e_{n-1}（n = depth + 2），SetParent(e1,
// Null) 尾插摘根（S1-DEF-3 保序）——e1 入 RootSet，其子树深度 = depth（根 = 0）；
// e0 游离存活（不在根集——非门面编排对象，t08 口径锚定用）。
struct Chain {
    std::vector<ecs::Entity> all; // 全部链实体（all[0] = 游离链头，all[1] = 根子树根）
    ecs::Entity root;             // 根子树根（= all[1]）
};

Chain BuildRootSubtree(ecs::World& world, core::u32 depth) {
    Chain c{};
    const u32 chainLen = depth + 2u;
    for (u32 i = 0; i < chainLen; ++i) {
        const ecs::Entity e = world.Create();
        REQUIRE(world.IsAlive(e));
        c.all.push_back(e);
    }
    for (u32 i = 1; i < chainLen; ++i) {
        SetParentOk(world, c.all[i], c.all[i - 1]);
    }
    const u32 roots0 = RootCount(world);
    SetParentOk(world, c.all[1], ecs::Entity::Null()); // 摘根入 RootSet（depth 级联归零）
    REQUIRE(RootCount(world) == roots0 + 1u);
    c.root = c.all[1];
    return c;
}

// 销毁实体集（跳过已死——悬垂测试子块复用；[Game] 唯一写入者口径）
void DestroyEntities(ecs::World& world, const std::vector<ecs::Entity>& es) {
    auto cmds = world.Commands();
    for (const ecs::Entity e : es) {
        if (world.IsAlive(e)) {
            cmds.Destroy(e);
        }
    }
    Flush(world);
}

// 死根压实（直写 RootSet 单例——test_prefab.cpp CompactDeadRoots 同口径）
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

// ---- 活跃事务注入（详设 §8 关停两态/聚合口径载体）--------------------------------
void StartWaitingTransition() {
    scene::SceneTransitionDesc desc{};
    desc.outLevel = asset::Guid{0x5CE11A00ull, 0xFEED0001ull};
    REQUIRE(scene::StartTransition(desc) == core::kErrorOk);
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::WaitingAssets);
}

void CancelTransitionOk() {
    REQUIRE(scene::CancelTransition() == core::kErrorOk);
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
}

} // namespace

// =============================================================================
// scene_fa.t01 —— 合规锚点（X08 编译期锚定 + 镜像 + App 只读查询面 + Profiler 零引用）
// §8：合规行「零 Renderer/RAHI/Physics/Editor/App 符号（X08）」「serializer 钩子外
//     直读组件布局扫描（登记点）」「App 只读查询面外泄扫描」「Profiler 符号零引用
//     扫描（S-6-ARB-2 方案 B）」+ ABI 行「scene_errors.h 编号比对（零私增）/聚合头
//     API 档位」——测试内锚定可编译期部分：include 面白名单（本 TU 仅 core/ecs/
//     scene/asset 契约头，零 profiler 头）+ 文件头 static_assert 镜像组；全仓符号
//     grep / 写通道外泄 grep 归主会话闸门（test_scene_hierarchy t07 先例）。
//     本用例零门面状态触面（整进程 decl 序 t02 前置态保持未初始化）。
// =============================================================================
TEST_CASE("scene_fa.t01 合规锚点 编译期镜像") {
    // SceneConfig 空结构占位值语义可用（S-6-ARB-3 方案 A）
    scene::SceneConfig cfg{};
    (void)cfg;
    // SceneStats v1-evolving 默认零值
    const scene::SceneStats st{};
    REQUIRE(st.entityCount == 0ull);
    REQUIRE(st.hierarchyDepthMax == 0u);
    REQUIRE(st.activeTransitions == 0u);
    REQUIRE(st.lastTransitionCommitMs == 0ull);
    // App 只读查询面唯一声明口径（S-6-ARB-4 方案 A 冻结二项）行为级锚定：本 TU
    // 零写通道调用（InstantiatePrefab/CreatePrefabFromEntities/SetParent 门面编排
    // 除外——SetParent 为 S-1 测试侧构建载体，非 App 依赖面）；写通道 grep 归闸门。
}

// =============================================================================
// scene_fa.t02 —— 未初始化拒绝面（§8 边界「Shutdown 后调用拒绝」前置态 + §5 行）
// 门面态短路先于一切 ECS 触达（QuerySceneStats/SceneShutdown 非初始化态早退）——
// 本用例刻意运行于 ScopedEcs 之外（装配序防御行为级锚定；双模式兼容：fresh 进程
// 天然未初始化，整进程 decl 序 t01 未触门面态）。
// =============================================================================
TEST_CASE("scene_fa.t02 未初始化拒绝面") {
    const scene::SceneStats st1 = scene::QuerySceneStats();
    REQUIRE(st1.entityCount == 0ull);
    REQUIRE(st1.hierarchyDepthMax == 0u);
    REQUIRE(st1.activeTransitions == 0u);
    REQUIRE(st1.lastTransitionCommitMs == 0ull);
    scene::SceneShutdown(); // 未初始化拒绝 no-op（具名错误经日志通道——API-R04 行为级）
    scene::SceneShutdown(); // 重复拒绝面稳定（幂等，不崩溃）
    const scene::SceneStats st2 = scene::QuerySceneStats();
    REQUIRE(st2.entityCount == 0ull); // 拒绝面零快照漂移
}

// =============================================================================
// scene_fa.t03 —— Init 全注册链路 + 重复 Init 拒绝（§8 正常① + 边界「重复 Init
// 拒绝」+ §6 验收「Init 幂等/重复拒绝」）
// 整进程 decl 序唯一一次成功 Init 窗口由本用例承接（登记-2）；per-case 新鲜进程
// 同样由本用例承接——双模式断言一致。
// =============================================================================
TEST_CASE("scene_fa.t03 Init 全注册链路与重复拒绝") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    asset::facade_stub::Registry& r = asset::facade_stub::R();

    const int reg0 = r.registerCalls.load(std::memory_order_relaxed);
    const std::size_t regs0 = r.registrations.size();
    REQUIRE(EnsureFacadeInit()); // 双模式均为本用例首次成功 Init

    // ---- 注册观察：恰 2 次；序 = Level → Prefab；四元组形态（详设 §4 步骤 2）----
    REQUIRE(r.registerCalls.load(std::memory_order_relaxed) == reg0 + 2);
    REQUIRE(r.registrations.size() == regs0 + 2);
    const asset::facade_stub::Registration& lvl = r.registrations[regs0];
    const asset::facade_stub::Registration& pfb = r.registrations[regs0 + 1];
    REQUIRE(lvl.name == "Level");
    REQUIRE(pfb.name == "Prefab");
    REQUIRE(lvl.loader != nullptr);          // loader = 文本/二进制反序列化钩子（桥接 S-5b）
    REQUIRE(lvl.gpuAssembler == nullptr);    // 空实现 = CPU-only 直通（S-6-ARB-1 经 AS-5 回填）
    REQUIRE(lvl.evictor != nullptr);         // evictor = 释放反序列化块
    REQUIRE(lvl.share == 0.0f);              // memoryBudgetShare = 0.0
    REQUIRE(pfb.loader != nullptr);
    REQUIRE(pfb.gpuAssembler == nullptr);
    REQUIRE(pfb.evictor != nullptr);
    REQUIRE(pfb.share == 0.0f);
    // 组件注册生效（详设 §4 步骤 1——S-1 提供侧，钩子归 ECS 注册表口径）
    const ecs::ComponentInfo* ti = ecs::Describe(ecs::ComponentTraits<scene::TransformPayload>::kId);
    REQUIRE(ti != nullptr);
    const ecs::ComponentInfo* hi = ecs::Describe(ecs::ComponentTraits<scene::HierarchyPayload>::kId);
    REQUIRE(hi != nullptr);
    const ecs::ComponentInfo* ri = ecs::Describe(ecs::ComponentTraits<scene::RootSetPayload>::kId);
    REQUIRE(ri != nullptr);
    REQUIRE(ri->isSingleton);

    // ---- 重复 Init 拒绝（AlreadyInitialized 语义——Core 通用段调用序非法镜像）----
    const core::Result<void> dup = scene::SceneInit(scene::SceneConfig{});
    REQUIRE(dup.IsErr());
    REQUIRE(dup.error == scene::kErrorSceneInvalidParam);
    REQUIRE(r.registerCalls.load(std::memory_order_relaxed) == reg0 + 2); // 拒绝路径零注册副作用
    REQUIRE(r.registrations.size() == regs0 + 2);

    // ---- 幂等验收（详设 §6）：状态未被重复调用破坏——观测面仍正常聚合 -----------
    const scene::SceneStats st = scene::QuerySceneStats();
    REQUIRE(st.activeTransitions == 0u);
    REQUIRE(st.hierarchyDepthMax == 0u);
    REQUIRE(st.lastTransitionCommitMs == 0ull);
}

// =============================================================================
// scene_fa.t04 —— QuerySceneStats 四字段聚合（§8 正常③ + 边界「空场景统计零值」）
// 空 RootSet 物化前 GetRootEntities = 空集（Null 全 API 安全口径）→ 深度零值；
// entityCount 空场景零值 = ECS-10 帧末快照口径（登记-4）。
// =============================================================================
TEST_CASE("scene_fa.t04 QuerySceneStats 四字段聚合") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureFacadeInit();

    // ---- 空场景（无 Level/无 transition/无 RootSet 物化）：零值 ------------------
    const scene::SceneStats empty = scene::QuerySceneStats();
    REQUIRE(empty.entityCount == 0ull); // ECS-10 首帧前零快照（登记-4）
    REQUIRE(empty.hierarchyDepthMax == 0u);
    REQUIRE(empty.activeTransitions == 0u);
    REQUIRE(empty.lastTransitionCommitMs == 0ull);

    // ---- 多根聚合：RootSet 物化 + 两根子树（深度 1 / 深度 2）→ 取最大 ------------
    SeedRootSet(world);
    const u64 entities0 = world.QueryStats().entityCount; // 基线（含 RootSet 伪实体时序容忍）
    const Chain c1 = BuildRootSubtree(world, 1u);
    const Chain c2 = BuildRootSubtree(world, 2u);
    Flush(world);

    const scene::SceneStats st = scene::QuerySceneStats();
    REQUIRE(st.entityCount == entities0 + 7ull); // 游离链头 2 + 根子树 5
    REQUIRE(st.hierarchyDepthMax == 2u);         // max(1, 2)
    REQUIRE(st.activeTransitions == 0u);

    // ---- lastTransitionCommitMs：S-4 打点产物直读（SF-2 消费面，S-6-ARB-2 方案 B）--
    asset::facade_stub::R().lastCommitMs.store(12345ull, std::memory_order_relaxed);
    const scene::SceneStats st2 = scene::QuerySceneStats();
    REQUIRE(st2.lastTransitionCommitMs == 12345ull);
    asset::facade_stub::R().lastCommitMs.store(0, std::memory_order_relaxed);

    // ---- activeTransitions：WaitingAssets 注入 → 1；取消 → 0（单活跃事务互斥）----
    StartWaitingTransition();
    const scene::SceneStats st3 = scene::QuerySceneStats();
    REQUIRE(st3.activeTransitions == 1u);
    CancelTransitionOk();
    const scene::SceneStats st4 = scene::QuerySceneStats();
    REQUIRE(st4.activeTransitions == 0u);
    REQUIRE(st4.hierarchyDepthMax == 2u); // 取消不影响结构聚合
}

// =============================================================================
// scene_fa.t05 —— 统计聚合悬垂跳过（§8 异常「统计聚合遇悬垂：代际失效跳过——
// 不崩溃」）：死根形态 / 死尾句柄形态 / 悬垂 firstChild 链终止形态（尾插保序
// S1-DEF-3 口径——链终止于首个死句柄，后续兄弟不可达为防御口径行为）。
// =============================================================================
TEST_CASE("scene_fa.t05 统计聚合悬垂跳过") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureFacadeInit();
    SeedRootSet(world);

    // ---- 子块 A：死根（RootSet 残留死句柄）——SubtreeMaxDepth 代际失效返 0 ---------
    {
        const Chain c = BuildRootSubtree(world, 2u);
        Flush(world);
        const scene::SceneStats before = scene::QuerySceneStats();
        REQUIRE(before.hierarchyDepthMax == 2u);
        auto cmds = world.Commands();
        cmds.Destroy(c.root); // 仅销毁根——RootSet 残留死句柄 + 存活悬垂子代
        Flush(world);
        const scene::SceneStats after = scene::QuerySceneStats();
        REQUIRE(after.hierarchyDepthMax == 0u); // 死根跳过（不崩溃）
        DestroyEntities(world, c.all);
        CompactDeadRoots(world);
    }

    // ---- 子块 B：死尾句柄 / 悬垂 firstChild（链终止防御口径）----------------------
    {
        const Chain c = BuildRootSubtree(world, 2u); // root ⊃ mid ⊃ leaf
        const ecs::Entity extra = world.Create();
        SetParentOk(world, extra, c.root); // 尾插：root 链 = mid → extra
        Flush(world);
        const scene::SceneStats full = scene::QuerySceneStats();
        REQUIRE(full.hierarchyDepthMax == 2u);

        DestroyEntities(world, {extra}); // 死尾句柄：主链遍历先收口（break 于 next 死句柄）
        const scene::SceneStats tailDead = scene::QuerySceneStats();
        REQUIRE(tailDead.hierarchyDepthMax == 2u); // 存活主链不受牵连

        auto cmds = world.Commands();
        cmds.Destroy(c.all[2]); // 销毁 mid（firstChild）——root.firstChild 悬垂
        Flush(world);
        const scene::SceneStats after = scene::QuerySceneStats();
        REQUIRE(after.hierarchyDepthMax == 0u); // 链终止跳过（leaf 不可达，不崩溃）
        DestroyEntities(world, c.all);
        CompactDeadRoots(world);
    }
}

// =============================================================================
// scene_fa.t06 —— loader 钩子语义 + [IO] 线程约束 + 并发桥接（§8 边界「loader 钩子
// 在 [IO] 线程的约束断言」+ 并发「loader 钩子并发桥接无共享可变态」）
// 钩子经 SF-1 缝注册观察面取指（SceneInit 注册产物）：
//   空 blob → 失败上抛（API-R04 不静默）；非空 blob → 解码块装载（内容逐字节等同 /
//   Tag=Asset / 对齐 16 / errorCtx 空）；evictor = Asset Record 驱逐释放路径
//   （移出所有权验证——值语义归还口径登记-9）；
//   [IO] 约束行为级 = 钩子零 ECS 触达（统计快照零变更，登记-7）。
// =============================================================================
TEST_CASE("scene_fa.t06 loader 钩子语义与 IO 并发桥接") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureFacadeInit();

    const asset::facade_stub::Registration* lvl = FindRegistration("Level");
    REQUIRE(lvl != nullptr);
    REQUIRE(lvl->loader != nullptr);
    REQUIRE(lvl->evictor != nullptr);
    using LoaderFn = asset::DecodeResult (*)(const asset::DecodeContext&);
    using EvictFn = void (*)(void*);
    const LoaderFn loader = lvl->loader;
    const EvictFn evictor = lvl->evictor;

    // ---- 空 blob → 失败上抛（API-R04 不静默；S-5b 显式失败口径一致）--------------
    {
        const asset::DecodeContext ctx{};
        const asset::DecodeResult r = loader(ctx);
        REQUIRE(r.cpuBlob.data == nullptr);
        REQUIRE(r.cpuBlob.size == 0u);
        REQUIRE(!r.errorCtx.IsEmpty()); // 原始错误上下文必填（D-4）
    }

    // ---- 非空 blob → 解码块装载（内容等同 / Tag=Asset / 对齐 16 / errorCtx 空）----
    // 所有权口径（登记-9）：DecodeResult.cpuBlob = OwnedBuffer 值语义所有权链
    //（拷贝=深拷贝 / 移动=转移 / 析构=MemFree 归还，platform.hpp 冻结契约）——
    // 本段归还经 r 块尾析构承接，禁手动 evictor 管辖中块（重复归还 = DEBUG 断言，
    // 返修单 #1 t06 SIGABRT 根因）。「逐字节等同」在深拷贝/NRVO 两路径均成立。
    {
        core::u8 raw[32];
        for (int b = 0; b < 32; ++b) {
            raw[b] = static_cast<core::u8>(0x30 + b);
        }
        asset::DecodeContext ctx{};
        ctx.blob = std::span<const core::u8>{raw, sizeof(raw)};
        const asset::DecodeResult r = loader(ctx);
        REQUIRE(r.errorCtx.IsEmpty());
        REQUIRE(r.cpuBlob.data != nullptr);
        REQUIRE(r.cpuBlob.size == sizeof(raw));
        REQUIRE(r.cpuBlob.tag == core::MemTag::Asset); // MEM-R01
        REQUIRE((reinterpret_cast<std::uintptr_t>(r.cpuBlob.data) % 16u) == 0u); // 对齐 16 契约
        REQUIRE(std::memcmp(r.cpuBlob.data, raw, sizeof(raw)) == 0);
    }

    // ---- evictor = 释放反序列化块（Asset Record 驱逐释放路径）：移出所有权验证 ----
    //（std::move 移出 DecodeResult 值语义管辖 → evictor（MemFree）→ data/size 置空
    // 防 OwnedBuffer 析构双归还；移动=转移所有权为冻结契约，源置空后析构 no-op）
    {
        core::u8 raw[16];
        for (int b = 0; b < 16; ++b) {
            raw[b] = static_cast<core::u8>(0x40 + b);
        }
        asset::DecodeContext ctx{};
        ctx.blob = std::span<const core::u8>{raw, sizeof(raw)};
        asset::DecodeResult r = loader(ctx);
        REQUIRE(r.errorCtx.IsEmpty());
        REQUIRE(r.cpuBlob.data != nullptr);
        core::OwnedBuffer block = std::move(r.cpuBlob); // 移动 = 转移所有权（契约）
        evictor(block.data);
        block.data = nullptr; // 所有权已移交 evictor——置空防析构双归还
        block.size = 0;
        // evictor(nullptr) = 幂等 no-op（MemFree 契约同口径）
        evictor(nullptr);
    }

    // ---- [IO] 行为级约束：钩子零 ECS 触达（THR-R04——统计快照零变更，登记-7）------
    //（归还经 DecodeResult 值语义析构承接——登记-9）
    {
        const u64 snap0 = world.QueryStats().entityCount;
        core::u8 raw[16];
        for (int b = 0; b < 16; ++b) {
            raw[b] = static_cast<core::u8>(0x50 + b);
        }
        asset::DecodeContext ctx{};
        ctx.blob = std::span<const core::u8>{raw, sizeof(raw)};
        const asset::DecodeResult r = loader(ctx);
        REQUIRE(r.cpuBlob.data != nullptr);
        REQUIRE(world.QueryStats().entityCount == snap0);
    }

    // ---- 并发桥接：4 IO 仿真线程并发调用同一钩子（纯函数式——无共享可变态）--------
    // 线程纪律：worker 只记 atomic 标志（Catch2 断言非线程安全）；
    // 时间纪律：steady_clock 截止（5s）——超时置失败标志后退出。
    constexpr int kWorkers = 4;
    constexpr int kIters = 50;
    std::atomic<bool> bad{false};
    std::atomic<int> doneIters{0};
    auto worker = [&loader, &bad, &doneIters](int id) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        for (int i = 0; i < kIters; ++i) {
            if (std::chrono::steady_clock::now() >= deadline) {
                bad.store(true, std::memory_order_relaxed);
                return;
            }
            core::u8 raw[32];
            for (int b = 0; b < 32; ++b) {
                raw[b] = static_cast<core::u8>((id * 131 + i * 7 + b) & 0xFF);
            }
            asset::DecodeContext ctx{};
            ctx.blob = std::span<const core::u8>{raw, sizeof(raw)};
            const asset::DecodeResult r = loader(ctx);
            if (r.cpuBlob.data == nullptr || r.cpuBlob.size != sizeof(raw) ||
                std::memcmp(r.cpuBlob.data, raw, sizeof(raw)) != 0 || !r.errorCtx.IsEmpty()) {
                bad.store(true, std::memory_order_relaxed);
                return;
            }
            // 归还 = DecodeResult 值语义析构承接（OwnedBuffer 所有权链——登记-9；
            // MemAlloc/MemFree 契约 [Any] 线程安全，并发桥接无共享可变态）
            doneIters.fetch_add(1, std::memory_order_relaxed);
        }
    };
    std::vector<std::thread> threads;
    threads.reserve(kWorkers);
    for (int w = 0; w < kWorkers; ++w) {
        threads.emplace_back(worker, w);
    }
    for (std::thread& t : threads) {
        t.join(); // worker 受自身 5s 截止 + 固定轮次约束，join 有界
    }
    REQUIRE(!bad.load());
    REQUIRE(doneIters.load() == kWorkers * kIters);
}

// =============================================================================
// scene_fa.t07 —— 并发：[Any] QuerySceneStats 与 [Game] 结构变更并发（§8 并发行①
// 「快照一致性口径」）
// 线程纪律：主线程为唯一 [Game] 写入者（THR-R02 结构变更仅主线程）；worker 仅触
// [Any] 只读面（QuerySceneStats）；Catch2 断言非线程安全 → worker 只记 atomic
// 标志，join 后断言。时间纪律：worker steady_clock 截止（5s）+ stop 标志。
// =============================================================================
TEST_CASE("scene_fa.t07 并发 Any 查询与 Game 结构变更") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureFacadeInit();
    SeedRootSet(world);

    std::atomic<bool> stop{false};
    std::atomic<bool> bad{false};
    std::atomic<u32> queryIters{0};

    auto queryWorker = [&]() {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!stop.load(std::memory_order_relaxed)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                break; // 截止时间退出（无无限等待）
            }
            const scene::SceneStats st = scene::QuerySceneStats(); // [Any] 调用即聚合
            if (st.hierarchyDepthMax > 64u) { // 深度上限口径（kMaxWalkDepth 64 截断）
                bad.store(true, std::memory_order_relaxed);
            }
            if (st.activeTransitions > 1u) { // 单活跃事务互斥口径
                bad.store(true, std::memory_order_relaxed);
            }
            if (st.entityCount > 1000000ull) {
                bad.store(true, std::memory_order_relaxed);
            }
            queryIters.fetch_add(1, std::memory_order_relaxed);
        }
    };

    std::thread worker(queryWorker);

    // 主线程：[Game] 唯一写入者——建根子树/销毁交错循环（实体守恒）
    constexpr u32 kConcRounds = 30;
    for (u32 i = 0; i < kConcRounds; ++i) {
        const Chain c = BuildRootSubtree(world, 2u);
        Flush(world);
        DestroyEntities(world, c.all);
        CompactDeadRoots(world);
        if (bad.load(std::memory_order_relaxed)) {
            break;
        }
    }

    stop.store(true, std::memory_order_relaxed);
    worker.join(); // worker 受自身 5s 截止约束，join 有界

    REQUIRE(!bad.load());
    REQUIRE(queryIters.load() > 0);
}

// =============================================================================
// scene_fa.t08 —— Shutdown 编排顺序 + 关停后拒绝（§8 正常② + 异常「关停时活跃
// 事务两态」之 WaitingAssets + 边界「Shutdown 后调用拒绝」）
// 编排序断言（详设 §4）：① WaitingAssets 取消（GetTransitionState 回归 Idle）→
// ② 全部 RootSet 根子树销毁 → ③ SubmitRefDeltas 结算（SF-3 空批直通——登记-6）→
// ④ 迁移器注册表保留（SKIP 注记——登记-5）→ ⑤ 桥接拆除（统计停止零值快照）。
// 【SKIP 注记】Committing 态分支（登记-3）——单帧同步点瞬时态不可进程内注入。
// =============================================================================
TEST_CASE("scene_fa.t08 Shutdown 编排顺序与关停后拒绝") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    EnsureFacadeInit();
    SeedRootSet(world);

    const Chain c1 = BuildRootSubtree(world, 1u);
    const Chain c2 = BuildRootSubtree(world, 2u);
    Flush(world);

    // 活跃事务注入（WaitingAssets 窗口——详设 §5 关停两态）
    StartWaitingTransition();

    const int submit0 = asset::facade_stub::R().submitCalls.load(std::memory_order_relaxed);
    const int submitDelta0 = asset::facade_stub::R().submitDeltas.load(std::memory_order_relaxed);

    scene::SceneShutdown(); // 直修：namespace 别名不参与成员查找，补限定

    // 编排①：取消生效（仅 WaitingAssets 窗口——CancelTransition → Idle）
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
    // 编排②：根子树全部销毁（RootSet 根 + 子树；游离链头不在根集——非编排对象）
    for (std::size_t i = 1; i < c1.all.size(); ++i) {
        REQUIRE(!world.IsAlive(c1.all[i]));
    }
    for (std::size_t i = 1; i < c2.all.size(); ++i) {
        REQUIRE(!world.IsAlive(c2.all[i]));
    }
    REQUIRE(world.IsAlive(c1.all[0]));
    REQUIRE(world.IsAlive(c2.all[0]));
    DestroyEntities(world, {c1.all[0], c2.all[0]}); // 测试侧回收游离链头
    // 编排③：引用结算直通（SF-3 空批口径——登记-6；恰一次调用、零 delta 项）
    REQUIRE(asset::facade_stub::R().submitCalls.load(std::memory_order_relaxed) == submit0 + 1);
    REQUIRE(asset::facade_stub::R().submitDeltas.load(std::memory_order_relaxed) == submitDelta0);
    // 编排④：迁移器注册表保留（S-5b 进程级）——SKIP 注记（登记-5，无可观测面）
    // 编排⑤：桥接拆除 → 统计停止（QuerySceneStats 关停态零值快照 + 具名日志）
    const scene::SceneStats st = scene::QuerySceneStats();
    REQUIRE(st.entityCount == 0ull);
    REQUIRE(st.hierarchyDepthMax == 0u);
    REQUIRE(st.activeTransitions == 0u);
    REQUIRE(st.lastTransitionCommitMs == 0ull);

    // 关停后重复 Shutdown：拒绝 no-op（void 契约——具名错误经日志通道，API-R04）
    scene::SceneShutdown(); // 直修：namespace 别名不参与成员查找，补限定
    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle);
}

// =============================================================================
// scene_fa.t09 —— Shutdown 100 次压测验收（§6「Shutdown 100 次（含活跃事务注入）
// 无残留」）
// 双模式（登记-2）：per-case 新鲜进程 = 本用例承接活跃事务注入 + 首次有效关停 +
// 99 次拒绝 no-op；整进程 decl 序 = t08 已承接编排，本用例 100 次均为拒绝 no-op。
// 时间纪律：steady_clock 截止（20s）——超时置失败标志后退出。
// =============================================================================
TEST_CASE("scene_fa.t09 Shutdown 100 次压测验收") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    const bool fresh = EnsureFacadeInit();

    std::vector<ecs::Entity> subtreeEntities;
    if (fresh) {
        // per-case 新鲜进程：活跃事务注入 + 首次有效关停由本用例承接
        SeedRootSet(world);
        const Chain c = BuildRootSubtree(world, 2u);
        Flush(world);
        StartWaitingTransition();
        subtreeEntities.assign(c.all.begin() + 1, c.all.end()); // 根 + 子树（编排对象）
    }

    const int submit0 = asset::facade_stub::R().submitCalls.load(std::memory_order_relaxed);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    bool timedOut = false;
    for (int i = 0; i < 100; ++i) {
        scene::SceneShutdown(); // 直修：namespace 别名不参与成员查找，补限定
        if (std::chrono::steady_clock::now() >= deadline) {
            timedOut = true; // 截止时间纪律：超时置失败标志后退出
            break;
        }
    }
    REQUIRE(!timedOut);

    REQUIRE(scene::GetTransitionState() == scene::TransitionState::Idle); // 无事务残留
    if (fresh) {
        for (const ecs::Entity e : subtreeEntities) {
            REQUIRE(!world.IsAlive(e)); // 无实体残留（编排恰一次生效）
        }
        REQUIRE(asset::facade_stub::R().submitCalls.load(std::memory_order_relaxed) ==
                submit0 + 1); // 结算恰一次（重复关停零副作用）
    }
    // 关停后一切 API 拒绝：零值快照（API-R04 具名日志行为级）
    const scene::SceneStats st = scene::QuerySceneStats();
    REQUIRE(st.entityCount == 0ull);
}

// =============================================================================
// scene_fa.t10 —— Init 注册冲突失败具名报告 + 关停态 Init 拒绝（§8 异常「Init 注册
// 冲突失败具名报告」+ 边界「Shutdown 后调用拒绝」）
// 双模式兼容设计（登记-2），分支判定 = r1 注入错误码判别 + 注册计数增量校验
//（返修单 #2：原「累计注册计数 == 0」判定在 decl 下失效——t03 已累计 2 次，
// 误入注入分支致 :1022 REQUIRE 失败；累计计数作起点无关量废弃）：
//   per-case 新鲜进程路径：按序失败注入（第 1 次 = "Level"）→ 错误码透传具名报告 +
//   失败项零残留 + 状态回退证据（二次尝试越过 CAS 到达组件注册步 → 进程级一次性
//   注册冲突 DuplicateName——CAS 回退至未初始化的行为级证明，详设 §5 装配中止回退）；
//   整进程 decl 序路径：t08/t09 已关停 → 关停态拒绝（零注册副作用——CAS 短路，
//   注入消耗不到，failCallIndex 激活无害）。
// 拒绝码锚点（协调点 2 仲裁口径）：关停态/重复 Init 拒绝 = Core 通用段调用序非法
//   通道（详设 §5「AlreadyInitialized 语义，Core 通用段无专用编号」）——
//   core::kErrorCoreInvalidParam（binser.hpp 唯一定义点，0x0001'0002；与
//   scene::kErrorSceneInvalidParam 镜像同值，t01 static_assert 等价锚定），零私增。
// =============================================================================
TEST_CASE("scene_fa.t10 Init 注册冲突具名报告与关停态拒绝") {
    ScopedEcs guard;
    ResetStubs();
    ecs::World& world = ecs::ECS::GetWorld();
    asset::facade_stub::Registry& r = asset::facade_stub::R();

    r.failCallIndex.store(1, std::memory_order_relaxed); // 第 1 次注册调用（"Level"）注入失败
    const int calls0 = r.registerCalls.load(std::memory_order_relaxed); // 分支无关起点
    const std::size_t regs0 = r.registrations.size(); // 注册观察累计口径（decl 下 t03 已有产出）
    const core::Result<void> r1 = scene::SceneInit(scene::SceneConfig{});
    const int calls1 = r.registerCalls.load(std::memory_order_relaxed);

    if (r1.IsErr() && r1.error == ecs::kErrorOutOfMemory && calls1 == calls0 + 1) {
        // ---- per-case 新鲜进程路径：注册冲突注入 → 具名报告（缺哪项报告哪项——
        // 详设 §5）。注入失败码透传（不重映射，API-R04）+ 注册步恰一次触达（增量校验）。--
        REQUIRE(r1.IsErr());
        REQUIRE(r1.error == ecs::kErrorOutOfMemory);
        REQUIRE(calls1 == calls0 + 1);
        REQUIRE(r.registrations.empty()); // 失败项零残留（无半成品注册）
        // 状态回退证据：二次尝试（注入解除）越过 CAS 到达组件注册步——组件注册表
        // 进程级一次性（重复注册 = DuplicateName 显式失败）即「回退未初始化态」的
        // 行为级证明（若未回退，CAS 将先决拒绝且不会触达组件注册）。
        r.failCallIndex.store(0, std::memory_order_relaxed);
        const core::Result<void> r2 = scene::SceneInit(scene::SceneConfig{});
        REQUIRE(r2.IsErr());
        REQUIRE(r2.error == ecs::kErrorEcsDuplicateName);
        REQUIRE(r.registerCalls.load(std::memory_order_relaxed) == calls1); // 组件注册先于 Asset 注册（编排序①）
    } else {
        // ---- 整进程 decl 序：门面已关停（t08/t09）——CAS 关停态拒绝（边界
        // 「Shutdown 后调用拒绝」；注入路径由 --per-case 承接——登记-2）。
        // 拒绝码 = Core 通用段调用序非法通道（协调点 2 仲裁口径——t10 头注）；
        // CAS 短路先于注册步 → 注册零增量 + 注入消耗不到（failCallIndex 保持 1）。
        REQUIRE(r1.IsErr());
        REQUIRE(r1.error == core::kErrorCoreInvalidParam);
        REQUIRE(calls1 == calls0); // CAS 短路零注册副作用（注册步未触达）
        REQUIRE(r.registrations.size() == regs0); // 注入分支未触达——注册观察零增量
        const core::Result<void> r2 = scene::SceneInit(scene::SceneConfig{});
        REQUIRE(r2.IsErr());
        REQUIRE(r2.error == core::kErrorCoreInvalidParam); // 关停态拒绝面稳定
        REQUIRE(r.registerCalls.load(std::memory_order_relaxed) == calls1); // 拒绝路径零注册副作用
        r.failCallIndex.store(0, std::memory_order_relaxed);
    }
}
