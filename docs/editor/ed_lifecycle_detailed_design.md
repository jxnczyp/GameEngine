# ED-A1 生命周期与装配（lifecycle）· 叶子精细设计

> 上位文档：[split_L1.md](split_L1.md) §4.1 ED-A1（收口评审通过 2026-11-29）· [editor_module_detailed_design.md](../editor_module_detailed_design.md) v1.3 · [global_deps.md](../global_deps.md) v1.4
> 叶子状态：v1.1 评审通过+冻结落卷（2026-11-29，批次 3；v1.1 = 2026-11-29 架构收口修订批——构建裁剪注记：GE_WITH_EDITOR=OFF 裁剪构建下本叶整体不在产物（零符号）、EditorInit 注册入口不登记、App 不链接 editor 目标；运行时隐藏 EditorSetVisible(false) 仅控制可见性与帧内工作；三配置口径权威 = editor_module_detailed_design.md §10。**用户直接授权修订批，待 guardian 事后复核**）　预估业务 C++ 行数 ~300（≤500 ✅）
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 EDGZ-W1 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> **硬红线扫描项（§8 逐项对应）**：①零 ImGui 符号叶（ImGui 触碰一律经 ED-A2 门面）；②ui 边界隔离：禁依赖 ui 模块任何符号；③不涉相机集义务（落位 ED-E1）；④CommandBuffer 入队/flush 点不落位本叶（唯一落位叶 = ED-B）；⑤Play 时序红线由 ED-C 落位，本叶仅 Tick 驱动不决策；⑥不涉 Physics→Renderer 符号。

## 1. 模块定位与边界

### 1.1 做什么
- Editor 四 ABI 入口（EditorInit / EditorShutdown / EditorTick / EditorSetVisible）的**编排壳**，本叶是四 ABI 符号的唯一定义与实现点；
- EditorContext 注入完整性校验（六接口 + windowBinding 逐项具名检查，缺失项写进 message，复用 Core 0x0001_0002）；
- 装配期把六类服务引用按依赖面分发给 ED-A2 / ED-A3 / ED-B / ED-C（A1→A2/A3/B/C 层内边，§3.1 唯一权威图）；面板实例由 ED-A3 构造，本叶不触面板私有头；
- 每帧调度门控：编辑态全链（A2 新帧→A3 调度→B flush 门控）；**不可见态（裁剪态）跳过 A2 新帧与 A3 调度，保留 B/C 状态逻辑与事件订阅**（裁剪态 ≤0.1ms 的结构保证）；播放态驱动 B 的 flush 门控与 C 的推进，不做播放时序决策；
- EditorSetVisible 状态维护；关停逆序编排（面板状态保存→取消活跃编辑操作→后端解绑→EditorShutdown，THR-R09 编辑器段）；重复 Init 拒绝。

### 1.2 不做什么
- 面板绘制逻辑（面板叶自持）；命令语义与栈（ED-B）；Play 时序决策（ED-C）；ImGui 符号直接触碰（经 ED-A2 门面）；窗口绑定（ED-A2）；布局/偏好读写（ED-A3）；激活相机集（ED-E1）。

### 1.3 允许依赖
- 层内：ED-A2、ED-A3、ED-B、ED-C（装配注入 + Tick 门控，split_L1 §3.1 权威边）；
- 模块级：Core（Result / 事件总线 / EditorContext 组装）——global_deps.md v1.4 editor 允许集内最严格子集。

### 1.4 禁止依赖（禁止调用清单）
- ImGui 一切类型/函数符号（**零 ImGui 叶**）；
- RAHI 一切符号（DEP 边红线）；
- 窗口原生句柄与任何原生 API 直取——本叶连 Core 白名单封装 API 也不触碰（绑定归 ED-A2，ED-ARB-4 方案 A）；
- **ui 模块任何符号**（ui 边界隔离义务）；
- 服务接口内部指针缓存跨 EditorShutdown（API-R01/R06 持有纪律）；
- 各面板叶子私有头（面板只经 ED-A3 注册表与 editor_panel.h 契约头接触）；
- ISceneServices/IPhysicsServices/IAssetServices 的写路径（本叶不消费业务服务，仅转发引用）。

## 2. 对外公开API契约（签名级）

> 线程标注：全部 [Game]（编辑器与 Game 线程同帧运行）。ABI 档位：四 ABI 签名 **v1-frozen**（详设 §2），本叶不得增删改签名；层内门面（对 A2/A3/B/C 的注入接口）v1-evolving。

