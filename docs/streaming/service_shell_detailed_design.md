# Streaming 叶子详设：ST-2 服务外壳（service_shell）——StreamingSys 服务接口注入落位

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[streaming_module_detailed_design.md](../streaming_module_detailed_design.md) v1.2 §2.1/§2.2/§2.3/§2.4/§2.5/§4.1/§4.4 · 拆分唯一权威：[split_L1.md](split_L1.md) §3 ST2 行
> 决议归档：[MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)（工单包⑲：ST-1=A / ST-2=C / ST-3=A / ST-4=A / ST-8=A 已结项）
> 依赖权威：[global_deps.md](../global_deps.md) v1.4 第 25 行 `streaming: [core, asset, profiler]` · 01 §3.1 · rules/engine_rules.yaml dag_edges——三处一致；缺边/冲突→登记 §9 工单，不自行回填
> 宪法锚点：API-R01/R02/R04/R05 · MEM-R01/R04/R05 · THR-R01/R03/R06/R09 · DEP-R01/R02 · 01 §5.1 规则 4
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈200 行（接口声明与注入承接 ~60 + Init/Shutdown ~60 + Submit/查询转发 ~50 + 命令登记转发 ~30；**≤500 达标，零豁免**——超限登记 §9 工单，不自行切割）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责

承载 **StreamingSys 抽象服务接口**（App/装配层启动时注入的接口指针形态，G-ARB-20261128-1 推荐方案 B 承载；**ST-1=A 已决议 = App→Streaming 边维持未登记，服务注入为落定主通道**，2026-11-29 归档 MODULE-BATCH-ARB11-19），实现接口 → 模块内部各面的纯转发；持有 Init/Shutdown 生命周期编排调用。本叶 = 模块对外唯一门面，零决策、零状态改写。

### 1.2 做什么 / 不做什么

- **做**：
  - StreamingSys 抽象接口声明与实现（注入承接点——App 装配期注入，装配态后冻结；ST-1=A：层内无静态直调 App 面承接）；
  - Init：调用 ST-3 请求表/池空闲链预分配（GeneralHeap，MemTag=Streaming——ST-2=C 落定值）+ 配置校验分流（容量/在飞/派发预算非零；失败不进入服务态）；依赖时序晚于 Asset::Init（DAG 边向）；预算 <1ms；
  - Shutdown：触发 ST-8 关停段编排（THR-R09 streaming 段；析构序先于 Asset——模块逆序析构，关停段在 Asset Shutdown 前完成全部 Asset 交互）；
  - Submit：入参校验分流（0x0013_0001）→ ST-3 登记（O(n 登记) 零 IO ≤2µs/条）；
  - GetBatchState / GetItemFailure / QueryStreamStats 查询转发（[Any]，THR-R03）；
  - UpdatePriority / Cancel 命令**登记**转发至 ST-8 结算队列（生效时点 = Update ① 命令结算点统一生效，本叶不直接改状态——违 §4.2① 单写面口径即违规）；
  - Update 单调用点转发至 ST-8（App 主循环装配点调用）；
  - SetResidencyPolicy 转发（参数校验归 ST-6）。
- **不做**：任何调度决策；任何请求状态直接改写（全部转发）；配置语义解释；帧循环编排（Update 调用时点归 App 主循环装配点）；静态直调边承接（ST-1=A：无边，不声称"已在 DAG"，不提请边登记）；轮询/派发/打点（分别归 ST-5/ST-4/ST-7）。

### 1.3 允许依赖

- 模块内：ST-1（契约面）；ST-3（Init 预分配 / Submit 登记 / 查询数据面）；ST-8（命令登记 / Update 编排 / Shutdown 触发）——层内单向边集见 split_L1 §2 图，零反向边；
- 模块级：依赖面以三处权威源为准（文头）——本叶实现经层内叶间接落在 {Core} 内（容器/Result/通用错误段）；**零 Asset/Profiler 直达符号**（派发/轮询/打点分别归 ST-4/ST-5/ST-7）；零 Scene/Math/RAHI 等无边模块符号。

### 1.4 禁止依赖 / 禁止调用清单

