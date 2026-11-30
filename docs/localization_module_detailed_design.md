# Localization 模块详细设计

> 文档版本：v1.2（2026-11-29，R3 批次决议回填）　评审状态：**R2 修订完成**（R1 结论 = 通过，待 guardian R2 复核）
> 上位文档：[01 模块DAG](01_modules_dag.md)（§3.1 权威边 / §4 禁止边 / §5.1 规则 2）· [03 宪法](03_constitution.md)（DEP-R11 / MEM-R01 / THR-R01 / ASSET-R02/R03）· [04 运行时模型](04_memory_thread_gpu.md) · [06 性能红线](06_performance_redlines.md)
> 公共类型引用：Handle/Result/ErrorCode 分段/FrameArena/EventBus/MemTag（[Core](core_module_detailed_design.md)）；Guid/AssetHandle/LoadFlags/LoadState/SetPinned/FailureInfo（[Asset](asset_module_detailed_design.md)）。
> 生成口径说明：本模块为顶层复合模块（非叶子拆分），受人工执行令跳过 outline 阶段直接产出顶层详设；文档结构与 14 项必备内容对齐 [Renderer 详设](renderer_module_detailed_design.md) 模板；同批次先例口径（navigation v2.0 / audio v1.1 等）引用处均先核对放行状态与方向（PF-ARB-lessons 教训②自查口径）。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **通过**（P2×5 + 建议×2） | 2026-11-28 生成（人工执行令跳过 outline 直接出顶层详设，同批次先例 = animation/input/audio/ui/network/profiler/navigation），提交 engine-architecture-guardian 评审；结论 = 通过（意见 P2×5 + 建议×2，无 P1 级；§9 工单 LC-ARB-1~9 随评审提取） |
| R2 | **修订完成**（R1 结论 = 通过） | 2026-11-28 核销 guardian R1 意见 7 项：P2-1 表状态翻转双口径收口（Record.state 唯一写点 = [Game] Update① 轮询 GetLoadState 镜像翻转，与 §4 头注 [Game] 单写面一致；§4.3 删"装配回调"双写点口径）；P2-2 退役宽限窗出清条件修正（删"无活跃视图票据引用"不可判定量条件，统一为时序性出清——提交点不释放、延迟一个同步点即出清，§2.3/§3.1/§3.2/§8 同步）；P2-3 SwitchState/LocStats 多字节结构镜像原子发布可见性机制落名（seqlock 序号校验镜像 / 双缓冲镜像两型，选型落 internal，契约面承诺无撕裂读——对照 audio §2.3 原子发布口径与 Asset §3.1 原子 u8 先例，§2/§2.3/§2.5/§2.7/§3.1 同步）；P2-4 LC-ARB-2 先例引用口径改述（"八候选同批"勘误为"入列后候选集由七项增为八项，NV-ARB-2 七候选基础上顺延"——NV-ARB-2 原文 = 六候选列举 + 自身合计七项，教训②自查）；P2-5 批处理附带项登记（pipeline_status.md 模块清单 localization 行补记 Profiler 观测边 [core, asset] → [core, asset, profiler]，随 LC-ARB-6 同批执行单，不在本文档改）；建-1 GetTextView [Any] 帧界落档（有效期锚定 issuing 时刻帧序号——Worker Job 跨帧边界场景对齐 navigation FindPath 同口径，§2.3/§2.4/§8）；建-2 LC-ARB-7 批处理范围注明 LocTableData 为 CPU-only 资源形态（无 gpuAssembler/显存份额面，引 Asset §2.2 Level/Prefab 序列化数据块同型先例，§7/§9）。LC-ARB-1/2/3/4 维持 waiting-arbitration 口径；模块边界与 DAG 边集（Localization→Core,Asset + Profiler 观测边）零改动；**核销完成前不进拆分派发时点约束**（待 guardian R2 复核通过解除） |
| R2b | **点位修订完成**（guardian R2 复核 = 驳回，仅一处） | 2026-11-28 guardian R2 复核结论 = 驳回，仅一处：**LC-ARB-5 工单分流状态偷换**——理由记录：guardian R1 三清单终态 LC-ARB-5 = **放行（登记类）**（候选 A 最小 {n} 单层替换在职责面内、B 扩权出口由 LC-ARB-8① 登记），本次偷换为 R2 修订残留、非有意改判。执行两点位回退：①§9 表 LC-ARB-5 行状态标由"waiting-arbitration"恢复为 R1 放行口径"**①放行（登记类）**"（行内候选 A/B 登记内容与"默认表述不构成裁决"注记不动）；②§9 工单移交注由"LC-ARB-1/2/3/4/5 维持 waiting-arbitration 登记口径"改为"LC-ARB-1/2/3/4 维持 waiting-arbitration 登记口径；LC-ARB-5 放行（登记类）"，并删除括注中"槽位边界涉职责口径"的 waiting-arbitration 触碰面表述。**其余七项核销（P2-1~P2-5/建-1/建-2）经 R2 复核确认通过**；模块边界与 DAG 边集零改动 |
| R3 | 批次决议回填（module-designer 执行，2026-11-29） | 工单包 ⑪~⑲ 人工决议落定（归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md，宪法升 v1.5：MemTag v1.2 九新 Tag + THR-R06 三增补）：**LC-1=A（维持无边，消费面服务注入承接）、LC-2=C（MemTag=Localization，Core §2.3 v1.2）、LC-3=A（[Game] 帧同步点提交 + 延迟一同步点释放）、LC-4=①A（LanguageChanged 事件）**；正文落定值回填点位 = §1.3 消费边承接注记 / §2 头注与 §2.5 感知机制 / §3.1 content 记账 / §4 头注与 §4.4 / §5 降级表 / §6 预算与压测 / §9 四行状态改写；模块边界、DAG 边集、既有冻结签名零改动（LC-4② 查询线程放宽子项未纳入本批，维持登记随叶子拆分评估） |

---

## 1. 模块定位与边界

### 1.1 单一职责

**本地化文本/资源检索与多语言切换**（01 §2 职责一句话原文口径）：将经 Asset 装载的本地化表（LocTable：键→翻译文本字典 + 可选资源变体映射段）登记为模块实例，对已登记表提供**本地化文本检索**（键查询、回退链逐级回退、最小参数槽位替换）与**本地化资源检索**（规范资源 GUID → 当前语言变体 GUID 映射查询），并提供**运行时多语言热切换**（切换排定 → 帧同步点原子提交 → 语言代际递增 + 变更感知）。Localization 是"**本地化表 → 文本/资源变体查询 → 语言切换**"的纯数据基础服务（L1）：**不理解实体、不理解场景组织、不理解 UI 控件与字体、不做任何呈现**——文本与资源变体查询结果均为值语义输出，到实体/UI/场景的应用归消费方（App/UI/上层适配），DEP-R11 场景/渲染边界见 §1.2。

### 1.2 明确不做什么（边界裁剪）

> 以下禁项中，DEP-R11 相关条目为**宪法字面禁令**（01 §5.1 规则 2 逐字：**"audio、navigation、localization 不能反向依赖 scene/renderer"**；banned_edges 机读条目 `{from: Localization, to: [Scene, Renderer], rule: DEP-R11}`），其余为职责口径禁项，逐条列明防自行实现（扩权出口统一登记 §9 LC-ARB-8）：

- **不查 Scene/不查 ECS/零实体遍历**（DEP-R11 场景数据边界，本模块最硬红线）：全模块**不 include Scene/ECS 头、不查询任何场景对象、零实体标识字段**；文本/资源变体查询结果为纯值语义输出，应用到实体/UI/场景由消费方完成；
- **不做字体渲染与文本排版**：字形光栅化、图集生成、文本整形（shaping）、双向文本（Bidi）布局、换行断行归离线导入器/UI 消费面（UI 详设同口径：字体渲染引擎不做）——本模块只产出 UTF-8 字节串；
- **不做翻译工作流与导入导出管线业务**：翻译源管理、CSV/PO/JSON 翻译文件导入导出、翻译状态跟踪、译员协作元数据均归工具链（assetc/tools 面）；本模块**零文件 IO**（依赖边内无 IO 设施，不虚构设施——PF-ARB-lessons 教训③自查口径）；
- **不做伪本地化自动化测试工具**（伪本地化字符转换/膨胀模拟 = 工具链可选能力，扩权登记 LC-ARB-8）；
- **不做语音本地化**（语音资产即音频资源：经资源变体映射输出变体 GUID 后由消费方经 Asset/Audio 链路播放，本模块不加载解码不播放音频）；
- **不做文本格式化引擎**：ICU MessageFormat 类完整方案（复数规则选择器、性别选择器、区域格式化日期/数字）不在 v1 职责；v1 仅提供**最小 `{n}` 单层参数槽位替换**原语（§2.4；复数/选择器扩展 = 职责扩权项，LC-ARB-5/LC-ARB-8）；
- **不做通用键值存储/配置系统**（本地化表 ≠ 通用 config：键域限定为本地化文本键与资源变体映射；引擎/游戏配置归上层配置面）；
- **零渲染调用**（DEP-R11；本地化调试可视化归上层经其自有通道）；
- **不做运行时键集动态编辑/表内容热改写**（表内容发布后只读不可变，§3.2 不可变性契约；表热更新走 Asset ASSET-R05 资产级热重载通道，本模块经句柄代际感知替换）。

