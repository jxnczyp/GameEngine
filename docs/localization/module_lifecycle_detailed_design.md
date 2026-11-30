# Localization 叶子详设：LC-6 模块生命周期、观测与服务注入挂载（module_lifecycle）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[localization_module_detailed_design.md](../localization_module_detailed_design.md) v1.2 · 拆分：[split_L1.md](split_L1.md) §3 LC-6 行（权威叶子表）
> 依赖权威源核对（2026-11-29）：global_deps.md `localization: [core, asset, profiler]` / engine_rules.yaml dag_edges 行 / banned_edges DEP-R11 行——三处一致在位，**无缺边、无冲突，无需登记边回填工单**；本叶 **Asset 符号零引用**（释放/出清全经 LC-2 面）、Profiler 直调点 = Zone 登记与打点调用（观测边内，**Profiler 符号收敛 LC-3/LC-6 两叶**）。
> 决议内化（工单包⑱，归档 MODULE-BATCH-ARB11-19.md，2026-11-29）：**LC-ARB-1=A**（**LocSys 服务接口对象构造与注入挂载落位本叶**——Init 成功进入服务态后构造接口对象交付装配系统注入承接（G-ARB-20261128-1 推荐方案 B 承载形态）；App/UI/装配层持抽象接口指针调用，本模块对消费方零反向感知、零静态直调边；LC-ARB-9 装配效力确认待办随本叶登记）· **LC-ARB-2=C**（MemTag=Localization——本叶为**核账锚点**：LocStats 镜像槽 Init 预分配 + 合规核账落点，见 §3/§8）· **LC-ARB-3=A**（Update③ 退役窗出清调度落位本叶——调 LC-2 时序性出清原语：提交点不释放、延迟一个同步点即出清，不判定"活跃视图票据引用"（可判定量终态口径）；关停特判 = 关停后无后续同步点，不再延迟，关停即出清）· **LC-ARB-4=①A**（本叶零事件发布原语——唯一发布点在 LC-4 提交点；本叶仅消费镜像面）。多字节镜像发布形态已落名：seqlock 序号校验镜像 / 双缓冲镜像二选一 = **internal 实现期选型**（选型落 LC-2 §9 LC2-R-1，本叶 StatsMirror 消费原语），契约面承诺 THR-R03 单写多读 + 读侧无撕裂（标量单原子/多字节镜像分档——对照 audio GetVoiceState 口径与 Asset §3.1 Record.state 先例，引用均已核对放行状态）。
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈230 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

Init/Update/Shutdown **唯一入口编排**：Update 三段编排（①→LC-3 / ②→LC-4 / ③退役窗出清调度 + 统计镜像发布）、LocStats 观测汇集与 QueryLocStats 镜像读面、LocSys 服务接口对象构造与注入挂载（LC-1=A 承载落位）、Profiler Zone 登记、MemTag 核账锚点、关停 THR-R09 本模块段编排。

### 1.2 做什么 / 不做什么

