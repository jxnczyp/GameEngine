# Network 叶子详设：NW-1 传输契约与类型底座（transport_contracts）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[network_module_detailed_design.md](../network_module_detailed_design.md) v1.3 §2.1~§2.6 / §3.1 / §7 / §8（合规行）· 拆分：[split_L1.md](split_L1.md) §3 NW-1 行（**叶子表唯一权威**）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈**230 行**（**≤500 达标，零豁免**）
> **硬红线合规行（DEP-R10 UE 复制层禁对标禁令，逐叶登记）**：本叶零自动实体复制、零快照同步（snapshot sync）、零属性同步设计；**零 FRepLayout / ReplicationGraph / 快照复制任何对标引用**（符号级禁对标，pattern 扫描 + 人工审计双保险）；零 ecs/scene 符号（banned_edges `Network→ECS/Scene`，DEP-R10）；业务消息 schema / 大厅匹配 / 加密落地 / 语音 / 自动重连 / 网络模拟器 / 会话录制**零出现**（§1.2 十条禁项在本叶的承接 = 契约面无任何承载位，§8 扫描用例覆盖）
> **决议内化（工单包⑮ MODULE-BATCH-ARB11-19 + NW-ARB-9，2026-11-29）**：NW-1=路线① 自建收发线程 [Network]（THR-R06 allowed_dirs 含 `src/network/`，宪法 v1.5）· NW-2=C MemTag=Network（MemTag v1.2 枚举）· NW-3=A UDP 可靠层自研+TCP+Loopback 三形态 · NW-4=A socket 原语经 Core §2.9 网络原语组（**本叶零平台面**）· App→Network 上行消费边=已登记静态依赖边（NW-ARB-9，2026-11-29，三处权威源同步回填）· 分片阈值统一=mtuBytes 触发 / fragMax（默认 32）派生上限 · 排空单口径=Update 仅水位统计、PollMessages 唯一排空点 · 错误码五段=0x000F 段随 **NW-ARB-8 批处理**登记（引用登记，非本叶产出）
> MemTag：本叶为纯类型契约叶，**零自有分配**；模块级记账约定 Tag=Network（NW-2 方案 C 落定，MemTag v1.2）
> 依赖权威核对：global_deps.md v1.4 `network: [core, profiler]` ≡ engine_rules.yaml dag_edges `{Network→[Core, Profiler]}`；App→Network 入边已登记（NW-ARB-9）。**本叶层内零出边**（split_L1 §4 边集核对一致；缺边/冲突登记 §9 工单，不自行回填）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| guardian 叶子评审 | 评审通过 | 新模块第二批叶子评审（2026-11-29，归档 MODULE2-LEAF-RELEASE.md）：无硬违规，叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，编码闸门开放 |
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

Network 层内**唯一类型定义点**：全部对外类型与常量（代际句柄类型 / 会话连接描述 / 通道与传输枚举 / NetworkConfig / NetworkStats / MessageView / 事件载荷）、Config 派生口径纯函数（分片触发阈值 / 最大消息尺寸 / 重组容量核算）、wire format 帧头字段布局登记（§7 跨端互操作承诺面）、错误码 0x000F 段六错误码映射。**零运行时行为**——类型即职责的全部。

### 1.2 做什么 / 不做什么

- **做**：
  - 类型 POD 定义（v1-frozen / v1-evolving 档位按顶层详设 §2.6 总表逐项标注）；
  - Handle&lt;T&gt; 弱票据语义**落位**（Core 句柄语义，MEM-R04：本叶只承载类型，代际结算归 NW-2）；
  - Config 派生常量纯函数（分片触发阈值 = mtuBytes 帧头后有效载荷口径；最大消息尺寸 = fragMax × (mtuBytes − 帧头开销)；重组缓冲容量按 fragMax 上限核算，窗口系数为外部入参——零状态）；
  - 帧头字段布局常量与偏移登记（魔数/版本/连接标识/通道/序号/分片/校验——v1-frozen 跨端互操作承诺，详设 §7）；
  - 0x000F 段六错误码（ListenFailed/ConnectTimeout/ConnectionDropped/SendQueueFull/MessageTooLarge/ProtocolMismatch）映射（通用错误复用 Core 0x0001 段不经此表）。
