# Navigation 叶子详设：NV-4 体素化与可行域栅格链（voxelizer）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[navigation_module_detailed_design.md](../navigation_module_detailed_design.md) v2.1 §4.3（Job Worker 内联段）/§2.7（internal 行）/§6（热点与烘焙全程行）/§5（烘焙执行失败行算法侧）· 拆分：[split_L1.md](split_L1.md) §3 NV-4 行（烘焙几何栅格化前段纯函数链）
> 宪法锚点：DEP-R11 · MEM-R01/R05 · THR-R01 · MemTag v1.2（Tag=Navigation，NV-ARB-2=C）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈300 行（**≤500 达标，零豁免**）

## 内化决议清单（工单包⑰，归档 [docs/arbitration_records/MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)，2026-11-29）

| 决议 | 落定值 | 本叶承接点 |
|---|---|---|
| NV-ARB-1=A | App→Navigation 边维持未登记（终态），消费面经服务接口注入 | 本叶为被调纯函数面（仅被 NV-3 编排调用），对注入机制零感知 |
| NV-ARB-2=C | MemTag=Navigation（Core §2.3 v1.2，宪法 v1.5） | 栅格中间缓冲经 NV-3 提供的 Module 自有分配口径，**随 tileBuffer 宿主记账 Tag=Navigation**（split_L1 §2 记账口径；本叶零独立记账决策面） |
| NV-ARB-3=A | v1 自研，零第三方依赖（DEP-R08 白名单零改动） | **体素化自研实现**（无 recast 类第三方库桥接，零符号隔离需求） |
| NV-ARB-4=①A | 轮询拉取主通道，零 Event ABI 触碰 | 本叶零事件/回调原语、零通知面（阶段完成感知归 NV-3 编排） |
| 撞号收口 | 0x0002_0005 登记序 Audio 在先（AU-ARB-3）；navigation 子格式编号顺延勘误，changelog 收口规则落账（NV-ARB-8 承接） | 本叶零 blob/持久化面，仅错误码 0x0011 段引用（0001/0003 算法侧），不涉子格式编号 |
| 0x0011 段含 0009 | 0001~0009 全集已落定（三处同步） | 本叶触发面 = 0001（阶段内部失败原因链入 GetBuildFailure，承载归 NV-3）；0009 归 NV-6 |
| NavGenerationSlot | 模块自持原子代际槽 | 本叶零句柄/实例面，不涉代际 |
| BuildRecord+Queued | 自持排队（Core JobSystem 无限流原语，零虚构设施） | 本叶为被调纯函数面，**Job 提交与限流全归 NV-3**；阶段产物随 BuildRecord 生命周期，终态即释放 |
| 零文件 IO | R2 勘误口径 | 本叶零文件 IO 原语、零持久化状态 |
| 代际校验解析结构 | NavGenerationSlot（[Game] 写 / [Any] 读） | 不适用（零句柄面） |

---

## 1. 模块定位与边界

### 1.1 单一职责

烘焙几何栅格化**前段纯函数链**：三角形栅格化体素化（cellSize/cellHeight 分辨率）→ 可行域过滤（agent radius/height/maxClimb/maxSlopeDeg）→ 区域划分 → 轮廓提取；产出体素场/区域图/轮廓集 internal 中间数据结构供 NV-5 单向消费。无状态、无执行权——全部并行编排归 NV-3。

### 1.2 做什么 / 不做什么

- **做**：
  - 体素化栅格化（§6 热点函数之一：输入几何块 → tile 粒度体素场）；
  - 可行域过滤与 slope/climb 判定（0003 参数越界的算法侧表达——参数合法性判定规则归 NV-1，本叶执行过滤）；
  - 区域划分（连通可通行区域标定）；
  - 轮廓提取（区域边界 → 2D 轮廓集）；
  - 中间数据结构（体素场 VoxelField/区域图 RegionMap/轮廓集 ContourSet）**落名与承载**（tile 粒度独立、无共享可变状态）；
  - 阶段内部失败表达（OOM 注入等 → 0x0011_0001 BuildFailed 原因链入 GetBuildFailure，宿主面归 NV-3）。
- **不做**：多边形网格生成/邻接合并/空间索引（归 NV-5，经中间结构单向消费）、Job 提交与限流（归 NV-3，本叶为被调纯函数面）、代理参数校验规则定义（归 NV-1）、Zone 打点调用（打点调用点在 NV-3 编排层包裹，本叶零观测污染）、中间缓冲的记账决策（随 NV-3 tileBuffer 宿主面）、tile 分块决策（归 NV-3 编排）。

