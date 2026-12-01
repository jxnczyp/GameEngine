// =============================================================================
// Core/binser 叶子单元测试：BinaryWriter / BinaryReader / BinaryBuffer /
//                          版本头设施 {u16 schemaId, u16 version}（详设
//                          docs/core/binser_detailed_design.md v1 §8 单元测试
//                          清单，簇批 core-D，叶 core/binser）
// 契约锚点：详设 §2 对外 API 契约 / §3 数据模型与所有权 / §5 失败表 /
//           §7 序列化规则（little-endian 固定 / 版本头统一 / schemaId 登记表）/
//           §8 清单；rules/engine_rules.yaml（MEM-R01 / MEM-R08 / API-R04 /
//           THR-R01 线程标注 [Any]）
// 被测头（只读，本文件禁止改动）：include/core/binser.hpp（include 根 = 项目根，
//           一律 "core/binser.hpp" 形式）；
// 实现：src/core/binser/binser.cpp（WriteScalar/WritePodBlock/ReadScalar/
//       ReadPodBlock 模板内联于头文件，非模板方法在 cpp）。
//
// 编译预期（主会话；非 header-only，需链接实现与 memory/containers/base_types）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/core/test_binser.cpp \
//     src/core/binser/binser.cpp src/core/containers/containers.cpp \
//     src/core/memory/memory.cpp src/core/base_types.cpp -o test_binser
//   （Catch2 v3 amalgamated 自带 main；默认构建不触发任何 trap 断言，可安全
//     一次全量运行。）
// 执行（强制限时口径，2026-11-30）：
//   tools/run_test.sh test_binser             # 整进程（TIMEOUT 默认 60s）
//   tools/run_test.sh test_binser --per-case  # 逐用例隔离（30s/用例，单用例
//                                             #  卡死报 TIMEOUT 不拖累其余）
//   任何 TIMEOUT 视为测试失败。本叶无轮询/等待类用例；唯一多线程用例（§8 并发）
//   主线程以 steady_clock 10s 截止时间守护，worker 循环有界（200 轮），无无限
//   阻塞等待。
//
// DEBUG 断言触发类用例：集中在本文件末尾 #if defined(BINSER_TEST_ASSERT_TRAP)
// 独立编译段（WriteVersionedHeader 未登记 schemaId 会 KASSERT→std::abort()，
// 不能用 Catch2 移除机制表达；BS-5 口径 A，binser.cpp:44-48）。验证方式：单独
// TU + 本叶专属宏、不定义 NDEBUG 编译，逐 case 以名称过滤器单独运行（abort
// 终止进程，与 CONTAINERS_TEST_ASSERT_TRAP / BASE_TYPES_TEST_ASSERT_TRAP 同惯例）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     -DBINSER_TEST_ASSERT_TRAP tests/third_party/catch_amalgamated.cpp \
//     tests/core/test_binser.cpp src/core/binser/binser.cpp \
//     src/core/containers/containers.cpp src/core/memory/memory.cpp \
//     src/core/base_types.cpp -o test_binser_asserts
//   ./test_binser_asserts "trap: *"
//
// 统计断言口径：Tag 计数器为进程级全局状态——全部采用 MemQueryStats 快照
// delta 断言（终值 = 基线），不依赖绝对零值（test_memory.cpp / test_containers.cpp
// 同口径）。写失败触发口径：本平台（macOS overcommit）MemAlloc 对 ≥2^48 字节
// 才确定性返回 nullptr（2^40~2^46 会"成功"），失败触发用例一律用 ≥2^48 请求。
//
// 用例 ↔ 详设 §8 清单映射：
//   正常→「全标量类型往返」「POD 块往返」「版本头往返」「owned 模式所有权与 move」；
//   Reader 双模式（TakeBuffer/own/span）分散覆盖：span=用例 1/2/7/9，
//   owned=用例 5/13/15，TakeBuffer 移交语义=用例 3；
//   边界→「空缓冲 Reader」「恰满边界块读」「0/最大版本头」「bool 位宽 1 字节」；
//   异常→「读越界事务性」「写分配失败透传」「版本不匹配返回路径（DEF-1 口径）」；
//   并发→「双实例跨线程独立使用」；
//   契约→「endianness 固定字节级校验」「schemaId 0x0001 自测块往返」；
//   统计→「Tag 守恒（Serialization 全路径）」。
//
// 缺陷/覆盖缺口登记（比对详设契约 vs 实现，逐条回传 module-implementer / guardian）：
//   DEF-1（低，契约自相矛盾需裁决）详设 §5 失败表「版本头不匹配 |
//          ReadVersionedHeader 返回失败，头部原样可再读」与 §2 API 契约/
//          §4 时序「ReadVersionedHeader → schemaId/version 校验（调用方比对
//          登记表），本叶不做版本转换」矛盾。实现 binser.cpp:121-131 取 §2/§4
//          口径：ReadVersionedHeader 仅对截断（Remaining < 4）返回失败
//          kErrorCoreInvalidParam，从不因 schemaId/version 值不匹配返回失败；
//          头文件注释（binser.hpp:205-207）同口径。行为级按实现口径覆盖
//          （用例「版本不匹配返回路径」）；§5 该行字面口径未实现，回传裁决
//          统一详设口径（BS-5 口径 A 只覆盖 DEBUG 写侧断言，不构成读侧校验）。
//   GAP-1  TakeBuffer 交接分配失败分支（binser.cpp:62-68；契约 binser.hpp:164-165
//          「返回空 BinaryBuffer 且缓冲内容保留，可重试」）无法经公共 API 触发：
//          需 buf_.Size() ≥ 2^48（MemAlloc 确定性失败阈值，macOS overcommit），
//          而写路径 WriteBytes→Vector::Reserve（binser.cpp:32）在缓冲到达该
//          规模前先失败（且该分支本身已被「写分配失败透传」用例覆盖）。失败
//          分支不可达，未覆盖，回传 module-implementer 注记。
//   GAP-2  详设 §5/§8「非 trivially-copyable POD 块拒绝编译（static_assert
//          编译期用例）」：负编译用例需独立 TU（预期编译失败，无法纳入本
//          Catch2 TU）；实现侧守卫已核读（binser.hpp:234-235
//          WritePodBlock / hpp:253-254 ReadPodBlock 均有
//          static_assert(is_trivially_copyable_v)）。正向契约锚点（BinaryBuffer
//          禁拷贝、VersionedHeader 4 字节布局、bool 1 字节）已在本文件
//          static_assert 覆盖。
//   注记-1 ReadPodBlock 空 out span（0 字节请求）在任何 Reader 状态（含空缓冲）
//          返回 kErrorOk（binser.hpp:256-258）——「越界=失败」契约不含 0 字节
//          请求，行为合理；本文件按行为锚点覆盖防回归（空缓冲 Reader 用例）。
//   注记-2 TakeBuffer 返回类型为 BinaryBuffer（详设 §2 原名 OwnedBuffer），系
//          已登记机械改名偏差（binser.hpp:50-53，CLD-DEF-1 待 guardian 工单），
//          语义不变；非新增缺陷。测试仅使用 BinaryBuffer，不触碰 platform 叶
//          可拷贝 OwnedBuffer（防混用）。
//   注记-3 详设 §2 计法 i8..i64/f32/f64 为域记法；base_types 叶整型别名仅
//          冻结 u8..u64（base_types.hpp:37-41），本文件有符号/浮点标量一律
//          直接使用 int8_t..int64_t / float / double（std 标准库），非偏差。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <span>
#include <thread>
#include <type_traits>

