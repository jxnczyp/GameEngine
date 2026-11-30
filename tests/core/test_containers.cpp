// =============================================================================
// Core/containers 叶子单元测试：Vector / HashMap / String / SparseSet /
// RingBuffer（StringView 为别名随 String 覆盖）（详设
// docs/core/containers_detailed_design.md v1.1 §8 单元测试清单，簇批 core-C，
// 叶 core/containers）
// 契约锚点：详设 §2 对外 API / §3 所有权与指针失效 / §5 失败表 / §6 压测口径 /
//           §8 清单；rules/engine_rules.yaml（MEM-R01 / MEM-R02 / THR-R03 /
//           API-R01 / API-R04）
// 被测头（只读，本文件禁止改动）：include/core/containers.hpp（include 根 =
//           项目根，一律 "core/containers.hpp" 形式）；
// 实现：src/core/containers/containers.cpp（String 非模板部分；六容器模板
//       内联于头文件）。
//
// 编译预期（主会话，g++ 口径；非 header-only，需链接实现与 memory/base_types）：
//   g++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/core/test_containers.cpp \
//     src/core/containers/containers.cpp src/core/memory/memory.cpp \
//     src/core/base_types.cpp -o test_containers
//   （Catch2 v3 amalgamated 自带 main；默认构建不触发任何 trap 断言，可安全
//     一次全量运行。）
//
// DEBUG 断言触发类用例：集中在本文件末尾 #if defined(CONTAINERS_TEST_ASSERT_TRAP)
// 独立编译段（Vector 非法索引、迭代器失效守卫、SparseSet 键域越界、RingBuffer
// 容量 0 构造等会 std::abort()，不能用 Catch2 移除机制表达）。验证方式：单独
// TU + 本叶专属宏、不定义 NDEBUG 编译，逐 case 以名称过滤器单独运行（abort
// 终止进程，与 BASE_TYPES_TEST_ASSERT_TRAP 同惯例）：
//   g++ -std=c++20 -Iinclude -Itests/third_party \
//     -DCONTAINERS_TEST_ASSERT_TRAP tests/third_party/catch_amalgamated.cpp \
//     tests/core/test_containers.cpp src/core/containers/containers.cpp \
//     src/core/memory/memory.cpp src/core/base_types.cpp \
//     -o test_containers_asserts
//   ./test_containers_asserts "trap: <case 名>"
//
// 统计断言口径：Tag 计数器为进程级全局状态——全部采用 MemQueryStats 快照
// delta 断言（终值 = 基线），不依赖绝对零值（test_memory.cpp 同口径）。
//
// 缺陷/覆盖缺口登记（比对详设契约 vs 实现，逐条回传 module-implementer）：
//   DEF-1（高）HashMap 构造期容量未「向上取 2 的幂」：契约 hpp:98「容量构造期
//          必填，向上取 2 的幂」；实现 hpp:281-285 直接 cap_ = initial_capacity。
//          后果：非 2 幂容量下 mask = cap-1 的线性探测环不覆盖全部槽位，
//          ProbeInsert（hpp:317-330，for(;;) 无探查上限）可死循环。确定性复现
//          （整型哈希恒等实现 libc++/libstdc++ 下；未编入本文件防运行悬挂）：
//            HashMap<int,int> m(tag, 10); m.Insert(9); m.Insert(8); m.Insert(25);
//          （25&9==9 → 探测序列 9↔8 永不触及空槽 → 挂死）
//   DEF-2（低）Vector::Reserve「精确容量」口径不符：契约 hpp:73「精确容量预留
//          （§8）」+ 详设 §8 边界「Vector Reserve 精确容量」；实现 Grow
//          （hpp:232）下限 16 且容量只增不减——0 容量起点 Reserve(1..16) 一律
//          落 16。且 Vector 无容量观测接口（v1 只增面未含 Capacity），本文件
//          仅行为级覆盖（预留区间内零再分配、内容保留、指针失效可见）。
//   DEF-3（低）kErrorCoreOutOfMemory = 0x0001'0001 定义宿主越位：错误码分段
//          登记表唯一宿主 = base_types 叶（base_types.hpp:44-48 已登记段不含
//          0x0001 Core 段），containers.hpp:32 自行 inline 定义；hpp:11-13 自注
//          「登记走父详设 §2.2 guardian 闸门」未完成。行为面（失败日志携带
//          该码）已按现值覆盖，登记待裁决。
//   GAP-1  详设 §8 并发-契约「[非并发] 违规检测（DEBUG 线程标注断言，单用例
//          覆盖全部容器基类路径）」：六容器实现零线程标注断言/Owner 跟踪设施
//          （对照 memory 叶 FrameArena owner_ 先例 memory.hpp:109），无注入点，
//          本文件无法覆盖，回传 module-implementer。
//   GAP-2  详设 §8 异常「MEM-R02：Arena 绑定容器跨帧违规断言」：实现无 Arena
//          绑定容器 API，亦无跨帧违规断言，本文件无法覆盖，回传。
//   注记-1 HashMap::Insert 对已存在键也先走负载因子 Rehash 判定（hpp:360 先于
//          exists 检查 hpp:366）——近阈值重复插入触发无谓扩容；非契约违约，
//          性能注记回传。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>

