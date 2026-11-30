# Navigation 模块详细设计

> 文档版本：v2.1（R3 批次决议回填，2026-11-29）　评审状态：**R1 结论 = 通过**（engine-architecture-guardian，附 P1×2 + P2×4，已全部核销；**核销完成前不进入拆分派发**——时点约束已随核销完成解除）
> 上位文档：[01 模块DAG](01_modules_dag.md)（§3.1 权威边/§5 禁止边/§5.1 规则 2）· [03 宪法](03_constitution.md)（DEP-R11/MEM-R01/THR-R01）· [04 运行时模型](04_memory_thread_gpu.md) · [06 性能红线](06_performance_redlines.md)
> 公共类型引用：Handle/Result/ErrorCode 分段/FrameArena/Job/MemTag（[Core](core_module_detailed_design.md)）；Vec3/AABB/Ray/RayHit（[Math](math_module_detailed_design.md)）；Guid/AssetHandle/LoadFlags/LoadState/SubmitRefDeltas（[Asset](asset_module_detailed_design.md)）。
> 生成口径说明：本模块为顶层复合模块（非叶子拆分），受人工执行令跳过 outline 阶段直接产出顶层详设；文档结构与 14 项必备内容对齐 [Renderer 详设](renderer_module_detailed_design.md) 模板。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **通过** | guardian 评审（2026-11-28）：附 P1×2 + P2×4；**核销清单全部于 R2 落实，核销完成前不进入拆分派发（时点约束）**；评审前置自查见文末"自查记录" |
| R2 | 修订核销轮（module-designer 执行） | 核销清单：①**P1-1 撞号勘误（登记序规则）**——§7 与 §9 NV-ARB-8 中 `.knav=0x0002_0005` 改写为"下一可用顺延号，具体编号以 Asset §7 批处理落账分配为准（Audio AU-ARB-3 已先按登记序主张 0x0002_0005；若 AU-ARB-3 终裁方案 B，顺延继承不受影响）"，NV-ARB-8 增补撞号冲突注记指向 AU-ARB-3；不勘误 Audio 侧、不进人工仲裁、不构成对 AU-ARB-3 的裁决；②**P1-2 错误码契约缺口**——§2.6 补登 0x0011_0009 PathNotFound，§5 不通表述改写为直接引用 0x0011_0009，§2.6/§2.7/§5 三处同步；③**P2-1 代际校验解析结构落档**——§3 落名模块自持原子代际槽 NavGenerationSlot（对齐 Asset GetLoadState [Any] + Record.state 原子 u8 同族形态；非既成 Core 设施，PF-ARB-lessons 教训③自查口径）；④**P2-2 笔误勘误**——§1.2 "不做零文件 IO" 双重否定勘误为 "零文件 IO"；⑤**P2-3 NV-ARB-8 批处理范围补全**——Asset §2.2 资源形态登记（NavMeshData 形态行 + RegisterResourceType 面）+ Asset §7 子格式登记表（编号按落账分配）+ 迁移器归属 Asset 面（A-ARB-5 方案 B 先例），对齐 AU-ARB-3 "形态+子格式双登记" 口径；⑥**P2-4 烘焙期结构落位**——§3 落位 BuildRecord（state/failure/拷贝缓冲宿主，GetBuildState/GetBuildFailure/CancelBuild 归属）+ §3/§4.3 显式落档 maxConcurrentBuildJobs 为模块自持排队（Queued 态），写明 Core JobSystem 无限流原语（教训③自查口径）。模块边界、DAG 边集、NV-ARB-1/2/3/4 waiting-arbitration 口径均未触碰 |
| R3 | 批次决议回填（module-designer 执行，2026-11-29） | 工单包 ⑪~⑲ 人工决议落定（归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md，宪法升 v1.5：MemTag v1.2 九新 Tag + THR-R06 三增补）：**NV-1=A（维持无边服务注入）、NV-2=C（MemTag=Navigation，Core §2.3 v1.2）、NV-3=A（v1 自研）、NV-4=①A（轮询拉取主通道）**；正文落定值回填点位 = §1.3 App 边承接注记 / §3.2 MemTag 归属 / §4.1 装配通道 / §4.2 通知机制 / §5 降级表 / §6 预算表 / §9 四行状态改写；模块边界、DAG 边集、既有冻结签名零改动（NV-4② 查询线程放宽子项未纳入本批，维持登记随叶子拆分评估） |

---

## 1. 模块定位与边界

### 1.1 单一职责

**导航网格生成与寻路查询**（01 §2 职责一句话）：将上层注入的世界几何（值语义/句柄输入面）烘焙为导航网格（体素化 → 区域划分 → 轮廓提取 → 多边形网格），并对已注册的导航网格实例提供**寻路查询**（两点路径、网格投射/贴面投影）与**烘焙产物导出**。Navigation 是"**几何输入 → 网格烘焙 → 路径点序列输出**"的纯几何领域服务：**不理解实体、不理解场景组织、不理解移动集成**——寻路结果为值语义路径点序列，到实体的应用（移动/转向/跟随）与导航网格到场景对象的映射必须经上层（App/适配层）转发（与 Network"到实体的映射经上层适配层转发"同构口径，DEP-R11 场景边界见 §1.2）。

### 1.2 明确不做什么（边界裁剪）

> 以下禁项中，DEP-R11 相关条目为**宪法字面禁令**（01 §5.1 规则 2 逐字：**"audio、navigation、localization 不能反向依赖 scene/renderer"**），其余为职责口径禁项，逐条列明防自行实现：

- **不查 Scene/不查 ECS/零实体遍历**（DEP-R11 场景数据边界，本模块最硬红线）：导航网格生成所需世界几何由**上层拉取后注入**——上层（App/适配层）从场景/世界提取静态几何（世界空间顶点/索引块），以值语义 span 经烘焙输入面（§2.2 NavBuildDesc）注入；Navigation 全模块**不 include Scene/ECS 头、不查询任何场景对象、零 Scene/实体遍历**；
- **不做寻路结果到实体的应用**：路径点序列（PathView）为纯值语义输出；移动集成（沿路径移动、到达判定、转向平滑）归上层——零实体复制类机制、零实体标识字段（PathPoint 无 entity 字段）；
- **不做动态避障行为决策**（绕障策略、动态障碍优先级仲裁属 AI/上层行为决策域）；不做**群体分离力计算**（属 AI/上层；Navigation 仅提供几何查询原语供其调用）；
- **不做 Crowd 管理器深度方案**（群体代理管理、局部避让求解器——确需时走职责边界扩权仲裁，§9 NV-ARB-7）；
- **不做寻路调试可视化渲染**（DebugDraw 通道归 Renderer；导航网格线框/路径可视化由上层经 Renderer DebugDraw 绘制——DEP-R11 禁边，本模块零渲染调用）；
- **不做运行时动态障碍写入/网格热更新**（v1 烘焙产物发布后只读不可变，§3；tile 热更新/动态障碍 slice = 扩权确认项，§9 NV-ARB-7）；
- **零文件 IO**（R2 勘误：原表述"不做零文件 IO"为双重否定笔误——烘焙产物落盘、blob 加载的文件读写全部归 Asset/工具链，§7——本模块依赖边内无任何 IO 设施，不虚构设施）；
- **不做导航语义参数的业务决策**（区域代价、可通行标记等策略参数由上层注入，本模块只执行）。

