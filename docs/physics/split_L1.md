# Physics 模块拆分文档（split_L1）

> 文档版本：v1（2026-11-28）
> 输入：`docs/physics_module_detailed_design.md` v1.2（评审通过；P-ARB-1~5 放行——对标闸门已关闭，遗留决策点按详设 §9 现状口径内化，不阻塞拆分）
> 冻结落卷（2026-11-29）：本层拆分契约冻结，叶子详设为权威生效版本
> 基准：`docs/ARCHITECTURE.md`、`docs/01_modules_dag.md` v1.3（Physics 边集 `Physics → [ECS, Asset, Core, Math]` + 业务→Profiler 显式边 `Physics → Profiler`）、`docs/02_layers_contracts.md` §2.2、`docs/03_constitution.md` v1.3（DEP-R06 / THR-R07 / THR-R02 v2 / THR-R09 / THR-R03）、`rules/engine_rules.yaml`、`docs/global_deps.md` v1.3
> 输出目录：`docs/physics/`（本文档为该模块拆分根文档）
> 上限规约：叶子模块预估业务 C++ 代码 ≤500 行（ARCHITECTURE.md 规约 4）

---

## 1. 拆分依据

1. **详设职责分组**：详设 §1.1 定位 Physics 为"Jolt 的代理与隔离墙 + 编排层"。拆分优先按**数据/职责**切分：契约类型（§2/§3 数据模型）、Jolt 世界封装（§4.1/§5）、体同步（§2.2/§4.3）、步进调度（§4.2）、数据通道（§3 写回/输入命令）、查询（§2.3）、事件（§2.4）、观测（§2.5）——不按文件/面板随意切分。
2. **线程边界即解耦边界**：详设天然存在三条 THR-R03 合法跨线程通道——①碰撞事件 MPSC（4096）；②写回命令 MPSC；③Game→Physics 输入命令 MPSC（1024）。这三条通道是拆分的**天然切缝**：物理线程侧（stepper）与 Game 线程侧（S1 编排、事件 Publish）分属不同叶子，队列所有权各自唯一，不产生循环依赖。
3. **Jolt 隔离双层化**：DEP-R06 只要求 `JPH::` 限于 `src/physics/`；本拆分在其上**加严**为模块内纪律——仅 6 个叶子允许 include Jolt（world / shape_build / body_registry / body_sync / stepper / query），其余 5 个叶子（contracts / writeback / events / stats / facade）对 Jolt 无感知，`JPH::` 类型不跨叶子传递（叶间接口一律使用 contracts 值类型）。此为模块内加严约束，非宪法要求，目的是让冻结 ABI 类型与编排门面可独立演进与测试。
4. **行数收敛**：全模块预估业务 C++ 约 2390 行（含类型定义与契约注释，明细见 §2/§3 各叶），第一层按职责域聚合后：
   - 世界与体域 ≈930 行 **>500** → 标记【非叶子，继续拆分】，下钻第二层为 4 叶；
   - 步进与通道域 ≈750 行 **>500** → 标记【非叶子，继续拆分】，下钻第二层为 3 叶（共享物理线程边界但经队列解耦后职责可分）；
   - 契约 ≈150 / 查询 ≈200 / 观测 ≈110 / 门面 ≈250 → 均 ≤500，直接叶子。
5. **冻结面集中**：v1-frozen 项（Payload 布局、查询类型、事件结构、Step 语义、固定步进契约）各自归属唯一叶子（contracts / stepper / events），避免冻结语义跨叶漂移；v1-evolving 项（PhysicsConfig、collisionMatrix、PhysicsStats 字段）归属同样唯一（contracts / world / stats）。
6. **待裁点落位**：工单①（写回消费点）、P-ARB-2（同步/异步步进）、P-ARB-5（插值归属）均收敛于 writeback + stepper 两叶的边界接口上，不影响本次拆分拓扑；P-ARB-1 收敛于 shape_build 单叶；P-ARB-3 收敛于 events 单叶。各待裁点在对应叶子行内标注，不扩散。

