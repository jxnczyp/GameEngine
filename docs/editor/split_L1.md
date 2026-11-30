# Editor 模块 · 第一层拆分文档（split_L1）

> 上位文档：[editor_module_detailed_design.md](../editor_module_detailed_design.md) v1.3（评审 R2 **通过**；ED-ARB-4 已决议方案 A 回填；v1.4 激活相机集维护义务注记在册）
> 依赖规则权威：[global_deps.md](../global_deps.md) v1.4 编辑器段（`editor: [renderer, physics, scene, animation, input, profiler, asset, ecs, core, math]`）
> 层契约：[02_layers_contracts.md](../02_layers_contracts.md) §3
> 拆分者：module-splitter　状态：**v1.0，guardian 收口评审【通过】（2026-11-29）**
> 拆分文档随叶子冻结落卷（2026-11-29，批次 3）一并冻结
>
> **依赖面澄清注记（提交 guardian 首查项）**：split 任务单中转述的依赖面 `editor:[core,asset,scene,renderer,ecs]` 与 global_deps.md v1.4 权威登记行不一致（后者为完整 10 依赖集，且与详设 §1.3 一致）。本文档一律以 **global_deps.md v1.4 文件行为准**；任务单转述疑为旧版快照，请 guardian 核对任务单来源并同步，不影响本层拆分结构（叶子依赖均落在 v1.4 集合内，为最严格子集）。guardian 裁决：以 global_deps.md v1.4 权威行（10 依赖集）为准，任务单转述系旧快照，已由 orchestrator 更正来源。
>
> **文档形态说明**：按任务要求"自顶向下拆分至叶子"，本文档一次到位：L1 组（非叶子）与其下钻叶子全部在本文档落地，**不另立 split_L2**（下钻叶均已 ≤500 行且边界稳定，拆分者裁量入档；guardian 若判某组仍需独立 L2 文档，再行拆出）。

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1 —— Editor = ImGui 停靠式编辑器（引擎第一个用户，只走公共接口）；详设轻量版聚焦装配/生命周期/隔离边界，面板内部设计随 M6 迭代不冻结，故拆分落点在**装配/状态/接缝/面板分组**四条轴上。
2. **天然断层**（按"数据/职责"切分，不按 UI 面板随意切分——面板清单虽来自 §2，但每叶的切分理由是各自独立的数据源与职责面，非面板外观）：
   - **生命周期/装配轴**（§2 v1-frozen EditorInit + §4 时序 + §5 失败路径）：壳编排、ImGui 后端绑定（ED-ARB-4 方案 A 唯一落位点）、面板注册/布局持久化——三件事共享装配期与关停期生命周期，组为 ED-A，内部再按"编排 / 后端 / 注册持久化"切开；
   - **编辑状态数据轴**（§3 编辑器自有状态）：选中集 + 命令栈 + CommandBuffer 入队/同同步点 flush——纯状态核心，**零 ImGui**，独立成 ED-B（裁剪态与播放态锁定的前提是状态核心不背绘制包袱）；
   - **Play 模式控制轴**（§2 Play-In-Editor 契约 + §4 P1-1 快照先行时序）：SnapshotWorld→调度集切换→RestoreWorld 原子事务——时序敏感、状态独立，独立成 ED-C，**零 ImGui**（快照先行红线不允许被 UI 逻辑稀释）；
   - **面板群轴**（§2 面板清单）：Hierarchy / Inspector / AssetBrowser / Console / PerformancePanel 五叶各自数据源不同（场景树 / 组件变更 / 资产事件 / 日志流 / QueryStats），组为 ED-D 逐叶下钻；
   - **视口/相机/Gizmo 轴**（§2 Gizmo + **宪法 v1.4 激活相机集维护义务注记**）：视口与激活相机集维护是渲染接缝数据职责（ED-E1，义务落位叶），Gizmo 交互与拾取是操纵职责（ED-E2，拾取通道待 ED-ARB-2）——两者数据不同（相机集状态 vs 操纵交互），组为 ED-E 逐叶下钻；
   - **物理调试承接轴**（§1.2 承接 Physics §1.2 职责闭环，P1-2）：消费 IPhysicsServices 只读查询态、经 IRendererServices DebugDraw 绘制——双直调接缝独立成 ED-F。
3. **仲裁决议对拆分的影响**：
   - **ED-ARB-4（已决议方案 A，2026-11-28）**：窗口绑定一律经 Core DEP-R07 白名单目录绑定封装 API 获取——落位 ED-A2（后端绑定叶），Editor 任何叶子**零原生句柄直取**；
   - **ED-ARB-2（挂起，未决议）**：Gizmo 拾取实现归属（Physics Raycast 直调 vs IRendererServices GPU 拾取）——两案均为 Editor 合法 DAG 边、均**不新增边**，对拆分结构零影响，仅 ED-E2 依赖列登记"拾取通道待定"；若精细设计期决议落 Raycast 案，ED-E2 增补 Physics 依赖即可，无需改拆分；
   - **ED-ARB-1（挂起）/ ED-ARB-3（挂起）**：崩溃隔离（同进程起步）/ 帧率解耦——均无拆分结构影响；ED-ARB-1 的面板级 try-catch 软隔离边界落位 ED-A3（注册/调度叶）；
   - **宪法 v1.4 注记**：激活相机集由 Editor 维护（SetActiveCameras/GetActiveCameras，经既有 Editor→Renderer 边 IRendererServices，无新增边）——落位 ED-E1，为**义务落位叶**。
