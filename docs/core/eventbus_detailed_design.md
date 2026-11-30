# Core/eventbus 叶子详细设计（L1-5 事件总线）

> 文档版本：v1.1（2026-11-28 批次 2 叶子评审 UE 对标放行项回填：EB-1）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：docs/core_module_detailed_design.md v1.1（映射小节：§2.8、§4.2 S0 同步点派发语义、DEP-R09）
> 拆分文档：docs/core/split_L1.md（L1-5；§3 拓扑序第 4 位，与 binser 并行层；C-ARB-5 放行口径落点）
> 行数预算：≈210 业务 C++ 行（≤500 规约内，无豁免）
> 模板结构：遵循 docs/editor_module_detailed_design.md §0~§9

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版详设，提交 guardian 校验：C-ARB-5 payload 契约落位与 Event ABI 冻结升级候选、diag→eventbus 单向（禁止反向）、单帧 ≤1000 告警已上移 runtime |
| 回填 | 已放行注记 | 批次 2 叶子评审 UE 对标（2026-11-28）：EB-1 落定删冗余 payloadSize 字段（span 长度即真值）；Event ABI 随本收口冻结 v1-frozen（注记，见 §2.2）；父 §2.12 ABI 总表已同步回填（同步批处理） |

---

## 1. 模块定位与边界

### 1.1 做什么（唯一职责）
- **API-R05 通道②**：EventId 注册制注册表、Subscribe/Unsubscribe 分组订阅、跨线程 Publish 入队（chan::MPSCQueue 载体）、主线程同步点统一派发；
- C-ARB-5 放行口径落点：Event Payload 生命周期契约在本叶冻结表述；**Event ABI 随 EB-1 收口冻结 v1-frozen**（UE 多播委托 FMulticastDelegate 同步广播、payload 经调用者栈传递的对标口径，见 §2.2）。

### 1.2 明确不做什么（边界裁剪）
- **不做**S0 派发的调用时机（归 runtime 叶 BeginFrame 编排；本叶仅提供 DispatchPending 原语）；
- **不做**单帧 ≤1000 事件告警（已上移 runtime，防 eventbus→diag 成环，split §3 防环说明 1）；
- **禁止调用 diag**（防环：diag→eventbus 为唯一方向；split 特化禁令）；
- **不做**订阅者异常隔离（catch-all 边界归 runtime，本叶保证订阅表迭代结构安全）；
- DEP-R09：发布者不得依赖订阅者行为；派发顺序 = 订阅注册顺序，**禁止实现跨组顺序依赖**（split 特化禁令）。

### 1.3 依赖上下（split §3 拓扑序第 4 位）
- **允许依赖**：模块内 chan（跨线程入队载体）、memory、base_types；外部仅 C++ 标准库；
- **禁止依赖**：platform/diag/jobs/runtime（拓扑序后位；diag 为显式防环禁令）；任何其他引擎模块（DEP-R01）；
- **被依赖**：platform（窗口事件/Watch 回调入队）、diag（事件队列快照，internal 访问器）、runtime（允许，单向）。

---

## 2. 对外公开 API 契约

> 记法：伪签名（签名级占位，零实现代码）；线程标注遵循 THR-R01。

### 2.1 注册与订阅
```
type EventId = u32                               // 注册制
fn RegisterEvent(name: string_view) -> EventId   // [Game]（仅装配/初始化期调用）；重名 DEBUG 断言
fn Subscribe(EventId, fn: Fn<void(const Event&)>, group: u8 = 0) -> SubToken   // [Game]
fn Unsubscribe(SubToken)                         // [Game]；派发进行中的退订语义见 §5
```

### 2.2 Event 类型与 ABI 冻结（EB-1 已放行，随本收口冻结）
```
type Event { EventId id; u16 typeTag; span<const u8> payload }   // v1-frozen（本收口冻结）
  【EB-1 已放行（2026-11-28 批次 2 叶子评审 UE 对标）：删除冗余 payloadSize 字段——
   span 长度即真值（唯一长度真值源），杜绝双源不一致；UE FMulticastDelegate
   无独立长度字段的对标同构】
  payload 生命周期契约（C-ARB-5 放行口径）：发布者提供的只读字节块，发布者保证
  至本帧末有效（零拷贝维持）；订阅方禁止缓存 payload（DEBUG 校验）。
  ABI 档位：v1-frozen（随本收口冻结，注记）；RegisterEvent / Subscribe /
  Unsubscribe 签名一并锁定；后续任何变更走 ARB-D06；父 §2.12 总表已同步回填。
```

### 2.3 发布与派发
```
fn Publish(Event)                                // [Any→Game 投递]：非主线程 Publish 仅入队（chan 载体），
                                                 //  主线程同步点统一派发（THR-R02 保障）
fn DispatchPending() -> u32                      // [Game]；S0 同步点由 runtime 调用；
                                                 //  返回本帧派发事件数（供 runtime 告警阈值判断）
internal：fn EventQueueSnapshot() -> 快照只读访问器 // 【diag 专用 internal 接口，白名单登记 diag 叶】
                                                 //  维持 diag→eventbus 单向，不产生反向边
```

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- Event：id/typeTag 为值字段；payload 为 span 只读视图（非裸指针，API-R01），**span 长度为唯一长度真值源（payloadSize 已删，EB-1 已放行）**；零拷贝契约下 buffer 所有权归发布者（至本帧末）；
- 订阅表：EventId → 有序订阅记录列表（顺序=注册顺序，DEP-R09）；SubToken 为值语义票据（句柄化，复用代际语义防误退订）；
- 跨线程待派发队列：chan::MPSCQueue\<Event\>（容量上界构造期配置，复用 chan 有界契约）；
- **指针/引用约束**：订阅回调签名收 const Event&（不可逃逸缓存）；payload span 禁止存入跨帧容器（DEBUG 检测）；回调对象生命周期归订阅方，Unsubscribe 后不再投递（契约）。

