# Asset 叶子详设：AS-3 异步加载管线（load_pipeline）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，批次 3）**
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 W-A1/W-A2 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> 上位文档：[asset_module_detailed_design.md](../asset_module_detailed_design.md) v1.3 §2.2（Load/LoadErased 共用管线——ST-ARB-4 口径）、§3.2、§4.2/§4.4 · 拆分：[split_L1.md](split_L1.md) §3 AS-3 行
> 宪法锚点：ASSET-R02/R04/R06 · THR-R03 · MEM-R05 · C-ARB-6 · **契约锚点：IO 线程池 + 有界 MPSC + 依赖 DFS**
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈470 行（**≤500 达标**；接近红线裁剪方向已在 §9 登记）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责
异步加载管线的**执行编排**：IO 线程池（本模块自有线程）、有界 MPSC 装配消息队列、依赖图解析（DFS/环检测/失败传播/整链取消）、解码调度（loader 钩子 + 解码前迁移器链调用）、Warmup/PriorityHigh 优先级调度、状态翻转协调。**Load<T> 与 LoadErased/LoadChunked 共用本管线，语义零分叉**（ST-ARB-4：提交面泛化，管线不分叉）。

### 1.2 做什么 / 不做什么
- **做**：IO 线程池启动/关闭/排空（配额来自 Core EngineConfig，C-ARB-6）；有界 MPSC（容量 1024、满载 IO 阻塞投递背压、饥饿阈值 512 告警，THR-R03）；依赖 DFS + 环检测（Failed{DependencyCycle} **整链取消**，ASSET-R04）+ 失败传播链（保留**最深失败码**）；[IO] 读包（AS-9 原语）→ hash 校验（CorruptData 分流）→ 解码前迁移链（AS-7）→ loader 钩子解码（`asset_type_hooks.h` 指针，实现在 AS-6）；装配消息投递 + 1ms/帧预算顺延（进度不回退，消息侧）；Warmup/PriorityHigh 调度（饥饿时 Warmup 降级暂停）；LoadSync **白名单执行体**（登记核对归 AS-11）；关停排空（未完成标 Cancelled）。
- **不做**：gpuAssembler 调用（AS-5 消费本叶消息）、LRU/账本（AS-4）、迁移器实现（AS-7）、读包/块索引实现（AS-9）、对外 API（AS-11）、事件发布（AssetLoaded/AssetReloaded 发布权归 AS-5/AS-8）。

### 1.3 允许依赖
- 模块内：AS-1、AS-2（Record 翻转/双票据）、AS-5（装配消息投递接口）、AS-6（经 Hook 指针）、AS-7（解码前调用）、AS-9（读包/块索引原语）；
- 模块级：Core（线程池配额/MPSC/EngineConfig）、RAHI（**仅上传完成回调事件接收侧**）。

### 1.4 禁止依赖 / 禁止调用清单
- Renderer/ECS/Scene/Physics/Editor/App 符号（banned_edges）；RAHI EnqueueUpload（上传编排归 AS-5）；
- 主线程同步 IO（LoadSync 白名单路径外，ASSET-R02）；无界队列（THR-R03）；
- stb/tinygltf 直接 include（DEP-R08——仅经 Hook 指针调 AS-6）；事件总线发布加载完成事件；迁移器/schema 定义触碰。

---

## 2. 对外公开 API 契约

> 模块内消费面（被 AS-8/AS-11 调用）；对外签名唯一定义点在 AS-11 `asset.h`。本叶签名均 v1-evolving/internal 编排面。

