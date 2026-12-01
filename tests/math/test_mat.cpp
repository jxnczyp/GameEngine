// =============================================================================
// Math 叶子单元测试：mat（Mat3/Mat4 布局、代数函数集、投影构造、Quat↔Mat 转换）
// 详设路径：docs/math/mat_detailed_design.md（v1.0，冻结落卷 2026-11-29）§8 单元测试清单
// 契约锚点：父详设 docs/math_module_detailed_design.md §2/§5/§8；
//           split_L1.md §3 L2-1c / §5 统一禁令 / §6 表 #4
// 被测头（只读，本文件禁止改动）：include/math/mat.hpp；依赖头 vec/quat/numeric
// 仅作类型与 AlmostEqual/EPS 消费。
//
// 编译预期（主会话）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_mat.cpp -o test_mat
//   （Catch2 v3 amalgamated 自带 main，无需 CATCH_CONFIG_MAIN）
//
// DEBUG 断言触发类用例：集中在本文件末尾 #if defined(MATH_TEST_ASSERT_TRAP)
// 独立编译段（LookAt/Perspective/Ortho/ToQuat 非法参数断言会 abort，不能用
// Catch2 移除机制表达）。验证方式：单独 TU + 该宏、不定义 NDEBUG 编译运行：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -DMATH_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_mat.cpp -o test_mat_asserts
// RELEASE 构建跳过方式：不定义 MATH_TEST_ASSERT_TRAP 即整段不编译；默认构建
// （本文件主体）在 DEBUG/RELEASE 下均不触发任何断言，可安全运行。
//
// 缺口补写登记（2026-11-30 覆盖度核对 vs 详设 §8/§2.4/§6）：
//   - Ortho 正向构造 golden：原文件仅覆盖非法参数断言（trap 段），§6 投影构造
//     golden 对账缺正交分支 → 补「mat Ortho 构造 golden 与 near/far 端点深度」；
//   - LookAt 正向视图语义：原文件仅覆盖非法 up 断言 → 补「mat LookAt 视图语义
//     golden」。
//   其余 §8 清单行（布局/正常/边界/异常/并发）原文件已覆盖，不重复造轮子；
//   性能行归 M1 基准集（原豁免登记维持），合规行为静态扫描登记（维持）。
//
// 性能锚点豁免登记（归 M1 回归基准集，不入本文件，详设 §8 性能行）：
//   - 10^7 次 Mat4×Vec4 变换 < 120ms（Mac M1）；
//   - Mat4 乘法 <20ns 锚点。
//
// 合规静态扫描登记（rg 扫描，本簇批执行；详设 §8 合规行——静态检查项，非运行时用例）：
//   - include/math/mat.hpp include 集 = cassert/cmath + numeric/quat/vec：
//     零 geometry/frustum/rand include（DAG 无反向边）✔
//   - 零引擎模块 include（含 Core，M-ARB-5）✔
//   - 零平台 OS 条件编译宏（DEP-R03，模式 __APPLE__/_WIN32/__linux/_MSC_VER
//     等扫描零命中）✔
//   - quat 引用仅限转换函数（FromQuat3/ToQuat3/FromQuat/ToQuat）+ §2.4
//     Transform 签名参数（详设 API 表自身定义，非违规）；无 quat 冻结语义
//     文本复述（"单位性信任 quat 叶子约定"为引用非复述）✔
// =============================================================================

#include <catch_amalgamated.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>
#include <type_traits>
#include <vector>

#include "math/mat.hpp"
#include "math/numeric.hpp"

using namespace engine::math;

