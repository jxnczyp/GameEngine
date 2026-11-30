# Network 模块 · 第一层拆分文档（split_L1）

> 上位文档：[network_module_detailed_design.md](../network_module_detailed_design.md)（评审 R1 通过 / R2 修订完成 / ⑪~⑲批次决议回填完成 / NW-ARB-9 确认登记回填完成；工单包⑮决议落定：NW-1=路线① 自建收发线程 [Network]、NW-2=C MemTag=Network、NW-3=A UDP 可靠层自研+TCP+Loopback 三形态、NW-4=A 经 Core §2.9 网络原语组）
> 依赖规则权威：[01_modules_dag.md](../01_modules_dag.md) §3.1 + [global_deps.md](../global_deps.md) v1.4（`network: [core, profiler]`；profiler 为显式允许观测边——业务打点调用归属此边，CPU Zone 原语设施经 Network→Core 边 §2.10，详设 §2.5 双通道口径；**App→Network 上行消费边已登记落定（NW-ARB-9）**，App 为模块级入边、不参与层内拆分）
> 拆分者：module-splitter　状态：**v1.0 待 engine-architecture-guardian 校验**（依赖方向、循环依赖、粒度合理性）
> 拆分文档随叶子冻结落卷（2026-11-29，9 新模块叶子批次）一并冻结
> 约束遵守声明：本文档只做拆分（职责边界 + 禁止清单 + 行数预估），不设计 API 细则、不写时序、不写代码；层内依赖全部落在父模块 DAG 允许集合内（global_deps v1.4 两边：core / profiler），无 ecs/scene 出边（DEP-R10）。

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1——Network = "连接 + 通道 + 字节块 → 对端字节块"的传输器；消息语义归上层（§2.4 边界：只见字节块 span，零业务 schema）。
2. **天然断层**：详设内容存在五条低耦合轴线，按"数据/职责"切分（非按 UI 面切分）：
   - **契约轴**（§2.1~§2.5 类型面）：Handle/Desc/枚举/Config/Stats/事件载荷/错误码 0x000F 段/wire format 帧头字段布局（v1-frozen）——层内唯一类型定义点；
   - **Game 侧控制面轴**（§2.2 + §3.1）：会话/连接生命周期原语、句柄表代际管理、Listen/Connect/Disconnect 命令受理入队——O(1) 句柄结算面，[Game] 线程；
   - **Game 侧消息面轴**（§2.3 + §4.2①④）：SendMessage 即时 TryPush、PollMessages **实际排空唯一执行点**（R2/P2-2）、水位统计、满载三分派——零 socket 触碰；
   - **收发执行面轴**（§4.2 [Network] 块 + §3.2 跨线程通道）：NW-1 路线①落定的自建专用收发线程 [Network]、SPSC/MPSC 泵、缓冲池、状态机唯一权威与镜像原子发布、tick 循环与存活标志——与帧循环解耦的线程本体；
   - **协议算法轴**（§2.4 + §7）：线格式操作（帧封装/校验/分片/重组/序号去重/ACK 段打包——纯字节块函数面）与可靠层状态机（ACK/重传/心跳计时/拥塞控制 internal，NW-3 方案 A 自研）；
   - 另有**传输后端轴**（NW-3 三形态 + NW-4 接缝）与**横切面模块生命周期与观测**（§4.1/§4.4/§2.5）独立成叶。
