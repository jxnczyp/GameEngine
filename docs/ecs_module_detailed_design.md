# ECS 模块详细设计

> 文档版本：v1.1（2026-11-27）　评审状态：**通过**（架构收口官 R3 复审，2026-11-27）
> 【叶子层冻结落卷 2026-11-29】10 叶全部冻结，模块进入拆分后冻结态
> 上位文档：[03 宪法](03_constitution.md)（ECS-R01~R06）· [05 资源/场景/ECS](05_asset_scene_ecs.md) · [04 运行时模型](04_memory_thread_gpu.md)
> 公共类型引用：Handle/Result/Job（[Core 详设](core_module_detailed_design.md)）；数值类型（[Math 详设](math_module_detailed_design.md)）。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | 不通过 | P1×4（序列化钩子类型归属 / Get 可变性矛盾 / 验收口径不自洽 / 整 World 快照预算冲突）+ P2×6 + 新仲裁工单①（并行写权限）②（回滚机制选型） |
| R2 | 不通过（收窄） | 原 P1 全部落实；新引入 RB-1：ComponentId 冲突策略两处表述互斥 |
| R3 | **通过** | RB-1 按路径 A 消除（碰撞=启动失败，与 §7 强保证一致）；E-ARB-1~5 维持挂起 |

---

## 1. 模块定位与边界

### 1.1 单一职责
实体数据的**存储与查询**：Archetype 存储、实体生命周期、查询、结构变更命令、系统调度与读写集校验。ECS 是全引擎的公共数据交换所（API-R05 通道①"数据拉取"的载体）——Scene/Renderer/Physics/Editor 之间的解耦正是通过"一切经 ECS 组件"实现。

### 1.2 明确不做什么（边界裁剪）
- **纯数据**：不知道贴图/关卡/刚体/渲染管线为何物（ECS 无 RAHI/Asset 依赖边）——组件类型与序列化器由各领域模块注册；
- 不做游戏循环与帧调度（App 驱动；系统执行顺序由本模块调度器提供，节拍由外部调用）；
- 不做持久化（序列化器接口归 Scene 编排，本模块只提供类型 ID 稳定性与字段遍历钩子）；
- 不做事件（跨模块通知走 Core 事件总线）；
- 不做并行执行实现（M2 串行 + 读写集校验；并行化是 M8，接口不变，债务 07 D1）；
- 不做实体的层级父子语义（Transform 层级归 Scene 模块的组件与系统，ECS 只提供存储）。

### 1.3 依赖上下（对照 DAG）
- **本模块依赖**：Core、Math（dag_edges: `ECS → [Core, Math]`）；
- **允许依赖本模块**：Renderer、Physics、Scene、Editor、App（Asset **不允许**依赖 ECS）；
- **禁止的跨模块调用**：ECS 调用 RAHI/Asset/Renderer/Scene/Physics/Editor/App 任一（banned_edges）；ECS 公共头禁止出现渲染/资源符号（X02 类）。

---

## 2. 对外 API 契约

> 线程标注遵循 THR-R01/R02（v2，E-ARB-5 决议 2026-11-28）：**结构变更操作仅 [Game]**；组件值按 System 声明读写集可并行写；只读查询在同步点间可 [Any]（并行 Job）。
> ABI 档位：Entity/组件注册/查询语义 **v1-frozen**；World 内部布局 internal。

### 2.1 实体与代际句柄（v1-frozen）

```
type Entity { u32 index; u32 gen }            // 8B, align 4；同 Handle 语义（Core §2.1）
constants: Entity::Null
fn Create() -> Entity                         // [Game]；O(1) 摊还（目录槽位复用+代际递增）
fn Destroy(Entity) -> ErrorCode               // [Game]；O(组件数) 迁移；经命令缓冲时 O(1) 入队
fn IsAlive(Entity) -> bool                    // [Any]；O(1)
```

### 2.2 组件注册（v1-frozen；ECS-R02/R06 校验入口）

