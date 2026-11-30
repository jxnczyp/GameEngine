# Network 叶子详设：NW-8 模块生命周期与观测（module_lifecycle）

> 文档版本：v1.1（2026-11-29 架构收口修订批：§4/§5 关停段线程退出证明口径修订——join 成功为唯一证明，超时 → 进程级终止兜底 ProcessTerminate(3)（App §4.5）；**用户直接授权修订批，待 guardian 事后复核**；v1.0 = 2026-11-29 module-designer 首版）　评审状态：**已冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[network_module_detailed_design.md](../network_module_detailed_design.md) v1.3 §4.1（初始化全部）/ §4.4（关停全部）/ §4.2（Update 入口编排）/ §2.5（观测面）/ §6（打点行/常驻内存行）/ §8（合规类核账）· 拆分：[split_L1.md](split_L1.md) §3 NW-8 行（**叶子表唯一权威**）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈**230 行**（**≤500 达标，零豁免**）
> **硬红线合规行（DEP-R10 UE 复制层禁对标禁令，逐叶登记）**：本叶零自动实体复制、零快照同步、零属性同步设计；零 FRepLayout/ReplicationGraph/快照复制任何对标引用；零 ecs/scene 符号（banned_edges `Network→ECS/Scene`，DEP-R10）；业务消息 schema/大厅匹配/加密落地/语音/**自动重连（零重连注册/重试编排面）**/网络模拟器/会话录制零出现（§1.2 十条禁项承接见 §1.4/§8）
> **决议内化（工单包⑮ + NW-ARB-9，2026-11-29）**：NW-1=路线①（**收发线程启动/有界 join 编排归本叶**——创建权本体在 NW-4；关停序 = THR-R09 段位排布唯一落位本叶，对齐 04 §2.1）· NW-2=C MemTag=Network（**预分配唯一执行点 = 本叶 Init**；残留自检核账面 = 本叶 Shutdown）· NW-3=A（后端就绪经 NW-7 编排——本叶零 socket 符号）· NW-4=A（零平台符号——平台接缝唯一在 NW-7）· **App→Network 入边已登记静态依赖边（NW-ARB-9）**——App 侧消费/装配面为静态依赖边直调，服务注入临时口径已废止（历史留档）· 分片阈值：双口径 golden 对账核账面落位本叶 §8 · 排空单口径：本叶 Update 仅编排转发（水位统计归 NW-3、排空归 NW-3）· 错误码 0x000F 段随 **NW-ARB-8 批处理**登记（引用登记面 = Core §2.2 + engine_rules.yaml error_segments）
> MemTag：Tag=Network（NW-2 方案 C 落定）——本叶为**记账核账面**（预分配执行点 + Shutdown 残留自检）
> 依赖权威核对：global_deps.md v1.4 `network: [core, profiler]` ≡ engine_rules.yaml dag_edges（`{Network→[Core, Profiler]}`）——**本叶为层内唯一 Profiler 触碰叶**（Zone 打点调用归属 Network→Profiler 显式允许观测边；Zone 原语设施能力经 Network→Core 边 Core §2.10——双通道口径，顶层详设 §2.5）；层内边集 = {NW-8→NW-1, NW-8→NW-2, NW-8→NW-4, NW-8→NW-7}（split_L1 §4 权威，核对一致）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

模块**唯一 Init/Shutdown 入口与观测面**：Init 预分配编排（MemTag=Network 唯一执行点）、收发线程启动编排、事件注册、**THR-R09 关停序编排**（split_L1 落位段）、QueryNetworkStats 聚合出口、打点登记（Update/PollMessages 两 Zone，Network→Profiler 观测边）。

### 1.2 做什么 / 不做什么

