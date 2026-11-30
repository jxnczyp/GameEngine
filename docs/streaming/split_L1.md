# Streaming 模块 · 第一层拆分文档（split_L1）

> 上位文档：[streaming_module_detailed_design.md](../streaming_module_detailed_design.md) v1.3（R3 批次决议回填完成；ST-1=A / ST-2=C / ST-3=A / ST-4=A / ST-8=A 已结项，归档 [MODULE-BATCH-ARB11-19](../arbitration_records/MODULE-BATCH-ARB11-19.md)）
> 依赖规则权威：[01_modules_dag.md](../01_modules_dag.md) §3.1 与 [global_deps.md](../global_deps.md) v1.4（`streaming: [core, asset, profiler]`——profiler 为显式允许观测边）
> 层契约：[02_layers_contracts.md](../02_layers_contracts.md)
> 拆分者：module-splitter　状态：**v1.0 新产出，待 engine-architecture-guardian 校验（依赖/循环依赖/粒度合理性）**
> 拆分文档随叶子冻结落卷（2026-11-29，9 新模块叶子批次）一并冻结（原挂起叶 dispatch_plane 已于 2026-11-29 补冻结——仲裁工单 B 裁定回填+guardian 放行）
> 决议前置确认：ST-4 派发面可编码时点已解除（Asset 详设 v1.3 §2.2 增补面回填落账，2026-11-29）——派发面与轮询回执接缝按已回填契约面登记，不虚构设施。

> ⚠️ **工单输入差异注记（交 guardian 核对）**：本工单描述中 global_deps v1.4 记作 `streaming: [core, asset, scene]`；**权威文件 global_deps.md v1.4 实际登记为 `streaming: [core, asset, profiler]`**（第 25 行），与详设 §1.3 三处权威源（01 §3.1 边清单 / global_deps.md / engine_rules.yaml dag_edges）一致。详设 §1.2 无边即禁全集明确禁 Scene（"不做场景分区策略"同源），若存在 streaming→scene 边主张属**禁止边违宪**。本拆分按权威源 `[core, asset, profiler]` 执行，**未引入任何 scene 依赖**；请 guardian 复核工单文本笔误并确认无未登记边变更。

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1——Streaming = 资源流式加载**调度层**："加载意图 → 派发计划 → 资产就绪跟踪"，四职责 = 优先级排序 / 每帧派发预算 / 排队取消管理 / 驻留策略映射；加载执行全部委托 Asset 契约面，自身零加载管线、零 IO、零线程、零事件发布。
2. **天然断层**（按数据/职责切分，非按 UI/文件切分）：
   - **契约数据轴**：v1-frozen POD 布局 + 0x0013 错误码段 + 线程标注——纯类型面，零逻辑，唯一定义点独立成块（防头文件环）；
   - **服务承接轴**（ST-1=A 落定）：App→Streaming 边**维持未登记**，App 消费面（Init/Submit/Update/优先级输入/关停装配）以**服务接口注入**承接——注入面外壳与转发逻辑独立成块；
   - **请求台账数据轴**：StreamRequestStore / BatchRecord / ItemRecord / SlotGeneration 代际槽 / 池空闲链——同一份 [Game] 单写者主控数据，强内聚独立成块；
   - **决策与执行轴**：优先级候集切片 + 预算派发（决策）、在飞轮询回执结算（跟踪）、驻留策略评估（意图映射）——三条低耦合逻辑线各自成块；
   - **编排轴**（ST-3=A 落定）：[Game] tick 五段时序（命令结算→轮询→派发→驻留评估→统计发布）+ 关停段——同一单写面上的强内聚序列逻辑独立成块；
   - **观测轴**：StreamStats 聚合 + Profiler 打点（Streaming→Profiler 显式允许观测边）独立成块。
