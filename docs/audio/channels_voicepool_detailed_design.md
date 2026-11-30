# Audio 叶子详设：AU-3 双通道队列与 voice 池底座（channels_voicepool）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[audio_module_detailed_design.md](../audio_module_detailed_design.md) v1.2 §3.1/§3.2/§3.3/§6 常驻行/§8 并发类 · 拆分：[split_L1.md](split_L1.md) §3 AU-3 行
> 决议归档：[MODULE-BATCH-ARB11-19](../arbitration_records/MODULE-BATCH-ARB11-19.md)（AU-ARB-1=路线①、AU-ARB-4=方案 C）
> 宪法锚点：MEM-R01/R02/R05/R07 · THR-R03/R08 · API-R01（命令 POD）· Core §2.4（有界队列合规载体）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈260 行（**≤500 达标，零豁免**）
> 依赖边核对：AU-3→AU-1（split_L1 层内边集）+ 模块级 Core（SPSC/MPSC 有界队列/MemTag/句柄语义）——global_deps v1.4 一致；**Asset/Profiler 符号零引用（纯数据底座），零缺边零冲突**。
> 决议内化（工单包⑬）：AU-ARB-1=路线①（本叶双队列 = Game↔[Audio] 唯一跨线程解耦接缝——Game 掉帧不断流的领域硬约束在此闭合；命令 SPSC 单写 [Game]×单读 [Audio]）；AU-ARB-4=方案 C（**启动期一次性预分配执行点唯一落位本叶，记账 Tag=Audio，MemTag v1.2**；稳态零堆分配 MEM-R05）；**GetVoiceState 原子发布口径落位**（标量单原子/多字节镜像分档载体；Voice 表 Owner=Audio 主控 [Game]）；**MPSC 选型理由登记执行**（详设 §3.1 逐字）；deviceName 缓冲生命周期契约承载面（内部设备名缓冲归本叶预分配面）。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

全模块共享数据底座的**唯一真值源**：命令 SPSC（Game→[Audio]）、回写 MPSC（[Audio]→Game）、voice 池（混音态槽 + 提交态摘要双区布局）、状态镜像原子发布载体、droppedCommands/underrunCount 计数面、**启动期一次性预分配执行点（Tag=Audio）**。

### 1.2 做什么 / 不做什么

- **做**：
  - 双队列环形存储构建（有界容量 = AudioConfig.mixerQueueCapacity / 回写容量配置面，THR-R03 禁无界；Core §2.4 合规载体）；命令通道 SPSC（单写 [Game] AU-2 × 单读 [Audio] AU-6，顺序一致性由队列保证）；回写通道 MPSC（**MPSC 选型理由登记执行**：AU-ARB-1 路线①落定后 Core 租借形态排除，MPSC 布局保留容纳设备回调路径与混音周期路径分离回写的潜在扩围——当前单混音生产者仅用单生产者路径，等效 SPSC 子集，无运行时代价）；
  - voice 池 maxVoices 槽位预分配与代际管理（Owner = Audio，主控 [Game]）；VoiceHandle 编码载体（槽位 + 代际，校验点 = [Game] 提交点与 [Any] 查询点；混音侧无代际校验——FIFO 语义序消费）；
  - 混音态/提交态摘要**双区布局**（§3.3"跨线程裸引用共享可变混音态"结构性禁令的载体落位：混音态唯一归 [Audio] 读写；提交态摘要归 [Game] 镜像写、[Any] 读）；
  - 状态镜像原子发布字段：**标量字段单原子**（VoiceState 等 u8/u32/f32 单字宽）；**多字节 POD 镜像（SpatialParams 快照等）分档双缓冲 + 版本对**（翻转方 [Game] Update① 写、[Any] 读校验重试——Asset Record.state 原子 u8 先例，THR-R03 单写多读，无锁无撕裂）；
  - 计数面：droppedCommands（**Stats 单一真值源**，无第二口径）+ underrunCount + queuedCommands/activeVoices 读面（u64/u32 原子）；
  - TryPush/排空/回写批量写/镜像发布/镜像读**原语**（无业务语义判断——命令内容不解读，仅搬运与计数）；
  - **启动期一次性预分配执行**（voice 池 + 命令 SPSC 环形存储 + 回写 MPSC 环形存储 + clip 表，记账 **Tag=Audio**，MEM-R05 稳态零堆分配）+ Shutdown 释放面（AU-7 编排调用）；
  - 内部设备名缓冲预分配（AudioStats.deviceName string_view 视图宿主；翻转写 = AU-7 Update①/重路由路径，[Any] 读——string_view 至下次 Query 前有效契约的载体）。
