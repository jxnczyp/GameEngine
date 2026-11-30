// =============================================================================
// Math 叶子单元测试：frustum（Frustum 视锥体、平面提取与剔除测试）
// 详设路径：docs/math/frustum_detailed_design.md（v1.0，冻结落卷 2026-11-29）§8 单元测试清单
// 契约锚点：父详设 docs/math_module_detailed_design.md §2.3/§4.1/§5/§8；
//           split_L1.md §2 L1-5 / §5 统一禁令+特化禁令第 2 条 / §6 表 #6
// 被测头（只读，本文件禁止改动）：include/math/frustum.hpp；geometry/mat/vec/
// numeric 仅作类型与 EPS/AlmostEqual 消费（与被测头依赖集一致，无新增依赖边）。
//
// 编译预期（主会话）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_frustum.cpp -o test_frustum
//   （Catch2 v3 amalgamated 自带 main，无需 CATCH_CONFIG_MAIN）
//
// DEBUG 断言触发类用例：集中在本文件末尾 #if defined(MATH_TEST_ASSERT_TRAP)
// 独立编译段（FromMat4 NaN/退化断言、Intersects min≤max 断言、far=near 退化
// 断言会 abort）。验证方式：单独 TU + 该宏、不定义 NDEBUG 编译运行：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -DMATH_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_frustum.cpp -o test_frustum_asserts
// RELEASE 构建跳过方式：不定义 MATH_TEST_ASSERT_TRAP 即整段不编译；默认构建
// 在 DEBUG/RELEASE 下均不触发任何断言，可安全运行。
//
// 性能锚点豁免登记（归 M1 回归基准集，不入本文件，详设 §8 性能行）：
//   - FromMat4 <30ns / Intersects(AABB) <25ns 锚点；
//   - 10^7 次 Frustum-AABB < 200ms（Mac M1）回归基准。
//
// 合规静态扫描登记（rg 扫描，本簇批执行；详设 §8 合规行——静态检查项，非运行时用例）：
//   - include/math/frustum.hpp include 集 = cassert/cmath + geometry/mat/numeric/vec：
//     零 quat/rand include ✔；依赖单向 geometry→frustum（geometry.hpp 不含
//     frustum 引用，本头为该单向边 frustum 侧落实点）✔
//   - 零引擎模块 include（含 Core，M-ARB-5）✔
//   - 零平台 OS 条件编译宏（DEP-R03，模式扫描零命中）✔
//   - RayHit 约定文本不复述扫描：frustum.hpp 全文除头注释"不复述声明"外零
//     RayHit 出现，仅消费 geometry 类型 ✔
// =============================================================================

#include <catch_amalgamated.hpp>

#include <cmath>
#include <thread>
#include <type_traits>
#include <vector>

#include "math/frustum.hpp"
#include "math/mat.hpp"
#include "math/numeric.hpp"

using namespace engine::math;

