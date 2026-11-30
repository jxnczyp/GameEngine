# Physics 模块详细设计

> 文档版本：v1.2（2026-11-27）　评审状态：**通过**（架构收口官 R2 复审，2026-11-27）
> 【叶子层冻结落卷 2026-11-29】11 叶全部冻结，模块进入拆分后冻结态
> 上位文档：[03 宪法](03_constitution.md)（DEP-R06、THR-R07）· [04 运行时模型](04_memory_thread_gpu.md) §2.1/§2.3 · [01 模块DAG](01_modules_dag.md)
> 公共类型引用：Handle/Result/Job（[Core](core_module_detailed_design.md)）；Entity/CommandBuffer（[ECS](ecs_module_detailed_design.md)）；TransformPayload（[Scene](scene_module_detailed_design.md)）；Math 类型（[Math](math_module_detailed_design.md)）。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | 驳回 | P0×2（DebugDraw 禁边违规 / 崩溃契约冲突）+ P1×4（写回时点 / 输入通道缺失 / 查询缓冲竞争 / 满载封闭性）+ P2×8 + 工单①②③ |
| R2 | **通过** | P0/P1 全部落实；4 条非阻塞观察已并入正文（Publish ≤1000 / droppedAll 字段 / 诊断级告警语义 / 措辞）；工单①②、P-ARB-1~5 维持挂起 |

---

## 1. 模块定位与边界

### 1.1 单一职责
物理模拟的**编排层**：Jolt 世界封装、ECS↔物理体同步、固定步进调度、查询 API（Raycast/Sweep/Overlap）、碰撞事件转译。Physics 是"Jolt 的代理与隔离墙"——Jolt 类型不出本模块（DEP-R06）。

### 1.2 明确不做什么（边界裁剪）
- 不做物理材质/接触摩擦与接触修正参数的高级调参面（透传配置结构，调参归游戏项目）；
- 不做碰撞网格构建缓存优化（读 Asset CPU 块构建 Jolt 网格，构建时机挂 P-ARB-1）；
- 不做车辆/软体/布料（Jolt 有能力但 v1 不暴露——需求出现走 ARB-D06 契约扩展）；
- 不做物理调试渲染（调试线框由 **Editor 层**承担——Editor 合法依赖 Physics+Renderer，消费 PhysicsStats 与只读查询态绘制；本模块仅保证只读状态可拉取，不调用 Renderer——banned_edges 硬约束）；
- 不做双精度世界（Jolt 单精度模式，与 Math M-ARB-1 一致）。

### 1.3 依赖上下（对照 DAG）
- **本模块依赖**：ECS、Asset、Core、Math（`Physics → [ECS, Asset, Core, Math]`）；
- **允许依赖本模块**：Editor、App；
- **禁止的跨模块调用**：Physics 调用 Renderer/RAHI/Scene/Editor/App（banned_edges）；`JPH::` 符号仅限 `src/physics/`（DEP-R06 [AUTO]）；步进回调内直接修改任意 ECS 状态禁止（THR-R07）。

---

## 2. 对外 API 契约

> 线程标注：世界管理与同步点操作 [Game]；查询 [Any]（只读）；步进内部 [Physics]；事件消费 [Game]。
> ABI 档位：组件 Payload/查询类型/事件结构 **v1-frozen**；配置结构字段 v1-evolving。

### 2.1 组件注册（v1-frozen；由本模块注册到 ECS）

```
type RigidBodyPayload {                     // POD，纯数据（ECS-R02）
  bodyType: BodyType{Static, Dynamic, Kinematic}
  motionQuality: Discrete | LinearCast
  mass: f32（Dynamic 时有效；0 = 由碰撞体体积推导）
  friction: f32; restitution: f32; gravityFactor: f32
  layer: u8（碰撞矩阵层）
}
type ColliderPayload {                      // 一个实体可挂多个（多 Collider 组件）
  shape: ShapeDesc                          // 值类型描述符（Box/Sphere/Capsule/Convex/Mesh+参数）
  offset: Vec3; scale: Vec3
}
fn RegisterPhysicsComponents() -> Result<void>   // [Game]（初始化期）；注册上述组件 + 序列化钩子
```

