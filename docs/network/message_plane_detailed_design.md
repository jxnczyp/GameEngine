# Network 叶子详设：NW-3 消息收发面（message_plane）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[network_module_detailed_design.md](../network_module_detailed_design.md) v1.3 §2.3 / §2.5（镜像读取口径）/ §3.2（Game 侧端点）/ §3.3 / §3.4 / §4.2①④ / §5 / §6 / §8 · 拆分：[split_L1.md](split_L1.md) §3 NW-3 行（**叶子表唯一权威**）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈**260 行**（**≤500 达标，零豁免**）
> **硬红线合规行（DEP-R10 UE 复制层禁对标禁令，逐叶登记）**：本叶零自动实体复制、零快照同步、零属性同步设计；零 FRepLayout/ReplicationGraph/快照复制任何对标引用；零 ecs/scene 符号（banned_edges `Network→ECS/Scene`，DEP-R10）；业务消息 schema/大厅匹配/加密落地/语音/自动重连/网络模拟器/会话录制零出现（§1.2 十条禁项承接见 §1.4/§8）——本叶只见字节块 span，零 payload 内容解释（MEM-R08）
> **决议内化（工单包⑮ + NW-ARB-9，2026-11-29）**：NW-1=路线①（本叶零线程原语——仅 NW-4 队列端点操作）· NW-2=C MemTag=Network（本叶零自有分配——产物驻留 App 传入 FrameArena）· NW-3=A 三形态（本叶零形态感知）· NW-4=A（零平台符号）· App→Network 入边已登记静态依赖边（NW-ARB-9）——本叶承载模块公共消息面签名 · **分片阈值统一口径落位本叶入口**：payload ≤ mtuBytes 单帧直发、超 mtuBytes 由收发面分片、仅超最大消息尺寸 = fragMax × (mtuBytes − 帧头开销) 才于入口拒绝 MessageTooLarge（R2/P2-1）· **排空单口径落位本叶**：Update 仅水位统计、PollMessages 唯一实际排空执行点（R2/P2-2）· 错误码 0x000F 段引用登记（NW-ARB-8）
> MemTag：Tag=Network——本叶**零自有分配**（PollMessages 产物记账归消费方 App 的 FrameArena）
> 依赖权威核对：global_deps.md v1.4 `network: [core, profiler]` ≡ engine_rules.yaml dag_edges；**本叶模块级仅落 Core**（FrameArena/span/Result；Profiler 零引用——Zone 打点归 NW-8）；层内边集 = {NW-3→NW-1, NW-3→NW-4}（split_L1 §4 权威，核对一致）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| guardian 叶子评审 | 评审通过 | 新模块第二批叶子评审（2026-11-29，归档 MODULE2-LEAF-RELEASE.md）：无硬违规，叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，编码闸门开放 |
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

Game 侧**消息面**：SendMessage 调用点即时 TryPush（O(1)）；PollMessages **实际排空唯一执行点**（R2/P2-2）；Update 水位统计刷新（recvQueueDepth）；满载语义按通道类别三分派；收发面存活标志原子检出上报（R2/建-4）。零 socket 触碰、零 payload 解释。

### 1.2 做什么 / 不做什么

- **做**：
  - SendMessage 入口校验（超最大消息尺寸即拒 MessageTooLarge **于入口、不入分片面**——R2/P2-1 口径；channelId 越界 InvalidParam）+ 即时 TryPush 至每连接发送 SPSC（不做批量暂存，Audio P2-1 口径同构）；
  - 满载三分派（Reliable=拒绝 SendQueueFull 背压 / Unreliable=丢弃+计数 / UnreliableLatest=覆盖旧值）与 droppedUnreliableSent 计数；
  - PollMessages 排空每会话接收 MPSC 至 App 传入 FrameArena（O(消息数) 零拷贝 MessageView，产物帧末有效）；
  - Update 水位统计（**仅统计不搬运**——本叶在 Update 的唯一职责，消息搬运只发生在 PollMessages）；接收侧满载丢弃 + droppedRecv 计数联动；
  - QueryNetworkStats 镜像读取端点（[Any]，Audio P2-3 口径同构；聚合出口归 NW-8）；
  - [Network] 收发面异常的原子存活标志检出上报（R2/建-4——不依赖 join 阻塞检出）。
