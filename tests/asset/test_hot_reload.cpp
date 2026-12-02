// =============================================================================
// Asset/hot_reload 叶（AS-8 热重载）· 单元测试（test_hot_reload.cpp）
// 依据：docs/asset/hot_reload_detailed_design.md §8 单元测试清单（权威；派发包
//       逐字内联——零再读纪律，本文件未回读详设/源码文档）
// 被测面：include/asset/hot_reload.hpp 模块内消费面契约 + src/asset/hot_reload.cpp
// harness 风格：同构 tests/asset/test_gpu_assembly.cpp（单 fixture EB-DEF-2 口径/
//       "asset_hr.tNN" 命名/用例 ↔ §8 清单映射/4 空格缩进/steady_clock 截止纪律）
//       + tests/asset/test_registry.cpp（EnsureHeapReady/MakeGuid/MakeFailureInfo）
//
// ============================ 运行口径声明（强制） ===========================
// 1. 单实例生命周期结构约束（EB-DEF-2 同构，test_gpu_assembly 先例）：本进程内
//    EventBusInit 与 HotReload::Init（内部 RegisterEvent(kAssetReloadedEventName)）
//    各只能成功一次——RegisterEvent 重名在 DEBUG 为 KASSERT 且 Shutdown 不复位
//    注册表。据此采用【单 fixture 一次性 Init + 逐用例 Start/Stop 周期】（Stop
//    幂等，订阅/队列/在途登记全量复位）；dropped_events_total_ 为累计计数，用例
//    内一律取 delta。每用例自持状态、零跨用例隐式依赖 → Catch2 默认随机序可直接
//    运行；--order decl 不适用；run_test.sh --per-case 逐用例隔离运行同样成立。
// 2. 时间限制（强制）：并发/轮询循环一律 steady_clock 截止时间（deadline 8s，
//    超时置失败标志后退出，无无限阻塞等待）；执行一律经 tools/run_test.sh 限时
//    （整进程 60s / --per-case 30s），TIMEOUT 视为失败：
//      tools/run_test.sh ./test_hot_reload
//      tools/run_test.sh ./test_hot_reload --per-case
// 3. 压力分档（v1.10 强制）：t13/t14/t15 带 [stress] 标签，迭代规模 = kStressScale
//    （调试档千级；-DSTRESS_FULL 切全量万级）；快闸门调试档，终局全闸门全量。
// 4. MPSC 消费端 DEBUG 线程绑定（实现侧注入义务）：PumpReloadQueue/HotReloadStop
//    必须与消费同线程（本文件全部主线程 [Game]）；OnWatchEvent 任意线程可入队
//    （t13 生产者线程直呼承载 THR-R03 面）。Registry 构造 settlement_pool 可空
//    （fixture 显式 nullptr 锚定）；KESTREL_HOT_RELOAD_DISABLED 档：Start 返回
//    0x0001'0007（tH 承载，主会话可 -DKESTREL_HOT_RELOAD_DISABLED 单独编档）。
// 5. 替身段口径（SKIP-1）：t04 的 Ready 翻转步以 registry 公开面 Transition 承接
//    （AS-5 装配消费面不在本 TU 黑盒可达域——LoadPipeline 成功链终态 = 装配消息
//    入队后 Record 停留 Loading）；零替身 TU，仅测试行为面替身步骤。
// 6. DEBUG 断言陷阱段（文件尾 #if defined(HOT_RELOAD_TEST_ASSERT_TRAP)，独立编译
//    档）：发布契约违例在 DEBUG KASSERT = std::abort()，不与正常用例同进程。
//    验证（退出码 134 / 信号 -6 = 通过，逐用例短跑每用例恰 1 指纹，
//    run_trap_tests EXPECT_GUARDS hot_reload = 2）：
//      ./test_hot_reload_asserts "asset_hr.trap*"
//    正常档 DEBUG/RELEASE 均不触发 KASSERT/abort（违约路径隔离于 trap/tx 条件分支）。
//
// ============================ 编译命令（主会话执行） =========================
// 派发契约命令（逐字）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/asset/test_hot_reload.cpp -o test_hot_reload
// 完整链接闭包（被测叶 + 依赖叶实现 + core 全量；math header-only）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -pthread \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_hot_reload.cpp \
//     src/asset/hot_reload.cpp src/asset/load_pipeline.cpp src/asset/registry.cpp \
//     src/asset/persistence.cpp src/asset/migrator.cpp src/asset/guid.cpp \
//     src/asset/decoders.cpp src/asset/loaders/ktex_stb_loader.cpp \
//     src/core/*.cpp src/core/*/*.cpp -o test_hot_reload
// 闭包注记：hot_reload.cpp 直调 LoadPipeline::ResubmitForReload（H-S2）→
//   load_pipeline.cpp 入链；其 RunMigrationChain/ReadAssetBlob 依赖 migrator.cpp/
//   persistence.cpp；guid.cpp 供 GuidToString；decoders.cpp 供 FixedStr256::Set；
//   gpu_assembly.cpp/eviction.cpp 不在闭包（仅头面类型消费，零符号引用）。
// 发布构建裁剪档（HR-5 A 编译层；全部用例双档兼容）：
//   clang++ ... -DKESTREL_HOT_RELOAD_DISABLED <闭包同上> -o test_hot_reload_disabled
// trap 档（独立 TU，不定义 NDEBUG；期望 SIGABRT 退出码 134 / -6 = 通过）：
//   clang++ ... -D HOT_RELOAD_TEST_ASSERT_TRAP <闭包同上> -o test_hot_reload_asserts
//
// 主会话闸门命令：
//   python3 tools/gate.py fast asset/hot_reload   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full asset/hot_reload   # 全闸门：DEBUG+RELEASE+trap 三态
//
// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常①贴图替换全链（<1s 预算）→ t04（真实管线 ResubmitForReload 全链 + Ready
//   替身步 + CommitAtomicReplace + PublishReloaded 订阅观测 + <2s CI 2× 容差锚）
// 正常②网格替换 <2s → t04（同链统一承载，资产类型差异注记口径）
// 正常③句柄不变（代际不递增）→ t04/t05（AllocErasedHandle 代际前后一致）
// 正常④渲染中旧数据本帧有效（07 C2）→ t04/t05（evictor 钩子捕获旧 blob 当次数据）
// 边界①同帧多事件同 Guid 合并 → t08（merged==2/triggered==2）
// 边界②在途再变更 → 排队不并发 → t09（deferred + Abort 收链后下一帧消化）
// 边界③watchRoots 多根注册 → t02（双根 Start Ok）
// 边界④替换恰在驱逐边界 CAS 拒绝重排队 → t06（Evicting 态 StateConflict +
//   版本/内容/evictor 零扰动 + 新产物 RAII 丢弃；重排队归调用方口径注记）
// 边界载荷环溢出覆盖（internal 补充）→ t12（257 次发布覆盖不静默）
// 边界 MPSC 256 满载合并丢弃（HR-1）→ t16（容量上界 + dropped 计数 + Stop 清空）
// 异常①新文件损坏 → 旧版保持 + Failed 可查 + 版本不递增 → t11（AbortReload 主语义）
// 异常②管线中段失败 → t07（真实管线坏资产注入 → PublishAndFlip 终态 + H-1 证据段）
// 异常③watchRoots 非法具名失败 → t02（空根集/不存在路径 → InvalidParam + 回滚）
// 异常④发布构建 NotSupported 语义 → tH（HR-5 A 双层，constexpr 双档分支）
// 并发①Watch 回调线程入队 vs [Game] Pump 消费（TSAN 面）→ t13 [stress]
// 并发②CommitAtomicReplace vs [Any] ReadLoadState 并发一致性 → t14 [stress]
// 并发③AssetReloaded 与 AssetLoaded 双发布点隔离 → t04（typeTag=2 运行面）+
//   t17（「AssetReloaded 仅本叶」源扫描双承载）
// 性能①1000 次连续替换版本单调 + 账本/句柄对账零泄漏 → t15 [stress]
// 集成①与 AS-3：ResubmitForReload 全链零分叉 → t04（真实管线直调 + NotFound/
//   StateConflict 透传面 t02/t09/t11 黑盒承载）
// 集成②与 AS-2：原子替换/version/发布契约 → t05
// 集成③与 AS-4：旧内容帧尾释放联动 → t04/t05（evictor 钩子行为面）
// 集成④与 AS-9：路径→GUID 反查 → t10（成功/失败/未登记/Null Guid 全分支）
// 合规（自建监视原语零出现/绕过管线直接替换零出现/事件双发布扫描/RAHI 零引用）
//   → t17（源文件 CountOccurrences 扫描）+ t01（常量镜像编译期锚）
//
// SKIP/对账注记：
//   SKIP-1 Ready 翻转执行面（AS-5 装配消费）黑盒不可达——t04 registry 公开面
//     Transition 替身步承接（口径 §5）；全链 Ready 段端到端归集成期。
//   SKIP-2 H-S1/H-S2 未注入缝 DEBUG 档黑盒不可达（EB-DEF-2：HotReload::Init
//     单进程一次 + RegisterEvent 重名 DEBUG 断言）→ tx 段承载（NDEBUG 档）；
//     裁剪档 tx 走 NotSupported 分支（H-S2 检查序在 NotSupported 之后）。
//   SKIP-3 重复 HotReloadStart（hot_reload.cpp :116 KASSERT 无 NDEBUG 包裹，
//     DEBUG/RELEASE 均 abort）→ trap 档外不承载，登记口径（实现 KASSERT 为
//     无条件档——与 eventbus 的 #ifndef NDEBUG 包裹风格不一致，观察项）。
//   SKIP-4 t07 翻转段已落地（H-1 修法 a：Sweep 终态三径清 Failed → ResubmitBridge
//     恢复 Ok + triggered 重建重载链 + ReadFailure 首发信息不可变锚定）；LP-S13
//     （load_pipeline PublishAndFlip 二次 PublishFailure 守卫）落地前该段运行会
//     abort（同源预期面），闸门验证待 LP-S13 落地后统一进行。
//   SKIP-5 同帧合并去重集满表（512 槽 ≥ 队列 256 上界）黑盒不可达（容量守恒）。
//   SKIP-6 缺陷候选②对应「AbortReload 对已终态记录直呼」DEBUG 必 abort（registry
//     二次发布守卫）→ trap01 承载（主会话裁定口径，登记-1）。
//
// ================== 缺陷/口径登记（比对设计契约 vs 实现） ====================
// 比对结论：1 项新缺陷候选（H-1），其余实现行为与冻结契约逐条一致（生命周期
//   Start/Stop 幂等/OnWatchEvent 仅入队/同帧合并/在途排队不并发/Ready CAS 拒绝/
//   evictor 单点/version 仅成功替换 +1/PublishFailure 先行冻结序/载荷环/满载丢弃
//   计数/迟到投递防御/HR-5 双层——全部对账通过）。
// 缺陷候选 H-1（中·回传 module-implementer 裁定）：SweepStaleInFlight 终态判定
//   面不含 Failed（hot_reload.cpp :528-545：stale = 记录 Unloaded || 票据失效）
//   ——AS-3 管线中段失败（PublishAndFlip → Failed）后在途登记滞留：同 Guid 后续
//   变更被永久排队（deferred 上限 256 后丢弃，HR-1），重载链无法重建，直到调用方
//   显式 Commit/Abort/Stop。契约依据：详设 §3「InFlightReload…随终态清除」/§5
//   失败行「Failed 记录可查（API-R04）」。黑盒证据 t07。连带：编排侧若对该记录
//   直呼 AbortReload，PublishFailure 先行序在 DEBUG 触发 registry 二次发布守卫
//   abort（trap01）——见登记-1。【建议】终态判定纳入 Failed（或编排契约明示
//   AS-11 对管线终态记录显式收链）。
// 登记-1（口径注记·主会话裁定承接，非缺陷）：AbortReload 双发布隔离——AbortReload
//   按冻结序 PublishFailure 先行→Transition(Loading→Failed)（:776-778）；若管线
//   已自行翻转终态（failure_published=true），二次失败发布由 registry「此后不可变」
//   配对守卫拒绝（DEBUG abort = trap01 黑盒证明；RELEASE 拒绝忽略）。语义安全依赖
//   AS-3 不双发 Failed 编排口径 + AS-11 编排先查态——按裁定承载 trap 守卫，不改判。
// 登记-2（非缺陷·H-S4）：旧 GPU 内容释放 Ledger 出账缺口随 R-S6/AS-11 波次统一
//   裁定——t04/t05 仅锚 evictor 钩子调用行为面，不承载账本断言。
// 登记-3（非缺陷·HR-5 A）：A 双层裁剪 = 编译期宏 + 运行时具名 NotSupported 拒绝
//   ——tH 承载；全部用例双档兼容（HR_REQUIRE_COMPILED_IN 守卫 + tH/tx 双分支）。
// 登记-4（非缺陷·H-S6）：HotReloadStop 仅拆订阅/清队列（丢弃计数上报）/清在途
//   登记（:445-469）；Cancelled 标记执行面归 AS-3 PipelineDrainAndStop——t03
//   承载丢弃计数面，Cancelled 语义不设用例。
// 登记-5（非缺陷）：Registry 构造 settlement_pool 可空（R-5 方案 A 降级口径）——
//   fixture 显式 nullptr 构造锚定（主会话注入义务）。
// 登记-6（非缺陷·H-S1）：ResolvePathToGuidFn 函数指针缝——注入面 t10 全分支承载；
//   未注入面归 tx（SKIP-2）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <unistd.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

