# Navigation 模块 · 第一层拆分文档（split_L1）

> 上位文档：[navigation_module_detailed_design.md](../navigation_module_detailed_design.md) v2.1（R1 通过 + R2 核销 + R3 工单包⑰决议回填：**NV-1=A（无边服务注入）/ NV-2=C（MemTag=Navigation）/ NV-3=A（v1 自研）/ NV-4=①A（轮询拉取主通道）**）
> 依赖规则权威：[01_modules_dag.md](../01_modules_dag.md) §3.1 + [global_deps.md](../global_deps.md) v1.4（`navigation: [core, math, asset, profiler]`；profiler 为显式允许观测边；App→Navigation 维持未登记 = NV-1 方案 A 终态，App 消费面经服务接口注入承接）
> 拆分者：module-splitter　状态：**v1.0 待 engine-architecture-guardian 校验**（依赖方向、循环依赖、粒度合理性）
> 约束遵守声明：本文档只做拆分（职责边界 + 禁止清单 + 行数预估），不设计 API 细则、不写时序、不写代码；层内依赖全部落在父模块 DAG 允许集合内（global_deps v1.4 四边）；DEP-R11 宪法禁边（Scene/Renderer）在全部叶子禁止清单显式封口。

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1 —— Navigation = "几何输入 → 网格烘焙 → 路径点序列输出"的纯几何领域服务；不理解实体、不理解场景组织、不理解移动集成；寻路结果为值语义输出，实体应用归上层（NV-1=A 服务注入承接）。
2. **天然断层**：详设内容存在五条低耦合轴线，按"数据/职责"切分（非按文件位置）：
   - **契约轴**（§2 全部签名/类型/错误码段 0x0011）：POD 布局、NavBuildState 枚举、NavConfig 校验、服务接口抽象定义——层内唯一类型定义点，零算法状态；
   - **实例存储轴**（§2.3 + §3.1）：NavMeshStore / Record / NavGenerationSlot 原子代际槽 / blob 校验与编解码 / ExportBaked / 常驻字节记账——单一实例数据 Owner，代际写侧唯一执行点所在；
   - **烘焙编排轴**（§2.2 + §3.2 + §4.3）：BeginBuild 入口深拷贝、BuildRecord、模块自持 Queued 限流队列、JobSystem 提交/取消、GetBuildState/GetBuildFailure 轮询面、TakeBuildResult 唯一发布点——纯编排面，不含任何几何算法；
   - **烘焙算法轴**（§4.3 Job Worker 内联段 + §6 热点）：体素化 → 区域划分 → 轮廓提取（几何栅格化链）与 tile 多边形网格 → 邻接合并 → 连通性自检 → 空间索引（网格构建链）——两段管线间以中间数据结构单向衔接，各自独立成叶（合并超 500 行风险显性，预拆两叶而非赌单叶内再拆）；
   - **查询轴**（§2.4 + §5 竞态行 + §6 前三行预算）：A* 寻路、RaycastNav、ProjectPoint——对 baked 只读不可变数据面（§3.2 契约）的无锁查询，与烘焙编排零共享可变状态。
   - 另有横切面**模块生命周期与观测**（§4.1 Init / §4.4 关停 THR-R09 / §2.5 观测 / §8 合规扫描核账点），独立成叶收敛 Init/Shutdown 唯一入口与服务接口注入挂载点。
3. **工单包⑰决议对拆分的影响**（归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md）：
   - **NV-1=A（无边服务注入）**：不设 App 直调适配子块——服务接口抽象定义落位契约叶（NV-1），接口对象构造与注入挂载落位生命周期叶（NV-7）；全层零"App 已登记边"表述；
   - **NV-2=C（MemTag=Navigation）**：不设独立记账子块——Tag 落位为模块级约定（见 §2 MemTag 落位段）；
   - **NV-3=A（v1 自研）**：不设第三方库桥接/符号隔离子块——体素化+poly mesh+A* 全自研拆分归烘焙算法两叶与查询叶，DEP-R08 白名单零改动；
   - **NV-4=①A（轮询拉取主通道）**：不设事件推送子块——零 Event ABI 触碰为终态；GetBuildState 轮询面归烘焙编排叶（NV-3），①B 已决议不采纳（留档关闭）。
