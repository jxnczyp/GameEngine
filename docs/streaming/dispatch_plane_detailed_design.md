# Streaming 叶子详设：ST-4 预算派发面（dispatch_plane）——派发面（经 Asset 类型擦除入口）落位

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md）**
> **仲裁工单 B 已裁决（2026-11-29）**——ST-D-R2 = 方案 A：Asset 自决分块，Streaming 统一调用 LoadErased（零分块形态感知），归档 MODULE3-LEAF-REVIEW.md §9；冻结挂起解除，ST-4 分块路径"不视为可编码"时点约束解除，裁决回填完成。
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[streaming_module_detailed_design.md](../streaming_module_detailed_design.md) v1.2 §4.2③ / §2.5 / §3.1（派发回执形态）/ §5 表行 5/6 / §6 / §8 · 拆分唯一权威：[split_L1.md](split_L1.md) §3 ST4 行
> 决议归档：[MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)（工单包⑲：**ST-4=A** Asset 类型擦除异步加载入口——Asset 详设 v1.3 §2.2 增补面已回填落账，派发面可编码时点已解除）
> 仲裁归档：[MODULE3-LEAF-REVIEW.md](../arbitration_records/MODULE3-LEAF-REVIEW.md) §9（工单 B **ST-D-R2=A** 人工裁决 2026-11-29——分块请求统一经 LoadErased 提交终态落定，ST-4 分块路径"不视为可编码"时点约束解除）
> 依赖权威：[global_deps.md](../global_deps.md) v1.4 第 25 行 `streaming: [core, asset, profiler]` · 01 §3.1 · rules/engine_rules.yaml dag_edges——三处一致；缺边/冲突→登记 §9 工单，不自行回填
> 宪法锚点：ASSET-R01/R02 · API-R02/R03 · MEM-R01/R05 · THR-R01/R06/R08 · DEP-R01/R02 · 01 §5.1 规则 4（行为边界加重项）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈320 行（候集与 aging ~130、预算切片与顺延 ~70、类型擦除派发接缝与意图/Pinned 映射 ~80、在飞上限与饥饿上报 ~40；**≤500 达标，零豁免**——超限登记 §9 工单，不自行切割）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责

候选拓扑切片与每帧预算派发决策——按 band 序 → weight → aging 补偿取项，经 **Asset 类型擦除异步加载入口**（ST-4=A：泛化提交 + ErasedLoadHandle 族票据返回；分块请求统一经 LoadErased 提交——Asset 内部依据分块元数据自决路由块表，本叶零分块形态感知【ST-D-R2=A 终态，归档 MODULE3-LEAF-REVIEW.md §9】）执行派发；意图映射（Load/Warmup）与派发时 Pinned 映射。派发序语义不变承诺（internal 实现可换，契约派发序 = band 桶序 → 带内 weight → aging 序）。

### 1.2 做什么 / 不做什么

- **做**：
  - 优先级候集实现（band 桶序 + 带内 weight + aging 窗口提权——internal 档位：惰性重排/增量堆允许，派发序语义不变）；
  - dispatchPerTick 预算切片（超额项顺延下帧、进度不回退；预算参数由 ST-8 传入：StreamConfig 值或 ST-6 策略覆盖值——ST-8 预算调度落位的切片执行端）；
  - **派发接缝**：Load/Warmup 意图经 Asset 类型擦除泛化提交承载（统一调用 LoadErased，分块请求经同一入口提交——Asset 内部自决路由块表，Streaming 零分块形态感知，与 §1.2 行为边界一致；ST-D-R2=A 终态）；派发调用点 [Game] 对齐 Asset Load [Game] 契约；
  - completeAsPinned → Asset LoadFlags Pinned 映射（**映射发生在派发调用点 [Game]**，顶层 §2.5 口径）；
  - 回执票据写入 ST-3 ItemRecord（ErasedLoadHandle 族，零类型信息回流）；
  - maxInFlight 在飞上限判定（超限暂停派发，结算后恢复）；
  - 饥饿计数上报（starvationCount 落 ST-3 原子计数族 → ST-7 只读聚合，通道形态见 §9 ST-D-R3）。
- **不做**：命令结算（ST-8①）；轮询结算（ST-5）；驻留策略存储与校验（ST-6）；Unload 意图提交（ST-6）；任何 Asset 契约面自行增补（ST-4=A 为 Asset 侧裁决并回填，本模块零自建入口）；加载执行/IO（零自有 IO 面）；LOD 决策/场景分区策略（ST-ARB-7 扩权出口，防自行实现）。

### 1.3 允许依赖

