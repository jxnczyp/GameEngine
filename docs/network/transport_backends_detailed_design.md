# Network 叶子详设：NW-7 传输后端三形态（transport_backends）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**（待 engine-architecture-guardian 叶子评审）
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[network_module_detailed_design.md](../network_module_detailed_design.md) v1.3 §2.1（TransportType 段）/ §4.1（后端就绪段）/ §4.2（socket 收发两行）/ §4.4（后端关闭段）/ §5（socket 错误/ListenFailed/ProtocolMismatch 行）/ §7（传输后端形态口径段）/ §8 · 拆分：[split_L1.md](split_L1.md) §3 NW-7 行（**叶子表唯一权威**）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈**390 行**（**≤500 达标，零豁免**；接近预算 390 行——split_L1 越界风险点预留裁剪方向 = 后端三形态共享面外提 internal 子单元（同叶内组织，非重拆），超限时再评估，非本层决策——P3-1，2026-11-29）
> **硬红线合规行（DEP-R10 UE 复制层禁对标禁令，逐叶登记）**：本叶零自动实体复制、零快照同步、零属性同步设计；零 FRepLayout/ReplicationGraph/快照复制任何对标引用；零 ecs/scene 符号（banned_edges `Network→ECS/Scene`，DEP-R10）；业务消息 schema/大厅匹配/加密落地/语音/自动重连/**网络模拟器（延迟/丢包/抖动注入器 = §1.2 禁项，v1 不做——Loopback 确定性测试面不是模拟器）**/会话录制零出现（§1.2 十条禁项承接见 §1.4/§8）
> **决议内化（工单包⑮ + NW-ARB-9，2026-11-29）**：NW-1=路线①（本叶收发函数由 [Network] tick 面调用——本叶零线程原语）· NW-2=C MemTag=Network（缓冲经 NW-4 池载体传入，零直接分配）· **NW-3=A 本叶即三形态落定主体**：Udp = Core §2.9 socket 非阻塞收发封装 / Tcp = 流封装可靠通道（粘包/半包经帧封装消解）/ Loopback = 环回内存帧管道（无 socket、确定性回放）· **NW-4=A 本叶即 Core §2.9 平台原语唯一接缝叶**（DEP-R03：平台差异必须经 Core 注入的平台接口——socket 非阻塞收发/端点解析/超时原语全经 Core §2.9，其余七叶零平台条件编译）· App→Network 入边已登记静态依赖边（NW-ARB-9）· 分片阈值/排空口径不触本叶 · 错误码 0x000F 段引用登记（NW-ARB-8）
> MemTag：Tag=Network——后端缓冲经调用方（NW-4 池载体）供给，本叶零直接分配（后端内部唯一例外 = Loopback 管道启动期一次性分配，Init 期执行，稳态零分配）
> 依赖权威核对：global_deps.md v1.4 `network: [core, profiler]` ≡ engine_rules.yaml dag_edges；本叶模块级落 **Core（§2.9 网络原语组）**（Profiler 零引用）；层内边集 = {NW-7→NW-1}（split_L1 §4 权威，核对一致）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

NW-3 方案 A 三形态的**统一后端抽象面**——接口交付/接收对象均为**帧字节块**（同构接缝）：Udp = Core §2.9 原语组 socket 非阻塞收发封装；Tcp = 流封装可靠通道（粘包/半包字节流边界经帧封装消解）；Loopback = 环回内存帧管道（无 socket、确定性回放）。**Core §2.9 平台原语（NW-4 方案 A）与 DEP-R03 平台差异的唯一接缝叶**。

### 1.2 做什么 / 不做什么

- **做**：
  - 三形态统一后端接口（帧字节块交付/接收 + 形态生命周期 open/close）；
  - Udp 形态 socket 封装（非阻塞 send/recv、超时原语全经 Core §2.9 网络原语组）；
  - Tcp 形态流读取与帧边界交由 NW-5 解帧的接缝（粘包/半包消解）；
  - Loopback 环回管道（确定性回放语义：同发送序列 → 接收序逐位一致——§8 验收面）；
  - endpoint 值语义地址表达（经 Core §2.9 端点解析原语）；
  - socket 错误分类上报（不可达/重置 → 错误分类交 NW-4 状态机）；
  - Listen 端口占用/权限失败上报（ListenFailed）。
