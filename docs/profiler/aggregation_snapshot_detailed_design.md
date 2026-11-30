# Profiler 叶子详设：PF-C 聚合与快照（aggregation_snapshot）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已回填闭合；PFA-T3 维持 PF-ARB-3 在档 waiting，裁决后按 ARB 通道回填，不阻塞编码），接口冻结，module-implementer 编码闸门开放
> 上位文档：[profiler_module_detailed_design.md](../profiler_module_detailed_design.md) v1.3 §3.2/§3.3/§3.4/§4.2（采样线程交换点执行序列段）/§5（空态/时钟两行）/§6（聚合预算与风险②）· 拆分：[split_L1.md](split_L1.md) §3 PF-C 行
> 依赖权威：[global_deps.md](../global_deps.md) v1.4（`profiler: [core]` 唯一权威出边）· [rules/engine_rules.yaml](../../rules/engine_rules.yaml)（banned_edges `Profiler→*`；dag_edges `{from: Profiler, to: [Core]}`）
> 宪法锚点：DEP-R01/R03/R11 · THR-R01/R03 · MEM-R01/R04（否决适用）/R05/R08 · API-R01/R06 · MemTag v1.2（**Tag=Profiler，PF-ARB-1 方案 A 落定**——快照槽池/注册表/历史环形/预算表预分配记账本叶执行）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈330 行（**≤500 达标，零豁免**；split_L1 越界风险点提示叶——若评审超限，预留裁剪方向 = 查询原始数据读取面外移 PF-D，届时再评估，非本层决策）
> 已内化决议：**PF-ARB-1=A**（MemTag=Profiler）/ **PF-ARB-2=B**（专属采样线程 [Profiler]——本叶交换点执行序列由 PF-E 驱动、执行线程标注 = [Profiler]，本叶零线程符号，"线程叶只驱动不移逻辑"）/ **PF-ARB-9=②**（导出落盘经 Core §2.9 统一 IO 投递通道——本叶零落盘符号，仅向 PF-F 供只读快照/注册表/历史段）
> Core §1.1 CPU 打点划界承接：本叶 = 划界表"聚合/统计/帧统计/历史环形/查询原始数据供给"承载层（详设 §1.4）；Zone 原语设施归 Core §2.10、聚合面归本叶——"设施不聚合，聚合不埋点"（双通道并存口径）。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| guardian 叶子评审 | 评审通过 | 新模块第二批叶子评审（2026-11-29，归档 MODULE2-LEAF-RELEASE.md）：无硬违规，叶内工单分流闭环（放行+批处理已回填闭合；PFA-T3 维持 PF-ARB-3 在档 waiting，裁决后按 ARB 通道回填，不阻塞编码），接口冻结，编码闸门开放 |
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

交换点数据侧执行序列与**双缓冲唯一写者**（split_L1 定位逐字）：逐线程槽排空（经 PF-B）、Zone 聚合树构建、引用计数快照槽池与原子 front 交换（尾窗竞态结构性消除——R2 P2-3 引用计数制落定口径）、Zone 注册表（启动期只增）、帧历史环形推进；查询原始数据供给（Query* 数据读取实现面，门面形态归 PF-D）。

### 1.2 做什么 / 不做什么

- **做**：
  - **交换点排空**（调 PF-B 逐槽 SPSC 消费，O(本帧记录数)，容量硬顶）；
  - **Zone 聚合树构建**（按注册序栈归并；ZoneReport 快照只存聚合值——耗时/次数/计数，**原始 tick 记录不进快照**（拷贝放大防护，详设 §6 风险②））；
  - **引用计数快照机制**：不可变 copy-on-write 聚合树 + 原子引用计数 + 槽池化预分配（归零归还池，稳态零堆分配 MEM-R05）；写侧交换点构建**新**快照 → 原子交换 front 指针；旧快照仅减引用、**永不就地改写**（结构性禁令）；帧界定义 = 两次采样线程交换点之间（查询可见版本 = 最近一次已完成交换点产物——API-R06 帧界口径收窄）；
  - **原子 front 指针交换**（双缓冲接缝唯一落位——front 原子指针/槽池内部布局对 PF-D/PF-F 封闭，仅经持权句柄交互，split_L1 接缝唯一性口径）；
  - **Zone 注册表**（zoneId→name 稳定映射、容量 zoneTableCapacity、启动期只增、进程期不回收、非 Handle<T> 无代际口径、RegisterZone 登记动作本体）；
  - **帧历史环形**（historyFrames 默认 600、淘汰最旧；span 有效窗口至下一次交换点——R2 P2-4 帧界窗口契约；环形推进仅发生于本叶交换点序列内）；
  - **查询原始数据供给**（SnapshotAcquire/FrameStats/ZoneTree/CounterValue/HistoryWindow 的读取实现面）；
  - 预分配接口（PF-E Init 编排调用；记账 **Tag=Profiler**）与关停残留自检供数。
