// =============================================================================
// Core/jobs 叶子：L1-6 任务系统（Submit/Wait/WaitAll/fork-join/watchdog/关停）
// 详设路径：docs/core/jobs_detailed_design.md（v1.2，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2 对外 API 契约 / §3 数据模型与所有权 / §4.1~§4.4 时序 /
//           §5 失败表 / §9 JB-1~JB-6；rules/engine_rules.yaml（THR-R01 线程
//           标注 / THR-R06 线程创建白名单 src/core/jobs/ / THR-R08 Wait
//           timeout_ms 必填·关停有界 join / MEM-R01 allocator 绑定 / C-ARB-1
//           无完成回调契约 / JB-6 异常支持范围 = 错误码通道）
// 上游依赖（单向）：chan 叶（MPSCQueue/SPSCQueue 任务队列承载，§3）、
//           memory 叶（MemAlloc/MemFree/FrameArena，Tag=Temp 记账）、
//           base_types 叶（Handle 族 / ErrorCode / Log / KASSERT）、
//           platform 叶（NowSeconds 单调时钟 watchdog 计时；ProcessTerminate
//           关停第二段 join 失败兜底，§4.4 v1.2）；除此之外仅 C++ 标准库。
// 冻结面：Submit/Wait 语义 v1-frozen、API 扩展 v1-evolving（父 §2.12）；
//         无完成回调接口（C-ARB-1 放行落点——结果传递一律经依赖句柄链）；
//         Wait timeout_ms 必填无默认值（THR-R08 禁无界等待，唯一归属本叶）。
// 拆分豁免叶：预估 ≈520 业务 C++ 行，豁免登记条款见详设 §0（本文件+实现文件
//         合计实测行数对账随实现交付报告登记）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"

#include <cstddef>
#include <functional>
#include <span>
#include <string_view>

namespace engine::core {

// ---- §2 JobQueue（v1-frozen）------------------------------------------------
// Parallel: 帧内短任务; Background: 后台长任务。与 RAHI GPU QueueType 同名异义，
// 故命名 JobQueue（详设 §2 注记）。
enum class JobQueue : u8 {
  Parallel,
  Background,
};

// ---- §2 JobHandle（v1-frozen；复用 base_types Handle 族口径，详设 §2/§3）-----
// {u32 id; u32 gen} → Handle<JobHandleTag> 的 {index, generation} 映射
//（8 bytes / align 4 / trivially copyable / IsValid / Null 语义全部复用冻结实现，
// 不在本叶复刻句柄语义——base_types §2.1 冻结面）。
struct JobHandleTag;
using JobHandle = Handle<JobHandleTag>;

// ---- §2 错误码（v1-frozen；父 §2.2 通用段 0x0001）---------------------------
// Timeout/Cancelled/InternalFatal 三值由本详设 §2 登记（0x0001_0003/0004/0009）。
inline constexpr ErrorCode kJobsErrorTimeout = 0x00010003;       // Wait 超时（Job 继续运行不取消，§5）
inline constexpr ErrorCode kJobsErrorCancelled = 0x00010004;     // watchdog 强制打破/关停超时项标记（§4.3/§4.4）
inline constexpr ErrorCode kJobsErrorInternalFatal = 0x00010009; // Job 内失败标记（JB-6 已放行：错误码通道）

// ---- §2 JobContext（仅回调期间有效，返回即失效——详设 §2/§3）-----------------
// fork/join：Sub 提交子任务（深度上限 64，§5）；ShouldCancel：取消/关停信号查询。
struct JobDesc; // 前向声明（§2 定义于 Submit 面）
class JobContext {
public:
  // [回调线程内] 子任务 fork/join 提交；深度超 64 返回 Null 句柄（DEBUG 断言，§5）。
  [[nodiscard]] JobHandle Sub(const JobDesc& desc);

  // [回调线程内] 取消标志查询：watchdog 强制打破 / 关停取消广播 / 节点级取消。
  [[nodiscard]] bool ShouldCancel() const;

private:
  friend class JobSystemAccessor; // internal 装配（仅本叶实现文件构造）
  JobContext(void* sys, u32 node_index) noexcept;

