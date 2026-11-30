# Network 叶子详设：NW-5 线格式编解码（wire_codec）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**（待 engine-architecture-guardian 叶子评审）
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[network_module_detailed_design.md](../network_module_detailed_design.md) v1.3 §2.4（全部）/ §2.6（internal 行）/ §4.3（接收链段）/ §6（热点④）/ §7（线上帧格式）/ §8（边界/异常类）· 拆分：[split_L1.md](split_L1.md) §3 NW-5 行（**叶子表唯一权威**）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈**420 行**（**≤500 达标，零豁免**）
> **硬红线合规行（DEP-R10 UE 复制层禁对标禁令，逐叶登记）**：本叶零自动实体复制、零快照同步、零属性同步设计；零 FRepLayout/ReplicationGraph/快照复制任何对标引用（**分片/重组为传输层线格式操作，与任何"状态快照/增量同步"机制无语义同构位**）；零 ecs/scene 符号（banned_edges `Network→ECS/Scene`，DEP-R10）；业务消息 schema/大厅匹配/加密落地/语音/自动重连/网络模拟器/会话录制零出现（§1.2 十条禁项承接见 §1.4/§8）
> **决议内化（工单包⑮ + NW-ARB-9，2026-11-29）**：NW-1=路线①（本叶纯函数面，零线程）· NW-2=C MemTag=Network（本叶**零自有分配**——缓冲由调用方供给）· NW-3=A 三形态（本叶零形态感知——字节块面与形态无关）· NW-4=A（零平台符号）· App→Network 入边已登记静态依赖边（NW-ARB-9）· **分片阈值统一口径本叶执行**：触发阈值 = mtuBytes（帧头后有效载荷口径——payload ≤ mtuBytes 单帧直发，> mtuBytes 按 mtuBytes 切片）、fragCount ≤ fragMax（默认 32）、最大消息尺寸 = fragMax × (mtuBytes − 帧头开销)（R2/P2-1 统一口径，双口径 golden 对账落位 NW-1/NW-8 测试面）· 排空单口径不触本叶 · 错误码 0x000F 段引用登记（NW-ARB-8）
> MemTag：Tag=Network——本叶**零堆分配**（MEM-R05：缓冲全部由调用方供给）
> 依赖权威核对：global_deps.md v1.4 `network: [core, profiler]` ≡ engine_rules.yaml dag_edges；**本叶模块级仅落 Core**（span）；层内边集 = {NW-5→NW-1}（split_L1 §4 权威，核对一致；**Profiler/ECS/Asset/平台符号零引用**——纯函数面）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

**纯字节块函数面**（顶层详设 §2.4 传输层字节流序列化）：帧封装（帧头填充/校验和计算）、解帧（魔数/版本校验）、分片（触发阈值 = mtuBytes 帧头后有效载荷口径，fragCount ≤ fragMax）、重组（fragIndex/fragCount 拼装）、序号去重比对、ACK/重传计时段打包。输入输出均为 span&lt;const u8&gt;，**零连接态、零 socket、零队列、零线程**。

### 1.2 做什么 / 不做什么

- **做**：
  - 帧头按 NW-1 登记布局填充与解析（v1-frozen 跨端互操作承诺）；
  - 校验和计算（硬件 CRC 指令利用归本叶 internal 实现面——顶层详设 §6 风险点③，NW-T5 权衡工单）；
  - 分片切片与 fragCount 核算（触发阈值 = mtuBytes；fragMax 上限，超限不进入本叶——入口已在 NW-3 拒绝）；
  - 重组拼装与缓冲边界核算（按 fragMax 上限，不溢出——缓冲由调用方按 DeriveReassemblyCapacity 供给）；
  - 序号去重判定（纯比对；缺口等待策略归 NW-6）；
  - ACK 段打包（打包动作归本叶，计时状态归 NW-6）；重传计时段打包复用；
  - ProtocolMismatch 检出上报（判定执行归 NW-4 状态机）。
