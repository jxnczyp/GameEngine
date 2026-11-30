# ED-E1 视口与激活相机集维护（viewport_camera）· 叶子精细设计

> 上位文档：[split_L1.md](split_L1.md) §4.4 ED-E1（收口评审通过 2026-11-29）· [editor_module_detailed_design.md](../editor_module_detailed_design.md) v1.3 §2 v1.4 注记（宪法 v1.4）· [global_deps.md](../global_deps.md) v1.4
> 叶子状态：v1.0 评审通过+冻结落卷（2026-11-29，批次 3）　预估业务 C++ 行数 ~280（≤500 ✅）
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 EDGZ-W1 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> **硬红线扫描项（§8 逐项对应）**：①ImGui 符号：**使用**（仅视口停靠窗口容器绘制调用，`src/editor/` 白名单，DEP-R07 [AUTO]；后端生命周期符号禁入）；②ui 边界隔离：禁依赖 ui 模块任何符号；③**ED-E1 激活相机集维护义务落位叶（宪法 v1.4，S2）：SetActiveCameras/GetActiveCameras 经既有 Editor→Renderer 边 IRendererServices，无新增边**；④不涉 CommandBuffer（相机集变更非实体变更，不走红面；场景相机组件业务修改仍经 ED-B 命令路径）；⑤不涉 Play 时序（播放态相机集维护策略见 §4.2）；⑥不涉 Physics→Renderer 符号。

## 1. 模块定位与边界

### 1.1 做什么
- 编辑器视口状态维护：视口尺寸/渲染目标状态经 **IRendererServices 视口面**维护（S1 接缝）；
- **激活相机集维护（宪法 v1.4 义务，S2 落位本叶）**：编辑器视口/预览相机切换驱动时，经 IRendererServices 调 SetActiveCameras/GetActiveCameras；**激活相机集数据归本叶独有**（ED-E2 仅单向消费参考系）；
- SwapchainRecreated 事件消费与视口重建配合（S8）；
- 视口停靠窗口容器绘制（ImGui 白名单内，容器归本叶——Gizmo 交互在其内进行但逻辑归 ED-E2）。

### 1.2 不做什么
- 渲染提交/RAHI 任何触碰；Gizmo 交互与拾取（ED-E2）；场景相机组件的业务修改（**经 ED-B 命令路径**，本叶不直改组件）；渲染态直改（一切经 IRendererServices）；窗口绑定（ED-A2）。

### 1.3 允许依赖
- 层内：无出边（被 ED-E2 单向消费——E2→E1 权威边；被 A3 构造注册，契约头接口）；
- 模块级：Renderer（**IRendererServices：视口面 + SetActiveCameras/GetActiveCameras**）、Core（事件总线）——global_deps.md v1.4 editor 允许集内。

### 1.4 禁止依赖（禁止调用清单）
- RAHI 一切符号（DEP 边红线）；窗口原生句柄；**ui 模块任何符号**（ui 边界隔离义务）；**绕过 IRendererServices 的任何 Renderer 触碰**（S1 接缝红线：Editor→Renderer 一律经 IRendererServices）；渲染态直改符号；ED-B 直调之外的场景写路径（相机组件修改只经 ED-B）；服务内部指针缓存跨 Shutdown。

## 2. 对外公开API契约（签名级）

> 线程标注：全部 [Game]。ABI 档位：契约头接口 v1-evolving；相机集维护 API 为 IRendererServices 既有面（宪法 v1.4 注记），本叶为消费落位叶非定义方。

| 签名 | 参数 | 返回 | 约束 |
|---|---|---|---|
| `fn Panel_Draw(ft) -> void` | 帧时间（契约头） | void | [Game]；A3 调度；视口容器绘制 + 视口状态同步 |
| `fn Viewport_SetSize(w, h) -> Result<void>` | 视口像素尺寸 | Ok / Err | [Game]；经 IRendererServices 视口面下发；停靠布局变化时由 Draw 内驱动 |
| `fn Viewport_GetCameraRef() -> CameraRef` | 无 | 激活相机参考系只读视图（E2 消费面） | [Game]；只读；**集数据所有权归本叶**，E2 禁缓存 |
| `fn CameraSet_Activate(cameras: CameraSet) -> Result<void>` | 目标相机集（视口/预览相机切换驱动） | Ok / Err(集无效/句柄悬亡) | [Game]；**Set/Get ActiveCameras 调用落位点**；切换时机=编辑器视口/预览相机切换 |
| `fn CameraSet_GetCurrent() -> const CameraSet&` | 无 | 当前激活相机集只读 | [Game]；诊断/联动只读 |
| `fn Panel_OnPlayModeChanged(payload) -> void` | EditorPlayModeChanged payload | void | [Game]；播放态相机集策略切换（§4.2） |
| `fn Panel_SaveState() -> LayoutState` | 无 | 面板状态（视口布局/预览相机偏好） | [Game]；A3 保存回调 |
| `fn Panel_LoadState(s) -> void` | 状态 | void | [Game]；A3 恢复回调 |

