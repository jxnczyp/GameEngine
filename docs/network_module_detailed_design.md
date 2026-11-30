# Network 模块详细设计

> 文档版本：v1.3（2026-11-29 NW-ARB-9 确认登记回填；v1.2 = 2026-11-28 ⑪~⑲批次决议回填）　评审状态：**R1 通过 / R2 修订完成 / ⑪~⑲批次决议回填完成 / NW-ARB-9 确认登记回填完成**（R1 于 2026-11-28 提交 engine-architecture-guardian 评审，结论 = 通过；决议归档：[MODULE-BATCH-ARB11-19](arbitration_records/MODULE-BATCH-ARB11-19.md)、[NW-ARB-9](arbitration_records/NW-ARB-9.md)）
> 模块定性：**L2 顶层复合模块**（01 §2 层级归属 L2；后续经 module-splitter 拆分 ≤500 行叶子，叶子走标准闸门）
> 上位文档：[03 宪法](03_constitution.md)（DEP-R10 专用条款、API-R01/R03/R04/R05/R06、THR-R01/R03/R04/R08、MEM-R01/R03/R04/R05、MEM-R08）· [01 模块 DAG](01_modules_dag.md) §3.1/§3.2/§4/§5/§5.1 规则 1 · [04 运行时模型](04_memory_thread_gpu.md) §2 · [06 性能红线](06_performance_redlines.md)
> 公共类型引用：Handle/Result/ErrorCode 分段/EventBus/FrameArena/MPSCQueue/SPSCQueue/FrameTime（[Core](core_module_detailed_design.md)）。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | 通过 | 2026-11-28 生成（人工执行令跳过 outline 直接出顶层详设，同批次先例 = Animation/Input/Audio/UI），提交 engine-architecture-guardian 评审，结论 = **通过**（附 P2×4 + 建议项×4，§9 工单 NW-ARB-1~9 随评审提取） |
| R2 | 修订完成 | 2026-11-28 R2 修订（核销 R1 意见）：**P2-1** 分片/MessageTooLarge 阈值统一口径（分片触发阈值 = mtuBytes·帧头后有效载荷；最大消息尺寸 = fragMax × (mtuBytes − 帧头开销)；fragMax 落定 NetworkConfig v1-evolving 字段；重组缓冲按 fragMax 上限核算；§2.1 配置/§2.3/§2.4/§2.5/§8 同步闭环）；**P2-2** 排空双口径收口（Update 仅做 recvQueueDepth 水位统计 + 状态机推进，不做消息搬运；实际排空唯一执行点 = PollMessages，arena 由 App 传入、帧生命周期归属消费方；§2.3/§3.2/§3.4/§4.2①④/§4.3/§6/§8 同步闭环）；**P2-3** §1.3/NW-ARB-9 口径勘误（"App→Network 边已在 DAG"表述错误——三处权威源均未登记，DEP-R01 未登记即违规，NW-ARB-9 执行前置 = 人工一句话确认，确认前 §1.3 允许依赖不列入 App）；**P2-4** pipeline_status.md Profiler 观测边漏记订正登记为批处理附带项（不在本文档改）；**建-1** Disconnect/Listen 命令受理语义注明；**建-2** §6 入站延迟上界预算行；**建-3** §1.2/§7 拥塞控制归属登记；**建-4** §5 收发面异常检出口径改原子存活标志。模块边界、DAG 边集（Network→Core + Profiler 观测）、NW-ARB-1/2/3/4 waiting-arbitration 口径均未改动 |
| R3 | **⑪~⑲批次决议回填** | 2026-11-28 module-designer 执行工单包 ⑪~⑲ 决议回填（决议归档 = MODULE-BATCH-ARB11-19；宪法 v1.5 由并行任务落地——MemTag v1.2 九新 Tag、THR-R06 allowed_dirs 三增补）：**NW-ARB-1 = 路线①**（Network 自建收发线程落定——线程标注 **[Network]**，创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/network/`）；**NW-ARB-2 = 方案 C**（MemTag=Network，MemTag v1.2 枚举递增落定）；**NW-ARB-3 = 方案 A**（UDP 可靠层自研 + TCP + Loopback 三形态落定）；**NW-ARB-4 = 方案 A**（经 Core §2.9 网络原语组获取 socket 能力落定——Core 侧增补由 Core 详设 §2.9 回填）；**NW-ARB-9 未确认**——App→Network 边维持未登记状态，装配经服务注入临时口径注记（§1.3）；正文 §1.3/§2/§3/§4/§5/§6/§7/§9 记账与线程口径同步修订；其余工单口径零改动 |
| R4 | **NW-ARB-9 确认登记回填** | 2026-11-29 module-designer 执行 NW-ARB-9 人工决议"确认登记"落地回填（人工确认 2026-11-29，归档 NW-ARB-9.md）：App→Network 上行消费边**[AUTO] 已登记落定**——三处权威源同步回填（01 §3.1 App 行增补 Network / global_deps.md app 行增补 network / engine_rules.yaml dag_edges App 行增补 Network，DEP-R01 [AUTO] 机读校验随登记生效）；§1.3"允许依赖本模块"改 **App（已登记落定）**、装配临时经服务注入口径**废止**改静态依赖边直调；§4.1 装配口径同步落定；§9 NW-ARB-9 行改【已决议】；pipeline_status.md 网络行勘误（R2 批处理附带项）随本工单同批执行；模块边界与既有出边集（Network→Core + Profiler 观测）零改动 |

---

## 1. 模块定位与边界

### 1.1 单一职责

**网络传输与会话管理**（01 §2 职责一句话）：管理端点间**连接**（建连/断连/状态机/心跳保活）与**会话**（连接的分组容器与传输配置）、提供**可靠有序 / 不可靠 / 不可靠最新**三类传输通道、执行**消息收发与传输层字节流序列化**（帧封装/分片/重组/校验/序号去重）。Network 是"**连接 + 通道 + 字节块 → 对端字节块**"的传输器：**消息语义由上层定义**——本模块只见字节块（span），不解释任何业务含义；到实体的映射必须经上层 App/Scene 适配层转发（01 §5.1 规则 1，逐字保留见 §1.2）。

### 1.2 明确不做什么（边界裁剪）

> 以下禁项为**最高硬红线**（DEP-R10 宪法字面条目 + 人工执行令硬约束 3/8），逐条列明，防自行实现：

- **不内置 ECS 自动同步**：禁止设计/实现 auto entity replication（自动实体复制）；
- **不做快照同步（snapshot sync）、状态同步、属性同步**等任何机制——引擎不做内置网络快照/自动复制（DEP-R10 原文语义；01 §5.1 规则 1 逐字：**"network 不允许直接依赖 ecs、scene；网络到实体的映射必须通过上层 App/Scene 的适配层转发（引擎不做内置网络快照/自动复制）"**）；
- **不依赖 ecs/scene**（DEP-R10，banned_edges 机读条目 `Network → ECS / Scene`；include 图扫描 [AUTO]）——本模块不注册 ECS 组件、不消费 World、零 ECS/Scene 符号；
- **不内置业务消息 schema**：消息内容的业务序列化归上层（回调/适配器注入，§2.4 边界）——本模块仅做**字节流传输层序列化**（帧封装/分片），零消息类型注册表、零业务字段；
- **不做大厅/匹配/房间业务**（匹配、房间、大厅、排行榜等属游戏服务层，超出"传输与会话管理"口径；确需扩展处登记 §9 NW-ARB-6 关联职责扩权面）；
- **不做加密协议选型落地**（TLS/DTLS/噪声协议等加密方案的选型与实现不进入 v1；通道加密扩展归属 = NW-ARB-6 登记防自行实现）；
- **不做语音通道**（实时语音采集/编码/混音传输归 Audio/独立服务面，与"消息字节块传输"不同域）；
- **不做自动重连策略**（断线后重连节奏/退避策略归上层——自动重连引入隐式状态迁移，违"连接状态机显式"契约，§5；本模块仅上报 Dropped 终态）;
- **不做网络模拟高级面**（延迟/丢包/带宽抖动注入器属测试工具面，v1 仅经传输后端抽象的 Loopback 形态覆盖确定性测试，§2.1）；
  **拥塞控制不属本禁项**（R2/建-3 登记）：拥塞控制（传输层发送速率调节）归传输层 **internal** 实现面（§2.6 ABI 总表 internal 行），与上述"网络模拟高级面"（延迟/丢包/抖动**测试注入器**，测试工具域）**不同域**，勿混淆；
- **不做磁盘持久化/会话录制格式**（抓包回放、会话录制属诊断工具面，v1 不做；NW-ARB 关联留档）。

### 1.3 依赖上下（对照 DAG）

- **本模块依赖**（DAG 权威边，禁止增删，01 §3.1）：**Core**（`Network → Core`）；另有**显式允许观测边** `Network → Profiler`（低侵入打点，业务→Profiler 12 条显式允许边之一，01 §3.1 已登记行，与 global_deps.md `network: [core, profiler]` 一致，无 IN-ARB-5 式回填需求）；
- **允许依赖本模块**：**App（已登记落定）**——App→Network 上行消费边 **[AUTO] 已登记落定（NW-ARB-9 人工确认，2026-11-29，归档 NW-ARB-9.md；三处权威源同步回填：01 §3.1 App 行 / global_deps.md app 行 / engine_rules.yaml dag_edges）**，App 可直调 include 本模块公共 API（DEP-R01 合法）。历史口径留档（R2/P2-3 勘误 + ⑮批次回填口径）：该边曾三处权威源均未登记、⑮批次期间维持未登记并经服务注入临时口径承接——随 NW-ARB-9 确认一并落定，**服务注入临时口径废止**（历史注记不构成现状）；
- **允许依赖本模块（禁）**：**Editor 无 Network 直连边**（01 §3.1 Editor 行未列 Network——已核实，Editor 不得 include Network 头；未来确需须新增边走仲裁或经 App 服务注入）；
- **禁止的跨模块调用（无边即禁全集）**：Network 调用 Math/RAHI/ECS/Asset/Renderer/Scene/Physics/Animation/Audio/UI/Navigation/Localization/Streaming/Input/Editor（均无登记边，DEP-R01 未登记即违规；其中 ECS/Scene 为 DEP-R10 宪法字面条目加重禁令）——socket 平台差异（DEP-R03：平台适配只能出现在 Core 平台子层与 RAHI 后端子层）必须经 Core 注入的平台接口获取，**Core §2.9 网络原语组已落定增补（NW-ARB-4 方案 A，MODULE-BATCH-ARB11-19）**，Network 经该原语组获取 socket 能力；
- **下层禁反向**：Core/Profiler 不得感知 Network（DEP-R02）；
- **消费通道**（App→Network 边已登记落定，NW-ARB-9 确认，2026-11-29）：App 经直接调用公共 API（有边即可 include）与事件总线订阅连接状态事件（API-R05 通道 ②）；无 ECS 数据拉取通道（无 ECS 边，DEP-R10）；
- **装配路径**：启动期静态装配（App 装配序显式 Init；与 Input/Audio §1.3 同口径），生命周期与主循环全程绑定；App 侧消费/装配面为**静态依赖边直调**（服务注入临时口径已随 NW-ARB-9 确认废止，留档见 §9）。

---

## 2. 对外 API 契约

> 线程标注总口径（THR-R01，**逐签名标注**）：模块生命周期/会话与连接管理/消息收发调用/Update **[Game]**；状态查询/统计 **[Any]**（只读 POD 值拷贝，镜像发布见 §3.2）；事件订阅回调经 Core 总线同步点派发（回调天然 [Game]）。收发执行面（socket 收发/分片打包/心跳计时）不对外暴露（internal 线程面，**已落定 = NW-ARB-1 路线①：Network 自建专用收发线程 [Network]**，创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/network/`）；跨线程调用未标注接口需走消息队列（THR-R01）。
> ABI 档位：SessionHandle/ConnectionHandle/ChannelDesc/收发与生命周期签名/失败语义 **v1-frozen**；NetworkConfig/NetworkStats/事件载荷/通道族扩展 **v1-evolving**（只增不改，API-R03）。
> 失败表达统一口径（Animation §2.1 先例）：可失败 API 一律 `Result<T>`——错误码经 Result.code 携带，失败上下文经 MakeErr 走 Log（API-R04 错误不静默）；只读查询无失败路径。
> 签名记法：伪签名（意图级，非实现，零代码——遵循 Core §2 记法约定）。

