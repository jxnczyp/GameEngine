// =============================================================================
// Math 叶子单元测试：geometry（AABB/Sphere/Plane/Ray/RayHit 几何基元与求交）
// 详设路径：docs/math/geometry_detailed_design.md（v1.0，冻结落卷 2026-11-29）§8 单元测试清单
// 契约锚点：父详设 docs/math_module_detailed_design.md §2.1/§2.3/§5；
//           split_L1.md §2 L1-2 / §4 依赖子图 / §5 统一禁令 / §6 表 #5
// 被测头（只读，本文件禁止改动）：include/math/geometry.hpp；
// 依赖头 vec/numeric 仅作类型与 AlmostEqual/EPS 消费。
//
// 编译预期（主会话）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_geometry.cpp -o test_geometry
//   （Catch2 v3 amalgamated 自带 main，无需 CATCH_CONFIG_MAIN）
//
// DEBUG 断言触发类用例：集中在本文件末尾 #if defined(MATH_TEST_ASSERT_TRAP)
// 独立编译段（Ray.dir/AABB 不变量/Sphere 半径/Plane 法线非法输入断言会 abort，
// 不能用 Catch2 移除机制表达）。验证方式：单独 TU + 该宏、不定义 NDEBUG 编译运行：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -DMATH_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_geometry.cpp -o test_geometry_asserts
// RELEASE 构建跳过方式：不定义 MATH_TEST_ASSERT_TRAP 即整段不编译；默认构建
// （本文件主体）在 DEBUG/RELEASE 下均不触发任何断言，可安全运行
// （§5 NaN 断言保护路径的用例以 #ifdef NDEBUG 分支 + SKIP 显式分流）。
//
// 性能锚点豁免登记（归 M1 回归基准集，不入本文件，详设 §8 性能行）：
//   - AABB::Transformed <40ns 锚点（父详设 §6 行 6）；
//   - 本叶子作为 frustum 叶子 10^7 次 Frustum-AABB 压测的被调方参与回归基准
//     （归账 frustum 叶子，详设 §6 压测分配）。
//
// 合规静态扫描登记（rg 扫描，本叶执行；详设 §8 合规行——静态检查项，非运行时用例）：
//   - include/math/geometry.hpp include 集 = cassert/cmath/limits + mat/numeric/vec：
//     零 frustum/rand include（DAG 无反向边；geometry→frustum 单向由 frustum 侧落实）✔
//   - 零引擎模块 include（含 Core，M-ARB-5）✔
//   - 零平台 OS 条件编译宏（DEP-R03，模式 __APPLE__/_WIN32/__linux/_MSC_VER
//     等扫描零命中）✔
//   - 零 Result/哨兵模式扫描：失败表达唯一为 RayHit{hit=false}（t 确定性填 0.0f，
//     非 NaN/负哨兵，详设 §2.7 唯一定义点）✔
//   - "Frustum" 字样仅出现于头注释排除声明文本（§2.8），零类型/符号引用 ✔
// =============================================================================

#include <catch_amalgamated.hpp>

#include <cmath>
#include <cstring>
#include <limits>
#include <thread>
#include <type_traits>
#include <vector>

#include "math/geometry.hpp"
#include "math/numeric.hpp"

using namespace engine::math;