4. **NV-ARB-4② 未决议项（查询线程放宽）登记随本次叶子拆分评估**：FindPath [Game]→[Any] 放宽评估面落位查询叶（NV-6，见叶内登记段）；RaycastNav/ProjectPoint 本就 [Any] 不受影响；放宽与否不改变叶边界（仅改 NV-6 叶内线程标注口径），落定后叶内修订、无需重拆。
5. **粒度务实原则**：详设 373 行，含烘焙管线体量（体素化/区域/轮廓/tile mesh/合并/空间索引/A*），预估业务 C++ 总量 ≈2010 行；**7 叶子为合理区间，全部 ≤500 行，无需 split_L2**。烘焙算法若预判单叶则达 ~650 行超限——预拆体素化链/网格构建链两叶即为对 500 行停止条件的提前履约，非强行切割（两段管线以中间结构单向衔接，耦合度低）。

## 2. 子模块总览

| # | 子模块 | 标记 | 预估业务 C++ 行数 | 是否豁免 |
|---|---|---|---|---|
| NV-1 | 契约与错误码基座（nav_contract） | 【叶子，停止拆分进入精细设计】 | ~260 | 否 |
| NV-2 | 网格实例存储与句柄生命周期（navmesh_store） | 【叶子，停止拆分进入精细设计】 | ~300 | 否 |
| NV-3 | 烘焙编排与自持限流队列（build_scheduler） | 【叶子，停止拆分进入精细设计】 | ~300 | 否 |
| NV-4 | 体素化与可行域栅格链（voxelizer） | 【叶子，停止拆分进入精细设计】 | ~300 | 否 |
| NV-5 | tile 多边形网格构建与空间索引（poly_mesh_builder） | 【叶子，停止拆分进入精细设计】 | ~350 | 否 |
| NV-6 | 寻路查询核心（path_query） | 【叶子，停止拆分进入精细设计】 | ~300 | 否 |
| NV-7 | 模块生命周期、观测与服务注入挂载（module_lifecycle） | 【叶子，停止拆分进入精细设计】 | ~200 | 否 |

合计 ≈2010 行。**全部叶子 ≤500 行，满足停止条件，无需 split_L2；无拆分豁免项。**

内部依赖关系（Navigation 层内，仅允许单向；**记法统一：A→B = A 依赖 B**，箭头指向被依赖方）：

```
契约底座（NV-1 为层内唯一类型定义点，零层内出边）：
NV-1 (契约与错误码基座) ◀── 被以下各叶消费 ──
  NV-2 → NV-1（POD 类型/错误码映射）
  NV-3 → NV-1（NavBuildState/句柄/配置类型）
  NV-4 → NV-1（NavAgentParams/buildBounds 值类型）
  NV-5 → NV-1（错误码映射）
  NV-6 → NV-1（FindPathDesc/PathView/NavRayHit 值类型）
  NV-7 → NV-1（NavConfig/服务接口抽象定义）

烘焙链（单向三层，编排不含算法）：
NV-3 (烘焙编排) → NV-4 (体素化链)        # tile Job 调体素化/区域/轮廓纯函数
NV-3 → NV-5 (网格构建链)                 # tile Job 与 merge Job 调网格构建纯函数
NV-5 → NV-4 (中间数据结构)               # 消费体素场/区域图/轮廓集（NV-4 落名的 internal 中间类型）

发布与查询接缝：
NV-3 → NV-2 (实例存储)                   # TakeBuildResult 唯一发布点：注册进实例表 + 代际落地
NV-6 (查询核心) → NV-2 (实例存储)        # 经句柄代际校验取 baked 只读视图（唯一数据供给缝）
NV-6 → NV-1（值类型）

生命周期编排：
NV-7 (生命周期) → NV-2 (存储)            # 关停期逐项 Unregister（代际递增）
NV-7 → NV-3 (烘焙编排)                   # 关停期 Queued 队列排空 + 在飞取消/有界等待
NV-7 → NV-6 (查询核心)                   # 关停无查询等待动作，仅 Stats 收口与打点面登记
```

层内边集 = {NV-2→NV-1, NV-3→NV-1, NV-3→NV-2, NV-3→NV-4, NV-3→NV-5, NV-4→NV-1, NV-5→NV-1, NV-5→NV-4, NV-6→NV-1, NV-6→NV-2, NV-7→NV-1, NV-7→NV-2, NV-7→NV-3, NV-7→NV-6}——全部单向，无环。**NV-1 为纯契约底座（零层内出边）**；NV-2 为查询/发布唯一数据供给缝；NV-4→NV-5 为烘焙链内唯一算法级边（经 internal 中间类型，不外溢契约面）。

