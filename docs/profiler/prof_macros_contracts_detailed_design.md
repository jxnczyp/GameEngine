# Profiler 叶子详设：PF-A 打点宏与裁剪守卫契约（prof_macros_contracts）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已回填闭合；PFA-T3 维持 PF-ARB-3 在档 waiting，裁决后按 ARB 通道回填，不阻塞编码），接口冻结，module-implementer 编码闸门开放
> 上位文档：[profiler_module_detailed_design.md](../profiler_module_detailed_design.md) v1.3 §1.4/§1.5/§2.1/§2.2/§2.6/§2.7 · 拆分：[split_L1.md](split_L1.md) §3 PF-A 行
> 依赖权威：[global_deps.md](../global_deps.md) v1.4（`profiler: [core]` 全图唯一权威出边）· [rules/engine_rules.yaml](../../rules/engine_rules.yaml)（dag_edges：12 条业务→Profiler 显式允许观测边（Input→Profiler 回填后 13 条，PF-ARB-5 批处理在途；Editor/App 两行顶层消费边不在观测边计数之列）· banned_edges `{from: Profiler, to: "*"}` 通配禁令）
> 宪法锚点：DEP-R01/R03/R09/R11 · THR-R01/R03 · MEM-R01/R05/R08 · API-R01/R02/R04 · MemTag v1.2（**Tag=Profiler，PF-ARB-1 方案 A 落定**——本叶零分配面，记账空转）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈230 行（**≤500 达标，零豁免**）
> 已内化决议：**PF-ARB-1=A**（MemTag=Profiler）/ **PF-ARB-2=B**（专属采样线程 [Profiler]，宪法 v1.5 THR-R06 allowed_dirs 增补 `src/profiler/`，04 §2.1 增角色——本叶零线程符号）/ **PF-ARB-9=②**（导出落盘经 Core §2.9 统一 IO 投递通道，Core 侧已同批回填、编码就绪——本叶零落盘符号）；PF-ARB-3（裁剪态机读口径）为在档待确认项，本档引用不预设结论（PF-ARB-lessons 教训②）
> Core §1.1 CPU 打点划界承接：详设 §1.4 前置项已落档——Zone 原语设施归 Core §2.10（业务→Core 边承载）、业务打点调用归属业务→Profiler 观测边、聚合/统计/导出归 Profiler；本叶即"业务打点调用的唯一宏承载面"，三态① 双通道并存口径在本叶展开。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| guardian 叶子评审 | 评审通过 | 新模块第二批叶子评审（2026-11-29，归档 MODULE2-LEAF-RELEASE.md）：无硬违规，叶内工单分流闭环（放行+批处理已回填闭合；PFA-T3 维持 PF-ARB-3 在档 waiting，裁决后按 ARB 通道回填，不阻塞编码），接口冻结，编码闸门开放 |
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

Profiler 全部跨模块调用点的 **v1-frozen 契约承载面**（split_L1 定位逐字）：三态打点宏展开语义、非宏守卫宏、ZoneId 值类型与 RegisterZone 入口转发契约、运行关断门控（单原子读 + 门控字）、错误码 0x0010 段映射、FrameStats/ZoneReport 等值类型 POD 定义。

### 1.2 做什么 / 不做什么

- **做**：
  - **三态宏展开语义实现**（v1-frozen）：① 正常构建 = Core §2.10 Zone 原语调用 + Profiler 聚合记录内联路径（双通道并存，详设 §1.4）；② 运行关断 = 展开最前置 **1 原子读 + 1 分支**（<5ns 全程，Core §2.10 原语调用点与聚合内联路径一并被跳过——关断态 Core 打点缓冲空段降级口径在本叶承载）；③ 编译裁剪 = 仅落 Core §2.10 原语符号，零 profiler 符号残留；
  - **PROF_GUARDED / PROF_GUARDED_EXPR 守卫宏**（v1-frozen）：void 语境空展开 / 值语境替身表达式，覆盖全部跨模块非宏 API 调用点个体（详设 §2.2）；
  - **门控原子字**：读点 = 打点宏展开最前置（[Any]）；写点唯一 = PF-E SetEnabled 原子翻转（本叶仅暴露翻转接缝）；
  - **RegisterZone 入口转发契约**：契约形态与 0x0010_0003 错误映射在本叶，登记动作本体归 PF-C 注册表；
  - **错误码 0x0010 段映射**（0001 ExportFailed / 0002 NotEnabled / 0003 ZoneTableFull / 0004 ExportInProgress）；
  - **值类型 POD 定义**（v1-evolving 字段只增）：ZoneId、FrameStats、ZoneReport、ProfilerConfig、BudgetEntry、ExportFormat、PerfBudgetBreach 载荷、ProfileExportFinished 载荷。