namespace {

// 容差比较辅助（对齐 numeric.hpp::AlmostEqual，1e-6 golden 口径）
bool AlmostEqual3(Vec3 a, Vec3 b, float tol = 1e-6f) noexcept {
  return AlmostEqual(a.x, b.x, tol) && AlmostEqual(a.y, b.y, tol) &&
         AlmostEqual(a.z, b.z, tol);
}

const float kNaN = std::numeric_limits<float>::quiet_NaN();
const float kInf = std::numeric_limits<float>::infinity();

// 逐位全等辅助（vec 叶子未提供 operator==；并发全等口径用，IEEE == 语义）
bool ExactlyEqual3(Vec3 a, Vec3 b) noexcept {
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

bool ExactlyEqualHit(RayHit a, RayHit b) noexcept {
  if (a.hit != b.hit) return false;
  if (a.hit) return a.t == b.t;
  // 未命中时 t 可能是 IEEE 退化 NaN（NaN != NaN）——逐位全等口径
  return std::memcmp(&a.t, &b.t, sizeof(float)) == 0;
}

// ---- §8 正常行：Ray-AABB 暴力参考实现（与 slab 法相互独立的口径）----------------
// 口径：起点在盒内（Contains 边界含）→ t=0；否则对 6 个面逐一做射线-平面求交，
// 交点落在面矩形内（含 1e-5 边界容差）且 t≥0 者取最小 t。
struct RefHit {
  bool hit;
  float t;
};

RefHit RefIntersectAABB(Ray r, AABB b) noexcept {
  if (Contains(b, r.origin)) {
    return RefHit{true, 0.0f};
  }
  bool found = false;
  float best = 0.0f;
  for (int axis = 0; axis < 3; ++axis) {
    for (int side = 0; side < 2; ++side) {
      const float planeCoord =
          side == 0 ? (axis == 0 ? b.min.x : axis == 1 ? b.min.y : b.min.z)
                    : (axis == 0 ? b.max.x : axis == 1 ? b.max.y : b.max.z);
      const float o = axis == 0 ? r.origin.x : axis == 1 ? r.origin.y : r.origin.z;
      const float d = axis == 0 ? r.dir.x : axis == 1 ? r.dir.y : r.dir.z;
      if (std::fabs(d) < 1e-8f) {
        continue; // 射线与该面平行：无唯一交点，由其余面覆盖
      }
      const float t = (planeCoord - o) / d;
      if (t < 0.0f) {
        continue;
      }
      const Vec3 p = Add(r.origin, Scale(r.dir, t));
      bool inside = true;
      for (int a2 = 0; a2 < 3; ++a2) {
        if (a2 == axis) {
          continue;
        }
        const float lo = a2 == 0 ? b.min.x : a2 == 1 ? b.min.y : b.min.z;
        const float hi = a2 == 0 ? b.max.x : a2 == 1 ? b.max.y : b.max.z;
        const float pv = a2 == 0 ? p.x : a2 == 1 ? p.y : p.z;
        if (pv < lo - 1e-5f || pv > hi + 1e-5f) {
          inside = false;
          break;
        }
      }
      if (inside && (!found || t < best)) {
        found = true;
        best = t;
      }
    }
  }
  return RefHit{found, best};
}

// ---- §8 正常行：AABB::Transformed 逐角点参考实现（独立复推）----------------------
AABB RefTransformed(AABB b, Mat4 m) noexcept {
  const Vec3 corners[8] = {
      Vec3{b.min.x, b.min.y, b.min.z}, Vec3{b.max.x, b.min.y, b.min.z},
      Vec3{b.min.x, b.max.y, b.min.z}, Vec3{b.max.x, b.max.y, b.min.z},
      Vec3{b.min.x, b.min.y, b.max.z}, Vec3{b.max.x, b.min.y, b.max.z},
      Vec3{b.min.x, b.max.y, b.max.z}, Vec3{b.max.x, b.max.y, b.max.z}};
  AABB out{MulPoint(m, corners[0]), MulPoint(m, corners[0])};
  for (int i = 1; i < 8; ++i) {
    const Vec3 p = MulPoint(m, corners[i]);
    out.min = Min(out.min, p);
    out.max = Max(out.max, p);
  }
  return out;
}

} // namespace

// ---- §8 布局：测试内复核断言（v1-frozen 唯一定义点的测试锚点）--------------------
static_assert(sizeof(AABB) == 24 && alignof(AABB) == 4, "AABB layout is v1-frozen: 24B/4");
static_assert(sizeof(Sphere) == 16 && alignof(Sphere) == 4, "Sphere layout is v1-frozen: 16B/4");
static_assert(sizeof(Plane) == 16 && alignof(Plane) == 4, "Plane layout is v1-frozen: 16B/4");
static_assert(sizeof(Ray) == 24 && alignof(Ray) == 4, "Ray layout is v1-frozen: 24B/4");
static_assert(std::is_trivially_copyable_v<AABB> && std::is_trivially_copyable_v<Sphere> &&
                  std::is_trivially_copyable_v<Plane> && std::is_trivially_copyable_v<Ray> &&
                  std::is_trivially_copyable_v<RayHit>,
              "五类型必须 trivially copyable（memmove 安全, MEM-R08）");
// 无指针/引用成员扫描（模式检查，详设 §3/§8 布局行）
static_assert(!std::is_pointer_v<decltype(AABB::min)> && !std::is_reference_v<decltype(AABB::min)> &&
                  !std::is_pointer_v<decltype(AABB::max)> && !std::is_reference_v<decltype(AABB::max)> &&
                  !std::is_pointer_v<decltype(Sphere::center)> && !std::is_reference_v<decltype(Sphere::center)> &&
                  !std::is_pointer_v<decltype(Plane::normal)> && !std::is_reference_v<decltype(Plane::normal)> &&
                  !std::is_pointer_v<decltype(Ray::origin)> && !std::is_reference_v<decltype(Ray::origin)> &&
                  !std::is_pointer_v<decltype(Ray::dir)> && !std::is_reference_v<decltype(Ray::dir)>,
              "geometry 五类型不得含指针/引用成员");

TEST_CASE("geometry 布局冻结锚点与类型常量（详设 §8 布局行）") {
  // 编译期断言已在上方面定；此处再留运行期复核（供日志可见性）
  STATIC_REQUIRE((sizeof(AABB) == 24 && alignof(AABB) == 4));
  STATIC_REQUIRE((sizeof(Sphere) == 16 && alignof(Sphere) == 4));
  STATIC_REQUIRE((sizeof(Plane) == 16 && alignof(Plane) == 4));
  STATIC_REQUIRE((sizeof(Ray) == 24 && alignof(Ray) == 4));
  STATIC_REQUIRE(sizeof(RayHit) == 8); // bool + f32（值语义载体，详设 §2.7）
  STATIC_REQUIRE(std::is_trivially_copyable_v<RayHit>);
  STATIC_REQUIRE(std::is_trivially_destructible_v<AABB>);

  // §2.2 AABB::Empty：inverted 约定（min=+inf, max=-inf）
  const AABB e = AABB::Empty();
  CHECK((e.min.x == kInf && e.min.y == kInf && e.min.z == kInf));
  CHECK((e.max.x == -kInf && e.max.y == -kInf && e.max.z == -kInf));

  // §2.2 Sphere::Empty：radius<0（仅供 frustum 全包含优化通道；本叶入口 DEBUG 拒绝，
  // 此处仅核常量形态，不进入求交入口）
  CHECK(Sphere::Empty().radius < 0.0f);
}

// ---- §8 正常/边界：AABB Intersects/Contains golden + 相切/边界含 ----------------
TEST_CASE("geometry AABB Intersects/Contains golden 与相切边界（详设 §8 正常/边界行）") {
  const AABB a{Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 2.0f, 3.0f}};
  const AABB overlap{Vec3{0.5f, 1.0f, 2.0f}, Vec3{2.0f, 3.0f, 4.0f}};
  const AABB disjoint{Vec3{5.0f, 5.0f, 5.0f}, Vec3{6.0f, 6.0f, 6.0f}};
  const AABB tangent{Vec3{1.0f, 0.0f, 0.0f}, Vec3{2.0f, 3.0f, 3.0f}}; // 共享 x=1 面

  // golden：相交/不相交
  CHECK(Intersects(a, overlap));
  CHECK(Intersects(overlap, a)); // 对称
  CHECK(!Intersects(a, disjoint));
  CHECK(!Intersects(disjoint, a));

