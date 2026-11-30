# UI 模块详细设计

> 文档版本：v1.2（2026-11-28，⑪~⑲批次决议回填）　评审状态：**R2 修订核销 + ⑪~⑲批次决议回填完成**（R1 guardian 结论=通过；决议归档：[MODULE-BATCH-ARB11-19](arbitration_records/MODULE-BATCH-ARB11-19.md)）
> 模块定性：**L2 顶层复合模块**（受人工执行令跳过 outline 阶段直接产出顶层详设；后续经 module-splitter 拆分 ≤500 行叶子，叶子走标准闸门）
> 上位文档：[01 模块 DAG](01_modules_dag.md) §2/§3.1/§3.2/§5/§5.1/§6 · [03 宪法](03_constitution.md)（DEP-R01/R02/R07/R11、API-R01/R04/R05/R06、ECS-R02/R05/R06、MEM-R01/R02/R05、ASSET-R01/R02/R03/R06、THR-R01/R02 v2/R03/R08/R09）· [04 运行时模型](04_memory_thread_gpu.md) §2 · [06 性能红线](06_performance_redlines.md)
> 公共类型引用：Handle/Result/ErrorCode 分段/MemTag/FrameArena/EventBus/CPU Profile Zone/FrameTime（[Core](core_module_detailed_design.md)）；Vec2/Vec4（[Math](math_module_detailed_design.md)）；Guid/AssetHandle/LoadFlags/LoadState/Retain/SetPinned（[Asset](asset_module_detailed_design.md)）；Entity/World/Query/System/GetMutable/GetSingletonRead/CommandBuffer（[ECS](ecs_module_detailed_design.md)）。
> 职责口径（01 §2 一句话）：**UI 元素的 ECS 组件/布局数据模型与 Asset 资源消费（绘制呈现交由上层，不反向依赖 renderer）**。
> 呈现边界对照：[Renderer 详设](renderer_module_detailed_design.md) §2.2 提取契约 / §2.3 帧图 Pass 声明面——UI 产物仅经 ECS 组件数据拉取被消费；ImGui 边界对照：[Editor 详设](editor_module_detailed_design.md) §1.3/§4 + ED-ARB-4 ImGui 窗口句柄授权决议——Editor ImGui 面板体系与 UI 运行时 UI 体系完全独立。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | 通过 | 2026-11-28 生成（人工执行令跳过 outline 直接出顶层详设，同批次先例 = Animation/Input/Audio），提交 engine-architecture-guardian 评审；§9 工单 UI-ARB-1~10 随评审提取；结论=通过，附 P2×3 + 建议项×3（核销见 R2 行） |
| R2 | 修订核销 | 2026-11-28 R2 修订：核销 P2-1（UiLayoutResult 占用核算修正——字段合计 75 B，Guid u64 align 8 紧凑排布 ≥80 B；典型全量 ≈296 B；16KB chunk 约 54 元素/chunk；§2.1 核算表 / §6 chunk 告警行与压测基准引用数字同步）、P2-2（视口矩形承载机制落名 = ECS 单例组件，UI 经 GetSingletonRead [Any] 只读；写入方读写集显式声明 ECS-R05；写入方 PreRender order 先于 UI 布局区间、本帧写入本帧生效；登记 UI-ARB-9 附带义务）、P2-3（UI-ARB-9 附带核销义务：Renderer 提取系统 PreRender order ≥2000 显式区间预留，登记文档维护批处理，Renderer 侧回填）、建-1（UI-ARB-3 批处理范围附带 banned_edges 增补 {from: UI, to: [Scene, Renderer]}，硬红线 2 升格机读强度）、建-2（Renderer §1.2/§2.5 调试绘制通道表述自相矛盾勘误，登记批处理待办，Renderer 侧）、建-3（§2.5 批处理执行单动词统一"新建 error_segments 节"，AN-ARB-8 原文"回填"动词随批勘误登记待办）。模块边界/DAG 边集/UI-ARB-4 waiting-arbitration 口径零改动 |
| R3 | **⑪~⑲批次决议回填** | 2026-11-28 module-designer 执行工单包 ⑪~⑲ 决议回填（决议归档 = MODULE-BATCH-ARB11-19；宪法 v1.5 由并行任务落地——MemTag v1.2 九新 Tag、THR-R06 allowed_dirs 三增补）：**UI-ARB-4 = 方案 C**（MemTag=UI，MemTag v1.2 枚举递增落定；原"暂以 GeneralHeap/FrameArena 承接"过渡注记移除，正文 §5/§6/§8/§9 记账口径同步修订为落定值）；其余工单口径零改动 |

---

## 1. 模块定位与边界

### 1.1 单一职责

UI 元素的 **ECS 组件/布局数据模型与 Asset 资源消费**（01 §2 职责一句话）。包含：UI 树层级组件、锚点布局参数组件、视觉/文本描述组件、布局求值系统（锚点矩形求值 + 单行文本度量）、布局结果输出组件、UI 图形资源（图集/字体图集）的加载与生命周期联动。UI 是"**UI 组件树 + 样式/图形资源 → 逐元素布局结果（屏幕矩形 + 绘制原语描述）**"的求值器，定位为 01 §3.2 第 6 条所述 ECS+Asset **双消费**模块——数据**拉取不推送**（读 UI 组件与 UI 资源，写布局结果组件；不感知任何消费方身份）。**绘制呈现交由上层**（Renderer/上层适配消费，见 §1.2 硬红线 2）。

### 1.2 明确不做什么（边界裁剪）

- **【硬红线 1】与 Editor ImGui 边界隔离，禁止跨模块引用**：
  - 不做 **ImGui**：不 include ImGui 头、不引用任何 ImGui 符号（DEP-R07 [AUTO]：ImGui 符号仅允许出现在 `src/editor/` 与 Core 调试覆盖层白名单目录；UI 不在任何白名单内，出现即构建失败）；
  - 不依赖 **Editor**（DAG 无 `UI→Editor` 边；01 §3.1 Editor 行亦无 UI——**双向无边**，已核实）；
  - Editor 的 ImGui 面板体系（编辑器工具 UI）与 UI 模块的运行时 UI 体系（游戏运行时界面数据模型）**完全独立**——ED-ARB-4 决议口径对照：Editor ImGui 窗口绑定经 Core DEP-R07 白名单目录绑定封装 API 获取（Core §2.13 WindowBinding，方案 A），该窗口绑定面归 Editor 自有体系，UI 模块不做窗口绑定、不做 ImGui 平台后端、不做任何 GUI 立即模式绘制；
  - 两者若需数据交换**只能经 App/上层适配**：Editor 展示/编辑运行时 UI 组件 = App 经 ECS 通道读取 UiRect/UiVisual 等组件转发，或 Editor 变更经 ECS CommandBuffer 通道在同步点生效（App→UI 上行消费边已在 DAG，App 有 Editor/UI 双边可充当适配层）；**禁止**任何 UI↔Editor 直连符号引用；
  - 上述禁止清单显式登记于 §8 合规行（ImGui 符号零引用 + Editor 符号零引用双向扫描）。
