# Editor 模块详细设计（轻量版：装配流程 + 生命周期为主）

> 文档版本：v1.4（2026-11-29 架构收口修订批：新增 §10 构建裁剪与运行时隐藏（GE_WITH_EDITOR 构建期开关归属 + 三配置口径）；**用户直接授权修订批，待 guardian 事后复核**；v1.3 = 2026-11-28 ED-ARB-4 回填）　评审状态：**通过**（架构收口官 R2 复审，2026-11-27）
> 上位文档：[01 模块DAG](01_modules_dag.md) · [03 宪法](03_constitution.md)（DEP-R07）· [02 分层契约](02_layers_contracts.md) §3
> 轻量版说明：编辑器为纯消费层，接口面刻意最小；本详设聚焦装配/生命周期/隔离边界，面板内部设计随 M6 迭代（不冻结）。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | 不通过 | P1×3（Play 时序矛盾 / 物理调试线框承接断链 / EditorContext 注入不完整）+ P2×5 + 新工单 ED-ARB-4 |
| R2 | **通过** | P1/P2 全部落实；非阻塞挂账 ED-ARB-4 已收口（2026-11-28 决议方案 A，§2/§4 已回填，归档见 docs/arbitration_records/ED-ARB-4.md）；EditorInit 预算行已补（App 算式系数出处） |

---

## 1. 模块定位与边界

### 1.1 单一职责
ImGui 停靠式编辑器：层级/Inspector/资产浏览器/控制台/性能面板/Gizmo/Play-In-Editor。**引擎第一个用户**——只用各模块公共接口，不开后门。

### 1.2 明确不做什么（边界裁剪）
- 不依赖 RAHI（DEP 边；拾取/线框经 Renderer 调试接口）；
- 不做 Undo/Redo 数据模型本身（命令栈在 Editor，变更经 ECS CommandBuffer——语义可回滚）；
- 不做资产导入 UI 逻辑（assetc 工具层职责；浏览器仅触发导入请求）；
- **承接物理调试线框**（Physics §1.2 职责闭环）：编辑器物理视图消费 Physics 只读查询态与
  QueryPhysicsStats，经 Renderer DebugDraw 通道绘制（Editor→Physics 与 Editor→Renderer
  均为合法边，不触碰 Physics→Renderer 禁边）；
- 不做运行时性能敏感路径（DEP-R07 边界内自居）；
- 不直接修改物理体/Jolt 状态（经 ECS 组件 Payload + Scene 序列化路径，与运行时一致）；
- **不直接接触窗口原生句柄**（ED-ARB-4 方案 A：窗口绑定一律经 Core 白名单目录绑定封装 API 获取）。

### 1.3 依赖上下（对照 DAG）
- **本模块依赖**：Renderer、Physics、Scene、Asset、ECS、Core、Math（顶层合法全依赖，无 RAHI）；
- **允许依赖本模块**：App（唯一）；
- **禁止的跨模块调用**：无禁止上游（顶层），但 ImGui 符号仅限 `src/editor/` 与 Core 调试覆盖层白名单（DEP-R07 [AUTO]）；RAHI 符号零引用；窗口原生句柄零直取（经 Core 封装 API，ED-ARB-4）。

---

## 2. 对外 API 契约（刻意最小）

> 线程标注：全部 [Game]（编辑器与 Game 线程同帧运行）。ABI 档位：Shutdown/SetVisible/Tick 签名 v1-frozen；EditorInit 整体 **v1-frozen**（v1-evolving 挂起冻结解除：ED-ARB-4 已于 2026-11-28 决议方案 A——windowBinding 经 Core DEP-R07 白名单目录绑定封装 API 获取，授权点经 authorization_lists 登记，归档见 docs/arbitration_records/ED-ARB-4.md）；面板类 v1-evolving。

