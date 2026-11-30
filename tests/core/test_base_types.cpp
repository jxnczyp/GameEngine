// =============================================================================
// Core/base_types 叶子单元测试：Handle/HandleTable、Result/ErrorCode、MemTag、
// Log/LogLevel/KASSERT/Verify（详设 docs/core/base_types_detailed_design.md
// v1.1 §8 单元测试清单，簇批 core-A，叶 core/base_types）
// 契约锚点：详设 §2.1/§2.2/§2.3/§2.4/§3.1/§3.2/§4.3/§4.4/§5/§8；
//           rules/engine_rules.yaml（MEM-R04 代际 / API-R04 错误不静默 /
//           API-R06 当帧同步点 / THR-R01 Owner 主控线程标注）
// 被测头（只读，本文件禁止改动）：include/core/base_types.hpp；
// 实现：src/core/base_types.cpp（Log 后端）。
//
// 编译预期（主会话，与 math 簇 test_mat.cpp 同口径）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/core/test_base_types.cpp \
//     -o test_base_types
//   （Catch2 v3 amalgamated 自带 main；DEBUG/RELEASE 默认构建均不触发断言，
//     可安全运行。）
//
// DEBUG 断言触发类用例：集中在本文件末尾 #if defined(BASE_TYPES_TEST_ASSERT_TRAP)
// 独立编译段（KASSERT/Verify 失败、Unwrap 于 Err、Owner 线程违规、重复释放等
// 会 std::abort()，不能用 Catch2 移除机制表达）。验证方式：单独 TU + 该宏、
// 不定义 NDEBUG 编译，逐 case 以名称过滤器单独运行（abort 终止进程，
// 与 math 簇 MATH_TEST_ASSERT_TRAP 同口径）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     -DBASE_TYPES_TEST_ASSERT_TRAP tests/third_party/catch_amalgamated.cpp \
//     tests/core/test_base_types.cpp -o test_base_types_asserts
//   ./test_base_types_asserts "trap: <case 名>"
//
// 覆盖缺口登记（实现/契约侧无注入点，本文件无法覆盖，逐条回传 module-implementer）：
//   GAP-1  Acquire 耗尽返回 Null 并 Warn（详设 §5/§8）：需 0xFFFFFFFE 槽位，
//          内存/时间不可行；实现未提供容量上限注入点（src/base_types.cpp 不适用，
//          hpp:343-346 路径仅代码审读覆盖）。
//   GAP-2  代际回绕告警（详设 §5「≥2^32 次释放」/§8「2^31 次释放，加速模拟」）：
//          实现未提供回绕加速钩子（hpp:311 kMaxGeneration=0xFFFFFFFF，
//          hpp:372-375 回绕重置为 1），公共/探针接口下无法在可行时间内触达；
//          且 §5(2^32)/§8(2^31)/实现(第 2^32-1 次释放触发) 三处口径不一致 → 缺陷 #3。
//   GAP-3  日志风暴「连续写失败静默丢弃」降级路径（详设 §5）：FILE* 写失败需
//          故障注入（磁盘满/句柄失效），本叶未提供注入钩子；已覆盖其前置
//          （LogInit 文件打开失败返回 false 降级控制台）。
//   GAP-4  Verify 失败 SIGABRT→diag 承接联调（详设 §8 注明归 diag 叶），
//          本文件 trap 段仅记录性覆盖终止发生本身。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "core/base_types.hpp"

using namespace engine::core;

namespace {

// ---- 测试辅助：临时文件日志取证（API-R04「错误不静默」落盘验证）--------------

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

// Unwrap RELEASE 编译期禁用（详设 §2.2/BT-5 删除符号口径）探测：
template <typename U, typename = void>
struct HasUnwrap : std::false_type {};
template <typename U>
struct HasUnwrap<U, std::void_t<decltype(std::declval<const Result<U>&>().Unwrap())>>
    : std::true_type {};

} // namespace

