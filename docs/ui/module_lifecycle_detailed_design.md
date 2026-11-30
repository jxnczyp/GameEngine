# UI 叶子详设：UI-4 模块生命周期与观测（module_lifecycle）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE2-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，module-implementer 编码闸门开放
> 叶子标记：【叶子，停止拆分】　预估业务 C++ ≈190 行（**≤500 达标，零豁免**）
> 上位文档：[ui_module_detailed_design.md](../ui_module_detailed_design.md) v1.2（R3 回填：UI-ARB-4 = 方案 C，MemTag=UI 落定）§1.3/§2.2/§2.5/§4.1/§4.4/§7/§8/§9 · 拆分：[split_L1.md](split_L1.md) §3 UI-4 行（模板参照：asset/registry_detailed_design.md）
> 宪法锚点：ECS-R05/R06/R03 · ECS §7 序列化契约 · THR-R01/R09 · MEM-R01/R05 · API-R03/R04 · DEP-R01/R02/R03/R07/R11 · 06 §3 CPU Zone 口径
> 依赖权威：[global_deps.md](../global_deps.md) v1.4 `ui: [core, math, asset, ecs, profiler]`（本叶实际使用子集 = Core + ECS + Profiler（Zone 登记观测边）+ 层内 UI-1/UI-2/UI-3；边集合规核对见 §1.3）

**硬红线逐叶合规登记（本叶）**：
- **硬红线 1**：ImGui 符号零引用（DEP-R07 `allowed_dirs` 不含 `src/ui`，[AUTO] 构建即败兜底）+ Editor 符号零引用（DAG 双向无边；装配点"Editor::Init 之前"**仅为时序注记，零 Editor 符号引用**）+ 窗口绑定/ImGui 平台后端符号零引用（ED-ARB-4 口径：绑定面归 Editor 自有体系，本叶零注册动作）。本叶合规登记行：**注册/合规核账面零上述符号；硬红线 1/2 逐叶禁令的机读扫描登记面落位于本叶（§2.4）**；
- **硬红线 2**：RenderView/Camera/FrameGraph/DeclareTexture/AddPass/Compile/BindMaterial 符号零引用 + **不登记渲染 Pass** + Scene/Renderer 符号零引用（banned_edges `{from: UI, to: [Scene, Renderer]}` 增补未落 rules——UI-ARB-3 批处理范围附带，**既有工单引用，非新增**；本叶合规登记行：**Scene 序列化钩子仅登记移交，Scene 遍历消费，零 Scene 符号调用**）。无边即禁显式全集（Scene/Renderer/Editor/Physics/Audio/Animation/Input/Network/Navigation/Streaming/Localization）符号零引用扫描登记面落位于本叶。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| guardian 叶子评审 | 评审通过 | 新模块第二批叶子评审（2026-11-29，归档 MODULE2-LEAF-RELEASE.md）：无硬违规，叶内工单分流闭环（放行+批处理已回填闭合），接口冻结，编码闸门开放 |
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

模块**唯一 Init/Shutdown 入口**与观测统计面：六组件 + 单例类型注册、布局系统注册转发（读写集声明接 UI-3）、Query 注册（布局查询 + 结果查询复用面）、序列化钩子登记（提供给 Scene）、Profiler Zone 登记、MemTag=UI 记账核账面、关停序列（停产帧全量 ReleaseGraphic 结算）、QueryUiStats 聚合、**合规扫描登记面**（硬红线 1/2 逐叶禁令的机读扫描落点）。

### 1.2 做什么 / 不做什么