### 1.3 依赖上下（对照 DAG）

- **本模块依赖**（DAG 权威边，禁止增删，01 §3.1）：**Core、Math、Asset**（`Navigation → [Core, Math, Asset]`）；另有**显式允许观测边** `Navigation → Profiler`（低侵入打点——已实证**三处权威源均在位**：01 §3.1 业务→Profiler 12 条边清单已含 `Navigation → Profiler` 行 / global_deps.md `navigation: [core, math, asset, profiler]` / engine_rules.yaml `dag_edges` Navigation 行同集，无 IN-ARB-5 式回填需求）；
- **允许依赖本模块**：**当前无已登记模块**（NW-ARB-9 教训执行口径，见下方专项说明）；
- **禁止的跨模块调用（无边即禁全集）**：Navigation 调用 RAHI/ECS/Renderer/Scene/Physics/Animation/Audio/UI/Network/Input/Localization/Streaming/Editor（均无登记边，DEP-R01 未登记即违规）；其中 **Scene/Renderer 为 DEP-R11 宪法字面禁令加重项**（banned_edges 机读条目 `Navigation → [Scene, Renderer]`）；
- **App→Navigation 上行消费边专项说明（NW-ARB-9 先例教训执行）**：已按"三处权威源实证"要求核实（2026-11-28）——01 §3.1 App 行 / global_deps.md app 行 / engine_rules.yaml `dag_edges` App 行**均未包含 Navigation**，即 App→Navigation 边**当前未登记**，本详设**不声称"已在 DAG"**。App 消费面（Init/烘焙/查询）的承接路径按 **G-ARB-20261128-1 工单①推荐结论（对标放行·留档）**：**服务接口注入为主通道**（App/装配层启动时把抽象接口指针交给装配系统，UE NavSys 随 World 运行时聚合口径同构），静态依赖边装配不推荐；若最终仍需静态直调边，须人工确认后三处权威源同步回填（§9 NV-ARB-1，执行前置 = 人工一句话确认）。**回填生效前，本文档 §1.3 允许依赖表不列入 App，不构成未登记边**。**R3 决议落定注记（2026-11-29，归档 MODULE-BATCH-ARB11-19）：NV-1 已决议 = 方案 A——App→Navigation 边维持未登记口径（本段三处权威源实证结论即终态），App 消费面承接 = 服务接口注入为落定主通道（G-ARB-20261128-1 推荐方案 B 承载），NV-ARB-1 工单结项，不再提请边登记。**

---

## 2. 对外 API 契约

> **线程标注总则**：初始化/关停/烘焙生命周期/网格实例注册 [Game]；查询 [Any]（只读不可变数据面，§3 不可变性契约）；烘焙执行 [Job Worker]（Core JobSystem 提交，§4.3——非 ECS 组件写路径，E-ARB-5 方案 A 写集授权模型不适用，并行合规性说明见 §4.3 头注）；跨线程调用未标注接口需走消息队列（THR-R01）。
> **ABI 档位**：NavGeometryChunk/NavBuildDesc/PathPoint/PathView/NavRayHit POD 布局、NavMeshHandle 语义、NavBuildState 枚举、烘焙/查询核心签名 **v1-frozen**；NavConfig 字段/FindPathDesc 字段/NavStats 字段/区域代价模型 **v1-evolving**（只允许新增）；体素化/分块/A* 实现细节 **internal**。
> **错误码段**：申请 **0x0011** 顺延（衔接 0x0010 Profiler 之后；与 0x000B~0x0010 合并执行单兼容——0x0011 序尾追加不破坏已登记顺序，批处理回填 = NV-ARB-6）。

### 2.1 初始化与配置（v1-frozen 签名）

```
type NavConfig {                                   // v1-evolving 字段集（下述为 v1 初值面）
  f32 cellSize;            // 体素水平分辨率（默认 0.25m）
  f32 cellHeight;          // 体素垂直分辨率（默认 0.20m）
  NavAgentParams agent;    // { f32 radius, height, maxClimb; f32 maxSlopeDeg }——烘焙期可行域过滤参数
  u32 maxPathPoints;       // 单次路径点数上限（默认 256，硬顶钳位）
  u32 maxConcurrentBuildJobs;  // 同时飞行烘焙数上限（默认 1）——限流面为模块自持排队
                               //  （Queued 态承载，§3.2/§4.3；Core JobSystem 无限流原语）
  u64 meshResidentBytesCap;    // 网格实例常驻字节总上限（默认 64MB；超限拒绝注册）
}
fn Init(NavConfig) -> Result<void>                 // [Game]；装配经服务注入承接（G-ARB-20261128-1
                                                   //  推荐方案 B 复用，最终效力待人工确认 = NV-ARB-5）；
                                                   //  配置非法（cellSize≤0/可行域自相矛盾）→ 失败不进入服务态
fn Shutdown()                                      // [Game]；THR-R09 导航段（§4.4）
```

### 2.2 烘焙（build）——几何输入注入面（v1-frozen 签名）

```
type NavGeometryChunk {                            // 上层注入的世界几何块（值语义借视图）
  span<const Vec3> vertices;                       // 世界空间静态几何顶点
  span<const u32> indices;                         // 三角形索引（3 倍数约束）
}
type NavBuildDesc {
  span<const NavGeometryChunk> chunks;             // 多几何块聚合（v1 静态几何单类型，无区域标记面——
                                                   //  区域代价策略 = NV-ARB-3 联动的 v1-evolving 候选）
  NavAgentParams agent;
  AABB buildBounds;                                // 烘焙包围盒（Math AABB 值语义）
}
fn BeginBuild(NavBuildDesc) -> NavBuildHandle      // [Game]；立即返回。契约：入口**首步深拷贝几何输入**
                                                   //  至模块自有缓冲（一次性分配，烘焙终态即释放，
                                                   //  §3.2）——拷贝完成后上层即可释放源数据，异步 Job
                                                   //  只读拷贝，无借视图生命周期耦合；飞行数达
                                                   //  maxConcurrentBuildJobs 上限时进入模块自持 Queued
                                                   //  队列（§3.2/§4.3，Core JobSystem 无限流原语）
enum NavBuildState : u8 { Queued, Building, Ready, Failed, Cancelled }   // v1-frozen（对照 Asset LoadState）
fn GetBuildState(NavBuildHandle) -> NavBuildState  // [Any]；O(1)；状态原子发布（THR-R03 可见性契约）；
                                                   //  读侧载体 = §3.1 BuildRecord.state 原子 u8
fn GetBuildFailure(NavBuildHandle) -> FailureInfo  // [Any]；Failed 态可查原因（API-R04 不静默；
                                                   //  FailureInfo 结构对齐 Asset §2.2 同名契约）；
                                                   //  读侧载体 = §3.1 BuildRecord.failure
fn CancelBuild(NavBuildHandle) -> ErrorCode        // [Game]；仅 Queued/Building 态可取消（Queued 态
                                                   //  取消 = 模块自持队列纯出队，零 Job 取消开销）；
                                                   //  终态后幂等返回 0x0011_0005 AlreadyFinished
                                                   //  （不视为错误告警）
fn TakeBuildResult(NavBuildHandle) -> Result<NavMeshHandle>  // [Game]；唯一发布点：Ready 态下将烘焙
                                                   //  产物注册进实例表（状态翻转 + 句柄代际落地，§4.3）；
                                                   //  消费该 Handle 后 BuildHandle 终结；Failed/Cancelled
                                                   //  态调用 → 对应错误码
```

