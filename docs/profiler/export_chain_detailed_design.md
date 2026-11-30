# Profiler 叶子详设：PF-F 导出链（export_chain）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已回填闭合；PFA-T3 / PF-ARB-3 已裁定 1A），接口冻结，module-implementer 编码闸门开放
> 上位文档：[profiler_module_detailed_design.md](../profiler_module_detailed_design.md) v1.3 §2.4 全部/§4.3 全部/§4.4（关停期导出收口段）/§5（导出链失败/超时/并发冲突三行）/§7 全部/§6（压测导出全链行）· 拆分：[split_L1.md](split_L1.md) §3 PF-F 行
> 依赖权威：[global_deps.md](../global_deps.md) v1.4（`profiler: [core]` 唯一权威出边——Core §2.9 统一 IO 投递通道为 Core 侧增补设施，**非新增出边**；Profiler→Asset 为禁边不可借用 Asset IO 管线）· [rules/engine_rules.yaml](../../rules/engine_rules.yaml)（banned_edges `Profiler→*`；THR-R04 落盘面归 IO 载体口径）
> 宪法锚点：DEP-R01/R03/R09/R11 · THR-R01/R03/R04/R08 · MEM-R01/R05/MEM-R08 · API-R01/R04 · MemTag v1.2（**Tag=Profiler，PF-ARB-1 方案 A 落定**——组装缓冲记账本叶执行）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈240 行（**≤500 达标，零豁免**；split_L1 越界风险点提示——若评审超限，预留裁剪方向 = 文本摘要（internal）下沉独立诊断单元，届时再评估，非本层决策）
> 已内化决议：**PF-ARB-1=A**（MemTag=Profiler）/ **PF-ARB-2=B**（专属采样线程 [Profiler]——组装段执行面 = 采样线程，PF-2 方案 B 落定同面移交，经 PF-E 驱动；本叶零线程符号）/ **PF-ARB-9=②**（**导出落盘经 Core §2.9 统一 IO 投递通道落定**——Core §2.9 增补已同批回填完成（2026-11-29），时点约束注记已解除（终态），链路即编码就绪；**投递执行归通道载体——本叶零 FileSystem/WriteFileBlocking 直接调用**；原路线①（准资源模块扩 THR-R06）与路线③（Background 授权触 v1-frozen 抽象面）随决议排除留档）
> Core §1.1 CPU 打点划界承接：本叶 = 划界表"导出"承载层（详设 §1.4）；06 §3 无自动落盘口径——运行期不自动写盘，唯一持久化项 = 显式导出（App/Editor 触发）。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| guardian 叶子评审 | 评审通过 | 新模块第二批叶子评审（2026-11-29，归档 MODULE2-LEAF-RELEASE.md）：无硬违规，叶内工单分流闭环（放行+批处理已回填闭合；PFA-T3 / PF-ARB-3 已裁定 1A），接口冻结，编码闸门开放 |
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |
| P2-3 | 已核销（批处理回填，2026-11-29） | guardian 批处理裁定（依据 guardian 评审报告 2026-11-29）：PFF-T1 对账修正——以 split_L1 PF-F 权威口径为基准（**组装缓冲 = 采样线程预分配面，Tag=Profiler**）；叶内倾向 A（导出期一次性分配）改标为「与 split_L1 权威口径不一致，作留档演进项（压测实证需要时经 split_L1 修订通道重议）」；§9 PFF-T1 行及正文组装缓冲口径表述已同步对账（§1.4/§2/§3/§4/§6） |

---

## 1. 模块定位与边界

### 1.1 单一职责

模块唯一持久化出口与**唯一 Core IO 投递通道接缝**（split_L1 定位逐字）：ExportProfile 触发与单飞行约束、BinaryV1 组装段（[Profiler] 采样线程执行面，零落盘）、投递落盘段（经 Core §2.9 统一 IO 投递通道，PF-ARB-9 方案②落定，投递执行归通道载体）、ProfileExportFinished 终态事件、autoExportOnShutdown 最终导出执行体。