- **做**：
  - Init（六组件 + UiViewportRect 单例全局注册 ECS-R06，重名/ID 冲突 = Result 失败 App 启动终止；转发 RegisterUiSystems——ECS-R05 读写集校验漏声明 = 启动失败；Query 注册 with UiRect / with UiLayoutResult；ComponentSerializerHooks **仅 UiNode/UiRect/UiVisual/UiText 四组件**登记——UiLayoutResult/UiInteractState/UiViewportRect 不序列化；LayoutMs/MeasureMs 两 Zone 登记；预算 <50ms；装配点默认 Core/Asset/ECS 之后、Editor::Init 之前——精确阶段位随 UI-ARB-3 批处理回填，不自行落账）；
  - 关停（THR-R09 段位：停产帧最后一次 RunSystems 后全部布局引用图形逐一 ReleaseGraphic——调 UI-2，Unpin + 引用结算，销毁权归 Asset evictor；组件注销随 World 析构；无 GPU 资源无 Job 依赖——硬红线 2 零 GPU 面）；
  - QueryUiStats/UiStats 聚合（[Any] 只读，性能面板数据源，visibleCount 供上层适配对账消费侧展开量）；
  - MemTag=UI 核账面（split_L1 §2 落位段执行点：稳态堆分配 0/帧审计 + 唯一 Arena 分配点（UI-3）Tag=UI 记账对账 + Zone 仅 2 处审计）；
  - **合规扫描登记面**：硬红线 1（ImGui/Editor/窗口绑定符号零引用）+ 硬红线 2（RenderView/Camera/FrameGraph/Pass 面 + banned_edges {UI→[Scene,Renderer]} + 无边即禁显式全集）+ LoadSync 零调用点 + 组件裸指针（ECS-R02）+ 直接 new/delete（MEM-R01）+ Core Event ABI 零触碰 + 平台条件编译零出现（DEP-R03）+ MemTag 仅 Tag=UI（v1.2 枚举合规）+ v1 零事件发布面确认。
- **不做**：每帧任何动作（帧内逻辑全部在 UI-3）；布局/资源/原语业务实现；组件序列化格式定义（字段清单登记归本叶、schemaId 沿用 Scene 0x0003，格式归 Scene；迁移器归 Scene，本叶只更新钩子）；错误码段批处理执行（UI-ARB-5 文档维护项，非本层产出）；资源形态登记落账（UI-ARB-3）；窗口绑定/ImGui 后端注册。

### 1.3 允许依赖

- **层内**：UI-3（系统注册转发/关停等待）、UI-2（关停期 ReleaseGraphic）、UI-1（组件与单例类型注册）；
- **模块级**：Core（Result/EventBus/FrameArena 约定）、ECS（R06 注册/序列化钩子契约）、Profiler（Zone 登记观测边）——均落 `ui: [...]` 允许集合，**边集合规核对：无缺边、无冲突**；
- **说明**：Math/Asset 在模块允许集合内但本叶零使用点（Asset 结算经 UI-2 接缝——零使用登记，非禁止冲突）。

### 1.4 禁止依赖 / 禁止调用清单

- 帧内业务逻辑（一切布局求值/原语/资源结算实现符号——本叶无每帧路径）；
- **Editor 一切符号（装配点注记非依赖，硬红线 1）**；Scene 一切符号（序列化钩子仅登记移交，ECS §7 契约——schemaId 引用为文档级常量非符号依赖）；窗口绑定/ImGui 后端注册；
- Asset 直接结算（经 UI-2 接缝）；Math 求值符号；事件发布实现（v1 零发布面，UI-ARB-8）；
- 堆分配面（**本叶零分配设计，Tag=UI 仅核账不产生分配点**——MEM-R01/MEM-R05）；
- **ImGui 一切符号（硬红线 1，[AUTO] 构建即败兜底）**；RenderView/Camera/FrameGraph/Pass 声明面一切符号（硬红线 2）。

---

## 2. 对外公开 API 契约

> 签名记法：伪签名（意图级，非实现，零代码）。线程标注逐 API（THR-R01）：生命周期 API 全部 [Game]（App 装配序显式 Init，与 Input/Audio §1.3 同口径）；QueryUiStats [Any]（只读 POD 值拷贝，无共享可变状态）。
> ABI 档位：Init/Shutdown/RegisterUiSystems 签名 = **v1-frozen**（上位详设 §2.6 总表）；UiConfig 字段 = **v1-evolving**（只增）；合规登记表/核账面 = internal（证据面，非运行时契约）。
> 失败表达统一口径：可失败 API 一律 `Result<T>`——错误码经 Result.code 携带，失败上下文经 MakeErr 走 Log（API-R04 错误不静默）；Err 为状态上报，模块不自裁（Input/Audio §5 口径同构）；QueryUiStats 无失败路径。

### 2.1 模块生命周期（模块门面候选——门面归属权衡 = §9 U4-1）