**MemTag=Navigation 落位（NV-2 方案 C，宪法 v1.5 MemTag v1.2 枚举）**：模块级约定 = 本模块一切自有分配面记账 **Tag=Navigation**，分配点全量清单（核账锚点）：① NV-3 的 copyBuffer（BeginBuild 入口一次性深拷贝宿主）与 tileBuffer 集（烘焙终态即释放，§3.2）；② NV-2 的 baked 只读驻留 OwnedBuffer + 实例表/句柄表/烘焙槽表 Init 预分配 + 常驻字节记账（受 meshResidentBytesCap 硬顶，超限拒绝注册 0x0011_0007）；③ NV-5 的空间索引结构（随烘焙产物生成的一次性构建分配，非查询路径稳态分配）；④ NV-6 查询输出驻留调用方 FrameArena（MEM-R02 帧内重置；**查询路径稳态零堆分配 = MEM-R05，Arena 分配不另记账**）。NV-1/NV-4/NV-7 设计为零堆分配面（NV-4 栅格中间缓冲经调用方传入的 Module 自有分配口径，随 tileBuffer 记账归 NV-3 提供面）。MemTag 合规扫描（详设 §8"MemTag 全量归属扫描"）以"仅 Tag=Navigation"在 NV-7 观测面核账。

**烘焙轮询面落位（NV-4①方案 A）**：轮询主通道唯一落位 = **NV-3**——GetBuildState（[Any]，O(1)，读 BuildRecord.state 原子 u8 槽，THR-R03 可见性契约）/ GetBuildFailure（[Any]）/ CancelBuild（[Game]）三签名读写侧载体均落 NV-3 持有的 BuildRecord；上层同步点轮询感知 Ready → TakeBuildResult（NV-3 调 NV-2 注册发布）。**零事件发布面**（①B 不采纳留档关闭）：全层任何叶子禁止引入事件/回调/通知原语。

**FindPath 查询接缝落位**：查询唯一数据供给缝 = **NV-6 → NV-2**（NavMeshHandle 经 NavGenerationSlot 代际校验 → 取 Record.baked 只读不可变视图 + NV-5 预构建空间索引只读使用）；查询侧对 baked 零写入（§3.2 不可变性契约）、无锁、稳态零堆分配。NV-6 不触碰烘焙链任何符号（NV-3/NV-4/NV-5 私有面隔离）；烘焙侧不调用查询符号。**NV-ARB-4② 放宽评估登记**：FindPath 因 arena 契约默认 [Game]（详设 §2.4），放宽至 [Any] 的评估以 NV-6 为唯一落位叶（涉及调用方 arena 线程归属与 FrameArena 线程安全口径核对），本拆分层不裁决、不预设放宽，随 NV-6 精细设计评估后单独提请。

**NavSys 服务接口注入落位（NV-1=A 方案 A）**：①**抽象接口定义落位 NV-1**（服务接口抽象 = Init/烘焙/查询/注册消费面的抽象方法面——仅接口形态定义，v1-frozen 签名即其唯一实现锚点，不引入静态依赖边）；②**接口对象构造与挂载落位 NV-7**（Init 成功进入服务态后构造服务接口对象并交付装配系统注入承接——G-ARB-20261128-1 推荐方案 B 承载形态；App/装配层持抽象接口指针调用，Navigation 对 App 零反向感知）；③ NV-1~NV-6 各算法/存储叶对注入机制零感知（纯内部实现面，经 NV-1 接口锚点被服务对象聚合转发）。App→Navigation 边维持未登记即终态，全层零静态直调表述。

**.knav 编解码落位注记（NV-ARB-8 关联）**：blob 校验（magic/版本/摘要）与值语义编解码实现归 NV-2（注册入口/ExportBaked 出口的内部伴随面，零文件 IO）；资源形态登记（NavMeshData + .knav 子格式登记 + 迁移器）归 Asset 侧批处理工单（NV-ARB-8，非本层产物），本层不预设编号、不自行回填 Asset 登记表。

---

## 3. 叶子明细

### NV-1 契约与错误码基座（nav_contract）

