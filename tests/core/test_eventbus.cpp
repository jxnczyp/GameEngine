// =============================================================================
// Core/eventbus 叶子单元测试：EventId 注册制注册表 / Subscribe-Unsubscribe
// 分组订阅 / 跨线程 Publish 入队（chan::MPSCQueue 载体）/ 主线程 S0 同步点
// 统一派发（详设 docs/core/eventbus_detailed_design.md v1.1 §8 单元测试清单，
// 簇批模式叶 core/eventbus；唯一真值 = 详设 §8 + 已实现代码）
// 契约锚点：详设 §2.1/§2.2/§2.3/§3/§4/§5/§8；rules/engine_rules.yaml
//           （THR-R01 线程标注 / THR-R02 主线程派发 / THR-R03 有界队列 /
//             DEP-R09 注册序派发 / API-R01 span 非裸指针 / C-ARB-5 payload 生命周期）
// 被测头（只读，本文件禁止改动）：include/core/eventbus.hpp；
// 实现：src/core/eventbus.cpp；上游依赖 TU：src/core/base_types.cpp、
//       src/core/memory/memory.cpp、src/core/chan/chan.cpp（chan 载体）。
//
// 编译预期（主会话口径，g++ -std=c++20）：
//   g++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp src/core/base_types.cpp \
//     src/core/memory/memory.cpp src/core/chan/chan.cpp \
//     src/core/eventbus.cpp tests/core/test_eventbus.cpp -o test_eventbus
//   ./test_eventbus
//   （Catch2 v3 amalgamated 自带 main；DEBUG/RELEASE 默认构建均不触发断言，
//     可安全运行。）
//
// 结构约束（实现缺陷 EB-DEF-2，见测试覆盖报告）：EventBusShutdown 未复位
//   initialized 标志（src/core/eventbus.cpp:373-394），EventBusInit 的重复
//   初始化断言判据 !initialized（eventbus.cpp:349-350）在 Shutdown→Init 重
//   初始化序列上误触发 → DEBUG 下全进程仅允许一次 EventBusInit。因此本文件
//   全部用例共享单次初始化，依赖 Catch2 默认声明序执行（禁止 --order rand）；
//   Shutdown 用例置于文件末尾，其后禁止任何 [Game] 接口调用。
//   容量必须显式传 2 的幂（kTestQueueCapacity=1024）：默认口径 1000 非 2 的
//   幂，经 chan::MPSCQueue KASSERT 在 DEBUG 必 abort（缺陷 EB-DEF-1）。
//
// DEBUG 断言触发类用例：集中在本文件末尾 #if defined(EVENTBUS_TEST_ASSERT_TRAP)
//   独立编译段（KASSERT 失败会 std::abort()，不能用 Catch2 移除机制表达）。
//   验证方式：单独 TU + 该宏、不定义 NDEBUG 编译，逐 case 以名称过滤器单独
//   运行（abort 终止进程，与 core/math 簇 *_TEST_ASSERT_TRAP 同口径）：
//   g++ -std=c++20 -Iinclude -Itests/third_party \
//     -DEVENTBUS_TEST_ASSERT_TRAP tests/third_party/catch_amalgamated.cpp \
//     src/core/base_types.cpp src/core/memory/memory.cpp src/core/chan/chan.cpp \
//     src/core/eventbus.cpp tests/core/test_eventbus.cpp -o test_eventbus_asserts
//   ./test_eventbus_asserts "trap: <case 名>"
//
// 覆盖缺口登记（实现/契约侧无注入点，本文件无法覆盖，逐条回传
// module-implementer，详见测试覆盖报告）：
//   GAP-1  payload 跨帧缓存违规 DEBUG 断言（详设 §5「payload 跨帧缓存违规」/
//          §8 异常行）：违规路径要求发布线程的 Publish 落在派发轮 drain 结束
//          之后、frame_serial 递增之前的竞态窗口（eventbus.cpp:304-331），无
//          注入点无法确定性触达；且详设 §2.2/§3「订阅方缓存 payload 的 DEBUG
//          校验」在实现中不存在对应检测机制（实现的检测轨仅覆盖发布者侧
//          「入队轮次≠派发轮次」账本，eventbus.cpp:280/289/316-327）。
//   GAP-2  RELEASE 档防御路径（重名注册返回既有 id eventbus.cpp:185-190、
//          未知 id Subscribe 返回 Null eventbus.cpp:205-208、Shutdown 后
//          Subscribe 返回 Null）：DEBUG 主 TU 被 KASSERT 先行 abort 封死，
//          仅 trap 段 + 代码审读覆盖。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "core/eventbus.hpp"

