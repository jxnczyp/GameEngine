// =============================================================================
// Scene 错误码唯一定义点（模块级契约头；维护者 = S-6 facade 叶——详设 §2 唯一
// 声明口径。编号增补须经父详设 §2.5 表 + ARB 流程，禁止任何叶子私增编号）。
// Scene 段 0x0008_xxxx（父详设 §2.5 子表）：
//   0001 NotReady        —— Level/Prefab 资源未 Ready 即请求实例化（不阻塞等待，
//                           调用方轮询重试驱动）。
//   0002 TransitionBusy  —— 已有活跃 transition 时 StartTransition 拒绝（S-4）。
//   0003 MigratorMissing —— 迁移链缺失/中断（S-5b）。v1 物理落位 = level_ops.hpp
//                           镜像常量（先例 scene_hierarchy.h Core 段镜像口径）；
//                           本头不重复定义防同名 inline constexpr 重定义，
//                           簇级统一口径登记交付报告。
// 版本头校验复用：Asset 段 0x0005_0003 VersionMismatch（.kbin 与运行时资源格式
// 同源——复用声明，非依赖；物理落位同上 = level_ops.hpp 镜像常量）。
// =============================================================================
#pragma once
#include "core/base_types.hpp"

namespace engine::scene {

inline constexpr core::ErrorCode kErrorSceneNotReady = 0x0008'0001;
inline constexpr core::ErrorCode kErrorSceneTransitionBusy = 0x0008'0002;

}  // namespace engine::scene
