// =============================================================================
// Asset/gpu_assembly 叶（AS-5 GPU 装配面）· 单元测试（test_gpu_assembly.cpp）
// 依据：docs/asset/gpu_assembly_detailed_design.md §8 单元测试清单（权威，逐条覆盖）
// 被测面（只读禁改）：include/asset/gpu_assembly.hpp + src/asset/gpu_assembly.cpp
//       （派发提示词逐字内联 + 磁盘对账一致；错误码经 include/asset/asset_errors.h
//       唯一真值头承接——断言一律常量名锚定，禁 hardcode 字面量）
// harness 风格：同构 tests/asset/test_registry.cpp / tests/core/test_eventbus.cpp
//       （Catch2 amalgamated 自带 main / "asset_ga.tNN" 命名 / 用例 ↔ §8 清单映射
//       头注 / 4 空格缩进 / steady_clock 截止纪律）
//
// ============================ 运行口径声明（强制） ============================
// 1. 单实例生命周期结构约束（EB-DEF-2 同构，tests/core/test_eventbus.cpp 先例）：
//    GpuAssembly::Init 期经 core::RegisterEvent(kAssetLoadedEventName) 登记——
//    eventbus 注册名重名在 DEBUG 为 KASSERT（eventbus.cpp:185），且
//    EventBusShutdown 不复位注册表（EB-DEF-2）→ 单进程内 GpuAssembly::Init 只能
//    成功一次。本文件据此采用【单 fixture 一次性 Init + 逐用例 GpuAssembly::Shutdown
//    幂等复位】结构（Shutdown 清在途登记/待发布队列/重试去重位并复位槽位池，
//    gpu_assembly.cpp:361-372——逐用例状态自持由 guard 承接）：
//      · EnsureEventBus/EnsureHeapReady/fixture Init 全部进程级幂等单次；
//      · 每用例经 CaseGuard：帧首 ga.Shutdown() 复位 + 替身计数清零 + 订阅挂载，
//        用例尾 ga.Shutdown() + 退订 + cpuBlob 释放——零跨用例隐式依赖；
//      · 双模式兼容：整进程顺序运行（--order decl 默认）与 tools/run_test.sh
//        --per-case 逐用例隔离运行均通过；用例间零声明序耦合。
// 2. 时间限制（强制）：全部执行经 tools/run_test.sh 限时；并发/轮询循环一律
//    steady_clock 截止时间（超时置失败后退出），无无限阻塞等待；任何 TIMEOUT
//    视为测试失败：
//      tools/run_test.sh build/bin/test_gpu_assembly             # 整进程 60s
//      tools/run_test.sh build/bin/test_gpu_assembly --per-case  # 逐用例 30s/用例
// 3. 压力分档（v1.10 强制）：并发/性能用例加 [stress] 标签，迭代规模经文件内
//    常量 STRESS_SCALE（调试档 = 千级并发迭代基准 ×1；全量档 -DSTRESS_FULL
//    ×16 含 1GB 资产集）；快闸门跑调试档，终局全闸门 -DSTRESS_FULL 跑全量。
// 4. t08b 全档用例（D-GA-2 已裁定收口，2026-12-02）：再失败保持 Failed{UploadFailed}
//    ——零 PublishFailure / 零 Kick / 零重试武装（impl 以重试去重位判别：首败全链 /
//    再败仅 Transition(Loading→Failed)+Error 日志；registry PublishFailure 不可变
//    契约不动，asset-B 零改动）。DEBUG 档以「零二次写入不 abort + 原因链保持首发布」
//    黑盒承载，Kick/重试武装经 G-S2/G-S3 替身计数锚定；D-GA-2 返修落地前，旧实现
//    （二次 PublishFailure）在本用例 DEBUG 档预期红（abort）。
//
// ============================ 编译命令（主会话执行） =========================
// 派发契约命令（逐字）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/asset/test_gpu_assembly.cpp -o test_gpu_assembly
// 完整链接闭包（被测叶 + 依赖叶实现 + core 全量；math header-only）：
//   mkdir -p build/bin
//   clang++ -std=c++20 -Iinclude -Itests/third_party -pthread \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_gpu_assembly.cpp \
//     src/asset/gpu_assembly.cpp src/asset/registry.cpp \
//     src/asset/decoders.cpp src/asset/loaders/ktex_stb_loader.cpp \
//     src/core/*.cpp src/core/*/*.cpp \
//     -o build/bin/test_gpu_assembly
// ★ 闸门闭包警示（替身 TU 口径，回报主会话）：
//   RAHI 消费面按派发裁定⑤以替身承接——本 TU 携带 engine::rahi::EnqueueUpload
//   唯一替身定义（可控故障注入 + 回调手动触发 + 入队即拷贝吞吐承接）。
//   tools/gate.py _link_sources 默认经 module_edges（asset→rahi）并入 src/rahi
//   全部登记叶——src/rahi/upload.cpp 真值 EnqueueUpload 将与本替身【撞重定义】，
//   gpu_assembly/eviction 两叶闸门闭包必须排除 src/rahi/**（零 src/rahi TU）。
//   core 真值 TU（base_types/memory/platform/eventbus 等）与 guid.cpp/platform.cpp
//   自动入链不替身（真值承接）；src/asset/guid.cpp 不在本闭包（registry 先例）。
// trap 变体（独立 TU，DEBUG 断言触发段，期望 SIGABRT 退出码 134 / -6 = 通过）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -pthread \
//     -DGPU_ASSEMBLY_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_gpu_assembly.cpp \
//     src/asset/gpu_assembly.cpp src/asset/registry.cpp \
//     src/asset/decoders.cpp src/asset/loaders/ktex_stb_loader.cpp \
//     src/core/*.cpp src/core/*/*.cpp \
//     -o build/bin/trap_gpu_assembly
//
// 主会话闸门命令（RAHI 闭包排除警示同上）：
//   python3 tools/gate.py fast asset/gpu_assembly   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full asset/gpu_assembly   # 全闸门：DEBUG+RELEASE+NOEX+trap
//
// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常①上传全链（钩子→EnqueueUpload→回调→Ready→AssetLoaded）→ t02
// 正常②CPU-only 直通 Ready（无 gpuHandles/无上传面）→ t03
// 正常③直通与上传混合批量消费 → t04
// 正常④AssetLoaded 唯一发布点断言（全模块扫描）→ t05（src/asset/** +
//   include/asset/** 发布点符号扫描：core::Publish / PublishAssetLoaded /
//   "asset.asset_loaded" 字面量仅 gpu_assembly 两文件命中）
// 边界①1ms 截断顺延且进度单调 → t06（批量上限 64/帧 + null-frame 顺延 + FIFO
//   次序严格单调；1ms 计时截断本体归 AS-3 侧，本叶按批消费口径）
// 边界②上传单块 16MB 对齐边界 → t07（=16MB 单块 / +1 字节双块 16MB+1；每块
//   ≤ rahi::kUploadMaxChunkBytes 且分块字节和 == 载荷）
// 边界③重试去重位边界（恰好 1 次）→ t08（逐 Record 独立去重 + 重试链成功终态）
//   + t08b（同一 Record 再失败保持 Failed：零重发布/零 Kick/零重试武装，D-GA-2 裁定口径）
// 边界④上传完成晚于关停（CAS 丢弃）→ t09（trampoline in_use=false 静默 +
//   OnUploadComplete 直调静默）+ t20（Shutdown 待发布队列丢弃）
// 异常①RAHI OOM 注入 → Failed{UploadFailed}+一轮驱逐+重试 1 次 → t10
//   （kick 每失败轮恰 1 次 = AS-4 KickRetryEvictionRound 联动，集成②同承载）
// 异常②gpuAssembler 钩子失败原因链可查 → t11（errorCtx 直填/零句柄产出契约
//   违例/在途登记表耗尽三链，ReadFailure 逐字对账）
// 异常③直通判定对非 0.0 份额+空 assembler 组合不命中 → t12（GA-1 双条件五组合）
// 并发①RAHI 回调线程翻转与 [Game] 驱逐竞争（CAS 保护，Ready 不被 Evicting 覆盖）
//   → t13（回调线程 CAS vs [Game] Evicting 仲裁竞争，终态完备性断言）
// 并发②多消息并发上传在途登记一致性（TSAN）→ t14 [stress]（4 回调线程 × 并发
//   [Game] 排水，终态 Ready ⇒ AssetLoaded 恰 1 次——D-GA-1 契约忠实断言）
// 并发③回调发布转投 [Game] 队列次序 → t15（排水批内 D-G3 硬性序：先
//   WriteGpuHandles 再 AssetLoaded 发布——订阅回调时点句柄集非空观测）
// 性能①1GB 资产集装配压测 <0.5ms 均值 → t16 [stress]（全量档 1024×1MB=1GB）
// 性能②零分配探针 → t18（稳态帧 MemQueryStats Asset+PerFrame 双 Tag delta==0）
// 性能③上传吞吐 ≥1GB/s 联动基准 → t17 [stress]（全量档 64×16MB=1GB 拷贝面）
// 集成①与 AS-3：PollAssemblyBatch 批量/顺延语义 → t06
// 集成②与 AS-4：KickRetryEvictionRound 联动 → t08/t10（kick 投递语义替身恰次断言）
// 集成③与 AS-2：句柄集写面/翻转/发布契约 → t02（ViewGpuHandles 对账 + CAS 提前
//   可见 + 句柄后落方案 A 窗口观测）+ t15（D-G3 批内序）
// 集成④与 Scene S-6：Level/Prefab 注册形态端到端直通加载 → t03（0.0 份额+
//   空 assembler 形态端到端）
// 合规（零 Renderer 符号/零文件 IO/解码符号/绕钩子直写句柄集路径零出现/每帧路径
//   堆分配探针/AssetReloaded 零发布点）→ t05（符号扫描）+ t18（MEM-R05 探针）
// 附加：t01 生命周期基线（Init 装配/空帧报表/Shutdown 幂等复位/事件 ABI 面）/
//   t19 载荷环 1024 槽覆盖与回绕（裁定注记①：覆盖未派发载荷不静默行为面）/
//   t21 非法提交与无效票据丢弃面（§5 非法提交行）/ t22 预算计时面（PERF-R04
//   GA-4 方案 A 计费：空帧 <1ms + 慢 poll 计入 >1ms）
//
// ================== 缺陷/口径登记（比对设计契约 vs 实现） ====================
// 【缺陷候选 D-GA-1（高，契约忠实断言 t14 暴露——预期快闸门红，待 module-implementer
//   返修后转绿）】OnUploadComplete 转投先于 CAS 翻转，竞争窗口内 [Game] 排水
//   永久漏发 AssetLoaded：
//   契约依据：详设 §2 OnUploadComplete 行「在途登记销毁 → Transition(→Ready) →
//   句柄/发布转投 [Game] 队列」（翻转先于转投）+ 头注 D-G3「回调线程 CAS 翻转 +
//   [Game] 帧首排水」。
//   实现行为：src/asset/gpu_assembly.cpp :597-620——pending_.Push（:607）先于
//   registry_->Transition(Loading→Ready)（:615）。[Game] DrainPendingReady 恰在
//   「已 Push、未翻转」窗口弹出该项时 ReadLoadState==Loading → 静默丢弃（:674-679
//   非 Ready 分支），随后回调翻转生效 → Record 终态 Ready 但 AssetLoaded 永不发布
//   （完备性违约；下游凭事件取 ViewGpuHandles，漏发=资源卡死）。
//   建议返修：翻转先行（CAS 成功后再 Push；CAS 失败路径不 Push）——与详设 §2
//   顺序逐字一致，且排水非 Ready 分支回归「CAS 丢弃后到达」本义。
// 【缺陷 D-GA-2（已裁定收口，2026-12-02）】重试链二次失败路径与 registry 发布契约：
//   发现：再提交通道重入 AssemblyCommitOne（Failed→Loading 重入）→ 再失败 →
//   OnUploadFailed → registry_->PublishFailure 二次写入——registry.cpp:171-173 发布
//   契约「此后不可变，二次写入 DEBUG KASSERT」→ DEBUG 档 abort；RELEASE 静默拒绝。
//   裁定：采纳详设 §4 失败行逐字「再失败保持 Failed{UploadFailed}」——再败不重发布
//   （registry 不可变契约不动，asset-B 零改动）；impl 返修方向 = OnUploadFailed 以
//   重试去重位判别：首败全链（PublishFailure+Failed+Kick+重试武装）/ 再败仅
//   Transition(Loading→Failed)+Error 日志（Failed 翻转合法性 = failure_published 已
//   置位，满足 registry :153 配对守卫）。
//   测试承载（本文件已按裁定对齐）：t08 主档「逐 Record 独立去重恰 1 次」（首败链
//   不变，兼容）；t08b 全档承载再败面（零 PublishFailure/零 Kick/零重试武装 + 状态
//   Failed 恒持 + 原因链保持首发布）；原 trap03（二次 PublishFailure 触发 KASSERT
//   佐证）随裁定作废删除，行为面由全档 t08b 黑盒承接。
// 登记-1（口径注记，非缺陷）：PublishHookFailure 对「在途登记表耗尽」复用
//   kErrorAssetDecodeFailed（D-G2 终态锚定同径，§5 钩子失败行承载）——语义映射
//   口径照写，编号增补权归 AS-11/asset_errors.h 通道。
// 登记-2（口径注记，非缺陷）：DrainPendingReady 排水序 = LIFO（pending_ Pop 尾，
//   gpu_assembly.cpp:670-671）——设计未承诺 FIFO 次序，t15 按集合完备性 + 批内
//   D-G3 序断言，不断言项间次序。
// 登记-3（口径注记，非缺陷）：空载荷（src.empty()）分块数 = 1（EnqueueAndArmUpload
//   src.empty() 分支）——真实 RAHI EnqueueUpload 空载荷拒绝 InvalidParam，替身
//   放行；空载荷路径黑盒不可达（解码产物非空前置），注记留档。
// 登记-4（口径注记，非缺陷）：EnqueueAndArmUpload 先武装 pendingChunks 再入队
//   （gpu_assembly.cpp:543-545）——回调早于剩余块入队到达的窗口由武装先行承接；
//   黑盒面以 t07 双块分次触发承接（先到块不触发完成，末块触发）。
// SKIP/对账注记（缺项对账）：
//   SKIP-1 载荷环覆盖「Log Error 不静默」的日志内容断言：core::Log 无公共 sink
//     注入面（LogInit 为 internal 且重复 Init 语义未登记）——溢出行为面（继续
//     发布 + 环槽取模回绕 + 不崩溃）由 t19 承载，日志面留 diag 集成期。
//   SKIP-2 PERF-R04 连续超预算告警（consecutive_over_budget_ ≥2 → Warn）：告警
//     日志面同 SKIP-1 不可断言；计费面（report.assemblyMs > 1ms）由 t22 慢 poll
//     注入承接，连续计数面留集成期。
//   SKIP-3 device_==nullptr → kErrorRhiInvalidHandle 路径：fixture Init 期固化
//     device 指针不可逐例置空；该路径与「排队失败视同上传失败」（§5）同径，由
//     t10/t08 替身拒绝入队等价承接。
//   SKIP-4 Shutdown 清重试去重位（§3 随终态清除）的行为面：观测需同一 Record
//     Shutdown 后再失败且重试重新武装——随 D-GA-2 返修落地后补测（t08b 已全档化）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_set>
#include <vector>