---

## 2. 第一层拆分（L1）

### L1-1 契约与类型 contracts【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 模块对外 ABI 的唯一定义点：RigidBodyPayload / ColliderPayload / ShapeDesc / BodyType / PhysicsConfig（§2.1/§2.2）、RayHitInfo / QueryFilter（§2.3）、CollisionEvent / EventPhase（§2.4）、PhysicsStats（§2.5）、写回命令与输入命令结构（§3）；ABI 档位总表（§2.6）的落点 |
| 详设章节映射 | §2.1、§2.2（类型部分）、§2.3（类型部分）、§2.4（类型部分）、§2.5（类型部分）、§2.6、§3（命令结构）、§7（Payload 布局 frozen 约定） |
| 依赖 | 外部：ECS（Entity）、Math（Vec3/Quat）、Core（Result）；模块内：**零依赖（模块 DAG 最底层）** |
| 预估业务 C++ 行数 | ≈150 |
| 不再下钻理由 | ≤500 行；纯类型/POD 定义，无行为逻辑；所有叶子的公共接口都消费此叶类型，必须位于 DAG 底层 |
| 豁免标注 | 无 |

### L1-2 世界与体域 world_bodies【非叶子，继续拆分 → 第二层 L2-2a/2b/2c/2d】

| 项 | 内容 |
|---|---|
| 职责边界 | Jolt 世界生命周期、碰撞形状构建、体↔实体映射、ECS 结构变更→物理体的同步（详设 §2.2/§3/§4.1/§4.3/§5） |
| 详设章节映射 | §2.2、§3、§4.1、§4.3、§5、§6、§7（形状缓存无持久化承诺） |
| 依赖 | 外部：ECS、Asset、Core、Math；模块内：contracts |
| 预估业务 C++ 行数 | ≈930（world ≈280 + shape_build ≈200 + body_registry ≈130 + body_sync ≈320） |
| 下钻理由 | 超 500 行上限；四个子职责边界清晰——世界封装（Jolt 生命周期/错误隔离）、形状构建（Asset 数据消费）、映射表（纯数据结构）、体同步（ECS 命令消费），相互经窄接口单向协作，无强耦合 |
| 豁免标注 | 无 |

### L1-3 步进与通道域 step_channels【非叶子，继续拆分 → 第二层 L2-3a/3b/3c】

| 项 | 内容 |
|---|---|
| 职责边界 | 物理线程固定步进循环、物理↔Game 三条 MPSC 数据通道、碰撞事件策略与发布（详设 §2.4/§3/§4.2/§5） |
| 详设章节映射 | §2.2（Step）、§2.4、§3、§4.2（步进段）、§5（步进超时/满载路径）、§6（事件吞吐） |
| 依赖 | 外部：ECS、Core、Math；模块内：contracts（+L2 下钻后的 world/body_registry 等） |
| 预估业务 C++ 行数 | ≈750（stepper ≈320 + writeback ≈180 + events ≈250） |
| 下钻理由 | 超 500 行上限；三者共享物理线程边界但经 THR-R03 队列解耦——步进循环（含 Jolt ContactListener 适配）、命令通道（写回/输入 MPSC + 插值快照）、事件策略（队列/丢弃/Publish）职责可分且依赖单向 |
| 豁免标注 | 无 |

### L1-4 查询域 query【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | Raycast / SweepCast / OverlapSphere / OverlapBox 查询实现、QueryFilter 应用、per-thread FrameArena 结果缓冲（并发封闭性）、Result 化（0x0007 段 NoHit / InvalidParam） |
| 详设章节映射 | §2.3（全部）、§6（Raycast 预算）、§8（golden 对账、span 当帧失效用例锚点） |
| 依赖 | 外部：Math、Core（FrameArena/Result）；模块内：contracts、world、body_registry |
| 预估业务 C++ 行数 | ≈200 |
| 不再下钻理由 | ≤500 行；四类查询共享 broadphase 访问、过滤语义与缓冲策略，属单一职责内聚 |
| 豁免标注 | 无 |

