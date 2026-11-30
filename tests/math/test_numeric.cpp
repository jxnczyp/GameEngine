// =============================================================================
// Math 叶子单元测试：numeric（常量 + Lerp/SmoothStep/Damp/Saturate/Sign/Snap/AlmostEqual
//                     + 零依赖异常计数设施公共查询门面）
// 详设路径：docs/math/numeric_detailed_design.md（v1.0，冻结落卷 2026-11-29）§8 单元测试清单
// 契约锚点：父详设 docs/math_module_detailed_design.md §2.5/§2.6/§4.2/§5；
//           split_L1.md §2 L1-3 / §4 依赖子图 / §5 统一禁令 / §6 表 #1
// 被测头（只读，本文件禁止改动）：include/math/numeric.hpp
//
// 编译预期（主会话）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_numeric.cpp -o test_numeric
//   （Catch2 v3 amalgamated 自带 main，无需 CATCH_CONFIG_MAIN）
//
// DEBUG 断言触发类用例：集中在本文件末尾 #if defined(MATH_TEST_ASSERT_TRAP)
// 独立编译段（SmoothStep/Snap 前置条件断言会 abort，不能用 Catch2 移除机制表达）。
// 验证方式：单独 TU + 该宏、不定义 NDEBUG 编译运行：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -DMATH_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_numeric.cpp -o test_numeric_asserts
// RELEASE 构建跳过方式：不定义 MATH_TEST_ASSERT_TRAP 即整段不编译；默认构建
// （本文件主体）在 DEBUG/RELEASE 下均不触发任何断言，可安全运行。
//
// 私有设施头 include 说明：本文件为 numeric 叶子自测（详设 §2.3 设施语义 + §5 溢出
// wrap + §8 并发行均需触达 MathInvalidOpInc/ThreadCounterBlock 内部面），属叶子自身
// 测试而非消费方——合规项"消费方零私有头 include 扫描"约束的是 vec/mat 上游叶子与
// 打点/面板层（只准经 MathInvalidOpQuery 公共门面），不约束本自测文件。
//
// 合规静态扫描登记（rg 扫描，本叶独立执行；详设 §8 合规行——静态检查项，非运行时用例）：
//   - include/math/numeric.hpp include 集 = cassert/cmath/cstdint + 私有设施头：
//     零引擎模块 include（含 Core，M-ARB-5）✔（扫描模式 engine/core、core/ 零命中）
//   - 零平台 OS 条件编译宏（DEP-R03，模式 __APPLE__/_WIN32/__linux/_MSC_VER/
//     __GNUC__/TARGET_OS 扫描零命中）✔
//   - 私有设施头 math_detail/math_invalid_op_counter.hpp include 集 =
//     atomic/cstdint，零引擎 include、零 OS 宏 ✔
//   - 命名空间 engine::math 单行风格、#pragma once、header-only（无 .cpp 编译单元）✔
//   - 消费方零私有头 include 扫描（打点/面板层仅经 MathInvalidOpQuery 公共门面）：
//     属 vec/mat 叶子测试文件与上层扫描职责，不在本文件登记范围
//
// 发现的实现/契约偏差登记（回传 module-implementer，不改源码）：
//   [numeric-DEF-1]（低危，语义记录类）Sign(NaN) 返回 0.0f 而非 NaN 透传：
//     契约 = 详设 §5 异常行"NaN 输入 → NaN 透传（比较恒 false），不做静默修正"；
//     实现 = numeric.hpp:59-61（x>0 / x<0 比较恒 false → 落入 0.0f 分支）。
//     处置建议：二选一——① §5/§2.2 追加文档化条目"Sign(NaN)=0"（须走 guardian
//     闸门）；② 实现修正为 NaN 透传。本测试按当前实现行为记录性锚定（CASE
//     "NaN 透传"内含 CHECK(Sign(kNaN)==0.0f)，契约澄清后随契约同步更新）。
//   [numeric-OBS-1]（非缺陷，备忘）SmoothStep 对 x 越界 [edge0,edge1] 做 clamp，
//     实现注释已文档化（numeric.hpp:40），详设 §2.2 未显式书写；属 Hermite 平滑
//     标准语义，测试按 clamp 行为锚定。
//   [numeric-OBS-2]（非缺陷，备忘）Damp 公式本体在详设 §2.2 以"v1-frozen 唯一
//     定义点"归属本叶子而未书写展开式；实现注释（numeric.hpp:45）给出
//     result = current + (target-current)*(1-exp(-rate*dt)) 并与之自洽，
//     测试按该冻结公式 golden 对账。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>
#include <vector>

