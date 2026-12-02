// =============================================================================
// Scene S-4 场景切换事务（transition）· 实现（transition.cpp）
// 契约锚点与依赖边界见 include/scene/transition.hpp 头注（唯一真值 = 本叶冻结
// 详设 docs/scene/transition_detailed_design.md，实现逐条对齐 §3/§4/§5/§6）。
// 关键落位：状态机零堆分配（固定槽位静态存储）；单写者 [Game] 状态迁移 +
// [Any] 原子读（release/acquire，无撕裂）；事件载荷缓冲 = 上下文固定槽位成员
//（静态地址稳定——事件总线 payload 至帧末有效契约的无堆承载）；提交打点 =
// PROF_ZONE 产生侧（lastTransitionCommitMs 数据来源侧，S-6-ARB-2 方案 B）。
// =============================================================================
#include "scene/transition.hpp"

#include "profiler/prof_macros_contracts.hpp" // PROF_ZONE 提交耗时打点（产生侧，详设 §1.3/§4）
#include "scene/instantiate.hpp"              // S-2 执行面（InstantiateLevel/DestroyLevel v1-frozen）+ LevelHandle
#include "scene/scene_errors.h"               // kErrorSceneNotReady（Scene 段唯一定义点）

#include <atomic>
#include <span>
#include <utility>

