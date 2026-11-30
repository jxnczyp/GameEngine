# Audio 叶子详设：AU-2 播放控制与命令提交（play_control）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[audio_module_detailed_design.md](../audio_module_detailed_design.md) v1.2 §2.3/§3.1 提交侧/§5 四行/§8 播放控制用例 · 拆分：[split_L1.md](split_L1.md) §3 AU-2 行
> 决议归档：[MODULE-BATCH-ARB11-19](../arbitration_records/MODULE-BATCH-ARB11-19.md)（AU-ARB-1=路线①、AU-ARB-4=方案 C）
> 宪法锚点：API-R01/R04 · THR-R01/R03/R08 · MEM-R01/R05 · ASSET-R02（LoadSync 零调用点）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈240 行（**≤500 达标，零豁免**）
> 依赖边核对：AU-2→AU-1/AU-3/AU-4（split_L1 层内边集）+ 模块级 Core（Result）——global_deps v1.4 `audio: [core, asset, profiler]` 一致；**Asset 符号零直连（经 AU-4 接缝），零缺边零冲突**。
> 决议内化（工单包⑬）：AU-ARB-1=路线①（本叶全部 API [Game]，提交端与 [Audio] 混音侧解耦经 AU-3 双队列）；命令入队 = **各 API 调用点即时 TryPush 单一口径**（Update 无批量入队暂存，R2 P2-1）；GetVoiceState 原子发布口径（标量单原子/多字节镜像分档，载体 AU-3，本叶执行读面）；AU-ARB-4=方案 C（本叶零堆分配面，零 MemTag 记账条目）。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

播放控制 API 的 **[Game] 侧实现与调用点即时 TryPush 单一口径执行**：Play/Stop/SetVolume/SetSpeed/SetSpatialParams/SetMasterVolume 命令构造与入队（各 API 调用点 O(1) TryPush）、失败语义按命令类别收口（Play 被拒无句柄不置 Pinned / Stop 终态幂等 / Set* 参数不生效）、GetVoiceState 镜像读（[Any]）。本叶为详设 R2 P2-1 单一口径的**机读可核执行点**。

### 1.2 做什么 / 不做什么

- **做**：
  - **Play**（O(1)）：代际校验 → clip Ready 判定（经 AU-4 查询面）→ 命令 POD 构造 → **调用点即时 TryPush**（AU-3）→ TryPush 成功后经 AU-4 置 Pinned（入队成功点，返回句柄前）→ 返回 VoiceHandle；四失败码分派：ClipNotReady(0x000D_0003) / VoiceLimitReached(0x000D_0004) / InvalidParam（Core 通用段，句柄代际失效） / CommandQueueOverflow(0x000D_0005)——**被拒即无句柄返回、clip 不置 Pinned**（clip 已因既有活跃 voice 处于 Pinned 则维持现状）；
  - **Stop**（[Game]，终态幂等语义）：fade 后终止命令入队；句柄已失效 = 幂等成功；**TryPush 失败（队列满）= 仍幂等成功**（voice 由自然播放至 clip 时长上限 MaxDuration 终止兜底 + droppedCommands 累计 + Warn），上层无需重试；
  - **SetVolume/SetSpeed/SetSpatialParams**：命令入队，被拒 = Result{CommandQueueOverflow}（参数不生效，下一混音周期不更新）；
  - **SetMasterVolume**：全局主音量命令入队（总线深度 = AU-ARB-9，v1 单 master bus）；
  - **GetVoiceState**（[Any]）：读 AU-3 原子发布镜像（滞后 ≤1 混音周期；实时精确态在混音执行面不外泄）；
  - 命令 POD 构造与代际校验（仅 Game 提交点校验口径——混音侧按 FIFO 语义序消费，无代际校验）；
  - droppedCommands 累计**触发**（载体与单一真值源归 AU-3 计数面，出口归 AU-7 Stats）。
- **不做**：队列结构本体与环形存储（归 AU-3）；Pinned 实现与 clip 结算（归 AU-4，本叶仅调用其 Pinned 接缝）；混音侧命令消费（归 AU-6）；Update 侧镜像推进（归 AU-7）；回写 MPSC 写侧与混音态读写（AU-3/AU-6 私有面）；Asset 一切符号直连（接缝泄漏）。

### 1.3 允许依赖

- 层内：AU-1（类型与错误码）、AU-3（TryPush/镜像读/计数触发）、AU-4（Play 入队成功点置 Pinned 接缝 + clip Ready 查询面）；
- 模块级：Core（Result/Handle 语义）。

### 1.4 禁止依赖 / 禁止调用清单

