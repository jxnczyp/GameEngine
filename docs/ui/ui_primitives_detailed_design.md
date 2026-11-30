# UI 叶子详设：UI-1 组件契约与布局原语（ui_primitives）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，module-implementer 编码闸门开放
> 叶子标记：【叶子，停止拆分】　预估业务 C++ ≈300 行（**≤500 达标，零豁免**）
> 上位文档：[ui_module_detailed_design.md](../ui_module_detailed_design.md) v1.2（R3 ⑪~⑲批次决议回填：**UI-ARB-4 = 方案 C，MemTag=UI 落定**）§2.1/§2.5/§2.6/§3.1/§3.4/§6/§8 · 拆分：[split_L1.md](split_L1.md) §3 UI-1 行（模板参照：asset/registry_detailed_design.md）
> 宪法锚点：ECS-R02/R03/R05 · MEM-R01/R02/R05 · THR-R01 · API-R03/R04 · ASSET-R01 · DEP-R01/R02/R07/R11
> 依赖权威：[global_deps.md](../global_deps.md) v1.4 `ui: [core, math, asset, ecs, profiler]`（本叶实际使用子集 = Core + Math，边集合规核对见 §1.3）

**硬红线逐叶合规登记（本叶）**：
- **硬红线 1**：ImGui 符号零引用（DEP-R07 `allowed_dirs=["src/editor/","src/core/debug/overlay/"]` 不含 `src/ui`，[AUTO] 构建即败兜底）+ Editor 符号零引用（DAG 双向无边）+ 窗口绑定/ImGui 平台后端符号零引用（ED-ARB-4 口径）。本叶合规登记行：**类型定义/原语实现面零上述符号**（纯 POD + 纯函数，结构性无依赖面）；
- **硬红线 2**：RenderView/Camera/FrameGraph/DeclareTexture/AddPass/Compile/BindMaterial 符号零引用 + **不登记渲染 Pass** + Scene/Renderer 符号零引用（banned_edges `{from: UI, to: [Scene, Renderer]}` 增补尚未落 rules——UI-ARB-3 批处理范围附带，**既有工单引用，非新增**）。本叶合规登记行：**UiViewportRect 单例承载纯像素矩形，零 Camera/RenderView 语义（结构性落位）**；布局原语输入/输出均为像素坐标值，不感知任何呈现对象。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| guardian 叶子评审 | 评审通过 | 新模块第二批叶子评审（2026-11-29，归档 MODULE2-LEAF-RELEASE.md）：无硬违规，叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，编码闸门开放 |
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |
| P2-1 | 已核销（批处理回填，2026-11-29） | guardian 批处理裁定（依据 guardian 评审报告 2026-11-29）：§2.1「Renderer PreRender order ≥2000 区间预留登记」的归属由「UI-ARB-5 批处理面」纠正为「上位详设 §9 批处理登记①（UI-ARB-9 附带核销义务，Renderer 侧执行）」——UI-ARB-5 边界仅限 0x000B~0x000E error_segments；其余零改动 |

---

## 1. 模块定位与边界

### 1.1 单一职责

UI 层内**唯一类型定义点**：六 POD 组件（UiNode/UiRect/UiVisual/UiText/UiInteractState/UiLayoutResult）+ UiViewportRect 单例的类型定义；锚点求值 ResolveRect / 单行文本度量 MeasureText / 矩形命中 HitTest 三**纯函数原语**；错误码 UI 段（0x000E_xxxx）三错误码映射；组件逐组占用核算表维护（典型全量 ≈296 B 口径，§2.3）。

### 1.2 做什么 / 不做什么

- **做**：
  - 六组件 POD 定义（v1-frozen 布局，ECS-R02 纯值语义：全内联 Guid/标量/定长缓冲/镜像描述，无指针无外部池；UiLayoutResult ≥80 B 对齐核算随字段演进回归 §2.3）；
  - UiViewportRect 单例类型定义（像素矩形纯数据；承载机制与读写集声明见上位详设 §2.3，本叶仅落类型）；
  - ResolveRect（锚点求值公式 v1-frozen，UE Anchors 同构：重合/分离锚点两态 + pivot + offset 正负）；
  - MeasureText（AtlasMetrics 只读元数据消费，O(字符数) 查表）；
  - HitTest（矩形命中边界语义，**仅原语**——拾取编排归上层 App 适配，UI-ARB-8 封口）；
  - 错误码映射（0x000E 段三值 + 通用错误复用 Core 通用段 0x0001）；
  - anchorMin>anchorMax 非法输入 DEBUG 断言；颜色越界钳位（写入侧 [0,1]）。
