# Network 叶子详设：NW-4 收发执行线程（io_worker）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**（待 engine-architecture-guardian 叶子评审）
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[network_module_detailed_design.md](../network_module_detailed_design.md) v1.3 §3.2 / §3.3 / §4.2（[Network] 块全部）/ §4.3 / §4.4（线程段位）/ §5（收发面异常行）/ §6 / §8（并发类）· 拆分：[split_L1.md](split_L1.md) §3 NW-4 行（**叶子表唯一权威**）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈**360 行**（**≤500 达标，零豁免**）
> **硬红线合规行（DEP-R10 UE 复制层禁对标禁令，逐叶登记）**：本叶零自动实体复制、零快照同步、零属性同步设计；零 FRepLayout/ReplicationGraph/快照复制任何对标引用；零 ecs/scene 符号（banned_edges `Network→ECS/Scene`，DEP-R10；**THR-R04 精神延伸：收发面触碰任何上层对象即违例**——IO 产物一律经队列交 Game 消费，收发面只见字节块）；业务消息 schema/大厅匹配/加密落地/语音/自动重连/网络模拟器/会话录制零出现（§1.2 十条禁项承接见 §1.4/§8）
> **决议内化（工单包⑮ + NW-ARB-9，2026-11-29）**：**NW-1=路线① 本叶即落定主体**——[Network] 自建专用收发线程：线程标注 [Network]、创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/network/`（engine_rules.yaml 已核对登记）、驱动模型 = tick 驱动收发、**零 Job 提交**、关停序对齐 04 §2.1（join 有界超时归本叶、编排归 NW-8）· NW-2=C MemTag=Network（**池载体唯一归属本叶**，对象经 Core PoolAllocator 语义回收）· NW-3=A（可靠层/后端经调用编排，零形态直触）· NW-4=A（socket 能力经 NW-7 唯一接缝——**本叶零平台符号**）· App→Network 入边已登记静态依赖边（NW-ARB-9）· 分片阈值/排空口径：本叶为分片执行编排面（阈值判定口径归 NW-5/NW-3）、接收 MPSC 排空唯一执行点在 NW-3（本叶仅供排空端点）· 错误码 0x000F 段引用登记（NW-ARB-8）
> MemTag：Tag=Network（NW-2 方案 C 落定）——本叶为池载体唯一归属叶，全部实体记账 Tag=Network
> 依赖权威核对：global_deps.md v1.4 `network: [core, profiler]` ≡ engine_rules.yaml dag_edges；**本叶模块级仅落 Core**（SPSCQueue/MPSCQueue/EventBus/PoolAllocator；Profiler 零引用）；层内边集 = {NW-4→NW-1, NW-4→NW-5, NW-4→NW-6, NW-4→NW-7}（split_L1 §4 权威，核对一致；NW-2/NW-3→NW-4 为 Game 侧端点消费边，本叶反向零符号）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

**[Network] 自建专用收发线程本体**（NW-1 路线①落定）：线程创建/启动/tick 循环（1/tickRateHz）/有界 join 关停/原子存活标志；跨线程通道实体所有权（每连接发送 SPSC / 每会话接收 MPSC / Game→收发面命令队列）；缓冲池载体（发送/接收帧缓冲 + 重组池）；每 tick 编排（泵发送 SPSC → NW-6/NW-5 打包 → NW-7 send；NW-7 recv → NW-5 解帧 → NW-6 去重/重组推进 → 入接收 MPSC）；连接状态机**唯一权威**（迁移判定）与只读镜像原子发布、ConnectionStateChanged 事件发布。与帧循环解耦的线程本体。

### 1.2 做什么 / 不做什么

- **做**：
  - 线程生命周期原语（创建权 = 宪法 v1.5 白名单成员；join 有界超时 THR-R08，**join 成功返回 = 线程退出唯一证明；超时未确认退出 → 本原语返回失败，Fatal 日志与进程级终止兜底由编排面执行（ProcessTerminate(3)，App §4.5——2026-11-29 收口修订，取代"超时强制终止路径"表述：强制终止/放弃等待均不能证明线程已退出）**；**存活标志原子检出与有界 join 双路径**——R2/建-4，异常退出不依赖 join 阻塞检出）；
  - tick 循环排程与逐连接轮询分帧策略（internal，顶层详设 §6 风险点②）；
  - 队列/池实体与预分配入口（供 NW-8 Init 调用——**预分配执行编排归 NW-8、池载体唯一归属本叶**，split_L1 落位段）；
  - 命令队列消费（Listen/Connect/Disconnect 执行确认回流）；
  - 状态机迁移判定与镜像原子发布 + 事件经 Core 总线发布（DEP-R09 单向发布者）；
  - ACK/重传统计回收面（rttMs/retransmitCount 供镜像，源头 NW-6 采样）；
  - 异常帧隔离（校验失败丢弃 + 计数，连接粒度隔离不崩溃）；socket 操作超时上界执行（THR-R08 同源精神）。
- **不做**：线格式编解码实现（调 NW-5）、可靠层状态机本体（调 NW-6）、socket/Loopback 具体收发实现（调 NW-7）、Game 侧 API（NW-2/NW-3——反向不可见）、Init/Shutdown 编排与 MemTag 核账（NW-8）、收发面触碰任何上层对象与业务回调（§3.4 结构性禁令）。

### 1.3 允许依赖

- **层内**：NW-1（帧类型/状态枚举/Config）、NW-5（打包/解帧调用）、NW-6（可靠层 tick 推进调用）、NW-7（后端收发调用）；
- **模块级**：Core（SPSCQueue/MPSCQueue/EventBus/PoolAllocator——**池分配记账 Tag=Network**）。

### 1.4 禁止依赖 / 禁止调用清单

- **ecs/scene/Renderer/任何业务对象触碰**（THR-R04 精神延伸 + DEP-R10——收发面只见字节块）；
- NW-2/NW-3 实现符号（Game 侧 API 面对本叶反向不可见——层内边仅 NW-2/NW-3→NW-4 单向）；
- Job 系统（NW-1 路线①落定**零 Job 提交**）；
- 阻塞式无超时 socket 等待（THR-R08）；
- 业务回调反向调用上层（§2.4 零业务回调）；
- 平台条件编译/socket 直接符号（经 NW-7 唯一接缝，DEP-R03）；
- 自动重连执行（心跳超时/重传超限仅上报 Dropped 终态迁移意图——§1.2 禁项）。

---

## 2. 对外公开 API 契约

> 本叶为**层内消费面**（NW-8 编排生命周期原语；NW-2/NW-3 消费队列端点），**不对外（跨模块）暴露**——模块公共面归 NW-2/NW-3/NW-8。线程标注（THR-R01 逐签名）：生命周期原语与端点操作 = 调用方线程标注；tick 面内部函数 = [Network]（不对外暴露）。

```
// ── 线程生命周期原语（NW-8 编排调用）──
fn PreallocateQueuesAndPools(NetworkConfig) -> Result<void>    // [Game]；Init 预分配入口（句柄表载体/
                                                               //  队列/帧缓冲/重组池一次性预分配，
                                                               //  记账 Tag=Network；MEM-R05 稳态零分配）
