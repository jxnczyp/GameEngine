# Streaming 叶子详设：ST-5 在飞跟踪结算（inflight_tracker）——轮询回执接缝落位

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[streaming_module_detailed_design.md](../streaming_module_detailed_design.md) v1.2 §4.2② / §4.3 / §2.2 GetItemFailure 透传语义 / §5 表行 4 / §6 / §8 · 拆分唯一权威：[split_L1.md](split_L1.md) §3 ST5 行
> 决议归档：[MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)（工单包⑲：**ST-8=A** 轮询拉取主通道——零事件发布面为终态口径，Event ABI 零触碰）
> 依赖权威：[global_deps.md](../global_deps.md) v1.4 第 25 行 `streaming: [core, asset, profiler]` · 01 §3.1 · rules/engine_rules.yaml dag_edges——三处一致；缺边/冲突→登记 §9 工单，不自行回填
> 宪法锚点：ASSET-R01/R02 · API-R02/R04 · MEM-R01/R05 · THR-R01/R03/R06/R08 · DEP-R01/R02 · 01 §5.1 规则 4
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈260 行（轮询循环与状态翻转 ~90、进度结算与原子发布 ~70、失败透传登记 ~60、取消竞态协同 ~40；**≤500 达标，零豁免**——超限登记 §9 工单，不自行切割）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责

Dispatched 项的就绪跟踪与回执结算——经**轮询拉取主通道**（ST-8=A 已决议：与帧节拍对齐、零事件风暴）感知完成，状态翻转、进度结算、失败原因链透传登记。先例差异注记沿用顶层 P2-1/R2 口径：NW-ARB-5 方案 A 轮询放行先例同构，仅取 A 方向轮询形态，其 B 排除依据（事件告警红线）不外溢至本场景——ST-8 已决议 A 落定同口径（两合规候选权衡，LC-ARB-4① 口径）。

### 1.2 做什么 / 不做什么

- **做**：
  - 对 Dispatched 项轮询 Asset GetLoadState（O(在飞数)，与帧节拍对齐、零事件风暴）；
  - Completed → 项状态翻转 + 批次进度结算（**Pinned 意图已于派发时映射 LoadFlags**——ST-4 落位，此处仅状态翻转，零 Pinned 语义重复执行）；
  - Failed → 原因链**透传登记**（GetItemFailure 引用 Asset GetFailure，错误码归 0x0005 段**不转译、不复制**——FailureInfo 结构对齐 Asset §2.2 同名契约）；
  - **轮询回执接缝**：回执经类型擦除票据/Guid 定位到 ST-3 ItemRecord，进度原子发布（帧末 [Any] 可见，THR-R03）；
  - 取消竞态下的结算撕裂防护（与 ST-8 命令结算点协同——结算前原子状态比对，形态见 §9 ST-T-R3）。
- **不做**：派发（ST-4）；Unload 意图提交（ST-6——取消传播的 Dispatched 分支归 ST-6/ST-8）；事件化完成通知（**ST-8=A：零事件发布面为终态口径**，Event ABI 零触碰）；Asset 失败重试/降级（§5 表：不重试不降级——不复制 Asset §5 失败路径）；Asset 状态机复制（LoadState 枚举值零再声明、零状态翻译表——真值源单一性）。

### 1.3 允许依赖

- 模块内：ST-1（契约类型）；ST-3（状态翻转/进度原子写/票据读取——经 ST-3 公共读面）；被 ST-8 单向消费（tick ② 段）；
- 模块级：**Asset**（GetLoadState 轮询 + GetFailure 透传——DAG 合法边内）；**Core**（原子原语）——依赖面以三处权威源为准（文头）；零 Scene/Math/RAHI/Renderer 等无边模块符号。

### 1.4 禁止依赖 / 禁止调用清单

