# Streaming 叶子详设：ST-1 契约面（contract）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[streaming_module_detailed_design.md](../streaming_module_detailed_design.md) v1.2 §2 全部（2.1~2.7）/ §2.6 错误码段子表 / §3.1（SlotGeneration 语义声明）· 拆分唯一权威：[split_L1.md](split_L1.md) §3 ST1 行
> 决议归档：[MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)（工单包⑲：ST-1=A / ST-2=C / ST-3=A / ST-4=A / ST-8=A 已结项）
> 依赖权威：[global_deps.md](../global_deps.md) v1.4 第 25 行 `streaming: [core, asset, profiler]` · [01_modules_dag.md](../01_modules_dag.md) §3.1 · rules/engine_rules.yaml dag_edges Streaming 行 `{from: Streaming, to: [Core, Asset, Profiler]}`——三处一致；缺边/冲突→登记 §9 工单，不自行回填
> 宪法锚点：API-R01/R02/R03 · MEM-R01/R04 · THR-R01 · DEP-R01/R02 · 01 §5.1 规则 4（行为边界）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈180 行（类型声明 ~110 + 错误码表 ~30 + 线程标注与档位注记 ~40；**≤500 达标，零豁免**——如精细产出超限，登记 §9 工单交 engine-architecture-guardian，不自行切割）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责

Streaming 对外契约类型与错误码段的**唯一权威定义点**——v1-frozen POD 布局、v1-evolving 字段集、0x0013 段子表、逐签名线程标注（THR-R01）、SlotGeneration 语义声明、MemTag=Streaming 记账归属声明（ST-2=C 落定值引注）。纯类型面，零逻辑，模块级独立契约头（对标 app_runtime_state.h 先例），防头文件环。

### 1.2 做什么 / 不做什么

- **做**：
  - 契约类型声明：StreamPriority / StreamIntent / StreamRequestDesc / StreamBatchHandle / StreamItemState / BatchProgress / StreamConfig / StreamTickDesc / StreamTickResult / StreamStats / ResidencyPolicy——ABI 档位逐组标注（§2.7 总表口径：StreamPriority/StreamIntent/StreamItemState/BatchProgress POD 布局、StreamBatchHandle 语义、0x0013 段编号 = v1-frozen；StreamConfig/StreamTickDesc/StreamTickResult/StreamStats/ResidencyPolicy 字段 = v1-evolving 只增，API-R03）；
  - 0x0013_0001~0005 段子表枚举声明（撞号收口规则登记见 §2.2）；
  - 全公共签名线程标注声明（[Game]/[Any]，THR-R01 唯一声明点，§2.3 总表——实现落位叶按本表承接，零自造标注）；
  - MemTag=Streaming 记账归属声明（ST-2=C 落定值引注，权威枚举 = Core §2.3 v1.2 二十值，既有 11 值零改动）；
  - SlotGeneration 语义声明（单写多读原子代际槽语义；**结构实现归 ST-3**，本叶零结构信息）。
- **不做**：任何实现逻辑；任何跨模块调用（含 Asset/Profiler）；任何分配动作（MEM-R01——纯头文件叶，零 .cpp 逻辑单元）；类型化 `AssetHandle<T>` 声明（ST-4=A 回执形态 = 类型擦除票据 ErasedLoadHandle 族，类型化句柄零进入本模块数据模型）；LoadState 枚举再声明（真值源唯一性——Asset 详设 §2.1）。

### 1.3 允许依赖

- 模块内：**无层内出边**（被全部 7 叶消费的纯被依赖叶）；
- 模块级：**Core**（Handle/Result/ErrorCode 通用段/MemTag 语义——契约级复用，MEM-R04/API-R02 公共头口径）；依赖面以三处权威源为准（见文头），零 Scene/Math/RAHI/ECS/Renderer 等任何其他模块符号。

### 1.4 禁止依赖 / 禁止调用清单

- Asset/Profiler 及一切其他模块符号（含 Asset FailureInfo/LoadState/AssetHandle<T>——FailureInfo 结构对齐引用以语义注记表达，零 include Asset 面）；
- 类型化 `AssetHandle<T>`（ST-4=A 回执形态 = 类型擦除票据）；任何渲染/动画/场景派生状态符号（RenderView/Camera/Frustum/AnimationClip/Skeleton/姿态/播放状态——01 §5.1 规则 4，§8 含符号扫描）；
- 任何函数体实现（含 inline 复杂逻辑）；直接 new/delete（MEM-R01）；线程/Job 符号（THR-R06，ST-3=A）；事件发布面（RegisterEvent/Publish 调用点 = 0，ST-8=A）。

