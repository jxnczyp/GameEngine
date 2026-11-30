# UI 叶子详设：UI-2 图形资源消费与句柄结算（graphic_lifecycle）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，module-implementer 编码闸门开放
> 叶子标记：【叶子，停止拆分】　预估业务 C++ ≈210 行（**≤500 达标，零豁免**）
> 上位文档：[ui_module_detailed_design.md](../ui_module_detailed_design.md) v1.2（R3 回填：UI-ARB-4 = 方案 C，MemTag=UI 落定）§2.4/§2.5/§3.2/§3.4/§4.3/§5/§8 · 拆分：[split_L1.md](split_L1.md) §3 UI-2 行（模板参照：asset/registry_detailed_design.md）
> 宪法锚点：ASSET-R01/R02/R03/R05/R06 · API-R04 · MEM-R01/R04/R05 · THR-R01/R04 · DEP-R01/R02/R07/R11
> 依赖权威：[global_deps.md](../global_deps.md) v1.4 `ui: [core, math, asset, ecs, profiler]`（本叶实际使用子集 = Asset + Core + 层内 UI-1；边集合规核对见 §1.3）

**硬红线逐叶合规登记（本叶）**：
- **硬红线 1**：ImGui 符号零引用（DEP-R07 `allowed_dirs=["src/editor/","src/core/debug/overlay/"]` 不含 `src/ui`，[AUTO] 构建即败兜底）+ Editor 符号零引用（DAG 双向无边）+ 窗口绑定/ImGui 平台后端符号零引用（ED-ARB-4 口径）。本叶合规登记行：**Asset 接缝面零上述符号**（接缝仅通 Asset/Core/UI-1，无 GUI 面）；
- **硬红线 2**：RenderView/Camera/FrameGraph/DeclareTexture/AddPass/Compile/BindMaterial 符号零引用 + **不登记渲染 Pass** + 纹理上传/GPU 侧一切符号零引用（**解码产物归 Asset Record，UI 零 GPU 面**）+ Scene/Renderer 符号零引用（banned_edges `{from: UI, to: [Scene, Renderer]}` 增补未落 rules——UI-ARB-3 批处理范围附带，**既有工单引用，非新增**）。本叶合规登记行：**本叶只持 Guid/AssetHandle 票据，零 RenderView/纹理上传/GPU 符号**。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| guardian 叶子评审 | 评审通过 | 新模块第二批叶子评审（2026-11-29，归档 MODULE2-LEAF-RELEASE.md）：无硬违规，叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，编码闸门开放 |
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

模块对 Asset 的**唯一接缝叶**：UI 图形/字体图集加载与释放（EnsureGraphicLoaded/ReleaseGraphic）、布局引用期 Pinned 驱动（SetPinned/Unpin，防 LRU 驱逐撕裂 ASSET-R03）、同步点引用结算批量提交（Asset SubmitRefDeltas 口径）、句柄代际校验与只读度量视图供给（AtlasMetrics 只读视图）、Ready/Failed/失效三降级路径计数、帧末 Pinned 对账兜底（Retain/Release 守恒，Asset §8 口径）。

### 1.2 做什么 / 不做什么

- **做**：
  - EnsureGraphicLoaded（Load 异步语义，ASSET-R02 禁同步；重复调用返回同一句柄幂等）；
  - ReleaseGraphic（引用结算 + Unpin；**资源销毁权归 Asset evictor，本叶无 Destroy 权防双重销毁**）；
  - 每帧代际校验取只读度量视图（热重载 ASSET-R05：句柄不变只换内容版本，代际感知零契约动作）；
  - Loading 中 GraphicNotReady 计数 + Failed 持续回退计数 + 句柄失效 DEBUG 计数；
  - 实体销毁漏项帧末对账（Retain/Release 守恒兜底）；
  - StyleResourceMismatch 判定面（字体图集度量元数据与引用不匹配：字形缺失/字号不支持）；
  - UI-ARB-3 未决项登记面（资源形态默认表述 = UI 图形复用 Texture2D + 字体图集 FontAtlas 新增；**登记时点约束 = 先于叶子编码，本叶不自行落账**）。
