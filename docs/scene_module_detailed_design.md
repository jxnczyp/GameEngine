# Scene 模块详细设计

> 文档版本：v1.2（2026-11-28，回填 A-ARB-5 决议）　评审状态：**通过**（架构收口官 R2 判定"两处修正后即可通过"，修正已落实，2026-11-27）
> 【叶子层冻结落卷 2026-11-29】7 叶全部冻结，模块进入拆分后冻结态
> 上位文档：[03 宪法](03_constitution.md) · [05 资源/场景/ECS](05_asset_scene_ecs.md) §1/§3 · [01 模块DAG](01_modules_dag.md)
> 公共类型引用：Handle/Result/Guid/BinaryWriter/FrameArena（[Core](core_module_detailed_design.md)）；Entity/World/CommandBuffer/ComponentSerializerHooks（[ECS](ecs_module_detailed_design.md)）；Level/Prefab 资源形态（[Asset](asset_module_detailed_design.md)）；Math POD 类型（[Math](math_module_detailed_design.md)）。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | 不通过 | P1×6 + P2×8（错误码子表缺失 / 回滚表述越权 / Committing 预算口径 / 事件 ABI 档位 / RestoreWorld 事务载体 / 引用结算契约缺口） |
| R2 | **通过**（B-1/B-2 修后确认） | P1/P2 全部落实；残余 B-1（头注事件 ABI 档位矛盾）、B-2（§4.3 引用结算漏标）已修；审计备注：E-ARB-2 落定时 ECS §6 同步登记 Scene 尖峰豁免口径（非阻塞） |

---

## 1. 模块定位与边界

### 1.1 单一职责
世界的**组织与持久化**：Level（关卡）实体容器、Transform 层级、序列化格式与版本迁移、Prefab 实例化、场景事务切换。Scene 是"实体数据的编目员"——理解结构，不理解渲染与物理。

### 1.2 明确不做什么（边界裁剪）
- 不依赖 Renderer/RAHI（ARB-D04 已决）：渲染组件由 Renderer 注册，Scene 仅经 ComponentSerializerHooks 通用序列化；
- 不调用 Physics API（X08）物理组件由 Physics 模块注册，Scene 只序列化其 Payload；
- 不做 Transform 数值计算（矩阵分解/插值归 Math 与消费系统；Scene 只维护层级结构）；
- 不做运行时流式加载（永久非目标，00 §2；Warmup 预热分块扩展挂 S-ARB-1）；
- 不做 Undo/Redo（编辑器职责，Editor 详设处理）。

### 1.3 依赖上下（对照 DAG）
- **本模块依赖**：ECS、Asset、Core、Math（`Scene → [ECS, Asset, Core, Math]`）；
- **允许依赖本模块**：Editor、App；
- **禁止的跨模块调用**：Scene 调用 Renderer/RAHI/Physics/Editor/App（banned_edges Scene 行；Scene→Physics 禁令详见 02 §5 X08 的 Payload 例外）；不得绕过 ComponentSerializerHooks 直读其他模块组件的内部布局。

---

## 2. 对外 API 契约

> 线程标注：全部生命周期/序列化 API [Game]（结构变更经 CommandBuffer，ECS-R04）；查询 [Any]。
> ABI 档位：LevelHandle/PrefabHandle **v1-frozen**；场景事件签名 v1-evolving（挂起冻结，随 Core C-ARB-5）；序列化格式 schema v1-evolving（版本化演进）。

### 2.1 关卡与实体组织（v1-frozen）

