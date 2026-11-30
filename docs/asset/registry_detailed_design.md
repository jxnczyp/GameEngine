# Asset 叶子详设：AS-2 注册表与生命周期核心（registry）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，批次 3）**
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 W-A1/W-A2 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> 上位文档：[asset_module_detailed_design.md](../asset_module_detailed_design.md) v1.3 §2.4/§2.5（引用计数/RefDelta 逐字）、§2.3 存储段、§3.1 全部（Record/发布契约）· 拆分：[split_L1.md](split_L1.md) §3 AS-2 行
> 宪法锚点：ASSET-R03/R04/R05 · MEM-R05/R07 · THR-R03 · **T-1 硬性义务（split_L1 §6）：memoryBudgetShare=0.0 表达位可行性结论（本档 §5 给出）**
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈450 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责
Asset 模块**共享数据轴的唯一 Owner**：GUID 注册表（Record/HandleTable）、LoadState 状态机的状态翻转与原子发布契约、**双句柄代际校验**（AssetHandle + ErasedLoadHandle）、引用计数与 RefDelta 结算、资源类型注册表的存储（仅存 Hook 指针）。

### 1.2 做什么 / 不做什么
- **做**：
  - Record 结构与生命周期状态翻转（§3.1：原子 u8 state；**failure 发布契约**——Failed 前写入且此后不可变，与 state 原子发布配对）；
  - **双句柄代际表**：AssetHandle（复用 Core Handle 语义）与 ErasedLoadHandle（ST-ARB-4 v1-evolving 只增通道，值语义票据、Owner=注册表、代际校验同 AssetHandle、零类型感知）共用一套代际校验机制（热重载不换句柄；驱逐后代际递增→旧句柄失效）；
  - Retain/Release 内部结算、RefDelta 结算（同帧合并、瞬时负值语义、仅 Ready 参与 LRU——LRU 判定本身归 AS-4）；
  - 类型注册表**存储**（仅存 Hook 指针）+ memoryBudgetShare 合计=1.0 校验（**0.0 分量合法 = Scene S-6 CPU-only 表达位**，§5 结论）；
  - 注册表常驻内存管理（≤16MB @1 万条，MemTag=Asset）。
- **不做**：加载执行/IO/线程（AS-3）、LRU 选择与账本阈值（AS-4）、GPU 上传（AS-5）、解码（AS-6）、迁移执行（AS-7）、热重载触发（AS-8）、对外 API 签名（AS-11）、`.guid` 读写（AS-9）。

### 1.3 允许依赖
- 模块内：AS-1（`asset_guid.h`）；模块级契约头 `asset_type_hooks.h`（**归属登记本叶**，仅存指针）；
- 模块级：Core（Handle/原子/容器/FrameArena）。

### 1.4 禁止依赖 / 禁止调用清单
- Renderer/ECS/Scene/Physics/Editor/App/Streaming 一切符号（banned_edges）；
- **RAHI 符号**（gpuHandles 只是 Record 字段值；销毁/上传全归 AS-5/AS-4）；
- **不依赖 AS-5/AS-6/AS-4**（Hook 仅指针，调用方为下游叶——AS-2 不 include AS-5/AS-6 私有头）；
- 文件 IO/线程创建（IO 线程权在 AS-3）；
- 组件/场景对 Record 的直接引用（§3.1 禁止持有条目——只允许 Guid/句柄票据）；
- 稳态路径堆分配（RefDelta 结算/GetLoadState 每帧路径零分配，MEM-R05，复用 FrameArena/池空闲链）。

---

## 2. 对外公开 API 契约

> 本叶为模块内消费面（被 AS-3/AS-4/AS-5/AS-8/AS-11 调用），**不对外（跨模块）暴露**——对外签名唯一定义点在 AS-11 `asset.h`。契约头归属：`asset_handle.h`（AssetHandle/ErasedLoadHandle/LoadState/FailureInfo/RefDelta 值类型，本叶维护）、`asset_type_hooks.h`（Hook 函数指针集，本叶登记归属）。

