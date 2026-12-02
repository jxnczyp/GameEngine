// =============================================================================
// Asset/load_pipeline 叶（AS-3 异步加载管线）· 单元测试（test_load_pipeline.cpp）
// 依据：docs/asset/load_pipeline_detailed_design.md §8 单元测试清单（派发提示词逐字
//       内联 sha256:9d8fc75a51e1f966，零再读纪律——零漂移怀疑）。
// 被测面（只读禁改）：include/asset/load_pipeline.hpp + src/asset/load_pipeline.cpp；
//       错误码断言一律 asset_errors.h 真值头常量名锚定（禁字面量）。
// harness：同构 test_gpu_assembly.cpp / test_persistence.cpp（Catch2 amalgamated
//       自带 main / "asset_lp.tNN" 命名 / 4 空格缩进 / steady_clock 截止纪律）。
//
// 运行口径（强制）：
// 1. 用例自持：Registry/Manifest/Pipeline 逐用例自建自毁（PipeEnv/AssetRepo RAII），
//    零跨用例依赖——整进程随机序与 --per-case 隔离均成立，无需 --order decl。
//    进程级单例仅 migrator 注册表：t23 入口 MigratorShutdown() 解冻重建
//    （migrator.hpp D2「支持测试期重建」），其余用例 v==vCurrent 直通零触注册表。
// 2. 消费侧 Ready 翻转替身：管线 IO 段只产装配消息、不翻 Ready（归 AS-5 装配面，
//    D-G3）——PumpUntilCount 逐消息 Transition(Loading→Ready) 承接替身；「终态
//    Ready」断言均经替身翻转后成立。
// 3. 时间限制：全部经 tools/run_test.sh 限时；轮询一律 steady_clock 截止（超时置
//    失败标志退出），任何 TIMEOUT 视为失败：
//      tools/run_test.sh build/bin/test_load_pipeline             # 整进程 60s
//      tools/run_test.sh build/bin/test_load_pipeline --per-case  # 逐用例 30s
// 4. 压力分档（v1.10）：[stress] 用例经文件内常量 STRESS_SCALE 分档（调试档 ×1，
//    全量档 -DSTRESS_FULL ×16 含 1GB 资产集）。
// 5. 主线程经 MarkCurrentThreadAsIO 登记（test_persistence 同口径；LoadSync 白名单
//    执行体 [Game] 直调 AS-9 [IO] 读面 = LP-S7 豁免位）。
// 6. 行数豁免登记：本叶实现 834 业务行（>500 豁免收口）——测试体量按契约面覆盖。
//
// 编译命令（主会话执行；派发契约逐字）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/asset/test_load_pipeline.cpp -o test_load_pipeline
// 完整链接闭包（被测叶+依赖叶真值+core 全量；零替身 TU——gate 经 module_edges 并入
// gpu_assembly/decoders/rahi 真值亦无撞定义，本 TU 零替身段）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -pthread \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_load_pipeline.cpp \
//     src/asset/load_pipeline.cpp src/asset/registry.cpp src/asset/persistence.cpp \
//     src/asset/guid.cpp src/asset/migrator.cpp src/core/*.cpp src/core/*/*.cpp \
//     -o build/bin/test_load_pipeline
// trap 变体（守卫宏 LOAD_PIPELINE_TEST_ASSERT_TRAP，期望 SIGABRT=134/-6 通过）：
//   同上 + -DLOAD_PIPELINE_TEST_ASSERT_TRAP -o build/bin/trap_load_pipeline
// 闸门（主会话代行）：python3 tools/gate.py fast|full asset/load_pipeline
//
// 用例 ↔ §8 清单映射：
// 正常①全链→t02｜②拓扑序→t03｜③Warmup/High 出队序→t04｜④LoadSync→t05
// 边界①MPSC1024→t06[s]｜②512 饥饿降级/恢复→t07｜③1ms 顺延单调→t08｜④Chunked
//   单块/百块→t09｜⑤重复提交复用→t10
// 异常①环检测 2/3/自环→t11｜②失败传播深码→t12｜③CorruptData 翻转→t13｜④OOM
//   →SKIP-1｜⑤迁移缺失→t14｜⑥重试通道(LP-S6)→t15
// 并发①IO 池 Hook 契约→t16[s]｜②单产多消一致性/TSAN→t17[s]｜③CancelByTicket
//   竞争/Ready 不覆盖→t18
// 性能①1GB 压测→t19[s]｜②SubmitLoad<2µs→t20｜③稳态零分配→t21
// 集成①AS-2 Evicting 重入→t22｜②AS-5 顺延→t08｜③AS-7 迁移时点→t23｜④AS-8
//   ResubmitForReload→t24｜⑤AS-11 Erased 双面一致→t25
// 合规→t01 符号扫描 + t20 主线程 IO 零出现 + t21 零分配 + t26 生命周期/trampoline/
//   Warmup 失败终态
//
// 缺陷/口径登记：本轮零高危缺陷候选（实现与 §2/§8 逐条对账通过）。口径注记：
// 口径-1（LP-S6 落点确认）：trampoline 投递语义（仅 TryPush 零 registry 写面）+
//   Poll 入口 DrainRetryQueue 帧界代执行；仅 Failed 重走（force_restart），Loading/
//   Ready 跳过——D-GA-2 双径对齐，重试恰 1 次（t15 calls==2 恒定）。
// 口径-2（SKIP，t06 部分）：「1025 阻塞背压」阻塞观测不经公开提交面构造——满容量
//   +消费停摆下第 1025 项 BlockingPush 阻塞 [Game] 自身（THR-R08 禁无限等待；公开面
//   无水位观测缝）。承载替代：1024 满容量冻结论+释放后恰一次全量完成（零丢失）；
//   BlockingPush 语义本体归 core::MPSCQueue 单元面。
// 口径-3（SKIP，t08 部分）：1ms 截断触发面不可确定性构造——单消息消费（TryPop+
//   SetType O(1)）无注入缝，1024 容量内消费恒快于预算。承载替代：顺延语义（max
//   限量×3 批）+零丢失零重复+进度单调+单调用耗时上界；截断算术面留 diag 集成期。
// 口径-4（SKIP，异常④）：OOM 无注入缝（core 分配器无故障注入面；槽位耗尽为 DEBUG
//   KASSERT 接线探测面=trap 域）。OOM 码 kErrorAssetOutOfMemory 经 t01 镜像锚定。
// 口径-5（注记，t22）：Evicting 根提交冲突路径返回 Ok 票据（queued==0 复用面）+Warn
//   不静默——「复用在途 Record」语义域；重入终态经 Bump→Revalidate→Unloaded 恢复序
//   断言（R-S7 字面序 Bump 先行）。
// 口径-6（注记，t03）：拓扑序断言依赖 quota=1 单 worker FIFO（多 worker 跨队列完成
//   序天然不可序断言）——「子先于父入队」契约承载，严格拓扑门控随 AS-11 演进（LP-S5）。
// 口径-7（注记，t26 兜底关停）：终态确定性依赖 PublishAssemblyMessage 关停探针
//   （stopping_ 先置 → 投递拒绝 → FinalizeChain{Cancelled}）——150ms 释放线程保证
//   worker 深处 in-flight 时关停先行（析构行 = DrainAndStop 同径）。
// 比对结论：实现与冻结契约一致；无返修项。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include "asset/load_pipeline.hpp"

namespace fs = std::filesystem;
using namespace engine::asset;
namespace core = engine::core;

using core::u8;
using core::u32;
using core::u64;

#if defined(STRESS_FULL)
inline constexpr u32 STRESS_SCALE = 16u;
#else
inline constexpr u32 STRESS_SCALE = 1u;
#endif

// ---- 冻结面编译期镜像 ----
static_assert(kPipelineQueueCapacity == 1024u && kPipelineStarvationThreshold == 512u &&
                  kPipelineResumeThreshold == 384u && kPipelineDefaultIoThreads == 2u,
              "THR-R03/§5/P-2 容量与阈值");
static_assert(kPipelineMaxChainNodes == 64u && kPipelineMaxFrameDeps == 16u &&
                  kPipelineMaxSubmissions == 256u && kPipelineRetryQueueCapacity == 128u &&
                  kPipelineMaxIoWorkers == 8u && kPipelineIoScratchBytes == (1ull << 20),
              "internal 常量面");
static_assert(kErrorAssetCancelled == 0x0005'000Fu, "LP-S4：Cancelled 真值头收录值");
static_assert(kErrorAssetNotFound == 0x0005'0001u && kErrorAssetCorruptData == 0x0005'0002u &&
                  kErrorAssetVersionMismatch == 0x0005'0003u &&
                  kErrorAssetDependencyCycle == 0x0005'0004u &&
                  kErrorAssetDecodeFailed == 0x0005'0005u &&
                  kErrorAssetMigratorMissing == 0x0005'0007u &&
                  kErrorAssetNotChunked == 0x0005'0009u &&
                  kErrorAssetOutOfMemory == 0x0001'0001u && kErrorAssetInvalidParam == 0x0001'0002u,
              "asset_errors.h 真值头镜像");
static_assert(static_cast<u8>(PipelinePriority::Normal) == 0 &&
                  static_cast<u8>(PipelinePriority::Warmup) == 1 &&
                  static_cast<u8>(PipelinePriority::PriorityHigh) == 2,
              "PipelinePriority 值序");
static_assert(std::is_trivially_copyable_v<RecordRef> && std::is_trivially_copyable_v<ErasedLoadHandle> &&
                  std::is_trivially_copyable_v<Guid>,
              "票据/Guid 值语义（MPSC 载体前置）");

namespace {

using Clock = std::chrono::steady_clock;

struct Deadline {
    Clock::time_point tp;
    static Deadline After(double seconds) {
        return Deadline{Clock::now() +
                        std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds))};
    }
    bool Hit() const { return Clock::now() >= tp; }
};

std::atomic<u64> gGuidSeq{1};

Guid MakeGuid() {
    const u64 seq = gGuidSeq.fetch_add(1);
    return Guid{0xA55E7000'00000000ull + (seq >> 8), 0x0000'00FF'FFFF'0000ull + seq};
}

constexpr core::ErrorCode kExpectMemoryInfra = 0x0014u; // memory.cpp 重复 Init 占位段

bool EnsureHeapReady() {
#if defined(STRESS_FULL)
    constexpr core::AllocProfile kProfile{u64{3} << 30, u64{64} << 20};
#else
    constexpr core::AllocProfile kProfile{u64{512} << 20, u64{16} << 20};
#endif
    //【主会话直修 2026-12-02】AssetRepo 落盘经 WriteFileBlocking（[IO 线程专用]，THR-R04
    // DEBUG 断言 platform.cpp:70）——主测试线程需在最早写入点前登记（test_persistence
    // :211 同口径；原 PipeEnv 内登记晚于 t02 首次落盘，SIGABRT）。thread_local 幂等。
    core::platform_detail::MarkCurrentThreadAsIO();
    const core::Result<void> r = core::GeneralHeapInit(kProfile);
    return r.IsOk() || r.error == kExpectMemoryInfra;
}

std::string Hex16(u64 v) {
    char buf[17];
    for (int i = 15; i >= 0; --i) {
        buf[i] = "0123456789abcdef"[v & 0xFu];
        v >>= 4;
    }
    buf[16] = '\0';
    return std::string(buf, 16);
}

std::string Guid32(Guid g) { return std::string(GuidToString(g).View()); }

u64 HashBytes(const void* p, std::size_t n) {
    return AssetContentHash(std::span<const u8>(static_cast<const u8*>(p), n));
}

core::OwnedBuffer CopyBlob(std::span<const u8> src) {
    core::OwnedBuffer b;
    if (!src.empty()) {
        b.data = static_cast<u8*>(core::MemAlloc(src.size(), 16, core::MemTag::Asset));
        if (b.data != nullptr) {
            b.size = src.size();
            b.tag = core::MemTag::Asset;
            std::memcpy(b.data, src.data(), src.size());
        }
    }
    return b;
}

