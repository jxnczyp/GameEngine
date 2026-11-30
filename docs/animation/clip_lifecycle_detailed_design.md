# Animation 叶子详设：AN-2 资源消费与句柄结算（clip_lifecycle）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[animation_module_detailed_design.md](../animation_module_detailed_design.md) v1.2 §2.3 全部 / §4.3 异步路径 / §3.2 资源所有权 / §3.4 禁持条款第二条 / §5 表 clip 四行 · [Asset](../asset_module_detailed_design.md) §2.5（SubmitRefDeltas）/ §3.1（Record/禁持条款）/ §8（Retain/Release 守恒）
> 拆分引用：[split_L1.md](split_L1.md) §3 AN-2 行（Asset **唯一接缝叶**——其余四叶 Asset 符号零引用）
> 宪法锚点：ASSET-R01/R02/R03/R05/R06 / API-R04/R06 / THR-R01/R04 / MEM-R01/R04/R05 · MemTag 引用：宪法 v1.5 / MemTag v1.2（20 值枚举，Tag=Animation 第 12 值）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈250 行（**≤500 达标，零豁免**）
> 决议内化（MODULE-BATCH-ARB11-19）：**AN-ARB-3 = 方案 C**（本叶设计为零分配面，若出现自有分配点一律 Tag=Animation 记账）；**Load\<AnimationClip\> 统一经 Asset 契约面**（登记名 AnimationClip，顶层 R2 修订废弃 PackedClip 拼写）；错误码 0x000B 段指 Core §2.2 权威登记；采样时序对齐 ECS §4.2 权威流水线（本叶同步点结算锚定 S1/S2 同步点口径）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，提交 engine-architecture-guardian 叶子评审；§9 含 AN-LEAF-1 关联落位引用（就绪查询面提供方） |
| guardian 叶子评审 | 评审通过 | 新模块第一批叶子评审（2026-11-29，归档 MODULE1-LEAF-RELEASE.md）：无硬违规，叶内 internal 权衡（AN2-2~AN2-4）放行；AN-LEAF-1 已判定=A（归档 AN-LEAF-1.md）；文档级缺口 = SyncSettle 驱动编排点显式落位 + §9 改标，归批处理 BP-2/BP-3/BP-4 回填（本批回填，未冻结落卷） |

---

## 1. 模块定位与边界

### 1.1 单一职责

模块对 Asset 的**唯一接缝**：clip 加载/释放（EnsureClipLoaded/ReleaseClip）、播放期 Pinned 驱动、同步点 Retain/Release 批量结算（Asset §2.5 SubmitRefDeltas 口径）、句柄代际校验与只读轨道视图供给、帧末 Pinned 对账兜底、三降级路径（ClipNotReady/加载 Failed/句柄失效）的计数与视图兜底。

### 1.2 做什么 / 不做什么

- **做**：
  - EnsureClipLoaded（`Load<AnimationClip>(guid, Pinned)` 异步语义，ASSET-R02 禁同步；主线程零 IO 等待）；
  - ReleaseClip（Unpin + 引用结算）；
  - 同步点批量结算提交（S1/S2 同步点经 Asset SubmitRefDeltas，同帧合并语义由 Asset 侧保证）；
  - 每帧句柄代际校验取只读轨道视图（MEM-R04 结构性保证；禁跨同步点缓存 Record 内部指针/cpuBlob 指针，采样期每帧经句柄代际校验重取）；
  - ClipNotReady / 加载 Failed / 句柄失效三降级路径的 DEBUG 计数与视图兜底（绑定姿态视图）；
  - 实体销毁时 Pinned 漏项帧末对账（Retain/Release 守恒，Asset §8 联测口径）；
  - 热重载代际感知（ASSET-R05：句柄不变只换内容版本，采样侧经代际/版本感知自动取新内容，无契约动作）；
  - 就绪查询面（IsClipReady 类模块内只读面）——供 AN-1 播放原语就绪判定消费（数据通路 = 经 AN-5 装配期注入 AN-1——AN-LEAF-1 已判定=A（2026-11-29，guardian 判定，归档 AN-LEAF-1.md），装配期注入=正式机制，本叶静态边集不变）；
  - AN-ARB-2 未决项登记面：骨骼定义资源默认表述 = 并入 .kanim 子格式扩展字段（不改 Asset 登记表 schemaId 集）。