- **不做**：重传/心跳/拥塞策略（NW-6）、socket/环回收发（NW-7）、队列操作（NW-4 编排）、payload 内容解释（MEM-R08——仅拷贝/切片/校验和）、Zone 打点（打点调用面在 NW-4/NW-3 关键路径包裹，本叶纯函数不可观测污染）、缺口重传策略决策（NW-6）。

### 1.3 允许依赖

- **层内**：NW-1（帧头布局/mtuBytes/fragMax 派生口径）；
- **模块级**：Core（span）；重组缓冲经 NW-4 池载体传入，本叶零自有分配。

### 1.4 禁止依赖 / 禁止调用清单

- **ecs/scene 一切符号**（DEP-R10——字节块编解码面无实体映射位）；
- NW-6 状态机符号（缺口处理策略归可靠层）；NW-7 后端符号；NW-2/NW-3/NW-4/NW-8 符号（层内无边即禁）；
- 任何队列/线程/socket/分配器符号（纯函数面）；
- 任何堆分配（缓冲由调用方供给，MEM-R05）；
- payload 业务字段解析（§2.4 边界硬禁——零消息类型注册表、零业务 schema）；
- 业务 schema/加密落地（校验和 ≠ 加密——零加密原语占位，NW-ARB-6 v1 不做）/自动重连/模拟器/录制占位（§1.2 封口）。

---

## 2. 对外公开 API 契约

> 本叶为**层内消费面**（NW-4 tick 编排调用；NW-6 ACK 段打包复用），**不对外（跨模块）暴露**。线程标注（THR-R01 逐签名）：全部函数为**无状态纯函数 [Any]**（任意线程可调用，零共享状态——收发面与 Game 侧均可安全调用）。

```
// ── 帧封装/解帧（帧头布局 = NW-1 v1-frozen 登记）──
fn EncodeFrame(dst: span<u8>, connId, channelId, seq, frag: FragFields,
               payload: span<const u8>) -> Result<u16>        // [Any]；帧头填充 + 校验和尾缀；dst 长度
                                                              //  不足 → BufferTooSmall 级失败
fn DecodeFrame(src: span<const u8>) -> Result<FrameView>      // [Any]；魔数/版本校验（不匹配 → 检出
                                                              //  ProtocolMismatch 上报，判定执行归 NW-4）；
                                                              //  校验和比对（失败 → BadFrame 上报结果值）
type FrameView { header: FrameHeaderView; payload: span<const u8> }   // 零拷贝视图

// ── 校验和 ──
fn ComputeChecksum(span<const u8>) -> u32                     // [Any]；硬件 CRC 加速路径 = internal
                                                              //  实现面（NW-T5）

// ── 分片（触发阈值 = mtuBytes 帧头后有效载荷口径，R2/P2-1）──
fn FragmentMessage(payload: span<const u8>, mtuBytes, fragMax,
                   dst: span<FrameSlot>) -> Result<u16>       // [Any]；payload ≤ mtuBytes → 单帧（fragCount=1，
                                                              //  调用方不经本函数亦可直发）；> mtuBytes 按
                                                              //  mtuBytes 切片；fragCount > fragMax → 不进入
                                                              //  本叶（NW-3 入口已拒，本叶防御性返回失败）

// ── 重组（缓冲调用方供给，按 fragMax 上限核算）──
fn Reassemble(dst: span<u8>, fragIndex, fragCount,
              fragPayload: span<const u8>) -> Result<ReassemblyProgress>
                                                              // [Any]；fragIndex/fragCount 拼装；越界/重复
                                                              //  片 → 进度结果值报告（不静默）；全部片齐
                                                              //  → Complete + 消息长度

// ── 序号去重比对（纯比对；缺口等待策略归 NW-6）──
fn SequenceIsNew(seq: u16, window: SeqWindow) -> bool         // [Any]；窗口滑动纯比对
fn SequenceAdvance(window: SeqWindow, seq: u16) -> SeqWindow  // [Any]；窗口推进（值语义，零共享状态）

// ── ACK/重传计时段打包（打包归本叶，计时状态归 NW-6）──
fn PackAckSegment(dst: span<u8>, ackFields: AckFields) -> Result<u16>       // [Any]
fn PackRetransmitSegment(dst: span<u8>, rtFields: RtFields) -> Result<u16>  // [Any]
```