#include "core/binser.hpp"

using namespace engine::core;

namespace {

// 测试专用装配参数（Verify 要求 emergency < general，memory.cpp:255；
// test_containers.cpp 同口径）。
constexpr AllocProfile kTestProfile{u64{8} << 20, u64{1} << 20}; // 8MB / 1MB

// GeneralHeapInit 重复 Init 错误码 = internal 占位段 0x0014（memory.cpp:82，
// 与 test_memory.cpp / test_containers.cpp 同口径登记）。
constexpr ErrorCode kExpectInfraErr = 0x0014u;

// heap 就绪辅助：未 Init 则 Init；已 Init（重复 Init 拒绝）视为就绪。
// 幂等，供各用例独立运行（单跑过滤器亦可）。
bool EnsureHeapReady() {
  const Result<void> r = GeneralHeapInit(kTestProfile);
  return r.IsOk() || r.TryUnwrap() == kExpectInfraErr;
}

// MemAlloc 确定性失败阈值口径（macOS overcommit）：≥ 2^48 字节请求必返 nullptr。
constexpr u64 kHugeAlloc = u64{1} << 48;

} // namespace

// ---- 契约编译期锚点（详设 §2/§3/§7，v1-frozen；兼作 GAP-2 正向锚点）----------
static_assert(kErrorCoreInvalidParam == 0x0001'0002u,
              "读失败错误码 = Core 段 InvalidParam（BS-1 口径 A，详设 §9）");
static_assert(sizeof(VersionedHeader) == 4,
              "版本头布局 {u16 schemaId, u16 version} = 4 字节（详设 §7）");
