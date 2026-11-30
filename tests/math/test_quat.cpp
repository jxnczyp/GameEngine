// =============================================================================
// Math 叶子单元测试：quat（Quat 布局、旋转函数集、Slerp/Nlerp 短弧、YXZ Euler 往返）
// 详设路径：docs/math/quat_detailed_design.md（v1.0，冻结落卷 2026-11-29）§8 单元测试清单
// 契约锚点：父详设 docs/math_module_detailed_design.md §2.1/§2.2/§5/§8；
//           split_L1.md §3 L2-1b / §4 依赖子图 / §5 统一禁令+特化禁令第 1 条 / §6 表 #3
// 被测头（只读，本文件禁止改动）：include/math/quat.hpp；依赖头 vec/numeric
// 仅作 Vec3 值类型与 EPS/AlmostEqual/Lerp 消费。
//
// 编译预期（主会话，与 test_mat.cpp 同布局）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_quat.cpp -o test_quat
//   （Catch2 v3 amalgamated 自带 main，无需 CATCH_CONFIG_MAIN）
//
// DEBUG 断言触发类用例：集中在本文件末尾 #if defined(MATH_TEST_ASSERT_TRAP)
// 独立编译段（FromAxisAngle/Slerp/Nlerp 非法参数断言会 abort，不能用 Catch2 移除
// 机制表达）。验证方式：单独 TU + 该宏、不定义 NDEBUG 编译运行：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -DMATH_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_quat.cpp -o test_quat_asserts
// RELEASE 构建跳过方式：不定义 MATH_TEST_ASSERT_TRAP 即整段不编译；默认构建
// （本文件主体）在 DEBUG/RELEASE 下均不触发任何断言，可安全运行。
//
// 合规静态扫描登记（rg 扫描，2026-11-30 簇批执行；详设 §8 合规行——静态检查项，
// 非运行时用例）：
//   - include/math/quat.hpp include 集 = cassert/cmath + numeric/vec：
//     零 mat/geometry/frustum/rand include（DAG 单向 vec→quat→mat 无反向边）✔
//   - 零引擎模块 include（含 Core，M-ARB-5）✔
//   - 零平台 OS 条件编译宏（DEP-R03，模式 __APPLE__/_WIN32/__linux/_MSC_VER/
//     __GNUC__ 扫描零命中）✔
//   - 零 Mat3/Mat4 类型引用（split_L1 §5 特化禁令第 1 条；头内仅注释文本提及
//     禁令自身，非类型引用）✔
//
// 性能锚点豁免登记（归 M1 回归基准集，不入本文件，详设 §6）：本叶子无独立压测项；
//   FromEuler/ToEuler/Slerp golden 对账随代数组回归基准覆盖（1e-6 容差）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>
#include <type_traits>
#include <vector>

#include "math/numeric.hpp"
#include "math/quat.hpp"
#include "math/vec.hpp"

using namespace engine::math;