  // 边界：相切（边界接触=真，详设 §2.3，与 frustum 侧判 EPS 口径一致）
  CHECK(Intersects(a, tangent));
  CHECK(Intersects(tangent, a));

  // golden：点包含（边界含）
  CHECK(Contains(a, Vec3{0.5f, 1.0f, 2.9f}));
  CHECK(Contains(a, Vec3{0.0f, 0.0f, 0.0f})); // min 角点
  CHECK(Contains(a, Vec3{1.0f, 2.0f, 3.0f})); // max 角点
  CHECK(!Contains(a, Vec3{1.1f, 1.0f, 1.0f}));
  CHECK(!Contains(a, Vec3{-0.0f - 1e-6f, 1.0f, 1.0f}));
}

// ---- §8 正常/边界：AABB Merge golden + Empty 恒等元 ------------------------------
TEST_CASE("geometry AABB Merge golden 与 Empty 恒等元（详设 §8 正常/边界行）") {
  const AABB a{Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 2.0f, 3.0f}};
  const AABB b{Vec3{-1.0f, 0.5f, 2.0f}, Vec3{2.0f, 3.0f, 4.0f}};

  const AABB golden{Vec3{-1.0f, 0.0f, 0.0f}, Vec3{2.0f, 3.0f, 4.0f}};
  const AABB m = Merge(a, b);
  CHECK(AlmostEqual3(m.min, golden.min));
  CHECK(AlmostEqual3(m.max, golden.max));
  CHECK((ExactlyEqual3(Merge(a, a).min, a.min) && ExactlyEqual3(Merge(a, a).max, a.max))); // 自并恒等（Vec3 无 operator==，用测试内 ExactlyEqual3）

  // §2.2/§2.3：inverted 空包围体参与合并 = 恒等元（逐位精确）
  const AABB e = AABB::Empty();
  const AABB ea = Merge(e, a);
  CHECK((ExactlyEqual3(ea.min, a.min) && ExactlyEqual3(ea.max, a.max)));
  const AABB ae = Merge(a, e);
  CHECK((ExactlyEqual3(ae.min, a.min) && ExactlyEqual3(ae.max, a.max)));
  const AABB ee = Merge(e, e);
  CHECK((ExactlyEqual3(ee.min, e.min) && ExactlyEqual3(ee.max, e.max))); // 空并空仍空
}

// ---- §8 正常：AABB Transformed golden + 逐角点参考实现一致 ----------------------
TEST_CASE("geometry AABB Transformed golden 与参考实现一致（详设 §8 正常行）") {
  const AABB box{Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 2.0f, 3.0f}};

  // golden①：单位矩阵恒等（逐位精确）
  const AABB tI = Transformed(box, Mat4::Identity());
  CHECK((ExactlyEqual3(tI.min, box.min) && ExactlyEqual3(tI.max, box.max)));

  // golden②：纯缩放+平移（无旋转）：(0,0,0)-(1,2,3) → (10,20,30)-(12,26,42)
  const Mat4 st = Transform(Vec3{10.0f, 20.0f, 30.0f}, Identity(), Vec3{2.0f, 3.0f, 4.0f});
  const AABB t1 = Transformed(box, st);
  CHECK(AlmostEqual3(t1.min, Vec3{10.0f, 20.0f, 30.0f}));
  CHECK(AlmostEqual3(t1.max, Vec3{12.0f, 26.0f, 42.0f}));

  // golden③：绕 Z 轴 90° 旋转：(0,0,0)-(1,2,3) → (-2,0,0)-(0,1,3)
  const Mat4 rz{Vec4{0.0f, 1.0f, 0.0f, 0.0f},
                Vec4{-1.0f, 0.0f, 0.0f, 0.0f},
                Vec4{0.0f, 0.0f, 1.0f, 0.0f},
                Vec4{0.0f, 0.0f, 0.0f, 1.0f}};
  const AABB t2 = Transformed(box, rz);
  CHECK(AlmostEqual3(t2.min, Vec3{-2.0f, 0.0f, 0.0f}));
  CHECK(AlmostEqual3(t2.max, Vec3{0.0f, 1.0f, 3.0f}));

  // 参考实现一致：一般 TRS（旋转 + 非均匀缩放 + 平移），1e-6 golden 容差
  const Mat4 trs = Transform(Vec3{-3.0f, 0.5f, 7.0f},
                             FromEuler(0.4f, -0.9f, 1.2f),
                             Vec3{1.5f, 0.5f, 2.0f});
  const AABB t3 = Transformed(box, trs);
  const AABB ref = RefTransformed(box, trs);
  CHECK(AlmostEqual3(t3.min, ref.min));
  CHECK(AlmostEqual3(t3.max, ref.max));

  // inverted 空包围体：契约未规定 Transformed(Empty) 语义。现状记录（观察项 G-4）：
  // 角点为 (±inf) 混合对，MulPoint 齐次 w 路径 0·inf=NaN → 结果为全 NaN 盒，
  // 不触发入口断言也不崩溃。此处仅核"NaN 透传不崩溃"，非契约 golden。
  const AABB tEmpty = Transformed(AABB::Empty(), st);
  CHECK((std::isnan(tEmpty.min.x) && std::isnan(tEmpty.max.x)));
}

// ---- §8 正常/边界：AABB Surface/Volume golden + Empty=0 -------------------------
TEST_CASE("geometry AABB Surface/Volume golden 与 Empty=0（详设 §8 正常/边界行）") {
  const AABB a{Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 2.0f, 3.0f}}; // 1×2×3
  CHECK(AlmostEqual(Surface(a), 22.0f)); // 2*(2+6+3)
  CHECK(AlmostEqual(Volume(a), 6.0f));

  const AABB unit{Vec3::Zero(), Vec3{1.0f, 1.0f, 1.0f}};
  CHECK(AlmostEqual(Surface(unit), 6.0f));
  CHECK(AlmostEqual(Volume(unit), 1.0f));

  const AABB flat{Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 1.0f}}; // 退化：ey=0
  CHECK(AlmostEqual(Volume(flat), 0.0f));
  CHECK(AlmostEqual(Surface(flat), 2.0f));

  // 边界：inverted 空包围体 → Surface/Volume = 0（详设 §2.2/§2.3 文档化）
  CHECK(Surface(AABB::Empty()) == 0.0f);
  CHECK(Volume(AABB::Empty()) == 0.0f);
}