- **【硬红线 2】与 Renderer 呈现边界划清**：
  - UI 只产出**布局/绘制原语数据**（组件值语义：屏幕矩形 + 视觉描述镜像 + 文本度量，见 §2.3）——**呈现（顶点展开、顶点上传、Pass 归属、合批渲染、材质管线决策）由 Renderer/上层适配消费**；
  - **不触碰 RenderView/Camera v1-frozen 面**（Renderer §2.1/§2.2 冻结签名集，UI 公共面零引用）；**不自行登记渲染 Pass**（FrameGraph DeclareTexture/AddPass/Compile 声明面归 Renderer §2.3，UI 零调用）；不产 RenderView、不做 DrawCall 统计归因（RenderStats 归 Renderer）；
  - 消费通道 = **ECS 组件数据拉取**（API-R05 通道 1，01 §3.2 第 6 条口径）：消费方（Renderer 提取期/上层适配）经 ECS 查询拉取 UiLayoutResult，**只见组件类型，不 include UI 头**（Animation §1.3 姿态消费同构口径）；
  - 不反向依赖 scene/renderer（DEP-R11 同族口径——字面条目为 audio/navigation/localization，UI 禁边由 DEP-R01 未登记即违规 + 本硬红线 2 双保险，在此显式声明；机读强度升格 = banned_edges 增补，随 UI-ARB-3 批处理范围附带，见 §9）。
- **不做字体渲染引擎**（字形光栅化、图集生成、距离场生成都归离线导入器/Asset 面；运行时仅消费字体图集**元数据**做单行度量，资源形态登记 = UI-ARB-3）；
- **不做富文本排版引擎选型落地**（多行折行、混排、自动换行策略 = 职责扩权项，登记 = UI-ARB-2；v1 仅单行文本 + 三档对齐）；
- **不做 UI 动画编辑器 / 动效时间线**（编辑器侧任何 UI 动效制作归 Editor/上层；补间原语是否属于本模块 = UI-ARB-10，登记留档防自行实现）；
- **不做交互事件路由与焦点管理**（UI 无 Input 依赖边——鼠标/键盘事件源不可达；交互判定、命中拾取编排、焦点路由、输入捕获仲裁全部归上层 App 适配；UI 只维护 UiInteractState **状态位**供布局求值消费，通道契约 = UI-ARB-8）；
- **不做 UI 资源格式定义与解码归属决策**（UI 图形/字体图集格式、导入器、迁移器归 Asset；Asset §2.2/§7 现未登记 UI 资源形态，登记工单 = UI-ARB-3，**不自行落账**）；
- **不做布局算法引擎化**（自动布局引擎/约束求解器 = UI-ARB-7 排除留档；v1 仅锚点求值 + 绝对定位）；
- **不做窗口/表面管理**（窗口生命周期归 Core §2.9 平台层；UI 屏幕矩形以像素坐标为基准，与窗口尺寸的换算由消费方/App 完成——UI 不感知窗口对象）；
- **不触碰 Core Event ABI 冻结面**（v1 零事件发布面——交互语义归上层，UI 只供状态位轮询；若未来需事件面，载荷 POD 走总线既有 ABI，零触碰，登记随 UI-ARB-8 复核）；
- **不触碰存量 v1-frozen 面**（MemTag 既有枚举值、Event ABI、THR-R02 v2、SystemStage v1-frozen、RenderView/Camera、GPU-R06 等；必需触碰处全部登记 §9 工单，不自行裁决）。

### 1.3 依赖上下（对照 DAG）

- **本模块依赖**（DAG 权威边，禁止增删，01 §3.1）：Core、Math、Asset、ECS（`UI → [Core, Math, Asset, ECS]`）；另有**显式允许观测边** `UI → Profiler`（低侵入打点，业务→Profiler 12 条边之一，01 §3.1 已登记，global_deps.md `ui: [core, math, asset, ecs, profiler]` 口径一致——**无需登记回填工单**，区别于 Input→Profiler 先例）；
- **允许依赖本模块**：**App**（`App→UI` 已在 DAG 边清单，01 §3.1 App 行；App→UI 上行消费边）；**Editor 无 UI 直连边**（01 §3.1 Editor 行已核实）——Editor 不得 include UI 头，编辑器对运行时 UI 的展示/编辑需求一律经 App/上层适配（硬红线 1 口径）；
- **禁止的跨模块调用**：UI 调用 Scene/Renderer/Physics/Audio/Animation/Input/Network/Navigation/Streaming/Localization/Editor（均无登记边，DEP-R01 未登记即违规；DEP-R11 对 scene/renderer 禁边为硬红线 2 字面登记）；**Input 无边**——交互状态经上层写入组件（§2.1 UiInteractState），UI 零 Input 符号引用；Core/Math/Asset/ECS/Profiler 不得感知 UI（下层禁反向，DEP-R02）；
- **组件类型注册归属**：UI 组件类型由**本模块**在初始化期注册（ECS-R06 全局注册），但不要求 Scene 认识它们；组件序列化钩子清单提供给 Scene（同 Renderer §7 口径）；
- **消费通道**：App 经直接调用公共 API（有边即可 include）+ ECS 数据拉取（组件值）+ 事件订阅（v1 无 UI 发布面，见 §1.2）；消费方只见组件类型；
- **装配路径**：启动期静态装配（App 装配序显式 Init；与 Input/Audio §1.3 同口径），生命周期与主循环全程绑定；精确阶段位随 App 装配序回填（文档维护项，随 UI-ARB-3 一并提请）。

---

## 2. 对外 API 契约

> 线程标注总口径（THR-R01，逐签名标注）：模块生命周期/布局系统驱动 [Game]；纯函数原语/查询/统计 [Any]（只读 POD 值拷贝，无共享可变状态）；组件写路径 = 布局系统执行上下文内经 GetMutable 授权写（E-ARB-5 方案 A 口径，THR-R02 v2）；**布局计算线程归属 = UI-ARB-1（默认 [Game] 串行，落定前不预设并行）**；上层交互状态写入 [Game]（App 侧，经 CommandBuffer/授权写，与 UI 无涉——UI 只读消费）。跨线程调用未标注接口需走消息队列（THR-R01）。
> ABI 档位：组件布局与布局原语签名 / 布局系统读写集契约 **v1-frozen**；视觉描述扩展字段 / 配置字段 / Stats 字段 **v1-evolving**（只增不改，API-R03）。
> 失败表达统一口径（Animation §2.1 先例）：可失败 API 一律 `Result<T>`——错误码经 Result.code 携带，失败上下文经 MakeErr 走 Log（API-R04 错误不静默）；只读查询无失败路径。
> 签名记法：伪签名（意图级，非实现，零代码——遵循 Core §2 记法约定）。

### 2.1 组件类型与布局原语（v1-frozen 组件布局）

