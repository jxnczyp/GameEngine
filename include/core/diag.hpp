// =============================================================================
// Core/diag 叶子：L1-7 诊断（崩溃隔离 CrashReporter[internal] + CPU 打点）
// 详设路径：docs/core/diag_detailed_design.md（v1.1，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2.1 CPU 打点（v1-frozen，父 §2.12）/ §2.2 CrashReporter 组
//           （internal，非公共 API）/ §3 数据模型与所有权 / §4 关键时序 /
//           §5 失败表；rules/engine_rules.yaml（THR-R01 线程标注 / MEM-R01
//           容器绑定引擎 allocator / DEP-R01 禁 Profiler 及其他引擎模块 /
//           拓扑序禁 jobs/runtime）
// 上游依赖：base_types（MemTag/Log，详设 §1.3）；memory（ReserveEmergency——
//           白名单消费者登记于 memory 详设 §2 / MemQueryStats /
//           QueryArenaOverflowStats / kMemTagCount）；platform（CpuTick/
//           CpuTickToSeconds）；eventbus（EventQueueSnapshot——diag 专用
//           internal 访问器，白名单登记；单向 diag→eventbus，禁止反向）。
// 边界（详设 §1.2）：不消费打点数据（仅只读面，消费连接由 Profiler 侧建立）；
//           minidump 通道不暴露公共 API（CrashReporter 全组 internal）；不做
//           日志/断言后端（base_types 叶职责）。
// 权衡注记（详设 §9，均未落定 → 实现取候选口径）：
//           DG-1 minidump 格式 → 自有简化文本格式 internal（候选 B 口径，不登记
//               schemaId，详设 §7）；DG-2 打点缓冲策略 → 每线程分页 + 换页归并
//               （候选 B 口径）；DG-3 事件快照上限 → 访问器全量、报告按应急储备
//               池容量截断（候选 B 口径）；DG-4 导出通道 → 内存只读访问器
//               ReadZones（候选 A 口径，Profiler 侧拉取）。
// MEM-3/DG-5 已放行口径：应急储备分区由 memory 叶于 GeneralHeapInit 期预扣固化，
//           崩溃信号上下文 ReserveEmergency = O(1) 划拨零分配零锁（异步信号安全）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"

#include <string_view>

namespace engine::core {

// ---- §2.1 CPU 打点（v1-frozen，父 §2.12）------------------------------------

inline constexpr u32 kZoneMaxDepth = 32;  // 嵌套深度上限（详设 §2.1/§6）

// [Any] Zone 入栈：嵌套深度上限 32，开销 <100ns（线程本地零原子，详设 §6 热点）。
// 缓冲经 engine allocator（Tag=Temp，详设 §3）；分配失败该线程打点禁用 + Warn
// （Zone 变 no-op，详设 §5 降级口径）。
void BeginZone(std::string_view name) noexcept;

// [Any] Zone 出栈：与同线程最近一次 BeginZone 配对；未配对调用为 no-op。
void EndZone() noexcept;

// [Any] 计数器式打点（DrawCall 等）：按 delta 累计，非区间记录。
void ZoneCounter(std::string_view name, u64 delta) noexcept;

// Zone 记录 POD（详设 §3：name 偏移 + tick 对）。
struct ZoneRecord {
  u32 nameOffset = 0;   // 名字池逻辑偏移（指向快照名字池 / 崩溃报告名字池分块）
  u32 nameLength = 0;
  u32 threadIndex = 0;  // 产出线程（注册链序号，诊断归属）
  u32 reserved = 0;     // 对齐填充（保持 POD 平铺布局）
  u64 beginTick = 0;    // 区间起点（platform::CpuTick，steady 纳秒计）
  u64 endTick = 0;      // 区间终点；0 = 未闭合（读侧可见的滞后回填容许，诊断口径）
  u64 delta = 0;        // 计数器式记录增量（kind==1）
  u8 kind = 0;          // 0=Zone 区间 / 1=Counter 增量
};

// 只读快照视图（ReadZones 返回值；Profiler 数据源，详设 §2.1）。
// 生命周期契约（详设 §3 指针/引用约束）：视图指向 diag 持有的暂存区，仅在下一
// 次 ReadZones 之前有效——禁止调用方缓存跨换页周期（换页使视图失效，契约文档化）；
// 快照为值拷贝聚合，无内部指针逃逸。
struct ZoneSnapshotView {
  const ZoneRecord* records = nullptr;
  u64 recordCount = 0;
  const char* namePool = nullptr;  // 名字池字节（[u32 len][bytes] 登记序列）
  u64 namePoolBytes = 0;
};

// [Any] 只读快照访问器（详设 §2.1）：Profiler 侧建立消费连接（DEP-R01，Core 禁止
// 调用 Profiler）；聚合单项缺失返回空视图（详设 §5 降级口径）。
[[nodiscard]] ZoneSnapshotView ReadZones() noexcept;

// RAII 便捷宏（详设 §2.1：标注设施，非实现细节）。
namespace detail {

class ZoneGuard {
public:
  explicit ZoneGuard(std::string_view name) noexcept { BeginZone(name); }
  ~ZoneGuard() noexcept { EndZone(); }
  ZoneGuard(const ZoneGuard&) = delete;
  ZoneGuard& operator=(const ZoneGuard&) = delete;
};

} // namespace detail

#define KESTREL_DIAG_CAT2_INNER(a, b) a##b
#define KESTREL_DIAG_CAT2(a, b) KESTREL_DIAG_CAT2_INNER(a, b)
#define ZoneScoped(name)                                                                             \
  ::engine::core::detail::ZoneGuard KESTREL_DIAG_CAT2(kZoneScopedGuard_, __LINE__)(name)

// ---- internal（非公开契约面，runtime 编排调用；详设 §2.2 CrashReporter 组）----

// [Game，Init 装配期] diag 侧应急储备登记（详设 §4：配额票据登记，无运行时分配
// 动作）；时序 = memory::GeneralHeapInit（预扣固化分区）之后、CrashReporterInstall
// 之前。
void CrashReserveRegister() noexcept;

// [Game，Init 装配期] 信号处理器注册（SIGSEGV/BUS/ABRT/FPE，详设 §2.2）。
// 两叶接口时序契约（memory↔diag，DG-5+MEM-3 已放行）：须在 memory::GeneralHeapInit
// （应急分区预扣固化）与本叶储备登记之后、jobs 启动之前——安装后信号上下文调用
// ReserveEmergency = O(1) 划拨零分配。SIGABRT 承接 base_types Verify/KASSERT 终止
// 路径（详设 §1.1，零反向边）。幂等：重复安装为 no-op。
void CrashReporterInstall() noexcept;

// [Game，关停期] 卸载处理器（恢复安装前处置）+ 打点缓冲统一回收（详设 §4 销毁
// 时序；runtime 编排须先行 join 全部线程）。幂等。
void CrashReporterShutdown() noexcept;

// [Game，EndFrame 编排点] 打点缓冲换页触发（详设 §4 每帧更新：runtime 编排调用
// 本叶原语）；各属主线程于下次写入前自行封存（无跨线程同步，DG-2 候选 B 口径）。
void ZonesEndFramePageFlip() noexcept;

// [Game] 溢出统计轮询并入 ZoneCounter 流（详设 §4 异步段：memory::
// QueryArenaOverflowStats 累计值 → 增量打点，供性能面板；消费方在下游模块，
// 经 ReadZones 只读面输出）。
void DiagPollOverflowStats() noexcept;

} // namespace engine::core
