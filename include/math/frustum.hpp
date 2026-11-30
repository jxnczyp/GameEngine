// =============================================================================
// Math 叶子：frustum —— Frustum 视锥体类型、平面提取与剔除测试
// 详设路径：docs/math/frustum_detailed_design.md（v1.0，冻结落卷 2026-11-29）
// 契约锚点：父详设 docs/math_module_detailed_design.md §2.1/§2.3/§4.1/§5/§6；
//           split_L1.md §2 L1-5 / §4 依赖子图 / §5 统一禁令+特化禁令第 2 条 / §6 表 #6
// 冻结面：Frustum 类型布局（6×Plane=96B/4 对齐，v1-frozen 唯一定义点；布局变更
//         = ARB-D06）；Intersects(Sphere) 负半径=全包含优化语义（radius<0 直接
//         true，与 geometry 叶入口 DEBUG 拒绝负半径构成口径差异声明对，冻结单
//         登记，详设 §2.2/§5）。Plane 类型/方程约定（n·p+d=0）归 geometry 叶子
//         唯一定义，本叶子只消费不复述。
// 边界：不做 Plane/AABB/Sphere 基元定义（归 geometry 叶子）；不做相机矩阵构造
//       （Perspective/LookAt 归 mat 叶子，本叶子消费其产物 viewProj）；
//       零 quat/rand include、零 geometry 反向边（依赖单向 geometry→frustum，
//       split_L1 §5 特化禁令——本文件即该单向边的 frustum 侧落实点）；
//       不复述 geometry 的 RayHit 失败表达约定文本（仅消费类型）。
// 依赖：模块内 geometry（Plane/AABB/Sphere 类型与 Dot 侧判语义）+ vec（Vec3/Vec4）
//       + mat（FromMat4 消费 Mat4）+ numeric（EPS）；外部仅标准库 <cassert>/<cmath>；
//       零引擎模块 include（含 Core，M-ARB-5）、零平台 OS 条件编译宏（DEP-R03）。
// 线程：全部接口 [Any]（纯函数、无状态、无副作用；详设 §2 v1-frozen 声明——
//       Renderer Worker 并行剔除的前提）。
// 确定性：标量路径、无源内 SIMD/平台分派；禁 fast-math / 禁 FMA contraction
//         构建约束下跨平台一致（父详设 §4.2）。
// 实现定案（详设 §9 文档化项，随实现文档化、不冻结）：
//   ① 平面顺序（下标 0..5）= left / right / bottom / top / near / far（Gribb-
//      Hartmann 提取法行组合，见 FromMat4 注释），法线朝视锥体内侧（内部点
//      全平面 Dot ≥ 0）；
//   ② 提取归一化 = 每平面除以法线模长（单位法线进 geometry Plane 约定）；
//   ③ 侧判容差 = -EPS（落在平面外侧 EPS 容差带内视为相切/包含——相切=相交，
//      与 AABB 相切判定同口径，详设 §2.3）。
// =============================================================================

#pragma once

#include <cassert>
#include <cmath>

#include "math/geometry.hpp" // Plane/AABB/Sphere 类型与 Dot 侧判语义（只消费）
#include "math/mat.hpp"      // Mat4（FromMat4 消费）
#include "math/numeric.hpp"  // EPS
#include "math/vec.hpp"      // Vec3/Vec4

namespace engine::math {

// ---- §2.1 类型布局（v1-frozen 唯一定义点）------------------------------------
// POD 聚合：trivially copyable、无虚函数、无指针/引用成员、无堆操作；
// 可安全 memmove 进入渲染提取快照（详设 §3/§7，DoubleBufferArena）。
// planes 下标顺序（实现文档化①）：0=left 1=right 2=bottom 3=top 4=near 5=far。
struct Frustum {
  Plane planes[6];
};

// 布局纪律：编译期锁定 size/align（详设 §2.1；trivially-copyable/无指针成员
// 模式扫描归测试锚点 §8）
static_assert(sizeof(Frustum) == 96 && alignof(Frustum) == 4, "Frustum layout is v1-frozen: 96B/4");

// ---- 私有设施（engine::math::detail，本头内闭；不进公共 API 面）-----------------

namespace detail {

// DEBUG 入口校验：viewProj 全 16 元有限（详设 §2.2/§5；RELEASE 不做检查）。
inline bool DebugMat4Finite(Mat4 m) noexcept {
  const auto ok = [](Vec4 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w);
  };
  return ok(m.c0) && ok(m.c1) && ok(m.c2) && ok(m.c3);
}

// 齐次行向量 → 归一化平面：normal=(x,y,z)/‖·‖，d 同缩放（实现定案②）。
// len2 退化（零投影尺度）DEBUG 断言（详设 §5）；RELEASE 退化 → IEEE inf/NaN
// 透传，不静默修正。
inline Plane ExtractNormalizedPlane(Vec4 row) noexcept {
  const Vec3 n{row.x, row.y, row.z};
  const float len2 = LengthSqr(n);
  assert(len2 > EPS * EPS); // viewProj 退化（零投影尺度）DEBUG 断言
  const float inv = 1.0f / std::sqrt(len2);
  return Plane{Vec3{row.x * inv, row.y * inv, row.z * inv}, row.w * inv};
}

} // namespace detail