// ---- 布局/冻结面编译期锚点（详设 §2.1/§2.2/§2.3，v1-frozen 唯一定义点）--------
static_assert(sizeof(Handle<int>) == 8 && alignof(Handle<int>) == 4 &&
                  std::is_trivially_copyable_v<Handle<int>>,
              "Handle<T> 契约：8 bytes / align 4 / trivially copyable（详设 §2.1）");
static_assert(std::is_same_v<ErrorCode, u32> && kErrorOk == 0u,
              "ErrorCode = u32、0 = OK（详设 §2.2）");
static_assert(static_cast<u8>(MemTag::PerFrame) == 0 && static_cast<u8>(MemTag::Scene) == 10,
              "MemTag v1.1 冻结前 11 值编号与次序（详设 §2.3）");
// 偏差 #1 登记锚点：实现按 v1.2 落 20 值（hpp:54-59 自述），详设 §2.3 冻结文本
// 仍为 11 值——文档-实现不一致，回传裁决；此处仅登记实现当前态，非契约校验。
static_assert(static_cast<u8>(MemTag::Streaming) == 19, "实现 20 值态登记（偏差 #1）");
static_assert(sizeof(Result<int>) == 8 && std::is_trivially_copyable_v<Result<int>> &&
                  std::is_trivially_destructible_v<Result<int>>,
              "Result<T> 布局 {ErrorCode(4B); T}、值语义（详设 §3.2）");

// ---- §8 句柄-正常：布局锚点 + Null/IsValid/相等语义 ---------------------------
TEST_CASE("Handle 布局冻结锚点与 Null/IsValid 语义（详设 §8 句柄-正常）") {
  STATIC_REQUIRE((sizeof(Handle<int>) == 8 && alignof(Handle<int>) == 4));
  STATIC_REQUIRE(std::is_trivially_copyable_v<Handle<int>>);

  const Handle<int> null = Handle<int>::Null();
  CHECK(null.index == 0xFFFFFFFFu); // 契约 Null = {0xFFFFFFFF, 0}（详设 §2.1）
  CHECK(null.generation == 0u);
  CHECK_FALSE(null.IsValid());

  CHECK((Handle<int>{0u, 1u}).IsValid());          // index=0 + gen=1 合法
  CHECK_FALSE((Handle<int>{0xFFFFFFFFu, 1u}).IsValid()); // index 保留值 → 失效
  CHECK_FALSE((Handle<int>{0u, 0u}).IsValid());    // gen=0 保留给 Null 语义（MEM-R04）

  const Handle<int> a{3u, 7u};
  const Handle<int> b{3u, 7u};
  const Handle<int> c{3u, 8u};
  CHECK((a == b));
  CHECK((a != c));
}

// ---- §8 句柄-正常：Acquire/Release/TryGet/GetUnsafe 基本往返 ------------------
TEST_CASE("HandleTable 基本往返与代际递增复用（详设 §8 句柄-正常/边界）") {
  HandleTable<int> t;
  const Handle<int> h = t.Acquire();
  CHECK(h.IsValid());
  CHECK(h.generation != 0u); // MEM-R04：代际 0 保留给 Null 语义
  CHECK(h.index == 0u);

  int* p = t.TryGet(h);
  REQUIRE(p != nullptr);
  *p = 42;
  CHECK(t.GetUnsafe(h) == 42); // O(1) 热路径读写往返
  t.GetUnsafe(h) = 43;
  CHECK(t.TryGet(h) != nullptr);
  CHECK(*t.TryGet(h) == 43);

  t.Release(h); // O(1)；代际递增（详设 §2.1）
  CHECK(t.TryGet(h) == nullptr); // 旧句柄（代际失效）→ nullptr（MEM-R04）

  const Handle<int> h2 = t.Acquire(); // 槽位复用，代际递增
  CHECK(h2.IsValid());
  CHECK(h2.index == h.index);
  CHECK(h2.generation == h.generation + 1u);
  CHECK(t.TryGet(h2) != nullptr);
  CHECK(t.TryGet(h) == nullptr); // 释放后旧句柄持续失效
}