- **不做**：轨道数据解析/寻轨/插值（AN-3，本叶只交付只读视图值）；播放状态翻转（AN-1）；采样期 Zone 打点（AN-4）；Asset LRU 驱逐决策（驱逐权归 Asset evictor，本叶无驱逐决策权，仅 Unpin）；组件注册/序列化钩子（AN-5）。

### 1.3 允许依赖

- 层内：AN-1（组件读写：SkeletonRef/AnimPlayerState 的 Guid 消费；split_L1 边集 AN-2→AN-1）；
- 模块级：**Asset**（Load/Unpin/SetPinned/SubmitRefDeltas/LoadState/GetFailure——本叶为全模块唯一 Asset 接缝）、Core（Result/Handle 代际语义/EventBus 消费 AssetLoaded 事件）。

### 1.4 禁止依赖 / 禁止调用清单

- **LoadSync 任何调用点**（ASSET-R02 同步加载禁用；LoadSync 白名单零登记——机读扫描项）；
- **Asset Record 内部指针/cpuBlob 指针跨同步点持有**（Asset §3.1 禁持条款；只允许 Guid/AssetHandle 票据，API-R06）；
- **Asset LRU 驱逐接口**（无驱逐决策权；资源销毁权归 Asset evictor，防双重销毁）；
- Math 姿态语义符号（Slerp/Lerp/Quat 插值——本叶不解算）；
- AN-3/AN-4 私有符号（求值/编排面）；PoseOutput 写；
- Scene/Renderer/Physics/Audio/UI/Network/Navigation/Streaming/Editor/App 一切符号（DEP-R01 未登记边即违规）；
- 稳态路径堆分配（MEM-R05；本叶零分配面设计）。

---

## 2. 对外公开 API 契约

> 本叶承载模块对外公开面的资源消费组（顶层 §2.3），同时为 AN-4/AN-5 提供模块内消费面（只读视图/结算/对账）。零实现代码，签名级契约。
> **线程约束总口径（THR-R01）**：Ensure/Release/结算 [Game]；只读视图获取标注 [Game]（采样系统执行上下文内，THR-R02 v2 读写集授权）；就绪查询 [Any]（只读原子面）。

