# Scene 叶子详设：S-4 场景切换事务（transition）

> 文档版本：v1.1（2026-11-28，module-designer 首版产出；v1.1 = 批次 2 叶子评审放行项回填）　评审状态：**评审通过（批次 2 叶子评审，2026-11-28）**（叶子精细设计闸门）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 上位文档：`docs/scene_module_detailed_design.md` v1.2 §2.2 全部、§2.5（activeTransitions/lastTransitionCommitMs 数据来源侧）、§3（活跃 transition 上下文条目，MemTag=Scene）、§4.2/§4.3/§4.4（时序）、§5（加载失败/OOM 行）、§6（Committing 预算行、状态机零堆分配）、§8 事务类测试点
> 拆分文档：`docs/scene/split_L1.md` §3 S-4 行（**上下文唯一归属 + 事件唯一定义点**）、§4 依赖子图（拓扑序第 6 位）、§5 特化禁令
> 叶子标记：S-4【叶子，停止拆分】· 全模块最大叶 · 预估业务 C++ ≈400 行（**≤500 达标**；超限裁剪方向预置=失败分流表外置为数据表，split_L1 §7 提示承接）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 评审（无历史轮次） |
| R1 | 通过（批次 2 叶子评审，2026-11-28） | 63 叶全通过；本叶放行结论与倾向值回填见 §9 对应项（推荐结论留档可人工改判，LEAF-BATCH2-RELEASE 复用口径），无实质设计改动 |

---

## 1. 模块定位与边界

### 1.1 单一职责
场景切换事务的**唯一编排者**：≤1 个活跃 transition 上下文的状态机（Idle/WaitingAssets/Committing/Done/Failed）、异步等待与每帧轮询、单同步点原子提交（销旧+建新同一 CommandBuffer flush）、失败回滚联动与事件发布。

### 1.2 明确不做什么
- 不做实例化/销毁的具体执行（S-2——编排只经 S-2 执行面，**禁直调 S-1/S-3/S-5a/S-5b**）；
- 不做层级算法（S-1）；
- 不做 Warmup 加载本身（Asset 侧——本叶只查状态）；
- 不做多 Level 并存语义（S-ARB-4 挂起，保持单活跃假设）；
- 不自研回滚（复用 ECS §4.3 事务级回滚载体，禁自建快照机制）；
- 不排队第二个事务（TransitionBusy 是唯一合法响应）。

### 1.3 依赖边界
- **允许依赖**：模块内 S-2（销旧/建新执行）；模块级 ECS（CommandBuffer flush/§4.3 事务级回滚）、Asset（LoadState 查询、Warmup 状态观察）、Core（事件总线、Result）、Profiler（提交耗时打点——**产生侧**；S-6-ARB-2 落定方案 B 后，本叶为 Scene 模块内唯一 Profiler 打点产生侧）；
- **禁止依赖**：Renderer/RAHI/Physics/Editor/App 一切符号（X08：提交中组件写入含 Renderer/Physics 注册组件 Payload，一律经 S-2 的 serializer 钩子路径）；Committing 态取消；并发第二事务。

---

## 2. 对外公开 API 契约

> 线程标注：StartTransition/CancelTransition/每帧轮询 [Game]；GetTransitionState [Any]。
> ABI 档位：状态机与三 API **v1-frozen**；**TransitionDone/TransitionFailed 事件签名 v1-evolving（挂起冻结，随 Core C-ARB-5）——唯一定义点=本叶**（升档不改拆分面）。

```
type SceneTransitionDesc {
  outLevel: Guid;                      // 新关卡（Warmup 预热建议先行）
  spawnPoint: string_view?             // 出生点标记名（可选）
}                                       // v1-frozen

enum TransitionState { Idle, WaitingAssets, Committing, Done, Failed }   // v1-frozen

fn StartTransition(SceneTransitionDesc) -> ErrorCode
   // [Game]；异步编排启动，立即返回；已有活跃事务 → 0x0008_0002 TransitionBusy
fn GetTransitionState() -> TransitionState
   // [Any]；App 只读查询面成员（APP-4，声明归 S-6）
fn CancelTransition() -> ErrorCode
   // [Game]；仅 WaitingAssets 态可取消（Committing 取消非法）
事件：TransitionDone(新 Level GUID) / TransitionFailed(reason)
   // → Core 事件总线；签名 v1-evolving，本叶唯一定义点（reason 载荷结构候选见 §9）
```

- **错误码**：TransitionBusy → 0x0008_0002（`scene_errors.h` 模块级契约头唯一定义点，本叶零私增）；
- **约束**：签名级契约无实现体；**活跃 transition 上下文唯一归属本叶，MemTag=Scene（S-ARB-5 已决议方案 A，2026-11-28，与 R-ARB-6 一揽子；ARB-D06 MemTag 枚举 v1.1 已增补 Scene 值）——此为已决议口径落位，非豁免项**。

