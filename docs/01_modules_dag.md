# 01 · 顶层模块划分与依赖 DAG

> 上位文档：[00 项目定位](00_overview.md)　下位文档：[02 分层职责](02_layers_contracts.md)
> 本文描述**模块级**划分与依赖方向；层与子系统的职责细粒度拆解见 02。

---

## 1. 五层结构总览（自下而上）

```
┌─────────────────────────────────────────────┐
│ L4 应用层  App          （各平台入口、打包壳）│
├─────────────────────────────────────────────┤
│ L3 编辑器层 Editor       （ImGui，可裁剪）   │
├─────────────────────────────────────────────┤
│ L2 场景层  Scene         （世界组织、序列化）│
│    + 领域模块 Physics / Audio / Network     │
├─────────────────────────────────────────────┤
│ L1 核心系统层 Core·Math·ECS·Asset·       │
│            Renderer·RAHI                    │
└─────────────────────────────────────────────┘
```

**约束**：上层可依赖下层，下层禁止依赖上层（DEP-R02）；同层模块之间的依赖必须逐条列在 §3 的 DAG 边清单中，未列出的同层依赖一律违规。

## 2. 模块清单

| 模块 | 层 | 目录 | 职责一句话 | 自研/外部 |
|---|---|---|---|---|
| **Core** | L1 | `src/core/` | 平台抽象、内存分配器、容器、日志、时间、任务系统(Job)、断言、序列化基类 | 自研 |
| **Math** | L1 | `src/math/`（header-only；公共头唯一落位 `include/math/`，产物布局机读契约见 `rules/leaf_graph.yaml` layout 节，2026-11-30 记档） | 向量/矩阵/四元数/AABB/视锥体/随机数；header-only 优先 | 自研 |
| **RAHI** | L1 | `src/rahi/` | 渲染硬件抽象：设备、命令缓冲、GPU 资源句柄、着色器接口，隔离 Vulkan | 自研 |
| **Renderer** | L1 | `src/renderer/` | 渲染前端：帧图(FrameGraph)、Pass、材质、相机、可见性剔除 | 自研 |
| **ECS** | L1 | `src/ecs/` | Archetype 稀疏集实体系统、查询、系统调度 | 自研 |
| **Asset** | L1 | `src/asset/` | 资源生命周期：GUID、异步加载、LRU 回收、常驻标记、导入器 | 自研(stb/tinygltf 内部) |
| **Scene** | L2 | `src/scene/` | 场景/关卡组织、Transform 层级、实体序列化、Prefab | 自研 |
| **Physics** | L2 | `src/physics/` | Jolt 封装：世界步进、刚体/碰撞体组件、Raycast/Cast API | 自研封装 + Jolt |
| **Animation** | L2 | `src/animation/` | 骨骼/关键帧动画采样与播放，输出姿态数据供上层消费（仅动画领域，不涉及渲染提交） | 自研 |
| **Audio** | L2 | `src/audio/` | 音频资源播放与混音输出（不反向依赖 scene/renderer，见 §5 规则 2） | 自研 |
| **UI** | L2 | `src/ui/` | UI 元素的 ECS 组件/布局数据模型与 Asset 资源消费（绘制呈现交由上层，不反向依赖 renderer） | 自研 |
| **Network** | L2 | `src/network/` | 网络传输与会话管理；到实体的映射必须经上层 App/Scene 适配层转发（见 §5 规则 1） | 自研 |
| **Navigation** | L2 | `src/navigation/` | 导航网格生成与寻路查询（不反向依赖 scene/renderer，见 §5 规则 2） | 自研 |
| **Input** | L1 | `src/input/` | 平台输入事件采集与抽象分发（设备层服务，仅依赖 Core） | 自研 |
| **Profiler** | L1 | `src/profiler/` | 低侵入性能观测（采样/计时/统计），不依赖任何业务模块（见 §5 规则 3） | 自研 |
| **Localization** | L1 | `src/localization/` | 本地化文本/资源检索与多语言切换（不反向依赖 scene/renderer，见 §5 规则 2） | 自研 |
| **Streaming** | L1 | `src/streaming/` | 资源流式加载调度，仅面向 Asset 流式加载，不介入渲染、动画播放逻辑（见 §5 规则 4） | 自研 |
| **Editor** | L3 | `src/editor/` | ImGui 编辑器：层级视图、Inspector、资产浏览器、控制台、场景编辑 | 自研 + ImGui |
| **App** | L4 | `src/app/` | 平台入口、主循环装配、引擎启动参数、打包清单 | 自研 |