- **不做**：分片打包/解帧（NW-5）、ACK/重传推进（NW-6）、socket 触碰（NW-7）、队列与池实体所有权（NW-4——本叶仅端点操作）、状态事件发布（NW-4 镜像迁移面）、Zone 打点（NW-8）、payload 内容解释性操作（仅拷贝/切片——MEM-R08）。

### 1.3 允许依赖

- **层内**：NW-1（MessageView/Config 派生阈值/DeliveryType）；NW-4（**发送 SPSC TryPush 端点 / 接收 MPSC 排空端点 / 水位与镜像读取端点**）；
- **模块级**：Core（FrameArena/span/Result）。

### 1.4 禁止依赖 / 禁止调用清单

- **ecs/scene 一切符号**（DEP-R10——消息字节块无实体投影位、无属性差量位、无快照回放位）；
- NW-5/NW-6/NW-7 一切符号（协议算法与后端对本叶不可见）；NW-2/NW-8 符号（层内无边即禁）；
- 线程原语（创建/join/存活标志**写入**——本叶仅原子读出）；
- payload 内容解释（仅拷贝/切片，零业务字段解析——§2.4 边界 + MEM-R08）；
- FrameArena 产物跨帧持有（MEM-R02——帧生命周期归属消费方 App）；
- 队列实体自建/扩容（所有权归 NW-4，满载走三分派非扩容）；
- 自动重连/模拟器/录制等禁项任何占位（§1.2 封口）。

---

## 2. 对外公开 API 契约

> 本叶承载模块**公共消息面签名**（App 经已登记静态依赖边直调，NW-ARB-9；类型面归 NW-1）。SendMessage/PollMessages 签名 = **v1-frozen**（顶层详设 §2.6）。

```
fn SendMessage(ConnectionHandle, channelId: u8,
               payload: span<const u8>) -> Result<void>      // [Game]；入口校验（payload 超最大消息尺寸
                                                             //  → MessageTooLarge 于入口拒绝；channelId
                                                             //  越界 → InvalidParam）→ 即时 TryPush 至该连接
                                                             //  发送 SPSC（O(1)）；满载三分派（§5）
type MessageView { connection: ConnectionHandle; channelId: u8;
                   payload: span<const u8> }                 // 零拷贝只读视图（API-R01）
fn PollMessages(SessionHandle,
                arena: FrameArena&) -> span<const MessageView>
                                                             // [Game]；App 于 Update 后同帧调用；**实际排空
                                                             //  唯一执行点**（R2/P2-2）——排空该会话接收
                                                             //  MPSC 至 App 传入 arena；产物帧末有效（MEM-R02）
fn RefreshWatermarks() -> void                               // [Game]；Update ①步（NW-8 编排转发调用）：
                                                             //  读每活跃会话 MPSC 水位 → recvQueueDepth
                                                             //  刷新；**不做消息搬运**
fn ReadStatsMirror() -> NetworkStatsMirror                   // [Any]；只读 POD 值拷贝（Audio P2-3 同构）：
                                                             //  水位/丢弃计数/存活标志读端点（聚合出口归 NW-8）
fn CheckIoAlive() -> bool                                    // [Any]；[Network] 收发面原子存活标志读出
                                                             //  （R2/建-4；检出 → 上报通道见 §5）
```