- **线程约束（THR-R01 逐签名）**：全部 = **[Any]**（无状态纯函数，零共享可变状态——天然并发安全，无锁面）；
- **ABI 稳定标记**：帧头布局/分片口径公式 = **v1-frozen 承诺面**（跨端互操作，登记在 NW-1）；函数签名/FrameView/进度枚举 = internal（层内面）；校验和实现路径 = internal（NW-T5）；
- **错误码**：BufferTooSmall/防御性越界失败 = internal 结果枚举；ProtocolMismatch/BadFrame = 检出结果值，交 NW-4 状态机映射 0x000F 段（NW-ARB-8 引用登记）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：零（纯函数面——缓冲/帧槽位所有权归调用方：NW-4 池载体或 NW-6 状态槽位；本叶零持有、零缓存）；
- **生命周期**：无对象生命周期（值语义输入输出）；SeqWindow 为值语义窗口（每次调用值传递，零共享）；
- **指针/引用约束**：
  - 输入输出均为 span 只读/写入视图，**零指针出边界、零内部指针缓存**；
  - 重组目标缓冲边界由调用方保证（容量 = DeriveReassemblyCapacity 核算），本叶拼装越界即报告失败（不静默截断）；
  - 零 payload 布局假设（MEM-R08：传输层不假设布局，任何 trivially-copyable 假设均属越界——本叶仅拷贝/切片/校验和）；
- **内存**：零堆分配（MEM-R05；缓冲全部调用方供给）。

---

## 4. 关键时序流程

- **初始化/销毁**：N/A（纯函数面——无状态、无生命周期时序；帧头布局常量于 NW-1 编译期登记）；
- **发送链时序（NW-4 tick 编排下）**：NW-6 发送意图（重传选择/心跳附着判定）→ 本叶 FragmentMessage/EncodeFrame/PackAckSegment → NW-7 send；
- **接收链时序（NW-4 tick 编排下）**：NW-7 recv → 本叶 DecodeFrame（魔数/版本/校验和检出）→ SequenceIsNew 去重比对 → 本叶 Reassemble 拼装（NW-4 供重组缓冲）→ Complete → 入接收 MPSC（ACK 消费与缺口等待判定归 NW-6）；
- **异步路径**：N/A（同步纯函数调用面）；**更新**：N/A（无每帧入口——tick 内被 NW-4 编排调用）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 魔数/版本不匹配 | ProtocolMismatch 检出结果值上报 → NW-4 状态机断开该连接（0x000F 段） | 连接粒度隔离；不崩溃；不做运行时协议协商降级（v1 不做——NW-3 方案 A 口径） |
| 校验和失败/半包/粘包 | BadFrame 结果值 → NW-4 丢弃 + 计数 | 流式字节边界由帧封装消解（TCP 粘包/UDP 截断均在传输层处理） |
| 重组越界/重复片/fragIndex 越界 | 进度结果值报告（不静默截断、不崩溃） | 缺口等待重传策略归 NW-6；缓冲不溢出（按 fragMax 上限核算） |
| 防御性 fragCount > fragMax | 防御性失败返回（正常流 NW-3 入口已拒） | 工程错误信号 |
| dst 缓冲不足 | BufferTooSmall 级失败 | 调用方容量核算错误信号（工程告警） |

