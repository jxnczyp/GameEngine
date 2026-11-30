# ED-A2 ImGui 后端绑定（imgui_backend）· 叶子精细设计

> 上位文档：[split_L1.md](split_L1.md) §4.1 ED-A2（收口评审通过 2026-11-29）· [editor_module_detailed_design.md](../editor_module_detailed_design.md) v1.3 · [global_deps.md](../global_deps.md) v1.4
> 叶子状态：v1.0 评审通过+冻结落卷（2026-11-29，批次 3）　预估业务 C++ 行数 ~300（≤500 ✅）
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 EDGZ-W1 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> **硬红线扫描项（§8 逐项对应）**：①ImGui 符号集中点——后端生命周期符号（Init/NewFrame/绑定/解绑）仅允许出现在本叶与 ED-A1 门控支撑，面板叶仅绘制调用；②ui 边界隔离：禁依赖 ui 模块任何符号；③不涉相机集义务（ED-E1）；④CommandBuffer 唯一点不落位本叶；⑤不涉 Play 时序；⑥不涉 Physics→Renderer 符号。**ED-ARB-4 方案 A 唯一落位叶**（归档 docs/arbitration_records/ED-ARB-4.md）。

## 1. 模块定位与边界

### 1.1 做什么
- ImGui 平台后端与渲染后端在引擎侧的**绑定/解绑门面**：EditorInit 段绑定（≤100ms 装配预算主要构成）、关停段解绑（THR-R09 编辑器段③步）；
- **窗口绑定经 Core DEP-R07 白名单目录绑定封装 API 获取**（ED-ARB-4 方案 A，2026-11-28 决议）——本叶是 Editor 全模块中该 API 的**唯一消费点**，授权点经 Core authorization_lists 登记（登记点在 Core 侧，本叶只消费）；
- 输入消费对接：IInputServices [Game]（编辑器优先权窗口态，经 A1 注入）→ ImGui IO 供帧；
- 每帧 ImGui 新帧供给门面（A1 门控内调用；供面板绘制前置状态）；
- SwapchainRecreated 事件消费时后端重建配合；
- ImGui 后端状态封闭：IO/上下文指针不出本叶门面。

### 1.2 不做什么
- 窗口创建/销毁（窗口归 Core 封装层，本叶只经白名单封装 API 取绑定抽象）；面板绘制；任何引擎业务判断；激活相机集；命令栈语义。

### 1.3 允许依赖
- 层内：被 ED-A1 单向依赖（A1→A2 权威边）；无层内出边；
- 模块级：Core（windowBinding 白名单目录绑定封装 API——S3 接缝落位）、Input（IInputServices [Game]，经 A1 注入引用）——global_deps.md v1.4 editor 允许集内。

### 1.4 禁止依赖（禁止调用清单）
- PlatformWindow.GetNativeHandle 及一切窗口原生句柄直取（**ED-ARB-4 红线**：仅 Core 白名单封装 API）；
- RAHI 一切符号（渲染后端对接仅经 IRendererServices 视口面，如需）；
- **ui 模块任何符号**（ui 边界隔离义务）；
- 面板私有逻辑与面板叶子私有头；
- 后端状态外泄：ImGui IO 指针、ImGui 上下文指针不得出现在本叶门面签名或返回值中；
- Input 服务内部指针缓存跨 Shutdown。

## 2. 对外公开API契约（签名级）

> 线程标注：全部 [Game]。ABI 档位：v1-evolving（后端门面属面板类 v1-evolving 组；唯一稳定约束 = A1 依赖本门面的调用点签名，随 ED-A1 v1-frozen ABI 间接收敛）。ImGui 符号在本叶签名中**只允许以不透明句柄形式出现**（门面封装），禁止裸 ImGui 类型出签名。