#include "core/containers.hpp"

using namespace engine::core;

namespace {

// 测试专用装配参数（Verify 要求 emergency < general，memory.cpp:255）。
constexpr AllocProfile kTestProfile{u64{8} << 20, u64{1} << 20}; // 8MB / 1MB

// GeneralHeapInit 重复 Init 错误码 = internal 占位段 0x0014（memory.cpp:82，
// 与 test_memory.cpp 同口径登记）。
constexpr ErrorCode kExpectInfraErr = 0x0014u;

// heap 就绪辅助：未 Init 则 Init；已 Init（重复 Init 拒绝）视为就绪。
// 幂等，供各用例独立运行（单跑过滤器亦可）。
bool EnsureHeapReady() {
  const Result<void> r = GeneralHeapInit(kTestProfile);
  return r.IsOk() || r.TryUnwrap() == kExpectInfraErr;
}

} // namespace

// ---- 布局/契约编译期锚点（详设 §2，v1-frozen）--------------------------------
static_assert(kErrorCoreOutOfMemory == 0x0001'0001u,
              "Core 段 OutOfMemory 码（详设 §2 错误码；宿主越位见 DEF-3 登记）");
static_assert(std::is_same_v<StringView, std::string_view>,
              "StringView = 非所有权视图包装（详设 §2/API-R01 当次调用语义）");

// =============================================================================
// §8 正常：Vector 基本增删改查往返 + 密集迭代
// =============================================================================
TEST_CASE("Vector 基本增删改查往返与密集迭代（详设 §8 正常）") {
  REQUIRE(EnsureHeapReady());
  const MemStats s0 = MemQueryStats(MemTag::Asset); // delta 口径
  {
    Vector<int> v(MemTag::Asset, 4); // 容量构造期必填（§4/CTR-3 同构口径）
    CHECK(v.Empty());
    CHECK(v.Size() == 0);
    CHECK(v.Pop() == false); // 空容器 Pop（§8 边界）
    for (int i = 0; i < 9; ++i) {
      REQUIRE(v.Push(i)); // 跨初始容量触发扩容（摊还 O(1)，§6）
    }
    CHECK(v.Size() == 9);
    CHECK_FALSE(v.Empty());
    for (u64 i = 0; i < 9; ++i) {
      CHECK(v[i] == i);
    }
    v[0] = 100; // operator[] 可写
    CHECK(v[0] == 100);
    v[0] = 0;
    // 密集连续迭代（§2 迭代契约）：顺序 + 总和
    u64 n = 0;
    int sum = 0;
    for (int& x : v) {
      sum += x;
      ++n;
    }
    CHECK(n == 9);
    CHECK(sum == 0 + 1 + 2 + 3 + 4 + 5 + 6 + 7 + 8);
    REQUIRE(v.Pop());
    CHECK(v.Size() == 8);
    v.Clear(); // 析构全部元素、保留缓冲（§2）
    CHECK(v.Size() == 0);
    CHECK(v.Empty());
    REQUIRE(v.Push(7)); // Clear 后缓冲可复用
    CHECK(v[0] == 7);
  }
  const MemStats s1 = MemQueryStats(MemTag::Asset);
  CHECK(s1.liveCount == s0.liveCount); // 销毁后 Tag 守恒（§8 统计口径）
  CHECK(s1.liveBytes == s0.liveBytes);
}

// ---- §4 迁移路径：非平凡 T 移动构造迁移（construct_at/move，规避 MEM-R01）----
TEST_CASE("Vector 移动-only 元素扩容迁移路径（详设 §4 扩容时序）") {
  REQUIRE(EnsureHeapReady());
  Vector<std::unique_ptr<int>> v(MemTag::Temp, 2);
  for (int i = 0; i < 6; ++i) {
    REQUIRE(v.Push(std::make_unique<int>(i))); // 触发两轮移动迁移
  }
  CHECK(v.Size() == 6);
  for (u64 i = 0; i < 6; ++i) {
    REQUIRE(v[i] != nullptr);
    CHECK(*v[i] == static_cast<int>(i)); // 迁移后值域保全
  }
  REQUIRE(v.Pop());
  CHECK(v.Size() == 5);
  CHECK(*v[4] == 4);
}

