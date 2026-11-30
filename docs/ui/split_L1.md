# UI 模块 · 第一层拆分文档（split_L1）

> 上位文档：[ui_module_detailed_design.md](../ui_module_detailed_design.md) v1.2（评审 R1 通过 + R2 修订核销 + R3 ⑪~⑲批次决议回填：**UI-ARB-4 = 方案 C，MemTag=UI 落定**；决议归档 [MODULE-BATCH-ARB11-19](../arbitration_records/MODULE-BATCH-ARB11-19.md) + [UI-ARB-4.md](../arbitration_records/UI-ARB-4.md)）
> 依赖规则权威：[01_modules_dag.md](../01_modules_dag.md) §3.1 + [global_deps.md](../global_deps.md) v1.4（`ui: [core, math, asset, ecs, profiler]`；profiler 为显式允许观测边——业务打点调用归属此边，Zone 设施原语经 UI→Core 边，详设 §2.5 双通道口径）
> **硬红线（工单包⑭决议确认，逐叶强制登记）**：
> - **硬红线 1**：ImGui 符号零引用（DEP-R07 [AUTO]，UI 不在白名单，出现即构建失败）+ Editor 符号零引用（DAG 双向无边，编辑器展示/编辑运行时 UI 一律经 App/上层适配）+ 窗口绑定/ImGui 平台后端符号零引用（ED-ARB-4 口径：绑定面归 Editor 自有体系）；
> - **硬红线 2**：RenderView/Camera/FrameGraph/DeclareTexture/AddPass/Compile/BindMaterial 符号零引用 + Scene/Renderer 符号零引用（DEP-R11 字面 + banned_edges 机读 {from: UI, to: [Scene, Renderer]}，UI-ARB-3 批处理附带增补）——UI 只产布局/绘制原语数据，呈现全部归消费方，消费通道 = ECS 组件数据拉取（消费方不 include UI 头）。
> 拆分者：module-splitter　状态：**v1.0 待 engine-architecture-guardian 校验**（依赖方向、循环依赖、粒度合理性）
> 拆分文档随叶子冻结落卷（2026-11-29，9 新模块叶子批次）一并冻结
> 约束遵守声明：本文档只做拆分（职责边界 + 依赖接缝 + 禁止清单 + 行数预估），不设计 API 细则、不写时序、不写代码；层内依赖全部落在父模块 DAG 允许集合内（global_deps v1.4 五边）。

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1 —— UI = "UI 组件树 + 样式/图形资源 → 逐元素布局结果（屏幕矩形 + 绘制原语描述）"的求值器；ECS+Asset 双消费，数据拉取不推送，输出 UiLayoutResult 组件供消费方经 ECS 查询拉取（只见组件类型，不 include UI 头）。
2. **天然断层**：详设内容存在四条低耦合轴线，按"数据/职责"切分（非按 UI 面板随意切分）：
   - **契约底座轴**（§2.1 v1-frozen 组件布局 + 布局原语签名 + §2.5 错误码段）：六组件 + UiViewportRect 单例的类型定义点 + ResolveRect/MeasureText/HitTest 三纯函数原语——无状态无副作用值语义面，与编排/资源消费零共享状态；**v1-frozen 公式与 ABI 底座天然落位于此**；
   - **资源消费轴**（§2.4 + §4.3 异步路径）：图形/字体图集加载/释放、Pinned 驱动、句柄代际校验取只读度量视图、Ready/Failed/失效三降级路径计数——单一对接 Asset 的接缝，其余叶不触碰 Asset 符号；
   - **求值编排轴**（§2.3 布局系统 + §4.2 每帧展开）：读写集声明、PreRender 单执行点、DFS 遍历与父矩形传递、锚点求值/文本度量调度、visible/zOrder 求值、GetMutable 授权写 UiLayoutResult、Zone 打点、Stats 更新——唯一布局结果写路径所在；
   - 横切面**模块生命周期与观测**（§4.1 Init / §4.4 关停 / §2.5 观测 / §7 序列化钩子 / MemTag 核账），体量不足以各叶分摊注册逻辑，独立成叶收敛 Init/Shutdown 唯一入口。