| 签名 | 参数 | 返回 | 约束 |
|---|---|---|---|
| `fn Backend_Bind(windowBinding, inputServices) -> Result<void>` | windowBinding：Core 白名单封装抽象（不可再解包）；inputServices：IInputServices 引用 | Ok / Err(0x0001_0002) | [Game]；仅装配期一次；绑定失败为 EditorInit 失败传播路径 |
| `fn Backend_NewFrame(ft: const FrameTime&) -> Result<void>` | ft：帧时间 | Ok / Err(后端内部态异常) | [Game]；仅 A1 门控内调用；不可见态 A1 不调用 |
| `fn Backend_InputPump() -> void` | 无 | void | [Game]；NewFrame 内部调用，亦暴露给门面供输入态显式刷新 |
| `fn Backend_OnSwapchainRecreated() -> Result<void>` | 无 | Ok / Err | [Game]；由本叶订阅 SwapchainRecreated（S8）自驱，亦保留显式入口供 A1 兜底 |
| `fn Backend_Unbind() -> void` | 无 | void | [Game]；仅关停段一次；未绑定态调用 no-op |
| `fn Backend_IsBound() -> bool` | 无 | bool | [Game]；门面状态查询，A1 装配校验兜底用 |

- 错误码：复用 Core 0x0001_0002 InvalidParam（windowBinding 抽象无效、inputServices 空）；绑定/重建期内部失败也归 0x0001_0002 变体并在 message 具名（0x0009 Editor 段预留，首版无自有错误码）；
- ABI 稳定标记：全表 v1-evolving；**禁止**在签名中引入任何 ImGui 原生类型（合规扫描点）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 数据 | 所有权 | 生命周期 | 指针/引用约束 |
|---|---|---|---|
| ImGui 平台/渲染后端状态 | 本叶独有（Tag=Editor） | Bind → Unbind | 封装于本叶内部；**IO/上下文指针不出门面**（§1.4） |
| windowBinding 抽象 | 经 Core 白名单封装 API 获取 | Bind → Unbind | 只读消费；禁止解包取原生句柄（ED-ARB-4） |
| IInputServices 引用 | A1 注入，归 Editor 上下文 | Bind → Unbind | 禁缓存内部指针（API-R01/R06）；每帧经引用调用 |
| 绑定状态机（Unbound/Binding/Bound/Rebuilding/Unbinding） | 本叶独有 | 进程级 | 迁移仅门面触发；Rebuilding 期间 NewFrame 返回 Err |
| 字图集纹理引用 | 本叶代管 → 交渲染后端 | Bind → Unbind | 经 IRendererServices 视口面上传/释放，零 RAHI 句柄落地本叶 |

## 4. 关键时序流程

### 4.1 初始化（EditorInit 段，≤100ms 预算主体）
A1 调 Backend_Bind：①消费 Core 白名单目录绑定封装 API 取 windowBinding 抽象 → ②平台后端绑定（窗口抽象对接）→ ③渲染后端绑定（经 IRendererServices 视口面，如需字图集上传）→ ④输入对接挂接（IInputServices 编辑器优先权窗口态）→ ⑤状态机 → Bound。任一步失败 → 回滚已绑部分 → Err 传播至 EditorInit。

### 4.2 每帧更新
A1 门控（仅可见态）→ Backend_NewFrame：输入泵（Backend_InputPump：IInputServices → 门面内部输入供帧）→ 平台后端新帧 → 渲染后端新帧 → 返回 Ok；面板绘制由 A3 调度（本叶不感知面板）；帧尾渲染提交不归本叶（渲染后端对接面内部完成）。

### 4.3 异步/事件
订阅 SwapchainRecreated（Core 总线，S8）→ Backend_OnSwapchainRecreated：状态机 → Rebuilding → 渲染后端重建配合 → Bound。无自有线程；[Game] 同帧内完成。

