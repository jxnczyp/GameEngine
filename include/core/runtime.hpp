// =============================================================================
// Core/runtime 叶子：L1-10 生命周期骨架（Core 编排唯一落点）
//   Core::Init(EngineConfig)/Shutdown（各子系统启动/关停序列）+
//   BeginFrame/EndFrame（S0 事件派发调用点、timeScale 更新、Game 线程
//   FrameArena.Reset 触发、打点缓冲换页触发）+ FrameTime 产出 +
//   公共边界 catch-all（四大入口最小口径，RT-4 已放行 A）+
//   单帧 ≤1000 事件告警（自 eventbus 上移，防 eventbus→diag 成环）
// 详设路径：docs/core/runtime_detailed_design.md（v1.2，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2 对外 API 契约 / §3 数据模型 / §4.1~§4.4 时序 /
//           §5 失败表 / §6 帧预算切分表 / §9 RT-1~RT-6；
//           rules/engine_rules.yaml（THR-R01 线程标注 / THR-R09 Core 段 /
//           API-R04 / DEP-R01 Core→* banned）
// 依赖（split §3 拓扑序末位，全 Core 唯一广依赖叶）：模块内全部 9 叶
//       （base_types/memory/containers/chan/eventbus/binser/platform/diag/jobs，
//       允许且单向）；外部仅 C++ 标准库；禁止任何其他引擎模块（含 Profiler）。
// 冻结面：FrameTime 布局 v1-frozen；EngineConfig 字段 v1-evolving（只增）；
//         唯一 Fatal 路径 = Core::Init 基础设施不可用（split 特化禁令，禁止
//         引入第二个 Fatal 路径）；catch-all 仅四大入口（RT-4 已放行 A 口径）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "core/memory.hpp"

#include <type_traits>

