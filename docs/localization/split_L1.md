# Localization 模块 · 第一层拆分文档（split_L1）

> 上位文档：[localization_module_detailed_design.md](../localization_module_detailed_design.md) v1.2（R1 通过 + R2/R2b 核销 + R3 批次决议回填：**LC-1=A（无边服务注入）/ LC-2=C（MemTag=Localization）/ LC-3=A（[Game] 帧同步点提交 + 延迟一同步点释放）/ LC-4=①A（LanguageChanged 事件）**，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md）
> 依赖规则权威：[01_modules_dag.md](../01_modules_dag.md) §3.1 + [global_deps.md](../global_deps.md) v1.4（`localization: [core, asset]`；`localization: [core, asset, profiler]` 三处权威源在位 = 显式允许观测边；App/UI/Editor 上行消费边维持未登记 = LC-1 方案 A 终态，疑似消费面经服务接口注入承接）
> 拆分者：module-splitter　状态：**v1.0 待 engine-architecture-guardian 校验**（依赖方向、循环依赖、粒度合理性）
> 约束遵守声明：本文档只做拆分（职责边界 + 禁止清单 + 行数预估），不设计 API 细则、不写时序代码、不写实现代码；层内依赖全部落在父模块 DAG 允许集合内（global_deps v1.4 三边）；DEP-R11 宪法禁边（Scene/Renderer）在全部叶子禁止清单显式封口；零文件 IO、零自有线程、零 ECS/RAHI 边逐叶封口。

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1 —— Localization = "本地化表 → 文本/资源变体查询 → 语言切换"的纯数据基础服务（L1）；不理解实体、不理解场景组织、不理解 UI 控件与字体、不做任何呈现；查询结果均为值语义输出，应用归消费方（LC-1=A 服务注入承接）。
2. **天然断层**：详设内容存在五条低耦合轴线，按"数据/职责"切分（非按 UI/文件位置切分）：
   - **契约轴**（§2 全部签名/类型/错误码段 0x0012 + §2.7 ABI 总表）：POD 布局（LanguageTag/LocText/LocTextView/LocArg/LocalizedRef/SwitchState）、LocConfig 校验规则、LocTableHandle 语义、LocSys 服务接口抽象定义、LanguageChanged 事件载荷定义——层内唯一类型定义点，零算法状态；
   - **实例存储轴**（§3.1 + §2.2）：LocStore / TableRecord / LocaleGenerationSlot 模块自持原子代际槽 / DeferredReleaseList 退役宽限窗 / 常驻字节记账硬顶 / 索引预建执行 / 多字节镜像槽原语（seqlock/双缓冲 internal 选型承载）——单一实例数据 Owner，代际写侧结构所在；
   - **装配轮询轴**（§4.2① + §4.3 + §5 前四行）：Update① 表装配轮询（Record.state 镜像唯一写点）、Ready 点索引预建调度、注册期校验（0007 归因边界）、FailureInfo 落档——纯消费面，不含存储本体与切换逻辑；
   - **切换轴**（§2.3 + §4.2②③ + §3.2）：SetLanguage pending 单槽排定 / Update② 帧同步点提交（活动集装配 + epoch 递增 + 指针原子交换 + 旧活动集入退役窗）/ CancelPendingSwitch / GetLanguage / GetSwitchState 镜像读面——LC-3=A 时序的执行主体，零查询算法、零存储本体；
   - **查询轴**（§2.4 + §5 竞态行 + §6 前四行预算）：GetText 拷贝路径 / GetTextView 零拷贝票据 / IsViewCurrent 代际比对 / GetTextFormat 最小 {n} 槽位替换 / QueryLocalizedGuid 变体映射——对已发布只读不可变数据面（§3.2 契约）的无锁查询，与切换编排零共享可变状态。
   - 另有横切面**模块生命周期与观测**（§4.1 Init / §4.2 Update 总编排 / §4.4 关停 THR-R09 / §2.5 观测 / §8 合规扫描核账点），独立成叶收敛 Init/Update/Shutdown 唯一入口、LocStats 镜像发布、Profiler Zone 登记与服务接口注入挂载点。
3. **工单包⑱决议对拆分的影响**（归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md）：
   - **LC-1=A（无边服务注入）**：不设 App/UI 直调适配子块——LocSys 服务接口抽象定义落位契约叶（LC-1），接口对象构造与注入挂载落位生命周期叶（LC-6）；全层零"App/UI 已登记边"表述；
   - **LC-2=C（MemTag=Localization）**：不设独立记账子块——Tag 落位为模块级约定（见 §2 MemTag 落位段），核账锚点收敛 LC-6 观测面；
   - **LC-3=A（[Game] 帧同步点提交 + 延迟一同步点释放）**：不设专职切换线程子块（候选 B 否决留档）——提交执行落位切换叶（LC-4）的 Update② 段，退役宽限窗时序性出清原语落位存储叶（LC-2），出清调度落位生命周期叶 Update③ 段（LC-6）；全层零 std::thread、零自有线程面；
   - **LC-4=①A（LanguageChanged 事件）**：事件发布面落位切换叶提交点（LC-4），载荷定义落位契约叶（LC-1）；①B 轮询候选不采纳留档关闭（GetSwitchState 保留为 [Any] 状态查询面，非感知主通道）；全层仅此一个事件发布点，Event ABI 冻结面零触碰（复用 Core 总线既有契约）。
