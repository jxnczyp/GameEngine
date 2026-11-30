# ED-E2 Gizmo（gizmo）· 叶子精细设计

> 上位文档：[split_L1.md](split_L1.md) §4.4 ED-E2（收口评审通过 2026-11-29）· [editor_module_detailed_design.md](../editor_module_detailed_design.md) v1.3 §2 面板清单第 7 项（Gizmo 拾取服务）、§9 ED-ARB-2 · [global_deps.md](../global_deps.md) v1.4
> 叶子状态：v1.0 评审通过+冻结落卷（2026-11-29，批次 3）　预估业务 C++ 行数 ~250（≤500 ✅）
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 EDGZ-W1 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> **硬红线扫描项（§8 逐项对应）**：①ImGui 符号：**使用**（交互绘制调用，`src/editor/` 白名单，DEP-R07 [AUTO]；后端生命周期符号禁入）；②ui 边界隔离：禁依赖 ui 模块任何符号；③不涉相机集维护义务（**消费 ED-E1 参考系**，集所有权归 E1）；④操纵结果**一律转命令入 ED-B**（CommandBuffer 唯一入队点在 ED-B）；⑤不涉 Play 时序（播放锁定态拒绝操纵）；⑥不涉 Physics→Renderer 符号。**拾取通道已决议 = 方案 B：IRendererServices 屏幕空间 GPU 拾取【EDGZ-W1 决议 B，2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md】——依赖列维持 Renderer、不新增 Physics 依赖边；单通道实现（原"决议前双通道并存禁令"继续有效，防接缝漂移）**。

## 1. 模块定位与边界

### 1.1 做什么
- 视口内变换操纵器（移动/旋转/缩放）**交互**：操纵器绘制与拖拽；
- **操纵目标取自 ED-B 选中集**（Select_Get 消费）；**参考系取自 ED-E1 视口/激活相机**（Viewport_GetCameraRef 消费）；
- 拾取调用：**经 IRendererServices 屏幕空间 GPU 拾取（EDGZ-W1 决议 B 终态，2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md）**——依赖列维持 Renderer、零新增 DAG 边；Physics Raycast 案否决留档（不实现、符号禁入）；
- 操纵结果**转变更命令入 ED-B**（可回滚语义）。

### 1.2 不做什么
- 拾取通道选型（**已决议：EDGZ-W1 方案 B——本叶仅实现 IRendererServices GPU 拾取单通道；Physics Raycast 案否决留档**）；选中语义（ED-B）；相机集维护（ED-E1）；物理体直改；命令业务语义定义（提交方定义、ED-B 管栈）；场景渲染。

### 1.3 允许依赖
- 层内：E2→B（命令提交）、E2→E1（参考系消费）——split_L1 §3.1 权威边；被 A3 构造注册（契约头接口，不 include A3 私有头）；
- 模块级：Renderer（IRendererServices）——**EDGZ-W1 决议 B 落定（2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md）：依赖列维持 Renderer，不新增 Physics 依赖边**（两案原本均为合法 DAG 边、均零新增边；本决议维持边集不变——global_deps.md / engine_rules.yaml 边集零变更，无需回填权威源 DAG 登记面）；Core——global_deps.md v1.4 editor 允许集内。

### 1.4 禁止依赖（禁止调用清单）
- RAHI 一切符号；**ui 模块任何符号**（ui 边界隔离义务）；绕过 ED-B 的操纵直改（拖拽不得直接写变换组件）；**同时实现两条拾取通道**（EDGZ-W1 决议 B：单通道 = IRendererServices GPU 拾取；Physics Raycast 拾取符号禁入）；服务内部指针缓存跨 Shutdown；选中集底层容器缓存；物理体/Jolt 直改符号。

## 2. 对外公开API契约（签名级）

> 线程标注：全部 [Game]。ABI 档位：契约头接口 v1-evolving；拾取面签名**已按 EDGZ-W1 决议 B 冻结（IRendererServices 屏幕空间面适配）**——决议前"占位不冻结"表述作废，历史两案签名形态登记于 §9 留档；冻结档位遵循本节既有 ABI 档位规则（契约头接口 v1-evolving，拾取面随本决议冻结可执行）。

| 签名 | 参数 | 返回 | 约束 |
|---|---|---|---|
| `fn Panel_Draw(ft) -> void` | 帧时间（契约头） | void | [Game]；A3 调度；操纵器绘制于 E1 视口容器内 |
| `fn Panel_OnSelectionChanged(payload) -> void` | EditorSelectionChanged payload | void | [Game]；操纵目标跟随选中集（多选时操纵主目标+联动，联动语义提交方定义） |
| `fn Panel_OnPlayModeChanged(payload) -> void` | EditorPlayModeChanged payload | void | [Game]；播放锁定态拒绝操纵 |
| `fn Gizmo_SetMode(mode: Translate/Rotate/Scale) -> void` | 操纵模式 | void | [Game]；快捷键/工具栏入口驱动 |
| `fn Panel_SaveState() -> LayoutState` | 无 | 面板状态（当前模式/吸附开关） | [Game]；A3 保存回调 |
| `fn Panel_LoadState(s) -> LayoutState 恢复` | 状态 | void | [Game]；A3 恢复回调 |
| `fn Gizmo_Pick(screenX, screenY) -> PickResult` | 屏幕坐标 | 命中实体/操纵轴 | [Game]；**签名形态已按 EDGZ-W1 决议 B 冻结（2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md）**：IRendererServices 屏幕空间 GPU 拾取面适配（Raycast 案的 Physics 公共 API 入参适配形态否决留档） |