---

## 3. 数据模型、所有权、生命周期、指针约束

| 项 | 规则 |
|---|---|
| 活跃上下文 | ≤1 个 transition 上下文（状态机+目标 Level Guid+spawnPoint+旧实体集登记引用），**唯一归属本叶**，Tag=Scene（S-ARB-5 已决议） |
| 状态机 | Idle→WaitingAssets→Committing→Done；WaitingAssets→Failed/取消→Idle；Committing→Done/Failed→Idle；状态迁移全部同步点内完成 |
| 所有权 | 上下文归本叶；实体集登记引用为会话级（指向 S-2 DestroyLevel 可寻址语义，见 S-2 §9 S-2-ARB-3 联动）；编排不持有实体数据 |
| 生命周期 | 上下文生命周期 = 事务生命周期（Done/Failed/取消后回归 Idle 并复位上下文）；关停时 WaitingAssets 可取消、Committing 完成后终止 |
| 指针/引用约束 | 仅 Guid/Entity 句柄；禁缓存组件指针；旧实体集登记为句柄集合，悬垂由代际保证 |
| 分配约束 | **状态机零堆分配**（稳态路径，MEM-R05/X11——上下文为固定槽位预分配） |

---

## 4. 关键时序流程

- **初始化**：无独立初始化（上下文槽位随 Init 预分配，Idle 态；由 S-6 编排顺序保证 S-2 就绪）；
- **启动**：StartTransition → 活跃校验（Busy 即返）→ 上下文装载 → WaitingAssets；
- **每帧更新（[Game]）**：轮询活跃 transition：WaitingAssets → 检查 Level LoadState（**不阻塞**）→ Ready → **[同步点 S1] Committing**：单 CommandBuffer（销旧经 S-2 DestroyLevel + 建新经 S-2 InstantiateLevel）→ Execute → **同一 flush 原子提交** → Done 事件（TransitionDone）；无 transition 时零开销（<1µs/帧）；
- **失败分流**：① 加载失败（LoadState Failed）→ 保持旧场景（事务不提交）→ TransitionFailed；② Committing 中 OOM → ECS §4.3 事务级回滚（archetype 快照——最终回滚选型随 E-ARB-2 裁决，非本叶发起）→ Failed → TransitionFailed；下一帧可重试，连续失败 → Fatal 决策通道；
- **提交后链路**：Physics 监听结构同步点创建体、Renderer 下一帧提取自动纳入（消费侧自然接管，本叶不通知下游模块）；
- **销毁/关停**：取消能力本叶提供（仅 WaitingAssets），编排归 S-6 停产帧段；Profiler 提交耗时打点（产生侧）随 Committing 收尾落定。

---

## 5. 异常失败路径与降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 新 Level 加载失败 | TransitionFailed 事件，保持旧场景（事务不提交） | 玩家留在当前关卡；面板记录原因链 |
| Committing 中 OOM | ECS §4.3 事务级回滚 → Failed，World 保持旧场景一致态 | 下一帧可重试；连续失败 → Fatal 决策 |
| WaitingAssets 被取消 | 上下文复位 → Idle；无事件（或取消事件口径见 §9） | 无残留 |
| Committing 态收到取消 | 非法 → 错误返回（仅 WaitingAssets 可取消——特化禁令） | — |
| 已有活跃事务再 Start | 0x0008_0002 TransitionBusy（唯一合法响应，不排队） | — |
| spawnPoint 缺失（标记不存在） | 降级为 Level 默认出生 + Warn，不阻断事务（语义确认候选见 §9） | — |
| 1000 次切换回归 | 零残留断言（§8） | — |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 复杂度 |
|---|---|---|
| 每帧轮询（无 transition） | <1µs/帧（零堆分配、零系统调用） | O(1) |
| Committing（事务提交） | 小关卡（≤1000 结构变更）<2ms（ECS §6 口径）；大关卡（1 万实体）单帧尖峰 <5ms——超出 ECS 软目标属**低频事务尖峰**（豁免依据 05 §4 关卡切换事务语义，非稳态路径），依赖 ECS 批量同型迁移摊还（ECS §6 前提） | O(结构变更数) |
| 状态机 | 零堆分配；固定槽位 | O(1) |
| 热点 | Committing 编排（单帧尖峰路径） | — |

**压测验收**：事务切换 1000 次零残留；Failed 后重试路径可达且状态机回归干净；Committing 打点数据（lastTransitionCommitMs 来源）覆盖小/大关卡两档口径。

---

## 7. 序列化/持久化规则