```
type LevelHandle = Asset 句柄（资源类型 "Level"）
type TransformPayload { Vec3 position; Quat rotation; Vec3 scale }    // POD；布局=12B Vec3 + 4B pad +
                                                                       // 16B Quat + 12B Vec3 = 44B→pad 48B，
                                                                       // align 16（Quat 对齐，Math §2.1）；
                                                                       // Math 类型块拷贝（MEM-R08）
type HierarchyPayload { Entity parent; Entity next; Entity firstChild; u32 depth }  // 邻接链结构；
                                                                       // 3×8B 句柄 + 4B depth = 28B→pad 32B，align 4
   // 层级以 ECS 组件存储（Scene 注册 Hierarchy 组件），非独立场景图——查询/遍历经 ECS

fn InstantiateLevel(LevelHandle, CommandBuffer&) -> Result<u32>       // [Game]；返回实例化实体数
   // 前置：Level 资源 state==Ready（未 Ready → Result{0x0008_0001 NotReady}，不阻塞等待）
fn DestroyLevel(LevelHandle, CommandBuffer&) -> u32                   // [Game]；返回销毁实体数
   // 销毁同步点：经 Asset §2.5 SubmitRefDeltas 批量提交本 Level 引用的资源 delta
   // （序列化引用结算——P1-6 协作契约）
fn SetParent(Entity child, Entity parent, CommandBuffer&) -> ErrorCode  // [Game]；环检测（父链闭环
                                                                         // → 返回 InvalidParam，O(深度)）
fn GetWorldTransform(Entity) -> Mat4                                  // [Any 只读]；O(depth) 链上累积
fn GetRootEntities() -> span<const Entity>                            // [Any]；span 有效期=当帧
                                                                      //（调用方 arena 语义）
```

### 2.2 场景切换事务（v1-frozen；ECS §4.3 配合）

```
type SceneTransitionDesc {
  outLevel: Guid;                      // 新关卡（Warmup 预热建议先行）
  spawnPoint: string_view?             // 出生点标记名（可选）
}
fn StartTransition(SceneTransitionDesc) -> ErrorCode      // [Game]；异步编排启动，立即返回；
                                                          //  已有活跃事务 → 0x0008_0002 TransitionBusy
fn GetTransitionState() -> TransitionState               // [Any]；{Idle, WaitingAssets, Committing, Done, Failed}
fn CancelTransition() -> ErrorCode                       // [Game]；仅 WaitingAssets 态可取消
事件：TransitionDone(新 Level GUID) / TransitionFailed(reason) → Core 事件总线
时序（05 §4）：新 Level Ready → 单同步点原子提交（销毁旧实体集+实例化新实体，同一 CommandBuffer
  flush；失败 → **ECS §4.3 事务级回滚（受影响 archetype 快照，低频事务不受帧预算约束）**，
  最终回滚选型随 E-ARB-2 裁决）→ 保持旧场景 → TransitionDone 事件
等待点：Game 主循环每帧轮询状态（不阻塞等待）；Committing 单帧完成（预算见 §6——小关卡 <2ms，
  大关卡为单帧尖峰 <5ms）
```

### 2.3 Prefab（v1-frozen 实例化语义 / 嵌套覆盖 evolving）

```
type PrefabHandle = Asset 句柄（资源类型 "Prefab"）
fn InstantiatePrefab(PrefabHandle, TransformPayload, CommandBuffer&) -> Entity   // [Game]
   // 返回根实体；扁平实现（M6；嵌套实例与覆盖 patch = 07 D5 债务，S-ARB-2）
fn CreatePrefabFromEntities(span<Entity>, CommandBuffer&) -> Result<PrefabHandle>  // [Game]；编辑器用
```

### 2.4 序列化（v1-frozen API / 格式 schema evolving）

```
fn SerializeLevel(Entity rootScope, BinaryWriter&, FormatKind) -> Result<void>   // [Game]
fn DeserializeLevel(BinaryReader&, CommandBuffer&) -> Result<u32>                // [Game]
enum FormatKind { TextDebug(.kscene/.kprefab), BinaryRuntime(.kbin) }             // 05 §3.2 双格式
   // 全部经 ComponentSerializerHooks 逐组件读写（Scene 不理解组件字段，ECS §7 契约）；
   // 资源引用一律 Guid 文本（ASSET-R01）；Math POD 经块拷贝（序列化器内部，MEM-R08）
Play-In-Editor 快照：
fn SnapshotWorld(span<ComponentId> serializableSet, BinaryWriter&) -> Result<void>   // [Game]
fn RestoreWorld(BinaryReader&) -> Result<void>                                        // [Game]
   // 物理与渲染态不快照（重建），05 §3.2 契约。
   // Restore 走单 CommandBuffer flush 原子事务（复用 ECS §4.3 事务级回滚载体）：
   // 失败 = 事务回滚至播放前状态 + 快照保留可重试（结构变更经命令队列，ECS-R04 合规）
```