- **不做**：打点记录写入（PF-B）、登记表/聚合/快照实现（PF-C）、查询实现（PF-D）、Init/Shutdown 会话与线程面（PF-E）、导出组装与投递（PF-F）；**不做任何堆分配（零分配面）**；不做 Core §2.10 Zone 原语设施本体（详设 §1.2 划界）。

### 1.3 允许依赖

- **层内**：零出边（纯契约底座，split_L1 层内边集唯一零出边叶）；
- **模块级**：Core（Zone 原语设施 §2.10——三态① 展开落点、Result/错误码通用段 0x0001、CpuTick 值类型）；
- **被依赖面**：12 条业务→Profiler 显式允许观测边（回填后 13 条）业务方 + App/Editor 顶层消费边的**唯一 include 面**（prof_macros.h）。

### 1.4 禁止依赖 / 禁止调用清单

- 业务模块一切符号（DEP-R01 兜底：profiler 零反向 require，本叶零感知调用者身份——调用方仅以 ZoneId 值语义进入，无反向类型面）；
- PF-B~PF-F 任何 internal 实现符号（本叶零层内出边）；
- `std::thread` 与任何线程创建（唯一线程面 = PF-E，PF-ARB-2 方案 B）；线程创建符号扫描零出现；
- FileSystem/WriteFileBlocking/Core §2.9 IO 投递通道一切符号（落盘唯一接缝 = PF-F，PF-ARB-9 方案②）；
- 平台条件编译（DEP-R03：时钟/线程/文件原语全部经 Core 注入，本叶无 `#ifdef _WIN32` 类字样）；
- 直接 new/delete（MEM-R01；本叶零分配）。

### 1.5 硬红线三要素合规登记（本叶 = 裁剪安全形态唯一承载面）

| 硬红线 | 本叶合规行 |
|---|---|
| ① 编译期整体裁剪（PROF_GUARDED/PROF_GUARDED_EXPR v1-frozen 全 API 覆盖） | 本叶即裁剪安全形态唯一实现面：三态宏 ③ 裁剪态仅落 Core §2.10 原语符号；守卫宏裁剪态空展开/替身值。**核查单位 = 调用点个体而非宏种类**（PF-ARB-lessons 教训①）：全部跨模块调用点逐一登记裁剪态形态——PROF_ZONE/PROF_COUNTER/PROF_FRAME_MARK（§2.1 三态）+ RegisterZone（§2.3 行）/Init/Shutdown/SetEnabled/IsEnabled/BeginFrameSample/EndFrameSample（§2.3 守卫接缝行，替身见各行）/Query*（§2.4 类型替身行）/ExportProfile（§2.4 Result 替身行）——无一遗漏；宏头保留下业务→Profiler include 边仍为合法显式允许边，DEP-R01 无豁免口径。三态③ 与"全空展开"备选的联动留档 = PF-ARB-3 候选面（详设 §2.2 注），本档不预设裁决结论 |
| ② 关断态 <5ns 单原子读门控 | 门控字读点 = 三态② 展开最前置：1 原子读 + 1 分支（<5ns 全宏展开全程，含 Core §2.10 原语调用点一并跳过），零堆分配/零 syscall/零锁；R2 P2-2 落定口径（弃"≤Σ原语开销 <100ns"备选）；门控字独立 cache line 对齐（防与观测边多线程写侧伪共享，PFA-T1 权衡点）；写点唯一 = PF-E SetEnabled |
| ③ 零反向 require（DEP-R01 兜底） | 本叶零业务模块符号引用；include 图断言出边仅 Profiler→Core 一条（机读 = banned_edges `Profiler→*` 通配禁令 + dag_edges `{from: Profiler, to: [Core]}`）；裁剪与否均成立（裁剪态宏头保留、仅落 Core 原语符号，业务→Profiler 边合法性不受裁剪影响） |

