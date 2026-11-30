# Navigation 叶子详设：NV-7 模块生命周期、观测与服务注入挂载（module_lifecycle）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[navigation_module_detailed_design.md](../navigation_module_detailed_design.md) v2.1 §2.1/§2.5/§4.1/§4.2（无帧钩子口径）/§4.4/§5（关停行）/§1.3（服务注入注记）/§8（合规核账点）· 拆分：[split_L1.md](split_L1.md) §3 NV-7 行（Init/Shutdown 唯一入口与服务接口注入挂载点）
> 宪法锚点：THR-R01/R08/R09 · MEM-R01/R05 · DEP-R11 · DEP-R01 · MemTag v1.2（Tag=Navigation，NV-ARB-2=C）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈200 行（**≤500 达标，零豁免**）

## 内化决议清单（工单包⑰，归档 [docs/arbitration_records/MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)，2026-11-29）

| 决议 | 落定值 | 本叶承接点 |
|---|---|---|
| **NV-ARB-1=A** | **App→Navigation 边维持未登记（终态），App 消费面（Init/烘焙/查询）以服务接口注入承接（G-ARB-20261128-1 推荐方案 B 承载）——工单结项，不再提请边登记** | **接口对象构造与注入挂载唯一落位叶**：Init 成功进入服务态后构造服务接口对象并交付装配系统注入承接；App/装配持抽象接口指针调用，本模块对 App 零反向感知；全叶零静态直调表述 |
| NV-ARB-2=C | MemTag=Navigation（Core §2.3 v1.2，宪法 v1.5） | **MemTag 合规扫描核账锚点（split_L1 §2）**：模块分配全量记 Tag=Navigation，以"仅 Tag=Navigation"在本叶观测面核账；分配点全量清单 = 核账锚点①~④（NV-3 copyBuffer/tileBuffer、NV-2 baked+表预分配+常驻记账、NV-5 空间索引、NV-6 Arena 不记账） |
| NV-ARB-3=A | v1 自研，零第三方依赖 | 禁止清单封口：第三方导航库零引用 |
| NV-ARB-4=①A | 轮询拉取主通道（GetBuildState 同步点轮询，NV-3 唯一落位），零 Event ABI 触碰终态 | 本叶零事件发布原语；§4.2 无帧钩子口径落位（每帧固定开销 = 0，零被调度 System） |
| 撞号收口 | 0x0002_0005 登记序 Audio 在先（AU-ARB-3）；navigation 子格式编号顺延勘误，changelog 收口规则落账（NV-ARB-8 承接） | 本叶无 blob 面；登记回填工单（NV-ARB-6/8）在本叶"不做"清单显式封口 |
| 0x0011 段含 0009 | 0001~0009 全集已落定（三处同步） | 本叶为 NavStats.pathNotFoundCount 汇集宿主（NV-6 上报 → 本叶原子槽 → NavStats） |
| NavGenerationSlot | 模块自持原子代际槽 | 关停期逐项 Unregister 代际递增经 NV-2 执行（本叶编排、不直触槽结构） |
| BuildRecord+Queued | 自持排队（Core JobSystem 无限流原语，零虚构设施） | 关停编排调用 NV-3 排空/取消原语（DrainQueue/CancelInflightAll）；零虚构 Core 限流设施表述 |
| 零文件 IO | R2 勘误口径 | 本叶零文件 IO 原语、无自有持久化队列排空项（导出落盘归上层工具链） |
| 代际校验解析结构 | NavGenerationSlot（[Game] 写 / [Any] 读，THR-R03） | 关停序中 Unregister 逐项代际递增（写侧执行点 = NV-2） |

---

## 1. 模块定位与边界

### 1.1 单一职责

Init/Shutdown **唯一入口编排**、服务接口对象构造与注入挂载（NV-1=A 方案 A 承载落位）、NavStats 观测汇集、Profiler Zone 登记与 MemTag 核账、关停 THR-R09 导航段编排（Queued 排空 → 在飞取消有界等待 → 逐项 Unregister → 释放 → 分配器自检配合）。

### 1.2 做什么 / 不做什么

