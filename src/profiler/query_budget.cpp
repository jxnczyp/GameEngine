// =============================================================================
// Profiler/PF-D 叶子实现：查询面与预算预警（query_budget）
// 详设路径：docs/profiler/query_budget_detailed_design.md（v1.0，冻结落卷）
// 实现口径：数据消费门面 = PF-C 持权读取/环形读取的值语义封装（本叶零 front
//           直取、零槽池布局触碰——接缝封闭在 PF-C）；预算比对执行面随
//           [Profiler] 采样线程交换点（PF-ARB-2 方案 B）；PerfBudgetBreach
//           经 Core §2.8 事件总线单向发布（DEP-R09）。
// 边界自查：零堆分配（预算表/发布载荷 = 固定容量静态存储，MEM-R01/R05）；零
//           线程创建符号（THR-R06）；零 FileSystem/IO 通道符号（PF-ARB-9）；零
//           红线升级触发（PF-ARB-8）；零平台条件编译（DEP-R03）；零业务模块
//           符号（DEP-R01/R11，含 Editor——DEP-R07）；门控写权限零触碰
//           （GateFlip 唯一写面归 PF-E→PF-A 边）。
// =============================================================================

#include "profiler/query_budget.hpp"

#include "core/base_types.hpp"
#include "core/eventbus.hpp"

#include <span>
#include <type_traits>