  void* sys_ = nullptr;      // internal：调度器实例（detail::JobSystem，非公开契约）
  u32 node_index_ = 0;       // internal：回调所属节点池下标
};

// ---- §2 JobDesc（deps span 仅 Submit 调用期有效——值拷贝进节点，详设 §3）----
struct JobDesc {
  std::function<void(JobContext&)> fn;          // 回调签名收 JobContext&，禁止逃逸（§3）
  std::span<const JobHandle> deps{};            // 依赖句柄集（调用期有效，C-ARB-1 结果传递载体）
  JobQueue queue = JobQueue::Parallel;          // Parallel 帧内短任务 / Background 后台长任务
  std::string_view tag{};                       // 仅诊断用，不持久化（§3/§7）
};

// ---- §4.1/§4.4 生命周期原语（runtime Core::Init/Shutdown 编排调用）----------
// JobInit：创建 workerCount-1 个工作线程（THR-R06 白名单目录内）→ 每 worker
// 领取线程本地 FrameArena（惰性）→ watchdog 启动（platform::NowSeconds 计时）。
// workerCount=1 → 0 额外 worker（详设 §8 边界用例），任务在 Submit/完成链上内联执行。
// 重复 Init / 节点池分配失败 → Err（internal 占位段值，正式登记走父 §2.2
// guardian 闸门——memory 叶 GeneralHeapInit 先例）。
[[nodiscard]] Result<void> JobInit(u32 workerCount);

// JobShutdown：两段有界 join（§4.4 v1.2——detach 废止）。第一段等待全部活动
// Job（有界 5s）→ 超时项强制标记 Cancelled + 取消信号广播 → 第二段有界 join
// （2s）→ 全部 worker join 成功 = 退出唯一证明 → 返回 Ok；失败 → 记 Fatal
// 日志 → 进程级终止兜底 ProcessTerminate(3)（App §4.5 登记，不返回——worker
// 持有的队列/节点池/线程局部 Arena 全部交 OS 回收，永不销毁）。
[[nodiscard]] Result<void> JobShutdown();

// ---- §2 对外公开 API（Submit/Wait 语义 v1-frozen；线程约束见各注记）---------

// [Any] O(1)（摊还——节点池耗尽时触发一次有界清扫，§6 热点函数）。
// 关停中提交 → Null 句柄 + Warn（§5）；节点池耗尽/依赖登记溢出 → Null + Warn。
[[nodiscard]] JobHandle Submit(const JobDesc& desc);

// [Any] timeout_ms 必填（无默认值，THR-R08 禁无界等待冻结语义，唯一归属本叶）。
// 忙等上限 64µs 后转阻塞（§6）；超时返回 kJobsErrorTimeout，Job 继续运行
//（不取消，§5）；目标 Job 失败（JB-6 错误码通道落句柄状态）→ InternalFatal；
// 被取消 → Cancelled；句柄失效（已回收代际）→ Ok（已完成语义）。
[[nodiscard]] ErrorCode Wait(JobHandle handle, u32 timeout_ms);

// [Any] 逐句柄 Wait，共享同一绝对截止时间（timeout_ms 预算分摊）；Cancelled/
// InternalFatal 立即返回，Timeout 持续轮询至截止。
[[nodiscard]] ErrorCode WaitAll(std::span<const JobHandle> handles, u32 timeout_ms);

// [Any] 启动时确定（JobInit 入参原样返回；未初始化返回 0）。
[[nodiscard]] u32 WorkerCount();

// [Any] 当前线程是否为 worker 线程（Job 内嵌套 Wait 合法性检查用，§2）。
[[nodiscard]] bool IsInWorkerThread();

namespace detail {

// ---- JB-6 已放行口径：Job 内失败错误码通道载体（非完成回调，C-ARB-1 不受影响）
// 回调经本 internal 钩子置失败码 → 落 JobHandle 状态位 → Wait 返回
// InternalFatal（§2 错误码/§5 失败表；无异常对象跨边界，Job 边界无 try/catch
// 包边界——不抛不捕）。internal 装配面，非对外契约。
void JobSetFailed(JobContext& ctx, ErrorCode code) noexcept;

// internal：调度器实例（仅本叶实现文件可见完整定义；头内仅前置声明供
// JobContext 持有不透明指针——所有权归本叶，随 JobInit/JobShutdown 生命周期）。
struct JobSystem;

} // namespace detail

} // namespace engine::core
