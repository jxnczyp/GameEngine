# Streaming 叶子详设：ST-6 驻留策略面（residency_policy）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[streaming_module_detailed_design.md](../streaming_module_detailed_design.md) v1.2 §2.5 全部（含划界声明）/ §2.4 Cancel Dispatched 分支 / §4.2④ / §4.3 取消传播 / §4.4 关停段 / §5 表行 7 · 拆分唯一权威：[split_L1.md](split_L1.md) §3 ST6 行
> 决议归档：[MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)（工单包⑲：ST-4=A 类型擦除票据面——Unload 意图执行载体 = UnloadErased 同族入口）
> 依赖权威：[global_deps.md](../global_deps.md) v1.4 第 25 行 `streaming: [core, asset, profiler]` · 01 §3.1 · rules/engine_rules.yaml dag_edges——三处一致；缺边/冲突→登记 §9 工单，不自行回填
> 宪法锚点：ASSET-R03/MEM-R07（驱逐唯一权）· API-R03 · MEM-R01/R05 · THR-R01/R06/R08/R09 · DEP-R01/R02 · 01 §5.1 规则 4
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈180 行（策略存储/校验/热更 ~60、releaseOnCancel Unload 意图路径 ~60、关停段供数与 Pinned 保护判定 ~40、供数接口 ~20；**≤500 达标，零豁免**——超限登记 §9 工单，不自行切割）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审 |
| ST-RE-R1 | 已执行（批处理闭合，2026-11-29） | guardian 批处理裁定（依据 guardian 评审报告 2026-11-29）：A 口径（0 恒非法 + 缺省 = 初始未设置态）落定；顶层详设 §2.5 勘误已回填（注记「勘误 ST-RE-R1（批处理，2026-11-29）」落账——字段注记与 SetResidencyPolicy 校验两处表述并存歧义消除），本项闭合；本叶正文零改动（A 口径即 §9 原倾向，已按该口径登记编码语义注记同步） |

---

## 1. 模块定位与边界

### 1.1 单一职责

ResidencyPolicy 的存储、校验与意图映射执行——dispatchPerTick 覆盖、completeAsPinned/releaseOnCancel 语义承载；驻留影响的**唯一通道 = Asset 既有契约面意图提交**。策略存储自持（纯策略值），零账本。

### 1.2 做什么 / 不做什么

- **做**：
  - 策略存储与热更（SetResidencyPolicy 参数校验：dispatchPerTick=0 → 0x0013_0005 拒绝生效、保留上一策略——**不影响在途批次**；覆盖缺省语义的表述歧义裁定见 §9 ST-RE-R1——已按 A 口径闭合，2026-11-29）；
  - 策略值供数（覆盖值供 ST-8→ST-4 预算切片使用——ST-8 预算调度落位的供数端）；
  - releaseOnCancel=true 时 Dispatched 态取消的 **Unload 意图提交**（经 Asset UnloadErased 同族入口以类型擦除票据提交——ST-4=A 回执形态；**仅临时态，Pinned 资源不动**——ASSET-R03）；
  - 关停段（THR-R09）Dispatched 停止跟踪 + Unload 意图提交供数（经 ST-8 编排调用）；
  - Pinned 保护判定（Unload 意图提交前的派发时 Pinned 映射标记核对——Pinned 项零 Unload 意图提交）。
- **不做**：**驱逐执行**（唯一权归 Asset LRU——ASSET-R03/MEM-R07）；自持 LRU/显存驻留账本（零复制 Asset 状态机与 LRU 序）；Pinned 拒绝/冲突处置（Asset §5 既有面）；运行时解常驻（Unpin 恒 NotSupported 为 Asset 禁令，零绕行面、不自建解常驻通道）；派发时 Pinned 映射执行（在派发调用点 [Game] = ST-4 承载，本叶仅供策略值）；ResidencyStats 读取面（Asset 侧契约，本叶零缓存）。

### 1.3 允许依赖

- 模块内：ST-1（契约类型）；ST-3（票据读取——经参数传入其公共读面，层内单向消费）；被 ST-2/ST-8 单向消费；
- 模块级：**Asset**（UnloadErased 同族入口意图提交——DAG 合法边内）；**Core**（原子原语）——依赖面以三处权威源为准（文头）；零 Scene/Math/RAHI/Renderer 等无边模块符号。

### 1.4 禁止依赖 / 禁止调用清单

