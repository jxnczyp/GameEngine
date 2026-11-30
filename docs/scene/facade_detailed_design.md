# Scene 叶子详设：S-6 模块门面与观测（facade）

> 文档版本：v1.1（2026-11-28，module-designer 首版产出；v1.1 = 批次 2 叶子评审 UE 对标放行项回填——S-6-ARB-2 落定方案 B）　评审状态：**评审通过（批次 2 叶子评审，2026-11-28）**（叶子精细设计闸门）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 上位文档：`docs/scene_module_detailed_design.md` v1.2 §2.5 全部（SceneStats/QuerySceneStats/错误码子表）、§2.6（ABI 稳定性总表模块级登记）、§4.1（初始化全部）、§4.4（关停编排段）、§6（常驻 ≤4MB、MemTag=Scene 汇总口径）、§8（合规行）
> 拆分文档：`docs/scene/split_L1.md` §3 S-6 行（**App 只读查询面唯一声明口径**）、§4 依赖子图（拓扑序第 7 位，触 S-1/S-4/S-5b）、§5 特化禁令（禁外泄写通道/禁错误码私增）
> 叶子标记：S-6【叶子，停止拆分】· 预估业务 C++ ≈200 行（**≤500 达标**）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 评审（无历史轮次） |
| R1 | 通过（批次 2 叶子评审，2026-11-28） | 63 叶全通过；S-6-ARB-2 经 UE 对标落定方案 B（移除 S-6→Profiler 依赖边，打点产生侧归 S-4），§1.3/§2/§9 已回填；机读面（engine_rules.yaml dag_edges / 01 §3.1）已同步修订（业务→Profiler 显式边 13 条→12 条）；其余候选倾向值见 §9（推荐结论留档可人工改判） |

---

## 1. 模块定位与边界

### 1.1 单一职责
Scene 模块生命周期与对外门面：Init/Shutdown 编排（组件注册 + Asset 资源类型注册）、SceneStats 观测聚合、错误码段契约头维护、公共 API 聚合头、App 只读查询面的声明与收窄。**不含任何业务时序**。

### 1.2 明确不做什么
- 不做每帧轮询（S-4）；
- 不做组件 serializer 钩子注册表（归 ECS——本叶仅发起登记编排）；
- 不做业务逻辑与任何资源加载执行；
- 不直调 S-2/S-3/S-5a（门面只触 S-1/S-4/S-5b 桥接面）；
- 不私增错误码编号（扩展走父详设 §2.5 表 + ARB）；
- 不在 Init 期做业务数据操作。

### 1.3 依赖边界
- **允许依赖**：模块内 S-1（组件类型聚合）、S-4（取消能力、transition 统计——含 S-4 提交耗时打点产物消费）、S-5b（loader 钩子桥接）；模块级 ECS（组件注册）、Asset（资源类型注册）、Core（Result/事件总线头）；**Profiler 依赖边已移除（S-6-ARB-2 落定方案 B，2026-11-28——打点产生侧归 S-4，本叶零 Profiler 符号，见 §2/§9）**；
- **禁止依赖**：Renderer/RAHI/Physics/Editor/App 一切符号（X08/合规扫描口径——本叶为扫描口径登记点）。

---

## 2. 对外公开 API 契约

> 线程标注：SceneInit/SceneShutdown [Game]；QuerySceneStats [Any]。
> ABI 档位：SceneInit/SceneShutdown/QuerySceneStats 签名 **v1-frozen**（模块级 ABI 总表登记归本叶维护）；SceneStats 字段 **v1-evolving**；SceneConfig **v1-evolving**（候选见 §9）。