fn StartIoThread(NetworkConfig, backend: BackendId) -> Result<void>
                                                               // [Game]（调用方线程）；创建并启动 [Network]
                                                               //  专用收发线程（NW-1 路线①：创建权 = 宪法
                                                               //  v1.5 白名单成员；THR-R06 allowed_dirs
                                                               //  src/network/ 合规落点）
fn StopIoThread(timeoutMs) -> Result<void>                     // [Game]；join 有界超时（THR-R08）；超时项
                                                               //  强制终止路径 + 强制 Dropped 迁移 + Warn
                                                               //  日志，不无限等待（§4.4 段位）
fn IsIoAlive() -> bool                                         // [Any]；原子存活标志读（R2/建-4：异常退出
                                                               //  不依赖 join 阻塞检出）
fn ReleaseQueuesAndPools() -> void                             // [Game]；Shutdown 释放预分配实体

// ── 跨线程队列端点（NW-2/NW-3 消费，仅端点操作）──
fn TryPushCommand(Command) -> bool                             // [Game]；命令队列入队端点（Listen/Connect/
                                                               //  Disconnect 受理交付；满载 = false）
fn TryPushSend(ConnectionHandle, channelId, payload) -> SendPushOutcome
                                                               // [Game]；发送 SPSC 即时 TryPush 端点
                                                               //  （O(1)；满载结果交 NW-3 三分派）