### L1-5 观测域 stats【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | PhysicsStats 原子/锁快照聚合发布（防 u32/f64 撕裂，THR-R03）、bodyCount/activeBodies/lastStepMs/eventsPerFrame/droppedStayEvents/droppedAll 计数归集、QueryPhysicsStats；Physics→Profiler 低侵入打点（v1.3 显式允许边） |
| 详设章节映射 | §2.5（全部）、§2.4（dropped 计数产出口径引用，计数产出在 events 叶、归集在本叶）、§6（内存预算观测） |
| 依赖 | 外部：Core（原子原语）、Profiler（打点，显式边）；模块内：contracts |
| 预估业务 C++ 行数 | ≈110 |
| 不再下钻理由 | ≤500 行；纯观测聚合，无业务逻辑 |
| 豁免标注 | 无 |

### L1-6 模块门面 facade【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 模块编排层唯一入口：Init/Shutdown 生命周期（§4.1/§4.4）、SyncBodies→事件消费→写回应用→PrePhysics 的 S1 编排序（§4.2）、RegisterPhysicsComponents + 序列化钩子注册（§2.1/§7）、降级模式对外切换（§5）、THR-R09 物理段关停顺序驱动；对 Editor/App 暴露的公共 API 即此叶 |
| 详设章节映射 | §1.1（编排层定位）、§2.1、§2.2（Init/Shutdown 签名）、§4.1、§4.2（S1 编排序）、§4.4、§5（降级模式对外行为）、§7（serializer 钩子注册） |
| 依赖 | 外部：ECS、Asset、Core；模块内：contracts 及全部其余叶子（编排汇聚点，位于模块 DAG 顶层） |
| 预估业务 C++ 行数 | ≈250 |
| 不再下钻理由 | ≤500 行；编排逻辑本身薄（调用序 + 生命周期状态机），复杂实现均已在下游叶子 |
| 豁免标注 | 无 |

---

## 3. 第二层拆分（L1-2 / L1-3 下钻）

### L2-2a Jolt 世界封装 world【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | Jolt PhysicsSystem / JobSystem 创建销毁（单精度、numThreads、collisionMatrix）、Jolt 分配器挂钩（MemTag=Physics）、**错误路径隔离**（P0-2 方案①：自定义 AssertFailedFcn 在触达 Core Verify/abort 前拦截→记日志→转降级模式）、降级模式状态机（无步进 + 查询 NoHit） |
| 详设章节映射 | §2.2（PhysicsConfig 消费）、§4.1（世界创建）、§5（Jolt 初始化失败 / Jolt 断言两行）、§6（≤32MB 预算） |
| 依赖 | 外部：Core（分配器/日志）；模块内：contracts。**允许 include Jolt** |
| 预估业务 C++ 行数 | ≈280 |
| 不再下钻理由 | ≤500 行；世界生命周期与错误隔离共享同一 Jolt 上下文与降级状态，切开需跨叶传递降级状态，得不偿失 |
| 豁免标注 | 无 |

### L2-2b 形状构建 shape_build【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | ShapeDesc 值描述符 → Jolt 形状转换（Box/Sphere/Capsule/Convex/Mesh）、PhysicsMesh CPU 块读取（Asset，A-ARB-6 访问合规性分支语义）、形状缓存表（Tag=Physics，首建 <5ms / 缓存 <50µs）、非法 Shape（零尺寸/NaN）拒绝 |
| 详设章节映射 | §2.1（ShapeDesc）、§3（碰撞网格数据来源）、§4.3（形状缓存）、§5（网格数据缺失 / 非法 Payload 行）、§6（体创建预算）；**P-ARB-1 全部收敛于此叶**（构建时机/缓存上限/运行期 Mesh 体构建语义，随 A-ARB-6/工单③联动） |
| 依赖 | 外部：Asset（PhysicsMesh CPU 块）、Math、Core；模块内：contracts。**允许 include Jolt** |
| 预估业务 C++ 行数 | ≈200 |
| 不再下钻理由 | ≤500 行；描述符转换与缓存共享同一缓存表数据结构 |
| 豁免标注 | 无 |