4. **粒度务实原则**：详设轻量版，总量预估约 3700~3900 行业务 C++（ImGui 停靠式编辑器常规体量），三组下钻后 13 叶，全部 ≤500 行。

## 2. 子模块总览

### L1 组（本层拆分）

| # | 子模块 | 标记 | 下钻叶数 | 组内合计预估行数 |
|---|---|---|---|---|
| ED-A | 编辑器壳与装配（editor_shell） | 【非叶子，继续拆分】 | 3（A1/A2/A3） | ~800 |
| ED-B | 选中与命令栈（selection_command） | 【叶子，停止拆分进入精细设计】 | —（即叶） | ~380 |
| ED-C | Play-In-Editor 控制器（play_mode） | 【叶子，停止拆分进入精细设计】 | —（即叶） | ~280 |
| ED-D | 功能面板群（panels） | 【非叶子，继续拆分】 | 5（D1~D5） | ~1510 |
| ED-E | 视口与 Gizmo（viewport_gizmo） | 【非叶子，继续拆分】 | 2（E1/E2） | ~530 |
| ED-F | 物理调试视图（physics_debug_view） | 【叶子，停止拆分进入精细设计】 | —（即叶） | ~250 |

合计 ≈ 3750 行。ED-A/ED-D/ED-E 三组下钻叶明细见 §3.2；**全部叶子 ≤500 行，满足停止条件**。

### 下钻叶子总表（13 叶）

| # | 叶子 | 父组 | 标记 | 预估业务 C++ 行数 | ImGui 符号 | 是否豁免 |
|---|---|---|---|---|---|---|
| ED-A1 | 生命周期与装配（lifecycle） | ED-A | 【叶子】 | ~300 | 零 | 否 |
| ED-A2 | ImGui 后端绑定（imgui_backend） | ED-A | 【叶子】 | ~300 | 使用 | 否（ED-ARB-4 已决议方案 A，非豁免项） |
| ED-A3 | 面板注册与布局持久化（panel_registry） | ED-A | 【叶子】 | ~200 | 零 | 否 |
| ED-B | 选中与命令栈（selection_command） | — | 【叶子】 | ~380 | 零 | 否 |
| ED-C | Play-In-Editor 控制器（play_mode） | — | 【叶子】 | ~280 | 零 | 否 |
| ED-D1 | Hierarchy 面板（hierarchy_panel） | ED-D | 【叶子】 | ~380 | 使用 | 否 |
| ED-D2 | Inspector 面板（inspector_panel） | ED-D | 【叶子】 | ~450 | 使用 | 否 |
| ED-D3 | AssetBrowser 面板（asset_browser） | ED-D | 【叶子】 | ~350 | 使用 | 否 |
| ED-D4 | Console 面板（console_panel） | ED-D | 【叶子】 | ~150 | 使用 | 否 |
| ED-D5 | Performance 面板（performance_panel） | ED-D | 【叶子】 | ~180 | 使用 | 否 |
| ED-E1 | 视口与激活相机集维护（viewport_camera） | ED-E | 【叶子】 | ~280 | 使用 | 否 |
| ED-E2 | Gizmo（gizmo） | ED-E | 【叶子】 | ~250 | 使用 | 否（ED-ARB-2 挂起不改结构） |
| ED-F | 物理调试视图（physics_debug_view） | — | 【叶子】 | ~250 | 使用 | 否 |

## 3. 依赖关系

### 3.1 层内依赖图（唯一权威图）

**记法：A→B = A 依赖 B（箭头指向被依赖方）**。层内边集：

```
壳编排链：
ED-A1 (生命周期装配) ──▶ ED-A2 (ImGui后端)     # Tick 内经门面取新帧/解绑
ED-A1 ──▶ ED-A3 (面板注册/布局)                # 注册表消费、裁剪态调度门控
ED-A1 ──▶ ED-B (选中与命令栈)                  # 装配注入 + Tick 驱动 flush 门控
ED-A1 ──▶ ED-C (Play控制器)                    # 装配注入 + Tick 驱动播放态推进

面板构造与调度：
ED-A3 ──▶ ED-D1/D2/D3/D4/D5, ED-E1, ED-E2, ED-F   # 构造面板实例并注册
ED-D*/ED-E*/ED-F ──▶ 模块级契约头 editor_panel.h    # 面板接口唯一定义点（实现侧）
# 注意：面板叶只依赖契约头，不 include ED-A3 —— 文件级 include 无环

状态消费链：
ED-D1/D2/D3 ──▶ ED-B (选中与命令栈)            # 选中消费 / 变更命令入队
ED-E2 ──▶ ED-B (选中与命令栈)                  # 操纵目标 = 选中集
ED-E2 ──▶ ED-E1 (视口相机)                     # 操纵参考系 = 激活相机/视口状态
```

- ED-B、ED-C、ED-F 无层内出边（F 仅模块级依赖；B/C 为纯状态/控制核心）；
- 播放锁定态、编辑器显隐等跨叶通知一律经 **Core 事件总线**（EditorPlayModeChanged 等 §2 已登记事件），不设层内直连边——因此 ED-C 与面板叶之间无层内边；
- 模块级契约头 `editor_panel.h`（面板接口类型唯一定义点）不属于任何叶子私有：ED-A3 注册侧、面板叶实现侧共同依赖，无文件级 include 环。

