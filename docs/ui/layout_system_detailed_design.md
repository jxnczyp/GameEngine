# UI 叶子详设：UI-3 布局求值系统与结果输出（layout_system）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，module-implementer 编码闸门开放
> 叶子标记：【叶子，停止拆分】　预估业务 C++ ≈300 行（**≤500 达标，零豁免**；超限裁剪方向预案 = UiStats 采集外置 UI-4 观测面，届时评估，非本层决策）
> 上位文档：[ui_module_detailed_design.md](../ui_module_detailed_design.md) v1.2（R3 回填：UI-ARB-4 = 方案 C，MemTag=UI 落定）§2.3/§2.5/§3.1/§3.3/§3.4/§4.2/§5/§6/§8 · 拆分：[split_L1.md](split_L1.md) §3 UI-3 行（模板参照：asset/registry_detailed_design.md）
> 宪法锚点：ECS-R01/R02/R03/R05/R06 · E-ARB-5 方案 A（GetMutable 授权模型）/THR-R02 v2 · THR-R01/R03 · MEM-R01/R02/R05 · PERF-R02 · DEP-R01/R02/R07/R11
> 依赖权威：[global_deps.md](../global_deps.md) v1.4 `ui: [core, math, asset, ecs, profiler]`（本叶实际使用子集 = ECS + Core + Profiler（观测边打点）+ 层内 UI-1/UI-2；边集合规核对见 §1.3）

**硬红线逐叶合规登记（本叶）**：
- **硬红线 1**：ImGui 符号零引用（DEP-R07 `allowed_dirs` 不含 `src/ui`，[AUTO] 构建即败兜底）+ Editor 符号零引用（DAG 双向无边）+ 窗口绑定/ImGui 平台后端符号零引用（ED-ARB-4 口径）。本叶合规登记行：**求值编排面零上述符号——布局产物经 ECS 数据拉取被消费，消费方不 include UI 头，本叶不感知消费方身份**；
- **硬红线 2**：RenderView/Camera/FrameGraph/DeclareTexture/AddPass/Compile/BindMaterial 符号零引用 + **不登记渲染 Pass** + 顶点展开/上传/合批/DrawCall 统计零实现（UI-ARB-6 方案 A：呈现归消费方）+ Scene/Renderer 符号零引用（banned_edges `{from: UI, to: [Scene, Renderer]}` 增补未落 rules——UI-ARB-3 批处理范围附带，**既有工单引用，非新增**）。本叶合规登记行：**布局产物 = UiLayoutResult 组件值语义，唯一写路径收敛于本叶授权写，零呈现动作**。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| guardian 叶子评审 | 评审通过 | 新模块第二批叶子评审（2026-11-29，归档 MODULE2-LEAF-RELEASE.md）：无硬违规，叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，编码闸门开放 |
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |
| P2-1 | 已核销（批处理回填，2026-11-29） | guardian 批处理裁定（依据 guardian 评审报告 2026-11-29）：§2.1「Renderer 提取系统 PreRender order ≥2000 区间预留登记」的归属由「UI-ARB-5 批处理面」纠正为「上位详设 §9 批处理登记①（UI-ARB-9 附带核销义务，Renderer 侧执行）」——UI-ARB-5 边界仅限 0x000B~0x000E error_segments；其余零改动 |

---

## 1. 模块定位与边界

### 1.1 单一职责

布局 System 的编排与**唯一 UiLayoutResult 写路径**：读写集声明（ECS-R05 权威落点）、PreRender（S2 后，order 1000..1999 区间）单执行点、自根 DFS 遍历与父矩形传递（O(1)/元素）、逐元素 ResolveRect/MeasureText 调度、视觉描述镜像单点写入、visible/zOrder 求值（视口相交剔除）、GetMutable 授权写回、LayoutMs/MeasureMs 两 Zone 打点、UiStats 帧内采集、降级编排（纯色占位/度量估算/深度超限跳过/孤儿节点按根求值）。

### 1.2 做什么 / 不做什么