### 2.3 网格实例注册与生命周期（v1-frozen 签名）

```
type NavMeshHandle = Handle<NavMeshInstance>       // 复用 Core 句柄语义（MEM-R04 代际校验；
                                                   //  Owner=Navigation 实例表）；代际校验的**解析结构**
                                                   //  为模块自持原子代际槽 NavGenerationSlot（§3.1 落档）
fn RegisterNavMesh(span<const u8> blob) -> Result<NavMeshHandle>   // [Game]；离线烘焙/持久化产物
                                                   //  注册路径（blob = §7 .knav 字节块；校验 magic/
                                                   //  版本/摘要）；常驻上限校验（超限 → 0x0011_0007）
fn UnregisterNavMesh(NavMeshHandle) -> ErrorCode   // [Game]；代际递增（写侧唯一执行点 = §3.1
                                                   //  NavGenerationSlot），在飞查询经代际结构性消解（§5）
fn ExportBaked(NavMeshHandle, FrameArena&) -> Result<OwnedBuffer>  // [Game]；烘焙产物导出为值语义
                                                   //  字节块（写入调用方 arena）——落盘由上层经
                                                   //  assetc/工具链执行，本模块零文件 IO（§7）
```

### 2.4 寻路查询（v1-frozen 签名）

```
type PathPoint { Vec3 position }                   // POD 值语义；**无实体标识字段**（§1.2 禁项）
type PathView { span<const PathPoint> points; f32 totalLength }     // 输出驻留调用方 arena，帧末失效
type FindPathDesc { u32 maxPoints; }               // v1-evolving（只增）；区域代价模型 = NV-ARB-3 联动
fn FindPath(NavMeshHandle, Vec3 from, Vec3 to,
            FindPathDesc, FrameArena&) -> Result<PathView>   // [Game]（arena 契约约束，调用点为
                                                   //  游戏逻辑帧内；点数钳位 maxPathPoints）；跨线程
                                                   //  自带 arena 调用形态放宽 = NV-ARB-4② 评估，v1 不预设；
                                                   //  网格内不可达 → 0x0011_0009 PathNotFound（§2.6/§5）
fn RaycastNav(NavMeshHandle, Ray ray, f32 maxDist) -> NavRayHit    // [Any]；POD 值语义
                                                   //  { bool hit; f32 t; Vec3 position; Vec3 normal }
                                                   //  （hit=false 时 t/position/normal 无意义——
                                                   //  对齐 Math RayHit 值语义失败表达约定）
fn ProjectPoint(NavMeshHandle, Vec3 p, f32 maxSlop) -> Result<ProjectedPoint>  // [Any]
type ProjectedPoint { Vec3 position; u32 polyRef } // 贴面投影（点到最近可通行面的垂直投影）
```

### 2.5 观测 — v1-evolving

```
type NavStats { u32 instanceCount; u64 residentBytes;
                u32 activeBuilds; u64 totalBakes; u32 pathNotFoundCount; f64 lastBakeMs }
fn QueryNavStats() -> NavStats                     // [Any]；pathNotFoundCount 与 0x0011_0009
                                                   //  PathNotFound 触发面联动（§2.6/§5）
Profiler 打点面：烘焙 Job Zone（体素化/合并分段）+ FindPath Zone（超阈值采样式，非逐调用）
  ——经 Navigation→Profiler 显式允许观测边（三处权威源在位，§1.3）；打点宏形态遵从
  Profiler 详设 v1.2 守卫口径（PROF_GUARDED 裁剪守卫覆盖全部调用点——PF-ARB-lessons 教训①）
```

### 2.6 错误码 0x0011_xxxx Navigation 段子表

（InvalidParam/NotFound/OutOfMemory/CorruptData 等通用错误复用 Core 通用段 0x0001，不经此表）

```
0001 BuildFailed          （烘焙执行失败：体素化/区域划分阶段内部失败——OOM 注入等，原因链入 GetBuildFailure）
0002 InvalidGeometry      （几何输入非法：空块/索引越界/3 倍数违约/数量超限/退化面超阈）
0003 AgentParamsInvalid   （代理参数越出可行域：radius≤0 / maxSlopeDeg 越界等）
0004 NavMeshNotReady      （查询时目标实例未就绪：State 未到 Ready / 注册校验中）
0005 AlreadyFinished      （对终态 BuildHandle 的 Cancel 请求——幂等回执，不告警）
0006 OutOfRange           （查询起终点越出网格覆盖包围盒——合法领域边界，非告警级）
0007 CapacityExceeded     （meshResidentBytesCap 超限拒绝注册）
0008 NavMeshFormatInvalid （RegisterNavMesh blob 魔数/版本/摘要校验失败——区别于通用段 CorruptData：
                           通用段表达字节损坏，本条表达格式契约违约）
0009 PathNotFound         （FindPath 网格内不可达：目标点在网格覆盖范围内但无连通路径——合法领域
                           结果，非告警级。三向区分口径：0006 OutOfRange = 越出覆盖包围盒、
                           通用段 NotFound = 实体/资源缺失语义、0009 = 覆盖范围内拓扑不可达；
                           触发面同步 §5 降级表 + NavStats.pathNotFoundCount 计数）
段登记：0x0011 为 Navigation 预留段（衔接 0x0010 Profiler 之后；0x000B~0x0010 本身亦未登记，
六者同批回填，序 = 0x000B→0x000C→0x000D→0x000E→0x000F→0x0010→0x0011）；分段权威登记位置 =
Core 详设 §2.2 错误码分段登记表（Core §7 是 schemaId 持久化格式登记表，与本段无关，勿混引）；
批处理范围 = Core §2.2 分段表同批回填 0x000B~0x0011 + rules/engine_rules.yaml error_segments 节
（动词统一"新建"——UI-ARB-5 勘误口径）= **NV-ARB-6 文档维护工单**（非裁决项；与 0x000B~0x0010
合并执行单兼容，0x0011 序尾追加不破坏已登记顺序；回填覆盖本段子表 0001~0009 全集，
0009 PathNotFound 为 R2 补登项，同批入账）
```