4. **LC-ARB-4② 未决议项（GetText 查询线程放宽 [Game]→[Any]）登记随本次叶子拆分评估**：放宽评估面落位查询叶（LC-5，见叶内登记段）；GetTextView/IsViewCurrent/QueryLocalizedGuid 本就 [Any] 不受影响；放宽与否不改变叶边界（仅改 LC-5 叶内线程标注口径），落定后叶内修订、无需重拆。
5. **粒度务实原则**：详设 502 行，含查询/切换/装配/存储四条业务线，预估业务 C++ 总量 ≈1630 行；**6 叶子为合理区间，全部 ≤500 行，无需 split_L2**。查询与切换虽共享只读数据面，但一个无锁只读、一个 [Game] 单写，按读写分治拆开即高内聚低耦合的自然断层，无强耦合强切。

## 2. 子模块总览

| # | 子模块 | 标记 | 预估业务 C++ 行数 | 是否豁免 |
|---|---|---|---|---|
| LC-1 | 契约与错误码基座（loc_contract） | 【叶子，停止拆分进入精细设计】 | ~230 | 否 |
| LC-2 | 表实例存储与代际槽（loc_store） | 【叶子，停止拆分进入精细设计】 | ~330 | 否 |
| LC-3 | 表装配轮询与注册校验（loc_assembly） | 【叶子，停止拆分进入精细设计】 | ~220 | 否 |
| LC-4 | 语言切换排定与帧同步点提交（switch_engine） | 【叶子，停止拆分进入精细设计】 | ~300 | 否 |
| LC-5 | 文本与资源变体检索核心（loc_query） | 【叶子，停止拆分进入精细设计】 | ~320 | 否 |
| LC-6 | 模块生命周期、观测与服务注入挂载（module_lifecycle） | 【叶子，停止拆分进入精细设计】 | ~230 | 否 |

合计 ≈1630 行。**全部叶子 ≤500 行，满足停止条件，无需 split_L2；无拆分豁免项。**

内部依赖关系（Localization 层内，仅允许单向；**记法统一：A→B = A 依赖 B**，箭头指向被依赖方）：

```
契约底座（LC-1 为层内唯一类型定义点，零层内出边）：
LC-1 (契约与错误码基座) ◀── 被以下各叶消费 ──
  LC-2 → LC-1（LocTableHandle 语义/POD 类型/错误码映射）
  LC-3 → LC-1（LoadState 镜像枚举/0007 归因类型）
  LC-4 → LC-1（SwitchState/LanguageChanged 载荷/错误码映射）
  LC-5 → LC-1（LocTextView/LocArg/LocalizedRef 值类型）
  LC-6 → LC-1（LocConfig/LocSys 服务接口抽象定义）

存储底座（LC-2 为唯一数据 Owner 与数据供给缝）：
LC-3 → LC-2（装配轮询面）               # Record.state 镜像翻转 + Ready 点索引预建调度
LC-4 → LC-2（代际槽/退役窗/活动集承载）  # 提交点 epoch 写侧唯一执行点 + 旧表入退役窗
LC-5 → LC-2（代际校验 + 只读视图唯一缝） # 查询唯一数据供给缝
LC-6 → LC-2（关停逐项释放 + 镜像槽原语） # 镜像原语 internal 共享承载面（见落位段）

装配与切换编排（单向，编排不含存储本体）：
LC-3（装配轮询）仅被 LC-6 调用          # Update① 段实现，本叶不感知切换与查询
LC-4（切换提交）仅被 LC-6 调用          # Update② 段实现，本叶不感知查询与装配校验

生命周期编排：
LC-6 → LC-3（Update① 段委派）           # 装配轮询入口
LC-6 → LC-4（Update②③ 段委派 + 关停 pending 丢弃）
LC-6 → LC-5（LocStats 计数面拉取汇集）
```

层内边集 = {LC-2→LC-1, LC-3→LC-1, LC-3→LC-2, LC-4→LC-1, LC-4→LC-2, LC-5→LC-1, LC-5→LC-2, LC-6→LC-1, LC-6→LC-2, LC-6→LC-3, LC-6→LC-4, LC-6→LC-5}——全部单向，无环。**LC-1 为纯契约底座（零层内出边）**；LC-2 为查询/提交/出清唯一数据供给缝；LC-3/LC-4/LC-5 互不感知（仅经 LC-6 帧编排串联与 LC-2 数据缝衔接）。

