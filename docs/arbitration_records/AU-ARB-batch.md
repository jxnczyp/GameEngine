# AU-ARB 批处理工单归档（AU-ARB-2 / AU-ARB-5，非裁决项）

> 归档性质：**批处理工单登记归档**（文档维护/跨文档契约登记项，**非裁决项**，无人工仲裁）。audio 顶层详设（docs/audio_module_detailed_design.md，v1.1）经 engine-architecture-guardian R1 评审【通过】+ R2 修订复核【通过】后，§9 中的文档维护与契约登记批处理条目在本文件登记批处理范围与执行约束。
>
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。放行工单（AU-ARB-3/6/7/8/9/10）另见同目录 AU-ARB-release.md；待人工仲裁条目（AU-ARB-1/4）另见同目录 AU-ARB-1.md / AU-ARB-4.md。

## 一、工单来源与评审记录

| 项 | 内容 |
|---|---|
| 工单来源 | docs/audio_module_detailed_design.md §9（AU-ARB-1~10 随评审提取） |
| 评审记录 | R1 评审【通过】（engine-architecture-guardian）；R2 修订复核【通过】（核销 P2×5 + 建议项×3） |
| 性质 | 文档维护/跨文档契约登记批处理项（非裁决项；AU-ARB-2 含 Core 抽象面解释分歧的升级条款与回调线程口径待确认项） |
| 归档日期 | 2026-11-28 |

## 二、批处理工单逐条登记（2 条，非裁决）

### AU-ARB-2 · Core 平台子层音频输出原语增补 + Audio 装配位回填

| 项 | 内容 |
|---|---|
| 决策点 | Core §2.9 平台层（抽象 v1-frozen / 原语 v1-evolving 只增）/ core/platform 叶详设 / App 详设装配序——文档维护 + 跨文档契约登记项（DEP-R03 落点：Audio 目录零平台宏，输出必须经 Core 注入原语；Core §2.9 现无音频设备原语——设备枚举/打开/关闭/回调式缓冲写入/设备变更通知/线程优先级配置） |
| 批处理范围 | ① Core §2.9 增补音频输出原语条目；② platform 叶详设回填；③ App 详设装配序补 Audio::Init 阶段位。**附带口径登记：Core 音频原语内部回调线程是否属 Core 侧 THR-R06 白名单域 = 待 Core 侧确认**（IN-ARB-10 先例同构），该假设合法性与口径登记**并入本工单回填范围**（Audio 不单方面定性） |
| 升级条款 | 若 guardian 判定 Core 抽象面 v1-frozen 不可只增（Core 抽象面"只增"解释分歧交 Core 侧确认，判不可只增）→ 升级人工仲裁（候选：A=平台层 v1-evolving 只增档承接 vs B=独立平台扩展目录白名单，类比 DEP-R03 App 平台入口先例） |
| 约束 | 文档维护路径执行，无对标冲突；Core §2.9 回填由 Core/对应设计侧执行，本目录仅登记 |

### AU-ARB-5 · 0x000D 错误码段批处理回填

| 项 | 内容 |
|---|---|
| 决策点 | Core §2.2 错误码分段登记表（分段权威位置）/ rules/engine_rules.yaml error_segments 的 0x000D（audio）回填登记——文档维护项（同 AN-ARB-8/IN-ARB-4 性质），非裁决项 |
| 批处理范围 | **0x000B/0x000C/0x000D 三段与 AN-ARB-8/IN-ARB-4 合并为同一批处理执行单**：Core §2.2 分段登记表**同批回填 0x000B（animation）/0x000C（input）/0x000D（audio）**，按 **0x000B→0x000C→0x000D 序**登记 + rules/engine_rules.yaml **新建 error_segments 节**（现无该节，Input 已发现，非回填既有节） |
| 约束 | 文档维护路径执行，无对标冲突；Core §2.2 回填由 Core/对应设计侧执行，本目录仅登记 |

## 三、批处理汇总表

| 工单 | 决策点 | 性质 | 批处理范围（要点） |
|---|---|---|---|
| AU-ARB-2 | Core 音频输出原语增补 + 装配位回填 | ③ 文档维护 + 跨文档契约登记 | Core §2.9 音频输出原语增补（枚举/打开/关闭/回调式缓冲写入/设备变更通知/线程优先级配置）+ platform 叶回填 + App 装配序补 Audio::Init 阶段位；回调线程口径待 Core 侧确认并入回填范围；含 Core 抽象面解释分歧升级条款 |
| AU-ARB-5 | 0x000D 错误码段批处理回填 | ③ 文档维护项批处理 | 与 AN-ARB-8/IN-ARB-4 合并同一执行单：Core §2.2 同批回填 0x000B/0x000C/0x000D（0x000B→0x000C→0x000D 序）+ engine_rules.yaml 新建 error_segments 节 |

> 复用口径：后续收口 Agent 遇同类权衡（平台原语增补与跨文档契约登记 / 错误码段批处理回填合并执行单 / Core 抽象面"只增"解释分歧升级路径）可直接引用本文件对应条目，避免重复对标 UE、重复人工仲裁。

## 四、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| audio（含 core/app/platform 回填登记） | 2026-11-28 | 详设 R1 通过 + R2 修订复核通过后，2 条批处理工单登记归档（AU-ARB-2/5，非裁决项） | engine-architecture-guardian 评审提取（2026-11-28）；批处理登记，非人工仲裁 |
