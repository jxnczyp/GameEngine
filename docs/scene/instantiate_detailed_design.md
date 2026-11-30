# Scene 叶子详设：S-2 实例化（instantiate）

> 文档版本：v1.1（2026-11-28，module-designer 首版产出；v1.1 = 批次 2 叶子评审 UE 对标放行项回填）　评审状态：**评审通过（批次 2 叶子评审，2026-11-28）**（叶子精细设计闸门）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 上位文档：`docs/scene_module_detailed_design.md` v1.2 §2.1（InstantiateLevel/DestroyLevel）、§3（所有权条目）、§4.3（引用结算段）、§5（NotReady 行）、§6（InstantiateLevel 预算）、§8（实例化用例、引用守恒行）
> 拆分文档：`docs/scene/split_L1.md` §3 S-2 行、§4 依赖子图（拓扑序：S-5a→S-5b→S-1→**S-2**→S-3→S-4→S-6）、§5 特化禁令
> 叶子标记：S-2【叶子，停止拆分】· 预估业务 C++ ≈300 行（**≤500 达标**）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 评审（无历史轮次） |
| R1 | 通过（批次 2 叶子评审，2026-11-28） | 63 叶全通过；本叶放行结论与倾向值回填见 §9 对应项（推荐结论留档可人工改判，LEAF-BATCH2-RELEASE 复用口径）；S-5b-ARB-4 共享分发器落定的消费面回填见 §1.2/§1.3/§2 |

---

## 1. 模块定位与边界

### 1.1 单一职责
"编目数据 → 活实体"的**唯一执行者**：从 Level 解码 IR 构建实体与组件（经 ComponentSerializerHooks）、销毁 Level 实体集并批量提交引用结算。理解结构编目，不理解具体组件字段。

### 1.2 明确不做什么
- 不做解码 IR 的产生（S-5b——本叶仅消费 IR 类型，唯一定义点在 S-5b 契约头；并**单向消费 S-5b 的钩子分发共享实现单元**（S-5b-ARB-4 已放行落定——共享单元置于 S-5b 无出边侧，本叶经既有 S-2→S-5b 单向边消费，**禁 S-5b→S-2 反向出边**））；
- 不做 Prefab 专属语义（S-3，本叶导出实例化核心供其复用）；
- 不做事务编排与原子提交时序（S-4——本叶仅被其调用）；
- 不做层级结构算法（S-1，挂接经 S-1）；
- 不做 Level/Prefab 资源类型注册与 loader 钩子（S-6）；
- 不做文本/二进制格式编解码（S-5a）；不理解 IR 之外的任何资源格式；
- 不做主线程同步 IO / 阻塞等待资源 Ready。

### 1.3 依赖边界
- **允许依赖**：模块内 S-1（层级挂接）、S-5b（**IR 类型头 + 钩子分发共享实现单元，单向消费**——S-5b-ARB-4 落定，2026-11-28）；模块级 ECS（World/CommandBuffer/serializer 钩子）、Asset（LoadState 查询、SubmitRefDeltas）、Core（Result/arena）、Math（TransformPayload POD 写入）；
- **禁止依赖**：Renderer/RAHI/Physics/Editor/App 一切符号（含 X08——组件 Payload 一律经 serializer 钩子写入，不感知 RigidBody/Mesh 字段）；事务状态机直调；Level/Prefab 资源类型注册（S-6）；缓存 Entity/组件指针。

---

## 2. 对外公开 API 契约

> 线程标注：全部 [Game]（结构变更经 CommandBuffer，ECS-R04）。
> ABI 档位：InstantiateLevel/DestroyLevel 签名 **v1-frozen**（详设 §2.6）；BuildEntitiesFromIR 为模块内复用面（S-3 消费），**internal**。

