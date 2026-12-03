// =============================================================================
// App APP-4 主循环驱动器（mainloop_driver）· 叶面头 mainloop_driver.hpp
//   （internal 消费面声明——详设 §2「消费面（内部，签名级）」；internal 不冻结）
// 详设路径：docs/app/mainloop_driver_detailed_design.md（v1.1，已冻结落卷
//           2026-11-29，sha256 前 16 位 6d2a219e83f1eedd——本叶唯一真值）。
// 面位注记：公共入口 RunMainLoop 声明归模块级契约头 app_runtime_state.h
//           （APP4-T1 方案 A：并入模块级契约头，契约头三件套口径——guardian
//           叶内自决放行；本头零重复声明）。本头仅承载详设 §2 消费面 +
//           OnUpdate 运行态回调通道接缝（见下方具象化注记）。
// 契约锚点：详设 §1.2 边界裁剪 / §2 消费面（签名级）/ §3 自有状态（退出请求
//           幂等标志 + 挂起态布尔 + watchdog 计时态——Tag=Temp 常驻 ≤1KB，零堆
//           承载）/ §4.2 每帧序列（v1-frozen）/ §4.3 关停传输机制方案 A /
//           §4.4 AP-ARB-2 全挂起固定序列 / §5 失败表 / §9 APP4-T2/T3；
//           rules/engine_rules.yaml（DEP-R03 零平台宏 / MEM-R01/R05 稳态零堆
//           分配 / THR-R01 线程标注 / THR-R08 主循环禁无限等待）。
// 伪签名具象化注记（登记于交付报告，非契约变更）：
//   - ExitSource → engine::app::ShutdownSource（app_runtime_state.h 唯一定义点，
//     四值枚举 Normal/EditorRequestExit/WindowCloseRequested/PluginRequestExit
//     逐字同构——磁盘契约头为唯一真值）；
//   - OnUpdate 运行态回调通道：AppRuntimeState 磁盘真值未含插件回调槽位
//     （v1-evolving 只增通道待 APP-3 侧落位）——本头 detail::PluginFrameStepFn
//     + BindPluginFrameStep 为叶内接缝承载（profiler detail::BindZoneRegisterBody
//     先例同构）；槽空 = 帧步跳过，通道随 APP-3 侧落位后接缝退役；
//   - 线程标注（THR-R01）：PumpPlatformEvents [Game] / CollectExitRequest
//     [Any]（打包原子字承载并发置位互斥——详设 §8 并发用例）/ ApplySuspension
//     [Game]（主线程 Publish 同步广播派发的消费侧）。
// =============================================================================
#pragma once

#include "app/app_runtime_state.h"

#include "core/base_types.hpp"
#include "core/runtime.hpp"

namespace engine::app {

// ---- §2 消费面（内部，签名级；internal 不冻结）--------------------------------

// [Game] Core 平台队列排空 → 分发（事件泵，帧尾——详设 §4.2 序列位）。
void PumpPlatformEvents();

// [Any] 三来源统一收集（EditorRequestExit / WindowCloseRequested /
// PluginRequestExit）；重复请求幂等（首个来源生效，无重入副作用——§4.3）。
// 帧中到达只入队标志，帧边界统一处置（关停只发生在帧边界——THR-R09 前提）。
void CollectExitRequest(ShutdownSource source);

// [Game] AP-ARB-2 全挂起固定序列（无策略分支）：Renderer 停产帧 → Physics 暂停
// → Job 低功耗 → 帧循环空转（仅事件泵 + 退出判定）；恢复 = 固定逆序列。
void ApplySuspension(bool suspended);

// ---- OnUpdate 运行态回调通道接缝（internal，非对外契约面）----------------------
// 详设 §4.2「插件 OnUpdate 经运行态回调通道调用——通道以运行态回调指针承载，
// 不新增 APP-4→APP-3 叶边、不 include game_module_abi.h」。磁盘契约头未含槽位
// 期间的叶内承载（具象化注记见头注）；签名 = FrameTime 值视图（core/runtime
// v1-frozen 布局），与 IGameModule::OnUpdate 形参同构（适配器归绑定方）。
namespace detail {

using PluginFrameStepFn = void (*)(const core::FrameTime&);

// [Game]（装配期/会话进入前单线程窗口）；幂等覆盖；空指针 = 帧步跳过。
void BindPluginFrameStep(PluginFrameStepFn fn) noexcept;

}  // namespace detail

}  // namespace engine::app