- **做**：
  - Init（句柄表/队列/帧缓冲/重组池预分配入口调用——调 NW-4，记账 Tag=Network，预算 <20ms；RegisterEvent(ConnectionStateChanged)——重名 → Result 失败 = App 启动终止工程错误口径；收发线程启动编排——调 NW-4；传输后端就绪——调 NW-7）；
  - Shutdown THR-R09 段位排布（停产帧 DestroySession 级联——调 NW-2 → NW-4 有界 join → NW-7 后端关闭 → 预分配释放 → **Tag=Network 残留自检**（非零残留 = Error 日志不阻塞退出，Core §4.3 口径）→ 逆序析构）；
  - UpdateMs/DispatchMs 两 Zone 登记与打点调用（≤100ns/Zone，仅 2 Zone/帧——调用归属 Network→Profiler 显式观测边，Zone 原语设施经 Core §2.10 双通道口径）；
  - Update 每帧入口编排转发（②③ 步调度：NW-3 水位统计 → NW-4 镜像消费/事件发布确认/统计刷新）；
  - QueryNetworkStats 聚合出口（[Any] POD 值拷贝——镜像读面经 NW-3/NW-4 端点）；
  - MemTag=Network 记账核账面（split_L1 落位段执行点）。
- **不做**：每帧业务逻辑（水位统计归 NW-3、状态推进编排仅转发）、会话/消息/协议实现（NW-2/3/5/6/7）、直接触碰线程 join 细节（编排调用 NW-4 原语）、App 侧消费面转发（App 为模块级入边直调公共 API，不经本叶转发）、逐连接/逐消息 Zone（低侵入红线）。

### 1.3 允许依赖

- **层内**：NW-1（Config/事件载荷/错误码）、NW-2（DestroySession 级联）、NW-4（预分配入口/线程启动/有界 join）、NW-7（后端就绪/关闭）；
- **模块级**：Core（Result/EventBus）+ **Profiler（Zone 打点观测边——层内唯一 Profiler 触碰叶）**。

### 1.4 禁止依赖 / 禁止调用清单

- **ecs/scene 一切符号**（DEP-R10——生命周期编排面无实体/快照位）；
- NW-3/NW-5/NW-6 直调（帧内消息面与协议算法对本叶不可见——关停序不触协议算法）；NW-2/NW-4/NW-7 内部符号（仅编排原语调用）；
- socket 符号（经 NW-7）；
- **逐连接/逐消息 Zone**（低侵入红线——仅 2 Zone/帧，§8 审计）；
- **自动重连任何注册/重试编排**（§1.2 禁项封口——Init/Update 面零重连钩子）；
- App 转发面（App 静态依赖边直调公共 API——本叶不做服务注入桥）；
- 直接线程创建/join 原语（NW-4 私有——本叶仅编排调用）。

---

## 2. 对外公开 API 契约

> 本叶承载模块**公共生命周期与观测签名**（App 经已登记静态依赖边直调，NW-ARB-9）。Init/Update/Shutdown 签名语义 = **v1-frozen**；NetworkConfig/NetworkStats = v1-evolving。

```
fn Init(NetworkConfig) -> Result<void>             // [Game]；装配期唯一入口（App 装配序显式 Init——
                                                   //  Core/Asset 之后、Editor::Init 之前默认表述）；
                                                   //  预分配（调 NW-4，Tag=Network，预算 <20ms）+
                                                   //  RegisterEvent(ConnectionStateChanged)（重名 →
                                                   //  Result 失败 = App 启动终止工程错误口径）+
                                                   //  后端就绪（调 NW-7）+ 收发线程启动（调 NW-4）；
                                                   //  失败 = Err 状态上报，App 裁量退出或降级运行
                                                   //  （模块不自裁）；Loopback 形态全量 API 可用
fn Update(FrameTime) -> Result<void>               // [Game]；每帧固定入口（§4.2 编排转发）：
                                                   //  ① NW-3 RefreshWatermarks（水位统计）→
                                                   //  ②③ NW-4 镜像消费/事件发布确认/统计刷新 →
                                                   //  返回（App 随即调 PollMessages 实际排空——
                                                   //  排空唯一执行点在 NW-3，R2/P2-2）
fn Shutdown() -> void                              // [Game]；THR-R09 段位排布（§4 关停时序——
                                                   //  唯一关停路径编排落位）

fn QueryNetworkStats() -> NetworkStats             // [Any]；只读 POD 值拷贝，状态镜像聚合出口
                                                   //  （Audio P2-3 同构口径；性能面板数据源；
                                                   //  recvQueueDepth 由 Update 水位统计刷新）

// ── 叶内内部面 ──
fn BeginUpdateZone / EndUpdateZone                 // internal；UpdateMs/DispatchMs 两 Zone 登记
                                                   //  （Network→Profiler 观测边调用面）
fn MemTagSelfAudit() -> void                       // internal；Shutdown 期 Tag=Network 残留自检
                                                   //  （非零残留 = Error 日志不阻塞退出，Core §4.3）
```