fn DrainReceive(SessionHandle, arena: FrameArena&) -> span<const MessageView>
                                                               // [Game]；接收 MPSC 排空端点（被 NW-3
                                                               //  PollMessages 调用——实际排空执行在 NW-3
                                                               //  口径下经本端点完成）
fn ReadQueueDepth(SessionHandle) -> u32                        // [Any]；水位读取端点（NW-3 RefreshWatermarks）
fn ReadConnectionMirror(ConnectionHandle) -> ConnectionState   // [Any]；状态镜像读端点（NW-2 GetConnectionState）
fn ReadReliabilityStats() -> ReliabilityStatsView              // [Any]；rttMs/retransmitCount 镜像读端点
```

- **线程约束（THR-R01 逐签名）**：PreallocateQueuesAndPools/StartIoThread/StopIoThread/ReleaseQueuesAndPools/TryPushCommand/TryPushSend/DrainReceive = **[Game]**（调用方）；IsIoAlive/ReadQueueDepth/ReadConnectionMirror/ReadReliabilityStats = **[Any]**（原子读/只读 POD）；tick 循环面（泵消费/打包/收发编排/状态机判定/镜像发布/事件发布）= **[Network]** internal（不对外暴露——编排权在本叶 tick）；
- **ABI 稳定标记**：队列端点签名与满载结果枚举 = v1-frozen 语义承载（对外冻结面经 NW-3/NW-2 表达）；线程原语签名/池布局/镜像原子格式 = **internal（全叶 internal，非模块 ABI 面）**；
- **错误码**：StartIoThread 失败 → Result Err（App 启动终止口径经 NW-8）；StopIoThread 超时 → 返回失败 + Warn（不静默）；线程退出证明唯一 = join 成功，超时处置归编排面（NW-8 关停段 → App §4.5 进程级终止兜底——2026-11-29 收口修订）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
IoChannel 实体集（Owner = 本叶，[Network] 单写者 + Game 端点消费者）：
  SendQueue[conn]    { 有界 SPSC（字节预算 = sendQueueBytes，THR-R03 禁无界） }
  RecvQueue[session] { 有界 MPSC（recvQueueBytes） }
  CommandQueue       { 有界命令队列（Game→收发面单向） }
  FrameBufferPool    { 发送帧缓冲/接收帧缓冲（Core PoolAllocator 语义，Tag=Network） }
  ReassemblyPool     { 重组缓冲（容量 = fragMax × (mtuBytes − 帧头开销) × 在途分片窗口——
                       窗口系数 = NW-T7 叶期复核项） }
StateMirror         { 每连接 ConnectionState 原子发布（[Network] 写 / [Any] 读）+ Stats 原子组 }
AliveFlag           { 原子存活标志（[Network] 心跳写 / [Any] 读，R2/建-4） }
```

- **所有权**：队列/池/镜像实体归本叶（池载体唯一归属）；对象经池回收（Core PoolAllocator 语义），**稳态零堆分配**（MEM-R05——队列满载 = 拒绝/丢弃/覆盖，禁止运行时扩容，扩容 = 配置错误信号报警面板红色）；
- **生命周期**：实体存续 = Init 预分配（NW-8 编排）→ 运行期池化复用 → Shutdown 释放（NW-8 编排调 ReleaseQueuesAndPools）；[Network] 线程生命周期 = StartIoThread → tick 循环 → StopIoThread 有界 join；
- **指针/引用约束**：
  - 收发执行面**禁止持有任何上层对象指针/引用**（含经回调反向调用上层——§3.4 结构性禁令；IO 产物一律经队列交 Game 消费）；
  - 队列端点句柄仅供 NW-2/NW-3 端点操作，内部指针零外泄；
  - 状态镜像 = 原子发布（禁跨线程裸引用共享可变连接态，THR-R03——连接态唯一归 [Network] 面）；
  - socket/后端资源经 NW-7 BackendId 持有，本叶零平台裸句柄穿透。