- **不做**：线程创建/启动/join（归 PF-E；本叶零线程符号，仅声明执行线程标注）、Query 公开门面与裁剪守卫形态（归 PF-D/PF-A）、预算比对与事件发布（归 PF-D）、导出组装（归 PF-F）、门控字（归 PF-A）。

### 1.3 允许依赖

- **层内**：PF-B（逐槽排空接口）、PF-A（记录 POD/ZoneId/FrameStats 等值类型）；
- **模块级**：Core（CpuTick、原子原语、分配器——快照槽池/注册表/历史环形/预算表预分配记账 Tag=Profiler）。

### 1.4 禁止依赖 / 禁止调用清单

- `std::thread` 与线程创建/join（线程面唯一落位 PF-E，PF-ARB-2 方案 B；本叶仅标注执行线程——运行时执行面归线程叶驱动，非依赖方向反转）；
- PF-D/PF-E/PF-F 实现符号（数据经只读接口/持权句柄交付——层内边集 `{PF-C→PF-A, PF-C→PF-B}` 单向）；
- 业务模块一切符号（DEP-R01 兜底）；
- 事件总线发布动作（预算预警归 PF-D——split_L1 PF-C 禁止清单逐字）；
- FileSystem/WriteFileBlocking/Core §2.9 IO 投递通道一切符号（落盘唯一接缝 = PF-F，PF-ARB-9 方案②）；
- 运行期堆分配（稳态 0/帧 MEM-R05；仅 PF-E 编排的 Init 期预分配，Tag=Profiler）；
- **快照就地改写**（结构性禁令：旧快照只减引用）；
- 平台条件编译（DEP-R03）。

### 1.5 硬红线三要素合规登记

| 硬红线 | 本叶合规行 |
|---|---|
| ① 编译期整体裁剪（PROF_GUARDED/PROF_GUARDED_EXPR v1-frozen 全 API 覆盖） | 本叶全部 API 为模块内消费面（调用点个体 = PF-E 交换点驱动、PF-D Query 数据读取、PF-F 导出组装读取、PF-E 预分配/自检编排），**零跨模块调用点**——裁剪态实现单元整体排除，无需守卫形态；跨模块 Query*/ExportProfile 调用点的裁剪安全由 PF-A 守卫面 + PF-D/PF-F 门面在调用点保证（教训① 核查口径：调用点个体全覆盖登记见 PF-A §1.5/§2） |
| ② 关断态 <5ns 单原子读门控 | 本叶无门控职责（门控字唯一落位 PF-A）：关断态下 PF-A 打点宏整体跳过 → 收集零输入 → 本叶交换点序列空转（无记录可排空，零聚合开销）；查询侧返回零值空态（非错误，PF-D 承载）；SetEnabled(true) 重启无状态重建 |
| ③ 零反向 require（DEP-R01 兜底） | 本叶零业务模块符号引用；include 图断言出边仅层内 PF-A/PF-B 两条 + 模块级 Core 一条（机读 = banned_edges `Profiler→*` 通配禁令）；裁剪与否均成立 |

---

## 2. 对外公开 API 契约

> 本叶为模块内消费面（被 PF-E 交换点驱动 / PF-D Query 数据读取 / PF-F 导出组装读取调用），**不对外（跨模块）暴露**。契约头归属：`prof_agg_internal.h`（本叶维护）。签名级契约、零实现代码；逐 API 线程标注（THR-R01）。

