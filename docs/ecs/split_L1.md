# ECS 模块拆分文档（split_L1）

> 文档版本：v1.1（2026-11-28，module-splitter 首次产出；同日叶子评审缺边补登回填）
> 冻结落卷（2026-11-29）：本层拆分契约冻结，叶子详设为权威生效版本
> 输入：`docs/ecs_module_detailed_design.md` v1.1（评审 R3 **通过**；对标闸门已关闭：E-ARB-1~5 全部关闭，E-ARB-5 已决议 THR-R02 v2——结构变更仅主线程可变、组件值按声明读写集可并行写；实施期义务已登记详设 §4.2：M8 调度器校验器升级 + System 读写集审计）
> 基准：`docs/ARCHITECTURE.md`（规约 4：叶子 ≤500 行）、`docs/01_modules_dag.md` v1.3（`ECS → [Core, Math, Profiler]` + 业务→Profiler 显式边；banned_edges：`ECS → [RAHI, Renderer, Asset, Scene, Physics, Editor, App]`）、`docs/02_layers_contracts.md` §1.4（ECS 不知道"贴图"和"关卡"，越层概念泄漏禁令）、`docs/03_constitution.md` v1.3（ECS-R01~R06、THR-R02 v2、THR-R06、MEM-R01/R05/R08、API-R01/R02）、`rules/engine_rules.yaml`、`docs/global_deps.md` v1.3
> 输出目录：`docs/ecs/`（本文档为该模块拆分根文档）
> 拆分者：module-splitter　状态：**待 engine-architecture-guardian 校验**
> 记法统一：全文依赖箭头 **A→B = A 依赖 B**（箭头指向被依赖方）

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1 —— ECS = 实体数据的**存储与查询**：Archetype 存储、实体生命周期、查询、结构变更命令、系统调度与读写集校验；是全引擎公共数据交换所（API-R05 通道①载体）。详设 §2 七个契约分组天然对应高内聚职责，按**数据/职责**轴拆分（而非按文件位置随意切分）。
2. **天然断层（四条低耦合轴线）**：
   - **实体身份数据轴**（§2.1/§3.2）：Entity 代际句柄 + 分页目录 + 稀疏集索引，O(1) 查找底座，与存储布局无关；
   - **存储布局轴**（§2.3/§3.1）：chunk 16KB（ECS-R01 v1-frozen）、SOA-in-chunk 列布局、Archetype typeMask 与跨 archetype 迁移；
   - **变更事务轴**（§2.3 CommandBuffer/§4.2/§5）：命令缓冲、同步点 S1/S2 flush、undo 日志回滚（E-ARB-2 默认表述）——结构变更的唯一合法通道（ECS-R04）；
   - **调度验证轴**（§2.5/§2.6）：系统注册与执行（调度器）与读写集校验（校验器）**分为两个叶子**——这是本次拆分的重点面（M8 并行写授权后校验器是升级热点，见下第 4 条），边界必须在此层就切开。
3. **仲裁决议对拆分的影响**：
   - E-ARB-5（方案 A，2026-11-28）：并行写正式授权 → **校验器独立成叶（ECS-8）**，M8 升级（并行写冲突校验）落点单 leaf 化，升级不触碰调度执行路径（ECS-9）；
   - E-ARB-2（未决，undo 日志为当前默认表述）：undo 日志机制按"默认方案"划入命令缓冲叶（ECS-7），选型变更不改变叶子边界（回滚编排归 ECS-7、迁移执行归 ECS-5 的单向接口不变）；
   - E-ARB-1/E-ARB-3（未决，触发条件均为实测后立项）：滞留缓冲（E-ARB-1）预留为 ECS-5 内部可选块、DEBUG 随机顺序（E-ARB-3）预留为 ECS-9 内部可选块，均**不设独立叶子**，避免为未决方案预支结构。
4. **冻结面集中原则**：详设 §2.7 ABI 总表的 v1-frozen 项在拆分后各自归属唯一叶子，避免冻结语义跨叶子漂移：

| v1-frozen 项 | 唯一归属叶子 |
|---|---|
| Entity 布局/语义（§2.1） | ECS-1（模块级契约头 `ecs_public_types.h` 唯一定义点，其余叶只消费） |
| ComponentId 注册制（§2.2，哈希分配/碰撞=启动失败） | ECS-3 |
| Query/ChunkView 语义（§2.4） | ECS-6 |
| SystemStage（§2.5） | ECS-1（契约头唯一定义点） |
| 同步点契约（§2.3，ECS-R04） | ECS-7（执行点/守卫断言）+ 契约头线程标注 |
| chunk=16KB + SOA-in-chunk（ECS-R01） | ECS-4 |
| internal 档（Archetype/Chunk 布局、目录页表、稀疏集，§2.7） | ECS-4/ECS-5/ECS-2 各自私有 |

5. **越层禁令落实**（02 §1.4 + 详设 §1.2/§1.3）：全部叶子禁止出现"关卡/Level"与贴图/刚体/渲染管线概念；组件类型与序列化钩子由领域模块注册（钩子类型 `ComponentSerializerHooks` 定义在 ECS 公共头，ECS-3 落点，**ECS 公共头禁止 include Scene**，P1-1/DEP-R02）。
6. **行数收敛**：全模块预估业务 C++ ≈2490 行，第一层按上述轴线聚合后 10 个子块全部 ≤500 行（最大 ECS-5 ≈380），**无需第二层拆分**，满足停止条件。