### 2.2 世界与生命周期（v1-frozen）

```
type PhysicsConfig {
  stepHz: u32 = 60                          // 固定步进（改动走仲裁 ARB-D09）
  maxSubSteps: u32 = 4                      // 帧率骤降的追赶上限
  numThreads: u32 = 2                       // Physics 线程内 Jolt 工作线程
  collisionMatrix: 层×层 bool 表            // v1-evolving
}
fn Init(PhysicsConfig) -> Result<void>      // [Game]
fn SyncBodies(CommandBufferDelta) -> void   // [Game]；同步点 S1 消费 ECS 结构变更命令
                                            //  （创建/销毁/组件增删 → Jolt 体对应操作）
fn Step(f64 frameDelta) -> void             // [Game] 调用入口；内部 [Physics] 线程固定步进循环；
                                            //  产出：写回命令 + 碰撞事件入 MPSC 队列（THR-R07）
fn Shutdown() -> void                       // [Game]；THR-R09 顺序
```

### 2.3 查询 API（v1-frozen；Result 化在本层完成——Math RayHit 上层归因，0x0007 段）

```
type RayHitInfo { Entity entity; Vec3 point; Vec3 normal; f32 t; u8 layer }
fn Raycast(Vec3 origin, Vec3 dir(unit), f32 maxDist, QueryFilter) -> Result<RayHitInfo>
   // [Any 只读]；无交 = Result{0x0007_0001 NoHit}；dir 非单位 = Result{InvalidParam}
   // 归因说明：遵循 Math §5 "上层归因"模式；本查询为物理域语义（不消费 Math.RayHit），
   // 归因自有 0x0007 段
fn SweepCast / OverlapSphere / OverlapBox -> Result<span<RayHitInfo>>   // [Any 只读]；结果
   // 结果缓冲策略（并发封闭性）：per-thread 缓冲——绑定调用方线程 FrameArena 分配
   // （[Any] 含 Worker 并行查询，模块内共享复用缓冲 = 数据竞争，禁止）；
   // span 生命周期 = 当帧（MEM-R02 当帧语义，帧尾失效）
type QueryFilter { includeLayers, excludeLayers: 位掩码; ignoreEntity: Entity? }
```

### 2.4 碰撞事件（v1-frozen）

```
type CollisionEvent { Entity a; Entity b; Vec3 contactPoint; Vec3 impulse; EventPhase{Begin,Stay,End} }
投递通道：[Physics] 步进线程 → MPSC 有界队列（容量 4096，THR-R03）→ [Game] 同步点 S1 消费
  → Publish 到 Core 事件总线（EventId 注册制）
满载策略（封闭分支，P1-4）：Stay 类事件可丢弃（droppedStayEvents 计数）；Stay 清空后仍满载
  → **当步事件产出冻结**（后续步进事件不入队，droppedAll 计数 + Error 级告警 + 面板红色
  ——诊断级告警，不经 Core Log(Fatal) 的 §5.3 崩溃报告路径；"诊断级 Fatal 日志但不进程终止"
  的语义澄清上提 Core 侧统一裁决，见总评审回写清单）——
  任意分支均有界且物理线程不阻塞；参数（容量/冻结阈值）并入 P-ARB-3
每帧 Publish 预算：≤1000 条/帧（对齐 Core §6 单帧告警阈值——超出部分仅
  计数不发布；Core 事件 Payload 本帧有效契约，禁止分帧发布规避）
订阅契约：玩法系统订阅 Core 总线事件（不直接访问物理队列）——单向解耦，DEP-R09
```

### 2.5 观测 — v1-evolving

```
type PhysicsStats { u32 bodyCount; u32 activeBodies; f64 lastStepMs;
                    u32 eventsPerFrame; u32 droppedStayEvents; u32 droppedAll }
fn QueryPhysicsStats() -> PhysicsStats      // [Any]；读侧快照语义：[Physics] 线程以原子/锁快照
                                            //  聚合发布（防 u32/f64 撕裂，THR-R03）
```

