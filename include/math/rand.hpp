// =============================================================================
// Math 叶子：rand —— 确定性随机（PCG 变体：Seed/NextU32/NextF32/NextBool/
//            NextUnitVec3/NextInside）
// 详设路径：docs/math/rand_detailed_design.md（v1.0，冻结落卷 2026-11-29）
// 契约锚点：父详设 docs/math_module_detailed_design.md §2.4/§4.2/§5/§6/§7；
//           split_L1.md §2 L1-4 / §4 依赖子图 / §5 统一禁令（rand 特化）/ §6 表 #7
// 冻结面（v1-frozen 唯一定义点，详设 §0 冻结归属提示）：
//   算法 = PCG-XSH-RR 64→32（乘数 6364136223846793005，固定奇增量
//          1442695040888963407，输出函数 = 18 位异或移位 + 27 位右移 +
//          随机右旋 rotate-right，详见 detail::RawU32 注释）；
//   种子语义 = Seed(s) 直接以 s 为 LCG 初始状态（s 任意 u64 合法，含 0 与
//          UINT64_MAX；固定奇增量保证全周期 2^64，同种子跨平台序列逐位相同）；
//   u32→f32 映射公式 = (raw >> 8) * (1.0f / 16777216.0f)，中间精度全程 f32
//          （父详设 §4.2："映射公式含中间精度选择随算法一并 v1-frozen"）；
//   NextUnitVec3 = Marsaglia 立方体拒绝法（期望 O(1)：拒绝率 ≈ 0.52；不用
//          三角函数——libm sin/cos 无跨平台逐位保证，sqrt 按 IEEE 754 精确
//          舍入逐位可复现）；归一化路径与容差随本实现冻结（近零/超单位由
//          拒绝条件 len2 ∈ [EPS², 1) 自防护，详设 §5"内部自防护"行）。
//   以上任一改动 = 破坏存档/回放兼容（详设 §7），须走 ARB-D06 + 存档迁移评估。
// 确定性约束（父详设 §4.2 v1-frozen 声明）：本叶子全部 TU 禁 fast-math、
//   禁 FMA contraction（-ffp-contract=off）——构建系统保证，源内不使用平台
//   OS 条件编译宏（DEP-R03）、禁用平台熵源等不可复现来源。
// 依赖：模块内 vec（NextUnitVec3 返回 Vec3）、geometry（NextInside 消费
//       AABB 值类型，只消费不复述）、numeric（EPS/浮点工具，经 vec.hpp 传递
//       可见）；外部仅标准库 <cassert>/<cmath>/<cstdint>/<type_traits>；
//       零引擎模块 include（含 Core，M-ARB-5）。
// 线程：全部接口 [Any]（无共享状态——可变性仅在调用方持有的 Rand 值上经
//       非 const 引用出参推进；同一 Rand 值并发推进属调用方违约，详设 §2.3）。
// 所有权：Rand 为 8B trivially copyable 值类型，按值持有于调用方系统（ECS
//       系统内传递）；模块零全局/静态 Rand 实例（split_L1 §5 特化禁令，
//       确定性回放前提）；拷贝 Rand = 序列分叉（父详设 §8 测试锚点）。
// =============================================================================

#pragma once

#include <cassert>
#include <cmath>
#include <cstdint>
#include <type_traits>

#include "math/geometry.hpp" // AABB（geometry 叶，只消费；split_L1 §4 DAG）
#include "math/vec.hpp"      // Vec3（vec 叶；rand 直连 vec 为冗余合法边）

namespace engine::math {

// ---- §2.1 类型（v1-frozen 唯一定义点）------------------------------------------
// POD 聚合：trivially copyable、无虚函数、无指针/引用成员、无堆操作；
// 状态可由上层序列化器以 u64 字段写出/读回（详设 §7，本叶子只承诺 u64 语义）。
struct Rand {
  std::uint64_t state;
};

static_assert(sizeof(Rand) == 8 && alignof(Rand) == 8, "Rand layout is v1-frozen: 8B/8");
static_assert(std::is_trivially_copyable_v<Rand>, "Rand must stay trivially copyable (v1-frozen value type)");

// ---- detail：PCG-XSH-RR 64→32 原始流（私有实现面，非公共 API）-------------------
namespace detail {

// PCG 默认 LCG 常量（v1-frozen，见文件头注释块；本头即唯一定义点）
inline constexpr std::uint64_t kPcgMultiplier = 6364136223846793005ULL;
inline constexpr std::uint64_t kPcgIncrement = 1442695040888963407ULL; // 奇数：全周期保证

// 推进状态并产出 32 位伪随机数（NextU32 的常数步位运算核心，详设 §6）。
inline std::uint32_t RawU32(Rand& r) noexcept {
  const std::uint64_t oldState = r.state;
  r.state = oldState * kPcgMultiplier + kPcgIncrement;
  // XSH：64 位状态 → 32 位；RR：随机右旋（低 5 位作旋转量）
  const std::uint32_t xorshifted =
      static_cast<std::uint32_t>(((oldState >> 18u) ^ oldState) >> 27u);
  const std::uint32_t rot = static_cast<std::uint32_t>(oldState >> 59u);
  return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31u));
}