- **做**：
  - DFS 遍历序（firstChild/nextSibling 链）与父矩形传递栈（帧 Arena，**分配记账 Tag=UI——模块唯一分配点**）；
  - 树深 > maxUiDepth 子树整体跳过 + depthSkippedCount；
  - visible 求值（显式启用位 × 视口相交非空判定；UiViewportRect 经 GetSingletonRead [Any] 只读；上帧残留降级保守判定路径 §5）；
  - zOrder 派生（树深×兄弟序 + 显式抬升位）；
  - 镜像字段单点写入（消费方零回查 UiVisual——双源一致性结构性保证）；
  - GetMutable<UiLayoutResult> 写回（E-ARB-5 方案 A 授权模型，系统执行上下文内）；
  - 调 UI-2 代际校验取度量视图、调 UI-1 三原语；
  - Zone 打点（≤100ns/次，仅 2 Zone/帧，调用归属 UI→Profiler 观测边）；
  - UiStats 逐帧采集（elementCount/visibleCount/layoutMs/measureMs + 各降级计数聚合）；
  - 单执行点 Game 串行默认（Job 并行 = UI-ARB-1 未落定不预设）；布局确定性（同输入序列输出逐位一致）。
- **不做**：资源结算/Pinned（归 UI-2）；原语公式本体（归 UI-1）；组件注册/Zone 登记/序列化钩子（归 UI-4）；顶点展开/上传/合批/Pass 归属（硬红线 2，UI-ARB-6 方案 A——消费方动作，本叶零参与）；命中拾取编排（归上层）；裁剪链/遮罩深度（UI-ARB-9 方案 A 默认不做）；脏标记优化（internal，契约不变）；交互状态写入（写者 = 上层 App 适配，本叶只读）；事件发布（v1 零发布面，UI-ARB-8）。

### 1.3 允许依赖

- **层内**：UI-1（组件读写集 + 三原语）、UI-2（代际校验与只读视图——唯一 Asset 直连叶为 UI-2，本叶零直连）；
- **模块级**：ECS（Query/GetMutable/SystemStage/GetSingletonRead）、Core（FrameTime/FrameArena——Arena 分配记账 Tag=UI）、Profiler（观测边打点调用）——均落 `ui: [...]` 允许集合，**边集合规核对：无缺边、无冲突**。

### 1.4 禁止依赖 / 禁止调用清单

- **Asset 一切符号（经 UI-2 接缝，本叶直连 Asset = 接缝泄漏）**；Ensure/Release 任何直连调用点；
- **UiLayoutResult 布局系统外写路径预留（任何"消费方写/Editor 写"形态禁止——结构性禁令 §3.4，合规扫描外部写路径 = 零）**；
- UiInteractState/UiViewportRect 任何写路径（写者归上层 App 适配，读写集显式声明——本叶只读）；
- **ImGui/Editor 一切符号（硬红线 1）**；**RenderView/Camera/FrameGraph/DeclareTexture/AddPass/Compile/BindMaterial 一切符号（硬红线 2）**；
- 顶点展开/合批/DrawCall 统计实现（UI-ARB-6 + RenderStats 归 Renderer）；裁剪链/遮罩深度实现（UI-ARB-9 方案 A）；事件发布实现（UI-ARB-8）；
- Job 并行化自作主张（UI-ARB-1 落定前不预设）；
- 直接 new/delete（MEM-R01——临时仅 FrameArena 线性分配，Tag=UI）。

---

## 2. 对外公开 API 契约

> 签名记法：伪签名（意图级，非实现，零代码）。线程标注逐 API（THR-R01）：布局系统执行 [Game]（单执行点，E-ARB-5 方案 A 授权模型，THR-R02 v2 写集权威落点）；读写集描述面 [Game]（初始化期注册）；Stats 读面 [Any]（值拷贝）。
> ABI 档位：布局系统读写集契约（含 GetSingletonRead(UiViewportRect)）+ 布局系统执行语义 + visible/zOrder 语义 = **v1-frozen**；UiStats 字段 = **v1-evolving**（只增）；DFS 序/降级编排细节 = internal。
> 失败表达：布局路径无 Result 上抛面（布局系统为无失败降级编排——降级路径 §5 全部"计数 + 回退"不中断帧）；注册面失败（读写集漏声明）归 UI-4 Init Result 表达。