### 1.3 依赖上下（对照 DAG）

- **本模块依赖**（DAG 权威边，禁止增删，01 §3.1）：**Core、Asset**（`Localization → [Core, Asset]`）；另有**显式允许观测边** `Localization → Profiler`（低侵入打点——已按 NW-ARB-9 教训执行**三处权威源实证**（2026-11-28）：01 §3.1 业务→Profiler 12 条边清单已含 `Localization→Profiler` 行 / global_deps.md `localization: [core, asset, profiler]` / engine_rules.yaml `dag_edges` `{from: Localization, to: [Core, Asset, Profiler]}` 行，**三处在位**，无需登记回填工单）；
- **允许依赖本模块**：**当前无已登记模块**（NW-ARB-9 教训执行口径，见下方专项说明）；
- **禁止的跨模块调用（无边即禁全集）**：Localization 调用 Scene/Renderer/ECS/RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor（均无登记边，DEP-R01 未登记即违规）；其中 **Scene/Renderer 为 DEP-R11 宪法字面禁令加重项**（banned_edges 机读条目，见 §1.2 头注）；Core/Asset/Profiler 不得感知 Localization（下层禁反向，DEP-R02）；
- **上行消费边专项说明（NW-ARB-9 先例教训执行）**：已按"三处权威源实证"要求核实（2026-11-28）——01 §3.1 App 行 / global_deps.md `app` 行 / engine_rules.yaml `dag_edges` App 行**均未包含 Localization**；UI/Editor 等其他疑似消费方行同样均未包含（逐一核对）。即**上行消费边当前未登记**，本详设**不声称"已在 DAG"**。疑似消费面（App 装配/查询、UI 文本消费）的承接路径按 **G-ARB-20261128-1 工单①推荐结论（对标放行·留档，引用状态已核对 = 推荐非已决议）**：**服务接口注入为主通道**（App/装配层启动时把抽象接口指针交给装配系统）；若最终仍需静态直调边，须人工确认后三处权威源同步回填（§9 LC-ARB-1，执行前置 = 人工一句话确认，NV-ARB-1 同构口径）。**回填生效前，本文档 §1.3 允许依赖表不列入 App/UI/Editor，不构成未登记边**。**R3 决议落定注记（2026-11-29，归档 MODULE-BATCH-ARB11-19）：LC-1 已决议 = 方案 A——上行消费边维持未登记口径（本段三处权威源实证结论即终态），App/UI/Editor 疑似消费面承接 = 服务接口注入为落定主通道，LC-ARB-1 工单结项，不再提请边登记**；
- **消费通道**：无 ECS 数据拉取通道（无 ECS 边）；无依赖边模块间通信仅限三通道（API-R05：数据拉取/事件总线/服务注入）——本模块对外仅**服务注入 + Core 事件总线单向发布**两形态；
- **装配路径**：启动期经服务注入承接（G-ARB-20261128-1 推荐方案 B 复用，最终效力待人工确认 = LC-ARB-9，同 NV-ARB-5 文档维护口径），生命周期与主循环全程绑定。

---

## 2. 对外 API 契约

> **线程标注总则**（THR-R01，逐签名标注）：模块生命周期/表生命周期/语言切换排定与取消/格式化查询 **[Game]**；零拷贝视图查询/资源变体映射查询/统计与切换状态查询 **[Any]**（只读不可变数据面，§3.2 不可变性契约）；切换**提交** = [Game]（帧同步点内，§4.2——04 §2.2 流水线口径内的合法段位，不触碰线程角色定义面；专职切换线程候选 = LC-ARB-3——**已决议 = 方案 A（2026-11-29，归档 MODULE-BATCH-ARB11-19），候选 B 专职切换线程否决留档**）。跨线程调用未标注接口需走消息队列（THR-R01）。
> **ABI 档位**：LanguageTag/LocText/LocTextView/LocArg POD 布局、LocTableHandle 语义、切换提交点语义、视图生命周期契约、查询/切换核心签名、0x0012 段编号 **v1-frozen**；LocConfig 字段/回退链模型/LocStats 字段/LanguageChanged 载荷/槽位参数结构 **v1-evolving**（只增不改，API-R03）；哈希表实现/键哈希选型/索引结构/退役窗策略细节/SwitchState 与 LocStats 多字节镜像发布机制选型（seqlock/双缓冲——§2.3/§2.5/§3.1，契约面只承诺可见性性质不锁实现） **internal**。
> **错误码段**：申请 **0x0012** 顺延（衔接 0x0011 Navigation 之后；与 0x000B~0x0011 合并执行单兼容——0x0012 序尾追加不破坏已登记顺序，批处理 = LC-ARB-6）。
> 失败表达统一口径（audio §2.1 先例，引用已核对放行状态）：可失败 API 一律 `Result<T>`——错误码经 Result.code 携带，失败上下文经 MakeErr 走 Log（API-R04 错误不静默）；只读查询无失败路径。
> 签名记法：伪签名（意图级，非实现，零代码——遵循 Core §2 记法约定）。

### 2.1 初始化与配置（v1-frozen 签名 / 配置字段 v1-evolving）

```
type LocConfig {                                    // 字段 v1-evolving（只增）
  LanguageTag defaultLanguage                       // 默认语言（仅登记；激活仍需对应表 Ready）
  u32 maxResidentBytesCap                           // 表内容常驻字节总上限（默认 16MB；超限拒绝登记）
  u32 maxRegisteredTables                           // 并发登记表数上限（默认 32；超限 0x0012_0008）
  span<const FallbackRule> fallbackRules            // 静态回退链登记（tag→有序回退 tag 序列；
                                                    //  v1 静态面，运行时改链 = v1-evolving 候选不预设）
}
type LanguageTag { char code[16] }                  // POD 值语义（BCP-47 风格短标签，如 "zh-CN"/"en"）；
                                                    //  字节精确比较，无归一化（键/标签归一化策略 = 内部
                                                    //  权衡候选，§9 LC-ARB-5 说明段，不自行裁决）
fn Init(LocConfig) -> Result<void>                  // [Game]；装配经服务注入承接（G-ARB-20261128-1
                                                    //  推荐方案 B 复用，最终效力待人工确认 = LC-ARB-9）；
                                                    //  配置非法（cap=0/回退链成环——链环检测失败）→ 失败
                                                    //  不进入服务态；Err = 状态上报，App 裁量退出或降级
                                                    //  运行（模块不自裁，Input §5 口径同构）
fn Update(FrameTime) -> void                        // [Game]；App 主循环每帧驱动（§4.2）：
                                                    //  ① 表装配轮询（**Record.state 镜像唯一写点**：
                                                    //    逐表轮询 Asset GetLoadState → 镜像翻转
                                                    //    Record.state + Ready 点索引预建调度——单口径
                                                    //    P2-1，与 §4 头注 [Game] 单写面一致）；
                                                    //  ② pending 切换提交（同步点内）；
                                                    //  ③ 退役宽限窗清理（时序性出清，§3.1）+ 统计
                                                    //    镜像发布（多字节镜像机制，§2.5/§3.1）；
                                                    //  Update 不做 IO、不等待任何线程（THR-R08）
fn Shutdown() -> void                               // [Game]；THR-R09 本模块段位（§4.4）
```

### 2.2 本地化表生命周期（Asset 单消费通道，v1-frozen 签名）

```
type LocTableHandle = Handle<LocTableInstance>      // 复用 Core 句柄语义（MEM-R04 代际校验；
                                                    //  Owner = Localization 表实例表，[Game] 主控；
                                                    //  代际校验解析结构 = §3.1 LocaleGenerationSlot
                                                    //  同族模块自持原子代际槽）
fn LoadTable(Guid tableGuid, LanguageTag tag) -> Result<LocTableHandle>   // [Game]；
                                                    //  内部 Load<LocTableData>(tableGuid, None) 异步
                                                    //  语义（ASSET-R02：LoadSync 零调用点；重复登记
                                                    //  同 Guid = 返回同一句柄，幂等）；注册期校验
                                                    //  （表头 tag 与入参一致性等，§4.3）；
                                                    //  常驻上限校验（超限 → 0x0012_0006）
fn ReleaseTable(LocTableHandle) -> Result<void>     // [Game]；引用结算 + Unpin。
                                                    //  前置契约：**活动集内主表 / pending 切换目标表 /
                                                    //  退役宽限窗内旧表 → 拒绝，返回 Busy（复用 Core
                                                    //  通用段 0x0001_0008）**——保证切换提交与在途
                                                    //  视图访问窗口内数据驻留（对齐 audio ReleaseClip
                                                    //  Busy 先例，引用已核对放行状态）；
                                                    //  Unregister 后代际递增（§3.1 槽写侧）
表生命周期语义：
  - Loading（Asset 管线中）→ Ready（解码产物注册 + 索引预建完成，§4.3）→ Active（入活动集）
    → Retired（退役宽限窗）→ 释放；
  - 激活期表必须 Pinned（防 LRU 驱逐撕裂，ASSET-R03）——激活提交点 SetPinned(true)，
    退役窗出清后 Unpin；
  - 热重载（ASSET-R05）：句柄不变只换内容版本；查询经代际感知取新内容——切换提交语义
    不受热重载影响（提交点仅翻转活动集指针，§4.2）
```