// ---- §8 正常/边界：Sphere Intersects(AABB) golden + 相切 ------------------------
TEST_CASE("geometry Sphere-AABB Intersects golden 与相切（详设 §8 正常/边界行）") {
  const AABB box{Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}};

  // 球心在盒内
  CHECK(Intersects(Sphere{Vec3{0.5f, 0.5f, 0.5f}, 0.1f}, box));
  // 中心到盒最近点距离 < radius
  CHECK(Intersects(Sphere{Vec3{1.5f, 0.5f, 0.5f}, 1.0f}, box));
  // 相切：最近点距离 == radius（含相切）
  CHECK(Intersects(Sphere{Vec3{2.0f, 0.5f, 0.5f}, 1.0f}, box));
  // 相离
  CHECK(!Intersects(Sphere{Vec3{3.0f, 0.5f, 0.5f}, 1.0f}, box));
  // 对角方向相离
  CHECK(!Intersects(Sphere{Vec3{2.0f, 2.0f, 2.0f}, 1.0f}, box));

  // 边界：Empty 盒 RELEASE 口径为无交（DEBUG 下当前实现会触发 vec 层 ClampPerComp
  // lo≤hi 断言——已标记缺陷 G-2，见测试文件头登记；此处仅 RELEASE 观测）
#ifdef NDEBUG
  CHECK(!Intersects(Sphere{Vec3{0.5f, 0.5f, 0.5f}, 1.0f}, AABB::Empty()));
#endif
}

// ---- §8 正常/边界：Sphere-Sphere Intersects golden + 相切 -----------------------
TEST_CASE("geometry Sphere-Sphere Intersects golden 与相切（详设 §8 正常/边界行）") {
  const Sphere a{Vec3{0.0f, 0.0f, 0.0f}, 1.0f};

  CHECK(Intersects(a, Sphere{Vec3{1.5f, 0.0f, 0.0f}, 1.0f}));  // 重叠
  CHECK(Intersects(a, Sphere{Vec3{2.0f, 0.0f, 0.0f}, 1.0f}));  // 相切（中心距=半径和）
  CHECK(!Intersects(a, Sphere{Vec3{2.1f, 0.0f, 0.0f}, 1.0f})); // 相离
  CHECK(Intersects(a, Sphere{Vec3{0.5f, 0.5f, 0.5f}, 0.2f}));  // 内含
  CHECK(Intersects(a, a));                                     // 自交
}

// ---- §8 正常/边界：Sphere Transformed golden + 非均匀缩放保守上界 ---------------
TEST_CASE("geometry Sphere Transformed golden 与保守扩展上界（详设 §8 正常/边界行）") {
  const Sphere s{Vec3{1.0f, 1.0f, 1.0f}, 0.5f};

  // golden：单位矩阵恒等（逐位精确）
  const Sphere tI = Transformed(s, Mat4::Identity());
  CHECK((ExactlyEqual3(tI.center, s.center) && tI.radius == s.radius));

  // golden：非均匀缩放(2,3,4)+平移(10,20,30) → 中心 (12,23,34)，
  // 半径取 Mat3 三列模长上界 max{2,3,4}=4 → 0.5*4=2（保守扩展，详设 §2.4）
  const Mat4 m = Transform(Vec3{10.0f, 20.0f, 30.0f}, Identity(), Vec3{2.0f, 3.0f, 4.0f});
  const Sphere t1 = Transformed(s, m);
  CHECK(AlmostEqual3(t1.center, Vec3{12.0f, 23.0f, 34.0f}));
  CHECK(AlmostEqual(t1.radius, 2.0f));

  // 保守上界核验：任意方向单位向量 d，|M3·d| ≤ max 列模长（σmax ≤ 最大列模长）
  // → 原球面点经变换后落在变换球内（留 1e-4 数值余量）
  const Vec3 dirs[6] = {Vec3::UnitX(), Vec3::UnitY(), Vec3::UnitZ(),
                        Normalize(Vec3{1.0f, 1.0f, 1.0f}),
                        Normalize(Vec3{-1.0f, 2.0f, -3.0f}),
                        Normalize(Vec3{0.3f, -0.7f, 0.1f})};
  const Vec3 centerT = MulPoint(m, s.center);
  for (const Vec3& d : dirs) {
    const Vec3 p = MulPoint(m, Add(s.center, Scale(d, s.radius)));
    const float dist = Length(Sub(p, centerT));
    CHECK(dist <= t1.radius + 1e-4f);
  }

  // 旋转不改变半径（正交阵列模长=1）
  const Mat4 rot = Transform(Vec3{0.0f, 0.0f, 0.0f}, FromEuler(0.7f, 1.1f, -0.3f), Vec3::One());
  const Sphere t2 = Transformed(s, rot);
  CHECK(AlmostEqual(t2.radius, s.radius));
}

