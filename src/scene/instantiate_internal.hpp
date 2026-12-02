// =============================================================================
// Scene S-2 实例化（instantiate）· 叶内实现缝（instantiate_internal.hpp）
// 【非对外公共 API】物理落位 src/scene/（hierarchy_internal.hpp 同口径先例）；
// 公共契约面唯一 = include/scene/instantiate.hpp（冻结三 API，零新增对外接口）。
// 供给缝语义：Level 资源加载 Ready 终态后，loader 侧（S-6 资源类型注册桥接叶）
// 经 StoreLevelIr 登记解码 IR 视图；本叶 InstantiateLevel 经 FindLevelIr 只读
// 消费（不缓存、不持有 IR 所有权——arena 归登记方，生命周期须覆盖消费窗；
// 详设 §3"IR 消费：LevelIR 归调用方 arena，本叶只读消费"）。
// 等待对接：S-6 落地前本缝无人调用（InstantiateLevel 以 InvalidParam 具名失败
// 显式暴露未挂接状态，不静默——详设 §5 错误不静默口径）。
// 线程：全部 [Game]（登记/消费同为主线程同步调用，无并发入口）。
// =============================================================================

#pragma once

#include "scene/instantiate.hpp"
#include "scene/level_ops.hpp"

namespace engine::scene {

// [Game] 登记解码 IR 视图（同句柄重复登记 = 覆盖——资源热重载/重解码终态口径）。
void StoreLevelIr(LevelHandle level, const LevelIR& ir);

// [Game] 注销 IR 视图（Level 资源卸载/Evicting 终态时调用；未登记 = no-op）。
void DropLevelIr(LevelHandle level) noexcept;

// [Game] 查询已登记 IR 视图；未登记返回 nullptr（不回填）。
[[nodiscard]] const LevelIR* FindLevelIr(LevelHandle level) noexcept;

} // namespace engine::scene
