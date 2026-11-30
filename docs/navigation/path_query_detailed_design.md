# Navigation 叶子详设：NV-6 寻路查询核心（path_query）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md）**
> **仲裁工单 A 已裁决（2026-11-29）**——NV-QRY-1 = 方案 A：FindPath 维持 [Game]（零签名修订、零冻结面触碰），归档 MODULE3-LEAF-REVIEW.md §9；冻结挂起解除，裁决回填完成。
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[navigation_module_detailed_design.md](../navigation_module_detailed_design.md) v2.1 §2.4/§2.6（0004/0006/0009）/§5（三行查询侧）/§6（预算前三行与风险点①）· 拆分：[split_L1.md](split_L1.md) §3 NV-6 行（对 baked 只读不可变数据面的无锁查询纯几何面）
> 宪法锚点：DEP-R11 · MEM-R02/R05 · THR-R01/R03 · MemTag v1.2（Tag=Navigation，NV-ARB-2=C）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈300 行（**≤500 达标，零豁免**）

## 内化决议清单（工单包⑰，归档 [docs/arbitration_records/MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)，2026-11-29）

| 决议 | 落定值 | 本叶承接点 |
|---|---|---|
| NV-ARB-1=A | App→Navigation 边维持未登记（终态），消费面经服务接口注入 | FindPath/RaycastNav/ProjectPoint 对外签名经 NV-1 接口锚点被服务对象聚合转发，本叶对注入机制零感知 |
| NV-ARB-2=C | MemTag=Navigation（Core §2.3 v1.2，宪法 v1.5） | 查询输出驻留调用方 FrameArena（**Arena 分配不另记账**——MEM-R02 帧内重置）；本叶零自有堆分配（核账锚点④，split_L1 §2） |
| NV-ARB-3=A | v1 自研，零第三方依赖（DEP-R08 白名单零改动） | A*/投射/投影全自研实现，零第三方库符号 |
| NV-ARB-4=①A / ②A | ①轮询拉取主通道；②FindPath 维持 [Game] | ②由 NV-QRY-1 人工裁定=A（2026-11-29），见 MODULE3-LEAF-REVIEW.md §9；RaycastNav/ProjectPoint 保持 [Any] |
| 撞号收口 | 0x0002_0005 登记序 Audio 在先（AU-ARB-3）；navigation 子格式编号顺延勘误，changelog 收口规则落账（NV-ARB-8 承接） | 本叶零 blob/持久化面，仅错误码引用（0004/0006/0009），不涉子格式编号 |
| 0x0011 段含 0009 | 0001~0009 全集已落定（三处同步：§2.6 子表/§2.7 ABI 表/§5 降级表） | **本叶为 0009 PathNotFound 与 0006 OutOfRange 的执行面**；三向区分口径逐字执行（§5）；pathNotFoundCount 计数与 NavStats 联动 |
| NavGenerationSlot | 模块自持原子代际槽（非 Core 设施） | 查询侧经 NV-2 GenSlotValidate [Any] 无锁校验（唯一数据供给缝）；本叶不直触槽结构 |
| BuildRecord+Queued | 自持排队（零虚构设施） | 本叶零烘焙链符号（NV-3/NV-4/NV-5 全隔离——只消费 baked 成品与 NV-5 索引） |
| 零文件 IO | R2 勘误口径 | 本叶零文件 IO 原语 |
| 代际校验解析结构 | NavGenerationSlot（[Game] 写 / [Any] 读，THR-R03） | 查询为读侧——持旧代际句柄在 Unregister 后经 epoch 比对结构性消解（§5 竞态行查询侧） |

---

## §0 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 首版产出 | module-designer 首版产出（2026-11-29），无历史轮次 |
| R1 | 评审通过 | guardian 叶子评审通过（2026-11-29，归档 MODULE3-LEAF-REVIEW.md）；同批仲裁工单 A 裁定回填（NV-QRY-1=A：FindPath 维持 [Game]，归档同文件 §9） |

---

## 1. 模块定位与边界

### 1.1 单一职责

对已发布 baked **只读不可变**数据面的无锁查询纯几何面：A* 两点寻路（open list 二叉堆、起终点多边形定位）、RaycastNav 网格投射、ProjectPoint 贴面投影、PathNotFound 计数联动。与烘焙编排零共享可变状态。