- **单一职责**：模块全部对外 POD 类型（NavGeometryChunk/NavBuildDesc/PathPoint/PathView/NavRayHit/ProjectedPoint）、NavBuildState 枚举、NavConfig 与入口校验规则、错误码 0x0011 段映射、服务接口抽象定义的**层内唯一类型定义点**。
- **职责边界**：
  - 做：POD 类型定义（v1-frozen 布局，PathPoint 无实体标识字段——零实体复制类机制的结构证明点）、NavBuildState 枚举（v1-frozen，对照 Asset LoadState）、NavConfig 字段集（v1-evolving 只增）与 Init 入口配置合法性校验规则（cellSize≤0/可行域自相矛盾 → 失败不进入服务态）、NavAgentParams 可行域校验原语（0003 判定依据）、错误码 0x0011_xxxx 0001~0009 全段子表映射（通用错误复用 Core 0x0001 段不经此表）、服务接口抽象定义（NV-1=A 落位锚点）、错误码段登记注记（权威位置 Core §2.2，NV-ARB-6 批处理工单承接，本叶不自行回填）；
  - 不做：任何状态存储与翻转（BuildRecord/Record 归 NV-2/NV-3）、任何几何算法（归 NV-4/NV-5/NV-6）、实例表/句柄表结构（归 NV-2）、服务接口对象构造（归 NV-7）。
- **详设章节映射**：§2.1~§2.4 类型/枚举定义行、§2.6 段子表全表、§2.7 ABI 总表 frozen/evolving 档位标注、§3.1 禁持条款（无实体标识字段的结构约束）、§8 合规类"零实体标识字段扫描"。
- **依赖**：层内零出边（纯契约底座）；模块级 Core（Result/Handle/Handle 语义 MEM-R04 契约引用）、Math（Vec3/AABB/Ray 值类型）。**Asset/Profiler 符号零引用**。
- **禁止调用清单**：NV-2~NV-7 任何内部符号（被依赖方，禁止反向）；Scene/Renderer/ECS/Entity 一切符号（DEP-R11 宪法字面禁令 + banned_edges 机读）；RAHI/Physics/Animation/Audio/UI/Network/Input/Localization/Streaming/Editor（无边即禁全集）；文件 IO 原语（零文件 IO）；第三方导航库（NV-3=A 自研）；实体标识字段任何形态；事件/回调原语（NV-4①A 零事件面）。
- **预估业务 C++ 行数**：~260（POD 类型 + 枚举 ~90 + NavConfig/可行域校验 ~70 + 0x0011 段映射 ~60 + 服务接口抽象定义 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### NV-2 网格实例存储与句柄生命周期（navmesh_store）

- **单一职责**：实例数据唯一 Owner——NavMeshStore（HashMap + HandleTable）、Record（state 原子 u8/failure/baked/generation）、NavGenerationSlot 模块自持原子代际槽（写侧唯一执行点）、RegisterNavMesh blob 校验与 .knav 值语义编解码、UnregisterNavMesh 代际递增、ExportBaked 导出、meshResidentBytesCap 常驻记账硬顶。
- **职责边界**：
  - 做：实例表/句柄表结构承载（[Game] 主控）、NavGenerationSlot 原子代际槽（单写多读：[Game] 写 = Register 落代际/Unregister 递增/TakeBuildResult 发布点代际落地；[Any] 读 = 句柄 epoch 无锁比对——模块自持结构，非虚构 Core 设施）、blob 校验（magic/版本/摘要 → 0008 NavMeshFormatInvalid，区别于通用段 CorruptData）与值语义编解码（零文件 IO）、常驻字节记账与超限拒绝（0007 CapacityExceeded）、ExportBaked 产出值语义字节块写入调用方 FrameArena（落盘归上层工具链）、对 NV-3/NV-6 供给"代际校验 + baked 只读视图"唯一数据缝；
  - 不做：烘焙期 BuildRecord 承载（归 NV-3，与实例表分治、终态即回收）、blob 落盘/加载（零文件 IO，归 Asset 面）、代际校验失败后的上层策略（逻辑降级归上层）、Asset 登记表回填（NV-ARB-8 工单）。
- **详设章节映射**：§2.3 全部签名、§3.1 全部（Record/NavGenerationSlot 落档/所有权/生命周期/禁止持有条款）、§5 表"blob 注册校验失败/常驻超限/查询与 Unregister 竞态代际消解"三行、§7 编解码伴随面注记、§8 用例"RegisterNavMesh(blob)→查询等价性/代际失效句柄全 API 安全/0008/0007"。
- **依赖**：NV-1（POD/错误码映射）；模块级 Core（Handle 语义、OwnedBuffer、原子原语、FrameArena、哈希/摘要原语）、Math（值类型间接）。**Asset 符号零直连**（持久化归上层经 Asset 面，本叶零 Load 调用点、LoadSync 零调用点）。
- **禁止调用清单**：NV-3~NV-7 内部符号（数据供给缝只出不进：本叶不感知烘焙编排与查询实现）；Scene/Renderer/ECS 一切符号（DEP-R11）；文件 IO 原语（落盘/加载归上层）；Asset Load/LoadSync 直调（加载由上层完成，本叶只收字节块）；第三方导航库；JobSystem 提交（本叶零异步面）；事件/回调原语。
- **预估业务 C++ 行数**：~300（Store/Record/代际槽 ~110 + blob 校验编解码 ~90 + Register/Unregister/Export ~70 + 常驻记账/超限拒绝 ~30）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### NV-3 烘焙编排与自持限流队列（build_scheduler）

