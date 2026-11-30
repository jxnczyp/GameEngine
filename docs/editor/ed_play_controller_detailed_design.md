# ED-C Play-In-Editor 控制器（play_mode）· 叶子精细设计

> 上位文档：[split_L1.md](split_L1.md) §4.2 ED-C（收口评审通过 2026-11-29）· [editor_module_detailed_design.md](../editor_module_detailed_design.md) v1.3 §2 Play-In-Editor 契约（引用 Scene §2.4）· [global_deps.md](../global_deps.md) v1.4
> 叶子状态：v1.0 评审通过+冻结落卷（2026-11-29，批次 3）　预估业务 C++ 行数 ~280（≤500 ✅）
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 EDGZ-W1 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> **硬红线扫描项（§8 逐项对应）**：①**零 ImGui 符号叶**；②ui 边界隔离：禁依赖 ui 模块任何符号；③不涉相机集义务；④还原事务经 ECS 公共面，但 CommandBuffer 唯一入队/flush 点仍归 ED-B（本叶 RestoreWorld 为 Scene 侧单 CommandBuffer 原子事务，非编辑器变更通道）；⑤**Play 时序红线：SnapshotWorld→EditorPlayModeChanged→RestoreWorld 原子还原——快照必须先于游戏系统启用，本叶是红线守护叶**；⑥不涉 Physics→Renderer 符号。

## 1. 模块定位与边界

### 1.1 做什么
- Play-In-Editor 模式状态机（Edit→Playing→Edit）；
- **进入播放编排（顺序红线守护）**：Scene `SnapshotWorld` **先行** → 发布 EditorPlayModeChanged（App 据此切系统调度集，游戏系统启用）→ 播放态建立——**快照必须先于游戏系统启用，顺序颠倒污染快照语义**；
- **退出播放编排**：RestoreWorld（Scene 侧单 CommandBuffer **原子事务**）→ 编辑器系统恢复（App 经事件切回调度集）；
- 播放期编辑锁定态维护与对外可见性（**经 EditorPlayModeChanged 事件**，不经层内直连——§3.1 无 ED-C→面板边的原因）；
- RestoreWorld 失败：保持播放前状态 + 可重试（详设 §5 第 3 行，弹窗提示经事件由面板消费）；
- 切换 100 次无增长的状态自持（0 分配打点配合 MEM-R05）。

### 1.2 不做什么
- 系统调度集切换本身（App 职责，本叶只发事件）；物理/渲染态重建（Scene/Renderer 在 Snapshot/Restore 内部职责）；编辑锁定判定以外的编辑干预（命令语义归 ED-B）；任何绘制；直调 App/调度集接口；物理体/Jolt 直改（§1.2）。

### 1.3 允许依赖
- 层内：无出边（被 A1 单向依赖；与面板叶无层内边——通知全走 Core 总线）；
- 模块级：Scene（ISceneServices：SnapshotWorld/RestoreWorld——S5 事务接缝）、ECS（还原事务公共面）、Core（事件总线）——global_deps.md v1.4 editor 允许集内。

### 1.4 禁止依赖（禁止调用清单）
- ImGui 一切符号（**零 ImGui 叶**）；
- **快照后置的任何实现形态**（顺序红线：SnapshotWorld 调用点必须先于 EditorPlayModeChanged 发布点）；
- RAHI 一切符号；**ui 模块任何符号**（ui 边界隔离义务）；
- 直调 App/调度集接口（只经事件）；
- 物理体/Jolt 状态直改（§1.2）；
- Scene/ECS 服务内部指针缓存跨 Shutdown（API-R01/R06）。

## 2. 对外公开API契约（签名级）

> 线程标注：全部 [Game]。ABI 档位：v1-evolving（层内门面）；EditorPlayModeChanged 事件 payload 属 S8 登记面。

| 签名 | 参数 | 返回 | 约束 |
|---|---|---|---|
| `fn Play_RequestEnter() -> Result<void>` | 无 | Ok(已进入/切换完成) / Err(快照失败) | [Game]；**内嵌顺序：SnapshotWorld 成功后才发布 EditorPlayModeChanged(Enter)**；重复进入 Err |
| `fn Play_RequestExit() -> Result<void>` | 无 | Ok / Err(RestoreWorld 失败) | [Game]；RestoreWorld 原子事务；失败态见 §5；重复退出 Err |
| `fn Play_GetMode() -> PlayMode` | 无 | Edit / Playing / RestorePending | [Game]；只读；面板经事件消费锁定态，此门面仅供 A1 门控 |
| `fn Play_Tick(ft) -> void` | 帧时间 | void | [Game]；A1 门控驱动；RestorePending 重试推进、锁定态维护 |
| `fn Play_CancelActiveOps() -> void` | 无 | void | [Game]；关停段②步配合：退出切换中态，保持播放前状态 |