---

## 2. 子模块总览

| # | 子模块 | 标记 | 预估业务 C++ 行数 | 是否豁免 |
|---|---|---|---|---|
| ECS-1 | World 门面与模块生命周期（world_facade） | 【叶子，停止拆分进入精细设计】 | ~220 | 否 |
| ECS-2 | 实体目录与代际句柄（entity_directory） | 【叶子，停止拆分进入精细设计】 | ~280 | 否 |
| ECS-3 | 组件注册表（component_registry） | 【叶子，停止拆分进入精细设计】 | ~260 | 否 |
| ECS-4 | Chunk 存储与池化（chunk_store） | 【叶子，停止拆分进入精细设计】 | ~260 | 否 |
| ECS-5 | Archetype 组织与迁移（archetype） | 【叶子，停止拆分进入精细设计】 | ~380 | 否（见 §3 ECS-5 超限风险提示） |
| ECS-6 | 查询（query） | 【叶子，停止拆分进入精细设计】 | ~280 | 否 |
| ECS-7 | 结构变更命令缓冲与同步点（command_buffer） | 【叶子，停止拆分进入精细设计】 | ~300 | 否 |
| ECS-8 | 读写集校验器（rwset_validator） | 【叶子，停止拆分进入精细设计】 | ~180 | 否 |
| ECS-9 | 系统调度器（scheduler） | 【叶子，停止拆分进入精细设计】 | ~240 | 否 |
| ECS-10 | 统计与观测（stats） | 【叶子，停止拆分进入精细设计】 | ~90 | 否 |

合计 ≈2490 行。**全部叶子 ≤500 行，满足停止条件（ARCHITECTURE.md 规约 4），无需 split_L2**。

模块内依赖图（唯一权威依赖图；A→B = A 依赖 B；箭头指向被依赖方）：

```
底座（互不依赖）：
ECS-2 (entity_directory)    ECS-3 (component_registry)    ECS-4 (chunk_store)

中层：
ECS-5 (archetype) ──▶ ECS-3, ECS-4, ECS-2
                      （ECS-5→ECS-2：WriteBackLocation 目录回写 + entitySparse 复用 ECS-2 稀疏集原语
                        ——叶子评审缺边补登 2026-11-28）
ECS-6 (query) ──▶ ECS-5（并经契约头读结构变更纪元计数器）
ECS-7 (command_buffer) ──▶ ECS-2, ECS-5
ECS-8 (rwset_validator) ──▶ ECS-3

上层：
ECS-9 (scheduler) ──▶ ECS-8, ECS-6
ECS-10 (stats) ──▶ ECS-2, ECS-5, ECS-7（只读计数消费）
                 ──▶ ECS-6（queryTimeNs 只读埋点消费——叶子评审缺边补登 2026-11-28）

顶层门面：
ECS-1 (world_facade) ──▶ ECS-2 ~ ECS-10 全部（Init/Shutdown 装配 + World API 委派）
```

纪元计数器注记：**QueryView 有效性依据的"结构变更纪元计数器"类型唯一定义点 = 模块级契约头 `ecs_public_types.h`（归 ECS-1）**；写侧唯一 = ECS-7（flush 递增），读侧 = ECS-6（过期检测）。三叶对该类型的文件依赖均为契约头，不产生叶子私有头 include 环。

---

## 3. 叶子明细

### ECS-1 World 门面与模块生命周期（world_facade）

- **单一职责**：模块级契约头 `ecs_public_types.h` 的唯一定义点（Entity/ComponentId/QueryId/SystemId/WorldSingletonId/StructureEpoch 等对外类型与常量）；ECS::Init/Shutdown 生命周期编排；World 门面对外 API 的委派转发（Create/Destroy/Add/Remove/Get/GetMutable/Has/GetSingleton 直通各叶）。
- **职责边界**：
  - 做：`Init(EcsConfig)` 编排（目录/archetype/chunk 池预分配、Tag=ECS，预算 <10ms）、`Shutdown`（拒绝新系统执行、清空命令缓冲记 Warn、逐 archetype 释放 chunk + Tag=ECS 归零校验、组件注册表保留至进程退出，详设 §4.1/§4.4）、公共 API 委派、契约头类型唯一定义；
  - 不做：任何存储/迁移/校验逻辑实现（全部在下游叶）；不解释 EcsConfig 之外的语义；不做每帧驱动（RunSystems 调用节拍由 App 驱动）。