### 2.1 模块生命周期与配置（v1-frozen 语义 / 配置字段 v1-evolving）

```
type NetworkConfig
  maxSessions: u16;  maxConnections: u16                       // 句柄表容量（耗尽返回 Null 并告警，Core §2.1 口径）
  mtuBytes: u16（默认 1200）                                    // 单帧有效载荷上限 = **分片触发阈值**（帧头后有效载荷
                                                               //  口径，R2/P2-1 落定：payload ≤ mtuBytes 单帧直发，
                                                               //  > mtuBytes 触发分片，见 2.4）
  fragMax: u16（默认建议 32）                                   // 单消息最大分片数（R2/P2-1 落定为 NetworkConfig
                                                               //  v1-evolving 字段）：**最大消息尺寸 = fragMax ×
                                                               //  (mtuBytes − 帧头开销)**，超限 → MessageTooLarge；
                                                               //  重组缓冲启动期预分配按 fragMax 上限核算（§3.3）
  sendQueueBytes / recvQueueBytes: u32                         // 收发队列容量（有界，THR-R03 禁无界）
  tickRateHz: u16（默认 30）                                    // 协议层心跳/ACK/重传计时推进频率（v1-evolving
                                                               //  字段，叶子期复核；§6 入站延迟上界依赖此值）
type TransportType : u8 { Udp, Tcp, Loopback }                 // **后端形态已落定 = NW-ARB-3 方案 A：UDP 可靠层
                                                               //  自研 + TCP + Loopback 三形态**（Udp = UDP 可靠层
                                                               //  自研 + Loopback 确定性测试形态；Tcp = 流封装可靠
                                                               //  通道；Loopback 为环回内存传输，无 socket，供
                                                               //  §8 并发/异常用例；零第三方网络库——NW-ARB-3
                                                               //  方案 C 随决议排除）

fn Init(NetworkConfig) -> Result<void>                         // [Game]；连接/会话句柄表、收发队列、缓冲池
                                                               //  一次性预分配（重组缓冲按 fragMax 上限核算，
                                                               //  §3.3；稳态零堆分配，MEM-R05；记账 Tag=Network，
                                                               //  NW-ARB-2 方案 C 落定）；
                                                               //  收发执行面启动（已落定 = NW-ARB-1 路线①：
                                                               //  自建专用收发线程 [Network]，创建权 = 宪法 v1.5
                                                               //  白名单成员）；
                                                               //  RegisterEvent(ConnectionStateChanged)（重名 →
                                                               //  Result 失败 = App 启动终止，工程错误口径）
                                                               //  失败 = Err 状态上报，App 裁量退出或降级运行
                                                               //  （模块不自裁，Input §5 口径同构）；Loopback 形态
                                                               //  下全量 API 可用（环回传输，非部分禁用）
fn Update(FrameTime) -> Result<void>                           // [Game]；每帧固定入口（见 §4.2）：
                                                               //  接收队列**水位统计**（recvQueueDepth）→ 连接
                                                               //  状态机推进 → 统计刷新；**不做消息搬运**——
                                                               //  实际排空由 PollMessages 执行（R2/P2-2 单一口径，
                                                               //  §2.3）
fn Shutdown()                                                  // [Game]；THR-R09 段位排布（§4.4）
```