### 1.2 做什么 / 不做什么

- **做**：
  - FindPath 求解（0.1ms @1 万 poly 预算：空间索引定位 + A* 主循环 + 点数硬顶钳位 maxPathPoints/maxPoints）；
  - 不可达三向区分执行（0009 PathNotFound = 覆盖范围内拓扑不可达；0006 OutOfRange = 越出覆盖包围盒——判定原语调 NV-1；通用段 NotFound = 实体/资源缺失语义，由 NV-2 校验缝返回形态表达）；
  - pathNotFoundCount 计数（与 NavStats 联动面——计数宿主归 NV-7 观测面汇集，本叶经观测面约定上报，不反向调用 NV-7）；
  - RaycastNav（NavRayHit 值语义失败表达，对齐 Math RayHit 约定）；ProjectPoint（maxSlop 贴面投影 + polyRef）；
  - 输出驻留调用方 FrameArena（稳态零堆分配，MEM-R05）；
  - 实例未就绪/代际失效的查询侧降级表达（0004 / 代际校验失败 → NotFound，经 NV-2 校验缝）；
  - **FindPath 采用 [Game] 契约**（NV-QRY-1 已裁定 A）。
- **不做**：实例数据持有（经 NV-2 缝取只读视图，禁跨 Unregister 缓存内部指针）、A* 之外的移动/转向/到达判定（上层域）、动态避障/群体分离力/Crowd 管理（AI/上层域——NV-ARB-7 扩权封口）、空间索引构建（归 NV-5，只读使用）、Zone 打点调用（FindPath Zone 调用点在编排侧，采样式打点挂载点归 NV-7 观测面登记）、烘焙链任何符号（NV-3/NV-4/NV-5 私有面隔离）。

### 1.3 允许依赖

- 层内：NV-1（值类型/错误码判定原语）、NV-2（代际校验 + baked 只读视图**唯一数据供给缝**）；
- 模块级：Core（FrameArena、二叉堆原语面）、Math（Ray/Vec3/RayHit）；
- **Asset/Profiler/ECS 符号零引用**。

### 1.4 禁止依赖 / 禁止调用清单

- NV-3/NV-4/NV-5 内部符号（烘焙链全隔离——只消费 baked 成品与 NV-5 预构建索引只读面）；NV-7 内部符号（计数经观测面汇集约定，不反向调用）；
- Scene/Renderer/ECS 一切符号（DEP-R11 宪法字面禁令 + banned_edges）；RAHI/Physics/Animation/Audio/UI/Network/Input/Localization/Streaming/Editor/App（无边即禁全集）；
- **baked 内部结构裸指针逃出只读视图边界**（§3.1 顶层详设禁持条款——访问一律经 BakedView）；**查询路径任何堆分配**（稳态 MEM-R05——空间索引只读使用不重建）；baked 零写入（不可变性契约单侧）；
- 文件 IO 原语（零文件 IO）；第三方导航库（NV-ARB-3=A）；移动集成/避障/Crowd 概念符号（NV-ARB-7 扩权封口）；事件/回调原语（NV-ARB-4=①A）。

---

## 2. 对外公开 API 契约

> 本叶为对外查询签名**执行面**（签名唯一定义点在 NV-1/顶层详设 §2.4；执行逻辑归本叶）。模块内另有计数上报约定缝（零反向调用）。

### 2.1 查询执行面（对外签名载体实现）

