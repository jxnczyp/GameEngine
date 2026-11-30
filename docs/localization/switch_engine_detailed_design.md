# Localization 叶子详设：LC-4 语言切换排定与帧同步点提交（switch_engine）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[localization_module_detailed_design.md](../localization_module_detailed_design.md) v1.2 · 拆分：[split_L1.md](split_L1.md) §3 LC-4 行（权威叶子表）
> 依赖权威源核对（2026-11-29）：global_deps.md `localization: [core, asset, profiler]` / engine_rules.yaml dag_edges 行 / banned_edges DEP-R11 行——三处一致在位，**无缺边、无冲突，无需登记边回填工单**；本叶 **Asset 符号零引用**（SetPinned 提交点调用经 LC-2 面）、Profiler 直调点 = 提交 Zone 调用点（观测边内，Profiler 符号收敛 LC-3/LC-6——**本叶 Zone 调用点经守卫宏形态，符号面收敛口径随 LC-6 核账**，与 split_L1 §3 LC-4 依赖行"Profiler（提交 Zone 调用点——经显式允许观测边）"一致执行）。
> 决议内化（工单包⑱，归档 MODULE-BATCH-ARB11-19.md，2026-11-29）：**LC-ARB-3=A**（提交 = [Game] Update② 帧同步点内，04 §2.2 口径内合法段位，零自有线程——候选 B 专职切换线程否决留档；旧表释放 = 延迟一同步点时序性出清，出清原语 LC-2 / 调度 LC-6 Update③）· **LC-ARB-4=①A**（**LanguageChanged 事件推送为落定感知机制——本叶提交点 = 全模块唯一事件发布点**，经 Core 事件总线单向发布（DEP-R09 发布者不知订阅者；Event ABI 冻结面零触碰——复用既有总线契约与 RegisterEvent 装配期登记，载荷 POD 值拷贝）；①B 轮询候选不采纳留档关闭，GetSwitchState 保留为 [Any] 状态查询面非感知主通道）· **LC-ARB-1=A**（本叶零消费面静态直调表述）· **LC-ARB-2=C**（pending 单槽与 SwitchMirror 镜像槽 Init 一次性预分配，Tag=Localization）。多字节镜像发布形态已落名：seqlock 序号校验镜像 / 双缓冲镜像二选一 = **internal 实现期选型**（选型落 LC-2 §9 LC2-R-1，本叶消费原语），契约面承诺 THR-R03 单写多读 + 读侧无撕裂（标量单原子/多字节镜像分档——对照 audio GetVoiceState 口径与 Asset §3.1 Record.state 先例，引用均已核对放行状态）。
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈300 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

语言切换全编排面（LC-3=A 执行主体）：SetLanguage pending 单槽排定（覆盖式）→ Update② 帧同步点提交（活动集装配 + epoch 递增触发 + 指针原子交换 + 旧表入退役窗 + **LanguageChanged 唯一发布点**）→ CancelPendingSwitch 单槽纯清空 → GetLanguage/GetSwitchState 镜像读面 → lastSwitchCommitMs 更新。零查询算法、零存储本体。

### 1.2 做什么 / 不做什么

- **做**：SetLanguage 排定（同 tag 幂等成功不排定；目标 tag 无已登记且 Ready 主表 → 0x0012_0003 不排队不等待——上层监听表 Ready 后重试）；pending 单槽覆盖语义与三态（Idle/Pending）承载；CancelPendingSwitch（Pending 态单槽纯清空零提交开销；Idle 态幂等回执 0x0012_0005 不告警——navigation 0005/audio Stop 幂等先例同构，引用已核对放行状态）；Update② 提交执行（[Game] 同步点内：目标主表就绪防御断言 → 活动集装配（主表 + 回退链逐级就绪表；链级缺失跳过 + fallbackHitCount 计数——语义归属权衡 LC4-R-2 登记）→ 调 LC-2 AdvanceEpoch（写侧触发唯一执行点）→ LC-2 SwapActiveSet → LC-2 EnqueueRetire(旧集) → LanguageChanged 事件入队发布（同步点派发，Core 总线单向）→ lastSwitchCommitMs 更新）；GetLanguage（提交点原子翻转读面）；GetSwitchState（[Any] 多字节 POD 镜像读——消费 LC-2 镜像槽原语，THR-R03 无撕裂契约）；提交段 Zone 打点调用点（提交点单点，观测边内）；提交预算承载（≤0.5ms，零索引重建）。
- **不做**：代际槽/退役窗/镜像槽结构本体（LC-2——本叶仅触发写侧与消费原语）；state 装配轮询与注册校验（LC-3）；任何查询/回退链查找算法（LC-5）；退役窗出清调度（LC-6 Update③ + LC-2 原语）；Update 入口编排与关停 pending 丢弃决策（LC-6——本叶提供 DiscardPending 执行面）；专职切换线程（LC-3=A 候选 B 否决留档——零自有线程面）；切换感知轮询通道（LC-4=①B 不采纳留档）。

