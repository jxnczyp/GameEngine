// =============================================================================
// Math 叶子：numeric —— MathInvalidOpCounter 私有计数设施（模块内私有头）
// 详设路径：docs/math/numeric_detailed_design.md（v1.0，冻结落卷批次 2026-11-29）
// 契约锚点：父详设 docs/math_module_detailed_design.md §5（异常计数器行）；
//           split_L1.md §1 第 5 条 / §2 L1-3 / §5 统一禁令；仲裁归档 M-ARB-5（方案 A）
// 边界：模块内私有头（math_detail/ 目录，不进公共 API 面）——消费方（打点/面板层）
//       只经 numeric.hpp 的 MathInvalidOpQuery 公共门面消费，禁止直接 include 本头；
//       模块内消费方仅限 vec（Normalize 零向量）/mat（奇异求逆）叶子的 DEBUG 失败路径。
// 依赖：零模块内依赖（DAG 最底层）；仅标准库 <atomic>/<cstdint>；零 Core 依赖（M-ARB-5 硬约束）
// 线程：写入 = thread_local POD 计数（O(1)），查询 = atomic 聚合（详设 §2.3/§3）；
//       DEBUG 构建生效，RELEASE 零开销（详设 §6 计数设施开销行）。
// =============================================================================

#pragma once

#include <atomic>
#include <cstdint>

#ifndef NDEBUG
#define MATH_DETAIL_COUNTING_ENABLED 1
#endif

namespace engine::math {
namespace detail {

// 私有设施面（numeric 详设 §2.3）：无效操作类别。
enum class InvalidOpKind : std::uint32_t {
  NormalizeZero = 0,   // 零/近零向量归一化（vec 叶 DEBUG 失败路径）
  SingularInverse = 1, // 矩阵奇异求逆（mat 叶 DEBUG 失败路径）
};

// thread_local POD 计数块（详设 §3：全局可变状态唯一例外，M-ARB-5 决议范围）。
struct MathInvalidOpThreadBlock {
  std::uint64_t counts[2]; // 按 InvalidOpKind 索引；u64 溢出 wrap（详设 §5，诊断语义）
};

// 查询期聚合载体：atomic 聚合器（详设 §2.3"查询时 atomic 聚合"）。
// header-only + 零堆分配约束下的落法：Inc 同时推进 thread_local POD 块与
// relaxed atomic 聚合器；Query 直读聚合器完成跨线程聚合（仅诊断用途）。
struct MathInvalidOpAggregate {
  std::atomic<std::uint64_t> normalizeZero;
  std::atomic<std::uint64_t> singularInverse;
};

inline thread_local MathInvalidOpThreadBlock g_invalid_op_thread{}; // 零初始化
inline MathInvalidOpAggregate g_invalid_op_aggregate{};

// 私有设施：thread_local POD 计数 +1；DEBUG 构建生效（numeric 详设 §2.3）。
inline void MathInvalidOpInc(InvalidOpKind kind) noexcept {
#ifdef MATH_DETAIL_COUNTING_ENABLED
  const std::uint32_t k = static_cast<std::uint32_t>(kind);
  g_invalid_op_thread.counts[k] += 1u; // wrap 回绕：诊断语义，不构成正确性风险（详设 §5）
  if (k == 0u) {
    g_invalid_op_aggregate.normalizeZero.fetch_add(1u, std::memory_order_relaxed);
  } else {
    g_invalid_op_aggregate.singularInverse.fetch_add(1u, std::memory_order_relaxed);
  }
#else
  (void)kind; // RELEASE：零开销（分支在编译期消除）
#endif
}

// 查询门面的内部聚合实现（numeric 详设 §2.3：不单独对外暴露，保持单一公共查询入口）。
inline std::uint64_t MathInvalidOpQueryAggregated(InvalidOpKind kind) noexcept {
#ifdef MATH_DETAIL_COUNTING_ENABLED
  if (kind == InvalidOpKind::NormalizeZero) {
    return g_invalid_op_aggregate.normalizeZero.load(std::memory_order_relaxed);
  }
  return g_invalid_op_aggregate.singularInverse.load(std::memory_order_relaxed);
#else
  (void)kind;
  return 0u;
#endif
}

} // namespace detail
} // namespace engine::math
