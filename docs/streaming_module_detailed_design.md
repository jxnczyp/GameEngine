# Streaming 模块详细设计

> 文档版本：v1.2（2026-11-29，R3 批次决议回填）　评审状态：**R1 通过（engine-architecture-guardian）；R2 修订核销完成（拆分派发时点约束已随核销完成解除）；R3 批次决议回填完成（工单包 ⑪~⑲，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md）——模块边界、DAG 边集、既有冻结签名零改动**
> 上位文档：[01 模块DAG](01_modules_dag.md)（§3.1 权威边 / §4 禁止边 / §5.1 边界行为规则 4）· [03 宪法](03_constitution.md)（DEP-R01/R02、API-R01/R02/R03/R04/R05/R06、MEM-R01/R02/R04/R05/R07、THR-R01/R03/R06/R08/R09、ASSET-R01/R02/R03/R06）· [04 运行时模型](04_memory_thread_gpu.md) · [06 性能红线](06_performance_redlines.md)
> 公共类型引用：Handle/Result/ErrorCode 分段/FrameArena/MemTag/Log（[Core](core_module_detailed_design.md)）；Guid/AssetHandle/LoadFlags/LoadState/FailureInfo/ResidencyStats（[Asset](asset_module_detailed_design.md)）。
> 生成口径说明：本模块为顶层复合模块（非叶子拆分），受人工执行令跳过 outline 直接产出顶层详设；文档结构与 14 项必备内容对齐 [Renderer 详设](renderer_module_detailed_design.md) 模板。同批次先例教训已执行自查：PF-ARB-lessons 三教训（逐项见文末自查记录）、NW-ARB-9 教训（App 消费边三处权威源实证）、撞号收口规则（错误码段写"下一可用顺延号"不预设编号）。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **通过** | 顶层复合模块详设（批次最后一个模块，受人工执行令跳过 outline 直接产出），guardian R1 评审结论=**通过**；意见清单 = P2×4 + 建议项×3，全部转入 R2 修订核销（生成侧前置自查见文末"自查记录"） |
| R2 | **修订完成（本轮）** | 逐条核销清单：**P2-1** NW-ARB-5 先例引述差异注记——§1.2/§4.2②/§9 ST-ARB-8 三处"NW-ARB-5 方案 A 放行先例同构"引述补注"放行 A 的前提是 B 被'违 Core 单帧 ≤1000 事件告警'排除（唯一可行方案放行），该排除依据不外溢至 streaming 低频批次事件场景"，ST-ARB-8 表内改标"同构 LC-ARB-4① 口径（两合规候选权衡），NW-ARB-5 仅支持 A 方向、其 B 排除依据不适用低频批次事件"（教训②：引用先例方向+适用域双一致）；**P2-2** 容量口径统一——预算基准改为 @满容量 4160 条目（queueCapacity 4096 + maxInFlight 64），§2.1/§6/§8 全文同步消除矛盾，压测验收补配置覆盖声明（1 万条目场景须 capacity≥16384 显式调容，或注明"1 万"指累计提交量）；**P2-3** ST-ARB-5 批处理范围增补附带项——pipeline_status streaming 行观测边漏记订正（[core, asset] → [core, asset, profiler]，LC 批次同构先例）；**P2-4** 头注宪法规则引用清单补 MEM-R07/ASSET-R01/API-R02；**建-1** §8 补 SetResidencyPolicy 生效路径正向用例（dispatchPerTick 覆盖生效断言、releaseOnCancel=true 时 Dispatched 取消后 Unload 意图提交断言）；**建-2** §1.3 "层级 L1" 括注加注"层级归属效力 = G-ARB-20261128-2 推荐留档口径（非人工已决议）"；**建-3** §4.2① 优先级更新/取消生效时点落名（调用即登记入结算队列、Update 结算点统一生效——与单写面一致）+ §8 用例可判定性联动。**时点约束：R2 核销完成前不进拆分派发**（本行七项核销完成即解除） |
| R3 | 批次决议回填（module-designer 执行，2026-11-29） | 工单包 ⑪~⑲ 人工决议落定（归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md，宪法升 v1.5：MemTag v1.2 九新 Tag + THR-R06 三增补）：**ST-1=A（维持无边，服务注入承接）、ST-2=C（MemTag=Streaming，Core §2.3 v1.2）、ST-3=A（零专属线程 [Game] tick）、ST-4=A（Asset 类型擦除异步加载入口 + 流式分块入口增补——派发面可编码时点 = Asset 回填完成，Asset 详设 v1.3 已同日回填落账）、ST-8=A（轮询拉取主通道）**；正文落定值回填点位 = §1.2 双条目 / §1.3 App 边承接注记 / §3.1 派发回执形态与 MemTag 记账 / §4 头注与 §4.1/§4.2③/§4.3 / §5 降级表 / §6 预算表 / §8 合规扫描 / §9 五行状态改写；模块边界、DAG 边集、既有冻结签名零改动 |
| 勘误 | ST-RE-R1（批处理，2026-11-29） | §2.5 dispatchPerTick 表述勘误（A 口径，guardian 批处理裁定，依据 guardian 评审报告 2026-11-29）：明确「0 恒非法（设置 0 → 0x0013_0005 具名失败）；『缺省沿用 StreamConfig』= 未调用 SetResidencyPolicy 的初始态沿用 StreamConfig 值」——字段注记与 SetResidencyPolicy 校验两处表述并存歧义消除（ST-6 叶 §9 ST-RE-R1 行同步改标已执行闭合）；模块边界、DAG 边集、既有冻结签名零改动 |

---

## 1. 模块定位与边界

### 1.1 单一职责

**资源流式加载调度**（01 §2 职责一句话：*资源流式加载调度，仅面向 Asset 流式加载，不介入渲染、动画播放逻辑*）。Streaming 是 Asset 流式加载的**调度层**：接收上层注入的流式请求（值语义优先级权重），执行**优先级排序、每帧派发预算、排队/取消管理、驻留策略映射**，将实际加载执行**全部委托给 Asset 既有异步加载契约面**（ASSET-R02 异步语义），自身不建设加载管线、不触碰文件 IO。Streaming 是"**加载意图 → 派发计划 → 资产就绪跟踪**"的调度器：不理解渲染、不理解动画播放、不理解实体与场景组织（§5.1 规则 4 行为边界 + DAG 无边共同保证）。

### 1.2 明确不做什么（边界裁剪）

> 以下禁项中，条目 ① 为**宪法同源行为边界禁令**（01 §5.1 规则 4 逐字保留，无独立机读边禁令，评审/ARB 口径——rules/engine_rules.yaml 注记原文），其余为职责口径禁项，逐条列明防自行实现：

