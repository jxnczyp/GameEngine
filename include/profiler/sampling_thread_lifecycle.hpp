// =============================================================================
// Profiler/PF-E 叶子：采样线程与模块生命周期（sampling_thread_lifecycle）
// 详设路径：docs/profiler/sampling_thread_lifecycle_detailed_design.md（v1.1，
//           评审通过+冻结落卷 2026-11-29，归档 MODULE2-LEAF-RELEASE.md）
// 契约锚点：profiler 模块详设 v1.3 §2.1 全部/§4.1/§4.2（帧界通知/移交与采样线程
//           驱动段）/§4.4（THR-R09 Profiler 段展开）/§5（采样线程异常退出行）/
//           §6（聚合预算行与 [Game] 帧末微秒级口径）；split_L1.md §3 PF-E 行；
//           global_deps.md v1.4（profiler: [core] 唯一权威出边）；
//           宪法 v1.8（DEP-R01/R03/R11 · THR-R01/R03/R06/R08/R09 · MEM-R01/R05
//           · API-R01/R02/R04 · MemTag v1.2 Tag=Profiler）。
// 已内化决议：PF-ARB-1=A（MemTag=Profiler，本叶 = 预分配编排点 + 核账执行点）/
//             PF-ARB-2=B（[Profiler] 专属采样线程——全模块唯一 std::thread/
//             线程创建符号面落位本叶；创建权 = 宪法 v1.5 Core 线程创建权白名单
//             成员；帧末聚合职责移入采样线程；关停 join 归本叶）/ PF-ARB-9=②
//             （最终导出经 PF-F 走 Core §2.9 统一 IO 投递通道，零落盘直接调用）。
// 上游依赖：PF-A（prof_macros_contracts——门控写点 GateFlip/守卫形态/ProfilerConfig
//           值类型/0x0010 错误码段）；PF-B（collection——CollectPrealloc/
//           CollectResidueStats）；PF-C（aggregation_snapshot——AggPrealloc/
//           AggResidueStats/SwapPointExecute）；PF-F（export_chain——组装段/
//           关停最终导出执行体）；模块级 Core（base_types——Result/Log；
//           platform——CpuTick 有界时钟）。
// 边界（详设 §1.4）：聚合/快照数据逻辑本体（PF-C，本叶只驱动）/打点记录写入
//           （PF-B）/查询面（PF-D，层内边集无 PF-E→PF-D）/导出组装与投递实现
//           （PF-F，本叶只编排触发）/业务模块一切符号（DEP-R01）/除采样线程外
//           任何线程创建（结构性禁令）/FileSystem/WriteFileBlocking 直接调用
//           （PF-ARB-9 方案②）/事件总线直发/运行期堆分配（MEM-R05，仅 Init 期
//           预分配 Tag=Profiler）/平台条件编译（DEP-R03）。
// 线程约束（THR-R01）：Init/Shutdown/BeginFrameSample/EndFrameSample [Game]；
//           SetEnabled/IsEnabled [Any]；采样线程 [Profiler] 常驻单飞行。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "profiler/prof_macros_contracts.hpp"  // ProfilerConfig/守卫形态（PF-A 唯一跨模块契约头）

#include <string_view>