```
// 组件均为纯数据 POD（ECS-R02：禁裸指针/引用/unique_ptr；对外引用一律句柄/GUID）
type UiNode {                                        // UI 树层级（独立于 Scene Transform 层级；
                                                     //  层级变更 = 结构变更经 CommandBuffer，[Game]）
  parent: Entity                                     // Null = 根元素
  firstChild: Entity; nextSibling: Entity            // 兄弟链表（O(1) 遍历，深度优先求值序）
}
type UiRect {                                        // 锚点布局参数（UE Anchors 简化面，v1-frozen 公式）
  anchorMin: Vec2; anchorMax: Vec2                   // 父矩形归一化锚点 [0,1]（重合 = 绝对定位）
  offsetMin: Vec2; offsetMax: Vec2                   // 锚点像素偏移
  pivot: Vec2                                        // 旋转/对齐基准 [0,1]
  sizeDelta: Vec2                                    // 尺寸增量
}
type UiVisual {                                      // 视觉描述（矩形元素）
  texGuid: Guid                                      // Null = 纯色元素（ASSET-R01，禁路径引用）
  color: Vec4                                        // RGBA [0,1]，越界钳位
  sliceInset: Vec4                                   // nine-slice 内缩（全 0 = 整图拉伸；v1-evolving 扩展）
}
type UiText {                                        // 文本元素（v1 单行语义，折行 = UI-ARB-2）
  content: FixedStr64                                // 内联定长缓冲（载体模型默认表述 = UI-ARB-2）
  fontSizePx: f32
  color: Vec4
  align: enum { Left, Center, Right }                // 三档水平对齐（v1-frozen）
}
type UiInteractState {                               // 【由上层（App 适配层）写入，UI 只读消费】
  hover: bool; pressed: bool; focused: bool; enabled: bool
}  // 写通道契约（App 读 Input 快照 + 命中测试后写入）= UI-ARB-8；UI 零 Input 感知（§1.3 无边即禁）

type UiLayoutResult {                                // 布局系统授权写（唯一写路径）；[Any] 只读
  screenRect: { x: f32; y: f32; w: f32; h: f32 }     // 屏幕空间像素矩形（像素坐标基准；与窗口尺寸
                                                     //  换算由消费方完成，UI 不感知窗口对象）
  visible: bool                                      // 布局可见性（显式隐藏 + viewport 外剔除，§2.3）
  zOrder: u16                                        // 树深×兄弟序派生 + 显式抬升位（v1-evolving）
  texGuid: Guid; color: Vec4; sliceInset: Vec4       // 视觉描述镜像（绘制原语描述值语义——
                                                     //  消费方零回查 UiVisual，单组件自足）
  textMetrics: { baselineOffset: f32; advanceWidth: f32 }   // 单行文本度量产物（§2.4 字体图集消费）
}
// 语义：UiLayoutResult = 逐元素"绘制原语描述"（值语义），呈现（顶点展开/上传/合批/Pass）由
//  消费方执行（硬红线 2；顶点展开归属 = UI-ARB-6）

// 视口矩形承载（R2 修订：P2-2）：
singleton UiViewportRect {                           // ECS 单例组件（非逐实体组件，不进下方逐实体核算表）；
                                                     //  承载消费方视口矩形（像素坐标，供 §2.3 相交剔除判定）；
                                                     //  UI 不感知 Camera/RenderView，硬红线 2（此承载机制
                                                     //  替代原"查询参数传入"表述——查询参数在 ECS 公共面
                                                     //  无承载机制，R2 落名为单例组件）
  rect: { x: f32; y: f32; w: f32; h: f32 }
}  // 读方 = UI 布局系统（GetSingletonRead [Any]，E-ARB-4 口径）；写方 = App 适配/消费方，
   //  读写集显式声明（ECS-R05）；生效时序与附带义务 = UI-ARB-9（§9）

// 布局原语（纯函数，[Any]，无状态无副作用，Math 同构口径）
fn ResolveRect(parentRect, UiRect) -> screenRect     // 锚点求值公式 v1-frozen（UE Anchors 同构：
                                                     //  pos = parentRect.min + anchor×parentSize +
                                                     //  offset；anchor 重合态 size = sizeDelta，
                                                     //  分离态由 offset 对差派生）
fn MeasureText(content: string_view, fontSizePx: f32,
               atlasMetrics: AtlasMetrics) -> advanceWidth   // 单行文本宽度度量（字体图集元数据
                                                             //  消费；AtlasMetrics 形态 = UI-ARB-3）
fn HitTest(screenRect, point: Vec2) -> bool          // 矩形命中测试原语（[Any]；命中测试**编排**
                                                     //  归上层 App 适配——UI 不遍历 UI 树做拾取）
```

**组件逐组占用核算表**（对齐 Animation PoseOutput / Input Snapshot 逐字段核算口径；16KB chunk 下容量参考）：

| 组件 | 占用明细 | 小计 |
|---|---|---|
| UiNode | 3 × Entity = 24 B | 24 B |
| UiRect | 6 × Vec2 = 48 B | 48 B |
| UiVisual | Guid 16 B + Vec4 16 B + Vec4 16 B | 48 B |
| UiText | FixedStr64 65 B（对齐 68 B）+ f32 4 B + Vec4 16 B + u8 1 B → 对齐 | 92 B |
| UiInteractState | 4 × bool | 4 B |
| UiLayoutResult | rect 16 B + bool 1 B + u16 2 B + Guid 16 B + Vec4 16 B + Vec4 16 B + metrics 8 B = **75 B 字段合计**（Guid u64 align 8，紧凑排布对齐后 **≥80 B**；R2 修正：非 60 B） | ≥80 B |
| **典型全量元素** | UiNode+UiRect+UiVisual+UiText+UiInteractState+UiLayoutResult（UiLayoutResult 按 ≥80 B 计） | **≈296 B** |

> 16KB chunk 下约 **54 元素/chunk**（R2 修正：非 59；按典型全量 ≈296 B 核算）；文本元素占比过高时 chunk 有效率压力（风险点见 §6）。UiText 定长缓冲长度（FixedStr64）调整须回归 chunk 占用测试（MAX 常量口径，同 Animation MAX_POSE_BONES 先例）。

### 2.2 模块生命周期与配置（v1-frozen 语义 / 配置字段 v1-evolving）

```
type UiConfig {                                      // 字段 v1-evolving（只增）
  maxUiDepth: u32 = 32                               // 树深度上限（超限子树跳过 + 告警计数，§5）
  layoutQueryId 预留位                                // 布局查询注册（Init 内 RegisterQuery，非外部配置）
}
fn Init(UiConfig) -> Result<void>                    // [Game]；ECS 组件注册（§4.1）+ 布局系统注册
                                                     //  （读写集声明，ECS-R05 校验）+ 序列化钩子登记 +
                                                     //  Profiler Zone 登记；失败 = Result 错误码
                                                     //  （组件重名/ID 冲突/读写集不完整——工程错误口径，
                                                     //  App 终止，ECS §5）；Err 为状态上报，模块不自裁
                                                     //  （Input/Audio §5 口径同构）
fn Shutdown() -> void                                // [Game]；THR-R09 段位（§4.4）
fn RegisterUiSystems() -> Result<void>               // [Game]（初始化期）；布局 System 登记（ECS-R06）
                                                     //  ——读写集声明：读 UiNode/UiRect/UiVisual/UiText/
                                                     //  UiInteractState + GetSingletonRead(UiViewportRect)
                                                     //  [Any]（E-ARB-4 口径）；写 UiLayoutResult（ECS-R05/
                                                     //  THR-R02 v2 写集声明权威落点；漏声明 = 启动失败）
```

### 2.3 布局系统与输出契约（v1-frozen 契约）