- **① 不介入渲染、动画播放逻辑**（01 §5.1 规则 4 逐字：**"streaming 仅负责资源流式加载，不介入渲染、动画播放逻辑"**，本模块最硬行为红线）：流式决策不得内置渲染/动画播放状态感知——全模块**零 RenderView/Camera/Frustum/AnimationClip/Skeleton/姿态/播放状态等符号引用**；优先级输入仅接受上层（App/适配层）提供的**值语义权重**（StreamPriority 纯 POD 数值字段，不含任何场景/渲染/动画派生字段，§2.2）；流式派发决策的唯一输入 = 请求元数据（Guid/意图/权重/deadline）与 Asset 契约面回查状态，不含任何上层运行时状态感知（§8 含"零渲染/动画状态符号扫描"合规用例）；
- **不做加载执行、不重复建设加载管线**：实际加载执行走 Asset 既有异步加载契约面（Asset §2.2 Load [Game] 异步语义 / Warmup / Unload / SetPinned / GetLoadState / GetFailure——ASSET-R02；Asset 契约无独立 LoadAsync 签名，契约名以 Asset 详设在档签名为准，PF-ARB-lessons 教训③核实口径）；**零自有 IO 面**：不绕过 Asset 直接文件读写（零文件读写原语调用，对照 navigation"零文件 IO"同构口径；本模块依赖边内无任何 IO 设施，不虚构设施）；
- **不自持 LRU、不自持显存/驻留账本**：驱逐执行唯一权归 Asset LRU（ASSET-R03/MEM-R07；Asset 账本 ≥85% 触发驱逐的机制归 Asset）；Streaming 仅经**意图面**（Warmup/Unload/派发时 Pinned 映射）影响驻留，不复制 Asset 状态机、不复制 LRU 序（失败原因链同理——真值源在 Asset GetFailure，本模块只做透传登记）；
- **不做 LOD 决策**（细节层次取舍属渲染/上层策略域）；**不做场景分区策略**（tile/区域/网格类流式分区决策属上层世界组织域）；
- **不做后台线程磁盘格式优化**（打包/压缩/对齐/块索引格式优化归 Asset/工具链面——A-ARB-1 关联域）；
- **不做网络流式**（资源经网络拉取/预取属 Network 及上层适配层域）；
- **不做运行时解常驻**（Unpin 恒 NotSupported 为 Asset §2.2 既有运行时禁令，Streaming 不提供绕行面、不自建解常驻通道）；
- **零事件发布面（已决议终态口径）**：加载完成感知 = 轮询拉取（NW-ARB-5 方案 A 放行先例同构：与帧节拍对齐、零事件风暴、零 Event payload 生命周期耦合。**先例差异注记（P2-1/R2）**：NW-ARB-5 放行 A 的前提是 B 被"违 Core 单帧 ≤1000 事件告警"排除（唯一可行方案放行）——该排除依据不外溢至 streaming 低频批次事件场景；本处引用仅取其 A 方向的轮询形态先例，不主张"事件方案在此场景必违红线"）。**R3 决议落定注记（2026-11-29，归档 MODULE-BATCH-ARB11-19）：ST-8 已决议 = 方案 A（轮询拉取主通道），事件候选 B 不采纳留档——本条目由"v1 默认口径"升格为已决议终态，零事件发布面随之落定（零 Event ABI 触碰）**；
- **零自有并发面（已决议终态口径）**：不创建任何线程、零 Job 提交——调度全部在 [Game] tick 内完成（**ST-3 已决议 = 方案 A，2026-11-29，归档 MODULE-BATCH-ARB11-19——由默认表述升格为落定终态**；C-ARB-6 先例方向核对见 §4 头注）。

### 1.3 依赖上下（对照 DAG）

- **本模块依赖**（DAG 权威边，禁止增删，01 §3.1）：**Core、Asset**（`Streaming → [Core, Asset]`，层级 L1——层级归属效力 = G-ARB-20261128-2 推荐留档口径，**非人工已决议**）；另有**显式允许观测边** `Streaming → Profiler`（低侵入打点——已实证**三处权威源均在位**：01 §3.1 业务→Profiler 12 条边清单 L1 基础服务组含 `Streaming → Profiler` 行 / global_deps.md `streaming: [core, asset, profiler]` / rules/engine_rules.yaml `dag_edges` Streaming 行 `{from: Streaming, to: [Core, Asset, Profiler]}`，无 IN-ARB-5 式回填需求）；
- **允许依赖本模块**：**当前无已登记模块**（NW-ARB-9 教训执行口径，见下方专项说明）；
- **禁止的跨模块调用（无边即禁全集）**：Streaming 调用 Math/RAHI/ECS/Renderer/Scene/Physics/Animation/Audio/UI/Network/Input/Localization/Editor（均无登记边，DEP-R01 未登记即违规）；其中**对 Renderer/Animation 的"介入"禁令为 §5.1 规则 4 行为边界加重项**（机读 banned_edges 无该两条显式边——规则 4 为行为边界非纯边禁令，yaml 注记原文，评审/ARB 口径承担）；
- **App→Streaming 上行消费边专项说明（NW-ARB-9 教训执行）**：已按"三处权威源实证"要求核实（2026-11-28）——01 §3.1 边清单 App 行 / global_deps.md app 行 / rules/engine_rules.yaml `dag_edges` App 行**均未包含 Streaming**，即 App→Streaming 边**当前未登记**，本详设**不声称"已在 DAG"**。App/上层消费面（Init/Submit/Update/优先级输入/关停装配）的承接路径按 **G-ARB-20261128-1 工单①推荐结论（对标放行·留档，引用前按 PF-ARB-lessons 教训②核对放行状态——推荐结论非人工已决议）**：**服务接口注入为主通道**（App/装配层启动时把抽象接口指针交给装配系统），静态依赖边装配不推荐；若最终仍需静态直调边，须人工确认后三处权威源同步回填（§9 ST-ARB-1，执行前置 = 人工一句话确认，NV-ARB-1/LC-ARB-1 同构口径）。**回填生效前，本文档 §1.3 允许依赖表不列入 App，不构成未登记边**。**R3 决议落定注记（2026-11-29，归档 MODULE-BATCH-ARB11-19）：ST-1 已决议 = 方案 A——App→Streaming 边维持未登记口径（本段三处权威源实证结论即终态），App 消费面承接 = 服务接口注入为落定主通道（G-ARB-20261128-1 推荐方案 B 承载），ST-ARB-1 工单结项，不再提请边登记。**

---

## 2. 对外 API 契约

> **线程标注总则（THR-R01，逐签名标注）**：初始化/关停/提交/每帧调度/优先级与取消/驻留策略 [Game]（全部调度面单写者）；查询/统计 [Any]（原子发布只读面，THR-R03 可见性契约）；**无 [IO]/[Worker] 标注面**——本模块零自有 IO、零 Job 提交（§1.2/§4.3）。跨线程调用未标注接口需走消息队列（THR-R01）。
> **ABI 档位**：StreamPriority/StreamIntent/StreamItemState/BatchProgress POD 布局、StreamBatchHandle 语义、提交/调度/取消/查询核心签名、0x0013 段编号 **v1-frozen**；StreamConfig/StreamTickDesc/StreamTickResult/StreamStats/ResidencyPolicy 字段 **v1-evolving**（只允许新增，API-R03）；优先级候集实现/aging 策略实现 **internal**。
> **错误码段**：申请 **0x0013** 顺延（衔接 0x0012 Localization 之后；与 0x000B~0x0012 合并执行单兼容——0x0013 序尾追加不破坏已登记顺序，批处理回填 = ST-ARB-5）。

### 2.1 初始化与配置（v1-frozen 签名）

```
type StreamConfig {                                // v1-evolving 字段集（下述为 v1 初值面）；
                                                   //  满容量预算基准 = queueCapacity 4096 +
                                                   //  maxInFlight 64 = 4160 条目（§6 口径，
                                                   //  P2-2/R2 容量口径统一——1 万队列条目
                                                   //  场景须 capacity≥16384 显式调容）
  u32 queueCapacity;           // 未派发请求队列容量（默认 4096；超限拒绝提交 → 0x0013_0002，
                               //  不静默丢弃）
  u32 maxInFlight;             // 在飞（已派发未结算）批次数上限（默认 64）
  u32 dispatchPerTick;         // 每帧派发项数预算（默认 8；ResidencyPolicy 可调，v1-evolving）
  u32 agingWindowFrames;       // 饥饿补偿窗口（默认 600 帧；aging 实现归 internal）
}
fn Init(StreamConfig) -> Result<void>              // [Game]；装配经服务注入承接（G-ARB-20261128-1
                                                   //  推荐方案 B 复用承载；**ST-1 已决议注记：
                                                   //  维持无边、服务注入为落定主通道，
                                                   //  2026-11-29，归档 MODULE-BATCH-ARB11-19**）；
                                                   //  依赖时序：晚于 Asset::Init（DAG 边向）；
                                                   //  配置非法（容量 0/在飞 0）→ 失败不进入服务态
fn Shutdown()                                      // [Game]；THR-R09 streaming 段（§4.4）；
                                                   //  析构序先于 Asset（模块逆序析构）
```