3. **决议对拆分的影响**（工单包 ⑲ 五项落定值逐条落位）：
   - **ST-1=A（无边服务注入）**→ 服务接口注入外壳独立成叶（ST-2），承接 G-ARB-20261128-1 推荐方案 B 承载形态；层内无静态直调 App 面；
   - **ST-2=C（MemTag=Streaming）**→ Tag=Streaming 记账落位集中在**请求台账叶**（ST-3：池空闲链/请求表/结算记账全量）+ 契约叶注记（ST-1），Core §2.3 v1.2 权威枚举；
   - **ST-3=A（零专属线程，[Game] tick）**→ 全部调度编排收拢于 tick 编排叶（ST-8）单写面；全模块零线程/零 Job 符号为合规红线（THR-R06），各叶禁止清单逐条登记；
   - **ST-4=A（Asset 类型擦除入口）**→ 派发面叶（ST-4）经 Asset v1.3 §2.2 的 LoadErased 派发并取得 ErasedLoadHandle（Asset 内部选择读取路径）；类型擦除票据落位登记于请求台账叶（ST-3）ItemRecord；**类型化 AssetHandle<T> 零进入本模块**；
   - **ST-8=A（轮询主通道）**→ 在飞跟踪叶（ST-5）经轮询拉取感知完成，零事件发布面（Event ABI 零触碰）随之落定；跟踪叶禁止清单含零 RegisterEvent/Publish 调用点。
4. **粒度务实原则**：streaming 模块预估总量约 1900~2000 行业务 C++，**8 叶子为合理区间**；全部叶子 ≤500 行满足停止条件，无需 split_L2。

## 2. 子模块总览

| # | 子模块 | 目录名 | 标记 | 预估业务 C++ 行数 | 是否豁免 |
|---|---|---|---|---|---|
| ST1 | 契约面（contract） | `contract/` | 【叶子，停止拆分进入精细设计】 | ~180 | 否 |
| ST2 | 服务外壳（service_shell）——StreamingSys 服务接口注入落位 | `service/` | 【叶子，停止拆分进入精细设计】 | ~200 | 否 |
| ST3 | 请求台账（request_store）——MemTag=Streaming 预分配落位 | `store/` | 【叶子，停止拆分进入精细设计】 | ~380 | 否 |
| ST4 | 预算派发面（dispatch_plane）——派发面（经 Asset 类型擦除入口）落位 | `dispatch/` | 【叶子，停止拆分进入精细设计】 | ~320 | 否 |
| ST5 | 在飞跟踪结算（inflight_tracker）——轮询回执接缝落位 | `tracker/` | 【叶子，停止拆分进入精细设计】 | ~260 | 否 |
| ST6 | 驻留策略面（residency_policy） | `residency/` | 【叶子，停止拆分进入精细设计】 | ~180 | 否 |
| ST7 | 统计观测（observability_stats） | `stats/` | 【叶子，停止拆分进入精细设计】 | ~160 | 否 |
| ST8 | tick 编排器（tick_orchestrator）——预算调度 [Game] tick 落位 | `orchestrator/` | 【叶子，停止拆分进入精细设计】 | ~260 | 否 |

合计 ≈ 1940 行。**全部叶子 ≤500 行，满足停止条件，无需 split_L2**。

**层内依赖图（唯一权威依赖图；记法统一：A→B = A 依赖 B，箭头指向被依赖方；模块级边全部落在 DAG 允许集 {Core, Asset, Profiler} 内，叶子子模块依赖必须落在父模块允许依赖集合内——global_deps v1.4 禁止依赖清单第 3 条）**：

```
ST2 (服务外壳) ──▶ ST1 (契约面)
ST2 ──▶ ST3 (请求台账：Init 预分配 / Submit 登记 / Cancel Queued 出队 / 查询面转发)
ST2 ──▶ ST8 (tick 编排器：UpdatePriority/Cancel 命令登记入结算队列 / Update 调用 / Shutdown)
ST8 ──▶ ST3 (命令结算：优先级改写 / Queued 纯出队 / 批次终结回收)
ST8 ──▶ ST4 (预算派发面)
ST8 ──▶ ST5 (在飞轮询结算)
ST8 ──▶ ST6 (驻留策略评估)
ST8 ──▶ ST7 (统计与打点发布)
ST4 ──▶ ST1 · ST4 ──▶ ST3（候集只读切片） · ST4 ──▶ Asset（类型擦除派发接缝）
ST5 ──▶ ST1 · ST5 ──▶ ST3（状态翻转/进度原子写） · ST5 ──▶ Asset（GetLoadState 轮询 + GetFailure 透传接缝）
ST6 ──▶ ST1 · ST6 ──▶ Asset（UnloadErased 意图提交接缝；策略存储自持）
ST7 ──▶ ST1 · ST7 ──▶ Profiler（观测边）
ST3 ──▶ ST1 · ST3 ──▶ Core（Handle 语义复用 / GeneralHeap 分配 / MemTag=Streaming 记账）
ST1 ──▶ Core（Handle/Result/ErrorCode/MemTag 语义契约级复用，零实现依赖）
```

