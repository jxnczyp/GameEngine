# contracts 叶子详细设计（Physics L1-1：契约与类型）

> 文档版本：v1（2026-11-28）　评审状态：**待 guardian 评审**
> 父详设：`docs/physics_module_detailed_design.md` v1.2 ——章节映射 §2.1、§2.2（类型部分）、§2.3（类型部分）、§2.4（类型部分）、§2.5（类型部分）、§2.6、§3（命令结构）、§7（Payload 布局 frozen 约定）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：`docs/physics/split_L1.md` ——L1-1（§2 L1-1 行）、§4 拓扑（DAG 最底层）、§5 统一/contracts 特化禁令、§7 冻结面提示第 3 条
> 上位引用：03 宪法（DEP-R06 加严 / DEP-R03 / ECS-R02 / MEM-R01）· 01 模块DAG（Physics 边集）· 04 运行时模型 §2.1/§2.3
> 公共类型引用：Core（Result/错误码段制）、ECS（Entity 值类型）、Math（Vec3/Quat）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 首版 | — | 未评审；拆分闸门已通过（split_L1 §7），本叶进入精细设计阶段，提交 guardian 校验 |

## 1. 模块定位与边界

### 1.1 单一职责
Physics 模块对外 ABI 的**唯一定义点**：全部值类型（组件 Payload / 查询类型 / 事件结构 / 统计结构 / 命令结构 / 配置结构）与 ABI 档位总表（父详设 §2.6）的落点。纯类型、纯数据，零行为逻辑。

### 1.2 明确不做什么（边界裁剪）
- 不含任何行为逻辑、运行时校验、全局可变状态（非法 Payload 校验归 body_sync，满载策略归 events）；
- 不做 serializer 实现（钩子注册归 facade，序列化执行归 Scene）；
- 不定义任何 Jolt 相关映射或转换描述（ShapeDesc 是引擎自有值描述符，与 Jolt 形状类型的对应关系归 shape_build）;
- 不做通道实现（三条 MPSC 队列实现归各自所有叶：writeback / events；本叶仅定义随通道传递的命令值类型）；
- 不新增父详设之外的字段（冻结面禁止跨叶复述或改写冻结语义——split §7 第 3 条）。

### 1.3 依赖上下（对照拆分子图）
- **外部依赖**：Core（Result/错误码段制）、ECS（仅 Entity 值类型，禁实现头）、Math（Vec3/Quat 值类型）；
- **模块内依赖**：**零依赖（模块 DAG 最底层）**——所有叶子消费本叶，本叶不消费任何叶子；
- **显式禁令（DEP-R06 模块内加严）**：本叶**对 Jolt 零感知**——禁止 include 任何 Jolt 头、禁止出现任何 `JPH::` 符号（叶级白名单仅 world/shape_build/body_registry/body_sync/stepper/query 六叶）；
- 其余禁令：禁 Asset 头、禁 ECS 实现头、禁平台 OS 条件编译宏（DEP-R03）、禁 `malloc/new` 直呼。

## 2. 对外 API 契约

> 线程标注（THR-R01）：类型本身为纯值，**无线程约束**——跨线程传递一律经值拷贝（三条 MPSC 通道 / 组件存储 / 快照），引用/指针不出本叶。
> ABI 档位：见 §2.6 总表落点（逐类型标注）。

### 2.1 组件 Payload（v1-frozen，布局见父详设 §2.1）

```
type RigidBodyPayload { bodyType; motionQuality; mass; friction; restitution; gravityFactor; layer }   // POD
type ColliderPayload { shape: ShapeDesc; offset: Vec3; scale: Vec3 }                                    // 一实体可多挂
enum BodyType { Static, Dynamic, Kinematic }
enum MotionQuality { Discrete, LinearCast }
```

### 2.2 形状描述符与配置（ShapeDesc v1-frozen；PhysicsConfig 字段 v1-evolving）

```
type ShapeDesc {                    // 值类型描述符，kind 标记 + 参数（Box/Sphere/Capsule/Convex/Mesh）
  kind: ShapeKind
  params: 按 kind 的参数载荷（frozen 位宽）
  meshRef: MeshRef（kind=Mesh 时有效；Asset 侧引用值类型，不含 Asset 句柄实现）
}
type PhysicsConfig { stepHz=60; maxSubSteps=4; numThreads=2; collisionMatrix }   // v1-evolving
```

### 2.3 查询类型（v1-frozen）

```
type RayHitInfo { entity: Entity; point: Vec3; normal: Vec3; t: f32; layer: u8 }
type QueryFilter { includeLayers; excludeLayers: 位掩码; ignoreEntity: Entity? }
```

### 2.4 事件类型（v1-frozen；结构归本叶，策略归 events 叶——冻结语义不得跨叶复述）

```
type CollisionEvent { a: Entity; b: Entity; contactPoint: Vec3; impulse: Vec3; phase: EventPhase }
enum EventPhase { Begin, Stay, End }
```

### 2.5 统计与命令结构（PhysicsStats 字段 v1-evolving；命令结构 v1-frozen）

```
type PhysicsStats { bodyCount; activeBodies; lastStepMs; eventsPerFrame; droppedStayEvents; droppedAll }
type WritebackCommand { entity: Entity; position: Vec3; rotation: Quat }        // 仅平移/旋转，无 scale 字段
type InputCommand {                                                             // tagged 值类型
  kind: { ApplyForce | ApplyImpulse | SetVelocity | SetKinematicTarget | SetBodyType }
  entity: Entity; payload: 按 kind 的参数载荷
}
```