#include "math/numeric.hpp"

// 叶子自测触达私有设施面（说明见文件头；消费方禁入，本文件例外理由已登记）
#include "math/math_detail/math_invalid_op_counter.hpp"

using namespace engine::math;

namespace {

const float kNaN = std::numeric_limits<float>::quiet_NaN();

// 详设 §6 确定性 golden 口径容差（对齐既有 test_mat.cpp 的 1e-6 golden 惯例）
constexpr float kGoldenTol = 1e-6f;

} // namespace

// ---- 编译期契约锚点（§2.2 签名级：constexpr 可用性 + golden 值冻结锚）----------
static_assert(Lerp(2.0f, 10.0f, 0.5f) == 6.0f, "Lerp midpoint golden is v1-frozen");
static_assert(Lerp(1.0f, 3.0f, 0.0f) == 1.0f && Lerp(1.0f, 3.0f, 1.0f) == 3.0f,
              "Lerp endpoints are v1-frozen");
static_assert(Saturate(-1.0f) == 0.0f && Saturate(0.5f) == 0.5f && Saturate(2.0f) == 1.0f,
              "Saturate clamp [0,1] is v1-frozen");
static_assert(Sign(-3.0f) == -1.0f && Sign(0.0f) == 0.0f && Sign(3.0f) == 1.0f,
              "Sign ternary is v1-frozen");
static_assert(AlmostEqual(1.0f, 1.0f) && !AlmostEqual(1.0f, 1.001f),
              "AlmostEqual hybrid tolerance is v1-frozen");
static_assert(SmoothStep(0.0f, 1.0f, 0.5f) == 0.5f, "SmoothStep midpoint golden is v1-frozen");

// ---- §8 正常：常量 golden -------------------------------------------------------
TEST_CASE("numeric 常量 golden（详设 §2.1/§8 正常行）") {
  CHECK(EPS == 1e-6f);
  // DEG2RAD = π/180、RAD2DEG = 180/π（f32 表示，1e-6 golden 口径）
  CHECK(AlmostEqual(DEG2RAD, static_cast<float>(3.14159265358979323846 / 180.0), kGoldenTol));
  CHECK(AlmostEqual(RAD2DEG, static_cast<float>(180.0 / 3.14159265358979323846), kGoldenTol));
  // 互逆性：DEG2RAD × RAD2DEG ≈ 1
  CHECK(AlmostEqual(DEG2RAD * RAD2DEG, 1.0f, 1e-5f));
  CHECK((DEG2RAD > 0.0f && RAD2DEG > 0.0f));
}

// ---- §8 正常/边界：Lerp 端点/中点 golden + t 越界线性外推（文档化合法）----------
TEST_CASE("numeric Lerp 端点/中点 golden 与 t 越界外推（详设 §2.2/§8 正常+边界行）") {
  // 端点（逐位精确）
  CHECK(Lerp(1.0f, 3.0f, 0.0f) == 1.0f);
  CHECK(Lerp(1.0f, 3.0f, 1.0f) == 3.0f);
  // 中点 golden
  CHECK(Lerp(1.0f, 3.0f, 0.5f) == 2.0f);
  CHECK(Lerp(2.0f, 10.0f, 0.25f) == 4.0f);
  // t 越界 = 线性外推合法（详设 §2.2 文档化）：t=-1 → a-(b-a)；t=2 → 2b-a
  CHECK(Lerp(1.0f, 3.0f, -1.0f) == -1.0f);
  CHECK(Lerp(1.0f, 3.0f, 2.0f) == 5.0f);
  // 恒等：a==b 时任意 t 返回 a
  CHECK(Lerp(7.0f, 7.0f, 0.37f) == 7.0f);
}