### 2.2 会话与连接管理（v1-frozen）

```
type SessionHandle = Handle<Session>                           // 代际句柄（MEM-R04；Core 句柄语义，弱票据）
type ConnectionHandle = Handle<Connection>
enum ConnectionState : u8 { Disconnected, Connecting, Connected, Dropped }   // 单向迁移：Dis→Con→(Con|Drop)→Dis

type SessionDesc
  transport: TransportType;  maxConnections: u16
  channels: span<ChannelDesc>                                  // 通道表（会话级静态声明，≤8 条，编译期上限）
type ChannelDesc { channelId: u8; delivery: DeliveryType }
enum DeliveryType : u8 { ReliableOrdered, Unreliable, UnreliableLatest }
                                                               // ReliableOrdered：可靠有序（ACK+重传+序号）
                                                               // Unreliable：尽力送达（可丢、不保证序）
                                                               // UnreliableLatest：仅保留最新（覆盖旧，状态类消息）

fn CreateSession(SessionDesc) -> Result<SessionHandle>         // [Game]；O(1) 句柄结算；通道表校验失败
                                                               //  → InvalidParam（复用 Core 通用段）
fn DestroySession(SessionHandle) -> Result<void>               // [Game]；先级联断开其下全部连接（§4.4）；
                                                               //  代际递增，旧句柄失效
fn Listen(SessionHandle, endpoint) -> Result<void>             // [Game]；服务端监听；endpoint 为值语义地址
                                                               //  描述（经 Core §2.9 网络原语组表达，
                                                               //  NW-ARB-4 方案 A 落定）；
                                                               //  端口占用/权限失败 → ListenFailed（§5）；
                                                               //  Result<void> = **命令受理**（经 §3.2 命令队列
                                                               //  交 [Network] 收发面执行，非监听完成）；真实终态
                                                               //  （生效/失败）经 ConnectionStateChanged 事件对账
fn Connect(SessionHandle, endpoint) -> Result<ConnectionHandle>// [Game]；异步建连：立即返回 Connecting 态句柄，
                                                               //  不阻塞（THR-R08 零无限等待；握手由 [Network]
                                                               //  收发面推进，终态经事件/GetConnectionState 查询）
fn Disconnect(ConnectionHandle, reason: u8) -> Result<void>    // [Game]；优雅断连（尽力发送待发队列后迁移态）；
                                                               //  Result<void> = **命令受理**（非断连完成）；
                                                               //  真实终态经 ConnectionStateChanged 事件对账
                                                               //  （§3.2 命令队列单权威口径一致）
fn GetConnectionState(ConnectionHandle) -> ConnectionState     // [Any]；只读枚举，镜像发布可见性（§3.2）；
                                                               //  句柄代际失效 → Disconnected（不崩溃，MEM-R04）
```

### 2.3 消息收发（v1-frozen）

```
fn SendMessage(ConnectionHandle, channelId: u8,
               payload: span<const u8>) -> Result<void>        // [Game]；调用点即时 TryPush 入该连接发送队列
                                                               //  （O(1)，Audio P2-1 即时入队口径同构；不做批量
                                                               //  暂存）。payload ≤ **最大消息尺寸 = fragMax ×
                                                               //  (mtuBytes − 帧头开销)**（NetworkConfig v1-evolving
                                                               //  派生，R2/P2-1 统一口径），超限 → MessageTooLarge；
                                                               //  payload > mtuBytes 由收发面自动分片（触发阈值 =
                                                               //  mtuBytes，帧头后有效载荷口径，§2.4）；满载失败
                                                               //  语义按通道类别收口（§5）：Reliable=拒绝（
                                                               //  SendQueueFull，背压上层）/Unreliable=丢弃+计数/
                                                               //  UnreliableLatest=覆盖旧值；**本模块不解释 payload 内容**
type MessageView { connection: ConnectionHandle; channelId: u8;
                   payload: span<const u8> }                   // 只读字节块视图（API-R01 span；零拷贝）
fn PollMessages(SessionHandle,
                arena: FrameArena&) -> span<const MessageView>// [Game]；App 于 Update 后同帧调用（通道形态 =
                                                               //  NW-ARB-5，默认表述 = 轮询拉取）；**实际排空
                                                               //  唯一执行点**（R2/P2-2 单一口径：Update 不做消息
                                                               //  搬运，仅水位统计）——排空该会话接收队列至
                                                               //  App 传入 arena（O(消息数)）；arena 帧生命周期
                                                               //  **归属消费方（App）**，产物 = 本帧末有效
                                                               //  （MEM-R02 禁跨帧持有；与 Core Event payload
                                                               //  帧末契约同构口径，见 Core §2.8）
契约：SendMessage/PollMessages 均零阻塞（队列满即失败/丢弃，见 §5）；payload 内容语义归上层——
     本模块无消息类型系统、无业务字段解析（§2.4 边界）
```

### 2.4 字节流序列化边界（硬约束 4 落点，v1-frozen 边界）

```
职责分层（契约）：
  - 本模块（传输层字节流序列化）：帧封装（帧头/校验）、分片（**触发阈值 = mtuBytes，帧头后有效载荷
    口径**——payload ≤ mtuBytes 单帧直发，> mtuBytes 按 mtuBytes 切片，fragCount ≤ fragMax；最大
    消息尺寸 = fragMax × (mtuBytes − 帧头开销)，超限在 SendMessage 入口即拒绝 MessageTooLarge，
    不进入分片面）、重组（fragIndex/fragCount 拼装）、序号去重、ACK/重传计时段打包——全部为**线格式**
    操作，输入输出均为 span<const u8> 字节块；
  - 上层（业务序列化）：消息内容的编码/解码由上层提供回调/适配器实现（App 适配层自持 schema；
    经服务注入在 App 装配期注册，API-R05 通道 ③ 形态）——本模块**不调用、不注册、不感知**任何
    业务编解码器：SendMessage 收到的已是上层编码完成的字节块，PollMessages 交出的仍是字节块。
边界禁令：零业务 schema、零消息类型注册表、零字段解析；本模块对 payload 的唯一合法操作 =
     拷贝/切片/校验和计算（MEM-R08：传输层不假设布局，任何 trivially-copyable 假设均属越界）。
```

### 2.5 观测与错误码 — v1-evolving