```
// ── 管线提交（AS-11 Load/LoadErased/LoadChunked/LoadSync/Warmup 下发面）──
type SubmitRequest { Guid guid; LoadFlags flags; priority: PipelinePriority }   // v1-evolving
type PipelinePriority : u8 { Normal, Warmup, PriorityHigh }   // Warmup 饥饿时降级暂停
type SubmitTicket = ErasedLoadHandle    // 统一提交回执（类型化 Load<T> 经 AS-11 包装；
                                        //  管线内部全程零类型感知——ST-ARB-4 泛化口径）
fn SubmitLoad(SubmitRequest) -> Result<SubmitTicket>          // [Game]；O(依赖图登记) 无 IO，<2µs 目标；
                                        //  Guid 未登记（AS-2 查空）→ NotFound 上抛；
                                        //  重复提交 = 复用在途 Record（计数语义数据位在 AS-2）
fn SubmitLoadChunked(SubmitRequest) -> Result<SubmitTicket>   // [Game]；分块渐进提交：块索引经 AS-9 原语
                                        //  解析；块间按序渐进解码/装配；进度仅经 GetLoadStateErased
                                        //  轮询可见（**零事件发布面**）；与 SubmitLoad 同链零分叉
fn SubmitLoadSync(SubmitRequest) -> Result<CpuBlobRef>        // [Game]；同步执行体（白名单专用，ASSET-R02）；
                                        //  只产 CPU 块，不走装配消息；调用点合法性核对归 AS-11
fn SubmitWarmup(span<SubmitRequest>) -> void                  // [Game]；低优先级批量；失败仍生成 Loading→Failed
                                        //  Record（GetLoadState/GetFailure 可查，API-R04），
                                        //  不计入 Failed 告警面板（预热失败非用户路径）
// ── 提交点消费协调（与 AS-5 的 1ms 预算联动）──
fn PollAssemblyBatch(CommitPointCtx) -> AssemblyBatch         // [Game 提交点]；AS-5 每帧调用：按 1ms 预算
                                        //  批量取出装配消息，超额留队顺延（进度不回退）
// ── 管线生命周期（AS-11 编排）──
fn PipelineStart(ioThreadQuota) -> ErrorCode                  // [Game]；IO 线程池启动
fn PipelineDrainAndStop() -> DrainReport                      // [Game]；排空未完成标 Cancelled → 线程 join
fn CancelByTicket(SubmitTicket)                               // [Game]；依赖者取消沿 DFS 逆边整链广播，
                                        //  依赖者自身 Retain 释放（ASSET-R04）
// ── 热重载重入（AS-8 调用）──
fn ResubmitForReload(Guid, SubmitRequest) -> Result<SubmitTicket>
                                        // [Game]；重走 Loading→Ready 全链（不另建第二管线）
```

- **错误码**：走 Asset 段 0x0005_xxxx 契约头（编号定义权 AS-11）——DependencyCycle/CorruptData/NotFound 语义上抛；不私增编号。
- **线程约束**：Submit* [Game]；IO 段 [IO 线程]；装配消费 [Game 提交点]；MPSC 有界 1024 + 饥饿阈值 512（THR-R03）。
- **ABI 稳定标记**：本叶全部签名 v1-evolving/internal；对外可见面经 AS-11 `asset.h` 收口（Erased 族对外 v1-evolving 只增，管线语义零改动）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **自有数据**：依赖图快照（per-submission 邻接表，deps 浅拷贝 Guid 列表，随提交完成/取消释放）；装配消息队列（有界 MPSC 1024，消息体 = {SubmitTicket, 解码产物}，Tag=Asset）；优先级调度表（**数据表化——§9 P-1**）；LoadChunked 块游标（per-ticket 块序号/完成计数，块表来源 AS-9，随 ticket 存续）。
- **所有权**：解码产物 cpuBlob 随装配消息一次性移交 Record（AS-2 字段）；提交期临时缓冲归本叶池。
- **生命周期**：线程池随 Init 建/Shutdown 销毁；消息队列随管线；DFS 快照随提交。
- **指针/引用约束**：不跨线程持有 Record 直接指针（RecordRef 仅同步点内使用）；Hook 指针来自 AS-2 `LookupTypeDesc` 读面，调用期严格对齐 Hook 线程契约（loader [IO]）；禁止缓存 Hook 指针跨 Shutdown。

---

## 4. 关键时序流程

