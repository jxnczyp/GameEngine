// =============================================================================
// Core/memory 叶子单元测试：MemAlloc/MemFree/Tag 记账、GeneralHeap（含 16MB
// 应急分区预扣固化）、FrameArena（bump/SavePoint/溢出降级）、PoolAllocator<T>
// （详设 docs/core/memory_detailed_design.md v1.1 §8 单元测试清单，
//   簇批 core-B，叶 core/memory）
// 契约锚点：详设 §2 API 契约 / §3 所有权 / §4.1~§4.4 时序 / §5 失败表 /
//           §6 压测口径 / §8 清单；rules/engine_rules.yaml（THR-R01 / MEM-R01 /
//           MEM-R02 / C-ARB-2 / MEM-3 已放行 B 口径）
// 被测头（只读，本文件禁止改动）：include/core/memory.hpp（include 根 = 项目根）；
// 实现：src/core/memory/memory.cpp（非 header-only，链接由主会话负责）。
//
// 编译预期（主会话，与 tests/core/test_base_types.cpp 同口径，非 header-only）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/core/test_memory.cpp \
//     src/core/memory/memory.cpp -o test_memory
//   （Catch2 v3 amalgamated 自带 main；DEBUG/RELEASE 默认构建均不触发断言，
//     可安全运行。）
//
// DEBUG 断言触发类用例：集中在本文件末尾 #if defined(MEMORY_TEST_ASSERT_TRAP)
// 独立编译段（MemFree 野指针、MemAlloc 非法对齐/Tag、FrameArena 未 Init/重复
// Init/跨线程、PoolAllocator 重复 Free 等会 std::abort()，不能用 Catch2 移除
// 机制表达）。验证方式：单独 TU + 本叶专属宏、不定义 NDEBUG 编译，逐 case 以
// 名称过滤器单独运行（abort 终止进程，与 BASE_TYPES_TEST_ASSERT_TRAP 同惯例）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     -DMEMORY_TEST_ASSERT_TRAP tests/third_party/catch_amalgamated.cpp \
//     tests/core/test_memory.cpp src/core/memory/memory.cpp -o test_memory_asserts
//   ./test_memory_asserts "trap: <case 名>"
//
// 运行顺序依赖注记：heap 全局状态单生命周期（本文件仅"自检残留"末位用例销毁
// heap），各用例按声明顺序执行（Catch2 默认序）。若启用 --randomize，"自检残留"
// 先于 heap 类用例执行会触发缺陷 DEF-1（重启悬挂空闲链，见交付报告）导致误伤。
//
// 统计断言口径：Tag 计数器为进程级全局状态，跨用例累积——全部采用快照 delta
// 断言（终值 = 基线），不依赖绝对零值；详设 §8 并发行「liveBytes 终值=基线」
// 按此口径落测。
// =============================================================================

// RELEASE 档选择：本 TU 需观测 Off 档防御路径（非法对齐拒绝服务→nullptr，
// memory.cpp:159-162），故 NDEBUG 下显式取 KESTREL_ASSERT_LEVEL=0（须先于
// base_types.hpp 的默认值；Minimal 档断言行为由 trap TU 承接）。2026-11-30
#if defined(NDEBUG) && !defined(KESTREL_ASSERT_LEVEL)
#define KESTREL_ASSERT_LEVEL 0
#endif

#include <catch_amalgamated.hpp>

#include <cstdint>
#include <cstdio>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "core/memory.hpp"

using namespace engine::core;

