// =============================================================================
// App APP-3 装配器（assembler）· 契约头 engine_main.h
//   （EngineMain 入口契约全文唯一定义点；APP-1 平台入口唯一调用——split_L1 v1.1
//    补正记录第 2 条）
// 详设路径：docs/app/assembler_detailed_design.md（v1.1，sha256 前 16 位
//           b0e210e5dbbc795a——本头为该详设 §2「契约头 engine_main.h」节的唯一
//           全文定义点，§8 合规行「engine_main.h 唯一定义点扫描」锚）。
// 契约锚点：详设 §2 全部；父详设 docs/app_module_detailed_design.md §2
//           IGameModule/EngineMain、§4 退出链/错误码归因（P2-2 收窄口径）。
// ABI 档位：EngineMain 签名 v1-frozen；装配流程顺序 v1-frozen（模块间契约依赖
//           此序）。
// 伪签名具象化注记（逐条登记于交付报告，非契约变更）：
//   - fn EngineMain(EngineConfig) -> ExitCode 形参 → const EngineConfig&（APP-2
//     口径：构建返回后冻结只读，禁止修改任何字段——引用传递强化冻结语义）；
//   - ExitCode → int 别名 + 具名常量（APP-1 平台壳透传面零转换损耗）。
// 线程标注（THR-R01）：EngineMain [Game]（阻塞至装配→主循环→逆序关停全程结束）。
// =============================================================================

#pragma once

#include "app/app_runtime_state.h"
#include "app/engine_config.h"

namespace engine::app {

// ---- 退出码（P2-2 收窄口径：ExitCode ∈ {0,1,3}，详设 §1.1/§2）-------------------
using ExitCode = int;
inline constexpr ExitCode kExitOk = 0;          // 正常退出（requested=false/Normal）
inline constexpr ExitCode kExitUserExit = 1;    // 用户退出（Editor/窗口关闭/插件请求）
inline constexpr ExitCode kExitInitFailed = 3;  // 初始化/装配失败（含关停兜底路径）

// [Game] 阻塞至装配→主循环→逆序关停全程结束（详设 §2）。
// 返回值 ∈ {0=正常, 1=用户退出, 3=初始化/装配失败}（P2-2 收窄口径）。
// config = APP-2 BuildEngineConfig 产物（构建返回后冻结只读；本函数全程禁改字段
// ——详设 §7）。
[[nodiscard]] ExitCode EngineMain(const EngineConfig& config);

}  // namespace engine::app