### 2.5 观测与错误码 — v1-evolving

```
type SceneStats { u64 entityCount; u32 hierarchyDepthMax; u32 activeTransitions;
                  u64 lastTransitionCommitMs }
fn QuerySceneStats() -> SceneStats                       // [Any]

错误码 0x0008_xxxx Scene 段子表（InvalidParam 等通用错误复用 Core 通用段 0x0001）：
  0001 NotReady（Level/Prefab 资源未 Ready 即请求实例化）
  0002 TransitionBusy（已有活跃场景事务）
  0003 MigratorMissing（迁移器链缺失/中断）
版本头校验失败复用 Asset 段 0x0005_0003 VersionMismatch（.kbin 与运行时资源格式同源——复用声明）
```

### 2.6 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| LevelHandle/PrefabHandle/TransformPayload 布局/HierarchyPayload 布局/场景切换状态机/序列化 API 签名/Play 快照语义 | **v1-frozen**（场景事件 TransitionDone/Failed 签名 = v1-evolving **挂起冻结**，随 Core C-ARB-5 升档后升 v1-frozen） |
| Prefab 嵌套覆盖、SceneStats 字段、序列化 schema 内容 | v1-evolving |
| 邻接链遍历优化、迁移器实现、Warmup 分块策略 | internal |

---

## 3. 数据模型

- **层级**：Hierarchy 组件（邻接链：parent/next/firstChild/depth，28B→pad 32B）——O(1) 兄弟遍历、O(depth) 世界变换累积；根集 = RootSet 挂 ECS 伪实体的单例组件；
- **所有权**：Level/Prefab 数据归 Asset Record（资源）；实例化后的 Entity 归 ECS World；HierarchyPayload 为值组件；Scene 模块自身仅持有：活跃 transition 上下文（≤1 个；MemTag 归属 = **S-ARB-5 已决议（方案 A，2026-11-28，与 R-ARB-6 一揽子）**——记 `Tag=Scene`（ARB-D06 已修订 MemTag 枚举 v1-frozen → v1.1，增补 Scene 值）；原"按 Tag=Temp 临时口径统计"作废）；
- **禁止持有**：Scene 层缓存 Entity 指针/组件指针（仅 Entity 句柄，悬垂由 ECS 代际保证）；对 Renderer/Physics 组件字段的直接布局依赖（一切经 serializer 钩子）；
- 对齐：TransformPayload 对齐 16（Quat 对齐要求），序列化块按 8B 对齐写出。

---

## 4. 关键流程时序

### 4.1 初始化

```
App（装配）→ Scene::Init(SceneConfig{})
  ├─ 注册 Hierarchy/RootSet 组件（ComponentSerializerHooks 提供——钩子归 ECS 组件注册表，Scene 无独立 serializer 注册表；迁移器注册表归 Scene 自有）
  ├─ 向 Asset 注册 "Level"/"Prefab" 资源类型（loader=文本/二进制反序列化钩子 [IO]；
  │   gpuAssembler=空实现、evictor=释放反序列化块、memoryBudgetShare=0.0——CPU-only blob
  │   不入 GPU 账本【该口径需 Asset 侧确认可表达，随 A-ARB-2/6 联动确认】）
  └─ 返回 Result<void>；预算 <10ms
```

### 4.2 每帧更新

```
[Game] 轮询活跃 transition：WaitingAssets → 检查 Level LoadState（不阻塞）
  → Ready → [同步点 S1] Committing：单 CommandBuffer（销旧+建新）→ Execute → Done 事件
无 transition 时零开销（<1µs/帧）
```

