# 批次 3 叶子详设人工仲裁决议归档：W-A1 / W-A2 / EDGZ-W1（2026-11-29）

> 归档性质：**【已决议】**（2026-11-29 人工架构师输入决议，三单全部落定：1→方案 A、2→方案 A、3→方案 B）。
> 工单来源：批次 3（asset 11 叶 + editor 13 叶）叶子详设评审产生的 3 单编码前置仲裁工单。**本批决议后，批次 3 asset/editor 编码前置仲裁全部清零，24 叶可进入编码闸门。**
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档；决议涉及的设计文档回填由人或对应设计 Agent（module-designer）执行，orchestrator 专属的 pipeline_status.md 不在本归档修改范围。

## 一、工单标识总览

| # | 工单 ID | 源工单登记 | 模块/叶 | 决议 | 状态 |
|---|---|---|---|---|---|
| 1 | W-A1 | asset 叶子评审工单 W-1（docs/asset/facade_detailed_design.md §0 评审记录 W 批次行 L15 + 正文【W-1】标注处 L28/L55/L72-73/L115/L203/L209/L210） | AS-11 facade（asset） | 方案 A：SubmitRefDeltas = v1-frozen（以 split_L1 §4 为准） | 【已决议】 |
| 2 | W-A2 | asset 叶子评审工单 W-2（docs/asset/persistence_detailed_design.md §7 注记【W-2】L152 + §9 PS-6 行 L179） | AS-9 persistence（asset） | 方案 A：Core §7 增补 NotChunked 具名码 0x0005_0009 落定占用 | 【已决议】 |
| 3 | EDGZ-W1 | editor gizmo 叶子详设 §9 表格 L118（= ED-ARB-2 挂起项） | ED-E2 gizmo（editor） | 方案 B：IRendererServices 屏幕空间 GPU 拾取 | 【已决议】 |

## 二、W-A1 · SubmitRefDeltas ABI 档位冲突（asset 叶子评审工单 W-1）

### 2.1 工单原文（逐字转录）

**登记位置一：docs/asset/facade_detailed_design.md §0 评审记录，W 批次行（L15）：**

> | W 批次 | 签名级修订闭合（编码前） | W-1：§2.1 标题 RegisterResourceType/RegisterMigrator 改标 v1-evolving（与 ABI 表一致）+ SubmitRefDeltas 档位与 split_L1 §4 统一（= v1-frozen）+ §8 v1-frozen 签名计数 15→12 更正；W-3：§4 关停段 RAHI FlushIdle 标注"（Renderer 关停段步骤，本叶不直接调用，仅编排顺序引用）" |

**登记位置二：docs/asset/facade_detailed_design.md 正文【W-1】标注处（L28，§1.2）：**

> **对外 API 签名唯一定义点**（`asset.h`：Load/GetLoadState/GetFailure/SetPinned/Unload/LoadSync/Warmup/Retain/Release/QueryResidency/SubmitRefDeltas/EnableHotReload/QueryAssetStats/RegisterResourceType/RegisterMigrator——**v1-frozen 签名（12 项）逐字对齐详设 §2/split_L1 §4；QueryAssetStats/RegisterResourceType/RegisterMigrator = v1-evolving（§2.3/§2.1 标题注记）【W-1 修订】**）；

**登记位置三：docs/asset/facade_detailed_design.md §2.1 契约签名（L72-73）：**

> ```
> fn SubmitRefDeltas(span<RefDelta>)                       // [Game]；同步点 S1/S2 前批量提交（详设 §2.5）；
>                                                          //  档位 v1-frozen（split_L1 §4 口径——W-1 统一）
> ```

**登记位置四：docs/asset/facade_detailed_design.md §2.3 ABI 稳定标记（L115）：**