- 模块内：ST-1（契约类型）；ST-3（候集只读切片 + 回执票据写入）；
- 模块级：**Asset**（类型擦除异步加载入口族——DAG 合法边内，仅经 Asset v1.3 §2.2 已回填增补面）；**Core**（原子/容器原语）——依赖面以三处权威源为准（文头）；零 Scene/Math/RAHI/Renderer 等无边模块符号。

### 1.4 禁止依赖 / 禁止调用清单

- Asset 类型化加载面（`AssetHandle<T>` / LoadSync——ASSET-R02 机读核对：**LoadSync 调用点 = 0**；只走 v1.3 §2.2 已回填的类型擦除增补面）；
- Asset loaders/importers 实现头（API-R02 公共头禁 include 实现头）；文件读写原语/FileSystem（零自有 IO）；
- Renderer/Animation/Scene 任何符号（01 §5.1 规则 4 **加重项**——优先级输入零场景/渲染/动画派生字段感知，StreamPriority 纯数值 POD）；
- 事件发布面（RegisterEvent/Publish 调用点 = 0，ST-8=A）；线程/Job 符号（THR-R06，ST-3=A）；直接 new/delete（MEM-R01）；LOD 决策/分区策略原语（ST-ARB-7 扩权出口）；阻塞等待调用（THR-R08——派发后零等待）。

---

## 2. 对外公开 API 契约

> 本叶为**模块内消费面**（被 ST-8 tick ③ 段编排调用），零跨模块对外签名（对外签名唯一定义点 = ST-1 契约面）。Asset 接缝签名以 Asset 详设 v1.3 §2.2 已回填契约为唯一依据（泛化提交 + ErasedLoadHandle 族），本叶零虚构、零自造 Asset 签名。

```
// ── 候集（internal 档位；[Game] 单写者）──
fn RefreshCandidateView(BatchRef)                    // [Game]；批登记/优先级改写/取消后候集视图
                                                     //  更新（惰性重排允许，派发序语义不变）
fn ApplyAging(agingWindowFrames, currentFrame)       // [Game]；aging 窗口提权（internal 实现；
                                                     //  过期项提权进带内前列——submitFrame 键）

// ── 预算派发（ST-8 tick ③ 段调用，[Game]）──
fn DispatchSlice(budget: u32, inFlightCount: u32, inFlightLimit: u32) -> u32
    // [Game]；按 band 桶序 → 带内 weight → aging 序取至 budget 项派发；返回实际派发数
    //  （超额项顺延下帧，进度不回退）；inFlightCount ≥ inFlightLimit（maxInFlight）→
    //  返回 0（派发暂停，不消耗候集）；零阻塞等待（THR-R08——派发提交后立即返回）
fn MapIntentAndPinned(item: ItemRef, policy: ResidencyPolicy) -> 派发提交参数
    // [Game]；意图映射（Load→Asset Load 语义 / Warmup→Asset Warmup 语义）+
    //  completeAsPinned → LoadFlags Pinned（映射在派发调用点 [Game]，顶层 §2.5）

// ── Asset 类型擦除派发接缝（ST-4=A 落定；签名形态引用 Asset v1.3 §2.2 已回填契约）──
fn SubmitErasedLoad(派发提交参数) -> ErasedLoadHandle?      // [Game]；经 Asset 类型擦除泛化提交
                                                     //  入口派发（Load/Warmup 意图承载）；成功 →
                                                     //  票据写 ST-3 ItemRecord（WriteTicket）+
                                                     //  itemState 翻转 Dispatched；零类型信息回流

// ── 饥饿上报（[Game]）──
fn ReportStarvation(顺延计数增量)                     // [Game]；starvationCount 落 ST-3 原子计数族
                                                     //  （ST-7 只读聚合——通道形态见 §9 ST-D-R3）
```

