// =============================================================================
// Core/chan 叶子单元测试：MPSCQueue/SPSCQueue 有界并发队列
// （详设 docs/core/chan_detailed_design.md v1.1 §8 单元测试清单，叶 core/chan）
// 契约锚点：详设 §2 对外 API 契约 / §3 所有权·内存序·Empty 哨兵 / §4 时序 /
//           §5 失败表 / §6 压测指标（8 生产者 × 10^6 零丢失，父 §8 MPSC 行）；
//           rules/engine_rules.yaml（THR-R03 禁无界·容量 2 的幂 / CHN-2
//           condition_variable 等待原语 / CHN-3 构造期必填显式策略）
// 被测头（只读，本文件禁止改动）：include/core/chan.hpp；
// 实现：src/core/chan/chan.cpp（仅 internal 辅助，模板主体头内联）。
//
// 编译预期（orchestrator 口径：g++ -std=c++20，include 根 -Iinclude，Catch2
// amalgamated 于 tests/third_party/）：
//   g++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/core/test_chan.cpp \
//     -o test_chan
//   ./test_chan
//
// DEBUG 断言触发类用例（KASSERT/AssertFail 会 std::abort()，不能用 Catch2
// 移除机制表达）：集中在本文件末尾 #if defined(CHAN_TEST_ASSERT_TRAP) 独立
// 编译段（与 core 簇 BASE_TYPES_TEST_ASSERT_TRAP / math 簇
// MATH_TEST_ASSERT_TRAP 同口径）。验证方式：单独 TU + 该宏、不定义 NDEBUG
// 编译，逐 case 以名称过滤器单独运行（abort 终止进程）：
//   g++ -std=c++20 -Iinclude -Itests/third_party -DCHAN_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/core/test_chan.cpp \
//     -o test_chan_asserts
//   ./test_chan_asserts "trap: <case 名>"
//
// 多线程用例确定性口径：全部线程循环带 steady_clock 截止时间（超时置失败标志
// 后退出）+ 限定迭代次数，不写无限阻塞用例；关停唤醒用例一律经
// MPSCQueue::RequestShutdown()（详设 §3 关停唤醒通道/§5 防关停死锁）。
//
// 覆盖缺口登记（实现/契约侧无注入点，本文件无法覆盖，逐条回传 module-implementer）：
//   GAP-1  构造期容量分配失败路径「不降级无界断言」（详设 §5/§8 异常行）：
//          MemAlloc（memory 叶）无故障注入点，公共接口下无法触发分配失败；
//          实现 fail-closed 形态（hpp:202-211：invalid_=true + DEBUG AssertFail，
//          TryPush/Pop 静默 false/nullopt）仅能代码审读覆盖。同族：容量非 2 的
//          幂 / 容量 0 在 Off 档（KESTREL_ASSERT_LEVEL=0）下的 invalid_ 防御
//          路径同样无运行时可达入口——本文件 trap 段覆盖 DEBUG 断言侧。
//   GAP-2  非空销毁 RELEASE Warn 后丢弃路径（详设 §5，jobs §4.4 v1.2 口径）：
//          RELEASE 行为，DEBUG 测试构建走 AssertFail（trap 段已覆盖 DEBUG 侧）；
//          RELEASE 侧日志取证需 NDEBUG 构建矩阵，超出本文件单构建口径。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <utility>
#include <vector>

#include "core/chan.hpp"

using namespace engine::core;

namespace {

// ---- 测试辅助：带截止时间的有界自旋等待（确定性收敛，禁无限阻塞）------------

template <typename Pred>
bool WaitFor(Pred&& pred, std::chrono::milliseconds timeout) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (!pred()) {
    if (std::chrono::steady_clock::now() >= deadline) {
      return false;
    }
    std::this_thread::yield();
  }
  return true;
}

