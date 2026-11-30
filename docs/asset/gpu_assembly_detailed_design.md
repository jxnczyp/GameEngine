# Asset 叶子详设：AS-5 GPU 装配面（gpu_assembly）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，批次 3）**
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 W-A1/W-A2 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> 上位文档：[asset_module_detailed_design.md](../asset_module_detailed_design.md) v1.3 §2.3（gpuAssembler Hook 线程契约）、§3.2（[Game] 段）、§4.2（装配段）、§5（上传失败行）、§6（上传吞吐 ≥1GB/s/装配 ≤1ms）、§8 失败行（上传重试路径）· 拆分：[split_L1.md](split_L1.md) §3 AS-5 行
> 宪法锚点：ASSET-R06（主线程装配 ≤1ms）· MEM-R05（稳态 0 分配）· MEM-R06（帧尾安全队列联动）· GPU-R05（UploadQueue 分块 ≤16MB）· API-R04（不静默）· **T-1 硬性义务（split_L1 §6）：memoryBudgetShare=0.0 + 空装配直通可行性结论落本档 §5，并回填一行注记至 scene/facade_detailed_design.md（S-6 联动）**
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈260 行（**≤500 达标，零豁免**；Scene S-6 确认项为跟踪注记而非拆分豁免）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责
[Game 提交点] 的 GPU 装配编排：消费装配消息（AS-3 PollAssemblyBatch）→ gpuAssembler 钩子调用（经 `asset_type_hooks.h`）→ RAHI EnqueueUpload → 上传完成回调 → Ready 翻转 + AssetLoaded 发布；含 CPU-only 资源直通路径（T-1 表达位）与上传失败重试编排。

### 1.2 做什么 / 不做什么
- **做**：
  - 提交点每帧消息消费（经 AS-3 PollAssemblyBatch，1ms 预算内批量，超额顺延由 AS-3 消息侧执行、本叶只按批消费）；
  - gpuAssembler [Game] 钩子调用（Hook 指针读自 AS-2 LookupTypeDesc）；
  - RAHI EnqueueUpload（GPU-R05 分块 ≤16MB）与上传完成回调 → Transition(→Ready)（经 AS-2）+ **Publish AssetLoaded（本叶为 AssetLoaded 唯一发布点）**；
  - 上传失败（RAHI OOM）→ Failed{UploadFailed, 0x0005_0006} + 触发 AS-4 驱逐一轮 + 经 AS-3 再提交通道自动重试 1 次；
  - **CPU-only 直通路径**（gpuAssembler=空实现 + memoryBudgetShare=0.0 的资源类型：Record 无 gpuHandles、解码完成即 Ready——Scene S-6 "Level/Prefab" 注册形态表达位，结论落 §5，确认项随 A-ARB-2/6 回填）。
- **不做**：上传策略（mip/格式归导入器离线，§1.2 详设口径）、句柄销毁（AS-4 evictor 侧）、解码（AS-6）、API 签名（AS-11）、消息预算截断（AS-3 PollAssemblyBatch 侧）。

### 1.3 允许依赖
- 模块内：AS-2（Record 句柄集写入/翻转/发布契约）、AS-3（PollAssemblyBatch 消息消费面 + 重试再提交通道）、AS-4（KickRetryEvictionRound 触发面）；
- 模块级：RAHI（EnqueueUpload/帧尾队列回调）、Core（FrameArena/事件总线发布面）。

### 1.4 禁止依赖 / 禁止调用清单
- Renderer 一切符号（RAHI 是唯一 GPU 通道，banned_edges + 02 层契约）；
- ECS/Scene/Physics/Editor/App/Streaming 符号；
- 文件 IO/解码（AS-6/AS-9）；
- 绕过 gpuAssembler 钩子直写句柄集（类型 Owner 语义）；
- 每帧堆分配（装配路径稳态零分配，MEM-R05）；
- AssetLoaded 之外的事件发布（AssetReloaded 发布权归 AS-8）。

---

## 2. 对外公开 API 契约