```
type ComponentId = u16                        // 注册制，全局唯一且跨启动稳定（序列化依赖）

fn RegisterComponent<T>(desc: ComponentDesc) -> ComponentId     // [Game]（仅初始化期）；失败返回
                                                                //  0x0004_xxxx 错误（统一 Result 路径，P2-1）
type ComponentDesc {
  name: string_view                            // 全局唯一；重复注册 → 错误 0001 DuplicateName
                                               //（DEBUG 断言仅作快速反馈，正式路径 = Result）
  size/align: 由 T 静态推导
  serializer: ComponentSerializerHooks         // 可选（空 = 不可序列化组件）。【类型由 ECS 公共头定义】，
                                               //  为函数指针填充结构，领域模块注册期提供；
                                               //  ECS 公共头禁止 include Scene（P1-1，DEP-R02）
  isTag: bool                                  // 零大小标签组件
}
ComponentId 分配算法：FNV-1a(name) 截断 u16；**哈希碰撞 = 启动失败**（错误 0004 DuplicateId），
  无探测/避让机制——保证"注册顺序无关"的强稳定语义（与 §7 冻结保证 #1 一致）；
  新组件撞哈希属工程错误（报警不静默，重命名组件名即解决）
注册期静态校验（不通过则注册失败，ECS-R02；P2-3 收紧）：
  - T 必须 trivially copyable 且 trivially destructible（保证 §7 块拷贝与 MEM-R08）
  - 禁止成员裸指针、引用、unique_ptr/shared_ptr、std::function
  - 禁止虚函数/虚表
type WorldSingletonId = u16                   // 单例组件（挂伪实体），注册同上
```

### 2.3 World 与结构变更命令（v1-frozen；ECS-R04）

```
type World                                    // [Game] 结构可变；[Any] 只读；
                                              //  组件值按 System 声明读写集可并行写（THR-R02 v2）
  fn Create/Destroy(Entity)                   // 2.1 直通
  fn Add<T>(Entity, T value) -> ErrorCode     // [Game]；O(chunk 迁移)=O(组件数)；无该组件时迁移 archetype
  fn Remove<T>(Entity) -> ErrorCode           // [Game]；同上
  fn Get<T>(Entity) -> const T*               // [Any 只读]；O(1)；悬垂/无组件 → nullptr + DEBUG 告警（ECS-R03）
  fn GetMutable<T>(Entity) -> T*              // [Game]；O(1)。M8 并行化后语义 = 仅系统执行上下文内、
                                              //  按已声明读写集授权可写（授权模型 = E-ARB-5 已决议 2026-11-28：
                                              //  方案 A 并行写正式授权，结构变更仍仅主线程）；
                                              //  Get 返回的 const T* 不得转写（const_cast = 违规）
  fn Has<T>(Entity) -> bool                   // [Any]；O(1)
  fn GetSingleton<T>() -> T*                  // [Game]（E-ARB-4 已决议 2026-11-28）；只读形式 GetSingletonRead
                                              //  -> const T* [Any]（只读语义保留，授权标注随 THR-R02 修订同步）

type CommandBuffer                            // [Game]（系统内累积，同步点 flush）
  fn CreateEntity() -> Entity                 // O(1) 入队；返回占位 Entity（flush 前不可用）
  fn Add<T>(Entity, T) / Remove<T>(Entity) / Destroy(Entity)   // O(1) 入队
  fn Execute(World&)                          // [Game]；O(累积变更×迁移成本)；单次 flush 事务性
```

**同步点契约（ECS-R04，v1-frozen）**：每帧两个 flush 时机（04 §2.3：S1 系统更新前、S2 渲染提取前）。同步点之间：World 结构不可变、组件指针有效性成立；`Get<T>` 返回指针在**下次结构变更 flush 后全部失效**（含通过 CommandBuffer 的间接变更）。

### 2.4 查询（v1-frozen）