### 2.2 流式请求提交与批次生命周期（v1-frozen 签名）

```
type StreamPriority {                              // 值语义权重，上层提供（§5.1 规则 4 合规面：
  u8 band;                 // 优先级带（0 最高；带序先于权重）
  f32 weight;              // 带内权重（≥0；NaN/负值 → 0x0013_0001）
  u64 deadlineFrame;       // 期望完成帧（0 = 无 deadline；过期项经 aging 提权——internal 实现）
}                                                  //  纯数值 POD，零场景/渲染/动画派生字段）

enum StreamIntent : u8 { Load, Warmup, Release }   // v1-frozen。加载意图三态（映射 Asset 既有
                                                   //  契约面：Load→Asset Load（Pinned 映射随驻留
                                                   //  策略，§2.5）；Warmup→Asset Warmup（低优先级
                                                   //  批量预热）；Release→Asset Unload 意图提交）

type StreamRequestDesc {
  Guid guid;                 // ASSET-R01：资源一律 Guid 引用（零路径/文件名引用面）
  StreamIntent intent;
  StreamPriority priority;
}
type StreamBatchHandle = Handle<StreamBatch>       // 复用 Core 句柄语义（MEM-R04 代际校验；
                                                   //  Owner=Streaming 请求表）；代际校验解析结构 =
                                                   //  模块自持原子代际槽（§3.1，非既成 Core 设施）
fn Submit(span<const StreamRequestDesc>) -> Result<StreamBatchHandle>   // [Game]；立即返回，
                                                   //  O(n 登记) 零 IO；同批同 Guid 去重合并；
                                                   //  队列余量不足 → 0x0013_0002 整批拒绝（不部分
                                                   //  接受，避免半批语义）；关停态 → 通用段 Busy

enum StreamItemState : u8 { Queued, Dispatched, Completed, Failed, Cancelled }   // v1-frozen。
                                                   //  Dispatched 态的细粒度进度经 Asset GetLoadState
                                                   //  轮询映射（§4.2②）——不复制 Asset 状态机
                                                   //  （LoadState 真值源唯一性原则）
type BatchProgress { u32 total; u32 completed; u32 failed; u32 cancelled; u32 queued; u32 dispatched }
fn GetBatchState(StreamBatchHandle) -> BatchProgress   // [Any]；O(1)；计数原子发布（THR-R03）；
                                                   //  句柄代际失效 → 全零进度（MEM-R04 结构性消灭，
                                                   //  非 Result 面——统计型查询不产生错误告警）
fn GetItemFailure(StreamBatchHandle, u32 itemIndex) -> Result<FailureInfo>   // [Any]；Failed 项
                                                   //  可查原因（API-R04 不静默）；**透传** Asset
                                                   //  GetFailure 原因链——错误码归 Asset 段
                                                   //  （0x0005_xxxx）不转译、不复制（FailureInfo
                                                   //  结构对齐 Asset §2.2 同名契约）
```

### 2.3 每帧调度入口（v1-frozen 签名）

```
type StreamTickDesc { u64 frameIndex }             // v1-evolving（只增）
type StreamTickResult { u32 dispatchedThisTick; u32 releasedThisTick }   // v1-evolving（只增）
fn Update(StreamTickDesc) -> StreamTickResult      // [Game]；**每帧唯一调度入口**（App 主循环
                                                   //  装配点调用，派发预算按 StreamConfig.
                                                   //  dispatchPerTick 执行）；O(在飞数 + 候选拓扑
                                                   //  切片)；零阻塞等待（THR-R08——派发后不等待，
                                                   //  不触碰 ASSET-R06/PERF-R04 主线程装配等待面）
```

### 2.4 优先级更新与取消（v1-frozen 签名）

```
fn UpdatePriority(StreamBatchHandle, StreamPriority) -> ErrorCode   // [Game]；对整批生效（单项
                                                   //  调整 = 重新 Submit）；终态批次 → 0x0013_0003
                                                   //  幂等回执（不告警）；生效时点 = 调用即登记入
                                                   //  结算队列、Update 命令结算点统一生效（§4.2①
                                                   //  落名口径——与 [Game] 单写面一致）
fn Cancel(StreamBatchHandle) -> ErrorCode          // [Game]；语义分层：Queued 态 = 纯内存出队
                                                   //  （零派发撤销开销）；Dispatched 态 = 停止跟踪
                                                   //  + 按 §2.5 驻留策略提交 Unload 意图（仅临时态；
                                                   //  Pinned 资源不动——ASSET-R03 语义）；终态
                                                   //  幂等 → 0x0013_0003 AlreadyFinished；生效时点
                                                   //  同 UpdatePriority（§4.2① 结算点统一生效）
```

### 2.5 驻留策略面（v1-evolving；Asset 划界核心面）

```
type ResidencyPolicy {                             // v1-evolving 字段集（只增）
  u32 dispatchPerTick;         // 每帧派发预算覆盖（勘误 ST-RE-R1（批处理，2026-11-29），A 口径——
                               //  0 恒非法：设置 0 → SetResidencyPolicy 返回 0x0013_0005 具名失败；
                               //  「缺省沿用 StreamConfig」= 未调用 SetResidencyPolicy 的初始态
                               //  沿用 StreamConfig 值——两处表述并存歧义消除）
  bool completeAsPinned;       // 完成即常驻建议面：派发时映射为 Asset LoadFlags Pinned
                               //  （ASSET-R03 常驻态——映射发生在派发调用点 [Game]）
  bool releaseOnCancel;        // Dispatched 态取消时是否提交 Unload 意图（默认 true，仅临时态）
}
fn SetResidencyPolicy(ResidencyPolicy) -> ErrorCode    // [Game]；参数非法（dispatchPerTick=0——
                                                   //  0 恒非法，ST-RE-R1 勘误口径，2026-11-29）
                                                   //  → 0x0013_0005 具名失败
划界声明：本面仅经 Asset 既有契约面意图（Load/Warmup/Unload/SetPinned 派发映射）影响驻留；
**驱逐执行唯一权归 Asset LRU**（ASSET-R03/MEM-R07）；Streaming 零自持账本、零自建 LRU、
零 Pinned 拒绝/冲突处置（Pinned 冲突处置 = Asset §5 既有面）；运行时解常驻禁令见 §1.2
```

### 2.6 观测与错误码 — v1-evolving / 0x0013 段子表

```
type StreamStats { u32 queueDepth; u32 inFlight; u64 dispatchedTotal; u64 completedTotal;
                   u64 failedTotal; u64 cancelledTotal; u32 starvationCount; f64 lastTickMs }
fn QueryStreamStats() -> StreamStats               // [Any]；PERF 面板数据源（Tick 耗时对账
                                                   //  PERF-R02 Game 线程预算；queueDepth/inFlight
                                                   //  与 Asset QueryAssetStats 联动对账）
Profiler 打点面：Update Zone（派发/结算分段）+ 队列水位计数——经 Streaming→Profiler 显式允许
  观测边（三处权威源在位，§1.3）；打点宏形态遵从 Profiler 详设 v1.2 守卫口径（PROF_GUARDED
  裁剪守卫覆盖全部调用点——PF-ARB-lessons 教训①）
```

