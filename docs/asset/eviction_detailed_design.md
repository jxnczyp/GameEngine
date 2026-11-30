# Asset 叶子详设：AS-4 LRU 驱逐与账本（eviction）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，批次 3）**
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 W-A1/W-A2 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> 上位文档：[asset_module_detailed_design.md](../asset_module_detailed_design.md) v1.3 §2.4（驱逐策略段/ResidencyStats 逐字）、§4.3（驱逐时序）、§5（Pinned 冲突/上传失败重试触发侧）、§6（驱逐延迟 ≤1 帧/快照零分配）、§8（预算/驱逐行）· 拆分：[split_L1.md](split_L1.md) §3 AS-4 行
> 宪法锚点：ASSET-R03（三态生命周期/LRU 只驱逐临时态）· MEM-R05（稳态 0 分配）· MEM-R06（GPU 销毁经帧尾安全队列）· MEM-R07（显存硬顶联动）· **仲裁锚点：A-ARB-7（85%/95% 分母口径——当前默认 = Asset 管辖预算，裁决只改分母常量不改边界，T-5 预案）**
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈220 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责
显存/CPU 账本与 LRU 驱逐策略的唯一执行者：ResidencyStats/budgetUsagePct 账本累计、85%/95% 阈值触发、LRU 尾部选择（增量时间轮）、驱逐执行编排（evictor 钩子 + 帧尾安全队列联动 + 驱逐风暴帧尾分批）。

### 1.2 做什么 / 不做什么
- **做**：
  - 账本累计（按资源类型分列 gpuBytes/cpuBytes，原子累计，[Game 提交点] 对账点）；
  - 85%/95% 阈值触发——**分母 = Asset 管辖预算（= MEM-R07 硬顶 × 06 §2 中 Asset 管辖份额 80%），A-ARB-7 当前默认口径，分母常量单点落位 §3，裁决只改常量不改边界**；与 budgetUsagePct 同源同分母（详设 §2.4 口径）；
  - LRU 时间轮增量维护（详设 §6 风险点②指定方向，实现归 internal，契约不变）；
  - 驱逐执行编排：state=Evicting → evictor 钩子（RAHI Destroy 入帧尾安全队列 + cpuBlob 释放）→ Record 留元数据 state=Unloaded + 代际递增；
  - 驱逐风暴帧尾分批（关卡卸载 1000 资源场景）；
  - ResidencyStats 快照（稳态零分配，FrameArena 承载）；
  - 上传失败重试的一轮驱逐触发面（AS-5 侧触发本叶执行）。
- **不做**：Record 翻转本体（AS-2 状态接口）、Unload API 语义（AS-11）、gpuAssembler/上传（AS-5）、Pinned 拒绝的执行面（数据判定在本叶，执行归 AS-11）、面板可视化（AS-11 观测面）。

### 1.3 允许依赖
- 模块内：AS-2（Record 读面 lastUseFrame/refcount/pinned/state；状态翻转与代际递增仅经 AS-2 状态接口；evictor 钩子经 `asset_type_hooks.h` 指针调用）；
- 模块级：RAHI（**仅帧尾安全队列 Destroy 投递**，MEM-R06）、Core（FrameArena/原子/容器）。

### 1.4 禁止依赖 / 禁止调用清单
- Renderer/ECS/Scene/Physics/Editor/App/Streaming 一切符号（banned_edges）；
- RAHI 上传/创建面（本叶只有 Destroy 经帧尾队列）；
- 直接修改 Record 业务字段（仅经 AS-2 状态接口——写面归属见 AS-2 §9 R-2）；
- Pinned 资源驱逐（ASSET-R03 硬语义）；
- 自研驱逐绕过 evictor 钩子（GPU 句柄销毁必须走 Hook，类型 Owner 语义）；
- 每帧堆分配快照（MEM-R05）。

---

## 2. 对外公开 API 契约

