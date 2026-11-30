# Audio 叶子详设：AU-6 专用混音线程与设备回调运行时（mixer_runtime）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[audio_module_detailed_design.md](../audio_module_detailed_design.md) v1.2 §1.1 第二落点/§4.1 启动步/§4.2 全部/§4.4 原语供给/§2.5 internal 行/§5 两行/§6 行 1-2/§8 · 拆分：[split_L1.md](split_L1.md) §3 AU-6 行
> 决议归档：[MODULE-BATCH-ARB11-19](../arbitration_records/MODULE-BATCH-ARB11-19.md)
> 宪法锚点：**AU-ARB-1=路线①（AU-6 为 [Audio] 线程创建权唯一落位）**· THR-R06（allowed_dirs 增补 `src/audio/`——engine_rules.yaml v1.5 已落账：`AudioMixerThread 专用混音线程，设备回调驱动`）· THR-R08/R09 · DEP-R03（本叶零平台宏零平台代码）· MEM-R05 + underrun 实时红线
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈330 行（**≤500 达标，零豁免**；最接近预算的叶，超限裁剪方向已预留 = 重路由拆独立 internal 子单元并在 AU-7 统计面挂账，届时再评估，非本层决策——split_L1 §3 AU-6 豁免标注口径）
> 依赖边核对：AU-6→AU-1/AU-3/AU-5（split_L1 层内边集）+ 模块级 Core（**音频输出原语接缝——AU-ARB-2 登记面**/MemTag/Result）——global_deps v1.4 一致；Asset 符号零直连（PCM 经 AU-4 窗口保证 + AU-3 载荷 span），**零缺边零冲突**。
> **编码时点约束（登记）**：Core §2.9 音频输出原语未回填（AU-ARB-2 未随⑬批决议，Core 回填时点约束保持）——**回填完成前本叶与 AU-7 不视为可编码**（NW-ARB-4 / IN-ARB-10 先例同构口径，split_L1 §1.3 已登记）。
> 决议内化（工单包⑬）：AU-ARB-1=路线①（线程标注 **[Audio]**；创建权 = 宪法 v1.5 Core 线程创建权白名单成员；驱动模型 = 设备回调驱动实时混音，与帧循环解耦；关停序归 AU-7 lifecycle、本叶仅供有界排空/join 原语——创建权 AU-6/关停序 AU-7 联动分工为决议口径）；AU-ARB-4=方案 C（实时硬约束：恒零堆分配零阻塞锁，违者按 underrun 红线追责；载体归 AU-3 Tag=Audio 账本）。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

**[Audio] 专用混音线程唯一落位**（AU-ARB-1 路线①）：线程创建与优先级配置（宪法 v1.5 白名单成员 + THR-R06 `src/audio/` 落地面）、设备回调驱动的混音周期循环（Core 音频原语接缝，AU-ARB-2）、命令 SPSC 消费、逐 voice 调 AU-5 求值、回写 MPSC 批量写、underrun/mixLoadPct 更新、设备变更检测与重路由（AU-ARB-8 默认 A 档表述登记）、有界排空/join 原语（供 AU-7 关停序调用）。

### 1.2 做什么 / 不做什么

- **做**：
  - [Audio] 线程 **spawn/关停原语**（创建权唯一落位：spawn + 线程优先级配置；join 有界超时 + 强制终止路径——供 AU-7 关停序调用的原语暴露，编排归 AU-7）；
  - **每混音周期（mixBufferMs）循环编排**：命令消费（DrainCommands，O(命令数)——voice 激活/终止/参数更新落入 VoiceMixState/CommandSnapshot）→ 调 AU-5 逐 voice 求值（PCM 只读 span 经 AU-4 Pinned 窗口保证）→ 写设备缓冲（Core 音频原语）→ underrun 计数（AU-3 BumpUnderrun）+ mixLoadPct 更新 → 回写批量写（AU-3 PushWriteback）；
  - **设备变更检测**（经 Core 原语回调）→ DeviceLost 重路由（策略细节 internal，AU-ARB-8 未决按默认 A 档"自动重路由系统默认设备"表述登记）→ 设备状态翻转回写（交 AU-7 Publish）；
  - 设备线程优先级配置（AU-ARB-2 关联登记面——Core 原语线程优先级配置项）；
  - MixComputeMs Zone 周期包裹（设施经 Core 边、调用归属 Audio→Profiler 观测边——Zone 调用点唯一落位本叶周期包裹处）。