- **不做**：图形句柄结算/Pinned 驱动（归 UI-2）；布局遍历编排与 UiLayoutResult 写（归 UI-3，唯一写路径）；组件注册/序列化钩子登记/Zone 登记/合规核账（归 UI-4）；文本折行/混排（UI-ARB-2 禁自行实现）；容器布局/约束求解（UI-ARB-7 禁自行实现）；补间/动效原语（UI-ARB-10 禁自行实现）；命中测试树遍历编排（UI-ARB-8）；任何堆分配（**零分配面**）。

### 1.3 允许依赖

- **层内**：**零出边**（纯契约底座——UI-2/UI-3/UI-4 单向依赖本叶，本叶不依赖任何层内叶）；
- **模块级**：Core（Result/ErrorCode 分段/Entity/FixedStr64/DEBUG 断言设施）、Math（Vec2/Vec4 值类型）——均为 `ui: [core, math, asset, ecs, profiler]` 允许集合子集，**边集合规核对：无缺边、无冲突**；
- **说明**：Asset/ECS 系统面/Profiler 符号零引用（组件类型值定义不触 ECS 系统 API；虽 Asset/ECS/Profiler 在模块允许集合内，本叶无使用点——非禁止冲突，仅零使用登记）。

### 1.4 禁止依赖 / 禁止调用清单

- Asset 全部符号（Guid 值字段引用契约归本叶定义，结算归 UI-2）；
- ECS Query/GetMutable/SystemStage/GetSingletonRead 系统面符号（组件注册由 UI-4 执行）；
- Profiler Zone 设施与调用；
- **ImGui/Editor/窗口绑定/ImGui 平台后端一切符号（硬红线 1）**；
- **RenderView/Camera/FrameGraph/Declare/AddPass/Compile/BindMaterial 一切符号（硬红线 2）**；
- Input 一切符号（无边即禁——UiInteractState 为纯状态位，写通道归上层，UI-ARB-8）；
- 文本折行/混排/多行排版实现（UI-ARB-2）；容器布局/约束求解实现（UI-ARB-7）；补间/动效原语实现（UI-ARB-10）；命中测试树遍历编排（UI-ARB-8）；
- 直接 new/delete（MEM-R01——本叶零分配面）。

---

## 2. 对外公开 API 契约

> 签名记法：伪签名（意图级，非实现，零代码）。线程标注逐 API（THR-R01）：本叶全部执行面为**纯函数原语 [Any]**（只读入参值拷贝，无共享可变状态）；POD 组件类型无方法无线程归属（数据面）；DEBUG 断言/钳位随调用方执行上下文（[Any] 安全）。
> ABI 档位：六组件布局 + UiViewportRect 单例布局 + 三原语签名与锚点求值公式 + 命中边界语义 + 三档对齐语义 = **v1-frozen**；错误码段子表增补 = **v1-evolving**（只增不改，API-R03）。
> 失败表达：原语签名 v1-frozen 无 Result 包装（见 §9 U1-1 权衡登记）；错误码段供编排层（UI-3）与资源接缝层（UI-2）上抛使用。

### 2.1 组件类型（v1-frozen 布局）

