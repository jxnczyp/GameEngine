# facade 叶子详细设计（Physics L1-6：模块编排门面）

> 文档版本：v1（2026-11-28）　评审状态：**待 guardian 评审**
> 父详设：`docs/physics_module_detailed_design.md` v1.2 ——章节映射 §1.1（编排层定位）、§2.1（组件注册）、§2.2（Init/Shutdown 签名）、§4.1（初始化）、§4.2（S1 编排序）、§4.4（关停）、§5（降级模式对外行为）、§7（serializer 钩子注册）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：`docs/physics/split_L1.md` ——L1-6（§2）、§4 依赖子图（顶层汇聚点，无任何叶子反向依赖 facade）、§5 统一禁令 + facade 特化禁令
> 上位引用：03 宪法（**THR-R09 物理段关停顺序** / THR-R01 / THR-R06 / DEP-R06 加严 / ECS-R04）· 04 运行时模型 §2.3（每帧链路）· ECS §4.2 · Scene 0x0003 schema
> 公共类型引用：ECS（CommandBuffer/组件注册）、Asset、Core、contracts（PhysicsConfig 全部值类型）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 首版 | — | 未评审；待 guardian 校验（THR-R09 关停序驱动完整性、S1 编排序与工单①联动无预设立场、对外 API 面与父详设 §2 一致性） |

## 1. 模块定位与边界

### 1.1 单一职责
模块编排层**唯一入口**（对 Editor/App 暴露的公共 API 即此叶）：Init/Shutdown 生命周期；S1 编排序（SyncBodies → 事件消费 → 写回应用 → PrePhysics → Step）；RegisterPhysicsComponents + serializer 钩子注册；降级模式对外切换；THR-R09 物理段关停顺序驱动。

### 1.2 明确不做什么（边界裁剪）
- **纯编排**：禁止包含步进/Jolt/形状构建实现细节（特化禁令）——复杂实现均在下游叶子；
- 不做 serializer 实现（钩子注册在此、执行归 Scene 统一处理）；
- 不做任何策略决策（满载策略/构建时机/步进模式均归对应叶与仲裁项）；
- 对外 API 面与父详设 §2 **严格一致**——不新增不减少（新增面走 ARB-D06 契约扩展）。

### 1.3 依赖上下（对照拆分子图）
- **外部依赖**：ECS、Asset、Core；**模块内依赖**：contracts 及全部其余十叶（顶层编排汇聚点）；
- **显式禁令（DEP-R06 模块内加严）**：本叶**对 Jolt 零感知**（五零感知叶之一）——禁止 include 任何 Jolt 头、禁止 `JPH::` 符号；
- 其余禁令：**Physics → Renderer/RAHI/Scene/Editor/App 全程零调用**（banned_edges——调试线框由 Editor 反向消费本模块只读态，本叶不调用 Renderer）；禁平台条件编译宏；禁自行创建线程（线程创建仅 stepper，THR-R06）。

## 2. 对外 API 契约

> 线程标注（THR-R01 逐 API；线程标注与父详设 §2 头注一致）。ABI 档位：Init/Shutdown/SyncBodies/Step/查询签名 **v1-frozen**；PhysicsConfig 字段 v1-evolving（透传 contracts）。

```
fn Init(config: PhysicsConfig) -> Result<void>          // [Game·装配期]；§4.1 四步序；预算 <100ms
fn Shutdown() -> void                                   // [Game·关停]；THR-R09 物理段顺序驱动（§4.4）
fn RegisterPhysicsComponents() -> Result<void>          // [Game·初始化期]；注册 RigidBody/Collider 组件
                                                        //  + serializer 钩子（寄存 Scene 0x0003 schema）
fn SyncBodies(delta: CommandBufferDelta) -> Result<SyncSummary>   // [Game·S1]；转发 body_sync
fn Step(frameDelta: f64) -> void                        // [Game]；步进请求转发（异步模式 RequestStep /
                                                        //  同步模式 StepSync——P-ARB-2 模式内聚于 stepper，
                                                        //  本叶签名不变，v1-frozen 语义不改动）
fn Raycast / SweepCast / OverlapSphere / OverlapBox     // [Any 只读]；转发 query（签名与父详设 §2.3 一致）
fn QueryPhysicsStats() -> PhysicsStats                  // [Any 只读]；转发 stats
fn GetDegradeState() -> DegradeState                    // [Any 只读]；降级模式对外切换面
                                                        //  （DegradeState 值类型经 contracts，world W-5 联动）
```