**无环保证**：层内边集全部单向；ST3/ST6/ST7 为被消费侧（无层内出边，仅 ST1/Core/Asset/Profiler 向下）；共享类型唯一落位于 ST1 契约面（模块级独立契约头，对标 app_runtime_state.h 先例），无文件级 include 环。

**派发面可编码性确认**：ST4 对 Asset 的接缝全部引用 Asset 详设 v1.3 §2.2 已回填的增补面（ST-4=A 落定），零虚构设施（PF-ARB-lessons 教训③）。

## 3. 叶子明细

### ST1 契约面（contract）

- **单一职责**：Streaming 对外契约类型与错误码段的**唯一权威定义点**——v1-frozen POD 布局、v1-evolving 字段集、0x0013 段子表、逐签名线程标注、SlotGeneration 语义声明。
- **职责边界**：
  - 做：StreamPriority/StreamIntent/StreamRequestDesc/StreamBatchHandle/StreamItemState/BatchProgress/StreamConfig/StreamTickDesc/StreamTickResult/StreamStats/ResidencyPolicy 类型声明（ABI 档位逐组标注，§2.7 总表）、0x0013_0001~0005 段子表枚举、全公共签名线程标注（[Game]/[Any]，THR-R01）、MemTag=Streaming 记账归属声明（ST-2=C 落定值引注）；
  - 不做：任何实现逻辑、任何跨模块调用、任何分配动作（纯头文件叶，零 .cpp 逻辑单元）；
- **详设章节映射**：§2 全部（2.1~2.7）、§2.6 错误码段子表、§3.1 SlotGeneration 语义声明（结构实现归 ST3，本叶仅声明语义）。
- **依赖**：Core（Handle/Result/ErrorCode 通用段/MemTag 语义——契约级复用，MEM-R04/API-R02 公共头口径）；无层内出边（被全部叶子消费）。
- **禁止调用清单**：Asset/Profiler 及一切其他模块符号；类型化 `AssetHandle<T>`（ST-4=A 回执形态=类型擦除票据，类型化句柄零进入本模块数据模型——§3.1 禁止持有清单）；任何函数体实现（含 inline 复杂逻辑）；直接 new/delete（MEM-R01）。
- **预估业务 C++ 行数**：~180（类型声明 ~110 + 错误码表 ~30 + 线程标注与档位注记 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ST2 服务外壳（service_shell）——StreamingSys 服务接口注入落位

- **单一职责**：承载 **StreamingSys 抽象服务接口**（App/装配层启动时注入的接口指针形态，G-ARB-20261128-1 推荐方案 B 承载；ST-1=A 落定主通道），实现接口 → 模块内部各面的纯转发；持有 Init/Shutdown 生命周期编排调用。
- **职责边界**：
  - 做：StreamingSys 抽象接口声明与实现（注入承接点——App 装配期注入、装配态后冻结）、Init（调用 ST3 预分配 + 配置校验分流：容量/在飞/派发预算非零，失败不进入服务态）、Shutdown（触发 ST8 关停段，THR-R09）、Submit（入参校验分流 → ST3 登记）、GetBatchState/GetItemFailure/QueryStreamStats 查询转发、UpdatePriority/Cancel 命令**登记**转发至 ST8 结算队列（生效时点 = Update 结算点统一生效，本叶不直接改状态）、Update 单调用点转发至 ST8；
  - 不做：任何调度决策、任何状态改写（全部转发）、配置语义解释、帧循环编排（Update 调用时点归 App 主循环装配点）、静态直调边承接（ST-1=A：无边，静态依赖装配不承接）；
