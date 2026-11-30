// =============================================================================
// Math 叶子单元测试：rand（PCG 确定性随机：Seed/NextU32/NextF32/NextBool/
//                     NextUnitVec3/NextInside）
// 详设路径：docs/math/rand_detailed_design.md（v1.0，冻结落卷 2026-11-29）§8 单元测试清单
// 契约锚点：父详设 docs/math_module_detailed_design.md §2.4/§4.2/§5/§6/§7/§8；
//           split_L1.md §2 L1-4 / §4 依赖子图 / §5 统一禁令（rand 特化）/ §6 表 #7
// 被测头（只读，本文件禁止改动）：include/math/rand.hpp；依赖头 geometry/vec/numeric
// 仅作 Vec3/AABB 值类型与 EPS/AlmostEqual 消费。
//
// 编译预期（主会话，与 test_mat.cpp 同口径）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_rand.cpp -o test_rand
//   （Catch2 v3 amalgamated 自带 main，无需 CATCH_CONFIG_MAIN）
//
// DEBUG 断言触发类用例：集中在本文件末尾 #if defined(MATH_TEST_ASSERT_TRAP)
// 独立编译段（NextU32/NextF32/NextInside 非法参数断言会 abort，不能用 Catch2
// 移除机制表达）。验证方式：单独 TU + 该宏、不定义 NDEBUG 编译运行：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -DMATH_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/math/test_rand.cpp -o test_rand_asserts
// RELEASE 构建跳过方式：不定义 MATH_TEST_ASSERT_TRAP 即整段不编译（assert 在
// RELEASE 本身编译剔除）；默认构建（本文件主体）在 DEBUG/RELEASE 下均不触发
// 任何断言，可安全运行。
//
// golden 口径说明（详设 §8 正常行）：
//   1) 手工推导 golden：由冻结算法文本（XSH-RR 步骤 + rot）直接推导的逐位锚点，
//      不依赖任何实现（Seed(s) 且 s<2^27 首个 RawU32==0；s==2^27 首个==1；
//      s==UINT64_MAX 首个==0xFFF00001）；
//   2) 冻结参考实现对账：本文件内按冻结面文本独立重写的参考（乘法走 32 位
//      分块路径，与被测实现的原生 64 位乘法互为交叉验证），10^6 数值逐位全等；
//   3) 同种子 10^6 数值跨平台 golden 全等的构建变体（禁 fast-math/禁 FMA
//      contraction）归 M1 回归基准集/构建系统，不入本文件（详设 §6/§8）。
//
// 性能锚点豁免登记（归 M1 回归基准集，不入本文件，详设 §8 性能行）：
//   - Rand 吞吐 >= 200M number/s（Mac M1）。
//
// 合规静态扫描登记（本文件生成时对 include/math/rand.hpp 全文（141 行）审阅执行；
// 详设 §8 合规行——静态检查项，非运行时用例）：
//   - 零全局/静态 Rand 实例（split_L1 §5 特化禁令）✔（无 static/全局 Rand 声明）
//   - 零引擎模块 include（含 Core，M-ARB-5）✔
//   - 依赖方向：仅 geometry/vec（+numeric 经 vec 传递可见），零 quat/mat/frustum ✔
//   - 零平台 OS 条件编译宏（DEP-R03，__APPLE__/_WIN32/__linux/_MSC_VER 零命中）✔
//   - include 集 = cassert/cmath/cstdint/type_traits + geometry/vec：
//     【偏差 D-2】<type_traits>（rand.hpp:39）超出详设 §1.3 枚举
//     （仅 <cstdint>/<cmath>/<cassert>），需 guardian 裁定，回传 module-implementer
//
// 发现的实现/契约偏差登记（详见随测试回传的覆盖报告）：
//   D-1：NextF32 契约 "[lo,hi)"（详设 §2.2）可被 f32 舍入击穿——binade 宽区间
//        且 t=(2^24-1)/2^24 时 lo+(hi-lo)*t 舍入恰为 hi（本文件含算术证据 case）
//   D-2：include 集多出 <type_traits>（上述合规扫描项）
//   O-1：lo==hi 流消耗不对称（NextU32 0 步 / NextF32 1 步），契约空白，记录性
//   O-2：rand.hpp:15 注释 "拒绝率 ≈ 0.52" 实为接受率（拒绝率 ≈ 0.48），仅注释
// =============================================================================

#include <catch_amalgamated.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>
#include <type_traits>
#include <vector>