| 签名 | 参数 | 返回 | 约束 |
|---|---|---|---|
| `fn EditorInit(ctx: EditorContext) -> Result<void>` | ctx：六服务接口引用 + windowBinding（经 Core 白名单封装 API 获取，透传 A2） | Ok / Err(0x0001_0002 InvalidParam，缺哪个模块具名进 message) | [Game]；装配期 App 注入（通道③，API-R05）；重复调用拒绝返回 Err |
| `fn EditorShutdown() -> void` | 无 | void | [Game]；THR-R09 编辑器段；未 Init 时调用为 no-op 并上报告警事件 |
| `fn EditorTick(ft: const FrameTime&) -> void` | ft：帧时间 | void | [Game]；断言 [Game] 线程（详设 §8 合规类）；不可见态走裁剪路径 |
| `fn EditorSetVisible(v: bool) -> void` | v：目标显隐 | void | [Game]；幂等（同值重复调用 no-op） |
| `fn Editor_A1_Assemble(ctx) -> Result<EditorRuntime>`（层内门面，v1-evolving） | 注入校验后的上下文 | 运行时聚合（A2/A3/B/C 门面引用 + 服务分发完成标记） | 仅 App 装配路径调用一次；不外泄聚合内部指针 |
| `fn Editor_A1_TickGate(ft, phase: Edit/Cull/Play) -> void`（层内门面，v1-evolving） | 帧时间 + 当前态 | void | 门控分发唯一入口；面板叶不感知 |

- 错误码归因（P2-1）：本叶仅复用 Core 通用段 **0x0001_0002 InvalidParam**（注入不完整、重复 Init）；0x0009 Editor 段预留，首版无自有错误码；
- ABI 稳定标记：上表前四行为 v1-frozen（对外）；门面两行为 v1-evolving（层内）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 数据 | 所有权 | 生命周期 | 指针/引用约束 |
|---|---|---|---|
| EditorContext 六服务引用 | Editor（Tag=Editor） | EditorInit → EditorShutdown | 接口引用有效期至 Shutdown；**禁止缓存其内部指针**（API-R01/R06）；转发给下游叶后本叶不再直接解引用业务服务 |
| windowBinding 抽象 | 经 Core 白名单封装 API 获取 | EditorInit → 解绑 | 本叶只透传 ED-A2，不解包、不触碰内部 |
| 可见态标志 | 本叶独有 | EditorInit → Shutdown | 单写者（EditorSetVisible）；Tick 读；无锁（[Game] 单线程约束内） |
| 运行时聚合（A2/A3/B/C 门面引用） | 本叶独有 | 装配期建立 → Shutdown 逆序销毁 | 聚合成员销毁顺序 = 关停逆序表（§4.4）；不外泄 |
| 全局 Init 状态机（Uninit/Initing/Init/Shutdown） | 本叶独有 | 进程级（编辑器生命周期） | 状态迁移仅四 ABI 触发 |

## 4. 关键时序流程

### 4.1 初始化
App 装配段 → EditorInit：①状态机 Uninit→Initing（重复 Init 拒绝点）→ ②EditorContext 六接口 + windowBinding 逐项具名校验（缺项即 Err，运行时游戏不受影响，App 裁剪路径）→ ③装配注入分发：A2（windowBinding+inputServices）、A3（构造注册面板所需上下文）、B（worldServices 的 CommandBuffer 公共面 + Core 总线）、C（sceneServices + 还原事务面 + Core 总线）→ ④A2 后端绑定（≤100ms 预算主体，§6）→ ⑤A3 面板注册与布局装载 → ⑥状态机 → Init，返回 Ok。

### 4.2 每帧更新（EditorTick）
[Game] 线程断言 → 态判定：
- 编辑态（可见）：A2 新帧门面 → A3 面板绘制调度（内含面板 try-catch 软隔离，ED-A3 职责）→ B 变更命令 flush 门控（ECS S1/S2 同步点）→ C 播放态推进检查（无切换则 no-op）；
- 裁剪态（不可见）：**跳过 A2 新帧与 A3 调度**；保留 B/C 状态逻辑与事件订阅（选中/命令/播放态照常服务，裁剪态 ≤0.1ms 结构保证）；
- 播放态（可见）：A2 新帧 → A3 调度（面板自身只读锁定由事件驱动，非本叶）→ B flush 门控 → C 推进。

### 4.3 异步/事件
无自有异步线程；事件接缝 S8：订阅 TransitionDone/Failed、SwapchainRecreated（本叶自身仅转发登记，消费叶各自订阅）；**发布 EditorRequestExit**（P2-4：退出统一走事件，EditorTick 返回值通道已移除）。跨叶通知一律经 Core 总线，不设层内直连边。

