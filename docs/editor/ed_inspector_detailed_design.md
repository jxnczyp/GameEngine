# ED-D2 Inspector 面板（inspector_panel）· 叶子精细设计

> 上位文档：[split_L1.md](split_L1.md) §4.3 ED-D2（收口评审通过 2026-11-29）· [editor_module_detailed_design.md](../editor_module_detailed_design.md) v1.3 §2 面板清单第 2 项 · [global_deps.md](../global_deps.md) v1.4
> 叶子状态：v1.0 评审通过+冻结落卷（2026-11-29，批次 3）　预估业务 C++ 行数 ~450（≤500 ✅；若精细设计超限，裁剪方向=类型编辑器表外置数据驱动，届时评估非本层决策）
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 EDGZ-W1 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> **硬红线扫描项（§8 逐项对应）**：①ImGui 符号：**使用**（仅 `src/editor/` 白名单内绘制调用，DEP-R07 [AUTO]；后端生命周期符号禁入）；②ui 边界隔离：禁依赖 ui 模块任何符号；③不涉相机集义务；④编辑提交一律转命令入 ED-B（CommandBuffer 唯一入队点在 ED-B）；⑤播放期只读锁定（消费 EditorPlayModeChanged）；⑥不涉 Physics→Renderer 符号。**Payload 红线落位叶：物理等语义组件编辑只经 ECS 组件 Payload + Scene 序列化路径，与运行时一致（详设 §1.2）**。

## 1. 模块定位与边界

### 1.1 做什么
- 选中实体组件属性查看与编辑：组件增删/字段编辑**转变更命令入 ED-B**（语义可回滚，详设 §1.2 Undo 口径）；
- Payload 语义组件（物理等）编辑**只经 ECS 组件 Payload + Scene 序列化路径，与运行时一致**（§1.2 红线落位）；
- 每帧重读的脏标记优化（M6+，不冻结——详设 §6 风险点第 2 条）；
- 播放期只读锁定（消费 EditorPlayModeChanged）。

### 1.2 不做什么
- 物理体/Jolt 状态直改（§1.2）；Undo 数据模型（ED-B）；命令业务语义发明（提交方定义、ED-B 管栈）；场景结构操作（ED-D1）；组件数据直写（只经 ED-B 命令→CommandBuffer）。

### 1.3 允许依赖
- 层内：D2→B（变更提交，权威边）；被 A3 构造注册（契约头接口，不 include A3 私有头）；
- 模块级：ECS（组件公共面/Payload）、Scene（序列化路径公共面）、Core（事件总线）、Math——global_deps.md v1.4 editor 允许集内。

### 1.4 禁止依赖（禁止调用清单）
- 物理体/Jolt 状态直改（§1.2）；RAHI 一切符号；**ui 模块任何符号**（ui 边界隔离义务）；
- World/组件指针缓存跨同步点（详设 §3 禁止项，与运行时同规）；
- 绕过 ED-B 的任何变更提交（S6 红线延伸）；
- ECS CommandBuffer 直调（唯一入队点归 ED-B）；Scene 写路径直调（序列化路径公共面仅用于 Payload 编辑语义）。

## 2. 对外公开API契约（签名级）

> 线程标注：全部 [Game]。ABI 档位：实现 editor_panel.h 契约头接口（v1-evolving，与 D1 同款六接口签名，注册侧 ED-A3）；类型编辑器注册面 v1-evolving（M6 迭代不冻结）。

| 签名 | 参数 | 返回 | 约束 |
|---|---|---|---|
| `fn Panel_Draw(ft) -> void` | 帧时间（契约头） | void | [Game]；A3 调度；try-catch 由 A3 施加 |
| `fn Panel_OnSelectionChanged(payload) -> void` | EditorSelectionChanged payload | void | [Game]；切换编辑目标（取选中集首实体为主目标） |
| `fn Panel_OnPlayModeChanged(payload) -> void` | EditorPlayModeChanged payload | void | [Game]；播放期只读锁定 |
| `fn TypeEditor_Register(typeId, editor) -> Result<void>` | 组件类型 id + 编辑器描述（数据驱动表项） | Ok / Err(重复注册) | [Game]；装配期注册；Payload 类型编辑器经同一表 |
| `fn Panel_SaveState() -> LayoutState` | 无 | 面板状态（展开组件组/锁定目标标志） | [Game]；A3 保存回调 |
| `fn Panel_LoadState(s) -> void` | 状态 | void | [Game]；A3 恢复回调 |

