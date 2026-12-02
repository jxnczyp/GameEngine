// =============================================================================
// Profiler/PF-F 叶子：导出链（export_chain）
// 详设路径：docs/profiler/export_chain_detailed_design.md（v1.0，评审通过+冻结
//           落卷 2026-11-29，归档 MODULE2-LEAF-RELEASE.md）
// 契约锚点：profiler 模块详设 v1.3 §2.4 全部/§4.3 全部/§4.4 关停期导出收口段/
//           §5 导出链失败三行/§6 压测导出全链行/§7 序列化全部；split_L1.md §3
//           PF-F 行；global_deps.md v1.4（profiler: [core] 唯一权威出边；
//           Profiler→Asset 禁边不可借用）；宪法 v1.8（DEP-R01/R03/R09/R11/R12 ·
//           THR-R01/R03/R04/R08 · MEM-R01/R05/R08 · API-R01/R04 · MemTag v1.2
//           Tag=Profiler，PF-ARB-1 方案 A）。
// 已内化决议：PF-ARB-1=A（Tag=Profiler，组装缓冲记账本叶执行）/ PF-ARB-2=B
//             （组装段执行面 = [Profiler] 采样线程同面移交，本叶零线程符号）/
//             PF-ARB-9=②（导出落盘经 Core §2.9 统一 IO 投递通道——投递执行归
//             通道载体，本叶零 FileSystem/WriteFileBlocking 直接调用）。
// 层内边集：{PF-F→PF-A, PF-F→PF-C} 单向（PF-B/PF-D/PF-E 实现符号禁引用）。
// 边界（详设 §1.4）：零磁盘写入本体/零快照数据本体/零线程创建/零 sink 扩展/
//             运行期堆分配零出现（组装缓冲 = 采样线程预分配面，静态存储承载）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "core/eventbus.hpp"
#include "core/platform.hpp"
#include "profiler/prof_macros_contracts.hpp"

#include <span>
#include <string_view>

