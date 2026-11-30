# events 叶子详细设计（Physics L2-3c：碰撞事件队列与满载策略）

> 文档版本：v1（2026-11-28）　评审状态：**待 guardian 评审**
> 父详设：`docs/physics_module_detailed_design.md` v1.2 ——章节映射 §2.4（全部，**v1-frozen**）、§4.2（S1 事件消费段）、§4.4（关停排空）、§5（事件队列满载行）、§8（事件用例组）；**P-ARB-3（满载策略参数）收敛于本叶**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：`docs/physics/split_L1.md` ——L2-3c（§3）、§4 依赖子图（stepper → events 单向生产边，events 不反向感知 stepper）、§5 统一禁令 + events 特化禁令
> 上位引用：03 宪法（**THR-R03 通道③（事件 MPSC 4096）所有权唯一** / THR-R01 / DEP-R06 加严 / DEP-R09 订阅单向）· 04 运行时模型 §2.3 · Core 事件总线（EventId 注册制）· Core §6（单帧告警阈值）/§5.3（崩溃报告路径，本叶规避）
> 公共类型引用：contracts（CollisionEvent/EventPhase/PhysicsStats 字段）、Core（事件总线/MPSC/日志）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 首版 | — | 未评审；待 guardian 校验（满载状态机分支封闭性、诊断级告警语义规避 Core §5.3、Publish 预算纪律） |

## 1. 模块定位与边界

### 1.1 单一职责
碰撞事件 MPSC 有界队列（容量 4096）的**所有权与满载策略**：①Stay 类事件可丢弃（droppedStayEvents 计数）→ ②Stay 清空后仍满载 → 当步事件产出冻结（droppedAll 计数 + Error 级诊断告警——**不经 Core §5.3 崩溃报告路径**）；任意分支均有界且物理线程不阻塞；S1 消费 + Publish 到 Core 事件总线（每帧 ≤1000 预算）；订阅契约（玩法经 Core 总线订阅，单向解耦 DEP-R09）。

### 1.2 明确不做什么（边界裁剪）
- **禁止 include Jolt、禁止 include ECS**（特化禁令——CollisionEvent 已含 Entity 对，由 stepper 侧转译完成后入队，本叶不做归因）；
- 不做接触检测/转译（stepper ContactListener 职责）；不做队列本体以外的物理状态；
- **Begin/End 类事件禁止丢弃**（v1-frozen：接触开始/结束必达——玩法语义保真）；
- **禁止分帧发布规避每帧 ≤1000 预算**（Core 事件 Payload 当帧有效契约）；
- **禁止向订阅者暴露物理队列本体**（订阅只走 Core 总线，DEP-R09）；
- 不做计数归集（dropped 计数**产出**在本叶，**归集**在 stats 叶——口径边界）。

### 1.3 依赖上下（对照拆分子图）
- **外部依赖**：Core（事件总线/MPSC/日志）；**模块内依赖**：contracts；
- **显式禁令（DEP-R06 模块内加严）**：本叶**对 Jolt 零感知**（五零感知叶之一）；
- 其余禁令：禁 ECS/Asset/Profiler；禁 Renderer/RAHI/Scene/Editor/App（banned_edges）；禁无界队列。

## 2. 对外 API 契约

> 线程标注（THR-R01 逐 API）——双线程面，生产面与消费面分开列示：

>
> **[Physics] 生产面**（stepper ContactListener 转译调用；Jolt 多作业线程 → MPSC 多生产者）：
```
fn TryEnqueueCollision(ev: CollisionEvent) -> EventEnqueueResult    // [Physics]；非阻塞；
    // EventEnqueueResult { Accepted, DroppedStay, Frozen }          // 满载策略状态机在实现内推进
    // 满载分支：①Stay 类满 → 丢弃 + droppedStayEvents++（返回 DroppedStay）
    //           ②Stay 已清空仍满 → 当步事件产出冻结 + droppedAll++（返回 Frozen）
    //           Begin/End 永不进入丢弃分支（v1-frozen 必达语义）
```
>
> **[Game·S1] 消费面**（facade 编排序内调用）：
```
fn DrainAndPublish(frameBudget=1000) -> EventDrainSummary           // [Game·S1]；排空 + Publish 到 Core
                                                                    //  事件总线（EventId 注册制）
    // 每帧 Publish 预算 ≤1000 条（对齐 Core §6 单帧告警阈值）——超出部分仅计数不发布，
    //  **禁止分帧发布规避**（Core Payload 当帧有效契约）
type EventDrainSummary { published: u32; overBudgetCounted: u32; droppedStay: u32; frozenSteps: u32 }
fn DrainForShutdown() -> EventDrainSummary                          // [Game·关停]；THR-R09 排空段；
                                                                    //  未消费事件 Warn 计数，不 Publish
fn SubscribeContract() -> 说明值                                    // 订阅契约：玩法系统经 Core 总线订阅
                                                                    //  （EventId 注册制），禁直接访问本队列
```

- ABI 档位：CollisionEvent/EventPhase 结构 v1-frozen（contracts）；满载策略参数（容量 4096/冻结阈值）**挂 P-ARB-3 未冻结**（internal 档位）；
- 线程约束：MPSC 多生产者（Jolt 作业线程经 stepper 转译）单消费者（[Game·S1]）；入队非阻塞（任意分支有界——THR-R03 封闭性）；Publish 仅 [Game·S1] 单线程。

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **事件 MPSC**：有界 4096（容量参数挂 P-ARB-3），元素 = CollisionEvent 值（≤64B POD）；**所有权唯一归本叶**（三条 THR-R03 通道之一——通道③）；
- **满载状态机**：分支互斥推进（正常 → Stay 丢弃 → 当步冻结），状态原子量承载（[Physics] 写、[Any] 读经 stats 归集口径）；
- **生命周期**：队列随 Init 创建、关停排空后销毁（facade THR-R09：stepper join 之后排空——排空调用点在 facade，实现归本叶）；
- **指针/引用约束**：值类型跨界（无引用逃逸）；dropped 计数器为原子量，所有权语义归本叶产出、stats 叶读取归集（跨叶读面见 §9-E3）。

