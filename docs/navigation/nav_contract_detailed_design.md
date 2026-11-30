# Navigation 叶子详设：NV-1 契约与错误码基座（nav_contract）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[navigation_module_detailed_design.md](../navigation_module_detailed_design.md) v2.1 §2.1~§2.7（类型/枚举/错误码段/ABI 总表）· 拆分：[split_L1.md](split_L1.md) §3 NV-1 行（层内唯一类型定义点，零层内出边）
> 宪法锚点：DEP-R11（Scene/Renderer 字面禁令）· DEP-R01（未登记即违规）· MEM-R01/R05 · THR-R01（逐 API 线程标注）· MemTag v1.2（Tag=Navigation，NV-ARB-2=C）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈260 行（**≤500 达标，零豁免**）

## 内化决议清单（工单包⑰，归档 [docs/arbitration_records/MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)，2026-11-29）

| 决议 | 落定值 | 本叶承接点 |
|---|---|---|
| NV-ARB-1=A | App→Navigation 边维持未登记（终态），消费面经服务接口注入承接 | 服务接口抽象定义落位本叶（仅接口形态，不引入静态边，§2.6） |
| NV-ARB-2=C | MemTag=Navigation（Core §2.3 v1.2，宪法 v1.5） | 本叶零堆分配面（纯类型/常量/纯函数），记账义务 = 空集（§6） |
| NV-ARB-3=A | v1 自研，零第三方依赖（DEP-R08 白名单零改动） | 禁止清单封口：第三方导航库零引用 |
| NV-ARB-4=①A | 轮询拉取主通道，零 Event ABI 触碰（零事件发布面终态）；②查询线程放宽未决议维持登记 | 禁止清单封口：事件/回调原语零引用；NavBuildState 枚举为轮询读侧契约 |
| 撞号收口 | 0x0002_0005 登记序 Audio 在先（AU-ARB-3 已主张）；navigation .knav 子格式编号顺延勘误，changelog 收口规则落账（NV-ARB-8 批处理承接） | 本叶错误码段 0x0011 为模块自有段，与 0x0002 子格式编号无交集；§7 登记注记不预设编号 |
| 0x0011 段含 0009 | 0001~0009 全集（0009 PathNotFound R2 补登，三处同步：§2.6 子表/§2.7 ABI 表/§5 降级表）已落定 | 本叶落名 0x0011 段映射唯一权威面（§2.5） |
| NavGenerationSlot | 模块自持原子代际槽（非 Core 设施，PF-ARB-lessons 教训③） | Handle 语义契约级引用 MEM-R04，解析结构归属 NV-2，本叶仅句柄类型定义 |
| BuildRecord+Queued | 自持排队（Core JobSystem 无限流原语，零虚构设施） | NavBuildState.Queued 枚举值为自持排队承载态的字面表达 |
| 零文件 IO | R2 勘误口径，落盘/加载归 Asset/工具链 | 禁止清单封口：文件 IO 原语零引用 |
| 代际校验解析结构 | NavGenerationSlot（[Game] 写 / [Any] 读，THR-R03） | NavMeshHandle 语义注记指向 NV-2 落名结构 |

---

## 1. 模块定位与边界

### 1.1 单一职责

Navigation 模块全部对外契约的**层内唯一类型定义点**：POD 值类型集、NavBuildState 枚举、NavConfig 字段集与入口校验规则、NavAgentParams 可行域校验原语、错误码 0x0011 段映射、服务接口抽象定义。零算法状态、零存储结构、零层内出边——被 NV-2~NV-7 单向消费。

### 1.2 做什么 / 不做什么

- **做**：
  - POD 类型定义（NavGeometryChunk/NavBuildDesc/PathPoint/PathView/NavRayHit/ProjectedPoint/NavAgentParams/NavConfig/FindPathDesc/NavStats），PathPoint **无实体标识字段**（零实体复制类机制的结构证明点，详设 §3.1 禁持条款的字面承载）；
  - NavBuildState 枚举（v1-frozen，对照 Asset LoadState 同族形态；Queued 值 = BuildRecord+Queued 自持排队承载态）；
  - NavConfig 字段集（v1-evolving 只增）与 Init 入口配置合法性校验规则（cellSize≤0 / 可行域自相矛盾 → 失败不进入服务态）；
  - NavAgentParams 可行域校验原语（radius≤0 / maxSlopeDeg 越界 → 0x0011_0003 判定依据，供 NV-3 BeginBuild 入口调用）；
  - 错误码 0x0011_xxxx 0001~0009 全段子表映射（通用错误复用 Core 0x0001 段不经此表）；
  - 服务接口抽象定义（NV-1=A 方案 A 落位锚点：Init/烘焙/查询/注册消费面的抽象方法面，v1-frozen 签名为唯一实现锚点）；
  - 几何输入预校验原语（空块/索引越界/3 倍数违约/退化面超阈 → 0x0011_0002 判定依据，供 NV-3 调用）。
