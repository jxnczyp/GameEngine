# Localization 叶子详设：LC-5 文本与资源变体检索核心（loc_query）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> 上位文档：[localization_module_detailed_design.md](../localization_module_detailed_design.md) v1.2 · 拆分：[split_L1.md](split_L1.md) §3 LC-5 行（权威叶子表）
> 依赖权威源核对（2026-11-29）：global_deps.md `localization: [core, asset, profiler]` / engine_rules.yaml dag_edges 行 / banned_edges DEP-R11 行——三处一致在位，**无缺边、无冲突，无需登记边回填工单**；本叶 **Asset/Profiler/ECS 符号零引用**（零打点调用——GetTextFormat 采样式 Zone 调用点归 LC-6 观测面由调用侧包裹，本叶为纯查询面）。
> 决议内化（工单包⑱，归档 MODULE-BATCH-ARB11-19.md，2026-11-29）：**LC-ARB-1=A**（查询结果为值语义输出，到实体/UI/场景的应用归消费方经服务注入承接——本叶零呈现应用面）· **LC-ARB-2=C**（查询输出驻留调用方 FrameArena，Arena 分配不另记账——查询路径稳态零堆分配 MEM-R05；本叶自有预分配面若有记 Tag=Localization）· **LC-ARB-3=A**（本叶零写侧——对 LC-2 代际槽纯读侧无锁比对，与 [Game] 提交竞态经时序性出清 + 视图有效期契约结构性消解）· **LC-ARB-4=①A**（本叶零事件发布原语、零感知轮询通道——事件订阅归消费方）。**LC-ARB-4② 未决议项（GetText 查询线程放宽 [Game]→[Any]）登记落位本叶（§9 LC5-R-1），本层不裁决、维持 [Game] 默认表述**。表状态翻转/宽限窗口径：本叶为纯读侧——视图有效期契约 = issuing 时刻帧序号锚定（发出帧当帧内有效，非消费时点帧界）+ 提交帧内旧表驻留（延迟一同步点时序性出清，LC-3=A 终态）；多字节镜像：本叶零镜像消费（GetSwitchState/QueryLocStats 归 LC-4/LC-6）。
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈320 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

对已发布只读不可变数据面（详设 §3.2 契约）的**无锁查询面**：GetText 拷贝路径（arena 驻留）、GetTextView 零拷贝票据、IsViewCurrent 代际比对、GetTextFormat 最小 {n} 单层槽位替换、QueryLocalizedGuid 变体映射、回退链逐级查找、miss/fallbackHit/fmtPlaceholderMiss 计数宿主。与切换编排零共享可变状态（读写分治——split_L1 §1 断层 5）。

### 1.2 做什么 / 不做什么

- **做**：GetText（哈希查找 + ≤256B 文本 arena 拷贝；回退链逐级；全链未命中 → 0x0012_0001 TextNotFound + missCount——**合法领域结果非告警级**，三向区分口径 0001/0003/通用段 NotFound）；GetTextView（[Any] 零分配零拷贝；**issuing 时刻帧序号内部捕获**——视图有效期锚定发出时点所在帧，非消费时点帧界；DEBUG 跨切换点缓存使用计数告警，RELEASE 契约依赖调用方纪律）；IsViewCurrent（epoch 与 LC-2 LocaleGenerationSlot 无锁比对；过期 false——字节仍有效至退役窗出清，**契约性旧值非悬垂**）；GetTextFormat（{n} 槽位 n∈[0,15]；槽位越界 = 占位符原样保留 + fmtPlaceholderMissCount——合法降级非 Err，API-R04 经统计面暴露不静默；**ICU 类复数/选择器方案 = LC-ARB-8① 扩权封口，不自行实现**）；QueryLocalizedGuid（映射段命中 → 变体 GUID isVariant=true + 回退链逐级；未命中 → canonical 原样返回 isVariant=false 合法领域结果；**只输出 GUID 不执行加载**——变体资源加载由消费方经 Asset 异步链路完成，ASSET-R01/R02 GUID 单一引用面）；回退链逐级查找原语；查询路径稳态零堆分配（MEM-R05：输出驻留调用方 FrameArena / 零拷贝视图）；查询侧降级表达（0x0012_0002 TableNotReady——目标表未 Ready）；计数宿主（汇集归 LC-6，本叶不反向调用）。
- **不做**：表数据持有（经 LC-2 ActiveSetView 只读缝取只读视图；**禁跨切换点缓存视图；content/index 内部指针逃出 Record 边界 = 详设 §3.1 禁持条款**）；索引构建（LC-2，只读使用不重建）；切换排定与提交（LC-4）；装配校验（LC-3）；Zone 打点调用（LC-6 观测面）；查询结果的呈现应用（UI/实体应用归消费方——LC-1=A）；LC-ARB-4② 放宽裁决（登记评估，本层不裁决）。