### 2.6 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| 组件 Payload 布局/查询类型/事件结构/Step 语义/固定步进契约 | **v1-frozen** |
| PhysicsConfig 字段、collisionMatrix、QueryPhysicsStats 字段 | v1-evolving |
| Jolt 同步实现、网格构建缓存、事件队列实现 | internal |

---

## 3. 数据模型

- **Jolt 体 ↔ Entity 映射**：双向哈希表（Entity→BodyID、BodyID→Entity），Owner=本模块主控线程 [Game]；BodyID 为 Jolt 内部类型不外泄；
- **写回命令**：步进产出 `{Entity, 新 position/rotation}` 命令缓冲（MPSC）——**仅覆盖平移/旋转，保留层级 scale（Scene TransformPayload 契约）**；消费点已随 ARB-D09 落定（2026-11-29）= 方案 A：S1 消费延迟一帧（ECS §4.2 口径）；同帧插值需求触发时再走 ARB-D06 修订；组件值更新合法（值语义，非结构变更）；
- **Game→Physics 输入命令队列**（P1-2）：有界 MPSC（容量 1024，满载时 [Game] 端 TryPush 失败返回错误——调用方感知，不静默丢弃；THR-R03 合规载体）；命令种类：`ApplyForce / ApplyImpulse / SetVelocity / SetKinematicTarget / SetBodyType`；消费时机 = 步进循环起点（[Physics] 线程）；
- **插值状态**：上一物理步的变换快照（供渲染插值对齐，04 §2.2；插值因子由 App/Renderer 侧使用）；
- **所有权**：Jolt 世界/体归本模块；碰撞网格描述的数据来源 = Asset PhysicsMesh CPU 块（访问合规性 = A-ARB-6 裁决：方案 A 时仅加载期同步点内临时访问）；
- **禁止持有**：`JPH::` 类型出模块边界（DEP-R06）；ECS 组件指针缓存跨同步点；查询结果 span 跨帧持有。

---

## 4. 关键流程时序

### 4.1 初始化

```
App（装配）→ Physics::Init(PhysicsConfig)
  ├─ 注册组件（RigidBody/Collider + serializer 钩子 → Scene 通用序列化）
  ├─ Jolt 世界创建（单精度、numThreads、collisionMatrix）
  ├─ Physics 线程启动（固定步进循环待命；Core ioThreadQuota 不涉及——自有专线程）
  └─ 返回 Result<void>；预算 <100ms
```

### 4.2 每帧（04 §2.3 物理链路落地）

```
[Game · S1] SyncBodies（消费上一帧结构变更：ECS 命令 → 体创建/销毁）→ 消费碰撞事件队列
  → Publish 事件（每帧 ≤1000 预算，O-2 统一）  → 应用上一帧物理写回命令（**对齐 ECS §4.2 口径：
  写回命令随上一帧累积在 S1 经 CommandBuffer 提交**；消费点归属已随 ARB-D09 落定（2026-11-29）= 方案 A）→ RunSystems(PrePhysics)（玩法输入经 §3 输入命令队列投递步进线程）
[Game 调用 Step(delta)] → [Physics 线程] 固定 h=1/60 步进（追赶 ≤maxSubSteps，超限时间缩放）
  → 产出写回命令 + 事件（MPSC）
等待点：Step 调用不阻塞（异步步进）；M2 简化实现允许同步步进（P-ARB-2，M5 前裁决）——
  同步模式等待上界 = maxSubSteps × 单步预算（有界，THR-R08 合规显式成立）
```

### 4.3 体同步细节