### 1.2 做什么 / 不做什么

- **做**：
  - **ExportProfile 触发面**（[Game] 触发、PROF_GUARDED_EXPR 守卫形态落名；单飞行约束覆盖组装至投递回执全链；并发冲突 → 0x0010_0004；关断态请求 → 0x0010_0002）；
  - **组装段实现**（执行面 = [Profiler] 采样线程——PF-ARB-2 方案 B 落定同面移交，经 PF-E 驱动；读 PF-C front 快照（引用计数持权）+ 注册表快照 + 帧历史段 → 组装 BinaryV1 字节流（头段/注册表段/逐帧记录段/统计摘要段；**零落盘——投递执行不归本模块线程，合规不变**）；文本摘要（树形/CSV）= internal 诊断产物同面）；
  - **投递落盘段实现**（组装产物投递 Core §2.9 统一 IO 投递通道；**投递执行归通道载体——本叶零 FileSystem/WriteFileBlocking 直接调用**；回执经通道返回）；
  - **终态事件**（ProfileExportFinished { ok; path; code } 单向发布，API-R04 显式终态覆盖 ①+② 全链；DEP-R09 同口径）；
  - **失败路径**（组装失败/投递回执失败 → 0x0010_0001 + ok=false，不残留半写文件——通道侧原子写语义承接）；
  - **autoExportOnShutdown 最终导出执行体**（供 PF-E 关停序调用，失败 Error 不阻塞退出）；
  - **schemaId 0x0005 口径承载**（登记动作 = PF-ARB-6 文档工单，非本叶执行）。
- **不做**：磁盘字节写入本体（归通道载体，**结构性禁令**）、快照/注册表/历史数据本体（经 PF-C 持权读取）、会话/线程面（归 PF-E）、预算预警（归 PF-D）、长期曲线存储（详设 §1.2 边界：有限帧环形外零存储）、任何 sink 扩展（遥测/实时上报/网络发送 = PF-ARB-8 扩权项，**禁止自行实现**——人工约束 8）。

### 1.3 允许依赖

- **层内**：PF-C（快照持权/注册表快照/帧历史段读取——导出组装数据源唯一接缝）、PF-A（错误码段/BinaryV1 头段契约值类型/门控读）；
- **模块级**：Core（**统一 IO 投递通道 §2.9**——PF-ARB-9 方案②落定上游，已同批回填、编码就绪；事件总线——ProfileExportFinished 终态事件发布）。

### 1.4 禁止依赖 / 禁止调用清单

- **FileSystem/WriteFileBlocking 及一切直接落盘原语**（投递唯一通道 = Core §2.9 统一 IO 投递通道——全模块唯一接缝在本叶，且仍不经 FileSystem 原语族；机读断言 = 落盘调用零出现扫描）；
- PF-B/PF-D/PF-E 实现符号（PF-E 调 PF-F 方向单行，反向禁止——层内边集 `{PF-F→PF-A, PF-F→PF-C}` 单向）；
- 业务模块一切符号（**含 Asset IO 管线通道——Profiler→Asset 为 banned_edges 禁边不可借用**；DEP-R01 兜底）；
- `std::thread` 与任何线程创建（组装段执行面随采样线程，本叶零线程符号——PF-ARB-2 方案 B）；
- 事件总线外的网络/遥测/上报面（sink 扩展封口——PF-ARB-8）；
- 运行期堆分配（组装缓冲 = 采样线程预分配面，Tag=Profiler 记账——split_L1 PF-F 权威口径，P2-3 对账修正 2026-11-29，权衡留档见 PFF-T1；每帧稳态路径零分配不变——MEM-R05 口径为每帧稳态路径）；
- 平台条件编译（DEP-R03：文件原语全部经 Core 通道注入）。

### 1.5 硬红线三要素合规登记