#include "asset/gpu_assembly.hpp"

namespace asset = engine::asset;
namespace core = engine::core;
namespace rahi = engine::rahi;

using core::u32;
using core::u64;
using core::u8;
using core::u16; // 主会话直修（gate）：ReceivedEvent.typeTag 字段类型缺别名

// =============================================================================
// 冻结面编译期镜像（比对基准 = 派发裁定 + asset_errors.h 唯一真值头 + 实现 hpp）
// =============================================================================
static_assert(asset::kErrorAssetUploadFailed == 0x0005'0006u,
              "错误码镜像（asset_errors.h 唯一真值头）：UploadFailed（详设 §2/§5 给定）");
static_assert(asset::kErrorAssetDecodeFailed == 0x0005'0005u,
              "错误码镜像（asset_errors.h 唯一真值头）：DecodeFailed（Core §7 终态锚定，D-G2 升格）");
static_assert(asset::kErrorAssetStateConflict == 0x0005'000Bu,
              "错误码镜像（asset_errors.h 唯一真值头）：StateConflict（经 include 承接）");
static_assert(asset::kErrorAssetInvalidParam == 0x0001'0002u,
              "Core 通用段镜像：InvalidParam");
static_assert(asset::kGpuAssemblyPayloadRingSlots == 1024u,
              "AssetLoaded 载荷环 1024 槽（与事件总线单帧 ≤1000 告警阈值同量纲，裁定批复）");
static_assert(asset::kGpuAssemblyMaxCommitBatch == 64u,
              "单帧批暂存上限 64（1ms 截断归 AS-3 侧）");
static_assert(asset::kGpuAssemblyDefaultMaxInFlight == 256u,
              "在途登记容量默认值 256（Init 预分配固化）");
static_assert(asset::kAssetLoadedEventTypeTag == 1u,
              "事件 typeTag = 1（载荷 = 句柄票据 8B）");
static_assert(asset::kAssetLoadedEventName == "asset.asset_loaded",
              "eventbus 注册名（GA-2 方案 A）");
static_assert(rahi::kUploadMaxChunkBytes == (16ull << 20),
              "GPU-R05：单块 ≤16MB（rahi::kUploadMaxChunkBytes）");
static_assert(std::is_trivially_copyable_v<core::Event> &&
                  std::is_trivially_copyable_v<asset::RecordRef> &&
                  std::is_trivially_copyable_v<asset::ErasedLoadHandle>,
              "eventbus Event ABI {id, typeTag, payload span} 与票据值语义（eventbus.hpp:38）");

// =============================================================================
// 压力分档（v1.10 强制）：文件内常量 STRESS_SCALE；-DSTRESS_FULL 切全量档
// =============================================================================
#if defined(STRESS_FULL)
inline constexpr u32 STRESS_SCALE = 16u; // 全量档：1GB 资产集 / 千级×16 并发迭代
#else
inline constexpr u32 STRESS_SCALE = 1u;  // 调试档：千级迭代基准（快闸门）
#endif

namespace {

// ---- 测试数据源（确定性构造，无随机依赖）------------------------------------

asset::Guid MakeGuid(u64 seq) {
    // hi 非零、lo 非零且随 seq 严格递增——seq 全值域两两相异且恒非 Null。
    return asset::Guid{0xA55E7000'00000000ull + (seq >> 8), 0x0000'00FF'FFFF'0000ull + seq};
}

std::atomic<u64> gGuidSeq{1}; // 进程级唯一（fixture Registry 跨用例共存——防 GUID 撞既有 Record）

// ---- 并发/轮询统一截止时间（强制：steady_clock，超时置失败标志后退出）----------
using SteadyClock = std::chrono::steady_clock;

struct Deadline {
    SteadyClock::time_point tp;
    static Deadline After(double seconds) {
        return Deadline{SteadyClock::now() +
                        std::chrono::duration_cast<SteadyClock::duration>(std::chrono::duration<double>(seconds))};
    }
    bool Hit() const { return SteadyClock::now() >= tp; }
};

// ---- heap 就绪惯例（test_memory.cpp EnsureHeapReady 同口径：幂等；容量随压力档）----
bool EnsureHeapReady() {
#if defined(STRESS_FULL)
    constexpr core::AllocProfile kProfile{u64{4} << 30, u64{16} << 20}; // 4GB（1GB 压测集承载）
#else
    constexpr core::AllocProfile kProfile{u64{512} << 20, u64{16} << 20}; // 512MB 调试档
#endif
    const core::Result<void> r = core::GeneralHeapInit(kProfile);
    return r.IsOk() || r.TryUnwrap() == 0x0014u; // memory.cpp 重复 Init 占位段视为就绪
}

// ---- 源码扫描原语（t05 合规面；EngineRoot 自 cwd 上溯定位）--------------------

std::string FindEngineRoot() {
    namespace fs = std::filesystem;
    fs::path cwd = fs::current_path();
    for (int i = 0; i < 6; ++i) {
        std::error_code ec;
        if (fs::exists(cwd / "include" / "asset" / "gpu_assembly.hpp", ec)) {
            return cwd.string();
        }
        const fs::path parent = cwd.parent_path();
        if (parent == cwd) {
            break;
        }
        cwd = parent;
    }
    return {};
}

std::string ReadTextFile(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f.is_open()) {
        return {};
    }
    std::string out;
    char buf[4096];
    while (f.read(buf, sizeof(buf)) || f.gcount() > 0) {
        out.append(buf, static_cast<std::size_t>(f.gcount()));
        if (!f) {
            break;
        }
    }
    return out;
}

u32 CountOccurrences(const std::string& text, std::string_view needle) {
    if (needle.empty()) {
        return 0;
    }
    u32 n = 0;
    for (std::size_t pos = text.find(needle); pos != std::string::npos;
         pos = text.find(needle, pos + needle.size())) {
        ++n;
    }
    return n;
}

// vk[A-Z] / Vk[A-Z] 符号扫描（DEP-R04 同口径，免 regex 开销）。
u32 CountVulkanSymbols(const std::string& text) {
    u32 hits = 0;
    if (text.size() < 3) {
        return 0;
    }
    for (std::size_t i = 0; i + 2 < text.size(); ++i) {
        const char c = text[i];
        if ((c == 'v' || c == 'V') && text[i + 1] == 'k' &&
            std::isupper(static_cast<unsigned char>(text[i + 2])) != 0) {
            ++hits;
        }
    }
    return hits;
}

// =============================================================================
// RAHI 消费面替身（派发裁定⑤；src/rahi/*.cpp 不入链——撞重定义警示见文件头）
// =============================================================================

struct CapturedChunk {
    rahi::UploadTicket ticket{};
    rahi::UploadCallback onComplete = nullptr;
    void* userData = nullptr;
    u64 bytes = 0;
};

struct RahiStub {
    enum class Mode : u8 { Ok, FixedErr, QueueFull };
    Mode mode = Mode::Ok;
    core::ErrorCode fixedErr = rahi::kErrorRhiOutOfDeviceMemory;
    u64 nextBatchId = 1; // 代际票据单调递增不复用（rahi_abi.h §2.4 语义同构）
    std::vector<CapturedChunk> chunks; // 入队序（commit 序）
    std::vector<u8> sink;              // 入队即拷贝承接（§3.3；吞吐基准拷贝面）

    void Reset() {
        mode = Mode::Ok;
        chunks.clear();
        // sink 容量保持（16MB 固定承接面，拷贝覆写）
    }
};

RahiStub gRahi; // 单 TU 替身承载（[Game] 单线程提交面；worker 仅只读触发捕获项）

std::atomic<u64> gNextFakeHandle{0x1'0000'0000ull}; // 钩子产出句柄值确定性序列

} // namespace