- Asset/Profiler 直接符号（含 GetLoadState/GetFailure/UnloadErased/LoadChunked——本叶零跨模块直达，全部经 ST-4/ST-5/ST-6/ST-7 承载）；
- 任何请求状态直接改写（绕过 ST-8 结算队列 = 违 §4.2① 单写面口径）；
- 线程创建/Job 提交符号（THR-R06；ST-3=A 零专属线程落定终态——std::thread/JobSystem Submit 调用点 = 0）；
- 事件发布面（RegisterEvent/Publish 调用点 = 0，ST-8=A 终态口径）；
- 通用段之外的自造错误码（Busy/InvalidParam 等复用 Core 通用段 0x0001；0x0013 段仅 ST-1 子表登记值）；
- 直接 new/delete（MEM-R01——Init 预分配一律经 Core 堆面 + Tag=Streaming）；渲染/动画/场景符号（01 §5.1 规则 4）。

---

## 2. 对外公开 API 契约

> 本叶 = 模块**跨模块对外签名实现落位叶**：对外签名唯一定义点 = ST-1 契约面（v1-frozen 组注记见其 §2.1/§2.3），本叶按总表线程标注实现，零自造标注、零签名增删。

```
// ── 注入承接接口 StreamingSys（App 装配期注入；ST-1=A 落定主通道）──
interface StreamingSys {            // 抽象接口指针形态注入；装配态后冻结（成员零再增删）
  fn Init(StreamConfig) -> Result<void>                 // [Game]；见 §2.1
  fn Shutdown()                                         // [Game]；见 §2.1
  fn Submit(span<const StreamRequestDesc>) -> Result<StreamBatchHandle>   // [Game]
  fn GetBatchState(StreamBatchHandle) -> BatchProgress  // [Any]；THR-R03
  fn GetItemFailure(StreamBatchHandle, u32) -> Result<FailureInfo>        // [Any]；THR-R03
  fn Update(StreamTickDesc) -> StreamTickResult         // [Game]；每帧唯一调度入口转发
  fn UpdatePriority(StreamBatchHandle, StreamPriority) -> ErrorCode       // [Game]；登记转发
  fn Cancel(StreamBatchHandle) -> ErrorCode             // [Game]；登记转发
  fn SetResidencyPolicy(ResidencyPolicy) -> ErrorCode   // [Game]；校验归 ST-6
  fn QueryStreamStats() -> StreamStats                  // [Any]；ST-7 供数
}
```

### 2.1 Init / Shutdown（生命周期编排调用）

```
fn Init(StreamConfig) -> Result<void>    // [Game]；时序晚于 Asset::Init（DAG 边向）；
                                         //  ① 配置校验分流：queueCapacity==0 / maxInFlight==0 /
                                         //     dispatchPerTick==0 → Result{0x0013_0001 分流语义
                                         //     （配置非法归参数非法族）}，失败不进入服务态；
                                         //  ② ST-3 预分配（GeneralHeap，Tag=Streaming——ST-2=C）；
                                         //  ③ 置服务态；预算 <1ms（纯内存，零 IO 零线程创建）
fn Shutdown()                            // [Game]；① 置停产态（此后 Submit → 通用段 Busy）；
                                         //  ② 触发 ST-8 关停段编排（THR-R09：Queued 全置
                                         //  Cancelled → Dispatched 停止跟踪 + Unload 意图经
                                         //  ST-6 → 在飞轮询结算有界 → 统计落账）；③ 释放台账
                                         //  （经 ST-3 回收面）；析构序先于 Asset
```

### 2.2 Submit 与查询面转发

```
fn Submit(span<const StreamRequestDesc>) -> Result<StreamBatchHandle>
    // [Game]；入参校验分流（Guid::Null / weight<0 或 NaN / 空批次 / 意图与参数矛盾
    //  → 0x0013_0001 整批拒绝）→ 服务态判定（关停态 → 通用段 Busy）→ ST-3 登记
    //  （同批同 Guid 去重合并；queueCapacity 满整批拒绝 0x0013_0002，不部分接受）；
    //  O(n 登记) 零 IO ≤2µs/条（ST-3 面预算，本叶转发零附加分配）
fn GetBatchState(StreamBatchHandle) -> BatchProgress       // [Any]；O(1)；转发 ST-3 原子计数族；
                                                           //  代际失效 → 全零进度不告警（MEM-R04 结构性消灭）
fn GetItemFailure(StreamBatchHandle, u32) -> Result<FailureInfo>
    // [Any]；转发 ST-3 failureRef 定位索引 → Asset GetFailure 透传（ST-3 只存索引，
    //  真值源在 Asset；错误码归 0x0005 段不转译、不复制）
fn QueryStreamStats() -> StreamStats                       // [Any]；O(1)；转发 ST-7 聚合读面
```