// ---- 测试辅助：MPSC 多生产者压测骨架（零丢失 + 生产者内 FIFO 保序联合验证）--
// 第 p 个生产者推送 base=p*per_producer 起的连续递增序列；消费者按 v/per 归属
// 生产者并校验每生产者严格 FIFO（MPSC 游标竞争下单生产者保序，详设 §8 顺序行）。
// 生产者满载 TryPush(false) 后重推（详设 §8「生产者重试无丢失」），全部循环带
// 截止时间，超时置失败标志后退出——任何路径确定性终止。

struct MpscStressResult {
  u64 consumed = 0;
  bool order_ok = true;
  bool producer_timeout = false;
  bool consumer_timeout = false;
  u64 retries = 0;
  std::vector<u64> per_producer_counts;
};

MpscStressResult RunMpscStress(MPSCQueue<u64>& q, u32 producers,
                               u64 per_producer,
                               std::chrono::milliseconds producer_budget,
                               std::chrono::milliseconds consumer_budget) {
  MpscStressResult r;
  r.per_producer_counts.assign(producers, 0);

  std::atomic<u32> done{0};
  std::atomic<u64> retries{0};
  std::atomic<bool> ptimeout{false};
  const auto pdl = std::chrono::steady_clock::now() + producer_budget;

  std::vector<std::thread> ts;
  ts.reserve(producers);
  for (u32 p = 0; p < producers; ++p) {
    ts.emplace_back([&q, &done, &retries, &ptimeout, pdl,
                     base = static_cast<u64>(p) * per_producer, per_producer] {
      for (u64 i = 0; i < per_producer; ++i) {
        const u64 v = base + i;
        while (!q.TryPush(v)) { // 满载重试（false 后重推）
          retries.fetch_add(1, std::memory_order_relaxed);
          if (std::chrono::steady_clock::now() >= pdl) {
            ptimeout.store(true, std::memory_order_relaxed);
            break;
          }
          std::this_thread::yield();
        }
        if (ptimeout.load(std::memory_order_relaxed)) {
          break;
        }
      }
      done.fetch_add(1, std::memory_order_release);
    });
  }

  std::vector<u64> last(producers, ~u64{0});
  const u64 total = static_cast<u64>(producers) * per_producer;
  const auto cdl = std::chrono::steady_clock::now() + consumer_budget;
  bool quit = false;
  while (!quit && r.consumed < total) {
    u64 v = 0;
    if (q.TryPop(v)) { // 本用例唯一消费者（主线程，绑定合规）
      const u64 p = v / per_producer;
      const u64 seq = v % per_producer;
      if (p >= producers || seq != last[p] + 1) {
        r.order_ok = false;
      }
      if (p < producers) {
        last[p] = seq;
        ++r.per_producer_counts[p];
      }
      ++r.consumed;
      continue;
    }
    // 生产者全部收尾后 TryPop 失败 ⇒ 队列确空：零丢失判定收口
    if (done.load(std::memory_order_acquire) == producers) {
      break;
    }
    if (std::chrono::steady_clock::now() >= cdl) {
      r.consumer_timeout = true;
      quit = true;
    }
    std::this_thread::yield();
  }
  for (auto& t : ts) {
    t.join();
  }
  r.producer_timeout = ptimeout.load(std::memory_order_relaxed);
  r.retries = retries.load(std::memory_order_relaxed);
  return r;
}

} // namespace

// =============================================================================
// 正常场景（详设 §8「正常」行）
// =============================================================================

TEST_CASE("chan: MPSC 单生产者 TryPush/Pop/TryPop 往返（详设 §8 正常）") {
  MPSCQueue<u64> q(8, OverflowPolicy::TryPush);
  for (u64 i = 0; i < 5; ++i) {
    CHECK(q.TryPush(i * i));
  }
  for (u64 i = 0; i < 5; ++i) {
    CHECK(q.Pop() == i * i); // FIFO 往返
  }
  CHECK_FALSE(q.Pop().has_value());
}