| 硬红线 | 本叶合规行 |
|---|---|
| ① 编译期整体裁剪（PROF_GUARDED/PROF_GUARDED_EXPR v1-frozen 全 API 覆盖） | 本叶承载 1 个跨模块公开 API：ExportProfile → **PROF_GUARDED_EXPR(ExportProfile(...), Result<void>{})**（裁剪态无导出、无终态事件——详设 §2.4 逐字；教训① 核查单位 = 调用点个体，App/Editor 调用点全覆盖）；autoExport/组装/投递/终态链全部为模块内消费面（实现单元随裁剪整体排除，零符号残留） |
| ② 关断态 <5ns 单原子读门控 | 关断态 ExportProfile 请求 → 0x0010_0002（NotEnabled）直接拒绝，组装/投递链零启动（详设 §5 口径）；门控读经 PF-A 门控字（IsEnabled/GateEnabledRead 口径），本叶零门控读重复（单门控点原则）；导出能力在关断态整体静默 |
| ③ 零反向 require（DEP-R01 兜底） | 本叶零业务模块符号引用（含 Asset——投递唯一通道 = Core §2.9，**非 Asset IO 管线**，禁边不可借用已登记禁止清单）；include 图断言出边仅层内 PF-A/PF-C 两条 + 模块级 Core 一条（机读 = banned_edges `Profiler→*` 通配禁令）；裁剪与否均成立 |

---

## 2. 对外公开 API 契约

> ExportProfile 为**跨模块公开 API**（App/Editor 触发；签名唯一定义点 = PF-A prof_macros.h 契约头，本叶为实现归属叶）；其余为模块内消费面（PF-E 编排调用）。签名级契约、零实现代码；逐 API 线程标注（THR-R01）。

```
// ── 触发面（跨模块公开 API）──
fn ExportProfile(path: string_view, format: ExportFormat) -> Result<void>
                                    // THR-R01: [Game] 触发；裁剪态调用形态：
                                    //  PROF_GUARDED_EXPR(ExportProfile(...), Result<void>{})
                                    //  （裁剪态无导出、无终态事件）；
                                    //  单飞行约束自此生效（覆盖组装至投递回执全链）；
                                    //  并发导出请求 → 0x0010_0004（后续请求直接失败返回，
                                    //  不排队）；关断态请求 → 0x0010_0002；
                                    //  内部两段异步链（PF-ARB-9 方案②落定终态口径）：
                                    //  ① 组装段（执行面 = [Profiler] 采样线程）→
                                    //  ② 投递落盘段（经 Core §2.9 统一 IO 投递通道，
                                    //  投递执行归通道载体）；
                                    //  API-R04 显式终态：落盘回执 → ProfileExportFinished
                                    //  事件（终态覆盖 ①+② 全链）

// ── 组装段（模块内消费面；PF-E 采样线程驱动调用）──
fn ExportAssemble() -> AssembledPayload
                                    // THR-R01: [Profiler]（采样线程执行面——PF-ARB-2 方案 B
                                    //  同面移交）；读 PF-C front 快照（引用计数持权）+
                                    //  RegistrySnapshot + HistoryWindow → 组装 §7 BinaryV1
                                    //  字节流（头段/注册表段/逐帧记录段/统计摘要段）；
                                    //  **零落盘**（投递执行不归本模块线程，合规不变）；
                                    //  组装缓冲记账 Tag=Profiler（组装缓冲 = 采样线程预分配面——
                                    //  split_L1 PF-F 权威口径，P2-3 对账修正 2026-11-29；
                                    //  权衡留档见 PFF-T1）

// ── 投递落盘段（模块内消费面；组装段产出后调用）──
fn ExportSubmitToChannel(payload: AssembledPayload, path: string_view) -> ReceiptHandle
                                    // THR-R01: [Profiler]（投递**发起**面）；
                                    //  组装产物投递 Core §2.9 统一 IO 投递通道（PF-ARB-9
                                    //  方案②落定——通用后台落盘投递设施，跨模块接口增补项
                                    //  NW-ARB-4/IN-ARB-10 同构，Core 侧已同批回填完成）；
                                    //  **投递执行归通道载体**——本叶与采样线程/Game 均零
                                    //  FileSystem/WriteFileBlocking 调用；回执句柄异步返回

fn ExportFinalize(receipt: ReceiptHandle)
                                    // THR-R01: [Profiler]（回执消费面）；回执到达 →
                                    //  ProfileExportFinished { ok; path; code } 经 Core §2.8
                                    //  事件总线单向发布（API-R04 显式终态覆盖 ①+② 全链；
                                    //  DEP-R09 同口径）；失败 → 0x0010_0001 + ok=false

// ── 关停期最终导出执行体（模块内消费面；PF-E 关停序调用）──
enum ExportShutdownOutcome { Completed, FailedSettled, Unconfirmed }
fn ExportExecuteForShutdown(deadline: MonotonicDeadline) -> ExportShutdownOutcome
                                    // THR-R01: [Profiler]（采样线程执行面；join 有界超时前
                                    //  收口——THR-R08/R09 序列）；autoExportOnShutdown 执行体：
                                    //  已确认收口并按结果区分 Completed / FailedSettled；
                                    //  截止时间内未确认收口返回 Unconfirmed

// ── 文本摘要（internal 诊断产物；非兼容承诺接口——详设 §7 Core §7 打点缓冲同口径）──
fn TextSummaryRender(kind: SummaryKind) -> TextSummary
                                    // THR-R01: [Profiler]；树形/CSV 渲染（internal；
                                    //  组装缓冲同面，零落盘）
```