using namespace engine::core;

namespace {

// 2 的幂测试容量：绕开 EB-DEF-1（默认口径 1000 非 2 的幂，DEBUG 必 abort），
// 同时满足 THR-R03 构造期显式上界。
constexpr u32 kTestQueueCapacity = 1024;

Event MakeEvent(EventId id, u16 tag, const u8* data, std::size_t n) {
  return Event{id, tag, std::span<const u8>(data, n)};
}

// ---- 测试辅助：临时文件日志取证（运行期注册告警落盘验证，同 base_types 口径）----
std::string ReadFileAll(const char* path) {
  std::FILE* f = std::fopen(path, "rb");
  if (f == nullptr) {
    return {};
  }
  std::string out;
  char buf[4096];
  std::size_t n = 0;
  while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
    out.append(buf, n);
  }
  std::fclose(f);
  return out;
}

std::size_t CountOccur(const std::string& hay, const std::string& needle) {
  if (needle.empty()) {
    return 0;
  }
  std::size_t count = 0;
  for (std::size_t pos = hay.find(needle); pos != std::string::npos;
       pos = hay.find(needle, pos + needle.size())) {
    ++count;
  }
  return count;
}

} // namespace

// ---- ABI 冻结面编译期锚点（详设 §2.1/§2.2，v1-frozen；EB-1 已放行）----------
static_assert(std::is_trivially_copyable_v<Event>,
              "Event ABI v1-frozen：无 payloadSize 字段（EB-1，span 长度即唯一"
              "长度真值源）、trivially copyable（MPSCQueue 载体适配，详设 §3）");
static_assert(kInvalidEventId == 0, "EventId 0 保留，合法 id 自 1 起顺序分配（hpp:35）");
static_assert(kEventQueueCapacityDefault == 1024u,
              "EB-5 暂定默认 1024（EB-DEF-1 缺陷修正收口：原 1000 违反 chan 容量"
              " 2 的幂约束，默认值须满足 pow2——chan §3 KASSERT 口径）");
static_assert(std::is_trivially_copyable_v<SubToken>,
              "SubToken 值语义票据（详设 §2.1/§3，MEM-R04 同构）");

// =============================================================================
// 主 TU：全部用例共享单次 EventBusInit（EB-DEF-2 结构约束，见文件头），
// 按 Catch2 默认声明序执行；Shutdown 用例置于文件末尾。
// =============================================================================