### 2.3 语言切换（v1-frozen 签名 / 语义）

```
fn SetLanguage(LanguageTag tag) -> Result<void>     // [Game]；O(登记表数)。**排定语义：仅写入
                                                    //  pending 单槽（覆盖式：已有 pending 时新目标
                                                    //  覆盖旧目标），实际生效于下一帧提交点（§4.2）**；
                                                    //  与当前生效语言相同 = 幂等成功（不排定）；
                                                    //  目标 tag 无已登记且 Ready 主表 → 0x0012_0003
                                                    //  （不排队自动等待——调用方监听表 Ready 后重试）
fn GetLanguage() -> LanguageTag                     // [Any]；当前生效语言（提交点原子翻转）
type SwitchState { phase: { Idle, Pending }; LanguageTag pendingTag }   // v1-frozen
fn GetSwitchState() -> SwitchState                  // [Any]；pending 多字节 POD 镜像（[Game] 排定/
                                                    //  提交点发布，THR-R03 可见性契约）——**多字节结构
                                                    //  无法单原子承载，发布形态 = 序号校验镜像（seqlock
                                                    //  型：写侧版本号原子对 + 读侧拷贝后校验重读）或
                                                    //  双缓冲镜像（双槽 + 原子槽指针翻转）二选一，选型
                                                    //  落 internal（§2.7）；契约面承诺 = 单写多读 + 读侧
                                                    //  无撕裂。对照 audio §2.3 原子发布口径（翻转方写、
                                                    //  [Any] 读）与 Asset §3.1 Record.state 原子 u8
                                                    //  标量先例——同族可见性目标（THR-R03 无撕裂读），
                                                    //  标量走单原子、多字节走镜像机制，按结构大小分档；
                                                    //  镜像槽形态落 §3.1**
fn CancelPendingSwitch() -> ErrorCode               // [Game]；仅 Pending 态可取消（pending 单槽
                                                    //  纯清空，零提交开销）；Idle 态调用 = 幂等回执
                                                    //  0x0012_0005 AlreadyFinished（不视为错误告警）
切换提交契约（v1-frozen 语义，硬约束 4 落档核心；提交点与释放策略 = LC-3 已决议 = 方案 A，
2026-11-29，归档 MODULE-BATCH-ARB11-19）：
  - 提交点 = 下一帧 [Game] 同步点（Update 段②，§4.2）：活动集装配（主表 + 回退链逐级
    就绪表；链级缺失 = 跳过 + fallbackMissCount 计数，主表缺失已在排定时拒绝）→
    **活动集指针原子交换 + 语言代际 epoch 递增**（写侧唯一执行点 = LocaleGenerationSlot，
    §3.1）→ 发布 LanguageChanged 事件（§2.5）→ 旧活动集转入退役宽限窗；
  - 在途文本引用处理（string_view 生命周期契约，对照 audio deviceName P2 先例口径）：
    ①拷贝路径输出驻留调用方 FrameArena（帧末失效）——与切换天然无生命周期耦合；
    ②零拷贝视图（§2.4）：string_view 指向表内容缓冲（只读不可变），**有效期 =
    发出帧当帧内有效（帧界锚定 = GetTextView issuing 时刻捕获的帧序号——即调用发出
    时点所在帧，非消费时点所在帧；[Any] Worker Job 跨帧边界场景与 navigation FindPath
    「输出驻留调用方 arena 帧末失效」同口径处理：帧末失效一律按发出时点所在帧计）+
    旧表延迟释放一个同步点**（提交点不释放旧表；至下一次同步点即出清释放——**时序性
    出清，不依赖活跃引用判定**，§3.1）——提交帧内旧视图字节必然有效，无撕裂窗口；
    IsViewCurrent 在提交点后即返回 false；**禁跨切换点缓存视图：LanguageChanged 后必须
    重新查询**（与 Core §2.8 事件载荷本帧末有效契约取严者适用；DEBUG 构建对跨切换点
    使用视图计数告警，RELEASE 契约依赖调用方纪律——审计用例见 §8）
```

### 2.4 文本与资源变体检索（v1-frozen 签名）

```
type TextKey = string_view                          // 值语义借视图（API-R01）；调用帧内有效；
                                                    //  空键/超长键（>256B）→ 0x0012_0004 InvalidKey
type LocText { string_view text }                   // 输出驻留调用方 FrameArena（MEM-R02 帧内
                                                    //  重置语义；帧末失效）
fn GetText(TextKey, FrameArena&) -> Result<LocText>   // [Game]（arena 契约约束，调用点为
                                                    //  游戏逻辑帧内；跨线程自带 arena 调用形态放宽 =
                                                    //  LC-ARB-4② 评估，v1 不预设——对齐 navigation
                                                    //  FindPath arena 口径）；O(哈希查找) + O(文本
                                                    //  长度) 拷贝；回退链逐级查找；
                                                    //  全链未命中 → 0x0012_0001 TextNotFound（§5）
type LocTextView { string_view text; u32 epoch }    // 零拷贝视图票据（epoch = 发出时活动代际；
                                                    //  视图有效期锚定 issuing 时刻帧序号——契约面表述
                                                    //  见 §2.3 契约②；POD 布局 v1-frozen 零改动，
                                                    //  帧序号由本模块查询时点内部捕获用于 DEBUG 审计，
                                                    //  不入契约结构）
fn GetTextView(TextKey) -> Result<LocTextView>      // [Any]；O(哈希查找) 零分配零拷贝；
                                                    //  生命周期契约 = §2.3 切换提交契约②（帧界锚定
                                                    //  issuing 时刻帧序号；禁跨切换点缓存；hot path
                                                    //  供 UI 帧内高频消费——消费方无登记边，承接归
                                                    //  LC-ARB-1 确认范围；LC-1 已决议 = 方案 A，
                                                    //  服务注入承接为落定口径）
fn IsViewCurrent(LocTextView) -> bool               // [Any]；epoch 与 LocaleGenerationSlot 无锁
                                                    //  比对（§3.1）；过期返回 false（字节仍有效至
                                                    //  退役窗出清——契约性旧值，非悬垂）
type LocArg { kind: { I64, F64, Str }; value 联合 } // POD 值语义；Str 为调用帧内 string_view
fn GetTextFormat(TextKey, span<const LocArg>, FrameArena&) -> Result<LocText>   // [Game]；
                                                    //  最小 {n} 单层槽位替换（n ∈ [0,15]）；槽位越界 =
                                                    //  占位符原样保留 + fmtPlaceholderMissCount 计数
                                                    //  （合法降级非 Err——API-R04 不静默经统计面暴露；
                                                    //  参数越界语义 = LC-ARB-5 评估项，默认表述如左）
type LocalizedRef { Guid guid; bool isVariant }     // 资源变体映射查询输出（值语义）
fn QueryLocalizedGuid(Guid canonical) -> Result<LocalizedRef>   // [Any]；O(哈希查找)；
                                                    //  当前语言表映射段命中 → 变体 GUID（isVariant=
                                                    //  true）+ 回退链逐级；未命中 → canonical 原样
                                                    //  返回（isVariant=false，合法领域结果非错误）；
                                                    //  **本模块只输出 GUID，不执行加载**——变体资源
                                                    //  加载由消费方经 Asset 异步链路完成（ASSET-R01/
                                                    //  ASSET-R02：禁止以路径引用资源，GUID 单一引用面）
```

### 2.5 观测与事件 — v1-evolving