- **不做**：命令语义分派（提交侧 AU-2 / 混音消费侧 AU-6）；Pinned/结算（AU-4）；混音计算（AU-5/6）；镜像推进编排与事件 Publish（AU-7）；Core EventBus/Zone 符号（归 AU-7）；线程创建/join（AU-6）；堆分配策略变体（本叶外任何叶分配面 = 结构性违规）；Asset/设备原语符号。

### 1.3 允许依赖

- 层内：AU-1（命令 POD 载荷类型/配置类型）；
- 模块级：Core（SPSC/MPSC 有界队列合规载体/MemTag/Handle 代际语义/原子原语）。

### 1.4 禁止依赖 / 禁止调用清单

- **Asset 一切符号**（纯数据底座；PCM span 由 AU-6 命令消费侧经 AU-4 窗口保证，本叶不感知）；
- Core EventBus/Zone（事件与打点归 AU-7）；Profiler 符号；
- **线程创建/join/优先级符号**（唯一线程面 = AU-6）；
- 任何业务语义判断（命令内容不解读，仅搬运与计数）；设备原语符号（AU-6 接缝）；
- 无界容器/动态扩容（THR-R03 禁无界；环形存储固定容量）；
- 稳态堆分配（预分配后全路径零堆分配，MEM-R05——分配仅发生在启动期预分配与 Shutdown 释放对，记账 Tag=Audio）。

---

## 2. 对外公开 API 契约

> 本叶为模块内数据底座（被 AU-2/AU-4/AU-5/AU-6/AU-7 调用），**不对外（跨模块）暴露**。契约头归属：`audio_channels.h`（本叶维护；公共 POD 载荷类型定义唯一点在 AU-1，本叶仅承载队列/池/镜像原语签名）。
> 签名记法：伪签名（意图级，零实现代码）。

```
// ── 预分配与释放（AU-7 Init/Shutdown 编排调用；唯一分配/释放执行点）──
fn Preallocate(cfg: AudioConfig) -> Result<void>
  // [Game]（Init 期）；一次性执行：voice 池 + 命令 SPSC 环形存储 + 回写 MPSC 环形存储
  //  + clip 表 + 内部设备名缓冲；记账 Tag=Audio（MemTag v1.2，AU-ARB-4 方案 C）；
  //  容量硬顶校验（AU3-R4）→ 超限 Result{InvalidParam}（Core 通用段，工程错误不静默）；
  //  分配失败 → Result{OutOfMemory}（Core 通用段）→ Init 失败状态上报（模块不自裁）
fn ReleaseAll() -> void
  // [Game]（Shutdown 期，AU-7 关停序末段调用）；预分配缓冲全量释放；调用前置 =
  //  [Audio] 线程已 join 终止 + 双队列已排空（前置违例 = DEBUG 断言）

// ── 命令通道 SPSC（生产侧 [Game] AU-2 × 消费侧 [Audio] AU-6）──
fn TryPushCommand(cmd: AudioCommand) -> bool
  // [Game]；O(1) lock-free；满载 = false（不阻塞不等待，THR-R08）——
  //  失败语义分派（Play/Stop/Set* 类别）由 AU-2 执行，本叶零语义判断
fn DrainCommands(limit: u32) -> span<AudioCommand>
  // [Audio]（AU-6 混音周期消费侧）；FIFO 批量出队，O(命令数)；本叶不解码命令内容

// ── 回写通道 MPSC（生产侧 [Audio] AU-6 × 排空侧 [Game] AU-7 Update①）──
fn PushWriteback(evt: AudioWriteback) -> bool
  // [Audio]；O(1)；满载 = false → 混音侧降级计数（AU-6 侧处理，不阻塞回调路径）
fn DrainWriteback(limit: u32) -> span<AudioWriteback>
  // [Game]（AU-7 Update①）；批量排空；滞后 ≤1 混音周期口径的排空面

// ── voice 池与代际（Owner = Audio 主控 [Game]）──
fn AllocVoiceSlot() -> VoiceHandle?      // [Game]（Play 提交点经 AU-2 触达）；满 = 空可选值
                                          //  （AU-2 分派 VoiceLimitReached）
fn RetireVoiceSlot(v: VoiceHandle) -> void
  // [Game]（Update① 终止结算面）；槽位回收 + 代际递增（Owner 表语义——
  //  旧 VoiceHandle 全部失效；混音侧无代际校验，FIFO 语义序）
fn ValidateVoiceHandle(v: VoiceHandle) -> bool
  // [Game] 提交点 / [Any] 查询点；O(1)；代际不符 = false
fn ReadActiveVoiceCount() -> u32          // [Any]；原子读面（activeVoices 出口）

// ── 状态镜像原子发布（翻转方 [Game] Update① 写 × [Any] 读，单写多读 THR-R03）──
fn PublishVoiceState(v: VoiceHandle, s: VoiceState) -> void
  // [Game]（AU-7 Update①）；标量字段单原子发布（u8）
fn ReadVoiceStateMirror(v: VoiceHandle) -> VoiceState
  // [Any]；O(1) 单原子读；多字节镜像分档见下
fn PublishSpatialMirror(v: VoiceHandle, sp: SpatialParams) -> void
  // [Game]（AU-7 Update①）；多字节 POD 镜像分档：双缓冲 + 版本对发布（AU3-R1，
  //  写侧翻转、读侧版本校验重试，无锁无撕裂）
fn ReadSpatialMirror(v: VoiceHandle, out: SpatialParams*) -> bool
  // [Any]；版本校验 + 拷贝读；版本撕窗口 = 重试一次后返回 false（上层降级为上帧值）

// ── 计数面（droppedCommands = Stats 单一真值源；underrunCount 混音红线计量）──
fn BumpDropped(n: u32) -> void            // [Game]（AU-2 拒绝路径触发）；u64 原子累加
fn BumpUnderrun(n: u32) -> void           // [Audio]（AU-6 混音周期触发）；u64 原子累加
fn ReadCounters() -> CountersSnapshot     // [Any]；{droppedCommands; underrunCount;
                                          //  queuedCommands} POD 值拷贝（饱和钳位，AU3-R3）

// ── clip 表（Owner 数据面；读写时序归 AU-4）──
fn ClipActiveVoiceInc(guid: Guid) / ClipActiveVoiceDec(guid: Guid) -> void
  // [Game]（AU-4 执行读写时序：激活于 Play 入队成功点、递减于 Update① 终止结算）；
  //  单写者 [Game]（AU4-R1 口径）
fn ReadClipActiveVoiceCount(guid: Guid) -> u32    // [Game]（AU-4 Busy 前置判定面）
fn LookupDeviceNameBuffer() -> string_view        // [Any]（AU-7 QueryAudioStats 出口）；
                                                  //  至下次翻转写前有效（deviceName 生命周期
                                                  //  契约载体；取严者口径在 AU-7 出口执行）
```