// ---- §8 句柄-正常：Null 句柄幂等安全（DEBUG 兼容子集；口径冲突见偏差 #2）------
TEST_CASE("Null 句柄幂等安全：TryGet 子集（详设 §8 句柄-正常；偏差 #2 登记）") {
  HandleTable<int> t;
  (void)t.Acquire();
  const Handle<int> null = Handle<int>::Null();
  // TryGet 满足「Null 幂等安全」：失效返回 nullptr（MEM-R04），可重复调用。
  CHECK(t.TryGet(null) == nullptr);
  CHECK(t.TryGet(null) == nullptr);
  // 清单原文「Null 句柄全 API 幂等安全」与实现 DEBUG 防御断言冲突：
  // Release(Null)/GetUnsafe(Null) 在 DEBUG 下 KASSERT → abort（hpp:362-364 /
  // hpp:404-409），该两 API 的 Null 口径移入文件末尾 trap 段（偏差 #2）。
}

// ---- §8 句柄-边界：Compact 迁移槽位旧句柄失效 + 值域保全 ----------------------
// 偏差 #4：详设 §8 清单行「Compact 后旧句柄失效」未限定迁移槽位；实现仅对迁移
// 槽位递增代际（hpp:432-438），未迁移槽位旧句柄 Compact 后仍有效——实现头注释
// 自行收窄为「迁移槽位」口径（hpp:416-417），详设未同步，待裁决。本用例按实现
// 当前口径断言两种行为并登记。
TEST_CASE("Compact：迁移槽位旧句柄失效、未迁移槽位保持、索引紧凑重排（详设 §8 句柄-边界）") {
  HandleTable<int> t;
  Handle<int> hs[5];
  for (int i = 0; i < 5; ++i) {
    hs[i] = t.Acquire();
    REQUIRE(hs[i].IsValid());
    t.GetUnsafe(hs[i]) = i * 10;
  }
  t.Release(hs[1]);
  t.Release(hs[3]);

  t.Compact(); // O(n)；空闲槽位整体回收（详设 §2.1）

  // 未迁移槽位（write==read）：旧句柄仍有效、值域保全（偏差 #4 行为 A）。
  CHECK(t.TryGet(hs[0]) != nullptr);
  CHECK(*t.TryGet(hs[0]) == 0);
  // 迁移槽位：代际递增，迁移前旧句柄 TryGet 必然失效（详设 §8/实现头注释）。
  CHECK(t.TryGet(hs[2]) == nullptr); // 2→1 迁移，gen 1→2
  CHECK(t.TryGet(hs[4]) == nullptr); // 4→2 迁移，gen 1→2
  // 已释放死槽位句柄：Compact 后必失效（索引越界或代际不匹配）。
  CHECK(t.TryGet(hs[1]) == nullptr);
  CHECK(t.TryGet(hs[3]) == nullptr);

  // 迁移后值域随槽位搬移（以新代际手工构柄验证，Handle 为公开聚合）。
  CHECK(*t.TryGet(Handle<int>{1u, 2u}) == 20);
  CHECK(*t.TryGet(Handle<int>{2u, 2u}) == 40);

  // 索引空间紧凑重排：新 Acquire 从 3 号槽位续接（free 链整体回收）。
  const Handle<int> n0 = t.Acquire();
  CHECK(n0.index == 3u);
  CHECK(n0.generation == 1u);
  const Handle<int> n1 = t.Acquire();
  CHECK(n1.index == 4u);
  CHECK(t.GetUnsafe(n0) == 0); // 复用槽位沿用旧值域，Owner 须写入初值（hpp:305-306 注记）
  t.GetUnsafe(n0) = 50;
  CHECK(*t.TryGet(n0) == 50);
}

// ---- §8 句柄-边界：Compact Publish 探针放行路径（C-ARB-4）--------------------
TEST_CASE("Compact Publish 探针放行路径（详设 §8 句柄-边界，DEBUG 探针契约）") {
  HandleTable<int> t;
  const Handle<int> h0 = t.Acquire();
  const Handle<int> h1 = t.Acquire();
  t.GetUnsafe(h0) = 1;
  t.GetUnsafe(h1) = 2;
  t.Release(h0);

  // 探针返回 true = 已在帧同步点完成 Publish → Compact 正常放行。
  detail::SetCompactPublishProbe([]() { return true; });
  t.Compact();
  detail::SetCompactPublishProbe(nullptr); // 复位，避免污染后续用例

  CHECK(t.TryGet(h1) == nullptr); // h1 迁移 1→0，代际递增 → 旧句柄失效
  CHECK(*t.TryGet(Handle<int>{0u, 2u}) == 2);
  // 探针拒绝路径（probe 返回 false → KASSERT abort）在文件末尾 trap 段覆盖。
}

