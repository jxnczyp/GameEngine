# UI-ARB-4 · UI 内部记账 MemTag 归属 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/ui_module_detailed_design.md §9（v1.1）。评审记录：R1 评审【通过】+ R2 修订复核【通过】（核销完成；R2 候选面收窄仅为信息登记，工单维持 waiting-arbitration 口径不变，默认表述不构成裁决）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，对标环节由 guardian UE 参照判定承担；本工单触碰冻结面（MemTag 枚举），冲突兜底走 waiting-arbitration。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | UI-ARB-4 |
| 模块 | UI |
| 标题 | UI 内部记账 MemTag 归属 |
| 状态 | 【待人工仲裁】未决议（设计文档默认表述不构成裁决） |
| 涉及规约 | MemTag 枚举冻结面（04 §1.1）/ ARB-D06 枚举递增先例 |

## 二、决策点

UI 模块内部记账（布局缓存、文本绘制缓冲、控件状态存储等内部簿记分配）的内存 Tag 归属口径（ui 详设 §9）。

## 三、候选方案（详设 §9 转录，R2 候选面收窄）

- **候选方案①（A）**：借 Tag=Temp——**已被人工决议 R-ARB-6+S-ARB-5 否决先例关闭**（候选面收窄的主要动因）。
- **候选方案②（B）**：借 Tag=ECS——**语义失配**（UI 内部记账与 ECS 帧生命周期/组件存储语义不匹配）。
- **候选方案③（C，实际收窄落点）**：**新增 Tag=UI**，走 **ARB-D06 枚举递增先例**（先例=R-ARB-6+S-ARB-5 流程成熟：Core v1-frozen 枚举增补经 ARB-D06 递增，多处回填 + guardian 重评审闭环）。
- **UE 对标**：LLM tag 子系统独立注册，**支持 C**（子系统级 Tag 独立注册为引擎先例口径）。
- **guardian 建议**：与 AN-ARB-3 / IN-ARB-3 / AU-ARB-4 四模块**同批一次性 ARB-D06 决议**，降低枚举递增次数。

默认表述仍为"待仲裁，不预设"。

## 四、触碰面（guardian 初判）

- 方案 C：触碰 04 §1.1 MemTag **枚举冻结面**，须 ARB-D06 修订枚举递增——guardian 初判：超出可对标放行范围，维持 waiting-arbitration 登记口径，须人工仲裁（R-ARB-6+S-ARB-5 已形成成熟先例可参照复用；建议与 AN-ARB-3/IN-ARB-3/AU-ARB-4 同批一次性决议）。
- 方案 A：先例路径已关闭（R-ARB-6+S-ARB-5 否决）；方案 B：Tag=ECS 语义失配。候选面收窄至 C 仅信息登记，A/B 保留转录备查，不构成裁决。
- **编码时点约束**：裁决落定前**禁止 UI 叶子触碰 MemTag 冻结面**，暂以 GeneralHeap 预分配 / FrameArena 边界内承接。
- 设计文档默认表述 = "待仲裁，不预设"，默认表述不构成裁决。

## 五、判定来源

来源 = ui 详设 §9（v1.1）；评审记录 = R1 通过 / R2 核销；guardian 初判 = 候选面收窄至 C=新增 Tag=UI 走 ARB-D06 枚举递增（A 借 Tag=Temp 已被 R-ARB-6+S-ARB-5 否决先例关闭、B 借 Tag=ECS 语义失配），UE LLM tag 子系统独立注册支持 C，建议与 AN-ARB-3/IN-ARB-3/AU-ARB-4 四模块同批一次性 ARB-D06 决议，待人工输入。决议来源 = 待人工输入。

## 六、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| ui | 2026-11-28 | 详设评审通过后归档待人工仲裁（候选面收窄至 C=新增 Tag=UI 走 ARB-D06 枚举递增；A 借 Tag=Temp 已被 R-ARB-6+S-ARB-5 否决先例关闭、B 借 Tag=ECS 语义失配；建议与 AN-ARB-3/IN-ARB-3/AU-ARB-4 同批一次性 ARB-D06 决议；编码时点约束=裁决落定前禁止 UI 叶子触碰 MemTag 冻结面，暂以 GeneralHeap 预分配/FrameArena 边界内承接） | engine-architecture-guardian 评审提取（R1 通过/R2 核销）；决议来源=待人工输入 |