- **不做**：关停序编排（归 AU-7 lifecycle，本叶仅提供原语）；命令提交与失败语义（AU-2）；Pinned 执行（AU-4）；镜像发布与事件 Publish（AU-3 载体 + AU-7 编排）；混音算式本体（AU-5）；**Core 音频原语实现**（AU-ARB-2 = Core 侧工单，本叶零平台宏零平台代码，DEP-R03）；EventBus Publish（设备事件经回写通道交 AU-7 发布，本叶不触总线）；命令提交侧 TryPush 写符号（AU-2 私有面）。

### 1.3 允许依赖

- 层内：AU-1（AudioConfig/错误码）、AU-3（命令消费 + 回写写侧 + underrun 载体）、AU-5（周期求值调用）；
- 模块级：Core（音频输出原语接缝——AU-ARB-2 默认表述"原语由 Core §2.9 提供"，零自行实现平台代码；MemTag；Result）。

### 1.4 禁止依赖 / 禁止调用清单

- **Asset 一切符号**（PCM 经 AU-4 窗口保证 + AU-3 载荷 span，直连 = 接缝泄漏）；
- **EventBus Publish**（设备事件经回写通道交 AU-7）；Profiler 直连打点符号（仅 MixComputeMs Zone 包裹落位，设施经 Core 边）；
- **阻塞锁与稳态堆分配**（实时硬约束：仅 lock-free 队列 + 原子计数，违者按 underrun 红线追责）；
- 命令提交侧 TryPush 写符号（AU-2 私有面）；镜像发布与 Publish 编排（AU-7）；
- **平台条件编译**（DEP-R03：`src/audio/` 白名单内亦零平台宏，设备访问全经 Core 原语——机读核对项）；
- **重路由策略自定夺**（AU-ARB-8 未决，仅默认表述登记面——策略细节 internal，行为归属不自行裁决）；
- Scene/Renderer 一切符号（DEP-R11）+ 无边即禁全集其余符号；
- 稳态堆分配（恒零；载体全归 AU-3 预分配 Tag=Audio 账本）。

---

## 2. 对外公开 API 契约

> 本叶为模块内运行时叶（**仅 AU-7 调用其生命周期原语**；周期循环由设备回调驱动、无外部调用者），不对外（跨模块）暴露。契约头归属：`mixer_runtime.h`（本叶维护）。
> 签名记法：伪签名（意图级，零实现代码）。

```
// ── 线程生命周期原语（创建权唯一落位本叶；调用方 = AU-7 [Game]）──
fn SpawnMixerThread(cfg: AudioConfig, devOpenResult: DeviceOpenOutcome) -> Result<void>
  // 调用 [Game]（AU-7 Init 转发）；[Audio] 线程创建（宪法 v1.5 Core 线程创建权
  //  白名单成员）+ 线程优先级配置（经 Core 原语配置项，AU-ARB-2 关联登记）+
  //  设备回调驱动循环挂接（Core 原语回调 → 本线程信号驱动，AU6-R1 口径）；
  //  设备打开结果（Null 后端/失败态）由 AU-7 传入，本线程按静音/正常模式分派
fn RequestDrainAndJoin(timeoutMs: u32) -> DrainJoinOutcome
  // 调用 [Game]（AU-7 关停序）；置停机位 + 唤醒 [Audio] 排空命令队列 →
  //  有界 join（THR-R08：超时 → 返回 DrainJoinOutcome{Forced}（放弃等待，**不 detach、
  //    不宣称线程已退出**——2026-11-29 收口修订：退出唯一证明 = join 成功；Forced 后
  //    Fatal 与进程级终止兜底由调用方编排面执行，App §4.5），调用方
  //  Fatal 日志——实现形态 = AU6-R4 候选）；正常路径返回 {Drained}
fn SetPausedDeviceOutput(paused: bool) -> void
  // 调用 [Game]（AU-7 关停序前置快停联动面）；输出静音门（关停期间零输出）

// ── 混音周期循环（[Audio] 内部执行，无外部调用者——设备回调驱动）──
// internal 执行面（伪签名仅登记编排结构，零跨叶调用）：
fn MixerPeriodTick()          // 仅 [Audio]；单周期编排：DrainCommands → 逐 voice 调
                              //  AU-5 MixOneVoicePeriod → AU-5 MixPeriodFinalize →
                              //  写设备缓冲（Core 原语）→ underrun/mixLoadPct →
                              //  回写批量（AU-3 PushWriteback）
fn OnDeviceCallback(request: DeviceBufferRequest) -> void
                              // 仅 [Audio]（设备回调驱动入口，AU6-R1 形态）；触发
                              //  MixerPeriodTick 或信号 [Audio] 线程（实现形态归 internal）
fn OnDeviceChangedDetected(evt: CoreDeviceEvent) -> void
                              // 仅 [Audio]；设备变更检测（Core 原语回调）→
                              //  DeviceLost 重路由（AU-ARB-8 默认 A 档：自动重路由系统
                              //  默认设备；失败 → 静音运行）→ 设备状态翻转经回写通道
                              //  交 AU-7 Publish（本叶零 EventBus 符号）
```

