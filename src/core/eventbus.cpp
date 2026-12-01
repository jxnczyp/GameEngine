// =============================================================================
// Core/eventbus 叶子实现：唯一真值 = docs/core/eventbus_detailed_design.md（v1.1）
// 实现选型（实现层 internal，不构成 ABI 面）：
//   EB-2 → A：per-EventId 有序 vector（注册顺序即派发顺序，DEP-R09 实现保障）；
//   EB-3 → A：复用 chan::MPSCQueue<Event>（契约对齐；diag 快照经互斥镜像取得，
//             为快照一致性代价，入队路径仍 O(1) 摊还）；
//   EB-5 → 暂取默认 1000（与告警阈值一致），容量经 EventBusInit 构造期显式传入。
// 上游 chan 契约 C++ 映射假定（core/chan.hpp 落位后由簇级编译验证对齐；本叶按其
// 冻结详设伪签名最直译编码，禁止桩实现/修改契约）：
//   enum class OverflowPolicy : u8 { TryPush, BlockingPush };
//   MPSCQueue<T>::MPSCQueue(u32 capacity, OverflowPolicy overflow);
//   bool MPSCQueue<T>::TryPush(T);  bool MPSCQueue<T>::TryPop(T&);
// =============================================================================

#include "core/eventbus.hpp"

#include "core/chan.hpp"

#include <atomic>
#include <cstddef>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>

namespace engine::core {
namespace {

inline constexpr u32 kMaxGeneration = 0xFFFFFFFFu; // 代际回绕界（0 保留 Null 语义）

// 订阅记录：有序 vector 元素（顺序 = 注册顺序，DEP-R09；EB-2=A）。
struct SubRecord {
  SubToken token;
  u8 group = 0; // 分组元数据（组内顺序 = 注册顺序；禁止跨组顺序依赖，详设 §1.2）
  std::function<void(const Event&)> fn;
  bool pending_unsub = false; // 派发轮次内置退订标记（轮末生效，详设 §4/§5）
};

// 代际槽位账本：SubToken 校验唯一依据（防误退订，MEM-R04 同构）。
struct SubSlot {
  EventId event_id = kInvalidEventId;
  u32 generation = 0;
  bool alive = false;
};

struct BusState {
  // ---- 注册表（装配期填充；EventId 顺序分配，自 1 起）----
  std::unordered_map<std::string, EventId> name_to_id;
  std::vector<std::string> names; // EventId-1 → 事件名
  EventId next_id = 1;

  // ---- 订阅表：per-EventId 有序 vector（以 EventId 直接索引，注册制稠密）----
  std::vector<std::vector<SubRecord>> subs;
  std::vector<SubSlot> slots;
  std::vector<u32> free_slots; // 空闲槽位（代际复用防误退订）
  u32 pending_unsub_count = 0; // 未决退订计数（派发轮次中置标记，轮末统一清账）

  // ---- 跨线程待派发队列（chan 载体，THR-R03 构造期有界；EB-3=A 复用）----
  std::unique_ptr<MPSCQueue<Event>> queue;
  u32 queue_capacity = kEventQueueCapacityDefault;
  // diag 快照镜像（EventQueueSnapshot 专用；与 MPSC 队列 FIFO 同序，互斥保护。
  // 镜像同锁覆盖 TryPush/TryPop 调用点，保证队列与镜像逐条同步不漂移）
  std::mutex mirror_mu;
  std::deque<Event> mirror;
  std::deque<u64> payload_serials; // 镜像逐条对应：入队时帧序号（payload 契约校验账本）

