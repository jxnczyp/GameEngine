# Streaming 叶子详设：ST-8 tick 编排器（tick_orchestrator）——预算调度 [Game] tick 落位

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[streaming_module_detailed_design.md](../streaming_module_detailed_design.md) v1.2 §4.2 全段 / §2.4 生效时点落名 / §4.4 关停全段（THR-R09）/ §6 Update 预算行 / §8 · 拆分唯一权威：[split_L1.md](split_L1.md) §3 ST8 行
> 决议归档：[MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)（工单包⑲：**ST-3=A** 零专属线程零 Job——全部调度 [Game] tick 内，候选 B 专属调度线程否决留档）
> 依赖权威：[global_deps.md](../global_deps.md) v1.4 第 25 行 `streaming: [core, asset, profiler]` · 01 §3.1 · rules/engine_rules.yaml dag_edges——三处一致；缺边/冲突→登记 §9 工单，不自行回填
> 宪法锚点：THR-R01/R06/R08/R09 · MEM-R01/R05 · API-R03 · DEP-R01/R02 · 01 §5.1 规则 4
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈260 行（命令结算队列 ~80、五段编排与预算决定/断言挂点 ~90、关停段编排 ~70、幂等与生效时点协同 ~20；**≤500 达标，零豁免**——超限登记 §9 工单，不自行切割；潜在超限裁剪方向预留见 §9 ST-OR-R3，非本叶自行决策）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责

[Game] tick **每帧唯一调度入口的编排**——命令结算→在飞轮询→预算派发→驻留评估→统计发布五段时序编排 + 关停段（THR-R09 streaming 段）编排；命令结算队列所有权。**预算调度落位叶**：dispatchPerTick 预算值在此决定（StreamConfig 值或 ST-6 策略覆盖值）并传入 ST-4 切片。本叶仅编排与预算决定，零段内具体逻辑。

### 1.2 做什么 / 不做什么

- **做**：
  - **命令结算队列**（所有权归本叶）：UpdatePriority/Cancel 调用即登记（经 ST-2 转发入口）、Update ① 结算点统一生效——帧内多次变更以登记序最后一次为准（R2/建-3 落名口径）；**零跨线程队列**（[Game] 单写者）；
  - Update 五段编排（① 命令结算 → ② 调 ST-5 轮询 → ③ 调 ST-4 预算派发——预算值经 ST-6 EffectiveDispatchBudget 决定后传入 DispatchSlice → ④ 调 ST-6 驻留评估 → ⑤ 调 ST-7 统计发布）；
  - 帧末进度原子发布触发（经 ST-5 FlushProgress / ST-3 PublishProgress——THR-R03）；
  - **关停段编排**（THR-R09）：停产帧拒绝新提交（Busy，经 ST-2 停产态）→ Queued 全部置 Cancelled（纯内存，经 ST-3）→ Dispatched 停止跟踪 + Unload 意图（经 ST-6 ShutdownUnloadPass）→ 在飞轮询结算（有界超时——形态见 §9 ST-OR-R2）→ 统计落账（经 ST-7，诊断产物）——析构序先于 Asset，关停段零 Asset 调用越序；
  - Update 单写者违规断言挂点。
- **不做**：具体段逻辑（切片/轮询/意图提交分别在 ST-4/ST-5/ST-6，本叶仅编排与预算决定）；接口转发（ST-2）；台账结构操作直写（经 ST-3 公共面）；线程创建/Job 提交（**零专属线程、零 Job——ST-3=A 落定终态**，全部调度在 [Game] tick 内）；Asset/Profiler 直接符号（派发/轮询/意图/打点分别经 ST-4/ST-5/ST-6/ST-7 承载）。

### 1.3 允许依赖

- 模块内：ST-1（契约类型）；ST-3（命令结算落地：优先级改写/出队/终结回收）；ST-4/ST-5/ST-6/ST-7（四段编排调用）——层内边集见 split_L1 §2 图，全部单向；
- 模块级：依赖经层内叶间接落在 {Core} 内——依赖面以三处权威源为准（文头）；**零 Asset/Profiler 直达符号**；零 Scene/Math/RAHI 等无边模块符号。

### 1.4 禁止依赖 / 禁止调用清单