#include "math/geometry.hpp"
#include "math/numeric.hpp"
#include "math/rand.hpp"

using namespace engine::math;

namespace {

// 容差比较辅助（对齐 numeric.hpp::AlmostEqual，golden 口径）
bool AlmostEqual3(Vec3 a, Vec3 b, float tol = 1e-6f) noexcept {
  return AlmostEqual(a.x, b.x, tol) && AlmostEqual(a.y, b.y, tol) &&
         AlmostEqual(a.z, b.z, tol);
}

// 逐位全等辅助（IEEE == 语义；并发/golden 全等口径用）
bool ExactlyEqual3(Vec3 a, Vec3 b) noexcept {
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

// ---- 冻结参考实现（按详设/头注释冻结面文本独立重写；非被测实现复制）------------
// 乘法刻意走 32 位分块路径（与被测实现的原生 64 位乘法交叉验证；
// 模 2^64 环同态：cross 仅低 32 位参与 <<?32 项，溢出位自然丢弃）。
struct RefRand {
  std::uint64_t state;
};

constexpr std::uint64_t RefMul64(std::uint64_t a, std::uint64_t b) noexcept {
  const std::uint64_t aLo = a & 0xFFFFFFFFULL;
  const std::uint64_t aHi = a >> 32u;
  const std::uint64_t bLo = b & 0xFFFFFFFFULL;
  const std::uint64_t bHi = b >> 32u;
  const std::uint64_t cross = aHi * bLo + aLo * bHi;
  return (cross << 32u) + aLo * bLo;
}

// 冻结常数（PCG 默认：乘数 + 固定奇增量，rand.hpp 文件头注释块/详设 §0）
constexpr std::uint64_t kRefMultiplier = 6364136223846793005ULL;
constexpr std::uint64_t kRefIncrement = 1442695040888963407ULL;

std::uint32_t RefRawU32(RefRand& r) noexcept {
  const std::uint64_t oldState = r.state;
  r.state = RefMul64(kRefMultiplier, oldState) + kRefIncrement;
  // XSH：64→32 异或移位；RR：随机右旋（低 5 位旋转量）
  const std::uint32_t xorshifted =
      static_cast<std::uint32_t>(((oldState >> 18u) ^ oldState) >> 27u);
  const std::uint32_t rot = static_cast<std::uint32_t>(oldState >> 59u);
  return (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
}

// u32→f32 映射（v1-frozen：(raw>>8) * 2^-24，中间精度全程 f32）
float RefMapUnit(RefRand& r) noexcept {
  return static_cast<float>(RefRawU32(r) >> 8u) * (1.0f / 16777216.0f);
}

} // namespace

// ---- §2.1 布局：测试内复核断言（v1-frozen 唯一定义点的测试锚点）------------------
static_assert(sizeof(Rand) == 8 && alignof(Rand) == 8, "Rand layout is v1-frozen: 8B/8");
static_assert(std::is_trivially_copyable_v<Rand>, "Rand must stay trivially copyable");
static_assert(!std::is_pointer_v<decltype(Rand::state)> &&
                  !std::is_reference_v<decltype(Rand::state)>,
              "Rand 不得含指针/引用成员");

TEST_CASE("rand 布局冻结锚点（详设 §2.1/§8）") {
  // 编译期断言已在上方面定；此处再留运行期复核（供日志可见性）
  STATIC_REQUIRE((sizeof(Rand) == 8 && alignof(Rand) == 8));
  STATIC_REQUIRE(std::is_trivially_copyable_v<Rand>);
  STATIC_REQUIRE(std::is_trivially_destructible_v<Rand>);
  STATIC_REQUIRE(std::is_standard_layout_v<Rand>);
}

// ---- §8 正常：手工推导 golden（不依赖任何实现，纯算法文本推导）------------------
// 推导：Seed(s) 直接以 s 为 LCG 状态；首个输出 oldState=s。
// s < 2^27 时 (s>>18)^s 仍 < 2^27 → >>27 == 0，且 rot = s>>59 == 0 → 输出 0；
// s == 2^27 时 (s>>18)^s = 2^27+2^9 → >>27 == 1 → 输出 1；
// s == UINT64_MAX 时 (s>>18)^s = 0xFFFFC00000000000 → >>27 = 2^37-2^19，
//   截断 u32 = 2^32-2^19 = 0xFFF80000，rot = 31，右旋 31 位 = 左旋 1 位
//   → 0xFFF00000 | 1 = 0xFFF00001。
TEST_CASE("rand Seed 手工推导 golden 锚点（详设 §8 正常行）") {
  // s < 2^27 → 首个 RawU32 == 0（含种子 0 与最大 u64 边界）
  for (const std::uint64_t s : {0ULL, 1ULL, 42ULL, 100000000ULL}) {
    Rand r = Seed(s);
    CHECK(detail::RawU32(r) == 0u);
    // golden 同时覆盖公共 API 映射路径（raw 0 → 各映射恒为下界/0/false；
    // 每条路径独立构造、各只抽首个，golden 锚定面 = 首个 raw==0。
    // API 契约 = 非常量左值引用（状态推进型），故每路径以独立局部变量承接）
    Rand g1 = Seed(s);
    CHECK(NextF32(g1, 0.0f, 1.0f) == 0.0f);
    Rand g2 = Seed(s);
    CHECK(NextF32(g2, -1.0f, 1.0f) == -1.0f);
    Rand g3 = Seed(s);
    CHECK(NextF32(g3, 3.25f, 10.25f) == 3.25f);
    Rand g4 = Seed(s);
    CHECK(NextBool(g4) == false);
    Rand g5 = Seed(s);
    CHECK(NextU32(g5, 0u, 7u) == 0u);
  }
  // s == 2^27 → 首个 RawU32 == 1
  {
    Rand r = Seed(134217728ULL); // 2^27
    CHECK(detail::RawU32(r) == 1u);
  }
  // s == UINT64_MAX → 首个 RawU32 == 0xFFF00001（推导见 case 注释）
  {
    Rand r = Seed(std::numeric_limits<std::uint64_t>::max());
    CHECK(detail::RawU32(r) == 0xFFF00001u);
  }
  // 边界种子序列有效性：0 与 UINT64_MAX 各推进 10^4 步不崩、输出有限且序列可复现
  // （先对齐步进再做映射消耗：RawU32 各取一步逐位比对，NextF32 消耗不参与比对位相）
  for (const std::uint64_t s : {0ULL, std::numeric_limits<std::uint64_t>::max()}) {
    Rand a = Seed(s);
    Rand b = Seed(s);
    for (int i = 0; i < 10000; ++i) {
      const std::uint32_t ra = detail::RawU32(a);
      const std::uint32_t rb = detail::RawU32(b);
      CHECK(rb == ra); // 同种子逐位可复现
      const float f = NextF32(a, -1e30f, 1e30f); // a 消耗 1 步（映射路径）
      CHECK(std::isfinite(f));
      (void)detail::RawU32(b); // b 同步消耗 1 步，保持两侧步序对齐
    }
  }
}

// ---- §8 正常：同种子序列 golden 对账（冻结参考实现，10^6 逐位全等）--------------
TEST_CASE("rand golden 对账：原始流 10^6 数值与冻结参考实现逐位全等（详设 §8 正常行）") {
  constexpr int kN = 1000000;
  Rand r = Seed(0x2026113020261130ULL);
  RefRand ref{0x2026113020261130ULL};
  for (int i = 0; i < kN; ++i) {
    const std::uint32_t got = detail::RawU32(r);
    const std::uint32_t want = RefRawU32(ref);
    if (got != want) {
      FAIL("RawU32 golden 失配 @ step " << i << ": got=" << got << " want=" << want
           << " state=" << r.state << " refState=" << ref.state);
      return;
    }
  }
  CHECK(r.state == ref.state); // 状态推进路径同速同值
}

// ---- §8 正常：公共 API 映射路径与参考实现逐位全等 --------------------------------
TEST_CASE("rand golden 对账：NextF32/NextBool/NextU32 映射与参考实现全等（详设 §8 正常行）") {
  constexpr int kN = 200000;
  // NextF32(0,1)：冻结映射公式逐位对账（t = (raw>>8)*2^-24，中间精度 f32）
  {
    Rand r = Seed(0xA5A5A5A5ULL);
    RefRand ref{0xA5A5A5A5ULL};
    for (int i = 0; i < kN; ++i) {
      const float got = NextF32(r, 0.0f, 1.0f);
      const float want = RefMapUnit(ref);
      REQUIRE(got == want); // IEEE ==：映射公式与中间精度逐位全等口径
    }
  }
  // NextF32 一般区间：lo + (hi-lo)*t 公式逐位对账
  {
    Rand r = Seed(0x5C5C5C5CULL);
    RefRand ref{0x5C5C5C5CULL};
    for (int i = 0; i < kN; ++i) {
      const float got = NextF32(r, -100.0f, 100.0f);
      const float want = -100.0f + 200.0f * RefMapUnit(ref);
      REQUIRE(got == want);
    }
  }
  // NextBool：位抽取语义（原始流最低位）
  {
    Rand r = Seed(0xB0B0B0B0ULL);
    RefRand ref{0xB0B0B0B0ULL};
    bool sawTrue = false;
    bool sawFalse = false;
    for (int i = 0; i < kN; ++i) {
      const bool got = NextBool(r);
      const bool want = (RefRawU32(ref) & 1u) != 0u;
      REQUIRE(got == want);
      sawTrue = sawTrue || got;
      sawFalse = sawFalse || !got;
    }
    CHECK(sawTrue);
    CHECK(sawFalse); // 大样本两极均现（固定种子，确定性成立前提下稳定）
  }
  // NextU32：[lo,hi) 模映射逐位对账（lo + raw % (hi-lo)）
  {
    Rand r = Seed(0x1234ABCDULL);
    RefRand ref{0x1234ABCDULL};
    for (int i = 0; i < kN; ++i) {
      const std::uint32_t got = NextU32(r, 100u, 1100u);
      const std::uint32_t want = 100u + RefRawU32(ref) % 1000u;
      REQUIRE(got == want);
    }
  }
}

// ---- §8 正常/§4/§7：确定性复现与 u64 状态快照回放 --------------------------------
TEST_CASE("rand 确定性复现与 u64 状态快照存取回放（详设 §1.1/§4/§7）") {
  constexpr std::uint64_t kSeed = 0x9E3779B97F4A7C15ULL;

  // 同种子两次构造 → 序列逐位全等（跨平台一致性由构建变体保证，本处验确定性本身）
  {
    Rand a = Seed(kSeed);
    Rand b = Seed(kSeed);
    for (int i = 0; i < 1000; ++i) {
      CHECK(NextF32(a, 0.0f, 1.0f) == NextF32(b, 0.0f, 1.0f));
      CHECK(NextU32(a, 0u, 1000u) == NextU32(b, 0u, 1000u));
      CHECK(NextBool(a) == NextBool(b));
    }
  }

  // 状态快照：state 以 u64 写出/读回（详设 §7 上层序列化器口径）→ 序列无缝续接
  {
    Rand r = Seed(kSeed);
    for (int i = 0; i < 10; ++i) {
      NextF32(r, 0.0f, 1.0f);
    }
    const std::uint64_t snap = r.state; // 存档字段（u64）
    Rand restored = Rand{snap};   // 读回重构（本叶子只承诺 u64 语义；API 为非 const 引用）

    std::vector<float> cont;
    for (int i = 0; i < 100; ++i) {
      cont.push_back(NextF32(r, 0.0f, 1.0f));
    }
    std::vector<float> replay;
    for (int i = 0; i < 100; ++i) {
      replay.push_back(NextF32(restored, 0.0f, 1.0f));
    }
    REQUIRE(cont.size() == replay.size());
    for (size_t i = 0; i < cont.size(); ++i) {
      CHECK(cont[i] == replay[i]); // 续玩/回放口径：逐位全等
    }
  }
}

// ---- §8 正常/边界：NextU32 区间语义与 lo==hi 锚点 --------------------------------
TEST_CASE("rand NextU32 区间语义与 lo==hi（详设 §8 正常/边界行）") {
  Rand r = Seed(0xF00DFACEULL);
  // 一般区间：[lo,hi) 严格开上界（uint 精确算术，无舍入歧义）
  for (int i = 0; i < 100000; ++i) {
    const std::uint32_t v = NextU32(r, 0u, 10u);
    CHECK(v < 10u);
  }
  // 全桶覆盖（100k 样本对 10 桶，缺桶概率为 0 量级；固定种子下确定性）
  {
    Rand rc = Seed(0xF00DFACEULL);
    bool seen[10] = {};
    for (int i = 0; i < 100000; ++i) {
      seen[NextU32(rc, 0u, 10u)] = true;
    }
    for (int b = 0; b < 10; ++b) {
      CHECK(seen[b]);
    }
  }
  // 大值域区间
  for (int i = 0; i < 100000; ++i) {
    const std::uint32_t v = NextU32(r, 4294967280u, 4294967295u); // UINT32_MAX-15..MAX
    CHECK(v >= 4294967280u);
    CHECK(v < 4294967295u);
  }
  // lo==hi 恒返回 lo（详设 §8 边界锚点）
  CHECK(NextU32(r, 42u, 42u) == 42u);
  CHECK(NextU32(r, 0u, 0u) == 0u);
  CHECK(NextU32(r, 4294967295u, 4294967295u) == 4294967295u);
  // 记录性（O-1）：契约未规定 lo==hi 的流消耗语义；实现为 0 步（不消费）。
  // 与 NextF32 的 lo==hi（恒消费 1 步，见 NextF32 case）不对称——契约空白登记。
  {
    Rand rc = Seed(0xF00DFACEULL);
    const std::uint64_t before = rc.state;
    (void)NextU32(rc, 7u, 7u);
    CHECK(rc.state == before);
  }
}

// ---- §8 正常/边界：NextF32 区间语义与 lo==hi --------------------------------------
TEST_CASE("rand NextF32 区间语义与 lo==hi（详设 §8 正常/边界行）") {
  Rand r = Seed(0x0DDBA11ULL);
  // 一般区间：结果落在 [lo, hi]（开上界强断言仅对舍入安全区间给出，见记录性 case）
  for (int i = 0; i < 100000; ++i) {
    const float v = NextF32(r, -100.0f, 100.0f);
    CHECK(v >= -100.0f);
    CHECK(v <= 100.0f);
  }
  // 舍入安全区间（lo=0,hi=1：t<1 且 0+1*t 无进位路径）→ 严格 [0,1) 开上界
  for (int i = 0; i < 100000; ++i) {
    const float v = NextF32(r, 0.0f, 1.0f);
    CHECK(v >= 0.0f);
    CHECK(v < 1.0f);
  }
  // lo==hi 恒返回 lo（详设 §8 边界锚点）
  CHECK(NextF32(r, 3.5f, 3.5f) == 3.5f);
  CHECK(NextF32(r, -2.0f, -2.0f) == -2.0f);
  // 记录性（O-1）：lo==hi 实现恒消费 1 步（MapUnitInterval 无条件调用）；
  // 与 NextU32 lo==hi 的 0 步不对称——契约空白登记（跨平台确定性不受影响）。
  {
    Rand rc = Seed(0x0DDBA11ULL);
    const std::uint64_t before = rc.state;
    (void)NextF32(rc, 1.0f, 1.0f);
    Rand twin = Seed(0x0DDBA11ULL);
    detail::RawU32(twin);
    CHECK(rc.state == twin.state); // 恰好 1 步
  }
  // 负/混合区间符号正确性
  for (int i = 0; i < 10000; ++i) {
    const float v = NextF32(r, -5.0f, 5.0f);
    CHECK(v >= -5.0f);
    CHECK(v <= 5.0f);
  }
}

// ---- 缺陷 D-1 算术证据：NextF32 契约 [lo,hi) 可被 f32 舍入击穿 --------------------
// 契约（详设 §2.2）：NextF32 ∈ [lo,hi) 浮点；实现（rand.hpp:105）：
//   lo + (hi - lo) * MapUnitInterval(r)，其中 t = (raw>>8)*2^-24 ∈ [0,1)。
// 冻结映射公式下 t_max = (2^24-1)/2^24 = 1 - 2^-24。对 binade 宽区间
// （lo=2^20, hi=2^21）：(hi-lo)*t = 2^20 - 2^-4（可精确表示），
// lo + 该值 = 2^21 - 2^-4，位于 binade [2^20,2^21)（ulp=2^-3）的
// 2^21-2^-3 与 2^21 的正中点，ties-to-even 舍入 → 恰为 hi。
// 本 case 用与实现完全相同的 f32 运算复现该舍入路径（不采样、不依赖特定种子）。
TEST_CASE("rand 记录性证据：f32 舍入可击穿 NextF32 开上界（缺陷 D-1 佐证，详设 §2.2）") {
  const float lo = 2097152.0f;      // 2^20
  const float hi = 4194304.0f;      // 2^21
  const float t = 1.0f - 0x1p-24f;  // 映射公式可产出的最大 t = (2^24-1)/2^24
  const float v = lo + (hi - lo) * t; // 与 rand.hpp:105 相同的 f32 运算
  WARN("D-1: NextF32 契约 [lo,hi) 被冻结映射公式的 f32 舍入击穿——本证据 case 中 "
       "lo+(hi-lo)*t 舍入为 hi；须 module-implementer/guardian 裁定（后置钳制或契约口径修订）");
  CHECK(v == hi); // 证据性断言：舍入确实命中 hi → 开上界契约不成立
}

// ---- §2.2/§8 边界：NextBool 位抽取语义 --------------------------------------------
TEST_CASE("rand NextBool 位抽取语义（详设 §2.2）") {
  // 位抽取语义对账已在 golden case 覆盖（RefRawU32 & 1）；此处补统计平衡性
  Rand r = Seed(0xB16B00B5ULL);
  int ones = 0;
  constexpr int kN = 200000;
  for (int i = 0; i < kN; ++i) {
    ones += NextBool(r) ? 1 : 0;
  }
  // 二项分布 p=0.5，N=2e5 → σ≈224；±0.01N≈2000 ≈ 9σ，固定种子下确定性稳定
  CHECK(ones > kN / 2 - kN / 100);
  CHECK(ones < kN / 2 + kN / 100);
}

// ---- §8 边界：NextUnitVec3 单位性与球面均匀分布统计检验 ---------------------------
// 统一球面上 z 分量精确服从 [-1,1] 均匀分布（球面均匀的充要特征）：
//   P(z>t) = (1-t)/2。取样本统计 z 的均值/分位分数，容差取 ~9σ。
TEST_CASE("rand NextUnitVec3 单位性与分布统计检验（详设 §8 边界行）") {
  constexpr int kN = 200000;
  Rand r = Seed(0xC0FFEEULL);

  double sumZ = 0.0;
  int gtHalf = 0;
  int gtZero = 0;
  for (int i = 0; i < kN; ++i) {
    const Vec3 v = NextUnitVec3(r);
    // 单位性：分量有界 + 重算 len2 ≈ 1（f32 归一化舍入余量，1e-5 容差）
    CHECK((v.x >= -1.0f && v.x <= 1.0f));
    CHECK((v.y >= -1.0f && v.y <= 1.0f));
    CHECK((v.z >= -1.0f && v.z <= 1.0f));
    const float len2 = v.x * v.x + v.y * v.y + v.z * v.z;
    CHECK(AlmostEqual(1.0f, len2, 1e-5f));
    // 分布统计（z ∈ [-1,1] 精确均匀）
    sumZ += v.z;
    if (v.z > 0.0f) { ++gtZero; }
    if (v.z > 0.5f) { ++gtHalf; }
  }
  const double meanZ = sumZ / kN;
  CHECK(meanZ > -0.01); // σ(mean)=1/sqrt(3N)≈0.0013 → 0.01 ≈ 8σ
  CHECK(meanZ < 0.01);
  CHECK(gtZero > static_cast<int>(kN * 0.49)); // P(z>0)=0.5，σ≈0.0011
  CHECK(gtZero < static_cast<int>(kN * 0.51));
  CHECK(gtHalf > static_cast<int>(kN * 0.24)); // P(z>0.5)=0.25，σ≈0.001
  CHECK(gtHalf < static_cast<int>(kN * 0.26));

  // 退化自防护路径（详设 §5）：近零/超单位候选被拒绝——以"产出恒为单位向量、
  // 无 inf/NaN 外泄 + 大样本序列确定性"间接覆盖（候选注入面在 detail 之外，
  // 黑盒口径无直接触发手段；固定种子复现两轮逐位全等）
  {
    Rand a = Seed(0xDEADC0DEULL);
    Rand b = Seed(0xDEADC0DEULL);
    for (int i = 0; i < 2000; ++i) {
      const Vec3 va = NextUnitVec3(a);
      const Vec3 vb = NextUnitVec3(b);
      CHECK(ExactlyEqual3(va, vb)); // 同种子拒绝路径逐位一致（消耗序列跨平台一致口径）
      CHECK((std::isfinite(va.x) && std::isfinite(va.y) && std::isfinite(va.z)));
    }
  }
}

// ---- §8 边界：NextInside 单位盒/退化盒 --------------------------------------------
TEST_CASE("rand NextInside 单位盒/退化盒（详设 §8 边界行）") {
  Rand r = Seed(0xFEEDFACEULL);

  // 单位盒 [0,1)^3：逐分量落盒内
  const AABB unit{Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}};
  for (int i = 0; i < 50000; ++i) {
    const Vec3 p = NextInside(r, unit);
    CHECK((p.x >= 0.0f && p.x <= 1.0f));
    CHECK((p.y >= 0.0f && p.y <= 1.0f));
    CHECK((p.z >= 0.0f && p.z <= 1.0f));
  }
  // 一般盒（含负区间）
  const AABB box{Vec3{-10.0f, -5.0f, 2.0f}, Vec3{10.0f, 5.0f, 8.0f}};
  for (int i = 0; i < 50000; ++i) {
    const Vec3 p = NextInside(r, box);
    CHECK((p.x >= -10.0f && p.x <= 10.0f));
    CHECK((p.y >= -5.0f && p.y <= 5.0f));
    CHECK((p.z >= 2.0f && p.z <= 8.0f));
  }
  // 退化盒（体积→点）：逐分量 min==max → 恒返回该角点（NextF32 lo==hi 锚点）
  const AABB point{Vec3{3.0f, -4.0f, 5.0f}, Vec3{3.0f, -4.0f, 5.0f}};
  for (int i = 0; i < 100; ++i) {
    const Vec3 p = NextInside(r, point);
    CHECK(p.x == 3.0f);
    CHECK(p.y == -4.0f);
    CHECK(p.z == 5.0f);
  }
  // 记录性：退化盒/任意盒消耗恰 3 步（逐分量 NextF32 合成，详设 §2.2 表）
  {
    Rand rc = Seed(0xFEEDFACEULL);
    const AABB b{Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 2.0f, 3.0f}};
    (void)NextInside(rc, b);
    Rand twin = Seed(0xFEEDFACEULL);
    detail::RawU32(twin);
    detail::RawU32(twin);
    detail::RawU32(twin);
    CHECK(rc.state == twin.state);
  }
}

