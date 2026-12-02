// =============================================================================
// Profiler/PF-D 叶子：查询面与预算预警（query_budget）
// 详设路径：docs/profiler/query_budget_detailed_design.md（v1.0，评审通过+冻结
//           落卷 2026-11-29，归档 MODULE2-LEAF-RELEASE.md）
// 契约锚点：profiler 模块详设 v1.3 §2.3 全部/§2.1（budgets 注入生命周期契约，
//           R2 P2-4）/§3.5（禁持条款快照/span 两行）/§5（关断态查询/预算空注入
//           两行）/§6（预算表预警行）；split_L1.md §3 PF-D 行；
//           global_deps.md v1.4（profiler: [core] 唯一权威出边；App/Editor 上行
//           消费边为顶层显式允许边）；宪法 v1.8（DEP-R01/R03/R09/R11/R12 ·
//           THR-R01/R03 · MEM-R01/R05 · API-R01/R02/R04/R06 · MemTag v1.2
//           Tag=Profiler）。
// 已内化决议：PF-ARB-1=A（MemTag=Profiler）/ PF-ARB-2=B（预算比对执行面随
//             [Profiler] 采样线程交换点，本叶零线程符号）/ PF-ARB-9=②（本叶
//             零落盘符号）/ PF-ARB-8 口径内化（预算比对只产预警事件，红线升级
//             归 CI/构建系统与 06 §1，本叶不执行）。
// 上游依赖（层内 PF-D→PF-A / PF-D→PF-C 单向 + 模块级 Core，详设 §1.3）：
//             profiler/prof_macros_contracts（PF-A：ZoneId/FrameStats/ZoneReport/
//             BudgetEntry/PerfBudgetBreach 值类型 + GateEnabledRead 关断读点）；
//             profiler/aggregation_snapshot（PF-C：SnapshotHandle/持权读取/
//             HistoryWindow 封装）；core/base_types（Result）；core/eventbus
//             （PerfBudgetBreach 单向发布原语——仅实现单元消费）。
// 边界（详设 §1.4）：不做快照/front 交换本体（归 PF-C，本叶只持权读取）；不做
//             门控字与守卫宏本体（归 PF-A，GateFlip 写权限禁触）；不做 Init/
//             Shutdown 会话（PF-E）；不做导出（PF-F）；零堆分配（MEM-R01/R05
//             零分配面）；零线程创建符号（THR-R06）；零 FileSystem/
//             WriteFileBlocking/IO 投递通道符号（PF-ARB-9）；零红线升级触发
//             （PF-ARB-8）；零平台条件编译（DEP-R03）；零业务模块符号含 Editor
//             绘制语义（DEP-R01/R07/DEP-R11）。
// 裁剪态（KESTREL_PROF_TRIMMED）：Query* 四跨模块公开 API 调用点经
//             PROF_GUARDED_EXPR 替身（FrameStats{}/空句柄/0/空 span——PF-A 守卫
//             面逐点落名，教训①核查单位=调用点个体）；本头声明保留（纯声明零
//             符号），实现单元随裁剪整体排除；ZoneReportRelease 模块内消费，
//             零符号残留。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "profiler/aggregation_snapshot.hpp"
#include "profiler/prof_macros_contracts.hpp"

#include <span>

