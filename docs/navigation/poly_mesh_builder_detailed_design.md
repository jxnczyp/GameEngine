# Navigation 叶子详设：NV-5 tile 多边形网格构建与空间索引（poly_mesh_builder）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[navigation_module_detailed_design.md](../navigation_module_detailed_design.md) v2.1 §4.3（tile 网格→merge→自检段）/§2.7（internal 行）/§6（热点）· 拆分：[split_L1.md](split_L1.md) §3 NV-5 行（烘焙网格化后段纯函数链）
> 宪法锚点：DEP-R11 · MEM-R01/R05 · THR-R01 · MemTag v1.2（Tag=Navigation，NV-ARB-2=C）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈350 行（**≤500 达标，零豁免**，全 7 叶最大）

## 内化决议清单（工单包⑰，归档 [docs/arbitration_records/MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)，2026-11-29）

| 决议 | 落定值 | 本叶承接点 |
|---|---|---|
| NV-ARB-1=A | App→Navigation 边维持未登记（终态），消费面经服务接口注入 | 本叶为被调纯函数面（仅被 NV-3 编排调用），对注入机制零感知 |
| NV-ARB-2=C | MemTag=Navigation（Core §2.3 v1.2，宪法 v1.5） | **空间索引结构（核账锚点③）**：随烘焙产物生成的一次性构建分配，非查询路径稳态分配——Tag=Navigation；产物组装缓冲同 Tag |
| NV-ARB-3=A | v1 自研，零第三方依赖（DEP-R08 白名单零改动） | poly mesh/合并/索引全自研实现，零第三方库符号 |
| NV-ARB-4=①A | 轮询拉取主通道，零 Event ABI 触碰 | 本叶零事件/回调原语；自检失败经 NV-3 编排侧表达，零通知面 |
| 撞号收口 | 0x0002_0005 登记序 Audio 在先（AU-ARB-3）；navigation 子格式编号顺延勘误，changelog 收口规则落账（NV-ARB-8 承接） | 本叶只定义**产物内存形态**（多边形网格+邻接表+空间索引段），零字节编解码、不预设子格式编号（字节级编解码归 NV-2） |
| 0x0011 段含 0009 | 0001~0009 全集已落定（三处同步） | 本叶触发面 = 0001（自检失败经编排侧转 Failed）；0009 归 NV-6 |
| NavGenerationSlot | 模块自持原子代际槽 | 本叶零句柄面——产物经 NV-3 交接 NV-2 注册缝，不直触实例表与代际 |
| BuildRecord+Queued | 自持排队（Core JobSystem 无限流原语，零虚构设施） | 本叶为被调纯函数面，merge Job 提交决策归 NV-3；产物缓冲随 BuildRecord tileBuffer 宿主，终态即释放 |
| 零文件 IO | R2 勘误口径 | 本叶零文件 IO 原语、零持久化状态 |
| 代际校验解析结构 | NavGenerationSlot（[Game] 写 / [Any] 读） | 不适用（零句柄面）；产物发布后代际语义由 NV-2 承载 |

---

## 1. 模块定位与边界

### 1.1 单一职责

烘焙网格化**后段纯函数链**：tile 多边形网格生成（消费 NV-4 轮廓集）、邻接合并（merge，依赖前序 tile 集）、产物连通性采样自检、空间索引结构构建（发布时点一次成形，杜绝查询路径惰性构建的堆分配——保障 MEM-R05 查询稳态零分配）、baked 产物最终形态组装。无状态、无执行权——Job 提交决策归 NV-3。

### 1.2 做什么 / 不做什么