- **降级策略不适用**（纯函数面无状态可降级——模块级降级矩阵见顶层详设 §5，本叶承载"检出"行、不承载"处置"行）。

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 单帧封装/解帧 | ≤1µs（计入 tick 内单消息摊还 ≤1µs 预算，与 NW-4/NW-3 合并核算） | 顶层详设 §6 |
| 校验和 | 大 payload 下入热点（硬件 CRC 利用 = internal，NW-T5） | §6 风险点③ |
| 分片/重组 | O(fragCount)（fragCount ≤ fragMax=32 上界） | — |

- **热点**：校验和计算（大 payload）、帧封装/解帧（每消息必经）、重组拼装（顶层详设 §6 热点函数第四项落位本叶）；
- **复杂度**：封装/解帧 O(payload)、分片/重组 O(fragCount)、去重比对 O(1)；
- **压测指标**：异常帧注入（随机字节流/超长帧/坏校验）→ 不崩溃 + 计数正确；分片边界（payload = mtuBytes±1、fragCount = 1/fragMax）容量与正确性回归；**Loopback 确定性回放（同发送序列 → 接收序逐位一致）由本叶 ×NW-7(Loopback) 组合承载**——本叶编解码位级确定性为该验收前提。

---

## 7. 序列化/持久化规则

- **本叶即 wire format 实现面**（§2.4 传输层字节流序列化）：帧头字段布局 **v1-frozen**（跨端互操作承诺，登记归 NW-1 §7）；版本字段自携于帧头，不匹配 → ProtocolMismatch；运行时协议协商降级 v1 不做；
- **零磁盘持久化**（会话录制/抓包落盘 = §1.2 禁项；零 Core §7 schemaId 登记）；
- **业务序列化边界**：payload 的业务 schema/编码/解码全部归上层——本叶对 payload 的唯一合法操作 = 拷贝/切片/校验和计算（MEM-R08 落位行）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | EncodeFrame→DecodeFrame 往返位级一致；分片→重组往返（fragCount = 1/中间值/fragMax）；序号窗口滑动与去重判定；ACK/重传计时段打包→NW-6 消费解析一致 |
| 边界 | **分片触发阈值恰值（payload = mtuBytes，帧头后有效载荷口径——单帧直发）与 mtuBytes+1（触发分片）**；fragCount = fragMax 上限重组不溢出（缓冲按 fragMax 上限核算验证）；最大消息尺寸恰值与恰超（后者不进入本叶——NW-1/NW-8 双口径 golden 对账联动）；空 payload（0 字节）单帧 |
| 异常 | 坏魔数/坏版本 → ProtocolMismatch 检出；坏校验和 → BadFrame 检出；半包/粘包字节流边界（TCP 形态接缝）；重组重复片/越界 fragIndex/缺片进度报告；随机字节流/超长帧注入不崩溃；dst 不足 BufferTooSmall 失败路径 |
| 并发 | 多线程并发调用纯函数无共享状态验证（同输入→同输出，零竞态）；并发分片/重组互不干扰（独立缓冲） |
| 合规 | **DEP-R10 扫描：零 ecs/scene 符号（banned_edges 机读 + 人工审计双保险）；零 FRepLayout/ReplicationGraph/快照复制/属性同步对标符号 pattern 扫描（硬红线 §8 用例）**；零堆分配（分配探针——MEM-R05，缓冲全调用方供给）；零 payload 布局假设（MEM-R08 trivially-copyable 假设扫描）；零业务字段解析路径（§2.4 边界审计）；零 socket/线程/队列/分配器符号；零加密原语占位（NW-ARB-6 封口）；帧头布局与 NW-1 登记常量一致性核对 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NW-T5 | 校验和实现路径（大 payload 入热点——顶层详设 §6 风险点③） | A=单通用实现（简，性能风险留观测）；B=通用 + 硬件 CRC 加速双路径分文件（同叶内组织，非重拆——split_L1 预留裁剪方向） | 校验和热点预算、压测验收 | **倾向 B**（双路径分文件，运行期按能力选择；internal 实现面零冻结面触碰） |