- **线程约束（逐 API，THR-R01）**：全部签名 = [Game]（候集/派发/接缝/上报全在 [Game] tick 内，零 Job 提交——ST-3=A 落定终态）；派发调用点对齐 Asset Load [Game] 契约；无 [IO]/[Worker]/[Any] 面。
- **ABI 稳定标记**：候集实现/aging 策略实现 = **internal**（顶层 §2.7 总表）；派发接缝对 Asset 的依赖面 = Asset v1.3 §2.2 增补面（v1-evolving 只增通道，Asset 侧既有 v1-frozen 签名零触碰）；本叶模块内签名 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **候集视图**：ST-3 候集的**只读切片**（ItemRef 弱引用集合 + band 桶索引），零所有权（真值数据唯一归 ST-3）；视图随批登记/优先级改写/取消刷新（惰性重排允许——脏标记 + 取项时调整）；
- **派发计划零跨帧缓存**：budget 切片为帧内临时量（零跨帧缓存的派发计划内部指针——顶层 §3.1 禁止持有同源）；aging 键 = ST-3 ItemRecord.submitFrame（零复制）；
- **票据所有权语义**：派发回执票据（ErasedLoadHandle 族）写入 ST-3 ItemRecord 存放槽即移交记账面（ST-5 轮询定位/ST-6 Unload 意图消费），本叶零留存副本；
- **指针/引用约束**：零 Asset 内部 Record/cpuBlob 指针（API-R02）；零渲染/动画/场景状态对象引用（01 §5.1 规则 4——数据模型层面即不存在此类字段）；零类型化 `AssetHandle<T>`；
- **内存**：候集视图载体分配归 Tag=Streaming（ST-2=C 全量记账口径，经 Core 堆面）；派发路径（DispatchSlice/接缝提交）稳态零堆分配（MEM-R05——切片复用帧内载体）。

---

## 4. 关键时序流程（初始化 / 更新 / 异步 / 销毁）

- **初始化**：无独立初始化时序（候集视图随 ST-3 Reserve 就绪、随批登记增量刷新）；
- **每帧派发时序**（[Game]，ST-8 tick ③ 段）：ApplyAging（窗口提权）→ DispatchSlice（在飞上限判定 → band 桶序/weight/aging 取 budget 项）→ 逐项 MapIntentAndPinned（意图 + Pinned 映射）→ SubmitErasedLoad（Asset 类型擦除入口，[Game] 对齐 Asset Load 契约）→ 票据写 ST-3 + itemState 翻转 Dispatched → 顺延余量 ReportStarvation → 返回 dispatchedThisTick（ST-8 统计入账）；全程零阻塞等待（THR-R08）；
- **异步**：派发后加载执行完全在 Asset 管线内（[IO] 读解码 → [Game 提交点] 装配 → Ready——streaming 全程不在链上）；分块资产由 Asset 内部自决路由块表，本叶零分块形态感知（ST-D-R2=A 终态）；完成感知 = ST-5 轮询主通道（ST-8=A 落定终态）；
- **销毁**：无独立销毁时序（候集视图随 ST-3 ReleaseAll 一并回收；关停段派发停止 = ST-8 停产态后 DispatchSlice 不再被调用）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Asset 泛化提交返回失败（Asset 侧校验拒绝） | 该项跳过派发、保留 Queued 态顺延下帧重试派发（非加载失败——加载失败归 ST-5 透传链） | 逐项隔离，不拖垮整批；连续顺延 → ReportStarvation 计数 + 面板告警 |
| 派发预算超额（候集切片 > budget） | 超额项顺延下帧（进度不回退，对齐 Asset 装配消息顺延口径） | starvationCount 统计；策略参数调整归上层 |
| maxInFlight 上限 | DispatchSlice 返回 0（派发暂停），结算后自动恢复 | 有界在飞；上限配置告警 |
| 饥饿（低 band 长期未派发） | aging 窗口提权（internal 实现） | starvationCount 统计；aging 参数调整归上层（agingWindowFrames） |
| 加载执行失败（NotFound/CorruptData/DecodeFailed 等） | **非本叶路径**——ST-5 轮询感知 → 透传登记；本叶零重试零降级（不复制 Asset §5 失败路径） | 失败处置归上层 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 候选拓扑切片（DispatchSlice） | O(切片大小 + band 桶数)；预算内零分配 | 惰性重排摊还——Update ≤0.1ms 组成部分 |
| aging 提权 | O(窗口扫描/摊还)，internal | agingWindowFrames 默认 600 |
| 类型擦除接缝提交 | O(1)/项 + Asset 侧入队开销（不在本叶预算内） | 派发调用点 [Game] |
| 派发路径堆分配 | 稳态 0（切片复用帧内载体） | MEM-R05 |
| 主线程装配等待增量 | 0（派发后零等待、零阻塞调用） | ASSET-R06/PERF-R04 不因调度层劣化 |

- **热点**：候选拓扑切片（band 桶序 + aging 比较——模块级登记热点）；**性能风险点**：① 高频 UpdatePriority 风暴下的候集重排（惰性重排/增量堆 internal 兜底，契约只承诺派发序语义不变）；② 在飞轮询随 maxInFlight 线性增长（在飞上限归本叶判定，默认 64，上限配置告警）；
- **压测指标**：满容量 4160 条目（默认配置 queueCapacity 4096 + maxInFlight 64）下 Update ≤0.1ms/帧（1 万队列条目场景须 capacity≥16384 显式调容另行压测，本基准不默认覆盖）；优先级风暴（每帧 1000 次 UpdatePriority）TSAN 干净且**派发序语义不变**（band 序 → weight → aging 序断言）；预算超额顺延路径进度不回退。