### 2.1 注册与描述面（UI-4 Init 期调用）

```
fn DescribeLayoutReadWriteSet() -> ReadWriteSet
  // [Game]（初始化期）；ECS-R05/THR-R02 v2 读写集声明权威落点：
  //   读 = UiNode, UiRect, UiVisual, UiText, UiInteractState
  //        + GetSingletonRead(UiViewportRect) [Any]（E-ARB-4 口径）
  //   写 = UiLayoutResult
  // 漏声明 = 启动失败（UI-4 Init Result 表达，ECS-R05 校验）；
  // 视口写入方（App 适配/消费方）侧读写集声明义务 = UI-ARB-9 附带义务（引用登记）
fn RegisterLayoutSystem(order: 1000..1999 区间约定) -> Result<void>
  // [Game]（初始化期）；SystemStage v1-frozen（PreRender 组内，S2 同步点 flush+事件派发之后）；
  // 不触碰 SystemStage 枚举面；order 区间 = 文档级约定（Animation 采样 0..999 / UI 布局
  // 1000..1999 / 视口写入方 <1000 先行义务 = UI-ARB-9 附带；Renderer 提取系统 ≥2000 区间
  // 预留登记 = 上位详设 §9 批处理登记①（UI-ARB-9 附带核销义务，Renderer 侧执行——P2-1
  // 归属纠正，2026-11-29，guardian 批处理裁定：UI-ARB-5 边界仅限 0x000B~0x000E
  // error_segments）——引用不自行落账）
```

### 2.2 执行面（ECS 调度器调用，模块内消费）

```
fn LayoutSystemTick(world: World&) -> void
  // [Game]；PreRender 组内单执行点；执行语义（v1-frozen 契约）：
  //   自根深度优先遍历（firstChild/nextSibling 链）→ 逐元素 ResolveRect（父矩形传递，O(1)/元素）
  //   → 视觉描述镜像写入 + 文本度量（含 UiText 元素，经 UI-2 ValidateStyleMetrics 前置判定）
  //   → visible/zOrder 求值 → GetMutable<UiLayoutResult> 写回
  // 线程归属：默认 [Game] 串行（§6 预算内；Job 并行分块 = UI-ARB-1，落定前不预设——
  //   并行化须重证 UiInteractState 上层写与布局读的同步点时序，THR-R02 v2 关联证据链）
fn ReadLayoutStats() -> UiStats
  // [Any]；帧内采集值拷贝读面：{ elementCount, visibleCount, depthSkippedCount,
  //   graphicNotReadyCount, layoutMs, measureMs }（graphicNotReadyCount 聚合自 UI-2 计数）；
  // QueryUiStats 聚合发布归 UI-4（本叶仅采集）
```

### 2.3 求值语义（v1-frozen 登记）