> - **ABI 稳定标记**（模块级 ABI 总表登记位；**【W-1 修订】SubmitRefDeltas 档位以 split_L1 §4 契约面归属总表为准 = v1-frozen——详设 §2.8 对应行的 v1-evolving 归属为登记偏差，登记父文档同步修订项**）：Guid/AssetHandle/LoadFlags/LoadState/FailureInfo/Load/Unload/SetPinned/**SubmitRefDeltas**/LRU 语义/热重载语义 = **v1-frozen**；Erased 族 + LoadChunked = v1-evolving 只增通道（工单包 ⑪~⑲，2026-11-29）；ResourceTypeDesc/Hook 结构、ResidencyStats/AssetStats 字段、RegisterResourceType/RegisterMigrator 签名 + 0x0005_0007/0008 失败码 = v1-evolving（随迁移器实现落地评估升档）；IO 线程池实现/LRU 内部结构/导入缓存/解码器选型 = internal。

### 2.2 冲突面（核对实证）

- **split_L1 §4 契约面归属总表**（docs/asset/split_L1.md L229）：SubmitRefDeltas 列于 v1-frozen 行——"AssetHandle/LoadState/FailureInfo/LoadFlags/Load/GetLoadState/GetFailure/LoadSync/Unload/SetPinned/Warmup/Retain/Release/QueryResidency/**SubmitRefDeltas**/EnableHotReload/LRU 语义/热重载语义 | **v1-frozen** | AS-11 `asset.h`（API 签名）+ AS-2（语义实现）"。
- **父详设 docs/asset_module_detailed_design.md §2.8 ABI 总表**（L175）：SubmitRefDeltas 列于 v1-evolving 行——"ResourceTypeDesc/Hook 结构、ResidencyStats/AssetStats 字段、**SubmitRefDeltas** | v1-evolving"。
- 两处权威源档位冲突 = 登记偏差，构成编码前置仲裁工单（SubmitRefDeltas 为 v1-frozen 签名计数口径的构成项，直接闸住 12 项 vs 15 项逐字比对闸门）。

### 2.3 决议（2026-11-29 人工输入：**方案 A**）

- **落定 SubmitRefDeltas = v1-frozen，以 split_L1 §4 契约面归属总表为准**；
- **父详设 docs/asset_module_detailed_design.md §2.8 对应行修正为 v1-frozen**（经本 ARB 通道修订留痕——回填归 module-designer）；
- **v1-frozen 签名计数以 12 项口径为准**（facade 叶 §1.2/§8 已按 W-1 修订为 12 项，维持有效；原"15 项"计数更正确认）；
- **方案 B（改回 v1-evolving、改判 split_L1 §4）否决**。

### 2.4 UE 对标注记

**无 UE 先例**——本单为 ABI 档位登记类决议（同一契约面在两份本仓权威文档间的档位归属冲突消解），不涉及 UE 架构对标面，不进入对标流程。

## 三、W-A2 · NotChunked 错误码缺位（asset 叶子评审工单 W-2）

### 3.1 工单原文（逐字转录）

**登记位置一：docs/asset/persistence_detailed_design.md §7 注记【W-2】（L152）：**

> - **NotChunked 编码映射注记（W-2，11 叶评审批处理闭合项）**：ResolveBlockTable 对非分块资产的具名失败（§5"非分块资产请求块表"行）经与 0x0005 段既有码逐一比对**无合适映射**——0001 NotFound 已被 `asset_errors.h` 定义为"Guid 未登记"专用（语义过载将污染 AS-3 LoadChunked 分流失败链）、0002~0006/0007/0008 语义均不适用；处置 = **登记 Core §7 错误码登记表增补申请：NotChunked 具名码，候选号 0x0005_0009 仅作申请记法、不实际占用新号**（编号分配权在 Core §7，增补经父详设 + ARB 通道落定后，本叶与 AS-11 `asset_errors.h` 镜像同步）；申请落定前上抛路径/分流语义不变（失败原因链文本以"非分块形态"区分于 Guid 未登记）。

**登记位置二：docs/asset/persistence_detailed_design.md §9 PS-6 行（L179）：**

