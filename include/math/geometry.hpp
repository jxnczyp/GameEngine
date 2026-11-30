// =============================================================================
// Math 叶子：geometry —— AABB/Sphere/Plane/Ray/RayHit 几何基元与求交函数集
// 详设路径：docs/math/geometry_detailed_design.md（v1.0，冻结落卷 2026-11-29）
// 契约锚点：父详设 docs/math_module_detailed_design.md §2.1/§2.3/§3/§5；
//           split_L1.md §2 L1-2 / §4 依赖子图 / §5 统一禁令 / §6 表 #5
// 冻结面：五类型布局表（v1-frozen 唯一定义点；布局变更 = ARB-D06）；
//         RayHit 值语义（hit=false 表示无交、t 无意义，不写 NaN/负哨兵）；
//         Plane 方程约定 n·p + d = 0（本叶子唯一定义）；
//         "t<0" 不是失败信号，仅为参数化距离语义（上层自行按 t≥0 过滤）。
// 显式排除：Frustum 类型及其 FromMat4/Intersects 函数组归 frustum 叶子（详设 §2.8），
//           本叶子不感知 frustum，依赖单向 geometry→frustum 由 frustum 侧落实。
// 依赖：模块内 vec（成员类型与求交运算）、mat（Transformed 需 Mat4/MulPoint）、
//       numeric（EPS/AlmostEqual）；外部仅标准库 <cassert>/<cmath>/<limits>；
//       零引擎模块 include（含 Core，M-ARB-5）、零平台 OS 条件编译宏（DEP-R03）。
// 线程：全部接口 [Any]（纯函数、无状态、无副作用；详设 §2 v1-frozen 声明）。
// 确定性：标量路径、无源内 SIMD/平台分派；禁 fast-math / 禁 FMA contraction
//         构建约束下跨平台一致（父详设 §4.2）。
// Ray.dir 入口 DEBUG 断言：默认开启（详设 §9 叶内权衡工单已闭环口径——
//         RELEASE 信任输入的契约不变，仅 DEBUG 检测强度，实测数据驱动再议抽样）。
// =============================================================================

#pragma once

#include <cassert>
#include <cmath>
#include <limits>

#include "math/mat.hpp"
#include "math/numeric.hpp"
#include "math/vec.hpp"

namespace engine::math {

// ---- §2.1 类型布局（v1-frozen 唯一定义点）------------------------------------
// POD 聚合：trivially copyable、无虚函数、无指针/引用成员、无堆操作；
// 可安全 memmove 进入 ECS 组件与渲染提取快照（详设 §3/§7，MEM-R08）。

// 轴对齐包围盒（24B）：min≤max 不变量（DEBUG 校验，详设 §5）；
// 空包围体用 inverted 约定（min=+inf, max=-inf，文档化，详设 §2.1/§2.2）。
struct AABB {
  Vec3 min;
  Vec3 max;

  // §2.2 常量：Merge 恒等元；Surface/Volume = 0（详设 §2.2）。
  // 静态成员函数形式：类内 constexpr 变量在自身类型未完整处非法
  // （2026-11-30 主会话编译验证修正），名字/语义不变。
  static constexpr AABB Empty() noexcept {
    return AABB{Vec3{std::numeric_limits<float>::infinity(),
                     std::numeric_limits<float>::infinity(),
                     std::numeric_limits<float>::infinity()},
                Vec3{-std::numeric_limits<float>::infinity(),
                     -std::numeric_limits<float>::infinity(),
                     -std::numeric_limits<float>::infinity()}};
  }
};

// 球体（16B）：本叶子入口 DEBUG 断言 radius≥0；负半径语义仅由 frustum 叶子按
// "全包含优化"消费（口径差异声明对，详设 §2.8，冻结单登记），本叶子拒绝。
struct Sphere {
  Vec3 center;
  float radius;