- **事件发布面（RegisterEvent/Publish 调用点 = 0——Event ABI 零触碰，ST-8=A 终态）**；
- Asset LoadState 枚举再声明/状态翻译表（零状态机复制——LoadState 真值源唯一性）；
- FailureInfo 内容复制/错误码转译（透传非复制，0x0005 段错误码零改写）；
- 文件读写原语（零自有 IO）；Asset loaders/importers 实现头（API-R02）；
- Renderer/Animation/Scene 符号（01 §5.1 规则 4）；
- 线程/Job 符号（THR-R06，ST-3=A）；**阻塞等待调用（THR-R08——轮询零阻塞）**；直接 new/delete（MEM-R01）。

---

## 2. 对外公开 API 契约

> 本叶为**模块内消费面**（被 ST-8 tick ② 段编排调用），零跨模块对外签名（对外签名唯一定义点 = ST-1 契约面；GetItemFailure 透传语义的 [Any] 出口在 ST-2，数据面经 ST-3 failureRef 定位索引）。Asset 接缝仅引用 Asset 详设在档契约（GetLoadState/GetFailure），零虚构签名。

```
// ── 轮询主通道（ST-8=A 落定；[Game]）──
fn PollInFlight(span<ItemRef> dispatchedItems) -> 结算摘要
    // [Game]；ST-8 tick ② 段调用：对 Dispatched 项逐个经 ST-3 ReadTicket 定位 →
    //  Asset GetLoadState 轮询（O(在飞数)，零事件、零阻塞——THR-R08）；逐项结果：
    //  Loading/Ready 前态 → 零动作（不翻转 StreamingItemState——细粒度进度不复制
    //  Asset 状态机，Dispatched 态项内进度经轮询映射语义见顶层 §2.2 注记）；
    //  Ready（映射 Completed）→ 结算分支；Failed → 失败分支；返回结算数供 ST-8 统计

fn SettleCompleted(item, BatchRef)                   // [Game]；完成结算：itemState 翻转 Completed
                                                     //  （经 ST-3 WriteItemState，原子 u8 写侧）+
                                                     //  批次进度原子计数更新（completed++ /
                                                     //  dispatched--——经 ST-3 计数族结算点）；
                                                     //  零 Pinned 语义重复执行（已由 ST-4 派发时映射）

fn RegisterFailure(item, BatchRef, GetFailure 引用透传)   // [Game]；失败结算：itemState 翻转 Failed +
                                                     //  failureRef 定位索引登记（ST-3 WriteFailureRef
                                                     //  ——**透传引用非复制**）+ 批次进度原子计数
                                                     //  （failed++ / dispatched--）；错误码归 Asset
                                                     //  0x0005 段不转译；零重试零降级

// ── 进度发布（[Game] 写侧 → [Any] 可见）──
fn FlushProgress(allActiveBatches)                   // [Game]；帧末触发：对有结算变更的批次经
                                                     //  ST-3 PublishProgress 统一原子发布
                                                     //  （THR-R03 可见性契约——结算点更新与发布分离）

// ── 取消竞态协同（[Game]，与 ST-8 命令结算点配对）──
fn GuardedSettle(item, BatchRef) -> 是否结算生效      // [Game]；结算前经 ST-3 原子状态比对
                                                     //  （CAS 语义：仅 itemState==Dispatched 时结算生效；
                                                     //  已被命令结算置 Cancelled → 结算丢弃，
                                                     //  返回未生效——防撕裂）
```

- **线程约束（逐 API，THR-R01）**：全部签名 = [Game]（轮询/结算/发布全在 [Game] tick 内）；读侧可见性经 ST-3 原子发布面达成（[Any] 读在 ST-3/ST-2 面，THR-R03）；无 [IO]/[Worker]/[Any] 面。
- **ABI 稳定标记**：本叶全部签名 = **internal**（模块内消费面）；Asset 接缝依赖面 = Asset 详设在档契约 GetLoadState/GetFailure（Asset 侧档位以 Asset 详设 §2.1/§2.2 为准，本叶零触碰 Asset 冻结面）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **零自有主控数据**：跟踪对象 = ST-3 ItemRecord（Dispatched 态项）的弱引用集合（轮询清单随结算/取消动态收缩），零所有权（真值唯一归 ST-3）；
- **FailureInfo 零快照**：本叶零 FailureInfo 存储（仅经 ST-3 failureRef 定位索引登记触发面；真值源在 Asset GetFailure，[Any] 出口在 ST-2 GetItemFailure 透传）——"透传引用非复制"为本叶最硬数据约束；
- **进度真值**：BatchProgress 原子计数族唯一落位 ST-3（本叶零镜像计数——防双真值源，§8 含扫描项）；
- **指针/引用约束**：零 Asset 内部 Record/cpuBlob 指针（API-R02）；零渲染/动画/场景状态对象引用（01 §5.1 规则 4）；零类型化 `AssetHandle<T>`（票据面唯一性）；零跨帧缓存轮询清单内部指针（清单为帧内重建量）；
- **内存**：轮询清单载体复用帧内池（Tag=Streaming——ST-2=C 口径）；轮询/结算路径稳态零堆分配（MEM-R05）。