```
type LocStats { u32 registeredTables; u64 residentBytes;
                u64 textQueryCount; u64 fallbackHitCount; u64 missCount;
                u64 fmtPlaceholderMissCount; u32 pendingSwitch; u64 switchCount;
                f64 lastSwitchCommitMs }
fn QueryLocStats() -> Result<LocStats>              // [Any]；统计多字节 POD 镜像由 [Game] Update③
                                                    //  发布（单写多读，THR-R03；镜像滞后 ≤1 帧，对照
                                                    //  audio GetVoiceState 镜像滞后口径）——**发布
                                                    //  机制归属落名（P2-3，同 §2.3 GetSwitchState）：
                                                    //  seqlock 序号校验镜像 / 双缓冲镜像二选一，选型
                                                    //  落 internal（§2.7）；契约面承诺 = 读侧无撕裂
                                                    //  （校验失败重读/恒取完整镜像槽；对照 Asset §3.1
                                                    //  Record.state 原子 u8 标量先例——同族可见性目标
                                                    //  按结构大小分档）**
事件：LanguageChanged { oldTag: LanguageTag; newTag: LanguageTag; epoch: u32 }
     经 Core 事件总线单向发布（DEP-R09：发布者不知订阅者；载荷 POD 值拷贝，v1-evolving；
     Event ABI 冻结面零触碰——复用总线既有 ABI 与 RegisterEvent 装配期登记）；
     发布时点 = 切换提交点（[Game]，[Any→Game 投递] 语义在同步点派发，Core §2.8）；
     切换感知机制候选面（事件推送为默认表述 vs 轮询 GetSwitchState 候选）= LC-ARB-4①
     ——**已决议 = ①方案 A（LanguageChanged 事件推送，2026-11-29，归档 MODULE-BATCH-
     ARB11-19；低频事件合规，audio AudioDeviceChanged 放行先例同构落定）；
     ①B 轮询候选不采纳留档**
Profiler 打点面：切换提交 Zone（提交点单点）+ GetTextFormat Zone（采样式，超阈值采样，
  非逐调用）——经 Localization→Profiler 显式允许观测边（三处权威源在位，§1.3）；
  打点宏形态遵从 Profiler 详设守卫口径（裁剪守卫覆盖全部跨模块调用点——PF-ARB-lessons
  教训①自查口径）
```

### 2.6 错误码 0x0012_xxxx Localization 段子表

（InvalidParam/NotFound/OutOfMemory/Busy 等通用错误复用 Core 通用段 0x0001，不经此表）

```
0001 TextNotFound           （回退链穷尽未命中：目标键在主表与全部回退级均缺失——合法领域
                             结果非告警级，LocStats.missCount 联动；与通用段 NotFound
                             （实体/资源缺失语义）三向区分口径见下）
0002 TableNotReady          （查询/激活时目标表未到 Ready：Asset 管线 Loading 中/注册校验中）
0003 LanguageNotAvailable   （SetLanguage 目标 tag 无已登记且 Ready 主表）
0004 InvalidKey             （空键/超长键 >256B 拒绝）
0005 AlreadyFinished        （CancelPendingSwitch 对 Idle 态的取消请求——幂等回执，不告警）
0006 CapacityExceeded       （maxResidentBytesCap 超限拒绝登记）
0007 TableFormatInvalid     （注册期校验违约：键重复/索引段损坏/tag 不一致——区别于通用段
                             CorruptData：通用段表达字节损坏，本条表达格式契约违约）
0008 TableSlotExhausted     （maxRegisteredTables 超限拒绝登记）
三向区分口径（对齐 navigation 0009 PathNotFound 同构先例）：通用段 NotFound = 实体/资源
  缺失语义、0003 = 语言维度的可用性缺失、0001 = 语言可用但键维度拓扑未命中
段登记：0x0012 为 Localization 预留段（衔接 0x0011 Navigation 之后；0x000B~0x0011 本身亦未
  登记，八者同批回填，序 = 0x000B→0x000C→0x000D→0x000E→0x000F→0x0010→0x0011→0x0012）；
  分段权威登记位置 = Core 详设 §2.2 错误码分段登记表（Core §7 是 schemaId 持久化格式登记表，
  与本段无关，勿混引）；批处理范围 = Core §2.2 分段表同批回填 0x000B~0x0012 +
  rules/engine_rules.yaml error_segments 节（动词统一"新建"——UI-ARB-5 勘误口径）=
  **LC-ARB-6 文档维护工单**（非裁决项；与 0x000B~0x0011 合并执行单兼容，0x0012 序尾追加
  不破坏已登记顺序；回填覆盖本段子表 0001~0008 全集）
```

### 2.7 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| LanguageTag/LocText/LocTextView/LocArg/LocalizedRef/SwitchState POD 布局、TextKey 语义、LocTableHandle 语义、Init/Update/Shutdown/LoadTable/ReleaseTable/SetLanguage/GetLanguage/GetSwitchState/CancelPendingSwitch/GetText/GetTextView/IsViewCurrent/GetTextFormat/QueryLocalizedGuid 签名、**切换提交点语义与在途视图生命周期契约（§2.3，含 issuing 时刻帧序号锚定）**、0x0012 段编号（含 0001~0008 全段子表） | **v1-frozen** |
| LocConfig 字段、回退链模型参数面、LocStats 字段、LanguageChanged 载荷、查询 API 新增重载 | v1-evolving（只增不改） |
| 键哈希算法选型、开放寻址哈希表/索引结构、退役窗清理策略实现、表内字节布局访问细节、**SwitchState/LocStats 多字节镜像发布机制实现（seqlock/双缓冲选型——契约面仅承诺可见性性质）** | internal |

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

### 3.1 表实例表与活动集（[Game] 主控）

```
LocStore { HashMap<Guid, TableRecord>; HandleTable<LocTableInstance> }   // Owner=Localization，[Game]
TableRecord {
  state: 原子 u8（LoadState 镜像：Loading/Ready/Failed——**唯一写点 = [Game] Update①
         轮询 Asset GetLoadState 后镜像翻转**（与 §4 头注 [Game] 单写面一致，§4.2/§4.3
         单口径；LoadTable 登记点仅创建初始态 Loading，非翻转写点）+ [Any] 读取，
         THR-R03 可见性契约）；
  failure: FailureInfo?（Failed 态可查——LoadTable 返回句柄后经此感知 Asset 侧失败原因链，
         发布契约对齐 Asset §3.1：state 翻转 Failed 前完成写入并此后不可变）；
  tag: LanguageTag; guid: Guid;
  content: OwnedBuffer（解码产物只读驻留——发布后零写入，§3.2 不可变性契约；
         MemTag 记账归属 = **Tag=Localization（LC-2 已决议 = 方案 C，2026-11-29，
         归档 MODULE-BATCH-ARB11-19；MemTag 权威定义 = Core §2.3 v1.2 二十值枚举）**）；
  index: 开放寻址哈希表（Ready 点预建：键哈希 → content 内偏移；装载因子 ≤0.7 上限，
         超限 = 注册拒绝 0x0012_0007/0006 分派；预建一次性完成，切换提交零重建）；
  resMap: 资源变体映射段（可选：canonical Guid → variant Guid 有序映射）
}
ActiveLocale {
  epoch: 原子 u32——模块自持「原子代际槽」**LocaleGenerationSlot**（HandleTable 槽内嵌
         原子 epoch 计数槽——单写多读原子槽形态），对齐 navigation NavGenerationSlot
         同族先例（Asset GetLoadState [Any] + Record.state 原子 u8 同族形态；
         **该槽为模块自持结构，非既成 Core 设施**——PF-ARB-lessons 教训③自查口径：
         Core Handle 语义仅契约级复用 MEM-R04，代际解析结构自持落名）；
         写侧 = [Game] 唯一执行点（切换提交点递增）；读侧 = [Any] IsViewCurrent 经
         句柄/票据携带 epoch 与槽内 epoch 比对无锁校验（原子槽单写多读，并发安全无需锁面）；
  primary: TableRef?; chain: TableRef[]（提交点按回退链装配，仅含就绪级）；
  pending: { tag: LanguageTag }?（单槽，覆盖语义——排定/取消/提交三态的唯一承载面）
}
SwitchMirror / StatsMirror（[Any] 读面镜像槽——多字节 POD 发布形态落名，P2-3）：
  SwitchState 镜像（[Game] 排定/提交点写）与 LocStats 镜像（[Game] Update③ 写）均为
  多字节 POD 结构，无法单原子承载——发布机制 = **seqlock 序号校验镜像（写侧版本号原子对
  + 读侧拷贝后校验重读）或双缓冲镜像（双槽 + 原子槽指针翻转，读侧恒取完整槽）**二选一，
  选型落 internal（§2.7）；契约面承诺 = THR-R03 单写多读 + 读侧无撕裂（对照 audio §2.3
  GetVoiceState 原子发布口径与 Asset §3.1 Record.state 原子 u8 标量先例——同族可见性
  目标，标量走单原子、多字节走镜像机制，按结构大小分档）
DeferredReleaseList（退役宽限窗：切换提交后旧活动集表进入；出清条件 = **时序性出清：
  延迟一个同步点即出清（提交点不释放）——不判定"活跃视图票据引用"（该量在 [Any] 读面
  不可判定，不作为出清条件；在途视图安全性由视图有效期契约（仅 issuing 帧内有效，
  §2.3 契约②）+ 提交帧内旧表驻留保证）**；出清执行 = [Game] Update③；出清后 Unpin +
  content 释放 + 代际递增）
```