```
type NetworkStats { u16 activeSessions; u16 activeConnections;
                    u64 bytesSentPerSec; u64 bytesRecvPerSec;
                    u32 sendQueueDepth; u32 recvQueueDepth;
                    u32 droppedUnreliableSent; u32 droppedRecv;
                    u32 retransmitCount; f32 rttMs; f32 updateMs }
fn QueryNetworkStats() -> NetworkStats                         // [Any]；只读 POD 值拷贝，状态镜像原子发布
                                                               //  （Audio P2-3 口径同构）；性能面板数据源；
                                                               //  recvQueueDepth 由 Update 水位统计刷新（P2-2）
打点：UpdateMs / DispatchMs 经 CPU Profile Zone（06 §3 口径，<100ns 开销）；边归属口径说明（Animation
     §2.5 同构）：CPU Zone 设施能力（BeginZone/EndZone 原语）归 Network→Core 依赖边（Core §2.10），
     业务打点调用走 Network→Profiler 显式允许观测边（01 §3.1）——双通道并存，各归其边；打点仅
     Update（水位统计/状态推进）与 PollMessages 排空两条关键路径，低侵入（不做逐连接 Zone）
事件：ConnectionStateChanged { session: SessionHandle; connection: ConnectionHandle;
                               oldState/newState: ConnectionState; reason: u8 } 经 Core 事件总线
     单向发布（DEP-R09：发布者不知订阅者；低频事件——仅状态迁移点发布，不逐消息；载荷 POD
     v1-evolving，Event ABI 冻结面不触碰——复用总线既有 ABI）
错误码 0x000F_xxxx Network 段子表（InvalidParam/NotFound/OutOfMemory/Timeout 等通用错误复用
     Core 通用段 0x0001，不经此表）：
  0001 ListenFailed（端口占用/权限不足/端点非法——§5 降级，非 Fatal）
  0002 ConnectTimeout（建连握手超时——伴随状态机迁移 Dropped）
  0003 ConnectionDropped（心跳超时/远端断开/协议致命错——错误码位 = 查询用状态位，与
       ConnectionStateChanged 事件为双通道对账面）
  0004 SendQueueFull（可靠通道发送队列满——背压语义，上层策略裁量）
  0005 MessageTooLarge（payload 超最大消息尺寸 = fragMax × (mtuBytes − 帧头开销)——工程错误，
       启动期可通过配置规避；注意与分片触发阈值 mtuBytes 口径区分：超 mtuBytes 走分片而非报错，
       仅超 fragMax 派生上限才报 MessageTooLarge——R2/P2-1 统一口径）
  0006 ProtocolMismatch（帧头魔数/版本不匹配——致命级，断开该连接）
段登记：0x000F 为 Network 预留段（衔接 0x000E UI 之后；0x000B~0x000E 本身亦未登记，五者同批
     回填，序 = 0x000B→0x000C→0x000D→0x000E→0x000F）；分段权威登记位置 = Core 详设 §2.2
     错误码分段登记表（Core §7 是 schemaId 持久化格式登记表，与本段无关，勿混引）；
     批处理范围 = Core §2.2 分段表同批回填 0x000B~0x000F 五段 + rules/engine_rules.yaml
     error_segments 节（Input 已发现现无该节，新建而非回填）= **NW-ARB-8 文档维护工单**
     （非裁决项；AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5 同构；批处理范围与 0x000B~0x000E
     合并执行单兼容——0x000F 追加进同一执行单，序尾追加不破坏已登记顺序）
```

### 2.6 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| SessionHandle/ConnectionHandle/ConnectionState/DeliveryType 枚举、CreateSession/DestroySession/Listen/Connect/Disconnect/GetConnectionState/SendMessage/PollMessages 签名、收发失败语义（§5 类别分派）、§2.4 序列化职责分层边界 | **v1-frozen** |
| NetworkConfig/SessionDesc/ChannelDesc 字段扩展（含 R2 新增 fragMax）、NetworkStats 字段、ConnectionStateChanged 事件载荷、通道族新增（如 ReliableUnordered）、传输地址类型 | v1-evolving |
| 分片/重组/ACK/重传实现、**拥塞控制策略**（传输层发送速率调节，R2/建-3 归属登记——非"网络模拟"测试工具域）、队列表布局、心跳 piggyback 实现、[Network] 收发线程内部排程、UDP 可靠层协议实现细节 | internal |

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

### 3.1 句柄与连接表（所有权）

```
SessionHandle / ConnectionHandle：代际句柄（Core Handle<T> 语义，MEM-R04）；句柄表归本模块
  （Owner 模块），Acquire/Release 仅 [Game]（Owner 主控线程）；句柄为弱票据——上层可缓存，
  每次解引用经本模块表校验代际；连接销毁（Disconnect 完成/协议致命错）时代际递增，旧句柄
  GetConnectionState 返回 Disconnected（不崩溃）；
连接对象生命周期：Created(Connecting) → Connected → Dropped/Disconnected → 表槽位回收
  （代际递增即刻）；槽位不迁移（无 Compact 需求，容量由 NetworkConfig.maxConnections 预分配）
```

### 3.2 跨线程通道与状态镜像（THR-R03）

```
发送路径：Game（SendMessage 调用点即时 TryPush）→ 每连接有界 SPSC 发送队列 → [Network]
  收发执行面消费
接收路径：[Network] 收发执行面 → 每会话有界 MPSC 接收队列 → Game（**PollMessages 排空至
  App 传入 FrameArena**——实际排空唯一执行点，Update 仅做水位统计不做搬运，R2/P2-2 单一口径）
队列容量 = NetworkConfig.sendQueueBytes/recvQueueBytes 字节预算（有界变体，THR-R03 禁无界）；
  满载语义按通道类别收口（§5），禁止阻塞生产者（Game 不等待、收发面不等待）
状态镜像：连接状态机唯一权威 = [Network] 收发执行面（迁移判定）；Game 侧只读镜像经原子发布
  （QueryNetworkStats/GetConnectionState [Any] 读镜像；Audio P2-3 同构口径）——Game 不直写
  连接态（Listen/Disconnect 等 [Game] 控制面动作经命令队列交收发面执行（§2.2 命令受理语义），
  单权威，真实终态经 ConnectionStateChanged 事件对账）
```

### 3.3 缓冲与内存所有权（MEM-R01/R05）

```
缓冲池：发送帧缓冲/接收帧缓冲/分片重组缓冲——启动期按 NetworkConfig 一次性预分配（重组缓冲按
  fragMax 上限核算：fragMax × (mtuBytes − 帧头开销) × 每连接在途分片窗口，窗口系数 = 叶子期
  复核项，R2/P2-1 口径）（**记账 Tag=Network——NW-ARB-2 已决议落定 = 方案 C，宪法 v1.5
  MemTag v1.2 九新 Tag 批次**），对象经池回收（Core PoolAllocator 语义），
  稳态零堆分配（MEM-R05 硬约束）；队列满载 = 拒绝/丢弃/覆盖（§5），禁止运行时扩容（扩容 =
  配置错误信号，报警面板红色）
消息批产物：PollMessages 输出驻留调用方（App）传入的 FrameArena（MEM-R02：帧末整体重置，禁跨帧
  持有；帧生命周期归属消费方）；本模块不持有消息批引用
```

### 3.4 禁止持有（结构性禁令）