  // §2.2 常量：仅供 frustum 全包含优化通道；本叶子函数入口拒绝（详设 §2.2）。
  // 成员函数形式同上。
  static constexpr Sphere Empty() noexcept { return Sphere{Vec3::Zero(), -1.0f}; }
};

// 平面（16B）：方程约定 n·p + d = 0（v1-frozen 唯一定义点）；normal 单位化约定。
struct Plane {
  Vec3 normal;
  float d;
};

// 射线（24B）：dir 单位化由调用方负责，函数内部不做隐式归一化（详设 §2.1 文档化）；
// t 即沿单位 dir 的参数化距离（= 欧氏长度，详设 §6）。
struct Ray {
  Vec3 origin;
  Vec3 dir;
};

// 求交结果（纯值语义，v1-frozen 唯一定义点，详设 §2.7）：
// hit=false 表示无交，t 无意义（实现统一填 0.0f 仅作确定性填充，非哨兵）；
// hit=true 且 t<0 = 交点在射线反向延伸，不是失败信号（上层按 t≥0 过滤）。
struct RayHit {
  bool hit;
  float t;
};

// 布局纪律：编译期锁定 size/align（详设 §2.1；trivially-copyable/无指针成员
// 模式扫描归测试锚点 §8）
static_assert(sizeof(AABB) == 24 && alignof(AABB) == 4, "AABB layout is v1-frozen: 24B/4");
static_assert(sizeof(Sphere) == 16 && alignof(Sphere) == 4, "Sphere layout is v1-frozen: 16B/4");
static_assert(sizeof(Plane) == 16 && alignof(Plane) == 4, "Plane layout is v1-frozen: 16B/4");
static_assert(sizeof(Ray) == 24 && alignof(Ray) == 4, "Ray layout is v1-frozen: 24B/4");

// ---- 私有 DEBUG 入口校验设施（详设 §5；无独立私有头归属，叶内 detail 收敛）----
namespace detail {

constexpr float kPosInf = std::numeric_limits<float>::infinity();

// Ray.dir 入口校验：有限且模长≈1（AlmostEqual 混合容差，大数值域可靠）；
// NaN/inf 分量经 isfinite 直接判伪（详设 §5：DEBUG assert(isFinite && len≈1)）。
inline bool DebugRayDirValid(Vec3 dir) noexcept {
  return std::isfinite(dir.x) && std::isfinite(dir.y) && std::isfinite(dir.z) &&
         AlmostEqual(LengthSqr(dir), 1.0f);
}

// AABB min≤max 不变量校验（DEBUG）：逐分量放行 inverted 空包围体约定
// （min=+inf 且 max=-inf，详设 §2.1/§5）；其余 min>max 视为违约。
inline bool DebugAabbInvariantOk(AABB b) noexcept {
  const auto ok = [](float mn, float mx) {
    return (mn <= mx) || (mn == kPosInf && mx == -kPosInf);
  };
  return ok(b.min.x, b.max.x) && ok(b.min.y, b.max.y) && ok(b.min.z, b.max.z);
}

// Sphere 入口校验：radius≥0（NaN 比较恒 false 一并拒绝，详设 §2.8/§5）。
inline bool DebugSphereRadiusOk(Sphere s) noexcept {
  return s.radius >= 0.0f;
}

// Plane 入口校验：normal 模长≈1（详设 §5）。
inline bool DebugPlaneNormalValid(Plane p) noexcept {
  return AlmostEqual(LengthSqr(p.normal), 1.0f);
}

// 无交结果的确定性填充：t=0.0f 语义上无意义（非 NaN/负哨兵，详设 §2.7）。
constexpr RayHit Miss() noexcept {
  return RayHit{false, 0.0f};
}

} // namespace detail

// ---- §2.3 AABB 函数集（全部按值传递/返回，O(1) 标量，详设 §6）------------------

// 相交判定：逐分量区间重叠；含相切（边界接触=真，详设 §2.3）。
// NaN 输入 → 比较恒 false → 判定 false（详设 §5，不静默修正）。
inline bool Intersects(AABB a, AABB b) noexcept {
  assert(detail::DebugAabbInvariantOk(a));
  assert(detail::DebugAabbInvariantOk(b));
  return a.min.x <= b.max.x && b.min.x <= a.max.x &&
         a.min.y <= b.max.y && b.min.y <= a.max.y &&
         a.min.z <= b.max.z && b.min.z <= a.max.z;
}

// 点包含：边界含（详设 §2.3）；Empty/NaN → false。
inline bool Contains(AABB b, Vec3 p) noexcept {
  assert(detail::DebugAabbInvariantOk(b));
  return b.min.x <= p.x && p.x <= b.max.x &&
         b.min.y <= p.y && p.y <= b.max.y &&
         b.min.z <= p.z && p.z <= b.max.z;
}

// 并包围体：支持 inverted 空包围体参与合并（恒等元性质，详设 §2.3）——
// Min(+inf, x)=x / Max(-inf, x)=x 由逐分量 Min/Max 的 IEEE 语义自然成立。
constexpr AABB Merge(AABB a, AABB b) noexcept {
  assert(detail::DebugAabbInvariantOk(a));
  assert(detail::DebugAabbInvariantOk(b));
  return AABB{Min(a.min, b.min), Max(a.max, b.max)};
}

// 变换包围体：角点变换法 O(8)（详设 §2.3/§6，<40ns 锚点）——8 角点经
// MulPoint 后取逐分量 min/max。
// 超大缩放误差约束（详设 §6 风险②）：本定义为约束文本归属点；实施归组件层
// 文档（约束组件缩放范围），本叶子不做输入钳制。
inline AABB Transformed(AABB b, Mat4 m) noexcept {
  assert(detail::DebugAabbInvariantOk(b));
  Vec3 mn = Vec3::Zero();
  Vec3 mx = Vec3::Zero();
  bool first = true;
  for (int i = 0; i < 8; ++i) {
    const Vec3 corner{(i & 1) != 0 ? b.max.x : b.min.x,
                      (i & 2) != 0 ? b.max.y : b.min.y,
                      (i & 4) != 0 ? b.max.z : b.min.z};
    const Vec3 p = MulPoint(m, corner);
    if (first) {
      mn = p;
      mx = p;
      first = false;
    } else {
      mn = Min(mn, p);
      mx = Max(mx, p);
    }
  }
  return AABB{mn, mx};
}

// 表面积：inverted 空包围体（及任意逐分量 min>max 的空态）返回 0（详设 §2.3 文档化）。
inline float Surface(AABB b) noexcept {
  assert(detail::DebugAabbInvariantOk(b));
  const float ex = b.max.x - b.min.x;
  const float ey = b.max.y - b.min.y;
  const float ez = b.max.z - b.min.z;
  if (b.min.x > b.max.x || b.min.y > b.max.y || b.min.z > b.max.z) {
    return 0.0f;
  }
  return 2.0f * (ex * ey + ey * ez + ez * ex);
}

// 体积：inverted 空包围体返回 0（详设 §2.3 文档化）；NaN 输入透传。
inline float Volume(AABB b) noexcept {
  assert(detail::DebugAabbInvariantOk(b));
  if (b.min.x > b.max.x || b.min.y > b.max.y || b.min.z > b.max.z) {
    return 0.0f;
  }
  const float ex = b.max.x - b.min.x;
  const float ey = b.max.y - b.min.y;
  const float ez = b.max.z - b.min.z;
  return ex * ey * ez;
}

// ---- §2.4 Sphere 函数集 -------------------------------------------------------

// 球-AABB：中心到盒最近点距离² ≤ radius²（含相切；平方域比较避开开方，
// 详设 §2.4/§6）。Empty 盒 → Clamp 后距²>0（除非中心恰在 inverted 退化点上，
// IEEE 语义自然判定）。NaN 输入 → 比较恒 false。
inline bool Intersects(Sphere s, AABB b) noexcept {
  assert(detail::DebugSphereRadiusOk(s));
  assert(detail::DebugAabbInvariantOk(b));
  const Vec3 closest = ClampPerComp(s.center, b.min, b.max);
  const float dist2 = LengthSqr(Sub(s.center, closest));
  return dist2 <= s.radius * s.radius;
}

// 球-球：中心距² ≤ radius 和²（含相切，详设 §2.4）。
inline bool Intersects(Sphere a, Sphere b) noexcept {
  assert(detail::DebugSphereRadiusOk(a));
  assert(detail::DebugSphereRadiusOk(b));
  const float radiusSum = a.radius + b.radius;
  return LengthSqr(Sub(a.center, b.center)) <= radiusSum * radiusSum;
}

// 变换球体：中心经 MulPoint 变换 + 半径取 Mat3 部分（Mat4 左上 3×3）三列模长
// 上界的保守扩展（详设 §2.4 文档化，O(1)）。
inline Sphere Transformed(Sphere s, Mat4 m) noexcept {
  assert(detail::DebugSphereRadiusOk(s));
  const Vec3 c0{m.c0.x, m.c0.y, m.c0.z};
  const Vec3 c1{m.c1.x, m.c1.y, m.c1.z};
  const Vec3 c2{m.c2.x, m.c2.y, m.c2.z};
  const float s0 = Length(c0);
  const float s1 = Length(c1);
  const float s2 = Length(c2);
  float scale = s0;
  if (s1 > scale) {
    scale = s1;
  }
  if (s2 > scale) {
    scale = s2;
  }
  return Sphere{MulPoint(m, s.center), s.radius * scale};
}

// ---- §2.5 Plane 函数集 --------------------------------------------------------

// 有符号距离 n·p + d（正=法线正侧；方程约定 v1-frozen，详设 §2.5）。
inline float Dot(Plane p, Vec3 v) noexcept {
  assert(detail::DebugPlaneNormalValid(p));
  return Dot(p.normal, v) + p.d;
}

// Ray 求交（Ray::IntersectPlane 与本函数同语义，详设 §2.6 便捷别名）：
// - |n·d| < EPS：射线与平面平行（无唯一交点）→ hit=false（详设 §5）；
// - |n·o+d| < EPS：起点在平面上 → hit=false（退化情形文档化，详设 §5；
//   上层如需"起点即命中"语义自行包装）；
// - 其余：t = -(n·o+d)/(n·d)，t<0 = 交点在反向延伸（按 §2.7 语义返回，
//   不是失败信号）；NaN 输入透传。
inline RayHit Raycast(Plane p, Ray r) noexcept {
  assert(detail::DebugPlaneNormalValid(p));
  assert(detail::DebugRayDirValid(r.dir));
  const float numer = Dot(p.normal, r.origin) + p.d; // n·o + d
  const float denom = Dot(p.normal, r.dir);          // n·d
  const float absDenom = denom < 0.0f ? -denom : denom;
  if (absDenom < EPS) {
    return detail::Miss(); // 平行
  }
  const float absNumer = numer < 0.0f ? -numer : numer;
  if (absNumer < EPS) {
    return detail::Miss(); // 起点在面上（退化）
  }
  return RayHit{true, -numer / denom};
}

// ---- §2.6 Ray 函数集 ----------------------------------------------------------

// Ray-AABB slab 法（详设 §2.3/§2.6）。区间裁剪口径（叶内实现文档化）：
// - t 定义域裁剪至 [0, +inf)：tmin 负值裁剪为 0（射线起点在包围体内 → t=0 命中，
//   详设 §8 边界用例）；tmax < 0（包围体整体在射线反向）→ hit=false；
// - inverted/空包围体与任何射线无交（与 AABB::Intersects 对 Empty 口径一致）；
// - 零分量 dir（轴向射线）依赖 IEEE inf 惯例自然退化；NaN 区间比较恒 false
//   （该轴不产生约束）；dir 零向量在 DEBUG 入口断言拒绝（详设 §5）。
inline RayHit IntersectAABB(Ray r, AABB b) noexcept {
  assert(detail::DebugRayDirValid(r.dir));
  assert(detail::DebugAabbInvariantOk(b));
  // 空态早退（含 inverted 约定；NaN 输入比较恒 false，不触发早退，透传）
  if (b.min.x > b.max.x || b.min.y > b.max.y || b.min.z > b.max.z) {
    return detail::Miss();
  }
  float tmin = -detail::kPosInf;
  float tmax = detail::kPosInf;
  {
    const float inv = 1.0f / r.dir.x; // dir 单位化前提，DEBUG 已断言
    float t1 = (b.min.x - r.origin.x) * inv;
    float t2 = (b.max.x - r.origin.x) * inv;
    if (t1 > t2) {
      const float tmp = t1;
      t1 = t2;
      t2 = tmp;
    }
    if (t1 > tmin) tmin = t1;
    if (t2 < tmax) tmax = t2;
  }
  {
    const float inv = 1.0f / r.dir.y;
    float t1 = (b.min.y - r.origin.y) * inv;
    float t2 = (b.max.y - r.origin.y) * inv;
    if (t1 > t2) {
      const float tmp = t1;
      t1 = t2;
      t2 = tmp;
    }
    if (t1 > tmin) tmin = t1;
    if (t2 < tmax) tmax = t2;
  }
  {
    const float inv = 1.0f / r.dir.z;
    float t1 = (b.min.z - r.origin.z) * inv;
    float t2 = (b.max.z - r.origin.z) * inv;
    if (t1 > t2) {
      const float tmp = t1;
      t1 = t2;
      t2 = tmp;
    }
    if (t1 > tmin) tmin = t1;
    if (t2 < tmax) tmax = t2;
  }
  if (tmax < 0.0f || tmin > tmax) {
    return detail::Miss();
  }
  return RayHit{true, tmin > 0.0f ? tmin : 0.0f};
}

// Ray-Sphere 二次方程法（|dir|=1 时 a=1）：disc = b² - c；
// 取根规则（v1-frozen 详设 §2.6）：近根优先且 t≥0 优先、双正根取小——
// t1≥0 → t1；否则 t2（起点在内 → 正出口根；双负根 → 反向近根 t1，
// 按 §2.7 语义返回非失败）。disc<0 → hit=false；NaN 透传。
inline RayHit IntersectSphere(Ray r, Sphere s) noexcept {
  assert(detail::DebugRayDirValid(r.dir));
  assert(detail::DebugSphereRadiusOk(s));
  const Vec3 oc = Sub(r.origin, s.center);
  const float b = Dot(oc, r.dir);
  const float c = LengthSqr(oc) - s.radius * s.radius;
  const float disc = b * b - c;
  if (disc < 0.0f) {
    return detail::Miss();
  }
  const float sq = std::sqrt(disc);
  const float tNear = -b - sq;
  const float tFar = -b + sq;
  return RayHit{true, tNear >= 0.0f ? tNear : tFar};
}

// Ray-Plane：与 Plane::Raycast 同语义（便捷别名，两签名指向同一实现，详设 §2.6）。
inline RayHit IntersectPlane(Ray r, Plane p) noexcept {
  return Raycast(p, r);
}

} // namespace engine::math
