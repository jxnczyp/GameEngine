// =============================================================================
// Profiler/PF-E 实现：采样线程与模块生命周期（sampling_thread_lifecycle）
// 唯一真值：docs/profiler/sampling_thread_lifecycle_detailed_design.md（v1.1 冻结）
// 线程唯一落位：本文件为全模块唯一 std::thread 创建符号面（THR-R06 allowed_dirs
//               src/profiler/ 单条目 ProfilerSamplerThread——PF-ARB-2 方案 B，
//               创建权 = 宪法 v1.5 Core 线程创建权白名单成员）。
// 内存纪律：运行期零堆分配（MEM-R05；仅 Init 期预分配编排，记账 Tag=Profiler
//           ——PF-ARB-1 方案 A）；零直接 new/delete（MEM-R01）；本叶状态面全部
//           固定容量静态存储（预算值拷贝/导出路径缓冲）。
// 核账执行点：Shutdown 段 CollectResidueStats/AggResidueStats 对账 + PreallocLedger
//           对账，非零残留 = Error 日志（§4.4）。
// =============================================================================

#include "profiler/sampling_thread_lifecycle.hpp"

#include "core/containers.hpp"  // kErrorCoreOutOfMemory（Core 通用段 0x0001_0001）
#include "core/binser.hpp"      // kErrorCoreInvalidParam 0x0001_0002 官方宿主（主会话直修）
#include "core/platform.hpp"    // CpuTick（steady 纳秒计——有界 join/导出截止时钟）
#include "profiler/aggregation_snapshot.hpp"  // AggPrealloc/AggResidueStats/SwapPointExecute
#include "profiler/collection.hpp"            // CollectPrealloc/CollectResidueStats/ThreadSelfRegister
#include "profiler/export_chain.hpp"          // ExportAssemble/ExportSubmitToChannel/ExportFinalize/
                                              // ExportExecuteForShutdown（PF-F 契约头，实现可后到——v1.7 口径）

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <thread>