// ---- §3/§8 并发：拷贝 = 序列分叉、拷贝独立性（父详设 §8 测试锚点）-----------------
TEST_CASE("rand 并发：拷贝=序列分叉与拷贝独立性（详设 §3/§8 并发行）") {
  constexpr std::uint64_t kSeed = 0x51D5EEDBULL;

  // 分叉点一致性：拷贝瞬间起两流逐位相同
  for (const int k : {0, 7, 33, 1000}) {
    Rand a = Seed(kSeed);
    for (int i = 0; i < k; ++i) {
      (void)NextU32(a, 0u, 1000000u);
    }
    Rand b = a; // 拷贝 = 序列分叉（值语义，8B trivially copyable；API 为非 const 引用故不可 const）
    CHECK(a.state == b.state);
    CHECK(NextF32(a, 0.0f, 1.0f) == NextF32(b, 0.0f, 1.0f));
    CHECK(NextBool(a) == NextBool(b));
    const Vec3 va = NextUnitVec3(a);
    const Vec3 vb = NextUnitVec3(b);
    CHECK(ExactlyEqual3(va, vb));
  }

  // 独立性：分叉后推进 a 不影响 b；b 的后续与"从头重放至分叉点"的流全等
  {
    Rand a = Seed(kSeed);
    for (int i = 0; i < 33; ++i) {
      (void)NextU32(a, 0u, 1000000u);
    }
    Rand b = a; // 分叉 @33
    const std::uint64_t forkState = b.state; // 分叉点快照（b 推进前）
    Rand bf = b;                             // 分叉点值拷贝（重放对账用，b/b2 随后各自推进）
    for (int i = 0; i < 500; ++i) {
      (void)NextU32(a, 0u, 1000000u);
    }
    CHECK(a.state != b.state); // 已分道
    Rand b2 = b;
    CHECK(NextF32(b, 0.0f, 1.0f) == NextF32(b2, 0.0f, 1.0f)); // b 未被 a 污染

    Rand c = Seed(kSeed);
    for (int i = 0; i < 33; ++i) {
      (void)NextU32(c, 0u, 1000000u);
    }
    CHECK(c.state == forkState); // 分叉点可复现：重放 33 步 == 分叉点快照
    CHECK(NextUnitVec3(bf).x == NextUnitVec3(c).x);
  }
}