static_assert(sizeof(bool) == 1, "bool 位宽固定 1 字节契约（详设 §8 边界）");
static_assert(!std::is_copy_constructible_v<BinaryBuffer> &&
                  !std::is_copy_assignable_v<BinaryBuffer>,
              "BinaryBuffer 所有权唯一，禁拷贝防双重释放（详设 §3/binser.hpp:62-63）");
static_assert(std::is_nothrow_move_constructible_v<BinaryBuffer>,
              "BinaryBuffer 移动即移交（详设 §3）");
static_assert(!std::is_copy_constructible_v<BinaryReader>,
              "Reader 禁拷贝（binser.hpp:189）");
static_assert(std::is_move_constructible_v<BinaryReader> &&
                  std::is_move_assignable_v<BinaryReader>,
              "Reader 可移动（owned 所有权随移动移交，详设 §3）");
static_assert(kSchemaIdCoreSelfTest == 0x0001u,
              "schemaId 登记表 0x0001 = 本叶自测块保留（详设 §7）");

// =============================================================================
// §8 正常：全标量类型往返（u8..u64 / i8..i64 / f32 / f64 / bool；span 模式 Reader）
// =============================================================================
TEST_CASE("全标量类型往返 span 模式 Reader（详设 §8 正常）") {
  REQUIRE(EnsureHeapReady());
  BinaryWriter w(MemTag::Serialization, 64);
  REQUIRE(w.WriteScalar<u8>(0xA5));
  REQUIRE(w.WriteScalar<u16>(0xBEEF));
  REQUIRE(w.WriteScalar<u32>(0xDEADBEEFu));
  REQUIRE(w.WriteScalar<u64>(0x0123456789ABCDEFull));
  REQUIRE(w.WriteScalar<int8_t>(static_cast<int8_t>(-1)));
  REQUIRE(w.WriteScalar<int16_t>(static_cast<int16_t>(-2)));
  REQUIRE(w.WriteScalar<int32_t>(static_cast<int32_t>(-3)));
  REQUIRE(w.WriteScalar<int64_t>(static_cast<int64_t>(-4)));
  REQUIRE(w.WriteScalar<float>(3.14159f));
  REQUIRE(w.WriteScalar<double>(2.718281828459045));
  REQUIRE(w.WriteScalar<bool>(true));
  REQUIRE(w.WriteScalar<bool>(false));

  BinaryBuffer b = w.TakeBuffer();
  CHECK(b.size == 44); // 1+2+4+8 +1+2+4+8 +4+8 +1+1

  BinaryReader r(std::span<const u8>{b.data, static_cast<size_t>(b.size)});
  u8 v8 = 0; u16 v16 = 0; u32 v32 = 0; u64 v64 = 0;
  int8_t s8 = 0; int16_t s16 = 0; int32_t s32 = 0; int64_t s64 = 0;
  float f32 = 0.0f; double f64 = 0.0; bool bt = false, bf = true;
  REQUIRE(r.ReadScalar<u8>().TryUnwrap(v8) == kErrorOk);
  REQUIRE(r.ReadScalar<u16>().TryUnwrap(v16) == kErrorOk);
  REQUIRE(r.ReadScalar<u32>().TryUnwrap(v32) == kErrorOk);
  REQUIRE(r.ReadScalar<u64>().TryUnwrap(v64) == kErrorOk);
  REQUIRE(r.ReadScalar<int8_t>().TryUnwrap(s8) == kErrorOk);
  REQUIRE(r.ReadScalar<int16_t>().TryUnwrap(s16) == kErrorOk);
  REQUIRE(r.ReadScalar<int32_t>().TryUnwrap(s32) == kErrorOk);
  REQUIRE(r.ReadScalar<int64_t>().TryUnwrap(s64) == kErrorOk);
  REQUIRE(r.ReadScalar<float>().TryUnwrap(f32) == kErrorOk);
  REQUIRE(r.ReadScalar<double>().TryUnwrap(f64) == kErrorOk);
  REQUIRE(r.ReadScalar<bool>().TryUnwrap(bt) == kErrorOk);
  REQUIRE(r.ReadScalar<bool>().TryUnwrap(bf) == kErrorOk);
  CHECK(v8 == 0xA5);
  CHECK(v16 == 0xBEEF);
  CHECK(v32 == 0xDEADBEEFu);
  CHECK(v64 == 0x0123456789ABCDEFull);
  CHECK(s8 == -1);
  CHECK(s16 == -2);
  CHECK(s32 == -3);
  CHECK(s64 == -4);
  CHECK(f32 == 3.14159f);
  CHECK(f64 == 2.718281828459045);
  CHECK(bt == true);
  CHECK(bf == false);
  CHECK(r.Remaining() == 0);
}

