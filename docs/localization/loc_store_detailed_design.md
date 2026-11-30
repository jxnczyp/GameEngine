# Localization 叶子详设：LC-2 表实例存储与代际槽（loc_store）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md）**
> **仲裁工单 C 已裁决（2026-11-29）**——LC2-R-4 = 方案 B：Failed 为终态，重载须 Release 后重新 LoadTable 登记（释放后同 Guid 重登记返回新句柄代际，幂等承诺仅覆盖未 Release 的重复登记），联动 LC3-R-2=A 失败表退出轮询，归档 MODULE3-LEAF-REVIEW.md §9；冻结挂起解除，裁决回填完成。
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[localization_module_detailed_design.md](../localization_module_detailed_design.md) v1.2 · 拆分：[split_L1.md](split_L1.md) §3 LC-2 行（权威叶子表）
> 依赖权威源核对（2026-11-29）：global_deps.md `localization: [core, asset, profiler]` / engine_rules.yaml dag_edges 行 / banned_edges DEP-R11 行——三处一致在位，**无缺边、无冲突，无需登记边回填工单**；本叶 Asset 直调点（Load/SetPinned/Unpin）= 全模块三处直调点中本叶独占三处（另 GetLoadState 轮询归 LC-3），均在 `Localization→Asset` 权威边内。
> 决议内化（工单包⑱，归档 MODULE-BATCH-ARB11-19.md，2026-11-29）：**LC-ARB-1=A**（本叶零服务注入感知——纯内部实现面，经 LC-1 接口锚点被服务对象聚合转发）· **LC-ARB-2=C**（MemTag=Localization——本叶为模块主要分配点，全量记账见 §3）· **LC-ARB-3=A**（[Game] 帧同步点提交 + 延迟一同步点释放——本叶承载退役窗时序性出清原语与代际槽结构，写动作由 LC-4/LC-6 触发，槽结构归本叶、递增执行点归调用侧，不产生第二写点）· **LC-ARB-4=①A**（本叶零事件发布原语）。表状态翻转统一口径（R2b 修订后终态）：**Record.state 唯一写点 = LC-3 Update① 轮询 Asset GetLoadState 后镜像翻转**——本叶仅提供原子 u8 槽位与有界镜像翻转口，LoadTable 登记点仅创建初始态 Loading、非翻转写点。宽限窗可判定量表述（R2b 终态）：**时序性出清 = 提交点不释放、延迟一个同步点即出清，不判定"活跃视图票据引用"（[Any] 读面不可判定量，不作为出清条件）**。多字节镜像发布形态已落名：seqlock 序号校验镜像 / 双缓冲镜像二选一 = **internal 实现期选型**（§9 LC2-R-1），契约面承诺 THR-R03 单写多读 + 读侧无撕裂（标量走单原子、多字节走镜像机制分档——对照 audio GetVoiceState 口径与 Asset §3.1 Record.state 原子 u8 先例，引用均已核对放行状态）。
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈330 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

实例数据**唯一 Owner**：LocStore（HashMap<Guid,TableRecord> + HandleTable）、TableRecord（state 原子 u8 槽/failure/tag/guid/content/index/resMap）、LocaleGenerationSlot 模块自持原子代际槽（epoch 写侧结构承载，单写多读）、DeferredReleaseList 退役宽限窗（时序性出清原语）、LoadTable 注册入口（幂等句柄）与 ReleaseTable 引用结算（Busy 前置守卫）、索引预建执行、常驻字节记账硬顶、SwitchMirror/StatsMirror 多字节镜像槽原语（LC-4/LC-6 共享消费，不各自实现）。为 LC-3（装配轮询）/LC-4（切换提交）/LC-5（查询）提供**唯一数据供给缝**。

### 1.2 做什么 / 不做什么

