// =============================================================================
// Math 叶子：quat —— Quat 四元数类型布局与旋转函数集
// 详设路径：docs/math/quat_detailed_design.md（v1.0，冻结落卷 2026-11-29）
// 契约锚点：父详设 docs/math_module_detailed_design.md §2.1/§2.2/§5/§8；
//           split_L1.md §3 L2-1b / §4 依赖子图 / §5 统一禁令+特化禁令第 1 条 / §6 表 #3
// 冻结面：Quat 类型布局（v1-frozen 唯一定义点，16B/16 对齐，w=标量部；布局变更 =
//         ARB-D06 级破坏性变更）；Euler 顺序 YXZ（yaw-pitch-roll）全局唯一约定点
//         （M-ARB-4 放行）；Slerp 短弧约定（θ>π 取 b 负四元数分支）在本叶子唯一定义；
//         角度参数一律弧度制；万向锁邻域=保留多解等效输出（往返误差 ≤ 4*EPS 量级，
//         详设 §5/§9 现行文本，不钳制 pitch）。
// 边界：不含 Quat↔Mat 转换（归 mat 叶子，依赖单向 vec→quat→mat 无环）；
//       本文件零 Mat3/Mat4 类型引用（split_L1 §5 特化禁令，头扫描合规项）。
// 依赖：模块内仅 vec（Vec3 值类型）+ numeric（EPS/AlmostEqual/计数设施经其传递可见，
//       此处显式 include 保证自明）；外部仅标准库 <cassert>/<cmath>；
//       零引擎模块 include（含 Core，M-ARB-5）、零平台 OS 条件编译宏（DEP-R03）。
// 线程：全部接口 [Any]（纯函数、无状态、无副作用；详设 §2 线程约束 v1-frozen）。
// 确定性：禁 fast-math / 禁 FMA contraction 构建约束下跨平台逐位一致（父详设 §4.2）；
//         本实现取标量路径，无源内 SIMD/平台分派（M-ARB-2：intrinsics 为构建档位宏
//         注入的实现细节，不在本面）。
// =============================================================================

#pragma once

#include <cassert>
#include <cmath>

#include "math/numeric.hpp"
#include "math/vec.hpp"