- **线程约束（THR-R01 逐签名）**：Init/Update/Shutdown = **[Game]**（主线程装配/帧循环/关停面）；QueryNetworkStats = **[Any]**（只读 POD 值拷贝）；Zone/MemTagSelfAudit = internal（[Game] 面调用）；
- **ABI 稳定标记**：Init/Update/Shutdown/QueryNetworkStats 签名 = **v1-frozen**；NetworkConfig/NetworkStats 字段 = v1-evolving（只增不改，API-R03）；Zone 落点编排 = internal；
- **错误码**：Init 失败 → ListenFailed/OutOfMemory（0x000F 段 + Core 通用段，NW-ARB-8 引用登记）；RegisterEvent 重名 → Result 失败（工程错误口径）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：本叶零自有数据实体（编排面）——全部实体归 NW-2（句柄表）/NW-4（队列/池/镜像）/NW-7（后端）；本叶持有编排顺序权威与注册面状态（事件注册回执/Zone 登记位）；
- **生命周期**：模块生命周期 = App 装配期 Init → 主循环全程 Update → 停产帧 Shutdown（与主循环全程绑定；启动期静态装配——与 Input/Audio §1.3 同口径）；
- **指针/引用约束**：
  - 零上层对象指针持有（编排面只触 NW-x 编排原语与 Core/Profiler 设施）；
  - 零连接/会话对象直触（一律经 NW-2/NW-4 编排原语）；
  - NetworkStats 为聚合值拷贝出口（零内部引用外泄）；
- **内存**：零自有分配（预分配执行点编排 = 调 NW-4，实体记账 Tag=Network；本叶侧稳态零堆分配，MEM-R05）。

---

## 4. 关键时序流程