#include "asset/hot_reload.hpp"

namespace fs = std::filesystem;
namespace asset = engine::asset;
namespace core = engine::core;

using core::u32;
using core::u64;
using core::u8;

// =============================================================================
// 压力分档（v1.10 强制）：调试档千级，-DSTRESS_FULL 切全量万级。
// =============================================================================
#if defined(STRESS_FULL)
inline constexpr u32 kStressScale = 10000u;
#else
inline constexpr u32 kStressScale = 1000u;
#endif

// 裁剪档守卫：KESTREL_HOT_RELOAD_DISABLED 档下依赖开发构建执行体的用例整体 SKIP。
#define HR_REQUIRE_COMPILED_IN()                                                              \
    if constexpr (!asset::kHotReloadCompiledIn) {                                            \
        WARN("KESTREL_HOT_RELOAD_DISABLED 档 SKIP：本用例依赖开发构建执行体（承载面归 asset_hr.tH）"); \
        return;                                                                              \
    }

namespace {

// ---- 错误码预期值（断言一律常量名锚定，禁字面量——主会话仲裁口径）--------------
constexpr core::ErrorCode kExpectMemoryInfra = 0x0014u;       // memory.cpp 重复 Init 占位段
constexpr core::ErrorCode kExpectNotFoundCore = 0x0001'0005u; // Core 通用段 NotFound（反查失败注入码）

// ---- 时间纪律（强制）：全部等待/轮询 steady_clock 截止时间 ---------------------
using SteadyClock = std::chrono::steady_clock;
constexpr std::chrono::seconds kWaitDeadline{8}; // 并发/轮询 worker 截止时间
constexpr std::chrono::milliseconds kPollStep{1};

bool DeadlineHit(const SteadyClock::time_point& tp) {
    return SteadyClock::now() >= tp;
}

// ---- 确定性测试数据源（test_registry MakeGuid 同口径）--------------------------
asset::Guid MakeGuid(u64 seq) {
    return asset::Guid{0xA55E7000'00000000ull + (seq >> 8), 0x0000'00FF'FFFF'0000ull + seq};
}

// FailureInfo 构造（公开字段直填 memcpy——零 FixedStr256::Set 符号依赖，test_registry
// 同口径；FixedStr256::Set 符号由闭包 decoders.cpp 另供 BadLoaderHook 消费）。
asset::FailureInfo MakeFailureInfo(core::ErrorCode code, std::string_view msg) {
    asset::FailureInfo f{};
    f.code = code;
    const std::size_t n =
        msg.size() < sizeof(f.message.chars) ? msg.size() : sizeof(f.message.chars) - 1;
    if (n > 0) {
        std::memcpy(f.message.chars, msg.data(), n);
    }
    f.message.size = static_cast<core::u32>(n);
    return f;
}

// ---- heap 就绪惯例（EnsureHeapReady 幂等，test_memory 先例）--------------------
bool EnsureHeapReady() {
    static bool s_ready = false;
    if (s_ready) {
        return true;
    }
    core::AllocProfile profile;
    profile.generalHeapBytes = u64{256} << 20;
    profile.emergencyReserveBytes = u64{16} << 20;
    const core::Result<void> r = core::GeneralHeapInit(profile);
    s_ready = r.IsOk() || r.error == kExpectMemoryInfra;
    return s_ready;
}

void EnsureIOMarked() {
    // THR-R04 登记入口：主线程承担 FileSystem 阻塞原语调用面（fixture 写盘/
    // OpenManifest；LoadPipeline IO 线程自行登记）。test_persistence 先例。
    core::platform_detail::MarkCurrentThreadAsIO();
}

// ---- 文本/哈希 helper（test_persistence 同口径）--------------------------------
std::string Hex16(u64 v) {
    char buf[17];
    for (int i = 15; i >= 0; --i) {
        buf[i] = "0123456789abcdef"[v & 0xFu];
        v >>= 4;
    }
    buf[16] = '\0';
    return std::string(buf, 16);
}

std::string Guid32(asset::Guid g) {
    return std::string(asset::GuidToString(g).View());
}

u64 HashBytes(const void* p, std::size_t n) {
    return asset::AssetContentHash(std::span<const u8>(static_cast<const u8*>(p), n));
}

// ---- 临时目录 fixture（test_persistence TempDir 同构）--------------------------
class TempDir {
public:
    TempDir() {
        static std::atomic<u32> seq{0};
        path_ = fs::temp_directory_path() /
                ("hr_ut_" + std::to_string(static_cast<long>(::getpid())) + "_" +
                 std::to_string(seq.fetch_add(1)));
        std::error_code ec;
        fs::create_directories(path_, ec);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    const fs::path& path() const { return path_; }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

private:
    fs::path path_;
};

// ---- 缓冲构造（MemAlloc 对齐契约 16——陷阱 #4；Tag=Asset 记账）------------------
core::OwnedBuffer MakeBuffer(std::size_t size, u8 fill) {
    core::OwnedBuffer b{};
    const u64 n = size == 0 ? 16u : static_cast<u64>(size); // size==0 → MemAlloc nullptr 契约规避
    b.data = static_cast<u8*>(core::MemAlloc(n, 16, core::MemTag::Asset));
    b.size = n;
    b.tag = core::MemTag::Asset;
    std::memset(b.data, static_cast<int>(fill), static_cast<std::size_t>(n));
    return b;
}

u64 AssetTagLiveBytes() noexcept {
    return core::MemQueryStats(core::MemTag::Asset).liveBytes;
}

// ---- KTEX 资产文件构造（persistence.hpp schema v1 布局；version=1 = vCurrent
//      直通零迁移，migrator.cpp :263-265）------------------------------------------
std::vector<u8> MakeKtexBytes(u8 fill, std::size_t payloadBytes) {
    std::vector<u8> bytes(sizeof(asset::VersionedAssetHeader) + payloadBytes);
    asset::VersionedAssetHeader header{};
    header.magic = asset::kKtexMagic;
    header.schemaId = asset::kKtexSchemaId;
    header.version = asset::kKtexVersionCurrent;
    header.flags = 0;
    std::memcpy(bytes.data(), &header, sizeof(header));
    std::memset(bytes.data() + sizeof(header), static_cast<int>(fill), payloadBytes);
    return bytes;
}

void WriteFileBytes(const fs::path& p, const std::vector<u8>& bytes) {
    REQUIRE(core::FileSystem::WriteFileBlocking(
                p.string(), std::span<const u8>(bytes.data(), bytes.size())) == core::kErrorOk);
}

// ---- Hook 桩（测试侧函数——被测叶仅存指针/经 config 消费，非替身 TU）------------
struct EvictCapture {
    std::mutex m;
    std::vector<const u8*> ptrs;
    std::vector<u8> firstBytes;

    void Record(const u8* p) {
        std::lock_guard lk(m);
        ptrs.push_back(p);
        firstBytes.push_back(p != nullptr ? *p : u8{0});
    }
    std::size_t Count() {
        std::lock_guard lk(m);
        return ptrs.size();
    }
};
EvictCapture g_evictor;

void TestEvictorHook(void* decodedBlock) {
    // [Game] 钩子契约（eviction R-S5 同构票据位）；捕获旧 blob 当次指针/首字节
    // ——「渲染中旧数据本帧有效」行为锚（07 C2；帧尾队列语义域在 AS-4，登记-2）。
    g_evictor.Record(static_cast<const u8*>(decodedBlock));
}

asset::DecodeResult GoodLoaderHook(const asset::DecodeContext& ctx) {
    // [IO] 桩：回显解码（cpuBlob 必填 + errorCtx 空 = 成功契约，decoders.hpp :62-64）。
    asset::DecodeResult r{};
    const u64 n = ctx.blob.size() == 0 ? 16u : static_cast<u64>(ctx.blob.size());
    r.cpuBlob.data = static_cast<u8*>(core::MemAlloc(n, 16, core::MemTag::Asset));
    r.cpuBlob.size = n;
    r.cpuBlob.tag = core::MemTag::Asset;
    if (ctx.blob.size() != 0) {
        std::memcpy(r.cpuBlob.data, ctx.blob.data(), static_cast<std::size_t>(n));
    } else {
        std::memset(r.cpuBlob.data, 0, static_cast<std::size_t>(n));
    }
    return r;
}

asset::DecodeResult BadLoaderHook(const asset::DecodeContext&) {
    // [IO] 桩：失败 = errorCtx 必填 + cpuBlob 空（API-R04 不静默）。
    asset::DecodeResult r{};
    r.errorCtx.Set("hr bad loader 注入失败（管线中段失败面）");
    return r;
}

// ---- 单 fixture（EB-DEF-2 结构约束，运行口径 §1）--------------------------------
struct Fixture {
    TempDir root;                               // 清单/资产注册区（进程级存活）
    core::FrameArena arena;                     // Pump 合并暂存（H-S7；主线程绑定）
    asset::Registry registry{256, nullptr};     // settlement_pool=nullptr（登记-5 锚定）
    asset::ManifestHandle manifest{};
    asset::LoadPipeline pipeline;
    asset::HotReload hot;
    asset::ResourceTypeId typeGood = asset::kResourceTypeInvalid;
    std::array<asset::LoadPipelineSchemaBinding, 1> bindings{};
    std::unordered_map<std::string, asset::Guid> pathMap; // H-S1 反查表（Init 后只读）
    asset::Guid guidTexA{}, guidTexB{}, guidBad{}, guidNullGuid{};
    asset::Guid guidPool[16]{};
    asset::Guid guidT5{}, guidT6{}, guidT11{}, guidT14{}, guidT15{}, guidTrap{};
    asset::RecordRef recTexA{}, recTexB{}, recBad{};
    asset::RecordRef recPool[16]{};
    asset::RecordRef recT5{}, recT6{}, recT11{}, recT14{}, recT15{};
    core::EventId reloadedId = 1; // 装配期首登记锚（注册制顺序分配自 1，
                                  // test_gpu_assembly :518 先例口径）
    bool ready = false;