### 3.2 模块级依赖落位（全部落在 global_deps.md v1.4 editor 允许集内）

| 叶子 | 模块级依赖（DAG 合法边内） |
|---|---|
| ED-A1 | Core（Result/总线/EditorContext 组装） |
| ED-A2 | Core（windowBinding 白名单封装 API）、Input（经 EditorContext 注入的 IInputServices [Game]） |
| ED-A3 | Core（.keditor 持久化原语） |
| ED-B | ECS（CommandBuffer 公共接口）、Core（事件总线）、Math（句柄校验原语） |
| ED-C | Scene（ISceneServices：SnapshotWorld/RestoreWorld）、ECS（还原事务公共面）、Core（事件总线） |
| ED-D1 | Scene（公共只读查询面）、Core |
| ED-D2 | ECS（组件公共面/Payload）、Scene（序列化路径公共面）、Core |
| ED-D3 | Asset（IAssetServices：浏览/导入请求）、Scene（实例化请求面）、Core |
| ED-D4 | Core（日志事件源） |
| ED-D5 | Profiler/Renderer（QueryStats 族公共只读面）、Core（StatsBudgetBreach 事件） |
| ED-E1 | Renderer（**IRendererServices：视口 + SetActiveCameras/GetActiveCameras**）、Core（SwapchainRecreated 事件） |
| ED-E2 | Renderer（IRendererServices，拾取通道待 ED-ARB-2）/ Physics（备选 Raycast 案，两案均合法）、Core |
| ED-F | Physics（IPhysicsServices 只读查询态/QueryPhysicsStats）、Renderer（IRendererServices DebugDraw）、Core |

**零引用红线（模块级，逐叶继承）**：RAHI 符号（详设 §1.3 DEP 边）、窗口原生句柄（ED-ARB-4）、运行时模块反向依赖 editor、**ui 模块全部符号**（editor 依赖集无 ui 边；编辑器面板 ImGui 自绘，与运行时 ui 模块零共享，逐叶登记见 §5）。

## 4. 叶子明细

> 各叶通用登记项：**ImGui 符号 = 零**的叶子，禁止出现任何 ImGui 类型/函数符号（含头文件引用），裁剪态扫描零调用红线由此保证；**ui 边界隔离义务**逐叶登记为"禁止依赖 ui 模块任何符号"。

### 4.1 ED-A 组下钻

#### ED-A1 生命周期与装配（lifecycle）

- **单一职责**：EditorInit/EditorShutdown/EditorTick/EditorSetVisible 四 ABI 入口的编排壳；组装并校验 EditorContext 注入完整性；门控裁剪态与播放态下的每帧调度。
- **职责边界**：
  - 做：EditorContext 注入完整性校验（缺失具名报告进 message，复用 Core 0x0001_0002，详设 §2/§5）、装配期把六类服务引用分发给 A2/A3/B/C 与各面板（有效期至 EditorShutdown，禁止缓存内部指针——API-R01/R06 口径的持有纪律登记）、Tick 编排（不可见态：跳过 A2 新帧与 A3 调度，保留 B/C 状态逻辑与事件订阅——§6 裁剪态 ≤0.1ms 的结构保证；播放态：驱动 B 的 flush 门控与 C 的推进，不绘制面板逻辑之外的动作）、SetVisible 状态维护、关停逆序（面板状态保存→取消活跃编辑操作→后端解绑→Shutdown，THR-R09 编辑器段）、重复 Init 拒绝；
  - 不做：任何面板绘制逻辑、命令语义（ED-B）、播放时序决策（ED-C，本叶只驱动）、ImGui 符号直接触碰（一律经 ED-A2 门面）、窗口绑定（ED-A2）。
- **详设章节映射**：§2 四 ABI + EditorContext、§4 初始化/每帧/关停三段时序、§5 失败路径表第 1 行、§6 EditorInit/裁剪态两行、§8 测试点"装配"类。
- **依赖**：ED-A2、ED-A3、ED-B、ED-C（装配注入与 Tick 门控）；模块级 Core。
- **禁止调用清单**：ImGui 一切符号（**零 ImGui 叶**，经 A2 门面隔离）；RAHI 一切符号；窗口原生句柄与任何原生 API 直取（ED-ARB-4：仅经 Core 白名单封装 API，且本叶连该 API 都不触碰——绑定归 A2）；ui 模块任何符号（**ui 边界隔离义务**）；服务接口内部指针缓存跨 Shutdown；各面板叶子私有头（面板只经 A3 注册表与契约头接触）。
- **预估业务 C++ 行数**：~300（四 ABI 编排 ~140 + 注入校验分发 ~80 + 裁剪/播放态门控 ~80）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

#### ED-A2 ImGui 后端绑定（imgui_backend）

- **单一职责**：ImGui 平台后端与渲染后端在引擎侧的绑定/解绑门面；窗口绑定经 Core 白名单封装 API 获取——**ED-ARB-4 方案 A 唯一落位叶**；本模块内 ImGui 初始化符号的唯一集中点（与面板叶的绘制调用区分：后端生命周期符号只出现在本叶）。
- **职责边界**：
  - 做：EditorInit 段后端绑定（预算 ≤100ms 的主要构成，详设 §6）、输入消费对接（IInputServices [Game] 编辑器优先权窗口态）、每帧 ImGui 新帧供给门面、SwapchainRecreated 时后端重建配合、关停段解绑（§4 THR-R09 段）；
  - 不做：窗口创建/销毁（窗口归 Core 封装层）、面板绘制、任何引擎业务判断。