- **做**：Init（配置校验入口调 LC-1 ValidateConfig（回退链环检测失败不进入服务态）→ 预分配编排（LC-2 StoreInit 承载实例面；pending/镜像槽归 LC-4/LC-6 承载——分配全部 Tag=Localization，稳态零堆分配 MEM-R05）→ defaultLanguage 登记（仅登记，不虚构"默认表自动加载"——激活仍需对应表 Ready）→ 进入服务态 → 构造 LocSys 服务接口对象交付装配系统注入承接；预算 <50ms；零外部资源加载）；Update 总编排（[Game]：①段委派 LC-3 PollAssembly → ②段委派 LC-4 CommitPendingSwitch → ③段：退役窗出清调度（调 LC-2 DrainRetired——时序性出清，LC-3=A 落定值）+ 计数汇集（LC-4 ReadSwitchCounters / LC-5 计数宿主拉取）+ LocStats 镜像发布（经 LC-2 MirrorPublish 原语）；每帧固定开销 ≤10µs；不做 IO、不等待任何线程（THR-R08））；Shutdown（停产帧：pending 切换丢弃（委派 LC-4 DiscardPending，单槽清空零提交）→ 活动集/登记表逐项释放等价（经 LC-2 StoreShutdown：激活表 Unpin；**退役窗关停特判：关停后无后续同步点，不再延迟，关停即出清**）→ 代际槽最终递增（LC-2 AdvanceEpoch 终写——全部句柄失效，旧句柄查询返回失效无悬垂）→ MemTag 逐项残留统计配合 Core §4.3 分配器自检（Tag=Localization））；QueryLocStats（[Any] 镜像读面——滞后 ≤1 帧，读侧无撕裂，对照 audio GetVoiceState 镜像滞后口径，引用已核对放行状态）；LocStats 计数汇集（经 LC-4/LC-5 计数面拉取——单向拉取，不反向注入）；Profiler Zone 登记与守卫裁剪口径落实（覆盖全部跨模块调用点审计——观测边内，PF-ARB-lessons 教训①）；合规核账锚点（零 Scene/实体符号、零文件 IO、MemTag 全量归属 Tag=Localization、零虚构 Core 设施扫描的核账落点）。
- **不做**：任何存储/装配/切换/查询本体（全部调 LC-1~LC-5 面）；状态镜像翻转与提交执行（LC-3/LC-4，本叶仅编排入口）；查询/切换的降级策略决策（上层域）；Asset 登记回填与 0x0012 段回填（LC-ARB-6/7 工单）；LC-ARB-9 装配效力裁决（仅登记确认待办）；除 LC-4 提交点外的事件发布。

### 1.3 允许依赖

- 层内：LC-1（LocConfig/LocSys 服务接口抽象/服务态判定/错误码映射）、LC-2（出清原语/镜像槽原语/释放与代际终递/记账读取）、LC-3（Update① 段委派）、LC-4（Update② 段委派 + 关停 pending 丢弃 + 计数拉取）、LC-5（计数拉取——仅经公开计数面，禁私有内部符号）；
- 模块级：Core（分配器自检联动 Core §4.3、事件总线 RegisterEvent 装配期登记面——LanguageChanged 装配期登记经本叶，发布点在 LC-4）；Profiler（Zone/打点调用——显式允许观测边）。

### 1.4 禁止依赖 / 禁止调用清单

- LC-3/LC-4/LC-5 私有内部符号（仅经各叶公开编排面委派）；
- Scene/Renderer/ECS 一切符号（DEP-R11 宪法字面禁令 + banned_edges 机读条目——零被调度 System，无 ECS 注册面）；RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor（无边即禁全集）；
- App/UI/装配层内部符号（注入为单向接口对象交付——零反向感知、零静态直调边，LC-1=A 终态）；Asset 符号（释放/出清全经 LC-2 面）；文件 IO 原语（零文件 IO）；自行 std::thread（THR-R06）；除 LC-4 提交点外的事件发布原语；ICU 类格式化/翻译工作流/伪本地化工具/语音本地化/通用键值存储符号（LC-ARB-8②③④⑥ 扩权封口）。

---

## 2. 对外公开 API 契约

> 本叶为模块门面实现锚点（Init/Update/Shutdown/QueryLocStats = 模块详设 §2.1/§2.5 v1-frozen 签名实现落位；服务对象交付面 = LC-1 LocSys 接口锚点）。签名记法 = Core §2 伪签名约定，零实现代码。