- **做**：
  - Init：配置校验入口调 NV-1 规则（失败 → Result 失败，不进入服务态）→ 实例表/句柄表/烘焙槽表预分配（NV-2 StoreInit / NV-3 槽表 + Queued 队列初始化）→ 进入服务态 → **构造服务接口对象交付装配系统注入承接**（NV-1 接口锚点聚合转发 NV-2~NV-6 面）——预算 <50ms、零外部资源加载（网格实例全部经注册路径进入）；
  - Shutdown：停产帧排空队列（NV-3 DrainQueue，纯出队零 Job 开销）→ 在飞烘焙有界超时取消（NV-3 CancelInflightAll，超时项标记 Cancelled 不阻塞关停）→ 逐项 Unregister（NV-2，NavGenerationSlot 代际递增）→ baked/缓冲全释放 → MemTag 逐项残留统计配合 Core §4.3 分配器自检；
  - QueryNavStats 汇集（instanceCount/residentBytes/activeBuilds/totalBakes/lastBakeMs——经 NV-2/NV-3 计数面拉取汇集；pathNotFoundCount 宿主 = 本叶观测面原子槽，NV-6 上报）；
  - Zone 登记与守卫裁剪口径落实（烘焙 Job Zone / FindPath Zone 超阈值采样式——**Profiler 符号仅本叶出现**，观测面收敛；PROF_GUARDED 覆盖全部调用点审计）；
  - 合规核账锚点（零 Scene/实体符号、零文件 IO、MemTag 全量归属、零虚构 Core 设施扫描的核账落点）。
- **不做**：任何几何算法/存储/编排本体（全部调 NV-1~NV-6 面）、Init/Shutdown 之外的帧钩子（详设 §4.2：无内建每帧帧钩子，每帧固定开销 = 0，零被调度 System——无 ECS 注册面）、查询/烘焙的降级策略决策（上层域）、Asset 登记回填（NV-ARB-6/8 工单）、烘焙轮询面（归 NV-3）、实例表/槽表结构本体（归 NV-2/NV-3）。

### 1.3 允许依赖

- 层内：NV-1（NavConfig/服务接口抽象/服务态判定）、NV-2（Unregister/记账读取）、NV-3（队列排空/取消/在飞等待原语）、NV-6（计数拉取——观测面约定）；
- 模块级：Core（分配器自检联动 §4.3、原子原语）、**Profiler（显式允许观测边——Zone/打点调用，三处权威源在位：01 §3.1 / global_deps.md / engine_rules.yaml）**；
- Math 几何算法符号零引用（生命周期面零几何计算）。

### 1.4 禁止依赖 / 禁止调用清单

- NV-4/NV-5 内部符号（烘焙算法细节对生命周期不透明）；
- Scene/Renderer/ECS 一切符号（DEP-R11 宪法字面禁令 + banned_edges——零被调度 System，无 ECS 注册面）；RAHI/Physics/Animation/Audio/UI/Network/Input/Localization/Streaming/Editor（无边即禁全集）；
- **App/装配内部符号**（注入为单向接口对象交付：App 持抽象指针调用 Navigation，Navigation 对 App 零反向感知、零静态直调边——NV-1=A 方案 A 终态，App→Navigation 维持未登记）；
- 文件 IO 原语（零文件 IO）；第三方导航库（NV-ARB-3=A）；事件发布原语（NV-ARB-4=①A 零事件面终态）；
- 直接 new/delete（MEM-R01；本叶 Init 预分配经 NV-2/NV-3 面，记账 Tag=Navigation）。

---

## 2. 对外公开 API 契约

> 本叶为模块生命周期编排面（对外签名 Init/Shutdown/QueryNavStats 的**执行面**——签名唯一定义点在 NV-1 服务接口锚点/顶层详设 §2.1/§2.5）。服务接口对象交付形态为本叶独有产出。

### 2.1 生命周期编排（对外签名载体实现）

```
fn ModuleInit(NavConfig cfg) -> Result<void>
                                          // [Game]；对外 Init 载体实现：①NV-1 ValidateNavConfig
                                          //  （失败 → Result 失败，不进入服务态）→ ②NV-2 StoreInit +
                                          //  NV-3 槽表/队列初始化（一次性预分配，Tag=Navigation）→
                                          //  ③进入服务态 → ④构造服务接口对象交付装配系统注入
                                          //  承接（NV-1=A 方案 A 承载形态）——预算 <50ms，零外部
                                          //  资源加载
fn ModuleShutdown()                       // [Game]；THR-R09 导航段编排（§4.4 时序）；幂等
                                          //  （未服务态调用 = 零操作返回）
fn CollectStats() -> NavStats             // [Any]；对外 QueryNavStats 载体实现：经 NV-2
                                          //  ReadResidentBytes / NV-3 ReadActiveBuilds/ReadLastBakeMs
                                          //  拉取汇集（原子读，零锁零分配；pathNotFoundCount =
                                          //  本叶观测面原子槽宿主读取）
```

