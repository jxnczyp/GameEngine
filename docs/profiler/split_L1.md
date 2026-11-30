# Profiler 模块 · 第一层拆分文档（split_L1）

> 上位文档：[profiler_module_detailed_design.md](../profiler_module_detailed_design.md) v1.3（评审 R4 **⑪~⑲批次决议回填完成**：**PF-1 = 方案 A（MemTag=Profiler）**、**PF-2 = 方案 B（专属采样线程 [Profiler]，帧末聚合移线）**、**PF-9 = 方案②（导出落盘经 Core 统一 IO 投递通道，时点约束注记已解除——Core §2.9 增补已同批回填）**）
> 依赖规则权威：[01_modules_dag.md](../01_modules_dag.md) §3.1 + [global_deps.md](../global_deps.md) v1.4（`profiler: [core]`——全图唯一权威出边；12 条业务→Profiler 显式允许观测边，Input→Profiler 回填后 13 条——详设 §1.3 注记，本层拆分不受在途回填影响）
> 拆分者：module-splitter　状态：**v1.0 待 engine-architecture-guardian 校验**（依赖方向、循环依赖、粒度合理性）
> 拆分文档随叶子冻结落卷（2026-11-29，9 新模块叶子批次）一并冻结
> 约束遵守声明：本文档只做拆分（职责边界 + 依赖接缝 + 禁止清单 + 行数预估），不设计 API 细则、不写时序、不写代码；层内依赖为纯内部组织，模块级外部依赖全部落在 global_deps v1.4 允许集合 `[core]` 单边内。

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1——Profiler = 低侵入性能观测（采样/计时/统计）：CPU Zone 聚合、帧级指标统计、观测面管理、Profile 导出四职责；聚合执行面已落定 = [Profiler] 专属采样线程（PF-2 方案 B）。
2. **天然断层**：详设内容存在五条低耦合轴线，按"数据/职责"切分（非按调用链位置）：
   - **契约与裁剪轴**（§2.1/§2.2 + §1.5）：三态打点宏、PROF_GUARDED/PROF_GUARDED_EXPR 守卫宏、ZoneId/RegisterZone、门控原子读、错误码 0x0010 段映射——全部跨模块调用点的 v1-frozen 承载面，与运行时逻辑零算法共享状态；
   - **收集轴**（§3.1）：per-thread SPSC 环形缓冲、线程槽惰性注册（CAS）、计数器原子累加表、溢出丢弃计数——纯无锁写侧，[Any] 多线程打点进入面；
   - **聚合轴**（§3.2/§3.3/§3.4）：交换点排空、Zone 聚合树、引用计数快照槽池、原子 front 交换（**双缓冲接缝**）、Zone 注册表、帧历史环形——采样线程交换点执行序列的数据侧；
   - **消费轴**（§2.3）：Query* 查询面 + 预算比对 + PerfBudgetBreach 事件发布——读侧 [Any] 门面；
   - **导出轴**（§2.4/§7）：ExportProfile 触发、单飞行约束、BinaryV1 组装、经 Core 统一 IO 投递通道落盘投递（PF-9 方案②）、终态事件。
   - 另有横切面**采样线程与模块生命周期**（PF-2 方案 B 落定面 + §4.1 Init / §4.4 关停 THR-R09）：线程创建权/启动/关停序、帧界通知移交、预分配编排、MemTag 核账，独立成叶收敛唯一线程面与唯一 Init/Shutdown 入口。
3. **仲裁决议对拆分的影响**：
   - **PF-1 方案 A（MemTag=Profiler）**：不设独立记账子块——Tag 落位为模块级约定（§2 MemTag 落位段），预分配编排归生命周期叶，分配点分布在收集/聚合两叶的预分配结构上，核账面归生命周期叶；
   - **PF-2 方案 B（专属采样线程 [Profiler]）**：线程面独立成叶（PF-5），全模块唯一 `std::thread`/线程创建符号仅允许出现在该叶；聚合逻辑本体不随线程移动（归 PF-3），线程叶只做"驱动与移交"；[Game] EndFrameSample 仅帧界通知，聚合预算 ≤0.1ms 固化进采样线程叶口径；
   - **PF-9 方案②（Core 统一 IO 投递通道）**：导出叶为唯一对通道接缝；组装段（采样线程执行、零落盘）与投递段（通道载体执行）在导出叶内分段封口，其余五叶禁止清单均封落盘调用。