- 连接/会话对象指针逃出模块边界（对外一律代际句柄，API-R01/MEM-R03）；
- Game 侧缓存接收队列内部指针/接收缓冲裸指针（只允许经 **PollMessages** 排空后的帧内产物——实际排空唯一执行点 = PollMessages，Update 仅水位统计不触碰消息数据面，P2-2 口径）；
- 收发执行面触碰任何上层对象（含经回调反向调用上层——本模块零业务回调注册，§2.4）；
- payload 内容的解释性状态（消息语义唯一归上层，§1.2）；
- FrameArena 产物指针跨帧持有（MEM-R02；arena 帧生命周期归属消费方 App）；
- 跨线程裸引用共享可变连接态（THR-R03：连接态唯一归 [Network] 收发执行面，Game 侧只见镜像与命令通道）。

---

## 4. 关键流程时序

### 4.1 初始化

```
App（装配）→ Network::Init(NetworkConfig{ maxConnections, mtuBytes=1200, fragMax=32,
  tickRateHz=30, … })
  ├─ 会话/连接句柄表、收发队列、帧缓冲/重组池一次性预分配（重组缓冲按 fragMax 上限核算，
  │   §3.3；记账 Tag=Network——NW-ARB-2 方案 C 落定；稳态零堆分配，MEM-R05）
  ├─ 收发执行面启动（**已落定 = NW-ARB-1 路线①：Network 自建专用收发线程 [Network]**——
  │   线程标注 [Network]，创建权 = 宪法 v1.5 Core 线程创建权白名单成员（04 §2.1 线程角色表
  │   增补 Network 线程角色 + THR-R06 allowed_dirs 增补 src/network/ 由宪法 v1.5 并行任务
  │   落地），驱动模型 = tick 驱动收发，§4.2）
  ├─ RegisterEvent(ConnectionStateChanged)（重名 → Result 失败 = App 启动终止，工程错误口径）
  ├─ 传输后端就绪（socket 能力经 Core §2.9 网络原语组获取 = NW-ARB-4 方案 A 落定；
  │   Loopback 形态无 socket 依赖，确定性测试面）
  └─ 返回 Result<void>；预算 <20ms（无资源加载、无 GPU 依赖）
装配点默认表述：Core/Asset 之后、Editor::Init 之前（与 Audio §4.1 同口径）；**App→Network 边
已登记落定（NW-ARB-9 人工确认，2026-11-29，归档 NW-ARB-9.md）：App 侧消费/装配面为静态依赖边
直调**（§1.3；服务注入临时口径废止留档）；App 详设装配序精确阶段位回填前置条件已解除
（文档维护项，随 App 详设落地回填）
```

### 4.2 每帧更新（Game 主线程驱动）

```
[Game 帧 N] 各模块 Update 序列中 App 调用 Network::Update(FrameTime)：
  ① 接收队列水位统计：读取每活跃会话 MPSC 水位 → NetworkStats.recvQueueDepth 刷新
     （持续满载 = 上层消费过慢告警）；**不做消息搬运**（R2/P2-2 单一口径——实际排空由
     App 随后调用 PollMessages 执行）
  ② 连接状态机推进：消费 [Network] 收发面镜像迁移（心跳超时判定/握手终态/致命协议错）→
     ConnectionStateChanged 事件经 Core 总线发布（下一同步点派发）；
     [Game] 控制命令（Connect/Disconnect/Listen 的执行确认）消费
  ③ 发送侧确认：ACK/重传计时段统计回收 → NetworkStats 刷新（rttMs/retransmitCount）
  ④ 返回：App 随即调用 PollMessages（传入本帧 arena）执行**实际排空**——消息搬运发生在
     该调用（O(消息数) 零拷贝视图，产物帧末有效；arena 帧生命周期归属消费方 App）
[Network] 收发执行面（**自建专用收发线程，与帧循环解耦——NW-ARB-1 路线①落定后的权威形态**；
  每 tick 1/tickRateHz）：
  ├─ 消费发送 SPSC → 分片/帧封装/打包 → socket send（非阻塞/有超时，禁止阻塞 Game）
  ├─ socket recv → 校验/去重/重组 → ACK/重传计时推进（tickRateHz）→ 入接收 MPSC
  └─ 状态机迁移判定（心跳超时 = tickRateHz × N 未收到对端心跳）→ 镜像发布
硬约束：收发面禁止触碰 ECS/Renderer/任何业务对象（THR-R04 精神延伸：IO 产物一律经队列交
  Game 消费，收发面只见字节块）；socket 操作必须有超时（THR-R08 同源精神）
```

### 4.3 异步路径（建连与消息往返）

```
Connect [Game] → 状态 Connecting（立即返回，零阻塞）→ [Network] 收发面握手（握手帧 → 对端确认）
  → Connected（镜像迁移 + 事件，Game 在 Update② 消费）| 超时 → ConnectTimeout + Dropped 迁移
SendMessage [Game] → 即时 TryPush（满载按通道类别失败/丢弃/覆盖，§5）→ [Network] 收发面下一 tick
  打包发送
  → ReliableOrdered：对端 ACK 确认，超时重传（重传上限 → Dropped 迁移，不静默）
  → Unreliable：发出即忘；UnreliableLatest：仅最新一帧在途（覆盖旧）
接收：对端帧 → 校验（失败丢弃+计数）→ 去重（序号）→ Reliable 缺口等待重传 → 重组完成
  → 接收 MPSC → Game PollMessages 排空消费（Update 仅水位统计，P2-2 口径）
契约：主线程零 socket 等待（所有阻塞面收敛于 [Network] 收发执行面，且有超时上界）
```

### 4.4 关停（THR-R09 段位）

```
停产帧 → Update 停调 → [Game] 全部会话 DestroySession（级联：每连接 Disconnect——待发可靠队列
   尽力发送 + join 有界超时，THR-R08；超时项强制 Dropped 迁移并记 Warn 日志，不无限等待）
→ 停 [Network] 收发执行面（**NW-ARB-1 路线①已落定：自建专用收发线程 [Network] 的关停序归
   模块 lifecycle——join 有界超时，排空细节按 [Network] 单线程 tick 驱动形态执行**）
→ 关闭传输后端（socket 关闭/Loopback 摘除）
→ 释放预分配缓冲（句柄表/队列/帧缓冲/重组池——重组池容量按 fragMax 上限核算，§3.3）
→ 分配器残留自检：MemTag（Tag=Network）统计非零残留 = Error 日志（不阻塞退出，Core §4.3 口径）
→ 模块逆序析构；无自有帧尾安全队列依赖（无 GPU 资源）、无 Job 依赖（NW-ARB-1 已落定自建
   线程形态，零 Job 提交）
```

---

## 5. 异常失败路径与降级