- Asset LRU/账本/驱逐面符号（MEM-R07——驱逐执行唯一权归 Asset）；Asset Pinned 冲突处置面（Asset §5 既有面，零本面复制）；
- Unpin/解常驻任何绕行原语（Asset 运行时禁令同源）；自建 LRU/驻留账本数据结构；
- 文件读写原语（零自有 IO）；Asset loaders/importers 实现头（API-R02）；
- Renderer/Animation/Scene 符号（01 §5.1 规则 4）；事件发布面（RegisterEvent/Publish 调用点 = 0，ST-8=A）；线程/Job 符号（THR-R06，ST-3=A）；阻塞等待调用（THR-R08）；直接 new/delete（MEM-R01）。

---

## 2. 对外公开 API 契约

> 本叶为**模块内消费面**（被 ST-2 转发承接、ST-8 ④ 段/关停段编排调用），零跨模块对外签名（对外签名 SetResidencyPolicy = ST-1 契约面 v1-evolving，实现落位经 ST-2 转发）。Asset 接缝仅引用 Asset 详设 v1.3 已回填/在档契约（UnloadErased 同族入口），零虚构签名。

```
// ── 策略存储与热更（[Game]）──
fn ApplyPolicy(ResidencyPolicy) -> ErrorCode
    // [Game]；ST-2 SetResidencyPolicy 转发落位点：参数校验（dispatchPerTick=0
    //  → 0x0013_0005 拒绝生效、**保留上一策略**——策略热更失败不影响在途批次；
    //  0 恒非法口径 = ST-RE-R1 勘误闭合，2026-11-29）；
    //  校验通过 → 策略快照原子替换（[Game] 单写者写、ST-8 读，形态见 §9 ST-RE-R2）

fn EffectiveDispatchBudget(configValue: u32) -> u32
    // [Game]；ST-8 tick ③ 段预算决定供数端：策略覆盖值优先，缺省沿用 StreamConfig
    //  dispatchPerTick（覆盖缺省语义 = ST-RE-R1 A 口径已闭合——「缺省」= 未调用
    //  SetResidencyPolicy 的初始态沿用 StreamConfig 值，顶层 §2.5 勘误已落账）

// ── Unload 意图提交（releaseOnCancel 路径；[Game]）──
fn SubmitUnloadIntentOnCancel(ticket: ErasedLoadHandle, BatchRef) -> ErrorCode
    // [Game]；ST-8 命令结算点（Cancel Dispatched 分支）调用：releaseOnCancel=true →
    //  Pinned 保护判定（ST-4 派发时 Pinned 映射标记核对——Pinned 项零提交）→
    //  经 Asset UnloadErased 同族入口以类型擦除票据提交（ST-4=A 回执形态，
    //  零类型信息回流）；Asset 侧继续/终止执行由 Asset 既有契约语义决定——
    //  streaming 不宣称可中断 Asset 加载、不虚构取消原语（顶层 §4.3 口径）

// ── 关停段供数（THR-R09；[Game]）──
fn ShutdownUnloadPass(span<DispatchedTicketRef>) -> 统计摘要
    // [Game]；ST-8 关停段编排调用：Dispatched 项停止跟踪 + 逐项 Pinned 保护判定 +
    //  Unload 意图提交（仅临时态，Pinned 资源不动——ASSET-R03）；返回提交统计
    //  （诊断产物）；零阻塞等待（THR-R08）——Asset 侧异步执行，本面零等待回执
```

- **线程约束（逐 API，THR-R01）**：全部签名 = [Game]（策略热更/意图提交/关停供数全在 [Game] tick 或关停段内）；无 [IO]/[Worker]/[Any] 面（策略读侧 = ST-8 [Game] 供数，零 [Any] 查询面）。
- **ABI 稳定标记**：ResidencyPolicy = v1-evolving（只增，API-R03；ST-1 契约面唯一声明）；SetResidencyPolicy 对外签名细节 = v1-evolving（顶层 §2.7）；本叶模块内签名 = internal；Asset UnloadErased 同族入口 = Asset v1.3 §2.2 增补面（v1-evolving 只增通道，Asset 既有 v1-frozen 签名零触碰）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **策略存储（自持，纯策略值）**：当前生效 ResidencyPolicy 快照（原子替换语义——[Game] 单写者写、ST-8 tick ③ 段读）；零 LRU、零驻留账本、零 Asset 状态镜像（真值源单一性——账本/LRU 序唯一在 Asset）；
- **Pinned 映射标记**：派发时 Pinned 映射的核对标记（ST-4 映射时随票据落 ST-3 ItemRecord 侧记录位）——本叶零独立 Pinned 账本（核对以派发映射标记为准，防双真值源）；
- **生命周期**：策略快照自 Init 缺省态起存续（零覆盖 = StreamConfig 值生效——ST-RE-R1 A 口径：缺省 = 未调用 SetResidencyPolicy 的初始态）→ SetResidencyPolicy 热更原子替换 → Shutdown 后随模块释放；策略热更不影响在途批次（拒绝生效保留上一策略；生效即对后续派发生效）；
- **指针/引用约束**：Unload 意图提交仅持票据值语义引用（零 Asset 内部指针——API-R02）；零渲染/动画/场景状态引用（01 §5.1 规则 4）；零 Asset LRU/账本任何引用形态；
- **内存**：策略快照 + 标记位（Tag=Streaming 口径，经 Core 堆面）；全路径稳态零堆分配（MEM-R05）。

