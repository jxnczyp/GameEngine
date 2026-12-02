#pragma once

// ============================================================================
// profiler/collection.hpp — PF-B 收集层与线程槽管理（Profiler 模块，簇 profiler-A）
//
// 职责（详设 §1）：多线程打点的无锁写侧承接 —— per-thread 有界 SPSC 环形缓冲、
// 线程槽惰性注册（CAS）、计数器原子累加表、溢出丢弃计数；全部 [Any] 线程可入，
// 绝不阻塞、绝不分配（低侵入第一原则）。
//
// 边界（详设 §1.2/§1.4）：排空/聚合归 PF-C（本叶只暴露逐槽 SPSC 消费接口）；
// 门控判定归 PF-A（进入本叶的调用已被门控前置覆盖）；槽位/缓冲预分配编排归 PF-E
// （内存面归本叶持有）；落盘归 PF-F（PF-ARB-9 方案②，本叶零 IO 通道符号）；
// 零 std::thread（THR-R06：线程唯一落位 PF-E）、零业务模块符号（DEP-R01）、
// 零运行期堆分配（MEM-R05：仅 Init 期预分配，记账 Tag=Profiler，PF-ARB-1 方案 A）。
//
// 线程约束（THR-R01）：写侧 [Any]（多线程业务方）；读侧排空 [Profiler] 采样线程
// 单飞行（THR-R03：SPSC 队列为合法跨线程通道）；预分配/自检 [Game]。
//
// 契约面（详设 §2）：模块内消费面（调用点个体 = PF-A 三态① 内联路径、PF-C 排空
// 序列、PF-E 预分配/自检编排），不对外（跨模块）暴露；硬红线①裁剪态语义由 PF-A
// 守卫面在调用点保证，本叶符号零跨模块调用点。
//
// 注：派发机读产物布局指定本头为本叶唯一契约头（详设 §2 所述契约头文件在本布局
// 下由 collection.hpp 承载，语义面逐字对应，无第二头文件）。
// ============================================================================

#include "core/base_types.hpp"
#include "profiler/prof_macros_contracts.hpp"  // ZoneId（PF-A 唯一跨模块契约头，v1-frozen）

#include <optional>
#include <span>
#include <type_traits>