### 1.3 允许依赖

- 层内：NV-1（NavAgentParams/buildBounds 值类型与校验原语）；
- 模块级：Core（分配原语——中间缓冲经 Module 自有分配口径随 tileBuffer 记账 Tag=Navigation）、Math（AABB/Vec3 栅格化数值原语）；
- **Asset/Profiler/JobSystem 符号零引用**（纯函数面）。

### 1.4 禁止依赖 / 禁止调用清单

- NV-2/NV-3/NV-5/NV-6/NV-7 内部符号（仅被 NV-3 调用、单向供给 NV-5 中间结构——反向 include 禁止）；
- Scene/Renderer/ECS 一切符号（DEP-R11 宪法字面禁令 + banned_edges）；RAHI/Physics/Animation/Audio/UI/Network/Input/Localization/Streaming/Editor/App（无边即禁全集）；
- JobSystem 提交/线程创建（纯函数，并行编排归 NV-3——THR-R06 执行权在编排层）；文件 IO 原语（零文件 IO）；第三方导航库（NV-3=A 自研——体素化自研实现）；Profiler Zone（打点在 NV-3）；事件/回调原语；任何持久化状态（阶段产物随 BuildRecord 生命周期，终态即释放）。

---

## 2. 对外公开 API 契约

> 本叶为模块内纯函数面（唯一调用方 = NV-3 tile Job），**不对外（跨模块）暴露**——对外签名唯一定义点在 NV-1。全部签名为 internal 面（顶层详设 §2.7"体素化/区域划分/轮廓提取实现 = internal"）。

### 2.1 栅格化前段管线（按 tile 调用，顺序管线）

```
fn VoxelizeTile(span<const NavGeometryChunk> chunks, AABB tileBounds,
                VoxelParams params, BufferProvider& alloc) -> Result<VoxelField>
                                          // [Job Worker]（经 NV-3 tile Job 调用）；三角形栅格化
                                          //  体素化——cellSize/cellHeight 分辨率、tileBounds 裁剪；
                                          //  BufferProvider = NV-3 提供的 Module 自有分配口径
                                          //  （随 tileBuffer 记账 Tag=Navigation，本叶无记账决策）；
                                          //  分配失败 → Result{通用段 OutOfMemory}（原因链承载归 NV-3）
fn FilterWalkable(VoxelField&, NavAgentParams agent) -> ErrorCode
                                          // [Job Worker]；可行域过滤：radius 膨胀收缩、height 净空、
                                          //  maxClimb 台阶判定、maxSlopeDeg 坡度判定（0003 越界的
                                          //  算法侧表达——执行过滤；参数合法性规则归 NV-1）；
                                          //  返回 0003 表达 = 全域不可行（无任何可行体素）
fn PartitionRegions(VoxelField&) -> Result<RegionMap>
                                          // [Job Worker]；连通可通行区域标定（区域划分）
fn ExtractContours(const RegionMap&, const VoxelField&) -> Result<ContourSet>
                                          // [Job Worker]；区域边界 → 2D 轮廓集（NV-5 消费入口）
```

### 2.2 中间数据结构（internal，落名面——NV-5 单向消费的唯一接缝）

```
type VoxelField { u8 spanGrid 分层可行位图; f32 cellSize; f32 cellHeight;
                  AABB tileBounds; u32 dimX; u32 dimY; u32 dimZ }
                                          // internal；tile 粒度独立实例（无共享可变状态）
type RegionMap { 区域标记数组 + 区域邻接计数 }   // internal
type ContourSet { 2D 轮廓多边形集（世界空间顶点） }  // internal；NV-5 消费形态
type VoxelParams { f32 cellSize; f32 cellHeight }   // internal；来自 NavConfig 值拷贝
```

- **线程约束**：全部签名 [Job Worker]（经 NV-3 提交的 tile Job 内执行——线程归属由 NV-3 编排决定，本叶零线程创建/提交权，THR-R06 执行权口径）；输入只读、输出独立缓冲，tile 间零共享可变状态；跨线程调用未标注接口走消息队列（THR-R01）。
- **ABI 稳定标记**：本叶全部签名与中间结构 = **internal**（顶层详设 §2.7 internal 行；不进 v1-frozen 面）；算法参数阈值（栅格化保守度、坡度采样粒度）= internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
VoxelField / RegionMap / ContourSet（tile 粒度独立实例）
  宿主 = BuildRecord.tileBuffer 集（NV-3 所有，BufferProvider 口径供给）
  记账 = Tag=Navigation（NV-ARB-2=C 内化——随 tileBuffer 宿主面，本叶无独立分配决策）