> 模块内消费面（被 AS-11 编排、AS-5 触发、提交点每帧调用）；对外签名唯一定义点在 AS-11 `asset.h`（ResidencyStats 字段聚合源 = 本叶）。本叶签名均 v1-evolving/internal 编排面。

```
// ── 账本累计（[Game] 上传完成/驱逐释放对账点；读面 [Any]）──
fn LedgerApplyGpuDelta(typeId: ResourceTypeId, bytes: i64)   // 原子累计；正=入账（上传完成）负=出账（驱逐释放）
fn LedgerApplyCpuDelta(bytes: i64)                           // cpuBlob 生命周期对账
fn LedgerSnapshot(FrameArena) -> ResidencyStats              // [Any]；零分配快照；budgetUsagePct = gpuBytes 合计
                                                             //  / 分母常量（与阈值同源）；gpuBytes 按类型分列
                                                             //  （share==0.0 类型不入 GPU 分列——T-1 联动位）
// ── 阈值触发（[Game 提交点]，每帧 O(1)）──
fn CheckBudgetThresholds() -> ThresholdDirective             // None / Soft(≥85%) / Hard(≥95%，含等号)
// ── LRU 选择（增量时间轮 internal）──
fn Touch(RecordRef, frame: u64)                              // [Game]；lastUseFrame 写面（经 AS-2 字段接口）+ 时间轮重挂
fn SelectEvictionCandidates(maxCount: u32, FrameArena) -> span<RecordRef>
                                                             // 尾部起取；合格判定 = refcount==0 && !pinned &&
                                                             // state==Ready（瞬时负 refcount 资源 Ready 仍合格，详设 §2.5）
// ── 驱逐执行编排 ──
fn EvictOne(RecordRef) -> ErrorCode                          // 详设 §4.3 全链（见 §4 时序）；返回 0x0005 段语义经 AS-11 契约头
fn EvictBatch(directive: ThresholdDirective) -> u32          // 风暴分批：每帧上限 N（internal 常量）；返回本帧实际驱逐数
fn KickRetryEvictionRound()                                  // AS-5 上传失败触发一轮 Soft 驱逐（重试前腾预算；仅一轮）
```

- **线程约束**：账本累计原子（[Game 提交点] 多写者安全）；时间轮重挂/驱逐执行 [Game 提交点] 单线程序；快照 [Any] 原子读；evictor 钩子调用线程契约 [Game]（帧尾安全队列联动，Hook 线程契约逐字对齐 `asset_type_hooks.h`）。
- **ABI 稳定标记**：本叶全部签名 internal/v1-evolving 编排面；ResidencyStats 对外字段 = v1-evolving（唯一定义点 AS-11）；分母/阈值常量值 = internal（A-ARB-7 裁决切换位）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
Ledger { perType: [{gpuBytes: u64 原子累计, cpuBytes: u64}]; gpuTotal/cpuTotal: u64 原子 }
          // perType 槽位数 = Init 期注册类型数冻结；share==0.0 类型不入 gpu 分列（过滤判定落 AS-4，
          // 数据源 = AS-2 LookupTypeShare——AS-2 §9 R-4 已落 A）