- **做**：
  - tile 多边形网格生成（消费 NV-4 ContourSet → tile 内多边形网格，tile 粒度独立、无共享可变状态）；
  - merge 合并邻接构建（§6 热点之一：跨 tile 边界缝合、邻接表合并——被 NV-3 merge Job 调用）；
  - 产物自检（连通性采样校验——失败表达经 NV-3 编排侧转 Failed，本叶只返回校验结果事实）；
  - 空间索引结构构建（发布时点一次成形——**发布前完成构建**，NV-6 只读使用、零重建，MEM-R05 结构性保障）；
  - baked 产物最终形态组装（多边形网格 + 邻接表 + 空间索引 = ExportBaked/RegisterNavMesh blob 的**载荷内存语义**——NV-2 字节编解码的内存形态定义点）。
- **不做**：体素化/区域/轮廓（归 NV-4，经中间结构单向消费）、Job 编排与 merge Job 提交决策（归 NV-3）、查询算法（归 NV-6，本叶只供给索引结构）、blob 字节级编解码（归 NV-2，本叶只定义产物内存形态）、产物缓冲记账决策（随 NV-3 tileBuffer 宿主面与核账锚点③约定）、Zone 打点调用（打点在 NV-3）。

### 1.3 允许依赖

- 层内：NV-1（错误码映射）、NV-4（体素场/区域图/轮廓集中间结构——**层内唯一算法级边**，经 internal 中间类型，不外溢契约面）；
- 模块级：Core（分配原语，Tag=Navigation 记账随宿主面）、Math（Vec3/几何原语）。

### 1.4 禁止依赖 / 禁止调用清单

- NV-2/NV-3/NV-6/NV-7 内部符号（产物经 NV-3 交接，不直触实例表/代际/查询面——反向 include 禁止）；
- Scene/Renderer/ECS 一切符号（DEP-R11 宪法字面禁令 + banned_edges）；RAHI/Physics/Animation/Audio/UI/Network/Input/Localization/Streaming/Editor/App（无边即禁全集）；
- JobSystem 提交/线程创建（merge Job 提交决策归 NV-3——THR-R06 执行权口径）；查询/A* 任何符号（归 NV-6）；文件 IO 原语（零文件 IO）；第三方导航库（NV-3=A）；Profiler Zone（打点在 NV-3）；事件/回调原语（NV-ARB-4=①A）；任何持久化状态（产物随 BuildRecord 生命周期，终态移交）。

---

## 2. 对外公开 API 契约

> 本叶为模块内纯函数面（唯一调用方 = NV-3 tile Job/merge Job），**不对外（跨模块）暴露**——对外签名唯一定义点在 NV-1。全部签名为 internal 面（顶层详设 §2.7"tile 布局/空间索引结构/Job 分块策略 = internal"）。

### 2.1 tile 网格构建（tile 粒度独立调用）

```
fn BuildTilePolys(const VoxelField&, const RegionMap&, const ContourSet&,
                  TileMeshParams params, BufferProvider& alloc) -> Result<TilePolyMesh>
                                          // [Job Worker]（经 NV-3 tile Job 调用）；tile 多边形
                                          //  网格生成：轮廓简化 → 多边形化 → 顶点/多边形数组；
                                          //  BufferProvider = NV-3 Module 自有分配口径
                                          //  （随 tileBuffer 记账 Tag=Navigation）；
                                          //  失败 → Result（编排侧转 0001 路径）
```

### 2.2 邻接合并与自检（merge 阶段，依赖前序 tile 集）

```
fn MergeTiles(span<const TilePolyMesh> tiles, BufferProvider& alloc)
   -> Result<MergedMesh>
                                          // [Job Worker]（经 NV-3 merge Job 调用，依赖前序 tile 集）；
                                          //  跨 tile 边界缝合（共享边识别）→ 邻接表合并（§6 热点）；
                                          //  输出 MergedMesh（全局多边形网格 + 邻接表）
fn SelfCheckConnectivity(const MergedMesh&, SelfCheckParams) -> SelfCheckReport
                                          // [Job Worker]（NV-3 自检调度）；连通性采样校验——
                                          //  采样起终点对可达性抽检 + 孤立多边形扫描；
                                          //  返回事实报告（通过率/孤立簇计数）；
                                          //  失败裁决与 Failed 转换归 NV-3 编排（本叶零状态翻转）
```

