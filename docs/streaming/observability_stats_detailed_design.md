# Streaming 叶子详设：ST-7 统计观测（observability_stats）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[streaming_module_detailed_design.md](../streaming_module_detailed_design.md) v1.2 §2.6 观测与打点面 / §4.2⑤ / §6 打点开销行与对账口径 / §8 · 拆分唯一权威：[split_L1.md](split_L1.md) §3 ST7 行
> 决议归档：[MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)（工单包⑲：ST-8=A 零事件发布面——观测面纯轮询聚合口径）
> 依赖权威：[global_deps.md](../global_deps.md) v1.4 第 25 行 `streaming: [core, asset, profiler]` · 01 §3.1 业务→Profiler 显式允许观测边（L1 基础服务组含 `Streaming → Profiler` 行）· rules/engine_rules.yaml dag_edges——三处一致；缺边/冲突→登记 §9 工单，不自行回填
> 宪法锚点：MEM-R01/R05 · THR-R01/R03/R06 · API-R02 · DEP-R01/R02（Profiler 低侵入观测边——DEP-R11 允许口径）· 01 §5.1 规则 4
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈160 行（统计聚合与原子发布 ~70、Zone 打点与守卫 ~50、对账供数 ~40；**≤500 达标，零豁免**——超限登记 §9 工单，不自行切割）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责

StreamStats 聚合与原子发布、Profiler 打点（经 Streaming→Profiler **显式允许观测边**，三处权威源在位）、PERF 面板数据源供数。纯观测面：零业务状态改写、只读聚合各叶计数。

### 1.2 做什么 / 不做什么

- **做**：
  - StreamStats 八项聚合与原子发布：queueDepth / inFlight / dispatchedTotal / completedTotal / failedTotal / cancelledTotal / starvationCount / lastTickMs（[Any] 无锁读，THR-R03；O(1) 查询）；
  - Update Zone 打点（派发/结算分段——**PROF_GUARDED 裁剪守卫覆盖全部调用点**，PF-ARB-lessons 教训①；打点开销 ≤100ns/Zone）；
  - 队列水位计数（queueDepth 聚合口径）；
  - 与 Asset QueryAssetStats 对账供数（queueDepth/inFlight 联动口径——对账数据快照面）；
  - lastTickMs 供数（真值源形态见 §9 ST-O-R2——ST-8 计时供数、本叶聚合发布）。
- **不做**：业务状态改写（只读聚合——经 ST-3 原子计数族只读聚合，零镜像写）；日志面扩展（Log 归 Core 公共面）；任何非观测边跨模块调用（Asset 面仅对账供数所涉的只读快照消费，经 ST-3/ST-8 面传递，零直调）；面板渲染（PERF 面板归上层/App 装配域，本面仅数据源）。

### 1.3 允许依赖

- 模块内：ST-1（StreamStats/StreamTickResult 类型）；ST-3（原子计数族只读聚合——层内单向消费）；被 ST-2/ST-8 单向消费；
- 模块级：**Profiler**（观测边——DAG 显式允许边，三处权威源在位：01 §3.1 L1 基础服务组行 / global_deps.md 第 25 行 / engine_rules.yaml dag_edges Streaming 行）；**Core**（原子原语）——依赖面以三处权威源为准（文头）；零 Scene/Math/RAHI/Renderer 等无边模块符号。

### 1.4 禁止依赖 / 禁止调用清单

- 除 Profiler 外一切模块符号（**观测叶零业务跨模块面**——Asset 直调 = 0，对账数据经 ST-3/ST-8 面传递）；
- **无守卫宏的 Profiler 裸调用点（教训①——PROF_GUARDED 全覆盖，零裸调用）**；
- 业务状态写入（只读面）；直接 new/delete（MEM-R01）；线程/Job 符号（THR-R06，ST-3=A）；事件发布面（RegisterEvent/Publish 调用点 = 0，ST-8=A）；渲染/动画/场景符号（01 §5.1 规则 4）。

---

## 2. 对外公开 API 契约

> 本叶为**模块内消费面**（被 ST-8 tick ⑤ 段/关停段调用；QueryStreamStats [Any] 出口经 ST-2 转发），零跨模块对外签名（对外签名唯一定义点 = ST-1 契约面）。Profiler 打点面遵从 Profiler 详设 v1.2 守卫口径。

