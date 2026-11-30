# Profiler 叶子详设：PF-B 收集层与线程槽管理（collection）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已回填闭合；PFA-T3 维持 PF-ARB-3 在档 waiting，裁决后按 ARB 通道回填，不阻塞编码），接口冻结，module-implementer 编码闸门开放
> 上位文档：[profiler_module_detailed_design.md](../profiler_module_detailed_design.md) v1.3 §3.1/§4.2（产生侧段）/§4.3（尾部动态注册段）/§5（溢出/槽满两行）/§6（风险①③）· 拆分：[split_L1.md](split_L1.md) §3 PF-B 行
> 依赖权威：[global_deps.md](../global_deps.md) v1.4（`profiler: [core]` 唯一权威出边）· [rules/engine_rules.yaml](../../rules/engine_rules.yaml)（banned_edges `Profiler→*`；THR-R06 allowed_dirs 含 `src/profiler/` 但线程创建唯一落位 = PF-E，本叶零线程符号）
> 宪法锚点：DEP-R01/R03/R11 · THR-R01/R03 · MEM-R01/R05/R08 · API-R01 · MemTag v1.2（**Tag=Profiler，PF-ARB-1 方案 A 落定**——预分配记账本叶执行）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈240 行（**≤500 达标，零豁免**）
> 已内化决议：**PF-ARB-1=A**（MemTag=Profiler，预分配点物理分布在本叶预分配结构内）/ **PF-ARB-2=B**（专属采样线程 [Profiler]——本叶经槽位机制服务所有线程，采样线程自身 tick 打点同样纳入收集面；除采样线程外零线程，本叶零 `std::thread` 符号）/ **PF-ARB-9=②**（导出落盘经 Core §2.9 统一 IO 投递通道——本叶禁止清单封落盘调用与 IO 通道符号）
> Core §1.1 CPU 打点划界承接：本叶为"Zone 数据聚合/统计"链的数据产生承接层（详设 §1.4 划界表第三行执行面起点）——业务打点宏（PF-A 三态①）的聚合记录内联路径落在本叶写侧；Zone 原语设施本体归 Core §2.10，本叶零重复建设。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| guardian 叶子评审 | 评审通过 | 新模块第二批叶子评审（2026-11-29，归档 MODULE2-LEAF-RELEASE.md）：无硬违规，叶内工单分流闭环（放行+批处理已回填闭合；PFA-T3 维持 PF-ARB-3 在档 waiting，裁决后按 ARB 通道回填，不阻塞编码），接口冻结，编码闸门开放 |
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

12 条业务→Profiler 显式允许观测边（Input→Profiler 回填后 13 条，PF-ARB-5 批处理在途——观测边计数演进不改变本叶结构，split_L1 在途回填注记）多线程打点的**无锁写侧承接**：per-thread 有界 SPSC 环形缓冲、线程槽惰性注册（CAS）、计数器原子累加表、溢出丢弃计数；全部 [Any] 线程可入，绝不阻塞、绝不分配（低侵入第一原则）。

### 1.2 做什么 / 不做什么

- **做**：
  - per-thread SPSC 环形缓冲实现（记录 POD {u32 zoneId; u64 startTick; u64 endTick}，trivially copyable MEM-R08、cache line 对齐隔离防伪共享、容量 = frameRecordCapacity 硬顶）；
  - 溢出策略（丢样本 + droppedSamples 单调计数）；
  - 线程槽表与惰性注册（thread_local 首次打点注册、槽表 CAS 注册兜底双线程同帧竞态、容量 threadSlotCapacity、槽满静默丢弃+计数；[Profiler] 采样线程自身 tick 打点同样经槽位纳入）；
  - 计数器独立原子累加表（[Any] fetch_add 写，交换点读侧排空接口交 PF-C——排空执行面 = [Profiler] 采样线程，PF-ARB-2 方案 B 落定）；
  - 预分配接口（Init 期一次性完成，PF-E 编排调用；记账 **Tag=Profiler**）与关停残留自检统计接口（PF-E 核账执行点的数据供给）；
  - 低侵入第一原则执行面（零锁、零堆分配、零 syscall）。
