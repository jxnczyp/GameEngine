// =============================================================================
// Core/chan 叶子：L1-4 有界并发队列（MPSCQueue/SPSCQueue）
// 详设路径：docs/core/chan_detailed_design.md（v1.1，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2 对外 API 契约 / §3 所有权·内存序·指针约束 / §4 时序 /
//           §5 失败表；rules/engine_rules.yaml（THR-R01 线程标注 / THR-R03
//           禁无界·容量上界构造期必填 / MEM-R01 allocator 绑定 / MEM-R05
//           稳态零分配 / DEP-R03 禁平台等待原语直用）
// 上游依赖：memory 叶（MemAlloc/MemFree，include "core/memory.hpp"——已落地）、
//           base_types 叶（整型别名/Log/KASSERT/AssertFail，include
//           "core/base_types.hpp"）；除此之外仅 C++ 标准库（atomic / mutex /
//           condition_variable——CHN-2 已放行口径：等待原语经 condition_variable
//           族封装，futex 直用永久排除）。
// 冻结面：MPSCQueue/SPSCQueue 语义 v1-frozen（父 §2.12 容器语义组）；成员函数
//         v1-evolving（只增）；内部内存序/布局 internal（详设 §2 ABI 档位）。
// v1-evolving 注记：RequestShutdown 为 §3 关停标志位/§5 关停唤醒通道（§8 关停
//         唤醒用例）的成员载体，按 §2 ABI 档位「成员函数 v1-evolving（只增）」
//         放行，由 runtime/Core::Shutdown 编排调用；不改动任何冻结语义。
// 模板注记：MPSCQueue<T>/SPSCQueue<T> 为类模板，实现头内联（memory.hpp
//         PoolAllocator<T> 先例）；internal 辅助落于 src/core/chan/chan.cpp。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "core/memory.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <span>
#include <thread>
#include <utility>

namespace engine::core {

// ---- §2 OverflowPolicy（v1-frozen；CHN-3 已放行：构造期必填显式策略）----------
// 与 containers 叶 CTR-3 命名口径同构对齐（§9）：默认拒绝为默认语义、阻塞为
// 显式命名变体。
enum class OverflowPolicy : u8 {
  TryPush,      // 满载拒绝（默认语义）
  BlockingPush, // 满载阻塞节流（显式变体）
};

namespace detail {

// ---- internal：环形缓冲记账 Tag（详设未约定 Tag 值，实现取 Temp；非接口面）----
inline constexpr MemTag kChanBufferTag = MemTag::Temp;

// ---- internal：BlockingPush 自旋退避轮数（CHN-2 方案 C 并入 B 的混合参数）----
inline constexpr u32 kBlockingSpinIters = 64;

// [内部] 单线程绑定端线程身份 DEBUG 断言（详设 §2 线程约束）。首次调用绑定
// 当前线程；此后异线程调用 = 断言失败。定义于 src/core/chan/chan.cpp。
void ChanBindOrAssert(std::atomic<std::thread::id>& bound, const char* api) noexcept;

// [内部] 非空销毁处理（详设 §4/§5）：DEBUG 断言（防静默丢数据）；RELEASE 记
// Warn 后丢弃（OS 回收——jobs §4.4 v1.2 口径）。定义于 src/core/chan/chan.cpp。
void ChanCheckDestroyResidual(const char* type_name, u64 residual) noexcept;

// ---- internal：有界环形数组（CHN-1 待权衡，实现取 A 口径：有界环形数组）------
// 容量硬上界天然（THR-R03）；构造期一次性分配、运行时零分配（MEM-R05，§4）。
// 游标单调自由递增，槽位下标经 (游标 & (capacity-1)) 掩码回绕（2 的幂约束，§3）。
// 内存序（internal 但冻结为契约注释，§3）：入队 release / 出队 acquire。
// Vyukov 序列号布局：MPSC（多生产者 CAS 尾游标）与 SPSC（无竞争退化用法）共用。
template <typename T>
class BoundedRing {
public:
  struct Slot {
    std::atomic<u64> seq;                                 // Vyukov 序列号
    alignas(alignof(T)) unsigned char storage[sizeof(T)]; // T 值域（internal）
  };
  // storage 成员偏移（与编译器布局一致：seq 之后按 alignof(T) 对齐）。
  static constexpr u64 kSlotValueOffset =
      (sizeof(std::atomic<u64>) + alignof(T) - 1) / alignof(T) * alignof(T);
  static_assert(offsetof(Slot, storage) == kSlotValueOffset,
                "chan: Slot.storage 偏移与布局常量不一致");