// ---- §8 正常：Plane Dot 有符号距离 golden ----------------------------------------
TEST_CASE("geometry Plane Dot 有符号距离 golden（详设 §8 正常行）") {
  // 平面 y=2：n=(0,1,0), d=-2（方程 n·p + d = 0，v1-frozen 唯一定义点）
  const Plane p{Vec3{0.0f, 1.0f, 0.0f}, -2.0f};

  CHECK(AlmostEqual(Dot(p, Vec3{0.0f, 3.0f, 0.0f}), 1.0f));  // 正侧为正
  CHECK(AlmostEqual(Dot(p, Vec3{5.0f, 1.0f, -3.0f}), -1.0f)); // 负侧为负
  CHECK(AlmostEqual(Dot(p, Vec3{9.0f, 2.0f, 9.0f}), 0.0f));   // 面上为 0
  CHECK(AlmostEqual(Dot(p, Vec3{0.0f, -5.0f, 0.0f}), -7.0f));

  // 斜平面 golden：n=Normalize(1,1,1), 过原点（d=0）
  const Plane q{Normalize(Vec3{1.0f, 1.0f, 1.0f}), 0.0f};
  CHECK(AlmostEqual(Dot(q, Vec3{1.0f, 1.0f, 1.0f}), std::sqrt(3.0f)));
  CHECK(AlmostEqual(Dot(q, Vec3::Zero()), 0.0f));
}

// ---- §8 正常：Plane Raycast 命中 golden ------------------------------------------
TEST_CASE("geometry Plane Raycast 命中 golden（详设 §8 正常行）") {
  const Plane p{Vec3{0.0f, 1.0f, 0.0f}, -2.0f}; // 平面 y=2

  // 正向命中：o=(0,0,0), d=+y → t=2
  const RayHit h1 = Raycast(p, Ray{Vec3::Zero(), Vec3::UnitY()});
  REQUIRE(h1.hit);
  CHECK(AlmostEqual(h1.t, 2.0f));

  // 反法线侧命中：o=(0,4,0), d=-y → t=2
  const RayHit h2 = Raycast(p, Ray{Vec3{0.0f, 4.0f, 0.0f}, Negate(Vec3::UnitY())});
  REQUIRE(h2.hit);
  CHECK(AlmostEqual(h2.t, 2.0f));

  // 斜射线 golden：t = -(n·o+d)/(n·d)
  const Vec3 d = Normalize(Vec3{0.3f, 1.0f, -0.2f});
  const RayHit h3 = Raycast(p, Ray{Vec3{1.0f, 0.0f, 1.0f}, d});
  const float goldenT = -((0.0f * 1.0f + 1.0f * 0.0f + 0.0f * 1.0f) + (-2.0f)) / (1.0f * d.y);
  REQUIRE(h3.hit);
  CHECK(AlmostEqual(h3.t, goldenT));

  // 交点回代落在平面上（方程约定闭环核验）
  const Vec3 hp = Add(Vec3{1.0f, 0.0f, 1.0f}, Scale(d, h3.t));
  CHECK(AlmostEqual(Dot(p, hp), 0.0f, 1e-5f));
}

// ---- §8 正常：Ray-AABB slab golden + 暴力参考实现一致 ----------------------------
TEST_CASE("geometry Ray-AABB slab golden 与暴力参考实现一致（详设 §8 正常行）") {
  const AABB box{Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}};

  // golden：轴向射线正面命中 → t=2
  const RayHit h1 = IntersectAABB(Ray{Vec3{-2.0f, 0.5f, 0.5f}, Vec3::UnitX()}, box);
  REQUIRE(h1.hit);
  CHECK(AlmostEqual(h1.t, 2.0f));

  // 批量：slab 法 vs 暴力参考实现（面求交口径）一致（hit 布尔精确；t 相对 1e-4）
  struct Case {
    Vec3 o;
    Vec3 d;
    AABB box;
  };
  const AABB box2{Vec3{-1.0f, -2.0f, -1.0f}, Vec3{2.0f, 1.0f, 3.0f}};
  const Case cases[] = {
      {Vec3{-2.0f, 0.3f, 0.7f}, Normalize(Vec3{1.0f, 0.1f, -0.05f}), box},   // 正面斜入
      {Vec3{3.0f, 0.5f, 0.5f}, Negate(Vec3::UnitX()), box},                  // 轴向背面入
      {Vec3{0.5f, 0.5f, 5.0f}, Normalize(Vec3{0.2f, -0.3f, -1.0f}), box},    // 斜穿
      {Vec3{3.0f, 3.0f, 3.0f}, Normalize(Vec3{1.0f, 0.2f, 0.1f}), box},      // 远离 miss
      {Vec3{-2.0f, -2.0f, -2.0f}, Normalize(Vec3{1.0f, 1.0f, 1.0f}), box},   // 角点命中
      {Vec3{0.5f, 0.5f, 0.5f}, Normalize(Vec3{0.3f, 0.4f, 0.5f}), box},      // 盒内起点
      {Vec3{-1.0f, 0.5f, 0.5f}, Vec3::UnitX(), box2},                        // 起点在面上
      {Vec3{0.0f, 4.0f, 0.0f}, Normalize(Vec3{0.0f, -1.0f, -0.1f}), box2},   // 顶部斜入
      {Vec3{5.0f, 5.0f, 5.0f}, Normalize(Vec3{-1.0f, -1.0f, -1.0f}), box},   // 远端角点
      {Vec3{-3.0f, -1.0f, 0.0f}, Normalize(Vec3{0.9f, 0.3f, 0.2f}), box2},   // 大盒斜入
  };
  for (const Case& c : cases) {
    const Ray r{c.o, c.d};
    const RayHit got = IntersectAABB(r, c.box);
    const RefHit ref = RefIntersectAABB(r, c.box);
    INFO("origin=(" << c.o.x << "," << c.o.y << "," << c.o.z << ")");
    CHECK(got.hit == ref.hit);
    if (got.hit && ref.hit) {
      CHECK(std::fabs(got.t - ref.t) <= 1e-4f * (std::fabs(ref.t) > 1.0f ? std::fabs(ref.t) : 1.0f));
    }
  }
}