// =============================================================================
// §8 边界：Vector Reserve 精确容量 / 内容保留；§5 异常：扩容失败原缓冲完好
// （DEF-2：「精确容量」实现为下限 16 的向上取整，本例为行为级覆盖，见文件头）
// =============================================================================
TEST_CASE("Vector Reserve 预留边界、内容保留与扩容失败原缓冲完好（详设 §8 边界/§5 异常）") {
  REQUIRE(EnsureHeapReady());
  Vector<int> v(MemTag::Temp, 8);
  for (int i = 0; i < 5; ++i) {
    REQUIRE(v.Push(i));
  }
  int* p0 = v.Data();
  CHECK(v.Reserve(4) == true);  // n ≤ cap：no-op（hpp:266）
  CHECK(v.Data() == p0);
  CHECK(v.Reserve(64) == true); // 向上预留
  CHECK(v.Data() != p0);        // 扩容换块：旧指针失效（§3）
  for (u64 i = 0; i < 5; ++i) {
    CHECK(v[i] == i); // 内容保留
  }
  int* p1 = v.Data();
  for (int i = 5; i < 64; ++i) {
    REQUIRE(v.Push(i));
  }
  CHECK(v.Data() == p1); // 预留区间内零再分配（容量 ≥ 64 行为级验证，DEF-2）

  // §5 异常：扩容失败返回失败态，原缓冲与内容不变，不抛异常（API-R04）
  CHECK(v.Reserve(u64{1} << 46) == false); // 2^48 字节请求 → MemAlloc 确定性失败
  CHECK(v.Size() == 64);
  CHECK(v.Data() == p1); // 原缓冲不变
  for (u64 i = 0; i < 64; ++i) {
    CHECK(v[i] == i); // 原内容不变
  }
}

// =============================================================================
// §8 正常/§2：HashMap Insert/Find/Remove 往返、已存在不覆盖、Find 指针约束
// =============================================================================
TEST_CASE("HashMap 基本往返：Insert/Find/Remove、已存在不覆盖（详设 §8 正常/§2/§3）") {
  REQUIRE(EnsureHeapReady());
  const MemStats s0 = MemQueryStats(MemTag::Renderer);
  {
    HashMap<int, int> m(MemTag::Renderer, 16);
    CHECK(m.Size() == 0);
    CHECK(m.Find(1) == nullptr); // 未找到 nullptr（§2）
    CHECK(m.Remove(1) == false); // 不存在 false（§2）
    REQUIRE(m.Insert(1, 10));
    REQUIRE(m.Insert(2, 20));
    CHECK(m.Size() == 2);
    int* p = m.Find(1);
    REQUIRE(p != nullptr);
    CHECK(*p == 10);
    *p = 11; // Find 指针可写（下次 Insert/Remove/Rehash 前有效，§3）
    CHECK(*m.Find(1) == 11);
    CHECK(m.Insert(1, 99) == false); // 已存在返回 false（§2）
    CHECK(*m.Find(1) == 11);         // 不覆盖
    REQUIRE(m.Remove(1));
    CHECK(m.Find(1) == nullptr);
    CHECK(m.Size() == 1);
    CHECK(m.Remove(1) == false);
    m.Clear(); // 析构全部元素、保留缓冲（§2）
    CHECK(m.Size() == 0);
    CHECK(m.Find(2) == nullptr);
    REQUIRE(m.Insert(3, 30)); // Clear 后可复用
    CHECK(*m.Find(3) == 30);
  }
  const MemStats s1 = MemQueryStats(MemTag::Renderer);
  CHECK(s1.liveCount == s0.liveCount);
  CHECK(s1.liveBytes == s0.liveBytes);
}

