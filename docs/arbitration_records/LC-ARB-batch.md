# LC-ARB 批处理工单归档（LC-ARB-6 / LC-ARB-7 / LC-ARB-9，非裁决项）

> 归档性质：**批处理工单登记归档**（文档维护/跨文档契约登记项，**非裁决项**；LC-ARB-9 含**人工最终效力确认待办**口径闸门）。localization 顶层详设（docs/localization_module_detailed_design.md，v1.1）经 engine-architecture-guardian R1 通过（P2×5+建×2）→ R2 修订 → R2 复核驳回（仅 LC-ARB-5 一处）→ R2b 点位修订 → R2b 点位复核【通过】后，§9 中的文档维护与契约登记批处理条目在本文件登记批处理范围与执行约束。
>
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。放行工单（LC-ARB-5/8）另见同目录 LC-ARB-release.md；待人工仲裁条目（LC-ARB-1/2/3/4）另见同目录 LC-ARB-1.md / LC-ARB-2.md / LC-ARB-3.md / LC-ARB-4.md。

## 一、工单来源与评审记录

| 项 | 内容 |
|---|---|
| 工单来源 | docs/localization_module_detailed_design.md §9（LC-ARB-1~9 随评审提取） |
| 评审记录 | R1 通过（P2×5 + 建议×2）；R2 核销（P2-1~P2-5 + 建-1~建-2；其中 P2-5 批处理附带项登记 = 本批 LC-ARB-6 附带项口径前置；建-2 LocTableData CPU-only 形态落档 = 本批 LC-ARB-7 口径前置）；R2b 点位复核通过（LC-ARB-6/7/9 批处理范围零改动） |
| 性质 | 文档维护/跨文档契约登记批处理项（非裁决项；LC-ARB-9 含人工最终效力确认待办） |
| 归档日期 | 2026-11-28 |

## 二、批处理工单逐条登记（3 条，非裁决）

### LC-ARB-6 · 0x0012 错误码段批处理回填（含附带项：pipeline_status localization 行补记）

| 项 | 内容 |
|---|---|
| 决策点 | Core §2.2 错误码分段登记表（分段权威位置）/ rules/engine_rules.yaml error_segments 的 0x0012（localization）回填登记——文档维护项（AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5/NW-ARB-8/PF-ARB-5/NV-ARB-6 同构），非裁决项 |
| 批处理范围 | **0x000B~0x0012 八段合并为同一批处理执行单**：Core §2.2 分段登记表**同批回填 0x000B（animation）/0x000C（input）/0x000D（audio）/0x000E（ui）/0x000F（network）/0x0010（profiler）/0x0011（navigation）/0x0012（localization）**，按 **0x000B→…→0x0012 序**登记 + engine_rules.yaml **新建 error_segments 节**（动词统一"新建"——UI-ARB-5 勘误口径）；**批处理范围与 0x000B~0x0011 合并执行单兼容**（0x0012 序尾追加不破坏已登记顺序） |
| 覆盖集 | 回填覆盖 Localization 段子表 0001~0008 全集（详设 §2.6） |
| 附带项（R2 登记，P2-5） | **pipeline_status.md 模块清单 localization 行补记 Profiler 观测边**（依赖 [core, asset] → [core, asset, profiler]）——NW-ARB 批处理"模块清单 Profiler 观测边漏记"同构勘误口径；**pipeline_status 头注禁改，随本工单同批执行单落账，不在 localization 详设文档改** |
| 约束 | 文档维护路径执行，无对标冲突；Core §2.2 / yaml 回填由 Core/对应设计侧执行，本目录仅登记 |

### LC-ARB-7 · LocTableData 资源形态 + .kloc 子格式登记回填（双登记口径）