### L2-2c 体映射表 body_registry【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | Entity↔BodyID 双向哈希映射（O(1)）、悬垂实体判定与过滤（ECS-R03 代际语义）、映射增删的唯一变更入口；BodyID 为 Jolt 内部类型不外泄（出叶接口一律 Entity 或 opaque id） |
| 详设章节映射 | §3（映射表）、§4.3（悬垂实体事件过滤）、§3（禁止持有清单） |
| 依赖 | 外部：ECS（Entity）、Core（容器/分配器）；模块内：contracts。**允许 include Jolt**（仅 BodyID 存储需要） |
| 预估业务 C++ 行数 | ≈130 |
| 不再下钻理由 | ≤500 行；纯数据结构 + 唯一变更入口，供 body_sync/stepper/query/events 共同消费 |
| 豁免标注 | 无 |

### L2-2d 体同步 body_sync【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | SyncBodies：消费 ECS CommandBufferDelta（创建/销毁/组件增删）→ 体创建/销毁/迁移（BodyType 切换）、Payload 合法性校验（负质量/零尺寸/NaN → InvalidParam + DEBUG 告警，该实体无物理体不崩溃）、销毁立即 + 本帧事件过滤协调、Mesh 体加载期预建清单核对（A-ARB-6 方案 A 分支） |
| 详设章节映射 | §2.2（SyncBodies）、§3（所有权）、§4.3（全部）、§5（非法 Payload / 网格缺失两行）、§8（同步用例组） |
| 依赖 | 外部：ECS、Asset、Math、Core；模块内：contracts、body_registry、shape_build、world。**允许 include Jolt** |
| 预估业务 C++ 行数 | ≈320 |
| 不再下钻理由 | ≤500 行；命令消费→校验→体操作为单一数据通路，切开将把校验与体操作强行分离 |
| 豁免标注 | 无 |

### L2-3a 步进循环 stepper【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 物理线程生命周期与固定步进循环（h=1/60、追赶 ≤maxSubSteps、超限时间缩放防死亡螺旋）、确定性模式（同输入同结果）、步进循环起点消费输入命令队列、写回命令产出、**Jolt ContactListener 适配器**（物理线程内将 Jolt 接触回调转译为 CollisionEvent 并调用 events 叶入队 API——Jolt 触点收敛于此，events 叶对 Jolt 无感知）；P-ARB-2 同步/异步模式开关落点（M2 简化同步实现允许，同步等待上界 = maxSubSteps × 单步预算，THR-R08 显式合规） |
| 详设章节映射 | §2.2（Step 语义，v1-frozen）、§3（输入命令消费时机）、§4.2（步进段）、§5（步进超时/Physics 线程崩溃两行）、§6（单步 <4ms）、§8（步进用例组） |
| 依赖 | 外部：Core（线程原语——src/physics/ 在 THR-R06 allowed_dirs 白名单内，物理线程创建合法）；模块内：contracts、world、body_registry、writeback、events。**允许 include Jolt** |
| 预估业务 C++ 行数 | ≈320 |
| 不再下钻理由 | ≤500 行；步进循环/追赶策略/ContactListener 同属物理线程边界内逻辑，经队列对外解耦后内部高内聚 |
| 豁免标注 | 无 |

### L2-3b 命令通道 writeback【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 写回命令缓冲（Physics→Game MPSC，仅覆盖平移/旋转、保留层级 scale——Scene TransformPayload 契约）、Game→Physics 输入命令队列（MPSC 1024 有界，满载 TryPush 失败返回错误不静默丢弃）、S1 写回应用助手（经 ECS CommandBuffer 组件值更新，非结构变更）、插值状态快照（上一物理步变换）；**工单①（写回消费点 S1 vs S2）与 P-ARB-5（插值归属）收敛于此叶边界**，按详设现状口径（方案 A：S1 消费）表述不预设立场 |
| 详设章节映射 | §2.2（Step 产出）、§3（写回命令/输入命令队列/插值状态三段）、§4.2（写回应用段）、§8（THR-R07/ECS-R04 时序验证锚点） |
| 依赖 | 外部：ECS（CommandBuffer/组件值更新）、Math（Vec3/Quat）、Core（MPSC 原语，THR-R03）；模块内：contracts。**禁止 include Jolt** |
| 预估业务 C++ 行数 | ≈180 |
| 不再下钻理由 | ≤500 行；两条 MPSC + 快照为纯数据通道设施，无业务逻辑 |
| 豁免标注 | 无 |