```
fn Init(config: UiConfig) -> Result<void>
  // [Game]；五登记项（§4.1 展开）；失败 = Result 错误码（组件重名/ID 冲突/读写集不完整/
  //  Zone 登记冲突——工程错误口径，App 终止，ECS §5）；预算 <50ms（无资源加载、无 GPU 依赖）
fn Shutdown() -> void
  // [Game]；THR-R09 段位（§4.4 关停序列）
fn RegisterUiSystems() -> Result<void>
  // [Game]（初始化期）；布局 System 登记（ECS-R06）——转发 UI-3 DescribeLayoutReadWriteSet
  //  + RegisterLayoutSystem（order 1000..1999 区间约定）；读写集漏声明 = 启动失败（ECS-R05）
fn QueryUiStats() -> UiStats
  // [Any]；聚合 UI-3 ReadLayoutStats + UI-2 ReadGraphicCounters（graphicNotReadyCount 对齐）；
  // 性能面板数据源；visibleCount 供上层适配对账消费侧展开量

type UiConfig {                      // 字段 v1-evolving（只增）
  maxUiDepth: u32 = 32               // 树深度上限（超限子树跳过 + 告警计数，UI-3 §5）
  layoutQueryId 预留位                // 布局查询注册（Init 内 RegisterQuery，非外部配置）
}
```

### 2.2 合规核账登记面（证据面，internal——非运行时 API，登记形态权衡 = §9 U4-2）

```
登记表：MemTag=UI 核账（稳态堆分配 0/帧审计 + UI-3 Arena 唯一分配点对账 + Zone 仅 2 处审计）
      + 硬红线 1/2 双扫描登记（ImGui+Editor 双向、RenderView 面 + banned_edges 机读
        {from: UI, to: [Scene, Renderer]} + 无边即禁显式全集）
      + LoadSync 零调用点 + 组件裸指针零命中 + 直接 new/delete 零命中
      + Core Event ABI 零触碰（v1 零发布面审计）+ 平台条件编译零出现（DEP-R03）
      + MemTag 记账仅 Tag=UI（UI-ARB-4 方案 C 落定，v1.2 枚举合规扫描）
```

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：本叶自有状态 = UiStats 聚合缓存（值语义）+ 合规核账登记表（文档/机读证据面）——**无运行时长生命周期自有对象**；六组件 + UiViewportRect 单例所有权归 ECS Archetype 存储（注册后宿主记账 Tag=ECS 口径）；资源句柄结算面归 UI-2（本叶关停仅编排调用）。
- **生命周期**：模块生命周期 = App 装配序 Init（Core/Asset/ECS 之后、Editor::Init 之前——精确阶段位随 UI-ARB-3 批处理回填）→ 与主循环全程绑定 → 停产帧关停（THR-R09）；静态装配路径（同 Input/Audio §1.3 口径）；关停后组件注销随 World 析构（模块逆序析构段）。
- **指针/引用约束**：序列化钩子登记仅移交 Hook 值（ECS §7 契约，Scene 遍历消费——本叶不持 Scene 侧回执）；QueryUiStats 返回值拷贝（零共享可变态）；禁堆分配（零分配面，Tag=UI 核账面零记账点）。

---

## 4. 关键时序流程

### 4.1 初始化（App 装配层驱动，[Game]，预算 <50ms）

```
App（装配）→ UI::Init(UiConfig{ maxUiDepth=32, … })
  ├─ ① ECS 组件类型注册：UiNode/UiRect/UiVisual/UiText/UiInteractState/UiLayoutResult
  │     + UiViewportRect 单例（ECS-R06 全局注册，重名/ID 冲突 → Result 失败 = App 启动终止，
  │     ECS §5 工程错误口径）——类型标识来自 UI-1，注册调用面在本叶
  ├─ ② RegisterUiSystems()：转发 UI-3 Describe/Register（读写集声明含
  │     GetSingletonRead(UiViewportRect) [Any]，ECS-R05 校验漏声明 = 启动失败；order 1000..1999）
  ├─ ③ Query 注册：布局查询（with UiRect）+ 结果查询（with UiLayoutResult，供消费方复用）
  ├─ ④ 序列化钩子登记：UiNode/UiRect/UiVisual/UiText 四组件 ComponentSerializerHooks
  │     （提供给 Scene，Scene 遍历序列化，ECS §7 契约；UiLayoutResult/UiInteractState/
  │     UiViewportRect 不登记——派生/运行时状态，§7）
  ├─ ⑤ Profiler Zone 登记：LayoutMs/MeasureMs 两 Zone（低侵入打点；设施经 UI→Core 边、
  │     调用归属 UI→Profiler 显式允许观测边——01 §3.1 已登记，无需回填工单）
  └─ 返回 Result<void>
装配点默认表述：Core/Asset/ECS 之后、Editor::Init 之前（时序注记，零 Editor 符号依赖）；
  App 详设装配序精确阶段位随 App 装配序回填（文档维护项，随 UI-ARB-3 一并提请——
  Input IN-ARB-10 / Audio AU-ARB-2 先例同构）
```