> Init 失败总语义：**状态上报，App 裁量退出或降级运行（模块不自裁，Input §5 口径同构）**；Loopback/Null 传输形态下全量 API 可用（环回收发，非部分禁用）。

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Init 失败（端口占用/权限/预分配失败） | Result{ListenFailed/OutOfMemory} 状态上报 | App 裁量：退出 / 降级运行（单机模式，上层概念）；模块不自裁 |
| 建连超时 | Result/事件 ConnectTimeout + 状态机迁移 Dropped | 不自动重连（上层策略，§1.2）；句柄代际失效安全 |
| 心跳超时/远端断开 | ConnectionDropped + 状态迁移 Dropped + 事件 | 该连接队列缓冲回收；会话其余连接不受影响（隔离粒度 = 连接） |
| 可靠通道发送队列满 | SendMessage 返回 SendQueueFull（背压，不排队等待） | 上层裁量（延迟重发/降频）；不阻塞 Game、不静默丢弃可靠消息 |
| 不可靠通道队列满/在途超限 | 丢弃 + droppedUnreliableSent 计数（不告警级） | UnreliableLatest = 覆盖旧值（语义即"仅最新"）；Stats 对账面 |
| 接收队列满（上层消费过慢） | 新消息丢弃 + droppedRecv 计数 + 水位告警（Update 水位统计先行暴露，P2-2 口径） | 收发面继续运行（不反压阻塞 socket 面）；持续满载 = 面板红色（消费侧配置错误信号） |
| 帧校验失败/半包/粘包 | 丢弃该帧 + 计数；分片重组缺口等待重传 | 不崩溃；流式字节边界由帧封装消解（TCP 粘包/UDP 截断均在传输层处理） |
| 协议魔数/版本不匹配 | ProtocolMismatch（致命级）→ 该连接立即断开迁移 Dropped | 不做运行时协议协商降级（传输后端三形态已落定 = NW-ARB-3 方案 A，版本协商策略 v1 不做，未来需求另行提请） |
| socket 错误（网络不可达/重置） | 状态机迁移 Dropped + 事件 + 错误码记录 | 连接粒度隔离；模块不崩溃、不重试（上层策略） |
| [Network] 收发执行面异常退出（极端） | **原子存活标志检出** + 有界 join 回收（R2/建-4：不依赖 join 阻塞检出）→ 全部连接强制 Dropped + Fatal 日志 | 模块进入不可用态（Err 上报，App 裁量重启装配）；不进程级 panic |
| 断连时有待发可靠队列 | 尽力发送（有界时间窗）→ 未确认项丢弃 | 关停路径有界（THR-R08/THR-R09）；不阻塞退出 |
| 稳态堆分配 >0（MemTag 监控，Tag=Network） | PERF 面板按 Tag=Network 定位分配点（NW-ARB-2 方案 C 落定） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现零分配 |
| 句柄代际失效（Dropped 后仍调用） | 全 API 幂等安全（状态查询返回 Disconnected / 发送返回 InvalidHandle） | 不崩溃（句柄代际结构性保证，MEM-R04） |

---

## 6. 性能预算与约束

| 项 | 预算 | 依据 |
|---|---|---|
| Update + PollMessages（水位统计+状态推进+统计刷新+排空搬运合计） | ≤0.3ms @16 连接 × 256 消息/帧 × 平均 256B（Game 线程串行） | PERF-R02 Game 线程 8ms 预算的分配（≤4%）；预算参数为 v1-evolving 初值，叶子设计期复核；P2-2 收口后 Update 与 PollMessages 分两项执行、预算合并核算 |
| 单消息处理摊还 | ≤1µs（校验+入队搬运，零拷贝视图） | 热点外推核算 |
| **入站延迟上界** | **1/tickRateHz ≈ 33ms @30Hz**（[Network] 收发面 tick 粒度决定的消息可达延迟上界；Game 侧消费另计——PollMessages 于 Update 后同帧执行，不引入额外整帧延迟） | R2/建-2 新增；tickRateHz 为 NetworkConfig v1-evolving 字段，**叶子期复核**（上界值随 tickRateHz 配置线性变化） |
| [Network] 收发执行面 CPU | ≤10% 单核 @ 16 连接 × 1Mbps 均值流量（tickRateHz=30） | 自建专用线程面（NW-ARB-1 路线①落定）；数值为叶子压测验收初值 |
| 常驻内存 | ≤8MB（句柄表+收发队列+缓冲池——重组缓冲按 fragMax 上限核算计入，默认配置满载；**记账 Tag=Network——NW-ARB-2 方案 C 落定**） | 与 Core/Job 常驻预算同量级口径 |
| 稳态堆分配 | 0/帧（预分配+池回收，Game 侧与 [Network] 收发面均零分配稳态） | MEM-R05 硬约束 |
| 打点开销 | ≤100ns/Zone，仅 2 Zone/帧 | 06 §3 CPU Zone 口径（设施依赖 Core §2.10，调用归属 Network→Profiler 观测边） |
| 主线程 socket 等待 | 0（全部阻塞面收敛于 [Network] 收发执行面且带超时上界） | THR-R08 / §4.3 契约 |
| Game 线程事件量 | ConnectionStateChanged 仅状态迁移点发布（低频）；单帧事件量计入 Core 总线 ≤1000 事件告警口径 | Core §6 事件风暴监控 |

**热点函数**：PollMessages 队列排空搬运（O(消息数) 内环，实际排空唯一执行点）、SendMessage 即时入队、收发面帧封装/校验和计算、分片重组拼装。**性能风险点**：① 上层消费过慢导致接收队列持续满载（Update 水位统计 recvQueueDepth 告警先行，队容量调整须回归 §6）；② 高连接数下收发面逐连接轮询开销（tick 分帧策略归 internal，叶子期复核）；③ 校验和计算在大 payload 下入热点（硬件 CRC 指令利用归 internal 实现面）。

**压测验收**（进入回归基准，与 06 §3 机制联动）：16 连接 × 256 消息/帧 @60fps × 30 分钟长跑（可靠通道零丢失 + 稳态零堆分配 + Game 线程 Update+PollMessages 合计中位 ≤0.3ms）；断线风暴注入（100 次建连/断连循环）→ 句柄代际安全 + 无泄漏；异常帧注入（随机字节流/超长帧/坏校验）→ 不崩溃 + 计数正确；Loopback 确定性回放：同发送序列 → 接收序逐位一致（ReliableOrdered 语义验证）；TCP/UDP 双形态 socket 路径冒烟（NW-ARB-3 方案 A 三形态回归）。

---

## 7. 序列化/持久化规则