- **不做**：任何状态存储与翻转（BuildRecord/Record 归 NV-2/NV-3）、任何几何算法（归 NV-4/NV-5/NV-6）、实例表/句柄表/代际槽结构（归 NV-2）、服务接口对象构造与挂载（归 NV-7）、错误码段跨模块登记回填（权威位置 Core §2.2，NV-ARB-6 批处理工单承接，本叶不自行回填）。

### 1.3 允许依赖

- 层内：**零出边**（纯契约底座，被依赖方）；
- 模块级：Core（Result/ErrorCode 分段约定、Handle 语义 MEM-R04 契约级引用）、Math（Vec3/AABB/Ray 值类型）；
- **Asset/Profiler 符号零引用**（契约叶无持久化与观测面）。

### 1.4 禁止依赖 / 禁止调用清单

- NV-2~NV-7 任何内部符号（被依赖方，禁止反向 include）；
- Scene/Renderer/ECS/Entity/Transform/组件类一切符号（DEP-R11 宪法字面禁令 + banned_edges 机读条目 `Navigation → [Scene, Renderer]`）；
- RAHI/Physics/Animation/Audio/UI/Network/Input/Localization/Streaming/Editor（无边即禁全集，DEP-R01）；
- App/装配内部符号（NV-1=A 方案 A：边维持未登记，服务接口仅形态定义，零静态直调）；
- 文件 IO 原语（零文件 IO 勘误口径）；第三方导航库（NV-ARB-3=A）；实体标识字段任何形态；事件/回调/通知原语（NV-ARB-4=①A 零事件面终态）；
- JobSystem/线程创建/原子可变状态（纯契约面零执行权）。

---

## 2. 对外公开 API 契约

> 本叶为**模块内唯一契约定义点**：对外（跨模块）面 = 服务接口抽象（经服务注入交付，NV-1=A）；模块内面 = NV-2~NV-7 消费的类型/枚举/校验原语/错误码映射。零实现代码（伪签名为 Core §2 记法约定的意图级描述）。

### 2.1 POD 值类型（v1-frozen 布局面）

```
type NavGeometryChunk { span<const Vec3> vertices; span<const u32> indices }
                                          // [数据面]；值语义借视图；indices 3 倍数约束
type NavBuildDesc { span<const NavGeometryChunk> chunks; NavAgentParams agent; AABB buildBounds }
                                          // v1-frozen 布局；chunks v1 静态几何单类型，
                                          //  区域代价标记面 = v1-evolving 候选（NV-ARB-3 联动）
type PathPoint { Vec3 position }          // POD；无 entity/id 字段（零实体标识结构证明）
type PathView { span<const PathPoint> points; f32 totalLength }
                                          // 输出驻留调用方 FrameArena，帧末失效（MEM-R02）
type NavRayHit { bool hit; f32 t; Vec3 position; Vec3 normal }
                                          // hit=false 时 t/position/normal 无意义（对齐 Math RayHit 约定）
type ProjectedPoint { Vec3 position; u32 polyRef }   // 贴面投影结果
```

### 2.2 枚举（v1-frozen）

```
enum NavBuildState : u8 { Queued, Building, Ready, Failed, Cancelled }
                                          // 对照 Asset LoadState 同族形态；Queued = 模块自持
                                          //  排队承载态字面（BuildRecord+Queued 决议内化）
type NavAgentParams { f32 radius; f32 height; f32 maxClimb; f32 maxSlopeDeg }
                                          // 烘焙期可行域过滤参数；随 NavBuildDesc v1-frozen
```

### 2.3 配置与查询描述类型（v1-evolving 只增面）