  BoundedRing() noexcept = default;
  BoundedRing(const BoundedRing&) = delete;
  BoundedRing& operator=(const BoundedRing&) = delete;
  ~BoundedRing() {
    if (raw_ != nullptr) {
      MemFree(raw_); // 缓冲整体归还 allocator（MEM-R01 绑定，§3）
      raw_ = nullptr;
    }
  }

  // 构造期一次性分配（§4/MEM-R05）；失败返回 false（§5 构造失败路径，
  // 禁无界降级——THR-R03 红线）。
  bool Init(u32 capacity, MemTag tag) {
    // MemAlloc 契约（memory.cpp:46 kMinAlign=16，对齐参数须为 2 的幂且 16..65536）：
    // alignof(Slot) 对 u64 值域为 8，会触发 DEBUG 对齐断言（CC-DEF-1，test_chan
    // 实测）；提升到 16 属安全过度对齐（缓冲整体对齐 ≥ Slot 自然对齐）。
    // 与 containers.hpp ContainerAlign 同构口径（叶内锚定，不改 memory 冻结契约）。
    constexpr u64 kBufAlign = alignof(Slot) < 16 ? 16 : alignof(Slot);
    void* raw =
        MemAlloc(static_cast<u64>(capacity) * sizeof(Slot), kBufAlign, tag);
    if (raw == nullptr) {
      return false;
    }
    raw_ = raw;
    capacity_ = capacity;
    mask_ = capacity - 1;
    Slot* slots = static_cast<Slot*>(raw);
    for (u32 i = 0; i < capacity; ++i) { // seq 初始化：独占期，发布前无共享
      std::construct_at(&slots[i])->seq.store(i, std::memory_order_relaxed);
    }
    return true;
  }

  [[nodiscard]] bool IsValid() const noexcept { return raw_ != nullptr; }

  // 残留计数（仅静默期有效——DEBUG 非空销毁断言用，§4/§5）。
  [[nodiscard]] u64 ResidualCount() const noexcept {
    return tail_.load(std::memory_order_relaxed) -
           head_.load(std::memory_order_relaxed);
  }

  // [生产者端] 入队：CAS 竞争尾游标 → 写节点 → release 发布（§4 生产路径）。
  // 满载返回 false（失败路径零副作用——不移动 value，BlockingPush 重试安全）。
  bool TryPushSlot(T&& value) {
    u64 pos = tail_.load(std::memory_order_relaxed);
    for (;;) {
      Slot& s = Slots()[pos & mask_];
      const u64 sq = s.seq.load(std::memory_order_acquire);
      const std::int64_t dif =
          static_cast<std::int64_t>(sq) - static_cast<std::int64_t>(pos);
      if (dif == 0) {
        // 显式占用守卫（CC-DEF-3）：capacity==1 时 push 发布值（pos+1）与 pop
        // 释放值（pos+capacity）混叠，dif==0 永真 → 越界覆盖 + Pop 死旋；
        // tail-head ≥ capacity 即满载，对 cap≥2 与 dif<0 判定同点无行为变化。
        if (tail_.load(std::memory_order_relaxed) -
                head_.load(std::memory_order_acquire) >=
            capacity_) {
          return false; // 满载（显式占用口径）
        }
        if (tail_.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed,
                                        std::memory_order_relaxed)) {
          std::construct_at(CellOf(s), std::move(value)); // CAS 成功者写节点
          s.seq.store(pos + 1, std::memory_order_release); // 入队 release（§3）
          return true;
        }
      } else if (dif < 0) {
        return false; // 满载（槽位仍承载未消费数据）
      } else {
        pos = tail_.load(std::memory_order_relaxed); // 尾游标已被其他生产者推进
      }
    }
  }