- **详设章节映射**：§2.1 Init/Shutdown、§2.2 Submit 与查询面、§2.3 Update 调用转发、§2.4 命令登记转发、§2.5 SetResidencyPolicy 转发（校验归 ST6）、§4.1 初始化时序、§4.4 关停触发。
- **依赖**：ST1（契约面）；ST3（Init 预分配 / Submit 登记 / 查询转发）；ST8（命令登记 / Update / Shutdown 触发）——层内单向边集见 §2 图。
- **禁止调用清单**：Asset/Profiler 直接符号（派发/轮询/打点分别归 ST4/ST5/ST7，本叶零跨模块直达）；任何请求状态直接改写（绕过 ST8 结算队列即违 §4.2① 单写面口径）；线程创建/Job 提交符号（THR-R06，ST-3=A）；事件发布面（RegisterEvent/Publish 调用点 = 0，ST-8=A）；通用段之外的自造错误码（Busy 等复用 Core 通用段，§2.6）。
- **预估业务 C++ 行数**：~200（接口声明与注入承接 ~60 + Init/Shutdown ~60 + Submit/查询转发 ~50 + 命令登记转发 ~30）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ST3 请求台账（request_store）——MemTag=Streaming 预分配落位

- **单一职责**：[Game] 单写者主控数据台账——StreamRequestStore/BatchRecord/ItemRecord 的登记、代际槽解析、池回收与全量内存记账；同批去重合并；容量整批拒绝判定。
- **职责边界**：
  - 做：请求表与 HandleTable 登记（Submit 一次性分配，O(n 登记) 零 IO ≤2µs/条）、**SlotGeneration 原子代际槽**（模块自持结构，单写多读：写侧 [Game] Submit 落代际/终结递增 epoch，读侧 [Any] 无锁比对——非既成 Core 设施）、池空闲链与稳态零堆分配载体（MEM-R05）、进度/状态原子计数族（[Game] 写侧结算点更新 + [Any] 无锁读，THR-R03）、failureRef 透传索引（仅存触发面定位索引，**不缓存 FailureInfo 内容快照**——真值源在 Asset GetFailure）、同批同 Guid 去重合并、queueCapacity 满整批拒绝判定（0x0013_0002，不部分接受）、批次终结回收（epoch 递增、旧句柄失效）、Queued 纯出队（Cancel Queued 态，O(1) 零派发撤销）、终态幂等回执判定（0x0013_0003）、**MemTag=Streaming 全量记账落位**（请求表/池空闲链/结算记账分配归属 Tag=Streaming，ST-2=C 落定值，Core §2.3 v1.2 枚举）、**类型擦除票据（ErasedLoadHandle 族）存放槽**（ItemRecord 内——ST-4 派发回执写侧、ST5/ST6 消费侧；类型化 AssetHandle<T> 零进入）；
  - 不做：任何 Asset 契约面调用（台账零跨模块出边）、优先级排序与派发决策、轮询、状态机复制（LoadState 枚举值零再声明——§8 真值源单一性）、策略存储；
- **详设章节映射**：§3.1 全部（数据模型/所有权/生命周期/禁止持有/记账）、§2.2 Submit 语义与去重、§2.4 Queued 态取消语义、§5 表行 2/3/9（容量/代际/分配）。
- **依赖**：ST1（契约类型）；Core（Handle 语义复用 MEM-R04、GeneralHeap/FrameArena 分配面、原子原语）；无 Asset/Profiler 出边。
- **禁止调用清单**：Asset 全部符号（含 GetLoadState/GetFailure——台账只存索引与票据，不发起查询）；Profiler 符号；FailureInfo 内容复制（透传引用非复制）；Asset 内部 Record/cpuBlob 指针（API-R02）；类型化 AssetHandle<T>；直接 new/delete（MEM-R01——分配一律经 Core 堆面 + Tag=Streaming）；线程/Job 符号（THR-R06）；事件发布面（ST-8=A）。
- **预估业务 C++ 行数**：~380（HandleTable+SlotGeneration ~90、BatchRecord/ItemRecord 与池空闲链 ~110、登记/去重/拒绝 ~80、出队/终结/回收/幂等 ~60、原子计数族与 MemTag 记账 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ST4 预算派发面（dispatch_plane）——派发面（经 Asset 类型擦除入口）落位