- **Asset 一切符号**（经 AU-4 接缝，直连 = 接缝泄漏；LoadSync 调用点零登记，ASSET-R02 机读核对项）；
- 回写 MPSC 写侧与混音态读写（AU-3 写侧/AU-6 私有面）；
- **线程创建/join/优先级符号**（唯一线程面 = AU-6，AU-ARB-1 路线①落定分工）；
- 阻塞等待混音侧（THR-R08）；任何锁于提交路径（lock-free TryPush 外零同步原语）；
- Scene/Renderer 一切符号（DEP-R11）；ECS/Math/Animation/UI/Network/Navigation/Streaming/Localization/Editor/Profiler 直连符号（无登记边/打点归 AU-7）；
- 稳态堆分配（命令 POD 值拷贝入队，MEM-R05；本叶零 MemTag 记账条目——AU-ARB-4 方案 C 下的零分配面设计）。

---

## 2. 对外公开 API 契约

> 本叶为模块内行为叶；模块对外签名唯一定义点在 AU-1 契约底座 + AU-7 模块门面（Init/Update/Shutdown 唯一入口归 AU-7）。本叶签名 = 详设 §2.3 v1-frozen 面的**实现承接**，签名语义逐字对齐，零新增/零修改。
> 签名记法：伪签名（意图级，零实现代码）。

```
fn Play(clip: ClipHandle, desc: PlayDesc) -> Result<VoiceHandle>
  // [Game]；O(1)。时点口径（单一口径，机读可核）：命令构造与 TryPush 于**本 API 调用点**
  // 即时执行（不入 Update 暂存面）；TryPush 成功后、返回句柄前，经 AU-4 接缝置 Pinned
  // （入队成功点）。失败码分派：
  //   ClipNotReady(0x000D_0003)      —— clip 未 Ready（AU-4 查询面判定）；不排队不接续
  //   VoiceLimitReached(0x000D_0004) —— maxVoices 满（AU-3 池判定）；拒绝语义（不抢占）
  //   InvalidParam(Core 0x0001)      —— clip 句柄代际失效
  //   CommandQueueOverflow(0x000D_0005) —— TryPush 满载：无句柄返回、clip 不置 Pinned
  //      （若 clip 已因既有活跃 voice Pinned，维持现状）
  // 契约：仅入队命令（不触混音态、无 IO、无阻塞，THR-R08）

fn Stop(v: VoiceHandle, fadeOutSec: f32) -> Result<void>
  // [Game]；fade 后终止；句柄已失效 = 幂等成功（终态操作不报错）。
  // TryPush 失败（队列满）= 仍幂等成功：voice 自然播放至 MaxDuration 终止兜底 +
  // droppedCommands 累计（AU-3 计数面，Stats 单一真值源）+ Warn；上层无需重试

fn SetVolume(v: VoiceHandle, volume: f32) -> Result<void>     // [Game]；下一混音周期生效（≤1 周期滞后）；
                                                              //  TryPush 满载 = Result{CommandQueueOverflow}
                                                              //  （参数不生效）；越界钳位 [0,1]
fn SetSpeed(v: VoiceHandle, speed: f32) -> Result<void>       // [Game]；同上；钳位 0.25~4.0
fn SetSpatialParams(v: VoiceHandle, sp: SpatialParams) -> Result<void>
                                                              // [Game]；每帧追踪声源时调用；同上
fn SetMasterVolume(volume: f32) -> Result<void>               // [Game]；全局主音量（总线深度 = AU-ARB-9，
                                                              //  v1 单 master bus）；同上钳位与生效口径

fn GetVoiceState(v: VoiceHandle) -> VoiceState                // [Any]；O(1)；代际失效 → Invalid。
                                                              //  读 AU-3 原子发布镜像（滞后 ≤1 混音周期）；
                                                              //  [Any] 跨线程可见性：镜像由 [Game] Update①
                                                              //  翻转方原子发布、本 API 读（单写多读，
                                                              //  THR-R03；Asset Record.state 原子 u8 先例），
                                                              //  无锁无撕裂（标量单原子/多字节镜像分档，
                                                              //  载体实现归 AU-3/AU3-R1）
```

