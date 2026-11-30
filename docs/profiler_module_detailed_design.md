# Profiler 模块详细设计（顶层复合模块）

> 文档版本：v1.3（2026-11-28，⑪~⑲批次决议回填）　评审状态：**R3 修订完成（待 guardian 复核）+ ⑪~⑲批次决议回填完成**（决议归档：[MODULE-BATCH-ARB11-19](arbitration_records/MODULE-BATCH-ARB11-19.md)）
> 上位文档：[03 宪法](03_constitution.md)（DEP-R01/R11、THR-R03/R06、MEM-R01/R05、API-R01/R04）· [01 DAG](01_modules_dag.md)（§3.1 权威边 / §5 禁止边 / §5.1 规则 3）· [06 性能红线](06_performance_redlines.md)（§3 打点/低侵入口径——**本文档是 06 §3 口径的执行载体**）
> 公共类型引用：Result/ErrorCode 分段/CpuTick/FrameTime（[Core](core_module_detailed_design.md) §2.2/§2.6）；Zone 原语 BeginZone/EndZone/ZoneScoped（Core §2.10）；JobSystem（Core §2.7）；事件总线（Core §2.8）；**统一 IO 投递通道（Core §2.9 增补设施，PF-ARB-9 方案②落定上游）**；FileSystem/WriteFileBlocking（Core §2.9，全族 [IO 线程专用]——本模块不直接调用）。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **驳回** | guardian R1 评审：P1×2（① 裁剪安全调用形态仅覆盖 PROF_ZONE/PROF_COUNTER/PROF_FRAME_MARK 三态宏，RegisterZone/SetEnabled/IsEnabled/Init/Shutdown/Query*/Export 等跨模块非宏 API 无裁剪守卫；② 导出落盘通道与 Core §2.9 FileSystem WriteFileBlocking [IO 线程专用] 冲突，Background Job 直接落盘越权）+ P2×5（BeginFrameSample/EndFrameSample 缺 API 契约与 ABI 总表登记 / 关断态预算口径二选一未落档 / 双缓冲读侧尾窗竞态缺结构性依据 / 跨模块 span 生命周期契约缺失 / 12 条观测边缺 Input→Profiler 在途回填注记）+ 建议×1（PF-ARB-1 并入 MemTag 同批 ARB-D06） |
| R2 | 修订完成（待复核） | module-designer R2 逐条核销：**P1-1** 裁剪守卫机制 PROF_GUARDED/PROF_GUARDED_EXPR 落 §2.2，全部跨模块非宏 API 逐个标注裁剪态调用形态（§2.1/§2.2/§2.3/§2.4），§4.1 App 侧 Init 守卫落名，§8 增"非宏 API 裁剪态零符号残留"用例，PF-ARB-3 全空展开备选口径联动留档；**P1-2** 导出落盘通道采纳路线 A 为默认口径（Job 仅格式组装 → Core 租借消息队列 → IO 线程 WriteFileBlocking 落盘，复用 C-ARB-6 先例；B/C 备选留档，B 落定须升级 PF-ARB-9），§2.4/§4.3/§4.4/§5 同步闭环；**P2-1** BeginFrameSample/EndFrameSample 补登 §2.1 与 §2.7（v1-frozen 明示）；**P2-2** 关断态口径落定"单原子读门控全宏展开（<5ns）"，Core 打点缓冲尾部空段降级口径联动 PF-ARB-7③（§2.2②/§5/§6/§8）；**P2-3** 读侧尾窗竞态落定引用计数制（§3.2/§3.5/§8）；**P2-4** budgets 值拷贝登记 + QueryFrameHistory 帧界窗口契约落定（§2.1/§2.3/§3.4/§3.5）；**P2-5** Input→Profiler 在途回填注记落 §1.3/§3.1/§6（回填后 13 条，随 PF-ARB-5）；**建-1** PF-ARB-1 登记第六 Tag 候选并入⑪~⑮五模块同批 ARB-D06；§9 增 PF-ARB-9（备选触发登记）。模块边界、DAG 边集（Profiler→Core 单边）、PF-ARB-1/2 waiting-arbitration 口径未改动 |
| R3 | 修订完成（待复核） | guardian R2 复审 = **驳回**（范围收窄：仅 P1-3/P2-6 两项涉及的导出落盘通道段落；R2 已核销项 P1-1/P2-1~P2-5/建-1 零改动）。**P1-3**：R2 采纳的路线 A 以"C-ARB-6 先例口径复用"为名预设未放行口径，构成**状态偷换**——C-ARB-6 实为相反方向（BATCH2-REF-20261128 L52：UE FAsyncLoadingThread 由资产系统**自建**自有线程 → 支持**资源模块自建 IO 线程**；"Core 统一创建租借"是未获放行的方案 B 语义）；NW-ARB-1 在档先例：C-ARB-6 口径不外溢至非资源模块。**P2-6**："Core 租借消息队列"设施在 Core 契约面**不存在**（Core §2.8 = 事件总线，无消息队列租借；04 线程通道表的 IO→Game 消息队列归 Asset 管线，而 Profiler→Asset 为 banned_edges 禁边不可借用）；THR-R06 allowed_dirs 无 src/profiler/。**R3 核销**：① 撤销路线 A 默认采纳表述（"零 Core 冻结面触碰、默认采纳"作废），删除全部"C-ARB-6 先例口径复用"与"Core 租借消息队列（既成设施）"表述（§1.1/§1.2/§1.3/§2 总则/§2.1/§2.4/§2.6/§2.7/§4.3/§4.4/§5/§7/§9 路线 A 相关表述同步清理）；② PF-ARB-9 重开改写为【待人工仲裁】工单（权衡背景/候选路线①②③/UE 对标缺口/冲突代价与触碰条款按 guardian R2 报告逐条转录，§9）；③ v1 默认表述改写为"导出落盘通道归属待 PF-ARB-9 人工裁决"（默认表述 = 路线②方向但**不构成裁决**），落定前导出能力不进入 M7 基准登记、Profiler 不视为可编码（时点约束登记）；§4.3/§4.4 导出链标注"待 PF-ARB-9 落定"占位（不删除链路设计，标注悬置）；§5 失败表相应行同步；④ §2.4 两段链描述改写（Job 组装段保留——零落盘合规不变；落盘段标注"执笔线程与通道待 PF-ARB-9 裁决"）；⑤ §8 合规断言同步（保留"Background Job 落盘调用零出现"，导出链路压测验收项标注"待 PF-ARB-9 落定后启用"）。模块边界、DAG 边集（Profiler→Core 单边）、PF-ARB-1/2 waiting-arbitration 口径维持不变；§2.2 守卫机制/§3.2 引用计数/§6 预算/P2-1~5 已核销项零改动 |
| R4 | **⑪~⑲批次决议回填** | 2026-11-28 module-designer 执行工单包 ⑪~⑲ 决议回填（决议归档 = MODULE-BATCH-ARB11-19；宪法 v1.5 由并行任务落地——MemTag v1.2 九新 Tag、THR-R06 allowed_dirs 三增补）：**PF-ARB-1 = 方案 A**（MemTag=Profiler，MemTag v1.2 枚举递增落定）；**PF-ARB-2 = 方案 B**（新增专属采样线程 **[Profiler]** 落定——创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/profiler/`；帧末聚合职责移入 [Profiler] 采样线程，**[Game] 帧末 ≤0.1ms 聚合口径同步修订为 [Profiler] 采样线程预算**，关停序联动 §4.4）；**PF-ARB-9 = 方案②**（导出落盘经 **Core 统一 IO 投递通道**落定——Core §2.9 增补设施由 Core 详设回填；组装产物由 [Profiler] 采样线程产出、投递执行归通道载体；**原"不进 M7 基准/不可编码"时点约束移除，改登记为"待 Core 通道回填后解除"注记**）；正文 §1/§2/§3/§4/§5/§6/§7/§8/§9 线程与通道口径同步修订；PF-ARB-3~8 口径零改动 |

---

## 1. 模块定位与边界

### 1.1 单一职责

**低侵入性能观测（采样/计时/统计）**——01 §2 模块清单口径。包含：

1. **CPU Zone 聚合**：接收业务方打点调用（12 条业务→Profiler 显式允许观测边的产生侧，R2 P2-5 注记：Input→Profiler 在途回填后 13 条，见 §1.3），按帧聚合 Zone 耗时/调用次数/计数器，形成帧统计与 Zone 报告（面板数据源）——**聚合执行面已落定 = PF-ARB-2 方案 B：[Profiler] 专属采样线程执行**（[Game] 帧末仅触发移交，§4.2）；
2. **帧级指标统计**：帧界采样、预算引用比对（阈值来自 `engine_rules.yaml perf_budgets` 派生注入，**不硬编码阈值副本**——06 §3）、超预警线事件发布；
3. **观测面管理**：per-thread 无锁收集、双缓冲快照、有限帧历史环形（默认 600 帧 = 10s@60fps，有界）、数据消费查询面；
4. **Profile 导出**：显式触发的离线分析格式组装与落盘（§7；**已落定 = PF-ARB-9 方案②：组装产物由 [Profiler] 采样线程产出，落盘投递经 Core §2.9 统一 IO 投递通道**，§2.4/§4.3）。

**06 §3 口径逐条对齐表**（执行载体声明）：

| 06 §3 条目 | Profiler 承载点 |
|---|---|
| CPU 打点：Nesting Zone（开销 <100ns），关键路径强制埋点 | Zone 原语设施归 Core §2.10（§1.4 划界）；聚合/统计归本模块；打点 API 宏面（§2.2）为业务埋点的统一入口形态 |
| GPU 打点：RAHI 时间戳按 Pass 输出 | **不做**（RAHI stats 叶已有观测面，§1.2）；本模块消费面预留 Pass 耗时字段承接位（v1-evolving） |
| 内存：MemTag 实时表 + 分配速率曲线 | MemTag 实时表归 Core 分配器（Core §2.3 MemStats）；本模块不重复建账，不做内存聚合面板统一面 |
| 回归门槛：M7 基准采集 | 本模块提供帧统计查询面 = 采集数据源；采集脚本与回归流程归 CI（非本模块职责） |
| 预算表驱动：当前值从打点系统读取，禁止硬编码阈值副本 | §2.3 查询面 = 读取点；预算引用经 Init 注入（§2.1），比对只产预警事件，**不执行红线升级流程**（宪法第 8 章流程归 CI/构建系统） |

### 1.2 明确不做什么（边界裁剪）

- **不做 Zone 原语设施本身**：BeginZone/EndZone 基础设施归 Core §2.10（业务→Core 边承载）——划界结论见 §1.4，本模块只做设施之上的聚合/统计/导出/观测面管理；
- **不做调试 UI 面板绘制**（人工约束 8）：性能面板绘制归 Editor（ImGui，DEP-R07 面）；本模块只提供查询面数据源，不含任何绘制语义；
- **不做 GPU profiling 深度方案选型落地**：GPU 时间戳查询/Pass 耗时观测面归 RAHI stats 叶（人工约束 8）；本模块 v1 不消费 RAHI 数据（RAHI→Profiler 是 RAHI 上报打点的产生侧边，方向不反转）；
- **不做遥测上报后端/网络发送**（人工约束 8）：导出仅落本地文件；任何 sink 扩展（遥测、实时上报）须人工确认扩权（§9 PF-ARB-8）；
- **不做告警策略决策与红线升级流程**：阈值比对只产预警事件；PERF 红线升级（告警→构建失败→仲裁）归 06 §1/宪法第 8 章流程与 CI；
- **不做内存账本**：MemStats 归 Core 分配器（06 §3）；本模块不镜像、不转存 MemTag 表；
- **不做代码注入/自动插桩/构建期插桩器**：埋点由业务模块在初始化期显式登记（§2.2）；
- **不做历史曲线长期存储**：有限帧环形（有界、淘汰最旧）仅服务导出与短窗趋势；长期曲线归外部采集；
- **不自建第二线程、不直接落盘**：**线程面已落定 = PF-ARB-2 方案 B：自建专属采样线程 [Profiler] 一条**（创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/profiler/`，随宪法 v1.5 并行任务落地）；除 [Profiler] 采样线程外零其他自建线程；落盘不自建 IO 通道——**导出落盘已落定 = PF-ARB-9 方案②：经 Core §2.9 统一 IO 投递通道**（投递执行归通道载体，本模块与 [Profiler] 采样线程零落盘调用，Background Job 落盘调用零出现口径维持）。