// ---- §8 正常/边界：SmoothStep 端点/中点 golden、单调性、越界钳制 ----------------
TEST_CASE("numeric SmoothStep golden/单调性/越界钳制（详设 §2.2/§8 正常+边界行）") {
  // 端点与中点 golden（Hermite：3t²-2t³，t=0.5 → 0.5）
  CHECK(SmoothStep(0.0f, 1.0f, 0.0f) == 0.0f);
  CHECK(SmoothStep(0.0f, 1.0f, 1.0f) == 1.0f);
  CHECK(SmoothStep(0.0f, 1.0f, 0.5f) == 0.5f);
  // 非 0 基准边：SmoothStep(2,4,3) = t=0.5 → 0.5
  CHECK(AlmostEqual(SmoothStep(2.0f, 4.0f, 3.0f), 0.5f, kGoldenTol));
  // 单调性（采样步进 0.05，含端点；记录性，逐对比较）
  float prev = SmoothStep(0.0f, 1.0f, 0.0f);
  for (int i = 1; i <= 20; ++i) {
    const float cur = SmoothStep(0.0f, 1.0f, 0.05f * static_cast<float>(i));
    CHECK(cur >= prev);
    prev = cur;
  }
  // 边界：x 越界钳制（[numeric-OBS-1] 实现文档化行为）
  CHECK(SmoothStep(0.0f, 1.0f, -10.0f) == 0.0f);
  CHECK(SmoothStep(0.0f, 1.0f, 10.0f) == 1.0f);
}

// ---- §8 正常：Damp 收敛终态与 60/30/144fps 无关（父详设 §8 确定性行）-----------
// 数学事实：Damp 每步把差值乘以 exp(-rate*dt)（1-k = exp(-rate*dt)），故累计时间 T
// 后差值 = gap0·exp(-rate·T) 与帧率划分无关（仅 f32 舍入差异）。
TEST_CASE("numeric Damp 收敛终态与 60/30/144fps 无关（详设 §8 正常行）") {
  constexpr float kRate = 4.0f;
  constexpr float kTotalT = 1.0f; // 累计 1 秒
  const float gapAnalytic = std::exp(-kRate * kTotalT); // ≈ 0.018315
  constexpr float kTarget = 10.0f;
  constexpr float kStart = 0.0f;

  auto simulate = [&](int steps) {
    float v = kStart;
    const float dt = kTotalT / static_cast<float>(steps);
    for (int i = 0; i < steps; ++i) {
      v = Damp(v, kTarget, kRate, dt);
    }
    return v;
  };

  const float v60 = simulate(60);
  const float v30 = simulate(30);
  const float v144 = simulate(144);

  // 三种帧率终态互相一致（差值 = 同一解析值，f32 舍入差异放宽到 1e-4）
  CHECK(AlmostEqual(v60, v30, 1e-4f));
  CHECK(AlmostEqual(v60, v144, 1e-4f));
  // 终态对账解析式：v = start + (target-start)·(1-exp(-rate·T))
  CHECK(AlmostEqual(v60, kStart + (kTarget - kStart) * (1.0f - gapAnalytic), 1e-4f));
  // 确已收敛逼近（剩余差值比例 ≈ exp(-4)）
  CHECK(AlmostEqual((kTarget - v60) / (kTarget - kStart), gapAnalytic, 1e-3f));
}