3. **仲裁决议对拆分的影响**：
   - **UI-ARB-4 方案 C（MemTag=UI，工单包⑭落定）**：**不设独立记账子块**——Tag=UI 为模块级约定（见 §2 MemTag 落位段），分配点仅存在于求值编排叶的帧 Arena 临时；UI-1/UI-2/UI-4 设计为零分配面（组件驻留 ECS chunk 记账归 Tag=ECS 宿主口径，不重复记账）；"暂以 GeneralHeap/FrameArena 承接"过渡注记已随 R3 回填移除，本文一律按落定值登记；
   - **UI-ARB-9（R2 P2-2 落名）**：视口矩形承载机制 = ECS 单例组件 UiViewportRect——**类型定义落位契约底座叶**，布局系统经 GetSingletonRead [Any] 只读消费（E-ARB-4 口径）；写入方（App 适配/消费方，order <1000 先行义务）不在 UI 层内，UI 零写入路径；裁剪/遮罩深度语义未决不影响叶边界（方案 A 默认 = 仅视口外剔除 + zOrder）；
   - **UI-ARB-2 未决议**（文本载体/排版深度）：**不设富文本/折行子块**——UiText 默认表述 inline FixedStr64 + 单行三档对齐落位契约底座叶；载体翻案 = v1-frozen 布局变更须 ARB-D06，属叶内修订不重拆；
   - **UI-ARB-6 未决议**（顶点展开归属）：**不设顶点展开/顶点批子块**——默认表述 A（UiLayoutResult 元素级 quad 描述值语义，呈现归消费方）落位求值编排叶；方案 B 触硬红线 2 解释面须人工确认，禁止自行实现；
   - **UI-ARB-7 未决议**（容器布局族深度）：**不设容器布局/约束求解子块**——默认表述 A（锚点求值 + 绝对定位，ResolveRect 公式 v1-frozen）落位契约底座叶；方案 C（自动布局引擎）明确不做；
   - **UI-ARB-8 未决议**（交互通道契约）：**不设交互事件/焦点管理/命中拾取编排子块**——UiInteractState 状态位落位契约底座叶（由上层 App 适配写入，UI 只读）；UI 零 Input 感知、v1 零事件发布面；HitTest 仅原语不做编排；
   - **UI-ARB-10 未决议**（动效原语）：**不设补间/动效子块**——登记留档防自行实现，UI 动画编辑器明确不做（人工约束 8）。
4. **UI-ARB-1/3 未决议项对拆分零影响**：布局线程归属（UI-ARB-1，默认 Game 串行）、资源形态登记（UI-ARB-3，默认 Texture2D 复用 + FontAtlas 新增；登记时点约束 = 先于叶子编码）均为叶内实现口径工单，不改变叶边界——split 层按详设默认表述登记，落定后仅在叶内修订，无需重拆。UI-ARB-5 为文档维护批处理项（0x000E 段 Core §2.2 + engine_rules.yaml 新建 error_segments 节），非本层产出。
5. **粒度务实原则**：详设 446 行，预估业务 C++ 总量 ≈1000 行；**4 叶子为合理区间，全部 ≤500 行，无需 split_L2**。

---

## 2. 子模块总览

| # | 子模块 | 标记 | 预估业务 C++ 行数 | 是否豁免 |
|---|---|---|---|---|
| UI-1 | 组件契约与布局原语（ui_primitives） | 【叶子，停止拆分进入精细设计】 | ~300 | 否 |
| UI-2 | 图形资源消费与句柄结算（graphic_lifecycle） | 【叶子，停止拆分进入精细设计】 | ~210 | 否 |
| UI-3 | 布局求值系统与结果输出（layout_system） | 【叶子，停止拆分进入精细设计】 | ~300 | 否 |
| UI-4 | 模块生命周期与观测（module_lifecycle） | 【叶子，停止拆分进入精细设计】 | ~190 | 否 |

合计 ≈1000 行。**全部叶子 ≤500 行，满足停止条件，无需 split_L2**。

