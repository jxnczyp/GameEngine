# Profiler 叶子详设：PF-E 采样线程与模块生命周期（sampling_thread_lifecycle）

> 文档版本：v1.1（2026-11-29 架构收口修订批：§1.2/§4.4/§5 关停段线程退出证明口径修订——join 成功为唯一证明，join/导出收口超时 → 进程级终止兜底 ProcessTerminate(3)（App §4.5）；**用户直接授权修订批，待 guardian 事后复核**；v1.0 = 2026-11-29 module-designer 首版）　评审状态：**评审通过+冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已回填闭合；PFA-T3 维持 PF-ARB-3 在档 waiting，裁决后按 ARB 通道回填，不阻塞编码），接口冻结，module-implementer 编码闸门开放
> 上位文档：[profiler_module_detailed_design.md](../profiler_module_detailed_design.md) v1.3 §2.1 全部/§4.1/§4.2（帧界通知/移交与采样线程驱动段）/§4.4（THR-R09 Profiler 段展开）/§5（采样线程异常退出行）/§6（聚合预算行与 [Game] 帧末微秒级口径）· 拆分：[split_L1.md](split_L1.md) §3 PF-E 行
> 依赖权威：[global_deps.md](../global_deps.md) v1.4（`profiler: [core]` 唯一权威出边）· [rules/engine_rules.yaml](../../rules/engine_rules.yaml)（**THR-R06 allowed_dirs 含 `src/profiler/`——ProfilerSamplerThread 专属采样线程（工单 PF-2B，PF-ARB-2 路线 B）**；banned_edges `Profiler→*`；THR-R09 v1.5 注记：ProfilerSampler 停止/排空/join 编入 lifecycle 模块关停段联动，04 §2.1）
> 宪法锚点：DEP-R01/R03/R11 · THR-R01/R03/R06/R08/R09 · MEM-R01/R05 · API-R01/R02/R04 · MemTag v1.2（**Tag=Profiler，PF-ARB-1 方案 A 落定**——本叶 = 预分配编排点 + 核账执行点）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈270 行（**≤500 达标，零豁免**；split_L1 越界风险点提示叶——若评审超限，预留裁剪方向 = 采样线程异常检出路径外置为独立状态机单元，届时再评估，非本层决策）
> 已内化决议：**PF-ARB-1=A**（MemTag=Profiler，预分配编排与核账唯一落位本叶）/ **PF-ARB-2=B**（专属采样线程 [Profiler]——全模块唯一 `std::thread`/线程创建符号面落位本叶；创建权 = 宪法 v1.5 Core 线程创建权白名单成员；帧末聚合职责移入采样线程，[Game] EndFrameSample 仅帧界通知与移交微秒级，≤0.1ms 聚合口径同步修订为采样线程预算；**关停序联动**：采样线程 join 归模块 lifecycle = 本叶）/ **PF-ARB-9=②**（导出落盘经 Core §2.9 统一 IO 投递通道——本叶最终导出编排经 PF-F 走通道，零 FileSystem/WriteFileBlocking 直接调用）
> Core §1.1 CPU 打点划界承接：本叶 = 划界表聚合执行面的**线程归属承载层**（详设 §1.4：聚合/统计执行面 = [Profiler] 采样线程，PF-ARB-2 方案 B 落定）；本叶零打点语义、零聚合数据逻辑（归 PF-C）。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| guardian 叶子评审 | 评审通过 | 新模块第二批叶子评审（2026-11-29，归档 MODULE2-LEAF-RELEASE.md）：无硬违规，叶内工单分流闭环（放行+批处理已回填闭合；PFA-T3 维持 PF-ARB-3 在档 waiting，裁决后按 ARB 通道回填，不阻塞编码），接口冻结，编码闸门开放 |
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

全模块唯一线程面与唯一 Init/Shutdown 入口（split_L1 定位逐字）：[Profiler] 专属采样线程创建/驱动/关停（PF-ARB-2 方案 B 落定）、帧界通知移交（EndFrameSample [Game] 侧微秒级语义）、Init 预分配编排与 MemTag=Profiler 核账、THR-R09 关停序、采样线程异常退出检出。

