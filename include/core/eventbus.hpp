// =============================================================================
// Core/eventbus 叶子：L1-5 事件总线（API-R05 通道②）
//   注册制 EventId 注册表 / Subscribe-Unsubscribe 分组订阅 / 跨线程 Publish 入队
//   （chan::MPSCQueue 载体）/ 主线程 S0 同步点统一派发
// 详设路径：docs/core/eventbus_detailed_design.md（v1.1，已冻结落卷 2026-11-29；
//           EB-1 已放行：删冗余 payloadSize 字段——span 长度即唯一长度真值源）
// 契约锚点：详设 §2 对外 API（v1-frozen）/ §3 所有权模型 / §4 时序 / §5 失败表；
//           rules/engine_rules.yaml（THR-R01 线程标注 / THR-R02 主线程派发 /
//           THR-R03 有界队列 / DEP-R09 注册序派发 / DEP-R01 依赖白名单）
// 上游依赖：core/chan（MPSCQueue 入队载体，EB-3 复用口径）、core/base_types
//           （整型别名/Log/KASSERT）；显式禁依赖 diag（防环，split 特化禁令），
//           亦禁 platform/jobs/runtime（拓扑序后位）。
// ABI 档位：Event / SubToken / RegisterEvent / Subscribe / Unsubscribe / Publish /
//           DispatchPending 语义 v1-frozen（EB-4 随本收口冻结；变更走 ARB-D06）。
// 线程（THR-R01）：Publish [Any→Game 投递]（非主线程仅入队）；RegisterEvent /
//           Subscribe / Unsubscribe / DispatchPending [Game]（主线程，DEBUG 断言
//           线程身份）；EventQueueSnapshot 为 diag 专用 internal（白名单登记 diag 叶）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"

#include <functional>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

namespace engine::core {

// ---- §2.1/§2.2 EventId（注册制）与 Event ABI（v1-frozen，EB-1 已放行）--------
using EventId = u32;

inline constexpr EventId kInvalidEventId = 0; // 0 保留：合法 id 自 1 起顺序分配

// Event ABI v1-frozen（EB-1：无 payloadSize 字段，span 长度即唯一长度真值源）。
struct Event {
  EventId id = kInvalidEventId;
  u16 typeTag = 0;
  std::span<const u8> payload; // 只读字节视图（API-R01 非裸指针）
};

static_assert(std::is_trivially_copyable_v<Event>,
              "Event 须 trivially copyable（MPSCQueue 载体适配，详设 §3）");

// payload 生命周期契约（C-ARB-5 放行口径）：buffer 所有权归发布者，发布者保证
// 至本帧末有效（零拷贝维持）；订阅方禁止缓存 payload / 存入跨帧容器（详设 §3；
// DEBUG 检测轨见实现：入队帧序号账本 + 派发帧比对断言）。

// ---- §2.1 SubToken（值语义票据，句柄化 + 代际防误退订，Handle 语义同构）--------
struct SubToken {
  u32 index = 0xFFFFFFFFu;
  u32 generation = 0; // 代际 0 保留 Null 语义（MEM-R04 同构：API 封死裸索引访问）

  [[nodiscard]] bool IsValid() const noexcept {
    return index != 0xFFFFFFFFu && generation != 0;
  }
  static constexpr SubToken Null() noexcept { return SubToken{}; }
};

// ---- §2.1 注册与订阅（v1-frozen）--------------------------------------------

// [Game]（仅装配/初始化期调用）：登记事件名，顺序分配 EventId；重名 DEBUG 断言
// （详设 §2.1）；运行期注册 DEBUG 告警（详设 §6 订阅风暴/注册表膨胀风险）。
EventId RegisterEvent(std::string_view name);

// [Game]：追加至该事件的有序订阅表（顺序 = 注册顺序，DEP-R09 派发顺序契约的
// 实现保障）；group 为分组元数据（组内顺序 = 注册顺序；组间无跨组顺序承诺，
// 禁止实现跨组顺序依赖，详设 §1.2）。回调签名收 const Event&（不可逃逸缓存）；
// 回调对象生命周期归订阅方，Unsubscribe 后不再投递（详设 §3）。
SubToken Subscribe(EventId id, std::function<void(const Event&)> fn, u8 group = 0);

// [Game]：重复 Unsubscribe 幂等安全（SubToken 代际校验，详设 §5）；派发进行中
// 置退订标记，本轮已入回调列表的投递不撤销，轮次结束后生效（详设 §4/§5）。
void Unsubscribe(SubToken token);

// ---- §2.3 发布与派发 ---------------------------------------------------------

// [Any→Game 投递]（THR-R02）：主线程 Publish = 同步广播立即派发（UE
// FMulticastDelegate 同步广播对标口径，详设 §1.2）；非主线程 Publish 仅经
// chan::MPSCQueue 入队（TryPush 满载拒绝 + Warn 丢弃，发布方不阻塞，详设 §5），
// 由主线程 S0 同步点统一派发。未知 EventId：DEBUG 断言，RELEASE 丢弃 + Warn。
void Publish(Event event);

// [Game]：S0 同步点派发原语（调用时机归 runtime BeginFrame 编排，本叶不调度）；
// 按入队顺序逐事件、按订阅注册顺序调用回调；返回本帧派发事件数（供 runtime
// 单帧 ≤1000 告警阈值判断——告警与日志在 runtime，本叶不做，防 eventbus→diag 成环）。
u32 DispatchPending();

// ---- internal（非公开契约面，详设 §2.3 internal 项）---------------------------

// 【diag 专用 internal 接口，白名单登记 diag 叶】事件队列快照只读访问器：返回
// 当前待派发队列的值语义快照（不消费队列）；维持 diag→eventbus 单向，不产生反向
// 边（详设 §1.3/§2.3）。
std::vector<Event> EventQueueSnapshot();

// 【internal，非公开契约面，runtime 编排调用（详设 §4 初始化时序）】主线程绑定
// + 全状态复位（注册表清空）+ 队列容量上界构造期配置（THR-R03 禁无界；EB-5 待
// 权衡，暂取与告警阈值同量级的默认 1024——chan MPSCQueue 游标回绕约束容量须为
// 2 的幂（chan §3 KASSERT pow2），默认值必须满足该约束，1000 为跨叶集成缺陷
// 修正（core-E 收官 smoke 首次真实 Core::Init 暴露；叶内测试显式传 1024 曾掩盖））。
// 须在主线程、任何公共 API 之前调用。
inline constexpr u32 kEventQueueCapacityDefault = 1024;
void EventBusInit(u32 queue_capacity = kEventQueueCapacityDefault);

// 【internal，非公开契约面，runtime 编排调用（详设 §4 销毁时序）】拒绝新订阅 →
// 清空队列 → 订阅表清空；此后 Publish 丢弃 + Warn、Subscribe 拒绝（详设 §5）。
void EventBusShutdown();

} // namespace engine::core
