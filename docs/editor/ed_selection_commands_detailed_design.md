# ED-B 选中与命令栈（selection_command）· 叶子精细设计

> 上位文档：[split_L1.md](split_L1.md) §4.2 ED-B（收口评审通过 2026-11-29）· [editor_module_detailed_design.md](../editor_module_detailed_design.md) v1.3 · [global_deps.md](../global_deps.md) v1.4
> 叶子状态：v1.0 评审通过+冻结落卷（2026-11-29，批次 3）　预估业务 C++ 行数 ~380（≤500 ✅）
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 EDGZ-W1 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> **硬红线扫描项（§8 逐项对应）**：①**零 ImGui 符号叶**（裁剪态与播放锁定态共享本核心的结构前提）；②ui 边界隔离：禁依赖 ui 模块任何符号；③不涉相机集义务；④**ECS CommandBuffer 唯一入队/flush 点（编辑器不设独立同步点）——本叶是 S6 落位叶**；⑤不涉 Play 时序（ED-C）；⑥不涉 Physics→Renderer 符号。

## 1. 模块定位与边界

### 1.1 做什么
- **选中集**：Entity 句柄集（≤1024），增删/代际校验/悬亡清除（无告警，正常场景操作）/跨场景切换清空；发布 EditorSelectionChanged；
- **命令栈**：Undo 队列（≤256 步，O(1) 增删 / O(栈深) 回滚）；命令入队→同步点生效→Undo 回滚语义→越界 Undo 拒绝；
- **变更通道（S6 唯一落位叶）**：变更命令经 **ECS CommandBuffer 公共接口**入队，与游戏系统共用 ECS 同步点（S1/S2）flush——**编辑器不设独立同步点**；
- 播放态/裁剪态下状态核心照常服务（零绘制依赖）。

### 1.2 不做什么
- 命令业务语义定义（各面板/Gizmo 叶提交方定义，本叶只管栈与队列）；直接写组件状态（只经 CommandBuffer）；Play 时序（ED-C）；任何绘制。

### 1.3 允许依赖
- 层内：无出边（被 A1/D1/D2/D3/E2 单向依赖）；
- 模块级：ECS（CommandBuffer 公共接口）、Core（事件总线）、Math（句柄代际校验原语）——global_deps.md v1.4 editor 允许集内。

### 1.4 禁止依赖（禁止调用清单）
- ImGui 一切符号（**零 ImGui 叶**）；RAHI 一切符号；
- **ui 模块任何符号**（ui 边界隔离义务）；
- World 内部指针、组件指针跨同步点缓存（详设 §3 禁止项，与运行时同规）；
- **独立同步点创建**（编辑器不设独立同步点红线）；
- 绕过 CommandBuffer 的任何实体变更（S6 红线）；
- Scene/Renderer/Physics/Asset 符号（不在本叶最严格子集内）。

## 2. 对外公开API契约（签名级）

> 线程标注：全部 [Game]。ABI 档位：v1-evolving（状态核心层内门面）；EditorSelectionChanged 事件 payload 属 S8 登记面（Core 总线）。

| 签名 | 参数 | 返回 | 约束 |
|---|---|---|---|
| `fn Select_Add(h: EntityHandle) -> Result<void>` | 句柄 | Ok / Err(上限 1024) | [Game]；代际校验失败静默拒收 |
| `fn Select_Remove(h: EntityHandle) -> void` | 句柄 | void | [Game]；不存在则 no-op |
| `fn Select_Clear() -> void` | 无 | void | [Game]；跨场景切换/播放进入由消费路径触发 |
| `fn Select_Get() -> const SelectionSet&` | 无 | 只读选中集 | [Game]；返回只读视图，禁缓存底层容器 |
| `fn Select_PurgeStale() -> usize` | 无 | 清除数 | [Game]；悬亡代际校验清除，**无告警**（§5 第 4 行） |
| `fn Cmd_Enqueue(cmd: EditorCommand) -> Result<void>` | 变更命令（提交方定义语义） | Ok / Err(栈满 256) | [Game]；**唯一入队点**；内部转 ECS CommandBuffer 入队 |
| `fn Cmd_FlushAtSyncPoint() -> void` | 无 | void | [Game]；A1 门控调用；**共用 ECS S1/S2 同步点 flush，不创建独立同步点** |
| `fn Cmd_Undo() -> Result<void>` | 无 | Ok / Err(栈空越界拒绝) | [Game]；O(栈深) 回滚；回滚自身经 CommandBuffer 逆命令入队 |
| `fn Cmd_CancelActive() -> void` | 无 | void | [Game]；关停段②步：取消活跃编辑操作、封账命令栈 |
| `fn Cmd_Depth() -> usize` | 无 | 栈深 | [Game]；诊断只读 |