// ---- §8 Result-正常：Ok/Err 往返 + TryUnwrap/ValueOr RELEASE 安全语义 ---------
TEST_CASE("Result Ok/Err 往返与 TryUnwrap/ValueOr 档位安全（详设 §8 Result-正常）") {
  auto ok = MakeOk(7);
  CHECK(ok.IsOk());
  CHECK_FALSE(ok.IsErr());

  int out = -1;
  CHECK(ok.TryUnwrap(out) == kErrorOk); // [RELEASE 安全]
  CHECK(out == 7);
  CHECK(ok.ValueOr(-1) == 7); // Ok 路径返回 value，不触碰 fallback
  CHECK(ok.ValueOr(99) == 7);

  auto err = MakeErr<int>(0x000C0001u, "result-roundtrip-ctx");
  CHECK(err.IsErr());
  CHECK_FALSE(err.IsOk());
  out = 12345; // Err 时 TryUnwrap 不得覆写 out
  CHECK(err.TryUnwrap(out) == 0x000C0001u);
  CHECK(out == 12345);
  CHECK(err.ValueOr(99) == 99); // Err → fallback
  CHECK(err.value == 0);        // Err 值域 = T{}（详设 §2.2 注）

  // Unwrap 档位语义：DEBUG 可用、RELEASE 编译期禁用（详设 §2.2，BT-5 删除符号）。
#if defined(NDEBUG)
  STATIC_REQUIRE_FALSE(HasUnwrap<int>::value);
#else
  STATIC_REQUIRE(HasUnwrap<int>::value);
  CHECK(MakeOk<int>(5).Unwrap() == 5); // 编译可用性验证走 Ok 路径；Err Unwrap DEBUG abort 在 trap 段（2026-11-30 修正：err.Unwrap() 在 DEBUG 必 abort，不可在默认 TU 调用）
#endif
}

// ---- §8 Result-异常：void 特化 ------------------------------------------------
TEST_CASE("Result<void> 特化（详设 §8 Result-异常）") {
  auto ok = MakeOk();
  CHECK(ok.IsOk());
  CHECK_FALSE(ok.IsErr());
  CHECK(ok.TryUnwrap() == kErrorOk); // 无 out 参，返回值即结果
#if !defined(NDEBUG)
  ok.Unwrap(); // Ok 状态 Unwrap 合法（DEBUG）
#endif

  auto err = MakeErr<void>(0x00130002u, "void-spec-ctx");
  CHECK(err.IsErr());
  CHECK(err.TryUnwrap() == 0x00130002u);
#if !defined(NDEBUG)
  STATIC_REQUIRE(HasUnwrap<void>::value); // void 特化 DEBUG 亦有 Unwrap（trap 段验证 Err 路径）
#endif
}

// ---- §8 Result-异常 / API-R04：MakeErr 上下文落日志 + ValueOr Err 记 Warn -----
TEST_CASE("MakeErr ctx 经 Log 落盘、ValueOr Err 记 Warn（详设 §8 Result-异常 + API-R04）") {
  const char* path = "base_types_ut_result.log";
  std::remove(path);
  REQUIRE(LogInit(LogLevel::Trace, path));

  auto ok = MakeOk(1);
  (void)ok.ValueOr(-1); // Ok 路径不得产生任何日志（ValueOr 仅 Err 记 Warn）

  auto err = MakeErr<int>(0x000C0001u, "unit-test-ctx-alpha");
  (void)err.IsErr();
  (void)err.ValueOr(0);

  LogShutdown(); // flush 后关闭（详设 §4.4），再取证
  const std::string content = ReadFileAll(path);

  CHECK(CountOccur(content, "MakeErr code=0xc0001") == 1);
  CHECK(CountOccur(content, "ctx=unit-test-ctx-alpha") == 1);
  CHECK(CountOccur(content, "ValueOr 于 Err 状态回退 fallback") == 1);
  CHECK(CountOccur(content, "core.result") == 2); // 恰两条：MakeErr(Error) + ValueOr(Warn)
  std::remove(path);
}