// =============================================================================
// §8 正常：POD 块往返（trivially-copyable 结构数组 span；空块边界）
// =============================================================================
TEST_CASE("POD 块往返与空块边界（详设 §8 正常/边界）") {
  REQUIRE(EnsureHeapReady());
  struct Pod {
    u32 a;
    float b;
    u16 c;
  };
  static_assert(std::is_trivially_copyable_v<Pod>, "MEM-R08 正向锚点");

  Pod src[3] = {};
  src[0] = {1u, 1.5f, 10u};
  src[1] = {0xDEADBEEFu, -2.25f, 0xFFFFu};
  src[2] = {7u, 0.0f, 3u};

  BinaryWriter w(MemTag::Serialization, 128);
  REQUIRE(w.WritePodBlock(std::span<const Pod>(src)));
  REQUIRE(w.WritePodBlock(std::span<const Pod>{})); // 空块 = 0 字节请求，成功 no-op
  BinaryBuffer b = w.TakeBuffer();
  CHECK(b.size == sizeof(Pod) * 3); // 空块不计字节

  BinaryReader r(std::span<const u8>{b.data, static_cast<size_t>(b.size)});
  Pod dst[3] = {};
  REQUIRE(r.ReadPodBlock(std::span<Pod>(dst)) == kErrorOk);
  CHECK(std::memcmp(src, dst, sizeof(src)) == 0);
  CHECK(r.Remaining() == 0);
}

// =============================================================================
// §8 正常/§3：TakeBuffer 所有权移交、Writer 缓冲复位复用、空缓冲幂等
// =============================================================================
TEST_CASE("TakeBuffer 所有权移交与 Writer 复位复用（详设 §3/§8 正常）") {
  REQUIRE(EnsureHeapReady());
  BinaryWriter w(MemTag::Serialization); // initial_capacity=0：首写倍增兜底（BS-4 口径 A）
  CHECK(w.TakeBuffer().IsEmpty()); // 空缓冲 TakeBuffer = 空 BinaryBuffer（幂等复位）

  REQUIRE(w.WriteScalar<u32>(0xCAFEBABEu));
  BinaryBuffer b1 = w.TakeBuffer();
  REQUIRE(b1.size == 4);
  CHECK(b1.data != nullptr);
  CHECK(std::memcmp(b1.data, "\xBE\xBA\xFE\xCA", 4) == 0); // LE 拷出（LSB 先行：0xCAFEBABE→BE BA FE CA）
  CHECK(b1.IsEmpty() == false);

  BinaryBuffer b2 = w.TakeBuffer(); // §3：TakeBuffer 后 Writer 缓冲复位 → 再次移交 = 空
  CHECK(b2.IsEmpty());

  REQUIRE(w.WriteScalar<u8>(7)); // 复位后缓冲可复用（保留扩容成果）
  BinaryBuffer b3 = w.TakeBuffer();
  CHECK(b3.size == 1);
  CHECK(b3.data[0] == 7);
}

// =============================================================================
// §8 正常/边界：版本头往返 + 0 版本/最大版本头（schemaId 0x0001 已登记）
// =============================================================================
TEST_CASE("版本头往返与 0/最大 version 边界（详设 §8 正常/边界）") {
  REQUIRE(EnsureHeapReady());
  const u16 versions[] = {0, 1, 0x7FFF, 0xFFFF};
  for (const u16 v : versions) {
    BinaryWriter w(MemTag::Serialization, 16);
    REQUIRE(w.WriteVersionedHeader(kSchemaIdCoreSelfTest, v));
    BinaryBuffer b = w.TakeBuffer();
    CHECK(b.size == 4);
    BinaryReader r(std::move(b)); // owned 模式
    VersionedHeader h{};
    const Result<VersionedHeader> res = r.ReadVersionedHeader();
    REQUIRE(res.IsOk());
    REQUIRE(res.TryUnwrap(h) == kErrorOk);
    CHECK(h.schemaId == kSchemaIdCoreSelfTest);
    CHECK(h.version == v);
    CHECK(r.Remaining() == 0);
  }
}