- 事件面（S8，经 Core 总线）：**发布 EditorPlayModeChanged{mode, reason}**（Enter/Exit/RestoreFailed）——App 消费切调度集，面板叶消费转只读/弹窗；本叶**订阅 TransitionDone/Failed**（场景切换期间拒绝切换请求）；
- 错误码：复用 Core 0x0001_0002（状态机拒绝类）；快照/还原失败归 Scene 段错误透传（message 保留 Scene 具名原因）；0x0009 预留无自有错误码；
- ABI 稳定标记：全表 v1-evolving；EditorPlayModeChanged payload 结构随 M6 冻结候选（v1-evolving）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 数据 | 所有权 | 生命周期 | 指针/引用约束 |
|---|---|---|---|
| 模式状态机（Edit/Entering/Playing/RestorePending/Exiting） | 本叶独有（Tag=Editor） | EditorInit → Shutdown | 迁移仅 Play_Request*/Play_Tick 触发；迁移表见 §4 |
| 快照生命周期（SnapshotWorld 句柄） | **Scene 侧所有**，本叶持句柄级引用 | 进入成功 → Restore 成功/失败保留 | 禁快照内容内部指针缓存；句柄失效即 RestorePending 不可重试转 |
| 编辑锁定标志 | 本叶独有 | 播放态期间 | 对外仅经事件可见（无层内直连边）；本叶门面只读 |
| ISceneServices 引用 | A1 注入 | EditorInit → Shutdown | 禁缓存内部指针（API-R01/R06） |
| 还原事务面引用（ECS 公共接口） | A1 注入 | 同上 | RestoreWorld 原子事务语义由 Scene/ECS 保证，本叶不做二次事务 |
| 重试计数/失败原因记录 | 本叶独有 | 会话级 | 供事件 payload 与日志 |
| 0 分配打点（切换计数、峰值水位） | 本叶独有 | 会话级 | 配合 MEM-R05 压测验收 |

## 4. 关键时序流程

### 4.1 初始化
A1 装配注入（sceneServices + 还原事务面 + Core 总线）→ 状态机 Edit 空态 → 订阅 TransitionDone/Failed（切换窗口期门禁）。

### 4.2 进入播放（P1-1 快照先行——顺序红线）
Play_RequestEnter：①状态机 Edit→Entering；②TransitionDone 门禁检查（场景切换中拒绝）；③**Scene SnapshotWorld（先）**；④快照成功 → 状态机 → Playing → **发布 EditorPlayModeChanged{Playing}**；⑤App 消费事件切系统调度集（游戏系统启用、编辑器系统暂停）——**④必须严格先于⑤，红线守护点**；播放期 Play_Tick 维护锁定态，面板经事件转只读。

### 4.3 退出播放（原子还原）
Play_RequestExit：①状态机 Playing→Exiting；②Scene RestoreWorld（**单 CommandBuffer 原子事务**，经还原事务公共面）；③成功 → 状态机 → Edit → 发布 EditorPlayModeChanged{Edit} → App 切回调度集（编辑器系统恢复）；④失败 → 状态机 → RestorePending → 发布 EditorPlayModeChanged{RestoreFailed}（面板弹窗可重试）；Play_Tick 内重试推进（用户触发重试/自动限次重试）。

