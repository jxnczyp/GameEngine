# ECS-1 World 门面与模块生命周期（world_facade）详细设计

> 文档版本：v1.2（2026-11-29 架构收口修订批：系统执行上下文受限 WorldView 口径登记（宪法 ECS-R05 v1.6 / ECS-8 §2.6 联动——World 门面对系统回调暴露受限 WorldView（结构命令缓冲 + 只读查询），组件值写 API 对系统上下文不可达；经全局 World& 直调写 API = 违规访问，DEBUG 断言拦截）；**用户直接授权修订批，待 guardian 事后复核**；v1.1 = 2026-11-28 违规修正回填）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：docs/ecs_module_detailed_design.md v1.1（映射小节：§1 定位、§2.1/§2.2/§2.3/§2.5 类型定义行、§3.1 所有权行、§4.1 初始化、§4.4 销毁、§8 测试点）
> 拆分文档：docs/ecs/split_L1.md（拆分闸门已通过）——对应 §3 ECS-1、§4 拓扑顶层、§5 统一禁令
> 行数预算：业务 C++ **≤500**（拆分预估 ~220：契约头 ~60 + Init/Shutdown 编排 ~100 + 门面委派 ~60）
> 拓扑位置：{ECS-2,3,4} → ECS-5 → ECS-6 → {ECS-7,8} → ECS-9 → ECS-10 → **ECS-1**（顶层门面，依赖 ECS-2~10 全部，单向无环）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| D1 | 首次产出 | 待 guardian 评审 |
| 修正 | 违规修正（guardian 违规 4，落点在 ECS-3 文件） | 批次 2 叶子评审（2026-11-28）：`WorldSingletonId` 在 ECS-3 component_registry §2.5 的重复类型定义表述统一为"契约头物理落点 + 本叶语义归属"口径（ECS-3 文件已修正）；本叶 §1.2 权威归属表同步补行——物理落点 = 契约头（ECS-1 维护）、语义唯一归属 = ECS-3（单例组件注册制口径） |

---

## 1. 模块定位与边界

### 1.1 单一职责
三件事，且仅三件事：
1. **契约头唯一定义点**：`ecs_public_types.h` 的文件级唯一维护责任（见 1.2 口径）；
2. **模块生命周期编排**：ECS::Init(EcsConfig) / ECS::Shutdown()（父详设 §4.1/§4.4）；
3. **World 门面委派**：对外 API 的纯转发（Create/Destroy/Add/Remove/Get/GetMutable/Has/GetSingleton/GetSingletonRead 直通各下游叶），本叶不做任何存储/迁移/校验逻辑。

### 1.2 契约头定义点唯一口径（guardian 意见 1）
- **物理位置**：`src/ecs/ecs_public_types.h`（模块根目录）——**不是 ECS-1 私有头**（防 ECS-6/7/9 → ECS-1 视觉环：其余叶对该文件是"消费契约头"而非"依赖 ECS-1 叶"）；
- **维护责任**：归 ECS-1（唯一可修改方），其余叶只消费、不修改；
- **冻结面语义归属不随物理位置漂移**（split §1.4 表复述，禁止跨叶复述或改写冻结语义）：

| 类型/契约 | 物理落点 | 语义唯一归属 |
|---|---|---|
| Entity 布局/代际语义、Entity::Null、SystemStage、StructureEpoch 类型 | 契约头 | **ECS-1** |
| ComponentId 类型行（注册制/哈希分配/碰撞=启动失败） | 契约头类型行 | **ECS-3**（变更须经 ECS-3 评审） |
| WorldSingletonId 类型行（单例组件注册制口径） | 契约头类型行 | **ECS-3**（变更须经 ECS-3 评审；违规 4 修正补行，2026-11-28——ECS-3 叶内不复述定义） |
| chunk=16KB + SOA-in-chunk（ECS-R01） | ECS-4 struct_assert | **ECS-4** |
| Query/ChunkView 语义 | 契约头标注 | **ECS-6** |
| 同步点契约 S1/S2（ECS-R04） | 契约头线程标注 | **ECS-7** |
| ComponentSerializerHooks 类型 | 契约头 | **ECS-3**（ECS 公共头禁 include Scene，P1-1/DEP-R02） |
| EcsStats 字段表（v1-evolving） | 契约头 | **ECS-10** |

契约头类型清单（v1）：Entity + Entity::Null、ComponentId、QueryId、SystemId、WorldSingletonId、StructureEpoch、SystemStage、ComponentSerializerHooks（含 FieldAccessor）、EcsStats 字段表、线程标注注释口径（THR-R02 v2）。