### 4.4 销毁（EditorShutdown）
关停逆序（THR-R09 编辑器段）：①A3 面板状态保存回调 → ②取消活跃编辑操作（B 命令栈封账、活跃拖拽取消）→ ③A2 后端解绑 → ④B/C 状态销毁 → ⑤聚合销毁、状态机 → Uninit。任何一步失败不阻断后续步骤（逆序完成优先），失败项经 Core 日志具名记录。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 注入不完整（六接口任一缺失 / windowBinding 无效） | Result InvalidParam 0x0001_0002，message 具名缺失模块 | 编辑器禁用；运行时游戏不受影响（App 裁剪路径） |
| 重复 EditorInit | Err InvalidParam，状态机不变 | — |
| EditorTick 内下游叶异常（A2/A3/B/C 返回失败或异常） | 本叶捕获登记日志，当帧裁剪该叶调度，不向上抛出（编辑器壳存活优先） | 下游叶当帧跳过；连续失败 N 帧（N=3）升级为该叶会话级禁用事件，由 A3 侧面板禁用机制承接 |
| Shutdown 步骤失败 | 记录具名日志，逆序继续 | 不阻断；状态机仍归位 Uninit |
| 未 Init 即 Tick/SetVisible/Shutdown | Tick/SetVisible no-op + 告警；Shutdown no-op + 告警 | — |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| EditorInit 编排（本叶部分，不含 A2 绑定/A3 注册） | ≤10ms | 校验+分发为 O(1) 级；总 ≤100ms 预算（详设 §6）主体在 A2/A3 |
| EditorTick 编排开销（本叶） | ≤0.05ms/帧 | 纯门控分发，零绘制、零业务查询 |
| 裁剪态 EditorTick | ≤0.1ms/帧（详设 §6） | 结构保证：跳过 A2/A3，仅态判定 + B/C 状态逻辑 |
| 复杂度 | 全路径 O(1)/O(下游叶数=4) | 无遍历热点 |
| 热点 | 无 | 本叶无数据结构热点 |
| 压测指标（M6） | 裁剪态零 ImGui 符号调用（扫描）；EditorTick [Game] 线程断言全程通过；10 万帧连续 Tick 无堆分配增长 | 归入模块级 §8 压测验收 |

## 7. 序列化/持久化规则

- 本叶**不持久化任何数据**（布局/偏好归 ED-A3 .keditor 路径；命令栈会话级归 ED-B）；注明：无需序列化规则。

## 8. 单元测试清单（工单编号 EDL-1~）

| # | 类别 | 用例 |
|---|---|---|
| EDL-1 | 正常 | EditorInit 完整注入 → Ok，四下游叶门面引用均非空且分发顺序符合 §4.1 |
| EDL-2 | 正常 | EditorTick 编辑态：A2→A3→B→C 调用序断言（门面桩） |
| EDL-3 | 正常 | EditorShutdown 逆序：A3 保存→B 封账→A2 解绑→销毁，顺序断言 |
| EDL-4 | 边界 | EditorSetVisible(true)→(true) 幂等 no-op；(false)→(false) 同 |
| EDL-5 | 边界 | 裁剪态 Tick：A2/A3 零调用、B/C 状态逻辑照常（桩调用计数断言） |
| EDL-6 | 边界 | 播放态 Tick：B flush 门控与 C 推进被驱动，无播放时序决策（C 接口桩断言） |
| EDL-7 | 异常 | 六接口逐项缺失 ×6：Err 0x0001_0002 且 message 具名对应模块 |
| EDL-8 | 异常 | windowBinding 缺失：Err 具名（ED-ARB-4 透传面） |
| EDL-9 | 异常 | 重复 EditorInit：Err，状态机不变 |
| EDL-10 | 异常 | 未 Init 即 Tick/SetVisible/Shutdown：no-op + 告警事件 |
| EDL-11 | 异常 | 下游叶 Tick 抛异常：本叶捕获、当帧裁剪该叶、壳存活；连续 3 帧升级会话级禁用 |
| EDL-12 | 并发 | 全 ABI 桩注 [Game] 线程外调用：断言触发（合规类，详设 §8） |
| EDL-13 | 并发 | Shutdown 与 Tick 交错（人为单线程重入构造）：状态机拒绝迁移，无悬引用解引用 |
| EDL-14 | 合规扫描 | 零 ImGui 符号扫描本叶零命中；ui 模块符号零引用；RAHI 零引用；原生句柄 API 零调用（含 Core 白名单 API 本叶也不触碰） |

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 权衡工单）

| # | 权衡点 | 候选 | 建议/倾向 |
|---|---|---|---|
| EDL-W1 | Tick 门控分发形态：静态四段直调 vs 叶级注册表遍历 | A=静态直调（编译期固定边，零开销）；B=叶级注册表（未来加叶免改 A1） | 倾向 A：边集已冻结于 split_L1 §3.1，v1 内不加叶；B 留作 M7+ 复议 |
| EDL-W2 | 下游叶连续失败禁用的裁决权归属 | A=A1 记账、A3 执行面板禁用；B=A1 直接持有禁用开关 | 倾向 A：禁用语义归 A3 软隔离边界，A1 只上报事件，避免越权 |
| EDL-W3 | 未 Init 调用的告警通道：Core 日志 vs 事件总线 | A=日志；B=事件 | 倾向 A：装配期事件订阅者未必就绪，日志够用且零新增事件名 |