- **初始化（AS-11 编排）**：PipelineStart(quota) → IO 池就绪 → MPSC 容量 1024 建立 → 等待提交；
- **泛化加载分流（ST-D-R2=A）**：`LoadErased` 经 `SubmitLoad` 提交后，AS-3 在 [IO] 依据 AS-9 清单识别资产形态。普通资产调用 `ReadAssetBlob`，分块资产复用 `ResolveBlockTable` / `ReadBlock` 渐进路径。声明分块但块表缺失或损坏时按 `CorruptData` 失败。显式 `SubmitLoadChunked` 对普通资产保持 `NotChunked`。
- **单资源加载（详设 §4.2，依赖 A→B→C 拓扑）**：① [Game] SubmitLoad → AS-2 RecordCreate{Loading} → DFS 展开（遇环 → PublishFailure{DependencyCycle} + 整链取消）→ ② [IO] 读包（AS-9）→ hash 校验（CorruptData 分流）→ 迁移链（AS-7，按 Record 版本逐级）→ loader 解码（Tag=Asset）→ ③ [IO→MPSC] 装配消息投递（满载阻塞背压，>512 告警）→ ④ [Game 提交点] AS-5 经 PollAssemblyBatch 批量消费 → gpuAssembler → EnqueueUpload → 上传回调 → AS-2 Transition(→Ready) → AS-5 发布 AssetLoaded；
- **失败传播**：依赖方 Failed → 沿 DFS 逆边标依赖者 Failed{原因链，保留最深失败码}；
- **LoadChunked 时序**：块索引解析 → 块序列逐块走 ②~④（渐进）→ 全块完成 = Ready；进度仅状态轮询可见；
- **优先级/饥饿**：>512 → 告警 + PriorityHigh 插队 + Warmup 降级暂停（恢复后续跑）；
- **装配预算顺延**：PollAssemblyBatch 按 1ms 截断，剩余留队下帧（进度不回退）；
- **热重载（AS-8）**：ResubmitForReload 同链重走 → Ready 后 AS-8 原子替换；
- **销毁（详设 §4.4）**：PipelineDrainAndStop：停产帧排空（未完成标 Cancelled）→ 线程 join → CPU 残余清点（GPU 侧归 Renderer 关停段，本叶不触 RAHI Destroy）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 依赖环（2/3/自环） | Failed{DependencyCycle} + 整链取消（ASSET-R04） | 启动期关卡资产必检；面板可视化环成员归 AS-11 观测面 |
| 文件缺失/损坏 | NotFound/CorruptData 分流，原因链可查（API-R04） | **不静默返回空对象**；渲染跳过决策在下游 |
| 解码失败 | Failed{DecodeFailed} + Hook 原始错误上下文透传 | 开发构建附加日志（AS-11 侧） |
| 迁移链缺失/失败 | AS-7 产出 MigratorMissing/MigrationFailed 终态原样上抛并纳入传播链 | 不静默降级、不回退 Unloaded（API-R04 禁令） |
| IO 队列饥饿（>512） | 告警 + PriorityHigh 优先 + Warmup 降级暂停 | 恢复后自动续跑 |
| 装配超 1ms 预算 | 消息顺延下帧（进度不回退）；连续超限 → PERF-R04 告警流程 | — |
| 上传失败（RAHI OOM） | AS-5 侧 Failed{UploadFailed}+重试编排；本叶提供重试再提交通道 | 重试 1 次后保持 Failed |
| 关停时在途提交 | 标 Cancelled（DrainReport 上报） | 使用方句柄进入可查终态 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| SubmitLoad 开销 | O(依赖登记) <2µs，无 IO | 详设 §6 |
| IO 吞吐 | ≥800MB/s（NVMe，顺序读） | — |
| 装配消息消费 | ≤1ms/帧（均值 <0.5ms），与 AS-5 共担 | ASSET-R06/PERF-R04 |
| MPSC | 有界 1024；>512 告警；满载阻塞投递 | THR-R03 |
| 稳态分配 | 提交/轮询/消费路径零堆分配（池+FrameArena，MEM-R05） | — |
| DFS 复杂度 | O(V+E)/提交，环检测同趟完成 | — |