- **不做**：可靠层策略（NW-6，经 NW-4 编排）、帧解析（NW-5）、拥塞控制（NW-6）、线程管理（NW-4 持有）、延迟/丢包/抖动注入器（§1.2 禁项——网络模拟高级面测试工具域，v1 不做）、加密协议选型落地（NW-ARB-6，v1 不做）。

### 1.3 允许依赖

- **层内**：NW-1（endpoint 值类型/TransportType/Config）；
- **模块级**：Core（**§2.9 网络原语组——本模块唯一平台接缝**：socket 非阻塞收发/端点解析/超时原语；NW-4 方案 A 落定）。

### 1.4 禁止依赖 / 禁止调用清单

- **平台条件编译宏（DEP-R03 硬禁）**——平台差异必须经 Core §2.9；直接 socket API 符号（sendto/recvfrom 等平台面零直接引用）；
- **第三方网络库一切符号**（NW-3 方案 A 零第三方，DEP-R08/ARB-D01 白名单面零触碰）；
- NW-5/NW-6 实现符号（字节块交付面之上对本叶不可见）；NW-2/NW-3/NW-4/NW-8 符号（层内无边即禁）；
- 直接线程创建/join（NW-4 私有）；
- 网络模拟注入器（§1.2 禁项——延迟/丢包/抖动测试注入不在本叶任何形态内）；加密原语（NW-ARB-6 v1 不做）；
- **ecs/scene 一切符号**（DEP-R10——传输面无实体/快照位）。

---

## 2. 对外公开 API 契约

> 本叶为**层内消费面**（生命周期由 NW-8 编排调用；收发由 NW-4 [Network] tick 面调用），**不对外（跨模块）暴露**，全部 internal（传输后端实现细节 = 顶层详设 §2.6 internal 行）。线程标注（THR-R01 逐签名）：open/close = 调用方（Game 装配/关停面）；收发 = [Network] tick 面；错误分类 = [Network]。

```
// ── 形态生命周期（NW-8 编排调用）──
fn OpenBackend(TransportType, endpoint: EndpointValue,
               config) -> Result<BackendId>                   // [Game]；Udp/Tcp 经 Core §2.9 socket 原语组
                                                              //  建立端点；端口占用/权限失败 → ListenFailed
                                                              //  上报；Loopback 无 socket 零 Core §2.9 依赖
fn CloseBackend(BackendId) -> Result<void>                    // [Game]；socket 关闭 / Loopback 摘除
                                                              //  （NW-8 THR-R09 后端关闭段位）

// ── 帧字节块收发（NW-4 [Network] tick 面调用——三形态同构接缝）──
fn SendFrame(BackendId, dest: EndpointValue,
             frame: span<const u8>) -> SendResult             // [Network]；非阻塞/有超时（THR-R08）；
                                                              //  Udp = sendto 封装；Tcp = 流写；Loopback =
                                                              //  环回管道入队
fn RecvFrame(BackendId, dst: span<u8>) -> RecvOutcome         // [Network]；非阻塞；Udp = 数据报截断面；
                                                              //  Tcp = 流读取（帧边界交 NW-5 解帧消解）；
                                                              //  Loopback = 环回管道出队
fn FlushPending(BackendId, budgetMs) -> FlushResult           // [Network]；Tcp 待发流有界冲刷（关停期尽力
                                                              //  发送面，THR-R08 有界）

// ── 端点与错误分类 ──
fn ResolveEndpoint(host, port) -> Result<EndpointValue>       // [Game]（受理面可调）；经 Core §2.9 端点解析
                                                              //  原语——本叶零平台解析符号
fn ClassifySocketError(raw: CoreError) -> SocketErrorClass    // [Network]；不可达/重置/权限 → 分类交 NW-4
                                                              //  状态机（迁移 Dropped 判定执行归 NW-4）
```

- **线程约束（THR-R01 逐签名）**：OpenBackend/CloseBackend/ResolveEndpoint = **[Game]**（装配/关停/受理面）；SendFrame/RecvFrame/FlushPending/ClassifySocketError = **[Network]**（tick 收发面——NW-1 路线①落定的执行线程）；全部收发零阻塞 Game（THR-R08 超时上界）；
- **ABI 稳定标记**：全叶 **internal**（后端抽象接口/形态实现 = 顶层详设 §2.6 internal 面；TransportType/EndpointValue 值类型 = NW-1 v1-frozen/v1-evolving 承载）；
- **错误码**：ListenFailed（端口占用/权限/端点非法——0x000F 段，NW-ARB-8 引用登记）；socket 错误分类结果值交 NW-4（ConnectionDropped 判定面）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
Backend 实体（Owner = 本叶，生命周期归 NW-8 编排）：
  BackendId { 代际票据（同 Core Handle 语义弱票据口径，internal） }
  UdpBackend   { socket 句柄（经 Core §2.9 原语组持有——零平台裸句柄外泄） }
  TcpBackend   { 流状态（待发缓冲/半包残余字节——流式边界残余经帧封装消解） }
  LoopbackBackend { 成对管道（内存帧队列——启动期一次性分配，NW-T9 拓扑口径） }
