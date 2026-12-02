// =============================================================================
// App APP-3 装配器（assembler）· 实现（assembler.cpp）
// 详设路径：docs/app/assembler_detailed_design.md（v1.1，冻结落卷 2026-11-29）；
//           父详设 docs/app_module_detailed_design.md v1.1（§2 装配流程阶段 0~5 +
//           关停序 / §4 退出链 / §5 失败路径表全部行）。
// 契约锚点：详设 §1.1（v1-frozen 装配顺序 + 严格逆序关停 + ExitCode ∈ {0,1,3}）/
//           §2（内部面）/ §3（所有权）/ §4.1~§4.5（装配序/关停传输/关停逆序/
//           阶段 P/四段状态机与进程级终止兜底）/ §5（失败路径表）/ §6（性能）/
//           renderer/lifecycle §4.5（跨模块 GPU 关停统一时序权威节）。
// 装配序/关停逆序共享同一份阶段依赖矩阵（APP3-T2 方案 A：编译期常量表单一真源，
// R-AP-1 教训——杜绝双维护与顺序漂移）：kPhaseTable 正向迭代 = 装配序；逆向迭代
// + 两处冻结设计显式例外 = 关停序（详设 §4.3 逐字）：
//   ① 插件 OnShutdown 前置位（先于 Editor 段——游戏代码先归还引擎资源引用）；
//   ② 阶段 P 插入位 = Renderer 行 preSegment 承载 Asset.PreShutdownQuiesce
//      （renderer/lifecycle §4.5 权威步 1~4：拒收态→收口在途→Unload 编排→自有
//      GPU 资产退役，设备有效窗口内执行；Renderer 确认停产帧归 Renderer 段）。
// 启动断言校验阶段依赖矩阵完整性（每阶段依赖的上游阶段号 < 自身——父详设 §6）。
// 构建档位缺席注记（internal 编排裁定，§4.1.2 Editor 裁剪先例泛化，非契约变更）：
//   Renderer/Physics/Services3.5（Audio/Network/Input/Streaming/Localization/
//   Navigation/Animation/UI）本构建档位未链接目标（流水线簇面 = math/core/rahi/
//   scene/asset/profiler/app），行 present = false 编译期常量 → 步骤跳过 + 一次性
//   Info 日志；阶段序与关停序位次不变（簇排产后置位 present = true 前向兼容）。
//   Editor 行另受 GE_WITH_EDITOR（构建系统目标选项，构建期常量非平台宏——§4.1.2）
//   与 editorEnabled 运行时双门。
// 教训面内化（主会话注入，头注登记）：
//   - LP-S12（Start 前可达路径禁直用生命周期注入指针）：AssetConfig.rhiDevice 恒
//     nullptr（本档位无 Renderer/RAHI 设备面）——零注入指针消费点；
//   - 静态析构序：插件实例 = 工厂进程静态期承载，App 不 delete（game_module_abi.h
//     头注）；本 TU 无静态析构排空面；
//   - 终态去重 = 状态字 + 发布账双读：不适用（本叶无事件发布面——事件发布权归
//     各叶已登记口径：AssetLoaded/AssetReloaded 归 AS-5 装配面、AssetReloaded
//     唯一发布点归 AS-8）。
// 错误码：App 段 0x000A 预留（首版无自有错误码）；内部 Result 复用 Core 通用段
//   0x0001（P2-8）——NotFound = 0x0001'0005（core/platform 先例字面量，无具名宿主）。
// =============================================================================

#include "app/assembler.hpp"

#include "app/app_runtime_state.h"
#include "app/config_source.hpp"
#include "app/engine_config.h"
#include "app/game_module_abi.h"

