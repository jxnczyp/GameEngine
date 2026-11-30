# Audio 叶子详设：AU-4 资源消费与 clip 生命周期（clip_lifecycle）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[audio_module_detailed_design.md](../audio_module_detailed_design.md) v1.2 §2.2/§4.3/§3.2/§3.3/§5 三行/§8 资源类 · 拆分：[split_L1.md](split_L1.md) §3 AU-4 行
> 决议归档：[MODULE-BATCH-ARB11-19](../arbitration_records/MODULE-BATCH-ARB11-19.md)（AU-ARB-1=路线①、AU-ARB-4=方案 C）
> 宪法锚点：ASSET-R01/R02/R03/R05/R06 · MEM-R01/R04/R05 · API-R06 · THR-R03
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈230 行（**≤500 达标，零豁免**）
> 依赖边核对：AU-4→AU-1/AU-3（split_L1 层内边集）+ 模块级 **Asset（Load/Unpin/SetPinned/LoadState/GetFailure——全模块唯一 Asset 直连叶）** + Core（Result/Guid/EventBus 消费 AssetLoaded 事件）——global_deps v1.4 `audio: [core, asset, profiler]` 一致，**零缺边零冲突**。
> 决议内化（工单包⑬）：AU-ARB-4=方案 C（本叶零堆分配面设计，clip 表载体预分配归 AU-3、记账 Tag=Audio，本叶无自有 MemTag 条目）；AU-ARB-1=路线①（本叶全 API [Game] 侧，与 [Audio] 混音侧经 AU-3 载荷 span 间接解耦，本叶零线程符号）。AU-ARB-3（AudioClip 形态登记名）维持登记口径——Load\<AudioClip\> 编译依赖登记名，**登记时点约束 = 先于本叶编码**（详设 §9 口径）。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

模块对 Asset 的**唯一接缝**：EnsureClipLoaded/ReleaseClip、播放期 Pinned 驱动（首个 Play 入队成功点置位 / 最后 voice 终止 Unpin）、clip 活跃 voice 计数、Busy 前置契约、热重载代际感知、§4.3 异步路径降级计数。

### 1.2 做什么 / 不做什么

- **做**：
  - **EnsureClipLoaded**（[Game]）：Load\<AudioClip\>(guid, None) 异步语义（ASSET-R02 同步加载禁用，LoadSync 白名单**零登记**）；重复调用返回同一 ClipHandle（幂等去重，引用计数不重复 +1）；
  - **ReleaseClip**（[Game]）：引用结算 + Unpin；**Busy 前置契约**：该 clip 活跃 voice 计数 > 0 → Result{Busy}（Core 通用段 0x0001_0008）——保证混音执行面对 PCM 只读访问窗口内数据驻留（ASSET-R03 Pinned 语义 + 详设 §3.2 访问窗口论证）；
  - **Pinned 驱动**：首个 Play 命令**入队成功点**（TryPush 成功后，由 AU-2 经本叶接缝调用）SetPinned(true)；最后一个 voice 终止（Update① 结算归零）Unpin + 引用结算；
  - 活跃计数维护（计数字段归 AU-3 clip 表，本叶执行读写时序：激活于 Play 入队成功点、递减于 Update① 终止结算——**[Game] 单写者**，AU4-R1）；
  - 热重载（ASSET-R05）：句柄不变只换内容版本；新 Play 经代际感知取新内容，播放中 voice 不中断（旧内容至 voice 终止，新命令取新版本——版本解析时点 = Play 命令构造时快照，AU4-R2）；
  - Loading→Play 的 ClipNotReady 降级计数与 Failed 告警计数（GetFailure 原因链可查，API-R04 显式失败终态；无自动重载）；
  - AssetLoaded/AssetFailed 事件的**结算逻辑执行**（订阅登记归 AU-7，回调用本叶）。
- **不做**：PCM 解析/读取（AU-5/6 只读视图消费）；播放命令入队（AU-2）；Asset LRU 驱逐决策与资源销毁权（归 Asset evictor——本模块对 Asset 管辖句柄无 Destroy 权，防双重销毁）；订阅编排（AU-7）；队列/池结构（AU-3）；音频格式定义与解码归属决策（AU-ARB-3 登记面，本叶不落账）。

### 1.3 允许依赖

- 层内：AU-1（ClipHandle/错误码）、AU-3（clip 表活跃计数读写/预分配载体）；
- 模块级：**Asset**（Load/Unpin/SetPinned/LoadState/GetFailure/AssetHandle——唯一 Asset 直连叶）、Core（Result/Guid/EventBus 事件消费面）。