```
fn SolvePath(NavMeshHandle h, Vec3 from, Vec3 to, FindPathDesc desc,
             FrameArena& arena) -> Result<PathView>
                                          // [Game]（arena 契约约束，调用点为游戏逻辑帧内，NV-QRY-1 已裁定 A）；
                                          //  对外 FindPath 载体实现：①NV-2 GenSlotValidate
                                          //  （[Any] 无锁；失效 → 通用段 NotFound）→ ②ReadInstanceState
                                          //  （未 Ready → 0x0011_0004）→ ③起点/终点 NV-1 判定原语
                                          //  （越出覆盖包围盒 → 0x0011_0006 OutOfRange）→ ④空间索引
                                          //  定位起终点 poly（NV-5 预构建索引只读使用）→ ⑤A* 主循环
                                          //  （open list 二叉堆；点数硬顶钳位 maxPathPoints/desc.maxPoints）
                                          //  → ⑥路径点序列驻留调用方 arena + totalLength；
                                          //  覆盖范围内不可达 → 0x0011_0009 PathNotFound（0009 计数上报）
fn CastNav(NavMeshHandle h, Ray ray, f32 maxDist) -> NavRayHit
                                          // [Any]；对外 RaycastNav 载体实现：GenSlotValidate →
                                          //  空间索引射线步进 → 首命中面；hit=false 时 t/position/
                                          //  normal 无意义（对齐 Math RayHit 值语义失败表达约定）；
                                          //  POD 值语义，零分配
fn ProjectNav(NavMeshHandle h, Vec3 p, f32 maxSlop) -> Result<ProjectedPoint>
                                          // [Any]；对外 ProjectPoint 载体实现：空间索引定位最近面 →
                                          //  贴面垂直投影（点到最近可通行面）；越出覆盖包围盒 →
                                          //  0006 判定原语；ProjectedPoint{position, polyRef}
```

### 2.2 计数上报约定缝（模块内，零反向调用）

```
fn ReportPathNotFound()                   // [Any]；0009 触发时经观测面约定上报（原子计数面宿主
                                          //  归 NV-7 观测汇集——本叶只上报事实，不调 NV-7 符号；
                                          //  原子递增零锁，与 NavStats.pathNotFoundCount 联动）
```

- **线程约束**：逐 API 已标注——CastNav/ProjectNav/ReportPathNotFound [Any]（只读不可变数据面 + 原子计数，查询路径无锁——§3.2 不可变性契约的结构性依据）；SolvePath [Game]（NV-QRY-1 已裁定 A）；跨线程调用未标注接口走消息队列（THR-R01）。
- **ABI 稳定标记**：FindPath/RaycastNav/ProjectPoint 签名、PathView/NavRayHit/ProjectedPoint POD、0x0011_0004/0006/0009 编号 = **v1-frozen**；A* 启发式/跳层加速/堆实现/索引使用策略 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
本叶无自有可变数据结构（纯查询函数集 + 原子计数上报缝）：
- 查询工作集（A* open/closed、定位缓存）驻留调用方 FrameArena（[Game] 帧内；
  SolvePath 固定为 [Game]，NV-QRY-1=A）；