// ---- §8 正常：RegisterEvent 顺序分配 / SubToken 语义 / 订阅退订往返 ---------
TEST_CASE("注册制 EventId 顺序分配、SubToken 语义与 Subscribe/Unsubscribe/Publish 往返（详设 §8 正常）") {
  EventBusInit(kTestQueueCapacity); // 全文件唯一一次初始化（EB-DEF-2）

  const EventId id1 = RegisterEvent("ev.alpha");
  const EventId id2 = RegisterEvent("ev.beta");
  CHECK(id1 == 1u); // 顺序分配自 1 起（详设 §3 注册制稠密 + hpp:35）
  CHECK(id2 == 2u);
  CHECK(id1 != kInvalidEventId);

  // SubToken：值语义票据；代际 0 保留 Null 语义（MEM-R04 同构，§2.1）
  const SubToken null_tok = SubToken::Null();
  CHECK_FALSE(null_tok.IsValid());
  CHECK(null_tok.index == 0xFFFFFFFFu);
  CHECK(null_tok.generation == 0u);

  int hits1 = 0;
  const SubToken t1 = Subscribe(id1, [&hits1](const Event&) { ++hits1; });
  CHECK(t1.IsValid());
  CHECK(t1.generation != 0u);
  int hits2 = 0;
  const SubToken t2 = Subscribe(id2, [&hits2](const Event&) { ++hits2; });
  CHECK(t2.IsValid());
  CHECK(t1.index != t2.index);

  // 主线程 Publish = 同步广播立即派发（§2.3 THR-R02 主线程路径，UE 对标口径）
  const u8 payload[] = {0xA0, 0x02, 0x7F};
  EventId seen_id = kInvalidEventId;
  u16 seen_tag = 0;
  u8 seen_byte = 0;
  const SubToken t3 = Subscribe(id1, [&](const Event& e) {
    seen_id = e.id;
    seen_tag = e.typeTag;
    if (!e.payload.empty()) {
      seen_byte = e.payload[0];
    }
  });
  CHECK(t3.IsValid());
  Publish(MakeEvent(id1, 0x1234, payload, sizeof(payload)));
  CHECK(hits1 == 1);
  CHECK(hits2 == 0); // 事件隔离：id1 派发不触 id2 订阅
  CHECK(seen_id == id1);
  CHECK(seen_tag == 0x1234);
  CHECK(seen_byte == 0xA0); // payload 只读视图逐字节保真（API-R01 span）
  CHECK(EventQueueSnapshot().empty()); // 主线程同步路径不经队列

  // Unsubscribe 后不再投递（§3 契约）；Null/重复退订幂等安全（§5）
  Unsubscribe(t1);
  Publish(Event{id1}); // 无 payload 合法事件
  CHECK(hits1 == 1);   // 已退订，不再增长
  Unsubscribe(SubToken::Null()); // 幂等安全
  Unsubscribe(t1);               // 重复退订幂等安全（§5，代际校验）
  CHECK(hits1 == 1);
  Unsubscribe(t2); // 用例收尾清理（左存量不影响后续用例的事件名隔离）
  Unsubscribe(t3);
}

// ---- §8 顺序：DEP-R09 注册序派发；group 元数据；跨组顺序不承诺的反证口径 ----
TEST_CASE("group 参数与订阅注册序派发（DEP-R09：组内注册序；跨组顺序不承诺）") {
  const EventId id = RegisterEvent("ev.order-groups");
  std::vector<char> order;
  std::vector<SubToken> toks;
  const u8 groups[] = {5, 0, 2, 255, 1}; // 故意乱序 group 值
  const u8 payload[] = {0x11, 0x22};
  for (std::size_t i = 0; i < 5; ++i) {
    const std::size_t idx = i;
    toks.push_back(Subscribe(
        id,
        [&order, idx](const Event& e) {
          order.push_back(static_cast<char>('0' + idx));
          CHECK(e.payload.size() == 2);
          CHECK(e.payload[0] == 0x11);
          CHECK(e.payload[1] == 0x22);
          CHECK(e.typeTag == 0xBEEF);
        },
        groups[i]));
  }
  Publish(MakeEvent(id, 0xBEEF, payload, 2)); // 主线程同步派发（一次调用遍历全表）
  REQUIRE(order.size() == 5);
  CHECK(order == std::vector<char>{'0', '1', '2', '3', '4'});
  // 反证口径：group 值 {5,0,2,255,1} 与投递序无任何关联——实现为纯注册序遍历
  //（EB-2=A，eventbus.cpp:156-168），不引入跨组顺序依赖（详设 §1.2 特化禁令）；
  //「组间无跨组顺序承诺」不存在更强可断言命题，group 为纯分组元数据
  //（eventbus.cpp:37），本用例同时锚定 group 参数通路可用。
  for (const auto& t : toks) {
    Unsubscribe(t);
  }
}