  // [消费者端] 出队：acquire 读游标 → 消费回调（所有权移交）→ release 新游标
  // （§4 消费路径）。空返回 false（不调用 consume）。仅单消费者调用（MPSC
  // 消费端 / SPSC 消费端）。
  template <typename Consume>
  bool PopInto(Consume&& consume) {
    u64 pos = head_.load(std::memory_order_relaxed);
    for (;;) {
      Slot& s = Slots()[pos & mask_];
      const u64 sq = s.seq.load(std::memory_order_acquire); // 出队 acquire（§3）
      const std::int64_t dif = static_cast<std::int64_t>(sq) -
                               static_cast<std::int64_t>(pos + 1);
      if (dif == 0) {
        if (head_.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed,
                                        std::memory_order_relaxed)) {
          consume(std::move(*CellOf(s))); // 所有权移交消费方（§3）
          std::destroy_at(CellOf(s));     // 出队后值域立即失效（§3 禁持引用）
          s.seq.store(pos + capacity_, std::memory_order_release);
          return true;
        }
      } else if (dif < 0) {
        return false; // 空
      } else {
        pos = head_.load(std::memory_order_relaxed);
      }
    }
  }

private:
  [[nodiscard]] Slot* Slots() const noexcept { return static_cast<Slot*>(raw_); }
  [[nodiscard]] static T* CellOf(Slot& s) noexcept {
    return std::launder(reinterpret_cast<T*>(s.storage));
  }

  alignas(64) std::atomic<u64> tail_{0}; // 生产游标（独立 cache line，§3 false sharing 防护）
  alignas(64) std::atomic<u64> head_{0}; // 消费游标（独立 cache line，同上）
  void* raw_ = nullptr;
  u32 capacity_ = 0;
  u32 mask_ = 0;
};

} // namespace detail

// ---- §2/§3 MPSCQueue<T>（多生产者单消费者；语义 v1-frozen）--------------------
// 线程约束（§2）：生产端 [生产者任意线程]；消费端 [唯一消费者线程]（DEBUG 断言
// 线程身份）。T 为值类型移动语义（§3，不持裸指针契约——消费方负责载荷生命周期）。
// Pop 返回值所有权移交消费方；禁止持有指向队内元素的引用（出队后立即失效，§3）。
template <typename T>
class MPSCQueue {
public:
  // 构造期必填上界 + 满载策略（THR-R03 禁无界；CHN-3 已放行：无默认值，调用方
  // 显式传入）。容量须为 2 的幂（§3 游标回绕约束）。分配失败 = 构造失败（DEBUG
  // 断言 + 实例失效 fail-closed，禁"失败转无界"，§5）。
  MPSCQueue(u32 capacity, OverflowPolicy overflow) : policy_(overflow) {
    const bool pow2 = capacity != 0 && (capacity & (capacity - 1)) == 0;
    KASSERT(pow2, "MPSCQueue 容量须为 2 的幂且非 0（游标回绕约束，详设 §3/§8）");
    if (!pow2) {
      invalid_ = true; // Off 档防御：fail-closed，禁无界降级（THR-R03）
      return;
    }
    invalid_ = !ring_.Init(capacity, detail::kChanBufferTag);
#ifndef NDEBUG
    if (invalid_) {
      detail::AssertFail(LogLevel::Error, "chan", "capacity-alloc", __FILE__,
                         __LINE__,
                         "MPSCQueue 构造期容量分配失败（capacity={}）：构造失败，"
                         "禁无界降级（详设 §5/THR-R03）",
                         capacity);
    }
#endif
  }
  MPSCQueue(const MPSCQueue&) = delete;
  MPSCQueue& operator=(const MPSCQueue&) = delete;
  ~MPSCQueue() { detail::ChanCheckDestroyResidual("MPSCQueue", ring_.ResidualCount()); }