```
fn EnsureClipLoaded(World&, Entity, clipGuid: Guid) -> Result<void>
  // [Game]；Load<AnimationClip>(guid, Pinned) 异步语义（ASSET-R02）；
  // 重复调用幂等（重复 Load 计数语义由 Asset RecordCreate 数据位保证）；
  // 实体无效/无 SkeletonRef → Result{EntityInvalid}（Core 通用段）；
  // 无 IO 阻塞、无主线程等待（ASSET-R06 ≤1ms 红线由 Asset 侧保证）
fn ReleaseClip(World&, Entity, clipGuid: Guid) -> Result<void>
  // [Game]；Unpin + 引用结算（延迟至同步点批量提交）；
  // 未加载的 clipGuid → Result{NotFound}（Core 通用段，幂等释放不崩溃）
fn IsClipReady(clipGuid: Guid) -> bool
  // [Any]；只读就绪查询面（LoadState==Ready 判定，零锁原子读，O(1)）；
  // 消费方 = AN-1 播放原语就绪判定（数据通路 = 经 AN-5 装配期注入——AN-LEAF-1 已判定=A（2026-11-29，
  //   guardian 判定，归档 AN-LEAF-1.md），装配期注入=正式机制，见批处理 BP-3/BP-4）；
  // 模块内消费面，非跨模块公开 API

// ── 模块内消费面（AN-4 采样链 / AN-5 关停链专用）──
fn AcquireTrackView(clipGuid: Guid) -> TrackView?
  // [Game]（采样系统执行上下文内，经 AN-4 读写集授权）；
  // 句柄代际校验（MEM-R04）：失效/未 Ready → 空可选值（调用方走降级，本叶不抛）；
  // TrackView = 只读轨道视图值（span 语义；生命周期 = 当帧采样上下文内，禁跨帧持有）；
  // 热重载版本感知：代际不变版本递增时自动取新内容（ASSET-R05，无契约动作）
fn AcquireBindPoseView(skeletonGuid: Guid) -> BindPoseView?
  // [Game]；绑定姿态只读视图（缺轨回退数据源，供 AN-3 缺轨回退消费）；
  // AN-ARB-2 落定前默认表述：随 .kanim 子格式扩展字段交付，本叶经同一 Asset 接缝取视图
fn SyncSettle(frameIndex) -> Result<void>
  // [Game]（同步点执行：S1/S2 CommandBuffer flush 段，ECS §4.2 权威流水线口径）；
  // 驱动编排点显式落位（批处理 BP-2，2026-11-29）：调用方 = AN-5 模块生命周期编排 Update③
  //   （每帧编排第③项，S1/S2 flush 段驱动调用本 API）+ 关停前检查点（最后一次 SyncSettle
  //   清空待结算队列）；
  // 本帧累计的 Retain/Release/Unpin 批量提交 Asset SubmitRefDeltas（同帧合并由 Asset 侧保证）；
  // 稳态零分配（结算批量缓冲 = FrameArena 线性分配或复用 Asset 结算池，分配记账 Tag=Animation）
fn FrameEndReconcile() -> ReconcileReport
  // [Game]（帧末段）；实体销毁时播放中导致的 Pinned 漏项对账兜底
  // （遍历激活播放器组件集 vs Pinned 登记集差集 → 补偿 Unpin + 结算）；
  // DEBUG 差集计数进 AnimationStats（Retain/Release 守恒，Asset §8 口径）；
  // ReconcileReport = { reconciledPins: u32 }（v1-evolving 观测结构）
```

- **失败表达统一口径**：与 AN-1 一致——可失败 API 一律 `Result<void>`，错误码经 Result.code 携带，失败上下文经 MakeErr 走 Log（API-R04）。
- **错误码消费**：ClipNotReady(0x000B_0001) 判定数据源自本叶 LoadState 观测；SkeletonMismatch(0x000B_0002) 抛出点在本叶骨骼集校验链（clip 骨骼集 vs SkeletonRef.boneCount/骨骼集比对，EnsureClipLoaded 后置校验或首帧采样前校验——落定位随 §9 AN2-2 权衡）；段登记权威 = Core §2.2（AN-ARB-8 批处理项）。
- **ABI 稳定标记**：EnsureClipLoaded/ReleaseClip 签名 = **v1-frozen**（顶层 §2.3 面）；IsClipReady/AcquireTrackView/AcquireBindPoseView/SyncSettle/FrameEndReconcile = 模块内消费面 **internal**（层内接缝，非跨模块契约）；TrackView/BindPoseView/ReconcileReport 结构 = v1-evolving。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **资源数据所有权**：.kanim 解码产物（轨道数据）归 Asset Record（cpuBlob，Asset §3.1 所有权条款）；本叶仅持 Guid/AssetHandle 票据（API-R06：长期存活引用一律代际句柄）；播放中 Pinned 由本叶经 SetPinned 驱动；驱逐由 Asset LRU 统一执行（本叶无驱逐决策权）。
- **Pinned 生命周期窗口**：EnsureClipLoaded/Play 成功 → Pinned 置位（防 LRU 驱逐撕裂，ASSET-R03）；Stop/ReleaseClip → Unpin（延迟至 SyncSettle 批量提交——窗口期语义见 §9 AN2-3 权衡）；关停期由 AN-5 逐一 ReleaseClip 兜底。
- **MemTag 落位（AN-ARB-3 方案 C）**：本叶零分配面设计（结算批量缓冲优先复用 Asset 结算池/FrameArena 线性分配，MEM-R02 禁跨帧持有）；若出现自有分配点一律 Tag=Animation 记账（宪法 v1.5 / MemTag v1.2 20 值枚举）。
- **指针/引用约束（结构性禁令）**：
  - 禁跨同步点缓存 Asset Record 内部指针/cpuBlob 指针（Asset §3.1 禁持条款；每帧经代际校验重取只读视图）；
  - TrackView/BindPoseView 生命周期 = 当帧采样上下文（禁止逃逸出采样系统执行段）；
  - 对 AN-1 组件只写 Guid 相关字段，不触播放器时序字段（timeSec/weightA 推进权归 AN-4）。