### 2.7 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| NavGeometryChunk/NavBuildDesc/PathPoint/PathView/NavRayHit/ProjectedPoint POD 布局、NavBuildState 枚举、NavMeshHandle 语义、Init/BeginBuild/GetBuildState/GetBuildFailure/CancelBuild/TakeBuildResult/RegisterNavMesh/UnregisterNavMesh/FindPath/RaycastNav/ProjectPoint 签名、0x0011 段编号（含 0001~0009 全段子表——0009 PathNotFound 为 R2 补登项，与段子表同 frozen） | **v1-frozen** |
| NavConfig/FindPathDesc/NavStats 字段、ExportBaked 签名细节、区域代价模型参数面 | v1-evolving（只增不改） |
| 体素化/区域划分/轮廓提取/A* 实现、tile 布局、空间索引结构、Job 分块策略、导出 blob 编码细节 | internal |

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

### 3.1 网格实例表（[Game] 主控）

```
NavMeshStore { HashMap<InstanceId, Record>; HandleTable<NavMeshInstance> }   // Owner=Navigation，[Game]
Record { state: NavMeshState（原子 u8——发布点/撤销点翻转、[Any] 读取，THR-R03 可见性契约；
         failure: FailureInfo?（发布契约对齐 Asset §3.1：state 翻转 Failed 前完成写入并此后不可变）；
         baked: OwnedBuffer（烘焙产物只读驻留——发布后零写入，§3.2 不可变性契约）；
         generation（句柄代际，MEM-R04——校验解析结构 = NavGenerationSlot，见下） }
BuildRecord（烘焙期承载结构，R2 落位；与 Record 分属独立槽，烘焙终态即终结）{
  state: NavBuildState（原子 u8——与 Record.state 同族形态：[Game] 写侧翻转 + [Any] 无锁读，
                       THR-R03 可见性契约）；
  failure: FailureInfo?（Failed 态写入后不可变——GetBuildFailure [Any] 读取面，
                        发布契约对齐 Asset §2.2 同名契约）；
  copyBuffer（BeginBuild 入口几何深拷贝宿主——§2.2 契约的一次性分配缓冲）；
  tileBuffer 集（tile 独立输出缓冲，§4.3）
}   // 归属声明：GetBuildState / GetBuildFailure / CancelBuild 三签名读写侧载体均落 BuildRecord；
    // BeginBuild [Game] 创建，终态（Ready/Failed/Cancelled）经 TakeBuildResult 发布或释放路径终结
```

- **NavMeshHandle 代际校验解析结构（R2 落档，模块自持结构落名）**：代际校验的解析结构 = 本模块自持**「原子代际槽」NavGenerationSlot**（HandleTable 槽内嵌原子 epoch 计数槽——单写多读原子槽形态），**对齐 Asset GetLoadState [Any] + Asset Record.state 原子 u8 同族先例**（单写多读原子发布 + THR-R03 可见性契约的同族形态）；写侧 = [Game] 唯一执行点（RegisterNavMesh 落代际 / UnregisterNavMesh 递增 epoch / TakeBuildResult 发布点代际落地——§4.3/§4.4），读侧 = [Any] 查询经句柄携带 epoch 与槽内 epoch 比对无锁校验（结构性依据：原子槽单写多读，[Game] 写与 [Any] 读并发安全，无需锁面）；**该槽为 Navigation 自持结构，非既成 Core 设施**（PF-ARB-lessons 教训③自查口径——Core Handle 语义仅契约级复用 MEM-R04，代际解析结构自持落名，不虚构"经 Core 代际管理器"）；
- **所有权**：Record 归实例表；baked 归 Record；BuildRecord 归烘焙槽表（与实例表分治，终态即回收）；无 GPU 资源（本模块无 RAHI 边，烘焙产物纯 CPU 数据，不入 Asset 显存账本）；常驻字节记账本模块自持，受 meshResidentBytesCap 硬顶（2.6/0007）；
- **生命周期**：Queued/Building（BuildRecord 阶段——含模块自持排队承载态，§3.2）→ Ready（TakeBuildResult 发布）→ Unregister（代际递增，在飞查询消解）→ 销毁（baked 释放）；
- **禁止持有**：Entity/组件指针/场景对象引用的任何形态（§1.2 最硬红线——数据模型层面即不存在实体标识字段）；跨帧缓存的 PathView span（帧末失效）；baked 内部结构的裸指针逃出实例边界（外部一律经 NavMeshHandle 代际校验访问）。

### 3.2 烘焙期临时数据与不可变性契约

- 几何输入拷贝缓冲：BeginBuild 入口一次性深拷贝（宿主 = §3.1 BuildRecord.copyBuffer；分配记 MemTag 归属 = **Tag=Navigation（NV-2 已决议 = 方案 C，2026-11-29，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md；MemTag 权威定义 = Core §2.3 v1.2 二十值枚举，既有 11 值零改动）**）；烘焙终态（Ready/Failed/Cancelled）即整体释放；
- **maxConcurrentBuildJobs 排队（R2 落档，模块自持）**：Core JobSystem 为通用执行面，**无限流原语**（PF-ARB-lessons 教训③自查口径——不虚构"经 Core 限流器"，限流面本模块自持）：BeginBuild 在飞行数达 NavConfig.maxConcurrentBuildJobs 上限时，新建 BuildRecord 停留 **Queued 态（即模块自持排队的承载态）**，按提交序在槽位空出时放行至 JobSystem 提交；Queued 态取消（CancelBuild）为队列纯出队，零 Job 取消开销；
- **不可变性契约（查询并发安全的结构性基础）**：烘焙产物在 TakeBuildResult 发布点后**只读零写入**（运行时动态更新不在 v1 职责，§1.2）——查询侧对 baked 全部为只读访问，实例间互不影响，**查询路径无锁**；
- Path 输出：POD 数组驻留调用方 FrameArena（MEM-R02 帧内重置语义）；查询路径稳态零堆分配（MEM-R05，§6）。

---

## 4. 关键流程时序

> **线程归属与 Job 并行面总说明（硬约束 6 对照落档）**：①烘焙（build）执行 = Core JobSystem 提交（THR-R06 合规通道，不自行 std::thread）；**Core JobSystem 无限流原语，maxConcurrentBuildJobs 限流面为模块自持排队（Queued 态承载，PF-ARB-lessons 教训③自查口径——不虚构 Core 限流设施，§3.2）**；烘焙为纯几何计算，**无 ECS 组件写路径，E-ARB-5 方案 A 写集授权模型不适用**——并行形态为"tile 独立输出缓冲 + 单点合并"，tile 间无共享可变状态，不触碰 THR-R02/ECS-R05 面；②寻路查询（query）= [Any] 只读（FindPath 因 arena 契约默认 [Game]，§2.4）；③发布/撤销点 = [Game]（TakeBuildResult/Unregister，状态翻转 + 代际递增唯一执行点——写侧载体 = §3.1 NavGenerationSlot/Record）。