### 1.2 做什么 / 不做什么

- **做**：
  - **[Profiler] 采样线程生命周期**（创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/profiler/`；常驻、空闲态自旋/挂起策略 internal——PFE-T1 权衡点；交换点驱动调 PF-C SwapPointExecute 序列、导出组装段驱动调 PF-F）；
  - **Init 会话实现**（PROF_GUARDED_EXPR 守卫形态落名；前置序位 = Core::Init 之后、各业务模块 Init 之前——RegisterZone 前置依赖，装配位回填 = PF-ARB-4 文档工单；Init 期一次性预分配编排：调 PF-B CollectPrealloc / PF-C AggPrealloc，总量默认 ≤4MB，**记账 Tag=Profiler（PF-ARB-1 方案 A 执行点）**；预算表登记转交 PF-D；默认进入关断态（enabledOnStart 默认 false））；预算 <10ms（纯预分配，无 IO 无依赖加载——详设 §4.1）；
  - **SetEnabled/IsEnabled 会话实现**（原子翻转 PF-A 门控字 GateFlip；SetEnabled(true) 重启聚合无状态重建）；
  - **BeginFrameSample/EndFrameSample 帧界实现**（[Game] 侧仅帧界通知与移交——微秒级；移交/消费节拍对齐策略 internal——PFE-T2 权衡点；EndFrameSample 内隐式 PROF_FRAME_MARK）；
  - **Shutdown 与 THR-R09 序列**（停产帧最后帧界通知 → 采样线程完成最后一次交换点后 join 有界超时 THR-R08（**join 成功返回 = 线程退出唯一证明**；超时未确认退出 → Fatal 日志 + 本段失败上报编排面 → 进程级终止兜底 ProcessTerminate(3)（App §4.5，2026-11-29 收口修订——不再继续触碰收集结构/执行残留自检））→ 等待飞行中导出全链收口（有界超时，超时按 Core §4.3 撤销口径强制 Cancelled + Fatal 日志，**收口未确认同样转进程级终止兜底——后续收集结构释放与导出投递段构成竞态**）→ autoExportOnShutdown 则调 PF-F 最终导出（失败 Error 日志不阻塞退出）→ 收集结构残留自检（槽位/缓冲/快照槽池统计——PF-B CollectResidueStats + PF-C AggResidueStats 供数，**MemTag Tag=Profiler 核账执行点**，非零残留 = Error 日志）；仅占用 THR-R09"排空队列"与"销毁前统计"两位，不改变全局关停顺序）；
  - **采样线程异常退出检出**（原子存活标志 + 有界 join 回收 → 帧统计冻结于最后快照 + Fatal 日志，模块进入不可用态（Err 上报，App 裁量重启装配）；不进程级 panic——详设 §5 同构口径）。
- **不做**：聚合/快照数据逻辑本体（归 PF-C，本叶只驱动）、打点记录写入（归 PF-B）、Query 门面（归 PF-D）、导出组装与投递实现（归 PF-F，本叶只编排触发）、业务打点语义（零感知）、除采样线程外任何线程创建（结构性禁令——全模块唯一线程面）、预算阈值来源读取（engine_rules.yaml 派生归 App 装配层）。

### 1.3 允许依赖

- **层内**：PF-A（门控字写点 GateFlip/RegisterZone 转发契约/守卫形态/错误码段）、PF-B（预分配/残留自检接口）、PF-C（交换点驱动 SwapPointExecute/快照槽池预分配 AggPrealloc）、PF-F（关停期 autoExportOnShutdown 编排调用）——**运行时执行面（采样线程驱动 PF-C/PF-F）= 线程归属，非依赖方向反转**（split_L1 记法澄清：PF-C/PF-F 不知线程存在，只声明执行线程标注）；
- **模块级**：Core（线程创建白名单设施（宪法 v1.5）、CpuTick、Result/错误码、Core §4.3 撤销口径）。

### 1.4 禁止依赖 / 禁止调用清单

- PF-D 实现符号（查询面经 PF-A/PF-C 契约，本叶零查询编排——层内边集无 PF-E→PF-D）；
- 业务模块一切符号（含装配序回调——序位由 App 详设承载 = PF-ARB-4 工单，本叶零业务符号；DEP-R01 兜底）；
- **第二线程/线程池**（除采样线程外 `std::thread` 零引用——全模块唯一线程面；机读 = THR-R06 allowed_dirs `src/profiler/` 单条目登记 ProfilerSamplerThread）；
- FileSystem/WriteFileBlocking 直接调用（最终导出经 PF-F 走 Core §2.9 IO 投递通道，本叶零落盘——PF-ARB-9 方案②）；
- 事件总线直发（终态/预警事件发布归 PF-F/PF-D——split_L1 禁止清单逐字）；
- 运行期堆分配（稳态 0/帧；仅 Init 期预分配，Tag=Profiler）；
- 平台条件编译（DEP-R03：线程原语经 Core 白名单设施注入）。

### 1.5 硬红线三要素合规登记

| 硬红线 | 本叶合规行 |
|---|---|
| ① 编译期整体裁剪（PROF_GUARDED/PROF_GUARDED_EXPR v1-frozen 全 API 覆盖） | 本叶承载 6 个跨模块公开 API（§2.1 会话控制与帧界——App 调用点），**逐个标注裁剪态形态**（教训① 核查单位 = 调用点个体）：Init → PROF_GUARDED_EXPR(Init(cfg), Result<void>{})（App 侧守卫落名——详设 §4.1）；Shutdown/SetEnabled/BeginFrameSample/EndFrameSample → PROF_GUARDED 空展开；IsEnabled → PROF_GUARDED_EXPR(IsEnabled(), false)（替身 false 保持调用点分支结构合法——§8 合规用例）；裁剪态本叶实现单元整体不在产物中（采样线程符号零残留）；守卫宏本体与替身语义 v1-frozen 落 PF-A |
| ② 关断态 <5ns 单原子读门控 | 本叶 = 门控字**写侧执行点**：SetEnabled(false)/enabledOnStart=false → PF-A GateFlip 原子翻转 → 全宏展开单原子读门控生效（<5ns 全程，Core §2.10 原语调用点一并跳过——PF-A 承载）；IsEnabled 为运行态开关读面（原子读）；关断态下本叶帧界通知仍执行（[Game] 微秒级）但采样线程交换点空转（PF-C §5 联动）——门控判定本体唯一落位 PF-A，本叶零门控读重复 |
| ③ 零反向 require（DEP-R01 兜底） | 本叶零业务模块符号引用（装配序位以文档口径承接，零回调符号）；include 图断言出边仅层内 PF-A/PF-B/PF-C/PF-F 四条 + 模块级 Core 一条（机读 = banned_edges `Profiler→*` 通配禁令）；裁剪与否均成立（裁剪态全部调用点守卫空展开/替身值，零符号） |

---

## 2. 对外公开 API 契约

> 本叶承载详设 §2.1 会话控制全部跨模块 API（App/装配层调用；签名唯一定义点 = PF-A prof_macros.h 契约头，本叶为实现归属叶与 App 侧守卫落名叶）。签名级契约、零实现代码；逐 API 线程标注（THR-R01）与裁剪态形态逐个登记（教训①）。

```
// ── 会话控制（跨模块公开 API；v1-frozen 签名——详设 §2.7 总表）──
fn Init(cfg: ProfilerConfig) -> Result<void>
                                    // THR-R01: [Game]；App 装配序位 = Core::Init 之后、
                                    //  各业务模块 Init 之前（RegisterZone 前置依赖——
                                    //  装配位回填 = PF-ARB-4 文档工单）；
                                    //  预算注入失败（空表）不失败——仅关断预警比对（降级 §5）；
                                    //  [Profiler] 采样线程启动（PF-ARB-2 方案 B 落定，
                                    //  创建权 = 宪法 v1.5 白名单成员）；
                                    //  预算 <10ms（纯预分配，无 IO 无依赖加载）；
                                    //  裁剪态调用形态：PROF_GUARDED_EXPR(Init(cfg),
                                    //  Result<void>{}) —— App 侧守卫（详设 §4.1 落名）