```
type QueryDesc {
  read: span<ComponentId>; write: span<ComponentId>;       // 读写集（2.5/调度器用）
  with/without: span<ComponentId>
}
// 查询声明以本文 §2.4 注册式为准（05 §1.4 模板式写法为示意，语义等价）
fn RegisterQuery(QueryDesc) -> QueryId        // [Game]（初始化期）；O(1) 注册
fn Query(QueryId) -> QueryView                // [Any 只读]；有效至下次结构变更 flush
QueryView:
  fn ChunkCount() -> u32                      // O(1)
  fn ForEachChunk(fn(chunk: ChunkView))       // 逐 chunk 批量访问（SOA 语义，缓存友好）
  fn ForEach(fn(entity: Entity, components...))   // 逐实体便利形式（闭包经 chunk 内指针，O(n)）
ChunkView:
  fn Entities() -> span<Entity>; fn Field<T>(ComponentId) -> span<T>   // SOA 列访问
```

### 2.5 系统注册与调度（ECS-R05；v1-frozen 语义 / 调度器实现 evolving）

```
type SystemDesc {
  name: string_view                            // 唯一
  query: QueryId
  order: u16                                   // 同组内排序
  fn Update(World&, QueryView, const FrameTime&)   // [Game]
}
fn RegisterSystem(SystemDesc) -> SystemId     // [Game]（初始化期）
fn RunSystems(World&, stage: SystemStage)     // [Game]；每帧由 App 驱动
enum SystemStage { PrePhysics, PostPhysics, PreRender }    // 帧内三阶段（v1-frozen）

调度器启动时校验（v1-frozen，ECS-R05；范围 = 声明层可判定项，v1.3 修订对齐宪法 v1.6/ECS-8 §1.1——取代"启动时捕获任意漏声明"表述：条件分支中的未声明访问启动期不可见，由受限访问接口（声明派生 QueryView）+ DEBUG ObserveRwsetAccess 断言 + RELEASE 接口封闭承接，ECS-8 §2.6 权威细则）：
  - 声明层校验（启动）：引用组件 ID 已注册性 / 单例漏纳入 / 闭包相交与串行组划分
  - 访问级一致性（运行期）：Update 内访问未声明的组件 → DEBUG 运行时随机顺序可观测 + 断言（ObserveRwsetAccess）；RELEASE = QueryView 受限访问面封闭，越界写无接口入口
  - 写冲突系统串行执行（读写集闭包相交即串行）；当前实现=按序串行，并行为 M8 项
  - 单例访问必须纳入 QueryDesc.read/write（C6 裁决方向）
```

### 2.6 结构变更统计与性能观测 — v1-evolving

```
type EcsStats { u64 entityCount; u64 archetypeCount; u32 chunkCount;
                u64 structuralChangesThisFrame; u64 queryTimeNs }
fn QueryStats() -> EcsStats                   // [Any]；供性能面板与红线监控
```

### 2.7 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| Entity 布局/语义、ComponentId 注册制、Query/ChunkView 语义、SystemStage、同步点契约 | **v1-frozen** |
| CommandBuffer 方法集、EcsStats 字段、调度器执行策略 | v1-evolving |
| Archetype/Chunk 内部布局、目录页表、稀疏集实现 | internal |

---

## 3. 数据模型

### 3.1 存储布局（对照 05 §1.1；ECS-R01 chunk=16KB）

```
World
 ├─ archetypes: Vector<Archetype*>            // 增删组件 → 跨 archetype 迁移
 │    Archetype { typeMask: ComponentIdSet; chunks: ChunkList; entitySparse: SparseSet<u32 row> }
 │    Chunk(16KB, 64B 对齐)                    // 混合 SOA-in-chunk：每组件一列，列内实体连续
 ├─ directory: 分页实体目录 { Entity → (archetype*, row) }   // O(1)
 └─ scheduler / commandBuffer / stats
```