// ---- §2.4/§6 日志-正常：级别判定短路 + LogInit 失败降级 ------------------------
TEST_CASE("Log 级别判定短路与 LogInit 文件失败降级（详设 §2.4/§5/§6）") {
  const char* path = "base_types_ut_level.log";
  std::remove(path);
  REQUIRE(LogInit(LogLevel::Info, path));
  CHECK(LogMinLevel() == LogLevel::Info);

  Log(LogLevel::Trace, "ch", "short-circuit-trace-marker");
  Log(LogLevel::Debug, "ch", "short-circuit-debug-marker");
  LogWrite(LogLevel::Debug, "ch", "short-circuit-logwrite-marker"); // 后端二道闸
  Log(LogLevel::Info, "ch", "visible-info-marker");

  LogShutdown();
  const std::string content = ReadFileAll(path);
  CHECK(CountOccur(content, "short-circuit-trace-marker") == 0);
  CHECK(CountOccur(content, "short-circuit-debug-marker") == 0);
  CHECK(CountOccur(content, "visible-info-marker") == 1);
  std::remove(path);

  // 文件打开失败 → 返回 false 降级控制台，不抛异常、不影响业务路径（详设 §5）。
  CHECK_FALSE(LogInit(LogLevel::Trace, "/nonexistent_dir_for_ut/base_types_ut.log"));
  CHECK(LogMinLevel() == LogLevel::Trace);
  Log(LogLevel::Error, "ch", "after-init-fail-marker"); // 降级路径下仍可输出、不崩溃
  LogShutdown();
}

// ---- §8 日志-并发：多线程 Log 无死锁、无丢失、行完整（§4.3 后端串行化口径）----
TEST_CASE("多线程 Log 并发：无死锁、无丢失、行完整（详设 §8 日志-并发）") {
  const char* path = "base_types_ut_conc.log";
  std::remove(path);
  REQUIRE(LogInit(LogLevel::Trace, path));

  constexpr int kThreads = 4;
  constexpr int kMsgsPerThread = 250;
  {
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
      // 竞态规避（math 簇教训）：循环变量 t 按值捕获，其余按引用。
      workers.emplace_back([&, t] {
        const std::string chan = "chbt" + std::to_string(t);
        for (int i = 0; i < kMsgsPerThread; ++i) {
          Log(LogLevel::Info, chan, "bt-conc {}-{}", t, i);
        }
      });
    }
    for (auto& w : workers) { // join 全部返回 = 无死锁（互斥串行化，详设 §4.3）
      w.join();
    }
  }

  LogShutdown();
  const std::string content = ReadFileAll(path);

  // 无丢失：每线程消息数精确；行完整（互斥内拼装+输出，无交错损坏代理校验）：
  // 消息体与行头各自计数均须精确命中。
  std::size_t total = 0;
  for (int t = 0; t < kThreads; ++t) {
    const std::string msg_needle = "bt-conc " + std::to_string(t) + "-";
    const std::string head_needle = "[INFO][chbt" + std::to_string(t) + "]";
    const std::size_t msgs = CountOccur(content, msg_needle);
    CHECK(msgs == static_cast<std::size_t>(kMsgsPerThread));
    CHECK(CountOccur(content, head_needle) == static_cast<std::size_t>(kMsgsPerThread));
    total += msgs;
  }
  CHECK(total == static_cast<std::size_t>(kThreads * kMsgsPerThread));
  CHECK(CountOccur(content, "\n") == total); // 每消息恰好一行，无截断拼接
  std::remove(path);
}