---

## 4. 关键时序流程（初始化 / 更新 / 异步 / 销毁）

- **初始化**：无独立初始化时序（轮询清单随 ST-3 登记态与 ST-4 派发态动态建立）；
- **每帧轮询时序**（[Game]，ST-8 tick ② 段，先于派发 ③ 段）：PollInFlight（O(在飞数)）→ 逐项 Asset GetLoadState → Ready 项 GuardedSettle → SettleCompleted（状态翻转 + 进度结算）；Failed 项 GuardedSettle → RegisterFailure（透传登记）→ 帧末 FlushProgress 统一发布（THR-R03）；
- **异步**：本叶零异步面——异步性完全由 Asset 管线承载（[IO 线程] 读解码 → [Game 提交点] 装配 → Ready）；本叶仅有 [Game] 轮询一个无阻塞触点（完成感知 = 轮询拉取，ST-8=A 落定终态；事件候选 B 不采纳留档）；
- **销毁**（[Game]，THR-R09 关停段）：Dispatched 项停止跟踪（PollInFlight 不再被调用）→ 已有轮询回执在关停段有界超时内完成最后一轮结算（ST-8 编排）→ 轮询清单随 ST-3 ReleaseAll 一并回收。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Asset 加载失败全谱（NotFound/CorruptData/DecodeFailed 等） | GetLoadState 轮询得 Failed → GuardedSettle → RegisterFailure 原因链**透传**（GetItemFailure 引用 Asset GetFailure，错误码归 0x0005 段不转译） | 失败处置（占位/重试策略）归上层；**streaming 不重试不降级**——不复制 Asset §5 既有失败路径 |
| GetLoadState 返回票据失效（Asset 侧代际失效） | 该项视作结算异常：登记诊断计数、项维持 Dispatched 待 ST-8 关停/命令结算裁决；不自行翻转终态（零自造状态） | 逐项隔离；面板告警 |
| 取消与轮询结算竞态 | GuardedSettle 原子比对防撕裂（已被置 Cancelled → 结算丢弃） | 无撕裂、无双结算（§8 并发用例覆盖） |
| 轮询清单内项所属批次已终结 | 代际校验失败 → 跳过该项（零解引用悬空） | MEM-R04 结构性消灭兜底 |
| GetFailure 读取异常 | 透传空原因链（FailureInfo 空可选值语义），登记诊断计数；不转译不伪造错误码 | 上层按空原因链处置 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| PollInFlight | O(在飞数)（默认上限 64；每项 GetLoadState O(1)） | 与帧节拍对齐，零事件风暴 |
| SettleCompleted/RegisterFailure | O(1)/项（原子翻转 + 计数更新） | 结算点零分配 |
| FlushProgress | O(有结算变更批次数)，零分配 | 帧末统一发布 |
| 结算路径堆分配 | 稳态 0 | MEM-R05 |
| 主线程阻塞增量 | 0（轮询零阻塞等待——THR-R08；派发后零等待） | ASSET-R06/PERF-R04 不因跟踪层劣化 |

- **热点**：在飞轮询状态翻转（模块级登记热点）、进度原子计数更新；**性能风险点**：在飞轮询随 maxInFlight 线性增长（默认 64 有界，上限配置告警；节流形态见 §9 ST-T-R1）；
- **压测指标**：满容量 4160 条目（默认配置 queueCapacity 4096 + maxInFlight 64）下 Update ≤0.1ms/帧（1 万队列条目场景须 capacity≥16384 显式调容另行压测，本基准不默认覆盖）；30 分钟长跑零泄漏；queueDepth/inFlight 与 Asset QueryAssetStats 对账一致（联动口径）。