### 2.3 空间索引构建与产物组装（发布前一次性）

```
fn BuildSpatialIndex(const MergedMesh&, BufferProvider& alloc) -> Result<SpatialIndex>
                                          // [Job Worker]（NV-3 发布链调用）；**发布时点一次成形**——
                                          //  查询路径零惰性构建、零重建（MEM-R05 结构性保障；
                                          //  分配记 Tag=Navigation——核账锚点③）
fn AssembleBaked(MergedMesh, SpatialIndex, BufferProvider& alloc) -> Result<BakedBlob>
                                          // [Job Worker]；baked 产物最终形态组装（多边形网格 +
                                          //  邻接表 + 空间索引段 = blob 载荷内存语义）；
                                          //  字节级编解码归 NV-2（本叶零序列化职责）
```

### 2.4 产物内存形态（internal，落名面——NV-2 编解码与 NV-6 只读使用的共同语义锚点）

```
type TilePolyMesh { 顶点数组 + 多边形数组（tile 局部索引） }        // internal
type MergedMesh { 全局多边形数组 + 邻接表（邻接多边形引用对） }      // internal
type SpatialIndex { 空间定位结构（多边形 → 定位桶映射） }            // internal（结构选型见 §9）
type BakedBlob { polyMesh 段 + adjacency 段 + spatialIndex 段 }      // internal（内存语义；
                                          //  字节排布与版本头归 NV-2 编解码伴随面）
```

- **线程约束**：全部签名 [Job Worker]（经 NV-3 提交——线程归属由编排决定，本叶零线程创建/提交权，THR-R06 执行权口径）；BuildTilePolys 各 tile 独立无共享可变状态；MergeTiles 只读消费前序 tile 集、输出独立缓冲；跨线程调用未标注接口走消息队列（THR-R01）。
- **ABI 稳定标记**：本叶全部签名与产物内存形态 = **internal**（顶层详设 §2.7 internal 行）；tile 分块策略（参数面）= internal；SelfCheckParams 阈值 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
TilePolyMesh → MergedMesh → SpatialIndex → BakedBlob（单向演进而非并存全量——
  tile 级中间物在 merge 消费后可释放，编排侧裁剪决策归 NV-3）
  宿主 = BuildRecord.tileBuffer 集（NV-3 所有，BufferProvider 口径供给）
  记账 = Tag=Navigation（NV-ARB-2=C 内化：空间索引 = 核账锚点③，随产物一次性构建分配）