**MemTag=Localization 落位（LC-2 方案 C，宪法 v1.5 MemTag v1.2 枚举，Core §2.3 权威面）**：模块级约定 = 本模块一切自有分配面记账 **Tag=Localization**，分配点全量清单（核账锚点）：① LC-2 的 content 只读驻留 OwnedBuffer + 开放寻址哈希索引（Ready 点一次性预建，切换提交零重建）+ 表实例表/句柄表/退役窗槽位 Init 预分配 + 常驻字节记账（受 maxResidentBytesCap 硬顶，超限拒绝登记 0x0012_0006）；② LC-4 的 pending 单槽与 SwitchMirror 镜像槽（Init 一次性预分配，稳态零堆分配）；③ LC-6 的 LocStats 镜像槽（Init 预分配）与 Update 段摊还面缓冲（如有）；④ LC-5 查询输出驻留调用方 FrameArena（MEM-R02 帧内重置；**查询路径稳态零堆分配 = MEM-R05，Arena 分配不另记账**）。LC-1/LC-3 设计为零堆分配面（注册校验为纯比对逻辑）。MemTag 合规扫描（详设 §8"MemTag 全量归属扫描"）以"仅 Tag=Localization"在 LC-6 观测面核账；**无"借既有 Tag"表述残留，既有 11 值零改动**。

**语言表双代际切换接缝落位（LC-3=A 方案 A 时序的三点拆解）**：
- **排定（[Game]）**：SetLanguage 仅写 pending 单槽（覆盖式）——落位 LC-4；
- **提交（[Game] Update② 帧同步点内）**：活动集装配（主表 + 回退链逐级就绪表）→ LocaleGenerationSlot epoch 递增（**写侧唯一执行点 = LC-2 持有的模块自持原子代际槽**）→ 活动集指针原子交换 → 旧活动集表入 LC-2 的 DeferredReleaseList → LC-4 发布 LanguageChanged 事件——执行编排落位 LC-4，代际/退役窗承载落位 LC-2；
- **释放（[Game] Update③）**：时序性出清 = **提交点不释放、延迟一个同步点即出清，不判定"活跃视图票据引用"**（该量在 [Any] 读面不可判定，不作为出清条件）——出清原语（Unpin + content 释放 + 代际递增）落位 LC-2，出清调度由 LC-6 Update③ 段驱动；在途视图安全性由视图有效期契约（仅 issuing 帧内有效 + 提交帧内旧表驻留）结构性保证，无锁面、无悬垂窗口。epoch 读侧 = LC-5 IsViewCurrent 经票据携带 epoch 与槽内 epoch 无锁比对。**退役窗出清与在途视图竞态的 TSAN 断言随 LC-2/LC-4/LC-5 三叶测试清单分别落档，接缝契约不因拆分产生第二写点**。

**LanguageChanged 发布面落位（LC-4=①方案 A）**：唯一事件发布点 = **LC-4 切换提交点**（[Game]，[Any→Game 投递] 语义在同步点派发，Core §2.8）；载荷（oldTag/newTag/epoch，POD 值拷贝，v1-evolving）定义落位 LC-1；经 Core 事件总线单向发布（DEP-R09：发布者不知订阅者；Event ABI 冻结面零触碰——仅复用既有总线契约与 RegisterEvent 装配期登记）。**除 LC-4 提交点外，全层任何叶子禁止引入事件发布原语**；①B 轮询候选不采纳留档关闭（GetSwitchState 保留为 [Any] 读面，非感知主通道）。

**LocSys 服务接口注入落位（LC-1=A 方案 A）**：①**抽象接口定义落位 LC-1**（服务接口抽象 = Init/表生命周期/切换/检索消费面的抽象方法面——仅接口形态定义，v1-frozen 签名即其唯一实现锚点，不引入静态依赖边）；②**接口对象构造与挂载落位 LC-6**（Init 成功进入服务态后构造服务接口对象并交付装配系统注入承接——G-ARB-20261128-1 推荐方案 B 承载形态；App/UI/装配层持抽象接口指针调用，Localization 对消费方零反向感知；LC-ARB-9 装配效力确认待办随 LC-1 落位叶登记）；③ LC-2~LC-5 各数据/编排叶对注入机制零感知（纯内部实现面，经 LC-1 接口锚点被服务对象聚合转发）。App/UI/Editor 边维持未登记即终态，全层零静态直调表述。

**.kloc 编解码与资源形态登记注记（LC-ARB-7 关联）**：本模块只消费 Asset 解码产物字节块（LocTableData = CPU-only 序列化数据块资源形态），**子格式 .kloc 编号分配、LocTableData 资源形态行登记、迁移器归属均归 Asset 侧批处理工单（LC-ARB-7，非本层产物）**，本层不预设编号、不自行回填 Asset 登记表；全层零文件 IO。

---

## 3. 叶子明细

### LC-1 契约与错误码基座（loc_contract）