- **单一职责**：候选拓扑切片与每帧预算派发决策——按 band 序 → weight → aging 补偿取项，经 **Asset 类型擦除异步加载入口**（统一调用 LoadErased，分块由 Asset 决定）执行派发，意图映射（Load/Warmup）与派发时 Pinned 映射。
- **职责边界**：
  - 做：优先级候集实现（band 桶序 + 带内 weight + aging 窗口提权——internal 档位，惰性重排/增量堆允许，派发序语义不变）、dispatchPerTick 预算切片（超额项顺延下帧、进度不回退——预算参数由 ST8 传入：StreamConfig 值或 ResidencyPolicy 覆盖值，ST-8 预算调度落位的一部分）、**派发接缝**：Load/Warmup 意图经 Asset 类型擦除泛化提交承载（统一调用 LoadErased，分块由 Asset 决定），派发调用点 [Game] 对齐 Asset Load [Game] 契约、completeAsPinned → LoadFlags Pinned 映射（映射发生在派发调用点 [Game]，§2.5）、回执票据写入 ST3 ItemRecord（ErasedLoadHandle 族，零类型信息回流）、maxInFlight 在飞上限判定（超限暂停派发）、饥饿计数上报（starvationCount → ST7）；
  - 不做：命令结算（ST8①）、轮询结算（ST5）、驻留策略存储与校验（ST6）、Unload 意图提交（ST6）、任何 Asset 契约面自行增补（ST-4=A 为 Asset 侧裁决并回填，本模块零自建入口）、加载执行/IO（零自有 IO 面）；
- **详设章节映射**：§4.2③ 预算派发段、§2.5 派发时 Pinned 映射、§3.1 派发回执形态（ST-ARB-4 方案 A）、§5 表行 5/6（预算超额/饥饿）、§6 热点函数（候选拓扑切片）、§8 派发序断言组。
- **依赖**：ST1（契约类型）；ST3（候集只读切片 + 回执票据写入）；Asset（类型擦除异步加载入口族——DAG 合法边内）；Core（原子/容器原语）。
- **禁止调用清单**：Asset 类型化加载面（`AssetHandle<T>`/LoadSync——ASSET-R02 机读核对：LoadSync 调用点 = 0；只走 v1.3 §2.2 已回填的类型擦除增补面）；Asset loaders/importers 实现头（API-R02）；文件读写原语/FileSystem（零自有 IO）；Renderer/Animation/Scene 任何符号（§5.1 规则 4 加重项——优先级输入零场景/渲染/动画派生字段感知）；事件发布面（ST-8=A）；线程/Job 符号（THR-R06，ST-3=A）；直接 new/delete（MEM-R01）；LOD 决策/分区策略（ST-ARB-7 扩权出口，防自行实现）。
- **预估业务 C++ 行数**：~320（候集与 aging ~130、预算切片与顺延 ~70、类型擦除派发接缝与意图/Pinned 映射 ~80、在飞上限与饥饿上报 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ST5 在飞跟踪结算（inflight_tracker）——轮询回执接缝落位

- **单一职责**：Dispatched 项的就绪跟踪与回执结算——经 **轮询拉取主通道**（ST-8=A）感知完成，状态翻转、进度结算、失败原因链透传登记。
- **职责边界**：
  - 做：对 Dispatched 项轮询 Asset GetLoadState（O(在飞数)，与帧节拍对齐、零事件风暴；先例差异注记沿用详设 P2-1/R2 口径）、Completed → 项状态翻转 + 批次进度结算（Pinned 意图已于派发时映射，此处仅状态翻转）、Failed → 原因链**透传登记**（GetItemFailure 引用 Asset GetFailure，错误码归 0x0005 段不转译、不复制）、**轮询回执接缝**：回执经类型擦除票据/Guid 定位到 ST3 ItemRecord，进度原子发布（帧末 [Any] 可见，THR-R03）、取消竞态下的结算撕裂防护（与 ST8 命令结算点协同）；
  - 不做：派发（ST4）、Unload 意图提交（ST6，取消传播的 Dispatched 分支）、事件化完成通知（ST-8=A：零事件发布面为终态口径）、Asset 失败重试/降级（§5 表：不重试不降级——不复制 Asset §5 失败路径）、Asset 状态机复制（LoadState 真值源唯一性）；