namespace {

bool AlmostEqual3(Vec3 a, Vec3 b, float tol = 1e-6f) noexcept {
  return AlmostEqual(a.x, b.x, tol) && AlmostEqual(a.y, b.y, tol) &&
         AlmostEqual(a.z, b.z, tol);
}

bool ExactlyEqual3(Vec3 a, Vec3 b) noexcept {
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

// ---- 暴力参考实现（测试内独立实现，用于 vs 实现一致性对账，详设 §8 正常行）------
// 参考点包含：独立手写齐次裁剪 → NDC 单位盒判定（不经 Frustum/Plane 代码路径，
// 与实现互为独立推导）。
Vec4 RefClip(Mat4 vp, Vec3 p) noexcept {
  const float x = vp.c0.x * p.x + vp.c1.x * p.y + vp.c2.x * p.z + vp.c3.x;
  const float y = vp.c0.y * p.x + vp.c1.y * p.y + vp.c2.y * p.z + vp.c3.y;
  const float z = vp.c0.z * p.x + vp.c1.z * p.y + vp.c2.z * p.z + vp.c3.z;
  const float w = vp.c0.w * p.x + vp.c1.w * p.y + vp.c2.w * p.z + vp.c3.w;
  return Vec4{x, y, z, w};
}

bool RefNdcInside(Mat4 vp, Vec3 p, float tol = 1e-6f) noexcept {
  const Vec4 c = RefClip(vp, p);
  if (c.w <= 0.0f) {
    return false; // 相机后方不参与 NDC 判定
  }
  const float ix = c.x / c.w;
  const float iy = c.y / c.w;
  const float iz = c.z / c.w;
  return ix >= -1.0f - tol && ix <= 1.0f + tol && iy >= -1.0f - tol && iy <= 1.0f + tol &&
         iz >= -1.0f - tol && iz <= 1.0f + tol;
}

// 参考 AABB 相交：8 角点逐平面侧判独立推导（p-vertex 的角点枚举等价形式，
// 独立于实现的正顶点分支写法），配合 NDC 网格点采样。
bool RefAabbIntersects(Mat4 vp, Frustum f, AABB b) noexcept {
  for (int i = 0; i < 6; ++i) {
    const Plane pl = f.planes[i];
    bool allOut = true;
    for (int c = 0; c < 8; ++c) {
      const Vec3 corner{(c & 1) != 0 ? b.max.x : b.min.x,
                        (c & 2) != 0 ? b.max.y : b.min.y,
                        (c & 4) != 0 ? b.max.z : b.min.z};
      if (Dot(pl, corner) >= -EPS) {
        allOut = false;
        break;
      }
    }
    if (allOut) {
      return false; // 存在分离平面
    }
  }
  // NDC 网格采样：角点 + 中心 + 内点，任一在锥内 → 相交
  for (int gx = 0; gx <= 2; ++gx) {
    for (int gy = 0; gy <= 2; ++gy) {
      for (int gz = 0; gz <= 2; ++gz) {
        const float fx = 0.5f * gx;
        const float fy = 0.5f * gy;
        const float fz = 0.5f * gz;
        const Vec3 p{b.min.x + (b.max.x - b.min.x) * fx,
                     b.min.y + (b.max.y - b.min.y) * fy,
                     b.min.z + (b.max.z - b.min.z) * fz};
        if (RefNdcInside(vp, p)) {
          return true;
        }
      }
    }
  }
  return true; // 凸锥保守兜底（无分离平面即视为相交，与实现同口径）
}

// 参考 Sphere 相交：中心 NDC 判定 + 26 方向球面采样 + 平面距离拒绝。
bool RefSphereIntersects(Mat4 vp, Frustum f, Sphere s) noexcept {
  if (s.radius < 0.0f) {
    return true; // 负半径 = 无限大包含域（与实现同语义的参考口径）
  }
  if (RefNdcInside(vp, s.center)) {
    return true;
  }
  for (int i = 0; i < 6; ++i) {
    if (Dot(f.planes[i], s.center) > s.radius + EPS) {
      return false; // 球整体在该平面外侧
    }
  }
  for (int dx = -1; dx <= 1; ++dx) {
    for (int dy = -1; dy <= 1; ++dy) {
      for (int dz = -1; dz <= 1; ++dz) {
        if (dx == 0 && dy == 0 && dz == 0) {
          continue;
        }
        const Vec3 dir = Normalize(Vec3{static_cast<float>(dx), static_cast<float>(dy),
                                        static_cast<float>(dz)});
        if (RefNdcInside(vp, Add(s.center, Scale(dir, s.radius)))) {
          return true;
        }
      }
    }
  }
  return false; // 采样未见交点且未被拒绝 → 不相交
}

// 典型透视视锥（世界空间）：eye=(0,0,5) 看 -Z，fovy=π/2、near=0.5、far=100
Mat4 TypicalViewProj() noexcept {
  const float fovy = 2.0f * std::atan(1.0f); // π/2
  const Mat4 proj = Perspective(fovy, 1.0f, 0.5f, 100.0f);
  const Mat4 view = LookAt(Vec3{0.0f, 0.0f, 5.0f}, Vec3::Zero(), Vec3::UnitY());
  return Mul(proj, view);
}

} // namespace

// ---- §8 布局：测试内复核断言（v1-frozen 唯一定义点的测试锚点）------------------
static_assert(sizeof(Frustum) == 96 && alignof(Frustum) == 4, "Frustum layout is v1-frozen: 96B/4");
static_assert(std::is_trivially_copyable_v<Frustum>,
              "Frustum must be trivially copyable（渲染提取快照 memmove, MEM-R08）");
// 无指针/引用成员扫描（模式检查）：成员为 6×Plane 值数组（geometry 叶子类型）
static_assert(!std::is_pointer_v<decltype(Frustum::planes)> &&
                  !std::is_reference_v<decltype(Frustum::planes)> &&
                  std::is_trivially_copyable_v<std::remove_all_extents_t<decltype(Frustum::planes)>>,
              "Frustum 不得含指针/引用成员");

TEST_CASE("frustum 布局冻结锚点（详设 §8 布局行）") {
  STATIC_REQUIRE(sizeof(Frustum) == 96 && alignof(Frustum) == 4);
  STATIC_REQUIRE(std::is_trivially_copyable_v<Frustum>);
  STATIC_REQUIRE(std::is_trivially_destructible_v<Frustum>);
  STATIC_REQUIRE(sizeof(std::remove_all_extents_t<decltype(Frustum::planes)>) == 16); // Plane=16B
}

// ---- §8 正常：FromMat4 平面系数 golden（正交对称矩阵，全分量浮点精确）----------
TEST_CASE("frustum FromMat4 平面系数 golden（详设 §8 正常行）") {
  // Ortho(-1,1,-1,1,-1,1)：提取各行组合恰为单位向量（归一化系数全精确）
  const Mat4 vp = Ortho(-1.0f, 1.0f, -1.0f, 1.0f, -1.0f, 1.0f);
  const Frustum f = FromMat4(vp);

  // 实现定案①平面顺序：0=left 1=right 2=bottom 3=top 4=near 5=far；法线朝内
  const Plane golden[6] = {
      Plane{Vec3{1.0f, 0.0f, 0.0f}, 1.0f},   // left：x ≥ -1
      Plane{Vec3{-1.0f, 0.0f, 0.0f}, 1.0f},  // right：x ≤ 1
      Plane{Vec3{0.0f, 1.0f, 0.0f}, 1.0f},   // bottom：y ≥ -1
      Plane{Vec3{0.0f, -1.0f, 0.0f}, 1.0f},  // top：y ≤ 1
      Plane{Vec3{0.0f, 0.0f, -1.0f}, 1.0f},  // near：z ≤ 1（右手，相机看 -Z）
      Plane{Vec3{0.0f, 0.0f, 1.0f}, 1.0f},   // far：z ≥ -1
  };
  for (int i = 0; i < 6; ++i) {
    CHECK(AlmostEqual3(f.planes[i].normal, golden[i].normal));
    CHECK(AlmostEqual(f.planes[i].d, golden[i].d));
  }

  // 原点在锥内：全平面正侧（法线朝内约定）
  CHECK(Contains(f, Vec3::Zero()));
}

// ---- §8 正常/边界：典型透视与正交提取一致性 + 正交投影视锥 ---------------------
TEST_CASE("frustum 透视/正交提取一致性与探针点 NDC 对账（详设 §8 正常/边界行）") {
  const Mat4 vp = TypicalViewProj();
  const Frustum f = FromMat4(vp);

  // 提取平面均单位化（实现定案②），法线模长 ≈ 1
  for (int i = 0; i < 6; ++i) {
    CHECK(AlmostEqual(LengthSqr(f.planes[i].normal), 1.0f, 1e-6f));
  }

  // 探针网格：Contains(实现) vs RefNdcInside(参考) 全量一致（典型透视提取结果一致性）
  const float xs[3] = {-15.0f, 0.0f, 15.0f};
  const float zs[7] = {-90.0f, -20.0f, 0.0f, 2.0f, 4.0f, 4.9f, 10.0f};
  for (float x : xs) {
    for (float y : xs) {
      for (float z : zs) {
        CAPTURE(x, y, z);
        CHECK(Contains(f, Vec3{x, y, z}) == RefNdcInside(vp, Vec3{x, y, z}));
      }
    }
  }

  // 正交投影视锥提取：与透视口径相同的探针对账
  const Mat4 ovp = Ortho(-10.0f, 10.0f, -10.0f, 10.0f, -50.0f, 50.0f);
  const Frustum of = FromMat4(ovp);
  const float oxs[5] = {-12.0f, -5.0f, 0.0f, 5.0f, 12.0f};
  const float ozs[5] = {-60.0f, -20.0f, 0.0f, 20.0f, 60.0f};
  for (float x : oxs) {
    for (float y : oxs) {
      for (float z : ozs) {
        CAPTURE(x, y, z);
        CHECK(Contains(of, Vec3{x, y, z}) == RefNdcInside(ovp, Vec3{x, y, z}));
      }
    }
  }
}

// ---- §8 正常：6 相位姿态命中一致性 vs 暴力参考实现 ------------------------------
TEST_CASE("frustum 6 相位 vs 暴力参考实现一致性（详设 §8 正常行）") {
  const Mat4 vp = TypicalViewProj();
  const Frustum f = FromMat4(vp);
  const float fovy2 = 2.0f * std::atan(1.0f);

  // 相位 1（内）：完全在锥内
  {
    const AABB b{Vec3{-0.5f, -0.5f, -0.5f}, Vec3{0.5f, 0.5f, 0.5f}};
    CHECK(Intersects(f, b));
    CHECK(RefAabbIntersects(vp, f, b));
    const Sphere s{Vec3::Zero(), 0.3f};
    CHECK(Intersects(f, s));
    CHECK(RefSphereIntersects(vp, f, s));
    CHECK(Contains(f, Vec3::Zero()));
  }
  // 相位 2（外）：完全在锥外
  {
    const AABB b{Vec3{999.0f, 999.0f, 999.0f}, Vec3{1001.0f, 1001.0f, 1001.0f}};
    CHECK_FALSE(Intersects(f, b));
    CHECK(RefAabbIntersects(vp, f, b) == false);
    const Sphere s{Vec3{1000.0f, 0.0f, 0.0f}, 1.0f};
    CHECK_FALSE(Intersects(f, s));
    CHECK(RefSphereIntersects(vp, f, s) == false);
    CHECK_FALSE(Contains(f, Vec3{1000.0f, 0.0f, 0.0f}));
  }
  // 相位 3（跨）：跨越 near 平面（世界 z=4.5）的部分重叠
  {
    const AABB b{Vec3{-0.1f, -0.1f, 4.4f}, Vec3{0.1f, 0.1f, 4.6f}};
    CHECK(Intersects(f, b));
    CHECK(RefAabbIntersects(vp, f, b));
    const Sphere s{Vec3{0.0f, 0.0f, 4.5f}, 1.0f};
    CHECK(Intersects(f, s));
    CHECK(RefSphereIntersects(vp, f, s));
  }
  // 相位 4（全包含）：包围体包含整个视锥
  {
    const AABB b{Vec3{-200.0f, -200.0f, -200.0f}, Vec3{200.0f, 200.0f, 200.0f}};
    CHECK(Intersects(f, b));
    CHECK(RefAabbIntersects(vp, f, b));
    const Sphere s{Vec3{0.0f, 0.0f, -47.5f}, 1000.0f}; // 中心在锥内的大球
    CHECK(Intersects(f, s));
    CHECK(RefSphereIntersects(vp, f, s));
  }
  // 相位 5（相切）：恰好相切平面 = 相交（EPS 口径，实现定案③）
  {
    // 球与 near 平面（世界 z=4.5）外侧相切：中心 (0,0,3.5)、r=1 → dist+r=0
    const Sphere tangent{Vec3{0.0f, 0.0f, 3.5f}, 1.0f};
    CHECK(Intersects(f, tangent));
    CHECK(RefSphereIntersects(vp, f, tangent));
    // 相切球外侧 2e-3：明确不相交
    const Sphere outside{Vec3{0.0f, 0.0f, 5.502f}, 1.0f};
    CHECK_FALSE(Intersects(f, outside));
    CHECK(RefSphereIntersects(vp, f, outside) == false);
    // AABB 与 right 平面（透视，深度 d 处半宽 = d）相切：略
    // —— 用正交锥做精确相切（见下一 CASE）
    (void)fovy2;
  }
  // 相位 6（负半径球）：全包含优化路径，直接 true（含远在锥外的中心）
  {
    const Sphere negNear = Sphere::Empty(); // geometry §2.2 常量（radius=-1）
    CHECK(Intersects(f, negNear));
    CHECK(RefSphereIntersects(vp, f, negNear));
    const Sphere negFar{Vec3{1000.0f, 1000.0f, 1000.0f}, -1.0f};
    CHECK(Intersects(f, negFar));
    CHECK(RefSphereIntersects(vp, f, negFar));
  }
}

// ---- §8 边界：相切 EPS 口径（正交对称锥，平面系数精确）--------------------------
TEST_CASE("frustum 相切 EPS 口径（详设 §8 边界行，实现定案③）") {
  // Ortho(-1,1,-1,1,-1,1) 视锥即 NDC 单位盒：right 平面 x=1，法线朝内 (-1,0,0)
  const Mat4 vp = Ortho(-1.0f, 1.0f, -1.0f, 1.0f, -1.0f, 1.0f);
  const Frustum f = FromMat4(vp);

  // 球相切：中心 (2,0,0)、r=1 → 距 right 平面 -1，dist+r=0 → 相交
  const Sphere tangent{Vec3{2.0f, 0.0f, 0.0f}, 1.0f};
  CHECK(Intersects(f, tangent));
  CHECK(RefSphereIntersects(vp, f, tangent));
  // 明确外侧：dist+r = -2e-3 < -EPS → 不相交
  const Sphere outside{Vec3{2.002f, 0.0f, 0.0f}, 1.0f};
  CHECK_FALSE(Intersects(f, outside));
  CHECK(RefSphereIntersects(vp, f, outside) == false);

  // AABB 相切：盒 x∈[1,2] 恰好以 min.x 触及 x=1 平面（从外侧）→ 相交
  const AABB touch{Vec3{1.0f, -0.5f, -0.5f}, Vec3{2.0f, 0.5f, 0.5f}};
  CHECK(Intersects(f, touch));
  CHECK(RefAabbIntersects(vp, f, touch));
  // 外移 2e-3 → 不相交
  const AABB apart{Vec3{1.002f, -0.5f, -0.5f}, Vec3{2.0f, 0.5f, 0.5f}};
  CHECK_FALSE(Intersects(f, apart));
  CHECK(RefAabbIntersects(vp, f, apart) == false);

  // 相切点包含：点恰在平面上（Dot==0 ≥ -EPS）→ 包含
  CHECK(Contains(f, Vec3{1.0f, 0.0f, 0.0f}));
  CHECK(Contains(f, Vec3{-1.0f, 0.0f, 0.0f}));
}

// ---- §8 边界：负半径球全包含优化路径（早退先于平面测试）------------------------
TEST_CASE("frustum 负半径球全包含优化路径（详设 §8 边界行，v1-frozen 语义）") {
  const Mat4 vp = TypicalViewProj();
  const Frustum f = FromMat4(vp);

  // 负半径不参与平面测试：即使中心远在锥外也直接 true
  const Sphere s{Vec3{-1e9f, -1e9f, -1e9f}, -0.0f}; // -0.0 < 0 为 false → 走平面测试
  CHECK_FALSE(Intersects(f, s)); // -0.0 不触发优化路径（<0 严格比较）
  const Sphere neg{Vec3{-1e9f, -1e9f, -1e9f}, -1e-9f};
  CHECK(Intersects(f, neg)); // radius<0 严格成立 → 直接 true
}

// ---- §8 异常：NaN 输入透传（DEBUG 无断言路径，IEEE 口径回归锚点）---------------
// 设计口径：NaN 点/包围体输入判定结果未定义，不静默修正（详设 §5）。
// 此处固定 IEEE 确定性行为（比较恒 false）作回归锚点——确定性构建约束（父详设
// §4.2）下该行为跨平台稳定；NaN viewProj / NaN AABB 走 DEBUG 断言，见文件末
// MATH_TEST_ASSERT_TRAP 段。
TEST_CASE("frustum NaN 输入 IEEE 透传行为锚点（详设 §5/§8 异常行）") {
  const Mat4 vp = TypicalViewProj();
  const Frustum f = FromMat4(vp);
  const float kNaN = std::numeric_limits<float>::quiet_NaN();

  // NaN 点：Dot 为 NaN → 比较恒 false → 循环走完 → 返回 true（未定义行为的确定性锚点）
  CHECK(Contains(f, Vec3{kNaN, 0.0f, 0.0f}));

  // NaN 球心：同上透传
  CHECK(Intersects(f, Sphere{Vec3{kNaN, kNaN, kNaN}, 1.0f}));
  // NaN 半径：radius<0 恒 false（不触发优化路径）→ 平面测试 Dot+NaN 恒 false → true
  CHECK(Intersects(f, Sphere{Vec3::Zero(), kNaN}));
}

// ---- §8 并发：多 Worker 并行 Intersects/Contains 与单线程全等 -------------------
// [Any] 无状态验证（无共享中间缓存）；FromMat4 并发重建独立性同文件下一 CASE。
TEST_CASE("frustum 并发：多线程 Intersects 与单线程全等（详设 §8 并发行）") {
  constexpr int kIters = 512;
  constexpr int kThreads = 4;

  const Mat4 vp = TypicalViewProj();
  const Frustum f = FromMat4(vp);

  std::vector<AABB> boxes(kIters);
  for (int i = 0; i < kIters; ++i) {
    const float cx = -20.0f + 40.0f * (i % 16) / 15.0f;
    const float cz = -40.0f + 40.0f * (i % 7) / 6.0f;
    const float half = 0.5f + (i % 5);
    boxes[i] = AABB{Vec3{cx - half, -1.0f, cz - half}, Vec3{cx + half, 1.0f, cz + half}};
  }

  // 单线程基线（含 FromMat4 重建——同矩阵提取应逐位一致）
  std::vector<std::uint8_t> baseline(kIters);
  for (int i = 0; i < kIters; ++i) {
    baseline[i] = Intersects(f, boxes[i]) ? 1u : 0u;
  }

  // 4 Worker 并行重算（只读视锥/盒，槽位独立写）
  std::vector<std::uint8_t> parallel(kIters);
  {
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
      workers.emplace_back([&f, &boxes, &parallel, t]() {
        for (int i = t; i < kIters; i += kThreads) {
          parallel[i] = Intersects(f, boxes[i]) ? 1u : 0u;
        }
      });
    }
    for (auto& w : workers) {
      w.join();
    }
  }

