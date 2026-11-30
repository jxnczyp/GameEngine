# PF-ARB 放行工单归档（PF-ARB-3 / PF-ARB-8）

> 后续裁决（2026-11-29）：PF-ARB-3 / PFA-T3 已按 1A 落定，详见 [09 裁决记录](../09_arbitration_decisions.md)。

> 归档性质：**对标放行归档**（非人工仲裁）。profiler 顶层详设（docs/profiler_module_detailed_design.md，v1.2）经 engine-architecture-guardian R1 评审【驳回】（P1×2）→ R2 修订 → R2 复审【驳回】（新发现 P1-3/P2-6）→ R3 修订 → R3 复审【通过】后，§9 工单中的设计权衡/口径确认条目在本文件逐条登记放行结论：2 条均为 **① 放行**。
>
> **流程降级记档**：ue-arch-reference 代理不可用，UE 对标环节由 guardian UE 参照判定承担（UE COMPILE_WITH 裁剪先例 / LLM_SCOPE 双通道 / Insights 离线导出对标兼容；2026-11-28）。对标冲突兜底路径维持 waiting-arbitration 口径不变。
>
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。待人工仲裁条目（PF-ARB-1/2/9）另见同目录 PF-ARB-1.md / PF-ARB-2.md / PF-ARB-9.md；批处理工单（PF-ARB-4/5/6/7）另见同目录 PF-ARB-batch.md；三次评审教训记档另见 PF-ARB-lessons.md。

## 一、工单来源与评审记录

| 项 | 内容 |
|---|---|
| 工单来源 | docs/profiler_module_detailed_design.md §9（PF-ARB-1~9 随评审提取） |
| 评审记录 | R1 评审【驳回】（guardian，P1×2 + P2×5 + 建×1）；R2 修订（module-designer 逐条核销）→ R2 复审【驳回】（范围收窄，新发现 P1-3 状态偷换 / P2-6 虚构设施）；R3 修订（撤销路线 A 默认采纳、PF-ARB-9 重开）→ R3 复审【通过】 |
| 对标执行 | engine-architecture-guardian UE 参照判定（ue-arch-reference 代理不可用，降级承担） |
| 归档日期 | 2026-11-28 |

## 二、放行工单逐条登记（2 条，均 ① 放行）

### PF-ARB-3 · 裁剪态机读校验联动口径（人工约束 3① 联动项）

| 项 | 内容 |
|---|---|
| 决策点 | 裁剪开关为构建选项时的机读校验联动口径：裁剪态 prof_macros.h 打点宏展开仅落 Core §2.10 原语符号（零 profiler 符号残留）、非宏 API 全部经 PROF_GUARDED/PROF_GUARDED_EXPR 守卫展开为空/替身值；include 图中业务→Profiler 边仍为合法显式允许边（宏头保留）→ DEP-R01 无需任何豁免口径；同步新增机读断言"裁剪构建产物 profiler 符号=0" |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。UE COMPILE_WITH 裁剪先例同构 |
| 放行依据 | ① 机读断言新增属**断言新增非类型扩展**——check_type=symbol_scan 已在 engine_rules.yaml check_types 清单内，仅按清单既有类型新增断言项，不构成机读面类型扩展；② UE 同构参照：COMPILE_WITH=0 裁剪构建下引擎其余部分零改动可构建运行，与人工约束 3① 裁剪语义同构；③ 裁剪态打点宏仅落 Core 原语符号、include 边合法、DEP-R01 零豁免，三口径与既有权威面自洽；④ 备选口径（裁剪态打点宏全空展开）留档于详设 §2.2 注，守卫宏展开形态两套口径天然兼容，联动留档。机读登记随批处理执行 |

### PF-ARB-8 · 预算比对归属与观测面扩展口边界确认

| 项 | 内容 |
|---|---|
| 决策点 | ① 预算阈值比对只产 PerfBudgetBreach 预警事件，红线升级流程（告警→构建失败→仲裁）归 CI/构建系统与 06 §1 流程，本模块不执行；② 观测面扩展口（§2.5 sink 注册/遥测/实时上报）是否在 v1 职责内 |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行 |
| 放行依据 | ① 预算比对只产预警不执行红线流程，与 06 §3 预算表驱动口径及宪法第 8 章红线流程分工一致；② 观测面扩展口明确**不在 v1 职责**（人工约束 8：不做遥测上报后端/网络发送），与 06 §3 及宪法一致；任何 sink 扩展实现 = 职责扩权须人工确认，禁止自行实现。UE 同构参照：Insights 离线导出对标兼容（导出仅落本地文件，实时上报/sink 不在引擎侧 v1 面） |

## 三、放行汇总表

| 工单 | 决策点 | 判定 | 放行依据（要点） |
|---|---|---|---|
| PF-ARB-3 | 裁剪态机读校验联动 | ✅ ① 放行 | 宏仅落 Core 原语符号、include 边合法、DEP-R01 零豁免 + 裁剪态符号扫描断言新增（check_type=symbol_scan 已在 yaml check_types 清单，属断言新增非类型扩展）；UE COMPILE_WITH 裁剪先例同构；机读登记随批处理执行 |
| PF-ARB-8 | 预算比对归属与观测面扩展口 | ✅ ① 放行 | 只产预警不执行红线流程（归 CI/06 §1）；遥测/sink 扩展口不在 v1 职责，与 06 §3/宪法一致；任何扩展须人工确认 |

> **复用口径**：后续收口 Agent 遇同类权衡（裁剪态机读断言联动 / 预算比对与红线流程分工 / 观测面 sink 扩展口边界）可直接引用本文件对应条目，避免重复对标 UE、重复人工仲裁。观测面扩展口实现 = 职责扩权，提请时须人工确认，不得径行落定。

## 四、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| profiler | 2026-11-28 | 详设 R1 驳回→R2 修订→R2 复审驳回→R3 修订→R3 复审【通过】后，2 条工单对标放行归档（PF-ARB-3/8，均 ① 放行） | engine-architecture-guardian UE 参照判定（ue-arch-reference 代理不可用降级承担，2026-11-28）；对标放行，非人工仲裁 |