namespace engine::profiler {

// ---- 持权句柄面（值语义票据；详设 §3 数据模型）--------------------------------

// [Any] ZoneReport 持权句柄：PF-C SnapshotHandle 封装（引用计数持权票据，值语义
// ——R2 P2-3 落定）：持有期内绝对有效、无尾窗竞态（读侧取得与写侧交换并发安全）；
// 持有跨交换点合法（引用计数兜底），当帧用毕即释放为最佳实践（非正确性约束）；
// 释后解引用禁止（悬垂访问 = 引用计数契约违约面——详设 §3.5）。裁剪态替身 =
// 默认构造空句柄（IsValid()==false）。
using ZoneReportHandle = SnapshotHandle;

// ── 数据消费门面（跨模块公开 API；App/Editor 上行消费边。运行关断态一律返回
// 零值空态——非错误，详设 §5 口径；SetEnabled(true) 即恢复正常读数，无状态重建。
// 裁剪态调用形态 = PROF_GUARDED_EXPR 替身，逐 API 落名如下）──

// [Any] front 快照帧统计读取（PF-C SnapshotAcquire + SnapshotFrameStats 值语义
// 封装：无锁、O(1)、各 ≤2 原子操作；值返回，无生命周期约束）。
// 裁剪态调用形态：PROF_GUARDED_EXPR(QueryFrameStats(), FrameStats{})。
[[nodiscard]] FrameStats QueryFrameStats();

// [Any] copy-on-write 快照视图句柄交付（zoneId→耗时/次数/计数聚合树；O(1) 句柄
// 取得 = 引用计数 +1，树遍历归消费方，用毕 ZoneReportRelease）。API-R06 帧界
// 口径收窄：查询可见版本 = 最近一次已完成 [Profiler] 采样线程交换点产物。
// 裁剪态调用形态：PROF_GUARDED_EXPR(QueryZoneReport(), 空句柄)。
[[nodiscard]] ZoneReportHandle QueryZoneReport();

// [Any] 持权释放（PF-C SnapshotRelease 转发：引用计数 -1，归零槽由 [Profiler]
// 交换点扫描归还槽池）；释后解引用禁止（悬垂访问 = 引用计数契约违约面——详设
// §3.5，悬垂防护结构性落在 PF-C 槽池复用语义）。模块内消费面：实现单元随裁剪
// 整体排除，零符号残留。
void ZoneReportRelease(ZoneReportHandle h);

// [Any] 计数器当前值（PF-C SnapshotCounterValue 封装：原子读，O(1)，零锁零分配）。
// 裁剪态调用形态：PROF_GUARDED_EXPR(QueryCounterValue(id), 0)。
[[nodiscard]] core::u64 QueryCounterValue(ZoneId id);

// [Any] 有限帧环形视图（PF-C HistoryWindow 封装——R2 P2-4 帧界窗口契约；短窗
// 趋势用）。span 自取得起至下一次 [Profiler] 采样线程帧末交换点前有效；跨交换
// 点持有 = 违约（DEBUG 断言兜底——PF-C PFC-T3 代际戳；Release 侧无检测属登记
// 权衡），读侧禁止跨帧缓存。QueryFrameHistory(0) 合法（空 span）。
// 裁剪态调用形态：PROF_GUARDED_EXPR(QueryFrameHistory(n), 空 span)。
[[nodiscard]] std::span<const FrameStats> QueryFrameHistory(core::u32 count);

// ── 预算表登记（模块内消费面；PF-E Init 编排转交）──────────────────────────────

// [Game]（PF-E Init 编排内转交调用，Init 期单线程窗口）。值拷贝登记（R2 P2-4
// 生命周期契约：Init 期一次性值拷贝，调用方允许栈上临时 span，Init 返回后源
// span 即可失效——Profiler 不保留调用方指针/引用，§3.5 禁持条款自洽）；超内部
// 预算表内界 → 截断 + DEBUG 告警（§5 降级行）；空表登记成功（不失败）——仅关
// 断预警比对（§5 观测能力降级非功能失效）。阈值来源 = App 从 engine_rules.yaml
// perf_budgets 派生注入，禁止硬编码阈值副本（06 §3）。
[[nodiscard]] core::Result<void> BudgetTableRegister(std::span<const BudgetEntry> budgets);

// ── 预算比对执行（模块内消费面；PF-C/PF-E 交换点序列调用）─────────────────────

// [Profiler]（交换点序列内执行——PF-ARB-2 方案 B 落定的执行面随交换点；O(预算
// 表项数)，计入 ≤0.1ms 聚合预算）。逐预算项比对注入表 vs front 快照当前值（经
// PF-C 持权读取：SnapshotCounterValue 原子读——比对期数据有效性由引用计数制
// 结构性保证，无尾窗竞态）；超预警线 → PerfBudgetBreach 经 Core §2.8 事件总线
// 单向发布（DEP-R09：发布者不知订阅者；载荷 POD v1-evolving，Event ABI 冻结面
// 不触碰——复用总线既有 ABI；发布执行面 = [Profiler] 采样线程，[Any→Game 投递]
// 既有语义——下一帧 S0 同步点派发，详设 §4.2）；畸形 metricId（无对应打点）项
// 静默跳过（DEBUG 告警），其余项不受影响；关断态跳过（空转联动）。比对仅产
// 预警，红线升级流程不在本模块（PF-ARB-8 口径：归 CI/构建系统与 06 §1）。
void BudgetCompareExecute();

} // namespace engine::profiler