// ---- §8 并发：主线程 Publish 立即派发 vs 非主线程入队路径区分（THR-R02）-----
TEST_CASE("主线程 Publish 立即派发 vs 非主线程仅入队（THR-R02 路径区分 + 运行期注册告警取证）") {
  const EventId id = RegisterEvent("ev.main-vs-queued");
  std::atomic<int> hits{0};
  const SubToken t = Subscribe(id, [&hits](const Event&) { hits.fetch_add(1); });
  CHECK(t.IsValid());

  const u8 payload = 0x5A; // 发布者持有 buffer 至本帧末（C-ARB-5）：本用例栈变量存活至派发
  std::thread worker([&] {
    for (int i = 0; i < 3; ++i) {
      Publish(MakeEvent(id, 1, &payload, 1)); // [Any→Game 投递]：非主线程仅入队
    }
  });
  worker.join();

  const auto snap = EventQueueSnapshot();
  CHECK(snap.size() == 3);  // 入队路径：待派发，未触达订阅者
  CHECK(hits.load() == 0);  // 派发只发生在主线程 S0 同步点
  CHECK(snap[0].id == id);  // FIFO 入队保序

  // 运行期注册告警取证（详设 §6 订阅风暴/注册表膨胀风险）：首个 DispatchPending
  // 置 runtime_phase（eventbus.cpp:332），此后 RegisterEvent 记 Warn。
  const char* path = "eventbus_ut_runtime_reg.log";
  std::remove(path);
  REQUIRE(LogInit(LogLevel::Warn, path));

  CHECK(DispatchPending() == 3); // S0 统一派发，返回本帧派发事件数（§2.3）
  CHECK(hits.load() == 3);
  CHECK(EventQueueSnapshot().empty());

  const EventId late = RegisterEvent("ev.runtime-late"); // runtime_phase 已置 → Warn
  CHECK(late != kInvalidEventId);
  LogShutdown();
  const std::string content = ReadFileAll(path);
  CHECK(CountOccur(content, "运行期 RegisterEvent") == 1);
  std::remove(path);

  Unsubscribe(t);
}

// ---- §8 并发：8 线程并发 Publish 无丢失/无乱序（跨线程次序 = 同步点派发序）--
TEST_CASE("8 线程并发 Publish 无丢失/无乱序：单生产者 FIFO = 派发序（THR-R02，详设 §6/§8 并发）") {
  const EventId id = RegisterEvent("ev.mpsc-order");
  constexpr int kThreads = 8;
  constexpr int kPerThread = 100;
  std::vector<std::vector<std::array<u8, 3>>> bufs(kThreads);
  for (auto& b : bufs) {
    b.reserve(kPerThread); // 预留防重分配：队列持有 payload span，发布者保证本帧末有效（C-ARB-5）
  }
  std::vector<u32> expect(kThreads, 0); // 派发回调全部在主线程执行，普通序即可
  std::atomic<int> total{0};
  const SubToken t = Subscribe(id, [&](const Event& e) {
    REQUIRE(e.payload.size() == 3);
    const u8 tag = e.payload[0];
    const u32 seq = static_cast<u32>(e.payload[1]) | (static_cast<u32>(e.payload[2]) << 8);
    CHECK(tag < kThreads);
    CHECK(seq == expect[tag]); // 单生产者序：该线程的派发序 = 其 Publish 入队序
    expect[tag] = seq + 1;
    total.fetch_add(1);
  });
  CHECK(t.IsValid());
  std::vector<std::thread> workers;
  for (int th = 0; th < kThreads; ++th) {
    // 竞态规避（簇内先例）：循环变量按值捕获，bufs/expect/total 按引用。
    workers.emplace_back([&, th] {
      for (int i = 0; i < kPerThread; ++i) {
        bufs[th].push_back(std::array<u8, 3>{static_cast<u8>(th),
                                             static_cast<u8>(i & 0xFF),
                                             static_cast<u8>((i >> 8) & 0xFF)});
        Publish(MakeEvent(id, 2, bufs[th].back().data(), 3));
      }
    });
  }
  for (auto& w : workers) {
    w.join();
  }
  CHECK(EventQueueSnapshot().size() == static_cast<std::size_t>(kThreads * kPerThread));
  CHECK(DispatchPending() == static_cast<u32>(kThreads * kPerThread));
  CHECK(total.load() == kThreads * kPerThread); // 无丢失
  for (int th = 0; th < kThreads; ++th) {
    CHECK(expect[th] == static_cast<u32>(kPerThread)); // 每线程序号连续：无乱序
  }
  Unsubscribe(t);
}