- Network **无自有磁盘持久化格式**（§1.2 明确不做会话录制/抓包落盘）；**不占用 Core §7 schemaId 登记表**（该表为磁盘持久化格式登记面，本模块零登记；若未来登记录制格式，新增工单提请）；
- **线上帧格式（wire format）** = 传输层协议面：帧头字段（魔数/版本/会话连接标识/通道/序号/分片/校验）布局 **v1-frozen**（跨端互操作承诺）；版本字段自携于帧头，不匹配 → ProtocolMismatch 断开（§5），运行时协议协商降级 v1 不做（传输后端三形态已落定 = NW-ARB-3 方案 A，未来需求另行提请）；
- **传输后端形态口径（NW-ARB-3 方案 A 落定）**：Udp = UDP 可靠层自研（ACK+重传+序号去重自研实现，零第三方库）/ Tcp = 流封装可靠通道 / Loopback = 环回内存传输确定性测试面；零第三方网络库（DEP-R08/ARB-D01 白名单面零触碰）；
- **拥塞控制归属口径**（R2/建-3 登记）：拥塞控制（传输层发送速率调节）属传输层 **internal** 实现面（§2.6 ABI 总表 internal 行），策略选择在 NW-ARB-3 方案 A 三形态范围内演进——与 §1.2 "不做网络模拟高级面"（延迟/丢包/抖动**测试注入器**，测试工具域）**不同域**，不构成禁项，勿混淆；
- **业务序列化边界**（§2.4，硬约束 4）：消息内容的业务 schema/编码/解码全部归上层（App 适配层回调/适配器），本模块零业务 schema、零消息类型注册表；上层会话配置/连接参数的持久化由上层自行承担（无 ECS/Scene 边 → 无 Scene 序列化钩子适用面，区别于 Animation §7 口径）；
- NetworkConfig 为运行时装配配置（EngineConfig 域），非持久化承诺接口（internal 序列化面）。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 正常 | Loopback/真实双端建连握手全链（Connecting→Connected 事件序）；ReliableOrdered 发收往返有序零丢失；UnreliableLatest 覆盖旧值语义；多会话/多连接隔离（一连接 Dropped 不影响同会话他连接）；Disconnect 优雅断连（待发队列尽力发送后迁移，真实终态经事件对账——命令受理语义验证）；Listen 命令受理→生效事件对账链 |
| 边界 | payload=0/1/mtuBytes（分片触发阈值恰值，帧头后有效载荷口径）/超最大消息尺寸（MessageTooLarge，= fragMax × (mtuBytes − 帧头开销) 上限）；分片边界（payload = mtuBytes±1、fragCount = 1/fragMax 上限、恰超 fragMax 派生上限 → MessageTooLarge 拒绝于入口不入分片面）；重组缓冲预分配按 fragMax 上限核算的容量验证（满 fragCount 重组不溢出）；队列恰满/恰满+1 失败语义（按通道类别三分派）；maxSessions/maxConnections 耗尽返回 Null 句柄；channelId 越界（InvalidParam）；Null 句柄全 API 幂等安全（§5 末行） |
| 异常 | 坏校验帧丢弃计数；魔数/版本不匹配 → ProtocolMismatch 断开；序号缺口（Reliable 等待重传窗口）与重复帧去重；心跳超时 → Dropped；半包/粘包字节流边界（TCP 形态）；Connect 超时全链（无对端 Listen）；socket 错误注入（不可达/重置）→ 连接粒度隔离；Update 仅水位统计不做搬运的口径验证（Update 后未调 PollMessages → 消息留队 + recvQueueDepth 增长 + 满载按 §5 丢弃计数） |
| 并发 | [Network] 收发面 × Game 双线程队列压测（16 连接 × 10^6 消息零丢失（可靠）+ 零泄漏）；SendMessage 即时入队与 PollMessages 排空并发无竞争（SPSC/MPSC 契约用例；Update 仅水位统计不触碰消息数据面）；状态镜像 [Any] 读与收发面迁移写并发可见性（原子发布口径）；[Network] 收发面存活标志原子读写与 Game 侧检出并发；[Network] 收发线程关停排空无残留（Shutdown 有界 join + 强制终止路径，§4.4 lifecycle 口径）；断线风暴 100 次建连/断连循环句柄代际安全 |
| 性能 | §6 压测项进回归基准；updateMs Zone 与 NetworkStats 对账；入站延迟上界 1/tickRateHz 实测对账（建-2）；常驻内存满载 ≤8MB 验证；30 分钟长跑稳态零堆分配（MemTag 速率表，Tag=Network） |
| 合规 | **零 ECS/Scene 符号扫描（DEP-R10：Network 编译单元对 ecs/scene 头与符号的引用应为零——banned_edges 机读 + 本用例人工审计双保险）**；无边即禁全集扫描（Math/RAHI/Asset/Renderer/Physics/Animation/Audio/UI/Navigation/Localization/Streaming/Input/Editor 符号零引用，DEP-R01）；零平台条件编译宏（DEP-R03——socket 差异必须经 Core §2.9 网络原语组，NW-ARB-4 方案 A 落定）；零业务消息 schema/消息类型注册表（§2.4 边界审计：模块内无业务字段解析路径）；零第三方网络库符号（NW-ARB-3 方案 A 落定——UDP 可靠层/TCP/Loopback 全自研，DEP-R08 白名单面零触碰）；直接 new/delete 零引用（MEM-R01）；Profiler Zone 仅 2 处（低侵入口径审计，调用归属 Network→Profiler 观测边）；自动重连逻辑零存在（§1.2 禁项审计）；[Network] 线程创建合规（NW-ARB-1 路线①落定——创建权 = 宪法 v1.5 白名单、THR-R06 allowed_dirs 含 src/network/ 机读核对）；MemTag 记账仅 Tag=Network（NW-ARB-2 方案 C 落定，v1.2 枚举合规扫描） |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明（含候选方案） |
|---|---|---|---|
| NW-ARB-1 | 收发执行面线程归属 | C-ARB-6（IO 线程先例口径=资源模块自建）/ THR-R06 / Core §2.7 JobQueue | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 路线①：Network 自建专用收发线程 [Network]**——线程标注 [Network]，创建权 = 宪法 v1.5 Core 线程创建权白名单成员（04 §2.1 线程角色表增补 Network 线程角色 + THR-R06 allowed_dirs 增补 `src/network/`，随宪法 v1.5 并行任务落地）；C-ARB-6 口径扩展至 Network 的疑问随决议消除（自建获白名单授权）。原方案 B=Job Background 提交、方案 C=Core 统一创建租借排除留档。正文 §2/§3/§4/§5/§6/§8 已按落定值回填 |
| NW-ARB-2 | Network 内部记账 MemTag 归属 | MemTag 枚举面（宪法 v1.5 MemTag v1.2）/ MEM-R01 | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 方案 C：新增 Tag=Network**（MemTag v1.2 九新 Tag 批次落定，ARB-D06 枚举递增通道，先例=R-ARB-6+S-ARB-5 增补 RAHI/Scene 流程成熟）；方案 A=借 Tag=Temp + 面板标注、方案 B=借 Tag=RAHI/Scene（无语义同构）排除留档。正文 §3.3/§4.1/§4.4/§5/§6/§8 已按落定值回填 |
| NW-ARB-3 | 传输后端形态与第三方依赖 | DEP-R08 / ARB-D01 / §5 ProtocolMismatch 行 | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 方案 A：UDP 可靠层自研 + TCP + Loopback 三形态**（零第三方网络库，DEP-R08/ARB-D01 白名单面零触碰；方案 B=仅 TCP 起步、方案 C=引入第三方网络库排除留档）；关联的运行时协议版本协商策略（§7）v1 不做，未来需求另行提请。正文 §2.1/§5/§6/§7/§8 已按落定值回填 |
| NW-ARB-4 | Core 平台层网络原语增补 | DEP-R03（平台差异必须经 Core 注入的平台接口）/ Core §2.9 平台层（v1-frozen 抽象 / v1-evolving 能力查询字段） | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 方案 A：Core §2.9 平台层新增网络原语组**（v1-evolving 只增通道登记，跨模块接口增补项——socket 收发（非阻塞 send/recv）、端点地址解析、非阻塞超时原语；IN-ARB-10 先例同构；Core 详设 §2.9 增补随本批次回填落地）。方案 B=平台条件编译白名单目录（违 DEP-R03 字面）、方案 C=服务注入第三方封装（与 L2 独立性冲突）排除留档。正文 §1.3/§2.2/§4.1/§8 已按落定值回填 |
| NW-ARB-5 | 接收通道形态 | §2.3 / API-R05 | **waiting-arbitration（未决议，维持登记）**。A=轮询拉取 PollMessages（App 于 Update 后同帧调用、传入 arena 排空消费，本文默认表述且为 R2/P2-2 后的**唯一实际排空执行点**；与帧节拍对齐、零事件风暴风险）vs B=事件推送（消息经 Core 总线逐条 Publish——违背 Core 单帧 ≤1000 事件告警口径的高频面，且 Event payload 帧末契约与网络缓冲生命周期耦合，倾向排除留档）vs C=混合（状态事件走总线 + 消息走轮询 = 本文现状，作为 A 的补充说明） |
| NW-ARB-6 | 加密/压缩/大厅级扩展归属 | 职责口径（01 §2"网络传输与会话管理"）/ 硬约束 8 | **waiting-arbitration（未决议，维持登记）**。A=v1 不做，仅登记防自行实现（本文默认表述）：通道加密（TLS/DTLS 选型落地）、载荷压缩、大厅/匹配/房间业务均属扩权项，确需时走职责边界修订仲裁 vs B=预留加密 Hook 接口位（v1 不实现，接口占位是否登记随裁决——占位亦属 API 面扩张，保守不做） |
| NW-ARB-7 | 会话/连接抽象对称性 | §2.2 / 职责口径 | **waiting-arbitration（未决议，维持登记）**。A=C/S 双角色显式（Listen/Connect 分列，本文默认表述；状态机单权威清晰）vs B=对称 Peer 抽象（统一端点模型，消除 Listen/Connect API 分叉——v1-frozen 签名面影响，需在叶子拆分前落定）vs C=A 基础上预留 Peer 统一视图（v1-evolving 通道，零签名改动） |
| NW-ARB-8 | 0x000F 错误码段批处理回填 | Core §2.2 错误码分段登记表（分段权威位置；Core §7 为 schemaId 持久化格式登记表，与此无关）/ rules/engine_rules.yaml error_segments | 文档维护项（同 AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5 性质），非裁决项。批处理范围 = Core §2.2 分段表**同批回填 0x000B（animation）/0x000C（input）/0x000D（audio）/0x000E（ui）/0x000F（network）五段**，按 0x000B→0x000C→0x000D→0x000E→0x000F 序登记 + rules/engine_rules.yaml **新建 error_segments 节**（现无该节，非回填既有节）；**批处理范围与 0x000B~0x000E 合并执行单兼容**（0x000F 追加进同一执行单，序尾追加不破坏已登记顺序） |
| NW-ARB-9 | App→Network 边登记核实回填（R2/P2-3 口径改写） | 01 §3.1 边清单 / global_deps.md / engine_rules.yaml dag_edges（三处权威源） | **【已决议 2026-11-29，人工确认登记，归档 NW-ARB-9.md】落定 = 确认登记：App→Network 上行消费边 [AUTO] 已登记落定**——三处权威源同步回填（01 §3.1 App 行增补 Network / global_deps.md app 行增补 network / engine_rules.yaml dag_edges App 行增补 Network），本详设 §1.3/§4.1 同批回填（"允许依赖本模块"= App 已登记落定、装配为静态依赖边直调）；R2/P2-3 勘误与 ⑮批次"未确认/服务注入临时口径"均为历史口径留档，**服务注入临时口径废止**；pipeline_status.md 网络行勘误（R2 批处理附带项——Profiler 观测边漏记订正）随本工单同批执行。回填时点约束已满足：先于 Network 叶子编码（DEP-R01 机读校验 [AUTO] 生效前） |

