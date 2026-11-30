# Localization 叶子详设：LC-3 表装配轮询与注册校验（loc_assembly）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md）**
> **仲裁工单 C 已裁决（2026-11-29）**——LC3-R-2 = 联动 A（随 LC2-R-4=B）：Failed 表发布 Failed 后移出轮询集，退出 GetLoadState 轮询，重载走显式 Release+LoadTable 重新登记（新句柄从 Loading 加入轮询），归档 MODULE3-LEAF-REVIEW.md §9；冻结挂起解除，裁决回填完成。
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[localization_module_detailed_design.md](../localization_module_detailed_design.md) v1.2 · 拆分：[split_L1.md](split_L1.md) §3 LC-3 行（权威叶子表）
> 依赖权威源核对（2026-11-29）：global_deps.md `localization: [core, asset, profiler]` / engine_rules.yaml dag_edges 行 / banned_edges DEP-R11 行——三处一致在位，**无缺边、无冲突，无需登记边回填工单**；本叶 Asset 直调点 = **GetLoadState 轮询（全模块唯一轮询直调点）**，Profiler 直调点 = 装配轮询 Zone 调用点（全模块 Profiler 符号收敛 LC-3/LC-6 两叶，均在显式允许观测边内）。
> 决议内化（工单包⑱，归档 MODULE-BATCH-ARB11-19.md，2026-11-29）：**LC-ARB-1=A**（本叶零消费面感知）· **LC-ARB-2=C**（MemTag=Localization——本叶设计为零堆分配面）· **LC-ARB-3=A**（本叶零切换感知）· **LC-ARB-4=①A**（本叶零事件发布原语）。表状态翻转统一口径（R2b 修订后终态，本叶为执行主体）：**Record.state 唯一写点 = 本叶 Update① 逐表轮询 Asset GetLoadState 后镜像翻转——LoadTable 登记点不翻转、无"装配回调"双写点（P2-1 单口径收口）**；Asset 侧状态机翻转、本模块零写 Asset 面。宽限窗口径：本叶零退役窗感知（出清归 LC-6 调度 + LC-2 原语）。
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈220 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

Update① 表装配轮询**消费面**：逐表轮询 Asset GetLoadState、Record.state 镜像翻转（**唯一写点**）、Failed 态 FailureInfo 原因链落档、Ready 点调度 LC-2 索引预建 + 注册期校验（键重复/索引段损坏/tag 不一致 → 0x0012_0007 注册拒绝，归因边界：字节损坏归 Asset 通用段、格式契约违约归本叶）。纯消费面——不含存储本体与切换逻辑。

### 1.2 做什么 / 不做什么

- **做**：逐表 GetLoadState 轮询与镜像翻转（唯一写点口径——P2-1 单口径，Asset 侧翻转、本模块零写 Asset 面）；FailureInfo 原因链落档（[Any] 可查；Asset 错误码透传不静默——API-R04）；Ready 态调度索引预建（调 LC-2 BeginIndexBuild 执行面）+ 注册期校验（0007 TableFormatInvalid——注册拒绝不影响既有实例）；装配轮询 Zone 打点调用点（经 Localization→Profiler 显式观测边，宏形态遵从 Profiler 详设守卫口径——打点调用点在本叶包裹，LC-2 纯数据面零观测污染——PF-ARB-lessons 教训①自查）；热重载新内容 Ready 点的重建调度（ASSET-R05 代际感知链路装配侧）。
- **不做**：LoadTable/ReleaseTable 入口（LC-2）、pending 排定与提交（LC-4）、索引预建算法本体（LC-2，本叶仅调度）、查询符号零触碰（LC-5）、Update 入口编排（LC-6）、退役窗出清（LC-6/LC-2）、Asset 登记表回填（LC-ARB-7 工单）。

### 1.3 允许依赖

- 层内：LC-1（LoadState 镜像枚举/0007 归因类型/错误码映射）、LC-2（Record 槽位 + 索引预建执行面唯一缝——仅经槽位/预建面约定交接，禁持 LC-2 私有内部结构裸指针）；
- 模块级：Core（原子原语）；**Asset（GetLoadState 轮询直调点唯一归本叶）**；**Profiler（装配轮询 Zone——显式允许观测边，Profiler 符号仅 LC-3/LC-6 两叶出现）**。

### 1.4 禁止依赖 / 禁止调用清单

- LC-4/LC-5/LC-6 内部符号（装配与切换/查询/生命周期编排互不感知）；LC-2 私有内部结构裸指针（仅经槽位/预建面约定交接）；
- Scene/Renderer/ECS 一切符号（DEP-R11 宪法字面禁令 + banned_edges 机读条目）；RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor（无边即禁全集）；
- Load/LoadSync 直调（加载入口归 LC-2，本叶只轮询状态——LoadSync 零调用点 ASSET-R02）；文件 IO 原语；自行 std::thread（THR-R06）；事件发布原语；表内容热改写；
- Asset Record 内部指针/cpuBlob 指针（只允许 Guid/LocTableHandle）。

---

## 2. 对外公开 API 契约