- **线程约束（逐原语，THR-R01）**：SpawnMixerThread/RequestDrainAndJoin/SetPausedDeviceOutput = **[Game]**（AU-7 Init/Shutdown 侧调用）；MixerPeriodTick/OnDeviceCallback/OnDeviceChangedDetected = **[Audio]**（设备回调驱动，与帧边界无绑定——详设 §4.2 零额外延迟口径：消费点 ∈ [帧 N 命令入队时刻, 下一混音周期边界]）。Core 原语回调线程是否属 Core 侧 THR-R06 白名单域 = **AU-ARB-2 待 Core 侧确认项**（IN-ARB-10 先例同构，本叶按"回调仅触发信号、混音执行恒在 [Audio] 上下文"保守表述，AU6-R1 候选 A）。
- **ABI 稳定标记**：生命周期原语签名 = internal（模块内契约）；混音周期循环/设备回调驱动模型实现形态/设备重路由策略细节 = internal（详设 §2.5）；DrainJoinOutcome = internal 值类型。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：[Audio] 线程对象 = 本叶唯一自有运行时资产（Owner = Audio，创建/关停控制权 [Game] AU-7、执行体 [Audio]）；其余数据全归 AU-3 载体（队列/池/计数）——本叶零自有长命数据副本；
- **生命周期**：线程生命周期 = SpawnMixerThread（Init 期）→ 设备回调驱动稳态 → RequestDrainAndJoin（Shutdown 关停序，AU-7 编排）→ 终止；DeviceOpenOutcome/设备状态 = Core 原语会话生命周期；
- **指针/引用约束**：
  - [Audio] 与 [Game] 间零裸共享可变态（全部经 AU-3 双队列与原子计数——§3.3 结构性禁令）；
  - 设备内部句柄不外泄（平台设备对象不外泄口径：公共面只见 deviceId/deviceName——经 AU-3 DeviceNameBuffer 视图）；
  - PCM span 仅周期求值窗口内使用（AU-4 Pinned 窗口 + 环形覆写语义）；
  - 设备回调上下文禁持有跨回调长命引用（回调驱动模型实现形态 internal，约束恒成立）；
- **MemTag v1.2**：**恒零堆分配零阻塞锁**（实时硬约束，违者按 underrun 红线追责）；线程栈与全部载体归 AU-3 预分配（Tag=Audio 账本）——本叶无自有记账条目。

---

## 4. 关键时序流程

- **启动（AU-7 Init 转发，§4.1"混音执行面启动"步）**：设备枚举/打开（AU-7 编排、经 Core 原语）→ SpawnMixerThread（[Audio] 创建 + 优先级 + 回调挂接；失败态 = Null 后端静音模式启动——全量 API 可用口径的运行时承接）；
- **稳态混音周期（设备回调驱动，与帧循环解耦——AU-ARB-1 落定后的权威驱动模型）**：
  设备回调（请求下一缓冲块）→ OnDeviceCallback → MixerPeriodTick：① DrainCommands 全部待处理命令（O(命令数)，voice 激活/终止/参数更新）→ ② 逐活跃 voice 调 AU-5 求值（PCM 只读 + 重采样 + 增益 + 空间化 + 求和）→ ③ MixPeriodFinalize（主音量 + 限幅）→ 写设备缓冲 → ④ underrun 计数 + mixLoadPct + 回写批量写（AU-3 PushWriteback）；
  **零额外延迟口径**：帧 N 提交命令于最近一个混音周期被消费（设备回调时点不定，与帧边界无绑定）；
