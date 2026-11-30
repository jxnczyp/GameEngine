# Network 叶子详设：NW-6 UDP 可靠层协议（reliability_layer）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**（待 engine-architecture-guardian 叶子评审）
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[network_module_detailed_design.md](../network_module_detailed_design.md) v1.3 §2.6（internal 行）/ §4.2③ / §4.3（可靠通道往返段）/ §5（心跳超时/重传上限行）/ §6（入站延迟上界行）/ §7（拥塞控制归属段）/ §8（异常序号缺口/心跳超时类 + 性能对账）· 拆分：[split_L1.md](split_L1.md) §3 NW-6 行（**叶子表唯一权威**）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈**430 行**（**≤500 达标，零豁免**；split_L1 越界风险点提示 = 本叶为最可能超限叶，预留裁剪方向 = 拥塞控制策略表数据化，叶内组织非重拆）
> **硬红线合规行（DEP-R10 UE 复制层禁对标禁令，逐叶登记）**：本叶零自动实体复制、零快照同步、零属性同步设计；零 FRepLayout/ReplicationGraph/快照复制任何对标引用（**ACK/重传/序号窗口为传输层投递可靠性机制，与任何"状态复制/属性同步"机制无语义同构位**）；零 ecs/scene 符号（banned_edges `Network→ECS/Scene`，DEP-R10）；业务消息 schema/大厅匹配/加密落地/语音/**自动重连（零重连/退避策略——仅上报 Dropped 终态）**/网络模拟器/会话录制零出现（§1.2 十条禁项承接见 §1.4/§8）
> **决议内化（工单包⑮ + NW-ARB-9，2026-11-29）**：NW-1=路线①（本叶状态机运行于 [Network] tick 面，由 NW-4 每 tick 调用，1/tickRateHz——本叶零线程原语）· NW-2=C MemTag=Network（状态槽位经 NW-4 池载体，零直接分配）· **NW-3=A 本叶即 UDP 可靠层自研落定主体**（ACK+重传+序号去重自研实现，零第三方库）+ Loopback/TCP 三形态同构运行 · NW-4=A（零平台符号——可靠层不感知传输形态差异）· App→Network 入边已登记静态依赖边（NW-ARB-9）· 分片阈值：重组窗口系数 = **NW-T7 叶期复核项**；tickRateHz 入站延迟上界 = 叶期复核项（split_L1 待办③）· 排空单口径不触本叶 · 错误码 0x000F 段引用登记（NW-ARB-8）
> MemTag：Tag=Network——状态槽位经 NW-4 池载体取用，本叶零直接分配
> 依赖权威核对：global_deps.md v1.4 `network: [core, profiler]` ≡ engine_rules.yaml dag_edges；**本叶模块级仅落 Core**（值类型）；层内边集 = {NW-6→NW-1, NW-6→NW-5}（split_L1 §4 权威，核对一致；**NW-4 队列/线程/镜像符号、NW-7 后端符号零引用**——判定结果经调用返回值交编排者）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

NW-3 方案 A **自研可靠层状态机**（internal）：ACK/重传计时推进（tickRateHz 驱动）、序号窗口与缺口等待重传策略、心跳计时（piggyback，心跳超时判定执行）、重传上限判定（超限 → 上报 Dropped 迁移意图）、UnreliableLatest 仅最新在途覆盖语义、拥塞控制（传输层发送速率调节，R2/建-3 internal 归属面）。**零 socket 零队列触碰**——三形态同构运行（经 NW-4 编排，不直触后端）。

### 1.2 做什么 / 不做什么

- **做**：
  - 每连接可靠层状态（序号窗口/在途表/重传计时器/心跳计时器——槽位经 NW-4 池载体）；
  - tick 推进入口（由 NW-4 每 tick 调用，1/tickRateHz——重传触发/心跳推进/计时器步进）；
  - 重传触发与上限判定（**超限上报迁移意图，迁移执行归 NW-4 状态机权威**）；
  - ACK 消费与 rtt 采样供给（统计值交 NW-4 镜像）；
  - 心跳 piggyback 附着判定（帧打包动作仍调 NW-5）；
  - UnreliableLatest 在途覆盖（仅最新一帧在途）；
  - 拥塞控制策略（三形态范围内演进，顶层详设 §7 归属登记——与"网络模拟测试注入器"不同域，勿混淆）；
  - TCP 形态可靠层旁路/复用接缝复核项登记（叶期口径，不预设——NW-T6 权衡工单）。
