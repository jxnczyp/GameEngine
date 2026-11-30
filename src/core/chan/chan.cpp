// =============================================================================
// Core/chan 叶子：L1-4 有界并发队列 —— internal 辅助实现（非对外契约）
// 模板主体（MPSCQueue<T>/SPSCQueue<T>/detail::BoundedRing<T>）头内联于
// include/core/chan.hpp（memory.hpp PoolAllocator<T> 先例）；本 TU 仅承载：
//   1. ChanBindOrAssert         —— 单线程绑定端线程身份 DEBUG 断言（详设 §2）
//   2. ChanCheckDestroyResidual —— 非空销毁 DEBUG 断言 / RELEASE Warn（详设 §5）
// 规则锚点：THR-R01/THR-R06（零线程创建）/ MEM-R01（allocator 绑定）/ DEP-R03
//           （等待原语仅 condition_variable 族，禁 futex 直用）。
// =============================================================================

#include "core/chan.hpp"

namespace engine::core::detail {

void ChanBindOrAssert(std::atomic<std::thread::id>& bound, const char* api) noexcept {
#ifndef NDEBUG
  const std::thread::id cur = std::this_thread::get_id();
  std::thread::id expected{};
  if (!bound.compare_exchange_strong(expected, cur, std::memory_order_relaxed)) {
    if (expected != cur) { // 已绑定且异线程 = 消费端/SPSC 端线程违规（详设 §5）
      AssertFail(LogLevel::Error, "chan", "thread-binding", __FILE__, __LINE__,
                 "{} 单线程绑定违规：该端已被其他线程调用（详设 §2 线程约束）",
                 api);
    }
  }
#else
  (void)bound;
  (void)api;
#endif
}

void ChanCheckDestroyResidual(const char* type_name, u64 residual) noexcept {
  if (residual == 0) {
    return;
  }
#ifndef NDEBUG
  AssertFail(LogLevel::Error, "chan", "empty-destroy", __FILE__, __LINE__,
             "{} 非空销毁（残留 {} 项，防静默丢数据，详设 §4/§5）", type_name,
             residual);
#else
  Log(LogLevel::Warn, "core.chan",
      "{} 非空销毁，残留 {} 项丢弃（RELEASE 关停终止路径残留交 OS 回收——"
      "jobs §4.4 v1.2 口径，详设 §5）",
      type_name, residual);
#endif
}

} // namespace engine::core::detail