TEST_CASE("chan: SPSC 单线程往返 + 满载拒绝腾空恢复（详设 §8 正常）") {
  SPSCQueue<u64> q(4);
  for (u64 i = 0; i < 4; ++i) {
    CHECK(q.TryPush(i));
  }
  CHECK_FALSE(q.TryPush(4)); // 恰满即拒
  u64 v = 0;
  CHECK(q.TryPop(v));
  CHECK(v == 0);
  CHECK(q.TryPop(v));
  CHECK(v == 1);
  CHECK(q.TryPush(10)); // 腾空后恢复
  CHECK(q.TryPush(11));
  CHECK_FALSE(q.TryPush(12)); // 再次恰满
  CHECK(q.TryPop(v));
  CHECK(v == 2);
  CHECK(q.TryPop(v));
  CHECK(v == 3);
  CHECK(q.TryPop(v));
  CHECK(v == 10);
  CHECK(q.TryPop(v));
  CHECK(v == 11);
  CHECK_FALSE(q.TryPop(v)); // 空
}

TEST_CASE("chan: MPSC 满载 TryPush 拒绝后腾空恢复（详设 §8 正常）") {
  MPSCQueue<u64> q(4, OverflowPolicy::TryPush);
  for (u64 i = 0; i < 4; ++i) {
    CHECK(q.TryPush(i));
  }
  CHECK_FALSE(q.TryPush(4)); // 满载拒绝（默认拒绝语义，§2/§5）
  CHECK(q.Pop() == 0);       // 腾一格
  CHECK(q.TryPush(4));       // 恢复可入
  CHECK(q.Pop() == 1);
  CHECK(q.Pop() == 2);
  CHECK(q.Pop() == 3);
  CHECK(q.Pop() == 4);
  CHECK_FALSE(q.Pop().has_value());
}

// =============================================================================
// 边界（详设 §8「边界」行）
// =============================================================================

TEST_CASE("chan: 容量恰满 cap-1 与 cap 行为差（详设 §8 边界）") {
  MPSCQueue<u64> q(4, OverflowPolicy::TryPush);
  CHECK(q.TryPush(0)); // cap-1 个：均成功
  CHECK(q.TryPush(1));
  CHECK(q.TryPush(2));
  CHECK(q.TryPush(3));        // 第 cap 个：仍成功（恰满）
  CHECK_FALSE(q.TryPush(4));  // 越界即拒
  CHECK(q.Pop() == 0);
  CHECK(q.TryPush(4)); // 腾一格恢复
  while (q.Pop().has_value()) {
  } // 清空后析构：DEBUG 非空销毁断言契约（详设 §4/§5），禁残留离场
}

TEST_CASE("chan: 容量 1（2^0）下界可用（详设 §8 边界：2 的幂约束含 2^0）") {
  MPSCQueue<u64> q1(1, OverflowPolicy::TryPush);
  CHECK(q1.TryPush(1));
  CHECK_FALSE(q1.TryPush(2));
  CHECK(q1.Pop() == 1);
  CHECK(q1.TryPush(3));
  CHECK(q1.Pop() == 3); // 清空后析构（§4/§5 非空销毁断言契约）

  SPSCQueue<u64> s1(1);
  CHECK(s1.TryPush(7));
  CHECK_FALSE(s1.TryPush(8));
  u64 v = 0;
  CHECK(s1.TryPop(v));
  CHECK(v == 7);
  CHECK_FALSE(s1.TryPop(v)); // 清空后析构（禁残留离场）
}

TEST_CASE("chan: Empty 哨兵值语义 + TryPop 空时 out 不被改动（详设 §3/§8 边界）") {
  MPSCQueue<u64> q(4, OverflowPolicy::TryPush);
  CHECK_FALSE(q.Pop().has_value()); // Empty 哨兵 = nullopt（值语义，非指针）
  u64 out = 987654321u;
  CHECK_FALSE(q.TryPop(out));
  CHECK(out == 987654321u); // 失败路径零副作用
}

