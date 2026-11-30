# APP-4 主循环驱动器（mainloop_driver）详细设计

> 文档版本：v1.1（2026-11-29 架构收口修订批：§4.2 每帧序列逐帧驱动归属落定补齐（Profiler/Localization/Network/Streaming/Animation/Audio 驱动位 + 帧驱动归属表），v1-frozen 骨架不变；**用户直接授权修订批，待 guardian 事后复核**；v1.0 = 2026-11-28 初版）　评审状态：**待 engine-architecture-guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[../app_module_detailed_design.md](../app_module_detailed_design.md) v1.1（R3 通过）——承接其 §2 主循环段、§2 平台生命周期转发段、§4 退出链/消费登记/Fatal 路径、§5 关停超时行（触发侧）、§6 主循环开销与生命周期回调预算、§8 测试点"主循环/平台"两类
> 拆分文档：[app/split_L1.md](app/split_L1.md) v1.1（split-reviewed）——依据 §2 依赖链图 + §3 "APP-4 主循环驱动器"叶子明细；§4 待办"关停传输机制须落定并与 APP-3 关停序触发点闭环"在本篇 §4.3 落定
> 行数预算：**~270 行业务 C++**（split_L1 §3 口径：帧循环编排 ~90 + 生命周期消费 ~70 + 退出收集/幂等 ~60 + watchdog/PlayMode ~50）
> 契约头归属：**本叶无私有契约头**；文件依赖 = 模块级契约头 `app_runtime_state.h`（运行态句柄集合**只读消费侧** + 关停请求单元写侧——写入语义划分见 §4.3/§9 APP4-T2）+ APP-2 契约头 `engine_config.h` **禁止 include**（无 APP-4→APP-2 边，配置面经运行态移交快照）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 初稿 | 待评审 | split_L1 v1.1 通过后由 module-designer 生成；提交 guardian 评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责
驱动每帧序列（BeginFrame → … → 退出判定）、平台生命周期事件的**消费侧处置**、退出请求**统一收集**（三来源 + 幂等）、Editor PlayModeChanged 消费、watchdog 超时触发侧。稳态期引擎的主干时序持有者，App 侧固定开销 ≤0.1ms/帧（父详设 §6）。

### 1.2 明确不做什么（边界裁剪）
- **不做装配/关停编排（APP-3）**：主循环仅在其间运行；**仅触发优雅关停请求，逆序关停的实际执行权归 APP-3**（split_L1 禁止清单）——本叶不得直接调用任何模块的 Shutdown；
- 不做帧内业务逻辑（全部属下游模块；本叶仅顺序调用与判定）；
- 不做崩溃路径（Fatal 崩溃不经 App——P2-2）；watchdog 超时 = Fatal 日志 + 请求优雅关停（ExitCode=3，经 APP-3 执行）；
- 不做热重载参与（Core Watch → Asset → Editor 链无 App 参与——父详设 §4，零代码）；
- 不做挂起策略分支（AP-ARB-2：**Suspended 全挂起无策略分支**——Renderer 停产帧 + Physics 暂停 + Job 低功耗，单一固定转发序列，不设低频步进分支）；
- 禁止：RAHI 一切符号（挂起/复产经 Renderer 公共接口，02 §4）；`PlatformWindow.GetNativeHandle`；ECS 组件直写（调度集切换经 ECS 公共注册接口）；稳态路径通用堆分配（X11 / MEM-R05）；回调内长阻塞 >16ms；修改 EngineConfig（冻结只读，唯一定义点在 APP-2）；逆序关停执行。

### 1.3 依赖上下（对照权威边集 split_L1 §2）
- **层内依赖**：仅 APP-3 单向移交的运行态句柄集合——类型定义于模块级契约头 `app_runtime_state.h`（装配态冻结只读）；**无 APP-4→APP-2 / APP-4→APP-3 叶子头 include**（两叶对该类型的文件依赖均为该契约头，层内无 include 环）；
- **模块级**：Editor / Renderer / Physics / ECS / Core 公共接口（split_L1 §3 明细列）；**Scene（仅公共只读查询面——场景事务轮询；split_L1 v1.2 变更单确定性口径）**；禁止调用 Asset 全部符号与 Scene 除只读查询面外的一切方法；
- **禁止调用清单**：见 §1.2；模块级依赖面以此为准（场景事务轮询仅经 Scene 公共只读查询面，Asset 全符号禁调）。