- 错误码：本叶无自有错误码（0x0009 预留）；相机集无效/悬亡复用 Core 0x0001_0002 具名；IRendererServices 视口面 Err 透传；
- ABI 稳定标记：契约头接口 v1-evolving；CameraSet/CameraRef 为本叶定义的句柄级只读视图类型（v1-evolving，M6 随 ED-ARB-2 相邻面收敛）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 数据 | 所有权 | 生命周期 | 指针/引用约束 |
|---|---|---|---|
| **激活相机集（集数据，宪法 v1.4 义务）** | **本叶独有**（Tag=Editor） | EditorInit → Shutdown；切换即重建 | **ED-E2 仅经 Viewport_GetCameraRef 只读消费，禁缓存**；集内实体相机为 Entity 句柄级引用，禁组件内部指针 |
| 视口状态（尺寸/渲染目标引用） | 本叶维护，Renderer 侧持有实际目标 | EditorInit → Shutdown | 渲染目标仅经 IRendererServices 视口面触碰，本叶零 RAHI 句柄 |
| 预览相机偏好（编辑器视口相机状态） | 本叶独有 | 会话级；入 Panel_SaveState | 纯编辑器数据（编辑器自有相机非场景实体时） |
| SwapchainRecreated 重建配合态 | 本叶独有 | 事件触发期 | 重建期间视口下发暂缓 |
| IRendererServices 引用 | A1→A3 注入 | EditorInit → Shutdown | 禁缓存内部指针（API-R01/R06）；S1 唯一触碰面 |

## 4. 关键时序流程

### 4.1 初始化
A3 构造注入（IRendererServices + Core 总线）→ 订阅 SwapchainRecreated / EditorPlayModeChanged → Panel_LoadState（视口布局/预览偏好）→ 初始视口尺寸下发 + **初始激活相机集建立（CameraSet_Activate）**。

### 4.2 每帧更新（Panel_Draw）
①视口容器绘制（白名单内；E2 在容器内交互，本叶只提供容器与参考系）→ ②停靠布局变化 → Viewport_SetSize 下发 → ③**相机集维护**：编辑器视口相机/预览相机切换事件驱动 → CameraSet_Activate（IRendererServices Set/Get ActiveCameras 落位调用）；播放态策略：播放期游戏相机接管为 App/游戏系统职责，本叶维持编辑器视口预览相机集不干预场景相机（如需变更经 ED-B 命令路径，锁定态则拒绝）。

### 4.3 异步/事件
订阅 SwapchainRecreated → 视口重建配合：重建期间暂停视口状态下发 → 重建完成恢复下发 + 相机集重验（悬亡句柄清除后重 Activate）；无自有异步。

### 4.4 销毁
A3 关停：Panel_SaveState（视口布局/预览偏好）→ 激活相机集注销（Renderer 侧由 IRendererServices 面内部清理，本叶仅清集数据）→ 实例销毁。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 激活相机集内相机句柄悬亡 | 代际校验清除 → 集重建 → 重 Activate（无告警） | 渲染侧回退默认相机（Renderer 职责） |
| SetActiveCameras 失败（Renderer 面 Err） | 保持上一有效集 + 具名日志；下帧切换事件重试 | 视口继续以旧相机渲染 |
| 视口尺寸下发失败 | 保持上帧尺寸 + 日志；停靠变化帧重试 | — |
| SwapchainRecreated 期间相机集调用 | 暂缓至重建完成 | 防重建期撕裂 |
| 场景相机组件修改请求 | 拒绝直改，转 ED-B 命令路径提示（锁定态拒绝） | — |
| 面板异常 | A3 try-catch 软隔离 → 单面板禁用 | 视口冻结上帧 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Panel_Draw（容器） | 编辑态 3ms 总账份额内 ≤0.2ms（容器本体，不含场景渲染） | 场景渲染归 Renderer |
| 相机集维护 | O(集大小)/切换帧；稳态 0 调用 | 切换时机=视口/预览相机切换，非每帧 |
| 播放态 | 容器绘制 ≤1ms 总账份额；相机集稳态零调用 | MEM-R05 稳态 0 堆分配 |
| 裁剪态 | 0（A1 门控不调度） | — |
| 复杂度 | O(集大小) 切换、O(1) 稳态 | — |
| 热点 | 无（切换低频） | — |
| 压测指标（M6） | 停靠拖拽实时 SetSize 60fps；相机切换 1000 次集数据无增长；Swapchain 重建 100 次视口状态无泄漏 | 归入模块级 §6/§8 |

