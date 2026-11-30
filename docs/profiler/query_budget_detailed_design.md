# Profiler 叶子详设：PF-D 查询面与预算预警（query_budget）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已回填闭合；PFA-T3 维持 PF-ARB-3 在档 waiting，裁决后按 ARB 通道回填，不阻塞编码），接口冻结，module-implementer 编码闸门开放
> 上位文档：[profiler_module_detailed_design.md](../profiler_module_detailed_design.md) v1.3 §2.3 全部/§2.1（budgets 注入生命周期契约，R2 P2-4）/§3.5（禁持条款快照/span 两行）/§5（关断态查询/预算空注入两行）/§6（预算表预警行）· 拆分：[split_L1.md](split_L1.md) §3 PF-D 行
> 依赖权威：[global_deps.md](../global_deps.md) v1.4（`profiler: [core]` 唯一权威出边；app/editor 行含 Profiler = 顶层消费边）· [rules/engine_rules.yaml](../../rules/engine_rules.yaml)（banned_edges `Profiler→*`；DEP-R09 事件总线单向发布口径）
> 宪法锚点：DEP-R01/R03/R09/R11 · THR-R01/R03 · MEM-R01/R05 · API-R01/R02/R04/R06 · MemTag v1.2（**Tag=Profiler，PF-ARB-1 方案 A 落定**——预算表内存面预分配记账本叶关联执行）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈190 行（**≤500 达标，零豁免**）
> 已内化决议：**PF-ARB-1=A**（MemTag=Profiler）/ **PF-ARB-2=B**（专属采样线程 [Profiler]——本叶预算比对执行线程标注随交换点 = [Profiler] 采样线程，PerfBudgetBreach 发布执行面 = 采样线程；本叶零线程符号）/ **PF-ARB-9=②**（导出落盘经 Core §2.9 统一 IO 投递通道——本叶零落盘符号）；**PF-ARB-8 口径内化**：预算比对只产预警事件、红线升级流程归 CI/构建系统与 06 §1（本叶不执行）
> Core §1.1 CPU 打点划界承接：本叶 = 划界表"预算比对/查询面"承载层（详设 §1.4）；预算引用来自 Init 注入表（06 §3 禁止硬编码阈值副本口径——当前值从本查询面读取），比对仅产预警。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| guardian 叶子评审 | 评审通过 | 新模块第二批叶子评审（2026-11-29，归档 MODULE2-LEAF-RELEASE.md）：无硬违规，叶内工单分流闭环（放行+批处理已回填闭合；PFA-T3 维持 PF-ARB-3 在档 waiting，裁决后按 ARB 通道回填，不阻塞编码），接口冻结，编码闸门开放 |
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

数据消费门面（App/Editor 上行消费边，split_L1 定位逐字）：Query* 四公开 API 的门面形态与裁剪守卫落名、预算引用比对、PerfBudgetBreach 预警事件发布；读侧 [Any]，零写路径。

### 1.2 做什么 / 不做什么

- **做**：
  - **QueryFrameStats / QueryZoneReport / QueryCounterValue / QueryFrameHistory 门面**（调 PF-C 持权句柄/环形读取实现，值返回/引用计数持权交付；跨交换点持有违约 DEBUG 断言兜底；关断态返回零值空态**非错误**）；
  - **预算比对执行面**（注入表值拷贝登记后的引用读取，比对只在 [Profiler] 采样线程交换点序列内执行——PF-ARB-2 方案 B 落定的执行面随交换点；超预警线 → PerfBudgetBreach 经 Core 事件总线单向发布（DEP-R09：发布者不知订阅者）；比对仅产预警，红线升级流程不在本模块——PF-ARB-8 口径）；
  - **预算表登记接口**（Init 注入入口，值拷贝语义承接——R2 P2-4 生命周期契约：Init 返回后源 span 即可失效，Profiler 不保留调用方指针/引用；超内部预算表内界 → 截断 + DEBUG 告警降级）；
  - ZoneReport 句柄释放面（引用计数持权票据的 Release 门面，计数归 PF-C）。
- **不做**：快照/front 交换本体（归 PF-C，本叶只持权读取）、门控字与守卫宏本体（归 PF-A）、Init/Shutdown 会话（归 PF-E）、导出（归 PF-F）、任何堆分配（零分配面）、红线上报/构建失败触发（PF-ARB-8 口径：归 CI/构建系统与 06 §1 流程）、Editor 绘制语义（本叶是面板数据源终点——人工约束 8）。

### 1.3 允许依赖