- **线程约束（逐 API，THR-R01）**：Play/Stop/SetVolume/SetSpeed/SetSpatialParams/SetMasterVolume = **[Game]** 专用（App 主循环直接调用）；GetVoiceState = **[Any]**（只读值语义返回，POD u8 单原子读）。跨线程调用未标注接口需走消息队列（THR-R01）；提交路径禁阻塞（THR-R08）。
- **ABI 稳定标记**：全部七签名与失败语义（Result 统一口径 + 满载按命令类别收口分派）= **v1-frozen**（详设 §2.5）；PlayDesc 参数结构 = v1-evolving（只增）；GetVoiceState 镜像滞后口径 = v1-frozen。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **本叶无自有长命数据**：命令 POD 于栈构造、值拷贝入 AU-3 命令 SPSC（所有权随入队移交队列存储）；VoiceHandle 弱票据（代际校验仅本叶提交点 + [Any] 查询点）；
- **生命周期**：命令生命周期 = 入队成功起至 [Audio] 混音侧消费止（AU-3 环形存储承载）；PlayDesc/SpatialParams 调用方临时对象走 FrameArena（MEM-R02），Audio 命令载荷为值拷贝，不持 Arena 内存；
- **指针/引用约束**：
  - 命令载荷禁含任何指针（POD 纯值，API-R01；PCM 只读 span 由 AU-4/AU-6 侧窗口保证，本叶命令仅持 ClipHandle/VoiceHandle/参数值）；
  - 禁缓存 GetVoiceState 返回值以外的任何 Audio 内部引用（句柄弱票据语义）；
  - 禁直连 Asset 符号（Ready 判定/Pinned 置位全经 AU-4 接缝）；
- **MemTag v1.2**：本叶零堆分配面（稳态与全路径，MEM-R05）；无自有记账条目（模块级约定 Tag=Audio，AU-ARB-4 方案 C；分配面唯一执行点 = AU-3 预分配）。

---

## 4. 关键时序流程

- **Play 时序（[Game]，调用点同步完成）**：代际校验（AU-3 池表）→ AU-4 clip Ready 查询 → 命令 POD 构造 → AU-3 TryPush →（成功）AU-4 置 Pinned + 池槽激活标记 → 返回句柄；→（任一失败）按四失败码分派返回，无侧效残留（TryPush 失败时池槽不占位）；
- **Stop 时序（[Game]）**：代际校验 →（失效）幂等成功返回 → 命令构造 → TryPush →（成功）完成；→（满载）droppedCommands 累计 + Warn + 仍返回成功（自然播完兜底）；
- **Set\* 时序（[Game]）**：代际校验 → 命令构造 → TryPush → 成功（下一混音周期生效）或满载拒绝；
- **GetVoiceState 时序（[Any]）**：代际校验 → 镜像原子读（AU-3）→ 返回；
- **消费侧对偶**：命令经 AU-3 SPSC 由 AU-6 于混音周期消费（FIFO 语义序）——与本叶时序仅在队列接缝交汇，无其他耦合；
- **销毁**：无自有资源（Shutdown 编排归 AU-7；本叶 Stop 全 voice 快停命令面由 AU-7 关停序调用）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| clip 未 Ready 即 Play | Result{ClipNotReady}；不排队、不阻塞、不接续 | 上层稍后重试；Animation §4.3 口径一致 |
| maxVoices 满 | Result{VoiceLimitReached}，拒绝新 Play | 不抢占既有 voice（拒绝语义 = v1-frozen）；自动策略 = AU-ARB-9 关联权衡 |
| 命令队列满载（TryPush 失败） | 拒绝该命令 + droppedCommands 累计（Stats 单一真值源）+ Warn；**按命令类别收口：Play/Set\* = Result{CommandQueueOverflow}（Play 无句柄、不置 Pinned）；Stop = 终态幂等成功（MaxDuration 自然终止兜底）** | 不阻塞提交端（THR-R08）；持续满载 = 配置信号（容量上调或命令风暴排查） |
| Play 引用失效 clip 句柄 | Result{InvalidParam}（Core 通用段）+ DEBUG 计数 | 不崩溃（代际结构性保证，MEM-R04） |
| Stop 句柄已失效/已停止 | 幂等成功（终态操作不报错） | 上层无需二次校验 |
| Set* 句柄失效 | Result{InvalidParam} | 参数不生效即终态，无重试语义 |
| 参数越界（volume/speed） | 入队前钳位（[0,1] / 0.25~4.0），不报错 | 域注释权威 = AU-1 |
| Update 漏调导致的镜像滞后异常 | 检测归 AU-7（DEBUG 断言）；本叶只读镜像，无自校验义务 | — |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Play/Stop/Set\* 单次提交 | O(1)，调用点即时 TryPush，拒绝即返回 | 详设 §6 |
| GetVoiceState | O(1) 原子读，零分配，<1µs | [Any] 高频路径 |
| 全路径堆分配 | 0（MEM-R05） | 命令 POD 值拷贝入栈→队列 |
| 阻塞 | 0（TryPush lock-free 失败即返，THR-R08） | — |