错误码 0x0013_xxxx Streaming 段子表（InvalidParam/Busy/OutOfMemory 等通用错误复用 Core 通用段 0x0001，不经此表）：

```
0001 RequestInvalid       （请求非法：Guid::Null / weight<0 或 NaN / 空批次 / 意图与参数矛盾）
0002 QueueCapacityExceeded（队列余量不足整批拒绝——不静默丢弃、不部分接受）
0003 AlreadyFinished      （对终态批次的 Cancel/UpdatePriority 请求——幂等回执，不告警）
0004 BatchHandleInvalid   （句柄代际失效——MEM-R04 结构性消灭；查询面返回全零进度不告警，
                           生命周期管理面返回本码）
0005 PolicyInvalid        （驻留策略参数非法）
段登记：0x0013 为 Streaming 预留段（衔接 0x0012 Localization 之后；0x000B~0x0012 本身亦未登记，
八者同批回填，序 = 0x000B→0x000C→0x000D→0x000E→0x000F→0x0010→0x0011→0x0012→0x0013）；
分段权威登记位置 = Core 详设 §2.2 错误码分段登记表（Core §7 是 schemaId 持久化格式登记表，
与本段无关，勿混引）；撞号收口规则：0x000B~0x0012 已按登记序被同批八模块主张，本文档按
"下一可用顺延号 0x0013"申请，不预设超出该号的任何编号；批处理范围 = Core §2.2 分段表同批
回填 0x000B~0x0013 + rules/engine_rules.yaml error_segments 节（动词统一"新建"——UI-ARB-5
勘误口径）= **ST-ARB-5 文档维护工单**（非裁决项；与 0x000B~0x0012 合并执行单兼容，序尾追加）
```

### 2.7 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| StreamPriority/StreamIntent/StreamItemState/BatchProgress POD 布局、StreamBatchHandle 语义、Init/Shutdown/Submit/Update/UpdatePriority/Cancel/GetBatchState/GetItemFailure 签名、0x0013 段编号（含 0001~0005 全段子表） | **v1-frozen** |
| StreamConfig/StreamTickDesc/StreamTickResult/StreamStats/ResidencyPolicy 字段、SetResidencyPolicy 签名细节 | v1-evolving（只增不改） |
| 优先级候集实现（分桶/排序/aging）、去重合并实现、统计聚合实现 | internal |

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

### 3.1 请求表（[Game] 单写者主控）

```
StreamRequestStore { HashMap<BatchId, BatchRecord>; HandleTable<StreamBatch> }   // Owner=Streaming，[Game]
BatchRecord {
  progress: BatchProgress（原子计数族——[Game] 写侧结算点更新 + [Any] 无锁读，THR-R03
            可见性契约；对齐 Asset §3.1 Record.state 原子 u8 同族发布形态）；
  items: ItemRecord[]（Submit 时一次性分配，容量 = 批内请求数，生命周期 = 批次终态结算后
            经池空闲链回收——稳态零堆分配载体）
}
ItemRecord {
  guid: Guid; intent: StreamIntent;
  priority: StreamPriority（可变——UpdatePriority 唯一写点 [Game]）;
  itemState: StreamItemState（原子 u8——[Game] 写侧翻转 + [Any] 无锁读，同族形态）;
  failureRef: 索引（失败原因链真值源在 Asset GetFailure——**透传引用非复制**，本表仅存
            触发面定位索引，不缓存 FailureInfo 内容快照）;
  submitFrame: u64（aging 键，internal）
}
StreamBatchHandle 代际校验解析结构 = 模块自持「原子代际槽」SlotGeneration（HandleTable 槽内嵌
原子 epoch 计数槽——单写多读原子槽形态；写侧 = [Game] 唯一执行点：Submit 落代际 / 批次终结
回收递增 epoch；读侧 = [Any] 查询经句柄携带 epoch 与槽内 epoch 比对无锁校验）。
**该槽为 Streaming 自持结构，非既成 Core 设施**（PF-ARB-lessons 教训③自查口径——Core Handle
语义仅契约级复用 MEM-R04，代际解析结构自持落名，不虚构"经 Core 代际管理器"）
```

- **所有权**：BatchRecord/ItemRecord 归请求表；请求表归 Streaming；Guid 为跨模块合法引用形态（ASSET-R01）；无 GPU 资源（本模块无 RAHI 边，不入显存账本）；
- **Asset 派发回执形态（ST-ARB-4 已决议 = 方案 A，2026-11-29，归档 MODULE-BATCH-ARB11-19；Asset 侧契约面已回填 = Asset 详设 v1.3 §2.2 增补）**：ItemRecord **不持有 Asset 类型化句柄**——派发回执 = Asset 类型擦除异步加载入口（泛化提交 + ErasedLoadHandle 句柄返回，Asset v1.3 §2.2 增补面）返回的**类型擦除票据**；Unload 意图执行载体 = UnloadErased 同族入口（类型擦除票据直返，零类型信息回流）。**派发面可编码时点 = Asset 回填完成——已解除（Asset v1.3 于 2026-11-29 落账）**，Streaming 派发面自此可编码（调用点 [Game] 对齐 Asset Load [Game] 契约）。原文候选留档：A=Asset 增补类型擦除入口（胜出，UE FAsyncLoadingThread 泛化通道同构）vs B=DispatchPlan 值语义输出 + 上层执行 + 句柄回灌跟踪（不采纳）；
- **生命周期**：Submit（登记，一次性分配）→ Queued/Dispatched（调度中）→ 终态（Completed/Failed/Cancelled）→ 结算（进度冻结）→ 池回收（epochs 递增，旧句柄失效）；
- **禁止持有**：Asset 类型化句柄的长期所有权缓存（回执形态已落定为类型擦除票据——见上条；类型化 `AssetHandle<T>` 仍不进入本模块数据模型）；Asset 内部 Record/cpuBlob 的任何指针/引用（只允许经 Asset 公共契约面查询——API-R02 公共头禁 include 其他模块实现头）；渲染/动画/场景任何状态对象引用（§5.1 规则 4，数据模型层面即不存在此类字段）；跨帧缓存的 TickDesc/派发计划内部指针；
- **内存记账**：分配 MemTag 归属 = **Tag=Streaming（ST-2 已决议 = 方案 C，2026-11-29，归档 MODULE-BATCH-ARB11-19；MemTag 权威定义 = Core §2.3 v1.2 二十值枚举，既有 11 值零改动）**；Update/查询路径稳态零堆分配（MEM-R05，§6）。

---

## 4. 关键流程时序

> **线程归属与 Job 并行面总说明（硬约束对照落档）**：①调度执行 = 全部 [Game] tick 内（§2.3 Update 唯一入口），**零专属线程、零 Job 提交（ST-3 已决议 = 方案 A 落定终态，2026-11-29，归档 MODULE-BATCH-ARB11-19）**——THR-R06 合规零触面（无 std::thread 符号、无 JobSystem Submit 调用点；候选 B 专属调度线程否决留档）；②异步性完全由 Asset 加载管线承载（Asset IO 线程为 Asset 自有——**C-ARB-6 先例方向核对注记：C-ARB-6 放行方向 = 资源模块自建 IO 线程，Asset 是资源模块而 Streaming 不是，本模块不引用该先例主张任何自有 IO 线程/调度线程（PF-ARB-lessons 教训②适用域不外溢自查）；候选 B 若未来提请须独立仲裁，触 THR-R06/04 §2.1/Core §1.2 三冻结面**）；③查询面 = [Any]（原子发布，THR-R03）。

### 4.1 初始化