---

## 4. 关键时序流程（初始化 / 更新 / 异步 / 销毁）

- **初始化**：无独立初始化时序（策略快照以 StreamConfig 缺省值就绪；ResidencyPolicy 零设置 = 全缺省语义——ST-RE-R1 A 口径：缺省 = 初始未设置态）；
- **每帧评估时序**（[Game]，ST-8 tick ④ 段）：EffectiveDispatchBudget 供数（ST-8 ③ 段前置决定预算）→ 驻留水位评估（零自持账本——意图面经 Asset 契约提交；评估仅策略值/派发 Pinned 映射水位核对，零驱逐判定）；
- **取消传播时序**（[Game]，ST-8 命令结算点）：Cancel（Dispatched 态）→ releaseOnCancel=true → SubmitUnloadIntentOnCancel（Pinned 保护 → UnloadErased 意图提交）；releaseOnCancel=false → 仅停止跟踪零意图提交（对照组语义）；
- **异步**：Unload 意图提交后 Asset 侧执行为异步（Asset 契约语义）；本面零等待回执（THR-R08）、零完成通知（ST-8=A 零事件面）；
- **销毁**（[Game]，THR-R09 关停段）：ShutdownUnloadPass（Dispatched 停止跟踪 + Pinned 保护判定 + Unload 意图提交）→ 策略快照释放；全部 Asset 交互在 Asset Shutdown 前完成（关停段零越序）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 驻留策略参数非法（dispatchPerTick=0——0 恒非法，ST-RE-R1 闭合口径） | 0x0013_0005 拒绝生效，**保留上一策略** | 策略热更失败不影响在途批次；上层修正重提 |
| Unload 意图提交被 Asset 拒绝（Pinned 冲突等 Asset §5 既有面） | 计数登记不重试（处置形态见 §9 ST-RE-R3）；Pinned 项前置保护判定已零提交 | Asset 侧裁决权威；本面零重试零降级、零冲突处置复制 |
| 票据失效（Asset 侧代际失效）后 Unload 意图提交 | 跳过该项 + 诊断计数（不伪造提交成功） | MEM-R04 结构性消灭兜底 |
| 关停期 Unload 提交异常 | 逐项隔离计数（关停不阻塞——THR-R08/R09），诊断产物落账 | 关停段继续，不崩溃 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| EffectiveDispatchBudget | O(1)（快照读） | tick ③ 段前置供数 |
| ApplyPolicy | O(1)（校验 + 快照原子替换） | 热更低频路径 |
| SubmitUnloadIntentOnCancel / ShutdownUnloadPass | O(1)/项 + Asset 入队开销（不在本叶预算内） | Pinned 保护判定 O(1) |
| 全路径堆分配 | 稳态 0 | MEM-R05 |
| 主线程阻塞增量 | 0（Unload 意图提交后零等待） | THR-R08 |

- **热点**：无高频热点（策略热更/取消传播均为低频路径）；**复杂度**：全操作 O(1)/项；
- **压测指标**：取消风暴（1000 项）中 releaseOnCancel=true 路径 Unload 意图提交计数与 Asset 契约面意图登记对账一致；30 分钟长跑零泄漏；策略热更风暴（每帧 1000 次 SetResidencyPolicy）TSAN 干净、零在途批次扰动。

---

## 7. 序列化/持久化规则