### 4.1 初始化

```
App（装配，服务注入通道 = G-ARB-20261128-1 推荐方案 B；NV-1 已决议 = 方案 A——服务注入为落定主通道，
2026-11-29，归档 MODULE-BATCH-ARB11-19）→ Navigation::Init(NavConfig)
  ├─ 配置校验（失败 → Result 失败，不进入服务态）
  ├─ 实例表/句柄表/烘焙槽表预分配（一次性，烘焙缓冲随请求分配；模块自持 Queued 队列初始化）
  └─ 返回 Result<void>；预算 <50ms；零外部资源加载（网格实例全部经注册路径进入）
```

### 4.2 每帧更新

```
Navigation 无内建每帧帧钩子、无被调度 System（无 ECS 边）——每帧固定开销 = 0。
上层调用点驱动：①游戏逻辑帧内 FindPath/RaycastNav/ProjectPoint（[Game]/[Any]）；
②同步点轮询 GetBuildState（[Any]，O(1)，读 BuildRecord.state 原子槽）感知烘焙完成
  → TakeBuildResult 发布。
轮询拉取为主通道（**NV-4① 已决议 = 方案 A，2026-11-29，归档 MODULE-BATCH-ARB11-19**；
对齐 NW-ARB-5 方案 A 先例：与帧节拍对齐、零事件风暴风险）；
"烘焙完成事件推送"候选 = NV-4①B（**已决议不采纳**——留档关闭，零 Event ABI 触碰口径随之落定）。
```

### 4.3 异步烘焙（核心异步流程）

```
[Game] BeginBuild(desc)
  → 入口几何深拷贝（一次性分配，O(输入字节数) 带宽预算，§6；宿主 = BuildRecord.copyBuffer，
    MemTag=Navigation）
  → BuildRecord{Queued}；飞行数达 maxConcurrentBuildJobs 上限时停留模块自持 Queued 队列
    （限流面为模块自持——Core JobSystem 无限流原语，PF-ARB-lessons 教训③自查口径，
    §3.2；槽位空出按提交序放行后提交，不虚构 Core 限流设施）
  → Job 提交（Core JobSystem，THR-R06 合规通道；放行即 Building 态翻转）
[Job Worker] 逐 tile：体素化 → 区域划分 → 轮廓提取 → tile 多边形网格（各 tile 独立输出缓冲，
  宿主 = BuildRecord.tileBuffer 集，无共享可变状态）→ merge Job（依赖前序 tile 集）合并邻接
  → 产物自检（连通性采样校验）→ 状态 Building→Ready（原子发布；失败 → Failed + FailureInfo，
  拷贝缓冲释放）
[Game 同步点] 上层轮询 GetBuildState → TakeBuildResult：产物注册进实例表 + NavMeshHandle
  代际落地（NavGenerationSlot 写侧，§3.1）+ baked 只读发布 → 返回句柄；BuildRecord 终结，
  烘焙缓冲释放
取消路径：[Game] CancelBuild → Queued 态 = 队列纯出队（零 Job 取消开销）；Building 态 =
  撤销信号 → Job 检查点响应（tile 边界粒度）→ Cancelled + 缓冲释放
```

### 4.4 关停（THR-R09 导航段）

```
停产帧 → 模块自持 Queued 队列排空（纯出队，零 Job 开销）→ 在飞烘焙取消/等待（有界超时，
  Core Job 撤销口径；超时项标记 Cancelled 不阻塞关停，THR-R08/R09）→ 实例表逐项
  UnregisterNavMesh（NavGenerationSlot 代际递增）→ baked/缓冲全部释放 → 分配器自检配合
  （MemTag 逐项残留统计，Core §4.3 联动）→ 返回
（无 GPU 资源、无 IO 线程、无自有持久化队列排空项——导出落盘面归上层工具链，§7；
  本模块仅有的自持排队面 = 烘焙 Queued 队列，已于停产帧首步排空）
```

---

## 5. 异常失败路径与降级

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 几何输入非法（空块/索引越界/退化面超阈） | BeginBuild 入口校验 → Result{0x0011_0002}，Job 不启动 | 上层修正注入数据重试；不崩溃 |
| 代理参数越出可行域 | BuildFailed{0x0011_0003}，GetBuildFailure 可查 | 同上 |
| 烘焙执行失败（体素化/合并阶段内部失败，含 OOM） | Failed + FailureInfo（BuildRecord 承载，§3.1）；拷贝缓冲/tile 缓冲整体释放 | 不崩溃；实例表无半成品残留（终态才注册） |
| 关停期烘焙未完成 | 有界超时 → Cancelled（Job 撤销口径）；Queued 态项为队列纯出队 | 关停不阻塞（THR-R08/R09）；无残留缓冲 |
| 查询时实例未就绪/句柄代际失效 | 0x0011_0004 / NavGenerationSlot 代际校验失败 → Result NotFound | 上层跳过该次寻路（逻辑降级归上层）；结构性悬垂消灭（MEM-R04） |
| 起终点不可达 | FindPath → Result{0x0011_0009 PathNotFound}（三向区分口径：0006 OutOfRange = 越出覆盖包围盒、通用段 NotFound = 实体/资源缺失语义、0009 = 覆盖范围内拓扑不可达——见 §2.6 子表）；DEBUG 计数（NavStats.pathNotFoundCount） | 合法领域结果非错误告警；上层策略（寻路失败回退）归上层 |
| 查询与 Unregister 竞态 | 代际句柄结构性消解（解析结构 = §3.1 NavGenerationSlot 原子代际槽）：注册表撤销先递增代际，在飞查询持旧代际 → 返回失效 | 不崩溃、无撕裂（baked 只读不可变 + 代际双重保证） |
| blob 注册校验失败 | 0x0011_0008 NavMeshFormatInvalid | 拒绝注册，不影响既有实例 |
| 常驻超限 | 0x0011_0007 CapacityExceeded | 拒绝注册 + 面板告警；由上层卸载低优先级实例后重试 |
| 稳态堆分配 >0（查询路径） | MemTag 面板定位（Tag = Navigation，NV-2 已决议 2026-11-29，归档 MODULE-BATCH-ARB11-19） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现查询路径零分配 |

---

## 6. 性能预算与约束