- 错误码：Init 失败透传下游（0x0007_00FF InternalFatal 等）——本叶不新造错误码；
- 线程约束：全部对外 API 仅 [Game]/[Any] 面——**[Physics] 线程面不外泄**（物理线程仅 stepper 内部，THR-R06/对外封闭性）；转发层零逻辑（不做参数加工、不做缓存）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **生命周期状态机**：`Uninitialized → Initializing → Running ↔ Degraded → ShuttingDown → Shutdown`（Degraded 转发 world 状态 + Init 失败置位）；状态迁移为 [Game] 单线程；
- **所有权**：无自有运行时数据（下游叶子各持所有——world 持世界、events 持队列③、writeback 持通道①②、stats 持原子组）；本叶仅持装配引用组；
- **指针/引用约束**：装配引用组生命周期 = Init→Shutdown，禁止外泄；禁止缓存下游叶子内部指针；JPH:: 零接触（结构性：无 Jolt 依赖）。

## 4. 关键时序流程

```
初始化（§4.1 四步序，预算 <100ms）：
  App（装配）→ Init(config)
  ① RegisterPhysicsComponents（组件 + serializer 钩子 → Scene 通用序列化）
  ② world.InitWorld（Jolt 世界创建：单精度/numThreads/collisionMatrix + 断言拦截注册）
  ③ stepper.StartPhysicsThread（物理线程待命；模式配置内聚）
  ④ writeback 通道创建 + events 队列创建 + stats 清零 → Result<void>
  失败 → 回滚已建段 → Result InternalFatal → App 决策（建议降级模式）

每帧 S1 编排序（§4.2 现状口径；写回消费点归属挂工单①，本序按方案 A 表述不预设）：
  [Game·S1] SyncBodies（上一帧结构变更 → 体创建/销毁）
    → events.DrainAndPublish（≤1000 预算）
    → writeback.DrainWriteback + ApplyWritebackToECS（§4.2：随上一帧累积在 S1 经 CommandBuffer 提交）
    → RunSystems(PrePhysics)（外部驱动——玩法输入经 writeback.TryPushInput 投递）
  [Game] Step(delta) → stepper（内部 [Physics] 固定步进，产出写回命令 + 事件入 MPSC）
  等待点：Step 不阻塞（异步）；同步模式等待上界 = maxSubSteps × 单步预算（P-ARB-2 并列，不预设）

关停（THR-R09 物理段，§4.4 顺序——本叶为唯一驱动者，禁止偏离自毁）：
  停产帧 → stepper.StopPhysicsThread（join 有界 2s，超时 Fatal 日志）
    → events.DrainForShutdown（排空未消费事件，Warn 计数）
    → world.ShutdownWorld（Jolt 世界销毁；shape_build.ClearShapeCache 随序）
    → writeback 通道排空销毁 → 组件注册表保留（进程级）
    → 状态 → Shutdown

降级模式对外行为（§5）：全部查询返回 NoHit、无步进——游戏逻辑仍可跑（脚空场景）；
  GetDegradeState 供 App/Editor 呈现
```

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Init 任一步失败 | 逆序回滚已建段（线程未启动前失败无 join 负担）→ InternalFatal 上浮 | App 决策降级；降级态下全部查询 NoHit/无步进，游戏逻辑存活 |
| 降级切换（world 断言拦截/Init 失败/App 请求） | 状态机 → Degraded；对外行为按 §4 口径 | 不崩溃、不退出线程（stepper 待命） |
| 关停 join 超时 | Fatal 日志 + 继续关停序（world 销毁照常——世界所有权独立于线程） | 有界不挂死 |
| S1 编排段内下游 Result 错误 | 部分成功语义透传（SyncSummary/skip 计数），不中断整段 | body_sync B-2 口径联动 |
| 半初始化外部调用（Uninitialized 态调用 API） | Result InvalidState 错误（错误码登记挂 contracts C-4） | 不崩溃 |