// =============================================================================
// §8 边界：HashMap 装载因子 3/4 触发 Rehash（hpp:360 口径：occ+tombs+1 > 3/4 cap）
// =============================================================================
TEST_CASE("HashMap 装载因子 3/4 触发 Rehash 边界（详设 §8 边界）") {
  REQUIRE(EnsureHeapReady());
  HashMap<int, int> m(MemTag::Temp, 16); // cap 16：第 13 次 Insert 触发内部 Rehash
  for (int k = 0; k < 12; ++k) {
    REQUIRE(m.Insert(k, k * 10));
  }
  CHECK(m.Size() == 12);
  for (int k = 0; k < 12; ++k) {
    int* p = m.Find(k);
    REQUIRE(p != nullptr);
    CHECK(*p == k * 10);
  }
  REQUIRE(m.Insert(100, 1000)); // 第 13 次 → 触发 Rehash
  CHECK(m.Size() == 13);
  for (int k = 0; k < 12; ++k) {
    int* p = m.Find(k);
    REQUIRE(p != nullptr);
    CHECK(*p == k * 10); // Rehash 后旧值域保全
  }
  CHECK(*m.Find(100) == 1000);
  for (int k = 200; k < 260; ++k) { // 持续多轮越过阈值
    REQUIRE(m.Insert(k, k));
  }
  CHECK(m.Size() == 73);
  for (int k = 200; k < 260; ++k) {
    int* p = m.Find(k);
    REQUIRE(p != nullptr);
    CHECK(*p == k);
  }
}

// =============================================================================
// §5 异常：Rehash 先分配新表再迁移（失败原表完好）+ 显式 Rehash + 容量下限
// =============================================================================
TEST_CASE("HashMap Rehash 显式扩容、失败回滚原表完好（详设 §5/§8 异常）") {
  REQUIRE(EnsureHeapReady());
  HashMap<int, int> m(MemTag::Temp, 8);
  for (int k = 0; k < 6; ++k) {
    REQUIRE(m.Insert(k, k + 1));
  }
  REQUIRE(m.Rehash(64)); // 显式扩容
  for (int k = 0; k < 6; ++k) {
    int* p = m.Find(k);
    REQUIRE(p != nullptr);
    CHECK(*p == k + 1);
  }
  CHECK(m.Rehash(4) == true); // 请求容量低于现存量：下限=现存量向上取幂（hpp:105）
  for (int k = 0; k < 6; ++k) {
    CHECK(m.Find(k) != nullptr);
  }
  // §5：Rehash 中途失败 → 原表完好（先分配新表再迁移，hpp:336-340）
  CHECK(m.Rehash(u64{1} << 45) == false); // 巨表（≈2^48.6 字节）分配失败
  CHECK(m.Size() == 6);
  for (int k = 0; k < 6; ++k) {
    int* p = m.Find(k);
    REQUIRE(p != nullptr);
    CHECK(*p == k + 1); // 原表完好
  }
  REQUIRE(m.Insert(6, 7)); // 失败后仍可继续写入
  CHECK(*m.Find(6) == 7);
}

// ---- CTR-1 占位（线性探测+墓碑）：Remove 后重插与墓碑穿越查找 ------------------
TEST_CASE("HashMap 墓碑探测：Remove 后重插与穿越查找（详设 §8 正常，CTR-1 占位）") {
  REQUIRE(EnsureHeapReady());
  HashMap<int, int> m(MemTag::Temp, 16);
  for (int k = 0; k < 10; ++k) {
    REQUIRE(m.Insert(k, k));
  }
  REQUIRE(m.Remove(2));
  REQUIRE(m.Remove(5));
  REQUIRE(m.Remove(7));
  CHECK(m.Size() == 7);
  CHECK(m.Find(2) == nullptr);
  CHECK(m.Find(5) == nullptr);
  CHECK(m.Find(7) == nullptr);
  for (int k : {0, 1, 3, 4, 6, 8, 9}) { // 墓碑不影响存活键查找
    int* p = m.Find(k);
    REQUIRE(p != nullptr);
    CHECK(*p == k);
  }
  REQUIRE(m.Insert(102, 1)); // 重插键（可能复用墓碑槽，hpp:367-368）
  REQUIRE(m.Insert(105, 1));
  REQUIRE(m.Insert(107, 1));
  CHECK(m.Size() == 10);
  CHECK(*m.Find(102) == 1);
  CHECK(*m.Find(105) == 1);
  CHECK(*m.Find(107) == 1);
  CHECK(m.Find(2) == nullptr); // 已移除旧键持续不可见
}