### 1.3 依赖上下（对照 DAG，01 §3.1 权威边，禁止增删）

- **本模块依赖**：Core（`Profiler → Core`，**全图唯一权威出边**；经 Core 获得：CpuTick 时钟 §2.6、Zone 原语设施 §2.10、JobSystem §2.7、事件总线 §2.8、分配器与容器 §2.3、Result/错误码 §2.2、**统一 IO 投递通道 §2.9 增补设施**（PF-ARB-9 方案②落定上游——Core 详设 §2.9 增补**已随本批同日回填完成（2026-11-29），时点注记已解除，本通道即编码就绪**，§9 PF-ARB-9 注记））；
- **允许依赖本模块（12 条业务→Profiler 显式允许观测边 + 2 条顶层消费边）**：
  - L1 数据/表现层：`RAHI → Profiler`、`ECS → Profiler`、`Asset → Profiler`、`Renderer → Profiler`；
  - L2 领域层：`Physics → Profiler`、`Animation → Profiler`、`Audio → Profiler`、`UI → Profiler`、`Network → Profiler`、`Navigation → Profiler`；
  - L1 基础服务：`Localization → Profiler`、`Streaming → Profiler`；
  - 顶层消费：`App → Profiler`、`Editor → Profiler`（App/Editor 行，DAG 既有登记）。
  - **R2 P2-5 在途回填注记**：`Input → Profiler` 观测边登记回填在途——IN-ARB-5 路线 A 已由 orchestrator 拍板（回填理由 = 01 §5.1 规则 3 逐条登记政策 + Animation 批次一致性），**回填时点约束：先于 Input 叶子编码**；回填生效后本计数演进为 **13 条**，随 PF-ARB-5 批处理附同步注记（01 §3.1 / global_deps.md / engine_rules.yaml dag_edges 三处同批）。回填生效前机读面暂以 12 条口径运行；Input 调用点已按本文 §2 打点面/守卫面设计，回填无结构影响。本文档不自行改 01 §3.1 边清单（DAG 边集权威面不动）。
  - **语义澄清（DAG 边性质）**：12 条观测边（回填后 13 条）是**业务方调用本模块打点 API 的产生侧边**（业务 include 本模块头、调用 §2.2 打点面与 RegisterZone 登记面），**不是本模块新增依赖**——本模块对这些模块**零感知**：不 include 任何业务头、不链接任何业务库、不知晓调用者身份（调用方以 ZoneId 值语义进入，无反向类型面）。Scene→Profiler 边已按 S-6-ARB-2 方案 B 移除（Scene 打点产生侧归 transition 叶 S-4，Scene 零 Profiler 符号），本设计对 Scene 无任何预期调用点。