- 本叶无持久化产物（transition 为纯运行时编排，不落盘）；
- 提交中组件写入全部经 S-2 的 serializer 钩子路径（序列化链路的消费侧，无自有格式知识）。
- **（本节注明：不需要序列化/持久化能力）**

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | StartTransition→WaitingAssets→Committing→Done 全链路；TransitionDone 事件载荷（新 Level GUID）；提交后旧实体集销毁+新实体集实例化原子性（单 flush 断言） |
| 边界 | WaitingAssets 边界取消（合法）；Committing 边界取消（非法拒绝）；Busy 边界（活跃时二次 Start）；Idle 态 Cancel/GetState 语义；spawnPoint 有/缺两态 |
| 异常 | 加载失败保持旧场景（事务不提交断言）；Committing OOM → ECS §4.3 回滚 → Failed；Failed 后重试成功；连续失败 Fatal 通道 |
| 并发 | [Any] GetTransitionState 与 [Game] 状态迁移并发（状态读取原子性/无撕裂断言）；[Game] 单线程编排口径断言（无并发第二事务入口） |
| 稳定性 | 1000 次切换零残留（实体/引用双对账）；状态机 1000 次无内存增长（零分配口径验证） |
| 合规 | 编排仅触 S-2 执行面（禁直调 S-1/S-3/S-5a/S-5b 静态扫描）；零 Renderer/RAHI/Physics 符号（X08）；Tag=Scene 记账校验（S-ARB-5 已决议口径） |

---

## 9. 待权衡候选方案清单

| # | 决策点 | 候选方案 | 联动 |
|---|---|---|---|
| **S-ARB-1** | Warmup 分块预热（大关卡先就绪先激活）——父详设 §9 原生决策点，落点**本叶内演进**，不预设结论 | A=维持整 Level 原子提交+分块预热仅加速就绪；B=分块激活（需定义"部分关卡态"语义） | **跨叶**：Asset Warmup 语义（05 §3.2/C8）、S-2 实例化分块入口、S-6 统计口径；切换事务原子性保持与否为本点核心；本详设不落定。**放行结论（批次 2 叶子评审 + UE 对标放行 BATCH2-REF S-ARB-1，2026-11-28）：倾向=A**（整 Level 原子提交+分块预热仅加速就绪——UE 渐进激活经流送状态机实现且不破坏切换事务，与本方案兼容；"部分关卡态"语义演进留叶内按需求立项——推荐结论留档，可人工改判） |
| **S-ARB-4** | 多 Level 并存是否进 v1——落点**本叶内演进**，不预设结论 | A=保持单活跃假设+子区段预留（建议口径）；B=多活跃 Level（事务模型重定义） | **跨叶**：S-2（DestroyLevel 可寻址语义）、S-6（SceneStats/activeTransitions 口径）、S-1（RootSet 单例假设）；本详设不落定。**放行结论（批次 2 叶子评审 + UE 对标放行 BATCH2-REF S-ARB-4，2026-11-28）：倾向=A，暂缓类放行**（单活跃 Level + 子区段预留为兼容简化，可经流送模型演进——UE World Composition 多 Level 并存结论留档作对标证据；推荐结论留档，可人工改判） |
| S-4-ARB-3 | TransitionFailed 的 reason 载荷结构 | A=错误码枚举（紧凑，ABI 演进敏感）；B=错误码+文本原因链（诊断友好）；C=失败码+结构化原因链句柄 | **跨叶**：Core 事件总线 ABI（C-ARB-5 挂起冻结联动）、Editor/App 消费侧（面板原因链显示）；随事件签名升档一并裁决。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（错误码枚举紧凑口径，与事件 ABI 挂 C-ARB-5 冻结联动一并裁决升档——推荐结论留档，可人工改判） |
| S-4-ARB-4 | WaitingAssets 取消是否发布取消事件 | A=无事件（静默回归 Idle）；B=新增取消事件（事件面扩展，需 ABI 登记） | **跨叶**：Core 事件总线、S-6 只读查询面（App 观测口径）、Editor UI 状态同步。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（无事件静默回归——取消为编辑器/编排侧主动行为，观测经 GetTransitionState 轮询即可，不扩事件面；推荐结论留档，可人工改判） |
| S-4-ARB-5 | spawnPoint 缺失降级语义确认 | A=默认出生 + Warn（当前详设口径）；B=事务失败（严格模式） | **跨叶**：Level 出生点标记格式（S-5b schema 内表示）、Game 侧消费契约；落定前维持 A。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（默认出生 + Warn——维持当前详设口径；推荐结论留档，可人工改判） |
| — | Committing 回滚最终选型 | — | **外部联动声明**：随 E-ARB-2 裁决（ECS §4.3 载体），非本叶发起；裁决后本叶仅适配分流表 |