```
fn EditorInit(EditorContext) -> Result<void>         // [Game]；装配期由 App 注入，服务注入通道③（API-R05）
type EditorContext {
  worldServices: IWorldServices（ECS 公共接口注入，非裸 World*——API-R01/R06 口径：
                  注入的接口引用有效期至 EditorShutdown，禁止缓存其内部指针）
  sceneServices: ISceneServices                       // 同上
  assetServices: IAssetServices                       // 同上
  rendererServices: IRendererServices                 // 同上（拾取/DebugDraw/视口）
  physicsServices: IPhysicsServices                   // 同上（只读查询态/QueryPhysicsStats）
  inputServices: IInputServices                       // [Game] 输入消费通道（编辑器优先权窗口态）
  windowBinding: 经 Core DEP-R07 白名单目录绑定封装 API 获取（ED-ARB-4 方案 A，2026-11-28 决议；
                  Editor 不直接持有窗口原生句柄，ImGui 平台后端绑定仅消费 Core 封装抽象）
}
fn EditorShutdown() -> void                          // [Game]；THR-R09 编辑器段
fn EditorTick(const FrameTime&) -> void              // [Game]；每帧 ImGui 绘制（P2-4：退出统一走
                                                     //  EditorRequestExit 事件，返回值通道移除）
fn EditorSetVisible(bool) -> void                    // [Game]；编辑器整体显隐（裁剪态零 ImGui 开销）
事件订阅（消费）：TransitionDone/Failed、AssetReloaded、StatsBudgetBreach、SwapchainRecreated
事件发布（经 Core 总线）：EditorSelectionChanged、EditorPlayModeChanged、EditorRequestExit
错误码归因（P2-1）：EditorInit 失败复用 Core 通用段 0x0001_0002 InvalidParam（缺哪个模块具名
  报告进 message）；0x0009 Editor 段预留（首版无自有错误码）
```

> **v1.4 注记（宪法 v1.4）**：激活相机集由 Editor 维护（SetActiveCameras/GetActiveCameras，编辑器视口/预览相机切换时调用）——经既有 Editor→Renderer DAG 边（IRendererServices）调用，**无新增边**。

**Play-In-Editor 契约**（引用 Scene §2.4；P1-1 统一时序）：进入播放 = **Scene SnapshotWorld（先）**
→ App 切系统调度集（游戏系统启用）→ 播放（游戏系统全速）→ 退出 = RestoreWorld（单 CommandBuffer
原子事务）；物理/渲染态重建。播放期编辑器自身变更被锁定（面板只读态）。**快照必须先于游戏系统
启用**——顺序颠倒将污染快照语义。

**面板清单**（v1-evolving，不冻结）：Hierarchy / Inspector / AssetBrowser / Console /
PerformancePanel（读 QueryStats 族）/ **PhysicsDebugView（物理调试线框：消费 IPhysicsServices
只读查询态，经 IRendererServices DebugDraw 绘制——P1-2 承接 Physics §1.2 职责）** /
Gizmo（拾取服务）。

---

## 3. 数据模型

- 编辑器自有状态：选中集（Entity 句柄集，≤1024）、命令栈（Undo 队列，≤256 步）、面板布局配置（.keditor 布局文件，internal）；
- 所有权：全部状态归 Editor（Tag=Editor）；对引擎数据的引用一律 Entity/Asset 句柄；
- **禁止持有**：World 内部指针、组件指针缓存跨同步点（与运行时同规）、RAHI 句柄、窗口原生句柄（windowBinding 经 Core 白名单目录绑定封装 API 获取，ED-ARB-4 方案 A）。

## 4. 关键流程时序