// =============================================================================
// §8 契约：schemaId 登记表 0x0001 自测块往返（owned 模式 + 头后负载）
// =============================================================================
TEST_CASE("schemaId 0x0001 自测块往返（详设 §8 契约）") {
  REQUIRE(EnsureHeapReady());
  BinaryWriter w(MemTag::Serialization, 32);
  REQUIRE(w.WriteVersionedHeader(kSchemaIdCoreSelfTest, 0x0102));
  REQUIRE(w.WriteScalar<u16>(0xABCD));
  REQUIRE(w.WriteScalar<u32>(0x0000'00FFu));

  BinaryBuffer b = w.TakeBuffer();
  CHECK(b.size == 10);
  BinaryReader r(std::move(b));
  VersionedHeader h{};
  REQUIRE(r.ReadVersionedHeader().TryUnwrap(h) == kErrorOk);
  CHECK(h.schemaId == kSchemaIdCoreSelfTest); // §4：调用方比对登记表
  u16 a = 0; u32 c = 0;
  REQUIRE(r.ReadScalar<u16>().TryUnwrap(a) == kErrorOk);
  REQUIRE(r.ReadScalar<u32>().TryUnwrap(c) == kErrorOk);
  CHECK(a == 0xABCD);
  CHECK(c == 0x0000'00FFu);
  CHECK(r.Remaining() == 0);
}

// =============================================================================
// §8 边界：空缓冲 Reader（Remaining=0、读路径全失败态；空 out span 行为锚点）
// =============================================================================
TEST_CASE("空缓冲 Reader 边界（详设 §8 边界）") {
  REQUIRE(EnsureHeapReady());
  BinaryReader r; // 默认构造 = 空缓冲（binser.hpp:181）
  CHECK(r.Remaining() == 0);
  CHECK(r.ReadScalar<u8>().IsErr());
  VersionedHeader h{};
  CHECK(r.ReadVersionedHeader().TryUnwrap(h) == kErrorCoreInvalidParam);
  u8 out[4] = {};
  CHECK(r.ReadPodBlock(std::span<u8>(out)) == kErrorCoreInvalidParam);
  // 注记-1 行为锚点：0 字节请求不构成越界（binser.hpp:256-258）
  CHECK(r.ReadPodBlock(std::span<u8>{}) == kErrorOk);
}

// =============================================================================
// §8 边界：恰满边界块读（块长 = Remaining 恰满成功；Remaining+1 越界）
// =============================================================================
TEST_CASE("恰满边界块读（详设 §8 边界）") {
  REQUIRE(EnsureHeapReady());
  u8 raw[6];
  for (u8 i = 0; i < 6; ++i) {
    raw[i] = static_cast<u8>(i + 1);
  }
  BinaryReader r(std::span<const u8>{raw});
  CHECK(r.Remaining() == 6);
  u8 out[6] = {};
  REQUIRE(r.ReadPodBlock(std::span<u8>(out)) == kErrorOk); // 恰满：成功
  CHECK(std::memcmp(out, raw, 6) == 0);
  CHECK(r.Remaining() == 0);
  CHECK(r.ReadScalar<u8>().IsErr()); // 恰满后再读 = 越界失败态

  BinaryReader r2{std::span<const u8>{raw}};
  u8 out2[7] = {};
  CHECK(r2.ReadPodBlock(std::span<u8>(out2)) == kErrorCoreInvalidParam); // 超 1 字节
  CHECK(r2.Remaining() == 6); // 游标不动（§5 事务性）
}

// =============================================================================
// §8 边界：bool 位宽固定 1 字节契约（true=0x01 / false=0x00）
// =============================================================================
TEST_CASE("bool 位宽固定 1 字节契约（详设 §8 边界）") {
  REQUIRE(EnsureHeapReady());
  BinaryWriter w(MemTag::Serialization, 16);
  REQUIRE(w.WriteScalar<bool>(true));
  REQUIRE(w.WriteScalar<bool>(false));
  BinaryBuffer b = w.TakeBuffer();
  CHECK(b.size == 2); // 各占 1 字节
  CHECK(b.data[0] == 0x01);
  CHECK(b.data[1] == 0x00);
  BinaryReader r(std::span<const u8>{b.data, 2});
  bool t = false, f = true;
  REQUIRE(r.ReadScalar<bool>().TryUnwrap(t) == kErrorOk);
  REQUIRE(r.ReadScalar<bool>().TryUnwrap(f) == kErrorOk);
  CHECK(t == true);
  CHECK(f == false);
}

// =============================================================================
// §8 异常：读越界事务性——游标不动、失败不留半读态、失败后可继续读（§5）
// =============================================================================
TEST_CASE("读越界事务性游标不动（详设 §5/§8 异常）") {
  REQUIRE(EnsureHeapReady());
  BinaryWriter w(MemTag::Serialization, 16);
  REQUIRE(w.WriteScalar<u8>(0x11));
  REQUIRE(w.WriteScalar<u8>(0x22));
  BinaryBuffer b = w.TakeBuffer();
  BinaryReader r(std::span<const u8>{b.data, static_cast<size_t>(b.size)});
  CHECK(r.Remaining() == 2);

  CHECK(r.ReadScalar<u64>().IsErr()); // 需 8 > 2：越界
  const Result<u64> err = r.ReadScalar<u64>();
  CHECK(err.error == kErrorCoreInvalidParam); // BS-1 口径 A
  CHECK(r.Remaining() == 2); // 游标不动（事务性）

  u8 out[3] = {};
  CHECK(r.ReadPodBlock(std::span<u8>(out)) == kErrorCoreInvalidParam); // 块越界
  CHECK(r.Remaining() == 2); // 失败不留半读态

  u8 v = 0;
  REQUIRE(r.ReadScalar<u8>().TryUnwrap(v) == kErrorOk); // 失败后游标未污染
  CHECK(v == 0x11);
  REQUIRE(r.ReadScalar<u8>().TryUnwrap(v) == kErrorOk);
  CHECK(v == 0x22);
  CHECK(r.Remaining() == 0);
}

// =============================================================================
// §8 异常：写分配失败透传——巨量 Reserve（≥2^48）失败、已写内容完好、可继续写
// =============================================================================
TEST_CASE("写分配失败透传已写内容完好（详设 §5/§8 异常）") {
  REQUIRE(EnsureHeapReady());
  BinaryWriter w(MemTag::Serialization, 64);
  REQUIRE(w.WriteScalar<u16>(0x1234));
  const u8 pad[4] = {1, 2, 3, 4};
  REQUIRE(w.WritePodBlock(std::span<const u8>(pad)));

  // 巨量请求触发 MemAlloc 确定性失败（≥2^48，macOS overcommit 口径）→
  // WriteBytes→Reserve 失败透传 false（§5：不抛异常 API-R04）
  CHECK(w.WritePodBlock(std::span<const u8>(pad, static_cast<size_t>(kHugeAlloc))) == false);

  REQUIRE(w.WriteScalar<u16>(0x5678)); // 失败后可继续写（失败态不粘滞）
  BinaryBuffer b = w.TakeBuffer();
  CHECK(b.size == 8); // 失败请求未计入任何字节（已写内容完好）
  const u8 expect[8] = {0x34, 0x12, 0x01, 0x02, 0x03, 0x04, 0x78, 0x56};
  CHECK(std::memcmp(b.data, expect, 8) == 0);
}

// =============================================================================
// §8 异常：版本不匹配返回路径（实现口径见文件头 DEF-1；截断失败头部可再读）
// =============================================================================
TEST_CASE("版本不匹配返回路径与截断失败头部可再读（详设 §5，DEF-1 口径）") {
  REQUIRE(EnsureHeapReady());
  // 实现口径（binser.cpp:121-131）：ReadVersionedHeader 不校验 schemaId/version
  // 匹配值，成功返回头值，比对归调用方（§2/§4）；§5「不匹配返回失败」字面
  // 口径未实现（矛盾登记 DEF-1）。
  BinaryWriter w(MemTag::Serialization, 16);
  REQUIRE(w.WriteVersionedHeader(kSchemaIdAsset, 0x0007)); // 已登记 0x0002
  BinaryBuffer b = w.TakeBuffer();
  BinaryReader r(std::move(b));
  VersionedHeader h{};
  const Result<VersionedHeader> res = r.ReadVersionedHeader();
  REQUIRE(res.IsOk());
  REQUIRE(res.TryUnwrap(h) == kErrorOk);
  CHECK(h.schemaId == kSchemaIdAsset);
  CHECK(h.version == 0x0007);
  CHECK(h.version != 0x0008); // 调用方侧「不匹配」判定锚点（期望值不符即拒）

  // §5 降级列字面成立的半段：截断失败路径头部原样可再读（游标不动）
  const u8 raw3[3] = {0x01, 0x02, 0x03};
  BinaryReader r3{std::span<const u8>{raw3}};
  CHECK(r3.ReadVersionedHeader().IsErr()); // Remaining 3 < 4
  CHECK(r3.Remaining() == 3);
  u8 v = 0;
  REQUIRE(r3.ReadScalar<u8>().TryUnwrap(v) == kErrorOk);
  CHECK(v == 0x01); // 失败后头部字节原样可读（供诊断）
}

// =============================================================================
// §8 契约：endianness 固定——字节级 LSB 先行校验（标量 + 版本头布局）
// =============================================================================
TEST_CASE("endianness 固定字节级校验（详设 §6/§7/§8 契约）") {
  REQUIRE(EnsureHeapReady());
  BinaryWriter w(MemTag::Serialization, 32);
  REQUIRE(w.WriteScalar<u32>(0x11223344u));
  REQUIRE(w.WriteScalar<u64>(0x0102030405060708ull));
  REQUIRE(w.WriteScalar<int32_t>(-2)); // 0xFFFFFFFE 位型
  REQUIRE(w.WriteScalar<float>(std::bit_cast<float>(0x40490FDBu))); // π 位型直写
  BinaryBuffer b = w.TakeBuffer();
  CHECK(b.size == 20);
  CHECK(b.data != nullptr);
  // LSB 先行 = little-endian（实现为端序无关逐字节循环，binser.hpp:104-109，
  // 大端平台输出比特一致——本用例即「大端平台模拟转换」的等价锚点）
  CHECK(b.data[0] == 0x44);
  CHECK(b.data[1] == 0x33);
  CHECK(b.data[2] == 0x22);
  CHECK(b.data[3] == 0x11);
  CHECK(b.data[4] == 0x08);
  CHECK(b.data[5] == 0x07);
  CHECK(b.data[6] == 0x06);
  CHECK(b.data[7] == 0x05);
  CHECK(b.data[8] == 0x04);
  CHECK(b.data[9] == 0x03);
  CHECK(b.data[10] == 0x02);
  CHECK(b.data[11] == 0x01);
  CHECK(b.data[12] == 0xFE);
  CHECK(b.data[13] == 0xFF);
  CHECK(b.data[14] == 0xFF);
  CHECK(b.data[15] == 0xFF);
  CHECK(b.data[16] == 0xDB);
  CHECK(b.data[17] == 0x0F);
  CHECK(b.data[18] == 0x49);
  CHECK(b.data[19] == 0x40);

  // 版本头布局 {u16 schemaId, u16 version} LE = 4 字节（§7）
  BinaryWriter hw(MemTag::Serialization, 16);
  REQUIRE(hw.WriteVersionedHeader(0x0001, 0x0203));
  BinaryBuffer hb = hw.TakeBuffer();
  CHECK(hb.size == 4);
  CHECK(hb.data[0] == 0x01);
  CHECK(hb.data[1] == 0x00);
  CHECK(hb.data[2] == 0x03);
  CHECK(hb.data[3] == 0x02);
}

// =============================================================================
// §8 并发：双实例跨线程独立使用（无共享状态；steady_clock 10s 截止时间守护）
// =============================================================================
TEST_CASE("双实例跨线程独立使用（详设 §8 并发，截止时间守护）") {
  REQUIRE(EnsureHeapReady());
  std::atomic<bool> ok1{true}, ok2{true};
  std::atomic<bool> done1{false}, done2{false};

  // worker 内禁用 Catch2 断言宏（非主线程）：结果经 atomic 回传主线程判定。
  auto worker = [](std::atomic<bool>& ok, std::atomic<bool>& done, const int seed) {
    bool good = true;
    for (int i = 0; i < 200; ++i) { // 有界循环，无阻塞等待
      const u16 v = static_cast<u16>(seed * 1000 + i);
      BinaryWriter w(MemTag::Serialization, 32); // 每轮独立实例（[Any]）
      if (!w.WriteVersionedHeader(kSchemaIdCoreSelfTest, static_cast<u16>(i)) ||
          !w.WriteScalar<u16>(v) || !w.WriteScalar<u32>(v)) {
        good = false;
        break;
      }
      BinaryBuffer b = w.TakeBuffer();
      if (b.size != 10) {
        good = false;
        break;
      }
      BinaryReader r(std::move(b)); // 每轮独立 owned Reader
      VersionedHeader h{};
      u16 a = 0;
      u32 c = 0;
      if (r.ReadVersionedHeader().TryUnwrap(h) != kErrorOk ||
          h.schemaId != kSchemaIdCoreSelfTest || h.version != static_cast<u16>(i) ||
          r.ReadScalar<u16>().TryUnwrap(a) != kErrorOk || a != v ||
          r.ReadScalar<u32>().TryUnwrap(c) != kErrorOk || c != v || r.Remaining() != 0) {
        good = false;
        break;
      }
    }
    ok.store(good, std::memory_order_release);
    done.store(true, std::memory_order_release);
  };

  std::thread t1(worker, std::ref(ok1), std::ref(done1), 1);
  std::thread t2(worker, std::ref(ok2), std::ref(done2), 2);
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (!done1.load(std::memory_order_acquire) || !done2.load(std::memory_order_acquire)) {
    if (std::chrono::steady_clock::now() > deadline) {
      FAIL("并发用例超时（steady_clock 10s 截止）");
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  t1.join(); // worker 有界，done/超时后必然自行终止，join 立即返回
  t2.join();
  CHECK(ok1.load());
  CHECK(ok2.load());
}

// =============================================================================
// §3：Reader owned 模式所有权与 move 语义（源实例清空、move-assign 释放旧块）
// =============================================================================
TEST_CASE("Reader owned 模式所有权与 move 语义（详设 §3）") {
  REQUIRE(EnsureHeapReady());
  BinaryWriter w(MemTag::Serialization, 16);
  REQUIRE(w.WriteScalar<u16>(0x0F0F));
  REQUIRE(w.WriteScalar<u16>(0x00F0));
  BinaryBuffer b = w.TakeBuffer();
  CHECK(b.size == 4);

  BinaryReader r(std::move(b)); // owned 接管（binser.cpp:79-83）
  CHECK(b.IsEmpty()); // 所有权移交，源 BinaryBuffer 清空
  CHECK(r.Remaining() == 4);

  BinaryReader r2(std::move(r)); // move ctor：所有权随移动移交
  CHECK(r.Remaining() == 0); // 源实例清空
  u16 v = 0;
  REQUIRE(r2.ReadScalar<u16>().TryUnwrap(v) == kErrorOk);
  CHECK(v == 0x0F0F);

  BinaryWriter w2(MemTag::Serialization, 16);
  REQUIRE(w2.WriteScalar<u8>(0x77));
  BinaryReader r3(std::move(w2.TakeBuffer()));
  r2 = std::move(r3); // move-assign：r2 先释放自身 owned 块再接管（binser.cpp:95-112）
  CHECK(r2.Remaining() == 1);
  u8 v8 = 0;
  REQUIRE(r2.ReadScalar<u8>().TryUnwrap(v8) == kErrorOk);
  CHECK(v8 == 0x77);
  CHECK(r.Remaining() == 0); // moved-from 保持空态
}

// =============================================================================
// §8 统计：Writer/Reader/TakeBuffer 全路径销毁后 Serialization Tag 守恒
//（memory 叶 MemQueryStats 联测，delta 口径）
// =============================================================================
TEST_CASE("统计 Tag 守恒 Serialization 全路径（详设 §8 统计）") {
  REQUIRE(EnsureHeapReady());
  const MemStats s0 = MemQueryStats(MemTag::Serialization); // delta 基线
  {
    BinaryWriter w(MemTag::Serialization, 64); // 构造期缓冲（同 Tag）
    REQUIRE(w.WriteScalar<u64>(0xDEADBEEFull));
    {
      BinaryBuffer b = w.TakeBuffer(); // 交接块 MemAlloc（同 Tag，binser.cpp:62）
      CHECK(b.size == 8);
      BinaryReader r(std::move(b)); // owned：析构经 allocator 释放（Tag 守恒）
      u64 v = 0;
      REQUIRE(r.ReadScalar<u64>().TryUnwrap(v) == kErrorOk);
      CHECK(v == 0xDEADBEEFull);
    }
    REQUIRE(w.WriteScalar<u32>(7));
    BinaryBuffer b2 = w.TakeBuffer();
    CHECK(b2.size == 4);
    BinaryBuffer b3 = w.TakeBuffer(); // 空
    REQUIRE(w.WriteScalar<u32>(9));
    BinaryBuffer b4 = w.TakeBuffer();
    CHECK(b4.size == 4);
    {
      BinaryReader r1(std::move(b2));
      BinaryReader r2(std::move(b3));
      BinaryReader r3(std::move(b4));
      CHECK(MemQueryStats(MemTag::Serialization).liveCount > s0.liveCount); // 存续期记账活跃
      r1 = std::move(r2); // move-assign 释放 r1 持有块（守恒中间路径）
      r3 = std::move(r1); // 释放 b4 块
    }
  } // Writer 析构：Vector 缓冲 MemFree（同 Tag）
  const MemStats s1 = MemQueryStats(MemTag::Serialization);
  CHECK(s1.liveCount == s0.liveCount); // 销毁后 Tag 守恒（无泄漏）
  CHECK(s1.liveBytes == s0.liveBytes);
}

// =============================================================================
// DEBUG 断言触发段（BINSER_TEST_ASSERT_TRAP；逐 case 过滤单独运行，见文件头）
// =============================================================================
#if defined(BINSER_TEST_ASSERT_TRAP)

TEST_CASE("trap: WriteVersionedHeader 未登记 schemaId DEBUG 断言（BS-5 口径 A，binser.cpp:44-48）") {
  REQUIRE(EnsureHeapReady());
  BinaryWriter w(MemTag::Serialization, 16);
  (void)w.WriteVersionedHeader(0x7777, 1); // 0x7777 不在登记表 → KASSERT → abort
}

#endif // BINSER_TEST_ASSERT_TRAP