namespace engine::rahi {

// 替身唯一真值定义（本 TU）：dst 校验零面（opaque 指针透传）、模式化故障注入、
// 入队即拷贝、票据单调递增；完成回调由测试显式触发（RAHI 回调线程语义仿真）。
Result<UploadTicket> EnqueueUpload(RhiDevice* /*device*/, const UploadDesc& desc) {
    if (gRahi.mode == RahiStub::Mode::QueueFull) {
        return core::MakeErr<UploadTicket>(kErrorRhiUploadQueueFull, "stub: upload queue full");
    }
    if (gRahi.mode == RahiStub::Mode::FixedErr) {
        return core::MakeErr<UploadTicket>(gRahi.fixedErr, "stub: fixed upload error");
    }
    CapturedChunk c{};
    c.ticket = UploadTicket{gRahi.nextBatchId++};
    c.onComplete = desc.onComplete;
    c.userData = desc.userData;
    c.bytes = desc.srcData.size();
    if (!desc.srcData.empty()) { // 入队即拷贝（§3.3）——固定 16MB 承接面覆写拷贝
        const u64 n = c.bytes < gRahi.sink.size() ? c.bytes : gRahi.sink.size();
        if (n > 0) {
            std::memcpy(gRahi.sink.data(), desc.srcData.data(), static_cast<std::size_t>(n));
        }
    }
    gRahi.chunks.push_back(c);
    return core::MakeOk(c.ticket);
}

} // namespace engine::rahi

namespace {

// ---- gpuAssembler 钩子桩（[Game]；G-S3：void* record 指向 GpuAssemblyHookOutput）----

rahi::UploadDesc MakeUploadDesc() {
    rahi::UploadDesc u{};
    u.dstBuffer.index = 7;
    u.dstBuffer.generation = 1;
    u.firstMip = 0;
    u.mipCount = 0;
    return u;
}

void HookHandles2(const asset::DecodeContext& /*ctx*/, void* record) {
    auto* out = static_cast<asset::GpuAssemblyHookOutput*>(record);
    const u64 base = gNextFakeHandle.fetch_add(2);
    out->gpuHandles[0] = base;
    out->gpuHandles[1] = base + 1;
    out->handleCount = 2;
    out->upload = MakeUploadDesc();
}

void HookFail(const asset::DecodeContext& /*ctx*/, void* record) {
    auto* out = static_cast<asset::GpuAssemblyHookOutput*>(record);
    out->errorCtx.Set("gpuAssembler 钩子注入失败：材质流损坏");
}

void HookZeroHandles(const asset::DecodeContext& /*ctx*/, void* /*record*/) {
    // 零句柄 + 空 errorCtx → 实现按「钩子契约违例」失败行承接（gpu_assembly.cpp:463-465）
}

enum class HookKind : u8 { None, Handles2, Fail, ZeroHandles };

// =============================================================================
// 单 fixture（EB-DEF-2 同构约束：Init 进程级单次；逐用例 Shutdown 幂等复位）
// =============================================================================

struct ReceivedEvent {
    core::EventId id = core::kInvalidEventId;
    u16 typeTag = 0;
    asset::ErasedLoadHandle ticket{};
    asset::RecordRef rec{};
    u32 gpuHandleCount = 0;
    asset::LoadState state = asset::LoadState::Unloaded;
};

struct Fixture {
    asset::Registry registry{32768, nullptr}; // 跨用例共存（结算池 nullptr = 逐项净结算降级）
    asset::GpuAssembly ga;
    RahiStub rahiShim{}; // 语法占位（真替身 = 文件级 gRahi，此处保留清账挂点）

    // AS-3 PollAssemblyBatch 桥接替身
    std::vector<asset::GpuAssemblyMessage> pollQueue;
    u64 pollCursor = 0;
    u32 pollDelayMs = 0;

    // G-S2 投递语义替身计数（恰次断言）
    std::atomic<u32> retryCount{0};
    std::atomic<u32> kickCount{0};

    // AssetLoaded 订阅面
    std::vector<ReceivedEvent> events;
    core::EventId assetLoadedId = core::kInvalidEventId;
};

Fixture& Fx() {
    static Fixture f;
    return f;
}

// PollAssemblyBatch 替身（[Game]；FIFO 弹出 ≤max 条；可注入延迟承接 PERF-R04 计费）
core::u32 PollFn(asset::GpuAssemblyMessage* out, core::u32 max, void* /*user_data*/) {
    Fixture& fx = Fx();
    if (fx.pollDelayMs != 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(fx.pollDelayMs));
    }
    core::u32 n = 0;
    while (n < max && fx.pollCursor < fx.pollQueue.size()) {
        out[n] = std::move(fx.pollQueue[static_cast<std::size_t>(fx.pollCursor)]);
        ++fx.pollCursor;
        ++n;
    }
    return n;
}

// AS-3 再提交通道替身（投递语义：回调线程可调 = 仅投递请求；恰次断言承接）
void RetryFn(asset::RecordRef /*record*/, void* /*user_data*/) { ++Fx().retryCount; }

// AS-4 KickRetryEvictionRound 替身（投递语义；恰次断言承接）
void KickFn(void* /*user_data*/) { ++Fx().kickCount; }

// AssetLoaded 订阅回调（[Game] 同步广播；仅主线程发布 → 零锁）
void OnAssetLoaded(const core::Event& e) {
    Fixture& fx = Fx();
    ReceivedEvent ev{};
    ev.id = e.id;
    ev.typeTag = e.typeTag;
    REQUIRE(e.payload.size() == sizeof(asset::ErasedLoadHandle)); // GA-2 方案 A：载荷 = 票据 8B
    std::memcpy(&ev.ticket, e.payload.data(), sizeof(asset::ErasedLoadHandle));
    ev.rec = fx.registry.ValidateErasedHandle(ev.ticket);
    ev.state = fx.registry.ReadLoadState(ev.rec);
    ev.gpuHandleCount = static_cast<u32>(fx.registry.ViewGpuHandles(ev.rec).size());
    fx.events.push_back(ev);
}

u8 gDummyDevice[64]; // opaque RhiDevice 承接位（替身零解引用）

bool EnsureFixture() {
    static bool done = false;
    if (done) {
        return true;
    }
    done = true;
    REQUIRE(EnsureHeapReady());
    core::EventBusInit(1024); // 容量 2 的幂（EB-DEF-1 修正口径）；单进程单次
    Fixture& fx = Fx();
    asset::GpuAssemblyConfig cfg{};
    cfg.registry = &fx.registry;
    cfg.device = reinterpret_cast<rahi::RhiDevice*>(gDummyDevice);
    cfg.poll_batch = &PollFn;
    cfg.poll_user_data = nullptr;
    cfg.retry_resubmit = &RetryFn;
    cfg.retry_user_data = nullptr;
    cfg.kick_eviction = &KickFn;
    cfg.kick_user_data = nullptr;
    cfg.max_in_flight = asset::kGpuAssemblyDefaultMaxInFlight;
    const core::ErrorCode err = fx.ga.Init(cfg);
    REQUIRE(err == core::kErrorOk);
    fx.assetLoadedId = 1; // 装配期首个 RegisterEvent（顺序分配自 1，eventbus §3 注册制稠密）——t01 锚定
    gRahi.sink.resize(rahi::kUploadMaxChunkBytes); // 16MB 入队即拷贝承接面
    return true;
}

// ---- 逐用例守卫（帧首复位 + 订阅挂载 + 用例尾清账）------------------------------

struct CaseGuard; // 前向声明（数据构造原语经全局指针登记归账）
CaseGuard* gGuard = nullptr;

struct CaseGuard {
    core::SubToken tok{};
    std::vector<asset::RecordRef> caseRecords; // cpuBlob 归账（用例尾统一释放）
    core::FrameArena arena;

    CaseGuard() : arena() {
        REQUIRE(EnsureFixture());
        REQUIRE(arena.Init(1u << 20));
        Fixture& fx = Fx();
        fx.ga.Shutdown();  // 幂等复位：在途登记/待发布队列/重试去重位/槽位池（§4 销毁行）
        fx.rahiShim.Reset();
        gRahi.Reset();
        fx.pollQueue.clear();
        fx.pollCursor = 0;
        fx.pollDelayMs = 0;
        fx.events.clear();
        fx.retryCount = 0;
        fx.kickCount = 0;
        tok = core::Subscribe(fx.assetLoadedId, &OnAssetLoaded);
        REQUIRE(tok.IsValid());
        gGuard = this;
    }
    ~CaseGuard() {
        gGuard = nullptr;
        core::Unsubscribe(tok);
        Fx().ga.Shutdown();
        for (const asset::RecordRef& rec : caseRecords) {
            Fx().registry.FreeCpuBlob(rec); // 跨用例共存 Registry 的载荷归账
        }
        arena.Shutdown();
    }

    asset::GpuAssemblyFrameCtx FrameCtx() { // 主会话直修（gate）：去 const——ctx.frame 为非 const 指针
        asset::GpuAssemblyFrameCtx ctx{};
        ctx.frame = &arena;
        return ctx;
    }
    void Track(asset::RecordRef rec) { caseRecords.push_back(rec); }
};

// ---- 测试数据构造原语 ----------------------------------------------------------

core::OwnedBuffer MakeBlob(u64 size, u64 seq) {
    REQUIRE(size >= 8);
    core::OwnedBuffer b;
    b.data = static_cast<u8*>(core::MemAlloc(size, 16, core::MemTag::Asset)); // 16 对齐契约（陷阱 #4）
    REQUIRE(b.data != nullptr);
    b.size = size;
    b.tag = core::MemTag::Asset;
    std::memcpy(b.data, &seq, sizeof(u64)); // 首 8B 承载序号（次序断言数据源）
    for (u64 i = 8; i < size; ++i) {
        b.data[i] = static_cast<u8>((i * 31u + seq) & 0xFFu);
    }
    return b;
}

asset::RecordRef MakeRecordRaw() {
    const asset::RecordRef rec =
        Fx().registry.RecordCreate(MakeGuid(gGuidSeq.fetch_add(1)), {}, asset::LoadFlags{});
    REQUIRE(rec.IsValid());
    gGuard->Track(rec);
    return rec;
}

asset::RecordRef MakeRecord() { // 管线口径：Unloaded→Loading 后供入装配
    asset::RecordRef rec = MakeRecordRaw();
    REQUIRE(Fx().registry.Transition(rec, asset::LoadState::Unloaded, asset::LoadState::Loading) ==
            core::kErrorOk);
    return rec;
}

// 类型注册（fixture Registry 跨用例共存 → 名称全局唯一；份额预算：全 TU 非零 share
// 统一取微小值 0.001f（合计 0.003，任意叠加不越顶——registry §4 合计校验同径），
// 其余类型一律 0.0 份额——T-1 表达位/直通判定数据源；「非零份额」语义仅需 >0）
asset::ResourceTypeId RegType(HookKind kind, float share, std::string_view tag) {
    asset::ResourceTypeDesc d{};
    static std::atomic<u32> typeSeq{0};
    char name[64];
    std::snprintf(name, sizeof(name), "asset_ga.%s.%u", tag.data(), typeSeq.fetch_add(1));
    d.name = name;
    d.memoryBudgetShare = share;
    d.loader = nullptr;
    switch (kind) {
        case HookKind::Handles2: d.gpuAssembler = &HookHandles2; break;
        case HookKind::Fail: d.gpuAssembler = &HookFail; break;
        case HookKind::ZeroHandles: d.gpuAssembler = &HookZeroHandles; break;
        case HookKind::None: d.gpuAssembler = nullptr; break;
    }
    d.evictor = nullptr;
    const core::Result<asset::ResourceTypeId> r = Fx().registry.RegisterTypeStorage(d);
    REQUIRE(r.IsOk());
    return r.value;
}