### 4.2 每帧更新

**本叶零每帧动作**（帧内逻辑全部在 UI-3）；QueryUiStats 为消费方按需拉取（[Any]，非帧内固定路径）。

### 4.3 异步路径

本叶零异步面（资源异步 = UI-2/Asset；布局并行 = UI-ARB-1 未落定不预设）。

### 4.4 关停（THR-R09 段位）

```
停产帧 → 最后一次 RunSystems 完成（UI-3 终局布局）
  → 全部布局引用图形逐一 ReleaseGraphic（调 UI-2：Unpin + 引用结算，资源销毁权归
    Asset evictor——Animation §4.4 同口径）→ UI-2 ReconcilePinnedLedger 终局对账
  → 组件注销随 World 析构（模块逆序析构段）
  → 无自有帧尾安全队列依赖（无 GPU 资源——硬红线 2：顶点上传归消费方）、无 Job 依赖
     （UI-ARB-1 若落定并行：取消/等待布局 Job 有界超时，THR-R08，随裁决并入本段）
```

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Init 组件注册冲突（重名/ID 冲突/哈希碰撞） | Result 失败 = App 启动终止（ECS §5 工程错误口径） | 不静默放行；重命名组件名即解决 |
| 读写集校验失败（漏声明，含视口写入方漏声明 UiViewportRect） | 启动失败同上（ECS-R05） | 工程错误不静默 |
| Zone 登记冲突（重名/超低侵入侵入性上限） | Result 失败（Init 链内）；Zone 全局仅 2 处审计兜底 | 不静默；登记名即解决 |
| 关停期某 ReleaseGraphic 失败（资源态异常） | 继续逐一结算其余引用 + 终局 ReconcilePinnedLedger 兜底 + DEBUG 告警计数 | 不崩溃；漏项由 UI-2 对账面兜底（Retain/Release 守恒） |
| QueryUiStats 在 Shutdown 后调用 | 返回零值 Stats（关停后安全态） | 不崩溃；消费方按零值对账 |
| 合规扫描命中（任一登记项非零） | 启动期报告失败上下文（构建期 [AUTO] 项直接构建失败；文档级项进评审记录） | 不静默放行；修复源 = 对应叶修正，不在本叶降级 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Init 全程 | <50ms | 无资源加载、无 GPU 依赖（五登记项均为注册动作，O(登记项)） |
| Shutdown 全程 | 有界（引用集线性 + 终局对账 O(引用数)） | THR-R09 段位；无 GPU/Job 等待 |
| QueryUiStats | O(1) 聚合读（聚合面为常量字段数） | [Any] 值拷贝 |
| 堆分配 | **0**（零分配面；Tag=UI 仅核账，本叶零记账点） | MEM-R01/R05 |
| 打点开销 | 0/帧（本叶零每帧路径；Zone 调用开销归 UI-3 §6 预算） | — |

- **热点**：无（生命周期面非热路径）；
- **压测指标**：Init/Shutdown 计时进模块回归（<50ms/有界）；重复 Init/Shutdown 幂等回归；MemTag=UI 速率表长跑零增长（30 分钟，联动 UI-3 §6 长跑项）。

---

## 7. 序列化/持久化规则

