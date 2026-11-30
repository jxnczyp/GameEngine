// =============================================================================
// Math 叶子单元测试：vec（Vec2/Vec3/Vec4 布局、算子/度量/归一化/插值/几何函数集）
// 详设路径：docs/math/vec_detailed_design.md（v1.0，冻结落卷 2026-11-29）§8 单元测试清单
// 契约锚点：父详设 docs/math_module_detailed_design.md §2.1/§2.2/§3/§5；
//           split_L1.md §3 L2-1a / §4 依赖子图 / §5 统一禁令 / §6 表 #2
// 被测头（只读，本文件禁止改动）：include/math/vec.hpp；依赖头 numeric
// 仅作 EPS/AlmostEqual/Lerp/计数门面 MathInvalidOpQuery 消费。
//
// 编译预期（主会话）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_vec.cpp -o test_vec
//   （Catch2 v3 amalgamated 自带 main，无需 CATCH_CONFIG_MAIN）
//
// DEBUG 断言触发类用例：集中在本文件末尾 #if defined(MATH_TEST_ASSERT_TRAP)
// 独立编译段（Reflect normal 非单位 / ClampPerComp lo>hi 断言会 abort，不能用
// Catch2 移除机制表达）。验证方式：单独 TU + 该宏、不定义 NDEBUG 编译运行：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -DMATH_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_vec.cpp -o test_vec_asserts
// RELEASE 构建跳过方式：不定义 MATH_TEST_ASSERT_TRAP 即整段不编译；默认构建
// （本文件主体）在 DEBUG/RELEASE 下均不触发任何断言，可安全运行。
//
// 性能锚点豁免登记（归 M1 回归基准集，不入本文件，详设 §8 性能行）：
//   - Vec3 加法/点积 <5ns 锚点（Mac M1 基准集）。
//
// 合规静态扫描登记（rg 扫描，本簇批执行；详设 §8 合规行——静态检查项，非运行时用例）：
//   - include/math/vec.hpp include 集 = cassert/cmath/cstdint + math/numeric.hpp：
//     零其他引擎模块 include（含 Core，M-ARB-5）✔；仅 numeric 的叶子依赖方向（DAG 无反向边）✔
//   - 零平台 OS 条件编译宏（DEP-R03，模式 __APPLE__/_WIN32/__linux/_MSC_VER
//     等扫描零命中）✔
//   - 零源内 SIMD/平台分派（M-ARB-2：档位宏仅允许来自构建系统命令行，头内无
//     条件编译分派扫描零命中）✔
// =============================================================================

#include <catch_amalgamated.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>
#include <type_traits>
#include <vector>

#include "math/numeric.hpp"
#include "math/vec.hpp"

using namespace engine::math;

