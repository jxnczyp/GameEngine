# Scene 叶子详设：S-1 层级组织（hierarchy）

> 文档版本：v1（2026-11-28，module-designer 首版产出）　评审状态：**待 guardian 评审**（叶子精细设计闸门）
> 上位文档：`docs/scene_module_detailed_design.md` v1.2 §2.1（Payload 布局/挂接/查询 API）、§3（数据模型层级条目 + 禁止持有条目）、§4.1（组件类型提供侧）、§5（SetParent 环行、悬垂 Hierarchy 行）、§6（SetParent/GetWorldTransform 预算、深链风险点）、§8 层级类测试点
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：`docs/scene/split_L1.md` §3 S-1 行（**Payload 冻结布局唯一定义点**）、§4 依赖子图（业务轴最底层）、§5 特化禁令
> 叶子标记：S-1【叶子，停止拆分】· 模块内零依赖 · 预估业务 C++ ≈280 行（**≤500 达标**）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责
Transform 层级结构的**唯一维护者**：Hierarchy 邻接链组件（parent/next/firstChild/depth）、RootSet 根集单例、父子挂接与环检测、世界变换链上累积、悬垂自愈。**只维护层级结构，不做 Transform 数值计算**（矩阵分解/插值归 Math 与消费系统）。

### 1.2 明确不做什么
- 不做实例化/销毁实体（S-2）；
- 不做场景事务（S-4）；
- 不做序列化（S-5 轴）；
- 不做组件 serializer 钩子注册（钩子归 ECS 注册表——本叶仅提供组件类型与读写辅助）；
- 不做 Transform 数值计算（矩阵分解/插值归 Math 与消费系统，禁依赖引入）；
- 不引入资源概念（Level/Prefab 归 S-2/S-3——Asset 全部符号禁止）。

### 1.3 依赖边界
- **允许依赖**：模块内无（全模块最底层业务叶）；模块级 ECS（World/CommandBuffer/组件注册）、Math（Vec3/Quat/Mat4 POD 类型，块拷贝 MEM-R08 口径经 Math 类型定义）、Core（span/arena 语义）；
- **禁止依赖**：Renderer/RAHI/Physics/Editor/App 一切符号（banned_edges + X08）；**Asset 全部符号**；**Profiler 符号**（本叶无打点需求，统计归 S-6）；绕过 ComponentSerializerHooks 直读其他模块组件内部布局。

---

## 2. 对外公开 API 契约

> 线程标注：结构变更 [Game]（经 CommandBuffer，ECS-R04）；查询 [Any 只读]。
> ABI 档位：**TransformPayload/HierarchyPayload 布局 v1-frozen——唯一定义点=本叶契约头，禁止跨叶复述/重复定义（split_L1 §8.2 硬约束）**；组织 API 签名 v1-frozen。

```
// 冻结布局唯一定义点：本叶契约头（v1-frozen）；布局数值以父详设 §2.1 为准，此处声明归属、不复述展开
type TransformPayload { Vec3 position; Quat rotation; Vec3 scale }
   // POD；align 16（Quat 对齐，Math §2.1）；Math 类型块拷贝（MEM-R08）
type HierarchyPayload { Entity parent; Entity next; Entity firstChild; u32 depth }
   // 邻接链结构；align 4；层级以 ECS 组件存储（Scene 注册 Hierarchy 组件），
   // 非独立场景图——查询/遍历经 ECS

fn SetParent(Entity child, Entity parent, CommandBuffer&) -> ErrorCode
   // [Game]；环检测 O(深度)——父链闭环 → InvalidParam，不修改任何状态
fn GetWorldTransform(Entity) -> Mat4
   // [Any 只读]；O(depth) 链上累积；≤O(16) 典型，<100ns
fn GetRootEntities() -> span<const Entity>
   // [Any]；span 有效期=当帧（调用方 arena 语义）

// 模块内辅助面（非对外公共 API；供 S-6 Init 桥接与 S-2 挂接复用）：
fn RegisterHierarchyComponents(...) -> Result<void>
   // 组件类型 + serializer 钩子提供侧（钩子登记入 ECS 注册表，本叶不设独立注册表）
（depth 级联更新、RootSet 维护、悬垂自愈为内部实现单元，不单列公共签名）
```