### 4.4 异步与销毁
无自有异步线程；全部事件经 Core 总线（S8）。销毁：A1 关停②步 → Play_CancelActiveOps：切换中态回退至最近稳定态（Edit 或 Playing 保持播放前状态）、事件订阅注销、状态销毁。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| SnapshotWorld 失败 | Err 透传 Scene 具名原因；状态机回 Edit；**不发布 Playing 事件**（App 调度集不动） | 播放未开始，无脏态 |
| RestoreWorld 失败 | **保持播放前状态（Scene §5）** + 状态机 RestorePending + 发布 RestoreFailed（弹窗可重试，面板消费） | 可重试；重试期间播放态维持 |
| 场景切换中请求切换 | TransitionDone/Failed 门禁拒绝，Err 具名 | — |
| 重复进入/退出 | Err 0x0001_0002 具名，状态机不变 | — |
| 快照句柄失效（RestorePending 期间） | 不可重试 → 具名错误日志 + 状态机强制回 Edit（接受状态丢失，禁悬亡还原） | 降级：编辑器继续可用 |
| 播放期编辑器变更请求 | 锁定态拒绝（面板已只读；ED-B 入队面按锁定语义拒绝） | 状态核心只读面仍可用 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Play_Tick（稳态） | ≤0.01ms/帧 | 锁定态维护 + RestorePending 推进检查，O(1) |
| SnapshotWorld/RestoreWorld 时耗 | Scene 内部职责，本叶零附加 | 本叶编排开销 O(1) |
| 播放态稳态 | **0 堆分配**（MEM-R05：EditorTick 播放态稳态路径含本叶） | 打点配合 §8 |
| 复杂度 | 全路径 O(1) | 无遍历热点 |
| 热点 | 无 | 状态机纯逻辑 |
| 压测指标（M6） | **Play 切换 100 次内存无增长**（详设 §6/§8）；快照→播放→还原全等性联测（Scene 桩比对）；RestoreFailed 重试链 100 轮无增长 | 归入模块级 §8 Play 类 |

## 7. 序列化/持久化规则

- 本叶**不持久化任何数据**：快照语义归 Scene 内部（SnapshotWorld/RestoreWorld 事务内职责），本叶不触碰快照格式；命令/状态均会话级；注明：无需序列化规则。

## 8. 单元测试清单（工单编号 EDPC-1~）

| # | 类别 | 用例 |
|---|---|---|
| EDPC-1 | 正常 | 进入：SnapshotWorld（桩记录序=1）→ EditorPlayModeChanged{Playing}（序=2）——**顺序红线断言** |
| EDPC-2 | 正常 | 退出：RestoreWorld 原子事务一次调用 → EditorPlayModeChanged{Edit}；快照→播放→还原全等（Scene 桩状态比对） |
| EDPC-3 | 正常 | RestoreFailed 事件 → 状态机 RestorePending；重试成功 → Edit |
| EDPC-4 | 边界 | 重复 RequestEnter / 重复 RequestExit：Err，状态机不变 |
| EDPC-5 | 边界 | 场景切换中请求进入/退出：门禁 Err |
| EDPC-6 | 边界 | 播放态锁定可见性：EditorPlayModeChanged payload 与 Play_GetMode 一致；无任何层内直连调用（桩反证） |
| EDPC-7 | 异常 | SnapshotWorld 失败：Err 具名、状态机回 Edit、**无 Playing 事件发布**（事件监听桩零命中） |
| EDPC-8 | 异常 | RestoreWorld 失败：播放前状态保持（Scene 桩）、RestoreFailed 发布、重试链工作 |
| EDPC-9 | 异常 | RestorePending 中快照句柄失效：强制回 Edit + 具名日志，无悬亡还原 |
| EDPC-10 | 异常 | 关停期 Play_CancelActiveOps 在 Entering/Exiting 中态：回退最近稳定态、无半成品事件 |
| EDPC-11 | 并发 | [Game] 线程外调用全门面：断言触发 |
| EDPC-12 | 并发 | RequestEnter 与 RequestExit 同帧交错（构造）：状态机串行化，无撕裂迁移 |
| EDPC-13 | 压测联动 | Play 切换 100 次：切换计数/峰值水位打点无增长（MEM-R05 联测用例） |
| EDPC-14 | 合规扫描 | **零 ImGui 符号零命中**；ui 符号零引用；**快照后置形态符号零命中**（SnapshotWorld 调用点先序扫描）；App/调度集直调符号零命中；RAHI 零引用；Jolt/物理体直改符号零命中 |

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 权衡工单）

| # | 权衡点 | 候选 | 建议/倾向 |
|---|---|---|---|
| EDPC-W1 | RestoreFailed 重试策略：仅用户触发 vs 自动限次重试 | A=仅用户触发（弹窗按钮）；B=自动 3 次退避后转用户 | 倾向 B：失败多为瞬时态（模拟中句柄未回收），自动重试减少打断；上限后转用户防死循环 |
| EDPC-W2 | 事件 payload 粒度：mode 单值 vs mode+reason+错误详情 | A=单值；B=富 payload | 倾向 B（v1.0 直接富化）：面板弹窗与 App 调度集切回均需 reason，避免二次查询往返；payload 冻结随 M6 |
| EDPC-W3 | 进入播放时编辑器显隐联动：保持可见 vs 自动裁剪（纯播放体验） | A=保持可见（面板只读）；B=可选自动隐藏 | 倾向 A：v1 契约即面板只读态；B 属 UX 策略归偏好设置，随 M6 观测 |