- **所有权**：TableRecord 归表实例表；content/index/resMap 归 Record；ActiveLocale 与 pending 单槽归 LocStore；无 GPU 资源（本模块无 RAHI 边，纯 CPU 数据，不入 Asset 显存账本）；常驻字节记账本模块自持，受 maxResidentBytesCap 硬顶（2.6/0006）；
- **生命周期**：Loading → Ready（索引预建）→ Active（入活动集，Pinned）→ Retired（宽限窗）→ 释放（Unpin + content 释放）；
- **禁止持有**：Entity/组件/场景对象引用的任何形态（§1.2 最硬红线——数据模型层面即不存在实体标识字段）；跨帧缓存 GetText 输出（arena 帧末失效）；**跨切换点缓存 LocTextView**（§2.3 契约②——对照 audio deviceName 禁跨 Query 缓存先例）；content/index 内部指针逃出 Record 边界（外部一律经 LocTableHandle/视图票据代际校验访问）；Asset Record 内部指针/cpuBlob 指针（Asset §3.1 禁持条款适用，只允许 Guid/LocTableHandle）；
- 帧内临时（TextKey/LocArg 构造等）走调用方 FrameArena（MEM-R02）；查询路径稳态零堆分配（MEM-R05，§6）。

### 3.2 不可变性契约与延迟释放

- **不可变性契约（查询并发安全的结构性基础）**：表 content 在 Ready 发布点后**只读零写入**（表内容热改写不在 v1 职责，§1.2；内容更新走 Asset ASSET-R05 资产级热重载——句柄不变内容版本替换，查询侧经代际感知）——查询侧对 content/index/resMap 全部为只读访问，表间互不影响，**查询路径无锁**；
- **延迟释放窗（切换与查询竞态的结构性消解）**：切换提交点仅翻转活动集指针 + epoch 递增，旧表进入 DeferredReleaseList **延迟一个同步点即出清释放（时序性出清，无引用判定条件，§3.1）**——提交帧内旧视图字节必然有效（§2.3 契约②）；竞态三方（[Any] 视图查询 × [Game] 提交 × [Game] Release 拒绝守卫）均经代际槽 + Busy 前置结构性收敛，无锁面、无悬垂窗口；
- pending 单槽为覆盖语义（重复 SetLanguage 覆盖旧目标），CancelPendingSwitch 为单槽纯清空——零提交开销路径与 navigation Queued 态纯出队同构。

---

## 4. 关键流程时序

> **线程归属总说明**：①表登记/切换排定/取消/表状态镜像翻转（Record.state 唯一写点 = Update① 轮询翻转）= [Game]（单写面）；②查询 = [Any] 只读（GetText 因 arena 契约默认 [Game]，§2.4）；③切换**提交** = [Game] 帧同步点内（04 §2.2 口径内合法段位，零自有线程——不自行 std::thread，THR-R06；专职切换线程候选 = LC-ARB-3——**已决议 = 方案 A，2026-11-29，候选 B 否决留档**）；④表加载 IO 全归 Asset IO 线程（本模块零文件 IO，§7）。

### 4.1 初始化

```
App（装配，服务注入通道 = G-ARB-20261128-1 推荐方案 B，最终效力 LC-ARB-9；LC-1 已决议 = 方案 A，
服务注入为落定主通道，2026-11-29，归档 MODULE-BATCH-ARB11-19）
→ Localization::Init(LocConfig)
  ├─ 配置校验（回退链环检测：链成环 → Result 失败，不进入服务态）
  ├─ 表实例表/句柄表/活动集/pending 单槽/退役宽限窗一次性预分配（稳态零堆分配，MEM-R05）
  ├─ defaultLanguage 登记（仅登记，激活仍需对应表 Ready——不虚构"默认表自动加载"）
  └─ 返回 Result<void>；预算 <50ms；零外部资源加载（表全部经 LoadTable 注册路径进入）
```

### 4.2 每帧更新

```
[Game] Update(FrameTime)（App 主循环驱动，帧 N 逻辑段）：
  ① 表装配轮询（Record.state 镜像唯一写点）：逐表轮询 Asset GetLoadState（Asset 侧
    状态机翻转，本模块零写 Asset 面）→ 镜像翻转 Record.state（Loading/Ready/Failed）；
    Failed 态原因链落 Record.failure（[Any] 可查）；Ready 态调度索引预建 + 注册期校验
    （一次性，O(键数)，§6/§4.3）；
  ② pending 切换提交（同步点内，切换契约核心，§2.3）：pending 存在 → 目标主表就绪校验
    （缺失 = 排定已在 SetLanguage 拒绝，此处仅防御断言）→ 活动集装配（主表 + 回退链
    逐级就绪表；链级缺失跳过 + fallbackHitCount 计数）→ LocaleGenerationSlot epoch
    递增 + 活动集指针原子交换 → 旧活动集入退役宽限窗 → LanguageChanged 事件入队
    （同步点派发）→ lastSwitchCommitMs 更新；
  ③ 退役宽限窗清理（时序性出清：提交点不释放、延迟一个同步点即出清，§3.1）+ 统计镜像
    发布（多字节镜像机制 §2.5/§3.1，QueryLocStats 读面）。
每帧固定开销预算：≤10µs（轮询 O(登记表数) + 提交/清理摊还）；无 IO、无等待（THR-R08）。
```

### 4.3 异步流程（表装载与热切换全链）

```
[Game] LoadTable(guid, tag)
  → 注册 TableRecord{Loading}（幂等：同 Guid 返回同一句柄）→ 内部 Load<LocTableData>
  （Asset 异步管线，ASSET-R02；Pinned 与否由激活期 SetPinned 决定，登记期不 Pinned）
[IO 线程] Asset 读包/解码（Tag 记账归 Asset 面）→ Asset 侧状态机翻转 LoadState=Ready
  （Asset 面写入，本模块零写 Asset 面）→ [Game] Update① 轮询 GetLoadState 消费 →
  Record.state 镜像翻转 Ready（**唯一写点 = Update① 轮询镜像翻转——无"装配回调"
  双写点口径，P2-1 收口**）→ 同段调度索引预建 + 注册期校验：解码产物键重复/索引段
  违约/tag 不一致 → Record.state 翻转 Failed + 0x0012_0007 原因落 failure（区别 Asset
  侧 CorruptData/DecodeFailed 归因边界——字节损坏归 Asset，格式契约违约归本模块）
[Game] 上层轮询 GetSwitchState/GetLoadState 面 → Ready 后 SetLanguage(tag)
  → pending 排定 → 下一帧 Update② 提交（§4.2）→ LanguageChanged 事件 → 新语言生效
取消/回退路径：CancelPendingSwitch（Pending 态单槽清空）；pending 目标表被外部 Release
  → ReleaseTable Busy 前置结构性拒绝（§2.2），提交点无悬垂目标；
表热重载（ASSET-R05）：Asset 原子替换内容 + 版本+1 → 本模块经句柄代际感知——索引
  在新内容 Ready 点重建（Record 内一次性，Update① 轮询消费点），查询下一访问起取新内容，
  切换契约不受影响
```

### 4.4 关停（THR-R09 本模块段位）

```
停产帧 → pending 切换丢弃（单槽清空，零提交）→ 已排定未提交路径终止
→ 活动集/登记表逐项 ReleaseTable 等价释放（激活表 Unpin；退役宽限窗直接出清——
  时序性出清的关停特判：关停后无后续同步点，不再延迟，关停即出清）→ content/index
  全部释放
→ 代际槽最终递增（全部句柄失效——旧句柄查询返回失效，无悬垂）
→ 分配器自检配合（MemTag 逐项残留统计，Core §4.3 联动；Tag = Localization——
  LC-2 已决议 2026-11-29，归档 MODULE-BATCH-ARB11-19）
→ 返回
（无 GPU 资源、无 IO 线程、无自有线程、无自有持久化队列排空项——本模块零文件 IO，
  §7；仅有的自持排队面 = pending 单槽 + 退役宽限窗，均已于停产帧首步排空）
```

---

## 5. 异常失败路径与降级

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 表装载失败（Asset 侧：NotFound/CorruptData/DecodeFailed） | Record.state=Failed + FailureInfo 原因链（Asset 错误码透传，不静默——API-R04；翻转经 Update① 轮询镜像唯一写点，§3.1） | LoadTable 句柄可查失败态；上层决策重试/换表；不崩溃 |
| 注册期校验违约（键重复/索引段损坏/tag 不一致） | 0x0012_0007 TableFormatInvalid，注册拒绝（Update① Ready 消费段执行，§4.3） | 拒绝不影响既有实例；归因边界：字节损坏归 Asset、格式契约违约归本模块（§2.6） |
| 表未 Ready 即查询/激活 | 0x0012_0002 TableNotReady | 上层等待 Ready 后重试；无排队自动接续（对齐 audio ClipNotReady 拒绝语义先例） |
| SetLanguage 目标语言无就绪主表 | 0x0012_0003 LanguageNotAvailable | 不排定不等待；上层监听表 Ready 后重试 |
| 键全链未命中（回退链穷尽） | 0x0012_0001 TextNotFound + missCount 计数 | **合法领域结果非告警级**（三向区分口径 §2.6）；上层展示策略归上层 |
| 回退链级缺失（链上某级表未就绪/未登记） | 提交点跳过该级 + fallbackHitCount 计数 | 主表缺失已在排定时拒绝（0003）；级缺失降级不阻断切换 |
| 常驻超限 | 0x0012_0006 CapacityExceeded | 拒绝登记 + 面板告警；上层卸载低优先级表后重试 |
| 登记表数超限 | 0x0012_0008 TableSlotExhausted | 同上 |
| 活动表/pending 表被 Release | Busy（Core 通用段 0x0001_0008）前置拒绝 | 切换提交与视图访问窗口内数据驻留结构性保证（§3.2） |
| CancelPendingSwitch 无 pending | 0x0012_0005 幂等回执 | 不告警（终态幂等语义，对齐 navigation 0005/audio Stop 幂等先例） |
| 槽位参数越界（GetTextFormat） | 占位符原样保留 + fmtPlaceholderMissCount 计数 | 合法降级非 Err；统计面暴露（API-R04 不静默） |
| 过期视图使用（跨切换点） | IsViewCurrent=false；DEBUG 计数告警；RELEASE 字节仍有效（退役窗内）但内容为旧值——契约依赖调用方纪律 | 延迟释放窗结构性消灭悬垂（§3.2）；审计用例 §8 |
| 稳态堆分配 >0（查询路径） | MemTag 面板定位（Tag = Localization，LC-2 已决议 2026-11-29，归档 MODULE-BATCH-ARB11-19） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现查询路径零分配 |
| 关停期 pending 未提交 / 退役窗未出清 | 停产帧首步清空/特判出清（§4.4） | 关停不阻塞（THR-R08/R09）；无残留缓冲 |