#include "asset/facade.hpp"
#include "core/base_types.hpp"
#include "core/platform.hpp"
#include "core/runtime.hpp"
#include "ecs/ecs.hpp"
#include "profiler/prof_macros_contracts.hpp"
#include "profiler/sampling_thread_lifecycle.hpp"
#include "scene/facade.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace engine::app {
namespace {

// ---- §4.5 有界等待预算与步代号（THR-R08：共享单调时钟截止时间）------------------
// 步预算承载 = g_assembly.shutdownStepSeconds（EngineConfig.watchdogTimeouts.
// shutdownStepSeconds 装配期转译；缺省 5s——详设 §4.5/THR-R08 口径）。
constexpr core::u32 kStepCodeBase = 0xA300'0000;  // 关停步代号基（单调递增，§4.5）

// Core 通用段 NotFound：复用 config_source.hpp 具名镜像 kErrorAppNotFound（单一真值
// ——asset_errors.h 前缀名承载先例同构；值域 = 0x0001'0005 Core 通用段）

// ---- 静态注册表（进程级唯一；静态初始化期单线程窗口写定后只读冻结）--------------
GameModuleFactory g_registry[kMaxGameModules] = {};
core::u32 g_registryCount = 0;

// ---- 内部会话（进程级唯一引擎假设——详设 §1.2；装配失败回滚依据承载：Err 载体
// Result 值域为 T{} 不携带部分态，部分装配旗标经 g_assembly.phaseAssembled 承接）--
AssemblyContext g_assembly{};
std::vector<std::string_view> g_assetRootViews;  // AssetConfig.watchRoots 借用视图
// （指向 EngineConfig.assetRoots 冻结串——APP-1 侧持有生命周期覆盖 EngineMain 全程）

// ---- 关停步函数签名（void 模块面统一包装为 ErrorCode——失败通道统一承接）--------
using InitStepFn = core::Result<void> (*)(const EngineConfig& config);
using ShutdownStepFn = core::ErrorCode (*)() noexcept;

struct PhaseRow {
    std::string_view name;     // 模块段名（日志/缺席 Info 用）
    bool present;              // 构建档位链接面（编译期常量；false = 未链接目标）
    InitStepFn init;           // 可空（无装配动作行：GamePlugins 关停前置位特排/
                               //  Finalize 特排）
    ShutdownStepFn shutdown;   // 可空（无关停动作行）
    ShutdownStepFn preSegment; // 阶段 P 插入位（Renderer 行 → Asset.PreShutdownQuiesce）
    core::u8 dependsOn;        // 上游阶段号（启动断言：< 自身行号；0 = 无上游）
};

// ---- 装配/关停步实现（kPhaseTable 函数指针引用——先定义后建表）-------------------

// 阶段 0 Core：分配器/Job/事件总线/日志 + 平台壳窗口装配（core/platform §4 App
// 装配期）。失败无降级段（详设 §5 行 1）。
core::Result<void> InitCore(const EngineConfig& config) {
    // APP-2 EngineConfig → Core EngineConfig 转译（仅消费冻结副本，禁改任何字段
    // ——详设 §7；allocProfile 无 App 字段 → Core 默认值承载）
    core::EngineConfig coreConfig{};
    coreConfig.workerCount = config.workerCount;
    coreConfig.arenaSizes = config.arenaSizes;
    coreConfig.logLevel = config.logLevel;
    coreConfig.ioThreadQuota = config.ioThreadQuota;
    if (auto coreInit = core::Core::Init(coreConfig); coreInit.IsErr()) {
        return coreInit;  // 阶段 0 唯一无降级段（基础设施不可用，详设 §5 行 1）
    }
    // 平台壳窗口装配（core/platform §4 App 装配期；Renderer 缺席档位下仍为 APP-4
    // 事件泵/关闭请求源承载；失败 → Result 上报——core/platform §5）。
    // windowDesc 叶内具象化 WindowConfig → 平台 WindowDesc 装配期转换（config_source
    // 头注口径；title string_view 借用窗口 = 本次调用窗口内消费）
    core::WindowDesc platformWindowDesc{};
    platformWindowDesc.width = config.windowDesc.width;
    platformWindowDesc.height = config.windowDesc.height;
    platformWindowDesc.title = config.windowDesc.title;
    auto window = core::CreatePlatformWindow(platformWindowDesc);
    if (window.IsErr()) {
        core::Core::Shutdown();  // 步内逆序回滚（Core 已启动段全量回滚口径）
        return core::Result<void>{window.error};
    }
    const core::ErrorCode windowUnwrapped = window.TryUnwrap(g_assembly.window);
    KASSERT(windowUnwrapped == core::kErrorOk, "窗口票据回读失败");
    g_assembly.windowReady = true;
    return core::MakeOk();
}

core::ErrorCode ShutdownCore() noexcept {
    core::Core::Shutdown();  // 幂等；jobs 第二段 join 失败内部直走 ProcessTerminate(3)
    if (g_assembly.windowReady) {
        g_assembly.windowReady = false;
        return core::DestroyPlatformWindow(g_assembly.window);  // 平台壳退出（§4.3 末段）
    }
    return core::kErrorOk;
}

// 阶段 0.5 Profiler：PROF_GUARDED 守卫面（裁剪构建 = 替身 Ok——PF-ARB-3 方案 1A）；
// 装配位 = PF-ARB-4（Core 之后、各业务模块 Init 之前）。默认配置（budgets 空表 =
// 关断预警比对降级容忍——PF-E §5）；出厂关断态（enabledOnStart=false——零开销口径）。
core::Result<void> InitProfiler(const EngineConfig&) {
    const profiler::ProfilerConfig profilerConfig{};
    return PROF_GUARDED_EXPR(profiler::Init(profilerConfig), core::Result<void>{});
}

core::ErrorCode ShutdownProfiler() noexcept {
    PROF_GUARDED(profiler::Shutdown());  // THR-R09 Profiler 段（含采样线程有界 join）
    return core::kErrorOk;
}

// 阶段 1 Math = 编译期就绪无动作（详设 §4.1，零独立步）→ ECS::Init（默认
// EcsConfig；双 Init 拒绝）。
core::Result<void> InitEcs(const EngineConfig&) {
    return ecs::ECS::Init();
}

core::ErrorCode ShutdownEcs() noexcept {
    ecs::ECS::Shutdown();  // 拒新系统执行 → 清空命令缓冲 → chunk 释放 + Tag=ECS 归零校验
    return core::kErrorOk;
}

// 阶段 2 游戏插件注册（仅声明登记；引擎模块组件注册不在此处——发生在各模块 Init
// 内部阶段 3，P1-1）。
core::Result<void> RegisterGamePlugins(const EngineConfig&) {
    const auto factories = detail::RegisteredModuleFactories();
    if (factories.empty()) {
        // 游戏插件缺失（静态注册表空项）：开发期装配中止（详设 §5 行 4；发布期
        // 退出 + 错误屏归 APP-1 平台面——v1 档位 = 开发口径，交付报告登记）
        core::Log(core::LogLevel::Error, "app.assembler",
                  "静态注册表空项：游戏插件缺失（开发期装配中止，详设 §5 行 4）");
        return core::Result<void>{kErrorAppNotFound};
    }
    for (const GameModuleFactory factory : factories) {
        KASSERT(g_assembly.pluginCount < kMaxGameModules,
                "静态注册表溢出（容量 {}）", kMaxGameModules);
        IGameModule* plugin = factory();
        KASSERT(plugin != nullptr, "插件工厂返回空实例");
        if (auto components = plugin->RegisterComponents(); components.IsErr()) {
            // IGameModule 回调失败：阶段 2 即中止（详设 §5 行 5）
            core::Log(core::LogLevel::Error, "app.assembler",
                      "RegisterComponents 失败（code={:#x}）——阶段 2 中止",
                      components.error);
            return components;
        }
        if (auto systems = plugin->RegisterSystems(); systems.IsErr()) {
            // 读写集校验失败同路（R-AP-3：系统读写集引用引擎组件 ID，组件阶段 3
            // 才注册——声明层校验归 RegisterSystem 注册链，
            // kErrorEcsWriterSetIncomplete）
            core::Log(core::LogLevel::Error, "app.assembler",
                      "RegisterSystems 失败（code={:#x}）——阶段 2 中止", systems.error);
            return systems;
        }
        g_assembly.plugins[g_assembly.pluginCount++] = plugin;
    }
    g_assembly.pluginRegistered = true;
    return core::MakeOk();
}

// 阶段 3 Asset：先于 Renderer 就绪（P1-3 材质变体表与上传路径前提）。
// 内置类型预算表（06 §2 显存份额归一化——DEF-1 返修，tw-app-assembler 单）：
// 06 §2 表 Asset 管辖份额 = 纹理驻留 45% + 网格几何 20% + 其他（材质/动画）15%
// （渲染目标 20% 归 Renderer 面不计），以管辖合计 80% 归一化：
//   ktex = 0.5625（45/80）· kmesh = 0.25（20/80）· kmat = kanim = 0.09375
//   （15/80 内置四类型均分"其他"段——Anim 物理网格 CPU 副本随簇排产重分派）。
// 全值为精确二进制小数（9/16、1/4、3/32），注册序累加恒等于 1.0（零浮点残差）；
// ValidateBudgetTotal 合计=1.0±1e-4 终验通过。Scene S-6（Level/Prefab）登记分量
// = 0.0（T-1 表达位），不影响合计。
constexpr asset::AssetTypeBudget kAssetTypeBudgets[4] = {
    {"ktex", 0.5625f}, {"kmesh", 0.25f}, {"kmat", 0.09375f}, {"kanim", 0.09375f},
};

core::Result<void> InitAsset(const EngineConfig& config) {
    asset::AssetConfig assetConfig{};
    assetConfig.ioThreadQuota = config.ioThreadQuota;     // C-ARB-6 配额转译位
    assetConfig.scanMode = asset::RegistryScanMode::Dev;  // v1 开发档位（Shipping 随
    // 构建档位演进，交付报告登记）
    assetConfig.typeBudgets = kAssetTypeBudgets;  // 06 §2 表 App 供入义务（DEF-1）
    if (!config.assetRoots.empty()) {
        // EngineConfig.assetRoots（自持有 vector<string>，APP-1 侧冻结持有，生命周期
        // 覆盖 EngineMain 全程）→ AssetConfig 面：manifestRoot = 首根（Init 期 GUID
        // 扫描消费）；watchRoots 视图 = 根集借用（string_view 指向冻结串，装配期
        // 一次性构建于会话静态承载——EnableHotReload 缺省根，v1 仅存储）
        g_assetRootViews.clear();
        g_assetRootViews.reserve(config.assetRoots.size());
        for (const std::string& root : config.assetRoots) {
            g_assetRootViews.push_back(root);
        }
        assetConfig.manifestRoot = g_assetRootViews.front();
        assetConfig.watchRoots = g_assetRootViews;
    }
    // rhiDevice 恒 nullptr：本档位无 Renderer/RAHI 设备面（LP-S12 先例承载——零
    // 注入指针消费点）
    return asset::AssetInit(assetConfig);
}

core::ErrorCode ShutdownAsset() noexcept {
    asset::AssetShutdown();  // Asset 段（设备销毁后纯 CPU 清理——§4.3 逆序位次；幂等）
    return core::kErrorOk;
}

core::ErrorCode ShutdownAssetQuiesce() noexcept {
    return asset::PreShutdownQuiesce();  // 阶段 P 预关停段（[Game]；幂等——§4.3）
}

// 阶段 3 Scene（预算 <10ms；重复 Init/注册冲突失败 → 具名拒绝）。
core::Result<void> InitScene(const EngineConfig&) {
    return scene::SceneInit();
}

core::ErrorCode ShutdownScene() noexcept {
    scene::SceneShutdown();  // 停产帧编排 → Level 销毁 → 引用结算 → 桥接拆除（幂等）
    return core::kErrorOk;
}

// ---- 阶段依赖矩阵（编译期常量表；APP3-T2 方案 A 单一真源）------------------------
// 行序 = v1-frozen 装配序（详设 §4.1）。Editor 构建裁剪（§4.1.2）：
#if defined(GE_WITH_EDITOR)
constexpr bool kEditorLinked = true;
#else
// 裁剪构建（GE_WITH_EDITOR=OFF）：App 不链接 editor 目标、阶段 4 条目从阶段依赖
// 矩阵编译期条件化剔除（App 对 Editor 符号零引用）。
constexpr bool kEditorLinked = false;
#endif

constexpr PhaseRow kPhaseTable[] = {
    // 阶段 0 Core。失败无降级段（详设 §5 行 1）。
    {"Core", true, &InitCore, &ShutdownCore, nullptr, 0},
    // 阶段 0.5 Profiler。
    {"Profiler", true, &InitProfiler, &ShutdownProfiler, nullptr, 0},
    // 阶段 1 Math（无动作）→ ECS::Init。
    {"Ecs", true, &InitEcs, &ShutdownEcs, nullptr, 0},
    // 阶段 2 游戏插件注册（OnShutdown 前置位 = 关停序例外①，本行无独立关停步）。
    {"GamePlugins", true, &RegisterGamePlugins, nullptr, nullptr, 2},
    // 阶段 3 Asset（先于 Renderer 就绪——P1-3）。
    {"Asset", true, &InitAsset, &ShutdownAsset, nullptr, 2},
    // 阶段 3 Renderer（内含 RAHI CreateDevice——P1-2；本档位未链接目标）。
    // preSegment = 阶段 P 权威位（Asset quiesce 于本段关停前执行——§4.3）。
    {"Renderer", false, nullptr, nullptr, &ShutdownAssetQuiesce, 4},
    // 阶段 3 Physics（本档位未链接目标）。
    {"Physics", false, nullptr, nullptr, nullptr, 5},
    // 阶段 3 Scene。
    {"Scene", true, &InitScene, &ShutdownScene, nullptr, 4},
    // 阶段 3.5 服务注入模块装配段（Audio/Network/Input/Streaming/Localization/
    // Navigation/Animation/UI——整段未排产，行缺席跳过；服务注入槽随簇排产增补）。
    {"Services", false, nullptr, nullptr, nullptr, 7},
    // 阶段 4 Editor：GE_WITH_EDITOR（构建期常量）双门；失败 → 软降级（§5 行 3）。
    {"Editor", kEditorLinked, nullptr, nullptr, nullptr, 8},
    // 阶段 5 Finalize：读写集校验承接 + 运行态填充移交（EngineMain 特排，本行无步）。
    // 读写集完整性校验无 ECS 公共入口（ECS-R05 v1.6 校验边界修订：启动期仅声明层，
    // 归 RegisterSystem 注册链 kErrorEcsWriterSetIncomplete 承载）——阶段 2 中止
    // 同路 R-AP-3；缺口登记交付报告。
    {"Finalize", true, nullptr, nullptr, nullptr, 9},
};

constexpr core::u32 kPhaseCount = sizeof(kPhaseTable) / sizeof(kPhaseTable[0]);

bool g_absentLogged[kPhaseCount] = {};  // 缺席行一次性 Info（日志去重）

// ---- 启动断言：阶段依赖矩阵完整性（父详设 §6 性能风险点第一条）------------------
void AssertPhaseTable() noexcept {
#ifndef NDEBUG
    for (core::u32 i = 0; i < kPhaseCount; ++i) {
        KASSERT(kPhaseTable[i].dependsOn < i || i == 0,
                "阶段依赖矩阵倒置：行 {} dependsOn={} 不小于自身", i,
                kPhaseTable[i].dependsOn);
    }
#endif
}

// ---- 进程级终止兜底（§4.5 项目唯一定义；唯一入口 = Core platform ProcessTerminate）--
[[noreturn]] void TerminateOnShutdownFailure(std::string_view segment,
                                             core::ErrorCode code) noexcept {
    // 注：core::Log(LogLevel::Fatal) 语义 = std::abort（base_types §2.4），与 §4.5
    // 「记 Fatal 日志 → ProcessTerminate(3)」序冲突（abort 无 ExitCode 产出）——
    // 本叶取 Error 级 + FATAL 前缀承载（缺陷候选登记，交付报告）。
    core::Log(core::LogLevel::Error, "app.assembler",
              "FATAL: 关停段 {} 失败（code={:#x}）——进程级终止兜底，后续析构全部跳过",
              segment, code);
    core::ProcessTerminate(3);  // 退出码 3；后续析构/信号解绑/队列排空均跳过
}

// ---- 关停步进（四段状态机段内动作归各模块关停段；本叶仅触发与有界等待——§4.5）----
// 每步前发布新代号及单调时钟绝对截止时间（共享预算，重试不续期），步骤成功返回
// 且完成校验后确认同一代号；到期迟到确认不得推进下一步（Core watchdog 原子仲裁
// 承接——§4.5）。完成信号唯一有效证明 = 段内收口原语成功返回（join 成功/收口 API
// Ok——§4.5 表段 ③；Fatal 日志/取消标志/Dropped 状态均不构成退出证明）。
void RunShutdownStep(core::u32 stepCode, ShutdownStepFn step,
                     std::string_view segment) noexcept {
    core::ShutdownWatchdogSetDeadline(
        stepCode, core::NowSeconds() + g_assembly.shutdownStepSeconds);
    const core::ErrorCode result = step();
    if (result != core::kErrorOk) {
        TerminateOnShutdownFailure(segment, result);  // 模块失败返回 → APP-3 立即终止
    }
    core::ShutdownWatchdogConfirmStep(stepCode);
}

}  // namespace

