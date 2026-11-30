// =============================================================================
// Math 叶子：numeric —— 数值标量工具（常量 + Lerp/SmoothStep/Damp/Saturate/Sign/Snap/AlmostEqual）
// 详设路径：docs/math/numeric_detailed_design.md（v1.0，冻结落卷批次 2026-11-29）
// 契约锚点：父详设 docs/math_module_detailed_design.md §2.5/§2.6/§4.2/§5；
//           split_L1.md §2 L1-3 / §4 依赖子图 / §5 统一禁令 / §6 表 #1
// 冻结面：Damp 公式（回放依赖，唯一定义点）、AlmostEqual 混合容差语义（唯一定义点）；
//         确定性编译约束（禁 fast-math / 禁 FMA contraction，父详设 §4.2）在本叶子落地。
// 依赖：零模块内依赖（DAG 最底层，仅引私有计数设施头）；外部仅标准库 <cassert>/<cmath>/<cstdint>；
//       零引擎模块 include（含 Core，M-ARB-5）、零平台 OS 条件编译宏（DEP-R03）。
// 线程：全部接口 [Any]（纯函数、无状态；计数设施为 thread_local POD 计数 + 查询期 atomic 聚合）。
// =============================================================================

#pragma once

#include <cassert>
#include <cmath>
#include <cstdint>

#include "math/math_detail/math_invalid_op_counter.hpp"

namespace engine::math {

// ---- §2.1 常量 ---------------------------------------------------------------

inline constexpr float EPS = 1e-6f;
inline constexpr float DEG2RAD = 0.017453292519943296f; // π/180
inline constexpr float RAD2DEG = 57.295779513082323f;   // 180/π

// ---- §2.2 标量函数集（全部按值传递/返回）--------------------------------------

// 线性插值；t 无钳制，越界 = 线性外推合法（详设 §2.2 文档化）。
constexpr float Lerp(float a, float b, float t) noexcept {
  return a + (b - a) * t;
}

// Hermite 平滑；前置条件 edge0 < edge1（DEBUG 断言，详设 §2.2/§5）。
constexpr float SmoothStep(float edge0, float edge1, float x) noexcept {
  assert(edge0 < edge1);
  float t = (x - edge0) / (edge1 - edge0);
  t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
  return t * t * (3.0f - 2.0f * t);
}

// 帧率无关阻尼值（v1-frozen 公式，回放依赖，唯一定义点；详设 §2.2/§5/§6/§7）：
//   result = current + (target - current) * (1 - exp(-rate * dt))
// dt = 0 → 返回 current；rate = 0 → 恒不收敛。中间精度 f32；
// 依赖禁 fast-math / 禁 FMA contraction 构建约束保证跨平台逐位一致（§6）。
inline float Damp(float current, float target, float rate, float dt) noexcept {
  const float k = 1.0f - std::exp(-rate * dt);
  return current + (target - current) * k;
}

// clamp [0,1]；NaN 比较恒 false → NaN 透传返回（详设 §5，不静默修正）。
constexpr float Saturate(float x) noexcept {
  return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
}

// 符号：-1/0/+1；x == 0 → 0（详设 §2.2）。
constexpr float Sign(float x) noexcept {
  return x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f);
}

// 步进对齐值；前置条件 step > 0（DEBUG 断言，详设 §2.2/§5）。
constexpr float Snap(float value, float step) noexcept {
  assert(step > 0.0f);
  const float q = value / step;
  const float r = q >= 0.0f ? static_cast<float>(static_cast<long long>(q + 0.5f))
                            : static_cast<float>(static_cast<long long>(q - 0.5f));
  return r * step;
}

// 容差相等判定（混合容差 v1-frozen，详设 §2.2）：
// |a-b| ≤ absTol，或相对容差 ≤ 4*EPS*max(|a|,|b|)（适用于大数值域）。
constexpr bool AlmostEqual(float a, float b, float absTol = EPS) noexcept {
  const float diff = a > b ? a - b : b - a;
  if (diff <= absTol) {
    return true;
  }
  const float aa = a < 0.0f ? -a : a;
  const float bb = b < 0.0f ? -b : b;
  const float scale = aa > bb ? aa : bb;
  return diff <= 4.0f * EPS * scale;
}

// ---- §2.3 计数设施公共查询门面（唯一公共入口）----------------------------------
// 内部调聚合实现（私有头）；查询时 atomic 聚合全部线程计数；仅诊断用途
// （打点/面板层按帧或按需轮询消费，详设 §2.3/§4）。返回全部类别计数总和。
inline std::uint64_t MathInvalidOpQuery() noexcept {
  return detail::MathInvalidOpQueryAggregated(detail::InvalidOpKind::NormalizeZero) +
         detail::MathInvalidOpQueryAggregated(detail::InvalidOpKind::SingularInverse);
}

} // namespace engine::math