> 工单移交：以上工单由 engine-architecture-guardian 收集为权衡工单。**⑮批次决议（MODULE-BATCH-ARB11-19）已回填：NW-ARB-1=路线①（自建收发线程 [Network] 落定）+ NW-ARB-2=C（MemTag=Network 落定）+ NW-ARB-3=A（UDP 可靠层自研+TCP+Loopback 三形态落定）+ NW-ARB-4=A（经 Core §2.9 网络原语组获取 socket 能力落定）；NW-ARB-9 已决议（2026-11-29 人工确认登记，归档 NW-ARB-9.md）——App→Network 上行消费边 [AUTO] 已登记落定（三处权威源同步回填），服务注入临时口径废止**；NW-ARB-5/6/7 维持登记口径（本文档默认表述不构成裁决）；NW-ARB-8 为文档维护批处理项（非裁决项）。

---

## 自查记录（生成侧，随文档归档）

- 章节完整性：§0~§9 十节全有；14 项必备内容逐项落位——§0 评审记录（R1 通过 + R2 修订轮次行 + R3 决议回填行 + R4 NW-ARB-9 确认登记回填行）/§1 定位与边界（1.2 明确不做逐条禁项 + 拥塞控制归属登记）/§2 对外 API 契约（签名级 + 逐签名线程标注 + ABI 档位标注 + §2.6 ABI 总表 + §2.5 错误码段 0x000F 顺延申请）/§3 数据模型与所有权、生命周期、指针引用约束（3.1~3.4）/§4 关键流程时序（4.1 初始化/4.2 每帧/4.3 异步/4.4 销毁）/§5 异常失败路径与降级（含降级矩阵 + 存活标志检出口径）/§6 性能预算（预算表含入站延迟上界行 + 热点 + 风险 + 压测）/§7 序列化/持久化规则（含"不适用"显式声明 + 拥塞控制归属登记 + NW-ARB-3 落定形态口径）/§8 测试清单（正常/边界/异常/并发/性能/合规六类）/§9 遗留待决策点（方案级候选）；
- 依赖边与 DAG 一致：出边仅 Network→Core + Network→Profiler（显式允许观测边，01 §3.1 已登记行）；无 ecs/scene 出边（DEP-R10）；入边 App→Network 已登记落定（NW-ARB-9 确认，2026-11-29，三处权威源同步回填，R4 回填口径——DEP-R01 [AUTO] 合法，App 直调 include 合规）；
- R4 回填一致性核对：NW-ARB-9 已决议口径在 §0（R4 行）/§1.3（允许依赖本模块/消费通道/装配路径）/§4.1（装配点表述）/§9（NW-ARB-9 行【已决议】）/工单移交注记 五处一致；"服务注入临时口径"全文已改口径为历史留档+废止，正文无"边未登记"现状表述残留（仅 R2/R3 历史轮次记录与 §9 历史口径留档保留原文）；
- R3 决议回填一致性核对：NW-ARB-1 落定 [Network] 自建线程（线程标注总口径/§2.1/§3.2/§4.1/§4.2/§4.3/§4.4/§5/§6/§8 同步，无"waiting-arbitration"残留表述于已决议面）；NW-ARB-2 落定 Tag=Network（§3.3/§4.1/§4.4/§5/§6/§8 同步）；NW-ARB-3 落定三形态（§2.1/§5/§6/§7/§8 同步）；NW-ARB-4 落定经 Core §2.9 网络原语组（§1.3/§2.2/§4.1/§8 同步）；
- R2 一致性核对：分片触发阈值（mtuBytes）与 MessageTooLarge 上限（fragMax × (mtuBytes − 帧头开销)）双口径全文唯一（P2-1：§2.1/§2.3/§2.4/§2.5/§3.3/§6/§8 同步）；排空单一口径（P2-2：Update 仅水位统计、PollMessages 唯一排空点，§2.1/§2.3/§3.2/§3.4/§4.2/§4.3/§5/§6/§8 同步，无互斥表述残留）；
- 零 ecs/scene 引用面：全文仅以禁令/合规口径出现；零代码/shader/CMake（伪签名为 Core §2 记法约定的意图级描述）。