- **做**：实例表/句柄表结构承载（[Game] 主控；句柄代际校验解析结构自持落名 = LocaleGenerationSlot 同族模块自持原子代际槽，非虚构 Core 设施——PF-ARB-lessons 教训③自查；Core Handle 语义仅契约级复用 MEM-R04）；LoadTable 注册入口（幂等：同 Guid 返回同一句柄；初始态仅创建 Loading；**内部 Load\<LocTableData\> 调用点唯一归本叶**——Asset 异步语义 ASSET-R02，LoadSync 零调用点）；ReleaseTable 结算（活动集主表/pending 目标表/退役窗内旧表 → Busy 前置结构性拒绝，复用 Core 通用段 0x0001_0008——audio ReleaseClip Busy 放行先例同构；Unregister 后代际递增）；索引预建执行（Ready 点一次性：键哈希 → content 内偏移，装载因子 ≤0.7 上限，超限注册拒绝 0x0012_0007/0006 分派；切换提交零重建）；DeferredReleaseList（时序性出清原语：出清 = Unpin + content 释放 + 代际递增，无引用判定条件）；常驻字节记账与超限拒绝（0006）；镜像槽原语（多字节 POD 发布，THR-R03 契约面）；激活期 SetPinned(true)/出清 Unpin 调用点（ASSET-R03 防驱逐撕裂）；Record.state 原子槽位与有界镜像翻转口（写权限注记 = 仅 LC-3，本叶不调用）与 failure 槽位写口（写权限注记 = 仅 LC-3）。
- **不做**：state 镜像翻转轮询与注册期校验执行（LC-3——本叶 Record 仅提供槽位与预建执行面）、pending 单槽排定/提交编排/事件发布（LC-4）、任何查询/回退链算法（LC-5）、Update①②③ 入口编排与关停编排（LC-6）、表内容热改写（详设 §1.2 禁项——内容更新走 ASSET-R05 资产级热重载，本叶只承接内容版本替换：索引在新内容 Ready 点一次性重建）。

### 1.3 允许依赖

- 层内：LC-1（LocTableHandle 语义/POD 类型/0x0012 错误码映射）；
- 模块级：Core（Handle MEM-R04 契约/OwnedBuffer/原子原语/MemTag/FrameArena 契约）；
- 模块级：**Asset（Load/SetPinned/Unpin 三个直调点唯一归本叶）**。Profiler 符号零引用。

### 1.4 禁止依赖 / 禁止调用清单

- LC-3/LC-4/LC-5/LC-6 内部符号（数据供给缝只出不进——本叶不感知装配校验、切换编排与查询实现）；
- Scene/Renderer/ECS 一切符号（DEP-R11 宪法字面禁令 + banned_edges 机读条目）；RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor（无边即禁全集）；
- 文件 IO 原语（解码/落盘全归 Asset 面）；LoadSync 直调（ASSET-R02 零调用点）；
- Asset Record 内部指针/cpuBlob 指针（Asset §3.1 禁持条款——只允许 Guid/LocTableHandle）；
- 自行 std::thread（THR-R06——LC-3=A 落定零自有线程）；事件发布原语；表内容写入（content 发布后只读零写入——§3.2 不可变性契约的结构性守卫点）；
- 镜像槽原语之外的多字节发布通道（SwitchMirror/StatsMirror 发布唯一经本原语）。

---

## 2. 对外公开 API 契约

> 本叶为模块内消费面（被 LC-3/LC-4/LC-5/LC-6 调用），**不对外（跨模块）暴露**——对外签名唯一定义点在模块门面与 LC-1 LocSys 接口锚点。签名记法 = Core §2 伪签名约定，零实现代码。