- **禁止的跨模块调用**：
  - 本模块调用任何业务模块（01 §5 禁止边 `Profiler → 一切业务模块` + DEP-R11 同源条目）；
  - **DEP-R01 兜底声明（人工约束 3③）**：任何业务模块不得被 profiler 反向 require——本模块构建产物独立编译单元，对业务库**零链接依赖**；include 图中断言本模块出边仅 `→ Core` 一条（机读口径 = banned_edges `Profiler → 一切业务模块` 全量禁令）；
  - 平台条件编译零出现（DEP-R03；时钟/线程/文件原语全部经 Core §2.6/§2.7/§2.9 注入，本模块内无 `#ifdef _WIN32` 类字样）；
  - 线程创建面 = **PF-ARB-2 方案 B 已决议（MODULE-BATCH-ARB11-19）**：专属采样线程 [Profiler] 一条，创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/profiler/` 机读合规；**除采样线程外 `std::thread` 零引用**（线程数据收集靠 thread-local 惰性注册，非自建线程）；落盘不自建 IO 通道（导出落盘经 Core §2.9 统一 IO 投递通道 = PF-ARB-9 方案②落定，§9）。
- **已知文档偏差留档（不自行修改）**：`global_deps.md` 当前 v1.3 版 scene 行仍含 `profiler`、版本头仍记"13 条"，与 01 §3.1 权威边（S-6-ARB-2 后 12 条、Scene 零 Profiler）存在陈旧偏差；随 §9 PF-ARB-5 批处理提请 guardian 复核修正（批处理同时登记 Input→Profiler 回填与"13 条"计数演进，见 PF-ARB-5 R2 扩展范围）。

### 1.4 Core §1.1 CPU 打点职责划界（pipeline 登记前置项，本节落档）

**划界结论（与 Core §2.10、animation/input/ui 同批次已确立的双通道口径自洽）**：

| 职责 | 归属 | 承载边 |
|---|---|---|
| Zone 原语设施：BeginZone/EndZone 基础设施、ZoneScoped RAII 标注形式、嵌套深度管理（≤32）、<100ns 开销保证、Core 打点缓冲 | **Core**（Core §2.10，v1-frozen） | 业务→Core 依赖边 |
| 业务打点调用（业务模块在关键路径的埋点动作：SampleMs/DrawCall 计数等调用点） | **业务模块**（产生侧） | 业务→Profiler 显式允许观测边（12 条，01 §3.1；Input→Profiler 在途回填后 13 条——§1.3 注记） |
| Zone 数据的聚合/统计/帧统计/历史环形/预算比对/查询面/导出/观测面管理 | **Profiler**（本模块；聚合/统计执行面 = **[Profiler] 采样线程**，PF-ARB-2 方案 B 落定） | Profiler→Core（设施消费）+ 业务→Profiler（数据产生） |

**双通道并存口径（animation §2.5 已落档同构表述）**：业务打点宏展开后**同时**触及两条边——Zone 原语的依赖实现经业务→Core 边获取（Core §2.10 设施），打点调用的归属语义落在业务→Profiler 观测边；两条边各归其位，互不替代、互不否决。Core §2.10 的 BeginZone/EndZone 是"机械记录设施"，本模块是"观测面管理者"：设施不聚合，聚合不埋点。**R2 P2-2 关断态联动声明**：运行关断态下打点宏被单原子读门控整体跳过（含 Core 原语调用点，§2.2 三态②）——关断态 Core §2.10 设施经本模块打点面**零输入**，Core 打点缓冲（崩溃报告打点尾部依赖）关断态降级为空段表述（兜底口径见 §2.2②/§5；口径知会 Core 侧 = PF-ARB-7③）。

**划界结论落档方式**：本节即 pipeline 登记前置项的落档；Core §1.1/§2.10 的表述回填（Core §1.1 增补划界注记、Core §2.10 增补"聚合面归 Profiler"指引与关断态门控知会）= **PF-ARB-7 文档维护工单**交 Core 侧随下一版回填，本设计不自行修改 Core 文档。

### 1.5 裁剪总纲（最高硬红线的章节锚点）

编译期整体裁剪 + 运行态零开销关断是本模块的**核心设计约束**（人工约束 3），机制详设落 §2.2（打点宏三态 + 非宏 API 统一裁剪守卫）、§6（关断态预算）、§8（裁剪测试组）、§9 PF-ARB-3（机读联动口径）：

1. **编译期裁剪**：构建选项整体排除本模块实现编译单元后，引擎其余部分零改动可构建运行；业务打点调用点为裁剪安全形态（裁剪态宏展开零 profiler 符号、无符号残留）——**裁剪安全形态覆盖全部跨模块调用点**（R2 P1-1 闭环）：三态宏（PROF_ZONE/PROF_COUNTER/PROF_FRAME_MARK）之外，全部跨模块非宏 API（RegisterZone/SetEnabled/IsEnabled/Init/Shutdown/BeginFrameSample/EndFrameSample/Query*/ExportProfile）均经统一裁剪守卫宏 PROF_GUARDED/PROF_GUARDED_EXPR 承载（§2.2），裁剪态调用点展开为空/替身值，零符号残留；
2. **运行态关断**：SetEnabled(false)/默认关断态下，打点调用点全程 = 1 原子读 + 1 分支（<5ns，门控覆盖 Core 原语调用点在内全宏展开——R2 P2-2 落定"单原子读门控全宏展开"口径，§2.2 三态②/§6）；
3. **零反向依赖**：§1.3 DEP-R01 兜底声明（profiler 不 require 任何业务模块；裁剪与否均成立）。

---

## 2. 对外 API 契约

> **线程标注总则**：初始化/关停/帧界触发 [Game]；**帧末聚合/统计/导出组装执行 = [Profiler] 专属采样线程（PF-ARB-2 方案 B 落定）**；打点宏 [Any]（12 条观测边（回填后 13 条）来自 Game/Render/Job worker/IO/Physics 多线程业务方，§3.1 无锁收集承接）；查询/开关 [Any]；导出执行两段链 = 格式组装 **[Profiler]**（采样线程执行——PF-ARB-2 方案 B 落定后的权威形态，零落盘合规不变）+ 投递落盘 = **Core 统一 IO 投递通道载体**（PF-ARB-9 方案②落定，投递执行归通道载体，§2.4/§9）。
> **ABI 档位**：打点宏语义/ZoneId/RegisterZone/SetEnabled/守卫宏（PROF_GUARDED/PROF_GUARDED_EXPR）/BeginFrameSample/EndFrameSample **v1-frozen**；FrameStats/ZoneReport 字段/导出格式/预算注入面/事件载荷 **v1-evolving**（只允许新增）；收集器内部布局/聚合实现/采样线程内部排程/文本摘要 **internal**。
> **错误码段**：申请 **0x0010** 顺延（衔接 0x000F Network 之后；与 0x000B~0x000F 合并执行单兼容，批处理回填 = PF-ARB-5）。

### 2.1 会话控制（App/装配层调用）— v1-frozen 签名

```
type ProfilerConfig {
  u32 frameRecordCapacity     // per-thread 每帧记录容量，默认 4096（硬顶，§5 截断）
  u32 zoneTableCapacity       // Zone 注册表容量，默认 256
  u32 threadSlotCapacity      // 线程槽位容量，默认 32
  u32 historyFrames           // 帧历史环形容量，默认 600
  bool enabledOnStart         // 默认 false——出厂即关断态（§6 零开销口径）
  span<BudgetEntry> budgets   // 预算引用注入（App 从 engine_rules.yaml perf_budgets 派生，
                              //  {metricId, warnValue} POD；禁止硬编码阈值副本——06 §3）。
                              //  生命周期契约（R2 P2-4 落定）：Init 期一次性**值拷贝登记**进
                              //  内部预算表——调用方允许栈上临时 span，Init 返回后源 span 即可
                              //  失效；Profiler 不保留调用方指针/引用（§3.5 自洽）；
                              //  超内部预算表内界 → 截断 + DEBUG 告警（§5 降级行）
  bool autoExportOnShutdown   // 关停时是否自动导出，默认 false（落盘同走 §2.4 导出链——
                              //  投递经 Core 统一 IO 投递通道，PF-ARB-9 方案②落定）
fn Init(ProfilerConfig) -> Result<void>      // [Game]；App 装配序位 = Core::Init 之后、
                                             //  各业务模块 Init 之前（业务 RegisterZone 前置
                                             //  依赖；装配位回填 = PF-ARB-4）；预算注入失败
                                             //  （空表）不失败——仅关断预警比对（降级 §5）；
                                             //  [Profiler] 采样线程启动（PF-ARB-2 方案 B 落定，
                                             //  创建权 = 宪法 v1.5 白名单成员）；
                                             //  裁剪态调用形态：PROF_GUARDED_EXPR(Init(cfg),
                                             //  Result<void>{}) —— App 侧守卫（§2.2，§4.1 落名）
fn Shutdown()                                // [Game]；THR-R09 顺序内 Profiler 段（§4.4，
                                             //  含 [Profiler] 采样线程关停序联动）；
                                             //  裁剪态调用形态：PROF_GUARDED(Shutdown()) 空展开
fn SetEnabled(bool)                          // [Any]；原子开关 = 运行态零开销关断执行点；
                                             //  语义 v1-frozen：false 时聚合路径跳过（§2.2 三态②）；
                                             //  裁剪态调用形态：PROF_GUARDED(SetEnabled(b)) 空展开
fn IsEnabled() -> bool                       // [Any]；原子读；
                                             //  裁剪态调用形态：PROF_GUARDED_EXPR(IsEnabled(),
                                             //  false) —— 替身 false 保持调用点分支结构合法
fn BeginFrameSample(frameIndex: u32)         // [Game]；帧界开测（App 于 Core BeginFrame 之后
                                             //  调用，§4.2）——R2 P2-1 补登；v1-frozen；
                                             //  裁剪态调用形态：PROF_GUARDED(BeginFrameSample(i))
fn EndFrameSample()                          // [Game]；帧界收口**触发点**（App 于 Core EndFrame
                                             //  之前调用；内部隐式使用 PROF_FRAME_MARK，§2.2）——
                                             //  R2 P2-1 补登；v1-frozen；**语义细化（PF-ARB-2
                                             //  方案 B 落定）：[Game] 侧仅执行帧界通知与移交
                                             //  （微秒级），聚合/快照构建/历史推进实际执行移入
                                             //  [Profiler] 采样线程（§4.2）**；
                                             //  裁剪态调用形态：PROF_GUARDED(EndFrameSample())
```

### 2.2 打点入口（12 条观测边（回填后 13 条）的产生侧承载面；宏形态 + 非宏登记；裁剪安全）— v1-frozen 宏/守卫语义

```
fn RegisterZone(name: string_view) -> ZoneId  // [Game]（业务模块 Init 期登记——非宏跨模块 API）；
                                             //  ZoneId = u32 值语义（API-R01 合规）；
                                             //  注册表启动期只增、进程期稳定不回收
                                             //  （非 Handle<T>，无代际需求——见 §3.3 说明）；
                                             //  表满 → Result 错误码 0x0010_0003；
                                             //  裁剪态调用形态：PROF_GUARDED_EXPR(
                                             //  RegisterZone(name), ZoneId{0}) —— 替身 0 为
                                             //  无效 id，裁剪态打点宏同空展开，无悬空 id 产生
宏 PROF_ZONE(id)                             // [Any]；RAII 作用域打点（嵌套 ≤32，Core §2.10 同口径）
宏 PROF_COUNTER(id, delta)                   // [Any]；计数器式聚合（DrawCall/实体数/队列深度等，
                                             //  对应 Core §2.10 ZoneCounter 的 Profiler 聚合面）
宏 PROF_FRAME_MARK()                         // [Game]；帧界标记（App 于 EndFrameSample 内隐式使用，
                                             //  不对外直接暴露调用点——列于 ABI 总表仅备导出解析）

打点宏三态展开语义（v1-frozen；本模块核心契约，裁剪机制详设载体）：
  ① 正常构建（profiler 启用）：展开 = Core §2.10 Zone 原语调用（业务→Core 边承载设施）
       + Profiler 聚合记录内联路径（业务→Profiler 观测边承载调用归属）——双通道并存（§1.4）
  ② 运行关断（构建含 profiler，SetEnabled(false)）——R2 P2-2 落定"**单原子读门控全宏展开**"
       口径（二选一裁决：弃"展开不变、≤Σ原语开销 <100ns 量级"备选，理由 = 全程 <5ns
       严格优于备选量级，且单门控点使 §8 验收口径唯一化）：展开最前置 1 次原子读 +
       1 分支（<5ns 全程，§6）——门控命中关断即整体返回，Core §2.10 原语调用点与
       Profiler 聚合内联路径**一并被跳过**；零堆分配、零 syscall、零锁。
       关断态联动声明：Core §2.10 Zone 设施经本模块打点面零输入 → Core 打点缓冲
       无增量 → **崩溃报告打点尾部（Core §2.10 缓冲消费侧依赖）关断态降级为空段表述**；
       兜底口径：崩溃报告消费侧按空段渲染，不做缓冲回填/旁路喂入（口径知会 Core 侧
       = PF-ARB-7③；§5 失败表同步行）
  ③ 编译裁剪（构建选项整体排除 profiler 实现单元）：宏展开 = **仅 Core §2.10 Zone 原语**
       （零 profiler 符号、无符号残留，链接期天然通过——本模块实现单元不在产物中）；
       宏头文件保留（业务→Profiler include 边在 include 图中仍为合法显式允许边，
       DEP-R01 无需豁免口径——机读联动方案与登记 = PF-ARB-3，默认表述不构成裁决）

非宏 API 统一裁剪守卫机制（R2 P1-1 落定；v1-frozen——裁剪安全形态覆盖全部跨模块非宏 API）：
  宏 PROF_GUARDED(call_expr)               // void 语境守卫：非裁剪态展开 = call_expr 原样调用；
                                           //  裁剪态展开 = 空语句（零 profiler 符号、零残留）
  宏 PROF_GUARDED_EXPR(call_expr, fallback)// 值语境守卫：非裁剪态展开 = call_expr 原样调用；
                                           //  裁剪态展开 = fallback 替身表达式（调用点分支
                                           //  结构/赋值结构保持合法编译）
  适用面 = 本模块全部跨模块非宏 API（§2.1 会话控制与帧界 API、§2.2 RegisterZone、
  §2.3 全部 Query*、§2.4 ExportProfile 逐个标注如上；12 条观测边的业务 Init 期
  RegisterZone 调用点同样守卫覆盖）；模块内部自调用不经守卫（守卫只为跨模块调用点服务）；
  守卫宏与打点宏同头（prof_macros.h），同受 PF-ARB-3 机读口径约束（§2.7 同登 v1-frozen）。
  与 PF-ARB-3 备选口径（全空展开）联动留档：若仲裁改选"裁剪态打点宏全空展开"（③ 不保留
  Core 原语），守卫宏展开形态不变（本就是全空/替身值），两套口径在守卫面天然兼容，
  仅需同步改 ③ 的展开描述——留档不构成裁决（PF-ARB-3 候选面）
```

> 注：方案 ③ 采用"仅落 Core 原语"而非"全空展开"，理由：裁剪构建仍保留 Core Zone 设施的机械记录能力（供外部采样器 attach 的工程惯例），且展开符号全部落在业务→Core 合法边上，裁剪态机读校验无需任何豁免特例；若人工仲裁选择"全空展开"口径，仅改 ③ 的展开描述与守卫备选联动说明，其余契约不变（PF-ARB-3 候选面留档）。

### 2.3 数据消费面（App/Editor 上行消费边；面板数据源）— v1-evolving 字段

```
type FrameStats { u32 frameIndex; f64 frameMs;
                  u32 zoneRecordCount; u32 droppedSamples;   // 单一真值源（Input §2.5 对账同构口径）
                  u32 threadSlotUsed; u32 zoneRegistered }   // v1-evolving：字段只增
fn QueryFrameStats() -> FrameStats            // [Any]；读 front 快照（值返回，无生命周期约束），
                                              //  无锁（§3.2）；
                                              //  关断态返回零值空态（非错误，§5）；
                                              //  裁剪态调用形态：PROF_GUARDED_EXPR(QueryFrameStats(),
                                              //  FrameStats{}) 零值替身
fn QueryZoneReport() -> ZoneReport            // [Any]；copy-on-write 快照视图（zoneId→耗时/次数/
                                              //  计数聚合树）；返回句柄 = 引用计数持权（§3.2 R2
                                              //  P2-3 落定）：持有期内绝对有效、无尾窗竞态；
                                              //  API-R06 帧界口径在此收窄为"查询可见版本 =
                                              //  最近一次已完成交换点产物"（交换点执行面 =
                                              //  [Profiler] 采样线程，§3.2 帧界定义）；
                                              //  裁剪态调用形态：PROF_GUARDED_EXPR(QueryZoneReport(),
                                              //  空句柄)
fn QueryCounterValue(id: ZoneId) -> u64       // [Any]；计数器当前值（原子读）；
                                              //  裁剪态调用形态：PROF_GUARDED_EXPR(QueryCounterValue(id), 0)
fn QueryFrameHistory(count) -> span<FrameStats> // [Any]；有限帧环形视图（§3.4），短窗趋势用；
                                              //  有效窗口契约（R2 P2-4 落定，对齐 QueryZoneReport
                                              //  API-R06 帧界口径）：span 自取得起至**下一次
                                              //  [Profiler] 采样线程帧末交换点**前有效（环形推进/
                                              //  淘汰最旧写侧仅发生于采样线程交换点，§3.4）；
                                              //  跨交换点持有
                                              //  = 违约（DEBUG 断言兜底），读侧禁止跨帧缓存；
                                              //  裁剪态调用形态：PROF_GUARDED_EXPR(QueryFrameHistory(n),
                                              //  空 span)
事件：PerfBudgetBreach { metricId: u32; value: f64; warnValue: f64 }
  // 经 Core 事件总线单向发布（DEP-R09：发布者不知订阅者；载荷 POD v1-evolving，
  //  Event ABI 冻结面不触碰——复用总线既有 ABI；发布执行面 = [Profiler] 采样线程，
  //  [Any→Game 投递] 既有语义）；
  //  预算引用来自 Init 注入表（06 §3；值拷贝登记——§2.1 生命周期契约）；
  //  比对仅产预警，红线升级流程不在本模块（§1.2）
```

### 2.4 导出（App/Editor 触发）— v1-evolving（PF-ARB-9 方案②落定：投递落盘经 Core 统一 IO 投递通道）

```
enum ExportFormat { BinaryV1 }               // §7 格式；文本摘要 = internal 诊断产物
fn ExportProfile(path, ExportFormat) -> Result<void>  // [Game] 触发；
                                             //  裁剪态调用形态：PROF_GUARDED_EXPR(ExportProfile(...),
                                             //  Result<void>{})（裁剪态无导出、无终态事件）；
                                             //  内部两段异步链（**PF-ARB-9 方案②已落定
                                             //  （MODULE-BATCH-ARB11-19），R3 悬置占位解除**）：
                                             //  ① 组装段（执行面 = **[Profiler] 采样线程**——
                                             //     PF-ARB-2 方案 B 落定后的权威形态）：读 front
                                             //     快照 + 注册表快照 + 帧历史段 → 组装 §7
                                             //     BinaryV1 字节流（零落盘——投递执行不归本
                                             //     模块线程，合规不变）；
                                             //  ② 投递落盘段：组装产物经 **Core §2.9 统一 IO
                                             //     投递通道**落盘（通用后台落盘投递设施——
                                             //     PF-ARB-9 方案②落定，跨模块接口增补项，
                                             //     IN-ARB-10 同构；Core 详设 §2.9 增补**已随
                                             //     同批回填完成**，**投递执行归通道载体**——
                                             //     [Profiler] 采样线程与 Game 均零落盘调用）；
                                             //     **时点约束注记：已解除（终态）——Core §2.9
                                             //     IO 投递通道同批回填完成（2026-11-29），
                                             //     回填完成前"本通道不视为可编码"约束随之
                                             //     解除，链路即编码就绪，§9 PF-ARB-9**；
                                             //  API-R04 显式终态：落盘回执 → 完成/失败经事件
                                             //  ProfileExportFinished { ok: bool; path; code }
                                             //  单向发布（DEP-R09 同口径；终态覆盖 ①+② 全链）；
                                             //  并发导出请求 → 0x0010_0004（单飞行导出，约束覆盖
                                             //  全链自组装至落盘回执）
```

### 2.5 观测面扩展口（预留声明，非 v1 交付面）

sink 注册式扩展（遥测/实时上报/外部采样器）**不在 v1 职责内**（§1.2/人工约束 8）；本节仅声明 ABI 总表预留位，任何实现 = 扩权确认项（PF-ARB-8 登记留档，禁止自行实现）。

### 2.6 错误码 0x0010_xxxx Profiler 段子表

（InvalidParam/OutOfMemory 等通用错误复用 Core 通用段 0x0001；段登记权威位置 = Core §2.2 错误码分段登记表）

```
0001 ExportFailed        （导出链失败：组装段失败或投递段回执失败（路径无效/磁盘满，
                          回执经统一 IO 投递通道返回）；终态事件 ok=false）
0002 NotEnabled          （关断态导出请求被拒；查询类不报错返回空态——§5 口径）
0003 ZoneTableFull       （RegisterZone 容量满；已登记 ZoneId 不受影响）
0004 ExportInProgress    （单飞行导出约束下的并发请求冲突）
段登记：0x0010 为 Profiler 预留段（衔接 0x000F Network 之后）；0x000B~0x000F 本身亦未登记，
五者同批回填（序 = 0x000B→…→0x000F→0x0010）+ rules/engine_rules.yaml error_segments 节
= PF-ARB-5 文档维护工单（非裁决项；与 AN-ARB-8/IN-ARB-4/AU-ARB-5 批处理合并执行单兼容）
```

### 2.7 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| PROF_ZONE/PROF_COUNTER 三态展开语义、ZoneId/RegisterZone/SetEnabled/IsEnabled/Init/Shutdown 签名 | **v1-frozen** |
| **BeginFrameSample/EndFrameSample 签名与帧界语义**（R2 P2-1 补登；App 装配序依赖 = PF-ARB-4：Core BeginFrame 后 / Core EndFrame 前；EndFrameSample [Game] 触发 + [Profiler] 采样线程执行 = PF-ARB-2 方案 B 落定的内部执行面划分，签名与档位不变） | **v1-frozen** |
| **PROF_GUARDED/PROF_GUARDED_EXPR 守卫宏展开语义**（R2 P1-1 补登；与打点宏同头 prof_macros.h，同受 PF-ARB-3 机读口径约束） | **v1-frozen** |
| FrameStats/ZoneReport 字段、QueryFrameHistory、导出 API 与 BinaryV1 格式、BudgetEntry/事件载荷、预算注入面 | v1-evolving（只允许新增） |
| Core §2.10 Zone 原语（本模块消费的上游设施）、Core §2.9 统一 IO 投递通道（导出投递落盘上游 = PF-ARB-9 方案②落定；Core §2.9 FileSystem [IO 线程专用] 原语族——本模块零直接调用） | v1-frozen/v1-evolving（Core 侧档位，本模块不触碰） |
| per-thread 缓冲布局、聚合实现、快照实现（引用计数/池化内部布局）、[Profiler] 采样线程内部排程、文本摘要格式、观测面扩展口（§2.5） | internal |

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

### 3.1 收集层（12 条观测边（R2 P2-5 注记：Input→Profiler 在途回填后 13 条）的多线程无锁承接）

```
per-thread 有界 SPSC 环形缓冲（thread_local，首次打点惰性注册线程槽位）
  记录 POD：{ u32 zoneId; u64 startTick; u64 endTick }   // trivially copyable（MEM-R08）
  预分配（Init 期一次性完成，稳态零堆分配 MEM-R05；记账 Tag=Profiler——PF-ARB-1 方案 C
  同族落定，宪法 v1.5 MemTag v1.2）；按 cache line 对齐隔离
  （防 12（回填后 13）观测边多线程伪共享——§6 风险③）；容量 = frameRecordCapacity 硬顶
  溢出策略：丢样本 + droppedSamples 单调计数（低侵入第一原则：绝不阻塞、绝不分配，§5）
  计数器：独立原子累加表（[Any] fetch_add 写，交换点读侧排空——排空执行面 = [Profiler]
  采样线程，PF-ARB-2 方案 B 落定）
  线程槽位：容量 threadSlotCapacity（默认 32）；槽满 → 该线程打点静默丢弃+计数（§5）；
  [Profiler] 采样线程同样经槽位机制纳入收集面（自身 tick 段打点）
  合规：THR-R03（SPSC 队列为合法跨线程通道；无界共享可变状态零出现）
```

### 3.2 聚合层

```
交换点排空（执行面 = [Profiler] 采样线程——PF-ARB-2 方案 B 落定；触发源 = [Game]
  EndFrameSample 帧界通知，§4.2）：逐线程 SPSC 消费 → Zone 聚合树（按注册序栈归并）
  → 新快照对象构建 → 原子交换 front 指针 → 新 front 可读
快照生命周期（R2 P2-3 落定：**引用计数制**——结构性消除读侧尾窗竞态，三缓冲/帧界回收
  两备选不采纳理由：三缓冲需读者在线面探测、帧界回收依赖"当帧用毕"调用纪律且尾窗
  仍需纪律兜底；引用计数将正确性收进结构，调用纪律降级为最佳实践）：
  快照对象 = 不可变 copy-on-write 聚合树 + 原子引用计数；快照槽池化预分配
  （引用计数归零归还池，稳态零堆分配 MEM-R05）；
  写侧：采样线程交换点聚合构建**新**快照对象 → 原子交换 front 指针；旧快照仅减引用、
    永不就地改写；
  读侧（含非 Game 线程）：Query 取得引用即持权（引用计数 +1），持有期内绝对有效——
    尾窗竞态结构性消除（读侧取得引用与写侧交换并发亦安全）；
  帧界定义（读侧语义，跨线程口径）：非 Game 线程读侧所见版本 = 最近一次已完成的
    [Profiler] 采样线程交换点产物（交换点由 [Game] EndFrameSample 触发、采样线程执行）；
    帧界 = 两次采样线程交换点之间；持有跨交换点合法
    （引用计数兜底），建议当帧用毕即释放（池驻留时长最小化的最佳实践，非正确性约束）；
  "快照引用本帧内有效"表述随之改写为引用计数持有期语义（API-R06 帧界口径在此收窄为
  查询可见版本口径——§2.3 同步）
ZoneReport 快照只存聚合值（耗时/次数/计数），**原始 tick 记录不进快照**（快照拷贝放大
  防护，§6 风险②）
```

### 3.3 Zone 注册表

```
启动期只增表（Init 后、业务 Init 期的 [Game] 注册窗口）：zoneId→name 稳定映射
容量 = zoneTableCapacity（默认 256）；进程期不回收——**非 Handle<T>，不适用 MEM-R04
代际口径**：ZoneId 是稳定枚举值语义（同 Core MemTag 枚举值性质），生命周期 = 进程期，
无悬垂窗口；业务侧对 ZoneId 的合法持有期 = 进程期（值缓存合法，API-R06 不适用）
```

### 3.4 帧历史环形

```
有界环形（historyFrames，默认 600 帧）：FrameStats 值序列，淘汰最旧；
服务导出（§7 逐帧段）与 QueryFrameHistory 短窗趋势；长期曲线不归本模块（§1.2）
QueryFrameHistory 返回 span 有效窗口（R2 P2-4 落定，对齐 QueryZoneReport API-R06
  帧界口径）：span 指向环形内部存储，自取得起至**下一次 [Profiler] 采样线程帧末
  交换点**前有效——环形推进/淘汰最旧的写侧动作仅发生于采样线程交换点
  （EndFrameSample 触发、采样线程执行序列内），
  窗口内读侧与写侧结构性不相交（无锁安全）；跨交换点持有 = 违约（DEBUG 断言兜底），
  读侧禁止跨帧缓存（§2.3/§3.5 同步）
```

### 3.5 所有权与禁止持有

- 收集缓冲/聚合树/快照（含快照槽池）/注册表/历史环形/预算表（Init 值拷贝登记）**全部归 Profiler**；导出文件归调用方（组装/投递链只写句柄路径）；
- **禁止持有**：业务侧任何指针/引用（收集记录只含 zoneId 与 tick，无调用者身份面——§1.3 零感知的结构性保证；budgets 源 span 同样不保留——§2.1 值拷贝登记）；业务侧释放快照句柄后继续解引用（悬垂访问——引用计数契约违约面，R2 P2-3 改写：跨交换点**持有**已合法、释后解引用仍禁止）；QueryFrameHistory span 跨采样线程交换点持有（帧界窗口契约——§3.4）；ZoneId 之外的任何跨模块句柄；
- 内存记账：预分配总量默认 ≤4MB（缓冲 + 注册表 + 快照槽池 + 历史环形）；**记账 Tag=Profiler——PF-ARB-1 已决议落定 = 方案 A（宪法 v1.5 MemTag v1.2 九新 Tag 批次，⑯批次同批六 Tag 顺延登记）**。

---

## 4. 关键流程时序

### 4.1 初始化

```
App（装配）→ PROF_GUARDED_EXPR(Profiler::Init(cfg), Result<void>{})    // App 侧守卫落名
                                                              // （R2 P1-1 §4.1 闭环：非宏 API
                                                              //  守卫形态，§2.2 统一守卫机制）
  ├─ 前置序位：Core::Init 之后、各业务模块 Init 之前（RegisterZone 前置依赖；
  │   装配位回填 = PF-ARB-4 文档维护工单，App 详设装配序补阶段位）
  ├─ [Profiler] 采样线程启动（PF-ARB-2 方案 B 落定——创建权 = 宪法 v1.5 Core 线程创建权
  │   白名单成员、THR-R06 allowed_dirs 增补 src/profiler/；线程常驻，空闲态自旋/挂起
  │   策略归 internal）
  ├─ 收集缓冲/注册表/快照槽池/历史环形预分配（记账 Tag=Profiler——PF-ARB-1 方案 A 落定；
  │   稳态零分配前提）
  ├─ 预算引用注入登记（App 从 engine_rules.yaml perf_budgets 派生传入；**值拷贝登记**，
  │   Init 返回后源 span 可失效——§2.1 生命周期契约；空表仅关预警，§5）
  ├─ 默认进入关断态（enabledOnStart 默认 false——出厂零开销口径）
  └─ 返回 Result<void>；预算 <10ms（纯预分配，无 IO 无依赖加载）
业务模块 Init 期 RegisterZone 调用点 = PROF_GUARDED_EXPR(RegisterZone(name), ZoneId{0})
  （守卫形态逐点落名——§2.2）
裁剪构建：本流程整体不存在（Init/RegisterZone/BeginFrameSample 等全部调用点经
  PROF_GUARDED/PROF_GUARDED_EXPR 守卫空展开/替身值，零符号——§2.2 统一守卫机制）
```

### 4.2 每帧更新（PF-ARB-2 方案 B 落定：聚合执行面 = [Profiler] 采样线程）

```
[Game] BeginFrameSample(frameIndex)（App 于 Core BeginFrame 之后调用；帧界开测；
  调用点经 PROF_GUARDED 守卫，§2.1）
  ├─ 12 条观测边（回填后 13 条）产生侧：各业务线程打点宏入 per-thread 缓冲（[Any]，
  │   多线程无锁，§3.1）
  ├─ 计数器原子累加（RAHI DrawCall、ECS 实体数、Asset 队列深度等——各业务模块各自埋点）
[Game] EndFrameSample()（App 于 Core EndFrame 之前调用；调用点经 PROF_GUARDED 守卫；
  **[Game] 侧仅执行帧界通知与移交——微秒级，聚合不再占用 [Game] 帧尾**
  （PF-ARB-2 方案 B 落定，§6 口径同步修订））
  └─ 帧界通知 → [Profiler] 采样线程接管本帧聚合（移交语义归 internal：
      通知触发/采样线程消费节拍对齐策略，正确性契约 = 查询可见版本
      = 最近一次已完成采样线程交换点产物，§3.2）
[Profiler] 采样线程（交换点执行序列）：
  ├─ 排空全部已注册线程槽（O(本帧记录数)，容量硬顶 §5）
  ├─ 聚合 → 新快照对象构建 → 原子交换 front 指针 → QueryFrameStats/QueryZoneReport 可读
  │   （引用计数制——§3.2）
  ├─ 预算比对（注入表）→ 超预警线 → PerfBudgetBreach 入队（Core §2.8 语义，
  │   下一帧 S0 同步点派发）
  └─ 帧历史环形推进（淘汰最旧；QueryFrameHistory span 窗口翻转点——§3.4）
裁剪态：本流程全部 App 调用点守卫空展开，零符号（§2.2）
```

### 4.3 异步路径（导出两段链——PF-ARB-2/PF-ARB-9 落定后权威口径）

```
导出（两段异步链）：[Game] ExportProfile（触发，单飞行约束自此生效）
  → ① 组装段（执行面 = [Profiler] 采样线程——PF-ARB-2 方案 B 落定；原 Background Job
     组装段随聚合线程化同面移交，JobSystem 依赖解除）：读 front 快照（引用计数持权）+
     注册表快照 + 帧历史段 → 组装 §7 BinaryV1 字节流（零落盘——投递执行不归本模块
     线程，合规不变）
  → ② 投递落盘段：组装产物经 **Core §2.9 统一 IO 投递通道**落盘（PF-ARB-9 方案②落定
     ——通用后台落盘投递设施，跨模块接口增补项（NW-ARB-4/IN-ARB-10 同构先例），
     IN-ARB-10 同构时点约束；**投递执行归通道载体**——[Profiler] 采样线程与 Game
     均零落盘调用；Core 详设 §2.9 增补**已随同批回填完成**，
     **时点约束注记：已解除（终态）——Core §2.9 IO 投递通道同批回填完成（2026-11-29），
     链路即编码就绪**）
  → 落盘回执 → 终态事件 ProfileExportFinished { ok; path; code } 单向发布
     （API-R04 显式终态，覆盖 ①+② 全链；DEP-R09 同口径）
  （执行期与交换点聚合经引用计数快照隔离，无锁竞争——§3.2；采样线程组装段仅在
    持有期内读旧快照，交换/回收互不干扰）
线程动态注册：IO/Physics 线程首次打点时惰性注册槽位（[Any]，槽表 CAS 注册，
  双线程同帧首打点竞态由 CAS 兜底——§8 并发用例）；槽满静默丢弃（§5）
```

### 4.4 关停（THR-R09 的 Profiler 段展开，PF-ARB-2 关停序联动落定）

```
停产帧 → 最后一次 EndFrameSample 帧界通知发出 → **[Profiler] 采样线程完成最后一次
  交换点聚合后关停（join 有界超时，THR-R08；关停序联动 = PF-ARB-2 方案 B 落定项，
  采样线程关停序归模块 lifecycle）**
→ 等待飞行中导出全链收口（采样线程组装 + 统一 IO 投递通道回执两段，单飞行约束覆盖
  全链；有界超时，超时按 Core §4.3 撤销口径强制 Cancelled + Fatal 日志；投递段
  执行归通道载体——中断处理按 Core 统一 IO 投递通道的通道语义执行，不残留半写
  文件——§5）
→ autoExportOnShutdown 则执行最终导出（同走 §4.3 两段链——① 采样线程组装，
  ② 经 Core 统一 IO 投递通道投递落盘；失败 = Error 日志，不阻塞退出）
→ 收集结构释放自检：槽位/缓冲/快照槽池残留统计（MemTag Tag=Profiler）→ 非零残留 =
  Error 日志（同 Core §4.3 分配器自检口径）
→ 注：本模块无 GPU 资源、无队列产帧职责，THR-R09 序列中仅占用"排空队列"与
   "销毁前统计"两个位，不改变全局关停顺序
```

---

## 5. 异常失败路径与降级

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 运行关断态（默认/SetEnabled(false)） | 全宏展开被单原子读门控整体跳过（含 Core 原语调用点，§2.2②/<5ns）；查询返回零值空态（非错误）；导出请求 → 0x0010_0002 | 零开销关断（§6 核心指标）；重启聚合 = SetEnabled(true) 原子翻转，无状态重建 |
| 关断态崩溃报告打点尾部（Core §2.10 缓冲消费侧依赖） | Core 打点缓冲零输入 → **空段降级表述**；兜底口径：崩溃报告消费侧按空段渲染，不做缓冲回填/旁路喂入 | 口径知会 Core 侧 = PF-ARB-7③；开启态恢复即恢复正常尾部数据 |
| per-thread 缓冲溢出（记录数超 frameRecordCapacity） | 丢样本 + droppedSamples 单调计数 | **绝不阻塞业务、绝不分配**（低侵入第一原则）；连续帧溢出 = 面板容量配置错误信号 |
| Zone 注册表满 | RegisterZone → 0x0010_0003；未登记 id 的打点宏静默跳过+计数 | 不崩溃；已登记 Zone 全部不受影响 |
| 线程槽位满（>threadSlotCapacity） | 该线程打点静默丢弃+计数 | 已知线程（Game/Render/IO/Physics/[Profiler]）槽位由 Init 期注册保障优先 |
| [Profiler] 采样线程异常退出（极端） | 原子存活标志检出 + 有界 join 回收（NW §5 同构口径：不依赖 join 阻塞检出）→ 帧统计冻结于最后快照 + Fatal 日志 | 查询面返回最后有效快照（引用计数持权面）；模块进入不可用态（Err 上报，App 裁量重启装配）；不进程级 panic |
| 并发导出冲突 | 0x0010_0004（单飞行，覆盖组装至投递回执全链） | 后续请求直接失败返回，不排队 |
| 导出链失败（①组装段失败 / ②投递段回执失败：磁盘/路径——回执经统一 IO 投递通道返回） | 0x0010_0001 + 终态事件 ok=false | 可重试；不崩溃、不残留半写文件（投递执行归通道载体，通道侧原子写语义；PF-ARB-9 方案②落定） |
| 聚合记录数异常放大（业务埋点风暴） | 容量硬顶截断 + 告警计数 | 观测面不反噬被观测者（§6 观测者效应上限的失败侧保障） |
| 导出链超时（关停期） | 有界超时 → 全链收口取消（超时强制 Cancelled + Fatal 日志；投递段中止语义按 Core 统一 IO 投递通道载体语义执行，不残留半写文件） | **收口未确认 = 本段失败 → 进程级终止兜底（ProcessTerminate(3)，App §4.5——2026-11-29 收口修订，取代"关停继续"表述，sampling_thread_lifecycle §5 同口径）** |
| 时钟异常（CpuTick 回退/频率异常） | 依赖 Core §2.6 单调时钟契约；RELEASE 对回退记录丢弃+计数 | 不崩溃 |
| 预算注入表为空/畸形/超内界 | 跳过比对 + DEBUG 告警（超内界截断登记） | Init 不失败（观测能力降级，非功能失效） |

---

## 6. 性能预算与约束（观测者效应 = 本模块核心指标）

| 项 | 预算 | 依据 |
|---|---|---|
| **关断态打点开销** | **≤1 原子读 + 1 分支（<5ns），覆盖全宏展开全程（含 Core §2.10 原语调用点被门控跳过），零堆分配、零 syscall、零锁** | 人工硬约束②（运行态零开销关断）——本模块首要验收项；R2 P2-2 落定"单原子读门控全宏展开"口径（弃"≤Σ原语开销 <100ns 量级"备选——§2.2② 裁决记录）；关断态 Core 打点缓冲尾部空段降级口径见 §2.2②/§5 |
| 开启态 Zone 打点 | ≤100ns/次（含 Core §2.10 原语开销） | 06 §3 CPU Zone 口径 |
| 计数器打点 | ≤20ns（原子 fetch_add） | 热点外推核算 |
| **聚合（执行面 = [Profiler] 采样线程——PF-ARB-2 方案 B 落定）** | ≤0.1ms @满容量（4096 记录/线程 × 已注册线程）——**原"[Game] 帧末聚合 ≤0.1ms"口径同步修订为 [Profiler] 采样线程预算；[Game] 帧末仅帧界通知与移交（微秒级）** | [Profiler] 采样线程预算（PF-ARB-2 方案 B 落定；PERF-R02 Game 8ms 预算的帧尾聚合占用解除） |
| 常驻内存 | ≤4MB 默认配置（收集缓冲+注册表+快照槽池+历史环形） | 预分配，随配置线性；记账 Tag=Profiler（PF-ARB-1 方案 A 落定） |
| 稳态堆分配 | 0/帧（预分配一次性完成；快照槽池引用计数归零即池内复用） | MEM-R05 硬约束 |
| **观测者效应上限** | 全量开启 vs 关断：基准场景帧时间劣化 **≤2%** | 观测者效应压测口径（§6 压测验收） |
| 裁剪构建差 | 裁剪 vs 非裁剪（关断态）帧时间差 ≤ 测量噪声 | 编译期零残留的运行侧验证 |
| 嵌套深度 | ≤32（与 Core §2.10 同口径，超深由设施侧截断） | Core §2.10 联动 |

**热点函数**：采样线程逐线程排空与聚合归并、快照构建与原子交换（引用计数制）、导出格式组装。**性能风险点**：① 记录数随业务埋点密度线性增长（容量硬顶 + 截断告警为结构性防护）；② 快照拷贝放大（快照只存聚合值、原始 tick 记录不进快照——§3.2 结构性防护）；③ 12（回填后 13——§1.3 注记）观测边多线程伪共享（per-thread 缓冲 cache line 隔离——§3.1 结构性防护）；④ ~~帧末聚合与 Game 线程帧尾叠加~~（**PF-ARB-2 方案 B 落定后该风险随聚合线程化消除**——聚合预算固化进 [Profiler] 采样线程预算口径）。

**压测验收**（进入 M7 回归基准）：基准场景（Renderer M3 固定镜头回放脚本）开/关对照劣化 ≤2%；关断态打点微基准 <5ns（独立基准用例，**全宏展开全程口径**——含门控跳过 Core 原语调用点，R2 P2-2 口径）；裁剪构建符号扫描零残留（含非宏 API 守卫调用点）；30 分钟长跑零泄漏、droppedSamples 稳态零增长；12 观测边（回填后 13 条）全开满容量聚合 ≤0.1ms 稳定（[Profiler] 采样线程口径）；**导出全链（组装+投递落盘）链路验收已启用（时点约束注记已解除——Core §2.9 IO 投递通道同批回填完成，2026-11-29，§9 PF-ARB-9）**。

---

## 7. 序列化/持久化规则

- **唯一持久化项 = 显式导出**（§2.4，App/Editor 触发才落盘；运行期不自动写盘——06 §3 无自动落盘口径；组装 = [Profiler] 采样线程（PF-ARB-2 方案 B 落定），**落盘投递经 Core §2.9 统一 IO 投递通道（PF-ARB-9 方案②落定，投递执行归通道载体；时点约束注记 = 已解除——Core §2.9 IO 投递通道同批回填完成，2026-11-29）**）；schemaId 申请 **0x0005**（Core §7 schemaId 登记表增行 = PF-ARB-6 文档维护工单；0x0004 Renderer 着色器缓存之后顺延）；
- **BinaryV1 格式**（v1-evolving，字段只增不改位宽；全引擎兼容规则同构）：
  - 头段：magic / schemaVersion / tickFrequency（Core §2.6 同源）/ 会话元数据（线程槽位表、容量配置）；
  - Zone 注册表段：zoneId→name 映射（登记序稳定，解析侧据此还原树）；
  - 逐帧记录段：trivially copyable POD 记录流（MEM-R08 合规；含帧界标记）；
  - 计数器/统计摘要段：FrameStats 历史序列；
  - 废弃字段保留编号不复用；主版本升级 = 新格式分身 + 迁移器（本模块实现，Core §7 兼容规则）；
- **文本摘要**（树形/CSV）= 诊断产物，非兼容承诺接口（internal，同 Core §7 打点缓冲口径）；
- 无 ECS 组件序列化钩子（本模块无组件面）；无 Scene 侧字段登记需求。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 正常 | Zone 计时与 Core CpuTick 对账（golden 时钟）；RegisterZone→打点→聚合全链；帧统计快照交替正确性；计数器守恒（累计值=各线程增量之和）；导出全链自解析回读校验（magic/注册表/记录流逐段校验；覆盖 [Profiler] 采样线程组装段+统一 IO 投递通道投递段两段链——**投递段链路验收已启用（时点约束已解除——Core §2.9 IO 投递通道同批回填完成，2026-11-29）**，组装段合规不变）；BeginFrameSample/EndFrameSample 帧界对账（与 Core BeginFrame/EndFrame 序位，PF-ARB-4 口径）；[Game] 帧界通知 → [Profiler] 采样线程交换点对账（聚合执行面 = 采样线程验证） |
| 边界 | 嵌套深度 32（设施侧截断透传验证）；Zone 表满（0x0010_0003 + 未登记 id 静默跳过）；缓冲满容量截断 + droppedSamples 计数；线程槽满丢弃；0 记录帧（空态快照）；历史环形满容量淘汰最旧；QueryFrameHistory span 窗口边界（取得于采样线程交换点前一拍→下一交换点翻转违约断言触发） |
| 异常 | 关断态全 API 空转验证（查询空态/导出 0x0010_0002/SetEnabled 翻转恢复）；**关断态崩溃报告打点尾部空段降级验证**（Core §2.10 缓冲零输入、消费侧空段渲染——§2.2②/§5）；[Profiler] 采样线程异常退出检出路径（存活标志 + 帧统计冻结于最后快照）；导出链失败路径（组装段失败/投递段无效路径/磁盘满 → 0x0010_0001 + 终态事件 ok=false，无半写残留——投递执行归通道载体，通道语义联测）；并发导出冲突（0x0010_0004，全链约束）；关停期导出全链超时取消链（THR-R09 序列不偏离）；预算表空注入/超内界截断降级 |
| 并发 | 12 观测边模拟（回填后 13 条口径；多线程并发打点 TSAN 干净）；双线程同帧惰性注册槽位 CAS 竞态；**读侧引用跨采样线程交换点持有无竞态验证（引用计数制——§3.2：读侧持权与写侧交换/旧快照减引用并发，TSAN 干净）；引用计数归零快照槽池归还与复用正确性；QueryFrameHistory span 跨交换点违约 DEBUG 断言触发**；计数器多线程累加守恒（分线程核对）；IO/Physics 线程动态注册后正常收集；[Game] 帧界通知与采样线程聚合交接无帧丢失（连续 N 帧快照序号守恒） |
| 裁剪 | 裁剪构建整体编译通过（引擎其余部分零改动）；裁剪态打点宏展开零 profiler 符号（产物符号扫描=0）；**非宏 API 裁剪态零符号残留（RegisterZone 主案例：业务 Init 期调用点经 PROF_GUARDED_EXPR 展开为替身 ZoneId{0}，产物符号扫描 profiler 函数符号=0；同批覆盖 SetEnabled/IsEnabled（替身 false）/Init/Shutdown/BeginFrameSample/EndFrameSample/Query*/ExportProfile 全部非宏调用点）**；裁剪态宏仅落 Core 原语符号（业务→Core 边合法性）；裁剪/非裁剪构建帧时间差 ≤ 噪声；宏头保留下 include 图校验通过（DEP-R01 无豁免口径验证）；PROF_GUARDED_EXPR 替身值分支结构合法编译（App 侧 if(IsEnabled()) 类调用点） |
| 性能 | §6 压测验收项全部进回归基准；关断态微基准 <5ns（全宏展开全程口径，含门控跳过 Core 原语调用点）；开启态 ≤100ns/Zone 与 06 §3 口径对账；聚合 ≤0.1ms @满容量（[Profiler] 采样线程口径）；**导出全链链路验收已启用（时点约束注记已解除——Core §2.9 IO 投递通道同批回填完成，2026-11-29）** |
| 合规 | Profiler→业务符号零引用（banned_edges/DEP-R11/DEP-R01 兜底——include 图断言仅 Profiler→Core 一条出边）；平台宏零出现（DEP-R03 扫描）；直接 new/delete 零引用（MEM-R01）；**除 [Profiler] 采样线程外 std::thread 零引用**（PF-ARB-2 方案 B 落定——采样线程创建权 = 宪法 v1.5 白名单、THR-R06 allowed_dirs 含 src/profiler/ 机读核对）；**Background Job/采样线程/Game 落盘调用零出现**（投递执行归 Core 统一 IO 投递通道载体——PF-ARB-9 方案②落定）；MemTag 记账仅 Tag=Profiler（PF-ARB-1 方案 A 落定，v1.2 枚举合规扫描）；API-R01 参数类型合规（值类型/span/string_view/POD）；公共头无实现类（API-R02）；异常零逃逸（API-R04，`-fno-exceptions` 平台编译验证） |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| PF-ARB-1 | Profiler 内部记账 MemTag 归属 | MemTag 枚举面（宪法 v1.5 MemTag v1.2）/ MEM-R01 | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 方案 A：新增 Tag=Profiler**（MemTag v1.2 九新 Tag 批次落定，ARB-D06 枚举递增通道；R2 建-1 登记建议"并入⑪~⑮五模块同批一次性 ARB-D06 决议"经决议采纳执行——同批顺延登记多 Tag，避免枚举面多次触碰）。正文 §3.1/§3.5/§4.1/§4.4/§6/§8 已按落定值回填 |
| PF-ARB-2 | 专用采样线程归属 | 04 §线程角色定义面 / THR-R06 / 聚合预算 | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 方案 B：新增专属采样线程 [Profiler]**——创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/profiler/`（04 §线程角色定义增补 [Profiler] 线程角色，随宪法 v1.5 并行任务落地）；**帧末聚合职责移入 [Profiler] 采样线程**（[Game] EndFrameSample 仅帧界通知与移交，签名与档位不变）；**[Game] 帧末 ≤0.1ms 聚合口径同步修订为 [Profiler] 采样线程预算**（§2.1/§3.2/§4.2/§6）；**关停序联动**（采样线程 join 归模块 lifecycle，§4.4）。原方案 A（无专属线程、[Game] 帧末聚合）排除留档。正文已按落定值全文回填 |
| PF-ARB-3 | 裁剪态机读校验联动口径（人工约束 3① 联动项） | DEP-R01 [AUTO] / engine_rules.yaml / DEP-R11 | **机读面确认项，登记待 guardian/仲裁确认，本文档方案为默认表述不构成裁决**：方案 = 裁剪开关为构建选项，裁剪态 prof_macros.h 打点宏展开**仅落 Core §2.10 原语符号**（零 profiler 符号残留）、**非宏 API 全部经 PROF_GUARDED/PROF_GUARDED_EXPR 守卫展开为空/替身值（R2 P1-1 扩展覆盖，守卫宏同 v1-frozen 登记）**；include 图中业务→Profiler 边仍为合法显式允许边（宏头保留）→ DEP-R01 **无需任何豁免口径**；同步新增机读断言"裁剪构建产物 profiler 符号=0"（check_type=symbol_scan，登记 engine_rules.yaml；扫描面含打点宏与守卫宏双面调用点）。触机读面语义扩展（新增裁剪态断言规则），须确认登记；备选口径（裁剪态打点宏全空展开）留档于 §2.2 注——备选口径下守卫宏展开形态不变（本就是全空/替身值），两套口径在守卫面天然兼容，联动留档见 §2.2 |
| PF-ARB-4 | App 详设装配序回填 | App 详设 §4.1 装配序 / UI-ARB-3 同构先例 | 文档维护项（非裁决项，不自行落账）：App 详设装配序补 Profiler::Init 阶段位（**Core::Init 之后、各业务模块 Init 之前**——RegisterZone 前置依赖）+ BeginFrameSample/EndFrameSample 帧界位（Core BeginFrame 后 / Core EndFrame 前——R2 P2-1 已在 §2.1/§2.7 落定签名与 v1-frozen 档位，App 侧调用点以 PROF_GUARDED 守卫形态落名，§4.1/§4.2）。**时点约束：先于 Profiler 叶子编码** |
| PF-ARB-5 | 0x0010 错误码段批处理回填 | Core §2.2 错误码分段登记表（分段权威位置）/ rules/engine_rules.yaml error_segments | 文档维护项（同 AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5 性质），非裁决项。批处理范围 = Core §2.2 分段表**同批回填 0x000B（animation）/0x000C（input）/0x000D（audio）/0x000E（ui）/0x000F（network）/0x0010（profiler）**，按 0x000B→…→0x0010 序登记 + engine_rules.yaml error_segments 节（动词统一口径随 UI-ARB-5"新建"勘误）。**R2 P2-5 批处理范围扩展：01 §3.1 边清单 / global_deps.md / engine_rules.yaml dag_edges 三处同批增补 Input→Profiler 观测边行（IN-ARB-5 路线 A 已拍板，回填时点约束先于 Input 叶子编码），随批同步观测边计数演进注记（12 条 → 13 条）；本文档 §1.3/§3.1/§6 已按"12 条（回填后 13 条）"注记口径先行落档**。**随批附带偏差登记：global_deps.md scene 行残留 profiler、版本头"13 条"陈旧计数（S-6-ARB-2 后权威=12 条、Scene 零 Profiler 符号；回填后含 Input 为 13 条），提请 guardian 复核修正，本设计不自行改文件** |
| PF-ARB-6 | 导出格式 schemaId 0x0005 登记 | Core §7 schemaId 登记表（v1-evolving 登记面） | 文档维护项（非裁决项）：Core §7 登记表增行 0x0005 = Profile 导出格式（BinaryV1）；0x0004 Renderer 着色器缓存之后顺延，不触碰既有编号 |
| PF-ARB-7 | Core §1.1/§2.10 CPU 打点职责划界表述回填（pipeline 登记前置项载体） | Core §1.1 / Core §2.10 / 本文档 §1.4 | 文档维护项，交 **Core 侧随下一版回填**（本设计不自行改 Core 文档）：① Core §1.1 增补划界注记——"Zone 原语设施归 Core §2.10（业务→Core 边承载）；聚合/统计/导出/面板数据源/观测面管理归 Profiler；业务打点调用归属业务→Profiler 显式允许观测边（双通道并存，animation/input/ui 同批次口径）"；② Core §2.10 增补聚合面指引注记（Core 打点缓冲/换页为本模块内部设施语义，与 Profiler 聚合面分属两层，勿混引）；③ **R2 P2-2 新增口径知会——Core §2.10 增补关断态注记：Profiler 打点面关断态为单原子读门控全宏展开，Core Zone 原语经该面零输入，Core 打点缓冲（崩溃报告打点尾部依赖）关断态为空段，崩溃报告消费侧按空段渲染（降级兜底，无缓冲回填/旁路喂入路径）** |
| PF-ARB-8 | 预算比对归属与观测面扩展口边界确认 | 06 §3 预算表驱动 / 宪法第 8 章 / 01 §2 职责口径 | 非裁决项口径登记：① 预算阈值比对只产 PerfBudgetBreach 预警事件，**红线升级流程（告警→构建失败→仲裁）归 CI/构建系统与 06 §1 流程**，本模块不执行；② 观测面扩展口（§2.5 sink 注册/遥测/实时上报）明确**不在 v1 职责**（人工约束 8），任何实现 = 职责扩权须人工确认，禁止自行实现 |
| PF-ARB-9 | 导出落盘通道归属 | Core §2.9（统一 IO 投递通道增补面）/ THR-R04 / THR-R06 allowed_dirs / C-ARB-6（先例方向相反，不外溢非资源模块——NW-ARB-1 在档）/ NW-ARB-4 / IN-ARB-10（接口增补同构工单先例） | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 方案②：导出落盘经 Core 统一 IO 投递通道**——Core §2.9 增补通用后台落盘投递设施（跨模块接口增补，NW-ARB-4/IN-ARB-10 同构，IN-ARB-10 同构时点约束）；Profiler 导出组装产物（[Profiler] 采样线程产出，PF-ARB-2 方案 B 落定同面移交）经通道投递落盘，**投递执行归通道载体**（采样线程/Game 均零落盘调用）。原路线①（准资源模块扩 THR-R06 allowed_dirs，guardian 预判排除）与路线③（Core §2.9 Background 授权触 v1-frozen 抽象面）随决议排除留档。**时点约束改写：原"不进 M7 基准/不可编码"约束移除，改登记为"待 Core 通道回填后解除"注记**——Core §2.9 统一 IO 投递通道增补由 Core 详设 §2.9 随本批次回填（见 Core 详设），回填完成前本通道不视为可编码、导出链路验收暂缓启用；回填完成后导出能力即编码/验收就绪（§2.4/§4.3/§4.4/§5/§7/§8 已按落定值回填）。**终态更新（2026-11-29）：Core §2.9 IO 投递通道已随同批回填完成，"待 Core 通道回填后解除"时点注记已解除（终态）——本通道即编码就绪、导出全链编码/验收就绪（§1.3/§2.4/§4.3/§6/§7/§8 已同步终态注记）** |

> 工单移交：以上工单由 engine-architecture-guardian 收集为权衡工单。**⑯批次决议（MODULE-BATCH-ARB11-19）已回填：PF-ARB-1=A（MemTag=Profiler 落定）+ PF-ARB-2=B（专属采样线程 [Profiler] 落定，聚合线程化 + [Game] 帧末口径修订 + 关停序联动）+ PF-ARB-9=②（导出落盘经 Core 统一 IO 投递通道落定；"不进 M7 基准/不可编码"时点约束移除，改"待 Core 通道回填后解除"注记）**；PF-ARB-3 为机读面口径确认项；PF-ARB-4/5/6/7 为文档维护批处理项；PF-ARB-8 为职责边界口径登记（均非裁决项）。**2026-11-29 终态更新：PF-ARB-9 的"待 Core 通道回填后解除"时点注记已解除（Core §2.9 IO 投递通道同批回填完成），导出链路编码/验收就绪。**