- **对齐**：chunk 64B 对齐（缓存行）；每列起始对齐到组件 align；
- chunk 大小调整（16KB→其他）须走回归基准（ECS-R01 + ARB-D12）；
- **所有权**：chunk 内存归 World（Tag=ECS，PoolAllocator 分配）；组件值随 chunk 生命周期；`Add<T>` 的入参值按值拷入 chunk；无指针所有权语义；
- **稳态 0 分配（MEM-R05 闭环）**：chunk/目录页经池空闲链复用，稳态零堆分配；池扩容仅发生在实体规模增长期（增长期分配计入 EcsStats 并在性能面板显示）；CommandBuffer 与 undo 日志内存归 World（Tag=ECS，池化复用，稳态零分配）；
- **禁止持有**（对照 ECS-R02/API-R06）：组件内指针/引用/智能指针（注册期拒绝）；组件字段引用其他实体的组件（只允许 Entity 句柄或资源 Handle）；跨帧缓存 `Get<T>` 返回的指针。

### 3.2 Entity 目录

- 分页表（页 64K 槽位），页惰性分配（Tag=ECS）；销毁槽位入复用链 + gen 递增；
- 悬垂 Entity 访问：`Get` 返回 nullptr + DEBUG 告警（ECS-R03，无崩溃）。

---

## 4. 关键流程时序

### 4.1 初始化

```
App（装配层）→ ECS::Init(EcsConfig{ expectedEntities, componentCapacity })
  ├─ 目录与 archetype 存储预分配（Tag=ECS）
  ├─ [Game] 组件注册 API 调用点 = 各模块 Init 内部（装配序 App §2 阶段 3：Renderer 注册
  │   MeshRenderer、Physics 注册 RigidBody、Scene 注册 Hierarchy…——F-1 勘误对齐）
  │   → 注册冲突（重名/重复 ID）= 启动失败 Result（App 终止）
  ├─ 各模块注册系统（读写集声明）→ 调度器拓扑排序 + 读写集完整性校验（失败 = 启动失败）
  └─ 返回 Result<void>
等待点：无（同步，预算 <10ms）
```

### 4.2 每帧更新（App 驱动）

```
[同步点 S1] CommandBuffer.Execute（消费上一帧累积结构变更，含物理写回命令）
[RunSystems(PrePhysics)] → Physics 模块步进（自有线程）→ 事件/写回命令入队
[RunSystems(PostPhysics)] → 玩法系统
[同步点 S2] Execute + 事件派发（分工说明：Core BeginFrame 的 S0 派发跨线程 Publish 队列；
  S2 此处的派发指物理/玩法事件经 Core 总线的第二轮投递——两轮并存，S0=跨线程入队消费，S2=本帧事件消费）
[RunSystems(PreRender)] → 渲染提取（Renderer 读 QueryView，写 DoubleBufferArena）
帧末：结构变更统计落 EcsStats；未 flush 的残留命令 = DEBUG 断言
```

> **实施期义务（E-ARB-5⊃E-ARB-4 决议，方案 A，2026-11-28）**：并行写正式授权扩大数据竞争面，以下三项为 **M8 并行调度落地前置项**——①全引擎 System 读写集审计；②调度器校验器升级（并行写冲突校验）；③ECS-R04 同步点语义与 THR-R03 关联证据在 M8 实施时重新证明（登记为实施期义务）。

### 4.3 关卡切换事务（Scene 驱动，本模块配合）

```
Scene: 旧 Level 实体集 Destroy（命令缓冲批量入队）→ 新 Level Instantiate（同缓冲）
     → 单次 Execute = 原子切换（事务级回滚：受影响 archetype 快照——低频事务，不受帧预算约束；
       与常规 flush 的 undo 日志机制区分，见 §5）
等待点：Execute 在 [Game] 同步点内完成；新场景资源 Ready 之前 Entity 占位不激活（Scene 详设）
```

### 4.4 销毁