- **不做**：字形光栅化/图集生成/距离场生成（归离线导入器/Asset 面）；资源格式定义/解码归属决策（UI-ARB-3 登记工单）；布局求值与度量计算本体（归 UI-1 原语/UI-3 调度——本叶只供视图不解算）；Asset LRU 驱逐决策（驱逐权归 Asset）；Zone 打点（归 UI-3 编排层）；布局系统注册/Stats 聚合（归 UI-3/UI-4）。

### 1.3 允许依赖

- **层内**：UI-1（UiVisual/UiLayoutResult 的 Guid 消费契约面 + 错误码段值）；
- **模块级**：Asset（Load/LoadState/SetPinned/Unpin/SubmitRefDeltas/GetFailure）、Core（Result/Handle/EventBus 消费 AssetLoaded 事件）——均落 `ui: [...]` 允许集合，**边集合规核对：无缺边、无冲突**；
- **说明**：Math/ECS/Profiler 在模块允许集合内但本叶零使用点（零使用登记，非禁止冲突）。

### 1.4 禁止依赖 / 禁止调用清单

- Math 求值语义符号（锚点公式/度量查表——本叶只供视图不解算）；
- UiLayoutResult 任何写路径（唯一写者 = UI-3 布局系统）；
- **LoadSync 任何调用点（ASSET-R02，白名单零登记，[AUTO] 机读核对项）**；
- **Asset Record 内部指针/cpuBlob 指针跨同步点持有（只允许 Guid/AssetHandle 票据）**；
- Asset evictor/Destroy 接口（无销毁权）；Asset LRU 驱逐接口（无驱逐决策权）；
- 布局系统内部符号（UI-3 不反向依赖本叶之内的私有面——层内单向边仅 UI-3→UI-2 公共接缝面）；
- **ImGui/Editor 一切符号（硬红线 1）**；**RenderView/纹理上传/GPU 侧一切符号（硬红线 2）**；Scene/Renderer 一切符号（banned_edges 机读边）；
- 直接 new/delete（MEM-R01——**零分配面**，计数器为值字段非堆结构）。

---

## 2. 对外公开 API 契约

> 签名记法：伪签名（意图级，非实现，零代码）。线程标注逐 API（THR-R01）：Ensure/Release/Pin 结算/对账 [Game]（引用登记与结算收敛主线程同步点口径，与 Asset [Game] 写面对齐）；代际校验与计数读面 [Any]（原子读/值拷贝，无共享可变状态写）。
> ABI 档位：EnsureGraphicLoaded/ReleaseGraphic 签名 = **v1-frozen**（上位详设 §2.6 总表）；AtlasMetricsView 形态 = **v1-evolving 待登记**（UI-ARB-3 引用，落定前零冻结）；判定/对账/计数面 = internal（层内消费，UI-3/UI-4 调用）。
> 失败表达统一口径：可失败 API 一律 `Result<T>`——错误码经 Result.code 携带，失败上下文经 MakeErr 走 Log（API-R04 错误不静默）。

### 2.1 模块公共面（跨模块可见，经模块门面转发——门面归属权衡 = UI-4 详设 §9 U4-1）

```
fn EnsureGraphicLoaded(graphicGuid: Guid) -> Result<AssetHandle>
  // [Game]；Load（异步语义，ASSET-R02：同步加载禁用，LoadSync 白名单零登记）；
  // 重复调用返回同一句柄（幂等）；成功路径内联 Pinned 登记（布局引用期防 LRU 驱逐撕裂，
  //  ASSET-R03）——Pinned 驱动粒度权衡 = §9 U2-2；
  //  IO 线程解码，THR-R04：IO 产物经队列交主线程装配，本 API 无 IO 阻塞
fn ReleaseGraphic(graphicGuid: Guid) -> Result<void>
  // [Game]；Unpin + 引用结算（经 Asset SubmitRefDeltas 同步点批量提交口径）；
  // 资源销毁权归 Asset evictor——本 API 无 Destroy 权；重复/未引用 Release → Result 错误不静默
```