```
type NavConfig { f32 cellSize; f32 cellHeight; NavAgentParams agent;
                 u32 maxPathPoints; u32 maxConcurrentBuildJobs; u64 meshResidentBytesCap }
                                          // v1-evolving（只增不改）；maxConcurrentBuildJobs =
                                          //  自持限流队列上限字面
type FindPathDesc { u32 maxPoints }       // v1-evolving（只增）；区域代价模型参数面候选登记
type NavStats { u32 instanceCount; u64 residentBytes; u32 activeBuilds;
                u64 totalBakes; u32 pathNotFoundCount; f64 lastBakeMs }   // v1-evolving
```

### 2.4 校验原语（纯函数，无状态）

```
fn ValidateNavConfig(NavConfig) -> ErrorCode
                                          // [Game]（Init 入口调用点）/ [Any]（无状态纯函数）
                                          //  零共享可变状态）；cellSize≤0 / cellHeight≤0 /
                                          //  agent 可行域自相矛盾 / maxPathPoints==0 → 具名错误；
                                          //  通过 → 0（通用段成功值）
fn ValidateAgentParams(NavAgentParams) -> ErrorCode
                                          // [Any]；radius≤0 / height≤0 / maxClimb<0 /
                                          //  maxSlopeDeg 越出 [0,89] → 0x0011_0003 判定依据
fn ValidateGeometry(span<const NavGeometryChunk>, AABB buildBounds) -> ErrorCode
                                          // [Game]（BeginBuild 入口调用点）；空块集/单块空顶点/
                                          //  索引越界/索引非 3 倍数/顶点数超限/退化面占比超阈/
                                          //  bounds 非法 → 0x0011_0002 判定依据
fn ValidateBuildBounds(AABB) -> ErrorCode // [Game]；空/反转/超限包围盒 → 0x0011_0002 判定依据
```

### 2.5 错误码 0x0011_xxxx 段映射（唯一权威面，v1-frozen）

> 分段权威登记位置 = Core 详设 §2.2 错误码分段登记表（勿混引 Core §7 schemaId 表）；批处理回填 = NV-ARB-6 工单（非本叶产物，本叶不自行回填 Core 侧登记表/engine_rules.yaml）。通用错误（InvalidParam/NotFound/OutOfMemory/CorruptData）复用 Core 0x0001 段不经此表。

```
0001 BuildFailed          // 烘焙执行失败（体素化/区域划分阶段内部失败——OOM 注入等）
0002 InvalidGeometry      // 几何输入非法（空块/索引越界/3 倍数违约/数量超限/退化面超阈）
0003 AgentParamsInvalid   // 代理参数越出可行域
0004 NavMeshNotReady      // 查询时目标实例未就绪（State 未到 Ready / 注册校验中）
0005 AlreadyFinished      // 终态 BuildHandle 的 Cancel 幂等回执（不告警）
0006 OutOfRange           // 查询起终点越出网格覆盖包围盒（合法领域边界，非告警级）
0007 CapacityExceeded     // meshResidentBytesCap 超限拒绝注册
0008 NavMeshFormatInvalid // blob 魔数/版本/摘要校验失败（格式契约违约，区别于通用段 CorruptData）
0009 PathNotFound         // FindPath 网格内不可达（合法领域结果非告警；三向区分：0006 越出
                          //  包围盒 / 通用段 NotFound 实体资源缺失 / 0009 覆盖范围内拓扑不可达；
                          //  触发面同步 = 顶层详设 §2.6 子表 + §2.7 ABI 表 + §5 降级表三处已同步）
```

### 2.6 服务接口抽象定义（NV-1=A 方案 A 承载锚点）

```
interface INavService {                   // 仅接口形态定义；v1-frozen 签名 = 唯一实现锚点；
                                          //  接口对象构造与挂载归 NV-7（§1.2 不做项）；
                                          //  App/装配持抽象指针调用，Navigation 模块零反向感知
  fn Init(NavConfig) -> Result<void>      // [Game]
  fn BeginBuild(NavBuildDesc) -> NavBuildHandle        // [Game]
  fn GetBuildState(NavBuildHandle) -> NavBuildState    // [Any]
  fn FindPath(NavMeshHandle, Vec3, Vec3, FindPathDesc, FrameArena&) -> Result<PathView>  // [Game]
  fn RegisterNavMesh(span<const u8>) -> Result<NavMeshHandle>  // [Game]
  fn Shutdown()                           // [Game]
}
                                          // 注：接口方法集为模块对外签名面的聚合视图；
                                          //  完整签名权威面 = 顶层详设 §2.1~§2.5（本叶不复制
                                          //  全量签名，防双源漂移——漂移时以顶层详设为准）
```