```
App → ECS::Shutdown()
  ├─ 拒绝新的系统执行；清空命令缓冲（未执行结构变更记 Warn 日志）
  ├─ 逐 archetype 释放 chunk（Tag=ECS 统计归零校验）
  └─ 组件注册表保留（进程级，直到进程退出）
```

---

## 5. 异常与失败路径

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 组件注册冲突（重名/哈希碰撞/非法字段类型） | 注册失败 + Result 错误（0x0004_xxxx ECS 段：0001 DuplicateName / 0002 InvalidComponentLayout / 0003 WriterSetIncomplete / 0004 DuplicateId） | 启动期失败 = App 终止（无法降级，属工程错误） |
| 读写集校验失败（声明层违规） | 启动失败同上（0003）；访问级漏声明 = DEBUG 随机执行顺序暴露竞争（断言）+ RELEASE 受限访问接口封闭（无写入口，发生前不可达——ECS-8 §2.6） | 不静默放行（C6/R3 缓解） |
| chunk 容量满 | 追加新 chunk（O(1)），无失败路径（除 OOM→Core 失败路径） | — |
| 结构变更 flush 中途 OOM | 事务回滚：按 undo 日志逆序撤销已执行命令（常规 flush 回滚默认机制），返回 OutOfMemory，World 保持一致（S1 前状态） | 下一帧重试；连续失败 → Fatal 日志 |
| 悬垂 Entity/句柄访问 | Get→nullptr + DEBUG 告警； Destroy(死实体)→NotFound | 不崩溃（ECS-R03 结构性保证） |
| 命令缓冲引用已死实体 | 入队时 DEBUG 校验，flush 时静默跳过 + Warn 计数 | — |
| QueryView 过期使用 | 迭代器持有 archetype 版本号，过期访问 = DEBUG 断言 / RELEASE 返回空视图 + 告警计数 | — |

---

## 6. 性能预算与约束（M2 验收口径）

| 项 | 预算 | 复杂度 |
|---|---|---|
| Create/Destroy | O(1) 摊还 / O(组件数) | <200ns / <2µs（10 组件实体） |
| Get<T>/Has<T> | O(1) | <50ns（目录+稀疏集两次间接） |
| Add/Remove（archetype 迁移） | O(组件数) | <2µs/实体 |
| 查询迭代 | O(实体数)，chunk 级批量 | 10 万实体全遍历 <1.5ms（含组件访问） |
| 同步点 S1/S2 flush | O(累积变更×迁移成本) | M2 验收口径：**≤1000 次结构变更 @10 万实体规模，flush <2ms**；批量同型迁移（同 archetype 转移走 chunk 级搬运）按批摊还——与单次迁移 <2µs 预算换算自洽（1000×2µs=2ms 上界） |
| RunSystems 调度开销 | O(系统数) | <10µs/帧 |
| World 内存 | ≤ 256MB @100 万实体 × 8 组件（假设：组件均值 ≤24B、chunk 有效率 ≥85% 告警线；均值更大时按比例上修并在面板显示实际值） | Tag=ECS |
| 单帧结构变更 | 软目标 ≤1000 次（超限→检查迁移抖动，07 R2） | EcsStats 监控 |

**热点函数**：Get<T>（稀疏集路径）、ForEachChunk（SOA 列访问，剔除/物理写回热点）、SparseSet Add/Remove。**性能风险点**：高频 Add/Remove 的 archetype 迁移抖动（ARB-D12 滞留缓冲备选）；闭包式 ForEach 的间接层开销（RELEASE 内联验证）。

**压测验收**（M2，进入回归基准）：10 万实体规模下 ≤1000 次结构变更的同步点 flush <2ms（批量同型迁移摊还）；10 万实体 × 3 系统 full tick <8ms；悬垂访问 100% 捕获（DEBUG 测试集）。

---

## 7. 序列化/持久化规则

