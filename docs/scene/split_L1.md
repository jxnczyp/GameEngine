# Scene 模块拆分文档（split_L1）

> 文档版本：v1（2026-11-28，module-splitter 首版产出）
> 输入：`docs/scene_module_detailed_design.md` v1.2（评审 R2 通过；对标闸门已关闭：S-ARB-1~4 挂起、S-ARB-5 已决议=方案 A 记 `Tag=Scene`；§7 RegisterMigrator 口径与 §8 迁移链用例为 asset 侧对齐基准——本文仅消费，不裁剪）
> 冻结落卷（2026-11-29）：本层拆分契约冻结，叶子详设为权威生效版本
> 基准：`docs/ARCHITECTURE.md`、`docs/01_modules_dag.md`（v1.3，模块级边集 `Scene → [ECS, Asset, Core, Math, Profiler]`）、`docs/02_layers_contracts.md` §2.1、`docs/03_constitution.md`（v1.3）、`rules/engine_rules.yaml`（dag_edges / banned_edges / mem_tag_enum 含 Scene 值）、`docs/global_deps.md`
> 输出目录：`docs/scene/`（本文档为该模块拆分根文档）
> 上限规约：叶子模块预估业务 C++ 代码 ≤500 行（ARCHITECTURE.md 规约 4）
> 记法统一：本文所有依赖箭头 **A→B = A 依赖 B**（箭头指向被依赖方，与 01 §3.1 记法一致）

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1 —— Scene = 世界的**组织与持久化**："实体数据的编目员"，理解结构、不理解渲染与物理。天然存在四条低耦合数据/职责轴（非按 UI 面板切分）：
   - **层级结构轴**（§2.1 组织 API 的查询/挂接面 + §3 数据模型）：Hierarchy 邻接链、RootSet、世界变换累积——纯 ECS 组件维护，无资源概念；
   - **实例化轴**（§2.1 实例化/销毁 + §2.3 Prefab）：解码产物 → 实体构建、销毁与引用结算——消费"编目数据"产出"活实体"；
   - **事务编排轴**（§2.2 场景切换事务 + §4.2/§4.3/§4.4 时序）：≤1 个活跃 transition 上下文的状态机与单同步点原子提交——强内聚时序逻辑；
   - **持久化轴**（§2.4 序列化 + §7 迁移器 + Play 快照）：双格式编解码、serializer 钩子分发、迁移器链——Scene 不理解组件字段。
2. **生命周期收口**：§4.1 初始化（组件注册 + Asset 资源类型注册）与 §2.5 观测（SceneStats/错误码段）是全模块的装配/门面层，独立成叶，避免生命周期编排散落到四个业务轴。
3. **仲裁决议对拆分的影响**：
   - S-ARB-5 已决议（方案 A，2026-11-28）：活跃 transition 上下文记 `Tag=Scene`（ARB-D06 MemTag 枚举 v1.1 已增补 Scene 值）→ 上下文唯一归属 transition 叶，**不构成豁免项**；
   - S-ARB-1（Warmup 分块）、S-ARB-2（Prefab 嵌套/覆盖）、S-ARB-3（GetWorldTransform 缓存）、S-ARB-4（多 Level 并存）为挂起决策：拆分面保持可扩展（不预设其结论），落点注记见各叶；
   - 详设 v1.2 头注：场景事件签名（TransitionDone/Failed）v1-evolving 挂 Core C-ARB-5——事件发布归 transition 叶唯一定义点，升档不改拆分面。
4. **粒度务实原则**：全模块预估业务 C++ ≈2050 行，第一层聚合后仅序列化轴 ≈620 行 >500 需下钻，其余各叶 ≤500，为 6（L1）+ 2（L2）结构。

## 2. 子模块总览