---

## 4. 关键时序流程

- **初始化**（runtime 编排）：注册表清空 → 注册内置事件（WindowSizeChanged / FocusLost / FocusGained / CloseRequested 等，平台事件名由 platform 叶经 RegisterEvent 登记）；
- **发布路径（异步侧）**：非主线程 Publish → TryPush 入队（满载拒绝 + Warn，防阻塞发布线程）→ 帧末累积；
- **派发路径（S0，runtime BeginFrame 调用）**：DispatchPending() → 按入队顺序逐事件 → 按订阅注册顺序（组内；组间无跨组顺序承诺，DEP-R09）调用回调 → 返回计数；
- **退订**：Unsubscribe 置退订标记，进行中的派发轮次结束后生效（本帧内已入回调列表的投递不撤销，契约文档化）；
- **销毁**（runtime Shutdown 编排）：拒绝新订阅 → 清空队列 → 订阅表清空。

---

## 5. 异常失败路径、降级策略

| 失败 | 处理 | 降级/隔离 |
|---|---|---|
| 队列满载 Publish（跨线程风暴） | TryPush 失败 + Warn 日志，事件丢弃 | 单帧 ≤1000 告警与事件风暴监控在 runtime（防环设计）；发布方不阻塞 |
| 未知 EventId Publish | DEBUG 断言；RELEASE 丢弃 + Warn | — |
| payload 跨帧缓存违规 | DEBUG 校验断言 | 契约 + 检测双轨（C-ARB-5 零拷贝风险的缓解） |
| 派发中订阅者异常逃逸 | 本叶不捕获（保证迭代结构安全），由 runtime catch-all 边界承接（C-ARB-3 口径） | 进程级处理归 runtime |
| Shutdown 后 Publish | 丢弃 + Warn（总线已关） | — |
| 重复 Unsubscribe | 幂等安全（SubToken 代际校验） | — |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据（父 §6） |
|---|---|---|
| 事件派发（S0） | O(订阅数)；1 万订阅 <0.15ms | **继承父帧预算：0.2ms Core 帧预算中本叶份额 ≤0.15ms** |
| Publish 入队 | O(1) 摊还 | — |
| 单帧事件量 | ≤1000 事件告警（阈值判断与日志在 runtime） | 07 T6 事件风暴监控 |
| 压测验收 | 1 万订阅派发 <0.15ms；跨线程 Publish 次序 = 同步点入队序 | 父 §6/§8 |

**风险**：payload 悬垂（零拷贝契约违规）——DEBUG 校验 + 订阅方契约；订阅风暴（注册表膨胀——RegisterEvent 仅装配期，运行期注册 DEBUG 告警）。

---

## 7. 序列化/持久化规则

- **不涉及**。事件总线无持久化；payload 格式由发布方语义定义（typeTag 注册制，格式归属发布方模块）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | RegisterEvent/Subscribe/Unsubscribe/Publish 往返；group 参数隔离；内置事件注册幂等 |
| 边界 | 同名注册 DEBUG 断言；派发中 Unsubscribe（下一帧生效语义）；Payload 本帧有效契约测试（父 §8）；队列容量上界满载拒绝 |
| 异常 | 未知 EventId；Shutdown 后 Publish；重复 Unsubscribe 幂等；payload 缓存违规 DEBUG 断言 |
| 并发 | 跨线程 Publish 次序 = 同步点派发序（THR-R02 用例）；8 线程并发 Publish 无丢失/乱序；主线程 Publish 立即派发 vs 入队路径区分 |
| 顺序 | 同一帧内投递顺序 = 订阅注册顺序（DEP-R09 用例；跨组顺序不承诺的反证用例） |
| 性能 | 1 万订阅派发 <0.15ms 基准 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 备注 |
|---|---|---|---|
| EB-1 | payloadSize 冗余字段去留（Event ABI 冻结前置项） | A=删除（span 长度即真值，字段复用为校验和）vs B=保留（ABI 预留校验字段，父 §2.8 原注释口径） | **已放行（2026-11-28 批次 2 叶子评审 UE 对标）：落定删冗余 payloadSize 字段（span 长度即真值，唯一长度真值源）；Event ABI 随本收口冻结 v1-frozen（注记见 §2.2）；父 §2.12 总表已同步回填（同步批处理）** |
| EB-2 | 订阅表结构 | A=per-EventId 有序 vector（派发缓存友好）vs B=全局注册序链表（严格注册序天然） | DEP-R09 顺序契约的实现保障；**未落定，维持待权衡** |
| EB-3 | 跨线程入队载体 | A=直接复用 chan::MPSCQueue（契约对齐）vs B=eventbus 私有变体（免构造策略耦合） | 复用倾向：共享 CHN 压测口径；**未落定，维持待权衡** |
| EB-4 | Event ABI 冻结时机 | A=随本评审收口即冻结 vs B=等 EB-1/EB-3 落定后二次评审冻结 | **已随本收口落定：A——Event ABI 随 EB-1 收口即冻结 v1-frozen（2026-11-28，注记见 §2.2）；EB-3 为实现层选型不构成 ABI 面，不阻塞冻结** |
| EB-5 | 队列容量上界默认值 | A=1000（与告警阈值一致）vs B=EngineConfig 可配（runtime 叶 v1-evolving 扩展） | 风暴降级行为的联动；**未落定，维持待权衡** |