```
System 执行阶段：RunSystems(World&, PreRender) 组内（SystemStage v1-frozen，ECS §2.5——
  S2 同步点 flush+事件派发之后；帧内权威流水线口径 = ECS §4.2）；
  组内 order 约定区间：Animation 采样系统 0..999，UI 布局系统 1000..1999（文档级约定，
  调度器按 order 排序执行；不触碰 SystemStage v1-frozen 枚举面；视口写入方 order
  先于 UI 布局区间 = UI-ARB-9 附带义务，§9）
读写集声明（ECS-R05/THR-R02 v2）：读 UiNode, UiRect, UiVisual, UiText, UiInteractState
  + GetSingletonRead(UiViewportRect) [Any]；写 UiLayoutResult
授权模型：UiLayoutResult 写入经 GetMutable 在系统执行上下文内完成（E-ARB-5 方案 A 授权口径）；
  禁止布局系统外的任何 UiLayoutResult 写路径（含消费方——消费方只读）
执行语义：自根深度优先遍历（firstChild/nextSibling 链）→ 逐元素 ResolveRect（父矩形传递，
  O(1)/元素）→ 视觉描述镜像写入 + 文本度量（含 UiText 元素）→ visible/zOrder 求值
  → UiLayoutResult 写回。单执行点（PreRender，S2 后）；树深度 > maxUiDepth 子树跳过 + 告警计数
线程归属：默认 [Game] 串行（§6 预算内；Job 并行分块 = UI-ARB-1，落定前不预设——并行化须
  重证 UiInteractState 上层写与布局读的同步点时序，THR-R02 v2 关联证据链）
可见性语义（v1-frozen 最小集）：visible = 显式启用（UiInteractState.enabled 或层级隐藏位）
  且 screenRect 与视口矩形（UiViewportRect 单例组件，R2 修订落名——原"查询参数传入"在
  ECS 公共面无承载机制）相交判定不为空（UI 不感知 Camera/RenderView，硬红线 2）；
  视口承载机制：单例组件（E-ARB-4 口径 GetSingletonRead [Any]）；写入方 = App 适配/消费方，
  读写集显式声明（ECS-R05）；生效时序：写入方与 UI 布局系统同为 PreRender 组内成员，
  声明"写入方 order 先于 UI 布局区间（即 <1000），本帧写入本帧生效"——附带义务登记 =
  UI-ARB-9（§9）；裁剪/遮罩深度语义 = UI-ARB-9
```

### 2.4 资源消费（Asset 双消费通道，v1-frozen 签名）

```
fn EnsureGraphicLoaded(graphicGuid: Guid) -> Result<AssetHandle>   // [Game]；Load（异步语义，
                                                                   //  ASSET-R02：同步加载禁用，
                                                                   //  LoadSync 白名单零登记）；
                                                                   //  重复调用返回同一句柄（幂等）
fn ReleaseGraphic(graphicGuid: Guid) -> Result<void>               // [Game]；引用结算 + Unpin
消费契约：
  - UI 图形资源（纹理/字体图集）解码产物归 Asset Record（Asset §3.1 所有权条款），本模块
    只读访问，禁止跨同步点缓存 Record 内部指针（Asset §3.1 禁持条款适用）；布局期每帧经
    句柄/注册表代际校验取只读视图（度量数据消费）
  - 资源形态登记名以 Asset 详设 §2.2 登记表为准：Asset 现登记表无 UI 资源形态——
    登记工单 = UI-ARB-3，**不自行落账**（默认表述：UI 图形复用已登记 Texture2D 形态 +
    字体图集新增 FontAtlas 登记；登记时点约束：先于 UI 叶子编码）
  - 布局引用中的图形资源必须 Pinned（防 LRU 驱逐撕裂，ASSET-R03）；引用解除后 Unpin
    （引用结算经 Asset SubmitRefDeltas 同步点批量提交，Asset §2.5 口径，本 API 无 IO 阻塞）
  - 热重载（ASSET-R05）：句柄不变只换内容版本；布局系统经代际感知自动取新内容，无契约动作
  - 字形度量（AtlasMetrics）为字体图集资源元数据只读视图；本模块不做字形光栅化（§1.2）
```

### 2.5 观测与错误码 — v1-evolving

```
type UiStats { u32 elementCount; u32 visibleCount; u32 depthSkippedCount;
               u32 graphicNotReadyCount; f64 layoutMs; f64 measureMs }
fn QueryUiStats() -> UiStats                         // [Any]；性能面板数据源（visibleCount 供
                                                     //  上层适配对账消费侧展开量）
打点：LayoutMs/MeasureMs 共 2 Zone（低侵入口径）。边归属说明（Animation §2.5 / Input §2.6 /
     Audio §2.4 双通道口径）：Zone 设施原语（BeginZone/EndZone）经 UI→Core 依赖边获取
     （Core §2.10）；业务打点调用归属 = UI→Profiler 显式允许观测边（01 §3.1 已登记，
     无需回填工单，区别于 Input→Profiler 先例）
事件：v1 零事件发布面（交互语义归上层——UI 只供 UiInteractState 状态位轮询 + UiLayoutResult
     数据拉取；事件面引入 = UI-ARB-8 范围复核，登记留档）
错误码 0x000E_xxxx UI 段子表（InvalidParam/NotFound/OutOfMemory 等通用错误复用 Core 通用段 0x0001）：
  0001 GraphicNotReady（布局引用的图形资源未 Ready——降级见 §5，非 Fatal）
  0002 StyleResourceMismatch（字体图集度量数据与引用不匹配：字形缺失/字号不支持）
  0003 ElementNotFound（实体无 UI 组件即调用布局相关查询）
段登记：0x000E 为 UI 预留段（衔接 0x000D Audio 之后；0x000B/0x000C/0x000D 本身亦未登记，
  四者同批回填，序 = 0x000B→0x000C→0x000D→0x000E）；分段权威登记位置 = Core 详设 §2.2
  错误码分段登记表（Core §7 是 schemaId 持久化格式登记表，与本段无关，勿混引）；
  批处理范围 = Core §2.2 分段表同批回填 0x000B/0x000C/0x000D/0x000E + rules/engine_rules.yaml
  **新建 error_segments 节**（R2 修订：批处理执行单动词统一为"新建"——现无该节，
  非回填既有节；AN-ARB-8 原文"回填"动词勘误随批，登记待办见 §9）= UI-ARB-5 文档维护工单
  （非裁决项；AN-ARB-8/IN-ARB-4/AU-ARB-5 同构）
```

### 2.6 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| UiNode/UiRect/UiVisual/UiText/UiInteractState/UiLayoutResult 组件布局、ResolveRect/MeasureText/HitTest 签名与锚点求值公式、Init/Shutdown/RegisterUiSystems/EnsureGraphicLoaded/ReleaseGraphic 签名、布局系统读写集契约（含 UiViewportRect 单例只读）、"消费方只见组件类型"数据拉取口径、单行文本三档对齐语义 | **v1-frozen** |
| UiConfig 字段、UiVisual.sliceInset 扩展、UiText 对齐/折行扩展、UiStats 字段、错误码段子表增补、布局 API 新增重载 | v1-evolving |
| 树遍历实现（DFS 序/脏标记优化）、文本度量查表实现、Stats 采集方式、zOrder 派生细节 | internal |

---

## 3. 数据模型

### 3.1 组件数据与所有权