- **线程约束（THR-R01 逐签名）**：SendMessage/PollMessages/RefreshWatermarks = **[Game]**；ReadStatsMirror/CheckIoAlive = **[Any]**（只读 POD 值拷贝/原子读）；SendMessage/PollMessages 均零阻塞（队列满即失败/丢弃/覆盖——契约）；
- **ABI 稳定标记**：SendMessage/PollMessages 签名 + MessageView + 满载失败语义三分派 = **v1-frozen**；NetworkStatsMirror 字段 = v1-evolving；三分派实现与计数布局 = internal；
- **错误码**：MessageTooLarge/SendQueueFull = 0x000F 段（NW-ARB-8 引用登记）；InvalidParam = Core 通用段。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：发送 SPSC/接收 MPSC 实体归 NW-4（池载体唯一归属）——本叶仅持队列端点句柄；消息批产物所有权**随排空移交 App**（驻留其传入 FrameArena）；
- **生命周期**：MessageView 产物 = 本帧末有效（MEM-R02：arena 帧末整体重置，禁跨帧持有；帧生命周期归属消费方）；计数器（droppedUnreliableSent/droppedRecv）随连接/会话生命周期存续，随槽位回收；
- **指针/引用约束**：
  - Game 侧**禁止缓存接收队列内部指针/接收缓冲裸指针**（§3.4 禁持条款——只允许经 PollMessages 排空后的帧内产物）；
  - payload span 只读（零拷贝视图，API-R01）；本叶不持有消息批引用（排空即移交）；
- **内存**：零自有分配（搬运为 arena 分配，记账归消费方 App；本叶侧稳态零堆分配，MEM-R05）。

---

## 4. 关键时序流程

- **初始化**：无独立 Init（队列端点由 NW-8 装配期挂接）；
- **每帧更新时序（R2/P2-2 单口径）**：NW-8 Update 编排 → ① RefreshWatermarks（水位统计，不搬运）→ App 随即调 PollMessages（传入本帧 arena）执行**实际排空**（O(消息数) 零拷贝视图）→ 产物本帧末有效；
- **发送异步时序**：SendMessage [Game] → 入口校验 → 即时 TryPush（满载三分派）→ [Network] 面（NW-4）下一 tick 打包发送（分片归 NW-5）→ ACK/重传归 NW-6 → 本叶不参与执行面；
- **存活检出时序**：CheckIoAlive 原子读出异常（存活标志 = NW-4 R2/建-4 原子发布）→ 上报通道（NW-T3 权衡工单——倾向复用 ConnectionStateChanged reason 码 + Stats 布尔位，零新事件类型）→ App 裁量（模块不自裁）；
- **销毁**：无独立时序（队列随 NW-4 ReleaseQueuesAndPools 释放；本叶端点句柄随装配析构失效）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 可靠通道发送队列满 | SendMessage 返回 SendQueueFull（背压，不排队等待） | 上层裁量（延迟重发/降频）；不阻塞 Game、不静默丢弃可靠消息 |
| 不可靠通道队列满/在途超限 | 丢弃 + droppedUnreliableSent 计数（不告警级） | UnreliableLatest = 覆盖旧值（语义即"仅最新"）；Stats 对账面 |
| 接收队列满（上层消费过慢） | 新消息丢弃 + droppedRecv 计数；水位告警经 RefreshWatermarks 先行暴露 | 收发面继续运行（不反压阻塞 socket 面）；持续满载 = 面板红色（消费侧配置错误信号） |
| payload 超最大消息尺寸 | MessageTooLarge 于入口拒绝（不入分片面） | 工程错误，启动期可规避（R2/P2-1 统一口径） |
| channelId 越界 | InvalidParam | 工程错误 |
| [Network] 收发面异常退出 | CheckIoAlive 原子检出（不依赖 join 阻塞）→ 上报 + 面板红色 | 模块进入不可用态（Err 上报，App 裁量重启装配）；不进程级 panic |
| FrameArena 未传/失效 | 排空退化为水位统计可见（消息留队 + 满载按上表分派）——契约：App 必须同帧排空 | Update 口径测试用例覆盖（顶层详设 §8 异常类） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Update + PollMessages（水位统计 + 排空搬运合计） | ≤0.3ms @16 连接 × 256 消息/帧 × 平均 256B（Game 线程串行） | PERF-R02 Game 线程 8ms 预算分配（≤4%）；P2-2 收口后两项执行、预算合并核算 |
| 单消息处理摊还 | ≤1µs（校验 + 入队搬运，零拷贝视图） | 顶层详设 §6 |
| SendMessage 入口 | O(1)，零分配 | 即时 TryPush |