> 本叶为模块内消费面（仅被 LC-6 Update① 段委派调用），**不对外（跨模块）暴露**。签名记法 = Core §2 伪签名约定，零实现代码。

```
// ── Update① 段入口（LC-6 唯一委派调用点）──
fn PollAssembly(FrameTime) -> void              // [Game]；逐表轮询 Asset GetLoadState → 镜像翻转
                                                //  Record.state（唯一写点，经 LC-2 FlipRecordState
                                                //  有界口）+ Failed 态 FailureInfo 落档（经 LC-2
                                                //  WriteFailureInfo 有界口）+ Ready 态触发 OnReady；
                                                //  轮询 O(登记表数 ≤maxRegisteredTables 上限 32)；
                                                //  装配轮询 Zone 打点调用点（观测边内，采样式）

// ── Ready 段处理（PollAssembly 内部段）──
fn OnReady(LocTableHandle, span<const byte> decodedContent) -> Result<void>
                                                // [Game]；①注册期校验：解码产物键重复 / 索引段违约 /
                                                //  表头 tag 与登记 tag 不一致 → 0x0012_0007
                                                //  TableFormatInvalid（归因边界注记：字节损坏归
                                                //  Asset 通用段 CorruptData，格式契约违约归本叶）；
                                                //  ②校验通过 → 调 LC-2 BeginIndexBuild（执行本体归
                                                //  LC-2，本叶仅调度）；拒绝不影响既有实例
```

- **线程约束**（THR-R01 逐 API）：PollAssembly/OnReady = **[Game]**（Update① 段，Record.state 镜像唯一写点所在段位——单写面；Asset 侧状态机翻转在其自有线程、本模块零写 Asset 面）。本叶无 [Any] 面（读面消费归 LC-2 ReadRecordState/ReadFailureInfo）。
- **ABI 稳定标记**：LoadState 枚举/0007 归因类型 = v1-frozen 面（经 LC-1）；本叶接口集全部为模块内编排缝 = internal（调用点唯一归 LC-6）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **零自有状态**：本叶无自有存储——轮询游标/批次集为帧内临时（FrameArena 或栈面，MEM-R02）；Record/state/failure 槽位归 LC-2，本叶仅经有界写口（FlipRecordState/WriteFailureInfo）执行翻转与落档，**写权限单写者**（LC-3 独占，结构性保证）；
- **所有权**：无（纯消费面）；
- **生命周期**：随 Update① 段调用存续，无跨帧自有状态（轮询集仅含尚未 Failed 的登记表，见 LC3-R-2）；
- **指针/引用约束**：decodedContent 字节块借视图 = LC-2 content 驻留面的只读借用（校验与预建执行帧内完成，零跨帧持有）；禁持 Asset Record 内部指针/cpuBlob 指针（只允许 Guid/LocTableHandle）；禁持 LC-2 Record 内部指针（仅经槽位/预建面约定交接）；
- **内存**：零堆分配面（比对逻辑 + 原子写口；临时面走调用方 FrameArena）——MemTag 记账：本叶无分配点（split_L1 §2 MemTag 落位段口径：LC-1/LC-3 设计为零堆分配面；LC-ARB-2=C 决议下本叶若有新增分配一律 Tag=Localization）。

---

## 4. 关键时序流程

- **每帧更新（被 LC-6 Update① 段委派）**：PollAssembly 遍历尚未 Failed 的登记表 → 轮询 Asset GetLoadState → Ready 路径执行注册校验及索引预建 → 经唯一写点发布结果。失败路径先 WriteFailureInfo，再 FlipRecordState 发布 Failed 并将该表移出轮询集。
- **注册期校验子时序**：键重复扫描（对 LC-2 content 键集）→ 索引段完整性违约判定 → tag 一致性比对 → 违约任一 → 0x0012_0007 + 原因落档 → 经唯一写点发布 Failed → 退出轮询；
- **异步流程（表装载全链装配侧）**：LC-2 RegisterTable{Loading} → [IO] Asset 解码 → Asset 状态翻转 → 本叶 Update① 轮询消费镜像翻转 → Ready 校验+预建调度 → LC-4 提交链消费（本叶零感知）；
- **热重载时序（装配侧）**：Asset 原子替换内容 + 版本+1 → 本叶经轮询感知新内容 Ready 点 → 重建调度（BeginIndexBuild 再次一次性执行，LC-2 承接）→ 查询下一访问起取新内容；
- **初始化/销毁**：本叶无自有 Init/Shutdown（随 LC-2 StoreInit/StoreShutdown 存续；关停时轮询随 Update 停止自然终止，零排空项）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 表装载失败（Asset 侧 NotFound/CorruptData/DecodeFailed） | 写入 FailureInfo 原因链后经唯一写点发布 Failed 并退出轮询（Asset 错误码透传不静默——API-R04） | 句柄在释放前可查失败；重试须释放后重新登记（LC2-R-4=B） |
| 注册期校验违约（键重复/索引段损坏/tag 不一致） | 0x0012_0007 TableFormatInvalid，注册拒绝 | 拒绝不影响既有实例；归因边界：字节损坏归 Asset、格式契约违约归本叶 |
| GetLoadState 轮询返回未知态（防御） | 断言 + 忽略该表本轮（不翻转） | 下一轮重试；不崩溃 |
| BeginIndexBuild 失败（装载因子/预建异常） | 先写入 0x0012_0007/0006 原因，再发布 Failed 并退出轮询 | 同注册拒绝口径 |
| 轮询表数超预期（防御） | maxRegisteredTables 上限钳制（登记期已拒，此处防御断言） | 不崩溃 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| PollAssembly 每帧 | O(登记表数 ≤32) 原子读，摊入 Update ≤10µs 每帧固定开销预算（PERF-R02 8ms 的 ≤0.125%） | LC3-R-1 分批权衡登记 |
| OnReady 注册期校验 | O(键数)，与索引预建同段（预建 ≤5ms@10 万键预算盖） | Ready 点一次性 |
| Zone 打点 | ≤100ns/Zone（对齐 06 §3 与 Profiler §6 口径）；采样式非逐调用 | 观测边内 |
| 堆分配 | 0（全叶） | MEM-R05 |