// ---- §8 边界：Damp dt=0 → 返回 current；rate=0 → 恒不收敛 -----------------------
TEST_CASE("numeric Damp 边界：dt=0 与 rate=0（详设 §8 边界行）") {
  // dt=0 → 返回 current（逐位：k = 1-exp(0) = 0）
  CHECK(Damp(3.5f, 100.0f, 8.0f, 0.0f) == 3.5f);
  // rate=0 → 恒不收敛（逐位：k = 1-exp(0) = 0，多步迭代保持 current）
  float v = 3.5f;
  for (int i = 0; i < 1000; ++i) {
    v = Damp(v, 100.0f, 0.0f, 1.0f / 60.0f);
  }
  CHECK(v == 3.5f);
  // 单步冻结公式 golden 对账（[numeric-OBS-2]）：Damp(0,1,2,0.25) = 1-exp(-0.5)
  CHECK(AlmostEqual(Damp(0.0f, 1.0f, 2.0f, 0.25f), 1.0f - std::exp(-0.5f), kGoldenTol));
}

// ---- §8 正常：Saturate/Sign/Snap golden -----------------------------------------
TEST_CASE("numeric Saturate/Sign/Snap golden（详设 §2.2/§8 正常行）") {
  // Saturate clamp [0,1]
  CHECK(Saturate(-0.5f) == 0.0f);
  CHECK(Saturate(0.0f) == 0.0f);
  CHECK(Saturate(0.5f) == 0.5f);
  CHECK(Saturate(1.0f) == 1.0f);
  CHECK(Saturate(2.0f) == 1.0f);
  // Sign：-1/0/+1；x==0 → 0
  CHECK(Sign(-3.0f) == -1.0f);
  CHECK(Sign(-1e-30f) == -1.0f);
  CHECK(Sign(0.0f) == 0.0f);
  CHECK(Sign(1e-30f) == 1.0f);
  CHECK(Sign(3.0f) == 1.0f);
  // Snap 步进对齐（round half away from zero，golden 手工推导）
  CHECK(Snap(1.49f, 0.5f) == 1.5f); // q=2.98 → 3
  CHECK(Snap(1.51f, 0.5f) == 1.5f); // q=3.02 → 3
  CHECK(Snap(1.26f, 0.5f) == 1.5f); // q=2.52 → 3（半值远离零）
  CHECK(Snap(1.24f, 0.5f) == 1.0f); // q=2.48 → 2
  CHECK(Snap(0.0f, 0.5f) == 0.0f);
}

// ---- §8 边界：Snap step 极小/极大、负值半值舍入 ---------------------------------
TEST_CASE("numeric Snap 边界：step 极小/极大与负值舍入（详设 §8 边界行）") {
  // step 极小：Snap(1.0, 1e-8) → q=1e8 整 → 返回 ≈1.0（容差口径）
  CHECK(AlmostEqual(Snap(1.0f, 1e-8f), 1.0f, 1e-4f));
  // step 极大：q≈0 → 舍入到 0 → 返回 0
  CHECK(Snap(100.0f, 1e30f) == 0.0f);
  // 负值：半值远离零（q=-0.5 → -1；q=-1.5 → -2）
  CHECK(Snap(-0.5f, 1.0f) == -1.0f);
  CHECK(Snap(-1.5f, 1.0f) == -2.0f);
  CHECK(Snap(-0.49f, 1.0f) == 0.0f); // q=-0.49 → -0.99 → trunc 0
  CHECK(Snap(-1.49f, 0.5f) == -1.5f); // q=-2.98 → -3
}