```
// ── 值类型契约头 asset_handle.h（v1-frozen 面 + v1-evolving 只增通道）──
type LoadState : u8 { Unloaded, Loading, Ready, Failed, Evicting }   // v1-frozen（05 §2.1）
type FailureInfo { ErrorCode code; FixedStr256 message }              // v1-frozen
type AssetHandle<T> = Handle<T>                                       // v1-frozen；Owner=注册表
type ErasedLoadHandle                                                 // v1-evolving（ST-ARB-4 路线 A）：
                                          //  类型擦除加载回执，值语义票据；Owner=注册表；
                                          //  代际校验语义与 AssetHandle 完全一致；零类型感知
type RefDelta { Guid guid; i32 delta }                                // v1-evolving（详设 §2.5）

// ── Record 生命周期与状态翻转（[Game] 写面；[Any] 读面）──
fn RecordCreate(Guid, deps: span<Guid>, flags) -> RecordRef   // [Game]；O(1) 摊还；Guid 已存在 =
                                          //  返回既有 Record 引用（重复 Load 计数语义的数据位）
fn Transition(RecordRef, from: LoadState, to: LoadState) -> ErrorCode
                                          // [Game]/[IO 回调线程]；CAS 翻转，from 不匹配 →
                                          //  Conflict 状态错（Evicting→Load 中断重入的仲裁位）；
                                          //  to==Failed：必须先 PublishFailure（见下），顺序颠倒=契约违例
fn PublishFailure(RecordRef, FailureInfo)         // 发布契约：写入 failure 并此后不可变（二次写入拒绝）
fn ReadLoadState(RecordRef) -> LoadState  // [Any]；原子读，O(1)，零分配
fn ReadFailure(RecordRef) -> FailureInfo  // [Any]；state==Failed 时可查；未 Failed 读取返回空可选值

// ── 双句柄代际（[Any] 校验，O(1)）──
fn AllocHandle(RecordRef) -> AssetHandle<void>            // [Game]；类型 T 经 AS-11 侧模板包装
fn AllocErasedHandle(RecordRef) -> ErasedLoadHandle       // [Game]；同表代际，票据位区分
fn ValidateHandle(AssetHandle<void>) -> RecordRef?        // [Any]；代际不符 → 空可选值（旧句柄失效）
fn ValidateErasedHandle(ErasedLoadHandle) -> RecordRef?   // [Any]；同一代际表校验
fn BumpGeneration(RecordRef)                              // [Game]（驱逐时由 AS-4 经状态接口触发）；
                                          //  两种票据旧句柄全部失效；GUID 仍可重载

// ── 引用计数与 RefDelta（v1-frozen/v1-evolving 语义，详设 §2.4/§2.5 逐字）──
fn RetainInternal(RecordRef)              // [Game]；+1（程序显式路径，经 AS-11 门面）
fn ReleaseInternal(RecordRef)             // [Game]；-1；归零且非 Pinned 的 Evicting 触发判定归 AS-4 消费
fn SubmitRefDeltaBatch(span<RefDelta>)    // [Game]；同帧同资源多 delta 合并；计数可为瞬时负值
                                          //  （下帧结算后归正）；稳态零分配（FrameArena 结算池）
fn ReadRefcount(RecordRef) -> i32         // [Any]

// ── 类型注册表存储（v1-evolving；落库侧，对外 API 签名归 AS-11）──
fn RegisterTypeStorage(ResourceTypeDesc) -> Result<ResourceTypeId>
                                          // [Game]（初始化期）；仅存 Hook 指针（loader/gpuAssembler/
                                          //  evictor 均为指针值，本叶不调用）；name 全局唯一冲突 → 具名失败；
                                          //  memoryBudgetShare 校验：合计==1.0（f32 容差 1e-4）；
                                          //  ★ 0.0 分量合法（T-1 表达位，§5 结论）；
                                          //  share<0.0 或 share>1.0 → 具名失败
fn LookupTypeByGuid(Guid) -> RecordRef?   // 注册表主索引：Guid → Record；未登记 → 空可选值
fn LookupTypeDesc(ResourceTypeId) -> ResourceTypeDesc*   // Hook 指针读面（AS-3/AS-5/AS-4 调用）
fn LookupTypeShare(ResourceTypeId) -> f32 // 份额读面（AS-4 账本按 share>0 过滤 GPU 分列，T-1 联动位）
```

- **线程约束**：state 原子 u8（IO 回调翻转 / [Any] 读取，THR-R03 可见性契约）；failure 与 state 配对发布；句柄代际表读写分离（读 [Any] 无锁、写 [Game] 单写者）；Retain/Release/RefDelta [Game]。
- **ABI 稳定标记**：LoadState/FailureInfo/AssetHandle/RefDelta = v1-frozen；ErasedLoadHandle = v1-evolving 只增通道（ST-ARB-4，工单包 ⑪~⑲，2026-11-29）；ResourceTypeDesc 存储 = v1-evolving；Record 内部布局 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
Registry { HashMap<Guid, Record>; HandleTable<Record> }   // Owner=Asset 主控线程 [Game]
Record { state: LoadState（原子 u8）;
         failure: FailureInfo?（发布契约：Failed 前写入、此后不可变）;
         refcount: i32; pinned: bool;
         version: u32（热重载版本，单调递增，写侧=AS-8）;
         deps: Guid[]; cpuBlob: OwnedBuffer?;
         gpuHandles: 句柄集（RAHI 句柄值；销毁权归 AS-4 evictor 钩子）;
         lastUseFrame: u64（LRU 键，写侧=AS-4）;
         type: ResourceTypeId }