| # | 子模块 | 标记 | 预估业务 C++ 行数 | 是否豁免 |
|---|---|---|---|---|
| S-1 | 层级组织（hierarchy） | 【叶子，停止拆分进入精细设计】 | ~280 | 否 |
| S-2 | 实例化（instantiate） | 【叶子，停止拆分进入精细设计】 | ~300 | 否 |
| S-3 | Prefab（prefab） | 【叶子，停止拆分进入精细设计】 | ~220 | 否 |
| S-4 | 场景切换事务（transition） | 【叶子，停止拆分进入精细设计】 | ~400 | 否（S-ARB-5 已决议，非豁免） |
| S-5 | 序列化（serialization） | 【非叶子，继续拆分 → S-5a / S-5b】 | ~620 | 否 |
| S-5a | 编解码器（codec） | 【叶子，停止拆分进入精细设计】 | ~340 | 否 |
| S-5b | 序列化编排/迁移/快照（level_ops） | 【叶子，停止拆分进入精细设计】 | ~280 | 否 |
| S-6 | 模块门面与观测（facade） | 【叶子，停止拆分进入精细设计】 | ~200 | 否 |

合计 ≈2050 行。除 S-5（经 L2 下钻后两叶均 ≤500）外全部满足停止条件。

**模块级契约头（不属于任何叶子私有，唯一定义点声明）**：
- `scene_errors.h`：错误码 Scene 段 `0x0008_xxxx`（0001 NotReady / 0002 TransitionBusy / 0003 MigratorMissing）+ 版本头校验复用 Asset 段 0x0005_0003 的声明——各叶共用，禁止在任何叶子内重复定义或扩展编号（详设 §2.5）；
- Level 解码中间表示（IR：实体表 + 组件块序列）类型唯一定义点归 **S-5b 契约头**（S-2 实例化仅消费，见 §4 依赖图注记）。

## 3. 第一层拆分（L1）

### S-1 层级组织（hierarchy）【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 单一职责 | Transform 层级结构的唯一维护者：Hierarchy 邻接链组件（parent/next/firstChild/depth）、RootSet 根集单例、父子挂接与环检测、世界变换链上累积、悬垂自愈。**只维护层级结构，不做 Transform 数值计算**（矩阵分解/插值归 Math 与消费系统，详设 §1.2） |
| 职责边界 | 做：HierarchyPayload/TransformPayload POD 布局定义（详设 §2.1/§3，v1-frozen）、SetParent（环检测 O(深度)，失败不改任何状态）、depth 级联更新（惰性重算备选挂 S-ARB-3）、GetWorldTransform（O(depth) ≤16，<100ns）、GetRootEntities（span 当帧有效期）、父销毁子树重挂根、悬垂父引用跳过 + DEBUG 告警计数 + 结构自愈；不做：实例化/销毁实体（S-2）、场景事务（S-4）、序列化（S-5）、组件 serializer 钩子注册（钩子归 ECS 注册表，本叶仅提供组件类型与读写辅助） |
| 详设章节映射 | §2.1（TransformPayload/HierarchyPayload 布局、SetParent/GetWorldTransform/GetRootEntities）、§3 数据模型（层级条目 + 禁止持有缓存条目）、§4.1 初始化的组件类型提供侧、§5（SetParent 环行、悬垂 Hierarchy 行）、§6（SetParent/GetWorldTransform 预算行、深链风险点）、§8 层级类测试点全部 |
| 依赖 | 模块内：无（全模块最底层业务叶）；模块级：ECS（World/CommandBuffer/组件注册）、Math（Vec3/Quat/Mat4，POD 类型块拷贝 MEM-R08 口径经 Math 类型定义）、Core（span/arena 语义） |
| 禁止调用清单 | Renderer/RAHI/Physics/Editor/App 一切符号（banned_edges Scene 行 + X08）；Asset 全部符号（本叶无资源概念，Level/Prefab 归 S-2/S-3）；绕过 ComponentSerializerHooks 直读其他模块组件内部布局（详设 §1.3 禁令）；Profiler 符号（本叶无打点需求，统计归 S-6）；持有 Entity 指针/组件指针缓存（仅句柄，§3 禁止持有条目）；深度级联的堆分配（稳态零分配，MEM-R05） |
| 预估业务 C++ 行数 | ≈280（组件定义+注册辅助 ≈70、SetParent+环检测+depth 级联 ≈80、GetWorldTransform ≈50、根集维护/GetRootEntities ≈40、悬垂自愈+告警 ≈40） |
| 豁免标注 | 无。S-ARB-3（GetWorldTransform 缓存策略）若立项，落点在本叶内部（脏标记 vs 实算），不产生新叶子或新跨叶依赖 |
| 标记 | 【叶子，停止拆分进入精细设计】 |