fn Shutdown()
                                    // THR-R01: [Game]；THR-R09 顺序内 Profiler 段（§4.4，
                                    //  含 [Profiler] 采样线程关停序联动——PF-ARB-2 方案 B
                                    //  落定项，采样线程关停序归模块 lifecycle）；
                                    //  裁剪态调用形态：PROF_GUARDED(Shutdown()) 空展开
fn SetEnabled(enabled: bool)
                                    // THR-R01: [Any]；原子开关 = 运行态零开销关断执行点；
                                    //  语义 v1-frozen：false 时聚合路径跳过（PF-A 三态②）；
                                    //  SetEnabled(true) 重启聚合无状态重建；
                                    //  裁剪态调用形态：PROF_GUARDED(SetEnabled(b)) 空展开
fn IsEnabled() -> bool
                                    // THR-R01: [Any]；原子读；
                                    //  裁剪态调用形态：PROF_GUARDED_EXPR(IsEnabled(), false)
                                    //  —— 替身 false 保持调用点分支结构合法
fn BeginFrameSample(frameIndex: u32)
                                    // THR-R01: [Game]；帧界开测（App 于 Core BeginFrame 之后
                                    //  调用——详设 §4.2）；v1-frozen；
                                    //  裁剪态调用形态：PROF_GUARDED(BeginFrameSample(i)) 空展开