### 2.2 层内消费面（UI-3 每帧调用 / UI-4 观测核账）

```
fn AcquireAtlasMetricsView(graphicGuid: Guid) -> Result<AtlasMetricsView>
  // [Game]；每帧布局期调用：句柄代际校验（MEM-R04 结构性保证）→ Ready 则返回字体图集元数据
  //  只读值视图；生命周期 = 调用帧内（禁跨同步点缓存 Record 内部指针——视图为拷贝出值面或
  //  即时校验读面，形态权衡 = §9 U2-1）；LoadState 判定分支见 §4.2
fn ValidateStyleMetrics(view: AtlasMetricsView, fontSizePx: f32, content: string_view) -> Result<void>
  // [Game]；StyleResourceMismatch 判定面：字形缺失/字号不支持 → Err(0x000E_0002)（可查）；
  // 通过 → UI-3 走 MeasureText 原语正常路径
fn ReconcilePinnedLedger() -> u32
  // [Game]；帧末对账：实体销毁漏项兜底（Retain/Release 守恒，Asset §8 口径），返回漏项计数；
  // 漏项自动补 Unpin + 结算，DEBUG 告警
fn ReadGraphicCounters() -> GraphicCounters
  // [Any]；值拷贝读面：{ notReadyCount, failedCount, staleHandleCount, reconcileLeakCount }
  // 供 UI-3 UiStats 采集与 UI-4 观测核账（MemTag=UI 面内零分配读出）
```

### 2.3 错误码与线程/ABI 汇总

- 错误码：0x000E_0001 GraphicNotReady（Loading 中/加载 Failed/句柄代际失效三态统一入口，分支经 GraphicCounters 区分）/ 0x000E_0002 StyleResourceMismatch / 通用（InvalidParam/NotFound）复用 Core 通用段 0x0001；
- 线程约束：引用登记/结算/Pinned 驱动全部收敛 [Game]；AssetLoaded 事件经 Core EventBus 总线于 Game 同步点消费（THR-R03 可见性契约）；[Any] 读面零写共享。
- ABI 稳定标记：Ensure/Release = v1-frozen；AtlasMetricsView = v1-evolving（UI-ARB-3 落定前零冻结）；Validate/Reconcile/Counters = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：UI 图形/字体图集解码产物归 Asset Record（cpuBlob，Asset §3.1 所有权条款）——本叶仅持 Guid/AssetHandle（API-R06：长期存活引用一律代际句柄）；Pinned 标志位由本叶经 Asset SetPinned 驱动、归属 Asset；GraphicCounters 为模块内值结构（[Any] 读，原子计数），零堆结构。
- **生命周期**：句柄生命周期 = 布局引用登记（Ensure）→ 解除（Release）→ Asset evictor 销毁（本叶零参与）；引用解除后 Unpin；引用结算经 Asset SubmitRefDeltas 同步点批量提交；资源形态登记名以 Asset §2.2 登记表为准（现无 UI 资源形态——UI-ARB-3，不自行落账）。
- **指针/引用约束**：禁跨同步点缓存 Asset Record 内部指针/度量数据内部指针（Asset §3.1 禁持条款，[AUTO] 机读扫描项）；视图产出零裸指针外泄（拷贝值面/即时校验读面，§9 U2-1）；句柄代际失效 = 结构性保证（MEM-R04）。
- **内存**：**零分配面（MemTag v1.2 Tag=UI 落定在本叶零记账点——UI-ARB-4 方案 C）**；计数器/对账暂存为栈上值；稳态堆分配 0/帧（MEM-R05）。

---

## 4. 关键时序流程

### 4.1 初始化

本叶无独立 Init（模块 Init/Shutdown 唯一入口 = UI-4）；Ensure 首次调用即登记引用面，无预加载动作。

### 4.2 更新（每帧布局期的资源侧展开，被 UI-3 编排调用）

