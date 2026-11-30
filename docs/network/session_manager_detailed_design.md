# Network 叶子详设：NW-2 会话与连接管理（session_manager）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[network_module_detailed_design.md](../network_module_detailed_design.md) v1.3 §2.2 / §3.1 / §3.2（Game 侧读取口径）/ §3.4 / §5 / §8 · 拆分：[split_L1.md](split_L1.md) §3 NW-2 行（**叶子表唯一权威**）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈**330 行**（**≤500 达标，零豁免**）
> **硬红线合规行（DEP-R10 UE 复制层禁对标禁令，逐叶登记）**：本叶零自动实体复制、零快照同步、零属性同步设计；零 FRepLayout/ReplicationGraph/快照复制任何对标引用；零 ecs/scene 符号（banned_edges `Network→ECS/Scene`，DEP-R10）；业务消息 schema/大厅匹配（会话/连接分组**仅作传输容器**，无匹配业务语义）/加密落地/语音/自动重连（仅上报 Dropped 终态，零重连策略类型位）/网络模拟器/会话录制零出现（§1.2 十条禁项承接见 §1.4/§8）
> **决议内化（工单包⑮ + NW-ARB-9，2026-11-29）**：NW-1=路线① [Network] 自建收发线程（**本叶零线程原语触碰**——仅经 NW-4 命令队列端点交互）· NW-2=C MemTag=Network（句柄表实体经 NW-4 池载体预分配，零直接分配）· NW-3=A 三形态（经 SessionDesc.transport 值透传，零形态感知）· NW-4=A 端点经 Core §2.9 值语义表达（EndpointValue，零平台符号）· App→Network 入边已登记静态依赖边（NW-ARB-9）——本叶承载模块公共控制面签名 · 分片阈值/排空口径不触本叶 · 错误码 0x000F 段引用登记（NW-ARB-8）
> MemTag：Tag=Network（NW-2 方案 C 落定）——本叶全部实体经 NW-4 池载体取用，**本叶零直接分配调用**
> 依赖权威核对：global_deps.md v1.4 `network: [core, profiler]` ≡ engine_rules.yaml dag_edges；**本叶模块级仅落 Core**（Profiler 零引用）；层内边集 = {NW-2→NW-1, NW-2→NW-4}（split_L1 §4 权威，核对一致）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| guardian 叶子评审 | 评审通过 | 新模块第二批叶子评审（2026-11-29，归档 MODULE2-LEAF-RELEASE.md）：无硬违规，叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，编码闸门开放 |
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

Game 侧**控制面**：CreateSession/DestroySession/Listen/Connect/Disconnect/GetConnectionState 的 O(1) 句柄结算与命令受理入队；句柄表代际管理（MEM-R04）；连接对象槽位生命周期（槽位不迁移）。**Result&lt;void&gt; = 命令受理非完成**（真实终态经 ConnectionStateChanged 事件对账——顶层详设建-1 口径）。

### 1.2 做什么 / 不做什么

- **做**：
  - 会话/连接句柄表结算（O(1)；耗尽返回 Null 句柄 + 告警——Core §2.1 口径）；
  - 通道表校验（SessionDesc.channels ≤8 条编译期上限，失败 InvalidParam 复用 Core 通用段）；
  - Listen/Connect/Disconnect **命令受理语义**（受理结果经 NW-4 命令队列入队端点交 [Network] 收发面执行；真实终态事件对账）；
  - DestroySession 级联断开其下全部连接（先级联后销毁）；
  - 代际递增与旧句柄幂等安全（GetConnectionState 失效返回 Disconnected 不崩溃，MEM-R04）；
  - 连接态镜像**只读读取**（[Any]，镜像发布归 NW-4）。
- **不做**：命令执行（NW-4 编排）、状态机迁移判定（唯一权威 = [Network] 收发面）、消息收发（NW-3）、句柄表/缓冲预分配（NW-8 调 NW-4 池载体）、Endpoint 平台解析（NW-7/Core §2.9 接缝）、线程创建/join/存活标志（NW-4 私有）、重连策略（§1.2 禁项——Dropped 即终态）。

### 1.3 允许依赖

- **层内**：NW-1（Handle/Desc/枚举/Config/EndpointValue）；NW-4（**命令队列入队端点 + 状态镜像读取端点**——仅队列端点操作，零线程原语）；
- **模块级**：Core（Result/Handle/span）。

### 1.4 禁止依赖 / 禁止调用清单

- **ecs/scene 一切符号**（DEP-R10；banned_edges 机读——会话/连接容器为纯传输容器，无实体挂载位、无属性同步位、无快照位）；
- NW-3/NW-5/NW-6/NW-7/NW-8 符号（层内无边即禁）；
- 线程创建/join/存活标志写入原语（NW-4 私有线程面——split_L1 落位段）；
- socket/Core §2.9 平台符号（经 NW-7 唯一接缝）；
- SendMessage/PollMessages（归 NW-3——控制面与消息面分离）；
- **直接写连接态**（Game 不直写，命令通道单向——顶层详设 §3.2 单权威口径）；
- 业务回调注册（§2.4 零业务回调）；ecs/scene/Math/Asset/Renderer 等一切无登记边符号（DEP-R01/DEP-R10）；
- 自动重连任何类型/策略占位（§1.2 禁项封口）。