- **详设章节映射**：§2.1/§2.2/§2.5 类型定义行（契约头落点）、§4.1 初始化、§4.4 销毁、§3.1 所有权行（chunk 内存归 World）、§8 测试点"Null 实体全 API 安全"。
- **依赖**：ECS-2~ECS-10 全部（门面/装配，单向向下）；模块级 Core（分配器/Result/日志）。
- **禁止调用清单**：RAHI/Asset/Renderer/Scene/Physics/Editor/App 一切符号（banned_edges，X02）；`ComponentSerializerHooks` 之外任何序列化概念（钩子类型定义在契约头，Scene 按钩子遍历，本模块不理解字段语义，§7）；组件注册调用点实现（各模块 Init 内注册，本叶只提供注册入口）；RunSystems 节拍决策（App 职责）。
- **预估业务 C++ 行数**：~220（契约头类型与常量 ~60 + Init/Shutdown 编排 ~100 + 门面委派 ~60）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ECS-2 实体目录与代际句柄（entity_directory）

- **单一职责**：Entity 生命周期底座：分页实体目录（页 64K 槽位，惰性分配）、槽位复用 + 代际递增、Entity→(archetype*, row) 的 O(1) 定位、稀疏集索引（Get 热点路径的两次间接之一）。
- **职责边界**：
  - 做：Create（O(1) 摊还）、Destroy 槽位回收入复用链 + gen 递增、IsAlive/悬垂检测（`Get` nullptr + DEBUG 告警，ECS-R03 无崩溃）、目录页池化复用（稳态零分配，MEM-R05）、目录分页的 100 万实体规模支持（§8 边界测试行）；
  - 不做：archetype 行内数据搬运（ECS-5）；组件存取；代际语义的公共类型定义（Entity 布局在 ECS-1 契约头，本叶只实现行为）。
- **详设章节映射**：§2.1（Create/Destroy/IsAlive 行为行）、§3.2 Entity 目录全部、§5 悬垂访问行、§6 Create/Destroy/Get 预算行（目录侧）、§8 生命周期/边界测试行。
- **依赖**：无 ECS 内依赖（底座三叶之一）；模块级 Core（池分配器 Tag=ECS、DEBUG 告警日志）。
- **禁止调用清单**：除 Core 外一切模块符号；绕过代际校验的裸索引访问（ECS-R03，API 层面封死）；通用堆分配（MEM-R01，一律 Core 分配器 + Tag=ECS）；稀疏集/页表布局外泄到公共头（internal 档，API-R02）。
- **预估业务 C++ 行数**：~280（分页目录 ~120 + Create/Destroy/复用链 ~80 + 稀疏集 ~40 + 悬垂告警/校验 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ECS-3 组件注册表（component_registry）

- **单一职责**：组件类型全局注册制：ComponentId 分配（FNV-1a(name) 截断 u16，碰撞 = 启动失败，无探测/避让）、ComponentDesc 校验（重名/非法字段类型/trivially copyable 门槛）、注册期静态校验（ECS-R02/R06）、`ComponentSerializerHooks` 函数指针填充结构类型定义、单例组件注册。
- **职责边界**：
  - 做：RegisterComponent（失败路径 Result 0x0004_0001/0002/0004，统一 Result，P2-1）、字段静态反射检查（禁裸指针/引用/智能指针/std::function/虚函数/虚表，X07 校验入口）、isTag 零大小组件、size/align 供 ECS-4/5 列布局查询、序列化钩子类型定义（【类型由 ECS 公共头定义】，领域模块注册期提供）；
  - 不做：组件值的存储与读写；序列化执行（Scene 消费钩子）；任何领域组件类型的定义（MeshRenderer/RigidBody/Hierarchy 归各领域模块注册）。
- **详设章节映射**：§2.2 全部、§7 三项冻结保证（#1 ComponentId 跨启动稳定 + #2 块拷贝门槛 + #3 钩子遍历）、§5 注册冲突行、§8 组件类测试行 + 合规行"组件注册表指针成员扫描"。
- **依赖**：无 ECS 内依赖（底座三叶之一）；模块级 Core（Result/字符串/DEBUG 断言）。
- **禁止调用清单**：除 Core 外一切模块符号；**ECS 公共头 include Scene 或任何领域模块头（P1-1/DEP-R02，X02）**；哈希碰撞静默避让/探测机制（与 §7 冻结保证 #1 冲突，强稳定语义）；注册表局部静态重复注册放行（ECS-R06）。
- **预估业务 C++ 行数**：~260（注册/ID 分配 ~90 + 静态校验反射检查 ~100 + 钩子类型/单例注册 ~70）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ECS-4 Chunk 存储与池化（chunk_store）

- **单一职责**：chunk 物理存储层：16KB/64B 对齐 chunk 的分配与池化（MEM-R05 稳态零分配）、SOA-in-chunk 列布局（每组件一列、列起始对齐到组件 align、stride 计算）、chunk 空间管理与有效率告警线。
- **职责边界**：
  - 做：Chunk(16KB) 分配/释放/复用（PoolAllocator，Tag=ECS）、按 ECS-3 提供的 size/align 排列列布局、ChunkView 底层的 span 列访问原语、chunk 有效率 ≥85% 告警线计数、chunk 满追加（O(1)，无失败路径除 OOM）；
  - 不做：Archetype 组织与实体行归属（ECS-5）；跨 archetype 的数据搬运；对列内容的任何解释（组件是纯数据）。