- **详设章节映射**：§4.2② 在飞跟踪段、§4.3 完成感知（ST-8=A 落定注记）、§2.2 GetItemFailure 透传语义、§5 表行 4（Asset 加载失败全谱透传）、§6 热点（在飞轮询状态翻转）、§8 异常/并发用例组。
- **依赖**：ST1（契约类型）；ST3（状态翻转/进度原子写/票据读取）；Asset（GetLoadState 轮询 + GetFailure 透传——DAG 合法边内）。
- **禁止调用清单**：事件发布面（RegisterEvent/Publish 调用点 = 0——Event ABI 零触碰，ST-8=A 终态）；Asset LoadState 枚举再声明/状态翻译表（零状态机复制）；FailureInfo 内容复制/错误码转译；文件读写原语（零自有 IO）；Renderer/Animation/Scene 符号（§5.1 规则 4）；线程/Job 符号（THR-R06）；阻塞等待调用（THR-R08——轮询零阻塞）；直接 new/delete（MEM-R01）。
- **预估业务 C++ 行数**：~260（轮询循环与状态翻转 ~90、进度结算与原子发布 ~70、失败透传登记 ~60、取消竞态协同 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ST6 驻留策略面（residency_policy）

- **单一职责**：ResidencyPolicy 的存储、校验与意图映射执行——dispatchPerTick 覆盖、completeAsPinned/releaseOnCancel 语义承载；驻留影响的**唯一通道 = Asset 既有契约面意图提交**。
- **职责边界**：
  - 做：策略存储与热更（SetResidencyPolicy 参数校验：dispatchPerTick=0 → 0x0013_0005 拒绝生效、保留上一策略——不影响在途批次）、策略值供数（覆盖值供 ST8→ST4 预算切片使用）、releaseOnCancel=true 时 Dispatched 态取消的 **Unload 意图提交**（经 Asset UnloadErased 同族入口以类型擦除票据提交——ST-4=A 回执形态；仅临时态，**Pinned 资源不动**——ASSET-R03）、关停段 Dispatched 停止跟踪 + Unload 意图提交（THR-R09 段供数）；
  - 不做：**驱逐执行**（唯一权归 Asset LRU——ASSET-R03/MEM-R07）、自持 LRU/显存驻留账本（零复制 Asset 状态机与 LRU 序）、Pinned 拒绝/冲突处置（Asset §5 既有面）、运行时解常驻（Unpin 恒 NotSupported 为 Asset 禁令，零绕行面）、派发时 Pinned 映射执行（在派发调用点 [Game] = ST4 承载，本叶仅供策略值）；
- **详设章节映射**：§2.5 全部（含划界声明）、§2.4 Cancel Dispatched 分支的 Unload 意图语义、§4.2④ 驻留策略评估段、§4.3 取消传播、§4.4 关停段、§5 表行 7（策略非法）。
- **依赖**：ST1（契约类型）；Asset（UnloadErased 同族入口意图提交——DAG 合法边内）；ST3（票据读取——经参数传入，层内单向消费）。
- **禁止调用清单**：Asset LRU/账本/驱逐面符号（MEM-R07）；Asset Pinned 冲突处置面；Unpin/解常驻任何绕行原语；自建 LRU/驻留账本数据结构；文件读写原语；Renderer/Animation/Scene 符号（§5.1 规则 4）；事件发布面（ST-8=A）；线程/Job 符号（THR-R06）；直接 new/delete（MEM-R01）。
- **预估业务 C++ 行数**：~180（策略存储/校验/热更 ~60、releaseOnCancel Unload 意图路径 ~60、关停段供数与 Pinned 保护判定 ~40、供数接口 ~20）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ST7 统计观测（observability_stats）