4. **PF-3（裁剪态机读）/PF-4/5/6/7（文档批处理）对拆分零影响**：均为叶内口径/登记工单，不改变叶边界——裁剪守卫宏已作为独立契约叶承载（PF-1 类比：裁剪为模块最高硬红线，故契约轴独立成叶收敛 v1-frozen 面）；落定后仅叶内修订，无需重拆。
5. **粒度务实原则**：详设 543 行，预估业务 C++ 总量 ≈1500 行；6 叶子为合理区间，全部 ≤500 行，无需 split_L2。

## 2. 子模块总览

| # | 子模块 | 标记 | 预估业务 C++ 行数 | 是否豁免 |
|---|---|---|---|---|
| PF-A | 打点宏与裁剪守卫契约（prof_macros_contracts） | 【叶子，停止拆分进入精细设计】 | ~230 | 否 |
| PF-B | 收集层与线程槽管理（collection） | 【叶子，停止拆分进入精细设计】 | ~240 | 否 |
| PF-C | 聚合与快照（aggregation_snapshot） | 【叶子，停止拆分进入精细设计】 | ~330 | 否 |
| PF-D | 查询面与预算预警（query_budget） | 【叶子，停止拆分进入精细设计】 | ~190 | 否 |
| PF-E | 采样线程与模块生命周期（sampling_thread_lifecycle） | 【叶子，停止拆分进入精细设计】 | ~270 | 否 |
| PF-F | 导出链（export_chain） | 【叶子，停止拆分进入精细设计】 | ~240 | 否 |

合计 ≈1500 行。**全部叶子 ≤500 行，满足停止条件，无需 split_L2**。

内部依赖关系（Profiler 层内，仅允许单向；**记法统一：A→B = A 依赖 B**，箭头指向被依赖方）：

```
契约底座（PF-A 为层内唯一 v1-frozen 类型/宏定义点，零层内出边）：
PF-A (打点宏与裁剪守卫契约) ◀── 被以下各叶消费 ──
  PF-B → PF-A（记录 POD/ZoneId/门控原子读/droppedSamples 计数口径）
  PF-C → PF-A（ZoneId/记录 POD 消费）
  PF-D → PF-A（FrameStats/ZoneReport 值类型、错误码段）
  PF-E → PF-A（门控原子写落点、RegisterZone 转发、错误码段）
  PF-F → PF-A（错误码段/BinaryV1 头段契约、门控读）

数据链（写侧 → 读侧）：
PF-C (聚合与快照) → PF-B (排空全部线程槽 SPSC)      # 交换点消费侧
PF-D (查询面)     → PF-C (front 快照/帧历史环形读取) # 双缓冲读侧接缝
PF-F (导出链)     → PF-C (快照持权/注册表快照/帧历史段读取) # 导出组装数据源

生命周期编排：
PF-E (线程与生命周期) → PF-B (Init 预分配/关停残留自检)
PF-E → PF-C (采样线程交换点驱动/快照槽池预分配)
PF-E → PF-F (关停期 autoExportOnShutdown 编排)
```

层内边集 = {PF-B→PF-A, PF-C→PF-A, PF-C→PF-B, PF-D→PF-A, PF-D→PF-C, PF-E→PF-A, PF-E→PF-B, PF-E→PF-C, PF-E→PF-F, PF-F→PF-A, PF-F→PF-C}——全部单向，无环。**PF-A 为纯契约底座（零层内出边）**；PF-B 为唯一多线程写侧；PF-C 为唯一快照/front 指针写者；PF-D 为唯一 Query 门面；PF-E 为唯一线程创建符号面与唯一 Init/Shutdown 入口；PF-F 为唯一 Core IO 投递通道接缝叶。

**MemTag=Profiler 预分配落位（PF-1 方案 A）**：模块级约定 = 本模块一切自有分配面记账 **Tag=Profiler**（宪法 v1.5 MemTag v1.2 九新 Tag 批次）。预分配编排点唯一 = **PF-E**（Init 期一次性完成：收集缓冲+计数器表 归 PF-B、快照槽池+注册表+历史环形+预算表 归 PF-C——预分配总量默认 ≤4MB，稳态零堆分配 MEM-R05）；分配点物理分布在 PF-B/PF-C 的预分配结构内，两叶自身不做零散分配；MemTag 合规扫描（详设 §8"仅 Tag=Profiler"）以 PF-E 关停自检为核账执行点。PF-A/PF-D/PF-F 设计为零分配面。