    ~Fixture() {
        // Core watch 监视线程首帧轮询整根投递（平台域行为，非本叶缺陷）经
        // PublishWatchDelivery 非主线程 Publish 入 eventbus 队列；本 TU 不主动
        // DispatchPending（避免投递噪声污染用例 delta 口径）→ 退出时 bus 队列
        // 非空销毁触发 chan 守卫断言。析构面统一排空：此时全部 Watch 槽位已死亡
        // （各用例 StartedGuard Stop → UnwatchAll），平台转发回调 cb 为空，零副作用。
        (void)core::DispatchPending();
    }
};

Fixture* g_fx = nullptr;

// H-S1 反查桥接（ResolvePathToGuidFn 档位）：pathMap 命中 → Ok；未命中 → NotFound
// 具名失败（不静默，t10 消费）。
core::Result<asset::Guid> FixtureResolve(std::string_view path, void* /*user_data*/) {
    const auto& m = g_fx->pathMap;
    const auto it = m.find(std::string(path));
    if (it == m.end()) {
        return core::MakeErr<asset::Guid>(kExpectNotFoundCore, "hr 测试反查未命中（未登记读面）");
    }
    return core::MakeOk(it->second);
}

bool WaitForIoMessage(asset::LoadPipeline& p, const SteadyClock::time_point& deadline) {
    // 轮询 AS-3 装配消息到达（IO 段完成可观测锚；消息由本 helper 消费释放）。
    // 注意：PollAssemblyBatch(out, max) 为数组批量语义（out[count] 逐位写入）——
    // 单消息消费必须 max=1（陷阱注记：max>单对象容量 = 栈溢出破坏堆）。
    asset::GpuAssemblyMessage msg;
    while (!DeadlineHit(deadline)) {
        if (p.PollAssemblyBatch(&msg, 1) > 0) {
            return true; // msg 析构释放解码产物
        }
        if (g_fx != nullptr &&
            g_fx->registry.ReadLoadState(g_fx->recTexA) == asset::LoadState::Failed) {
            return false; // 失败链早退（不无限等待）
        }
        std::this_thread::sleep_for(kPollStep);
    }
    return false; // 超时 = 失败（TIMEOUT 纪律）
}

bool WaitUntilState(asset::Registry& reg, asset::RecordRef rec, asset::LoadState want,
                    const SteadyClock::time_point& deadline) {
    while (!DeadlineHit(deadline)) {
        if (reg.ReadLoadState(rec) == want) {
            return true;
        }
        std::this_thread::sleep_for(kPollStep);
    }
    return false; // 超时 = 失败（TIMEOUT 纪律）
}

void DrainAssemblyMessages(asset::LoadPipeline& p) {
    // 排空跨用例异步积压的装配消息（IO 完成时机不定；消息 cpuBlob = Asset tag）——
    // 账本对账用例基准点前清零跨用例噪声，使差值完全归因本用例。
    // 两相口径：排水 → 10ms 静默窗口（前序用例 IO 收尾）→ 二次排水。此后零新
    // 消息（前序工作项全部终态，本用例不触发管线）。
    // 注意：PollAssemblyBatch(out, max) 为数组批量语义——out 为定长消息数组。
    std::array<asset::GpuAssemblyMessage, 16> msgs{};
    const auto drain = [&]() {
        const auto deadline = SteadyClock::now() + kWaitDeadline;
        while (!DeadlineHit(deadline)) {
            if (p.PollAssemblyBatch(msgs.data(), static_cast<core::u32>(msgs.size())) == 0) {
                return;
            }
        }
    };
    drain();
    std::this_thread::sleep_for(std::chrono::milliseconds{10});
    drain();
}

void DriveToReady(asset::Registry& reg, asset::RecordRef rec) {
    // 测试侧状态驱动（registry 公开 CAS 面：from 匹配即 Ok）。
    REQUIRE(reg.Transition(rec, asset::LoadState::Unloaded, asset::LoadState::Loading) == core::kErrorOk);
    REQUIRE(reg.Transition(rec, asset::LoadState::Loading, asset::LoadState::Ready) == core::kErrorOk);
}

void OnEvent(asset::HotReload& hot, std::string_view path) {
    // OnWatchEvent [Core Watch 回调线程] 直注入（本叶事件链入口；票据位本叶零消费）。
    core::WatchEvent ev{};
    ev.token = core::WatchToken::Null();
    ev.kind = core::WatchEventKind::Modified;
    ev.path = std::string(path);
    hot.OnWatchEvent(std::move(ev));
}

bool EnsureFixture() {
    if (g_fx != nullptr && g_fx->ready) {
        return true;
    }
    REQUIRE(EnsureHeapReady());
    core::EventBusInit(1024); // 容量 2 的幂（EB-DEF-1）；单进程单次（运行口径 §1）
    //【主会话直修 2026-12-02】构造序前置：Bus() 静态必须先于 Fixture 构造（原序 fx 先建
    // → bus 后建 → 退出期 bus 先析构 → ~Fixture 排空 DispatchPending 踩已死 MPSCQueue
    // → SIGSEGV/use-after-free，ASAN 实证）——静态析构逆序 = 构造序，bus 先建则退出期
    // 最后析构，~Fixture 排空面（自通报陷阱 2 的正确承载）方为安全。
    static Fixture fx;
    g_fx = &fx;
    EnsureIOMarked();
    REQUIRE(fx.arena.Init(u64{1} << 20));

    // ---- Guid/Record 预登记（全部经 AS-2 主索引；LookupTypeByGuid 可回寻）----
    fx.guidTexA = MakeGuid(1);
    fx.guidTexB = MakeGuid(2);
    fx.guidBad = MakeGuid(3);
    fx.guidNullGuid = asset::Guid::Null();
    for (u32 i = 0; i < 16; ++i) {
        fx.guidPool[i] = MakeGuid(10 + i);
    }
    fx.guidT5 = MakeGuid(30);
    fx.guidT6 = MakeGuid(31);
    fx.guidT11 = MakeGuid(32);
    fx.guidT14 = MakeGuid(33);
    fx.guidT15 = MakeGuid(34);
    fx.guidTrap = MakeGuid(90);

    fx.recTexA = fx.registry.RecordCreate(fx.guidTexA, {}, asset::LoadFlags{});
    REQUIRE(fx.recTexA.IsValid());
    fx.recTexB = fx.registry.RecordCreate(fx.guidTexB, {}, asset::LoadFlags{});
    REQUIRE(fx.recTexB.IsValid());
    fx.recBad = fx.registry.RecordCreate(fx.guidBad, {}, asset::LoadFlags{});
    REQUIRE(fx.recBad.IsValid());
    for (u32 i = 0; i < 16; ++i) {
        fx.recPool[i] = fx.registry.RecordCreate(fx.guidPool[i], {}, asset::LoadFlags{});
        REQUIRE(fx.recPool[i].IsValid());
    }
    fx.recT5 = fx.registry.RecordCreate(fx.guidT5, {}, asset::LoadFlags{});
    REQUIRE(fx.recT5.IsValid());
    fx.recT6 = fx.registry.RecordCreate(fx.guidT6, {}, asset::LoadFlags{});
    REQUIRE(fx.recT6.IsValid());
    fx.recT11 = fx.registry.RecordCreate(fx.guidT11, {}, asset::LoadFlags{});
    REQUIRE(fx.recT11.IsValid());
    fx.recT14 = fx.registry.RecordCreate(fx.guidT14, {}, asset::LoadFlags{});
    REQUIRE(fx.recT14.IsValid());
    fx.recT15 = fx.registry.RecordCreate(fx.guidT15, {}, asset::LoadFlags{});
    REQUIRE(fx.recT15.IsValid());

    // ---- 类型注册（T-1 表达位：share 0.5×2 = 1.0 恰顶）--------------------------
    asset::ResourceTypeDesc good{};
    good.name = "hr.good";
    good.memoryBudgetShare = 0.5f;
    good.loader = &GoodLoaderHook;
    good.gpuAssembler = nullptr; // CPU-only 直通
    good.evictor = &TestEvictorHook;
    const core::Result<asset::ResourceTypeId> tg = fx.registry.RegisterTypeStorage(good);
    REQUIRE(tg.IsOk());
    fx.typeGood = tg.value;

    // ---- 清单/资产文件 fixture（全部经引擎写面，DEBUG THR-R04 豁免已登记）------
    std::string manifest = "# kengine asset manifest（PS-5 方案 A 文本形态）\n\n";
    manifest += "kasset-manifest v1\nformat 0x00020100\nversion 1\n";
    const auto addEntry = [&manifest](asset::Guid g, const std::string& name,
                                      const std::vector<u8>& bytes) {
        WriteFileBytes(g_fx->root.path() / name, bytes);
        manifest += "asset " + Guid32(g) + " file " + name + " offset 0 length " +
                    std::to_string(bytes.size()) + " hash " +
                    Hex16(HashBytes(bytes.data(), bytes.size())) + "\n";
    };
    addEntry(fx.guidTexA, "tex_a.ktex", MakeKtexBytes(0xA1, 64));
    addEntry(fx.guidTexB, "tex_b.ktex", MakeKtexBytes(0xB2, 64));
    addEntry(fx.guidBad, "bad.ktex", std::vector<u8>{0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                                                     0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F}); // 无魔数 → 头解析失败
    addEntry(fx.guidT11, "t11.ktex", MakeKtexBytes(0xE1, 32)); // t11 AbortReload 链专用（IO 成功链，
                                                               // 避免 Failed 记录二读 NotFound 二次发布 DEBUG 守卫面）
    for (u32 i = 0; i < 16; ++i) {
        addEntry(fx.guidPool[i], "u" + std::to_string(i) + ".ktex",
                 MakeKtexBytes(static_cast<u8>(0x10 + i), 32));
    }
    WriteFileBytes(fx.root.path() / "manifest.txt",
                   std::vector<u8>(manifest.begin(), manifest.end()));

    const core::Result<asset::ManifestHandle> opened = asset::OpenManifest(fx.root.path().string());
    REQUIRE(opened.IsOk());
    fx.manifest = opened.value;
    REQUIRE(fx.manifest.IsValid());

    // ---- AS-3 管线启动（真实管线：ResubmitForReload 全链零分叉承载）------------
    fx.bindings = {asset::LoadPipelineSchemaBinding{asset::kKtexSchemaId, fx.typeGood}};
    asset::LoadPipelineConfig pc{};
    pc.registry = &fx.registry;
    pc.manifest = fx.manifest;
    pc.ioThreadQuota = asset::kPipelineDefaultIoThreads;
    pc.schemaBindings = std::span<const asset::LoadPipelineSchemaBinding>(fx.bindings.data(),
                                                                          fx.bindings.size());
    REQUIRE(fx.pipeline.PipelineStart(pc) == core::kErrorOk);

    // ---- H-S1 反查表（Init 后只读）---------------------------------------------
    fx.pathMap.emplace("tex_a.ktex", fx.guidTexA);
    fx.pathMap.emplace("tex_b.ktex", fx.guidTexB);
    fx.pathMap.emplace("bad.ktex", fx.guidBad);
    fx.pathMap.emplace("t11.ktex", fx.guidT11);
    fx.pathMap.emplace("null.ktex", fx.guidNullGuid);
    for (u32 i = 0; i < 16; ++i) {
        fx.pathMap.emplace("u" + std::to_string(i) + ".ktex", fx.guidPool[i]);
    }

    // ---- 本叶 Init（单进程一次；RegisterEvent("asset.asset_reloaded") = id 1）----
    const asset::HotReloadConfig cfg{&fx.registry, &fx.pipeline, &FixtureResolve, nullptr,
                                     asset::kHotReloadMaxInFlight};
    REQUIRE(fx.hot.Init(cfg) == core::kErrorOk);

    fx.ready = true;
    return true;
}

// Start/Stop 周期守卫（Stop 幂等——漏 Stop 用例析构兜底复位）。
struct StartedGuard {
    asset::HotReload& hot;
    explicit StartedGuard(asset::HotReload& h) : hot(h) {}
    ~StartedGuard() {
        hot.HotReloadStop();
        // Core watch 监视线程首帧轮询整根投递（平台域行为）经非主线程 Publish 入
        // eventbus 队列；本 TU 不主动 DispatchPending（避免投递噪声污染用例 delta
        // 口径）→ 残量归退出期。此处统一排空：Stop 后全部 Watch 槽位已死亡，平台
        // 转发回调 cb 为空，零副作用。不在 fixture 析构面排空——Bus() 静态构造序
        // 在 Fixture 之后，退出期其析构先于 ~Fixture（chan 非空销毁守卫先触发）。
        (void)core::DispatchPending();
    }
};

std::string ReadSourceFile(const char* relPath) {
    std::ifstream in(relPath, std::ios::binary);
    REQUIRE(in.is_open()); // 闸门工作目录 = 项目根（test_gpu_assembly 先例口径）
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    return content;
}

u64 CountOccurrences(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) {
        return 0;
    }
    u64 count = 0;
    for (std::size_t pos = haystack.find(needle); pos != std::string_view::npos;
         pos = haystack.find(needle, pos + needle.size())) {
        ++count;
    }
    return count;
}

// AssetReloaded 载荷镜像（impl ReloadedPayload{Guid, u32}：16B + 4B，size 24）。
struct ReloadedPayloadMirror {
    u64 hi = 0;
    u64 lo = 0;
    u32 version = 0;
};

struct ReloadedCapture {
    std::mutex m;
    std::vector<ReloadedPayloadMirror> payloads;
    std::vector<core::EventId> ids;
    std::vector<core::u16> typeTags;

