// =============================================================================
// App/APP-1 平台入口薄壳（platform_entry）
// 详设路径：docs/app/platform_entry_detailed_design.md（v1.0，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2 消费面（APP-2 BuildEngineConfig / APP-3 EngineMain / Core
//           平台原语 EnqueuePlatformLifecycleEvent）；
//           rules/engine_rules.yaml（DEP-R03 平台宏白名单 src/app/platform_entry/
//           单目录 + 分平台编译单元写法约束 APP-DEP-R03-1 / THR-R01 线程标注 /
//           X03/X12 RAHI 符号禁触 / MEM-R01 零堆分配）
// 本头文件定位：本叶无私有契约头（详设 §2——薄壳不定义任何类型、不暴露函数给
// 任何模块或叶子）；本文件仅为叶子登记锚点（合规扫描 include 白名单核对用），
// 零声明、零类型、零平台宏（DEP-R03）。
// 消费面（唯一定义点均在被消费侧，本叶不重复声明）：
//   app/engine_config.h  —— BuildEngineConfig(platformRawArgs, manifestPath?)
//                           -> Result<EngineConfig>   [装配前主线程]
//   app/engine_main.h    —— EngineMain(EngineConfig) -> ExitCode  [Game，全文
//                           唯一调用点在 src/app/platform_entry/main_*.cpp]
//   core/platform.hpp    —— EnqueuePlatformLifecycleEvent(PlatformLifecycleEvent)
//                           -> bool  [平台回调线程；本叶仅生产者侧透传]
// 边界（详设 §1.2）：零决策、零语义解释、零分支逻辑蔓延；不注册 atexit、
// 不持静态缓存、不持 EngineConfig 所有权（APP-2 构建 → APP-3 冻结所有权链）。
// 写法约束（APP-DEP-R03-1 强制）：分平台编译单元 main_{win32,linux,macos,ios,
// android}.cpp，平台差异仅经构建系统选择性编译实现，源码零平台宏；每平台入口
// 函数 ≤40 行硬约束。
// =============================================================================
#pragma once