```
type UiNode { parent: Entity; firstChild: Entity; nextSibling: Entity }        // 24 B；Null=根/叶端
type UiRect { anchorMin: Vec2; anchorMax: Vec2;                                // 48 B；anchor 重合=绝对定位
              offsetMin: Vec2; offsetMax: Vec2; pivot: Vec2; sizeDelta: Vec2 }
type UiVisual { texGuid: Guid; color: Vec4; sliceInset: Vec4 }                 // 48 B；Null texGuid=纯色（ASSET-R01）
type UiText { content: FixedStr64; fontSizePx: f32; color: Vec4;
              align: enum { Left, Center, Right } }                            // 92 B；v1 单行三档对齐（UI-ARB-2）
type UiInteractState { hover: bool; pressed: bool; focused: bool; enabled: bool }  // 4 B；写者=上层 App 适配
type UiLayoutResult {                                                          // 字段合计 75 B → 对齐 ≥80 B（§2.3）
  screenRect: { x: f32; y: f32; w: f32; h: f32 }
  visible: bool; zOrder: u16
  texGuid: Guid; color: Vec4; sliceInset: Vec4                                 // 视觉描述镜像（值语义，单组件自足）
  textMetrics: { baselineOffset: f32; advanceWidth: f32 } }
singleton UiViewportRect { rect: { x: f32; y: f32; w: f32; h: f32 } }
  // ECS 单例组件（非逐实体组件）；读方=UI 布局系统 GetSingletonRead [Any]（E-ARB-4 口径）；
  // 写方=App 适配/消费方，读写集显式声明（ECS-R05）；写入方 PreRender order <1000 时序声明
  // 与 Renderer PreRender order ≥2000 区间预留登记 = 上位详设 §9 批处理登记①（UI-ARB-9
  // 附带核销义务，Renderer 侧执行——P2-1 归属纠正，2026-11-29，guardian 批处理裁定：
  // UI-ARB-5 边界仅限 0x000B~0x000E error_segments），引用不自行落账；本叶零写入路径
```

### 2.2 布局原语（v1-frozen 签名，[Any] 纯函数）

```
fn ResolveRect(parentRect, uiRect: UiRect) -> screenRect
  // [Any]；无状态无副作用，O(1)；锚点求值公式 v1-frozen：
  //   pos = parentRect.min + anchor × parentSize + offset；
  //   anchor 重合态 size = sizeDelta，分离态 size 由 offsetMax-offsetMin 对差派生；
  //   pivot 参与对齐基准换算（v1 不涉旋转——旋转原语不在 v1 面，登记留档）
  // 非法输入（anchorMin>anchorMax）：DEBUG 断言拦截，Release 态按分量钳位（§5）
fn MeasureText(content: string_view, fontSizePx: f32, atlasMetrics: AtlasMetrics) -> advanceWidth: f32
  // [Any]；O(字符数) 查表；atlasMetrics 为字体图集元数据只读值面（形态登记=UI-ARB-3 引用）；
  // 字形缺失条目：DEBUG 断言 + 该字符零宽贡献（不静默升级为错误——签名 v1-frozen 无 Result 包装，
  // 失败表达权衡=§9 U1-1；StyleResourceMismatch 判定面归 UI-2、估算兜底归 UI-3 编排）
  // 空串 → 0；字号不支持 → 该文本整体回退估算路径由编排层触发（§5）
fn HitTest(screenRect, point: Vec2) -> bool
  // [Any]；O(1)；边界语义（v1-frozen 登记）：闭区间 [min,max] 四边含（含含语义）；
  // 零面积矩形恒 false；仅单矩形原语——树遍历拾取编排归上层（UI-ARB-8 封口）
fn ClampColor(v: Vec4) -> Vec4          // [Any]；RGBA [0,1] 钳位（写入侧原语，UiVisual/UiText 共用）
fn AssertValidAnchors(uiRect: UiRect)   // [Any]；DEBUG 断言面：anchorMin>anchorMax 即断言（工程错误口径）
```

### 2.3 错误码 UI 段（0x000E_xxxx，v1-evolving 子表增补通道）与占用核算

```
0x000E_0001 GraphicNotReady        // 布局引用的图形资源未 Ready（UI-2 上抛，非 Fatal）
0x000E_0002 StyleResourceMismatch  // 字体图集度量与引用不匹配：字形缺失/字号不支持（UI-2 判定上抛）
0x000E_0003 ElementNotFound        // 实体无 UI 组件即调用布局相关查询（UI-3 查询面）
段登记权威 = Core 详设 §2.2 分段登记表 + rules/engine_rules.yaml 新建 error_segments 节
（现无该节）——批处理 = UI-ARB-5 文档维护项（0x000B→0x000C→0x000D→0x000E 序），
引用不自行落账；通用错误（InvalidParam/NotFound/OutOfMemory）复用 Core 通用段 0x0001
```

**组件逐组占用核算表**（经 ECS Entity 列精确核算链，逐级可对账）：

