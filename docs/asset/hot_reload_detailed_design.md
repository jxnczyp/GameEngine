# Asset 叶子详设：AS-8 热重载（hot_reload）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，批次 3）**
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 W-A1/W-A2 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> 上位文档：[asset_module_detailed_design.md](../asset_module_detailed_design.md) v1.3 §2.6 全部（EnableHotReload/机制逐字）、§5 热重载失败行、§6 压测（热重载贴图 <1s/网格 <2s 零泄漏）、§8 热重载行 · 拆分：[split_L1.md](split_L1.md) §3 AS-8 行
> 宪法锚点：ASSET-R05（资产级原子替换/句柄代际感知）· MEM-R06（旧内容 GPU 侧走帧尾安全队列）· THR-R03（事件队列化）· **仲裁锚点：A-ARB-3（热重载粒度——资产级原子替换 = 裁决前唯一口径，T-5 不预设结论）**
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈200 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责
开发/编辑器构建的热重载机制：Core FileSystem.Watch 事件消费、按 GUID 重走加载管线（复用 AS-3，不另建第二管线）、Ready 时原子替换 + 版本递增、AssetReloaded 事件发布（**本叶唯一发布点**）、失败保持旧版。

### 1.2 做什么 / 不做什么
- **做**：
  - EnableHotReload **落地**（watchRoots 注册 → Core Watch 订阅；对外 API 签名归 AS-11 `asset.h` v1-frozen）；
  - 变更事件 [Game] 队列化（Core Watch 回调线程 → MPSC 队列 → [Game] 每帧消费）；
  - 重载触发（经 AS-3 ResubmitForReload 重走 Loading→Ready 全链）；
  - Ready 时原子替换内容 + version+1（ASSET-R05；句柄不变——代际不递增，AS-2 语义）；
  - AssetReloaded 发布（Core 总线，**唯一发布点**）；
  - 热重载失败保持旧版本（Failed 记录可查、版本号不递增）；
  - 旧内容释放走帧尾安全队列（GPU 侧经 evictor 钩子面，MEM-R06）。
- **不做**：Watch 原语实现（Core 提供，§1.3 禁自建监视）、管线本体（AS-3）、子资产级粒度（A-ARB-3 待决，裁决前资产级原子替换为唯一口径）、发布构建裁剪实现（编译期开关归 AS-11 Init 决策——本叶只执行被裁剪后的具名拒绝）、运行时 Unpin（禁令语义归属 AS-11 API 面）。

### 1.3 允许依赖
- 模块内：AS-2（原子替换/version 字段/发布契约）、AS-3（ResubmitForReload 重走管线）；
- 模块级：Core（FileSystem.Watch 订阅/事件总线）。

### 1.4 禁止依赖 / 禁止调用清单
- Renderer/ECS/Scene/Physics/Editor/App 一切符号；
- 自建文件监视（Watch 权在 Core——违规扫描项）；
- 绕过管线直接解码替换（必须重走 Loading→Ready 全链，详设 §2.6 语义）；
- 运行时 Unpin（禁令语义归属 AS-11 API 面）；
- 事件双发布（AssetReloaded 唯一发布点在本叶；AssetLoaded 归 AS-5）；
- RAHI 符号（旧 GPU 内容释放经 evictor 钩子面，不在本叶直销）。

---

## 2. 对外公开 API 契约

> 模块内消费面（被 AS-11 编排：EnableHotReload 签名 v1-frozen 在 AS-11 `asset.h`，本叶为落地执行体）；本叶签名均 v1-evolving/internal。

```
// ── 生命周期（AS-11 EnableHotReload 下发面）──
fn HotReloadStart(watchRoots: span<path>) -> ErrorCode
    // [Game]（编辑器/开发构建）；watchRoots 注册至 Core FileSystem.Watch 订阅；
    //  发布构建（编译期裁剪）→ 具名 NotSupported 语义错误（执行位见 §9 HR-5）
fn HotReloadStop() -> void
    // [Game]；关停段拆除订阅与队列
// ── Watch 事件链 ──
fn OnWatchEvent(evt: CoreWatchEvent)
    // [Core Watch 回调线程]；仅入队（MPSC 有界），零业务处理（THR-R03）
fn PumpReloadQueue(frameCtx) -> ReloadPumpReport
    // [Game]；每帧消费变更队列：同帧同 Guid 合并去重 → 触发重载（详见 §4）
// ── 重载执行（复用 AS-3 管线）──
fn ResubmitBridge(guid: Guid) -> Result<SubmitTicket>
    // [Game]；经 AS-3 ResubmitForReload 重走 Loading→Ready 全链（不另建第二管线）；
    //  在途重载同 Guid → 排队（不并发重载）
fn CommitAtomicReplace(RecordRef, newContent)
    // [Game]；Ready 时原子替换内容 + version+1（ASSET-R05；代际不变、句柄不变）；
    //  旧内容 GPU 侧释放经 evictor 钩子面入帧尾安全队列（MEM-R06）
fn PublishReloaded(guid: Guid, newVersion: u32)
    // [Game]；AssetReloaded 发布（Core 总线，唯一发布点）
fn AbortReload(recordRef, failure: FailureInfo)
    // [Game]；失败：新产物丢弃、旧版本保持原样、Failed 记录可查（API-R04）、版本号不递增
```