- **热点**：命令 SPSC 调用点即时入队（生产侧）、GetVoiceState 原子读；
- **复杂度**：全部 O(1)；
- **压测指标**：命令风暴注入（4× 超量 Play/Stop）→ 拒绝路径正确（含失败语义类别分派逐项核对：Play 无句柄不置 Pinned / Stop 幂等成功 / Set* 不生效）+ droppedCommands 累计对账（Stats 单一真值源逐位核对）+ 队列无泄漏；与 AU-3 SPSC 压测联动（Game 单写 × [Audio] 单读 × 10^6 命令零丢失）。

---

## 7. 序列化/持久化规则

- 本叶**无自有持久化产物**（命令为瞬态 POD；详设 §7 口径）；
- PlayDesc/SpatialParams 不落盘；上层播放器配置持久化由 App 自担（AU-ARB-10 口径）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Play 全链（校验→入队→Pinned→句柄）；Stop fade 后终止命令入队；Set* 三件入队与下一周期生效口径；SetMasterVolume 全局生效；GetVoiceState 状态迁移覆盖（Stopped/Playing/Fading）；**调用点即时入队口径验证**（Play 返回后命令于最近一个混音周期被消费，与帧边界无绑定——机读可核：Update 侧零入队符号） |
| 边界 | maxVoices 满载拒绝（VoiceLimitReached）；mixerQueueCapacity 满载拒绝三类别分派（Play 无句柄且 clip 未新置 Pinned / Stop 幂等成功且 voice 自然播完终止 / Set* 参数不生效）；volume/speed 钳位（0/1/0.25/4.0）；fade 时长 0/极值；Null VoiceHandle 全 API 安全（Invalid/幂等）；Play 于队列仅剩 1 槽位的临界入队 |
| 异常 | ClipNotReady（Loading 中 Play）；句柄代际失效 InvalidParam（clip/Voice 双句柄）；Stop 幂等（含命令被拒自然终止兜底分支）；TryPush 失败后池槽零占位（无侧效残留核对） |
| 并发 | 提交路径 [Game] 单写者口径（并发提交测试 = 装配错误，断言拦截）；GetVoiceState [Any] 并发读压测（与 AU-3 镜像发布联动，无撕裂读取） |
| 性能 | 单次提交 <1µs（回归基准）；命令风暴拒绝路径零分配探针 |
| 合规 | **LoadSync 零调用点机读扫描**（ASSET-R02）；Asset 符号零直连（接缝唯一 = AU-4）；线程符号零引用（创建/join/优先级全归 AU-6）；阻塞原语零引用（THR-R08）；banned_edges + DEP-R11 全集符号零引用扫描 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| AU2-R1 | Stop 被拒路径 Warn 噪音控制 | A=每次被拒 Warn（当前详设口径）；B=节流（同 voice 首次 Warn + droppedCommands 承载计数真值） | 日志风暴面、§5 表 | 倾向 B（语义零变化——幂等成功与兜底不变；Warn 策略归 internal，命令风暴场景日志降噪） |
| AU2-R2 | SetMasterVolume 生效通道 | A=命令入队统一通道（下一混音周期生效，与 Set* 单一口径一致，当前）；B=Game 侧原子直写主音量槽（少一周期滞后，但出现 Game 侧直写混音态的双写通道） | §3.1 单一口径、AU-3/AU-5 布局 | 倾向 A（单一口径一致性；1 周期滞后 ≤10ms 可接受；B 破坏"混音态唯一归 [Audio]"结构性禁令面） |
| AU2-R3 | Fading 态 [Any] 可见窗口 | A=接受镜像滞后下 Fading 可能被跳过（短暂态，单原子镜像口径，当前）；B=混音侧回写态细化（fade 开始/结束双事件强制镜像覆盖） | GetVoiceState 契约、AU-3 镜像面 | 倾向 A（R2 P2-3 分档口径内实现选择；滞后 ≤1 混音周期契约已明确，跳过窗口 ≤1 周期可接受；B 增回写量无契约收益） |
| AU2-R4 | Play 预检 API（CanPlay/余量查询） | A=不提供（维持拒绝语义，Stats activeVoices 经 QueryAudioStats 可查，当前）；B=v1-evolving 增补 CanPlay 预检（上层减少无效 Play 错误分支） | §2.3 v1-frozen 面（增补 API 走 v1-evolving 只增）、AU-ARB-9 满载策略面 | 倾向 A（v1 不增——拒绝语义已覆盖；B 若 AU-ARB-9 C 档优先级抢占落定后上层确有需求再随 v1-evolving 登记，不预设翻案结论） |

> 工单移交：AU2-R1~R4 由 engine-architecture-guardian 收集为叶子权衡工单。AU2-R1/R2/R3 为 internal/实现层选择（不触冻结面语义）；AU2-R4 涉及 v1-evolving 增补通道与 AU-ARB-9 关联，倾向表述不构成对 AU-ARB-9 的预设结论。