- **不做**：排空/聚合（读侧归 PF-C，本叶只暴露逐槽 SPSC 消费接口）、门控判定（宏面在 PF-A，进入本叶的调用已被门控前置覆盖）、槽位/缓冲预分配**编排动作**（Init 编排归 PF-E，内存面归本叶持有）、Zone 注册表（归 PF-C）、快照/交换（归 PF-C）。

### 1.3 允许依赖

- **层内**：PF-A（记录 POD、ZoneId、门控口径、droppedSamples 计数口径）；
- **模块级**：Core（CpuTick、原子原语、分配器——预分配记账 Tag=Profiler）。

### 1.4 禁止依赖 / 禁止调用清单

- PF-C/PF-D/PF-E/PF-F 实现符号（排空只交接口，不知聚合——split_L1 层内边集 `{PF-C→PF-B}` 单向，本叶零出边至 PF-C）；
- 业务模块一切符号（零感知调用者身份，调用方仅以 ZoneId 值语义进入——DEP-R01 兜底）；
- `std::thread` 与任何线程创建（本叶经槽位机制服务所有线程，零自建线程——PF-ARB-2 方案 B 下唯一线程面在 PF-E）；
- 事件总线（本叶不发布任何事件）；
- FileSystem/WriteFileBlocking/Core §2.9 IO 投递通道一切符号（落盘唯一接缝 = PF-F，PF-ARB-9 方案②）；
- 运行期堆分配（稳态 0/帧 MEM-R05；仅 PF-E 编排的 Init 期预分配，Tag=Profiler）；
- 平台条件编译（DEP-R03）。

### 1.5 硬红线三要素合规登记

| 硬红线 | 本叶合规行 |
|---|---|
| ① 编译期整体裁剪（PROF_GUARDED/PROF_GUARDED_EXPR v1-frozen 全 API 覆盖） | 本叶全部 API 为模块内消费面（调用点个体 = PF-A 三态① 内联路径、PF-C 排空序列、PF-E 预分配/自检编排），**零跨模块调用点**——裁剪态实现单元整体排除，无需守卫形态；跨模块调用点的裁剪安全由 PF-A 守卫面在调用点保证（教训① 核查单位 = 调用点个体：本叶与跨模块调用点的唯一交界面 = PF-A 宏展开内联路径，其裁剪态展开为空，本叶符号天然零残留） |
| ② 关断态 <5ns 单原子读门控 | 本叶无门控职责：进入本叶写侧的全部调用已被 PF-A 三态② 最前置门控覆盖（关断命中即整体返回，含 Core 原语调用点）；本叶自身零门控读重复（单门控点原则，§8 验收口径唯一化）；关断态本叶零写入、零计数递增 |
| ③ 零反向 require（DEP-R01 兜底） | 本叶零业务模块符号引用；include 图断言出边仅层内 PF-A 一条 + 模块级 Core 一条（机读 = banned_edges `Profiler→*` 通配禁令）；裁剪与否均成立 |

---

## 2. 对外公开 API 契约

> 本叶为模块内消费面（被 PF-A 宏展开内联路径 / PF-C 排空序列 / PF-E 预分配与自检编排调用），**不对外（跨模块）暴露**。契约头归属：`prof_collect_internal.h`（本叶维护）。签名级契约、零实现代码；逐 API 线程标注（THR-R01）。