- **线程约束（逐原语，THR-R01）**：Preallocate/ReleaseAll/TryPushCommand/AllocVoiceSlot/RetireVoiceSlot/PublishVoiceState/PublishSpatialMirror/BumpDropped/ClipActiveVoice\* = **[Game]**；DrainCommands/PushWriteback/BumpUnderrun = **[Audio]**（AU-ARB-1 路线①）；DrainWriteback = **[Game]**（Update①）；ValidateVoiceHandle/Read\*/Lookup\* = **[Any]**（只读原子/版本校验读）。单写多读无锁面 = 状态镜像 + 计数 + SPSC 生产端；SPSC/MPSC 内部同步归 Core §2.4 合规载体。
- **ABI 稳定标记**：原语签名 = **internal（模块内契约，非跨模块 ABI）**；AudioCommand/AudioWriteback POD 载荷 = v1-evolving（只增，API-R01）；镜像分档实现 = internal（详设 §2.5"状态镜像回写策略"行）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
Channels { CommandSpsc（环形，容量 mixerQueueCapacity）;
           WritebackMpsc（环形，回写容量配置面）;
           VoicePool[maxVoices] { mixState（混音态，唯一归 [Audio] 读写）;
                                  commitMirror（提交态摘要：VoiceState 原子 u8 +
                                                SpatialParams 双缓冲版本对 +
                                                clip 引用/loop/speed 快照）;
                                  generation: u32 };
           ClipTable（clip 活跃计数 + Guid 索引，预分配）;
           DeviceNameBuffer（FixedStr64，string_view 视图宿主）;
           Counters { droppedCommands: u64 原子; underrunCount: u64 原子;
                      queuedCommands: u32 原子 } }