// ---- §8 边界：Ray-AABB 盒内起点 t=0 / 相切 / 反向 miss / Empty 无交 --------------
TEST_CASE("geometry Ray-AABB 边界：盒内起点/相切/反向/Empty（详设 §8 边界行）") {
  const AABB box{Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}};

  // 射线起点在包围体内 → t=0 命中（详设 §8 边界行；区间裁剪 [0,+inf) 口径）
  const RayHit inside = IntersectAABB(Ray{Vec3{0.5f, 0.5f, 0.5f}, Vec3::UnitX()}, box);
  REQUIRE(inside.hit);
  CHECK(inside.t == 0.0f);

  // 相切（掠射 x=0 面边缘）：tmin==区间端点 → 命中（含相切口径）
  const RayHit graze = IntersectAABB(Ray{Vec3{0.0f, 0.5f, -2.0f}, Vec3::UnitZ()}, box);
  REQUIRE(graze.hit);
  CHECK(AlmostEqual(graze.t, 2.0f));

  // 包围体整体在射线反向 → hit=false（tmax<0 裁剪口径）
  CHECK(!IntersectAABB(Ray{Vec3{3.0f, 0.5f, 0.5f}, Vec3::UnitX()}, box).hit);

  // inverted/空包围体与任何射线无交（详设 §2.6 口径，DEBUG 下放行 inverted）
  CHECK(!IntersectAABB(Ray{Vec3{-2.0f, 0.5f, 0.5f}, Vec3::UnitX()}, AABB::Empty()).hit);

  // 记录性：零分量 dir + 起点恰在面平面上（沿面飞行）→ IEEE inf 退化路径
  // （叶内实现文档化口径"零分量 dir 依赖 IEEE inf 惯例自然退化"，非契约 golden）
  const RayHit faceFlight = IntersectAABB(Ray{Vec3{-2.0f, 1.0f, 0.5f}, Vec3::UnitX()}, box);
  CHECK(!faceFlight.hit); // y 轴退化区间 [−inf,0] 使 tmax=0 < tmin=2 → miss（现状记录）
}

// ---- §8 正常/边界：IntersectSphere golden（双正根取小/出口根/相切/t<0）-----------
TEST_CASE("geometry IntersectSphere golden 与取根规则（详设 §8 正常/边界行）") {
  const Sphere s{Vec3{5.0f, 0.0f, 0.0f}, 1.0f};

  // 双正根取小：外点正向命中 → 近根 t=4（远根 6 舍弃）
  const RayHit nearHit = IntersectSphere(Ray{Vec3::Zero(), Vec3::UnitX()}, s);
  REQUIRE(nearHit.hit);
  CHECK(AlmostEqual(nearHit.t, 4.0f));

  // 起点在球内：t1<0 → 取正出口根 t=2（详设 §2.6 "t≥0 优先"）
  const Sphere big{Vec3{5.0f, 0.0f, 0.0f}, 2.0f};
  const RayHit fromInside = IntersectSphere(Ray{Vec3{5.0f, 0.0f, 0.0f}, Vec3::UnitX()}, big);
  REQUIRE(fromInside.hit);
  CHECK(AlmostEqual(fromInside.t, 2.0f));

  // 相切：disc==0 双重根 → t=2（切点 (0,1,0)）
  const RayHit tangent = IntersectSphere(Ray{Vec3{-2.0f, 1.0f, 0.0f}, Vec3::UnitX()},
                                         Sphere{Vec3{0.0f, 0.0f, 0.0f}, 1.0f});
  REQUIRE(tangent.hit);
  CHECK(AlmostEqual(tangent.t, 2.0f));

  // t<0 反向交语义（详设 §2.7：非失败信号，上层自行按 t≥0 过滤）：
  // 双负根 → 按 §2.6 "取近根" 口径返回反向物理最近交点 t=-4（即 tFar；
  // 头文件 L345 注释 "t1" 为笔误，行为本身合规——已登记注释级缺陷 G-1）
  const RayHit reverse = IntersectSphere(Ray{Vec3{5.0f, 0.0f, 0.0f}, Vec3::UnitX()},
                                         Sphere{Vec3{0.0f, 0.0f, 0.0f}, 1.0f});
  REQUIRE(reverse.hit); // "t<0" 不是失败信号
  CHECK(AlmostEqual(reverse.t, -4.0f));

  // 无交：disc<0 → hit=false（纯值语义）
  CHECK(!IntersectSphere(Ray{Vec3{0.0f, 3.0f, 0.0f}, Vec3::UnitX()},
                         Sphere{Vec3{0.0f, 0.0f, 0.0f}, 1.0f}).hit);
}

// ---- §8 边界：IntersectPlane 与 Plane::Raycast 一致性 ----------------------------
TEST_CASE("geometry IntersectPlane 与 Plane::Raycast 一致性（详设 §8 边界行）") {
  const Plane p{Vec3{0.0f, 1.0f, 0.0f}, -2.0f}; // 平面 y=2
  const Ray rays[] = {
      Ray{Vec3::Zero(), Vec3::UnitY()},                                  // 正向命中 t=2
      Ray{Vec3{0.0f, 4.0f, 0.0f}, Negate(Vec3::UnitY())},                // 反侧命中
      Ray{Vec3{0.0f, 0.0f, 0.0f}, Vec3::UnitX()},                        // 平行 → miss
      Ray{Vec3{3.0f, 2.0f, 0.0f}, Vec3::UnitY()},                        // 起点在面上 → miss
      Ray{Vec3{0.0f, 0.0f, 0.0f}, Negate(Vec3::UnitY())},                // t<0 反向
      Ray{Vec3{1.0f, 0.0f, 1.0f}, Normalize(Vec3{0.3f, 1.0f, -0.2f})},   // 斜射
  };
  for (const Ray& r : rays) {
    // 便捷别名：两签名指向同一实现语义（详设 §2.6）→ 逐位全等
    CHECK(ExactlyEqualHit(IntersectPlane(r, p), Raycast(p, r)));
  }

  // 平行无唯一交点 → hit=false（详设 §5）
  CHECK(!Raycast(p, Ray{Vec3{0.0f, 0.0f, 0.0f}, Vec3::UnitX()}).hit);
  // 起点在面上（|n·o+d| < EPS）→ hit=false（退化情形文档化，详设 §5）
  CHECK(!Raycast(p, Ray{Vec3{3.0f, 2.0f, 0.0f}, Vec3::UnitY()}).hit);
  CHECK(!Raycast(p, Ray{Vec3{0.0f, 2.0f - 1e-7f, 0.0f}, Vec3::UnitY()}).hit); // EPS 内
  // t<0（交点在反向延伸）→ hit=true 按语义返回（详设 §2.7）
  const RayHit back = Raycast(p, Ray{Vec3{0.0f, 0.0f, 0.0f}, Negate(Vec3::UnitY())});
  REQUIRE(back.hit);
  CHECK(AlmostEqual(back.t, -2.0f));
}