| 级 | 核算项 | 值 |
|---|---|---|
| ① | UiLayoutResult 字段合计 | rect 16 + visible 1 + zOrder 2 + Guid 16 + color 16 + sliceInset 16 + metrics 8 = **75 B** |
| ② | Guid u64 align 8 → 紧凑排布对齐 | **≥80 B** |
| ③ | 典型全量元素 = UiNode 24 + UiRect 48 + UiVisual 48 + UiText 92 + UiInteractState 4 + UiLayoutResult ≥80 | **≈296 B** |
| ④ | 16KB chunk（16384 B）扣除 chunk 头与 ECS Entity 列（每实体句柄列开销）后有效组件区 ÷ 296 B，保守取整 | **≈54 元素/chunk**（非 59） |

> UiText 定长缓冲（FixedStr64）容量调整须回归本核算表（MAX 常量口径，同 Animation MAX_POSE_BONES 先例）；文本密集 archetype 有效率告警线 ≥85%（基线按 ≈296 B 核算口径，§6 联动）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：六组件为 POD 值语义，驻留 ECS chunk，所有权归 ECS Archetype 存储（chunk 存储宿主记账归 **Tag=ECS** 宿主口径，04 §1.1；本叶无自有长生命周期对象）；UiViewportRect 单例驻留 ECS 单例组件槽（同一宿主记账口径）；本叶自身**零自有状态**（纯类型 + 纯函数）。
- **生命周期**：类型定义编译期落位；组件实例生命周期 = ECS Archetype 管理（创建随实体、注销随 World 析构）；原语无状态，无生命周期面。
- **指针/引用约束**：组件内禁裸指针/引用/unique_ptr（ECS-R02，[AUTO] 扫描）；资源引用一律 Guid 值字段（ASSET-R01）；无任何堆分配（MEM-R01/MEM-R05，零分配面——**MemTag v1.2 Tag=UI 落定（UI-ARB-4 方案 C）在本叶零记账点**）。
- **禁止持有**：对组件存储 chunk 内部指针的任何跨同步点缓存（组件访问只经 ECS 读写集授权通道）；对 UiLayoutResult 的 UI 侧池/裸指针外泄形态（唯一权威载体 = 组件，UI-ARB-6 方案 A 口径）。

---

## 4. 关键时序流程

- **初始化**：本叶无独立初始化时序——类型定义编译期可用；组件/单例的全局注册（ECS-R06）由 UI-4 在 Init 期驱动（本叶仅提供类型标识与布局，注册调用面在 UI-4）；原语 [Any] 随时可调，无注册动作。
- **更新**：无每帧路径——原语被 UI-3 布局系统在 PreRender（S2 后）执行上下文内逐元素调用（求值编排时序见 UI-3 详设 §4）；原语调用频次 = 每元素 1 次 ResolveRect + 含 UiText 元素各 1 次 MeasureText。
- **异步**：无（纯函数，零异步面；资源异步路径归 UI-2/Asset）。
- **销毁**：无自有销毁面（组件随 World 析构，模块逆序析构段由 UI-4 编排；本叶零动作）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| anchorMin>anchorMax 非法输入 | DEBUG 断言拦截（AssertValidAnchors）；Release 态分量钳位求值 | 不崩溃；编辑方责任（写入侧），DEBUG 告警计数由调用方（UI-3）登记 |
| 颜色越界 | ClampColor 钳位 [0,1] | 值语义安全，无失败路径 |
| MeasureText 字形缺失（单字符） | DEBUG 断言 + 该字符零宽贡献 | 输出可用度量；StyleResourceMismatch 完整判定归 UI-2 |
| MeasureText 字号不支持 / AtlasMetrics 与引用不匹配 | 原语层 DEBUG 断言；完整判定（StyleResourceMismatch 0x000E_0002）与估算宽度兜底归 UI-2 判定面 + UI-3 编排 | 输出估算布局兜底；不做运行时光栅化兜底（上位详设 §1.2 边界） |
| HitTest 零面积矩形 | 恒 false（v1-frozen 边界语义） | 无失败路径 |
| 文本空串/超 FixedStr64 容量 | 空串 → advanceWidth=0；超容 = 写入侧截断责任（编辑方钳位），布局侧按缓冲实际内容度量 | 不崩溃；容量调整须回归 §2.3 核算表 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| ResolveRect | O(1)，<0.3µs/元素 | 加减乘常数次（上位详设 §6 预算分配的数据面） |
| MeasureText | O(字符数) 查表 | ≤0.1ms @256 文本元素（查表口径由编排层预算承载） |
| HitTest / ClampColor | O(1) | 纯算术 |
| chunk 占用 | 典型全量 ≈296 B → 16KB chunk **≈54 元素/chunk**（§2.3 核算链④） | ECS-R01；文本密集 archetype 隔离为设计约束（非缺陷） |
| 堆分配 | **0**（零分配面，MemTag v1.2 Tag=UI 落定在本叶零记账点） | MEM-R05 |

