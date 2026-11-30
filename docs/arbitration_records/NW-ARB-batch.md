# NW-ARB 批处理工单归档（NW-ARB-8 / NW-ARB-9 + 附带项，非裁决项）

> 归档性质：**批处理工单登记归档**（文档维护/跨文档契约登记项，**非裁决项**；NW-ARB-9 含**执行前置 = 人工一句话确认**的口径确认闸门）。network 顶层详设（docs/network_module_detailed_design.md，v1.1）经 engine-architecture-guardian R1 评审【通过】+ R2 修订复核【通过】后，§9 中的文档维护与契约登记批处理条目在本文件登记批处理范围与执行约束。
>
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。放行工单（NW-ARB-5/6/7）另见同目录 NW-ARB-release.md；待人工仲裁条目（NW-ARB-1/2/3/4）另见同目录 NW-ARB-1.md / NW-ARB-2.md / NW-ARB-3.md / NW-ARB-4.md。

## 一、工单来源与评审记录

| 项 | 内容 |
|---|---|
| 工单来源 | docs/network_module_detailed_design.md §9（NW-ARB-1~9 随评审提取） |
| 评审记录 | R1 评审【通过】（engine-architecture-guardian）；R2 修订复核【通过】（核销 P2-1~P2-4 + 建-1~建-4；P2-3 为本批 NW-ARB-9 口径改写前置，P2-4 登记为本批附带项） |
| 性质 | 文档维护/跨文档契约登记批处理项（非裁决项；NW-ARB-9 执行前置 = 人工一句话确认口径） |
| 归档日期 | 2026-11-28 |

## 二、批处理工单逐条登记（2 条，非裁决）

### NW-ARB-8 · 0x000F 错误码段批处理回填

| 项 | 内容 |
|---|---|
| 决策点 | Core §2.2 错误码分段登记表（分段权威位置；Core §7 为 schemaId 持久化格式登记表，与此无关）/ rules/engine_rules.yaml error_segments 的 0x000F（network）回填登记——文档维护项（同 AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5 性质），非裁决项 |
| 批处理范围 | **0x000B~0x000F 五段合并为同一批处理执行单**：Core §2.2 分段登记表**同批回填 0x000B（animation）/0x000C（input）/0x000D（audio）/0x000E（ui）/0x000F（network）**，按 **0x000B→0x000C→0x000D→0x000E→0x000F 序**登记 + rules/engine_rules.yaml **新建 error_segments 节**（现无该节，Input 已发现，非回填既有节）；**批处理范围与 0x000B~0x000E 合并执行单兼容**（0x000F 追加进同一执行单，序尾追加不破坏已登记顺序） |
| 约束 | 文档维护路径执行，无对标冲突；Core §2.2 回填由 Core/对应设计侧执行，本目录仅登记 |

### NW-ARB-9 · App→Network 边登记核实回填（R2/P2-3 口径改写）

| 项 | 内容 |
|---|---|
| 决策点 | App→Network 边登记核实回填——文档维护项，非裁决项；**执行前置 = 人工一句话确认**（人工执行令口径"App→Network 上行消费边已在 DAG"与三处权威源现状冲突，须人工先确认） |
| 确认路径 | 人工确认后**三处权威源同步回填 App→Network 边**：① 01 §3.1 边清单 App 行；② global_deps.md；③ engine_rules.yaml dag_edges；并**随同批执行 pipeline_status.md network 行勘误**（见附带项——Profiler 观测边漏记订正） |
| 撤回路径 | 口径撤回则本详设 §1.3 允许依赖**维持 [core]**（+Profiler 显式观测边）不变，App 消费面以未来新增边仲裁流程另行提请 |
| 时点约束 | 回填时点约束不变：**先于 Network 叶子编码**（DEP-R01 机读校验 [AUTO] 生效前）；R2/P2-3 口径勘误已闭环（确认前 §1.3 允许依赖表不列入 App，未自行改边） |
| 约束 | DEP-R01 未登记即违规——确认前任何 App→Network include 均为违规面；回填由对应设计侧执行，本目录仅登记 |

### 附带项（R2/P2-4，随文档维护批处理执行单执行）

| 项 | 内容 |
|---|---|
| pipeline_status.md Profiler 观测边漏记订正 | pipeline_status.md 模块清单 **network / profiler / navigation** 等行"依赖 [core…]"**漏记 Profiler 观测边**——**network 行应订正为 [core, profiler]**（navigation 等其余同构漏记行同批核查订正）；不在 network 详设文档内改，随文档维护批处理执行单执行；与 NW-ARB-9 确认路径同批执行 |

## 三、批处理汇总表

| 工单 | 决策点 | 性质 | 批处理范围（要点） |
|---|---|---|---|
| NW-ARB-8 | 0x000F 错误码段批处理回填 | ③ 文档维护项批处理 | 与 AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5 合并同一执行单：Core §2.2 同批回填 0x000B~0x000F 五段（0x000B→0x000C→0x000D→0x000E→0x000F 序）+ engine_rules.yaml 新建 error_segments 节 |
| NW-ARB-9 | App→Network 边登记核实回填 | ③ 文档维护项（含人工口径确认闸门） | **执行前置 = 人工一句话确认**；确认→01 §3.1 App 行 / global_deps / engine_rules.yaml 三处回填 + pipeline_status network 行勘误；撤回→详设 §1.3 维持 [core]；回填先于 Network 叶子编码 |
| 附带项 | pipeline_status Profiler 观测边漏记订正 | ③ 文档维护附带项 | network 行订正为 [core, profiler]；profiler/navigation 等同构漏记行同批核查订正 |

> 复用口径：后续收口 Agent 遇同类权衡（错误码段批处理回填合并执行单 / 跨模块边登记核实回填与人工口径确认闸门 / pipeline_status 观测边漏记订正路径）可直接引用本文件对应条目，避免重复对标 UE、重复人工仲裁。

## 四、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| network（含 core/engine_rules.yaml/01/global_deps/pipeline_status 回填登记） | 2026-11-28 | 详设 R1 通过 + R2 修订复核通过后，2 条批处理工单 + 1 附带项登记归档（NW-ARB-8/9 + P2-4，非裁决项；NW-ARB-9 执行前置 = 人工一句话确认） | engine-architecture-guardian 评审提取（2026-11-28）；批处理登记，非人工仲裁 |