    void Record(const core::Event& ev) {
        ReloadedPayloadMirror p{};
        if (ev.payload.size() >= sizeof(ReloadedPayloadMirror)) {
            std::memcpy(&p, ev.payload.data(), sizeof(ReloadedPayloadMirror));
        }
        std::lock_guard lk(m);
        payloads.push_back(p);
        ids.push_back(ev.id);
        typeTags.push_back(ev.typeTag);
    }
};

} // namespace

// =============================================================================
// asset_hr.t01 —— 合规锚点（常量镜像 + 签名档位 + HR-5 编译位运行期镜像）
// §8 合规行：编译期部分以文件级 static_assert 承载（见下），全仓符号 grep 归主会话
// 闸门。本用例承载运行期镜像值。
// =============================================================================
static_assert(asset::kErrorHotReloadNotSupported == 0x0001'0007u,
              "H-S3 镜像锚：发布构建具名 NotSupported 复用 Core 通用段 0x0001'0007"
              "（先例 = platform kErrNotSupported，非私增编号）");
static_assert(asset::kAssetReloadedEventTypeTag == 2u,
              "事件 typeTag 隔离锚：1 = AssetLoaded 已占用（gpu_assembly GA-2），"
              "AssetReloaded = 2（双发布点隔离）");
static_assert(asset::kAssetReloadedEventName == "asset.asset_reloaded",
              "eventbus 注册名锚（GA-2 方案 A 同构）");
static_assert(asset::kHotReloadQueueCapacity == 256u &&
                  (asset::kHotReloadQueueCapacity & (asset::kHotReloadQueueCapacity - 1u)) == 0u,
              "MPSC 有界容量 = 256 且 2 的幂（THR-R03 禁无界；chan pow2 游标回绕约束）");
static_assert(asset::kHotReloadMaxInFlight == 128u && asset::kHotReloadMaxDeferred == 256u &&
                  asset::kHotReloadDedupSlots == 512u &&
                  asset::kHotReloadPayloadRingSlots == 256u,
              "internal 容量锚：在途槽位 128 / 排队上限 256 / 去重集 512（≥队列上界，"
              "防满表死循环）/ 载荷环 256");
static_assert(std::is_same_v<decltype(&FixtureResolve), asset::ResolvePathToGuidFn>,
              "H-S1 反查桥接签名档位镜像：Result<Guid>(*)(string_view, void*)");

TEST_CASE("asset_hr.t01 合规锚点 常量镜像与 HR-5 编译位运行期镜像") {
    // HR-5 A 编译位运行期镜像（双档分支——裁剪档下 kHotReloadCompiledIn = false）
    if constexpr (asset::kHotReloadCompiledIn) {
        REQUIRE(asset::kHotReloadCompiledIn);
    } else {
        REQUIRE_FALSE(asset::kHotReloadCompiledIn);
    }
    // 事件登记锚：装配期首登记 = id 1（顺序分配自 1，eventbus §3 注册制稠密）
    REQUIRE(EnsureFixture());
    REQUIRE(g_fx->reloadedId == 1u);
    // Null Guid 谓词/相等纯函数联动（本叶 DedupInsert 前置拒绝依赖面）
    REQUIRE(asset::IsNull(asset::Guid::Null()));
    REQUIRE(asset::GuidEquals(MakeGuid(1), MakeGuid(1)));
    REQUIRE_FALSE(asset::GuidEquals(MakeGuid(1), MakeGuid(2)));
}

// =============================================================================
// asset_hr.t02 —— 生命周期与订阅管理（§8 边界③ + 异常③ + §5 watchRoots 非法行）
// 未启动降级面（Pump 空报表/迟到投递丢弃计数）→ 空根集拒绝 → 非法路径拒绝 →
// 多根注册 Ok → Stop 后重建 Ok。
// =============================================================================
TEST_CASE("asset_hr.t02 生命周期与订阅管理 多根注册与非法根具名失败") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    const std::string rootStr = g_fx->root.path().string(); // 存活于用例域（禁悬垂临时）
    const std::string_view fxRoot(rootStr);

    // ---- 未启动降级面：Pump = 空报表（关停态请求，不崩溃，hot_reload.cpp :633）----
    const asset::HotReloadFrameCtx ctx{&g_fx->arena};
    const asset::ReloadPumpReport idle = hot.PumpReloadQueue(ctx);
    REQUIRE(idle.consumed == 0u);
    REQUIRE(idle.merged == 0u);
    REQUIRE(idle.triggered == 0u);
    REQUIRE(idle.deferred == 0u);
    REQUIRE(idle.dropped == 0u);

    // ---- 未启动迟到投递：丢弃 + 计数（:474-477，API-R04 不静默）------------------
    const u64 dropBase = hot.DroppedEventCount();
    OnEvent(hot, "u0.ktex");
    REQUIRE(hot.DroppedEventCount() == dropBase + 1u);

    // ---- 空根集 = 具名失败（不静默空订阅，详设 §5）-------------------------------
    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{}) ==
            asset::kErrorAssetInvalidParam);

    // ---- 非法路径根 = Null 票据 → 具名失败并回滚（:429-434）----------------------
    const std::string_view bogus("hr_nonexistent_root_xyz_definitely_absent");
    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&bogus, 1}) ==
            asset::kErrorAssetInvalidParam);

    // ---- 多根注册 Ok（边界③）；启动后 Pump 仍空报表（无事件）---------------------
    {
        TempDir secondRoot;
        const std::string secondStr = secondRoot.path().string();
        const std::string_view roots[2] = {fxRoot, std::string_view(secondStr)};
        REQUIRE(hot.HotReloadStart(std::span<const std::string_view>(roots, 2)) == core::kErrorOk);
        const asset::ReloadPumpReport idle2 = hot.PumpReloadQueue(ctx);
        REQUIRE(idle2.consumed == 0u);
        REQUIRE(idle2.triggered == 0u);
    }
    hot.HotReloadStop();

    // ---- Stop 后：迟到投递丢弃 + Pump 空报表（幂等面）----------------------------
    OnEvent(hot, "u0.ktex");
    REQUIRE(hot.DroppedEventCount() == dropBase + 2u);
    const asset::ReloadPumpReport idle3 = hot.PumpReloadQueue(ctx);
    REQUIRE(idle3.consumed == 0u);
    hot.HotReloadStop(); // 幂等二次 Stop

    // ---- 回滚后复建：失败 Start 不泄漏（started_ 仍 false）→ 单根重建 Ok ---------
    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) == core::kErrorOk);
    hot.HotReloadStop();
}

// =============================================================================
// asset_hr.t03 —— HotReloadStop 队列清空丢弃计数 + 幂等（H-S6 登记-4：Cancelled
// 标记执行面归 AS-3 PipelineDrainAndStop，本叶仅登记面清除）
// =============================================================================
TEST_CASE("asset_hr.t03 Stop 队列清空丢弃计数与幂等") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    const std::string rootStr = g_fx->root.path().string(); // 存活于用例域（禁悬垂临时）
    const std::string_view fxRoot(rootStr);

    const u64 dropBase = hot.DroppedEventCount();
    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) == core::kErrorOk);

    OnEvent(hot, "u1.ktex");
    OnEvent(hot, "u1.ktex");
    OnEvent(hot, "u2.ktex");
    REQUIRE(hot.DroppedEventCount() == dropBase); // 在队事件不计丢弃

    hot.HotReloadStop(); // 队列清空：未处理事件丢弃并计数上报（详设 §4 关停行逐字）
    REQUIRE(hot.DroppedEventCount() == dropBase + 3u);

    // Stop 后迟到投递 + 幂等二次 Stop（计数不漂移）
    OnEvent(hot, "u2.ktex");
    REQUIRE(hot.DroppedEventCount() == dropBase + 4u);
    hot.HotReloadStop();
    REQUIRE(hot.DroppedEventCount() == dropBase + 4u);

    // Stop 后 Pump = 空报表（started_ false 降级面）
    const asset::HotReloadFrameCtx ctx{&g_fx->arena};
    const asset::ReloadPumpReport idle = hot.PumpReloadQueue(ctx);
    REQUIRE(idle.consumed == 0u);
    REQUIRE(idle.triggered == 0u);
}