namespace {

// 容差比较辅助（对齐 numeric.hpp::AlmostEqual，1e-6 golden 口径）
bool AlmostEqual3(Vec3 a, Vec3 b, float tol = 1e-6f) noexcept {
  return AlmostEqual(a.x, b.x, tol) && AlmostEqual(a.y, b.y, tol) &&
         AlmostEqual(a.z, b.z, tol);
}

bool AlmostEqual4(Vec4 a, Vec4 b, float tol = 1e-6f) noexcept {
  return AlmostEqual(a.x, b.x, tol) && AlmostEqual(a.y, b.y, tol) &&
         AlmostEqual(a.z, b.z, tol) && AlmostEqual(a.w, b.w, tol);
}

bool AlmostEqualM3(Mat3 a, Mat3 b, float tol = 1e-6f) noexcept {
  return AlmostEqual3(a.c0, b.c0, tol) && AlmostEqual3(a.c1, b.c1, tol) &&
         AlmostEqual3(a.c2, b.c2, tol);
}

bool AlmostEqualM(Mat4 a, Mat4 b, float tol = 1e-6f) noexcept {
  return AlmostEqual4(a.c0, b.c0, tol) && AlmostEqual4(a.c1, b.c1, tol) &&
         AlmostEqual4(a.c2, b.c2, tol) && AlmostEqual4(a.c3, b.c3, tol);
}

const float kNaN = std::numeric_limits<float>::quiet_NaN();

// 逐位全等辅助（vec 叶子未提供 operator==；并发全等口径用，IEEE == 语义）
bool ExactlyEqual3(Vec3 a, Vec3 b) noexcept {
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

bool ExactlyEqual4(Vec4 a, Vec4 b) noexcept {
  return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

} // namespace

// ---- §8 布局：测试内复核断言（v1-frozen 唯一定义点的测试锚点）------------------
static_assert(sizeof(Mat3) == 36 && alignof(Mat3) == 4, "Mat3 layout is v1-frozen: 36B/4");
static_assert(sizeof(Mat4) == 64 && alignof(Mat4) == 16, "Mat4 layout is v1-frozen: 64B/16");
static_assert(std::is_trivially_copyable_v<Mat3> && std::is_trivially_copyable_v<Mat4>,
              "Mat3/Mat4 must be trivially copyable (memmove 安全, MEM-R08)");
// 无指针/引用成员扫描（模式检查，详设 §8 布局行）
static_assert(!std::is_pointer_v<decltype(Mat3::c0)> && !std::is_reference_v<decltype(Mat3::c0)> &&
                  !std::is_pointer_v<decltype(Mat3::c1)> && !std::is_reference_v<decltype(Mat3::c1)> &&
                  !std::is_pointer_v<decltype(Mat3::c2)> && !std::is_reference_v<decltype(Mat3::c2)>,
              "Mat3 不得含指针/引用成员");
static_assert(!std::is_pointer_v<decltype(Mat4::c0)> && !std::is_reference_v<decltype(Mat4::c0)> &&
                  !std::is_pointer_v<decltype(Mat4::c1)> && !std::is_reference_v<decltype(Mat4::c1)> &&
                  !std::is_pointer_v<decltype(Mat4::c2)> && !std::is_reference_v<decltype(Mat4::c2)> &&
                  !std::is_pointer_v<decltype(Mat4::c3)> && !std::is_reference_v<decltype(Mat4::c3)>,
              "Mat4 不得含指针/引用成员");

TEST_CASE("mat 布局冻结锚点（详设 §8 布局行）") {
  // 编译期断言已在上方面定；此处再留运行期复核（供日志可见性）
  STATIC_REQUIRE((sizeof(Mat3) == 36 && alignof(Mat3) == 4));
  STATIC_REQUIRE((sizeof(Mat4) == 64 && alignof(Mat4) == 16));
  STATIC_REQUIRE(std::is_trivially_copyable_v<Mat3>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<Mat4>);
  STATIC_REQUIRE(std::is_trivially_destructible_v<Mat3>);
  STATIC_REQUIRE(std::is_trivially_destructible_v<Mat4>);
}

// ---- §8 正常：Mul 已知值 golden + 结合律 --------------------------------------
TEST_CASE("mat Mul 已知值 golden 与结合律（详设 §8 正常行）") {
  // A = 缩放(1,2,3) + 平移(1,2,3)（列主序，平移在 c3）
  const Mat4 a{Vec4{1.0f, 0.0f, 0.0f, 0.0f},
               Vec4{0.0f, 2.0f, 0.0f, 0.0f},
               Vec4{0.0f, 0.0f, 3.0f, 0.0f},
               Vec4{1.0f, 2.0f, 3.0f, 1.0f}};
  // B = 绕 Z 轴 90° 旋转（列主序）
  const Mat4 b{Vec4{0.0f, 1.0f, 0.0f, 0.0f},
               Vec4{-1.0f, 0.0f, 0.0f, 0.0f},
               Vec4{0.0f, 0.0f, 1.0f, 0.0f},
               Vec4{0.0f, 0.0f, 0.0f, 1.0f}};

  // golden（手工推导，乘序 = 先 b 后 a；逐位精确，仍用 1e-6 容差对齐 golden 口径）
  const Mat4 golden{Vec4{0.0f, 2.0f, 0.0f, 0.0f},
                    Vec4{-1.0f, 0.0f, 0.0f, 0.0f},
                    Vec4{0.0f, 0.0f, 3.0f, 0.0f},
                    Vec4{1.0f, 2.0f, 3.0f, 1.0f}};
  const Mat4 r = Mul(a, b);
  CHECK(AlmostEqualM(r, golden));

  // 结合律：(a×b)×c == a×(b×c)（泛矩阵，1e-6 容差）
  const Mat4 c = Perspective(1.2f, 1.5f, 0.5f, 50.0f);
  CHECK(AlmostEqualM(Mul(Mul(a, b), c), Mul(a, Mul(b, c))));
}

// ---- §8 正常：逆 × 原 = I（非奇异，父详设 §8 golden 全等项）+ 逆 golden --------
TEST_CASE("mat Inverse 非奇异：逆×原=I 与数值 golden（详设 §8 正常行）") {
  const Mat4 i4 = Mat4::Identity();

  // golden：仿射缩放+平移矩阵，逆手工推导（rows: (2,0,0,1),(0,3,0,2),(0,0,4,3),(0,0,0,1)）
  const Mat4 m{Vec4{2.0f, 0.0f, 0.0f, 0.0f},
               Vec4{0.0f, 3.0f, 0.0f, 0.0f},
               Vec4{0.0f, 0.0f, 4.0f, 0.0f},
               Vec4{1.0f, 2.0f, 3.0f, 1.0f}};
  const Mat4 goldenInv{Vec4{0.5f, 0.0f, 0.0f, 0.0f},
                       Vec4{0.0f, 1.0f / 3.0f, 0.0f, 0.0f},
                       Vec4{0.0f, 0.0f, 0.25f, 0.0f},
                       Vec4{-0.5f, -2.0f / 3.0f, -0.75f, 1.0f}};
  const Mat4 inv = Inverse(m);
  CHECK(AlmostEqualM(inv, goldenInv));

  // 逆 × 原 = I（双向，1e-6 golden 容差；矩阵取一般 TRS，元素量级 ≤ 3）
  const Quat q = FromEuler(0.7f, -1.2f, 0.4f);
  const Mat4 trs = Transform(Vec3{3.0f, -4.0f, 5.0f}, q, Vec3{1.5f, 0.75f, 2.5f});
  CHECK(AlmostEqualM(Mul(Inverse(trs), trs), i4));
  CHECK(AlmostEqualM(Mul(trs, Inverse(trs)), i4));

  // Mat3 同构：旋转矩阵逆 = 转置
  const Mat3 r3 = FromQuat3(q);
  CHECK(AlmostEqualM3(Mul(Inverse(r3), r3), Mat3::Identity()));
}

// ---- §8 正常：MulPoint/MulVector 含/不含平移差异 ------------------------------
TEST_CASE("mat MulPoint/MulVector 平移差异与透视除法（详设 §8 正常行）") {
  const Quat q = FromAxisAngle(Vec3::UnitZ(), 1.5707964f); // 绕 Z 90°
  const Mat4 m = Transform(Vec3{10.0f, 20.0f, 30.0f}, q, Vec3{2.0f, 2.0f, 2.0f});

  // 点：旋转+缩放+平移；(1,0,0) → rotZ90 → (0,1,0) → ×2 → (0,2,0) → +t
  const Vec3 p = MulPoint(m, Vec3{1.0f, 0.0f, 0.0f});
  CHECK(AlmostEqual3(p, Vec3{10.0f, 22.0f, 30.0f}));

  // 方向：不含平移（隐式 w=0）
  const Vec3 v = MulVector(m, Vec3{1.0f, 0.0f, 0.0f});
  CHECK(AlmostEqual3(v, Vec3{0.0f, 2.0f, 0.0f}));

  // 含/不含平移差异：MulPoint - MulVector == 平移贡献（仿射 w=1 主路径）
  CHECK(AlmostEqual3(Sub(p, v), Vec3{10.0f, 20.0f, 30.0f}));

  // w != 1 路径：透视矩阵下 MulPoint 做透视除法（手工齐次分解对账）
  const Mat4 proj = Perspective(1.2f, 1.5f, 0.5f, 50.0f);
  const Vec3 pv{0.5f, 0.25f, -2.0f};
  const float xc = proj.c0.x * pv.x + proj.c3.x;
  const float yc = proj.c1.y * pv.y + proj.c3.y;
  const float zc = proj.c2.z * pv.z + proj.c3.z;
  const float wc = -pv.z; // 右手视图空间 w = -z_view
  const Vec3 pr = MulPoint(proj, pv);
  CHECK(AlmostEqual3(pr, Vec3{xc / wc, yc / wc, zc / wc}));
}

// ---- §8 正常：Transpose 自逆 ---------------------------------------------------
TEST_CASE("mat Transpose 自逆（详设 §8 正常行）") {
  const Quat q = FromEuler(0.3f, 0.9f, -0.5f);
  const Mat4 m = Transform(Vec3{1.0f, 2.0f, 3.0f}, q, Vec3{1.0f, 2.0f, 3.0f});
  CHECK(AlmostEqualM(Transpose(Transpose(m)), m));

  const Mat3 m3 = FromQuat3(q);
  CHECK(AlmostEqualM3(Transpose(Transpose(m3)), m3));

  // 对称矩阵转置 = 自身
  const Mat4 sym = Mul(m, Transpose(m));
  CHECK(AlmostEqualM(Transpose(sym), sym, 1e-5f));
}

// ---- §8 正常/边界：FromQuat golden、FromQuat(Identity)=I、ToQuat 往返 ----------
TEST_CASE("mat FromQuat/ToQuat golden 与往返（详设 §8 正常/边界行）") {
  // golden：绕 Z 轴 90°（单射精度锚点，1e-6 容差）
  const Quat qz = FromAxisAngle(Vec3::UnitZ(), 1.5707964f);
  const Mat4 rz = FromQuat(qz);
  CHECK(AlmostEqual4(rz.c0, Vec4{0.0f, 1.0f, 0.0f, 0.0f}));
  CHECK(AlmostEqual4(rz.c1, Vec4{-1.0f, 0.0f, 0.0f, 0.0f}));
  CHECK(AlmostEqual4(rz.c2, Vec4{0.0f, 0.0f, 1.0f, 0.0f}));
  CHECK(AlmostEqual4(rz.c3, Vec4{0.0f, 0.0f, 0.0f, 1.0f})); // 平移为零

  // FromQuat3 同源 golden
  const Mat3 rz3 = FromQuat3(qz);
  CHECK(AlmostEqual3(rz3.c0, Vec3{0.0f, 1.0f, 0.0f}));
  CHECK(AlmostEqual3(rz3.c1, Vec3{-1.0f, 0.0f, 0.0f}));
  CHECK(AlmostEqual3(rz3.c2, Vec3{0.0f, 0.0f, 1.0f}));

  // 边界：FromQuat(Identity) == Mat4::Identity（逐位精确）
  const Mat4 qi = FromQuat(Identity());
  CHECK((qi.c0.x == 1.0f && qi.c1.y == 1.0f && qi.c2.z == 1.0f && qi.c3.w == 1.0f));
  CHECK((qi.c0.y == 0.0f && qi.c0.z == 0.0f && qi.c0.w == 0.0f));
  CHECK((qi.c1.x == 0.0f && qi.c1.z == 0.0f && qi.c1.w == 0.0f));
  CHECK((qi.c2.x == 0.0f && qi.c2.y == 0.0f && qi.c2.w == 0.0f));
  CHECK((qi.c3.x == 0.0f && qi.c3.y == 0.0f && qi.c3.z == 0.0f));

  // 边界：ToQuat(纯旋转矩阵) 往返误差 ≤ 容差（父详设 §8 代数行）
  const Quat q = FromEuler(0.9f, -1.7f, 0.4f);
  const Mat4 m = FromQuat(q);
  const Quat q2 = ToQuat(m);
  // 往返比较经旋转作用（q2 可能取 -q 等价表示，不能逐分量比）
  const Vec3 ax = Mul(q, Vec3::UnitX());
  const Vec3 ay = Mul(q, Vec3::UnitY());
  const Vec3 az = Mul(q, Vec3::UnitZ());
  CHECK(AlmostEqual3(Mul(q2, Vec3::UnitX()), ax));
  CHECK(AlmostEqual3(Mul(q2, Vec3::UnitY()), ay));
  CHECK(AlmostEqual3(Mul(q2, Vec3::UnitZ()), az));

  // ToQuat3 往返同构
  const Mat3 m3 = FromQuat3(q);
  const Quat q3 = ToQuat3(m3);
  CHECK(AlmostEqual3(Mul(q3, Vec3::UnitX()), ax));
  CHECK(AlmostEqual3(Mul(q3, Vec3::UnitY()), ay));
  CHECK(AlmostEqual3(Mul(q3, Vec3::UnitZ()), az));
}

// ---- §8 正常/边界：Transform(TRS) 分步合成等价 + 平移在 c3 ---------------------
TEST_CASE("mat Transform(TRS) 分步合成等价与 c3 平移布局（详设 §8 正常/边界行）") {
  const Vec3 t{7.0f, -8.0f, 9.0f};
  const Quat q = FromEuler(0.4f, 0.6f, -0.2f);
  const Vec3 s{2.0f, 0.5f, 3.0f};

  // 分步合成：T × R × S（列主序乘序 = 先 S 后 R 后 T）
  Mat4 tm = Mat4::Identity();
  tm.c3 = Vec4{t.x, t.y, t.z, 1.0f};
  Mat4 sm = Mat4::Identity();
  sm.c0.x = s.x;
  sm.c1.y = s.y;
  sm.c2.z = s.z;
  const Mat4 stepwise = Mul(Mul(tm, FromQuat(q)), sm);
  CHECK(AlmostEqualM(Transform(t, q, s), stepwise));

  // 边界：平移在 c3（v1-frozen 布局验证），w=1
  const Mat4 trsI = Transform(t, Identity(), Vec3::One());
  CHECK((trsI.c3.x == 7.0f && trsI.c3.y == -8.0f && trsI.c3.z == 9.0f && trsI.c3.w == 1.0f));
  CHECK((trsI.c0.w == 0.0f && trsI.c1.w == 0.0f && trsI.c2.w == 0.0f));
}

// ---- §8 边界：单位矩阵恒等 -----------------------------------------------------
TEST_CASE("mat 单位矩阵恒等（详设 §8 边界行）") {
  const Quat q = FromEuler(0.8f, -0.3f, 1.1f);
  const Mat4 m = Transform(Vec3{1.0f, 2.0f, 3.0f}, q, Vec3{1.0f, 1.0f, 1.0f});
  const Vec3 p{0.4f, -0.7f, 2.2f};
  const Vec3 v{1.0f, -2.0f, 0.5f};

  CHECK(ExactlyEqual4(Mul(Mat4::Identity(), m).c0, m.c0));
  CHECK(ExactlyEqual4(Mul(Mat4::Identity(), m).c1, m.c1));
  CHECK(ExactlyEqual4(Mul(Mat4::Identity(), m).c2, m.c2));
  CHECK(ExactlyEqual4(Mul(Mat4::Identity(), m).c3, m.c3));
  CHECK(ExactlyEqual4(Mul(m, Mat4::Identity()).c0, m.c0));
  CHECK(ExactlyEqual3(MulPoint(Mat4::Identity(), p), p));
  CHECK(ExactlyEqual3(MulVector(Mat4::Identity(), v), v));
  CHECK(ExactlyEqual4(Transpose(Mat4::Identity()).c0, Mat4::Identity().c0));
  CHECK(AlmostEqualM(Inverse(Mat4::Identity()), Mat4::Identity()));
  CHECK(AlmostEqualM3(Inverse(Mat3::Identity()), Mat3::Identity()));
}

// ---- §8 边界：Perspective near/far 端点投影深度 --------------------------------
TEST_CASE("mat Perspective near/far 端点投影深度（详设 §8 边界行）") {
  // 深度范围约定（实现文档化）：OpenGL 风格 NDC z ∈ [-1,1]、右手视图空间
  const float fovy = 2.0f * std::atan(1.0f); // π/2
  const Mat4 proj = Perspective(fovy, 1.0f, 0.5f, 100.0f);

  // near 平面点 (0,0,-near) → NDC z = -1；far 平面点 (0,0,-far) → NDC z = +1
  const Vec3 atNear = MulPoint(proj, Vec3{0.0f, 0.0f, -0.5f});
  const Vec3 atFar = MulPoint(proj, Vec3{0.0f, 0.0f, -100.0f});
  CHECK(AlmostEqual(atNear.z, -1.0f));
  CHECK(AlmostEqual(atFar.z, 1.0f));
  CHECK(AlmostEqual(atNear.x, 0.0f));
  CHECK(AlmostEqual(atFar.x, 0.0f));
}

// ---- §8 边界：Mat3 与 Mat4 同构函数行为一致性 ----------------------------------
TEST_CASE("mat Mat3/Mat4 同构一致性（详设 §8 边界行）") {
  const Quat q = FromAxisAngle(Normalize(Vec3{1.0f, 2.0f, 3.0f}), 1.234f);
  const Mat3 m3 = FromQuat3(q);
  const Mat4 m4 = FromQuat(q); // 同一旋转的 Mat4 嵌入（c3=(0,0,0,1)）

  const auto topLeft3 = [](const Mat4& m) {
    return Mat3{Vec3{m.c0.x, m.c0.y, m.c0.z},
                Vec3{m.c1.x, m.c1.y, m.c1.z},
                Vec3{m.c2.x, m.c2.y, m.c2.z}};
  };

  // Mul/Transpose/Inverse 同构（旋转矩阵正交，det=1，两叶均走非奇异路径）
  CHECK(AlmostEqualM3(Mul(m3, m3), topLeft3(Mul(m4, m4))));
  CHECK(AlmostEqualM3(Transpose(m3), topLeft3(Transpose(m4))));
  CHECK(AlmostEqualM3(Inverse(m3), topLeft3(Inverse(m4))));
  CHECK(AlmostEqual(Inverse(m3).c0.x, m3.c0.x)); // 正交阵逆=转置的抽检
  CHECK(AlmostEqual(Inverse(m3).c1.x, m3.c0.y)); // 转置口径：inv(0,1)=m(1,0)（2026-11-30 Inverse 修正后按真值更新）

  // ToQuat3 与 ToQuat 一致
  const Quat q3a = ToQuat3(m3);
  const Quat q3b = ToQuat(m4);
  CHECK(AlmostEqual3(Mul(q3a, Vec3::UnitX()), Mul(q3b, Vec3::UnitX())));
  CHECK(AlmostEqual3(Mul(q3a, Vec3::UnitZ()), Mul(q3b, Vec3::UnitZ())));
}

// ---- §8 异常：奇异矩阵 Inverse → 零矩阵 + 计数器差分（MathInvalidOpQuery 门面）--
// 计数器差分不触发断言（det==0 返回零矩阵是返回值语义而非断言），正常编译运行。
TEST_CASE("mat 奇异求逆 → 零矩阵 + 计数器差分（详设 §8 异常行）") {
  // 非零奇异矩阵：第 2 行 = 2×第 1 行（列主序：c0=(1,2,0,0), c1=(2,4,0,0), ...）
  const Mat4 singular{Vec4{1.0f, 2.0f, 0.0f, 0.0f},
                      Vec4{2.0f, 4.0f, 0.0f, 0.0f},
                      Vec4{3.0f, 6.0f, 1.0f, 0.0f},
                      Vec4{4.0f, 8.0f, 0.0f, 1.0f}};
  const Mat3 singular3{Vec3{1.0f, 0.0f, 0.0f},
                       Vec3{2.0f, 0.0f, 0.0f},
                       Vec3{0.0f, 0.0f, 1.0f}};

  const std::uint64_t before = MathInvalidOpQuery();
  const Mat4 inv = Inverse(singular);
  const Mat3 inv3 = Inverse(singular3);
  const std::uint64_t after = MathInvalidOpQuery();

  // v1-frozen 失败返回值 = 零矩阵（不抛错不用哨兵）
  CHECK((ExactlyEqual4(inv.c0, Vec4::Zero()) && ExactlyEqual4(inv.c1, Vec4::Zero())));
  CHECK((ExactlyEqual4(inv.c2, Vec4::Zero()) && ExactlyEqual4(inv.c3, Vec4::Zero())));
  CHECK((ExactlyEqual3(inv3.c0, Vec3::Zero()) && ExactlyEqual3(inv3.c1, Vec3::Zero()) &&
        ExactlyEqual3(inv3.c2, Vec3::Zero())));

#ifndef NDEBUG
  // DEBUG：MathInvalidOpInc(SingularInverse) 生效，差分恰 +1（两次调用）
  CHECK(after - before == 2);
#else
  // RELEASE：计数器编译为空（零开销），差分 0
  CHECK(after == before);
#endif
}

// ---- §8 异常：近奇异矩阵误差行为记录（det 极小非零 → 按非奇异路径）------------
TEST_CASE("mat 近奇异矩阵按非奇异路径求逆（详设 §5/§8 异常行，记录性）") {
  // 缩放 1e-4 → det = 1e-12 ≠ 0（实现定案②：奇异判定 = det 与 0 精确相等）
  const Mat4 tiny{Vec4{1e-4f, 0.0f, 0.0f, 0.0f},
                  Vec4{0.0f, 1e-4f, 0.0f, 0.0f},
                  Vec4{0.0f, 0.0f, 1e-4f, 0.0f},
                  Vec4{1.0f, 2.0f, 3.0f, 1.0f}};

  const std::uint64_t before = MathInvalidOpQuery();
  const Mat4 inv = Inverse(tiny);
#ifndef NDEBUG
  CHECK(MathInvalidOpQuery() == before); // 不得误判奇异
#endif
  // 不得返回零矩阵；数值误差放大为文档化行为——逆 ≈ diag(1e4) + 平移 -1e4·t，
  // 容差按误差放大记录性放宽（1e-4）
  CHECK(inv.c0.x != 0.0f);
  CHECK(AlmostEqual(inv.c0.x, 1e4f, 1e-4f));
  CHECK(AlmostEqual(inv.c1.y, 1e4f, 1e-4f));
  CHECK(AlmostEqual(inv.c2.z, 1e4f, 1e-4f));
  CHECK(AlmostEqual(inv.c3.x, -1e4f, 1e-4f));
  CHECK(AlmostEqual(inv.c3.y, -2e4f, 1e-4f));
  // 逆×原 ≈ I（放宽容差，记录误差放大水平）
  CHECK(AlmostEqualM(Mul(inv, tiny), Mat4::Identity(), 1e-4f));
}

// ---- §8 异常：NaN 透传（不静默修正）--------------------------------------------
TEST_CASE("mat NaN 透传（详设 §5/§8 异常行）") {
  const Mat4 m{Vec4{1.0f, 0.0f, 0.0f, 0.0f},
               Vec4{0.0f, kNaN, 0.0f, 0.0f},
               Vec4{0.0f, 0.0f, 1.0f, 0.0f},
               Vec4{0.0f, 0.0f, 0.0f, 1.0f}};

  // Mul：NaN 逐位传播
  const Mat4 r = Mul(m, Mat4::Identity());
  CHECK(std::isnan(r.c1.y));
  CHECK(std::isnan(r.c0.x) == false); // 未触及 NaN 源的元保持有限

  // Inverse：det=NaN → 比较恒 false → 走求逆路径 → 结果全 NaN（透传）
  const Mat4 inv = Inverse(m);
  CHECK((std::isnan(inv.c0.x) && std::isnan(inv.c1.y)));
  CHECK((std::isnan(inv.c2.z) && std::isnan(inv.c3.w)));

  // MulPoint：w 为 NaN 时比较恒 false → 不做透视除法，逐分量透传
  const Vec3 pn = MulPoint(m, Vec3{1.0f, 1.0f, 1.0f});
  CHECK(std::isnan(pn.y));
  CHECK((std::isnan(pn.x) == false && std::isnan(pn.z) == false));

  // MulVector：NaN 透传
  const Vec3 vn = MulVector(m, Vec3{1.0f, 1.0f, 1.0f});
  CHECK(std::isnan(vn.y));
  CHECK(std::isnan(vn.x) == false);

  // Transpose：NaN 位置搬运保持
  const Mat4 tn = Transpose(m);
  CHECK(std::isnan(tn.c1.y));
}

// ---- §8 并发：多线程并行 Inverse/Mul 与单线程结果全等 ---------------------------
// [Any] 无状态验证：无共享缓存（注：结果全等性验证在任何构建下均有效；计数器
// 并发准确性为仅 DEBUG 语义，见下一 CASE）。
TEST_CASE("mat 并发：多线程 Inverse/Mul 与单线程全等（详设 §8 并发行）") {
  constexpr int kIters = 512;
  constexpr int kThreads = 4;

  std::vector<Mat4> inputs(kIters);
  for (int i = 0; i < kIters; ++i) {
    inputs[i] = Transform(Vec3{0.1f * i, -0.2f * i, 0.3f * i},
                          FromAxisAngle(Normalize(Vec3{1.0f, 2.0f, 3.0f}), 0.01f * i),
                          Vec3{1.0f + 0.01f * i, 0.5f, 2.0f});
  }

  // 单线程基线
  std::vector<Mat4> baseline(kIters);
  for (int i = 0; i < kIters; ++i) {
    baseline[i] = Mul(Inverse(inputs[i]), inputs[i]); // ≈ I（同时服务代数正确性）
  }

  // 4 线程并行重算（只读输入、槽位独立写——无共享可变缓存验证）
  std::vector<Mat4> parallel(kIters);
  {
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
      workers.emplace_back([&inputs, &parallel, t]() {
        for (int i = t; i < kIters; i += kThreads) {
          parallel[i] = Mul(Inverse(inputs[i]), inputs[i]);
        }
      });
    }
    for (auto& w : workers) {
      w.join();
    }
  }

  // 全等（确定性构建约束下同函数同输入 → 逐位一致；IEEE == 为全等口径）
  for (int i = 0; i < kIters; ++i) {
    REQUIRE(ExactlyEqual4(parallel[i].c0, baseline[i].c0));
    REQUIRE(ExactlyEqual4(parallel[i].c1, baseline[i].c1));
    REQUIRE(ExactlyEqual4(parallel[i].c2, baseline[i].c2));
    REQUIRE(ExactlyEqual4(parallel[i].c3, baseline[i].c3));
    // 顺带核验逆×原=I 在并发路径同样成立（容差 1e-4：TRS 元素量级 ~150，
    // f32 舍入绝对误差上界 ≈ 元素量级×EPS×迭代深度 ≈ 3e-5，1e-6 对大 i 必然误报；
    // 2026-11-30 主会话实测 worst=3.05e-5 @i=386，全 512 例 < 1e-4）
    CHECK(AlmostEqualM(parallel[i], Mat4::Identity(), 1e-4f));
  }
}

// ---- §8 并发：thread_local 计数器并发准确性（仅 DEBUG 语义）---------------------
TEST_CASE("mat 并发：thread_local 计数器并发准确性（详设 §8 并发行，仅 DEBUG）") {
#ifndef NDEBUG
  constexpr int kThreads = 4;
  constexpr int kSingularPerThread = 200;
  const Mat4 singular{Vec4{1.0f, 2.0f, 0.0f, 0.0f},
                      Vec4{2.0f, 4.0f, 0.0f, 0.0f},
                      Vec4{3.0f, 6.0f, 1.0f, 0.0f},
                      Vec4{4.0f, 8.0f, 0.0f, 1.0f}};

  const std::uint64_t before = MathInvalidOpQuery();
  {
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
      workers.emplace_back([&singular]() {
        for (int i = 0; i < kSingularPerThread; ++i) {
          const Mat4 inv = Inverse(singular); // 每次奇异求逆 → 计数 +1
          (void)inv;
        }
      });
    }
    for (auto& w : workers) {
      w.join();
    }
  } // 线程已 join，TLS 块仍在注册链上可读（查询期聚合口径）
  CHECK(MathInvalidOpQuery() - before == kThreads * kSingularPerThread);
#else
  SKIP("RELEASE 构建计数器编译为空，并发准确性语义仅 DEBUG 验证");
#endif
}