```
Entity 创建 + RigidBody 组件 → [S1] SyncBodies → 读 ColliderPayload + PhysicsMesh 引用
  → Jolt 体构建（Mesh 形状首次构建较慢：缓存于形状缓存表，Tag=Physics）。
  【A-ARB-6 分支语义】运行期（非加载期）创建 Mesh 体依赖 PhysicsMesh CPU 块保留——
  A-ARB-6 方案 A（上传后即释）下运行期 Mesh 体构建系统性不可行 → 该分支强制要求
  加载期预建（预建清单由组件声明）或 Failed；A-ARB-6 方案 B（常驻豁免）下可运行期构建。
  运行期 Mesh 体构建语义并入 P-ARB-1（工单③）。
Entity 销毁 → [S1] 体销毁（立即；本帧事件中该实体事件被过滤）
```

### 4.4 关停（THR-R09 物理段）

```
停产帧 → Physics 线程停止步进信号 → join（有界 2s，超时 Fatal 日志）
→ 排空事件队列（未消费事件 Warn 计数）→ Jolt 世界销毁 → 组件注册表保留（进程级）
```

---

## 5. 异常与失败路径

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Jolt 初始化失败（内存/线程） | Result InternalFatal → App 决策（建议：物理禁用降级模式） | 降级模式 = 全部查询返回 NoHit、无步进——游戏逻辑仍可跑（脚空场景） |
| 碰撞网格数据缺失（Asset Failed/未保留） | 体构建失败 → 该体跳过 + Warn 计数；组件保留（数据在） | 触发 Asset 重载后下一同步点重建；连续失败 → 面板红色 |
| 非法 Payload（负质量/零尺寸 Shape/NaN） | 体构建拒绝 + Result InvalidParam + DEBUG 告警 | 该实体无物理体（渲染正常）；不崩溃 |
| 事件队列满载 | 丢弃 Stay 类事件 + droppedStayEvents 计数；Begin/End 永不丢弃 | 玩法语义保真（接触开始/结束必达） |
| 步进超时追赶失败（帧率 <15fps） | 时间缩放（慢动作）+ 告警 | 不堆积子步（防死亡螺旋，maxSubSteps 封顶） |
| Physics 线程硬崩溃（SIGSEGV 等） | 遵循 Core §5.2 崩溃隔离契约：信号处理器 → 崩溃报告 → std::abort（**进程终止，不承诺进程内隔离**——方案②子进程模型若需要，走工单②仲裁，本文档不预设） | — |
| Jolt 内部断言/可恢复错误 | **错误路径隔离**（P0-2 方案①）：Jolt 自定义 AssertFailedFcn 回调在触达 Core Verify/abort **之前**拦截 → 记日志 → 转降级模式；本模块物理线程可失败路径不使用 Core Verify；Jolt API 层错误转 Result 路径 | 降级模式 = 无步进 + 查询 NoHit，游戏逻辑存活 |

---

## 6. 性能预算与约束

| 项 | 预算 | 依据 |
|---|---|---|
| 单步耗时 | <4ms @1000 动态体（桌面基准，Jolt 多线程） | M5 验收 |
| 同步点 S1 物理段 | <0.5ms @1000 体（写回命令 + 事件消费） | PERF-R02 Game 线程份额 |
| Raycast | O(候选数)（Jolt broadphase）<5µs 常见 | — |
| 体创建 | O(形状复杂度)；Mesh 形状首次 <5ms（缓存后 <50µs） | P-ARB-1 |
| Physics 线程常驻 | ≤32MB（Jolt 世界+形状缓存） | Tag=Physics |
| 事件吞吐 | 每帧 ≤4096（有界队列容量） | THR-R03 |

**热点函数**：写回命令生成、体↔Entity 映射查找（O(1)）、查询 broadphase。**性能风险点**：① 大量 MeshCollider 的形状构建风暴（关卡加载时——形状缓存 + 加载期错峰）；② 事件风暴（堆叠接触帧——Stay 丢弃策略已定）；③ 写回命令与渲染插值的两帧偏差（文档化，玩家可感知需游戏侧平滑）。

**压测验收**（M5）：1000 动态刚体 60Hz 步进物理线程 <4ms；物理写回→同步点→插值时序测试通过（THR-R07/ECS-R04 验证）；`JPH::` 符号扫描零泄漏；Raycast 精度 golden 对账（vs Jolt 直接调用）。