> 模块内消费面（被 AS-3 消息面供给、AS-11 Init 桥接装配）；对外签名唯一定义点在 AS-11 `asset.h`。本叶签名均 v1-evolving/internal 编排面。

```
// ── 提交点消费编排（[Game 提交点]）──
fn ProcessAssemblyBudget(frameCtx) -> AssemblyConsumeReport
                          // 每帧调用：经 AS-3 PollAssemblyBatch 取 ≤1ms 批量 → 逐条 AssemblyCommitOne；
                          //  上报本帧消费条数/耗时（AS-11 AssetStats.mainThreadAssemblyMsLastFrame 数据源）
fn AssemblyCommitOne(msg: AssemblyMessage) -> ErrorCode
                          // 单消息编排：CPU-only 直通判定 → 直通 / gpuAssembler 钩子 → EnqueueUpload / 直接 Ready
// ── 上传编排 ──
fn EnqueueAndArmUpload(RecordRef, uploadDesc)    // RAHI EnqueueUpload（GPU-R05 单块 ≤16MB）；完成回调注册
fn OnUploadComplete(RecordRef)                   // RAHI 完成回调 → gpuHandles 落 Record（AS-2 写面）→
                                                 //  Transition(→Ready) → Publish AssetLoaded（唯一发布点）
fn OnUploadFailed(RecordRef, rahiErr)            // → PublishFailure{0x0005_0006 UploadFailed} + Transition(→Failed) +
                                                 //  AS-4 KickRetryEvictionRound（一轮）→ 经 AS-3 再提交通道重试 1 次
// ── CPU-only 直通（T-1 表达位，判定口径见 §5）──
fn IsCpuOnlyPassthrough(typeId: ResourceTypeId) -> bool
                          // 判定 = 类型 Hook 描述中 gpuAssembler 为空实现 && AS-2 LookupTypeShare(typeId)==0.0
                          // （数据驱动，零特判类型清单）
fn CommitCpuOnly(RecordRef)                      // 不调 EnqueueUpload、不产 gpuHandles：解码产物落 Record.cpuBlob →
                                                 //  Transition(→Ready) → Publish AssetLoaded（统一发布点，不因直通分叉）
```

- **线程约束**：ProcessAssemblyBudget/AssemblyCommitOne/钩子调用 [Game 提交点]；OnUploadComplete/OnUploadFailed 于 RAHI 回调线程（翻转经 AS-2 原子 CAS；AssetLoaded 发布转投 [Game] 队列——§9 GA-5）；Hook 线程契约逐字对齐 `asset_type_hooks.h`（gpuAssembler [Game]）。
- **ABI 稳定标记**：本叶全部签名 internal/v1-evolving；AssetLoaded 事件载荷 = v1-evolving（§9 GA-2）；错误码引用 0x0005 段契约头（编号权 AS-11）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **自有数据**：本帧消费报表（FrameArena，帧内有效）；上传在途登记表（RecordRef + 上传句柄票据，随上传完成/失败销毁）；重试去重位（per-Record 已重试标记，随 Record 终态清除）；
- **所有权**：**不拥有 RAHI 句柄**——句柄值由 gpuAssembler 钩子产出、经 AS-2 写面落 Record（所有权归 Record、销毁权归 AS-4 evictor）；解码产物 cpuBlob 随消息一次性移交 Record；
- **生命周期**：上传在途登记随 Init 建/Shutdown 排空（关停在途上传由 AS-3/AS-11 关停编排覆盖，本叶登记表清空）；
- **指针/引用约束**：Hook 指针来自 AS-2 LookupTypeDesc 读面，调用期严格对齐 [Game] 契约，禁止缓存跨 Shutdown；RecordRef 仅同步点/回调配对期内使用；禁止缓存解码产物内部指针跨帧（除 Record.cpuBlob 语义本身）。

---

## 4. 关键时序流程