- Asset/Profiler 直接符号（编排叶零跨模块直达——含 GetLoadState/UnloadErased/Zone 打点原语，分别经 ST-5/ST-6/ST-7 承载）；
- **std::thread/JobSystem Submit 任何符号（THR-R06，ST-3=A 落定终态；候选 B 专属调度线程否决留档——未来若提请仍须独立仲裁，触 THR-R06/04 §2.1/Core §1.2 三冻结面）**；
- 阻塞等待（THR-R08——派发后零等待）；事件发布面（RegisterEvent/Publish 调用点 = 0，ST-8=A）；
- Renderer/Animation/Scene 符号（01 §5.1 规则 4）；直接 new/delete（MEM-R01——结算队列经 Core 堆面 Tag=Streaming）；LOD/分区策略原语（ST-ARB-7 扩权出口）。

---

## 2. 对外公开 API 契约

> 本叶为**模块内消费面**（被 ST-2 转发承接调用），零跨模块对外签名（对外签名唯一定义点 = ST-1 契约面；Update/UpdatePriority/Cancel/Shutdown 经 ST-2 实现落位至此编排）。

```
// ── 命令登记入口（[Game]；经 ST-2 转发）──
fn EnqueuePriorityCommand(StreamBatchHandle, StreamPriority) -> ErrorCode
    // [Game]；调用即登记入结算队列（终态预判经 ST-3——终态批次登记即返回
    //  0x0013_0003 幂等回执不告警；代际失效 → 0x0013_0004）；生效时点 =
    //  Update ① 结算点统一生效；零跨线程队列（[Game] 单写者）

fn EnqueueCancelCommand(StreamBatchHandle) -> ErrorCode
    // [Game]；同上（登记受理；Queued/Dispatched 分支语义结算在 ① 段落点）

// ── 五段编排（[Game]；ST-2 Update 单调用点落位）──
fn Tick(StreamTickDesc) -> StreamTickResult
    // [Game]；**每帧唯一调度入口编排**（App 主循环装配点经 ST-2 调用）：
    //  ① 命令结算：按登记序逐条落地（经 ST-3 ApplyPriority / EnqueueCancelFromQueued /
    //     Cancel Dispatched 分支 → ST-6 SubmitUnloadIntentOnCancel）——帧内多次变更
    //     以登记序最后一次为准（可判定语义）；
    //  ② 在飞轮询：ST-5.PollInFlight（Zone 结算段边界）；
    //  ③ 预算派发：ST-6.EffectiveDispatchBudget(configValue) 决定预算值（**预算调度
    //     落位**——StreamConfig 值或策略覆盖值）→ ST-4.DispatchSlice(budget, inFlight...)
    //     （Zone 派发段边界）；
    //  ④ 驻留策略评估：ST-6 供数核对（零自持账本口径）；
    //  ⑤ 统计发布：ST-7.PublishTickStats（含 lastTickMs 供数——真值源形态 §9 ST-O-R2
    //     倾向 A 口径）；
    //  帧末：进度原子发布触发（ST-5.FlushProgress → ST-3.PublishProgress，THR-R03）；
    //  总预算 ≤0.1ms @满容量 4160 条目；零阻塞等待（THR-R08——派发后不等待）；
    //  Update 总预算 ≤0.1ms @满容量 4160 条目（默认配置 queueCapacity 4096 +
    //  maxInFlight 64；1 万队列条目场景须 capacity≥16384 显式调容另行压测）

// ── 关停段编排（THR-R09 streaming 段；[Game]；经 ST-2 Shutdown 触发）──
fn OrchestrateShutdown() -> 关停统计摘要
    // [Game]；① Queued 全部置 Cancelled（纯内存，经 ST-3——零 Job 撤销需求）；
    //  ② Dispatched 停止跟踪 + Unload 意图（经 ST-6.ShutdownUnloadPass——仅临时态，
    //     Pinned 资源不动 ASSET-R03）；
    //  ③ 在飞轮询结算（有界超时——形态见 §9 ST-OR-R2）；
    //  ④ 统计落账（经 ST-7，诊断产物）；析构序先于 Asset（关停段零 Asset 调用
    //     越序——全部 Asset 交互在 Asset Shutdown 前完成）

// ── 合规断言挂点（Debug）──
fn AssertSingleWriter()
    // [Game]；Update/Tick 单写者违规断言挂点（双线程调用 = 违规断言触发——§8 并发用例）
```