// ---- loader 钩子替身（可控阻塞/故障/并发观测；kmesh 绑定）----
struct LoaderCtl {
    std::atomic<u32> calls{0};
    std::atomic<u32> inFlight{0};
    std::atomic<u32> maxConcurrent{0};
    std::atomic<bool> hold{false};
    std::atomic<bool> release{false};
    std::atomic<bool> holdTimeout{false};
    std::atomic<bool> failMode{false};
    std::atomic<u32> busyMs{0};
    std::atomic<bool> onMainThreadSeen{false};
    std::atomic<bool> scratchNullSeen{false};
    std::thread::id mainTid{};

    void Reset() {
        calls.store(0);
        inFlight.store(0);
        maxConcurrent.store(0);
        hold.store(false);
        release.store(false);
        holdTimeout.store(false);
        failMode.store(false);
        busyMs.store(0);
        onMainThreadSeen.store(false);
        scratchNullSeen.store(false);
        mainTid = std::this_thread::get_id();
    }
};

LoaderCtl gCtl;
constexpr const char* kDeepFailCtx = "stub-decode-fail";

void TouchEntry(const DecodeContext& ctx) {
    gCtl.calls.fetch_add(1, std::memory_order_relaxed);
    if (std::this_thread::get_id() == gCtl.mainTid) {
        gCtl.onMainThreadSeen.store(true, std::memory_order_relaxed);
    }
    if (ctx.scratch == nullptr) {
        gCtl.scratchNullSeen.store(true, std::memory_order_relaxed);
    }
    const u32 now = gCtl.inFlight.fetch_add(1, std::memory_order_acq_rel) + 1;
    u32 prev = gCtl.maxConcurrent.load(std::memory_order_relaxed);
    while (now > prev && !gCtl.maxConcurrent.compare_exchange_weak(prev, now, std::memory_order_relaxed)) {
    }
    const u32 busy = gCtl.busyMs.load(std::memory_order_relaxed);
    if (busy > 0) {
        const auto dl = Deadline::After(static_cast<double>(busy) / 1000.0);
        while (!dl.Hit()) {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    }
    if (gCtl.hold.load(std::memory_order_relaxed)) {
        const auto dl = Deadline::After(10.0); // 强制截止（禁无限阻塞）
        while (!gCtl.release.load(std::memory_order_acquire)) {
            if (dl.Hit()) {
                gCtl.holdTimeout.store(true, std::memory_order_relaxed);
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
}

// 受控 loader（kmesh 绑定）。
DecodeResult LoaderControlled(const DecodeContext& ctx) noexcept {
    TouchEntry(ctx);
    DecodeResult res{};
    if (gCtl.failMode.load(std::memory_order_relaxed)) {
        res.errorCtx.Set(kDeepFailCtx);
    } else {
        res.cpuBlob = CopyBlob(ctx.blob);
    }
    gCtl.inFlight.fetch_sub(1, std::memory_order_acq_rel);
    return res;
}

// 直通 loader（ktex 绑定）。
DecodeResult LoaderPassthrough(const DecodeContext& ctx) noexcept {
    DecodeResult res{};
    res.cpuBlob = CopyBlob(ctx.blob);
    return res;
}

// 失败 loader（kmat 绑定）。
DecodeResult LoaderFailCtx(const DecodeContext& /*ctx*/) noexcept {
    DecodeResult res{};
    res.errorCtx.Set(kDeepFailCtx);
    return res;
}

// 捕获 loader（kanim 绑定；t23 迁移时点观测）。
std::atomic<u32> gMigCalls{0};
std::atomic<u32> gMigCallsAtLoad{0};
std::atomic<bool> gMigMarkerSeen{false};

DecodeResult LoaderCapture(const DecodeContext& ctx) noexcept {
    gMigCallsAtLoad.store(gMigCalls.load(std::memory_order_acquire), std::memory_order_release);
    if (!ctx.blob.empty() && ctx.blob.back() == 0x7Eu) {
        gMigMarkerSeen.store(true, std::memory_order_relaxed);
    }
    DecodeResult res{};
    res.cpuBlob = CopyBlob(ctx.blob);
    return res;
}

// 压测 loader（t19 覆写 ktex 绑定）：拷贝首 1MB，累计观测字节对账。
std::atomic<u64> gBigSeenBytes{0};

DecodeResult LoaderHead(const DecodeContext& ctx) noexcept {
    gBigSeenBytes.fetch_add(ctx.blob.size(), std::memory_order_relaxed);
    const u64 n = ctx.blob.size() < (1ull << 20) ? ctx.blob.size() : (1ull << 20);
    DecodeResult res{};
    if (n > 0) {
        res.cpuBlob = CopyBlob(std::span<const u8>(ctx.blob.data(), static_cast<std::size_t>(n))); //【主会话直修】blob 为 span，data 是成员函数
    }
    return res;
}

// t23 迁移器（kanim 0→1）：追加 0x7E 标记（输出 Tag=Asset——migrator DEBUG 契约）。
core::Result<core::OwnedBuffer> MigAppendMarker(std::span<const u8> input, core::FrameArena& /*scratch*/) {
    gMigCalls.fetch_add(1, std::memory_order_acq_rel);
    core::OwnedBuffer out;
    out.data = static_cast<u8*>(core::MemAlloc(input.size() + 1, 16, core::MemTag::Asset));
    if (out.data == nullptr) {
        return core::MakeErr<core::OwnedBuffer>(kErrorAssetOutOfMemory, "stub migrator OOM");
    }
    out.size = input.size() + 1;
    out.tag = core::MemTag::Asset;
    if (!input.empty()) {
        std::memcpy(out.data, input.data(), input.size());
    }
    out.data[input.size()] = 0x7Eu;
    return core::MakeOk(std::move(out));
}

// ---- AssetRepo：临时目录 + 资产文件 + 文本清单（PS-5 方案 A）----
class TempDir {
public:
    TempDir() {
        static std::atomic<u32> seq{0};
        path_ = fs::temp_directory_path() /
                ("lp_ut_" + std::to_string(static_cast<long>(::getpid())) + "_" +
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

struct BlockDesc {
    u32 index = 0;
    u64 offset = 0;
    u32 length = 0;
    u64 checksum = 0;
};

struct AssetFileSpec {
    Guid guid{};
    std::string name;
    std::vector<u8> bytes; // 全量文件字节（含 16B VersionedAssetHeader）
    u64 hash = 0;
    std::vector<BlockDesc> blocks;
};

class AssetRepo {
public:
    ~AssetRepo() {
        if (manifest.IsValid()) {
            CloseManifest(manifest);
        }
    }
    AssetRepo(const AssetRepo&) = delete;
    AssetRepo& operator=(const AssetRepo&) = delete;
    AssetRepo() = default; //【主会话直修 2026-12-02】用户声明的 copy ctor（=delete）抑制隐式默认构造——补显式默认构造（14 处 `AssetRepo repo;` 报 no matching constructor 的根因）

    AssetFileSpec& Add(Guid g, std::string name, u32 magic, u32 schemaId, u32 version,
                       std::size_t payloadBytes, u32 blockSize = 0) {
        AssetFileSpec f;
        f.guid = g;
        f.name = std::move(name);
        f.bytes.assign(sizeof(VersionedAssetHeader) + payloadBytes, 0);
        const VersionedAssetHeader h{magic, schemaId, version, 0};
        std::memcpy(f.bytes.data(), &h, sizeof(h));
        for (std::size_t i = sizeof(h); i < f.bytes.size(); ++i) {
            f.bytes[i] = static_cast<u8>((i * 131u + 7u) & 0xFFu);
        }
        f.hash = HashBytes(f.bytes.data(), f.bytes.size());
        if (blockSize != 0) { // 块切片（index 1 基——persistence 口径-2 锚定）
            u32 index = 1;
            for (std::size_t off = 0; off < f.bytes.size(); off += blockSize) {
                const std::size_t len = blockSize < f.bytes.size() - off ? blockSize : f.bytes.size() - off;
                const BlockDesc b{index++, off, static_cast<u32>(len), HashBytes(f.bytes.data() + off, len)};
                f.blocks.push_back(b);
            }
        }
        files_.push_back(std::move(f));
        return files_.back();
    }

    //【主会话直修 2026-12-02】manifest 剔除登记（t12 剔叶 NotFound 语义）：被剔除 guid
    // 仍落盘但不出清单行——管线经 Start 时 OpenManifest 解析快照读面，落盘后改写磁盘
    // 清单不影响已开句柄（RewriteManifest 路径对快照口径无效，已废弃改用本面）。
    void ExcludeFromManifest(const Guid& g) { manifest_excluded_.push_back(g); }

    bool Finalize() { // 落盘（引擎真值通道）+ 清单写出 + OpenManifest（旧句柄先关停）
        for (const AssetFileSpec& f : files_) {
            if (core::FileSystem::WriteFileBlocking((dir_.path() / f.name).string(),
                                                    std::span<const u8>(f.bytes.data(), f.bytes.size())) !=
                core::kErrorOk) {
                return false;
            }
        }
        std::string text = "# kengine asset manifest\n\nkasset-manifest v1\nformat 0x00020100\nversion 1\n";
        for (const AssetFileSpec& f : files_) {
            bool excluded = false;
            for (const Guid& x : manifest_excluded_) {
                if (x.hi == f.guid.hi && x.lo == f.guid.lo) {
                    excluded = true;
                    break;
                }
            }
            if (excluded) {
                continue;
            }
            text += "asset " + Guid32(f.guid) + " file " + f.name + " offset 0 length " +
                    std::to_string(f.bytes.size()) + " hash " + Hex16(f.hash) + "\n";
            for (const BlockDesc& b : f.blocks) {
                text += "block " + Guid32(f.guid) + " index " + std::to_string(b.index) + " offset " +
                        std::to_string(b.offset) + " length " + std::to_string(b.length) + " checksum " +
                        Hex16(b.checksum) + "\n";
            }
            text += "\n";
        }
        if (core::FileSystem::WriteFileBlocking(
                (dir_.path() / "manifest.txt").string(),
                std::span<const u8>(reinterpret_cast<const u8*>(text.data()), text.size())) != core::kErrorOk) {
            return false;
        }
        if (manifest.IsValid()) {
            CloseManifest(manifest);
            manifest = ManifestHandle::Null();
        }
        const core::Result<ManifestHandle> opened = OpenManifest(dir_.path().string());
        if (opened.IsErr()) {
            return false;
        }
        manifest = opened.value;
        return true;
    }

    bool RewriteManifest(const std::string& text) { // t12 剔除叶行用
        return core::FileSystem::WriteFileBlocking(
                   (dir_.path() / "manifest.txt").string(),
                   std::span<const u8>(reinterpret_cast<const u8*>(text.data()), text.size())) ==
               core::kErrorOk;
    }

    bool FlipByte(AssetFileSpec& f, std::size_t pos) { // 位翻转注入（manifest hash 保持原始）
        if (pos >= f.bytes.size()) {
            return false;
        }
        f.bytes[pos] = static_cast<u8>(f.bytes[pos] ^ 0x01u);
        return core::FileSystem::WriteFileBlocking((dir_.path() / f.name).string(),
                                                   std::span<const u8>(f.bytes.data(), f.bytes.size())) ==
               core::kErrorOk;
    }

    const fs::path& root() const { return dir_.path(); }
    ManifestHandle handle() const { return manifest; }
    std::vector<AssetFileSpec>& files() { return files_; }

private:
    TempDir dir_;
    std::vector<AssetFileSpec> files_;
    std::vector<Guid> manifest_excluded_;
    ManifestHandle manifest{};
};

// ---- PipeEnv：Registry + 类型注册 + schema 绑定 + LoadPipeline ----
// 纪律：全部文件 Add 完成并 Finalize 后再构造（ctor 即 Start，manifest 句柄当次取用）；
// autoStart=false 供 t26/t19 延迟 Start（AddType/Bind 后手动 Start）。
class PipeEnv {
public:
    explicit PipeEnv(const AssetRepo& repo, u32 ioThreads = 2, u64 maxRecords = 4096,
                     bool autoStart = true)
        : registry_(maxRecords, nullptr), repo_(&repo) {
        gCtl.Reset();
        gMigCalls.store(0);
        gMigCallsAtLoad.store(0);
        gMigMarkerSeen.store(false);
        gBigSeenBytes.store(0);
        core::platform_detail::MarkCurrentThreadAsIO();
        ok_ = RegisterStandardTypes();
        config_.registry = &registry_;
        config_.ioThreadQuota = ioThreads;
        pipeline_.AttachConfig(config_); //【主会话落行 2026-12-02，LP-S12 配套】Start 前预注入——未启动 Warmup 失败路径经 config_.registry 承载 API-R04 终态（幂等；StartNow 全量覆盖缓存）
        if (ok_ && autoStart) {
            ok_ = StartNow();
        }
    }

    ~PipeEnv() {
        if (started_) {
            (void)pipeline_.PipelineDrainAndStop();
        }
    }
    PipeEnv(const PipeEnv&) = delete;
    PipeEnv& operator=(const PipeEnv&) = delete;

    bool Ok() const { return ok_; }

    ResourceTypeId AddType(std::string_view name, DecodeResult (*loader)(const DecodeContext&)) {
        ResourceTypeDesc desc;
        desc.name = name;
        desc.loader = loader;
        const core::Result<ResourceTypeId> r = registry_.RegisterTypeStorage(desc);
        return r.IsOk() ? r.value : kResourceTypeInvalid;
    }

    void Bind(u32 schemaId, ResourceTypeId type) { // 已存在 schemaId → 覆写
        for (LoadPipelineSchemaBinding& b : bindings_) {
            if (b.schemaId == schemaId) {
                b.typeId = type;
                return;
            }
        }
        bindings_.push_back(LoadPipelineSchemaBinding{schemaId, type});
    }

    bool Start() { return ok_ && StartNow(); }
    const LoadPipelineConfig& config() const { return config_; }

    Registry& reg() { return registry_; }
    LoadPipeline& pipe() { return pipeline_; }
    RecordRef Recreate(Guid g) { return registry_.RecordCreate(g, {}, LoadFlags{}); }

private:
    bool StartNow() {
        if (started_) {
            return true;
        }
        config_.manifest = repo_->handle();
        config_.schemaBindings = std::span<const LoadPipelineSchemaBinding>(bindings_.data(), bindings_.size());
        started_ = pipeline_.PipelineStart(config_) == core::kErrorOk;
        return started_;
    }

    bool RegisterStandardTypes() {
        struct Spec {
            const char* name;
            DecodeResult (*loader)(const DecodeContext&);
            u32 schema;
        };
        const Spec specs[] = {
            {"lp.pass", &LoaderPassthrough, kKtexSchemaId},
            {"lp.controlled", &LoaderControlled, kKmeshSchemaId},
            {"lp.fail", &LoaderFailCtx, kKmatSchemaId},
            {"lp.capture", &LoaderCapture, kKanimSchemaId},
        };
        for (const Spec& s : specs) {
            const ResourceTypeId t = AddType(s.name, s.loader);
            if (t == kResourceTypeInvalid) {
                return false;
            }
            bindings_.push_back(LoadPipelineSchemaBinding{s.schema, t});
        }
        return true;
    }

    Registry registry_;
    const AssetRepo* repo_ = nullptr;
    std::vector<LoadPipelineSchemaBinding> bindings_;
    LoadPipelineConfig config_{};
    LoadPipeline pipeline_;
    bool started_ = false;
    bool ok_ = false;
};

// ---- 泵/等待原语（deadline 纪律）----
bool PumpUntilCount(LoadPipeline& p, Registry& reg, std::vector<GpuAssemblyMessage>& sink, u32 expect,
                    double seconds) {
    GpuAssemblyMessage batch[64];
    const auto dl = Deadline::After(seconds);
    while (sink.size() < expect) {
        const u32 n = p.PollAssemblyBatch(batch, 64);
        for (u32 i = 0; i < n; ++i) {
            (void)reg.Transition(batch[i].record, LoadState::Loading, LoadState::Ready); // 消费侧替身
            sink.push_back(std::move(batch[i]));
        }
        if (sink.size() >= expect) {
            break;
        }
        if (dl.Hit()) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

bool WaitForState(Registry& reg, RecordRef rec, LoadState st, double seconds) {
    const auto dl = Deadline::After(seconds);
    while (reg.ReadLoadState(rec) != st) {
        if (dl.Hit()) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return true;
}

void FreeMessages(std::vector<GpuAssemblyMessage>& msgs) {
    for (GpuAssemblyMessage& m : msgs) {
        m.cpuBlob.Free();
    }
}

u32 CountByRecord(const std::vector<GpuAssemblyMessage>& msgs, u32 recordIndex) {
    u32 n = 0;
    for (const GpuAssemblyMessage& m : msgs) {
        if (m.record.index == recordIndex) {
            ++n;
        }
    }
    return n;
}

// 依赖链（两段式：文件先于 Finalize 落盘；Record 于 env 建立后登记）。
std::vector<Guid> AddChainFiles(AssetRepo& repo, u32 n, const char* baseName, u32 leafSchema = 0) {
    std::vector<Guid> guids;
    for (u32 i = 0; i < n; ++i) {
        guids.push_back(MakeGuid());
    }
    for (u32 i = 0; i < n; ++i) {
        const bool leaf = (i + 1 == n);
        const u32 schema = (leaf && leafSchema != 0) ? leafSchema : kKtexSchemaId;
        const u32 magic = (leaf && leafSchema != 0) ? kKmatMagic : kKtexMagic;
        repo.Add(guids[i], std::string(baseName) + "_" + std::to_string(i) + ".bin", magic, schema,
                 kKtexVersionCurrent, 32);
    }
    return guids;
}

std::vector<RecordRef> CreateChainRecords(Registry& reg, const std::vector<Guid>& guids) {
    std::vector<RecordRef> recs;
    for (std::size_t i = 0; i < guids.size(); ++i) {
        if (i + 1 < guids.size()) {
            const Guid dep[1] = {guids[i + 1]};
            recs.push_back(reg.RecordCreate(guids[i], std::span<const Guid>(dep, 1), LoadFlags{}));
        } else {
            recs.push_back(reg.RecordCreate(guids[i], {}, LoadFlags{}));
        }
    }
    return recs;
}

} // namespace

// =============================================================================
// t01 合规锚点：源码符号扫描（§8 合规行——事件发布权/stb/tinygltf/raw heap/线程形态）
// =============================================================================
TEST_CASE("asset_lp.t01 合规锚点 事件发布权扫描") {
    REQUIRE(EnsureHeapReady());
    fs::path cwd = fs::current_path();
    fs::path root;
    for (int i = 0; i < 6; ++i) {
        std::error_code ec;
        if (fs::exists(cwd / "include" / "asset" / "load_pipeline.hpp", ec)) {
            root = cwd;
            break;
        }
        const fs::path parent = cwd.parent_path();
        if (parent == cwd) {
            break;
        }
        cwd = parent;
    }
    REQUIRE_FALSE(root.empty());

    auto readText = [](const fs::path& p) {
        std::ifstream in(p, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    const std::string text = readText(root / "include" / "asset" / "load_pipeline.hpp") + "\n" +
                             readText(root / "src" / "asset" / "load_pipeline.cpp");
    REQUIRE(text.size() > 1024);

    auto countOf = [&text](std::string_view needle) {
        u32 n = 0;
        for (std::size_t pos = text.find(needle); pos != std::string::npos;
             pos = text.find(needle, pos + needle.size())) {
            ++n;
        }
        return n;
    };
    CHECK(countOf("AssetLoaded") == 0);   // 零 AssetLoaded 发布点（发布权归 AS-5/AS-11）
    CHECK(countOf("AssetReloaded") == 0); // 零 AssetReloaded 发布点
    CHECK(countOf("stb_") == 0);          // stb 符号零引用（DEP-R08）
    CHECK(countOf("tinygltf") == 0);
    CHECK(countOf("malloc(") == 0);      // MEM-R01 raw heap 零出现
    CHECK(countOf("std::thread(") == 0); // THR-R06：花括号登记形态之外零直建
    CHECK(countOf("JPH::") == 0);
    CHECK(countOf("ImGui::") == 0);
}

// =============================================================================
// t02 正常①：单资源全链（提交→读包→迁移→解码→装配消息→批量消费→翻转 Ready）
// =============================================================================
TEST_CASE("asset_lp.t02 单资源全链 装配消息 消费翻转 Ready") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid g = MakeGuid();
    AssetFileSpec& spec = repo.Add(g, "full_a.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 96);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 2);
    REQUIRE(env.Ok());
    const RecordRef rec = env.Recreate(g);
    REQUIRE(rec.IsValid());

    SubmitRequest req;
    req.guid = g;
    req.flags.bits = LoadFlags::kNoDecompressFallback;
    const core::Result<SubmitTicket> r = env.pipe().SubmitLoad(req);
    REQUIRE(r.IsOk());
    REQUIRE(r.value.IsValid());
    const RecordRef back = env.reg().ValidateErasedHandle(r.value);
    REQUIRE(back.IsValid());
    CHECK(back.index == rec.index);

    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, 1, 10.0));
    REQUIRE(msgs.size() == 1);
    CHECK(msgs[0].record.index == rec.index);
    CHECK(msgs[0].type != kResourceTypeInvalid);
    CHECK(msgs[0].flags.bits == LoadFlags::kNoDecompressFallback); // flags 透传
    CHECK(msgs[0].scratch == nullptr);                             // LP-S1：scratch 恒 nullptr
    REQUIRE(msgs[0].cpuBlob.size == spec.bytes.size());            // 迁移直通 + loader 全量拷贝
    CHECK(std::memcmp(msgs[0].cpuBlob.data, spec.bytes.data(), spec.bytes.size()) == 0);
    REQUIRE(WaitForState(env.reg(), rec, LoadState::Ready, 5.0));
    FreeMessages(msgs);
}

// =============================================================================
// t03 正常②：A→B→C 拓扑序正确（quota=1 确定性：逆拓扑 C,B,A 投递序——口径-6）
// =============================================================================
TEST_CASE("asset_lp.t03 拓扑序 子先于父投递") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const std::vector<Guid> chain = AddChainFiles(repo, 3, "chain", 0);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1);
    REQUIRE(env.Ok());
    const std::vector<RecordRef> recs = CreateChainRecords(env.reg(), chain);
    REQUIRE(recs.size() == 3);

    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{chain[0], LoadFlags{}, PipelinePriority::Normal}).IsOk());

    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, 3, 10.0));
    REQUIRE(msgs.size() == 3);
    CHECK(msgs[0].record.index == recs[2].index); // C 先于 B 先于 A
    CHECK(msgs[1].record.index == recs[1].index);
    CHECK(msgs[2].record.index == recs[0].index);
    for (const RecordRef& rc : recs) {
        REQUIRE(WaitForState(env.reg(), rc, LoadState::Ready, 5.0));
    }
    FreeMessages(msgs);
}

// =============================================================================
// t04 正常③：Warmup/PriorityHigh 出队次序（三级队列插队承载）
// =============================================================================
TEST_CASE("asset_lp.t04 优先级出队序 high先于normal先于warmup") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid gA = MakeGuid();
    const Guid gW = MakeGuid();
    const Guid gH = MakeGuid();
    const Guid gN = MakeGuid();
    repo.Add(gA, "pri_a.kmesh", kKmeshMagic, kKmeshSchemaId, kKmeshVersionCurrent, 32);
    repo.Add(gW, "pri_w.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 32);
    repo.Add(gH, "pri_h.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 32);
    repo.Add(gN, "pri_n.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 32);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1);
    REQUIRE(env.Ok());
    const RecordRef recA = env.Recreate(gA);
    const RecordRef recW = env.Recreate(gW);
    const RecordRef recH = env.Recreate(gH);
    const RecordRef recN = env.Recreate(gN);

    gCtl.hold.store(true); // 首项冻结 worker（强制截止 10s）
    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{gA, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    { //【主会话直修 2026-12-02】串行化保证：必须等 A 的 loader 进入 hold（worker 已弹出 A 且冻结在
      // ProcessItem 内）再投递 W/H/N——否则 worker 先弹 high 队列的 H（PopWork high 优先），
      // hold 冻的是 H，完成序错位为 H,A,N,W（闸门实测）。calls=1 即 A 的 loader 入口。
        const auto dlHold = Deadline::After(10.0);
        while (gCtl.calls.load(std::memory_order_acquire) < 1 && !dlHold.Hit()) {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        REQUIRE(gCtl.calls.load(std::memory_order_acquire) >= 1); // A 已入 hold 冻结 worker
    }
    {
        const SubmitRequest warm{gW, LoadFlags{}, PipelinePriority::Warmup};
        env.pipe().SubmitWarmup(std::span<const SubmitRequest>(&warm, 1));
        REQUIRE(env.pipe().SubmitLoad(SubmitRequest{gH, LoadFlags{}, PipelinePriority::PriorityHigh}).IsOk());
        REQUIRE(env.pipe().SubmitLoad(SubmitRequest{gN, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    }
    REQUIRE(WaitForState(env.reg(), recW, LoadState::Loading, 5.0)); // 提交面翻转先行

    gCtl.release.store(true); // 完成序必为 A, H, N, W
    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, 4, 15.0));
    REQUIRE(msgs.size() == 4);
    CHECK(msgs[0].record.index == recA.index);
    CHECK(msgs[1].record.index == recH.index);
    CHECK(msgs[2].record.index == recN.index);
    CHECK(msgs[3].record.index == recW.index);
    CHECK_FALSE(gCtl.holdTimeout.load());
    for (const RecordRef& rc : {recA, recW, recH, recN}) {
        REQUIRE(WaitForState(env.reg(), rc, LoadState::Ready, 5.0));
    }
    FreeMessages(msgs);
}

// =============================================================================
// t05 正常④：LoadSync 执行体产 CPU 块不走装配（ASSET-R02 白名单执行体）
// =============================================================================
TEST_CASE("asset_lp.t05 LoadSync CPU块直返 零装配零状态翻转") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid g = MakeGuid();
    const Guid gUnregistered = MakeGuid();
    const Guid gFail = MakeGuid();
    const Guid gBadHeader = MakeGuid();
    const Guid gFarVer = MakeGuid();
    AssetFileSpec& okSpec = repo.Add(g, "sync_ok.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 64);
    const std::vector<u8> okBytes = okSpec.bytes; //【主会话直修 2026-12-02】files_ vector 后续 Add 重分配 → okSpec 悬垂（观测 80==0）；字节快照承载
    repo.Add(gFail, "sync_fail.kmat", kKmatMagic, kKmatSchemaId, kKmatVersionCurrent, 32);
    {
        AssetFileSpec& bad = repo.Add(gBadHeader, "sync_bad.bin", 0x1234'5678u, 0x0002'0099u, 1, 32);
        bad.bytes[0] = 0xDE;
        bad.hash = HashBytes(bad.bytes.data(), bad.bytes.size());
    }
    repo.Add(gFarVer, "sync_far.ktex", kKtexMagic, kKtexSchemaId, 5, 32);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 2);
    REQUIRE(env.Ok());
    const RecordRef rec = env.Recreate(g);
    (void)env.Recreate(gFail);
    (void)env.Recreate(gBadHeader);
    (void)env.Recreate(gFarVer);

    { // 正常面：CPU 块全量直返 + 零消息 + 零状态翻转
        const core::Result<CpuBlobRef> r =
            env.pipe().SubmitLoadSync(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal});
        REQUIRE(r.IsOk());
        REQUIRE(r.value.size == okBytes.size());
        CHECK(std::memcmp(r.value.data, okBytes.data(), okBytes.size()) == 0);
        core::OwnedBuffer freed = r.value; //【主会话直修】Free 非 const 成员——深拷贝副本承担释放（值语义各持己缓冲）
        freed.Free();
        GpuAssemblyMessage probe[8];
        CHECK(env.pipe().PollAssemblyBatch(probe, 8) == 0);
        CHECK(env.reg().ReadLoadState(rec) == LoadState::Unloaded); // 不建状态翻转
    }
    { // Guid 未登记 → NotFound 上抛（§2 逐字）
        const core::Result<CpuBlobRef> r =
            env.pipe().SubmitLoadSync(SubmitRequest{gUnregistered, LoadFlags{}, PipelinePriority::Normal});
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetNotFound);
    }
    { // 解码失败 → DecodeFailed
        const core::Result<CpuBlobRef> r =
            env.pipe().SubmitLoadSync(SubmitRequest{gFail, LoadFlags{}, PipelinePriority::Normal});
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetDecodeFailed);
    }
    { // 魔数未登记 → VersionMismatch
        const core::Result<CpuBlobRef> r =
            env.pipe().SubmitLoadSync(SubmitRequest{gBadHeader, LoadFlags{}, PipelinePriority::Normal});
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetVersionMismatch);
    }
    { // 迁移链终态原样上抛（AS-7）→ MigratorMissing
        const core::Result<CpuBlobRef> r =
            env.pipe().SubmitLoadSync(SubmitRequest{gFarVer, LoadFlags{}, PipelinePriority::Normal});
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetMigratorMissing);
    }
}

// =============================================================================
// t06 边界① [stress]：MPSC 1024 满容量冻结论 + 恰一次全量完成（口径-2）
// =============================================================================
TEST_CASE("asset_lp.t06 MPSC满容量1024 冻结零丢失 释放恰一次完成") {
    REQUIRE(EnsureHeapReady());
    constexpr u32 kNodes = 64;
    constexpr u32 kBaseChains = 16; // 16 × 64 = 1024 = kPipelineQueueCapacity
    const u32 extraChains = 16 * STRESS_SCALE;
    AssetRepo repo;
    std::vector<std::vector<Guid>> chains;
    for (u32 c = 0; c < kBaseChains + extraChains; ++c) {
        const std::string base = "cap_c" + std::to_string(c);
        chains.push_back(AddChainFiles(repo, kNodes, base.c_str(), 0));
    }
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1, 8192);
    REQUIRE(env.Ok());
    std::vector<std::vector<RecordRef>> recs;
    std::vector<Guid> roots;
    for (const std::vector<Guid>& ch : chains) {
        recs.push_back(CreateChainRecords(env.reg(), ch));
        roots.push_back(ch[0]);
    }

    gCtl.hold.store(true); // 消费停摆 → 队列填至满容量
    for (u32 c = 0; c < kBaseChains; ++c) {
        const core::Result<SubmitTicket> r =
            env.pipe().SubmitLoad(SubmitRequest{roots[c], LoadFlags{}, PipelinePriority::Normal});
        REQUIRE(r.IsOk()); // 1024 项满容量入队全部成功
    }
    { // 冻结论：零消息 + 根全部 Loading
        GpuAssemblyMessage probe[8];
        CHECK(env.pipe().PollAssemblyBatch(probe, 8) == 0);
        for (u32 c = 0; c < kBaseChains; ++c) {
            REQUIRE(WaitForState(env.reg(), recs[c][0], LoadState::Loading, 5.0));
        }
    }

    gCtl.release.store(true);
    for (u32 c = kBaseChains; c < kBaseChains + extraChains; ++c) { // 跨容量循环（消费并发）
        REQUIRE(env.pipe().SubmitLoad(SubmitRequest{roots[c], LoadFlags{}, PipelinePriority::Normal}).IsOk());
    }

    const u32 totalMsgs = (kBaseChains + extraChains) * kNodes;
    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, totalMsgs, 30.0));
    REQUIRE(msgs.size() == totalMsgs);
    for (const std::vector<RecordRef>& chainRecs : recs) { // 恰一次完备性
        for (const RecordRef& rc : chainRecs) {
            CHECK(CountByRecord(msgs, rc.index) == 1);
            REQUIRE(WaitForState(env.reg(), rc, LoadState::Ready, 5.0));
        }
    }
    CHECK_FALSE(gCtl.holdTimeout.load());
    FreeMessages(msgs);
}