```
// ── 模块门面 v1-frozen 签名实现锚点 ──
fn Init(LocConfig cfg) -> Result<void>          // [Game]；装配经服务注入承接（LC-1=A 落定主通道；
                                                //  G-ARB-20261128-1 推荐方案 B 承载形态）：
                                                //  ①LC-1 ValidateConfig（非法 → Err 不进入服务态，
                                                //  模块不自裁——App 裁量退出或降级运行）；
                                                //  ②预分配编排：LC-2 StoreInit + pending 单槽/
                                                //  镜像槽/计数宿主一次性预分配（稳态零堆分配，
                                                //  分配 Tag=Localization）；
                                                //  ③defaultLanguage 登记（仅登记，不虚构默认表
                                                //  自动加载）；
                                                //  ④LanguageChanged 装配期事件登记（Core 总线
                                                //  RegisterEvent 面——Event ABI 冻结面零触碰）；
                                                //  ⑤进入服务态 → 构造 LocSys 接口对象交付装配
                                                //  系统注入承接；预算 <50ms；零外部资源加载
fn Update(FrameTime ft) -> void                 // [Game]；App 主循环每帧驱动，三段编排：
                                                //  ①LC-3 PollAssembly（表装配轮询——Record.state
                                                //  镜像唯一写点段位）；
                                                //  ②LC-4 CommitPendingSwitch（pending 切换提交，
                                                //  同步点内）；
                                                //  ③LC-2 DrainRetired（退役窗时序性出清调度）+
                                                //  计数汇集（LC-4/LC-5 拉取）+ LocStats 镜像发布
                                                //  （LC-2 MirrorPublish——滞后 ≤1 帧）；
                                                //  不做 IO、不等待任何线程（THR-R08）
fn Shutdown() -> void                           // [Game]；THR-R09 本模块段位：停产帧首步 LC-4
                                                //  DiscardPending（pending 丢弃零提交）→ LC-2
                                                //  StoreShutdown（激活表 Unpin；退役窗关停特判
                                                //  出清；content/index 全部释放；代际槽最终递增）
                                                //  → MemTag 逐项残留统计配合 Core §4.3（Tag=
                                                //  Localization）；无 GPU 资源、无 IO 线程、无自有
                                                //  线程、无自有持久化队列排空项
fn QueryLocStats() -> Result<LocStats>          // [Any]；统计多字节 POD 镜像读（LC-2 MirrorRead
                                                //  原语；[Game] Update③ 发布，单写多读 THR-R03；
                                                //  滞后 ≤1 帧，读侧无撕裂）

// ── 服务注入交付面（LC-1=A 落定承载）──
fn DeliverService() -> LocSys&                  // [Game]（Init 成功进入服务态后一次性交付）；
                                                //  接口对象构造与挂载唯一落位本叶；装配系统持
                                                //  LC-1 抽象接口指针注入消费面；App/UI/装配层
                                                //  内部符号零引用（单向交付，零反向感知）
```

- **线程约束**（THR-R01 逐 API）：Init/Update/Shutdown/DeliverService = **[Game]**（生命周期单写面——预分配/三段编排/关停排空均在 [Game] 段位；Update 内委派面继承各叶标注：①② [Game] 写面、③ 发布面 [Game] 写）；QueryLocStats = **[Any]**（只读镜像面，THR-R03 无撕裂）。跨线程调用未标注接口需走消息队列（THR-R01）。
- **ABI 稳定标记**：Init/Update/Shutdown/QueryLocStats 签名、LocStats 字段 = **v1-frozen 签名 / LocStats 字段 v1-evolving（只增，API-R03）**；DeliverService 交付形态 = LC-1 LocSys 接口锚定（v1-frozen 方法集）；Update 三段编排顺序、计数汇集实现、Zone 登记形态 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
模块生命周期态 { Uninitialized → ServiceReady → ShutDown }   // [Game] 单写面；服务态判定锚点
LocStats 镜像槽（经 LC-2 MirrorSlotRef 承载）                  // Init 预分配，Tag=Localization；
                                                              //  Update③ 唯一写点（[Game]），QueryLocStats
                                                              //  [Any] 读——单写多读