- **初始化（AS-11 Init 编排）**：装配面就绪（无自有线程；钩子经 Init 桥接落 AS-2 类型注册表）；
- **每帧装配（详设 §4.2 装配段）**：ProcessAssemblyBudget → PollAssemblyBatch（≤1ms 批）→ 逐条：IsCpuOnlyPassthrough？是 → CommitCpuOnly；否 → gpuAssembler 钩子（产出句柄集）→ EnqueueAndArmUpload；
- **上传完成**：RAHI 回调 → OnUploadComplete → gpuHandles 落 Record → Transition(→Ready)（CAS）→ [Game] Publish AssetLoaded → RefCount 落地（AS-2）；
- **上传失败**：OnUploadFailed → PublishFailure{UploadFailed} → Failed 翻转 → KickRetryEvictionRound（AS-4 一轮）→ AS-3 再提交通道重试 1 次 → 成功走正常链 / 再失败保持 Failed{UploadFailed}；
- **CPU-only 直通时序**：解码消息到提交点 → 直通判定命中 → cpuBlob 落 Record → Transition(→Ready) → Publish AssetLoaded——**无上传环节、无 gpuHandles 字段写入**；
- **销毁（Shutdown，AS-11 编排）**：在途上传登记清空（未完成上传的 Record 已由管线关停标 Cancelled/Failed）→ 不触 RAHI Destroy（归 AS-4/Renderer 关停段，THR-R09 口径）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 上传失败（RAHI OOM） | Failed{0x0005_0006 UploadFailed}（归因边界见 RAHI §2.4）→ KickRetryEvictionRound 一轮 → 重试 1 次；再失败保持 Failed | 原因链可查（API-R04 不静默）；重试去重位防循环 |
| 消息超 1ms 预算 | 本批按 AS-3 截断口径消费，剩余顺延（进度不回退）；连续超限 → PERF-R04 告警流程 | — |
| 上传完成晚于关停启动 | 关停在途登记清空 + Record 已标 Cancelled → 回调到达时 CAS from 态不匹配，静默丢弃（关停语义内） | 不崩溃；RAHI 侧回收归帧尾队列 |
| gpuAssembler 钩子执行失败 | 钩子错误上下文 → PublishFailure{AssemblyFailed→DecodeFailed 段语义}，经 AS-2 发布契约（不静默） | 链入失败传播（AS-3） |
| **T-1 硬性义务：memoryBudgetShare=0.0 + 空 gpuAssembler 装配直通可行性结论** | **结论：可表达，零新增机制。** ① 判定面：直通判定 = gpuAssembler 空实现 && share==0.0 双条件数据驱动（精确对应 Scene S-6 "Level"/"Prefab" 注册形态，零特判类型清单）；② 装配面：CommitCpuOnly 不调 EnqueueUpload、不产 gpuHandles，解码产物落 cpuBlob 后直接 Transition(→Ready)，AssetLoaded 仍在本叶统一发布（唯一发布点不因直通分叉）；③ 账本面：0.0 分量经 AS-4 share>0 过滤不入 GPU 账本分列（AS-2 §5/AS-4 §5 对偶结论）；④ 驱逐面：evictor=释放反序列化块经既有 EvictHooks 面，零新增机制。**限定：本结论为"表达位存在性"结论，不预设 A-ARB-2/6 裁决结论（T-5 口径）；已按硬性义务回填一行注记至 docs/scene/facade_detailed_design.md（S-6-ARB-1 联动）** | 无需降级；随 A-ARB-2/6 裁决回填双侧详设 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 主线程装配等待 | ≤1ms/帧（均值目标 <0.5ms，含 gpuAssembler 执行全程） | ASSET-R06/PERF-R04；计费口径见 §9 GA-4 |
| 上传吞吐 | ≥1GB/s（RAHI 契约联动，GPU-R05 分块 ≤16MB） | GPU-R05 |
| 每消息编排开销 | O(1)（直通判定双读面 O(1)） | — |
| 稳态分配 | 装配路径零堆分配（FrameArena，MEM-R05） | 增长期分配计入 AssetStats |