namespace engine::scene {

namespace {

// =============================================================================
// 活跃 transition 上下文（≤1 个，固定槽位预分配，唯一归属本叶——详设 §3）
// 零堆分配（MEM-R05/X11 稳态路径）：全部成员为静态存储期固定槽位，无容器、
// 无跨帧裸指针缓存（仅 Guid/Handle 句柄——详设 §3 指针约束行；旧实体集登记为
// 句柄集合语义，悬垂由代际保证）。
// Tag=Scene 唯一归属（S-ARB-5 已决议方案 A，2026-11-28）：稳态零堆分配故无
// 运行时记账点；上下文生命周期 = 事务生命周期（Done/Failed/取消后回归 Idle
// 并复位上下文）。
// =============================================================================
inline constexpr core::u32 kSpawnPointCapacity = 64; // 出生点标记名固定缓冲容量（含 NUL）

struct TransitionContext {
    // 状态字：单写者 [Game]（StartTransition/CancelTransition/UpdateTransition），
    // [Any] 原子读（GetTransitionState）——§8 并发用例：状态读取原子性/无撕裂。
    std::atomic<core::u8> state{static_cast<core::u8>(TransitionState::Idle)};
    LevelHandle activeLevel{};  // 当前活跃 Level（跨事务存续：提交成功后交接，供下一事务销旧）
    asset::Guid targetGuid{};   // 新关卡 Guid（事件载荷缓冲——静态地址稳定）
    LevelHandle targetHandle{}; // 新关卡句柄（S-2 DestroyLevel/InstantiateLevel 可寻址语义）
    TransitionDoneEvent doneEvent{};   // TransitionDone 载荷缓冲（发布者至帧末有效）
    TransitionFailedEvent failEvent{}; // TransitionFailed 载荷缓冲
    char spawnPoint[kSpawnPointCapacity] = {}; // 出生点标记名（Start 时拷贝——调用方
                                               // string_view 禁跨帧缓存，API-R06）
    core::u32 spawnPointLen = 0;       // 0 = 未提供（空视图同口径）
    core::u32 consecutiveFailures = 0; // 连续失败计数（Fatal 决策通道观测面，成功清零）
};

// [Game] 上下文访问（单例固定槽位；静态存储期，零堆分配）。
TransitionContext& Ctx() noexcept {
    static TransitionContext ctx;
    return ctx;
}

// [Game] 状态迁移（单写者；release 语义保证迁移前的载荷缓冲写入对 [Any] 读可见）。
void SetState(TransitionState s) noexcept {
    Ctx().state.store(static_cast<core::u8>(s), std::memory_order_release);
}

// [Game] 事务域复位（详设 §3：Done/Failed/取消后回归 Idle 并复位上下文）。
// 不复位项：activeLevel（活跃 Level 交接跨事务存续）、consecutiveFailures
//（连续失败观测面——仅提交成功清零）。
void ResetTransactionContext() noexcept {
    TransitionContext& ctx = Ctx();
    ctx.targetGuid = asset::Guid::Null();
    ctx.targetHandle = LevelHandle::Null();
    ctx.spawnPoint[0] = '\0';
    ctx.spawnPointLen = 0;
}

// [Game] TransitionDone 事件发布（Core 事件总线；载荷缓冲 = 上下文固定槽位成员，
// 静态地址稳定——payload 至帧末有效契约的无堆承载；[Game] 主线程 Publish =
// 同步广播立即派发，订阅方消费完成后才返回）。
void PublishTransitionDone() {
    TransitionContext& ctx = Ctx();
    core::Publish(core::Event{
        TransitionDoneEventId(), 0,
        std::span<const core::u8>{reinterpret_cast<const core::u8*>(&ctx.doneEvent),
                                  sizeof(TransitionDoneEvent)}});
}

// [Game] TransitionFailed 事件发布（载荷缓冲与发布口径同上）。
void PublishTransitionFailed() {
    TransitionContext& ctx = Ctx();
    core::Publish(core::Event{
        TransitionFailedEventId(), 0,
        std::span<const core::u8>{reinterpret_cast<const core::u8*>(&ctx.failEvent),
                                  sizeof(TransitionFailedEvent)}});
}

// [Game] 事务失败收口（详设 §4 失败分流/§5 失败表）：Failed 态 + TransitionFailed
// 事件；保持旧场景（事务不提交）。
void FailTransition(core::ErrorCode reason) {
    TransitionContext& ctx = Ctx();
    ctx.failEvent.reason = reason;
    ++ctx.consecutiveFailures;
    // API-R04 错误不静默；连续失败计数即 Fatal 决策通道观测面（决策归上层 App——
    // 本叶不中止进程，详设 §5「下一帧可重试，连续失败 → Fatal 决策通道」联动口径）。
    core::Log(core::LogLevel::Error, "scene.transition",
              "场景切换事务失败（reason={:#x}，连续失败 {} 次；保持旧场景，事务不提交）",
              reason, ctx.consecutiveFailures);
    SetState(TransitionState::Failed);
    PublishTransitionFailed();
}

// [Game] [同步点 S1] 提交（详设 §4）：单 CommandBuffer（销旧 + 建新）→ 单 flush
// 原子提交（ECS §4.3 事务级回滚载体——最终回滚选型随 E-ARB-2 裁决，非本叶发起）。
// 单帧尖峰路径（小关卡 <2ms / 大关卡 <5ms 豁免口径，详设 §6）；PROF_ZONE 打点 =
// lastTransitionCommitMs 数据来源侧（产生侧，S-6-ARB-2 方案 B）。
void CommitTransition() {
    PROF_ZONE(SceneTransitionCommit);
    TransitionContext& ctx = Ctx();
    SetState(TransitionState::Committing); // 状态迁移全部同步点内完成（详设 §3）

    ecs::World& world = ecs::ECS::GetWorld();
    ecs::CommandBuffer commands = world.Commands(); // 单 CommandBuffer——销旧+建新同一 flush

    // 销旧：旧实体集登记引用 → S-2 DestroyLevel 可寻址语义（S-2-ARB-3 会话级登记）；
    // 返回销毁实体数（引用结算经 Asset §2.5 SubmitRefDeltas 批量提交——P1-6 协作
    // 契约，与销毁命令同一事务语境）。首次切换/无活跃 Level（句柄无效）→ 跳过
    //（S-2 未登记会话零处置口径，§8 边界用例）。
    if (ctx.activeLevel.IsValid()) {
        (void)DestroyLevel(ctx.activeLevel, commands);
    }

    // 建新：S-2 InstantiateLevel（IR→实体构建核心经 S-5b 共享分发器——含
    // Renderer/Physics 注册组件 Payload，一律经 serializer 钩子通用路径，X08 合规）。
    const core::Result<core::u32> instantiated = InstantiateLevel(ctx.targetHandle, commands);
    if (instantiated.IsErr()) {
        // 构建中途失败：整体不 flush（S-2-ARB-1 倾向 A——同一 flush 原子事务，失败
        // 即整体不提交；已入队命令随事务域复位丢弃，World 保持旧场景一致态）。
        FailTransition(instantiated.error);
        return;
    }

    // 单 flush 执行（原子提交）；OOM → ECS §4.3 事务级回滚（undo 逆序回滚，World
    // 保持 flush 前一致态——ECS-7 §4.3；禁自建快照机制，详设 §1.2）。
    const core::Result<void> executed = commands.Execute(world);
    if (executed.IsErr()) {
        FailTransition(executed.error);
        return;
    }

    // 提交成功：活跃 Level 交接（下一事务销旧可寻址）+ 连续失败清零（重试成功路径）。
    ctx.activeLevel = ctx.targetHandle;
    ctx.consecutiveFailures = 0;

    // spawnPoint 降级口径（S-4-ARB-5 倾向 A：默认出生 + Warn，不阻断事务）——
    // 出生点标记格式 = S-5b schema 内表示、消费契约 = Game 侧（详设 §9 跨叶联动）；
    // 本叶特化禁令禁直调 S-1/S-5b 检索标记，降级点 = Game 消费侧经场景查询接口。
    if (ctx.spawnPointLen > 0) {
        core::Log(core::LogLevel::Warn, "scene.transition",
                  "spawnPoint='{}' 标记解析归 Game 消费侧，事务按 Level 默认出生降级"
                  "（S-4-ARB-5 倾向 A）",
                  std::string_view{ctx.spawnPoint, ctx.spawnPointLen});
    }

    // 提交后链路：Physics 监听结构同步点创建体、Renderer 下一帧提取自动纳入
    //（消费侧自然接管，本叶不通知下游模块——详设 §4）。
    ctx.doneEvent.newLevel = ctx.targetGuid;
    SetState(TransitionState::Done);
    PublishTransitionDone(); // Done 事件（新 Level GUID 载荷）
}

} // namespace

// =============================================================================
// §2 对外公开 API 实现（签名 v1-frozen，逐字对齐详设 §2）
// =============================================================================

// [Game] 事件 id 惰性注册（详设 §4：本叶无独立初始化；唯一注册点 = 本叶——消费侧
// 经本访问器取 id 订阅，禁自行 RegisterEvent 同名防重名 DEBUG 断言）。运行期注册
// DEBUG 告警为 eventbus 既有口径，预期内。
core::EventId TransitionDoneEventId() {
    static core::EventId id = core::kInvalidEventId;
    if (id == core::kInvalidEventId) {
        id = core::RegisterEvent(kTransitionDoneEventName);
    }
    return id;
}

core::EventId TransitionFailedEventId() {
    static core::EventId id = core::kInvalidEventId;
    if (id == core::kInvalidEventId) {
        id = core::RegisterEvent(kTransitionFailedEventName);
    }
    return id;
}

// [Game] 异步编排启动（详设 §4 启动时序）：活跃校验（Busy 即返）→ 上下文复位
// 装载 → WaitingAssets。立即返回，不阻塞等待。
core::ErrorCode StartTransition(SceneTransitionDesc desc) {
    TransitionContext& ctx = Ctx();

    // 空目标 Guid → 参数非法（错误不静默，API-R04）。
    if (desc.outLevel.hi == 0 && desc.outLevel.lo == 0) {
        return kErrorSceneTransitionInvalidParam;
    }

    // 活跃校验：已有活跃事务 → TransitionBusy（唯一合法响应，不排队——详设 §2/§5）。
    const core::u8 current = ctx.state.load(std::memory_order_acquire);
    if (current == static_cast<core::u8>(TransitionState::WaitingAssets) ||
        current == static_cast<core::u8>(TransitionState::Committing)) {
        return kErrorSceneTransitionBusy;
    }

    // 复位上下文（Idle 常态；Done/Failed 单帧观测窗口内再启动亦复位——详设 §3
    // 生命周期；activeLevel/consecutiveFailures 跨事务项不复位）。
    ResetTransactionContext();

    // Guid → LevelHandle：Asset 冻结契约 Load<T>（重复加载 = 返回同一句柄；
    // Warmup 预热建议先行口径——调用方未预热时由此补启加载，异步等待承接）。
    ctx.targetHandle = asset::Load<LevelResource>(desc.outLevel, asset::LoadFlags{}); // #M13 续二消歧仲裁：LoadFlags = decoders.hpp struct 位面承载（None = 零值构造）
    if (!ctx.targetHandle.IsValid()) {
        return kErrorSceneTransitionLevelNotFound; // Guid 未登记（Asset 段复用声明）
    }
    ctx.targetGuid = desc.outLevel;

    // spawnPoint 拷贝（调用方 string_view 禁跨帧缓存——API-R06；固定缓冲零堆分配；
    // 超出固定槽位容量 = 显式失败，不静默截断）。
    if (!desc.spawnPoint.empty()) {
        if (desc.spawnPoint.size() >= kSpawnPointCapacity) {
            return kErrorSceneTransitionInvalidParam;
        }
        for (core::u32 i = 0; i < desc.spawnPoint.size(); ++i) {
            ctx.spawnPoint[i] = desc.spawnPoint[i];
        }
        ctx.spawnPoint[desc.spawnPoint.size()] = '\0';
        ctx.spawnPointLen = static_cast<core::u32>(desc.spawnPoint.size());
    }

    // 上下文装载完成 → WaitingAssets（每帧轮询驱动，不阻塞）。
    SetState(TransitionState::WaitingAssets);
    return core::kErrorOk;
}

// [Any] 只读状态查询：原子读无撕裂（§8 并发用例口径；acquire 与 [Game] release
// 迁移配对——载荷缓冲可见性同时成立）。
TransitionState GetTransitionState() noexcept {
    return static_cast<TransitionState>(Ctx().state.load(std::memory_order_acquire));
}

// [Game] 取消（详设 §5 失败表）：仅 WaitingAssets 态可取消（Committing 态取消
// 非法——特化禁令；Idle/Done/Failed 无事务可取消）→ 否则 InvalidParam 错误返回。
core::ErrorCode CancelTransition() {
    TransitionContext& ctx = Ctx();
    const core::u8 current = ctx.state.load(std::memory_order_acquire);
    if (current != static_cast<core::u8>(TransitionState::WaitingAssets)) {
        return kErrorSceneTransitionInvalidParam;
    }
    // 取消：事务域复位 → Idle，无事件静默回归（S-4-ARB-4 倾向 A——取消为编辑器/
    // 编排侧主动行为，观测经 GetTransitionState 轮询即可，不扩事件面）；无残留
    //（目标句柄为弱票据，无登记副作用；activeLevel 保持旧场景）。
    ResetTransactionContext();
    SetState(TransitionState::Idle);
    return core::kErrorOk;
}

// [Game] 每帧轮询入口（详设 §4「每帧更新」；S-6 编排驱动）。
void UpdateTransition() {
    TransitionContext& ctx = Ctx();
    const core::u8 current = ctx.state.load(std::memory_order_acquire);

    // 无 transition 零开销路径（<1µs/帧：1 原子读 + 1 分支，零堆分配零系统调用）。
    if (current == static_cast<core::u8>(TransitionState::Idle)) {
        return;
    }

    switch (static_cast<TransitionState>(current)) {
    case TransitionState::WaitingAssets: {
        // 轮询 Level LoadState（不阻塞等待——Asset GetLoadState [Any] O(1) 原子
        // 读面，调用方轮询重试驱动）。
        const asset::LoadState load = asset::GetLoadState(ctx.targetHandle);
        if (load == asset::LoadState::Ready) {
            CommitTransition(); // [同步点 S1] Committing：单 flush 原子提交 → Done
        } else if (load == asset::LoadState::Failed) {
            // 加载失败 → 保持旧场景（事务不提交——此时尚未入队任何命令）→
            // TransitionFailed。reason = NotReady（Scene 段既有冻结编号；失败原因
            // 细化随 GetFailure——asset-E facade 演进面——登记后随事件签名
            // v1-evolving 升档，本头唯一定义点）。
            FailTransition(kErrorSceneNotReady);
        }
        // Loading/Unloaded/Evicting → 继续等待（下一帧轮询，不阻塞）。
        break;
    }
    case TransitionState::Done:
    case TransitionState::Failed:
        // 事务生命周期收口：单帧观测窗口结束 → 回归 Idle 并复位上下文（详设 §3；
        // Failed 后下一帧可重试——StartTransition 于 Done/Failed 窗口合法）。
        ResetTransactionContext();
        SetState(TransitionState::Idle);
        break;
    case TransitionState::Committing:
        // Committing 单帧内完成（详设 §4/§6）——跨帧残留 = 内部不变量违背。
        KASSERT(false, "Committing 状态跨帧残留（提交须单帧同步点内完成，详设 §4）");
        break;
    case TransitionState::Idle:
        break; // 不可达（入口已短路）
    }
}

} // namespace engine::scene