```
// ── 预分配与自检（PF-E 编排调用）──
fn CollectPrealloc(frameRecordCapacity: u32,
                   threadSlotCapacity: u32) -> Result<void>   // THR-R01: [Game]（PF-E Init 编排，
                                        //  Core::Init 后、业务 Init 前）；
                                        //  per-thread 缓冲池 + 槽表 + 计数器表一次性预分配；
                                        //  OOM → Core 通用段错误码；记账 Tag=Profiler；
                                        //  稳态零堆分配前提（MEM-R05）
fn CollectResidueStats() -> CollectResidueStats            // THR-R01: [Game]（PF-E 关停自检供数）；
                                        //  { slotUsed; bufferResidue; droppedTotal; counterResidue }
                                        //  非零残留由 PF-E 判定 Error 日志（详设 §4.4）

// ── 写侧内联入口（PF-A 三态① 聚合内联路径落点）──
fn ZoneTickBegin(id: ZoneId) -> u64        // THR-R01: [Any]；取 CpuTick + 惰性槽注册检查；
                                           //  零锁零分配（进入本调用已被 PF-A 门控前置覆盖）
fn ZoneTickEnd(id: ZoneId, startTick: u64) // THR-R01: [Any]；记录 POD {zoneId,startTick,endTick}
                                           //  写入当前线程 SPSC 环；缓冲满 → 丢样本 + droppedSamples+1
fn CounterAdd(id: ZoneId, delta: i64)      // THR-R01: [Any]；计数器原子累加表 fetch_add（≤20ns）；
                                           //  未登记 id → 静默跳过 + 计数（PF-A 映射面联动）

// ── 线程槽注册（thread_local 惰性 + 槽表 CAS）──
fn ThreadSelfRegister() -> SlotIndex       // THR-R01: [Any]（IO/Physics 等任意线程首次打点触发；
                                           //  [Profiler] 采样线程同面纳入——PF-ARB-2 方案 B）；
                                           //  槽表 CAS 注册（双线程同帧竞态由 CAS 兜底）；
                                           //  槽满 → 返回无效槽 + 该线程打点静默丢弃 + 计数（§5）

// ── 读侧排空接口（PF-C 交换点序列消费；执行面 = [Profiler] 采样线程）──
fn SlotDrainOpen(slotIndex: u32) -> DrainView   // THR-R01: [Profiler]；取得该槽 SPSC 只读消费视图；
                                                //  与写侧并发安全（SPSC 单生产者契约——THR-R03 合法通道）
fn SlotDrainPop(view: DrainView) -> Record?     // THR-R01: [Profiler]；逐记录弹出（trivially copyable
                                                //  值语义）；空 → 空可选值；view 关闭前不得再开同槽
fn SlotDrainClose(view: DrainView)              // THR-R01: [Profiler]；关闭消费视图（同槽重入禁止）
fn CounterTableDrain(out: span<(ZoneId, u64)>) -> u32
                                                // THR-R01: [Profiler]；计数器表读侧排空（读后清零，
                                                //  exchange 语义）；单飞行由采样线程序列保证
                                                //  （全模块唯一排空执行面 = 采样线程，PF-ARB-2）
fn DroppedSamplesRead(slotIndex: u32) -> u64    // THR-R01: [Any]；单调计数读（FrameStats
                                                //  droppedSamples 字段数据源——单一真值源）
```

- **线程约束**：写侧 [Any]（12 条观测边（回填后 13 条）多线程业务方）；排空 [Profiler] 采样线程单飞行（THR-R03：SPSC 队列为合法跨线程通道，无界共享可变状态零出现）；预分配/自检 [Game]；THR-R01 逐 API 已如上标注。
- **ABI 稳定标记**：本叶全部 API = internal（详设 §2.7 internal 行"per-thread 缓冲布局、聚合实现"；跨模块面零暴露）；Record POD 布局 = internal（MEM-R08 trivially copyable 约束保留）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
SlotTable { 固定槽位数组[threadSlotCapacity]，槽项 = { 原子占用位;
            per-thread SPSC 环形缓冲指针; 原子<u64> droppedSamples } }
SpscRing { 预分配环形数组[frameRecordCapacity]，记录 POD { u32 zoneId;
           u64 startTick; u64 endTick }（trivially copyable，MEM-R08）；
           cache line 对齐隔离（防 12 条观测边多线程伪共享——详设 §6 风险③） }