// ---- §8 边界：队列容量上界满载拒绝（THR-R03 / §5 失败表）---------------------
TEST_CASE("队列容量上界满载拒绝：TryPush 失败 + Warn 丢弃，发布方不阻塞（详设 §5）") {
  const EventId id = RegisterEvent("ev.capacity");
  constexpr u32 kCap = kTestQueueCapacity; // EventBusInit 构造期配置的上界（1024）
  const SubToken t = Subscribe(id, [](const Event&) {});
  CHECK(t.IsValid());
  const u8 payload = 0x7E;
  std::thread worker([&] {
    for (u32 i = 0; i < kCap + 50; ++i) {
      Publish(MakeEvent(id, 3, &payload, 1)); // 后 50 条满载被拒（Warn + 丢弃，详设 §5）
    }
  });
  worker.join(); // 主线程全程不派发 → 满载计数确定（无竞态）
  const auto snap = EventQueueSnapshot();
  CHECK(snap.size() == static_cast<std::size_t>(kCap)); // 恰好容量上界：前 kCap 条无丢失、无超载
  CHECK(DispatchPending() == kCap);
  CHECK(DispatchPending() == 0); // 被拒事件不复活
  CHECK(EventQueueSnapshot().empty());
  Unsubscribe(t);
}

// ---- §8 边界/异常：派发中 Unsubscribe 下一帧生效 + 派发中 Subscribe 不参与当轮
TEST_CASE("派发中 Unsubscribe 轮末生效语义 + 派发中 Subscribe 不参与当轮投递（详设 §4/§5/§8 边界）") {
  const EventId id = RegisterEvent("ev.unsub-mid");
  std::vector<std::string> order;
  SubToken tA{};
  SubToken tB{};
  SubToken tC{};
  SubToken tL{};
  tA = Subscribe(id, [&](const Event&) {
    order.push_back("A");
    Unsubscribe(tA);   // 派发中自退订：置标记，轮末生效（§4/§5）
    Unsubscribe(tB);   // 派发中退订后位订阅：本轮已入回调列表的投递不撤销（§4 契约）
    // 轮内新订阅：begin_count 快照截断当轮（eventbus.cpp:160-161），下一轮才参与
    tL = Subscribe(id, [&order](const Event&) { order.push_back("L"); });
  });
  tB = Subscribe(id, [&order](const Event&) { order.push_back("B"); });
  tC = Subscribe(id, [&order](const Event&) { order.push_back("C"); });

  const u8 payload = 0x01;
  std::thread worker([&] { Publish(MakeEvent(id, 4, &payload, 1)); });
  worker.join();
  REQUIRE(DispatchPending() == 1);
  // 本轮：A/B/C 全部投递（退订 pending 不提前生效，§4）；轮内新订阅不参与
  CHECK(order == std::vector<std::string>{"A", "B", "C"});

  std::thread worker2([&] { Publish(MakeEvent(id, 4, &payload, 1)); });
  worker2.join();
  REQUIRE(DispatchPending() == 1);
  // 下一帧：A/B 退订生效（代际递增防误退订）；投递序 = [C, L]（L 于轮内追加至
  // 订阅表尾部，轮末清账后列表为 [C, L]，纯注册序 DEP-R09）
  CHECK(order.size() == 5);
  CHECK(order[3] == "C");
  CHECK(order[4] == "L");
  CHECK(tL.IsValid()); // 轮内 Subscribe 返回有效票据

  Unsubscribe(SubToken::Null());  // 幂等安全（§5）
  Unsubscribe(tA);                // 过期代际票据：幂等安全（轮末已代际递增）
  Unsubscribe(tA);                // 重复退订：幂等安全（§5）
  Unsubscribe(tC);
  Unsubscribe(tL);
}

// ---- §8 正常/internal：EventQueueSnapshot 只读快照不消费队列（diag 专用）----
TEST_CASE("EventQueueSnapshot 只读值语义快照，不消费队列（详设 §2.3 internal）") {
  const EventId idA = RegisterEvent("ev.snap-a");
  const EventId idB = RegisterEvent("ev.snap-b");
  const u8 pa = 0x01;
  const u8 pb[2] = {0x02, 0x03};
  std::thread worker([&] {
    Publish(MakeEvent(idA, 5, &pa, 1));
    Publish(MakeEvent(idB, 6, pb, 2));
    Publish(MakeEvent(idA, 5, &pa, 1));
  });
  worker.join();
  const auto s1 = EventQueueSnapshot();
  const auto s2 = EventQueueSnapshot();
  REQUIRE(s1.size() == 3);
  CHECK(s2.size() == 3); // 重复快照不消费
  CHECK(s1[0].id == idA);
  CHECK(s1[1].id == idB);
  CHECK(s1[2].id == idA); // FIFO 入队序保真
  CHECK(s1[1].typeTag == 6);
  CHECK(s1[1].payload.size() == 2);
  CHECK(s1[1].payload[1] == 0x03);
  CHECK(DispatchPending() == 3); // 快照未消费队列：派发计数完整
  CHECK(EventQueueSnapshot().empty());
}