// ---- §5/§8 异常：NaN 输入（判定恒 false / 透传，不静默修正）----------------------
// DEBUG 下 NaN 盒/NaN dir 等会触发入口不变量断言（违约属调用方，详设 §5），
// 断言保护路径分流至 RELEASE-only 分支；无断言路径两构建均可运行。
TEST_CASE("geometry NaN 输入：判定恒 false 与透传（详设 §5/§8 异常行）") {
  // 无断言路径（两构建）
  const AABB box{Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}};
  const Sphere s{Vec3{5.0f, 0.0f, 0.0f}, 1.0f};
  const Plane p{Vec3{0.0f, 1.0f, 0.0f}, -2.0f};

  // Contains：盒合法 + NaN 点 → 判定恒 false
  CHECK(!Contains(box, Vec3{kNaN, 0.5f, 0.5f}));
  CHECK(!Contains(box, Vec3{0.5f, kNaN, 0.5f}));
  CHECK(!Contains(box, Vec3{0.5f, 0.5f, kNaN}));

  // Sphere-Sphere：中心 NaN → 判定恒 false（radius 合法不触断言）
  const Sphere nanCenter{Vec3{kNaN, kNaN, kNaN}, 1.0f};
  CHECK(!Intersects(nanCenter, s));
  CHECK(!Intersects(s, nanCenter));

  // Sphere-AABB：中心 NaN → 判定恒 false（ClampPerComp NaN 透传 → dist² NaN）
  CHECK(!Intersects(nanCenter, box));

  // Plane::Dot：点 NaN → 值路径透传（isnan）
  CHECK(std::isnan(Dot(p, Vec3{kNaN, 0.0f, 0.0f})));

  // IntersectSphere：起点 NaN → disc NaN → t NaN 透传（实现文档化"NaN 透传"）
  const RayHit hSphere = IntersectSphere(Ray{Vec3{kNaN, 0.0f, 0.0f}, Vec3::UnitX()}, s);
  CHECK(hSphere.hit);
  CHECK(std::isnan(hSphere.t));

#ifdef NDEBUG
  // 断言保护路径（DEBUG 下入口断言拦截，详设 §5；RELEASE 信任输入，口径观测）
  const AABB nanBox{Vec3{kNaN, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}};
  CHECK(!Intersects(nanBox, box)); // 判定恒 false
  CHECK(!Intersects(box, nanBox));
  CHECK(!Contains(nanBox, Vec3::Zero()));
  CHECK(std::isnan(Surface(nanBox)));  // 值路径 NaN 透传
  CHECK(std::isnan(Volume(nanBox)));

  // Ray.dir NaN（RELEASE）：Raycast → t NaN 透传
  const RayHit hPlane = Raycast(p, Ray{Vec3::Zero(), Vec3{kNaN, 0.0f, 0.0f}});
  CHECK(hPlane.hit);
  CHECK(std::isnan(hPlane.t));

  // 【缺陷 G-3 现状记录，非契约 golden】IntersectAABB NaN dir（RELEASE）：
  // NaN 使全部区间比较恒 false → 全轴无约束 → 返回 {hit=true, t=0}，
  // 既非 §5 "NaN 输入判定恒 false" 亦非值路径 "NaN 透传"——已回传 module-implementer
  // 对齐 §5 口径或显式文档化；返修后本断言随之更新。
  const RayHit hBox = IntersectAABB(Ray{Vec3::Zero(), Vec3{kNaN, 0.0f, 0.0f}}, box);
  INFO("G-3 现状：hit=" << hBox.hit << " t=" << hBox.t);
  CHECK((hBox.hit && hBox.t == 0.0f));
#else
  SKIP("DEBUG 构建：NaN 盒/NaN dir 触发 §5 入口断言（违约属调用方），仅 RELEASE 观测");
#endif
}