TEST_CASE("chan: PopBatch 批量语义（详设 §8 正常；CHN-4 按 B 口径：span 容量决定上限）") {
  MPSCQueue<u64> q(16, OverflowPolicy::TryPush);
  for (u64 i = 0; i < 10; ++i) {
    REQUIRE(q.TryPush(i));
  }
  u64 buf[4] = {};
  CHECK(q.PopBatch(std::span<u64>(buf)) == 4);
  CHECK(buf[0] == 0);
  CHECK(buf[1] == 1);
  CHECK(buf[2] == 2);
  CHECK(buf[3] == 3);

  u64 one[1];
  CHECK(q.PopBatch(std::span<u64>(one).first(0)) == 0); // 空 span = 0

  u64 big[16];
  CHECK(q.PopBatch(std::span<u64>(big)) == 6); // span 大于余量：返回实际数
  for (u64 i = 0; i < 6; ++i) {
    CHECK(big[i] == 4 + i);
  }
  CHECK(q.PopBatch(std::span<u64>(big)) == 0); // 空队

  for (u64 i = 0; i < 4; ++i) {
    CHECK(q.TryPush(100 + i));
  }
  CHECK(q.PopBatch(std::span<u64>(buf)) == 4); // 恰好整批
  CHECK(buf[0] == 100);
  CHECK(buf[3] == 103);
}

// =============================================================================
// 顺序（详设 §8「顺序」行）+ 值语义
// =============================================================================

TEST_CASE("chan: 单生产者 FIFO 保序（详设 §8 顺序：同一生产者视角）") {
  // 容量取 1024 ≥ kN：CHN-3 有界契约下 1000 项须全数入队（cap=64 会越界即拒，
  // 与本用例「全量保序」命题冲突——首版缺陷，2026-11-30 修复）。
  MPSCQueue<u64> q(1024, OverflowPolicy::TryPush);
  constexpr u64 kN = 1000;
  for (u64 i = 0; i < kN; ++i) {
    CHECK(q.TryPush(i));
  }
  for (u64 i = 0; i < kN; ++i) {
    CHECK(q.Pop() == i);
  }
  CHECK_FALSE(q.Pop().has_value()); // 已空，析构零残留（§4/§5）
}

TEST_CASE("chan: 移动-only 载荷所有权移交（详设 §3 值类型移动语义/不持裸指针契约）") {
  MPSCQueue<std::unique_ptr<u64>> q(4, OverflowPolicy::TryPush);
  auto p = std::make_unique<u64>(42);
  u64* const raw = p.get();
  REQUIRE(q.TryPush(std::move(p)));
  CHECK(p == nullptr);
  std::optional<std::unique_ptr<u64>> out = q.Pop();
  REQUIRE(out.has_value());
  CHECK(out->get() == raw); // 所有权移交消费方
  CHECK(**out == 42u);
  CHECK_FALSE(q.Pop().has_value());
}

// =============================================================================
// BlockingPush 满载策略（详设 §4「满载走构造期策略」/§5 失败表；CHN-2 cv 路径）
// =============================================================================

TEST_CASE("chan: BlockingPush 空间充足即时入队（详设 §2 显式变体）") {
  MPSCQueue<u64> q(4, OverflowPolicy::BlockingPush);
  CHECK(q.BlockingPush(1));
  CHECK(q.BlockingPush(2));
  CHECK(q.Pop() == 1);
  CHECK(q.Pop() == 2); // 清空后析构（§4/§5 非空销毁断言契约）
  CHECK_FALSE(q.Pop().has_value());
}