// =============================================================================
// t07 边界②：512 告警触发 + Warmup 降级暂停 + 恢复自动续跑（§5）
// =============================================================================
TEST_CASE("asset_lp.t07 饥饿512降级 Warmup挂起 恢复续跑末位") {
    REQUIRE(EnsureHeapReady());
    constexpr u32 kNodes = 64;
    constexpr u32 kChains = 9; // 576 项；N1 提交入口 pending=575 > 512 触发
    AssetRepo repo;
    std::vector<std::vector<Guid>> chains;
    for (u32 c = 0; c < kChains; ++c) {
        const std::string base = "stv_c" + std::to_string(c);
        chains.push_back(AddChainFiles(repo, kNodes, base.c_str(), 0));
    }
    const Guid gN = MakeGuid();
    const Guid gW = MakeGuid();
    repo.Add(gN, "stv_n.kmesh", kKmeshMagic, kKmeshSchemaId, kKmeshVersionCurrent, 32);
    repo.Add(gW, "stv_w.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 32);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1, 2048);
    REQUIRE(env.Ok());
    std::vector<std::vector<RecordRef>> recs;
    std::vector<Guid> roots;
    for (const std::vector<Guid>& ch : chains) {
        recs.push_back(CreateChainRecords(env.reg(), ch));
        roots.push_back(ch[0]);
    }
    const RecordRef recN = env.Recreate(gN);
    const RecordRef recW = env.Recreate(gW);

    gCtl.hold.store(true);
    for (u32 c = 0; c < kChains; ++c) {
        REQUIRE(env.pipe().SubmitLoad(SubmitRequest{roots[c], LoadFlags{}, PipelinePriority::Normal}).IsOk());
    }
    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{gN, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    { // Warmup 项（降级暂停期不消费）
        const SubmitRequest warm{gW, LoadFlags{}, PipelinePriority::Warmup};
        env.pipe().SubmitWarmup(std::span<const SubmitRequest>(&warm, 1));
    }
    REQUIRE(WaitForState(env.reg(), recW, LoadState::Loading, 5.0));
    { // 挂起面：Warmup 不出队（pending>384 → Poll 不触发恢复）
        GpuAssemblyMessage probe[8];
        CHECK(env.pipe().PollAssemblyBatch(probe, 8) == 0);
        CHECK(env.reg().ReadLoadState(recW) == LoadState::Loading);
    }

    gCtl.release.store(true);
    const u32 totalMsgs = kChains * kNodes + 2;
    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, totalMsgs, 30.0));
    REQUIRE(msgs.size() == totalMsgs);
    CHECK(msgs.back().record.index == recW.index); // 恢复续跑：Warmup 末位
    REQUIRE(WaitForState(env.reg(), recW, LoadState::Ready, 5.0));
    REQUIRE(WaitForState(env.reg(), recN, LoadState::Ready, 5.0));
    CHECK_FALSE(gCtl.holdTimeout.load());
    FreeMessages(msgs);
}