> 注（历史口径，留档）：音频（Audio）模块在 M7 前为占位接口，规划在 L2，不进入当前 DAG（v1 原文，2026-11-28 前有效）。
> 注（2026-11-28）：Audio 已于 2026-11-28 正式入 DAG（App→Audio 边，见 §3.1），当前为 L2 正式领域模块，上条历史口径不再代表现状；§1 五层总览图的"（Audio 占位）"标注已同步修订。
> 注（2026-11-28）：上表新增 9 个一级顶层模块（animation/input/audio/ui/network/profiler/navigation/localization/streaming）系人工架构师输入登记；层级归属（Input/Profiler/Localization/Streaming 记 L1、Animation/Audio/UI/Network/Navigation 记 L2）为本次登记时的拟定，待 guardian/架构师确认。

## 3. 模块依赖 DAG（权威定义）

**记法**：`A → B` 表示 A 依赖 B（A 的代码可以 include B 的头文件；B 不得感知 A）。

### 3.1 边清单（DEP-R01 的权威数据，与 `rules/engine_rules.yaml` 同步）

> **维护源口径（v1.5 登记，2026-11-29 架构收口修订，与 engine_rules.yaml 头注、global_deps.md 头注三方一致）**：机读边集的唯一事实源 = **`rules/engine_rules.yaml` 的 `dag_edges`/`banned_edges`/`allowed_dirs`/`build_profiles`**（校验 Agent 唯一读取源）；本节与 `docs/global_deps.md` 为**文档镜像**，须与 YAML 同一提交内同步修改；M0 起校验 Agent 增加三方一致性对账（YAML ↔ 本节 ↔ global_deps），不一致 = 校验失败。首次集成验证的证据口径 = 校验 Agent 从**构建系统产物**（CMake 目标依赖/include 图）读取实际边并与 YAML 对账（08_roadmap M0）。

```
Math   → (无，仅标准库)
Core   → (无，仅标准库)
RAHI   → Core, Math
ECS    → Core, Math
Asset  → RAHI, Core, Math
Physics→ ECS, Asset, Core, Math
Scene  → ECS, Asset, Core, Math
Renderer→ RAHI, Asset, ECS, Core, Math
Animation→ Core, Math, Asset, ECS
Input  → Core
Audio  → Core, Asset
UI     → Core, Math, Asset, ECS
Network→ Core
Profiler→ Core
Navigation→ Core, Math, Asset
Localization→ Core, Asset
Streaming→ Core, Asset
Editor → Renderer, Physics, Scene, Animation, Input, Profiler, Asset, ECS, Core, Math
         （2026-11-28 新增 Animation/Input/Profiler 三边；人工原文 resource/render 两旧名
          已按既有权威命名映射改写为 asset/renderer，见行内注记）
App    → Editor, Renderer, Physics, Scene, Animation, Input, Audio, UI, Network, Profiler, Asset, ECS, RAHI, Core, Math
         （2026-11-29 增补 Network 边：App→Network 上行消费边，[AUTO]，依据 NW-ARB-9 确认登记
          2026-11-29，归档 NW-ARB-9.md；与 global_deps.md app 行、rules/engine_rules.yaml
          dag_edges 三处权威源同步回填）

# ---- 业务→Profiler 显式允许边 12 条（2026-11-28 登记，guardian 疑点4 判定=逐条登记，按拓扑层分组；
#      2026-11-28 S-6-ARB-2 落定方案 B（批次 2 叶子评审 UE 对标放行）：Scene→Profiler 边移除，
#      打点产生侧归 Scene transition 叶 S-4，13 条修订为 12 条）----
# L1（数据/表现层）：
RAHI        → Profiler
ECS         → Profiler
Asset       → Profiler
Renderer    → Profiler
# L2（领域层）：
Physics     → Profiler
Animation   → Profiler
Audio       → Profiler
UI          → Profiler
Network     → Profiler
Navigation  → Profiler
# L1（基础服务）：
Localization→ Profiler
Streaming   → Profiler
```

