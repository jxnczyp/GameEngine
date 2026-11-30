# UI-ARB 批处理工单归档（UI-ARB-5 + 三附带项，非裁决项）

> 归档性质：**批处理工单登记归档**（文档维护/跨文档契约登记项，**非裁决项**，无人工仲裁）。ui 顶层详设（docs/ui_module_detailed_design.md，v1.1）经 engine-architecture-guardian R1 评审【通过】+ R2 修订复核【通过】后，§9 中的文档维护与契约登记批处理条目在本文件登记批处理范围与执行约束。
>
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。放行工单（UI-ARB-1/2/3/6/7/8/9/10）另见同目录 UI-ARB-release.md；待人工仲裁条目（UI-ARB-4）另见同目录 UI-ARB-4.md。

## 一、工单来源与评审记录

| 项 | 内容 |
|---|---|
| 工单来源 | docs/ui_module_detailed_design.md §9（UI-ARB-1~10 随评审提取） |
| 评审记录 | R1 评审【通过】（engine-architecture-guardian）；R2 修订复核【通过】 |
| 性质 | 文档维护/跨文档契约登记批处理项 + 评审附带勘误项（非裁决项） |
| 归档日期 | 2026-11-28 |

## 二、批处理工单登记（UI-ARB-5，非裁决）

### UI-ARB-5 · 错误码段批处理回填

| 项 | 内容 |
|---|---|
| 决策点 | Core §2.2 错误码分段登记表（分段权威位置）/ rules/engine_rules.yaml error_segments 的 UI 错误码段回填登记——文档维护项（同 AN-ARB-8/IN-ARB-4/AU-ARB-5 性质），非裁决项 |
| 批处理范围 | **Core §2.2 分段表同批回填 0x000B/0x000C/0x000D/0x000E + engine_rules.yaml 新建 error_segments 节，与 AN-ARB-8/IN-ARB-4/AU-ARB-5 合并执行单**（0x000B=animation / 0x000C=input / 0x000D=audio / 0x000E=ui） |
| 约束 | 文档维护路径执行，无对标冲突；Core §2.2 与 YAML 回填由 Core/对应设计侧执行，本目录仅登记 |

## 三、附带项登记（3 条，评审附带记档）

| 附带项 | 内容 | 关联 |
|---|---|---|
| 附带项① | Renderer 详设 PreRender order **≥2000 区间预留**批处理（与 UI-ARB-9 放行条目的附带核销义务联动：视口单例落名 P2-2 已执行 + 该区间预留登记） | UI-ARB-release.md · UI-ARB-9 |
| 附带项② | Renderer 详设 §1.2/§2.5 **调试绘制 HUD 表述自相矛盾勘误**（两节表述矛盾，勘误由 Renderer/对应设计侧执行，本目录仅登记） | Renderer 详设 |
| 附带项③ | AN-ARB-8 **"回填"→"新建"动词勘误**（0x000B 登记路径实为新建 error_segments 节而非回填既有节，勘误登记与合并执行单口径一致） | AN-ARB-release.md · AN-ARB-8 |

## 四、批处理汇总表

| 项 | 决策点 | 性质 | 批处理范围（要点） |
|---|---|---|---|
| UI-ARB-5 | UI 错误码段批处理回填 | ③ 文档维护项批处理 | Core §2.2 同批回填 0x000B/0x000C/0x000D/0x000E + engine_rules.yaml 新建 error_segments 节，与 AN-ARB-8/IN-ARB-4/AU-ARB-5 合并执行单 |
| 附带项① | Renderer PreRender order ≥2000 区间预留 | ③ 评审附带记档 | 与 UI-ARB-9 核销义务联动登记 |
| 附带项② | Renderer §1.2/§2.5 HUD 表述勘误 | ③ 评审附带记档 | 调试绘制 HUD 表述自相矛盾勘误 |
| 附带项③ | AN-ARB-8 动词勘误 | ③ 评审附带记档 | "回填"→"新建" |

> 复用口径：后续收口 Agent 遇同类权衡（错误码段批处理回填合并执行单 / 跨模块附带勘误登记）可直接引用本文件对应条目，避免重复对标 UE、重复人工仲裁。

## 五、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| ui（含 core/renderer/animation 回填登记） | 2026-11-28 | 详设 R1 通过 + R2 修订复核通过后，1 条批处理工单 + 3 条附带项登记归档（UI-ARB-5 与 AN-ARB-8/IN-ARB-4/AU-ARB-5 合并执行单；附带项①②③ 为评审附带记档），非裁决项 | engine-architecture-guardian 评审提取（2026-11-28）；批处理登记，非人工仲裁 |