---

## 6. 性能预算与约束

| 项 | 预算 | 依据 |
|---|---|---|
| GetTextView | ≤200ns @万键表（O(1) 哈希，零分配零拷贝） | PERF-R02 Game 线程 8ms 预算内单次占比 ≤0.0025%；UI 高频路径主形态 |
| GetText 拷贝 | ≤1µs（哈希 + ≤256B 文本 arena 拷贝） | — |
| GetTextFormat | ≤2µs（≤4 参数槽位替换） | — |
| QueryLocalizedGuid | ≤100ns（映射段哈希） | — |
| 索引预建（Ready 点） | ≤5ms @10 万键表（一次性；分帧预建候选 = internal 优化面，契约不变） | 装配期执行，不计入帧预算 |
| 切换提交 | ≤0.5ms（活动集装配 + 指针交换 + epoch 递增；零索引重建） | 提交点单帧段位预算；连续切换压测见下 |
| Update 每帧固定开销 | ≤10µs（轮询 + 镜像发布 + 宽限窗清理摊还） | PERF-R02 8ms 预算的 ≤0.125% |
| 常驻 | ≤maxResidentBytesCap（默认 16MB，超限拒绝登记） | Tag = Localization（LC-2 已决议 2026-11-29，归档 MODULE-BATCH-ARB11-19） |
| 查询路径堆分配 | 稳态 0（输出驻留调用方 arena / 零拷贝视图；MEM-R05） | MEM-R05 |
| Profiler 打点开销 | ≤100ns/Zone（对齐 06 §3 与 Profiler §6 口径）；查询打点采样式非逐调用 | Localization→Profiler 显式观测边 |

**热点函数**：键哈希求值（TextKey 入口）、开放寻址哈希查找、arena 文本拷贝、IsViewCurrent epoch 比对。**性能风险点**：①键哈希碰撞链退化（开放寻址 + 装载因子 0.7 上限，超限注册拒绝 + 告警；扩容预建于 Ready 期一次性完成）；②高频 UI 零拷贝视图跨切换点缓存误用（DEBUG 审计计数 + §2.3 契约明文；UI 消费承接归 LC-ARB-1）；③超大表（10 万键级）索引预建 spike（分帧预建候选，internal）。

**压测验收**（进入回归基准，与 06 §3 机制联动）：万键表 ×100 万次/秒 GetTextView 中位 ≤200ns；1000 次连续语言切换零泄漏零残留且每次提交 ≤0.5ms；并发查询 × 切换 × Release 三方 TSAN 干净；30 分钟长跑零泄漏 + 查询路径稳态零堆分配（MemTag 速率表，Tag = Localization）。

---

## 7. 序列化/持久化规则

- **本地化表持久化归 Asset 持久化面（双登记口径，对齐 AU-ARB-3 "形态+子格式双登记" 与 navigation NV-ARB-8 先例，引用均已核对放行状态）**：
  ①**Asset 详设 §2.2 资源形态登记**：新增 **LocTableData 资源类型/形态行 + RegisterResourceType 面**（形态登记与子格式登记分离成对，缺一不可）；**LocTableData 登记 = CPU-only 序列化数据块资源形态（无 gpuAssembler/无显存份额面——本模块无 RAHI 边，纯 CPU 数据不入 Asset 显存账本，§3.1；同型先例 = Asset §2.2 资源形态约定「Level/Prefab → 序列化数据块」行，引用已核对）**；
  ②**Asset 详设 §7 子格式登记表**：新增 **.kloc** 子格式行（本地化表 blob：版本头 + 语言 tag + 键集（字节精确，无归一化）+ UTF-8 文本块 + 键哈希索引段 + 可选资源变体映射段）——**编号 = 下一可用顺延号，具体编号以 Asset §7 批处理落账分配为准（登记序收口规则：子格式编号分配权 = Asset §7 落账时点，登记序在先者优先——Audio AU-ARB-3 已按登记序主张 0x0002_0005，navigation 已按顺延勘误登记，本模块再顺延；本文档不预设具体编号、不裁决归属）**；
  ③**迁移器归属随 Asset 面**（A-ARB-5 方案 B 先例：字段只增不改位宽、废弃字段保留编号、主版本升级 = 迁移器链）；
  登记回填 = **LC-ARB-7 文档维护工单**（非裁决项，交 Asset 侧批处理，批处理范围全量清单见 §9 LC-ARB-7）；