- 错误码：本叶无自有错误码（0x0009 预留）；拾取无命中返回空 PickResult（非错误）；ED-B Err 转交互中止提示；
- ABI 稳定标记：契约头接口 v1-evolving；Gizmo_Pick **已按 EDGZ-W1 决议 B 冻结（签名可执行，禁止再改签名形态——变更走仲裁）**。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 数据 | 所有权 | 生命周期 | 指针/引用约束 |
|---|---|---|---|
| 拖拽进行态（操纵轴/起始变换快照句柄级/累积增量） | 本叶独有（Tag=Editor） | 帧级~释放 | 起始变换为**句柄级查询快照（值拷贝）**，禁组件指针缓存跨同步点（详设 §3） |
| 操纵目标（句柄，随选中集） | 本叶独有缓存 | 会话级；选中变更/悬亡刷新 | 只持 Entity 句柄；禁缓存选中集底层容器 |
| 操纵模式/吸附开关 | 本叶独有 | 会话级；入 Panel_SaveState | 纯编辑器数据 |
| 拾取结果缓存 | 本叶独有 | 帧级 | 仅句柄/轴 id |
| ED-B 门面引用 | A1 注入 | EditorInit → Shutdown | 操纵结果唯一提交通道 |
| ED-E1 参考系只读视图 | E1 授权（Viewport_GetCameraRef） | 帧级即取即用 | **禁缓存参考系/相机集**（E1 所有权纪律） |
| 拾取服务引用（IRendererServices GPU 拾取面——EDGZ-W1 决议 B 终态） | A1→A3 注入 | EditorInit → Shutdown | **已落定：B 通道（2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md）**；禁缓存内部指针 |

## 4. 关键时序流程

### 4.1 初始化
A3 构造注入（ED-B 门面 + ED-E1 消费授权 + IRendererServices 拾取服务引用 + Core 总线）→ 订阅 EditorSelectionChanged / EditorPlayModeChanged → Panel_LoadState（模式/吸附）。

### 4.2 每帧更新（Panel_Draw）
①目标刷新：选中集消费（ED-B Select_Get）→ 操纵器锚定主目标 → ②拾取：指针事件 → Gizmo_Pick（**IRendererServices 屏幕空间 GPU 拾取单通道——EDGZ-W1 决议 B**）→ 命中轴/命中实体判定 → ③拖拽交互：累积增量实时**预览展示**（仅绘制层预览，不写组件）→ 释放 → **构造变更命令（含逆命令语义登记）→ ED-B Cmd_Enqueue** → 生效帧（S1/S2 flush 后）预览态清除、目标变换重读 → ④无拖拽时仅绘制操纵器与吸附反馈。

### 4.3 异步/事件
无自有异步；事件驱动目标刷新与锁定态。

### 4.4 销毁
A3 关停：活跃拖拽中止（§5 首行）→ Panel_SaveState → 实例销毁、订阅注销。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 关停/场景切换时拖拽进行中 | 拖拽中止：预览态弃置、**零命令入队**（半成品不落账） | 目标保持原变换 |
| 操纵目标悬亡（拖拽中） | 代际校验 → 拖拽中止、预览弃置、无告警 | — |
| Cmd_Enqueue Err（栈满/锁定拒绝） | 拖拽中止 + 提示，目标保持原变换 | — |
| 拾取服务查询失败 | 当帧无拾取（操纵器仍绘制）+ 具名日志；连续失败降级为仅轴拖拽（实体拾取禁用） | — |
| 播放锁定态操纵请求 | 拒绝 + 提示，操纵器隐藏 | — |
| 面板异常 | A3 try-catch 软隔离 → 单面板禁用 | — |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Panel_Draw（操纵器） | 编辑态 3ms 总账份额内 ≤0.15ms | 操纵器绘制 O(轴数) |
| 拾取 | O(1)~O(候选集)/次交互事件；**非每帧必经**（事件驱动） | 通道实现 = IRendererServices 屏幕空间 GPU 拾取（EDGZ-W1 决议 B）——GPU 读回延迟由交互事件驱动摊薄，不入每帧预算 |
| 播放态 | 操纵器隐藏，面板成本趋零 | MEM-R05 稳态 0 堆分配 |
| 复杂度 | O(选中集联动数) 拖拽帧 | 多选联动 O(集大小) 可接受 |
| 热点 | 拖拽帧增量重算 | 增量数学，O(联动数) |
| 压测指标（M6） | 1024 实体全选拖拽 60fps；连续 1 万次拖拽-提交-Undo 循环无增长（与 ED-B 联测） | 归入模块级 §6/§8 |