// ---- §2 内部面：阶段 0~5 顺序编排（internal，不冻结）-----------------------------
core::Result<AssemblyContext> RunAssemblyPhases(const EngineConfig& config) {
    AssertPhaseTable();
    // 关停步预算装配期转译（THR-R08：各关停步骤共享同一单调时钟截止时间）
    g_assembly.shutdownStepSeconds = config.watchdogTimeouts.shutdownStepSeconds;
    // 跨冷启周期簿记重置（DEF-2 返修，tw-app-assembler 单）：插件入账面仅承载本
    // 周期实例——工厂静态实例重复登记同址无害（详设 §8 1000 次冷启规格面）；不
    // 重置则前周期 pluginRegistered=true 会在本周期失败回滚时对已 OnShutdown 插件
    // 重复触发关停 + pluginCount 累积触发 KASSERT 中止。静态注册表 g_registry
    // （声明登记面）不动；phaseAssembled 前周期旗标不动（缺席行恒 false，已实证
    // 回滚位次语义不受影响——tw 测试实证面勿动口径）。
    g_assembly.pluginCount = 0;
    g_assembly.pluginRegistered = false;
    for (IGameModule*& slot : g_assembly.plugins) {
        slot = nullptr;
    }
    for (core::u32 i = 0; i < kPhaseCount; ++i) {
        const PhaseRow& row = kPhaseTable[i];
        if (!row.present) {
            if (!g_absentLogged[i]) {
                g_absentLogged[i] = true;
                core::Log(core::LogLevel::Info, "app.assembler",
                          "构建档位缺席：模块段 {} 未链接目标——步骤跳过（位次不变）",
                          row.name);
            }
            continue;
        }
        if (row.init == nullptr) {
            continue;  // 无装配动作行（GamePlugins 关停前置位特排 / Finalize 特排）
        }
        if (auto step = row.init(config); step.IsErr()) {
            // 装配中止：已装配段由 EngineMain 经 g_assembly 回滚关停（详设 §4.3
            // 回滚口径 + §5 失败表；阶段 0~2 无降级/阶段 3 C7 上抛/阶段 4 软降级
            // 内部消化于行内）
            core::Log(core::LogLevel::Error, "app.assembler",
                      "装配失败：模块段 {} code={:#x}——装配中止", row.name, step.error);
            return core::Result<AssemblyContext>{step.error};
        }
        g_assembly.phaseAssembled[i] = true;
    }
    return core::MakeOk(g_assembly);
}