> 注（2026-11-28）：Editor 行人工原文为 `resource`/`render`，resource→asset、render→renderer 按既有权威命名映射（01_modules_dag 权威），2026-11-28。
> 注（2026-11-28）：业务→Profiler 12 条边为低侵入观测的显式允许边（editor/app 两行此前已含 Profiler，不在 12 条之列）；边清单因此显著膨胀，压缩为"→Profiler 模式边"的 pattern 化登记列为远期 ARB-D06 pattern 候选，此处留档。2026-11-28 S-6-ARB-2 落定方案 B：原 Scene→Profiler 显式边移除（Scene 打点产生侧归 transition 叶 S-4，S-6 零 Profiler 符号），见 scene/facade 叶详设 §2/§9。
> 注（2026-11-29）：App→Network 上行消费边系 NW-ARB-9 人工确认登记（R2/P2-3 曾勘误"已在 DAG"为未登记、⑮批次期间维持未登记经服务注入临时口径承接，历史口径留档于 network 详设 §1.3/§9），本次随人工确认一并三处权威源同步回填，[AUTO] 机读校验同步生效。

### 3.2 DAG 文字描述（无环证明要点）

依赖关系构成严格分层的偏序：

1. **基座**：`Math`、`Core` 不依赖任何模块，是全图的根；
2. **硬件隔离层**：`RAHI` 只依赖基座；它是唯一允许接触 Vulkan 原生 API 的模块（DEP-R04）；
3. **数据与并发**：`ECS` 只依赖基座，不含任何渲染/资源概念——组件是纯数据；
4. **资源与上传**：`Asset` 依赖 `RAHI` 仅限"GPU 资源句柄的创建/映射"（上传队列），不依赖 Renderer；
5. **领域层**：`Physics`、`Scene` 依赖 ECS + Asset，二者互不依赖（Scene 不认识 Jolt，Physics 不做序列化）；
6. **表现层**：`Renderer`/`Animation`/`UI` 同为 ECS+Asset 双消费模块——Renderer 取渲染数据与资源句柄，Animation 取骨骼组件数据与动画资源，UI 取 UI 组件数据与 UI 资源；（历史口径：v1 原句「`Renderer` 是唯一同时消费 ECS（取渲染数据）与 Asset（取资源句柄）的模块」，2026-11-28 因 Animation/UI 入 DAG 修订，原句留档）
7. **汇聚层**：`Editor`、`App` 位于全图顶端，可依赖一切下层，但 App→Editor 是唯一"应用依赖编辑器"的边（编辑器随包裁剪见 §4）；
8. **领域/基础服务增补（2026-11-28）**：`Animation/Audio/UI/Network/Navigation` 等领域模块与 `Input/Profiler/Localization/Streaming` 等基础服务模块仅依赖基座与 L1 数据模块（见 §3.1 边清单），互不依赖。

**无环证明**：将上述边按 {Core,Math} < {RAHI,ECS} < {Asset} < {Physics,Scene} < {Renderer} < {Animation,Audio,UI,Network,Profiler,Navigation,Localization,Streaming,Input} < {Editor,App} 拓扑分层，所有边均从高层指向低层或同层显式允许的边（Renderer→ECS/Asset/RAHI 均为跨层向下的合法边；2026-11-28 新增模块的全部边均指向基座/L1，无新同层边；2026-11-29 增补的 App→Network 边为 L4→L2 跨层向下合法边），不存在指回低层序号的边，故 DAG 无环。2026-11-28 增补的业务→Profiler 12 条边不构成环（S-6-ARB-2 方案 B 后由 13 条修订为 12 条，Scene→Profiler 边移除；无环论证不受影响——Profiler 仅依赖 Core（基座），无任何通往业务层的出边，指向 Profiler 的边在无环路径上必然终止，移除边只减少入边）。校验 Agent 每次构建后用 YAML 边表重新验证（DEP-R01 [AUTO]）。