- **详设章节映射**：§3.1 存储布局的 chunk/列/对齐行、§6 World 内存预算行（≤256MB @100 万实体）、§8 查询类"chunk 满后追加/stride 对齐验证"与边界类"chunk 有效率告警线"。
- **依赖**：无 ECS 内依赖（底座三叶之一）；模块级 Core（PoolAllocator/内存统计）。
- **禁止调用清单**：除 Core 外一切模块符号；chunk 大小偏离 16KB（ECS-R01 struct_assert；调整走 ARB-D12 回归基准，本叶不做配置化）；跨帧缓存列指针语义的承诺（列指针有效性归 ECS-7 同步点契约）；内存布局未定义类型入列（MEM-R08，门槛由 ECS-3 注册校验保证）。
- **预估业务 C++ 行数**：~260（池化分配/复用 ~90 + 列布局/stride/对齐 ~90 + ChunkView 原语与告警线 ~80）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ECS-5 Archetype 组织与迁移（archetype）

- **单一职责**：Archetype 逻辑组织层：typeMask 组件集管理、Archetype 内 chunk 列表与实体行归属（entitySparse：row 索引）、增删组件导致的**跨 archetype 迁移**（O(组件数)，列数据拷贝 + 行交换）、批量同型迁移的 chunk 级摊还搬运、迁移路径上的 undo 记录回调入口。
- **职责边界**：
  - 做：Add/Remove 的迁移执行（按值拷入/清列/行交换）、同 archetype 转移走 chunk 级批量搬运（§6 flush 摊还口径的执行侧）、迁移期间向 ECS-7 提供的 undo 记录回调入口（回滚编排归 ECS-7，本叶只产生记录）、archetype 查找/匹配供 ECS-6（typeMask 包含判定）；
  - 不做：undo 日志持有与回滚执行（ECS-7，单向接口：迁移执行方只上报记录，不知道回滚策略——E-ARB-2 选型变更不触碰本叶）；命令入队（ECS-7）；查询迭代语义（ECS-6）；
  - **预留块（不设独立叶子）**：E-ARB-1 滞留缓冲为迁移抖动优化的内部可选块，实测同步点 >2ms 后立项，届时仍在本叶内演进，不新增叶子。
- **详设章节映射**：§3.1 archetypes/ChunkList/entitySparse 结构、§2.3 Add/Remove 行为行、§6 Add/Remove 与 flush 摊还预算行、§5 OOM 回滚行的迁移侧、§8 结构变更类测试行。
- **依赖**：ECS-3（size/align/ComponentIdSet）、ECS-4（chunk 分配与列搬运原语）、**ECS-2（WriteBackLocation 目录回写 + entitySparse 复用 ECS-2 稀疏集原语——叶子评审缺边补登 2026-11-28）**；模块级 Core（Tag=ECS 分配）。
- **禁止调用清单**：RAHI/Asset/Renderer/Scene/Physics/Editor/App 一切符号；直接持有/执行 undo 日志与回滚策略（归 ECS-7）；同步点外执行迁移（调用侧守卫在 ECS-7，本叶 DEBUG 断言调用上下文）；对组件字段的任何语义解释（含"关卡/Transform 层级"概念，02 §1.4 禁令）。
- **预估业务 C++ 行数**：~380（typeMask/查找 ~80 + 单实体迁移 ~140 + 批量 chunk 级搬运 ~80 + entitySparse 行管理 ~80）。**本叶为模块内最大子块；与 ECS-4/ECS-7 的边界均为单向接口，无强耦合豁免必要。**
- **超限风险提示（非豁免）**：若精细设计超 500 行，裁剪方向优先为"批量同型迁移的 chunk 级搬运"独立为 ECS-5 的兄弟叶（依赖 ECS-4，方向不变）；若裁剪后仍超限且与迁移执行强耦合，按规约提交【拆分豁免，待仲裁】交收口 Agent。
- **标记**：【叶子，停止拆分进入精细设计】

### ECS-6 查询（query）

- **单一职责**：声明式查询：QueryDesc 注册（with/without + 读写集）、QueryView/ChunkView 迭代语义（ChunkCount/ForEachChunk SOA 批量/ForEach 便利形式）、QueryView 有效性（结构变更纪元计数器过期检测）。
- **职责边界**：
  - 做：RegisterQuery（O(1) 注册，[Game] 初始化期）、Query 匹配（经 ECS-5 typeMask 判定收集 chunk 集）、ChunkView 列访问（消费 ECS-4 原语）、过期检测（持有纪元号，过期 DEBUG 断言 / RELEASE 空视图 + 告警计数，§5 行）；
  - 不做：读写集校验（ECS-8）；系统执行（ECS-9）；查询结果的缓存跨同步点有效（有效至下次结构变更 flush，v1-frozen 语义在契约头标注）。
- **详设章节映射**：§2.4 全部、§5 QueryView 过期行、§6 查询迭代预算行（10 万实体 <1.5ms）、§8 查询类测试行。
- **依赖**：ECS-5（匹配与 chunk 收集）；契约头 `ecs_public_types.h`（纪元计数器只读，唯一定义点 ECS-1）；模块级 Core。
- **禁止调用清单**：RAHI/Asset/Renderer/Scene/Physics/Editor/App 一切符号；反向写 World/组件（查询 [Any] 只读，THR-R02 v2 只读面）；缓存 archetype 内部指针跨同步点（API-R06/§3.1 禁止持有行）；把 with/without 过滤语义改为隐式全量遍历（冻结语义不得改写）。
- **预估业务 C++ 行数**：~280（注册/匹配 ~90 + ChunkView/ForEachChunk ~110 + 过期检测/便利形式 ~80）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ECS-7 结构变更命令缓冲与同步点（command_buffer）