- **可见性**：visible = 显式启用（UiInteractState.enabled 或层级隐藏位）且 screenRect 与视口矩形（UiViewportRect 单例）相交判定非空；**UI 不感知 Camera/RenderView（硬红线 2）**；视口承载 = ECS 单例组件：读方本叶 GetSingletonRead [Any]（E-ARB-4 口径）、写方 = App 适配/消费方（读写集显式声明 ECS-R05、UI 零写入路径）；**生效时序：写入方与布局系统同为 PreRender 组内成员，写入方 order <1000（先于 UI 布局区间 1000..1999），本帧写入本帧生效**；裁剪/遮罩深度语义 = UI-ARB-9（方案 A 默认 = 仅视口外剔除 + zOrder）；
- **zOrder**：树深×兄弟序派生 + 显式抬升位（v1-evolving 扩展位）；
- **镜像**：UiLayoutResult 视觉描述镜像字段由布局系统单点写入，消费方禁回查 UiVisual（双源一致性结构性保证）；
- **确定性**：同组件输入序列 → UiLayoutResult 输出逐位一致（锚点公式 v1-frozen 语义验证）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：UiLayoutResult 所有权归 ECS Archetype 存储（chunk 宿主记账 Tag=ECS）；本叶自有状态 = UiStats 采集值结构 + 降级计数（值语义，[Any] 读原子性）+ 帧内遍历临时——**无模块自有长生命周期对象**；写路径唯一性：UiLayoutResult 唯一写者 = 本叶布局系统（授权模型）；UiInteractState/UiViewportRect 零本叶写路径（写者归上层，读写集声明闭环 ECS-R05）。
- **生命周期**：系统实例生命周期 = Init 注册 → Shutdown 注销（UI-4 编排）；遍历临时生命周期 = 单帧布局执行区间（Arena 帧末重置）。
- **帧内临时**：遍历栈、父矩形传递缓冲、文本度量暂存走 Core FrameArena（MEM-R02：Arena 对象禁跨帧持有）；稳态零堆分配（MEM-R05）——布局路径唯一允许的分配 = Arena 线性分配，**记账 Tag=UI（UI-ARB-4 方案 C 落定，模块唯一分配点）**；遍历栈实现形态权衡 = §9 U3-1。
- **指针/引用约束**：GetMutable 授权写仅在系统执行上下文内有效（E-ARB-5 方案 A）；禁裸指针外泄布局态（THR-R03：组件写路径全部收敛 [Game] 授权模型）；禁跨同步点持有 ChunkView/查询视图。

---

## 4. 关键时序流程

### 4.1 初始化

本叶无独立 Init——Describe/Register 由 UI-4 Init 期调用（读写集校验漏声明 = 启动失败，ECS-R05）；Query 注册（布局查询 with UiRect / 结果查询 with UiLayoutResult 供消费方复用）归 UI-4。

### 4.2 每帧更新（ECS §4.2 权威流水线的本叶展开）

```
[Game 帧 N · S1 同步点] 结构变更命令 flush 后
  → RunSystems(PrePhysics)/RunSystems(PostPhysics)：本叶零系统登记（流水线原样经过；
    上层 App 适配层在该窗口内完成交互状态写入——UI-ARB-8 通道契约，与本叶无涉）
→ [S2 同步点] CommandBuffer flush + 事件派发
→ RunSystems(World&, PreRender)                        ← 本叶执行点（S2 之后）
  → Animation 采样系统先行（order 0..999）
  → 视口写入方（App 适配/消费方，PreRender 组内成员）写入 UiViewportRect 单例
    （order <1000，本帧写入本帧生效——UI-ARB-9 附带义务；本帧未写入 = §5 降级路径）
  → LayoutSystemTick（order 1000..1999）：
    → Query(读 UiNode/UiRect/UiVisual/UiText/UiInteractState + GetSingletonRead(UiViewportRect))
      自根 DFS 遍历（Zone: LayoutMs 起）
    → 逐元素 UI-2 代际校验（失效 → 本帧纯色回退 + 计数）→ UI-1 ResolveRect（父矩形传递）
    → 含 UiText 元素：UI-2 ValidateStyleMetrics → UI-1 MeasureText（Zone: MeasureMs）
    → visible/zOrder 求值 → GetMutable<UiLayoutResult> 写回（授权模型，THR-R02 v2）
→ 渲染提取/上层适配消费：消费方经 ECS 查询拉取 UiLayoutResult（PreRender 系统产物，S2 后；
  消费方不 include UI 头，仅见组件类型——硬红线 2；Renderer 提取系统 PreRender order ≥2000
  区间预留登记 = 批处理引用，顶点展开/上传/合批/Pass 全部为消费方动作，本叶零参与）
→ 回写：UiStats 更新（elementCount/visibleCount/layoutMs/measureMs + 各降级计数聚合）
```

### 4.3 异步路径

本叶零异步面（资源异步由 UI-2/Asset 承载，本叶经同步 Acquire/Err 分支消费降级）；Job 并行 = UI-ARB-1 未落定不预设。

### 4.4 销毁