- **设备变更时序**：OnDeviceChangedDetected → 停止输出 → DeviceLost 重路由（默认 A 档：自动重路由系统默认设备，时点 = AU6-R2 混音周期边界统一处理）→ 成功：恢复输出 + 状态翻转回写（AU-7 Publish AudioDeviceChanged）；失败：静音运行（全量 API 可用）；
- **关停（AU-7 §4.4 编排，本叶供原语）**：SetPausedDeviceOutput(true) → 全 voice 快停命令已由 AU-7 入队 → RequestDrainAndJoin（[Audio] 排空命令队列 → 有界 join；**join 成功 = 线程退出唯一证明**；超时 → 返回 Forced 结果（不 detach）+ 调用方 Fatal → 编排面触发进程级终止兜底（App §4.5，2026-11-29 收口修订））→ 设备关闭（AU-7 经 Core 原语，仅 join 确认后）；
- **销毁**：线程对象随 ReleaseAll 前置 join 终止消亡；无自有缓冲残留。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 设备丢失/拔出（DeviceLost） | 混音执行面检测 → 停止输出 → 尝试重路由系统默认设备（策略细节 internal，AU-ARB-8 默认 A 档登记）→ 状态翻转回写 → AudioDeviceChanged（AU-7 发布） | 重路由失败 → 静音运行（全量 API 可用）；短暂静音窗口可接受，不崩溃 |
| underrun（混音欠载） | 静音填充输出（AU6-R3 口径）+ underrunCount 累计（AU-3 BumpUnderrun）+ mixLoadPct 面板可见 | 不崩溃；目标 0；持续 underrun = 混音负载超限信号 |
| SpawnMixerThread 失败（线程创建/优先级配置失败） | Result 错误 → AU-7 Init 失败状态上报（模块不自裁）；可选静音降级形态由 AU-7 裁量 | 非 Fatal 路径由 AU-7 编排口径承接 |
| 关停 join 超时 | 强制终止路径（DrainJoinOutcome{Forced}）→ AU-7 Fatal 日志（THR-R08：不无限等待） | 实现形态 = AU6-R4（超时后放弃等待 + 停机位保证线程自行终止收敛） |
| 回写 MPSC 满载 | PushWriteback=false → 非关键回写丢弃 + 关键终止事件下一周期重推（AU3-R5 口径） | 不阻塞 [Audio] 回调路径 |
| Core 原语回调异常（设备层错误） | 保守处理：按 DeviceLost 路径降级（重路由/静音） | 不崩溃；错误经回写通道上报（droppedCommands/underrun 之外的设备错误计数，internal） |
| Null 后端（无设备原语/打开失败） | 静音模式运行（零输出，命令消费/求值链照常执行——全量 API 可用承接） | 非 Fatal；AU-7 Err = 状态上报口径 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 单混音周期计算 | ≤2ms @64 voice 立体声（含命令消费/编排；求值主体系归 AU-5） | mixBufferMs=10ms 实时余量；underrun=0 前提 |
| underrun | 稳态 0；任何非零计数面板可见 | 混音实时红线（音频领域等价于丢帧红线） |
| mixLoadPct | ≤50% 告警线 | 周期计算占用比（AU6-R4 统计口径） |
| 堆分配/阻塞锁 | **恒 0**（实时硬约束） | 违者按 underrun 红线追责 |
| 关停等待 | 有界（timeoutMs 配置面，THR-R08） | 不无限等待 |

- **热点函数**：命令消费分派、周期编排循环、设备缓冲写入（AU-5 求值内环为其下热点主项）；
- **性能风险点**：③ 设备回调线程优先级不足导致 OS 调度抖动（平台面，经 Core 原语线程优先级配置，AU-ARB-2 关联）；低延迟配置（mixBufferMs 下调）放大 underrun 概率（配置面权衡，面板双指标联动）；
- **压测指标**：64 voice 满载混音 @60fps × 30 分钟长跑（underrun=0 + 稳态零堆分配 + droppedCommands=0）；**设备拔插 100 次（重路由正确 + 无崩溃 + 事件派发正确）**；关停排空无残留（Shutdown 有界 join + 强制终止路径双分支）；命令风暴下 [Audio] 侧零阻塞验证；underrun 注入计数对账。

---

## 7. 序列化/持久化规则