- **单一职责**：结构变更的唯一合法通道（ECS-R04）：CommandBuffer 入队（O(1)）、同步点 S1/S2 事务性 Execute、undo 日志持有与逆序回滚编排（E-ARB-2 当前默认表述）、纪元计数器递增（写侧唯一）、同步点守卫（同步点外直接 Add/Remove 的 DEBUG 断言）。
- **职责边界**：
  - 做：CreateEntity/Add/Remove/Destroy 入队 + 占位 Entity 语义、单次 flush 事务性（OOM 中途失败 → undo 日志逆序撤销已执行命令，返回 OutOfMemory，World 保持 S1 前一致状态，§5 行）、死实体命令跳过 + Warn 计数（§5 行）、帧末残留命令 DEBUG 断言（§4.2）、单例组件挂伪实体的变更入口；
  - 不做：迁移执行本体（ECS-5，经单向"带 undo 回调的迁移入口"调用）；undo 日志记录的产生（ECS-5 上报）；关卡切换事务的发起（Scene 驱动——本叶只保证"批量入队 + 单次 Execute 原子切换"能力成立，**代码与注释中禁止出现"关卡/Level"概念**，02 §1.4）；
  - **预留块（不设独立叶子）**：E-ARB-2 若仲裁改为受影响 archetype 快照，替换的是本叶内回滚编排实现，不改变叶子边界。
- **详设章节映射**：§2.3 CommandBuffer 全部 + 同步点契约段、§4.2 每帧 S1/S2 与帧末断言行、§4.3 配合行（事务级回滚能力）、§5 flush OOM/死实体行、§8 结构变更类测试行。
- **依赖**：ECS-2（实体创建/销毁）、ECS-5（迁移执行 + undo 记录上报入口）；契约头（纪元计数器写侧唯一 + CommandBuffer 方法集 v1-evolving）；模块级 Core。
- **禁止调用清单**：RAHI/Asset/Renderer/Scene/Physics/Editor/App 一切符号；绕过命令缓冲直接执行结构变更的路径放行（ECS-R04/THR-R02 v2：结构变更仅 [Game] 同步点，守卫断言在本叶）；同步点契约语义的改写（v1-frozen：指针失效于下次结构变更 flush，含经本叶的间接变更）；undo 日志内存脱离 World 池化（§3.1：CommandBuffer 与 undo 日志内存归 World，Tag=ECS，稳态零分配）。
- **预估业务 C++ 行数**：~300（入队/占位语义 ~90 + 事务性 Execute/回滚编排 ~120 + 守卫断言/告警计数 ~90）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ECS-8 读写集校验器（rwset_validator）

- **单一职责**：ECS-R05 的校验本体：启动时读写集覆盖完整性校验（漏声明 = 启动失败 0003 WriterSetIncomplete）、写冲突闭包判定（相交即串行，校验结论供 ECS-9 排序）、单例访问必须纳入 QueryDesc.read/write 校验、DEBUG 随机顺序下运行期读写一致性观测的校验面。
- **职责边界**：
  - 做：QueryDesc 读写集合法性（组件 ID 已注册性经 ECS-3）、系统读写集闭包相交计算与串行化结论产出、校验失败路径 Result（不静默放行，C6/R3 缓解）、**M8 升级落点**：并行写冲突校验升级（E-ARB-5 决议实施期义务②，升级仅扩展本校验器内部，不改 ECS-9 执行路径）；
  - 不做：系统执行与排序执行（ECS-9）；System 读写集审计的执行（全引擎义务，M8 前置项①，登记于详设 §4.2——本叶只提供校验器能力，审计执行不在本模块）；
  - **边界清晰要求（本次拆分重点面）**：校验器是纯"声明→结论"的函数式校验层，不持有执行状态；调度器消费校验结论，校验器不感知调度执行时序。
- **详设章节映射**：§2.5 调度器启动时校验三条全部、§5 读写集校验失败行、§4.2 实施期义务注记（②落点）、§8 调度类"读写集漏声明捕获"测试行。
- **依赖**：ECS-3（组件注册表查询）；模块级 Core（Result/DEBUG 断言）。
- **禁止调用清单**：RAHI/Asset/Renderer/Scene/Physics/Editor/App 一切符号；直接驱动系统执行或持系统函数指针（归 ECS-9）；静默放行漏声明（强保证，与 §7 一致）；校验策略从 [AUTO] 降级为注释性检查（engine_rules.yaml ecs_rules ECS-R05 struct_assert 口径）。
- **预估业务 C++ 行数**：~180（读写集完整性校验 ~70 + 闭包相交/串行结论 ~60 + 单例纳入校验/错误路径 ~50）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ECS-9 系统调度器（scheduler）