- 错误码：本叶无自有错误码（0x0009 预留）；ED-B Err 转面板提示态；Payload 序列化失败转提示 + 放弃该次编辑；
- ABI 稳定标记：契约头接口 v1-evolving；TypeEditor_Register 为 M6 迭代面。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 数据 | 所有权 | 生命周期 | 指针/引用约束 |
|---|---|---|---|
| 编辑目标句柄（选中集首实体） | 本叶独有（Tag=Editor） | 会话级；选中变更/悬亡/场景切换时重取 | 只持 Entity 句柄；**禁 World/组件指针缓存跨同步点**（详设 §3） |
| 属性视图脏标记（组件版本号快照） | 本叶独有 | 会话级；命令生效帧失效 | 仅比对句柄代际+版本，不解引用组件内存 |
| 类型编辑器表（typeId → 编辑器描述，数据驱动） | 本叶独有 | 装配注册 → Shutdown | 编辑器描述为数据表项非实现对象；Payload 类型表项随注册面扩展 |
| 草稿编辑态（未提交字段草稿） | 本叶独有 | 帧级~提交时 | 提交即转命令；目标切换/播放锁定即弃草稿 |
| ECS 组件公共面/Payload 引用 | A1→A3 注入 | EditorInit → Shutdown | 禁缓存内部指针（API-R01/R06）；Payload 编辑经公共面 |
| Scene 序列化路径公共面引用 | A1→A3 注入 | 同上 | 仅 Payload 编辑语义使用，与运行时一致 |

## 4. 关键时序流程

### 4.1 初始化
A3 构造注入（ECS 组件公共面 + Scene 序列化面 + ED-B 门面 + Core 总线）→ 类型编辑器表装配期注册（内置类型 + Payload 类型）→ 订阅 EditorSelectionChanged / EditorPlayModeChanged → Panel_LoadState。

### 4.2 每帧更新（Panel_Draw）
①脏检查：目标句柄/组件版本 vs 快照 → 脏则重读（公共面查询）；非脏复用缓存（M6+ 脏标记优化口径）→ ②属性绘制：字段编辑器按类型表分派；Payload 组件经 Payload 编辑面（与运行时一致语义）→ ③提交：字段确认 → 构造变更命令（含逆命令语义登记，EDS-W2 口径提交方定义）→ **ED-B Cmd_Enqueue** → 命令生效帧（S1/S2 flush 后）脏标记失效重读 → ④组件增删 → 同转命令提交。

### 4.3 异步/事件
无自有异步；事件驱动目标切换与只读锁定，非轮询。

### 4.4 销毁
A3 关停：草稿弃置 → Panel_SaveState（展开组/锁定标志）→ 实例销毁、订阅注销。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 编辑目标悬亡（场景操作删除） | 代际校验 → 清空属性视图 + 无告警 | — |
| Payload 序列化失败 | 放弃该次编辑 + 提示，组件保持原值 | 不落半成态 |
| 组件查询失败（公共面 Err） | 属性视图显示"不可用"态 + 具名日志；下帧脏标记强制重试 | — |
| Cmd_Enqueue Err（栈满/锁定拒绝） | 面板提示，草稿保留可再提交 | — |
| 未知 typeId 绘制请求 | 显示原始数据兜底视图（hex/原始字段），不崩溃 | — |
| 播放态编辑请求 | 只读锁定拒绝 + 提示，草稿冻结 | — |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Panel_Draw @单实体典型组件组 | 编辑态 3ms 总账内主消费者（详设 §6）；M6+ 脏标记后稳态只绘制缓存 | 风险点第 2 条口径 |
| 类型分派 | O(组件字段数) 表驱动 | 无虚调用风暴 |
| 播放态 | 只读锁定绘制 ≤1ms 总账份额 | MEM-R05 稳态 0 堆分配（FrameArena/池，P2-2） |
| 复杂度 | O(字段数)/帧（非脏时 O(1) 脏检查） | — |
| 热点 | 每帧重读组件（M6 前口径） | M6+ 脏标记收敛；表驱动分派为次热点 |
| 压测指标（M6） | 1 万实体 + Inspector 常开 60fps；脏标记生效后稳态 Draw ≤0.3ms；100 实体快速切换选中无卡顿帧 | 归入模块级 §6/§8 |