---

## 2. 对外公开 API 契约

> 本叶对 APP-3 公开唯一入口；线程标注：全部 [Game]（主循环与 Game 线程同帧）。ABI 档位：RunMainLoop 签名 v1-frozen（装配顺序契约依赖）；帧内编排顺序 v1-frozen（父详设 §2 主循环段）；挂起转发序列 v1-frozen（AP-ARB-2 口径）。

```
=== 唯一对外入口（声明归属候选见 §9 APP4-T1；当前并入模块级 app_runtime_state.h）===
fn RunMainLoop(const AppRuntimeState&) -> void
  // [Game]；APP-3 阶段 5 调用，阻塞至退出条件达成后返回；
  // 返回后 APP-3 经运行态关停请求单元（shutdownRequest）读取退出来源 → 逆序关停（APP-3 §4.2 闭环）
  // 输入契约：AppRuntimeState 已由 APP-3 填充冻结（句柄集合只读；本叶仅写 shutdownRequest 单元）

=== 消费面（内部，签名级）===
fn PumpPlatformEvents() -> void          // Core 平台队列排空 → 分发（事件泵，帧尾）
fn CollectExitRequest(source: ExitSource) -> void   // 三来源统一收集；重复请求幂等
fn ApplySuspension(suspended: bool) -> void         // AP-ARB-2 全挂起固定序列（无策略分支）

type ExitSource = Normal | EditorRequestExit | WindowCloseRequested | PluginRequestExit
type ShutdownRequest { requested: bool; source: ExitSource; fatal: bool }
  // app_runtime_state.h 内单元；装配期 APP-3 初始化为未请求；运行期唯一写者=本叶（§4.3）
错误码归因：本叶不产出错误码（App 段 0x000A 预留；稳态无错误路径——异常均转关停请求）
```

## 3. 数据模型（所有权、生命周期、指针/引用约束）

- 自有状态：退出请求幂等标志（requested 单元互斥写）、挂起态布尔、watchdog 计时态（Tag=Temp/装配期后常驻 ≤1KB——父详设 §6 App 自身内存 ≤1MB 预算内）；
- **运行态句柄集合**：只读消费（装配态冻结）；**唯一可写字段 = shutdownRequest 单元**（单写者=本叶、单读者=APP-3，release/acquire 时序约束——§4.3）；
- **所有权**：不拥有任何模块对象（生命周期归 APP-3）；对 EditorPlayModeChanged 等事件仅消费订阅；
- **禁止持有**：模块 internal 指针、EngineConfig 引用（仅消费运行态移交的配置面快照）、RAHI 句柄、窗口原生句柄；稳态禁止通用堆分配（帧内一切临时走 FrameArena/池——MEM-R05/X11）。

## 4. 关键流程时序（初始化 / 更新 / 异步 / 销毁）

### 4.1 初始化与移交

```
APP-3 阶段 5 填充 AppRuntimeState（句柄集合 + 配置面快照 + shutdownRequest=未请求）
  → 单向移交 → 本叶 RunMainLoop 进入稳态（无自设初始化；一切就绪前提由装配序保证）
```

### 4.2 每帧序列（v1.1：v1-frozen 骨架不变 + 逐帧驱动归属落定补齐——2026-11-29 架构收口修订；父详设 §2 主循环段）