// ---- §2.4/§6 缺口补写：Ortho 构造 golden（投影构造 golden 对账随回归覆盖）------
// 原文件仅覆盖 Ortho 非法参数断言（trap 段），缺正向构造验证——补写。
TEST_CASE("mat Ortho 构造 golden 与 near/far 端点深度（详设 §2.4/§6 缺口补写）") {
  const Mat4 o = Ortho(-1.0f, 3.0f, -2.0f, 2.0f, 0.5f, 2.5f);
  // rl=1/4，tb=1/4，fn=1/2（OpenGL 风格 NDC z∈[-1,1]、右手视图空间——同 Perspective 口径）
  CHECK(AlmostEqual4(o.c0, Vec4{0.5f, 0.0f, 0.0f, 0.0f}));
  CHECK(AlmostEqual4(o.c1, Vec4{0.0f, 0.5f, 0.0f, 0.0f}));
  CHECK(AlmostEqual4(o.c2, Vec4{0.0f, 0.0f, -1.0f, 0.0f}));
  CHECK(AlmostEqual4(o.c3, Vec4{-0.5f, 0.0f, -1.5f, 1.0f}));

  // near/far 端点投影深度（与 Perspective 用例同口径）
  CHECK(AlmostEqual(MulPoint(o, Vec3{0.0f, 0.0f, -0.5f}).z, -1.0f));
  CHECK(AlmostEqual(MulPoint(o, Vec3{0.0f, 0.0f, -2.5f}).z, 1.0f));
  // 平截头体 x/y 边界映射 NDC ±1
  CHECK(AlmostEqual(MulPoint(o, Vec3{3.0f, 0.0f, -1.5f}).x, 1.0f));
  CHECK(AlmostEqual(MulPoint(o, Vec3{-1.0f, 0.0f, -1.5f}).x, -1.0f));
  CHECK(AlmostEqual(MulPoint(o, Vec3{0.0f, 2.0f, -1.5f}).y, 1.0f));
  CHECK(AlmostEqual(MulPoint(o, Vec3{0.0f, -2.0f, -1.5f}).y, -1.0f));
}

