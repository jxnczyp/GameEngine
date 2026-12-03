// =============================================================================
// Asset/migrator 叶（AS-7 迁移器链）· 单元测试
// 依据：docs/asset/migrator_detailed_design.md（v1.0，冻结落卷 2026-11-29 批次 3，
//       sha256 前 16 位 05dcb7ffafa78eed）§8 单元测试清单（权威，逐条覆盖）
// 被测面（只读禁改）：include/asset/migrator.hpp 公共契约 + src/asset/migrator.cpp
//       实现（D1 schema 常量经 persistence.hpp 承接；D2 进程级单例注册表；
//       D3 逐次调用内建 1MiB FrameArena scratch；D4 注册拒绝 = kErrorAssetInvalidParam；
//       D5 内置迁移器空表）
// harness 风格：同构 tests/asset/test_persistence.cpp（Catch2 amalgamated 自带 main /
//       "asset_mig tNN" 命名 / 用例 ↔ §8 清单映射头注 / 4 空格缩进 / steady_clock
//       截止纪律）
// 替身 TU 口径：无——真值 TU 入链（src/asset/migrator.cpp + src/asset/guid.cpp +
//       core 全量；OwnedBuffer/MemAlloc/FrameArena 经 platform/memory 真值；
//       派发注记：guid.cpp/platform.cpp 自动入链）；零替身段。
//
// ============================ 运行口径声明（强制） ===========================
// 1. Catch2 v3 默认执行序为随机序（已知陷阱 #10）：本 TU 全部用例自持状态
//    （每用例以 MigratorRegistryFresh() 收口注册表进程级单例，零跨用例依赖、
//    零声明序耦合），整进程与 --per-case 两种运行模式均成立，无需 --order decl。
// 2. 线程身份：migrator 叶注册面 [Game]/执行面 [IO] 均无 DEBUG 线程身份断言
//    （零 FileSystem 原语触碰），测试主线程无需 MarkCurrentThreadAsIO 登记；
//    并发用例 worker 以有界轮数 + join + steady_clock 截止超时置失败标志收束。
// 3. 时间限制（强制）：全部执行经 tools/run_test.sh 限时；任何轮询/并发循环
//    一律 steady_clock 截止时间退出（超时置失败标志），无无限阻塞等待；
//    任何 TIMEOUT 视为测试失败：
//      tools/run_test.sh build/bin/test_migrator             # 整进程 60s
//      tools/run_test.sh build/bin/test_migrator --per-case  # 逐用例 30s
// 4. 压力分档（已知陷阱 #14）：[stress] 用例迭代规模 = 文件内常量 kStressScale
//    / kStressBytes（调试档千级迭代 + 8MB 缓冲），-DSTRESS_FULL 切全量档
//    （10 万级迭代 + 1GB 缓冲）；快闸门跑调试档，终局全闸门 -DSTRESS_FULL 全量。
// 5. 合成档口径（口径-1，见缺陷/口径登记）：AS-9 四格式 vCurrent==1（persistence.hpp
//    逐字）+ 注册拒绝 toVer>vCurrent ⇒ 最大可注册链长 = 1。本 TU 全部链执行用例
//    以 fromVer=0 合成级（(schemaId,0)→(schemaId,1)，注册/执行路径零特例——实现
//    无 fromVer≥1 校验）承接引擎行为面；多级序列/跳级缺中形态 SKIP（口径-1）。
//
// ============================ 编译命令（主会话执行） =========================
// 真值闭包（migrator.cpp + guid.cpp + core 全量；零 persistence.cpp——本 TU 与
// migrator.cpp 均零引用其非内联符号）：
//   mkdir -p build/bin
//   clang++ -std=c++20 -Iinclude -Itests/third_party -pthread \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_migrator.cpp \
//     src/asset/migrator.cpp src/asset/guid.cpp \
//     src/core/*.cpp src/core/*/*.cpp \
//     -o build/bin/test_migrator
// trap 变体（DEBUG 断言触发段，单独 TU 编译 + 逐用例名过滤运行，期望 SIGABRT
// 退出码 134 / 信号 -6 = 通过；默认构建不编译本段）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -pthread \
//     -DASSET_MIGRATOR_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_migrator.cpp \
//     src/asset/migrator.cpp src/asset/guid.cpp \
//     src/core/*.cpp src/core/*/*.cpp \
//     -o build/bin/test_migrator_trap
// 全量压力档（终局全闸门）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -pthread -DSTRESS_FULL ...（同上）
// 闸门（主会话执行，禁本 agent 自行运行）：
//   python3 tools/gate.py fast asset/migrator   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full asset/migrator   # 全闸门：DEBUG+RELEASE+trap 三态
//
// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常① 多级链逐级不跳步/中间产物序列 → SKIP-1（vCurrent==1 不可构造；t03 以
//        fromVer=0 合成单级链承接逐级执行面：fn 恰一次调用 + 输入精确 + 输出正确）
//        ；整链幂等 → t04（双跑逐字节一致 + f∘f 幂等双口径）；重复加载同 Record
//        不二次迁移（version 直通，跨 AS-2 集成断言）→ t02（fn 零调用 + 指针等价）
//        ；内置迁移器四格式逐级回归 → SKIP-2（内置集空表【D5】；t09 行为锚定）
// 正常② 链缺失两形态 → SKIP-1（跳级缺中形态不可构造）+ t07（起点缺/未知 schema/
//        fromVer 超 vCurrent 三形态 → MigratorMissing）→ Failed{0x0005'0007}；
//        GetFailure 原因链 → SKIP-3（core::Result 无消息域，集成期承接）
//        + 依赖传播链最深失败码 → t08（fn 返回 CorruptData → 0x0005'0008）
// 边界① fromVer==vCurrent 直通零拷贝 → t02（指针等价 + 空缓冲直通）
// 边界② 单级链 → t03
// 边界③ 注册表幂等覆盖（同 (schemaId,fromVer) 旧项替换）→ t05（新 fn 生效）
// 边界④ 链位图重推导一致性 → t09（注册/重注册/跨 schema 独立/冻结后只读查询/
//        Shutdown 清空回退）
// 异常②③ 链完整执行失败（结构非法注入）→ Failed{0x0005'0008} → t10（AS-9 合成
//        ktex v1 布局 + magic 非法注入）；两类失败码显式区分 → t08
// 异常-注册 跳级拒绝/toVer 超 vCurrent/未知 schema/空 fn → t06（全部
//        kErrorAssetInvalidParam【D4】）
// 并发① 不同键多 IO 线程并发迁移（注册表只读并发安全）→ t11（[stress]，冻结后
//        双 schema 键 + 直通并发，TSAN 归全闸门）
// 并发② 同键并发执行正确性 → t11（同键多线程并发执行结果一致；在途去重 = AS-2
//        职责 → SKIP-4）
// 并发③ AS-9 asset_formats.h 合成 v1/v2/v3 数据 → SKIP-1（vCurrent==1）+ t10
//        （ktex v1 布局合成闭环承接）
// 性能① 1GB 级链回归基准 → t12（[stress] 全量档 1GB 单级链 + 整链幂等双跑断言；
//        v1→v3 链形态 SKIP-1）+ 直通 O(1) 探针 → t12（指针等价 + 耗时探针）
// 集成 → SKIP-5（AS-3 [IO] 调用位时序/AS-2 version 来源/Scene §8 口径比对归
//        集成期；本 TU 承接：直通执行位 t02、错误码发布契约 t01/t07/t08）
// 合规 → 口径-6（静态扫描归主会话闸门；本 TU 行为级承接：输出 Tag=Asset 契约
//        t03 + trap 段 Tag 违例、注册跳级结构拒绝 t06、失败具名非静默 t07/t08）
//
// ================== 缺陷/口径登记（比对设计契约 vs 实现） ====================
// 口径-1（高·契约可执行性矛盾·登记回传主会话裁决）：详设 §8「多级链 v1→v2→v3
//   逐级不跳步/中间产物序列」「跳级缺中间级」「1GB 级 v1→v3 链基准」与 AS-9 现状
//   矛盾：persistence.hpp:55-58 四格式 kXxxVersionCurrent==1（逐字）+ 注册拒绝
//   to_ver>vCurrent（migrator.cpp:304）⇒ 任意格式最大可注册链长 = 1。头 D5 注记
//   「v1→v3 合成用例走外部注册路径」在 vCurrent==1 下不可兑现（外部注册同样被
//   :304 拒绝）。定性：跨叶契约矛盾（详设 §8 假设 AS-9 版本级演进），非 migrator.cpp
//   编码缺陷（实现按 §2 注册拒绝契约正确拒绝）。返修方向：①AS-9 vCurrent 演进
//   （≥3）后补测；或②主会话裁决 fromVer=0 合成档口径（本 TU 采用——实现无
//   fromVer≥1 校验，注册/执行/位图/诊断全路径零特例）。SKIP-1：多级序列断言/
//   跳级缺中间级形态/v1→v3 基准链形态。
// 口径-2（D5 锚定）：内置迁移器 = 空表（A-ARB-5 方案 B，vCurrent==1 无可落级）；
//   SKIP-2 四格式逐级回归不可构造；t09 行为锚定（Init 后 ChainCovered(x,1)==true
//   四格式直通 / ChainCovered(x,0)==false 空内置集）。
// 口径-3（集成期）：§8 异常②「Failed 经 GetFailure 原因链可查 + 依赖传播链保留
//   最深失败码」——core::Result v1-frozen 无消息域（base_types.hpp Result 布局
//   {ErrorCode; T}），MakeErr ctx 仅日志通道承载（migrator.cpp:484-489 已格式化
//   深层码进 ctx 文本）；GetFailure 原因链 = AS-2 发布契约集成期承接。SKIP-3。
//   本 TU 承接：fn 返回 CorruptData → 链返回 0x0005'0008（t08）+ 两类失败码区分。
// 口径-4（集成期）：§8 并发「同 Guid 在途去重（零同键并发执行）」= AS-2 装配
//   注册表职责；migrator 叶为注册表冻结后只读的无状态链执行器（同键重复并发执行
//   语义合法、结果逐字节一致）。SKIP-4 去重链路；t11 承接同键并发执行正确性。
// 口径-5（集成期）：§8 集成行（AS-3 解码前 [IO] 调用位时序/AS-2 version 来源/
//   Scene §8 口径合成用例比对）——跨模块链路归集成期。SKIP-5；本 TU 承接执行位
//   语义（直通零二次迁移 t02、错误码发布契约值 t01）。
// 口径-6（合规行）：§8 合规项（RAHI/GPU 符号零引用/跳步执行路径零出现/静默降级
//   回退重载零出现【API-R04】/Scene 注册表符号零引用）——静态扫描归主会话闸门
//   （test_persistence 口径-6 同构）；本 TU 行为级承接：测试迁移器纯字节变换
//   零 GPU/句柄/文件触碰（t03）、注册跳级结构拒绝（t06，跳步执行路径的结构保证
//   面——跳级注册不可落库故执行期跳步不可达）、失败码具名非静默（t07/t08）、
//   输出 Tag=Asset（t03 + trap 段违例 KASSERT）。
// 口径-7（RELEASE 具名拒绝路径）：冻结后重注册 = DEBUG KASSERT abort + RELEASE
//   具名拒绝（migrator.cpp:429-435）——KASSERT 于 RELEASE Minimal 档仍生效
//   （base_types.hpp NDEBUG 分支 KESTREL_ASSERT_LEVEL 默认 1），故默认 RELEASE
//   构建与 DEBUG 同为 abort，具名返回值路径需 -DKESTREL_ASSERT_LEVEL=0 构建
//   （已知陷阱 #13 口径）；不单列用例，trap 段承接断言面。
// 口径-8（M-DEF-1 连带适配，主会话返修·测试侧适配 2026-12-02）：MigratorState
//   placement 显式收口语义变更——①MigratorShutdown = 实例收口点全量 MemFree
//   归还表缓冲（旧函数局部静态 = 清表但缓冲进程级存续）⇒ 账面守恒断言快照窗口
//   禁跨收口边界：t07/t08 起点增「收口后归零」回归锚（AssetLiveCount()==0，
//   收口全清正面验证），t09 Shutdown 步增收口全清锚；②Shutdown 后再访问（注册/
//   链调用）= 惰性 placement new 重建（D-F3 协同口径，表缓冲节点重新入账）⇒
//   t07 增空载荷 warm-up 探针吸账（首访重建吸收后取 before，同窗口守恒）；
//   t08 注册面吸账注记。实现侧语义更正确（收口单点全清 = M-DEF-1 裁定面），
//   测试侧零语义让步——防泄漏对账口径不变，仅窗口对齐。
// 比对结论：除口径-1（跨叶契约矛盾，已裁决 fromVer=0 合成档口径批准 + DEF-M1
//   多级链补测候选）与口径-3~5（集成期承接面）外，实现行为与冻结契约逐条一致
//   （注册拒绝全集校验序/幂等覆盖/直通零拷贝/Err 路径入参释放/两类失败码/位图
//   重推导/冻结栅栏/生命周期幂等/收口全清【M-DEF-1】 全部对账通过）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstring>
#include <span>
#include <thread>
#include <vector>

