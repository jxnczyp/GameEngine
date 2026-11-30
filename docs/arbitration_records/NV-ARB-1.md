# NV-ARB-1 · App→Navigation 上行消费边登记确认 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/navigation_module_detailed_design.md §9（v2.0）。评审记录：R1 评审【通过】+ R2 修订复核【通过】（R2 核销项零改动本工单口径）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担（UE 对标预判：NavSys 随 World 运行时聚合，与 G-ARB-20261128-1 工单①服务接口注入口径同构）；本工单触碰 DAG 三处权威源登记面（DEP-R01），执行前置 = 人工一句话确认，维持 waiting-arbitration 口径。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | NV-ARB-1 |
| 模块 | Navigation |
| 标题 | App→Navigation 上行消费边登记确认（NW-ARB-9 同构） |
| 状态 | 【待人工仲裁】未决议（设计文档默认表述不构成裁决；执行前置 = 人工一句话确认） |
| 涉及规约 | DEP-R01（未登记即违规，机读校验生效前时点约束）/ DEP-R11（禁边零渲染调用无关面，仅登记参照）/ 01 §3.1 边清单 |
| 关联 | G-ARB-20261128-1 工单①（装配路径对标放行·推荐结论留档）；NV-ARB-batch.md（NV-ARB-5 人工最终效力确认待办） |

## 二、决策点

App→Navigation 上行消费边（App 消费面：Init/烘焙/查询）是否登记为静态依赖边。**已实证（2026-11-28）**：01 §3.1 App 行 / global_deps.md app 行 / engine_rules.yaml `dag_edges` App 行**三处权威源均未包含 Navigation**，即 App→Navigation 边**当前未登记**，详设不声称"已在 DAG"、不自行改边、未自行回填。

## 三、候选方案（详设 §9 全文转录）

- **候选方案（A）**：维持无边——App 消费面以服务接口注入承接（与 G-ARB-20261128-1 推荐方案 B 一致，零边回填；UE NavSys 随 World 运行时聚合口径同构）。
- **候选方案（B）**：登记静态直调边——人工确认后三处权威源同步回填（① 01 §3.1 边清单 App 行；② global_deps.md；③ engine_rules.yaml dag_edges）+ pipeline_status 状态行勘误。
- **回填时点约束（若裁 B）**：**先于 Navigation 叶子编码**（DEP-R01 机读校验生效前）；确认前本文档 §1.3 允许依赖表不列 App，不构成未登记边。

**先例参照**：NW-ARB-9 同构工单（App→Network 边，执行前置 = 人工一句话确认，口径已记档 NW-ARB-batch.md）；G-ARB-20261128-1 工单①对标放行推荐 = 服务接口注入为主通道，静态依赖边装配不推荐（推荐结论留档、非人工已决议，引用前按 PF-ARB-lessons 教训②核对放行状态）。

## 四、UE 对标与候选路线

- **UE 对标预判**（guardian UE 参照判定承担，ue-arch-reference 代理不可用降级，2026-11-28）：**UE NavSys 随 World 运行时聚合**——不由静态依赖边承接装配，与候选 A 服务注入口径同构兼容。
- **候选路线**：① 裁 A 维持无边（服务注入承接，零回填）；② 裁 B 三处权威源同步回填 + pipeline_status 勘误（回填先于叶子编码）；③ 人工一句话确认任一路径后由对应设计侧执行，本目录仅登记。

## 五、触碰面与编码时点约束

- **触碰面**：DAG 三处权威源登记面（DEP-R01 机读 [AUTO]）；若裁 B，pipeline_status 状态行随之勘误。
- **waiting-arbitration 口径**：执行前置 = 人工一句话确认；确认前详设 §1.3 允许依赖表不列 App，不构成未登记边；未自行改边、未声称"已在 DAG"。
- **编码时点约束**：若裁 B，回填必须先于 Navigation 叶子编码（DEP-R01 机读校验生效前时点约束有效）；确认前任何 App→Navigation include 均为违规面。

## 六、判定来源

来源 = navigation 详设 §9；评审记录 = R1 通过 / R2 核销；UE 对标预判 = guardian UE 参照判定（ue-arch-reference 代理不可用降级承担）；实证记录 = 三处权威源均未登记（2026-11-28）；决议来源 = 待人工输入（人工一句话确认 A 或 B）。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| navigation | 2026-11-28 | 详设评审通过后归档待人工仲裁（App→Navigation 边三处权威源均未登记实证属实；A 维持无边服务注入 vs B 人工确认后三处回填，回填先于叶子编码） | engine-architecture-guardian 评审提取（2026-11-28）；决议来源=待人工输入（执行前置=人工一句话确认） |