```
App（装配，服务注入通道 = G-ARB-20261128-1 推荐方案 B 承载；**ST-1 已决议注记：
  维持无边、服务注入为落定主通道，2026-11-29，归档 MODULE-BATCH-ARB11-19**）
→ Streaming::Init(StreamConfig)——时序晚于 Asset::Init（DAG 边向，Asset 契约面为派发前提）
  ├─ 请求表/池空闲链预分配（GeneralHeap，MemTag 归属 = Tag=Streaming——ST-2 已决议 = 方案 C，
  │   2026-11-29，归档 MODULE-BATCH-ARB11-19）
  ├─ 配置校验（容量/在飞/派发预算非零）——失败不进入服务态
  └─ 返回 Result<void>；预算 <1ms（纯内存初始化，零 IO 零线程创建）
等待点：无（同步完成）
```

### 4.2 每帧更新（[Game] tick，App 主循环装配点调用）

```
[Game] Update(StreamTickDesc)（每帧唯一调度入口，预算 ≤0.1ms——§6，满容量 4160 条目口径）
  ① 命令结算：本帧内累积的优先级更新/取消请求（全部调用面 [Game] 单写者，零跨线程队列；
     **生效时点落名（R2/建-3）**：UpdatePriority/Cancel 调用即登记入结算队列、Update ①
     命令结算点统一生效——与 [Game] 单写面一致，帧内可判定语义 = 同帧多次变更以登记序
     最后一次为准，§8 含可判定用例）
  ② 在飞跟踪：对 Dispatched 项轮询 Asset GetLoadState（NW-ARB-5 方案 A 轮询放行先例同构：
     与帧节拍对齐、零事件风暴；O(在飞数)。**先例差异注记（P2-1/R2）**：NW-ARB-5 放行 A
     的前提是 B 被"违 Core 单帧 ≤1000 事件告警"排除（唯一可行方案放行），该排除依据
     不外溢至 streaming 低频批次事件场景——本处仅取 A 方向轮询形态，ST-8 已决议 A 落定
     同口径）
       → Completed → 进度结算（Pinned 意图已于派发时映射 LoadFlags，此处仅状态翻转）
       → Failed → 原因链透传登记（错误码归 Asset 段不转译，§2.2）
  ③ 预算派发：按 band 序 → weight → aging 补偿从候选取 dispatchPerTick 项 → 经 Asset 类型
     擦除异步加载入口派发（**ST-4 已决议 = 方案 A，2026-11-29，归档 MODULE-BATCH-ARB11-19**：
     Asset 详设 v1.3 §2.2 增补面 = 泛化提交 + ErasedLoadHandle 句柄返回 + LoadChunked 分块
     入口，UE FAsyncLoadingThread 泛化通道同构；**回填完成注记已落账 = Streaming 派发面
     可编码时点解除**；Load/Warmup 意图映射经泛化提交承载，派发调用点 [Game] 对齐 Asset
     Load [Game] 契约）。ST-D-R2=A：派发统一调用 LoadErased；Asset 按清单决定整读或分块，
     Streaming 请求及驻留策略不携带分块提示。
  ④ 驻留策略评估：Release/派发 Pinned 映射水位评估（零自持账本——意图面经 Asset 契约提交）
  ⑤ 统计与打点更新（观测边，守卫宏形态——教训①）
帧末：进度原子发布（[Any] 查询面可见，THR-R03）
```

### 4.3 异步路径（streaming 自身零异步面）

```
派发后：加载执行完全在 Asset 管线内（[IO 线程] 读解码 → [Game 提交点] 装配 → Ready——Asset §3.2
  数据流，streaming 全程不在链上）；streaming 侧仅有 [Game] 轮询与 [Any] 查询两个无阻塞触点
完成感知：轮询拉取（**ST-8 已决议 = 方案 A，2026-11-29，归档 MODULE-BATCH-ARB11-19**；
  事件候选 B 不采纳留档——零事件发布面为终态口径，Event ABI 零触碰随之落定）
取消传播：Queued = 纯出队；Dispatched = 停止跟踪 + Unload 意图（经 Asset UnloadErased 同族
  入口以类型擦除票据提交——ST-4 方案 A 回执形态落定；Asset 侧继续/终止执行由
  Asset 既有契约语义决定——streaming 不宣称可中断 Asset 加载，不虚构取消原语）
```

### 4.4 关停（THR-R09 streaming 段）

```
停产帧 → 拒绝新提交（通用段 Busy）→ 未派发 Queued 项全部置 Cancelled（纯内存操作，
  零 Job 撤销需求）→ Dispatched 项停止跟踪 + 按驻留策略提交 Unload 意图（仅临时态；
  Pinned 资源不动——ASSET-R03）→ 在飞轮询结算（有界超时，THR-R08）→ 统计落账（诊断产物）
→ 析构（**先于 Asset**——模块逆序析构，DAG 边向；关停段零 Asset 契约面调用先于 Asset
  自身关停的越序风险——streaming 在 Asset Shutdown 前完成全部交互）
```

---

## 5. 异常失败路径与降级

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 请求非法（Null Guid/负权重/空批次） | Submit 入口校验 → Result{0x0013_0001}，整批拒绝 | 上层修正重试；不崩溃、无半批残留 |
| 队列容量超限 | 0x0013_0002 整批拒绝（不部分接受、不静默丢弃）+ 面板告警计数 | 上层按优先级裁剪后重提交；不崩溃 |
| 句柄代际失效 | 生命周期管理面 → 0x0013_0004；查询面 → 全零进度不告警 | MEM-R04 结构性消灭（代际槽自持，§3.1）；上层重新 Submit |
| Asset 加载失败（NotFound/CorruptData/DecodeFailed 等） | GetLoadState 轮询得 Failed → 项置 Failed + 原因链**透传**（GetItemFailure 引用 Asset GetFailure，错误码归 0x0005 段不转译） | 失败处置（占位/重试策略）归上层；streaming 不重试不降级——不复制 Asset §5 既有失败路径 |
| 派发预算超额（候集切片 >dispatchPerTick） | 超额项顺延下帧（进度不回退） | 对齐 Asset 装配消息顺延口径；连续顺延 → starvationCount 计数 + 面板告警 |
| 饥饿（低 band 长期未派发） | aging 窗口提权（internal 实现） | starvationCount 统计；策略参数调整归上层 |
| 驻留策略参数非法 | 0x0013_0005 拒绝生效，保留上一策略 | 策略热更失败不影响在途批次 |
| 关停期提交 | 通用段 Busy 拒绝 | 关停不阻塞（THR-R08/R09）；Queued 清理零开销、Dispatched 停止跟踪 |
| 稳态堆分配 >0（Update/查询路径） | MemTag 面板定位（Tag = Streaming——ST-2 已决议 2026-11-29，归档 MODULE-BATCH-ARB11-19） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现查询/调度路径零分配 |

---

## 6. 性能预算与约束

| 项 | 预算 | 依据 |
|---|---|---|
| Update（每帧调度入口） | ≤0.1ms @满容量 4160 条目（queueCapacity 4096 + maxInFlight 64；候选拓扑切片 + O(在飞数) 轮询） | PERF-R02 Game 线程 8ms 预算占比 ≤1.25%（单帧）；容量口径统一见 §2.1（P2-2/R2） |
| Submit | O(n 登记) ≤2µs/条（零 IO 零派发副作用） | — |
| GetBatchState/QueryStreamStats | O(1) | 原子计数读 |
| 主线程装配等待增量 | 0（派发后零等待、零阻塞调用） | ASSET-R06/PERF-R04 不因调度层劣化 |
| 调度路径堆分配 | 稳态 0（池空闲链 + 结算复用；增长期分配计入统计） | MEM-R05 |
| 队列/请求表常驻 | ≤4MB（满容量 4160 条目口径——1 万队列条目场景须 capacity≥16384 显式调容，其常驻预算另行核算，本项不默认覆盖） | Tag = Streaming（ST-2 已决议 2026-11-29，归档 MODULE-BATCH-ARB11-19） |
| Profiler 打点开销 | ≤100ns/Zone（对齐 06 §3 与 Profiler §6 口径） | 观测边内 |
| 取消开销 | Queued 态纯出队 O(1)（零派发撤销原语引用） | §2.4 语义分层 |