// ---- §8 正常：AlmostEqual 小数值域 abs 路径 + 大数值域相对容差路径 --------------
TEST_CASE("numeric AlmostEqual 混合容差：abs 路径与相对容差路径（详设 §2.2/§8 正常行）") {
  // 小数值域 abs 路径：|a-b| ≤ absTol（默认 EPS）
  CHECK(AlmostEqual(1.0f, 1.0f));
  CHECK(AlmostEqual(1.0f, 1.0f + 1e-7f));            // diff=1e-7 ≤ EPS=1e-6
  CHECK(AlmostEqual(0.001f, 0.001f + 1e-7f, 1e-5f)); // 显式 absTol 放宽
  CHECK_FALSE(AlmostEqual(1.0f, 1.001f));            // 1e-3 超出 abs 与相对两条路径
  // 大数值域相对容差路径：diff ≤ 4*EPS*max(|a|,|b|)（1e6 域 ≈ 4.0）
  CHECK(AlmostEqual(1e6f, 1e6f + 3.0f));  // 3.0 ≤ ≈4.0 → true（abs 路径必败，走相对）
  CHECK_FALSE(AlmostEqual(1e6f, 1e6f + 50.0f)); // 50 > ≈4.0 → false
  // 负值域对称：max(|a|,|b|) 取绝对值标定
  CHECK(AlmostEqual(-1e6f, -1e6f + 3.0f));
  CHECK_FALSE(AlmostEqual(-1e6f, -1e6f + 50.0f));
  // 对称性：AlmostEqual(a,b) == AlmostEqual(b,a)
  CHECK(AlmostEqual(1e6f + 3.0f, 1e6f));
  CHECK_FALSE(AlmostEqual(1e6f + 50.0f, 1e6f));
}

// ---- §8 边界：AlmostEqual absTol=0 与默认参数 -----------------------------------
TEST_CASE("numeric AlmostEqual 边界：absTol=0 与默认参数（详设 §8 边界行）") {
  // absTol=0：逐位相等仍 true（diff=0 ≤ 0）
  CHECK(AlmostEqual(2.7182817f, 2.7182817f, 0.0f));
  // absTol=0 时相对容差路径仍然生效（契约：两条件为"或"关系）
  CHECK(AlmostEqual(1.0f, 1.0000001f, 0.0f));     // diff≈1.19e-7 ≤ 4*EPS*1
  CHECK_FALSE(AlmostEqual(1.0f, 1.001f, 0.0f));   // 两路径均败
  // 默认参数 = EPS（签名级契约）
  CHECK(AlmostEqual(1.0f, 1.0f + 5e-7f) == AlmostEqual(1.0f, 1.0f + 5e-7f, EPS));
}

// ---- §8 异常：NaN 透传（不静默修正）----------------------------------------------
TEST_CASE("numeric NaN 透传（详设 §5/§8 异常行）") {
  // Lerp：NaN 透传
  CHECK(std::isnan(Lerp(0.0f, 1.0f, kNaN)));
  CHECK(std::isnan(Lerp(kNaN, 1.0f, 0.5f)));
  // SmoothStep：x 为 NaN → t=NaN，两次钳制比较恒 false → 返回 NaN
  CHECK(std::isnan(SmoothStep(0.0f, 1.0f, kNaN)));
  // Damp：NaN 透传
  CHECK(std::isnan(Damp(1.0f, 2.0f, 1.0f, kNaN)));
  CHECK(std::isnan(Damp(kNaN, 2.0f, 1.0f, 0.016f)));
  // Saturate：比较恒 false → 返回 NaN 本身（契约明示）
  CHECK(std::isnan(Saturate(kNaN)));
  // AlmostEqual：比较恒 false（契约"比较恒 false"路径）
  CHECK_FALSE(AlmostEqual(kNaN, 1.0f));
  CHECK_FALSE(AlmostEqual(1.0f, kNaN));
  CHECK_FALSE(AlmostEqual(kNaN, kNaN));
  // Sign：当前实现落 0.0f 分支——[numeric-DEF-1] 记录性锚定（非契约确认行为，
  // 契约澄清后随契约同步更新）
  CHECK(Sign(kNaN) == 0.0f);
}