- 错误码：复用 Core 0x0001_0002（上限/越界拒绝，message 具名 selection/command）；0x0009 预留无自有错误码；
- ABI 稳定标记：全表 v1-evolving；EditorSelectionChanged payload = {选中集快照（句柄数组），变更类型}，经 Core 总线发布。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 数据 | 所有权 | 生命周期 | 指针/引用约束 |
|---|---|---|---|
| 选中集（句柄集，容量 1024） | 本叶独有（Tag=Editor） | EditorInit → Shutdown；跨场景清空 | 只持 Entity 句柄（详设 §3 所有权）；禁 World 内部指针；Select_Get 返回只读视图禁缓存容器 |
| 命令栈（Undo 队列，深度 256） | 本叶独有 | EditorInit → Shutdown；**不持久化（会话级）** | 命令对象为提交方定义数据，本叶不解释语义；撤销栈与重做指针同栈管理 |
| CommandBuffer 引用（ECS 公共接口） | A1 注入，归 Editor 上下文 | EditorInit → Shutdown | 经公共接口入队；禁缓存其内部指针/组件指针跨同步点（详设 §3） |
| 代际校验原语（Math） | 无状态引用 | 会话级 | 仅句柄代际比对，零状态 |
| 事件发布通道（Core 总线） | 无状态引用 | 会话级 | EditorSelectionChanged 发布点唯一归本叶 |

## 4. 关键时序流程

### 4.1 初始化
A1 装配注入（CommandBuffer 公共面 + Core 总线）→ 选中集/命令栈空态构造 → 订阅场景切换类事件（跨场景清空触发源，经 Core 总线）。

### 4.2 每帧更新（编辑/播放/裁剪三态均运行——零 ImGui 结构前提）
①各面板/Gizmo 提交：Select_* / Cmd_Enqueue（入队即 CommandBuffer 入队）→ ②悬亡清除：Select_PurgeStale（代际校验，清除无告警）→ ③A1 门控调 Cmd_FlushAtSyncPoint：与游戏系统共用 S1/S2 同步点 flush（**不设独立同步点**）→ ④选中集变更帧发布 EditorSelectionChanged。播放态照常（播放锁定的是面板写入口，状态核心仍服务 Undo 查询等只读面）。

### 4.3 异步/事件
无自有异步线程；发布 EditorSelectionChanged（S8）；订阅场景切换事件清空选中；播放/裁剪态不改变本叶事件面。

### 4.4 销毁
A1 关停②步 → Cmd_CancelActive：活跃编辑操作取消（拖拽中命令丢弃）、命令栈封账（禁再入队）、CommandBuffer 未 flush 项按 ECS 公共面回滚语义处理 → 状态销毁。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 选中实体悬亡 | 句柄代际校验 → 清除选中 + **无告警**（正常场景操作，详设 §5 第 4 行） | — |
| 选中集满 1024 | Select_Add Err 具名，现有集不变 | — |
| 命令栈满 256 | Cmd_Enqueue Err 具名；**不自动挤栈**（语义保守，防静默丢步） | 提交方收到 Err 自行降级提示 |
| 越界 Undo（栈空） | Err 拒绝 | — |
| CommandBuffer flush 失败 | 命令标记失效 + 具名日志；命令栈该步作废，Undo 链截断至最后成功步 | 不阻断编辑器 |
| 跨场景切换时栈非空 | 封账清栈 + 选中清空 + 具名日志（防跨场景误回滚） | — |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 选中增删 | O(1) 均摊（详设 §6） | 容量 1024 上限内 |
| 命令入队/回滚 | O(1) 入队 / O(栈深) 回滚（详设 §6） | 栈深 ≤256，回滚最坏 O(256) 可接受 |
| PurgeStale | O(选中数) 每帧 | ≤1024；热点（每帧必经），代际比对为整数比对，预算 ≤0.01ms |
| 播放态稳态 | **0 堆分配**（MEM-R05 延伸：本叶在播放态稳态路径上） | 预分配栈/集容量 |
| 裁剪态 | 照常服务（≤0.1ms 总账内的状态逻辑份额） | 零 ImGui 结构前提 |
| 压测指标（M6） | 1 万实体 60fps 编辑全程选中/命令混合操作；切换 100 次播放/编辑内存无增长（与 ED-C 联测）；越界 Undo 连续 1000 次无异常 | 归入模块级 §6/§8 |