// =============================================================================
// §8 正常：String / StringView 往返（Assign/Append/Clear/拷贝/移动）+ §5 失败
// =============================================================================
TEST_CASE("String/StringView 往返与失败路径原内容不变（详设 §8 正常/§5 异常）") {
  REQUIRE(EnsureHeapReady());
  const MemStats s0 = MemQueryStats(MemTag::String);
  {
    String s(MemTag::String, 8);
    CHECK(s.Empty());
    CHECK(s.Size() == 0);
    CHECK(s.CStr()[0] == '\0'); // 空态始终 NUL 结尾（hpp:138）
    REQUIRE(s.Assign("hello"));
    CHECK(s.Size() == 5); // 不含 NUL（hpp:140）
    CHECK(s.View() == StringView("hello"));
    CHECK(std::strlen(s.CStr()) == 5);
    REQUIRE(s.Append(" world"));
    CHECK(s.Size() == 11);
    CHECK(s.View() == "hello world");
    s.Clear(); // 清空保留缓冲（hpp:137）
    CHECK(s.Size() == 0);
    CHECK(s.View().empty());
    REQUIRE(s.Assign("alpha"));
    String c(s); // 深拷贝值语义（hpp:130）
    REQUIRE(c.Assign("beta"));
    CHECK(s.View() == "alpha"); // 拷贝独立
    CHECK(c.View() == "beta");
    String m(std::move(s)); // 移动构造（noexcept）
    CHECK(m.View() == "alpha");
    String m2(MemTag::String, 4);
    m2 = std::move(m); // 移动赋值
    CHECK(m2.View() == "alpha");
    CHECK(m.Empty()); // 移出源置空

    // §5：扩容失败 false 原内容不变（API-R04 不抛异常）
    // 借用真实指针构造超长 view 触发 ReserveFor 失败（当次调用语义，不解引用）。
    static char kDummy[4] = "XYZ";
    const StringView huge(kDummy, u64{1} << 48); // ≥2^48 字节请求确定性 MemAlloc NULL
    String g(MemTag::String, 4);
    REQUIRE(g.Assign("keep"));
    CHECK(g.Append(huge) == false);
    CHECK(g.View() == "keep"); // 原内容不变
    CHECK(g.Assign(huge) == false);
    CHECK(g.View() == "keep");
  }
  const MemStats s1 = MemQueryStats(MemTag::String);
  CHECK(s1.liveCount == s0.liveCount);
  CHECK(s1.liveBytes == s0.liveBytes);
}

// =============================================================================
// §8 正常：SparseSet Add/Remove/Contains O(1) 往返 + swap-remove 索引修正
// （CTR-4 占位 A：swap-remove 破坏 dense 顺序，hpp:167）
// =============================================================================
TEST_CASE("SparseSet 往返与 swap-remove 双向索引修正（详设 §8 正常/§3 布局）") {
  REQUIRE(EnsureHeapReady());
  const MemStats s0 = MemQueryStats(MemTag::Navigation);
  {
    SparseSet<u32> s(MemTag::Navigation, 8);
    CHECK(s.Size() == 0);
    CHECK(s.Contains(1) == false);
    CHECK(s.Remove(1) == false); // 不存在 false（§2）
    for (u32 k = 1; k <= 8; ++k) {
      REQUIRE(s.Add(k * 10));
    }
    CHECK(s.Size() == 8);
    CHECK(s.Contains(10));
    CHECK(s.Contains(50));
    CHECK(s.Contains(80));
    CHECK(s.Add(50) == false); // 已含 false（§2）
    REQUIRE(s.Remove(50));     // 中段 swap-remove：尾元素 80 补位（hpp:475-480）
    CHECK(s.Size() == 7);
    CHECK_FALSE(s.Contains(50));
    CHECK(s.Contains(80)); // 被换位的尾元素仍可查（sparse/reverse 双向修正）
    u64 n = 0;
    u64 sum = 0;
    for (u32& x : s) { // 密集连续迭代（§2/§6）
      sum += x;
      ++n;
    }
    CHECK(n == 7);
    CHECK(sum == 10 + 20 + 30 + 40 + 60 + 70 + 80);
    REQUIRE(s.Remove(80)); // 尾元素移除
    CHECK(s.Size() == 6);
    CHECK_FALSE(s.Contains(80));
    s.Clear();
    CHECK(s.Size() == 0);
    for (u32 k = 1; k <= 8; ++k) {
      CHECK_FALSE(s.Contains(k * 10));
    }
    REQUIRE(s.Add(10)); // Clear 后可复用
    CHECK(s.Size() == 1);
    CHECK(s.Contains(10));
  }
  const MemStats s1 = MemQueryStats(MemTag::Navigation);
  CHECK(s1.liveCount == s0.liveCount);
  CHECK(s1.liveBytes == s0.liveBytes);
}