---

## 4. 关键时序流程

- **初始化（NW-8 编排）**：PreallocateQueuesAndPools（Tag=Network 一次性预分配，重组缓冲按 fragMax 上限核算）→ 后端就绪（NW-7）→ StartIoThread（创建 [Network] 线程进入 tick 循环）；
- **每 tick 时序（[Network]，周期 1/tickRateHz）**：
  - 发送侧：泵消费每连接发送 SPSC → 调 NW-6 发送意图/重传选择 → 调 NW-5 分片/帧封装 → NW-7 send（非阻塞/有超时，禁止阻塞 Game）；
  - 接收侧：NW-7 recv → NW-5 校验/解帧（坏帧丢弃+计数）→ NW-6 去重/缺口/重组推进 → 重组完成入接收 MPSC；
  - 推进面：ACK/重传计时推进（NW-6 tick 推进）→ 心跳超时判定 → 状态机迁移判定（唯一权威）→ 镜像原子发布 → ConnectionStateChanged 事件经 Core 总线发布（下一同步点派发）→ 命令队列消费（Listen/Connect/Disconnect 执行确认回流）；
- **异步路径（建连/消息往返 [Network] 侧）**：握手帧推进（Connecting→Connected/ConnectTimeout 镜像迁移）；ReliableOrdered 对端 ACK 确认/超时重传（重传上限 → Dropped 迁移意图，不静默）；Unreliable 发出即忘；UnreliableLatest 仅最新在途；
- **关停（NW-8 THR-R09 编排，本叶执行线程段位）**：NW-8 调 StopIoThread（join 有界超时 THR-R08；排空细节按 [Network] 单线程 tick 驱动形态执行——待发可靠队列尽力发送有界时间窗；超时项强制 Dropped 迁移 + Warn 日志，不无限等待）→ 随后 NW-7 后端关闭 → ReleaseQueuesAndPools 释放预分配缓冲 → MemTag（Tag=Network）残留自检归 NW-8；
- **异常退出路径（R2/建-4 双路径）**：Game 侧 CheckIoAlive 原子读检出（不依赖 join 阻塞检出）→ 有界 join 回收 → 全部连接强制 Dropped + Fatal 日志 → 模块不可用态（Err 上报，App 裁量）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| [Network] 收发面异常退出（极端） | **原子存活标志检出 + 有界 join 回收双路径**（R2/建-4）→ 全部连接强制 Dropped + Fatal 日志 | 模块进入不可用态（Err 上报，App 裁量重启装配）；不进程级 panic |
| StopIoThread join 超时 | 强制终止路径 + 强制 Dropped 迁移 + Warn 日志 | 关停路径有界（THR-R08/THR-R09），不阻塞退出 |
| 发送队列满 | 拒绝/丢弃/覆盖结果交 NW-3 三分派（本叶不改写语义） | 背压语义，收发面继续运行 |
| 接收队列满 | 新消息丢弃 + droppedRecv 计数（不反压阻塞 socket 面） | 持续满载 = 面板红色（消费侧配置错误信号） |
| 坏帧（校验失败/半包/粘包） | 丢弃该帧 + 计数；重组缺口等待重传 | 连接粒度隔离，不崩溃 |
| socket 错误（不可达/重置） | NW-7 错误分类 → 状态机迁移 Dropped + 事件 + 错误码记录 | 连接粒度隔离；模块不崩溃、不重试（上层策略） |
| 命令队列消费积压 | 受理失败结果回流（Game 侧受理失败可见） | 控制命令低频；持续积压 = 存活/健康告警联动 |
| tick 超预算 | 分帧策略兜底（NW-T4 权衡工单）+ 面板告警 | 不阻塞、不丢 tick 内已入队命令 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| [Network] 收发执行面 CPU | ≤10% 单核 @16 连接 × 1Mbps 均值流量（tickRateHz=30） | 自建专用线程面（NW-1 路线①）；叶子压测验收初值 |
| 入站延迟上界 | 1/tickRateHz ≈ 33ms @30Hz | tick 粒度决定的消息可达延迟上界；上界值随 tickRateHz 配置线性变化（复核项联动 NW-T7） |
| tick 内单连接处理 | 摊还 ≤1µs/消息（校验+打包+入队） | 与 NW-3 Game 侧摊还口径合并核算 |
| Game 线程 socket 等待 | 0（全部阻塞面收敛于 [Network] 面且带超时上界） | THR-R08 / 顶层详设 §4.3 契约 |
| 常驻内存 | 队列/池实体计入模块 ≤8MB（Tag=Network） | 重组缓冲按 fragMax 上限核算计入 |