### L2-3c 事件策略 events【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 碰撞事件 MPSC 有界队列（4096，THR-R03）所有权与满载策略：Stay 类可丢弃（droppedStayEvents 计数）→ Stay 清空仍满载 → 当步事件产出冻结（droppedAll + Error 级诊断告警——不经 Core §5.3 崩溃报告路径）；任意分支有界且物理线程不阻塞；S1 消费 + Publish 到 Core 事件总线（每帧 ≤1000 预算，超出仅计数；Begin/End 永不丢弃为 v1-frozen 语义）；订阅契约（玩法经 Core 总线订阅，单向解耦 DEP-R09）；**P-ARB-3 参数（容量/冻结阈值）收敛于此叶** |
| 详设章节映射 | §2.4（全部，v1-frozen）、§4.2（S1 事件消费段）、§4.4（关停排空）、§5（事件队列满载行）、§8（事件用例组） |
| 依赖 | 外部：Core（事件总线/MPSC/日志）；模块内：contracts（CollisionEvent 已含 Entity 对，消费 body_registry 由 stepper 侧转译完成后入队，本叶不需要）。**禁止 include Jolt、禁止 include ECS** |
| 预估业务 C++ 行数 | ≈250 |
| 不再下钻理由 | ≤500 行；队列所有权 + 丢弃/冻结策略 + Publish 预算共享同一状态机（满载分支互斥推进），切开需跨叶传递队列水位状态 |
| 豁免标注 | 无 |

---

## 4. 模块内依赖子图（无环声明）

```
contracts (ABI 类型/命令结构, 零模块内依赖, DAG 最底层)
   ↑
   ├─ world (Jolt 世界/错误隔离/降级模式)          ← Core
   ├─ shape_build (ShapeDesc→Jolt 形状/缓存)       ← Asset, Math, Core
   ├─ body_registry (Entity↔BodyID 双向映射)       ← ECS, Core
   ├─ writeback (写回 MPSC/输入 MPSC/插值快照)     ← ECS, Math, Core
   ├─ events (事件队列/满载策略/Publish)           ← Core
   ├─ stats (快照聚合/Profiler 打点)               ← Core, Profiler
   │
   ├─ body_sync  → world, shape_build, body_registry, contracts   ← ECS, Asset, Math, Core
   ├─ query      → world, body_registry, contracts                ← Math, Core
   │
   └─ stepper    → world, body_registry, writeback, events, contracts ← Core
        ↑
facade (编排汇聚点) → contracts, world, shape_build, body_registry,
                      body_sync, query, writeback, events, stats, stepper  ← ECS, Asset, Core
```

- 拓扑序：**contracts → {world, shape_build, body_registry, writeback, events, stats} → {body_sync, query} → stepper → facade**，无环；
- 循环依赖检查要点：stepper → events 为**单向生产边**（stepper 的 ContactListener 适配器调用 events 入队 API），events 不反向感知 stepper；writeback 被 stepper（生产端）与 facade（S1 应用端）两侧使用，自身无上行依赖；facade 位于顶层，无任何叶子反向依赖 facade；
- 各叶子外部依赖均 ⊆ Physics 模块允许集合 `{ECS, Asset, Core, Math, Profiler}`（01 §3.1 边清单 + global_deps.md v1.3，逐叶核对见 §2/§3"依赖"行），**Physics → Renderer/RAHI/Scene/Editor/App 全程零出现**（banned_edges 合规）；
- 模块级出边不变：Physics → [ECS, Asset, Core, Math, Profiler]，拆分不新增任何跨模块出边；`JPH::` 符号限定于 src/physics/ 内 6 个叶子（world/shape_build/body_registry/body_sync/stepper/query），较 DEP-R06 加严，见 §1.3。