// ---- §8 并发：独立 Rand 值多线程并行推进与单线程逐序列全等 -------------------------
TEST_CASE("rand 并发：独立 Rand 多线程推进与单线程逐序列全等（详设 §8 并发行）") {
  constexpr int kThreads = 4;
  constexpr int kIters = 20000;
  const std::uint64_t kThreadSeeds[kThreads] = {
      0x123456789ABCDEFULL, 0ULL,
      std::numeric_limits<std::uint64_t>::max(), 0x9E3779B97F4A7C15ULL};

  // 单线程基线：每线程种子独立成流（NextU32/NextF32/NextBool/NextUnitVec3 混合序列）
  std::vector<std::vector<std::uint32_t>> baseU(kThreads);
  std::vector<std::vector<float>> baseF(kThreads);
  std::vector<std::vector<char>> baseB(kThreads);
  std::vector<std::vector<Vec3>> baseV(kThreads);
  for (int t = 0; t < kThreads; ++t) {
    Rand r = Seed(kThreadSeeds[t]);
    for (int i = 0; i < kIters; ++i) {
      baseU[t].push_back(NextU32(r, 0u, 1000u));
      baseF[t].push_back(NextF32(r, -1.0f, 1.0f));
      baseB[t].push_back(NextBool(r) ? 1 : 0);
      baseV[t].push_back(NextUnitVec3(r));
    }
  }

  // 多线程并行重算：每线程持独立 Rand 值（[Any] 纪律：无共享可变状态）
  std::vector<std::vector<std::uint32_t>> parU(kThreads);
  std::vector<std::vector<float>> parF(kThreads);
  std::vector<std::vector<char>> parB(kThreads);
  std::vector<std::vector<Vec3>> parV(kThreads);
  {
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
      workers.emplace_back([t, &kThreadSeeds, &parU, &parF, &parB, &parV]() {
        Rand r = Seed(kThreadSeeds[t]); // 线程本地 Rand：种子所有权归线程
        for (int i = 0; i < kIters; ++i) {
          parU[t].push_back(NextU32(r, 0u, 1000u));
          parF[t].push_back(NextF32(r, -1.0f, 1.0f));
          parB[t].push_back(NextBool(r) ? 1 : 0);
          parV[t].push_back(NextUnitVec3(r));
        }
      });
    }
    for (auto& w : workers) {
      w.join();
    }
  }

  // 全等（确定性构建约束下同种子同调用序列 → 逐位一致；IEEE == 全等口径）
  for (int t = 0; t < kThreads; ++t) {
    REQUIRE(parU[t].size() == baseU[t].size());
    for (int i = 0; i < kIters; ++i) {
      CHECK(parU[t][i] == baseU[t][i]);
      CHECK(parF[t][i] == baseF[t][i]);
      CHECK(parB[t][i] == baseB[t][i]);
      CHECK(ExactlyEqual3(parV[t][i], baseV[t][i]));
    }
  }
}