### S-2 实例化（instantiate）【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 单一职责 | "编目数据 → 活实体"的唯一执行者：从 Level 解码 IR 构建实体与组件（经 serializer 钩子）、销毁 Level 实体集并批量提交引用结算。理解结构编目，不理解具体组件字段 |
| 职责边界 | 做：InstantiateLevel（前置检查 state==Ready→NotReady 不阻塞等待；实体构建循环，组件写入经 ComponentSerializerHooks，层级挂接经 S-1）、DestroyLevel（命令缓冲销毁 + 经 Asset §2.5 SubmitRefDeltas 批量提交本 Level 引用 delta——P1-6 协作契约）、实例化返回实体数统计；不做：解码 IR 的产生（S-5b）、Prefab 专属语义（S-3）、事务编排与原子提交时序（S-4，本叶仅被其调用）、层级结构算法（S-1） |
| 详设章节映射 | §2.1（InstantiateLevel/DestroyLevel 签名与前置注释、销毁同步点注释）、§3 数据模型（所有权条目：数据归 Asset Record / Entity 归 ECS World）、§4.3 链路的 InstantiateLevel/销毁引用结算段、§5（NotReady 行）、§6（InstantiateLevel 预算行）、§8（实例化相关用例、引用守恒行） |
| 依赖 | 模块内：S-1（层级挂接）、S-5b（**仅消费解码 IR 类型**，唯一定义点在 S-5b 契约头）；模块级：ECS（World/CommandBuffer/serializer 钩子）、Asset（LoadState 查询、SubmitRefDeltas）、Core（Result/arena）、Math（TransformPayload POD 写入） |
| 禁止调用清单 | Renderer/RAHI/Physics/Editor/App 一切符号（含 X08：组件 Payload 一律经 serializer 钩子写入，不感知 RigidBody/Mesh 字段）；Level/Prefab 资源类型注册与 loader 钩子（归 S-6）；事务状态机（S-4）；文本/二进制格式编解码（S-5a）；理解 IR 之外的任何资源格式；主线程同步 IO / 阻塞等待资源 Ready |
| 预估业务 C++ 行数 | ≈300（IR→实体构建循环 ≈130、serializer 钩子分发写入 ≈60、DestroyLevel+引用结算 ≈80、NotReady/错误分流 ≈30） |
| 豁免标注 | 无 |
| 标记 | 【叶子，停止拆分进入精细设计】 |

### S-3 Prefab（prefab）【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 单一职责 | Prefab 资源形态的实例化与反向生成：扁平实例化（M6 口径）、从实体集创建 Prefab、嵌套深度防护。嵌套实例与覆盖 patch = 07 D5 债务（S-ARB-2），拆分面预留不预设 |
| 职责边界 | 做：InstantiatePrefab（返回根实体，复用 S-2 实例化核心）、CreatePrefabFromEntities（编辑器用，经 S-5b 序列化路径产出 Prefab 数据 + Asset 注册）、嵌套深度 >64 防护（InvalidParam + 递归栈上限，结构性防护）；不做：Level 实例化/销毁（S-2）、Prefab 资源类型注册（S-6）、编解码（S-5a）、迁移器（S-5b） |
| 详设章节映射 | §2.3 全部、§5（Prefab 嵌套超深行）、§8 Prefab 类测试点全部（含 CreatePrefabFromEntities 往返） |
| 依赖 | 模块内：S-2（实例化核心复用）、S-5b（CreatePrefabFromEntities 序列化路径消费）；模块级：ECS（CommandBuffer）、Asset（PrefabHandle）、Core、Math（TransformPayload） |
| 禁止调用清单 | Renderer/RAHI/Physics/Editor/App 一切符号（X08 同 S-2）；覆盖 patch/嵌套实例的提前实现（S-ARB-2 挂起，M6 扁平实现冻结）；反向依赖 S-2 的调用点（依赖单向 S-3→S-2）；资源格式私设 schema（共用 schemaId=0x0003，§7） |
| 预估业务 C++ 行数 | ≈220（InstantiatePrefab ≈80、CreatePrefabFromEntities ≈100、深度防护+资源校验 ≈40） |
| 豁免标注 | 无。S-ARB-2 立项时在叶内扩展，行数若破 500 再评估下钻 |
| 标记 | 【叶子，停止拆分进入精细设计】 |