```
BeginFrame → Profiler.BeginFrameSample（帧界通知，[Game] 微秒级——无 Profiler 构建经
  PROF_GUARDED 空展开零开销）→ 输入聚合（Input 快照聚合——Input 公共面）
  → Localization Update（LC-6 服务注入面逐帧驱动步；注入槽为空 = 跳过）
  → EditorTick（可见态；editorEnabled=false 时经 EditorSetVisible(false) 裁剪路径零 ImGui
  开销；构建裁剪（GE_WITH_EDITOR=OFF）整步不编入）→ Network.Update + PollMessages
  （NW-8 每帧固定入口——NW-ARB-9 静态边直调，App 网络驱动唯一落位）→ StreamingSys.Update
  （ST 请求派发逐帧驱动——服务注入面；注入槽为空 = 跳过）→ RunSystems(三阶段；Animation
  AN-2 SyncSettle 的 S1/S2 flush 段驱动与 UI layout_system 均经 RunSystems 系统驱动，
  App 零直调) + Physics.Step → OnUpdate（插件，经运行态回调通道调用——通道以运行态回调
  指针承载，不新增 APP-4→APP-3 叶边、不 include game_module_abi.h）
  → Animation::Update③（SyncSettle 收尾段驱动——AN-2 编排第③项，App 逐帧调用位）
  → Audio::Update（AU-7 三步——排空回写/镜像刷新/Stats；Null 后端与注入失败禁用态跳过）
  → 场景事务轮询（Scene 公共只读查询面——split_L1 v1.2 变更单口径）→ 渲染执行（Compile+Execute；
  提取属 PreRender/S2 内——RD-ARB-6 方案 A 现状口径，P2-7）→ Profiler.EndFrameSample
  → EndFrame → 平台事件泵 → 退出判定（幂等标志 + 挂起态检查）→ 达成则写 shutdownRequest
  并返回（交 APP-3 执行逆序关停）
```

**帧驱动归属表（v1.1 落定，逐帧推进服务的驱动位核对——2026-11-29 收口修订）**：

| 服务 | 驱动模型 | 驱动位 | 未启用/注入缺失时 |
|---|---|---|---|
| Profiler | App 直调帧界通知 | BeginFrame 后 BeginFrameSample / EndFrame 前 EndFrameSample（PROF_GUARDED 空展开） | 裁剪构建整体不编入 |
| Input | App 直调聚合 | 输入聚合步（本叶既有） | Input::Init 失败 → 空快照继续 |
| Localization | 服务注入 + App 直调 | LC-6 Update（语言切换提交在语言切换请求置位的下一帧 Update 步落定——LC 模块口径） | 注入槽空 = 跳过 |
| Editor | App 直调 Tick | EditorTick 步 | 隐藏态走 EditorSetVisible(false) 裁剪路径；构建裁剪整步不编入 |
| Network | 静态边 App 直调 | Network.Update + PollMessages（每帧固定入口） | NW-8 静态边不裁剪（列入 App 链接集） |
| Streaming | 服务注入 + App 直调 | StreamingSys.Update（请求派发位） | 注入槽空 = 跳过（App 空转步） |
| Animation | RunSystems 系统驱动 + App 编排调用 | AN-2 S1/S2 flush 段经 RunSystems；Update③ 收尾段在 OnUpdate 后 | Init 失败 → 上报禁用，跳过 |
| UI | RunSystems 系统驱动 | layout_system 经 RunSystems（order<1000 PreRender 时序） | 组件未注册则系统空转 |
| Audio | App 直调 | Audio::Update（混音执行在 [Audio] 侧经设备回调驱动，与帧边界无绑定） | Null 后端静音降级 + 禁用态跳过 |
| ECS/Physics | App 直调 | RunSystems 三阶段 + Physics.Step | 不可裁剪（核心面） |
| Scene/Renderer | App 直调 | 场景事务轮询 + 渲染执行 | 不可裁剪 |

> 驱动位裁决口径：凡走 ECS 系统驱动的服务（Animation 系统段/UI）App 不直调其系统实现，仅调模块编排入口；凡模块生命周期文档登记"每帧固定入口"的（NW-8 Update/PollMessages、AU-7 Update、LC-6 Update、ST Update）落位如上，与各模块 lifecycle §4.2 逐帧链一致。