- **热点**：逐表 GetLoadState 轮询（原子读）、键重复比对；
- **性能风险点**：①超大表（10 万键级）校验+预建 spike（分帧预建候选 = LC2-R-2 internal，本叶零裁决）；
- **压测指标**：32 表满载轮询每帧开销 ≤2µs 回归；装配全链（装载→Ready→预建完成）端到端时延随 Asset 管线压测对账。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（零文件 IO；解码产物消费归本叶轮询面，落盘/解码全归 Asset 面）；Asset 登记回填（LocTableData 资源形态 + .kloc 子格式）= LC-ARB-7 批处理工单，非本叶产物，不预设编号不回填。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Loading→Ready 全链镜像翻转对账；Ready 态校验通过→预建调度序（BeginIndexBuild 调用恰一次）；FailureInfo 原因链落档可查（Asset 错误码透传）；热重载新内容 Ready 点重建调度 |
| 边界 | 32 表满载轮询；0 表轮询空转；失败后下一帧跳过旧表，释放并重新登记后仅轮询新句柄；键重复首键检出即拒绝（不部分注册）；tag 大小写差异不一致检出（字节精确比较口径） |
| 异常 | 装载失败原因链可查（Asset 侧三型错误码透传断言）；注册期键重复/索引段违约/tag 不一致 → 0007；**0007 与 Asset CorruptData 归因区分断言**（字节损坏归 Asset 通用段、格式违约归本叶）；未知态防御忽略路径 |
| 并发 | 唯一写点断言：FlipRecordState 全部调用栈收敛于 PollAssembly 单写者（无"装配回调"双写点——P2-1 回归断言）；轮询与 Asset 侧状态翻转并发一致性（TSAN 干净——本模块零写 Asset 面） |
| 性能 | 32 表满载轮询 ≤2µs/帧回归；Zone 采样对账 |
| 合规 | 零 Scene/Renderer/ECS 符号（DEP-R11 + banned_edges）；Load/LoadSync 直调零调用点（加载入口归 LC-2——本叶只轮询状态）；零文件 IO 符号；零事件发布原语；零 std::thread；零堆分配探针；Profiler 调用点经裁剪守卫且总数审计（观测边内——PF-ARB-lessons 教训①） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| LC3-R-1 | 轮询批次形态：每帧全量轮询未失败的登记表vs 有界配额分批（每帧 ≤N 表轮转） | A=全表轮询（登记上限 32，O(32) 原子读开销可忽略，状态感知零延迟）；B=分批（极端表数下限帧开销，但状态感知延迟增加） | LC-6 Update① 预算 | 倾向 A |
| LC3-R-2 | Failed 表轮询成员资格 | A：发布 Failed 后移出轮询集 | LC-6 Update① / LC2-R-4 | 联动裁定 A；释放后重新登记的新句柄从 Loading 加入轮询。（工单原文见归档 MODULE3-LEAF-REVIEW.md §3-③） |
| LC3-R-3 | 注册期校验执行时机：Ready 消费同帧校验全量（当前）vs 分帧摊还（超大表校验拆帧） | A=同帧（校验 O(键数) 与预建同段，预建 ≤5ms 预算已盖，拒绝语义原子——要么全过要么全拒）；B=分帧（校验中间态引入部分注册可见性复杂度） | LC-6 Update① 预算、0007 拒绝原子性 | 倾向 A |

**既有工单分流状态对照（guardian 三清单终态口径，本叶不改判、仅对照登记）**：LC-ARB-1=A / LC-2=C / LC-3=A / LC-4=①A 已决议结项（归档 MODULE-BATCH-ARB11-19.md，2026-11-29）；LC-ARB-5 放行（登记类）；LC-ARB-6/7 文档维护批处理项（本叶零承接面）；LC-ARB-8 扩权出口登记（本叶禁止清单封口翻译工作流②）；LC-ARB-9 人工确认待办（本叶零感知）。表状态翻转单口径（P2-1/R2b 终态）在本叶为执行主体已落位（§2/§4/§8），无第二写点表述残留。