namespace {

// 测试专用装配参数（Verify 要求 emergency < general，memory.cpp:255）。
constexpr AllocProfile kTestProfile{u64{1} << 20, u64{1} << 18}; // 1MB / 256KB

// GeneralHeapInit 重复 Init 错误码 = internal 占位段 0x0014（memory.cpp:82，
// 未登记父详设 §2.2——偏差 DEV-6，见交付报告；此处仅登记当前值）。
constexpr ErrorCode kExpectInfraErr = 0x0014u;

bool IsAligned(const void* p, u64 align) noexcept {
  return (reinterpret_cast<uintptr_t>(p) & (align - 1)) == 0;
}

// heap 就绪辅助：未 Init 则 Init；已 Init（重复 Init 拒绝）视为就绪。
// 幂等，供各 heap 类用例独立运行（单跑过滤器亦可）。
bool EnsureHeapReady() {
  const Result<void> r = GeneralHeapInit(kTestProfile);
  return r.IsOk() || r.TryUnwrap() == kExpectInfraErr;
}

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

// ---- 布局/冻结面编译期锚点 ---------------------------------------------------
static_assert(kMemTagCount == 20u,
              "kMemTagCount 镜像 base_types 20 值态（hpp:151，偏差 #1 登记态）");
static_assert(AllocProfile{}.generalHeapBytes == (u64{64} << 20) &&
                  AllocProfile{}.emergencyReserveBytes == (u64{16} << 20),
              "MEM-3 预扣固化默认 16MB 应急分区（hpp:155-158）");
static_assert(sizeof(MemStats) == 32u && sizeof(ArenaOverflowStats) == 16u,
              "MemStats/ArenaOverflowStats 值类型快照布局（详设 §2/§3.4）");

// =============================================================================
// §8 正常：MemAlloc/Free 往返各 Tag + 记账守恒
// =============================================================================
TEST_CASE("MemAlloc/Free 往返各 Tag 且记账守恒（详设 §8 正常）") {
  for (u32 t = 0; t < kMemTagCount; ++t) {
    const MemTag tag = static_cast<MemTag>(t);
    const MemStats s0 = MemQueryStats(tag);

    void* p = MemAlloc(32, 16, tag);
    REQUIRE(p != nullptr);
    auto* bytes = static_cast<u8*>(p);
    for (int i = 0; i < 32; ++i) {
      bytes[i] = static_cast<u8>(i); // 可写性证明
      CHECK(bytes[i] == static_cast<u8>(i));
    }

    const MemStats s1 = MemQueryStats(tag);
    CHECK(s1.liveBytes - s0.liveBytes == 32u);
    CHECK(s1.liveCount - s0.liveCount == 1u);
    CHECK(s1.peakBytes == (s0.peakBytes > s0.liveBytes + 32u ? s0.peakBytes : s0.liveBytes + 32u)); // peak 为全局单调峰值：仅当本例抬升峰值时才增长（2026-11-30 修正：先前 ≥s0.peak+32 对高水位 Tag 必误报）

    MemFree(p);
    const MemStats s2 = MemQueryStats(tag);
    CHECK(s2.liveBytes == s0.liveBytes);   // Alloc/Free 配对守恒（详设 §6 压测口径）
    CHECK(s2.liveCount == s0.liveCount);
  }
}

// =============================================================================
// §8 边界：对齐边界（16 / 64 / 256 / 65536 = kMaxAlign）
// =============================================================================
TEST_CASE("MemAlloc 对齐边界 16/64/256/65536（详设 §8 边界）") {
  const MemStats s0 = MemQueryStats(MemTag::Asset); // delta 口径（全局计数器累积）
  const u64 aligns[] = {16, 64, 256, 65536};
  for (const u64 align : aligns) {
    void* p = MemAlloc(100, align, MemTag::Asset);
    REQUIRE(p != nullptr);
    CHECK(IsAligned(p, align)); // 恰好对齐（align=64/256 为清单点名值）
    auto* bytes = static_cast<u8*>(p);
    for (int i = 0; i < 100; ++i) {
      bytes[i] = 0xAB;
    }
    for (int i = 0; i < 100; ++i) {
      CHECK(bytes[i] == 0xAB); // 对齐松弛空间不侵蚀用户区
    }
    MemFree(p);
  }
  const MemStats s = MemQueryStats(MemTag::Asset); // 全部释放，账本守恒
  CHECK(s.liveCount == s0.liveCount);
  CHECK(s.liveBytes == s0.liveBytes);
}

// =============================================================================
// §8 异常 / §5.1：size==0 → nullptr；MemFree(nullptr) no-op；OS 层失败 nullptr；
// RELEASE 档非法对齐拒绝服务（DEBUG 档 KASSERT abort → 末尾 trap 段）
// =============================================================================
TEST_CASE("MemAlloc 失败路径：size==0 / OS 层失败 nullptr（详设 §5.1/§8 异常）") {
  CHECK(MemAlloc(0, 16, MemTag::Temp) == nullptr); // size==0 → nullptr（hpp:44）
  CHECK(MemAlloc(0, 0, MemTag::Temp) == nullptr);  // size 判定先于 align 校验

  const MemStats s_before = MemQueryStats(MemTag::Temp);
  MemFree(nullptr); // nullptr 为合法 no-op（hpp:49），账本不动
  const MemStats s0 = MemQueryStats(MemTag::Temp);
  CHECK(s0.liveCount == s_before.liveCount);
  CHECK(s0.liveBytes == s_before.liveBytes);

  // OS 层失败：2^62 字节必失败 → nullptr，不抛不 panic（详设 §5.1）。
  CHECK(MemAlloc(u64{1} << 62, 16, MemTag::Temp) == nullptr);

#if defined(NDEBUG)
  // Off 档防御路径（memory.cpp:159-162）：非法对齐拒绝服务仅在 RELEASE 可观察
  // （DEBUG 下 KASSERT 先行 abort → trap 段覆盖）。
  CHECK(MemAlloc(16, 3, MemTag::Temp) == nullptr);       // 非 2 的幂
  CHECK(MemAlloc(16, 131072, MemTag::Temp) == nullptr);  // 超 kMaxAlign=65536
#endif
}

// =============================================================================
// §8 异常 / §4.1 / MEM-3：GeneralHeapInit 就绪 + 重复 Init 拒绝 + 应急分区
// 预扣固化租借 + 常态分配不触碰固化区间（§6 压测口径）
// =============================================================================
TEST_CASE("GeneralHeap 就绪/重复拒绝 + 应急分区预扣固化与一次性租借（详设 §4.1/§5/§8 异常，MEM-3）") {
  REQUIRE(EnsureHeapReady());

  // 重复 Init 拒绝（详设 §4.1 / memory.cpp:251-254）。
  const Result<void> dup = GeneralHeapInit(kTestProfile);
  CHECK_FALSE(dup.IsOk());
  CHECK(dup.TryUnwrap() == kExpectInfraErr); // 占位错误码 0x0014（DEV-6 登记）

  // 常态小对象分配全部落于常规区（bump 切块），上界 = 固化分区下界。
  const MemStats t0 = MemQueryStats(MemTag::Temp); // delta 口径
  std::vector<void*> regs;
  u64 max_user_addr = 0;
  for (int i = 0; i < 256; ++i) {
    void* p = MemAlloc(32, 16, MemTag::Temp);
    REQUIRE(p != nullptr);
    regs.push_back(p);
    const u64 a = static_cast<u64>(reinterpret_cast<uintptr_t>(p));
    if (a > max_user_addr) {
      max_user_addr = a;
    }
  }

  // 应急租借：O(1) 划拨、零分配零锁（异步信号安全，memory.cpp:312-325）；
  // 零分配口径由实现 static_assert lock-free（memory.cpp:74-77）+ 代码审读
  // 承接，信号上下文联调归 diag 叶（§8 注「MEM-3 联测 diag 叶」→ GAP-2）。
  const EmergencyPool em = ReserveEmergency();
  CHECK_FALSE(em.IsEmpty());
  CHECK(em.capacity == kTestProfile.emergencyReserveBytes); // 预扣配额全额划拨
  CHECK(max_user_addr < static_cast<u64>(reinterpret_cast<uintptr_t>(em.base)));
  // ↑ 常态分配不触碰固化分区区间（详设 §6 压测验收 / §3.2）

  // 使用权仅移交一次：已租出 → 空租借（详设 §5 应急储备耗尽降级）。
  const EmergencyPool em2 = ReserveEmergency();
  CHECK(em2.IsEmpty());

  for (void* p : regs) {
    MemFree(p);
  }
  const MemStats s = MemQueryStats(MemTag::Temp);
  CHECK(s.liveCount == t0.liveCount);
  CHECK(s.liveBytes == t0.liveBytes);
}

// =============================================================================
// 边界（实现口径）：小对象分级空闲链复用（需 heap Init；§6 <200ns 小对象路径）
// =============================================================================
TEST_CASE("小对象分级空闲链复用与分级切分（详设 §6 小对象路径）") {
  REQUIRE(EnsureHeapReady());

  void* a1 = MemAlloc(16, 16, MemTag::Temp);
  void* b1 = MemAlloc(32, 16, MemTag::Temp);
  REQUIRE(a1 != nullptr);
  REQUIRE(b1 != nullptr);
  MemFree(a1);
  MemFree(b1);
  // 分级空闲链 LIFO：按类复用同指针。
  void* b2 = MemAlloc(32, 16, MemTag::Temp);
  void* a2 = MemAlloc(16, 16, MemTag::Temp);
  REQUIRE(b2 != nullptr);
  REQUIRE(a2 != nullptr);
  CHECK(b2 == b1); // 32B 类复用
  CHECK(a2 == a1); // 16B 类复用
  CHECK(a2 != b2); // 不同分级不串块
  // 尺寸升类：17 → 32B 类。
  void* c1 = MemAlloc(17, 16, MemTag::Temp);
  REQUIRE(c1 != nullptr);
  CHECK(c1 != a2);
  MemFree(a2);
  MemFree(b2);
  MemFree(c1);
}

// =============================================================================
// §8 正常/边界：FrameArena bump 热路径 + 恰满容量分配 + 越界溢出起点
// =============================================================================
TEST_CASE("FrameArena bump 正常路径与恰满容量分配（详设 §8 正常/边界）") {
  REQUIRE(EnsureHeapReady());
  const MemStats pf0 = MemQueryStats(MemTag::PerFrame);

  FrameArena arena;
  REQUIRE(arena.Init(1024));

  void* a = arena.Alloc(64, 64);
  REQUIRE(a != nullptr);
  CHECK(IsAligned(a, 64));
  void* b = arena.Alloc(128, 16);
  REQUIRE(b != nullptr);
  CHECK(IsAligned(b, 16));
  CHECK(static_cast<u8*>(b) >= static_cast<u8*>(a) + 64); // bump 不重叠
  static_cast<u8*>(a)[0] = 1;
  static_cast<u8*>(b)[0] = 2;
  CHECK(static_cast<u8*>(a)[0] == 1); // 写读往返
  CHECK(static_cast<u8*>(b)[0] == 2);

  // 恰满容量：base 64 对齐（Init 经 MemAlloc(·,64)），剩余恰好 832 → 对齐后填满。
  void* c = arena.Alloc(1024 - 64 - 128, 64);
  REQUIRE(c != nullptr);
  CHECK(IsAligned(c, 64));

  // 越界 1 字节 → 溢出降级路径仍成功（C-ARB-2 可用性优先，详设 §5）。
  void* d = arena.Alloc(1, 16);
  REQUIRE(d != nullptr);
  CHECK(IsAligned(d, 16));

  arena.Shutdown();
  const MemStats pf1 = MemQueryStats(MemTag::PerFrame);
  CHECK(pf1.liveBytes == pf0.liveBytes); // base + 溢出项全部回收，无泄漏
  CHECK(pf1.liveCount == pf0.liveCount);
}

// =============================================================================
// §8 异常（C-ARB-2）：溢出降级登记 → Reset 统一回收 → 无泄漏；降级分配失败
// 返回 nullptr 且不入链；Warn 日志落盘（§4.3）
// =============================================================================
TEST_CASE("FrameArena 溢出降级：登记/Reset 统一回收/失败 nullptr/Warn 日志（详设 §4.3/§5/§8 异常）") {
  REQUIRE(EnsureHeapReady());
  const char* path = "memory_ut_overflow.log";
  std::remove(path);
  REQUIRE(LogInit(LogLevel::Trace, path));

  const MemStats pf0 = MemQueryStats(MemTag::PerFrame);
  const ArenaOverflowStats ov0 = QueryArenaOverflowStats();

  FrameArena arena;
  REQUIRE(arena.Init(128));
  (void)arena.Alloc(64, 64); // 填满
  (void)arena.Alloc(64, 64); // bump 到位
  void* o1 = arena.Alloc(64, 64);  // 溢出 #1
  void* o2 = arena.Alloc(48, 16);  // 溢出 #2
  void* o3 = arena.Alloc(16, 16);  // 溢出 #3
  REQUIRE(o1 != nullptr);
  REQUIRE(o2 != nullptr);
  REQUIRE(o3 != nullptr);
  CHECK(IsAligned(o2, 16));
  CHECK(IsAligned(o3, 16));

  const ArenaOverflowStats ov1 = QueryArenaOverflowStats();
  CHECK(ov1.overflowAllocCount - ov0.overflowAllocCount == 3u); // 溢出计数（diag 轮询口径）
  CHECK(ov1.overflowTotalBytes - ov0.overflowTotalBytes == 128u); // 64+48+16 累计

  // 降级分配彻底失败（OS 层必败）→ nullptr，且不计入溢出链（§4.3 登记仅成功路径）。
  CHECK(arena.Alloc(u64{1} << 62, 16) == nullptr);
  const ArenaOverflowStats ov2 = QueryArenaOverflowStats();
  CHECK(ov2.overflowAllocCount == ov1.overflowAllocCount);

  // Reset：O(溢出项数) 统一 MemFree 回收，bump 复位（详设 §2/§4.2）。
  arena.Reset();
  const MemStats pf1 = MemQueryStats(MemTag::PerFrame);
  CHECK(pf1.liveBytes - pf0.liveBytes == 128u); // 仅剩 base 块（恰为容量）
  CHECK(pf1.liveCount - pf0.liveCount == 1u);
  // 溢出统计为累计值，Reset 不回退（diag 打点口径）。
  const ArenaOverflowStats ov3 = QueryArenaOverflowStats();
  CHECK(ov3.overflowAllocCount == ov1.overflowAllocCount);
  CHECK(ov3.overflowTotalBytes == ov1.overflowTotalBytes);

  // Reset 后 bump 热路径恢复。
  void* again = arena.Alloc(64, 64);
  REQUIRE(again != nullptr);

  // Reset 即失效（MEM-R02）：o1/o2/o3 不得再解引用（静态验证面，无写入）。
  (void)o1;
  (void)o2;
  (void)o3;

  arena.Shutdown();
  const MemStats pf2 = MemQueryStats(MemTag::PerFrame);
  CHECK(pf2.liveBytes == pf0.liveBytes); // 终值=基线（详设 §6 压测：Reset 后回落）
  CHECK(pf2.liveCount == pf0.liveCount);

  LogShutdown();
  const std::string content = ReadFileAll(path);
  CHECK(CountOccur(content, "容量耗尽溢出降级") == 3); // 每次溢出 Warn（§4.3）
  std::remove(path);
}

// =============================================================================
// §8 正常/边界：SavePoint/RestoreTo 嵌套回滚 + 回滚越过溢出项统一回收
// =============================================================================
TEST_CASE("SavePoint/RestoreTo 嵌套回滚并越过溢出项回收（详设 §8 正常/边界）") {
  REQUIRE(EnsureHeapReady());
  const MemStats pf0 = MemQueryStats(MemTag::PerFrame);
  const ArenaOverflowStats ov0 = QueryArenaOverflowStats();

  FrameArena arena;
  REQUIRE(arena.Init(256));
  for (int i = 0; i < 4; ++i) { // 4×64 恰好填满 bump 区
    void* p = arena.Alloc(64, 64);
    REQUIRE(p != nullptr);
    static_cast<u8*>(p)[0] = static_cast<u8>(i);
  }
  void* n1 = arena.Alloc(32, 16); // 溢出 #1
  REQUIRE(n1 != nullptr);
  const auto sp1 = arena.SavePoint(); // 函数返回值承接（成员名遮蔽嵌套类型）
  void* n2 = arena.Alloc(32, 16); // 溢出 #2
  REQUIRE(n2 != nullptr);
  const auto sp2 = arena.SavePoint();
  void* n3 = arena.Alloc(32, 16); // 溢出 #3
  REQUIRE(n3 != nullptr);

  const ArenaOverflowStats ov1 = QueryArenaOverflowStats();
  CHECK(ov1.overflowAllocCount - ov0.overflowAllocCount == 3u);
  CHECK(ov1.overflowTotalBytes - ov0.overflowTotalBytes == 96u);
  const MemStats pf1 = MemQueryStats(MemTag::PerFrame);
  CHECK(pf1.liveCount - pf0.liveCount == 4u); // base + 3 溢出节点
  CHECK(pf1.liveBytes - pf0.liveBytes >= 256u + 96u); // 节点含头与对齐松弛，下界口径

  // 内层回滚：sp2 记录的链头 = 溢出 #2，回滚仅越过 #3 → 回收 1 项（O(越过项数)）。
  arena.RestoreTo(sp2);
  const MemStats pf2 = MemQueryStats(MemTag::PerFrame);
  CHECK(pf2.liveCount - pf0.liveCount == 3u); // base + 溢出 #1/#2 存留
  CHECK(pf2.liveBytes < pf1.liveBytes);       // 越过项 #3 已回收

  // 外层回滚：sp1 记录的链头 = 溢出 #1 → 越过 #2/#1 回收，仅剩 base 块（记账恰为容量 256）。
  arena.RestoreTo(sp1);
  const MemStats pf3 = MemQueryStats(MemTag::PerFrame);
  CHECK(pf3.liveCount - pf0.liveCount == 2u); // base + 溢出 #1（sp1 取于 #1 分配之后，回滚越过并保留 #1；2026-11-30 修正期望值算术）
  CHECK(pf3.liveBytes - pf0.liveBytes == 256u + (pf1.liveBytes - pf2.liveBytes)); // base + 单个溢出项尺寸（#2 与 #1 同构）
  // 溢出统计仍为累计值（回滚不影响 diag 打点）。
  const ArenaOverflowStats ov2 = QueryArenaOverflowStats();
  CHECK(ov2.overflowAllocCount == ov1.overflowAllocCount);

  // 回滚后分配仍可用（bump 区已满 → 经溢出降级路径承接，C-ARB-2 可用性优先）。
  void* p = arena.Alloc(64, 64);
  REQUIRE(p != nullptr);
  CHECK(IsAligned(p, 64));

  arena.Shutdown(); // 析构兜底前显式关停（前后两端显式契约）
  const MemStats pf4 = MemQueryStats(MemTag::PerFrame);
  CHECK(pf4.liveBytes == pf0.liveBytes); // 终值=基线
  CHECK(pf4.liveCount == pf0.liveCount);
}

// =============================================================================
// §8 异常：FrameArena Init 拒绝路径（容量 0 / 基础块失败）+ Shutdown 幂等
// =============================================================================
TEST_CASE("FrameArena Init 失败路径与 Shutdown 幂等（详设 §5.1/§2 前后两端显式）") {
  REQUIRE(EnsureHeapReady());
  const MemStats pf0 = MemQueryStats(MemTag::PerFrame);

  FrameArena a;
  CHECK_FALSE(a.Init(0)); // 容量为 0 拒绝（memory.cpp:347-350）
  a.Shutdown();           // 未 Init Shutdown = 幂等 no-op（memory.cpp:439-441）

  CHECK_FALSE(a.Init(u64{1} << 62)); // 基础块 MemAlloc 失败 → false（§5.1 降级）

  CHECK(a.Init(512));
  a.Shutdown();
  a.Shutdown(); // 重复 Shutdown 幂等

  const MemStats pf1 = MemQueryStats(MemTag::PerFrame);
  CHECK(pf1.liveBytes == pf0.liveBytes); // base 归还，无泄漏
  CHECK(pf1.liveCount == pf0.liveCount);
}

// =============================================================================
// §8 正常：PoolAllocator Alloc/Free 复用 + 内部扩容一轮 + 自定义 Tag 记账 +
// 超对齐类型 + Free(nullptr) no-op
// =============================================================================
TEST_CASE("PoolAllocator 复用/扩容/对齐/Tag 记账（详设 §8 正常/§3.3/§5）") {
  REQUIRE(EnsureHeapReady());
  const MemStats r0 = MemQueryStats(MemTag::Renderer);

  { // pool 作用域：守恒检查必须在池析构之后（2026-11-30 修正）
  PoolAllocator<int> pool(MemTag::Renderer); // 首块惰性分配：详设 §3.3 未冻结构造时机，按实现口径登记（2026-11-30）

  std::vector<int*> slots;
  std::set<int*> uniq;
  for (int i = 0; i < 70; ++i) { // 70 > 首块 64 对象 → 触发内部扩容一轮（§5）
    int* p = pool.Alloc();
    REQUIRE(p != nullptr);
    *p = i;
    slots.push_back(p);
    uniq.insert(p);
  }
  CHECK(uniq.size() == 70u); // 存活期间指针互异
  for (int i = 0; i < 70; ++i) {
    CHECK(*slots[static_cast<std::size_t>(i)] == i); // 值域保全
  }

  int* last = slots.back();
  pool.Free(last);
  int* reused = pool.Alloc();
  REQUIRE(reused != nullptr);
  CHECK(reused == last); // 空闲链复用（O(1)，§2）
  CHECK(MemQueryStats(MemTag::Renderer).liveCount > r0.liveCount); // 池块已入账（惰性首块）

  pool.Free(nullptr); // nullptr no-op（hpp:129）
  for (int* p : slots) {
    pool.Free(p);
  }
  { // 析构统一释放全部块（hpp:207-216）
    PoolAllocator<int> scoped(MemTag::Renderer);
    (void)scoped.Alloc();
  }
  } // pool 析构：全部块归还
  const MemStats r1 = MemQueryStats(MemTag::Renderer);
  CHECK(r1.liveBytes == r0.liveBytes); // Tag 记账守恒
  CHECK(r1.liveCount == r0.liveCount);

  // 超对齐类型：alignof(T)=128 > 64 头对齐 → 槽位 128 对齐（GrowOneBlock 口径）。
  struct alignas(128) OverAlign {
    u64 v;
  };
  PoolAllocator<OverAlign> pool2;
  OverAlign* q = pool2.Alloc();
  REQUIRE(q != nullptr);
  CHECK(IsAligned(q, 128));
  q->v = 7;
  CHECK(q->v == 7);
  pool2.Free(q);
}

// =============================================================================
// §8 并发：多线程 MemAlloc/Free Tag 记账守恒（8 线程 × 10^6，liveBytes 终值=基线）
// =============================================================================
TEST_CASE("多线程 MemAlloc/Free Tag 记账守恒 8×10^6（详设 §8 并发）") {
  REQUIRE(EnsureHeapReady());
  constexpr int kThreads = 8;
  constexpr u64 kIters = 1'000'000;

  MemStats pre[kThreads];
  for (int t = 0; t < kThreads; ++t) {
    pre[t] = MemQueryStats(static_cast<MemTag>(t)); // 每线程独立 Tag
  }

  {
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
      // 竞态规避（math/core 簇教训）：循环变量 t 按值捕获，其余按引用。
      workers.emplace_back([&, t] {
        const MemTag tag = static_cast<MemTag>(t);
        for (u64 i = 0; i < kIters; ++i) {
          void* p = MemAlloc(16, 16, tag);
          MemFree(p); // nullptr 容错 no-op；守恒由终值 delta 校验兜底
        }
      });
    }
    for (auto& w : workers) {
      w.join(); // join 全部返回 = Tag 原子记账结构无死锁（MEM-2 候选 A）
    }
  }