3. **工单包⑮决议对拆分的影响**：
   - NW-1 路线①（自建专用收发线程 [Network]）：**线程本体独占成叶（NW-4）**，创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/network/`；零 Job 提交（详设 §4.4）；**不设"线程管理横切子块"**——创建/关停 join 原语全在 NW-4，编排权在 NW-8；
   - NW-2 方案 C（MemTag=Network）：**不设独立记账子块**——Tag 落位为模块级约定（见 §2 MemTag 落位段），预分配唯一执行点在 NW-8 Init，NW-4 缓冲池为唯一池载体；
   - NW-3 方案 A（UDP 可靠层自研 + TCP + Loopback 三形态）：**可靠层状态机独立成叶（NW-6）、后端三形态独立成叶（NW-7）**——二者接缝 = 帧字节块交付面，Loopback 确定性测试不依赖 socket 面；
   - NW-4 方案 A（经 Core §2.9 网络原语组获取 socket 能力）：**平台差异唯一接缝 = NW-7**（socket 收发/端点解析/超时原语全经 Core §2.9），其余六叶零平台条件编译（DEP-R03）、零平台符号；
   - NW-9 已决议（App 边登记落定）：App 为模块级静态依赖边直调消费方，装配归 NW-8，不产生额外子块。
4. **未决议工单对拆分零影响**：NW-ARB-5（接收通道形态，默认 PollMessages 已为 P2-2 后唯一排空口径）、NW-ARB-6（加密/压缩/大厅扩权面，v1 不做）、NW-ARB-7（C/S 对称性，默认 Listen/Connect 分列）均为叶内口径工单，不改变叶边界——split 层按详设默认表述登记，落定后仅在叶内修订，无需重拆。NW-ARB-8 为文档批处理项（0x000F 段登记），非本层产出。
5. **粒度务实原则**：详设 453 行，含协议算法面（分片/重组/可靠层自研三形态），预估业务 C++ 总量 ≈2650 行；**8 叶子为合理区间，全部 ≤500 行，无需 split_L2**。

---

## 2. 子模块总览

| # | 子模块 | 标记 | 预估业务 C++ 行数 | 是否豁免 |
|---|---|---|---|---|
| NW-1 | 传输契约与类型底座（transport_contracts） | 【叶子，停止拆分进入精细设计】 | ~230 | 否 |
| NW-2 | 会话与连接管理（session_manager） | 【叶子，停止拆分进入精细设计】 | ~330 | 否 |
| NW-3 | 消息收发面（message_plane） | 【叶子，停止拆分进入精细设计】 | ~260 | 否 |
| NW-4 | 收发执行线程（io_worker） | 【叶子，停止拆分进入精细设计】 | ~360 | 否 |
| NW-5 | 线格式编解码（wire_codec） | 【叶子，停止拆分进入精细设计】 | ~420 | 否 |
| NW-6 | UDP 可靠层协议（reliability_layer） | 【叶子，停止拆分进入精细设计】 | ~430 | 否 |
| NW-7 | 传输后端三形态（transport_backends） | 【叶子，停止拆分进入精细设计】 | ~390 | 否 |
| NW-8 | 模块生命周期与观测（module_lifecycle） | 【叶子，停止拆分进入精细设计】 | ~230 | 否 |

合计 ≈2650 行。**全部叶子 ≤500 行，满足停止条件，无需 split_L2**。

内部依赖关系（Network 层内，仅允许单向；**记法统一：A→B = A 依赖 B**，箭头指向被依赖方）：

```
契约底座（NW-1 为层内唯一类型定义点，零层内出边）：
NW-1 (传输契约与类型底座) ◀── 被以下各叶消费 ──
  NW-2 → NW-1（Handle/Desc/枚举/Config）
  NW-3 → NW-1（MessageView/Config 派生阈值）
  NW-4 → NW-1（帧类型/状态枚举/Stats 载荷）
  NW-5 → NW-1（帧头字段布局 v1-frozen/mtuBytes·fragMax 派生口径）
  NW-6 → NW-1（DeliveryType/连接状态枚举）
  NW-7 → NW-1（endpoint 值类型/TransportType）
  NW-8 → NW-1（错误码 0x000F 映射/事件载荷）

协议链（收发执行线程为唯一编排者）：
NW-4 (io_worker) → NW-5 (wire_codec)      # 发送侧打包 / 接收侧解帧
NW-4 → NW-6 (reliability_layer)           # ACK/重传/心跳 tick 推进、去重/重组调度
NW-4 → NW-7 (transport_backends)          # socket 收发 / Loopback 环回交付
NW-6 → NW-5 (wire_codec)                  # ACK 段/重传计时段打包复用线格式面

Game 侧接缝（跨线程通道实体归 NW-4，两侧仅队列端点操作）：
NW-2 (session_manager) → NW-4 (命令队列入队端点：Listen/Connect/Disconnect 受理)
NW-3 (message_plane) → NW-4 (发送 SPSC TryPush / 接收 MPSC 排空 / 水位读取)
NW-2 → NW-1；NW-3 → NW-1