---

## 7. 序列化/持久化规则

- 无自有持久化（候集视图/aging 状态为纯内存帧内/调度期状态）：零 schemaId、零迁移器、零版本头；零 .guid 元文件操作；aging 参数（agingWindowFrames）为运行时配置非落盘契约。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | band 序先于 weight 的派发序断言；同 band 同 weight 按 submitFrame aging 序；Load/Warmup 意图分别映射 Asset 泛化提交对应语义（经 Asset 契约面意图登记对账）；completeAsPinned 映射后 Asset LoadFlags Pinned 到位（经 Asset GetLoadState/ResidencyStats 对账）；派发回执票据写入 ST-3（WriteTicket 一致性） |
| 边界 | dispatchPerTick=1 每帧恰派发一项；maxInFlight 上限处派发暂停、结算后恢复；budget > 候集余量（部分派发 + 余量顺延）；aging 窗口边界提权（窗口内不提权/窗口外提权）；deadlineFrame=0 无 deadline 语义；候集空集 DispatchSlice 返回 0 |
| 异常 | Asset 泛化提交拒绝注入 → 项保留 Queued 顺延、整批不拖垮；连续顺延 starvationCount 递增；预算超额顺延路径进度不回退；加载失败路径不进本叶（ST-5 透传链隔离断言） |
| 并发 | DispatchSlice 与 UpdatePriority 候集刷新竞态（同帧内登记序最后一次生效，派发序语义不变——TSAN 干净）；候集只读切片与 ST-3 FinishBatch 回收竞态（代际失效项零派发） |
| 性能 | 满容量 4160 条目下 Update ≤0.1ms（§6 基准配置口径）；派发路径稳态零分配断言（分配探针）；优先级风暴派发序语义不变（回归基准项） |
| 合规 | **零渲染/动画状态符号扫描**（01 §5.1 规则 4 加重项）：RenderView/Camera/Frustum/AnimationClip/Skeleton/姿态/播放状态类符号引用 = 0，优先级输入面零场景/渲染/动画派生字段（结构证明）；**LoadSync 调用点 = 0**（ASSET-R02 机读核对）；类型化 `AssetHandle<T>` = 0（票据面唯一性）；零自有 IO 符号（文件读写原语/FileSystem 引用 = 0、Asset loaders/importers 实现头 include = 0——API-R02）；LOD/分区策略原语 = 0（ST-ARB-7 防自行实现扫描）；零虚构 Asset 设施（接缝仅引用 v1.3 §2.2 已回填契约名——PF-ARB-lessons 教训③）；零线程/Job 符号（THR-R06）；零事件发布面（ST-8=A）；直接 new/delete = 0（MEM-R01） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| ST-D-R1 | 候集实现形态：惰性重排（脏标记 + 取项时调整，当前口径允许）vs 每次变更全量重排 vs 增量堆 | A=惰性重排（风暴场景摊还最优、实现简单）；B=全量重排（派发序强确定，但风暴下 O(n log n)/帧）；C=增量堆（严格序，实现复杂度最高） | 顶层 §6 风险点①、优先级风暴压测 | 倾向 A（派发序语义不变承诺由测试断言锁定，实现可演进；C 留作风暴压测不达标时演进项） |
| ST-D-R2 | 分块触发判定 | A：由 Asset 检查清单并选择读取路径（候选 B=提示位 v1-evolving/折中③留档不删，工单原文见 MODULE3-LEAF-REVIEW.md §3-②） | Asset §2.2 / ST-4 派发 | **已裁定=A（人工 2026-11-29）**：Asset 自决分块，Streaming 统一调用 LoadErased，零分块形态感知；归档 MODULE3-LEAF-REVIEW.md §9 |
| ST-D-R3 | starvationCount 上报通道：落 ST-3 原子计数族、ST-7 只读聚合（当前拆分口径）vs 新增 ST-4→ST-7 层内边直写 | A=经 ST-3 计数族（真值源单一、不新增层内边——层内边集为 split_L1 §2 唯一权威）；B=直写 ST-7（少一跳，但新增层内边须 guardian 确认 + split_L1 边集修订） | 层内依赖图权威性、ST-7 聚合口径 | 倾向 A（不新增边；B 若提请属拆分权威文档修订，须走 §9 工单交 guardian，不自行回填） |