- **单一职责**：烘焙请求编排面——BeginBuild 入口几何深拷贝（copyBuffer 一次性分配宿主）、BuildRecord 槽表（state 原子 u8/failure/copyBuffer/tileBuffer 集）、模块自持 Queued 限流队列（maxConcurrentBuildJobs 承载态，Core JobSystem 无限流原语——限流面本模块自持，不虚构 Core 设施）、Job 提交/撤销信号、GetBuildState/GetBuildFailure 轮询面、CancelBuild（Queued 纯出队 / Building 撤销信号）、TakeBuildResult 唯一发布点（调 NV-2 注册 + 代际落地）。
- **职责边界**：
  - 做：BeginBuild 入口校验委托（0002 InvalidGeometry / 0003 AgentParamsInvalid 判定调 NV-1 校验原语，失败 Job 不启动）+ 深拷贝 + BuildRecord 创建 + 飞行数限流入队（按提交序放行）、tile Job 编排（逐 tile 调 NV-4/NV-5 纯函数，tile 独立输出缓冲无共享可变状态）与 merge Job 依赖编排、产物自检调度（连通性采样校验归 NV-5 提供）、Building→Ready/Failed 原子发布 + FailureInfo 写入、TakeBuildResult（唯一发布点：调 NV-2 注册进实例表 + NavGenerationSlot 代际落地 + BuildRecord 终结缓冲释放）、CancelBuild 两态语义、烘焙全程 Zone 打点调用点（体素化/合并分段，经观测边宏形态遵从 Profiler v1.2 守卫口径）；
  - 不做：任何几何算法本体（归 NV-4/NV-5）、实例表结构与代际槽本体（归 NV-2，仅调用其注册/代际面）、轮询策略与调用频次（上层决策）、关停排空编排（归 NV-7 调本叶排空原语）、烘焙完成事件推送（NV-4①A 已决议不采纳）。
- **详设章节映射**：§2.2 全部签名、§3.2 全部（拷贝缓冲/自持排队/不可变性契约）、§4.3 全流程编排侧、§4.1"烘焙槽表预分配 + Queued 队列初始化"行、§5 表前四行（几何非法/参数越界/执行失败/关停未完成的编排侧）、§6 深拷贝与烘焙全程预算行、§8 用例"maxConcurrentBuildJobs 边界/Queued 纯出队/Cancel 幂等 0005/并发排队序一致性"。
- **依赖**：NV-1（类型/校验原语）、NV-2（发布注册与代际落地唯一缝）、NV-4、NV-5（算法纯函数面）；模块级 Core（JobSystem 提交/撤销契约面、FrameArena、原子原语、MemTag）、Math（AABB/Vec3）。
- **禁止调用清单**：NV-6 查询符号（编排与查询互不感知）；NV-4/NV-5 内部结构裸指针逃出编排边界（仅经中间数据结构约定交接）；Scene/Renderer/ECS 一切符号（DEP-R11——纯几何计算零 ECS 组件写路径，E-ARB-5 方案 A 不适用不复用）；自行 std::thread（THR-R06 合规通道 = Core JobSystem）；虚构 Core 限流器/代际管理器（PF-ARB-lessons 教训③——限流面与代际均模块自持）；文件 IO；第三方导航库；事件/回调原语。
- **预估业务 C++ 行数**：~300（BeginBuild 拷贝+入队 ~80 + BuildRecord 槽/轮询/取消 ~100 + Job 编排与发布 ~90 + Zone 调用点/缓冲终结 ~30）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### NV-4 体素化与可行域栅格链（voxelizer）