  // ---- 主线程绑定与运行态 ----
  std::thread::id main_thread;      // EventBusInit 期绑定（[Game] 基准）
  std::atomic<u64> frame_serial{0}; // 已完成派发轮数（Publish 线程读取）
  std::atomic<bool> initialized{false};
  std::atomic<bool> shutdown{false};
  bool dispatching = false;         // 仅主线程访问（重入层级还原见 DispatchScope）
  bool runtime_phase = false;       // 首轮派发后 = 运行期（装配期告警判据）
};

BusState& Bus() {
  static BusState state;
  return state;
}

bool OnMainThread(const BusState& bus) {
  return std::this_thread::get_id() == bus.main_thread;
}

// [Game] 接口的 DEBUG 线程/生命周期断言（DEBUG-only 口径；Off 档由各调用点防御
// 分支兜底零副作用）。
void DebugCheckGame(const BusState& bus, const char* api) {
#ifndef NDEBUG
  KASSERT(bus.initialized.load(std::memory_order_relaxed),
          "{} 于未初始化总线调用（详设 §4：runtime 编排先 Init）", api);
  KASSERT(!bus.shutdown.load(std::memory_order_relaxed), "{} 于已关停总线调用", api);
  KASSERT(OnMainThread(bus), "{} 必须在主线程调用（[Game]，THR-R01/THR-R02）", api);
#else
  (void)bus;
  (void)api;
#endif
}

// 清账未决退订：保序删除 + 代际递增（防误退订）+ 槽位回收（倒序遍历免索引漂移）。
void ApplyPendingUnsubs(BusState& bus) {
  if (bus.pending_unsub_count == 0) {
    return;
  }
  for (auto& list : bus.subs) {
    for (size_t i = list.size(); i > 0; --i) {
      if (!list[i - 1].pending_unsub) {
        continue;
      }
      const u32 idx = list[i - 1].token.index;
      list.erase(list.begin() + static_cast<std::ptrdiff_t>(i - 1)); // 保序（DEP-R09）
      SubSlot& slot = bus.slots[idx];
      slot.alive = false;
      slot.generation = (slot.generation == kMaxGeneration) ? 1u : slot.generation + 1u;
      bus.free_slots.push_back(idx);
      --bus.pending_unsub_count;
    }
  }
}

// 派发轮次作用域：重入安全（还原外层 dispatching 态）；仅在轮次真正结束时清账
// 未决退订（订阅者异常逃逸时经栈回退仍执行，保证订阅表迭代结构安全，详设 §5）。
struct DispatchScope {
  BusState& bus;
  bool prev;
  explicit DispatchScope(BusState& b) : bus(b), prev(b.dispatching) {
    bus.dispatching = true;
  }
  ~DispatchScope() {
    bus.dispatching = prev;
    if (!bus.dispatching) {
      ApplyPendingUnsubs(bus);
    }
  }
  DispatchScope(const DispatchScope&) = delete;
  DispatchScope& operator=(const DispatchScope&) = delete;
};

// 保序删除指定槽位的订阅记录（DEP-R09：余下订阅相对注册顺序不变）。
void RemoveSubRecord(BusState& bus, EventId id, u32 slot_index) {
  auto& list = bus.subs[id];
  for (auto it = list.begin(); it != list.end(); ++it) {
    if (it->token.index == slot_index) {
      list.erase(it);
      return;
    }
  }
}

// 单事件派发：按订阅注册顺序调用回调（DEP-R09；组间无跨组顺序承诺——纯注册序
// 遍历不引入任何组间顺序实现）。迭代全程以索引重取（轮内 Subscribe 触发的
// vector 重分配安全），跨回调不持有任何引用/指针（详设 §3 指针/引用约束）。
// 订阅者异常不捕获（本叶保证迭代结构安全，catch-all 边界归 runtime，C-ARB-3）。
void DispatchOne(BusState& bus, const Event& e) {
  if (e.id == kInvalidEventId || e.id >= bus.subs.size()) {
    return; // 防御路径（Publish 侧已按注册制校验）
  }
  const size_t begin_count = bus.subs[e.id].size(); // 轮内新订阅不参与本事件投递
  for (size_t i = 0; i < begin_count; ++i) {
    const SubToken tok = bus.subs[e.id][i].token; // 值拷贝（跨回调不持引用）
    const SubSlot slot = bus.slots[tok.index];    // 值拷贝（槽位表可能重分配）
    if (!slot.alive || slot.generation != tok.generation) {
      continue; // 已失效槽位（轮内 pending 退订不提前生效：代际轮末才递增）
    }
    bus.subs[e.id][i].fn(e); // 调用点即时取 fn；payload 视图仅栈上传递（UE 对标口径）
  }
}

} // namespace

// ---- §2.1 注册与订阅 ---------------------------------------------------------

EventId RegisterEvent(std::string_view name) {
  BusState& bus = Bus();
  DebugCheckGame(bus, "RegisterEvent");
  if (bus.runtime_phase) { // 运行期注册告警（详设 §6：RegisterEvent 仅装配期；Warn 取证全构建保留，非断言）
    Log(LogLevel::Warn, "core.eventbus",
        "运行期 RegisterEvent（仅装配/初始化期契约）：{}", name);
  }
  auto it = bus.name_to_id.find(std::string(name));
  if (it != bus.name_to_id.end()) {
#ifndef NDEBUG
    KASSERT(false, "RegisterEvent 重名（name='{}'，既有 id={}）", name, it->second);
#endif
    return it->second; // Off 档防御：返回既有 id
  }
  const EventId id = bus.next_id++;
  bus.name_to_id.emplace(std::string(name), id);
  bus.names.push_back(std::string(name));
  // per-EventId 有序订阅列表（EB-2=A）：subs 以 EventId 直接索引，而 EventId
  // 自 1 起——首次注册须先补 subs[0] 空置哨兵，否则 bus.subs[id] 越界
  // （EB-DEF-4：首用例 Subscribe 第二次 push_back 于野指针 vector 上构造，
  // 2026-11-30 test_eventbus 实测 SIGSEGV）。
  if (bus.subs.empty()) {
    bus.subs.emplace_back();
  }
  bus.subs.emplace_back();
  return id;
}

SubToken Subscribe(EventId id, std::function<void(const Event&)> fn, u8 group) {
  BusState& bus = Bus();
  DebugCheckGame(bus, "Subscribe");
#ifndef NDEBUG
  KASSERT(id != kInvalidEventId && id < bus.next_id, "Subscribe 未知 EventId（id={}）", id);
  KASSERT(fn != nullptr, "Subscribe 空回调");
#endif
  if (!bus.initialized.load(std::memory_order_relaxed) ||
      bus.shutdown.load(std::memory_order_relaxed) || !OnMainThread(bus) ||
      fn == nullptr || id == kInvalidEventId || id >= bus.next_id) {
    return SubToken::Null(); // 关停后拒绝新订阅（详设 §4）/ 非法入参防御
  }
  u32 index;
  if (!bus.free_slots.empty()) {
    index = bus.free_slots.back();
    bus.free_slots.pop_back();
  } else {
    index = static_cast<u32>(bus.slots.size());
    SubSlot s;
    s.generation = 1; // 代际 0 保留 Null 语义
    bus.slots.push_back(s);
  }
  bus.slots[index].alive = true;
  bus.slots[index].event_id = id;
  const SubToken token{index, bus.slots[index].generation};
  bus.subs[id].push_back(SubRecord{token, group, std::move(fn), false}); // 有序追加
  return token;
}

void Unsubscribe(SubToken token) {
  BusState& bus = Bus();
  DebugCheckGame(bus, "Unsubscribe");
  if (!token.IsValid() || token.index >= bus.slots.size()) {
    return; // 重复/非法退订：幂等安全（详设 §5）
  }
  SubSlot& slot = bus.slots[token.index];
  if (!slot.alive || slot.generation != token.generation) {
    return; // 代际失效：幂等安全（防误退订，详设 §5）
  }
  if (bus.dispatching) {
    // 派发轮次中：置退订标记，轮末生效；本轮已入回调列表的投递不撤销（详设 §4）
    for (SubRecord& rec : bus.subs[slot.event_id]) {
      if (rec.token.index == token.index) {
        if (!rec.pending_unsub) {
          rec.pending_unsub = true;
          ++bus.pending_unsub_count;
        }
        break;
      }
    }
    return;
  }
  RemoveSubRecord(bus, slot.event_id, token.index);
  slot.alive = false;
  slot.generation = (slot.generation == kMaxGeneration) ? 1u : slot.generation + 1u;
  bus.free_slots.push_back(token.index);
}

// ---- §2.3 发布与派发 ---------------------------------------------------------

void Publish(Event event) {
  BusState& bus = Bus();
  if (!bus.initialized.load(std::memory_order_relaxed) ||
      bus.shutdown.load(std::memory_order_relaxed)) {
    // Shutdown 后 Publish：丢弃 + Warn（总线已关，详设 §5）；未初始化同口径防御
    Log(LogLevel::Warn, "core.eventbus",
        "总线未初始化/已关停，Publish 丢弃（id={}）", event.id);
    return;
  }
  if (event.id == kInvalidEventId || event.id >= bus.next_id) {
#ifndef NDEBUG
    KASSERT(false, "未知 EventId Publish（id={}）", event.id); // 详设 §5
#endif
    Log(LogLevel::Warn, "core.eventbus", "未知 EventId，Publish 丢弃（id={}）", event.id);
    return;
  }
  if (OnMainThread(bus)) {
    const DispatchScope scope(bus);
    DispatchOne(bus, event); // 主线程同步广播立即派发（UE FMulticastDelegate 对标）
    return;
  }
  // 非主线程：仅入队（chan 载体，THR-R02 主线程同步点统一派发）
  const u64 serial = bus.frame_serial.load(std::memory_order_relaxed);
  {
    std::lock_guard lk(bus.mirror_mu);
    if (!bus.queue->TryPush(event)) { // 满载拒绝 + Warn，发布方不阻塞（详设 §5）
      Log(LogLevel::Warn, "core.eventbus",
          "事件队列满载（容量={}），Publish 丢弃（id={}）", bus.queue_capacity, event.id);
      return;
    }
    bus.mirror.push_back(event);
    bus.payload_serials.push_back(serial);
  }
}

u32 DispatchPending() {
  BusState& bus = Bus();
  DebugCheckGame(bus, "DispatchPending");
  if (!bus.initialized.load(std::memory_order_relaxed) ||
      bus.shutdown.load(std::memory_order_relaxed) || !OnMainThread(bus)) {
    return 0; // Off/Minimal 档防御：非法调用零副作用
  }
  const DispatchScope scope(bus);
  const u64 cur = bus.frame_serial.load(std::memory_order_relaxed);
  u32 count = 0;
  Event e;
  while (bus.queue->TryPop(e)) { // 按入队顺序逐事件（跨线程 Publish 次序 = 入队序）
    u64 enq_serial = cur;
    {
      std::lock_guard lk(bus.mirror_mu);
      if (!bus.payload_serials.empty()) {
        enq_serial = bus.payload_serials.front();
        bus.payload_serials.pop_front();
      }
      if (!bus.mirror.empty()) {
        bus.mirror.pop_front();
      }
    }
    if (enq_serial != cur) {
      // payload 本帧有效契约违规（入队轮次 ≠ 派发轮次）：DEBUG 断言 + 跳过派发
      // （悬垂风险防御性丢弃；检测双轨之检测轨，详设 §5 / C-ARB-5）
#ifndef NDEBUG
      KASSERT(false, "payload 本帧有效契约违规（入队轮次={}，派发轮次={}，id={}）",
              enq_serial, cur, e.id);
#endif
      Log(LogLevel::Warn, "core.eventbus",
          "payload 跨帧悬垂风险，事件丢弃（入队轮次={}，派发轮次={}，id={}）",
          enq_serial, cur, e.id);
      continue;
    }
    DispatchOne(bus, e);
    ++count;
  }
  bus.frame_serial.fetch_add(1, std::memory_order_relaxed); // 轮次完成
  bus.runtime_phase = true;                                 // 此后注册 = 运行期注册
  return count;
}

// ---- internal ----------------------------------------------------------------

std::vector<Event> EventQueueSnapshot() {
  BusState& bus = Bus();
  std::lock_guard lk(bus.mirror_mu);
  return {bus.mirror.begin(), bus.mirror.end()}; // 值语义快照，不消费队列
}

void EventBusInit(u32 queue_capacity) {
  BusState& bus = Bus();
  bus.main_thread = std::this_thread::get_id(); // 主线程绑定（[Game] 基准）
#ifndef NDEBUG
  KASSERT(queue_capacity > 0, "EventBusInit 队列容量上界必须为正（THR-R03 禁无界）");
  KASSERT(!bus.initialized.load(std::memory_order_relaxed),
          "EventBusInit 重复初始化（须先 EventBusShutdown，详设 §4）");
#endif
  bus.name_to_id.clear(); // 注册表清空（详设 §4 初始化时序；内置事件
  bus.names.clear();      // WindowSizeChanged 等由 runtime/platform 叶经
  bus.next_id = 1;        // RegisterEvent 登记，本叶不代注册）
  bus.subs.clear();
  bus.slots.clear();
  bus.free_slots.clear();
  bus.pending_unsub_count = 0;
  {
    std::lock_guard lk(bus.mirror_mu);
    bus.mirror.clear();
    bus.payload_serials.clear();
  }
  bus.queue_capacity = queue_capacity;
  bus.queue = std::make_unique<MPSCQueue<Event>>(queue_capacity, OverflowPolicy::TryPush);
  bus.frame_serial.store(0, std::memory_order_relaxed);
  bus.dispatching = false;
  bus.runtime_phase = false;
  bus.shutdown.store(false, std::memory_order_relaxed);
  bus.initialized.store(true, std::memory_order_relaxed);
}

void EventBusShutdown() {
  BusState& bus = Bus();
  DebugCheckGame(bus, "EventBusShutdown");
  if (!bus.initialized.load(std::memory_order_relaxed) ||
      bus.shutdown.load(std::memory_order_relaxed)) {
    return;
  }
  bus.shutdown.store(true, std::memory_order_relaxed); // 拒绝新订阅（详设 §4 销毁时序）
  ApplyPendingUnsubs(bus);                             // 清账未决退订
  Event discard;
  while (bus.queue->TryPop(discard)) {
  } // 清空队列（payload 生命周期归发布者，直接弃置）
  {
    std::lock_guard lk(bus.mirror_mu);
    bus.mirror.clear();
    bus.payload_serials.clear();
  }
  bus.subs.clear(); // 订阅表清空（std::function 释放，解除对回调对象的引用）
  bus.slots.clear();
  bus.free_slots.clear();
  bus.pending_unsub_count = 0;
  bus.queue.reset(); // 队列载体释放（chan Temp 缓冲归还 heap——运行时关停自检
                     // 零残留；re-Init 由 EventBusInit 重建）。关停后全部访问
                     // 路径（Publish/DispatchPending/Snapshot）均经上方 initialized
                     // || shutdown 守卫，无队列空悬引用。
  bus.initialized.store(false, std::memory_order_relaxed);
  // initialized 复位：EventBusInit 的 DEBUG 断言契约「重复初始化须先
  // EventBusShutdown（详设 §4）」要求本函数将状态复位至可再 Init——缺失曾致
  // runtime 重 Init 路径（详设 §8 关停→重 Init→注册表重建用例）DEBUG 档
  // KASSERT 必崩（core-F testing 首跑暴露，跨叶集成缺陷）。shutdown 保持 true
  // （关停后 Publish 丢弃语义）；EventBusInit 复位为 false。
}

} // namespace engine::core
