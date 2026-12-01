// =============================================================================
// Core/diag 叶子单元测试：CPU 打点（BeginZone/EndZone/ZoneCounter/ZoneScoped/
// ReadZones/ZonesEndFramePageFlip/DiagPollOverflowStats）+ CrashReporter
// 登记/安装/关停幂等面（详设 docs/core/diag_detailed_design.md v1.1 §8 单元
// 测试清单，簇批 core-E，叶 core/diag）
// 契约锚点：详设 §2.1 打点 v1-frozen / §2.2 CrashReporter 组 internal / §3 数据
//           模型与指针约束 / §4 关键时序 / §5 失败表 / §8 清单；
//           rules/engine_rules.yaml（THR-R01 / MEM-R01 / DEP-R01 / 拓扑序）
// 被测头（只读，本文件禁止改动）：include/core/diag.hpp（include 根 = 项目根，
//           一律 "core/diag.hpp" 形式）；
// 实现：src/core/diag.cpp。
//
// 运行说明（强制时间限制 + 顺序约束）：
//   编译（主会话执行，clang++ 口径；非 header-only，需链接实现与上游叶）：
//     clang++ -std=c++20 -Iinclude -Itests/third_party \
//       tests/third_party/catch_amalgamated.cpp tests/core/test_diag.cpp \
//       src/core/diag.cpp src/core/platform/platform.cpp src/core/eventbus.cpp \
//       src/core/chan/chan.cpp src/core/containers/containers.cpp \
//       src/core/memory/memory.cpp src/core/base_types.cpp -o test_diag
//   执行（一律经 tools/run_test.sh 限时运行；Catch2 v3.11 默认执行序为随机序
//   ——2026-11-30 于 eventbus/platform 实测确认——本文件【生命周期/收尾】用例
//   依赖全局状态时序前提（关停破坏 zone 状态、heap 自检销毁 heap），必须
//   --order decl 声明序运行；声明序布局 = 用例 1~9 Zone 面 → 10~11 并发 →
//   12 生命周期关停 → 13 heap 自检（末位），声明序下全部用例独立可重复）：
//     tools/run_test.sh ./test_diag --order decl              # 整进程限时 60s
//     tools/run_test.sh ./test_diag --order decl --per-case   # 逐用例隔离 30s/用例
//   DEBUG 断言触发类（trap）用例（§5「嵌套超 32 DEBUG 断言」、memory↔diag 登记
//   时序断言）会 std::abort()，不能与本文件主运行混编执行；集中在本文件末尾
//   #if defined(DIAG_TEST_ASSERT_TRAP) 段（test_containers.cpp 同惯例），单独
//   构建并逐名运行：
//     clang++ -std=c++20 -Iinclude -Itests/third_party -DDIAG_TEST_ASSERT_TRAP \
//       tests/third_party/catch_amalgamated.cpp tests/core/test_diag.cpp \
//       src/core/diag.cpp src/core/platform/platform.cpp src/core/eventbus.cpp \
//       src/core/chan/chan.cpp src/core/containers/containers.cpp \
//       src/core/memory/memory.cpp src/core/base_types.cpp -o test_diag_asserts
//     ./test_diag_asserts "trap: <case 名>"
//
// 平台事实（macOS / libc++ 无 clock_cast）：全文件仅用 std::chrono::steady_clock
// 截止时间（多线程/轮询循环一律超时置失败标志后退出，禁止无限阻塞等待）；真崩溃
// 路径（SIGSEGV → 处理器内 std::abort）不可在测试主进程触发——按派发口径仅验证
// CrashReserveRegister/CrashReporterInstall/CrashReporterShutdown 登记/安装/关停
// 幂等与处置恢复面，WriteCrashReport/CrashSignalHandler 真崩溃验证留独立进程
// （GAP-1），本文件不存在会杀掉测试进程的用例。
//
// 缺陷/覆盖缺口登记（比对详设契约 vs 实现，逐条回传 module-implementer）：
//   DEF-1（致命）g_zonesAlive 从未置位 → 全部 Zone 打点 API 恒 no-op：契约
//          diag.hpp:42/48（BeginZone/ZoneCounter [Any]）+ 详设 §4「打点缓冲
//          惰性创建」（无 alive 门槛，diag 亦无公开 Init 面）+ 详设 §8 正常/
//          边界/并发行全列依赖打点生效；实现 diag.cpp:110 定义 {false}，
//          diag.cpp:220（EnsureBuffer）/diag.cpp:618（ReadZones）门控读取，
//          全文件零 store(true)（grep 复核：4 处引用 = 定义 + 2 读 + 1
//          exchange(false)）。后果：BeginZone/EndZone/ZoneCounter/ReadZones/
//          DiagPollOverflowStats 全部降级 no-op/空视图，Zone 功能整体失效。
//          本文件 Zone 类用例按契约口径断言，当前实现预期 FAIL，返修后转绿。
//   DEF-2（低）DiagPollOverflowStats 静态游标不随关停复位：契约 diag.hpp:110-111
//          （Shutdown 卸载 + 统一回收）+ 详设 §4 销毁时序（关停-重装配周期统计
//          口径应重置）；实现 diag.cpp:783-784 static lastCount/lastBytes 不在
//          CrashReporterShutdown（diag.cpp:716-771，已复位 flipEpoch/namePool/
//          threadIndexNext/reserveRegistered 等全部其他全局）复位面内。后果：
//          重装配后首次轮询增量被跨生命周期游标吃掉，性能面板漏计。
//   GAP-1  真崩溃路径类用例（详设 §8 异常行：受控 SIGSEGV 注入→完整报告、二次
//          信号再入防护、应急储备耗尽最小快照、kCrashZoneTail=16 尾部截断）——
//          平台事实：真崩溃不可在测试主进程触发；按派发口径仅覆盖登记/安装/
//          关停幂等面（diag.cpp:479-544 留独立进程验证）。
//   GAP-2  worker 线程崩溃覆盖（安装先于 jobs 启动顺序用例，详设 §8 并发行）——
//          diag 禁依赖 jobs（详设 §1.3 拓扑序），本叶 UT 无 jobs 可装配；登记
//          时序 DEBUG 断言面（diag.cpp:697-699）以 trap 段覆盖。
//   GAP-3  合规类（diag→eventbus internal 符号白名单扫描、diag→jobs/runtime 零
//          符号、Profiler 零引用 DEP-R01，详设 §8 合发行）= 静态符号扫描，非
//          运行时 UT 范围；源码检视通过：diag.cpp 唯一 eventbus 引用 =
//          EventQueueSnapshot internal 访问器（diag.cpp:425，diag.hpp:96 白名单
//          登记），零 jobs/runtime/Profiler 引用。
//   GAP-4  Zone 开销 <100ns 基准（详设 §6 压测验收）——基准测试口径，非单元测试。
//   GAP-5  CrashReserveRegister 实质面存疑：契约详设 §4「diag 侧应急储备登记
//          （配额票据登记）」；实现 diag.cpp:689-694 仅置位 g_reserveRegistered
//          （供 DEBUG 时序断言），与 memory 侧零交互——memory 公开 API 亦无登记
//          入口（memory.hpp 全文核）。可接受性待 module-implementer/architecture
//          裁决。
// =============================================================================