## 6. 性能预算、复杂度、热点、压测指标

- Init <100ms（父详设 §4.1）；Shutdown join 上界 2s；S1 编排层转发零开销（薄层——复杂度 O(转发数)，无每帧分配/无日志热路径）；
- 热点：无（编排逻辑本身薄）；压测：Init 耗时、S1 编排序整体（含各叶份额合并）进 M5 回归（S1 物理段 <0.5ms 总预算 PERF-R02）；`JPH::` 符号扫描零泄漏、步进回调 ECS 直写扫描为全模块 M5 合规项（本叶为对外面最终把关点）。

## 7. 序列化/持久化规则

- RegisterPhysicsComponents 将 RigidBodyPayload/ColliderPayload serializer 钩子注册到 ECS/Scene——**寄存 Scene 0x0003 schema**（非 Physics 自有 schemaId），序列化执行归 Scene 统一处理（父详设 §7）；本叶不做序列化实现；
- 不持久化物理运行时状态（Play 快照语义：模拟从 Payload 重建，05 §3.2）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Init→S1 编排序→Step→Shutdown 全生命周期往返；对外 API 转发透传一致性（参数/返回逐 API） |
| 边界 | Uninitialized 态调用全部 API（InvalidState）；重复 Init/Shutdown；S1 编排序固定序回归（乱序注入拒绝） |
| 异常 | Init 分步失败注入（①②③④各点）→ 回滚完整性；降级模式对外行为矩阵（查询 NoHit/无步进）；join 超时注入后关停序续行 |
| 并发 | THR-R09 关停序与在途 S1 调用竞态（停产帧语义）；Shutdown 与 [Any] 查询并发（查询在 Shutdown 后返回 NoHit/InvalidState 口径验证）；状态机单线程性断言 |
| 合规 | **`JPH::` 零感知扫描**；banned_edges 零调用扫描（Renderer/RAHI/Scene 实现头/Editor/App）；对外 API 面与父详设 §2 一致性 diff 检查；线程创建零命中（THR-R06） |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **放行标注（批次 2 叶子评审 · LEAF-BATCH2-RELEASE，2026-11-28，对标放行·推荐结论留档可人工改判）**：F-1~F-5 已放行——倾向=现状口径（方案 A 序 / App 经 GetDegradeState 拉取 / 注册表进程级保留 / 与父详设 §2 严格一致 / 逆序全量回滚）；F-1 随工单①（WR-1/T-1）裁决被动联动，不主动变更。

| # | 决策点 | 候选方案 | 联动标注 |
|---|---|---|---|
| F-1 | S1 编排序与工单①联动 | 现状方案 A 序（SyncBodies→事件→写回→PrePhysics→Step）；若工单①裁决方案 B（写回后移 S2），本序第 3 步移出——**不预设立场**，序变更为被动执行裁决 | **跨叶+跨模块联动**（writeback WR-1/stepper T-1/ECS §4.2/04 §2.3） |
| F-2 | 降级模式对外切换主动权 | ①App 经 GetDegradeState 拉取（当前口径）②状态变更事件推送 Core 总线 | 联动 world W-1/events 通知面（**跨叶联动**） |
| F-3 | 组件注册表进程级保留 | 父详设 §4.4 现状口径（保留进程级）；备选：随 Shutdown 清理（Play 快照重建代价上升） | 冻结面确认项（**冻结面联动**） |
| F-4 | 对外 API 面稳定性纪律 | 当前口径 = 与父详设 §2 严格一致；扩展（车辆/软体等 P-ARB-4）走 ARB-D06 契约扩展 | P-ARB-4 联动（**模块外联动**） |
| F-5 | Init 分步失败回滚严格度 | ①逆序全量回滚（当前口径）②失败即降级不回滚（保留部分能力） | 联动 world W-1 降级粒度（**跨叶联动**） |