内部依赖关系（UI 层内，仅允许单向；**记法统一：A→B = A 依赖 B**，箭头指向被依赖方）：

```
契约底座（UI-1 为层内唯一类型定义点，零层内出边）：
UI-1 (组件契约与布局原语) ◀── 被以下各叶消费 ──
  UI-2 → UI-1（Guid 消费契约 / 图形引用类型面）
  UI-3 → UI-1（组件读写集 + ResolveRect/MeasureText/HitTest 原语）

求值链：
UI-3 (布局求值系统) → UI-2 (图形资源消费)     # 代际校验取只读度量视图（唯一 Asset 直连叶为 UI-2）
UI-4 (生命周期) → UI-3 (布局系统注册/关停等待)
UI-4 → UI-2 (关停期 ReleaseGraphic 逐一结算)
```

层内边集 = {UI-2→UI-1, UI-3→UI-1, UI-3→UI-2, UI-4→UI-1, UI-4→UI-2, UI-4→UI-3}——全部单向，无环。**UI-1 为纯契约底座（零层内出边）**；UI-2 为 Asset 唯一接缝叶；UI-3 为唯一 UiLayoutResult 写路径 + 唯一每帧执行面；UI-4 为唯一 Init/Shutdown 入口。

**MemTag=UI 落位（UI-ARB-4 方案 C，工单包⑭落定）**：模块级约定 = 本模块一切自有分配面记账 **Tag=UI**（宪法 v1.5 MemTag v1.2 枚举，九新 Tag 批次）；具体分配点仅一处——UI-3 布局求值临时（遍历栈、父矩形传递缓冲、文本度量暂存，走 Core FrameArena 线性分配，MEM-R02 禁跨帧持有，稳态零堆分配 MEM-R05，逐帧 Arena 分配记账 Tag=UI）；UI-1/UI-2/UI-4 设计为零分配面（组件驻留 ECS chunk 记账归 Tag=ECS 宿主口径，Guid/AssetHandle 长期引用为值字段非分配点，不重复记账）。MemTag 合规扫描（详设 §8"仅 Tag=UI"）在 UI-4 观测面核账。

**硬红线逐叶登记总表**（四叶禁止清单均逐条落实，此处为汇总视图）：

| 叶 | 硬红线 1（零 ImGui + Editor 隔离） | 硬红线 2（零 RenderView 面 + Scene/Renderer 禁边） | 补充封口 |
|---|---|---|---|
| UI-1 | ImGui/Editor/窗口绑定符号零引用（类型定义面） | RenderView/Camera/FrameGraph/Pass 声明面零引用；UiViewportRect 单例仅像素矩形，不感知 Camera/RenderView | Input 符号零引用（UiInteractState 为纯状态位）；容器布局引擎/富文本/补间原语封口 |
| UI-2 | ImGui/Editor 符号零引用（Asset 接缝面） | RenderView/纹理上传/GPU 面零引用——解码产物归 Asset Record，UI 只持 Guid/AssetHandle | LoadSync 零调用点；Asset Record 内部指针跨同步点禁持 |
| UI-3 | ImGui/Editor 符号零引用（求值编排面） | 布局产物 = UiLayoutResult 组件值语义，顶点展开/上传/合批/Pass 归属零实现（UI-ARB-6 方案 A）；RenderView/Camera/FrameGraph/AddPass/Compile/BindMaterial 零引用 | HitTest 编排零实现（归上层）；裁剪链/遮罩深度零实现（UI-ARB-9 方案 A）；Job 并行化不预设（UI-ARB-1） |
| UI-4 | ImGui/Editor 符号零引用（注册/合规核账面——合规扫描双红线在此叶落机读登记） | banned_edges {from: UI, to: [Scene, Renderer]} 机读登记面 + 无边即禁显式全集扫描登记面 | 事件发布面 v1 零实现（UI-ARB-8）；组件注册/序列化钩子仅登记移交，Scene 遍历消费 |