// =============================================================================
// t08 边界③：装配批量顺延 + 进度单调 + 零丢失零重复（1ms 截断触发面 → 口径-3）
// =============================================================================
TEST_CASE("asset_lp.t08 装配批量顺延 进度单调 零丢失零重复") {
    REQUIRE(EnsureHeapReady());
    constexpr u32 kItems = 240; //【主会话直修 2026-12-02】300 > kPipelineMaxSubmissions=256 → 槽位池耗尽 KASSERT abort（:301）；240 = 3 批×80 ≤ 256
    AssetRepo repo;
    std::vector<Guid> guids;
    for (u32 i = 0; i < kItems; ++i) {
        guids.push_back(MakeGuid());
        repo.Add(guids.back(), "del_" + std::to_string(i) + ".kmesh", kKmeshMagic, kKmeshSchemaId,
                 kKmeshVersionCurrent, 24);
    }
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1, 2048);
    REQUIRE(env.Ok());
    std::vector<RecordRef> recs;
    for (const Guid& g : guids) {
        recs.push_back(env.Recreate(g));
    }
    for (const Guid& g : guids) {
        REQUIRE(env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    }
    REQUIRE(WaitForState(env.reg(), recs.back(), LoadState::Loading, 10.0)); // 全部入队

    // 三批 max=80 顺延：每批恰 80（消费快于预算——口径-3），进度单调不回退。
    std::vector<GpuAssemblyMessage> msgs;
    GpuAssemblyMessage batch[64];
    for (u32 round = 0; round < 3; ++round) {
        const auto dl = Deadline::After(5.0);
        u32 n = 0;
        while (n < 80 && !dl.Hit()) {
            //【主会话直修 2026-12-02】逐 Poll 即推（原「轮末统一推」在单轮多次 Poll 时
            // 被后续 Poll 从 batch[0] 覆写——观测 42 重复/0 丢失）。k = 本次实取条数。
            const u32 k = env.pipe().PollAssemblyBatch(batch, 80 - n > 64 ? 64 : 80 - n);
            n += k;
            for (u32 i = 0; i < k; ++i) {
                (void)env.reg().Transition(batch[i].record, LoadState::Loading, LoadState::Ready);
                msgs.push_back(std::move(batch[i]));
            }
            if (n < 80) {
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        }
        REQUIRE(n == 80); // 超额留队 → 下批续取
    }
    CHECK(msgs.size() == kItems);
    for (const RecordRef& rc : recs) {
        CHECK(CountByRecord(msgs, rc.index) == 1); // 零丢失零重复
    }
    {
        GpuAssemblyMessage probe[8];
        CHECK(env.pipe().PollAssemblyBatch(probe, 8) == 0); // 顺延终态：队列空
    }
    FreeMessages(msgs);
}

// =============================================================================
// t09 边界④：LoadChunked 单块/百块游标 + 非分块 NotChunked 分流（W-A2 决议 A）
// =============================================================================
TEST_CASE("asset_lp.t09 Chunked单块百块 逐块消息 NotChunked分流") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid gSingle = MakeGuid();
    const Guid gHundred = MakeGuid();
    const Guid gPlain = MakeGuid();
    const AssetFileSpec& single =
        repo.Add(gSingle, "chk_single.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 32, 48);
    const u32 singleBlocks = single.blocks.size(); //【主会话直修】后续 Add 触发 files_ 重分配 → 引用悬垂，计数先行快照
    const AssetFileSpec& hundred =
        repo.Add(gHundred, "chk_hundred.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 1584, 16);
    const u32 hundredBlocks = hundred.blocks.size(); // 同上
    repo.Add(gPlain, "chk_plain.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 32);
    REQUIRE(repo.Finalize());
    REQUIRE(singleBlocks == 1);
    REQUIRE(hundredBlocks == 100);

    PipeEnv env(repo, 1);
    REQUIRE(env.Ok());
    const RecordRef recSingle = env.Recreate(gSingle);
    const RecordRef recHundred = env.Recreate(gHundred);
    const RecordRef recPlain = env.Recreate(gPlain);

    REQUIRE(env.pipe().SubmitLoadChunked(SubmitRequest{gSingle, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    REQUIRE(env.pipe().SubmitLoadChunked(SubmitRequest{gHundred, LoadFlags{}, PipelinePriority::Normal}).IsOk());

    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, 101, 15.0));
    CHECK(CountByRecord(msgs, recSingle.index) == 1);    // 单块 = 1 消息
    CHECK(CountByRecord(msgs, recHundred.index) == 100); // 百块游标 = 100 消息
    { // 百块逐块按序对账（游标单调 → 消息序 = 块序）
        u32 seen = 0;
        const std::vector<BlockDesc>& hundredBlocksVec = repo.files()[1].blocks; //【主会话直修】Finalize 后零 Add → files() 索引稳定（原 hundred 悬垂引用 → ASAN heap-use-after-free）
        const std::vector<u8>& hundredBytes = repo.files()[1].bytes;
        for (const GpuAssemblyMessage& m : msgs) {
            if (m.record.index != recHundred.index) {
                continue;
            }
            const BlockDesc& b = hundredBlocksVec[seen];
            REQUIRE(m.cpuBlob.size == b.length);
            CHECK(std::memcmp(m.cpuBlob.data, hundredBytes.data() + b.offset, b.length) == 0);
            ++seen;
        }
        CHECK(seen == 100);
    }
    REQUIRE(WaitForState(env.reg(), recSingle, LoadState::Ready, 5.0));
    REQUIRE(WaitForState(env.reg(), recHundred, LoadState::Ready, 5.0));
    { // 非分块 → NotChunked 具名失败
        REQUIRE(env.pipe().SubmitLoadChunked(SubmitRequest{gPlain, LoadFlags{}, PipelinePriority::Normal}).IsOk());
        REQUIRE(WaitForState(env.reg(), recPlain, LoadState::Failed, 10.0));
        CHECK(env.reg().ReadFailure(recPlain).code == kErrorAssetNotChunked);
    }
    FreeMessages(msgs);
}

// =============================================================================
// t10 边界⑤：重复提交复用在途 Record（计数语义数据位在 AS-2）
// =============================================================================
TEST_CASE("asset_lp.t10 重复提交复用在途 单调用单消息") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid g = MakeGuid();
    repo.Add(g, "dup_a.kmesh", kKmeshMagic, kKmeshSchemaId, kKmeshVersionCurrent, 32);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1);
    REQUIRE(env.Ok());
    const RecordRef rec = env.Recreate(g);

    gCtl.hold.store(true);
    const core::Result<SubmitTicket> t1 =
        env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal});
    REQUIRE(t1.IsOk());
    REQUIRE(WaitForState(env.reg(), rec, LoadState::Loading, 5.0));
    { //【主会话直修 2026-12-02】Loading 翻转在提交面、早于 loader 入口——基线须在 loader
      // 进入 hold 后捕获（原观测 1==0：worker 后到，calls 滞后增长）。
        const auto dlEnt = Deadline::After(10.0);
        while (gCtl.calls.load(std::memory_order_acquire) < 1 && !dlEnt.Hit()) {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        REQUIRE(gCtl.calls.load(std::memory_order_acquire) >= 1);
    }
    const u32 callsAfterFirst = gCtl.calls.load();

    const core::Result<SubmitTicket> t2 =
        env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal});
    REQUIRE(t2.IsOk());
    CHECK(env.reg().ValidateErasedHandle(t2.value).index == rec.index); // 同 Record 复用
    CHECK(env.reg().ValidateErasedHandle(t1.value).index == rec.index);
    CHECK(gCtl.calls.load() == callsAfterFirst); // 零新工作

    gCtl.release.store(true);
    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, 1, 10.0));
    REQUIRE(msgs.size() == 1); // 单消息
    CHECK(gCtl.calls.load() == callsAfterFirst);
    REQUIRE(WaitForState(env.reg(), rec, LoadState::Ready, 5.0));

    const core::Result<SubmitTicket> t3 =
        env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal});
    REQUIRE(t3.IsOk()); // Ready 复用：零新工作
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(gCtl.calls.load() == callsAfterFirst);
    CHECK(env.reg().ReadLoadState(rec) == LoadState::Ready);
    {
        GpuAssemblyMessage probe[8];
        CHECK(env.pipe().PollAssemblyBatch(probe, 8) == 0);
    }
    FreeMessages(msgs);
}