```
fn SceneInit(SceneConfig{}) -> Result<void>
   // [Game]；装配期由 App 调用；预算 <10ms（详设 §4.1）
fn SceneShutdown() -> void
   // [Game]；停产帧编排（THR-R09 段内）

type SceneStats {
  u64 entityCount;             // 聚合自 S-1/ECS 遍历口径
  u32 hierarchyDepthMax;       // 聚合自 S-1
  u32 activeTransitions;       // 聚合自 S-4
  u64 lastTransitionCommitMs   // 消费 S-4 提交耗时打点产物
}                              // v1-evolving
fn QuerySceneStats() -> SceneStats        // [Any]

// App 只读查询面（APP-4 依赖面，02 层契约 + App split_L1 v1.2 APP4-T4 口径）——唯一声明口径：
//   { GetTransitionState（S-4 提供）, QuerySceneStats（本叶提供） }
// 契约头（本叶维护，唯一定义点声明——定义内容归模块级，非本叶私有扩展）：
//   scene_errors.h：错误码 Scene 段 0x0008_xxxx（0001 NotReady / 0002 TransitionBusy /
//     0003 MigratorMissing）+ 版本头校验复用 Asset 段 0x0005_0003 的声明——各叶共用，
//     禁止在任何叶子内重复定义或扩展编号
//   scene.h：公共 API 聚合头（仅聚合，不改档位、不新增语义）
```

- **错误码**：本叶为 `scene_errors.h` 契约头**维护者**（非私增者）——编号增补须经父详设 §2.5 表 + ARB 流程（例：S-5b §9 的 MigrationFailed 候选）。
- **Profiler 依赖边移除（S-6-ARB-2 落定方案 B，UE 对标放行 16 单，2026-11-28）**：提交耗时打点产生侧归 S-4（S-4→Profiler 为 DAG 已登记合法边，S-4 产生打点产物）；本叶 lastTransitionCommitMs 仅消费 S-4 打点产物直读聚合——**S-6 零 Profiler 符号、S-6→Profiler 依赖边移除**。机读面同步修订：`rules/engine_rules.yaml` dag_edges Scene 行移除 profiler、`docs/01_modules_dag.md` §3.1 移除对应显式边（DAG 追加变更时登记的业务→Profiler 显式允许边由 13 条修订为 12 条，scene→profiler 一条随之移除）；无环证明不受影响——Profiler 仅依赖 Core（基座），移除一条指向 Profiler 的边只会减少入边，不存在指回低层的边，DAG 仍无环。

---

## 3. 数据模型、所有权、生命周期、指针约束

| 项 | 规则 |
|---|---|
| 自有状态 | 无业务状态——仅装配登记句柄/统计缓存（SceneStats 快照缓存，当帧有效） |
| 所有权 | 组件类型/资源类型登记关系归 ECS/Asset 各自注册表；迁移器注册表归 S-5b（进程级）；本叶零自有注册表 |
| 生命周期 | Init 建立桥接 → Shutdown 拆除桥接（loader 钩子失效、统计停止）；Shutdown 后一切 API 调用拒绝（错误通道具名） |
| 指针/引用约束 | 仅句柄与桥接函数引用；禁缓存 Entity/组件指针；禁缓存注入服务内部指针（API-R01/R06 同口径） |
| 常驻内存 | Scene 常驻 ≤4MB 模块级预算的登记侧（transition 上下文+根集+序列化临时——分叶占用，本叶仅汇总口径登记）；**活跃 transition 上下文 Tag=Scene（S-ARB-5 已决议，汇总口径落位）** |

---

## 4. 关键时序流程

- **初始化（SceneInit，[Game]，预算 <10ms）**：
  1. 注册 Hierarchy/RootSet 组件（经 S-1 提供侧，钩子归 ECS 注册表口径）；
  2. 向 Asset 注册 "Level"/"Prefab" 资源类型：loader=文本/二进制反序列化钩子（**桥接 S-5b**，[IO] 执行）、gpuAssembler=**空实现**（CPU-only blob 不入 GPU 账本——**该口径需 Asset 侧确认可表达，随 A-ARB-2/6 联动确认，跟踪不单方落定**，见 §9）、evictor=释放反序列化块、memoryBudgetShare=0.0；
  3. 错误码/ABI 模块级登记生效 → 返回 Result<void>；