- **运行时加载**：本模块经 LoadTable 内部 Load\<LocTableData\>（ASSET-R02 异步语义；**LoadSync 零调用点**；LocTableData 资源类型即上条①的形态登记对齐面——CPU-only 序列化数据块形态，解码产物即本模块 §3.1 content 驻留源）→ Ready 后注册；版本迁移遵守 **Core §7 统一迁移器规则**（迁移器归属 Asset 面）；
- **文本编码**：表内字节即 UTF-8 单一编码（无运行时转码面；MEM-R08——非 trivially-copyable 文本块经 Asset 显式序列化器落账，本模块只消费解码产物字节块）；
- **键匹配**：字节精确匹配（不做大小写折叠/Unicode NFC 归一化——归一化策略 = 内部权衡候选，§9 LC-ARB-5 说明段登记，不自行裁决）；键哈希在子格式内固化为索引段（资产端预计算），运行时仅对 TextKey 入参求哈希一次；
- **本模块零文件 IO**（翻译源导入导出/伪本地化工具面归工具链，§1.2；依赖边内无 IO 设施，不虚构设施——PF-ARB-lessons 教训③自查口径）；
- 无 ECS 组件序列化钩子（无 ECS 边）；无 Scene 侧字段登记需求（DEP-R11）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 表登记→Ready→激活→查询全链（单表/回退链两级/三级 golden 对账）；SetLanguage→提交→GetLanguage 翻转 + LanguageChanged 载荷对账；GetText 拷贝路径 arena 驻留与帧末失效；GetTextFormat 槽位替换 golden（含字符串/整数/浮点参数）；QueryLocalizedGuid 命中变体/未命中回退 canonical（isVariant 两分支）；热重载后查询取新内容（ASSET-R05 代际感知） |
| 边界 | 空键/256B 键长钳位拒绝（0004）；同 tag 重复 SetLanguage 幂等；pending 覆盖语义（连续两次 SetLanguage 仅新目标生效）；CancelPendingSwitch 幂等回执（0005）；回退链成环 → Init 失败；链级缺失跳过 + 计数；maxResidentBytesCap/maxRegisteredTables 边界（=1 时第二表拒绝 0006/0008）；epoch 回绕告警（加速模拟，对齐 Core 句柄回绕口径）；退役宽限窗时序性出清断言（提交点后延迟一个同步点即出清——无引用判定条件依赖） |
| 异常 | 装载失败原因链可查（Asset 错误码透传）；注册期键重复/索引段违约 → 0007（与 Asset CorruptData 归因区分断言）；表未就绪查询/激活 → 0002；语言未登记 → 0003；全链未命中 → 0001（与 0003、通用段 NotFound 三向区分断言）；常驻/槽位超限 → 0006/0008；槽位参数越界 → 占位符原样保留 + 计数；活动表 Release → Busy；关停期 pending 丢弃 + 退役窗特判出清零残留 |
| 并发 | [Any] GetTextView 与切换提交竞态 TSAN 干净（LocaleGenerationSlot 单写多读原子槽验证：提交帧内旧视图字节有效 + IsViewCurrent 提交后即 false——§2.3 契约②双断言）；退役窗出清与在途视图竞态（时序性出清验证：出清不判定活跃引用——断言提交帧内旧视图字节有效、出清后旧视图 IsViewCurrent=false 且无悬垂访问路径）；GetTextView issuing 帧界锚定（Worker Job 跨帧边界场景：视图有效期按发出时点捕获帧序号判定，非消费时点帧界——对齐 navigation FindPath「arena 输出帧末失效」同口径）；GetSwitchState/QueryLocStats 多字节镜像发布可见性（seqlock/双缓冲机制下读侧无撕裂 + THR-R03 契约）；CancelPendingSwitch 与提交点竞态（同帧取消 vs 提交序断言）；热重载与在飞查询竞态（代际感知零撕裂） |
| 性能 | §6 压测项进回归基准；查询 Zone 采样与 LocStats 对账；切换提交耗时分布回归 |
| 合规 | **零 Scene/Renderer 符号扫描**：编译单元对 Scene/Renderer/Entity/Transform/组件类符号引用 = 0（DEP-R11 宪法字面禁令 + banned_edges 机读 {from: Localization, to: [Scene, Renderer]}）；**无边即禁显式全集 include 扫描**（ECS/RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor 符号零引用）；**零实体标识字段扫描**（查询输出结构内无 entity/id 引用字段）；LoadSync 零调用点（ASSET-R02 机读核对）；直接 new/delete = 0（MEM-R01）；Core Event ABI 零触碰（仅复用既有总线契约面发布 POD 载荷——v1 冻结面审计）；**零文件 IO 符号**（文件读写原语 = 0——§7 落盘归 Asset/工具链）；Profiler 调用点经裁剪守卫且总数审计（观测边内，PF-ARB-lessons 教训①）；**零虚构 Core 设施扫描**（LocaleGenerationSlot/退役宽限窗均为模块自持，无"经 Core XXX"虚构表述——PF-ARB-lessons 教训③）；**MemTag 全量归属扫描**（模块内分配全量记 Tag=Localization——LC-2 决议落定口径，无"借既有 Tag"表述残留） |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| LC-ARB-1 | 上行消费边登记确认（App 及疑似消费方 UI/Editor）（NW-ARB-9 同构） | 01 §3.1 边清单 / global_deps.md / engine_rules.yaml dag_edges（三处权威源） | ✅ **已决议（2026-11-29，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md）= 方案 A（维持无边，服务注入承接）**：上行消费边维持未登记口径（三处权威源零回填），App/UI/Editor 疑似消费面以服务接口注入承接（G-ARB-20261128-1 推荐方案 B 承载）；§1.3/§4.1 落定注记已同步；LC-ARB-9 装配效力确认随方案 A 承载。原文候选留档：A=维持无边（胜出）vs B=登记静态直调边（不采纳，不再提请） |
| LC-ARB-2 | Localization 内部记账 MemTag 归属 | MemTag v1.1 枚举冻结面（04 §1.1/Core §2.3）/ MEM-R01 | ✅ **已决议（2026-11-29，归档 MODULE-BATCH-ARB11-19.md）= 方案 C（新增 Tag=Localization）**：MemTag 权威定义随 Core §2.3 v1.2 增补 Tag=Localization（同批九新 Tag：Animation/Input/Audio/UI/Network/Profiler/Navigation/Localization/Streaming；ARB-D06 枚举递增流程，R-ARB-6 先例），本模块 content/索引/镜像记账全量记 Tag=Localization（§3.1/§4.4/§5/§6/§8 已同步落定值）。原文候选留档：A=借 Tag=Temp（已被 R-ARB-6+S-ARB-5 否决）/B=借 Tag=Asset（语义失配）/C=新增 Tag（胜出） |
| LC-ARB-3 | 切换提交点线程归属与旧表释放宽限策略 | 04 §2.1 线程角色定义面 / §2.3/§3.2/§4.2 | ✅ **已决议（2026-11-29，归档 MODULE-BATCH-ARB11-19.md）= 方案 A（[Game] 帧同步点提交 + 旧表延迟一个同步点释放）**：提交 = [Game] Update 段②（04 §2.2 口径内合法段位，零触碰线程角色定义面）；旧表释放 = 时序性出清延迟一同步点（§2.3/§3.1/§3.2 契约即终态）；候选 B 专职切换线程否决留档（未来若提请仍须 ARB-D06 修订 04 §2.1 + THR-R06 allowed_dirs 评估） |
| LC-ARB-4 | 切换感知机制与查询线程放宽 | §2.5 / §2.4 / API-R05 | ✅ **已决议（2026-11-29，归档 MODULE-BATCH-ARB11-19.md）= ①方案 A（LanguageChanged 事件推送）**：感知机制 = LanguageChanged 事件经 Core 总线发布（低频事件合规，audio AudioDeviceChanged 放行先例同构落定，§2.5 已同步）；①B 轮询 GetSwitchState 候选不采纳留档；**②查询线程放宽（GetText [Game]→[Any]）未纳入本批决议**——随叶子拆分评估（原②子项维持登记，不随本项结项） |
| LC-ARB-5 | 参数槽位替换原语边界与键归一化策略 | §1.2/§2.4/§7 / 职责口径（01 §2"本地化文本检索"） | **①放行（登记类）**。①槽位边界：A=最小 {n} 单层替换为 v1 职责内（本文默认表述，槽位越界降级为原样保留 + 计数）vs B=复数规则/性别选择器等 ICU 类方案（**职责扩权**，须人工确认后纳入，联动 LC-ARB-8①）；②键归一化：字节精确匹配（默认）vs 大小写折叠/NFC 归一化（实现复杂度与误匹配风险权衡，v1-evolving 候选）——两子项均登记不自行裁决 |
| LC-ARB-6 | 0x0012 错误码段批处理回填 | Core §2.2 错误码分段登记表（分段权威位置）/ rules/engine_rules.yaml error_segments | 文档维护项（非裁决项；AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5/NW-ARB-8/PF-ARB-5/NV-ARB-6 同构）。批处理范围 = Core §2.2 分段表**同批回填 0x000B（animation）/0x000C（input）/0x000D（audio）/0x000E（ui）/0x000F（network）/0x0010（profiler）/0x0011（navigation）/0x0012（localization）**，按 0x000B→…→0x0012 序登记 + engine_rules.yaml **新建 error_segments 节**（动词统一"新建"）；**批处理范围与 0x000B~0x0011 合并执行单兼容**（0x0012 序尾追加不破坏已登记顺序）；回填覆盖 Localization 段子表 0001~0008 全集（§2.6）；**附带项（R2 登记，P2-5）：pipeline_status.md 模块清单 localization 行补记 Profiler 观测边**（依赖 [core, asset] → [core, asset, profiler]——NW-ARB 批处理"模块清单 Profiler 观测边漏记"同构勘误口径；pipeline_status 头注禁改，随本工单同批执行单落账，不在本文档改） |
| LC-ARB-7 | LocTableData 资源形态 + .kloc 子格式登记回填（双登记口径） | Asset 详设 §2.2 资源形态登记表 / Asset 详设 §7 子格式登记表（v1-evolving）/ Core §7 迁移器规则 | 文档维护项（非裁决项），批处理范围全量清单（对齐 AU-ARB-3 "形态+子格式双登记"口径）：**① Asset §2.2 资源形态登记**——新增 LocTableData 资源类型/形态行 + RegisterResourceType 面；**LocTableData 登记 = CPU-only 序列化数据块资源形态（无 gpuAssembler/无显存份额面——本模块无 RAHI 边，纯 CPU 数据不入显存账本，§3.1/§7；同型先例 = Asset §2.2 资源形态约定「Level/Prefab → 序列化数据块」行，引用已核对；建-2 落档）**；**② Asset §7 子格式登记表增行 .kloc**（本地化表 blob：版本头 + 语言 tag + 键集 + UTF-8 文本块 + 键哈希索引段 + 可选资源变体映射段）——**编号 = 下一可用顺延号，具体编号以 Asset §7 批处理落账分配为准（登记序收口规则归档：子格式编号分配权 = Asset §7 落账时点，登记序在先者优先——Audio AU-ARB-3 主张 0x0002_0005 在先、navigation 已顺延勘误，本模块再顺延；本文档不预设具体编号）**；**③ 迁移器归属随 Asset 面**（A-ARB-5 方案 B 先例）。随 Asset 下一版批处理回填 |
| LC-ARB-8 | 职责扩展确认项（防自行实现登记） | 职责口径（01 §2"本地化文本/资源检索与多语言切换"）/ 人工约束 6/8 | 登记**不做**清单的扩权出口（任何实现 = 职责扩权须人工确认，禁止自行实现）：① 复数/性别选择器等 ICU 类格式化方案（联动 LC-ARB-5①）；② 翻译工作流/导入导出管线业务；③ 伪本地化自动化测试工具；④ 语音本地化播放链路；⑤ 字体渲染/文本整形/双向布局；⑥ 通用键值存储/配置系统；⑦ 运行时表内容热改写（当前只读不可变契约的解除，触 §3.2 与查询并发模型重构）。若未来需求出现，走职责边界修订仲裁 |
| LC-ARB-9 | 装配路径最终效力确认 | G-ARB-20261128-1 工单① / API-R05 通道 3 | 文档维护/确认项（非裁决项）：G-ARB-20261128-1 为对标放行·推荐结论留档（**非人工已决议**——引用前按 PF-ARB-lessons 教训②核对放行状态，本文档全文按"推荐复用、最终效力待人工确认"口径引用，无默认采纳表述）；本项仅登记"人工最终确认"待办（LC-1 方案 A 落定后，服务注入为主通道的承载形态已定，本项仅余确认待办） |