---

## 2. 对外公开 API 契约

> 本叶承载模块**公共控制面签名**（App 经已登记静态依赖边直调，NW-ARB-9；类型面归 NW-1）。签名档位 **v1-frozen**（顶层详设 §2.6 总表）。

```
fn CreateSession(SessionDesc) -> Result<SessionHandle>          // [Game]；O(1) 句柄结算；通道表校验
                                                                //  失败 → InvalidParam（Core 通用段）；
                                                                //  maxSessions 耗尽 → Null 句柄 + 告警
fn DestroySession(SessionHandle) -> Result<void>                // [Game]；先级联断开其下全部连接
                                                                //  （逐连接 Disconnect 受理）后代际递增；
                                                                //  旧句柄失效
fn Listen(SessionHandle, endpoint: EndpointValue) -> Result<void>
                                                                // [Game]；服务端监听；Result = **命令受理**
                                                                //  （命令队列入队，非监听完成）；端口占用/
                                                                //  权限失败 → ListenFailed 经事件对账（§5）
fn Connect(SessionHandle, endpoint: EndpointValue) -> Result<ConnectionHandle>
                                                                // [Game]；异步建连：立即返回 Connecting 态句柄，
                                                                //  零阻塞（THR-R08）；握手由 [Network] 面推进，
                                                                //  终态经事件/GetConnectionState 查询
fn Disconnect(ConnectionHandle, reason: u8) -> Result<void>     // [Game]；优雅断连；Result = **命令受理**
                                                                //  （非断连完成）；真实终态经事件对账
fn GetConnectionState(ConnectionHandle) -> ConnectionState      // [Any]；只读枚举（NW-4 镜像读取）；
                                                                //  句柄代际失效 → Disconnected（不崩溃）

// ── 叶内内部面（NW-8 关停编排调用，模块外不可见）──
fn CascadeDisconnectAll() -> Result<void>                       // [Game]；Shutdown 停产帧逐一 DestroySession
                                                                //  级联（NW-8 THR-R09 序列落位）
fn SessionSlotCapacity() -> u16                                 // [Any]；核账读面（NW-8 MemTag/常驻核算）
```