- **错误码**：SetParent 环 → InvalidParam（Core 通用段 0x0001，不占用 Scene 段编号）；Scene 段编号唯一定义点 = `scene_errors.h`，本叶零私增。
- **约束**：签名级契约无实现体；S-ARB-3（GetWorldTransform 缓存策略）落点在本叶内部（脏标记 vs O(depth) 实算），**拆分面不预设结论**——无论选型均不改变上述公共签名。

---

## 3. 数据模型、所有权、生命周期、指针约束

| 项 | 规则 |
|---|---|
| 层级存储 | Hierarchy 组件（邻接链）挂实体；根集 = RootSet 挂 ECS 伪实体的单例组件 |
| 所有权 | HierarchyPayload/TransformPayload 为值组件（实体数据归 ECS World）；本叶自身无常驻容器（自有状态面为零，统计归 S-6 聚合） |
| 生命周期 | 组件数据生命周期 = 实体生命周期（ECS）；父销毁 → 子树重挂根为结构规则（非补偿记录持有） |
| 指针/引用约束 | 仅 Entity 句柄（代际悬垂由 ECS 保证）；禁止缓存 Entity/组件指针（统一禁令）；GetRootEntities 返回 span 指向当帧 arena 内存 |
| 分配约束 | depth 级联路径禁堆分配（稳态零分配，MEM-R05——邻接链重挂为纯指针改写 + 深度数值级联） |
| MemTag | 无常驻内存；Tag=Scene 口径与本叶无关（transition 上下文唯一归属 S-4，S-ARB-5 已决议） |

---

## 4. 关键时序流程

- **初始化**：S-6 Init 编排调用 RegisterHierarchyComponents——组件类型与 serializer 钩子提供侧在本叶，钩子登记入 ECS 注册表（详设 §4.1 口径）；
- **每帧更新**：无固有每帧路径（调用/遍历驱动）；无轮询义务；
- **挂接时序**：SetParent → 环检测（沿 parent 链 O(深度)）→ 通过后经 CommandBuffer 重挂（旧父链摘除 → 新父 firstChild 插入 → 子树 depth 级联更新）；
- **悬垂自愈**：遍历/查询路径惰性触发——父句柄代际失效 → 跳过 + DEBUG 告警计数 → 子树重挂根（结构自愈，不崩溃）；
- **销毁**：无独立销毁流程（实体销毁归 S-2 命令缓冲路径；本叶仅保证父销毁后结构规则成立）。

---

## 5. 异常失败路径与降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| SetParent 环（父链闭环） | Result InvalidParam（不修改任何状态） | — |
| 悬垂实体引用（Hierarchy 内父已死） | 遍历时跳过 + DEBUG 告警计数；结构自愈（重挂到根） | 不崩溃（代际句柄保证） |
| 父销毁（实体级联死亡） | 子树重挂根（结构规则） | — |
| [Any] 查询遇 [Game] 结构变更并发 | 代际句柄失效 → 失效/当帧旧值语义（不崩溃）；一致性口径见 §8 并发 case | — |

**降级策略声明**：结构自愈是本叶唯一降级路径（悬垂重挂根），其余显式失败。

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 复杂度 |
|---|---|---|
| SetParent | 指针重挂 O(1)；depth 级联更新 O(子树)（惰性重算为备选——S-ARB-3 联动，不预设）；<10µs 常见（浅子树） | O(子树) 级联 |
| GetWorldTransform | O(depth) ≤ O(16)；<100ns | O(depth) |
| GetRootEntities | O(根数) 快照（当帧 arena） | O(根数) |
| 热点 | GetWorldTransform（渲染/物理高频消费）、层级遍历 | — |

