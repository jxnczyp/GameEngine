// =============================================================================
// Math 叶子：mat —— Mat3/Mat4 矩阵类型布局、投影/视图构造与 Quat↔Mat 转换
// 详设路径：docs/math/mat_detailed_design.md（v1.0，冻结落卷 2026-11-29）
// 契约锚点：父详设 docs/math_module_detailed_design.md §2.1/§2.2/§3/§5；
//           split_L1.md §3 L2-1c / §4 依赖子图 / §5 统一禁令 / §6 表 #4
// 冻结面：Mat3/Mat4 类型布局表（v1-frozen 唯一定义点；列主序、Mat4 Transform()
//         平移在 c3；布局变更 = ARB-D06 级破坏性变更，牵动 Scene schema 与着色
//         器上传约定）；矩阵奇异求逆 → 零矩阵 + MathInvalidOpInc(SingularInverse)
//         语义（v1-frozen 唯一定义点，语义改动 = 冻结违约，详设 §2.3/§2.6）；
//         Quat↔Mat 转换唯一定义点（mat 依赖 quat、quat 不依赖 mat，依赖单向）。
// 边界：不含 Frustum::FromMat4（提取法归 frustum 叶子，本叶子不感知其存在）；
//       不含 Jolt 边界 Mat3↔Jolt 矩阵转换（归 Physics 封装层，父详设 §1.2）；
//       零 geometry/frustum/rand include（DAG 下游，禁止反向边，详设 §8 合规项）。
// 依赖：模块内 vec（列类型/MulPoint/MulVector）+ quat（转换参数类型）+ numeric
//       （EPS/AlmostEqual；计数设施经 numeric.hpp 传递可见，本头不直引私有头）；
//       外部仅标准库 <cassert>/<cmath>；零引擎模块 include（含 Core，M-ARB-5）、
//       零平台 OS 条件编译宏（DEP-R03）。
// 线程：全部接口 [Any]（纯函数、无状态、无副作用；详设 §2 线程约束 v1-frozen）。
// 确定性：禁 fast-math / 禁 FMA contraction 构建约束下跨平台一致（父详设 §4.2）；
//         本实现取标量路径，无源内 SIMD/平台分派（M-ARB-2：Mat4 64B/16 对齐的
//         intrinsics 为构建档位宏注入的实现细节，不在本面）。
// 实现定案（详设 §9 叶内自决放行项，随实现文档化）：
//   ① 求逆算法 = cofactor 展开（4×4 常数阶、无循环迭代，详设 §6 预算口径）；
//   ② 奇异判定阈值 = 行列式与 0 精确相等（含 -0）——不做幅值阈值，避免对合法
//     极端缩放（如 det≈1e-18）误判奇异；近奇异（det 极小非零）按非奇异路径
//     求逆、数值误差放大为文档化行为（详设 §5）；det 为 NaN 时比较恒 false、
//     NaN 透传（不静默修正，详设 §5）。
// =============================================================================

#pragma once

#include <cassert>
#include <cmath>

#include "math/numeric.hpp"
#include "math/quat.hpp"
#include "math/vec.hpp"

namespace engine::math {

// ---- §2.1 类型布局（v1-frozen 唯一定义点）------------------------------------
// POD 聚合：trivially copyable、无虚函数、无指针/引用成员、无堆操作；
// 可安全 memmove 进入 ECS Transform 组件与渲染提取快照（详设 §3/§7，MEM-R08）。
// 列主序：成员 c0..cN 为列向量，矩阵元 M(row, col) = c[col] 的第 row 个分量；
// 与 glTF/Jolt/着色器上传约定一致（详设 §2.1）。

struct Mat3 {
  Vec3 c0;
  Vec3 c1;
  Vec3 c2;