> | PS-6 | **NotChunked 错误码增补申请（W-2 闭合项，登记权归 guardian/ARB）**：0x0005 段既有码无合适映射 | A=Core §7 增补 NotChunked 具名码（候选 0x0005_0009 仅申请记法、不占号——倾向）；B=复用 0001 NotFound + 原因链文本区分（否：语义过载污染 AS-3 分流失败链） | Core §7 错误码登记表、AS-11 `asset_errors.h` 镜像、AS-3 LoadChunked 分流断言 | 倾向 A；编号分配权在 Core §7，落定前上抛/分流语义不变 |

**登记位置三（§7 注记引用的 §5 失败行，L120）：**

> | 非分块资产请求块表 | 具名失败上抛（NotChunked 语义，AS-3 LoadChunked 分流；**编码映射见 §7 注记——0x0005 既有码无合适映射，已登记 Core §7 增补申请、不占新号【W-2 修订】**） | — |

### 3.2 权衡面

非分块资产请求块表（ResolveBlockTable）的具名失败在 0x0005 段既有码（0001~0008）中无合适映射：0001 NotFound 语义已被"Guid 未登记"专用，复用将语义过载污染 AS-3 LoadChunked 分流失败链；0002~0008 语义均不适用。

### 3.3 决议（2026-11-29 人工输入：**方案 A**）

- **Core §7 错误码登记表增补 NotChunked 具名码，编号按申请记法 0x0005_0009 落定占用**（编号分配权归 Core §7，本决议即分配落定）；
- **回填面（设计文档层面，归 module-designer）**：
  1. Core 详设 §7 错误码登记表增行（0x0005_0009 NotChunked）；
  2. asset 父详设错误码段同步；
  3. AS-9 persistence §7 注记刷新（由"申请记法、不占新号"改为"已落定占用"口径）；
  4. AS-11 asset_errors.h 镜像（设计文档层面）增补同码登记；
- **方案 B（复用 0001 NotFound + 原因链文本）否决**（语义过载污染 AS-3 LoadChunked 分流失败链）。

### 3.4 UE 对标注记

**无 UE 先例**——本单为错误码分配权类决议（本仓自有 0x0005 段编号登记体系内的具名码增补），不涉及 UE 架构对标面，不进入对标流程。

## 四、EDGZ-W1 · gizmo 拾取通道选型（editor gizmo 叶子详设 §9，= ED-ARB-2 挂起项）

### 4.1 工单原文（逐字转录）

**登记位置：docs/editor/ed_gizmo_detailed_design.md §9 待权衡候选方案清单（L118）：**

> | EDGZ-W1 | **拾取通道（=ED-ARB-2 挂起项，本叶核心权衡）** | A=Physics Raycast 直调（公共 API 直查世界，CPU 精确、依赖列+Physics）；B=IRendererServices 屏幕空间 GPU 拾取（读回成本、依赖列维持 Renderer） | 提交 guardian 收集归仲裁：两案均合法边零新增；本叶设计已双案兼容（拾取面签名占位），决议后回填依赖列与实现 |

**挂起口径佐证（同文件 L5 / L20 / L37）：**

> L5：**拾取通道待 ED-ARB-2 决议（挂起）：两案均为合法 DAG 边、均不新增边；决议前禁止双通道并存（防接缝漂移）**。
>
> L20：模块级：Renderer（IRendererServices）**或** Physics（Raycast 案）——**两案均不新增 DAG 边，依赖列按 ED-ARB-2 决议落定其一，精细设计期回填（当前挂起）**。
>
> L37：| （挂起回填）`fn Gizmo_Pick(screenX, screenY) -> PickResult` | 屏幕坐标 | 命中实体/操纵轴 | [Game]；**签名形态待 ED-ARB-2**：Raycast 案=Physics 公共 API 入参适配；GPU 案=IRendererServices 屏幕空间面适配；决议前本表为占位不冻结 |

### 4.2 候选对比摘要

| 候选 | 通道 | 依赖列影响 | 特点 |
|---|---|---|---|
| A | Physics Raycast 直调（Physics §2.3 公共 API，CPU 精确） | editor 依赖列 + Physics | 直查世界；依赖列扩一条模块级依赖 |
| B | IRendererServices 屏幕空间 GPU 拾取 | editor 依赖列维持 Renderer | 读回成本；零依赖列变更 |