```
初始化（App 装配段）：EditorInit（注入最小接口集）→ ImGui 后端绑定窗口——经 Core DEP-R07
  白名单目录绑定封装 API 获取 windowBinding（ED-ARB-4 方案 A，2026-11-28 决议）→ 面板注册
每帧（App 主循环内，[Game]）：
  EditorTick：ImGui 新帧 → 面板绘制（消费事件/查询统计）→ 选中/变更命令 → CommandBuffer 入队
  → 变更与游戏系统共用 ECS 同步点（S1/S2）flush（编辑器不设独立同步点）
Play 切换（P1-1 快照先行）：EditorPlayModeChanged 事件 → Scene SnapshotWorld →
  App 切系统调度集（编辑器系统暂停/游戏系统启用）→ 播放 …→ RestoreWorld → 编辑器系统恢复
关停（THR-R09 编辑器段）：面板状态保存 → 取消活跃编辑操作 → ImGui 后端解绑 → EditorShutdown
```

## 5. 异常与失败路径

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| EditorInit 接口注入不完整 | Result InvalidParam（缺哪个模块具名报告） | 编辑器禁用，运行时游戏不受影响（App 裁剪路径） |
| 面板崩溃风险（ImGui 断言） | 开发构建 DEBUG 断言；面板级 try-catch 边界（桌面异常构建）→ 单面板禁用 | **进程级崩溃不隔离**（同进程方案，07 D6/ARB-D05 已知风险）；面板禁用是唯一软隔离 |
| RestoreWorld 失败 | 保持播放前状态（Scene §5），弹窗可重试 | — |
| 选中实体悬亡 | 句柄代际校验 → 清除选中 + 无告警（正常场景操作） | — |
| 布局文件损坏 | 重建默认布局（internal，无兼容承诺） | — |

## 6. 性能预算与约束

| 项 | 预算 | 说明 |
|---|---|---|
| EditorInit（装配） | ≤100ms（App §6 装配总预算算式的 Editor 系数出处） | ImGui 后端绑定+面板注册 |
| EditorTick（编辑态，不可见游戏） | ≤3ms/帧 @1 万实体（Hierarchy+Inspector 典型布局） | 消费 Game 线程份额（PERF-R02 的 37.5%）——开发期可接受，发布包裁剪 |
| EditorTick（播放态） | **≤1ms/帧**（与游戏系统共享 PERF-R02 8ms 总账——P2-3 口径；超限收紧面板更新频率） | MEM-R05：播放态 EditorTick 位于稳态路径，**稳态 0 堆分配**（面板复用 FrameArena/池，P2-2） |
| EditorSetVisible(false) | 裁剪态 ≤0.1ms/帧 | 事件订阅保留，绘制全跳过 |
| 编辑器常驻内存 | ≤128MB（ImGui 字图集+命令栈+面板状态） | Tag=Editor |
| 选中集/命令栈 | O(1) 增删 / O(栈深) 回滚 | — |

**性能风险点**：Hierarchy 全量遍历 @10 万实体——分页+过滤（面板内部策略，不冻结）；Inspector 每帧重读组件——脏标记优化（M6+）。**压测验收**（M6）：1 万实体编辑操作全程 ≥60fps；裁剪态零 ImGui 符号调用（扫描）；Play 切换 100 次内存无增长。

## 7. 序列化/持久化规则

