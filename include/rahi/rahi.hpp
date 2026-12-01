// =============================================================================
// RAHI 模块公共门面头 —— 与后端无关的命令式 GPU API（设备/资源/命令/上传/
// 同步/交换链/观测全门面签名；实现直通 src/rahi/ 各叶子）
// 详设路径：docs/rahi_module_detailed_design.md v1.1 §2（签名唯一权威 = 门面
//           所包 rahi_abi.h；档位与例外注记见 abi 头）
// 契约锚点：父详设 §1.3 依赖（→[Core, Math]；→Profiler 显式边唯一出口 RAHI-7）
// 公共头合规：零内部布局暴露（RhiDevice/CmdBuffer 均 opaque——API-R01）；
//           零 Vulkan 符号（DEP-R04）；零平台宏（DEP-R03 抽象面禁令）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "core/platform.hpp" // OpaqueHandle（DeviceDesc 授权通道值类型）

#include "rahi/rahi_abi.h" // 公共 ABI 唯一定义点（split_L1 §2 契约头归属；DEP-R12：契约头落 include/）

#include <span>

namespace engine::rahi {

// =============================================================================
// 门面直通声明（签名与 rahi_abi.h 同源——本头不重复定义，仅承载模块文档）
// 线程总览（父 §2 标注）：录制 [Render]；资源管理 [Game]；查询 [Any]；
// 上传回调 [Game] 提交点（R-ARB-5 当前契约）
// =============================================================================
// CreateDevice / DestroyDevice / QueryCaps
// CreateBuffer / CreateTexture / CreatePipeline / CreateSampler / Destroy / GpuBytes
// AcquireCmdBuffer / Submit / Present（CmdBuffer 录制面见 rahi_abi.h vtable）
// FrameBegin / FrameEnd / FlushIdle
// EnqueueUpload / CancelUpload
// RecreateSwapchain / AcquireBackbuffer（事件：SwapchainRecreated → Core 总线）
// QueryGpuStats / BarrierAuth_Current
// —— 以上实现分属 device/resource/command/framesync/upload/swapchain/stats 叶

} // namespace engine::rahi