asset::GpuAssemblyMessage MakeMessage(asset::RecordRef rec, asset::ResourceTypeId type, u64 blobSize,
                                      u64 blobSeq) {
    asset::GpuAssemblyMessage m{};
    m.record = rec;
    m.type = type;
    m.cpuBlob = MakeBlob(blobSize, blobSeq);
    return m;
}

// 直通便捷提交（CommitCpuOnly 直调路径）
core::ErrorCode CommitCpuDirect(asset::ResourceTypeId type, u64 blobSize) {
    asset::RecordRef rec = MakeRecord();
    asset::GpuAssemblyMessage m = MakeMessage(rec, type, blobSize, gGuidSeq.load());
    return Fx().ga.CommitCpuOnly(m);
}

u32 EventCount() { return static_cast<u32>(Fx().events.size()); }

// ---- 上传完成/失败触发原语（RAHI 回调线程语义仿真）------------------------------
// Worker 线程路径必须零 Catch2 断言（主线程断言约束）→ Unchecked 版本供线程使用。

void FireChunkUnchecked(u64 chunkIdx, core::ErrorCode result) noexcept {
    const CapturedChunk c = gRahi.chunks[static_cast<std::size_t>(chunkIdx)]; // 值拷贝（线程安全读取）
    if (c.onComplete != nullptr) {
        c.onComplete(c.ticket, result, c.userData); // → UploadTrampoline（D-G5 槽位反查）
    }
}

void FireChunk(u64 chunkIdx, core::ErrorCode result) {
    REQUIRE(chunkIdx < gRahi.chunks.size());
    FireChunkUnchecked(chunkIdx, result);
}

u64 FireAllChunks(core::ErrorCode result) {
    const u64 n = gRahi.chunks.size();
    for (u64 i = 0; i < n; ++i) {
        FireChunk(i, result);
    }
    return n;
}

} // namespace

// =============================================================================
// 用例（每用例自持：CaseGuard 复位/清账；零声明序耦合）
// =============================================================================

// ---- t01 生命周期基线（Init 装配 / 空帧报表 / Shutdown 幂等复位 / 事件 ABI 面）----
TEST_CASE("asset_ga.t01 生命周期基线：Init 装配与空帧报表与 Shutdown 幂等复位与事件 ABI 面",
          "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;

    // 空帧报表：consumed==0、装配耗时 <1ms（PERF-R04 预算内，GA-4 方案 A 计费口径）
    const asset::AssemblyConsumeReport empty = Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(empty.consumed == 0);
    REQUIRE(empty.assemblyMs >= 0.0);
    REQUIRE(empty.assemblyMs < 1.0);

    // AssetLoaded 事件 ABI 面（GA-2 方案 A）：注册名顺序分配 id=1（装配期首个注册）
    const asset::ResourceTypeId cpuType = RegType(HookKind::None, 0.0f, "t01cpu");
    REQUIRE(Fx().ga.IsCpuOnlyPassthrough(cpuType));
    REQUIRE(CommitCpuDirect(cpuType, 64) == core::kErrorOk);
    REQUIRE(EventCount() == 1);
    const ReceivedEvent& ev = Fx().events[0];
    REQUIRE(ev.id == 1); // 注册制顺序分配自 1（eventbus hpp:35）；fixture Init 为进程首个注册
    REQUIRE(ev.id != core::kInvalidEventId);
    REQUIRE(ev.typeTag == asset::kAssetLoadedEventTypeTag);
    REQUIRE(ev.ticket.IsValid());
    REQUIRE(ev.rec.IsValid());
    REQUIRE(ev.state == asset::LoadState::Ready);
    REQUIRE(ev.gpuHandleCount == 0); // 直通零 gpuHandles（T-1 结论②）

    // Shutdown 幂等 ×2 + 复位后 fixture 仍可用（槽位池重建，§4 销毁行）
    Fx().ga.Shutdown();
    Fx().ga.Shutdown();
    REQUIRE(Fx().ga.IsCpuOnlyPassthrough(cpuType));
    REQUIRE(CommitCpuDirect(cpuType, 64) == core::kErrorOk);
    REQUIRE(EventCount() == 2);
}

// ---- t02 上传全链（正常① + 集成③ AS-2 写面/翻转/发布契约）-----------------------
TEST_CASE("asset_ga.t02 上传全链：钩子到 EnqueueUpload 到回调 CAS 到排水到 AssetLoaded",
          "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t02gpu");
    REQUIRE_FALSE(Fx().ga.IsCpuOnlyPassthrough(gpuType)); // 双条件不命中（assembler 非空）

    const u64 blobSize = 4096;
    const u64 expectedHandleBase = gNextFakeHandle.load();
    asset::RecordRef rec = MakeRecord();
    Fx().pollQueue.push_back(MakeMessage(rec, gpuType, blobSize, 1));

    // 帧装配：poll → AssemblyCommitOne → 钩子 → EnqueueAndArmUpload
    const asset::AssemblyConsumeReport rep = Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(rep.consumed == 1);
    REQUIRE(gRahi.chunks.size() == 1);             // ≤16MB 单块
    REQUIRE(gRahi.chunks[0].bytes == blobSize);    // 上传源数据 = 解码产物（§3）
    REQUIRE(gRahi.chunks[0].onComplete != nullptr); // D-G5 static trampoline 入口挂接（private 缝——黑盒面按非空锚定）
    REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Loading); // 上传在途，未翻转
    REQUIRE(EventCount() == 0);                    // 无 AssetLoaded（发布归 [Game] 排水）

    // RAHI 回调线程完成：CAS 翻转（GA-5 方案 A，Ready 可见性提前）+ 转投待发布队列
    FireChunk(0, core::kErrorOk);
    REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Ready); // CAS 提前可见
    REQUIRE(EventCount() == 0);                                           // 转投待帧首排水
    REQUIRE(Fx().registry.ViewGpuHandles(rec).size() == 0); // 「Ready 先可见、句柄后落」方案 A 固有窗口

    // [Game] 帧首排水：WriteGpuHandles（AS-2 写面）→ PublishAssetLoaded（唯一发布点）
    const asset::AssemblyConsumeReport rep2 = Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(rep2.consumed == 0); // 本帧无新装配消息
    REQUIRE(EventCount() == 1);
    const ReceivedEvent& ev = Fx().events[0];
    REQUIRE(ev.rec.index == rec.index);
    REQUIRE(ev.rec.generation == rec.generation); // 票据反查同一 Record
    REQUIRE(ev.state == asset::LoadState::Ready);
    REQUIRE(ev.gpuHandleCount == 2); // D-G3 批内序：先写句柄后发布（订阅时点句柄集非空）
    const std::span<const u64> handles = Fx().registry.ViewGpuHandles(rec);
    REQUIRE(handles.size() == 2);
    REQUIRE(handles[0] == expectedHandleBase);
    REQUIRE(handles[1] == expectedHandleBase + 1);

    // 幂等面：重复排水无重复发布；Ready Record 重复提交 → StateConflict（§5 非法提交丢弃）
    (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(EventCount() == 1);
    asset::GpuAssemblyMessage dup = MakeMessage(rec, gpuType, blobSize, 2);
    REQUIRE(Fx().ga.AssemblyCommitOne(dup) == asset::kErrorAssetStateConflict);
    REQUIRE(EventCount() == 1);
}

// ---- t03 CPU-only 直通 Ready 端到端（正常② + 集成④ Scene S-6 形态）--------------
TEST_CASE("asset_ga.t03 CPU-only 直通 Ready 端到端（Scene S-6 形态：0.0 份额加空 assembler）",
          "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    // Scene S-6 注册形态：0.0 份额 + 空 gpuAssembler（T-1 表达位，数据驱动零特判）
    const asset::ResourceTypeId cpuType = RegType(HookKind::None, 0.0f, "t03cpu");
    REQUIRE(Fx().ga.IsCpuOnlyPassthrough(cpuType));

    const u64 blobSize = 1024;
    asset::RecordRef rec = MakeRecord();
    Fx().pollQueue.push_back(MakeMessage(rec, cpuType, blobSize, 3));

    const asset::AssemblyConsumeReport rep = Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(rep.consumed == 1);
    // 直通终态：Ready + 同步发布（统一发布点，不因直通分叉）
    REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Ready);
    REQUIRE(EventCount() == 1);
    REQUIRE(gRahi.chunks.empty()); // 不调 EnqueueUpload（无上传面）
    REQUIRE(Fx().registry.ViewGpuHandles(rec).size() == 0); // 不产 gpuHandles
    REQUIRE(Fx().registry.ViewCpuBlob(rec).size() == blobSize); // 解码产物落 Record.cpuBlob
    const ReceivedEvent& ev = Fx().events[0];
    REQUIRE(ev.rec.index == rec.index);
    REQUIRE(ev.rec.generation == rec.generation);
    REQUIRE(ev.state == asset::LoadState::Ready);
    REQUIRE(ev.gpuHandleCount == 0);
}

// ---- t04 直通与上传混合批量消费（正常③）----------------------------------------
TEST_CASE("asset_ga.t04 直通与上传混合批量消费", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId cpuType = RegType(HookKind::None, 0.0f, "t04cpu");
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t04gpu");

    constexpr u32 kEach = 16;
    std::vector<asset::RecordRef> recs;
    recs.reserve(kEach * 2);
    for (u32 i = 0; i < kEach; ++i) {
        asset::RecordRef rc = MakeRecord();
        Fx().pollQueue.push_back(MakeMessage(rc, cpuType, 64, i));
        recs.push_back(rc);
        asset::RecordRef rg = MakeRecord();
        Fx().pollQueue.push_back(MakeMessage(rg, gpuType, 128, i));
        recs.push_back(rg);
    }

    const asset::AssemblyConsumeReport rep = Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(rep.consumed == kEach * 2);
    REQUIRE(EventCount() == kEach);      // 直通同步发布
    REQUIRE(gRahi.chunks.size() == kEach); // 上传在途
    for (u32 i = 0; i < kEach; ++i) {
        REQUIRE(Fx().registry.ReadLoadState(recs[i * 2]) == asset::LoadState::Ready);
        REQUIRE(Fx().registry.ReadLoadState(recs[i * 2 + 1]) == asset::LoadState::Loading);
    }

    FireAllChunks(core::kErrorOk);
    (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx()); // 排水发布
    REQUIRE(EventCount() == kEach * 2);
    // 每 Record 恰发布 1 次（统一发布点，不因直通分叉）
    std::unordered_set<u32> published;
    for (const ReceivedEvent& ev : Fx().events) {
        REQUIRE(ev.rec.IsValid());
        published.insert(ev.rec.index);
    }
    REQUIRE(published.size() == recs.size());
    for (const asset::RecordRef& rec : recs) {
        REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Ready);
    }
}