- **线程约束**：类型/枚举定义本身无线程面；校验原语逐 API 已标注（[Game] 调用点 / [Any] 无状态纯函数）；服务接口方法线程标注逐字继承顶层详设 §2 各签名标注，跨线程调用未标注接口须走消息队列（THR-R01 总则）。
- **ABI 稳定标记**：§2.1/§2.2 POD 布局与枚举 = **v1-frozen**；§2.3 三类型字段 = **v1-evolving（只增不改）**；§2.4 校验原语签名 = v1-frozen（判定阈值细节 internal）；§2.5 段编号 0001~0009 = v1-frozen；§2.6 接口形态 = v1-frozen（方法集只增通道随顶层详设 evolving 面）；NavConfig 初值/校验阈值/退化面占比阈 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
本叶无自有可变数据结构（纯契约面）：
- POD 类型全部值语义（span 为借视图，所有权归构造方——NavGeometryChunk 借视图生命周期
  契约 = BeginBuild 入口深拷贝完成后即可释放源数据，宿主面归 NV-3 copyBuffer）；
- 错误码映射 = 编译期常量表（零运行时分配、零可变状态）；
- 服务接口抽象 = 纯形态定义，无实例数据（实例归 NV-7）。
```

- **所有权**：无（全部类型为值语义/借视图定义，零 Owner 角色）；
- **生命周期**：类型定义生命周期 = 编译期；校验原语调用即算即弃，无跨调用状态；
- **指针/引用约束**：
  - PathPoint/PathView 结构内**禁止出现任何实体标识字段**（结构级封口——合规扫描"零实体标识字段"的本叶证明点）；
  - span 借视图禁止跨其契约生命周期缓存（NavGeometryChunk 深拷贝后源即失效、PathView 帧末失效）；
  - 服务接口抽象禁止携带任何模块内部结构指针（纯抽象形态，防 NV-1 反向感知 NV-2~NV-7）。

---

## 4. 关键时序流程

- **初始化**：本叶无独立初始化时序（零状态）；NV-7 Init 经服务注入调用链抵达时，第一步调 ValidateNavConfig（NV-1 校验原语）——失败则 NV-7 不进入服务态；
- **每帧更新**：无（零帧钩子、零被调度 System）；
- **异步**：不适用（零异步面；NavBuildState 枚举仅供 NV-3 翻转与上层轮询读）；
- **销毁**：无（零资源持有）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| NavConfig 校验失败（cellSize≤0/可行域自相矛盾/上限为零） | ValidateNavConfig → 具名错误码；NV-7 Init 失败不进入服务态 | 启动期失败，无降级（配置修复归上层） |
| NavAgentParams 越出可行域 | ValidateAgentParams → 0x0011_0003；NV-3 BeginBuild 入口拦截，Job 不启动 | 上层修正注入参数重试；不崩溃 |
| 几何输入非法 | ValidateGeometry/ValidateBuildBounds → 0x0011_0002；同上 | 同上 |
| 错误码编号冲突/误用 | 本叶映射表为唯一权威面，编号 0001~0009 v1-frozen；段回填归 NV-ARB-6 | 文档维护工单，非运行时路径 |
| 服务接口方法集与顶层详设签名漂移 | 注记以顶层详设 §2 为权威面（§2.6 注）；漂移 = 评审拦截项 | 评审期修正，无运行时面 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| ValidateNavConfig / ValidateAgentParams | O(1)，≤1µs | Init/BeginBuild 一次性调用点，非稳态热点 |
| ValidateGeometry | O(索引数) 线性扫描，≤0.1ms @50MB 注入量级 | BeginBuild 提交点预算的校验分量（顶层详设 §6 深拷贝预算内摊） |
| 本叶运行时内存 | **零堆分配**（常量表编译期；纯函数零状态） | MEM-R05 同口径；MemTag 记账义务 = 空集（NV-ARB-2=C 内化：模块记账 Tag=Navigation，本叶分配面为空即零记账） |

- **热点**：无（校验原语为提交点一次性路径，非稳态热点）；
- **复杂度**：全部原语 O(n)（n=输入规模）以内，零嵌套分配；
- **压测指标**：不设独立压测项（并入 NV-3 BeginBuild 提交点预算回归：校验 + 深拷贝 ≤0.5ms @50MB）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（纯契约面，零 IO、零序列化）；
- 关联登记：① 0x0011 段批处理回填归 NV-ARB-6（Core §2.2 + engine_rules.yaml，本叶不自行回填）；② NavMeshData 资源形态 + .knav 子格式登记归 NV-ARB-8（Asset §2.2 形态行 + Asset §7 子格式行 + 迁移器归属 Asset 面）；**.knav 编号 = 下一可用顺延号，撞号收口口径 = 0x0002_0005 登记序 Audio 在先（AU-ARB-3 已先按登记序主张），navigation 子格式编号顺延勘误，changelog 收口规则落账——本叶不预设编号、不裁决归属**；
- blob 版本头契约（magic/版本/摘要字段的字节级布局）归 NV-2 编解码伴随面，本叶仅定义 NavBuildState/句柄等值语义类型。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 合法 NavConfig（默认值/极值内）通过；合法 NavAgentParams 通过；合法几何块集（盒形/带洞/多层顶点集）通过；0x0011 段映射表 0001~0009 全集编号与顶层详设 §2.6 逐字对账 |
| 边界 | cellSize==0 / cellHeight==0 / maxPathPoints==0 / maxConcurrentBuildJobs==0 → 各自具名拒绝；maxSlopeDeg==0 与 ==89 边界通过、==90 拒绝；单三角形几何（3 索引）通过；索引数==0（空块）→ 0002 判定；退化面占比恰在阈值 → 通过（边界含） |
| 异常 | 可行域自相矛盾（maxClimb>height）→ 拒绝；索引越界/非 3 倍数/反转 bounds → 0002 判定依据；负 radius → 0003 判定依据 |
| 并发 | ValidateGeometry 多线程并发调用同输入只读无共享状态（TSAN 干净——[Any] 标注的结构性依据验证） |
| 合规 | 零实体标识字段扫描（PathPoint/PathView 结构内无 entity/id 引用字段）；零层内出边 include 扫描（NV-2~NV-7 符号引用 = 0）；DEP-R11 + 无边即禁全集符号扫描；零文件 IO 符号；零事件/回调原语符号（NV-ARB-4=①A）；零第三方导航库符号（NV-ARB-3=A）；零可写全局状态扫描（纯契约面证明） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

> 以下均为本叶 internal 面（不触碰模块边界、DAG 边集、冻结签名与宪法禁边），可判定倾向；涉及冻结面/宪法触碰的候选不预设结论。

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NV-CTR-1 | 服务接口抽象形态：C++ 虚接口类 vs 函数指针集（C ABI 风格） | A=虚接口类（聚合转发清晰，NV-7 构造简单）；B=函数指针集（ABI 更稳，但 NV-7 挂载样板多） | NV-7 挂载实现、App 注入消费面 | 倾向 A（v1 单实现方，虚接口够用；B 留作多实现方出现时演进项） |
| NV-CTR-2 | 校验原语阈值表达：编译期常量内联 vs NavConfig 可配阈值（退化面占比等） | A=常量内联（面最小，v1-frozen 签名零改动）；B=可配阈值（灵活但 NavConfig v1-evolving 面膨胀） | NV-3 入口校验、NavConfig 字段集 | 倾向 A（B 作为 v1-evolving 只增候选登记，不预设采纳） |
| NV-CTR-3 | 错误码映射载体：switch 具名函数 vs 段内常量 + 偏移计算 | A=具名常量 + 直接字面（可读性高、机读扫描友好）；B=段基址+偏移宏（少维护项，但字面性弱） | 全层错误码使用、§8 合规扫描 | 倾向 A |
| NV-CTR-4 | ValidateGeometry 退化面判定时机：入口逐面扫描 vs 烘焙期体素化阶段滞后判定 | A=入口判定（失败前置，Job 零启动开销）；B=滞后判定（省提交点扫描，但失败语义后移） | NV-3 编排、0002 触发时点 | 倾向 A（与顶层详设 §5"入口校验 → Job 不启动"表述一致） |