**Editor/Scene 边界隔离落位**：UI 与 Editor 双向无边（详设 §1.2 硬红线 1）——Editor 展示/编辑运行时 UI 组件一律经 App 上行消费边转发（App 有 Editor/UI 双边充当适配层），四叶禁止清单均封 Editor/ImGui 符号；UI 与 Scene 无直接调用（组件序列化钩子经 ECS §7 契约登记移交，Scene 遍历消费，UI-4 只登记不调用 Scene 符号）。

---

## 3. 叶子明细

### UI-1 组件契约与布局原语（ui_primitives）

- **单一职责**：六 POD 组件（UiNode/UiRect/UiVisual/UiText/UiInteractState/UiLayoutResult）+ UiViewportRect 单例的**层内唯一类型定义点**；锚点求值 ResolveRect / 单行文本度量 MeasureText / 矩形命中 HitTest 三纯函数原语实现；错误码 UI 段（0x000E_xxxx）三错误码（GraphicNotReady/StyleResourceMismatch/ElementNotFound）映射；组件逐组占用核算表维护（≈296 B 典型全量口径）。
- **职责边界**：
  - 做：组件 POD 定义（v1-frozen 布局，ECS-R02 纯值语义——全内联 Guid/标量/定长缓冲/镜像描述，无指针无外部池；UiLayoutResult ≥80 B 对齐核算随字段演进回归）、UiViewportRect 单例类型定义（像素矩形纯数据，不含任何 Camera/RenderView 语义——硬红线 2 结构性落位）、ResolveRect（锚点求值公式 v1-frozen，UE Anchors 同构，重合/分离锚点两态 + pivot + offset 正负）、MeasureText（AtlasMetrics 只读元数据消费，O(字符数) 查表）、HitTest（矩形含含不含边界语义，**仅原语**——拾取编排归上层 App 适配）、错误码映射（EntityInvalid/InvalidParam 复用 Core 通用段 0x0001）、anchorMin>anchorMax 非法输入 DEBUG 断言、颜色越界钳位；
  - 不做：图形句柄结算（归 UI-2）、布局遍历编排与 UiLayoutResult 写（归 UI-3）、组件注册/序列化钩子/Zone 登记（归 UI-4）、文本折行/混排（UI-ARB-2 禁自行实现）、容器布局/约束求解（UI-ARB-7 禁自行实现）、补间/动效原语（UI-ARB-10 禁自行实现）。
- **详设章节映射**：§2.1 全部（组件类型 + UiViewportRect 单例 + 三原语 + 核算表）、§2.5 错误码段子表、§2.6 ABI 总表组件/原语签名行、§3.4 禁持条款第一/七条、§8 测试点"正常/边界"中求值公式与原语类用例。
- **依赖**：层内零出边（纯契约底座）；模块级 Core（Result/Handle/Entity/错误码通用段）、Math（Vec2/Vec4 值类型）。**Asset/ECS 系统面/Profiler 符号零引用**（组件类型值定义不触 ECS 系统 API）。
- **禁止调用清单**：Asset 全部符号（结算归 UI-2，本叶仅定义 Guid 值字段）；ECS Query/GetMutable/SystemStage 系统面符号；Profiler Zone；**ImGui/Editor/窗口绑定/ImGui 平台后端一切符号（硬红线 1）**；**RenderView/Camera/FrameGraph/Declare/AddPass/Compile/BindMaterial 一切符号（硬红线 2）**；Input 一切符号（无边即禁——UiInteractState 为纯状态位，写通道归上层）；文本折行/混排/多行排版实现（UI-ARB-2）；容器布局/约束求解实现（UI-ARB-7）；补间/动效原语实现（UI-ARB-10）；命中测试树遍历编排（UI-ARB-8，HitTest 仅单矩形原语）；任何堆分配（零分配面）。
- **预估业务 C++ 行数**：~300（六组件 + 单例 POD 定义与核算注释 ~130 + 三原语实现 ~110 + 错误码映射/断言/钳位 ~60）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### UI-2 图形资源消费与句柄结算（graphic_lifecycle）