// ---- t05 合规扫描（正常④ AssetLoaded 唯一发布点全模块扫描 + 合规行符号面）--------
TEST_CASE("asset_ga.t05 合规扫描：AssetLoaded 唯一发布点全模块扫描与零禁触符号面",
          "[asset][gpu_assembly]") {
    const std::string root = FindEngineRoot();
    REQUIRE_FALSE(root.empty());

    namespace fs = std::filesystem;
    std::vector<std::filesystem::path> files;
    const fs::path srcAsset = fs::path(root) / "src" / "asset";
    const fs::path incAsset = fs::path(root) / "include" / "asset";
    if (fs::exists(srcAsset)) {
        for (fs::recursive_directory_iterator it(srcAsset, fs::directory_options::skip_permission_denied), end;
             it != end; ++it) {
            if (it->is_regular_file() && it->path().extension() == ".cpp") {
                files.push_back(it->path());
            }
        }
    }
    if (fs::exists(incAsset)) {
        for (fs::directory_iterator it(incAsset), end; it != end; ++it) {
            const std::string ext = it->path().extension().string();
            if (it->is_regular_file() && (ext == ".hpp" || ext == ".h")) {
                files.push_back(it->path());
            }
        }
    }
    REQUIRE(files.size() >= 10); // asset 模块 TU 面（防扫描面意外收窄）

    // AssetLoaded 唯一发布点（全模块扫描）：发布符号/事件名字面量仅 gpu_assembly 两文件命中
    // 口径（hpp/cpp 分治）：字面量 "asset.asset_loaded" 唯一定义点 = hpp（cpp 经常量名
    // kAssetLoadedEventName 引用）；core::Publish( 唯一调用点 = cpp。
    for (const fs::path& p : files) {
        const std::string text = ReadTextFile(p);
        REQUIRE_FALSE(text.empty());
        const bool isLeafHpp = p.filename() == "gpu_assembly.hpp";
        const bool isLeafCpp = p.filename() == "gpu_assembly.cpp";
        const u32 publishSym = CountOccurrences(text, "PublishAssetLoaded");
        const u32 publishCall = CountOccurrences(text, "core::Publish(");
        const u32 eventName = CountOccurrences(text, "asset.asset_loaded");
        if (isLeafHpp || isLeafCpp) {
            REQUIRE(publishSym >= 1); // 声明（hpp）+ 定义（cpp）
            if (isLeafCpp) {
                REQUIRE(publishCall == 1);  // 唯一 core::Publish 调用点（§8 合规断言）
                REQUIRE(eventName == 0);    // cpp 无字面量（经常量名引用）
                REQUIRE(CountOccurrences(text, "kAssetLoadedEventName") >= 1); // 常量名引用 ≥1
            } else {
                REQUIRE(publishCall == 0);
                REQUIRE(eventName >= 1); // 字面量唯一定义点（hpp）
            }
        } else {
            REQUIRE(publishSym == 0);
            REQUIRE(publishCall == 0);
            REQUIRE(eventName == 0);
        }
    }

    // 叶文件禁触符号面：零 Renderer/Vulkan/ImGui/Jolt 符号；零文件 IO/解码符号；
    // 绕钩子直写句柄集路径零出现（WriteGpuHandles 调用点唯一）；AssetReloaded 零发布点。
    const std::string leafHpp = ReadTextFile(fs::path(root) / "include" / "asset" / "gpu_assembly.hpp");
    const std::string leafCpp = ReadTextFile(fs::path(root) / "src" / "asset" / "gpu_assembly.cpp");
    REQUIRE_FALSE(leafHpp.empty());
    REQUIRE_FALSE(leafCpp.empty());
    const std::string leaf = leafHpp + leafCpp;
    CHECK(CountVulkanSymbols(leaf) == 0);
    CHECK(CountOccurrences(leaf, "ImGui") == 0);
    CHECK(CountOccurrences(leaf, "JPH::") == 0);
    CHECK(CountOccurrences(leaf, "Renderer") == 0);
    CHECK(CountOccurrences(leaf, "fopen") == 0);
    CHECK(CountOccurrences(leaf, "ifstream") == 0);
    CHECK(CountOccurrences(leaf, "ofstream") == 0);
    CHECK(CountOccurrences(leaf, "ReadFileBlocking") == 0);
    CHECK(CountOccurrences(leaf, "WriteFileBlocking") == 0);
    CHECK(CountOccurrences(leaf, "ListDirectory") == 0);
    CHECK(CountOccurrences(leaf, "stb_") == 0);
    CHECK(CountOccurrences(leaf, "tinygltf") == 0);
    CHECK(CountOccurrences(leaf, "DecodeK") == 0);
    CHECK(CountOccurrences(leafCpp, "registry_->WriteGpuHandles") == 1); // 唯一调用点（D-G3 排水批内）
    CHECK(CountOccurrences(leafCpp, "RegisterEvent(") == 1);             // 仅 asset.asset_loaded 登记
    CHECK(CountOccurrences(leaf, "asset_reload") == 0);                  // 发布权归 AS-8（零发布点）
}

// ---- t06 1ms 批量截断顺延与进度单调（边界① + 集成① AS-3 批量/顺延语义）----------
TEST_CASE("asset_ga.t06 1ms 批量截断顺延与进度单调（AS-3 批量语义）", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId cpuType = RegType(HookKind::None, 0.0f, "t06cpu");

    const u64 total = 200ull * STRESS_SCALE;
    for (u64 i = 0; i < total; ++i) {
        asset::RecordRef rec = MakeRecord();
        Fx().pollQueue.push_back(MakeMessage(rec, cpuType, 64, i)); // blob 首 8B = 序号 i
    }

    // 逐帧消费：单帧 ≤ 批上限（kGpuAssemblyMaxCommitBatch）；进度单调不回退
    const Deadline dl = Deadline::After(10.0);
    u64 sumConsumed = 0;
    u32 frames = 0;
    while (Fx().pollCursor < static_cast<u64>(Fx().pollQueue.size())) {
        REQUIRE_FALSE(dl.Hit()); // 轮询循环强制截止时间（陷阱 #12）
        guard.arena.Reset();     // MEM-R02 帧界（批暂存帧内有效）
        const asset::AssemblyConsumeReport rep = Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
        REQUIRE(rep.consumed <= asset::kGpuAssemblyMaxCommitBatch);
        REQUIRE(rep.assemblyMs >= 0.0);
        sumConsumed += rep.consumed;
        ++frames;
    }
    REQUIRE(sumConsumed == total);
    REQUIRE(frames == (total + asset::kGpuAssemblyMaxCommitBatch - 1) / asset::kGpuAssemblyMaxCommitBatch);

    // 进度单调 = 消费次序严格 FIFO（每条恰一次，序号递增 1）
    REQUIRE(EventCount() == static_cast<u32>(total));
    for (u32 i = 0; i < static_cast<u32>(total); ++i) {
        const ReceivedEvent& ev = Fx().events[i];
        REQUIRE(ev.rec.IsValid());
        REQUIRE(ev.state == asset::LoadState::Ready);
        const std::span<const u8> blob = Fx().registry.ViewCpuBlob(ev.rec);
        REQUIRE(blob.size() == 64);
        u64 seq = 0;
        std::memcpy(&seq, blob.data(), sizeof(u64));
        REQUIRE(seq == i);
    }

    // 顺延语义：FrameArena 缺失 → 本帧装配顺延（Warn 不静默），队列进度零回退
    const u64 cursorBefore = Fx().pollCursor;
    const u32 eventsBefore = EventCount();
    asset::GpuAssemblyFrameCtx nullCtx{};
    nullCtx.frame = nullptr;
    const asset::AssemblyConsumeReport rep = Fx().ga.ProcessAssemblyBudget(nullCtx);
    REQUIRE(rep.consumed == 0);
    REQUIRE(Fx().pollCursor == cursorBefore);
    REQUIRE(EventCount() == eventsBefore);
}

// ---- t07 上传单块 16MB 对齐边界（边界② GPU-R05 分块）----------------------------
TEST_CASE("asset_ga.t07 上传单块 16MB 对齐边界（GPU-R05 分块）", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t07gpu");
    const u64 kChunk = rahi::kUploadMaxChunkBytes; // 16MB

    // ① 恰好 16MB → 单块（对齐边界不分裂）
    {
        asset::RecordRef rec = MakeRecord();
        Fx().pollQueue.push_back(MakeMessage(rec, gpuType, kChunk, 7));
        (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
        REQUIRE(gRahi.chunks.size() == 1);
        REQUIRE(gRahi.chunks[0].bytes == kChunk);
        FireChunk(0, core::kErrorOk);
        REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Ready);
    }
    // ② 16MB+1 → 双块 {16MB, 1}；每块 ≤16MB 且分块和 == 载荷
    {
        asset::RecordRef rec = MakeRecord();
        Fx().pollQueue.push_back(MakeMessage(rec, gpuType, kChunk + 1, 8));
        (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
        REQUIRE(gRahi.chunks.size() == 3); // ① 的 1 块 + ② 的 2 块
        const u64 b0 = gRahi.chunks[1].bytes;
        const u64 b1 = gRahi.chunks[2].bytes;
        CHECK(b0 == kChunk);
        CHECK(b1 == 1);
        CHECK(b0 <= rahi::kUploadMaxChunkBytes);
        CHECK(b1 <= rahi::kUploadMaxChunkBytes);
        CHECK(b0 + b1 == kChunk + 1);
        // 分块完成语义：先到块不触发完成（pendingChunks 武装先行，登记-4），末块触发
        FireChunk(1, core::kErrorOk);
        REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Loading);
        REQUIRE(EventCount() == 1); // 仅 ① 的发布
        FireChunk(2, core::kErrorOk);
        REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Ready);
    }
    (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx()); // 排水
    REQUIRE(EventCount() == 2);
}