### 1.3 允许依赖

- 层内：LC-1（SwitchState/LanguageChanged 载荷/错误码映射）、LC-2（代际槽写侧触发 + 退役窗入队 + 活动集承载 + 镜像槽原语唯一缝——仅经代际/退役窗/镜像原语约定交接，禁持 LC-2 私有内部结构裸指针）；
- 模块级：Core（事件总线契约面发布、原子原语）；Profiler（提交 Zone 调用点——显式允许观测边）。

### 1.4 禁止依赖 / 禁止调用清单

- LC-3/LC-5 内部符号（切换与装配校验/查询互不感知）；LC-2 私有内部结构裸指针（仅经约定面交接）；
- Scene/Renderer/ECS 一切符号（DEP-R11 宪法字面禁令 + banned_edges 机读条目——零被调度 System 面）；RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor（无边即禁全集）；
- Asset 直调（SetPinned 提交点调用经 LC-2 面，本叶零 Asset 符号）；文件 IO 原语；自行 std::thread（THR-R06——LC-3=A 落定，[Game] 同步点内零自有线程）；
- Core Event ABI 写面（仅复用既有总线契约发布 POD 值拷贝载荷——冻结面零触碰）；除提交点外的任何第二事件发布原语。

---

## 2. 对外公开 API 契约

> 本叶为模块内消费面（SetLanguage/GetLanguage/GetSwitchState/CancelPendingSwitch 经模块门面与 LC-1 LocSys 接口锚点对外；CommitPendingSwitch/DiscardPending/ReadCounters 仅被 LC-6 编排调用）。签名记法 = Core §2 伪签名约定，零实现代码。

```
// ── 排定与取消（对外 v1-frozen 签名实现锚点）──
fn SetLanguage(LanguageTag tag) -> Result<void> // [Game]；O(登记表数)；排定语义：仅写 pending 单槽
                                                //  （覆盖式：已有 pending 时新目标覆盖旧目标），实际
                                                //  生效于下一帧提交点；与当前生效语言相同 = 幂等成功
                                                //  （不排定）；目标 tag 无已登记且 Ready 主表 →
                                                //  0x0012_0003（不排队自动等待）
fn CancelPendingSwitch() -> ErrorCode           // [Game]；仅 Pending 态可取消（单槽纯清空，零提交
                                                //  开销）；Idle 态调用 = 幂等回执 0x0012_0005
                                                //  AlreadyFinished（不视为错误告警）
fn GetLanguage() -> LanguageTag                 // [Any]；当前生效语言（提交点原子翻转）
fn GetSwitchState() -> SwitchState              // [Any]；pending 多字节 POD 镜像读——经 LC-2
                                                //  MirrorRead 原语（写点 = 本叶排定/提交点，[Game]），
                                                //  THR-R03 单写多读 + 读侧无撕裂；镜像滞后 ≤1 帧

// ── 提交执行（LC-6 Update② 段唯一委派调用点）──
fn CommitPendingSwitch() -> void                // [Game]；同步点内编排：pending 存在？→ 目标主表
                                                //  就绪防御断言（缺失 = 排定已在 SetLanguage 拒绝，
                                                //  此处仅防御——RELEASE 恢复路径权衡 LC4-R-1 登记）
                                                //  → 活动集装配（主表 + 回退链逐级就绪表；链级缺失
                                                //  跳过 + fallbackHitCount 计数）→ LC-2 AdvanceEpoch
                                                //  → LC-2 SwapActiveSet → LC-2 EnqueueRetire(旧集)
                                                //  → **LanguageChanged 事件入队发布（全模块唯一发布
                                                //  点；[Any→Game 投递] 语义在同步点派发，Core §2.8）**
                                                //  → lastSwitchCommitMs 更新 → SwitchMirror 发布；
                                                //  零索引重建（预建已在 Ready 点完成）；提交点不释放
                                                //  旧表（延迟一同步点时序性出清——LC-3=A 落定）
fn DiscardPending() -> void                     // [Game]；LC-6 关停委派：pending 单槽纯清空零提交
                                                //  （停产帧首步排空——已排定未提交路径终止）

// ── 计数面（LC-6 LocStats 汇集拉取）──
fn ReadSwitchCounters() -> SwitchCounterSnapshot// [Game]；switchCount/lastSwitchCommitMs/pendingSwitch/
                                                //  fallbackHitCount 提交期计数快照（汇集归 LC-6，
                                                //  本叶为计数宿主）
```