- **单一职责**：模块对 Asset 的**唯一接缝**——UI 图形/字体图集加载与释放（EnsureGraphicLoaded/ReleaseGraphic）、布局引用期 Pinned 驱动（SetPinned/Unpin，防 LRU 驱逐撕裂 ASSET-R03）、同步点引用结算批量提交（Asset SubmitRefDeltas 口径）、句柄代际校验与只读度量视图供给（AtlasMetrics 只读视图，禁跨同步点缓存 Record 内部指针）、Ready/Failed/失效三降级路径计数、帧末 Pinned 对账兜底（Retain/Release 守恒）。
- **职责边界**：
  - 做：EnsureGraphicLoaded（Load 异步语义，ASSET-R02 禁同步；重复调用返回同一句柄幂等）、ReleaseGraphic（引用结算 + Unpin；资源销毁权归 Asset evictor，本叶无 Destroy 权防双重销毁）、每帧代际校验取只读视图（热重载 ASSET-R05 句柄不变内容换版，代际感知零契约动作）、Loading 中 GraphicNotReady 计数 + Failed 持续回退计数 + 句柄失效 DEBUG 计数、实体销毁漏项帧末对账（Asset §8 守恒口径）、StyleResourceMismatch 判定面（度量元数据与引用不匹配登记）、UI-ARB-3 未决项登记面（资源形态默认表述 = 图形复用 Texture2D + 字体图集 FontAtlas 新增；登记时点约束 = 先于叶子编码，本叶不自行落账）；
  - 不做：字形光栅化/图集生成/距离场生成（归离线导入器/Asset 面）、资源格式定义/解码归属决策（UI-ARB-3 登记工单）、布局求值与度量计算本体（归 UI-1 原语/UI-3 调度）、Asset LRU 驱逐决策（驱逐权归 Asset）、Zone 打点（归 UI-3 编排层）。
- **详设章节映射**：§2.4 全部、§4.3 异步路径全部、§3.2 资源数据所有权、§3.4 禁持条款第二条、§5 表资源未 Ready/加载 Failed/句柄失效/实体销毁四行、§8 测试点"资源/异常"类。
- **依赖**：UI-1（UiVisual/UiLayoutResult 的 Guid 消费契约面）；模块级 Asset（Load/LoadState/SetPinned/Unpin/SubmitRefDeltas/GetFailure）、Core（Result/Handle/EventBus 消费 AssetLoaded 事件）。
- **禁止调用清单**：Math 求值语义符号（锚点公式/度量查表——本叶只供视图不解算）；UiLayoutResult 写；**LoadSync 任何调用点（ASSET-R02，白名单零登记）**；Asset Record 内部指针/cpuBlob 指针跨同步点持有（只允许 Guid/AssetHandle）；Asset evictor/Destroy 接口（无销毁权）；Asset LRU 驱逐接口；**ImGui/Editor 一切符号（硬红线 1）**；**RenderView/纹理上传/GPU 侧一切符号（硬红线 2——解码产物归 Asset Record，UI 零 GPU 面）**；Scene/Renderer 一切符号（banned_edges 机读边）；布局系统内部符号；任何堆分配（零分配面）。
- **预估业务 C++ 行数**：~210（Ensure/Release + Pinned 驱动 ~90 + 代际校验只读视图 ~50 + 降级计数与帧末对账 ~70）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### UI-3 布局求值系统与结果输出（layout_system）