- **状态登记**：本叶维护"待结算 Guid 对登记集"（帧内 Ensure/Play/Release 的延迟结算队列，同步点清空）——纯值队列，零堆分配（FrameArena）。

---

## 4. 关键时序流程

- **初始化（[Game]，被 AN-5 编排）**：本叶无独立初始化面（就绪查询面注入 AN-1 的装配动作由 AN-5 编排，§9 AN-LEAF-1）；结算队列为帧内临时，无长生命周期构造。
- **异步加载时序（顶层 §4.3 全量落位）**：EnsureClipLoaded → Asset `Load<AnimationClip>(guid, Pinned)`（异步，IO 线程解码，THR-R04：IO 产物经队列交主线程装配）→ LoadState=Loading 期间 IsClipReady=false（Play 请求在 AN-1 得 Result{ClipNotReady}，播放器态保持空闲，不排队自动接续）→ Ready（AssetLoaded 事件经 Core 总线，Game 同步点消费；本叶帧末对账纳入 Pinned 登记）→ IsClipReady=true → Play 可成功 → Failed（原因链经 Asset GetFailure 查询，API-R04 显式失败终态）→ 播放器保持空闲 + DEBUG 告警计数（依赖传播链由 Asset 保证）。
- **同步点结算时序**：帧内 Ensure/Play/Release 产生的 Retain/Release/Unpin 记入待结算队列 → **AN-5 模块生命周期编排 Update③（每帧编排第③项）** 在 S1/S2 同步点 flush 段驱动本叶 SyncSettle 批量提交 Asset SubmitRefDeltas → 队列清空；关停前检查点由 AN-5 编排最后一次 SyncSettle 清空待结算队列（驱动编排点显式落位 = 批处理 BP-2，2026-11-29）。
- **采样链视图供给时序**（AN-4 调用，PreRender 阶段 S2 后）：AcquireTrackView（代际校验）→ 失效 → 空可选值（AN-4 本帧绑定姿态回退 + skippedSamples 计数）；有效 → TrackView 交付 AN-3 求值。
- **帧末对账时序**：FrameEndReconcile 差集对账 → 漏项补偿 Unpin + 结算 → DEBUG 计数上报。
- **热重载时序**：句柄不变、内容版本递增（Asset 侧重走管线）→ 本叶无契约动作；下次 AcquireTrackView 经代际/版本感知自动取新内容。
- **关停时序**（被 AN-5 编排）：停产帧最后一次 RunSystems 后 → 全部激活播放器 Stop（AN-1 原语）→ Pinned clip 逐一 ReleaseClip → 资源销毁权归 Asset evictor（本叶对 Asset 管辖句柄无 Destroy 权，防双重销毁）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| clip 未 Ready（Loading 中 Play，经 AN-1 就绪判定） | IsClipReady=false → AN-1 返回 ClipNotReady(0x000B_0001) | 播放器空闲；上层可稍后重试；不排队、不阻塞主线程 |
| clip 加载 Failed | GetFailure 原因链可查（Asset 面）；IsClipReady=false + DEBUG 计数 | 不崩溃；依赖传播链由 Asset 保证 |
| 播放中句柄失效（热重载期/驱逐竞态窗口） | AcquireTrackView 返回空可选值；AN-4 本帧输出绑定姿态 + skippedSamples 计数；下帧重校验 | 不崩溃（句柄代际结构性保证，MEM-R04） |
| SkeletonMismatch（clip 骨骼集不匹配） | Result{SkeletonMismatch, 0x000B_0002}（校验链抛出点落位 = §9 AN2-2） | 输出绑定姿态兜底；开发期可见性诊断 |
| 实体销毁时播放中 | 组件随 archetype 销毁；Pinned 漏项由 FrameEndReconcile 帧末对账兜底 | DEBUG 对账计数（Retain/Release 守恒，Asset §8 口径） |
| 重复 EnsureClipLoaded / 释放未加载 clip | 幂等语义（前者返回既有；后者 NotFound 不崩溃） | DEBUG 计数；不静默 |
| Unpin 后 LRU 立即驱逐竞态窗口 | 代际校验兜底（旧句柄失效 → 视图空可选值 → 降级链） | 不崩溃；竞态窗口用例见 §8 资源类 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| EnsureClipLoaded / ReleaseClip | O(1) 摊还（登记 + 队列入队），≤1µs | 低频控制路径；无 IO 等待（ASSET-R02/R06） |
| IsClipReady | O(1) 原子读，零分配 | [Any] 查询面 |
| AcquireTrackView | O(1) 代际校验 + 视图组装，≤0.5µs/实体 | 采样链每实体每帧路径；200 实体 × 60fps 预算内（合计 ≤6ms/帧的 0.5ms 采样预算份额，顶层 §6） |
| SyncSettle | O(批量)，同帧合并，稳态零分配 | 同步点路径 |
| FrameEndReconcile | O(激活播放器数)，帧末一次性 | 低频兜底路径 |
| 稳态堆分配 | 0/帧（零分配面；若引入分配一律 Tag=Animation 记账） | MEM-R05 |
| 主线程 IO 等待 | 0（无 LoadSync 调用点，白名单零登记——机读扫描项） | ASSET-R02/R06 |