### 1.3 允许依赖

- 层内：LC-1（LocTextView/LocArg/LocalizedRef 值类型/ValidateKey 判定原语/错误码映射）、LC-2（代际校验 + 只读视图唯一数据供给缝——ActiveSetView/CurrentEpoch/ReadRecordState 消费面）；
- 模块级：Core（FrameArena、哈希求值原语面）。**Asset/Profiler/ECS 符号零引用**。

### 1.4 禁止依赖 / 禁止调用清单

- LC-3/LC-4/LC-6 内部符号（查询与装配/切换/生命周期互不感知；计数经观测面汇集约定，不反向调用）；LC-2 content/index 内部指针逃出只读视图边界（§3.1 禁持条款）；
- Scene/Renderer/ECS 一切符号（DEP-R11 宪法字面禁令 + banned_edges 机读条目——零实体标识字段）；RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor（无边即禁全集）；
- 查询路径任何堆分配（稳态 MEM-R05；索引只读使用不重建）；跨切换点视图缓存；文件 IO 原语；事件发布原语；ICU 类格式化符号（LC-ARB-8①）；字体渲染/文本整形/Bidi 符号（详设 §1.2 禁项——只产出 UTF-8 字节串）。

---

## 2. 对外公开 API 契约

> 本叶为模块内消费面（GetText/GetTextView/IsViewCurrent/GetTextFormat/QueryLocalizedGuid 经模块门面与 LC-1 LocSys 接口锚点对外；回退链原语与计数宿主为 internal 面）。签名记法 = Core §2 伪签名约定，零实现代码。