### 4.3 关卡切换完整链路（05 §4 全景的 Scene 侧）

```
Game: StartTransition({outLevel})
  → Warmup(outLevel)（Asset 低优先级加载，依赖纹理/网格拓扑加载）
  → LoadState==Ready → [S1] Execute 原子切换：旧实体集销毁的引用结算经 Asset §2.5
     SubmitRefDeltas 批量提交（B-2 闭合）；失败 → ECS §4.3 事务级回滚 → Failed 事件
  → InstantiateLevel 写入组件（含 Renderer/Physics 注册的组件 Payload——经 serializer）
  → Physics 监听结构同步点创建 Jolt 体；Renderer 下一帧提取自动纳入
等待点：仅轮询；Committing 单帧完成
```

### 4.4 关停

```
停产帧 → 取消活跃 transition（WaitingAssets 可取消；Committing 完成后终止）
→ 全部 Level 实体 Destroy（命令缓冲 flush）+ 各 Level 引用结算经 Asset §2.5 SubmitRefDeltas
→ 迁移器注册表保留（Scene 自有，进程级）；组件 serializer 钩子归 ECS 注册表（随 ECS 存续）
```

---

## 5. 异常与失败路径

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 新 Level 加载失败 | TransitionFailed 事件，保持旧场景（事务不提交） | 玩家留在当前关卡；面板记录原因链 |
| Committing 中 OOM | ECS §4.3 事务级回滚（archetype 快照；选型随 E-ARB-2）→ Failed，World 保持旧场景一致态 | 下一帧可重试；连续失败 → Fatal 决策 |
| Level 资源版本不匹配 | DeserializeLevel → 迁移器链缺失/失败 = 0x0008_0003 MigratorMissing → 提示编辑器重存（开发期）；迁移链完整时该路径不可达（CI 校验迁移链闭合） | — |
| 序列化钩子缺失（未注册组件） | 字段跳过 + Warn 计数（不失败）——**丢数据显式化** | 面板列出未序列化组件清单；发布前 CI 校验全注册 |
| SetParent 环 | Result InvalidParam（不修改任何状态） | — |
| Prefab 嵌套超深（>64） | Result InvalidParam + 告警 | 结构性防护（递归栈上限） |
| Play 快照 Restore 失败 | Result + 完整告警 | 编辑器保持播放前状态（快照未释放，可重试） |
| 悬垂实体引用（Hierarchy 内父已死） | 遍历时跳过 + DEBUG 告警计数；结构自愈（重挂到根） | 不崩溃（代际句柄保证） |

---

## 6. 性能预算与约束

| 项 | 预算 | 复杂度 |
|---|---|---|
| InstantiateLevel | O(实体数×组件数) | 1 万实体 <5ms（M6 验收） |
| 序列化往返 | O(实体数) | 1 万实体保存+加载 <20ms |
| SetParent | 指针重挂 O(1)；depth 级联更新 O(子树)（惰性重算为备选，S-ARB-3 联动） | <10µs 常见（浅子树） |
| GetWorldTransform | O(depth) ≤ O(16) | <100ns |
| Committing（事务提交） | 小关卡（≤1000 结构变更）<2ms（ECS §6 口径）；大关卡（1 万实体）单帧尖峰 <5ms——超出 ECS 软目标属**低频事务尖峰**（豁免依据 05 §4 关卡切换事务语义，非稳态路径），依赖 ECS 批量同型迁移摊还（ECS §6 前提） | ECS §6 / 05 §4 |
| Scene 常驻 | ≤4MB（transition 上下文+根集+序列化临时） | MemTag=Scene（S-ARB-5 已决议方案 A，2026-11-28，与 R-ARB-6 一揽子；F-2 关闭） |
| 稳态 0 分配（MEM-R05 闭环） | 序列化经调用方 arena；transition 状态机零堆分配 | — |