- **线程约束**（THR-R01 逐 API）：SetLanguage/CancelPendingSwitch/CommitPendingSwitch/DiscardPending/ReadSwitchCounters = **[Game]**（排定/取消/提交 = 单写面——pending 单槽唯一写者 + epoch 写侧触发唯一执行点 + LanguageChanged 唯一发布点均在 [Game] 段位）；GetLanguage/GetSwitchState = **[Any]**（只读面：GetLanguage 提交点原子翻转读；GetSwitchState 经镜像原语无撕裂读——THR-R03）。跨线程调用未标注接口需走消息队列（THR-R01）。
- **ABI 稳定标记**：SetLanguage/GetLanguage/GetSwitchState/CancelPendingSwitch 签名、SwitchState POD 布局、**切换提交点语义与在途视图生命周期契约（issuing 时刻帧序号锚定——契约表述落 LC-1/LC-5，本叶为执行侧）**、0x0012 段编号 = **v1-frozen**；LanguageChanged 载荷（v1-evolving 只增）；pending 单槽实现/SwitchMirror 发布机制选型 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
pending 单槽 { phase: { Idle, Pending }; tag: LanguageTag? }
                                                // 排定/取消/提交三态的唯一承载面；覆盖语义（重复
                                                // SetLanguage 覆盖旧目标）；Cancel = 单槽纯清空；
                                                // Init 一次性预分配（Tag=Localization——LC-ARB-2=C）
lastSwitchCommitMs: f64                         // 提交耗时统计（LC-6 LocStats 汇集源）
SwitchCounterSnapshot 宿主计数器集               // switchCount/pendingSwitch/fallbackHitCount 提交期
                                                //  计数（栈/池面，零堆分配）