  // [生产者任意线程] O(1) 摊还；满载返回 false（默认拒绝语义，§2/§5）。
  [[nodiscard]] bool TryPush(T value) {
    if (invalid_) {
      return false;
    }
    return ring_.TryPushSlot(std::move(value));
  }

  // [生产者任意线程] O(1) 摊还；满载阻塞节流（§4/§5：有界自旋退避 +
  // condition_variable 混合等待，CHN-2 放行口径；阻塞仅当构造期策略 =
  // BlockingPush，拒绝策略下满载即拒绝——§4「满载走构造期策略」）。
  // 返回 false = 被关停信号唤醒未入队（§2 错误码注记/§5 防关停死锁）。
  [[nodiscard]] bool BlockingPush(T value) {
    if (invalid_ || shutdown_.load(std::memory_order_acquire)) {
      return false; // 关停态（§5）
    }
    if (ring_.TryPushSlot(std::move(value))) {
      return true;
    }
    if (policy_ != OverflowPolicy::BlockingPush) {
      return false; // 构造期拒绝策略：满载即拒绝（§4/CTR-3 同构口径）
    }
    for (u32 i = 0; i < detail::kBlockingSpinIters; ++i) { // 有界自旋退避
      if (shutdown_.load(std::memory_order_acquire)) {
        return false;
      }
      if (ring_.TryPushSlot(std::move(value))) {
        return true;
      }
      std::this_thread::yield();
    }
    blocking_waiters_.fetch_add(1, std::memory_order_acq_rel);
    bool pushed = false;
    {
      std::unique_lock<std::mutex> lock(cv_mutex_);
      // 等待谓词在锁内尝试入队：TryPushSlot 仅成功路径移动 value（失败零副作用）。
      space_cv_.wait(lock, [&] {
        pushed = ring_.TryPushSlot(std::move(value));
        return pushed || shutdown_.load(std::memory_order_acquire);
      });
    }
    blocking_waiters_.fetch_sub(1, std::memory_order_acq_rel);
    return pushed;
  }

  // [唯一消费者线程] O(1) 摊还；空返回 Empty 哨兵（值语义，非指针，§3）。
  // 有值 = 元素所有权移交消费方（std::optional<T> 为「T | Empty」的值语义映射）。
  [[nodiscard]] std::optional<T> Pop() {
    if (invalid_) {
      return std::nullopt;
    }
    detail::ChanBindOrAssert(consumer_thread_, "MPSCQueue::Pop");
    std::optional<T> out;
    if (ring_.PopInto([&out](T&& v) { out.emplace(std::move(v)); })) {
      NotifySpaceIfWaiting(); // release 新游标后唤醒 BlockingPush 等待者（§4）
    }
    return out;
  }

  // [唯一消费者线程] O(1)；返回 false = 空（out 不被改动）。
  [[nodiscard]] bool TryPop(T& out) {
    if (invalid_) {
      return false;
    }
    detail::ChanBindOrAssert(consumer_thread_, "MPSCQueue::TryPop");
    bool ok = false;
    ring_.PopInto([&](T&& v) { out = std::move(v); ok = true; });
    if (ok) {
      NotifySpaceIfWaiting();
    }
    return ok;
  }

  // [唯一消费者线程] 批量出队，减少原子往返（§2）；返回实际出队数。批量上限由
  // span 容量决定（CHN-4 待权衡项按 B 口径实现，与签名语义一致）。
  u32 PopBatch(std::span<T> out) {
    if (invalid_ || out.empty()) {
      return 0;
    }
    detail::ChanBindOrAssert(consumer_thread_, "MPSCQueue::PopBatch");
    u32 count = 0;
    for (T& cell : out) {
      bool ok = false;
      ring_.PopInto([&](T&& v) { cell = std::move(v); ok = true; });
      if (!ok) {
        break;
      }
      ++count;
    }
    if (count != 0) {
      NotifySpaceIfWaiting();
    }
    return count;
  }