// ---- §8 并发：[Any] 无状态验证：多线程并行求交与单线程结果全等 --------------------
TEST_CASE("geometry 并发：多线程求交与单线程全等（详设 §8 并发行）") {
  constexpr int kIters = 256;
  constexpr int kThreads = 4;

  // 确定性输入构造（禁 rand 叶子，索引派生）
  std::vector<Ray> rays(kIters);
  std::vector<AABB> boxes(kIters);
  std::vector<Sphere> spheres(kIters);
  std::vector<Plane> planes(kIters);
  std::vector<Mat4> mats(kIters);
  for (int i = 0; i < kIters; ++i) {
    const float f = static_cast<float>(i);
    rays[i] = Ray{Vec3{-3.0f + 0.01f * f, 0.2f, 0.1f},
                  Normalize(Vec3{1.0f + 0.001f * f, 0.05f, -0.02f})};
    boxes[i] = AABB{Vec3{-0.5f, -0.5f, -0.5f}, Vec3{1.0f + 0.01f * f, 1.0f, 1.0f}};
    spheres[i] = Sphere{Vec3{2.0f + 0.005f * f, 0.0f, 0.0f}, 1.0f + 0.002f * f};
    planes[i] = Plane{Normalize(Vec3{0.1f, 1.0f, 0.2f}), -1.0f - 0.01f * f};
    mats[i] = Transform(Vec3{0.1f * f, -0.2f * f, 0.3f * f},
                        FromAxisAngle(Normalize(Vec3{1.0f, 2.0f, 3.0f}), 0.01f * i),
                        Vec3{1.0f + 0.01f * i, 0.5f, 2.0f});
  }

  struct Result {
    RayHit aabb;
    RayHit sphere;
    RayHit plane;
    AABB boxT;
    Sphere sphT;
  };

  // 单线程基线
  std::vector<Result> baseline(kIters);
  for (int i = 0; i < kIters; ++i) {
    baseline[i].aabb = IntersectAABB(rays[i], boxes[i]);
    baseline[i].sphere = IntersectSphere(rays[i], spheres[i]);
    baseline[i].plane = Raycast(planes[i], rays[i]);
    baseline[i].boxT = Transformed(boxes[i], mats[i]);
    baseline[i].sphT = Transformed(spheres[i], mats[i]);
  }

  // 4 线程并行重算（只读输入、槽位独立写——无共享中间缓存验证）
  std::vector<Result> parallel(kIters);
  {
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
      workers.emplace_back([&]() {
        for (int i = t; i < kIters; i += kThreads) {
          parallel[i].aabb = IntersectAABB(rays[i], boxes[i]);
          parallel[i].sphere = IntersectSphere(rays[i], spheres[i]);
          parallel[i].plane = Raycast(planes[i], rays[i]);
          parallel[i].boxT = Transformed(boxes[i], mats[i]);
          parallel[i].sphT = Transformed(spheres[i], mats[i]);
        }
      });
    }
    for (auto& w : workers) {
      w.join();
    }
  }

  // 全等（确定性构建约束下同函数同输入 → 逐位一致；IEEE == 为全等口径）
  for (int i = 0; i < kIters; ++i) {
    REQUIRE(ExactlyEqualHit(parallel[i].aabb, baseline[i].aabb));
    REQUIRE(ExactlyEqualHit(parallel[i].sphere, baseline[i].sphere));
    REQUIRE(ExactlyEqualHit(parallel[i].plane, baseline[i].plane));
    REQUIRE(ExactlyEqual3(parallel[i].boxT.min, baseline[i].boxT.min));
    REQUIRE(ExactlyEqual3(parallel[i].boxT.max, baseline[i].boxT.max));
    REQUIRE(ExactlyEqual3(parallel[i].sphT.center, baseline[i].sphT.center));
    REQUIRE(parallel[i].sphT.radius == baseline[i].sphT.radius);
  }
}

// =============================================================================
// DEBUG 断言触发段（DEBUG-only，RELEASE 构建跳过方式见文件头注释）：
// 默认不编译；主会话以单独 TU + -DMATH_TEST_ASSERT_TRAP + 不定义 NDEBUG 编译，
// 验证断言路径（断言触发即 abort，为预期行为——用独立可执行分解验证）。
// 覆盖详设 §5/§8 异常行四类入口违约：Ray.dir 非单位/零向量、AABB min>max、
// Sphere radius<0、Plane.normal 非单位。
// =============================================================================
#if defined(MATH_TEST_ASSERT_TRAP)

TEST_CASE("geometry DEBUG 断言触发：Ray.dir 零向量（详设 §5/§8 异常行）") {
  (void)IntersectSphere(Ray{Vec3::Zero(), Vec3::Zero()}, Sphere{Vec3{5.0f, 0.0f, 0.0f}, 1.0f});
  FAIL("不应到达：IntersectSphere(零 dir) 断言应触发");
}

TEST_CASE("geometry DEBUG 断言触发：Ray.dir 非单位（详设 §5/§8 异常行）") {
  (void)IntersectAABB(Ray{Vec3::Zero(), Vec3{2.0f, 0.0f, 0.0f}},
                      AABB{Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}});
  FAIL("不应到达：IntersectAABB(非单位 dir) 断言应触发");
}

TEST_CASE("geometry DEBUG 断言触发：Ray.dir NaN 分量（详设 §5/§8 异常行）") {
  (void)Raycast(Plane{Vec3{0.0f, 1.0f, 0.0f}, -2.0f},
                Ray{Vec3::Zero(), Vec3{0.0f, kNaN, 0.0f}});
  FAIL("不应到达：Raycast(NaN dir) 断言应触发");
}

TEST_CASE("geometry DEBUG 断言触发：AABB min>max 非约定空态（详设 §5/§8 异常行）") {
  const AABB bad{Vec3{1.0f, 1.0f, 1.0f}, Vec3{0.0f, 0.0f, 0.0f}};
  (void)Intersects(bad, AABB{Vec3{-1.0f, -1.0f, -1.0f}, Vec3{2.0f, 2.0f, 2.0f}});
  FAIL("不应到达：Intersects(min>max) 断言应触发");
}

TEST_CASE("geometry DEBUG 断言触发：Sphere radius<0（详设 §5/§8 异常行）") {
  // 负半径仅 frustum 叶子"全包含优化"合法消费（口径差异声明对，详设 §2.8），本叶拒绝
  (void)Intersects(Sphere{Vec3::Zero(), -0.5f}, Sphere{Vec3{1.0f, 0.0f, 0.0f}, 1.0f});
  FAIL("不应到达：Intersects(负半径) 断言应触发");
}

TEST_CASE("geometry DEBUG 断言触发：Plane.normal 非单位（详设 §5/§8 异常行）") {
  (void)Dot(Plane{Vec3{2.0f, 0.0f, 0.0f}, -1.0f}, Vec3::Zero());
  FAIL("不应到达：Dot(非单位 normal) 断言应触发");
}

#endif // MATH_TEST_ASSERT_TRAP