// =============================================================================
// asset_hr.t04 —— 正常①贴图替换全链（§8 正常①②③④ + 集成①③ + 并发③发布面）
// Watch 事件→入队→Pump→真实 AS-3 管线 ResubmitForReload 重走 Loading→（装配消息
// 到达锚）→Ready 替身步（SKIP-1）→CommitAtomicReplace 原子替换→version+1→
// AssetReloaded 发布（typeTag=2 隔离锚）→ 句柄代际不变 + evictor 旧数据捕获 +
// <2s CI 宽松预算（§8 <1s 的 2× 容差）。
// =============================================================================
TEST_CASE("asset_hr.t04 贴图替换全链 真实管线重走与原子替换发布") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    asset::Registry& reg = g_fx->registry;
    const std::string rootStr = g_fx->root.path().string(); // 存活于用例域（禁悬垂临时）
    const std::string_view fxRoot(rootStr);
    const auto t0 = SteadyClock::now();

    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) == core::kErrorOk);
    StartedGuard guard(hot);

    const asset::RecordRef rec = g_fx->recTexA;
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Unloaded); // fixture 初态锚
    reg.SetVersion(rec, 5u);
    reg.SetCpuBlob(rec, MakeBuffer(32, 0xAB)); // 旧版本内容
    const u64 oldGpuHandle = 0x1234u;
    reg.WriteGpuHandles(rec, std::span<const u64>{&oldGpuHandle, 1}); // 旧 GPU 驻留（evictor 面）
    reg.NoteGpuResidency(rec, 4096u);
    const u64 evictBase = g_evictor.Count();
    const asset::ErasedLoadHandle eh1 = reg.AllocErasedHandle(rec);

    // ---- AssetReloaded 订阅观测（同步广播 = 主线程 Publish 即派发，THR-R02）----
    ReloadedCapture cap;
    const core::SubToken sub = core::Subscribe(
        g_fx->reloadedId, [&cap](const core::Event& ev) { cap.Record(ev); });
    REQUIRE(sub.IsValid());

    // ---- Watch 事件 → 入队 → Pump（反查命中 → ResubmitBridge 触发）--------------
    OnEvent(hot, "tex_a.ktex");
    const asset::HotReloadFrameCtx ctx{&g_fx->arena};
    const asset::ReloadPumpReport rep = hot.PumpReloadQueue(ctx);
    REQUIRE(rep.consumed == 1u);
    REQUIRE(rep.triggered == 1u);
    REQUIRE(rep.merged == 0u);
    REQUIRE(rep.deferred == 0u);
    REQUIRE(rep.dropped == 0u);

    // ---- 重走全链锚：Record Loading + IO 段完成（H-S2 冻结契约零分叉）-----------
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Loading);
    REQUIRE(WaitForIoMessage(g_fx->pipeline, t0 + kWaitDeadline)); // TIMEOUT 纪律
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Loading); // 成功链终态 = 装配消息入队
    // SKIP-1 替身步：AS-5 装配消费面不在本 TU 黑盒可达域——registry 公开面驱动翻转。
    REQUIRE(reg.Transition(rec, asset::LoadState::Loading, asset::LoadState::Ready) == core::kErrorOk);

    // ---- 在途登记防并发锚：commit 前同 Guid 再触发 = StateConflict --------------
    REQUIRE(hot.ResubmitBridge(g_fx->guidTexA).error == asset::kErrorAssetStateConflict);

    // ---- Ready 原子替换 → version+1 → AssetReloaded（唯一发布点）----------------
    REQUIRE(hot.CommitAtomicReplace(rec, MakeBuffer(48, 0xCD)) == core::kErrorOk);
    const auto elapsed = SteadyClock::now() - t0;
    REQUIRE(elapsed < std::chrono::seconds{2}); // §8 正常① <1s 预算 × 2 CI 容差

    REQUIRE(reg.ReadVersion(rec) == 6u);         // 仅成功替换 +1（ASSET-R05）
    REQUIRE(reg.ViewCpuBlob(rec).size() == 48u); // SetCpuBlob 一次性移交
    REQUIRE(reg.ViewCpuBlob(rec)[0] == 0xCDu);
    REQUIRE(reg.ViewGpuHandles(rec).size() == 1u); // 句柄集不被替换面触碰
    REQUIRE(reg.ReadGpuResidency(rec) == 4096u);
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Ready);

    // ---- 句柄不变断言（代际不递增；正常③）---------------------------------------
    const asset::ErasedLoadHandle eh2 = reg.AllocErasedHandle(rec);
    REQUIRE(eh2.generation == eh1.generation);
    REQUIRE(reg.ValidateErasedHandle(eh1).IsValid());

    // ---- evictor 钩子恰 1 次 + 旧数据本帧有效（07 C2 行为锚；登记-2 口径）--------
    REQUIRE(g_evictor.Count() == evictBase + 1u);
    REQUIRE(g_evictor.firstBytes.back() == 0xABu); // 钩子收到旧 blob 当次数据（帧尾前有效）

    // ---- AssetReloaded 发布（typeTag=2 隔离锚；并发③运行面）---------------------
    hot.PublishReloaded(g_fx->guidTexA, 6u);
    REQUIRE(cap.payloads.size() == 1u);
    REQUIRE(cap.ids.back() == g_fx->reloadedId);
    REQUIRE(cap.typeTags.back() == asset::kAssetReloadedEventTypeTag);
    REQUIRE(cap.payloads.back().hi == g_fx->guidTexA.hi);
    REQUIRE(cap.payloads.back().lo == g_fx->guidTexA.lo);
    REQUIRE(cap.payloads.back().version == 6u);

    // ---- 在途登记随终态清除（Commit 路径）：同 Guid 再触发恢复 Ok ----------------
    const core::Result<asset::SubmitTicket> re = hot.ResubmitBridge(g_fx->guidTexA);
    REQUIRE(re.IsOk());
    REQUIRE(re.value.IsValid());

    core::Unsubscribe(sub);
}

// =============================================================================
// asset_hr.t05 —— 集成②与 AS-2：原子替换/version/发布契约（§8 正常③④ + 集成③）
// 连续两次提交：version 单调 +1、代际不变、evictor 逐次捕获旧数据、内容移交。
// =============================================================================
TEST_CASE("asset_hr.t05 原子替换语义 连续提交与代际不变") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    asset::Registry& reg = g_fx->registry;

    const asset::RecordRef rec = g_fx->recT5;
    DriveToReady(reg, rec);
    reg.SetType(rec, g_fx->typeGood);
    reg.SetVersion(rec, 3u);
    DrainAssemblyMessages(g_fx->pipeline); // 跨用例装配消息噪声清零（账本口径）
    const u64 gpuHandle = 77u;
    reg.WriteGpuHandles(rec, std::span<const u64>{&gpuHandle, 1}); // 首写分配句柄向量（Asset tag）
    reg.NoteGpuResidency(rec, 512u);
    const u64 assetBase = AssetTagLiveBytes(); // 基准点：句柄向量入账后、初版内容入账前
                                               //（替换链 +16 → +24 → -24 净零归因）
    reg.SetCpuBlob(rec, MakeBuffer(16, 0x11));
    const u64 evictBase = g_evictor.Count();
    const asset::ErasedLoadHandle eh1 = reg.AllocErasedHandle(rec);

    // 第一次提交：旧 blob 0x11 → 新 0x22
    REQUIRE(hot.CommitAtomicReplace(rec, MakeBuffer(24, 0x22)) == core::kErrorOk);
    REQUIRE(reg.ReadVersion(rec) == 4u);
    REQUIRE(reg.ViewCpuBlob(rec)[0] == 0x22u);
    REQUIRE(g_evictor.Count() == evictBase + 1u);
    REQUIRE(g_evictor.firstBytes[evictBase] == 0x11u); // 旧数据本帧有效锚

    // 第二次提交：0x22 → 0x33（连续替换版本单调）
    REQUIRE(hot.CommitAtomicReplace(rec, MakeBuffer(24, 0x33)) == core::kErrorOk);
    REQUIRE(reg.ReadVersion(rec) == 5u);
    REQUIRE(reg.ViewCpuBlob(rec)[0] == 0x33u);
    REQUIRE(g_evictor.Count() == evictBase + 2u);
    REQUIRE(g_evictor.firstBytes[evictBase + 1] == 0x22u);

    // 代际/句柄不变（热重载不改变句柄——ASSET-R05/AS-2 语义）
    const asset::ErasedLoadHandle eh2 = reg.AllocErasedHandle(rec);
    REQUIRE(eh2.generation == eh1.generation);
    REQUIRE(reg.ValidateErasedHandle(eh1).IsValid());

    // 账本对账：替换链（初版 16B → 24B → 24B）move-assign 单点释放，末次内容随
    // FreeCpuBlob 归还 → Asset tag 净零增长
    reg.FreeCpuBlob(rec);
    REQUIRE(AssetTagLiveBytes() == assetBase);
}

// =============================================================================
// asset_hr.t06 —— 边界④替换恰在驱逐边界的 CAS 拒绝重排队（§8 边界④ + §5 竞争行）
// Evicting 态：Ready CAS 失败 → StateConflict 上抛、版本/内容/evictor 零扰动、
// 新产物 RAII 丢弃（newContent 失败路径析构释放）、重排队归调用方（口径注记）。
// =============================================================================
TEST_CASE("asset_hr.t06 驱逐边界 CAS 拒绝 旧版本保持原样") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    asset::Registry& reg = g_fx->registry;

    const asset::RecordRef rec = g_fx->recT6;
    DriveToReady(reg, rec);
    reg.SetType(rec, g_fx->typeGood);
    reg.SetVersion(rec, 9u);
    reg.SetCpuBlob(rec, MakeBuffer(16, 0x44));
    const u64 gpuHandle = 88u;
    reg.WriteGpuHandles(rec, std::span<const u64>{&gpuHandle, 1});
    DrainAssemblyMessages(g_fx->pipeline); // 跨用例装配消息噪声清零（账本口径）
    const u64 evictBase = g_evictor.Count();

    // 驱逐边界：Ready → Evicting（驱逐竞争窗口）
    REQUIRE(reg.Transition(rec, asset::LoadState::Ready, asset::LoadState::Evicting) == core::kErrorOk);

    const u64 assetBase = AssetTagLiveBytes();
    const core::ErrorCode r = hot.CommitAtomicReplace(rec, MakeBuffer(32, 0x55));
    REQUIRE(r == asset::kErrorAssetStateConflict); // Ready CAS 拒绝（R-S8 单字 CAS 口径）

    // 新产物 RAII 丢弃：函数参数面析构释放 → Asset tag 零净增（零泄漏对账）
    REQUIRE(AssetTagLiveBytes() == assetBase);

    // 旧版本保持原样（版本不递增/内容零触碰/evictor 零调用）
    REQUIRE(reg.ReadVersion(rec) == 9u);
    REQUIRE(reg.ViewCpuBlob(rec).size() == 16u);
    REQUIRE(reg.ViewCpuBlob(rec)[0] == 0x44u);
    REQUIRE(g_evictor.Count() == evictBase);
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Evicting);
    // 重排队归调用方（详设 §5 竞争行）——AS-11 编排面职责，本叶不代行（口径注记）。
}