- **热点**：AcquireTrackView 代际校验（每实体每帧）；待结算队列进出队。
- **压测指标**：200 蒙皮实体 × 64 骨 × 4 clip 交叉淡化场景下 AcquireTrackView 合计耗时并入 sampleMs 预算对账（AN-4 Zone 口径）；30 分钟长跑零泄漏、Retain/Release 守恒对账零差集（Asset §8 联测）。

---

## 7. 序列化/持久化规则

- 本叶**无自有持久化格式**；.kanim（schemaId 0x0002_0004）格式、导入器、迁移器全部归 Asset（Asset §7 登记表 + §2.9 迁移器规则），本叶零迁移器注册；
- 本叶不产生组件字段（SkeletonRef/AnimPlayerState/PoseOutput 序列化归 AN-5 钩子登记 + Scene 遍历）；
- AN-ARB-2 落定若为独立 .kskel 格式：Asset §7 登记表增行（Asset 资源类型注册面 v1-evolving，允许登记，仍提工单留痕）——本叶仅经同一 Asset 接缝消费，无本叶格式面。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | EnsureClipLoaded→Loading→Ready→IsClipReady 翻转；SyncSettle 批量提交与队列清空；ReleaseClip→Unpin→结算；热重载版本切换 AcquireTrackView 自动取新内容（句柄不变）；幂等 Ensure/幂等 Release |
| 边界 | Null clipGuid；重复 Load 计数语义（Asset RecordCreate 数据位）；同帧多实体同 clip 结算合并；待结算队列跨 S1/S2 双同步点的归属边界；Pinned 登记 vs 组件销毁差集=0 的守恒对账 |
| 异常 | Loading 中 IsClipReady=false（AN-1 ClipNotReady 联测）；Loading→Failed 分支（GetFailure 原因链可查）；句柄代际失效→AcquireTrackView 空可选值；Unpin 后 LRU 立即驱逐竞态窗口（句柄安全，不崩溃）；实体销毁时播放中→FrameEndReconcile 补偿 |
| 并发 | [Any] IsClipReady 与 [Game] Ensure/Release 并发一致性；AssetLoaded 事件经总线 Game 同步点消费的时序一致性；结算队列 [Game] 单写者约束；THR-R04 IO 产物队列交主线程装配路径联测（Asset 侧） |
| 性能 | AcquireTrackView 每实体 O(1) 摊还回归（200 实体满载）；每帧路径零分配断言（分配探针，Tag=Animation 预期零记账）；SyncSettle 批量合并耗时 |
| 合规 | **LoadSync 零调用点机读扫描（ASSET-R02）**；Record 内部指针/cpuBlob 指针跨同步点持有扫描（Asset §3.1 禁持条款）；Asset LRU 驱逐接口零调用扫描；本叶外四叶 Asset 符号零引用扫描（接缝唯一性）；直接 new/delete 零引用（MEM-R01）；MemTag 记账仅 Tag=Animation |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| （关联）AN-LEAF-1 | 就绪查询面提供方落位：本叶为 IsClipReady 的数据权威（LoadState 观测）——**已判定=A（2026-11-29，guardian 判定，归档 AN-LEAF-1.md）：消费注入方式 = AN-5 装配期注入（正式机制），本叶静态边集不变；注入机制选型维持 AN5-1 同族 internal 权衡**（批处理 BP-3，2026-11-29）；本叶不重复裁决 | **历史候选原文保留于 AN-1 §9 主登记（可追溯）**：A=AN-5 装配期注入（放行，正式机制）；B=层内新边 AN-1→AN-2（违 DEP-R01 层内双向依赖环，排除）；C=AN-4 采样链兜底产出 ClipNotReady（触顶层 §4.3 v1-frozen 契约面须 ARB-D06，排除） | AN-1/AN-2/AN-5 接缝 | 已判定=A |
| AN2-2 | SkeletonMismatch 校验抛出点：EnsureClipLoaded 后置校验（加载完成即校验，错误前置）vs 首帧采样前校验（延迟到消费点） | A=加载完成后置校验（错误前置，播放前可感知；代价=Ready 事件路径多一次骨骼集比对）；B=首帧采样前校验（零额外加载期开销；代价=错误延迟到采样链，AN-4 降级路径承担） | AN-1 错误码消费面、AN-4 降级编排、0x000B_0002 语义归属 | 倾向 A（错误前置，播放控制契约可同步表达；比对为 O(骨骼集) 低频一次性） |
| AN2-3 | Unpin 提交时机：Stop/Release 即登记、同步点批量提交（当前）vs 帧末统一 Unpin（防同帧 Stop→Play 抖动重复结算） | A=同步点批量（结算及时，Asset 计数窗口精确）；B=帧末统一（同帧重播零重复结算，但 Unpin 延迟扩大驱逐竞态窗口） | Asset RefDelta 结算、LRU 驱逐竞态窗口、§5 降级表 | 倾向 A（结算及时性优先；同帧抖动为低频路径，B 留作压测暴露结算风暴时演进项） |
| AN2-4 | FrameEndReconcile 对账数据源：遍历 World 查询激活播放器组件集（当前，无自有状态）vs 本叶维护播放中 clip 登记表（差集对账更快，但引入状态同步问题） | A=World 遍历（零自有状态、零漂移风险；代价=帧末遍历成本 O(激活播放器数)）；B=登记表（对账 O(1) 差集；代价=双源真值漂移风险） | 帧末路径、守恒对账正确性 | 倾向 A（正确性优先；激活播放器规模内遍历成本可接受） |

> 沿用上位工单（本叶关联，维持原登记口径）：AN-ARB-2（骨骼定义资源形态，waiting-arbitration——本叶 §1.2/§4 默认表述=并入 .kanim 子格式扩展字段，落定后叶内修订）。