## 5. 各叶子禁止调用清单（统一 + 特化）

**统一禁令（全部叶子）**：
- 禁止 include Renderer/RAHI/Scene/Editor/App 任何头文件（banned_edges：`Physics → Renderer/RAHI/Scene/Editor/App`）；
- 禁止平台 OS 条件编译宏（DEP-R03，Physics 无白名单目录）；
- 堆分配一律经 Core 分配器，MemTag=Physics（MEM-R01）；禁止 `malloc/new` 直呼；
- 公共头文件禁止出现 `JPH::` 符号与 `#include <Jolt>`（DEP-R06 [AUTO] 符号扫描）；Jolt include 仅限 §4 所列 6 叶的 .cpp/内部头；
- **通行证机制注记（工单包⑩ W-2 已决议·路线②，2026-11-28）**：6 Jolt 白名单叶对 JPH:: 系统能力的访问形态 = 经 world 叶唯一签发的 **JoltPassport** 受限引用持有（Passport 禁出 6 叶集——禁传 writeback/events/stats/facade 及模块外；持有者名单机读核对登记于 `rules/engine_rules.yaml` DEP-R06 注记：JPH:: 符号扫描限 6 白名单叶 + Passport 持有者名单双向核对）；
- 步进回调路径上禁止直接修改任何 ECS 状态（THR-R07 [ARB]）——写 ECS 仅允许经 writeback 命令 / ECS CommandBuffer 在 S1 完成；
- 跨线程共享可变状态仅允许经三条 MPSC 通道与 stats 原子快照（THR-R03）；禁止无界队列；
- `std::thread`/线程创建仅允许出现在 stepper（facade 驱动启停），其余叶子禁止（THR-R06；src/physics/ 虽在 allowed_dirs，模块内加严收敛）。

**特化补充**：
- contracts：禁止 include Jolt、Asset、ECS 实现头（Entity 值类型除外）；禁止任何行为逻辑与全局可变状态；Payload 字段只增不改位宽（frozen 布局）；
- world：禁止向其他叶子暴露 JPH:: 类型（降级模式查询行为以 bool/枚举对外表达）；
- shape_build：禁止缓存 Asset 资源句柄跨同步点（A-ARB-6 方案 A 访问合规性；CPU 块仅在构建窗口内访问）；禁止绕过缓存表直接构建 Mesh 形状（P-ARB-1 收敛点）；
- body_registry：禁止在步进回调线程之外的线程写入（Owner=[Game] 主控，详设 §3）；悬垂判定必须走 ECS 代际校验，禁止裸索引（ECS-R03）；
- body_sync：禁止在 S1 之外执行体创建/销毁；非法 Payload 拒绝必须保留 ECS 组件数据（仅跳过体构建，不删组件）；
- query：严格只读——禁止写 ECS、写映射表、写世界状态；结果 span 禁止跨帧持有（MEM-R02 当帧语义）；共享复用结果缓冲禁止（per-thread FrameArena，[Any] 并发封闭性）；
- stepper：步进循环内禁止调用 facade/S1 侧任何 API（单向）；ContactListener 转译只允许调用 events 入队 API，禁止直接 Publish Core 总线；
- writeback：禁止触碰 Jolt；输入命令队列满载禁止静默丢弃（TryPush 失败必须上浮错误）；写回仅覆盖平移/旋转，禁止改写 scale（Scene TransformPayload 契约）；
- events：禁止 include Jolt/ECS；Begin/End 类事件禁止丢弃（v1-frozen）；禁止分帧发布规避每帧 ≤1000 预算（Core Payload 当帧有效契约）；禁止向订阅者暴露物理队列本体（订阅只走 Core 总线，DEP-R09）；
- stats：禁止写任何模拟状态；快照聚合禁止无锁读撕裂字段（原子/锁快照强制）；
- facade：禁止包含步进/Jolt/形状构建实现细节（纯编排）；关停顺序必须按 THR-R09 物理段执行（停产帧 → join 有界 2s → 排空事件队列 → 世界销毁），禁止偏离自毁。

