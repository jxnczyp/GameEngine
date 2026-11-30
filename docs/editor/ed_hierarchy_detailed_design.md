# ED-D1 Hierarchy 面板（hierarchy_panel）· 叶子精细设计

> 上位文档：[split_L1.md](split_L1.md) §4.3 ED-D1（收口评审通过 2026-11-29）· [editor_module_detailed_design.md](../editor_module_detailed_design.md) v1.3 §2 面板清单第 1 项 · [global_deps.md](../global_deps.md) v1.4
> 叶子状态：v1.0 评审通过+冻结落卷（2026-11-29，批次 3）　预估业务 C++ 行数 ~380（≤500 ✅）
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 EDGZ-W1 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> **硬红线扫描项（§8 逐项对应）**：①ImGui 符号：**使用**（仅 `src/editor/` 白名单内绘制调用，DEP-R07 [AUTO]；后端生命周期符号禁入）；②ui 边界隔离：禁依赖 ui 模块任何符号；③不涉相机集义务；④结构变更一律转命令入 ED-B（CommandBuffer 唯一点在 ED-B）；⑤播放态经 EditorPlayModeChanged 转只读；⑥不涉 Physics→Renderer 符号。

## 1. 模块定位与边界

### 1.1 做什么
- 场景层级树展示：消费 Scene **公共只读查询面**遍历树；**10 万实体分页 + 过滤为面板内部策略**（M6 迭代不冻结，详设 §6 风险点第 1 条）；
- 选择驱动：点击/多选提交经 ED-B（Select_Add/Remove，上限校验归 ED-B）；
- 重命名/重排等结构变更**一律转命令入 ED-B**（可回滚语义）；
- 播放期只读锁定（消费 EditorPlayModeChanged 事件）。

### 1.2 不做什么
- 场景结构直改（只经 ED-B 命令）；World 内部指针持有；组件属性编辑（ED-D2）；命令业务语义定义（提交方定义、ED-B 管栈）；场景持久化（Scene 格式 0x0003）。

### 1.3 允许依赖
- 层内：D1→B（选中消费/变更提交，权威边）；被 A3 构造注册（经 editor_panel.h 契约头，不 include A3 私有头）；
- 模块级：Scene（公共只读查询面）、Core（事件总线）、Math（句柄校验）——global_deps.md v1.4 editor 允许集内。

### 1.4 禁止依赖（禁止调用清单）
- 场景结构直改 API（只经 ED-B 命令）；RAHI 一切符号；**ui 模块任何符号**（ui 边界隔离义务）；服务内部指针缓存跨 Shutdown；全量遍历不做分页（性能红线）；ECS CommandBuffer 直调（唯一入队点归 ED-B，本叶只经 ED-B 门面）；Scene 写路径符号。

## 2. 对外公开API契约（签名级）

> 线程标注：全部 [Game]。ABI 档位：实现 editor_panel.h 契约头接口（v1-evolving，面板群共同 ABI，ED-A3 为注册侧消费者）；本叶私有门面不对外。

| 签名 | 参数 | 返回 | 约束 |
|---|---|---|---|
| `fn Panel_Draw(ft: const FrameTime&) -> void` | 帧时间（契约头统一绘制入口） | void | [Game]；A3 调度调用；try-catch 由 A3 施加 |
| `fn Panel_OnSelectionChanged(payload) -> void` | EditorSelectionChanged payload | void | [Game]；事件驱动高亮刷新（非每帧重查） |
| `fn Panel_OnPlayModeChanged(payload) -> void` | EditorPlayModeChanged payload | void | [Game]；进入播放转只读、退出恢复 |
| `fn Panel_SaveState() -> LayoutState` | 无 | 面板状态（树展开态/过滤条件/分页位置） | [Game]；A3 关停保存回调 |
| `fn Panel_LoadState(s: LayoutState) -> void` | 状态 | void | [Game]；A3 装配恢复回调 |
| `fn Panel_SetEnabled(e: bool) -> void` | 开关 | void | [Game]；A3 软隔离执行面 |

- 错误码：本叶无自有错误码（0x0009 预留）；变更提交失败（ED-B Err 具名）由本叶转面板内提示态，不上抛；
- ABI 稳定标记：契约头六接口 v1-evolving（M6 迭代面）；分页/过滤策略为内部实现，不出签名。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 数据 | 所有权 | 生命周期 | 指针/引用约束 |
|---|---|---|---|
| 树展示缓存（可见页实体句柄列表 + 展开态） | 本叶独有（Tag=Editor） | 会话级；场景切换/结构命令生效帧失效重建 | **对引擎数据只持 Entity 句柄**（详设 §3）；禁 World 内部指针；禁缓存跨同步点组件指针 |
| 过滤条件（名称/组件类型） | 本叶独有 | 会话级；入 Panel_SaveState | 纯编辑器数据 |
| 分页游标（页号/页大小） | 本叶独有 | 同上 | 页大小为内部策略常量（不冻结） |
| 悬亡标记集（本帧检测失效句柄） | 本叶独有 | 帧级 | 仅驱动展示灰化，PurgeStale 主责归 ED-B |
| ISceneServices 只读查询面引用 | A1→A3 注入 | EditorInit → Shutdown | 禁缓存内部指针（API-R01/R06）；只读面 |
| ED-B 门面引用 | A1 注入 | 同上 | 选中/变更唯一通道 |

## 4. 关键时序流程

### 4.1 初始化
A3 构造注入（Scene 只读面 + ED-B 门面 + Core 总线）→ 订阅 EditorSelectionChanged / EditorPlayModeChanged → 空树缓存 → Panel_LoadState 恢复布局态。