**采样线程创建权/关停序落位（PF-2 方案 B + THR-R09）**：唯一落位 = **PF-E**——线程创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/profiler/`（机读合规）；全模块唯一 `std::thread`（采样线程本体，常驻、空闲态策略 internal）仅存在于 PF-E；关停序 = THR-R09 序列 Profiler 段展开在 PF-E（最后一次帧界通知 → 采样线程完成最后一次交换点后 join 有界超时 THR-R08 → 等待飞行中导出全链收口 → autoExport 编排调 PF-F → 收集结构残留自检）；其余五叶禁止清单均封线程创建。**PF-E 驱动 PF-C 交换点、驱动 PF-F 组装段 = 运行时执行面（线程归属），非依赖方向反转**——PF-C/PF-F 不知线程存在，只声明执行线程标注。

**Zone 作用域宏与双缓冲接缝落位**：
- **Zone 作用域宏**（PROF_ZONE RAII / PROF_COUNTER / PROF_FRAME_MARK 三态展开 + 门控）唯一落位 = **PF-A**（12 条观测边回填后 13 条产生侧的唯一宏承载面；三态②门控 = PF-A 内单原子读，写点 = PF-E SetEnabled 经 PF-A 门控字翻转——PF-E→PF-A 边唯一承载）；
- **双缓冲接缝**（front 快照原子交换）唯一落位 = **PF-C**：写侧 = PF-C 采样线程执行面（新快照构建 → 原子交换 front 指针，引用计数制），读侧 = PF-D（Query 门面）与 PF-F（导出组装持权读取）经引用计数取得句柄——尾窗竞态结构性消除（详设 §3.2 R2 P2-3 落定口径），接缝两侧只经 PF-C 的持权句柄交互，front 原子指针/槽池内部布局对 PF-D/PF-F 封闭（internal）。

**导出经 Core IO 通道落盘路径落位（PF-9 方案②）**：唯一落位 = **PF-F**——两段链分段封口：① 组装段（执行面 = [Profiler] 采样线程，经 PF-E 驱动；读 PF-C 快照 → 组装 BinaryV1 字节流，**零落盘**）；② 投递落盘段（组装产物投递 Core §2.9 统一 IO 投递通道，**投递执行归通道载体**；PF-F 零 FileSystem/WriteFileBlocking 直接调用）；落盘回执 → ProfileExportFinished 终态事件（API-R04，经 Core 事件总线）。其余五叶禁止清单均封落盘调用与 IO 通道符号。

---

## 3. 叶子明细

### PF-A 打点宏与裁剪守卫契约（prof_macros_contracts）

- **单一职责**：全部跨模块调用点的 **v1-frozen 契约承载面**——三态打点宏（PROF_ZONE/PROF_COUNTER/PROF_FRAME_MARK 展开语义）、非宏守卫宏（PROF_GUARDED/PROF_GUARDED_EXPR）、ZoneId 值类型与 RegisterZone 入口转发、运行关断门控（单原子读 + 门控字）、错误码 0x0010 段映射、FrameStats/ZoneReport 等值类型定义。
- **职责边界**：
  - 做：三态展开语义实现（① 正常构建 = Core §2.10 Zone 原语调用 + 聚合记录内联路径双通道；② 运行关断 = 最前置 1 原子读 + 1 分支整体跳过（<5ns，含 Core 原语调用点一并被跳过——关断态 Core 打点缓冲空段降级口径承载）；③ 编译裁剪 = 仅落 Core 原语、零 profiler 符号残留）、PROF_GUARDED/PROF_GUARDED_EXPR 宏实现（裁剪态空展开/替身值，覆盖 §2.1/§2.2/§2.3/§2.4 全部非宏 API 调用点形态）、门控原子字（读点在宏展开最前置；写点仅供 PF-E SetEnabled）、RegisterZone 入口转发（登记动作本体归 PF-C 注册表，本叶只承载契约形态与 0x0010_0003 错误映射）、错误码段映射（0001~0004）、FrameStats/ZoneReport/ExportFormat/PerfBudgetBreach 载荷 POD 类型定义（v1-evolving 字段只增）；
  - 不做：任何打点记录写入（归 PF-B）、登记表/聚合/快照实现（归 PF-C）、查询实现（归 PF-D）、Init/Shutdown 会话实现与线程面（归 PF-E）、导出组装与投递（归 PF-F）；不做任何堆分配（零分配面）。
- **详设章节映射**：§1.5 裁剪总纲、§2.2 全部、§2.1 签名与裁剪态调用形态标注、§2.3/§2.4 值类型定义行、§2.6 错误码段子表、§2.7 ABI 总表 v1-frozen 各行、§8 测试点"裁剪"类全部用例。
- **依赖**：层内零出边（纯契约底座）；模块级 Core（Zone 原语设施 §2.10——三态① 展开落点、Result/错误码通用段、CpuTick 值类型）。**模块外对 12（回填后 13）条观测边业务方的唯一 include 面**。
- **禁止调用清单**：业务模块一切符号（DEP-R01 兜底：profiler 零反向依赖，本叶零感知调用者身份）；PF-B~PF-F 任何 internal 实现符号（本叶零层内出边）；`std::thread` 与任何线程创建（唯一线程面在 PF-E）；FileSystem/WriteFileBlocking/IO 投递通道一切符号（PF-9 口径：落盘唯一接缝在 PF-F）；平台条件编译（DEP-R03）；直接 new/delete（MEM-R01，本叶零分配）。
- **预估业务 C++ 行数**：~230（三态宏展开 ~90 + 守卫宏双形态 ~50 + 门控字与 SetEnabled 翻转接缝 ~30 + ZoneId/RegisterZone 转发与错误映射 ~30 + POD 类型定义 ~30）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### PF-B 收集层与线程槽管理（collection）

- **单一职责**：12（回填后 13）条观测边多线程打点的**无锁写侧承接**——per-thread 有界 SPSC 环形缓冲、线程槽惰性注册（CAS）、计数器原子累加表、溢出丢弃计数；全部 [Any] 线程可入，绝不阻塞、绝不分配。
- **职责边界**：
  - 做：per-thread SPSC 环形缓冲实现（记录 POD {zoneId, startTick, endTick}，trivially copyable MEM-R08、cache line 对齐隔离防伪共享、容量 = frameRecordCapacity 硬顶）、溢出策略（丢样本 + droppedSamples 单调计数）、线程槽表与惰性注册（thread_local 首次打点注册、槽表 CAS 注册兜底双线程同帧竞态、容量 threadSlotCapacity、槽满静默丢弃+计数；[Profiler] 采样线程自身 tick 打点同样经槽位纳入）、计数器独立原子累加表（[Any] fetch_add 写，交换点读侧排空接口交 PF-C）、低侵入第一原则执行面（零锁、零堆分配、零 syscall）；
  - 不做：排空/聚合（读侧归 PF-C，本叶只暴露逐槽 SPSC 消费接口）、门控判定（宏面在 PF-A，进入本叶的调用已被门控覆盖）、槽位/缓冲预分配动作（Init 编排归 PF-E 调本叶预分配接口，内存面归本叶持有）、注册表（归 PF-C）。
- **详设章节映射**：§3.1 全部、§4.3 尾部线程动态注册段、§5 表缓冲溢出/槽位满两行、§6 风险点①③、§8 测试点"并发"类打点/注册/守恒用例。
- **依赖**：PF-A（记录 POD、ZoneId、门控口径、droppedSamples 计数面）；模块级 Core（CpuTick、原子原语、分配器——预分配记账 **Tag=Profiler**）。
- **禁止调用清单**：PF-C/PF-D/PF-E/PF-F 实现符号（排空只交接口，不知聚合）；业务模块一切符号（零感知调用者身份，调用方仅以 ZoneId 值语义进入）；`std::thread`（本叶经槽位机制服务所有线程，零自建线程）；事件总线（本叶不发布任何事件）；FileSystem/IO 投递通道一切符号；运行期堆分配（稳态 0/帧 MEM-R05；仅 PF-E 编排的 Init 期预分配，Tag=Profiler）。
- **预估业务 C++ 行数**：~240（SPSC 环形缓冲 ~100 + 槽表与 CAS 注册 ~70 + 计数器累加表与排空接口 ~40 + 溢出/丢弃计数 ~30）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### PF-C 聚合与快照（aggregation_snapshot）

- **单一职责**：交换点数据侧执行序列与**双缓冲唯一写者**——逐线程槽排空、Zone 聚合树构建、引用计数快照槽池与原子 front 交换（尾窗竞态结构性消除）、Zone 注册表（启动期只增）、帧历史环形推进；执行线程标注 = [Profiler] 采样线程（PF-2 方案 B 落定），本叶只声明标注、不管线程生命周期。
- **职责边界**：
  - 做：交换点排空（调 PF-B 逐槽 SPSC 消费，O(本帧记录数)，容量硬顶）、Zone 聚合树构建（按注册序栈归并；ZoneReport 快照只存聚合值，原始 tick 记录不进快照——拷贝放大防护）、引用计数快照机制（不可变 copy-on-write 聚合树 + 原子引用计数 + 槽池化预分配归零归还；旧快照仅减引用永不就地改写；帧界定义 = 两次采样线程交换点之间）、原子 front 指针交换（Query 可见版本 = 最近一次已完成交换点产物——PF-D/PF-F 双缓冲读侧唯一接缝）、Zone 注册表（zoneId→name 稳定映射、容量 zoneTableCapacity、进程期不回收、非 Handle<T> 无代际口径、RegisterZone 登记动作本体）、帧历史环形（historyFrames 默认 600、淘汰最旧、span 有效窗口至下一次交换点——环形推进仅发生于本叶交换点序列内）、查询原始数据供给（QueryFrameStats/QueryZoneReport/QueryCounterValue/QueryFrameHistory 的数据读取实现面，门面形态归 PF-D）；
  - 不做：线程创建/启动/join（归 PF-E；本叶零线程符号）、Query 公开门面与裁剪守卫形态（归 PF-D/PF-A）、预算比对与事件发布（归 PF-D）、导出组装（归 PF-F）、门控字（归 PF-A）。
- **详设章节映射**：§3.2 全部（R2 P2-3 引用计数制落定口径）、§3.3 全部、§3.4 全部（R2 P2-4 帧界窗口契约）、§4.2 采样线程交换点执行序列段、§5 表 0 记录帧/时钟异常行、§6 聚合预算 ≤0.1ms@满容量与风险点②、§8 测试点"边界/并发"快照类用例。
- **依赖**：PF-B（逐槽排空接口）、PF-A（记录 POD/ZoneId/FrameStats 等值类型）；模块级 Core（CpuTick、原子原语、分配器——快照槽池/注册表/历史环形预分配记账 **Tag=Profiler**、事件总线发布原语预留由 PF-D 承载）。
- **禁止调用清单**：`std::thread` 与线程创建/join（线程面唯一落位 PF-E，本叶仅标注执行线程）；PF-D/PF-E/PF-F 实现符号（数据经只读接口/持权句柄交付）；业务模块一切符号；事件总线发布动作（预算预警归 PF-D）；FileSystem/IO 投递通道一切符号；运行期堆分配（稳态 0/帧，仅 PF-E 编排的 Init 期预分配，Tag=Profiler）；快照就地改写（结构性禁令：旧快照只减引用）。
- **预估业务 C++ 行数**：~330（排空与聚合树 ~110 + 引用计数快照槽池与原子交换 ~90 + Zone 注册表 ~50 + 帧历史环形与 span 窗口 ~50 + 查询原始数据读取面 ~30）。
- **豁免标注**：无（若精细设计超限，裁剪方向优先 = 查询原始数据读取面外移 PF-D，届时再评估，非本层决策）。
- **标记**：【叶子，停止拆分进入精细设计】

### PF-D 查询面与预算预警（query_budget）

- **单一职责**：数据消费门面（App/Editor 上行消费边）——Query* 四公开 API 的门面形态与裁剪守卫落名、预算引用比对、PerfBudgetBreach 预警事件发布；读侧 [Any]，零写路径。
- **职责边界**：
  - 做：QueryFrameStats/QueryZoneReport/QueryCounterValue/QueryFrameHistory 门面（调 PF-C 持权句柄/环形读取实现，值返回/引用计数持权交付；跨交换点持有违约 DEBUG 断言兜底；关断态返回零值空态非错误；各调用点裁剪态替身值形态落名——FrameStats{} / 空句柄 / 0 / 空 span）、预算比对执行面（注入表值拷贝登记后的引用读取，比对只在采样线程交换点序列内执行——执行线程标注随交换点；超预警线 → PerfBudgetBreach 经 Core 事件总线单向发布，DEP-R09；比对仅产预警，红线升级流程不在本模块）、预算表登记接口（Init 注入入口，值拷贝语义承接，超内界截断+DEBUG 告警降级）；
  - 不做：快照/front 交换本体（归 PF-C，本叶只持权读取）、门控字与守卫宏本体（归 PF-A）、Init/Shutdown 会话（归 PF-E）、导出（归 PF-F）、任何堆分配（零分配面）、红线上报流程（PF-8 口径：归 CI/构建系统）。
- **详设章节映射**：§2.3 全部、§2.1 budgets 注入生命周期契约（R2 P2-4）、§3.5 禁持条款快照/span 两行、§5 表关断态查询/预算空注入两行、§6 预算表预警行、§8 测试点"正常"查询与"异常"预算降级用例。
- **依赖**：PF-C（front 快照/帧历史持权读取）、PF-A（值类型/门控/错误口径）；模块级 Core（事件总线——PerfBudgetBreach 发布）。
- **禁止调用清单**：PF-B/PF-E/PF-F 实现符号；业务模块一切符号（含 Editor 绘制语义——本叶是面板数据源终点，不含任何绘制）；front 指针直取/槽池内部布局触碰（双缓冲接缝封闭在 PF-C）；`std::thread`；FileSystem/IO 投递通道一切符号；红线上报/构建失败触发（PF-8 边界）；堆分配（零分配面）。
- **预估业务 C++ 行数**：~190（四 Query 门面与守卫形态 ~80 + 预算表登记与比对 ~60 + PerfBudgetBreach 发布与关断态空态 ~50）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### PF-E 采样线程与模块生命周期（sampling_thread_lifecycle）

- **单一职责**：全模块唯一线程面与唯一 Init/Shutdown 入口——[Profiler] 专属采样线程创建/驱动/关停（PF-2 方案 B 落定）、帧界通知移交（EndFrameSample [Game] 侧微秒级语义）、Init 预分配编排与 MemTag=Profiler 核账、THR-R09 关停序、采样线程异常退出检出。
- **职责边界**：
  - 做：[Profiler] 采样线程生命周期（创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/profiler/`；常驻、空闲态自旋/挂起策略 internal；交换点驱动调 PF-C 序列、导出组装段驱动调 PF-F）、Init 会话实现（PROF_GUARDED_EXPR 守卫形态落名；前置序位 Core::Init 后、业务 Init 前；Init 期一次性预分配编排：调 PF-B/PF-C 预分配接口，总量 ≤4MB，**记账 Tag=Profiler**（PF-1 方案 A 执行点）；预算表登记转交 PF-D；默认进入关断态）、SetEnabled/IsEnabled 会话实现（原子翻转 PF-A 门控字；SetEnabled(true) 重启聚合无状态重建）、EndFrameSample/BeginFrameSample 帧界实现（[Game] 侧仅帧界通知与移交，微秒级；移交/消费节拍对齐策略 internal；EndFrameSample 内隐式 PROF_FRAME_MARK）、Shutdown 与 THR-R09 序列（停产帧最后帧界通知 → 采样线程完成最后一次交换点后 join 有界超时 THR-R08 → 等待飞行中导出全链收口（有界超时，超时按 Core §4.3 撤销口径强制 Cancelled）→ autoExportOnShutdown 则调 PF-F 最终导出（失败 Error 日志不阻塞退出）→ 收集结构残留自检（槽位/缓冲/快照槽池统计，**MemTag Tag=Profiler 核账执行点**，非零残留 Error 日志）；仅占用 THR-R09"排空队列"与"销毁前统计"两位）、采样线程异常退出检出（原子存活标志 + 有界 join 回收 → 帧统计冻结于最后快照 + Fatal 日志，模块进入不可用态）；
  - 不做：聚合/快照数据逻辑本体（归 PF-C，本叶只驱动）、打点记录写入（归 PF-B）、Query 门面（归 PF-D）、导出组装与投递实现（归 PF-F，本叶只编排触发）、业务打点语义（零感知）、除采样线程外任何线程创建（结构性禁令）。