// =============================================================================
// asset_hr.t07 —— 异常②管线中段失败（§8 异常② + H-1 修法 a 翻转段）
// 真实管线坏资产（无魔数头）注入 → PublishAndFlip 终态：Failed 可查 + 旧版保持
// + 版本不递增；Sweep 终态清除后可重建（H-1 修法 a：ResubmitBridge 恢复 Ok +
// 后续变更 triggered==1 重建重载链）+ LP-S13 口径（再败不双发、首发失败信息
// 保留——ReadFailure 锚定 VersionMismatch 不可变）。
// =============================================================================
TEST_CASE("asset_hr.t07 管线中段失败 终态可查与旧版保持") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    asset::Registry& reg = g_fx->registry;
    const std::string rootStr = g_fx->root.path().string(); // 存活于用例域（禁悬垂临时）
    const std::string_view fxRoot(rootStr);

    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) == core::kErrorOk);
    StartedGuard guard(hot);

    const asset::RecordRef rec = g_fx->recBad;
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Unloaded);
    reg.SetVersion(rec, 7u);
    reg.SetCpuBlob(rec, MakeBuffer(16, 0x66)); // 旧版本内容

    // 触发重载 → 管线中段失败（TryParseAssetHeader 失败 → VersionMismatch）
    OnEvent(hot, "bad.ktex");
    const asset::HotReloadFrameCtx ctx{&g_fx->arena};
    const asset::ReloadPumpReport rep = hot.PumpReloadQueue(ctx);
    REQUIRE(rep.triggered == 1u);

    // PublishAndFlip 终态（配对发布：Failed 可查，API-R04）
    REQUIRE(WaitUntilState(reg, rec, asset::LoadState::Failed, SteadyClock::now() + kWaitDeadline));
    const asset::FailureInfo f = reg.ReadFailure(rec);
    REQUIRE(f.code == asset::kErrorAssetVersionMismatch);
    REQUIRE_FALSE(f.message.IsEmpty());

    // 旧版本保持原样 + 版本不递增（ASSET-R05）
    REQUIRE(reg.ReadVersion(rec) == 7u);
    REQUIRE(reg.ViewCpuBlob(rec)[0] == 0x66u);
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Failed);

    // ---- H-1 修法 a 翻转段：Sweep 终态清除后可重建 ------------------------------
    // 全帧 Sweep 面跑过后（Failed 已入终态判定面）→ 同 Guid 直呼恢复 Ok（H-1 修法 a：
    // 终态三径 Unloaded/Failed/票据失效清除在途登记 → 重载链可重建）
    const asset::ReloadPumpReport sweep = hot.PumpReloadQueue(ctx);
    REQUIRE(sweep.consumed == 0u);
    REQUIRE(hot.ResubmitBridge(g_fx->guidBad).IsOk());

    // 再败终态归位（ResubmitBridge 重走管线 → 再败 Failed；LP-S13 落地后：
    // PublishAndFlip 不双发 DEBUG 守卫面），再 Pump 一帧清桥接重登的在途残留
    REQUIRE(WaitUntilState(reg, rec, asset::LoadState::Failed,
                           SteadyClock::now() + kWaitDeadline));
    const asset::ReloadPumpReport sweep2 = hot.PumpReloadQueue(ctx);
    REQUIRE(sweep2.consumed == 0u);

    // 后续变更重建重载链（不再永久排队：triggered 发生、deferred 零计数）
    OnEvent(hot, "bad.ktex");
    const asset::ReloadPumpReport rep2 = hot.PumpReloadQueue(ctx);
    REQUIRE(rep2.triggered == 1u);
    REQUIRE(rep2.deferred == 0u);

    // 第三次再败终态归位 + 首发失败信息不可变锚定（LP-S13 口径：再败不双发、
    // 首发 FailureInfo 保留——VersionMismatch 码不随重走覆盖）
    REQUIRE(WaitUntilState(reg, rec, asset::LoadState::Failed,
                           SteadyClock::now() + kWaitDeadline));
    REQUIRE(reg.ReadFailure(rec).code == asset::kErrorAssetVersionMismatch);
}

// =============================================================================
// asset_hr.t08 —— 边界①同帧多事件同 Guid 合并（HR-2 方案 A + H-S7 arena 暂存）
// 同帧 4 事件（3×A + 1×B）→ merged==2、triggered==2（A 一次重载 + B 一次）。
// =============================================================================
TEST_CASE("asset_hr.t08 同帧多事件同Guid合并 一次重载") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    asset::Registry& reg = g_fx->registry;
    const std::string rootStr = g_fx->root.path().string(); // 存活于用例域（禁悬垂临时）
    const std::string_view fxRoot(rootStr);

    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) == core::kErrorOk);
    StartedGuard guard(hot);

    g_fx->arena.Reset(); // 帧界复位（合并暂存 bump 面）
    OnEvent(hot, "u0.ktex");
    OnEvent(hot, "u0.ktex");
    OnEvent(hot, "u0.ktex");
    OnEvent(hot, "u1.ktex");

    const asset::HotReloadFrameCtx ctx{&g_fx->arena};
    const asset::ReloadPumpReport rep = hot.PumpReloadQueue(ctx);
    REQUIRE(rep.consumed == 4u);
    REQUIRE(rep.merged == 2u);    // 同帧同 Guid 合并去重（HR-2 方案 A）
    REQUIRE(rep.triggered == 2u); // A/B 各触发一次
    REQUIRE(rep.deferred == 0u);
    REQUIRE(rep.dropped == 0u);

    REQUIRE(reg.ReadLoadState(g_fx->recPool[0]) == asset::LoadState::Loading);
    REQUIRE(reg.ReadLoadState(g_fx->recPool[1]) == asset::LoadState::Loading);
}

// =============================================================================
// asset_hr.t09 —— 边界②在途重载时再变更 → 排队不并发 + AbortReload 收链后消化
// （§8 边界② + §5「在途完成后处理下一事件」）+ 异常①冻结序承载。
// =============================================================================
TEST_CASE("asset_hr.t09 在途再变更排队不并发 Abort收链后消化") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    asset::Registry& reg = g_fx->registry;
    const std::string rootStr = g_fx->root.path().string(); // 存活于用例域（禁悬垂临时）
    const std::string_view fxRoot(rootStr);

    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) == core::kErrorOk);
    StartedGuard guard(hot);

    const asset::RecordRef rec = g_fx->recTexB;
    reg.SetVersion(rec, 2u);
    reg.SetCpuBlob(rec, MakeBuffer(16, 0x77));

    // 帧一：触发（在途登记）
    OnEvent(hot, "tex_b.ktex");
    const asset::HotReloadFrameCtx ctx{&g_fx->arena};
    const asset::ReloadPumpReport rep1 = hot.PumpReloadQueue(ctx);
    REQUIRE(rep1.triggered == 1u);
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Loading);

    // 帧二：在途时再变更 → 排队不并发（登记表去重，详设 §5）
    OnEvent(hot, "tex_b.ktex");
    const asset::ReloadPumpReport rep2 = hot.PumpReloadQueue(ctx);
    REQUIRE(rep2.deferred == 1u);
    REQUIRE(rep2.triggered == 0u);

    // 帧三：仍在途 → 留队下帧再试（ProcessDeferred keep 径）。报表口径：deferred
    // 仅计新增 defer（TriggerReload 入队面）；keep 留队为静默面零计数——留存
    // 黑盒证明由帧四消化承载（Abort 清在途后 rep4.triggered==1）。
    const asset::ReloadPumpReport rep3 = hot.PumpReloadQueue(ctx);
    REQUIRE(rep3.consumed == 0u);
    REQUIRE(rep3.deferred == 0u);
    REQUIRE(rep3.triggered == 0u);

    // 直呼在途冲突锚（ResubmitBridge 不并发重载）
    REQUIRE(hot.ResubmitBridge(g_fx->guidTexB).error == asset::kErrorAssetStateConflict);

    // AbortReload 收链（管线成功链无失败发布 → PublishFailure 首发，DEBUG 安全；
    // 冻结序：PublishFailure 先行 → Loading→Failed，API-R04 Failed 可查）
    hot.AbortReload(rec, MakeFailureInfo(asset::kErrorAssetDecodeFailed, "t09 abort 收链"));
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Failed);
    const asset::FailureInfo f = reg.ReadFailure(rec);
    REQUIRE(f.code == asset::kErrorAssetDecodeFailed);
    REQUIRE(f.message.View() == "t09 abort 收链");
    REQUIRE(reg.ReadVersion(rec) == 2u);       // 版本号不递增
    REQUIRE(reg.ViewCpuBlob(rec)[0] == 0x77u); // Record 内容字段零触碰

    // 帧四：在途已清 → deferred 消化（重载链重建：Failed→Loading 重走）
    const asset::ReloadPumpReport rep4 = hot.PumpReloadQueue(ctx);
    REQUIRE(rep4.deferred == 0u);
    REQUIRE(rep4.triggered == 1u);
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Loading);
}

// =============================================================================
// asset_hr.t10 —— H-S7 合并降级径 + 集成④与 AS-9 反查全分支（§8 集成④ + H-S1）
// frame=nullptr → 逐事件直触发降级（合并面缺失不产生并发同 Guid——在途登记兜底）；
// 反查失败/Null Guid 拒绝 → dropped 计数（不静默）。
// =============================================================================
TEST_CASE("asset_hr.t10 合并降级径与反查全分支丢弃计数") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    const std::string rootStr = g_fx->root.path().string(); // 存活于用例域（禁悬垂临时）
    const std::string_view fxRoot(rootStr);

    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) == core::kErrorOk);
    StartedGuard guard(hot);

    // 降级径：frame=nullptr → 逐事件直触发（第二事件走在途排队）
    OnEvent(hot, "u3.ktex");
    OnEvent(hot, "u3.ktex");
    const asset::HotReloadFrameCtx nullCtx{nullptr};
    const asset::ReloadPumpReport rep1 = hot.PumpReloadQueue(nullCtx);
    REQUIRE(rep1.consumed == 2u);
    REQUIRE(rep1.merged == 0u);   // 无合并暂存 → 零合并
    REQUIRE(rep1.triggered == 1u); // 首事件触发
    REQUIRE(rep1.deferred == 1u);  // 次事件在途排队（不并发重载兜底）

    // 反查未命中 → NotFound 具名失败（H-S1 桥接失败链，dropped 计数不静默）
    OnEvent(hot, "no_such_file.ktex");
    const asset::ReloadPumpReport rep2 = hot.PumpReloadQueue(nullCtx);
    REQUIRE(rep2.consumed == 1u);
    REQUIRE(rep2.dropped == 1u);
    REQUIRE(rep2.triggered == 0u);

    // 反查命中 Null Guid → 拒绝丢弃（DedupInsert 前置拒绝链）
    OnEvent(hot, "null.ktex");
    const asset::ReloadPumpReport rep3 = hot.PumpReloadQueue(nullCtx);
    REQUIRE(rep3.consumed == 1u);
    REQUIRE(rep3.dropped == 1u);
    // 降级径语义锚（观察回归）：frame=nullptr 时 ProcessDeferred 在途重试面跳过
    // （重试计数不发生）——在途项保持 deferred 留队
    REQUIRE(rep3.deferred == 0u);

    // arena 径回归锚：在途项留队（keep 静默面零计数——报表口径同 t09 rep3 注）；
    // 仍不触发（recPool[3] 在途驻留：成功链终态 Loading 无 Ready 翻转执行面）。
    // 留存的黑盒消化证明归 t09 rep4（Abort 清在途后 triggered==1）承载。
    const asset::HotReloadFrameCtx arenaCtx{&g_fx->arena};
    const asset::ReloadPumpReport rep4 = hot.PumpReloadQueue(arenaCtx);
    REQUIRE(rep4.consumed == 0u);
    REQUIRE(rep4.deferred == 0u);
    REQUIRE(rep4.triggered == 0u);
}

// =============================================================================
// asset_hr.t11 —— 异常①新文件损坏 → AbortReload 主语义全链（§8 异常① + §5 失败行）
// 旧版保持 + Failed 可查（API-R04）+ 版本不递增 + 内容零触碰 + 在途登记随终态清除。
// =============================================================================
TEST_CASE("asset_hr.t11 AbortReload主语义 旧版保持与Failed可查") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    asset::Registry& reg = g_fx->registry;
    const std::string rootStr = g_fx->root.path().string(); // 存活于用例域（禁悬垂临时）
    const std::string_view fxRoot(rootStr);

    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) == core::kErrorOk);
    StartedGuard guard(hot);

    const asset::RecordRef rec = g_fx->recT11;
    reg.SetVersion(rec, 4u);
    reg.SetCpuBlob(rec, MakeBuffer(16, 0x88));

    // 经公开触发面在途化（ResubmitBridge = 编排触发位；在途登记入表；专用路径
    // t11.ktex 反查命中 guidT11——IO 成功链，AbortReload 首发 DEBUG 安全）
    OnEvent(hot, "t11.ktex");
    const asset::HotReloadFrameCtx ctx{&g_fx->arena};
    const asset::ReloadPumpReport rep = hot.PumpReloadQueue(ctx);
    REQUIRE(rep.triggered == 1u);
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Loading);
    REQUIRE(hot.ResubmitBridge(g_fx->guidT11).error == asset::kErrorAssetStateConflict); // 在途锚

    // 新文件损坏失败编排（AbortReload；管线成功链无失败发布 → 首发 DEBUG 安全）
    hot.AbortReload(rec, MakeFailureInfo(asset::kErrorAssetCorruptData, "t11 新文件损坏"));
    REQUIRE(reg.ReadLoadState(rec) == asset::LoadState::Failed);
    const asset::FailureInfo f = reg.ReadFailure(rec);
    REQUIRE(f.code == asset::kErrorAssetCorruptData);
    REQUIRE(f.message.View() == "t11 新文件损坏");
    REQUIRE(reg.ReadVersion(rec) == 4u);       // 版本号不递增
    REQUIRE(reg.ViewCpuBlob(rec)[0] == 0x88u); // 旧版本保持原样（内容字段零触碰）
    // Null 票据空值域承载（ReadFailure 失效票据 → 空 FailureInfo）
    REQUIRE(reg.ReadFailure(asset::RecordRef::Null()).code == core::kErrorOk);

    // 在途登记随终态清除（Abort 路径）：同 Guid 再触发恢复 Ok
    const core::Result<asset::SubmitTicket> re = hot.ResubmitBridge(g_fx->guidT11);
    REQUIRE(re.IsOk());
    REQUIRE(re.value.IsValid());
}