```

- **所有权**：中间结构归 NV-3 BuildRecord.tileBuffer 宿主面；本叶为无状态纯函数集（零自有容器成员、零可变全局）；
- **生命周期**：VoxelizeTile 产出 → FilterWalkable/PartitionRegions/ExtractContours 就地/链式演进 → NV-5 消费（tile 网格生成）→ 烘焙终态随 BuildRecord 整体释放（Queued/Building 期间存续，Ready/Failed/Cancelled 即释放）；
- **指针/引用约束**：
  - 中间结构指针仅在 BuildRecord 存续期内的 tile Job/merge Job 链内有效——禁止逃出编排边界（NV-3 §1.4 交接约定承接）；禁止缓存到 BuildRecord 之外；
  - 输入 span（chunks）只读借视图，调用期有效（宿主 = NV-3 copyBuffer，深拷贝后生命周期由 BuildRecord 保证）；
  - 禁止持有 Entity/场景对象引用任何形态（DEP-R11；输入即纯几何顶点/索引值语义）；
  - 禁止在 FilterWalkable 之后回写输入几何（单向管线——体素场是唯一演化载体）。

---

## 4. 关键时序流程

- **初始化**：无（零状态纯函数面）；
- **每帧更新**：无；
- **异步（被 NV-3 tile Job 驱动，§4.3 内联段算法侧）**：
  ```
  [Job Worker]（NV-3 提交）→ VoxelizeTile（栅格化体素化，Zone 打点由 NV-3 包裹）
    → FilterWalkable（可行域过滤：radius/height/maxClimb/maxSlopeDeg）
    → PartitionRegions（区域划分）→ ExtractContours（轮廓提取）
    → ContourSet 交接 NV-5（tile 多边形网格生成）——单向衔接，零回写
  阶段失败 → Result 错误码 → NV-3 编排侧转 BuildRecord{Failed} + FailureInfo（0001 路径）
  ```
- **销毁**：无独立销毁时序（中间结构随 BuildRecord 终态释放，归 NV-3 编排）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 体素化阶段 OOM 注入 | VoxelizeTile → Result{通用段 OutOfMemory}；原因链入 GetBuildFailure（宿主 = NV-3 BuildRecord.failure） | NV-3 转 Failed + 缓冲整体释放；不崩溃、实例表无半成品 |
| 参数越出可行域（算法侧全域不可行） | FilterWalkable 返回 0003 表达 | NV-3 转 Failed；上层修正参数重试 |
| tileBounds 内零几何（合法空 tile） | 产出空 VoxelField（合法中间态，非失败） | NV-5 侧跳过该 tile 网格生成（编排衔接语义） |
| 退化面/超薄几何栅格化退化 | 保守栅格化吞没 → 体素级丢失（不失败） | 阈值统计面随 FailureInfo 诊断信息（NV-3 承载）；精度策略归上层注入参数调整 |
| 分配失败中途（半成品体素场） | Result 失败 + 半成品缓冲交还 BufferProvider 释放路径 | 零泄漏（tileBuffer 宿主终态兜底释放，NV-3） |
| RegionMap/ContourSet 阶段 OOM | 同 OOM 路径 | 同上 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 烘焙全程（前段占比） | ≤2s @100 万三角形（全链含 NV-5；前段栅格化为主导段） | 离线/加载期执行，不计入帧预算；告警级非红线 |
| VoxelizeTile | O(三角形×覆盖体素列) 线性栅格化 | §6 热点函数之一（tile 体素化栅格化） |
| FilterWalkable / PartitionRegions / ExtractContours | O(体素数) / O(可行体素数) / O(区域边界) | tile 粒度独立，无跨 tile 开销 |
| 中间缓冲 | tile 粒度独立分配（Tag=Navigation，随 tileBuffer 宿主）；终态即释放 | 无跨 tile 共享、无稳态驻留 |
| Zone 打点 | 零（打点调用点在 NV-3 编排层包裹——本叶零观测污染） | 观测边内、守卫形态归 NV-3/NV-7 |

- **热点函数**：VoxelizeTile 三角形栅格化（列覆盖计算）、FilterWalkable 坡度/台阶判定（逐体素）；
- **复杂度**：全链线性（O(n)，n=tile 体素规模）；零嵌套分配（BufferProvider 单口径）；
- **压测指标**：tile 分块矩阵回归（NV-3 烘焙耗时回归的算法侧分量）；带洞平台/多层楼板几何注入正确性回归（顶层详设 §8 用例）；100 万三角全链 ≤2s（前段分段计时并入回归基准）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（零文件 IO 勘误口径；中间结构为临时数据，随 BuildRecord 生命周期终结，不入 blob 载荷）；
- 关联登记：.knav blob 载荷中的"体素参数"段（顶层详设 §7 子格式描述）由 NV-2 编解码面承载——本叶仅产出运行时 VoxelField/参数值拷贝，零字节编解码职责；
- 子格式编号登记归 NV-ARB-8（撞号收口口径逐叶引用：0x0002_0005 登记序 Audio 在先，navigation 编号顺延勘误，changelog 收口规则落账）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 盒形场地注入 → 体素场可行位图与解析预期一致；带洞平台 → 洞区域不可行 + 洞轮廓提取；多层楼板 → 分层 spanGrid 正确分区；区域划分连通性（同层连通区单标记） |
| 边界 | 单三角形注入（最小几何）；tileBounds 恰好切分三角形（跨界归属唯一）；cellSize/cellHeight 极小/极大值钳位行为；坡度恰等于 maxSlopeDeg 边界（可行，边界含）；maxClimb 台阶恰等于步高（可行） |
| 异常 | OOM 注入（BufferProvider 拒绝）→ Result 失败 + 半成品零泄漏；全域不可行 → 0003 表达传导；索引越界输入（绕过 NV-1 校验的防御性断言）→ 失败不崩溃 |
| 并发 | 多 tile 并行调用（不同 tileBounds 同 chunks）TSAN 干净（tile 独立中间结构、输入只读验证）；同 tile 串行管线幂等（重复调用结果一致） |
| 性能 | 100 万三角前段分段计时回归；栅格化列覆盖热点剖析基准 |
| 合规 | 零 JobSystem 提交符号（纯函数面——执行权归 NV-3）；零 Profiler 符号（打点在 NV-3）；零文件 IO 符号；DEP-R11 + 无边即禁全集符号扫描；零第三方导航库符号（NV-ARB-3=A 自研证明）；中间结构零持久化符号；BufferProvider 单口径分配（直接 new/delete = 0） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

> 以下均为本叶 internal 面（不触碰模块边界、DAG 边集、冻结签名与宪法禁边），可判定倾向；涉及冻结面/宪法触碰的候选不预设结论。

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NV-VOX-1 | 三角形栅格化数值口径：保守栅格化（三角形覆盖任体素即标记） vs 中心采样 | A=保守（不漏可通行面，体素数略增）；B=中心采样（体素数省，薄面易丢失） | 栅格化精度 vs 内存/耗时、NV-5 轮廓质量 | 倾向 A（漏可行面 = 寻路断路，代价不对称） |
| NV-VOX-2 | 区域划分算法：洪水填充（BFS 连通标定） vs 分水岭式（按到边界距离划分） | A=洪水填充（实现面小、语义直白）；B=分水岭（区域形状更优，复杂度高） | PartitionRegions、NV-5 轮廓质量 | 倾向 A（若区域划分复杂度超预期，唯一裁剪方向 = 独立成叶经 split_L2 再评估——split_L1 NV-4 豁免注记承接） |
| NV-VOX-3 | VoxelField 表示：分层稠密位图（spanGrid u8） vs 稀疏列哈希 | A=分层稠密（随机访问 O(1)、FilterWalkable 就地演进友好）；B=稀疏（内存省于高空旷场景，访问开销高） | 内存峰值、全链各阶段访问模式 | 倾向 A（tile 粒度切分已控制稠密位图规模） |
| NV-VOX-4 | 中间缓冲供给形态：NV-3 BufferProvider 抽象（当前） vs 本叶直持分配原语 + 事后记账 | A=Provider 抽象（记账单点归 NV-3 tileBuffer 宿主，本叶零记账决策）；B=直持（本叶引入分配决策面，记账散点） | MemTag 全量归属扫描（NV-ARB-2=C） | 倾向 A（与 split_L1 §2 记账口径一致——NV-4 零独立记账决策面） |