namespace engine::profiler {

namespace {

// ---- 会话/线程状态（详设 §3 数据模型；全部静态存储，零运行期堆分配）------------

std::atomic<bool> g_initialized{false};        // Init/Shutdown 会话界
std::atomic<bool> g_enabled{false};            // SessionState.enabled（门控镜像，IsEnabled 读面）
std::atomic<bool> g_alive{false};              // AliveFlag（采样线程存活标志，异常检出供数）
std::atomic<bool> g_unusable{false};           // 异常退出后模块不可用态（Err 上报，App 裁量重启装配）
std::atomic<bool> g_shutdownRequested{false};  // 关停请求（§4.4 停产帧/拒收外部导出）
std::atomic<bool> g_finalExport{false};        // autoExportOnShutdown 联动标志
std::atomic<bool> g_exitAcked{false};          // 采样线程退出回执（有界 join 不阻塞检出供数）
std::atomic<bool> g_exportRequested{false};    // ExportInFlight 联动（单飞行覆盖面见 PF-F）
std::atomic<core::u64> g_notifySeq{0};         // 帧界通知序号（PFE-T2=A 原子标志轮询）
std::atomic<core::u32> g_notifyFrameIndex{0};  // 最近通知帧号（release/acquire 经序号原子可见）
std::atomic<core::u64> g_sessionGen{0};        // 会话代际（返修 #2：Init 递增；陈旧线程
                                               // 退出/循环判定据此自省，不污染新会话状态面）
std::thread g_sampler;                         // 全模块唯一 std::thread（[Profiler] 采样线程）

core::u32 g_lastFrameIndex = 0;  // SessionState.lastFrameIndex（[Game] 单线程写）

// ---- 预分配台账（PreallocLedger——Tag=Profiler 核账供数，详设 §3 内存记账）------
// 分项份额随 ProfilerConfig 线性；本叶 = 编排点，内存面所有权归 PF-B/PF-C，
// 台账仅登记分项配置供关停核账与对账（总量默认 ≤4MB）。
struct PreallocLedger {
    core::u32 frameRecordCapacity = 0;  // PF-B 收集面：per-thread 缓冲池
    core::u32 threadSlotCapacity = 0;   // PF-B 收集面：槽表 + 计数器表
    core::u32 zoneTableCapacity = 0;    // PF-C 聚合面：注册表
    core::u32 snapshotPoolSlots = 0;    // PF-C 聚合面：快照槽池
    core::u32 historyFrames = 0;        // PF-C 聚合面：历史环形
    core::u32 budgetSlots = 0;          // PF-C 聚合面：预算表内存面
    core::u32 budgetCount = 0;          // 预算条目值拷贝数
};
PreallocLedger g_ledger{};

// 预分配一次性判定（返修 #1）：CollectPrealloc/AggPrealloc 为 PF-B/PF-C 全进程
// 一次性契约（编排违约 KASSERT），预分配面随进程生命周期驻留——本标志置位后
// Shutdown 不重置，Shutdown 后二次 Init（§5 重启装配口径）跳过预分配调用，
// 其余 Init 序列（预算值拷贝/线程启动/SetEnabled）照常。与「重复 Init 返回
// Err」路径互不串扰（后者判定仅依赖 g_initialized）。
bool g_preallocDone = false;

// ---- 预算值拷贝（R2 P2-4：budgets 源 span 不保留，Init 期一次性值拷贝登记）------
constexpr core::u32 kMaxBudgetEntries = 256;
BudgetEntry g_budgetCopy[kMaxBudgetEntries];
core::u32 g_budgetCount = 0;

// ---- 导出路径暂存（§4.3 编排触发面；固定缓冲零堆分配）--------------------------
constexpr std::size_t kMaxExportPathBytes = 512;
char g_exportPath[kMaxExportPathBytes] = {};
core::u32 g_exportPathLen = 0;

// ---- internal 常量（PFE-T3=A 固定上限口径；THR-R08 关停步骤 5 秒截止内取有界值）--
constexpr core::u64 kSamplerJoinTimeoutNs = 4'000'000'000ULL;      // 有界 join 固定上限
constexpr core::u64 kShutdownExportDeadlineNs = 3'000'000'000ULL;  // 最终导出收口截止（< join 上限）
constexpr core::u32 kIdleSpinBurst = 64;  // PFE-T1=A 混合空闲策略：短自旋后 yield 让核

// [Any]（关停/检出路径）有界 join 回收（不依赖 join 阻塞检出——详设 §5）：轮询
// 退出回执至固定截止，命中后 join 立即返回（线程退出证明 = join 成功——详设 v1.1
// §4.4 口径）；超时返回 false（Error 上报，进程级终止兜底 ProcessTerminate(3)
// 归 App §4.5——本叶零进程终止符号）。超时路径 detach 防止 std::thread 析构
// terminate（App 终止在途，资源随进程回收）。
bool BoundedJoin(core::u64 timeoutNs) {
    if (!g_sampler.joinable()) {
        return true;
    }
    const core::u64 deadline = core::CpuTick() + timeoutNs;
    while (core::CpuTick() < deadline) {
        if (g_exitAcked.load(std::memory_order_acquire)) {
            g_sampler.join();
            return true;
        }
        std::this_thread::yield();
    }
    g_sampler.detach();  // 超时兜底（见上注）；join 失败语义由 Error 上报承接
    return false;
}

// [Game] 采样线程异常退出检出处理（§5 同 NW 口径）：Err 上报 + 有界 join 回收，
// 帧统计冻结于最后快照（查询面读 front 持权产物，无需额外动作——引用计数兜底），
// 模块进入不可用态（App 裁量重启装配）；不进程级 panic（§5 同构口径）。
void OnSamplerDeathDetected() {
    if (g_unusable.exchange(true, std::memory_order_acq_rel)) {
        return;  // 单次上报（重复检出静默）
    }
    core::Log(core::LogLevel::Error, "profiler.lifecycle",
              "采样线程异常退出检出（存活标志失活）——帧统计冻结于最后快照，模块进入不可用态");
    if (!BoundedJoin(kSamplerJoinTimeoutNs)) {
        core::Log(core::LogLevel::Error, "profiler.lifecycle",
                  "异常回收 join 有界超时——上报失败态（App 按 §4.5 进程级终止兜底）");
    }
    // 探针复位对称面（返修 #2 补充第 4 点）：异常检出回收完成后置 false——
    // 检出供数生命周期闭合（线程崩溃未及自写 false 的场景由此兜底；下一会话
    // Init 以基线置位重启该状态面）。
    g_alive.store(false, std::memory_order_release);
}

// 采样线程主循环（会话代际参数化；定义于文件尾「采样线程本体」段）。
// 会话代际守卫语义（返修 #2）：Init 装配期以递增代际启动线程；陈旧线程（其会话
// Shutdown join 超时 detach 后，新会话已重启装配）在代际不匹配时直接退出——循环
// 条件与退出路径双位点自省，不触碰新会话的探针基线/退出回执/交换点驱动（重启
// 装配完整性；幂等 no-op 分支不持有线程，与重启分支无交错面——逐行复核结论）。
void SamplerLoop(core::u64 sessionGen);

// [Game]（关停自检）收集结构释放自检 + MemTag Tag=Profiler 核账执行点（§4.4）：
// CollectResidueStats（PF-B）+ AggResidueStats（PF-C）对账，非零残留 = Error 日志
// （同 Core §4.3 分配器自检口径）；泄漏信号上报不阻塞退出（§5）。
void AuditResidueAtShutdown() {
    const ResidueStats collect = CollectResidueStats();  // 主会话直修：同上去 collection:: 限定
    const AggResidueReport agg = AggResidueStats();
    // 残留判定面：未消费缓冲/计数器排空残留/快照槽池引用计数泄漏（登记面
    // slotUsed/droppedTotal/registryUsed/historyUsed 为稳态计数，非泄漏口径）。
    if (collect.bufferResidue != 0 || collect.counterResidue != 0 || agg.snapshotPoolLeak != 0) {
        core::Log(core::LogLevel::Error, "profiler.lifecycle",
                  "关停残留非零（MemTag Tag=Profiler 核账执行点）：bufferResidue={} "
                  "counterResidue={} snapshotPoolLeak={}（slotUsed={} droppedTotal={} "
                  "registryUsed={} historyUsed={} ledger.frameRecordCapacity={} "
                  "ledger.threadSlotCapacity={} ledger.zoneTableCapacity={} "
                  "ledger.snapshotPoolSlots={} ledger.historyFrames={} ledger.budgetSlots={}）",
                  collect.bufferResidue, collect.counterResidue, agg.snapshotPoolLeak,
                  collect.slotUsed, collect.droppedTotal, agg.registryUsed, agg.historyUsed,
                  g_ledger.frameRecordCapacity, g_ledger.threadSlotCapacity,
                  g_ledger.zoneTableCapacity, g_ledger.snapshotPoolSlots,
                  g_ledger.historyFrames, g_ledger.budgetSlots);
    }
}

} // namespace

// ---- 会话控制（[Game] / [Any]——THR-R01 逐 API 标注见头文件契约面）--------------

core::Result<void> Init(const ProfilerConfig& cfg) {
    if (g_initialized.load(std::memory_order_acquire)) {
        return core::MakeErr<void>(core::kErrorCoreInvalidParam,
                                   "Profiler::Init 重复调用（会话已初始化）");
    }
    // 预分配编排（Init 期一次性完成，稳态零分配前提——MEM-R05；记账 Tag=Profiler
    // ——PF-ARB-1 方案 A 执行点）。OOM → Core 通用段错误码透传（Core 0x0001_0001）。
    // 一次性契约承接（返修 #1）：PF-B CollectPrealloc 为全进程一次性契约（重复
    // 调用编排违约 KASSERT——collection.cpp:89 实测），已预分配（含 Shutdown 后
    // 重启装配路径）则跳过，预分配面随进程驻留复用（§5 恢复口径）。
    const bool firstPrealloc = !g_preallocDone;
    if (firstPrealloc) {
        if (core::Result<void> r =
                CollectPrealloc(cfg.frameRecordCapacity, cfg.threadSlotCapacity);
            r.IsErr()) {
            return r;  // 已分配面按序回收由各上游叶自检兜底（PF-B/PF-C 预分配失败路径）
        }
        g_preallocDone = true;  // 置位即时生效：AggPrealloc 失败后的重启重试不再撞一次性契约
    }
    // AggPrealloc 形参映射（snapshotPoolSlots 来源详设未定参——internal 选择：与
    // threadSlotCapacity 同容量承接在飞快照持权面）；budgetSlots = 预算条目数
    // （预算表登记接口归 PF-D，本叶供内存面——PF-C §2 口径）。PF-C 契约面注明
    // 重复调用幂等 no-op（Warn）——无条件调用承接 AggPrealloc 失败后的重试路径
    // 与重启装配路径（首次预分配之外为 no-op，零重复分配）。
    const core::u32 snapshotPoolSlots = cfg.threadSlotCapacity;
    const core::u32 budgetSlots =
        static_cast<core::u32>(std::min<std::size_t>(cfg.budgets.size(), kMaxBudgetEntries));
    if (core::Result<void> r = AggPrealloc(cfg.zoneTableCapacity, snapshotPoolSlots,
                                           cfg.historyFrames, budgetSlots);
        r.IsErr()) {
        return r;
    }
    if (firstPrealloc) {
        // PreallocLedger 登记（Tag=Profiler 核账供数——§3 内存记账分项份额）；
        // 仅随首次预分配登记一次（重启路径预分配面驻留复用，台账对齐实际内存面）。
        g_ledger = PreallocLedger{cfg.frameRecordCapacity, cfg.threadSlotCapacity,
                                  cfg.zoneTableCapacity, snapshotPoolSlots,
                                  cfg.historyFrames,     budgetSlots,
                                  g_budgetCount};
    }
    // 预算值拷贝登记（R2 P2-4：源 span 不保留，Init 返回后调用方栈上临时即可失效）；
    // 预算注入失败（空表）不失败——仅关断预警比对（§4.1 降级口径）。
    g_budgetCount = 0;
    for (const BudgetEntry& entry : cfg.budgets) {
        if (g_budgetCount >= kMaxBudgetEntries) {
            core::Log(core::LogLevel::Warn, "profiler.lifecycle",
                      "预算条目超内部上限 {} 截断（超出部分不登记，关断预警比对降级）",
                      kMaxBudgetEntries);
            break;
        }
        g_budgetCopy[g_budgetCount++] = entry;  // 值拷贝（POD）
    }
    g_ledger.budgetCount = g_budgetCount;  // 台账预算分项回填（随本会话拷贝生效）
    // 装配期注入接缝（返修单 #3 授权补修——PF-E→PF-F 合法边）：BinaryV1 头段会话
    // 容量元数据（export_chain.hpp detail::BindExportSessionInfo 契约面）。幂等
    // 覆盖，每会话 Init 以后置配置生效；采样线程启动前注入（线程期只读——PF-F
    // 契约「采样线程启动后只读」）。
    detail::BindExportSessionInfo(cfg.frameRecordCapacity, cfg.zoneTableCapacity,
                                  cfg.threadSlotCapacity, cfg.historyFrames);
    // 默认进入关断态（enabledOnStart 默认 false——出厂零开销口径）；门控字写侧
    // 执行点（PF-A GateFlip 唯一写面）。
    SetEnabled(cfg.enabledOnStart);
    // 会话/线程态复位（支持 App 裁量重启装配的二次 Init——§5 不可用态恢复口径）。
    g_alive.store(false, std::memory_order_relaxed);
    g_unusable.store(false, std::memory_order_relaxed);
    g_shutdownRequested.store(false, std::memory_order_relaxed);
    g_exitAcked.store(false, std::memory_order_relaxed);
    g_notifySeq.store(0, std::memory_order_relaxed);
    g_notifyFrameIndex.store(0, std::memory_order_relaxed);
    g_exportRequested.store(false, std::memory_order_relaxed);
    g_exportPathLen = 0;
    g_lastFrameIndex = 0;
    g_finalExport.store(cfg.autoExportOnShutdown, std::memory_order_relaxed);
    // [Profiler] 采样线程启动（PF-ARB-2 方案 B；全模块唯一线程创建符号面——
    // THR-R06 allowed_dirs src/profiler/）。线程启动失败 → Result 错误返回
    // （API-R04 零异常逃逸：捕获 std::system_error 映射 Core 通用段）。
    // 探针基线（返修 #2）：线程创建前先置存活基线（release）——std::thread 构造
    // 建立 happens-before，Init 返回后 SamplerThreadHealthProbe 即读得 true（消除
    // 「Init 返回 → 线程入口」窗口内探针假阴性；线程入口幂等重置，退出置 false
    // ——语义注记见头文件）。会话代际先递增后置基线：陈旧线程（detach 后存活）
    // 的退出写回因代际不匹配被跳过，不会在本基线之后回写假阴性。
    const core::u64 sessionGen = g_sessionGen.fetch_add(1, std::memory_order_acq_rel) + 1;
    g_alive.store(true, std::memory_order_release);
    bool started = false;
#if defined(__EXCEPTIONS) || defined(__cpp_exceptions)
    try {
        g_sampler = std::thread{[sessionGen] { SamplerLoop(sessionGen); }};  // 按值捕获（陷阱⑧）
        started = true;
    } catch (...) {
        started = false;
    }
#else
    // NOEX 态（-fno-exceptions，M6-ARB-20261201 方案 A）：std::thread 构造失败由
    // 库级 std::terminate 兜底（无法捕获）——§4.4 OOM 失败表（Init 失败返回）仅在
    // 异常构建成立，NOEX 态以进程终止为资源耗尽终态（引擎口径，偏差注记登记）。
    g_sampler = std::thread{[sessionGen] { SamplerLoop(sessionGen); }};
    started = true;
#endif
    if (!started) {
        g_alive.store(false, std::memory_order_release);  // 基线回收（启动失败 → 探针 false）
        // 线程启动失败：已分配面按序回收口径——PF-B/PF-C 无回收 API（仅预分配 +
        // 自检面），预分配面保留至进程回收；Error 上报 + 台账核账供数在档。
        core::Log(core::LogLevel::Error, "profiler.lifecycle",
                  "采样线程启动失败——Init 失败返回（预分配面保留，台账：frameRecordCapacity={} "
                  "threadSlotCapacity={} zoneTableCapacity={} historyFrames={}）",
                  g_ledger.frameRecordCapacity, g_ledger.threadSlotCapacity,
                  g_ledger.zoneTableCapacity, g_ledger.historyFrames);
        return core::MakeErr<void>(core::kErrorCoreOutOfMemory, "Profiler 采样线程启动失败");
    }
    g_initialized.store(true, std::memory_order_release);
    return core::MakeOk();  // 预算 <10ms（纯预分配，无 IO 无依赖加载——§4.1）
}

void Shutdown() {
    if (!g_initialized.exchange(false, std::memory_order_acq_rel)) {
        core::Log(core::LogLevel::Warn, "profiler.lifecycle",
                  "Shutdown 于未初始化态调用（幂等 no-op）");
        return;
    }
    // §4.4：停产帧（最后 EndFrameSample 已由 [Game] 完成）→ 拒收外部导出 →
    // [Profiler] 完成最后一次交换点聚合并收口当前导出（PF-F §4）→ 最终导出
    // （autoExportOnShutdown，由采样线程执行 ExportExecuteForShutdown）→
    // [Game] 有界 join 采样线程（线程退出证明——v1.1 §1.2 口径）。
    g_shutdownRequested.store(true, std::memory_order_release);
    if (!BoundedJoin(kSamplerJoinTimeoutNs)) {
        // join/导出收口超时 → 上报关停失败（PF-F 方案 4A），进程级终止兜底
        // ProcessTerminate(3) 归 App §4.5（本叶零进程终止符号——宪法 v1.7 注记）。
        core::Log(core::LogLevel::Error, "profiler.lifecycle",
                  "关停 join 有界超时（{} ns）——上报关停失败，App 按 §4.5 终止进程兜底",
                  kSamplerJoinTimeoutNs);
    }
    // 探针 termination 侧复位（返修 #2 补充第 4 点）：Shutdown 返回前显式置
    // false（release）——调用方 [Game] 对 Shutdown 返回后的探针读（acquire）建立
    // happens-before，不依赖线程自身退出写回的时序（-O2 执行序重排/detach 路径
    // 下线程仍存活均不产生「Shutdown 返回后探针仍 true」）。线程自身退出写回
    // 幂等（false），代际守卫路径不回写 true——单向翻转成立。
    g_alive.store(false, std::memory_order_release);
    // 收集结构释放自检：CollectResidueStats（PF-B）+ AggResidueStats（PF-C）→
    // MemTag Tag=Profiler 核账执行点（PreallocLedger 对账，非零残留 = Error 日志）。
    AuditResidueAtShutdown();
    // 会话态复位（零残留口径；SetEnabled(true) 重启无状态重建同口径——§5）。
    // 注：g_preallocDone 不重置——预分配面随进程生命周期驻留（返修 #1，与
    // PF-B/PF-C 全进程一次性契约对齐）；Shutdown 后二次 Init 跳过预分配。
    g_enabled.store(false, std::memory_order_relaxed);
    g_exportRequested.store(false, std::memory_order_relaxed);
    g_exportPathLen = 0;
    g_budgetCount = 0;
    g_lastFrameIndex = 0;
    g_notifySeq.store(0, std::memory_order_relaxed);
    g_notifyFrameIndex.store(0, std::memory_order_relaxed);
}

void SetEnabled(bool enabled) {
    // 门控字写侧执行点：PF-A GateFlip 原子翻转（release 语义，翻转后宏展开读点
    // 即刻生效——THR-R03 可见性契约）+ 本叶门控镜像同步（IsEnabled 读面）。
    GateFlip(enabled);
    g_enabled.store(enabled, std::memory_order_release);
    // SetEnabled(true) 重启聚合无状态重建：关断期收集零输入，重启即从下一交换点
    // 恢复（§5，无残留口径）——无需任何状态清理动作。
}

bool IsEnabled() {
    return g_enabled.load(std::memory_order_acquire);  // 原子读（[Any]）
}

void BeginFrameSample(core::u32 frameIndex) {
    // 帧界开测（App 于 Core BeginFrame 之后调用）：仅登记 lastFrameIndex
    // （[Game] 单线程写，SessionState.lastFrameIndex）；零门控读、零分配。
    g_lastFrameIndex = frameIndex;
}

void EndFrameSample() {
    // 隐式 PROF_FRAME_MARK（PF-A 宏：门控原子读最前置，关断态 <5ns 整体跳过）。
    PROF_FRAME_MARK();
    // 采样线程异常退出检出（§5：原子存活标志——不依赖 join 阻塞检出；关停期
    // 退出为预期路径，不触发检出）。
    if (g_initialized.load(std::memory_order_acquire) &&
        !g_shutdownRequested.load(std::memory_order_acquire) &&
        !SamplerThreadHealthProbe()) {
        OnSamplerDeathDetected();
    }
    // 帧界通知与移交（[Game] 侧微秒级——PF-ARB-2 方案 B：聚合执行面移入采样线程；
    // 关断态下通知仍执行，采样线程交换点空转由 PF-C §5 联动）。帧号先写、序号
    // release 递增——采样线程 acquire 序号后帧号可见（PFE-T2=A 无锁移交）。
    g_notifyFrameIndex.store(g_lastFrameIndex, std::memory_order_relaxed);
    g_notifySeq.fetch_add(1, std::memory_order_release);
}

bool SamplerThreadHealthProbe() {
    return g_alive.load(std::memory_order_acquire);  // 原子存活标志读（[Any]）
}

// ---- 采样线程本体（[Profiler] 常驻单飞行；全模块唯一线程执行面）----------------

namespace {

// 采样线程主循环本体（会话代际参数化——见文件头前置声明注记）。
void SamplerLoop(core::u64 sessionGen) {
    // [Profiler] 采样线程自身槽注册同面纳入（PF-ARB-2 方案 B——PF-B ThreadSelfRegister
    // [Any] 面）；槽满静默丢弃语义由 PF-B 承接，本叶零补偿动作。
    (void)ThreadSelfRegister();  // 主会话直修：collection 为叶名非命名空间（engine::profiler 平面）；s
    g_alive.store(true, std::memory_order_release);  // 幂等重置（基线由 Init 预置——返修 #2）
    core::u64 consumedSeq = g_notifySeq.load(std::memory_order_acquire);
    core::u32 idleSpins = 0;
    // 常驻主循环（空闲态策略 internal——PFE-T1=A 混合：短自旋后 yield 让核；
    // PFE-T2=A 原子标志轮询零 syscall——帧界通知为每帧路径，唤醒原语 B 留档演进）。
    // 会话代际并入循环判定（返修 #2）：陈旧线程（其会话 join 超时 detach 后新会话
    // 复位了 shutdownRequested）不得继续消费新会话的帧界通知/导出请求——单飞行
    // 唯一性（PF-C 交换点序列单飞行）由此保住。
    while (!g_shutdownRequested.load(std::memory_order_acquire) &&
           g_sessionGen.load(std::memory_order_acquire) == sessionGen) {
        bool didWork = false;
        // 帧界通知消费 → 驱动 PF-C SwapPointExecute（排空→聚合→front 交换→历史
        // 推进，关断态零记录空转——PF-C §5 联动）。BudgetCompareExecute（PF-D）
        // 属层内边集外（§1.4 层内边集无 PF-E→PF-D），其接线归 PF-D 集成工单。
        const core::u64 seq = g_notifySeq.load(std::memory_order_acquire);
        if (seq != consumedSeq) {
            consumedSeq = seq;
            (void)SwapPointExecute(g_notifyFrameIndex.load(std::memory_order_relaxed));
            didWork = true;  // 返回本帧记录数（droppedSamples 对账用——PF-C 承载）
        }
        // 导出组装请求消费（§4.3 编排触发面）：驱动 PF-F 组装段（读 PF-C 持权
        // 快照 → BinaryV1 字节流，零落盘）→ 投递 Core §2.9 统一 IO 投递通道 →
        // 回执消费（ProfileExportFinished 终态事件由 PF-F 经事件总线发布——
        // API-R04；本叶零落盘符号、零事件总线直发——PF-ARB-9 方案②）。
        if (g_exportRequested.exchange(false, std::memory_order_acq_rel)) {
            AssembledPayload payload = ExportAssemble();
            ReceiptHandle receipt = ExportSubmitToChannel(
                payload, std::string_view{g_exportPath, g_exportPathLen});
            ExportFinalize(receipt);
            didWork = true;
        }
        // 空闲态策略（PFE-T1=A）：有工作时清零自旋计数；空闲短自旋后 yield 挂起
        // 让核（延迟与功耗平衡——纯自旋 C 与观测者效应 ≤2% 冲突留档排除）。
        if (!didWork) {
            if (++idleSpins >= kIdleSpinBurst) {
                idleSpins = 0;
                std::this_thread::yield();
            }
        } else {
            idleSpins = 0;
        }
    }
    // 会话代际守卫（返修 #2）：陈旧线程不进入关停段、不写回状态面——避免
    // g_alive=false / g_exitAcked=true 污染新会话探针基线与有界 join 供数；
    // 其陈旧会话的最后一次交换点由关停超时路径按失败态口径承接（§5）。
    if (g_sessionGen.load(std::memory_order_acquire) != sessionGen) {
        return;
    }
    // ── 关停段（§4.4，[Profiler] 侧收口）：最后一次交换点聚合（量产帧界通知
    // 兜底消费——帧界通知丢失 N 帧口径由轮询序号对账天然承接）。
    const core::u64 finalSeq = g_notifySeq.load(std::memory_order_acquire);
    if (finalSeq != consumedSeq) {
        (void)SwapPointExecute(g_notifyFrameIndex.load(std::memory_order_relaxed));
    }
    // autoExportOnShutdown 最终导出：ExportExecuteForShutdown（PF-F 关停期最终
    // 导出执行体，[Profiler] 执行面——join 有界超时前收口，THR-R08/R09 序列）。
    // PFE-T3=A：固定截止（< 有界 join 上限，THR-R08 关停步骤 5 秒截止口径内）。
    if (g_finalExport.load(std::memory_order_acquire)) {
        const ExportShutdownOutcome outcome =
            // 主会话直修：MonotonicDeadline = 绝对单调秒结构体（export_chain.hpp:37，
            // NowSeconds 基——export 偏差注记 4 预警的簇编译期适配点），u64 纳秒
            // CpuTick 形态换为 NowSeconds()+固定截止秒。
            ExportExecuteForShutdown(engine::profiler::MonotonicDeadline{
                core::NowSeconds() + static_cast<double>(kShutdownExportDeadlineNs) / 1e9});
        if (outcome == ExportShutdownOutcome::Completed) {
            core::Log(core::LogLevel::Info, "profiler.lifecycle", "关停最终导出完成");
        } else if (outcome == ExportShutdownOutcome::FailedSettled) {
            // autoExportOnShutdown 最终导出失败：Error 日志，不阻塞退出（§5；
            // 无半写残留——通道侧原子写语义，PF-9 口径）。
            core::Log(core::LogLevel::Error, "profiler.lifecycle",
                      "关停最终导出失败（已确认收口 FailedSettled）——不阻塞退出");
        } else {
            // Unconfirmed：组装或已接单 IO 票据未确认结束 → 上报关停失败
            // （PF-F 方案 4A），App 按 §4.5 终止进程兜底。
            core::Log(core::LogLevel::Error, "profiler.lifecycle",
                      "关停导出收口超时（Unconfirmed）——上报关停失败，App 按 §4.5 兜底");
        }
    }
    g_alive.store(false, std::memory_order_release);
    g_exitAcked.store(true, std::memory_order_release);  // 退出回执（有界 join 供数）
}

} // namespace

// 契约入口（v1-frozen 签名——详设 §2 采样线程本体；直调语义 = 以当前会话代际
// 进入主循环；Init 装配路径经代际参数化 lambda 启动，见上文）。
void SamplerThreadMain() {
    SamplerLoop(g_sessionGen.load(std::memory_order_acquire));
}

// ---- 模块内消费面（internal；§4.3 导出编排触发接缝）----------------------------

void detail::RequestExportAssemble(std::string_view path) noexcept {
    if (g_shutdownRequested.load(std::memory_order_acquire)) {
        // 关停期拒收外部导出（§4.4；0x0010_0002 关断态请求映射归 PF-F 承载）。
        core::Log(core::LogLevel::Warn, "profiler.lifecycle", "关停期拒收外部导出请求（§4.4）");
        return;
    }
    // 路径值拷贝入固定缓冲（零堆分配，MEM-R05；源 span 即刻失效合法）。
    const std::size_t n = std::min<std::size_t>(path.size(), kMaxExportPathBytes - 1U);
    if (n != 0) {
        std::memcpy(g_exportPath, path.data(), n);
    }
    g_exportPath[n] = '\0';
    g_exportPathLen = static_cast<core::u32>(n);
    g_exportRequested.store(true, std::memory_order_release);
}

} // namespace engine::profiler