// =============================================================================
// §6 压测口径：SparseSet 密集性不变量（随机 Add/Remove 后 dense 无洞、无重复）
// =============================================================================
TEST_CASE("SparseSet 密集性不变量随机 Add/Remove 压测（详设 §6/§8）") {
  REQUIRE(EnsureHeapReady());
  const MemStats s0 = MemQueryStats(MemTag::ECS);
  {
    SparseSet<u32> s(MemTag::ECS, 16);
    constexpr u32 kKeys = 512;
    constexpr int kOps = 100000;
    bool present[kKeys] = {};
    u64 live = 0;
    u64 sum = 0;
    u64 mismatch = 0; // 聚合断言（10^5 量级逐次 CHECK 不可行，口径见 Catch2 用例名）
    u64 rng = 0x9E3779B97F4A7C15ull;
    auto next = [&rng]() {
      rng ^= rng << 13;
      rng ^= rng >> 7;
      rng ^= rng << 17;
      return rng;
    };
    for (int op = 0; op < kOps; ++op) {
      const u32 key = static_cast<u32>(next() % kKeys);
      if (next() & 1) {
        const bool want = !present[key];
        if (s.Add(key) != want) {
          ++mismatch; // Add 返回值 =「原不含」（§2 已含 false / §5 失败 false）
        }
        if (!present[key] && s.Contains(key)) {
          present[key] = true;
          ++live;
          sum += key;
        }
      } else {
        const bool want = present[key];
        if (s.Remove(key) != want) {
          ++mismatch;
        }
        if (present[key] && !s.Contains(key)) {
          present[key] = false;
          --live;
          sum -= key;
        }
      }
    }
    CHECK(mismatch == 0);        // 全程 Add/Remove 返回值与账本一致（O(1) 路径，§6）
    CHECK(s.Size() == live);
    // 密集无洞 + 无重复：迭代恰遇全部存活键各一次（父 §8 不变量）
    bool seen[kKeys] = {};
    u64 n = 0;
    u64 isum = 0;
    for (u32& x : s) {
      if (seen[x]) {
        ++mismatch; // 重复出现 = dense 有洞/账本错位
      }
      seen[x] = true;
      ++n;
      isum += x;
    }
    CHECK(mismatch == 0);
    CHECK(n == live);
    CHECK(isum == sum);
    for (u32 k = 0; k < kKeys; ++k) { // Contains 全量与账本一致
      if (s.Contains(k) != present[k]) {
        ++mismatch;
      }
    }
    CHECK(mismatch == 0);
  }
  const MemStats s1 = MemQueryStats(MemTag::ECS);
  CHECK(s1.liveCount == s0.liveCount); // 压测后 Tag 守恒（§6 压测验收）
  CHECK(s1.liveBytes == s0.liveBytes);
}

// =============================================================================
// §8 正常/边界：RingBuffer 环绕回卷 FIFO + 满载两路径（CTR-3 落定 A）
// =============================================================================
TEST_CASE("RingBuffer 环绕回卷 FIFO 与满载 Push 默认拒绝（详设 §8 正常/边界，CTR-3）") {
  REQUIRE(EnsureHeapReady());
  const MemStats s0 = MemQueryStats(MemTag::Audio);
  {
    RingBuffer<int> rb(MemTag::Audio, 4);
    CHECK(rb.Capacity() == 4);
    CHECK(rb.Size() == 0);
    CHECK(rb.Peek() == nullptr); // 空容器 Peek（§8 边界）
    CHECK(rb.Pop() == false);    // 空容器 Pop（§8 边界）
    for (int i = 1; i <= 4; ++i) {
      REQUIRE(rb.Push(i)); // 1..4 满载
    }
    CHECK(rb.Size() == 4);
    REQUIRE(rb.Peek() != nullptr);
    CHECK(*rb.Peek() == 1);
    CHECK(rb.Push(5) == false); // 满载默认拒绝（CTR-3 落定 A，§2/§5）
    CHECK(rb.Size() == 4);
    REQUIRE(rb.Peek() != nullptr);
    CHECK(*rb.Peek() == 1); // 拒绝路径内容不变
    REQUIRE(rb.Pop());
    REQUIRE(rb.Pop());         // 弹出 1,2 → head 环绕推进
    REQUIRE(rb.Push(5));
    REQUIRE(rb.Push(6)); // 环绕回卷写入槽 0,1（§8 环绕用例）
    CHECK(rb.Size() == 4);
    const int expect[] = {3, 4, 5, 6}; // FIFO 序
    for (int e : expect) {
      REQUIRE(rb.Peek() != nullptr);
      CHECK(*rb.Peek() == e);
      REQUIRE(rb.Pop());
    }
    CHECK(rb.Peek() == nullptr);
    CHECK(rb.Pop() == false);
  }
  const MemStats s1 = MemQueryStats(MemTag::Audio);
  CHECK(s1.liveCount == s0.liveCount);
  CHECK(s1.liveBytes == s0.liveBytes);
}