// =============================================================================
// t11 异常①：环检测（2/3/自环）整链取消（ASSET-R04；DFS 同趟检出）
// =============================================================================
TEST_CASE("asset_lp.t11 环检测二三四节点自环 整链取消可查") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid a2 = MakeGuid();
    const Guid b2 = MakeGuid();
    const Guid a3 = MakeGuid();
    const Guid b3 = MakeGuid();
    const Guid c3 = MakeGuid();
    const Guid s1 = MakeGuid();
    const Guid g = MakeGuid();
    repo.Add(a2, "cyc_a2.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 16);
    repo.Add(b2, "cyc_b2.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 16);
    repo.Add(a3, "cyc_a3.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 16);
    repo.Add(b3, "cyc_b3.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 16);
    repo.Add(c3, "cyc_c3.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 16);
    repo.Add(s1, "cyc_s1.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 16);
    repo.Add(g, "cyc_after.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 16);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1);
    REQUIRE(env.Ok());

    // 2 节点环 A↔B。
    const Guid b2d[1] = {b2};
    const Guid a2d[1] = {a2};
    const RecordRef ra2 = env.reg().RecordCreate(a2, std::span<const Guid>(b2d, 1), LoadFlags{});
    const RecordRef rb2 = env.reg().RecordCreate(b2, std::span<const Guid>(a2d, 1), LoadFlags{});
    {
        const core::Result<SubmitTicket> r =
            env.pipe().SubmitLoad(SubmitRequest{a2, LoadFlags{}, PipelinePriority::Normal});
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetDependencyCycle);
        for (const RecordRef& rc : {ra2, rb2}) {
            REQUIRE(WaitForState(env.reg(), rc, LoadState::Failed, 5.0));
            CHECK(env.reg().ReadFailure(rc).code == kErrorAssetDependencyCycle);
        }
    }

    // 3 节点环 A→B→C→A。
    const Guid b3d[1] = {b3};
    const Guid c3d[1] = {c3};
    const Guid a3d[1] = {a3};
    const RecordRef ra3 = env.reg().RecordCreate(a3, std::span<const Guid>(b3d, 1), LoadFlags{});
    const RecordRef rb3 = env.reg().RecordCreate(b3, std::span<const Guid>(c3d, 1), LoadFlags{});
    const RecordRef rc3 = env.reg().RecordCreate(c3, std::span<const Guid>(a3d, 1), LoadFlags{});
    {
        const core::Result<SubmitTicket> r =
            env.pipe().SubmitLoad(SubmitRequest{a3, LoadFlags{}, PipelinePriority::Normal});
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetDependencyCycle);
        for (const RecordRef& rc : {ra3, rb3, rc3}) {
            REQUIRE(WaitForState(env.reg(), rc, LoadState::Failed, 5.0));
            CHECK(env.reg().ReadFailure(rc).code == kErrorAssetDependencyCycle);
        }
    }

    // 自环 S→S。
    const Guid s1d[1] = {s1};
    const RecordRef rs1 = env.reg().RecordCreate(s1, std::span<const Guid>(s1d, 1), LoadFlags{});
    {
        const core::Result<SubmitTicket> r =
            env.pipe().SubmitLoad(SubmitRequest{s1, LoadFlags{}, PipelinePriority::Normal});
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetDependencyCycle);
        REQUIRE(WaitForState(env.reg(), rs1, LoadState::Failed, 5.0));
        CHECK(env.reg().ReadFailure(rs1).code == kErrorAssetDependencyCycle);
    }

    // 整链取消后管线存活。
    const RecordRef rec = env.Recreate(g);
    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, 1, 10.0));
    REQUIRE(WaitForState(env.reg(), rec, LoadState::Ready, 5.0));
    FreeMessages(msgs);
}

// =============================================================================
// t12 异常②：失败传播链保留最深失败码（多级多故障点；P-5 方案 A 即时传播）
// =============================================================================
TEST_CASE("asset_lp.t12 失败传播 三级同因链 深码保留") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const std::vector<Guid> chain1 = AddChainFiles(repo, 3, "prop1", kKmatSchemaId); // 叶 = 失败 loader
    const std::vector<Guid> chain2 = AddChainFiles(repo, 3, "prop2", 0); // 叶文件落盘但剔除清单行
    repo.ExcludeFromManifest(chain2.back()); //【主会话直修】Finalize 前剔叶 → Start 快照口径下 NotFound 语义生效
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1); // 单 worker：叶项先达（逆拓扑），传播确定性
    REQUIRE(env.Ok());
    const std::vector<RecordRef> recs1 = CreateChainRecords(env.reg(), chain1);
    const std::vector<RecordRef> recs2 = CreateChainRecords(env.reg(), chain2);

    { // 链 1：叶解码失败 → DecodeFailed 三级同因（ctx 原始透传）
        REQUIRE(env.pipe().SubmitLoad(SubmitRequest{chain1[0], LoadFlags{}, PipelinePriority::Normal}).IsOk());
        for (const RecordRef& rc : recs1) {
            REQUIRE(WaitForState(env.reg(), rc, LoadState::Failed, 10.0));
            const FailureInfo fail = env.reg().ReadFailure(rc);
            CHECK(fail.code == kErrorAssetDecodeFailed); // 最深失败码保留
            CHECK(fail.message.View().find(kDeepFailCtx) != std::string_view::npos);
        }
    }
    { // 链 2：叶读包缺失（清单剔叶 → AS-9 NotFound）→ NotFound 三级传播
        REQUIRE(env.pipe().SubmitLoad(SubmitRequest{chain2[0], LoadFlags{}, PipelinePriority::Normal}).IsOk());
        for (const RecordRef& rc : recs2) {
            REQUIRE(WaitForState(env.reg(), rc, LoadState::Failed, 10.0));
            CHECK(env.reg().ReadFailure(rc).code == kErrorAssetNotFound);
        }
    }
}