### S-4 场景切换事务（transition）【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 单一职责 | 场景切换事务的唯一编排者：≤1 个活跃 transition 上下文的状态机（Idle/WaitingAssets/Committing/Done/Failed）、异步等待与每帧轮询、单同步点原子提交（销旧+建新同一 CommandBuffer flush）、失败回滚联动与事件发布 |
| 职责边界 | 做：StartTransition（异步启动立即返回、已有活跃 → TransitionBusy）、GetTransitionState（[Any]）、CancelTransition（仅 WaitingAssets 态可取消）、每帧轮询（WaitingAssets → 检查 LoadState 不阻塞 → Ready → [S1] Committing 单帧完成）、提交编排（旧实体集销毁引用结算经 S-2 DestroyLevel 路径、新 Level 经 S-2 InstantiateLevel——同一 CommandBuffer flush 原子性由编排保证）、失败分流（加载失败保持旧场景不提交 / Committing OOM → ECS §4.3 事务级回滚 → Failed 事件，低频事务不受帧预算约束，最终回滚选型随 E-ARB-2）、TransitionDone/TransitionFailed 事件发布（Core 事件总线，签名 v1-evolving 挂 C-ARB-5，本叶唯一定义点）、Profiler 提交耗时打点；不做：实例化/销毁的具体执行（S-2）、层级算法（S-1）、Warmup 加载本身（Asset 侧，本叶只查状态）、多 Level 并存语义（S-ARB-4 挂起，保持单活跃假设） |
| 详设章节映射 | §2.2 全部、§2.5（SceneStats 的 activeTransitions/lastTransitionCommitMs 数据来源侧）、§3 数据模型（活跃 transition 上下文条目，MemTag=Scene）、§4.2 每帧更新全部、§4.3 切换链路 Scene 侧编排段、§4.4 关停的取消段（编排归 S-6，本叶提供取消能力）、§5（加载失败行、Committing OOM 行）、§6（Committing 预算行、稳态零分配行——状态机零堆分配）、§8 事务类测试点全部（含 1000 次切换零残留、Failed 后重试） |
| 依赖 | 模块内：S-2（销旧/建新执行）；模块级：ECS（CommandBuffer flush / §4.3 事务级回滚）、Asset（LoadState 查询、Warmup 状态观察）、Core（事件总线、Result）、Profiler（提交耗时打点） |
| 禁止调用清单 | Renderer/RAHI/Physics/Editor/App 一切符号（X08：提交中组件写入含 Renderer/Physics 注册组件 Payload，一律经 S-2 的 serializer 钩子路径）；并发第二个事务（TransitionBusy 是唯一合法响应，不排队）；Committing 态取消（仅 WaitingAssets 可取消）；回滚实现自研（复用 ECS §4.3 事务载体，不自建快照机制）；状态机堆分配（零分配口径）；直接调用 S-1/S-3/S-5（编排只经 S-2 执行面） |
| 预估业务 C++ 行数 | ≈400（状态机+上下文 ≈100、Start/Cancel ≈80、每帧轮询+Committing 编排 ≈140、事件+失败分流 ≈50、Profiler 打点 ≈30） |
| 豁免标注 | 无【拆分豁免，待仲裁】项。注：S-ARB-5 已决议（方案 A，2026-11-28）transition 上下文记 `Tag=Scene`（ARB-D06 MemTag 枚举 v1.1），上下文唯一归属本叶——此为已决议口径落位，非豁免；S-ARB-1（Warmup 分块）/S-ARB-4（多 Level 并存）若立项在本叶内演进。Committing 编排与销旧建新存在天然时序耦合，但已收敛到"编排(本叶)/执行(S-2)"单向分层，无需豁免 |
| 标记 | 【叶子，停止拆分进入精细设计】 |

### S-5 序列化（serialization）【非叶子，继续拆分 → S-5a / S-5b】