// ---- CTR-3 显式覆盖变体：满载驱逐最旧并返回被驱逐元素；未满返回 T{} ----------
TEST_CASE("RingBuffer PushOverwrite 显式覆盖语义（详设 §2/§8，CTR-3/CHN-3 同构）") {
  REQUIRE(EnsureHeapReady());
  RingBuffer<std::string> rb(MemTag::Temp, 3);
  REQUIRE(rb.Push("a"));
  REQUIRE(rb.Push("b"));
  REQUIRE(rb.Push("c"));
  const std::string evicted = rb.PushOverwrite("d"); // 满载：驱逐最旧 a
  CHECK(evicted == "a");                             // 返回被驱逐元素（§2 签名级）
  CHECK(rb.Size() == 3);
  REQUIRE(rb.Peek() != nullptr);
  CHECK(*rb.Peek() == "b"); // 队列序推进为 b,c,d
  REQUIRE(rb.Pop());
  REQUIRE(rb.Pop()); // 弹出 b,c
  CHECK(rb.Size() == 1);
  const std::string none = rb.PushOverwrite("e"); // 未满：无驱逐语义
  CHECK(none.empty());                            // 返回 T{}（hpp:200/524）
  CHECK(rb.Size() == 2);
  REQUIRE(rb.Peek() != nullptr);
  CHECK(*rb.Peek() == "d");
  REQUIRE(rb.Pop());
  REQUIRE(rb.Peek() != nullptr);
  CHECK(*rb.Peek() == "e");
  REQUIRE(rb.Pop());
  CHECK(rb.Peek() == nullptr);
}

// =============================================================================
// §5 降级列：六容器构造期分配失败降级 0 容量（不抛异常，API-R04）
// =============================================================================
TEST_CASE("六容器构造期分配失败降级 0 容量（详设 §5 降级/API-R04）") {
  REQUIRE(EnsureHeapReady());
  // Vector：降级 0 容量，首次 Push 懒扩容（hpp:221）
  Vector<int> v(MemTag::Temp, u64{1} << 46); // 2^48 字节请求 → 确定性失败降级
  CHECK(v.Size() == 0);
  REQUIRE(v.Push(42));
  CHECK(v[0] == 42);
  // HashMap：降级后首次 Insert 建表（hpp:359）
  HashMap<int, int> m(MemTag::Temp, u64{1} << 45); // 表字节 ≈2^48.6 → 确定性失败降级
  CHECK(m.Size() == 0);
  REQUIRE(m.Insert(1, 1));
  CHECK(*m.Find(1) == 1);
  // String：降级空串，CStr 空态可用（cpp:20-25）
  String s(MemTag::Temp, u64{1} << 48); // ≥2^48 字节请求 → 确定性失败降级
  CHECK(s.CStr()[0] == '\0');
  REQUIRE(s.Assign("ok"));
  CHECK(s.View() == "ok");
  // SparseSet：懒扩容兜底（hpp:405）
  SparseSet<u32> sp(MemTag::Temp, u64{1} << 45); // dense/sparse ≈2^47 字节 → 确定性失败降级
  CHECK(sp.Size() == 0);
  REQUIRE(sp.Add(7));
  CHECK(sp.Contains(7));
  // RingBuffer：降级 0 容量 → 入队恒失败态（hpp:525），Pop 空态 false
  RingBuffer<int> rb(MemTag::Temp, u64{1} << 45); // 槽字节 ≈2^47 → 确定性失败降级
  CHECK(rb.Capacity() == 0);
  CHECK(rb.Push(1) == false);
  CHECK(rb.PushOverwrite(1) == 0); // T{} 返回，值丢弃（文档化降级口径）
  CHECK(rb.Pop() == false);
}