---

## 2. 对外公开 API 契约

> 本叶为**声明叶**：全部签名实现落位各叶（§2.3 总表），本叶唯一定义类型/错误码/线程标注/记账归属。零实现代码。

### 2.1 契约类型声明（ABI 档位逐组标注）

```
type StreamPriority {                // v1-frozen POD 布局；值语义权重，上层提供
                                     //  （01 §5.1 规则 4 合规面：纯数值 POD，零场景/
                                     //  渲染/动画派生字段——结构证明见 §8）
  u8  band;                          // 优先级带（0 最高；带序先于权重）
  f32 weight;                        // 带内权重（≥0；NaN/负值 → 0x0013_0001）
  u64 deadlineFrame;                 // 期望完成帧（0 = 无 deadline；aging 提权归 ST-4 internal）
}

enum StreamIntent : u8 { Load, Warmup, Release }   // v1-frozen；意图三态映射 Asset 既有契约面

type StreamRequestDesc {             // v1-frozen POD 布局
  Guid guid;                         // ASSET-R01：资源一律 Guid 引用（零路径/文件名引用面）
  StreamIntent intent;
  StreamPriority priority;
}

type StreamBatchHandle = Handle<StreamBatch>   // v1-frozen 语义；复用 Core 句柄语义（MEM-R04
                                               //  代际校验；Owner=Streaming 请求表；代际解析
                                               //  结构 = 模块自持 SlotGeneration，ST-3 落位）

enum StreamItemState : u8 { Queued, Dispatched, Completed, Failed, Cancelled }   // v1-frozen

type BatchProgress {                 // v1-frozen POD 布局；计数原子发布（THR-R03）
  u32 total; u32 completed; u32 failed; u32 cancelled; u32 queued; u32 dispatched;
}

type StreamConfig {                  // v1-evolving 字段集（只增，API-R03）；v1 初值面如下；
                                     //  满容量预算基准 = queueCapacity 4096 + maxInFlight 64
                                     //  = 4160 条目；1 万队列条目场景须 capacity≥16384
                                     //  显式调容（顶层 §6 配置覆盖声明，P2-2/R2 口径）
  u32 queueCapacity;                 // 默认 4096；超限整批拒绝 → 0x0013_0002
  u32 maxInFlight;                   // 默认 64
  u32 dispatchPerTick;               // 默认 8；ResidencyPolicy 可覆盖
  u32 agingWindowFrames;             // 默认 600 帧（aging 实现归 ST-4 internal）
}

type StreamTickDesc  { u64 frameIndex }                                       // v1-evolving（只增）
type StreamTickResult{ u32 dispatchedThisTick; u32 releasedThisTick }         // v1-evolving（只增）

type StreamStats {                   // v1-evolving（只增）；原子发布（THR-R03）
  u32 queueDepth; u32 inFlight; u64 dispatchedTotal; u64 completedTotal;
  u64 failedTotal; u64 cancelledTotal; u32 starvationCount; f64 lastTickMs;
}

type ResidencyPolicy {               // v1-evolving（只增）；完整语义见 ST-6 详设
  u32 dispatchPerTick;               // 每帧派发预算覆盖（缺省语义与 0 值合法性裁定见 ST-6 §9）
  bool completeAsPinned;             // 派发时映射 Asset LoadFlags Pinned（映射在派发调用点 [Game]）
  bool releaseOnCancel;              // Dispatched 态取消提交 Unload 意图（默认 true，仅临时态）
}
```

### 2.2 0x0013 错误码段子表（撞号收口规则登记）

```
0x0013_0001 RequestInvalid        （请求非法：Guid::Null / weight<0 或 NaN / 空批次 / 意图与参数矛盾）
0x0013_0002 QueueCapacityExceeded （队列余量不足整批拒绝——不静默丢弃、不部分接受）
0x0013_0003 AlreadyFinished       （对终态批次的 Cancel/UpdatePriority——幂等回执，不告警）
0x0013_0004 BatchHandleInvalid    （句柄代际失效——查询面返回全零进度不告警；生命周期管理面返回本码）
0x0013_0005 PolicyInvalid         （驻留策略参数非法）
InvalidParam/Busy/OutOfMemory 等通用错误复用 Core 通用段 0x0001，不经此表。
```