| 项 | 内容 |
|---|---|
| 决策点 | Asset 详设 §2.2 资源形态登记表 + Asset 详设 §7 子格式登记表（v1-evolving）/ Core §7 迁移器规则——双登记回填（对齐 AU-ARB-3 "形态+子格式双登记"口径），文档维护项，非裁决项；随 Asset 下一版批处理回填 |
| 批处理范围 | **① Asset §2.2 资源形态登记**——新增 LocTableData 资源类型/形态行 + RegisterResourceType 面；**LocTableData 登记 = CPU-only 序列化数据块资源形态**（无 gpuAssembler/无显存份额面——本模块无 RAHI 边，纯 CPU 数据不入显存账本，详设 §3.1/§7；同型先例 = Asset §2.2 资源形态约定「Level/Prefab → 序列化数据块」行，引用已核对；建-2 落档）；**② Asset §7 子格式登记表增行 .kloc**（本地化表 blob：版本头 + 语言 tag + 键集 + UTF-8 文本块 + 键哈希索引段 + 可选资源变体映射段）——**编号 = 下一可用顺延号，具体编号以 Asset §7 批处理落账分配为准**；**③ 迁移器归属随 Asset 面**（A-ARB-5 方案 B 先例——统一迁移器规则，Core §7 零改动） |
| 撞号收口注记 | **编号按撞号收口规则落账顺延、不预设**：子格式编号分配权 = Asset §7 批处理落账时点，登记序在先者优先——Audio AU-ARB-3 主张 0x0002_0005 在先、navigation .knav 已顺延勘误，**本模块 .kloc 再顺延取下一可用号**；顺延继承机制保证冲突不阻塞登记；**本工单不勘误 audio/navigation 侧主张、不进人工仲裁、不构成对在先主张方的裁决**——具体编号以 Asset §7 落账时点定序（NV-ARB-8 撞号收口规则先例同构） |
| 约束 | 回填由 Asset/对应设计侧执行，本目录仅登记；本文档不预设具体编号 |

### LC-ARB-9 · 装配路径最终效力确认（人工最终效力确认待办 + App 装配序回填）

| 项 | 内容 |
|---|---|
| 决策点 | 装配路径最终效力确认（G-ARB-20261128-1 工单① / API-R05 通道 3）——文档维护/确认项，非裁决项 |
| 口径闸门 | G-ARB-20261128-1 为对标放行·推荐结论留档（**非人工已决议**——引用前按 PF-ARB-lessons 教训②核对放行状态，详设全文按"推荐复用、最终效力待人工确认"口径引用，无默认采纳表述）；本项仅登记**人工最终确认待办** |
| 批处理范围 | 人工最终确认后，App 装配序按确认结论回填（服务接口注入为主通道口径，对齐 G-ARB-20261128-1 工单①推荐方案 B + C 懒挂接声明补充；UE Localization 惰性初始化对标兼容留档） |
| 约束 | 回填由 App/对应设计侧执行，本目录仅登记；与 LC-ARB-1 人工确认联动（上行消费边登记口径待同一人工输入链落定） |

## 三、批处理汇总表

| 工单 | 决策点 | 性质 | 批处理范围（要点） |
|---|---|---|---|
| LC-ARB-6 | 0x0012 错误码段批处理回填 | ③ 文档维护项批处理 | 与 AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5/NW-ARB-8/PF-ARB-5/NV-ARB-6 合并同一执行单：Core §2.2 同批回填 0x000B~0x0012 八段（序尾追加不破坏已登记顺序）+ engine_rules.yaml 新建 error_segments 节；附带项 = pipeline_status.md localization 行补记 Profiler 观测边 [core, asset] → [core, asset, profiler]（P2-5，头注禁改） |
| LC-ARB-7 | LocTableData 资源形态 + .kloc 子格式双登记回填 | ③ 文档维护项批处理 | Asset §2.2 形态行（CPU-only 序列化数据块，建-2 落档）+ Asset §7 .kloc 增行（编号按撞号收口规则落账顺延不预设，AU-ARB-3 在先主张 / navigation 已顺延 / 本模块再顺延）+ 迁移器归属 Asset 面（A-ARB-5 方案 B 先例） |
| LC-ARB-9 | 装配路径最终效力确认 | ③ 文档维护/确认项（含人工最终效力确认待办） | G-ARB-20261128-1 工单①推荐结论（服务接口注入主通道）人工最终确认后 App 装配序回填；引用前核对放行状态（PF-ARB-lessons 教训②） |

> 复用口径：后续收口 Agent 遇同类权衡（错误码段批处理回填合并执行单 / 跨文档推荐结论人工效力确认闸门 / 资源形态+子格式双登记回填与撞号顺延收口）可直接引用本文件对应条目，避免重复对标 UE、重复人工仲裁。

## 四、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| localization（含 core/engine_rules.yaml/asset/pipeline_status/app 回填登记） | 2026-11-28 | 详设 R1 通过 + R2 核销 + R2b 点位复核通过后，3 条批处理工单登记归档（LC-ARB-6/7/9，非裁决项；LC-ARB-6 含 pipeline_status 补记附带项，LC-ARB-7 含撞号顺延收口注记，LC-ARB-9 含人工最终效力确认待办） | engine-architecture-guardian 评审提取（2026-11-28）；LC-ARB-9 决议来源=待人工输入（最终效力确认）；批处理登记，非人工仲裁 |