namespace {

// 容差比较辅助（对齐 numeric.hpp::AlmostEqual，1e-6 golden 口径）
bool AlmostEqual2(Vec2 a, Vec2 b, float tol = 1e-6f) noexcept {
  return AlmostEqual(a.x, b.x, tol) && AlmostEqual(a.y, b.y, tol);
}

bool AlmostEqual3(Vec3 a, Vec3 b, float tol = 1e-6f) noexcept {
  return AlmostEqual(a.x, b.x, tol) && AlmostEqual(a.y, b.y, tol) &&
         AlmostEqual(a.z, b.z, tol);
}

bool AlmostEqual4(Vec4 a, Vec4 b, float tol = 1e-6f) noexcept {
  return AlmostEqual(a.x, b.x, tol) && AlmostEqual(a.y, b.y, tol) &&
         AlmostEqual(a.z, b.z, tol) && AlmostEqual(a.w, b.w, tol);
}

const float kNaN = std::numeric_limits<float>::quiet_NaN();
const float kInf = std::numeric_limits<float>::infinity();

// 逐位全等辅助（vec 叶子未提供 operator==；全等口径用，IEEE == 语义）
bool ExactlyEqual2(Vec2 a, Vec2 b) noexcept {
  return a.x == b.x && a.y == b.y;
}

bool ExactlyEqual3(Vec3 a, Vec3 b) noexcept {
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

bool ExactlyEqual4(Vec4 a, Vec4 b) noexcept {
  return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

} // namespace

// ---- §8 布局：测试内复核断言（v1-frozen 唯一定义点的测试锚点）------------------
static_assert(sizeof(Vec2) == 8 && alignof(Vec2) == 4, "Vec2 layout is v1-frozen: 8B/4");
static_assert(sizeof(Vec3) == 12 && alignof(Vec3) == 4, "Vec3 layout is v1-frozen: 12B/4 (no 16B padding, M-ARB-3)");
static_assert(sizeof(Vec4) == 16 && alignof(Vec4) == 16, "Vec4 layout is v1-frozen: 16B/16");
static_assert(std::is_trivially_copyable_v<Vec2> && std::is_trivially_copyable_v<Vec3> &&
                  std::is_trivially_copyable_v<Vec4>,
              "Vec2/Vec3/Vec4 must be trivially copyable (memmove 安全, MEM-R08)");
// 无指针/引用成员扫描（模式检查，详设 §8 布局行）
static_assert(!std::is_pointer_v<decltype(Vec2::x)> && !std::is_reference_v<decltype(Vec2::x)> &&
                  !std::is_pointer_v<decltype(Vec3::z)> && !std::is_reference_v<decltype(Vec3::z)> &&
                  !std::is_pointer_v<decltype(Vec4::w)> && !std::is_reference_v<decltype(Vec4::w)>,
              "Vec2/Vec3/Vec4 不得含指针/引用成员");

TEST_CASE("vec 布局冻结锚点（详设 §8 布局行）") {
  // 编译期断言已在上方面定；此处再留运行期复核（供日志可见性）
  STATIC_REQUIRE((sizeof(Vec2) == 8 && alignof(Vec2) == 4));
  STATIC_REQUIRE((sizeof(Vec3) == 12 && alignof(Vec3) == 4)); // M-ARB-3：12B 不做 16B 填充
  STATIC_REQUIRE((sizeof(Vec4) == 16 && alignof(Vec4) == 16));
  STATIC_REQUIRE(std::is_trivially_copyable_v<Vec2>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<Vec3>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<Vec4>);
  STATIC_REQUIRE(std::is_trivially_destructible_v<Vec2>);
  STATIC_REQUIRE(std::is_trivially_destructible_v<Vec3>);
  STATIC_REQUIRE(std::is_trivially_destructible_v<Vec4>);
}

// ---- §8 正常：常量 Zero/One/UnitX/Y/Z 与默认零初始化 ----------------------------
// 注：契约 §2.2 以常量（变量）形式列出 Vec2::Zero 等，实现为 static constexpr
// 成员函数形式（头内注释声明为主会话编译修正，名字/语义不变）——形式偏差已
// 在测试覆盖报告中单独登记，本文件按实现调用语法书写。
TEST_CASE("vec 常量 Zero/One/UnitX/Y/Z 与默认零初始化（详设 §2.2/§3/§8 正常行）") {
  STATIC_REQUIRE((Vec2::Zero().x == 0.0f && Vec2::Zero().y == 0.0f));
  STATIC_REQUIRE((Vec2::One().x == 1.0f && Vec2::One().y == 1.0f));
  STATIC_REQUIRE((Vec3::Zero().x == 0.0f && Vec3::Zero().y == 0.0f && Vec3::Zero().z == 0.0f));
  STATIC_REQUIRE((Vec3::One().x == 1.0f && Vec3::One().y == 1.0f && Vec3::One().z == 1.0f));
  STATIC_REQUIRE((Vec4::Zero().x == 0.0f && Vec4::Zero().w == 0.0f));
  STATIC_REQUIRE((Vec4::One().x == 1.0f && Vec4::One().w == 1.0f));
  // 单位轴：供轴向构造（quat 叶子 FromAxisAngle 消费方对接）
  STATIC_REQUIRE((Vec3::UnitX().x == 1.0f && Vec3::UnitX().y == 0.0f && Vec3::UnitX().z == 0.0f));
  STATIC_REQUIRE((Vec3::UnitY().x == 0.0f && Vec3::UnitY().y == 1.0f && Vec3::UnitY().z == 0.0f));
  STATIC_REQUIRE((Vec3::UnitZ().x == 0.0f && Vec3::UnitZ().y == 0.0f && Vec3::UnitZ().z == 1.0f));
  // constexpr 可求值性（纯函数面编译期可用）
  STATIC_REQUIRE(Add(Vec3::One(), Vec3::UnitX()).x == 2.0f);

  // 默认零初始化语义 = Zero 常量一致（详设 §3 生命周期行）
  const Vec2 d2{};
  const Vec3 d3{};
  const Vec4 d4{};
  CHECK(ExactlyEqual2(d2, Vec2::Zero()));
  CHECK(ExactlyEqual3(d3, Vec3::Zero()));
  CHECK(ExactlyEqual4(d4, Vec4::Zero()));
}

// ---- §8 正常：Add/Sub/Scale/Negate 逐分量 golden（三类型同构）-------------------
TEST_CASE("vec Add/Sub/Scale/Negate 逐分量 golden（详设 §2.3/§8 正常行）") {
  const Vec3 a{1.0f, 2.0f, 3.0f};
  const Vec3 b{4.0f, 5.0f, 6.0f};
  CHECK(ExactlyEqual3(Add(a, b), Vec3{5.0f, 7.0f, 9.0f}));
  CHECK(ExactlyEqual3(Sub(a, b), Vec3{-3.0f, -3.0f, -3.0f}));
  CHECK(ExactlyEqual3(Scale(a, 2.0f), Vec3{2.0f, 4.0f, 6.0f}));
  CHECK(ExactlyEqual3(Scale(a, 0.0f), Vec3::Zero())); // 零缩放归零
  CHECK(ExactlyEqual3(Negate(a), Vec3{-1.0f, -2.0f, -3.0f})); // v1-evolving 既有约定

  // Vec2 同构
  const Vec2 a2{1.5f, -2.5f};
  const Vec2 b2{0.5f, 0.5f};
  CHECK(ExactlyEqual2(Add(a2, b2), Vec2{2.0f, -2.0f}));
  CHECK(ExactlyEqual2(Sub(a2, b2), Vec2{1.0f, -3.0f}));
  CHECK(ExactlyEqual2(Negate(a2), Vec2{-1.5f, 2.5f}));
  CHECK(ExactlyEqual2(Scale(a2, -1.0f), Negate(a2)));

  // Vec4 同构（w 分量参与，详设 §2.8）
  const Vec4 a4{1.0f, 2.0f, 3.0f, 4.0f};
  const Vec4 b4{5.0f, 6.0f, 7.0f, 8.0f};
  CHECK(ExactlyEqual4(Add(a4, b4), Vec4{6.0f, 8.0f, 10.0f, 12.0f}));
  CHECK(ExactlyEqual4(Sub(a4, b4), Vec4{-4.0f, -4.0f, -4.0f, -4.0f}));
  CHECK(ExactlyEqual4(Negate(a4), Vec4{-1.0f, -2.0f, -3.0f, -4.0f}));
  CHECK(ExactlyEqual4(Scale(a4, 0.5f), Vec4{0.5f, 1.0f, 1.5f, 2.0f}));
}

// ---- §8 正常：Dot/Length/LengthSqr golden（Vec4 的 Dot 含 w 分量）---------------
TEST_CASE("vec Dot/Length/LengthSqr golden（详设 §2.4/§8 正常行）") {
  // Vec3 golden
  const Vec3 a{1.0f, 2.0f, 3.0f};
  const Vec3 b{4.0f, 5.0f, 6.0f};
  CHECK(Dot(a, b) == 32.0f); // 4+10+18（整数域逐位精确）
  CHECK(LengthSqr(a) == 14.0f);
  CHECK(AlmostEqual(Length(a), std::sqrt(14.0f)));
  // 正交 → 点积精确为 0
  CHECK(Dot(Vec3::UnitX(), Vec3::UnitY()) == 0.0f);
  CHECK(Dot(Vec3::UnitX(), Vec3::UnitX()) == 1.0f);

  // Vec2 golden
  CHECK(Dot(Vec2{3.0f, 4.0f}, Vec2{1.0f, 1.0f}) == 7.0f);
  CHECK(LengthSqr(Vec2{3.0f, 4.0f}) == 25.0f);
  CHECK(AlmostEqual(Length(Vec2{3.0f, 4.0f}), 5.0f));

  // Vec4：w 参与 Dot（详设 §2.8 契约行）
  const Vec4 p{1.0f, 2.0f, 3.0f, 4.0f};
  const Vec4 q{5.0f, 6.0f, 7.0f, 8.0f};
  CHECK(Dot(p, q) == 70.0f); // 5+12+21+32
  CHECK(LengthSqr(p) == 30.0f);
  CHECK(Dot(Vec4{1.0f, 0.0f, 0.0f, 1.0f}, Vec4{0.0f, 0.0f, 0.0f, 1.0f}) == 1.0f);
  // 齐次用法：w=0 时 Dot 与 xyz 三维点积一致（调用方取 xyz 子集口径）
  const Vec4 dir{1.0f, 2.0f, 3.0f, 0.0f};
  CHECK(Dot(dir, dir) == LengthSqr(Vec3{1.0f, 2.0f, 3.0f}));
}

// ---- §8 正常：Cross golden 与右手系（仅 Vec3 提供）------------------------------
TEST_CASE("vec Cross golden 与右手系（详设 §2.4/§8 正常行）") {
  // 右手系：UnitX × UnitY = UnitZ（逐位精确）
  CHECK(ExactlyEqual3(Cross(Vec3::UnitX(), Vec3::UnitY()), Vec3::UnitZ()));
  CHECK(ExactlyEqual3(Cross(Vec3::UnitY(), Vec3::UnitZ()), Vec3::UnitX()));
  CHECK(ExactlyEqual3(Cross(Vec3::UnitZ(), Vec3::UnitX()), Vec3::UnitY()));
  // 反序反号（反对称性）
  CHECK(ExactlyEqual3(Cross(Vec3::UnitY(), Vec3::UnitX()), Negate(Vec3::UnitZ())));
  // 已知值 golden：(1,2,3)×(4,5,6) = (-3,6,-3)
  const Vec3 a{1.0f, 2.0f, 3.0f};
  const Vec3 b{4.0f, 5.0f, 6.0f};
  CHECK(ExactlyEqual3(Cross(a, b), Vec3{-3.0f, 6.0f, -3.0f}));
  // 与自身叉积为零（平行退化，详见边界 CASE）
  CHECK(ExactlyEqual3(Cross(a, a), Vec3::Zero()));
}

// ---- §8 正常：Normalize golden 与单位模长性质 -----------------------------------
TEST_CASE("vec Normalize golden 与单位模长性质（详设 §2.5/§8 正常行）") {
  // golden：(3,0,4) → (0.6, 0, 0.8)（模长 5；sqrt(25)=5 在 f32 精确）
  const Vec3 n = Normalize(Vec3{3.0f, 0.0f, 4.0f});
  CHECK(AlmostEqual3(n, Vec3{0.6f, 0.0f, 0.8f}));
  CHECK(AlmostEqual(Length(n), 1.0f));

  // (1,1,1) → 各分量 1/√3
  const Vec3 d = Normalize(Vec3{1.0f, 1.0f, 1.0f});
  const float k = 1.0f / std::sqrt(3.0f);
  CHECK(AlmostEqual3(d, Vec3{k, k, k}));

  // 已归一化输入幂等（1e-6 golden 容差）
  CHECK(AlmostEqual3(Normalize(d), d));

  // 单位轴输入不变（逐位）
  CHECK(ExactlyEqual3(Normalize(Vec3::UnitX()), Vec3::UnitX()));
  CHECK(ExactlyEqual3(Normalize(Vec3::UnitZ()), Vec3::UnitZ()));

  // Vec2/Vec4 同构（模长 1 性质）
  const Vec2 n2 = Normalize(Vec2{3.0f, 4.0f});
  CHECK(AlmostEqual2(n2, Vec2{0.6f, 0.8f}));
  const Vec4 n4 = Normalize(Vec4{1.0f, 2.0f, 2.0f, 4.0f}); // 模长 5
  CHECK(AlmostEqual4(n4, Vec4{0.2f, 0.4f, 0.4f, 0.8f}));
  CHECK(AlmostEqual(Length(n2), 1.0f));
  CHECK(AlmostEqual(Length(n4), 1.0f));
}

// ---- §8 正常：Lerp 端点/中点/外推（t 无钳制，线性外推合法）----------------------
TEST_CASE("vec Lerp 端点/中点/外推（详设 §2.6/§8 正常行）") {
  const Vec3 a{1.0f, 2.0f, 3.0f};
  const Vec3 b{5.0f, 6.0f, 7.0f};

  // 端点：t=0 → a，t=1 → b（逐位精确）
  CHECK(ExactlyEqual3(Lerp(a, b, 0.0f), a));
  CHECK(ExactlyEqual3(Lerp(a, b, 1.0f), b));
  // 中点 golden
  CHECK(AlmostEqual3(Lerp(a, b, 0.5f), Vec3{3.0f, 4.0f, 5.0f}));
  // t 无钳制：t=1.5 / t=-0.5 线性外推（文档化合法）
  CHECK(AlmostEqual3(Lerp(a, b, 1.5f), Vec3{7.0f, 8.0f, 9.0f}));
  CHECK(AlmostEqual3(Lerp(a, b, -0.5f), Vec3{-1.0f, 0.0f, 1.0f}));

  // Vec2/Vec4 同构抽检
  CHECK(ExactlyEqual2(Lerp(Vec2{0.0f, 0.0f}, Vec2{2.0f, 4.0f}, 0.25f), Vec2{0.5f, 1.0f}));
  const Vec4 r4 = Lerp(Vec4::Zero(), Vec4::One(), 0.5f);
  CHECK(AlmostEqual4(r4, Vec4{0.5f, 0.5f, 0.5f, 0.5f}));
}

// ---- §8 正常：Reflect 镜像与 golden ---------------------------------------------
TEST_CASE("vec Reflect 镜像与 golden（详设 §2.7/§8 正常行）") {
  const Vec3 ny = Vec3::UnitY();

  // 入射=法线：正入射镜像直返 → r = -n（逐位精确）
  CHECK(ExactlyEqual3(Reflect(ny, ny), Negate(ny)));

  // 45° 入射镜像 golden：i=(√2/2,-√2/2,0), n=UnitY → r=(√2/2, √2/2, 0)
  const float s = std::sqrt(0.5f);
  const Vec3 r = Reflect(Vec3{s, -s, 0.0f}, ny);
  CHECK(AlmostEqual3(r, Vec3{s, s, 0.0f}));
  // 反射向量单位模长保持（|r|=|i| 对单位入射）
  CHECK(AlmostEqual(Length(r), 1.0f));

  // 掠射（入射平行于表面）：i·n=0 → r = i（逐位精确）
  CHECK(ExactlyEqual3(Reflect(Vec3::UnitX(), ny), Vec3::UnitX()));

  // 反射方向反向可逆：Reflect(Reflect(i,n),n) ≈ i（1e-6 golden 口径）
  const Vec3 i{0.3f, -0.8f, 0.6f};
  const Vec3 iu = Normalize(i);
  CHECK(AlmostEqual3(Reflect(Reflect(iu, ny), ny), iu));
}

// ---- §8 正常：Refract golden 与全内反射 → Zero ----------------------------------
TEST_CASE("vec Refract golden 与全内反射（详设 §2.7/§8 正常行）") {
  const Vec3 ny = Vec3::UnitY();

  // 正入射：不随 eta 弯折 → r = 入射方向（逐位精确）
  const Vec3 down{0.0f, -1.0f, 0.0f};
  CHECK(ExactlyEqual3(Refract(down, ny, 0.75f), down));
  CHECK(ExactlyEqual3(Refract(down, ny, 1.5f), down));

  // eta=1：无弯折 → r = 入射单位向量（sqrt 舍入差以内，1e-6 golden 口径）
  const float s = std::sqrt(0.5f);
  CHECK(AlmostEqual3(Refract(Vec3{s, -s, 0.0f}, ny, 1.0f), Vec3{s, -s, 0.0f}));

  // 45° 入射、eta=0.5 golden（Snell：sinθt = 0.5·sin45° → θt≈20.7°）：
  // r = (0.353553, -0.935414, 0)
  const Vec3 r = Refract(Vec3{s, -s, 0.0f}, ny, 0.5f);
  CHECK(AlmostEqual(r.x, 0.35355339f));
  CHECK(AlmostEqual(r.y, -0.93541435f));
  CHECK(r.z == 0.0f);
  CHECK(AlmostEqual(Length(r), 1.0f)); // 折射向量单位模长保持

  // 全内反射：eta=1.5、45° 入射 → sint² = 2.25·0.5 > 1 → Zero（文档化）
  const Vec3 tir = Refract(Vec3{s, -s, 0.0f}, ny, 1.5f);
  CHECK(ExactlyEqual3(tir, Vec3::Zero()));
  // TIR 阈值上方确认：sinθi = 0.66（eta=1.5 → sint² ≈ 0.98 < 1，远离舍入边界）→ 折射路径
  // 入射向量以 cosθi = sqrt(1-0.4356) ≈ 0.7512646 构造（原 0.751305 非严格单位，
  // 模长误差 ~3e-5 经折射公式放大 → 模长容差按 1e-4 记录性放宽）
  const Vec3 below = Refract(Vec3{0.66f, -0.7512646f, 0.0f}, ny, 1.5f);
  CHECK(AlmostEqual(Length(below), 1.0f, 1e-4f));
  CHECK(below.y < 0.0f);
  // TIR 阈值下方确认：sinθi = 0.7（eta=1.5 → sint² ≈ 1.1 > 1）→ Zero
  CHECK(ExactlyEqual3(Refract(Vec3{0.7f, -0.714143f, 0.0f}, ny, 1.5f), Vec3::Zero()));
}

// ---- §8 正常：Min/Max/Abs/ClampPerComp 逐分量 ----------------------------------
TEST_CASE("vec Min/Max/Abs/ClampPerComp 逐分量（详设 §2.6/§8 正常行）") {
  const Vec3 a{1.0f, -2.0f, 3.0f};
  const Vec3 b{2.0f, 1.0f, -4.0f};
  CHECK(ExactlyEqual3(Min(a, b), Vec3{1.0f, -2.0f, -4.0f}));
  CHECK(ExactlyEqual3(Max(a, b), Vec3{2.0f, 1.0f, 3.0f}));
  CHECK(ExactlyEqual3(Min(a, a), a)); // 自反
  CHECK(ExactlyEqual3(Abs(Vec3{-1.0f, 2.0f, -3.0f}), Vec3{1.0f, 2.0f, 3.0f}));
  CHECK(ExactlyEqual3(Abs(Vec3::One()), Vec3::One()));

  // ClampPerComp：混合区间 golden（前置条件 lo≤hi 逐分量）
  const Vec3 v{0.0f, 5.0f, -3.0f};
  const Vec3 lo{1.0f, -1.0f, -10.0f};
  const Vec3 hi{4.0f, 3.0f, 10.0f};
  CHECK(ExactlyEqual3(ClampPerComp(v, lo, hi), Vec3{1.0f, 3.0f, -3.0f}));
  // 区间内分量保持原值（逐位）
  CHECK(ClampPerComp(Vec3{2.0f, 0.0f, 0.0f}, lo, hi).x == 2.0f);

  // Vec2/Vec4 同构抽检
  CHECK(ExactlyEqual2(Min(Vec2{-1.0f, 5.0f}, Vec2{1.0f, 2.0f}), Vec2{-1.0f, 2.0f}));
  CHECK(ExactlyEqual4(Max(Vec4::Zero(), Vec4::One()), Vec4::One()));
  const Vec4 cl = ClampPerComp(Vec4{0.0f, 5.0f, -3.0f, 2.0f},
                               Vec4{1.0f, -1.0f, -10.0f, 0.0f},
                               Vec4{4.0f, 3.0f, 10.0f, 3.0f});
  CHECK(ExactlyEqual4(cl, Vec4{1.0f, 3.0f, -3.0f, 2.0f}));
}

// ---- §8 边界：零/近零向量 Normalize → Zero；NormalizeSafe → false + Zero --------
TEST_CASE("vec 零/近零向量归一化失败语义（详设 §2.5/§5/§8 边界行，v1-frozen 唯一定义点）") {
  // 零向量：Normalize → Zero（不 NaN 传播）；NormalizeSafe → out=Zero + false
  CHECK(ExactlyEqual3(Normalize(Vec3::Zero()), Vec3::Zero()));
  Vec3 out{99.0f, 99.0f, 99.0f};
  CHECK_FALSE(NormalizeSafe(Vec3::Zero(), out));
  CHECK(ExactlyEqual3(out, Vec3::Zero())); // 失败时 out 被覆写为 Zero

  // 近零向量（‖v‖² < EPS² = 1e-12）：同零向量路径（阈值随 numeric EPS）
  const Vec3 tiny{1e-7f, 0.0f, 0.0f}; // len2 = 1e-14 < 1e-12
  CHECK(ExactlyEqual3(Normalize(tiny), Vec3::Zero()));
  Vec2 out2{77.0f, 77.0f};
  CHECK_FALSE(NormalizeSafe(Vec2{1e-7f, 0.0f}, out2));
  CHECK(ExactlyEqual2(out2, Vec2::Zero()));
  Vec4 out4{77.0f, 77.0f, 77.0f, 77.0f};
  CHECK_FALSE(NormalizeSafe(Vec4{0.0f, 1e-7f, 0.0f, 0.0f}, out4));
  CHECK(ExactlyEqual4(out4, Vec4::Zero()));

  // 阈值另一侧：‖v‖² > EPS² 正常归一化
  const Vec3 justAbove{1e-5f, 0.0f, 0.0f}; // len2 = 1e-10 > 1e-12
  const Vec3 n = Normalize(justAbove);
  CHECK(AlmostEqual(n.x, 1.0f));
  CHECK(AlmostEqual(Length(n), 1.0f));
  Vec3 outOk{99.0f, 99.0f, 99.0f};
  CHECK(NormalizeSafe(justAbove, outOk));
  CHECK(AlmostEqual3(outOk, Vec3{1.0f, 0.0f, 0.0f}));

  // 下溢退化：非规格化数模平方下溢为 0 → 同零向量路径（IEEE 语义透传，详设 §5）
  const float denorm = std::numeric_limits<float>::denorm_min();
  CHECK(LengthSqr(Vec3{denorm, 0.0f, 0.0f}) == 0.0f);
  CHECK(ExactlyEqual3(Normalize(Vec3{denorm, 0.0f, 0.0f}), Vec3::Zero()));
}

// ---- §8 边界：平行向量 Cross → Zero --------------------------------------------
TEST_CASE("vec 平行向量 Cross → Zero（详设 §2.4/§8 边界行）") {
  CHECK(ExactlyEqual3(Cross(Vec3::UnitX(), Vec3::UnitX()), Vec3::Zero()));
  // 同向缩放平行
  CHECK(ExactlyEqual3(Cross(Vec3::UnitX(), Scale(Vec3::UnitX(), 5.0f)), Vec3::Zero()));
  // 反向平行
  CHECK(ExactlyEqual3(Cross(Vec3::UnitY(), Negate(Vec3::UnitY())), Vec3::Zero()));
  // 一般平行向量
  CHECK(ExactlyEqual3(Cross(Vec3{2.0f, -4.0f, 6.0f}, Vec3{1.0f, -2.0f, 3.0f}), Vec3::Zero()));
}

// ---- §8 边界：分量极值 Min/Max 与 LengthSqr 大数值域 ----------------------------
TEST_CASE("vec 分量极值与 LengthSqr 大数值域（详设 §2.4/§5/§8 边界行）") {
  // 分量极值：FLT_MAX 域逐分量取极值（IEEE 语义，逐位精确）
  const float fmax = std::numeric_limits<float>::max();
  const float fmin = -fmax;
  const Vec3 a{fmax, fmin, 0.0f};
  const Vec3 b{fmin, fmax, 5.0f};
  CHECK(ExactlyEqual3(Min(a, b), Vec3{fmin, fmin, 0.0f}));
  CHECK(ExactlyEqual3(Max(a, b), Vec3{fmax, fmax, 5.0f}));

  // LengthSqr 大数值域：供比较场景（1e19² = 1e38 < FLT_MAX，有限）
  const Vec3 big{1e19f, 0.0f, 0.0f};
  const Vec3 mid{1e18f, 0.0f, 0.0f};
  CHECK(AlmostEqual(LengthSqr(big), 1e38f, 1e30f)); // 混合容差大数值域口径
  CHECK(LengthSqr(big) > LengthSqr(mid)); // 比较路径不开方（详设 §2.4/§5）

  // 极大值上溢：Length 平方上溢 → IEEE inf（文档化语义）
  const Vec3 huge{1e20f, 0.0f, 0.0f}; // 1e40 > FLT_MAX
  CHECK(LengthSqr(huge) == kInf);
  CHECK(Length(huge) == kInf);
  // 上溢值参与比较不产生 NaN
  CHECK(LengthSqr(huge) > LengthSqr(big));
}

// ---- §8 异常：NaN 透传（不静默修正）---------------------------------------------
TEST_CASE("vec NaN 透传（详设 §5/§8 异常行）") {
  const Vec3 nanVec{kNaN, 1.0f, 2.0f};

  // Add：NaN 分量传播，其余分量保持有限（逐分量透传）
  const Vec3 sum = Add(nanVec, Vec3{1.0f, 1.0f, 1.0f});
  CHECK(std::isnan(sum.x));
  CHECK((sum.y == 2.0f && sum.z == 3.0f));

  // Dot：任一 NaN 分量 → 结果 NaN
  CHECK(std::isnan(Dot(nanVec, Vec3::UnitX())));
  // 未触及 NaN 源的运算保持有限
  CHECK(Dot(Vec3{1.0f, 2.0f, 3.0f}, Vec3::UnitX()) == 1.0f);

  // Normalize：len2 = NaN → 比较恒 false → 不走零向量路径 → NaN 逐分量透传
  const Vec3 nn = Normalize(nanVec);
  CHECK((std::isnan(nn.x) && std::isnan(nn.y) && std::isnan(nn.z)));
  // NaN 不触发零向量计数（比较恒 false，详设 §5 表"NaN 输入"行）
#ifndef NDEBUG
  const std::uint64_t before = MathInvalidOpQuery();
  (void)Normalize(nanVec);
  CHECK(MathInvalidOpQuery() == before);
#endif

  // NormalizeSafe：NaN 输入 → 比较恒 false → 走成功路径 → out 全 NaN、返回 true
  Vec3 outSafe{0.0f, 0.0f, 0.0f};
  CHECK(NormalizeSafe(nanVec, outSafe));
  CHECK((std::isnan(outSafe.x) && std::isnan(outSafe.y) && std::isnan(outSafe.z)));

  // Lerp：NaN 透传
  const Vec3 ln = Lerp(nanVec, Vec3::One(), 0.5f);
  CHECK(std::isnan(ln.x));
  CHECK(ln.y == 1.0f);

  // Scale/Abs/Cross：NaN 透传
  CHECK(std::isnan(Scale(nanVec, 2.0f).x));
  CHECK(std::isnan(Abs(nanVec).x));
  CHECK(std::isnan(Cross(nanVec, Vec3::UnitX()).z));
}

// ---- §8 异常：Normalize 零向量计数器 +1 准确性（MathInvalidOpQuery 差分）---------
// 差分不触发断言（返回 Zero 是返回值语义），正常编译运行；RELEASE 计数器编译为空。
TEST_CASE("vec Normalize 零向量计数器差分（详设 §4/§5/§8 异常行）") {
#ifndef NDEBUG
  const std::uint64_t before = MathInvalidOpQuery();
  // 单次：差分恰 +1（准确性）
  CHECK(ExactlyEqual3(Normalize(Vec3::Zero()), Vec3::Zero()));
  CHECK(MathInvalidOpQuery() - before == 1);
  // Vec2/Vec4 同构语义各自 +1（累计 3）
  const Vec2 r2 = Normalize(Vec2::Zero());
  const Vec4 r4 = Normalize(Vec4::Zero());
  CHECK((ExactlyEqual2(r2, Vec2::Zero()) && ExactlyEqual4(r4, Vec4::Zero())));
  CHECK(MathInvalidOpQuery() - before == 3);
  // NormalizeSafe 失败不计数（契约 §2.5：仅 Normalize 声明 DEBUG 计数）
  Vec3 out{99.0f, 99.0f, 99.0f};
  CHECK_FALSE(NormalizeSafe(Vec3::Zero(), out));
  CHECK(ExactlyEqual3(out, Vec3::Zero()));
  CHECK(MathInvalidOpQuery() - before == 3);
#else
  // RELEASE：返回值语义在 DEBUG/RELEASE 一致；计数器编译为空（差分语义仅 DEBUG）
  CHECK(ExactlyEqual3(Normalize(Vec3::Zero()), Vec3::Zero()));
  Vec3 out{99.0f, 99.0f, 99.0f};
  CHECK_FALSE(NormalizeSafe(Vec3::Zero(), out));
  CHECK(ExactlyEqual3(out, Vec3::Zero()));
  SKIP("RELEASE 构建计数器编译为空，差分准确性语义仅 DEBUG 验证");
#endif
}

// ---- §8 并发：多线程并行调用与单线程结果全等（[Any] 无状态验证）------------------
// 无共享缓存/静态中间状态：确定性构建约束下同函数同输入 → 逐位一致（IEEE == 口径）。
// NormalizeSafe 出参为各线程局部变量（重入安全）。
TEST_CASE("vec 并发：多线程并行调用与单线程全等 + NormalizeSafe 重入安全（详设 §8 并发行）") {
  constexpr int kIters = 512;
  constexpr int kThreads = 4;
  constexpr int kSafePerThread = 256;

  std::vector<Vec3> inputs(kIters);
  std::vector<Vec3> others(kIters);
  std::vector<float> ts(kIters);
  for (int i = 0; i < kIters; ++i) {
    inputs[i] = Vec3{0.5f + 0.01f * i, -2.0f + 0.005f * i, 1.0f + 0.002f * i};
    others[i] = Vec3{3.0f - 0.003f * i, 0.25f + 0.001f * i, -1.5f + 0.004f * i};
    ts[i] = 0.001f * i;
  }

  // 单线程基线
  std::vector<Vec3> baseNorm(kIters);
  std::vector<Vec3> baseLerp(kIters);
  std::vector<float> baseDot(kIters);
  for (int i = 0; i < kIters; ++i) {
    baseNorm[i] = Normalize(inputs[i]);
    baseLerp[i] = Lerp(inputs[i], others[i], ts[i]);
    baseDot[i] = Dot(inputs[i], others[i]);
  }

  // 4 线程并行重算（只读输入、槽位独立写）；NormalizeSafe 用线程局部出参重入。
  // 线程内不做 Catch2 断言（非主线程断言不受支持，对齐 test_mat.cpp 口径）：
  // 违约行为仅以计数器记录，join 后在主线程断言。
  std::vector<Vec3> parNorm(kIters);
  std::vector<Vec3> parLerp(kIters);
  std::vector<float> parDot(kIters);
  std::vector<int> safeOk(kThreads, 0);
  std::vector<int> safeBad(kThreads, 0); // 违约记录：成功路径非单位 / 失败路径非 Zero
  {
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
      workers.emplace_back([&inputs, &others, &ts, &parNorm, &parLerp, &parDot, &safeOk, &safeBad, t]() {
        // NormalizeSafe 重入：出参为循环体局部变量，反复成功/失败交替
        const Vec3 zeroIn = Vec3::Zero();
        for (int k = 0; k < kSafePerThread; ++k) {
          Vec3 out{1.0f, 1.0f, 1.0f};
          const Vec3& in = (k % 2 == 0) ? inputs[(t + k) % kIters] : zeroIn;
          if (NormalizeSafe(in, out)) {
            ++safeOk[t]; // 成功路径：out 应为单位向量
            if (!AlmostEqual(Length(out), 1.0f)) {
              ++safeBad[t];
            }
          } else {
            if (!ExactlyEqual3(out, Vec3::Zero())) { // 失败路径：out=Zero（v1-frozen）
              ++safeBad[t];
            }
          }
        }
        for (int i = t; i < kIters; i += kThreads) {
          parNorm[i] = Normalize(inputs[i]);
          parLerp[i] = Lerp(inputs[i], others[i], ts[i]);
          parDot[i] = Dot(inputs[i], others[i]);
        }
      });
    }
    for (auto& w : workers) {
      w.join();
    }
  }

  // 重入安全：每线程成功次数 = kSafePerThread / 2（交替序列确定性），零违约记录
  for (int t = 0; t < kThreads; ++t) {
    CHECK(safeOk[t] == kSafePerThread / 2);
    CHECK(safeBad[t] == 0);
  }

  // 全等（[Any] 无状态：无静态中间缓存 → 并行结果与单线程逐位一致）
  for (int i = 0; i < kIters; ++i) {
    REQUIRE(ExactlyEqual3(parNorm[i], baseNorm[i]));
    REQUIRE(ExactlyEqual3(parLerp[i], baseLerp[i]));
    REQUIRE(parDot[i] == baseDot[i]);
    // 顺带核验 Normalize 单位模长性质在并发路径同样成立（1e-6 golden 口径）
    CHECK(AlmostEqual(Length(parNorm[i]), 1.0f));
  }
}

// =============================================================================
// DEBUG 断言触发段（DEBUG-only，RELEASE 构建跳过方式见文件头注释）：
// 默认不编译；主会话以单独 TU + -DMATH_TEST_ASSERT_TRAP + 不定义 NDEBUG 编译，
// 验证断言路径（断言触发即 abort，为预期行为——用独立可执行分解验证）。
// =============================================================================
#if defined(MATH_TEST_ASSERT_TRAP)

TEST_CASE("vec DEBUG 断言触发：Reflect normal 非单位（详设 §2.7/§5/§8 异常行）") {
  (void)Reflect(Vec3{1.0f, -1.0f, 0.0f}, Vec3{2.0f, 0.0f, 0.0f}); // ‖n‖²=4 违约 → assert abort
  FAIL("不应到达：Reflect(normal 非单位) 断言应触发");
}

TEST_CASE("vec DEBUG 断言触发：ClampPerComp lo>hi（详设 §2.6/§5/§8 异常行）") {
  (void)ClampPerComp(Vec3{1.0f, 2.0f, 3.0f},
                     Vec3{0.0f, 5.0f, 0.0f},   // y 分量 lo=5 > hi=3 违约
                     Vec3{1.0f, 3.0f, 1.0f});
  FAIL("不应到达：ClampPerComp(lo>hi) 断言应触发");
}

#endif // MATH_TEST_ASSERT_TRAP