- **线程约束（逐 API，THR-R01）**：全部签名 = [Game]（登记/五段编排/关停/断言全在 [Game] tick 或关停段内，零 Job 提交——ST-3=A 落定终态）；无 [IO]/[Worker]/[Any] 面（[Any] 读侧经 ST-3/ST-7 原子发布面）。
- **ABI 稳定标记**：本叶全部签名 = **internal**（模块内消费面）；StreamTickDesc/StreamTickResult = v1-evolving（只增，ST-1 唯一声明）；命令结算队列结构 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **命令结算队列（本叶唯一所有权数据）**：帧内命令登记队列（[Game] 单写者；有界形态——容量与溢出处置形态见 §9 ST-OR-R1）；队列元素 = 值语义命令记录（handle + 命令类别 + 登记序号），零外部状态指针；
- **预算决定中间量**：帧内临时值（EffectiveDispatchBudget 结果 → DispatchSlice 入参），零缓存；
- **零台账所有权**：批次/项数据唯一归 ST-3（本叶仅经 ST-3 公共面落地命令）；零 Asset 侧任何状态镜像；
- **生命周期**：结算队列随 Init 就绪 → 帧内登记/结算（每帧清空复用）→ Shutdown 残余命令随关停段一并裁决 → 随模块释放；
- **指针/引用约束**：零 Asset 内部指针（API-R02）；零渲染/动画/场景状态引用（01 §5.1 规则 4）；零跨帧缓存命令记录/派发计划内部指针（顶层 §3.1 禁止持有同源）；
- **内存**：结算队列分配 Tag=Streaming（ST-2=C 口径，经 Core 堆面）；tick 路径稳态零堆分配（MEM-R05——队列复用）。

---

## 4. 关键时序流程（初始化 / 更新 / 异步 / 销毁）

- **初始化**：无独立初始化时序（结算队列随 ST-3 Reserve 就绪；断言挂点随 Debug 构建装配）；
- **每帧五段时序**（[Game]，App 主循环装配点经 ST-2 → Tick）：
  ① 命令结算（登记序落地——优先级改写/Queued 纯出队/Dispatched 取消 Unload 意图）→ ② 在飞轮询（ST-5）→ ③ 预算派发（ST-6 供数决定预算 → ST-4 切片）→ ④ 驻留评估（ST-6）→ ⑤ 统计发布（ST-7）；帧末进度原子发布触发（THR-R03）；
- **异步**：本叶零异步面（**零专属线程、零 Job——ST-3=A 落定终态**；异步性完全由 Asset 管线承载；C-ARB-6"资源模块自建 IO 线程"先例方向不外溢本模块——PF-ARB-lessons 教训②适用域核对注记维持）；
- **销毁**（[Game]，THR-R09）：OrchestrateShutdown 全段（Queued 清理零开销 → Dispatched 停止跟踪 + Unload 意图 → 在飞轮询结算有界超时 → 统计落账）→ 析构先于 Asset（模块逆序析构）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 关停期提交 | 通用段 Busy 拒绝（ST-2 停产态前置拦截；残余登记命令随关停段裁决） | 关停不阻塞（THR-R08/R09） |
| 命令登记队列溢出（帧内登记量超界） | 超界命令当帧拒收（具名失败，复用 Core 通用段）+ 告警计数；已登记命令序完整性不受损（形态见 §9 ST-OR-R1） | 上层下一帧重登记；不崩溃、零序错乱 |
| 段内失败（ST-4 派发拒绝/ST-5 结算异常/ST-6 意图拒绝） | 逐段逐项隔离计数（各叶面已隔离），编排面不中断五段推进 | 五段独立性——单段异常不拖垮其余段 |
| 关停在飞结算超界（有界超时耗尽） | 残余 Dispatched 项按停止跟踪处置落账（不阻塞关停） | 诊断产物记录；零悬挂 |
| Update 单写者违规（双线程调用） | Debug 违规断言触发（AssertSingleWriter 挂点） | 开发期拦截；Release 构建按单写者契约执行 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Tick 五段总预算 | ≤0.1ms @满容量 4160 条目（queueCapacity 4096 + maxInFlight 64） | PERF-R02 Game 线程 8ms 预算占比 ≤1.25%（单帧）；1 万队列条目场景须 capacity≥16384 显式调容另行压测，本基准不默认覆盖 |
| 命令结算 | O(登记命令数)（登记序落地，零分配） | 帧内复用队列 |
| 阻塞等待增量 | 0（THR-R08——派发后零等待） | ASSET-R06/PERF-R04 不因编排层劣化 |
| 编排路径堆分配 | 稳态 0 | MEM-R05 |