| 项 | 预算 | 依据 |
|---|---|---|
| FindPath | ≤0.1ms @1 万 poly 网格（A* 主导，open list 二叉堆；点数硬顶 256） | PERF-R02 Game 线程 8ms 预算内占比 ≤1.25%（单次）；上层调用频次策略归上层 |
| RaycastNav | ≤10µs @中型网格 | 热点外推核算 |
| ProjectPoint | ≤20µs（空间索引定位 + 邻域遍历） | — |
| 几何输入深拷贝 | O(输入字节数) 带宽；≤0.5ms @50MB 注入 | BeginBuild [Game] 提交点预算 |
| 烘焙全程 | ≤2s @100 万三角形（tile 并行，maxConcurrentBuildJobs=1 默认；限流面 = 模块自持 Queued 队列，§3.2） | 离线/加载期执行，不计入帧预算；上限为告警级非红线 |
| 查询路径堆分配 | 稳态 0（输出驻留调用方 arena；MEM-R05） | MEM-R05 |
| 网格常驻 | ≤meshResidentBytesCap（默认 64MB，超限拒绝） | Tag = Navigation（NV-2 已决议 2026-11-29，归档 MODULE-BATCH-ARB11-19） |
| Profiler 打点开销 | ≤100ns/Zone（对齐 06 §3 与 Profiler §6 口径）；观测者效应不反噬查询预算 | Navigation→Profiler 显式观测边 |

**热点函数**：A* 主循环（open list）、起终点多边形定位（空间索引）、tile 体素化栅格化、烘焙合并邻接构建。**性能风险点**：① 大网格单实例 A* 退化（长直走廊启发式失效）——空间索引与跳层加速为 internal 优化面，契约不变；② 烘焙 O(n) 拷贝在超大注入下的提交点峰值——分块拷贝预留（internal）；③ 多实例并存时内存账本漂移（面板分实例呈现）。

**压测验收**（进入回归基准，与 06 §3 机制联动）：1 万 poly 网格 ×1000 次/秒 FindPath 中位 ≤0.1ms、30 分钟长跑零泄漏 + 查询路径稳态零堆分配（MemTag 速率表，Tag=Navigation）；100 万三角烘焙 ≤2s 且中途取消零残留；烘焙/查询/注销三方并发 TSAN 干净。

---

## 7. 序列化/持久化规则

- **导航网格烘焙产物持久化归 Asset 持久化面（R2 补全：双登记口径，对齐 AU-ARB-3 "形态+子格式双登记"）**：
  ①**Asset 详设 §2.2 资源形态登记**：新增 **NavMeshData 资源类型/形态行 + RegisterResourceType 面**（形态登记与子格式登记分离成对，缺一不可——AU-ARB-3 双登记口径）；
  ②**Asset 详设 §7 子格式登记表**：新增 **.knav** 子格式行（烘焙产物 blob：版本头 + 体素参数 + 多边形网格 + 邻接表）——**编号 = 下一可用顺延号，具体编号以 Asset §7 批处理落账分配为准（Audio AU-ARB-3 已先按登记序主张 0x0002_0005；若 AU-ARB-3 终裁方案 B，顺延继承不受影响）**——本文档不预设具体编号、不裁决归属；
  ③**迁移器归属随 Asset 面**（A-ARB-5 方案 B 先例：字段只增不改位宽、废弃字段保留编号、主版本升级 = 迁移器链）；
  登记回填 = **NV-ARB-8 文档维护工单**（非裁决项，交 Asset 侧批处理，批处理范围全量清单见 §9 NV-ARB-8；.knav 与 AU-ARB-3 的登记序撞号线索已在 NV-ARB-8 注记指向 AU-ARB-3 一并落账消解——不勘误 Audio 侧、不进人工仲裁、不构成对 AU-ARB-3 的裁决）；