```
// ── 预分配与自检（PF-E 编排调用）──
fn AggPrealloc(zoneTableCapacity: u32, snapshotPoolSlots: u32,
               historyFrames: u32, budgetSlots: u32) -> Result<void>
                                    // THR-R01: [Game]（PF-E Init 编排）；快照槽池 + 注册表 +
                                    //  历史环形 + 预算表内存面一次性预分配（预算表登记接口归
                                    //  PF-D，本叶供内存面）；OOM → Core 通用段；记账 Tag=Profiler
fn AggResidueStats() -> AggResidueStats
                                    // THR-R01: [Game]（PF-E 关停自检供数）；
                                    //  { snapshotPoolLeak; registryUsed; historyUsed }
                                    //  非零残留由 PF-E 判定 Error 日志（详设 §4.4）

// ── Zone 注册表（RegisterZone 登记动作本体；契约形态归 PF-A）──
fn ZoneRegisterBody(name: string_view) -> Result<ZoneId>
                                    // THR-R01: [Game]（业务 Init 期注册窗口，经 PF-A 转发）；
                                    //  zoneId→name 稳定映射；启动期只增、进程期不回收；
                                    //  表满 → 0x0010_0003（PF-A 映射面）；非 Handle<T>
                                    //  无代际口径（ZoneId 稳定枚举值语义，详设 §3.3）
fn RegistrySnapshot() -> RegistryView
                                    // THR-R01: [Profiler]（PF-F 导出组装段读取）；
                                    //  注册表只读快照（登记序稳定，解析侧据此还原树——§7）

// ── 交换点执行序列（PF-E 驱动；执行线程标注 = [Profiler] 采样线程）──
fn SwapPointExecute(frameIndex: u32) -> u32
                                    // THR-R01: [Profiler]（PF-ARB-2 方案 B 落定的聚合执行面；
                                    //  PF-E 帧界通知移交后驱动）；序列 = 排空全部已注册线程槽
                                    //  （调 PF-B SlotDrain*/CounterTableDrain）→ Zone 聚合树
                                    //  构建（按注册序栈归并）→ 新快照对象构建 → 原子交换
                                    //  front 指针 → 帧历史环形推进（淘汰最旧）；
                                    //  返回本帧记录数（droppedSamples 对账用）；
                                    //  关断态零记录 → 空转（§5）

// ── 快照持权读取（引用计数制——R2 P2-3 落定；PF-D 门面与 PF-F 组装段消费）──
fn SnapshotAcquire() -> SnapshotHandle
                                    // THR-R01: [Any]；取得 front 快照持权句柄（引用计数 +1）；
                                    //  持有期内绝对有效、无尾窗竞态（读侧取得与写侧交换并发安全）；
                                    //  帧界语义：可见版本 = 最近一次已完成 [Profiler] 采样线程
                                    //  交换点产物；持有跨交换点合法（引用计数兜底），
                                    //  当帧用毕即释放为池驻留时长最小化的最佳实践（非正确性约束）
fn SnapshotRelease(h: SnapshotHandle)         // THR-R01: [Any]；引用计数 -1；归零归还槽池
fn SnapshotFrameStats(h) -> FrameStats        // THR-R01: [Any]；front 帧统计读取（值返回）
fn SnapshotZoneTree(h) -> ZoneReportView      // THR-R01: [Any]；聚合树只读视图
                                              //  （zoneId→耗时/次数/计数；只存聚合值，原始 tick
                                              //  记录不进快照——拷贝放大防护）
fn SnapshotCounterValue(id: ZoneId) -> u64    // THR-R01: [Any]；计数器当前值（原子读）
fn HistoryWindow(count: u32) -> span<FrameStats>
                                    // THR-R01: [Any]；有限帧环形视图（服务 QueryFrameHistory
                                    //  与 PF-F 导出逐帧段）；span 指向环形内部存储，自取得起至
                                    //  **下一次 [Profiler] 采样线程交换点**前有效——环形推进/
                                    //  淘汰最旧写侧仅发生于本叶交换点序列内，窗口内读写侧
                                    //  结构性不相交（无锁安全）；跨交换点持有 = 违约
                                    //  （DEBUG 断言兜底），读侧禁止跨帧缓存（R2 P2-4 契约）
```