- 本叶**无自有持久化产物**（线程/设备会话为瞬态运行时资产；详设 §7 口径）；Core §7 schemaId 零新增；
- 设备配置不落盘（设备选择为运行时行为，AU-ARB-8 策略面）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Spawn→稳态周期→DrainAndJoin 全生命周期；命令消费分派正确性（激活/终止/参数更新落槽）；周期编排三步顺序对账（消费→求值→缓冲写入）；回写批量正确（终止事件/设备状态翻转）；MixComputeMs Zone 包裹一次周期一次 |
| 边界 | mixBufferMs 极值配置；Null 后端静音模式（零输出 + 链路照常）；命令队列空周期（零消费快路径）；join 恰好超时临界；设备优先级配置失败路径 |
| 异常 | DeviceLost 重路由（成功/失败两分支 + 状态翻转回写核对）；underrun 注入（静音填充 + 计数对账）；Spawn 失败 Result 上报；join 超时 Forced 路径（Forced 返回 + Fatal 触达 AU-7 → 编排面进程级终止兜底——2026-11-29 收口修订口径）；回写满载丢弃/重推 |
| 并发 | [Audio] 单线程执行白盒核对（周期外调用 = 断言）；与 AU-3 SPSC/MPSC 联测（10^6 命令零丢失 + 回写不丢不错序）；关停竞态（关停序中迟到命令/回调安全处理）；设备拔插 100 次并发压测（无崩溃 + 事件正确） |
| 确定性 | 设备缓冲输出 golden 联测（同命令序列经本叶编排 → 与 AU-5 golden 逐位一致——编排零扰动核对） |
| 性能 | 单周期 ≤2ms 回归（64 voice 满载）；underrun=0 长跑（30 分钟 @60fps）；稳态零分配探针（[Audio] 侧全路径） |
| 合规 | **[Audio] 线程创建合规机读核对**（宪法 v1.5 白名单成员 + THR-R06 allowed_dirs 含 `src/audio/`——本叶为唯一创建点，其余六叶符号零命中）；**平台条件编译零出现**（DEP-R03 ifdef 扫描，`src/audio/` 白名单内亦零平台宏）；Asset/EventBus Publish/提交侧 TryPush 符号零引用；阻塞锁/堆分配零命中（underrun 红线追责路径扫描） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| AU6-R1 | 设备回调驱动机制实现形态 | A=[Audio] 线程阻塞于设备信号量/事件（Core 原语回调仅投递信号，混音执行恒在 [Audio] 上下文，当前）；B=混音直接在 Core 原语回调线程上下文执行（违反 [Audio] 角色口径——**随 AU-ARB-1 落定排除留档，非候选**）；C=轮询设备缓冲水位（自旋/休眠混合，延迟与 CPU 代价权衡） | AU-ARB-2 Core 回调线程归属待确认项（IN-ARB-10 先例同构）、THR-R06 口径 | 倾向 A（与 [Audio] 专用线程决议口径零歧义；Core 回调线程归属确认后 A 无需修订；C 仅在 A 信号机制平台缺陷时评估） |
| AU6-R2 | 重路由执行时点 | A=混音周期边界统一处理（检测标志置位、下一周期切换设备，当前倾向）；B=检测即切（回调路径内即时重路由） | DeviceLost 路径、AU-ARB-8 策略面 | 倾向 A（单线程周期内闭合，无双路径竞态；静音窗口 ≤1 周期可接受；行为策略归属仍随 AU-ARB-8 裁决联动，不独立预设） |
| AU6-R3 | underrun 输出填充策略 | A=静音填充（确定性 + 实现最简，当前倾向）；B=重复上一缓冲（听感连续性，但引入状态依赖，确定性对账复杂化） | underrun 红线、golden 对账 | 倾向 A（确定性优先；B 若听感验收驱动走 internal 演进 + golden 重跑） |
| AU6-R4 | join 超时强制终止实现形态 | A=超时后放弃等待（detach + 停机位保证线程自行收敛 + Fatal 日志，当前倾向）；B=无强制终止（违 THR-R08 不无限等待，排除留档） | §4.4 关停序、AU-7 编排 | 倾向 A（线程强杀不安全为平台共识；A 在停机位 + 有界排空设计下收敛性可证，测试双分支覆盖）。**2026-11-29 收口修订注记：A 的 detach 部分被取代**——放弃等待（Forced 返回）保留，但不再 detach 宣称收敛；join 成功 = 退出唯一证明，Forced 后由编排面走进程级终止兜底（App §4.5）；本行原文保留作历史记录 |
| AU6-R5 | mixLoadPct 统计口径 | A=最近单周期瞬时值（面板可解释性，当前倾向）；B=滑动 EMA（平滑但掩盖瞬时毛刺） | AudioStats 出口、告警线判定 | 倾向 A（告警线判定需要瞬时敏感值；EMA 可作 internal 附加统计后加，不改变契约面） |

> 工单移交：AU6-R1~R5 由 engine-architecture-guardian 收集为叶子权衡工单。AU6-R2 与 AU-ARB-8（未决议）联动、AU6-R1 与 AU-ARB-2 Core 回调线程归属待确认项联动——两处倾向表述不构成对 AU-ARB-2/8 的预设结论。**编码时点约束**：AU-ARB-2 Core 原语回填完成前本叶与 AU-7 不视为可编码（NW-ARB-4/IN-ARB-10 先例同构）。