- NavRayHit/ProjectedPoint/PathView 全部值语义 POD，零堆分配（MEM-R05）；
- 计数上报 = NV-7 观测面原子槽（宿主归 NV-7，本叶零宿主）。
```

- **所有权**：无（输出驻留调用方 arena，MEM-R02 帧内重置语义；本叶零 Owner 角色）；
- **生命周期**：查询调用即算即弃——PathView span 生命周期 = 调用方 FrameArena 帧内（帧末失效，禁跨帧缓存）；
- **指针/引用约束**：
  - **禁止跨 Unregister 缓存内部指针**：BakedView/SpatialIndex 只读视图仅在单次查询调用期内有效，禁止缓存至下一次调用（代际消解正确性的前提——视图随句柄代际失效即失效）；
  - baked 只读零写入（不可变性契约查询侧单边义务）；空间索引只读使用、零重建、零惰性构建分配；
  - PathPoint/PathView 无实体标识字段（NV-1 结构封口的消费侧一致）；
  - 禁止持有 Entity/场景对象引用任何形态（DEP-R11）。

---

## 4. 关键时序流程

- **初始化**：无（零状态）；
- **每帧更新**：无帧钩子——上层游戏逻辑帧内调用驱动（FindPath [Game]/CastNav·ProjectNav [Any]）；每帧固定开销 = 0；
- **查询主流程（SolvePath 六步链）**：
  ```
  [Game] SolvePath → NV-2 GenSlotValidate（代际失效 → NotFound，结构消解）
    → ReadInstanceState（未 Ready → 0004）
    → NV-1 判定原语（越出覆盖包围盒 → 0006 OutOfRange）
    → 空间索引定位起终点 poly（NV-5 索引只读）
    → A* 主循环（二叉堆 open list；点数钳位）
    → 成功：PathView 驻留调用方 arena
      不可达：0x0011_0009 PathNotFound + ReportPathNotFound（计数联动）
  ```
- **异步**：查询本身同步完成（无异步面）；感知烘焙完成归 NV-3 轮询通道（本叶零参与）；
- **销毁**：无（零资源持有；NV-7 关停无查询等待动作，仅计数收口）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 查询时实例未就绪 | NV-2 状态事实 → Result{0x0011_0004 NavMeshNotReady} | 上层跳过该次寻路（逻辑降级归上层） |
| 句柄代际失效（Unregister 后查询） | GenSlotValidate epoch 不符 → 通用段 NotFound | 结构性悬垂消灭（MEM-R04）；不崩溃、无撕裂 |
| 起终点越出网格覆盖包围盒 | 0x0011_0006 OutOfRange（合法领域边界，非告警级） | 上层投影回网格后重试（归上层） |
| 起终点不可达（覆盖范围内） | Result{0x0011_0009 PathNotFound}；三向区分口径逐字执行（0006 越界 / 通用段 NotFound 实体资源缺失 / 0009 拓扑不可达）；ReportPathNotFound 计数 | 合法领域结果非错误告警；寻路失败回退策略归上层 |
| 点数超钳位 | 截断至 maxPathPoints/maxPoints 硬顶（部分路径 + totalLength 截断面语义，不失败） | 上层可感知路径截断（totalLength 与终点位置） |
| A* 工作集 arena 容量不足 | 通用段错误返回（arena 契约，MEM-R02） | 上层扩容/降频重试；零残留 |
| 查询与 Unregister 竞态 | 代际句柄结构性消解（NavGenerationSlot epoch 比对）：持旧代际 → 返回失效 | 不崩溃、无撕裂（baked 只读不可变 + 代际双重保证） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| SolvePath | ≤0.1ms @1 万 poly 网格（A* 主导，open list 二叉堆；点数硬顶 256） | PERF-R02 Game 线程 8ms 预算内占比 ≤1.25%（单次）；调用频次策略归上层 |
| CastNav | ≤10µs @中型网格 | 热点外推核算 |
| ProjectNav | ≤20µs（空间索引定位 + 邻域遍历） | — |
| 查询路径堆分配 | 稳态 0（输出驻留调用方 arena；Arena 分配不另记账——MEM-R05） | 分配探针回归项 |
| GenSlotValidate 开销 | ≤0.1µs（NV-2 供给缝入口，O(1)） | 每查询一次 |
| Zone 打点开销 | FindPath Zone 超阈值采样式、非逐调用（≤100ns/Zone）；调用点在编排/观测侧包裹 | Navigation→Profiler 观测边内 |

- **热点函数**：A* 主循环（open list 堆操作）、起终点多边形定位（空间索引查询）、CastNav 射线步进；
- **复杂度**：A* O(E log V) 上界（1 万 poly 预算内）；定位 O(1) 摊还；**性能风险点①**——大网格单实例 A* 退化（长直走廊启发式失效）：跳层/分块加速为 internal 优化面，契约不变（候选见 §9 NV-QRY-2）；
- **压测指标**：1 万 poly 网格 ×1000 次/秒 FindPath 中位 ≤0.1ms（回归基准）；30 分钟长跑零泄漏 + 查询路径稳态零堆分配（MemTag 速率表，Tag=Navigation）；多线程并发 CastNav/ProjectNav 同实例 TSAN 干净，SolvePath 仅在 [Game] 调用（只读不可变性验证）；烘焙中查询其他实例隔离性；Unregister 与在飞查询竞时代际消解正确率 100%。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（纯查询面：零 IO、零序列化、零缓存落盘——零文件 IO 勘误口径）；
- 关联登记：查询消费的 baked 载荷（多边形网格/邻接表/空间索引段）内存形态由 NV-5 落名、字节编解码归 NV-2——本叶零编解码职责；
- 子格式编号登记归 NV-ARB-8（撞号收口口径逐叶引用：0x0002_0005 登记序 Audio 在先，navigation 子格式编号顺延勘误，changelog 收口规则落账——本叶不涉编号面）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 盒形场地两点寻路 → 路径连续性与相邻点可达性断言；多层楼板跨层路径；CastNav 命中/未命中两分支（hit=false 无意义字段断言）；ProjectNav 投影往返一致性（投影点再投影零漂移）；烘焙产物与 blob 注册产物查询结果等价对账 |
| 边界 | 起终点同 poly（直线零拐点）；maxPathPoints/desc.maxPoints 钳位截断（部分路径语义）；起终点恰在覆盖包围盒边界（0006 边界含判定）；maxSlop=0 与极大值投影行为；代际失效句柄全 API 安全（Unregister 后 SolvePath/CastNav/ProjectNav 全部失效路径断言——NavGenerationSlot epoch 比对路径） |
| 异常 | 网格内不可达 → 0009（与 0006 越界、通用段 NotFound 三向区分断言——逐字口径验证）；未 Ready 实例 → 0004；arena 容量不足 → 通用段错误零残留；失效句柄零崩溃零撕裂 |
| 并发 | [Game] SolvePath 与 [Any] CastNav/ProjectNav 并发查询同一实例，TSAN 无报错；Unregister 与在飞查询竞时代际消解（结构消解正确率断言）；烘焙中查询其他实例隔离性（互不阻塞零共享可变状态）；ReportPathNotFound 原子计数并发一致性 |
| 性能 | 1 万 poly ×1000 次/秒 FindPath 中位 ≤0.1ms 回归基准；CastNav ≤10µs / ProjectNav ≤20µs 回归；查询稳态零堆分配探针（30 分钟长跑）；FindPath Zone 与 NavStats 对账 |
| 合规 | 零烘焙链符号扫描（NV-3/NV-4/NV-5 include = 0）；零 NV-7 反向调用符号（计数经观测面约定）；DEP-R11 + 无边即禁全集符号扫描；零移动集成/避障/Crowd 概念符号（NV-ARB-7 扩权封口）；零文件 IO 符号；零堆分配断言（查询稳态，直接 new/delete = 0）；零事件/回调符号（NV-ARB-4=①A）；零第三方导航库符号（NV-ARB-3=A） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

> 以下均为本叶 internal 面（不触碰模块边界、DAG 边集、v1-frozen 签名与宪法禁边），可判定倾向；涉及冻结面/宪法触碰的候选不预设结论。

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NV-QRY-1 | FindPath 查询线程 | 方案 A：维持 `[Game]`（候选 B=放宽 [Any] 留档不删，工单原文见 MODULE3-LEAF-REVIEW.md §3-①） | Core FrameArena 单线程归属 | **已裁定=A（人工 2026-11-29）**：FindPath 维持 [Game]，零签名修订、零冻结面触碰；归档 MODULE3-LEAF-REVIEW.md §9 |
| NV-QRY-2 | A* 退化缓解（长直走廊启发式失效）：暂不处理（退化面监控） vs 跳层加速（hierarchical search） vs 加权启发式 | A=暂不处理（预算为告警级观测，退化场景未实证）；B=跳层（典型加速 10×+，internal 面复杂度增加）；C=加权启发式（改动最小，最优性受损需评估） | 0.1ms 预算边缘场景、A* 最优性语义 | 倾向 A 起步（回归基准实证退化后再评 B/C——契约不变，internal 演进面） |
| NV-QRY-3 | open list 实现：二叉堆（当前） vs 桶队列（dial's 变体，边权离散时） | A=二叉堆（通用、实现面已定）；B=桶队列（均匀网格边权近似均匀时更快，但实现复杂度与边界处理多） | A* 主循环热点、0.1ms 预算余量 | 倾向 A（预算达标前提下零切换动机） |
| NV-QRY-4 | 0009 计数上报机制：NV-7 观测面原子槽（当前） vs 本叶自持计数器 + NV-7 拉取 | A=观测面宿主（计数单点、NavStats 汇集零搬运）；B=自持拉取（本叶零依赖 NV-7 符号更彻底，但多一层数据搬运） | NavStats 联动、NV-6/NV-7 接缝纯度 | 倾向 A（原子槽单点已零锁零反向调用，B 无实质增益） |
| NV-QRY-5 | 路径平滑（string pulling/漏斗算法）：v1 不做（原始 poly 路径点） vs 内建平滑 | A=不做（平滑属表现层策略，归上层移动集成——NV-ARB-7 同域封口）；B=内建漏斗（输出更短路径，但越出"路径点序列输出"最小职责） | 职责边界（01 §2 一句话职责）、上层消费形态 | 倾向 A（B 触职责边界扩权口径，若需求出现走 NV-ARB-7 同路径仲裁，本叶不预设） |