```

- **所有权**：后端实体归本叶；socket 句柄经 Core §2.9 原语组类型持有（零平台裸句柄穿透到本叶之外）；帧缓冲归调用方（NW-4 池载体）；
- **生命周期**：OpenBackend（NW-8 就绪编排）→ 运行期收发 → CloseBackend（NW-8 THR-R09 后端关闭段位——socket 关闭 / Loopback 摘除）；后端与连接解耦（一后端服务一会话，随 DestroySession 级联关闭归 NW-8/NW-4 编排口径）；
- **指针/引用约束**：
  - 帧字节块为唯一交付对象（span 视图，零拷贝交接——零内部指针外泄）；
  - 零连接态触碰（状态机唯一权威归 NW-4——本叶仅错误分类上报）；
  - socket 句柄类型经 Core §2.9 封装（DEP-R03——零平台条件编译）；
- **内存**：收发缓冲调用方供给（零直接分配）；Loopback 管道启动期一次性分配（记账 Tag=Network，Init 期——稳态零分配 MEM-R05）。

---

## 4. 关键时序流程

- **初始化（NW-4.1 装配口径）**：NW-8 编排 → OpenBackend（传输后端就绪；Udp/Tcp 经 Core §2.9 原语组；Loopback 无 socket 依赖——确定性测试面；Loopback 形态下全量 API 可用，非部分禁用）；
- **每 tick 收发时序（[Network] 面，NW-4 编排）**：SendFrame（分片/帧封装完成后交付）→ socket send / 流写 / 环回入队；RecvFrame → 解帧前字节块交付（NW-5）；
- **Loopback 回放时序**：SendFrame 入环回管道 → 同 tick/下一 tick RecvFrame 出队 → 接收序与发送序逐位一致（确定性回放语义——§8 验收面承载）；
- **Tcp 流式边界时序**：RecvFrame 流读取（可能半包/粘包）→ 帧边界由 NW-5 帧封装消解（残余字节留 TcpBackend 流状态）；
- **异步路径**：建连握手帧收发经同一 SendFrame/RecvFrame 面（握手状态推进归 NW-4）；
- **关停（NW-8 THR-R09 编排）**：FlushPending（待发可靠流尽力发送，有界时间窗）→ CloseBackend（socket 关闭 / Loopback 摘除）→ 实体释放（Tag=Network 核账归 NW-8）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| OpenBackend 端口占用/权限不足/端点非法 | ListenFailed 上报（0x000F 段，非 Fatal） | App 裁量退出/降级运行（模块不自裁） |
| socket 错误（不可达/重置/超时） | ClassifySocketError 分类 → NW-4 状态机迁移 Dropped + 事件 + 错误码记录 | 连接粒度隔离；模块不崩溃、不重试（上层策略） |
| Udp 数据报截断（超 mtu 链路面） | 截断帧校验失败 → NW-5 BadFrame 检出丢弃 + 计数 | 不崩溃；分片在传输层消解（NW-5） |
| Tcp 半包/粘包 | 流残余字节留存，帧边界经帧封装消解 | 不崩溃；不丢字节 |
| FlushPending 超预算 | 有界返回（未发完项按上层关停策略处置——NW-8 Warn） | 关停路径有界（THR-R08/THR-R09），不阻塞退出 |
| Loopback 管道满 | RecvOutcome 满/空结果值（确定性测试面——行为确定非异常） | 测试面配置问题信号 |
| 协议魔数/版本不匹配（后端侧检出字节流异常） | 字节块交付面不拦截——检出归 NW-5/NW-4 链 | 单一检出点（避免双口径） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| SendFrame/RecvFrame 摊还 | 计入 [Network] 面 ≤10% 单核 @16 连接 × 1Mbps（tickRateHz=30） | 与 NW-4 合并核算 |
| socket 操作超时上界 | 全部收发带超时（THR-R08）——上界值为 internal 参数 | 禁止阻塞 Game |
| Loopback 常驻 | 管道缓冲计入模块 ≤8MB（Tag=Network） | 启动期一次性分配 |

- **热点**：socket 非阻塞收发调用、Tcp 流读写、Loopback 队列出入；
- **复杂度**：SendFrame/RecvFrame O(帧)；ClassifySocketError O(1)；
- **压测指标**：TCP/UDP 双形态 socket 路径冒烟（NW-3 方案 A 三形态回归）；Loopback 确定性回放（同发送序列 → 接收序逐位一致）；socket 错误注入（不可达/重置）→ 连接粒度隔离；断线风暴 100 次建连/断连循环后端资源无泄漏。

---

## 7. 序列化/持久化规则

- **本叶零序列化/持久化产物**（帧编解码归 NW-5；可靠层段归 NW-6——本叶仅字节块搬运；零磁盘持久化、零 Core §7 schemaId 登记）；
- **传输后端形态口径（NW-3 方案 A 落定）**：Udp = UDP 可靠层自研配套 socket 面 / Tcp = 流封装可靠通道 / Loopback = 环回内存传输确定性测试面；零第三方网络库（DEP-R08/ARB-D01 白名单面零触碰）；
- 加密协议选型落地 v1 不做（NW-ARB-6 登记——本叶封口：零加密原语占位）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Udp/Tcp/Loopback 三形态 Open→Send/Recv→Close 全生命周期；Loopback 确定性回放（同发送序列 → 接收序逐位一致）；Tcp 流封装往返（多帧连发边界正确） |
| 边界 | RecvFrame 空/满结果值；FlushPending 恰超预算有界返回；EndpointValue 边界（极值端口/空 host 解析失败）；Udp 数据报恰等于 mtu 上路面 |
| 异常 | OpenBackend 端口占用 → ListenFailed；socket 错误注入（不可达/重置）→ 分类上报 → 连接粒度隔离；Udp 截断帧 → NW-5 链路丢弃计数；Tcp 半包/粘包字节流边界；CloseBackend 双调用幂等 |
| 并发 | [Network] tick 面 SendFrame/RecvFrame 与 NW-4 编排并发（单线程调用面验证）；CloseBackend 与在途收发的关停竞态（有界处理不崩溃） |
| 合规 | **零平台条件编译宏机读扫描 + 零第三方网络库符号扫描（split_L1 待办④——NW-3 方案 A 合规面，DEP-R03/DEP-R08 双机读）**；**DEP-R10 扫描：零 ecs/scene 符号（banned_edges 机读 + 人工审计双保险）；零 FRepLayout/ReplicationGraph/快照复制/属性同步对标符号 pattern 扫描（硬红线 §8 用例）**；零网络模拟注入器符号（§1.2 禁项——延迟/丢包/抖动注入零路径）；零加密原语占位（NW-ARB-6 封口）；零直接线程创建/join 符号；socket 句柄仅经 Core §2.9 原语组（平台裸句柄零外泄扫描）；Loopback 分配仅启动期（稳态零分配探针，Tag=Network） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NW-T9 | Loopback 管道的成对实例拓扑 | A=一对一管道（每对端点一管道——确定性回放语义最简，无调度不确定性）；B=会话级交换机（多端点路由，灵活性高但引入路由不确定性） | NW-8 Loopback 装配、§8 确定性回放验收面 | **倾向 A**（一对一——确定性语义优先，internal 面零冻结触碰） |
| — | 超限裁剪方向预留（P3-1，2026-11-29）：本叶预估 ≈390 行接近预算上限（对照 split_L1 越界风险点提示先例措辞——NW-5 校验和双实现分文件 / NW-6 拥塞控制策略表数据化，均同叶内组织非重拆） | A=后端三形态共享面（Udp/Tcp/Loopback 共用收发骨架/错误分类/生命周期骨架）外提 internal 子单元（同叶内组织，非重拆）；B=维持单单元（预算内则不启用） | 本叶行数预估、层内组织 | 预案登记，不预设启用（若评审超限再评估，非本层决策） |
| — | 通道加密/压缩扩权归属 | 维持顶层 **NW-ARB-6 waiting-arbitration 登记**（A=v1 不做仅登记防自行实现——本叶禁止清单已按 A 封口；B=预留 Hook 占位，占位亦属 API 面扩张保守不做） | 本叶形态扩展面 | 默认表述，不预设裁决 |
