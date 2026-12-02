// =============================================================================
// Scene S-4 场景切换事务（transition）· 契约头（transition.hpp）
// 详设路径：docs/scene/transition_detailed_design.md（v1.1，评审通过批次 2 叶子
//           评审 2026-11-28，已冻结落卷 2026-11-29）——逐条实现，不裁剪不改写。
// 契约锚点：父详设 docs/scene_module_detailed_design.md §2.2 全部、§2.5
//           （activeTransitions/lastTransitionCommitMs 数据来源侧）、§3（活跃
//           transition 上下文条目，MemTag=Scene）、§4.2/§4.3/§4.4（时序）、§5
//           （加载失败/OOM 行）、§6（Committing 预算行、状态机零堆分配）、§8
//           （事务类测试点）；docs/scene/split_L1.md §3 S-4 行（上下文唯一归属 +
//           事件唯一定义点）、§4 依赖子图（拓扑序第 6 位）、§5 特化禁令。
// 职责：场景切换事务唯一编排者：≤1 活跃 transition 上下文的状态机
//           （Idle/WaitingAssets/Committing/Done/Failed）、异步等待与每帧轮询、
//           单同步点原子提交（销旧 + 建新同一 CommandBuffer flush）、失败回滚
//           联动与事件发布。
// 上游依赖（单向）：模块内 S-2（InstantiateLevel/DestroyLevel 执行面——禁直调
//           S-1/S-3/S-5a/S-5b）；模块级 ECS（CommandBuffer/§4.3 事务级回滚）、
//           Asset（Load<T> 句柄解析/GetLoadState 查询——Warmup 状态只查不阻塞）、
//           Core（事件总线/Result）、Profiler（PROF_ZONE 提交耗时打点产生侧——
//           S-6-ARB-2 方案 B 后 Scene 模块内唯一打点产生侧）。禁止
//           Renderer/RAHI/Physics/Editor/App 一切符号（X08：提交中组件写入含
//           Renderer/Physics 注册组件 Payload，一律经 S-2 的 serializer 钩子路径）。
// 错误码：TransitionBusy=0x0008_0002（Scene 段）——唯一定义点 = scene_errors.h
//           （S-6 维护），本头为镜像常量（level_ops.hpp kErrorSceneMigratorMissing
//           先例），零私增编号；参数非法 → InvalidParam（Core 通用段 0x0001_0002
//           镜像，scene_hierarchy.h 先例——叶前缀名承载防同 TU 重定义）；
//           Guid 未登记 → NotFound（Asset 段 0x0005_0001 复用声明，非依赖，
//           level_ops.hpp kErrorSceneVersionMismatch 先例）。错误码不静默。
// 内存：状态机零堆分配（MEM-R05/X11 稳态路径）——活跃上下文为固定槽位预分配
//           （静态存储期，Tag=Scene 唯一归属 = S-ARB-5 已决议方案 A；稳态零堆
//           分配故无运行时记账点）。
// 线程（THR-R01）：StartTransition/CancelTransition/UpdateTransition [Game]；
//           GetTransitionState [Any]（原子读无撕裂——详设 §8 并发用例口径）。
// ABI 档位：状态机与三 API v1-frozen；TransitionDone/TransitionFailed 事件签名
//           v1-evolving（挂起冻结，随 Core C-ARB-5 升档不改拆分面）——
//           事件唯一定义点 = 本头。
// =============================================================================
#pragma once

#include "asset/asset.h"
#include "core/base_types.hpp"
#include "core/eventbus.hpp"
#include "scene/scene_errors.h" // TransitionBusy 唯一定义点（S-6 维护）——主会话直修：原本地
                                // inline constexpr 与 scene_errors.h 双定义，同 TU include 两头
                                // 即重定义错（facade 协调点 1 实锤），改承接式（scene.h 聚合先例）。

#include <string_view>
#include <type_traits>