TEST_CASE("chan: 拒绝策略下 BlockingPush 满载即时拒绝不阻塞（详设 §4/CTR-3 同构口径）") {
  MPSCQueue<u64> q(4, OverflowPolicy::TryPush);
  CHECK(q.TryPush(1));
  CHECK(q.TryPush(2));
  CHECK(q.TryPush(3));
  CHECK(q.TryPush(4)); // 填满（4/4）
  CHECK_FALSE(q.BlockingPush(5)); // 满载即时 false，无 cv 等待（构造期拒绝策略优先）
  CHECK(q.Pop() == 1);
  CHECK(q.Pop() == 2);
  CHECK(q.Pop() == 3);
  CHECK(q.Pop() == 4); // 清空后析构（§4/§5 非空销毁断言契约）
}

// =============================================================================
// 并发（详设 §8「并发」行；全部用例确定性收敛）
// =============================================================================

TEST_CASE("chan: MPSC 并发 8 生产者 × 10^6 项零丢失 + 生产者重推（详设 §8 并发/父 §8 压测指标）") {
  MPSCQueue<u64> q(1024, OverflowPolicy::TryPush);
  const auto r = RunMpscStress(q, 8, 1'000'000, std::chrono::seconds(60),
                               std::chrono::seconds(120));
  CHECK_FALSE(r.producer_timeout);
  CHECK_FALSE(r.consumer_timeout);
  CHECK(r.order_ok); // 生产者间游标竞争下每生产者 FIFO 保序
  CHECK(r.consumed == 8'000'000u); // 零丢失
  for (u32 p = 0; p < 8; ++p) {
    CHECK(r.per_producer_counts[p] == 1'000'000u);
  }
}