### 4.2 每帧更新（Panel_Draw，A3 调度）
①缓存有效性检查：结构命令生效帧/场景切换帧/悬亡检测触发 → 失效页重建（分页查询：Scene 只读面按页取可见句柄）→ ②ImGui 树绘制（白名单内）：展开态渲染、过滤框、多选高亮（对照选中集快照）→ ③交互提交：点击/框选 → ED-B Select_Add/Remove；重命名/重排/删除/创建 → 构造变更命令 → ED-B Cmd_Enqueue（**结构变更一律转命令**）。

### 4.3 异步/事件
无自有异步；事件驱动高亮与只读锁定（§2 事件入口），非每帧轮询。

### 4.4 销毁
A3 关停：Panel_SaveState（树展开态/过滤/分页）→ 实例销毁；事件订阅随实例注销。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Scene 只读查询失败 | 当帧保持上次缓存展示 + 具名日志；连续失败降级为静态快照展示 | 面板不崩溃（进程级软隔离兜底归 A3） |
| 悬亡句柄入树缓存 | 代际校验灰化标记，不提交选中；PurgeStale 后自然消失 | 无告警 |
| ED-B 选中上限 Err | 面板内提示态（多选截断说明），集不变 | — |
| 结构命令入队 Err（栈满） | 面板内提示"操作不可撤销入栈"，命令不入栈仍可单发（降级为不可回滚单操作需用户确认） | v1 简化：直接拒绝 + 提示 |
| 播放态结构变更请求 | 只读锁定拒绝 + 提示 | — |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Panel_Draw @1 万实体典型布局 | 编辑态 3ms/帧总账内的主消费者（详设 §6） | 分页可见集 O(页大小) 绘制 |
| @10 万实体 | 分页+过滤保证可见集恒定 O(页大小)，**禁全量遍历** | 风险点红线（详设 §6 第 1 条） |
| 缓存重建 | O(页大小) 失效页查询 | 结构变更帧触发 |
| 播放态 | 只读锁定后跳过交互提交，绘制 ≤1ms 总账份额 | MEM-R05：稳态 0 堆分配（复用 FrameArena/池，P2-2） |
| 复杂度 | 绘制 O(可见集)；重建 O(页查询) | 无全量热点 |
| 压测指标（M6） | 10 万实体分页滚动全程 60fps；1 万实体编辑操作全程 ≥60fps；过滤输入实时响应 ≤1 帧 | 归入模块级 §6/§8 |

## 7. 序列化/持久化规则

- 仅 Panel_SaveState/LoadState 参与的**面板状态项**（树展开态/过滤条件/分页位置），由 ED-A3 聚合落盘 .keditor（internal，无兼容承诺）；
- 场景数据持久化零触碰（Scene 格式 0x0003）；无其他序列化规则。

## 8. 单元测试清单（工单编号 EDH-1~）

| # | 类别 | 用例 |
|---|---|---|
| EDH-1 | 正常 | 树遍历展示：Scene 只读桩构造三层树 → 展开态渲染层级正确 |
| EDH-2 | 正常 | 点击提交选中：ED-B Select_Add 桩收到正确句柄；高亮随 EditorSelectionChanged 刷新 |
| EDH-3 | 正常 | 重命名转命令：ED-B Cmd_Enqueue 收到语义完整命令对象 |
| EDH-4 | 边界 | 多选提交至 1024 边界：ED-B Err → 面板提示态，集不变 |
| EDH-5 | 边界 | 过滤条件空串/纯空白/超长：过滤不崩溃、空结果态正确 |
| EDH-6 | 边界 | 分页游标越界（末页删除实体后）：自动回退有效页，无空白崩溃 |
| EDH-7 | 边界 | 播放态锁定：交互提交全拒、绘制照常；退出恢复 |
| EDH-8 | 异常 | 悬亡句柄在缓存中：灰化不提交；场景切换清空后无悬引用 |
| EDH-9 | 异常 | Scene 查询失败：上帧缓存展示 + 日志；连续失败降级静态快照 |
| EDH-10 | 异常 | Cmd_Enqueue 栈满 Err：拒绝 + 提示，无半入队 |
| EDH-11 | 并发 | [Game] 线程外 Panel_Draw：断言触发 |
| EDH-12 | 并发 | Draw 与 OnSelectionChanged 同帧交错：高亮一致快照，无撕裂 |
| EDH-13 | 合规扫描 | ImGui 符号仅绘制调用类（后端生命周期符号零命中，Init/NewFrame/绑定族）；ui 符号零引用；Scene 写路径/直改符号零命中；ECS CommandBuffer 直调零命中（唯一入队点归 ED-B）；RAHI 零引用 |

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 权衡工单）

| # | 权衡点 | 候选 | 建议/倾向 |
|---|---|---|---|
| EDH-W1 | 树缓存粒度：每帧重建可见页 vs 脏标记失效重建 | A=每帧重建；B=脏标记失效重建 | 倾向 B：Inspector 同款脏标记口径（详设 §6 风险点第 2 条一致性）；失效源=结构命令生效/场景切换/悬亡 |
| EDH-W2 | 分页策略可见面：固定页大小 vs 动态视口裁剪 | A=固定页；B=视口裁剪（虚拟列表） | 倾向 B：虚拟列表免翻页交互，可见集恒定；实现随 M6 不冻结，两者均不破边界 |
| EDH-W3 | 结构变更命令的语义定义权：本叶内联定义 vs 提升至契约头共享（重排命令被 ED-D3 拖放复用） | A=内联；B=契约头共享命令类型 | 倾向 B：ED-D3 拖放实例化/ED-D2 增删组件与树操作共享命令族，契约头定义防重复发明 |