- 无自有持久化（ResidencyPolicy 为装配期运行时配置，由 App 装配层提供，无落盘契约）：零 schemaId、零迁移器、零版本头；零 .guid 元文件操作；流式块索引归 Asset 持久化面（顶层 §7 口径——本面零索引读取零缓存）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | **SetResidencyPolicy 生效路径正向用例（顶层 R2/建-1 落位）**：① dispatchPerTick 覆盖生效断言——策略设置后下一 Update 恰按覆盖值派发（非沿用 StreamConfig 值，两项计数逐帧对账）；② releaseOnCancel=true 时 Dispatched 批次 Cancel 后 Unload 意图提交断言（经 Asset 契约面意图登记对账；releaseOnCancel=false 对照组断言不提交 Unload 意图）；completeAsPinned 映射后 Asset LoadFlags Pinned 到位（经 Asset GetLoadState/ResidencyStats 对账——映射执行面在 ST-4，本面供数核对） |
| 边界 | 策略零设置 = StreamConfig 缺省语义（ST-RE-R1 A 口径：缺省 = 初始未设置态沿用 StreamConfig 值）；连续热更最后一次生效；Pinned 项 Cancel 零 Unload 意图提交（ASSET-R03 保护断言）；关停段 Pinned 项同样零提交 |
| 异常 | dispatchPerTick=0 → 0x0013_0005 拒绝生效且**上一策略保留**（在途批次不受扰动断言；0 恒非法 = ST-RE-R1 闭合口径）；Unload 提交被 Asset 拒绝 → 计数登记不重试；票据失效项跳过 + 诊断计数 |
| 并发 | SetResidencyPolicy 热更与 ST-8 EffectiveDispatchBudget 读并发（快照原子替换，TSAN 干净）；热更与在途批次零扰动（策略变更前后派发计数连续） |
| 合规 | **零渲染/动画状态符号扫描**（01 §5.1 规则 4）；**Asset LRU/账本/驱逐面符号 = 0**（MEM-R07 驱逐唯一权扫描）；Unpin/解常驻绕行原语 = 0；自建 LRU/驻留账本结构 = 0；Asset Pinned 冲突处置面复制 = 0；类型化 `AssetHandle<T>` = 0（票据面唯一性）；零自有 IO 符号；零线程/Job 符号（THR-R06）；零事件发布面（ST-8=A）；阻塞等待 = 0（THR-R08）；直接 new/delete = 0（MEM-R01） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| ST-RE-R1 | **覆盖缺省语义歧义（顶层 §2.5 表述核对）**：ResidencyPolicy.dispatchPerTick 注记"缺省沿用 StreamConfig"与校验"dispatchPerTick=0 → 0x0013_0005"并存——"缺省"的表达形态需裁定：0 恒非法 + 缺省 = 未调用 SetResidencyPolicy 的初始态（当前实现口径）vs v1-evolving 字段面新增显式哨兵/Option 字段（只增通道，API-R03） | A=0 恒非法 + 缺省 = 初始未设置态（零字段面变更）；B=新增显式哨兵/Option 字段（表达显式，但 v1-evolving 面提前扩张） | ST-2 SetResidencyPolicy 转发、ST-8 预算决定、顶层 §2.5 文本勘误 | ✅ **已执行（批处理闭合，2026-11-29）**：guardian 批处理裁定 = A 口径（依据 guardian 评审报告 2026-11-29）；顶层详设 §2.5 勘误已回填（字段注记与 SetResidencyPolicy 校验两处表述并存歧义消除，注记「勘误 ST-RE-R1（批处理，2026-11-29）」落账），本项闭合——原倾向 A 即落定值，零字段面变更、零宪法/冻结面触碰 |
| ST-RE-R2 | 策略热更原子形态：快照整体原子替换（当前口径）vs 分字段原子写 | A=快照替换（读侧一致性强——ST-8 单帧内见单一完整策略）；B=分字段写（粒度细，但存在帧内混合态策略窗口） | ST-8 ③ 段预算决定、releaseOnCancel 判定一致性 | 倾向 A（帧内策略一致性优先；策略为三字段小结构，替换成本可忽略） |
| ST-RE-R3 | Unload 意图提交被 Asset 拒绝的处置：计数登记不重试（当前口径）vs 帧内有限重试 | A=登记不重试（Asset 裁决权威——拒绝多为 Pinned 语义内建态，重试无意义）；B=有限重试（对瞬时态拒绝兜底，但引入 Asset 语义猜测面） | Asset §5 既有面划界、取消风暴统计口径 | 倾向 A（零 Asset 语义猜测、零冲突处置复制；拒绝谱系实证若显示瞬时态类拒绝，再提请 B——不预设 Asset 拒绝谱系结论） |