### 2.2 服务接口对象与挂载（NV-1=A 方案 A 承载面）

```
fn CreateServiceObject() -> INavService&
                                          // [Game]（Init 服务态内）；以 NV-1 接口抽象为唯一实现
                                          //  锚点构造服务对象（聚合转发 NV-2~NV-6 执行面）；
                                          //  交付装配系统注入承接——App/装配持抽象指针调用，
                                          //  Navigation 对 App 零反向感知；返回引用生命周期 =
                                          //  服务态存续期（Shutdown 后指针失效——失效表达见 §5）
fn RegisterBakeZones()                    // [Game]（Init 内）；烘焙 Job Zone（体素化/合并分段）+
                                          //  FindPath Zone（超阈值采样式）登记——打点宏形态遵从
                                          //  Profiler v1.2 守卫口径（PROF_GUARDED 覆盖全部调用点）
fn ReportNotFoundCount()                  // [Any]；NV-6 观测面约定上报入口（原子递增，零锁）——
                                          //  NV-6 §2.2 缝的本侧宿主（pathNotFoundCount 源）
```

- **线程约束**：逐 API 已标注——ModuleInit/ModuleShutdown/CreateServiceObject/RegisterBakeZones [Game]（生命周期主控）；CollectStats/ReportNotFoundCount [Any]（原子读/原子递增，零锁零分配）；跨线程调用未标注接口走消息队列（THR-R01）；关停有界超时（THR-R08/R09）。
- **ABI 稳定标记**：Init/Shutdown/QueryNavStats 签名语义、NavStats 字段（v1-evolving 只增）、服务对象生命周期语义（服务态存续期）= 按顶层详设档位（frozen/evolving 各归其位）；本叶内部编排细节/Zone 登记清单/统计槽布局 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
ModuleState { 服务态标志（原子 u8——Init/Shutdown [Game] 翻转，CollectStats [Any] 读，
               THR-R03）; notFoundCounter（原子 u32——NV-6 上报宿主，pathNotFoundCount 源）;
              serviceObject（服务接口对象——聚合转发 NV-2~NV-6，无自有数据状态）;
              bakeZoneIds / pathZoneId（Zone 登记句柄） }
```

- **所有权**：ModuleState 归本叶；实例表/句柄表/烘焙槽表/Queued 队列结构归 NV-2/NV-3（本叶 Init 仅编排其预分配、不持有结构本体）；baked/缓冲归 NV-2/NV-3 宿主面；
- **生命周期**：ModuleInit（校验 → 预分配 → 服务态置位 → Zone 登记 → 服务对象构造交付）→ 服务态存续（零每帧动作）→ ModuleShutdown（排空 → 取消 → 注销 → 释放 → 自检 → 服务态清零，服务对象失效）；
- **指针/引用约束**：
  - 服务接口对象引用生命周期 = 服务态存续期；Shutdown 后持旧引用调用 = 面外表达（§5 降级行：原子服务态检查守卫——NotReady 语义返回，不崩溃）；
  - 禁止持有 NV-2/NV-3 内部结构指针（编排仅经其公开缝调用）；
  - 禁止持有 Entity/场景对象/App 对象引用任何形态（DEP-R11 + NV-1=A 零反向感知）；
  - MemTag 核账锚点职责：模块全部分配面（核账锚点①~④）仅 Tag=Navigation，本叶为合规扫描核账落点（split_L1 §2 口径）。

---

## 4. 关键时序流程

### 4.1 初始化

```
App（装配，服务注入通道；NV-1=A 方案 A 落定——服务注入为落定主通道）
  → ModuleInit(NavConfig)
    ├─ NV-1 ValidateNavConfig（失败 → Result 失败，不进入服务态）
    ├─ NV-2 StoreInit + NV-3 槽表/Queued 队列初始化（一次性预分配，Tag=Navigation）
    ├─ RegisterBakeZones（Zone 登记，PROF_GUARDED 守卫口径）
    ├─ 服务态置位 → CreateServiceObject 交付装配系统注入承接
    └─ 返回 Result<void>；预算 <50ms；零外部资源加载
```

### 4.2 每帧更新

```
本模块无内建每帧帧钩子、无被调度 System（无 ECS 边）——每帧固定开销 = 0。
上层调用点驱动：①游戏逻辑帧内查询（NV-6 面）；②同步点轮询 GetBuildState（NV-3 面，
  NV-4①方案 A 轮询主通道）感知烘焙完成 → TakeBuildResult 发布。
