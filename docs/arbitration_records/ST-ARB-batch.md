# ST-ARB 批处理工单归档（ST-ARB-5 / ST-ARB-6 / ST-ARB-7，非裁决项）

> 归档性质：**批处理工单登记归档**（文档维护/跨文档契约登记/防自行实现登记项，**非裁决项**；ST-ARB-6 含**人工最终效力确认待办**口径闸门）。streaming 顶层详设（docs/streaming_module_detailed_design.md，v1.1）经 engine-architecture-guardian R1 评审【通过】（P2×4 + 建×3）+ R2 修订复核【通过】后，§9 中的文档维护与契约登记批处理条目在本文件登记批处理范围与执行约束。
>
> 流程降级记档：ue-arch-reference 代理不可用，对标由 guardian UE 参照判定承担（流程降级沿用批次先例）；本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。
>
> 待人工仲裁条目（ST-ARB-1/2/3/4/8）另见同目录 ST-ARB-1.md / ST-ARB-2.md / ST-ARB-3.md / ST-ARB-4.md / ST-ARB-8.md。

## 一、工单来源与评审记录

| 项 | 内容 |
|---|---|
| 工单来源 | docs/streaming_module_detailed_design.md §9（ST-ARB-1~8 随评审提取） |
| 评审记录 | R1 评审【通过】（engine-architecture-guardian，P2×4 + 建×3）；R2 修订复核【通过】（核销项零改动本批工单登记口径） |
| 性质 | 文档维护/跨文档契约登记/防自行实现登记批处理项（非裁决项；ST-ARB-6 含人工最终效力确认待办） |
| 归档日期 | 2026-11-28 |

## 二、批处理工单逐条登记（3 条，非裁决）

### ST-ARB-5 · 0x000B~0x0013 九段错误码批处理回填（含 pipeline_status streaming 行漏记订正附带项）

| 项 | 内容 |
|---|---|
| 决策点 | Core §2.2 错误码分段登记表（分段权威位置）/ rules/engine_rules.yaml error_segments 的 0x0013（streaming）回填登记——文档维护项（AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5/NW-ARB-8/PF-ARB-5/NV-ARB-6/LC-ARB-6 同构），非裁决项 |
| 批处理范围 | **0x000B~0x0013 九段合并为同一批处理执行单**：Core §2.2 分段登记表**同批回填 0x000B（animation）/0x000C（input）/0x000D（audio）/0x000E（ui）/0x000F（network）/0x0010（profiler）/0x0011（navigation）/0x0012（localization）/0x0013（streaming）**，按 **0x000B→…→0x0013 序**登记 + engine_rules.yaml **新建 error_segments 节**（动词统一"新建"）；**批处理范围与 0x000B~0x0012 合并执行单兼容**（0x0013 序尾追加不破坏已登记顺序）；**回填覆盖 Streaming 段子表 0001~0005 全集** |
| 附带项 | **pipeline_status streaming 行观测边漏记订正（P2-3/R2）**——[core, asset] → **[core, asset, profiler]**（与 01 §3.1 L1 基础服务组边清单 / global_deps.md / engine_rules.yaml dag_edges 三处权威源对齐；LC 批次同构先例），并入本工单同一执行单 |
| 约束 | 文档维护路径执行，无对标冲突；Core §2.2 回填由 Core/对应设计侧执行，本目录仅登记 |

### ST-ARB-6 · 装配路径最终效力确认（人工最终效力确认待办 + App 装配序回填）

| 项 | 内容 |
|---|---|
| 决策点 | 装配路径最终效力确认（G-ARB-20261128-1 工单① / API-R05 通道 3）——文档维护/确认项，非裁决项 |
| 口径闸门 | G-ARB-20261128-1 为对标放行·推荐结论留档（**非人工已决议**——引用前按 PF-ARB-lessons 教训②核对放行状态，详设全文按"推荐复用、最终效力待人工确认"口径引用，无默认采纳表述）；本项仅登记**人工最终确认待办**（NV-ARB-5 同构） |
| 批处理范围 | 人工最终确认后，App 装配序按确认结论回填（服务接口注入为主通道口径，对齐 G-ARB-20261128-1 工单①推荐方案 B；UE Level Streaming 运行时挂接对标兼容留档） |
| 约束 | 回填由 App/对应设计侧执行，本目录仅登记；与 ST-ARB-1 人工确认联动（边登记口径待同一人工输入链落定） |

### ST-ARB-7 · 职责扩展确认项（防自行实现登记）

| 项 | 内容 |
|---|---|
| 决策点 | 职责口径（01 §2"资源流式加载调度"）/ 人工约束 8——登记**不做**清单的扩权出口，非裁决项（NV-ARB-7 同构口径） |
| 登记清单 | 任何实现 = 职责扩权须人工确认，**禁止自行实现**：① LOD 决策；② 场景/区域分区策略；③ 后台线程磁盘格式优化（打包/压缩/块索引格式）；④ 网络流式（资源网络拉取/预取）；⑤ 运行时解常驻（Unpin 绕行面） |
| 约束 | 若未来需求出现，走职责边界修订仲裁（NV-ARB-7 同构口径）；本登记不构成任何一侧放行或否决 |

## 三、批处理汇总表

| 工单 | 决策点 | 性质 | 批处理范围（要点） |
|---|---|---|---|
| ST-ARB-5 | 0x0013 错误码段批处理回填 | ③ 文档维护项批处理 | 与 AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5/NW-ARB-8/PF-ARB-5/NV-ARB-6/LC-ARB-6 合并同一执行单：Core §2.2 同批回填 0x000B~0x0013 九段（序尾追加不破坏已登记顺序）+ engine_rules.yaml 新建 error_segments 节；覆盖 Streaming 段 0001~0005 全集；附带项 = pipeline_status streaming 行观测边订正 [core, asset]→[core, asset, profiler] |
| ST-ARB-6 | 装配路径最终效力确认 | ③ 文档维护/确认项（含人工最终效力确认待办） | G-ARB-20261128-1 工单①推荐结论（服务接口注入主通道）人工最终确认后 App 装配序回填；引用前核对放行状态（PF-ARB-lessons 教训②） |
| ST-ARB-7 | 职责扩展确认项（防自行实现登记） | ③ 登记/确认项 | LOD 决策/场景分区/磁盘格式优化/网络流式/Unpin 绕行面五项不做清单扩权出口登记，任何实现须人工确认扩权，禁止自行实现（NV-ARB-7 同构） |

> 复用口径：后续收口 Agent 遇同类权衡（错误码段批处理回填合并执行单序尾顺延 / 跨模块推荐结论人工效力确认闸门 / 职责扩展防自行实现登记扩权出口）可直接引用本文件对应条目，避免重复对标 UE、重复人工仲裁。

## 四、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| streaming（含 core/engine_rules.yaml/pipeline_status/app 回填登记） | 2026-11-28 | 详设 R1 通过（P2×4 + 建×3）+ R2 修订复核通过后，3 条批处理工单登记归档（ST-ARB-5/6/7，非裁决项；ST-ARB-5 含 pipeline_status streaming 行漏记订正附带项，ST-ARB-6 含人工最终效力确认待办，ST-ARB-7 含防自行实现五项登记） | engine-architecture-guardian 评审提取（2026-11-28）；ST-ARB-6 决议来源=待人工输入（最终效力确认）；批处理登记，非人工仲裁 |