namespace engine::scene {

// ---- 错误码（TransitionBusy = scene_errors.h 承接，见上方 include 注记）--------
// 已有活跃事务再 Start → TransitionBusy（唯一合法响应，不排队——详设 §2/§5）。
// 参数非法（空目标 Guid/spawnPoint 超容量/非 WaitingAssets 态取消）→ InvalidParam
//（Core 通用段 0x0001'0002 镜像，scene_hierarchy.h 先例；不占用 Scene 段编号）。
inline constexpr core::ErrorCode kErrorSceneTransitionInvalidParam = 0x0001'0002;
// Guid 未登记 → NotFound（Asset 段 0x0005'0001 复用声明，非依赖——Asset 详设
// §2.1 Load 面语义；level_ops.hpp 复用声明先例）。
inline constexpr core::ErrorCode kErrorSceneTransitionLevelNotFound = 0x0005'0001;

// =============================================================================
// §2 对外公开 API 契约（状态机与三 API v1-frozen，详设 §2）
// =============================================================================

// ---- SceneTransitionDesc（v1-frozen）-----------------------------------------
// outLevel：新关卡资源 Guid（Warmup 预热建议先行——调用方经 Asset Warmup 路径
//           提前预热；未预热时由本叶 Load 补启，异步等待承接）。
// spawnPoint：出生点标记名（可选——空视图 = 未提供）。标记格式 = S-5b schema 内
//           表示、消费契约 = Game 侧（S-4-ARB-5 跨叶联动，详设 §9）；本叶仅承载
//           事务上下文，不解析标记（特化禁令禁直调 S-1/S-5b）。
struct SceneTransitionDesc {
    asset::Guid outLevel{};        // 新关卡（Warmup 预热建议先行）
    std::string_view spawnPoint{}; // 出生点标记名（可选；空 = 未提供）
};

// ---- TransitionState（v1-frozen）--------------------------------------------
// 状态机（详设 §3）：Idle→WaitingAssets→Committing→Done；
// WaitingAssets→Failed/取消→Idle；Committing→Done/Failed→Idle；
// 状态迁移全部同步点内完成；Done/Failed 为单帧观测窗口（下一帧轮询回归 Idle）。
enum class TransitionState : core::u8 {
    Idle = 0,
    WaitingAssets,
    Committing,
    Done,
    Failed,
};

// ---- 事件（签名 v1-evolving，本头唯一定义点；载荷倾向 A = 错误码枚举紧凑口径，
// ---- S-4-ARB-3 放行结论，随事件 ABI 挂 C-ARB-5 冻结联动一并裁决升档）-----------
// TransitionDone(新 Level GUID)：单 flush 原子提交成功后发布（Core 事件总线）。
struct TransitionDoneEvent {
    asset::Guid newLevel{}; // 新关卡 Guid
};
// TransitionFailed(reason)：加载失败/Committing 回滚失败后发布（保持旧场景，
// 事务不提交）；reason = 失败原因错误码（API-R04 不静默）。
struct TransitionFailedEvent {
    core::ErrorCode reason = core::kErrorOk;
};
static_assert(std::is_trivially_copyable_v<TransitionDoneEvent> &&
                  std::is_trivially_copyable_v<TransitionFailedEvent>,
              "事件载荷须 trivially copyable（Core 事件总线 span 载体契约，MEM-R08）");

// 事件注册名（惰性注册唯一点 = 本叶；消费侧订阅经 EventId 访问器取 id，禁自行
// RegisterEvent 同名——重名 DEBUG 断言）。
inline constexpr std::string_view kTransitionDoneEventName = "Scene.TransitionDone";
inline constexpr std::string_view kTransitionFailedEventName = "Scene.TransitionFailed";

// [Game] 事件 id 访问器（惰性注册——详设 §4：本叶无独立初始化；首次调用点在
// [Game]，运行期注册 DEBUG 告警为 eventbus 既有口径，预期内）。
[[nodiscard]] core::EventId TransitionDoneEventId();
[[nodiscard]] core::EventId TransitionFailedEventId();

// ---- 三 API（签名 v1-frozen，详设 §2）----------------------------------------

// [Game] 异步编排启动，立即返回（不阻塞等待）。
// 时序（详设 §4）：活跃校验（已有活跃事务 → kErrorSceneTransitionBusy，唯一合法
// 响应，不排队）→ 上下文复位装载（Guid 经 Asset Load<T> 解析为 S-2 可寻址句柄；
// 重复加载 = 同一句柄）→ WaitingAssets。
// 参数非法（空 Guid/spawnPoint 超固定槽位容量）→ kErrorSceneTransitionInvalidParam
// （错误不静默，API-R04）。
[[nodiscard]] core::ErrorCode StartTransition(SceneTransitionDesc desc);

// [Any] 只读状态查询（App 只读查询面成员，APP-4，声明归 S-6）：原子读无撕裂
//（详设 §8 并发用例——[Any] GetTransitionState 与 [Game] 状态迁移并发）。
[[nodiscard]] TransitionState GetTransitionState() noexcept;

// [Game] 取消：仅 WaitingAssets 态可取消（Committing 态取消非法——特化禁令；
// Idle/Done/Failed 无事务可取消）→ 否则 kErrorSceneTransitionInvalidParam。
// 取消成功：上下文复位 → Idle，无事件静默回归（S-4-ARB-4 倾向 A——观测经
// GetTransitionState 轮询即可，不扩事件面），无残留。
[[nodiscard]] core::ErrorCode CancelTransition();

// [Game] 每帧轮询入口（详设 §4「每帧更新」；S-6 编排驱动——【落位注记】详设 §2
// 三 API 未列名，本函数为 §4 时序的编排承载，S-6 聚合登记时接线，偏差登记见
// 交付报告）。
// 无 transition 时零开销路径（<1µs/帧：1 原子读 + 1 分支，零堆分配零系统调用，
// 详设 §6）；WaitingAssets 轮询 Level LoadState（不阻塞）→ Ready → [同步点 S1]
// Committing：单 CommandBuffer（销旧经 S-2 DestroyLevel + 建新经 S-2
// InstantiateLevel）→ 单 flush 原子提交 → Done 事件；加载失败/提交回滚失败 →
// Failed + TransitionFailed 事件（保持旧场景，事务不提交）；Done/Failed 单帧
// 观测窗口结束 → 回归 Idle 并复位上下文。
void UpdateTransition();

} // namespace engine::scene