- **单一职责**：模块全部对外 POD 类型（LanguageTag/LocText/LocTextView/LocArg/LocalizedRef/SwitchState）、LocConfig 与入口校验规则、LocTableHandle 语义、错误码 0x0012 段映射、LocSys 服务接口抽象定义、LanguageChanged 事件载荷定义的**层内唯一类型定义点**。
- **职责边界**：
  - 做：POD 类型定义（v1-frozen 布局；查询输出结构无实体标识字段——零实体复制类机制的结构证明点；LocTextView 帧序号锚定为契约面表述 + 内部捕获，POD 布局零字段增改）、LocConfig 字段集（v1-evolving 只增）与 Init 入口配置合法性校验规则（cap=0 拒绝 / 回退链成环检测——链环检测失败不进入服务态）、TextKey 语义（借视图、调用帧内有效、空键/超长键 >256B 拒绝判定原语）、错误码 0x0012_xxxx 0001~0008 全段子表映射与三向区分口径注记（通用错误复用 Core 0x0001 段不经此表）、LocSys 服务接口抽象定义（LC-1=A 落位锚点）、LanguageChanged 载荷定义（v1-evolving，POD 值拷贝）、0x0012 段登记注记（权威位置 Core §2.2 分段登记表，LC-ARB-6 批处理工单承接，本叶不自行回填）；
  - 不做：任何状态存储与翻转（TableRecord/pending 单槽归 LC-2）、任何哈希查找/切换/格式化算法（归 LC-4/LC-5）、实例表/句柄表结构（归 LC-2）、镜像槽原语（归 LC-2）、服务接口对象构造（归 LC-6）。
- **详设章节映射**：§2.1~§2.4 类型/枚举/载荷定义行、§2.6 段子表全表 + 三向区分口径、§2.7 ABI 总表 frozen/evolving 档位标注、§3.1 禁持条款（无实体标识字段的结构约束）、§8 合规类"零实体标识字段扫描"。
- **依赖**：层内零出边（纯契约底座）；模块级 Core（Result/Handle 语义 MEM-R04 契约引用/FrameArena 契约引用）。**Asset/Profiler 符号零引用**。
- **禁止调用清单**：LC-2~LC-6 任何内部符号（被依赖方，禁止反向）；Scene/Renderer/ECS/Entity 一切符号（DEP-R11 宪法字面禁令 + banned_edges 机读 {from: Localization, to: [Scene, Renderer]}）；RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor（无边即禁全集）；文件 IO 原语（零文件 IO）；实体标识字段任何形态；事件发布原语（载荷定义 ≠ 发布，发布点唯一归 LC-4）；ICU MessageFormat 类格式化方案符号（LC-ARB-8① 扩权封口）。
- **预估业务 C++ 行数**：~230（POD 类型 + TextKey 语义 ~80 + LocConfig/回退链校验原语 ~50 + 0x0012 段映射与三向区分注记 ~60 + LocSys 接口抽象 + LanguageChanged 载荷 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### LC-2 表实例存储与代际槽（loc_store）

- **单一职责**：实例数据唯一 Owner——LocStore（HashMap + HandleTable）、TableRecord（state 原子 u8 槽/failure/tag/guid/content/index/resMap）、LocaleGenerationSlot 模块自持原子代际槽（epoch 写侧结构承载，单写多读）、DeferredReleaseList 退役宽限窗、LoadTable 注册入口（幂等句柄）与 ReleaseTable 引用结算（Busy 前置守卫）、索引预建执行、常驻字节记账硬顶、SwitchMirror/StatsMirror 多字节镜像槽原语（seqlock/双缓冲 internal 选型的共享承载面）。
- **职责边界**：
  - 做：实例表/句柄表结构承载（[Game] 主控；句柄代际校验解析结构自持，非虚构 Core 设施——教训③自查）、LoadTable 注册入口（幂等：同 Guid 返回同一句柄；初始态仅创建 Loading，**非 state 翻转写点**；内部 Load 调用点唯一归本叶）、ReleaseTable 结算（活动集主表/pending 目标表/退役窗内旧表 → Busy 前置结构性拒绝；Unregister 后代际递增）、LocaleGenerationSlot（写侧结构 = 本叶唯一持有，写动作由 LC-4 提交点/LC-6 关停触发——**槽结构归 LC-2、递增执行点归调用侧，不产生第二写点**）、索引预建执行（Ready 点一次性完成：键哈希 → content 内偏移；装载因子 ≤0.7 上限，超限注册拒绝分派；切换提交零重建）、DeferredReleaseList（时序性出清原语：出清 = Unpin + content 释放 + 代际递增；**无引用判定条件**）、常驻字节记账与超限拒绝（0006）、镜像槽原语（SwitchState/LocStats 多字节 POD 发布 = seqlock 序号校验镜像或双缓冲镜像二选一，选型落 internal；契约面承诺 = 单写多读 + 读侧无撕裂——LC-4/LC-6 共享消费本原语，不各自实现）、激活期 SetPinned(true)/出清 Unpin 调用点（ASSET-R03 防驱逐撕裂）；
  - 不做：state 镜像翻转轮询与注册期校验（归 LC-3，本叶 Record 仅提供槽位与预建执行面）、pending 单槽排定/提交编排与事件发布（归 LC-4）、任何查询/回退链算法（归 LC-5）、Update①②③ 入口编排与关停编排（归 LC-6）、表内容热改写（§1.2 禁项，内容更新走 ASSET-R05 热重载经句柄代际感知——本叶只承接内容版本替换）。