| 项 | 内容 |
|---|---|
| 职责边界 | 持久化轴聚合面：双格式编解码 + 实体遍历分发 + 版本迁移器链 + Play 快照。预估 ≈620 行 >500，**下钻理由**：编解码（纯格式读写，无实体概念）与编排/迁移/快照（理解实体遍历与事务语义）是清晰的两条数据/职责轴，切开无强耦合（唯二交点是 codec 的 Reader/Writer 接口与 IR 类型，均单向归属 S-5b 契约头） |
| 详设章节映射 | §2.4 全部、§5（版本不匹配行、钩子缺失行、Restore 失败行）、§7 全部、§8 序列化/Play 快照/迁移链测试点 |
| 依赖 | 模块级：ECS、Core、Math（汇总，见 S-5a/S-5b 分列） |
| 预估业务 C++ 行数 | ≈620（S-5a ≈340 + S-5b ≈280） |
| 豁免标注 | 无 |
| 标记 | 【非叶子，继续拆分 → 第二层 S-5a/S-5b】 |

### S-5a 编解码器（codec）【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 单一职责 | 双格式的纯编解码：缩进 JSON 超集文本（.kscene/.kprefab）与 .kbin 二进制的节点读写、资源 Guid 文本引用编解码、Math POD 块拷贝。**不认识实体/组件/关卡语义**，只认节点树与字节块 |
| 职责边界 | 做：FormatKind 双格式读写器（05 §3.2：文本=实体节点+组件键值块+GUID 字符串，Transform 字段名冻结 position/rotation/scale；二进制=预解析表 + trivially copyable 数据段、8B 对齐写出、近零分配加载）、Guid 文本引用往返（ASSET-R01）、Math POD 类型块拷贝（MEM-R08，序列化器内部）、损坏输入（位翻转/结构损坏）显式失败不静默；不做：实体遍历与钩子分发（S-5b）、版本迁移（S-5b，本叶只读写原始版本头字段）、Play 快照（S-5b） |
| 详设章节映射 | §2.4（FormatKind 枚举 + 双格式注释）、§3（对齐条目：序列化块 8B 对齐）、§7（schemaId=0x0003、文本格式规则条目）、§8（双格式往返 diff 为空、Guid 文本引用往返、Math POD 块拷贝位精确、损坏 Level 失败路径） |
| 依赖 | 模块内：无（codec 为序列化轴底层）；模块级：Core（BinaryWriter/BinaryReader/Result）、Math（POD 类型块拷贝） |
| 禁止调用清单 | Renderer/RAHI/Physics/Editor/App 一切符号；ECS/Asset 符号（本叶无实体/资源概念——Guid 仅作文本处理）；理解组件字段语义（一切字段为不透明键值/字节块）；版本迁移逻辑；格式 schema 自行演进（字段只增不改位宽、废弃字段保留编号的执行归 S-5b 迁移链） |
| 预估业务 C++ 行数 | ≈340（文本 writer/parser ≈170、二进制 reader/writer ≈120、Guid 引用 + POD 块拷贝 + 对齐 ≈50） |
| 豁免标注 | 无 |
| 标记 | 【叶子，停止拆分进入精细设计】 |