- **线程约束**：ExportProfile [Game] 触发；组装/投递发起/回执消费/文本摘要全部 [Profiler] 采样线程（PF-ARB-2 方案 B 落定；执行期与交换点聚合经引用计数快照隔离，无锁竞争——组装段仅在持有期内读旧快照，交换/回收互不干扰，详设 §4.3）；投递**执行** = Core 统一 IO 投递通道载体（本叶零落盘线程语义）；THR-R01 逐 API 已如上标注。
- **ABI 稳定标记**：导出 API 与 BinaryV1 格式 = **v1-evolving**（只允许新增——详设 §2.7）；ExportFormat = v1-evolving；ProfileExportFinished 载荷 = v1-evolving（Event ABI 冻结面不触碰）；AssembledPayload/ReceiptHandle/组装缓冲布局/文本摘要格式 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
ExportInFlight { atomic<bool> 单飞行标志（覆盖组装至投递回执全链） }
AssembledPayload { 组装缓冲（BinaryV1 字节流：头段/注册表段/逐帧记录段/统计摘要段）；
                   零拷贝引用面：PF-C 快照/注册表/历史段仅在组装期持权 }
ReceiptHandle { 投递回执票据（Core §2.9 通道返回；值语义） }
```

- **所有权**：导出文件归调用方（组装/投递链只写句柄路径——详设 §3.5）；组装缓冲归本叶（记账 Tag=Profiler）；快照/注册表/历史数据本体归 PF-C（本叶仅持权读取——引用计数持权面）；
- **生命周期**：单飞行标志 = 触发起至回执终态（ExportFinalize）释放；AssembledPayload = 组装段产出至通道投递完成（持有期内零交换点干扰——引用计数隔离）；ReceiptHandle = 投递发起至回执到达；
- **指针/引用约束**：
  - 禁止持有 PF-C 快照/注册表/历史段引用跨出组装期（组装段仅在持有期内读旧快照——详设 §4.3；持权读取窗口结束即释放）；
  - 禁止触碰 PF-C front 指针/槽池内部布局（双缓冲接缝封闭——仅经 SnapshotAcquire/RegistrySnapshot/HistoryWindow 只读接口）；
  - 禁止对通道载体写入过程任何干预（投递执行归通道载体——中止/原子写语义按通道侧执行，本叶零落盘干预面）；
  - 禁止缓存 ReceiptHandle 跨单飞行周期（回执即终态，用毕失效）；
- **内存记账**：组装缓冲记账 **Tag=Profiler**（PF-ARB-1 方案 A；组装缓冲 = **采样线程预分配面**——split_L1 PF-F 权威口径（P2-3 对账修正，2026-11-29），预分配编排归 PF-E Init 期；每帧稳态路径零分配口径不受影响，MEM-R05）；文本摘要同面。

---

## 4. 关键时序流程

- **初始化**：本叶无独立初始化（单飞行标志随模块 Init 复位；组装缓冲 = 采样线程预分配面——split_L1 PF-F 权威口径（P2-3 对账修正 2026-11-29），预分配编排归 PF-E Init 期，本叶零组装期分配动作）；
- **导出两段异步链（详设 §4.3 权威口径）**：
  ```
  [Game] ExportProfile（触发，单飞行约束自此生效；并发 → 0x0010_0004；关断态 → 0x0010_0002）
  → ① 组装段（执行面 = [Profiler] 采样线程——PF-ARB-2 方案 B；经 PF-E 驱动）：
      读 front 快照（引用计数持权）+ 注册表快照 + 帧历史段
      → 组装 BinaryV1 字节流（零落盘——投递执行不归本模块线程）
  → ② 投递落盘段：组装产物经 Core §2.9 统一 IO 投递通道落盘
      （PF-ARB-9 方案②落定；**投递执行归通道载体**——采样线程与 Game 均零落盘调用；
      Core §2.9 增补已同批回填完成，时点约束注记已解除（终态），链路即编码就绪）
  → 落盘回执 → ProfileExportFinished { ok; path; code } 单向发布
      （API-R04 显式终态覆盖 ①+② 全链；DEP-R09 同口径）
  （执行期与交换点聚合经引用计数快照隔离，无锁竞争）
  ```
- **关停期收口（4A，PF-E §4.4）**。拒收新外部请求后，采样线程确认组装已退出，且所有已接单 IO 票据均为 Core §2.9 定义的终态。尚未投递的组装可在取消点退出并禁止后续投递。取消请求、单飞行标志和 Pending 回执均不计为完成。当前导出和可选最终导出共享同一关停截止时间，采样线程处理回执并交付收口结果后方可停止并 join。终态业务失败记 Error 后继续，未确认收口上报 App，终止进程。
- **销毁**：无独立销毁（组装缓冲随模块预分配面整体释放；单飞行标志随模块整体释放）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 并发导出冲突 | 0x0010_0004（单飞行，覆盖组装至投递回执全链） | 后续请求直接失败返回，不排队（详设 §5） |
| 关断态导出请求 | 0x0010_0002（NotEnabled） | 组装/投递链零启动；可 SetEnabled(true) 后重试 |
| 导出链失败——① 组装段失败（数据读取异常/缓冲取得失败） | 0x0010_0001 + 终态事件 ok=false | 可重试；不崩溃、不残留半写文件 |
| 导出链失败——② 投递段回执失败（路径无效/磁盘满——回执经统一 IO 投递通道返回） | 0x0010_0001 + 终态事件 ok=false | 可重试；不崩溃、不残留半写文件（投递执行归通道载体，通道侧原子写语义——PF-ARB-9 方案②落定） |
| 导出链超时（关停期） | 组装未结束或已接单 IO 票据仍为 Pending → Unconfirmed | App 按 §4.5 终止进程，跳过 Profiler 资源释放。原子写保证目标文件完整，进程终止可能留下临时文件 |
| 单飞行标志泄漏（终态事件未达） | 确认组装和 IO 均已结束后清位（PF-E 收口面兜底） | 下一会话复位；Err 日志登记 |
| 组装期业务埋点风暴（记录数异常放大） | PF-B 容量硬顶截断（droppedSamples 单调计数）随快照如实导出 | 导出如实反映截断（含计数），不做静默补齐 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 组装段（[Profiler] 采样线程执行面） | O(历史帧数 + 记录数)；**低频显式路径不计帧预算**（导出为显式触发，非每帧路径；不占用 [Game] 帧尾、不计入 ≤0.1ms 交换点聚合预算——组装在导出请求到达后的采样线程独立序列执行） | 单飞行约束保证至多一个组装序列在飞 |
| 投递发起 | O(1) 通道投递调用 | 投递执行归通道载体（落盘耗时不在本模块预算面） |
| 导出全链耗时口径 | 验收项 = 全链（组装+投递落盘）链路验收**已启用**（时点约束注记已解除——Core §2.9 IO 投递通道同批回填完成，2026-11-29，§9 PF-ARB-9） | 进 M7 回归基准 |
| 稳态堆分配 | 每帧稳态路径 0；导出路径组装缓冲 = 采样线程预分配面（Tag=Profiler——split_L1 PF-F 权威口径，P2-3 对账修正 2026-11-29） | MEM-R05 口径 = 每帧稳态路径（详设 §6 行） |

- **热点**：BinaryV1 逐帧记录段序列化（trivially copyable POD 流直写——MEM-R08）、聚合树遍历（还原注册序）；
- **复杂度**：组装 O(历史帧数 + 记录数 + 注册 Zone 数)；
- **压测指标**：导出全链自解析回读校验（magic/注册表/记录流逐段校验；覆盖采样线程组装段 + 统一 IO 投递通道投递段两段链）；并发导出冲突路径；磁盘满/无效路径失败路径无半写残留验证。

---

## 7. 序列化/持久化规则

- **唯一持久化项 = 显式导出**（§2.4，App/Editor 触发才落盘；运行期不自动写盘——06 §3 无自动落盘口径；组装 = [Profiler] 采样线程（PF-ARB-2 方案 B 落定），**落盘投递经 Core §2.9 统一 IO 投递通道（PF-ARB-9 方案②落定，投递执行归通道载体；时点约束注记 = 已解除——Core §2.9 IO 投递通道同批回填完成，2026-11-29）**）；schemaId 申请 **0x0005**（Core §7 schemaId 登记表增行 = PF-ARB-6 文档维护工单在途；0x0004 Renderer 着色器缓存之后顺延）；
- **BinaryV1 格式**（v1-evolving，字段只增不改位宽；全引擎兼容规则同构）：
  - 头段：magic / schemaVersion / tickFrequency（Core §2.6 同源）/ 会话元数据（线程槽位表、容量配置）；
  - Zone 注册表段：zoneId→name 映射（登记序稳定，解析侧据此还原树）；
  - 逐帧记录段：trivially copyable POD 记录流（MEM-R08 合规；含帧界标记）；
  - 计数器/统计摘要段：FrameStats 历史序列；
  - 废弃字段保留编号不复用；主版本升级 = 新格式分身 + 迁移器（本模块实现，Core §7 兼容规则）；
- **文本摘要**（树形/CSV）= 诊断产物，非兼容承诺接口（internal，同 Core §7 打点缓冲口径）；
- 无 ECS 组件序列化钩子（本模块无组件面）；无 Scene 侧字段登记需求。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | **导出全链自解析回读校验**（magic/schemaVersion/tickFrequency/注册表段/逐帧记录段/统计摘要段逐段校验；覆盖 [Profiler] 采样线程组装段 + Core §2.9 统一 IO 投递通道投递段两段链——**投递段链路验收已启用（时点约束已解除，2026-11-29）**，组装段合规不变）；ExportProfile 触发→终态事件 ok=true 全链对账（API-R04 覆盖 ①+②）；组装期与交换点并发（引用计数隔离验证）；autoExportOnShutdown 最终导出执行体 |
| 边界 | 历史环形恰好满容量导出（600 帧全量）；0 记录帧导出（空态记录段合法）；导出路径极长/含特殊字符（通道侧路径语义联测）；文本摘要空态渲染 |
| 异常 | **导出链失败路径**（组装段失败/投递段无效路径/磁盘满 → 0x0010_0001 + 终态事件 ok=false，无半写残留——投递执行归通道载体，通道语义联测）；并发导出冲突（0x0010_0004，全链约束；后续请求直接失败不排队）；关断态导出请求（0x0010_0002）；关停注入组装未结束、取消后 Pending、IO 终态失败及最终导出超时，验证仅已确认收口可继续；单飞行标志泄漏关停清位兜底 |
| 并发 | 组装段（采样线程）与交换点聚合并发（引用计数快照隔离，TSAN 干净）；单飞行标志并发置位竞态（双 [Game] 触发同拍——仅一者成功）；回执消费与终态事件发布并发一致性 |
| 性能 | 导出全链链路验收（进 M7 回归基准）；组装段 O(历史帧数+记录数) 微基准；投递发起 O(1) 验证 |
| 合规 | **Background Job/采样线程/Game 落盘调用零出现**（投递执行归 Core 统一 IO 投递通道载体——PF-ARB-9 方案②落定；落盘调用零出现符号扫描）；**FileSystem/WriteFileBlocking 零直接调用符号**（唯一通道接缝在本叶且不经 FileSystem 原语族）；零 `std::thread` 符号（组装段执行面随采样线程）；零 Asset IO 管线符号（Profiler→Asset 禁边）；零 sink/遥测/网络发送符号（PF-ARB-8 扩权封口）；导出 API 裁剪态零符号残留（PROF_GUARDED_EXPR 替身 Result<void>{}——教训① 核查）；组装缓冲记账 Tag=Profiler（v1.2 枚举合规扫描）；零业务模块符号（DEP-R01 兜底） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| PFF-T1 | 组装缓冲策略（**P2-3 对账修正，2026-11-29**）：以 split_L1 PF-F 权威口径为基准——**组装缓冲 = 采样线程预分配面（Tag=Profiler）**；叶内原倾向 A（导出期一次性分配、用毕释放）**与 split_L1 权威口径不一致，改标为留档演进项**（压测实证需要时经 split_L1 修订通道重议） | A=一次性分配（低频显式路径——运行期不自动落盘、显式触发才执行；常驻内存零浪费；代价导出路径存在分配动作；**与 split_L1 PF-F 零分配面权威口径不一致——留档演进项，启用须经 split_L1 修订通道重议**）；B=预分配常驻（**split_L1 PF-F 权威口径**——采样线程预分配面，预分配编排归 PF-E Init 期，计入模块预分配台账 Tag=Profiler） | MEM-R05 口径边界（每帧稳态 vs 低频路径）、预分配台账分解（PF-E §3）、导出路径延迟 | **倾向 B（split_L1 PF-F 权威口径——P2-3 对账修正落定，2026-11-29）**；叶内原倾向 A 改标为留档演进项，不作为当前设计 |
| PFF-T2 | 组装数据快照窗口策略：单次持权一次组装（当前设计）vs 组装期多次续持权（分批读历史段） | A=单次持权（窗口内数据一致性原子、实现单一；代价组装期全程占用快照槽池一席）；B=续持权分批（槽池占用短，但跨批数据非同一交换点版本——导出内容一致性破坏） | PF-C 快照槽池容量（PFC-T2）、导出内容一致性、BinaryV1 回读校验 | 倾向 A（导出内容必须为同一帧界版本的一致快照——B 的跨版本拼段破坏 §7 回读校验语义，留档排除倾向） |
| PFF-T3 | 文本摘要（树形/CSV）交付范围：v1 交付为 internal 诊断产物（当前设计）vs 延后至独立诊断单元（split_L1 越界裁剪方向预留） | A=v1 交付（诊断价值即时可用、与组装缓冲同面复用）；B=下沉独立单元（若本叶评审超限的预留裁剪方向——split_L1 越界风险点提示逐字） | 本叶行数预估（~240 行）、诊断面交付时点 | 倾向 A（预估远低于 500 行上限，B 为超限时的预留裁剪方向、当前不启用——非本层决策，若评审判超限再评估） |