- **详设章节映射**：§2.1 全部、§4.1 全部、§4.2 帧界通知/移交与采样线程驱动段、§4.4 全部（THR-R09 Profiler 段展开）、§5 表采样线程异常退出行、§6 聚合预算行（≤0.1ms 固化采样线程口径）与 [Game] 帧末微秒级口径、§8 测试点"合规"线程类断言（除采样线程外 std::thread 零引用）与"异常"采样线程退出用例。
- **依赖**：PF-A（门控字写点/RegisterZone 转发/守卫形态/错误码段）、PF-B（预分配/残留自检接口）、PF-C（交换点驱动/快照槽池预分配）、PF-F（关停期 autoExport 编排）；模块级 Core（线程创建白名单设施、CpuTick、Result、Core §4.3 撤销口径）。
- **禁止调用清单**：PF-D 实现符号（查询面经 PF-A/PF-C 契约，本叶零查询编排）；业务模块一切符号（含装配序回调——序位由 App 详设承载 = PF-4 工单）；第二线程/线程池（除采样线程外 `std::thread` 零引用——全模块唯一线程面）；FileSystem/WriteFileBlocking 直接调用（最终导出经 PF-F 走 IO 投递通道，本叶零落盘）；事件总线直发（终态/预警事件发布归 PF-F/PF-D）；运行期堆分配（稳态 0/帧；仅 Init 期预分配，Tag=Profiler）。
- **预估业务 C++ 行数**：~270（采样线程本体与驱动循环 ~80 + Init 预分配编排与 MemTag 登记 ~60 + THR-R09 关停序与自检 ~70 + 帧界移交/SetEnabled/异常检出 ~60）。
- **豁免标注**：无（若精细设计超限，裁剪方向优先 = 采样线程异常检出路径外置为独立状态机单元，届时再评估，非本层决策）。
- **标记**：【叶子，停止拆分进入精细设计】