```

- **所有权**：Record 归注册表（HandleTable 索引）；cpuBlob 归 Record（一次性 OwnedBuffer；Ready 后仅 mesh 类保留——A-ARB-2/6 当前默认表述，裁决前不构成契约豁免）；RAHI 句柄值归 Record、销毁权归 evictor 钩子；
- **生命周期**：Record 从 RecordCreate 起存续；驱逐后留存元数据（Unloaded 态、代际已递增）；关停（AS-11 编排）清空 CPU 残余；句柄票据生命周期 = 其代际未被递增期间；
- **指针/引用约束**：
  - 禁止组件/场景缓存 Record 直接引用（只允许 Guid/AssetHandle/ErasedLoadHandle 票据）；
  - 禁止跨同步点缓存 cpuBlob 内部指针（mesh 顶点只读 span 例外 = A-ARB-2/A-ARB-6 默认表述，生命周期=Record 存活期、驱逐后失效）；
  - Hook 指针生命周期 = 类型注册后至 Shutdown（AS-11 Init 桥接静态实现体，注册方保证存活期覆盖）；
- **内存**：HashMap 节点与 Record Tag=Asset；常驻 ≤16MB @1 万条；每帧路径（ReadLoadState/RefDelta 结算/LRU 读面）稳态零堆分配。

---

## 4. 关键时序流程

- **初始化（Init，[Game]，被 AS-11 编排）**：Registry 构造（池预分配 @EngineConfig 条目上限）→ 类型注册落库（合计=1.0 校验，失败=启动失败）→ 返回空注册表（GUID 扫描数据面由 AS-9 供 AS-11 装配）；
- **加载更新时序（被 AS-3 驱动）**：RecordCreate{Loading} → [IO] 解码完成 → AS-3 投递装配消息 → AS-5 消费：Transition(→Ready) + gpuHandles 字段写入（句柄值由 AS-5 产出）→ RefDelta 落地；
- **异步语义**：state 原子翻转跨线程可见（THR-R03）；PublishFailure→Transition(→Failed) 严格配对（顺序违例 = Debug 断言 + 合规扫描项）；
- **驱逐时序（被 AS-4 驱动）**：Transition(Ready→Evicting) → evictor 回调（GPU/CPU 释放）→ cpuBlob 释放 + BumpGeneration + Transition(Evicting→Unloaded，留存元数据)；
- **热重载时序（被 AS-8 驱动）**：重走管线完成后内容原子替换 + version+1（**句柄不变**——代际不递增，ASSET-R05）；
- **销毁（Shutdown，被 AS-11 编排）**：清空 HandleTable 与 HashMap（CPU 残余释放）；GPU 侧步骤不归本叶（§1.4，详设 §4.4 关停口径）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Transition from 态不匹配（并发竞争/中断重入） | Conflict 状态错返回（CAS 失败路径）；Evicting→Load 中断重入由 AS-3 依此仲裁 | 不崩溃；状态机穷举测试覆盖 |
| PublishFailure 与 Failed 翻转顺序违例 | Debug 断言拦截；Release 构建按"先发布后翻转"实现保证 | 发布契约测试（并发读者无数据竞争） |
| 类型注册冲突（重名/合计≠1.0/share 越界） | 具名失败 → 启动失败（AS-11 编排终止） | 不降级 |
| **memoryBudgetShare=0.0 分量（T-1 表达位可行性结论）** | **结论：可表达，零新增机制**——① 存储侧：0.0 为合法值，合计=1.0 校验不拒 0.0 分量（其余类型合计为 1.0 即通过）；② 账本侧：0.0 类型不入 GPU 账本分列（累计判定按 share>0 过滤——判定逻辑落 AS-4 账本，本叶提供 `LookupTypeShare` 读面）；③ 装配侧：空 gpuAssembler 直通 = AS-5 对偶表达位（其详设给出结论并回填 scene）；④ 驱逐侧：evictor=释放反序列化块经既有 Hook 面，零新增机制。**Scene S-6 注册形态（"Level"/"Prefab"，gpuAssembler=空、share=0.0）在本叶数据面完全可表达** | 无需降级；随 A-ARB-2/6 裁决回填双侧详设 |
| 瞬时负 refcount | 合法语义（下帧结算归正）；LRU 合格判定仅看 Ready 态（AS-4 侧） | — |
| 注册表条目超预分配池 | 增长期允许扩容（分配计入 AssetStats 增长面）；非稳态路径 | MEM-R05 口径 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| LookupTypeByGuid / ValidateHandle | O(1) 摊还，<2µs（Load 调用开销预算的数据面） | 详设 §6 |
| ReadLoadState | O(1)，原子读，零分配 | 每帧 [Any] 高频路径 |
| RefDelta 结算 | O(批量)，同帧合并，稳态零分配 | MEM-R05 |
| 注册表常驻 | ≤16MB @1 万条（Tag=Asset） | MEM-R05/R07 |
| LRU 读面（lastUseFrame/refcount/pinned） | O(1)/条，零分配遍历读出（增量时间轮属 AS-4 internal，本叶只提供数据读面） | — |

- **热点**：HashMap Guid 查找、代际表校验（每帧解引用路径）、RefDelta 合并；
- **复杂度**：全部操作 O(1) 摊还（批量结算 O(n)，n=批量大小）；
- **压测指标**：1 万 Record 满载下 ReadLoadState/ValidateHandle p99 <1µs；万条 RefDelta 批量结算 <100µs 且零分配（回归基准项，数据源汇总归 AS-11）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（注册表为纯内存态；.guid 元文件/包清单/块索引归 AS-9）；
- 唯一关联：Record 的 Guid 键即磁盘形态（.guid/清单）与内存态的桥（文本形式经 AS-1 规范，ASSET-R01）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 状态机全迁移穷举（Unloaded→Loading→Ready→Evicting→Unloaded / →Failed 各支）；Retain/Release 守恒；重复 RecordCreate 返回既有 Record（重复 Load 计数语义数据位）；类型注册落库 + Hook 指针读回一致 |
| 边界 | 瞬时负 refcount 合法且下帧归正；0.0 份额注册通过合计校验（T-1 正例）；合计 0.999/1.001 拒绝（容差外）；代际递增后旧句柄（AssetHandle 与 ErasedLoadHandle 双票据）校验全部失效；热重载 version+1 且代际不变（句柄仍有效） |
| 异常 | PublishFailure 后二次写入被拒（不可变契约）；from 不匹配 Transition → Conflict；重名类型注册失败；Evicting→Load 中断重入路径；Pinned 解除拒绝的数据判定（执行面归 AS-11）；Failed 原因链可查（ReadFailure 语义） |
| 并发 | PublishFailure→Failed 配对的并发读者无数据竞争（TSAN + 时序压测）；[Any] ReadLoadState 与 [Game] 翻转并发一致性；双票据同表并发校验；RefDelta 并发提交合并正确性 |
| 性能 | 满载 1 万条 O(1) 摊还回归；每帧路径零分配断言（分配探针） |
| 集成 | 与 AS-3：中断重入；与 AS-4：驱逐后代际失效；与 AS-8：版本单调；与 AS-11：重复 Load 同句柄 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| R-1 | 双票据代际实现：AssetHandle 与 ErasedLoadHandle 共用单代际表+票据位区分（当前设计）vs 分表 | A=共表（校验逻辑单点，驱逐代际推进原子一致）；B=分表（隔离清晰，但驱逐需双表递增，存在不一致窗口） | AS-4 驱逐、AS-11 门面、Streaming 持票语义 | 倾向 A |
| R-2 | Record 字段写面粒度：细粒度接口（各字段独立 setter，防越权清晰）vs 分区句柄（按叶授予写权限区） | A=细粒度 setter（调用面宽但静态可查）；B=写权限区（编译期约束强，接口复杂度高） | AS-3/AS-4/AS-5/AS-8 写路径、合规扫描 | 倾向 A（细粒度 + 叶归属注释登记；B 留作越权扫描告警频发时演进项） |
| R-3 | cpuBlob 表述与 A-ARB-2/6 联动：裁决前维持"mesh 类保留"默认表述 vs 提前参数化存储策略位 | A=维持默认表述（裁决落点在 AS-2 内部实现，不改边集）；B=引入策略枚举提前建模 | A-ARB-2/6 决议面、AS-5/AS-4 路径 | 倾向 A（不预设裁决结论，T-5 口径） |
| R-4 | 0.0 份额过滤判定落位：账本过滤放 AS-4（当前）vs AS-2 直接产出"GPU 计账类型集"视图 | A=AS-4 过滤（数据 Owner 单点读面最小）；B=AS-2 维护派生视图（读方零判断，但引入视图一致性问题） | AS-4 账本、T-1 结论稳定性 | 倾向 A |
| R-5 | RefDelta 结算池的帧边界归属：FrameArena 复用（当前）vs 独立环形缓冲 | A=FrameArena（与 Core 每帧生命周期对齐，零自有管理）；B=独立环形缓冲（跨帧滞留能力，超出现语义需求） | MEM-R05、Core 帧契约 | 倾向 A |