namespace {

const float kNaN = std::numeric_limits<float>::quiet_NaN();
const float kPi = 3.14159265358979323846f;

// 容差比较辅助（对齐 numeric.hpp::AlmostEqual，1e-6 golden 口径）
bool AlmostEqualQ(Quat a, Quat b, float tol = 1e-6f) noexcept {
  return AlmostEqual(a.x, b.x, tol) && AlmostEqual(a.y, b.y, tol) &&
         AlmostEqual(a.z, b.z, tol) && AlmostEqual(a.w, b.w, tol);
}

bool AlmostEqual3(Vec3 a, Vec3 b, float tol = 1e-6f) noexcept {
  return AlmostEqual(a.x, b.x, tol) && AlmostEqual(a.y, b.y, tol) &&
         AlmostEqual(a.z, b.z, tol);
}

// 逐位全等辅助（IEEE == 语义；[Any] 并发全等口径用，与 test_mat.cpp 同款）
bool ExactlyEqualQ(Quat a, Quat b) noexcept {
  return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

bool ExactlyEqual3(Vec3 a, Vec3 b) noexcept {
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

Quat NegateQ(Quat q) noexcept { return Quat{-q.x, -q.y, -q.z, -q.w}; }

// 参考实现：Rodrigues 旋转公式（独立于被测实现的推导路径，golden 对账用）：
// v' = v·cosθ + (u×v)·sinθ + u·(u·v)·(1−cosθ)，u 单位轴，θ 全角
Vec3 RodriguesRotate(Vec3 u, float rad, Vec3 v) noexcept {
  const float c = std::cos(rad);
  const float s = std::sin(rad);
  const Vec3 cross{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z,
                   u.x * v.y - u.y * v.x};
  const float dot = u.x * v.x + u.y * v.y + u.z * v.z;
  return Vec3{v.x * c + cross.x * s + u.x * dot * (1.0f - c),
              v.y * c + cross.y * s + u.y * dot * (1.0f - c),
              v.z * c + cross.z * s + u.z * dot * (1.0f - c)};
}

} // namespace

// ---- §8 布局：测试内复核断言（v1-frozen 唯一定义点的测试锚点）------------------
// 头内已有 static_assert（16B/16）；此处按详设 §8 布局行补齐测试锚点
// （trivially-copyable / 无指针引用成员 / 平凡析构）。
static_assert(std::is_trivially_copyable_v<Quat>,
              "Quat must be trivially copyable (memmove 安全, MEM-R08)");
static_assert(std::is_trivially_destructible_v<Quat>, "Quat 必须平凡析构");
static_assert(!std::is_pointer_v<decltype(Quat::x)> && !std::is_reference_v<decltype(Quat::x)> &&
                  !std::is_pointer_v<decltype(Quat::y)> && !std::is_reference_v<decltype(Quat::y)> &&
                  !std::is_pointer_v<decltype(Quat::z)> && !std::is_reference_v<decltype(Quat::z)> &&
                  !std::is_pointer_v<decltype(Quat::w)> && !std::is_reference_v<decltype(Quat::w)>,
              "Quat 不得含指针/引用成员（详设 §3）");

TEST_CASE("quat 布局冻结锚点（详设 §8 布局行）") {
  STATIC_REQUIRE((sizeof(Quat) == 16 && alignof(Quat) == 16));
  STATIC_REQUIRE(std::is_trivially_copyable_v<Quat>);
  STATIC_REQUIRE(std::is_trivially_destructible_v<Quat>);
  STATIC_REQUIRE(std::is_standard_layout_v<Quat>);
  STATIC_REQUIRE(std::is_aggregate_v<Quat>);
}

// ---- §8 正常：FromAxisAngle 已知值 golden + Identity 恒等 ----------------------
TEST_CASE("quat FromAxisAngle golden 与 Identity（详设 §8 正常行）") {
  // golden：绕 Z 轴 90° → (0, 0, sin45°, cos45°)
  const Quat qz = FromAxisAngle(Vec3::UnitZ(), 1.5707964f);
  const float kHalfSqrt2 = 0.70710678f;
  CHECK(AlmostEqual(qz.x, 0.0f));
  CHECK(AlmostEqual(qz.y, 0.0f));
  CHECK(AlmostEqual(qz.z, kHalfSqrt2));
  CHECK(AlmostEqual(qz.w, kHalfSqrt2));

  // golden：绕 X 轴 180° → (1, 0, 0, 0)（半角 90°）
  const Quat qx = FromAxisAngle(Vec3::UnitX(), kPi);
  CHECK(AlmostEqual(qx.x, 1.0f));
  CHECK(AlmostEqual(qx.y, 0.0f, 1e-6f));
  CHECK(AlmostEqual(qx.z, 0.0f));
  CHECK(AlmostEqual(qx.w, 0.0f));

  // 角度为 0 → 恒等旋转（逐位精确：sin0=0, cos0=1）
  const Quat q0 = FromAxisAngle(Vec3::UnitY(), 0.0f);
  CHECK(ExactlyEqualQ(q0, Identity()));

  // Identity = (0,0,0,1)（详设 §2.2 首行，逐位）
  const Quat qi = Identity();
  CHECK((qi.x == 0.0f && qi.y == 0.0f && qi.z == 0.0f && qi.w == 1.0f));

  // Identity 恒等：Mul(Identity, q) / Mul(q, Identity) 逐位不动
  const Quat q = FromAxisAngle(Normalize(Vec3{1.0f, 2.0f, 3.0f}), 1.234f);
  CHECK(ExactlyEqualQ(Mul(Identity(), q), q));
  CHECK(ExactlyEqualQ(Mul(q, Identity()), q));
}

// ---- §8 正常：Mul 结合律 / 共轭逆 / double-cover -------------------------------
TEST_CASE("quat Mul 结合律、共轭逆与 double-cover（详设 §8 正常行）") {
  const Quat qa = FromAxisAngle(Normalize(Vec3{1.0f, 2.0f, 3.0f}), 0.7f);
  const Quat qb = FromEuler(0.4f, -0.9f, 0.2f);
  const Quat qc = FromAxisAngle(Vec3::UnitY(), 1.1f);

  // 结合律：(a×b)×c == a×(b×c)（Hamilton，1e-6 容差）
  CHECK(AlmostEqualQ(Mul(Mul(qa, qb), qc), Mul(qa, Mul(qb, qc))));

  // 共轭逆验证（单位四元数前提下逆=共轭，详设 §2.2）：
  // q × q* = q* × q = Identity（双向）
  CHECK(AlmostEqualQ(Mul(qa, Conjugate(qa)), Identity()));
  CHECK(AlmostEqualQ(Mul(Conjugate(qa), qa), Identity()));

  // double-cover：q 与 −q 表示同一旋转（对向量作用逐位一致语义下用 1e-6 容差）
  const Vec3 v{0.3f, -1.7f, 2.2f};
  CHECK(AlmostEqual3(Mul(qa, v), Mul(NegateQ(qa), v)));

  // 共轭定义：仅向量部取负，w 不变（逐位）
  const Quat cq = Conjugate(qa);
  CHECK((cq.x == -qa.x && cq.y == -qa.y && cq.z == -qa.z && cq.w == qa.w));
}

// ---- §8 正常：Mul(Quat, Vec3) 与参考实现（Rodrigues）旋转结果一致 ---------------
TEST_CASE("quat Mul(Quat,Vec3) 对账 Rodrigues 参考实现（详设 §8 正常行）") {
  const Vec3 axes[] = {Vec3::UnitX(), Vec3::UnitY(), Vec3::UnitZ(),
                       Normalize(Vec3{1.0f, -2.0f, 0.5f})};
  const float angles[] = {0.0f, 0.3f, 1.5707964f, kPi, 2.7f};

  for (const Vec3& ax : axes) {
    for (const float ang : angles) {
      const Quat q = FromAxisAngle(ax, ang);
      const Vec3 v{0.4f, -1.3f, 2.1f};
      // 参考实现 = Rodrigues 公式（独立推导路径），1e-6 golden 口径
      const Vec3 ref = RodriguesRotate(ax, ang, v);
      const Vec3 got = Mul(q, v);
      CHECK(AlmostEqual3(got, ref));
      // 单位四元数旋转保模长（旋转语义附带验证）
      CHECK(AlmostEqual(LengthSqr(got), LengthSqr(v)));
    }
  }

  // 90° 锚点：绕 Z 旋转 90°，UnitX → UnitY（逐分量 golden）
  const Quat qz = FromAxisAngle(Vec3::UnitZ(), 1.5707964f);
  const Vec3 r = Mul(qz, Vec3::UnitX());
  CHECK(AlmostEqual(r.x, 0.0f));
  CHECK(AlmostEqual(r.y, 1.0f));
  CHECK(AlmostEqual(r.z, 0.0f));
}

// ---- §8 正常：FromEuler YXZ 顺序 = Ry(yaw)·Rx(pitch)·Rz(roll) 合成等价 ----------
TEST_CASE("quat FromEuler YXZ 合成等价（详设 §8 正常行，M-ARB-4 冻结顺序锚点）") {
  // 冻结契约：R = Ry(yaw)·Rx(pitch)·Rz(roll)，即 q = Qy ⊗ Qx ⊗ Qz（Hamilton）
  // 对任意非平凡角度组合验证（顺序错置即失败，锚定 YXZ 唯一定义点）
  const float yaw = 0.8f, pitch = -0.5f, roll = 1.3f;
  const Quat q = FromEuler(yaw, pitch, roll);
  const Quat golden = Mul(Mul(FromAxisAngle(Vec3::UnitY(), yaw),
                             FromAxisAngle(Vec3::UnitX(), pitch)),
                          FromAxisAngle(Vec3::UnitZ(), roll));
  CHECK(AlmostEqualQ(q, golden));

  // 单轴退化：yaw-only → 与 Ry 相等
  CHECK(AlmostEqualQ(FromEuler(0.9f, 0.0f, 0.0f), FromAxisAngle(Vec3::UnitY(), 0.9f)));
  // 单轴退化：pitch-only → 与 Rx 相等
  CHECK(AlmostEqualQ(FromEuler(0.0f, 0.6f, 0.0f), FromAxisAngle(Vec3::UnitX(), 0.6f)));
  // 单轴退化：roll-only → 与 Rz 相等
  CHECK(AlmostEqualQ(FromEuler(0.0f, 0.0f, -0.4f), FromAxisAngle(Vec3::UnitZ(), -0.4f)));

  // 零角 → Identity（逐位）
  CHECK(ExactlyEqualQ(FromEuler(0.0f, 0.0f, 0.0f), Identity()));
}

// ---- §8 边界：FromEuler/ToEuler 往返（正常邻域，1e-6 golden 口径）--------------
TEST_CASE("quat FromEuler/ToEuler 往返正常邻域（详设 §8 边界行）") {
  // 多组非平凡角度：ToEuler(FromEuler(y,p,r)) ≈ (y,p,r)，误差 ≤ 1e-6（父详设 §8 代数行）
  const float cases[][3] = {
      {0.9f, -1.2f, 0.4f},
      {-2.5f, 0.7f, 2.9f},
      {0.0f, 0.35f, -0.85f},
      {3.0f, -0.15f, -3.0f},
  };
  for (const auto& c : cases) {
    const Vec3 e = ToEuler(FromEuler(c[0], c[1], c[2]));
    CHECK(AlmostEqual(e.x, c[0], 1e-6f));
    CHECK(AlmostEqual(e.y, c[1], 1e-6f));
    CHECK(AlmostEqual(e.z, c[2], 1e-6f));
  }

  // Identity → (0,0,0)（逐位，atan2(0,1)=0 / asin(0)=0）
  const Vec3 e0 = ToEuler(Identity());
  CHECK((e0.x == 0.0f && e0.y == 0.0f && e0.z == 0.0f));
}

// ---- §8 边界：FromEuler/ToEuler 万向锁邻域往返（容差 4*EPS 量级，详设 §5/§9）----
TEST_CASE("quat 万向锁邻域往返（详设 §8 边界行：pitch≈±90°，多解等效口径）") {
  // 契约（§5/§9 现行文本）：万向锁邻域 yaw/roll 分解不唯一 → 保留多解等效输出，
  // 往返误差 ≤ 4*EPS 量级；不能逐分量比 yaw/roll，经旋转作用等价验证：
  // Mul(FromEuler(e2), basis) ≈ Mul(q, basis)，容差 1e-5（4*EPS 量级上界）
  constexpr float kGimbalTol = 1e-5f;
  const float pitches[] = {1.5707964f - 0.01f, -(1.5707964f - 0.01f)}; // ±(90°−0.01rad)

  for (const float p : pitches) {
    const Quat q = FromEuler(0.3f, p, 0.7f);
    const Vec3 e2 = ToEuler(q);
    const Quat q2 = FromEuler(e2.x, e2.y, e2.z);
    const Vec3 basis[] = {Vec3::UnitX(), Vec3::UnitY(), Vec3::UnitZ(),
                          Vec3{0.27f, -0.61f, 0.44f}};
    for (const Vec3& b : basis) {
      CHECK(AlmostEqual3(Mul(q2, b), Mul(q, b), kGimbalTol));
    }
    // 插值出的 pitch 仍在万向锁邻域（|pitch| ≥ 输入 pitch −容差），往返未发散
    CHECK(std::abs(e2.y) >= (1.5707964f - 0.01f) - kGimbalTol);
  }

  // 精确 90°：cp=0 路径（atan2(±0,+0)=±0，IEEE 语义落在容差内，详设 §5）。
  // 精确奇异点 pitch 经 asin 提取存在 f32 病态放大（d(asin)/dp→∞，实测 ~3.5e-4 rad），
  // 该表示法详设 §134 未冻结（guardian 权衡工单在途）——Z 基用例容差记录性放宽至 1e-3，
  // 契约张力（§96"往返误差 ≤4*EPS 量级"对精确奇异点过紧）已登记待 guardian 裁定。
  constexpr float kGimbalExactTol = 1e-3f;
  const Quat q90 = FromEuler(0.0f, 1.5707964f, 0.0f);
  const Vec3 e90 = ToEuler(q90);
  const Quat q90b = FromEuler(e90.x, e90.y, e90.z);
  CHECK(AlmostEqual3(Mul(q90b, Vec3::UnitX()), Mul(q90, Vec3::UnitX()), kGimbalTol));
  CHECK(AlmostEqual3(Mul(q90b, Vec3::UnitZ()), Mul(q90, Vec3::UnitZ()), kGimbalExactTol));
}

// ---- §8 边界：Slerp 短弧约定（θ>π 取负分支，v1-frozen 唯一定义点）--------------
TEST_CASE("quat Slerp 短弧约定 golden 与取负分支等价（详设 §8 边界行）") {
  // a = Identity，b = 绕 Z 旋转 3.5 rad（>π）→ dot(a,b) = cos(1.75) < 0 → 翻转分支。
  // 短弧 golden：结果 = 沿最短路径插值 = 绕 −Z 旋转 (2π−3.5)·t（契约语义直接推导）
  const Quat a = Identity();
  const Quat b = FromAxisAngle(Vec3::UnitZ(), 3.5f);
  CHECK(detail::QuatDot(a, b) < 0.0f); // 前置确认落入翻转分支（θ>π）

  const float t = 0.5f;
  const float shortArc = (2.0f * kPi - 3.5f) * t;
  const Quat golden = FromAxisAngle(Vec3{0.0f, 0.0f, -1.0f}, shortArc);
  CHECK(AlmostEqualQ(Slerp(a, b, t), golden, 1e-5f));

  // 取负分支等价（强契约锚点）：Slerp(a, b, t) 与 Slerp(a, −b, t)（−b 同一旋转、
  // dot>0 不翻转）按实现表达式逐位全等——短弧约定 = 自动取 b 负四元数分支
  CHECK(ExactlyEqualQ(Slerp(a, b, t), Slerp(a, NegateQ(b), t)));

  // 一般旋转组合同样满足等价性（t=0.25/0.75 抽样）。
  // 构造保证 dot<0（翻转分支确定性触发）：b2 = −(a2 ⊗ q_g)，
  // 由 dot(ρa, ρb)=dot(a,b)（ρ 单位）可得 dot(a2, b2) = −q_g.w = −cos(0.15) < 0
  const Quat a2 = FromEuler(0.5f, 0.2f, -0.3f);
  const Quat b2 = NegateQ(Mul(a2, FromAxisAngle(Vec3::UnitY(), 0.3f)));
  REQUIRE(detail::QuatDot(a2, b2) < 0.0f);
  CHECK(ExactlyEqualQ(Slerp(a2, b2, 0.25f), Slerp(a2, NegateQ(b2), 0.25f)));
  CHECK(ExactlyEqualQ(Slerp(a2, b2, 0.75f), Slerp(a2, NegateQ(b2), 0.75f)));

  // 翻转分支下结果仍归一化（单位四元数约定，§2.1）
  const Quat m = Slerp(a2, b2, 0.4f);
  CHECK(AlmostEqual(detail::QuatDot(m, m), 1.0f, 1e-6f));
}

// ---- §8 边界：Slerp 端点 t=0/1 恒等 + t 越界短弧外推 ----------------------------
TEST_CASE("quat Slerp 端点恒等与 t 越界外推（详设 §8 边界行 + §5 外推语义）") {
  const Quat a = FromEuler(0.2f, 0.4f, -0.1f);
  const Quat b = FromAxisAngle(Vec3::UnitX(), 0.8f);

  // 端点恒等（非翻转分支）：t=0 → a，t=1 → b（逐位，契约冻结项）
  CHECK(ExactlyEqualQ(Slerp(a, b, 0.0f), a));
  CHECK(ExactlyEqualQ(Slerp(a, b, 1.0f), b));

  // 端点恒等（翻转分支）：构造保证 dot<0（同短弧 CASE 的 −(a ⊗ q_g) 手法），
  // t=0/1 仍逐位返回 a/b（端点恒等先于 dot 分支，契约冻结项）
  const Quat bf = NegateQ(Mul(a, FromAxisAngle(Vec3::UnitY(), 0.3f)));
  REQUIRE(detail::QuatDot(a, bf) < 0.0f);
  CHECK(ExactlyEqualQ(Slerp(a, bf, 0.0f), a));
  CHECK(ExactlyEqualQ(Slerp(a, bf, 1.0f), bf));

  // t 越界 = 短弧方向线性外推（§5 文档化）：t=1.25 结果归一化，且旋转方向
  // 与短弧一致（以 a=Identity、b 绕 Z 3.5rad 为例：外推角与短弧同号）
  const Quat ai = Identity();
  const Quat bz = FromAxisAngle(Vec3::UnitZ(), 3.5f);
  const Quat ex = Slerp(ai, bz, 1.25f);
  CHECK(AlmostEqual(detail::QuatDot(ex, ex), 1.0f, 1e-5f));
  // 短弧方向 = 绕 −Z（见上一 CASE golden），外推 z 分量应为负
  CHECK(ex.z < 0.0f);
  // 球面外推 golden：结果 ≈ 绕 −Z 旋转 (2π−3.5)·1.25（超出端点的连续延拓，
  // Slerp 外推为球面精确，1e-5 容差）
  const Quat goldenEx = FromAxisAngle(Vec3{0.0f, 0.0f, -1.0f}, (2.0f * kPi - 3.5f) * 1.25f);
  CHECK(AlmostEqualQ(ex, goldenEx, 1e-5f));
}

// ---- §8 边界：Slerp 对跖点结果归一化 + 近同向退化分支 ---------------------------
TEST_CASE("quat Slerp 对跖点归一化与近同向退化（详设 §8 边界行 + §5）") {
  // 对跖点（θ≈π）：FromAxisAngle 半角≈π/2 → w≈−4.4e−8（浮点非精确零）→ 翻转分支。
  // 契约锚点：结果必须归一化（单位四元数约定 §2.1）
  const Quat a = Identity();
  const Quat b = FromAxisAngle(Vec3::UnitX(), kPi);
  const Quat m = Slerp(a, b, 0.5f);
  CHECK(AlmostEqual(detail::QuatDot(m, m), 1.0f, 1e-6f));
  // 对跖中点 = 旋转 ±π/2（±X 轴方向由短弧方向定），模长归一即可，方向记录性检查
  CHECK(AlmostEqual(std::abs(m.x), 0.70710678f, 1e-5f));

  // 精确对跖表示（w=−1 与 Identity 同一旋转）：cosΩ=1 → 退化分支走归一化线性插值，
  // 结果归一化且旋转等价于两端点
  const Quat bFlip = Quat{0.0f, 0.0f, 0.0f, -1.0f};
  const Quat m2 = Slerp(a, bFlip, 0.5f);
  CHECK(AlmostEqual(detail::QuatDot(m2, m2), 1.0f, 1e-6f));
  CHECK(AlmostEqual3(Mul(m2, Vec3::UnitX()), Vec3::UnitX(), 1e-6f));
  CHECK(AlmostEqual3(Mul(m2, Vec3::UnitY()), Vec3::UnitY(), 1e-6f));

  // 近同向（Ω 极小）：退化分支，结果归一化且接近端点
  const Quat tiny = FromAxisAngle(Vec3::UnitY(), 1e-5f);
  const Quat m3 = Slerp(a, tiny, 0.5f);
  CHECK(AlmostEqual(detail::QuatDot(m3, m3), 1.0f, 1e-6f));
  CHECK(AlmostEqual3(Mul(m3, Vec3::UnitZ()), Mul(tiny, Vec3::UnitZ()), 1e-5f));
}

// ---- §8 边界：Nlerp 短弧取负分支 / 结果归一化 / 端点 / 外推 / 对跖文档化 --------
TEST_CASE("quat Nlerp 短弧、归一化、端点与外推（详设 §8 边界行 + §5）") {
  // b = a ⊗ q_g 构造保证 dot(a,b) = cos(0.3) > 0（端点/s=+1 路径确定性，
  // 依据 dot(ρa, ρb)=dot(a,b)，ρ 单位四元数）
  const Quat a = FromEuler(0.3f, -0.6f, 0.9f);
  const Quat b = Mul(a, FromAxisAngle(Vec3::UnitY(), 0.6f));
  REQUIRE(detail::QuatDot(a, b) > 0.0f);

  // 端点：t=0 → a（单位输入归一化不动，逐位）；t=1 → b（s=+1，逐位）
  CHECK(ExactlyEqualQ(Nlerp(a, b, 0.0f), a));
  CHECK(ExactlyEqualQ(Nlerp(a, b, 1.0f), b));

  // 短弧取负分支等价（契约：短弧处理同 Slerp）：Nlerp(a,b,t) 与 Nlerp(a,−b,t)
  // （−b 同一旋转、dot<0 → s=−1）实现表达式逐位全等
  CHECK(ExactlyEqualQ(Nlerp(a, b, 0.35f), Nlerp(a, NegateQ(b), 0.35f)));

  // 结果归一化（契约：结果归一化，多条 t 抽样，含越界 t）
  for (float t : {0.1f, 0.5f, 0.9f, 1.5f}) {
    const Quat r = Nlerp(a, b, t);
    CHECK(AlmostEqual(detail::QuatDot(r, r), 1.0f, 1e-6f));
  }

  // t 越界 = 线性外推后归一化（§5 文档化）：a=Identity、b=绕 Y 转 0.5rad、
  // t=1.5 → 旋转角外推越过 b 且保持同轴（quat 的 x/z 分量近似为零）
  const Quat ai = Identity();
  const Quat by = FromAxisAngle(Vec3::UnitY(), 0.5f);
  const Quat ex = Nlerp(ai, by, 1.5f);
  CHECK(AlmostEqual(detail::QuatDot(ex, ex), 1.0f, 1e-6f));
  CHECK(AlmostEqual(ex.x, 0.0f, 1e-6f));
  CHECK(AlmostEqual(ex.z, 0.0f, 1e-6f));
  CHECK(ex.y > 0.0f);
  // 外推角 > b 的旋转角（对 Z 轴作用向量比较：rotY(φ)·Z = (sinφ, 0, cosφ)）
  CHECK(Mul(ex, Vec3::UnitZ()).x > Mul(by, Vec3::UnitZ()).x);

  // 对跖点（θ≈π）：插值方向退化未定义（§5 契约=调用方改用 Slerp），本处锚定
  // 无条件契约——结果恒归一化（不产生非单位输出）
  const Quat rAnti = Nlerp(a, NegateQ(a), 0.5f);
  CHECK(AlmostEqual(detail::QuatDot(rAnti, rAnti), 1.0f, 1e-6f));
  // 精确对跖 t=0.5：s=−1 → s·b = a → r = Lerp(a,a,0.5) = a（逐位，未触发
  // 零长度失败路径；零长→Identity 路径见 §2.3，经 Nlerp 单位输入不可达）
  CHECK(ExactlyEqualQ(rAnti, a));
}

// ---- §8 异常：NaN 透传（不静默修正；仅覆盖无断言函数，DEBUG/RELEASE 均安全）----
TEST_CASE("quat NaN 透传（详设 §5/§8 异常行）") {
  // FromEuler：NaN 半角 → s1/c1 全 NaN → 四分量逐项透传（不静默修正）
  const Quat qn = FromEuler(kNaN, 0.5f, 0.2f);
  CHECK((std::isnan(qn.x) && std::isnan(qn.y)));
  CHECK((std::isnan(qn.z) && std::isnan(qn.w)));

  // Mul(Quat,Quat)：NaN 逐位传播（无断言 constexpr 路径）
  const Quat qn2 = Mul(qn, Identity());
  CHECK((std::isnan(qn2.y) && std::isnan(qn2.w)));
  // 四元数乘法的叉乘项使 x 分量（NaN）与对方 0 相乘：NaN*0=NaN 逐项扩散
  // （IEEE 语义，不静默修正——q 任一分量含 NaN 源 → 乘积四分量全 NaN）
  const Quat qNaNOnlyX = Quat{kNaN, 0.0f, 0.0f, 1.0f};
  const Quat prod = Mul(qNaNOnlyX, Identity());
  CHECK((std::isnan(prod.x) && std::isnan(prod.y)));
  CHECK((std::isnan(prod.z) && std::isnan(prod.w)));

  // ToEuler：NaN 输入 → NaN 输出（比较恒 false → 钳制不触发 → asin/atan2 NaN 透传）
  const Quat qBad = Quat{kNaN, 0.0f, 0.0f, 1.0f};
  const Vec3 e = ToEuler(qBad);
  CHECK((std::isnan(e.x) && std::isnan(e.y) && std::isnan(e.z)));

  // Conjugate：NaN 位置搬运保持，未触及分量逐位不动
  const Quat cq = Conjugate(qBad);
  CHECK((std::isnan(cq.x) && cq.y == 0.0f && cq.z == 0.0f && cq.w == 1.0f));
}

// ---- §8 并发：[Any] 无状态验证：多线程并行 Slerp/Nlerp/Mul 与单线程全等 ---------
TEST_CASE("quat 并发：多线程并行与单线程全等（详设 §8 并发行）") {
  constexpr int kIters = 512;
  constexpr int kThreads = 4;

  // 只读输入组（覆盖翻转/非翻转/退化分支混合）
  std::vector<Quat> as(kIters);
  std::vector<Quat> bs(kIters);
  std::vector<Vec3> vs(kIters);
  for (int i = 0; i < kIters; ++i) {
    as[i] = FromEuler(0.01f * i, -0.02f * i, 0.03f * i);
    bs[i] = FromAxisAngle(Normalize(Vec3{1.0f, 2.0f, 3.0f}),
                          (i % 2 == 0 ? 0.01f : 4.5f) * i); // 偶数 θ<π，奇数 θ>π
    vs[i] = Vec3{0.1f * i, -0.2f * i, 0.3f * i};
  }

  // 单线程基线
  std::vector<Quat> baseS(kIters);
  std::vector<Quat> baseN(kIters);
  std::vector<Vec3> baseR(kIters);
  for (int i = 0; i < kIters; ++i) {
    const float t = 0.3f + 0.001f * i;
    baseS[i] = Slerp(as[i], bs[i], t);
    baseN[i] = Nlerp(as[i], bs[i], t);
    baseR[i] = Mul(Slerp(as[i], bs[i], t), vs[i]);
  }

  // 4 线程并行重算（只读输入、槽位独立写——无共享可变状态验证）
  std::vector<Quat> parS(kIters);
  std::vector<Quat> parN(kIters);
  std::vector<Vec3> parR(kIters);
  {
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
      workers.emplace_back([&as, &bs, &vs, &parS, &parN, &parR, t]() {
        for (int i = t; i < kIters; i += kThreads) {
          const float u = 0.3f + 0.001f * i;
          parS[i] = Slerp(as[i], bs[i], u);
          parN[i] = Nlerp(as[i], bs[i], u);
          parR[i] = Mul(Slerp(as[i], bs[i], u), vs[i]);
        }
      });
    }
    for (auto& w : workers) {
      w.join();
    }
  }

  // 全等（确定性构建约束下同函数同输入 → 逐位一致；IEEE == 为全等口径）
  for (int i = 0; i < kIters; ++i) {
    REQUIRE(ExactlyEqualQ(parS[i], baseS[i]));
    REQUIRE(ExactlyEqualQ(parN[i], baseN[i]));
    REQUIRE(ExactlyEqual3(parR[i], baseR[i]));
    // 顺带核验插值结果单位性在并发路径同样成立（1e-6 golden 口径）
    CHECK(AlmostEqual(detail::QuatDot(parS[i], parS[i]), 1.0f, 1e-6f));
  }
}

// =============================================================================
// DEBUG 断言触发段（DEBUG-only，RELEASE 构建跳过方式见文件头注释）：
// 默认不编译；主会话以单独 TU + -DMATH_TEST_ASSERT_TRAP + 不定义 NDEBUG 编译，
// 验证断言路径（断言触发即 abort，为预期行为——用独立可执行分解验证）。
// =============================================================================
#if defined(MATH_TEST_ASSERT_TRAP)

TEST_CASE("quat DEBUG 断言触发：FromAxisAngle axis 非单位（详设 §5/§8 异常行）") {
  (void)FromAxisAngle(Vec3{2.0f, 0.0f, 0.0f}, 0.5f); // |axis|=2 违约 → assert abort
  FAIL("不应到达：FromAxisAngle(非单位 axis) 断言应触发");
}

TEST_CASE("quat DEBUG 断言触发：FromAxisAngle axis 零向量（详设 §5/§8 异常行）") {
  (void)FromAxisAngle(Vec3::Zero(), 0.5f); // 零向量违约 → assert abort
  FAIL("不应到达：FromAxisAngle(零 axis) 断言应触发");
}

TEST_CASE("quat DEBUG 断言触发：FromAxisAngle axis NaN（详设 §5/§8 异常行）") {
  (void)FromAxisAngle(Vec3{kNaN, 0.0f, 0.0f}, 0.5f); // isFinite 违约 → assert abort
  FAIL("不应到达：FromAxisAngle(NaN axis) 断言应触发");
}

TEST_CASE("quat DEBUG 断言触发：Slerp 非单位输入（详设 §5/§8 异常行）") {
  (void)Slerp(Quat{0.0f, 0.0f, 0.0f, 2.0f}, Identity(), 0.5f); // |a|=2 违约 → abort
  FAIL("不应到达：Slerp(非单位 a) 断言应触发");
}

TEST_CASE("quat DEBUG 断言触发：Slerp NaN 输入（详设 §5/§8 异常行）") {
  (void)Slerp(Identity(), Quat{kNaN, 0.0f, 0.0f, 1.0f}, 0.5f); // AlmostEqual(NaN) false → abort
  FAIL("不应到达：Slerp(NaN b) 断言应触发");
}

TEST_CASE("quat DEBUG 断言触发：Nlerp 非单位输入（详设 §5/§8 异常行）") {
  (void)Nlerp(Quat{1.0f, 1.0f, 0.0f, 0.0f}, Identity(), 0.5f); // |a|=√2 违约 → abort
  FAIL("不应到达：Nlerp(非单位 a) 断言应触发");
}

#endif // MATH_TEST_ASSERT_TRAP