// =============================================================================
// t13 异常③：CorruptData 位翻转注入（整包 hash + 块 checksum 双面）
// =============================================================================
TEST_CASE("asset_lp.t13 位翻转CorruptData 整包与块checksum双面") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid gBlob = MakeGuid();
    const Guid gBlock = MakeGuid();
    repo.Add(gBlob, "corrupt_blob.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 64);
    repo.Add(gBlock, "corrupt_block.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 96, 32);
    REQUIRE(repo.Finalize());
    //【主会话直修】blobSpec/blockSpec 引用经第二次 Add 重分配悬垂——Finalize 后零 Add，
    // files() 索引稳定，改用索引面（files_[0]=blob、files_[1]=block）。
    REQUIRE(repo.files()[1].blocks.size() == 4); // 112B / 32 → 4 块

    PipeEnv env(repo, 1);
    REQUIRE(env.Ok());
    const RecordRef recBlob = env.Recreate(gBlob);
    const RecordRef recBlock = env.Recreate(gBlock);

    // 面 1：整包位翻转（manifest hash 保持原始 → 读面校验失败）。
    REQUIRE(repo.FlipByte(repo.files()[0], sizeof(VersionedAssetHeader) + 8));
    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{gBlob, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    REQUIRE(WaitForState(env.reg(), recBlob, LoadState::Failed, 10.0));
    CHECK(env.reg().ReadFailure(recBlob).code == kErrorAssetCorruptData);

    // 面 2：块 checksum 翻转（第 2 块区翻转 → ReadBlock 校验失败）。
    REQUIRE(repo.FlipByte(repo.files()[1], repo.files()[1].blocks[1].offset + 4));
    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{gBlock, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    REQUIRE(WaitForState(env.reg(), recBlock, LoadState::Failed, 10.0));
    CHECK(env.reg().ReadFailure(recBlock).code == kErrorAssetCorruptData);
}

// =============================================================================
// t14 异常⑤：迁移缺失/失败上抛链（AS-7 联动）+ 未知 schema 分流序（OOM → SKIP-1）
// =============================================================================
TEST_CASE("asset_lp.t14 迁移缺失上抛 未知schema分流序") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid gFar = MakeGuid();
    const Guid gGap = MakeGuid();
    const Guid gUnknown = MakeGuid();
    repo.Add(gFar, "mig_far.ktex", kKtexMagic, kKtexSchemaId, 5, 32);     // version 超 vCurrent
    repo.Add(gGap, "mig_gap.kmat", kKmatMagic, kKmatSchemaId, 0, 32);     // 相邻级缺失
    repo.Add(gUnknown, "mig_unk.ktex", kKtexMagic, 0x0002'0099u, 1, 32); // 绑定未登记
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1);
    REQUIRE(env.Ok());
    const RecordRef recFar = env.Recreate(gFar);
    const RecordRef recGap = env.Recreate(gGap);
    const RecordRef recUnknown = env.Recreate(gUnknown);

    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{gFar, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    REQUIRE(WaitForState(env.reg(), recFar, LoadState::Failed, 10.0));
    CHECK(env.reg().ReadFailure(recFar).code == kErrorAssetMigratorMissing);

    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{gGap, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    REQUIRE(WaitForState(env.reg(), recGap, LoadState::Failed, 10.0));
    CHECK(env.reg().ReadFailure(recGap).code == kErrorAssetMigratorMissing);

    // 未知 schemaId → ResolveType 分流在前 → VersionMismatch（DecodeAndPublish 分流序）。
    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{gUnknown, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    REQUIRE(WaitForState(env.reg(), recUnknown, LoadState::Failed, 10.0));
    CHECK(env.reg().ReadFailure(recUnknown).code == kErrorAssetVersionMismatch);
}

// =============================================================================
// t15 异常⑥：LP-S6 再提交通道（注入义务①：仅 Failed 全链重走 + 重试恰 1 次）
// =============================================================================
TEST_CASE("asset_lp.t15 再提交通道 Failed重走恰一次 Loading与Ready跳过") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid gRetry = MakeGuid();
    const Guid gLoading = MakeGuid();
    repo.Add(gRetry, "retry_a.kmesh", kKmeshMagic, kKmeshSchemaId, kKmeshVersionCurrent, 32);
    repo.Add(gLoading, "retry_b.kmesh", kKmeshMagic, kKmeshSchemaId, kKmeshVersionCurrent, 32);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1);
    REQUIRE(env.Ok());
    const RecordRef recRetry = env.Recreate(gRetry);
    const RecordRef recLoading = env.Recreate(gLoading);

    // 首败：failMode → Failed（首败武装——AS-5 retry_bits 语义域）。
    gCtl.failMode.store(true);
    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{gRetry, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    REQUIRE(WaitForState(env.reg(), recRetry, LoadState::Failed, 10.0));
    CHECK(gCtl.calls.load() == 1);

    // RAHI 回调线程投递语义（仅入队）→ Poll 入口排水 → Failed→Loading 全链重走。
    LoadPipeline::RetryResubmitTrampoline(recRetry, &env.pipe());
    {
        GpuAssemblyMessage batch[8];
        (void)env.pipe().PollAssemblyBatch(batch, 8);
    }
    gCtl.failMode.store(false);
    REQUIRE(WaitForState(env.reg(), recRetry, LoadState::Loading, 10.0));
    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, 1, 10.0));
    REQUIRE(WaitForState(env.reg(), recRetry, LoadState::Ready, 5.0));
    CHECK(gCtl.calls.load() == 2); // ★ 重试恰 1 次：首败 1 + 重走 1

    // Ready 态请求跳过（D-GA-2 双径：重复投递不再提交）。
    LoadPipeline::RetryResubmitTrampoline(recRetry, &env.pipe());
    {
        GpuAssemblyMessage batch[8];
        (void)env.pipe().PollAssemblyBatch(batch, 8);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(gCtl.calls.load() == 2);
    CHECK(env.reg().ReadLoadState(recRetry) == LoadState::Ready);
    {
        GpuAssemblyMessage probe[8];
        CHECK(env.pipe().PollAssemblyBatch(probe, 8) == 0);
    }

    // Loading 态请求跳过：held 载入中投递 → 排水跳过。
    gCtl.hold.store(true);
    const u32 callsPreLoading = gCtl.calls.load();
    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{gLoading, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    REQUIRE(WaitForState(env.reg(), recLoading, LoadState::Loading, 5.0));
    { //【主会话直修 2026-12-02】同 t10：loader 入口同步（Loading 翻转 ≠ loader 已入 hold）
        const auto dlEnt = Deadline::After(10.0);
        while (gCtl.calls.load(std::memory_order_acquire) <= callsPreLoading && !dlEnt.Hit()) {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        REQUIRE(gCtl.calls.load(std::memory_order_acquire) > callsPreLoading);
    }
    const u32 callsBefore = gCtl.calls.load();
    LoadPipeline::RetryResubmitTrampoline(recLoading, &env.pipe());
    {
        GpuAssemblyMessage batch[8];
        (void)env.pipe().PollAssemblyBatch(batch, 8);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(gCtl.calls.load() == callsBefore);
    CHECK(env.reg().ReadLoadState(recLoading) == LoadState::Loading);
    gCtl.release.store(true);
    std::vector<GpuAssemblyMessage> msgs2;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs2, 1, 10.0));
    REQUIRE(WaitForState(env.reg(), recLoading, LoadState::Ready, 5.0));
    CHECK_FALSE(gCtl.holdTimeout.load());
    FreeMessages(msgs);
    FreeMessages(msgs2);
}

// =============================================================================
// t16 并发① [stress]：IO 池并发解码 + Hook [IO] 契约断言（THR-R04）
// =============================================================================
TEST_CASE("asset_lp.t16 IO池并发解码 Hook契约断言") {
    REQUIRE(EnsureHeapReady());
    const u32 n = 32 * STRESS_SCALE;
    AssetRepo repo;
    std::vector<Guid> guids;
    for (u32 i = 0; i < n; ++i) {
        guids.push_back(MakeGuid());
        repo.Add(guids.back(), "io_" + std::to_string(i) + ".kmesh", kKmeshMagic, kKmeshSchemaId,
                 kKmeshVersionCurrent, 64);
    }
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 2, 8192);
    REQUIRE(env.Ok());
    std::vector<RecordRef> recs;
    for (const Guid& g : guids) {
        recs.push_back(env.Recreate(g));
    }

    gCtl.busyMs.store(2); // 逐项 2ms 忙等 → 双 worker 并发重叠
    for (const Guid& g : guids) {
        REQUIRE(env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    }

    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, n, 30.0));
    REQUIRE(msgs.size() == n);
    CHECK_FALSE(gCtl.onMainThreadSeen.load()); // Hook [IO]：零主线程执行
    CHECK_FALSE(gCtl.scratchNullSeen.load());  // scratch 非空（IO 绑定 arena）
    CHECK(gCtl.maxConcurrent.load() >= 2);     // IO 池并发解码
    for (const RecordRef& rc : recs) {
        REQUIRE(WaitForState(env.reg(), rc, LoadState::Ready, 5.0));
    }
    FreeMessages(msgs);
}

// =============================================================================
// t17 并发② [stress]：MPSC 单产多消一致性 + [Game]×[IO] 投递竞争（TSAN 归全闸门）
// =============================================================================
TEST_CASE("asset_lp.t17 单产多消一致性 竞争完备性") {
    REQUIRE(EnsureHeapReady());
    const u32 n = 200 * STRESS_SCALE;
    AssetRepo repo;
    std::vector<Guid> guids;
    for (u32 i = 0; i < n; ++i) {
        guids.push_back(MakeGuid());
        repo.Add(guids.back(), "mp_" + std::to_string(i) + ".kmesh", kKmeshMagic, kKmeshSchemaId,
                 kKmeshVersionCurrent, 24);
    }
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 4, 8192);
    REQUIRE(env.Ok());
    std::vector<RecordRef> recs;
    for (const Guid& g : guids) {
        recs.push_back(env.Recreate(g));
    }

    for (const Guid& g : guids) { // 单产 [Game] 顺序提交 × 4 worker 并发投递 MPSC
        REQUIRE(env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    }

    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, n, 30.0));
    REQUIRE(msgs.size() == n);
    for (const RecordRef& rc : recs) { // 恰一次完备性（零丢失零重复）
        CHECK(CountByRecord(msgs, rc.index) == 1);
        REQUIRE(WaitForState(env.reg(), rc, LoadState::Ready, 5.0));
    }
    FreeMessages(msgs);
}