- **每帧更新**：无（观测面为按需查询，无轮询义务）；
- **异步语义**：无自有异步（loader 钩子在 Asset IO 线程执行，桥接函数须满足 [IO] 线程约束——实体写入不入队，仅产出解码块）；
- **关停（SceneShutdown，停产帧编排）**：取消活跃 transition（经 S-4 CancelTransition，仅 WaitingAssets 窗口）→ 全部 Level 实体 Destroy（命令缓冲 flush，经 S-2 执行面由 S-4/S-1 口径承接）+ 各 Level 引用结算经 Asset §2.5 SubmitRefDeltas → 迁移器注册表保留（S-5b，进程级）→ 桥接拆除。

---

## 5. 异常失败路径与降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| SceneInit 注册失败（组件/资源类型冲突） | Result 失败（缺哪项具名报告），装配中止 | Scene 禁用；运行时模块不受牵连的裁剪路径由 App 决策 |
| 重复 Init | 拒绝（AlreadyInitialized 语义，Core 通用段） | — |
| Shutdown 后调用 | 一切 API 拒绝 + 具名错误 | — |
| loader 钩子桥接失败（IO 期） | 失败上抛至 Asset LoadState 失败链（不静默） | 与 S-5b 显式失败口径一致 |
| 关停时 Committing 态 | Committing 完成后终止（S-4 取消窗口口径），编排等待而非强杀 | 无残留 |
| 统计聚合遇悬垂 | 代际失效跳过（同 S-1 自愈口径） | 不崩溃 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 复杂度 |
|---|---|---|
| SceneInit | <10ms（详设 §4.1） | O(注册项数) |
| SceneShutdown | 停产帧内完成（取消+flush+结算；不设独立毫秒阈值，受关停段总预算框架约束） | O(活跃 Level 数) |
| QuerySceneStats | [Any] O(1)~O(遍历口径)；当帧缓存口径候选见 §9 | — |
| 常驻 | ≤4MB（模块级，分叶占用汇总登记） | — |

**压测验收**：Init 幂等/重复拒绝；Shutdown 100 次（含活跃事务注入）无残留；合规扫描（§8）零违规。

---

## 7. 序列化/持久化规则

- 本叶无自有持久化产物；
- loader 钩子桥接 S-5b 反序列化（解码块缓存策略：evictor=释放反序列化块——Asset 驱逐联动）；
- **（本节注明：不需要独立序列化能力，仅承载桥接）**

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Init 全注册链路（组件+资源类型+桥接生效）；Shutdown 编排顺序（取消→flush→结算→保留迁移器注册表）断言；QuerySceneStats 四字段聚合正确（含 lastTransitionCommitMs 来自 S-4 打点产物） |
| 边界 | 重复 Init 拒绝；Shutdown 后调用拒绝；空场景（无 Level/无 transition）统计零值；loader 钩子在 [IO] 线程的约束断言 |
| 异常 | Init 注册冲突失败具名报告；关停时活跃事务两态（WaitingAssets 取消/Committing 完成后终止）；统计聚合悬垂跳过 |
| 并发 | [Any] QuerySceneStats 与 [Game] 结构变更并发（快照一致性口径）；loader 钩子并发桥接无共享可变态 |
| 合规 | 编译单元零 Renderer/RAHI/Physics 符号（X08/banned_edges——**扫描口径在本叶登记**）；serializer 钩子外直读组件布局扫描（登记点）；**App 只读查询面外泄扫描**：StartTransition/CancelTransition/InstantiateLevel/DestroyLevel/InstantiatePrefab/CreatePrefabFromEntities/SerializeLevel/DeserializeLevel/SnapshotWorld/RestoreWorld/SetParent 及一切写通道**不得**出现在 App 依赖面声明（APP-4——变更通道属 Game 插件 [Game] 面）；**Profiler 符号零引用扫描（S-6-ARB-2 落定方案 B 后新增合规项——依赖边已移除）** |
| ABI | scene_errors.h 编号与父详设 §2.5 子表逐一比对（零私增）；聚合头与各叶 API 档位一致 |