### 4.3 退出收集与**关停传输机制落定（split_L1 §4 待办闭环）**

```
三来源统一收集（帧边界处置，帧中到达只入队标志）：
  EditorRequestExit（Editor 事件）/ WindowCloseRequested（平台事件消费侧）/
  插件 RequestExit（IGameModule 经运行态透传通道）
幂等：任一来源置位后重复请求直接忽略（CollectExitRequest 无重入副作用）
落定——方案 A（运行态关停请求单元置位）：
  帧边界统一置位 app_runtime_state.h 内 shutdownRequest{requested;source;fatal}
  （release 语义）→ RunMainLoop 返回 → APP-3 acquire 读取 → ExecuteShutdownSequence
  （APP-3 §4.2 触发点闭环）
  理由：① 确定性——关停只发生在帧边界，杜绝帧中重入逆序（THR-R09 前提）；
  ② 与依赖边集兼容——传输经模块级契约头，不新增 APP-4→APP-3 直接调用边；
  ③ 单写者单读者，无总线订阅/退订生命周期问题。
  落选——方案 B（事件总线投递）：Core 总线投递为异步语义，APP-3 订阅回调若直接执行关停
  = 帧中重入（违反逆序前提）；若延迟至帧边界则仍需字段承载，退化为 B=A+总线开销，
  引入双路径漂移风险。→ 不采用。
watchdog 超时：Fatal 日志 + shutdownRequest{fatal=true}（ExitCode=3 由 APP-3 映射）——
  触发侧在本叶，执行侧 APP-3（父详设 §4/§5 口径）
```

### 4.4 平台生命周期消费（AP-ARB-2：全挂起，无策略分支）

```
AppSuspended → ApplySuspension(true) 固定序列：Renderer 停产帧 + RAHI 重建路径（经 Renderer
  公共接口）→ Physics 暂停步进 → Job 系统低功耗 → 帧循环空转（仅事件泵+退出判定）
AppResumed → ApplySuspension(false) 固定逆序列恢复
EditorPlayModeChanged 消费：执行系统调度集切换（编辑器系统 ↔ 游戏系统）——时序在
  Scene SnapshotWorld 之后（Editor §4 快照先行口径，消费登记闭环③）
```

### 4.5 销毁

本叶无独立销毁路径：RunMainLoop 返回即终结（关停由 APP-3 执行）；订阅关系随 Core 总线关停段统一清理。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 帧内模块 Tick 返回失败类结果 | 记日志继续下一帧（单帧失败不升级；连续超阈值 → shutdownRequest{fatal=true}——阈值文档化） | 优雅关停 |
| watchdog 超时 | Fatal 日志 + fatal 关停请求（ExitCode=3，执行归 APP-3） | 不经崩溃路径（P2-2） |
| 挂起态收到 WindowCloseRequested | 置位退出标志，恢复后于帧边界处置（不跨挂起边界执行关停——时序确定性） | 文档化 |
| 重复退出请求 | 幂等忽略（首个来源生效） | — |
| 事件泵队列溢出（输入风暴） | 有界批量排空 + 余量结转下一帧（策略见 §9 APP4-T3），不丢弃关闭/挂起类控制事件 | 帧预算保护 |
| 挂起中被 OS 杀进程 | 无法拦截（OS 行为）；恢复路径 = 冷启动 + 存档（游戏层） | 文档化（父详设 §5） |
| 消费回调异常（≤16ms 超限） | 违约打点告警 + 超限工作移入 Job（THR-R08 有界；单帧不中断） | 观测 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| App 侧固定开销 | **≤0.1ms/帧**（事件泵 + 退出判定 + 顺序调用） | 其余全为模块消耗（父详设 §6） |
| 生命周期回调处置 | ≤16ms/次（THR-R08） | 超限移 Job |
| 复杂度 | 每帧 O(订阅事件数 + 队列事件数) | 无嵌套编排、无遍历容器 |
| 内存 | 稳态零通用堆分配（FrameArena/池）+ 常驻 ≤1KB | X11 / MEM-R05 |
| 热点 | 无（纯顺序调用层，无计算） | 事件泵批量排空为唯一可调节点（APP4-T3） |

