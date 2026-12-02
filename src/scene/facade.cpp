// =============================================================================
// Scene S-6 模块门面与观测（facade）· 实现（facade.cpp）
// 详设路径：docs/scene/facade_detailed_design.md（v1.1，评审通过批次 2 叶子评审
//           2026-11-28，已冻结落卷 2026-11-29）——逐条实现，不裁剪不改写。
// 契约锚点：父详设 §2.5/§2.6/§4.1/§4.4/§6/§8；split_L1 §3 S-6 行（App 只读查询
//           面唯一声明口径）、§4 依赖子图（触 S-1/S-4/S-5b）、§5 特化禁令。
// 依赖边界（详设 §1.3）：S-1（组件注册提供侧/层级结构只读遍历/RootSet）、S-4
//           （取消能力/transition 统计/提交耗时打点产物直读）、S-5b（loader 钩子
//           桥接）；模块级 ECS（World 统计/CommandBuffer/组件只读访问）、Asset
//           （资源类型注册缝/§2.5 SubmitRefDeltas）、Core（Result/日志/MemAlloc）。
//           **零 Profiler 符号（S-6-ARB-2 方案 B，2026-11-28——打点产生侧归 S-4）**；
//           禁直调 S-2/S-3/S-5a（门面只触 S-1/S-4/S-5b 桥接面，详设 §1.2）；禁
//           Renderer/RAHI/Physics/Editor/App 一切符号（X08 合规扫描口径登记点）。
// 线程：SceneInit/SceneShutdown [Game]；QuerySceneStats [Any]（S-6-ARB-5 方案 A：
//       调用即聚合，无缓存）；loader/evictor 钩子 [IO]/[Game 提交点]（THR-R04：
//       实体写入不入队，仅产出解码块）。
// 内存：调用即聚合零堆分配（栈递归 + 深度上限 64，同 S-1 压测口径）；门面状态 =
//       单原子枚举（THR-R03 原语承载）；零自有注册表/零自有常驻容器（≤4MB 模块
//       预算汇总口径登记，详设 §3）。解码块 Tag=Asset（MEM-R01，对齐 16 契约）。
// 错误码：Scene 段唯一定义点 = scene_errors.h（本叶维护者，零私增）；重复 Init/
//         关停后调用 = Core 通用段调用序非法通道（0x0001'0002 镜像——先例
//         scene_hierarchy.h kErrorSceneInvalidParam；专用编号未登记零私增，
//         缺口登记交付报告）。
// 集成缝（scene-B prefab.cpp 集成缝 A/B 先例；缺口编号 SF-1~SF-3 登记交付报告，
// 簇级编译对齐 + 替身链接兜底，禁 scene 侧二次真值）：
//   SF-1：Asset 资源类型注册面（asset_type_hooks.h v1-evolving 未随批交付）；
//   SF-2：S-4 提交耗时打点产物访问器（transition §2 冻结契约未含）；
//   SF-3：销毁实体组件级 GUID 引用枚举面（归属 S-2 会话簿记，门面禁直调 S-2）。
// =============================================================================

#include "scene/facade.hpp"

#include <atomic>
#include <cstring>
#include <span>

#include "asset/asset.h"
#include "asset/facade.hpp" // SF-1 真实面（asset-E facade 叶契约头，主会话直修 2026-12-02）
#include "asset/decoders.hpp"
#include "core/memory.hpp"
#include "ecs/ecs.hpp"
#include "scene/level_ops.hpp" // 显式实例化锚类型（LevelIR）
#include "scene/instantiate.hpp" // LevelResource 标记类型
#include "scene/scene_errors.h"
#include "scene/scene_hierarchy.h"
#include "scene/transition.hpp"