---

## 2. 对外公开 API 契约

> 本叶是全模块**唯一跨模块契约头**（prof_macros.h）；PF-B~PF-E 消费本叶类型与守卫形态，PF-E 消费门控写接缝。签名级契约、零实现代码；逐 API 线程标注（THR-R01）与裁剪态形态逐个登记（教训① 核查口径）。

```
// ── 值类型（v1-frozen 面 + v1-evolving 只增通道）──
type ZoneId = u32                                          // v1-frozen；API-R01 值语义；0 = 无效 id（裁剪态替身）
type FrameStats { u32 frameIndex; f64 frameMs;
                  u32 zoneRecordCount; u32 droppedSamples; // 单一真值源（Input §2.5 对账同构）
                  u32 threadSlotUsed; u32 zoneRegistered } // v1-evolving：字段只增
type ZoneReport（不可变聚合树视图，zoneId→耗时/次数/计数）   // v1-evolving：字段只增；句柄形态见 PF-D/PF-C
type ProfilerConfig { u32 frameRecordCapacity=4096; u32 zoneTableCapacity=256;
                      u32 threadSlotCapacity=32; u32 historyFrames=600;
                      bool enabledOnStart=false; span<BudgetEntry> budgets;
                      bool autoExportOnShutdown=false }    // v1-evolving；实现归属 PF-E（§2.3）
type BudgetEntry { u32 metricId; f64 warnValue }           // v1-evolving（POD；值拷贝登记契约见 PF-D）
type ExportFormat { BinaryV1 }                             // v1-evolving；实现归属 PF-F
事件载荷 PerfBudgetBreach { metricId: u32; value: f64; warnValue: f64 }        // v1-evolving POD
事件载荷 ProfileExportFinished { ok: bool; path; code: ErrorCode }             // v1-evolving POD

// ── 三态打点宏（v1-frozen 展开语义）──
宏 PROF_ZONE(id)             // THR-R01: [Any]；RAII 作用域打点（嵌套 ≤32，Core §2.10 同口径）；
                             //  裁剪态形态：展开 = 仅 Core §2.10 Zone 原语（③，零 profiler 符号）；
                             //  运行关断态：最前置门控原子读命中即整体返回（②）
宏 PROF_COUNTER(id, delta)   // THR-R01: [Any]；计数器聚合（DrawCall/实体数/队列深度）；
                             //  裁剪态形态：同 ③；运行关断态：同 ②
宏 PROF_FRAME_MARK()         // THR-R01: [Game]；帧界标记（App 于 EndFrameSample 内隐式使用，
                             //  不对外直接暴露调用点——列于 ABI 总表备导出解析）；
                             //  裁剪态形态：同 ③；运行关断态：同 ②

// ── 非宏守卫宏（v1-frozen；与打点宏同头，同受 PF-ARB-3 机读口径约束）──
宏 PROF_GUARDED(call_expr)              // THR-R01: [Any]（跟随被守卫调用点线程属性）；
                                        //  非裁剪态 = call_expr 原样；裁剪态 = 空语句（零符号零残留）
宏 PROF_GUARDED_EXPR(call_expr, fallback)// THR-R01: [Any]（同上）；非裁剪态 = call_expr 原样；
                                        //  裁剪态 = fallback 替身表达式（调用点分支/赋值结构保持合法编译）
// 守卫覆盖面（调用点个体逐一登记，落位叶见括号）：
//   Init（PF-E，替身 Result<void>{}）/Shutdown（PF-E，空）/SetEnabled（PF-E，空）/
//   IsEnabled（PF-E，替身 false）/BeginFrameSample/EndFrameSample（PF-E，空）/
//   RegisterZone（本叶 §2.3 行，替身 ZoneId{0}）/QueryFrameStats（PF-D，替身 FrameStats{}）/
//   QueryZoneReport（PF-D，空句柄）/QueryCounterValue（PF-D，替身 0）/
//   QueryFrameHistory（PF-D，空 span）/ExportProfile（PF-F，替身 Result<void>{}）
// 模块内部自调用不经守卫（守卫只为跨模块调用点服务——详设 §2.2）

// ── RegisterZone 入口转发契约（v1-frozen 签名；登记动作本体归 PF-C）──
fn RegisterZone(name: string_view) -> ZoneId   // THR-R01: [Game]（业务模块 Init 期登记窗口）；
                                               //  本叶承载契约形态与错误映射：转发 PF-C
                                               //  ZoneRegisterBody → 表满映射 0x0010_0003；
                                               //  ZoneId 值语义 u32（API-R01）；注册表启动期只增、
                                               //  进程期稳定不回收（非 Handle<T>，无代际需求）；
                                               //  裁剪态调用形态：PROF_GUARDED_EXPR(
                                               //  RegisterZone(name), ZoneId{0})——替身 0 为
                                               //  无效 id，裁剪态打点宏同空展开，无悬空 id 产生

// ── 门控字接缝（internal；本叶唯一可变状态）──
fn GateEnabledRead() -> bool      // THR-R01: [Any]；1 原子读；仅由三态②宏展开最前置与
                                  //  IsEnabled 消费；非跨模块 API（不经守卫，实现单元随裁剪整体排除）
fn GateFlip(v: bool)              // THR-R01: [Game]（PF-E SetEnabled 调用，原子翻转）；
                                  //  写权限唯一面——PF-B~PF-F 禁止触碰（split_L1 PF-E→PF-A 边唯一承载）
```