---

## 7. 序列化/持久化规则

- 无自有持久化（轮询清单/结算摘要为纯内存帧内状态）：零 schemaId、零迁移器、零版本头；失败原因链为运行时透传查询面（真值在 Asset），零落盘缓存。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 派发→轮询→Ready→结算 Completed 全链（状态翻转/进度计数/帧末发布三段一致）；GetItemFailure 透传 Asset 原因链**逐字一致（不转译断言）**——NotFound/CorruptData/DecodeFailed 注入逐例核对错误码归 0x0005 段原值 |
| 边界 | 在飞数 = 0 / = maxInFlight（64）上界轮询；Loading 中间态不翻转 StreamingItemState（零状态机复制断言）；已完成项二次轮询零重复结算（幂等）；票据失效项跳过零悬空 |
| 异常 | Asset 加载失败全谱透传（三例错误码原值 + failureRef 定位可查）；GetFailure 空原因链降级路径；结算异常诊断计数路径 |
| 并发 | 取消与轮询结算竞态无撕裂（GuardedSettle CAS 路径：Cancel 命令先落地 → 结算丢弃断言；结算先落地 → Cancel 幂等 0x0013_0003）；[Any] 读侧与 [Game] 结算/发布并发可见性（THR-R03，TSAN 干净）；FinishBatch 回收与在轮询项竞态（代际校验兜底） |
| 性能 | 满容量 4160 条目下 Update ≤0.1ms（§6 基准配置口径）；结算路径稳态零分配断言（分配探针）；inFlight 与 Asset QueryAssetStats 对账一致 |
| 合规 | **零渲染/动画状态符号扫描**（01 §5.1 规则 4）；**零事件发布面扫描（RegisterEvent/Publish 调用点 = 0——Event ABI 零触碰，ST-8=A 落定终态）**；LoadState 枚举再声明/状态翻译表 = 0（真值源单一性）；FailureInfo 内容复制 = 0 / 错误码转译 = 0（0x0005 段原值扫描）；阻塞等待调用 = 0（THR-R08）；Asset loaders/importers 实现头 include = 0（API-R02）；零线程/Job 符号（THR-R06）；直接 new/delete = 0（MEM-R01） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| ST-T-R1 | 轮询节奏：每帧全量在飞轮询（当前口径 O(在飞数)）vs 错帧节流/分桶轮询（每帧轮 1/N） | A=全量轮询（结算时延最小，maxInFlight 默认 64 有界）；B=分桶轮询（极端在飞上限下调容后开销平滑，但结算时延 +N-1 帧抖动） | 顶层 §6 风险点②、调容（capacity≥16384）场景压测 | 倾向 A（默认口径内有界；B 仅当调容后压测轮询开销占比超限时演进——登记为观察项） |
| ST-T-R2 | 失败原因链读取时点：轮询命中 Failed 即读 GetFailure 登记定位索引（当前口径）vs 帧末统一读取 | A=命中即读（失败项当帧可查，[Any] 出口时延最小）；B=帧末统一（读合并，但引入帧内二次扫描面） | ST-2 GetItemFailure 出口时延、Asset GetFailure 调用频次 | 倾向 A（失败为低频路径，逐项即时读取开销可忽略；透传非复制语义两案等价） |
| ST-T-R3 | 取消竞态协同形态：结算前原子状态比对（CAS 语义，当前口径——经 ST-3 原子 u8）vs 结算队列序号校验（帧内命令序比对） | A=原子状态比对（单点判定、与 ST-3 原子计数族同族形态）；B=序号校验（可区分"同帧先 Cancel 后回执"细分时序，但引入跨叶序号同步面） | ST-8 命令结算点、撕裂防护正确性 | 倾向 A（THR-R03 同族原子形态、零跨叶序号面；B 留作时序细分需求实证出现时提请） |