- **热点**：每 tick 编排（泵消费/帧封装调用/校验入队）、镜像原子发布、事件发布（仅状态迁移点，低频）；
- **复杂度**：每 tick O(活跃连接数)（分帧策略 internal——NW-T4）；排空/打包 O(消息数)；
- **压测指标**：[Network]×Game 双线程队列压测（16 连接 × 10^6 消息零丢失（可靠）+ 零泄漏）；收发面存活标志原子读写与 Game 侧检出并发；关停排空无残留（有界 join + 强制终止路径）；30 分钟长跑稳态零堆分配（MemTag 速率表，Tag=Network）。

---

## 7. 序列化/持久化规则

- **本叶无序列化/持久化产物**（wire format 编解码实现归 NW-5、可靠层计时状态归 NW-6——本叶仅编排调用；零磁盘持久化、零 Core §7 schemaId 登记）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | StartIoThread→tick 循环→StopIoThread 有界 join 全生命周期；命令队列消费与执行确认回流；状态机迁移判定→镜像发布→事件链（ Connecting→Connected / Dropped） |
| 边界 | 队列恰满/恰满+1 端点行为（TryPush 失败/丢弃结果枚举正确）；join 超时恰值与超时失败返回路径（编排面转进程级终止兜底——App §4.5 口径）；tick 恰好超时上界（THR-R08 有界性验证）；重组缓冲满 fragCount 重组不溢出（容量按 fragMax 上限核算验证） |
| 异常 | **存活标志异常检出路径（不依赖 join 阻塞检出）→ 有界回收 → 全连接强制 Dropped + Fatal**；坏帧丢弃+计数隔离（不崩溃）；命令积压回流失败路径；关停时有待发可靠队列的尽力发送有界处理 |
| 并发 | [Network]×Game 双线程队列压测（16 连接 × 10^6 消息零丢失（可靠）+ 零泄漏）；TryPushSend/DrainReceive 与 tick 泵消费并发无竞争（SPSC/MPSC 契约）；状态镜像 [Any] 读与 [Network] 迁移写并发可见性（原子发布口径）；IsIoAlive 原子读写并发；关停排空无残留 |
| 合规 | **DEP-R10 扫描：零 ecs/scene/Renderer/业务对象符号（THR-R04 精神延伸扫描——收发面只见字节块，banned_edges 机读 + 人工审计双保险）；零 FRepLayout/ReplicationGraph/快照复制/属性同步对标符号 pattern 扫描（硬红线 §8 用例）**；[Network] 线程创建合规（THR-R06 allowed_dirs 含 src/network/ 机读核对——NW-1 路线①落定验证）；零 Job 提交符号扫描（NW-1 落定）；零平台符号/条件编译宏（经 NW-7 接缝核对）；零阻塞无超时 socket 等待（THR-R08 扫描）；零直接 new/delete（MEM-R01——池载体口径）；分配记账仅 Tag=Network（MemTag v1.2 合规扫描）；零业务回调注册位扫描 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NW-T4 | tick 内逐连接轮询分帧策略（高连接数下逐连接轮询开销——顶层详设 §6 风险点②） | A=整轮单 tick 全量处理（实现简，连接数大时 tick 超时风险）；B=分桶轮转（每 tick 处理连接分桶，超时上界可控，延迟上界按桶数放大） | [Network] 面 CPU 预算（≤10% 单核）、入站延迟上界 | **倾向 B**（tick 超时上界可控，internal 实现面不触碰冻结面；A 留作低连接数场景退化实现） |