// ---- 集成缝 SF-1（Asset 资源类型注册面）——【主会话直修 2026-12-02，asset-E facade
// 叶交付对齐】asset_type_hooks.h 未单独交付；真实面 = asset/facade.hpp 契约头
// RegisterResourceType(const ResourceTypeDesc&) → Result<ResourceTypeId>（唯一定义点，
// v1-evolving，详设 §1.2 明示接受 Scene S-6 调用面）——原 5 参预声明撤除，调用点迁移
// desc 形态（五字段 name/memoryBudgetShare/loader/gpuAssembler/evictor 与本文件原
// 四位约定逐字同构；ResourceTypeDesc 镜像注记「待 asset_type_hooks.h 对账迁移」即本面）。

// ---- 显式实例化锚（主会话直修 2026-12-02，asset-E facade 叶真模板落位）----------
// 原「GetLoadState<T>×2 实例化 / Load<LevelResource>」锚由 tests/scene/test_facade.cpp
// 替身段承载（替身撤除归对账批）——生产消费面（transition.cpp/instantiate.cpp/prefab.cpp）
// 需外部链接符号，消费者侧职责承载（test_prefab.cpp :257 先例：-O2 隐式实例化 internal 化）。
namespace scene_ns = engine::scene;
template engine::asset::LoadState engine::asset::GetLoadState<scene_ns::LevelIR>(
    engine::asset::AssetHandle<scene_ns::LevelIR>) noexcept;
template engine::asset::LoadState engine::asset::GetLoadState<scene_ns::LevelResource>(
    engine::asset::AssetHandle<scene_ns::LevelResource>) noexcept;
template engine::asset::AssetHandle<scene_ns::LevelResource>
engine::asset::Load<scene_ns::LevelResource>(engine::asset::Guid, engine::asset::LoadFlags);