**压测验收**：前后台切换 100 次无泄漏无崩溃（移动端）；稳态 0 分配打点（MEM-R05）；60fps 下 App 侧开销打点 ≤0.1ms；输入风暴（每帧 >1 万事件）帧预算不超 1ms；退出三来源 1000 次随机序触发幂等正确。

## 7. 序列化/持久化规则

无。挂起态、退出标志均为易失运行态（不持久化）；App 无持久化格式（父详设 §7），本叶亦不触碰清单/命令行（APP-2 面）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 帧循环驱动正确性（FrameTime 传播逐段断言）；每帧序列顺序断言（与父详设 §2 主循环段全等）；挂起→复产固定序列生效 |
| 边界 | editorEnabled=false 裁剪态帧循环（EditorTick 跳过路径）；挂起态帧空转（仅事件泵+退出判定）；事件泵余量结转；PlayMode 切换 100 次时序稳定 |
| 异常 | 三来源退出统一收集正确；重复退出请求幂等；watchdog 超时 → fatal 请求 → APP-3 ExitCode=3；挂起中 CloseRequested 恢复后处置 |
| 时序 | PlayModeChanged 消费在 Scene SnapshotWorld **之后**断言（快照先行口径）；shutdownRequest 置位后 APP-3 才观察（release/acquire 时序断言） |
| 并发 | 平台回调线程入队 vs 主线程消费无竞态；退出请求多来源同时到达（并发置位互斥）；单线程主循环断言（帧内全部 [Game]） |
| 合规 | RAHI 符号零引用（挂起/复产经 Renderer 公共接口扫描）；任何模块 Shutdown 方法零直调（关停执行权归 APP-3——扫描）；engine_config.h 零 include（无 APP-4→APP-2 边）；稳态 0 堆分配打点（MEM-R05）；回调 ≤16ms 违约打点 |

## 9. 待权衡候选方案清单

| # | 决策点 | 候选方案 | 说明 |
|---|---|---|---|
| APP4-T1 | RunMainLoop 公共入口声明归属 | A=并入模块级 `app_runtime_state.h`（当前落定，维持契约头三件套口径）／B=新增第四个模块级契约头 `app_mainloop.h` | 与 APP-3 §9 APP3-T4 同点联动；**✅ 叶内自决放行（2026-11-28 guardian 评审）：维持方案 A 落定，不新增第四契约头** |
| APP4-T2 | **关停传输机制**（split_L1 §4 待办） | A=运行态关停请求单元置位（当前落定，§4.3，与 APP-3 §4.2 触发点闭环）／B=事件总线投递（已论证落选：帧中重入或退化双路径） | 已落定 A；app_runtime_state.h 字段级写入语义划分（本叶写 shutdownRequest、读句柄集合）为对 split"只读消费"口径的细化，**✅ 叶内自决放行（2026-11-28 guardian 评审）：确认划分口径，不立新工单**（备查：与 APP3-T1 同一确认项） |
| APP4-T3 | 平台事件泵排空策略 | A=每帧全排空（简单，但输入风暴可饿帧预算）／B=有界批量（如 64 条/帧，控制类事件插队直通，余量结转） | 倾向 B（§5 已按 B 描述降级路径）——**✅ 叶内自决放行（2026-11-28 guardian 评审）**：压测数据驱动定案，随实现阶段定案 |
| APP4-T4 | 帧循环对 Scene 公共查询面的依赖缺口（**已闭环——split_L1 v1.2 变更单**） | A=split_L1 §3 APP-4 依赖列补 Scene（**采纳**：仅公共只读查询面——场景事务轮询）／B=轮询改经 ECS 通道（未采纳） | 已闭环（split_L1 v1.2 变更单）：依赖列补 Scene 仅限只读查询面，同步声明禁止 Asset 全符号；本行存档，不再提交核对 |