计数汇集快照缓冲                                               // Update③ 帧内临时（栈/池面零堆分配）
LocSys 接口对象                                                // Init 成功后构造；所有权交付装配系统
                                                              //  （注册方保证存活期覆盖至 Shutdown——对齐
                                                              //  Asset Hook 指针生命周期先例口径）；内部聚合
                                                              //  转发至 LC-2/LC-4/LC-5 公开面，LC-2~LC-5 各叶
                                                              //  对注入机制零感知
```

- **所有权**：模块生命周期态与 LocSys 接口对象构造权归本叶；LocStats 镜像槽结构归 LC-2（本叶为写点唯一执行者）；预分配面归属分段：实例面 LC-2 / pending 单槽 LC-4 / 镜像槽+计数汇集面 LC-6（split_L1 §2 落位段口径）；
- **生命周期**：模块态 Uninitialized→ServiceReady（Init 成功）→ShutDown；Update 仅在 ServiceReady 态有效（防御断言）；LocSys 接口对象存活期 = 服务态全程（装配系统保证，关停后交付面失效——旧指针调用经服务态判定拒绝）；
- **指针/引用约束**：禁持 LC-2/LC-3/LC-4/LC-5 私有内部符号与内部指针（仅公开编排面）；禁持 Entity/组件/场景对象引用任何形态（DEP-R11）；禁持 Asset Record 内部指针；禁持 App/UI/装配层内部符号（单向交付）；
- **内存**：LocStats 镜像槽 Init 预分配 **Tag=Localization**（LC-ARB-2=C）；Update 段摊还面缓冲（如有）Tag=Localization；稳态路径零堆分配（MEM-R05）；**核账锚点**：模块内分配全量记 Tag=Localization（核账清单 = split_L1 §2 分配点全量清单：LC-2 content/索引/实例表/退役窗 + LC-4 pending/镜像槽 + LC-6 镜像槽/摊还面；LC-1/LC-3 零堆分配面；LC-5 查询输出 Arena 分配不另记账）。

---

## 4. 关键时序流程

- **初始化时序（Init，[Game]）**：App（装配，服务注入通道）→ ValidateConfig（链环检测失败 → Err 不进入服务态）→ 预分配编排（LC-2 StoreInit + pending/镜像槽/计数宿主）→ defaultLanguage 登记 → LanguageChanged 装配期登记（Core RegisterEvent）→ 服务态翻转 → DeliverService 交付装配系统；预算 <50ms；零外部资源加载（表全部经 LoadTable 注册路径进入）；
- **每帧更新时序（Update，[Game]）**：①LC-3 PollAssembly（表装配轮询）→ ②LC-4 CommitPendingSwitch（pending 存在时切换提交——LanguageChanged 唯一发布点在 LC-4 内）→ ③LC-2 DrainRetired（退役窗时序性出清：**提交点不释放、延迟一个同步点即出清，无引用判定条件**）→ 计数汇集（LC-4 ReadSwitchCounters + LC-5 计数宿主拉取 → LocStats 组装）→ LC-2 MirrorPublish（StatsMirror 发布，滞后 ≤1 帧）；每帧固定开销 ≤10µs（轮询 O(登记表数) + 提交/清理摊还）；无 IO、无等待（THR-R08）；
- **异步流程**：本叶零异步主链（表加载异步全链 = LC-2 注册装载 + LC-3 轮询消费，编排入口即 Update①；切换异步语义 = 排定→下一帧提交，编排入口即 Update②）；
- **关停时序（Shutdown，[Game]，THR-R09 本模块段位）**：停产帧首步 LC-4 DiscardPending（pending 切换丢弃，零提交——已排定未提交路径终止）→ LC-2 StoreShutdown（活动集/登记表逐项释放等价：激活表 Unpin；**退役窗关停特判——关停后无后续同步点，不再延迟，关停即出清**；content/index 全部释放；代际槽最终递增——全部句柄失效，旧句柄查询返回失效，无悬垂）→ MemTag 逐项残留统计配合 Core §4.3 分配器自检（Tag=Localization）→ 返回（无 GPU 资源、无 IO 线程、无自有线程、无自有持久化队列排空项——仅有的自持排队面 = pending 单槽 + 退役窗，均已于停产帧首步排空）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Init 配置非法（cap=0/回退链成环/槽位上限=0） | ValidateConfig 具名 Err，不进入服务态（不构造服务对象、不交付注入） | 模块不自裁（Input §5 口径同构）——App 裁量退出或降级运行 |
| Init 预分配失败（LC-2 StoreInit Err） | Init 整体 Err，不进入服务态；已分配面回滚 | 零半初始化态泄漏 |
| Update 非服务态调用（防御） | 断言 + 空操作返回 | 不崩溃 |
| Update③ 出清异常（LC-2 DrainRetired 防御返回） | 计入下一帧重试（时序性出清幂等） | 不阻塞帧推进（THR-R08） |
| 关停期 pending 未提交 / 退役窗未出清 | 停产帧首步清空/特判出清（§4 关停时序） | 关停不阻塞（THR-R08/R09）；无残留缓冲 |
| 稳态堆分配 >0 | MemTag 面板定位（Tag=Localization——本叶核账锚点） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现零分配 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Init | <50ms（预分配 + 校验 + 登记面） | 装配期一次性 |
| Update 每帧固定开销 | ≤10µs（①轮询 + ②提交摊还 + ③出清摊还 + 镜像发布） | PERF-R02 8ms 预算的 ≤0.125% |
| QueryLocStats | O(结构大小) 镜像读拷贝，无撕裂；滞后 ≤1 帧 | 低频观测面 |
| 计数汇集 | O(1) 快照拷贝（计数器集固定小） | Update③ 摊还 |
| Zone 打点 | ≤100ns/Zone（对齐 06 §3 与 Profiler §6 口径） | 观测边内 |
| 堆分配 | 稳态 0（预分配面承接） | MEM-R05 |

- **热点**：Update③ 计数汇集组装（每帧）、StatsMirror 发布拷贝；
- **性能风险点**：①LocStats 字段增长（v1-evolving 只增通道）放大镜像拷贝——增长须复核 ≤10µs 每帧预算；②Update 三段编排委派开销（直调零虚面——LC-1 LocSys 接口仅消费面，编排面为直接委派）；
- **压测指标**：30 分钟长跑零泄漏 + 查询路径稳态零堆分配（MemTag 速率表，Tag=Localization）；每帧固定开销 ≤10µs 分布回归；QueryLocStats 镜像滞后 ≤1 帧断言（并发压测内）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（零文件 IO；生命周期态为纯内存态）；LanguageChanged 装配期登记经 Core 事件总线 RegisterEvent 面（内存面登记，非持久化）；0x0012 段错误码回填与 Asset 侧 .kloc 登记均为 LC-ARB-6/7 批处理工单（本叶不承接不回填）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Init 全序（校验→预分配→登记→服务态→DeliverService）golden；Update 三段编排序断言（①→②→③ 恰各一次，③ 内出清→汇集→发布序）；QueryLocStats 镜像滞后 ≤1 帧对账；关停全序（pending 丢弃→特判出清→代际终递→残留统计零残留） |
| 边界 | 0 表 0 切换空转帧开销 ≤10µs；pending 存在/不存在两分支 Update②；退役窗出清返回 0（空窗）路径；LocStats 镜像发布失败防御重试路径 |
| 异常 | Init 配置非法 → Err 不进入服务态（服务对象不构造断言）；Init 预分配失败回滚零泄漏；Update 非服务态防御；关停期 pending 未提交 + 退役窗未出清特判出清零残留 |
| 并发 | QueryLocStats 与 Update③ 镜像发布并发无撕裂（TSAN + THR-R03 契约）；DeliverService 后 [Any] 消费面与关停竞态（服务态判定拒绝路径——旧接口指针调用安全拒绝）；计数汇集拉取与 LC-4/LC-5 计数宿主并发累积一致 |
| 性能 | 每帧固定开销 ≤10µs 分布回归；Init <50ms；30 分钟长跑 MemTag 速率表（Tag=Localization）零泄漏 |
| 合规 | **零 Scene/Renderer/ECS 符号扫描**（DEP-R11 宪法字面禁令 + banned_edges 机读条目——核账锚点落点）；**无边即禁显式全集 include 扫描**（RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor + App/UI/装配层内部符号零引用——LC-1=A 终态）；零 Asset 符号；LoadSync 零调用点；直接 new/delete = 0（MEM-R01）；**MemTag 全量归属扫描**（模块内分配全量记 Tag=Localization——核账锚点，无"借既有 Tag"表述残留）；**零虚构 Core 设施扫描**（代际槽/退役窗均为模块自持——PF-ARB-lessons 教训③）；零文件 IO 符号；零事件发布原语（除 LC-4 提交点外——全层唯一发布点回归）；**Profiler 调用点经裁剪守卫且总数审计**（覆盖全部跨模块调用点——PF-ARB-lessons 教训①）；Core Event ABI 零触碰（仅 RegisterEvent 装配期登记复用） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| LC6-R-1 | LocStats 计数汇集形态：Update③ 集中拉取汇集 + 镜像单点发布（当前设计）vs 各叶直写共享镜像槽 | A=拉取汇集（StatsMirror 单写者 = 本叶 Update③，THR-R03 单写面结构清晰；拉取 O(1) 快照拷贝）；B=各叶直写（省汇集拷贝，但镜像多写点——破坏单写多读契约，需写侧锁面） | LC-4/LC-5 计数宿主、QueryLocStats 契约 | 倾向 A（B 直接违反单写面，仅作对照留档） |
| LC6-R-2 | 关停释放与代际终递顺序：先代际最终递增后释放（当前倾向）vs 先释放后代际递增 | A=先终递增（旧句柄先行全部失效——关停期残余 [Any] 读面无新视图发出窗口，释放期间无票据可达）；B=先释放（释放与读面竞态窗口内旧票据仍可校验通过——需依赖关停期读面已停前提） | LC-2 StoreShutdown 序、THR-R09 段位 | 倾向 A（关停期读面停运不作 RELEASE 硬依赖；B 留档） |
| LC6-R-3 | Profiler Zone 登记形态：装配期静态登记集（当前倾向）vs 运行时动态注册 | A=静态登记集（Init 期一次性登记切换提交 Zone + GetTextFormat 采样 Zone——LC-3/LC-4 调用点包裹，守卫裁剪口径可静态审计）；B=动态注册（灵活，但调用点审计面动态化、裁剪守卫覆盖核验复杂） | Profiler 观测边核账、PF-ARB-lessons 教训①审计 | 倾向 A（静态集可全量守卫审计——与详设 §8 Profiler 调用点总数审计用例对齐） |

**既有工单分流状态对照（guardian 三清单终态口径，PF-ARB-lessons 教训②延伸案例——本叶不改判、仅对照登记）**：LC-ARB-1=A（LocSys 挂载落位本叶——落定值已内化 §2/§4）与 LC-ARB-3=A（Update③ 出清调度落位本叶）在本叶为承载主体；LC-ARB-2=C 核账锚点落位本叶（§3/§8）；LC-ARB-4=①A（本叶仅装配期登记，发布点归 LC-4）；LC-ARB-1/2/3/4 主项已决议结项（归档 MODULE-BATCH-ARB11-19.md，2026-11-29；LC-ARB-4② 落位叶 = LC-5）；LC-ARB-5 放行（登记类）；LC-ARB-6/7 文档维护批处理项（本叶零承接面）；LC-ARB-8 扩权出口登记（②③④⑥ 在本叶禁止清单封口）；**LC-ARB-9 = 人工确认待办（随本叶登记：服务注入承载形态已定，仅余人工最终确认——本叶不裁决）**。