// =============================================================================
// DEBUG 断言触发类用例（详设 §5/§8 异常行）：独立编译段，同 test_mat.cpp 口径。
// 默认不编译；主会话以单独 TU + -DMATH_TEST_ASSERT_TRAP + 不定义 NDEBUG 编译运行。
// RELEASE 构建下 assert 被剔除且违约行为未定义（详设 §5），本段不参与 RELEASE。
// =============================================================================
#if defined(MATH_TEST_ASSERT_TRAP)

TEST_CASE("rand DEBUG 断言触发：NextU32 lo>hi（详设 §5/§8 异常行）") {
  Rand r = Seed(1);
  (void)NextU32(r, 10u, 5u); // assert(lo <= hi) → abort
}

TEST_CASE("rand DEBUG 断言触发：NextF32 lo>hi（详设 §5/§8 异常行）") {
  Rand r = Seed(1);
  (void)NextF32(r, 5.0f, -5.0f); // assert(lo <= hi) → abort
}

TEST_CASE("rand DEBUG 断言触发：NextF32 NaN 端点（详设 §5/§8 异常行）") {
  Rand r = Seed(1);
  const float nan = std::numeric_limits<float>::quiet_NaN();
  (void)NextF32(r, nan, 1.0f); // assert(isfinite(lo)) → abort
}

TEST_CASE("rand DEBUG 断言触发：NextF32 inf 端点（详设 §5/§8 异常行）") {
  Rand r = Seed(1);
  const float inf = std::numeric_limits<float>::infinity();
  (void)NextF32(r, 0.0f, inf); // assert(isfinite(hi)) → abort
}

TEST_CASE("rand DEBUG 断言触发：NextInside inverted AABB（详设 §5/§8 异常行）") {
  Rand r = Seed(1);
  const AABB inverted{Vec3{2.0f, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}}; // min.x > max.x
  (void)NextInside(r, inverted); // assert(min<=max 不变量) → abort
}

#endif // MATH_TEST_ASSERT_TRAP
