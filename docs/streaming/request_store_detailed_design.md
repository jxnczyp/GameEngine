# Streaming 叶子详设：ST-3 请求台账（request_store）——MemTag=Streaming 预分配落位

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[streaming_module_detailed_design.md](../streaming_module_detailed_design.md) v1.2 §3.1 全部 / §2.2 Submit 语义与去重 / §2.4 Queued 态取消 / §5 表行 2/3/9 · 拆分唯一权威：[split_L1.md](split_L1.md) §3 ST3 行
> 决议归档：[MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)（工单包⑲：ST-2=C MemTag=Streaming / ST-4=A 类型擦除票据存放落位本叶）
> 依赖权威：[global_deps.md](../global_deps.md) v1.4 第 25 行 `streaming: [core, asset, profiler]` · 01 §3.1 · rules/engine_rules.yaml dag_edges——三处一致；缺边/冲突→登记 §9 工单，不自行回填
> 宪法锚点：MEM-R01/R04/R05 · THR-R01/R03/R06 · API-R02 · DEP-R01/R02 · 01 §5.1 规则 4
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈380 行（HandleTable+SlotGeneration ~90、BatchRecord/ItemRecord 与池空闲链 ~110、登记/去重/拒绝 ~80、出队/终结/回收/幂等 ~60、原子计数族与 MemTag 记账 ~40；**≤500 达标，零豁免**——超限登记 §9 工单，不自行切割）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责

[Game] 单写者主控数据台账——StreamRequestStore / BatchRecord / ItemRecord 的登记、SlotGeneration 原子代际槽解析、池回收与全量内存记账（Tag=Streaming，ST-2=C 落定值）；同批去重合并；容量整批拒绝判定。纯数据面：零跨模块出边、零决策逻辑。

### 1.2 做什么 / 不做什么

- **做**：
  - 请求表与 HandleTable 登记（Submit 一次性分配，O(n 登记) 零 IO ≤2µs/条）；
  - **SlotGeneration 原子代际槽**（模块自持结构，单写多读：写侧 [Game] Submit 落代际 / 批次终结递增 epoch；读侧 [Any] 无锁比对——**非既成 Core 设施**，零"经 Core 代际管理器"表述，PF-ARB-lessons 教训③）；
  - 池空闲链与稳态零堆分配载体（MEM-R05）；
  - 进度/状态原子计数族（[Game] 写侧结算点更新 + [Any] 无锁读，THR-R03 可见性契约；对齐 Asset Record.state 原子 u8 同族发布形态）；
  - failureRef 透传索引（仅存触发面定位索引，**不缓存 FailureInfo 内容快照**——真值源在 Asset GetFailure）；
  - 同批同 Guid 去重合并；queueCapacity 满整批拒绝判定（0x0013_0002，不部分接受、不静默丢弃）；
  - 批次终结回收（epoch 递增、旧句柄失效——MEM-R04 结构性消灭）；Queued 纯出队（Cancel Queued 态，O(1) 零派发撤销）；终态幂等回执判定（0x0013_0003）；
  - **MemTag=Streaming 全量记账落位**（请求表/池空闲链/结算记账分配归属 Tag=Streaming，Core §2.3 v1.2 枚举，ST-2=C）；
  - **类型擦除票据（ErasedLoadHandle 族）存放槽**（ItemRecord 内——ST-4 派发回执写侧、ST-5/ST-6 消费侧；类型化 AssetHandle<T> 零进入）。
- **不做**：任何 Asset 契约面调用（台账零跨模块出边——含 GetLoadState/GetFailure）；优先级排序与派发决策（ST-4）；轮询（ST-5）；状态机复制（LoadState 枚举值零再声明——真值源单一性）；策略存储（ST-6）；命令结算编排（ST-8）。

### 1.3 允许依赖

- 模块内：ST-1（契约类型）；被 ST-2/ST-4/ST-5/ST-6/ST-8 单向消费（纯被消费侧，零层内出边）；
- 模块级：**Core**（Handle 语义复用 MEM-R04、GeneralHeap 分配面、原子原语、容器）——依赖面以三处权威源为准（文头）；**无 Asset/Profiler 出边**；零 Scene/Math/RAHI 等无边模块符号。

### 1.4 禁止依赖 / 禁止调用清单