**热点函数**：GetWorldTransform（渲染/物理高频）、层级遍历。**性能风险点**：深链层级（>32）的世界变换累积——GetWorldTransform 结果缓存挂 S-ARB-3；实例化大关卡的消息风暴（Asset 侧已节流）。

**压测验收**（M6）：1 万实体往返 diff 为空；事务切换 1000 次零残留；Play 快照还原对比全等；深层级（64）性能无爆炸。

---

## 7. 序列化/持久化规则

- **schemaId=0x0003**（Core §7 登记表）：.kscene/.kprefab 文本 + .kbin 二进制共用 schema 与版本号（05 §3.2）；
- 版本兼容：**字段只增不改位宽；废弃字段保留编号；主版本升级 = 迁移器链 v1→vN**（Scene 是迁移器策略的标准执行者；A-ARB-5 已决议（2026-11-28）方案 B：Asset 同样遵守 Core §7 统一迁移器规则，无"可再生格式豁免"例外）；
- 文本格式：缩进 JSON 超集——实体=节点、组件=键值块、资源=GUID 字符串、Transform 字段名冻结（position/rotation/scale）；
- 迁移器注册：`RegisterMigrator(schemaId, fromVer, toVer, fn)`（[Game] 初始化期）；加载时自动执行链式迁移；
- Play 快照非持久化产物（内存 BinaryWriter），不承诺跨版本兼容。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 层级 | SetParent 环检测；父销毁子树重挂根；GetWorldTransform 深链正确性（64 层 golden）；兄弟遍历序稳定 |
| 事务 | WaitingAssets 取消；加载失败保持旧场景；Committing OOM 回滚；1000 次切换零残留；Failed 后重试 |
| Prefab | 扁平实例化正确性；嵌套深度上限；CreatePrefabFromEntities 往返 |
| 序列化 | 双格式往返 diff 为空；版本迁移链（v1→v3 合成用例）；未注册组件跳过告警；Guid 文本引用往返；Math POD 块拷贝位精确 |
| Play 快照 | 快照→修改→还原全等；非序列化组件（Physics 体力值）不还原的声明验证 |
| 异常 | 悬垂 Hierarchy 自愈；损坏 Level（位翻转）失败路径；spawnPoint 缺失降级 |
| 性能 | §6 压测项进回归基准 |
| 引用守恒 | 关卡切换 1000 次后 Asset refcount 守恒校验（SubmitRefDeltas 结算正确性——P1-6 联动） |
| Play 还原失败 | RestoreWorld 中途 OOM 注入 → 事务回滚至播放前状态（P1-5 用例） |
| 合规 | Scene 编译单元零 Renderer/RAHI/Physics 符号（X08/banned_edges）；serializer 钩子外直读组件布局扫描 |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| S-ARB-1 | Warmup 分块预热（大关卡先就绪先激活） | 05 §3.2 / C8 | 切换事务保持原子；分块激活语义需定义"部分关卡态" |
| S-ARB-2 | Prefab 嵌套实例与覆盖 patch（07 D5 债务还款方案） | 07 D5 | M6 扁平实现后按需求立项 |
| S-ARB-3 | GetWorldTransform 缓存策略（脏标记 vs O(depth) 实算） | 新增 | 层级静态场景缓存收益大；动态场景失效成本高 |
| S-ARB-4 | 多 Level 并存（当前单活跃 Level 假设）是否进 v1 | 新增 | 影响事务模型；建议保持单活跃 + 子区段预留 |
| S-ARB-5 | Scene 的 MemTag 归属（总评审 F-2 勘误）：A=ARB-D06 增补 MemTag=Scene 枚举值 vs B=复用现有 Tag（与 R-ARB-6 合并为 MemTag 归属一揽子裁决） | 总评审 / MEM-R01 | ✅ **已决议（2026-11-28）方案 A**（与 R-ARB-6 一揽子）：transition 上下文记 Tag=Scene，ARB-D06 已修订枚举（v1-frozen → v1.1）；方案 B 否决，Tag=Temp 临时口径作废；M6 前置关闭 |