// ---- t08 重试去重位恰 1 次与 AS-4 驱逐联动（边界③ + 集成②）----------------------
TEST_CASE("asset_ga.t08 重试去重位恰 1 次与 AS-4 驱逐联动", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t08gpu");
    gRahi.mode = RahiStub::Mode::FixedErr;
    gRahi.fixedErr = rahi::kErrorRhiOutOfDeviceMemory;

    // ① Record A 失败：PublishFailure{UploadFailed} → Failed → 驱逐一轮（恰 1）→ 重试 1 次
    asset::RecordRef recA = MakeRecord();
    asset::GpuAssemblyMessage ma = MakeMessage(recA, gpuType, 128, 1);
    REQUIRE(Fx().ga.AssemblyCommitOne(ma) == asset::kErrorAssetUploadFailed); // 排队失败视同上传失败
    REQUIRE(Fx().registry.ReadLoadState(recA) == asset::LoadState::Failed);
    const asset::FailureInfo fa = Fx().registry.ReadFailure(recA);
    REQUIRE(fa.code == asset::kErrorAssetUploadFailed);
    REQUIRE(fa.message.View().find("UploadFailed") != std::string_view::npos); // 原因链不静默（API-R04）
    REQUIRE(Fx().retryCount.load() == 1); // AS-3 再提交恰 1 次（去重位首置位）
    REQUIRE(Fx().kickCount.load() == 1);  // AS-4 KickRetryEvictionRound 一轮恰 1 次

    // ② Record B 失败：去重位逐 Record 独立（复合键 index+generation）
    asset::RecordRef recB = MakeRecord();
    asset::GpuAssemblyMessage mb = MakeMessage(recB, gpuType, 128, 2);
    REQUIRE(Fx().ga.AssemblyCommitOne(mb) == asset::kErrorAssetUploadFailed);
    REQUIRE(Fx().retryCount.load() == 2);
    REQUIRE(Fx().kickCount.load() == 2);

    // ③ 重试链成功终态：Failed→Loading 重入（AssemblyCommitOne 内建）→ 成功 → Ready+发布
    gRahi.mode = RahiStub::Mode::Ok;
    asset::GpuAssemblyMessage ma2 = MakeMessage(recA, gpuType, 128, 3);
    REQUIRE(Fx().ga.AssemblyCommitOne(ma2) == core::kErrorOk);
    REQUIRE(gRahi.chunks.size() == 1); // ①② 拒绝入队零捕获（stub 仅成功入队才捕获，FixedErr 先于 push_back 返回）+ ③ 1 块【主会话直修 2026-12-02：断言算术错（==3 与同行注释/stub 语义矛盾，D-GA-7 解锁后首达此行暴露）】
    FireAllChunks(core::kErrorOk);
    (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(Fx().registry.ReadLoadState(recA) == asset::LoadState::Ready);
    REQUIRE(EventCount() == 1);
    REQUIRE(Fx().retryCount.load() == 2); // 成功终态不触发再提交
    REQUIRE(Fx().kickCount.load() == 2);
}

// ---- t08b 同一 Record 再失败：不重发布，仅保持 Failed（D-GA-2 裁定口径，全档）----
// 裁定（2026-12-02）：详设 §4 失败行逐字「再失败保持 Failed{UploadFailed}」——再败
// 路径零 PublishFailure / 零 Kick / 零重试武装（impl 以重试去重位判别）。黑盒承载：
// DEBUG 档 registry PublishFailure 不可变契约不被二次触发（不 abort 即证明零二次写入）
// + 原因链保持首发布；Kick/重试武装经 G-S2/G-S3 替身计数间接锚定。
// 注：D-GA-2 返修落地前，旧实现（二次 PublishFailure）在本用例 DEBUG 档预期红（abort）。
TEST_CASE("asset_ga.t08b 同一 Record 再失败保持 Failed（零重发布零 Kick 零重试武装）",
          "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t08bgpu");
    gRahi.mode = RahiStub::Mode::FixedErr;
    gRahi.fixedErr = rahi::kErrorRhiOutOfDeviceMemory;

    // 首次失败链（不变）：PublishFailure{UploadFailed} → Failed → Kick 恰 1 → 重试武装恰 1
    asset::RecordRef rec = MakeRecord();
    asset::GpuAssemblyMessage m = MakeMessage(rec, gpuType, 128, 1);
    REQUIRE(Fx().ga.AssemblyCommitOne(m) == asset::kErrorAssetUploadFailed);
    REQUIRE(Fx().retryCount.load() == 1);
    REQUIRE(Fx().kickCount.load() == 1);
    const asset::FailureInfo first = Fx().registry.ReadFailure(rec);
    REQUIRE(first.code == asset::kErrorAssetUploadFailed);
    REQUIRE(first.message.View().find("UploadFailed") != std::string_view::npos);

    // AS-3 再提交通道重入（Failed→Loading）→ 再失败 ×2：保持 Failed{UploadFailed}，
    // 零重发布 / 零 Kick / 零重试武装（重试去重位判别，防循环 §5）
    asset::GpuAssemblyMessage m2 = MakeMessage(rec, gpuType, 128, 2);
    REQUIRE(Fx().ga.AssemblyCommitOne(m2) == asset::kErrorAssetUploadFailed);
    asset::GpuAssemblyMessage m3 = MakeMessage(rec, gpuType, 128, 3);
    REQUIRE(Fx().ga.AssemblyCommitOne(m3) == asset::kErrorAssetUploadFailed);

    REQUIRE(Fx().retryCount.load() == 1); // 再败不再武装（恰 1 次，防循环）
    REQUIRE(Fx().kickCount.load() == 1);  // 再败不再 Kick（驱逐轮仅首败触发）
    REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Failed); // 恒持
    const asset::FailureInfo again = Fx().registry.ReadFailure(rec);
    REQUIRE(again.code == first.code);
    CHECK(again.message.View() == first.message.View()); // 原因链保持首发布（DEBUG 档零二次写入=未 abort）

    // 直调 OnUploadFailed 再败（RAHI 回调线程路径）同口径：零重发布/零 Kick/状态恒持
    Fx().ga.OnUploadFailed(rec, rahi::kErrorRhiOutOfDeviceMemory);
    REQUIRE(Fx().retryCount.load() == 1);
    REQUIRE(Fx().kickCount.load() == 1);
    REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Failed);
    CHECK(Fx().registry.ReadFailure(rec).message.View() == first.message.View());
}

// ---- t09 上传完成晚于关停（边界④ CAS 丢弃）--------------------------------------
TEST_CASE("asset_ga.t09 上传完成晚于关停（CAS 丢弃）", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t09gpu");

    asset::RecordRef rec = MakeRecord();
    Fx().pollQueue.push_back(MakeMessage(rec, gpuType, 128, 9));
    (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(gRahi.chunks.size() == 1);
    const u64 chunkIdx = 0;

    // 关停（管线关停编排放 Record 标 Cancelled/Failed 归 AS-3/AS-11，本叶清账不触 Destroy）
    Fx().ga.Shutdown();
    REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Loading); // Record 状态不动

    // 晚到完成回调（trampoline in_use=false → 静默丢弃，§5 关停行不崩溃）
    FireChunk(chunkIdx, core::kErrorOk);
    REQUIRE(EventCount() == 0);
    REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Loading);
    REQUIRE(Fx().registry.ViewGpuHandles(rec).size() == 0);

    // 直调 OnUploadComplete（FindInFlight 无登记 → 静默）
    Fx().ga.OnUploadComplete(rec);
    REQUIRE(EventCount() == 0);
    REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Loading);

    // 关停后 fixture 仍可用（Shutdown 复位槽位池）
    const asset::ResourceTypeId cpuType = RegType(HookKind::None, 0.0f, "t09cpu");
    REQUIRE(CommitCpuDirect(cpuType, 64) == core::kErrorOk);
    REQUIRE(EventCount() == 1);
}

// ---- t10 RAHI OOM 注入失败链（异常①）--------------------------------------------
TEST_CASE("asset_ga.t10 RAHI OOM 注入：UploadFailed 加驱逐一轮加重试 1 次", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t10gpu");
    gRahi.mode = RahiStub::Mode::FixedErr;
    gRahi.fixedErr = rahi::kErrorRhiOutOfDeviceMemory; // RAHI OOM 注入（0x0003'0002）

    asset::RecordRef rec = MakeRecord();
    asset::GpuAssemblyMessage m = MakeMessage(rec, gpuType, 256, 10);
    const core::ErrorCode err = Fx().ga.AssemblyCommitOne(m);
    REQUIRE(err == asset::kErrorAssetUploadFailed); // 0x0005'0006（D-G2/详设 §2）
    REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Failed);
    const asset::FailureInfo info = Fx().registry.ReadFailure(rec);
    REQUIRE(info.code == asset::kErrorAssetUploadFailed);
    REQUIRE(info.message.View().find("UploadFailed") != std::string_view::npos);
    REQUIRE(info.message.View().find("00030002") != std::string_view::npos); // rahi 原始码入链
    REQUIRE(Fx().kickCount.load() == 1);  // 驱逐一轮恰 1 次（AS-4 联动）
    REQUIRE(Fx().retryCount.load() == 1); // 重试恰 1 次
    REQUIRE(EventCount() == 0);           // 失败无 AssetLoaded
    REQUIRE(gRahi.chunks.empty());        // 入队拒绝零捕获
}

// ---- t11 gpuAssembler 钩子失败原因链（异常②）------------------------------------
TEST_CASE("asset_ga.t11 钩子失败原因链可查与在途登记耗尽", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;

    // ① 钩子 errorCtx 失败：PublishFailure{DecodeFailed} + 原始上下文逐字可查
    {
        const asset::ResourceTypeId t = RegType(HookKind::Fail, 0.0f, "t11fail");
        asset::RecordRef rec = MakeRecord();
        asset::GpuAssemblyMessage m = MakeMessage(rec, t, 128, 11);
        REQUIRE(Fx().ga.AssemblyCommitOne(m) == asset::kErrorAssetDecodeFailed);
        REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Failed);
        const asset::FailureInfo info = Fx().registry.ReadFailure(rec);
        REQUIRE(info.code == asset::kErrorAssetDecodeFailed); // D-G2 终态锚定
        REQUIRE(info.message.View() == "gpuAssembler 钩子注入失败：材质流损坏");
        REQUIRE(gRahi.chunks.empty());
    }
    // ② 零句柄产出 = 钩子契约违例（实现失败行承接，不静默）
    {
        const asset::ResourceTypeId t = RegType(HookKind::ZeroHandles, 0.0f, "t11zero");
        asset::RecordRef rec = MakeRecord();
        asset::GpuAssemblyMessage m = MakeMessage(rec, t, 128, 12);
        REQUIRE(Fx().ga.AssemblyCommitOne(m) == asset::kErrorAssetDecodeFailed);
        const asset::FailureInfo info = Fx().registry.ReadFailure(rec);
        REQUIRE(info.message.View().find("零句柄产出") != std::string_view::npos);
    }
    // ③ GA-1 歧义组合（非 0.0 份额 + 空 assembler）= 类型装配配置缺陷 → 失败行
    {
        const asset::ResourceTypeId t = RegType(HookKind::None, 0.001f, "t11amb");
        asset::RecordRef rec = MakeRecord();
        asset::GpuAssemblyMessage m = MakeMessage(rec, t, 128, 13);
        REQUIRE_FALSE(Fx().ga.IsCpuOnlyPassthrough(t)); // 直通判定不命中（异常③联动）
        REQUIRE(Fx().ga.AssemblyCommitOne(m) == asset::kErrorAssetDecodeFailed);
        const asset::FailureInfo info = Fx().registry.ReadFailure(rec);
        REQUIRE(info.message.View().find("钩子缺失") != std::string_view::npos);
    }
    // ④ 在途登记表耗尽（max_in_flight=256 满载）→ 失败行 + 槽位释放后恢复
    {
        const asset::ResourceTypeId t = RegType(HookKind::Handles2, 0.0f, "t11exh");
        constexpr u32 kCapacity = asset::kGpuAssemblyDefaultMaxInFlight;
        for (u32 i = 0; i < kCapacity; ++i) {
            asset::RecordRef rec = MakeRecord();
            asset::GpuAssemblyMessage m = MakeMessage(rec, t, 64, 100 + i);
            REQUIRE(Fx().ga.AssemblyCommitOne(m) == core::kErrorOk);
        }
        asset::RecordRef over = MakeRecord();
        asset::GpuAssemblyMessage mo = MakeMessage(over, t, 64, 999);
        REQUIRE(Fx().ga.AssemblyCommitOne(mo) == asset::kErrorAssetDecodeFailed);
        const asset::FailureInfo info = Fx().registry.ReadFailure(over);
        REQUIRE(info.message.View().find("耗尽") != std::string_view::npos);
        REQUIRE(gRahi.chunks.size() == kCapacity);
        FireAllChunks(core::kErrorOk);
        (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
        REQUIRE(EventCount() == kCapacity); // 满载全链发布
        // 槽位复用：完成释放后在途登记恢复可用
        asset::RecordRef rec = MakeRecord();
        asset::GpuAssemblyMessage m = MakeMessage(rec, t, 64, 1000);
        REQUIRE(Fx().ga.AssemblyCommitOne(m) == core::kErrorOk);
    }
}

// ---- t12 直通判定双条件组合（异常③）---------------------------------------------
TEST_CASE("asset_ga.t12 直通判定对非零份额与空 assembler 组合不命中", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId cpuType = RegType(HookKind::None, 0.0f, "t12cpu");       // 0.0 + 空
    const asset::ResourceTypeId ambType = RegType(HookKind::None, 0.001f, "t12amb");     // 非零 + 空
    const asset::ResourceTypeId gpuType0 = RegType(HookKind::Handles2, 0.0f, "t12gpu0"); // 0.0 + 非空
    const asset::ResourceTypeId gpuType5 = RegType(HookKind::Handles2, 0.001f, "t12gpu5"); // 非零 + 非空

    REQUIRE(Fx().ga.IsCpuOnlyPassthrough(cpuType));   // 唯一直通命中组合（T-1）
    REQUIRE_FALSE(Fx().ga.IsCpuOnlyPassthrough(ambType));   // GA-1 歧义组合不命中
    REQUIRE_FALSE(Fx().ga.IsCpuOnlyPassthrough(gpuType0));  // assembler 非空不命中
    REQUIRE_FALSE(Fx().ga.IsCpuOnlyPassthrough(gpuType5));  // 双非命中不成立
    REQUIRE_FALSE(Fx().ga.IsCpuOnlyPassthrough(asset::kResourceTypeInvalid)); // 无效类型
}