```

- **所有权**：全部归 AU-3 底座（模块内唯一真值源）；Voice 表 Owner = **Audio 主控 [Game]**（Core §2.1 句柄所有权语义：弱票据 + 代际校验）；混音态数据唯一归 [Audio] 读写（THR-R03：Game 侧只见镜像与命令通道——§3.3 结构性禁令的载体落位）；
- **生命周期**：Preallocate（Init 期）→ 稳态全程 → ReleaseAll（Shutdown 关停序末段，前置 = [Audio] 已 join + 队列排空）；VoiceHandle 票据生命周期 = 其代际未被递增期间；命令生命周期 = 入队至混音侧消费；回写事件生命周期 = Push 至 Update① 排空；
- **指针/引用约束**：
  - 跨线程裸引用共享可变混音态 = **结构性禁止**（§3.3；双区布局 + 镜像分档为实现落位）；
  - 禁缓存 string_view 跨 QueryAudioStats 调用（DeviceNameBuffer 翻转失效——AU-1 契约的载体侧承接）；
  - span 返回值（DrainCommands/DrainWriteback）仅限调用方消费窗口内使用，禁跨周期/跨帧持有（环形存储覆写语义）；
  - 多字节镜像读出（ReadSpatialMirror）为值拷贝，无内部指针逃逸；
- **内存**：全部启动期一次性预分配，**记账 Tag=Audio**（MemTag v1.2，AU-ARB-4 方案 C；预分配执行点唯一落位本叶）；常驻 ≤4MB（voice 池 + 双队列环形存储 + clip 表，详设 §6）；稳态全路径零堆分配（MEM-R05）。

---

## 4. 关键时序流程

- **初始化（Init，被 AU-7 编排）**：Preallocate（Tag=Audio 记账）→ 容量硬顶校验 → 全部结构就绪（稳态零分配前提）→ 返回 Result；
- **命令流时序**：AU-2 调用点 TryPush（[Game]）→ AU-6 混音周期 DrainCommands（[Audio]，FIFO）——单写单读顺序一致性由 SPSC 载体保证，无代际校验需求；
- **回写流时序**：AU-6 周期批量 PushWriteback（[Audio]）→ AU-7 Update① DrainWriteback（[Game]）→ 槽位回收（RetireVoiceSlot 代际递增）+ 镜像发布（Publish\*）——滞后 ≤1 混音周期口径在此闭合；
- **镜像发布时序**：翻转方 [Game] Update① 写（标量单原子 / 多字节版本对翻转）→ [Any] 读校验消费——Asset Record.state 原子 u8 先例口径；
- **异步**：无自有异步路径（队列载体本身即异步接缝）；
- **销毁（Shutdown，被 AU-7 编排）**：ReleaseAll（[Game]，前置断言 + 释放预分配缓冲）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Preallocate 容量超硬顶 | Result{InvalidParam}（工程错误不静默） | Init 失败状态上报，模块不自裁（AU-7 口径） |
| Preallocate 分配失败 | Result{OutOfMemory}（Core 通用段） | Init 失败状态上报，模块不自裁 |
| 命令 SPSC 满载（TryPush=false） | 返回 false；语义分派归 AU-2；droppedCommands 由 AU-2 经 BumpDropped 累计 | 提交端零阻塞（THR-R08）；Stats 单一真值源 |
| 回写 MPSC 满载（PushWriteback=false） | 返回 false → AU-6 降级处理（丢弃本轮非关键回写 + 关键终止事件下一周期重推，internal 策略） | 不阻塞 [Audio] 回调路径；终止事件最终一致性由下一周期补偿 |
| 镜像版本撕窗口（ReadSpatialMirror 校验失败） | 重试一次 → 仍失败返回 false（上层降级为上帧值） | 无锁无阻塞；读面恒成功返回（返回值语义级降级） |
| ReleaseAll 前置违例（线程未 join/队列未排空） | DEBUG 断言拦截（工程错误不静默）；RELEASE 按排空快照尽力释放 | 关停序由 AU-7 保证；断言为兜底 |
| 计数原子回绕 | u64 饱和钳位（AU3-R3，B 方案落位） | 面板显示恒有意义值 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| TryPushCommand / PushWriteback | O(1) lock-free，<1µs | 提交端/[Audio] 热路径 |
| DrainCommands / DrainWriteback | O(命令数)/O(事件数) 批量 | 混音周期内 O(待处理数)；Update① O(回写数) |
| 镜像读（标量/多字节） | O(1)，<1µs，零分配 | [Any] 高频路径 |
| 常驻内存 | ≤4MB @默认配置（64 voice + 双队列） | 详设 §6；Tag=Audio 记账 |
| 全路径堆分配 | 稳态 0（MEM-R05） | 分配仅限 Preallocate/ReleaseAll 对 |

- **热点**：SPSC 生产/消费两侧、镜像原子发布读面、计数原子累加；
- **复杂度**：单原语 O(1)；批量 O(n)；
- **压测指标**：命令 SPSC 压测（Game 单写 × [Audio] 单读 × 10^6 命令零丢失，Core §8 口径）；回写 MPSC 批量一致性（终止事件不丢不错序）；状态镜像滞后 ≤1 混音周期口径验证 + [Any] 原子发布无撕裂读取（GetVoiceState/QueryAudioStats 并发读压测）；混音执行面恒零分配断言（分配探针，联动 AU-5/AU-6）；稳态分配探针全路径零命中。

---

## 7. 序列化/持久化规则

- 本叶**无自有持久化产物**（队列/池/镜像为纯内存态；详设 §7 口径）；Core §7 schemaId 零新增；
- 环形存储内容不落盘、不转储（瞬态运行时数据）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Preallocate→稳态→ReleaseAll 全周期；命令 FIFO 顺序消费对账；回写批量 Push→Drain 一致性；镜像发布读回一致（标量 + 多字节双缓冲）；代际递增后旧句柄校验失效；计数累计与读面对账 |
| 边界 | 队列满载 TryPush=false / PushWriteback=false；队列空排空（零事件 span）；maxVoices 满槽 AllocVoiceSlot 空可选值；版本对撕窗口重试路径；单样本容量环形存储（容量=1 极值）；饱和钳位计数（注入 u64 近满值） |
| 异常 | Preallocate 超硬顶 InvalidParam；Preallocate 分配失败 OutOfMemory；ReleaseAll 前置违例 DEBUG 断言；镜像读降级返回 false 路径 |
| 并发 | SPSC 10^6 命令零丢失（Game 写 × [Audio] 读）；MPSC 批量不丢不错序；镜像单写多读无撕裂（并发读压测 + TSAN）；计数并发累加精确性（多触发源合计对账）；[Any] 读与 [Game] 发布并发一致性（Asset Record.state 先例口径） |
| 性能 | 全原语 <1µs 回归基准；稳态零分配探针（分配探针全路径挂载）；常驻 ≤4MB 断言 |
| 合规 | Asset/Profiler/EventBus/Zone 符号零引用扫描；线程创建符号零引用（唯一线程面 = AU-6）；无界容器零引用（THR-R03 机读）；MemTag 记账仅 Tag=Audio（预分配探针核账，AU-ARB-4 方案 C 合规扫描）；业务语义判断零引入（命令内容零解码——搬运面白盒核对） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| AU3-R1 | 多字节镜像发布实现选型（R2 P2-3"标量单原子/多字节镜像分档"口径的载体实现） | A=双缓冲 + 版本对（seqlock 式：写侧翻转版本、读侧校验重试，当前倾向）；B=逐字段多原子拆分（无版本对，但存在字段组撕窗口） | GetVoiceState/SetSpatialParams 镜像、AU-5/AU-6 消费面 | 倾向 A（单写多读无锁合规、撕窗口显式可降级；B 简单但 SpatialParams 12×f32 组读存在一致性窗口，违"无撕裂读取"口径） |
| AU3-R2 | VoiceHandle 编码形态 | A=槽位索引 + 代际直接编码（O(1) 校验零间接表，当前倾向）；B=独立句柄表间接层（池外再建映射） | AU-2 校验点、AU-7 结算面 | 倾向 A（voice 池即表，B 为冗余间接层；Owner=Audio [Game] 语义不变） |
| AU3-R3 | 计数饱和策略 | A=自然回绕（实现最简，面板极端场景显示异常）；B=u64 饱和钳位（CAS 累加，低频路径代价可忽略，当前倾向） | Stats 出口、AU-7 面板 | 倾向 B（u64 回绕概率极低但钳位代价近零，面板语义恒正确） |
| AU3-R4 | 预分配容量硬顶 | A=配置硬顶校验（超限 InvalidParam，工程错误不静默，当前倾向）；B=静默钳位到硬顶 | Init 失败语义、AU-7 装配 | 倾向 A（误配暴露优于静默纠正；与"工程错误不静默"总口径一致） |
| AU3-R5 | 回写 MPSC 满载丢弃策略 | A=非关键回写可丢 + 关键终止事件下一周期重推（internal 降级，当前倾向）；B=全部事件阻塞重试（违 [Audio] 实时约束，排除留档） | AU-6 回写路径、终止结算最终一致性 | 倾向 A（[Audio] 侧零阻塞硬约束优先；终止事件经下一周期补偿收敛） |

> 工单移交：AU3-R1~R5 由 engine-architecture-guardian 收集为叶子权衡工单（全部为 internal 实现面选择，不触 v1-frozen 语义与宪法面）。MPSC 选型本身**非权衡项**——AU-ARB-1 路线①落定后的既定登记（详设 §3.1 理由逐字内化），零新仲裁。