fn EndFrameSample()
                                    // THR-R01: [Game]；帧界收口**触发点**（App 于 Core EndFrame
                                    //  之前调用；内部隐式 PROF_FRAME_MARK）；v1-frozen；
                                    //  语义细化（PF-ARB-2 方案 B 落定）：[Game] 侧仅执行帧界
                                    //  通知与移交（微秒级），聚合/快照构建/历史推进实际执行
                                    //  移入 [Profiler] 采样线程（PF-C SwapPointExecute）；
                                    //  裁剪态调用形态：PROF_GUARDED(EndFrameSample()) 空展开

// ── 采样线程本体（internal；全模块唯一线程创建符号面）──
fn SamplerThreadMain()
                                    // THR-R01: [Profiler]；常驻主循环（空闲态自旋/挂起策略
                                    //  internal——PFE-T1）；驱动 PF-C SwapPointExecute
                                    //  （帧界通知到达时）与 PF-F 组装段（导出请求到达时）；
                                    //  存活标志自维护（异常检出供数）
fn SamplerThreadHealthProbe() -> bool
                                    // THR-R01: [Any]；原子存活标志读（异常检出路径供数——§5）
```

- **线程约束**：Init/Shutdown/BeginFrameSample/EndFrameSample [Game]（App 单线程装配/帧驱动窗口）；SetEnabled/IsEnabled [Any]；采样线程 [Profiler] 常驻单飞行（创建权 = 宪法 v1.5 白名单；THR-R06 allowed_dirs `src/profiler/` 机读合规；除采样线程外零线程）；THR-R01 逐 API 已如上标注。
- **ABI 稳定标记**：Init/Shutdown/SetEnabled/IsEnabled/BeginFrameSample/EndFrameSample 签名与帧界语义 = **v1-frozen**（详设 §2.7 总表；EndFrameSample [Game] 触发 + [Profiler] 采样线程执行 = PF-ARB-2 方案 B 落定的内部执行面划分，签名与档位不变）；ProfilerConfig = v1-evolving；SamplerThreadMain/排程/移交机制 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
SamplerThread { [Profiler] 专属采样线程（宪法 v1.5 白名单成员；常驻；
                空闲态策略 internal——PFE-T1）；全模块唯一线程创建符号面 }
AliveFlag { atomic<bool> 存活标志（异常检出供数） }
SessionState { atomic<bool> enabled（门控镜像，IsEnabled 读面）;
               u32 lastFrameIndex; ExportInFlight 联动标志（单飞行覆盖面见 PF-F） }
PreallocLedger { 预分配台账：PF-B 收集面 + PF-C 快照槽池/注册表/历史环形/预算表
                 内存面 分项份额与总量（≤4MB 默认）——Tag=Profiler 核账供数 }
```

