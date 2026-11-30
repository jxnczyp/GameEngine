# PF-ARB 批处理工单归档（PF-ARB-4 / 5 / 6 / 7，非裁决项）

> 归档性质：**批处理工单登记归档**（文档维护/跨文档契约登记项，**非裁决项**，无人工仲裁）。profiler 顶层详设（docs/profiler_module_detailed_design.md，v1.2）经 engine-architecture-guardian R1 驳回 → R2 修订 → R2 复审驳回（P1-3/P2-6）→ R3 修订 → R3 复审【通过】后，§9 中的文档维护与契约登记批处理条目在本文件登记批处理范围与执行约束。
>
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。放行工单（PF-ARB-3/8）另见同目录 PF-ARB-release.md；待人工仲裁条目（PF-ARB-1/2/9）另见同目录 PF-ARB-1.md / PF-ARB-2.md / PF-ARB-9.md。

## 一、工单来源与评审记录

| 项 | 内容 |
|---|---|
| 工单来源 | docs/profiler_module_detailed_design.md §9（PF-ARB-1~9 随评审提取） |
| 评审记录 | R1 驳回（P1×2 + P2×5）→ R2 修订（逐条核销）→ R2 复审驳回（范围收窄，新发现 P1-3/P2-6）→ R3 修订 → R3 复审【通过】 |
| 性质 | 文档维护/契约登记批处理项（非裁决项；PF-ARB-7 为 pipeline 登记前置项载体，交 Core 侧下一版回填） |
| 归档日期 | 2026-11-28 |

## 二、批处理工单逐条登记（4 条，非裁决）

### PF-ARB-4 · App 详设装配序回填

| 项 | 内容 |
|---|---|
| 决策点 | App 详设 §4.1 装配序补 Profiler::Init 阶段位 + BeginFrameSample/EndFrameSample 帧界位（UI-ARB-3 同构先例，非裁决项、不自行落账） |
| 批处理范围 | App 详设装配序补 **Profiler::Init 阶段位（Core::Init 之后、各业务模块 Init 之前——RegisterZone 前置依赖）** + **BeginFrameSample/EndFrameSample 帧界位（Core BeginFrame 后 / Core EndFrame 前**——R2 P2-1 已在详设 §2.1/§2.7 落定签名与 v1-frozen 档位，App 侧调用点以 PROF_GUARDED 守卫形态落名，§4.1/§4.2） |
| 约束 | **时点约束：先于 Profiler 叶子编码** |

### PF-ARB-5 · 0x000B~0x0010 六段错误码合并执行单 + Input→Profiler 回填三处同步 + global_deps.md 偏差登记

| 项 | 内容 |
|---|---|
| 决策点 | Core §2.2 错误码分段登记表 / rules/engine_rules.yaml error_segments 批处理回填 + Input→Profiler 观测边三处同批登记（同 AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5/NW-ARB-8 性质，非裁决项） |
| 批处理范围 | ① **0x000B~0x0010 六段合并执行单**：Core §2.2 分段表同批回填 **0x000B（animation）/0x000C（input）/0x000D（audio）/0x000E（ui）/0x000F（network）/0x0010（profiler）**，按 0x000B→…→0x0010 序登记 + engine_rules.yaml error_segments 节（动词统一口径随 UI-ARB-5"新建"勘误）；② **R2 P2-5 批处理范围扩展**：01 §3.1 边清单 / global_deps.md / engine_rules.yaml dag_edges 三处同批增补 Input→Profiler 观测边行（IN-ARB-5 路线 A 已拍板，回填时点约束先于 Input 叶子编码），随批同步观测边计数演进注记（12 条 → 13 条；详设 §1.3/§3.1/§6 已按"12 条（回填后 13 条）"注记口径先行落档）；③ **随批附带偏差登记**：global_deps.md scene 行残留 profiler、版本头"13 条"陈旧计数（S-6-ARB-2 后权威=12 条、Scene 零 Profiler 符号；回填后含 Input 为 13 条），提请 guardian 复核修正，本设计不自行改文件 |
| 约束 | 文档维护路径执行，无对标冲突；Core §2.2 回填由 Core/对应设计侧执行，本目录仅登记 |