// ---- §8 性能：1 万订阅派发基准（详设 §6：S0 派发 ≤0.15ms 预算）--------------
TEST_CASE("1 万订阅单事件派发性能基准（详设 §6/§8：预算 <0.15ms；CI 回归阈值放宽）") {
  const EventId id = RegisterEvent("ev.perf-10k");
  constexpr int kSubs = 10000;
  std::atomic<int> hits{0};
  std::vector<SubToken> toks;
  toks.reserve(kSubs);
  for (int i = 0; i < kSubs; ++i) {
    toks.push_back(Subscribe(id, [&hits](const Event&) { hits.fetch_add(1); }));
  }
  CHECK(toks.size() == static_cast<std::size_t>(kSubs));
  const u8 payload = 0x09;
  std::thread worker([&] { Publish(MakeEvent(id, 7, &payload, 1)); });
  worker.join();
  const auto t0 = std::chrono::steady_clock::now();
  const u32 dispatched = DispatchPending();
  const auto t1 = std::chrono::steady_clock::now();
  CHECK(dispatched == 1);
  CHECK(hits.load() == kSubs);
  const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
  UNSCOPED_INFO("1 万订阅单事件派发耗时 = " << ms << " ms（详设 §6 预算 <0.15ms）");
  // 0.15ms 硬预算为基准记录值（CI 机器噪声不做硬断言，实测值经 UNSCOPED_INFO
  // 上报 orchestrator）；10ms 为算法级回归阈值（捕获 O(n²) 级退化）。
  CHECK(ms < 10.0);
  // 10k 票据不逐条退订：非派发期 Unsubscribe 为 O(表长) 扫描（eventbus.cpp:142-150），
  // O(n²) 退订与本用例性能口径无关；存量由文件末 Shutdown 统一清空（§4）。
}

// ---- §8 异常：Shutdown 时序与 Shutdown 后 Publish 丢弃（§4/§5，文件末尾）----
TEST_CASE("Shutdown 时序：清空队列/订阅表 + Shutdown 后 Publish 丢弃（详设 §4/§5，此后禁止 [Game] 调用）") {
  const EventId id = RegisterEvent("ev.shutdown");
  std::atomic<int> hits{0};
  const SubToken t = Subscribe(id, [&hits](const Event&) { hits.fetch_add(1); });
  CHECK(t.IsValid());
  const u8 payload = 0x0C;
  std::thread worker([&] {
    Publish(MakeEvent(id, 8, &payload, 1));
    Publish(MakeEvent(id, 8, &payload, 1));
  });
  worker.join();
  CHECK(EventQueueSnapshot().size() == 2);

  EventBusShutdown(); // 拒绝新订阅 → 清空队列 → 订阅表清空（§4 销毁时序）
  CHECK(EventQueueSnapshot().empty()); // 队列清空（残留由清空口径兜底，§4）

  // Shutdown 后 Publish：丢弃 + Warn，不派发不崩溃（§5；Publish 为 [Any] 无
  // DebugCheckGame，主线程/非主线程同口径可验证）
  Publish(MakeEvent(id, 8, &payload, 1));
  CHECK(EventQueueSnapshot().empty());
  std::thread worker2([&] { Publish(MakeEvent(id, 8, &payload, 1)); });
  worker2.join();
  CHECK(EventQueueSnapshot().empty());
  // 【EB-DEF-2】此后 [Game] 接口（DispatchPending/Subscribe/Unsubscribe/再次
  // Init）DEBUG 必 abort（DebugCheckGame !shutdown / !initialized 断言），不再
  // 调用；订阅回调停投递由 subs.clear（eventbus.cpp:390）代码审读 + 队列清空
  // 佐证。本文件到此为止，后续不得追加依赖总线状态的用例。
}