```
六组件：POD 值语义，驻留 ECS chunk（chunk 存储宿主记账归 Tag=ECS 记账口径，04 §1.1；
  模块自有分配记账 = Tag=UI——UI-ARB-4 方案 C 落定，宪法 v1.5 MemTag v1.2）；所有权归
  ECS Archetype 存储；本模块经系统读写集授权访问，无模块自有长生命周期实体对象
布局运行时无堆分配设计：组件全内联值字段（Guid/标量/定长缓冲/镜像描述），无指针、无外部池；
  树遍历状态（父矩形传递栈）走帧 Arena（§3.3），无独立节点池
写路径唯一性：UiLayoutResult 唯一写者 = 布局系统（授权模型，§2.3）；UiInteractState 唯一写者 =
  上层 App 适配（UI 只读）；UiViewportRect 单例唯一写者 = App 适配/消费方（读写集显式声明
  ECS-R05，UI 只读——GetSingletonRead [Any]，§2.3）；UiNode/UiRect/UiVisual/UiText 写者 =
  编辑方（App/上层经 CommandBuffer，[Game]，与 UI 无涉）——写路径冲突面在调度器读写集
  校验下闭环（ECS-R05）
```

### 3.2 资源数据所有权

```
UI 图形/字体图集解码产物归 Asset Record（cpuBlob，Asset §3.1 所有权条款）；
  本模块仅持 Guid/AssetHandle（API-R06：长期存活引用一律代际句柄）；
  布局引用中 Pinned 由本模块经 SetPinned 驱动；驱逐由 Asset LRU 统一执行（本模块无驱逐决策权）；
  资源销毁权归 Asset evictor——本模块对 Asset 管辖句柄无 Destroy 权，防双重销毁
```

### 3.3 帧内临时

```
布局求值临时（遍历栈、父矩形传递缓冲、文本度量暂存）走 Core FrameArena（MEM-R02：Arena 对象
  禁跨帧持有）；稳态零堆分配（MEM-R05）：布局路径唯一允许的分配 = Arena 线性分配，帧末整体重置
```

### 3.4 禁止持有（结构性禁令）

- 组件内任何裸指针/引用/unique_ptr（ECS-R02，[AUTO] 扫描）；
- 跨同步点缓存 Asset Record 内部指针/度量数据内部指针（Asset §3.1 禁持条款；只允许 Guid/AssetHandle）；
- 布局结果任何"UI 侧池 + 裸指针外泄"形态（布局结果唯一权威载体 = UiLayoutResult 组件，UI-ARB-6 默认表述）；
- **ImGui 符号/Editor 符号任何形式的引用**（硬红线 1，DEP-R07 符号扫描 + banned_edges 双闸）；
- **RenderView/Camera/FrameGraph/Pass 声明面任何形式的引用**（硬红线 2，Renderer v1-frozen 冻结面）；
- 对 Input 事件/快照的任何直接引用（无边即禁，交互通道契约 = UI-ARB-8）；
- 对窗口对象/平台原生句柄的任何引用（Core PlatformWindow 授权语义同构，UI 不感知窗口）；
- 跨线程裸引用共享可变布局态（THR-R03：组件写路径全部收敛于 [Game] 授权模型）。

---

## 4. 关键流程时序

### 4.1 初始化（App 装配层驱动）

```
App（装配）→ UI::Init(UiConfig{ maxUiDepth=32, … })
  ├─ ECS 组件类型注册：UiNode/UiRect/UiVisual/UiText/UiInteractState/UiLayoutResult
  │   （ECS-R06 全局注册，重名/ID 冲突 → Result 失败 = App 启动终止，ECS §5 工程错误口径）
  ├─ RegisterUiSystems()：布局 System 登记（读写集声明，ECS-R05 校验，漏声明 = 启动失败；
  │   order 区间约定 1000..1999，§2.3；读写集含 GetSingletonRead(UiViewportRect) [Any]）
  ├─ Query 注册：布局查询（with UiRect）+ 结果查询（with UiLayoutResult，供消费方复用）
  ├─ 序列化钩子登记：UiNode/UiRect/UiVisual/UiText 四组件 ComponentSerializerHooks 提供给
  │   Scene（Scene 遍历序列化，ECS §7 契约；UiLayoutResult/UiInteractState 不登记——派生/
  │   运行时状态，§7）
  ├─ Profiler Zone 登记：LayoutMs/MeasureMs 两 Zone（低侵入打点，边归属见 §2.5 口径）
  └─ 返回 Result<void>；预算 <50ms（无资源加载、无 GPU 依赖）
装配点默认表述：Core/Asset/ECS 之后、Editor::Init 之前；App 详设装配序精确阶段位随 App
  装配序回填（文档维护项，随 UI-ARB-3 一并提请，Input IN-ARB-10 / Audio AU-ARB-2 先例同构）
```

### 4.2 每帧更新（ECS §4.2 权威流水线的 UI 侧展开）

```
[Game 帧 N · S1 同步点] 结构变更命令 flush 后
  → RunSystems(PrePhysics) → RunSystems(PostPhysics)
    （UI 无系统登记于这两阶段，流水线原样经过；上层 App 适配层在本窗口内完成交互状态写入：
      读 Input 快照 + HitTest 编排 → GetMutable<UiInteractState>/CommandBuffer 写入——
      通道契约 = UI-ARB-8）
→ [S2 同步点] CommandBuffer flush + 事件派发（ECS §4.2 第二轮投递口径）
→ RunSystems(World&, PreRender)                        ← UI 布局系统执行点（S2 之后）
  → Animation 采样系统先行（order 0..999）→ UI 布局系统（order 1000..1999，§2.3）
  → 视口写入方（App 适配/消费方，PreRender 组内成员）先于 UI 布局区间写入 UiViewportRect
    单例（order <1000，本帧写入本帧生效——UI-ARB-9 附带义务，§2.3）
  → 布局 System：Query(读 UiNode/UiRect/UiVisual/UiText/UiInteractState
    + GetSingletonRead(UiViewportRect)) 自根 DFS 遍历
    → 逐元素代际校验图形句柄（失效 → 本帧纯色回退 + 计数，见 §5）
    → ResolveRect 锚点求值（父矩形传递，O(1)/元素）→ 文本度量（含 UiText 元素）
    → visible/zOrder 求值 → GetMutable<UiLayoutResult> 写回（授权模型，THR-R02 v2）
→ 渲染提取/上层适配消费：消费方经 ECS 查询**拉取** UiLayoutResult（PreRender 系统产物，S2 后；
  01 §3.2 第 6 条数据拉取；消费方不 include UI 头，仅见组件类型——硬红线 2；
  顶点展开/上传/合批/Pass 归属全部为消费方动作，UI 零参与）
回写：UiStats 更新（elementCount/visibleCount/layoutMs；深度跳过与资源未回退计数）
```

### 4.3 异步路径（UI 图形资源加载）

```
EnsureGraphicLoaded → Asset Load（异步，IO 线程解码，THR-R04：IO 产物经队列交主线程装配）
  → LoadState=Loading 期间布局引用该资源 → 本帧该元素纯色/占位回退 + GraphicNotReady 计数
    （§5；不排队自动重算、不阻塞主线程）
  → Ready（AssetLoaded 事件经总线，Game 同步点消费）→ Pinned 生效 → 下帧布局取真内容
  → Failed（原因链经 Asset GetFailure 查询，API-R04 显式失败终态）→ 持续回退 + 告警计数
契约：主线程零 IO 等待（ASSET-R06 ≤1ms 红线由 Asset 侧保证；本模块无同步加载调用点，
     LoadSync 白名单零登记）
```