- **热点**：ResolveRect 求值内环、MeasureText 查表（被 UI-3 每帧全量调用）；
- **压测指标**（进回归基准）：锚点求值公式 golden 对账逐位一致（布局确定性上游保证）；1000 元素 × 5 层树求值链路总预算 ≤0.3ms 中 UI-1 原语占比 ≤70%（余为编排/写回开销，对账口径归 UI-3 §6）；chunk 占用随 FixedStr64 容量/文本密集度矩阵回归。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**；UiNode/UiRect/UiVisual/UiText 四组件字段清单由本叶登记，序列化执行 = Scene 经 ComponentSerializerHooks 遍历（ECS §7 契约），钩子登记动作归 UI-4（§1.2 不做项）；schemaId 沿用 Scene 0x0003；
- **UiLayoutResult / UiInteractState / UiViewportRect 不序列化**（每帧派生数据/运行时交互状态/运行时视口状态，非持久状态）；
- 组件字段内资源引用一律 Guid 文本（ASSET-R01）；字段演进 = Scene schema 小版本，废弃走迁移器（Scene 职责），本叶只更新登记清单。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 锚点求值公式 golden 对账（重合/分离锚点两态、pivot 各象限、offset 正负）；MeasureText golden（AtlasMetrics 已知字形宽表）；三档对齐产物 advanceWidth；HitTest 命中/未命中典型点；ClampColor 各通道钳位 |
| 边界 | HitTest 边界含含不含（点在边缘/角落四边各一）；零面积矩形恒 false；文本空串/64 字符满容；sliceInset 全 0 与四边不等；Null texGuid 纯色路径；Null Entity 全 API 安全；anchor 分量恰等（重合临界态）；chunk 占用核算对账（75 B→≥80 B→≈296 B→≈54 元素/chunk 逐级断言） |
| 异常 | anchorMin>anchorMax DEBUG 断言触发 + Release 钳位路径；MeasureText 字形缺失零宽贡献 + 字号不支持回退触发条件（编排层联动）；超容文本按实际内容度量 |
| 并发 | 三原语 [Any] 多线程并发调用无共享可变状态（TSAN + 纯函数无副作用断言）；POD 组件只读并发访问与 UI-3 授权写隔离（读写集校验用例，联动 UI-3 §8） |
| 性能 | ResolveRect <0.3µs p99；MeasureText O(字符数) 线性回归；chunk 占用随 FixedStr64 容量矩阵回归（核算表对账） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| U1-1 | MeasureText 原语级失败表达：v1-frozen 签名无 Result 包装下字形缺失语义（当前=DEBUG 断言+零宽贡献，完整判定归 UI-2）vs 翻案为 Result<f32> 包装 | A=维持 v1-frozen（编排层兜底闭环，签名零变更）；B=Result 包装（显式化，但触碰 v1-frozen 签名，须 ARB-D06） | UI-3 编排、ABI 稳定总表 | 倾向 A（B 涉 v1-frozen 翻案，不预设结论） |
| U1-2 | 非法锚点 Release 态语义：DEBUG 断言 + Release 钳位求值（当前）vs Release 返回错误码上抛 | A=钳位求值（工程错误口径，编辑方责任，零查询面污染）；B=错误码上抛（可观测性强，但 ResolveRect 签名翻案） | UI-3 编排、§5 表 | 倾向 A |
| — | **既有模块级工单引用（非本叶新增）**：UI-ARB-2（UiText 载体翻案 = 本叶 v1-frozen 布局变更，须 ARB-D06）；UI-ARB-7（容器布局族——方案 B 扩 UiNode 字段在本叶 v1-evolving 只增通道内）；UI-ARB-3（AtlasMetrics 形态登记）；UI-ARB-5（0x000E 段批处理回填——**边界仅限 0x000B~0x000E error_segments，P2-1 归属纠正 2026-11-29**） | — | — | 引用留档 |