- **单一职责**：烘焙几何栅格化前段纯函数链——三角形栅格化体素化（cellSize/cellHeight 分辨率）、可行域过滤（agent radius/height/maxClimb/maxSlopeDeg）、区域划分、轮廓提取；产出体素场/区域图/轮廓集 internal 中间数据结构供 NV-5 单向消费。
- **职责边界**：
  - 做：体素化栅格化（§6 热点函数之一）、可行域过滤与 slope/climb 判定（0003 参数越界的算法侧表达）、区域划分、轮廓提取、中间数据结构（体素场/区域图/轮廓集）落名与承载（tile 粒度独立、无共享可变状态）、阶段内部失败表达（OOM 注入等 → 0001 BuildFailed 原因链入 GetBuildFailure，编排侧承载）；
  - 不做：多边形网格生成/邻接合并/空间索引（归 NV-5）、Job 提交与限流（归 NV-3，本叶为被调纯函数面）、代理参数校验规则定义（归 NV-1）、Zone 打点调用（打点调用点在 NV-3 编排层包裹，本叶零观测污染）、中间缓冲的记账决策（随 NV-3 tileBuffer 宿主面）。
- **详设章节映射**：§4.3 "[Job Worker] 逐 tile：体素化 → 区域划分 → 轮廓提取"段、§2.7 ABI"体素化/区域划分/轮廓提取实现"internal 行、§6 预算"烘焙全程"行与热点"tile 体素化栅格化"、§5 表"烘焙执行失败（体素化阶段内部失败）"行算法侧、§8 用例"带洞平台/多层楼板几何注入"。
- **依赖**：NV-1（NavAgentParams/buildBounds 值类型与校验原语）；模块级 Core（分配原语——中间缓冲经 Module 自有分配口径随 tileBuffer 记账 Tag=Navigation）、Math（AABB/Vec3 栅格化数值原语）。**Asset/Profiler/JobSystem 符号零引用**（纯函数面）。
- **禁止调用清单**：NV-2/NV-3/NV-5/NV-6/NV-7 内部符号（仅被 NV-3 调用、单向供给 NV-5 中间结构）；Scene/Renderer/ECS 一切符号（DEP-R11）；JobSystem 提交（纯函数，并行编排归 NV-3）；文件 IO；第三方导航库（NV-3=A 自研——体素化自研实现）；Profiler Zone（打点在 NV-3）；任何持久化状态（阶段产物随 BuildRecord 生命周期，终态即释放）。
- **预估业务 C++ 行数**：~300（栅格化体素化 ~110 + 可行域过滤 ~60 + 区域划分 ~70 + 轮廓提取 ~40 + 中间结构定义 ~20）。
- **豁免标注**：无（若精细设计阶段区域划分复杂度超预期，唯一裁剪方向 = 区域划分独立成叶经 split_L2，届时再评估，非本层决策）。
- **标记**：【叶子，停止拆分进入精细设计】

### NV-5 tile 多边形网格构建与空间索引（poly_mesh_builder）

- **单一职责**：烘焙网格化后段纯函数链——tile 多边形网格生成、邻接合并（merge Job 依赖前序 tile 集）、产物连通性采样自检、空间索引结构构建（随烘焙产物一次性生成，供 NV-6 查询只读使用）。
- **职责边界**：
  - 做：tile 多边形网格生成（消费 NV-4 轮廓集）、merge 合并邻接构建（§6 热点之一）、产物自检（连通性采样校验——失败表达经编排侧转 Failed）、空间索引结构构建（发布时点一次成形，杜绝查询路径惰性构建的堆分配——保障 MEM-R05 查询稳态零分配）、baked 产物最终形态组装（多边形网格 + 邻接表 + 空间索引 = ExportBaked/RegisterNavMesh blob 的载荷语义）；
  - 不做：体素化/区域/轮廓（归 NV-4，经中间结构单向消费）、Job 编排与 merge Job 提交决策（归 NV-3）、查询算法（归 NV-6，本叶只供给索引结构）、blob 字节级编解码（归 NV-2，本叶只定义产物内存形态）。