- **撞号收口规则登记**：0x000B~0x0012 已按登记序被同批八模块主张，本段按"**下一可用顺延号 0x0013**"申请，**不预设超出该号的任何编号**；分段权威登记位置 = Core 详设 §2.2 错误码分段登记表（Core §7 为 schemaId 持久化格式登记表，勿混引）；批处理回填（Core §2.2 + engine_rules.yaml error_segments 节，动词统一"新建"）= 顶层 §9 **ST-ARB-5 文档维护工单**维持，本叶零自行回填。

### 2.3 全模块公共签名线程标注总表（THR-R01 唯一声明点）

| 公共签名 | 线程标注 | ABI 档位 | 实现落位叶 |
|---|---|---|---|
| Init(StreamConfig) → Result<void> | [Game] | v1-frozen | ST-2（预分配经 ST-3） |
| Shutdown() | [Game]（THR-R09 streaming 段） | v1-frozen | ST-2（编排归 ST-8） |
| Submit(span<const StreamRequestDesc>) → Result<StreamBatchHandle> | [Game] | v1-frozen | ST-2（登记归 ST-3） |
| GetBatchState(StreamBatchHandle) → BatchProgress | [Any]（THR-R03） | v1-frozen | ST-2（数据归 ST-3） |
| GetItemFailure(StreamBatchHandle, u32) → Result<FailureInfo> | [Any]（THR-R03） | v1-frozen | ST-2（透传 Asset GetFailure） |
| Update(StreamTickDesc) → StreamTickResult | [Game]（每帧唯一调度入口；零阻塞 THR-R08） | v1-frozen | ST-2 转发 → ST-8 编排 |
| UpdatePriority(StreamBatchHandle, StreamPriority) → ErrorCode | [Game]（调用即登记，结算点生效） | v1-frozen | ST-2 登记 → ST-8 结算 |
| Cancel(StreamBatchHandle) → ErrorCode | [Game]（同上） | v1-frozen | ST-2 登记 → ST-8 结算 |
| SetResidencyPolicy(ResidencyPolicy) → ErrorCode | [Game] | v1-evolving | ST-2 转发 → ST-6 校验落库 |
| QueryStreamStats() → StreamStats | [Any]（THR-R03） | v1-evolving | ST-7 供数 → ST-2 转发 |

**总则**：初始化/关停/提交/每帧调度/优先级与取消/驻留策略 = [Game]（全部调度面单写者）；查询/统计 = [Any]（原子发布只读面，THR-R03 可见性契约）；**无 [IO]/[Worker] 标注面**——零自有 IO、零 Job 提交（ST-3=A 零专属线程落定终态）。跨线程调用未标注接口需走消息队列（THR-R01）。

### 2.4 MemTag=Streaming 记账归属声明（ST-2=C 引注）

- ST-2 已决议 = 方案 C（新增 Tag=Streaming，2026-11-29，归档 MODULE-BATCH-ARB11-19）；MemTag 权威定义 = **Core §2.3 v1.2 二十值枚举**（既有 11 值零改动，本模块零触碰冻结面）；
- 记账归属：请求表/池空闲链/结算记账**全量 Tag=Streaming**（落位叶 = ST-3）；契约面在此唯一声明归属，各实现叶零自造 Tag、零借 Tag=Temp/Asset 表述。

### 2.5 SlotGeneration 语义声明（结构归 ST-3）

- 语义：StreamBatchHandle 代际校验解析结构为**模块自持原子代际槽**——写侧 = [Game] 唯一执行点（Submit 落代际 / 批次终结回收递增 epoch）；读侧 = [Any] 句柄携带 epoch 与槽内 epoch 无锁比对；
- **非既成 Core 设施**（Core Handle 语义仅契约级复用 MEM-R04；"经 Core 代际管理器"类表述 = 0，PF-ARB-lessons 教训③）；结构布局与实现零在本叶出现（归 ST-3 §3.1）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- 本叶**零运行时数据**：全部契约类型为值语义 POD/枚举，零分配、零所有权、零生命周期；请求台账结构（StreamRequestStore/BatchRecord/ItemRecord/SlotGeneration）唯一落位 ST-3，本叶零字段级声明；
- 指针/引用约束：契约类型零指针字段、零跨帧缓存指针语义（顶层 §3.1 禁止持有清单同源：Asset 内部 Record/cpuBlob 指针、渲染/动画/场景状态对象引用、跨帧缓存的 TickDesc 内部指针——全部 = 0）；
- Guid 为跨模块合法引用形态（ASSET-R01）；FailureInfo 仅为 GetItemFailure 返回语义注记（结构对齐 Asset §2.2 同名契约，透传不转译）。

---

## 4. 关键时序流程（初始化 / 更新 / 异步 / 销毁）