### 1.4 禁止依赖 / 禁止调用清单

- **LoadSync 任何调用点**（ASSET-R02 机读核对项；白名单零登记）；
- **Math/混音算式符号**（本叶不解算 PCM）；
- 回写/命令队列写侧（AU-3 私有面）；线程创建/join/优先级符号（唯一线程面 = AU-6）；
- **Asset Record 内部指针/cpuBlob 指针跨同步点持有**（§3.3 禁持条款：只允许 Guid/ClipHandle/命令载荷内只读 span——span 生命周期 = 命令消费窗口，由 Pinned 窗口契约闭合）；
- **Asset LRU 驱逐决策与 Destroy 接口**（销毁权归 Asset evictor，防双重销毁，Animation §4.4 同口径）；
- Scene/Renderer 一切符号（DEP-R11）+ 无边即禁全集其余符号（ECS/Math/Physics/Animation/UI/Network/Navigation/Streaming/Localization/Editor）；
- 稳态堆分配（零分配面设计；幂等去重表载体 = AU-3 预分配 clip 表）。

---

## 2. 对外公开 API 契约

> 本叶为模块内行为叶；模块对外签名唯一定义点在 AU-1 契约底座（EnsureClipLoaded/ReleaseClip v1-frozen 签名语义逐字对齐详设 §2.2）+ AU-7 模块门面。
> 签名记法：伪签名（意图级，零实现代码）。

```
fn EnsureClipLoaded(guid: Guid) -> Result<ClipHandle>
  // [Game]；Load<AudioClip>(guid, None) 异步语义转发（ASSET-R02）；
  //  幂等去重：重复调用返回同一 ClipHandle（引用计数不重复 +1）；
  //  返回时 LoadState 可为 Loading（异步未完成，非失败）；
  //  Load 转发失败（Asset 侧 Result）→ 原错误码透传（API-R04）

fn ReleaseClip(clip: ClipHandle) -> Result<void>
  // [Game]；Busy 前置：ReadClipActiveVoiceCount(clip) > 0 → Result{Busy}
  //  （Core 通用段 0x0001_0008）——PCM 只读访问窗口驻留保证；
  //  通过后：Unpin + 引用结算（Asset 侧；资源销毁权归 Asset evictor，零 Destroy 调用）

fn IsClipReady(clip: ClipHandle) -> bool
  // [Game]（AU-2 Play 前置判定面）；LoadState 原子读映射（Asset Record.state 先例口径）

fn NotifyPlayAttached(clip: ClipHandle, contentVersion: u32) -> void
  // [Game]（AU-2 Play 入队成功点经接缝调用）；SetPinned(true) + 活跃计数 +1
  //  + 命令载荷内容版本快照登记（AU4-R2：热重载代际感知解析点）

fn NotifyVoiceDetached(clip: ClipHandle) -> void
  // [Game]（AU-7 Update① 终止结算面调用）；活跃计数 -1；归零 → Unpin + 引用结算

fn ReportLoadOutcome(guid: Guid, ok: bool) -> void
  // [Game]（AssetLoaded/AssetFailed 总线回调入口，订阅登记归 AU-7）；
  //  ok=true：Ready 可播登记；ok=false：GetFailure 原因链查询 + 告警计数（节流，AU4-R3）
  //  + ClipNotReady 降级计数；无自动重载
```

- **线程约束（逐 API，THR-R01）**：EnsureClipLoaded/ReleaseClip/IsClipReady/NotifyPlayAttached/NotifyVoiceDetached/ReportLoadOutcome = **[Game]** 全集（事件回调经 Core 总线同步点派发，天然 [Game]）；与 [Audio] 混音侧零直连（PCM 访问经命令载荷 span + Pinned 窗口契约间接闭合）。跨线程调用未标注接口需走消息队列（THR-R01）。
- **ABI 稳定标记**：EnsureClipLoaded/ReleaseClip 签名与 Busy 前置语义、"Pinned + voice 计数"资源驻留契约 = **v1-frozen**（详设 §2.5）；IsClipReady/Notify\*/ReportLoadOutcome = internal 接缝（模块内契约）；AudioClip 登记名 = AU-ARB-3 落定前默认表述。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：clip 表载体归 AU-3（预分配，Tag=Audio）；本叶执行读写时序（唯一执行者）；PCM 数据所有权归 **Asset Record（cpuBlob）**——Audio 只持 Guid/ClipHandle 与命令载荷中的只读 span 视图（API-R06：长期存活引用一律代际句柄）；
- **生命周期**：ClipHandle 生命周期 = EnsureClipLoaded 起至 ReleaseClip + 活跃 voice 归零结算止；Pinned 窗口 = 首个 Play 入队成功点至最后 voice 终止 Unpin（与活跃计数窗口一致）；span 快照生命周期 = 命令消费窗口（≤混音周期 × 队列深度，由 Pinned 窗口闭合）；
- **指针/引用约束（§3.2/§3.3 内化）**：
  - 禁跨同步点缓存 Asset Record 内部指针/cpuBlob 指针（只允许 Guid/ClipHandle/只读 span）；
  - **访问窗口论证（契约级内化）**：clip 存在活跃 voice 期间 Pinned（ASSET-R03，LRU 永不驱逐）+ ReleaseClip Busy 前置 → 混音执行面只读访问在数据驻留窗口内闭合，无驱逐撕裂窗口；
  - 热重载：句柄不变内容换版（ASSET-R05）；版本快照于 Play 构造时解析（AU4-R2），播放中 voice 不中断；
  - 事件载荷指针/引用禁跨帧持有（Core §2.8）；