- **线程约束**：OnWatchEvent [Core Watch 回调线程]（仅入队）；PumpReloadQueue/ResubmitBridge/CommitAtomicReplace/Publish [Game]；队列有界（THR-R03，满载丢弃合并策略见 §9 HR-1）；
- **ABI 稳定标记**：EnableHotReload 对外签名 = v1-frozen（AS-11）；本叶内部签名 = internal/v1-evolving；AssetReloaded 事件载荷 = v1-evolving（§9 HR-2）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **自有数据**：Watch 事件队列（有界 MPSC，internal 容量，满载合并去重）；在途重载登记表（per-Guid：{SubmitTicket, 阶段}——防并发重载，随终态清除）；同帧合并暂存（FrameArena）；
- **所有权**：新解码产物 cpuBlob 在 CommitAtomicReplace 前归在途登记（随 AbortReload 丢弃）；替换后归 Record（AS-2）；旧内容所有权移交 evictor 钩子面（GPU 侧）/直接释放（CPU 侧）；
- **生命周期**：队列/登记表随 HotReloadStart 建 / HotReloadStop 清空；Watch 订阅随 Start 建/Stop 拆；
- **指针/引用约束**：不缓存 Record 直接指针跨帧（RecordRef 仅 [Game] 同步点内）；不缓存 Core Watch 订阅内部句柄语义（仅订阅票据）；禁止持有旧内容指针跨替换点（旧内容在替换原子点后即不可达）。

---

## 4. 关键时序流程

- **初始化（AS-11 EnableHotReload 编排）**：HotReloadStart → Core Watch 订阅 → 事件队列建立 → Pump 挂入每帧（详设 §2.6 机制段）；
- **变更→重载时序（详设 §2.6 逐字）**：文件变更事件（Core Watch 线程）→ OnWatchEvent 入队 → [Game] PumpReloadQueue 消费（同帧同 Guid 合并）→ 由路径/GUID 反查（经 AS-9 清单索引/开发期映射，读面）→ ResubmitBridge → **重走 Loading→Ready 全链**（AS-3 管线：读包→hash→迁移→解码→装配——零分叉）→ Ready 时 CommitAtomicReplace（内容原子替换 + version+1，句柄不变）→ PublishReloaded（AssetReloaded，Core 总线）；
- **旧内容释放时序**：替换原子点后旧内容释放走帧尾安全队列（GPU 句柄经 evictor 钩子面）——渲染线程录制中的旧数据本帧内有效（该帧内有效性 = 帧尾队列语义直接推论，详设 §2.6 口径）；
- **失败时序**：管线任一段失败 → AbortReload：新产物丢弃、旧版本保持可用（开发期体验）、Failed 记录可查、**版本号不递增**（ASSET-R05 语义）；
- **关停（AS-11 编排）**：HotReloadStop：订阅拆除 → 队列清空（未处理事件丢弃并计数上报）→ 在途重载标 Cancelled（AS-3 关停语义覆盖）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 热重载失败（新文件损坏/解码失败/迁移失败） | 保持旧版本内容可用；新提交 Failed 记录（GetFailure 可查）；**版本号不递增** | 开发期体验：旧资产继续使用；失败计数进 AssetStats |
| Watch 事件风暴（编辑器批量保存） | 同帧同 Guid 合并去重；跨 Guid 逐个排队重载（不并发同 Guid） | 队列满载合并丢弃计数（告警阈值，HR-1） |
| 重载与驱逐竞争（旧内容 Evicting 中新版本 Ready） | CommitAtomicReplace 前经 AS-2 状态校验（CAS from==Ready）——Evicting 态替换拒绝并重排队 | 不崩溃；驱逐后句柄语义由 AS-2 代际单点保证 |
| 在途重载时同 Guid 再变更 | 排队（登记表去重），在途完成后处理下一事件 | 不并发重载 |
| watchRoots 非法/不可达 | HotReloadStart 具名失败返回（不静默空订阅） | 调用方（AS-11/编辑器）决策 |
| 发布构建调用 EnableHotReload | 编译期裁剪 + 运行时具名 NotSupported 语义拒绝（HR-5） | — |