CounterTable { 原子<u64> 累加表[zoneTableCapacity 对齐扩展]，[Any] fetch_add 写 }
DrainView { 只读消费游标（槽内 head/tail 快照） }
```

- **所有权**：全部收集结构归 Profiler（详设 §3.5）；槽表与缓冲内存面归本叶持有（预分配编排调用方 = PF-E）；[Profiler] 采样线程经槽位机制纳入收集面（自身 tick 段打点，PF-ARB-2 方案 B）；
- **生命周期**：Init 期一次性预分配（PF-E 编排，Core::Init 后业务 Init 前——RegisterZone 前置依赖同窗）；进程期稳定不回收；关停期由 PF-E 经 CollectResidueStats 供数核账（MemTag Tag=Profiler 核账执行点 = PF-E）；
- **指针/引用约束**：
  - thread_local 槽句柄仅指向槽表项，不携带业务侧任何指针/引用（记录 POD 只含 zoneId 与 tick——零感知调用者身份的结构性保证，详设 §3.5）；
  - DrainView 仅在 SlotDrainOpen→Close 窗口内有效（同槽重入禁止——采样线程序列内单飞行保证）；禁止跨 DrainView 缓存缓冲内部指针；
  - 槽满后线程打点静默丢弃：禁止延迟重试/排队（绝不阻塞业务——低侵入第一原则失败侧保障）；
- **内存记账**：收集缓冲 + 槽表 + 计数器表预分配记账 **Tag=Profiler**（PF-ARB-1 方案 A）；分项份额见 PF-E §3 预分配总量分解（全模块默认 ≤4MB）。

---

## 4. 关键时序流程

- **初始化（PF-E 编排）**：CollectPrealloc（[Game]）→ 缓冲池/槽表/计数器表一次成型 → 稳态零分配前提建立；已知线程（Game/Render/IO/Physics/[Profiler]）槽位由 Init 期注册保障优先（详设 §5 槽位满行）；
- **每帧打点写入（[Any]）**：业务打点宏（PF-A 三态①）→ ZoneTickBegin/End（per-thread SPSC 写入）/ CounterAdd（原子累加）——多线程无锁并发，TSAN 干净（§8）；
- **线程动态注册（[Any]）**：IO/Physics 线程首次打点 → thread_local 惰性注册检查 → ThreadSelfRegister → 槽表 CAS 注册（双线程同帧竞态由 CAS 兜底——详设 §4.3 尾段/§8 并发用例）；槽满静默丢弃+计数；
- **交换点排空（PF-C 调，[Profiler] 采样线程）**：逐槽 SlotDrainOpen→Pop→Close（O(本帧记录数)，容量硬顶）+ CounterTableDrain（读后清零）——排空执行面 = 采样线程（PF-ARB-2 方案 B 落定），本叶只供接口；
- **异步路径**：导出组装段读数经 PF-C 快照/注册表（本叶不直接服务 PF-F——split_L1 层内边集 PF-F→PF-C 单向）；
- **销毁（PF-E 编排）**：CollectResidueStats → PF-E 判定残留（非零 = Error 日志）→ 结构随模块整体释放。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| per-thread 缓冲溢出（记录数超 frameRecordCapacity） | 丢样本 + droppedSamples 单调计数 | **绝不阻塞业务、绝不分配**（低侵入第一原则）；连续帧溢出 = 面板容量配置错误信号（详设 §5） |
| 线程槽位满（>threadSlotCapacity） | 该线程打点静默丢弃 + 计数 | 已知线程槽位 Init 期优先保障；不崩溃 |
| 双线程同帧惰性注册竞态 | 槽表 CAS 注册兜底 | 失败方重试一次 → 仍满则静默丢弃（不阻塞） |
| 预分配 OOM（Init 期） | CollectPrealloc → Core 通用段错误码返回 PF-E | Init 失败（观测能力整体不可用，非运行期降级——预分配为稳态零分配前提） |
| CpuTick 回退/频率异常 | 依赖 Core §2.6 单调时钟契约；RELEASE 对回退记录丢弃 + 计数 | 不崩溃（详设 §5 时钟异常行，写侧执行面） |
| 计数器排空与 [Any] fetch_add 并发 | 读后清零 exchange 语义；排空窗口外增量落入下一帧 | 计数守恒（分线程核对用例 §8） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| ZoneTickBegin/End（含 SPSC 写入） | 写侧路径 ≤100ns/次（与 PF-A 三态① 合并对账 06 §3 口径） | 零锁零分配零 syscall |
| CounterAdd | ≤20ns（原子 fetch_add） | 热点外推核算 |
| 排空（SlotDrainPop 累计） | O(本帧记录数)，聚合总预算 ≤0.1ms @满容量（4096 记录/线程 × 已注册线程） | 执行面 = [Profiler] 采样线程（PF-ARB-2 方案 B；详设 §6 聚合预算行） |
| 稳态堆分配 | 0/帧 | MEM-R05 硬约束 |
| 伪共享防护 | per-thread 缓冲 cache line 隔离 | 详设 §6 风险③结构性防护 |

- **热点**：ZoneTickBegin/End（每打点两调用）、SPSC head/tail 原子推进、CounterAdd fetch_add；
- **复杂度**：写入/注册 O(1)；排空 O(n)，n = 本帧记录数；
- **压测指标**：12 观测边（回填后 13 条）全开满容量聚合 ≤0.1ms 稳定（采样线程口径）；30 分钟长跑零泄漏、droppedSamples 稳态零增长；多线程并发打点 TSAN 干净。

---

## 7. 序列化/持久化规则

- **本叶无序列化/持久化产物**（收集缓冲为纯内存态，进程期数据流：写侧→排空→聚合，不落盘）；导出 BinaryV1 逐帧记录段的**数据源**为本叶 Record POD 流（经 PF-C 排空后聚合消费），格式承载与落盘归 PF-F（§7 BinaryV1）；本叶零 FileSystem/IO 通道符号。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | SPSC 写入→排空全链守恒（记录数 = 排空数）；Zone 计时对账（golden 时钟——CpuTick 同源）；CounterAdd→CounterTableDrain 守恒（累计值 = 各线程增量之和，分线程核对）；采样线程经槽位纳入收集面验证（PF-ARB-2 方案 B 口径） |
| 边界 | 缓冲满容量截断 + droppedSamples 计数；线程槽满丢弃 + 已知线程优先保障；0 记录帧排空（空视图）；threadSlotCapacity = 1 极限配置；帧记录数恰好 = frameRecordCapacity 边界 |
| 异常 | 预分配 OOM → Init 失败路径；CpuTick 回退 RELEASE 丢弃 + 计数；DrainView 同槽重入禁止（违例断言）；槽满线程静默丢弃无阻塞验证（写侧耗时应与空载无显著差） |
| 并发 | 12 观测边模拟（回填后 13 条口径）多线程并发打点 TSAN 干净；双线程同帧惰性注册槽位 CAS 竞态；排空（采样线程）与写入（[Any]）并发 SPSC 安全（THR-R03）；CounterTableDrain 读后清零与并发增量守恒；IO/Physics 线程动态注册后正常收集 |
| 性能 | 写侧 ≤100ns/Zone、≤20ns/计数器微基准；排空 O(n) 满容量 ≤0.1ms（采样线程口径）；稳态零分配断言（分配探针）；cache line 隔离伪共享验证 |
| 合规 | 零 `std::thread` 符号（THR-R06：线程唯一落位 PF-E）；零业务模块符号（DEP-R01 兜底）；零直接 new/delete（MEM-R01）；运行期堆分配零出现（仅 Init 预分配，Tag=Profiler 记账扫描）；零 FileSystem/IO 通道符号（PF-9 口径）；平台宏零出现（DEP-R03） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| PFB-T1 | 槽表结构：固定槽位数组 + 原子占用位 CAS（当前设计）vs 原子位图 + 位扫描分配 | A=槽项数组（槽内缓冲指针/droppedSamples 就近布局，O(1) 定位，代价 threadSlotCapacity×槽项体积常驻）；B=位图+扫描（省内存，但注册路径位扫描、槽项间接寻址） | 线程动态注册路径、[Any] 打点高频路径、常驻内存分解（PF-E §3） | 倾向 A（注册低频、打点高频——高频路径零间接优先；容量默认 32，空间代价可忽略） |
| PFB-T2 | droppedSamples 记账粒度：per-thread 槽内独立计数（当前设计）vs 全局单一原子计数 | A=per-thread（FrameStats.droppedSamples 单一真值源需聚合——排空面汇总；定位溢出线程能力强）；B=全局单原子（读面简单，但高频 fetch_add 加入打点热路径、无法定位溢出来源） | FrameStats 真值源口径（详设 §2.3）、PF-C 排空汇总、溢出诊断 | 倾向 A（诊断能力 + 打点热路径零额外原子操作——写侧仅溢出时递增） |
| PFB-T3 | SPSC 缓冲容量策略：全线程统一 frameRecordCapacity（当前设计，ProfilerConfig 单值）vs 分级容量（已知线程/动态注册线程差异化） | A=统一容量（配置面单一、语义可预测；已满均匀丢弃）；B=分级（已知线程保障更优，但引入配置复杂度与不公平性争议） | ProfilerConfig 契约面（v1-evolving）、§5 槽满降级、容量配置错误信号口径 | 倾向 A（统一硬顶 + droppedSamples 单调计数已够诊断；B 留作溢出频发场景演进项） |