#include "asset/migrator.hpp"

using namespace engine::asset;
namespace core = engine::core;

namespace {

using core::u8;
using core::u32;
using core::u64;
using Clock = std::chrono::steady_clock;

// ---- 压力分档常量（已知陷阱 #14；调试档千级迭代，-DSTRESS_FULL 切全量档）----
#if defined(STRESS_FULL)
inline constexpr u64 kStressScale = 100000;          // 全量档迭代数
inline constexpr u64 kStressBytes = u64{1} << 30;    // 全量档缓冲 = 1GB（§8 性能行）
#else
inline constexpr u64 kStressScale = 1000;            // 调试档迭代数
inline constexpr u64 kStressBytes = u64{8} << 20;    // 调试档缓冲 = 8MB
#endif

inline constexpr u64 kStressDeadlineSeconds = 20;    // 并发/压力用例截止时间
inline constexpr u64 kBigBytesProbe = u64{16} << 20; // O(1) 直通探针缓冲（两档共用）

// ---- 错误码预期值（断言一律常量名锚定；t01 兼作编译期镜像 static_assert）----
static_assert(kErrorAssetMigratorMissing == 0x0005'0007u, "Core §7 终态 0007");
static_assert(kErrorAssetMigrationFailed == 0x0005'0008u, "Core §7 终态 0008");
static_assert(kErrorAssetInvalidParam == 0x0001'0002u, "Core 通用段镜像");
static_assert(kErrorAssetOutOfMemory == 0x0001'0001u, "Core 通用段镜像");

// ---- 就绪 helper（幂等；整进程/逐用例隔离两种运行模式均成立）----------------
bool EnsureHeapReady() {
    static bool s_ready = false;
    if (s_ready) {
        return true;
    }
    core::AllocProfile profile;
#if defined(STRESS_FULL)
    profile.generalHeapBytes = u64{4} << 30; // 1GB 输入 + 1GB 输出 + 1GB 双跑副本
#else
    profile.generalHeapBytes = u64{256} << 20;
#endif
    profile.emergencyReserveBytes = u64{16} << 20;
    const core::Result<void> r = core::GeneralHeapInit(profile);
    s_ready = r.IsOk() || r.error == 0x0014u; // memory.cpp 重复 Init 占位段（test_persistence 先例）
    return s_ready;
}

// 注册表进程级单例收口（每用例起点自持——单例跨用例存续，Shutdown 回未初始化态）。
void MigratorRegistryFresh() {
    MigratorShutdown();
}

// ---- Asset 标记 live 计数（Err 路径释放对账；注册表节点同为 Tag=Asset）--------
// M-DEF-1 语义（主会话返修，测试侧适配 2026-12-02）：MigratorShutdown = 实例收口
// 全量 MemFree 归还表缓冲（账面归零）；Shutdown 后再访问（注册/链调用）= 惰性
// placement new 重建（D-F3 协同口径，表缓冲节点重新入账）。故账面守恒断言的
// 快照窗口 = Fresh 收口 + 首访吸账之后（t07 warm-up 探针承接），禁跨收口边界取点。
u64 AssetLiveCount() noexcept {
    return core::MemQueryStats(core::MemTag::Asset).liveCount;
}

// ---- 确定性缓冲构造（Tag=Asset；分配失败经 ok 出参上抛）----------------------
core::OwnedBuffer MakeBuffer(const std::vector<u8>& bytes, bool* ok) {
    core::OwnedBuffer buf;
    buf.tag = core::MemTag::Asset;
    if (ok != nullptr) {
        *ok = true;
    }
    if (!bytes.empty()) {
        buf.data = static_cast<u8*>(core::MemAlloc(bytes.size(), 16, core::MemTag::Asset));
        if (buf.data == nullptr) {
            if (ok != nullptr) {
                *ok = false;
            }
            return buf;
        }
        std::memcpy(buf.data, bytes.data(), bytes.size());
        buf.size = bytes.size();
    }
    return buf;
}

// 大缓冲（压力档）：pattern 单字节填充。
core::OwnedBuffer MakePatternBuffer(u64 size, u8 pattern, bool* ok) {
    core::OwnedBuffer buf;
    buf.tag = core::MemTag::Asset;
    if (ok != nullptr) {
        *ok = false;
    }
    buf.data = static_cast<u8*>(core::MemAlloc(size, 16, core::MemTag::Asset));
    if (buf.data == nullptr) {
        return buf;
    }
    std::memset(buf.data, static_cast<int>(pattern), static_cast<size_t>(size));
    buf.size = size;
    if (ok != nullptr) {
        *ok = true;
    }
    return buf;
}

bool BytesEqual(const u8* a, const u8* b, u64 n) {
    if (n == 0) {
        return true;
    }
    return a != nullptr && b != nullptr && std::memcmp(a, b, static_cast<size_t>(n)) == 0;
}

bool BytesEqualValue(const u8* p, u64 n, u8 v) {
    if (n == 0) {
        return true;
    }
    if (p == nullptr) {
        return false;
    }
    for (u64 i = 0; i < n; ++i) {
        if (p[i] != v) {
            return false;
        }
    }
    return true;
}

// ---- 测试迁移器族（MigratorFn = 裸函数指针，无捕获——状态走文件级原子）--------
// 纯数据变换（合规面承接）：仅字节运算，零 GPU/句柄/文件/全局可变态触碰；
// 输出 Tag=Asset OwnedBuffer（DEBUG KASSERT 契约面，trap 段验证违例路径）。

inline constexpr u8 kXorKey = 0x5A;                       // XOR 变换（f∘f == f 幂等）
inline constexpr u8 kAppendMarker[4] = {0xA1, 0xB2, 0xC3, 0xD4}; // 尾随标记变换

std::atomic<u64> g_fn_calls{0};      // fn 调用计数（直通零调用/逐级恰一次断言）
std::atomic<u64> g_fn_last_size{0};  // 最近一次调用 input.size()

std::vector<u8> ExpectedXor(const std::vector<u8>& in) {
    std::vector<u8> out(in);
    for (u8& b : out) {
        b = static_cast<u8>(b ^ kXorKey);
    }
    return out;
}

std::vector<u8> ExpectedAppend(const std::vector<u8>& in) {
    std::vector<u8> out(in);
    out.insert(out.end(), kAppendMarker, kAppendMarker + 4);
    return out;
}

core::Result<core::OwnedBuffer> EchoTransform(const std::span<const u8> input) {
    core::OwnedBuffer out;
    out.tag = core::MemTag::Asset;
    if (!input.empty()) {
        out.data = static_cast<u8*>(core::MemAlloc(input.size(), 16, core::MemTag::Asset));
        if (out.data == nullptr) {
            return core::MakeErr<core::OwnedBuffer>(kErrorAssetOutOfMemory, "test fn OOM");
        }
        std::memcpy(out.data, input.data(), input.size());
        out.size = input.size();
    }
    return core::MakeOk(std::move(out));
}

core::Result<core::OwnedBuffer> EchoFn(std::span<const u8> input, core::FrameArena&) {
    g_fn_calls.fetch_add(1, std::memory_order_relaxed);
    g_fn_last_size.store(input.size(), std::memory_order_relaxed);
    return EchoTransform(input);
}

core::Result<core::OwnedBuffer> XorFn(std::span<const u8> input, core::FrameArena&) {
    g_fn_calls.fetch_add(1, std::memory_order_relaxed);
    g_fn_last_size.store(input.size(), std::memory_order_relaxed);
    core::Result<core::OwnedBuffer> r = EchoTransform(input);
    if (r.IsErr()) {
        return r;
    }
    for (u64 i = 0; i < r.value.size; ++i) {
        r.value.data[i] = static_cast<u8>(r.value.data[i] ^ kXorKey);
    }
    return r;
}

core::Result<core::OwnedBuffer> AppendFn(std::span<const u8> input, core::FrameArena&) {
    g_fn_calls.fetch_add(1, std::memory_order_relaxed);
    g_fn_last_size.store(input.size(), std::memory_order_relaxed);
    core::Result<core::OwnedBuffer> r = EchoTransform(input);
    if (r.IsErr()) {
        return r;
    }
    const u64 n = r.value.size;
    u8* grown = static_cast<u8*>(core::MemAlloc(n + 4, 16, core::MemTag::Asset));
    if (grown == nullptr) {
        return core::MakeErr<core::OwnedBuffer>(kErrorAssetOutOfMemory, "test fn OOM");
    }
    if (n != 0) {
        std::memcpy(grown, r.value.data, static_cast<size_t>(n));
    }
    std::memcpy(grown + n, kAppendMarker, 4);
    r.value.Free();
    r.value.data = grown;
    r.value.size = n + 4;
    return r;
}

core::Result<core::OwnedBuffer> FailFn(std::span<const u8>, core::FrameArena&) {
    g_fn_calls.fetch_add(1, std::memory_order_relaxed);
    // 深层失败码注入（口径-3）：链应返回 MigrationFailed 而非透传深层码。
    return core::MakeErr<core::OwnedBuffer>(kErrorAssetCorruptData, "test fn 结构校验失败");
}

// 结构校验迁移器（t10）：校验输入首段 = VersionedAssetHeader（magic/schemaId
// 对账 kKtexMagic/kKtexSchemaId），合法 → 原样输出；非法 → CorruptData。
core::Result<core::OwnedBuffer> KtexHeaderCheckFn(std::span<const u8> input, core::FrameArena&) {
    g_fn_calls.fetch_add(1, std::memory_order_relaxed);
    g_fn_last_size.store(input.size(), std::memory_order_relaxed);
    if (input.size() < sizeof(VersionedAssetHeader)) {
        return core::MakeErr<core::OwnedBuffer>(kErrorAssetCorruptData, "头长不足");
    }
    VersionedAssetHeader hdr{};
    std::memcpy(&hdr, input.data(), sizeof(VersionedAssetHeader));
    if (hdr.magic != kKtexMagic || hdr.schemaId != kKtexSchemaId || hdr.version != kKtexVersionCurrent) {
        return core::MakeErr<core::OwnedBuffer>(kErrorAssetCorruptData, "头结构非法");
    }
    return EchoTransform(input);
}

// AS-9 合成 ktex v1 blob（persistence.hpp 布局逐字承载）。
std::vector<u8> MakeKtexV1Blob(const std::vector<u8>& payload) {
    std::vector<u8> blob(sizeof(KtexLayout) + payload.size());
    KtexLayout layout{};
    layout.header = VersionedAssetHeader{kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 0};
    layout.mipCount = 1;
    KtexMipMeta mip{};
    mip.mip = 0;
    mip.width = 4;
    mip.height = 4;
    mip.dataOffset = sizeof(KtexLayout) + sizeof(KtexMipMeta);
    mip.dataLength = payload.size();
    u8* w = blob.data();
    std::memcpy(w, &layout, sizeof(KtexLayout));
    w += sizeof(KtexLayout);
    std::memcpy(w, &mip, sizeof(KtexMipMeta));
    w += sizeof(KtexMipMeta);
    if (!payload.empty()) {
        std::memcpy(w, payload.data(), payload.size());
    }
    return blob;
}

bool DeadlinePassed(const Clock::time_point& start, u64 seconds) {
    return Clock::now() - start > std::chrono::seconds(seconds);
}

// ---- 未知 schemaId 哨兵（不在 AS-9 登记表 → SchemaVersionCurrent == 0）--------
inline constexpr u32 kUnknownSchemaId = 0x9999'999Au;

// =============================================================================
// t01 常量镜像与契约锚（合规行为级 + include 承接零私增）
// =============================================================================
TEST_CASE("asset_mig t01 错误码 include 承接镜像与 schema vCurrent 契约锚", "[asset_mig]") {
    REQUIRE(EnsureHeapReady());

    // 两类失败终态 + 注册拒绝码（值序 = Core §7 终态 / Core 通用段镜像，零私增）。
    REQUIRE(kErrorAssetMigratorMissing == core::ErrorCode{0x0005'0007u});
    REQUIRE(kErrorAssetMigrationFailed == core::ErrorCode{0x0005'0008u});
    REQUIRE(kErrorAssetInvalidParam == core::ErrorCode{0x0001'0002u});
    REQUIRE(kErrorAssetOutOfMemory == core::ErrorCode{0x0001'0001u});
    REQUIRE(kErrorAssetMigratorMissing != kErrorAssetMigrationFailed); // 两类失败码显式区分锚

    // AS-9 常量唯一事实源（D1：persistence.hpp 承接）——四格式 vCurrent 逐字镜像。
    REQUIRE(kKtexSchemaId == 0x0002'0001u);
    REQUIRE(kKmeshSchemaId == 0x0002'0002u);
    REQUIRE(kKmatSchemaId == 0x0002'0003u);
    REQUIRE(kKanimSchemaId == 0x0002'0004u);
    REQUIRE(kManifestSchemaId == 0x0002'0100u);
    REQUIRE(kKtexVersionCurrent == 1u);
    REQUIRE(kKmeshVersionCurrent == 1u);
    REQUIRE(kKmatVersionCurrent == 1u);
    REQUIRE(kKanimVersionCurrent == 1u);

    // 未知 schema / 清单 schema（非迁移对象，migrator.cpp SchemaVersionCurrent
    // default/manifest 分支）判定面：经注册拒绝（t06）与链缺失（t07）行为承接。
    MigratorRegistryFresh();
    REQUIRE(RegisterMigratorStorage(kManifestSchemaId, 0, 1, EchoFn) == kErrorAssetInvalidParam);
    REQUIRE(RegisterMigratorStorage(kUnknownSchemaId, 0, 1, EchoFn) == kErrorAssetInvalidParam);
    MigratorRegistryFresh();
}

// =============================================================================
// t02 边界① fromVer==vCurrent 直通零拷贝 + 重复加载不二次迁移执行位
//      （正常①「version 直通——跨 AS-2 集成断言」行为位）
// =============================================================================
TEST_CASE("asset_mig t02 fromVer==vCurrent 直通零拷贝与零二次迁移", "[asset_mig]") {
    REQUIRE(EnsureHeapReady());
    MigratorRegistryFresh();
    g_fn_calls.store(0);

    // 空注册表（零注册级）下直通语义即成立——直通判定独立于注册表内容。
    REQUIRE(ChainCovered(kKtexSchemaId, kKtexVersionCurrent) == true); // 直通语义

    const std::vector<u8> src{0x10, 0x20, 0x30, 0x40, 0x50};
    bool ok = false;
    core::OwnedBuffer buf = MakeBuffer(src, &ok);
    REQUIRE(ok);
    u8* const raw = buf.data;

    const core::Result<core::OwnedBuffer> r =
        RunMigrationChain(kKtexSchemaId, kKtexVersionCurrent, std::move(buf));
    REQUIRE(r.IsOk());
    REQUIRE(r.error == core::kErrorOk);
    REQUIRE(r.value.tag == core::MemTag::Asset);
    REQUIRE(r.value.data == raw); // 零拷贝语义：原 blob 指针原样移交（O(1) 直通）
    REQUIRE(r.value.size == src.size());
    REQUIRE(BytesEqual(r.value.data, src.data(), src.size()));
    REQUIRE(g_fn_calls.load() == 0); // 零二次迁移执行位：fn 零调用（fn 未注册且不触表）

    // 空缓冲直通（size==0/data==nullptr 形态）。
    core::OwnedBuffer empty;
    empty.tag = core::MemTag::Asset;
    const core::Result<core::OwnedBuffer> r2 =
        RunMigrationChain(kKtexSchemaId, kKtexVersionCurrent, std::move(empty));
    REQUIRE(r2.IsOk());
    REQUIRE(r2.value.data == nullptr);
    REQUIRE(r2.value.size == 0);

    // 全四格式直通一致性（vCurrent==1 逐字）。
    for (const u32 schema : {kKtexSchemaId, kKmeshSchemaId, kKmatSchemaId, kKanimSchemaId}) {
        core::OwnedBuffer b = MakeBuffer(src, &ok);
        REQUIRE(ok);
        const core::Result<core::OwnedBuffer> rr = RunMigrationChain(schema, 1u, std::move(b));
        REQUIRE(rr.IsOk());
        REQUIRE(rr.value.size == src.size());
    }
    MigratorRegistryFresh();
}

// =============================================================================
// t03 边界② 正常-单级链执行（fromVer=0 合成级——口径-1 承接）：逐级恰一次、
//      输入精确、输出变换正确、输出 Tag=Asset、链判定位一致
// =============================================================================
TEST_CASE("asset_mig t03 单级合成链逐级执行与输出变换", "[asset_mig]") {
    REQUIRE(EnsureHeapReady());
    MigratorRegistryFresh();
    g_fn_calls.store(0);
    g_fn_last_size.store(0);

    REQUIRE(RegisterMigratorStorage(kKtexSchemaId, 0, 1, XorFn) == core::kErrorOk);
    REQUIRE(ChainCovered(kKtexSchemaId, 0) == true); // 位图重推导即时生效
    REQUIRE(QueryChainComplete(kKtexSchemaId, 0, 1) == true);

    const std::vector<u8> src{0x00, 0xFF, 0x5A, 0xA5, 0x12, 0x34};
    const std::vector<u8> want = ExpectedXor(src);
    bool ok = false;
    core::OwnedBuffer buf = MakeBuffer(src, &ok);
    REQUIRE(ok);

    const core::Result<core::OwnedBuffer> r = RunMigrationChain(kKtexSchemaId, 0u, std::move(buf));
    REQUIRE(r.IsOk());
    REQUIRE(r.error == core::kErrorOk);
    REQUIRE(r.value.tag == core::MemTag::Asset); // MigratorFn 输出 Tag 契约（t03 行为面）
    REQUIRE(r.value.size == want.size());
    REQUIRE(BytesEqual(r.value.data, want.data(), want.size()));
    REQUIRE(g_fn_calls.load() == 1);             // 逐级执行不跳步：单级恰一次
    REQUIRE(g_fn_last_size.load() == src.size()); // 中间产物输入精确

    // 空载荷单级链（size==0 形态过 fn）。
    g_fn_calls.store(0);
    core::OwnedBuffer empty;
    empty.tag = core::MemTag::Asset;
    const core::Result<core::OwnedBuffer> r2 = RunMigrationChain(kKtexSchemaId, 0u, std::move(empty));
    REQUIRE(r2.IsOk());
    REQUIRE(r2.value.size == 0);
    REQUIRE(g_fn_calls.load() == 1);
    MigratorRegistryFresh();
}

// =============================================================================
// t04 正常①-整链幂等双跑 + 单级变换双读幂等（f∘f 口径）
// =============================================================================
TEST_CASE("asset_mig t04 整链幂等双跑与单级双读幂等", "[asset_mig]") {
    REQUIRE(EnsureHeapReady());
    MigratorRegistryFresh();
    g_fn_calls.store(0);

    REQUIRE(RegisterMigratorStorage(kKmatSchemaId, 0, 1, XorFn) == core::kErrorOk);

    const std::vector<u8> src{0x01, 0x02, 0x03, 0xFC, 0xFD, 0xFE, 0x7F, 0x80};
    const std::vector<u8> want = ExpectedXor(src);

    // 双口径 1：同一 v0 输入重复应用整链 → 逐字节一致（§2 整链幂等逐字）。
    bool ok = false;
    core::OwnedBuffer b1 = MakeBuffer(src, &ok);
    REQUIRE(ok);
    core::OwnedBuffer b2 = MakeBuffer(src, &ok);
    REQUIRE(ok);
    core::Result<core::OwnedBuffer> r1 = RunMigrationChain(kKmatSchemaId, 0u, std::move(b1));
    const core::Result<core::OwnedBuffer> r2 = RunMigrationChain(kKmatSchemaId, 0u, std::move(b2));
    REQUIRE(r1.IsOk());
    REQUIRE(r2.IsOk());
    REQUIRE(r1.value.size == want.size());
    REQUIRE(r2.value.size == want.size());
    REQUIRE(BytesEqual(r1.value.data, want.data(), want.size()));
    REQUIRE(BytesEqual(r2.value.data, want.data(), want.size()));
    REQUIRE(BytesEqual(r1.value.data, r2.value.data, r1.value.size));

    // 双口径 2：f∘f = identity（XOR 自逆——终态再次应用整链恢复原输入）。
    // 主会话直修（gate）：原断言比对 once（一次变换结果）有误——XOR 为自逆而非
    // 幂等变换，f(f(src)) = src，比对基准应为原输入 src。
    const std::vector<u8> once(r1.value.data, r1.value.data + r1.value.size);
    core::OwnedBuffer b3 = MakeBuffer(once, &ok);
    REQUIRE(ok);
    const core::Result<core::OwnedBuffer> r3 = RunMigrationChain(kKmatSchemaId, 0u, std::move(b3));
    REQUIRE(r3.IsOk());
    REQUIRE(r3.value.size == once.size());
    REQUIRE(BytesEqual(r3.value.data, src.data(), src.size()));
    MigratorRegistryFresh();
}

// =============================================================================
// t05 边界③ 注册表幂等覆盖（同 (schemaId,fromVer) 旧项被替换——§2.9 逐字）
// =============================================================================
TEST_CASE("asset_mig t05 注册幂等覆盖同键旧项", "[asset_mig]") {
    REQUIRE(EnsureHeapReady());
    MigratorRegistryFresh();
    g_fn_calls.store(0);

    REQUIRE(RegisterMigratorStorage(kKmeshSchemaId, 0, 1, XorFn) == core::kErrorOk);
    REQUIRE(ChainCovered(kKmeshSchemaId, 0) == true);

    const std::vector<u8> src{0x11, 0x22, 0x33};
    bool ok = false;
    core::OwnedBuffer b1 = MakeBuffer(src, &ok);
    REQUIRE(ok);
    core::Result<core::OwnedBuffer> r1 = RunMigrationChain(kKmeshSchemaId, 0u, std::move(b1));
    REQUIRE(r1.IsOk());
    const std::vector<u8> wantXor = ExpectedXor(src);
    REQUIRE(r1.value.size == wantXor.size());
    REQUIRE(BytesEqual(r1.value.data, wantXor.data(), wantXor.size()));

    // 同键重注册（旧项覆盖）：链行为切换为新 fn。
    REQUIRE(RegisterMigratorStorage(kKmeshSchemaId, 0, 1, AppendFn) == core::kErrorOk);
    REQUIRE(ChainCovered(kKmeshSchemaId, 0) == true); // 覆盖路径重推导幂等
    REQUIRE(QueryChainComplete(kKmeshSchemaId, 0, 1) == true);

    core::OwnedBuffer b2 = MakeBuffer(src, &ok);
    REQUIRE(ok);
    const core::Result<core::OwnedBuffer> r2 = RunMigrationChain(kKmeshSchemaId, 0u, std::move(b2));
    REQUIRE(r2.IsOk());
    const std::vector<u8> wantAppend = ExpectedAppend(src);
    REQUIRE(r2.value.size == wantAppend.size());
    REQUIRE(BytesEqual(r2.value.data, wantAppend.data(), wantAppend.size()));
    REQUIRE(r2.value.size != wantXor.size()); // 新旧 fn 行为可区分（覆盖生效）
    MigratorRegistryFresh();
}

// =============================================================================
// t06 异常-注册拒绝全集（D4：kErrorAssetInvalidParam；校验序 = 详设 §5 注册拒绝行）
// =============================================================================
TEST_CASE("asset_mig t06 注册拒绝全集", "[asset_mig]") {
    REQUIRE(EnsureHeapReady());
    MigratorRegistryFresh();

    // 空 fn 拒绝。
    REQUIRE(RegisterMigratorStorage(kKtexSchemaId, 0, 1, nullptr) == kErrorAssetInvalidParam);
    // 未知 schemaId 拒绝（含清单 schema——非迁移对象）。
    REQUIRE(RegisterMigratorStorage(kUnknownSchemaId, 0, 1, EchoFn) == kErrorAssetInvalidParam);
    REQUIRE(RegisterMigratorStorage(kManifestSchemaId, 0, 1, EchoFn) == kErrorAssetInvalidParam);
    // 跳级注册拒绝（toVer != fromVer+1——不跳步的结构保证）。
    REQUIRE(RegisterMigratorStorage(kKtexSchemaId, 0, 2, EchoFn) == kErrorAssetInvalidParam);
    REQUIRE(RegisterMigratorStorage(kKtexSchemaId, 0, 0, EchoFn) == kErrorAssetInvalidParam);
    // toVer 超 vCurrent 拒绝（含 fromVer ≥ vCurrent 形态）。
    REQUIRE(RegisterMigratorStorage(kKtexSchemaId, 1, 2, EchoFn) == kErrorAssetInvalidParam);
    REQUIRE(RegisterMigratorStorage(kKtexSchemaId, 2, 3, EchoFn) == kErrorAssetInvalidParam);
    REQUIRE(RegisterMigratorStorage(kKmeshSchemaId, 0, 5, EchoFn) == kErrorAssetInvalidParam);

    // 拒绝面零副作用：合法键未落库 → 链缺失（起点缺）。
    REQUIRE(ChainCovered(kKtexSchemaId, 0) == false);
    REQUIRE(ChainCovered(kUnknownSchemaId, 1) == false);
    REQUIRE(QueryChainComplete(kKtexSchemaId, 0, 1) == false);
    bool ok = false;
    core::OwnedBuffer b = MakeBuffer({0x01}, &ok);
    REQUIRE(ok);
    const core::Result<core::OwnedBuffer> r = RunMigrationChain(kKtexSchemaId, 0u, std::move(b));
    REQUIRE(r.IsErr());
    REQUIRE(r.error == kErrorAssetMigratorMissing);
    MigratorRegistryFresh();
}

// =============================================================================
// t07 异常②-链缺失（Failed{0x0005'0007}）：起点未注册/未知 schema/fromVer 超
//      vCurrent 三形态 + Err 路径入参释放对账（所有权移交入、防泄漏）
// =============================================================================
TEST_CASE("asset_mig t07 链缺失三形态与Err路径释放", "[asset_mig]") {
    REQUIRE(EnsureHeapReady());
    MigratorRegistryFresh();
    // M-DEF-1 收口全清回归锚：Shutdown = 实例收口全量归还表缓冲 → 账面归零
    // （正面验证；上一用例残留节点/缓冲经收口全清，零跨用例残留）。
    REQUIRE(AssetLiveCount() == 0);
    // M-DEF-1 惰性重建吸账：收口后首访链调用惰性重建单例（表缓冲节点重新入账）
    // ——守恒窗口起点定于重建之后，各形态 before/after 同窗口守恒成立。
    {
        core::OwnedBuffer warm; // 空载荷探针（零 Asset 分配，仅触发单例重建吸账）
        warm.tag = core::MemTag::Asset;
        const core::Result<core::OwnedBuffer> wr =
            RunMigrationChain(kKtexSchemaId, 0u, std::move(warm));
        REQUIRE(wr.IsErr());
        REQUIRE(wr.error == kErrorAssetMigratorMissing);
    }

    const std::vector<u8> src{0xAA, 0xBB, 0xCC};
    bool ok = false;

    // 形态 1：起点级未注册（空注册表 fromVer=0）。
    {
        const u64 before = AssetLiveCount();
        core::OwnedBuffer b = MakeBuffer(src, &ok);
        REQUIRE(ok);
        const core::Result<core::OwnedBuffer> r = RunMigrationChain(kKtexSchemaId, 0u, std::move(b));
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorAssetMigratorMissing); // Failed{0x0005_0007}
        REQUIRE(AssetLiveCount() == before);            // Err 路径入参由本叶释放（防泄漏）
    }
    // 形态 2：未知 schemaId。
    {
        const u64 before = AssetLiveCount();
        core::OwnedBuffer b = MakeBuffer(src, &ok);
        REQUIRE(ok);
        const core::Result<core::OwnedBuffer> r =
            RunMigrationChain(kUnknownSchemaId, 0u, std::move(b));
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorAssetMigratorMissing);
        REQUIRE(AssetLiveCount() == before);
    }
    // 形态 3：fromVer 超 vCurrent（含清单 schema）。
    {
        const u64 before = AssetLiveCount();
        core::OwnedBuffer b = MakeBuffer(src, &ok);
        REQUIRE(ok);
        const core::Result<core::OwnedBuffer> r =
            RunMigrationChain(kKtexSchemaId, kKtexVersionCurrent + 1u, std::move(b));
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorAssetMigratorMissing);
        REQUIRE(AssetLiveCount() == before);
    }
    {
        const u64 before = AssetLiveCount();
        core::OwnedBuffer b = MakeBuffer(src, &ok);
        REQUIRE(ok);
        const core::Result<core::OwnedBuffer> r =
            RunMigrationChain(kManifestSchemaId, 0u, std::move(b));
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorAssetMigratorMissing);
        REQUIRE(AssetLiveCount() == before);
    }
    // 对照组：合法单级链 Ok 路径调用方释放终态缓冲 → 计数对账归零。
    REQUIRE(RegisterMigratorStorage(kKanimSchemaId, 0, 1, EchoFn) == core::kErrorOk);
    {
        const u64 before = AssetLiveCount();
        core::OwnedBuffer b = MakeBuffer(src, &ok);
        REQUIRE(ok);
        core::Result<core::OwnedBuffer> r = RunMigrationChain(kKanimSchemaId, 0u, std::move(b));
        REQUIRE(r.IsOk());
        REQUIRE(AssetLiveCount() == before + 1); // 终态缓冲移交调用方（+1 存活）
        r.value.Free();
        REQUIRE(AssetLiveCount() == before); // 调用方释放后归零（零泄漏闭环）
    }
    MigratorRegistryFresh();
}

// =============================================================================
// t08 异常③-链完整执行失败（Failed{0x0005'0008}）+ 深层失败码注入 + 两类失败码
//      显式区分 + Err 路径释放对账
// =============================================================================
TEST_CASE("asset_mig t08 执行失败与两类失败码区分", "[asset_mig]") {
    REQUIRE(EnsureHeapReady());
    MigratorRegistryFresh();
    REQUIRE(AssetLiveCount() == 0); // M-DEF-1 收口全清回归锚（Shutdown 全量归还表缓冲）
    g_fn_calls.store(0);

    // 注册吸账：收口后注册惰性 placement new 重建单例（M-DEF-1/D-F3 协同口径），
    // 表缓冲节点自此处入账——下方守恒窗口（:before 取点）自注册之后成立。
    REQUIRE(RegisterMigratorStorage(kKmeshSchemaId, 0, 1, FailFn) == core::kErrorOk);
    REQUIRE(ChainCovered(kKmeshSchemaId, 0) == true); // 链完整（注册面），失败在执行面

    const std::vector<u8> src{0x01, 0x02, 0x03};
    bool ok = false;
    {
        const u64 before = AssetLiveCount();
        core::OwnedBuffer b = MakeBuffer(src, &ok);
        REQUIRE(ok);
        const core::Result<core::OwnedBuffer> r = RunMigrationChain(kKmeshSchemaId, 0u, std::move(b));
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorAssetMigrationFailed);     // Failed{0x0005_0008}
        REQUIRE(r.error != kErrorAssetMigratorMissing);     // 两类失败码显式区分
        REQUIRE(g_fn_calls.load() == 1);                    // 链完整 → fn 确已执行
        REQUIRE(AssetLiveCount() == before);                // 执行失败路径入参释放（防泄漏）
    }

    // 结构非法注入形态（fn 侧校验拒绝）同样归 MigrationFailed（t10 结构面互补）。
    REQUIRE(RegisterMigratorStorage(kKanimSchemaId, 0, 1, FailFn) == core::kErrorOk);
    {
        core::OwnedBuffer b = MakeBuffer(src, &ok);
        REQUIRE(ok);
        const core::Result<core::OwnedBuffer> r = RunMigrationChain(kKanimSchemaId, 0u, std::move(b));
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorAssetMigrationFailed);
    }
    MigratorRegistryFresh();
}

// =============================================================================
// t09 边界④ 链位图重推导一致性 + 诊断面区间语义 + 生命周期编排（Init 冻结/
//      幂等/Shutdown 回未初始化态）+ D5 内置迁移器空表锚定（口径-2）
// =============================================================================
TEST_CASE("asset_mig t09 位图重推导诊断面与生命周期", "[asset_mig]") {
    REQUIRE(EnsureHeapReady());
    MigratorRegistryFresh();

    // 起点判定基线：直通语义（fromVer==vCurrent）恒真；未登记起点假。
    REQUIRE(ChainCovered(kKmatSchemaId, kKmatVersionCurrent) == true);
    REQUIRE(ChainCovered(kKmatSchemaId, 0) == false);

    // 注册 → 位图重推导即时生效；重注册幂等覆盖 → 位图保持。
    REQUIRE(RegisterMigratorStorage(kKmatSchemaId, 0, 1, EchoFn) == core::kErrorOk);
    REQUIRE(ChainCovered(kKmatSchemaId, 0) == true);
    REQUIRE(RegisterMigratorStorage(kKmatSchemaId, 0, 1, XorFn) == core::kErrorOk);
    REQUIRE(ChainCovered(kKmatSchemaId, 0) == true);

    // 跨 schema 独立：kanim 注册不影响 kmat 位图。
    REQUIRE(RegisterMigratorStorage(kKanimSchemaId, 0, 1, EchoFn) == core::kErrorOk);
    REQUIRE(ChainCovered(kKanimSchemaId, 0) == true);
    REQUIRE(ChainCovered(kKmatSchemaId, 0) == true);

    // QueryChainComplete 区间语义（诊断面）。
    REQUIRE(QueryChainComplete(kKmatSchemaId, 0, 1) == true);
    REQUIRE(QueryChainComplete(kKmatSchemaId, 1, 1) == true);  // 空区间 fromVer==toVer 恒真
    REQUIRE(QueryChainComplete(kKmatSchemaId, 0, 0) == true);
    REQUIRE(QueryChainComplete(kKmatSchemaId, 0, 2) == false); // toVer 超 vCurrent
    REQUIRE(QueryChainComplete(kKmatSchemaId, 1, 2) == false);
    REQUIRE(QueryChainComplete(kKmatSchemaId, 2, 1) == false); // 非法区间 from>to
    REQUIRE(QueryChainComplete(kUnknownSchemaId, 1, 1) == false); // 未知 schema → false
    REQUIRE(QueryChainComplete(kUnknownSchemaId, 0, 0) == false);
    REQUIRE(QueryChainComplete(kKtexSchemaId, 0, 1) == false);  // 该 schema 未登记起点

    // MigratorInit 编排：内置落库（D5 空表锚定）→ 自检（Warn 非失败）→ 冻结；
    // 冻结后诊断面只读查询可用；重复 Init 幂等。
    MigratorInit();
    MigratorInit(); // 幂等 no-op
    for (const u32 schema : {kKtexSchemaId, kKmeshSchemaId, kKmatSchemaId, kKanimSchemaId}) {
        REQUIRE(ChainCovered(schema, 1) == true); // 四格式 v1 直通（内置集空表语义）
    }
    // 内置集空表锚定（口径-2/D5）：未注册且无内置级的 v0 起点恒为缺省失败路径。
    REQUIRE(ChainCovered(kKtexSchemaId, 0) == false);
    REQUIRE(ChainCovered(kKmeshSchemaId, 0) == false);
    // 本用例前段在未冻结单例注册的 (kmat,0)/(kanim,0) 位冻结后保持读可见
    // （Init 冻结不清表、只禁写面，release/acquire 栅栏承接并发读）。
    REQUIRE(ChainCovered(kKmatSchemaId, 0) == true);
    REQUIRE(ChainCovered(kKanimSchemaId, 0) == true);
    REQUIRE(QueryChainComplete(kKmatSchemaId, 0, 1) == true); // 冻结后 [Any] 只读

    // MigratorShutdown：注册表回未初始化态（支持测试期重建），直通位不受影响；
    // M-DEF-1 收口全量归还表缓冲 → 账面归零（收口全清回归锚，生命周期正面验证）。
    MigratorShutdown();
    REQUIRE(AssetLiveCount() == 0);
    REQUIRE(ChainCovered(kKmatSchemaId, 0) == false); // 表清空 → 位图回缺省失败路径
    REQUIRE(ChainCovered(kKanimSchemaId, 0) == false);
    REQUIRE(ChainCovered(kKmatSchemaId, 1) == true);  // 直通语义独立于表
    REQUIRE(QueryChainComplete(kKmatSchemaId, 0, 1) == false);
    MigratorRegistryFresh();
}

// =============================================================================
// t10 集成（AS-9 合成数据闭环）+ 异常③-结构非法注入 → MigrationFailed
//      （ktex v1 布局经 persistence.hpp 逐字合成）
// =============================================================================
TEST_CASE("asset_mig t10 AS9合成ktex布局闭环与结构非法注入", "[asset_mig]") {
    REQUIRE(EnsureHeapReady());
    MigratorRegistryFresh();
    g_fn_calls.store(0);

    REQUIRE(RegisterMigratorStorage(kKtexSchemaId, 0, 1, KtexHeaderCheckFn) == core::kErrorOk);

    // 合成合法 ktex v1 blob（头对账 kKtexMagic/kKtexSchemaId/kKtexVersionCurrent）
    // → 链 Ok，输出逐字节一致（合成闭环）。
    const std::vector<u8> payload{0xC0, 0xFF, 0xEE, 0x01, 0x02};
    const std::vector<u8> blob = MakeKtexV1Blob(payload);
    bool ok = false;
    {
        core::OwnedBuffer b = MakeBuffer(blob, &ok);
        REQUIRE(ok);
        const core::Result<core::OwnedBuffer> r = RunMigrationChain(kKtexSchemaId, 0u, std::move(b));
        REQUIRE(r.IsOk());
        REQUIRE(r.value.size == blob.size());
        REQUIRE(BytesEqual(r.value.data, blob.data(), blob.size()));
        REQUIRE(g_fn_calls.load() == 1);
    }

    // 结构非法注入（magic 换 kKmeshMagic，schemaId 保持 ktex）→ fn 拒绝 →
    // 链返回 MigrationFailed（§8 异常③「链完整执行失败（结构非法注入）」）。
    {
        std::vector<u8> bad = blob;
        bad[0] = static_cast<u8>(kKmeshMagic & 0xFFu);          // fourcc 首字节翻转
        bad[1] = static_cast<u8>((kKmeshMagic >> 8) & 0xFFu);
        bad[2] = static_cast<u8>((kKmeshMagic >> 16) & 0xFFu);
        bad[3] = static_cast<u8>((kKmeshMagic >> 24) & 0xFFu);
        core::OwnedBuffer b = MakeBuffer(bad, &ok);
        REQUIRE(ok);
        const core::Result<core::OwnedBuffer> r = RunMigrationChain(kKtexSchemaId, 0u, std::move(b));
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorAssetMigrationFailed);
    }

    // 头长不足形态（截断注入）→ 同码 MigrationFailed。
    {
        const std::vector<u8> truncated(blob.begin(), blob.begin() + 8);
        core::OwnedBuffer b = MakeBuffer(truncated, &ok);
        REQUIRE(ok);
        const core::Result<core::OwnedBuffer> r = RunMigrationChain(kKtexSchemaId, 0u, std::move(b));
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorAssetMigrationFailed);
    }
    MigratorRegistryFresh();
}

// =============================================================================
// t11 [stress] 并发①②：冻结后注册表只读并发安全（不同 schema 双键 + 同键并发
//      执行正确性 + 直通并发）；steady_clock 截止退出（TSAN 归全闸门）
// =============================================================================
TEST_CASE("asset_mig t11 并发只读迁移与同键并发正确性", "[asset_mig][stress]") {
    REQUIRE(EnsureHeapReady());
    MigratorRegistryFresh();
    g_fn_calls.store(0);

    REQUIRE(RegisterMigratorStorage(kKtexSchemaId, 0, 1, XorFn) == core::kErrorOk);
    REQUIRE(RegisterMigratorStorage(kKmeshSchemaId, 0, 1, AppendFn) == core::kErrorOk);
    MigratorInit(); // 冻结（运行期零写面；并发只读由 release/acquire 栅栏承接）

    const std::vector<u8> src{0x5A, 0xA5, 0x00, 0xFF, 0x12, 0x34, 0x56, 0x78};

    constexpr int kThreads = 4;
    std::atomic<bool> failure{false};
    std::atomic<u64> ok_count{0};
    const Clock::time_point start = Clock::now();

    std::thread workers[kThreads];
    for (int t = 0; t < kThreads; ++t) {
        workers[t] = std::thread([&, t]() {
            for (u64 iter = 0; iter < kStressScale; ++iter) {
                if (DeadlinePassed(start, kStressDeadlineSeconds)) {
                    failure.store(true, std::memory_order_relaxed); // 截止超时置失败标志
                    return;
                }
                const u8 flip = static_cast<u8>(static_cast<u8>(t) + static_cast<u8>(iter));
                std::vector<u8> in(src);
                for (u8& b : in) {
                    b = static_cast<u8>(b ^ flip); // 线程/迭代可变载荷（XorFn 后仍可对账）
                }
                std::vector<u8> wantIn = in;
                const std::vector<u8> wantXor = ExpectedXor(wantIn); // 主会话直修（gate）：XorFn 链期望 = 载荷 XOR 0x5A（原比对 wantIn 未变换结果有误）

                // 并发①：ktex 链（XorFn）——期望 = 载荷 XOR 0x5A。
                bool ok = false;
                core::OwnedBuffer b1 = MakeBuffer(in, &ok);
                if (!ok) {
                    failure.store(true, std::memory_order_relaxed);
                    return;
                }
                core::Result<core::OwnedBuffer> r1 =
                    RunMigrationChain(kKtexSchemaId, 0u, std::move(b1));
                if (!r1.IsOk() || r1.value.size != wantXor.size() ||
                    !BytesEqual(r1.value.data, wantXor.data(), wantXor.size())) {
                    failure.store(true, std::memory_order_relaxed);
                    return;
                }
                ok_count.fetch_add(1, std::memory_order_relaxed);

                // 并发①：kmesh 链（AppendFn）——期望 = 载荷 + 尾随标记。
                core::OwnedBuffer b2 = MakeBuffer(in, &ok);
                if (!ok) {
                    failure.store(true, std::memory_order_relaxed);
                    return;
                }
                const core::Result<core::OwnedBuffer> r2 =
                    RunMigrationChain(kKmeshSchemaId, 0u, std::move(b2));
                if (!r2.IsOk() || r2.value.size != wantIn.size() + 4 ||
                    !BytesEqual(r2.value.data, wantIn.data(), wantIn.size()) ||
                    !BytesEqual(r2.value.data + wantIn.size(), kAppendMarker, 4)) {
                    failure.store(true, std::memory_order_relaxed);
                    return;
                }
                ok_count.fetch_add(1, std::memory_order_relaxed);

                // 并发②：同键（kKtexSchemaId,0）多线程重复执行 —— 无状态链执行器
                // 结果逐字节一致（去重 = AS-2 职责，SKIP-4；此处承接行为面）。
                core::OwnedBuffer b3 = MakeBuffer(in, &ok);
                if (!ok) {
                    failure.store(true, std::memory_order_relaxed);
                    return;
                }
                const core::Result<core::OwnedBuffer> r3 =
                    RunMigrationChain(kKtexSchemaId, 0u, std::move(b3));
                if (!r3.IsOk() || r3.value.size != wantXor.size() || // 主会话直修（gate）：同键 XorFn 期望 = 载荷 XOR 0x5A（原比对 wantIn 有误）
                    !BytesEqual(r3.value.data, wantXor.data(), wantXor.size())) {
                    failure.store(true, std::memory_order_relaxed);
                    return;
                }
                ok_count.fetch_add(1, std::memory_order_relaxed);

                // 并发直通：fromVer==vCurrent 零拷贝并发（指针等价）。
                core::OwnedBuffer b4 = MakeBuffer(in, &ok);
                if (!ok) {
                    failure.store(true, std::memory_order_relaxed);
                    return;
                }
                u8* const raw = b4.data;
                const core::Result<core::OwnedBuffer> r4 =
                    RunMigrationChain(kKtexSchemaId, 1u, std::move(b4));
                if (!r4.IsOk() || r4.value.data != raw) {
                    failure.store(true, std::memory_order_relaxed);
                    return;
                }
                ok_count.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (int t = 0; t < kThreads; ++t) {
        workers[t].join();
    }
    REQUIRE(failure.load() == false); // 截止超时/对账失败统一收束
    REQUIRE(ok_count.load() == static_cast<u64>(kThreads) * kStressScale * 4u);
    MigratorRegistryFresh();
}

// =============================================================================
// t12 [stress] 性能①：1GB 级单级链回归基准（全量档）+ 整链幂等双跑断言 +
//      直通 O(1) 探针（v1→v3 链形态 SKIP-1——口径-1）
// =============================================================================
TEST_CASE("asset_mig t12 大缓冲链基准与直通O1探针", "[asset_mig][stress]") {
    REQUIRE(EnsureHeapReady());
    MigratorRegistryFresh();
    g_fn_calls.store(0);

    REQUIRE(RegisterMigratorStorage(kKtexSchemaId, 0, 1, XorFn) == core::kErrorOk);

    // 链执行基准 + 完成性（deadline 截止；全量档 1GB——§8 性能行承接形态）。
    bool ok = false;
    {
        core::OwnedBuffer in = MakePatternBuffer(kStressBytes, 0x3C, &ok);
        REQUIRE(ok);
        const Clock::time_point start = Clock::now();
        core::Result<core::OwnedBuffer> r1 = RunMigrationChain(kKtexSchemaId, 0u, std::move(in));
        // 主会话直修（gate）：t12 幂等双跑段 r1/r2 均 Free 出账，去 const（asset-B persistence 同型先例）
        const u64 elapsed = static_cast<u64>(
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
        REQUIRE(r1.IsOk());
        REQUIRE(r1.value.tag == core::MemTag::Asset);
        REQUIRE(r1.value.size == kStressBytes);
        REQUIRE(BytesEqualValue(r1.value.data, kStressBytes, static_cast<u8>(0x3C ^ kXorKey)));
        REQUIRE(elapsed < kStressDeadlineSeconds * 1000u); // 完成性预算（非严格 perf 断言）

        // 整链幂等双跑断言（大缓冲形态）：同输入第二跑逐字节一致。
        core::OwnedBuffer in2 = MakePatternBuffer(kStressBytes, 0x3C, &ok);
        REQUIRE(ok);
        core::Result<core::OwnedBuffer> r2 = // 主会话直修（gate）：const 传播使 value.Free()（非 const）编译失败——仅去声明限定符，断言零改动（asset-B persistence 同型先例）
            RunMigrationChain(kKtexSchemaId, 0u, std::move(in2));
        REQUIRE(r2.IsOk());
        REQUIRE(r2.value.size == kStressBytes);
        REQUIRE(BytesEqual(r1.value.data, r2.value.data, kStressBytes));
        r2.value.Free();
        r1.value.Free();
    }

    // 直通 O(1) 探针：fromVer==vCurrent 大缓冲 → 指针等价 + 近零耗时。
    {
        core::OwnedBuffer big = MakePatternBuffer(kBigBytesProbe, 0x77, &ok);
        REQUIRE(ok);
        u8* const raw = big.data;
        const Clock::time_point start = Clock::now();
        const core::Result<core::OwnedBuffer> r =
            RunMigrationChain(kKtexSchemaId, 1u, std::move(big));
        const u64 elapsed_us = static_cast<u64>(
            std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
        REQUIRE(r.IsOk());
        REQUIRE(r.value.data == raw); // 零拷贝（O(1) 直通的结构证据）
        REQUIRE(r.value.size == kBigBytesProbe);
        REQUIRE(elapsed_us < 100000u); // <100ms 宽裕上界（探针防退化，非 perf 预算）
        REQUIRE(g_fn_calls.load() == 2); // 直通零 fn 调用（此前两跑 = 2 次）
    }
    MigratorRegistryFresh();
}

// =============================================================================
// DEBUG 断言陷阱段（DEBUG-only，默认构建不编译）：
// trap-1 冻结后重注册（详设 §2.9「重注册仅初始化期」KASSERT，migrator.cpp:431）；
// trap-2 MigratorFn 输出 Tag 契约违例（migrator.cpp:478 KASSERT）。
// 验证方式：独立 TU -DASSET_MIGRATOR_TEST_ASSERT_TRAP + 不定义 NDEBUG 编译，
// 逐用例名过滤运行（abort 终止进程，退出码 134 / 信号 -6 = 通过）；RELEASE
// （NDEBUG，KESTREL_ASSERT_LEVEL 默认 Minimal）两断言仍生效（口径-7）。
// =============================================================================
#if defined(ASSET_MIGRATOR_TEST_ASSERT_TRAP)

core::Result<core::OwnedBuffer> TempTagFn(std::span<const u8> input, core::FrameArena&) {
    // Tag 契约违例注入（trap 段）：输出 Tag=Temp。
    core::Result<core::OwnedBuffer> r = EchoTransform(input);
    if (r.IsOk()) {
        r.value.tag = core::MemTag::Temp;
    }
    return r;
}

TEST_CASE("trap: asset_mig t13 冻结后重注册 KASSERT 拒绝", "[asset_mig][trap]") {
    REQUIRE(EnsureHeapReady());
    MigratorRegistryFresh();
    MigratorInit(); // 冻结（重注册仅初始化期）
    (void)RegisterMigratorStorage(kKtexSchemaId, 0, 1, EchoFn); // 应触发 KASSERT abort
    FAIL("不应到达：冻结后重注册应触发 KASSERT 终止（详设 §2.9）");
}

TEST_CASE("trap: asset_mig t14 MigratorFn 输出 Tag 契约违例 KASSERT", "[asset_mig][trap]") {
    REQUIRE(EnsureHeapReady());
    MigratorRegistryFresh();
    g_fn_calls.store(0);
    REQUIRE(RegisterMigratorStorage(kKtexSchemaId, 0, 1, TempTagFn) == core::kErrorOk);
    bool ok = false;
    core::OwnedBuffer b = MakeBuffer({0x01, 0x02}, &ok);
    REQUIRE(ok);
    const core::Result<core::OwnedBuffer> r = RunMigrationChain(kKtexSchemaId, 0u, std::move(b));
    (void)r; // 应于链内 Tag 校验 KASSERT abort（migrator.cpp:478）
    FAIL("不应到达：MigratorFn 输出 Tag≠Asset 应触发 KASSERT 终止");
}

#endif // ASSET_MIGRATOR_TEST_ASSERT_TRAP

} // namespace
