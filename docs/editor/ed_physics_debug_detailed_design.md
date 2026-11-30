# ED-F 物理调试视图（physics_debug_view）· 叶子精细设计

> 上位文档：[split_L1.md](split_L1.md) §4.5 ED-F（收口评审通过 2026-11-29）· [editor_module_detailed_design.md](../editor_module_detailed_design.md) v1.3 §1.2 承接项（Physics §1.2 职责闭环，P1-2）、§2 面板清单第 6 项 · [global_deps.md](../global_deps.md) v1.4
> 叶子状态：v1.0 评审通过+冻结落卷（2026-11-29，批次 3）　预估业务 C++ 行数 ~250（≤500 ✅）
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 EDGZ-W1 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> **硬红线扫描项（§8 逐项对应）**：①ImGui 符号：**使用**（面板容器绘制调用，`src/editor/` 白名单，DEP-R07 [AUTO]；后端生命周期符号禁入）；②ui 边界隔离：禁依赖 ui 模块任何符号；③不涉相机集义务；④不涉 CommandBuffer（纯只读消费）；⑤不涉 Play 时序（播放态为线框主用场景，稳态 0 分配打点落位本叶）；⑥**零 Physics→Renderer 符号——本叶双直调 Physics 与 Renderer，绘制路径合规扫描对象（P1-2 合规用例落位叶）**。

## 1. 模块定位与边界

### 1.1 做什么
- 物理调试线框数据采集：消费 **IPhysicsServices 只读查询态**（碰撞体/包围盒/关节/命中调试数据等只读查询面）与 **QueryPhysicsStats**；
- **DebugDraw 通道提交**：经 **IRendererServices DebugDraw**绘制（S1 接缝，S4 双直调合规）；
- 播放态稳态 **0 分配打点**配合（§6 MEM-R05，§8 用例）；
- 面板容器与调试项开关绘制（ImGui 白名单内）。

### 1.2 不做什么
- 物理状态任何写入；触碰 Physics→Renderer 通道（**禁边红线，零 Physics→Renderer 符号**——本叶作为 Editor 合法双直调点存在恰因不触该边）；碰撞/模拟逻辑；物理体/Jolt 直改；物理组件编辑（ED-D2 Payload 路径专责）。

### 1.3 允许依赖
- 层内：无出边（split_L1 §3.1 权威图）；被 A3 构造注册（契约头接口，不 include A3 私有头）；
- 模块级：Physics（**IPhysicsServices 只读查询态 / QueryPhysicsStats**——S4 接缝）、Renderer（**IRendererServices DebugDraw**——S1 接缝）、Core（事件总线）——global_deps.md v1.4 editor 允许集内。

### 1.4 禁止依赖（禁止调用清单）
- Physics 非"只读查询态/QueryPhysicsStats"的一切符号（写路径/步进/构造/Jolt 直改）；
- **Physics→Renderer 任何符号**（禁边红线，合规扫描对象——本叶采集与提交两段经本叶内存解耦，Physics 数据结构不得传入 Renderer 侧调用）；
- RAHI 一切符号；**ui 模块任何符号**（ui 边界隔离义务）；窗口原生句柄；
- 播放态稳态堆分配（MEM-R05 口径）；
- 服务内部指针缓存跨 Shutdown；物理数据跨帧引用（查询态帧内消费即弃）。

## 2. 对外公开API契约（签名级）

> 线程标注：全部 [Game]。ABI 档位：契约头接口 v1-evolving（与 D1~D5/E1/E2 同款六接口签名，注册侧 ED-A3）。