---

## 7. 序列化/持久化规则

- 组件序列化：RigidBodyPayload/ColliderPayload 经 serializer 钩子由 Scene 统一处理，**寄存于 Scene 0x0003 schema**（非 Physics 自有 schemaId）；Payload 字段只增不改位宽（frozen 布局）；
- **不持久化物理运行时状态**（体速度/接触点——模拟从组件 Payload 重建，Play 快照语义一致，05 §3.2）；
- collisionMatrix 属配置不属持久化格式（项目配置文件，非 schema 范畴）；
- Jolt 内部缓存（形状构建结果）为进程内缓存，无持久化承诺。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 同步 | 体创建/销毁与 ECS 结构变更对齐；组件增删迁移（BodyType 切换）；悬垂实体过滤 |
| 步进 | 固定 60Hz 追赶/封顶/时间缩放；maxSubSteps 死亡螺旋防护；确定性（同输入同结果——Jolt 确定性模式验证） |
| 查询 | Raycast golden 对账；InvalidParam（非单位向量）；QueryFilter 层位掩码；span 当帧失效 |
| 事件 | Begin/End 必达；Stay 满载丢弃计数；事件队列关停排空；Publish 次序稳定 |
| Payload | 非法值拒绝矩阵（负质量/零尺寸/NaN）；layer 越界 |
| 失败 | MeshCollider 数据缺失重载重建；Physics 线程崩溃注入 → 降级模式；Jolt 断言注入 |
| 性能 | §6 压测项进回归基准 |
| 合规 | `JPH::` 符号扫描（DEP-R06）；步进回调内 ECS 直接写入扫描（THR-R07）；公共头 Jolt include 零命中 |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| P-ARB-1 | Jolt MeshCollider 形状构建时机（加载期急建 vs 后台 Job 惰建）与缓存上限；**含运行期 Mesh 体构建语义（guardian 工单③，随 A-ARB-6 裁决一并落定）** | A-ARB-6 联动 | 关卡加载尖峰 vs 首次接触卡顿 |
| P-ARB-2 | Step 同步 vs 异步步进（M2 简化同步实现 → M5 前裁决异步） | 04 §2.2 | 异步收益=物理与 Game 帧重叠；代价=写回延迟一帧；同步模式等待上界已显式（§4.2） |
| P-ARB-3 | 碰撞事件满载策略参数（队列容量 4096 / Stay 丢弃 / 冻结阈值，guardian P1-4 封闭分支已并入） | THR-R03 | 满载场景的语义取舍 |
| P-ARB-4 | Jolt 高级特性暴露路线（车辆/软体/角色控制器） | 07 T5 | 需求驱动，逐项走契约扩展 |
| P-ARB-5 | 物理插值归属（Renderer 提取期插值 = 当前 vs Physics 侧输出双态） | 新增 | 与 RD-ARB-6 提取归属仲裁联动；依赖工单①写回消费点落定 |
| 工单① | **ARB-D09 范围扩展**（guardian R1）：物理写回命令消费同步点——方案 A=对齐 ECS §4.2（S1 消费，延迟一帧，零契约改动）vs 方案 B=PostPhysics 后 S2 前应用（同帧插值，需修订 ECS §4.2+04 §2.3）；影响 Physics/ECS/Renderer/Scene | guardian R1 / ARB-D09 | ✅ **已决议（2026-11-29，随 ARB-D09 批量裁定）= 方案 A**（S1 消费延迟一帧）；方案 B 留档，同帧插值需求触发时走 ARB-D06 |
| 工单② | Physics 线程进程级崩溃隔离（条件触发）：仅当坚持"硬崩溃不级联"时启动——需修订 Core §5.2（子进程/看门狗模型），牵动 ARB-D05/07 D6 | guardian R1 / Core §5.2 | 默认裁决建议：不启动，按 P0-2 方案①（错误路径隔离）执行，已落实 |