### S-5b 序列化编排/迁移/快照（level_ops）【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 单一职责 | 序列化的实体级编排者：SerializeLevel/DeserializeLevel 实体遍历与 ComponentSerializerHooks 分发、迁移器注册表与链式迁移执行、解码 IR 唯一定义点、Play 快照（SnapshotWorld/RestoreWorld）事务载体 |
| 职责边界 | 做：SerializeLevel/DeserializeLevel（逐实体逐组件经钩子读写，钩子缺失 → 字段跳过 + Warn 计数——丢数据显式化；资源引用一律 Guid 文本）、迁移器注册表（RegisterMigrator [Game] 初始化期，Scene 自有、进程级存续——§4.4 关停后保留）与加载时链式迁移自动执行（链缺失/中断 → MigratorMissing；v1→vN 主版本升级规则执行者，§7）、解码 IR 类型唯一定义点（供 S-2 消费）、SnapshotWorld（span<ComponentId> serializableSet）/RestoreWorld（物理与渲染态不快照；Restore 走单 CommandBuffer flush 原子事务，复用 ECS §4.3 事务级回滚载体，失败回滚至播放前状态 + 快照保留可重试）；不做：文本/二进制字节级编解码（S-5a）、实例化执行（S-2）、事务状态机（S-4）、迁移器注册表之外的序列化注册表（组件 serializer 钩子归 ECS 注册表，详设 §4.1 口径） |
| 详设章节映射 | §2.4（Serialize/Deserialize/Snapshot/Restore 四 API）、§3（禁止持有缓存条目的序列化侧落实）、§4.1（钩子归属口径的登记侧）、§4.4（迁移器注册表保留条目）、§5（版本不匹配行、钩子缺失行、Restore 失败行）、§6（序列化往返预算行）、§7 全部（schemaId/版本兼容/RegisterMigrator/Play 快照非持久化）、§8（版本迁移链 v1→v3、未注册组件跳过告警、快照还原全等、RestoreWorld OOM 注入回滚——P1-5 用例、迁移链闭合 CI 侧用例为 asset 对齐基准的 Scene 消费面） |
| 依赖 | 模块内：S-5a（Reader/Writer 接口，单向）；模块级：ECS（World 遍历/CommandBuffer/serializer 钩子/§4.3 事务回滚）、Core（Result/arena——序列化经调用方 arena，MEM-R05）、Math（POD 块拷贝口径引用） |
| 禁止调用清单 | Renderer/RAHI/Physics/Editor/App 一切符号（X08：物理/渲染组件仅经钩子通用读写，"物理与渲染态不快照"以 serializableSet 声明实现，不特判模块）；Asset 全部符号（版本头校验复用 Asset 错误码 0x0005_0003 为错误码复用，不产生 Asset 调用依赖）；跳过钩子直读组件布局；Play 快照跨版本兼容承诺（非持久化产物，§7）；RestoreWorld 多 CommandBuffer 分步提交（原子事务唯一路径）；迁移器注册表外挂第二个注册表 |
| 预估业务 C++ 行数 | ≈280（实体遍历+钩子分发 ≈110、迁移器注册表+链执行 ≈90、Snapshot/Restore ≈80） |
| 豁免标注 | 无 |
| 标记 | 【叶子，停止拆分进入精细设计】 |

### S-6 模块门面与观测（facade）【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 单一职责 | Scene 模块生命周期与对外门面：Init/Shutdown 编排（组件注册 + Asset 资源类型注册）、SceneStats 观测聚合、错误码段与公共 API 聚合头、App 只读查询面的声明与收窄。不含任何业务时序 |
| 职责边界 | 做：Init（注册 Hierarchy/RootSet 组件——钩子归 ECS 注册表口径；向 Asset 注册 "Level"/"Prefab" 资源类型，loader=文本/二进制反序列化钩子桥接 S-5b、gpuAssembler=空实现、evictor=释放反序列化块、memoryBudgetShare=0.0 CPU-only blob 不入 GPU 账本【口径需 Asset 侧确认可表达，随 A-ARB-2/6 联动确认】；预算 <10ms）、Shutdown（停产帧编排：取消活跃 transition → 全 Level 销毁 flush → 各 Level 引用结算 SubmitRefDeltas；迁移器注册表保留）、QuerySceneStats（entityCount/hierarchyDepthMax 数据聚合自 S-1/S-4）、错误码段 `0x0008_xxxx` 契约头维护（唯一定义点见 §2）、公共 API 聚合头与 **App 只读查询面声明 = {GetTransitionState, QuerySceneStats}**（APP-4 依赖面，02 层契约 + App split_L1 v1.2 APP4-T4 口径）；不做：每帧轮询（S-4）、组件序列化钩子注册表（归 ECS）、业务逻辑、任何资源加载执行 |
| 详设章节映射 | §2.5 全部（SceneStats/QuerySceneStats/错误码子表）、§2.6 ABI 稳定性总表（模块级登记）、§4.1 初始化全部、§4.4 关停编排段、§6（Scene 常驻 ≤4MB 预算、MemTag=Scene 汇总口径）、§8（合规行：编译单元零 Renderer/RAHI/Physics 符号、serializer 钩子外直读扫描——扫描口径在本叶登记） |
| 依赖 | 模块内：S-1（组件类型聚合）、S-4（取消能力、transition 统计）、S-5b（loader 钩子桥接）；模块级：ECS（组件注册）、Asset（资源类型注册）、Core（Result/事件总线头）、Profiler（统计打点读取） |
| 禁止调用清单 | Renderer/RAHI/Physics/Editor/App 一切符号（X08/合规扫描口径）；S-2/S-3/S-5a 直调（门面只触 S-1/S-4/S-5b 桥接面）；向 App 外泄变更/写入通道（StartTransition/CancelTransition/Instantiate/Destroy/Serialize 一切写通道**不得**列入 App 依赖面声明——App 只读查询面约束，变更通道属 Game 插件 [Game] 面）；错误码私增编号（扩展走 §2.5 表 + ARB）；Init 期做业务数据操作 |
| 预估业务 C++ 行数 | ≈200（Init/Shutdown 编排 ≈80、Asset 资源类型注册桥接 ≈50、SceneStats 聚合 ≈40、只读查询面+错误码/ABI 登记 ≈30） |
| 豁免标注 | 无 |
| 标记 | 【叶子，停止拆分进入精细设计】 |