// ---- §8 断言-正常：KASSERT/Verify 通过路径零副作用 ----------------------------
TEST_CASE("KASSERT/Verify 通过路径零副作用（详设 §8 断言-正常）") {
  int side = 0;
  KASSERT(side == 0, "通过路径不得触发");
  Verify(side == 0);
  Verify(true);
  Verify(true, "fmt-ok {}", 1);
  side = 1;
  KASSERT(side == 1, "通过路径不得触发");
  CHECK(side == 1); // 无隐藏副作用；失败路径在 trap 段覆盖
}

// =============================================================================
// DEBUG 断言触发段（BASE_TYPES_TEST_ASSERT_TRAP；逐 case 过滤单独运行，见文件头）
// =============================================================================
#if defined(BASE_TYPES_TEST_ASSERT_TRAP)

TEST_CASE("trap: Verify(false) → Fatal 日志 + 进程终止（详设 §2.4/§4.4/§8 断言-异常；SIGABRT 由 diag 承接的联调归 diag 叶，本例仅验证终止发生）") {
  Verify(false);
}

TEST_CASE("trap: KASSERT(false) DEBUG 必然生效（详设 §2.4/§5）") {
  KASSERT(false, "trap 用例：预期 abort");
}

TEST_CASE("trap: Result<int>::Unwrap 于 Err 状态 = 违规断言（详设 §2.2/§8 Result-异常）") {
  auto err = MakeErr<int>(0x000C0001u, "trap-unwrap-err");
  (void)err.Unwrap();
}

TEST_CASE("trap: Result<void>::Unwrap 于 Err 状态 = 违规断言（详设 §2.2/§8 Result-异常）") {
  auto err = MakeErr<void>(0x00130002u, "trap-unwrap-void");
  err.Unwrap();
}

// 偏差 #2：详设 §8「Null 句柄全 API 幂等安全」与实现 DEBUG 防御断言冲突，
// 以下两例按实现当前行为验证（abort），口径裁决前不得改回「安全」预期。
TEST_CASE("trap: Release(Null) DEBUG 防御断言（偏差 #2：与清单「Null 全 API 幂等安全」冲突，hpp:362-364）") {
  HandleTable<int> t;
  t.Release(Handle<int>::Null());
}

TEST_CASE("trap: GetUnsafe(Null) DEBUG 防御断言（偏差 #2：hpp:404-409）") {
  HandleTable<int> t;
  (void)t.Acquire();
  (void)t.GetUnsafe(Handle<int>::Null());
}

TEST_CASE("trap: 重复释放 = 违规断言（详设 §2.1；内存安全类，Minimal 档仍生效）") {
  HandleTable<int> t;
  const Handle<int> h = t.Acquire();
  t.Release(h);
  t.Release(h); // 第二次 → KASSERT
}

TEST_CASE("trap: 代际失效句柄 Release = 违规断言（详设 §2.1/MEM-R04）") {
  HandleTable<int> t;
  const Handle<int> h0 = t.Acquire();
  t.Release(h0);
  (void)t.Acquire(); // 同槽位代际已递增
  t.Release(h0);     // 旧代际句柄 → KASSERT
}

TEST_CASE("trap: GetUnsafe 代际校验失败（DEBUG 全校验，详设 §2.1/§6）") {
  HandleTable<int> t;
  const Handle<int> h0 = t.Acquire();
  t.Release(h0);
  (void)t.GetUnsafe(h0); // 代际失效 → KASSERT
}

TEST_CASE("trap: Owner 主控线程外调用 HandleTable（详设 §8 并发-句柄表；构造线程即 Owner）") {
  HandleTable<int> t;
  std::thread worker([&t] { (void)t.Acquire(); });
  worker.join();
}

TEST_CASE("trap: Compact 前未 Publish 迁移事件（探针拒绝 → KASSERT，详设 §2.1/§8 句柄-边界）") {
  HandleTable<int> t;
  const Handle<int> h = t.Acquire();
  t.Release(h);
  detail::SetCompactPublishProbe([]() { return false; });
  t.Compact();
  detail::SetCompactPublishProbe(nullptr);
}

#endif // BASE_TYPES_TEST_ASSERT_TRAP