系统注销随 Shutdown（UI-4 编排，THR-R09 段位）；无 Job 依赖（UI-ARB-1 若落定并行：取消/等待布局 Job 有界超时，THR-R08，随裁决并入本段）；帧 Arena 临时随帧末重置，无跨帧滞留。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 图形资源未 Ready / Failed / 句柄失效（UI-2 Err 分支） | 该元素本帧纯色/占位回退 + GraphicNotReady 计数（分支经 UI-2 GraphicCounters 区分） | 不排队、不阻塞主线程；Ready 后下帧自动取真内容 |
| 字体图集度量不匹配 | 该文本元素度量回退（估算宽度）+ DEBUG 计数 | 输出估算布局兜底；不做运行时光栅化兜底 |
| UI 树深度超 maxUiDepth | 该子树整体跳过 + depthSkippedCount + 告警 | 不崩溃；上限 = 配置常量，调整须回归 §6 |
| 父链断裂/孤儿节点（parent 指向死实体） | 该元素按根矩形求值 + DEBUG 告警计数（悬亡 Entity 经代际校验自然暴露，ECS-R03） | 不崩溃；树修复归编辑方（App/上层） |
| 视口写入方未执行/UiViewportRect 本帧未写入 | 沿用上帧单例值做相交判定 + DEBUG 告警计数（写入方 order 先行义务由 ECS-R05 读写集声明 + UI-ARB-9 附带义务保证，违约 = 工程错误） | 不崩溃；可见性剔除降级为保守判定 |
| 布局耗时超预算 | Perf 面板红色 + Zone 数据定位 | 不截断布局（正确性优先）；并行化 = UI-ARB-1；脏标记优化归 internal |
| 稳态堆分配 >0（MemTag 监控） | PERF 面板按 Tag=UI 定位分配点（唯一分配点 = 本叶 Arena 临时） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现零堆分配（Arena 线性分配除外） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 布局求值全链（Game 串行默认，S2 后 PreRender 单执行点） | ≤0.3ms @1000 元素 | PERF-R02 Game 线程 8ms 预算分配（≤4%）；UI-ARB-1 若并行则收紧至 ≤0.15ms |
| 单元素锚点求值 | O(1)，<0.3µs | ResolveRect 纯函数（UI-1 承载） |
| 文本度量 | ≤0.1ms @256 文本元素（查表 O(字符数)） | UI-1 承载 + UI-2 视图前置判定 |
| 资源接缝份额（Acquire 链路） | ≤0.05ms @1000 元素 | 本叶预算对 UI-2 的分配（UI-2 §6 对账口径） |
| chunk 占用 | 典型全量 ≈296 B → 16KB chunk ≈54 元素/chunk；文本密集 archetype 有效率告警线 ≥85% | ECS-R01（核算链权威 = UI-1 §2.3） |
| 打点开销 | 2 Zone ≤100ns/次 | 06 §3 CPU Zone 口径（设施经 Core 边、调用归属 UI→Profiler 观测边） |