本叶零每帧动作（CollectStats 为按需拉取，非帧钩子）。
```

### 4.3 异步

- 本叶零异步面（烘焙 Job 提交/轮询面全归 NV-3；本叶仅在 Init/Shutdown 时点编排 NV-3 原语）。

### 4.4 关停（THR-R09 导航段）

```
[Game] ModuleShutdown
  → 停产帧：NV-3 DrainQueue（模块自持 Queued 队列排空——纯出队，零 Job 开销）
  → NV-3 CancelInflightAll（在飞烘焙取消/等待，有界超时——Core Job 撤销口径；
    超时项标记 Cancelled 不阻塞关停，THR-R08/R09）
  → NV-2 逐项 UnregisterNavMesh（NavGenerationSlot 代际递增）
  → baked/缓冲全部释放 → 分配器自检配合（MemTag 逐项残留统计，Core §4.3 联动——
    Tag=Navigation 全量核账）
  → Zone 注销 + 服务态清零（服务对象失效）→ 返回
（无 GPU 资源、无 IO 线程、无自有持久化队列排空项——导出落盘面归上层工具链，零文件 IO；
  本模块仅有的自持排队面 = 烘焙 Queued 队列，已于停产帧首步排空）
```

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| NavConfig 校验失败 | ModuleInit → Result 失败，不进入服务态（服务对象不构造、不交付） | 启动期失败，配置修复归上层；无降级 |
| 预分配失败（NV-2/NV-3 OOM） | ModuleInit → 通用段 OutOfMemory；已分配部分回滚释放（Tag=Navigation 核账清零） | 不进入半服务态（服务态原子置位在预分配成功后） |
| 关停期烘焙未完成 | NV-3 DrainQueue（纯出队）+ CancelInflightAll（有界超时 → Cancelled） | 关停不阻塞（THR-R08/R09）；无残留缓冲 |
| 关停期实例未清空（上层漏注销） | ModuleShutdown 逐项 Unregister 编排兜底（强制注销路径） | 全量释放 + 分配器自检零残留断言 |
| Shutdown 后持旧服务对象引用调用 | 原子服务态检查守卫 → NotReady 语义返回（零崩溃） | 未定义面收敛为显式失效表达 |
| CollectStats 部分数据源未就绪 | 各计数面原子读零阻塞——返回当前快照（弱一致语义登记） | 观测面弱一致可接受（非控制流依赖） |
| 稳态堆分配 >0（统计路径） | CollectStats 零分配实现（值拷贝返回，MEM-R05） | 分配探针回归项；豁免须仲裁（ARB-D02） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| ModuleInit | <50ms（预分配主导），零外部资源加载 | 顶层详设 §4.1 |
| ModuleShutdown | 有界（排空 + 超时上限钳位；不随实例数线性失控——取消有界超时封顶） | THR-R08/R09 关停不阻塞口径 |
| CollectStats | O(1)，≤1µs，零分配（原子读汇集） | [Any] 按需拉取，非帧钩子 |
| ReportNotFoundCount | 原子递增 ≤10ns | NV-6 上报热缝（0009 触发频次路径） |
| Zone 打点开销 | ≤100ns/Zone（对齐 06 §3 与 Profiler §6）；PROF_GUARDED 守卫覆盖全部调用点 | Navigation→Profiler 显式观测边（符号收敛本叶） |
| 本叶常驻内存 | ModuleState + 服务对象（KB 级，Tag=Navigation） | 表/槽/缓冲宿主归 NV-2/NV-3 |

- **热点**：ReportNotFoundCount（0009 高频触发路径）、CollectStats（观测拉取）；
- **复杂度**：全部编排 O(实例数) 以内，零嵌套同步原语；
- **压测指标**：Init 预算回归（<50ms）；关停全链零残留（MemTag 速率表收口断言——30 分钟长跑 + 关停后 Tag=Navigation 残留 = 0）；Init/Shutdown 与并发查询/轮询竞态 TSAN 干净；Zone 调用点总数审计（守卫覆盖完整性）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（生命周期/观测面：零 IO、零序列化——零文件 IO 勘误口径；关停无自有持久化队列排空项）；
- 关联登记：NavMeshData 资源形态 + .knav 子格式登记 + 迁移器归 NV-ARB-8（Asset 侧批处理，本叶不自行回填）；0x0011 段批处理回填归 NV-ARB-6（Core §2.2 + engine_rules.yaml）；撞号收口口径逐叶引用（0x0002_0005 登记序 Audio 在先，navigation 子格式编号顺延勘误，changelog 收口规则落账——本叶不预设编号）；
- 观测数据（NavStats）为纯内存快照，无落盘路径。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Init 全链（校验 → 预分配 → 服务态 → 服务对象交付）；服务对象聚合转发正确性（注入后经接口调用烘焙/查询面行为等价于直调执行面）；CollectStats 各字段与数据源对账；关停全链时序（排空 → 取消 → 注销 → 释放 → 自检） |
| 边界 | 未服务态 ModuleShutdown 幂等（零操作）；空实例集关停（零注销路径）；notFoundCounter 溢出回绕语义（u32 计数饱和/回绕策略断言）；服务态边界（Init 中途失败 → 服务态未置位 → 服务对象未交付） |
| 异常 | 校验失败 → 不进入服务态 + 无预分配残留；预分配 OOM → 回滚零泄漏（Tag=Navigation 残留 = 0）；关停期在飞烘焙 → 有界超时 Cancelled 不阻塞；关停期上层漏注销实例 → 编排兜底全量释放 |
| 并发 | CollectStats/ReportNotFoundCount [Any] 与 ModuleInit/Shutdown [Game] 竞态（服务态原子标志 THR-R03 契约验证）；关停与并发查询/轮询竞态 TSAN 干净；ReportNotFoundCount 多线程并发递增一致性 |
| 性能 | Init <50ms 回归；关停有界性（超时钳位断言）；CollectStats ≤1µs 零分配探针；关停后 MemTag Tag=Navigation 残留 = 0 断言 |
| 合规 | **零 Scene/实体符号扫描**（DEP-R11 宪法字面禁令核账落点）；零 App/装配内部符号（NV-1=A 零反向感知 + 零静态直调边证明）；零文件 IO 符号；零事件发布原语（NV-ARB-4=①A 终态）；**零虚构 Core 设施扫描**（无限流器/代际管理器/IO 设施类"经 Core XXX"表述 = 0）；**MemTag 全量归属核账**（核账锚点①~④全量仅 Tag=Navigation——split_L1 §2 口径核账落点）；Profiler 调用点经 PROF_GUARDED 守卫且总数审计（观测边内、符号收敛本叶）；零 NV-4/NV-5 符号（烘焙算法细节不透明性）；零 Math 几何算法符号；零被调度 System/帧钩子（无 ECS 注册面证明） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

> 以下均为本叶 internal 面（不触碰模块边界、DAG 边集、冻结签名与宪法禁边），可判定倾向；涉及冻结面/宪法触碰的候选不预设结论。

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NV-LCY-1 | notFoundCounter 实现：单原子 u32（当前） vs per-core 分片计数求和 | A=单原子（实现最简，10ns 递增在 0009 触发频次下无争用风险）；B=分片（高频争用缓解，统计需求和） | ReportNotFoundCount 热缝、CollectStats 汇集 | 倾向 A（0009 为合法领域结果非每帧高频，B 无实证动机） |
| NV-LCY-2 | 服务对象失效表达：原子服务态守卫返回 NotReady 语义（当前） vs 置空指针 + 上层判空 | A=守卫返回（面外调用收敛为显式语义，零崩溃）；B=置空（依赖上层判空纪律，弱保证） | Shutdown 后调用安全面、上层使用模式 | 倾向 A |
| NV-LCY-3 | Zone 登记时机：Init 一次性登记（当前） vs 首次触发时惰性登记 | A=一次性（Init 预算内吸收，稳态零登记开销）；B=惰性（Init 更快，但首触发路径带登记开销） | Init 预算（<50ms）、首帧打点完整性 | 倾向 A（预算余量充足，稳态路径纯净） |
| NV-LCY-4 | CollectStats 弱一致快照：直接原子读拼装（当前） vs 服务态内一致性栅栏 | A=直接拼装（观测面弱一致登记，零额外同步）；B=栅栏（强一致快照，引入 [Any] 读路径同步原语） | 观测语义、查询路径纯净性（MEM-R05 零锁） | 倾向 A（观测非控制流依赖，弱一致语义已在 §5 登记为契约面） |
| NV-LCY-5 | 合规核账实现形态：编译期静态断言 + 扫描脚本核账（当前口径） vs 运行时注册表自检 | A=静态断言 + 脚本（零运行时开销，§8 合规扫描项承接）；B=运行时注册表（动态可查，但引入常驻结构） | MemTag 全量归属核账、零虚构设施扫描落点 | 倾向 A（核账为构建/回归期义务，运行时零负担） |