- **不做**：帧打包/解帧实现（调 NW-5）、队列/socket（NW-4/NW-7）、连接状态机迁移执行（唯一权威归 NW-4，本叶仅判定上报）、重组缓冲管理（池归 NW-4，拼装动作归 NW-5）、**重连/退避策略（§1.2 禁项——仅上报 Dropped 终态）**。

### 1.3 允许依赖

- **层内**：NW-1（DeliveryType/状态枚举/Config.tickRateHz）、NW-5（ACK 段/计时段打包复用）；
- **模块级**：Core（值类型）。

### 1.4 禁止依赖 / 禁止调用清单

- **ecs/scene 一切符号**（DEP-R10——投递可靠性机制无实体/属性/快照映射位）；
- NW-4 队列/线程/镜像发布符号（判定结果经调用返回值交编排者）；NW-7 一切符号（可靠层不感知传输形态差异——Loopback/socket 同构接缝）；NW-2/NW-3/NW-8 符号（层内无边即禁）；
- 任何堆分配（状态槽位经 NW-4 池载体）；任何线程/队列/socket 符号；
- **重连/退避策略任何形态**（§1.2 禁项封口——自动重连引入隐式状态迁移，违"连接状态机显式"契约）；
- 心跳超时处置直连断开（判定上报归本叶，执行归 NW-4 单权威）。

---

## 2. 对外公开 API 契约

> 本叶为**层内消费面**（仅 NW-4 tick 编排调用），**不对外（跨模块）暴露**，全部 internal。线程标注（THR-R01 逐签名）：全部状态机面运行于 **[Network]** 收发执行线程（NW-1 路线①落定；由 NW-4 tick 编排调用，单线程访问无锁）。

```
// ── 每 tick 推进（NW-4 编排调用，周期 1/tickRateHz）──
fn ReliabilityTick(conn, nowTick) -> ReliabilityReport        // [Network]；重传计时推进 + 心跳推进 +
                                                              //  拥塞窗口步进；产出：重传触发集/心跳附着
                                                              //  判定/超时迁移意图
fn CheckHeartbeatTimeout(conn, nowTick) -> bool               // [Network]；心跳超时判定（tickRateHz × N 未
                                                              //  收到对端心跳）→ 迁移意图上报（执行归 NW-4）
fn CongestionAdvance(conn, events) -> RateLimit               // [Network]；拥塞控制步进（internal，
                                                              //  R2/建-3 归属面；NW-T8 策略初选）

// ── 接收链判定（NW-4 编排调用，解帧/去重后）──
fn OnAckReceived(conn, ackSegment) -> AckResult               // [Network]；ACK 消费 → 在途表结算 + rtt 采样
                                                              //  供给（统计值交 NW-4 镜像）
fn OnFrameDelivered(conn, seq, delivery: DeliveryType) -> DeliveryVerdict
                                                              // [Network]；去重后缺口/重复判定 → 等待重传
                                                              //  窗口策略 / 幂等守卫

// ── 发送链判定（NW-4 编排调用，打包前）──
fn SendIntent(conn, msgId, delivery: DeliveryType) -> SendPlan
                                                              // [Network]；序号分配/在途登记/UnreliableLatest
                                                              //  仅最新覆盖判定/心跳 piggyback 附着判定
                                                              //  （打包动作调 NW-5）
fn ReadRttSample(conn) -> f32                                 // [Network]；rtt 采样读面（供 NW-4 镜像）
fn PendingRetransmits(conn) -> span<const RetransmitEntry>    // [Network]；本 tick 重传集合读面
```

- **线程约束（THR-R01 逐签名）**：全部 = **[Network]**（NW-1 路线①：可靠层状态机本体运行于自建专用收发线程，单线程访问——无锁设计，状态槽位仅 [Network] 可变）；**零 [Game]/[Any] 面**（对外可见统计值经 NW-4 镜像原子发布）；
- **ABI 稳定标记**：**全叶 internal**（顶层详设 §2.6 ABI 总表 internal 行——"UDP 可靠层协议实现/拥塞控制策略/心跳 piggyback 实现"）；三形态同构接缝 = 帧字节块交付面（与 NW-7 接缝经 NW-4 编排）；
- **错误码**：重传上限/心跳超时 → 迁移意图（Dropped 判定）交 NW-4，经 0x000F 段 ConnectionDropped 表达（NW-ARB-8 引用登记）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
ReliabilityState[conn]（槽位经 NW-4 池载体，Owner = 本叶状态机面，仅 [Network] 可变）：
  seqWindow   { SeqWindow（值语义窗口，NW-5 比对/推进） }
  inflight    { 在途表（msgId → 发送 tick/重传计数/载荷引用句柄） }
  rtxTimers   { 重传计时器集（RTO 按 rtt 采样自适应） }
  hbTimer     { 心跳计时器（piggyback 优先，空闲超限主动帧） }
  ccState     { 拥塞窗口状态（策略表数据化，NW-T8） }
  rttSampler  { rtt 采样（EWMA，供 NW-4 镜像） }