namespace engine::profiler {

// ---- 值类型（详设 §2/§3 数据模型；全部 internal 消费面，MEM-R08）----------------

// Zone 计时记录 POD：{zoneId, startTick, endTick}；trivially copyable（MEM-R08），
// 经 per-thread SPSC 环跨写侧/读侧传递；BinaryV1 逐帧记录段数据源（格式承载与
// 落盘归 PF-F，本叶零序列化产物）。
struct Record {
    core::u32 zoneId = 0;
    core::u64 startTick = 0;
    core::u64 endTick = 0;
};
static_assert(std::is_trivially_copyable_v<Record>,
              "MEM-R08: 记录 POD 必须 trivially copyable");

// 线程槽位索引；kInvalidSlotIndex = 无效槽（槽满静默丢弃，详设 §5）。
using SlotIndex = core::u32;
inline constexpr SlotIndex kInvalidSlotIndex = 0xFFFF'FFFFu;

// 槽 SPSC 只读消费游标（详设 §3：槽内 head/tail 快照）；仅在 SlotDrainOpen→Close
// 窗口内有效，禁止跨 DrainView 缓存缓冲内部指针，同槽重入禁止（详设 §3）。
// 注：详设伪签名按值表述游标，C++ 实签名以引用承载 Pop/Close 的游标推进语义
// （internal 消费面，契约语义等价）。
struct DrainView {
    SlotIndex slotIndex = kInvalidSlotIndex;
    core::u64 headSnapshot = 0;  // Open 时刻写侧 head 快照（只读上界）
    core::u64 tail = 0;          // 消费游标（Pop 逐记录推进）
    bool open = false;     // Close 后置 false
};

// 计数器排空条目（CounterTableDrain 出参元素，对应详设 §2 的 (ZoneId, core::u64) 对）。
struct CounterEntry {
    ZoneId id = 0;
    core::u64 value = 0;
};

// 关停残留自检统计（详设 §2：{slotUsed; bufferResidue; droppedTotal; counterResidue}；
// 非零残留由 PF-E 判定 Error 日志，详设 §4.4）。
// 注：详设函数与返回类型同名，C++ 侧类型去尾缀为 ResidueStats，函数名保持契约
// 原名 CollectResidueStats（同名冲突消解，API 面不变）。
struct ResidueStats {
    core::u32 slotUsed = 0;        // 已注册槽位数
    core::u64 bufferResidue = 0;   // 各槽未消费记录总数
    core::u64 droppedTotal = 0;    // 丢样本总数（槽内 droppedSamples + 槽满丢弃）
    core::u64 counterResidue = 0;  // 计数器表排空残留总和
};

// ---- 预分配与自检（PF-E 编排调用）----------------------------------------------

// [Game]（PF-E Init 编排：Core::Init 后、业务 Init 前）per-thread 缓冲池 + 槽表 +
// 计数器表一次性预分配；OOM → Core 通用段错误码返回 PF-E（Init 失败，观测能力
// 整体不可用）；记账 Tag=Profiler（PF-ARB-1 方案 A）；稳态零堆分配前提（MEM-R05）。
[[nodiscard]] core::Result<void> CollectPrealloc(core::u32 frameRecordCapacity,
                                                 core::u32 threadSlotCapacity);

// [Game]（PF-E 关停自检供数）残留统计。
[[nodiscard]] ResidueStats CollectResidueStats();

// [Any]（PF-C 排空扫描上界供数）线程槽容量查询（CollectPrealloc 登记值；未预分配 = 0）。
// O(1) 纯读零锁（容量 Init 期写定后只读）。只增通道备案：PF-C 扫描上界需运行时
// 容量（kAggThreadSlotScan 硬编码 32 与配置失配，fast gate 实证），零既有签名改动。
[[nodiscard]] core::u32 CollectSlotCapacity();

// ---- 写侧内联入口（PF-A 三态① 聚合内联路径落点，详设 §1.4 划界表第三行）----------

// [Any] 取 CpuTick + 惰性槽注册检查；零锁零分配（进入本调用已被 PF-A 门控前置
// 覆盖，单门控点原则：本叶自身零门控读重复）。
[[nodiscard]] core::u64 ZoneTickBegin(ZoneId id);

// [Any] 记录 POD {zoneId, startTick, endTick} 写入当前线程 SPSC 环；缓冲满 →
// 丢样本 + droppedSamples+1（详设 §5，绝不阻塞业务、绝不分配）；CpuTick 回退
// 记录丢弃 + 计数（依赖 Core §2.6 单调时钟契约）。
void ZoneTickEnd(ZoneId id, core::u64 startTick);

// [Any] 计数器原子累加表 fetch_add（≤20ns）；未登记 id → 静默跳过 + 计数
// （PF-A 映射面联动）。delta 为详设 i64（负增量按二补码回绕计入 core::u64 表项）。
void CounterAdd(ZoneId id, std::int64_t delta);

// ---- 线程槽注册（thread_local 惰性 + 槽表 CAS，详设 §4.3 尾段）-------------------

// [Any]（IO/Physics 等任意线程首次打点触发；[Profiler] 采样线程自身 tick 打点
// 同面纳入——PF-ARB-2 方案 B）；槽表 CAS 注册（双线程同帧竞态由 CAS 兜底，失败方
// 重试一次）；重复调用幂等（本线程已注册 → 返回已占槽——每线程一槽，详设 §4
// thread_local 惰性注册语义）；槽满 → 返回无效槽 + 该线程打点静默丢弃 + 计数
//（详设 §5，禁止延迟重试/排队）。
SlotIndex ThreadSelfRegister();

// ---- 读侧排空接口（PF-C 交换点序列消费；执行面 = [Profiler] 采样线程）------------

// [Profiler] 取得该槽 SPSC 只读消费视图；与写侧并发安全（SPSC 单生产者契约，
// THR-R03 合法通道）；同槽重入禁止（单飞行，违例 DEBUG 断言）。未注册/未占用
// 槽（occupied==0）为合法空态 → 返回 open=false 空视图（零断言）——裁决锚点：
// PF-C 详设 §1.2 逐槽排空 + PF-B 详设 §4 线程动态注册（未注册槽为运行常态，
// PF-C 全槽扫描必须按空态处理）；真非法索引（≥ 槽容量）DEBUG 断言。
[[nodiscard]] DrainView SlotDrainOpen(core::u32 slotIndex);

// [Profiler] 逐记录弹出（trivially copyable 值语义）；空 → 空可选值；
// view 关闭前不得再开同槽。
[[nodiscard]] std::optional<Record> SlotDrainPop(DrainView& view);

// [Profiler] 关闭消费视图（同槽重入禁止）。
void SlotDrainClose(DrainView& view);

// [Profiler] 计数器表读侧排空（读后清零，exchange 语义）；单飞行由采样线程序列
// 保证（全模块唯一排空执行面 = 采样线程，PF-ARB-2 方案 B）；返回实际写出的条目
// 数（调用方契约：out 容量 ≥ 计数器表容量，排空窗口外增量落入下一帧——计数守恒）。
core::u32 CounterTableDrain(std::span<CounterEntry> out);

// [Any] 单调计数读（FrameStats.droppedSamples 字段数据源——单一真值源，详设 §2.3）。
[[nodiscard]] core::u64 DroppedSamplesRead(core::u32 slotIndex);

}  // namespace engine::profiler