- **初始化（§4.1 全部落位）**：App（装配，静态依赖边直调）→ Init(NetworkConfig{mtuBytes=1200, fragMax=32, tickRateHz=30, …}) → ① NW-4 预分配入口（句柄表/收发队列/帧缓冲/重组池一次性预分配，重组缓冲按 fragMax 上限核算；Tag=Network；稳态零分配）→ ② RegisterEvent(ConnectionStateChanged)（重名 → 启动终止）→ ③ NW-7 后端就绪（Udp/Tcp 经 Core §2.9；Loopback 无 socket）→ ④ NW-4 StartIoThread（[Network] 自建收发线程启动，创建权 = 宪法 v1.5 白名单）→ 返回 Result&lt;void&gt;；预算 <20ms（无资源加载、无 GPU 依赖）；
- **每帧更新（§4.2 编排转发）**：Update [Game] → Zone(UpdateMs) → ① NW-3.RefreshWatermarks（水位统计，不搬运）→ ②③ NW-4 镜像消费/事件发布确认/统计刷新 → EndZone → 返回（App 随即 PollMessages 实际排空——NW-3 唯一排空点）；Zone(DispatchMs) 登记 = NW-3 排空关键路径包裹点（仅 2 Zone/帧）；
- **异步路径**：无独立异步编排（异步面全在 NW-4 tick——本叶零 socket/零线程直触）；
- **关停（§4.4 THR-R09 段位排布——唯一落位）**：停产帧 → Update 停调 → NW-2.CascadeDisconnectAll（逐一 DestroySession 级联：待发可靠队列尽力发送 + 有界窗；会话层 Dropped 迁移为连接状态机终态，不构成 io_worker 线程退出证明）→ NW-4.StopIoThread（join 有界超时 THR-R08；**join 成功返回 = 线程退出唯一证明**；超时未确认退出 → 记 Fatal 日志 + 本段失败上报编排面 → 触发进程级终止兜底 ProcessTerminate(3)（App §4.5，2026-11-29 收口修订——取代 v1.1 原"超时项强制 Dropped + Warn，不无限等待"表述：Dropped 为会话状态而非线程退出证明，继续 ReleaseQueuesAndPools 与 io_worker 构成竞态））→ NW-7.CloseBackend（socket 关闭/Loopback 摘除）→ NW-4.ReleaseQueuesAndPools（释放预分配缓冲，仅 join 确认后执行）→ MemTagSelfAudit（Tag=Network 残留自检——非零残留 Error 日志不阻塞退出）→ 模块逆序析构；无自有帧尾安全队列依赖（无 GPU 资源）、无 Job 依赖（NW-1 落定零 Job 提交）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Init 失败（端口占用/权限/预分配失败/事件重名） | Result{ListenFailed/OutOfMemory/…} 状态上报 | App 裁量：退出 / 降级运行（单机模式，上层概念）；**模块不自裁**；Loopback 形态全量 API 可用 |
| [Network] 收发面异常退出 | NW-3/NW-8 存活标志原子检出（R2/建-4）→ Err 上报 | 模块进入不可用态，App 裁量重启装配；不进程级 panic |
| Shutdown 级联中有连接未及断开 | 有界窗尽力发送 → 强制 Dropped + Warn（不无限等待） | 关停路径有界（THR-R08/THR-R09），不阻塞退出；Dropped 仅为会话终态，线程退出以 NW-4.StopIoThread join 成功为准（join 超时 → 进程级终止兜底，App §4.5） |
| MemTag 残留自检非零（Tag=Network） | Error 日志（不阻塞退出，Core §4.3 口径） | 定位面 = PERF 面板按 Tag=Network 分配点 |
| 稳态堆分配 >0（运行期监控） | PERF 面板按 Tag=Network 定位 | MEM-R05 豁免须仲裁（ARB-D02）；默认实现零分配 |
| Update 期间 NW-4 端点失败 | 失败经返回值透传（不吞错——API-R04 不静默） | 连接粒度隔离 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Init 预算 | <20ms（预分配 + 线程启动 + 后端就绪） | 无资源加载、无 GPU 依赖 |
| Update 编排转发开销 | 计入 Update + PollMessages 合计 ≤0.3ms（NW-3/NW-4 执行面） | 编排转发面 O(活跃会话数) |
| 打点开销 | ≤100ns/Zone，仅 2 Zone/帧 | 06 §3 CPU Zone 口径（设施经 Core §2.10，调用归 Network→Profiler 观测边） |
| 常驻内存 | 模块 ≤8MB（句柄表+收发队列+缓冲池——重组缓冲按 fragMax 上限核算计入；Tag=Network 核账面 = 本叶） | 与 Core/Job 常驻预算同量级口径 |

- **热点**：无（编排面非数据面——Update 转发与 Zone 包裹为唯一每帧路径）；
- **复杂度**：Init O(容量)；Update O(活跃会话数)（转发）；Shutdown O(连接数)；
- **压测指标**：updateMs Zone 与 NetworkStats 对账；常驻内存满载 ≤8MB 验证（Tag=Network 核账）；30 分钟长跑稳态零堆分配（MemTag 速率表）；**合规类机读扫描核账面**（§8）。