### 2.3 命令登记转发与 Update 转发

```
fn UpdatePriority(StreamBatchHandle, StreamPriority) -> ErrorCode
    // [Game]；终态批次幂等回执判定（0x0013_0003，不告警）经 ST-3 预判 → 登记 ST-8 结算队列
    //  （返回登记受理码）；生效时点 = Update ① 命令结算点统一生效（R2/建-3 落名口径）
fn Cancel(StreamBatchHandle) -> ErrorCode                  // [Game]；同上（终态幂等 0x0013_0003）
fn Update(StreamTickDesc) -> StreamTickResult              // [Game]；单调用点转发 ST-8.Tick 编排；
                                                           //  本叶零编排逻辑、零段内决策
```

- **线程约束（逐 API，THR-R01）**：Init/Shutdown/Submit/Update/UpdatePriority/Cancel/SetResidencyPolicy = [Game]；GetBatchState/GetItemFailure/QueryStreamStats = [Any]（原子发布只读，THR-R03 可见性契约）；无 [IO]/[Worker] 面（ST-3=A）。
- **ABI 稳定标记**：StreamingSys 接口成员与全部转发签名 = v1-frozen（对齐 ST-1 总表）；注入承接形态 = G-ARB-20261128-1 方案 B 承载（ST-1=A 落定），接口成员冻结后只经 v1-evolving 只增通道演进（API-R03）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- 本叶**零台账数据所有权**：注入接口实现为无状态转发体（仅持服务态标志位 + ST-3/ST-8 编排句柄）；请求表/BatchRecord/ItemRecord/SlotGeneration 所有权唯一归 ST-3；
- 服务态生命周期：未装配（注入前）→ 初始化中（Init ② 段）→ 服务态 → 停产态（Shutdown ① 段）→ 已释放（③ 段）；态迁移全部 [Game] 单写者；注入指针生命周期 = 装配层保证存活期覆盖模块运行期（装配态后冻结，零热插拔语义）；
- 指针/引用约束：零缓存请求状态/批次数据引用（查询即转发，零快照复制）；零 Asset 内部指针（API-R02）；零渲染/动画/场景状态引用（01 §5.1 规则 4）；
- 内存：本叶稳态零堆分配（MEM-R05）；Init 预分配归属 Tag=Streaming（记账落位 ST-3，本叶零自造 Tag）。

---

## 4. 关键时序流程（初始化 / 更新 / 异步 / 销毁）

- **初始化**（[Game]）：App 装配期注入 StreamingSys 接口指针（ST-1=A 主通道）→ Init ① 配置校验分流（失败不进入服务态，上层修正重试）→ ② ST-3 预分配（Tag=Streaming）→ ③ 置服务态。等待点：无（同步完成）；
- **更新**（[Game]，App 主循环装配点）：Update → ST-8 五段编排（① 命令结算 → ② ST-5 轮询 → ③ ST-4 预算派发 → ④ ST-6 驻留评估 → ⑤ ST-7 统计发布）；本叶仅转发，帧内 UpdatePriority/Cancel 以登记序最后一次生效（结算点统一生效）；
- **异步**：本叶零异步面（派发执行在 Asset 管线、完成感知 = ST-5 轮询主通道——ST-8=A 落定终态；零事件发布）；
- **销毁**（[Game]，THR-R09）：Shutdown ① 停产态（提交 → Busy）→ ② ST-8 关停段（零 Asset 调用越序——全部 Asset 交互在 Asset Shutdown 前完成）→ ③ ST-3 回收 → 析构（先于 Asset，模块逆序析构）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Init 配置非法（容量/在飞/派发预算 = 0） | Result{0x0013_0001 族}，失败不进入服务态 | 上层修正重试；零残留（未预分配） |
| 关停期 Submit | 通用段 Busy 拒绝 | 关停不阻塞（THR-R08/R09） |
| 注入缺失/未装配即调用 | 具名失败返回（未初始化态码，复用 Core 通用段）；Debug 断言挂点 | 装配层补注；不崩溃 |
| 重复 Init / 双注入 | 幂等拒绝（已初始化态返回）+ Debug 断言（形态裁定见 §9 ST-S-R3） | 不崩溃、零状态破坏 |
| Submit 入参非法 | 0x0013_0001 整批拒绝 | 无半批残留；上层修正重试 |
| 队列满（queueCapacity 满） | 0x0013_0002 整批拒绝（经 ST-3 判定） | 上层按优先级裁剪后重提交 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 转发附加开销 | 直调透传（≤100ns 级/调用），零逻辑分支热点 | 纯转发叶，零决策 |
| Init | <1ms（纯内存预分配） | 顶层 §4.1 |
| Submit 转发 | O(n 登记) ≤2µs/条（真值在 ST-3 面） | 零附加分配 |
| 查询转发 | O(1)（原子计数读） | THR-R03 |
| 转发路径堆分配 | 稳态 0 | MEM-R05 |