```
fn InstantiateLevel(LevelHandle, CommandBuffer&) -> Result<u32>
   // [Game]；返回实例化实体数
   // 前置：Level 资源 state==Ready（未 Ready → Result{0x0008_0001 NotReady}，不阻塞等待）
fn DestroyLevel(LevelHandle, CommandBuffer&) -> u32
   // [Game]；返回销毁实体数
   // 销毁同步点：经 Asset §2.5 SubmitRefDeltas 批量提交本 Level 引用的资源 delta
   //（序列化引用结算——P1-6 协作契约；与销毁命令为同一事务语境，见 §4）

// 模块内复用面（S-3 消费；不列入模块对外聚合头——聚合归属 S-6 登记）：
fn BuildEntitiesFromIR(const LevelIR&, CommandBuffer&) -> Result<u32>
   // [Game]；IR→实体构建核心（S-3 InstantiatePrefab 复用）；IR 类型唯一定义点在 S-5b 契约头
   // 钩子分发经 S-5b 共享分发器（S-5b-ARB-4 落定——与 DeserializeLevel 同一实现单元，
   // 本叶单向消费，禁 S-5b→S-2 反向出边；UE 共享实例化路径同构）
```

- **错误码**：NotReady → 0x0008_0001（`scene_errors.h` 模块级契约头唯一定义点，本叶零私增）；构建中途失败 → InvalidParam（Core 通用段，原因通道具名）；错误码不静默。
- **约束**：签名级契约无实现体；引用结算路径为 Asset §2.5 SubmitRefDeltas **批量**接口（split_L1 §8.2 硬约束，禁逐实体提交）。

---

## 3. 数据模型、所有权、生命周期、指针约束

| 项 | 规则 |
|---|---|
| 所有权 | Level/Prefab 数据归 Asset Record（资源）；实例化后的 Entity 归 ECS World；本叶不持有实体数据（详设 §3 所有权条目） |
| IR 消费 | LevelIR 归调用方 arena（S-5b 契约头类型）；本叶只读消费，不缓存 IR |
| 生命周期 | 实例化产物 = CommandBuffer 待 flush 命令（flush 后实体生效）；Level↔实体集映射为实例化时登记的会话级记录（arena 承载） |
| 指针/引用约束 | 仅 Entity/Asset 句柄（代际悬垂由 ECS/Asset 保证）；禁止缓存 Entity/组件指针；组件写入视图有效期=单实体单组件处理窗内 |
| 引用结算 | 本 Level 引用的资源 Guid 集合随实例化登记，销毁时批量提交——登记数据生命周期 = Level 实体集存续期 |

---

## 4. 关键时序流程

- **初始化**：无独立初始化（依赖 S-1 组件注册完成 + S-5b IR 契约头就绪，由 S-6 Init 编排顺序保证）；
- **实例化时序**：LoadState 查询（NotReady → 立即返回 0x0008_0001，**不阻塞等待**）→ IR 遍历：实体创建命令 → 组件写入（经 ComponentSerializerHooks——分发走 S-5b 共享分发器（S-5b-ARB-4 落定），与 DeserializeLevel 同一实现单元；含 Renderer/Physics 注册组件 Payload——经钩子通用路径，X08 合规）→ 层级挂接（经 S-1，父/根规则）→ 返回实体数；
- **销毁时序**：实体集销毁命令（CommandBuffer）→ 引用 delta 计算（实例化登记的 Guid 集合）→ **Asset §2.5 SubmitRefDeltas 批量提交**（销毁同步点，P1-6 协作契约）→ 返回销毁实体数；
- **异步语义**：本叶无异步编排（S-4 编排轮询 LoadState 后调用本叶；本叶单次调用同步完成命令入队）；
- **模块级销毁**：无自有状态残留（会话记录随 flush 释放）。

---

## 5. 异常失败路径与降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Level 未 Ready 即请求实例化 | Result{0x0008_0001 NotReady}，立即返回不阻塞等待 | 调用方（S-4 编排/编辑器）重试驱动 |
| 构建中途失败（IR 结构非法/钩子错误） | 立即停止追加命令，返回错误码；**已入队命令处置权归调用方**（S-4 编排为同一 flush 原子事务——失败即整体不 flush；编辑器路径经命令缓冲丢弃）；处置语义候选见 §9 | 不静默 |
| 钩子缺失（未注册组件） | 字段跳过 + Warn 计数（与 S-5b 同口径——丢数据显式化） | 面板清单；CI 全注册校验 |
| DestroyLevel 引用 delta 提交失败 | 提交失败不静默（错误通道具名上报）；重试策略候选见 §9 S-2-ARB-2 | refcount 守恒校验兜底（§8） |
| 悬垂实体句柄（IR 引用外部实体） | 代际校验失败 → 该引用置空 + Warn | 不崩溃 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 复杂度 |
|---|---|---|
| InstantiateLevel | O(实体数×组件数)；1 万实体 <5ms（M6 验收，详设 §6） | 线性扫描 + 钩子分发 |
| DestroyLevel | O(实体数) + 批量 delta O(引用数) | — |
| 分配 | 实例化临时经调用方 arena（稳态 0 通用堆分配，MEM-R05）；实体构建入 CommandBuffer 无中间堆实体 | — |
| 热点 | 逐实体组件写入（钩子分发）、层级挂接批处理 | 实例化大关卡的消息风暴由 Asset 侧节流（详设 §6 风险点） |