- **线程约束**：交换点序列 [Profiler] 采样线程单飞行（全模块唯一 front 写者——split_L1 接缝唯一性）；持权读取 [Any]（含非 Game 线程，引用计数制跨线程安全 THR-R03）；预分配/自检 [Game]；注册登记 [Game] 启动期窗口；THR-R01 逐 API 已如上标注。
- **ABI 稳定标记**：本叶全部 API = internal（详设 §2.7 internal 行"快照实现（引用计数/池化内部布局）、聚合实现"）；ZoneReport 字段面 = v1-evolving（只增，定义载体 PF-A）；SnapshotHandle/RegistryView 票据形态 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
FrontPtr { atomic<SnapshotHandle> front }        // 双缓冲唯一写者接缝；对 PF-D/PF-F 封闭
Snapshot { 不可变 copy-on-write 聚合树（ZoneReport 数据面）;
           atomic<u32> refCount;
           u32 frameIndex }                      // 快照槽池化预分配，引用计数归零归还池
ZoneRegistry { 启动期只增表[zoneTableCapacity]：zoneId→name 稳定映射 }
FrameHistoryRing { 有界环形[historyFrames=600]：FrameStats 值序列，淘汰最旧 }
BudgetTableMem { 预算表内存面（值拷贝写入接口归 PF-D） }
```

- **所有权**：聚合树/快照（含槽池）/注册表/历史环形/预算表内存面**全部归 Profiler**（详设 §3.5）；front 指针写者唯一 = 本叶交换点序列（[Profiler] 采样线程）；PF-D/PF-F 仅持权句柄交互；
- **生命周期**：快照自交换点构建起存续至引用计数归零归还槽池（稳态零堆分配 MEM-R05）；注册表 = 进程期（ZoneId 值语义稳定，业务侧值缓存合法、API-R06 不适用——详设 §3.3 非 Handle<T> 说明）；历史环形 = 进程期推进、关停随模块释放；
- **指针/引用约束**：
  - 禁止 PF-D/PF-F 触碰 front 原子指针/槽池内部布局（双缓冲接缝封闭——split_L1 接缝唯一性口径）；
  - 禁止业务侧释放快照句柄后继续解引用（悬垂访问——引用计数契约违约面；R2 P2-3 改写口径：跨交换点**持有**已合法、释后解引用仍禁止）；
  - 禁止 HistoryWindow span 跨采样线程交换点持有（帧界窗口契约违约 = DEBUG 断言兜底，读侧禁止跨帧缓存）；
  - ZoneId 之外的任何跨模块句柄禁止（详设 §3.5 禁持条款）；
  - 快照槽池耗尽（读者持有过多）→ 交换点降级路径（§5 复用最旧可回收槽 + 计数，不阻塞采样线程）；
- **内存记账**：快照槽池 + 注册表 + 历史环形 + 预算表内存面预分配记账 **Tag=Profiler**（PF-ARB-1 方案 A）；分项份额见 PF-E §3 预分配总量分解（全模块默认 ≤4MB）。

---

## 4. 关键时序流程

- **初始化（PF-E 编排）**：AggPrealloc（[Game]）→ 槽池/注册表/历史环形/预算表内存面一次成型；[Profiler] 采样线程启动与驱动权归 PF-E（本叶零线程符号——PF-ARB-2 方案 B 落定，线程叶只驱动不移逻辑）；
- **注册窗口**：业务 Init 期 RegisterZone（[Game]）经 PF-A 转发 → ZoneRegisterBody（启动期只增、表满 0x0010_0003）；
- **每帧交换点（PF-E 驱动，执行面 = [Profiler] 采样线程）**：
  1. [Game] EndFrameSample 帧界通知与移交（微秒级，详设 §4.2——PF-ARB-2 方案 B）；
  2. SwapPointExecute：排空全部已注册线程槽（调 PF-B，O(本帧记录数)）→ Zone 聚合树构建（按注册序栈归并）→ 新快照对象构建（只存聚合值）→ 原子交换 front 指针（旧快照仅减引用）→ 帧历史环形推进（淘汰最旧——HistoryWindow span 窗口翻转点）；
  3. 预算比对与 PerfBudgetBreach 发布归 PF-D（交换点序列内执行——split_L1 PF-D 比对执行面随交换点）；
- **异步路径（导出组装段读取）**：PF-F 经 SnapshotAcquire（引用计数持权）+ RegistrySnapshot + HistoryWindow 读取——执行期与交换点聚合经引用计数快照隔离，无锁竞争（详设 §4.3）；
- **销毁（PF-E 编排）**：AggResidueStats → PF-E 判定残留（snapshotPoolLeak 非零 = Error）→ 结构随模块整体释放。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 0 记录帧（空态快照） | 空态快照正常构建交换（非错误） | 查询面返回空态视图 |
| 关断态（收集零输入） | 交换点序列空转（无记录可排空） | 零聚合开销；SetEnabled(true) 重启无状态重建 |
| 快照槽池耗尽（读者持有过多） | 交换点复用最旧可回收槽（引用计数已归零者）+ 复用计数递增 | 不阻塞采样线程；持续耗尽 = 读者持有纪律问题信号（§8 观测用例） |
| 聚合记录数异常放大（业务埋点风暴） | 容量硬顶截断 + droppedSamples 计数（PF-B 供数） | 观测面不反噬被观测者（详设 §6 观测者效应失败侧保障） |
| Zone 注册表满 | ZoneRegisterBody → 0x0010_0003（PF-A 映射） | 未登记 id 打点静默跳过+计数；已登记 Zone 全部不受影响 |
| CpuTick 异常记录混入（PF-B 已丢弃回退记录） | 聚合侧二次校验（endTick < startTick 记录丢弃 + 计数） | 不崩溃（详设 §5 时钟异常行聚合侧执行面） |
| 预分配 OOM（Init 期） | AggPrealloc → Core 通用段错误码返回 PF-E | Init 失败（观测能力整体不可用，非运行期降级） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 交换点聚合（执行面 = [Profiler] 采样线程——PF-ARB-2 方案 B） | **≤0.1ms @满容量**（4096 记录/线程 × 已注册线程） | [Profiler] 采样线程预算（PF-ARB-2 落定后权威口径，原 [Game] 帧末聚合口径已修订；PERF-R02 Game 8ms 预算帧尾聚合占用解除） |
| SnapshotAcquire/Release | O(1)，各 1 原子操作 | [Any] 高频读路径 |
| SnapshotFrameStats/CounterValue | O(1) | 零锁 |
| SnapshotZoneTree | O(1) 视图取得（树遍历归消费方） | 只读视图零拷贝 |
| HistoryWindow | O(1) span 构造 | 窗口契约 R2 P2-4 |
| 稳态堆分配 | 0/帧（快照槽池归零归还即池内复用） | MEM-R05 硬约束 |

- **热点**：交换点排空与聚合归并、快照构建与原子 front 交换、引用计数增减（每次持权/释放）；
- **复杂度**：聚合 O(本帧记录数 + 注册 Zone 数)；快照操作全部 O(1)；
- **压测指标**：12 观测边（回填后 13 条）全开满容量聚合 ≤0.1ms 稳定（采样线程口径，进 M7 回归基准）；读侧引用跨采样线程交换点持有无竞态（TSAN 干净）；30 分钟长跑零泄漏（snapshotPoolLeak 归零）；快照只存聚合值——原始 tick 记录不进快照（拷贝放大防护的结构性验证，详设 §6 风险②）。

---

## 7. 序列化/持久化规则

- **本叶无直接持久化产物**（聚合/快照/注册表/历史环形均为纯内存态）；本叶为 PF-F 导出组装的**数据源唯一接缝**：RegistrySnapshot（注册表段）/ SnapshotAcquire+ZoneTree（统计摘要段）/ HistoryWindow（FrameStats 历史序列段）经持权读取供数——BinaryV1 格式承载、组装执行与落盘投递归 PF-F（Core §2.9 统一 IO 投递通道，PF-ARB-9 方案②）；本叶零 FileSystem/IO 通道符号、零落盘调用。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 排空→聚合树→front 交换全链（记录守恒：排空数 = 聚合记录数）；[Game] 帧界通知 → 采样线程交换点对账（聚合执行面 = 采样线程验证——PF-ARB-2 口径）；连续 N 帧快照序号守恒（帧界通知与采样线程聚合交接无帧丢失）；Zone 注册表登记→ZoneId 稳定映射→聚合树还原一致 |
| 边界 | 0 记录帧（空态快照）；嵌套深度 32 设施侧截断透传验证；历史环形满容量淘汰最旧；HistoryWindow span 窗口边界（取得于采样线程交换点前一拍→下一交换点翻转违约断言触发）；zoneTableCapacity 表满 0x0010_0003 |
| 异常 | CpuTick 异常记录聚合侧二次校验丢弃；快照槽池耗尽复用降级路径（不阻塞采样线程）；预分配 OOM → Init 失败路径；聚合记录风暴容量硬顶截断 |
| 并发 | **读侧引用跨采样线程交换点持有无竞态验证（引用计数制——读侧持权与写侧交换/旧快照减引用并发，TSAN 干净）**；引用计数归零快照槽池归还与复用正确性；HistoryWindow span 跨交换点违约 DEBUG 断言触发；交换点（采样线程单飞行）与 [Any] 持权读取并发一致性；RegistrySnapshot（导出组装）与交换点并发隔离 |
| 性能 | 聚合 ≤0.1ms @满容量（采样线程口径，进 M7 回归基准）；SnapshotAcquire/Release O(1) 微基准；稳态零分配断言（分配探针） |
| 合规 | 零 `std::thread`/线程创建/join 符号（线程面唯一落位 PF-E）；零事件总线发布符号（预算预警归 PF-D）；零业务模块符号（DEP-R01 兜底）；零直接 new/delete（MEM-R01）；零 FileSystem/IO 通道符号（PF-9 口径）；快照就地改写零出现（结构性禁令扫描） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| PFC-T1 | 聚合树容器：注册序数组 + 父链索引（当前设计倾向）vs 开放定址哈希 zoneId→聚合节点 | A=注册序数组（按注册序栈归并天然有序、导出注册表段同序还原、cache 友好；代价表满 256 上限内线性查找）；B=哈希（O(1) 查找，但导出还原需二次排序、内存布局分散） | 交换点聚合 ≤0.1ms 预算、PF-F 注册表段还原、导出对账用例 | 倾向 A（聚合按注册序遍历为主路径、查找次频——容量 256 上限内 A 全程占优；B 留作注册容量扩容演进项） |
| PFC-T2 | 快照槽池容量策略：固定槽位预分配（当前设计）vs 槽池耗尽时按需扩容 | A=固定预分配（稳态零分配硬保证、§5 复用降级路径简单；代价常驻内存）；B=按需扩容（读者持有弹性大，但破坏稳态零分配口径、MEM-R05 审计复杂化） | MEM-R05 稳态零分配、快照槽池耗尽降级（§5）、常驻内存分解（PF-E §3 ≤4MB） | 倾向 A（稳态零分配为 MEM-R05 硬约束，耗尽复用降级已覆盖弹性需求；B 与硬约束冲突不采纳留档） |
| PFC-T3 | HistoryWindow 违约检测实现：交换点代际戳 + DEBUG 断言（当前设计）vs 调试句柄包装（span 外包一层窗口校验对象） | A=代际戳断言（零 Release 开销、违约在 DEBUG 崩溃定位；代价 Release 侧无检测）；B=句柄包装（Release 侧也可检测，但改变 QueryFrameHistory 返回形态——触及 v1-evolving 公开契约面） | QueryFrameHistory 契约面（v1-evolving）、§8 边界/并发用例、PF-D 门面 | 倾向 A（不触碰公开契约形态；B 若采纳须按 v1-evolving 只增通道登记，倾向不变） |