- **所有权**：采样线程生命周期归本叶（创建权 = 宪法 v1.5 白名单成员；join 有界超时归本叶关停序）；预分配编排权归本叶（内存面所有权归 PF-B/PF-C——本叶只编排）；会话状态（enabled 镜像）归本叶（门控字本体归 PF-A）；
- **生命周期**：Init 期创建并启动（Core::Init 后、业务 Init 前）；常驻至 Shutdown（THR-R09 序列内 join 有界超时回收）；异常退出检出后模块进入不可用态（App 裁量重启装配）；
- **指针/引用约束**：
  - 本叶不持有任何业务侧指针/引用（含装配回调——序位以 App 详设文档口径承接，PF-ARB-4 工单）；
  - 采样线程栈上仅持有 PF-C/PF-F 内部句柄（单飞行序列内有效，不跨交换点缓存）；
  - budgets 源 span 不保留（值拷贝转交 PF-D——R2 P2-4 契约的编排侧保证）；
  - 禁止 PF-E 直接触碰 PF-B/PF-C 内部结构（仅经预分配/自检/驱动接口——层内单向边集约束）；
- **内存记账**：预分配总量默认 ≤4MB（收集缓冲 + 注册表 + 快照槽池 + 历史环形——详设 §3.5），记账 **Tag=Profiler**（PF-ARB-1 方案 A；本叶 = 编排点 + 核账执行点）；台账分项份额（供核账与 §6 对账）：PF-B 收集面（缓冲池 + 槽表 + 计数器表）/ PF-C 聚合面（快照槽池 + 注册表 + 历史环形 + 预算表内存面）——分项值随 ProfilerConfig 线性，`PreallocLedger` 供关停自检核对。

---

## 4. 关键时序流程

### 4.1 初始化（详设 §4.1 逐字承接）

```
App（装配）→ PROF_GUARDED_EXPR(Profiler::Init(cfg), Result<void>{})   // App 侧守卫落名
 ├─ 前置序位：Core::Init 之后、各业务模块 Init 之前（RegisterZone 前置依赖；
 │   装配位回填 = PF-ARB-4 文档工单——本叶不自行改 App 详设）
 ├─ [Profiler] 采样线程启动（PF-ARB-2 方案 B 落定——创建权 = 宪法 v1.5 白名单成员、
 │   THR-R06 allowed_dirs 增补 src/profiler/；线程常驻，空闲态策略 internal）
 ├─ 预分配编排（Init 期一次性完成，稳态零分配前提）：CollectPrealloc（PF-B）+
 │   AggPrealloc（PF-C）——记账 Tag=Profiler；PreallocLedger 登记
 ├─ 预算表登记转交 PF-D BudgetTableRegister（值拷贝；空表仅关预警）
 ├─ 默认进入关断态（enabledOnStart 默认 false——出厂零开销口径）
 └─ 返回 Result<void>；预算 <10ms（纯预分配，无 IO 无依赖加载）
业务模块 Init 期 RegisterZone 调用点 = PROF_GUARDED_EXPR(RegisterZone(name), ZoneId{0})
裁剪构建：本流程整体不存在（全部调用点守卫空展开/替身值，零符号）
```

### 4.2 每帧更新（PF-ARB-2 方案 B 落定：聚合执行面 = [Profiler] 采样线程）