### 4.4 关停（THR-R09 段位）

```
停产帧 → 最后一次 RunSystems 完成 → 全部布局引用图形逐一 ReleaseGraphic（Unpin + 引用结算，
   资源销毁权归 Asset evictor——Animation §4.4 同口径）→ 组件注销随 World 析构（模块逆序析构段）
→ 无自有帧尾安全队列依赖（无 GPU 资源——硬红线 2：顶点上传归消费方）、无 Job 依赖
   （UI-ARB-1 若落定并行：取消/等待布局 Job 有界超时，THR-R08，随裁决并入本段）
```

---

## 5. 异常与失败路径

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Init 组件注册冲突（重名/哈希碰撞） | Result 失败 = App 启动终止（ECS §5 工程错误口径） | 不静默放行；重命名组件名即解决 |
| 读写集校验失败（漏声明，含视口写入方漏声明 UiViewportRect） | 启动失败同上（ECS-R05） | 工程错误不静默 |
| 图形资源未 Ready（Loading 中布局求值） | 该元素本帧纯色/占位回退 + GraphicNotReady 计数；Ready 后下帧自动取真内容 | 不排队、不阻塞主线程；开发期可见性诊断 |
| 图形资源加载 Failed | GetFailure 原因链可查；持续回退 + DEBUG 计数 | 不崩溃；依赖传播链由 Asset 保证 |
| 布局引用句柄失效（热重载期/驱逐竞态窗口） | 本帧纯色回退 + DEBUG 计数；下帧重校验 | 不崩溃（句柄代际结构性保证，MEM-R04） |
| 字体图集度量不匹配（字形缺失/字号不支持） | StyleResourceMismatch（可查）+ 该文本元素度量回退（估算宽度）+ DEBUG 计数 | 输出估算布局兜底；不做运行时光栅化兜底（§1.2 边界） |
| UI 树深度超 maxUiDepth | 该子树整体跳过 + depthSkippedCount 计数 + 告警 | 不崩溃；上限 = 配置常量，调整须回归 §6 |
| 父链断裂/孤儿节点（parent 指向死实体） | 该元素按根矩形求值 + DEBUG 告警计数（悬亡 Entity 经代际校验自然暴露，ECS-R03） | 不崩溃；树修复归编辑方（App/上层） |
| 文本超 FixedStr64 容量 | 编辑方截断责任（写入侧钳位）；布局侧按缓冲实际内容度量 | 不崩溃；容量调整须回归 chunk 占用测试（§2.1 核算表） |
| 布局耗时超预算 | Perf 面板红色 + Zone 数据定位 | 不截断布局（正确性优先）；并行化 = UI-ARB-1；脏标记优化归 internal |
| 稳态堆分配 >0（MemTag 监控，Tag=UI） | PERF 面板按 Tag=UI 定位分配点（UI-ARB-4 方案 C 落定，MemTag v1.2） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现零分配 |
| 实体销毁时布局引用存在 | 组件随 archetype 销毁；Pinned 结算漏项由帧末对账兜底 | DEBUG 对账计数（Retain/Release 守恒，Asset §8 口径） |
| 视口写入方未执行/UiViewportRect 本帧未写入（异常路径） | 布局系统沿用上帧单例值做相交判定 + DEBUG 告警计数（写入方 order 先行义务由 ECS-R05 读写集声明 + UI-ARB-9 附带义务保证，违约 = 工程错误） | 不崩溃；可见性剔除降级为保守判定 |

---

## 6. 性能预算与约束

| 项 | 预算 | 依据 |
|---|---|---|
| 布局求值（Game 线程串行默认，S2 后 PreRender 单执行点，§2.3/§4.2 同口径） | ≤0.3ms @1000 元素 | PERF-R02 Game 线程 8ms 预算的分配（≤4%）；UI-ARB-1 若并行则收紧至 ≤0.15ms |
| 单元素锚点求值 | O(1)，<0.3µs | ResolveRect 纯函数（加减乘常数次） |
| 文本度量 | ≤0.1ms @256 文本元素（查表 O(字符数)） | 字体图集元数据消费 |
| 组件 chunk 占用 | 典型全量元素 **≈296 B**（16KB chunk **≈54 元素/chunk**，§2.1 核算表，R2 修正：非 276 B/59）；文本密集 archetype 有效率告警线 **≥85%**（基线按 ≈296 B 核算口径） | ECS-R01；文本密集实体 archetype 隔离为设计约束（非缺陷），文档化于 §3.1 |
| 稳态堆分配 | 0/帧（**记账 Tag=UI——UI-ARB-4 方案 C 落定，宪法 v1.5 MemTag v1.2**） | MEM-R05 硬约束 |
| 打点开销 | 2 Zone ≤100ns/次 | 06 §3 CPU Zone 口径（设施经 Core 边、调用归属 UI→Profiler 观测边，§2.5） |
| 主线程 IO 等待 | 0（无 LoadSync 调用点） | ASSET-R02/R06 |
| UI 资源 CPU 驻留 | 账本归 Asset（06 §2 "其他 15%" 份额内）；本模块无预算决策权 | MEM-R07 联动 |

**热点函数**：DFS 树遍历与父矩形传递、ResolveRect 求值内环、文本度量查表、UiLayoutResult 写回（SOA 列访问由 ECS ChunkView 组织，调用方口径同 Math §6）。**性能风险点**：① 文本密集界面 chunk 有效率下降（FixedStr64 占用主导——容量与 archetype 组织调整须回归核算表，基线 ≈296 B）；② 每帧全量重算在万级元素时逼近预算（脏标记优化归 internal，契约不变；UI-ARB-1 并行化为预案）；③ UiLayoutResult 镜像字段与 UiVisual 双源一致性（镜像由布局系统单点写入，消费方禁回查 UiVisual——§3.4 禁令 + §8 并发用例覆盖）。

**压测验收**（进入回归基准，与 06 §3 机制联动；chunk 占用口径按 R2 修正后 ≈296 B/约 54 元素 per 16KB chunk 对账）：1000 元素 × 5 层树 @60fps，layoutMs 中位 ≤0.3ms；256 文本元素度量 ≤0.1ms；30 分钟长跑零泄漏、稳态零堆分配（MemTag 速率表，Tag=UI）；布局确定性：同组件输入序列 → UiLayoutResult 输出逐位一致（锚点公式 v1-frozen 语义验证）。

---

## 7. 序列化/持久化规则