// ---- §8 异常：计数设施 DEBUG 生效 + u64 溢出 wrap（详设 §5/§8 异常行，仅 DEBUG）--
// 经叶子自测私有面直接把当前线程计数槽置近满再打点，观察回绕。
TEST_CASE("numeric 计数器 DEBUG 生效与 u64 溢出 wrap（详设 §5/§8 异常行，仅 DEBUG）") {
#ifndef NDEBUG
  using detail::InvalidOpKind;
  auto& block = detail::ThreadCounterBlock();
  const std::uint64_t saved = block.counts[InvalidOpKind::NormalizeZero].load();

  // DEBUG 打点生效：自身槽位 +1
  block.counts[InvalidOpKind::NormalizeZero].store(0);
  detail::MathInvalidOpInc(InvalidOpKind::NormalizeZero);
  CHECK(block.counts[InvalidOpKind::NormalizeZero].load() == 1);

  // u64 溢出 wrap（fetch_add 自然回绕，详设 §5"诊断语义"）
  block.counts[InvalidOpKind::NormalizeZero].store(
      std::numeric_limits<std::uint64_t>::max() - 1);
  detail::MathInvalidOpInc(InvalidOpKind::NormalizeZero); // → max（未回绕）
  CHECK(block.counts[InvalidOpKind::NormalizeZero].load() ==
        std::numeric_limits<std::uint64_t>::max());
  detail::MathInvalidOpInc(InvalidOpKind::NormalizeZero); // → wrap 回 0
  CHECK(block.counts[InvalidOpKind::NormalizeZero].load() == 0);
  detail::MathInvalidOpInc(InvalidOpKind::NormalizeZero); // → 1
  CHECK(block.counts[InvalidOpKind::NormalizeZero].load() == 1);

  // 还原本线程槽位，避免污染后续 CASE 的聚合差分基线
  block.counts[InvalidOpKind::NormalizeZero].store(saved);
#else
  SKIP("RELEASE 构建计数器编译为空（零开销），DEBUG 生效与 wrap 语义仅 DEBUG 验证");
#endif
}

// ---- §8 并发：多线程并发 MathInvalidOpInc 后公共查询门面聚合准确（仅 DEBUG）-----
TEST_CASE("numeric 并发：多线程 Inc 聚合查询准确（详设 §8 并发行，仅 DEBUG）") {
#ifndef NDEBUG
  using detail::InvalidOpKind;
  constexpr int kThreads = 4;
  constexpr int kZeroPerThread = 200;
  constexpr int kSingularPerThread = 150;

  const std::uint64_t beforeAll = MathInvalidOpQuery();
  const std::uint64_t beforeZero =
      detail::MathInvalidOpQueryAggregated(InvalidOpKind::NormalizeZero);
  const std::uint64_t beforeSingular =
      detail::MathInvalidOpQueryAggregated(InvalidOpKind::SingularInverse);

  {
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
      workers.emplace_back([t]() {
        for (int i = 0; i < kZeroPerThread; ++i) {
          detail::MathInvalidOpInc(InvalidOpKind::NormalizeZero);
        }
        for (int i = 0; i < kSingularPerThread; ++i) {
          detail::MathInvalidOpInc(InvalidOpKind::SingularInverse);
        }
      });
    }
    for (auto& w : workers) {
      w.join();
    }
  } // 线程已 join，TLS 块仍在注册链上可读（查询期聚合口径，与 test_mat.cpp 同惯例）

  const std::uint64_t expectZero =
      static_cast<std::uint64_t>(kThreads) * kZeroPerThread;
  const std::uint64_t expectSingular =
      static_cast<std::uint64_t>(kThreads) * kSingularPerThread;

  // 公共门面（唯一公共入口）聚合总数准确
  CHECK(MathInvalidOpQuery() - beforeAll == expectZero + expectSingular);
  // 分类别聚合准确（门面内部实现经叶子自测私有面复核）
  CHECK(detail::MathInvalidOpQueryAggregated(InvalidOpKind::NormalizeZero) - beforeZero ==
        expectZero);
  CHECK(detail::MathInvalidOpQueryAggregated(InvalidOpKind::SingularInverse) -
            beforeSingular ==
        expectSingular);
