// Scene 错误码唯一定义点（主会话直修：prefab.hpp:57 与 instantiate.hpp:43 双头
// inline constexpr 同 TU 重定义——编译闸门暴露；两叶注释均指名本头为唯一交付点）。
// 父详设 §2.5 Scene 段 0001：Level/Prefab 资源未 Ready 即请求实例化 → NotReady
// （不阻塞等待，调用方轮询重试驱动）。
#pragma once
#include "core/base_types.hpp"

namespace engine::scene {

inline constexpr core::ErrorCode kErrorSceneNotReady = 0x0008'0001;

}  // namespace engine::scene