// =============================================================================
// asset_hr.t12 —— 边界载荷环溢出覆盖（internal 边界补充；§8 边界行扩展）
// 257 次连续发布 > kHotReloadPayloadRingSlots：覆盖告警不静默，同步广播逐事件
// 完整派发（载荷环游标回绕，C-ARB-5 发布者至帧末有效语义）。
// =============================================================================
TEST_CASE("asset_hr.t12 载荷环溢出覆盖 连续发布完整派发") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    const std::string rootStr = g_fx->root.path().string(); // 存活于用例域（禁悬垂临时）
    const std::string_view fxRoot(rootStr);

    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) == core::kErrorOk);
    StartedGuard guard(hot);

    // 帧界复位（Pump 入口复位载荷环游标）
    const asset::HotReloadFrameCtx ctx{&g_fx->arena};
    const asset::ReloadPumpReport rep = hot.PumpReloadQueue(ctx);
    REQUIRE(rep.consumed == 0u);

    ReloadedCapture cap;
    const core::SubToken sub = core::Subscribe(
        g_fx->reloadedId, [&cap](const core::Event& ev) { cap.Record(ev); });
    REQUIRE(sub.IsValid());

    constexpr u32 kPublishCount = asset::kHotReloadPayloadRingSlots + 1u; // 257 = 溢出 1
    for (u32 i = 0; i < kPublishCount; ++i) {
        hot.PublishReloaded(g_fx->guidPool[2], 100u + i);
    }
    REQUIRE(cap.payloads.size() == kPublishCount); // 同步广播逐事件完整派发
    REQUIRE(cap.typeTags.back() == asset::kAssetReloadedEventTypeTag);
    REQUIRE(cap.payloads.front().version == 100u);
    REQUIRE(cap.payloads.back().version == 100u + (kPublishCount - 1u));
    for (const auto& p : cap.payloads) {
        REQUIRE(p.hi == g_fx->guidPool[2].hi);
        REQUIRE(p.lo == g_fx->guidPool[2].lo);
    }
    core::Unsubscribe(sub);
}

// =============================================================================
// asset_hr.t13 —— 并发①（[stress]）Core Watch 回调线程入队与 [Game] Pump 消费
// （THR-R03/TSAN 面）：2 生产者线程 OnWatchEvent 直呼 vs 主线程 Pump 排水；
// 终态对账：pushed == consumed + dropped（队列满载丢弃，HR-1 有界面）。
// TSAN 归全闸门（时间纪律：deadline 8s）。
// =============================================================================
TEST_CASE("asset_hr.t13 stress 生产线程入队与Game线程消费对账", "[stress]") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    const std::string rootStr = g_fx->root.path().string(); // 存活于用例域（禁悬垂临时）
    const std::string_view fxRoot(rootStr);
    const auto deadline = SteadyClock::now() + kWaitDeadline;

    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) == core::kErrorOk);
    StartedGuard guard(hot);

    const u64 dropBase = hot.DroppedEventCount();
    std::atomic<u64> pushed{0};
    std::atomic<bool> producersDone{false};

    const auto producer = [&](u32) {
        // 陷阱 #8：线程参数按值捕获；OnWatchEvent [Core Watch 回调线程] 任意线程入队。
        // 规模封顶：每生产者恰 kStressScale 条（v1.10 压力分档；deadline 兜底）。
        for (u32 i = 0; i < kStressScale && !DeadlineHit(deadline); ++i) {
            OnEvent(hot, "u6.ktex");
            pushed.fetch_add(1, std::memory_order_relaxed);
            std::this_thread::sleep_for(std::chrono::microseconds{50});
        }
        producersDone.store(true, std::memory_order_release);
    };
    std::thread p1(producer, 1);
    std::thread p2(producer, 2);

    // [Game] 消费面：排水循环（同线程 Pump/Stop——chan DEBUG 绑定契约）
    u64 consumedTotal = 0;
    u64 triggeredTotal = 0;
    const asset::HotReloadFrameCtx ctx{&g_fx->arena};
    const auto pumpOnce = [&]() -> u64 {
        const asset::ReloadPumpReport rep = hot.PumpReloadQueue(ctx);
        consumedTotal += rep.consumed;
        triggeredTotal += rep.triggered;
        g_fx->arena.Reset(); // 帧界复位（合并暂存 bump，MEM-R02 帧内有效）
        return rep.consumed;
    };
    while (!DeadlineHit(deadline)) {
        const u64 c = pumpOnce();
        if (producersDone.load(std::memory_order_acquire) && c == 0u) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::microseconds{100});
    }
    p1.join();
    p2.join();

    // 终态排水（队列残量清零；TIMEOUT 视为失败）
    while (!DeadlineHit(deadline)) {
        if (pumpOnce() == 0u) {
            break;
        }
    }
    const u64 droppedDelta = hot.DroppedEventCount() - dropBase;
    // 对账守恒（THR-R03 有界面）：pushed = consumed + dropped + deferred 残量，
    // deferred 残量 ∈ [0, kHotReloadMaxDeferred]（同 Guid 首帧触发后其余排队，
    // 在途驻留不被 Stop 计数——清登记面），故双侧夹逼。
    REQUIRE(consumedTotal + droppedDelta <= pushed.load());
    REQUIRE(pushed.load() - consumedTotal - droppedDelta <= asset::kHotReloadMaxDeferred);
    REQUIRE(triggeredTotal >= 1u);        // 重载链至少触发一次
    REQUIRE_FALSE(DeadlineHit(deadline)); // 截止时间未破（无卡死）
}

// =============================================================================
// asset_hr.t14 —— 并发②（[stress]）CommitAtomicReplace 与 [Any] ReadLoadState
// 并发一致性（详设 §8 并发行）：提交面 [Game] 主线程版本单调；读面（工作线程）
// 状态恒 Ready + 版本观测单调不回退 + 值域收敛。
// =============================================================================
TEST_CASE("asset_hr.t14 stress 提交与读面并发一致性", "[stress]") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    asset::Registry& reg = g_fx->registry;
    const auto deadline = SteadyClock::now() + kWaitDeadline;

    const asset::RecordRef rec = g_fx->recT14;
    DriveToReady(reg, rec);
    reg.SetType(rec, g_fx->typeGood);
    reg.SetVersion(rec, 10u);
    reg.SetCpuBlob(rec, MakeBuffer(16, 0x99));

    std::atomic<bool> stopReaders{false};
    std::atomic<bool> violated{false};

    const auto reader = [&](u32) {
        u32 prev = 0;
        while (!stopReaders.load(std::memory_order_acquire) && !DeadlineHit(deadline)) {
            const asset::LoadState st = reg.ReadLoadState(rec); // [Any] 原子读
            const u32 v = reg.ReadVersion(rec);
            if (st != asset::LoadState::Ready || v < prev) {
                violated.store(true, std::memory_order_release);
                return;
            }
            prev = v;
            std::this_thread::yield();
        }
    };
    std::thread r1(reader, 1);
    std::thread r2(reader, 2);

    // [Game] 提交面：连续替换（版本单调 +1；CAS Ready→Ready 单字口径）
    for (u32 i = 0; i < kStressScale; ++i) {
        REQUIRE(hot.CommitAtomicReplace(rec, MakeBuffer(16, static_cast<u8>(i & 0xFFu))) == core::kErrorOk);
        REQUIRE(reg.ReadVersion(rec) == 10u + i + 1u);
        if (DeadlineHit(deadline)) {
            break; // 截止时间守卫（不无限等待）
        }
    }
    stopReaders.store(true, std::memory_order_release);
    r1.join();
    r2.join();

    REQUIRE_FALSE(violated.load()); // 读面状态/单调性一致
    REQUIRE(reg.ReadVersion(rec) == 10u + kStressScale);
    reg.FreeCpuBlob(rec);
}

// =============================================================================
// asset_hr.t15 —— 性能①（[stress]）1000 次连续替换版本单调 + 账本/句柄对账零泄漏
// （§8 性能行）：版本逐次单调 +1、代际不变、Asset tag 净零增长（SetCpuBlob
// move-assign 单点释放链对账）。
// =============================================================================
TEST_CASE("asset_hr.t15 stress 连续替换版本单调与账本零泄漏", "[stress]") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    asset::Registry& reg = g_fx->registry;
    const auto deadline = SteadyClock::now() + kWaitDeadline;

    const asset::RecordRef rec = g_fx->recT15;
    DriveToReady(reg, rec);
    reg.SetType(rec, g_fx->typeGood);
    reg.SetVersion(rec, 0u);
    DrainAssemblyMessages(g_fx->pipeline); // 跨用例装配消息噪声清零（账本口径）
    const u64 assetBase = AssetTagLiveBytes(); // 基准点：初版内容入账前（含链上全部缓冲）
    reg.SetCpuBlob(rec, MakeBuffer(16, 0x00));
    const asset::ErasedLoadHandle eh = reg.AllocErasedHandle(rec);

    for (u32 i = 0; i < kStressScale; ++i) {
        REQUIRE(hot.CommitAtomicReplace(rec, MakeBuffer(16, 0x77)) == core::kErrorOk);
        REQUIRE(reg.ReadVersion(rec) == i + 1u); // 版本单调递增（仅成功替换 +1）
        if (DeadlineHit(deadline)) {
            break;
        }
    }

    REQUIRE(reg.ReadVersion(rec) == kStressScale);
    // 句柄/代际对账（1000 次替换代际不递增——句柄不变红线）
    const asset::ErasedLoadHandle eh2 = reg.AllocErasedHandle(rec);
    REQUIRE(eh2.generation == eh.generation);
    REQUIRE(reg.ValidateErasedHandle(eh).IsValid());
    // 账本对账：替换链零泄漏（末次内容随 FreeCpuBlob 归还 → Asset tag 净零增长）
    reg.FreeCpuBlob(rec);
    REQUIRE(AssetTagLiveBytes() == assetBase);
    REQUIRE_FALSE(DeadlineHit(deadline)); // 无卡死（TIMEOUT 纪律）
}