// =============================================================================
// §8 统计：全容器销毁后 Tag 守恒（memory 叶 MemQueryStats 联测，逐 Tag delta）
// =============================================================================
TEST_CASE("统计：全容器销毁后 Tag 守恒（详设 §8 统计，MemQueryStats 联测）") {
  REQUIRE(EnsureHeapReady());
  const MemStats a0 = MemQueryStats(MemTag::Asset);
  const MemStats p0 = MemQueryStats(MemTag::Physics);
  const MemStats st0 = MemQueryStats(MemTag::String);
  const MemStats n0 = MemQueryStats(MemTag::Navigation);
  const MemStats au0 = MemQueryStats(MemTag::Audio);
  {
    Vector<int> v(MemTag::Asset, 16);
    for (int i = 0; i < 100; ++i) {
      REQUIRE(v.Push(i));
    }
    HashMap<int, int> m(MemTag::Physics, 16);
    for (int k = 0; k < 100; ++k) {
      REQUIRE(m.Insert(k, k));
    }
    String s(MemTag::String, 16);
    REQUIRE(s.Assign("conservation"));
    SparseSet<u32> sp(MemTag::Navigation, 16);
    for (u32 k = 0; k < 100; ++k) {
      REQUIRE(sp.Add(k));
    }
    RingBuffer<int> rb(MemTag::Audio, 32);
    for (int i = 0; i < 32; ++i) {
      REQUIRE(rb.Push(i));
    }
    CHECK(MemQueryStats(MemTag::Asset).liveCount > a0.liveCount); // 存续期记账活跃
  }
  // 全部销毁后逐 Tag 回到基线（Tag 守恒，无泄漏）
  const MemStats a1 = MemQueryStats(MemTag::Asset);
  CHECK(a1.liveCount == a0.liveCount);
  CHECK(a1.liveBytes == a0.liveBytes);
  const MemStats p1 = MemQueryStats(MemTag::Physics);
  CHECK(p1.liveCount == p0.liveCount);
  CHECK(p1.liveBytes == p0.liveBytes);
  const MemStats st1 = MemQueryStats(MemTag::String);
  CHECK(st1.liveCount == st0.liveCount);
  CHECK(st1.liveBytes == st0.liveBytes);
  const MemStats n1 = MemQueryStats(MemTag::Navigation);
  CHECK(n1.liveCount == n0.liveCount);
  CHECK(n1.liveBytes == n0.liveBytes);
  const MemStats au1 = MemQueryStats(MemTag::Audio);
  CHECK(au1.liveCount == au0.liveCount);
  CHECK(au1.liveBytes == au0.liveBytes);
}

// =============================================================================
// DEBUG 断言触发段（CONTAINERS_TEST_ASSERT_TRAP；逐 case 过滤单独运行，见文件头）
// =============================================================================
#if defined(CONTAINERS_TEST_ASSERT_TRAP)

TEST_CASE("trap: Vector 非法索引 operator[] DEBUG 断言（详设 §5/§8 异常，hpp:276）") {
  REQUIRE(EnsureHeapReady());
  Vector<int> v(MemTag::Temp, 4);
  REQUIRE(v.Push(1));
  (void)v[1]; // index == size_ → KASSERT → abort
}

TEST_CASE("trap: Vector 迭代器失效守卫——扩容后解引用（详设 §3/§8 异常，hpp:46）") {
  REQUIRE(EnsureHeapReady());
  Vector<int> v(MemTag::Temp, 4);
  for (int i = 0; i < 4; ++i) {
    REQUIRE(v.Push(i));
  }
  auto it = v.begin();
  REQUIRE(v.Push(99)); // 触发 Grow → mutations_++（hpp:247）
  (void)*it;           // epoch 失配 → KASSERT → abort
}

TEST_CASE("trap: Vector 迭代器失效守卫——Clear 后解引用（详设 §3/§8 异常，hpp:271）") {
  REQUIRE(EnsureHeapReady());
  Vector<int> v(MemTag::Temp, 4);
  REQUIRE(v.Push(1));
  auto it = v.begin();
  v.Clear(); // mutations_++（hpp:271）
  (void)*it; // → KASSERT → abort
}

TEST_CASE("trap: SparseSet 迭代器失效守卫——Remove 结构变更后解引用（详设 §3/§8，hpp:482）") {
  REQUIRE(EnsureHeapReady());
  SparseSet<u32> s(MemTag::Temp, 4);
  for (u32 i = 0; i < 4; ++i) {
    REQUIRE(s.Add(i));
  }
  auto it = s.begin();
  REQUIRE(s.Remove(0)); // ++mutations_（hpp:482）
  (void)*it;            // → KASSERT → abort
}

TEST_CASE("trap: SparseSet 键域越界 ≥2^32-1 DEBUG 断言（详设 §3 布局上限，hpp:457）") {
  REQUIRE(EnsureHeapReady());
  SparseSet<u32> s(MemTag::Temp, 4);
  (void)s.Add(0xFFFFFFFFu); // key ≥ kSparseNull → KASSERT → abort
}

TEST_CASE("trap: RingBuffer 容量 0 构造 DEBUG 断言（CTR-3 容量构造期必填，hpp:502）") {
  REQUIRE(EnsureHeapReady());
  RingBuffer<int> rb(MemTag::Temp, 0); // KASSERT capacity ≥ 1 → abort
}

#endif // CONTAINERS_TEST_ASSERT_TRAP