// ---- §2 内部面：预关停段 P + 严格逆序关停 + ExitCode 映射（internal，不冻结）------
ExitCode ExecuteShutdownSequence(const AssemblyContext& context,
                                 ShutdownSource source, bool fatal) {
    // ExitCode 映射（详设 §4.2：{requested=false 或 source=Normal → 0}；
    // {EditorRequestExit/WindowCloseRequested/PluginRequestExit → 1}；
    // {fatal=true（watchdog 超时）→ 3}。映射仅决定返回值——关停仍全程执行）
    ExitCode mapped = kExitOk;
    if (fatal) {
        mapped = kExitInitFailed;
    } else if (source != ShutdownSource::Normal) {
        mapped = kExitUserExit;
    }

    // watchdog 启动（APP3-T5 2B：首次可能阻塞的关停调用前，覆盖正常退出与初始化
    // 失败回滚；幂等——启动/监督面归 Core 平台叶，平台层独立 watchdog）
    core::ShutdownWatchdogStart();
    core::u32 stepCode = kStepCodeBase;

    // ① 插件 OnShutdown（关停序例外①：先于 Editor 段——§4.3 逆序登记首步）
    if (context.pluginRegistered) {
        for (core::u32 i = context.pluginCount; i > 0; --i) {
            core::ShutdownWatchdogSetDeadline(
                stepCode, core::NowSeconds() + context.shutdownStepSeconds);
            context.plugins[i - 1]->OnShutdown();  // [Game] 完成信号 = 返回（段内
            // 收口归插件实现；void 契约面无失败通道——§4.5 口径）
            core::ShutdownWatchdogConfirmStep(stepCode);
            ++stepCode;
        }
    }

    // ② 严格逆序段（kPhaseTable 逆向迭代；仅步进已装配段——初始化失败回滚口径；
    // GamePlugins 行前置位已执行，跳过）
    for (core::u32 i = kPhaseCount; i > 0; --i) {
        const core::u32 rowIndex = i - 1;
        const PhaseRow& row = kPhaseTable[rowIndex];
        if (rowIndex == 3) {
            continue;  // GamePlugins 行（例外①已执行）
        }
        if (!context.phaseAssembled[rowIndex]) {
            continue;  // 未装配段不回滚（含缺席档位行）
        }
        // 阶段 P 插入位（例外②）：Renderer 行关停前执行 Asset.PreShutdownQuiesce
        // （设备有效窗口内——renderer/lifecycle §4.5 权威步 1~4；Renderer 确认
        // 停产帧已生效归 Renderer 段，缺席档位跳过）
        if (row.preSegment != nullptr) {
            RunShutdownStep(stepCode, row.preSegment, row.name);
            ++stepCode;
        }
        if (row.shutdown != nullptr) {
            RunShutdownStep(stepCode, row.shutdown, row.name);
            ++stepCode;
        }
    }

    // 最后一个关停步骤成功后停用 watchdog 并有界 join（APP3-T5 2B：确认完成后
    // 才返回 ExitCode）
    core::ShutdownWatchdogDisable();
    return mapped;
}