## 4. 模块内依赖子图（无环声明）

```
S-1 hierarchy（层级组织；模块内零依赖，业务轴最底层）
   ↑
S-2 instantiate（实例化；另消费 S-5b 的解码 IR 类型——仅类型头，单向）
   ↑
S-3 prefab（Prefab；另直连 S-5b 消费序列化路径）
   ↑
S-4 transition（场景切换事务；编排只经 S-2 执行面）

S-5a codec（双格式编解码；模块内零依赖，持久化轴最底层）
   ↑
S-5b level_ops（编排/迁移/快照；IR 唯一定义点）
   ↑（桥接：loader 钩子、统计聚合、组件类型聚合）
S-6 facade（门面/观测/生命周期；触 S-1 / S-4 / S-5b）
```

- 拓扑序：**S-5a → S-5b → {S-1 → S-2 → S-3} → S-4 → S-6**，全部单向，无环；S-3 对 S-5b 的直连与 S-2→S-5b 的 IR 消费同为指向上游的冗余边，不产生环（S-5b 无任何向下游的出边）；
- 模块级出边不变：Scene → [ECS, Asset, Core, Math, Profiler]（01 §3.1 v1.3 / engine_rules.yaml dag_edges Scene 行逐字一致），拆分不新增任何跨模块边；banned_edges Scene 行（→ Renderer/RAHI/Physics/Editor/App）与 X08（→Physics API，Payload 经 serializer 例外）在各叶禁止清单逐叶落实；
- 共享类型收敛：错误码段 → `scene_errors.h`（模块级契约头）；解码 IR → S-5b 契约头（S-2 仅消费）；TransformPayload/HierarchyPayload 布局 → S-1（v1-frozen 唯一定义点）。文件级 include 无环。

## 5. 各叶子禁止调用清单（统一 + 特化）

**统一禁令（全部叶子）**：
- Renderer/RAHI/Physics/Editor/App 一切符号（banned_edges Scene 行；X08：Scene 调 Physics API 禁止，Payload 仅经 ComponentSerializerHooks 通用序列化）；
- 绕过 ComponentSerializerHooks 直读/直写其他模块组件内部布局（详设 §1.3）；
- 缓存 Entity 指针/组件指针（仅句柄，代际悬垂由 ECS 保证，详设 §3）；
- 稳态路径通用堆分配（MEM-R05/X11：序列化经调用方 arena、transition 状态机零堆分配）；
- MemTag 误用：活跃 transition 上下文唯一合法标签 = `Tag=Scene`（S-ARB-5 已决议，mem_tag_enum v1.1 已含 Scene 值）；其余临时缓冲按全局 MemTag 规则。

**特化补充**：
- S-1：禁 Asset/Profiler 符号；禁 Transform 数值计算依赖引入（矩阵分解/插值归 Math/消费系统）；
- S-2/S-3：禁事务状态机直调（编排归 S-4）；S-3 禁反向依赖 S-2（依赖单向 S-3→S-2）；
- S-4：禁并发第二事务、禁 Committing 态取消、禁自研回滚（复用 ECS §4.3 载体）、禁直调 S-1/S-3/S-5a/S-5b；
- S-5a：禁 ECS/Asset 符号、禁理解组件字段语义、禁版本迁移逻辑；
- S-5b：禁第二序列化/迁移注册表（迁移器注册表 Scene 自有唯一，serializer 钩子归 ECS 注册表）；RestoreWorld 禁多步提交；
- S-6：禁向 App 外泄写通道（只读查询面 = {GetTransitionState, QuerySceneStats} 唯一声明口径）；禁错误码私增编号。