生命周期编排：
NW-8 → NW-2（关停期 DestroySession 级联）
NW-8 → NW-4（Init 期预分配入口调用与收发线程启动 / Shutdown 期有界 join）
NW-8 → NW-7（后端就绪 / 关闭摘除）
```

层内边集 = {NW-2→NW-1, NW-2→NW-4, NW-3→NW-1, NW-3→NW-4, NW-4→NW-1, NW-4→NW-5, NW-4→NW-6, NW-4→NW-7, NW-5→NW-1, NW-6→NW-1, NW-6→NW-5, NW-7→NW-1, NW-8→NW-1, NW-8→NW-2, NW-8→NW-4, NW-8→NW-7}——全部单向，无环。**NW-1 为纯契约底座（零层内出边）**；NW-5 为纯字节块函数面；NW-6 与 NW-7 的接缝 = NW-4 编排下的帧字节块交付（可靠层不直触 socket/Loopback 具体形态）；NW-7 为 Core §2.9 平台原语唯一接缝叶；NW-4 为跨线程通道与状态镜像唯一权威；NW-8 为唯一 Init/Shutdown 入口。

**专用收发线程创建权/关停序落位（NW-1 路线① + THR-R09 联动）**：
- **线程本体与创建权 = NW-4**：[Network] 收发线程的创建/启动/tick 循环/存活标志（R2/建-4 原子检出）/有界 join 全部封装在 NW-4 叶（THR-R06 allowed_dirs `src/network/` 机读合规落点）；创建权 = 宪法 v1.5 Core 线程创建权白名单成员；零 Job 提交；
- **关停序编排 = NW-8**（详设 §4.4 THR-R09 段位排布唯一落位）：停产帧 → Update 停调 → NW-8 调 NW-2 逐一 DestroySession 级联断连（待发可靠队列尽力发送，有界时间窗）→ NW-4 停 [Network] 收发线程（**join 有界超时 THR-R08；超时项强制 Dropped 迁移 + Warn，不无限等待；收发面异常退出经 NW-4 存活标志由 NW-3/NW-8 检出**）→ NW-7 关闭传输后端（socket 关闭 / Loopback 摘除）→ 释放预分配缓冲 → MemTag（Tag=Network）残留自检（非零残留 = Error 日志不阻塞退出，Core §4.3 口径）→ 模块逆序析构；
- NW-2/NW-3 禁止触碰线程原语（join/创建/存活标志写入），仅经 NW-4 队列端点交互。

**MemTag=Network 预分配落位（NW-2 方案 C）**：模块级约定 = 本模块一切自有分配面记账 Tag=Network（宪法 v1.5 MemTag v1.2 枚举）。**预分配唯一执行点 = NW-8 Init**（句柄表/收发队列/发送帧缓冲/接收帧缓冲/重组缓冲一次性预分配，重组缓冲按 fragMax 上限核算：fragMax × (mtuBytes − 帧头开销) × 每连接在途分片窗口——窗口系数为 NW-6 叶期复核项）；**池载体唯一归属 = NW-4**（对象经 Core PoolAllocator 语义回收，稳态零堆分配 MEM-R05，NW-2/NW-3 经池句柄/队列取用、零直接分配）；PollMessages 产物驻留 App 传入 FrameArena（MEM-R02 帧末整体重置，帧生命周期归消费方，NW-3 仅搬运不持有）。MemTag 合规扫描（详设 §8）以"仅 Tag=Network"在 NW-8 核账。

**Loopback 通道与可靠层接缝（NW-3 方案 A）**：三形态统一收敛于 NW-7 后端抽象面——接口交付/接收对象均为**帧字节块**（与 socket 形态同构）；**Loopback = 环回内存帧管道（无 socket、零 Core §2.9 依赖、确定性回放语义）**；**可靠层 NW-6 在三形态上同构运行**（§8 用例"Loopback 确定性回放验证 ReliableOrdered 语义"即由 NW-6×NW-7(Loopback) 组合承载），Loopback 形态下全量 API 可用（详设 §5，非部分禁用）；TCP 形态下可靠层与流封装的 ACK/重传旁路/复用口径 = **NW-6/NW-7 叶期复核项**（拆分层不裁决，仅登记接缝）；拥塞控制（internal，R2/建-3）归 NW-6 状态机面，与"网络模拟测试注入器"（§1.2 禁项，v1 不做）不同域。

---

## 3. 叶子明细

### NW-1 传输契约与类型底座（transport_contracts）

- **单一职责**：全部对外类型与常量的**层内唯一类型定义点**——SessionHandle/ConnectionHandle 代际句柄类型、SessionDesc/ChannelDesc/DeliveryType/ConnectionState/TransportType、NetworkConfig（含 mtuBytes/fragMax/tickRateHz 及派生口径常量：分片触发阈值 = mtuBytes、最大消息尺寸 = fragMax × (mtuBytes − 帧头开销)）、NetworkStats、MessageView、ConnectionStateChanged 事件载荷、wire format 帧头字段布局登记（魔数/版本/连接标识/通道/序号/分片/校验，v1-frozen）、错误码 0x000F 段映射表。
- **职责边界**：
  - 做：类型 POD 定义（v1-frozen / v1-evolving 档位按详设 §2.6 总表标注）、Handle<T> 弱票据语义落位（Core 句柄语义）、Config 派生常量纯函数（阈值换算，零状态）、帧头字段布局常量与偏移登记（§7 线上格式承诺面）、0x000F 段六错误码（ListenFailed/ConnectTimeout/ConnectionDropped/SendQueueFull/MessageTooLarge/ProtocolMismatch）映射（通用错误复用 Core 0x0001 段不经此表）；
  - 不做：任何状态机推进/队列操作/线程原语/字节编解码实现（各归消费叶）、事件注册与发布（归 NW-8 发布面持有）、Stats 采集刷新（采集归 NW-4，本叶仅类型）。
- **详设章节映射**：§2.1~§2.5 类型定义全部、§2.6 ABI 总表、§3.1 句柄语义、§7 帧格式承诺面、§8 测试点"合规"中错误码段与帧格式常量核对。
- **依赖**：层内零出边（纯契约底座）；模块级 Core（Handle/Result/span/ErrorCode 分段约定）。**Profiler/平台符号零引用**。
- **禁止调用清单**：NW-2~NW-8 任何实现符号；socket/Core §2.9 原语（本叶零平台面）；业务消息 schema/消息类型注册表（§2.4 边界硬禁）；Queue/线程/分配器运行时符号（契约叶零运行时行为）；ecs/scene 一切符号（DEP-R10）。
- **预估业务 C++ 行数**：~230（类型与枚举 ~90 + Config 派生口径 ~40 + 帧头布局登记 ~50 + 错误码映射 ~50）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### NW-2 会话与连接管理（session_manager）

- **单一职责**：Game 侧控制面——CreateSession/DestroySession/Listen/Connect/Disconnect/GetConnectionState 的 O(1) 句柄结算与命令受理入队；句柄表代际管理（MEM-R04）；连接对象槽位生命周期（槽位不迁移）。
- **职责边界**：
  - 做：会话/连接句柄表结算（耗尽返回 Null + 告警）、通道表校验（≤8 条编译期上限，失败 InvalidParam）、Listen/Connect/Disconnect 命令受理语义落位（**Result<void> = 命令受理非完成，真实终态经 ConnectionStateChanged 事件对账**，详设建-1 口径）、DestroySession 级联断开其下全部连接、代际递增与旧句柄幂等安全（GetConnectionState 失效返回 Disconnected 不崩溃）、命令经 NW-4 命令队列入队端点交付 [Network] 面；
  - 不做：命令执行（归 NW-4 编排）、状态机迁移判定（唯一权威 = [Network] 收发面，本叶只读镜像）、消息收发（归 NW-3）、句柄表/缓冲预分配（归 NW-8 调 NW-4 池载体）、Endpoint 平台解析（经 NW-7/Core §2.9 值语义表达）。
- **详设章节映射**：§2.2 全部、§3.1 全部、§3.2 状态镜像 Game 侧读取口径、§3.4 禁持条款第一/六条、§5 表句柄代际失效行、§8 测试点"正常"中命令受理对账链 + "边界"中句柄耗尽/Null 幂等用例。
- **依赖**：NW-1（Handle/Desc/枚举/Config）、NW-4（命令队列入队端点与状态镜像读取）；模块级 Core（Result/Handle）。
- **禁止调用清单**：线程创建/join/存活标志原语（NW-4 私有线程面）；socket/Core §2.9 平台符号（经 NW-7 接缝）；SendMessage/PollMessages（归 NW-3）；直接写连接态（Game 不直写，命令通道单向）；ecs/scene/Math/Asset/Renderer 等一切无登记边符号（DEP-R01/DEP-R10）；业务回调注册（§2.4 零业务回调）。
- **预估业务 C++ 行数**：~330（句柄表结算与级联 ~110 + 命令受理四原语 ~100 + 代际校验与幂等安全 ~70 + 通道表校验与镜像读取 ~50）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### NW-3 消息收发面（message_plane）

- **单一职责**：Game 侧消息面——SendMessage 调用点即时 TryPush（O(1)）、PollMessages **实际排空唯一执行点**（R2/P2-2）、Update 水位统计刷新（recvQueueDepth）、满载语义按通道类别三分派（Reliable=拒绝 / Unreliable=丢弃+计数 / UnreliableLatest=覆盖旧值）。
- **职责边界**：
  - 做：SendMessage 入口校验（超最大消息尺寸即拒 MessageTooLarge 于入口不入分片面——R2/P2-1 口径；channelId 越界 InvalidParam）、即时 TryPush 至每连接发送 SPSC（不做批量暂存，Audio P2-1 口径同构）、满载三分派与 droppedUnreliableSent 计数、PollMessages 排空每会话接收 MPSC 至 App 传入 FrameArena（O(消息数) 零拷贝 MessageView，产物帧末有效）、Update 水位统计（仅统计不搬运——本叶在 Update 的唯一职责，消息搬运只发生在 PollMessages）、接收侧满载丢弃 + droppedRecv 计数、QueryNetworkStats 读取镜像（[Any]，Audio P2-3 同构）、[Network] 收发面异常的原子存活标志检出上报（R2/建-4）；
  - 不做：分片打包/解帧（归 NW-5）、ACK/重传推进（归 NW-6）、socket 触碰（归 NW-7）、队列与池实体所有权（归 NW-4，本叶仅端点操作）、事件发布（状态事件发布归 NW-4 镜像迁移面）。
- **详设章节映射**：§2.3 全部、§4.2 ①④ 步、§3.2 发送/接收路径 Game 侧端点、§3.3 消息批产物、§3.4 禁持条款第二/五条、§5 表队列满三行 + 接收队列满行 + 存活标志行、§6 预算表 Update+PollMessages 行与热点函数前三项、§8 测试点"边界"队列恰满类 + "异常"Update 口径验证行 + "并发"双线程队列类。
- **依赖**：NW-1（MessageView/Config 派生阈值/DeliveryType）、NW-4（发送 SPSC TryPush 端点 / 接收 MPSC 排空端点 / 水位与镜像读取）；模块级 Core（FrameArena/span/Result——Arena 产物记账归消费方 App，本叶零自有分配）。
- **禁止调用清单**：NW-5/NW-6/NW-7 一切符号（协议算法与后端对本叶不可见）；线程原语；payload 内容解释性操作（仅拷贝/切片/校验和委托——MEM-R08，零业务字段解析）；FrameArena 产物跨帧持有（MEM-R02）；ecs/scene 一切符号（DEP-R10）。
- **预估业务 C++ 行数**：~260（SendMessage 校验与三分派 ~80 + PollMessages 排空搬运 ~80 + 水位统计与镜像读取 ~50 + 计数与存活检出 ~50）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### NW-4 收发执行线程（io_worker）

- **单一职责**：NW-1 路线①落定的 **[Network] 自建专用收发线程本体**——线程创建/启动/tick 循环（1/tickRateHz）/有界 join 关停/原子存活标志；跨线程通道实体所有权（每连接发送 SPSC / 每会话接收 MPSC / Game→收发面命令队列）；缓冲池载体（发送/接收帧缓冲 + 重组池）；每 tick 编排（泵发送 SPSC → 调 NW-6/NW-5 打包 → NW-7 send；NW-7 recv → NW-5 解帧 → NW-6 去重/重组推进 → 入接收 MPSC）；连接状态机**唯一权威**（迁移判定：心跳超时/握手终态/协议致命错）与只读镜像原子发布、ConnectionStateChanged 事件发布。
- **职责边界**：
  - 做：线程生命周期原语（创建权 = 宪法 v1.5 白名单成员，THR-R06 allowed_dirs `src/network/` 合规落点；join 有界超时 THR-R08，join 成功 = 线程退出唯一证明；超时未确认退出 → Fatal + 进程级终止兜底（ProcessTerminate(3)，App §4.5——2026-11-29 收口修订，NW-8 v1.1 口径））、tick 循环排程与逐连接轮询分帧策略（internal，详设 §6 风险点②）、队列/池实体与预分配入口（供 NW-8 Init 调用，池载体唯一归属）、命令队列消费（Listen/Connect/Disconnect 执行确认回流）、状态机迁移判定与镜像原子发布 + 事件经 Core 总线发布（DEP-R09 单向）、ACK/重传统计回收面（rttMs/retransmitCount 供 NW-3 镜像）、异常帧隔离（校验失败丢弃 + 计数，连接粒度隔离不崩溃）、socket 操作超时上界执行（THR-R08 同源）；
  - 不做：线格式编解码实现（调 NW-5）、可靠层状态机本体（调 NW-6）、socket/Loopback 具体收发实现（调 NW-7）、Game 侧 API（NW-2/NW-3）、Init/Shutdown 编排与 MemTag 核账（NW-8）、收发面触碰任何上层对象与业务回调（§3.4 结构性禁令——IO 产物一律经队列交 Game 消费，收发面只见字节块）。
- **详设章节映射**：§4.2 [Network] 收发执行面块全部、§3.2 跨线程通道与状态镜像全部、§3.3 缓冲池载体、§4.3 异步路径 [Network] 侧、§4.4 关停序线程段位、§5 表收发面异常退出行、§6 预算表 [Network] CPU 行与风险点②③、§8 测试点"并发"类全部。
- **依赖**：NW-1（帧类型/状态枚举/Config）、NW-5（打包/解帧调用）、NW-6（可靠层 tick 推进调用）、NW-7（后端收发调用）；模块级 Core（SPSCQueue/MPSCQueue/EventBus/PoolAllocator——**池分配记账 Tag=Network**）。
- **禁止调用清单**：NW-2/NW-3 实现符号（Game 侧 API 面对本叶反向不可见——层内边只有 NW-2/NW-3→NW-4 单向）；ecs/scene/Renderer/任何业务对象触碰（THR-R04 精神延伸）；Job 系统（NW-1 落定零 Job 提交）；阻塞式无超时 socket 等待（THR-R08）；业务回调反向调用上层（§2.4）。
- **预估业务 C++ 行数**：~360（线程生命周期与 tick 循环 ~90 + 队列/池实体 ~70 + 每 tick 编排 ~80 + 状态机权威与镜像发布 ~70 + 命令消费与统计回收 ~50）。
- **豁免标注**：无（若精细设计超限，裁剪方向优先 = 队列实体薄壳外移 NW-1 契约面，届时再评估，非本层决策）。
- **标记**：【叶子，停止拆分进入精细设计】

### NW-5 线格式编解码（wire_codec）

- **单一职责**：纯字节块函数面（§2.4 传输层字节流序列化）——帧封装（帧头填充/校验和计算）、解帧（魔数/版本校验）、分片（触发阈值 = mtuBytes 帧头后有效载荷口径，fragCount ≤ fragMax）、重组（fragIndex/fragCount 拼装）、序号去重比对、ACK/重传计时段打包。输入输出均为 span<const u8>，零连接态零 socket。
- **职责边界**：
  - 做：帧头按 NW-1 登记布局填充与解析（v1-frozen 跨端互操作）、校验和计算（硬件 CRC 指令利用归本叶 internal 实现面，详设 §6 风险点③）、分片切片与 fragCount 核算、重组拼装与缓冲边界核算（按 fragMax 上限，不溢出）、序号去重判定（纯比对，缺口等待策略归 NW-6）、ACK 段打包（打包动作归本叶，计时状态归 NW-6）、ProtocolMismatch 检出上报（判定执行归 NW-4 状态机）；
  - 不做：重传/心跳/拥塞策略（归 NW-6）、socket/环回收发（归 NW-7）、队列操作（归 NW-4 编排）、payload 内容解释（MEM-R08——仅拷贝/切片/校验和）、Zone 打点（打点调用面在 NW-4/NW-3 关键路径包裹，本叶纯函数不可观测污染）。
- **详设章节映射**：§2.4 全部、§2.6 ABI"分片/重组/ACK 实现"internal 行、§4.3 接收链校验/去重/重组段、§6 热点函数第四项、§7 线上帧格式段、§8 测试点"边界"分片边界/重组容量类 + "异常"坏校验/半包粘包/重复帧类。
- **依赖**：NW-1（帧头布局/mtuBytes/fragMax 派生口径）；模块级 Core（span）。**ECS/Asset/Profiler/平台符号零引用**（纯函数面）；重组缓冲经 NW-4 池载体传入，本叶零自有分配。
- **禁止调用清单**：NW-6 状态机符号（缺口处理策略归可靠层）；NW-7 后端符号；任何队列/线程/socket 符号；任何堆分配（缓冲由调用方供给，MEM-R05）；payload 业务字段解析（§2.4 边界硬禁）；ecs/scene 一切符号（DEP-R10）。
- **预估业务 C++ 行数**：~420（帧封装/解帧 ~110 + 校验和 ~60 + 分片 ~70 + 重组 ~90 + 去重比对与 ACK 段打包 ~90）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### NW-6 UDP 可靠层协议（reliability_layer）

- **单一职责**：NW-3 方案 A 自研可靠层状态机（internal）——ACK/重传计时推进（tickRateHz 驱动）、序号窗口与缺口等待重传策略、心跳计时（piggyback，心跳超时判定执行）、重传上限判定（超限 → 上报 Dropped 迁移）、UnreliableLatest 仅最新在途覆盖语义、拥塞控制（传输层发送速率调节，R2/建-3 internal 归属面）。零 socket 零队列触碰。
- **职责边界**：
  - 做：每连接可靠层状态（序号窗口/在途表/重传计时器/心跳计时器）、tick 推进入口（由 NW-4 每 tick 调用，1/tickRateHz）、重传触发与上限判定（超限上报迁移意图，迁移执行归 NW-4 状态机权威）、ACK 消费与 rtt 采样供给（统计值交 NW-4 镜像）、心跳 piggyback 附着判定（帧打包动作仍调 NW-5）、UnreliableLatest 在途覆盖（仅最新一帧在途）、拥塞控制策略（三形态范围内演进，§7 归属登记）、TCP 形态可靠层旁路/复用接缝复核项登记（叶期口径，不预设）；
  - 不做：帧打包/解帧实现（调 NW-5）、队列/socket（NW-4/NW-7）、连接状态机迁移执行（唯一权威归 NW-4，本叶仅判定上报）、重组缓冲管理（池归 NW-4，拼装动作归 NW-5）。
- **详设章节映射**：§2.6 ABI"UDP 可靠层协议实现/拥塞控制策略/心跳 piggyback 实现"internal 行、§4.3 可靠通道往返段、§4.2 ③ ACK 统计段、§5 表心跳超时行 + 重传上限口径、§6 入站延迟上界行（tickRateHz 叶期复核项）、§7 拥塞控制归属段、§8 测试点"异常"序号缺口/心跳超时类 + "性能"延迟上界对账。
- **依赖**：NW-1（DeliveryType/状态枚举/Config.tickRateHz）、NW-5（ACK 段/计时段打包复用）；模块级 Core（值类型）。**ECS/Asset/Profiler/平台符号零引用**。
- **禁止调用清单**：NW-4 队列/线程/镜像发布符号（判定结果经调用返回值交编排者）；NW-7 一切符号（可靠层不感知传输形态差异——Loopback/socket 同构接缝）；任何堆分配（状态槽位经 NW-4 池载体）；重连/退避策略（§1.2 禁项——仅上报 Dropped 终态）；ecs/scene 一切符号（DEP-R10）。
- **预估业务 C++ 行数**：~430（每连接状态结构与窗口 ~100 + tick 推进/重传/心跳 ~140 + UnreliableLatest/拥塞控制 ~110 + ACK 消费与 rtt 采样 ~80）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### NW-7 传输后端三形态（transport_backends）

- **单一职责**：NW-3 方案 A 三形态的统一后端抽象面——接口交付/接收对象均为**帧字节块**（同构接缝）：Udp = Core §2.9 原语组 socket 非阻塞收发封装；Tcp = 流封装可靠通道（粘包/半包字节流边界经帧封装消解）；Loopback = 环回内存帧管道（无 socket、确定性回放）。**Core §2.9 平台原语（NW-4 方案 A）与 DEP-R03 平台差异的唯一接缝叶**。
- **职责边界**：
  - 做：三形态统一后端接口（帧字节块交付/接收 + 形态生命周期 open/close）、Udp 形态 socket 封装（非阻塞 send/recv、超时原语全经 Core §2.9 网络原语组）、Tcp 形态流读取与帧边界交由 NW-5 解帧的接缝、Loopback 环回管道（确定性回放语义：同发送序列 → 接收序逐位一致，§8 验收面）、endpoint 值语义地址表达（经 Core §2.9 端点解析原语）、socket 错误分类上报（不可达/重置 → 错误分类交 NW-4 状态机）、Listen 端口占用/权限失败上报（ListenFailed）；
  - 不做：可靠层策略（调 NW-6，经 NW-4 编排）、帧解析（NW-5）、拥塞控制（NW-6）、线程管理（NW-4 持有）、延迟/丢包/抖动注入器（§1.2 禁项——网络模拟高级面测试工具域，v1 不做）、加密协议选型落地（NW-ARB-6，v1 不做）。
- **详设章节映射**：§2.1 TransportType 定义段、§4.1 传输后端就绪段、§4.2 socket 收发两行、§4.4 后端关闭段、§5 表 socket 错误行 + ListenFailed 行 + ProtocolMismatch 行（后端侧检出）、§7 传输后端形态口径段、§8 测试点"正常"Loopback 回放 + "异常"socket 错误注入 + "合规"零平台条件编译宏/零第三方库扫描。
- **依赖**：NW-1（endpoint 值类型/TransportType/Config）；模块级 Core（**§2.9 网络原语组——本模块唯一平台接缝**：socket 非阻塞收发/端点解析/超时原语）。**Profiler/ECS/Asset 零引用**。
- **禁止调用清单**：平台条件编译宏（DEP-R03 硬禁——平台差异必须经 Core §2.9）；第三方网络库一切符号（NW-3 方案 A 零第三方，DEP-R08/ARB-D01 白名单面零触碰）；NW-5/NW-6 实现符号（字节块交付面之上对本叶不可见）；直接线程创建/join（NW-4 私有）；网络模拟注入器（§1.2 禁项）；ecs/scene 一切符号（DEP-R10）。
- **预估业务 C++ 行数**：~390（后端抽象接口 ~60 + Udp socket 封装 ~110 + Tcp 流封装 ~100 + Loopback 管道 ~80 + 错误分类上报 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### NW-8 模块生命周期与观测（module_lifecycle）

- **单一职责**：模块唯一 Init/Shutdown 入口与观测面——Init 预分配编排（MemTag=Network 唯一执行点）、收发线程启动编排、事件注册、**THR-R09 关停序编排**（§2 落位段）、QueryNetworkStats 聚合出口、打点登记（Update/PollMessages 两 Zone，Network→Profiler 观测边）。
- **职责边界**：
  - 做：Init（句柄表/队列/帧缓冲/重组池预分配入口调用——调 NW-4，记账 Tag=Network，预算 <20ms；RegisterEvent(ConnectionStateChanged)——重名 → Result 失败 = App 启动终止工程错误口径；收发线程启动编排——调 NW-4；传输后端就绪——调 NW-7）、Shutdown THR-R09 段位排布（停产帧 DestroySession 级联——调 NW-2 → NW-4 有界 join → NW-7 后端关闭 → 预分配释放 → Tag=Network 残留自检 Error 不阻塞退出 → 逆序析构）、UpdateMs/DispatchMs 两 Zone 登记与打点调用（≤100ns/Zone 仅 2 Zone/帧，调用归属 Network→Profiler 显式观测边——Zone 原语设施经 Core §2.10 双通道口径）、Update 每帧入口编排转发（②③ 步调度：镜像消费 → 事件发布确认 → 统计刷新）、QueryNetworkStats 聚合出口（[Any] POD 值拷贝）、MemTag=Network 记账核账面（§2 落位段执行点）；
  - 不做：每帧业务逻辑（水位统计归 NW-3、状态推进编排仅转发）、会话/消息/协议实现（NW-2/3/5/6/7）、直接触碰线程 join 细节（编排调用 NW-4 原语）、App 侧消费面（App 为模块级入边直调公共 API，不经本叶转发）。
- **详设章节映射**：§4.1 初始化全部、§4.4 关停全部、§4.2 Update 入口编排、§2.5 观测（Stats 出口/打点/事件注册/错误码段登记口径）、§6 预算表打点行 + 常驻内存行（核账）、§8 测试点"合规"类（MemTag/Zone/错误码段/线程创建合规扫描核账）。
- **依赖**：NW-1（Config/事件载荷/错误码）、NW-2（DestroySession 级联）、NW-4（预分配入口/线程启动/有界 join）、NW-7（后端就绪/关闭）；模块级 Core（Result/EventBus）、Profiler（Zone 打点观测边——**层内唯一 Profiler 触碰叶**）。
- **禁止调用清单**：帧内业务实现符号（NW-3/NW-5/NW-6 协议与消息面）；NW-5/NW-6 直调（关停序不触协议算法）；socket 符号（经 NW-7）；逐连接/逐消息 Zone（低侵入红线——仅 2 Zone/帧）；自动重连任何注册（§1.2 禁项）；ecs/scene 一切符号（DEP-R10）。
- **预估业务 C++ 行数**：~230（Init 编排 ~70 + Shutdown THR-R09 序列 ~70 + Update 入口转发与 Zone ~40 + Stats 聚合与 MemTag 核账 ~50）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

---

## 4. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 叶子预估行数 ≤500 | ✅ 230 / 330 / 260 / 360 / 420 / 430 / 390 / 230 |
| 是否需要 split_L2 | ❌ 不需要（最大叶 430 行） |
| 循环依赖 | ✅ 无：层内边集 = {NW-2→NW-1, NW-2→NW-4, NW-3→NW-1, NW-3→NW-4, NW-4→NW-1, NW-4→NW-5, NW-4→NW-6, NW-4→NW-7, NW-5→NW-1, NW-6→NW-1, NW-6→NW-5, NW-7→NW-1, NW-8→NW-1, NW-8→NW-2, NW-8→NW-4, NW-8→NW-7}（记法 A→B = A 依赖 B），全部单向；NW-1 纯契约底座零层内出边；模块级依赖全部落在 global_deps v1.4 允许集合 [core, profiler] 内；无 ecs/scene 出边（DEP-R10） |
| 依赖接缝唯一性 | ✅ Core §2.9 平台原语唯一接缝 = NW-7（其余七叶禁止清单均封平台符号，零平台条件编译 DEP-R03）；跨线程通道实体与连接状态机唯一权威 = NW-4（Game 侧仅队列端点，§3.2/§3.4 落位）；MemTag=Network 预分配唯一执行点 = NW-8、池载体唯一归属 = NW-4；PollMessages 实际排空唯一执行点 = NW-3（R2/P2-2）；Init/Shutdown 唯一入口 = NW-8；Profiler 触碰唯一叶 = NW-8 |
| 线程落位（NW-1 路线① + THR-R09） | ✅ 线程本体/创建权/存活标志/有界 join = NW-4（THR-R06 allowed_dirs `src/network/` 合规落点，创建权 = 宪法 v1.5 白名单成员，零 Job）；关停序编排 = NW-8（§4.4 段位排布：级联断连 → 有界 join → 后端关闭 → 缓冲释放 → MemTag 自检 → 逆序析构）；NW-2/NW-3 禁触线程原语 |
| Loopback 与可靠层接缝 | ✅ 三形态统一收敛 NW-7 帧字节块抽象面；Loopback = 环回内存管道零 socket 零 Core §2.9 依赖；可靠层 NW-6 三形态同构运行（经 NW-4 编排，不直触后端）；TCP 形态可靠层旁路/复用口径登记为 NW-6/NW-7 叶期复核项 |
| 豁免项 | 无【拆分豁免，待仲裁】标记——强耦合点（线程编排、可靠层状态机、线格式面）均可压至 500 行内，无需豁免 |
| 决议落实 | NW-1 路线① → 线程独占叶 NW-4 + 落位段（§2）；NW-2 方案 C → MemTag 落位段（§2）+ NW-8 预分配执行点 + NW-4 池载体 + NW-8 核账面；NW-3 方案 A → NW-6 可靠层叶 + NW-7 后端叶 + Loopback 接缝段（§2）；NW-4 方案 A → 平台接缝唯一落位 NW-7；NW-9 已决议 → App 为模块级入边静态直调，装配归 NW-8，不产生子块 |
| 未决议工单影响 | NW-ARB-5（接收形态，默认 PollMessages 已为唯一排空口径）/ NW-ARB-6（加密压缩大厅扩权面，v1 不做——NW-7 禁止清单封口）/ NW-ARB-7（C/S 对称性，默认 Listen/Connect 分列——影响 NW-2 API 面，叶内修订不重拆）均为叶内口径工单；NW-ARB-8 为 0x000F 段文档批处理项（Core §2.2 + engine_rules.yaml），非本层产出 |
| 详设文档改动 | 未修改 |
| API/时序/代码 | 未设计（仅职责边界、依赖接缝与禁止清单，符合拆分约束；伪签名记法遵 Core §2 约定） |
| 越界风险点提示 | NW-6 为最可能超限叶（状态机 + 拥塞 + 心跳 + UnreliableLatest），已预留裁剪方向（拥塞控制策略表数据化）；NW-5 校验和若引入硬件 CRC 路径超限，裁剪方向 = 通用/加速双实现分文件（同叶内组织，非重拆）；NW-4 队列实体薄壳外移 NW-1 为备选裁剪方向 |

**待办**：本文档 v1.0 提交 engine-architecture-guardian 校验（依赖方向、循环依赖、粒度合理性）；通过后八叶进入 module-designer 精细设计。精细设计必落项：① NW-4 存活标志原子检出与有界 join 双路径（R2/建-4，异常退出不依赖 join 阻塞检出）；② NW-5 分片触发阈值（mtuBytes）与 MessageTooLarge 上限（fragMax × (mtuBytes − 帧头开销)）双口径唯一性 golden 对账；③ NW-6 重组缓冲窗口系数复核（fragMax 上限核算）与 tickRateHz 入站延迟上界复核（§6 叶期复核项）；④ NW-7 零平台条件编译宏机读扫描 + 零第三方网络库符号扫描（NW-3 方案 A 合规面）；⑤ NW-8 MemTag=Network 残留自检与 Zone 仅 2 处审计（Network→Profiler 观测边归属核对）；⑥ TCP 形态可靠层旁路/复用接缝口径裁决回填（NW-6/NW-7 叶期复核项）。