LruWheel { 增量时间轮（桶 = 帧量化步长，internal 常量）；节点 = {RecordRef, stampedFrame} }
EvictionStaging { FrameArena 本帧分批暂存队列 }
kManagedBudgetBytes = MEM-R07 硬顶 × Asset 管辖份额（80%）   // 分母常量单点，A-ARB-7 切换位
kSoftPct = 85; kHardPct = 95                                 // 含等号
```

- **所有权**：Ledger/时间轮/暂存队列归本叶（Tag=Asset）；RecordRef 为弱引用票据（解引用前经 AS-2 代际校验）；**不拥有 RAHI 句柄**（销毁权经 evictor 钩子，类型 Owner 语义）；
- **生命周期**：Ledger 槽位随类型注册建 / Shutdown 清零复核；时间轮节点随驱逐/关停摘除；
- **指针/引用约束**：时间轮节点持代际票据（BumpGeneration 后节点自动失效跳过，MEM-R04 对齐）；禁止缓存 RAHI 句柄跨帧；禁止在快照 span 之外持有候选数组（FrameArena 帧内有效）。

---

## 4. 关键时序流程

- **初始化（AS-11 编排）**：Ledger 槽位分配（类型注册完成后按槽位数冻结）→ 时间轮空 → 阈值常量加载（分母单点）；
- **每帧提交点检查**：CheckBudgetThresholds（O(1) 双比较）→ Soft：SelectEvictionCandidates + EvictBatch（分批）；Hard：强制全量一轮 + 面板红色（面板面归 AS-11 观测）；
- **单资源驱逐时序（详设 §4.3 逐字）**：Transition(Ready→Evicting)（经 AS-2）→ evictor 回调：RAHI Destroy 句柄入帧尾安全队列 + cpuBlob 释放 → AS-2 BumpGeneration（双票据旧句柄失效）→ Transition(Evicting→Unloaded，留存元数据) → LedgerApply 释放对账；
- **上传失败触发**：AS-5 OnUploadFailed → KickRetryEvictionRound（一轮 Soft 驱逐腾预算）→ 放行 AS-5 重试（重试编排归 AS-5）；
- **Touch 时序**：[Game] 使用点（提交点同步）经 AS-2 写 lastUseFrame + 时间轮重挂——增量维护，快照查询不重建（详设 §6 风险②闭环）；
- **QueryResidency**：AS-11 调 LedgerSnapshot（FrameArena，[Any] 零分配）；
- **销毁（Shutdown，AS-11 编排）**：账本清零 + 对账复核（累计值 vs Record 遍历清点，差异 = Error 日志）——AS-11 统计复核数据源。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Pinned 冲突（预算满但全 Pinned，合格集为空） | 拒绝判定数据（合格集状态）供 AS-11 执行"拒绝新 Pinned" + 面板告警 | **不驱逐常驻资源**（ASSET-R03 硬语义）；提示预算调整（提示面归 AS-11） |
| 95% 强制轮仍无合格项（全 Pinned） | 维持拒绝语义 + 红色告警 | 不强制驱逐 Pinned（违例扫描项） |
| evictor 钩子失败 / Destroy 投递失败 | 对账差异记录 + 告警（**不静默**）；Record 保持 Evicting，下帧重试一次，再失败升级 Error 日志 | 驱逐延迟劣化但无泄漏（账本未出账） |
| 账本 Delta 不配对（累计负值/超预算异常） | 运行期保守按高值处理（宁误驱逐不错记）；Shutdown 对账复核捕获 | 对账差异上报 AS-11 统计复核 |
| 时间轮节点悬垂（驱逐后未摘除） | 代际票据校验自动跳过（MEM-R04 对齐） | 不崩溃 |
| 上传失败重试路径 | KickRetryEvictionRound 仅一轮；重试结果归 AS-5（再失败保持 Failed{UploadFailed}） | — |

- **降级策略**：本叶无静默降级路径——驱逐失败显式对账、告警，符合 API-R04 不静默原则。

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| CheckBudgetThresholds | O(1)，<100ns/帧 | 每帧提交点常驻路径 |
| 驱逐延迟 | 单资源 Evicting→Unloaded ≤1 帧（帧尾队列） | MEM-R06 |
| SelectEvictionCandidates | 摊还 O(1)/条（时间轮尾部直取） | 增量时间轮 |
| LedgerSnapshot | O(类型数)，零分配 | MEM-R05；FrameArena 承载 |
| EvictBatch | 每帧 ≤N 条（internal 常量，分批上限） | 与装配 1ms 预算隔离，避免互饿（§9 E-3） |

- **热点**：时间轮重挂（Touch）、候选扫描、账本原子累计；
- **压测指标**：触顶 85% 自动驱逐且驱逐后旧句柄 100% 安全失效（详设 §6 压测项，测试集）；关卡卸载 1000 资源驱逐风暴帧尾分批回归基准；快照/检查路径零分配探针（分配探针常开）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（账本/时间轮为纯内存态；.guid/清单/块索引归 AS-9）；
- 唯一关联：Ledger 分列键 = ResourceTypeId（AS-2 类型注册表）；关停对账仅内存复核，无落盘。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 85% 触发→尾部驱逐单资源全链（Evicting→钩子→代际递增→Unloaded→账本出账）；ResidencyStats 分列与 budgetUsagePct 数值正确；Touch 重挂后 LRU 序更新；Hard 触发全量一轮 |
| 边界 | 恰 85%/95% 含等号触发；分批上限边界（1000 资源风暴拆帧完成）；0.0 份额类型不入 GPU 分列（T-1 联动正例）；驱逐后 AssetHandle 与 ErasedLoadHandle 双票据均失效；瞬时负 refcount 的 Ready 资源仍合格 |
| 异常 | Pinned 全额→合格集空→拒绝+告警（不驱逐常驻）；evictor 失败→对账差异+一帧重试+再失败 Error；账本 Delta 不配对复核捕获；时间轮悬垂节点跳过 |
| 并发 | [Any] LedgerSnapshot 与 [Game] 累计并发（原子累计一致性）；时间轮重挂与驱逐扫描并发（TSAN 干净）；上传完成回调与驱逐竞争（CAS 翻转保护，Ready 不被覆盖） |
| 性能 | 驱逐延迟 ≤1 帧断言；快照/检查零分配探针；1000 资源风暴回归基准 |
| 集成 | 与 AS-5：上传失败触发重试一轮联动；与 AS-2：状态翻转/代际递增接口穷举；与 AS-11：QueryResidency 聚合与预算常量对账 |
| 合规 | RAHI 上传/创建符号零引用；绕 evictor 钩子直销句柄路径零出现；Pinned 驱逐违例扫描零出现；每帧路径堆分配探针（MEM-R05） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| E-1 | **A-ARB-7 分母口径落位**（T-5 预案）：A=Asset 管辖预算分母（当前默认，与 budgetUsagePct 同源）vs B=全量硬顶分母（账本并入渲染目标占用） | A=分母常量单点 + YAML MEM-R07 注释修订；B=账本口径扩大，牵动 RAHI 对账 | MEM-R07、06 §2、AS-11 QueryResidency、RAHI 对账面 | 倾向 A（裁决落点 = 本叶分母常量 + YAML 注释，不改边界；B 随 A-ARB-7 人工裁决，不预设结论） |
| E-2 | LRU 结构：增量时间轮（详设 §6 风险②指定方向）vs 有序堆 vs 全量排序快照 | A=时间轮（O(1) 摊还、Touch 增量）；B=堆（插入 O(log n)，Touch 频繁时劣化）；C=快照排序（每帧重建，已被 §6 否决） | 每帧提交点预算、Touch 热点 | 倾向 A |
| E-3 | 驱逐风暴分批口径：每帧固定条数 vs 帧内时间盒（与装配 1ms 预算共享） | A=固定条数（与装配预算隔离，互不饿死）；B=时间盒（自适应但与 AS-5 计费口径耦合） | AS-5 装配 1ms 预算、驱逐延迟 | 倾向 A（B 留作风暴压测不达标演进项） |
| E-4 | 阈值检查频率：每帧提交点常驻检查（详设 §4.3 语义直译）vs 账本 Delta 事件驱动 | A=常驻检查（O(1) 成本可忽略、触发点单点可审计）；B=Delta 驱动（省一次检查，触发点分散难审计） | 每帧路径、合规扫描 | 倾向 A |
| E-5 | 时间轮节点悬垂防护：代际票据（当前）vs 裸 RecordRef+主动摘除 | A=代际票据（自动失效，MEM-R04 对齐）；B=主动摘除（省校验，摘除遗漏即悬垂） | MEM-R04、驱逐正确性 | 倾向 A |