- **单一职责**：布局 System 的编排与**唯一 UiLayoutResult 写路径**——读写集声明（读 UiNode/UiRect/UiVisual/UiText/UiInteractState + GetSingletonRead(UiViewportRect) [Any]，写 UiLayoutResult；漏声明 = 启动失败）、PreRender（S2 后，order 1000..1999 区间）单执行点、自根 DFS 遍历与父矩形传递（O(1)/元素）、逐元素 ResolveRect 调度 + 含 UiText 元素文本度量调度、视觉描述镜像单点写入、visible/zOrder 求值（视口相交剔除）、GetMutable 授权写回、LayoutMs/MeasureMs 两 Zone 打点、UiStats 帧内采集、降级编排（资源未回退纯色占位/度量估算兜底/深度超限跳过/孤儿节点按根求值）。
- **职责边界**：
  - 做：DFS 遍历序（firstChild/nextSibling 链）与父矩形传递栈（帧 Arena，**分配记账 Tag=UI**——模块唯一分配点）、树深 > maxUiDepth 子树整体跳过 + depthSkippedCount、visible 求值（显式启用位 × 视口相交非空判定；UiViewportRect 经 GetSingletonRead [Any] 只读，上帧残留降级保守判定路径）、zOrder 派生（树深×兄弟序 + 显式抬升位）、镜像字段单点写入（消费方零回查 UiVisual——双源一致性结构性保证）、GetMutable<UiLayoutResult> 写回（E-ARB-5 方案 A 授权模型，系统执行上下文内）、调 UI-2 代际校验取度量视图、调 UI-1 三原语、Zone 打点（≤100ns/次仅 2 Zone/帧，调用归属 UI→Profiler 观测边）、UiStats 逐帧采集（elementCount/visibleCount/layoutMs/measureMs + 各降级计数）、单执行点 Game 串行默认（Job 并行 = UI-ARB-1 未落定不预设）、布局确定性（同输入序列输出逐位一致）；
  - 不做：资源结算/Pinned（归 UI-2）、原语公式本体（归 UI-1）、组件注册/Zone 登记/序列化钩子（归 UI-4）、顶点展开/上传/合批/Pass 归属（硬红线 2，UI-ARB-6 方案 A 默认——消费方动作，本叶零参与）、命中拾取编排（归上层）、裁剪链/遮罩深度（UI-ARB-9 方案 A 默认不做）、脏标记优化（internal，契约不变）、交互状态写入（写者 = 上层 App 适配，本叶只读）。
- **详设章节映射**：§2.3 全部、§4.2 每帧更新 UI 侧展开全部、§3.1 写路径唯一性、§3.3 帧内临时、§5 表资源回退/句柄失效/深度超限/父链断裂/度量不匹配/视口残留六行（编排侧）、§6 预算表全部与风险点①②③、§8 测试点"并发/性能"类。
- **依赖**：UI-1（组件读写集 + 三原语）、UI-2（代际校验与只读视图）；模块级 ECS（Query/GetMutable/SystemStage/GetSingletonRead）、Core（FrameTime/FrameArena——**Arena 分配记账 Tag=UI**）、Profiler（观测边打点调用）。
- **禁止调用清单**：Asset 一切符号（经 UI-2 接缝，本叶直连 Asset = 接缝泄漏）；Ensure/Release 任何直连调用点；UiLayoutResult 布局系统外写路径预留（任何"消费方写/Editor 写"形态禁止——结构性禁令 §3.4，合规扫描 UiLayoutResult 外部写路径 = 零）；UiInteractState/UiViewportRect 任何写路径（写者归上层，读写集显式声明）；**ImGui/Editor 一切符号（硬红线 1——布局产物经 ECS 数据拉取被消费，消费方不 include UI 头，本叶亦不感知消费方身份）**；**RenderView/Camera/FrameGraph/DeclareTexture/AddPass/Compile/BindMaterial 一切符号（硬红线 2）**；顶点展开/合批/DrawCall 统计实现（UI-ARB-6 + RenderStats 归 Renderer）；裁剪链/遮罩深度实现（UI-ARB-9 方案 A 默认）；事件发布实现（v1 零发布面，UI-ARB-8）；Job 并行化自作主张（UI-ARB-1 落定前不预设）；堆分配直连 new/delete（MEM-R01——临时仅 Arena 线性分配）。
- **预估业务 C++ 行数**：~300（读写集声明与注册实现 ~40 + DFS 遍历与父矩形传递 ~80 + 求值调度/镜像/写回 ~90 + 可见性/zOrder/降级编排 ~60 + Zone/Stats ~30）。
- **豁免标注**：无（若精细设计超限，裁剪方向优先 = UiStats 采集外置 UI-4 观测面，届时再评估，非本层决策）。
- **标记**：【叶子，停止拆分进入精细设计】

### UI-4 模块生命周期与观测（module_lifecycle）