- **详设章节映射**：§2.2 全部签名、§3.1 全部（LocStore/TableRecord/LocaleGenerationSlot/SwitchMirror·StatsMirror/DeferredReleaseList 落档 + 所有权/生命周期/禁止持有条款）、§3.2 不可变性契约与延迟释放窗、§5 表"装载失败可查/常驻超限/活动表 Release Busy"三行存储侧、§8 用例"幂等登记/Busy 拒绝/代际失效句柄全 API 安全/退役窗时序性出清断言/索引预建一次性"。
- **依赖**：LC-1（LocTableHandle 语义/POD/错误码映射）；模块级 Core（Handle/OwnedBuffer/原子原语/MemTag/FrameArena 契约）；**Asset（Load/SetPinned/Unpin 三个直调点唯一归本叶——加载全归 Asset 异步管线，LoadSync 零调用点 ASSET-R02）**。Profiler 符号零引用。
- **禁止调用清单**：LC-3/LC-4/LC-5/LC-6 内部符号（数据供给缝只出不进：本叶不感知装配校验、切换编排与查询实现）；Scene/Renderer/ECS 一切符号（DEP-R11）；RAHI/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor（无边即禁全集）；文件 IO 原语（解码/落盘全归 Asset 面）；Asset Record 内部指针/cpuBlob 指针（Asset §3.1 禁持条款——只允许 Guid/LocTableHandle）；自行 std::thread（THR-R06）；事件发布原语；表内容写入（content 发布后只读零写入——§3.2 不可变性契约的结构性守卫点）。
- **预估业务 C++ 行数**：~330（LocStore/TableRecord/代际槽 ~110 + LoadTable/ReleaseTable/Busy 守卫 ~70 + 索引预建 ~70 + 退役窗出清原语 ~40 + 镜像槽原语（两型选型实现）~40）。
- **豁免标注**：无（镜像槽原语若精细设计阶段两型实现复杂度超预期，唯一裁剪方向 = 镜像原语独立成叶经 split_L2，届时再评估，非本层决策）。
- **标记**：【叶子，停止拆分进入精细设计】

### LC-3 表装配轮询与注册校验（loc_assembly）

- **单一职责**：Update① 表装配轮询消费面——逐表轮询 Asset GetLoadState、**Record.state 镜像唯一写点**（Loading/Ready/Failed 翻转）、Failed 态 FailureInfo 原因链落档、Ready 点调度 LC-2 索引预建 + 注册期校验（键重复/索引段损坏/tag 不一致 → 0007 注册拒绝）。
- **职责边界**：
  - 做：逐表 GetLoadState 轮询与镜像翻转（**唯一写点口径——LoadTable 登记点不翻转、无"装配回调"双写点，P2-1 单口径**；Asset 侧状态机翻转、本模块零写 Asset 面）、FailureInfo 原因链落档（[Any] 可查；Asset 错误码透传不静默 API-R04）、Ready 态调度索引预建（调 LC-2 预建执行面）+ 注册期校验（0007 TableFormatInvalid——归因边界：字节损坏归 Asset 通用段、格式契约违约归本叶）、注册拒绝不影响既有实例、装配轮询 Zone 打点调用点（经观测边，宏形态遵从 Profiler 守卫口径——打点调用点在本叶包裹，LC-2 纯数据面零观测污染）；
  - 不做：LoadTable/ReleaseTable 入口（归 LC-2）、pending 排定与提交（归 LC-4）、索引预建算法本体（归 LC-2，本叶仅调度）、查询符号零触碰（归 LC-5）、Update 入口编排（归 LC-6）、Asset 登记表回填（LC-ARB-7 工单）。
- **详设章节映射**：§4.2① 全段、§4.3 "[Game] Update① 轮询 GetLoadState 消费 → 镜像翻转 → 索引预建 + 注册期校验"段与热重载 Ready 点重建行、§5 表前两行（装载失败透传/注册期校验违约）、§6 索引预建预算行与风险点③（超大表预建 spike——分帧预建候选 internal）、§8 用例"装载失败原因链可查/0007 与 Asset CorruptData 归因区分断言/热重载后查询取新内容"。
- **依赖**：LC-1（LoadState 镜像枚举/0007 归因类型）、LC-2（Record 槽位 + 索引预建执行面唯一缝）；模块级 Core（原子原语）；**Asset（GetLoadState 轮询直调点唯一归本叶）**；Profiler（装配轮询 Zone——经显式允许观测边，**Profiler 符号仅 LC-3/LC-6 两叶出现**）。
- **禁止调用清单**：LC-4/LC-5/LC-6 内部符号（装配与切换/查询互不感知）；LC-2 私有内部结构裸指针（仅经槽位/预建面约定交接）；Scene/Renderer/ECS 一切符号（DEP-R11）；RAHI/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor（无边即禁全集）；Load/LoadSync 直调（加载入口归 LC-2，本叶只轮询状态）；文件 IO 原语；自行 std::thread；事件发布原语；表内容热改写。
- **预估业务 C++ 行数**：~220（轮询与镜像翻转 ~70 + FailureInfo 落档 ~30 + Ready 调度与注册校验 ~80 + 归因分派与 Zone 调用点 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### LC-4 语言切换排定与帧同步点提交（switch_engine）