- **热点函数**：DFS 树遍历与父矩形传递、ResolveRect 求值内环（UI-1）、文本度量查表（UI-1）、UiLayoutResult 写回（SOA 列访问由 ECS ChunkView 组织，调用方口径同 Math §6）；
- **性能风险点**：① 文本密集界面 chunk 有效率下降（FixedStr64 占用主导——容量与 archetype 组织调整须回归核算表，基线 ≈296 B）；② 每帧全量重算在万级元素时逼近预算（脏标记优化归 internal，契约不变；UI-ARB-1 并行化为预案）；③ UiLayoutResult 镜像字段与 UiVisual 双源一致性（镜像单点写入 + 消费方禁回查，并发用例覆盖 §8）；
- **压测指标**（进回归基准，与 06 §3 机制联动；chunk 占用按 ≈296 B/约 54 元素 per 16KB chunk 对账）：1000 元素 × 5 层树 @60fps，layoutMs 中位 ≤0.3ms；256 文本元素度量 ≤0.1ms；30 分钟长跑零泄漏、稳态零堆分配（MemTag 速率表，Tag=UI）；布局确定性：同组件输入序列 → UiLayoutResult 输出逐位一致。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**；UiLayoutResult 为每帧派生数据**不序列化**（派生组件不登记序列化钩子，规则归 UI-4 登记）；组件序列化钩子面归 UI-1（字段清单）/UI-4（登记动作）；
- 本叶无资源格式、无迁移器挂载点（资源面归 Asset，UI-ARB-3 引用）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | DFS 遍历序与父矩形传递正确性（5 层树 golden 对账）；视觉描述镜像与 UiVisual 一致性；visible/zOrder 求值；视口相交剔除（UiViewportRect 单例写入 → 本帧布局生效，写入方 order <1000 先行时序用例）；UiStats 采集与事件对账（elementCount/visibleCount/layoutMs/measureMs） |
| 边界 | 树深 = 1/32/maxUiDepth+1（超限子树跳过计数）；单根/多根/孤儿节点求值；空树/零元素；视口矩形与 screenRect 恰好相切/零面积相交（剔除边界两态）；文本空串元素零 MeasureText 调用 |
| 异常 | GraphicNotReady 全链（Loading→Ready→布局取真 与 Loading→Failed→持续回退 两分支，联动 UI-2）；句柄代际失效纯色回退；StyleResourceMismatch 度量估算回退；父链断裂按根求值；上帧 UiViewportRect 残留降级路径；布局确定性逐位一致 golden |
| 并发 | 布局系统写集校验（UiLayoutResult 外部写路径扫描 = 零）；[Any] ReadLayoutStats/GetSingletonRead 与 [Game] 布局写并发无数据竞争（E-ARB-5 授权模型用例）；S2 同步点 flush 后 QueryView 一致性；上层 App 适配层 S1 窗口写 UiInteractState 与布局系统 S2 后读的时序隔离验证；视口写入方迟于布局区间 = 违约检出（order 时序用例）；镜像双源一致性（布局单点写入断言）；若 UI-ARB-1 落定并行：分块写互斥/Job 超时降级串行 |
| 性能 | §6 压测项进回归基准；layoutMs/measureMs Zone 与 UiStats 对账；Zone 仅 2 处审计 |
| 合规 | Asset 直连符号零命中（接缝泄漏扫描）；UiInteractState/UiViewportRect 写路径零命中；顶点展开/合批/Pass 声明符号零命中（硬红线 2）；ImGui/Editor 符号零命中（硬红线 1）；直接 new/delete 零命中（Arena 线性分配除外） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| U3-1 | 遍历临时承载实现：帧 Arena 线性分配（当前，模块唯一 Tag=UI 分配点）vs 定深栈内联（maxUiDepth=32 上界 → 栈上定容缓冲，Arena 分配点消除、Tag=UI 记账转零） | A=帧 Arena（split_L1 落位口径，与 Core 帧契约对齐）；B=定深栈（零 Arena 分配，但深度上限翻案须联动 maxUiDepth 配置语义） | MEM-R02/R05、UI-ARB-4 记账面、§6 预算 | 倾向 A（split 落位口径优先；B 为零分配演进项，记账面变化须随 MemTag 审计同步） |
| U3-2 | 降级计数汇聚面：本叶逐项计数 + UiStats 聚合（当前）vs 计数下沉 UI-2/UI-4 各自维护 | A=本叶单点汇聚（Stats 语义单源，对账简单）；B=分散维护（各降级路径自治，但聚合面出现双源） | §5 降级面、UI-2 计数面、UI-4 聚合面 | 倾向 A（graphicNotReadyCount 聚合自 UI-2 已为 B 的最小化形态，不再扩散） |
| — | **既有模块级工单引用（非本叶新增）**：UI-ARB-1（布局线程归属——默认 Game 串行，倾向维持 A 默认表述，预算内）；UI-ARB-6（顶点展开归属——倾向方案 A，方案 B 触硬红线 2 解释面）；UI-ARB-9（裁剪/深度语义——倾向方案 A 最小裁剪；≥2000 区间预留 = 上位详设 §9 批处理登记①，Renderer 侧执行——P2-1 归属纠正 2026-11-29，非 UI-ARB-5 面）；UI-ARB-8（交互通道——倾向方案 A 零事件面） | — | — | 引用留档 |