- UI **无自有持久化格式**；UI 资源格式、导入器、迁移器全部归 Asset（UI-ARB-3 登记工单引用，不自行落账）；
- 本叶登记 ComponentSerializerHooks：**仅 UiNode/UiRect/UiVisual/UiText 四组件**（字段清单由 UI-1 登记权威承载；schemaId 沿用 Scene 0x0003）；
- **UiLayoutResult / UiInteractState / UiViewportRect 不序列化**（每帧派生数据/运行时交互状态/运行时视口状态，非持久状态——三派生组件不序列化登记落位于本叶）；
- 组件字段演进规则：新增字段 = Scene schema 小版本；废弃走迁移器（Scene 职责），本叶只更新钩子登记（同 Renderer/Animation §7 口径）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Init 五登记项逐项完成断言（组件/系统/Query/钩子/Zone）；RegisterUiSystems 转发读写集与 UI-3 Describe 面逐字一致；QueryUiStats 聚合与 UI-3/UI-2 数据源对账；Shutdown 全量 ReleaseGraphic + 终局对账零漏项 |
| 边界 | 零实体/零引用关停（空集路径）；UiConfig maxUiDepth 边界值传递链；重复 QueryUiStats 幂等；Init 预算 <50ms 计时 |
| 异常 | 组件注册重名/ID 冲突启动失败路径；读写集漏声明启动失败路径（含视口写入方漏声明 UiViewportRect 用例）；Zone 重名冲突；关停期 ReleaseGraphic 失败续结算 + 兜底对账；Shutdown 后 QueryUiStats 零值安全 |
| 并发 | [Any] QueryUiStats 与 [Game] 布局写并发无数据竞争（值拷贝 + TSAN）；Init/Shutdown 仅 [Game] 单线程收敛断言（THR-R01） |
| 性能 | Init <50ms / Shutdown 有界回归；重复 Init/Shutdown 幂等；MemTag=UI 速率表长跑零增长 |
| 合规 | **硬红线 1 扫描**：ImGui 符号零引用（DEP-R07 符号扫描，src/ui 白名单外报警）+ Editor 符号零引用（双向无边核对）+ 窗口绑定/ImGui 后端符号零引用（ED-ARB-4 口径）；**硬红线 2 扫描**：RenderView/Camera/FrameGraph/Declare/AddPass/Compile/BindMaterial 符号零引用 + Scene/Renderer 符号零引用（banned_edges {from: UI, to: [Scene, Renderer]} 机读核对——增补落 rules 随 UI-ARB-3 批处理）；**无边即禁显式全集 = Scene/Renderer/Editor/Physics/Audio/Animation/Input/Network/Navigation/Streaming/Localization 符号零引用**（Input 无边专项核对——交互状态仅经组件通道）；LoadSync 零调用点（ASSET-R02 机读核对）；组件裸指针扫描（ECS-R02）；直接 new/delete 零引用（MEM-R01）；Core Event ABI 零触碰（v1 零发布面审计）；Zone 仅 2 处（低侵入审计，调用归属 UI→Profiler 观测边）；平台条件编译零出现（DEP-R03 ifdef 扫描，src/ui/ 白名单外报警）；MemTag 记账仅 Tag=UI（UI-ARB-4 方案 C 落定，v1.2 枚举合规扫描）；三派生组件（UiLayoutResult/UiInteractState/UiViewportRect）零序列化钩子登记核对 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| U4-1 | 模块公共 API 定义点归属：唯一门面叶（Ensure/Release/QueryUiStats/Init/Shutdown 签名集中本叶导出，各叶为内部实现——Asset AS-11 先例同构）vs 各叶自有头直接导出 | A=唯一门面（消费方单一 include 面，ABI 总表单点维护）；B=各叶导出（注册面/接缝面就近，但消费方面分散、ABI 评审面碎片化） | App 上行消费边、§2.6 ABI 总表、UI-2 §2.1 门面转发口径 | 倾向 A（先例同构；A/B 均不触冻结面，纯结构权衡） |
| U4-2 | 合规扫描登记形态：文档级登记表（当前 §2.2）vs engine_rules.yaml 新增 per-leaf 扫描节（机读面扩权） | A=文档级登记表（证据面零触碰 rules 冻结面）；B=rules 机读增补（[AUTO] 强度升格，须随既有批处理通道一并仲裁，不自行回填） | §8 合规用例、rules/engine_rules.yaml、UI-ARB-3 banned_edges 增补批处理 | 倾向 A（B 涉 rules 面增补，随批处理通道提请，不预设结论） |
| — | **既有模块级工单引用（非本叶新增）**：UI-ARB-3（UI 资源形态登记 + App 详设装配位回填 + banned_edges 增补批处理；登记时点约束 = 先于叶子编码）；UI-ARB-5（0x000E 段 Core §2.2 + engine_rules.yaml **新建 error_segments 节**批处理，动词统一口径）；UI-ARB-8（零事件面复核——方案 A 倾向）；上位详设 §9 批处理登记①（Renderer 提取系统 PreRender order ≥2000 区间预留，Renderer 侧回填） | — | — | 引用留档 |