**热点函数**：候选拓扑切片（band 桶序 + aging 比较）、在飞轮询状态翻转、进度原子计数更新。**性能风险点**：① 高频 UpdatePriority 风暴下的候集重排（实现归 internal——惰性重排/增量堆，契约只承诺派发序语义不变）；② 在飞轮询随 maxInFlight 线性增长（默认 64，上限配置告警）；③ 大批次（千项级）Submit 一次性分配峰值（分块登记预留，internal）。

**压测验收**（进入回归基准，与 06 §3 机制联动；**配置覆盖声明（P2-2/R2 容量口径统一）**：下列基准均按默认配置 queueCapacity 4096 + maxInFlight 64 = 满容量 4160 条目执行，其中"1 万"指**累计提交量**而非队列条目峰值——若验收"1 万队列条目"场景，须 capacity≥16384 显式调容后另行压测，本基准不默认覆盖）：1 万累计请求提交 + 稳态 tick 全程 Update ≤0.1ms/帧；优先级风暴（每帧 1000 次 UpdatePriority）TSAN 干净且派发序语义不变；取消风暴（1000 项）纯出队开销可忽略；30 分钟长跑零泄漏 + 调度/查询路径稳态零堆分配（MemTag 速率表）；queueDepth/inFlight 与 Asset QueryAssetStats 对账一致。

---

## 7. 序列化/持久化规则