- **详设章节映射**：§2 windowBinding 字段（ED-ARB-4 方案 A）、§4 初始化/关停段后端两行、§6 EditorInit 预算、§8 合规类"窗口原生句柄零直取"用例执行侧。
- **依赖**：模块级 Core（windowBinding 白名单目录绑定封装 API——authorization_lists 登记点，本叶是 Editor 侧唯一消费点）、Input（IInputServices 经 A1 注入）。
- **禁止调用清单**：PlatformWindow.GetNativeHandle 及一切原生句柄直取（ED-ARB-4 红线，仅 Core 白名单封装 API）；RAHI 一切符号（渲染后端对接仅经 IRendererServices 视口面，若需）；ui 模块任何符号（**ui 边界隔离义务**）；面板私有逻辑；后端状态外泄（ImGui IO/上下文指针不得出本叶门面）。
- **预估业务 C++ 行数**：~300（平台后端绑定/解绑 ~120 + 输入对接 ~90 + 新帧门面/重建配合 ~90）。
- **豁免标注**：无。**ED-ARB-4 已决议口径（方案 A，2026-11-28，归档 docs/arbitration_records/ED-ARB-4.md）：Core 在 DEP-R07 白名单目录提供绑定封装 API；本叶落位不构成【拆分豁免，待仲裁】项，无需收口 Agent 介入；合规用例（§8）须落入本叶精细设计。**
- **标记**：【叶子，停止拆分进入精细设计】

#### ED-A3 面板注册与布局持久化（panel_registry）

- **单一职责**：面板注册表与绘制调度（含面板级 try-catch 软隔离边界——ED-ARB-1 同进程方案下唯一软隔离手段）、.keditor 布局文件与编辑器偏好设置的读写（internal，无兼容承诺）。
- **职责边界**：
  - 做：面板实例构造与注册（层内唯一持有各面板叶构造边的叶子）、按注册序调度面板绘制入口并施加**单面板异常边界**（桌面异常构建 try-catch → 单面板禁用，详设 §5 第 2 行）、布局文件损坏重建默认布局（§5 第 6 行）、关停段触发面板状态保存回调、裁剪态全跳过（配合 A1 门控）；
  - 不做：面板内部逻辑、命令/选中语义、ImGui 上下文管理（A2）、任何业务查询。
- **详设章节映射**：§2 面板清单（v1-evolving）、§4 初始化"面板注册"与关停"面板状态保存"两行、§5 失败路径第 2/6 行、§7 持久化两项、§8 测试点"布局损坏重建"。
- **依赖**：面板契约头 `editor_panel.h`（模块级唯一定义点）与 D1~D5/E1/E2/F（构造边）；模块级 Core。
- **禁止调用清单**：ImGui 一切符号（**零 ImGui 叶**——调度只调面板绘制入口，符号隔离由面板叶自持）；RAHI；ui 模块任何符号（**ui 边界隔离义务**）；布局 schema 兼容承诺（internal 无承诺，禁止引入版本迁移逻辑）；服务接口内部指针缓存。
- **预估业务 C++ 行数**：~200（注册表/调度+异常边界 ~110 + 布局/偏好持久化 ~90）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### 4.2 独立叶子（无父组）

#### ED-B 选中与命令栈（selection_command）

- **单一职责**：编辑器自有状态核心：选中集（Entity 句柄集，≤1024，悬亡代际校验清除）、命令栈（Undo 队列，≤256 步，O(1) 增删/O(栈深) 回滚）、变更命令经 ECS CommandBuffer 入队与同同步点（S1/S2）flush——编辑器不设独立同步点（详设 §4）。
- **职责边界**：
  - 做：选中增删/代际校验/跨场景切换清空/悬亡清除无告警（§5 第 4 行）、命令入队→同步点生效→Undo 回滚语义→越界 Undo 拒绝（§8"变更"类全部）、EditorSelectionChanged 事件发布、播放态/裁剪态下状态核心照常服务（零绘制依赖）；
  - 不做：命令的业务语义定义（各面板/各叶提交，本叶只管栈与队列）、直接写组件状态（只经 CommandBuffer）、播放时序（ED-C）。
- **详设章节映射**：§3 编辑器自有状态前两项、§4 每帧段"选中/变更命令→CommandBuffer 入队→同步点 flush"、§5 第 4 行、§6 选中集/命令栈预算行、§8"选中/变更"两类测试点。
- **依赖**：模块级 ECS（CommandBuffer 公共接口）、Core（事件总线）、Math。层内无出边。
- **禁止调用清单**：ImGui 一切符号（**零 ImGui 叶**——裁剪态与播放锁定态共享本核心的结构前提）；World 内部指针、组件指针跨同步点缓存（详设 §3 禁止项，与运行时同规）；RAHI；ui 模块任何符号（**ui 边界隔离义务**）；独立同步点创建；绕过 CommandBuffer 的任何实体变更。
- **预估业务 C++ 行数**：~380（选中集+代际校验 ~140 + 命令栈/Undo ~150 + CommandBuffer 入队/flush 门控 ~90）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

