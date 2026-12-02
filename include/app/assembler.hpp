// =============================================================================
// App APP-3 装配器（assembler）· 叶面头 assembler.hpp
//   （internal 编排面——详设 §2「内部面（internal，不冻结）」，不冻结）
// 详设路径：docs/app/assembler_detailed_design.md（v1.1，sha256 前 16 位
//           b0e210e5dbbc795a）§2 内部面 / §3 数据模型 / §4.1 装配序 / §4.3 关停
//           逆序 / §4.5 关停状态机。
// 面位注记：RunAssemblyPhases/ExecuteShutdownSequence 为详设 §2 内部面签名；
//           AssemblyContext = 详设 §3「自有状态：AssemblyContext（模块句柄集合，
//           装配产物，关停逆序依赖此序）」具象化（APP3-T3 方案 A：单一结构传递，
//           禁跨阶段缓存装配期临时对象——FrameArena 语义）。
// 伪签名具象化注记（登记于交付报告，非契约变更）：
//   - ExecuteShutdownSequence(exitSource) → (const AssemblyContext&, source,
//     fatal)：关停逆序依赖 AssemblyContext（详设 §3）；fatal = 关停请求单元第
//     三位映射（详设 §4.2 {fatal=true → 3}）。
// 线程标注（THR-R01）：全部 [Game]（主线程装配/关停——详设 §2）。
// =============================================================================

#pragma once

#include "app/engine_config.h"
#include "app/engine_main.h"
#include "app/game_module_abi.h"

#include "core/base_types.hpp"
#include "core/platform.hpp"

namespace engine::app {

// ---- §3 装配产物（internal，不冻结；模块生命周期归 App——创建者/销毁者唯一）------
struct AssemblyContext {
    // 平台壳窗口（阶段 0 装配；关停序末段销毁——core/platform §4 App 装配期口径）
    core::PlatformWindow window{};
    bool windowReady = false;
    // 关停步有界等待预算（EngineConfig.watchdogTimeouts.shutdownStepSeconds 装配期
    // 转译承载——THR-R08 各关停步骤共享同一单调时钟截止时间，§4.5）
    double shutdownStepSeconds = 5.0;
    // 各阶段行装配完成旗标（关停/回滚仅步进已装配段——初始化失败回滚口径 §4.3）
    bool phaseAssembled[16] = {};
    // 游戏插件实例（阶段 2 工厂交付；进程静态期承载，App 不 delete——
    // game_module_abi.h 头注；OnShutdown 前置位逆序步进）
    IGameModule* plugins[kMaxGameModules] = {};
    core::u32 pluginCount = 0;
    bool pluginRegistered = false;
};

// [Game] 阶段 0~5 顺序编排（internal；阶段依赖矩阵编译期常量表 + 启动断言——父详设
// §6 性能风险点第一条）。失败 = 装配中止（阶段 0~2 无降级段/阶段 3 C7/阶段 4 软
// 降级内部消化）；已装配段由 EngineMain 回滚关停（详设 §5 失败表全行）。
[[nodiscard]] core::Result<AssemblyContext> RunAssemblyPhases(const EngineConfig& config);

// [Game] 预关停段 P + 严格逆序关停（四段状态机 §4.5：停止接收新工作→发出取消→
// 等待退出确认→释放资源；每段 5s 有界等待；任一段未确认完成 → 进程级终止兜底
// ProcessTerminate(3)——不跳过继续析构，v1.1 收口修订）+ ExitCode 映射（§4.2）。
// APP3-T5 2B：watchdog 于首次可能阻塞的关停调用前启动，覆盖正常退出与回滚。
[[nodiscard]] ExitCode ExecuteShutdownSequence(const AssemblyContext& context,
                                               ShutdownSource source, bool fatal);

}  // namespace engine::app