// ---- §2.2 函数集（全部按值传递/返回，[Any]）------------------------------------

// 视锥体构建：平面提取法 O(1)（Gribb-Hartmann，<30ns 锚点，详设 §6）。
// 前置条件 viewProj = mat 叶子 Perspective/LookAt（或 Ortho）合法合成产物，
// 与 mat 叶右手 [-1,1] 深度约定配对；DEBUG 断言全元有限（详设 §2.2/§5）。
// 行组合（下标顺序见类型注释①）：left=r3+r0、right=r3-r0、bottom=r3+r1、
// top=r3-r1、near=r3+r2、far=r3-r2（rI = viewProj 第 I 行）。
inline Frustum FromMat4(Mat4 viewProj) noexcept {
  assert(detail::DebugMat4Finite(viewProj));
  const Vec4 r0{viewProj.c0.x, viewProj.c1.x, viewProj.c2.x, viewProj.c3.x};
  const Vec4 r1{viewProj.c0.y, viewProj.c1.y, viewProj.c2.y, viewProj.c3.y};
  const Vec4 r2{viewProj.c0.z, viewProj.c1.z, viewProj.c2.z, viewProj.c3.z};
  const Vec4 r3{viewProj.c0.w, viewProj.c1.w, viewProj.c2.w, viewProj.c3.w};
  Frustum f;
  f.planes[0] = detail::ExtractNormalizedPlane(Add(r3, r0)); // left
  f.planes[1] = detail::ExtractNormalizedPlane(Sub(r3, r0)); // right
  f.planes[2] = detail::ExtractNormalizedPlane(Add(r3, r1)); // bottom
  f.planes[3] = detail::ExtractNormalizedPlane(Sub(r3, r1)); // top
  f.planes[4] = detail::ExtractNormalizedPlane(Add(r3, r2)); // near
  f.planes[5] = detail::ExtractNormalizedPlane(Sub(r3, r2)); // far
  return f;
}

// 视锥-AABB 相交：O(6) 平面测试（p-vertex 正顶点法，<25ns 锚点，详设 §6）；
// 相交含部分重叠与全包含。侧判经 geometry Plane::Dot 语义（n·p+d），
// 容差 -EPS（相切=相交，实现定案③，详设 §2.3）。NaN 输入 → 比较恒 false →
// 透传（判定未定义，详设 §5，不静默修正）。
inline bool Intersects(Frustum f, AABB b) noexcept {
  assert(b.min.x <= b.max.x && b.min.y <= b.max.y && b.min.z <= b.max.z); // min≤max 不变量
  for (int i = 0; i < 6; ++i) {
    const Plane pl = f.planes[i];
    // 正顶点：法线分量 ≥ 0 取盒 max，否则取 min
    const Vec3 pvertex{pl.normal.x >= 0.0f ? b.max.x : b.min.x,
                       pl.normal.y >= 0.0f ? b.max.y : b.min.y,
                       pl.normal.z >= 0.0f ? b.max.z : b.min.z};
    if (Dot(pl, pvertex) < -EPS) {
      return false; // 整盒在该平面外侧
    }
  }
  return true;
}

// 视锥-Sphere 相交：O(6)；dist + radius < -EPS → 球整体在平面外侧（相切=
// 相交）。负半径 = 全包含优化 v1-frozen 语义（radius<0 直接 true，合法输入，
// 详设 §2.2/§5——与 geometry 叶入口 DEBUG 拒绝负半径的口径差异声明对）；
// 该早退先于平面测试，NaN 半径不触发（比较恒 false → 走平面测试透传）。
inline bool Intersects(Frustum f, Sphere s) noexcept {
  if (s.radius < 0.0f) {
    return true; // 负半径球体=无限大包含域（v1-frozen 优化路径）
  }
  for (int i = 0; i < 6; ++i) {
    if (Dot(f.planes[i], s.center) + s.radius < -EPS) {
      return false;
    }
  }
  return true;
}

// 点包含：O(6)，全部平面正侧（含 EPS 容差带边界，实现定案③，详设 §2.2）。
// NaN 点输入 → 比较恒 false → 透传（判定未定义，详设 §5）。
inline bool Contains(Frustum f, Vec3 p) noexcept {
  for (int i = 0; i < 6; ++i) {
    if (Dot(f.planes[i], p) < -EPS) {
      return false;
    }
  }
  return true;
}

} // namespace engine::math