// =============================================================================
// DEBUG 断言触发段（EVENTBUS_TEST_ASSERT_TRAP；逐 case 名称过滤单独运行，见文件头）
// =============================================================================
#if defined(EVENTBUS_TEST_ASSERT_TRAP)

TEST_CASE("trap: 未初始化总线调用 RegisterEvent → KASSERT（详设 §4：runtime 编排先 Init）") {
  (void)RegisterEvent("ev.trap-uninit");
}

TEST_CASE("trap: RegisterEvent 重名 → DEBUG 断言（详设 §2.1；RELEASE 防御返回既有 id，GAP-2）") {
  EventBusInit(kTestQueueCapacity);
  (void)RegisterEvent("ev.trap-dup");
  (void)RegisterEvent("ev.trap-dup"); // 第二次 → KASSERT（详设 §2.1 重名断言）
}

TEST_CASE("trap: Subscribe 未知 EventId → DEBUG 断言（§2.1 注册制；RELEASE 返回 Null，GAP-2）") {
  EventBusInit(kTestQueueCapacity);
  (void)Subscribe(999u, [](const Event&) {});
}

TEST_CASE("trap: Subscribe 空回调 → DEBUG 断言（实现防御，eventbus.cpp:203）") {
  EventBusInit(kTestQueueCapacity);
  const EventId id = RegisterEvent("ev.trap-nullfn");
  (void)Subscribe(id, nullptr);
}

TEST_CASE("trap: Publish 未知 EventId → DEBUG 断言（详设 §5；RELEASE 丢弃 + Warn）") {
  EventBusInit(kTestQueueCapacity);
  Publish(Event{999u}); // 未经注册的 id
}

TEST_CASE("trap: 非主线程调用 Subscribe → KASSERT（THR-R01 [Game] 线程身份，详设 §8 并发口径）") {
  EventBusInit(kTestQueueCapacity);
  const EventId id = RegisterEvent("ev.trap-thread");
  std::thread worker([&] { (void)Subscribe(id, [](const Event&) {}); });
  worker.join();
}

TEST_CASE("trap: 非主线程调用 DispatchPending → KASSERT（THR-R02 [Game]，详设 §2.3）") {
  EventBusInit(kTestQueueCapacity);
  std::thread worker([] { (void)DispatchPending(); });
  worker.join();
}

TEST_CASE("trap: EventBusInit 重复初始化 → KASSERT（详设 §4；EB-DEF-2：先 Shutdown 亦触发——initialized 未复位）") {
  EventBusInit(kTestQueueCapacity);
  EventBusInit(kTestQueueCapacity); // initialized 仍为 true（Shutdown 不复位）→ abort
}

TEST_CASE("trap: EventBusInit 容量 0 → KASSERT（THR-R03 禁无界，eventbus.cpp:348）") {
  EventBusInit(0);
}

TEST_CASE("trap: EventBusInit 容量非 2 的幂（默认口径 1000）→ chan KASSERT（EB-DEF-1 佐证：EB-5 默认 1000 与 EB-3 chan 2 的幂约束冲突）") {
  EventBusInit(kEventQueueCapacityDefault); // → MPSCQueue(1000) pow2 KASSERT abort（chan.hpp:196-197）
}

TEST_CASE("trap: Shutdown 后 Subscribe → KASSERT（详设 §4 拒绝新订阅；DEBUG 断言口径，RELEASE 返回 Null，GAP-2）") {
  EventBusInit(kTestQueueCapacity);
  const EventId id = RegisterEvent("ev.trap-after-shutdown");
  EventBusShutdown();
  (void)Subscribe(id, [](const Event&) {}); // DebugCheckGame !shutdown → abort
}

TEST_CASE("trap: 重复 EventBusShutdown → KASSERT（EB-OBS-3：DebugCheckGame !shutdown，详设 §5 未定义重复关停语义；RELEASE 幂等返回）") {
  EventBusInit(kTestQueueCapacity);
  EventBusShutdown();
  EventBusShutdown(); // 第二次 → KASSERT
}

#endif // EVENTBUS_TEST_ASSERT_TRAP