#### ED-C Play-In-Editor 控制器（play_mode）

- **单一职责**：Play-In-Editor 模式状态机：进入播放 = **Scene SnapshotWorld 先行**（红线：快照必须先于游戏系统启用，顺序颠倒污染快照语义）→ 发布 EditorPlayModeChanged（App 据此切系统调度集）；退出 = RestoreWorld（单 CommandBuffer 原子事务）→ 编辑器系统恢复；播放期编辑锁定态维护。
- **职责边界**：
  - 做：进入/退出两段时序的编排与**顺序红线守护**、EditorPlayModeChanged 事件发布（经 Core 总线，App 是消费方——层内无 App 依赖，符合 DAG）、播放锁定态对外可见性（经事件，不经层内直连——§3.1 无 ED-C→面板边的原因）、RestoreWorld 失败保持播放前状态+可重试（§5 第 3 行，弹窗提示经事件由面板消费）、切换 100 次无增长的状态自持（0 分配打点配合 §6 MEM-R05）；
  - 不做：系统调度集切换本身（App 职责）、物理/渲染态重建（Scene/Renderer 在 Snapshot/Restore 内部职责）、编辑锁定判定以外的编辑干预、任何绘制。
- **详设章节映射**：§2 Play-In-Editor 契约全部、§4 Play 切换段、§5 第 3 行、§6 播放态两行、§8"Play"类测试点全部。
- **依赖**：模块级 Scene（ISceneServices：SnapshotWorld/RestoreWorld）、ECS（还原事务公共面）、Core（事件总线）。层内无出边。
- **禁止调用清单**：ImGui 一切符号（**零 ImGui 叶**）；快照后置的任何实现形态（顺序红线）；RAHI；ui 模块任何符号（**ui 边界隔离义务**）；直调 App/调度集接口（只经事件）；物理体/Jolt 直改（§1.2）。
- **预估业务 C++ 行数**：~280（进入段 ~90 + 退出段 ~110 + 锁定态/失败重试 ~80）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### 4.3 ED-D 组下钻（功能面板群）

> 组级共通登记（五叶逐叶继承）：实现 `editor_panel.h` 契约头接口、由 ED-A3 构造注册；选中消费与变更提交一律经 ED-B（禁直改）；播放锁定态经 EditorPlayModeChanged 事件消费转只读；**ui 边界隔离义务**=禁止依赖 ui 模块任何符号（面板 ImGui 自绘）；ImGui 符号仅限 `src/editor/` 白名单（DEP-R07 [AUTO]）。

#### ED-D1 Hierarchy 面板（hierarchy_panel）

- **单一职责**：场景层级树展示与选择驱动——消费 Scene 公共只读查询面遍历树，点击/多选经 ED-B 提交选中。
- **职责边界**：做：树遍历展示（10 万实体分页+过滤为面板内部策略，M6 迭代不冻结，详设 §6 风险点）、多选提交（上限校验归 ED-B）、重命名/重排等结构变更一律转命令入 ED-B；不做：场景结构直改、World 内部指针持有、组件编辑（ED-D2）。
- **详设章节映射**：§2 面板清单第 1 项、§6 性能风险点第 1 条、§3 状态所有权（对引擎数据只持句柄）。
- **依赖**：ED-B、模块级 Scene（公共只读查询面）、Core、Math。
- **禁止调用清单**：场景结构直改 API（只经 ED-B 命令）；RAHI；ui 模块任何符号（**ui 边界隔离义务**）；服务内部指针缓存；全量遍历不做分页（性能红线落入精细设计）。
- **预估业务 C++ 行数**：~380。**豁免标注**：无。**标记**：【叶子，停止拆分进入精细设计】

#### ED-D2 Inspector 面板（inspector_panel）

- **单一职责**：选中实体组件属性查看与编辑——编辑提交为变更命令入 ED-B（语义可回滚，详设 §1.2 Undo 口径）。
- **职责边界**：做：组件属性面板绘制（每帧重读的脏标记优化 M6+，不冻结）、组件增删/字段编辑转命令、Payload 语义组件（物理等）编辑**只经 ECS 组件 Payload + Scene 序列化路径，与运行时一致**（§1.2 红线）；播放期只读锁定（消费 EditorPlayModeChanged）；不做：物理体/Jolt 直改、Undo 数据模型（ED-B）、命令语义发明（提交方定义、ED-B 管栈）。
- **详设章节映射**：§2 面板清单第 2 项、§1.2 Undo 边界与 Payload 红线、§3 所有权、§6 风险点第 2 条、§8"变更"类提交侧。
- **依赖**：ED-B、模块级 ECS（组件公共面/Payload）、Scene（序列化路径公共面）、Core、Math。
- **禁止调用清单**：物理体/Jolt 状态直改（§1.2）；RAHI；ui 模块任何符号（**ui 边界隔离义务**）；World/组件指针缓存跨同步点；绕过 ED-B 的任何变更提交。
- **预估业务 C++ 行数**：~450（属性视图框架 ~180 + 各类型编辑器 ~200 + 锁定/提交 ~70）。**豁免标注**：无（若精细设计超限，裁剪方向=类型编辑器表外置为数据驱动，届时评估，非本层决策）。**标记**：【叶子，停止拆分进入精细设计】