- **单一职责**：StreamStats 聚合与原子发布、Profiler 打点（经 Streaming→Profiler **显式允许观测边**）、PERF 面板数据源供数。
- **职责边界**：
  - 做：queueDepth/inFlight/dispatchedTotal/completedTotal/failedTotal/cancelledTotal/starvationCount/lastTickMs 聚合与原子发布（[Any] 无锁读，THR-R03；O(1) 查询）、Update Zone 打点（派发/结算分段——**PROF_GUARDED 裁剪守卫覆盖全部调用点**，PF-ARB-lessons 教训①；打点开销 ≤100ns/Zone）、队列水位计数、与 Asset QueryAssetStats 对账供数（queueDepth/inFlight 联动口径）；
  - 不做：业务状态改写（只读聚合各叶计数）、日志面扩展（Log 归 Core 公共面）、任何非观测边跨模块调用；
- **详设章节映射**：§2.6 观测与打点面、§4.2⑤ 统计与打点更新、§6 打点开销行与对账口径、§8 性能用例（Update Zone 与 lastTickMs 对账）与合规用例（Profiler 调用点守卫 + 总数审计）。
- **依赖**：ST1（StreamStats/StreamTickResult 类型）；Profiler（观测边——DAG 显式允许边，三处权威源在位）；各叶计数读取（经 ST3 原子计数族只读聚合，层内单向）。
- **禁止调用清单**：除 Profiler 外一切模块符号（观测叶零业务跨模块面）；无守卫宏的 Profiler 裸调用点（教训①——PROF_GUARDED 全覆盖）；业务状态写入；直接 new/delete（MEM-R01）；线程/Job 符号（THR-R06）；事件发布面（ST-8=A）。
- **预估业务 C++ 行数**：~160（统计聚合与原子发布 ~70、Zone 打点与守卫 ~50、对账供数 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ST8 tick 编排器（tick_orchestrator）——预算调度 [Game] tick 落位

- **单一职责**：[Game] tick **每帧唯一调度入口的编排**——命令结算→在飞轮询→预算派发→驻留评估→统计发布五段时序编排 + 关停段（THR-R09 streaming 段）编排；命令结算队列所有权。
- **职责边界**：
  - 做：**命令结算队列**（UpdatePriority/Cancel 调用即登记、Update ① 结算点统一生效——帧内多次变更以登记序最后一次为准，R2/建-3 落名口径；零跨线程队列，[Game] 单写者）、Update 五段编排（① 命令结算 → ② 调 ST5 轮询 → ③ 调 ST4 预算派发——**预算调度落位**：dispatchPerTick 预算值在此决定（StreamConfig 值或 ST6 策略覆盖值）并传入 ST4 切片，Update 总预算 ≤0.1ms @满容量 4160 条目、零阻塞等待 THR-R08 → ④ 调 ST6 驻留评估 → ⑤ 调 ST7 统计发布）、帧末进度原子发布触发（THR-R03）、**关停段编排**（停产帧拒绝新提交（Busy）→ Queued 全部置 Cancelled（纯内存，经 ST3）→ Dispatched 停止跟踪 + Unload 意图（经 ST6）→ 在飞轮询结算（有界超时）→ 统计落账（诊断产物）——析构序先于 Asset，关停段零 Asset 调用越序）、Update 单写者违规断言挂点；
  - 不做：具体段逻辑（切片/轮询/意图提交分别在 ST4/ST5/ST6，本叶仅编排与预算决定）、接口转发（ST2）、台账结构操作直写（经 ST3 面）、线程创建/Job 提交（**零专属线程、零 Job——ST-3=A 落定终态，全部调度在 [Game] tick 内**）；
- **详设章节映射**：§4.2 全段（五段时序 + 头注线程归属总说明）、§2.4 生效时点落名、§4.4 关停全段（THR-R09）、§6 Update 预算行、§8 边界/并发用例组（生效时点可判定、单写者断言、关停期 Busy）。
- **依赖**：ST1（契约类型）；ST3（命令结算落地：优先级改写/出队/终结回收）；ST4/ST5/ST6/ST7（四段编排调用）——层内边集见 §2 图，全部单向。
- **禁止调用清单**：Asset/Profiler 直接符号（编排叶零跨模块直达——派发/轮询/意图/打点分别经 ST4/ST5/ST6/ST7 承载）；std::thread/JobSystem Submit 任何符号（THR-R06，ST-3=A 落定终态；候选 B 专属调度线程否决留档）；阻塞等待（THR-R08——派发后零等待）；事件发布面（ST-8=A）；Renderer/Animation/Scene 符号（§5.1 规则 4）；直接 new/delete（MEM-R01）。
- **预估业务 C++ 行数**：~260（命令结算队列 ~80、五段编排与预算决定/断言挂点 ~90、关停段编排 ~70、幂等与生效时点协同 ~20）。
- **豁免标注**：无。**潜在超限裁剪方向预留**（非本层决策）：若精细设计超 500 行，优先将关停段编排下放为 ST8 内独立编译单元或将统计发布触发并入 ST7 供数接口，届时再评估。
- **标记**：【叶子，停止拆分进入精细设计】