### 2.6 错误码段（模块 0x0007 段，本叶为唯一定义点）

| 错误码 | 语义 | 归属叶 |
|---|---|---|
| 0x0007_0001 | NoHit（查询无交/降级模式） | query（Result 化在 query 层完成） |
| 0x0007_0002 | InvalidParam（非法 Payload/形状/查询参数） | body_sync / shape_build / query |
| 0x0007_0003 | MeshDataMissing（PhysicsMesh CPU 块缺失/未保留） | shape_build |
| 0x0007_0004 | ChannelFull（输入命令队列满载，TryPush 失败上浮） | writeback |
| 0x0007_00FF | InternalFatal（世界初始化失败等，转 App 决策） | world |

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：无——全部为 POD/值类型，无堆资源、无句柄；拷贝/按值传递语义；
- **生命周期**：Payload 随 ECS 组件存续；命令值随通道消息存续（消费即失效）；RayHitInfo/QueryFilter 当帧值（结果 span 当帧语义 MEM-R02 由 query 叶执行）；
- **指针/引用约束**：不出引用/指针/句柄（MeshRef 为值引用描述，禁止缓存 Asset 句柄实现——A-ARB-6 访问合规性由 shape_build 执行）；字段只增不改位宽（frozen 布局，§7）。

## 4. 关键时序流程

- **初始化**：不适用（编译期类型定义，无运行时初始化）；
- **更新**：不适用；类型实例随调用点生命周期（组件读写 / 通道 push-drain / 当帧查询）；
- **异步**：值类型经三条 THR-R03 MPSC 通道跨 [Physics]↔[Game] 边界拷贝——跨线程传递仅经拷贝是本叶的类型级承诺（引用不可跨线程）；
- **销毁**：不适用。

## 5. 异常失败路径、降级策略

- 本叶无运行时失败路径（无行为逻辑）；错误码常量为编译期定义；
- 类型级防御：非法值（负质量/零尺寸/NaN/layer 越界）**由消费叶校验**（body_sync/shape_build/query），本叶不在类型内自校验——候选权衡见 §9。

## 6. 性能预算、复杂度、热点、压测指标

- 全类型 POD、平凡可拷贝（可 memcpy 语义）、无堆分配；单类型大小预算：CollisionEvent/WritebackCommand ≤64B（Cache 友好，通道热点载体）；ShapeDesc ≤128B；
- 热点：WritebackCommand（每步 × 活动体）、CollisionEvent（接触风暴）——字段布局需对齐无 padding 浪费（静态断言验证）；
- 压测关联：随 stepper/events/writeback 各叶压测口径间接验收，本叶无独立压测项。

## 7. 序列化/持久化规则

- Payload 布局 frozen 约定落点：RigidBodyPayload/ColliderPayload 寄存 **Scene 0x0003 schema**（非 Physics 自有 schemaId），serializer 钩子由 facade 注册、Scene 统一执行；字段只增不改位宽；
- PhysicsStats/命令结构/查询类型**不持久化**（运行时值）；
- collisionMatrix 属项目配置文件，非 schema 范畴（父详设 §7 口径）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 各类型构造/拷贝/按值传递往返；错误码常量与段制唯一性 |
| 边界 | 类型大小/对齐静态断言（≤预算、无意外 padding）；ShapeDesc 各 kind 参数载荷完备 |
| 异常 | 无运行时异常路径（编译期布局断言即本叶异常防线）；Mesh kind 未填 meshRef 的默认值语义 |
| 并发 | 值类型跨线程拷贝语义验证（无引用逃逸的静态/编译期检查辅助） |
| 合规 | `JPH::` 符号扫描零命中（DEP-R06 加严，本叶为最高敏感叶） |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **放行标注（批次 2 叶子评审 · LEAF-BATCH2-RELEASE，2026-11-28，对标放行·推荐结论留档可人工改判）**：C-1~C-5 已放行——倾向=现状口径（C-1 倾向①tagged struct、C-2 倾向①tagged union、C-3 倾向①消费叶校验、C-4 倾向维持 §2.6 现分配、C-5 倾向文档口径版本标注）。

| # | 决策点 | 候选方案 | 联动标注 |
|---|---|---|---|
| C-1 | ShapeDesc 变体表示 | ①tagged struct（kind+定长 union 载荷）②序列化变体（variant 实现）③按 kind 拆多类型+外层包装 | 影响本叶布局 frozen 承诺与 shape_build 归一化 key（**跨叶联动**） |
| C-2 | InputCommand 表示 | ①tagged union 值类型（当前口径）②每命令独立类型+通道多队列 | 影响 writeback 通道 API 与 stepper 消费面（**跨叶联动**） |
| C-3 | 类型内自校验 vs 消费叶校验 | ①消费叶校验（当前口径，保持零逻辑）②本叶提供静态校验函数（纯函数，不算行为逻辑？需 guardian 定界） | 联动 body_sync/shape_build（**跨叶联动**） |
| C-4 | 错误码段 0x0007 细分确认 | 当前 §2.6 分配是否覆盖未来扩展（P-ARB-4 高级特性路线） | 模块级错误码段与 Core 错误码登记（**模块外联动**） |
| C-5 | PhysicsStats 字段演进纪律 | v1-evolving 字段增删的版本标注方式（无 schema，仅文档口径） | 联动 stats 叶消费面（**跨叶联动**） |