- **单一职责**：语言切换全编排面（LC-3=A 执行主体）——SetLanguage pending 单槽排定（覆盖式）、Update② 帧同步点提交（活动集装配 + epoch 递增触发 + 指针原子交换 + 旧表入退役窗 + **LanguageChanged 唯一发布点**）、CancelPendingSwitch 单槽纯清空、GetLanguage/GetSwitchState 镜像读面、lastSwitchCommitMs 更新。
- **职责边界**：
  - 做：SetLanguage 排定（同 tag 幂等成功不排定；目标 tag 无已登记且 Ready 主表 → 0003 不排队不等待）、pending 单槽覆盖语义与三态（Idle/Pending）承载、CancelPendingSwitch（Pending 态纯清空零提交开销；Idle 态幂等回执 0005 不告警）、Update② 提交执行（[Game] 同步点内：目标主表就绪防御断言 → 活动集装配（主表 + 回退链逐级就绪表；链级缺失跳过 + fallbackHitCount 计数）→ **调 LC-2 LocaleGenerationSlot epoch 递增**（写侧触发唯一执行点）→ 活动集指针原子交换 → 旧活动集表入 LC-2 退役窗 → LanguageChanged 事件入队发布（同步点派发，Core 总线单向，DEP-R09）→ lastSwitchCommitMs 更新）、GetLanguage（提交点原子翻转读面）、GetSwitchState（[Any] 多字节 POD 镜像读——消费 LC-2 镜像槽原语，THR-R03 无撕裂契约）、提交段 Zone 打点调用点（提交点单点，经观测边）、提交预算承载（≤0.5ms，零索引重建）；
  - 不做：代际槽/退役窗/镜像槽结构本体（归 LC-2，本叶仅触发写侧与消费原语）、state 装配轮询与注册校验（归 LC-3）、任何查询/回退链算法（归 LC-5）、退役窗出清调度（Update③ 归 LC-6 编排 + LC-2 原语）、Update 入口编排与关停 pending 丢弃决策（归 LC-6）、专职切换线程（LC-3=A 候选 B 否决留档——零自有线程面）、切换感知轮询通道（LC-4=①B 不采纳留档）。
- **详设章节映射**：§2.3 全部签名与切换提交契约（v1-frozen 语义）、§4.2②③ 切换相关段、§4.3 "SetLanguage → pending 排定 → 提交 → LanguageChanged"段与取消/回退路径、§3.2 pending 单槽覆盖/清空语义、§5 表"0003/链级缺失跳过/Cancel 幂等/活动表 Release Busy 提交点无悬垂"四行切换侧、§6 切换提交预算行与压测"1000 次连续切换零泄漏"、§8 用例"SetLanguage→提交→GetLanguage 翻转 + 载荷对账/pending 覆盖语义/Cancel 幂等/链级缺失跳过计数/CancelPendingSwitch 与提交点竞态"。
- **依赖**：LC-1（SwitchState/LanguageChanged 载荷/错误码映射）、LC-2（代际槽写侧触发 + 退役窗入队 + 活动集承载 + 镜像槽原语唯一缝）；模块级 Core（事件总线契约面发布、原子原语）；Profiler（提交 Zone 调用点——经显式允许观测边）。
- **禁止调用清单**：LC-3/LC-5 内部符号（切换与装配校验/查询互不感知）；LC-2 私有内部结构裸指针（仅经代际/退役窗/镜像原语约定交接）；Scene/Renderer/ECS 一切符号（DEP-R11——零被调度 System 面）；RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor（无边即禁全集）；Asset 直调（SetPinned 提交点调用经 LC-2 面，本叶零 Asset 符号）；文件 IO 原语；自行 std::thread（THR-R06——LC-3=A 落定，[Game] 同步点内零自有线程）；Core Event ABI 写面（仅复用既有总线契约发布 POD 值拷贝载荷——冻结面零触碰）；除提交点外的任何第二事件发布点。
- **预估业务 C++ 行数**：~300（SetLanguage/Cancel/pending 单槽 ~80 + Update② 提交编排（装配+交换+退役入队+事件发布）~110 + GetLanguage/GetSwitchState 读面 ~50 + 计数与 Zone 调用点 ~60）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### LC-5 文本与资源变体检索核心（loc_query）