### 1.3 明确不做什么
- 不做存储/迁移/校验/调度/统计的任何实现（全部在下游叶，本叶仅委派）；
- 不做每帧驱动（RunSystems 调用节拍由 App 决定，本叶只暴露入口）；
- 不解释 EcsConfig 之外的语义；不做组件注册调用点（各领域模块在其 Init 内调用注册入口，本叶只透传）；
- 不做序列化（钩子类型仅定义于契约头，执行归 Scene 按钩子遍历，§7）。

### 1.4 依赖与禁令
- **依赖**：ECS-2~ECS-10 全部（门面/装配，单向向下）；模块级 Core（分配器/Result/日志）；
- **统一禁止清单（全叶，split §5）**：banned_edges 七模块（RAHI/Asset/Renderer/Scene/Physics/Editor/App，X02）；越层概念（关卡/Level/贴图/刚体/渲染管线，02 §1.4）；std::thread/裸线程（THR-R06）；直接 malloc/free/new/delete（MEM-R01，一律 Core 分配器 + Tag=ECS）；公共头 Pimpl/内部裸指针泄漏（API-R01/R02）；公共头出现渲染/资源/Scene 符号；
- **本叶特化**：禁止在门面层缓存下游叶内部指针；禁止把 RunSystems 节拍决策收进本叶。

---

## 2. 对外公开 API 契约

> 线程标注遵循 THR-R02 v2（E-ARB-5 决议 2026-11-28）：结构变更仅 [Game]；组件值按 System 声明读写集可并行写；只读查询 [Any]。ABI 档位见 §2.3 总表。

### 2.1 生命周期
```
type EcsConfig { expectedEntities: u32; componentCapacity: u16 }    // v1-evolving（§9-1）
fn Init(EcsConfig) -> Result<void>       // [Game]；同步，无等待点，预算 <10ms（父 §4.1）
fn Shutdown() -> void                    // [Game]；详 §4.4 流程
```

### 2.2 World 门面委派（签名与父详设 §2.1/§2.3 逐字一致，实现直通下游叶）
```
fn Create() -> Entity                        // → ECS-2
fn Destroy(Entity) -> ErrorCode              // → ECS-2
fn IsAlive(Entity) -> bool                   // → ECS-2，[Any]
fn Add<T>(Entity, T value) -> ErrorCode      // → ECS-7 守卫入口（[Game]）
fn Remove<T>(Entity) -> ErrorCode            // → ECS-7 守卫入口（[Game]）
fn Get<T>(Entity) -> const T*                // → ECS-5/ECS-4 只读路径，[Any]
fn GetMutable<T>(Entity) -> T*               // → [Game]；M8 后语义=仅系统执行上下文、按已声明读写集授权（E-ARB-5 方案 A）
fn Has<T>(Entity) -> bool                    // [Any]
fn GetSingleton<T>() -> T*                   // [Game]（E-ARB-4 已决议）
fn GetSingletonRead<T>() -> const T*         // [Any] 只读（E-ARB-5⊃E-ARB-4，只读语义保留）
```

### 2.3 ABI 稳定标记（继承父详设 §2.7）
| 接口组 | 档位 |
|---|---|
| Init/Shutdown 签名、World 门面方法集、Entity/SystemStage/StructureEpoch 契约头类型 | v1-frozen |
| EcsConfig 字段、EcsStats 字段（契约头内，语义归 ECS-10） | v1-evolving |
| 下游叶 internal 布局（目录页表/chunk/Archetype/稀疏集） | internal（本叶零暴露） |

---

## 3. 数据模型与所有权
- World 聚合下游叶实例：目录（ECS-2）、组件注册表（ECS-3）、chunk 池（ECS-4）、archetype 表（ECS-5）、查询表（ECS-6）、命令缓冲（ECS-7）、校验报告（ECS-8）、调度器（ECS-9）、统计（ECS-10）；
- **所有权**：chunk/目录页/命令缓冲/undo 日志内存归 World，Tag=ECS，PoolAllocator 分配（父 §3.1）；组件值随 chunk 生命周期；门面不持有任何下游内部对象裸指针（聚合经 internal 接口，API-R01）；
- **生命周期**：Init 预分配 → 运行期稳态零堆分配（MEM-R05）→ Shutdown 释放后组件注册表保留至进程退出（父 §4.4）。

## 4. 关键时序流程