#include <catch_amalgamated.hpp>

#include "core/diag.hpp"

#include "core/memory.hpp"

#include <signal.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

// -----------------------------------------------------------------------------
// 测试辅助（本叶独立，不碰共享测试设施）
// -----------------------------------------------------------------------------

namespace engine::core {
namespace {

// 测试专用装配参数（64MB 常规区 / 1MB 应急区，Verify 要求 emergency < general，
// memory.cpp:255 口径；并发换页页族 + 快照暂存峰值 <1MB，留足余量）。
constexpr AllocProfile kTestProfile{u64{64} << 20, u64{1} << 20};

// GeneralHeapInit 重复 Init 错误码 = internal 占位段 0x0014（memory.cpp:82；
// test_memory.cpp 同口径引用，登记待裁决事项见 memory 交付报告 DEV-6）。
constexpr ErrorCode kExpectInfraErr = 0x0014u;

// heap 就绪辅助（test_memory.cpp EnsureHeapReady 同惯例）：未 Init 则 Init；
// 已 Init（重复 Init 拒绝）视为就绪。幂等，供各用例独立运行（单跑过滤器亦可）。
bool EnsureHeapReady() {
  const Result<void> r = GeneralHeapInit(kTestProfile);
  return r.IsOk() || r.TryUnwrap() == kExpectInfraErr;
}

// 多线程/轮询用例统一截止时间（强制：steady_clock，超时置失败标志后退出）。
using SteadyClock = std::chrono::steady_clock;

struct Deadline {
  SteadyClock::time_point tp;
  explicit Deadline(double seconds)
      : tp(SteadyClock::now() +
           std::chrono::duration_cast<SteadyClock::duration>(
               std::chrono::duration<double>(seconds))) {}
  bool Expired() const { return SteadyClock::now() >= tp; }
};

// 名字池条目（快照 namePool 布局：[u32 len][bytes] 登记序列，diag.hpp:69）。
struct PoolEntry {
  u64 offset;  // bytes 首字节逻辑偏移（= ZoneRecord::nameOffset 口径）
  u32 length;
  std::string_view name;
};

std::vector<PoolEntry> ParseNamePool(const ZoneSnapshotView& v) {
  std::vector<PoolEntry> out;
  u64 pos = 0;
  while (pos + 4 <= v.namePoolBytes) {
    u32 len = 0;
    std::memcpy(&len, v.namePool + pos, 4);
    if (pos + 4 + static_cast<u64>(len) > v.namePoolBytes) {
      break;  // 布局损坏防御：终止解析（不悬挂越界）
    }
    out.push_back(PoolEntry{pos + 4, len, std::string_view(v.namePool + pos + 4, len)});
    pos += 4 + static_cast<u64>(len);
  }
  return out;
}

const PoolEntry* FindEntry(const std::vector<PoolEntry>& entries, u32 nameOffset) {
  for (const PoolEntry& e : entries) {
    if (e.offset == nameOffset) {
      return &e;
    }
  }
  return nullptr;
}

// 记录名渲染（经快照名字池，偏移/长度越界返回空视图防御）。
std::string_view RecordName(const ZoneSnapshotView& v, const ZoneRecord& r) {
  if (v.namePool == nullptr ||
      static_cast<u64>(r.nameOffset) + r.nameLength > v.namePoolBytes) {
    return std::string_view{};
  }
  return std::string_view(v.namePool + r.nameOffset, r.nameLength);
}

// 倒序找最后一条指定名的 kind==1 计数器记录（DiagPollOverflowStats 增量断言用）。
bool LastCounterDelta(const ZoneSnapshotView& v, std::string_view name, u64& delta) {
  for (u64 i = v.recordCount; i-- > 0;) {
    const ZoneRecord& r = v.records[i];
    if (r.kind == 1 && RecordName(v, r) == name) {
      delta = r.delta;
      return true;
    }
  }
  return false;
}

// 生命周期用例探针处置（验证 Shutdown「恢复安装前处置」契约的锚点）。
void DiagTestProbeHandler(int) {}

} // namespace

// =============================================================================
// §8 正常：Zone 入栈/出栈嵌套往返（声明序 1）
// =============================================================================
TEST_CASE("正常：Zone 入栈/出栈嵌套往返与 ZoneScoped RAII（详设 §8 正常 / §2.1）") {
  REQUIRE(EnsureHeapReady());

  const u64 baseline = ReadZones().recordCount;
  BeginZone("DiagTest/Outer");
  {
    ZoneScoped("DiagTest/Mid");  // RAII 便捷形式：作用域结束自动 EndZone
    BeginZone("DiagTest/Inner");
    EndZone();
  }
  EndZone();  // Outer

  const ZoneSnapshotView v = ReadZones();
  REQUIRE(v.recordCount == baseline + 3);  // 三层往返 = 三条区间记录（DEF-1 下 FAIL）

  const ZoneRecord& outer = v.records[baseline + 0];
  const ZoneRecord& mid = v.records[baseline + 1];
  const ZoneRecord& inner = v.records[baseline + 2];
  CHECK(RecordName(v, outer) == "DiagTest/Outer");  // 时间序（详设 §8 快照一致）
  CHECK(RecordName(v, mid) == "DiagTest/Mid");
  CHECK(RecordName(v, inner) == "DiagTest/Inner");
  for (const ZoneRecord* r : {&outer, &mid, &inner}) {
    CHECK(r->kind == 0);                       // 0=Zone 区间（diag.hpp:59）
    CHECK(r->beginTick > 0);                   // steady 纳秒计（platform PLT-5）
    CHECK(r->endTick >= r->beginTick);         // 已闭合且单调
    CHECK(r->delta == 0);                      // 区间记录无计数增量
    CHECK(r->reserved == 0);                   // POD 平铺布局（diag.hpp:55）
  }
  CHECK(inner.endTick >= mid.beginTick);  // 嵌套区间包含关系（内层先闭合）
  CHECK(mid.endTick >= outer.beginTick);
  // 同线程 threadIndex 一致（diag.hpp:54 产出线程归属）。
  CHECK(outer.threadIndex == mid.threadIndex);
  CHECK(mid.threadIndex == inner.threadIndex);
}

// =============================================================================
// §8 正常：ZoneCounter 计数器式打点（声明序 2）
// =============================================================================
TEST_CASE("正常：ZoneCounter 计数器式打点（详设 §2.1 / §8 正常）") {
  REQUIRE(EnsureHeapReady());

  const u64 baseline = ReadZones().recordCount;
  ZoneCounter("DiagTest/DrawCalls", 7);
  ZoneCounter("DiagTest/DrawCalls", 13);
  ZoneCounter("DiagTest/Verts", 1000);

  const ZoneSnapshotView v = ReadZones();
  REQUIRE(v.recordCount == baseline + 3);  // DEF-1 下 FAIL
  const ZoneRecord& d0 = v.records[baseline + 0];
  const ZoneRecord& d1 = v.records[baseline + 1];
  const ZoneRecord& d2 = v.records[baseline + 2];
  CHECK(RecordName(v, d0) == "DiagTest/DrawCalls");
  CHECK(RecordName(v, d1) == "DiagTest/DrawCalls");
  CHECK(RecordName(v, d2) == "DiagTest/Verts");
  // 按 delta 累计、非区间记录（diag.hpp:47）：kind==1、增量逐条保留、无区间 tick。
  CHECK(d0.kind == 1);
  CHECK(d1.kind == 1);
  CHECK(d2.kind == 1);
  CHECK(d0.delta == 7);
  CHECK(d1.delta == 13);
  CHECK(d2.delta == 1000);
  CHECK(d0.beginTick == 0);
  CHECK(d0.endTick == 0);
}

// =============================================================================
// §8 正常：ReadZones 快照 namePool 布局与快照一致（声明序 3）
// =============================================================================
TEST_CASE("正常：ReadZones 快照 namePool 布局与快照一致（详设 §3 / §8 正常）") {
  REQUIRE(EnsureHeapReady());

  const u64 baseline = ReadZones().recordCount;
  BeginZone("DiagTest/PoolA");
  EndZone();
  ZoneCounter("DiagTest/PoolC", 1);
  ZoneCounter("DiagTest/PoolC", 2);  // 同名字面量：热路径缓存复用同一逻辑偏移

  const ZoneSnapshotView v = ReadZones();
  // 记录计数：Begin/End 闭合 1 条（kind=0）+ ZoneCounter×2 各 1 条 = baseline+3。
  REQUIRE(v.recordCount == baseline + 3);
  REQUIRE(v.namePool != nullptr);
  REQUIRE(v.namePoolBytes > 0);

  // 名字池条目布局 [u32 len][bytes]（diag.hpp:69）：全池可完整解析。
  const std::vector<PoolEntry> entries = ParseNamePool(v);
  REQUIRE(!entries.empty());

  // 新增 3 条：PoolA 闭合区间 1 条 + PoolC 计数 2 条（Begin/End 共享一条记录）。
  const ZoneRecord* recs[3] = {&v.records[baseline + 0], &v.records[baseline + 1],
                               &v.records[baseline + 2]};
  const char* expect[3] = {"DiagTest/PoolA", "DiagTest/PoolC", "DiagTest/PoolC"};
  for (u32 i = 0; i < 3; ++i) {
    const PoolEntry* e = FindEntry(entries, recs[i]->nameOffset);
    REQUIRE(e != nullptr);
    CHECK(e->length == recs[i]->nameLength);
    CHECK(e->name == expect[i]);
    CHECK(RecordName(v, *recs[i]) == expect[i]);
  }
  CHECK(recs[1]->nameOffset == recs[2]->nameOffset);
}

// =============================================================================
// §8 正常：ZonesEndFramePageFlip 换页后记录连续性（声明序 4）
// =============================================================================
TEST_CASE("正常：ZonesEndFramePageFlip 换页后记录连续性（详设 §4 / §8 正常）") {
  REQUIRE(EnsureHeapReady());

  const u64 baseline = ReadZones().recordCount;
  BeginZone("DiagTest/FlipA");  // 换页前：写当前页
  BeginZone("DiagTest/FlipB");
  EndZone();
  EndZone();
  ZonesEndFramePageFlip();      // EndFrame 换页触发（runtime 编排原语，diag.hpp:113）
  BeginZone("DiagTest/FlipC");  // 换页后：属主线程自行封存 + 新页接续
  EndZone();

  const ZoneSnapshotView v = ReadZones();
  REQUIRE(v.recordCount == baseline + 3);  // 换页零丢记录（空页不封存，diag.cpp:270）
  CHECK(RecordName(v, v.records[baseline + 0]) == "DiagTest/FlipA");
  CHECK(RecordName(v, v.records[baseline + 1]) == "DiagTest/FlipB");
  CHECK(RecordName(v, v.records[baseline + 2]) == "DiagTest/FlipC");  // 时间序连续
  CHECK(v.records[baseline + 0].beginTick <= v.records[baseline + 2].beginTick);
  for (u64 i = baseline; i < v.recordCount; ++i) {
    CHECK(v.records[i].endTick >= v.records[i].beginTick);
  }
}

// =============================================================================
// §8 边界：跨换页未闭合 Zone 的 EndZone 回填安全（声明序 5）
// =============================================================================
TEST_CASE("边界：跨换页未闭合 Zone 的 EndZone 回填安全（详设 §3 / §8 并发换页）") {
  REQUIRE(EnsureHeapReady());

  const u64 baseline = ReadZones().recordCount;
  BeginZone("DiagTest/CrossFlip");       // 开区间记录落在当前页
  ZonesEndFramePageFlip();               // 换页触发（页尚未封存）
  ZoneCounter("DiagTest/CrossFlipTrig", 1);  // 属主线程检测换页代：封存含未闭合记录的页
  EndZone();                             // 回填落到已封存页（裁剪护栏，diag.cpp:254-258）

  const ZoneSnapshotView v = ReadZones();
  REQUIRE(v.recordCount >= baseline + 2);  // DEF-1 下 FAIL
  const ZoneRecord& open = v.records[baseline + 0];
  CHECK(RecordName(v, open) == "DiagTest/CrossFlip");
  CHECK(open.kind == 0);
  CHECK(open.beginTick > 0);
  CHECK(open.endTick > 0);  // 跨换页回填成功（详设 §3：EndZone 跨换页回填安全）
  CHECK(RecordName(v, v.records[baseline + 1]) == "DiagTest/CrossFlipTrig");
}

// =============================================================================
// §8 边界：嵌套深度 32 层恰满（声明序 6）
// =============================================================================
TEST_CASE("边界：嵌套深度 32 层恰满（详设 §2.1 / §5 / §8 边界）") {
  REQUIRE(EnsureHeapReady());

  const u64 baseline = ReadZones().recordCount;
  for (u32 i = 0; i < kZoneMaxDepth; ++i) {  // 恰满 32：全部记录生效（详设 §2.1）
    BeginZone("DiagTest/Deep32");
  }
  {
    const ZoneSnapshotView v = ReadZones();
    REQUIRE(v.recordCount == baseline + kZoneMaxDepth);  // DEF-1 下 FAIL
    for (u64 i = baseline; i < v.recordCount; ++i) {
      CHECK(RecordName(v, v.records[i]) == "DiagTest/Deep32");
      CHECK(v.records[i].kind == 0);
      CHECK(v.records[i].endTick == 0);  // 均未闭合
    }
  }
  for (u32 i = 0; i < kZoneMaxDepth; ++i) {
    EndZone();
  }
  const ZoneSnapshotView v2 = ReadZones();
  CHECK(v2.recordCount == baseline + kZoneMaxDepth);  // EndZone 不产生记录
  for (u64 i = baseline; i < v2.recordCount; ++i) {
    CHECK(v2.records[i].endTick >= v2.records[i].beginTick);  // 全部闭合
  }
}

// =============================================================================
// §8 边界：未配对 EndZone no-op（声明序 7）
// =============================================================================
TEST_CASE("边界：未配对 EndZone no-op（详设 §2.1）") {
  REQUIRE(EnsureHeapReady());

  const u64 baseline = ReadZones().recordCount;
  EndZone();  // 无任何未闭合 Begin：no-op（diag.hpp:44），不崩溃不产记录
  EndZone();
  CHECK(ReadZones().recordCount == baseline);

  BeginZone("DiagTest/Pair");
  EndZone();  // 配对
  EndZone();  // 多余 End：no-op
  EndZone();  // 多余 End：no-op
  const ZoneSnapshotView v = ReadZones();
  REQUIRE(v.recordCount == baseline + 1);  // DEF-1 下 FAIL
  CHECK(RecordName(v, v.records[baseline]) == "DiagTest/Pair");
  CHECK(v.records[baseline].endTick >= v.records[baseline].beginTick);
}

// =============================================================================
// §8 边界：空名打点与名字池 len=0 条目（声明序 8）
// =============================================================================
TEST_CASE("边界：空名打点与名字池 len=0 条目（详设 §5 降级口径）") {
  REQUIRE(EnsureHeapReady());

  const u64 baseline = ReadZones().recordCount;
  BeginZone("");
  EndZone();

  const ZoneSnapshotView v = ReadZones();
  REQUIRE(v.recordCount == baseline + 1);  // DEF-1 下 FAIL
  const ZoneRecord& r = v.records[baseline];
  CHECK(r.nameLength == 0);  // 空名：长度 0（InternName len==0 分支，diag.cpp:150）
  const std::vector<PoolEntry> entries = ParseNamePool(v);
  const PoolEntry* e = FindEntry(entries, r.nameOffset);
  REQUIRE(e != nullptr);     // 空名条目正常登记于池（非降级空名 {0,0} 路径）
  CHECK(e->length == 0);
  CHECK(RecordName(v, r).empty());
}

// =============================================================================
// §4 异步段：DiagPollOverflowStats 溢出统计增量并入 ZoneCounter 流（声明序 9）
// =============================================================================
TEST_CASE("正常：DiagPollOverflowStats 溢出统计增量并入 ZoneCounter 流（详设 §4 异步段）") {
  REQUIRE(EnsureHeapReady());

  const ArenaOverflowStats s0 = QueryArenaOverflowStats();
  {
    FrameArena arena;  // [创建线程] 主线程（memory.hpp:57）
    REQUIRE(arena.Init(128));
    CHECK(arena.Alloc(1024, 16) != nullptr);  // 容量耗尽 → 溢出降级（memory.cpp:392-397）
    CHECK(arena.Alloc(2048, 16) != nullptr);  // 溢出统计 +2 次 / +3072 bytes
  }  // arena 析构回收溢出项
  DiagPollOverflowStats();  // 累计值 → 增量打点（diag.cpp:779-790）
  const ArenaOverflowStats s1 = QueryArenaOverflowStats();

  CHECK(s1.overflowAllocCount >= s0.overflowAllocCount + 2);
  {
    const ZoneSnapshotView v = ReadZones();
    u64 deltaCount = 0;
    u64 deltaBytes = 0;
    REQUIRE(LastCounterDelta(v, "Memory/ArenaOverflowCount", deltaCount));  // DEF-1 下 FAIL
    REQUIRE(LastCounterDelta(v, "Memory/ArenaOverflowBytes", deltaBytes));
    CHECK(deltaCount == s1.overflowAllocCount);   // 首轮游标 0：delta = 全量累计
    CHECK(deltaBytes == s1.overflowTotalBytes);
  }

  {  // 第二轮：验证增量口径（本轮只报新增部分）
    FrameArena arena;
    REQUIRE(arena.Init(128));
    CHECK(arena.Alloc(512, 16) != nullptr);
  }
  DiagPollOverflowStats();
  const ArenaOverflowStats s2 = QueryArenaOverflowStats();
  CHECK(s2.overflowAllocCount == s1.overflowAllocCount + 1);
  {
    const ZoneSnapshotView v = ReadZones();
    u64 deltaCount = 0;
    REQUIRE(LastCounterDelta(v, "Memory/ArenaOverflowCount", deltaCount));
    CHECK(deltaCount == s2.overflowAllocCount - s1.overflowAllocCount);  // 增量 = 1
  }
}

// =============================================================================
// §8 并发：多线程 Zone 打点无交错损坏（声明序 10；steady_clock 截止时间）
// =============================================================================
TEST_CASE("并发：多线程 Zone 打点无交错损坏（详设 §8 并发，steady_clock 截止时间）") {
  REQUIRE(EnsureHeapReady());

  constexpr u32 kThreads = 4;
  constexpr u32 kIters = 1500;
  const u64 baseline = ReadZones().recordCount;

  std::vector<std::string> names(kThreads);
  for (u32 t = 0; t < kThreads; ++t) {
    names[t] = "DiagTest/Worker" + std::to_string(t);
  }
  std::atomic<bool> failed{false};
  Deadline dl(15.0);
  std::vector<std::thread> ths;
  ths.reserve(kThreads);
  for (u32 t = 0; t < kThreads; ++t) {
    ths.emplace_back([&names, &failed, &dl, t] {
      const std::string& n = names[t];
      for (u32 i = 0; i < kIters; ++i) {
        if (dl.Expired()) {  // 截止时间：置失败标志后退出，禁止无限阻塞
          failed.store(true, std::memory_order_relaxed);
          return;
        }
        BeginZone(n);
        EndZone();
      }
    });
  }
  for (std::thread& th : ths) {
    th.join();
  }
  CHECK_FALSE(failed.load());

  const ZoneSnapshotView v = ReadZones();
  REQUIRE(v.recordCount >= baseline + kThreads * kIters);
  // 零丢零损口径（全快照按名计数）：快照按 buffer 分段排序、新 buffer 注册在链首，
  // 记录索引会在新线程注册时整体位移——baseline 索引算术失效（2026-11-30 实测），
  // 故只做按名全量计数，不做区间断言。校验面：name→threadIndex 单射 + 线程内
  // beginTick 时间序非递减 + 记录结构完整；先前用例残留记录跳过。
  std::map<std::string_view, u32> name2idx;
  std::map<std::string_view, u64> nameCount;
  std::map<u32, u64> lastBegin;
  for (u64 i = 0; i < v.recordCount; ++i) {
    const ZoneRecord& r = v.records[i];
    const std::string_view name = RecordName(v, r);
    bool mine = false;
    for (const std::string& n : names) {
      if (name == n) {
        mine = true;
        break;
      }
    }
    if (!mine) {
      continue;  // 旧用例残留记录（当前页未封存可见性），不属本用例校验面
    }
    REQUIRE(r.kind == 0);
    REQUIRE(r.beginTick > 0);
    CHECK(r.endTick >= r.beginTick);
    auto it = name2idx.find(name);
    if (it == name2idx.end()) {
      name2idx.emplace(name, r.threadIndex);
    } else {
      CHECK(it->second == r.threadIndex);  // 同名仅一线程（归属不被交错污染）
    }
    auto lb = lastBegin.find(r.threadIndex);
    if (lb == lastBegin.end()) {
      lastBegin.emplace(r.threadIndex, r.beginTick);
    } else {
      CHECK(r.beginTick >= lb->second);  // 线程内时间序连续
      lb->second = r.beginTick;
    }
    ++nameCount[name];
  }
  CHECK(name2idx.size() == kThreads);  // 4 个 worker 线程索引互异
  for (const std::string& n : names) {
    CHECK(nameCount[n] == kIters);  // 每线程记录数精确（全快照零丢零损）
  }
}

// =============================================================================
// §8 并发：换页与打点并发安全（声明序 11；steady_clock 截止时间）
// =============================================================================
TEST_CASE("并发：换页与打点并发安全（详设 §8 并发，steady_clock 截止时间）") {
  REQUIRE(EnsureHeapReady());

  constexpr u32 kThreads = 3;
  constexpr u32 kIters = 800;
  const u64 baseline = ReadZones().recordCount;

  std::vector<std::string> names(kThreads);
  for (u32 t = 0; t < kThreads; ++t) {
    names[t] = "DiagTest/FlipW" + std::to_string(t);
  }
  std::atomic<bool> failed{false};
  std::atomic<bool> done{false};
  Deadline dlWriter(15.0);
  Deadline dlFlipper(15.0);

  // 换页线程：有界翻转（sleep 节流 + 截止时间），与打点并发。
  std::thread flipper([&done, &dlFlipper] {
    while (!done.load(std::memory_order_relaxed) && !dlFlipper.Expired()) {
      ZonesEndFramePageFlip();
      std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
  });
  std::vector<std::thread> ths;
  ths.reserve(kThreads);
  for (u32 t = 0; t < kThreads; ++t) {
    ths.emplace_back([&names, &failed, &dlWriter, t] {
      const std::string& n = names[t];
      for (u32 i = 0; i < kIters; ++i) {
        if (dlWriter.Expired()) {  // 截止时间：置失败标志后退出
          failed.store(true, std::memory_order_relaxed);
          return;
        }
        BeginZone(n);
        EndZone();
      }
    });
  }
  for (std::thread& th : ths) {
    th.join();
  }
  done.store(true, std::memory_order_relaxed);
  flipper.join();
  CHECK_FALSE(failed.load());

  // 并发换页按 DG-2 候选 B 口径按设计有损（每线程封存页软上限 8 环形裁剪，
  // diag.cpp:43/240-267）——不断言精确总数，只断言快照结构完整性与一致性。
  const ZoneSnapshotView v = ReadZones();
  REQUIRE(v.recordCount > baseline);
  std::map<std::string_view, u32> name2idx;
  std::map<std::string_view, u64> nameCount;
  std::map<u32, u64> lastBegin;
  for (u64 i = 0; i < v.recordCount; ++i) {
    const ZoneRecord& r = v.records[i];
    const std::string_view name = RecordName(v, r);
    bool known = false;
    for (const std::string& n : names) {
      if (name == n) {
        known = true;
        break;
      }
    }
    if (!known) {
      continue;  // 旧用例残留（当前页/滞后封存可见性）与计数器记录，不属本用例校验面
    }
    // 名字池引用不被换页归并破坏（能查到本用例名 = 池字节完整）。
    REQUIRE(r.kind == 0);
    REQUIRE(r.beginTick > 0);
    CHECK(r.endTick >= r.beginTick);  // 配对闭合不被换页破坏（主线程 join 后全闭合）
    auto it = name2idx.find(name);
    if (it == name2idx.end()) {
      name2idx.emplace(name, r.threadIndex);
    } else {
      CHECK(it->second == r.threadIndex);  // 同名仅一线程
    }
    auto lb = lastBegin.find(r.threadIndex);
    if (lb == lastBegin.end()) {
      lastBegin.emplace(r.threadIndex, r.beginTick);
    } else {
      CHECK(r.beginTick >= lb->second);  // 裁剪后剩余记录仍时间序
      lb->second = r.beginTick;
    }
    ++nameCount[name];
  }
  CHECK(name2idx.size() >= 1);  // 至少存活一个属主线程视图（环形裁剪下界）
  u64 knownTotal = 0;
  for (const std::string& n : names) {
    CHECK(nameCount[n] <= kIters);  // 不超写入口径（环形裁剪只减不增）
    knownTotal += nameCount[n];
  }
  CHECK(knownTotal >= 1);  // 有损下界：至少存活 1 条本用例记录
}

// =============================================================================
// §2.2/§4/§5：CrashReserveRegister → CrashReporterInstall 幂等 + Shutdown 恢复
// 处置 + 关停降级（声明序 12；真崩溃路径留独立进程，见 GAP-1）
// =============================================================================
TEST_CASE("生命周期：CrashReserveRegister 与 CrashReporterInstall 幂等、Shutdown 恢复处置与关停降级（详设 §2.2 / §4 / §5）") {
  REQUIRE(EnsureHeapReady());

  // 捕获进入本用例前的处置（还现场用），安装探针处置作为「安装前旧处置」。
  struct sigaction beforeSegv {};
  struct sigaction beforeAbrt {};
  REQUIRE(sigaction(SIGSEGV, nullptr, &beforeSegv) == 0);
  REQUIRE(sigaction(SIGABRT, nullptr, &beforeAbrt) == 0);
  struct sigaction probe {};
  probe.sa_handler = &DiagTestProbeHandler;
  sigemptyset(&probe.sa_mask);
  REQUIRE(sigaction(SIGSEGV, &probe, nullptr) == 0);
  REQUIRE(sigaction(SIGABRT, &probe, nullptr) == 0);

  // 时序契约（memory↔diag，详设 §4）：储备登记 → Install（DEBUG 断言面，
  // trap 段覆盖反向用例）。
  CrashReserveRegister();
  CrashReporterInstall();
  CrashReporterInstall();  // 幂等：重复安装 no-op（diag.hpp:106）

  struct sigaction during {};
  REQUIRE(sigaction(SIGSEGV, nullptr, &during) == 0);
  CHECK((during.sa_flags & SA_SIGINFO) != 0);  // diag 处理器 SA_SIGINFO 形态（diag.cpp:708）
  CHECK(reinterpret_cast<void*>(during.sa_sigaction) !=
        reinterpret_cast<void*>(probe.sa_handler));  // 探针已被顶替（重复 Install 未恢复探针）
  struct sigaction duringAbrt {};
  REQUIRE(sigaction(SIGABRT, nullptr, &duringAbrt) == 0);
  CHECK(reinterpret_cast<void*>(duringAbrt.sa_sigaction) !=
        reinterpret_cast<void*>(probe.sa_handler));  // SIGABRT 同管线（详设 §1.1 Verify 承接）

  CrashReporterShutdown();
  struct sigaction restored {};
  REQUIRE(sigaction(SIGSEGV, nullptr, &restored) == 0);
  CHECK(restored.sa_handler == probe.sa_handler);               // 恢复安装前处置（diag.hpp:109）
  CHECK((restored.sa_flags & SA_SIGINFO) == 0);                 // 恢复为探针形态
  CrashReporterShutdown();  // 幂等：未安装态二次关停 no-op（diag.cpp:716-724）

  // 重装配一轮（关停后可再登记再安装——runtime 周期装配口径）。
  CrashReserveRegister();
  CrashReporterInstall();
  CrashReporterShutdown();

  // 关停后 ReadZones 空视图降级（详设 §5；diag.hpp:74）——缓冲统一回收面。
  const ZoneSnapshotView v = ReadZones();
  CHECK(v.records == nullptr);
  CHECK(v.recordCount == 0);
  CHECK(v.namePool == nullptr);
  CHECK(v.namePoolBytes == 0);

  // 还原进入本用例前的处置（不残留探针，不影响 Catch2 信号现场）。
  REQUIRE(sigaction(SIGSEGV, &beforeSegv, nullptr) == 0);
  REQUIRE(sigaction(SIGABRT, &beforeAbrt, nullptr) == 0);
}

// =============================================================================
// §4 销毁时序收尾：关停后 heap 零残留 + 自检（声明序 13 = 文件末位；heap 销毁后
// 不得再分配——test_memory.cpp 同口径）
// =============================================================================
TEST_CASE("收尾：关停后 GeneralHeapSelfCheck 零残留（详设 §4 销毁时序；声明序末位）") {
  REQUIRE(EnsureHeapReady());

  // 前序用例的 diag 分配（页/缓冲/名字池/快照暂存）应已由 CrashReporterShutdown
  // （声明序 12）统一回收；FrameArena 溢出项由析构回收——零残留。
  const TagResidualReport rep = GeneralHeapSelfCheck();  // 返回后 heap 即销毁（§4.4）
  CHECK_FALSE(rep.HasResidual());
}

// =============================================================================
// DEBUG 断言触发类（trap）用例：独立编译段（DIAG_TEST_ASSERT_TRAP），逐名单独
// 运行（abort 终止进程，不能用 Catch2 移除机制表达；test_containers.cpp 同惯例）
// =============================================================================
#if defined(DIAG_TEST_ASSERT_TRAP)

TEST_CASE("trap: Zone 嵌套 33 层 DEBUG 断言（详设 §5）") {
  REQUIRE(EnsureHeapReady());
  for (u32 i = 0; i < kZoneMaxDepth; ++i) {
    BeginZone("DiagTest/TrapDeep");  // 前 32 层合法
  }
  BeginZone("DiagTest/TrapOver");  // 第 33 层：DEBUG KASSERT(false) → abort（diag.cpp:577-580）
}

TEST_CASE("trap: 储备登记前 Install DEBUG 时序断言（memory↔diag 接口时序契约，详设 §4）") {
  REQUIRE(EnsureHeapReady());
  CrashReporterInstall();  // 未 CrashReserveRegister：DEBUG KASSERT → abort（diag.cpp:697-699）
}

#endif // DIAG_TEST_ASSERT_TRAP

} // namespace engine::core