### PF-ARB-6 · 导出格式 schemaId 0x0005 登记

| 项 | 内容 |
|---|---|
| 决策点 | Core §7 schemaId 登记表（v1-evolving 登记面）增行登记 Profile 导出格式（非裁决项） |
| 批处理范围 | Core §7 登记表增行 **0x0005 = Profile 导出格式（BinaryV1）**；0x0004 Renderer 着色器缓存之后顺延，不触碰既有编号 |

### PF-ARB-7 · Core §1.1/§2.10 CPU 打点职责划界表述回填（pipeline 登记前置项载体）

| 项 | 内容 |
|---|---|
| 决策点 | Core §1.1 / Core §2.10 CPU 打点职责划界表述回填——**pipeline 登记前置项载体**，交 **Core 侧随下一版回填**（profiler 详设 §1.4 划界结论已落档，本设计不自行改 Core 文档） |
| 批处理范围 | ① Core §1.1 增补划界注记——"Zone 原语设施归 Core §2.10（业务→Core 边承载）；聚合/统计/导出/面板数据源/观测面管理归 Profiler；业务打点调用归属业务→Profiler 显式允许观测边（双通道并存，animation/input/ui 同批次口径）"；② Core §2.10 增补聚合面指引注记（Core 打点缓冲/换页为 Core 内部设施语义，与 Profiler 聚合面分属两层，勿混引）；③ **R2 P2-2 新增口径知会——Core §2.10 增补关断态注记：Profiler 打点面关断态为单原子读门控全宏展开，Core Zone 原语经该面零输入，Core 打点缓冲（崩溃报告打点尾部依赖）关断态为空段，崩溃报告消费侧按空段渲染（降级兜底，无缓冲回填/旁路喂入路径）** |

## 三、批处理汇总表

| 工单 | 决策点 | 性质 | 批处理范围（要点） |
|---|---|---|---|
| PF-ARB-4 | App 详设装配序回填 | ③ 文档维护项批处理 | Profiler::Init 阶段位（Core::Init 后/业务模块 Init 前）+ BeginFrameSample/EndFrameSample 帧界位；先于 Profiler 叶子编码 |
| PF-ARB-5 | 0x000B~0x0010 六段错误码合并执行单 + Input→Profiler 三处回填同步 + global_deps 偏差登记 | ③ 文档维护项批处理 | Core §2.2 同批回填 0x000B→…→0x0010 序 + yaml error_segments + 01 §3.1/global_deps/dag_edges 三处 Input→Profiler 边增补（计数 12→13 条）+ global_deps scene 行残留 profiler / 版本头"13 条"陈旧计数偏差登记（提请 guardian 复核修正） |
| PF-ARB-6 | 导出格式 schemaId 0x0005 登记 | ③ 文档维护项批处理 | Core §7 登记表增行 0x0005 = Profile 导出格式（BinaryV1），0x0004 之后顺延 |
| PF-ARB-7 | Core §1.1/§2.10 打点职责划界表述回填 | ③ 文档维护项批处理（pipeline 前置项载体，交 Core 侧下一版） | Core §1.1 划界注记 + Core §2.10 聚合面指引 + 关断态空段降级兜底口径知会③ |

> 复用口径：后续收口 Agent 遇同类权衡（装配序回填时点 / 错误码段合并执行单 / 观测边三处同批登记 / schemaId 登记顺延 / 职责划界表述回填交对应设计侧）可直接引用本文件对应条目，避免重复对标 UE、重复人工仲裁。

## 四、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| profiler（含 core/app 回填登记） | 2026-11-28 | 详设三次评审（R1 驳回→R2 复审驳回→R3 复审通过）后，4 条批处理工单登记归档（PF-ARB-4/5/6/7，非裁决项） | engine-architecture-guardian 评审提取（2026-11-28）；批处理登记，非人工仲裁 |