### PF-F 导出链（export_chain）

- **单一职责**：模块唯一持久化出口与**唯一 Core IO 投递通道接缝**——ExportProfile 触发与单飞行约束、BinaryV1 组装段（[Profiler] 采样线程执行面，零落盘）、投递落盘段（经 Core §2.9 统一 IO 投递通道，PF-9 方案②落定，投递执行归通道载体）、ProfileExportFinished 终态事件、autoExportOnShutdown 最终导出执行体。
- **职责边界**：
  - 做：ExportProfile 触发面（[Game] 触发、PROF_GUARDED_EXPR 守卫形态落名、单飞行约束覆盖组装至投递回执全链、并发冲突 0x0010_0004、关断态请求 0x0010_0002）、组装段实现（执行面 = [Profiler] 采样线程——PF-2 方案 B 落定同面移交，经 PF-E 驱动；读 PF-C front 快照（引用计数持权）+ 注册表快照 + 帧历史段 → 组装 BinaryV1 字节流（头段/注册表段/逐帧记录段/统计摘要段；**零落盘**）；文本摘要 = internal 诊断产物同面）、投递落盘段实现（组装产物投递 Core §2.9 统一 IO 投递通道；**投递执行归通道载体——本叶零 FileSystem/WriteFileBlocking 直接调用**；回执经通道返回）、终态事件（ProfileExportFinished { ok; path; code } 单向发布，API-R04 覆盖 ①+② 全链）、失败路径（组装失败/投递回执失败 → 0x0010_0001 + ok=false，不残留半写文件——通道侧原子写语义承接）、autoExportOnShutdown 最终导出执行体（供 PF-E 关停序调用，失败 Error 不阻塞退出）、schemaId 0x0005 口径承载（登记动作 = PF-6 文档工单）；
  - 不做：磁盘字节写入本体（归通道载体，结构性禁令）、快照/注册表/历史数据本体（经 PF-C 持权读取）、会话/线程面（归 PF-E）、预算预警（归 PF-D）、长期曲线存储（§1.2 边界：有限帧环形外零存储）、任何 sink 扩展（遥测/实时上报 = PF-8 扩权项，禁止自行实现）。