// =============================================================================
// t18 并发③：CancelByTicket 与在途 IO 段并发（Cancelled 不覆盖已 Ready 翻转；
//             LP-S4 终态真值断言——注入义务②）
// =============================================================================
TEST_CASE("asset_lp.t18 取消竞争 Cancelled终态 Ready不覆盖") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid gCancel = MakeGuid();
    const Guid gReady = MakeGuid();
    repo.Add(gCancel, "cxl_a.kmesh", kKmeshMagic, kKmeshSchemaId, kKmeshVersionCurrent, 32);
    repo.Add(gReady, "cxl_b.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 32);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1);
    REQUIRE(env.Ok());
    const RecordRef recCancel = env.Recreate(gCancel);
    const RecordRef recReady = env.Recreate(gReady);

    // 面 1：在途取消 → 整链 Failed{Cancelled}（LP-S4 真值）+ 零消息产出。
    gCtl.hold.store(true);
    const core::Result<SubmitTicket> t1 =
        env.pipe().SubmitLoad(SubmitRequest{gCancel, LoadFlags{}, PipelinePriority::Normal});
    REQUIRE(t1.IsOk());
    REQUIRE(WaitForState(env.reg(), recCancel, LoadState::Loading, 5.0));
    env.pipe().CancelByTicket(t1.value);
    gCtl.release.store(true);
    REQUIRE(WaitForState(env.reg(), recCancel, LoadState::Failed, 10.0));
    CHECK(env.reg().ReadFailure(recCancel).code == kErrorAssetCancelled);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    {
        GpuAssemblyMessage probe[8];
        CHECK(env.pipe().PollAssemblyBatch(probe, 8) == 0);
    }

    // 面 2：Cancelled 不覆盖已 Ready 翻转——Ready 后取消 → 终态保持 Ready。
    const core::Result<SubmitTicket> t2 =
        env.pipe().SubmitLoad(SubmitRequest{gReady, LoadFlags{}, PipelinePriority::Normal});
    REQUIRE(t2.IsOk());
    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, 1, 10.0));
    REQUIRE(WaitForState(env.reg(), recReady, LoadState::Ready, 5.0));
    std::this_thread::sleep_for(std::chrono::milliseconds(50)); // 槽位释放窗口
    env.pipe().CancelByTicket(t2.value);
    CHECK(env.reg().ReadLoadState(recReady) == LoadState::Ready); // 不覆盖
    {
        GpuAssemblyMessage probe[8];
        CHECK(env.pipe().PollAssemblyBatch(probe, 8) == 0); // 零新消息
    }

    // 面 3：非法票据（Null）→ 静默拒绝路径（Warn 不崩溃）。
    env.pipe().CancelByTicket(ErasedLoadHandle::Null());
    CHECK(env.reg().ReadLoadState(recReady) == LoadState::Ready);
    FreeMessages(msgs);
}

// =============================================================================
// t19 性能① [stress]：资产集压测（全量档 64×16MB=1GB；字节总量对账 + 截止内完成）
// =============================================================================
TEST_CASE("asset_lp.t19 资产集压测 字节总量对账") {
    REQUIRE(EnsureHeapReady());
#if defined(STRESS_FULL)
    constexpr u32 kAssets = 64;
    constexpr std::size_t kPayload = 16u << 20; // 64 × 16MB = 1GB（全量档）
#else
    constexpr u32 kAssets = 4;
    constexpr std::size_t kPayload = 4u << 20; // 16MB（调试档）
#endif
    AssetRepo repo;
    std::vector<Guid> guids;
    for (u32 i = 0; i < kAssets; ++i) {
        guids.push_back(MakeGuid());
        AssetFileSpec& f =
            repo.Add(guids.back(), "big_" + std::to_string(i) + ".ktex", kKtexMagic, kKtexSchemaId,
                     kKtexVersionCurrent, kPayload);
        for (std::size_t j = sizeof(VersionedAssetHeader); j < f.bytes.size(); ++j) {
            f.bytes[j] = static_cast<u8>((i * 131u + j) & 0xFFu);
        }
        f.hash = HashBytes(f.bytes.data(), f.bytes.size());
    }
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 2, 2048, false); // 延迟 Start：压测 loader 绑定覆写
    REQUIRE(env.Ok());
    const ResourceTypeId big = env.AddType("lp.big", &LoaderHead);
    REQUIRE(big != kResourceTypeInvalid);
    env.Bind(kKtexSchemaId, big);
    REQUIRE(env.Start());

    std::vector<RecordRef> recs;
    for (const Guid& g : guids) {
        recs.push_back(env.Recreate(g));
    }

    const auto t0 = Clock::now();
    for (const Guid& g : guids) {
        REQUIRE(env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    }
    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, kAssets, 30.0));
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
    REQUIRE(msgs.size() == kAssets);
    CHECK(gBigSeenBytes.load() == kAssets * (kPayload + sizeof(VersionedAssetHeader))); // 字节总量对账
    for (u32 i = 0; i < kAssets; ++i) {
        REQUIRE(WaitForState(env.reg(), recs[i], LoadState::Ready, 5.0));
        for (const GpuAssemblyMessage& m : msgs) { // 首字节模式对账（按 record 映射）
            if (m.record.index == recs[i].index) {
                REQUIRE(m.cpuBlob.size > 0);
                //【主会话直修 2026-12-02】cpuBlob 含 16B 头（LoaderHead 直通全量前 1MB，
                // gBigSeenBytes 全量口径 :1602 已证）——首字节 = 魔数低位，载荷模式锚定头边界。
                CHECK(m.cpuBlob.data[0] == static_cast<u8>(kKtexMagic & 0xFFu));
                CHECK(m.cpuBlob.data[sizeof(VersionedAssetHeader)] ==
                      static_cast<u8>((i * 131u + sizeof(VersionedAssetHeader)) & 0xFFu));
            }
        }
    }
    core::Log(core::LogLevel::Info, "test.lp.t19", "资产集压测 bytes={} elapsedMs={}",
              gBigSeenBytes.load(), static_cast<u64>(elapsedMs));
    FreeMessages(msgs);
}

// =============================================================================
// t20 性能②：SubmitLoad <2µs（§6 目标；主线程同步 IO 零出现合规行同承载）
// =============================================================================
TEST_CASE("asset_lp.t20 SubmitLoad亚2微秒均值") {
    REQUIRE(EnsureHeapReady());
    const u32 n = 240; //【主会话直修 2026-12-02】原 1000×SCALE > kPipelineMaxSubmissions=256 → 槽位池耗尽 abort（:301）；240≤256 且样本量对均值统计充足
    AssetRepo repo;
    std::vector<Guid> guids;
    for (u32 i = 0; i < n; ++i) {
        guids.push_back(MakeGuid());
        repo.Add(guids.back(), "perf_" + std::to_string(i) + ".ktex", kKtexMagic, kKtexSchemaId,
                 kKtexVersionCurrent, 16);
    }
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 2, 32768);
    REQUIRE(env.Ok());
    for (const Guid& g : guids) {
        (void)env.Recreate(g);
    }

    u64 totalNs = 0;
    for (const Guid& g : guids) {
        const auto t0 = Clock::now();
        const core::Result<SubmitTicket> r =
            env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal});
        const auto t1 = Clock::now();
        REQUIRE(r.IsOk());
        totalNs += static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    }
    const double meanUs = static_cast<double>(totalNs) / static_cast<double>(n) / 1000.0;
    CHECK(meanUs < 2.0); // §6：O(依赖图登记) 无 IO <2µs 目标（均值承载）
    core::Log(core::LogLevel::Info, "test.lp.t20", "SubmitLoad meanUs={}", meanUs);
}

// =============================================================================
// t21 性能③：稳态零分配探针（MEM-R05：复用态提交 + 空轮询 delta==0）
// =============================================================================
TEST_CASE("asset_lp.t21 稳态零分配探针") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid g = MakeGuid();
    repo.Add(g, "zero_a.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 32);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 2);
    REQUIRE(env.Ok());
    const RecordRef rec = env.Recreate(g);
    // 预热一轮：全链完成 + guid 反查表登记（增长面 = 非稳态路径豁免）。
    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    std::vector<GpuAssemblyMessage> warm;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), warm, 1, 10.0));
    REQUIRE(WaitForState(env.reg(), rec, LoadState::Ready, 5.0));
    FreeMessages(warm);

    const core::MemStats before = core::MemQueryStats(core::MemTag::Asset);
    constexpr u32 kRounds = 1000;
    GpuAssemblyMessage probe[8];
    for (u32 i = 0; i < kRounds; ++i) {
        REQUIRE(env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal}).IsOk());
        (void)env.pipe().PollAssemblyBatch(probe, 8); // 空轮询
    }
    const core::MemStats after = core::MemQueryStats(core::MemTag::Asset);
    CHECK(after.liveBytes == before.liveBytes); // 稳态零堆分配（MEM-R05）
    CHECK(after.liveCount == before.liveCount);
}

// =============================================================================
// t22 集成①：与 AS-2 中断重入（Evicting→Load 冲突不静默）+ 驱逐恢复重入（口径-5）
// =============================================================================
TEST_CASE("asset_lp.t22 Evicting中断重入 恢复序重入成功") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid g = MakeGuid();
    repo.Add(g, "rein_a.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 32);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1);
    REQUIRE(env.Ok());
    const RecordRef rec = env.Recreate(g);
    // 模拟驱逐态：Unloaded→Loading→Ready→Evicting。
    REQUIRE(env.reg().Transition(rec, LoadState::Unloaded, LoadState::Loading) == core::kErrorOk);
    REQUIRE(env.reg().Transition(rec, LoadState::Loading, LoadState::Ready) == core::kErrorOk);
    REQUIRE(env.reg().Transition(rec, LoadState::Ready, LoadState::Evicting) == core::kErrorOk);

    // 面 1：Evicting 提交 = 中断重入（§8 集成行「与 AS-2：中断重入（Evicting→Load）」；
    // registry 详设 :66「Evicting→Load 中断重入的仲裁位」= 提交面合法重入——【主会话裁定
    // 2026-12-02】实现行为（翻转 Loading + 全链重走）忠实详设；原「零覆盖零工作」期望系
    // tw 臆读详设（§8 无此规格），仲裁竞争面由 asset-C registry R-S7 承载）。
    const core::Result<SubmitTicket> r =
        env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal});
    REQUIRE(r.IsOk());
    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, 1, 10.0));
    CHECK(gCtl.calls.load() == 0); //【主会话直修】rein_a.ktex → LoaderPassthrough 不经 TouchEntry，calls 恒 0（重走证据 = 消息产出 + Ready 翻转）
    REQUIRE(WaitForState(env.reg(), rec, LoadState::Ready, 5.0));
    CHECK(env.reg().ReadLoadState(rec) == LoadState::Ready);
    FreeMessages(msgs);

    // 面 2：驱逐恢复序（R-S7 字面序 Bump 先行）：Ready→Evicting → Bump → Revalidate →
    // Unloaded → Load 全链重走（仲裁位 CAS 竞争面归 asset-C registry 叶）。
    REQUIRE(env.reg().Transition(rec, LoadState::Ready, LoadState::Evicting) == core::kErrorOk);
    env.reg().BumpGeneration(rec);
    const RecordRef rec2 = env.reg().RevalidateByIndex(rec.index);
    REQUIRE(rec2.IsValid());
    CHECK(rec2.generation != rec.generation); // 代际递增（R-S8 单字 CAS 承载）
    REQUIRE(env.reg().Transition(rec2, LoadState::Evicting, LoadState::Unloaded) == core::kErrorOk);
    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    std::vector<GpuAssemblyMessage> msgs2;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs2, 1, 10.0));
    REQUIRE(WaitForState(env.reg(), rec2, LoadState::Ready, 5.0));
    CHECK(gCtl.calls.load() == 0); // 同上：ktex 直通 loader 不经 TouchEntry
    FreeMessages(msgs);
}