// ---- §2.4/§6 缺口补写：LookAt 视图语义 golden（原文件仅覆盖非法 up 断言）--------
TEST_CASE("mat LookAt 视图语义 golden（详设 §2.4/§6 缺口补写）") {
  // 标准姿态：eye=(0,0,5) 看原点，up=+Y → 恒等旋转 + 平移 (0,0,-5)
  const Mat4 v = LookAt(Vec3{0.0f, 0.0f, 5.0f}, Vec3::Zero(), Vec3::UnitY());
  CHECK(AlmostEqualM(v, Mat4{Vec4{1.0f, 0.0f, 0.0f, 0.0f},
                             Vec4{0.0f, 1.0f, 0.0f, 0.0f},
                             Vec4{0.0f, 0.0f, 1.0f, 0.0f},
                             Vec4{0.0f, 0.0f, -5.0f, 1.0f}}));

  // eye 恒映射到视图原点
  CHECK(AlmostEqual3(MulPoint(v, Vec3{0.0f, 0.0f, 5.0f}), Vec3::Zero()));
  // target 落在视线 -Z 轴上（距 eye 5）
  const Vec3 tv = MulPoint(v, Vec3::Zero());
  CHECK(AlmostEqual(tv.x, 0.0f));
  CHECK(AlmostEqual(tv.y, 0.0f));
  CHECK(AlmostEqual(tv.z, -5.0f));
  // 相机右方/上方探针（与 eye 同深度）→ 视图 +X / +Y
  CHECK(AlmostEqual3(MulPoint(v, Vec3{1.0f, 0.0f, 5.0f}), Vec3{1.0f, 0.0f, 0.0f}));
  CHECK(AlmostEqual3(MulPoint(v, Vec3{0.0f, 1.0f, 5.0f}), Vec3{0.0f, 1.0f, 0.0f}));

  // 非平凡 eye：视线方向恒映射 -Z（右手系约定），eye 恒映射零
  const Vec3 eye{2.0f, 3.0f, 4.0f};
  const Mat4 v2 = LookAt(eye, Vec3::Zero(), Vec3::UnitY());
  CHECK(AlmostEqual3(MulPoint(v2, eye), Vec3::Zero(), 1e-5f));
  const Vec3 fwd = Normalize(Sub(Vec3::Zero(), eye));
  CHECK(AlmostEqual3(MulVector(v2, fwd), Vec3{0.0f, 0.0f, -1.0f}, 1e-5f));
  const Vec3 right = Normalize(Cross(fwd, Vec3::UnitY()));
  CHECK(AlmostEqual3(MulVector(v2, right), Vec3{1.0f, 0.0f, 0.0f}, 1e-5f));
}