- **单一职责**：对已发布只读不可变数据面（§3.2 契约）的无锁查询面——GetText 拷贝路径（arena 驻留）、GetTextView 零拷贝票据、IsViewCurrent 代际比对、GetTextFormat 最小 {n} 单层槽位替换、QueryLocalizedGuid 变体映射、回退链逐级查找、miss/fallbackHit/fmtPlaceholderMiss 计数联动。
- **职责边界**：
  - 做：GetText（哈希查找 + ≤256B arena 拷贝；回退链逐级；全链未命中 → 0001 TextNotFound + missCount——合法领域结果非告警级）、GetTextView（[Any] 零分配零拷贝；**issuing 时刻帧序号内部捕获**——视图有效期锚定发出时点所在帧，非消费时点帧界；DEBUG 跨切换点缓存使用计数告警）、IsViewCurrent（epoch 与 LC-2 LocaleGenerationSlot 无锁比对；过期 false——字节仍有效至退役窗出清，契约性旧值非悬垂）、GetTextFormat（{n} 槽位 n∈[0,15]；槽位越界 = 占位符原样保留 + fmtPlaceholderMissCount——合法降级非 Err；**ICU 类复数/选择器方案 = LC-ARB-8① 扩权封口，不自行实现**）、QueryLocalizedGuid（映射段命中 → 变体 GUID；未命中 → canonical 原样返回 isVariant=false 合法领域结果；**只输出 GUID 不执行加载**——变体加载归消费方经 Asset）、回退链逐级查找原语、查询路径稳态零堆分配（MEM-R05：输出驻留调用方 FrameArena / 零拷贝视图）、查询侧降级表达（0002 TableNotReady）、计数宿主与 LocStats 计数面（汇集归 LC-6）、**LC-ARB-4② 放宽评估登记面**（GetText [Game]→[Any] 唯一评估落位叶——涉及调用方 arena 线程归属与 FrameArena 线程安全口径核对，本层不裁决、维持 [Game] 默认表述）；
  - 不做：表数据持有（经 LC-2 缝取只读视图；**禁跨切换点缓存视图；content/index 内部指针逃出 Record 边界 = §3.1 禁持条款**）、索引构建（归 LC-2，只读使用）、切换排定与提交（归 LC-4）、装配校验（归 LC-3）、Zone 打点调用（GetTextFormat 采样式 Zone 调用点在 LC-6 观测面登记、由调用侧包裹，本叶为纯查询面）、查询结果的呈现应用（UI/实体应用归消费方——LC-1=A 服务注入承接）。
- **详设章节映射**：§2.4 全部签名、§2.6 0001/0002/0004 三条执行面、§2.3 契约②查询侧表述（ issuing 帧界锚定/禁跨切换点缓存）、§3.1 禁持条款、§5 表"键全链未命中/表未 Ready/槽位越界/过期视图使用"四行查询侧、§6 预算前四行与热点四项（键哈希求值/哈希查找/arena 拷贝/epoch 比对）与风险点①②、§8 用例"GetText 拷贝 arena 帧末失效/GetTextFormat golden/QueryLocalizedGuid 两分支/并发查询与提交竞态 TSAN/issuing 帧界锚定（Worker Job 跨帧边界）"。
- **依赖**：LC-1（LocTextView/LocArg/LocalizedRef 值类型/错误码判定原语）、LC-2（代际校验 + 只读视图唯一数据供给缝）；模块级 Core（FrameArena、哈希求值原语面）。**Asset/Profiler/ECS 符号零引用**。
- **禁止调用清单**：LC-3/LC-4/LC-6 内部符号（查询与装配/切换/生命周期互不感知；计数经观测面汇集约定，不反向调用）；LC-2 content/index 内部指针逃出只读视图边界（§3.1 禁持条款）；Scene/Renderer/ECS 一切符号（DEP-R11——零实体标识字段）；RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor（无边即禁全集）；查询路径任何堆分配（稳态 MEM-R05；索引只读使用不重建）；跨切换点视图缓存；文件 IO 原语；事件发布原语；ICU 类格式化符号（LC-ARB-8①）；字体渲染/文本整形/Bidi 符号（§1.2 禁项——只产出 UTF-8 字节串）。
- **预估业务 C++ 行数**：~320（GetText 拷贝路径 + 回退链 ~90 + GetTextView/IsViewCurrent 票据与帧界捕获 ~70 + GetTextFormat 槽位替换 ~80 + QueryLocalizedGuid ~40 + 降级/钳位/计数/DEBUG 审计 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### LC-6 模块生命周期、观测与服务注入挂载（module_lifecycle）

- **单一职责**：Init/Update/Shutdown 唯一入口编排、LocSys 服务接口对象构造与注入挂载（LC-1=A 承载落位）、Update 三段编排（①→LC-3 / ②→LC-4 / ③退役窗出清调度 + 统计镜像发布）、LocStats 观测汇集与 QueryLocStats 镜像读面、Profiler Zone 登记、MemTag 核账、关停 THR-R09 本模块段编排。
- **职责边界**：
  - 做：Init（配置校验入口调 LC-1 规则（回退链环检测）→ 表实例表/句柄表/退役窗/pending 单槽/镜像槽一次性预分配（稳态零堆分配 MEM-R05——预分配落位段：实例面归 LC-2 承载、pending/镜像槽归 LC-4/LC-6 承载，分配全部 Tag=Localization）→ defaultLanguage 登记（仅登记，不虚构默认表自动加载）→ 进入服务态 → 构造 LocSys 服务接口对象交付装配系统注入承接；预算 <50ms 零外部资源加载）、Update 总编排（[Game]：①段委派 LC-3 → ②段委派 LC-4 → ③段：**退役窗出清调度（调 LC-2 时序性出清原语——提交点不释放、延迟一个同步点即出清，LC-3=A 落定值）+ LocStats 镜像发布（消费 LC-2 镜像槽原语）**；每帧固定开销 ≤10µs 预算承载；不做 IO、不等待任何线程 THR-R08）、Shutdown（停产帧：pending 切换丢弃（委派 LC-4 单槽清空零提交）→ 活动集/登记表逐项释放等价（激活表 Unpin；**退役窗关停特判：关停后无后续同步点，不再延迟，关停即出清**）→ 代际槽最终递增（全部句柄失效，旧句柄查询返回失效无悬垂）→ MemTag 逐项残留统计配合 Core §4.3 分配器自检）、QueryLocStats（[Any] 镜像读面，滞后 ≤1 帧，读侧无撕裂）、LocStats 计数汇集（经 LC-4/LC-5 计数面拉取）、Profiler Zone 登记与守卫裁剪口径落实（覆盖全部跨模块调用点审计——观测边内）、合规核账锚点（零 Scene/实体符号、零文件 IO、MemTag 全量归属 Tag=Localization、零虚构 Core 设施扫描的核账落点）；
  - 不做：任何存储/装配/切换/查询本体（全部调 LC-1~LC-5 面）、状态镜像翻转与提交执行（归 LC-3/LC-4，本叶仅编排入口）、查询/切换的降级策略决策（上层域）、Asset 登记回填与 0x0012 段回填（LC-ARB-6/7 工单）、LC-ARB-9 装配效力裁决（仅登记确认待办）。