两案均为合法 DAG 边、均零新增边（ED-ARB-2 对标口径）；分歧点 = 通道形态与 editor 依赖列归属。

### 4.3 决议（2026-11-29 人工输入：**方案 B**）

- **拾取通道 = IRendererServices 屏幕空间 GPU 拾取**；
- **editor 依赖列维持 Renderer、不新增 Physics 依赖边**；
- **本叶拾取面签名占位落定为 B 通道实现**（Gizmo_Pick 挂起回填解除：IRendererServices 屏幕空间面适配，签名冻结可执行）；
- **global_deps/engine_rules.yaml 边集零变更**（无需回填三处权威源 DAG 登记面）；
- 方案 A（Physics Raycast 直调）否决留档。

### 4.4 UE 对标注记

**参照存量对标记录 ED-ARB-2**（docs/arbitration_records/ED-ARB-2.md，2026-11-28 ue-arch-reference 对标放行归档，结论 ✅ 兼容无冲突）：UE 点击选中走 GPU Hit-Proxy 通道（Renderer 侧 `FHitProxyMap` + Slate `FSceneViewport` 鼠标回读），Gizmo 拖拽本体是 `FWidget` 的 CPU 射线求交，Physics LineTrace 仅作拖拽对齐/表面吸附辅助。本仓两候选均为合法依赖边，按 UE 口径放行；本决议在存量对标放行基础上由人工选定 B 通道（与 UE 以 Renderer 通道为主的口径同构），避免重复对标 UE。

## 五、执行链

| 环节 | 执行方 | 内容 |
|---|---|---|
| 回填清单预登记 | module-designer | ① asset 父详设 docs/asset_module_detailed_design.md §2.8 SubmitRefDeltas 行改标 v1-frozen（W-A1）；② Core 详设 §7 错误码登记表增补 0x0005_0009 NotChunked + asset 父详设错误码段同步 + AS-9 persistence §7 注记刷新（申请记法→落定占用口径）+ AS-11 asset_errors.h 镜像增补（W-A2）；③ editor gizmo 叶详设 EDGZ-W1 行/Gizmo_Pick 签名占位/依赖列回填为 B 通道落定口径（EDGZ-W1） |
| 复核位 | engine-architecture-guardian | 三处回填完成后轻量复核：W-A1 复核 §2.8 修订后 v1-frozen 集合一致性（12 项口径）；W-A2 复核 Core §7 编号登记与 asset_errors.h 镜像逐条对齐（零私增）；EDGZ-W1 复核依赖列维持 Renderer、Physics 依赖边零出现、engine_rules.yaml 边集零变更 |
| 时点 | — | 回填先于对应叶子编码闸门（本批决议即编码前置解除依据）；本归档不改任何设计文档、不改 pipeline_status.md |

## 六、批次收口注记

**本批决议（W-A1→A、W-A2→A、EDGZ-W1→B）后，批次 3 asset 11 叶 + editor 13 叶的编码前置仲裁全部清零，24 叶可进入编码闸门。** 本批为流水线最后 3 单待人工仲裁项。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| asset（AS-11 facade / AS-9 persistence）+ editor（ED-E2 gizmo） | 2026-11-29 | 人工架构师裁决批次 3 叶子详设 3 单编码前置仲裁工单全部权衡，批次 3 24 叶编码前置全部解除、可进入编码闸门；后续同类「ABI 档位双权威源冲突 / 0x0005 段错误码增补 / 拾取通道选型」权衡直接引用本归档对应决议复用，避免重复对标 UE、重复人工仲裁 | 人工输入（人工架构师，2026-11-29：1→A、2→A、3→B）；归档=knowledge-archiver（BATCH3-WA-EDGZ-20261129.md）；设计文档回填由人或对应设计 Agent（module-designer）执行，guardian 复核位在档 |