- **线程约束**：门控字 = 原子 bool（写 [Game] 单写者 / 读 [Any]，THR-R03 可见性契约）；打点宏 [Any]（12 条观测边（回填后 13 条）来自 Game/Render/Job worker/IO/Physics 多线程业务方，多线程无锁承接见 PF-B）；RegisterZone [Game] 启动期单线程窗口（业务 Init 期）。
- **ABI 稳定标记**：三态宏展开语义/ZoneId/RegisterZone/守卫宏展开语义 = **v1-frozen**（详设 §2.7 总表 v1-frozen 各行）；FrameStats/ZoneReport/ProfilerConfig/BudgetEntry/ExportFormat/事件载荷 = v1-evolving（只允许新增）；门控字读写接缝 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
GateWord { atomic<bool> enabled }         // 本叶唯一可变状态；独立 cache line 对齐隔离
                                          // （防与 12 条观测边多线程写侧伪共享——详设 §6 风险③联动；
                                          //  布局方案权衡 = PFA-T1，§9）
```

- **所有权**：门控字归 PF-A；写权限唯一 = PF-E SetEnabled（读点 = 全部三态②宏展开 + IsEnabled）；值类型 POD 无状态所有权（值语义传递，API-R01）；
- **生命周期**：门控字 = 进程期静态存储（Init 前即存在，出厂值 false = 关断态，零构造时序依赖）；ZoneId 值生命周期 = 进程期（注册表进程期不回收——PF-C §3 承载；业务侧值缓存合法，API-R06 不适用）；
- **指针/引用约束**：
  - 禁止持有调用方任何指针/引用：RegisterZone 仅以 string_view 值拷贝进 PF-C 注册表（登记动作本体侧约束）；budgets span 不保留（值拷贝登记契约在 PF-D 承载，本叶仅类型定义）；
  - ProfilerConfig.budgets span 生命周期契约（R2 P2-4）：Init 期一次性值拷贝登记，调用方允许栈上临时 span，Init 返回后源 span 即可失效——该契约的执行面在 PF-D/PF-E，本叶仅在类型注释承载；
  - 零跨模块句柄进出（本叶 API 全部值类型/string_view/span 只读）；
- **内存记账**：本叶零分配面（Tag=Profiler 记账空转）；MEM-R08（记录 POD trivially copyable）的 POD 定义在本叶（FrameStats 等），记录 POD 本体在 PF-B §3。

---

## 4. 关键时序流程

- **初始化**：本叶无 Init/Shutdown（纯契约底座，零构造时序依赖）；门控字出厂 false（关断态）即 §6 零开销口径的编译期保证位；Init 会话时序见 PF-E §4.1；
- **三态展开判定**：纯编译期分支（构建选项），无运行时时序——① 正常构建展开 = Core §2.10 原语 + 聚合记录内联路径（内联路径落点 = PF-B ZoneTickBegin/End/CounterAdd，双通道并存详设 §1.4）；② 运行关断 = 最前置 GateEnabledRead + 分支整体返回；③ 编译裁剪 = 仅 Core §2.10 原语；
- **运行关断门控时序**：业务打点 → GateEnabledRead（1 原子读）→ 关断命中 → 整体返回（Core 原语调用点与聚合内联路径一并跳过，<5ns 全程）；关断态联动 = Core 打点缓冲零输入 → 崩溃报告打点尾部空段降级（口径知会 Core = PF-ARB-7③，详设 §2.2②）；
- **SetEnabled 翻转接缝**：PF-E SetEnabled → GateFlip（原子写）→ 此后宏展开读点即刻生效（THR-R03 可见性）；SetEnabled(true) 重启聚合无状态重建（详设 §5）；
- **RegisterZone 转发时序**：业务 Init（[Game]）→ 守卫宏（非裁剪态）→ 本叶转发 → PF-C ZoneRegisterBody → 成功返回 ZoneId / 表满 0x0010_0003；
- **销毁**：无（静态契约面随进程结束）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| RegisterZone 转发失败（PF-C 注册表满） | 映射 0x0010_0003 返回调用方 | 已登记 ZoneId 全部不受影响；不崩溃 |
| 裁剪态业务调用点使用替身 ZoneId{0} 继续打点 | 打点宏同空展开（③ 无聚合内联路径），无效 id 无消费面 | 无悬空 id 产生（详设 §2.2 替身口径） |
| 运行关断态下 Core 打点缓冲空段（崩溃报告尾部依赖） | 本叶三态② 声明承载：消费侧按空段渲染，无缓冲回填/旁路喂入 | 口径知会 Core = PF-ARB-7③；开启态恢复即恢复正常尾部 |
| 守卫宏替身值导致调用点分支结构变化 | PROF_GUARDED_EXPR 替身表达式保证赋值/分支结构合法编译（IsEnabled 替身 false 案例——详设 §8 合规用例） | 编译期验证，无运行时路径 |
| 门控字读/写并发撕裂 | 原子 bool（THR-R03），零撕裂结构保证 | — |
| 未登记 ZoneId 打点 | 打点宏内联路径静默跳过 + 计数（映射面在本叶，计数落 PF-B） | 已登记 Zone 全部不受影响 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 关断态门控（GateEnabledRead + 分支） | **<5ns 全宏展开全程**（含 Core §2.10 原语调用点被跳过），零堆分配/零 syscall/零锁 | 人工硬约束②首要验收项（R2 P2-2 口径）；独立微基准用例（§8） |
| 三态① Zone 打点展开 | ≤100ns/次（含 Core §2.10 原语开销） | 06 §3 CPU Zone 口径 |
| 三态① 计数器展开 | ≤20ns（原子 fetch_add） | 热点外推核算 |
| 嵌套深度 | ≤32（与 Core §2.10 同口径，超深由设施侧截断） | Core §2.10 联动 |
| 裁剪构建差 | 裁剪 vs 非裁剪（关断态）帧时间差 ≤ 测量噪声 | 编译期零残留的运行侧验证 |

- **热点**：GateEnabledRead（每打点调用最前置，全引擎最高频原子读之一——独立 cache line 隔离为结构性防护）；
- **复杂度**：全部宏展开 O(1)；
- **压测指标**：关断态打点微基准 <5ns（全宏展开全程口径，独立基准用例进 M7 回归）；开启态 ≤100ns/Zone 与 06 §3 对账；裁剪构建符号扫描零残留（含守卫宏调用点面）。

---

## 7. 序列化/持久化规则

- **本叶无序列化/持久化产物**（纯契约面 + 门控字静态存储）；FrameStats/事件载荷等 POD 的持久化消费面 = 导出 BinaryV1（PF-F §7）与 Core §7 schemaId 登记（0x0005 = PF-ARB-6 文档工单在途），本叶仅承载字段定义。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 三态① 展开对账（Core 原语调用 + 聚合内联路径双通道并存验证——详设 §1.4）；RegisterZone 转发全链（契约形态→PF-C 登记→ZoneId 返回）；IsEnabled 与 GateEnabledRead 一致性 |
| 边界 | 嵌套深度 32 透传（设施侧截断验证）；未登记 ZoneId 静默跳过 + 计数；ZoneId{0} 无效 id 语义（无消费面）；门控字出厂 false（关断态）验证 |
| 异常 | RegisterZone 表满 → 0x0010_0003 映射；关断态全宏展开整体跳过验证（Core 原语调用点零输入——崩溃报告打点尾部空段降级联动验证，§2.2②/详设 §5）；SetEnabled 翻转后宏展开行为即时翻转 |
| 并发 | 多线程并发打点宏展开 TSAN 干净（12 条观测边模拟，回填后 13 条口径）；GateEnabledRead（[Any] 多读者）与 GateFlip（[Game] 单写者）并发一致性（THR-R03）；门控字独立 cache line 隔离伪共享验证 |
| 裁剪 | **裁剪态打点宏展开零 profiler 符号（产物符号扫描=0，仅落 Core §2.10 原语符号——业务→Core 边合法性）**；**非宏 API 裁剪态零符号残留（RegisterZone 主案例：替身 ZoneId{0}；同批覆盖 SetEnabled/IsEnabled（替身 false）/Init/Shutdown/BeginFrameSample/EndFrameSample/Query*/ExportProfile 全部非宏调用点——教训① 全覆盖核查）**；PROF_GUARDED_EXPR 替身值分支结构合法编译；宏头保留下 include 图校验通过（DEP-R01 无豁免口径）；裁剪/非裁剪构建帧时间差 ≤ 噪声 |
| 性能 | 关断态微基准 <5ns（全宏展开全程口径）；开启态 ≤100ns/Zone、≤20ns/计数器对账 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| PFA-T1 | 门控字布局：独立 cache line 对齐原子 bool（当前设计）vs 与其他模块级控制位合包一个 cache line | A=独立行（读路径最热、结构性防伪共享，代价 1 条 cache line 浪费）；B=合包（省空间，但观测边高频写侧可能引发伪共享拖慢门控读——与 <5ns 预算冲突风险） | §6 关断态 <5ns 微基准、观测边多线程打点路径 | 倾向 A（<5ns 为人工硬约束②，隔离优先于空间；B 留作内存审计告警时复评项） |
| PFA-T2 | 守卫宏替身表达式承载形态：直接替身表达式（当前设计）vs 统一替身常量封装层 | A=直接替身（展开透明、§8 裁剪用例直查调用点）；B=封装层（替身单点维护，但引入间接层、符号扫描口径复杂化） | 裁剪态调用点编译、§8 裁剪用例、PF-ARB-3 机读断言扫描面 | 倾向 A（透明性优先，扫描口径唯一化） |
| PFA-T3 | 三态③ 裁剪态展开口径（仅落 Core 原语 vs 全空展开备选）——**触及 v1-frozen 宏语义面，不预设结论** | 在档 = PF-ARB-3 候选面（详设 §2.2 注 + §9 PF-ARB-3 行）：默认表述 = 仅落 Core 原语符号；备选 = 全空展开（守卫宏两套口径天然兼容，仅改 ③ 展开描述） | 三态③ 展开语义（v1-frozen）、PF-ARB-3 机读断言、业务→Core 边合法性 | **不预设**（PF-ARB-3 为机读面确认项，登记待 guardian/仲裁确认；PF-ARB-lessons 教训②口径——未放行不写入默认采纳） |
