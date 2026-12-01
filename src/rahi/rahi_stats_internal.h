// =============================================================================
// RAHI-7 统计与观测 · internal 头（叶子内部消费面）
// 详设路径：docs/rahi/stats_obs_detailed_design.md（v1.1，已冻结落卷 2026-11-29）
// 层内边集（权威）：{RAHI-7→RAHI-2, RAHI-7→RAHI-3, RAHI-7→RAHI-5}——本头仅
// 依赖 abi/device_internal/framesync_internal/resource_internal/upload_internal。
// →Profiler 显式边唯一出口（DAG v1.3；其余 6 抽象叶 + 2 后端叶禁触 Profiler）。
// Profiler 模块尚未落码：上报经注册回调解耦（Profiler Init 期登记，方向反转
// 登记非调用边——待 Profiler 详设冻结后核对，登记备查）。
// MemTag：聚合双缓冲/分桶表 Tag=RAHI（R-ARB-6）；稳态 0 堆分配（MEM-R05/X11，
// 全部分配仅发生在 Init 期预分配）。
// =============================================================================

#pragma once

#include "rahi/rahi_abi.h"
#include "rahi_device_internal.h"
#include "rahi_framesync_internal.h"
#include "rahi_resource_internal.h"
#include "rahi_upload_internal.h"

namespace engine::rahi {

// ---- 装配钩子 -----------------------------------------------------------------
core::ErrorCode Stats_Init(RhiDevice* device, const AssembleContext& ctx);
void Stats_Teardown(RhiDevice* device);

// ---- Profiler 上报面（v1-evolving；模块级显式边唯一出口）----------------------
using GpuStatsReportFn = void (*)(const GpuStats& stats);
// Profiler 模块实现后于其 Init 期登记（单次；重复登记 DEBUG 断言覆盖拒绝）
void Stats_ProfilerHook_Register(GpuStatsReportFn fn);

// ---- 数据置备（拉取口径；QueryGpuStats 内部驱动——[Any] 触发，CAS 防并发重入）
void Stats_ProvisionIfDirty(RhiDevice* device);

} // namespace engine::rahi