- **层内**：PF-C（front 快照/帧历史持权读取）、PF-A（值类型/门控/错误口径）；
- **模块级**：Core（事件总线——PerfBudgetBreach 发布原语）。

### 1.4 禁止依赖 / 禁止调用清单

- PF-B/PF-E/PF-F 实现符号（层内边集 `{PF-D→PF-A, PF-D→PF-C}` 单向——split_L1）；
- 业务模块一切符号（含 Editor 绘制语义——DEP-R01 兜底）；
- front 指针直取/槽池内部布局触碰（双缓冲接缝封闭在 PF-C——split_L1 接缝唯一性口径）；
- `std::thread` 与任何线程创建（唯一线程面 = PF-E，PF-ARB-2 方案 B）；
- FileSystem/WriteFileBlocking/Core §2.9 IO 投递通道一切符号（落盘唯一接缝 = PF-F，PF-ARB-9 方案②）；
- 红线上报/构建失败触发（PF-ARB-8 边界——告警→构建失败→仲裁流程归 CI/构建系统与 06 §1）；
- 堆分配（零分配面——预算表内存面预分配由 PF-C 供，本叶仅值拷贝写入）；
- 平台条件编译（DEP-R03）。

### 1.5 硬红线三要素合规登记

| 硬红线 | 本叶合规行 |
|---|---|
| ① 编译期整体裁剪（PROF_GUARDED/PROF_GUARDED_EXPR v1-frozen 全 API 覆盖） | 本叶承载 4 个跨模块公开 API（Query*——App/Editor 顶层消费边调用点），**逐个标注裁剪态形态**（教训① 核查单位 = 调用点个体）：QueryFrameStats → PROF_GUARDED_EXPR(…, FrameStats{}) 零值替身；QueryZoneReport → 空句柄替身；QueryCounterValue → 替身 0；QueryFrameHistory → 空 span 替身；守卫宏本体与替身语义 v1-frozen 落 PF-A（本叶逐行落名引用）；ZoneReportRelease 模块内消费（裁剪态随实现单元整体排除） |
| ② 关断态 <5ns 单原子读门控 | 本叶无门控写职责：查询面为关断态**读侧降级面**——QueryFrameStats/QueryZoneReport/QueryCounterValue/QueryFrameHistory 返回零值空态（非错误，详设 §5 口径）；预算比对在关断态跳过（采样线程交换点空转联动）；本叶自身零门控读重复（单门控点原则，唯一读点在 PF-A 宏展开最前置 + IsEnabled） |
| ③ 零反向 require（DEP-R01 兜底） | 本叶零业务模块符号引用（含 Editor：仅被 Editor include，本叶零 Editor 符号——DEP-R07 面归属 Editor）；include 图断言出边仅层内 PF-A/PF-C 两条 + 模块级 Core 一条（机读 = banned_edges `Profiler→*` 通配禁令）；裁剪与否均成立 |

---

## 2. 对外公开 API 契约

> Query* 四 API 为**跨模块公开面**（App/Editor 上行消费边；签名唯一定义点 = PF-A prof_macros.h 契约头，本叶为门面实现归属叶）；BudgetTableRegister 为模块内消费面（PF-E Init 编排调用）。签名级契约、零实现代码；逐 API 线程标注（THR-R01）与裁剪态形态逐个登记（教训①）。

