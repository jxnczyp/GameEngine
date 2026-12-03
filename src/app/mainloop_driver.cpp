// =============================================================================
// App APP-4 主循环驱动器（mainloop_driver）· 实现（mainloop_driver.cpp）
// 详设路径：docs/app/mainloop_driver_detailed_design.md（v1.1，冻结落卷
//           2026-11-29，sha256 前 16 位 6d2a219e83f1eedd）——本叶唯一真值。
// 契约锚点：详设 §1.2 边界裁剪（不做装配/关停编排——本叶不得直接调用任何模块的
//           Shutdown；不做崩溃路径 P2-2）/ §2 消费面 / §3 所有权（不拥有任何模块
//           对象；禁持有模块 internal 指针/EngineConfig 引用）/ §4.2 每帧序列
//           （v1-frozen）/ §4.3 关停传输机制方案 A（运行态关停请求单元置位——
//           APP4-T2 落定）/ §4.4 AP-ARB-2 全挂起固定序列 / §5 失败表 / §6 预算
//           （App 侧固定开销 ≤0.1ms/帧；稳态零通用堆分配）/ §9 APP4-T1/T2/T3。
// 判例登记（主会话注入，头注固化——DEF-3）：
//   asset/scene 门面 Shutdown = 终态（进程级单次生命周期；app 父详设 §8「1000 次
//   冷启」已裁定按进程语义重释——每 run 一周期）。本叶 RunMainLoop = 单周期执行
//   （主循环帧驱动 → shutdownRequest 观测 → 退出路径），禁止任何重入/多周期假设；
//   入口 ResetSessionState 仅为测试多会话自持（每用例自建自毁口径），不构成
//   多周期语义。
// 关停链衔接：RunMainLoop 返回后 EngineMain（assembler.cpp）走关停四段状态机
//   （kPhaseTable 逆向 + 两处 §4.3 例外）——本叶退出时零资源持有假设（关停编排
//   归 APP-3，本叶仅帧循环面）；watchdog 监督面归 Core 公开头（本叶仅触发侧）。
// 平台窗口票据消费（core/platform §4 口径）：App 装配期创建、本叶经
//   AppRuntimeState.PlatformWindow 票据逐帧泵事件/关闭源（PumpWindowEvents/
//   ShouldClose），零窗口创建权（GetNativeHandle 授权面 = [RAHI] 专属，禁调）。
// 构建档位缺席注记（assembler.cpp「构建档位缺席」先例泛化，非契约变更）：
//   Renderer/Physics/Services3.5（Input/Network/Streaming/Localization/Navigation/
//   Animation/Audio/UI）本构建档位未链接目标（流水线簇面 = math/core/rahi/scene/
//   asset/profiler/app）→ 对应帧步编译期跳过（if constexpr + 编译期常量），帧序
//   列位次不变（簇排产后置位前向兼容）。Editor 另受 GE_WITH_EDITOR（构建系统
//   目标选项，构建期常量非平台宏——DEP-R03 安全）与 editorEnabled/editorActive
//   运行时双门（§4.2：editorEnabled=false 裁剪路径 / 构建裁剪整步不编入）。
//   Scene 仅公共只读查询面（场景事务轮询 = GetTransitionState——S-6-ARB-4 冻结
//   二项成员；Asset 全符号禁调，本 TU 零 Asset include）。
// 口径登记（提请对账批/guardian 核对）：
//   ① watchdog 触发侧具象化（详设 §4.3/§5「watchdog 超时 = Fatal 日志 +
//      fatal 关停请求」的触发侧承载）：帧窗口监督（THR-R08「主循环内禁止无限
//      等待」承接）——产帧窗口时长超过 watchdogTimeouts.shutdownStepSeconds
//      快照预算（消费 AppRuntimeState.watchdogTimeouts——APP-4 消费面字段）→
//      Fatal 级日志（Error 级 + FATAL 前缀承载，assembler.cpp 同款判例：core::Log
//      Fatal 语义 = abort，与 ExitCode 产出序冲突）+ fatal 请求置位（ExitCode=3
//      由 APP-3 映射）。挂起空转帧不监督（无帧窗口）。
//   ② APP4-T3 事件泵排空策略：暂取方案 A（每帧全排空——Core PumpWindowEvents
//      无有界参数位，§9 倾向 B 的有界批量待 Core 面参数位落位 + 压测数据定案；
//      余量结转降级路径随之落位）。
//   ③ 三来源生产者覆盖面：WindowCloseRequested = window 票据 ShouldClose（帧尾
//      泵后票据读面）；EditorRequestExit/PluginRequestExit = CollectExitRequest
//      已就绪，生产者随 Editor 簇/运行态透传通道落位接线（本档位无生产者）。
//   ④ 帧内模块 Tick 失败阈值路径（§5 行 1）：本档位模块步无失败通道（RunSystems/
//      Physics.Step 均 void 契约面）——机制无生产者，随模块簇排产接入（连续超
//      阈值 → fatal 请求，阈值文档化随接入批登记）。
// 缺陷候选（交付报告登记）：
//   ⑤ eventbus 无按名 EventId 访问器：平台生命周期订阅被迫锚定窗口事件注册序 id
//      （platform.cpp EnsureWindowEventsRegistered——首个窗口创建期顺序登记
//      1..4，与 typeTag 常量同序）；上游若于窗口创建前注册其他事件则 id 漂移。
//      提请 Core 增补按名访问器后改为按名订阅。
//   ⑥ AppRuntimeState 缺插件回调槽位（OnUpdate/RequestExit 运行态透传通道）：
//      v1-evolving 只增通道待 APP-3 侧落位，本叶经 detail 接缝承载（见头注）。
//   ⑦ core::Log(LogLevel::Fatal) 语义与「Fatal 日志 + ExitCode 产出」序冲突：
//      assembler.cpp 已登记同款，本叶沿用 Error 级 + FATAL 前缀承载（同一候选归并）。
// =============================================================================