  for (int t = 0; t < kThreads; ++t) {
    const MemStats post = MemQueryStats(static_cast<MemTag>(t));
    CHECK(post.liveBytes == pre[t].liveBytes); // liveBytes 终值=基线（§8 并发）
    CHECK(post.liveCount == pre[t].liveCount);
  }
}

// =============================================================================
// §8 统计：MemQueryStats 各字段口径 + peakBytes 单调性 + allocRatePerSec 窗口
// =============================================================================
TEST_CASE("MemQueryStats 单调性与速率窗口（详设 §8 统计）") {
  REQUIRE(EnsureHeapReady());
  const MemTag tag = MemTag::Profiler; // 本文件专用 Tag，delta 干净
  const MemStats s0 = MemQueryStats(tag);

  void* p1 = MemAlloc(100, 16, tag);
  REQUIRE(p1 != nullptr);
  const MemStats s1 = MemQueryStats(tag);
  CHECK(s1.liveBytes - s0.liveBytes == 100u);
  CHECK(s1.liveCount - s0.liveCount == 1u);
  CHECK(s1.peakBytes >= s0.liveBytes + 100u); // peak= max(旧峰值, 存活+100)：全量口径对任意历史峰值恒成立（2026-11-30 修正：delta 口径受前例残留峰值影响）

  void* p2 = MemAlloc(200, 16, tag);
  REQUIRE(p2 != nullptr);
  const MemStats s2 = MemQueryStats(tag);
  CHECK(s2.liveBytes - s0.liveBytes == 300u);
  CHECK(s2.peakBytes >= s0.liveBytes + 300u); // 同上全量口径

  MemFree(p1);
  const MemStats s3 = MemQueryStats(tag);
  CHECK(s3.liveBytes - s0.liveBytes == 200u);
  CHECK(s3.peakBytes >= s0.liveBytes + 300u); // 峰值单调不减，不随释放回落（全量口径，2026-11-30）

  void* p3 = MemAlloc(50, 16, tag);
  REQUIRE(p3 != nullptr);
  const MemStats s4 = MemQueryStats(tag);
  CHECK(s4.liveBytes - s0.liveBytes == 250u);
  CHECK(s4.peakBytes >= s0.liveBytes + 300u); // 历史峰值保留（全量口径，2026-11-30）
  CHECK(s4.allocRatePerSec >= 1u); // 1s 窗口计数（有损近似，跨秒重置容忍）

  MemFree(p2);
  MemFree(p3);
  const MemStats s5 = MemQueryStats(tag);
  CHECK(s5.liveBytes == s0.liveBytes);
  CHECK(s5.liveCount == s0.liveCount);
}