---

## 9. 待权衡候选方案清单

| # | 决策点 | 候选方案 | 联动 |
|---|---|---|---|
| S-6-ARB-1 | **gpuAssembler 空实现口径**：CPU-only blob 不入 GPU 账本——**待 Asset 确认**（"memoryBudgetShare=0.0 + 空 gpuAssembler"是否可表达），随 A-ARB-2/6 联动确认，**跟踪不单方落定** | A=Asset 侧登记 CPU-only blob 类别（0 预算+空 assembler 合法）；B=需 Asset 提供"无 GPU 形态"显式类别 | **跨叶**：Asset §2（资源类型注册 Hook 结构）、A-ARB-2/6 决议；落定前 Init 编排按空实现 + 显式 TODO 跟踪登记 |
| S-6-ARB-2 | S-6→Profiler 依赖边收窄（本详设已按 guardian 意见澄清为"提交耗时打点消费"口径） | A=保留边（消费路径经 Profiler 读取符号）；B=移除边（lastTransitionCommitMs 经 S-4 打点产物直读，S-6 零 Profiler 符号） | **跨叶**：engine_rules.yaml dag_edges Scene 行、01 §3.1；若 B 则需 DAG 登记表同步修订（guardian 复核项）。**已放行落定（批次 2 叶子评审 UE 对标放行，2026-11-28）：方案 B**——移除 S-6→Profiler 依赖边，打点产生侧归 S-4；机读面（yaml dag_edges Scene 行 / 01 §3.1 显式边）已同步修订，业务→Profiler 显式边 13 条→12 条；无环证明复核成立（推荐结论留档，可人工改判） |
| S-6-ARB-3 | SceneConfig 字段集 | A=v1 空结构占位（当前口径）；B=预留字段（如深度防护上限，联动 S-3 §9 候选） | **跨叶**：App 装配调用侧；S-3/S-1 可配置项候选的统一承载点。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（v1 空结构占位；预留字段随 S-3/S-1 可配置项需求立项——推荐结论留档，可人工改判） |
| S-6-ARB-4 | App 只读查询面是否扩展（如 QueryLevelList、QueryActiveTransitionDesc） | A=冻结为 {GetTransitionState, QuerySceneStats} 二项（当前唯一声明口径）；B=按需扩展（每次扩面走 APP-4 依赖面评审） | **跨叶**：APP-4/App 侧消费面；扩展须同步父详设 §2.5/§2.6 与 App split 文档；落定前维持 A。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（冻结二项唯一声明口径；扩面走 APP-4 评审通道——推荐结论留档，可人工改判） |
| S-6-ARB-5 | QuerySceneStats 聚合缓存口径 | A=调用即聚合（无缓存，O(遍历)）；B=当帧缓存快照 | **跨叶**：S-1 遍历口径、S-4 状态读取；影响 [Any] 并发一致性声明；落定前维持 A。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（调用即聚合——低频查询面无缓存一致性负担；B 留作 [Any] 压测超标时的演进项——推荐结论留档，可人工改判） |

> **【Asset AS-5 回填注记 · 2026-11-29，来源 docs/asset/gpu_assembly_detailed_design.md §5】**：S-6-ARB-1 待 Asset 确认项的 Asset 侧结论已落——"memoryBudgetShare=0.0 + 空 gpuAssembler 装配直通"**可表达、零新增机制**（判定=空 assembler 且 share==0.0 双条件数据驱动直通；解码完成即 Ready、Record 无 gpuHandles、AssetLoaded 统一发布；0.0 分量经 share>0 过滤不入 GPU 账本，AS-2/AS-4 对偶结论同落）；最终表述仍随 A-ARB-2/6 裁决回填双侧详设（split_L1 T-1 口径不变）。