- **热点**：PollMessages 队列排空搬运（O(消息数) 内环，实际排空唯一执行点）、SendMessage 即时入队（顶层详设 §6 热点函数前两项落位本叶）；
- **复杂度**：SendMessage O(1)；PollMessages O(消息数)；水位统计 O(活跃会话数)；
- **压测指标**：16 连接 × 10^6 消息双线程压测零丢失（可靠）+ 零泄漏；updateMs Zone 与 NetworkStats 对账（Zone 调用面归 NW-8）；Game/[Network] 双线程队列并发无竞争（SPSC/MPSC 契约）。

---

## 7. 序列化/持久化规则

- **本叶无序列化/持久化产物**（传输层字节流序列化归 NW-5；业务序列化归上层——本叶零 schemaId、零 wire format 参与、零磁盘面）；
- payload 对本叶是**不透明字节块**：唯一合法操作 = 拷贝/切片（MEM-R08 落位行）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | SendMessage→[Network] 面发送往返（Loopback 形态）；PollMessages 排空零拷贝视图产物帧内有效；三分派各自语义验证（可靠拒绝/不可靠丢弃计数/UnreliableLatest 覆盖旧值） |
| 边界 | payload=0/1/mtuBytes（分片触发阈值恰值，帧头后有效载荷口径——直发不分片）/恰超 mtuBytes（走分片）/超最大消息尺寸 = fragMax × (mtuBytes − 帧头开销)（MessageTooLarge 入口拒绝）；队列恰满/恰满+1 三分派失败语义；channelId 越界 InvalidParam；水位恰满告警阈值 |
| 异常 | Update 后未调 PollMessages → 消息留队 + recvQueueDepth 增长 + 满载按三分派丢弃计数（**Update 仅水位统计口径验证**，顶层详设 §8 异常类落位）；存活标志异常检出上报全链；接收队列持续满载红色告警 |
| 并发 | SendMessage 即时入队与 PollMessages 排空并发无竞争（SPSC/MPSC 契约用例）；ReadStatsMirror [Any] 读与收发面写并发可见性（原子发布口径）；CheckIoAlive 原子读与 NW-4 写并发 |
| 合规 | **DEP-R10 扫描：零 ecs/scene 符号（banned_edges 机读 + 人工审计双保险）；零 FRepLayout/ReplicationGraph/快照复制/属性同步对标符号 pattern 扫描（硬红线 §8 用例）**；payload 内容解释零路径扫描（无业务字段解析——MEM-R08）；零线程原语写入符号；零 socket/NW-5/NW-6/NW-7 符号；产物跨帧持有零路径（MEM-R02 探针）；本叶侧零堆分配（分配探针，MEM-R05） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NW-T3 | 收发面存活异常的 Game 侧可见性通道 | A=复用 ConnectionStateChanged reason 码 + Stats 布尔位（零新事件类型，事件面零扩张）；B=独立一次性告警事件（语义显式，但事件类型 API 扩张 + 注册面增项） | ConnectionStateChanged 事件面（v1-frozen 事件类型集合）与 Stats（v1-evolving） | **倾向 A**（零新事件类型；B 留作 A 语义不足时经 v1-evolving 只增通道演进——A 不触碰冻结面） |
| — | 接收通道形态 | 维持顶层 **NW-ARB-5 waiting-arbitration 登记**（默认 PollMessages 已为 R2/P2-2 后唯一实际排空口径；B=事件推送违背 Core 单帧 ≤1000 事件口径，倾向排除留档） | PollMessages 默认口径 | 默认表述，不预设裁决 |