```
布局引用该资源的元素求值前：
  AcquireAtlasMetricsView(graphicGuid) → 代际校验：
  ├─ LoadState=Loading → Err(GraphicNotReady) + notReadyCount++（本帧该元素纯色/占位回退，
  │   由 UI-3 编排；不排队自动重算、不阻塞主线程）
  ├─ LoadState=Failed → Err(GraphicNotReady) + failedCount++（GetFailure 原因链可查，API-R04；
  │   持续回退 + DEBUG 计数）
  ├─ 代际失效（热重载期/驱逐竞态窗口）→ Err(GraphicNotReady) + staleHandleCount++（DEBUG 计数；
  │   下帧重校验——句柄代际结构性保证，不崩溃）
  └─ Ready → Ok(view)（热重载：句柄不变只换内容版本，ASSET-R05 代际感知自动取新内容，
      零契约动作）→ ValidateStyleMetrics → 通过则 UI-3 走度量正常路径
帧末：ReconcilePinnedLedger()（实体销毁漏项兜底 + DEBUG 告警计数）
```

### 4.3 异步路径

```
EnsureGraphicLoaded → Asset Load（异步，IO 线程解码，THR-R04：IO 产物经队列交主线程装配）
  → Ready（AssetLoaded 事件经 Core EventBus，Game 同步点消费）→ Pinned 已生效（Ensure 登记期）
    → 下帧布局取真内容
  → Failed（Asset GetFailure 原因链查询，API-R04 显式失败终态）→ 持续回退 + 计数
契约：主线程零 IO 等待（ASSET-R06 ≤1ms 红线由 Asset 侧保证；本叶 LoadSync 白名单零登记）
```

### 4.4 销毁

```
关停序列由 UI-4 驱动（THR-R09 段位）：停产帧 → 最后一次 RunSystems 完成 → 全部布局引用图形
  逐一 ReleaseGraphic（Unpin + 引用结算，资源销毁权归 Asset evictor——本叶无 Destroy 权）
  → 帧末 ReconcilePinnedLedger 终局对账 → 本叶计数结构随模块析构（零 GPU 资源、零 Job 依赖）
```

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 图形资源 Loading 中被布局引用 | Err(GraphicNotReady) + notReadyCount++；UI-3 本帧纯色/占位回退 | 不排队、不阻塞主线程；Ready 后下帧自动取真内容 |
| 图形资源加载 Failed | GetFailure 原因链可查；failedCount++；持续回退 + DEBUG 计数 | 不崩溃；依赖传播链由 Asset 保证 |
| 布局引用句柄代际失效 | Err(GraphicNotReady) + staleHandleCount++；本帧回退；下帧重校验 | 不崩溃（MEM-R04 代际保证） |
| 字体图集度量不匹配 | Err(StyleResourceMismatch)（0x000E_0002 可查）；UI-3 度量回退（估算宽度）+ DEBUG 计数 | 输出估算布局兜底；不做运行时光栅化兜底 |
| 重复 Release / 未引用 Release | Result 错误（NotFound/InvalidParam）不静默 | 不崩溃；编辑方/编排方调用序责任 |
| 实体销毁时布局引用存在 | ReconcilePinnedLedger 帧末兜底：自动补 Unpin + 结算 + 漏项计数 | DEBUG 对账计数（Retain/Release 守恒，Asset §8 口径） |
| UI-ARB-3 登记名未落定前编码启动 | 本叶资源形态按默认表述（Texture2D 复用 + FontAtlas 新增）登记**待确认态**；Load 编译依赖登记名前置确认 | 登记时点约束 = 先于叶子编码（split_L1 §4 待办②），违时序 = 构建期拦截 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| AcquireAtlasMetricsView（每帧热路径） | O(1) 代际校验，<1µs/元素 | 校验 + 状态判定 + 视图产出 |
| Ensure/Release | 非每帧热路径（引用登记期动作）；O(1) 摊还 | 幂等去重经 Guid 表 |
| 主线程 IO 等待 | **0**（无 LoadSync 调用点） | ASSET-R02/R06 |
| 堆分配 | **0/帧**（零分配面，Tag=UI 落定零记账点） | MEM-R05 |
| UI 资源 CPU 驻留 | 账本归 Asset（06 §2 "其他 15%" 份额内）；本叶无预算决策权 | MEM-R07 联动 |