// ---- t13 RAHI 回调翻转与 [Game] 驱逐竞争（并发① CAS 保护）------------------------
TEST_CASE("asset_ga.t13 RAHI 回调翻转与 Game 驱逐竞争（CAS 保护）", "[asset][gpu_assembly][stress]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t13gpu");
    const u32 iters = 128u * STRESS_SCALE;
    const Deadline dl = Deadline::After(10.0);
    u32 readyPublished = 0;
    u32 evictDropped = 0;

    for (u32 iter = 0; iter < iters; ++iter) {
        if (dl.Hit()) {
            FAIL("并发①轮询循环超截止时间（10s）");
            break;
        }
        asset::RecordRef rec = MakeRecord();
        asset::GpuAssemblyMessage m = MakeMessage(rec, gpuType, 64, iter);
        REQUIRE(Fx().ga.AssemblyCommitOne(m) == core::kErrorOk);
        const u64 chunkIdx = gRahi.chunks.size() - 1;
        const u32 eventsBefore = EventCount();

        // 双路径竞争覆盖（奇偶分治，覆盖确定性不依赖竞争时序）：
        // · 偶数 iter：[Game] 驱逐 CAS 仲裁竞争（CAS 丢弃覆盖源）——launch 后立即
        //   Transition(Loading→Evicting)；驱逐败方（回调先翻转）再有界等待 Ready 可见
        //   （≤50ms，超时置败不阻塞）后驱逐接管（Ready→Evicting 合法驱逐序）。
        // · 奇数 iter：完全不碰 record——纯回调翻转路径（Loading→Ready → 发布）。
        std::thread cb([chunkIdx]() noexcept { FireChunkUnchecked(chunkIdx, core::kErrorOk); });
        if (iter % 2 == 0) {
            const bool evictedWhileLoading =
                Fx().registry.Transition(rec, asset::LoadState::Loading, asset::LoadState::Evicting) == core::kErrorOk;
            if (!evictedWhileLoading) {
                const Deadline rd = Deadline::After(0.05);
                while (Fx().registry.ReadLoadState(rec) != asset::LoadState::Ready && !rd.Hit()) {
                    std::this_thread::yield();
                }
                if (Fx().registry.ReadLoadState(rec) == asset::LoadState::Ready) {
                    (void)Fx().registry.Transition(rec, asset::LoadState::Ready, asset::LoadState::Evicting);
                }
            }
        }
        cb.join();

        const asset::LoadState s = Fx().registry.ReadLoadState(rec);
        REQUIRE((s == asset::LoadState::Ready || s == asset::LoadState::Evicting));
        REQUIRE(s != asset::LoadState::Failed); // Ready 不被 Evicting 覆盖后亦无 Failed 串扰

        guard.arena.Reset(); // 帧界独立：每迭代单帧排水（≤1 发布/帧，载荷环无溢出面）
        (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx()); // 排水
        const u32 published = EventCount() - eventsBefore;
        if (s == asset::LoadState::Ready) {
            REQUIRE(published == 1);
            ++readyPublished;
        } else {
            REQUIRE(published == 0); // CAS 丢弃/驱逐接管 → 待发布项静默丢弃（§5）
            ++evictDropped;
        }
    }
    REQUIRE(readyPublished + evictDropped == iters);
    REQUIRE(readyPublished > 0); // 竞争双路径均有覆盖（防退化单路径）
    REQUIRE(evictDropped > 0);
}

// ---- t14 多消息并发上传在途登记一致性（并发② [TSAN 面]；D-GA-1 契约忠实断言）-----
// 预期红（缺陷登记 D-GA-1 返修前）：OnUploadComplete 转投先于 CAS 翻转 → 并发排水
// 竞争窗口内该项被静默丢弃 → Record 终态 Ready 但 AssetLoaded 永久漏发。
TEST_CASE("asset_ga.t14 多消息并发上传在途登记一致性（Ready 恰发布一次）",
          "[asset][gpu_assembly][stress]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t14gpu");
    constexpr u32 kWorkers = 4;
    constexpr u32 kPerRound = 48;
    const u32 rounds = 8u * STRESS_SCALE;
    const Deadline dl = Deadline::After(15.0);
    u64 committedTotal = 0;

    for (u32 round = 0; round < rounds; ++round) {
        REQUIRE_FALSE(dl.Hit()); // 并发轮询循环强制截止时间
        std::vector<asset::RecordRef> recs;
        recs.reserve(kPerRound);
        const u64 chunkBase = gRahi.chunks.size();
        for (u32 i = 0; i < kPerRound; ++i) {
            asset::RecordRef rec = MakeRecord();
            asset::GpuAssemblyMessage m = MakeMessage(rec, gpuType, 64, round * 1000u + i);
            REQUIRE(Fx().ga.AssemblyCommitOne(m) == core::kErrorOk);
            recs.push_back(rec);
        }
        committedTotal += kPerRound;

        // 4 个 RAHI 回调线程并发完成 × 主线程并发 [Game] 排水（THR-R03 有界竞争面）
        constexpr u32 kPerWorker = kPerRound / kWorkers;
        std::vector<std::thread> workers;
        for (u32 w = 0; w < kWorkers; ++w) {
            const u64 begin = chunkBase + static_cast<u64>(w) * kPerWorker;
            const u64 end = (w + 1 == kWorkers) ? chunkBase + kPerRound : begin + kPerWorker;
            workers.emplace_back([begin, end]() noexcept {
                for (u64 i = begin; i < end; ++i) {
                    FireChunkUnchecked(i, core::kErrorOk);
                }
            });
        }
        while (EventCount() < static_cast<u32>(committedTotal) && !dl.Hit()) {
            guard.arena.Reset();
            (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx()); // 并发排水
        }
        for (std::thread& t : workers) {
            t.join();
        }
        for (u32 k = 0; k < 8 && EventCount() < static_cast<u32>(committedTotal); ++k) {
            guard.arena.Reset();
            (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx()); // 收尾排水
        }

        // 在途登记一致性：全部 Ready + 每 Record 恰发布 1 次（完备性契约）
        REQUIRE(EventCount() == static_cast<u32>(committedTotal));
        std::unordered_set<u32> seen;
        for (std::size_t i = Fx().events.size() - kPerRound; i < Fx().events.size(); ++i) {
            const ReceivedEvent& ev = Fx().events[i];
            REQUIRE(ev.rec.IsValid());
            REQUIRE(ev.state == asset::LoadState::Ready);
            REQUIRE(ev.gpuHandleCount == 2);
            seen.insert(ev.rec.index);
        }
        REQUIRE(seen.size() == kPerRound);
        for (const asset::RecordRef& rec : recs) {
            REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Ready);
        }
    }

    // 在途登记无泄漏：满轮完成后新提交仍可入座（槽位池复用）
    const asset::ResourceTypeId cpuType = RegType(HookKind::None, 0.0f, "t14cpu");
    REQUIRE(CommitCpuDirect(cpuType, 64) == core::kErrorOk);
}

