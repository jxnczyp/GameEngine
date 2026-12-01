// =============================================================================
// RAHI-B2 Null 后端 · 叶子头（backends/null）
// 详设路径：docs/rahi/null_backend_detailed_design.md（v1.1，已冻结落卷 2026-11-29）
// 单一职责：DEP-R05 全保守空跑——IBackend 全接口 no-op/最小实现，能力全 false，
// 句柄记账透传；Null 下 FrameBegin 等待点立即通过（NB-1 方案 A 登记）。
// 镜像义务（NB-3 按定稿形态确认）：镜像面覆盖定稿 IBackend 全接口（细粒度多
// 接口分发 + Swapchain_Images_Get 门面中转空列表透传）；形态漂移 CI 检测维持登记。
// 禁令：零 Vulkan 符号（DEP-R04，白名单目录内亦不得引入）；零抽象面叶子头
// include；零 Profiler 符号（V-1）；零上层模块符号。
// =============================================================================

#pragma once

#include "../../rahi_backend.h" // 接缝（唯一层内入边）

namespace engine::rahi {

[[nodiscard]] IBackend* NullBackend_Create(); // 定义于 null_backend.cpp（Tag=RAHI placement new）

} // namespace engine::rahi