| 签名 | 参数 | 返回 | 约束 |
|---|---|---|---|
| `fn Panel_Draw(ft) -> void` | 帧时间（契约头） | void | [Game]；A3 调度；容器绘制 + 采集提交编排 |
| `fn DebugView_SetChannel(ch: Wireframe/AABB/Joint/Contact, on: bool) -> void` | 通道开关 | void | [Game]；通道为采集过滤内部策略（不冻结） |
| `fn DebugView_OnFrame() -> void` | 无 | void | [Game]；采集→解耦缓冲→DebugDraw 提交三段编排入口（Draw 内驱动） |
| `fn Panel_OnPlayModeChanged(payload) -> void` | EditorPlayModeChanged payload | void | [Game]；播放态通道默认策略（如线框常开）与 0 分配模式激活 |
| `fn Panel_SaveState() -> LayoutState` | 无 | 面板状态（通道开关组） | [Game]；A3 保存回调 |
| `fn Panel_LoadState(s) -> void` | 状态 | void | [Game]；A3 恢复回调 |

- 错误码：本叶无自有错误码（0x0009 预留）；IPhysicsServices 查询失败/IRendererServices 提交失败均转具名日志 + 通道跳过，不上抛；
- ABI 稳定标记：契约头接口 v1-evolving；通道枚举随 M6 迭代不冻结。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 数据 | 所有权 | 生命周期 | 指针/引用约束 |
|---|---|---|---|
| 解耦缓冲（物理查询态 → 绘制基元的帧内转换容器，预分配池） | 本叶独有（Tag=Editor） | EditorInit → Shutdown；帧级复用 | **采集段与提交段的内存解耦点**：Physics 数据结构不进提交段，仅基元（线段/颜色/变换）入池——零 Physics→Renderer 符号的结构保证 |
| 通道开关组 | 本叶独有 | 会话级；入 Panel_SaveState | 纯编辑器数据 |
| QueryPhysicsStats 快照（值拷贝） | 本叶独有 | 帧级 | 值语义快照，禁缓存底层统计结构指针 |
| 预分配基元池（播放态 0 分配载体） | 本叶独有 | 会话级定容 | 池定容上限纳入 ≤128MB 常驻账；溢出截断 + 折叠计数 |
| IPhysicsServices 只读面引用 | A1→A3 注入 | EditorInit → Shutdown | 禁缓存内部指针（API-R01/R06）；仅只读查询态/QueryPhysicsStats 面 |
| IRendererServices DebugDraw 面引用 | A1→A3 注入 | 同上 | 仅 DebugDraw 通道；禁其他 Renderer 面 |

## 4. 关键时序流程

### 4.1 初始化
A3 构造注入（IPhysicsServices 只读面 + IRendererServices DebugDraw 面 + Core 总线）→ 订阅 EditorPlayModeChanged → Panel_LoadState（通道开关）→ 基元池预分配。

### 4.2 每帧更新（DebugView_OnFrame，Draw 内驱动）
**三段编排（S4 合规结构）**：
- ①采集段：按通道开关经 IPhysicsServices 只读查询态批量查询 + QueryPhysicsStats 快照；
- ②转换段：物理数据 → 绘制基元入池（帧内转换，物理结构即弃）；
- ③提交段：基元池 → IRendererServices DebugDraw 批量提交；
播放态：默认策略（如线框常开）+ **0 分配模式**（池全复用、零堆分配、打点计数）。

### 4.3 异步/事件
无自有异步；EditorPlayModeChanged 驱动通道策略与 0 分配模式；无其他事件依赖。

### 4.4 销毁
A3 关停：订阅注销 → 池释放 → Panel_SaveState → 实例销毁。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 物理查询态查询失败 | 通道跳过本帧 + 具名日志；其余通道照常 | — |
| QueryPhysicsStats 失败 | 统计区"暂无数据"态 | — |
| DebugDraw 提交失败 | 本帧基元弃置 + 具名日志（帧级语义，无跨帧补偿） | — |
| 基元池溢出（海量碰撞体） | 截断 + 折叠计数展示（"另 N 项未绘"） | 内存上界确定 |
| 播放态分配违例（意外堆分配） | 0 分配打点捕获 → 具名报告（§8 用例失败路径） | DEBUG 构建断言 |
| 面板异常 | A3 try-catch 软隔离 → 单面板禁用 | — |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 采集+转换+提交全链 | 播放态 1ms 总账（P2-3）内 ≤0.5ms @1 万碰撞体 | 三段线性 |
| 播放态稳态 | **0 堆分配**（MEM-R05：本叶位于 EditorTick 播放态稳态路径） | 预分配池 + 打点 |
| 复杂度 | O(查询项) 三段线性 | — |
| 热点 | 基元转换段 | 批量转换，禁逐项虚调用 |
| 裁剪态 | 0（A1 门控不调度） | — |
| 压测指标（M6） | 1 万碰撞体播放态线框全程 60fps 且 0 分配打点零违例；池定容溢出截断正确；会话 1 小时池水位恒定 | 归入模块级 §6/§8 |