- **线程约束（THR-R01 逐签名）**：CreateSession/DestroySession/Listen/Connect/Disconnect/CascadeDisconnectAll = **[Game]**（Owner 主控线程，句柄表 Acquire/Release 单写者）；GetConnectionState/SessionSlotCapacity = **[Any]**（只读镜像/只读容量，无锁读）；命令受理入队 = 即时 TryPush 语义（零阻塞）；
- **ABI 稳定标记**：六公共签名 + 失败语义 = **v1-frozen**；SessionDesc/ChannelDesc/EndpointValue 字段 = v1-evolving；句柄表布局/命令队列内部形态 = internal；
- **错误码**：InvalidParam/Null 句柄耗尽 → Core 通用段；ListenFailed/ConnectTimeout/ConnectionDropped 经 0x000F 段（NW-ARB-8 引用登记）随事件对账通道携带。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
SessionTable { HandleTable<Session>（maxSessions 预分配，NW-8 Init 经 NW-4 池载体） }
ConnectionTable { HandleTable<Connection>（maxConnections 预分配，同上） }
Connection 槽位 { 代际 u32; 状态镜像读取端点（NW-4 原子发布，本叶只读）; 所属会话句柄; 通道表快照 }
```

- **所有权**：句柄表归本叶（Owner = Network，主控线程 [Game]）；连接状态机唯一权威 = [Network] 收发面（NW-4）——本叶持有**只读镜像端点**，不持有可变连接态；
- **生命周期**：连接对象 Created(Connecting) → Connected → Dropped/Disconnected → 表槽位回收（代际递增即刻）；槽位不迁移（无 Compact 需求）；会话销毁 = 级联断连后槽位回收；
- **指针/引用约束**：
  - 连接/会话对象指针**逃出模块边界即违例**（对外一律代际句柄，API-R01/MEM-R03）；
  - 禁止跨线程裸引用共享可变连接态（THR-R03——连接态唯一归 [Network] 面，本叶只见镜像与命令通道）；
  - EndpointValue 值语义（零平台指针穿透）；
- **内存**：零直接分配（实体经 NW-4 池载体预分配，记账 Tag=Network；MEM-R05 稳态零堆分配）。

---

## 4. 关键时序流程

- **初始化（NW-8 编排）**：NW-8 调 NW-4 PreallocateQueuesAndPools 预分配句柄表/池（Tag=Network）→ 本叶挂接表端点（零自建实体）；本叶无独立 Init；
- **建连异步时序（Game 侧视角）**：Connect [Game] → 句柄结算 O(1) + Connecting 态句柄立即返回（零阻塞）→ 命令经 NW-4 队列交 [Network] 面 → 握手终态 → NW-4 镜像迁移 + ConnectionStateChanged 事件 → Game 于 Update② 消费 / GetConnectionState 查询；
- **命令受理时序**：Listen/Disconnect [Game] → 受理校验（句柄代际/会话态）→ 命令队列即时入队 → Result&lt;void&gt; 返回（受理非完成）→ 真实终态事件对账；
- **级联销毁时序**：DestroySession [Game] → 遍历其下连接逐个 Disconnect 受理 → 会话槽位回收 + 代际递增 → 旧句柄幂等失效；
- **销毁（NW-8 THR-R09 编排）**：CascadeDisconnectAll（停产帧）→ 表实体随 NW-4 ReleaseQueuesAndPools 释放 → 本叶零残留。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 句柄表耗尽 | Null 句柄返回 + 告警（Core §2.1 口径，非 Fatal） | 上层裁量；容量由 NetworkConfig 预分配（扩容 = 配置错误信号） |
| 通道表校验失败 | InvalidParam（CreateSession 入口即拒） | 工程错误，启动期可规避 |
| 命令队列满（受理入队失败） | Result 失败（工程告警级——控制命令低频，满载 = [Network] 面异常信号） | 不阻塞 Game；存活标志检出联动（NW-3/NW-8） |
| Listen 端口占用/权限 | 受理成功但执行失败 → ListenFailed 经事件对账（非 Fatal） | App 裁量退出/降级运行（模块不自裁） |
| 句柄代际失效后调用 | 全 API 幂等安全（查询返回 Disconnected / 命令受理返回 InvalidHandle 级失败） | 不崩溃（MEM-R04 结构性保证） |
| DestroySession 时仍有在途连接 | 级联 Disconnect 受理逐一下发；待发可靠队列尽力发送归 NW-4/NW-6 关停面 | 有界（THR-R08/THR-R09）；不无限等待 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| CreateSession/Connect/Disconnect/GetConnectionState | O(1)，≤2µs（结算 + 入队） | 控制面低频，零阻塞承诺（THR-R08） |
| 句柄表常驻 | maxSessions × maxConnections 槽位（计入模块 ≤8MB 常驻预算，Tag=Network） | 满载预分配，运行时零扩容 |

- **热点**：GetConnectionState（[Any] 高频只读镜像读——原子读 O(1)）；代际校验（每次解引用路径）；
- **复杂度**：全部 O(1)（级联销毁 O(连接数)，连接数受 maxConnections 上界约束）；
- **压测指标**：断线风暴 100 次建连/断连循环 → 句柄代际安全 + 无泄漏（顶层详设 §8 并发类回归项，本叶承载句柄面用例）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（句柄表为纯内存态；模块零磁盘持久化——顶层详设 §7；会话配置/连接参数持久化归上层 App 自担）；
- 零 Core §7 schemaId 登记；零 wire format 参与（协议面归 NW-1/NW-5）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | CreateSession→Listen/Connect→事件对账全链（**命令受理语义验证**：Result≠完成、终态经 ConnectionStateChanged 事件对账）；DestroySession 级联断连全连接；GetConnectionState 镜像读取与事件迁移一致 |
| 边界 | maxSessions/maxConnections 耗尽返回 Null 句柄 + 告警；channelId 越界/通道表 >8 条 → InvalidParam；Null 句柄/代际失效句柄全 API 幂等安全（查询 Disconnected、命令受理拒绝）；通道表 0/1/8 条边界 |
| 异常 | Listen 端口占用 → 受理成功但 ListenFailed 事件对账（双通道对账面验证）；代际递增后旧句柄全部失效；命令队列满受理失败路径（不阻塞不静默）；级联销毁中有在途连接的有界处理 |
| 并发 | 句柄表 [Game] 单写者与 [Any] 只读并发（无锁读可见性）；断线风暴 100 次建连/断连循环句柄代际安全 + 无泄漏；命令受理与 [Network] 面终态回流并发对账（事件序单调） |
| 合规 | **DEP-R10 扫描：零 ecs/scene 符号（banned_edges 机读 + 人工审计双保险）；零 FRepLayout/ReplicationGraph/快照复制/属性同步对标符号 pattern 扫描（硬红线 §8 用例）**；零线程原语符号（NW-4 私有面隔离核对）；零 socket/Core §2.9 符号；零自动重连类型/策略占位扫描；零业务回调注册位扫描；句柄指针零出边界（API-R01 扫描）；实体分配记账仅 Tag=Network（零直接分配调用核对） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NW-T2 | 通道表校验时机：CreateSession 入口即校验（当前设计）vs Listen/Connect 时再校验 | A=入口即校验（失败前移，InvalidParam 启动期可规避）；B=执行时校验（受理面减负，但失败反馈延迟到事件对账） | 模块公共 CreateSession 语义（v1-frozen 失败语义面） | **倾向 A**（失败前移，与 MessageTooLarge 入口拒绝口径同构；不改签名仅失败时点口径，冻结面零触碰） |
| — | C/S 双角色 vs 对称 Peer 抽象 | 维持顶层 NW-ARB-7 **waiting-arbitration 登记**（默认 Listen/Connect 分列）；B 触 v1-frozen 签名面——**冻结面触碰不预设结论** | 本叶 API 面（落定后叶内修订，无需重拆） | 不预设（维持登记） |