- UI **无自有持久化格式**；UI 资源格式（图集/字体图集容器）、导入器、迁移器全部归 Asset（Asset 详设 §7 登记表 + §2.9 迁移器规则）——Asset §2.2/§7 现未登记 UI 资源形态，**登记为工单（UI-ARB-3），不自行落账**；
- UI 组件（UiNode/UiRect/UiVisual/UiText）序列化由 Scene 经 ComponentSerializerHooks 遍历（ECS §7 契约）——字段清单由本模块登记，schemaId 沿用 Scene 0x0003；
- **UiLayoutResult / UiInteractState / UiViewportRect 不序列化**（每帧派生数据 / 运行时交互状态 / 运行时视口状态，非持久状态）；
- 组件字段演进规则：新增字段 = Scene schema 小版本；废弃走迁移器（Scene 职责），本模块只更新钩子（同 Renderer/Animation §7 口径）；
- 组件字段内资源引用一律 Guid 文本（ASSET-R01）。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 正常 | 锚点求值公式 golden 对账（重合/分离锚点两态、pivot 各象限、offset 正负）；DFS 遍历序与父矩形传递正确性；视觉描述镜像与 UiVisual 一致性；文本度量 golden（AtlasMetrics 已知字形宽表）；三档对齐产物坐标；visible/zOrder 求值；HitTest 边界含含不含（点在边缘/角落）；视口相交剔除（UiViewportRect 单例写入 → 本帧布局生效，写入方 order 先于 UI 布局区间时序用例） |
| 边界 | 树深 = 1/32/maxUiDepth+1（超限子树跳过计数）；单根/多根/孤儿节点（parent 悬亡）求值；空树/零元素；anchorMin>anchorMax 非法输入 DEBUG 断言；文本空串/64 字符满容/超容截断；sliceInset 全 0 与四边不等；Null texGuid 纯色路径；Null Entity 全 API 安全；颜色越界钳位；视口矩形与 screenRect 恰好相切/零面积相交（剔除边界两态） |
| 异常 | GraphicNotReady 全链（Loading→Ready→布局取真 与 Loading→Failed→持续回退 两分支）；句柄代际失效纯色回退；StyleResourceMismatch 度量回退（估算宽度）；Retain/Release 守恒对账（实体销毁漏项兜底）；Init 注册冲突/读写集漏声明启动失败路径（含视口写入方漏声明 UiViewportRect）；上帧 UiViewportRect 残留降级路径（§5） |
| 并发 | 布局系统写集校验（UiLayoutResult 外部写路径扫描 = 零）；[Any] 只读查询（含 GetSingletonRead(UiViewportRect)）与 [Game] 布局写并发无数据竞争（E-ARB-5 授权模型用例）；S2 同步点 flush 后取 QueryView 一致性（布局系统于 PreRender 阶段执行，ECS §4.2 口径）；上层 App 适配层 S1 窗口写 UiInteractState 与布局系统 S2 后读的时序隔离验证；视口写入方（PreRender order <1000）写 UiViewportRect 与布局系统（order 1000..1999）读的本帧时序验证（写入方迟于布局区间 = 违约检出）；镜像字段与 UiVisual 双源一致性（布局单点写入断言）；若 UI-ARB-1 落定并行：分块写互斥/Job 超时降级串行 |
| 性能 | §6 压测项进回归基准（chunk 占用按 ≈296 B/约 54 元素 per 16KB chunk 对账）；layoutMs/measureMs Zone 与 UiStats 对账；chunk 占用随 FixedStr64 容量/文本密集度矩阵回归 |
| 合规 | **硬红线 1 扫描**：ImGui 符号零引用（DEP-R07 符号扫描，UI 目录白名单外报警）+ Editor 符号零引用（双向无边核对）+ 窗口绑定/ImGui 后端符号零引用（ED-ARB-4 口径：绑定面归 Editor 自有体系）；**硬红线 2 扫描**：RenderView/Camera/FrameGraph/Declare/AddPass/Compile/BindMaterial 符号零引用（Renderer v1-frozen 冻结面）+ Scene/Renderer 符号零引用（DEP-R11 字面 + banned_edges 机读 {from: UI, to: [Scene, Renderer]}，UI-ARB-3 批处理附带增补）；**无边即禁显式全集 = Scene/Renderer/Editor/Physics/Audio/Animation/Input/Network/Navigation/Streaming/Localization 符号零引用**（Input 无边专项核对——交互状态仅经组件通道）；LoadSync 零调用点（ASSET-R02 机读核对）；组件裸指针扫描（ECS-R02）；直接 new/delete 零引用（MEM-R01）；Core Event ABI 零触碰（v1 零发布面审计）；Zone 仅 2 处（低侵入侵入性审计，调用归属 UI→Profiler 观测边）；平台条件编译零出现（DEP-R03 ifdef 扫描，`src/ui/` 白名单外报警）；MemTag 记账仅 Tag=UI（UI-ARB-4 方案 C 落定，v1.2 枚举合规扫描） |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明（含候选方案） |
|---|---|---|---|
| UI-ARB-1 | 布局计算线程归属 | THR-R02 v2 / ECS-R05 / UI 预算 / AN-ARB-4 同构 | **waiting-arbitration（未决议，维持登记）**。A=Game 线程串行（本文默认表述，≤0.3ms 预算内；UiInteractState 上层 S1 写与布局 S2 后读时序天然隔离）vs B=Job 并行分块布局（写集授权并行写，E-ARB-5 方案 A 已具备授权基础；收益=万级元素缩短帧尾，代价=与 Animation 采样同阶段 Job 竞争 + 上层交互写时序须重证，THR-R02 v2 关联证据链） |
| UI-ARB-2 | 文本内容载体与排版深度边界 | 职责口径（人工约束 8：不做富文本排版引擎选型落地）/ chunk 占用 / ECS-R02 | **waiting-arbitration（未决议，维持登记）**。A=inline FixedStr64 定长缓冲 + 单行三档对齐（本文默认表述；v1-frozen 布局）vs B=Guid 字符串表引用（文本外置，需定义字符串资源形态并登记 Asset，长文本支持）vs C=多行折行/混排排版原语（职责扩权确认项，**富文本排版引擎选型落地明确不做**，禁自行实现；折行最小集若刚需须人工确认扩权并重算 §6 度量预算）。载体翻案 = UiText v1-frozen 布局变更，须 ARB-D06 |
| UI-ARB-3 | UI 图形/字体图集资源形态登记 + 装配位回填 | Asset §2.2 资源形态登记表 / Asset §7 子格式登记表（均 v1-evolving）/ App 详设装配序 | **waiting-arbitration（未决议，维持登记；登记工单不自行落账）**。A=UI 图形复用已登记 Texture2D 形态 + 字体图集新增 FontAtlas 登记（含 AtlasMetrics 度量元数据，本文默认表述）vs B=新增 UI 专用子格式族（.kuitex/.kuifont，Asset §7 登记表增行）vs C=复用通用数据块形态（弱类型，失去 per-格式校验与迁移器挂载点，倾向排除留档）。登记时点约束：先于 UI 叶子编码（Load 编译依赖登记名）。批处理范围含 App 详设装配序补 UI::Init 阶段位（§4.1 注记）。**批处理范围附带增补（R2 建-1）：rules banned_edges 增补 {from: UI, to: [Scene, Renderer]}——硬红线 2 升格机读强度，与 DEP-R11 字面条目同等强度** |
| UI-ARB-4 | UI 内部记账 MemTag 归属 | MemTag 枚举面（宪法 v1.5 MemTag v1.2）/ MEM-R01 | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 方案 C：新增 Tag=UI**（MemTag v1.2 九新 Tag 批次落定，ARB-D06 枚举递增通道，先例 = R-ARB-6 流程成熟）；方案 A=借 Tag=Temp（R-ARB-6+S-ARB-5 先例否决）、方案 B=借 Tag=ECS（布局临时/统计非 ECS 数据语义失配）排除留档。**原"暂以 GeneralHeap/FrameArena 承接"过渡注记移除——记账口径即落定值**：模块自有分配一律 Tag=UI 记账（chunk 组件存储宿主口径归 ECS，§3.1）；正文 §3.1/§5/§6/§8 已按落定值回填 |
| UI-ARB-5 | 0x000E 错误码段批处理回填 | Core §2.2 错误码分段登记表（分段权威位置）/ rules/engine_rules.yaml error_segments | 文档维护项（同 AN-ARB-8/IN-ARB-4/AU-ARB-5 性质），非裁决项。批处理范围 = Core §2.2 分段表**同批回填 0x000B（animation）/0x000C（input）/0x000D（audio）/0x000E（ui）**，按 0x000B→0x000C→0x000D→0x000E 序登记 + rules/engine_rules.yaml **新建 error_segments 节**（现无该节，Input 已发现，非回填既有节；动词统一口径见 §2.5 与 §9 批处理登记——AN-ARB-8 原文"回填"动词勘误随批） |
| UI-ARB-6 | 绘制原语展开归属与消费通道确认 | 硬红线 2（呈现边界）/ 硬约束口径"组件/顶点批描述等值语义" / API-R05 通道 1 | **waiting-arbitration（未决议，维持登记）**。A=UI 产元素级 quad 描述（UiLayoutResult 值语义），顶点展开/上传/合批归消费方（本文默认表述；消费通道 = ECS 组件数据拉取，消费方只见组件类型，Animation 姿态消费同构）vs B=UI 产顶点批缓冲数据（UI 侧展开顶点入双缓冲，消费方零展开——需定义跨模块顶点数据面与所有权/生命周期契约，触碰呈现边界的解释面，须人工确认；且引入 UI 侧逐帧顶点写成本）vs C=组件 + 双缓冲快照双轨（快照面所有权与 Arena 归属须登记，复杂度高，倾向排除留档） |
| UI-ARB-7 | 容器布局族深度 | 职责口径（§1.2"不做布局算法引擎化"）/ UE UMG 对标 | **waiting-arbitration（未决议，维持登记）**。A=v1 锚点求值 + 绝对定位（本文默认表述，ResolveRect 公式 v1-frozen）vs B=最小容器原语（垂直/水平堆叠、网格——UiNode 扩展布局模式字段，v1-evolving 承接）vs C=自动布局/约束求解引擎（富文本同级排除项，明确不做）。方案 B 不触冻结面（组件 v1-evolving 只增），实为增量功能权衡 |
| UI-ARB-8 | 交互状态通道契约 | 硬约束（UI 无 Input 边）/ API-R05 / §2.1 UiInteractState | **waiting-arbitration（未决议，维持登记）**。A=UiInteractState 由上层 App 适配层写入（App 读 Input 快照 + HitTest 编排），UI 零 Input 感知、零事件发布面（本文默认表述；v1-frozen 状态位集）vs B=UI 内建交互事件发布面（hover/click 事件经 Core 总线——事件源仍须上层写状态，增加一层转发语义；且触碰 v1 零事件面登记，载荷 POD 走既有 ABI）vs C=UI 提供命中测试编排 API（UI 遍历树做拾取——需 Input 点位入参，仍无边，倾向排除留档）。方案 A 的 App 侧写通道（S1 窗口授权写）为本文档级约定，若 guardian 判定须服务注入接口化（IUiServices 形态）随本工单升级 |
| UI-ARB-9 | 裁剪与深度排序语义归属 | 硬红线 2（不触碰 RenderView/Camera 面）/ §2.3 可见性语义 | **waiting-arbitration（未决议，维持登记）**。A=UI 仅产 zOrder + 视口外 visible=false 最小裁剪（本文默认表述；**R2 修订 P2-2：视口矩形承载机制落名 = ECS 单例组件 UiViewportRect**——UI 经 GetSingletonRead [Any] 只读（E-ARB-4 口径），写入方 = App 适配/消费方，读写集显式声明（ECS-R05）；生效时序：写入方与 UI 布局系统同为 PreRender 组内成员，写入方 order 先于 UI 布局区间（<1000），本帧写入本帧生效）vs B=矩形裁剪链/遮罩（clipParent 链求值）归 UI（布局语义内聚，代价 = DFS 状态机复杂度 + §6 预算上浮）vs C=全部裁剪归消费方（UI 零裁剪，消费方重复求值）。方案 A/B 均不触冻结面，纯权衡。**附带核销义务（R2 P2-3）：为 Renderer 提取系统预留 PreRender order 显式区间（如 ≥2000），登记为文档维护批处理——Renderer 侧回填，不在本文档改（见 §9 批处理登记 ①）** |
| UI-ARB-10 | 动效/过渡原语边界 | 职责口径（人工约束 8：不做 UI 动画编辑器）/ AN-ARB-9 同构 | **waiting-arbitration（未决议，维持登记）**。A=v1 不做（本文默认表述，登记留档防自行实现；动效驱动 = 上层每帧改写 UiRect/UiVisual 组件值，Animation/补间逻辑归上层）vs B=最小补间原语（透明度/位移动画的帧内插值求值原语——职责扩权确认项，禁自行实现）vs C=接入 Animation 系统（需 UI↔Animation 通道，均无登记边，**已排除**留档）。**UI 动画编辑器明确不做**（人工约束 8，任何轮次不重开） |