// ---- §2 契约面：EngineMain（v1-frozen；APP-1 唯一调用）---------------------------
ExitCode EngineMain(const EngineConfig& config) {
    // 阶段 0~5（返回值未直接消费——部分装配旗标经 g_assembly 承载，Err 载体
    // Result 值域为 T{} 不携带部分态）
    auto assembly = RunAssemblyPhases(config);
    if (assembly.IsErr()) {
        // 阶段 0~2 失败无降级段 / 阶段 3 失败上抛（详设 §5 行 1~3）→ 回滚关停 +
        // ExitCode=3（APP3-T5 2B：回滚关停受 watchdog 覆盖；未装配段经
        // phaseAssembled 旗标跳过）。回滚关停返回值不消费（本路径恒 ExitCode=3
        // ——详设 §5 行 1~3 收窄口径）
        core::Log(core::LogLevel::Error, "app.assembler",
                  "EngineMain：装配失败（code={:#x}）——回滚关停 + ExitCode=3",
                  assembly.error);
        static_cast<void>(ExecuteShutdownSequence(g_assembly, ShutdownSource::Normal,
                                                  false));
        return kExitInitFailed;
    }

    // 阶段 5：填充运行态句柄集合 → 单向移交 APP-4（移交后装配态冻结只读——§3；
    // 唯一例外 = 关停请求单元读侧，APP3-T1 方案 A）
    AppRuntimeState state{};
    state.workerCount = config.workerCount;
    state.ioThreadQuota = config.ioThreadQuota;
    state.watchdogTimeouts = config.watchdogTimeouts;
    state.editorEnabled = config.editorEnabled;
    state.editorActive = false;  // 本档位 Editor 未链接（阶段 4 行缺席 = 软降级空段）
    state.window = g_assembly.window;
    state.coreReady = true;
    state.profilerReady = true;
    state.ecsReady = true;
    state.assetReady = true;
    state.sceneReady = true;
    state.shutdownRequest = ShutdownRequest{};  // 初始未请求（APP-4 运行期唯一写者）

    RunMainLoop(state);  // 阻塞至退出条件达成（本叶运行期零参与帧循环——§4.1）

    // acquire 关停请求单元（APP-4 唯一写者；requested=false → Normal 语义——§4.2）
    const ShutdownRequest request = state.shutdownRequest;
    const ShutdownSource source =
        request.requested ? request.source : ShutdownSource::Normal;
    return ExecuteShutdownSequence(g_assembly, source, request.fatal);
}

// ---- §2 静态注册表登记面实现（game_module_abi.h 唯一定义点；进程级唯一）----------
void RegisterGameModule(GameModuleFactory factory) {
    KASSERT(factory != nullptr, "RegisterGameModule 空工厂");
    KASSERT(g_registryCount < kMaxGameModules, "静态注册表溢出（容量 {}）",
            kMaxGameModules);
    g_registry[g_registryCount++] = factory;  // [静态初始化期] 单线程窗口，无锁
}

namespace detail {

std::span<const GameModuleFactory> RegisteredModuleFactories() noexcept {
    return std::span<const GameModuleFactory>(g_registry, g_registryCount);
}

}  // namespace detail

}  // namespace engine::app