- **不做**：任何状态机推进（NW-6 判定 / NW-4 权威）、队列操作（NW-4）、线程原语（NW-4）、字节编解码实现（NW-5）、socket/平台面（NW-7 唯一接缝）、事件注册与发布（NW-4 发布 / NW-8 注册）、Stats 采集刷新（采集归 NW-4，本叶仅类型）。

### 1.3 允许依赖

- **层内**：零出边（纯契约底座——split_L1 §4 边集核对：无任何 NW-x→NW-1 以外的出边）；
- **模块级**：Core（Handle / Result / span / ErrorCode 分段约定——0x000F 段衔接 0x000E 之后，登记位置 = Core 详设 §2.2 分段表，随 NW-ARB-8 批处理回填）。

### 1.4 禁止依赖 / 禁止调用清单

- **ecs/scene 一切符号**（DEP-R10 宪法字面条目 + banned_edges 机读——自动复制/快照同步/属性同步在本叶**无类型承载位**：零实体句柄类型、零属性差量类型、零快照容器类型）；
- NW-2~NW-8 任何实现符号（契约叶零反向感知）；
- socket / Core §2.9 网络原语符号（本叶零平台面，NW-4 方案 A 接缝唯一落位 NW-7）；
- **FRepLayout / ReplicationGraph / snapshot replication 等任何复制层对标符号与术语实现位**（DEP-R10 硬红线，§8 pattern 扫描）；
- 业务消息 schema / 消息类型注册表类型位（§2.4 边界硬禁——MessageView 仅 span 字节块视图）；
- Queue / 线程 / 分配器运行时符号（契约叶零运行时行为）；
- 业务 schema/大厅匹配/加密/语音/自动重连/网络模拟器/会话录制的任何类型占位（§1.2 十条禁项封口——**连接口占位也不登记**，与 NW-ARB-6 方案 A 保守口径一致）。

---

## 2. 对外公开 API 契约

> 本叶为**层内消费面**（被 NW-2~NW-8 全部消费），类型经由各功能叶的公共签名对外（模块公共 API 函数签名归属：生命周期归 NW-8、控制面归 NW-2、消息面归 NW-3）。契约头归属：`transport_contracts.h`（本叶维护，层内唯一 include 源）。
> 线程标注（THR-R01 逐签名）：本叶全部派生函数为**无状态纯函数 [Any]**（任意线程可调用，零共享状态）；类型定义无线程约束（纯 POD 值语义，按值传递）。
> 签名记法：伪签名（意图级，非实现，零代码——Core §2 记法约定）。