**文档维护批处理登记**（非裁决项、登记待办，均**不在本文档改**）：

1. **Renderer 详设**：为渲染提取系统预留 PreRender order 显式区间（如 ≥2000）——UI-ARB-9 附带核销义务（R2 P2-3；与 UI 布局区间 1000..1999、Animation 采样区间 0..999 及视口写入方 <1000 区间衔接）；
2. **Renderer 详设**：§1.2"运行时 HUD 仅经调试绘制通道"与 §2.5"调试绘制不可用于运行时 UI"自相矛盾勘误（R2 建-2，Renderer 侧统一口径）；
3. **AN-ARB-8（Animation 详设）**：原文 error_segments 节登记动词"回填"勘误——批处理执行单统一为"**新建** error_segments 节"（rules/engine_rules.yaml 现无该节，R2 建-3；与本文 §2.5/UI-ARB-5 口径一致，随批处理执行）。

> 工单移交：以上工单由 engine-architecture-guardian 收集为权衡工单。**⑭批次决议（MODULE-BATCH-ARB11-19）已回填：UI-ARB-4=C（MemTag=UI 落定；"暂以 GeneralHeap/FrameArena 承接"过渡注记已移除，记账口径即落定值）**；UI-ARB-3 维持 waiting-arbitration 登记口径（触碰 Asset 登记面）；UI-ARB-2/6/8 含冻结面/职责扩权解释面的翻案条款（UiText 布局变更须 ARB-D06；方案 C 项倾向排除留档）；UI-ARB-1/7/9/10 维持方案对比登记口径（UI-ARB-9 另承载 R2 落名义务与附带核销义务，见行内与上方批处理登记）；UI-ARB-5 为文档维护批处理项（非裁决项，动词统一"新建 error_segments 节"）。
