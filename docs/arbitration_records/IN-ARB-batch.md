# IN-ARB 批处理工单归档（IN-ARB-4 / 5 / 10，非裁决项）

> 归档性质：**批处理工单登记归档**（文档维护/跨文档契约登记项，**非裁决项**，无人工仲裁）。input 顶层详设（docs/input_module_detailed_design.md，v1.1）经 engine-architecture-guardian R1 评审【通过】+ R2 修订复核【通过】（账面维持 R1 判定，零变动）后，§9 中的文档维护与契约登记批处理条目在本文件登记批处理范围与执行约束。
>
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。放行工单（IN-ARB-1/2/6/7/8/9）另见同目录 IN-ARB-release.md；待人工仲裁条目（IN-ARB-3）另见同目录 IN-ARB-3.md。

## 一、工单来源与评审记录

| 项 | 内容 |
|---|---|
| 工单来源 | docs/input_module_detailed_design.md §9（IN-ARB-1~10 随评审提取） |
| 评审记录 | R1 评审【通过】（engine-architecture-guardian，2026-11-28）；R2 修订复核【通过】（账面维持 R1 判定，零变动） |
| 性质 | 文档维护/契约登记批处理项（非裁决项；IN-ARB-10 含 Core 抽象面解释分歧的升级条款与监视线程口径待确认项） |
| 归档日期 | 2026-11-28 |

## 二、批处理工单逐条登记（3 条，非裁决）

### IN-ARB-4 · 0x000B/0x000C 错误码段批处理回填

| 项 | 内容 |
|---|---|
| 决策点 | Core §2.2 错误码分段登记表（分段权威位置）/ rules/engine_rules.yaml error_segments 的回填登记（同 AN-ARB-8 性质，非裁决项） |
| 批处理范围 | rules/engine_rules.yaml **新建 error_segments 节**（现无该节，非回填既有节）+ Core §2.2 分段登记表**同批回填 0x000B（animation）与 0x000C（input）**，按 **0x000B→0x000C 序**登记（0x000C 衔接 0x000B 之后）（R2 批处理范围修正） |
| 约束 | 文档维护路径执行，无对标冲突；Core §2.2 回填由 Core/对应设计侧执行，本目录仅登记 |

### IN-ARB-5 · Input→Profiler 观测边登记回填

| 项 | 内容 |
|---|---|
| 决策点 | 01 §3.1 边清单 / global_deps.md / engine_rules.yaml dag_edges 的 Input→Profiler 显式允许观测边回填登记（人工执行令已定性为显式允许观测边，非裁决项） |
| 批处理范围 | **路线 A（orchestrator 拍板，经 guardian R2 合规确认）= 回填 Input→Profiler 观测边**：01 §3.1 业务→Profiler 边清单 + global_deps.md 增补 Input→Profiler 行；另批处理待办：global_deps.md L4 版本头陈旧计数修正为 **12 条 + Input 新增**（R2 登记，不在 input 详设改动范围）。回填先于 Input 叶子编码（DEP-R01 [AUTO] 机读校验生效前） |
| 附记 | 路线 B（Input 零 Profiler 符号引用 → 免登记，S-6-ARB-2 先例）留档为备选（若后续裁定 Input 打点全部走 Core Zone 设施可改走 B）；拍板理由：① 01 §5.1 规则 3"所有模块可选依赖 profiler"逐条登记政策；② 与 Animation 批次口径一致性 |

### IN-ARB-10 · Core 平台子层输入采集原语增补 + Input 装配位回填

| 项 | 内容 |
|---|---|
| 决策点 | Core §2.9 平台层（抽象 v1-frozen / 原语 v1-evolving 只增）/ core/platform 叶详设 / App 详设装配序——文档维护 + 跨文档契约登记项（DEP-R03 落点：Input 目录零平台宏，采集必须经 Core 注入原语） |
| 批处理范围 | ① Core §2.9 增补输入采集原语条目（原生事件泵/手柄轮询/文本输入原语）；② platform 叶详设回填；③ App 详设装配序补 Input::Init 阶段位。R2 范围增补：**Core 平台原语内部监视线程是否属 Core 侧 THR-R06 白名单域 = 待 Core 侧确认**，该假设合法性与口径登记并入本工单回填范围（Input 不单方面定性） |
| 升级条款 | 若 guardian 判定 Core 抽象面 v1-frozen 不可只增 → 升级人工仲裁（候选：A=平台层 v1-evolving 只增档承接 vs B=独立平台扩展目录白名单，类比 DEP-R03 App 平台入口先例）。**Core 回填完成前 Input 不视为可编码** |

## 三、批处理汇总表

| 工单 | 决策点 | 性质 | 批处理范围（要点） |
|---|---|---|---|
| IN-ARB-4 | 错误码段批处理回填 | ③ 文档维护项批处理 | yaml 新建 error_segments 节 + Core §2.2 同批回填 0x000B/0x000C（0x000B→0x000C 序） |
| IN-ARB-5 | Input→Profiler 观测边回填 | ③ 文档维护项批处理 | 路线 A 回填观测边 + global_deps L4 计数修正（12 条 + Input 新增）；回填先于 Input 叶子编码；orchestrator 拍板经 guardian R2 合规确认 |
| IN-ARB-10 | Core 输入采集原语增补 + 装配位回填 | ③ 文档维护 + 跨文档契约登记 | Core §2.9 原语增补 + 监视线程口径待 Core 侧确认 + App 装配位回填；Core 回填前 Input 不视为可编码 |

> 复用口径：后续收口 Agent 遇同类权衡（错误码段批处理回填 / 观测边逐条登记政策 / 平台原语增补与跨文档契约登记）可直接引用本文件对应条目，避免重复对标 UE、重复人工仲裁。

## 四、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| input（含 core/app/platform 回填登记） | 2026-11-28 | 详设 R1 通过 + R2 修订复核通过后，3 条批处理工单登记归档（IN-ARB-4/5/10，非裁决项） | engine-architecture-guardian 评审提取（2026-11-28）；IN-ARB-5 路线 A 拍板=orchestrator，经 guardian R2 合规确认；批处理登记，非人工仲裁 |