- **Streaming 无自有持久化格式**：零 schemaId 登记、零迁移器、零版本头写出（Core §7 登记表不增行）；
- **流式块索引归 Asset 持久化面**：资源块偏移/长度索引（GUID→块定位）属 Asset §7 子格式登记表管辖（资源清单 0x0002_0100 及 .k* 子格式）——Streaming 仅经 Asset 契约面消费索引产物，不读取、不缓存、不自行解析索引文件；
- **零 .guid 元文件操作**（Asset §7 禁令同源：禁止修改 .guid 文件"修复"加载失败——Streaming 无任何 GUID 固化/重建路径）；
- StreamConfig/ResidencyPolicy 为装配期运行时配置，非持久化面（由 App 装配层提供，无落盘契约）；StreamStats/诊断计数为诊断产物，非兼容承诺接口（internal）；
- 无 ECS 组件序列化钩子（无 ECS 边）；无 Scene 侧字段登记需求（DAG 无边）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 提交→派发→跟踪→结算全链（Load/Warmup/Release 三意图分别映射 Asset 对应契约面）；band 序先于 weight 的派发序断言；同 band 同 weight 按 submitFrame aging 序；UpdatePriority 中途改优先级后派发序生效（生效时点按 §4.2① 结算点统一生效口径判定）；**SetResidencyPolicy 生效路径正向用例（R2/建-1）**：① dispatchPerTick 覆盖生效断言——策略设置后下一 Update 恰按覆盖值派发（非沿用 StreamConfig 值，两项计数逐帧对账）；② releaseOnCancel=true 时 Dispatched 批次 Cancel 后 Unload 意图提交断言（经 Asset 契约面意图登记对账；releaseOnCancel=false 对照组断言不提交 Unload 意图）；completeAsPinned 映射后 Asset LoadFlags Pinned 到位（经 Asset GetLoadState/ResidencyStats 对账）；GetItemFailure 透传 Asset 原因链逐字一致（不转译断言） |
| 边界 | queueCapacity 满整批拒绝（不部分接受断言）；maxInFlight 上限处派发暂停、结算后恢复；deadlineFrame=0 无 deadline 语义；aging 窗口边界提权；同批同 Guid 去重合并；批次终态后 Cancel/UpdatePriority 幂等（0x0013_0003 不告警）；**同帧多次 UpdatePriority/Cancel 生效时点可判定用例（R2/建-3）**：同帧内多次变更调用后经 Update 命令结算点统一生效，以登记序最后一次为准（逐帧观测断言，不存在调用即翻转/结算序歧义）；代际失效句柄全 API 安全（回收后旧句柄查询全零进度、管理面 0004——SlotGeneration epoch 比对路径）；dispatchPerTick=1 时每帧恰派发一项；满容量 4160 条目（4096+64）下 Update ≤0.1ms（§6 基准配置口径） |
| 异常 | Asset 加载失败全谱透传（NotFound/CorruptData/DecodeFailed 注入 → 项 Failed + 原因链一致）；队列满 → 0002；策略非法 → 0005；关停期提交 → Busy；OOM 注入 → 批次失败 + 池回收零泄漏；顺延路径（预算超额）进度不回退 |
| 并发 | GetBatchState/GetItemFailure/QueryStreamStats [Any] 轮询与 [Game] 写侧原子发布可见性（THR-R03 契约，TSAN 干净）；多线程并发查询与批次终结回收竞态（SlotGeneration 单写多读原子槽验证）；Update 单写者断言（双线程调用 = 违规断言触发）；取消与轮询结算竞态无撕裂 |
| 性能 | §6 压测项进回归基准（默认配置满容量 4160 条目口径；"1 万"= 累计提交量，1 万队列条目场景须 capacity≥16384 显式调容另行压测——§6 配置覆盖声明，P2-2/R2）；Update Zone 与 lastTickMs 对账；queueDepth/inFlight 与 Asset QueryAssetStats 联动对账 |
| 合规 | **零渲染/动画状态符号扫描**（§5.1 规则 4 行为边界）：编译单元对 RenderView/Camera/Frustum/AnimationClip/Skeleton/姿态/播放状态类符号引用 = 0，且 StreamPriority/StreamRequestDesc 值语义输入面零场景/渲染/动画派生字段（结构证明）；**零自有 IO 符号**（文件读写原语调用 = 0、零 FileSystem 引用、零 Asset loaders/importers 实现头 include——API-R02 + navigation"零文件 IO"同构口径）；**零虚构设施扫描**（"经 Core 限流器/代际管理器/IO 设施"类表述 = 0——代际解析结构与限流面均为模块自持；类型擦除派发仅经 Asset 侧已回填的增补入口承载（ST-4 已决议 A，Asset 详设 v1.3 §2.2），零自行虚构跨模块设施——PF-ARB-lessons 教训③）；**零 Asset 状态机复制**（LoadState 枚举值本模块零再声明、零状态翻译表——真值源单一性扫描）；无边即禁全集 include 扫描（Math/RAHI/ECS/Renderer/Scene/Physics/Animation/Audio/UI/Network/Input/Localization/Editor）；零事件发布面扫描（RegisterEvent/Publish 调用点 = 0——Event ABI 零触碰，ST-8=A 落定终态）；零 Job 提交/零线程创建符号（THR-R06，ST-3=A 落定终态）；LoadSync 零调用点（ASSET-R02 机读核对）；直接 new/delete = 0（MEM-R01）；Profiler 调用点经裁剪守卫且总数审计（观测边内，教训①）；路径/文件名字面量引用资源 = 0（ASSET-R01 字符串扫描） |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| ST-ARB-1 | App→Streaming 上行消费边登记确认（NW-ARB-9/NV-ARB-1/LC-ARB-1 同构） | 01 §3.1 边清单 / global_deps.md / engine_rules.yaml dag_edges（三处权威源） | ✅ **已决议（2026-11-29，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md）= 方案 A（维持无边，服务注入承接）**：App→Streaming 边维持未登记口径（三处权威源零回填），App 消费面（Init/Submit/Update/优先级输入/关停装配）以服务接口注入承接（G-ARB-20261128-1 推荐方案 B 承载）；§1.3 落定注记已同步；ST-ARB-6 装配效力确认随方案 A 承载。原文候选留档：A=维持无边（胜出）vs B=登记静态直调边（不采纳，不再提请） |
| ST-ARB-2 | Streaming 内部记账 MemTag 归属 | MemTag v1.1 枚举冻结面（04 §1.1/Core §2.3）/ MEM-R01 | ✅ **已决议（2026-11-29，归档 MODULE-BATCH-ARB11-19.md）= 方案 C（新增 Tag=Streaming）**：MemTag 权威定义随 Core §2.3 v1.2 增补 Tag=Streaming（同批九新 Tag：Animation/Input/Audio/UI/Network/Profiler/Navigation/Localization/Streaming；ARB-D06 枚举递增流程，R-ARB-6 先例），本模块请求表/池空闲链/结算记账全量记 Tag=Streaming（§3.1/§4.1/§5/§6 已同步落定值）。原文候选留档：A=借 Tag=Temp（已被 R-ARB-6+S-ARB-5 否决）/B=借 Tag=Asset（语义失配）/C=新增 Tag（胜出） |
| ST-ARB-3 | 流式调度线程归属 | THR-R06 / 04 §2.1 / Core §1.2（三冻结面）/ C-ARB-6 | ✅ **已决议（2026-11-29，归档 MODULE-BATCH-ARB11-19.md）= 方案 A（零专属线程/零 Job，全部调度 [Game] tick 内）**：调度为轻量元数据操作（预算 ≤0.1ms，无并行收益）的默认表述升格为落定终态（§1.2/§4 头注已同步）；候选 B=专属调度线程否决留档（未来若提请仍须独立仲裁，触 THR-R06 allowed_dirs/04 §2.1 线程角色/Core §1.2 三冻结面；C-ARB-6"资源模块自建"先例不外溢本模块的方向核对注记维持有效） |
| ST-ARB-4 | Asset 派发入口形态（类型擦除入口/流式分块入口） | Asset 详设 §2.2/§2.3 / NW-ARB-4/IN-ARB-10 同构 / API-R03 | ✅ **已决议（2026-11-29，归档 MODULE-BATCH-ARB11-19.md）= 方案 A（Asset 增补类型擦除异步加载入口 + 流式分块入口；UE FAsyncLoadingThread 泛化通道同构）**：Asset 详设 v1.3 §2.2 已同日完成契约面回填（泛化提交 + ErasedLoadHandle 句柄返回 + LoadChunked 分块入口，v1-evolving 只增通道，不改 Asset 既有 v1-frozen 签名）——**回填完成注记落账，Streaming 派发面可编码时点解除**（§3.1/§4.2③ 已同步）；候选 B=DispatchPlan 值语义输出 + 上层执行 + 句柄回灌跟踪不采纳留档（零 Asset 契约面增补形态随 A 落定而关闭） |
| ST-ARB-5 | 0x0013 错误码段批处理回填 | Core §2.2 错误码分段登记表（分段权威位置）/ rules/engine_rules.yaml error_segments | 文档维护项（非裁决项；AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5/NW-ARB-8/PF-ARB-5/NV-ARB-6/LC-ARB-6 同构）。批处理范围 = Core §2.2 分段表**同批回填 0x000B（animation）/0x000C（input）/0x000D（audio）/0x000E（ui）/0x000F（network）/0x0010（profiler）/0x0011（navigation）/0x0012（localization）/0x0013（streaming）**，按 0x000B→…→0x0013 序登记 + engine_rules.yaml **新建 error_segments 节**（动词统一"新建"）；**批处理范围与 0x000B~0x0012 合并执行单兼容**（0x0013 序尾追加不破坏已登记顺序）；回填覆盖 Streaming 段子表 0001~0005 全集。**批处理范围增补附带项（P2-3/R2）**：pipeline_status streaming 行观测边漏记订正——[core, asset] → **[core, asset, profiler]**（与 01 §3.1 L1 基础服务组边清单 / global_deps.md / engine_rules.yaml dag_edges 三处权威源对齐；LC 批次同构先例），并入本工单同一执行单 |
| ST-ARB-6 | 装配路径最终效力确认 | G-ARB-20261128-1 工单① / API-R05 通道 3 | 文档维护/确认项（非裁决项）：G-ARB-20261128-1 为对标放行·推荐结论留档（**非人工已决议**——引用前按 PF-ARB-lessons 教训②核对放行状态，本文档全文按"推荐复用、最终效力待人工确认"口径引用，无默认采纳表述）；本项仅登记"人工最终确认"待办（NV-ARB-5 同构；ST-1 方案 A 落定后，服务注入为主通道的承载形态已定，本项仅余确认待办） |
| ST-ARB-7 | 职责扩展确认项（防自行实现登记） | 职责口径（01 §2"资源流式加载调度"）/ 人工约束 8 | 登记**不做**清单的扩权出口（任何实现 = 职责扩权须人工确认，禁止自行实现）：① LOD 决策；② 场景/区域分区策略；③ 后台线程磁盘格式优化（打包/压缩/块索引格式）；④ 网络流式（资源网络拉取/预取）；⑤ 运行时解常驻（Unpin 绕行面）。若未来需求出现，走职责边界修订仲裁（NV-ARB-7 同构口径） |
| ST-ARB-8 | 加载完成通知机制 | §4.2② / §4.3 / API-R05 / Core §2.8 Event ABI | ✅ **已决议（2026-11-29，归档 MODULE-BATCH-ARB11-19.md）= 方案 A（轮询拉取主通道）**：加载完成感知 = GetLoadState 轮询映射落定（§1.2/§4.2②/§4.3 已同步）；候选 B=批次结算事件经 Core 总线发布不采纳留档（零事件发布面为终态口径，Event ABI 冻结面零触碰随之落定）；LC-ARB-4① 口径（两合规候选权衡）的先例同构引用维持原注记方向 |

> 工单移交：以上工单由 engine-architecture-guardian 收集为权衡工单；**ST-ARB-1/2/3/4/8 已于 2026-11-29 人工决议（ST-1=A / ST-2=C / ST-3=A / ST-4=A / ST-8=A，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md；宪法升 v1.5：MemTag v1.2 九新 Tag + THR-R06 三增补）并结项**（ST-4 的 Asset 侧契约面回填随 Asset 详设 v1.3 同日落账）；ST-ARB-5/6/7 为文档维护/确认批处理项（均非裁决项）。决议不触碰：MemTag 既有枚举值（ST-2 经新增值通道 v1.2 落定，既有 11 值零改动）、Event ABI 冻结面（ST-8=A 轮询落定——零事件发布面为终态）、Asset 既有 v1-frozen 加载契约面（ST-4 为增补落账非修改，Asset 既有签名零改动）、THR-R02 v2/E-ARB-5（已决议面——本模块无 ECS 组件写路径，不复用不外溢其授权口径）。

---

## 自查记录（生成侧，随文档归档）