- **运行时加载**：上层经 Asset Load\<NavMeshData\>（ASSET-R02 异步语义；本模块 **LoadSync 零调用点**；NavMeshData 资源类型即上条①的形态登记对齐面）→ Ready 后以字节块 RegisterNavMesh 注册；版本迁移遵守 **Core §7 统一迁移器规则**（迁移器归属 Asset 面）；
- **烘焙导出**：ExportBaked 产出值语义字节块（arena 驻留）；**落盘由上层经 assetc/工具链执行，Navigation 零文件 IO**（依赖边内无 IO 设施，不虚构设施——PF-ARB-lessons 教训③自查口径；本模块无合法落盘通道即不设计落盘路径）；
- 无 ECS 组件序列化钩子（无 ECS 边）；无 Scene 侧字段登记需求（DEP-R11）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 烘焙→查询全链（盒形场地/带洞平台/多层楼板）；路径连续性与相邻点可达性断言；RaycastNav 命中/未命中两分支；ProjectPoint 投影往返一致性；RegisterNavMesh(blob)→查询等价性（与运行时烘焙产物对账）；NavMeshData 形态 + .knav 子格式 Asset 侧双登记到位后的 Load→Register 全链（NV-ARB-8 回填后回归项） |
| 边界 | 起终点同 poly（直线零拐点）；maxPathPoints 钳位；单三角形网格/空 bounds；起终点越出 buildBounds（0006 OutOfRange）；代际失效句柄全 API 安全（Unregister 后查询——NavGenerationSlot epoch 比对路径）；CancelBuild 对终态句柄幂等（0005）；maxConcurrentBuildJobs 边界（=1 时第二请求停留 Queued 态、槽位空出按提交序放行）；Queued 态 CancelBuild 纯出队（零 Job 取消开销断言） |
| 异常 | 索引越界/空几何注入 → 0002；代理参数越界 → 0003；烘焙 OOM 注入 → 0001 + 缓冲回收零泄漏；blob 魔数/版本/摘要违约 → 0008；常驻超限 → 0007；网格内不可达 → 0009（与 0006 越界、通用段 NotFound 三向区分断言）；关停期在飞烘焙取消 → Cancelled 无残留 |
| 并发 | 多线程并发 FindPath/RaycastNav/ProjectPoint 同实例 TSAN 干净（只读不可变性验证）；烘焙中查询其他实例隔离性；Unregister 与在飞查询竞态代际消解（NavGenerationSlot 单写多读原子槽验证）；CancelBuild 与 tile Job 检查点竞态；GetBuildState [Any] 轮询与 BuildRecord.state 原子发布点可见性（THR-R03 契约）；多请求并发 BeginBuild 下模块自持排队序与放行序一致性（maxConcurrentBuildJobs 约束下飞行数不超限断言） |
| 性能 | §6 压测项进回归基准；FindPath Zone 与 NavStats 对账；烘焙耗时与 tile 分块矩阵回归 |
| 合规 | **零 Scene/实体符号扫描**：编译单元对 Scene/Renderer/ECS/Entity/Transform/组件类符号引用 = 0（DEP-R11 宪法字面禁令 + banned_edges 机读 + NW 同构合规口径）；**零实体标识字段扫描**（PathPoint/PathView 结构内无 entity/id 引用字段——零实体复制类机制结构证明）；无边即禁全集 include 扫描（RAHI/Physics/Animation/Audio/UI/Network/Input/Localization/Streaming/Editor）；烘焙 Job 零 ECS/渲染状态触碰（THR 符号扫描）；**零文件 IO 符号**（文件读写原语 = 0——§7 落盘归上层）；LoadSync 零调用点（ASSET-R02 机读核对）；直接 new/delete = 0（MEM-R01）；Profiler 调用点经裁剪守卫且总数审计（观测边内，PF-ARB-lessons 教训①）；**零虚构 Core 设施扫描**（无限流器/代际管理器/IO 设施类"经 Core XXX"表述 = 0——限流面与 NavGenerationSlot 均为模块自持，PF-ARB-lessons 教训③）；**MemTag 全量归属扫描**（模块内分配全量记 Tag=Navigation——NV-2 决议落定口径，无"借既有 Tag"表述残留） |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| NV-ARB-1 | App→Navigation 上行消费边登记确认（NW-ARB-9 同构） | 01 §3.1 边清单 / global_deps.md / engine_rules.yaml dag_edges（三处权威源） | ✅ **已决议（2026-11-29，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md）= 方案 A（维持无边，服务注入承接）**：App→Navigation 边维持未登记口径（三处权威源零回填），App 消费面（Init/烘焙/查询）以服务接口注入承接（G-ARB-20261128-1 推荐方案 B 承载）；§1.3/§4.1 落定注记已同步；NV-ARB-5 装配效力确认待办随方案 A 承载。原文候选留档：A=维持无边（胜出）vs B=登记静态直调边（不采纳，不再提请） |
| NV-ARB-2 | Navigation 内部记账 MemTag 归属 | MemTag v1.1 枚举冻结面（04 §1.1/Core §2.3）/ MEM-R01 | ✅ **已决议（2026-11-29，归档 MODULE-BATCH-ARB11-19.md）= 方案 C（新增 Tag=Navigation）**：MemTag 权威定义随 Core §2.3 v1.2 增补 Tag=Navigation（同批九新 Tag：Animation/Input/Audio/UI/Network/Profiler/Navigation/Localization/Streaming；ARB-D06 枚举递增流程，R-ARB-6 先例），本模块烘焙拷贝缓冲/常驻记账全量记 Tag=Navigation（§3.2/§5/§6/§8 已同步落定值）。原文候选留档：A=借 Tag=Temp（已被 R-ARB-6+S-ARB-5 否决）/B=借 Tag=Asset（语义失配）/C=新增 Tag（胜出） |
| NV-ARB-3 | 第三方导航库选型（recast/detour 类） | DEP-R08 / ARB-D01 / 职责口径 | ✅ **已决议（2026-11-29，归档 MODULE-BATCH-ARB11-19.md）= 方案 A（v1 自研）**：体素化+poly mesh+A* 自研，零第三方依赖（DEP-R08 白名单零改动、无符号隔离目录需求）；B（recast/detour 引入）不采纳留档（未来若提请仍须走 DEP-R08/ARB-D01 仲裁）；"区域代价模型参数面"随方案 A 维持 v1-evolving 候选面（不预设具体参数，独立权衡项另行收集） |
| NV-ARB-4 | 烘焙完成通知机制与查询线程放宽 | §4.2 / §2.4 / API-R05 | ✅ **已决议（2026-11-29，归档 MODULE-BATCH-ARB11-19.md）= ①方案 A（轮询拉取主通道）**：烘焙完成感知 = GetBuildState 同步点轮询（NW-ARB-5 方案 A 先例同构落定，§4.2 已同步）；①B 事件推送不采纳留档（零 Event ABI 触碰口径落定）；**②查询线程放宽（FindPath [Game]→[Any]）未纳入本批决议**——随叶子拆分评估（原②子项维持登记，不随本项结项） |
| NV-ARB-5 | 装配路径最终效力确认 | G-ARB-20261128-1 工单① / API-R05 通道 3 | 文档维护/确认项（非裁决项）：G-ARB-20261128-1 为对标放行·推荐结论留档（**非人工已决议**——引用前按 PF-ARB-lessons 教训②核对放行状态，本文档全文按"推荐复用、最终效力待人工确认"口径引用，无默认采纳表述）；本项仅登记"人工最终确认"待办（NV-1 方案 A 落定后，服务注入为主通道的承载形态已定，本项仅余确认待办） |
| NV-ARB-6 | 0x0011 错误码段批处理回填 | Core §2.2 错误码分段登记表（分段权威位置）/ rules/engine_rules.yaml error_segments | 文档维护项（非裁决项；AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5/NW-ARB-8/PF-ARB-5 同构）。批处理范围 = Core §2.2 分段表**同批回填 0x000B（animation）/0x000C（input）/0x000D（audio）/0x000E（ui）/0x000F（network）/0x0010（profiler）/0x0011（navigation）**，按 0x000B→…→0x0011 序登记 + engine_rules.yaml **新建 error_segments 节**（动词统一"新建"）；**批处理范围与 0x000B~0x0010 合并执行单兼容**（0x0011 序尾追加不破坏已登记顺序）；回填覆盖 Navigation 段子表 0001~0009 全集（0009 PathNotFound 为 R2 补登项，同批入账——§2.6） |
| NV-ARB-7 | 职责扩展确认项（防自行实现登记） | 职责口径（01 §2"导航网格生成与寻路查询"）/ 人工约束 8 | 登记**不做**清单的扩权出口（任何实现 = 职责扩权须人工确认，禁止自行实现）：① tile 热更新/动态障碍 slice（烘焙产物只读不可变契约的解除，触 §3.2 不可变性契约与查询并发模型重构）；② Crowd 管理器深度方案/局部避让求解器；③ 区域代价/可通行标记策略内建。若未来需求出现，走职责边界修订仲裁 |
| NV-ARB-8 | NavMeshData 资源形态 + .knav 子格式登记回填（双登记口径，R2 补全批处理范围） | Asset 详设 §2.2 资源形态登记表 / Asset 详设 §7 子格式登记表（v1-evolving）/ Core §7 迁移器规则 | 文档维护项（非裁决项），批处理范围全量清单（对齐 AU-ARB-3 "形态+子格式双登记"口径）：**① Asset §2.2 资源形态登记**——新增 NavMeshData 资源类型/形态行 + RegisterResourceType 面；**② Asset §7 子格式登记表增行 .knav**（烘焙产物 blob：版本头 + 体素参数 + 多边形网格 + 邻接表）——**编号 = 下一可用顺延号，具体编号以 Asset §7 批处理落账分配为准（Audio AU-ARB-3 已先按登记序主张 0x0002_0005；若 AU-ARB-3 终裁方案 B，顺延继承不受影响）**；**③ 迁移器归属随 Asset 面**（A-ARB-5 方案 B 先例）。**撞号冲突注记（R2 增补）**：.knav 与 Audio AU-ARB-3 已主张的 0x0002_0005 存在登记序冲突线索，指向 **AU-ARB-3 工单**一并落账消解（登记序规则下编号归属由 Asset §7 批处理落账定序，顺延继承机制保证冲突不阻塞本登记）；**本工单不勘误 Audio 侧主张、不进人工仲裁、不构成对 AU-ARB-3 的裁决**。随 Asset 下一版批处理回填 |