namespace engine::profiler {
namespace {

// ---- 模块态（internal；零堆分配面——MEM-R01/R05）-------------------------------

// 预算表内界（internal 固定容量顶：超界截断 + DEBUG 告警，详设 §5 降级行）。
// 偏差登记（交付报告同款）：详设 §3 预算表内存面预分配归 PF-C（PF-ARB-1 方案
// A），但 PF-C 冻结契约头（aggregation_snapshot.hpp）未暴露预算表内存面访问
// 接口（AggPrealloc 仅承担预分配记账动作），新增对外接口被禁——本叶以固定容量
// 静态存储自承载登记面；稳态零堆分配口径不变，容量语义 = 详设 §5「内部预算表
// 内界」截断降级行。
inline constexpr core::u32 kBudgetTableSlots = 128;

// 预算表槽（值语义登记面：{ u32 metricId; f64 warnValue }——详设 §3 BudgetTable）。
struct BudgetSlot {
    core::u32 metricId = 0;
    f64 warnValue = 0.0;
};

// 预算表存储（Init 期一次性值拷贝登记、进程期稳定——运行期不重建，SetEnabled
// 翻转不影响预算表，详设 §3 生命周期）。写侧 [Game]（BudgetTableRegister，Init
// 期单线程窗口）/ 读侧 [Profiler]（BudgetCompareExecute，交换点序列内）——两
// 线程面按 PF-E 编排时序结构性不相交（Init 先于采样线程启动，THR-R03）。
BudgetSlot g_budgetTable[kBudgetTableSlots] = {};
core::u32 g_budgetCount = 0;

// PerfBudgetBreach 事件载荷静态投递槽（零堆分配发布载体——MEM-R05）。上界论证：
// 单次比对轮次内每预算项至多产出一条超线事件（比对单飞行），槽数 = 预算表内界
// 即天然上界，无溢出路径。payload 生命周期：发布者保证至本帧末有效（C-ARB-5
// 口径）——槽复用仅发生于下一次 BudgetCompareExecute（下一帧交换点），晚于
// 下一帧 S0 同步点派发（详设 §4.2 时序：交换点发布 → 下帧 S0 派发 → 下帧交换
// 点），结构性安全。
PerfBudgetBreach g_breachPayloads[kBudgetTableSlots] = {};

// PerfBudgetBreach 事件注册 id（Init 期 [Game] 窗口经 BudgetTableRegister 一次性
// 登记；kInvalidEventId = 未登记——空表比对提前返回，零发布、无需登记）。
core::EventId g_breachEventId = core::kInvalidEventId;

#ifndef NDEBUG
// [Profiler]（DEBUG 专用）畸形 metricId 识别供数：无对应 Zone 登记项 → 告警。
// RELEASE 侧静默跳过：SnapshotCounterValue 未登记 id → 0，永不超正预警线，
// 无需识别面（详设 §5「静默跳过 + DEBUG 告警」降级行）。
bool MetricIdRegistered(const RegistryView& view, ZoneId id) noexcept {
    for (const RegistryEntry& e : view.entries) {
        if (e.id == id) {
            return true;
        }
    }
    return false;
}
#endif

} // namespace

// ---- 数据消费门面（跨模块公开 API；裁剪态替身形态见 PF-A 守卫面逐点落名）-------

FrameStats QueryFrameStats() {
    if (!GateEnabledRead()) {
        return FrameStats{}; // 关断态零值空态（非错误——详设 §5；单门控点 =
                             // PF-A 宏展开最前置同源读，本叶无门控写职责）
    }
    const SnapshotHandle h = SnapshotAcquire();
    const FrameStats stats = SnapshotFrameStats(h); // 值语义封装，无生命周期约束
    SnapshotRelease(h);
    return stats;
}

ZoneReportHandle QueryZoneReport() {
    if (!GateEnabledRead()) {
        return ZoneReportHandle{}; // 关断态空句柄（IsValid()==false，非错误——§5）
    }
    // 引用计数 +1 持权交付：持有期内绝对有效、无尾窗竞态（PF-C §3.2 结构性
    // 保证）；持有跨交换点合法，用毕 ZoneReportRelease 释放。
    return SnapshotAcquire();
}

void ZoneReportRelease(ZoneReportHandle h) {
    // 持权释放转发（PF-C 引用计数 -1，归零槽由 [Profiler] 交换点扫描归还槽池，
    // 稳态零堆分配）。不查门控：释放必须无条件生效——关断翻转不得造成持权
    // 泄漏；释后解引用 = 违约面，悬垂防护结构性落在 PF-C 槽池复用语义（§5）。
    SnapshotRelease(h);
}

core::u64 QueryCounterValue(ZoneId id) {
    if (!GateEnabledRead()) {
        return 0; // 关断态零值空态（非错误——详设 §5）
    }
    return SnapshotCounterValue(id); // 原子读封装（未登记 id → 0，PF-C 静默语义）
}

std::span<const FrameStats> QueryFrameHistory(core::u32 count) {
    if (!GateEnabledRead()) {
        return {}; // 关断态空 span（PFD-T3 方案 A：零值空态统一口径，非错误）
    }
    // 帧界窗口契约（R2 P2-4）：span 至下一次 [Profiler] 采样线程交换点前有效；
    // 跨交换点持有 = 违约（DEBUG 断言兜底落 PF-C PFC-T3 代际戳），读侧禁止
    // 跨帧缓存。
    return HistoryWindow(count);
}

// ---- 预算表登记（模块内消费面；PF-E Init 编排转交，[Game]）---------------------

core::Result<void> BudgetTableRegister(std::span<const BudgetEntry> budgets) {
    // 值拷贝登记（R2 P2-4 生命周期契约）：Init 期一次性深拷贝，不保留调用方
    // 指针/引用——源 span 可为栈上临时，Init 返回后即失效（§3.5 禁持条款）。
    const core::u32 count = static_cast<core::u32>(budgets.size());
    const core::u32 registered = (count < kBudgetTableSlots) ? count : kBudgetTableSlots;
#ifndef NDEBUG
    if (count > kBudgetTableSlots) {
        core::Log(core::LogLevel::Warn, "profiler.query_budget",
                  "预算注入表超内界（{} 项 > {} 槽），截断登记（详设 §5 降级行）",
                  count, kBudgetTableSlots);
    }
#endif
    for (core::u32 i = 0; i < registered; ++i) {
        g_budgetTable[i].metricId = budgets[i].metricId;
        g_budgetTable[i].warnValue = budgets[i].warnValue;
    }
    g_budgetCount = registered; // 空表 = 0：比对整体跳过（§5 观测能力降级）

    // PerfBudgetBreach 事件一次性登记（Init 期 [Game] 窗口；幂等守卫防重复
    // 登记触发 RegisterEvent 重名断言）。阈值来源 = App 注入（06 §3 禁止硬编码
    // 阈值副本），本登记面仅承载事件通道建立，与阈值数值无关。
    if (g_breachEventId == core::kInvalidEventId) {
        g_breachEventId = core::RegisterEvent("profiler.perf_budget_breach");
    }
    return core::MakeOk(); // 登记面无失败路径：空表成功、超界截断降级（§5）
}

// ---- 预算比对执行（模块内消费面；PF-C/PF-E 交换点序列调用，[Profiler]）--------

void BudgetCompareExecute() {
    if (!GateEnabledRead()) {
        return; // 关断态跳过（空转联动——详设 §5）
    }
    if (g_budgetCount == 0) {
        return; // 空表：比对整体跳过（观测能力降级非功能失效——详设 §5）
    }
#ifndef NDEBUG
    // 畸形项 DEBUG 识别供数（注册表只读快照，[Profiler] 线程合法消费面；
    // 视图缓冲至下一次本调用前有效——比对轮次内消费完毕）。
    const RegistryView registry = RegistrySnapshot();
#endif
    for (core::u32 i = 0; i < g_budgetCount; ++i) {
        const BudgetSlot& entry = g_budgetTable[i];
        const f64 value = static_cast<f64>(SnapshotCounterValue(entry.metricId));
#ifndef NDEBUG
        if (!MetricIdRegistered(registry, entry.metricId)) {
            core::Log(core::LogLevel::Warn, "profiler.query_budget",
                      "畸形预算 metricId={} 无对应打点，该项比对静默跳过（详设 §5）",
                      entry.metricId);
        }
#endif
        if (value > entry.warnValue) {
            // 超预警线 → PerfBudgetBreach 单向发布（DEP-R09：发布者不知订阅者；
            // [Any→Game 投递]，下一帧 S0 同步点派发——详设 §4.2）。载荷 POD
            // v1-evolving，Event ABI 冻结面不触碰（复用总线既有 ABI）。
            PerfBudgetBreach& payload = g_breachPayloads[i]; // 槽上界见文件头论证
            payload.metricId = entry.metricId;
            payload.value = value;
            payload.warnValue = entry.warnValue;
            core::Publish(core::Event{
                g_breachEventId,
                static_cast<core::u16>(0), // typeTag：预留位（Event ABI v1-frozen）
                std::span<const core::u8>(reinterpret_cast<const core::u8*>(&payload),
                                          sizeof(PerfBudgetBreach)),
            });
        }
    }
    // 红线升级流程不在本模块（PF-ARB-8：告警→构建失败→仲裁归 CI/构建系统与
    // 06 §1——本叶比对仅产预警事件，零升级触发符号）。
}

static_assert(std::is_trivially_copyable_v<PerfBudgetBreach>,
              "MEM-R08: 事件载荷必须 trivially copyable（字节视图投递，无布局歧义）");

} // namespace engine::profiler