- **热点**：无（全转发）；**压测**：模块级基准（顶层 §6）含本叶调用链路——Submit ≤2µs/条、Update ≤0.1ms @满容量 4160 条目（默认配置 queueCapacity 4096 + maxInFlight 64；1 万队列条目场景须 capacity≥16384 显式调容另行压测，本基准不默认覆盖）；优先级风暴/取消风暴经本叶登记路径执行（TSAN 干净）。

---

## 7. 序列化/持久化规则

- 无自有持久化（零 schemaId、零落盘契约）；StreamConfig 为装配期运行时配置（App 装配层提供）；服务态标志位为纯内存态，零恢复语义（重启即重新装配注入）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 装配注入 → Init → Submit → Update 五段 → Shutdown 全链（接口逐成员转发到位断言：ST-3 登记计数/ST-8 结算队列登记序/ST-7 统计一致）；UpdatePriority/Cancel 登记转发后 Update 结算点统一生效（同帧多次变更以登记序最后一次为准，逐帧观测断言） |
| 边界 | queueCapacity 满整批拒绝（0x0013_0002 不部分接受）；关停期 Submit → Busy；GetBatchState 代际失效句柄全零进度不告警；幂等 Init / 重复注入拒绝 |
| 异常 | Init 配置非法三态（容量 0/在飞 0/派发预算 0）各自分流失败不进入服务态；Submit 非法参数全谱（Null Guid/负权重/NaN/空批次）→ 0001；未装配调用具名失败 |
| 并发 | [Any] 查询三面（GetBatchState/GetItemFailure/QueryStreamStats）与 [Game] 写侧并发（THR-R03，TSAN 干净）；Update 单调用点断言（双线程 Update = 违规断言触发） |
| 合规 | **零渲染/动画状态符号扫描**（01 §5.1 规则 4）；Asset/Profiler 直达符号 = 0（派发/轮询/打点经 ST-4/ST-5/ST-7）；状态直接改写 = 0（全部经 ST-8 结算队列——单写面扫描）；零线程/Job 符号（THR-R06）；零事件发布面（RegisterEvent/Publish = 0）；自造错误码 = 0（仅 Core 通用段 + 0x0013 子表登记值）；直接 new/delete = 0（MEM-R01） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| ST-S-R1 | 命令登记转发路径：UpdatePriority/Cancel 经本叶直接登记入 ST-8 结算队列（当前口径）vs 本叶帧内命令缓冲、Update 前刷新 | A=直登记 ST-8 队列（单写面单点）；B=本叶缓冲（多一层数据面与一致性责任） | ST-8 结算队列所有权、生效时点可判定性 | 倾向 A（结算队列所有权唯一归 ST-8，避免双缓冲真值源） |
| ST-S-R2 | 注入承载形态：抽象接口指针（当前，G-ARB-20261128-1 推荐方案 B 承载）vs C 函数表注入 | A=抽象接口指针（先例同构、签名级类型安全）；B=C 函数表（ABI 更薄，但零类型安全） | App 装配面、API-R05 通道形态 | 倾向 A（与 G-ARB-20261128-1 推荐结论对齐；不触碰 DAG 冻结面——ST-1=A 无边口径已终态） |
| ST-S-R3 | 双注入/重复 Init 处置形态：幂等拒绝 + Debug 断言（当前）vs 硬断言（Release 也拦截） | A=幂等拒绝+Debug 断言（装配层容错）；B=Release 硬断言（装配违例即暴露） | 装配健壮性、发布构建行为 | 倾向 A（幂等拒绝保证服务态不可重入破坏；断言策略与 Core 公共面口径对齐，不自行加严宪法面） |