```
// ── 文本检索（v1-frozen 签名实现锚点）──
fn GetText(TextKey key, FrameArena& arena) -> Result<LocText>
                                                // [Game]（arena 契约约束，调用点为游戏逻辑帧内；
                                                //  跨线程自带 arena 调用形态放宽 = LC-ARB-4② 评估
                                                //  登记面 §9 LC5-R-1，v1 维持 [Game] 默认——对齐
                                                //  navigation FindPath arena 口径，引用已核对放行
                                                //  状态）；O(哈希查找) + O(文本长度) 拷贝；回退链
                                                //  逐级查找；全链未命中 → 0x0012_0001 TextNotFound
                                                //  + missCount（合法领域结果非告警级）
fn GetTextView(TextKey key) -> Result<LocTextView>
                                                // [Any]；O(哈希查找) 零分配零拷贝；视图有效期锚定
                                                //  issuing 时刻帧序号（发出时点所在帧，非消费时点
                                                //  帧界——[Any] Worker Job 跨帧边界场景与 navigation
                                                //  FindPath「输出驻留调用方 arena 帧末失效」同口径）；
                                                //  **禁跨切换点缓存：LanguageChanged 后必须重新查询**
                                                //  （DEBUG 跨切换点使用计数告警；RELEASE 契约依赖
                                                //  调用方纪律）；目标表未 Ready → 0x0012_0002
fn IsViewCurrent(LocTextView view) -> bool      // [Any]；view.epoch 与 LC-2 CurrentEpoch 无锁比对
                                                //  （单写多读原子槽，无锁校验）；过期返回 false
                                                //  （字节仍有效至退役窗出清——契约性旧值非悬垂）

// ── 格式化（v1-frozen 签名实现锚点）──
fn GetTextFormat(TextKey key, span<const LocArg> args, FrameArena& arena) -> Result<LocText>
                                                // [Game]；最小 {n} 单层槽位替换（n ∈ [0,15]）；
                                                //  槽位越界 = 占位符原样保留 + fmtPlaceholderMissCount
                                                //  （合法降级非 Err——API-R04 不静默经统计面暴露；
                                                //  参数越界语义默认表述归属 = LC-ARB-5① 登记项，
                                                //  本叶不裁决）；ICU 类方案 = LC-ARB-8① 扩权封口

// ── 资源变体映射（v1-frozen 签名实现锚点）──
fn QueryLocalizedGuid(Guid canonical) -> Result<LocalizedRef>
                                                // [Any]；O(哈希查找)；当前语言表映射段命中 → 变体
                                                //  GUID（isVariant=true）+ 回退链逐级；未命中 →
                                                //  canonical 原样返回（isVariant=false，合法领域
                                                //  结果非错误）；**只输出 GUID 不执行加载**

// ── 内部原语（internal 面）──
fn LookupWithFallback(TextKey key, ActiveLocaleView active) -> LookupResult
                                                // [Any]；回退链逐级查找：active.primary → chain 逐级；
                                                //  主表/链级未 Ready 跳过判定与 LC-2 ReadRecordState
                                                //  消费衔接；全链穷尽 → Miss（0001 语义承载）
计数宿主：missCount / fallbackHitCount（查询侧命中） / fmtPlaceholderMissCount
                                                // 本叶宿主自持计数器（池面零堆分配）；汇集归 LC-6
                                                //  ReadQueryCounters 拉取（本叶不反向调用）
```

- **线程约束**（THR-R01 逐 API）：GetText/GetTextFormat = **[Game]**（arena 契约约束；放宽评估 = LC-ARB-4② 登记面 §9 LC5-R-1，不预设）；GetTextView/IsViewCurrent/QueryLocalizedGuid/LookupWithFallback = **[Any]**（只读不可变数据面——详设 §3.2 不可变性契约：content Ready 发布点后只读零写入，查询路径无锁；与 [Game] 提交竞态经视图有效期契约 + 时序性出清结构性消解）。跨线程调用未标注接口需走消息队列（THR-R01）。
- **ABI 稳定标记**：GetText/GetTextView/IsViewCurrent/GetTextFormat/QueryLocalizedGuid 签名、LocTextView/LocArg/LocalizedRef/TextKey POD 布局与语义、0x0012 段编号 = **v1-frozen**；查询 API 新增重载 = v1-evolving（只增）；键哈希算法选型、槽位替换实现形态 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
查询侧自有状态（零堆分配池面）：
  missCount / fallbackHitCount / fmtPlaceholderMissCount 计数器   // 计数宿主，LC-6 拉取汇集
  DEBUG 构建跨切换点视图使用审计计数器                             // RELEASE 零开销面
  （上述全部 Tag=Localization 或栈面——LC-ARB-2=C；Arena 分配不另记账）