namespace engine::profiler {

// ---- 会话控制（跨模块公开 API；v1-frozen 签名——详设 §2.7 总表）----------------

// [Game]（App 装配序位 = Core::Init 之后、各业务模块 Init 之前——RegisterZone
// 前置依赖；装配位回填 = PF-ARB-4 文档工单，本叶不自行改 App 详设）。Init 期
// 一次性预分配编排：CollectPrealloc（PF-B）+ AggPrealloc（PF-C），记账
// Tag=Profiler（PF-ARB-1 方案 A 执行点），PreallocLedger 登记；[Profiler] 采样
// 线程启动（PF-ARB-2 方案 B，创建权 = 宪法 v1.5 白名单成员）；默认进入关断态
// （enabledOnStart 默认 false——出厂零开销口径）；预算 <10ms（纯预分配，无 IO
// 无依赖加载）。budgets 源 span 不保留（值拷贝转交——R2 P2-4 契约的编排侧保证）；
// 预算注入失败（空表）不失败——仅关断预警比对（降级 §5）。失败（预分配 OOM/
// 线程启动失败）→ Result 错误返回（Core 通用段）。裁剪态调用形态：
// PROF_GUARDED_EXPR(Init(cfg), Result<void>{})——App 侧守卫（详设 §4.1 落名）。
[[nodiscard]] core::Result<void> Init(const ProfilerConfig& cfg);

// [Game]（THR-R09 顺序内 Profiler 段——§4.4，含 [Profiler] 采样线程关停序联动
// ——PF-ARB-2 方案 B 落定项）。按 §4.4 先确认现有及最终导出收口，再有界 join
// 采样线程并释放收集结构（CollectResidueStats + AggResidueStats 对账，非零残留
// = Error 日志——MemTag Tag=Profiler 核账执行点）。裁剪态调用形态：
// PROF_GUARDED(Shutdown()) 空展开。
void Shutdown();

// [Any] 原子开关 = 运行态零开销关断执行点；本叶 = 门控字写侧执行点（PF-A
// GateFlip 原子翻转，写权限唯一面）。false 时聚合路径跳过（PF-A 三态②）；
// SetEnabled(true) 重启聚合无状态重建（关断期收集零输入，重启即从下一交换点
// 恢复——§5，无残留口径）。裁剪态调用形态：PROF_GUARDED(SetEnabled(b)) 空展开。
void SetEnabled(bool enabled);

// [Any] 原子读（门控镜像读面）。裁剪态调用形态：PROF_GUARDED_EXPR(IsEnabled(),
// false)——替身 false 保持调用点分支结构合法（§8 合规用例）。
[[nodiscard]] bool IsEnabled();

// [Game]（App 于 Core BeginFrame 之后调用——详设 §4.2）帧界开测；仅登记
// SessionState.lastFrameIndex（[Game] 单线程写），零门控读、微秒级。
// 裁剪态调用形态：PROF_GUARDED(BeginFrameSample(i)) 空展开。
void BeginFrameSample(core::u32 frameIndex);

// [Game]（App 于 Core EndFrame 之前调用；内部隐式 PROF_FRAME_MARK）帧界收口
// 触发点。[Game] 侧仅执行帧界通知与移交（微秒级，聚合不再占用 [Game] 帧尾），
// 聚合/快照构建/历史推进实际执行移入 [Profiler] 采样线程（PF-C
// SwapPointExecute——PF-ARB-2 方案 B 落定）。移交/消费节拍对齐策略 internal
// （PFE-T2=A：原子帧序号标志 + 采样线程轮询，零 syscall）。关断态下本叶帧界
// 通知仍执行（[Game] 微秒级）但采样线程交换点空转（PF-C §5 联动）。裁剪态
// 调用形态：PROF_GUARDED(EndFrameSample()) 空展开。
void EndFrameSample();

// ---- 采样线程本体（internal；全模块唯一线程创建符号面——THR-R06 allowed_dirs
//      src/profiler/ 单条目登记 ProfilerSamplerThread，PF-ARB-2 方案 B）--------

// [Profiler] 常驻主循环（空闲态自旋/挂起策略 internal——PFE-T1=A 混合）；驱动
// PF-C SwapPointExecute（帧界通知到达时）与 PF-F 组装段（导出请求到达时——
// §4.3 编排触发面）；存活标志自维护（异常检出供数——§5）。
void SamplerThreadMain();

// [Any] 原子存活标志读（异常检出路径供数——详设 §5：检出 + 有界 join 回收，
// 不依赖 join 阻塞检出）。
// 探针生命周期语义（internal 实现注记——返修 #2 逐条登记）：
//   Init 成功路径 → true（线程创建前置位基线，release；std::thread 构造建立
//     happens-before——Init 返回后即读得 true，无「返回→线程入口」假阴性窗口；
//     线程入口幂等重置）；
//   会话常驻期 → true（线程自维护；单会话内恒真——§6 长跑口径）；
//   Shutdown 返回 → false（termination 侧显式复位，release——「Shutdown 返回后
//     探针仍 true」不可发生；含 join 超时 detach 路径，线程自身退出写幂等）；
//   采样线程异常退出检出（EndFrameSample 检出路径 + 有界 join 回收）→ false
//     （回收完成即显式复位，不依赖崩溃线程自写）；
//   Shutdown join 超时 detach 期间 → 保持 true（线程实际仍存活；失败态由 Err
//     上报承接，进程级终止兜底归 App §4.5）。
//   会话代际守卫：陈旧线程（join 超时 detach 后新会话重启装配）退出时因代际
//     不匹配跳过状态写回，不产生新会话探针假阴性。
[[nodiscard]] bool SamplerThreadHealthProbe();

// ---- 模块内消费面（internal；详设 §4.3 导出编排触发接缝）------------------------
namespace detail {

// [Game]（PF-F ExportProfile 触发面通知接缝——§4.3「采样线程收到组装请求」的
// 编排触发承载面）：路径值拷贝入固定缓冲（零堆分配，MEM-R05）并置组装请求
// 标志（单飞行覆盖面见 PF-F）；关停期调用 = 拒收外部导出（§4.4，Warn 日志）。
void RequestExportAssemble(std::string_view path) noexcept;

} // namespace detail

} // namespace engine::profiler