#### ED-D3 AssetBrowser 面板（asset_browser）

- **单一职责**：资产树/缩略浏览与资产事件消费；导入仅为**触发导入请求**（assetc 工具层职责，详设 §1.2 裁剪项）；拖放实例化经 Scene 实例化请求面转命令。
- **职责边界**：做：资产树浏览（IAssetServices）、AssetReloaded 事件消费刷新、导入请求触发、拖放实例化请求提交；不做：导入 UI 逻辑与导入实现（assetc 层）、资产持久化格式发明（§7：全部经 Scene 格式 0x0003）、场景结构直改。
- **详设章节映射**：§2 面板清单第 3 项、§1.2 导入裁剪项、§4 事件订阅（AssetReloaded）、§7 场景格式红线、§8 事件消费隐含用例。
- **依赖**：ED-B、模块级 Asset（IAssetServices）、Scene（实例化请求面）、Core。
- **禁止调用清单**：导入实现/导入 UI 逻辑；自有资产格式（§7 红线）；RAHI；ui 模块任何符号（**ui 边界隔离义务**）；绕过 ED-B 的实例化直改；服务内部指针缓存。
- **预估业务 C++ 行数**：~350。**豁免标注**：无。**标记**：【叶子，停止拆分进入精细设计】

#### ED-D4 Console 面板（console_panel）

- **单一职责**：日志聚合展示——消费 Core 日志事件源的会话级环形缓冲（独立于 ImGui 的自有状态），经 ImGui 窗口绘制。
- **职责边界**：做：日志环形缓冲（会话级，§7 不持久化）、过滤/清屏、日志事件订阅；不做：日志落盘（§7 命令栈/日志均不持久化）、任何引擎调用。
- **详设章节映射**：§2 面板清单第 4 项、§7 持久化裁剪、§4 事件消费登记。
- **依赖**：模块级 Core（日志事件源）。层内无出边（不依赖 ED-B——只读面板）。
- **禁止调用清单**：文件写入；RAHI；ui 模块任何符号（**ui 边界隔离义务**）；一切下游模块业务调用。
- **预估业务 C++ 行数**：~150。**豁免标注**：无。**标记**：【叶子，停止拆分进入精细设计】

#### ED-D5 Performance 面板（performance_panel）

- **单一职责**：性能只读观测展示——读 QueryStats 族公共只读面 + StatsBudgetBreach 事件展示，纯消费零写。
- **职责边界**：做：QueryStats 族展示、预算超限告警展示（事件订阅）、采样频率控制（播放态 ≤1ms 预算内的面板更新频率收紧项，§6 P2-3 口径）；不做：任何状态写入、profiler 配置变更、业务调用。
- **详设章节映射**：§2 面板清单第 5 项、§4 事件订阅（StatsBudgetBreach）、§6 播放态预算与超限收紧项。
- **依赖**：模块级 Profiler/Renderer（QueryStats 族公共只读面，DAG 合法边）、Core。
- **禁止调用清单**：任何写路径；RAHI；ui 模块任何符号（**ui 边界隔离义务**）；QueryStats 之外的性能符号；服务内部指针缓存。
- **预估业务 C++ 行数**：~180。**豁免标注**：无。**标记**：【叶子，停止拆分进入精细设计】

### 4.4 ED-E 组下钻（视口与 Gizmo）

#### ED-E1 视口与激活相机集维护（viewport_camera）

- **单一职责**：编辑器视口状态维护与**激活相机集维护——宪法 v1.4 义务落位叶**：编辑器视口/预览相机切换时经 IRendererServices 调 SetActiveCameras/GetActiveCameras，激活相机集数据归本叶独有。
- **职责边界**：
  - 做：视口尺寸/渲染目标状态经 IRendererServices 视口面维护、**激活相机集维护（SetActiveCameras/GetActiveCameras 的调用时机与集数据所有权，编辑器视口/预览相机切换驱动）——落位本叶，经既有 Editor→Renderer DAG 边，无新增边**（详设 §2 v1.4 注记）、SwapchainRecreated 事件消费与视口重建（§4 事件订阅）；
  - 不做：渲染提交/RAHI 任何触碰、Gizmo 交互（ED-E2）、场景相机组件的业务修改（经 ED-B 命令路径）。
- **详设章节映射**：§2 EditorContext.rendererServices（视口）+ **v1.4 注记（相机集义务）**、§4 事件订阅（SwapchainRecreated）、§8 合规类（Editor→Renderer 接缝）。
- **依赖**：模块级 Renderer（IRendererServices：视口面 + 激活相机集 API）、Core（事件总线）。层内无出边（被 ED-E2 单向消费）。
- **禁止调用清单**：RAHI 一切符号（DEP 边红线）；窗口原生句柄；ui 模块任何符号（**ui 边界隔离义务**）；绕过 IRendererServices 的任何 Renderer 触碰（接缝红线：**Editor→Renderer 一律经 IRendererServices**）；渲染态直改。
- **预估业务 C++ 行数**：~280（视口状态 ~120 + 激活相机集维护 ~110 + 重建配合 ~50）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

#### ED-E2 Gizmo（gizmo）