```
// ── 聚合与发布（[Game] 写侧 → [Any] 读侧）──
fn PublishTickStats(StreamTickResult, lastTickMs)
    // [Game]；ST-8 tick ⑤ 段调用：对 ST-3 原子计数族只读聚合（queueDepth/inFlight/
    //  dispatchedTotal/completedTotal/failedTotal/cancelledTotal/starvationCount）
    //  + ST-8 供数 lastTickMs → StreamStats 快照原子发布（THR-R03——[Any] 无锁读）

fn ReadStreamStats() -> StreamStats
    // [Any]；O(1) 原子读（ST-2 QueryStreamStats 转发落点）；零分配

// ── Zone 打点（观测边内；[Game]）──
fn ZoneDispatch() / ZoneSettle()
    // [Game]；Update 派发/结算分段 Zone——PROF_GUARDED 裁剪守卫覆盖全部调用点
    //  （PF-ARB-lessons 教训①；打点开销 ≤100ns/Zone，对齐 06 §3 与 Profiler §6 口径）；
    //  调用点 = ST-8 tick ③ 段（派发）与 ② 段（结算）边界，形态见 §9 ST-O-R1

// ── 对账供数（[Game] 快照 / [Any] 读）──
fn SnapshotForReconcile() -> 对账快照
    // [Any]；queueDepth/inFlight 联动对账供数（与 Asset QueryAssetStats 口径核对——
    //  数据经 ST-3 只读聚合，零 Asset 直调；对账断言在 §8 性能用例）
```

- **线程约束（逐 API，THR-R01）**：PublishTickStats/Zone 打点 = [Game]（ST-8 tick 内）；ReadStreamStats/SnapshotForReconcile = [Any]（原子发布只读面，THR-R03 可见性契约）；无 [IO]/[Worker] 面。
- **ABI 稳定标记**：StreamStats = v1-evolving（只增，API-R03；ST-1 契约面唯一声明）；统计聚合实现 = **internal**（顶层 §2.7 总表）；本叶模块内签名 = internal；Zone 打点形态 = Profiler 详设 v1.2 守卫口径（观测边内契约，零本叶自造打点原语）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **StreamStats 快照**：模块自持单一发布快照（原子发布语义——写侧 [Game] tick ⑤ 段整帧替换、读侧 [Any] 无锁读）；**零业务计数镜像写**：全部计数真值唯一落位 ST-3 原子计数族（本面零自持第二真值源——§8 含真值源扫描项）；
- **lastTickMs**：ST-8 tick 计时供数（真值源形态见 §9 ST-O-R2），本面零自持计时器（按倾向 A 口径）；
- **生命周期**：快照自 Init 后存在，随帧发布更新，Shutdown 落账后冻结（诊断产物）；零跨帧缓存指针；
- **指针/引用约束**：零 Asset 内部指针（API-R02）；零渲染/动画/场景状态引用（01 §5.1 规则 4）；聚合读面仅 ST-3 原子计数族值语义读取；
- **内存**：快照与 Zone 上下文（Tag=Streaming 口径，经 Core 堆面/FrameArena）；全路径稳态零堆分配（MEM-R05）。

---

## 4. 关键时序流程（初始化 / 更新 / 异步 / 销毁）

- **初始化**：无独立初始化时序（快照零值就绪；Zone 守卫态随 Profiler 模块装配——晚于 Profiler::Init 的 DAG 边向由模块级装配序保证，本叶零装配逻辑）；
- **每帧更新时序**（[Game]，ST-8 tick ⑤ 段）：Zone 段边界打点（②③ 段）→ PublishTickStats（只读聚合 + 原子发布）→ 帧 [Any] 查询面可见（THR-R03）；
- **异步**：本面零异步面（纯同步聚合/打点）；
- **销毁**（[Game]，THR-R09 关停段）：ST-8 关停段统计落账调用（诊断产物——最终 StreamStats 冻结发布）→ 随模块释放；Profiler 打点在关停段零新增 Zone（守卫态收尾）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Profiler 打点异常 | 打点面由 PROF_GUARDED 守卫隔离——裁剪态零调用、异常态逐点隔离（Profiler 面契约）；本面零因打点失败改写业务状态 | 观测失效不拖累调度（观测边低侵入口径） |
| 聚合源计数异常（ST-3 计数族越界/回绕） | 聚合面饱和钳制（u32/u64 上限饱和），不崩溃 | 面板数据可信度告警（诊断计数） |
| 对账不一致（queueDepth/inFlight 与 Asset QueryAssetStats 失配） | 对账断言在测试面拦截；运行时零强校验（零业务扰动） | 诊断产物记录；差异调查归测试/开发期 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Zone 打点开销 | ≤100ns/Zone（对齐 06 §3 与 Profiler §6 口径） | PROF_GUARDED 全覆盖 |
| PublishTickStats | O(1) 聚合（八项计数族读）+ 原子发布 | tick ⑤ 段，≤0.1ms 预算组成部分 |
| ReadStreamStats / SnapshotForReconcile | O(1)，零分配 | [Any] 面板高频路径 |
| 全路径堆分配 | 稳态 0 | MEM-R05 |