- **单一职责**：模块唯一 Init/Shutdown 入口与观测统计面——六组件 + 单例类型注册、布局系统注册转发（读写集声明接 UI-3）、Query 注册（布局查询 + 结果查询复用面）、序列化钩子登记（提供给 Scene）、Profiler Zone 登记、MemTag=UI 记账核账面、关停序列（停产帧全量 ReleaseGraphic 结算）、QueryUiStats 聚合。
- **职责边界**：
  - 做：Init（六组件 + UiViewportRect 单例全局注册 ECS-R06，重名/ID 冲突 = Result 失败 App 启动终止；转发 RegisterUiSystems——ECS-R05 读写集校验漏声明 = 启动失败；Query 注册 with UiRect / with UiLayoutResult；ComponentSerializerHooks **仅 UiNode/UiRect/UiVisual/UiText 四组件**登记——UiLayoutResult/UiInteractState/UiViewportRect 不序列化（派生/运行时状态）；LayoutMs/MeasureMs 两 Zone 登记；预算 <50ms；装配点默认 Core/Asset/ECS 之后、Editor::Init 之前——精确阶段位随 UI-ARB-3 批处理回填）、关停（THR-R09 段位：最后一次 RunSystems 后全部布局引用图形逐一 ReleaseGraphic——调 UI-2，Unpin + 引用结算，销毁权归 Asset evictor；组件注销随 World 析构；无 GPU 资源无 Job 依赖——硬红线 2 零 GPU 面）、QueryUiStats/UiStats 聚合（[Any] 只读，性能面板数据源，visibleCount 供上层适配对账消费侧展开量）、MemTag=UI 核账面（§2 落位段执行点：稳态堆分配 0/帧审计 + Zone 仅 2 处审计）、**合规扫描登记面**（硬红线 1/2 逐叶禁令的机读扫描落点：ImGui/Editor 符号零引用 + RenderView/Camera/FrameGraph/Pass 零引用 + banned_edges {UI→[Scene,Renderer]} + 无边即禁显式全集 + LoadSync 零调用点 + 组件裸指针 + Tag=UI 记账合规）、v1 零事件发布面确认；
  - 不做：每帧任何动作（帧内逻辑全部在 UI-3）、布局/资源/原语业务实现、组件序列化格式定义（字段清单登记归本叶，schemaId 沿用 Scene 0x0003，格式归 Scene；迁移器归 Scene，本叶只更新钩子）、错误码段批处理执行（UI-ARB-5 文档维护项，非本层产出）。
- **详设章节映射**：§4.1 初始化全部、§4.4 关停全部、§2.5 观测与错误码段（Stats/打点/事件/分段登记口径）、§7 序列化规则、§8 测试点"合规"类全部（硬红线 1/2 扫描、无边即禁全集、MemTag/Zone/LoadSync/裸指针/Event ABI/条件编译审计）、§1.3 装配路径。
- **依赖**：UI-3（系统注册转发/关停等待）、UI-2（关停期 ReleaseGraphic）、UI-1（组件与单例类型注册）；模块级 Core（Result/EventBus/FrameArena 约定）、ECS（R06 注册/序列化钩子契约）、Profiler（Zone 登记观测边）。
- **禁止调用清单**：帧内业务逻辑（一切布局求值/原语/资源结算实现符号——本叶无每帧路径）；**Editor 一切符号（装配点"Editor::Init 之前"仅为时序注记，零 Editor 符号引用——硬红线 1，编辑器展示运行时 UI 经 App 上行消费边适配）**；Scene 一切符号（序列化钩子仅登记移交，Scene 遍历消费，ECS §7 契约——schemaId 引用为文档级常量非符号依赖）；Asset 直接结算（经 UI-2 接缝）；Math 求值符号；事件发布实现（v1 零发布面）；堆分配面（本叶零分配设计，Tag=UI 仅核账不产生分配点）；窗口绑定/ImGui 后端注册（ED-ARB-4 口径，绑定面归 Editor 自有体系）。
- **预估业务 C++ 行数**：~190（Init 五登记项 ~70 + 关停序列 ~50 + Stats 聚合 ~30 + MemTag 核账/合规登记面/事件面确认 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