```
// ── 存储构建与预分配（LC-6 Init 编排调用）──
fn StoreInit(u32 maxRegisteredTables, u32 maxResidentBytesCap) -> Result<void>
                                                // [Game]；实例表/句柄表/退役窗槽位一次性预分配
                                                //  （稳态零堆分配 MEM-R05）；分配 Tag=Localization
fn StoreShutdown() -> void                      // [Game]；关停逐项释放面（编排归 LC-6）：
                                                //  激活表 Unpin、退役窗关停特判出清（关停后无
                                                //  后续同步点，不再延迟，关停即出清）、content/index
                                                //  全部释放、代际槽最终递增（全部句柄失效）

// ── 表注册与结算（模块对外 LoadTable/ReleaseTable 的实现锚点）──
fn RegisterTable(Guid tableGuid, LanguageTag tag) -> Result<LocTableHandle>
                                                // [Game]；幂等：同 Guid 返回现存句柄（含 Failed）；常驻上限校验
                                                //  （超限 → 0x0012_0006）、槽位上限校验
                                                //  （超限 → 0x0012_0008）；初始态仅创建 Loading
                                                //  （非 state 翻转写点——唯一翻转点归 LC-3 Update①）；
                                                //  内部 Load<LocTableData> 调用点唯一归本叶（Asset
                                                //  异步语义 ASSET-R02，LoadSync 零调用点；登记期不 Pinned）
fn SettleRelease(LocTableHandle) -> Result<void>
                                                // [Game]；引用结算 + Unpin；前置 Busy 守卫：活动集内
                                                //  主表 / pending 切换目标表 / 退役宽限窗内旧表 →
                                                //  拒绝（复用 Core 通用段 0x0001_0008——audio
                                                //  ReleaseClip Busy 放行先例同构，引用已核对）；
                                                //  Unregister 后代际递增

// ── Record 槽位访问面（有界写口，写权限注记 = 仅 LC-3）──
fn FlipRecordState(LocTableHandle, from: LoadState, to: LoadState) -> ErrorCode
                                                // [Game]（写权限 = 仅 LC-3 Update① 轮询镜像翻转——
                                                //  唯一写点口径 P2-1，本叶结构性单写者，自身零调用）；
                                                //  CAS 翻转，from 不匹配或试图离开 Failed → Conflict
fn WriteFailureInfo(LocTableHandle, FailureInfo) -> ErrorCode
                                                // [Game]（写权限 = 仅 LC-3；发布契约对齐 Asset §3.1：
                                                //  Failed 翻转前完成写入并此后不可变，二次写入拒绝）
fn ReadRecordState(LocTableHandle) -> LoadState // [Any]；原子读 O(1) 零分配
fn ReadFailureInfo(LocTableHandle) -> FailureInfo?
                                                // [Any]；Failed 态可查，未 Failed 返回空可选值

// ── 索引预建执行（LC-3 Ready 点调度，执行本体归本叶）──
fn BeginIndexBuild(LocTableHandle, span<const byte> decodedContent) -> Result<void>
                                                // [Game]；一次性完成：键哈希 → content 内偏移；
                                                //  装载因子 >0.7 → 注册拒绝分派 0x0012_0007/0006；
                                                //  切换提交零重建；热重载新内容 Ready 点同样一次性重建

// ── 代际槽与活动集（结构归本叶，写动作由调用侧触发——不产生第二写点）──
fn AdvanceEpoch() -> u32                        // [Game]；epoch 递增并返回新值；写侧触发点 =
                                                //  LC-4 提交点（Update②）与 LC-6 关停终递增；
                                                //  槽结构 = 本叶唯一持有（LocaleGenerationSlot 自持
                                                //  原子代际槽，单写多读）
fn CurrentEpoch() -> u32                        // [Any]；原子读（LC-5 IsViewCurrent 无锁比对消费面）
fn SwapActiveSet(newActiveSet: ActiveLocale) -> void
                                                // [Game]；活动集指针原子交换（LC-4 提交点调用；
                                                //  零索引重建——预建已在 Ready 点完成）
fn ActiveSetView() -> ActiveLocaleView          // [Any]；活动集只读视图（LC-5 回退链查找数据缝：
                                                //  primary + chain 逐级表索引只读引用，§3.1 禁持条款
                                                //  下唯一合法出口形态）

// ── 退役宽限窗（时序性出清原语——LC-ARB-3=A 落定承载）──
fn EnqueueRetire(oldActiveSet: ActiveLocale) -> void
                                                // [Game]；LC-4 提交点调用：旧活动集表入退役窗
                                                //  （窗口内表保持驻留 + Pinned）
fn DrainRetired() -> u32                        // [Game]；LC-6 Update③ 调度：**时序性出清 = 延迟
                                                //  一个同步点即出清（提交点不释放），不判定"活跃
                                                //  视图票据引用"（[Any] 读面不可判定量，不作为出清
                                                //  条件——R2b 终态口径）**；出清执行 = Unpin +
                                                //  content 释放 + 代际递增；返回本次出清表数

// ── 多字节镜像槽原语（LC-4/LC-6 共享消费，不各自实现）──
fn MirrorPublish(slot: MirrorSlotRef, pod: span<const byte>) -> void
                                                // [Game]；SwitchState 镜像（写点 = LC-4 排定/提交）与
                                                //  LocStats 镜像（写点 = LC-6 Update③）唯一发布通道；
                                                //  发布形态 = seqlock 序号校验镜像 / 双缓冲镜像二选一
                                                //  = internal 实现期选型（§9 LC2-R-1）；契约面承诺 =
                                                //  THR-R03 单写多读 + 读侧无撕裂
fn MirrorRead(slot: MirrorSlotRef) -> span<const byte>
                                                // [Any]；读侧无撕裂（seqlock：拷贝后版本号校验失败重读
                                                //  / 双缓冲：恒取完整槽）；镜像滞后 ≤1 帧
```