- **热点**：Acquire 代际校验内环（每元素每帧）；
- **压测指标**（进回归基准）：1000 元素 × 5 层树 @60fps 中 Acquire 链路合计 ≤0.05ms（UI-3 §6 预算分配的接缝份额，对账口径归 UI-3）；30 分钟长跑零泄漏、Retain/Release 守恒零漏项、LoadSync 调用点零命中（[AUTO] 机读回归）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**；UI 资源格式（图集/字体图集容器）、导入器、迁移器全部归 Asset（Asset §7 登记表 + §2.9 迁移器规则）——Asset §2.2/§7 现未登记 UI 资源形态，**登记为工单 UI-ARB-3，不自行落账**（默认表述：UI 图形复用 Texture2D + 字体图集新增 FontAtlas，含 AtlasMetrics 度量元数据）；
- 组件字段内资源引用一律 Guid 文本（ASSET-R01，由 UI-1 组件布局承载，本叶零序列化面）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Ensure 幂等（重复调用同句柄）；Ensure→Pinned 生效→Acquire Ready 取视图；Release→Unpin + 结算落地（SubmitRefDeltas 对账）；热重载句柄不变换版本、Acquire 自动取新内容（零契约动作）；GraphicCounters 读面与实际事件对账 |
| 边界 | Loading→Ready 时序窗口（前帧回退后帧取真）；Loading→Failed 分支；Null texGuid 元素零 Acquire 调用（纯色直通）；同帧多元素引用同资源（单句柄复用）；Reconcile 漏项恰为 0/1/N |
| 异常 | 句柄代际失效回退路径（热重载期/驱逐竞态窗口模拟）；StyleResourceMismatch 判定（字形缺失/字号不支持两态）；重复 Release/未引用 Release 错误不静默；实体销毁漏项帧末兜底对账；GetFailure 原因链可查 |
| 并发 | Ensure [Game] 单线程收敛断言；[Any] ReadGraphicCounters 与 [Game] 计数递增并发无数据竞争（原子计数 + TSAN）；AssetLoaded 事件 Game 同步点消费时序（THR-R03）；IO 线程产物队列交主线程装配（THR-R04）与主线程零等待验证 |
| 性能 | Acquire 链路 <1µs p99；主线程 IO 等待零断言（探针）；稳态零堆分配（分配探针，Tag=UI 面零记账点对账） |
| 合规 | LoadSync 调用点零命中（[AUTO] 机读）；Record 内部指针跨同步点持有零命中（[AUTO] 扫描）；Destroy/LRU 驱逐接口零调用；ImGui/Editor/RenderView/GPU 侧符号零引用（硬红线 1/2 双扫描） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| U2-1 | AtlasMetricsView 形态与生命周期：拷贝出值面（调用帧内安全，校验后零滞留）vs 即时校验读面（零拷贝，视图生命周期强绑定调用上下文） | A=拷贝值面（禁持条款最稳，度量数据量小成本可忽略）；B=即时读面（零拷贝，但视图滞留约束需 [AUTO] 之外的运行时护栏） | Asset §3.1 禁持条款、UI-3 每帧热路径、UI-ARB-3 登记形态联动 | 倾向 A（B 需运行时护栏，复杂度不成比例） |
| U2-2 | Pinned 驱动粒度：引用登记期逐资源 SetPinned/Unpin（当前）vs 帧级引用集批量结算（帧末统一） | A=逐资源登记（与 Ensure/Release 幂等语义同构，漏项对账简单）；B=帧级批量（结算合并收益，但引用登记窗口内驱逐竞态面变大） | ASSET-R03、Asset SubmitRefDeltas、§4.2 时序 | 倾向 A（B 为引用量万级以上时的演进项，先例对账口径不变） |
| — | **既有模块级工单引用（非本叶新增）**：UI-ARB-3（资源形态登记 + 装配位回填 + banned_edges 增补批处理；登记时点约束 = 先于叶子编码）；UI-ARB-5（0x000E 段回填批处理） | — | — | 引用留档 |