---

## 4. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 叶子预估行数 ≤500 | ✅ 300 / 210 / 300 / 190 |
| 是否需要 split_L2 | ❌ 不需要（最大叶 300 行） |
| 循环依赖 | ✅ 无：层内边集 = {UI-2→UI-1, UI-3→UI-1, UI-3→UI-2, UI-4→UI-1, UI-4→UI-2, UI-4→UI-3}（记法 A→B = A 依赖 B），全部单向；UI-1 为纯契约底座零层内出边；模块级依赖全部落在 global_deps v1.4 允许集合 [core, math, asset, ecs, profiler] 内 |
| 依赖接缝唯一性 | ✅ Asset 唯一接缝 = UI-2（UI-1/UI-3/UI-4 禁止清单均封 Asset 符号，UI-3 直连 Asset 明令禁止）；UiLayoutResult 唯一写路径 = UI-3（§3.4 结构性禁令落位）；Init/Shutdown 唯一入口 = UI-4；UiViewportRect/UiInteractState 零 UI 侧写路径（写者归上层 App 适配） |
| 硬红线逐叶登记 | ✅ 硬红线 1/2 汇总表（§2）+ 四叶禁止清单逐条封口：ImGui/Editor/窗口绑定零引用（UI-1/2/3/4）；RenderView/Camera/FrameGraph/Pass 零引用 + banned_edges {UI→[Scene,Renderer]}（UI-1/2/3/4）；无边即禁显式全集（Scene/Renderer/Editor/Physics/Audio/Animation/Input/Network/Navigation/Streaming/Localization）在 UI-4 合规扫描登记面落机读 |
| 豁免项 | 无【拆分豁免，待仲裁】标记——模块强内聚点（三原语公式、DFS 求值编排、资产接缝）均可压至 500 行内，无需豁免 |
| 决议落实 | UI-ARB-4 方案 C → MemTag=UI 落位段（§2）+ UI-3 分配点标注 + UI-4 核账面，过渡注记零残留；UI-ARB-9（R2 P2-2）→ UiViewportRect 单例类型落位 UI-1、GetSingletonRead 只读消费落位 UI-3、写入方零 UI 侧路径；UI-ARB-2/6/7/8/10 → 相应排除子块不设立 + 相关叶禁止清单封口；UI-ARB-1/3 → 叶内口径登记默认表述不改变叶边界 |
| 未决议工单影响 | UI-ARB-1/2/3/6/7/8/9/10 均为叶内实现口径工单，不改变叶边界；UI-ARB-5 为文档批处理项（Core §2.2 + engine_rules.yaml 新建 error_segments 节 0x000E），非本层产出；UI-ARB-3 登记时点约束（先于叶子编码）已在 UI-2 登记面显式提示 |
| 详设文档改动 | 未修改 |
| API/时序/代码 | 未设计（仅职责边界、依赖接缝与禁止清单，符合拆分约束） |
| 越界风险点提示 | UI-3 为最可能超限叶（遍历+降级+镜像+写回+Stats），已预留裁剪方向（Stats 采集外置 UI-4）；UI-1 若 UI-ARB-2/7 翻案扩字段，裁剪方向 = 核算表维护外移文档侧 |

**待办**：本文档 v1.0 提交 engine-architecture-guardian 校验（依赖方向、循环依赖、粒度合理性）；通过后四叶进入 module-designer 精细设计。精细设计必落项：① UI-1 组件布局 v1-frozen 核算回归线（FixedStr64 容量调整须回归 ≈296 B 口径）；② UI-2 LoadSync 零调用点 + 禁跨同步点持指针（机读扫描项）+ UI-ARB-3 资源形态登记名前置确认；③ UI-3 读写集声明完整性（含 GetSingletonRead(UiViewportRect)，漏声明 = 启动失败）与 Zone 仅 2 处审计 + 布局确定性逐位一致 golden；④ UI-4 硬红线 1/2 双扫描登记（ImGui+Editor 双向、RenderView 面 + banned_edges 机读）与 MemTag=UI 核账、三派生组件不序列化登记。