```

- **所有权**：全部产物结构归 NV-3 BuildRecord.tileBuffer 宿主面；本叶为无状态纯函数集（零自有容器成员、零可变全局）；
- **生命周期**：BuildTilePolys（per tile）→ MergeTiles（tile 集齐后）→ SelfCheckConnectivity → BuildSpatialIndex → AssembleBaked → NV-3 发布链移交 NV-2 注册缝（baked 落 Record 只读驻留）→ BuildRecord 终态时 tileBuffer 中间物释放（BakedBlob 已移交，宿主只余中间物回收）；
- **指针/引用约束**：
  - 中间结构指针仅在 BuildRecord 存续期的 Job 链内有效——禁止逃出编排边界；MergedMesh/SpatialIndex 进入 BakedBlob 后以值语义段驻留（NV-6 经 NV-2 BakedView 只读访问，零裸指针逃逸）；
  - 输入（VoxelField/RegionMap/ContourSet）为 NV-4 中间结构只读借视图——只消费、零回写（单向管线）；
  - 禁止持有 Entity/场景对象引用任何形态（DEP-R11）；
  - 邻接表引用对一律以多边形索引值表达（禁指针），保证 BakedBlob 值语义可移植（ExportBaked 对账前提）。

---

## 4. 关键时序流程

- **初始化**：无（零状态纯函数面）；
- **每帧更新**：无；
- **异步（被 NV-3 驱动，§4.3 内联段网格化侧）**：
  ```
  [Job Worker] per tile：BuildTilePolys（消费 NV-4 ContourSet，Zone 打点由 NV-3 包裹）
  tile 集齐 → [NV-3 merge Job] MergeTiles（跨 tile 边界缝合 + 邻接表合并）
  → SelfCheckConnectivity（连通性采样；报告交 NV-3 裁决——失败转 Failed）
  → BuildSpatialIndex（发布前一次成形，Tag=Navigation）
  → AssembleBaked → NV-3 BuildPublish → NV-2 注册缝（baked 只读发布）
  ```
- **销毁**：无独立销毁时序（产物移交后中间物随 BuildRecord 终态释放，归 NV-3）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| tile 网格生成 OOM 注入 | BuildTilePolys → Result 失败；原因链入 GetBuildFailure（NV-3 承载） | NV-3 转 Failed + 缓冲整体释放；不崩溃 |
| merge 阶段 OOM | MergeTiles → Result 失败，同上 | 同上 |
| 空轮廓集 tile（合法空 tile） | 产出空 TilePolyMesh（合法中间态） | merge 侧跳过空 tile（编排衔接语义） |
| 连通性自检不达标 | SelfCheckReport 不通过事实 → NV-3 编排转 Failed + FailureInfo（0001 路径） | 不发布半成品；实例表无残留；上层调整参数/几何重试 |
| 空间索引构建 OOM | Result 失败（发布前拦截） | 同 OOM 路径；查询面零影响（未发布） |
| 跨 tile 边界缝合失配（浮点累积/裁剪不一致） | SelfCheck 孤立簇暴露；报告入 FailureInfo 诊断信息 | 不静默缝合（API-R04 不静默）；不崩溃 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 烘焙全程（后段占比） | ≤2s @100 万三角形（全链含 NV-4；merge/索引为后段主导） | 离线/加载期执行，不计入帧预算；告警级非红线 |
| BuildTilePolys | O(轮廓顶点数) 线性 | tile 粒度独立 |
| MergeTiles | O(tile 数 × 边界边数)（§6 热点：烘焙合并邻接构建） | 共享边识别经 tile 邻接关系约束（全对全扫描禁止） |
| BuildSpatialIndex | O(多边形数) 一次性 | 发布前一次成形——查询路径零惰性构建（MEM-R05） |
| 产物缓冲 | 一次性构建分配（Tag=Navigation；核账锚点③）；tile 级中间物可早释 | 无稳态驻留 |
| Zone 打点 | 零（打点调用点在 NV-3 编排层包裹） | 观测边内、守卫形态归 NV-3/NV-7 |

- **热点函数**：MergeTiles 边界缝合（共享边识别）、BuildTilePolys 多边形化、BuildSpatialIndex 桶填充；
- **复杂度**：全链近线性（merge 受 tile 邻接约束，杜绝 O(tile²) 全对全）；
- **压测指标**：烘焙→查询全链对账（本叶产物 vs RegisterNavMesh 解码产物语义等价——顶层详设 §8 用例）；烘焙耗时与 tile 分块矩阵回归（tile 数 ∈ {1, 4, 16, 64} 矩阵）；100 万三角全链 ≤2s 后段分段计时并入回归基准。

---

## 7. 序列化/持久化规则

- **本叶无自有文件持久化**（零文件 IO 勘误口径；产物经 NV-3 → NV-2 注册缝只读发布，blob 字节化归 NV-2 编解码伴随面，落盘归上层工具链）；
- **产物内存形态 = blob 载荷语义定义点**：BakedBlob 三段（多边形网格/邻接表/空间索引）与顶层详设 §7 ".knav 子格式行（版本头 + 体素参数 + 多边形网格 + 邻接表）"描述的载荷段对应——内存形态归本叶落名，字节排布/版本头/摘要归 NV-2；
- 子格式编号登记归 NV-ARB-8（撞号收口口径逐叶引用：0x0002_0005 登记序 Audio 在先，navigation 子格式编号顺延勘误，changelog 收口规则落账——本叶不预设编号）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 单 tile 全链（Build→Merge 退化直通→Index→Assemble）；多 tile 边界缝合（两 tile 共享边 → 邻接表双向引用对）；烘焙→查询全链对账（AssembleBaked 产物经 NV-2 注册后 NV-6 查询语义等价）；连通采样全通过报告 |
| 边界 | 单多边形网格；tile 数=1 的 merge 直通；空 tile 跳过衔接；边界缝合浮点容差边界（共享边容差内识别/容差外孤立簇暴露）；SelfCheckParams 阈值恰达标/恰不达标 |
| 异常 | OOM 注入（各阶段）→ Result 失败 + 半成品零泄漏；缝合失配 → SelfCheck 孤立簇报告（不静默缝合断言）；自检不达标 → NV-3 转 Failed 全链（本叶报告事实性验证） |
| 并发 | 多 tile 并行 BuildTilePolys TSAN 干净（独立输出缓冲验证）；MergeTiles 只读消费前序 tile 集 TSAN 干净；tile 级中间物早释与 merge 消费生命周期竞态（编排契约断言） |
| 性能 | tile 分块矩阵回归（{1,4,16,64}）；merge 边界缝合热点剖析基准；100 万三角后段分段计时回归 |
| 合规 | 零 JobSystem 提交符号（执行权归 NV-3）；零查询/A* 符号（NV-6 隔离）；零 NV-2/NV-6 内部符号 include（产物交接只经 NV-3）；零 Profiler 符号；零文件 IO 符号；DEP-R11 + 无边即禁全集符号扫描；零第三方导航库符号（NV-3=A）；邻接表零裸指针（索引值表达结构断言）；BufferProvider 单口径分配（直接 new/delete = 0） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

> 以下均为本叶 internal 面（不触碰模块边界、DAG 边集、冻结签名与宪法禁边），可判定倾向；涉及冻结面/宪法触碰的候选不预设结论。

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NV-PLM-1 | 空间索引结构：均匀网格桶 vs BVH vs 四叉树 | A=均匀网格（构建 O(n) 最简、FindPath 起终点定位 O(1) 摊还——NV-6 预算最友好）；B=BVH（不均匀分布更优，构建/查询常数高）；C=四叉树（居中，层级复杂度） | NV-6 定位预算（≤0.1ms @1 万 poly）、构建耗时、baked 载荷尺寸 | 倾向 A（与 FindPath 预算主导面一致；长直走廊退化风险在 NV-6 侧另评） |
| NV-PLM-2 | merge 边界缝合策略：tile 邻接关系约束配对（共享边局部识别） vs 全局顶点焊接 | A=邻接约束配对（O(边界边数)，杜绝 O(tile²)）；B=全局焊接（位置哈希统一，但需全局去重面） | MergeTiles 复杂度、缝合失配风险 | 倾向 A（浮点失配由 SelfCheck 孤立簇暴露，不静默） |
| NV-PLM-3 | 自检采样密度：固定采样对数 vs 按多边形数比例 | A=固定对数（耗时确定性，预算可控）；B=比例（大网格覆盖率高，耗时随规模上浮） | SelfCheck 耗时占烘焙全程比、自检覆盖度 | 倾向 A + 上限钳位（B 的覆盖收益留作回归数据支撑后再评） |
| NV-PLM-4 | tile 级中间物早释时机：merge 完成即释（当前倾向） vs 终态统一释放 | A=早释（内存峰值低，编排需生命周期管理）；B=统一释放（简单，峰值高） | 烘焙期内存峰值、NV-3 编排复杂度 | 倾向 A（峰值对超大注入场景有意义；释放决策面归 NV-3 编排） |