- 本模块不落盘，但向 Scene 序列化提供**三项冻结保证**（05 §3 依赖）：
  1. `ComponentId` 跨启动稳定（注册顺序无关：按注册名哈希分配，冲突 = 启动失败）；
  2. 组件值可安全块拷贝（trivially copyable 注册门槛）；
  3. `ComponentDesc.serializer` 钩子（字段读写清单）由领域模块提供，Scene 按钩子遍历——ECS 不理解字段语义；
- 版本兼容归 Scene（schemaId 0x0003，[Core §7 登记表](core_module_detailed_design.md)）；组件字段演进 = 对应领域模块的序列化钩子演进 + Scene 迁移器，ECS 契约不变。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 生命周期 | Create/Destroy 槽位复用 + gen 递增；Null 实体全 API 安全；10^7 次增删稳定性 |
| 组件 | 注册重复名失败；含指针组件注册被拒（静态+动态双重校验用例）；Tag 组件零占用；单例读写 |
| 结构变更 | 同步点外直接 Add/Remove 的 DEBUG 断言；CommandBuffer 事务回滚（flush 中 OOM 注入）；命令引用已死实体跳过 |
| 查询 | with/without 过滤正确性；QueryView 过期检测；chunk 满后追加；ForEachChunk SOA 列布局验证（stride/对齐） |
| 调度 | 声明层违规捕获（注入未注册 ID/单例漏纳入系统）；访问级漏声明：条件分支写未声明组件系统启动通过 + DEBUG 运行期断言命中；写冲突串行序；SystemStage 分组执行顺序 |
| 边界 | 100 万实体目录分页；chunk 有效率告警线；组件数上限（TypeMask 溢出处理） |
| 异常 | OOM 注入（目录页/chunk 分配失败路径）；EcsStats 一致性（统计 vs 实际） |
| 性能 | §6 压测三项进回归基准 |
| 合规 | ECS 头文件无 RAHI/Asset/Renderer 符号扫描（X02）；组件注册表指针成员扫描（ECS-R02） |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| E-ARB-1 | 高频结构变更的 archetype 滞留缓冲（迁移抖动 vs 内存驻留） | ARB-D12 / 07 R2 | 触发条件：实测同步点 >2ms 后立项 |
| E-ARB-2 | 常规 flush 回滚机制选型（guardian 工单②）：undo 日志（**当前默认表述**）vs 受影响 archetype 快照 vs 整 World 快照 | guardian R1 / MEM-R05 | 整 World 快照仅限关卡切换事务（§4.3，低频）；undo 日志为默认后本工单可关闭 |
| E-ARB-3 | 并行调度启用时机与 DEBUG 随机顺序常开策略 | 07 D1 / R3 | M8 落地前决定随机顺序是否进 RELEASE 构建选项 |
| E-ARB-4 | 单例组件是否允许从非 Game 线程只读访问（当前：允许，GetSingletonRead [Any] 只读）——**✅ 已决议（2026-11-28）：作为 E-ARB-5 子集一并落定（方案 A），只读语义保留，授权标注随 THR-R02 修订同步** | THR-R02 | 物理线程读取 InputSingleton 场景 |
| E-ARB-5 | 组件并行写权限模型（guardian 工单①）：A=修订 THR-R02 为"结构仅主线程可变，组件值按读写集可并行写" vs B=维持仅主线程可变（M8 并行仅只读拆分）——**✅ 已决议（2026-11-28）：方案 A（E-ARB-5⊃E-ARB-4 合并裁决，ARB-D06）。THR-R02 已修订为 v2；宪法 + YAML evidence_hints + 04 §2.3 已同步；GetMutable 的 M8 授权语义据此落定（并行写正式授权，结构变更仍仅主线程）；实施期义务（System 读写集审计、调度器校验器升级、ECS-R04/THR-R03 关联证据重证明）登记于 §4.2 注记** | guardian R1 / THR-R02 / 07 R3 | 物理写回/渲染提取外的并行写场景按声明读写集放行 |