- **降级策略**：本叶核心降级语义 = **失败保持旧版**（详设 §5 热重载失败行逐字）；无静默替换路径。

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 热重载贴图 | <1s 端到端 | 详设 §6 压测验收 |
| 热重载网格 | <2s 端到端 | 同上 |
| 泄漏 | 零泄漏（反复替换 N 轮账本/句柄对账） | 详设 §6 压测验收 |
| Pump 开销 | O(本帧事件数)，空队列 O(1) | 每帧 [Game] 路径 |
| 版本号 | 单调递增，仅成功替换 +1 | ASSET-R05 |

- **热点**：事件队列出入队、路径→GUID 反查；
- **压测指标**：贴图 <1s/网格 <2s 零泄漏（进回归基准）；连续 1000 次替换版本单调 + 账本对账零差异；替换期间渲染旧数据本帧有效断言（07 C2 场景联动）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（重载读面全部经 AS-3 管线→AS-9 原语，本叶不直接触磁盘读）；
- 唯一关联：路径→GUID 反查使用 AS-9 开发期映射/清单索引读面；本叶不写任何元文件。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 贴图替换全链 <1s（Watch 事件→入队→Pump→重走管线→原子替换→version+1→AssetReloaded）；网格替换 <2s；句柄不变断言（代际不递增）；渲染中旧数据本帧有效（帧尾队列语义断言，07 C2 场景） |
| 边界 | 同帧多事件同 Guid 合并（一次重载）；在途重载时再变更 → 排队不并发；watchRoots 多根注册；替换恰在驱逐边界的 CAS 拒绝重排队 |
| 异常 | 新文件损坏 → 旧版保持 + Failed 可查 + 版本不递增；管线中段失败（迁移失败/解码失败注入）→ AbortReload 全链；watchRoots 非法具名失败；发布构建 NotSupported 语义 |
| 并发 | Core Watch 回调线程入队与 [Game] Pump 消费（TSAN 干净，THR-R03）；CommitAtomicReplace 与 [Any] ReadLoadState 并发一致性；AssetReloaded 与 AssetLoaded 双发布点隔离断言 |
| 性能 | 1000 次连续替换版本单调 + 账本/句柄对账零泄漏回归 |
| 集成 | 与 AS-3：ResubmitForReload 全链零分叉；与 AS-2：原子替换/version/发布契约；与 AS-4：旧内容帧尾释放联动；与 AS-9：路径→GUID 反查 |
| 合规 | 自建文件监视原语零出现（Watch 权在 Core）；绕过管线直接替换路径零出现；事件双发布扫描（AssetReloaded 仅本叶）；RAHI 符号零引用 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| HR-1 | Watch 事件去抖口径：Core 侧去抖 vs 本叶 [Game] 队列去抖（当前：时间窗合并，队列满载合并丢弃+告警） | A=本叶队列去抖（Core Watch 原语保持最小）；B=Core 去抖（全局受益，但 Core 契约面变更） | Core Watch 契约、THR-R03 | 倾向 A |
| HR-2 | 重载风暴合并粒度：同帧同 Guid 合并（当前）vs 跨帧时间窗合并（可配置窗口） | A=同帧（语义简单、编辑器保存粒度足够）；B=时间窗（批量保存体验更好，延迟劣化） | 编辑器体验、AssetReloaded 次数 | 倾向 A（B 留作编辑器工作流实测反馈演进项） |
| HR-3 | A-ARB-3 子资产粒度预留：资产级原子替换唯一口径（当前，裁决前）vs ResourceTypeDesc 增子资产替换钩子位（v1-evolving 只增可行） | A=资产级（ASSET-R05 直译，零预留）；B=钩子位预留（提前建模，裁决前空转） | A-ARB-3 决议面、asset_type_hooks.h、AS-2 | 倾向 A（T-5 不预设结论；若 A-ARB-3 立项子资产，落点在本叶内部扩展+只增通道，不产生新叶子/新跨叶依赖——split_L1 预案口径） |
| HR-4 | 旧内容释放编排：复用 evictor 钩子面（当前，与驱逐同路单点）vs 本叶自持释放通道 | A=复用钩子面（GPU 释放单点、MEM-R06 语义统一）；B=自持通道（绕类型 Owner 语义，违例风险） | AS-4/AS-2 边界、MEM-R06 | 倾向 A（B 与"自研驱逐绕过 evictor 钩子"禁令同构，不建议） |
| HR-5 | 发布构建裁剪实现：编译期开关为主 + 运行时具名拒绝兜底（当前）vs 纯运行时参数关断 | A=双层（编译期裁剪掉实现体，运行时拒绝防漏）；B=纯运行时（二进制含实现体，攻击面/体积略增） | AS-11 Init 决策、发布构建体积 | 倾向 A |