## 7. 序列化/持久化规则

- 仅 Panel_SaveState/LoadState 参与的面板状态项（操纵模式/吸附开关）经 ED-A3 落盘 .keditor（internal）；
- 操纵结果为场景实体变换，持久化归 Scene 格式 0x0003（经命令生效后由场景管线覆盖，本叶零触碰）；无其他序列化规则。

## 8. 单元测试清单（工单编号 EDGZ-1~）

| # | 类别 | 用例 |
|---|---|---|
| EDGZ-1 | 正常 | 拖拽释放 → ED-B 收到含逆命令语义的变换命令（桩序：预览弃置→入队） |
| EDGZ-2 | 正常 | 选中集跟随：OnSelectionChanged → 操纵器锚定更新；多选联动提交 |
| EDGZ-3 | 正常 | 参考系消费：GetCameraRef 即取即用（E1 桩断言每交互帧取、无跨帧缓存） |
| EDGZ-4 | 正常 | 模式切换 Translate/Rotate/Scale：轴集与增量语义正确 |
| EDGZ-5 | 边界 | 空选中：操纵器隐藏无拾取 |
| EDGZ-6 | 边界 | 拖拽中止三路径（关停/悬亡/入队 Err）：预览弃置、目标原变换、零命令落账 |
| EDGZ-7 | 边界 | 播放锁定：操纵请求拒绝、操纵器隐藏；退出恢复 |
| EDGZ-8 | 边界 | 吸附开关：增量量化断言 |
| EDGZ-9 | 异常 | 拾取服务失败：当帧无拾取；连续失败降级仅轴拖拽（通道中立语义，B 通道实现下同样成立——零扩测） |
| EDGZ-10 | 异常 | 拾取无命中：空 PickResult 非错误路径（通道中立语义，B 通道实现下同样成立——零扩测） |
| EDGZ-11 | 并发 | [Game] 线程外 Panel_Draw/Gizmo_*：断言触发 |
| EDGZ-12 | 并发 | Draw 与 OnSelectionChanged 同帧交错：目标一致快照无撕裂 |
| EDGZ-13 | 压测联动 | 1 万次拖拽-提交-Undo 循环与 ED-B 栈账目一致 |
| EDGZ-14 | 合规扫描 | ImGui 符号仅交互绘制类（后端生命周期符号零命中）；ui 符号零引用；**Physics Raycast 拾取符号零命中（EDGZ-W1 决议 B 终态——Physics 公共 API Raycast/拾取适配符号在本叶调用点零出现，单通道 = IRendererServices GPU 拾取；归档 BATCH3-WA-EDGZ-20261129.md）**；绕过 ED-B 的变换直写零命中；E1 相机集缓存零命中；RAHI/Jolt 直改零命中 |

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 权衡工单）

| # | 权衡点 | 候选 | 建议/倾向 |
|---|---|---|---|
| EDGZ-W1（**已决议**） | **拾取通道（=ED-ARB-2 挂起项，本叶核心权衡）——已决议：方案 B【EDGZ-W1 决议 B，2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md】** | A=Physics Raycast 直调（公共 API 直查世界，CPU 精确、依赖列+Physics）——**否决留档**；B=IRendererServices 屏幕空间 GPU 拾取（读回成本、依赖列维持 Renderer）——**已采纳落定** | 决议注记：拾取面签名占位已按 B 通道落定冻结（Gizmo_Pick = IRendererServices 屏幕空间面适配，挂起回填解除）；依赖列维持 Renderer、不新增 Physics 依赖边（global_deps/engine_rules.yaml 边集零变更）；B 通道语义优点留档——GPU 读回延迟由交互事件驱动摊薄（非每帧必经），且无碰撞体装饰物（如非物理实体/纯视觉标记）可拾取为 B 通道独有优点；UE 口径同构（ED-ARB-2 存量对标放行：UE 点击选中走 GPU Hit-Proxy 通道） |
| EDGZ-W2 | 多选操纵联动语义：独立增量 vs 刚性组变换 | A=独立增量（各自轴向）；B=刚性组（组锚点） | 倾向 B：变换操纵的常见预期；语义定义权在本叶（提交方），与 ED-B 无冲突；实现随 M6 |
| EDGZ-W3 | 拖拽提交粒度：释放单命令 vs 拖拽过程分段命令 | A=释放单命令（一次 Undo）；B=过程分段 | 倾向 A：单命令=单步 Undo，账目最简；分段仅巨幅拖拽场景随体验数据复议 |