- **MemTag v1.2**：本叶零堆分配面（clip 表/去重表载体全归 AU-3 预分配，记账 Tag=Audio——AU-ARB-4 方案 C；本叶无自有记账条目）。

---

## 4. 关键时序流程

- **加载时序（§4.3 异步路径，[Game] 提交 + Asset 异步执行）**：EnsureClipLoaded → Asset Load\<AudioClip\>（异步，IO 线程解码，THR-R04 产物经队列交主线程装配）→ Loading 期间 Play → AU-2 返回 ClipNotReady（不排队自动接续）→ Ready（AssetLoaded 事件经总线，Game 同步点消费 → ReportLoadOutcome）→ 后续 Play 可成功（首个 Play 入队成功点 NotifyPlayAttached 置 Pinned）→ Failed（GetFailure 原因链）→ ReportLoadOutcome 告警计数，无自动重载。契约：主线程零 IO 等待（ASSET-R06 ≤1ms 红线由 Asset 侧保证；LoadSync 白名单零登记）；
- **Pinned 驱动时序**：Play 入队成功点（AU-2 → NotifyPlayAttached：SetPinned(true) + 计数 +1 + 版本快照）→ 播放中（Pinned 窗口内混音面只读 span 访问）→ 终止事件回写 → Update① 结算（AU-7 → NotifyVoiceDetached：计数 -1，归零 → Unpin + 引用结算）；
- **释放时序**：ReleaseClip → Busy 前置判定（活跃计数 > 0 拒绝）→ 通过则 Unpin + 引用结算（Asset 侧）；
- **销毁**：Shutdown clip 全量 ReleaseClip（AU-7 关停序编排；Unpin + 引用结算，零 Destroy 调用）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| clip 未 Ready（Loading 中 Play） | AU-2 层 Result{ClipNotReady}（本叶 IsClipReady=false 判定源）；本叶记降级计数 | 不排队、不阻塞；上层可稍后重试 |
| clip 加载 Failed | GetFailure 原因链可查；告警计数（同 guid 节流，AU4-R3） | 不崩溃；依赖传播链由 Asset 保证；无自动重载 |
| ReleaseClip 存在活跃 voice | Result{Busy}（Core 通用段 0x0001_0008） | 资源驻留窗口契约保护；上层先停 voice 再释放 |
| Load 转发失败（Asset 侧错误） | 原错误码透传（API-R04） | 不静默；幂等去重表无残留 |
| ReleaseClip 句柄代际失效 | Result{InvalidParam}（Core 通用段）+ DEBUG 计数 | 不崩溃（MEM-R04） |
| 热重载期间旧版本 voice 播放 | 旧内容至 voice 终止（Pinned 窗口覆盖旧版本数据驻留）；新命令取新版本 | 播放中 voice 不中断（ASSET-R05 契约） |
| AssetLoaded 回调重复投递 | 幂等去重（表内状态位判定，重复投递零侧效） | 计数不重复 +1 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| EnsureClipLoaded / ReleaseClip | O(1) 摊还（Guid 查表），<2µs | 非每帧热路径（播放触发型） |
| IsClipReady / Notify\* | O(1)，<1µs | Play 调用点内联成本（含于 AU-2 O(1) 预算） |
| 活跃计数读写 | O(1) 原子/单写者序 | Update① 结算 O(终止事件数) |
| 全路径堆分配 | 0（零分配面） | 载体全归 AU-3 预分配 |
| 主线程 IO 等待 | **0**（无 LoadSync 调用点，ASSET-R02/R06） | 机读核对项 |