- Asset 全部符号（含 GetLoadState/GetFailure——台账只存索引与票据，不发起查询、不缓存 FailureInfo 内容快照；Asset 内部 Record/cpuBlob 指针零引用——API-R02）；
- 类型化 `AssetHandle<T>`（ST-4=A 票据面唯一落位形态 = ErasedLoadHandle 族）；
- Profiler 符号（观测面归 ST-7）；
- 直接 new/delete（MEM-R01——分配一律经 Core 堆面 + Tag=Streaming）；
- 线程/Job 符号（THR-R06，ST-3=A 落定终态）；事件发布面（RegisterEvent/Publish 调用点 = 0，ST-8=A）；
- FailureInfo 内容复制/错误码转译（透传引用非复制）；渲染/动画/场景符号（01 §5.1 规则 4）；文件读写原语（零自有 IO）。

---

## 2. 对外公开 API 契约

> 本叶为**模块内消费面**（被 ST-2/ST-4/ST-5/ST-6/ST-8 调用），零跨模块对外签名（对外签名唯一定义点 = ST-1 契约面，经 ST-2 实现）。错误码取值 = ST-1 §2.2 子表登记值，零自造。

```
// ── 预分配与释放（生命周期面，[Game]）──
fn Reserve(queueCapacity, maxInFlight, dispatchPerTick) -> Result<void>
    // [Game]；Init ② 段调用：请求表/HandleTable/池空闲链按满容量口径一次预分配
    //  （默认基准 queueCapacity 4096 + maxInFlight 64 = 4160 条目；1 万队列条目场景
    //  须 capacity≥16384 显式调容——分配量随调容走，本面不默认覆盖）；
    //  GeneralHeap，全量 Tag=Streaming（ST-2=C）；预算 <1ms；OOM → Result 失败不进入服务态
fn ReleaseAll()                          // [Game]；Shutdown ③ 段调用：台账/池清空（关停段
                                         //  终结回收完成后执行；析构序先于 Asset）

// ── 登记与判定（Submit 面，[Game]）──
fn RegisterBatch(span<const StreamRequestDesc>) -> Result<BatchRef>
    // [Game]；入参已由 ST-2 校验分流（本面零重复校验语义）；同批同 Guid 去重合并；
    //  一次性分配 items（O(n 登记) 零 IO ≤2µs/条）；queueCapacity 满整批拒绝
    //  → 0x0013_0002（不部分接受）；SlotGeneration 落代际（HandleTable 槽内原子 epoch 写）
fn QueryCapacityRemainder() -> u32       // [Game]；队列余量读面（ST-2 提交前置判定可用）

// ── 查询面（[Any]，THR-R03 无锁）──
fn ResolveHandle(StreamBatchHandle) -> BatchRef?     // [Any]；SlotGeneration epoch 无锁比对；
                                                     //  代际不符 → 空可选值（旧句柄失效，结构性消灭）
fn ReadProgress(BatchRef) -> BatchProgress           // [Any]；O(1) 原子计数读；零分配
fn ReadItemState(BatchRef, u32 itemIndex) -> StreamItemState   // [Any]；原子 u8 读
fn ReadFailureRef(BatchRef, u32 itemIndex) -> 定位索引?          // [Any]；仅返回 ST-2 透传用定位索引
                                                     //  （真值源在 Asset GetFailure，零内容快照）
fn ReadTicket(BatchRef, u32 itemIndex) -> ErasedLoadHandle?      // [Any]/[Game]；类型擦除票据读面
                                                     //  （ST-5 轮询定位/ST-6 Unload 意图消费）
fn ReadSubmitFrame(BatchRef, u32 itemIndex) -> u64   // [Any]；aging 键读面（ST-4 候集切片用）

// ── 状态写面（[Game] 单写者；原子发布 THR-R03）──
fn WriteItemState(BatchRef, u32 itemIndex, StreamItemState)     // [Game]；原子 u8 写侧翻转
                                                               //  （ST-5 结算/ST-8 关停/命令结算调用）
fn WriteTicket(BatchRef, u32 itemIndex, ErasedLoadHandle)       // [Game]；ST-4 派发回执票据写侧
fn WriteFailureRef(BatchRef, u32 itemIndex, 定位索引)            // [Game]；ST-5 失败透传登记写侧
fn PublishProgress(BatchRef)                                    // [Game]；帧末进度原子发布触发点
                                                               //  （结算点更新后统一发布，THR-R03）

// ── 命令结算落地面（ST-8 结算点，[Game]）──
fn ApplyPriority(BatchRef, StreamPriority) -> ErrorCode     // [Game]；优先级改写唯一写点；
                                                            //  终态 → 0x0013_0003 幂等回执不告警
fn EnqueueCancelFromQueued(BatchRef) -> ErrorCode           // [Game]；Queued 态纯出队 O(1)
                                                            //  （零派发撤销原语）；终态幂等 0x0013_0003
fn FinishBatch(BatchRef)                                    // [Game]；批次终结：进度冻结 + epoch 递增
                                                            //  （旧句柄失效）+ 池空闲链回收（items 一次
                                                            //  性分配整批归还）
```