// =============================================================================
// t23 集成③：与 AS-7 迁移时点（解码前 [IO]）——migrator 先于 loader + 产物对账
// =============================================================================
TEST_CASE("asset_lp.t23 迁移时点解码前 产物字节对账") {
    REQUIRE(EnsureHeapReady());
    MigratorShutdown(); // 解冻重建（migrator.hpp D2 测试期重建口径）
    REQUIRE(RegisterMigratorStorage(kKanimSchemaId, 0, 1, &MigAppendMarker) == core::kErrorOk);
    MigratorInit(); // 冻结（运行期只读栅栏）

    AssetRepo repo;
    const Guid g = MakeGuid();
    constexpr std::size_t kPayload = 48;
    const AssetFileSpec& spec = repo.Add(g, "mig_time.kanim", kKanimMagic, kKanimSchemaId, 0, kPayload);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1);
    REQUIRE(env.Ok());
    const RecordRef rec = env.Recreate(g);
    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal}).IsOk());

    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, 1, 10.0));
    REQUIRE(msgs.size() == 1);
    CHECK(gMigCallsAtLoad.load() >= 1); // 迁移时点：migrator 先于 loader
    CHECK(gMigCalls.load() == 1);
    CHECK(gMigMarkerSeen.load());
    REQUIRE(msgs[0].cpuBlob.size == spec.bytes.size() + 1); // 产物 = 输入 + 0x7E 标记
    CHECK(msgs[0].cpuBlob.data[msgs[0].cpuBlob.size - 1] == 0x7Eu);
    CHECK(std::memcmp(msgs[0].cpuBlob.data, spec.bytes.data(), spec.bytes.size()) == 0);
    REQUIRE(WaitForState(env.reg(), rec, LoadState::Ready, 5.0));
    FreeMessages(msgs);
}

// =============================================================================
// t24 集成④：与 AS-8 ResubmitForReload 全链（force restart 重走 + 同 Record）
// =============================================================================
TEST_CASE("asset_lp.t24 ResubmitForReload全链 同Record不另建") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid g = MakeGuid();
    repo.Add(g, "reload_a.kmesh", kKmeshMagic, kKmeshSchemaId, kKmeshVersionCurrent, 32);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 1);
    REQUIRE(env.Ok());
    const RecordRef rec = env.Recreate(g);

    REQUIRE(env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal}).IsOk());
    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, 1, 10.0));
    REQUIRE(WaitForState(env.reg(), rec, LoadState::Ready, 5.0));
    const u32 callsFirst = gCtl.calls.load();

    // 热重载重入：force restart 重走 Loading→Ready 全链（同 Record——不另建第二管线）。
    const core::Result<SubmitTicket> r = env.pipe().ResubmitForReload(g, SubmitRequest{});
    REQUIRE(r.IsOk());
    const RecordRef back = env.reg().ValidateErasedHandle(r.value);
    REQUIRE(back.IsValid());
    CHECK(back.index == rec.index);
    std::vector<GpuAssemblyMessage> msgs2;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs2, 1, 10.0));
    REQUIRE(WaitForState(env.reg(), rec, LoadState::Ready, 5.0));
    CHECK(gCtl.calls.load() == callsFirst + 1); // 全链重走（loader 再次执行）

    // 未登记 guid → NotFound。
    const Guid gUnknown = MakeGuid();
    const core::Result<SubmitTicket> r2 = env.pipe().ResubmitForReload(gUnknown, SubmitRequest{});
    REQUIRE(r2.IsErr());
    CHECK(r2.error == kErrorAssetNotFound);
    FreeMessages(msgs);
    FreeMessages(msgs2);
}

// =============================================================================
// t25 集成⑤：与 AS-11 Erased 分派语义一致（同 Guid 双面提交状态一致）
// =============================================================================
TEST_CASE("asset_lp.t25 Erased双面提交 状态一致") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    const Guid g = MakeGuid();
    repo.Add(g, "erased_a.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 32);
    REQUIRE(repo.Finalize());

    PipeEnv env(repo, 2);
    REQUIRE(env.Ok());
    const RecordRef rec = env.Recreate(g);

    const core::Result<SubmitTicket> t1 =
        env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal});
    const core::Result<SubmitTicket> t2 =
        env.pipe().SubmitLoad(SubmitRequest{g, LoadFlags{}, PipelinePriority::Normal});
    REQUIRE(t1.IsOk());
    REQUIRE(t2.IsOk());
    const RecordRef b1 = env.reg().ValidateErasedHandle(t1.value);
    const RecordRef b2 = env.reg().ValidateErasedHandle(t2.value);
    REQUIRE(b1.IsValid());
    REQUIRE(b2.IsValid());
    CHECK(b1.index == rec.index); // 双面同 Record（同 Guid 双面提交状态一致）
    CHECK(b2.index == rec.index);

    std::vector<GpuAssemblyMessage> msgs;
    REQUIRE(PumpUntilCount(env.pipe(), env.reg(), msgs, 1, 10.0));
    REQUIRE(WaitForState(env.reg(), rec, LoadState::Ready, 5.0));
    CHECK(CountByRecord(msgs, rec.index) == 1); // 零重复工作
    CHECK(env.reg().ReadLoadState(rec) == LoadState::Ready);
    FreeMessages(msgs);
}

// =============================================================================
// t26 生命周期面：Warmup 失败终态可查/重复启动拒绝/trampoline 档位/兜底关停
//             （§4.4 销毁行；API-R04）
// =============================================================================
TEST_CASE("asset_lp.t26 生命周期 幂等兜底 trampoline档位 Warmup失败终态") {
    REQUIRE(EnsureHeapReady());
    AssetRepo repo;
    REQUIRE(repo.Finalize()); // 空清单（合法空包）

    PipeEnv env(repo, 1, 256, false); // 延迟 Start：Warmup 失败面需未启动管线
    REQUIRE(env.Ok());

    // 未启动 Warmup 失败：仍生成可查终态 Record（API-R04；面板计数归 AS-11）。
    {
        const Guid gBad = MakeGuid();
        const SubmitRequest warm{gBad, LoadFlags{}, PipelinePriority::Warmup};
        env.pipe().SubmitWarmup(std::span<const SubmitRequest>(&warm, 1));
        const RecordRef rec = env.reg().LookupTypeByGuid(gBad);
        REQUIRE(rec.IsValid()); // 未登记：仍生成 Record
        REQUIRE(WaitForState(env.reg(), rec, LoadState::Failed, 5.0));
        CHECK(env.reg().ReadFailure(rec).code == kErrorAssetInvalidParam); // 管线未启动
    }

    REQUIRE(env.Start());

    // 重复启动拒绝（API-R04 不静默）。
    CHECK(env.pipe().PipelineStart(env.config()) == kErrorAssetInvalidParam);

    // Trampoline 档位转发（G-S2 对接缝）：PollBatchTrampoline ≡ PollAssemblyBatch；
    // RetryResubmitTrampoline(Null) 投递零 crash、排水跳过。
    {
        GpuAssemblyMessage out[8];
        CHECK(LoadPipeline::PollBatchTrampoline(out, 8, &env.pipe()) == 0);
        LoadPipeline::RetryResubmitTrampoline(RecordRef::Null(), &env.pipe());
        CHECK(LoadPipeline::PollBatchTrampoline(out, 8, &env.pipe()) == 0); // Null 票据排水跳过
    }

    // 兜底关停（§4.4 关停行 = 析构行同径）：held in-flight 下 DrainAndStop →
    // Failed{Cancelled}（口径-7：150ms 释放线程保证关停探针先行）。
    {
        AssetRepo repo2;
        const Guid gHold = MakeGuid();
        repo2.Add(gHold, "dtor_a.kmesh", kKmeshMagic, kKmeshSchemaId, kKmeshVersionCurrent, 32);
        REQUIRE(repo2.Finalize());
        PipeEnv env2(repo2, 1, 256);
        REQUIRE(env2.Ok());
        const RecordRef recHold = env2.Recreate(gHold);
        gCtl.hold.store(true);
        REQUIRE(env2.pipe().SubmitLoad(SubmitRequest{gHold, LoadFlags{}, PipelinePriority::Normal}).IsOk());
        REQUIRE(WaitForState(env2.reg(), recHold, LoadState::Loading, 5.0));
        std::thread releaser([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            gCtl.release.store(true);
        });
        const DrainReport report = env2.pipe().PipelineDrainAndStop(); // 兜底关停路径
        releaser.join();
        REQUIRE(WaitForState(env2.reg(), recHold, LoadState::Failed, 10.0));
        CHECK(env2.reg().ReadFailure(recHold).code == kErrorAssetCancelled);
        CHECK(report.droppedMessages == 0); // 关停探针拒绝投递 → 零 CPU 残余
    }

    // 析构兜底面：未显式关停即析构 → 兜底 DrainAndStop 零崩溃（§4.4 销毁行）。
    {
        AssetRepo repo3;
        const Guid gFast = MakeGuid();
        repo3.Add(gFast, "dtor_b.ktex", kKtexMagic, kKtexSchemaId, kKtexVersionCurrent, 16);
        REQUIRE(repo3.Finalize());
        PipeEnv env3(repo3, 1, 256);
        REQUIRE(env3.Ok());
        (void)env3.Recreate(gFast);
        (void)env3.pipe().SubmitLoad(SubmitRequest{gFast, LoadFlags{}, PipelinePriority::Normal});
    } // ~PipeEnv → 兜底 DrainAndStop → ~Registry（零崩溃即通过）

    // Drain 幂等：未启动实例零报表；已关停重复关停零报表（§4.4）。
    {
        LoadPipeline idle;
        const DrainReport r1 = idle.PipelineDrainAndStop();
        CHECK(r1.cancelledCount == 0); CHECK(r1.droppedMessages == 0);
        const DrainReport r2 = idle.PipelineDrainAndStop();
        CHECK(r2.cancelledCount == 0); CHECK(r2.droppedMessages == 0);
        const DrainReport r3 = env.pipe().PipelineDrainAndStop();
        CHECK(r3.cancelledCount == 0); CHECK(r3.droppedMessages == 0);
        const DrainReport r4 = env.pipe().PipelineDrainAndStop();
        CHECK(r4.cancelledCount == 0); CHECK(r4.droppedMessages == 0);
    }
}

#if defined(LOAD_PIPELINE_TEST_ASSERT_TRAP)

// trap01：PipelineStart registry 缺失 → DEBUG KASSERT（API-R04 装配缺陷不静默）。
TEST_CASE("asset_lp.trap01 PipelineStart Registry缺失断言") {
    (void)EnsureHeapReady();
    AssetRepo repo;
    REQUIRE(repo.Finalize());
    Registry reg(64, nullptr);
    LoadPipelineConfig config;
    config.registry = nullptr; // 接线缺陷
    config.manifest = repo.handle();
    LoadPipeline p;
    (void)p.PipelineStart(config); // 期望 DEBUG abort
}

// trap02：PollAssemblyBatch out 缺失（max>0）→ DEBUG KASSERT。
TEST_CASE("asset_lp.trap02 PollAssemblyBatch out缺失断言") {
    (void)EnsureHeapReady();
    AssetRepo repo;
    REQUIRE(repo.Finalize());
    Registry reg(64, nullptr);
    LoadPipelineConfig config;
    config.registry = &reg;
    config.manifest = repo.handle();
    LoadPipeline p;
    REQUIRE(p.PipelineStart(config) == core::kErrorOk);
    (void)p.PollAssemblyBatch(nullptr, 4); // 期望 DEBUG abort
}

#endif // LOAD_PIPELINE_TEST_ASSERT_TRAP