- **职责（单一）**：系统注册与执行编排：RegisterSystem（[Game] 初始化期）、RunSystems(World&, stage) 按 SystemStage 三阶段（PrePhysics/PostPhysics/PreRender，v1-frozen）执行、组内 order 排序、消费 ECS-8 串行化结论、调度开销 ≤10µs/帧（O(系统数)）。
- **职责边界**：
  - 做：系统注册表管理、阶段分组执行、按校验结论的串行序执行（当前实现 = 按序串行，并行为 M8 项，接口不变——债务 07 D1）、DEBUG 随机执行顺序（暴露竞争，§2.5）；
  - 不做：读写集校验（ECS-8，单向消费结论）；并行调度实现（M2 串行；M8 启用时机与随机顺序常开策略 = E-ARB-3 未决，预留为本叶内部演进块，不设独立叶子）；帧节拍（App 驱动 RunSystems 调用点）；System::Update 内部逻辑（领域模块）；
  - **M8 实施期义务关联**：校验器升级（义务②）在 ECS-8；System 读写集审计（义务①）为全引擎义务，本叶注册表是审计数据来源之一（登记于详设 §4.2，本叶不执行审计）。
- **详设章节映射**：§2.5 全部（SystemDesc/RegisterSystem/RunSystems/SystemStage/执行策略）、§4.2 RunSystems 调用点、§6 RunSystems 开销预算行、§8 调度类测试行（漏声明捕获入口/写冲突串行序/阶段分组顺序）。
- **依赖**：ECS-8（校验结论，单向）、ECS-6（系统查询视图获取）；契约头（SystemStage v1-frozen / SystemId）；模块级 Core。
- **禁止调用清单**：RAHI/Asset/Renderer/Scene/Physics/Editor/App 一切符号；系统内开线程（THR-R06，std::thread 符号扫描禁令）；绕过 ECS-8 直接执行未校验的系统集（ECS-R05 强保证）；修改 QueryDesc/读写集声明（只消费）；自行决定并行化开关（E-ARB-3 未决，接口不变原则）。
- **预估业务 C++ 行数**：~240（注册表/阶段分组 ~90 + RunSystems 执行编排 ~90 + 随机顺序/开销守卫 ~60）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### ECS-10 统计与观测（stats）

- **单一职责**：EcsStats 聚合与 QueryStats：entityCount/archetypeCount/chunkCount/structuralChangesThisFrame/queryTimeNs 的只读聚合（消费 ECS-2/ECS-5/ECS-7 各叶就地维护的计数值），供性能面板与红线监控。
- **职责边界**：
  - 做：各叶计数器的只读读取与 EcsStats 组装、queryTimeNs 计时（查询迭代热点观测）、结构变更软目标 ≤1000 次的超限计数口径（07 R2 监控侧）；
  - 不做：各叶计数器的写入（计数值在各归属叶就地维护，本叶只读聚合）；业务→Profiler 打点实现（DAG 显式边 `ECS → Profiler` 合法，但打点调用面归各叶就近埋点或后续精细设计落定，本叶只保证 EcsStats 契约）；任何决策逻辑。
- **详设章节映射**：§2.6 全部、§6 World 内存预算/软目标行的监控侧、§8 异常类"EcsStats 一致性（统计 vs 实际）"测试行。
- **依赖**：ECS-2/ECS-5/ECS-7（只读计数消费，单向）、**ECS-6（queryTimeNs 只读埋点消费——叶子评审缺边补登 2026-11-28）**；契约头（EcsStats 字段 v1-evolving）；模块级 Core；模块级 Profiler 可选（DAG 显式允许边，仅观测方向）。
- **禁止调用清单**：除 Core/Profiler 外一切模块符号；写入任何叶的内部计数器（只读聚合）；Proflier 符号出现在 ECS 公共头（ECS 公共头仅契约类型，X02 关联）；统计口径与实际状态不一致的静默放行（§8 一致性测试为验收项）。
- **预估业务 C++ 行数**：~90（聚合组装 ~50 + 计时 ~20 + 契约头字段 ~20）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

---

## 4. 模块内依赖子图（无环声明）

```
拓扑底层（互不依赖）：
  ECS-2 entity_directory ─┐
  ECS-3 component_registry ─┤（底座三叶，仅 Core）
  ECS-4 chunk_store ─┘

  ECS-5 archetype      → ECS-3, ECS-4, ECS-2（WriteBackLocation/稀疏集原语复用——缺边补登 2026-11-28）
  ECS-6 query          → ECS-5（+ 契约头纪元计数器只读）
  ECS-7 command_buffer → ECS-2, ECS-5（+ 契约头纪元计数器写侧唯一）
  ECS-8 rwset_validator→ ECS-3
  ECS-9 scheduler      → ECS-8, ECS-6（+ 契约头 SystemStage）
  ECS-10 stats         → ECS-2, ECS-5, ECS-7（只读计数）+ ECS-6（queryTimeNs 只读埋点——缺边补登 2026-11-28）

  ECS-1 world_facade   → ECS-2 ~ ECS-10（门面/装配）
```