- **章节完整性**：§0~§9 十节全有；14 项必备内容逐项落位——§0 评审记录（R1 通过 + R2 修订轮次行 + R3 决议回填行）/§1 定位与边界（1.2 明确不做逐条禁项含 §5.1 规则 4 逐字行为边界条目 + 零自有 IO 面 + LOD/分区/磁盘格式/网络流式防自行实现 + 1.3 App 消费边三处权威源实证专项说明）/§2 对外 API 契约（签名级 + 逐签名线程标注 + ABI 档位逐组标注 + §2.7 ABI 总表 + §2.6 错误码段 0x0013 顺延申请含 0001~0005 全段子表 + 撞号收口规则"下一可用顺延号"）/§3 数据模型与所有权、生命周期、指针引用约束（3.1 含 SlotGeneration 代际解析结构落档 + MemTag 落定值 + Asset 派发回执形态落定值 + 禁止持有清单）/§4 关键时序（4.1 初始化/4.2 每帧更新/4.3 异步/4.4 销毁，含线程归属与 Job 并行面总说明——零专属线程/零 Job 已决议终态 + C-ARB-6 方向核对注记）/§5 异常失败路径与降级（含 Asset 失败透传不转译口径）/§6 性能预算（预算表 + 热点 + 风险 + 压测验收）/§7 序列化/持久化规则（无自有持久化——注明；流式块索引归 Asset 持久化面 + 零 .guid 操作）/§8 测试清单（正常/边界/异常/并发/性能/合规六类，含零渲染/动画状态符号扫描合规用例）/§9 遗留待决策点（方案级候选 8 单，五项已决议结项）；
- **依赖边与 DAG 一致**：出边仅 Streaming→Core/Asset + Streaming→Profiler（显式允许观测边，**三处权威源逐一实证在位**：01 §3.1 L1 基础服务组行 / global_deps.md 行 / yaml dag_edges 行）；无新增边、无删边；App→Streaming 三处权威源均未登记已实证（ST-1 方案 A 落定 = 维持未登记口径即终态，未自行改边、未声称"已在 DAG"，§1.3 允许依赖表不列 App）；无边即禁全集 13 模块逐条登记；
- **§5.1 规则 4 行为边界三层落位**：§1.2 条目①逐字保留 + 优先级输入值语义合规声明（StreamPriority 零场景/渲染/动画派生字段，§2.2 结构证明）/§3.1 禁止持有条目/§8 零渲染/动画状态符号扫描合规用例；零 RenderView/Camera/Frustum/AnimationClip/Skeleton/姿态/播放状态引用；
- **与 Asset 划界落位**：调度层四职责（优先级/预算/排队/驻留策略）显式；加载执行全部委托 Asset 既有契约面（Load/Warmup/Unload/SetPinned/GetLoadState/GetFailure 逐项核实为 Asset §2.2/§2.4 在档契约）+ ST-4 方案 A 落定后新增的类型擦除增补入口（Asset v1.3 §2.2 回填，泛化提交 + 句柄返回 + 分块入口）；零自有 IO 面（§1.2/§8 合规扫描）；零 Asset 契约面自行增补（类型擦除入口为 Asset 侧裁决并回填，本模块未自行裁决、未自行增补）；零 Asset 状态机/账本/LRU 复制（真值源单一性声明 + §8 扫描项）；
- **冻结面触碰核查**：MemTag v1.1（ST-2 走新增值通道，已随 Core §2.3 v1.2 落账，既有 11 值零改动）、Event ABI（ST-8=A 轮询落定——零事件发布面为终态，候选 B 留档不采纳）、THR-R02 v2/E-ARB-5（不复用不外溢——本模块无 ECS 组件写路径，§4 头注显式声明）、Asset 既有 v1-frozen 面（零修改申请，ST-4 为增补落账）、宪法 DEP/API/MEM/THR/ASSET 条目零修改——全文未触碰任何冻结面；
- **PF-ARB-lessons 三条教训自查**：①跨模块调用点（Profiler 打点）已按 PROF_GUARDED 守卫形态登记并纳入 §8 合规扫描；②先例引用逐一核对放行状态与方向（NW-ARB-5 方案 A=放行——R2 差异注记：其 B 排除依据为"违 Core 单帧 ≤1000 事件告警"，不外溢至 streaming 低频批次事件场景，三处引述均落注记、ST-ARB-8 改标 LC-ARB-4① 口径（P2-1/R2）；R-ARB-6+S-ARB-5=已决议否决借 Temp、G-ARB-20261128-1=推荐留档非已决议、**C-ARB-6=资源模块自建方向，Asset 是资源模块而 Streaming 不是——不引用不外溢，§4 头注与 ST-ARB-3 双落位**、A-ARB-5 方案 B=已决议仅作 Asset 迁移器面背景不构成引用主张）；③零虚构跨模块设施（本模块零"经 Core XXX"表述——限流面为 StreamConfig 配置驱动的模块自持排队、代际解析结构 = 模块自持 SlotGeneration、IO 面 = 零自有零引用；类型擦除派发 = 经 Asset 侧已回填的增补入口承载（ST-4 已决议 A），生成期"入口不存在、不虚构设施"的历史口径已随 Asset v1.3 回填解除并同步改写；§8 合规表含零虚构设施扫描项）；
- **撞号收口规则执行**：0x0013 按"下一可用顺延号"申请（0x000B~0x0012 已按登记序被同批八模块主张），不预设超出该号的编号；ST-ARB-5 批处理范围与 0x000B~0x0012 合并执行单兼容（序尾追加）；
- **NW-ARB-9 教训执行**：App→Streaming 消费边三处权威源（01 §3.1 App 行 / global_deps.md app 行 / engine_rules.yaml dag_edges App 行）逐一实证均未登记（2026-11-28）→ 登记 ST-ARB-1 人工确认前置工单（NV-ARB-1/LC-ARB-1 同构口径），未自行改边、未声称"已在 DAG"、回填生效前 §1.3 不列 App——ST-1 方案 A 落定后该口径即为终态；
- **硬约束 8 职责边界核查**：LOD 决策/场景分区策略/后台线程磁盘格式优化/网络流式四项全部登记为不做清单 + ST-ARB-7 扩权出口（防自行实现）；无超出"资源流式加载调度"职责的功能；
- **零代码核查**：全文无 C++ 代码/shader/CMake（伪签名为 Core §2 记法约定的意图级描述）；无 error_segments 自行回填、无 DAG 边自行修改、无 Asset 登记表自行回填（ST-4 契约面增补由 Asset 侧详设落账）。
- **R2 修订核销自查（2026-11-28，guardian R1 结论=通过）**：P2-1~P2-4 + 建-1~建-3 七项逐条核销（清单见 §0 R2 行），修订范围仅限意见覆盖面——模块边界、DAG 边集（Streaming→Core/Asset + Profiler 观测）、当时 ST-ARB-1/2/3/4/8 waiting-arbitration 口径（维持登记，不降级不升级）零触碰，无越界改动、无代码。
- **R3 批次决议回填自查（2026-11-29，工单包 ⑪~⑲，归档 MODULE-BATCH-ARB11-19）**：ST-ARB-1/2/3/4/8 五项落定值回填（清单见 §0 R3 行），修订范围仅限决议覆盖面——模块边界、DAG 边集（Streaming→Core/Asset + Profiler 观测）、既有 v1-frozen 签名、§7 持久化零自有格式口径零触碰；ST-4 = Asset 侧增补裁决（Asset v1.3 §2.2 同日回填落账），本模块未自行增补任何 Asset 契约面、未虚构设施；无代码。
- **ST-RE-R1 勘误自查（2026-11-29，guardian 批处理裁定）**：§2.5 dispatchPerTick 字段注记与 SetResidencyPolicy 校验注记两处按 A 口径勘误（0 恒非法 + 缺省 = 初始未设置态沿用 StreamConfig 值），消除两处表述并存歧义；v1-evolving 字段面零扩张（A 口径零字段面变更）、既有冻结面零触碰；ST-6 叶 §9 ST-RE-R1 行同步改标已执行闭合。
