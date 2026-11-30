// =============================================================================
// Math 叶子：vec —— Vec2/Vec3/Vec4 向量类型布局与逐分量函数集
// 详设路径：docs/math/vec_detailed_design.md（v1.0，冻结落卷 2026-11-29）
// 契约锚点：父详设 docs/math_module_detailed_design.md §2.1/§2.2/§3/§5；
//           split_L1.md §3 L2-1a / §4 依赖子图 / §5 统一禁令 / §6 表 #2
// 冻结面：Vec2/3/4 类型布局表（v1-frozen 唯一定义点；Vec3=12B 不做 16B 填充，
//         M-ARB-3 放行；布局变更 = ARB-D06 级破坏性变更）；
//         Normalize 零向量→Zero 语义、NormalizeSafe 失败语义（out=Zero + false）
//         —— 均在本叶子唯一定义，语义改动 = 冻结违约（详设 §2.5/§2.10）。
// 依赖：模块内仅 numeric（EPS 常量、MathInvalidOp 计数设施，经 numeric.hpp
//       传递可见）；外部仅标准库 <cassert>/<cmath>/<cstdint>；
//       零引擎模块 include（含 Core，M-ARB-5）、零平台 OS 条件编译宏（DEP-R03）。
// 线程：全部接口 [Any]（纯函数、无状态、无副作用；详设 §2 线程约束 v1-frozen）。
// 确定性：禁 fast-math / 禁 FMA contraction 构建约束下跨平台逐位一致
//         （父详设 §4.2）；本实现取标量路径，无源内 SIMD/平台分派（M-ARB-2：
//         Vec4 intrinsics 为构建系统命令行档位宏注入的实现细节，不在本面）。
// =============================================================================

#pragma once

#include <cassert>
#include <cmath>
#include <cstdint>

#include "math/numeric.hpp"

namespace engine::math {

// ---- §2.1 类型布局（v1-frozen 唯一定义点）------------------------------------
// POD 聚合：trivially copyable、无虚函数、无指针/引用成员、无堆操作；
// 可安全 memmove 进入 ECS 组件与渲染提取快照（详设 §3/§7，MEM-R08）。

struct Vec2 {
  float x;
  float y;

  // §2.2 常量（v1-evolving 既有约定）。静态成员函数形式：类内 constexpr 变量在
  // 自身类型未完整处非法（2026-11-30 主会话编译验证修正），名字/语义不变。
  static constexpr Vec2 Zero() noexcept { return Vec2{0.0f, 0.0f}; }
  static constexpr Vec2 One() noexcept { return Vec2{1.0f, 1.0f}; }
};

struct Vec3 {
  float x;
  float y;
  float z;

  // §2.2 常量；Zero 参与 Normalize 失败语义（§2.5，v1-frozen）。成员函数形式同上。
  static constexpr Vec3 Zero() noexcept { return Vec3{0.0f, 0.0f, 0.0f}; }
  static constexpr Vec3 One() noexcept { return Vec3{1.0f, 1.0f, 1.0f}; }
  // 单位轴：供轴向构造（quat 叶子 FromAxisAngle 消费方对接）
  static constexpr Vec3 UnitX() noexcept { return Vec3{1.0f, 0.0f, 0.0f}; }
  static constexpr Vec3 UnitY() noexcept { return Vec3{0.0f, 1.0f, 0.0f}; }
  static constexpr Vec3 UnitZ() noexcept { return Vec3{0.0f, 0.0f, 1.0f}; }
};

struct alignas(16) Vec4 { // 对齐 16：SIMD 友好路径（详设 §2.1）
  float x;
  float y;
  float z;
  float w;