- **单一职责**：视口内变换操纵器交互——操纵目标取自 ED-B 选中集，参考系取自 ED-E1 视口/激活相机；拾取实现通道待 ED-ARB-2 决议。
- **职责边界**：做：操纵器绘制与拖拽交互、操纵结果转变更命令入 ED-B（可回滚）、拾取调用（两案均合法边：Editor→Physics Raycast 直调 / 经 IRendererServices 屏幕空间 GPU 拾取）；不做：拾取通道决议（ED-ARB-2 挂起，归仲裁）、选中语义（ED-B）、相机集维护（ED-E1）、物理体直改。
- **详设章节映射**：§2 面板清单第 7 项（Gizmo 拾取服务）、§9 ED-ARB-2、§6 播放态预算内的交互路径。
- **依赖**：ED-B、ED-E1；模块级 Renderer（IRendererServices）或 Physics（Raycast 案——两案均不新增 DAG 边，依赖列按决议落定其一，精细设计期回填）。
- **禁止调用清单**：RAHI；ui 模块任何符号（**ui 边界隔离义务**）；绕过 ED-B 的操纵直改；同时实现两条拾取通道（决议前禁止双通道并存，防接缝漂移）；服务内部指针缓存。
- **预估业务 C++ 行数**：~250（操纵器交互 ~150 + 拾取对接 ~60 + 命令转换 ~40）。
- **豁免标注**：无（ED-ARB-2 挂起只影响依赖列回填，不改拆分结构）。
- **标记**：【叶子，停止拆分进入精细设计】

### 4.5 ED-F 物理调试视图（physics_debug_view）

- **单一职责**：物理调试线框承接叶（P1-2，闭环 Physics §1.2 职责）：消费 IPhysicsServices 只读查询态与 QueryPhysicsStats，经 IRendererServices DebugDraw 通道绘制。
- **职责边界**：
  - 做：物理调试线框数据采集（只读查询态）、DebugDraw 通道提交、播放态稳态 0 分配打点配合（§6 MEM-R05，§8 用例）；
  - 不做：物理状态任何写入、触碰 Physics→Renderer 通道（**合规红线：本叶双直调 Physics 与 Renderer，绘制路径零 Physics→Renderer 符号**——§8 物理视图类合规用例）、碰撞/模拟逻辑。
- **详设章节映射**：§1.2 承接项、§2 面板清单第 6 项、§4 事件消费（QueryPhysicsStats 路径）、§8"物理视图"类测试点全部。
- **依赖**：模块级 Physics（IPhysicsServices 只读查询态/QueryPhysicsStats）、Renderer（IRendererServices DebugDraw）、Core。层内无出边。
- **禁止调用清单**：Physics 非"只读查询态/QueryPhysicsStats"的一切符号；Physics→Renderer 任何符号（禁边红线，合规用例扫描对象）；RAHI；ui 模块任何符号（**ui 边界隔离义务**）；窗口原生句柄；播放态稳态堆分配。
- **预估业务 C++ 行数**：~250（只读采集 ~110 + DebugDraw 提交 ~90 + 0 分配管理 ~50）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

---

## 5. 跨模块接缝登记（模块级，逐叶落位）

| # | 接缝 | 契约 | 落位叶 | 登记要点 |
|---|---|---|---|---|
| S1 | Editor→Renderer 总接缝 | **一律经 IRendererServices**（拾取/DebugDraw/视口/激活相机集） | ED-E1 / ED-E2 / ED-D5 / ED-F | 任何叶禁绕过；RAHI 零引用逐叶继承 |
| S2 | **激活相机集维护义务（宪法 v1.4）** | SetActiveCameras/GetActiveCameras，经 IRendererServices，无新增边 | **ED-E1（义务落位叶）** | 集数据所有权归 ED-E1；ED-E2 消费参考系；切换时机=编辑器视口/预览相机切换 |
| S3 | 窗口绑定授权（ED-ARB-4 方案 A） | Core DEP-R07 白名单目录绑定封装 API | **ED-A2（唯一落位叶）** | Editor 全模块零原生句柄直取；authorization_lists 登记点在 Core 侧 |
| S4 | Editor→Physics 只读接缝 | IPhysicsServices 只读查询态 + QueryPhysicsStats | ED-F | P1-2 承接；零 Physics→Renderer 符号（双直调合规） |
| S5 | Editor→Scene 事务接缝 | ISceneServices：SnapshotWorld（先）/RestoreWorld（原子） | ED-C | 快照先行红线；切换事件经 Core 总线至 App |
| S6 | 变更通道 | ECS CommandBuffer，共用 S1/S2 同步点 | ED-B（唯一入队/flush 点） | 编辑器不设独立同步点；面板叶一律转命令 |
| S7 | 服务注入接缝 | EditorContext 六接口（有效期至 EditorShutdown，禁缓存内部指针） | ED-A1（组装分发） | 注入完整性校验 + 具名报告 |
| S8 | 事件接缝 | 订阅：TransitionDone/Failed、AssetReloaded、StatsBudgetBreach、SwapchainRecreated；发布：EditorSelectionChanged、EditorPlayModeChanged、EditorRequestExit | ED-B（SelectionChanged）/ ED-C（PlayModeChanged）/ ED-A1（RequestExit，P2-4 退出走事件）/ 各消费叶 | 一律经 Core 总线，层内不设通知直连边 |

## 6. 零 ImGui 符号红线与 ui 边界隔离逐叶登记表