- **详设章节映射**：§2.4 全部（PF-9 方案②落定终态口径）、§4.3 全部、§4.4 关停期导出收口段、§5 表导出链失败/超时/并发冲突三行、§7 全部（BinaryV1 格式/schemaId/文本摘要）、§8 测试点"正常"导出回读与"异常"导出失败链用例、§8"合规"落盘调用零出现断言（Background Job/采样线程/Game 落盘调用零出现）。
- **依赖**：PF-C（快照持权/注册表快照/帧历史段读取——导出组装数据源唯一接缝）、PF-A（错误码段/BinaryV1 头段契约值类型/门控读）；模块级 Core（**统一 IO 投递通道 §2.9**——PF-9 方案②落定上游，时点约束已解除即编码就绪；事件总线——终态事件发布）。
- **禁止调用清单**：FileSystem/WriteFileBlocking 及一切直接落盘原语（投递唯一通道 = Core §2.9 统一 IO 投递通道——全模块唯一接缝在本叶，且仍不经 FileSystem 原语族）；PF-B/PF-D/PF-E 实现符号（PF-E 调 PF-F 方向单行，反向禁止）；业务模块一切符号（含 Asset IO 管线通道——Profiler→Asset 为禁边不可借用）；`std::thread`（组装段执行面随采样线程，本叶零线程符号）；运行期堆分配（组装缓冲走采样线程预分配面，Tag=Profiler）；sink/遥测/网络发送（PF-8 扩权项封口）。
- **预估业务 C++ 行数**：~240（触发/单飞行/终态事件 ~60 + BinaryV1 组装段 ~110 + 投递段与回执/失败路径 ~70）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