## 7. 序列化/持久化规则

- 仅 Panel_SaveState/LoadState 参与的面板状态项（展开组件组/锁定标志）经 ED-A3 落盘 .keditor（internal）；
- **组件/Payload 数据持久化全部经 Scene 序列化路径（运行时一致）与 Scene 格式 0x0003——本叶不发明任何组件持久化格式**（§7 红线落位）；无其他序列化规则。

## 8. 单元测试清单（工单编号 EDI-1~）

| # | 类别 | 用例 |
|---|---|---|
| EDI-1 | 正常 | 选中切换 → 属性视图重读正确（公共面桩）；字段提交 → ED-B 收到含逆命令语义的命令 |
| EDI-2 | 正常 | 组件增删 → 转命令提交；生效帧脏标记失效重读 |
| EDI-3 | 正常 | Payload 组件编辑：经 Payload + Scene 序列化路径语义（桩断言调用面=公共面，非直改） |
| EDI-4 | 边界 | 空选中/多选中：视图空态/首目标态正确；目标切换草稿弃置 |
| EDI-5 | 边界 | 未知 typeId：原始数据兜底视图不崩溃 |
| EDI-6 | 边界 | 播放锁定：全部编辑请求拒绝、草稿冻结；退出恢复且脏标记失效 |
| EDI-7 | 异常 | 编辑目标悬亡：视图清空无告警 |
| EDI-8 | 异常 | Payload 序列化失败：放弃编辑保持原值，无半成态 |
| EDI-9 | 异常 | Cmd_Enqueue Err（栈满/锁定）：提示且草稿保留 |
| EDI-10 | 异常 | 组件查询失败："不可用"态 + 下帧强制重试收敛 |
| EDI-11 | 并发 | [Game] 线程外 Panel_Draw：断言触发 |
| EDI-12 | 并发 | Draw 与 OnSelectionChanged/OnPlayModeChanged 同帧交错：一致快照无撕裂 |
| EDI-13 | 合规扫描 | ImGui 符号仅绘制调用类（后端生命周期符号零命中）；ui 符号零引用；**Jolt/物理体直改符号零命中**（§1.2）；绕过 ED-B 的变更提交符号零命中；跨同步点组件指针缓存零命中；RAHI 零引用 |

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 权衡工单）

| # | 权衡点 | 候选 | 建议/倾向 |
|---|---|---|---|
| EDI-W1 | 行数超限风险对冲：类型编辑器实现态（硬编码分派 vs 数据驱动外置表） | A=硬编码 switch 分派；B=数据驱动外置表（详设已预登记裁剪方向） | 倾向 B：~450 行逼近上限，B 可裁类型编辑器表外置；M6 前先 A 落地、超限即切 B |
| EDI-W2 | Payload 编辑的提交粒度：逐字段 vs 整组件快照提交 | A=逐字段（Undo 细粒度）；B=整组件快照（实现简） | 倾向 A：与 ED-B 逆命令口径（EDS-W2）配合语义最清晰；B 仅作 Payload 复杂类型的降级通道 |
| EDI-W3 | 草稿提交时机：焦点离开即提交 vs 显式 Apply 按钮 | A=焦点离开即提交（主流口径）；B=显式 Apply | 倾向 A：与命令栈回滚语义互补（错改可 Undo）；B 仅对高危 Payload 类型保留 |