namespace engine::math {

// ---- §2.1 类型布局（v1-frozen 唯一定义点）------------------------------------
// POD 聚合：trivially copyable、无虚函数、无指针/引用成员、无堆操作；
// 16B/16 对齐可安全 memmove 进入 ECS Transform 组件与渲染提取快照（详设 §3/§7）；
// 归一化约定：单位四元数；w 为标量部（RELEASE 信任输入，违约属调用方，详设 §2.3）。

struct alignas(16) Quat {
  float x;
  float y;
  float z;
  float w; // 标量部
};

// 布局纪律：编译期锁定 size/align（详设 §2.1；trivially-copyable 断言归测试锚点 §8）
static_assert(sizeof(Quat) == 16 && alignof(Quat) == 16, "Quat layout is v1-frozen: 16B/16");

// ---- 私有设施（engine::math::detail，本头内闭；不进公共 API 面）-----------------

namespace detail {

// 四元数点积（Nlerp/Slerp 夹角与单位性判定内部用；不在 §2.2 公开函数集内）
constexpr float QuatDot(Quat a, Quat b) noexcept {
  return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

// 四元数归一化（零/近零失败路径：DEBUG 计数器 +1 后返回 Identity，详设 §2.3；
// 返回 Identity 为叶内实现定案——与 vec 叶"零向量→Zero"纪律的旋转语义对应，
// 单位四元数是唯一无信息旋转回退值。本叶子不提供 Quat::NormalizeSafe。）
inline Quat QuatNormalize(Quat q) noexcept {
  const float len2 = QuatDot(q, q);
  if (len2 < EPS * EPS) { // 零/近零同路径（阈值随 numeric EPS）
    MathInvalidOpInc(InvalidOpKind::NormalizeZero); // §2.3 冻结计数路径
    return Quat{0.0f, 0.0f, 0.0f, 1.0f};
  }
  const float inv = 1.0f / std::sqrt(len2);
  return Quat{q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

} // namespace detail

// ---- §2.2 函数集（全部按值传递/返回，[Any]）-----------------------------------

// 单位四元数 (0,0,0,1)（详设 §2.2 首行）
constexpr Quat Identity() noexcept {
  return Quat{0.0f, 0.0f, 0.0f, 1.0f};
}

// 轴角构造（弧度制）。前置条件：axis 单位化且有限（DEBUG 断言 isFinite && len≈1，
// 详设 §5；RELEASE 未定义，违约属调用方，对齐父详设 §5 Ray.dir 同款纪律）。
inline Quat FromAxisAngle(Vec3 axis, float rad) noexcept {
  assert(std::isfinite(axis.x) && std::isfinite(axis.y) && std::isfinite(axis.z) &&
         AlmostEqual(LengthSqr(axis), 1.0f));
  const float h = 0.5f * rad;
  const float s = std::sin(h);
  const float c = std::cos(h);
  return Quat{axis.x * s, axis.y * s, axis.z * s, c};
}

// Euler 构造（弧度制）。顺序 YXZ（yaw-pitch-roll）v1-frozen 唯一定义点（M-ARB-4）：
// R = Ry(yaw)·Rx(pitch)·Rz(roll)，即 q = Qy ⊗ Qx ⊗ Qz（Hamilton）展开式：
//   x = c1·s2·c3 + s1·c2·s3
//   y = s1·c2·c3 − c1·s2·s3
//   z = c1·c2·s3 − s1·s2·c3
//   w = c1·c2·c3 + s1·s2·s3   （1=yaw, 2=pitch, 3=roll；半角）
inline Quat FromEuler(float yaw, float pitch, float roll) noexcept {
  const float h1 = 0.5f * yaw;
  const float h2 = 0.5f * pitch;
  const float h3 = 0.5f * roll;
  const float c1 = std::cos(h1), s1 = std::sin(h1);
  const float c2 = std::cos(h2), s2 = std::sin(h2);
  const float c3 = std::cos(h3), s3 = std::sin(h3);
  return Quat{c1 * s2 * c3 + s1 * c2 * s3,
              s1 * c2 * c3 - c1 * s2 * s3,
              c1 * c2 * s3 - s1 * s2 * c3,
              c1 * c2 * c3 + s1 * s2 * s3};
}

// Euler 提取（弧度制），返回 (yaw, pitch, roll)，YXZ 往返（详设 §2.2/§5）。
// Hamilton 单位四元数旋转矩阵元：m12 = 2(yz−wx) = −sin(pitch)；
// yaw = atan2(m02, m22)，roll = atan2(m10, m11)。
// 万向锁邻域（pitch≈±90°，cp≈0）：yaw/roll 分解不唯一，保留多解等效输出
// （详设 §9 现行文本：不钳制 pitch），往返误差 ≤ 4*EPS 量级；cp 严格为 0 时
// atan2(±0, +0) = ±0（IEEE），亦落在容差内。asin 入参做 [-1,1] 数值钳制
// （单位四元数浮点误差）；NaN 比较恒 false → 逐分量透传（不静默修正，详设 §5）。
inline Vec3 ToEuler(Quat q) noexcept {
  const float m12 = 2.0f * (q.y * q.z - q.w * q.x); // = −sin(pitch)
  const float sp = m12 < -1.0f ? -1.0f : (m12 > 1.0f ? 1.0f : m12);
  const float pitch = -std::asin(sp);
  const float yaw = std::atan2(2.0f * (q.x * q.z + q.w * q.y),
                               1.0f - 2.0f * (q.x * q.x + q.y * q.y));
  const float roll = std::atan2(2.0f * (q.x * q.y + q.w * q.z),
                                1.0f - 2.0f * (q.x * q.x + q.z * q.z));
  return Vec3{yaw, pitch, roll};
}

// 球面插值。短弧约定 v1-frozen（本叶子唯一定义点）：cosΩ<0（θ>π）取 b 负四元数
// 分支，保证最短路径；端点 t=0/1 恒等（分别返回 a/b，翻转分支下旋转等价）；
// t 越界=短弧方向线性外推（详设 §5 文档化）。近同向（Ω < ≈√(2·EPS)）退化分支走
// 归一化线性插值。前置条件：a/b 单位（DEBUG 断言，RELEASE 信任输入，详设 §2.3/§5）；
// NaN 输入断言在 DEBUG 触发，RELEASE 逐分量透传。
inline Quat Slerp(Quat a, Quat b, float t) noexcept {
  assert(AlmostEqual(detail::QuatDot(a, a), 1.0f) &&
         AlmostEqual(detail::QuatDot(b, b), 1.0f));
  if (t == 0.0f) {
    return a; // 端点恒等（冻结）
  }
  if (t == 1.0f) {
    return b;
  }
  float cosOmega = detail::QuatDot(a, b);
  const bool flip = cosOmega < 0.0f; // 短弧 v1-frozen：θ>π 取 b 负分支
  cosOmega = flip ? -cosOmega : cosOmega;
  if (cosOmega > 1.0f) {
    cosOmega = 1.0f; // 单位四元数浮点误差钳制（NaN 比较恒 false → 透传）
  }
  if (cosOmega > 1.0f - EPS) {
    // 退化分支：Ω 极小，sinΩ 数值不稳 → 归一化线性插值（短弧方向已定）
    const Quat r = detail::QuatNormalize(Quat{
        Lerp(a.x, flip ? -b.x : b.x, t),
        Lerp(a.y, flip ? -b.y : b.y, t),
        Lerp(a.z, flip ? -b.z : b.z, t),
        Lerp(a.w, flip ? -b.w : b.w, t)});
    return flip ? Quat{-r.x, -r.y, -r.z, -r.w} : r;
  }
  const float theta = std::acos(cosOmega);
  const float sinTheta = std::sin(theta);
  float wa = std::sin((1.0f - t) * theta) / sinTheta;
  float wb = std::sin(t * theta) / sinTheta;
  if (flip) {
    wb = -wb;
  }
  return Quat{a.x * wa + b.x * wb,
              a.y * wa + b.y * wb,
              a.z * wa + b.z * wb,
              a.w * wa + b.w * wb};
}

// 归一化线性插值（近似路径）。短弧处理同 Slerp（负点积取 b 负分支）；结果归一化
// （零长度失败路径：计数器 +1 + 返回 Identity，经 detail::QuatNormalize，详设 §2.3）。
// 对跖点（θ≈π）：插值方向退化，结果未定义——调用方在对跖场景改用 Slerp（详设 §5）。
// 前置条件：a/b 单位（DEBUG 断言）；t 越界=线性外推后归一化。
inline Quat Nlerp(Quat a, Quat b, float t) noexcept {
  assert(AlmostEqual(detail::QuatDot(a, a), 1.0f) &&
         AlmostEqual(detail::QuatDot(b, b), 1.0f));
  const float s = detail::QuatDot(a, b) < 0.0f ? -1.0f : 1.0f; // 短弧方向
  const Quat r{Lerp(a.x, s * b.x, t),
               Lerp(a.y, s * b.y, t),
               Lerp(a.z, s * b.z, t),
               Lerp(a.w, s * b.w, t)};
  return detail::QuatNormalize(r);
}

// Hamilton 四元数乘积（语义：先施加 b，再施加 a）
constexpr Quat Mul(Quat a, Quat b) noexcept {
  return Quat{a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
              a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
              a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
              a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

// 向量旋转（单位四元数约定，RELEASE 信任输入，详设 §2.1/§2.2/§2.3）：
// v' = v + w·t + u×t，其中 u = (x,y,z)，t = 2·(u×v)
constexpr Vec3 Mul(Quat q, Vec3 v) noexcept {
  const float tx = 2.0f * (q.y * v.z - q.z * v.y);
  const float ty = 2.0f * (q.z * v.x - q.x * v.z);
  const float tz = 2.0f * (q.x * v.y - q.y * v.x);
  return Vec3{v.x + q.w * tx + (q.y * tz - q.z * ty),
              v.y + q.w * ty + (q.z * tx - q.x * tz),
              v.z + q.w * tz + (q.x * ty - q.y * tx)};
}

// 共轭；单位四元数前提下逆=共轭（详设 §2.2）
constexpr Quat Conjugate(Quat q) noexcept {
  return Quat{-q.x, -q.y, -q.z, q.w};
}

} // namespace engine::math