> 模块级红线：ImGui 符号仅限 `src/editor/` 白名单（DEP-R07 [AUTO]）；**裁剪态（EditorSetVisible(false)）扫描零 ImGui 调用**（§6/§8）由"零 ImGui 叶 + A1 裁剪门控"结构保证：4 个零 ImGui 叶在裁剪态照常提供状态服务，全部 ImGui 触碰点收敛于 A1 的门控之内。

| 叶子 | ImGui 符号 | ui 模块符号隔离义务 | 精细设计须落实 |
|---|---|---|---|
| ED-A1 | **零** | 禁依赖 ui 任何符号 | 裁剪态门控结构；A2 门面隔离 |
| ED-A2 | 使用（后端生命周期符号唯一集中点） | 禁依赖 ui 任何符号 | ED-ARB-4 合规用例；原生句柄零直取 |
| ED-A3 | **零** | 禁依赖 ui 任何符号 | 面板 try-catch 软隔离边界 |
| ED-B | **零** | 禁依赖 ui 任何符号 | 播放/裁剪态共享结构前提 |
| ED-C | **零** | 禁依赖 ui 任何符号 | 快照先行红线；RestoreWorld 失败提示经事件 |
| ED-D1 | 使用 | 禁依赖 ui 任何符号 | 分页+过滤（10 万实体） |
| ED-D2 | 使用 | 禁依赖 ui 任何符号 | Payload 红线；脏标记 M6+ |
| ED-D3 | 使用 | 禁依赖 ui 任何符号 | 导入仅触发请求 |
| ED-D4 | 使用 | 禁依赖 ui 任何符号 | 缓冲独立于 ImGui 状态 |
| ED-D5 | 使用 | 禁依赖 ui 任何符号 | 播放态更新频率收紧项 |
| ED-E1 | 使用（视口停靠窗口容器） | 禁依赖 ui 任何符号 | **相机集义务（S2）落位实现** |
| ED-E2 | 使用 | 禁依赖 ui 任何符号 | 拾取通道随 ED-ARB-2 回填 |
| ED-F | 使用（面板容器） | 禁依赖 ui 任何符号 | 零 Physics→Renderer 符号扫描；0 分配打点 |

## 7. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 叶子预估行数 ≤500 | ✅ 13 叶最大 450（ED-D2），全部满足停止条件 |
| 是否需要独立 split_L2 | ❌ 不需要（三组下钻已在本文档落地；guardian 如判 ED-A/ED-D 需独立 L2 档再拆出） |
| 循环依赖 | ✅ 无：层内边集 = {A1→A2, A1→A3, A1→B, A1→C, A3→(D1~D5,E1,E2,F), (D1,D2,D3)→B, E2→B, E2→E1}，全部单向；面板叶与 A3 之间经模块级契约头 `editor_panel.h`（唯一定义点）解耦，无文件级 include 环；跨叶通知全走 Core 总线 |
| 依赖落位 vs global_deps.md v1.4 | ✅ 全部叶子模块级依赖落在 editor 允许集 [renderer, physics, scene, animation, input, profiler, asset, ecs, core, math] 内（实际触碰最严格子集：renderer/physics/scene/asset/ecs/core/math/input/profiler；animation 未触碰，无虚登依赖）；**任务单转述依赖面 editor:[core,asset,scene,renderer,ecs] 与 v1.4 权威行不一致，已按 v1.4 文件行执行并登入文档头注记，待 guardian 核对任务单来源** |
| 依赖图一致性 | ✅ §2 总览、§3.1 权威图与 §4 叶子表依赖列一致（记法统一 A→B = A 依赖 B） |
| 豁免项 | **无【拆分豁免，待仲裁】标记**：ED-ARB-4 已决议落位（A2，非豁免）；ED-ARB-2 挂起仅影响 E2 依赖列回填（两案均合法边、不改结构）；强耦合逻辑未强行切割（A1 的 ABI 编排、B 的命令栈闭环、C 的快照时序均为天然不可压小的强内聚块，且均在 500 行内） |
| 零 ImGui 红线 / ui 边界隔离 | ✅ 逐叶登记见 §6；4 零 ImGui 叶 + A1 门控结构支撑裁剪态扫描红线；全模块禁 ui 符号逐叶继承 |
| 详设文档改动 | 未修改 |
| API/时序/代码 | 未设计（仅职责边界、接缝落位与禁止清单；接缝 S1~S8 均引用既有契约，无新 API） |
| 仲裁/注记落实 | ED-ARB-4 方案 A → A2 落位 + 合规用例入精细设计；宪法 v1.4 相机集义务 → E1 落位（S2）；ED-ARB-1 面板软隔离 → A3；ED-ARB-2/3 挂起零结构影响已注明 |

**待办**：本文档 v1.0 提交 engine-architecture-guardian 复审（依赖方向、循环依赖、粒度合理性、任务单依赖面差异核对）；通过后 13 叶进入 module-designer 精细设计，须落实：A1 裁剪态门控与注入纪律、A2 ED-ARB-4 合规用例与白名单 API 消费面、A3 面板 try-catch 边界、B 命令栈/同同步点 flush、C 快照先行红线、D1 分页过滤、D2 Payload 红线、E1 相机集义务实现、E2 拾取通道（随 ED-ARB-2 决议回填）、F 零 Physics→Renderer 符号与 0 分配打点。