```
// ── 值类型契约头 transport_contracts.h ──
type SessionHandle = Handle<Session>          // v1-frozen；代际弱票据（MEM-R04，Core 句柄语义）
type ConnectionHandle = Handle<Connection>    // v1-frozen；同上
enum ConnectionState : u8 { Disconnected, Connecting, Connected, Dropped }   // v1-frozen；单向迁移
enum DeliveryType : u8 { ReliableOrdered, Unreliable, UnreliableLatest }     // v1-frozen
enum TransportType : u8 { Udp, Tcp, Loopback }                               // v1-frozen；
                                                                              //  NW-3 方案 A 三形态落定
type ChannelDesc { channelId: u8; delivery: DeliveryType }                   // v1-evolving（字段只增）
type SessionDesc { transport: TransportType; maxConnections: u16;
                   channels: span<ChannelDesc> }                             // v1-evolving（通道表 ≤8 编译期上限）
type NetworkConfig { maxSessions: u16; maxConnections: u16;
                     mtuBytes: u16（默认 1200）; fragMax: u16（默认 32）;
                     sendQueueBytes/recvQueueBytes: u32; tickRateHz: u16（默认 30） }
                     // 配置字段 v1-evolving（只增不改，API-R03）
type NetworkStats { … }                       // v1-evolving（顶层详设 §2.5 字段面）
type MessageView { connection: ConnectionHandle; channelId: u8;
                   payload: span<const u8> }  // v1-frozen；零拷贝只读字节块视图（API-R01）
type ConnectionStateChangedEvent { session: SessionHandle; connection: ConnectionHandle;
                                   oldState/newState: ConnectionState; reason: u8 }
                     // 事件载荷 POD v1-evolving；Event ABI 冻结面不触碰（复用 Core 总线既有 ABI）
type EndpointValue                            // v1-evolving；值语义地址描述（承载形态经 Core §2.9
                                              //  端点表达，NW-4 方案 A 落定——本叶仅值类型位）

// ── Config 派生口径纯函数（零状态，O(1)，编译期可折叠）──
fn DeriveFragmentTriggerThreshold(NetworkConfig) -> u16    // [Any]；= mtuBytes（帧头后有效载荷口径，
                                                           //  R2/P2-1 统一口径——payload ≤ mtuBytes 单帧直发）
fn DeriveMaxMessageBytes(NetworkConfig) -> u32             // [Any]；= fragMax × (mtuBytes − 帧头开销)
                                                           //  （超限 → MessageTooLarge 于 NW-3 入口拒绝）
fn DeriveReassemblyCapacity(NetworkConfig, windowCoeff) -> u64
                                                           // [Any]；= fragMax × (mtuBytes − 帧头开销) ×
                                                           //  在途分片窗口（窗口系数 = NW-T7 叶期复核项，
                                                           //  本叶只接收入参，不预设值）

// ── 帧头布局登记（wire format v1-frozen，跨端互操作承诺）──
const FRAME_MAGIC / FRAME_VERSION                          // 版本不匹配 → ProtocolMismatch（NW-4 状态机执行断开）
const FRAME_HEADER_OVERHEAD_BYTES                          // 帧头开销常量（入 DeriveMaxMessageBytes 派生；
                                                           //  数值核定 = NW-T1 叶期核定项）
const FRAME_HEADER_FIELD_LAYOUT { magic/version/connId/channel/seq/frag/ckpt 偏移与宽度 }

// ── 错误码 0x000F 段映射（NW-ARB-8 批处理引用登记）──
enum NetworkErrorCode : ErrorCode 段 0x000F_xxxx {
  0001 ListenFailed; 0002 ConnectTimeout; 0003 ConnectionDropped;
  0004 SendQueueFull; 0005 MessageTooLarge; 0006 ProtocolMismatch }
```

- **ABI 稳定标记**（对齐顶层详设 §2.6 总表）：SessionHandle/ConnectionHandle/ConnectionState/DeliveryType/MessageView/帧头布局/错误码段语义 = **v1-frozen**；NetworkConfig/SessionDesc/ChannelDesc/NetworkStats/事件载荷/EndpointValue/TransportType 枚举值扩展 = **v1-evolving（只增不改，API-R03）**；派生函数实现口径 = internal（公式本身为 v1-frozen 语义承诺）。
- **错误码口径**：失败表达经 Result.code 携带（消费叶执行）；本叶仅映射登记，零失败路径。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：本叶零运行时对象、零所有权实体——全部为 POD 类型 / 枚举 / 常量登记；句柄代际表与连接槽位归 NW-2、队列与池归 NW-4（split_L1 接缝唯一性落位）；
- **生命周期**：类型常量模块存续期恒定（编译期/启动期登记）；无构造/析构时序；
- **指针/引用约束**：
  - 零指针出边界（类型全部值语义或 span 只读视图，API-R01）；
  - Handle&lt;T&gt; 弱票据语义落位：上层可缓存句柄，每次解引用经 NW-2 表校验代际——本叶类型面不携带表指针；
  - MessageView.payload 只读 span：指向排空产物（驻留 App 传入 FrameArena，MEM-R02 帧末有效）——本叶仅声明视图，生命周期承诺由 NW-3 排空语义承载；
- **内存**：零自有分配面（模块记账 Tag=Network 的实体全部在 NW-8/NW-4 落位）。

---

## 4. 关键时序流程

**N/A（显式注明）**：本叶为无状态契约叶——初始化（无）、每帧更新（无）、异步路径（无）、销毁（无）。四段时序全部由消费叶承载：Init 预分配 = NW-8 编排调 NW-4；Update = NW-8→NW-3；tick 循环 = NW-4；Shutdown = NW-8 THR-R09 序列。本叶在模块全生命周期仅被 include，无任何被调用时序。

---