## 4. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 叶子预估行数 ≤500 | ✅ 180 / 200 / 380 / 320 / 260 / 180 / 160 / 260（合计 ≈1940） |
| 是否需要 split_L2 | ❌ 不需要（最大叶 380 行） |
| 循环依赖 | ✅ 无：层内边集 = {ST2→ST1, ST2→ST3, ST2→ST8, ST8→ST3, ST8→ST4, ST8→ST5, ST8→ST6, ST8→ST7, ST4→ST1, ST4→ST3, ST5→ST1, ST5→ST3, ST6→ST1, ST6→ST3, ST7→ST1, ST7→ST3, ST3→ST1}（记法：A→B = A 依赖 B），全部单向；共享类型唯一落位 ST1 契约面（模块级独立契约头），无文件级 include 环；ST3/ST6/ST7 为纯被消费侧 |
| 模块级边集一致性 | ✅ 各叶模块级依赖全部落在父模块 DAG 允许集 {Core, Asset, Profiler} 内（global_deps.md v1.4 第 25 行 + 01 §3.1 + engine_rules.yaml dag_edges 三处一致）；叶子依赖不超出父模块允许依赖集合（global_deps 禁止依赖清单第 3 条）；零新增边、零删边；**零 Scene/Math/RAHI/ECS/Renderer 等无边模块符号**（无边即禁全集） |
| 工单输入差异 | ⚠️ 工单描述 global_deps v1.4 记作 `streaming: [core, asset, scene]`，权威文件实为 `[core, asset, profiler]`——本拆分按权威源执行（详见文头差异注记），**未引入 scene 依赖**，交 guardian 核对 |
| 五项决议落位核查 | ✅ ST-1=A→ST2 服务外壳为注入承接叶；ST-2=C→MemTag=Streaming 记账集中落位 ST3（+ST1 声明引注）；ST-3=A→[Game] tick 编排收拢 ST8，全模块零线程/零 Job 逐叶入禁止清单；ST-8=A→轮询主通道落位 ST5，零事件发布面逐叶入禁止清单；ST-4=A→派发面落位 ST4（经 Asset v1.3 §2.2 类型擦除增补面）、票据存放落位 ST3、Unload 意图载体落位 ST6 |
| 强耦合豁免 | ✅ 无【拆分豁免，待仲裁】标记——无压不到 500 行的强耦合块；唯一接近项（ST3 380 行）为单写者台账数据强内聚体，仍低于红线 |
| 详设文档改动 | 未修改 |
| API/时序/代码 | 未设计（仅职责边界、依赖接缝与禁止清单；接缝仅引用详设在档契约名，未新增任何签名） |
| 零虚构设施核查 | ✅ SlotGeneration = 模块自持（ST3 落位，非"经 Core 代际管理器"）；类型擦除派发 = 仅经 Asset v1.3 已回填增补面（ST4 接缝）；IO 面 = 零自有零引用；PF-ARB-lessons 教训③合规 |

**待办**：本文档 v1.0 提交 engine-architecture-guardian 校验（依赖方向、循环依赖、粒度合理性 + 文头差异注记核对）；通过后 8 叶进入 module-designer 精细设计，须各自落实：ST1 的 ABI 档位逐组标注、ST3 的 MemTag=Streaming 全量记账与 SlotGeneration 单写多读形态、ST4 的类型擦除派发接缝与派发序语义不变承诺、ST5 的轮询零阻塞与透传不转译、ST6 的 Pinned 不动禁令、ST8 的结算点统一生效时点与关停逆序。