// =============================================================================
// DEBUG 断言触发段（DEBUG-only，RELEASE 构建跳过方式见文件头注释）：
// 默认不编译；主会话以单独 TU + -DMATH_TEST_ASSERT_TRAP + 不定义 NDEBUG 编译，
// 验证断言路径（断言触发即 abort，为预期行为——用独立可执行分解验证）。
// =============================================================================
#if defined(MATH_TEST_ASSERT_TRAP)

TEST_CASE("mat DEBUG 断言触发：Perspective near<=0（详设 §5/§8 异常行）") {
  (void)Perspective(1.0f, 1.0f, 0.0f, 100.0f); // near=0 违约 → assert abort
  FAIL("不应到达：Perspective(near<=0) 断言应触发");
}

TEST_CASE("mat DEBUG 断言触发：Perspective aspect<=0（详设 §5/§8 异常行）") {
  (void)Perspective(1.0f, -1.0f, 0.5f, 100.0f);
  FAIL("不应到达：Perspective(aspect<=0) 断言应触发");
}

TEST_CASE("mat DEBUG 断言触发：Perspective far<=near（详设 §5/§8 异常行）") {
  (void)Perspective(1.0f, 1.0f, 2.0f, 2.0f); // far==near 退化，同时服务 frustum §8 边界行
  FAIL("不应到达：Perspective(far<=near) 断言应触发");
}