- **本叶无运行时时序**：纯编译期包含面。四时序的编排落位：初始化 = ST-2（§4.1 顶层口径，晚于 Asset::Init）；每帧五段更新 = ST-8（§4.2）；异步路径零自有面 = ST-4 派发接缝 / ST-5 轮询（§4.3，ST-8=A 轮询主通道）；销毁 = ST-2 触发 ST-8 关停段（§4.4，THR-R09，析构序先于 Asset）；
- **防环声明**：模块级独立契约头，仅被 streaming 层内各叶 include + Core 公共头；零层内反向 include、零跨模块实现头 include（API-R02）。

---

## 5. 异常失败路径、降级策略

- **运行时失败路径 = 0**（纯声明叶，零执行面）；错误码语义的处置路径归各实现叶（0001/0002 → ST-2/ST-3；0003/0004 → ST-3/ST-8；0005 → ST-6；通用段 → Core）；
- 编译期契约违例（include 环、类型化句柄渗入、字段越权）由 §8 静态扫描用例拦截，非运行时降级问题。

---

## 6. 性能预算、复杂度、热点、压测指标

- **运行时开销 = 0**（类型面零执行）；无热点、无压测指标（各实现叶预算见其详设 §6；模块级 Update ≤0.1ms @满容量 4160 条目口径不因契约面劣化）；
- 唯一预算关注：头文件编译期膨胀受控——单一契约头 + 零链式 include（仅 Core 公共头），防编译期依赖扩散（评审关注项，非运行时红线）。

---

## 7. 序列化/持久化规则

- **无自有持久化**：零 schemaId、零迁移器、零版本头（Core §7 登记表不增行）；流式块索引归 Asset 持久化面（顶层 §7 口径）；
- StreamConfig/ResidencyPolicy 为装配期运行时配置（App 装配层提供，无落盘契约）；StreamStats/0x0013 子表为诊断/契约产物，非兼容持久化面。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 全契约类型 POD 大小/对齐静态断言锁定（v1-frozen 组：StreamPriority/StreamIntent/StreamRequestDesc/BatchProgress/StreamItemState/StreamBatchHandle 语义）；0x0013_0001~0005 编号值断言 |
| 边界 | v1-evolving 组（StreamConfig/StreamTickDesc/StreamTickResult/StreamStats/ResidencyPolicy）只增通道演练（新增尾随字段不破坏既有断言）；StreamIntent/StreamItemState 枚举值域断言 |
| 异常 | 违规 include 拦截（Asset/Profiler/任何非 Core 公共头 = 0）；0x0013 超出 0001~0005 的自造编号 = 0（撞号收口） |
| 并发 | 本叶零并发面（纯声明叶）——线程标注总表与各实现叶落位一致性核对（标注漂移 = 0） |
| 合规 | **零渲染/动画状态符号扫描**（01 §5.1 规则 4）：编译单元对 RenderView/Camera/Frustum/AnimationClip/Skeleton/姿态/播放状态类符号引用 = 0，且 StreamPriority/StreamRequestDesc 值语义输入面零场景/渲染/动画派生字段（结构证明）；类型化 `AssetHandle<T>` 符号 = 0（ST-4=A 票据面）；LoadState 枚举再声明 = 0（真值源唯一性）；直接 new/delete = 0（MEM-R01）；零函数体实现扫描；零线程/Job 符号（THR-R06）；零事件发布面（ST-8=A） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| ST-C-R1 | v1-frozen POD 布局锁定形态：自然字段序紧凑布局 + static_assert 大小断言（布局由断言锁定）vs 显式对齐/padding 注记（跨编译器字节级复制性） | A=紧凑布局+大小断言；B=显式对齐注记 | BatchProgress/StreamPriority 跨编译单元布局一致性、ABI 评审 | 倾向 A（单编译器目标、模块内 ABI 面；B 留作跨编译器分发需求出现时演进项） |
| ST-C-R2 | 0x0013 段子表声明形态：逐条具名常量 vs 段内 enum 打包 | A=具名常量（与 Core 通用段引用形态一致）；B=enum 打包（段内列举清晰） | ST-3/ST-6/ST-8 错误码引用形态 | 倾向 A（防枚举截断/隐式转换歧义；不触碰 Core §2.2 分段登记权威面） |
| ST-C-R3 | SlotGeneration 语义声明表达形态：注释级语义声明（当前）vs 独立语义契约小节（前置部分结构信息） | A=注释级语义声明；B=语义契约小节 | ST-3 结构实现、评审可读性 | 倾向 A（零结构信息前置，结构唯一落位 ST-3 §3.1，防双真值源） |