// =============================================================================
// §8 统计/§4.4：GeneralHeapSelfCheck 残留报告准确性（销毁 heap——须置于文件末位；
// heap 销毁后分级空闲链悬挂为缺陷 DEF-1，故其后不得再分配，见交付报告）
// =============================================================================
TEST_CASE("GeneralHeapSelfCheck 残留报告准确 + 应急核销（详设 §4.4/§8 统计）") {
  REQUIRE(EnsureHeapReady());

  MemStats pre[kMemTagCount];
  for (u32 i = 0; i < kMemTagCount; ++i) {
    pre[i] = MemQueryStats(static_cast<MemTag>(i));
  }

  void* a = MemAlloc(40, 16, MemTag::String);
  void* b = MemAlloc(400, 16, MemTag::String);
  void* c = MemAlloc(4000, 16, MemTag::String);
  REQUIRE(a != nullptr);
  REQUIRE(b != nullptr);
  REQUIRE(c != nullptr);
  // 故意不释放：制造 Tag 残留（诊断路径）。

  const TagResidualReport rep = GeneralHeapSelfCheck(); // 返回后 heap 即销毁（§4.4）
  const size_t si = static_cast<size_t>(MemTag::String);
  CHECK(rep.liveCount[si] == pre[si].liveCount + 3u);
  CHECK(rep.liveBytes[si] == pre[si].liveBytes + 4440u); // 40+400+4000 记账口径=请求尺寸
  CHECK(rep.HasResidual());
  for (u32 i = 0; i < kMemTagCount; ++i) { // 其余 Tag 无残留（此前用例均配对释放）
    if (i != si) {
      CHECK(rep.liveCount[i] == pre[i].liveCount);
    }
  }

  CHECK(ReserveEmergency().IsEmpty()); // 应急储备归还核销（分区随 heap 销毁回收）
  // heap 已销毁：此后不再分配（DEF-1 重启悬挂空闲链缺陷规避，见交付报告）。
  (void)a;
  (void)b;
  (void)c;
}