  // §2.2 常量（成员函数形式同上）
  static constexpr Vec4 Zero() noexcept { return Vec4{0.0f, 0.0f, 0.0f, 0.0f}; }
  static constexpr Vec4 One() noexcept { return Vec4{1.0f, 1.0f, 1.0f, 1.0f}; }
};

// 布局纪律：编译期锁定 size/align（详设 §2.1；trivially-copyable 断言归测试锚点 §8）
static_assert(sizeof(Vec2) == 8 && alignof(Vec2) == 4, "Vec2 layout is v1-frozen: 8B/4");
static_assert(sizeof(Vec3) == 12 && alignof(Vec3) == 4, "Vec3 layout is v1-frozen: 12B/4 (no 16B padding, M-ARB-3)");
static_assert(sizeof(Vec4) == 16 && alignof(Vec4) == 16, "Vec4 layout is v1-frozen: 16B/16");

// ---- Vec2：§2.3 算子组 --------------------------------------------------------

constexpr Vec2 Add(Vec2 a, Vec2 b) noexcept {
  return Vec2{a.x + b.x, a.y + b.y};
}

constexpr Vec2 Sub(Vec2 a, Vec2 b) noexcept {
  return Vec2{a.x - b.x, a.y - b.y};
}

constexpr Vec2 Scale(Vec2 v, float s) noexcept {
  return Vec2{v.x * s, v.y * s};
}

constexpr Vec2 Negate(Vec2 v) noexcept { // v1-evolving 既有约定
  return Vec2{-v.x, -v.y};
}

// ---- Vec2：§2.4 度量组 --------------------------------------------------------

constexpr float Dot(Vec2 a, Vec2 b) noexcept {
  return a.x * b.x + a.y * b.y;
}

constexpr float LengthSqr(Vec2 v) noexcept {
  return Dot(v, v); // 供比较场景避开开方上溢（详设 §2.4/§5）
}

inline float Length(Vec2 v) noexcept {
  return std::sqrt(LengthSqr(v)); // 极大值 IEEE inf 语义透传（详设 §5）
}

// ---- Vec2：§2.5 归一化组（冻结语义：与 Vec3 同构，详设 §2.8）--------------------
// 零/近零（‖v‖²<EPS²）→ 返回 Zero + 计数器 +1（不 NaN 传播；
// len2 为 NaN 时比较恒 false，NaN 逐分量透传）。严格语义走 NormalizeSafe。

inline Vec2 Normalize(Vec2 v) noexcept {
  const float len2 = LengthSqr(v);
  if (len2 < EPS * EPS) {
    detail::MathInvalidOpInc(detail::InvalidOpKind::NormalizeZero); // 详设 §4 DEBUG 失败链
    return Vec2::Zero();
  }
  return Scale(v, 1.0f / std::sqrt(len2));
}

// 失败语义 v1-frozen 唯一定义点：失败 out=Zero 并返回 false；
// 非 const 引用出参 = API-R01 允许的 POD 出参形式（详设 §2.5）。
inline bool NormalizeSafe(const Vec2& v, Vec2& out) noexcept {
  const float len2 = LengthSqr(v);
  if (len2 < EPS * EPS) {
    out = Vec2::Zero();
    return false;
  }
  out = Scale(v, 1.0f / std::sqrt(len2));
  return true;
}

// ---- Vec2：§2.6 插值与逐分量组 -------------------------------------------------

// t 无钳制（线性外推合法，详设 §2.6 文档化）
constexpr Vec2 Lerp(Vec2 a, Vec2 b, float t) noexcept {
  return Vec2{Lerp(a.x, b.x, t), Lerp(a.y, b.y, t)};
}

constexpr Vec2 Min(Vec2 a, Vec2 b) noexcept {
  // NaN 比较恒 false：结果取决于操作数顺序，不静默修正（详设 §5）
  return Vec2{b.x < a.x ? b.x : a.x, b.y < a.y ? b.y : a.y};
}

constexpr Vec2 Max(Vec2 a, Vec2 b) noexcept {
  return Vec2{a.x < b.x ? b.x : a.x, a.y < b.y ? b.y : a.y};
}

constexpr Vec2 Abs(Vec2 v) noexcept {
  return Vec2{v.x < 0.0f ? -v.x : v.x, v.y < 0.0f ? -v.y : v.y};
}

// 前置条件 lo ≤ hi 逐分量（DEBUG 断言；RELEASE 违约结果未定义，详设 §5）
constexpr Vec2 ClampPerComp(Vec2 v, Vec2 lo, Vec2 hi) noexcept {
  assert(lo.x <= hi.x && lo.y <= hi.y);
  return Vec2{v.x < lo.x ? lo.x : (v.x > hi.x ? hi.x : v.x),
              v.y < lo.y ? lo.y : (v.y > hi.y ? hi.y : v.y)};
}

// ---- Vec3：§2.3 算子组 --------------------------------------------------------

constexpr Vec3 Add(Vec3 a, Vec3 b) noexcept {
  return Vec3{a.x + b.x, a.y + b.y, a.z + b.z};
}

constexpr Vec3 Sub(Vec3 a, Vec3 b) noexcept {
  return Vec3{a.x - b.x, a.y - b.y, a.z - b.z};
}

constexpr Vec3 Scale(Vec3 v, float s) noexcept {
  return Vec3{v.x * s, v.y * s, v.z * s};
}

constexpr Vec3 Negate(Vec3 v) noexcept { // v1-evolving 既有约定
  return Vec3{-v.x, -v.y, -v.z};
}

// ---- Vec3：§2.4 度量组 --------------------------------------------------------

constexpr float Dot(Vec3 a, Vec3 b) noexcept {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

constexpr float LengthSqr(Vec3 v) noexcept {
  return Dot(v, v);
}

inline float Length(Vec3 v) noexcept {
  return std::sqrt(LengthSqr(v));
}

// 右手系约定；仅 Vec3 提供（详设 §2.4/§2.8）。平行向量 → Zero（IEEE 语义）。
constexpr Vec3 Cross(Vec3 a, Vec3 b) noexcept {
  return Vec3{a.y * b.z - a.z * b.y,
              a.z * b.x - a.x * b.z,
              a.x * b.y - a.y * b.x};
}

// ---- Vec3：§2.5 归一化组（冻结语义唯一归属，详设 §2.5）--------------------------

inline Vec3 Normalize(Vec3 v) noexcept {
  const float len2 = LengthSqr(v);
  if (len2 < EPS * EPS) { // 零向量与近零向量同路径（详设 §5，阈值随 numeric EPS）
    detail::MathInvalidOpInc(detail::InvalidOpKind::NormalizeZero); // 详设 §4 DEBUG 失败链
    return Vec3::Zero(); // v1-frozen：零向量→Zero，不 NaN 传播
  }
  return Scale(v, 1.0f / std::sqrt(len2)); // LengthSqr + 开方路径（详设 §6）
}

// 失败语义 v1-frozen 唯一定义点：失败 out=Zero 并返回 false；
// 调用方拿到 false 自行降级（如跳过本帧方向更新，详设 §5）。
inline bool NormalizeSafe(const Vec3& v, Vec3& out) noexcept {
  const float len2 = LengthSqr(v);
  if (len2 < EPS * EPS) {
    out = Vec3::Zero();
    return false;
  }
  out = Scale(v, 1.0f / std::sqrt(len2));
  return true;
}

// ---- Vec3：§2.6 插值与逐分量组 -------------------------------------------------

constexpr Vec3 Lerp(Vec3 a, Vec3 b, float t) noexcept {
  return Vec3{Lerp(a.x, b.x, t), Lerp(a.y, b.y, t), Lerp(a.z, b.z, t)};
}

constexpr Vec3 Min(Vec3 a, Vec3 b) noexcept {
  return Vec3{b.x < a.x ? b.x : a.x, b.y < a.y ? b.y : a.y, b.z < a.z ? b.z : a.z};
}

constexpr Vec3 Max(Vec3 a, Vec3 b) noexcept {
  return Vec3{a.x < b.x ? b.x : a.x, a.y < b.y ? b.y : a.y, a.z < b.z ? b.z : a.z};
}

constexpr Vec3 Abs(Vec3 v) noexcept {
  return Vec3{v.x < 0.0f ? -v.x : v.x, v.y < 0.0f ? -v.y : v.y, v.z < 0.0f ? -v.z : v.z};
}

constexpr Vec3 ClampPerComp(Vec3 v, Vec3 lo, Vec3 hi) noexcept {
  assert(lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z);
  return Vec3{v.x < lo.x ? lo.x : (v.x > hi.x ? hi.x : v.x),
              v.y < lo.y ? lo.y : (v.y > hi.y ? hi.y : v.y),
              v.z < lo.z ? lo.z : (v.z > hi.z ? hi.z : v.z)};
}

// ---- Vec3：§2.7 专属几何组 -----------------------------------------------------

// 反射 r = i - 2·(i·n)·n；前置条件 normal 单位化（DEBUG 断言，详设 §2.7/§5）。
inline Vec3 Reflect(Vec3 incident, Vec3 normal) noexcept {
  // 单位化断言走 numeric 混合容差（大数值域仍可靠）
  assert(AlmostEqual(LengthSqr(normal), 1.0f));
  return Sub(incident, Scale(normal, 2.0f * Dot(incident, normal)));
}

// 折射（GLSL refract 约定：incident/normal 单位向量，eta = 入射侧/出射侧折射率比）；
// 全内反射（sint² > 1）→ 返回 Zero（详设 §2.7 文档化）；NaN 透传（比较恒 false）。
inline Vec3 Refract(Vec3 incident, Vec3 normal, float eta) noexcept {
  const float cosi = -Dot(incident, normal);
  const float sint2 = eta * eta * (1.0f - cosi * cosi);
  if (sint2 > 1.0f) {
    return Vec3::Zero(); // 全内反射
  }
  const float cost = std::sqrt(1.0f - sint2);
  return Add(Scale(incident, eta), Scale(normal, eta * cosi - cost));
}

// ---- Vec4：§2.3 算子组 --------------------------------------------------------

constexpr Vec4 Add(Vec4 a, Vec4 b) noexcept {
  return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

constexpr Vec4 Sub(Vec4 a, Vec4 b) noexcept {
  return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

constexpr Vec4 Scale(Vec4 v, float s) noexcept {
  return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}

constexpr Vec4 Negate(Vec4 v) noexcept { // v1-evolving 既有约定
  return Vec4{-v.x, -v.y, -v.z, -v.w};
}

// ---- Vec4：§2.4 度量组（w 分量参与 Dot，详设 §2.8）------------------------------

constexpr float Dot(Vec4 a, Vec4 b) noexcept {
  return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

constexpr float LengthSqr(Vec4 v) noexcept {
  return Dot(v, v);
}

inline float Length(Vec4 v) noexcept {
  return std::sqrt(LengthSqr(v));
}

// ---- Vec4：§2.5 归一化组（冻结语义与 Vec3 同构，详设 §2.8）----------------------

inline Vec4 Normalize(Vec4 v) noexcept {
  const float len2 = LengthSqr(v);
  if (len2 < EPS * EPS) {
    detail::MathInvalidOpInc(detail::InvalidOpKind::NormalizeZero); // 详设 §4 DEBUG 失败链
    return Vec4::Zero();
  }
  return Scale(v, 1.0f / std::sqrt(len2)); // Vec4 允许 intrinsics 替代（构建档位，详设 §6）
}

// 失败语义 v1-frozen 唯一定义点：失败 out=Zero 并返回 false。
inline bool NormalizeSafe(const Vec4& v, Vec4& out) noexcept {
  const float len2 = LengthSqr(v);
  if (len2 < EPS * EPS) {
    out = Vec4::Zero();
    return false;
  }
  out = Scale(v, 1.0f / std::sqrt(len2));
  return true;
}

// ---- Vec4：§2.6 插值与逐分量组 -------------------------------------------------

constexpr Vec4 Lerp(Vec4 a, Vec4 b, float t) noexcept {
  return Vec4{Lerp(a.x, b.x, t), Lerp(a.y, b.y, t), Lerp(a.z, b.z, t), Lerp(a.w, b.w, t)};
}

constexpr Vec4 Min(Vec4 a, Vec4 b) noexcept {
  return Vec4{b.x < a.x ? b.x : a.x, b.y < a.y ? b.y : a.y,
              b.z < a.z ? b.z : a.z, b.w < a.w ? b.w : a.w};
}

constexpr Vec4 Max(Vec4 a, Vec4 b) noexcept {
  return Vec4{a.x < b.x ? b.x : a.x, a.y < b.y ? b.y : a.y,
              a.z < b.z ? b.z : a.z, a.w < b.w ? b.w : a.w};
}

constexpr Vec4 Abs(Vec4 v) noexcept {
  return Vec4{v.x < 0.0f ? -v.x : v.x, v.y < 0.0f ? -v.y : v.y,
              v.z < 0.0f ? -v.z : v.z, v.w < 0.0f ? -v.w : v.w};
}

constexpr Vec4 ClampPerComp(Vec4 v, Vec4 lo, Vec4 hi) noexcept {
  assert(lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z && lo.w <= hi.w);
  return Vec4{v.x < lo.x ? lo.x : (v.x > hi.x ? hi.x : v.x),
              v.y < lo.y ? lo.y : (v.y > hi.y ? hi.y : v.y),
              v.z < lo.z ? lo.z : (v.z > hi.z ? hi.z : v.z),
              v.w < lo.w ? lo.w : (v.w > hi.w ? hi.w : v.w)};
}

// Vec4 不提供 Cross/Reflect/Refract/Swizzle（详设 §2.8）；齐次用法由调用方取 xyz 子集。

} // namespace engine::math