- **详设章节映射**：§4.3 "tile 多边形网格 → merge Job 合并邻接 → 产物自检"段、§2.7 ABI"tile 布局/空间索引结构/Job 分块策略"internal 行、§6 热点"烘焙合并邻接构建"、§8 用例"烘焙→查询全链对账/烘焙耗时与 tile 分块矩阵回归"。
- **依赖**：NV-1（错误码映射）、NV-4（体素场/区域图/轮廓集中间结构——层内唯一算法级边）；模块级 Core（分配原语，Tag=Navigation 记账）、Math（Vec3/几何原语）。
- **禁止调用清单**：NV-2/NV-3/NV-6/NV-7 内部符号（产物经 NV-3 交接，不直触实例表）；Scene/Renderer/ECS 一切符号（DEP-R11）；JobSystem 提交（merge Job 提交决策归 NV-3）；查询/A* 任何符号（归 NV-6）；文件 IO；第三方导航库；Profiler Zone（打点在 NV-3）。
- **预估业务 C++ 行数**：~350（tile 网格生成 ~130 + 合并邻接 ~90 + 连通性自检 ~50 + 空间索引构建 ~60 + 产物组装 ~20）。
- **豁免标注**：无（tile 分块策略为 internal，若精细设计超限，裁剪方向 = 空间索引构建独立成叶经 split_L2，届时再评估）。
- **标记**：【叶子，停止拆分进入精细设计】

### NV-6 寻路查询核心（path_query）

- **单一职责**：对已发布 baked 只读不可变数据面的无锁查询纯几何面——A* 两点寻路（open list 二叉堆、起终点多边形定位）、RaycastNav 网格投射、ProjectPoint 贴面投影、PathNotFound 计数联动。
- **职责边界**：
  - 做：FindPath 求解（0.1ms @1 万 poly 预算：空间索引定位 + A* 主循环 + 点数硬顶钳位 maxPathPoints/maxPoints）、不可达三向区分执行（0009 PathNotFound = 覆盖范围内拓扑不可达；0006 OutOfRange = 越出覆盖包围盒——判定原语调 NV-1）、pathNotFoundCount 计数（与 NavStats 联动面，计数宿主归 NV-7 观测面汇集）、RaycastNav（NavRayHit 值语义失败表达，对齐 Math RayHit 约定）、ProjectPoint（maxSlop 贴面投影 + polyRef）、输出驻留调用方 FrameArena（稳态零堆分配 MEM-R05）、实例未就绪/代际失效的查询侧降级表达（0004 / 代际校验失败 → NotFound，经 NV-2 校验缝）、**NV-ARB-4② 放宽评估登记面**（FindPath [Game]→[Any] 唯一评估落位叶——涉及调用方 arena 线程归属核对，本层不裁决、维持 [Game] 默认表述）；
  - 不做：实例数据持有（经 NV-2 缝取只读视图，禁跨 Unregister 缓存内部指针）、A* 之外的移动/转向/到达判定（上层域）、动态避障/群体分离力（AI/上层域，本叶仅几何原语）、空间索引构建（归 NV-5，只读使用）、Zone 打点调用（FindPath Zone 调用点在编排侧——本叶为纯函数面，采样式打点挂载点归 NV-7 观测面登记、由调用侧包裹）。
- **详设章节映射**：§2.4 全部签名、§2.6 0004/0006/0009 三条执行面、§5 表"起终点不可达/查询时实例未就绪/查询与 Unregister 竞态"三行查询侧、§6 预算前三行与风险点①（长直走廊启发式退化——跳层加速 internal）、§8 用例"路径连续性/同 poly 直线/钳位/越界/不可达三向区分/并发同实例 TSAN 干净"。
- **依赖**：NV-1（值类型/错误码判定原语）、NV-2（代际校验 + baked 只读视图唯一数据供给缝）；模块级 Core（FrameArena、二叉堆原语面）、Math（Ray/Vec3/RayHit）。**Asset/Profiler/ECS 符号零引用**。
- **禁止调用清单**：NV-3/NV-4/NV-5 内部符号（烘焙链全隔离——只消费 baked 成品与索引）；NV-7 内部符号（计数经观测面汇集约定，不反向调用）；Scene/Renderer/ECS 一切符号（DEP-R11）；baked 内部结构裸指针逃出只读视图边界（§3.1 禁持条款）；查询路径任何堆分配（稳态 MEM-R05；空间索引只读使用不重建）；文件 IO；第三方导航库；移动集成/避障/Crowd 概念（NV-ARB-7 扩权封口）；事件/回调原语。
- **预估业务 C++ 行数**：~300（A* 主循环+堆 ~110 + 起终点定位 ~50 + Raycast ~50 + ProjectPoint ~50 + 降级/计数/钳位 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### NV-7 模块生命周期、观测与服务注入挂载（module_lifecycle）