- **线程约束**（THR-R01 逐 API）：StoreInit/StoreShutdown/RegisterTable/SettleRelease/FlipRecordState/WriteFailureInfo/BeginIndexBuild/AdvanceEpoch/SwapActiveSet/EnqueueRetire/DrainRetired/MirrorPublish = **[Game]**（存储单写面主控）；ReadRecordState/ReadFailureInfo/CurrentEpoch/ActiveSetView/MirrorRead = **[Any]**（只读不可变数据面，§3.2 不可变性契约 + THR-R03 可见性契约）。跨线程调用未标注接口需走消息队列（THR-R01）。
- **ABI 稳定标记**：LocTableHandle 语义（v1-frozen）；LoadState/FailureInfo 值类型（对齐 Asset §3.1 契约面）；镜像槽契约面承诺（单写多读 + 读侧无撕裂）= v1-frozen 语义；LocStore/TableRecord 内部布局、LocaleGenerationSlot 结构、退役窗策略细节、镜像发布机制选型（seqlock/双缓冲）= **internal**。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
LocStore { HashMap<Guid, TableRecord>; HandleTable<LocTableInstance> }   // Owner=Localization，[Game]
TableRecord {
  state: 原子 u8（LoadState 镜像：Loading/Ready/Failed——唯一写点 = LC-3 Update①
         轮询 Asset GetLoadState 后镜像翻转，R2b 终态单口径；LoadTable 登记点仅创建
         初始态 Loading）+ [Any] 读取，THR-R03 可见性契约；
  failure: FailureInfo?（Failed 态可查；发布契约 = 翻转 Failed 前完成写入并此后不可变——
         对齐 Asset §3.1 Record.state 发布契约先例）;
  tag: LanguageTag; guid: Guid;
  content: OwnedBuffer（解码产物只读驻留——发布后零写入，不可变性契约；MemTag=Localization——
         LC-ARB-2=C 已决议，2026-11-29，归档 MODULE-BATCH-ARB11-19.md）;
  index: 开放寻址哈希表（Ready 点一次性预建：键哈希 → content 内偏移；装载因子 ≤0.7 上限；
         切换提交零重建；MemTag=Localization）;
  resMap: 资源变体映射段（可选：canonical Guid → variant Guid 有序映射）
}
LocaleGenerationSlot { epoch: 原子 u32 }        // 模块自持原子代际槽（非既成 Core 设施——教训③
                                                //  自查）；写侧 = [Game] 触发点（LC-4 提交/LC-6 关停
                                                //  终递增）；读侧 = [Any] LC-5 IsViewCurrent 无锁比对
DeferredReleaseList { 有界槽位队列 }             // 退役宽限窗；深度常态 ≤1（每提交产生 1 个旧集）；
                                                //  出清 = 时序性（延迟一同步点），无引用判定条件；
                                                //  槽位 Init 预分配（Tag=Localization）
SwitchMirror / StatsMirror 镜像槽               // 多字节 POD 发布原语承载（seqlock/双缓冲 internal
                                                //  选型）；槽 Init 预分配（Tag=Localization）