```
// ── 数据消费门面（跨模块公开 API；守卫形态逐个落名）──
fn QueryFrameStats() -> FrameStats
                                    // THR-R01: [Any]；读 front 快照（值返回，无生命周期约束），
                                    //  无锁（PF-C SnapshotAcquire+SnapshotFrameStats 值语义封装）；
                                    //  关断态返回零值空态（非错误——§5）；
                                    //  裁剪态调用形态：PROF_GUARDED_EXPR(QueryFrameStats(),
                                    //  FrameStats{}) 零值替身（详设 §2.3 逐字）
fn QueryZoneReport() -> ZoneReportHandle
                                    // THR-R01: [Any]；copy-on-write 快照视图（zoneId→耗时/次数/
                                    //  计数聚合树）；返回句柄 = 引用计数持权（PF-C
                                    //  SnapshotAcquire 语义，R2 P2-3 落定）：持有期内绝对有效、
                                    //  无尾窗竞态；API-R06 帧界口径收窄为"查询可见版本 =
                                    //  最近一次已完成 [Profiler] 采样线程交换点产物"；
                                    //  裁剪态调用形态：PROF_GUARDED_EXPR(QueryZoneReport(),
                                    //  空句柄)
fn ZoneReportRelease(h: ZoneReportHandle)
                                    // THR-R01: [Any]；持权释放（PF-C SnapshotRelease 转发）；
                                    //  释后解引用禁止（悬垂访问 = 引用计数契约违约面——详设 §3.5）；
                                    //  模块内消费面（实现单元随裁剪整体排除，零符号残留）
fn QueryCounterValue(id: ZoneId) -> u64
                                    // THR-R01: [Any]；计数器当前值（原子读，PF-C
                                    //  SnapshotCounterValue 封装）；
                                    //  裁剪态调用形态：PROF_GUARDED_EXPR(QueryCounterValue(id), 0)
fn QueryFrameHistory(count: u32) -> span<FrameStats>
                                    // THR-R01: [Any]；有限帧环形视图（PF-C HistoryWindow 封装，
                                    //  §3.4 R2 P2-4 帧界窗口契约）；短窗趋势用；
                                    //  span 自取得起至下一次 [Profiler] 采样线程帧末交换点前
                                    //  有效；跨交换点持有 = 违约（DEBUG 断言兜底），
                                    //  读侧禁止跨帧缓存；
                                    //  裁剪态调用形态：PROF_GUARDED_EXPR(QueryFrameHistory(n),
                                    //  空 span)

// ── 预算表登记（模块内消费面；PF-E Init 编排转交）──
fn BudgetTableRegister(budgets: span<BudgetEntry>) -> Result<void>
                                    // THR-R01: [Game]（PF-E Init 编排内转交调用）；
                                    //  值拷贝登记（R2 P2-4 生命周期契约：Init 期一次性值拷贝，
                                    //  调用方允许栈上临时 span，Init 返回后源 span 即可失效——
                                    //  Profiler 不保留调用方指针/引用，§3.5 自洽）；
                                    //  超内部预算表内界 → 截断 + DEBUG 告警（§5 降级行）；
                                    //  空表登记成功（不失败）——仅关断预警比对（降级 §5）；
                                    //  阈值来源 = App 从 engine_rules.yaml perf_budgets 派生注入，
                                    //  禁止硬编码阈值副本（06 §3）

// ── 预算比对执行（模块内消费面；PF-C/PF-E 交换点序列调用）──
fn BudgetCompareExecute()
                                    // THR-R01: [Profiler]（交换点序列内执行——PF-ARB-2 方案 B
                                    //  落定的执行面随交换点）；逐预算项比对注入表 vs front 快照
                                    //  当前值（经 PF-C 持权读取）；超预警线 → PerfBudgetBreach
                                    //  经 Core §2.8 事件总线单向发布（DEP-R09：发布者不知订阅者；
                                    //  载荷 POD v1-evolving，Event ABI 冻结面不触碰——复用总线
                                    //  既有 ABI）；发布执行面 = [Profiler] 采样线程，
                                    //  [Any→Game 投递] 既有语义（详设 §2.3）；
                                    //  关断态跳过（空转联动）
```