- **线程约束（逐 API，THR-R01）**：Reserve/ReleaseAll/RegisterBatch/QueryCapacityRemainder/全部写面/ApplyPriority/EnqueueCancelFromQueued/FinishBatch = [Game]（单写者）；全部读面 = [Any]（原子无锁，THR-R03 可见性契约）；无 [IO]/[Worker] 面。
- **ABI 稳定标记**：本叶全部签名 = **internal**（模块内消费面，零跨模块 ABI 承诺）；契约类型档位以 ST-1 §2.1 为准；SlotGeneration 结构 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
StreamRequestStore { HashMap<BatchId, BatchRecord>; HandleTable<StreamBatch> }   // Owner=Streaming，[Game]
BatchRecord {
  progress: BatchProgress（原子计数族——[Game] 写侧结算点更新 + [Any] 无锁读，THR-R03；
            对齐 Asset Record.state 原子 u8 同族发布形态）;
  items: ItemRecord[]（Submit 一次性分配，容量 = 批内请求数；生命周期 = 批次终态结算后
            经池空闲链回收——稳态零堆分配载体）
}
ItemRecord {
  guid: Guid; intent: StreamIntent;
  priority: StreamPriority（可变——ApplyPriority 唯一写点 [Game]）;
  itemState: StreamItemState（原子 u8——[Game] 写侧翻转 + [Any] 无锁读，同族形态）;
  ticket: ErasedLoadHandle?（类型擦除票据存放槽——ST-4 写侧 / ST-5、ST-6 消费侧；
            零类型信息、零类型化 AssetHandle<T>）;
  failureRef: 定位索引（失败原因链真值源在 Asset GetFailure——透传引用非复制，
            仅存触发面定位索引，不缓存 FailureInfo 内容快照）;
  submitFrame: u64（aging 键，internal）
}
SlotGeneration（HandleTable 槽内嵌原子 epoch 计数槽）：写侧 = [Game] 唯一执行点
（RegisterBatch 落代际 / FinishBatch 回收递增 epoch）；读侧 = [Any] 句柄携带 epoch
与槽内 epoch 无锁比对。模块自持结构，非既成 Core 设施（PF-ARB-lessons 教训③）。
```

- **所有权**：BatchRecord/ItemRecord 归请求表；请求表归 Streaming；Guid 为跨模块合法引用形态（ASSET-R01）；无 GPU 资源（无 RAHI 边，不入显存账本）；ticket 为值语义票据，所有权语义归 Asset 注册表代际（零本模块处置权——Unload 意图提交归 ST-6 经 Asset 契约面）；
- **生命周期**：Reserve（预分配）→ RegisterBatch（登记，一次性分配，落代际）→ Queued/Dispatched（调度中，原子计数族更新）→ 终态（Completed/Failed/Cancelled，进度冻结）→ FinishBatch（epoch 递增，旧句柄失效）→ 池空闲链回收 → ReleaseAll（关停清空）；
- **指针/引用约束**：failureRef 仅定位索引（零 FailureInfo 内容快照/零错误码转译）；零 Asset 内部 Record/cpuBlob 指针（API-R02）；零渲染/动画/场景状态对象引用（01 §5.1 规则 4，数据模型层面即不存在此类字段）；零跨帧缓存的 TickDesc/派发计划内部指针；
- **内存记账**：全量分配 MemTag = **Tag=Streaming**（ST-2=C 落定值，Core §2.3 v1.2 枚举；零借 Tag=Temp/Asset）；稳态（Update/查询路径）零堆分配（MEM-R05，池空闲链 + 结算复用）；增长期分配计入统计面。

---

## 4. 关键时序流程（初始化 / 更新 / 异步 / 销毁）

- **初始化**（[Game]，经 ST-2 Init ② 段）：Reserve 按 StreamConfig 满容量口径预分配（GeneralHeap，Tag=Streaming）→ 池空闲链整链就绪 → Result 成功进入服务态；失败（OOM）不进入服务态；
- **登记时序**（[Game]，ST-2 Submit 转发）：QueryCapacityRemainder 判定 → RegisterBatch（去重合并 → 一次性分配 → 落代际 → Queued 计数入账）→ Result<StreamBatchHandle>；全程零 IO；
- **更新期交互**（[Game] 写侧 / [Any] 读侧）：ST-4 派发回执 WriteTicket + itemState 翻转 Dispatched；ST-5 轮询结算 WriteItemState/WriteFailureRef/PublishProgress；ST-8 命令结算 ApplyPriority/EnqueueCancelFromQueued——全部经本面单写者落账，帧末 PublishProgress 统一原子发布（THR-R03）；
- **异步**：本叶零异步面（加载执行在 Asset 管线；本叶仅持有票据与索引）；
- **销毁**（[Game]，THR-R09）：ST-8 关停段完成全部终结回收（Queued 置 Cancelled / Dispatched 停止跟踪 / 进度冻结）→ ReleaseAll 清空台账 → 析构先于 Asset。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 预分配 OOM | Reserve → Result 失败，不进入服务态 | Init 失败由 ST-2 上报；零半初始化残留 |
| 队列余量不足 | 0x0013_0002 整批拒绝（不部分接受、不静默丢弃） | 上层按优先级裁剪后重提交；无半批残留 |
| 同批同 Guid 重复 | 去重合并（首现优先级保留，合并计数） | 语义内建，非失败 |
| 代际失效句柄读面 | 空可选值返回；查询面全零进度不告警 | MEM-R04 结构性消灭；管理面（ApplyPriority/Cancel）→ 0x0013_0004 |
| 终态批次 ApplyPriority/Cancel | 0x0013_0003 幂等回执，不告警 | 幂等内建 |
| 登记峰值超池容量（千项级大批次） | 一次性分配触池增长（增长期分配计入统计，Tag=Streaming） | 增长后回落池化；MEM-R05 口径；分块登记演进见 §9 ST-R-R3 |
| 稳态路径堆分配 >0 | MemTag 面板定位（Tag=Streaming） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现稳态零分配 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| RegisterBatch | O(n 登记) ≤2µs/条（零 IO 零派发副作用） | 顶层 §6 |
| ReadProgress/ResolveHandle | O(1)，原子读，零分配 | [Any] 高频路径 |
| EnqueueCancelFromQueued | O(1) 纯出队（零派发撤销原语引用） | §2.4 语义分层 |
| 台账常驻 | ≤4MB @满容量 4160 条目（queueCapacity 4096 + maxInFlight 64，Tag=Streaming） | 1 万队列条目场景须 capacity≥16384 显式调容另行核算，本项不默认覆盖 |
| 稳态堆分配 | 0（池空闲链 + 结算复用；增长期分配计入统计） | MEM-R05 |

- **热点**：原子计数族更新（结算点）、SlotGeneration epoch 比对、池空闲链出/入链；**复杂度**：登记 O(n)、查询/出队 O(1)、终结回收 O(批内项数)；
- **压测指标**：1 万累计请求提交 + 稳态 tick 台账路径零堆分配（MemTag 速率表）；取消风暴（1000 项）纯出队开销可忽略；30 分钟长跑零泄漏；代际回收后旧句柄全 API 安全（TSAN 干净）。

---

## 7. 序列化/持久化规则

- **无自有持久化**（纯内存台账）：零 schemaId、零迁移器、零版本头（Core §7 登记表不增行）；零 .guid 元文件操作（Asset §7 禁令同源）；批次/项状态零落盘语义（重启即重建装配）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | RegisterBatch 登记 → HandleTable 落代际 → 原子计数族逐项入账；同批同 Guid 去重合并计数正确；WriteTicket/ReadTicket 往返一致（零类型信息）；FinishBatch 冻结 + epoch 递增 + 池回收全链 |
| 边界 | queueCapacity 满整批拒绝（0x0013_0002，不部分接受断言——余量 = 批内项数-1 与 = 0 两边界）；同批 1 项/0 项批次（空批次由 ST-2 前置拦截，本面防御性拒绝）；epoch 溢出回绕比对语义（u32 epoch 回绕仍判失效）；FininshBatch 后旧句柄 ResolveHandle 返回空、ReadProgress 全零 |
| 异常 | 预分配 OOM 注入 → Result 失败零残留；代际失效句柄写面 → 0x0013_0004；终态批次 ApplyPriority/EnqueueCancelFromQueued → 0x0013_0003 幂等不告警；池增长峰值后回落（30 分钟长跑零泄漏） |
| 并发 | [Any] ReadProgress/ReadItemState 与 [Game] WriteItemState/PublishProgress 并发可见性（THR-R03，TSAN 干净）；SlotGeneration 单写多读原子槽并发校验（多线程 ResolveHandle 与 FinishBatch 回收竞态无撕裂）；读面与关停 ReleaseAll 竞态（关停期查询返回全零/空可选值，不崩溃） |
| 合规 | **零渲染/动画状态符号扫描**（01 §5.1 规则 4）；Asset 符号引用 = 0（含 GetLoadState/GetFailure 调用点 = 0——台账只存索引与票据）；FailureInfo 内容复制 = 0 / 错误码转译 = 0（透传语义扫描）；类型化 `AssetHandle<T>` 符号 = 0（票据面唯一性）；LoadState 枚举再声明 = 0（真值源单一性）；直接 new/delete = 0（MEM-R01，分配一律经 Core 堆面）；MemTag 非 Streaming 分配点 = 0（ST-2=C 全量记账扫描）；零线程/Job 符号（THR-R06）；零事件发布面（ST-8=A） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| ST-R-R1 | SlotGeneration 实现形态：槽内嵌原子 epoch（单写多读无锁比对，当前拆分口径）vs 分离式 epoch 数组 vs 读写锁代际表 | A=槽内嵌原子 epoch（读侧无锁单点，缓存局部性）；B=分离数组（表结构解耦，但多一次索引跳转）；C=读写锁（读侧无锁性丧失） | ST-2/ST-5/ST-8 句柄解析路径、THR-R03 读侧开销 | 倾向 A（读侧无锁为硬约束倾向；实现形态不触碰 Core Handle 语义复用冻结面——MEM-R04 契约级复用不变） |
| ST-R-R2 | 池空闲链回收时点：终态结算即回收（FinishBatch 内联，当前口径）vs 关停期统一回收 | A=终态即回收（稳态零堆分配依赖项、句柄生命周期可判定）；B=关停统一回收（延迟释放窗口，代际失效滞后） | MEM-R05 稳态零分配、MEM-R04 结构性消灭时点 | 倾向 A（终态即回收与 epoch 递增同点完成，失效原子性最强） |
| ST-R-R3 | 千项级大批次 Submit 分块登记 vs 一次性分配（顶层 §6 风险点③"分块登记预留"） | A=一次性分配（默认满容量 4160 口径内峰值有界、语义简单）；B=分块登记（调容后峰值可控，但半批可见性/去重跨块复杂度上升） | 大批次 Submit 分配峰值、capacity≥16384 调容场景 | 倾向 A（默认口径内 A 足够；仅当调容后压测分配峰值超限时再评估 B——登记为观察项，非当前决策需求） |
| ST-R-R4 | failureRef 定位形态：复用票据（ticket + itemIndex 经 Asset GetFailure 定位，当前口径）vs 独立 Asset 侧索引对 | A=复用票据（单一票据面，零冗余标识）；B=独立索引对（票据回收后仍可定位，但引入第二真值源风险） | ST-2 GetItemFailure 透传、Asset GetFailure 对接 | 倾向 A（批次终态前票据存活期覆盖 Failed 结算期，单一票据面即可定位；B 的"票据回收后定位"场景不存在——失败项随批次终态一并冻结） |
