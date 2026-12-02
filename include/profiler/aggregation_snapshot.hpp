// =============================================================================
// Profiler/PF-C 叶子：聚合与快照（aggregation_snapshot）
// 详设路径：docs/profiler/aggregation_snapshot_detailed_design.md（v1.0，
//           评审通过+冻结落卷 2026-11-29，归档 MODULE2-LEAF-RELEASE.md）
// 契约锚点：profiler 模块详设 v1.3 §3.2/§3.3/§3.4/§4.2/§5/§6；split_L1.md §3
//           PF-C 行；global_deps.md v1.4（profiler: [core] 唯一权威出边）；
//           宪法 v1.8（DEP-R01/R03/R11/R12 · THR-R01/R03 · MEM-R01/R04(否决
//           适用)/R05/R08 · API-R01/R06 · MemTag v1.2 Tag=Profiler）。
// 已内化决议：PF-ARB-1=A（Tag=Profiler）/ PF-ARB-2=B（执行面=[Profiler] 采样
//             线程，本叶零线程符号）/ PF-ARB-9=②（本叶零落盘符号）/
//             PFC-T1=A（登记序数组）/ PFC-T2=A（固定预分配）/ PFC-T3=A
//             （交换点代际戳 + DEBUG 断言）。
// 上游依赖：core/base_types（Result/ErrorCode/KASSERT）；PF-A 契约头
//             prof_macros_contracts（ZoneId/FrameStats/ZoneReport/0x0010 段）。
// 边界（详设 §1.4）：零线程创建/join（THR-R06）；零事件总线发布（预算预警归
//             PF-D）；零 FileSystem/IO 通道符号（落盘唯一接缝 PF-F）；零运行期
//             堆分配（仅 AggPrealloc 期预分配，记账 Tag=Profiler，MEM-R05）；
//             快照就地改写零出现（结构性禁令——旧快照只减引用）。
// 注：派发机读产物布局指定本头为本叶唯一契约头（详设 §2 所述 prof_agg_internal.h
//     在本布局下由 aggregation_snapshot.hpp 承载，语义面逐字对应，无第二头文件）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "profiler/prof_macros_contracts.hpp"

#include <span>
#include <string_view>
#include <type_traits>