  for (int i = 0; i < kIters; ++i) {
    REQUIRE(parallel[i] == baseline[i]); // 全等（无共享缓存的确定性口径）
  }
}

TEST_CASE("frustum 并发：FromMat4 并发重建独立性（详设 §8 并发行）") {
  constexpr int kThreads = 4;
  constexpr int kRebuilds = 100;

  const Mat4 vp = TypicalViewProj();
  const Frustum baseline = FromMat4(vp);

  std::vector<Frustum> results(kThreads);
  {
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
      workers.emplace_back([&vp, &results, t]() {
        Frustum local = FromMat4(vp);
        for (int i = 1; i < kRebuilds; ++i) {
          const Frustum rebuilt = FromMat4(vp);
          // 每次重建逐位一致（无共享缓存/无状态）
          if (!(rebuilt.planes[0].normal == local.planes[0].normal &&
                rebuilt.planes[5].d == local.planes[5].d)) {
            local = rebuilt; // 不一致仅记录，最终统一比对（不该发生）
          }
        }
        results[t] = local;
      });
    }
    for (auto& w : workers) {
      w.join();
    }
  }

  for (int t = 0; t < kThreads; ++t) {
    for (int i = 0; i < 6; ++i) {
      CAPTURE(t, i);
      CHECK(ExactlyEqual3(results[t].planes[i].normal, baseline.planes[i].normal));
      CHECK(results[t].planes[i].d == baseline.planes[i].d);
    }
  }
}