**性能风险点**：深链层级（>32）的世界变换累积——GetWorldTransform 结果缓存挂 S-ARB-3（落点本叶，立项后在叶内演进，不产生新叶/新跨叶依赖）；S-ARB-3 悬起期间以 O(depth) 实算为唯一口径。

**压测验收**：64 层深链 GetWorldTransform golden 正确且 <100ns 档位；SetParent 万次无内存增长；兄弟遍历序稳定。

---

## 7. 序列化/持久化规则

- 本叶**不做**格式编解码与迁移（S-5a/S-5b）；仅提供组件类型与读写辅助供 ECS serializer 钩子登记；
- TransformPayload/HierarchyPayload 的序列化呈现（文本字段名冻结 position/rotation/scale 等）归 S-5a/S-5b 口径——本叶仅保证 POD 布局 v1-frozen 供块拷贝（MEM-R08）；
- 自身无持久化产物。**（不需要序列化能力，仅布局契约参与序列化链路）**

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | SetParent 挂接/重挂正确（邻接链一致性断言）；GetWorldTransform 深链正确性（64 层 golden）；GetRootEntities 根集快照；兄弟遍历序稳定 |
| 边界 | 挂接至自身（单节点环）；根实体 SetParent(null)（脱离父）；depth=0 根断言；span 当帧过期后访问的失效语义 |
| 异常 | SetParent 环检测（父链闭环）→ InvalidParam 且零状态变更；父销毁子树重挂根；悬垂父引用跳过 + DEBUG 告警计数 + 自愈重挂 |
| 并发 | [Any] GetWorldTransform 与 [Game] SetParent 并发：代际句柄失效路径不崩溃、无撕裂读断言（一致性口径随 ECS-R04 查询语义）；GetRootEntities span 与结构变更并发 |
| 合规 | 零 Asset/Profiler 符号扫描（特化禁令）；组件布局访问仅经自身注册组件（serializer 钩子外直读扫描——扫描登记在 S-6） |

---

## 9. 待权衡候选方案清单

| # | 决策点 | 候选方案 | 联动 |
|---|---|---|---|
| **S-ARB-3** | GetWorldTransform 缓存策略（脏标记 vs O(depth) 实算）——父详设 §9 原生决策点，落点**本叶内部**，不预设结论 | A=脏标记缓存（静态场景收益大）；B=维持 O(depth) 实算（动态场景失效成本低）；C=混合（子树静态位标记） | **跨叶**：消费侧（Renderer 提取/Physics 同步频率）决定缓存收益；父详设 §6/§8 对应行同步修订；本详设不落定。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=B（O(depth) 实算基线）**——UE `USceneComponent` 缓存 ComponentToWorld + 脏标记递归失效方向经 UE 验证，但两候选均为模块内部实现策略不违规约；悬起期间 O(depth) 实算口径延续，缓存立项后在叶内演进（推荐结论留档，可人工改判） |
| S-1-ARB-2 | RootSet 单例组件的 ECS 伪实体载体选择 | A=专用伪实体（约定句柄）；B=World 级单例槽位（需 ECS 口径） | **跨叶**：ECS 组件注册表口径；影响 S-5b 遍历入口与 S-6 聚合。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A（专用伪实体）**——零新增 ECS 单例槽位口径依赖，遍历/聚合入口不变（推荐结论留档，可人工改判） |
| S-1-ARB-3 | depth 级联即时 vs 惰性重算 | A=即时级联（当前口径）；B=惰性（查询时校正） | **跨叶**：S-ARB-3 一揽子（缓存策略与级联策略同裁决，避免口径分裂）。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A（即时级联，随 S-ARB-3 一揽子登记）**——与 S-ARB-3 倾向 B（O(depth) 实算基线）组合下即级联即最终值，无失效窗口（推荐结论留档，可人工改判） |
