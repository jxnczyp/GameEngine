# PF-ARB-1 · Profiler 内部记账 MemTag 归属 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/profiler_module_detailed_design.md §9（v1.2）。评审记录：R1 驳回（P1×2）→ R2 修订 → R2 复审驳回（P1-3/P2-6）→ R3 修订 → R3 复审【通过】（R2 建-1 登记并入建议，随全程零改动核销）。
> 流程降级记档：ue-arch-reference 代理不可用，UE 对标环节由 guardian UE 参照判定承担（UE LLM tag 按子系统独立注册口径支持方案 A）；本工单触碰存量冻结面，维持 waiting-arbitration 口径。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | PF-ARB-1 |
| 模块 | Profiler |
| 标题 | Profiler 内部记账 MemTag 归属 |
| 状态 | 【待人工仲裁】未决议（设计文档默认表述不构成裁决） |
| 涉及规约 | MemTag v1.1 枚举冻结面（04 §1.1）/ MEM-R01 |
| 关联 | ⑪~⑮五模块 MemTag 同批建议（AN-ARB-1/IN-ARB-3/AU-ARB-4/UI-ARB-4/NW-ARB-2 同族） |

## 二、决策点

Profiler 内部记账的 MemTag 归属：借既有 Tag 语义失配与否 / 新增独立 Tag 走 ARB-D06 枚举递增。

## 三、候选方案（详设 §9 全文转录）

- **候选方案（A）**：新增 Tag=Profiler——ARB-D06 枚举递增，先例=R-ARB-6+S-ARB-5 流程成熟；UE LLM tag 按子系统独立注册口径支持。
- **候选方案（B）**：借 Tag=Temp——**已被人工决议 R-ARB-6+S-ARB-5 明确否决，先例路径关闭**（IN-ARB-3/UI-ARB-4 同判，候选面实际收窄至方案 A）。

**R2 建-1 登记建议**：本工单（Tag=Profiler 候选，第六个 Tag）建议并入⑪~⑮五模块 MemTag 同批一次性 ARB-D06 决议（⑪ animation/⑫ input/⑬ audio/⑭ ui/⑮ network 各自 Tag 候选已在册——AN-ARB-1/IN-ARB-3/AU-ARB-4/UI-ARB-4/NW 同族；一次 ARB-D06 顺延登记六个 Tag，避免枚举面六次触碰）。

## 四、UE 对标与候选路线

- **UE 对标预判**（guardian UE 参照判定承担，ue-arch-reference 代理不可用降级，2026-11-28）：UE LLM tag 按子系统独立注册口径，支持方案 A（新增 Tag=Profiler 独立注册）。
- **候选路线**：① 对齐 UE 方案 A（修改规约：ARB-D06 修订 MemTag v1.1 冻结枚举，增补 Tag=Profiler）；② 方案 B 已被人工决议否决，无候选路线。

## 五、触碰面与编码时点约束

- **触碰面**：方案 A 触 MemTag v1.1 枚举冻结面（04 §1.1），须 ARB-D06 修订窗口；方案 B 先例路径已关闭。
- **waiting-arbitration 口径**：触碰存量冻结面，设计文档默认表述不构成裁决；guardian 建议性表述保留为"建议"，不构成裁决。
- **编码时点约束（AU-ARB-4 口径同构，在档）**：裁决落定前禁止叶子实现触碰 MemTag v1.1 枚举面；叶子记账面暂以 GeneralHeap 预分配/FrameArena 边界内表述承接，随裁决改写。

## 六、判定来源

来源 = profiler 详设 §9；评审记录 = R1 驳回 / R2 修订 / R2 复审驳回（P1-3/P2-6，零改动本单）/ R3 修订 / R3 复审通过；UE 对标预判 = guardian UE 参照判定（ue-arch-reference 代理不可用降级承担）；先例关闭依据 = 人工决议 R-ARB-6+S-ARB-5（借 Tag=Temp 否决）；决议来源 = 待人工输入。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| profiler | 2026-11-28 | 详设三次评审（R1 驳回→R2 复审驳回→R3 复审通过）后归档待人工仲裁（候选面收窄至 A=新增 Tag=Profiler 走 ARB-D06；B=借 Tag=Temp 已被 R-ARB-6+S-ARB-5 否决先例关闭；建议并入⑪~⑮五模块同批一次 ARB-D06，含编码时点约束） | engine-architecture-guardian 评审提取（2026-11-28）；决议来源=待人工输入 |