  // [Any（Core::Shutdown 编排调用，runtime 上游）] 广播关停信号：置关停标志并
  // 唤醒全部 BlockingPush 等待者（§3 关停唤醒通道/§5 防关停死锁）。v1-evolving
  // 只增成员（§2 ABI 档位）。调用后 BlockingPush 返回关停态；TryPush/Pop 语义
  // 不变（残留由消费端正常腾空）。
  void RequestShutdown() {
    shutdown_.store(true, std::memory_order_release);
    std::lock_guard<std::mutex> lock(cv_mutex_);
    space_cv_.notify_all();
  }

private:
  // 消费路径 notify：仅存在 BlockingPush 等待者时才取锁（热点零锁开销，§6）。
  void NotifySpaceIfWaiting() {
    if (blocking_waiters_.load(std::memory_order_acquire) != 0) {
      std::lock_guard<std::mutex> lock(cv_mutex_);
      space_cv_.notify_all();
    }
  }

  detail::BoundedRing<T> ring_;
  OverflowPolicy policy_;
  std::atomic<bool> shutdown_{false};    // 关停标志位（§3，随实例生命周期）
  std::atomic<u32> blocking_waiters_{0}; // cv 等待者计数（免锁通知判定，internal）
  std::mutex cv_mutex_;
  std::condition_variable space_cv_;
  std::atomic<std::thread::id> consumer_thread_{}; // DEBUG 单线程绑定（§2）
  bool invalid_ = false;
};

// ---- §2/§3 SPSCQueue<T>（单生产者单消费者；语义 v1-frozen）--------------------
// 线程约束（§2）：两端单线程绑定（DEBUG 断言线程身份）。无阻塞入口——满载拒绝
// 为唯一满载语义（默认语义，CHN-3/CTR-3 同构口径）。
template <typename T>
class SPSCQueue {
public:
  // 构造期必填上界（CHN-3 同构口径：无默认值）；容量须为 2 的幂（§3）。
  explicit SPSCQueue(u32 capacity) {
    const bool pow2 = capacity != 0 && (capacity & (capacity - 1)) == 0;
    KASSERT(pow2, "SPSCQueue 容量须为 2 的幂且非 0（游标回绕约束，详设 §3/§8）");
    if (!pow2) {
      invalid_ = true; // Off 档防御：fail-closed，禁无界降级（THR-R03）
      return;
    }
    invalid_ = !ring_.Init(capacity, detail::kChanBufferTag);
#ifndef NDEBUG
    if (invalid_) {
      detail::AssertFail(LogLevel::Error, "chan", "capacity-alloc", __FILE__,
                         __LINE__,
                         "SPSCQueue 构造期容量分配失败（capacity={}）：构造失败，"
                         "禁无界降级（详设 §5/THR-R03）",
                         capacity);
    }
#endif
  }
  SPSCQueue(const SPSCQueue&) = delete;
  SPSCQueue& operator=(const SPSCQueue&) = delete;
  ~SPSCQueue() { detail::ChanCheckDestroyResidual("SPSCQueue", ring_.ResidualCount()); }

  // [生产者线程] O(1)；满载拒绝（默认语义，§2）。
  [[nodiscard]] bool TryPush(T value) {
    if (invalid_) {
      return false;
    }
    detail::ChanBindOrAssert(producer_thread_, "SPSCQueue::TryPush");
    return ring_.TryPushSlot(std::move(value));
  }

  // [消费者线程] O(1)；返回 false = 空（out 不被改动）。
  [[nodiscard]] bool TryPop(T& out) {
    if (invalid_) {
      return false;
    }
    detail::ChanBindOrAssert(consumer_thread_, "SPSCQueue::TryPop");
    bool ok = false;
    ring_.PopInto([&](T&& v) { out = std::move(v); ok = true; });
    return ok;
  }

private:
  detail::BoundedRing<T> ring_;
  std::atomic<std::thread::id> producer_thread_{}; // DEBUG 单线程绑定（§2）
  std::atomic<std::thread::id> consumer_thread_{}; // DEBUG 单线程绑定（§2）
  bool invalid_ = false;
};

} // namespace engine::core