- **热点**：MPSC 投递/出队、DFS 邻接遍历、优先级出队；
- **压测指标**：1GB 资产集异步加载主线程等待均值 <0.5ms/帧（进回归基准）；1000 资源依赖链整链取消 <10ms；LoadChunked 100 块渐进进度单调不回退。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**；磁盘读面全部经 AS-9 原语；
- LoadChunked 块表来源 = AS-9 `asset_formats.h` 块索引（任务书契约锚 AS-9），本叶只持游标。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 单资源全链（提交→读包→迁移→解码→装配消息→批量消费→翻转 Ready）；A→B→C 拓扑序正确；Warmup/PriorityHigh 出队次序；LoadSync 执行体产 CPU 块不走装配 |
| 边界 | MPSC 1024 边界（1024 成功/1025 阻塞背压）；512 告警触发与 Warmup 降级恢复；1ms 截断顺延且进度单调；LoadChunked 单块/百块游标；重复提交复用在途 Record |
| 异常 | 环检测（2/3/自环）整链取消；失败传播链保留最深失败码（多级多故障点）；CorruptData 位翻转注入；OOM 注入；迁移缺失/失败上抛链（AS-7 联动）；上传失败重试通道 |
| 并发 | IO 池并发解码（Hook [IO] 契约断言）；MPSC 单产多消一致性；CancelByTicket 与在途 IO 段并发（Cancelled 不覆盖已 Ready 翻转）；[Game] 提交与 [IO] 投递竞争（TSAN） |
| 性能 | 1GB 资产集压测；SubmitLoad <2µs；稳态零分配探针 |
| 集成 | 与 AS-2：中断重入（Evicting→Load）；与 AS-5：顺延批量；与 AS-7：迁移时点（解码前 [IO]）；与 AS-8：ResubmitForReload 全链；与 AS-11：Erased 分派语义与 Load<T> 一致（同 Guid 双面提交状态一致） |
| 合规 | 主线程同步 IO 零出现（LoadSync 执行体外）；无界队列扫描；stb/tinygltf 符号零引用；事件发布权扫描（零 AssetLoaded/AssetReloaded 发布点） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| P-1 | **叶行数红线裁剪（split_L1 预先登记）**：优先级调度策略表外置为数据表 vs IO 线程池独立成叶 | A=数据表化（<500 内消化）；B=回本层评审判 IO 池独立叶 | 本叶粒度、split_L1 边集 | 倾向 A（按 A 落地；实现仍超限再触发 B 评审——非本层单方决策） |
| P-2 | A-ARB-4（IO 线程数/优先级策略）：固定 2 IO 线程 vs 按平台能力自适应 | A=固定 2（C-ARB-6 当前表述，简单可复现）；B=自适应（移动端 IO 成本高，需独立预算） | Core EngineConfig 配额面、移动端压测 | 倾向 A（默认表述；B 随平台压测数据立仲裁工单，不预设结论——T-5 口径） |
| P-3 | 装配预算截断口径：按 1ms 硬截断（当前）vs 消息条数上限（混合） | A=时间截断（预算语义直译）；B=时间+条数混合（避免单消息超时尾延迟） | AS-5 消费编排、PERF-R04 | 倾向 A（单消息超长场景实测后评估 B） |
| P-4 | LoadChunked 块调度粒度：串行逐块（当前）vs 块间流水（解码 N 块与装配 N-1 块重叠） | A=串行（实现简单、进度单调易证）；B=流水（吞吐提升，取消/失败语义复杂化） | Streaming 消费体验、AS-5 批量 | 倾向 A（v1 串行；B 留作流式吞吐不达标演进项） |
| P-5 | 失败传播"最深失败码"实现：DFS 逆边即时传播 vs 提交点延迟聚合 | A=即时（链路故障可见快）；B=延迟聚合（单次遍历，帧内一致） | AS-2 发布契约、观测面 | 倾向 A（即时传播；整链取消已需逆边遍历，复用同遍历零额外成本） |