```

- **所有权**：状态槽位归本叶状态机面（载体归 NW-4 池）；在途表登记载荷引用句柄（指向 NW-4 发送缓冲池对象，不持裸指针所有权）；
- **生命周期**：槽位随连接创建（NW-4 编排）→ tick 推进存续 → 连接 Dropped/回收时槽位随池回收（NW-4 编排）；
- **指针/引用约束**：
  - 零队列/socket/线程句柄持有（判定结果经返回值交编排者——split_L1 禁止清单逐字落位）；
  - 在途表对发送缓冲仅持池句柄（零裸指针穿透）；状态槽位零外泄（NW-4 之外零符号可见）；
- **内存**：零堆分配（槽位经 NW-4 池载体预分配，记账 Tag=Network；MEM-R05）。

---

## 4. 关键时序流程

- **初始化/销毁**：无独立时序（槽位随 NW-4 连接生命周期创建/回收——Init/Shutdown 编排归 NW-8/NW-4）；
- **每 tick 推进时序（[Network]，NW-4 编排）**：ReliabilityTick → 重传计时步进（到期项入 PendingRetransmits）→ CheckHeartbeatTimeout（超限 → 迁移意图）→ CongestionAdvance（窗口步进）→ NW-4 据意图执行发送/迁移；
- **可靠通道往返时序**：SendIntent（序号分配 + 在途登记）→ NW-5 打包 → NW-7 发送 → 对端 ACK 回流 → OnAckReceived（在途结算 + rtt 采样）→ 未 ACK 到期重传（重传上限 → Dropped 迁移意图，不静默）；
- **接收链时序**：NW-5 去重比对 → OnFrameDelivered（缺口等待重传窗口策略 / UnreliableLatest 幂等守卫）→ 重组完成交接收 MPSC（NW-4）；
- **UnreliableLatest 覆盖时序**：新 SendIntent → 仅最新一帧在途（旧在途项覆盖作废）——语义即"仅最新"；
- **心跳时序**：piggyback 附着判定（有业务帧则附着，空闲超限主动心跳帧）→ 对端心跳回流刷新 hbTimer → 超时（tickRateHz × N）→ Dropped 迁移意图。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 心跳超时（tickRateHz × N 未收到对端心跳） | 迁移意图上报 → NW-4 状态机 Dropped + ConnectionDropped 事件 | 连接粒度隔离；**不自动重连**（上层策略——§1.2 禁项） |
| 重传上限超限 | 迁移意图上报 → Dropped（不静默） | 同上；重传上限为 Config 派生/internal 参数 |
| 序号缺口（Reliable 等待重传窗口） | 等待重传窗口策略（不越序交付） | 缺口持续 = 上层消费延迟可见；不崩溃 |
| 重复帧 | 去重丢弃（幂等守卫） | 不崩溃、计数 |
| 在途表满 | 背压意图上报（NW-4 交 NW-3 SendQueueFull 三分派口径） | 不丢可靠消息、不阻塞 tick |
| rtt 采样异常（极端值） | 采样钳制（internal 参数上界）+ Warn | 不影响状态机存活判定 |
| TCP 形态接缝 | 旁路/复用口径 = NW-T6 叶期复核项（登记不预设裁决回填口径） | 三形态同构接口不变（帧字节块交付面） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| ReliabilityTick 摊还 | 计入 [Network] 面 ≤10% 单核 @16 连接 × 1Mbps（tickRateHz=30） | 与 NW-4 合并核算 |
| 入站延迟上界 | 1/tickRateHz ≈ 33ms @30Hz（**叶期复核项**——split_L1 待办③，随 tickRateHz 配置线性变化） | tick 粒度上界；Game 侧消费另计 |
| 在途表操作 | O(1) 摊还（哈希/环形窗） | — |

- **热点**：ReliabilityTick 计时器步进、OnAckReceived 在途结算、rtt 采样 EWMA；
- **复杂度**：tick O(在途数)；ACK 结算 O(ack 段覆盖数)；判定全 O(1)/O(窗口)；
- **压测指标**：序号缺口与重复帧注入 → 等待窗口策略正确 + 幂等守卫不重复交付；心跳超时全链（无对端心跳 → Dropped 迁移意图 → NW-4 执行 → 事件）；ReliableOrdered 发收往返有序零丢失（Loopback 确定性回放——NW-6×NW-7(Loopback) 组合承载，split_L1 接缝段）；30 分钟长跑重传计数/rtt 对账。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（计时器/窗口/在途表为纯内存态；连接断开即回收，零恢复语义——**零自动重连即零状态持久化需求**，§1.2 口径自洽）；零 Core §7 schemaId 登记；ACK/计时段线上格式归 NW-1 登记 + NW-5 打包实现。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | ReliableOrdered 发收往返有序零丢失（Loopback 确定性回放承载）；ACK 全覆盖结算 + rtt 收敛；心跳 piggyback 附着与主动帧切换；UnreliableLatest 覆盖旧值语义 |
| 边界 | 序号窗口回绕（u16 滑动窗口回绕正确性）；在途表恰满背压意图；重传计数恰达上限（迁移意图触发）；心跳超时恰值边界（tickRateHz × N ±1）；拥塞窗口下界/上界钳制 |
| 异常 | 序号缺口等待重传窗口策略（不越序交付）；重复帧去重（幂等守卫）；心跳超时全链 → Dropped 迁移意图；rtt 极端采样钳制；**自动重连零存在审计（任何失连路径零重连动作——§1.2 禁项用例）** |
| 并发 | 不适用（单 [Network] 线程访问——编译期单线程面验证；镜像统计值经 NW-4 原子发布的可见性归 NW-4/NW-3 并发用例） |
| 合规 | **DEP-R10 扫描：零 ecs/scene 符号（banned_edges 机读 + 人工审计双保险）；零 FRepLayout/ReplicationGraph/快照复制/属性同步对标符号 pattern 扫描（硬红线 §8 用例——ACK/重传机制与复制层零对标声明核对）**；零 NW-4/NW-7/NW-2/NW-3/NW-8 符号（层内边集核对）；零线程/队列/socket 符号；零堆分配（池载体口径探针）；零重连/退避策略符号（§1.2 封口扫描）；零第三方网络库符号（NW-3 方案 A——自研实现，DEP-R08 零触碰） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NW-T6 | TCP 形态可靠层旁路/复用接缝口径（split_L1 待办⑥叶期复核项） | A=TCP 旁路重传计时（流封装已可靠——旁路 rtxTimers/inflight 重传面），保留序号去重/保序幂等守卫与心跳计时；B=全量复用可靠层（TCP+可靠层双重确认，带宽/延迟开销冗余） | NW-6×NW-7 接缝、§8 Loopback 回放验收口径 | **倾向 A**（旁路重传计时保留幂等守卫——internal 接缝口径，不触碰冻结面；裁决后叶内回填，无需重拆） |
| NW-T7 | 重组缓冲在途分片窗口系数复核（fragMax 上限核算——split_L1 待办③；容量 = fragMax × (mtuBytes − 帧头开销) × 窗口系数） | A=窗口系数 = 2（双缓冲在途窗口，覆盖跨 tick 缺口等待期）；B=系数 = 1（最小内存，缺口跨 tick 时重组溢出风险）；C=按连接带宽动态核算（复杂度高） | NW-4 ReassemblyPool 容量、模块 ≤8MB 常驻预算 | **倾向 A**（系数 = 2 初值，§8 满 fragCount 重组用例锁定；B/C 随压测数据回评） |
| NW-T8 | 拥塞控制初版策略（自研，三形态范围内演进——顶层详设 §7 归属登记） | A=固定窗口（实现简，带宽利用率低）；B=AIMD-lite（加性增/乘性减，rtt 采样已有——自研实现面可控） | NW-6 ccState、[Network] 面 CPU/带宽预算 | **倾向 B**（AIMD-lite——复用既有 rtt 采样，策略表数据化为超限裁剪方向；internal 面零冻结触碰） |