## 4. 关键时序流程

```
初始化：facade::Init → 队列创建 + 计数器清零 + EventId 注册（Core 事件总线）
更新：
  [Physics·步内] ContactListener → stepper 转译 → TryEnqueueCollision
    → 正常入队 / Stay 丢弃 / 当步冻结（状态机推进，物理线程永不阻塞）
  [Game·S1] DrainAndPublish(1000)
    → 排空队列 → Publish 到 Core 事件总线（≤1000 预算；超出仅计数）
    → droppedStayEvents/droppedAll 计数可被 stats 归集
异步：生产消费跨线程经 MPSC 解耦；冻结解除 = 消费侧排空后水位回落（自动，无手工复位 API——§9-E2）
销毁：facade THR-R09 → stepper join → DrainForShutdown（排空 + Warn 计数）→ 队列销毁
```

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 队列满载（Stay 在场） | 丢弃 Stay 类 + droppedStayEvents++ | Begin/End 必达（玩法语义保真）；物理线程不阻塞 |
| 队列满载（Stay 已清空仍满） | **当步事件产出冻结** + droppedAll++ + Error 级诊断告警（**诊断级 Fatal 日志但不进程终止——不经 Core §5.3 崩溃报告路径**；语义澄清上提 Core 统一裁决）+ 面板红色 | 任意分支有界且不阻塞；冻结为产出口冻结，消费侧不受影响 |
| Publish 预算超限 | 超出部分仅计数不发布（overBudgetCounted） | Payload 当帧有效契约保真；不分帧规避 |
| 关停残余事件 | DrainForShutdown 排空 + Warn 计数 | 不 Publish（进程退出期） |
| 降级模式 | 无步进产出 → 队列空转 | 无需特殊处理 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| 事件吞吐 | 每帧 ≤4096（有界队列容量） | THR-R03 |
| 每帧 Publish | ≤1000 条 | Core §6 对齐 |
| 入队 | 非阻塞 O(1) | THR-R03 封闭性 |

- 热点：TryEnqueueCollision（接触风暴路径——堆叠接触帧，每帧数千次）；DrainAndPublish（每帧一次）；
- 风险与压测：事件风暴场景（1000 体堆叠）满载分支推进正确性 + 丢弃/冻结计数一致 + Publish 预算纪律进 M5 回归；入队 P99 <1µs（风暴路径不放大单步耗时）。

## 7. 序列化/持久化规则

不适用——碰撞事件为纯运行时瞬时数据，无持久化承诺；订阅关系经 Core 事件总线注册制管理（非本叶持久化）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Begin/Stay/End 三相事件全链路（入队→S1 排空→Core 总线 Publish）；Publish 次序稳定（转译序保持） |
| 边界 | 容量 4096 边界；Stay 丢弃优先级（混合负载下 Begin/End 不被误丢）；预算 1000 边界（第 1001 条仅计数） |
| 异常 | 满载状态机三分支逐一注入验证；droppedStayEvents/droppedAll 计数一致性；冻结后水位回落自动解除；诊断告警不触发 Core §5.3 路径验证 |
| 并发 | **MPSC 多生产者并发入队**（Jolt 作业线程模拟）无失序/无丢失（未丢弃前提）；[Physics] 入队与 [Game·S1] 排空并发正确性；计数器原子无撕裂 |
| 合规 | **禁 include Jolt/ECS 扫描**；Begin/End 零丢弃扫描（v1-frozen）；分帧发布规避扫描；队列本体不外泄扫描（DEP-R09） |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **放行标注（批次 2 叶子评审 · LEAF-BATCH2-RELEASE，2026-11-28，对标放行·推荐结论留档可人工改判）**：E-1~E-5 已放行——倾向=①当前口径（容量 4096 / 水位回落自动解除 / stats 直读原子量 / Stay 尽力而为语义维持不冻结为契约）；E-4 倾向=语义上提 Core 统一裁决（随 Core §5.3/§6 口径登记，本叶不预设 Core 结果）。

| # | 决策点 | 候选方案 | 联动标注 |
|---|---|---|---|
| E-1 | **P-ARB-3 主项：满载策略参数** | ①容量 4096（现状口径）②容量随活动体数自适应 ③冻结阈值独立参数化（当前冻结=Stay 清空仍满）——取舍=满载场景语义（保真度 vs 内存上界） | **参数冻结项**；stepper T-2 转译时点联动（**跨叶联动**） |
| E-2 | 冻结解除机制 | ①水位回落自动解除（当前口径）②显式复位 API（增加 [Game] 消费面） | 单叶内权衡，影响 facade S1 编排面（**弱跨叶联动**） |
| E-3 | dropped 计数器跨叶读面 | ①stats 叶直读本叶原子量 ②本叶经上报 API 推送 stats | 联动 stats 归集面 S/ST 权衡（**跨叶联动**） |
| E-4 | 诊断级告警语义 | 当前口径："诊断级 Fatal 日志但不进程终止"——语义澄清**上提 Core 统一裁决** | **跨模块联动**（Core §5.3/§6 口径）；本叶不预设 Core 裁决结果 |
| E-5 | Stay 事件订阅价值确认 | Stay 丢弃已达成的玩法语义保真是否需要在文档冻结为"Stay 尽力而为"契约 | contracts 冻结面联动（**跨叶联动**） |