## 5. 异常失败路径、降级策略

- **无失败路径**：派生纯函数零失败（入参为 NetworkConfig 值类型；Config 合法性校验归 NW-8 Init 与 NW-2 通道表校验面）；
- 派生口径的**非法配置**（如 mtuBytes=0）：由 NW-8 Init 返回 Result 失败（InvalidParam，复用 Core 通用段）拦截，本叶派生函数不防御非法值（契约口径：调用方先校验）；
- 降级策略不适用（零运行时行为——模块级降级矩阵见顶层详设 §5，本叶无落位行）。

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 派生函数 | O(1)，编译期可折叠 | 零状态纯函数，调用点内联 |
| 类型传递开销 | POD 按值拷贝 | 零堆分配、零虚调用面 |
| 常驻内存 | 0（常量表仅编译期） | — |

- **热点**：无（本叶不在任何热路径上被动态调用——派生函数仅在 Init 期与配置变更期调用）；
- **复杂度**：全部 O(1)；
- **压测指标**：不适用（无运行时行为；模块级压测面归 NW-3/NW-4/NW-6 各叶 §6）。

---

## 7. 序列化/持久化规则

- **零磁盘持久化**（§1.2 禁项"会话录制/抓包落盘"承接；不占用 Core §7 schemaId 登记表）；
- **wire format 帧头字段布局 = 本叶唯一"序列化承诺面"**：帧头（魔数/版本/会话连接标识/通道/序号/分片/校验）布局 **v1-frozen**（跨端互操作承诺，顶层详设 §7）——本叶登记字段偏移与宽度常量，编解码实现归 NW-5（internal）；版本字段自携于帧头，不匹配 → ProtocolMismatch；
- NetworkConfig 为运行时装配配置（EngineConfig 域），非持久化承诺接口。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 派生函数对默认 Config（mtu=1200/fragMax=32）的 golden 值对账（阈值=1200、上限=32×(1200−帧头开销)）；0x000F 段六错误码映射逐一核对（通用错误不经此表） |
| 边界 | mtuBytes/fragMax 极值（u16 上限）派生不溢出（u32 承载面）；帧头开销常量变更时派生口径联动（单一口径源验证——**分片触发阈值 mtuBytes 与 MessageTooLarge 上限双口径唯一性 golden 对账**，split_L1 待办②在本叶落位） |
| 异常 | 非法 Config（mtuBytes=0）派生行为契约验证（不防御、由 NW-8 拦截的口径不漂移） |
| 并发 | 不适用（无状态纯函数 + 常量——编译期验证零共享可变状态） |
| 合规 | **DEP-R10 扫描：零 ecs/scene 符号（banned_edges 机读 + 人工审计双保险）；零 FRepLayout/ReplicationGraph/快照复制/属性同步对标符号 pattern 扫描（硬红线 §8 用例）**；零业务消息 schema/消息类型注册表承载位扫描（§2.4）；十条禁项承载位零出现扫描（自动复制/快照/属性同步/大厅/加密/语音/自动重连/模拟器/录制——类型面逐一核对）；零运行时符号（Queue/线程/分配器）；零平台符号（Core §2.9 不经本叶）；零 0x0001 通用段重复登记（复用口径核对，NW-ARB-8 批处理引用一致） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NW-T1 | 帧头开销字节数常量核定（FRAME_HEADER_OVERHEAD_BYTES）——直接决定最大消息尺寸派生上限与重组缓冲核算基线 | A=固定 20B 初值（魔数+版本+连接标识+通道+序号+分片+校验的字段宽度合计，v1-evolving 常量登记，人工核定后回填）；B=按字段逐项推导自动合计（防手算漂移，但常量失去登记面语义） | NW-3 入口拒绝阈值、NW-5 帧封装、NW-6/NW-8 容量核算 | **倾向 A**（20B 初值 + §8 golden 对账锁定；数值为非冻结面叶期核定项，不触碰宪法/冻结面） |
| — | 0x000F 段登记回填（Core §2.2 分段表 + engine_rules.yaml error_segments 新建节） | 维持 NW-ARB-8 批处理引用登记（非裁决项，非本叶产出） | Core §2.2 / engine_rules.yaml | 维持登记口径 |