## 7. 序列化/持久化规则

- **命令栈不持久化（会话级）**——详设 §7 明示；选中集不持久化（会话级）；本叶无任何落盘；注明：无需序列化规则。

## 8. 单元测试清单（工单编号 EDS-1~）

| # | 类别 | 用例 |
|---|---|---|
| EDS-1 | 正常 | 选中增/删/查基本语义；EditorSelectionChanged 恰在变更帧发布一次 |
| EDS-2 | 正常 | 命令入队→共用 S1/S2 同步点生效→实体状态按命令语义变更（ECS 桩断言） |
| EDS-3 | 正常 | Undo 栈回滚语义：N 步入队→连续 Undo 逆序还原，每步经 CommandBuffer 逆命令 |
| EDS-4 | 边界 | 选中集至 1024 上限：第 1025 个 Err；删除后可再增 |
| EDS-5 | 边界 | 命令栈至 256 深度：第 257 步 Err 不挤栈；Undo 后可再入队 |
| EDS-6 | 边界 | 空栈越界 Undo：Err 拒绝连续 1000 次 |
| EDS-7 | 边界 | 跨场景切换：选中清空 + 栈封账清栈 + 日志 |
| EDS-8 | 边界 | 播放态：状态核心照常服务（Select_Get/Undo 只读与回滚可用，入队面按锁定语义） |
| EDS-9 | 边界 | 裁剪态：照常服务（A1 门控不裁剪本叶） |
| EDS-10 | 异常 | 悬亡句柄 Select_Add：静默拒收无告警；已选中句柄悬亡 PurgeStale 清除无告警 |
| EDS-11 | 异常 | flush 失败：该步作废、Undo 链截断至最后成功步、后续 Undo 不触作废步 |
| EDS-12 | 异常 | 活跃拖拽中 CancelActive：半成品命令丢弃、栈账目一致 |
| EDS-13 | 并发 | [Game] 线程外调用全门面：断言触发 |
| EDS-14 | 并发 | 入队与 FlushAtSyncPoint 同帧交错（构造）：同步点内一致快照，无撕裂/双 flush |
| EDS-15 | 合规扫描 | **零 ImGui 符号零命中**；ui 符号零引用；**独立同步点创建符号零命中**（S6 红线）；绕过 CommandBuffer 的实体写符号零命中；World 内部指针/跨同步点组件指针缓存零命中；RAHI 零引用 |

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 权衡工单）

| # | 权衡点 | 候选 | 建议/倾向 |
|---|---|---|---|
| EDS-W1 | 栈满策略：拒绝 vs 最旧挤出 | A=拒绝（保守）；B=挤出最旧（无限 Undo 体验） | 倾向 A：静默丢步违背可回滚语义；256 深度 M6 足够，B 随体验数据复议 |
| EDS-W2 | Undo 回滚的命令形态：预存逆命令 vs 派生逆命令 | A=提交方同时登记逆命令；B=本叶由命令描述派生 | 倾向 A：语义定义权归提交方（本叶不解释业务），B 需本叶理解语义=越界 |
| EDS-W3 | 悬亡清除时机：每帧 vs 同步点后 | A=每帧 PurgeStale；B=flush 后单点清除 | 倾向 B：与 flush 联动可少一轮全量校验；A 作兜底保留开关，随性能数据定 |