// =============================================================================
// asset_hr.t16 —— 边界 MPSC 256 满载合并丢弃（HR-1 方案 A）+ Stop 清空计数
// （THR-R03 有界）：容量上界入队 + 超额拒绝 → dropped 计数；Stop 排空残量计数。
// =============================================================================
TEST_CASE("asset_hr.t16 队列满载合并丢弃与Stop清空计数") {
    HR_REQUIRE_COMPILED_IN();
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    const std::string rootStr = g_fx->root.path().string(); // 存活于用例域（禁悬垂临时）
    const std::string_view fxRoot(rootStr);

    const u64 dropBase = hot.DroppedEventCount();
    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) == core::kErrorOk);
    StartedGuard guard(hot);

    // 容量 256 入队 + 40 超额 → TryPush 拒绝合并丢弃（不阻塞生产者）
    constexpr u32 kPush = asset::kHotReloadQueueCapacity + 40u;
    for (u32 i = 0; i < kPush; ++i) {
        OnEvent(hot, "u7.ktex");
    }
    REQUIRE(hot.DroppedEventCount() == dropBase + (kPush - asset::kHotReloadQueueCapacity));

    // Stop 排空残量：256 条未处理事件丢弃计数上报（详设 §4 关停行）
    hot.HotReloadStop();
    REQUIRE(hot.DroppedEventCount() == dropBase + kPush);
}

// =============================================================================
// asset_hr.t17 —— 合规源扫描（§8 合规行；test_gpu_assembly 源扫描先例口径）
// 自建文件监视原语零出现（Watch 权在 Core）/ 绕过管线直接替换路径零出现 /
// 事件双发布扫描（AssetReloaded 仅本叶）/ RAHI 符号零引用。
// 注：源注释含「RAHI」大写词（契约锚引用），扫描目标为符号级 pattern。
// =============================================================================
TEST_CASE("asset_hr.t17 合规源扫描 零自建监视与唯一发布点") {
    REQUIRE(EnsureFixture()); // 双档可用（零被测执行体依赖）
    const std::string cpp = ReadSourceFile("src/asset/hot_reload.cpp");
    const std::string hpp = ReadSourceFile("include/asset/hot_reload.hpp");

    // 自建文件监视原语零出现（Watch 权在 Core——宪法 THR-R06/平台划界）
    CHECK(CountOccurrences(cpp, "inotify") == 0);
    CHECK(CountOccurrences(cpp, "kqueue") == 0);
    CHECK(CountOccurrences(cpp, "FSEvent") == 0);
    CHECK(CountOccurrences(cpp, "ReadDirectoryChanges") == 0);
    CHECK(CountOccurrences(cpp, "std::filesystem") == 0);
    CHECK(CountOccurrences(cpp, "directory_iterator") == 0);
    // Watch/Unwatch 权经 Core 单点（订阅注册仅 HotReloadStart 一处；调用形态级
    // pattern——含 core:: 前缀 + 开括号，注释面命中不计）
    CHECK(CountOccurrences(cpp, "core::FileSystem::Watch(") == 1);
    CHECK(CountOccurrences(cpp, "core::FileSystem::Unwatch(") == 1);

    // 绕过管线直接替换路径零出现（CommitAtomicReplace 为唯一 SetCpuBlob 调用点；
    // 调用形态级 pattern——注释面命中不计）
    CHECK(CountOccurrences(cpp, "SetCpuBlob(record") == 1);

    // 事件双发布扫描（AssetReloaded 仅本叶唯一发布点——详设 §1.4 禁令）
    CHECK(CountOccurrences(cpp, "core::Publish(event)") == 1);

    // RAHI 符号零引用（namespace/后端符号级；注释中的大写契约词不属符号面）
    CHECK(CountOccurrences(cpp, "rahi::") == 0);
    CHECK(CountOccurrences(cpp, "#include <vulkan") == 0);
    CHECK(CountOccurrences(hpp, "rahi::") == 0);
    CHECK(CountOccurrences(hpp, "#include <vulkan") == 0);
}

// =============================================================================
// asset_hr.tH —— 异常④发布构建 NotSupported 语义（HR-5 A 双层兜底）
// 编译期裁剪档（-DKESTREL_HOT_RELOAD_DISABLED）：Start/ResubmitBridge 具名
// NotSupported 拒绝（kErrorHotReloadNotSupported = Core 通用段 0x0001'0007 镜像）；
// 开发构建：NotSupported 分支不可达（SKIP 注记，正面链路归 t02/t04）。
// =============================================================================
TEST_CASE("asset_hr.tH 发布构建裁剪档 NotSupported语义") {
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    const std::string rootStr = g_fx->root.path().string(); // 存活于用例域（禁悬垂临时）
    const std::string_view fxRoot(rootStr);

    if constexpr (asset::kHotReloadCompiledIn) {
        // 开发构建：裁剪位不可达——SKIP 注记（HR-5 编译层由 -D 档构建验证）。
        WARN("开发构建 SKIP 注记：NotSupported 分支不可达（HR-5 A 编译层归裁剪档构建验证）");
        // 正面锚：开发构建 Start 正常路径不拒绝（与 t02 互补）
        REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) == core::kErrorOk);
        hot.HotReloadStop();
        return;
    }

    // 裁剪档：编译期裁剪后运行时具名拒绝兜底（防漏，详设 §5 发布构建行）
    REQUIRE(hot.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) ==
            asset::kErrorHotReloadNotSupported);
    const core::Result<asset::SubmitTicket> r = hot.ResubmitBridge(g_fx->guidPool[15]);
    REQUIRE(r.IsErr());
    REQUIRE(r.error == asset::kErrorHotReloadNotSupported);
    // 裁剪档 Pump：started_ false → 空报表（降级面）
    const asset::HotReloadFrameCtx ctx{&g_fx->arena};
    const asset::ReloadPumpReport rep = hot.PumpReloadQueue(ctx);
    REQUIRE(rep.consumed == 0u);
    REQUIRE(rep.triggered == 0u);
}

// =============================================================================
// asset_hr.tx —— 未注入缝具名失败面（H-S1/H-S2；SKIP-2 结构约束）
// NDEBUG 档：第二实例 Init 可复用既有事件登记（RegisterEvent Off 档返回既有 id）
// → H-S2 管线未注入 = InvalidParam 具名失败；H-S1 反查未注入 = 事件丢弃计数；
// 重复 Start RELEASE 语义 = InvalidParam（SKIP-3）。
// DEBUG 档：SKIP（RegisterEvent 重名 KASSERT）。裁剪档：H-S2 检查序在
// NotSupported 之后 → 仅锚 NotSupported 面。
// =============================================================================
TEST_CASE("asset_hr.tx 未注入缝具名失败面") {
    REQUIRE(EnsureFixture());
    const std::string rootStr = g_fx->root.path().string(); // 存活于用例域（禁悬垂临时）
    const std::string_view fxRoot(rootStr);

    if constexpr (!asset::kHotReloadCompiledIn) {
        // 裁剪档：H-S2 检查序在 NotSupported 之后（hot_reload.cpp :551）→ 仅锚该面
        const core::Result<asset::SubmitTicket> r = g_fx->hot.ResubmitBridge(g_fx->guidPool[15]);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == asset::kErrorHotReloadNotSupported);
        return;
    }
#if !defined(NDEBUG)
    WARN("DEBUG 档 SKIP（EB-DEF-2 结构约束：HotReload::Init 单进程一次 + RegisterEvent "
         "重名 KASSERT）——未注入缝承载面移 NDEBUG 档 tx 段");
    return;
#else
    // ---- H-S2：AS-3 管线实例未注入 = 具名失败（API-R04 不静默）------------------
    {
        asset::HotReload hr2;
        asset::HotReloadConfig cfg{};
        cfg.registry = &g_fx->registry;
        cfg.pipeline = nullptr;
        cfg.resolve_path = &FixtureResolve;
        cfg.max_in_flight = 8u;
        REQUIRE(hr2.Init(cfg) == core::kErrorOk);
        const core::Result<asset::SubmitTicket> r = hr2.ResubmitBridge(g_fx->guidPool[15]);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == asset::kErrorAssetInvalidParam);
        hr2.Shutdown();
    }
    // ---- H-S1：反查桥接未注入 = 事件丢弃计数（Pump 报表 dropped）----------------
    {
        asset::HotReload hr3;
        asset::HotReloadConfig cfg{};
        cfg.registry = &g_fx->registry;
        cfg.pipeline = &g_fx->pipeline;
        cfg.resolve_path = nullptr;
        cfg.max_in_flight = 8u;
        REQUIRE(hr3.Init(cfg) == core::kErrorOk);
        REQUIRE(hr3.HotReloadStart(std::span<const std::string_view>{&fxRoot, 1}) == core::kErrorOk);
        OnEvent(hr3, "u15.ktex");
        OnEvent(hr3, "u15.ktex");
        const asset::HotReloadFrameCtx ctx{&g_fx->arena};
        const asset::ReloadPumpReport rep = hr3.PumpReloadQueue(ctx);
        REQUIRE(rep.consumed == 2u);
        REQUIRE(rep.dropped == 2u); // H-S1 桥接缺失：事件丢弃不静默
        REQUIRE(rep.triggered == 0u);
        // 重复 Start 探针不设（SKIP-3：hot_reload.cpp :116 KASSERT 无 NDEBUG 包裹
        // ——DEBUG/RELEASE 均 abort，归 trap 档外不承载，登记口径）
        hr3.Shutdown();
    }
#endif
}

// =============================================================================
// DEBUG 断言陷阱段（独立编译档：-D HOT_RELOAD_TEST_ASSERT_TRAP，不定义 NDEBUG；
// 逐用例短跑每用例恰 1 指纹，期望 SIGABRT 退出码 134 / -6 = 通过）
// =============================================================================
#if defined(HOT_RELOAD_TEST_ASSERT_TRAP)

// trap01 —— 登记-1/trap 守卫：AbortReload 双发布隔离（管线已自行翻转终态模拟）。
// registry 直呼 PublishFailure + Loading→Failed（AS-3 PublishAndFlip 同构）后，
// 编排侧未查态直呼 AbortReload → PublishFailure 二次写入 → registry「此后不可变」
// 配对守卫 KASSERT abort（DEBUG 黑盒证明：二次失败发布被拒；语义安全依赖 AS-3
// 不双发 Failed 编排口径 + AS-11 编排先查态——登记-1 裁定口径）。
TEST_CASE("asset_hr.trap01 AbortReload 双发布隔离 registry 配对守卫") {
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;
    asset::Registry& reg = g_fx->registry;

    const asset::RecordRef rec = reg.RecordCreate(g_fx->guidTrap, {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    REQUIRE(reg.Transition(rec, asset::LoadState::Unloaded, asset::LoadState::Loading) == core::kErrorOk);
    reg.PublishFailure(rec, MakeFailureInfo(asset::kErrorAssetDecodeFailed, "trap01 管线先行终态"));
    REQUIRE(reg.Transition(rec, asset::LoadState::Loading, asset::LoadState::Failed) == core::kErrorOk);

    hot.AbortReload(rec, MakeFailureInfo(asset::kErrorAssetCorruptData, "trap01 编排二次发布")); // ← KASSERT abort
    FAIL("trap01 未触发 registry 二次发布守卫（期望 SIGABRT）");
}

// trap02 —— CommitAtomicReplace 失效票据 KASSERT 指纹（hot_reload.cpp :700-702：
// record 无效 → KASSERT(record.IsValid()) abort——IsValid 空值承载面 = Null 票据
// （index=0xFFFFFFFF/gen=0）；伪造代际票据不在该 KASSERT 域（经 Ready CAS 拒绝面
// StateConflict 上抛，非守卫面，无指纹）。RELEASE 语义：KASSERT 无 NDEBUG 包裹
// （hot_reload.cpp :116 观察），同 abort。
TEST_CASE("asset_hr.trap02 CommitAtomicReplace 失效票据守卫") {
    REQUIRE(EnsureFixture());
    asset::HotReload& hot = g_fx->hot;

    (void)hot.CommitAtomicReplace(asset::RecordRef::Null(), MakeBuffer(16, 0x01)); // ← KASSERT abort
    FAIL("trap02 未触发失效票据守卫（期望 SIGABRT）");
}

#endif // HOT_RELOAD_TEST_ASSERT_TRAP