- **线程约束**：Query* [Any]（App/Editor 任意线程，含非 Game 线程——引用计数制跨线程安全）；BudgetTableRegister [Game]（Init 期单线程窗口）；BudgetCompareExecute [Profiler] 采样线程（PF-ARB-2 方案 B）；THR-R01 逐 API 已如上标注。
- **ABI 稳定标记**：Query* 签名与关断态空态语义 = v1-evolving 面（详设 §2.7：FrameStats/ZoneReport 字段/QueryFrameHistory = v1-evolving 只允许新增；QueryFrameStats/QueryZoneReport/QueryCounterValue 签名按详设 §2.3 v1-evolving 字段承载——裁剪态替身形态随签名冻结）；预算注入面（BudgetEntry/BudgetTableRegister）= v1-evolving；PerfBudgetBreach 载荷 = v1-evolving（Event ABI 冻结面不触碰）；门面实现/预算表布局 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
BudgetTable { 预算项数组[budgetSlots]：{ u32 metricId; f64 warnValue } 值拷贝登记面 }
ZoneReportHandle { 引用计数持权票据（PF-C SnapshotHandle 封装，值语义） }
```

- **所有权**：预算表内存面归 PF-C 预分配（PF-E Init 编排一并）、值拷贝写入与比对归本叶；Query* 返回值/句柄均为票据语义——底层快照所有权始终归 Profiler（PF-C）；
- **生命周期**：预算表 = Init 期一次性登记、进程期稳定（运行期不重建——SetEnabled 翻转不影响预算表）；ZoneReportHandle 生命周期 = 引用计数持有期（跨交换点持有合法，释后解引用禁止——R2 P2-3 改写口径）；QueryFrameHistory span 生命周期 = 至下一次 [Profiler] 采样线程交换点（帧界窗口契约）；
- **指针/引用约束**：
  - **禁止保留 budgets 源 span 指针/引用**（值拷贝登记契约——R2 P2-4；调用方栈上临时 span 合法性依据）；
  - **禁止跨帧缓存 QueryFrameHistory span**（跨交换点持有 = 违约，DEBUG 断言兜底）；
  - **禁止释后解引用 ZoneReportHandle**（悬垂访问 = 引用计数契约违约面）；
  - 禁止 front 指针直取（双缓冲接缝封闭在 PF-C）；
  - 零业务侧指针/引用持有（详设 §3.5 禁持条款全量适用）；
- **内存记账**：本叶零分配面（预算表内存面预分配记账 Tag=Profiler 由 PF-C 执行、PF-E 编排——PF-ARB-1 方案 A；预算分项份额见 PF-E §3 分解）。

---

## 4. 关键时序流程

- **初始化**：PF-E Init 编排内转交 BudgetTableRegister（[Game]）→ 值拷贝登记 → 空表仅关预警比对（Init 不失败——详设 §2.1/§5）；查询面无独立初始化（持权读取随 PF-C 槽池预分配就绪）；
- **每帧查询（[Any]）**：QueryFrameStats → PF-C SnapshotAcquire + 值读取 + 释放（无生命周期约束路径）；QueryZoneReport → 持权句柄交付（调用方自由持有）+ 用毕 ZoneReportRelease；QueryFrameHistory → HistoryWindow span（窗口契约）；
- **交换点比对（[Profiler] 采样线程）**：PF-C SwapPointExecute 序列内 → BudgetCompareExecute → 逐项比对 → 超线 → PerfBudgetBreach 入 Core 事件总线（DEP-R09；下一帧 S0 同步点派发——详设 §4.2）；
- **异步路径**：无（本叶零异步编排——导出链归 PF-F）；
- **销毁**：无独立销毁（预算表随模块整体释放，PF-E 关停序承载）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 运行关断态查询 | QueryFrameStats/QueryZoneReport/QueryCounterValue/QueryFrameHistory 返回零值空态（**非错误**——详设 §5 口径） | 零开销关断读侧面；SetEnabled(true) 即恢复正常读数，无状态重建 |
| 关断态导出请求 | 0x0010_0002（NotEnabled——映射面在 PF-F 承载，本表仅登记查询侧关联口径） | 不崩溃 |
| 预算注入表为空 | BudgetTableRegister 成功返回；比对整体跳过 | 观测能力降级（Init 不失败——观测能力降级非功能失效，详设 §5） |
| 预算注入表畸形（metricId 无对应打点） | 该项比对静默跳过 + DEBUG 告警 | 其余项不受影响 |
| 预算注入表超内界 | 截断登记 + DEBUG 告警 | 已登记项全部正常比对 |
| 预算比对执行期快照被更新 | 持权读取（引用计数）保证比对期快照绝对有效 | 无尾窗竞态（PF-C §3.2 结构性保证） |
| QueryFrameHistory 跨交换点持有 | DEBUG 断言兜底（违约即崩，定位读取方） | Release 侧无检测（PFC-T3 倾向 A 口径） |
| ZoneReportHandle 释后解引用 | 引用计数契约违约面（DEBUG 断言） | 悬垂防护结构性落在 PF-C 槽池复用语义 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| QueryFrameStats / QueryCounterValue | O(1)，各 ≤2 原子操作 | [Any] 高频读路径，零锁零分配 |
| QueryZoneReport | O(1) 句柄取得（引用计数 +1） | 树遍历归消费方 |
| QueryFrameHistory | O(1) span 构造 | 窗口契约 R2 P2-4 |
| BudgetCompareExecute | O(预算表项数)（交换点序列内，计入 ≤0.1ms 聚合预算） | [Profiler] 采样线程口径 |
| 稳态堆分配 | 0 | 本叶零分配面（MEM-R05） |

- **热点**：QueryFrameStats（面板刷新高频路径）、QueryCounterValue（原子读）、BudgetCompareExecute（每交换点一次）；
- **复杂度**：全部操作 O(1)（比对 O(k)，k = 预算项数）；
- **压测指标**：查询面多线程并发 TSAN 干净；关断态查询空态一致性（全部四 API 零值校验）；预算比对计入交换点 ≤0.1ms 稳定；稳态零分配断言（分配探针）。

---

## 7. 序列化/持久化规则

- **本叶无序列化/持久化产物**（查询面为纯内存读路径；预算表为运行态值拷贝、进程期不落盘）；预算阈值源 = engine_rules.yaml perf_budgets（App 派生注入，本叶不直接读 rules 文件——装配层职责，详设 §2.1）；PerfBudgetBreach 载荷为运行态事件（非持久化）；ProfileExportFinished 持久化关联归 PF-F（§7）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | QueryFrameStats→PF-C front 快照对账（帧序号/帧时间/droppedSamples 真值源一致）；QueryZoneReport 持权读取→树内容与交换点聚合一致；QueryCounterValue 原子读守恒；QueryFrameHistory 窗口序列 = 历史环形最新 count 帧；预算表登记→比对→超线 PerfBudgetBreach 发布全链（值拷贝语义验证：源 span 失效后比对仍正确——R2 P2-4 契约） |
| 边界 | 预算表恰好内界满登记（无截断）；恰超内界 1 项（截断 + DEBUG 告警）；historyFrames = 1 极限窗口；QueryFrameHistory(0)（空 span 合法）；快照零值 FrameStats（0 记录帧空态） |
| 异常 | 关断态全部四查询 API 零值空态一致性（非错误口径）；SetEnabled(true) 翻转后查询恢复正常读数；预算表空注入 → 比对整体跳过；畸形 metricId 静默跳过；ZoneReportHandle 释后解引用 DEBUG 断言触发；QueryFrameHistory 跨交换点持有违约断言触发 |
| 并发 | 多线程并发 Query*（[Any] 含非 Game 线程）TSAN 干净；查询与交换点（采样线程）并发一致性（引用计数制——持权读取与 front 交换并发安全）；BudgetCompareExecute 与持权读取并发无竞态；查询与 ZoneReportRelease 并发引用计数守恒 |
| 性能 | 查询 O(1) 微基准；预算比对计入交换点 ≤0.1ms 稳定；稳态零分配断言（分配探针） |
| 合规 | 裁剪态 Query* 全部替身值零符号残留（FrameStats{}/空句柄/0/空 span——PF-A 守卫面联测）；零业务模块符号含 Editor 绘制语义零出现（DEP-R01/人工约束 8）；零红线上报/构建失败触发符号（PF-ARB-8 边界扫描）；零 front 指针直取/槽池布局触碰（接缝封闭扫描）；零直接 new/delete（MEM-R01）；零 `std::thread`（THR-R06）；零 FileSystem/IO 通道符号（PF-9 口径）；DEP-R09 单向发布验证（发布者零订阅者感知） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| PFD-T1 | 超预警线事件发布策略：每帧超线即发（当前设计）vs 沿触发（进入超线态首发/恢复通知） | A=每帧即发（语义简单、无状态机；代价持续超线时事件量大——面板/日志侧需自行去重）；B=沿触发（事件量小、语义清晰；代价需维护超线态、载荷需增状态字段——PerfBudgetBreach 载荷为 v1-evolving 只增通道可承载，**Event ABI 冻结面不触碰**） | Core 事件总线事件量、PerfBudgetBreach 载荷面（v1-evolving）、消费方（Editor 面板/App 日志） | 倾向 B（持续超线 600 帧 × N 项的事件量不可接受；载荷只增合规，登记为 v1-evolving 演进项——倾向不构成裁决，载荷面变更随批确认） |
| PFD-T2 | 预算比对执行位：PF-C 交换点序列内联调用（当前设计，split_L1 PF-D"比对只在采样线程交换点序列内执行"）vs 采样线程独立节拍（交换点外周期比对） | A=交换点序列内联（比对数据 = 本次交换点产物、时序确定；代价计入 ≤0.1ms 聚合预算）；B=独立节拍（比对频率可调，但可见版本与比对数据错拍、节拍策略新增配置面） | ≤0.1ms 采样线程预算、预警事件时序语义、PF-E 驱动循环 | 倾向 A（数据一致性优先；预算项数 O(k) 占比小，预算内可控） |
| PFD-T3 | QueryFrameHistory 关断态返回形态：零值空 span（当前设计）vs 保留最后有效历史段 | A=空 span（与零值空态统一口径、实现单一）；B=保留段（关断期趋势可查，但引入"关断态数据新鲜度"语义争议与冻结判定面） | 关断态读侧口径（详设 §5"查询返回零值空态"）、查询一致性用例 | 倾向 A（详设 §5 已落"零值空态非错误"口径——本行仅为备选留档确认，非重开项） |