## 7. 序列化/持久化规则

- 仅 Panel_SaveState/LoadState 参与的面板状态项（通道开关组）经 ED-A3 落盘 .keditor（internal）；
- 调试基元/统计快照不持久化（帧级/会话级）；无其他序列化规则。

## 8. 单元测试清单（工单编号 EDPD-1~）

| # | 类别 | 用例 |
|---|---|---|
| EDPD-1 | 正常 | 采集→转换→提交三段编排：IPhysicsServices 只读桩数据 → DebugDraw 桩基元逐项比对 |
| EDPD-2 | 正常 | QueryPhysicsStats 快照 → 统计展示一致 |
| EDPD-3 | 正常 | 通道开关组：开关即时生效过滤采集段 |
| EDPD-4 | 边界 | 空物理世界/空通道：零提交不崩溃 |
| EDPD-5 | 边界 | 池溢出：截断 + 折叠计数，池容量恒定 |
| EDPD-6 | 边界 | 播放态进入：0 分配模式激活（分配探针挂接）；退出恢复 |
| EDPD-7 | 异常 | 单通道查询失败：该通道跳过、其余照常 |
| EDPD-8 | 异常 | DebugDraw 提交失败：基元弃置帧级语义，无跨帧残留 |
| EDPD-9 | 异常 | 播放态意外堆分配：打点捕获具名报告（DEBUG 断言） |
| EDPD-10 | 异常 | 面板异常（A3 软隔离联动）：单面板禁用无渲染侧残留基元 |
| EDPD-11 | 并发 | [Game] 线程外全门面：断言触发 |
| EDPD-12 | 并发 | OnFrame 与 OnPlayModeChanged 同帧交错：池/策略切换串行化无撕裂 |
| EDPD-13 | 压测联动 | 1 万碰撞体播放态 60fps + **0 分配打点零违例**（MEM-R05 联测） |
| EDPD-14 | 合规扫描 | **零 Physics→Renderer 符号扫描**（P1-2 合规用例：Physics 数据结构符号在 IRendererServices 调用点零命中；两段经本叶解耦缓冲的结构性验证）；Physics 非"只读查询态/QueryPhysicsStats"符号零命中；**Jolt 直改/物理写路径零命中**；RAHI 零命中；ui 符号零命中；窗口原生句柄零命中 |

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 权衡工单）

| # | 权衡点 | 候选 | 建议/倾向 |
|---|---|---|---|
| EDPD-W1 | 解耦缓冲的粒度：基元值拷贝池 vs 索引引用物理查询态缓存帧 | A=基元值拷贝池（结构性零符号保证）；B=索引引用帧内缓存 | 倾向 A：值拷贝使合规扫描（EDPD-14）结构性成立，B 存在 Physics 数据结构符号穿透 Renderer 调用点的扫描风险；池成本已计入 0.5ms 预算 |
| EDPD-W2 | 通道默认策略：播放态线框常开 vs 全关（用户手开） | A=线框常开；B=全关 | 倾向 A：P1-2 承接的调试价值主场景即播放态；全关虽省预算但违背承接初衷；常开预算已验证（0.5ms） |
| EDPD-W3 | 基元池定容策略：固定上限 vs 随编辑器常驻预算自适应 | A=固定上限（如 8MB）；B=自适应 | 倾向 A：上界确定可审计（128MB 常驻账内）；B 引入动态水位复杂度不值 |