- **详设章节映射**：§2.1 Init/Update/Shutdown、§2.5 观测全部（LocStats 字段/QueryLocStats/Profiler 打点面）、§4.1 全部、§4.2 全段编排侧、§4.4 全部、§5 表"关停期 pending 未提交/退役窗未出清"行编排侧与"稳态堆分配 >0"行核账侧、§6 Update 每帧预算行与压测"30 分钟长跑零泄漏 + MemTag 速率表"、§8 合规类全部用例核账落点、§1.3 服务注入承接注记（LC-1=A 落定值）。
- **依赖**：LC-1（LocConfig/LocSys 服务接口抽象/服务态判定）、LC-2（出清原语/镜像槽原语/释放与代际终递/记账读取）、LC-3（Update① 段委派）、LC-4（Update② 段委派 + 关停 pending 丢弃 + 计数拉取）、LC-5（计数拉取）；模块级 Core（分配器自检联动 Core §4.3、事件总线登记面）；Profiler（Zone/打点调用——显式允许观测边，**Profiler 符号收敛至 LC-3/LC-6**）。
- **禁止调用清单**：LC-3/LC-4/LC-5 私有内部符号（仅经各叶公开编排面委派）；Scene/Renderer/ECS 一切符号（DEP-R11——零被调度 System，无 ECS 注册面）；RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor（无边即禁全集）；App/UI/装配层内部符号（注入为单向接口对象交付，零反向感知、零静态直调边——LC-1=A 终态）；文件 IO 原语（零文件 IO）；自行 std::thread（THR-R06）；除 LC-4 提交点外的事件发布原语；ICU 类格式化/翻译工作流/伪本地化工具/语音本地化/通用键值存储符号（LC-ARB-8②③④⑥ 扩权封口）。
- **预估业务 C++ 行数**：~230（Init/Update/Shutdown 编排 ~110 + LocStats 汇集与镜像读面 ~40 + 服务接口对象/挂载 ~40 + Zone 登记/核账 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

---

## 4. 提交校验项（engine-architecture-guardian）

1. **依赖方向**：层内边集（§2）全部单向无环；全部叶子模块依赖落在父模块允许集合 `localization: [core, asset]` + Profiler 显式观测边内（**Asset 直调点收敛三处：LC-2 的 Load/SetPinned/Unpin、LC-3 的 GetLoadState 轮询**；Profiler 符号收敛 LC-3/LC-6 两叶）。
2. **宪法禁边复核**：DEP-R11（Scene/Renderer 字面禁令 + banned_edges 机读条目）+ 无边即禁全集（ECS/RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor）在 6 叶禁止清单逐叶封口；DEP-R01 未登记边零触碰；App/UI/Editor 上行消费边维持未登记（LC-1=A 终态，零静态直调表述）。
3. **粒度合理性**：6 叶全部 ≤500 行（最大 LC-5 ≈320），无拆分豁免项；查询/切换按读写分治拆分即自然断层，无强耦合强切；LC-2 镜像槽原语登记了唯一 split_L2 裁剪方向（备而不决）。
4. **决议一致性**：LC-1=A（LocSys 接口抽象 LC-1 / 挂载 LC-6）、LC-2=C（MemTag=Localization 全量落位段，既有 11 值零改动）、LC-3=A（提交 LC-4 Update② / 出清原语 LC-2 / 调度 LC-6 Update③ / 零自有线程）、LC-4=①A（LanguageChanged 唯一发布点 LC-4 / 载荷定义 LC-1 / Event ABI 冻结面零触碰）四项落定值在叶级零漂移；LC-ARB-4②（GetText 线程放宽）仅登记落位叶 LC-5，本层不裁决、不预设放宽；LC-ARB-5/6/7/9 未决/工单项仅登记落位叶与工单承接面，本层不裁决、不自行回填。
5. **冻结面零触碰**：v1-frozen 签名/POD 布局/LocTextView 帧界契约表述/0x0012 段编号（0001~0008 全段）、既有 MemTag 枚举值、Core Event ABI 冻结面、THR-R02 v2/E-ARB-5 授权口径（本模块零 ECS 组件写路径，不复用不外溢）——拆分未触碰任何既有冻结值。