#else
  SKIP("RELEASE 构建计数器编译为空，并发聚合准确性语义仅 DEBUG 验证");
#endif
}

// ---- §8 并发：thread_local 隔离性（线程 A 计数不影响线程 B 自身槽位差分，仅 DEBUG）
TEST_CASE("numeric 并发：thread_local 隔离性（详设 §8 并发行，仅 DEBUG）") {
#ifndef NDEBUG
  using detail::InvalidOpKind;
  constexpr int kWorkerInc = 300;

  // 主线程（线程 B）自身槽位基线：只含本线程此前打点，与 worker（线程 A）无关
  auto& mainBlock = detail::ThreadCounterBlock();
  const std::uint64_t mainBefore = mainBlock.counts[InvalidOpKind::NormalizeZero].load() +
                                   mainBlock.counts[InvalidOpKind::SingularInverse].load();
  const std::uint64_t aggBefore = MathInvalidOpQuery();

  {
    std::thread worker([]() {
      for (int i = 0; i < kWorkerInc; ++i) {
        detail::MathInvalidOpInc(InvalidOpKind::NormalizeZero);
      }
    });
    worker.join();
  }

  // 隔离性：线程 A 打点后，线程 B 自身槽位差分不变（无交叉污染/丢失更新）
  const std::uint64_t mainAfter = mainBlock.counts[InvalidOpKind::NormalizeZero].load() +
                                  mainBlock.counts[InvalidOpKind::SingularInverse].load();
  CHECK(mainAfter == mainBefore);
  // 聚合差分恰为线程 A 的贡献（聚合读全线程，隔离指 thread_local 写无竞争）
  CHECK(MathInvalidOpQuery() - aggBefore == static_cast<std::uint64_t>(kWorkerInc));
#else
  SKIP("RELEASE 构建计数器编译为空，thread_local 隔离性语义仅 DEBUG 验证");
#endif
}

// =============================================================================
// DEBUG 断言触发段（DEBUG-only，RELEASE 构建跳过方式见文件头注释）：
// 默认不编译；主会话以单独 TU + -DMATH_TEST_ASSERT_TRAP + 不定义 NDEBUG 编译，
// 验证断言路径（断言触发即 abort，为预期行为——用独立可执行分解验证）。
// =============================================================================
#if defined(MATH_TEST_ASSERT_TRAP)

TEST_CASE("numeric DEBUG 断言触发：SmoothStep edge0>=edge1（详设 §5/§8 异常行）") {
  (void)SmoothStep(1.0f, 0.0f, 0.5f); // edge0 > edge1 违约 → assert abort
  FAIL("不应到达：SmoothStep(edge0>=edge1) 断言应触发");
}

TEST_CASE("numeric DEBUG 断言触发：SmoothStep edge0==edge1（详设 §5/§8 异常行）") {
  (void)SmoothStep(1.0f, 1.0f, 0.5f); // 退化区间（除零路径）→ assert abort
  FAIL("不应到达：SmoothStep(edge0==edge1) 断言应触发");
}

TEST_CASE("numeric DEBUG 断言触发：Snap step==0（详设 §5/§8 异常行）") {
  (void)Snap(1.0f, 0.0f); // step>0 前置违约 → assert abort
  FAIL("不应到达：Snap(step==0) 断言应触发");
}

TEST_CASE("numeric DEBUG 断言触发：Snap step<0（详设 §5/§8 异常行）") {
  (void)Snap(1.0f, -0.5f);
  FAIL("不应到达：Snap(step<0) 断言应触发");
}

#endif // MATH_TEST_ASSERT_TRAP