namespace engine::profiler {

// ---- internal 值类型（详设 §2 ABI 稳定标记 = internal）----------------------

// 单调截止时间：绝对单调秒（core::NowSeconds 基；THR-R08 关停共享 5 秒截止口径，
// App/PF-E 以 NowSeconds()+5.0 设置）。冻结详设 §2 签名承载类型；上游公开头暂无
// 既有定义，本叶值定义承载（偏差注记见交付报告）。
struct MonotonicDeadline {
    double seconds = 0.0;
};

// 组装载荷（internal）：BinaryV1 字节流只读视图（指向本叶采样线程预分配组装缓冲，
// Tag=Profiler——split_L1 PF-F 权威口径）。ok=false = 无待决请求（空转）或组装段
// 失败（失败时 0x0010_0001 终态事件已由本叶发布）——调用方跳过投递段。
struct AssembledPayload {
    std::span<const core::u8> bytes;
    bool ok = false;
};

// 投递回执票据（internal；Core §2.9 统一 IO 投递通道返回，值语义；回执即终态
// 用毕失效——禁止缓存跨单飞行周期，详设 §3 指针/引用约束）。
using ReceiptHandle = core::IoSubmitToken;

// 文本摘要类别（internal 诊断产物，非兼容承诺接口——详设 §7 Core §7 打点缓冲
// 同口径）。
enum class SummaryKind : core::u8 { Tree, Csv };

// 文本摘要（internal）：视图指向本叶预分配文本缓冲，至下一次本调用前有效。
struct TextSummary {
    std::string_view text;
    bool ok = false;
};

// 关停收口结果（详设 §2）：已确认收口按结果区分；截止时间内未确认 = Unconfirmed。
enum class ExportShutdownOutcome : core::u8 { Completed, FailedSettled, Unconfirmed };

// ── 触发面（跨模块公开 API；裁剪态调用形态 PROF_GUARDED_EXPR(ExportProfile(...),
//    Result<void>{})——裁剪态无导出、无终态事件，详设 §2.4 逐字）────────────────

// [Game] 导出触发（单飞行约束自此生效，覆盖组装至投递回执全链）：并发导出请求 →
// 0x0010_0004（直接失败返回，不排队）；关断态请求 → 0x0010_0002（组装/投递链零
// 启动，可 SetEnabled(true) 后重试）。内部两段异步链（PF-ARB-9 方案②落定终态
// 口径）：① 组装段（执行面 = [Profiler] 采样线程，经 PF-E 驱动）→ ② 投递落盘段
// （经 Core §2.9 统一 IO 投递通道，投递执行归通道载体）；API-R04 显式终态：落盘
// 回执 → ProfileExportFinished 事件（终态覆盖 ①+② 全链；DEP-R09 同口径）。
[[nodiscard]] core::Result<void> ExportProfile(std::string_view path, ExportFormat format);

// ── 组装段（模块内消费面；PF-E 采样线程驱动调用）──────────────────────────────

// [Profiler]（PF-ARB-2 方案 B 同面移交）消费 ExportProfile 触发的待决请求并组装
// §7 BinaryV1 字节流：读 PF-C front 快照（引用计数持权，PFF-T2=A 单次持权一次
// 组装——同一交换点版本一致快照）+ RegistrySnapshot + HistoryWindow → 头段/注册
// 表段/逐帧记录段/统计摘要段；零落盘（投递执行不归本模块线程，合规不变）。无待决
// 请求 → 空载荷（ok=false，空转非错误）。
[[nodiscard]] AssembledPayload ExportAssemble();

// ── 投递落盘段（模块内消费面；组装段产出后调用）────────────────────────────────

// [Profiler]（投递发起面）组装产物投递 Core §2.9 统一 IO 投递通道（投递发起失败
// 如队列满载 → 0x0010_0001 终态事件 + 无效票据）；投递执行归通道载体——本叶与
// 采样线程/Game 均零 FileSystem/WriteFileBlocking 调用；回执句柄异步返回。
// path = 本叶 pending 请求目标路径（模块内驱动序由调用方透传，投递以本参数为准）。
[[nodiscard]] ReceiptHandle ExportSubmitToChannel(AssembledPayload payload, std::string_view path);

// [Profiler]（回执消费面）回执到达（终态）→ ProfileExportFinished { ok; path; code }
// 经 Core §2.8 事件总线单向发布（API-R04 显式终态覆盖 ①+② 全链；DEP-R09 同口径）；
// 回执失败 → 0x0010_0001 + ok=false；Pending（含取消请求已发出未停止——PF-F(4A)
// 回执契约）→ 非终态返回，单飞行保持。
void ExportFinalize(ReceiptHandle receipt);

// ── 关停期最终导出执行体（模块内消费面；PF-E 关停序调用，4A 收口）──────────────

// [Profiler]（join 有界超时前收口——THR-R08/R09 序列）autoExportOnShutdown 执行体：
// 拒收新外部请求后驱动在飞链至终态（确认组装已退出 + 全部已接单 IO 票据终态）；
// 取消请求、单飞行标志与 Pending 回执均不计为完成；已确认收口按结果区分
// Completed / FailedSettled 并清位（单飞行标志泄漏关停清位兜底，Err 登记见日志）；
// 截止时间内未确认收口返回 Unconfirmed（App §4.5 终止进程；通道侧原子写保证目标
// 文件完整，进程终止可能留下临时文件）。
[[nodiscard]] ExportShutdownOutcome ExportExecuteForShutdown(MonotonicDeadline deadline);

// ── 文本摘要（internal 诊断产物；非兼容承诺接口——详设 §7）────────────────────

// [Profiler] 树形/CSV 渲染（组装缓冲同面，零落盘；扁平登记序渲染——树还原归解析
// 侧，详设 §7 注册表登记序稳定口径）；空态渲染合法。
[[nodiscard]] TextSummary TextSummaryRender(SummaryKind kind);

// ---- internal（非对外契约面；PF-E 装配期注入接缝，PF-A detail::BindZoneRegisterBody
// ---- 同构先例——本叶无独立初始化（详设 §4），[Game] 装配契约面经接缝承接）------
namespace detail {

// [Game]（PF-E Init 装配期）终态事件 id 注入（PF-E RegisterEvent 后调用；幂等覆盖；
// 未注入期间终态事件丢弃 + Error 日志，不崩溃）。
void BindExportFinishedEvent(core::EventId id) noexcept;

// [Game]（PF-E Init 装配期）会话元数据注入（BinaryV1 头段容量配置；采样线程启动后
// 只读；幂等覆盖）。
void BindExportSessionInfo(core::u32 frameRecordCapacity, core::u32 zoneTableCapacity,
                           core::u32 threadSlotCapacity, core::u32 historyFrames) noexcept;

} // namespace detail

} // namespace engine::profiler