- **热点**：命令结算落地（风暴场景）、五段转发开销（直调透传 ≤100ns 级/段）；**性能风险点**：优先级风暴（每帧 1000 次 UpdatePriority）下 ① 段落地开销（有界队列 + 登记序落地 O(登记数)）；
- **压测指标**：满容量 4160 条目稳态 tick 全程 Update ≤0.1ms/帧；优先级风暴（每帧 1000 次）TSAN 干净且派发序语义不变；取消风暴（1000 项）纯出队开销可忽略；30 分钟长跑零泄漏 + 编排路径稳态零堆分配（MemTag 速率表）；生效时点可判定（同帧多次变更以登记序最后一次为准，逐帧观测断言）。

---

## 7. 序列化/持久化规则

- 无自有持久化（结算队列/编排状态为纯内存帧内/关停期状态）：零 schemaId、零迁移器、零版本头；关停统计摘要为诊断产物非兼容承诺接口（internal）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 五段编排全链顺序断言（①→②→③→④→⑤ 调用序 + 帧末发布）；**生效时点落名用例（顶层 R2/建-3 落位）**：同帧多次 UpdatePriority/Cancel 调用后经 ① 结算点统一生效、以登记序最后一次为准（逐帧观测断言——不存在调用即翻转/结算序歧义）；预算决定链（StreamConfig 值 ↔ ST-6 覆盖值切换逐帧对账） |
| 边界 | dispatchPerTick=1 每帧恰派发一项（③ 段预算链）；命令队列容量边界（容量内全受理/超界拒收计数）；关停期 Busy；关停段在飞结算有界超时耗尽路径；零命令帧（空 ① 段直通） |
| 异常 | 关停期提交 → Busy；段内异常隔离（单段异常五段推进不断续断言）；关停在飞结算超界残余处置落账 |
| 并发 | **Update 单写者断言（双线程调用 = 违规断言触发）**；登记与结算同帧竞态（登记序可判定——TSAN 干净）；关停段与关停期登记竞态（停产态拦截零漏登） |
| 性能 | 满容量 4160 条目下 Update ≤0.1ms（§6 基准配置口径）；优先级风暴（每帧 1000 次）派发序语义不变；编排路径稳态零分配断言（分配探针） |
| 合规 | **零渲染/动画状态符号扫描**（01 §5.1 规则 4）；**零线程/Job 符号（std::thread/JobSystem Submit 调用点 = 0——THR-R06，ST-3=A 落定终态；候选 B 否决留档）**；Asset/Profiler 直达符号 = 0（派发/轮询/意图/打点经 ST-4/ST-5/ST-6/ST-7）；零事件发布面（RegisterEvent/Publish = 0，ST-8=A）；阻塞等待 = 0（THR-R08）；直接 new/delete = 0（MEM-R01）；台账直写 = 0（命令落地全部经 ST-3 公共面——单写面扫描） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| ST-OR-R1 | 命令结算队列容量形态：有界环形队列（登记即计，溢出当帧拒收 + 告警计数，当前口径）vs 无界队列 | A=有界 + 溢出拒收（稳态零堆分配可控、风暴有上界）；B=无界（零拒收语义，但违 MEM-R05 稳态零分配口径且风暴无上界） | 优先级风暴压测、上层重登记语义 | 倾向 A（拒收+告警为可判定降级路径；容量值取 StreamConfig.queueCapacity 同量级，具体值登记为调参项非裁决项） |
| ST-OR-R2 | 关停在飞轮询结算有界超时形态：固定帧数上限（确定性）vs 毫秒时间预算（贴 THR-R08 预算语义） | A=固定帧数上限（关停耗时确定性、可判定测试）；B=毫秒预算（自适应在飞规模，但关停时长不确定） | THR-R09 关停段、THR-R08 预算口径、§8 边界用例 | 倾向 A（关停确定性优先；帧数上限与在飞上限联动取值——默认 maxInFlight 64 对应单帧结算即可完成，上限为极端调容兜底） |
| ST-OR-R3 | 关停段编排编译单元：独立编译单元（split_L1 §3 ST8 预留的潜在超限裁剪方向）vs 并入主编排单元 | A=独立编译单元（行数余量与可读性、关停路径单测隔离）；B=并入（少一个编译单元，主编排文件膨胀） | 本叶行数红线（≤500 零豁免）、关停段单测组织 | 倾向 A（**仅当精细产出逼近 500 行红线时行使**——当前预估 260 行余量充足，登记为预留裁剪方向观察项，行使时同步知会 guardian，非本叶自行切割行为） |