- **热点**：原子发布快照（帧频写、[Any] 高频读）；**复杂度**：全操作 O(1)；
- **压测指标**：满容量 4160 条目（默认配置 queueCapacity 4096 + maxInFlight 64）下 Update ≤0.1ms/帧（1 万队列条目场景须 capacity≥16384 显式调容另行压测，本基准不默认覆盖）；Update Zone 时长与 lastTickMs **对账一致**（回归基准项）；queueDepth/inFlight 与 Asset QueryAssetStats 联动对账一致；30 分钟长跑零泄漏；[Any] 面板轮询与 [Game] 发布并发 TSAN 干净。

---

## 7. 序列化/持久化规则

- 无自有持久化（StreamStats/诊断计数为诊断产物，非兼容承诺接口——internal 口径）：零 schemaId、零迁移器、零版本头；零 .guid 元文件操作；面板数据零落盘契约（上层面板域自决）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 五段 tick 后 StreamStats 八项逐项与 ST-3 计数族真值一致（零镜像偏差）；StreamTickResult（dispatchedThisTick/releasedThisTick）逐帧累计与 total 族对账；lastTickMs 供数链一致 |
| 边界 | 计数饱和钳制（u64 total 族回绕语义）；零调度帧（空 tick）发布零值快照；关停落账快照冻结 |
| 异常 | Profiler 裁剪态（守卫关闭）全路径零打点调用且零行为差异；聚合源越界钳制路径；打点异常隔离（业务状态零扰动断言） |
| 并发 | [Any] ReadStreamStats/SnapshotForReconcile 与 [Game] PublishTickStats 并发（THR-R03 快照原子性，TSAN 干净——读侧零撕裂混合态快照） |
| 性能 | Zone 打点 ≤100ns/Zone（回归基准）；Update Zone 时长与 lastTickMs 对账一致；queueDepth/inFlight 与 Asset QueryAssetStats 联动对账一致；满容量 4160 条目下 Update ≤0.1ms（§6 基准配置口径） |
| 合规 | **零渲染/动画状态符号扫描**（01 §5.1 规则 4）；**Profiler 调用点经裁剪守卫且总数审计（教训①——裸调用点 = 0）**；Asset 直调 = 0（对账数据经 ST-3/ST-8 面传递）；业务状态写入 = 0（只读面扫描）；ST-3 计数族以外的第二计数真值源 = 0（真值源单一性扫描）；零线程/Job 符号（THR-R06）；零事件发布面（ST-8=A）；直接 new/delete = 0（MEM-R01） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| ST-O-R1 | Update Zone 打点粒度：派发/结算两分段独立 Zone（顶层 §2.6"派发/结算分段"口径）vs 单 Update 总 Zone | A=两分段 Zone（分段耗时可归因——③ 派发与 ② 结算对账分离）；B=单总 Zone（打点开销最小，但归因丧失） | ST-8 tick ②③ 段边界、§8 性能用例（Update Zone 与 lastTickMs 对账） | 倾向 A（对账用例依赖分段归因；打点开销预算内两 Zone 可承受） |
| ST-O-R2 | lastTickMs 真值源：ST-8 自持计时供数、本面仅聚合发布（当前口径）vs Profiler Zone 时长回读 | A=自持计时供数（单点真值，对账断言放测试面——Zone 回读仅作交叉核对）；B=Zone 回读（对账天然一致，但引入 Profiler 读面耦合与观测失效时统计空窗） | §8 性能用例、观测边耦合面 | 倾向 A（观测失效不拖累统计——A 在 Profiler 裁剪态仍完整；B 留作对账分歧实证时交叉核对位） |
| ST-O-R3 | 对账供数形态：SnapshotForReconcile 专用快照面（当前）vs QueryStreamStats 单面复用 | A=专用快照面（对账字段集与面板字段集解耦演进）；B=单面复用（零新增面，但 v1-evolving 字段集与对账口径耦合） | PERF 面板数据源、Asset 对账口径 | 倾向 A（对账口径变更不牵动面板面；两案均零跨模块新增边，为 internal 面内部形态） |