## 6. 汇总：叶子清单

| # | 叶子 | 层 | 预估业务 C++ 行数 | 允许 Jolt | 豁免 |
|---|---|---|---|---|---|
| 1 | contracts（ABI 类型/命令结构唯一定义点） | L1 | ≈150 | 否 | 否 |
| 2 | world（Jolt 世界/错误路径隔离/降级模式） | L2 | ≈280 | 是 | 否 |
| 3 | shape_build（形状构建/缓存，P-ARB-1 收敛） | L2 | ≈200 | 是 | 否 |
| 4 | body_registry（Entity↔BodyID 双向映射） | L2 | ≈130 | 是 | 否 |
| 5 | body_sync（ECS 结构变更→体同步） | L2 | ≈320 | 是 | 否 |
| 6 | query（Raycast/Sweep/Overlap，只读） | L1 | ≈200 | 是 | 否 |
| 7 | stepper（步进循环/ContactListener 适配，P-ARB-2 落点） | L2 | ≈320 | 是 | 否 |
| 8 | writeback（写回/输入 MPSC/插值快照，工单①/P-ARB-5 收敛） | L2 | ≈180 | 否 | 否 |
| 9 | events（事件队列/满载策略/Publish，P-ARB-3 收敛） | L2 | ≈250 | 否 | 否 |
| 10 | stats（观测快照/Profiler 打点） | L1 | ≈110 | 否 | 否 |
| 11 | facade（Init/Shutdown/S1 编排/组件注册） | L1 | ≈250 | 否 | 否 |

全模块合计 ≈2390 行，全部叶子 ≤500 行，**无【拆分豁免，待仲裁】项**。口径对账：§1.4 聚合（930 = 280+200+130+320；750 = 320+180+250；150/200/110/250 单列）与 §2/§3 各叶明细、本表一致。

**强耦合点说明（不构成豁免，留档）**：① stepper 与 events 在物理线程边界相邻（ContactListener 转译），已按"监听器归 stepper、队列与策略归 events"单向解耦，依赖单向无环，不申请豁免；② facade 的 S1 编排序与 ECS §4.2 口径绑定，写回消费点归属为工单①语义待裁，属**时序语义**问题而非行数/耦合问题，已在 writeback 叶标注，移交收口 Agent 跟踪，不计豁免。

## 7. 移交说明

1. 拆分文档已完成，提交 **engine-architecture-guardian** 校验：模块内依赖子图无环（§4，拓扑序 contracts → {world, shape_build, body_registry, writeback, events, stats} → {body_sync, query} → stepper → facade）、各叶外部依赖 ⊆ Physics 允许集合、粒度合理性（全部 ≤500）、Jolt 符号叶子限定与 DEP-R06 一致性、THR-R06 线程创建叶子收敛。
2. Guardian 校验通过后，11 个叶子进入 **module-designer** 精细设计阶段（API 签名/时序不属于本文档范围）。
3. 冻结面提示给 designer：v1-frozen 项（Payload 布局 → contracts；Step 语义/固定步进契约 → stepper；事件结构/Begin-End 必达 → contracts+events；查询类型 → contracts）各自归属唯一叶子，精细设计不得跨叶复述或改写冻结语义。
4. 待裁点移交提示：工单①（写回消费点，联动 ECS §4.2/04 §2.3）、P-ARB-2（Step 同步/异步，M5 前裁决）、P-ARB-3（事件满载参数）、P-ARB-1（Mesh 构建时机，联动 A-ARB-6/工单③）、P-ARB-5（插值归属，联动 RD-ARB-6）——均已收敛到唯一叶子（§2/§3 行内标注），精细设计阶段按详设现状口径表述，不得预设裁决立场。