#include "app/mainloop_driver.hpp"

#include "app/app_runtime_state.h"

#include "core/eventbus.hpp"
#include "core/platform.hpp"
#include "core/runtime.hpp"
#include "ecs/ecs.hpp"
#include "profiler/prof_macros_contracts.hpp"
#include "profiler/sampling_thread_lifecycle.hpp"
#include "scene/transition.hpp"

#include <atomic>

namespace engine::app {
namespace {

// ---- 构建档位链接面（编译期常量；非平台宏——DEP-R03 安全，assembler 先例同构）----
#if defined(GE_WITH_EDITOR)
constexpr bool kEditorLinked = true;
#else
constexpr bool kEditorLinked = false;  // 裁剪构建：EditorTick 步整步不编入（§4.2）
#endif

// ---- 自有状态（详设 §3：退出请求幂等标志 + 挂起态布尔 + watchdog 计时态；
// ---- Tag=Temp 常驻 ≤1KB，零堆承载——MEM-R01/R05 稳态零通用堆分配）--------------

// 退出请求幂等标志（帧中到达只入队、帧边界处置——§4.3）。打包原子字承载并发置位
// 互斥（详设 §8 并发用例）：bit0 = requested / bit1~2 = source / bit3 = fatal
// （fatal 支配：watchdog 超时对已置位请求升格 ExitCode 3 语义）。
constexpr core::u32 kExitFlagRequested = 1u << 0;
constexpr core::u32 kExitFlagFatal = 1u << 3;
constexpr core::u32 kExitFlagSourceShift = 1;
constexpr core::u32 kExitFlagSourceMask = 0x3u;  // ShutdownSource 四值域

std::atomic<core::u32> g_exitFlag{0};
bool g_suspended = false;           // 挂起态（[Game] 单线程写——回调经主线程同步派发）
double g_frameStartSeconds = 0.0;   // watchdog 帧窗口计时态（单调秒，steady 口径）
detail::PluginFrameStepFn g_pluginFrameStep = nullptr;  // OnUpdate 运行态回调通道承载

// ---- 会话态复位（入口测试自持；DEF-3 判例见头注——非多周期语义）-----------------
void ResetSessionState() {
    g_exitFlag.store(0, std::memory_order_relaxed);
    g_suspended = false;
    g_frameStartSeconds = 0.0;
}

// ---- 关停请求单元写面（APP3-T1 方案 A：shutdownRequest = APP-4 运行期唯一合法
// ---- 写单元，句柄字段零触碰；const 契约面经 const_cast 限定写——test_assembler.
// ---- cpp 测试替身注入路径同构先例）。release/acquire 时序 = RunMainLoop 返回 →
// ---- EngineMain 续行读（同线程返回序承接——详设 §4.3 单写者单读者口径）。-------
void WriteShutdownRequest(const AppRuntimeState& state, ShutdownSource source,
                          bool fatal) {
    auto& unit = const_cast<AppRuntimeState&>(state).shutdownRequest;
    unit.requested = true;
    unit.source = source;
    unit.fatal = fatal;
}

// ---- 三来源统一收集（§2/§4.3）：任一来源置位后重复请求直接忽略（首个来源生效
// ——无重入副作用）；并发置位互斥由 CAS 承载（[Any] 线程标注依据）。--------------
void CollectExitRequestInternal(ShutdownSource source) {
    core::u32 current = g_exitFlag.load(std::memory_order_relaxed);
    for (;;) {
        if ((current & kExitFlagRequested) != 0) {
            return;  // 幂等：首个来源生效
        }
        const core::u32 next = kExitFlagRequested |
                               (static_cast<core::u32>(source) << kExitFlagSourceShift);
        if (g_exitFlag.compare_exchange_weak(current, next,
                                             std::memory_order_release,
                                             std::memory_order_relaxed)) {
            return;
        }
    }
}

// ---- watchdog 超时触发侧（口径登记①）：fatal 支配置位（已置位请求升格 fatal 位
// ——ExitCode 3 语义优先；执行侧归 APP-3——§4.3 触发点闭环）。---------------------
void TriggerFatalShutdown() {
    g_exitFlag.fetch_or(kExitFlagRequested | kExitFlagFatal,
                        std::memory_order_release);
}

// ---- 帧窗口监督判定（产帧边界；挂起空转帧不监督——口径登记①）。------------------
void CheckFrameWatchdog(const AppRuntimeState& state) {
    const double elapsed = core::NowSeconds() - g_frameStartSeconds;
    if (elapsed > state.watchdogTimeouts.shutdownStepSeconds) {
        // FATAL 前缀承载判例见头注⑦（core::Log Fatal = abort，无 ExitCode 产出）
        core::Log(core::LogLevel::Error, "app.mainloop",
                  "FATAL: 帧窗口监督超时（{:.3}s > 预算 {:.3}s）——fatal 关停请求"
                  "（ExitCode=3 由 APP-3 映射，执行侧归 APP-3）",
                  elapsed, state.watchdogTimeouts.shutdownStepSeconds);
        TriggerFatalShutdown();
    }
}

// ---- 待决退出请求读面（帧边界；幂等标志 + 挂起态检查——§4.2 退出判定）。---------
bool TakePendingExit(ShutdownSource* outSource, bool* outFatal) {
    const core::u32 flag = g_exitFlag.load(std::memory_order_acquire);
    if ((flag & kExitFlagRequested) == 0) {
        return false;
    }
    *outSource = static_cast<ShutdownSource>((flag >> kExitFlagSourceShift) &
                                             kExitFlagSourceMask);
    *outFatal = (flag & kExitFlagFatal) != 0;
    return true;
}

// ---- 平台生命周期事件订阅（AppSuspended/AppResumed 消费侧——§4.4）--------------
// 订阅锚定依据见头注缺陷候选⑤：窗口事件注册序 id 1..4 与 typeTag 常量同序
// （platform.cpp EnsureWindowEventsRegistered——首个窗口创建期登记；RunMainLoop
// 前提 = 窗口已装配，故 id 已就绪）。订阅关系随 Core 总线关停段统一清理（§4.5，
// 本叶无退订义务）。EditorPlayModeChanged 订阅随 Editor 簇排产接线（缺席档位）。
constexpr core::EventId kLifecycleEventIdFocusLost =
    static_cast<core::EventId>(core::kWindowEventFocusLost);
constexpr core::EventId kLifecycleEventIdFocusGained =
    static_cast<core::EventId>(core::kWindowEventFocusGained);

void SubscribePlatformLifecycle() {
    static bool subscribed = false;  // 进程级一次（重复会话回调仅翻转幂等布尔）
    if (subscribed) {
        return;
    }
    subscribed = true;
    // 主线程 Publish = 同步广播立即派发（eventbus §2.3 口径）——泵点同步消费 [Game]
    const core::SubToken lostToken = core::Subscribe(
        kLifecycleEventIdFocusLost,
        [](const core::Event&) { ApplySuspension(true); });   // AppSuspended 消费侧
    const core::SubToken gainedToken = core::Subscribe(
        kLifecycleEventIdFocusGained,
        [](const core::Event&) { ApplySuspension(false); });  // AppResumed 消费侧
    KASSERT(lostToken.IsValid() && gainedToken.IsValid(),
            "平台生命周期订阅失败（eventbus 拒绝面）");
    static_cast<void>(lostToken);
    static_cast<void>(gainedToken);
}

// ---- 构建档位缺席一次性 Info（assembler g_absentLogged 先例同构——日志去重）----
void LogAbsentProfileGroupsOnce() {
    static bool logged = false;
    if (logged) {
        return;
    }
    logged = true;
    core::Log(core::LogLevel::Info, "app.mainloop",
              "构建档位缺席：Input/Network/Streaming/Localization/Navigation/"
              "Animation/Audio/UI/Physics/Renderer 未链接目标——对应帧步跳过"
              "（帧序列位次不变，簇排产后置位）");
}

// ---- 每帧模块步序列（§4.2 v1-frozen 位次；缺席档位编译期跳过、注入槽空跳过）----
// 位次（缺席步以注释锚定，保序文档化——测试序列断言对齐面）：
//   [1] 输入聚合（Input 公共面）——缺席档位跳过
//   [2] Localization Update（LC-6 服务注入面）——注入槽空 = 跳过
//   [3] EditorTick（可见态直调）——GE_WITH_EDITOR 构建门 + editorActive 运行门
//   [4] Network.Update + PollMessages（NW-8 静态边）——缺席档位跳过
//   [5] StreamingSys.Update（ST 请求派发位）——注入槽空 = 跳过
//   [6] RunSystems(PrePhysics)
//   [7] Physics.Step——缺席档位跳过（SystemStage 语义插入位 = PrePhysics 与
//       PostPhysics 之间；接线位随 Physics 簇排产）
//   [8] RunSystems(PostPhysics)
//   [9] RunSystems(PreRender)（渲染提取属 PreRender/S2 内——P2-7/RD-ARB-6 方案 A）
//   [10] OnUpdate（插件，经运行态回调通道；槽空 = 跳过）
//   [11] Animation::Update③（AN-2 收尾段 App 逐帧调用位）——缺席档位跳过
//   [12] Audio::Update（AU-7 三步）——缺席档位跳过
//   [13] 场景事务轮询（Scene 公共只读查询面——S-6-ARB-4 冻结二项成员）
//   [14] 渲染执行（Compile+Execute）——缺席档位跳过
void RunModuleSteps(const AppRuntimeState& state, const core::FrameTime& frameTime) {
    // [3] EditorTick：双门承载位（编辑器簇排产后直调接线；editorEnabled=false =
    //     EditorSetVisible(false) 裁剪路径——同批接线）
    if constexpr (kEditorLinked) {
        if (state.editorActive) {
            // 编辑器簇接线位（EditorTick/EditorSetVisible 直调；本档位整步不编入）
        }
    }
    // [6][7][8][9] RunSystems 三阶段 + Physics.Step 插入位（ECS 就绪旗标消费面）
    if (state.ecsReady) {
        ecs::World& world = ecs::ECS::GetWorld();
        world.RunSystems(ecs::SystemStage::PrePhysics, frameTime);
        // [7] Physics.Step 接线位（缺席档位）
        world.RunSystems(ecs::SystemStage::PostPhysics, frameTime);
        world.RunSystems(ecs::SystemStage::PreRender, frameTime);
    }
    // [10] OnUpdate（运行态回调通道；不 include game_module_abi.h——详设 §4.2）
    if (g_pluginFrameStep != nullptr) {
        g_pluginFrameStep(frameTime);
    }
    // [13] 场景事务轮询（公共只读查询面；Done/Failed 单帧观测窗口语义归 S-4）
    if (state.sceneReady) {
        static_cast<void>(scene::GetTransitionState());
    }
}

}  // namespace

// ---- §2 消费面：事件泵（帧尾）--------------------------------------------------
void PumpPlatformEvents() {
    // Core 平台队列排空 → eventbus 入队（主线程 Publish 同步广播派发——订阅回调于
    // 本调用点内同步消费，含 AppSuspended/AppResumed 生命周期处置）
    core::PumpWindowEvents();
}

// ---- §2 消费面：三来源统一收集（幂等；并发置位互斥）---------------------------
void CollectExitRequest(ShutdownSource source) {
    CollectExitRequestInternal(source);
}

// ---- §2 消费面：AP-ARB-2 全挂起固定序列（无策略分支）---------------------------
void ApplySuspension(bool suspended) {
    if (g_suspended == suspended) {
        return;  // 幂等（重复 focus 事件无副作用）
    }
    g_suspended = suspended;
    if (suspended) {
        // 固定转发序列（§4.4；缺席步以注释锚定——位次不变）：
        // ① Renderer 停产帧 + RAHI 重建路径（经 Renderer 公共接口）——缺席档位
        // ② Physics 暂停步进——缺席档位
        // ③ Job 系统低功耗——Core jobs 公开低功耗入口随排产接线（缺口登记报告）
        // ④ 帧循环空转（仅事件泵 + 退出判定）——主循环帧面承接
        core::Log(core::LogLevel::Info, "app.mainloop",
                  "AppSuspended：全挂起固定序列生效（帧循环空转，仅事件泵+退出判定）");
    } else {
        // 固定逆序列恢复（③→②→①位次；缺席档位仅有布尔复位）
        core::Log(core::LogLevel::Info, "app.mainloop", "AppResumed：固定逆序列恢复");
    }
}

// ---- OnUpdate 运行态回调通道接缝定义（具象化注记见头注）------------------------
namespace detail {

void BindPluginFrameStep(PluginFrameStepFn fn) noexcept {
    g_pluginFrameStep = fn;  // [Game] 装配期/会话进入前单线程窗口；幂等覆盖
}

}  // namespace detail

// ---- §2 唯一对外入口（声明归 app_runtime_state.h——APP4-T1 方案 A）--------------
// [Game] APP-3 阶段 5 调用，阻塞至退出条件达成后返回；返回后 APP-3 经
// shutdownRequest 单元读取退出来源 → 逆序关停（APP-3 §4.2 闭环）。单周期执行
// （DEF-3 判例见头注）；输入契约 = AppRuntimeState 已由 APP-3 填充冻结（句柄集合
// 只读；本叶仅写 shutdownRequest 单元——APP3-T1 方案 A）。
void RunMainLoop(const AppRuntimeState& state) {
    // 就绪前提由装配序保证（§4.1 无自设初始化；DEBUG 快速失败拦截装配违约）
    KASSERT(state.coreReady, "RunMainLoop 前提：Core 未就绪（装配序违约）");
    KASSERT(state.window.IsValid(), "RunMainLoop 前提：平台窗口票据无效");

    ResetSessionState();
    SubscribePlatformLifecycle();
    LogAbsentProfileGroupsOnce();

    // 主循环（单周期；帧内全部 [Game]——详设 §8 单线程主循环断言口径）
    for (;;) {
        if (!g_suspended) {
            // 产帧窗口（watchdog 计时起点——口径登记①）
            g_frameStartSeconds = core::NowSeconds();
            const core::FrameTime frameTime = core::Core::BeginFrame();
            if (state.profilerReady) {
                // Profiler.BeginFrameSample（帧界通知，[Game] 微秒级——无 Profiler
                // 构建经 PROF_GUARDED 空展开零开销）
                PROF_GUARDED(profiler::BeginFrameSample(
                    static_cast<core::u32>(frameTime.frameIndex)));
            }
            RunModuleSteps(state, frameTime);
            if (state.profilerReady) {
                // Profiler.EndFrameSample（Core EndFrame 之前——PF-E §4.2 序）
                PROF_GUARDED(profiler::EndFrameSample());
            }
            core::Core::EndFrame();
        }
        // 挂起空转帧：仅事件泵 + 退出判定（AP-ARB-2 ④；不产帧——Renderer 停产帧）

        // 帧尾事件泵（§4.2：EndFrame → 平台事件泵；方案 A 全排空——口径登记②）
        PumpPlatformEvents();

        // 关闭源票据消费（帧尾泵后窗口票据读面——core/platform §4 口径）。挂起中
        // 到达亦只入队标志，恢复后于帧边界处置（§5 挂起行——不跨挂起边界执行关停）
        if (state.window.ShouldClose()) {
            CollectExitRequestInternal(ShutdownSource::WindowCloseRequested);
        }

        // watchdog 帧窗口监督判定（仅产帧边界；挂起空转帧不监督——口径登记①）
        if (!g_suspended) {
            CheckFrameWatchdog(state);
        }

        // 退出判定（幂等标志 + 挂起态检查）：达成则写 shutdownRequest 并返回
        // （交 APP-3 执行逆序关停；本叶退出即终结——§4.5 零资源持有假设）
        if (!g_suspended) {
            ShutdownSource source = ShutdownSource::Normal;
            bool fatal = false;
            if (TakePendingExit(&source, &fatal)) {
                WriteShutdownRequest(state, source, fatal);
                return;
            }
        }
        // 挂起态：待决请求只保持入队态，恢复后于帧边界处置（§5 挂起行时序确定性）
    }
}

}  // namespace engine::app