namespace engine::scene {

// ---- 集成缝 SF-2（S-4 提交耗时打点产物消费面）----------------------------------
// S-6-ARB-2 方案 B（2026-11-28）：打点产生侧归 S-4，本叶零 Profiler 符号、直读
// S-4 打点产物聚合 lastTransitionCommitMs。transition 详设 §2 冻结契约（v1-frozen）
// 未含打点产物访问器——消费面签名以 S-4 交付为准，簇级编译对齐（签名冲突/链接缺位
// 均为预期集成面，替换真值归 S-4）。
[[nodiscard]] core::u64 GetLastTransitionCommitMs() noexcept;

//【主会话直修 2026-12-02】SF-2 缝 v1 stub 语义承载：transition 详设 v1-frozen 契约未含
// 打点产物访问器（S-4 未交付）——生产闭包链接缺位实证（tests 替身⑦撤除归对账批后
// 缺口暴露）。v1 恒 0（与 facade F-S2 统计读面缺口口径同族：v1 恒 0 承载）；S-4 访问器
// 交付时删本 stub 改链真值（签名以 S-4 交付为准，上方预声明同步撤除）。
core::u64 GetLastTransitionCommitMs() noexcept { return 0u; }

namespace {

// ---- 门面状态（THR-R03：跨线程共享可变态仅经原子原语承载）----------------------
// [Any] 读（QuerySceneStats 拒绝面）/ [Game] 写（Init/Shutdown 编排，CAS 单飞）。
enum class FacadeState : core::u8 { kUninitialized = 0, kInitialized, kShutdown };
std::atomic<FacadeState> g_facadeState{FacadeState::kUninitialized};

// 层级深度压测上限（同 S-1 GetWorldTransform 口径 64；超限截断 + 告警计数）。
constexpr core::u32 kMaxWalkDepth = 64;

// ---- loader/evictor 钩子实现体（[IO]；详设 §4 步骤 2 桥接 S-5b）----------------
// [IO] 线程约束（THR-R04：IO 线程禁触 ECS；产物经装配消息交主线程）：实体写入
// 不入队，仅产出解码块——解码执行面（NodeTree 重建 + 迁移链 + 实体写入）归 S-5b
// 共享分发器 DispatchLevelIr，[Game] 装配期经 Asset 装配消息驱动（与 prefab.cpp
// RegisterPrefabRecord 载荷登记同构）。v1 解码块 = 反序列化 IR 载荷直通装载
//（S-5b 无 [IO] 安全的仅解码公共面——登记交付报告，簇级仲裁落位）。
// 空 blob → 失败上抛（API-R04 不静默，与 S-5b 显式失败口径一致，详设 §5 loader
// 钩子桥接失败行）。块内存 Tag=Asset（MEM-R01；对齐 16，MemAlloc 契约）。
[[nodiscard]] asset::DecodeResult DecodeSceneBlobHook(const asset::DecodeContext& ctx) noexcept {
    asset::DecodeResult out;
    if (ctx.blob.empty()) {
        out.errorCtx.Set("scene loader: 空 blob（解码失败上抛，API-R04 不静默）");
        return out;
    }
    void* raw = core::MemAlloc(ctx.blob.size(), 16, core::MemTag::Asset);
    if (raw == nullptr) {
        out.errorCtx.Set("scene loader: 解码块装载 MemAlloc 失败（OOM）");
        return out;
    }
    std::memcpy(raw, ctx.blob.data(), ctx.blob.size());
    out.cpuBlob.data = static_cast<core::u8*>(raw);
    out.cpuBlob.size = ctx.blob.size();
    out.cpuBlob.tag = core::MemTag::Asset;
    return out;
}

// evictor = 释放反序列化块（详设 §4 步骤 2；Asset LRU 驱逐联动，详设 §7）。解码块
// 装载语义 = DecodeSceneBlobHook 的 MemAlloc 原始指针（Asset Record 一次性所有权
// 链）；nullptr = 幂等 no-op（MemFree 契约同口径）。
void EvictSceneBlobHook(void* decodedBlock) noexcept {
    core::MemFree(decodedBlock);
}

// ---- 子树深度/销毁遍历（零堆分配：栈递归 + 深度上限；悬垂代际跳过不崩溃，详设 §5）----
// 环不可能：S-1 SetParent 环检测不变量（父链闭环 → InvalidParam，不修改任何状态）。

// 子树最大深度（根层 = 0；非层级成员 = 自身层）。
core::u32 SubtreeMaxDepth(ecs::World& world, ecs::Entity entity, core::u32 depth) noexcept {
    if (!world.IsAlive(entity)) {
        return 0; // 代际失效跳过（详设 §5「统计聚合遇悬垂」行——不崩溃）
    }
    core::u32 maxDepth = depth;
    if (depth >= kMaxWalkDepth) {
        if (depth == kMaxWalkDepth) { // 截断告警计一次（避免深层级刷屏）
            core::Log(core::LogLevel::Warn, "scene.facade", "统计遍历深度超限（{}）——截断", depth);
        }
        return maxDepth;
    }
    const HierarchyPayload* payload = world.Get<HierarchyPayload>(entity);
    if (payload == nullptr) {
        return maxDepth; // 非层级成员（RootSet 直挂等）——深度即自身层
    }
    for (ecs::Entity child = payload->firstChild; child != ecs::Entity::Null();) {
        if (!world.IsAlive(child)) {
            break; // 悬垂子代跳过（结构自愈归 S-1）
        }
        const HierarchyPayload* childPayload = world.Get<HierarchyPayload>(child);
        const core::u32 childDepth = SubtreeMaxDepth(world, child, depth + 1);
        if (childDepth > maxDepth) {
            maxDepth = childDepth;
        }
        if (childPayload == nullptr) {
            break; // 非层级成员无邻接链——链终止（防御口径，不崩溃）
        }
        child = childPayload->next;
    }
    return maxDepth;
}

// 子树销毁（前序入队 CommandBuffer；flush 归调用方——ECS-R04 结构变更唯一合法通道）。
void DestroySubtree(ecs::CommandBuffer& commands, ecs::World& world, ecs::Entity entity,
                    core::u32 depth) noexcept {
    if (!world.IsAlive(entity)) {
        return; // 代际失效跳过（详设 §5 悬垂口径）
    }
    commands.Destroy(entity);
    const HierarchyPayload* payload = world.Get<HierarchyPayload>(entity);
    if (payload == nullptr) {
        return; // 非层级成员——无子树
    }
    if (depth >= kMaxWalkDepth) {
        if (depth == kMaxWalkDepth) {
            core::Log(core::LogLevel::Warn, "scene.facade", "关停子树遍历深度超限（{}）——截断", depth);
        }
        return;
    }
    for (ecs::Entity child = payload->firstChild; child != ecs::Entity::Null();) {
        if (!world.IsAlive(child)) {
            break; // 悬垂子代跳过（结构自愈归 S-1）
        }
        const HierarchyPayload* childPayload = world.Get<HierarchyPayload>(child);
        DestroySubtree(commands, world, child, depth + 1);
        if (childPayload == nullptr) {
            break; // 链终止（防御口径，不崩溃）
        }
        child = childPayload->next;
    }
}

}  // namespace

// =============================================================================
// SceneInit（[Game]；装配期由 App 调用；预算 <10ms，O(注册项数)，详设 §6）
// 编排序（详设 §4）：① 组件注册（S-1 提供侧）→ ② Asset 资源类型注册（"Level"/
// "Prefab"，loader 桥接 S-5b）→ ③ 错误码/ABI 模块级登记生效。
// 重复 Init / 关停后调用 = 拒绝（AlreadyInitialized 语义——Core 通用段调用序非法
// 通道 0x0001'0002 镜像，先例 scene_hierarchy.h；专用编号未登记零私增）。注册
// 失败 = 具名报告（缺哪项失败码透传，装配中止并回退未初始化态，详设 §5）。
// =============================================================================
[[nodiscard]] core::Result<void> SceneInit(SceneConfig config) {
    (void)config; // S-6-ARB-3 方案 A：v1 空结构占位

    FacadeState expected = FacadeState::kUninitialized;
    if (!g_facadeState.compare_exchange_strong(expected, FacadeState::kInitialized)) {
        const bool wasShutdown = (expected == FacadeState::kShutdown);
        return core::MakeErr<void>(
            kErrorSceneInvalidParam,
            wasShutdown ? "SceneInit 于关停态拒绝（Shutdown 后一切 API 调用拒绝，详设 §5）"
                        : "SceneInit 重复调用拒绝（AlreadyInitialized 语义，Core 通用段调用序非法通道）");
    }

    // ① 组件注册（经 S-1 提供侧，钩子归 ECS 注册表口径——详设 §4 步骤 1）。
    const core::Result<void> components = RegisterHierarchyComponents();
    if (components.IsErr()) {
        g_facadeState.store(FacadeState::kUninitialized, std::memory_order_release);
        return core::MakeErr<void>(components.error,
                                   "SceneInit 组件注册失败（S-1 失败码透传，装配中止，详设 §5）");
    }

    // ② Asset 资源类型注册（详设 §4 步骤 2；经集成缝 SF-1，真实面随 asset-E 交付）。
    //【主会话直修 2026-12-02】SF-1 迁移：asset/facade.hpp desc 形态（Result<ResourceTypeId>）。
    //    loader = 文本/二进制反序列化钩子（桥接 S-5b，[IO] 执行）；gpuAssembler =
    //    空实现（CPU-only blob 不入 GPU 账本——S-6-ARB-1 经 AS-5 回填可表达，
    //    "空 assembler 且 share==0.0" 双条件数据驱动直通，显式 TODO 跟踪随
    //    A-ARB-2/6 联动回填）；evictor = 释放反序列化块；memoryBudgetShare = 0.0。
    const asset::ResourceTypeDesc levelDesc{"Level", 0.0f, &DecodeSceneBlobHook, nullptr, &EvictSceneBlobHook};
    const core::Result<asset::ResourceTypeId> levelReg = asset::RegisterResourceType(levelDesc);
    if (levelReg.IsErr()) {
        g_facadeState.store(FacadeState::kUninitialized, std::memory_order_release);
        return core::MakeErr<void>(levelReg.error,
                                   "SceneInit 资源类型注册失败：Level（装配中止，详设 §5）");
    }
    const asset::ResourceTypeDesc prefabDesc{"Prefab", 0.0f, &DecodeSceneBlobHook, nullptr, &EvictSceneBlobHook};
    const core::Result<asset::ResourceTypeId> prefabReg = asset::RegisterResourceType(prefabDesc);
    if (prefabReg.IsErr()) {
        g_facadeState.store(FacadeState::kUninitialized, std::memory_order_release);
        return core::MakeErr<void>(prefabReg.error,
                                   "SceneInit 资源类型注册失败：Prefab（装配中止，详设 §5）");
    }

    // ③ 错误码/ABI 模块级登记生效（scene_errors.h Scene 段 + 模块级 ABI 总表登记
    //    归本叶维护——编译期契约承载，无运行时动作；详设 §4 步骤 3）。
    return core::MakeOk();
}

// =============================================================================
// SceneShutdown（[Game]；停产帧编排，THR-R09 段内；O(活跃 Level 数)，详设 §6）
// 编排序（详设 §4）：取消活跃 transition（仅 WaitingAssets 窗口）→ 全部 Level
// 实体 Destroy（命令缓冲 flush）→ 各 Level 引用结算（Asset §2.5）→ 迁移器注册表
// 保留（S-5b，进程级）→ 桥接拆除。
// =============================================================================
void SceneShutdown() noexcept {
    if (g_facadeState.load(std::memory_order_acquire) != FacadeState::kInitialized) {
        // 关停后/未初始化重复调用：拒绝 + 具名错误（void 契约无 Result 通道——
        // 具名错误经日志通道承载，API-R04 不静默）。
        core::Log(core::LogLevel::Error, "scene.facade",
                  "SceneShutdown 于非初始化态调用——拒绝（Shutdown 后一切 API 调用拒绝，详设 §5）");
        return;
    }

    // ① 取消活跃 transition（经 S-4 CancelTransition，仅 WaitingAssets 窗口）。
    //    Committing 态：取消非法（S-4 取消窗口口径）——编排等待而非强杀；停产帧
    //    无每帧轮询驱动者，v1 串行 [Game] 口径下按「完成后终止」收口（不取消、
    //    不强杀；残余提交随 World 关停段销毁——详设 §5 关停两态口径，无残留）。
    const TransitionState transition = GetTransitionState();
    if (transition == TransitionState::WaitingAssets) {
        const core::ErrorCode cancelErr = CancelTransition();
        if (cancelErr != core::kErrorOk) {
            core::Log(core::LogLevel::Error, "scene.facade",
                      "SceneShutdown 取消 transition 失败（code={:#x}）——失败上抛不静默", cancelErr);
        }
    } else if (transition == TransitionState::Committing) {
        core::Log(core::LogLevel::Warn, "scene.facade",
                  "SceneShutdown 遇 Committing 态：按完成后终止收口（取消窗口外，不取消不强杀，详设 §5）");
    }

    if (!ecs::ECS::IsInitialized()) {
        // 装配序防御：ECS 已先行关停——跳过实体销毁编排（App 关停段口径违规告警）。
        core::Log(core::LogLevel::Error, "scene.facade",
                  "SceneShutdown：ECS 未装配——跳过实体销毁编排（App 关停序核查项）");
        g_facadeState.store(FacadeState::kShutdown, std::memory_order_release);
        return;
    }

    // ② 全部 Level 实体 Destroy（命令缓冲 flush，ECS-R04 结构变更唯一合法通道）。
    //    遍历口径 = RootSet 根子树（S-1 层级结构只读访问）；悬垂代际跳过（详设 §5）。
    //    零堆分配：栈递归 + 深度上限 64（同 S-1 压测口径）。
    ecs::World& world = ecs::ECS::GetWorld();
    ecs::CommandBuffer commands = world.Commands();
    const ecs::Span<const ecs::Entity> roots = GetRootEntities();
    for (const ecs::Entity root : roots) {
        DestroySubtree(commands, world, root, 0);
    }
    const core::Result<void> flushed = world.ExecuteCommands();
    if (flushed.IsErr()) {
        core::Log(core::LogLevel::Error, "scene.facade",
                  "SceneShutdown 命令缓冲 flush 失败（code={:#x}）——残留实体由 World 关停段兜底",
                  flushed.error);
    }

    // ③ 各 Level 引用结算（经 Asset §2.5 SubmitRefDeltas；void 契约无失败态，
    //    P1-6 引用守恒校验兜底）。组件级 GUID 引用枚举面归属 S-2 会话簿记（门面
    //    禁直调 S-2，详设 §1.2）——门面级结算批 = 空批直通（缺口 SF-3 登记交付
    //    报告，枚举面随模块级约定补齐后改为真实批次）。
    asset::SubmitRefDeltas(std::span<asset::RefDelta>{});

    // ④ 迁移器注册表保留（S-5b，进程级存续——详设 §4.4，本叶零动作）。
    // ⑤ 桥接拆除：loader 钩子注销面随 Asset 侧交付（SF-1 同源缺口——v1 门面态
    //    门闩承接：关停后一切 API 拒绝）；统计停止（QuerySceneStats 关停态拒绝）。
    g_facadeState.store(FacadeState::kShutdown, std::memory_order_release);
}

// =============================================================================
// QuerySceneStats（[Any]；S-6-ARB-5 方案 A：调用即聚合，无缓存；O(1)~O(遍历口径)）
// 四字段聚合；悬垂聚合代际失效跳过（详设 §5）；关停/未初始化态 → 零值快照 + 具名
// 日志（值返回契约无 Result 通道——API-R04 不静默）。
// =============================================================================
[[nodiscard]] SceneStats QuerySceneStats() noexcept {
    SceneStats stats{};
    if (g_facadeState.load(std::memory_order_acquire) != FacadeState::kInitialized) {
        core::Log(core::LogLevel::Error, "scene.facade",
                  "QuerySceneStats 于非初始化态调用——拒绝（零值快照，详设 §5）");
        return stats;
    }
    if (!ecs::ECS::IsInitialized()) {
        return stats; // ECS 未装配（装配序防御）——零值快照，不触 GetWorld 断言
    }
    ecs::World& world = ecs::ECS::GetWorld();

    // entityCount：聚合自 S-1/ECS 遍历口径（ECS-10 目录统计只读聚合，[Any]）。
    stats.entityCount = world.QueryStats().entityCount;

    // hierarchyDepthMax：聚合自 S-1（RootSet 根子树深度遍历；悬垂代际跳过）。
    const ecs::Span<const ecs::Entity> roots = GetRootEntities();
    for (const ecs::Entity root : roots) {
        const core::u32 depth = SubtreeMaxDepth(world, root, 0);
        if (depth > stats.hierarchyDepthMax) {
            stats.hierarchyDepthMax = depth;
        }
    }

    // activeTransitions：聚合自 S-4（活跃事务 = WaitingAssets/Committing 两态——
    // 单活跃事务互斥口径，TransitionBusy 语义）。
    const TransitionState transition = GetTransitionState();
    if (transition == TransitionState::WaitingAssets || transition == TransitionState::Committing) {
        stats.activeTransitions = 1;
    }

    // lastTransitionCommitMs：S-4 提交耗时打点产物直读（S-6-ARB-2 方案 B——零
    // Profiler 符号；经集成缝 SF-2）。
    stats.lastTransitionCommitMs = GetLastTransitionCommitMs();
    return stats;
}

}  // namespace engine::scene