## 4. 关键依赖决策说明

| 决策 | 内容 | 关联仲裁点 |
|---|---|---|
| `Asset → RAHI` | GPU 资源上传直接走 RAHI 上传队列，不经过 Renderer。代价：Asset 模块需要理解句柄生命周期；收益：Renderer 不参与加载路径，避免加载时序与渲染时序耦合 | ARB-D03 |
| `Physics → Asset` | 碰撞网格由 Physics 从 Asset 模块按 GUID 读取 CPU 侧数据；Jolt 类型不外泄 | — |
| `Scene ✗ Renderer` | 场景层不依赖渲染器。渲染数据由 Renderer 通过 ECS 查询自行提取（数据拉取而非场景推送） | ARB-D04 |
| `Editor ✗ RAHI` | 编辑器只通过 Renderer 的调试接口（拾取、线框、调试绘制）工作，不直接碰 RHI | — |
| `App → Editor` | 编辑器编译进运行时包但可用构建开关整体裁剪；裁剪后 App 不感知 Editor（通过注册接口解耦）。**v1.4 落定（2026-11-29 架构收口修订）**：构建开关 = `GE_WITH_EDITOR`（构建期常量，非 EngineConfig 运行时字段）；裁剪构建（OFF）本边**整体不存在**（App 不链接 editor 目标、EditorInit 注册入口不登记，校验 Agent 按 build_profiles 取边集）；运行时隐藏（EditorSetVisible(false)）不改边集——三配置口径见 editor_module_detailed_design.md §10 | ARB-D05 |

## 5. 禁止出现的依赖（反向边）

以下边**永远不合法**，出现即构建失败（进入机读清单 `banned_edges`）：

```
Core/Math → 任何模块
RAHI      → Renderer / ECS / Asset / Scene / Physics / Editor / App
ECS       → Renderer / RAHI / Asset / Scene / Physics / Editor / App
Asset     → Renderer / ECS / Scene / Physics / Editor / App
Scene     → Renderer / RAHI / Physics / Editor / App
Physics   → Renderer / RAHI / Scene / Editor / App
Renderer  → Scene / Physics / Editor / App
Editor    → (无禁止；位于顶层)
Network   → ECS / Scene
Audio / Navigation / Localization → Scene / Renderer
Profiler  → 一切业务模块
```

### 5.1 边界行为规则（2026-11-28 人工输入，逐字保留）

1. network 不允许直接依赖 ecs、scene；网络到实体的映射必须通过上层 App/Scene 的适配层转发（引擎不做内置网络快照/自动复制）
2. audio、navigation、localization 不能反向依赖 scene/renderer
3. profiler 是低侵入观测模块，所有模块可选依赖 profiler，profiler 不依赖任何业务模块
4. streaming 仅负责资源流式加载，不介入渲染、动画播放逻辑

> 注：规则 3 的"所有模块可选依赖 profiler"方向（业务→Profiler）已于 2026-11-28 按 guardian 疑点4 判定（逐条登记）登记进 §3.1 边清单（12 条显式允许边，按拓扑层分组；2026-11-28 S-6-ARB-2 落定方案 B 后 Scene→Profiler 边移除，由 13 条修订为 12 条），机读校验口径与边清单一致；规则 1/2/3 已随宪法 v1.3 正式编号为 DEP-R10/R11；规则 4 为行为边界，非纯边禁令。

## 6. 模块间通信的合法通道

模块 A、B 之间若无依赖边，只允许通过以下三种通道交互（API-R05）：

1. **数据拉取**：B 将数据写入 ECS 组件等共享存储，A 通过查询读取；
2. **事件总线**：Core 提供的单向事件发布/订阅（发布者不知订阅者）；
3. **服务接口注入**：App/装配层在启动时把 B 的抽象接口指针交给 A（A 只依赖接口头文件，不依赖 B 的实现模块）。