```

- **所有权**：pending 单槽归本叶（承载面唯一）；epoch/活动集/退役窗/镜像槽结构归 LC-2（本叶仅触发写侧与消费原语）；LanguageChanged 载荷定义归 LC-1（发布点归本叶——全模块唯一）；
- **生命周期**：pending 生命周期 = SetLanguage 至提交/取消/关停丢弃；无跨帧自有大对象（预分配面）；
- **指针/引用约束**：禁持 LC-2 content/index 内部指针（活动集装配仅经 LC-2 约定面引用表句柄集）；禁持 Entity/组件/场景对象引用任何形态（DEP-R11）；禁持 Asset Record 内部指针；LanguageChanged 载荷发布为 POD 值拷贝（零引用逃逸）；
- **内存**：pending 单槽/镜像槽 Init 预分配 Tag=Localization；稳态路径零堆分配（MEM-R05）。

---

## 4. 关键时序流程

- **初始化（被 LC-6 Init 编排）**：pending 单槽/计数面/Zone 登记一次性就位（预分配，稳态零堆分配）；Idle 初始态；
- **排定时序**：[Game] SetLanguage → 主表就绪校验（无已登记且 Ready 主表 → 0003 不排定）→ 同 tag 幂等（不排定）→ pending 单槽覆盖写入 → SwitchMirror 发布（Pending 态可见）；
- **提交时序（Update②，[Game] 同步点内）**：pending 存在？→ 防御断言（目标主表就绪）→ 活动集装配（主表 + 回退链逐级就绪表；链级缺失跳过 + fallbackHitCount）→ LC-2 AdvanceEpoch（epoch 递增）→ LC-2 SwapActiveSet（指针原子交换）→ LC-2 EnqueueRetire(旧集)（**提交点不释放**）→ LanguageChanged 事件入队（同步点派发——Core 总线单向，DEP-R09）→ lastSwitchCommitMs 更新 → SwitchMirror 发布（Idle 态）；
- **取消时序**：CancelPendingSwitch → Pending 态单槽纯清空（零提交开销）→ SwitchMirror 发布；Idle 态 → 0005 幂等回执；
- **异步流程（上层切换全链）**：上层轮询表 Ready 面 → SetLanguage 排定 → 下一帧 Update② 提交（LC-6 委派）→ LanguageChanged 事件 → 新语言生效——上层监听事件重查文本（LC-4=①A 落定；禁跨切换点缓存视图契约由 LC-5 侧执行、本叶提交序保证提交帧内旧视图字节有效）；
- **销毁（被 LC-6 Shutdown 编排）**：DiscardPending（停产帧首步单槽清空零提交——已排定未提交路径终止）；零自有排队面残留（退役窗归 LC-2/LC-6 关停特判）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| SetLanguage 目标语言无就绪主表 | 0x0012_0003 LanguageNotAvailable，不排定不等待 | 上层监听表 Ready 后重试 |
| 同 tag 重复 SetLanguage | 幂等成功（不排定，零开销） | 无 |
| 链级缺失（链上某级表未就绪/未登记） | 提交点跳过该级 + fallbackHitCount 计数 | 主表缺失已在排定时拒绝（0003）；级缺失降级不阻断切换 |
| pending 目标表被外部 Release | LC-2 SettleRelease Busy 前置结构性拒绝（0x0001_0008） | 提交点无悬垂目标——结构性保证 |
| CancelPendingSwitch 无 pending | 0x0012_0005 幂等回执 | 不告警（终态幂等语义） |
| 提交点防御断言触发（RELEASE 恢复路径） | LC4-R-1 权衡登记（本叶不预设裁决） | — |
| 关停期 pending 未提交 | 停产帧首步 DiscardPending 清空，零提交 | 关停不阻塞（THR-R08/R09） |
| 稳态堆分配 >0 | MemTag 面板定位（Tag=Localization） | MEM-R05 默认零分配 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| SetLanguage | O(登记表数) ≤2µs@32 表（主表就绪校验哈希面） | 低频调用 |
| CancelPendingSwitch | O(1) 单槽清空 | 零提交开销路径 |
| CommitPendingSwitch | ≤0.5ms（活动集装配 + 指针交换 + epoch 递增；**零索引重建**） | 提交点单帧段位预算 |
| GetLanguage | O(1) 原子读 | — |
| GetSwitchState | O(结构大小) 镜像读拷贝，无撕裂 | 低频状态查询面 |
| Zone 打点 | ≤100ns/Zone，提交点单点 | 观测边内 |
| 堆分配 | 稳态 0（预分配面承接） | MEM-R05 |

- **热点**：活动集装配逐级就绪判定（O(链长)）、SwitchMirror 发布拷贝；
- **性能风险点**：①极端连续切换下退役窗积压（出清全量策略 LC2-R-3 承接）；②镜像发布拷贝开销随 SwitchState 结构增长（v1 结构固定小，evolving 只增通道增长须复核预算）；
- **压测指标**：1000 次连续语言切换零泄漏零残留且每次提交 ≤0.5ms（回归基准）；CancelPendingSwitch 与提交点竞态 TSAN 干净；切换提交耗时分布回归。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（切换为纯内存时序状态机，无落盘面；零文件 IO）；LanguageChanged 事件载荷经 Core 事件总线传递（内存面，POD 值拷贝，非持久化通道）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | SetLanguage→提交→GetLanguage 翻转 + LanguageChanged 载荷对账（oldTag/newTag/epoch 一致）；pending 覆盖语义（连续两次 SetLanguage 仅新目标生效）；CancelPendingSwitch Pending 态清空 + SwitchMirror 回 Idle；回退链逐级装配全就绪 golden；提交链四调用序对账（Advance/Swap/Enqueue/发布恰各一次） |
| 边界 | 同 tag 幂等不排定；链级缺失跳过 + fallbackHitCount 计数；pending 单槽覆盖时序（排定→覆盖→取消→排定→提交仅末目标生效）；epoch 单调递增与提交次数一致 |
| 异常 | 目标语言无就绪主表 → 0003（不排队不等待断言）；CancelPendingSwitch Idle 态 → 0005 幂等回执不告警；pending 目标表被 Release → Busy 前置拒绝、提交点无悬垂目标；关停期 pending 丢弃零提交 |
| 并发 | CancelPendingSwitch 与提交点竞态（同帧取消 vs 提交序断言——TSAN 干净）；GetSwitchState 镜像读与排定/提交写并发无撕裂（LC-2 镜像原语两型均过）；GetLanguage 与提交点原子翻转并发一致；LanguageChanged 同步点派发序（先交换后派发断言——订阅者所见 epoch ≥ 当前生效代际） |
| 性能 | 1000 次连续切换 ≤0.5ms/次 + 零泄漏回归；提交耗时分布回归；Zone 单点开销对账 |
| 合规 | **LanguageChanged 全模块唯一发布点断言**（LC-2/LC-3/LC-5/LC-6 零事件发布原语——符号级扫描）；Core Event ABI 零触碰（仅复用既有总线契约发布 POD 值拷贝载荷——v1 冻结面审计）；零 Scene/Renderer/ECS 符号（DEP-R11 + banned_edges）；零 Asset 符号（SetPinned 经 LC-2 面）；零 std::thread（THR-R06）；零文件 IO 符号；MemTag 归属扫描（Tag=Localization） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| LC4-R-1 | 提交点防御断言的 RELEASE 恢复路径（详设 §4.2② "此处仅防御断言"的解释边界）：DEBUG 断言 + RELEASE 恢复（pending 保留不销毁、下帧重试）vs DEBUG 断言 + RELEASE 直通（视为不可达，直接清槽） | A=恢复路径（目标表可能在排定后被热重载/状态翻转边缘窗口影响，恢复保 pending 可收敛）；B=直通（排定期校验已盖，不可达假设下实现最简） | LC-6 Update② 编排、详设 §5 表防御行 | 倾向 A（恢复路径与"排定已在 SetLanguage 拒绝"主校验语义分层清晰，不可达假设不作 RELEASE 硬依赖） |
| LC4-R-2 | 链级缺失跳过计数的字段语义归属（详设 §4.2②/§5 统一用 fallbackHitCount）：复用 fallbackHitCount（当前统一口径）vs LocStats 新增独立 chainGapCount 字段（v1-evolving 只增通道可承接） | A=复用 fallbackHitCount（提交期缺失跳过与查询期回退命中语义同源——级缺失必引发后续查询回退，计数不重复膨胀）；B=独立字段（语义显式，但 LocStats 字段增殖且与 LC-5 查询侧计数存在同因双计风险） | LC-6 QueryLocStats 读面、详设 §2.5 LocStats 字段 | 倾向 A（避免同因双计；B 留档——若压测显示两类事件需分离观测再评估，走 v1-evolving 只增通道） |

**既有工单分流状态对照（guardian 三清单终态口径，本叶不改判、仅对照登记）**：LC-ARB-3=A（提交 [Game] Update② + 延迟一同步点释放）与 LC-ARB-4=①A（LanguageChanged 唯一发布点）在本叶为执行主体已落位（§2/§4/§8），候选否决留档不复活；LC-ARB-1=A / LC-2=C 已决议结项（归档 MODULE-BATCH-ARB11-19.md，2026-11-29）；LC-ARB-5 放行（登记类）；LC-ARB-6/7 文档维护批处理项（本叶零承接面）；LC-ARB-8 扩权出口登记（本叶禁止清单封口伪本地化工具③/语音本地化④关联面）；LC-ARB-9 人工确认待办（本叶零感知）。