```

- **所有权**：本叶零数据持有——表数据唯一 Owner = LC-2；本叶仅经 ActiveSetView 只读缝访问（LC-2 约定面唯一合法出口形态）；计数宿主归本叶；
- **生命周期**：LocText 输出驻留调用方 FrameArena（MEM-R02 帧内重置、帧末失效——与切换天然无生命周期耦合）；LocTextView 有效期 = issuing 帧当帧内 + 旧表延迟释放一同步点驻留（提交帧内旧视图字节必然有效，无撕裂窗口）；TextKey/LocArg.Str 为调用帧内借视图（API-R01）；
- **指针/引用约束**：content/index 内部指针禁逃出 Record 边界（只经只读视图访问）；**禁跨切换点缓存 LocTextView**（详设 §3.1 禁持条款 + §2.3 契约②——对照 audio deviceName 禁跨 Query 缓存放行先例）；禁持 Entity/组件/场景对象引用任何形态（DEP-R11——输出结构零实体标识字段）；禁持 Asset Record 内部指针/cpuBlob 指针；跨帧缓存 GetText 输出禁止（arena 帧末失效）；
- **内存**：查询路径稳态零堆分配（MEM-R05——输出驻留调用方 arena / 零拷贝视图；索引只读使用不重建）。

---

## 4. 关键时序流程

- **初始化/销毁**：本叶无自有 Init/Shutdown（计数宿主随 LC-6 Init 预分配面就位；关停随 LC-2 StoreShutdown 数据面释放自然终止，计数器随模块消亡，零排空项）；
- **拷贝查询时序（GetText，[Game]）**：ValidateKey（非法键短路 0004）→ LookupWithFallback（primary → chain 逐级；级未 Ready 经 ReadRecordState 判定跳过 + fallbackHitCount）→ 命中 → 文本字节拷贝至调用方 arena → 返回 LocText；全链穷尽 → 0001 + missCount；
- **零拷贝查询时序（GetTextView，[Any]）**：ValidateKey → LookupWithFallback → 命中 → 构造 LocTextView{text, epoch=CurrentEpoch()}（**帧序号由本叶查询时点内部捕获，不入契约结构——DEBUG 审计用**）→ 返回票据；IsViewCurrent 消费面另行无锁比对；
- **格式化时序（GetTextFormat，[Game]）**：GetText 等价查找 → 单遍扫描 {n} 占位符（n∈[0,15]）→ 槽位参数替换写入 arena → 越界槽位占位符原样保留 + fmtPlaceholderMissCount；
- **变体映射时序（QueryLocalizedGuid，[Any]）**：映射段哈希查找 → 命中变体 GUID（isVariant=true）/ 回退链逐级 / 穷尽 → canonical 原样（isVariant=false）——零加载动作；
- **与切换竞态时序（结构性消解，无锁面）**：[Any] 视图查询 × [Game] 提交（LC-4 SwapActiveSet/AdvanceEpoch）× [Game] Release Busy 守卫三方——提交帧内旧表驻留（延迟一同步点出清）+ 视图 issuing 帧界契约，无悬垂窗口；
- **每帧更新**：本叶无 Update 段（计数被动累积，LC-6 Update③ 拉取）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 键全链未命中（回退链穷尽） | 0x0012_0001 TextNotFound + missCount 计数 | **合法领域结果非告警级**（三向区分口径：通用段 NotFound=实体/资源缺失、0003=语言维度可用性缺失、0001=键维度拓扑未命中）；上层展示策略归上层 |
| 目标表未 Ready 即查询 | 0x0012_0002 TableNotReady | 上层等待 Ready 后重试；无排队自动接续（audio ClipNotReady 拒绝语义放行先例同构） |
| 空键/超长键 >256B | 0x0012_0004 InvalidKey（ValidateKey 入口短路，零哈希开销） | — |
| 槽位参数越界（GetTextFormat） | 占位符原样保留 + fmtPlaceholderMissCount 计数 | 合法降级非 Err；统计面暴露（API-R04 不静默）；参数越界语义归属 = LC-ARB-5① 登记项不裁决 |
| 过期视图使用（跨切换点） | IsViewCurrent=false；DEBUG 计数告警；RELEASE 字节仍有效（退役窗内）但内容为旧值——契约依赖调用方纪律 | 延迟释放窗结构性消灭悬垂；审计用例 §8 |
| 回退链级缺失（查询期） | 跳过该级继续下一级 + fallbackHitCount（查询侧命中计数） | 不阻断查询 |
| 稳态堆分配 >0（查询路径） | MemTag 面板定位（Tag=Localization；Arena 分配不另记账） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现零分配 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| GetTextView | ≤200ns @万键表（O(1) 哈希，零分配零拷贝） | PERF-R02 Game 线程 8ms 预算内单次占比 ≤0.0025%；UI 高频路径主形态 |
| GetText 拷贝 | ≤1µs（哈希 + ≤256B 文本 arena 拷贝） | — |
| GetTextFormat | ≤2µs（≤4 参数槽位替换） | — |
| QueryLocalizedGuid | ≤100ns（映射段哈希） | — |
| IsViewCurrent | O(1) 原子比对，零分配 | — |
| 查询路径堆分配 | 稳态 0（MEM-R05） | — |

- **热点函数**（详设 §6 对齐）：键哈希求值（TextKey 入口）、开放寻址哈希查找、arena 文本拷贝、IsViewCurrent epoch 比对；
- **性能风险点**：①键哈希碰撞链退化（开放寻址 + 装载因子 0.7 上限由 LC-2 注册面守卫；键哈希算法与资产端索引段一致性约束 = LC5-R-2 登记项）；②高频 UI 零拷贝视图跨切换点缓存误用（DEBUG 审计计数 + §2.3 契约明文；UI 消费承接归 LC-1=A 服务注入）；
- **压测指标**（进入回归基准，与 06 §3 机制联动）：万键表 ×100 万次/秒 GetTextView 中位 ≤200ns；并发查询 × 切换 × Release 三方 TSAN 干净；30 分钟长跑查询路径稳态零堆分配（MemTag 速率表，Tag=Localization）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（零文件 IO——查询为纯内存只读面）；键哈希在子格式内固化（资产端预计算索引段——.kloc 子格式登记归 LC-ARB-7 Asset 侧批处理），**运行时仅对 TextKey 入参求哈希一次**；键匹配字节精确（无大小写折叠/Unicode NFC 归一化——归一化策略 = LC-ARB-5② 登记项，本叶不裁决）；文本编码 = 表内字节 UTF-8 单一编码（无运行时转码面）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | GetText 拷贝路径 arena 驻留与帧末失效；GetTextView 零拷贝票据构造（epoch = 发出时活动代际）；GetTextFormat 槽位替换 golden（含字符串/整数/浮点参数，n∈[0,15] 全槽位）；QueryLocalizedGuid 命中变体/未命中回退 canonical（isVariant 两分支）；回退链逐级 golden（单表/两级/三级对账）；热重载后查询取新内容（ASSET-R05 代际感知） |
| 边界 | 空键/255B/256B/257B 键长钳位（0004 仅 >256B 拒绝）；n=0/n=15 边界槽位；n=16 越界（占位符原样保留 + 计数）；空回退链（仅主表）；映射段缺省表（resMap 可选段缺失 → 全链 canonical 直返） |
| 异常 | 全链未命中 → 0001（**与 0003、通用段 NotFound 三向区分断言**）；表未就绪查询 → 0002；非法键 → 0004；槽位越界降级断言（占位符保留 + fmtPlaceholderMissCount 对账）；过期视图 IsViewCurrent=false（契约性旧值非悬垂——退役窗内字节仍可读断言） |
| 并发 | [Any] GetTextView 与切换提交竞态 TSAN 干净（LocaleGenerationSlot 单写多读原子槽验证：**提交帧内旧视图字节有效 + IsViewCurrent 提交后即 false——§2.3 契约②双断言**）；GetTextView issuing 帧界锚定（**Worker Job 跨帧边界场景：视图有效期按发出时点捕获帧序号判定，非消费时点帧界**——对齐 navigation FindPath 同口径）；热重载与在飞查询竞态（代际感知零撕裂）；计数器多线程累积一致性（[Any] 查询面计数原子性） |
| 性能 | §6 压测项进回归基准（万键 ×100 万次/秒 ≤200ns 中位）；查询路径稳态零堆分配探针 |
| 合规 | **零实体标识字段扫描**（查询输出结构内无 entity/id 引用字段——DEP-R11）；零 Scene/Renderer/ECS 符号 + 零 Asset/Profiler 符号（无边即禁全集扫描）；零字体渲染/文本整形/Bidi 符号；零 ICU 类格式化符号（LC-ARB-8① 封口）；零事件发布原语；零文件 IO 符号；跨切换点视图缓存禁用 DEBUG 审计回归；零堆分配探针（Arena 分配不另记账口径验证） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| LC5-R-1 | **LC-ARB-4② GetText 查询线程放宽 [Game]→[Any]**（工单包⑱未纳入本批决议，随叶子拆分评估登记落位叶 = 本叶） | A=维持 [Game]（当前默认表述——arena 契约约束调用点为游戏逻辑帧内，依赖面最小，零 Core 冻结面核对项）；B=放宽 [Any]（Worker Job 自带 arena 调用形态——**须先核对 Core FrameArena 契约面是否承诺跨线程使用（冻结面核对项），并评估 arena 线程归属责任转移**） | 模块 §2.4 签名线程标注（v1-frozen 面）、Core FrameArena 契约面 | **不预设结论**（B 涉 Core 冻结面核对与本模块 v1-frozen 签名线程标注修订——宪法/冻结面触碰不预设；A 为 v1 默认表述维持）。交 guardian 收集为权衡工单 |
| LC5-R-2 | 键哈希算法选型（详设 §2.7 internal 面）：**约束 = 哈希算法须与 .kloc 索引段资产端预计算算法一致**（详设 §7——子格式内固化为索引段，运行时仅对入参求哈希一次） | A=算法随 .kloc 子格式登记在 Asset §7 落账时一并固化（单一权威点，资产端与运行时零漂移）；B=本叶独立选型 + 资产端对齐（双点维护，漂移风险） | LC-ARB-7 批处理（Asset §7 子格式登记）、LC-2 BeginIndexBuild | 倾向 A（**不预设具体算法**——编号与算法以 Asset §7 批处理落账分配为准，登记序收口规则见 LC-1 §2 撞号注记） |
| LC5-R-3 | GetTextFormat 槽位替换实现形态：单遍扫描 + arena 增长写入（当前倾向）vs 两遍扫描（先计输出长度再拷贝） | A=单遍（O(n) 单扫描；arena 尾部增长探测承接输出长度不可先知）；B=两遍（输出长度可先知精确预分配，但 O(2n) 扫描） | GetTextFormat ≤2µs 预算 | 倾向 A（文本输出有界 + arena 增长面成本低于二次扫描；B 留档——若 arena 增长探测开销实测超预算再评估） |

**既有工单分流状态对照（guardian 三清单终态口径，本叶不改判、仅对照登记）**：LC-ARB-4② 为唯一未决议子项（其余 LC-ARB-1/2/3/4 主项已决议结项，归档 MODULE-BATCH-ARB11-19.md，2026-11-29）——本叶为放宽评估登记落位叶，维持 [Game] 默认表述（§2/§8 线程标注按 A 口径落档，B 不预设）；LC-ARB-5 放行（登记类——①槽位参数越界语义/②键归一化两子项在本叶消费面呈现，登记不裁决）；LC-ARB-6/7 文档维护批处理项（LC5-R-2 与 LC-ARB-7 联动）；LC-ARB-8 扩权出口登记（①ICU 格式化/⑤字体渲染整形在本叶禁止清单封口）；LC-ARB-9 人工确认待办（本叶零感知）。