- **拓扑序**：{2,3,4} → 5 → 6 → {7,8} → 9 → 10 → 1，全部单向，**无环**；
- **缺边补登无环确认（2026-11-28）**：新增边 ECS-5→ECS-2（ECS-2 为底座叶，5 在 2 之后）与 ECS-10→ECS-6（6 在 10 之前的拓扑层，10 为上层叶）均沿拓扑序单向指向，不产生环——无环声明维持成立；
- **调度器/校验器边界**（拆分重点面）：ECS-9 → ECS-8 单向消费，ECS-8 不感知执行时序、不持系统函数指针；M8 校验器升级（实施期义务②）完全落在 ECS-8 内部，不触碰 ECS-9；
- **共享类型唯一定义点**：Entity/ComponentId/QueryId/SystemId/SystemStage/StructureEpoch/EcsStats 等对外类型统一在模块级契约头 `ecs_public_types.h`（归 ECS-1），其余叶只消费——多叶共享类型不经叶子私有头，无文件级 include 环；
- **模块级出边不变**：ECS → [Core, Math, Profiler] 为 DAG 合法边（global_deps.md v1.3 / engine_rules.yaml dag_edges）；banned_edges `ECS → [RAHI, Renderer, Asset, Scene, Physics, Editor, App]` 对全部叶子生效；Math 边保留登记但当前各叶预估未消费 Math 符号（组件向量字段由领域模块定义）；
- **纪元计数器写侧唯一**：仅 ECS-7 flush 递增，ECS-6 只读——单写者保证 QueryView 有效性语义（v1-frozen）可静态审计。

## 5. 各叶子禁止调用清单（统一 + 特化）

**统一禁令（全部叶子）**：
- 禁止 include/调用 RAHI/Asset/Renderer/Scene/Physics/Editor/App 任何符号（banned_edges / X02）；
- 禁止出现"关卡/Level/贴图/刚体/渲染管线"等越层概念（02 §1.4 ECS 不知道"关卡"；序列化/字段语义归 Scene 按钩子遍历）；
- 禁止 `std::thread`/裸线程创建（THR-R06；并行只能经 Core Job System，且 M2 本模块不做并行执行实现）；
- 禁止直接 `malloc/free/new/delete`（MEM-R01：一律 Core 分配器 + Tag=ECS）；稳态路径零堆分配（MEM-R05：chunk/目录页/命令缓冲/undo 日志池化复用）；
- 公共头禁止 `*Internal`/Pimpl 泄漏与内部对象裸指针返回（API-R01/R02；Archetype/Chunk 布局、目录页表、稀疏集为 internal 档）；
- ECS 公共头（ECS-1 契约头）禁止出现渲染/资源/Scene 符号（详设 §1.3 X02 类扫描 + P1-1）。

**特化补充**：
- ECS-2：禁止绕过代际校验的裸索引访问（ECS-R03 API 封死）；
- ECS-3：禁止哈希碰撞避让/探测（§7 冻结保证 #1 强稳定语义）；禁止公共头 include Scene（P1-1）；
- ECS-4：禁止 chunk 大小偏离 16KB（ECS-R01；调整走 ARB-D12）；
- ECS-5：禁止持有/执行 undo 日志与回滚策略（归 ECS-7）；禁止同步点外迁移路径放行（守卫在 ECS-7）；
- ECS-6：禁止对 World/组件的任何写入（查询只读面，THR-R02 v2）；禁止跨同步点缓存 archetype 指针（API-R06）；
- ECS-7：禁止"关卡"字样入代码与注释（02 §1.4；关卡切换事务由 Scene 驱动，本叶只提供批量原子 Execute 能力）；禁止 undo 日志脱离 World 池化（§3.1）；
- ECS-8：禁止静默放行漏声明（0003 强保证）；禁止持系统函数指针/执行状态；
- ECS-9：禁止绕过 ECS-8 执行未校验系统集（ECS-R05）；禁止自行决定并行化开关（E-ARB-3 未决，接口不变）；
- ECS-10：禁止写入各叶内部计数器（只读聚合）；禁止 Profiler 符号入公共头。

## 6. 汇总：叶子清单

| # | 叶子 | 预估业务 C++ 行数 | 豁免 |
|---|---|---|---|
| 1 | world_facade（契约头唯一定义点 + Init/Shutdown + 门面委派） | ~220 | 否 |
| 2 | entity_directory（分页目录 + 代际句柄 + 稀疏集） | ~280 | 否 |
| 3 | component_registry（ComponentId 注册制 + 静态校验 + 序列化钩子类型） | ~260 | 否 |
| 4 | chunk_store（16KB chunk 池化 + SOA 列布局） | ~260 | 否 |
| 5 | archetype（typeMask 组织 + 跨 archetype 迁移） | ~380 | 否（含超限裁剪预案） |
| 6 | query（QueryView/ChunkView + 过期检测） | ~280 | 否 |
| 7 | command_buffer（同步点事务 + undo 回滚编排 + 纪元写侧） | ~300 | 否 |
| 8 | rwset_validator（ECS-R05 校验本体 + M8 升级落点） | ~180 | 否 |
| 9 | scheduler（Stage 执行编排 + 串行序消费） | ~240 | 否 |
| 10 | stats（EcsStats 只读聚合） | ~90 | 否 |