namespace engine::core {

// ---- 详设计法浮点别名（本叶首定义；全仓无冲突定义，簇级编译验证兜底）--------
using f32 = float;
using f64 = double;

// ---- §2 EngineConfig 字段组：ArenaSizes（v1-evolving 只增）-------------------
// 各线程 FrameArena 容量配额（详设 §2「ArenaSizes arenaSizes // 各线程容量」）。
// v1 落位 = Game 线程容量（本叶于 Init 期按此创建 Game 线程 Arena，§4.2「本叶仅
// 编排 Game 线程项」）；worker 线程本地 Arena 由 jobs 叶内部按 §4.1 自管（容量
// 为其 internal 参数），后续如需按线程配置经 v1-evolving 只增通道扩展字段。
struct ArenaSizes {
    u64 gameThreadBytes = u64{1} << 20; // Game 线程 FrameArena 容量（默认 1MB）
};

// ---- §2 EngineConfig（C-ARB-6 配额声明宿主；字段 v1-evolving 只增）------------
// 纯值 POD（无指针、无回调——详设 §3：禁止携带回调，避免装配期反转依赖）；
// Init 后由本叶持有副本。
struct EngineConfig {
    u32 workerCount = 1;    // Job worker 数（含主线程逻辑参与位；越界由 jobs 叶
                            // 钳位 [1,16]，详设 §8 边界用例）；1 = 零额外 worker
    ArenaSizes arenaSizes;  // 各线程 FrameArena 容量
    LogLevel logLevel = LogLevel::Info;   // base_types 日志后端最低级别
    AllocProfile allocProfile;            // memory 叶 GeneralHeap 装配参数（含 16MB
                                          // 应急分区预扣固化，MEM-3 已放行口径）
    u32 ioThreadQuota = 0;  // IO 线程配额（C-ARB-6：资源模块自建 IO 线程时读取，
                            // Core 不感知下游模块——本叶仅透传存储，见 IoThreadQuota()）
};

// ---- §2 FrameTime（v1-frozen 布局；详设 §2/§3）--------------------------------
// deltaSeconds = unscaledDelta * timeScale；elapsedTime 为未缩放累计（单调）。
struct FrameTime {
    u64 frameIndex = 0;       // 帧序号（自 1 起，逐帧递增——详设 §8 单调性用例）
    f64 deltaSeconds = 0.0;   // 本帧缩放后时长（秒）
    f64 unscaledDelta = 0.0;  // 本帧未缩放时长（秒）
    f32 timeScale = 1.0f;     // 当前时间缩放系数（SetTimeScale 更新）
    f64 elapsedTime = 0.0;    // 未缩放累计时长（秒，单调不减）
};
static_assert(std::is_trivially_copyable_v<FrameTime>,
              "FrameTime 须 trivially copyable（v1-frozen 值类型布局，详设 §3）");

// ---- §2/§5 单帧事件告警阈值（固定 1000——RT-2 未落定，取详设父口径 A）---------
inline constexpr u32 kMaxEventsPerFrame = 1000;

// ---- §2 生命周期四大入口（公共边界 catch-all 唯四拦截点，RT-4 已放行 A）--------
// 线程：Init/Shutdown [Game，THR-R09 Core 段]；BeginFrame/EndFrame [Game]。
namespace Core {

// [Game，装配期] 各子系统启动序列编排（详设 §4.1）：
//   base_types 日志就绪 → memory GeneralHeap（应急预扣固化）→ diag 储备登记 +
//   CrashReporterInstall（两叶时序契约：先于 jobs，覆盖 worker 崩溃）→ platform
//   Paths 惰性预热（时钟无状态）→ eventbus 注册表清空 → jobs JobInit（最后）。
// 返回 Result<void>：任一子系统失败 = 基础设施不可用（唯一 Fatal 路径的归因
// 载体——Err 返回 App 直接退出，详设 §5）；已启动子系统逆序回滚（RT-5 未落定，
// 取候选 A 逆序全量回滚口径）。重复 Init：DEBUG 断言 + Err（幂等安全）。
// 异常构建：未知异常逃逸 → Fatal 日志 → 崩溃报告（diag SIGABRT 管线承接）；
// -fno-exceptions 平台以错误码路径编译（C-ARB-3，try/catch 段编译期剔除）。
[[nodiscard]] Result<void> Init(const EngineConfig& config);

// [Game，THR-R09 Core 段] 关停序列编排（详设 §4.3）：
//   jobs 两段有界 join（5s+2s，join 失败 → ProcessTerminate(3) 不返回）→
//   eventbus 拒绝新订阅/清空 → Game 线程 Arena Reset+Shutdown → diag
//   CrashReporterShutdown（须在 heap 销毁前：打点缓冲经 MemFree 归还）→
//   memory 分配器自检（MemTag 残留 Error 日志，不阻塞退出）+ heap 销毁 →
//   base_types 日志 flush。
// 幂等：未 Init/已关停调用 = Warn + 直接返回（详设 §5）。
void Shutdown() noexcept;

// [Game] 帧起点（详设 §4.2）：[S0] DispatchPending() 派发上一帧累积跨线程
// Publish（eventbus 语义），返回计数 > kMaxEventsPerFrame → 单帧事件告警
// （Warn；性能面板信号无 Core 内消费方——DEP-R01，面板消费在下游模块）→
// 更新 timeScale/delta → 返回 FrameTime 供 App 与各模块。
// 未 Init 调用：DEBUG 断言（RELEASE 未定义，详设 §5）。
[[nodiscard]] FrameTime BeginFrame();

// [Game] 帧末编排点（详设 §4.2）：Game 线程 FrameArena.Reset()（O(1)+O(溢出项)，
// 溢出回收失败经 memory 叶 Error 日志，不阻断帧推进）→ diag 打点缓冲换页触发 +
// 溢出统计轮询打点（ZonesEndFramePageFlip/DiagPollOverflowStats）。
// 未 Init 调用：DEBUG 断言（RELEASE 未定义，详设 §5）。
void EndFrame() noexcept;

// ---- v1-evolving 只增成员（详设 §2 ABI 档位口径；不触碰冻结语义）--------------

// [Game] timeScale 更新（详设 §4.2「更新 timeScale/delta」的更新入口；§8
// 「timeScale 更新生效」用例载体）。负值 DEBUG 断言并钳位 0。
void SetTimeScale(f32 scale) noexcept;

// [Any] 当前 timeScale（FrameTime.timeScale 的同源读面）。
[[nodiscard]] f32 TimeScale() noexcept;

// [Any] C-ARB-6 配额透传读取（资源模块自建 IO 线程时读取；Core 不感知下游）。
[[nodiscard]] u32 IoThreadQuota() noexcept;

// [Any] 生命周期状态查询（Init 后 true，Shutdown 后 false；§3 全局生命周期
// 状态「Init 前所有 Core 子系统不可用」的可观测面）。
[[nodiscard]] bool IsInitialized() noexcept;

} // namespace Core

} // namespace engine::core