TEST_CASE("chan: MPSC 多生产者游标竞争正确性（详设 §8 并发；4×50k，紧容量放大竞争）") {
  MPSCQueue<u64> q(128, OverflowPolicy::TryPush);
  const auto r = RunMpscStress(q, 4, 50'000, std::chrono::seconds(30),
                               std::chrono::seconds(30));
  CHECK_FALSE(r.producer_timeout);
  CHECK_FALSE(r.consumer_timeout);
  CHECK(r.order_ok);
  CHECK(r.consumed == 200'000u);
  for (u32 p = 0; p < 4; ++p) {
    CHECK(r.per_producer_counts[p] == 50'000u);
  }
}

TEST_CASE("chan: MPSC 生产者满载 false 后重推无丢失（详设 §8 并发；cap=4 重负载）") {
  MPSCQueue<u64> q(4, OverflowPolicy::TryPush);
  const auto r = RunMpscStress(q, 2, 20'000, std::chrono::seconds(30),
                               std::chrono::seconds(30));
  CHECK_FALSE(r.producer_timeout);
  CHECK_FALSE(r.consumer_timeout);
  CHECK(r.retries > 0); // cap=4 双生产者重负载下必然出现满载重推
  CHECK(r.order_ok);
  CHECK(r.consumed == 40'000u); // 重推路径零丢失
}

TEST_CASE("chan: SPSC 乒乓交替满/空（详设 §8 并发）") {
  constexpr u32 kRounds = 200;
  constexpr u64 kCap = 8;
  SPSCQueue<u64> q(kCap);
  std::atomic<bool> full_go{false};
  std::atomic<bool> empty_go{false};
  std::atomic<bool> prod_ok{true};
  std::atomic<bool> cons_ok{true};

  std::thread producer([&] {
    for (u32 r = 0; r < kRounds; ++r) {
      for (u64 i = 0; i < kCap; ++i) {
        if (!q.TryPush(r * kCap + i)) { // 置满一轮（交替「满」相位）
          prod_ok.store(false, std::memory_order_relaxed);
          return;
        }
      }
      full_go.store(true, std::memory_order_release);
      if (!WaitFor([&] { return empty_go.load(std::memory_order_acquire); },
                   std::chrono::seconds(10))) {
        prod_ok.store(false, std::memory_order_relaxed);
        return;
      }
      empty_go.store(false, std::memory_order_relaxed);
    }
  });
  std::thread consumer([&] {
    for (u32 r = 0; r < kRounds; ++r) {
      if (!WaitFor([&] { return full_go.load(std::memory_order_acquire); },
                   std::chrono::seconds(10))) {
        cons_ok.store(false, std::memory_order_relaxed);
        return;
      }
      full_go.store(false, std::memory_order_relaxed);
      for (u64 i = 0; i < kCap; ++i) { // 清空一轮（交替「空」相位，保序校验）
        u64 v = 0;
        if (!q.TryPop(v) || v != r * kCap + i) {
          cons_ok.store(false, std::memory_order_relaxed);
          return;
        }
      }
      empty_go.store(true, std::memory_order_release);
    }
  });
  producer.join();
  consumer.join();
  CHECK(prod_ok.load());
  CHECK(cons_ok.load());
}

TEST_CASE("chan: BlockingPush 满载阻塞节流经 cv 被消费唤醒入队成功（详设 §8 并发/CHN-2 condition_variable 路径）") {
  MPSCQueue<u64> q(2, OverflowPolicy::BlockingPush);
  REQUIRE(q.TryPush(1));
  REQUIRE(q.TryPush(2)); // 恰满

  std::atomic<bool> prod_done{false};
  std::atomic<bool> push_result{true};
  std::thread producer([&] {
    const bool ok = q.BlockingPush(99); // 满载 → 自旋退避耗尽 → cv 等待
    push_result.store(ok, std::memory_order_relaxed);
    prod_done.store(true, std::memory_order_release);
  });

  std::atomic<bool> cons_done{false};
  std::atomic<bool> cons_pop_ok{false};
  std::atomic<u64> first_popped{0};
  std::vector<u64> drained;
  std::thread consumer([&] { // 唯一消费者（本线程绑定，§2）
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    u64 v = 0;
    const bool ok = q.TryPop(v); // 腾一格 → notify 唤醒 BlockingPush 等待者
    cons_pop_ok.store(ok, std::memory_order_relaxed);
    first_popped.store(ok ? v : 0, std::memory_order_relaxed);
    if (!WaitFor([&] { return prod_done.load(std::memory_order_acquire); },
                 std::chrono::seconds(5))) {
      cons_done.store(true, std::memory_order_relaxed);
      return;
    }
    for (int i = 0; i < 16; ++i) { // 收尾清空（有界）
      u64 w = 0;
      if (!q.TryPop(w)) {
        break;
      }
      drained.push_back(w);
    }
    cons_done.store(true, std::memory_order_relaxed);
  });

  CHECK(WaitFor([&] { return prod_done.load(std::memory_order_acquire); },
                std::chrono::seconds(5)));
  producer.join();
  consumer.join();
  CHECK(cons_done.load());
  CHECK(push_result.load());      // 被唤醒后成功入队
  CHECK(cons_pop_ok.load());
  CHECK(first_popped.load() == 1u);
  CHECK(drained.size() == 2);     // 残余 {2, 99}
  CHECK(drained[0] == 2);
  CHECK(drained[1] == 99);
}

TEST_CASE("chan: BlockingPush 满载经 RequestShutdown 唤醒返回关停态（详设 §8 并发防死锁/§5）") {
  MPSCQueue<u64> q(2, OverflowPolicy::BlockingPush);
  REQUIRE(q.TryPush(1));
  REQUIRE(q.TryPush(2)); // 恰满，无人消费

  std::atomic<bool> prod_done{false};
  std::atomic<bool> push_result{true}; // 期望 false（关停态）
  std::thread producer([&] {
    u64 v = 7;
    const bool ok = q.BlockingPush(v);
    push_result.store(ok, std::memory_order_relaxed);
    prod_done.store(true, std::memory_order_release);
  });

  std::this_thread::sleep_for(std::chrono::milliseconds(150)); // 越过自旋退避段进入 cv 等待
  q.RequestShutdown(); // 关停广播：置标志 + notify_all（§3 关停唤醒通道）

  CHECK(WaitFor([&] { return prod_done.load(std::memory_order_acquire); },
                std::chrono::seconds(5))); // 确定性收敛，防死锁
  producer.join();
  CHECK_FALSE(push_result.load()); // 关停唤醒、未入队
  u64 a = 0;
  u64 b = 0;
  CHECK(q.TryPop(a)); // 残留由消费端正常腾空（TryPush/Pop 语义不变）
  CHECK(a == 1);
  CHECK(q.TryPop(b));
  CHECK(b == 2);
  u64 c = 0;
  CHECK_FALSE(q.TryPop(c));
}

TEST_CASE("chan: RequestShutdown 后 BlockingPush 关停态直返、TryPush/Pop 语义不变（详设 §2 v1-evolving 注记/§5）") {
  MPSCQueue<u64> q(4, OverflowPolicy::BlockingPush);
  q.RequestShutdown();
  CHECK_FALSE(q.BlockingPush(1)); // 关停态直返（§5 防关停死锁）
  CHECK(q.TryPush(10));           // TryPush 语义不变（§2 注记）
  CHECK(q.Pop() == 10);           // Pop 语义不变
  CHECK_FALSE(q.Pop().has_value());
}

// =============================================================================
// DEBUG 断言触发段（CHAN_TEST_ASSERT_TRAP；逐 case 过滤单独运行，见文件头）
// =============================================================================
#if defined(CHAN_TEST_ASSERT_TRAP)

TEST_CASE("trap: MPSCQueue 容量非 2 的幂 = KASSERT（详设 §3 游标回绕约束/§8 边界）") {
  MPSCQueue<u64> q(3, OverflowPolicy::TryPush); // 3 非 2 的幂 → abort
}

TEST_CASE("trap: SPSCQueue 容量 0 = KASSERT（详设 §8 边界：容量须为 2 的幂且非 0）") {
  SPSCQueue<u64> q(0); // → abort
}

TEST_CASE("trap: MPSCQueue 非空销毁 DEBUG 断言（详设 §4/§5 防静默丢数据）") {
  {
    MPSCQueue<u64> q(4, OverflowPolicy::TryPush);
    CHECK(q.TryPush(1)); // 残留 1 项，不腾空
  } // 析构 → AssertFail → abort
}

TEST_CASE("trap: SPSCQueue 非空销毁 DEBUG 断言（详设 §4/§5）") {
  {
    SPSCQueue<u64> q(4);
    CHECK(q.TryPush(1));
  } // 析构 → AssertFail → abort
}

TEST_CASE("trap: MPSCQueue 多消费者线程违规断言（详设 §2 线程约束/§5 失败表）") {
  MPSCQueue<u64> q(4, OverflowPolicy::TryPush);
  (void)q.Pop(); // 主线程绑定消费端
  std::thread intruder([&q] { (void)q.Pop(); }); // 异线程消费 → AssertFail → abort
  intruder.join();
}

TEST_CASE("trap: SPSCQueue 生产端跨线程违规断言（详设 §2 线程约束）") {
  SPSCQueue<u64> q(4);
  CHECK(q.TryPush(1)); // 主线程绑定生产端
  std::thread intruder([&q] { u64 v = 0; (void)q.TryPush(v); }); // → abort
  intruder.join();
}

TEST_CASE("trap: SPSCQueue 消费端跨线程违规断言（详设 §2 线程约束）") {
  SPSCQueue<u64> q(4);
  u64 v = 0;
  CHECK(q.TryPop(v)); // 主线程绑定消费端（空队仅绑定，不入队）
  std::thread intruder([&q] { u64 w = 0; (void)q.TryPop(w); }); // → abort
  intruder.join();
}

#endif // CHAN_TEST_ASSERT_TRAP