## 7. 序列化/持久化规则

- 仅 Panel_SaveState/LoadState 参与的面板状态项（视口布局/预览相机偏好）经 ED-A3 落盘 .keditor（internal）；
- 相机集为运行态数据不持久化；场景相机数据持久化归 Scene 格式 0x0003（零触碰）；无其他序列化规则。

## 8. 单元测试清单（工单编号 EDV-1~）

| # | 类别 | 用例 |
|---|---|---|
| EDV-1 | 正常 | 视口尺寸下发：Viewport_SetSize → IRendererServices 视口面桩收到正确值 |
| EDV-2 | 正常 | **相机集切换：CameraSet_Activate → SetActiveCameras 落位调用（桩序断言）；切换时机仅视口/预览相机切换事件驱动** |
| EDV-3 | 正常 | E2 参考系消费：Viewport_GetCameraRef 返回与当前集一致只读视图 |
| EDV-4 | 边界 | 空相机集激活：Err 或默认相机回退（Renderer 桩），渲染不断 |
| EDV-5 | 边界 | 集内相机悬亡：清除+重建+重 Activate，无告警 |
| EDV-6 | 边界 | 播放态：场景相机修改请求拒绝并提示经 ED-B 路径；编辑器预览集维持 |
| EDV-7 | 边界 | 裁剪态：容器零绘制、相机集数据存续 |
| EDV-8 | 异常 | SetActiveCameras Err：保持上一有效集，下帧切换重试 |
| EDV-9 | 异常 | SwapchainRecreated：重建期调用暂缓、完成后集重验恢复 |
| EDV-10 | 异常 | 场景相机组件直改请求：零直改符号路径，仅转提示 |
| EDV-11 | 并发 | [Game] 线程外 Panel_Draw/CameraSet_*：断言触发 |
| EDV-12 | 并发 | Draw 与 SwapchainRecreated 同帧交错：下发串行化无撕裂 |
| EDV-13 | 合规扫描 | ImGui 符号仅容器绘制类（后端生命周期符号零命中）；ui 符号零引用；**RAHI 符号零命中**；**绕过 IRendererServices 的 Renderer 触碰零命中**（S1 红线）；**SetActiveCameras/GetActiveCameras 调用点唯一性扫描（义务落位验证，他叶零命中）**；窗口原生句柄零命中 |

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 权衡工单）

| # | 权衡点 | 候选 | 建议/倾向 |
|---|---|---|---|
| EDV-W1 | 编辑器视口相机的身份：纯编辑器自有相机对象 vs 场景实体相机组件 | A=自有相机（不入场景）；B=场景实体（可被游戏系统看到） | 倾向 A：编辑器视口相机不属场景数据（快照/还原零污染，与 ED-C 红线配合）；B 仅在需场景内预览时以预览实体形式另议 |
| EDV-W2 | 播放态相机集策略：编辑器预览集维持 vs 自动跟随游戏激活相机 | A=维持编辑器预览集（互不干预）；B=自动跟随 | 倾向 A：播放期渲染主权归游戏调度集，跟随逻辑属 App/游戏系统职责；B 若为调试需求经 DebugDraw 侧另议 |
| EDV-W3 | 相机集变更通知面：E2 拉取（GetCameraRef）vs 事件推送（经 Core 总线新事件） | A=拉取；B=推送 | 倾向 A：参考系每帧交互即取即用，推送引入新事件名违反 S8 最小面；集切换本身低频无需推送 |