- **热点**：活跃计数读写（Play/终止结算双端）、幂等去重查表；
- **复杂度**：全部 O(1) 摊还；
- **压测指标**：PCM 访问窗口契约联测（ReleaseClip Busy + Unpin 时序，驱逐竞态窗口零撕裂——与 Asset LRU 联测）；热重载切换对账（旧 voice 至终止用旧版本、新 Play 取新版本）；幂等去重（重复 Ensure 计数守恒）；ClipNotReady/Failed 降级计数对账。

---

## 7. 序列化/持久化规则

- 本叶**无自有持久化产物**；音频资源格式（.kaudio/PCM 容器）、导入器、迁移器全部归 Asset（AU-ARB-3 登记工单，**本叶不自行落账**）；
- clip 表为纯内存态，不落盘。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | EnsureClipLoaded 全链（Loading→Ready→可播）；幂等去重（重复调用同句柄、计数不重复 +1）；Play 附着/终止分离计数守恒；Pinned 置位/解除与活跃计数窗口一致；Failed 原因链可查 |
| 边界 | Busy 前置（活跃 voice=1 时 ReleaseClip 拒绝；归零后成功）；多 voice 同 clip 计数窗口（N 附着/N-1 分离后仍 Pinned，最后一个分离才 Unpin）；热重载版本快照边界（同帧旧版 Play 与新版 Play 并存）；AssetLoaded 重复投递幂等 |
| 异常 | Loading 中 Play（ClipNotReady 判定源）；加载 Failed 分支（告警计数 + 无自动重载）；Load 转发失败透传；ReleaseClip 代际失效 InvalidParam；SetPinned 时 Asset 侧失败透传 |
| 并发 | [Game] 单写者口径验证（活跃计数全部写点 ∈ Play 提交点/Update① 结算面——白盒核对零第二写者）；事件回调同步点派发（[Game] 语义）；PCM 访问窗口与 Asset 驱逐并发联测（零撕裂窗口） |
| 性能 | Play 附着 <1µs（含于提交 O(1)）；结算面 O(终止数) 零分配探针 |
| 合规 | **LoadSync 零调用点机读扫描**（ASSET-R02）；Asset Record 内部指针/cpuBlob 跨同步点持有零命中（禁持条款扫描，只允许 Guid/ClipHandle/span 载荷）；Asset Destroy/LRU 决策接口零调用；banned_edges + DEP-R11 全集符号零引用（本叶 Asset 直连为唯一合法面，其余全禁） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| AU4-R1 | clip 活跃 voice 计数写者唯一性 | A=[Game] 单写者（激活于 Play 入队成功点、递减于 Update① 终止结算——终止事件经回写队列由 [Game] 排空时结算，当前）；B=混音侧直接递减（跨线程原子，破坏单写者镜像口径与 THR-R03 结构） | AU-3 clip 表、AU-7 Update①、Busy 前置判定 | 倾向 A（单写者序 = 镜像口径与 §3.3 结构性禁令一致；终止结算已归 Update①，B 引入第二写者无收益） |
| AU4-R2 | 热重载内容版本解析时点 | A=Play 命令构造时（[Game] 提交点）快照内容版本与 span 入命令载荷（当前）；B=混音周期内即时查询（[Audio] 直查 Asset——违接缝唯一性 + 竞态窗口） | AU-2 命令载荷、AU-6 消费面、ASSET-R05 | 倾向 A（混音面零 Asset 符号硬约束；A 使 Pinned 窗口契约在提交点闭合） |
| AU4-R3 | Failed clip 告警计数节流 | A=逐次计数（每次 Play Failed 计一次）；B=同 guid 节流（首次告警 + 计数累计，当前倾向） | 告警面、AU-7 Stats 出口 | 倾向 B（重复 Play Failed 场景日志/计数风暴降噪；计数真值不变，仅告警事件节流） |
| AU4-R4 | ReleaseClip 与 Play 同帧并发序 | A=依赖 [Game] 单写者序（两 API 均 [Game]，天然全序，当前）；B=额外同步原语（排除留档——引入锁无必要） | Busy 前置判定正确性 | 倾向 A（同线程调用序即全序；B 为冗余防御，零竞态场景） |

> 工单移交：AU4-R1~R4 由 engine-architecture-guardian 收集为叶子权衡工单（均 internal/实现面，不触 v1-frozen 语义）。AU-ARB-3（AudioClip 登记名）维持既有登记工单口径，本叶不新开、不落账。