  // §2.2 常量（v1-evolving 既有约定）；Zero 为奇异求逆失败返回值（§2.3）。
  // 静态成员函数形式：类内 constexpr 变量在自身类型未完整处非法
  // （2026-11-30 主会话编译验证修正），名字/语义不变。
  static constexpr Mat3 Identity() noexcept {
    return Mat3{Vec3{1.0f, 0.0f, 0.0f},
                Vec3{0.0f, 1.0f, 0.0f},
                Vec3{0.0f, 0.0f, 1.0f}};
  }
  static constexpr Mat3 Zero() noexcept {
    return Mat3{Vec3{0.0f, 0.0f, 0.0f},
                Vec3{0.0f, 0.0f, 0.0f},
                Vec3{0.0f, 0.0f, 0.0f}};
  }
};

struct alignas(16) Mat4 { // 对齐 16：SIMD 友好路径（详设 §2.1，M-ARB-2 档位）
  Vec4 c0;
  Vec4 c1;
  Vec4 c2;
  Vec4 c3; // Transform() 构造 = 平移在 c3（v1-frozen）

  // §2.2 常量；Zero 为奇异求逆失败返回值（§2.3）。成员函数形式同上。
  static constexpr Mat4 Identity() noexcept {
    return Mat4{Vec4{1.0f, 0.0f, 0.0f, 0.0f},
                Vec4{0.0f, 1.0f, 0.0f, 0.0f},
                Vec4{0.0f, 0.0f, 1.0f, 0.0f},
                Vec4{0.0f, 0.0f, 0.0f, 1.0f}};
  }
  static constexpr Mat4 Zero() noexcept {
    return Mat4{Vec4{0.0f, 0.0f, 0.0f, 0.0f},
                Vec4{0.0f, 0.0f, 0.0f, 0.0f},
                Vec4{0.0f, 0.0f, 0.0f, 0.0f},
                Vec4{0.0f, 0.0f, 0.0f, 0.0f}};
  }
};

// 布局纪律：编译期锁定 size/align（详设 §2.1；trivially-copyable/无指针成员
// 模式扫描归测试锚点 §8）
static_assert(sizeof(Mat3) == 36 && alignof(Mat3) == 4, "Mat3 layout is v1-frozen: 36B/4");
static_assert(sizeof(Mat4) == 64 && alignof(Mat4) == 16, "Mat4 layout is v1-frozen: 64B/16");

// ---- 私有设施（engine::math::detail，本头内闭；不进公共 API 面）-----------------

namespace detail {

// 列主序乘法核：结果列 = a · col（乘序约定见 Mul 文档）。仅供 Mul 复用，
// 不进 §2.3 公开函数集。
constexpr Vec4 MulCol4(Mat4 a, Vec4 col) noexcept {
  return Vec4{a.c0.x * col.x + a.c1.x * col.y + a.c2.x * col.z + a.c3.x * col.w,
              a.c0.y * col.x + a.c1.y * col.y + a.c2.y * col.z + a.c3.y * col.w,
              a.c0.z * col.x + a.c1.z * col.y + a.c2.z * col.z + a.c3.z * col.w,
              a.c0.w * col.x + a.c1.w * col.y + a.c2.w * col.z + a.c3.w * col.w};
}

constexpr Vec3 MulCol3(Mat3 a, Vec3 col) noexcept {
  return Vec3{a.c0.x * col.x + a.c1.x * col.y + a.c2.x * col.z,
              a.c0.y * col.x + a.c1.y * col.y + a.c2.y * col.z,
              a.c0.z * col.x + a.c1.z * col.y + a.c2.z * col.z};
}

} // namespace detail

// ---- §2.3 代数函数集（全部按值传递/返回，[Any]）--------------------------------

// 矩阵乘积，乘序文档化（列主序）：Mul(a, b) = a × b，即先施加 b 再施加 a；
// 结果第 j 列 = a · b 第 j 列（O(64) 次乘加，详设 §6）。NaN 透传。
constexpr Mat4 Mul(Mat4 a, Mat4 b) noexcept {
  return Mat4{detail::MulCol4(a, b.c0), detail::MulCol4(a, b.c1),
              detail::MulCol4(a, b.c2), detail::MulCol4(a, b.c3)};
}

// Mat3 同构重载（详设 §2.3）
constexpr Mat3 Mul(Mat3 a, Mat3 b) noexcept {
  return Mat3{detail::MulCol3(a, b.c0), detail::MulCol3(a, b.c1), detail::MulCol3(a, b.c2)};
}

// 变换点：含平移（隐式 w=1 齐次，详设 §2.3）。实现约定（文档化）：
// 齐次 w == 1（仿射世界矩阵主路径，Transform/Mul 合成下逐位精确保持）时跳过
// 透视除法（除以 1 逐位等价，跳过仅为省除法开销）；w != 1 时做透视除法
// （viewProj 投影/拾取路径）；w == 0 → ±inf/NaN 经 IEEE 透传（详设 §5）。
inline Vec3 MulPoint(Mat4 m, Vec3 p) noexcept {
  const float x = m.c0.x * p.x + m.c1.x * p.y + m.c2.x * p.z + m.c3.x;
  const float y = m.c0.y * p.x + m.c1.y * p.y + m.c2.y * p.z + m.c3.y;
  const float z = m.c0.z * p.x + m.c1.z * p.y + m.c2.z * p.z + m.c3.z;
  const float w = m.c0.w * p.x + m.c1.w * p.y + m.c2.w * p.z + m.c3.w;
  if (w != 1.0f) { // NaN 比较恒 false → 不触发除法、逐分量透传
    const float invW = 1.0f / w;
    return Vec3{x * invW, y * invW, z * invW};
  }
  return Vec3{x, y, z};
}

// 变换方向：不含平移（隐式 w=0 齐次，详设 §2.3）；不除 w。NaN 透传。
constexpr Vec3 MulVector(Mat4 m, Vec3 v) noexcept {
  return Vec3{m.c0.x * v.x + m.c1.x * v.y + m.c2.x * v.z,
              m.c0.y * v.x + m.c1.y * v.y + m.c2.y * v.z,
              m.c0.z * v.x + m.c1.z * v.y + m.c2.z * v.z};
}

// 转置（详设 §2.3）
constexpr Mat4 Transpose(Mat4 m) noexcept {
  return Mat4{Vec4{m.c0.x, m.c1.x, m.c2.x, m.c3.x},
              Vec4{m.c0.y, m.c1.y, m.c2.y, m.c3.y},
              Vec4{m.c0.z, m.c1.z, m.c2.z, m.c3.z},
              Vec4{m.c0.w, m.c1.w, m.c2.w, m.c3.w}};
}

constexpr Mat3 Transpose(Mat3 m) noexcept {
  return Mat3{Vec3{m.c0.x, m.c1.x, m.c2.x},
              Vec3{m.c0.y, m.c1.y, m.c2.y},
              Vec3{m.c0.z, m.c1.z, m.c2.z}};
}

// 逆矩阵（cofactor 展开，O(1) 常数阶，详设 §6/§9 叶内自决①）。
// 奇异语义 v1-frozen 唯一定义点：det == 0（阈值叶内自决②，见文件头）→
// 返回零矩阵 + MathInvalidOpInc(SingularInverse)（DEBUG 生效，不抛错不用
// 哨兵，父详设 §5）；调用方拿到零矩阵即"本帧跳过"语义（详设 §4.5）。
// NaN/inf 经 IEEE 透传（det=NaN 比较恒 false → 走求逆路径 → NaN 结果）。
inline Mat4 Inverse(Mat4 m) noexcept {
  // 行主序临时记号：aRc = M(row R, col C) = c[C] 的第 R 分量
  const float a00 = m.c0.x, a01 = m.c1.x, a02 = m.c2.x, a03 = m.c3.x;
  const float a10 = m.c0.y, a11 = m.c1.y, a12 = m.c2.y, a13 = m.c3.y;
  const float a20 = m.c0.z, a21 = m.c1.z, a22 = m.c2.z, a23 = m.c3.z;
  const float a30 = m.c0.w, a31 = m.c1.w, a32 = m.c2.w, a33 = m.c3.w;
  // 2×2 子行列式（cofactor 对）
  const float s0 = a00 * a11 - a10 * a01;
  const float s1 = a00 * a12 - a10 * a02;
  const float s2 = a00 * a13 - a10 * a03;
  const float s3 = a01 * a12 - a11 * a02;
  const float s4 = a01 * a13 - a11 * a03;
  const float s5 = a02 * a13 - a12 * a03;
  const float s6 = a20 * a31 - a30 * a21;
  const float s7 = a20 * a32 - a30 * a22;
  const float s8 = a20 * a33 - a30 * a23;
  const float s9 = a21 * a32 - a31 * a22;
  const float s10 = a21 * a33 - a31 * a23;
  const float s11 = a22 * a33 - a32 * a23;
  const float det = s0 * s11 - s1 * s10 + s2 * s9 + s3 * s8 - s4 * s7 + s5 * s6;
  if (det == 0.0f) { // 奇异判定阈值（叶内自决②，文件头注释）
    detail::MathInvalidOpInc(detail::InvalidOpKind::SingularInverse); // §5 DEBUG 失败链
    return Mat4::Zero(); // v1-frozen 失败返回值
  }
  const float invDet = 1.0f / det;
  // 伴随矩阵各元 × invDet。iRC 记号 = 伴随矩阵第 R 行第 C 列（行主序）；
  // M⁻¹ = adjM/det，且 adjM = cofactor 矩阵的转置——故 Mat4 列 C = 伴随行 C。
  // 16 元公式经 /tmp/gen_verify.py 从行列式定义生成并精确分数验证（464 项零失配）。
  // 行 0
  const float i00 = (a13 * s9 - a12 * s10 + a11 * s11) * invDet;
  const float i01 = (-a13 * s7 + a12 * s8 - a10 * s11) * invDet;
  const float i02 = (a13 * s6 - a11 * s8 + a10 * s10) * invDet;
  const float i03 = (-a12 * s6 + a11 * s7 - a10 * s9) * invDet;
  // 行 1
  const float i10 = (-a03 * s9 + a02 * s10 - a01 * s11) * invDet;
  const float i11 = (a03 * s7 - a02 * s8 + a00 * s11) * invDet;
  const float i12 = (-a03 * s6 + a01 * s8 - a00 * s10) * invDet;
  const float i13 = (a02 * s6 - a01 * s7 + a00 * s9) * invDet;
  // 行 2
  const float i20 = (a33 * s3 - a32 * s4 + a31 * s5) * invDet;
  const float i21 = (-a33 * s1 + a32 * s2 - a30 * s5) * invDet;
  const float i22 = (a33 * s0 - a31 * s2 + a30 * s4) * invDet;
  const float i23 = (-a32 * s0 + a31 * s1 - a30 * s3) * invDet;
  // 行 3
  const float i30 = (-a23 * s3 + a22 * s4 - a21 * s5) * invDet;
  const float i31 = (a23 * s1 - a22 * s2 + a20 * s5) * invDet;
  const float i32 = (-a23 * s0 + a21 * s2 - a20 * s4) * invDet;
  const float i33 = (a22 * s0 - a21 * s1 + a20 * s3) * invDet;
  return Mat4{Vec4{i00, i01, i02, i03}, Vec4{i10, i11, i12, i13},
              Vec4{i20, i21, i22, i23}, Vec4{i30, i31, i32, i33}};
}

// Mat3 同构（伴随/行列式法）：M⁻¹ 的三行 = (c1×c2, c2×c0, c0×c1)/det（行向量），
// 列主序构造须取各行分量重组为列（2026-11-30 主会话修正转置问题）；奇异语义同 Mat4。
inline Mat3 Inverse(Mat3 m) noexcept {
  const float det = Dot(m.c0, Cross(m.c1, m.c2));
  if (det == 0.0f) { // 奇异判定阈值（叶内自决②，文件头注释）
    detail::MathInvalidOpInc(detail::InvalidOpKind::SingularInverse); // §5 DEBUG 失败链
    return Mat3::Zero(); // v1-frozen 失败返回值
  }
  const float invDet = 1.0f / det;
  const Vec3 r0 = Scale(Cross(m.c1, m.c2), invDet); // M⁻¹ 行 0
  const Vec3 r1 = Scale(Cross(m.c2, m.c0), invDet); // 行 1
  const Vec3 r2 = Scale(Cross(m.c0, m.c1), invDet); // 行 2
  return Mat3{Vec3{r0.x, r1.x, r2.x}, Vec3{r0.y, r1.y, r2.y}, Vec3{r0.z, r1.z, r2.z}};
}

// ---- §2.4 投影与视图构造集（弧度制，[Any]）--------------------------------------
// 深度范围约定（实现文档化项，不冻结，详设 §2.4/§7）：OpenGL 风格 NDC z ∈ [-1,1]、
// 右手视图空间（相机看 -Z，w = -z_view）——与 frustum 叶子 FromMat4 提取法配对；
// 变更不影响布局冻结面，但须与渲染侧上传约定同步。

// 透视投影。前置条件 near>0、aspect>0、far>near（DEBUG 断言，详设 §2.4/§5；
// RELEASE 违约未定义）。参数名 nearZ/farZ 规避平台关键字惯例（签名类型不变）。
inline Mat4 Perspective(float fovy, float aspect, float nearZ, float farZ) noexcept {
  assert(nearZ > 0.0f && aspect > 0.0f && farZ > nearZ);
  const float f = 1.0f / std::tan(0.5f * fovy);
  return Mat4{Vec4{f / aspect, 0.0f, 0.0f, 0.0f},
              Vec4{0.0f, f, 0.0f, 0.0f},
              Vec4{0.0f, 0.0f, -(farZ + nearZ) / (farZ - nearZ), -1.0f},
              Vec4{0.0f, 0.0f, -2.0f * farZ * nearZ / (farZ - nearZ), 0.0f}};
}

// 正交投影（同上深度范围约定）。前置条件 r>l、t>b、far>near（DEBUG 断言）。
inline Mat4 Ortho(float l, float r, float b, float t, float nearZ, float farZ) noexcept {
  assert(r > l && t > b && farZ > nearZ);
  const float rl = 1.0f / (r - l);
  const float tb = 1.0f / (t - b);
  const float fn = 1.0f / (farZ - nearZ);
  return Mat4{Vec4{2.0f * rl, 0.0f, 0.0f, 0.0f},
              Vec4{0.0f, 2.0f * tb, 0.0f, 0.0f},
              Vec4{0.0f, 0.0f, -2.0f * fn, 0.0f},
              Vec4{-(r + l) * rl, -(t + b) * tb, -(farZ + nearZ) * fn, 1.0f}};
}

// 视图矩阵（右手系：相机看 -Z）。前置条件 up 非零且不平行于视线
// （DEBUG 断言，详设 §2.4/§5；RELEASE 违约未定义）。
inline Mat4 LookAt(Vec3 eye, Vec3 target, Vec3 up) noexcept {
  const Vec3 fwd = Normalize(Sub(target, eye)); // 视线方向
  assert(LengthSqr(up) > EPS * EPS);            // up 非零（阈值随 vec 叶 Normalize 口径）
  const Vec3 rightRaw = Cross(fwd, up);
  assert(LengthSqr(rightRaw) > EPS * EPS);      // up 不平行于视线
  const Vec3 right = Normalize(rightRaw);
  const Vec3 trueUp = Cross(right, fwd);
  return Mat4{Vec4{right.x, trueUp.x, -fwd.x, 0.0f},
              Vec4{right.y, trueUp.y, -fwd.y, 0.0f},
              Vec4{right.z, trueUp.z, -fwd.z, 0.0f},
              Vec4{-Dot(right, eye), -Dot(trueUp, eye), Dot(fwd, eye), 1.0f}};
}

// TRS 变换矩阵：平移在 c3（v1-frozen）。rotation 单位性信任 quat 叶子约定
// （RELEASE 不重复校验，详设 §2.4）；缩放可为负（镜像合法）。
constexpr Mat4 Transform(Vec3 translation, Quat rotation, Vec3 scale) noexcept {
  const Vec3 cx = Mul(rotation, Vec3{scale.x, 0.0f, 0.0f});
  const Vec3 cy = Mul(rotation, Vec3{0.0f, scale.y, 0.0f});
  const Vec3 cz = Mul(rotation, Vec3{0.0f, 0.0f, scale.z});
  return Mat4{Vec4{cx.x, cx.y, cx.z, 0.0f},
              Vec4{cy.x, cy.y, cy.z, 0.0f},
              Vec4{cz.x, cz.y, cz.z, 0.0f},
              Vec4{translation.x, translation.y, translation.z, 1.0f}};
}

// ---- §2.5 Quat↔Mat 转换（唯一定义点；quat 不反向提供）---------------------------
// Hamilton 约定与 quat 叶子 Mul(q, v) 一致（w=标量部）；Jolt 边界转换不在本叶子
// （归 Physics 封装层，详设 §2.5/父详设 §1.3）。

// Quat→Mat3 旋转矩阵（列主序三列）；信任输入单位性（RELEASE 不校验）。
constexpr Mat3 FromQuat3(Quat q) noexcept {
  const float xx = q.x * q.x;
  const float yy = q.y * q.y;
  const float zz = q.z * q.z;
  return Mat3{Vec3{1.0f - 2.0f * (yy + zz), 2.0f * (q.x * q.y + q.w * q.z),
                   2.0f * (q.x * q.z - q.w * q.y)},
              Vec3{2.0f * (q.x * q.y - q.w * q.z), 1.0f - 2.0f * (xx + zz),
                   2.0f * (q.y * q.z + q.w * q.x)},
              Vec3{2.0f * (q.x * q.z + q.w * q.y), 2.0f * (q.y * q.z - q.w * q.x),
                   1.0f - 2.0f * (xx + yy)}};
}

// Quat→Mat4：旋转部分构造，平移为零（详设 §2.5，单射精度 golden 锚点）。
constexpr Mat4 FromQuat(Quat q) noexcept {
  const Mat3 r = FromQuat3(q);
  return Mat4{Vec4{r.c0.x, r.c0.y, r.c0.z, 0.0f},
              Vec4{r.c1.x, r.c1.y, r.c1.z, 0.0f},
              Vec4{r.c2.x, r.c2.y, r.c2.z, 0.0f},
              Vec4{0.0f, 0.0f, 0.0f, 1.0f}};
}

// Mat3→Quat（Shepperd 迹分支法）。前置条件：旋转部分正交（DEBUG 断言，详设
// §2.5/§5；RELEASE 结果未定义）；NaN 输入经 AlmostEqual 比较恒 false → 断言
// 触发（DEBUG）/透传（RELEASE）。
inline Quat ToQuat3(Mat3 m) noexcept {
  assert(AlmostEqual(LengthSqr(m.c0), 1.0f) && AlmostEqual(LengthSqr(m.c1), 1.0f) &&
         AlmostEqual(LengthSqr(m.c2), 1.0f) && AlmostEqual(Dot(m.c0, m.c1), 0.0f) &&
         AlmostEqual(Dot(m.c1, m.c2), 0.0f) && AlmostEqual(Dot(m.c0, m.c2), 0.0f));
  const float m00 = m.c0.x;
  const float m11 = m.c1.y;
  const float m22 = m.c2.z;
  const float trace = m00 + m11 + m22;
  if (trace > 0.0f) {
    const float s = std::sqrt(trace + 1.0f) * 2.0f; // = 4w
    return Quat{(m.c1.z - m.c2.y) / s, (m.c2.x - m.c0.z) / s,
                (m.c0.y - m.c1.x) / s, 0.25f * s};
  }
  if (m00 > m11 && m00 > m22) {
    const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f; // = 4x
    return Quat{0.25f * s, (m.c1.x + m.c0.y) / s,
                (m.c2.x + m.c0.z) / s, (m.c1.z - m.c2.y) / s};
  }
  if (m11 > m22) {
    const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f; // = 4y
    return Quat{(m.c1.x + m.c0.y) / s, 0.25f * s,
                (m.c2.y + m.c1.z) / s, (m.c2.x - m.c0.z) / s};
  }
  const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f; // = 4z
  return Quat{(m.c2.x + m.c0.z) / s, (m.c2.y + m.c1.z) / s,
              0.25f * s, (m.c0.y - m.c1.x) / s};
}

// Mat4→Quat：提取旋转部分（左上 3×3）后走 ToQuat3（正交断言同上）。
inline Quat ToQuat(Mat4 m) noexcept {
  const Mat3 r{Vec3{m.c0.x, m.c0.y, m.c0.z},
               Vec3{m.c1.x, m.c1.y, m.c1.z},
               Vec3{m.c2.x, m.c2.y, m.c2.z}};
  return ToQuat3(r);
}

} // namespace engine::math