TEST_CASE("mat DEBUG 断言触发：Ortho r<=l（详设 §5/§8 异常行）") {
  (void)Ortho(1.0f, -1.0f, -1.0f, 1.0f, 0.5f, 100.0f);
  FAIL("不应到达：Ortho(r<=l) 断言应触发");
}

TEST_CASE("mat DEBUG 断言触发：Ortho t<=b（详设 §5/§8 异常行）") {
  (void)Ortho(-1.0f, 1.0f, 1.0f, -1.0f, 0.5f, 100.0f);
  FAIL("不应到达：Ortho(t<=b) 断言应触发");
}

TEST_CASE("mat DEBUG 断言触发：Ortho far<=near（详设 §5/§8 异常行）") {
  (void)Ortho(-1.0f, 1.0f, -1.0f, 1.0f, 100.0f, 50.0f);
  FAIL("不应到达：Ortho(far<=near) 断言应触发");
}

TEST_CASE("mat DEBUG 断言触发：LookAt 零 up（详设 §5/§8 异常行）") {
  (void)LookAt(Vec3{0.0f, 0.0f, 5.0f}, Vec3::Zero(), Vec3::Zero());
  FAIL("不应到达：LookAt(up 零向量) 断言应触发");
}

TEST_CASE("mat DEBUG 断言触发：LookAt up 平行于视线（详设 §5/§8 异常行）") {
  (void)LookAt(Vec3{0.0f, 0.0f, 5.0f}, Vec3::Zero(), Vec3::UnitZ()); // up ∥ 视线
  FAIL("不应到达：LookAt(up∥视线) 断言应触发");
}

TEST_CASE("mat DEBUG 断言触发：ToQuat3 输入非正交（详设 §5/§8 异常行）") {
  (void)ToQuat3(Mat3{Vec3{2.0f, 0.0f, 0.0f}, // 列模长 2 → 正交断言触发
                     Vec3{0.0f, 1.0f, 0.0f},
                     Vec3{0.0f, 0.0f, 1.0f}});
  FAIL("不应到达：ToQuat3(非正交) 断言应触发");
}

TEST_CASE("mat DEBUG 断言触发：ToQuat 输入旋转部分非正交（详设 §5/§8 异常行）") {
  Mat4 m = Mat4::Identity();
  m.c0.x = 2.0f; // 左上 3×3 非正交
  (void)ToQuat(m);
  FAIL("不应到达：ToQuat(非正交) 断言应触发");
}

#endif // MATH_TEST_ASSERT_TRAP