// u32→f32 映射（v1-frozen，父详设 §4.2）：取高 24 位，t ∈ [0,1)；
// 中间精度全程 f32，禁 FMA contraction 构建约束下逐位跨平台一致。
inline float MapUnitInterval(Rand& r) noexcept {
  return static_cast<float>(RawU32(r) >> 8u) * (1.0f / 16777216.0f);
}

} // namespace detail

// ---- §2.2 函数集（签名级，详设表逐项对应）--------------------------------------

// 种子构造：state = s 直接初始化（种子语义 v1-frozen，文件头注释块）。
inline Rand Seed(std::uint64_t s) noexcept {
  return Rand{s};
}

// [lo,hi) 均匀整数；lo==hi 恒返回 lo（详设 §8 边界锚点）。
// 范围映射 = RawU32 % (hi-lo)，模偏差 < 2^-24 相对量级（随算法冻结，文档化）。
// 前置条件 lo <= hi（DEBUG 断言，详设 §5；RELEASE 违约未定义）。
inline std::uint32_t NextU32(Rand& r, std::uint32_t lo, std::uint32_t hi) noexcept {
  assert(lo <= hi);
  if (hi == lo) {
    return lo;
  }
  return lo + detail::RawU32(r) % (hi - lo);
}

// [lo,hi) 均匀浮点：lo + (hi-lo) * MapUnitInterval，中间值全程 f32（冻结）。
// lo==hi 恒返回 lo；零除/inf 外泄自防护：断言端点有限（详设 §5）。
// 前置条件 isFinite(lo) && isFinite(hi) && lo <= hi（DEBUG 断言）。
inline float NextF32(Rand& r, float lo, float hi) noexcept {
  assert(std::isfinite(lo) && std::isfinite(hi) && lo <= hi);
  return lo + (hi - lo) * detail::MapUnitInterval(r);
}

// 布尔：原始流的最低位抽取（位抽取语义 v1-frozen，详设 §2.2）。
inline bool NextBool(Rand& r) noexcept {
  return (detail::RawU32(r) & 1u) != 0u;
}

// 球面均匀单位向量：Marsaglia 立方体拒绝法（冻结面，文件头注释块）。
// 期望 O(1)（拒绝率 ≈ 0.52，每次尝试消耗 3 次 NextF32(-1,1) = 3 步 RawU32，
// 消耗序列跨平台一致）；len2 ∈ [EPS², 1) 为接受域——近零/超单位样本被拒绝，
// 即详设 §5"退化（近零）自防护"的实现路径，无 inf/NaN 外泄。
inline Vec3 NextUnitVec3(Rand& r) noexcept {
  for (;;) {
    const float x = NextF32(r, -1.0f, 1.0f);
    const float y = NextF32(r, -1.0f, 1.0f);
    const float z = NextF32(r, -1.0f, 1.0f);
    const float len2 = x * x + y * y + z * z;
    if (len2 >= EPS * EPS && len2 < 1.0f) {
      const float invLen = 1.0f / std::sqrt(len2); // IEEE 754 sqrt：逐位可复现
      return Vec3{x * invLen, y * invLen, z * invLen};
    }
  }
}

// AABB 内均匀点：逐分量 NextF32 合成（消费 geometry AABB 值类型，按值）。
// 前置条件 min ≤ max 不变量（DEBUG 断言，对齐 geometry 口径，详设 §5）；
// 退化盒（min==max 逐分量）恒返回该角点（NextF32 lo==hi 锚点）。
inline Vec3 NextInside(Rand& r, AABB box) noexcept {
  assert(box.min.x <= box.max.x && box.min.y <= box.max.y && box.min.z <= box.max.z);
  return Vec3{NextF32(r, box.min.x, box.max.x),
              NextF32(r, box.min.y, box.max.y),
              NextF32(r, box.min.z, box.max.z)};
}

} // namespace engine::math