```

- **所有权**：TableRecord 归表实例表；content/index/resMap 归 Record；ActiveLocale 与退役窗归 LocStore；无 GPU 资源（无 RAHI 边，纯 CPU 数据，不入 Asset 显存账本）；常驻字节记账本叶自持，受 maxResidentBytesCap 硬顶（0x0012_0006）；
- **生命周期**：RegisterTable{Loading} → Ready（索引预建，LC-3 调度）→ Active（入活动集，SetPinned(true)）→ Retired（退役窗，延迟一同步点）→ 出清（Unpin + content 释放 + 代际递增）；热重载（ASSET-R05）：句柄不变只换内容版本，索引在新内容 Ready 点一次性重建；
- **失败与重载（LC2-R-4=B）**：失败原因在 `Failed` 发布前写入并保持至释放，重复登记不重启加载。`SettleRelease` 成功后取消登记并使旧句柄失效，重新登记建立新的 `Loading` 记录，其失败信息独立发布。
- **指针/引用约束**：禁持 Entity/组件/场景对象引用任何形态（DEP-R11——数据模型层面不存在实体标识字段）；content/index 内部指针禁逃出 Record 边界（外部一律经 LocTableHandle/视图票据代际校验访问——LC-5 仅经 ActiveSetView 只读缝访问）；Asset Record 内部指针/cpuBlob 指针禁持（只允许 Guid/LocTableHandle）；
- **内存**：content/索引/实例表/句柄表/退役窗槽位/镜像槽全量记 **Tag=Localization**（LC-ARB-2=C 已决议；MemTag 权威定义 = Core §2.3 v1.2 二十值枚举，既有 11 值零改动）；常驻 ≤maxResidentBytesCap（默认 16MB）；稳态路径（状态读/代际读/活动集视图/镜像读）零堆分配（MEM-R05）。

---

## 4. 关键时序流程

- **初始化（被 LC-6 Init 编排）**：StoreInit（预分配，稳态零堆分配）→ 零外部资源加载（表全部经 RegisterTable 进入）；
- **注册与装载时序**：[Game] RegisterTable{Loading} + 内部 Load\<LocTableData\>（Asset 异步管线，零 LoadSync）→ [IO] Asset 读包/解码（Tag 记账归 Asset 面）→ Asset 侧状态机翻转 → [Game] LC-3 Update① 轮询 GetLoadState 消费 → FlipRecordState 镜像翻转（唯一写点）→ Ready 态 LC-3 调度 BeginIndexBuild + 注册期校验（0007 分派）；
- **激活与退役时序（LC-4 提交点驱动）**：SwapActiveSet（指针原子交换）→ AdvanceEpoch → EnqueueRetire(旧集) → 下一 Update③ LC-6 调度 DrainRetired（时序性出清：Unpin + 释放 + 代际递增）；
- **异步语义**：state 原子槽跨线程可见（THR-R03）；failure 与 Failed 翻转配对发布（Asset §3.1 同型契约）；镜像槽单写多读无撕裂；
- **热重载时序**：Asset 原子替换内容 + 版本+1 → 本叶经句柄代际感知——索引在新内容 Ready 点重建（LC-3 调度），查询下一访问起取新内容，切换契约不受影响；
- **销毁（StoreShutdown，被 LC-6 Shutdown 编排）**：激活表 Unpin → 退役窗关停特判出清（关停后无后续同步点，不再延迟，关停即出清）→ content/index 全部释放 → 代际槽最终递增（全部句柄失效，旧句柄查询返回失效，无悬垂）→ MemTag 逐项残留统计配合 Core §4.3 分配器自检（Tag=Localization）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 常驻字节超限 | 0x0012_0006 CapacityExceeded，拒绝登记 | 不影响既有实例；上层卸载低优先级表后重试 |
| 槽位超限 | 0x0012_0008 TableSlotExhausted，拒绝登记 | 同上 |
| 索引预建装载因子超限 / 键重复 | 0x0012_0007/0006 分派（执行编排归 LC-3，本叶分派具名码） | 拒绝该表注册；既有实例零影响 |
| 活动表/pending 表/退役窗表被 Release | Busy（Core 通用段 0x0001_0008）前置拒绝 | 切换提交与在途视图访问窗口内数据驻留结构性保证（audio ReleaseClip Busy 放行先例同构） |
| FlipRecordState from 态不匹配 | Conflict 状态错返回（CAS 防御路径） | 不崩溃；状态机穷举测试覆盖 |
| WriteFailureInfo 二次写入 | 拒绝（发布契约：此后不可变——Asset §3.1 同型） | Debug 断言 + 合规扫描项 |
| 装载失败（Asset 侧原因） | state 翻转执行归 LC-3；本叶 failure 槽位承接原因链落档（[Any] 可查） | 释放前可查失败；重试须先成功释放再重新登记 |
| 关停期退役窗未出清 | 关停特判：关停后无后续同步点，不再延迟，关停即出清（零残留） | 关停不阻塞（THR-R08/R09） |
| 稳态堆分配 >0 | MemTag 面板定位（Tag=Localization） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现零分配 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| RegisterTable/SettleRelease | O(登记表数)/O(1) 摊还 | 装配期/低频路径 |
| ReadRecordState/CurrentEpoch | O(1) 原子读，零分配 | [Any] 高频读面 |
| BeginIndexBuild | ≤5ms @10 万键表（一次性；分帧预建候选 = internal，LC2-R-2） | Ready 点执行，不计入帧预算 |
| SwapActiveSet/AdvanceEpoch/EnqueueRetire | O(链长)，≤0.5ms 提交总预算内（含 LC-4 编排面） | 提交点单帧段位 |
| DrainRetired | 摊还 O(窗口深度)（常态 ≤1） | 摊入 Update ≤10µs 每帧固定开销 |
| MirrorPublish/MirrorRead | O(结构大小) 拷贝；读侧无撕裂（低频状态读面，非查询热路径） | THR-R03 |
| 常驻 | ≤maxResidentBytesCap（默认 16MB，Tag=Localization） | LC-ARB-2=C |
| 稳态堆分配 | 0（读面路径；预分配池承接） | MEM-R05 |

- **热点**：CurrentEpoch 原子读（IsViewCurrent 比对消费面）、ReadRecordState、镜像读拷贝；
- **性能风险点**：①超大表（10 万键级）索引预建 spike（分帧预建候选 LC2-R-2，internal）；②镜像槽读侧重试循环退化（seqlock 型）——写频 ≤1 帧/次工况下重试概率≈0（LC2-R-1 选型权衡已登记）；
- **压测指标**：10 万键表预建 ≤5ms 一次性回归；1000 次连续切换退役窗出清零泄漏零残留；并发查询 × 提交 × Release 三方 TSAN 干净；30 分钟长跑 MemTag 速率表（Tag=Localization）稳态零堆分配。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（注册表为纯内存态；本地化表持久化归 Asset 持久化面——LocTableData 资源形态 + .kloc 子格式双登记 = LC-ARB-7 批处理工单，非本层产物，本叶不预设编号不回填 Asset 登记表）；
- 运行时加载关联：RegisterTable 内部 Load\<LocTableData\>（Asset 异步语义，LoadSync 零调用点；LocTableData = CPU-only 序列化数据块资源形态，解码产物即本叶 content 驻留源）；版本迁移器归属 Asset 面（A-ARB-5 方案 B 先例）；
- 本叶零文件 IO。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | RegisterTable→装载→Ready→预建→激活全链（幂等登记：同 Guid 同句柄）；SwapActiveSet/AdvanceEpoch/EnqueueRetire 提交链；DrainRetired 时序性出清（提交点不释放、延迟一同步点即出清——无引用判定条件依赖断言）；SetPinned(true)/Unpin 配对（ASSET-R03）；热重载索引重建 + 句柄不变 |
| 边界 | 常驻上限=1 时第二表拒绝（0006）；槽位上限=1 时第二表拒绝（0008）；装载因子 0.7 钳位边界（0.69 通过/0.71 拒绝分派）；退役窗深度=1 常态断言；epoch 递增单调性（回绕告警——加速模拟，对齐 Core 句柄回绕口径） |
| 异常 | 活动表 Release → Busy（0001_0008）；pending 目标表 Release → Busy；退役窗内旧表 Release → Busy；FlipRecordState from 不匹配 → Conflict；WriteFailureInfo 二次写入拒绝；预建键重复/索引段违约 → 0007 分派（与 Asset CorruptData 归因区分断言） |
| 并发 | [Any] ReadRecordState/CurrentEpoch/MirrorRead 与 [Game] 写面并发 TSAN 干净（单写多读验证）；镜像发布读侧无撕裂（seqlock/双缓冲两型实现均过——机制可替换性验证）；退役窗出清与在途视图竞态（断言提交帧内旧视图字节有效、出清后代际失效无悬垂访问路径——与 LC-4/LC-5 三叶分别落档，接缝契约不产生第二写点） |
| 性能 | 预建 ≤5ms@10 万键回归；提交链 ≤0.5ms 回归；稳态零堆分配探针（MemTag 速率表，Tag=Localization） |
| 集成 | 与 LC-3：镜像翻转口写权限单写者验证；与 LC-4：提交链四调用序（Swap/Advance/Enqueue/镜像）；与 LC-5：ActiveSetView 只读缝 + 代际比对；与 LC-6：StoreInit/StoreShutdown 编排与关停特判出清 |
| 合规 | 零 Scene/Renderer/ECS 符号（DEP-R11 + banned_edges）；LoadSync 零调用点（ASSET-R02 机读核对）；Asset Record 内部指针/cpuBlob 指针零持有扫描；零文件 IO 符号；零事件发布原语；零 std::thread（THR-R06）；MemTag 全量归属扫描（仅 Tag=Localization，无"借既有 Tag"表述残留）；零虚构 Core 设施扫描（LocaleGenerationSlot/退役窗均为模块自持——教训③） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| LC2-R-1 | **镜像槽发布机制实现期选型**（详设 §2.3/§2.5/§3.1 落名 = internal 实现期选型，契约面承诺 THR-R03 单写多读 + 读侧无撕裂不变）：seqlock 序号校验镜像 vs 双缓冲镜像 | A=seqlock（内存减半、写侧单次拷贝；读侧校验失败重读——镜像读面 GetSwitchState/QueryLocStats 为低频状态查询、写频 ≤1 帧/次，重试概率≈0）；B=双缓冲（读侧恒取完整槽零重试，但内存翻倍 + 槽指针翻转面） | LC-4 GetSwitchState、LC-6 QueryLocStats、LC-5（零感知）| 倾向 A（读面低频是决定性工况；B 留档——若未来镜像读面进热路径再评估。**internal 选型，两型实现均须通过 §8 无撕裂 TSAN 用例，契约面零改动**） |
| LC2-R-2 | 索引预建执行形态：一次性完成（当前）vs 分帧预建（超大表 spike 摊帧） | A=一次性（≤5ms@10 万键，装配期执行不计帧预算，实现最简）；B=分帧（spike 摊帧，但引入预建中间态与 Ready 判定复杂化） | LC-3 调度、详设 §6 风险点③ | 倾向 A（v1 万键级工况 spike 可接受；B 留作超大表工况演进项） |
| LC2-R-3 | 退役窗出清批处理粒度：每帧全量出清（当前）vs 有界配额（每帧 ≤N 表） | A=全量（窗口深度常态 ≤1，摊还开销可忽略）；B=配额（极端连续切换下限帧开销，但引入窗口积压与残量判定） | LC-6 Update③ 摊还预算 | 倾向 A |
| LC2-R-4 | Failed 态重载语义 | B：`Failed` 为终态，释放后重新登记 | LC-3 轮询面与调用方句柄 | 已裁定 B；LC3-R-2 联动裁定 A，失败表退出轮询。（工单原文见归档 MODULE3-LEAF-REVIEW.md §3-③） |

**既有工单分流状态对照（guardian 三清单终态口径，本叶不改判、仅对照登记）**：LC-ARB-1=A / LC-2=C / LC-3=A / LC-4=①A 已决议结项（归档 MODULE-BATCH-ARB11-19.md，2026-11-29）；LC-ARB-5 放行（登记类）；LC-ARB-6/7 文档维护批处理项（0x0012 段回填 / Asset 侧 .kloc 登记——本叶 §2/§7 只注记不回填）；LC-ARB-8 扩权出口登记（本叶禁止清单封口表内容热改写⑦）；LC-ARB-9 人工确认待办（本叶零感知）。