### 4.4 销毁
A1 关停③步 → Backend_Unbind：状态机 → Unbinding → 输入解挂 → 渲染后端解绑 → 平台后端解绑 → 状态机 → Unbound。与 Bind 严格逆序。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 白名单封装 API 返回无效绑定抽象 | Err 0x0001_0002 具名 | EditorInit 失败 → 编辑器禁用，游戏不受影响（A1 §5 第 1 行口径） |
| 平台/渲染后端绑定中途失败 | 已绑部分逆序回滚 → Err 具名段（platform/render） | 同上 |
| NewFrame 期间后端内部态异常 | Err → A1 当帧裁剪 A2 调度（A1 §5 第 3 行） | 下帧重试绑定态自检 |
| SwapchainRecreated 重建失败 | 保持 Bound 旧态 + 告警日志；下帧 NewFrame 重试重建 | 重建最多连续 3 帧失败后转 Err 传播（会话级降级） |
| 输入服务在绑定后失效 | 输入泵 no-op + 告警，编辑器继续绘制（键盘鼠标失效非致命） | — |
| ImGui 断言触发 | DEBUG 构建断言；异常构建由 A3 面板级 try-catch 承接绘制侧（后端侧无面板上下文） | 进程级不隔离（ED-ARB-1 同进程方案） |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Backend_Bind | 与 A3 注册合计 ≤100ms（详设 §6 EditorInit）；本叶主体 ≤80ms | 平台+渲染后端绑定；一次性 |
| Backend_NewFrame | ≤0.2ms/帧 @1080p | 输入泵 + 双后端新帧；编辑态 3ms 总账内、播放态 1ms 总账内 |
| 裁剪态 | 0（A1 门控不调用） | 零 ImGui 开销结构保证 |
| 复杂度 | 全路径 O(1) | 无遍历 |
| 热点 | 输入泵（每帧必经） | 预算已覆盖；禁在泵内做事件分配（播放态稳态 0 分配口径延伸） |
| 压测指标（M6） | 1080p/1440p/4K 三档 NewFrame 稳态 ≤0.2ms；Swapchain 重建 100 次无句柄泄漏；绑定/解绑 1000 轮无增长 | 归入模块级 §6 压测验收 |

## 7. 序列化/持久化规则

- 本叶**不持久化任何数据**（ImGui ini/布局由 ED-A3 .keditor 路径统筹，后端布局导出仅作为 A3 回调数据源）；注明：除后端布局回调外无序列化规则。

## 8. 单元测试清单（工单编号 EDG-1~）

| # | 类别 | 用例 |
|---|---|---|
| EDG-1 | 正常 | 完整 Bind→NewFrame→Unbind 全链状态机迁移断言（Unbound→Bound→Unbound） |
| EDG-2 | 正常 | 输入泵：IInputServices 桩注入按键/鼠标 → 门面内部输入态正确映射 |
| EDG-3 | 正常 | SwapchainRecreated 事件 → Rebuilding→Bound 迁移、NewFrame 恢复 |
| EDG-4 | 边界 | 未绑定态 NewFrame/Unbind：no-op/Err，无崩溃 |
| EDG-5 | 边界 | 重复 Bind：Err 状态机不变；Bind→Unbind→Bind 二次绑定成功 |
| EDG-6 | 边界 | Rebuilding 期间 NewFrame：Err 且不破坏后端态 |
| EDG-7 | 异常 | windowBinding 抽象无效：Err 0x0001_0002 具名 |
| EDG-8 | 异常 | inputServices 空引用：Err 具名；绑定失败回滚已绑部分断言 |
| EDG-9 | 异常 | 绑定中途失败（平台段失败/渲染段失败两分支）：回滚后状态机归 Unbound |
| EDG-10 | 异常 | 重建连续 3 帧失败：转 Err 传播路径触发 |
| EDG-11 | 并发 | [Game] 线程外调用全门面：断言触发 |
| EDG-12 | 并发 | NewFrame 与 OnSwapchainRecreated 同帧交错（人为构造）：状态机串行化，无撕裂态 |
| EDG-13 | 合规扫描 | **窗口原生句柄零直取**（ED-ARB-4 方案 A 合规用例，详设 §8）：全叶扫描无 GetNativeHandle/句柄类型符号，唯一触碰面 = Core 白名单封装 API 调用点；ImGui 符号不出签名扫描；ui/RAHI 符号零引用 |

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 权衡工单）

| # | 权衡点 | 候选 | 建议/倾向 |
|---|---|---|---|
| EDG-W1 | 输入泵与 A3 面板焦点仲裁的接缝位置：本叶泵后交全局态 vs 本叶直接消费优先权 | A=泵后交门面内部态、焦点仲裁归 IInputServices [Game] 优先权窗口态本身；B=本叶自建仲裁 | 倾向 A：优先权语义已登记于 IInputServices，本叶不自建第二仲裁防漂移 |
| EDG-W2 | SwapchainRecreated 的兜底链：事件自驱 vs A1 显式入口双轨保留 | A=双轨（事件主 + A1 兜底）；B=纯事件 | 倾向 A：装配/关停期窗口期事件可能错过订阅，兜底零成本 |
| EDG-W3 | 字图集纹理生命周期的持有方：本叶代管 vs IRendererServices 全托管 | A=本叶代管经视口面上传；B=全托管 | 倾向 A：解绑时序确定性归本叶（THR-R09 逆序保证），托管方接口不动 |
