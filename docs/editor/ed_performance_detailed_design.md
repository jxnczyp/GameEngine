# ED-D5 Performance 面板（performance_panel）· 叶子精细设计

> 上位文档：[split_L1.md](split_L1.md) §4.3 ED-D5（收口评审通过 2026-11-29）· [editor_module_detailed_design.md](../editor_module_detailed_design.md) v1.3 §2 面板清单第 5 项 · [global_deps.md](../global_deps.md) v1.4
> 叶子状态：v1.0 评审通过+冻结落卷（2026-11-29，批次 3）　预估业务 C++ 行数 ~180（≤500 ✅）
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 EDGZ-W1 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> **硬红线扫描项（§8 逐项对应）**：①ImGui 符号：**使用**（仅 `src/editor/` 白名单内绘制调用，DEP-R07 [AUTO]；后端生命周期符号禁入）；②ui 边界隔离：禁依赖 ui 模块任何符号；③不涉相机集义务（视口面消费归 ED-E1）；④不涉 CommandBuffer（纯只读）；⑤不涉 Play 时序（**播放态更新频率收紧项落位本叶**——§6 P2-3 口径）；⑥不涉 Physics→Renderer 符号。**S1 接缝消费叶：QueryStats 族经 Profiler/Renderer 公共只读面，零写。**

## 1. 模块定位与边界

### 1.1 做什么
- 性能只读观测展示：读 **QueryStats 族公共只读面**（Profiler/Renderer 两路，DAG 合法边）——帧时间/调度分段/渲染统计等既有统计项；
- 预算超限告警展示：**StatsBudgetBreach 事件订阅**（Core 总线，S8）；
- 采样频率控制：**播放态 ≤1ms 预算内的面板更新频率收紧项**（详设 §6 P2-3 口径落位——播放态降采样/降频绘制）。

### 1.2 不做什么
- 任何状态写入（纯消费零写）；profiler 配置变更（采样器开关/埋点增减归 Profiler 自己的公共面，本叶不触碰）；业务调用；QueryStats 之外的性能符号（私有计时/自建统计禁止——防第二统计源）；物理统计细节（QueryPhysicsStats 归 ED-F）。

### 1.3 允许依赖
- 层内：无出边（只读面板，split_L1 §3.1 权威图）；被 A3 构造注册（契约头接口，不 include A3 私有头）；
- 模块级：Profiler、Renderer（**QueryStats 族公共只读面**——S1 接缝合法消费）、Core（事件总线）——global_deps.md v1.4 editor 允许集内。

### 1.4 禁止依赖（禁止调用清单）
- 任何写路径符号（Profiler/Renderer 配置写、状态写）；**QueryStats 之外的性能符号**（含自建计时器、直接读 Profiler 内部结构）；RAHI 一切符号；**ui 模块任何符号**（ui 边界隔离义务）；ED-B/ED-C 门面（层内无出边）；服务内部指针缓存跨 Shutdown；QueryPhysicsStats（归 ED-F 专责，防双源展示漂移）。

## 2. 对外公开API契约（签名级）

> 线程标注：全部 [Game]。ABI 档位：实现 editor_panel.h 契约头接口（v1-evolving，与 D1~D4 同款六接口签名，注册侧 ED-A3）。

| 签名 | 参数 | 返回 | 约束 |
|---|---|---|---|
| `fn Panel_Draw(ft) -> void` | 帧时间（契约头） | void | [Game]；A3 调度；try-catch 由 A3 施加；播放态内部降频（收紧项） |
| `fn Panel_OnPlayModeChanged(payload) -> void` | EditorPlayModeChanged payload | void | [Game]；播放进入 → 更新频率收紧（P2-3）；退出恢复 |
| `fn Panel_OnBudgetBreach(payload) -> void` | StatsBudgetBreach payload | void | [Game]；告警条目入展示队列 |
| `fn Panel_SaveState() -> LayoutState` | 无 | 面板状态（展示分组开关/采样档位偏好） | [Game]；A3 保存回调 |
| `fn Panel_LoadState(s) -> void` | 状态 | void | [Game]；A3 恢复回调 |
| `fn Panel_SetEnabled(e) -> void` | 开关 | void | [Game]；A3 软隔离执行面 |

- 错误码：本叶无自有错误码（0x0009 预留）；QueryStats 失败转展示"暂无数据"态，不上抛；
- ABI 稳定标记：契约头接口 v1-evolving；统计项展示清单随 M6 迭代不冻结。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 数据 | 所有权 | 生命周期 | 指针/引用约束 |
|---|---|---|---|
| 统计快照缓存（QueryStats 返回值拷贝，帧级） | 本叶独有（Tag=Editor） | 帧级~下次采样覆盖 | QueryStats 返回值为值语义快照；禁缓存底层统计结构指针；禁跨帧引用统计内存 |
| 告警条目队列（Breach 事件摊平） | 本叶独有 | 会话级；容量上限截断 | 仅事件 payload 拷贝 |
| 采样节拍器（编辑态 N 帧一采/播放态收紧档） | 本叶独有 | 会话级 | 档位为内部策略（M6 不冻结） |
| 展示分组开关 | 本叶独有 | 会话级；入 Panel_SaveState | 纯编辑器数据 |
| Profiler/Renderer QueryStats 只读面引用 | A1→A3 注入 | EditorInit → Shutdown | 禁缓存内部指针（API-R01/R06）；只读面 |