## 6. 汇总：叶子清单

| # | 叶子 | 预估业务 C++ 行数 | 豁免 |
|---|---|---|---|
| S-1 | hierarchy（层级组织） | ≈280 | 否 |
| S-2 | instantiate（实例化） | ≈300 | 否 |
| S-3 | prefab（Prefab） | ≈220 | 否 |
| S-4 | transition（场景切换事务） | ≈400 | 否 |
| S-5a | codec（双格式编解码） | ≈340 | 否 |
| S-5b | level_ops（序列化编排/迁移/快照） | ≈280 | 否 |
| S-6 | facade（模块门面与观测） | ≈200 | 否 |

全模块合计 ≈2050 行。对账：§2 总览（S-5 ≈620 = 340+280）与 §3 各叶明细、本表一致。全部叶子 ≤500 行，无【拆分豁免，待仲裁】项，无需收口 Agent 介入。

## 7. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 叶子预估行数 ≤500 | ✅ 280 / 300 / 220 / 400 / 340 / 280 / 200（S-5 经 L2 下钻后均达标） |
| 是否需要 split_L2 独立文档 | ❌ 不需要（唯一 >500 项 S-5 已在本文档内下钻为 S-5a/S-5b，对齐 math split_L1 先例） |
| 循环依赖 | ✅ 无：层内边集 = {S-2→S-1, S-2→S-5b(仅 IR 类型头), S-3→S-2, S-3→S-5b, S-4→S-2, S-5b→S-5a, S-6→S-1, S-6→S-4, S-6→S-5b}，全部单向；共享类型唯一定义点收敛（scene_errors.h 模块级 / IR 归 S-5b / Payload 布局归 S-1），无文件级 include 环 |
| 模块级 DAG 一致性 | ✅ 拆分未新增/削减跨模块边：Scene → [ECS, Asset, Core, Math, Profiler]（engine_rules.yaml dag_edges 逐字一致）；banned_edges Scene 行与 X08 在统一禁令逐叶落实 |
| 豁免项 | 无【拆分豁免，待仲裁】标记 |
| 仲裁决议落实 | S-ARB-5 已决议 → transition 上下文唯一归属 S-4 且 Tag=Scene，作废弃口径（Tag=Temp）未引入；S-ARB-1/2/3/4 → 各叶注记落点不预设结论；事件签名 v1-evolving 挂 C-ARB-5 → 归 S-4 唯一定义点 |
| App 只读查询面约束落实 | ✅ S-6 声明只读查询面 = {GetTransitionState, QuerySceneStats}（APP-4 依赖面）；全部变更/写入通道列入 S-6 禁止外泄清单 |
| 详设文档改动 | 未修改 |
| API/时序/代码 | 未设计（仅职责边界、禁止清单与定义点归属，符合约束） |
| 越界风险点提示 | S-4（≈400）为最大叶：精细设计若超 500，裁剪方向优先为"失败分流表外置为数据表"（届时再评估，非本层决策）；S-5b 的 IR 类型若在精细设计中膨胀出行为语义，需回本层重新评审 S-2↔S-5b 边界 |

## 8. 移交说明

1. 本文档提交 **engine-architecture-guardian** 校验：模块内依赖子图无环（§4 拓扑序）、粒度合理性（§6 全部 ≤500）、模块级出边与 DAG/banned_edges 一致性、共享类型定义点唯一性。
2. Guardian 通过后，7 个叶子进入 **module-designer** 精细设计（API 签名/时序/代码不属于本文档范围）。须落入精细设计的硬约束提示：S-1 冻结布局表（§2.1）不得跨叶复述；S-2 销毁引用结算经 Asset §2.5 SubmitRefDeltas 批量路径；S-4 状态机零堆分配 + 事件签名 v1-evolving；S-5b Play 快照原子事务载体复用 ECS §4.3；S-6 CPU-only blob 不入 GPU 账本口径随 A-ARB-2/6 联动确认；合规扫描口径（零 Renderer/RAHI/Physics 符号）在 S-6 登记。
3. §7 RegisterMigrator 口径与 §8 迁移链用例为 asset 侧对齐基准：S-5b 为 Scene 侧唯一对齐消费点，asset 侧拆分不得另设迁移器注册表。