- **热点**：批量消息出队/钩子调用、上传在途登记增删；
- **压测指标**：1GB 资产集装配主线程等待均值 <0.5ms/帧（进回归基准，AS-3/AS-5 共担）；上传失败→重试→成功全链压测；CPU-only 直通路径零上传面断言（探针）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（解码产物/上传均为内存态；磁盘读面归 AS-9）；
- 唯一关联：上传描述中的 mip/格式元数据 = 导入器离线决策的执行位（§1.2 详设口径——运行时只按元数据执行，决策权在 AS-10 离线侧）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 上传全链（钩子→EnqueueUpload→回调→Ready→AssetLoaded）；CPU-only 直通 Ready（无 gpuHandles/无上传面）；直通与上传混合批量消费；AssetLoaded 唯一发布点断言（全模块扫描） |
| 边界 | 1ms 截断顺延且进度单调；上传单块 16MB 对齐边界；重试去重位边界（恰好 1 次）；上传完成晚于关停（CAS 丢弃） |
| 异常 | RAHI OOM 注入 → Failed{UploadFailed}+一轮驱逐+重试 1 次→再失败保持 Failed；gpuAssembler 钩子失败原因链可查；直通判定对非 0.0 份额+空 assembler 组合不命中 |
| 并发 | RAHI 回调线程翻转与 [Game] 驱逐竞争（CAS 保护，Ready 不被 Evicting 覆盖）；多消息并发上传在途登记一致性（TSAN）；回调发布转投 [Game] 队列次序 |
| 性能 | 1GB 资产集装配压测 <0.5ms 均值；零分配探针；上传吞吐 ≥1GB/s 联动基准 |
| 集成 | 与 AS-3：PollAssemblyBatch 批量/顺延语义；与 AS-4：KickRetryEvictionRound 联动；与 AS-2：句柄集写面/翻转/发布契约；与 Scene S-6：Level/Prefab 注册形态端到端直通加载 |
| 合规 | 零 Renderer 符号；零文件 IO/解码符号；绕钩子直写句柄集路径零出现；每帧路径堆分配探针；AssetReloaded 零发布点（发布权 AS-8） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| GA-1 | 直通判定口径：双条件（空 gpuAssembler && share==0.0，当前）vs ResourceTypeDesc 显式增 cpuOnly 布尔字段（v1-evolving 只增可行） | A=双条件（零契约面改动，语义由 Scene S-6 形态反推）；B=显式字段（意图自描述，防"空实现+非 0 份额"歧义组合） | asset_type_hooks.h、AS-2 存储面、Scene S-6、A-ARB-2/6 | 倾向 A（零改动落 T-1；若实现期出现歧义组合再加 B——只增通道合规） |
| GA-2 | AssetLoaded 事件载荷：仅句柄票据 vs {Guid, ResourceTypeId} 富载荷 | A=仅句柄（最小面，消费方经句柄反查）；B=富载荷（方便无票消费者/面板） | Streaming 消费面、AS-11 观测、Core 总线 | 倾向 A（B 留作面板实测需求演进项——v1-evolving 只增） |
| GA-3 | 上传失败重试编排归属：本叶编排（当前）vs AS-3 全权 | A=本叶（重试决策依赖账本/驱逐语境，属装配面）；B=AS-3（管线自治，但需反向触 AS-4 新边） | AS-3/AS-4 边集 | 倾向 A（AS-3 只提供再提交通道，零新边） |
| GA-4 | 装配 1ms 计费口径：含 gpuAssembler 执行全程（当前）vs 仅消息出队时间 | A=全程（详设 §6"主线程装配等待"语义直译）；B=仅出队（装配重钩子场景下 A 会放大 PERF-R04 计费） | PERF-R04、AS-3 截断联动 | 倾向 A（B 仅当实测钩子占比异常时立工单） |
| GA-5 | 上传完成回调线程归属：RAHI 回调线程内完成翻转 + 发布转投 [Game] 队列（当前）vs 全链转投 [Game] 提交点（多一帧延迟） | A=回调线程翻转（Ready 可见性提前，CAS 安全）；B=全链 [Game]（一致性最强，就绪延迟 +1 帧） | 上传就绪延迟、THR-R03、RAHI 回调契约 | 倾向 A（翻转原子 + 发布队列化已满足 THR-R03；B 留作时序竞态实测异常时演进项） |