**压测验收**：1 万实体 InstantiateLevel <5ms 进回归基准；关卡切换 1000 次后 Asset refcount 守恒（SubmitRefDeltas 结算正确性——P1-6 联动）；实例化-销毁对账零残留。

---

## 7. 序列化/持久化规则

- 本叶**不做**格式编解码与版本迁移（S-5a/S-5b）；仅消费 S-5b 契约头的解码 IR；
- 自身无持久化产物；组件 Payload 写入一律经 ComponentSerializerHooks（禁直读组件内部布局——X08/统一禁令）。
- **（本叶无独立序列化职责，仅作为钩子分发消费方参与序列化链路）**

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | InstantiateLevel 实体数/组件写入/层级挂接全量正确性（与 IR 对账）；DestroyLevel 返回数与实体集一致；BuildEntitiesFromIR 被 S-3 复用路径正确 |
| 边界 | 空 IR（0 实体）；单实体 Level；重复 InstantiateLevel 同 Level（多实例共存语义——单活跃 Level 假设下由调用方约束，本叶不设限）；销毁后重复销毁 |
| 异常 | NotReady 即返（0x0008_0001，无阻塞等待断言）；IR 结构非法中途失败 + 已入队命令处置语义；钩子缺失跳过告警计数；引用 delta 提交失败不静默 |
| 并发 | [Game] 单线程口径断言（无并发实例化入口）；DestroyLevel 与 [Any] 查询并发的代际句柄安全 |
| 引用守恒 | 关卡切换 1000 次后 Asset refcount 守恒校验（P1-6 联动）；实例化-销毁往返 delta 对账 |
| 合规 | 编译单元零 Renderer/RAHI/Physics 符号（X08）；serializer 钩子外直读组件布局扫描（扫描登记在 S-6） |

---

## 9. 待权衡候选方案清单

| # | 决策点 | 候选方案 | 联动 |
|---|---|---|---|
| S-2-ARB-1 | 构建中途失败的命令缓冲处置语义 | A=调用方全权（当前口径：S-4 编排原子事务依赖此语义）；B=本叶自动标记本批次可整体丢弃（命令缓冲事务语义扩展，需 ECS 口径） | **跨叶**：S-4（编排原子性强依赖此语义）、ECS（CommandBuffer 事务能力）；落定前维持 A。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（维持调用方全权——S-4 原子事务语义依赖此口径；推荐结论留档，可人工改判） |
| S-2-ARB-2 | DestroyLevel 引用 delta 提交失败的重试策略 | A=调用方重试驱动（错误上抛）；B=本叶内部延迟重试队列（引入状态面） | **跨叶**：Asset §2.5 SubmitRefDeltas 失败语义；S-4 编排（关停路径引用结算完整性）。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（调用方重试驱动——避免引入状态面；推荐结论留档，可人工改判） |
| S-2-ARB-3 | Level↔实体集映射的载体 | A=实例化返回值由调用方（S-4）登记；B=本叶自持会话表 | **跨叶**：S-4 编排依赖 DestroyLevel 可寻址；S-ARB-4（多 Level 并存）立项时随该裁决一并演进，不预设。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（维持调用方登记现状口径；S-ARB-4 立项时随裁决演进——推荐结论留档，可人工改判） |
| — | IR 消费面稳定性 | — | **跨叶联动声明**：S-5b 契约头 IR 演进须联动本叶消费面评审（split_L1 §7 越界提示承接）；本叶不反向约束 IR 结构。**S-5b-ARB-4 落定联动（UE 对标放行 16 单⑬，2026-11-28）**：本叶消费 S-5b 共享钩子分发器（单向消费、禁 S-5b→S-2 反向出边）——IR/分发器演进同样须联动本叶消费面评审；消费面扩展（IR 类型头 + 分发器实现单元）已在 §1.3/§2 回填 |