```
[Game] BeginFrameSample(frameIndex)（App 于 Core BeginFrame 之后调用；守卫形态 §2）
[Game] EndFrameSample()（App 于 Core EndFrame 之前调用；隐式 PROF_FRAME_MARK；
  **[Game] 侧仅执行帧界通知与移交——微秒级，聚合不再占用 [Game] 帧尾**）
 └─ 帧界通知 → [Profiler] 采样线程接管本帧聚合（移交/消费节拍对齐策略 internal
     ——PFE-T2；正确性契约 = 查询可见版本 = 最近一次已完成采样线程交换点产物）
[Profiler] 采样线程（驱动序列）：PF-C SwapPointExecute（排空→聚合→front 交换→
  历史推进）→ PF-D BudgetCompareExecute（交换点序列内，比对+预警发布）
裁剪态：全部 App 调用点守卫空展开，零符号
```

### 4.3 异步路径（导出编排）

```
[Game] ExportProfile 触发（PF-F 承载，单飞行约束生效）→ 采样线程收到组装请求
 → 采样线程驱动 PF-F 组装段（读 PF-C 持权快照 → BinaryV1 字节流，零落盘）
 → PF-F 投递 Core §2.9 统一 IO 投递通道（投递执行归通道载体）
 → 落盘回执 → PF-F 终态事件 ProfileExportFinished（API-R04 覆盖全链）
本叶零落盘符号、零 FileSystem 调用（编排触发面，PF-ARB-9 方案②口径）
```

### 4.4 关停（THR-R09 的 Profiler 段展开——PF-ARB-2 方案 B 关停序联动落定）

```
停产帧 → 最后一次 EndFrameSample 帧界通知发出
→ [Profiler] 采样线程完成最后一次交换点聚合后关停（join 有界超时，THR-R08；
  **join 成功返回 = 线程退出唯一证明**；超时未确认退出 → Fatal 日志 + 本段失败上报
  → 进程级终止兜底 ProcessTerminate(3)（App §4.5，2026-11-29 收口修订——本序不再
  继续，收集结构/快照槽池全部交 OS 回收）；
  关停序联动 = PF-ARB-2 方案 B 落定项，采样线程关停序归模块 lifecycle = 本叶）
→ 等待飞行中导出全链收口（采样线程组装 + 统一 IO 投递通道回执两段，单飞行约束覆盖
  全链；有界超时，超时按 Core §4.3 撤销口径强制 Cancelled + Fatal 日志，**收口未
  确认同样转进程级终止兜底**；投递段执行归通道载体——中断处理按通道语义执行，
  不残留半写文件）
→ autoExportOnShutdown 则执行最终导出（调 PF-F 最终导出执行体——同走两段链：
  ① 采样线程组装，② 经 Core 统一 IO 投递通道投递落盘；失败 = Error 日志，不阻塞退出）
→ 收集结构释放自检：CollectResidueStats（PF-B）+ AggResidueStats（PF-C）
  → **MemTag Tag=Profiler 核账执行点**：PreallocLedger 对账，非零残留 = Error 日志
  （同 Core §4.3 分配器自检口径）
→ 注：本模块无 GPU 资源、无队列产帧职责，THR-R09 序列中仅占用"排空队列"与
  "销毁前统计"两位，不改变全局关停顺序（THR-R09 v1.5 注记：ProfilerSampler
  停止/排空/join 编入 lifecycle 模块关停段联动，04 §2.1）
```

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| [Profiler] 采样线程异常退出（极端） | 原子存活标志检出（SamplerThreadHealthProbe）+ 有界 join 回收（不依赖 join 阻塞检出）→ 帧统计冻结于最后快照 + Fatal 日志 | 查询面返回最后有效快照（引用计数持权面）；模块进入不可用态（Err 上报，App 裁量重启装配）；不进程级 panic（详设 §5） |
| Init 失败（预分配 OOM / 线程启动失败） | Result 错误返回（Core 通用段/0x0010 通用映射）；已分配面按序回收（自检台账核对零残留） | App 裁量降级装配（无 Profiler 继续启动——观测能力整体不可用，非引擎致命） |
| SetEnabled(true) 重启后状态 | 无状态重建（关断期收集零输入，重启即从下一交换点恢复） | 无残留口径 |
| 关停期导出全链超时 | 有界超时 → 全链收口取消（超时强制 Cancelled + Fatal 日志；投递段中止按 Core 统一 IO 投递通道载体语义执行，不残留半写文件） | **收口未确认 = 本段失败 → 进程级终止兜底（ProcessTerminate(3)，App §4.5——2026-11-29 收口修订，取代"关停继续"表述：收集结构释放自检与未收口投递段构成竞态）** |
| autoExportOnShutdown 最终导出失败 | Error 日志，不阻塞退出 | 无半写残留（通道侧原子写语义，PF-9 口径） |
| 关停期残留非零（槽位/缓冲/快照槽池） | CollectResidueStats/AggResidueStats 对账 → 非零 = Error 日志（MemTag Tag=Profiler 核账执行点） | 泄漏信号上报，不阻塞退出 |
| 帧界通知丢失（App 未调用 EndFrameSample） | 移交节拍策略兜底（连续 N 帧未通知 → 采样线程跳过等待，idle 口径 internal） | 无帧丢失放大（§8 连续 N 帧序号守恒用例） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| [Game] 帧末占用（BeginFrameSample/EndFrameSample 帧界通知与移交） | **微秒级** | PF-ARB-2 方案 B 落定（原 [Game] 帧末 ≤0.1ms 聚合口径已修订为采样线程预算；PERF-R02 Game 8ms 预算的帧尾聚合占用解除） |
| 聚合（执行面 = [Profiler] 采样线程） | ≤0.1ms @满容量（4096 记录/线程 × 已注册线程） | [Profiler] 采样线程预算（PF-ARB-2 方案 B 落定；数据逻辑本体在 PF-C，本叶预算为驱动序列总口径） |
| Init | <10ms（纯预分配，无 IO 无依赖加载） | 详设 §4.1 |
| 常驻内存 | ≤4MB 默认配置（预分配台账分项见 §3） | 记账 Tag=Profiler（PF-ARB-1 方案 A） |
| 稳态堆分配 | 0/帧 | MEM-R05 硬约束（采样线程稳态零分配——预分配面 + 槽池复用） |
| 观测者效应上限 | 全量开启 vs 关断：基准场景帧时间劣化 ≤2% | 详设 §6 压测口径（模块级指标，本叶为执行面归属） |