// ---- t15 回调发布转投 [Game] 排水次序与 D-G3 批内序（并发③）----------------------
TEST_CASE("asset_ga.t15 回调发布转投排水次序与 D-G3 批内序", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t15gpu");

    constexpr u32 kRecs = 8;
    std::vector<asset::RecordRef> recs;
    const u64 baseWindowStart = gNextFakeHandle.load(); // 钩子句柄分配窗口起点（偶数，步进 2）
    for (u32 i = 0; i < kRecs; ++i) {
        asset::RecordRef rec = MakeRecord();
        Fx().pollQueue.push_back(MakeMessage(rec, gpuType, 64, i));
        recs.push_back(rec);
    }
    (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(gRahi.chunks.size() == kRecs);
    REQUIRE(EventCount() == 0);

    // 单 RAHI 回调线程顺序完成（转投承载）→ 主线程帧首排水
    const u64 nChunks = gRahi.chunks.size();
    std::thread cb([nChunks]() noexcept {
        for (u64 i = 0; i < nChunks; ++i) {
            FireChunkUnchecked(i, core::kErrorOk);
        }
    });
    cb.join();
    REQUIRE(EventCount() == 0); // 转投队列待 [Game] 帧首

    const asset::AssemblyConsumeReport rep = Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(rep.consumed == 0);
    REQUIRE(EventCount() == kRecs); // 单排水批全量发布
    // D-G3 硬性序：同一排水批内先 WriteGpuHandles 再 AssetLoaded 发布——订阅回调时点
    // 句柄集非空。钩子产出忠实拷贝对账（提交序无关——钩子基址按提交实际顺序分配，
    // 不锚定逐 Record 具体基址；锚定：偶基址配对 / 窗口内 / 两两相异 / 恰 8 对，
    // 配合逐 Record 恰 1 次（登记-2 集合完备）——零串写 = 忠实拷贝黑盒充分条件）。
    std::unordered_set<u32> seen;
    std::unordered_set<u64> basesSeen;
    for (const ReceivedEvent& ev : Fx().events) {
        REQUIRE(ev.rec.IsValid());
        REQUIRE(ev.state == asset::LoadState::Ready);
        REQUIRE(ev.gpuHandleCount == 2);
        const std::span<const u64> handles = Fx().registry.ViewGpuHandles(ev.rec);
        REQUIRE(handles.size() == 2);
        REQUIRE(handles[0] >= baseWindowStart);
        REQUIRE(handles[0] < baseWindowStart + 2ull * kRecs); // 窗口内（恰 kRecs 对）
        REQUIRE(handles[0] % 2 == 0);                          // 钩子偶基址配对分配
        REQUIRE(handles[1] == handles[0] + 1);                 // 配对性（零串写）
        basesSeen.insert(handles[0]);
        seen.insert(ev.rec.index);
    }
    REQUIRE(seen.size() == kRecs);      // 逐 Record 恰 1 次
    REQUIRE(basesSeen.size() == kRecs); // 句柄对两两相异（钩子产出零丢失零重复）
}

// ---- t16 1GB 资产集装配均值 <0.5ms（性能① [stress]）------------------------------
TEST_CASE("asset_ga.t16 1GB 资产集装配均值低于 0.5ms", "[asset][gpu_assembly][stress]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId cpuType = RegType(HookKind::None, 0.0f, "t16cpu");
    const u64 perMsgBytes = 1ull << 20;                       // 1MB
    const u64 msgCount = 64ull * STRESS_SCALE;                // 调试 64MB / 全量 1GB
    for (u64 i = 0; i < msgCount; ++i) {
        asset::RecordRef rec = MakeRecord();
        Fx().pollQueue.push_back(MakeMessage(rec, cpuType, perMsgBytes, i));
    }

    const Deadline dl = Deadline::After(20.0);
    double sumMs = 0.0;
    u32 frames = 0;
    u64 sumConsumed = 0;
    while (Fx().pollCursor < static_cast<u64>(Fx().pollQueue.size())) {
        REQUIRE_FALSE(dl.Hit());
        guard.arena.Reset();
        const asset::AssemblyConsumeReport rep = Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
        REQUIRE(rep.consumed <= asset::kGpuAssemblyMaxCommitBatch);
        sumMs += rep.assemblyMs;
        sumConsumed += rep.consumed;
        ++frames;
    }
    REQUIRE(sumConsumed == msgCount);
    REQUIRE(frames > 0);
    const double meanMs = sumMs / static_cast<double>(frames);
    REQUIRE(meanMs < 0.5); // 详设 §8 性能行：<0.5ms 均值（GA-4 方案 A 计费口径）
}

// ---- t17 上传吞吐 ≥1GB/s 联动基准（性能③ [stress]）-------------------------------
TEST_CASE("asset_ga.t17 上传吞吐不低于 1GB 每秒联动基准", "[asset][gpu_assembly][stress]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t17gpu");
    const u64 perRecBytes = rahi::kUploadMaxChunkBytes; // 16MB（单块）
    const u64 recCount = 4ull * STRESS_SCALE;           // 调试 64MB / 全量 1GB

    std::vector<asset::RecordRef> recs;
    recs.reserve(static_cast<std::size_t>(recCount));
    for (u64 i = 0; i < recCount; ++i) {
        recs.push_back(MakeRecord());
    }

    const SteadyClock::time_point t0 = SteadyClock::now();
    for (u64 i = 0; i < recCount; ++i) {
        asset::GpuAssemblyMessage m = MakeMessage(recs[static_cast<std::size_t>(i)], gpuType,
                                                  perRecBytes, i);
        REQUIRE(Fx().ga.AssemblyCommitOne(m) == core::kErrorOk);
    }
    const double seconds =
        std::chrono::duration<double>(SteadyClock::now() - t0).count();
    const double gbps =
        static_cast<double>(recCount * perRecBytes) / (seconds * 1024.0 * 1024.0 * 1024.0);
    REQUIRE(seconds > 0.0);
    REQUIRE(gbps >= 1.0); // 详设 §8 性能行：上传吞吐 ≥1GB/s（入队即拷贝联动面）

    FireAllChunks(core::kErrorOk);
    (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(EventCount() == static_cast<u32>(recCount));
}

// ---- t18 稳态每帧零堆分配探针（性能② + 合规·每帧路径堆分配探针，MEM-R05）---------
TEST_CASE("asset_ga.t18 稳态每帧零堆分配探针", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId cpuType = RegType(HookKind::None, 0.0f, "t18cpu");
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t18gpu");

    // 预热：直通 + 上传全链各一轮（槽位池/载荷环/HashMap 增长期分配计入预热）
    REQUIRE(CommitCpuDirect(cpuType, 64) == core::kErrorOk);
    asset::RecordRef rec = MakeRecord();
    Fx().pollQueue.push_back(MakeMessage(rec, gpuType, 128, 1));
    (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    FireAllChunks(core::kErrorOk);
    (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(EventCount() == 2);

    // 稳态探针：空 poll + 空待发布 ×128 帧——Asset/PerFrame 双 Tag liveCount delta==0
    const core::MemStats assetBefore = core::MemQueryStats(core::MemTag::Asset);
    const core::MemStats frameBefore = core::MemQueryStats(core::MemTag::PerFrame);
    for (u32 i = 0; i < 128; ++i) {
        guard.arena.Reset(); // MEM-R02 帧界复位（帧内 bump 不计堆分配）
        const asset::AssemblyConsumeReport rep = Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
        REQUIRE(rep.consumed == 0);
    }
    const core::MemStats assetAfter = core::MemQueryStats(core::MemTag::Asset);
    const core::MemStats frameAfter = core::MemQueryStats(core::MemTag::PerFrame);
    REQUIRE(assetAfter.liveCount == assetBefore.liveCount);
    REQUIRE(frameAfter.liveCount == frameBefore.liveCount);
    // 注：装配活动期（排水 WriteGpuHandles Vector 增长等）为增长期分配（MEM-R05
    // 稳态口径豁免），不纳入本探针——增长期计入 AssetStats 归 AS-11 数据面。
}

// ---- t19 载荷环 1024 槽覆盖与回绕（裁定注记①）------------------------------------
TEST_CASE("asset_ga.t19 载荷环 1024 槽覆盖与回绕", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId cpuType = RegType(HookKind::None, 0.0f, "t19cpu");

    // 单帧窗口内直发 kGpuAssemblyPayloadRingSlots + 2 次（越过环界 → 覆盖检测分支
    // Log Error 不静默（SKIP-1 日志面）+ 环槽取模回绕 + 继续发布不崩溃）
    constexpr u32 kOverflow = asset::kGpuAssemblyPayloadRingSlots + 2;
    std::vector<asset::ErasedLoadHandle> tickets;
    tickets.reserve(kOverflow);
    for (u32 i = 0; i < kOverflow; ++i) {
        asset::RecordRef rec = MakeRecord();
        asset::GpuAssemblyMessage m = MakeMessage(rec, cpuType, 32, i);
        REQUIRE(Fx().ga.CommitCpuOnly(m) == core::kErrorOk);
        REQUIRE(EventCount() == i + 1); // 覆盖路径不中断发布
        tickets.push_back(Fx().events.back().ticket);
    }
    REQUIRE(EventCount() == kOverflow);
    // 逐事件票据有效且两两相异（1026 Record 一一对应，取模回绕不破坏账本）
    std::unordered_set<u64> distinct;
    for (u32 i = 0; i < kOverflow; ++i) {
        const asset::ErasedLoadHandle& t = tickets[i];
        REQUIRE(t.IsValid());
        distinct.insert((static_cast<u64>(t.index) << 32) | t.generation);
        REQUIRE(Fx().registry.ValidateErasedHandle(t).IsValid());
    }
    REQUIRE(distinct.size() == kOverflow);

    // 帧界复位：下一 ProcessAssemblyBudget 复位 frame_publish_count_ → 发布面恢复满环容量
    (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(CommitCpuDirect(cpuType, 32) == core::kErrorOk);
    REQUIRE(EventCount() == kOverflow + 1);
}

// ---- t20 关停清账：待发布队列丢弃（边界④ 承接）-----------------------------------
TEST_CASE("asset_ga.t20 关停清账：未发布完成项丢弃", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t20gpu");

    asset::RecordRef rec = MakeRecord();
    Fx().pollQueue.push_back(MakeMessage(rec, gpuType, 128, 20));
    (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    FireChunk(0, core::kErrorOk);
    REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Ready); // CAS 已翻转
    REQUIRE(EventCount() == 0); // 转投队列未排水

    // 关停：待发布完成项丢弃（Record 已由管线关停标 Cancelled/Failed 归 AS-3/AS-11）
    Fx().ga.Shutdown();
    (void)Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
    REQUIRE(EventCount() == 0);                       // 未发布完成项不补偿发布（§4 销毁行）
    REQUIRE(Fx().registry.ReadLoadState(rec) == asset::LoadState::Ready); // Record 状态不动
    // 注：Shutdown 清重试去重位行为面归 SKIP-4（随 D-GA-2 返修落地后补测）。
}

// ---- t21 非法提交与无效票据丢弃面（§5 非法提交行）---------------------------------
TEST_CASE("asset_ga.t21 非法提交与无效票据丢弃面", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    const asset::ResourceTypeId cpuType = RegType(HookKind::None, 0.0f, "t21cpu");
    const asset::ResourceTypeId gpuType = RegType(HookKind::Handles2, 0.0f, "t21gpu");

    // Null 票据（两条提交路径）
    {
        asset::GpuAssemblyMessage m{};
        REQUIRE(m.record.IsValid() == false);
        REQUIRE(Fx().ga.AssemblyCommitOne(m) == asset::kErrorAssetStateConflict);
        asset::GpuAssemblyMessage m2{};
        m2.type = cpuType;
        REQUIRE(Fx().ga.CommitCpuOnly(m2) == asset::kErrorAssetStateConflict);
    }
    // Unloaded Record（未进入装载态）
    {
        asset::RecordRef rec = MakeRecordRaw();
        asset::GpuAssemblyMessage m = MakeMessage(rec, cpuType, 64, 1);
        REQUIRE(Fx().ga.AssemblyCommitOne(m) == asset::kErrorAssetStateConflict);
    }
    // Ready Record（重复提交）
    {
        asset::RecordRef rec = MakeRecord();
        asset::GpuAssemblyMessage m = MakeMessage(rec, cpuType, 64, 2);
        REQUIRE(Fx().ga.AssemblyCommitOne(m) == core::kErrorOk);
        REQUIRE(EventCount() == 1);
        asset::GpuAssemblyMessage dup = MakeMessage(rec, cpuType, 64, 3);
        REQUIRE(Fx().ga.AssemblyCommitOne(dup) == asset::kErrorAssetStateConflict);
    }
    // Evicting Record（驱逐竞争态重复提交）
    {
        asset::RecordRef rec = MakeRecord();
        REQUIRE(Fx().registry.Transition(rec, asset::LoadState::Loading, asset::LoadState::Evicting) ==
                core::kErrorOk);
        asset::GpuAssemblyMessage m = MakeMessage(rec, gpuType, 64, 4);
        REQUIRE(Fx().ga.AssemblyCommitOne(m) == asset::kErrorAssetStateConflict);
    }
    REQUIRE(EventCount() == 1); // 全部丢弃路径零发布
}

// ---- t22 预算计时面（PERF-R04 GA-4 方案 A 计费：空帧 <1ms / 慢 poll 计入 >1ms）----
TEST_CASE("asset_ga.t22 预算计时面：空帧低于 1ms 与慢 poll 超预算计入", "[asset][gpu_assembly]") {
    CaseGuard guard;
    (void)guard;
    // 空帧：<1ms（PERF-R04 预算内）
    {
        const asset::AssemblyConsumeReport rep = Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
        REQUIRE(rep.consumed == 0);
        REQUIRE(rep.assemblyMs >= 0.0);
        REQUIRE(rep.assemblyMs < 1.0);
    }
    // 慢 poll 注入：计费含 poll 全程（GA-4 方案 A：含装配执行全程）→ >1ms（连续超限
    // 告警日志面归 SKIP-2，计费面本用例锚定）
    Fx().pollDelayMs = 3;
    for (u32 i = 0; i < 2; ++i) {
        guard.arena.Reset();
        const asset::AssemblyConsumeReport rep = Fx().ga.ProcessAssemblyBudget(guard.FrameCtx());
        REQUIRE(rep.consumed == 0);
        REQUIRE(rep.assemblyMs > 1.0);
    }
    Fx().pollDelayMs = 0;
}

// =============================================================================
// DEBUG 断言陷阱段（独立编译档：-DGPU_ASSEMBLY_TEST_ASSERT_TRAP；期望 SIGABRT
// 退出码 134 / 信号 -6 = 通过；默认档不参与编译）。
// trap 用例 2 条（trap01/trap02，run_trap_tests.py EXPECT_GUARDS gpu_assembly=2）；
// 原 trap03（同一 Record 二次 OnUploadFailed → PublishFailure 二次写入 KASSERT 佐证）
// 已随 D-GA-2 裁定作废删除——裁定后该路径零 PublishFailure，行为面由全档 t08b 承接。
// =============================================================================
#if defined(GPU_ASSEMBLY_TEST_ASSERT_TRAP)

TEST_CASE("trap: Init Registry 缺失 → KASSERT（AS-2 写面必需，装配缺陷不静默）",
          "[asset][gpu_assembly][trap]") {
    asset::GpuAssembly ga;
    asset::GpuAssemblyConfig cfg{};
    cfg.registry = nullptr; // → KASSERT(config.registry != nullptr)
    (void)ga.Init(cfg);
}

TEST_CASE("trap: Init max_in_flight=0 → KASSERT（在途登记容量非法）",
          "[asset][gpu_assembly][trap]") {
    REQUIRE(EnsureHeapReady());
    asset::Registry reg{256, nullptr};
    asset::GpuAssembly ga;
    asset::GpuAssemblyConfig cfg{};
    cfg.registry = &reg;
    cfg.device = reinterpret_cast<rahi::RhiDevice*>(gDummyDevice);
    cfg.max_in_flight = 0; // → KASSERT(config.max_in_flight > 0)
    (void)ga.Init(cfg);
}

#endif // GPU_ASSEMBLY_TEST_ASSERT_TRAP