全模块合计 ≈2490 行，全部叶子 ≤500 行，**无【拆分豁免，待仲裁】项**。三处口径对账：§2 总览表、§3 各叶明细、本表一致（220+280+260+260+380+280+300+180+240+90=2490）。

## 7. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 叶子预估行数 ≤500 | ✅ 220 / 280 / 260 / 260 / 380 / 280 / 300 / 180 / 240 / 90（最大 380） |
| 是否需要 split_L2 | ❌ 不需要（最大叶 380 行，停止条件满足） |
| 循环依赖 | ✅ 无：层内边集 = {1→2..10, 5→3, 5→4, **5→2（缺边补登 2026-11-28）**, 6→5, 7→2, 7→5, 8→3, 9→8, 9→6, 10→2, 10→5, 10→7, **10→6（缺边补登 2026-11-28）**}，全部单向；共享类型经模块级契约头 `ecs_public_types.h`（ECS-1 唯一定义点），无叶子私有头 include 环；模块级全部沿 DAG 合法边（Core/Math/Profiler）向下 |
| 依赖图一致性 | ✅ §2 依赖图与 §3 叶子表依赖列一致（含缺边补登两处同步更新）；记法统一 A→B = A 依赖 B |
| 豁免项 | 无【拆分豁免，待仲裁】标记（ECS-5 预置超限裁剪预案：批量搬运可独立成兄弟叶，依赖方向不变；届时若仍强耦合超限再提交仲裁） |
| 调度器/校验器边界（拆分重点面） | ✅ ECS-9 → ECS-8 单向消费，ECS-8 无执行状态、不持系统指针；M8 校验器升级（详设 §4.2 义务②）单 leaf 落点 ECS-8；义务①（System 读写集审计）为全引擎义务，已标注数据来源关联 ECS-9、不在本模块执行 |
| 冻结面归属唯一 | ✅ §1.4 表：Entity/SystemStage→ECS-1 契约头、ComponentId→ECS-3、chunk 16KB→ECS-4、Query/ChunkView→ECS-6、同步点契约→ECS-7、internal 档→ECS-2/4/5 各自私有 |
| 仲裁决议落实 | E-ARB-5（方案 A）→校验器独立成叶 + THR-R02 v2 读写集口径写入 ECS-6/ECS-7/ECS-9 禁止清单；E-ARB-2（未决）→undo 日志默认方案划入 ECS-7，选型变更不破坏叶子边界；E-ARB-1/E-ARB-3（未决）→各预留为 ECS-5/ECS-9 内部演进块，不预支结构；E-ARB-4→单例只读语义随契约头标注，GetSingletonRead [Any] 落 ECS-1 门面 + ECS-3 注册 |
| 越层概念泄漏检查 | ✅ 全叶统一禁令 + ECS-7 特化（禁"关卡"字样入代码）；序列化钩子类型定义归 ECS-3 公共头、执行归 Scene，ECS 不理解字段语义（§7） |
| 详设文档改动 | 未修改 |
| API/时序/代码 | 未设计（仅职责边界与禁止清单，符合约束；undo 回调入口、纪元计数器等仅作叶子间单向接口的边界定性，签名归精细设计） |

## 8. 移交说明

1. 本拆分文档提交 **engine-architecture-guardian** 校验：模块内依赖子图无环（§4，拓扑序 {2,3,4} → 5 → 6 → {7,8} → 9 → 10 → 1）、粒度合理性（全部 ≤500）、调度器/校验器边界清晰度（拆分重点面）、模块级出边与 dag_edges 一致性（banned_edges）。
2. Guardian 校验通过后，10 个叶子进入 **module-designer** 精细设计阶段（API 签名/时序不属于本文档范围）。须落入精细设计的约束点：契约头 `ecs_public_types.h` 类型清单（ECS-1）、ECS-5→ECS-7 的"带 undo 回调的迁移入口"单向接口边界、纪元计数器单写者语义（ECS-7 写/ECS-6 读）、ECS-3 序列化钩子类型的函数指针填充结构（禁 include Scene）。
3. **M8 实施期义务移交标注**（详设 §4.2，非本文档义务）：调度器校验器升级落 ECS-8、System 读写集审计数据来源关联 ECS-9 注册表、ECS-R04 同步点语义与 THR-R03 关联证据在 M8 实施时重新证明——三项均为实施期事项，拆分层仅保证结构落点就绪。
4. 冻结面提示给 designer：§1.4 表所列 v1-frozen 项各自归属唯一叶子，精细设计不得跨叶子复述或改写冻结语义；v1-evolving 项（CommandBuffer 方法集、EcsStats 字段、调度器执行策略）允许叶内演进但不得新增跨叶耦合。
5. **缺边补登记录（叶子评审 2026-11-28）**：ECS-5→ECS-2（WriteBackLocation 目录回写 + 稀疏集原语复用）、ECS-10→ECS-6（queryTimeNs 只读埋点）两条实测边补登入 §2 依赖图 / §3 叶子依赖行 / §4 子图边集 / §7 自查；均为沿拓扑序单向边，无环声明维持成立，不改叶子边界与行数预估。