---

## 7. 序列化/持久化规则

- **本叶无序列化/持久化产物**（模块零磁盘持久化格式——§1.2 会话录制/抓包落盘禁项；不占用 Core §7 schemaId 登记表——该表为磁盘持久化格式登记面，本模块零登记，未来录制格式需求另行提请工单）；
- NetworkConfig 为运行时装配配置（EngineConfig 域），非持久化承诺接口（internal 序列化面）；
- **0x000F 错误码段登记引用**：分段权威位置 = Core 详设 §2.2 错误码分段登记表，随 **NW-ARB-8 批处理**回填（Core §2.2 五段 + engine_rules.yaml error_segments 节新建）——本叶为模块登记口径核对面。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Init→Update→Shutdown 全生命周期编排序（预分配→注册→后端就绪→线程启动 / 级联→join→后端关闭→释放→自检→逆序析构）；QueryNetworkStats 聚合出口与 NW-3/NW-4 镜像一致；Zone 包裹路径仅 2 处命中 |
| 边界 | Init 预算 <20ms 实测；Loopback 形态全量 API 可用验证（非部分禁用）；Shutdown 在零会话/满会话两态的有界性；MemTag 残留自检零残留正例 |
| 异常 | Init 端口占用 → ListenFailed Err 上报（App 裁量口径——模块不自裁验证）；事件重名 → 启动终止工程错误口径；收发线程异常退出 → 存活检出 → Err 上报链；MemTag 非零残留 → Error 日志不阻塞退出；Shutdown 中 join 超时 → 进程级终止兜底路径（ProcessTerminate(3)，App §4.5——2026-11-29 收口修订口径） |
| 并发 | Shutdown 编排与 Update 停调的节拍对齐（停产帧语义——无新命令受理竞态）；QueryNetworkStats [Any] 读与 Shutdown [Game] 写并发安全 |
| 合规 | **MemTag=Network 残留自检与记账核账（split_L1 待办⑤——分配记账仅 Tag=Network 扫描，MemTag v1.2 枚举合规）；Zone 仅 2 处审计（逐连接/逐消息 Zone 零出现——Network→Profiler 观测边归属核对）**；**分片阈值双口径 golden 对账核账（split_L1 待办②联动——mtuBytes 触发 / fragMax 派生上限唯一性）**；0x000F 段登记引用与 NW-ARB-8 批处理口径核对；**DEP-R10 扫描：零 ecs/scene 符号（banned_edges 机读 + 人工审计双保险）；零 FRepLayout/ReplicationGraph/快照复制/属性同步对标符号 pattern 扫描（硬红线 §8 用例）**；零自动重连注册/编排面扫描（§1.2 封口）；零 socket 符号（经 NW-7 核对）；零直接线程创建/join 原语（编排调用 NW-4 核对）；[Network] 线程创建合规联动核账（NW-4 落点 + THR-R06 allowed_dirs src/network/ 机读核对）；App 静态依赖边直调口径验证（服务注入零路径——NW-ARB-9 废止口径核对） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NW-T10 | Update 入口编排转发面粒度 | A=本叶直调 NW-3 水位统计/NW-4 镜像消费（编排单点清晰，当前设计）；B=NW-3 自持 Update 钩子由本叶注册调用（解耦但引入注册面） | Update 编排路径、Zone 包裹落点 | **倾向 A**（编排单点 + Zone 落点集中；internal 面零冻结触碰） |
| — | 接收通道形态 / 加密扩权归属 | 维持顶层 **NW-ARB-5 / NW-ARB-6 waiting-arbitration 登记**（事件注册面仅 ConnectionStateChanged 现状；加密 Hook 占位保守不做） | 本叶 Init 注册面 / 观测面 | 默认表述，不预设裁决 |