## 4. 关键时序流程

### 4.1 初始化
A3 构造注入（Profiler/Renderer QueryStats 只读面 + Core 总线）→ 订阅 StatsBudgetBreach / EditorPlayModeChanged → Panel_LoadState（分组开关/采样档）。

### 4.2 每帧更新（Panel_Draw）
①采样节拍判定：编辑态按档采样 QueryStats（Profiler/Renderer 两路批量取）；**播放态收紧档降频**（P2-3：≤1ms 总账内的更新频率收紧）→ ②统计展示绘制（白名单内）：分组表格/曲线 → ③告警区：Breach 事件队列渲染与过期清理。

### 4.3 异步/事件
无自有异步；StatsBudgetBreach 事件驱动告警展示（非轮询 breach）；EditorPlayModeChanged 驱动采样档切换。

### 4.4 销毁
A3 关停：订阅注销 → Panel_SaveState → 实例销毁。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| QueryStats 查询失败（任一路） | 该路显示"暂无数据"态 + 具名日志；另一路照常 | — |
| Breach 事件风暴 | 队列容量上限截断 + 折叠计数展示 | — |
| 统计字段缺失/版本差异（Profiler 演进） | 字段级缺省展示（"—"），不崩溃 | 展示清单 v1-evolving 口径 |
| 播放态采样超预算（收紧档实测超） | 再降档（减采样率/减展示组），具名日志 | 收紧项自适应性 |
| 面板异常 | A3 try-catch 软隔离 → 单面板禁用 | — |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Panel_Draw 编辑态 | 3ms 总账份额内 ≤0.3ms | 采样批 O(统计项)，绘制 O(可见项) |
| Panel_Draw 播放态（收紧档） | **≤1ms 总账内 ≤0.1ms**（P2-3 收紧项落位） | 降频 + 减组 |
| 裁剪态 | 0（A1 门控不调度） | — |
| 复杂度 | O(统计项)/采样帧 | — |
| 热点 | QueryStats 批量取 + 曲线历史缓存 | 历史环形定容，稳态 0 分配（MEM-R05 播放态口径） |
| 压测指标（M6） | 播放态 1 万实体满载下本面板收紧档 ≤0.1ms；Breach 风暴 100 条/帧 60fps；会话 1 小时曲线缓存容量恒定 | 归入模块级 §6/§8 |

## 7. 序列化/持久化规则

- 仅 Panel_SaveState/LoadState 参与的面板状态项（分组开关/采样档偏好）经 ED-A3 落盘 .keditor（internal）；
- 统计数据/告警历史**不持久化**（会话级）；无其他序列化规则。

## 8. 单元测试清单（工单编号 EDPF-1~）

| # | 类别 | 用例 |
|---|---|---|
| EDPF-1 | 正常 | QueryStats 两路采样 → 展示项与桩统计值逐项一致 |
| EDPF-2 | 正常 | StatsBudgetBreach 事件 → 告警条目展示与过期清理 |
| EDPF-3 | 正常 | 播放态进入 → 采样档收紧（采样频率桩断言）；退出恢复 |
| EDPF-4 | 边界 | 空统计（未采样首帧）："暂无数据"态 |
| EDPF-5 | 边界 | Breach 队列容量上限：截断 + 折叠计数 |
| EDPF-6 | 边界 | 统计字段缺失：字段级"—"缺省不崩溃 |
| EDPF-7 | 边界 | 面板禁用：零采样零绘制；恢复后节拍重置 |
| EDPF-8 | 异常 | 单路 QueryStats 失败：该路"暂无数据"、另一路照常 |
| EDPF-9 | 异常 | 收紧档实测超预算：自动再降档 + 日志 |
| EDPF-10 | 异常 | 事件 payload 异常/空：安全忽略不崩溃 |
| EDPF-11 | 并发 | [Game] 线程外 Panel_Draw：断言触发 |
| EDPF-12 | 并发 | Draw 与 OnBudgetBreach/OnPlayModeChanged 同帧交错：一致快照无撕裂 |
| EDPF-13 | 合规扫描 | ImGui 符号仅绘制调用类（后端生命周期符号零命中）；ui 符号零引用；**写路径符号零命中**（Profiler/Renderer 配置写、状态写）；**QueryStats 之外性能符号零命中**（自建计时器/内部结构直读/QueryPhysicsStats）；RAHI 零引用；层内出边零命中 |

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 权衡工单）

| # | 权衡点 | 候选 | 建议/倾向 |
|---|---|---|---|
| EDPF-W1 | 播放态收紧档形态：降采样频率 vs 降绘制内容（减组）vs 两者组合 | A=降频；B=减组；C=组合 | 倾向 C：先降频（零信息损失延后），仍超再减组；自适应档位随压测数据定档 |
| EDPF-W2 | 曲线历史缓存容量与归属：本叶环形 vs 曲线裁剪为开关式开关 | A=本叶定容环形；B=放弃曲线仅数值 | 倾向 A：曲线是性能面板核心价值；定容上限纳入 128MB 常驻账 |
| EDPF-W3 | QueryStats 消费粒度：两路各自批量 vs 汇聚聚合后展示 | A=各自批量直接展示（分 Profiler/Renderer 分组）；B=汇聚聚合 | 倾向 A：保持统计源语义不做二次加工（防第二统计源漂移）；聚合视图随 M6 需求复议 |