- 编辑器自有持久化仅两项：面板布局（.keditor，internal 无兼容承诺）与编辑器偏好设置（internal）；**场景/Prefab 持久化全部经 Scene 格式**（0x0003），编辑器不发明自有场景格式；
- 命令栈不持久化（会话级）。

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 装配 | 接口注入完整性校验；重复 Init 拒绝；无编辑器构建（裁剪态）编译运行 |
| Play | 快照→播放→还原全等；播放期编辑锁定；切换 100 次稳定性 |
| 选中 | 悬亡句柄清除；多选上限；跨场景切换清空 |
| 变更 | 命令入队→同步点生效；Undo 栈回滚语义；越界 Undo 拒绝 |
| 性能 | §6 压测项 |
| 合规 | ImGui 符号白名单扫描（DEP-R07）；RAHI 符号零引用；窗口原生句柄零直取（经 Core 白名单目录绑定封装 API，ED-ARB-4 方案 A 合规用例）；EditorTick 在 [Game] 线程断言 |
| 物理视图 | 物理调试线框绘制路径零 Physics→Renderer 符号（Editor 直调两模块，P1-2 合规用例）；播放态稳态 0 分配打点（MEM-R05） |

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| ED-ARB-1 | 编辑器崩溃隔离（同进程维持 vs 独立进程/子面板隔离） | ARB-D05 / 07 D6 | M6 同进程起步；崩溃频率数据驱动复议 |
| ED-ARB-2 | Gizmo 拾取实现归属：Editor 直调 Physics Raycast（合法依赖边，直查世界）vs 经 IRendererServices 屏幕空间拾取（GPU 拾取） | 新增 | Raycast 是 Physics 公共 API（Physics §2.3），Editor 直调无需中转；两案取舍归仲裁 |
| ED-ARB-4 | ImGui 平台后端绑定的窗口原生句柄授权（guardian 工单）：A=Core 在 DEP-R07 白名单目录提供绑定封装 API（扩展 authorization_lists 登记 Core 内部授权点）vs B=绑定上移 App 薄壳（扩名单含 App）vs C=authorization_lists 直加 Editor（ARB-D06 宪法变更） | guardian / DEP-R07 / API-R01 | ✅ **已决议**（2026-11-28，ue-arch-reference 对标非人工仲裁，按方案 A 放行；B/C 违反 DEP-R03/API-R01 不进入仲裁；归档见 docs/arbitration_records/ED-ARB-4.md） |
| ED-ARB-3 | 编辑器运行帧率与渲染帧率解耦（编辑器 30Hz 节流省电） | 新增 | 影响手感；M6 观测后定 |

## 10. 构建裁剪与运行时隐藏（v1.4 新增，2026-11-29 架构收口修订）

**构建裁剪开关** = 构建系统目标选项 `GE_WITH_EDITOR`（构建期常量，非 EngineConfig 运行时字段——EngineConfig 只承载 editorEnabled 运行时开关，两者正交）。Editor 链接边（App→Editor 静态链接）与注册入口（EditorInit 注入面）**均归编辑器构建独有**：裁剪构建下 App 不链接 editor 目标与 ImGui 对象代码、装配阶段 4 条目编译期条件化剔除（App 对 Editor 符号零引用）、EditorInit 注册入口不登记、dag_edges 中 App→Editor 边不存在（engine_rules.yaml `build_profiles` 口径，校验 Agent 按 GE_WITH_EDITOR 取边集）。

**三配置口径**：

| 配置 | 依赖 | 入口 | 执行路径 |
|---|---|---|---|
| 带编辑器且可见（editorEnabled=true 且可见态） | App 链接 editor 目标（含 ImGui，经 DEP-R07 白名单）；注入 IWorldServices/ISceneServices/IAssetServices | EditorInit（装配阶段 4，服务注入通道③）+ EditorTick | 每帧 EditorTick 全量（ImGui 新帧→面板绘制→变更命令→S1/S2 flush）；§6 预算全档生效 |
| 带编辑器但隐藏（editorEnabled=true 且 EditorSetVisible(false)） | 同上（对象代码全编入） | EditorInit/Tick 照常调用 | EditorTick 走裁剪态路径（≤0.1ms：绘制全跳过、事件订阅与 B/C 状态逻辑保留）；**运行时隐藏仅控制可见性与帧内工作，不改变链接与符号面** |
| 构建时完全移除（GE_WITH_EDITOR=OFF） | App 不链接 editor/ImGui——**无 Editor/ImGui 对象代码条件下完成 App 链接与启动**；dag_edges 无 Editor 边、DEP-R07 白名单校验按无 Editor 面执行 | EditorInit 注册入口不登记（装配阶段 4 条目剔除，APP-3 §4.1.2） | 帧循环不含 EditorTick 步；editorEnabled 运行时字段无消费者（App 装配不读 Editor 面） |

裁剪构建的验收（M6 对应里程碑）：无 Editor 构建链接成功 + 启动冒烟（08_roadmap M6 首次集成验证项）。