- **单一职责**：Init/Shutdown 唯一入口编排、服务接口对象构造与注入挂载（NV-1=A 承载落位）、NavStats 观测汇集、Profiler Zone 登记与 MemTag 核账、关停 THR-R09 导航段编排（Queued 排空 → 在飞取消有界等待 → 逐项 Unregister → 释放 → 分配器自检配合）。
- **职责边界**：
  - 做：Init（配置校验入口调 NV-1 规则 → 实例表/句柄表/烘焙槽表预分配 + Queued 队列初始化 → 进入服务态 → 构造服务接口对象交付装配系统注入承接；预算 <50ms 零外部加载）、Shutdown（停产帧排空队列 → 在飞烘焙有界超时取消 → 逐项 Unregister 代际递增 → baked/缓冲全释放 → MemTag 逐项残留统计配合 Core §4.3 分配器自检）、QueryNavStats 汇集（instanceCount/residentBytes/activeBuilds/totalBakes/pathNotFoundCount/lastBakeMs——经各叶计数面拉取汇集）、Zone 登记与守卫裁剪口径落实（PROF_GUARDED 覆盖全部调用点审计——观测边内）、合规核账锚点（零 Scene/实体符号、零文件 IO、MemTag 全量归属、零虚构 Core 设施扫描的核账落点）；
  - 不做：任何几何算法/存储/编排本体（全部调 NV-1~NV-6 面）、Init/Shutdown 之外的帧钩子（详设 §4.2：无内建每帧帧钩子，每帧固定开销 = 0，零被调度 System）、查询/烘焙的降级策略决策（上层域）、Asset 登记回填（NV-ARB-6/8 工单）。
- **详设章节映射**：§2.1 Init/Shutdown、§2.5 观测全部、§4.1 全部、§4.2"无帧钩子"口径、§4.4 全部、§5 表"关停期烘焙未完成"行编排侧、§8 合规类全部用例核账落点、§1.3 服务注入承接注记。
- **依赖**：NV-1（NavConfig/服务接口抽象/服务态判定）、NV-2（Unregister/记账读取）、NV-3（队列排空/取消/在飞等待原语）、NV-6（计数拉取）；模块级 Core（分配器自检联动 §4.3、原子原语）、Profiler（显式允许观测边——Zone/打点调用，**Profiler 符号仅本叶出现**，观测面收敛）。
- **禁止调用清单**：NV-4/NV-5 内部符号（烘焙算法细节对生命周期不透明）；Math 几何算法符号（生命周期面零几何计算）；Scene/Renderer/ECS 一切符号（DEP-R11——零被调度 System，无 ECS 注册面）；App/装配内部符号（注入为单向接口对象交付，零反向感知、零静态直调边）；文件 IO；第三方导航库；事件发布原语（NV-4①A 零事件面终态）。
- **预估业务 C++ 行数**：~200（Init/Shutdown 编排 ~90 + NavStats 汇集 ~40 + 服务接口对象/挂载 ~40 + Zone 登记/核账 ~30）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

---

## 4. 提交校验项（engine-architecture-guardian）

1. **依赖方向**：层内边集（§2）全部单向无环；全部叶子模块依赖落在父模块允许集合 `navigation: [core, math, asset, profiler]` 内（Asset 边为持久化登记关联边，运行时叶子零 Asset 直连符号；Profiler 边收敛至 NV-7 单叶）。
2. **宪法禁边复核**：DEP-R11（Scene/Renderer 字面禁令）+ 无边即禁全集在 7 叶禁止清单逐叶封口；DEP-R01 未登记边零触碰；App→Navigation 维持未登记（NV-1=A 终态）。
3. **粒度合理性**：7 叶全部 ≤500 行（最大 NV-5 ≈350），无拆分豁免项；NV-4/NV-5 预拆即对停止条件的提前履约，无强耦合强切。
4. **决议一致性**：NV-1=A（服务接口抽象 NV-1 / 挂载 NV-7）、NV-2=C（MemTag=Navigation 全量落位段）、NV-3=A（零第三方库、零桥接叶）、NV-4=①A（轮询面 NV-3、零事件面终态）四项落定值在叶级零漂移；NV-ARB-4②/NV-ARB-5/NV-ARB-6/NV-ARB-7/NV-ARB-8 未决/工单项仅登记落位叶，本层不裁决、不自行回填。
5. **冻结面零触碰**：v1-frozen 签名/POD/枚举/0x0011 段编号、既有 MemTag 枚举值、Event ABI 冻结面、THR-R02/E-ARB-5 授权口径（本模块零 ECS 组件写路径，不复用不外溢）——拆分未触碰任何既有冻结值。