- **热点**：采样线程驱动循环（交换点调度）、帧界通知原子标志、存活标志；
- **复杂度**：驱动/移交/检出全部 O(1)；
- **压测指标**：[Game] 帧界移交微秒级微基准；连续 N 帧快照序号守恒（交接无帧丢失）；30 分钟长跑采样线程零泄漏、存活标志恒真；关停 join 有界超时恒不超限（回归基准项）。

---

## 7. 序列化/持久化规则

- **本叶无序列化/持久化产物**（线程/会话/台账均为运行态）；autoExportOnShutdown 触发的最终导出经 PF-F 执行（BinaryV1 格式与 Core §2.9 IO 投递通道投递——PF-9 方案②；schemaId 0x0005 = PF-ARB-6 文档工单在途）；本叶零 FileSystem/WriteFileBlocking/IO 通道直接符号。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Init 全链（序位/预分配/预算转交/关断态默认——详设 §4.1 逐项）；BeginFrameSample/EndFrameSample 帧界对账（与 Core BeginFrame/EndFrame 序位，PF-ARB-4 口径）；[Game] 帧界通知 → [Profiler] 采样线程交换点对账（聚合执行面 = 采样线程验证）；SetEnabled 翻转 → GateFlip → 宏展开行为即时翻转；连续 N 帧快照序号守恒（交接无帧丢失） |
| 边界 | enabledOnStart = true 启动即开启；historyFrames/threadSlotCapacity 极限配置下预分配台账对账；预分配总量 ≤4MB 分解核对（PF-B/PF-C 分项）；Init <10ms 预算验证；autoExportOnShutdown = true 关停最终导出执行 |
| 异常 | **[Profiler] 采样线程异常退出检出路径（存活标志 + 帧统计冻结于最后快照——NW 同构口径，不依赖 join 阻塞检出）**；关停期导出全链超时取消链（THR-R09 序列不偏离——强制 Cancelled + Fatal 日志）；autoExport 失败 Error 日志不阻塞退出；关停残留非零 Error 日志（核账执行点）；Init OOM/线程启动失败回收路径；帧界通知丢失 N 帧兜底 |
| 并发 | SetEnabled（[Any]）与打点宏展开（[Any] 门控读）并发一致性；SetEnabled 与 GateFlip（[Game] 写点）单写者验证；EndFrameSample（[Game]）与采样线程聚合交接无竞态（TSAN 干净）；IsEnabled 与 SetEnabled 并发（原子读语义） |
| 裁剪 | **除 [Profiler] 采样线程外 std::thread 零引用**（PF-ARB-2 方案 B——采样线程创建权 = 宪法 v1.5 白名单、THR-R06 allowed_dirs 含 src/profiler/ 机读核对）；Init/Shutdown/SetEnabled/IsEnabled/BeginFrameSample/EndFrameSample 裁剪态零符号残留（PROF_GUARDED/PROF_GUARDED_EXPR 空展开/替身 false——教训① 逐调用点核查）；裁剪构建本流程整体不存在（零符号） |
| 性能 | [Game] 帧界移交微基准（微秒级）；聚合 ≤0.1ms @满容量（采样线程口径，进 M7 回归基准）；关断态 <5ns 门控微基准联动（PF-A 承载、本叶翻转面验证） |
| 合规 | 零业务模块符号（含装配回调零出现——PF-ARB-4 口径）；零 FileSystem/WriteFileBlocking 直接调用符号（最终导出经 PF-F 通道，PF-9 口径）；零事件总线直发符号（终态/预警发布归 PF-F/PF-D）；零直接 new/delete（MEM-R01）；平台宏零出现（DEP-R03）；MemTag 记账仅 Tag=Profiler（PF-ARB-1 方案 A，v1.2 枚举合规扫描） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| PFE-T1 | 采样线程空闲态策略：短自旋后挂起（混合，当前设计倾向）vs 纯挂起 vs 纯自旋 | A=混合（低延迟响应帧界通知、空闲期不烧核；代价策略参数化）；B=纯挂起（最省功耗，但唤醒延迟入帧界路径）；C=纯自旋（最低延迟，但空闲期持续占核——观测者效应放大风险） | [Game] 帧末微秒级口径、采样线程功耗、帧界通知→交换点延迟 | 倾向 A（详设 §4.1 已定"自旋/挂起策略归 internal"——本工单为参数化方向确认；A 在延迟与功耗间平衡，C 与观测者效应 ≤2% 冲突留档排除倾向） |
| PFE-T2 | 帧界通知/移交机制：原子帧序号标志 + 采样线程轮询检查（当前设计倾向）vs 信号量/条件变量唤醒 | A=原子标志轮询（零 syscall、与 <5ns 关断口径同族的无锁风格；依赖 PFE-T1 空闲策略吸收轮询成本）；B=唤醒原语（语义直白，但每次帧界 1 syscall——帧频 60~144fps 下 syscall 开销不可忽略） | 帧界通知→交换点延迟、采样线程功耗、[Game] 帧末微秒级口径 | 倾向 A（零 syscall 优先——帧界通知为每帧路径；B 留作挂起唤醒抖动实测超标时演进项） |
| PFE-T3 | 关停 join 有界超时参数：固定上限（当前设计倾向）vs 从预分配规模推导 | A=固定上限（参数单一、THR-R08 口径直查直验）；B=推导值（随配置自适应，但超时语义不可预测、回归基准口径复杂化） | THR-R08/R09 合规、§8 关停用例、关停时长 | 倾向 A（关停序可预测性优先；固定值登记进回归基准） |