---

## 4. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 叶子预估行数 ≤500 | ✅ 230 / 240 / 330 / 190 / 270 / 240 |
| 是否需要 split_L2 | ❌ 不需要（最大叶 330 行） |
| 循环依赖 | ✅ 无：层内边集 = {PF-B→PF-A, PF-C→PF-A, PF-C→PF-B, PF-D→PF-A, PF-D→PF-C, PF-E→PF-A, PF-E→PF-B, PF-E→PF-C, PF-E→PF-F, PF-F→PF-A, PF-F→PF-C}（记法 A→B = A 依赖 B），全部单向；PF-A 纯契约底座零层内出边；模块级外部依赖全部落在 global_deps v1.4 允许集合 `[core]` 单边内（PF-F 对 Core §2.9 IO 投递通道 = Profiler→Core 单边内的 Core 侧增补设施，非新增出边） |
| 依赖接缝唯一性 | ✅ 唯一线程面 = PF-E（唯一 `std::thread`/线程创建符号面，创建权 = 宪法 v1.5 白名单 + THR-R06 allowed_dirs `src/profiler/`）；唯一 Init/Shutdown 入口 = PF-E；唯一跨模块宏 include 面 = PF-A（12 条回填后 13 条观测边产生侧）；唯一 Core IO 投递通道接缝 = PF-F（全模块落盘调用零出现口径结构性落位）；双缓冲接缝唯一落位 = PF-C（front 原子指针/槽池布局对 PF-D/PF-F 封闭，仅持权句柄交互） |
| 豁免项 | 无【拆分豁免，待仲裁】标记——模块强内聚点（三态宏/门控、聚合+快照、采样线程驱动、导出两段链）均可压至 500 行内，无需豁免 |
| 决议落实 | PF-1 方案 A → MemTag=Profiler 落位段（§2）+ PF-E 预分配编排与核账执行点 + PF-B/PF-C 分配点标注；PF-2 方案 B → 采样线程面唯一落位 PF-E（创建权/THR-R09 关停序/异常检出），聚合数据本体留 PF-C（线程叶只驱动不移逻辑），[Game] 帧末微秒级口径落 PF-E，≤0.1ms 聚合预算固化采样线程执行面；PF-9 方案② → 导出两段链分段封口 PF-F（组装段零落盘 + 投递段归通道载体），时点约束已解除注记承接入档 |
| 未决议工单影响 | PF-3（裁剪态机读口径确认）/PF-4（App 装配序回填）/PF-5（0x0010 段批处理+Input 边回填）/PF-6（schemaId 0x0005 登记）/PF-7（Core §1.1/§2.10 划界表述回填）均为叶内口径或文档批处理工单，不改变叶边界；PF-8（预算比对归属+观测面扩展口边界）已在 PF-D（只产预警）/PF-F（sink 封口）禁止清单登记 |
| 详设文档改动 | 未修改 |
| API/时序/代码 | 未设计（仅职责边界、依赖接缝与禁止清单，符合拆分约束） |
| 在途回填注记 | Input→Profiler 回填（IN-ARB-5 路线 A 已拍板，先于 Input 叶子编码）不改变本层叶边界——打点产生侧唯一承载面 PF-A 已按"宏面统一入口"设计，回填仅观测边计数 12→13 演进，结构零影响 |
| 越界风险点提示 | PF-C 为最可能超限叶（排空+快照+注册表+历史环+读取面五合一），已预留裁剪方向（查询原始数据读取面外移 PF-D）；PF-E 关停序若超限，裁剪方向 = 异常检出状态机外置单元；PF-F 组装段若超限，裁剪方向 = 文本摘要（internal）下沉独立诊断单元 |

**待办**：本文档 v1.0 提交 engine-architecture-guardian 校验（依赖方向、循环依赖、粒度合理性）；通过后六叶进入 module-designer 精细设计。精细设计必落项：① PF-A 三态宏展开的关断态门控唯一原子读点位与 <5ns 微基准断言点；② PF-B 槽表 CAS 注册与 cache line 隔离布局（TSAN 用例登记）；③ PF-C 引用计数快照持权句柄的跨交换点语义与 span 窗口违约断言；④ PF-E 采样线程创建权机读登记（宪法 v1.5 白名单成员核对）与 THR-R09 关停序有界超时参数；⑤ PF-F 投递段对 Core §2.9 通道的接缝形态（零 FileSystem 原语断言 + 回执→终态事件对账）；⑥ 全层 MemTag=Profiler 预分配 ≤4MB 分解登记。