### 4.1 初始化
```
App 装配层 → ECS::Init(EcsConfig)
  ├─ ECS-2 目录页预分配 + ECS-4 chunk 池预分配（Tag=ECS）
  ├─ 各模块 Init 内注册组件（ECS-3）→ 冲突 = 启动失败 Result（0001/0002/0004）
  ├─ 各模块注册系统（ECS-9）→ ECS-8 拓扑/读写集校验（0003 失败 = 启动失败）
  ├─ ECS-7 注入 undo 记录回调入口至 ECS-5（单向接口装配）
  └─ 返回 Result<void>；预算 <10ms
```

### 4.2 每帧更新
本叶零参与（直通转发）；S1/S2 flush 与 RunSystems 节拍由 App 驱动，语义归 ECS-7/ECS-9。

### 4.3 关卡切换事务
本叶不感知事务语义（Scene 驱动）；仅保证 CommandBuffer 批量入队 + 单次 Execute 原子切换能力经门面可达。

### 4.4 销毁
```
ECS::Shutdown()：拒绝新系统执行 → 清空命令缓冲（未执行结构变更记 Warn）→ 逐 archetype 释放
chunk（Tag=ECS 统计归零校验）→ 组件注册表保留（进程级）
```

## 5. 异常与失败路径
| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Init 中组件注册冲突/校验失败 | Result 0x0004_0001/0002/0003/0004，启动失败 = App 终止（父 §5，工程错误不降级） | — |
| Shutdown 时残留未 flush 命令 | 清空 + Warn 日志（父 §4.4） | — |
| 门面转发参数非法（Null Entity 等） | 原样透传下游叶错误路径，本叶不加二次校验（避免双口径） | — |

## 6. 性能预算
| 项 | 预算 | 说明 |
|---|---|---|
| Init | <10ms（父 §4.1） | 同步装配 |
| 门面委派 | O(1) 直通，零额外间接层预算 | Get 热点 <50ns 预算由 ECS-2/ECS-5 承担，本叶转发不得引入 >5ns 级额外开销（§9-2 联动） |
| Shutdown | 不在帧预算内 | 低频 |

行数预算标注：**≤500**（预估 ~220，最大子块为 Init/Shutdown 编排）。

## 7. 序列化/持久化规则
本叶不落盘。契约头中 EcsStats 字段表供性能面板（父 §2.6）；序列化钩子类型仅定义（语义归 ECS-3），执行归 Scene——本叶不理解字段语义。

## 8. 单元测试清单
| 类别 | 用例 |
|---|---|
| 生命周期 | Init/Shutdown 全链装配成功路径；Init 失败四错误码逐一注入；Shutdown 后注册表仍可查询（Describe） |
| 门面 | Null 实体全 API 安全（父 §8 行）；门面转发与下游叶直接调用结果一致性（等价性测试） |
| 契约头 | 类型清单完整性扫描（X02：无 RAHI/Asset/Renderer/Scene 符号；无 Profiler 符号）；P1-1 include 扫描 |
| 异常 | 双 Init 拒绝；Shutdown 后调用 World API 的安全拒绝路径 |
| 合规 | 契约头类型归属表完备性（§1.2 表含 WorldSingletonId 行，与 ECS-3 叶消费口径一致——违规 4 修正验证用例，2026-11-28） |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

| # | 决策点 | 候选 | 跨叶联动 |
|---|---|---|---|
| F1-1 | EcsConfig 字段演进边界 | 仅现两字段冻结 vs 预留池化参数扩展位 | **跨叶**：ECS-2 目录页数 / ECS-4 池预分配口径；**未落定，维持待权衡** |
| F1-2 | 门面委派形态 | 直通转发函数 vs 编译期内联包装 | **跨叶**：ECS-2/ECS-5 Get 热点 <50ns 预算分摊；**未落定，维持待权衡** |
| F1-3 | 组件注册表进程级保留的归属 | 模块级 static vs World 聚合持有、Shutdown 后冻结只读 | **跨叶**：ECS-3 生命周期、测试隔离；**未落定，维持待权衡** |
| F1-4 | StructureEpoch 位宽 | u32（回绕处理）vs u64（无回绕） | **跨叶**：ECS-6 读侧比对 / ECS-7 写侧递增（强联动，建议合并单工单）；**未落定，维持待权衡** |
| F1-5 | EcsStats 字段演进的审批路径 | ECS-1 维护 + ECS-10 语义双签 vs ECS-10 主导 | **跨叶**：ECS-10；**未落定，维持待权衡** |