> 工单移交：以上工单由 engine-architecture-guardian 收集为权衡工单；**NV-ARB-1/2/3/4 已于 2026-11-29 人工决议（NV-1=A / NV-2=C / NV-3=A / NV-4=①A，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md；宪法升 v1.5：MemTag v1.2 九新 Tag + THR-R06 三增补）并结项**（NV-4② 查询线程放宽子项除外——随叶子拆分另行评估）；NV-ARB-5/6/7/8 为文档维护/确认批处理项（均非裁决项）。全部工单不触碰：MemTag 既有枚举值（NV-2 经新增值通道 v1.2 落定，既有 11 值零改动）、Event ABI 冻结面（NV-4①A 轮询落定——零事件发布面为终态）、THR-R02 v2（E-ARB-5 已决议面——本模块无 ECS 组件写路径，不复用不外溢其授权口径）。

---

## 自查记录（生成侧，随文档归档）

- **章节完整性**：§0~§9 十节全有；14 项必备内容逐项落位——§0 评审记录（R1 通过 + R2 核销轮次行 + R3 决议回填行）/§1 定位与边界（1.2 明确不做逐条禁项 + 几何注入边界与注入形态显式登记）/§2 对外 API 契约（签名级 + 逐签名线程标注 + ABI 档位标注 + §2.7 ABI 总表 + §2.6 错误码段 0x0011 顺延申请含 0001~0009 全段子表）/§3 数据模型与所有权、生命周期、指针引用约束（3.1~3.2，含 NavGenerationSlot 代际解析结构落档 + BuildRecord 烘焙期承载结构落位 + maxConcurrentBuildJobs 模块自持排队落档）/§4 关键时序（4.1 初始化/4.2 每帧/4.3 异步/4.4 销毁）/§5 异常失败路径与降级（含 0x0011_0009 直引口径）/§6 性能预算（预算表 + 热点 + 风险 + 压测）/§7 序列化/持久化规则（烘焙产物归 Asset 持久化面 + 双登记口径 + 零文件 IO 显式声明 + .knav 编号顺延登记序规则）/§8 测试清单（正常/边界/异常/并发/性能/合规六类）/§9 遗留待决策点（方案级候选，NV-1/2/3/4 已决议标注）；
- **依赖边与 DAG 一致**：出边仅 Navigation→Core/Math/Asset + Navigation→Profiler（显式允许观测边，**三处权威源逐一实证在位**：01 §3.1 行 / global_deps.md 行 / yaml dag_edges 行）；无 Scene/Renderer 出边（DEP-R11 宪法字面 + banned_edges 机读）；无新增边（App→Navigation 三处权威源均未登记已实证，NV-ARB-1 人工确认前置，未自行改边、未声称"已在 DAG"——R2 状态记录；**R3：NV-1 已决议 = 方案 A，边维持未登记即终态，§1.3 落定注记已同步，边集零改动**）；R2/R3 修订均未触碰任何边集；
- **场景/实体关联划界（NW 同构）**：寻路结果值语义输出、实体应用归上层（§1.2/§3.1 禁止持有条目/§8 零实体标识字段扫描用例三层落位）；零 Scene/实体遍历、零实体复制类机制；
- **冻结面触碰核查**：MemTag v1.1（NV-ARB-2 走新增值通道，不触碰既有枚举——**R3：经 v1.2 新增值通道落定 Tag=Navigation，既有 11 值零改动**）、Event ABI（零事件发布面，候选 B 仅为 NV-ARB-4 留档候选不预设——**R3：NV-4①A 轮询落定，零事件发布面为终态**）、THR-R02 v2/E-ARB-5（不复用不外溢——本模块无 ECS 组件写路径，§4 头注显式声明）、DEP-R08（NV-ARB-3 落定 = 方案 A 零第三方依赖，白名单零改动）——R2/R3 修订均未触碰任何冻结面既有值；
- **PF-ARB-lessons 三条教训自查**：①跨模块调用点（Profiler 打点）已按守卫形态登记并纳入 §8 合规扫描；②先例引用逐一核对放行状态与方向（G-ARB-20261128-1=推荐留档非已决议、A-ARB-5 方案 B=已决议、NW-ARB-5 方案 A=放行、R-ARB-6+S-ARB-5=已决议否决借 Temp、C-ARB-6 不引用不外溢、AU-ARB-3=登记序先主张方仅作撞号注记指向不作裁决引用）；③零虚构跨模块设施（本模块零"经 Core XXX"表述——文件 IO/消息队列/线程创建权/限流原语/代际管理器均未引用：烘焙限流面 = 模块自持 Queued 队列、代际解析结构 = 模块自持 NavGenerationSlot，Core JobSystem 仅按既有契约面 Core §4.4 引用，§8 合规表含零虚构设施扫描项）；
- **R2 核销自查（六项逐条闭环）**：P1-1 撞号勘误（§7/§9 NV-ARB-8 编号改顺延登记序规则 + 撞号冲突注记指向 AU-ARB-3，无对 Audio 侧勘误、无仲裁、无裁决）；P1-2 0x0011_0009 PathNotFound 补登并三处同步（§2.6 子表/§2.7 ABI 表/§5 降级表）；P2-1 NavGenerationSlot 模块自持原子代际槽落名落档（§3.1，对齐 Asset 同族形态，[Game] 写/[Any] 读结构性依据显式）；P2-2 §1.2 双重否定笔误勘误为"零文件 IO"；P2-3 NV-ARB-8 批处理范围补全（Asset §2.2 形态登记 + §7 子格式登记 + 迁移器归属 Asset 面，双登记口径）；P2-4 BuildRecord 落位（§3.1，三签名归属声明）+ maxConcurrentBuildJobs 模块自持排队落档（§3.2/§4.3/§4.4，Core JobSystem 无限流原语自查口径）；模块边界、DAG 边集、NV-ARB-1/2/3/4 waiting-arbitration 口径零触碰；
- **R3 批次决议回填自查（2026-11-29）**：NV-1=A（§1.3/§4.1/§9 落定注记，边维持未登记即终态）/NV-2=C（§3.2/§4.3/§5/§6/§8/§9 落定 Tag=Navigation，Core §2.3 v1.2 对齐）/NV-3=A（§9 落定，DEP-R08 白名单零改动）/NV-4=①A（§4.2/§9 落定，零事件发布面终态；②查询放宽子项维持登记）；四项决议均标注归档来源 docs/arbitration_records/MODULE-BATCH-ARB11-19.md（2026-11-29）；模块边界、DAG 边集、冻结签名、既有 MemTag 枚举值零改动；无越界改动、无代码；
- **零代码核查**：全文无 C++ 代码/shader/CMake（伪签名为 Core §2 记法约定的意图级描述）；无 error_segments 自行回填、无 Asset 登记表自行回填、无 DAG 边自行修改。