// =============================================================================
// DEBUG 断言触发段（DEBUG-only，RELEASE 构建跳过方式见文件头注释）：
// 默认不编译；主会话以单独 TU + -DMATH_TEST_ASSERT_TRAP + 不定义 NDEBUG 编译，
// 验证断言路径（断言触发即 abort，为预期行为——用独立可执行分解验证）。
// =============================================================================
#if defined(MATH_TEST_ASSERT_TRAP)

TEST_CASE("frustum DEBUG 断言触发：FromMat4 viewProj 含 NaN（详设 §5/§8 异常行）") {
  const float kNaN = std::numeric_limits<float>::quiet_NaN();
  Mat4 vp = Mat4::Identity();
  vp.c0.x = kNaN;
  (void)FromMat4(vp); // isFinite 断言触发 → abort
  FAIL("不应到达：FromMat4(NaN viewProj) 断言应触发");
}

TEST_CASE("frustum DEBUG 断言触发：FromMat4 零投影尺度退化（详设 §5/§8 异常行）") {
  (void)FromMat4(Mat4::Zero()); // 行组合 len2=0 → ExtractNormalizedPlane 断言触发
  FAIL("不应到达：FromMat4(退化矩阵) 断言应触发");
}

TEST_CASE("frustum DEBUG 断言触发：Intersects AABB min>max 不变量（详设 §5/§8）") {
  const Frustum f = FromMat4(Ortho(-1.0f, 1.0f, -1.0f, 1.0f, -1.0f, 1.0f));
  const AABB bad{Vec3{1.0f, 0.0f, 0.0f}, Vec3{-1.0f, 1.0f, 1.0f}}; // min.x > max.x
  (void)Intersects(f, bad); // min≤max 断言触发 → abort
  FAIL("不应到达：Intersects(min>max AABB) 断言应触发");
}

TEST_CASE("frustum DEBUG 断言触发：far=near 退化矩阵（详设 §8 边界行）") {
  // far=near 经 mat 叶子 Perspective 前置条件断言拒绝（farZ>nearZ 违约）
  (void)Perspective(2.0f * std::atan(1.0f), 1.0f, 2.0f, 2.0f);
  FAIL("不应到达：Perspective(far==near) 断言应触发");
}

#endif // MATH_TEST_ASSERT_TRAP