namespace engine::profiler {

// ---- 值类型（internal 票据/视图形态，详设 §2 ABI 稳定标记 = internal）---------

inline constexpr core::u32 kInvalidSnapshotSlot = 0xFFFF'FFFFu;

// [Any] 快照持权句柄：internal 票据（非 Handle<T>，无代际口径——槽池引用计数
// 兜底有效性，R2 P2-3 落定）；禁止释放句柄后继续消费其派生视图（悬垂 = 违约面）。
struct SnapshotHandle {
    core::u32 slot = kInvalidSnapshotSlot;
    [[nodiscard]] bool IsValid() const noexcept { return slot != kInvalidSnapshotSlot; }
};
static_assert(std::is_trivially_copyable_v<SnapshotHandle>,
              "MEM-R08: 持权句柄票据必须 trivially copyable");

// 关停残留自检统计（详设 §2：{snapshotPoolLeak; registryUsed; historyUsed}；
// 非零残留由 PF-E 判定 Error 日志，详设 §4.4）。注：详设返回类型与函数同名，
// C++ 侧去尾缀为 AggResidueReport（PF-B ResidueStats 先例同口径，跨叶同名冲突
// 消解，函数名保持契约原名）。
struct AggResidueReport {
    core::u32 snapshotPoolLeak = 0;   // 引用计数未归零的快照槽（读者持有残留）
    core::u32 registryUsed = 0;       // 注册表已登记 Zone 数
    core::u32 historyUsed = 0;        // 历史环形有效帧数
};

// 注册表只读条目：zoneId→name 稳定映射（启动期只增、进程期不回收、非 Handle<T>
// 无代际口径，详设 §3.3——业务侧值缓存合法，API-R06 不适用）。
struct RegistryEntry {
    ZoneId id = kInvalidZoneId;
    std::string_view name;
};

// 注册表只读快照（登记序稳定，PF-F 导出解析侧据此还原树——详设 §7）。
struct RegistryView {
    std::span<const RegistryEntry> entries;
};

// 聚合树只读视图：字段面载体 = PF-A ZoneReport（v1-evolving 定义载体 PF-A，
// 句柄形态见 PF-D/PF-C）；登记序 entries，树还原归消费方；快照只存聚合值——
// 原始 tick 记录不进快照（拷贝放大防护，详设 §6 风险②）。
using ZoneReportView = ZoneReport;

// ── 预分配与自检（PF-E 编排调用）──────────────────────────────────────────────

// [Game]（PF-E Init 编排）快照槽池 + 注册表 + 历史环形 + 预算表内存面一次性
// 预分配（预算表登记接口归 PF-D，本叶供内存面）；OOM → Core 通用段错误码
// （Init 失败，观测能力整体不可用）；记账 Tag=Profiler（PF-ARB-1 方案 A）。
// 重复调用幂等 no-op（Warn）。
[[nodiscard]] core::Result<void> AggPrealloc(core::u32 zoneTableCapacity, core::u32 snapshotPoolSlots,
                                             core::u32 historyFrames, core::u32 budgetSlots);

// [Game]（PF-E 关停自检供数）残留统计；纯读取，不改模块态。
[[nodiscard]] AggResidueReport AggResidueStats();

// ── Zone 注册表（RegisterZone 登记动作本体；契约形态归 PF-A）──────────────────

// [Game]（业务 Init 期注册窗口，经 PF-A detail::BindZoneRegisterBody 接缝转发）
// zoneId→name 稳定映射；启动期只增、进程期不回收；表满 → 0x0010_0003
// （kProfilerErrorZoneTableFull，PF-A 映射面）；name 拷贝入注册表稳定存储。
[[nodiscard]] core::Result<ZoneId> ZoneRegisterBody(std::string_view name);

// [Profiler]（PF-F 导出组装段读取）注册表只读快照；视图缓冲至下一次本调用前
// 有效（条目 name 存储进程期稳定）。
[[nodiscard]] RegistryView RegistrySnapshot();

// ── 交换点执行序列（PF-E 驱动；执行线程标注 = [Profiler] 采样线程单飞行）──────

// [Profiler] 序列 = 排空全部已注册线程槽（PF-B SlotDrain*/CounterTableDrain，
// O(本帧记录数)）→ Zone 聚合（登记序归并，容量硬顶截断）→ 新快照构建（只存
// 聚合值）→ 原子交换 front 指针（旧快照仅减引用，就地改写零出现）→ 帧历史环形
// 推进（淘汰最旧——HistoryWindow 窗口翻转点）；返回本帧记录数（droppedSamples
// 对账用）；关断态零记录 → 空态快照正常构建交换（非错误，详设 §5）。
core::u32 SwapPointExecute(core::u32 frameIndex);

// ── 快照持权读取（引用计数制——R2 P2-3 落定；PF-D 门面与 PF-F 组装段消费）──────

// [Any] 取得 front 快照持权句柄（引用计数 +1）；持有期内绝对有效、无尾窗竞态
// （读侧取得与写侧交换并发安全）；帧界语义 = 最近一次已完成 [Profiler] 采样
// 线程交换点产物；持有跨交换点合法（引用计数兜底），当帧用毕即释放为最佳实践。
[[nodiscard]] SnapshotHandle SnapshotAcquire();

// [Any] 引用计数 -1；归零槽由 [Profiler] 交换点扫描归还槽池（稳态零堆分配，
// MEM-R05；本叶槽池归还唯一写者 = 交换点单飞行）。
void SnapshotRelease(SnapshotHandle h);

// [Any] front 帧统计读取（值返回，O(1)）。
[[nodiscard]] FrameStats SnapshotFrameStats(SnapshotHandle h);

// [Any] 聚合树只读视图（O(1) 视图取得，零拷贝；树遍历/还原归消费方）。
[[nodiscard]] ZoneReportView SnapshotZoneTree(SnapshotHandle h);

// [Any] 计数器当前值（原子读，O(1)；未登记 id → 0，静默语义与 PF-B 对齐）。
[[nodiscard]] core::u64 SnapshotCounterValue(ZoneId id);

// [Any] 有限帧环形视图（最近 count 帧；服务 QueryFrameHistory 与 PF-F 导出
// 逐帧段）。span 指向环形内部存储，自取得起至下一次 [Profiler] 采样线程交换点
// 前有效——环形推进/淘汰最旧写侧仅发生于交换点序列内，窗口内读写侧结构性不
// 相交（无锁安全）；跨交换点持有 = 违约（DEBUG 代际戳断言兜底，PFC-T3 方案 A；
// Release 侧无检测属登记权衡），读侧禁止跨帧缓存（R2 P2-4 契约）。
[[nodiscard]] std::span<const FrameStats> HistoryWindow(core::u32 count);

} // namespace engine::profiler