> 工单移交：以上工单由 engine-architecture-guardian 收集为权衡工单；**LC-ARB-1/2/3/4 已于 2026-11-29 人工决议（LC-1=A / LC-2=C / LC-3=A / LC-4=①A，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md；宪法升 v1.5：MemTag v1.2 九新 Tag + THR-R06 三增补）并结项**（LC-4② 查询线程放宽子项除外——随叶子拆分另行评估）；**LC-ARB-5 放行（登记类）**；LC-ARB-6/7/9 为文档维护/确认批处理项（均非裁决项）；LC-ARB-8 为扩权出口登记（非当前裁决项）。全部工单不触碰：MemTag 既有枚举值（LC-2 经新增值通道 v1.2 落定，既有 11 值零改动）、Event ABI 冻结面（LanguageChanged 仅复用既有总线契约，载荷值拷贝；LC-4①A 落定不改变该复用口径）、THR-R02 v2（E-ARB-5 已决议面——本模块无 ECS 组件写路径，不复用不外溢其授权口径）、DEP-R08（无第三方依赖引入面）。

---

## 自查记录（生成侧，随文档归档）

- **章节完整性**：§0~§9 十节全有；14 项必备内容逐项落位——§0 评审记录（R1 通过 + R2 核销轮次行 + R2b 点位修订行 + R3 决议回填行）/§1 定位与边界（1.2 明确不做逐条禁项，DEP-R11 字面禁令头注 + 扩权出口 LC-ARB-8）/§2 对外 API 契约（签名级 + 逐签名线程标注 + ABI 档位标注 + §2.7 ABI 总表 + §2.6 错误码段 0x0012 顺延申请含 0001~0008 全段子表）/§3 数据模型与所有权、生命周期、指针引用约束（3.1~3.2，含 LocaleGenerationSlot 模块自持原子代际槽落档 + pending 单槽/退役宽限窗/多字节镜像槽落位）/§4 关键时序（4.1 初始化/4.2 每帧/4.3 异步/4.4 销毁）/§5 异常失败路径与降级（含 0x0012 段直引口径 + 三向区分）/§6 性能预算（预算表 + 热点 + 风险 + 压测）/§7 序列化/持久化规则（LocTable 归 Asset 持久化面 + 双登记口径 + 零文件 IO 显式声明 + .kloc 编号顺延登记序规则 + CPU-only 资源形态注明）/§8 测试清单（正常/边界/异常/并发/性能/合规六类，含合规用例）/§9 遗留待决策点（方案级候选，LC-1/2/3/4 已决议标注）；
- **依赖边与 DAG 一致**：出边仅 Localization→Core/Asset + Localization→Profiler（显式允许观测边，**三处权威源逐一实证在位**：01 §3.1 行 / global_deps.md 行 / yaml dag_edges 行）；无 Scene/Renderer 出边（DEP-R11 宪法字面 + banned_edges 机读）；无新增边（上行消费边三处权威源均未登记已实证，LC-ARB-1 人工确认前置，未自行改边、未声称"已在 DAG"——R2 状态记录；**R3：LC-1 已决议 = 方案 A，边维持未登记即终态，§1.3 落定注记已同步，边集零改动**）；pipeline_status 模块清单 localization 行 Profiler 观测边漏记已随 LC-ARB-6 附带项登记（P2-5，不在本文档改）；
- **冻结面触碰核查**：MemTag v1.1（LC-ARB-2 走新增值通道，不触碰既有枚举——**R3：经 v1.2 新增值通道落定 Tag=Localization，既有 11 值零改动**）、Event ABI（零触碰——LanguageChanged 仅复用既有总线契约面发布 POD 值拷贝载荷；LC-4①A 事件推送落定不改变复用口径）、THR-R02 v2/E-ARB-5（不复用不外溢——本模块无 ECS 组件写路径，§4 头注显式声明）、DEP-R08（零第三方依赖）、LocTextView POD 布局 v1-frozen（建-1 帧序号锚定为契约面表述 + 内部捕获，零字段增改）、Asset/Navigation/audio 各先例引用均已核对放行状态与方向（PF-ARB-lessons 教训②）；
- **PF-ARB-lessons 三条教训自查**：①跨模块调用点（Profiler 打点）已按守卫形态登记并纳入 §8 合规扫描；②先例引用逐一核对放行状态与方向（G-ARB-20261128-1=推荐留档非已决议、A-ARB-5 方案 B=已决议、R-ARB-6+S-ARB-5=已决议否决借 Temp、audio ReleaseClip Busy/AudioDeviceChanged/§2.3 原子发布口径=放行先例、navigation NavGenerationSlot/NV-ARB-1/2/4/5/8=放行同构口径（NV-ARB-2 七候选集以原文核对）、AU-ARB-3=登记序先主张方仅作撞号注记指向不作裁决引用、Asset §3.1 原子 u8/Asset §2.2 Level-Prefab 序列化数据块行=既成契约先例）；③零虚构跨模块设施（本模块零"经 Core XXX"虚构表述——代际解析结构 = 模块自持 LocaleGenerationSlot、退役宽限窗 = 模块自持、零文件 IO、零自有线程，§8 合规表含零虚构设施扫描项）；
- **NW-ARB-9 教训执行**：上行消费边三处权威源实证（均未登记）→ LC-ARB-1 waiting-arbitration 人工确认前置工单（R2 状态记录），未自行回填边集；观测边三处实证在位 → 无回填工单；
- **硬约束 4 落档**：语言热切换一致性机制完整落档（切换时点 = pending 排定 + 下一帧同步点提交，§2.3/§4.2；在途文本引用处理 = 拷贝路径 arena 帧内生命周期 + 零拷贝视图"issuing 帧内有效 + 旧表延迟释放一个同步点 + 禁跨切换点缓存"契约，对照 audio deviceName P2 先例口径）；
- **R2 修订核销自查（2026-11-28）**：P2-1（Record.state 唯一写点收口 [Game] Update① 轮询 GetLoadState 镜像翻转，§4.3 装配回调双写点口径删除，§2.1/§3.1/§4 头注/§5 同步）/P2-2（退役宽限窗时序性出清统一，删"无活跃视图票据引用"不可判定量条件，§2.3/§3.1/§3.2/§4.2/§8 同步）/P2-3（SwitchState/LocStats 多字节镜像发布机制落名 seqlock/双缓冲两型、选型 internal、契约面承诺无撕裂读，§2/§2.3/§2.5/§2.7/§3.1 同步）/P2-4（LC-ARB-2 引述勘误为"七候选基础上顺延增为八项"，与 NV-ARB-2 原文一致）/P2-5（LC-ARB-6 附带项登记 pipeline_status 补记）/建-1（GetTextView issuing 时刻帧序号锚定，§2.3/§2.4/§8 同步，LocTextView POD 零改动）/建-2（LC-ARB-7/§7 注明 LocTableData CPU-only 形态，引 Asset §2.2 Level/Prefab 先例）逐条落点复核无遗漏；LC-ARB-1/2/3/4 waiting-arbitration 口径未动、模块边界与 DAG 边集零改动；
- **R2b 点位修订自查（2026-11-28）**：guardian R2 复核 = 驳回仅一处（LC-ARB-5 工单分流状态偷换；理由 = R1 三清单终态 LC-ARB-5 = 放行（登记类），偷换为 R2 修订残留非有意改判）——两点位回退：①§9 表 LC-ARB-5 行状态标恢复"①放行（登记类）"；②§9 工单移交注分流表述修正；其余七项核销经复核确认通过零改动；模块边界与 DAG 边集零改动；
- **R3 批次决议回填自查（2026-11-29）**：LC-1=A（§1.3/§4.1/§9 落定注记，上行消费边维持未登记即终态）/LC-2=C（§3.1/§4.4/§5/§6/§8/§9 落定 Tag=Localization，Core §2.3 v1.2 对齐）/LC-3=A（§2 头注/§2.3/§4 头注/§9 落定：[Game] 同步点提交 + 延迟一同步点释放，候选 B 否决留档）/LC-4=①A（§2.5/§9 落定 LanguageChanged 事件，零 ABI 触碰口径不变；②查询放宽子项维持登记）；四项决议均标注归档来源 docs/arbitration_records/MODULE-BATCH-ARB11-19.md（2026-11-29）；模块边界、DAG 边集、冻结签名、既有 MemTag 枚举值零改动；无越界改动、无代码；
- **零代码核查**：全文无 C++ 代码/shader/CMake（伪签名为 Core §2 记法约定的意图级描述）；无 MemTag 新值自行写入（v1.2 九新 Tag 由 Core §2.3 权威面登记，本模块仅引用落定值）、无 error_segments 自行回填、无 Asset 登记表自行回填、无 DAG 边自行修改、无具体子格式编号预设。
