// =============================================================================
// App 模块级契约头 app_runtime_state.h
//   （运行态句柄集合 + 关停请求单元 + APP-4 公共入口 RunMainLoop 声明）
// 详设路径：docs/app/assembler_detailed_design.md（v1.1，sha256 前 16 位
//           b0e210e5dbbc795a）§3 数据模型 / §4.2 关停传输机制接收侧 / §9 APP3-T1
//           （方案 A：同头分单元写语义，头注释固化）/ §9 APP3-T4（方案 A：
//           RunMainLoop 声明并入本头，契约头三件套口径——与 APP-4 侧同票合并
//           权衡工单，guardian 裁决前按本叶倾向 A 编码）。
// 契约锚点：APP-3 装配期填充 → RunMainLoop 调用时单向移交 APP-4 → 之后装配态
//           冻结只读（详设 §3）；关闭传输闭环 = APP-4 §4 方案 A（详设 §4.2）。
// 写语义划分（APP3-T1 方案 A，头注释固化——详设 §9 逐字口径）：
//   - 句柄集合 / 配置面快照字段：APP-3（装配器）装配期唯一写者；移交后装配态
//     冻结只读，APP-4 只读消费（移交后本叶写句柄字段 = 断言失败，详设 §8）；
//   - shutdownRequest 关停请求单元：APP-4 运行期唯一写者（帧边界置位）；
//     APP-3 仅在 RunMainLoop 返回后 acquire 读取（详设 §4.2）。
// 线程标注（THR-R01）：本头全部面 [Game]（装配/主循环/关停均主线程——详设 §2）。
// =============================================================================

#pragma once

#include "app/engine_config.h"

#include "core/base_types.hpp"
#include "core/platform.hpp"

namespace engine::app {

// ---- §4.2 关停请求来源（ExitCode 映射表来源域）---------------------------------
enum class ShutdownSource : core::u8 {
    Normal = 0,               // 主循环退出条件达成（无显式请求）→ ExitCode 0
    EditorRequestExit = 1,    // 编辑器请求退出 → ExitCode 1
    WindowCloseRequested = 2, // 窗口关闭请求 → ExitCode 1
    PluginRequestExit = 3,    // 游戏插件请求退出 → ExitCode 1
};

// 关停请求单元（APP-4 帧边界置位，运行期唯一写者；APP-3 RunMainLoop 返回后读）。
struct ShutdownRequest {
    bool requested = false;                  // 置位 = 本帧边界后进入关停
    ShutdownSource source = ShutdownSource::Normal;
    bool fatal = false;                      // watchdog 超时置位 → ExitCode 3
};

// ---- §3 运行态句柄集合（APP-3 装配期填充 / APP-4 只读消费）----------------------
// v1-evolving：字段随 APP-4 消费面（watchdogTimeouts 等）与模块簇排产演进只增
// （值类型承载，API-R01 口径；模块单例门面直访口径下句柄位 = 就绪旗标 + 平台
// 窗口票据；服务注入槽随 Streaming/Localization/Navigation 簇排产增补）。
struct AppRuntimeState {
    // ---- 配置面快照（APP-4 无 APP-3→APP-2 直读权，经运行态移交——详设 §3）----
    core::u32 workerCount = 1;
    core::u32 ioThreadQuota = 0;
    WatchdogTimeouts watchdogTimeouts;  // 关停监督超时组快照（APP-4 消费；权威类型
    // = engine_config.h，本头零重复定义）
    bool editorEnabled = false;      // EngineConfig 冻结值快照
    bool editorActive = false;       // 阶段 4 软降级：编辑器禁用/缺席时 = false
    // ---- 模块句柄集合（单例门面直访口径的就绪位；移交后冻结）-----------------
    core::PlatformWindow window{};   // 平台壳窗口票据（APP-4 逐帧泵事件/关闭源）
    bool coreReady = false;
    bool profilerReady = false;
    bool ecsReady = false;
    bool assetReady = false;
    bool sceneReady = false;
    // ---- 关停请求单元（APP-4 写 / APP-3 读；APP3-T1 方案 A）-------------------
    ShutdownRequest shutdownRequest{};
};

// ---- APP-4 公共入口（APP3-T4 方案 A：声明并入本头）------------------------------
// [Game] 主循环（阻塞至退出条件达成）；逐帧驱动归属 = APP-4 详设 §4.2 帧驱动归属
// 表。入参运行态由 APP-3 装配期填充并单向移交；APP-4 运行期唯一写面 =
// shutdownRequest 单元（帧边界置位）。返回后 APP-3 执行逆序关停（详设 §4.2/§4.3）。
void RunMainLoop(const AppRuntimeState& state);

}  // namespace engine::app