// =============================================================================
// DEBUG 断言触发段（MEMORY_TEST_ASSERT_TRAP；逐 case 过滤单独运行，见文件头）
// =============================================================================
#if defined(MEMORY_TEST_ASSERT_TRAP)

TEST_CASE("trap: MemFree 野指针 → magic 错配 DEBUG 断言（hpp:48；memory.cpp:215-216）") {
  u8 buf[64] = {}; // 全零 → 头部 magic 必非 kAllocMagic，确定性触发
  MemFree(buf + 32);
}

TEST_CASE("trap: MemAlloc align 非 2 的幂 → KASSERT（memory.cpp:155-158）") {
  (void)MemAlloc(16, 3, MemTag::Temp);
}

TEST_CASE("trap: MemAlloc align 超上限 65536 → KASSERT（memory.cpp:155-158）") {
  (void)MemAlloc(16, 131072, MemTag::Temp);
}

TEST_CASE("trap: MemAlloc 非法 MemTag → KASSERT（memory.cpp:165-168）") {
  (void)MemAlloc(16, 16, static_cast<MemTag>(200));
}

TEST_CASE("trap: FrameArena::Alloc 于未 Init 实例 → KASSERT（memory.cpp:391-394）") {
  FrameArena a;
  (void)a.Alloc(8, 16);
}

TEST_CASE("trap: FrameArena 重复 Init → KASSERT（memory.cpp:343-346，前后两端显式契约）") {
  FrameArena a;
  REQUIRE(a.Init(256));
  (void)a.Init(256);
}

TEST_CASE("trap: FrameArena 跨线程 Alloc → owner-thread DEBUG 断言（详设 §3.4/§8 并发；hpp:65）") {
  FrameArena a;
  REQUIRE(a.Init(256));
  std::thread worker([&a] { (void)a.Alloc(8, 16); }); // 非创建线程调用 → 违规
  worker.join();
}

TEST_CASE("trap: PoolAllocator 重复 Free → live_count 断言（hpp:234，详设 §3.3 禁悬挂）") {
  PoolAllocator<u64> pool;
  u64* p = pool.Alloc();
  REQUIRE(p != nullptr);
  pool.Free(p);
  pool.Free(p); // 第二次 → KASSERT(live_count_ > 0)
}

#endif // MEMORY_TEST_ASSERT_TRAP
