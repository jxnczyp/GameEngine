# NW-ARB-2 · Network 内部记账 MemTag 归属 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/network_module_detailed_design.md §9（v1.1）。评审记录：R1 评审【通过】+ R2 修订复核【通过】（R2 候选面收窄仅为信息登记，不构成裁决）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担；本工单触碰 MemTag v1.1 枚举冻结面，维持 waiting-arbitration 口径。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | NW-ARB-2 |
| 模块 | Network |
| 标题 | Network 内部记账 MemTag 归属 |
| 状态 | 【待人工仲裁】未决议（设计文档默认表述不构成裁决） |
| 涉及规约 | MemTag v1.1 枚举冻结面（04 §1.1）/ MEM-R01 |
| 关联 | R-ARB-6+S-ARB-5（MemTag 增补先例）；AN-ARB-3 / IN-ARB-3 / AU-ARB-4 / UI-ARB-4 同构工单 |

## 二、决策点

Network 内部记账（收发队列/缓冲池/重组缓冲——§3.3 Tag 记账、§6 常驻内存 ≤8MB 口径）MemTag 归属。

## 三、候选方案（详设 §9 全文转录，R2 候选面收窄）

- **候选方案（A）**：借 Tag=Temp + 面板标注（零枚举改动）——**已被人工决议 R-ARB-6+S-ARB-5 先例路径关闭**（借既有 Tag 语义失配/监控污染，同构工单 AN-ARB-3/IN-ARB-3/AU-ARB-4/UI-ARB-4 已逐一排除 A/B 借用路径）。
- **候选方案（B）**：借 Tag=RAHI/Scene（无语义同构，倾向排除留档）。
- **候选方案（C，R2 候选面收窄至此）**：**新增 Tag=Network**——触 MemTag 位段冻结面（04 §1.1 v1.1 枚举），须 ARB-D06 走枚举递增；先例 = R-ARB-6+S-ARB-5 增补 RAHI/Scene，AN-ARB-3 同构工单。

## 四、UE 对标与 guardian 建议

- **UE 对标预判**（guardian UE 参照判定承担，ue-arch-reference 代理不可用降级，2026-11-28）：UE LLM tag 子系统支持独立 tag 注册，方案 C（新增独立 Tag）同构兼容。
- **guardian 建议**：并入既有 MemTag 同构工单批（AN-ARB-3 animation / IN-ARB-3 input / AU-ARB-4 audio / UI-ARB-4 ui）——**⑪~⑭五模块同批一次 ARB-D06**（Animation/Input/Audio/UI/Network 五个 Tag 增补一次性决议），降低枚举递增次数，避免五次独立 ARB-D06 窗口。
- **编码时点约束（同构工单口径）**：裁决落定前禁止 Network 叶子实现触碰 MemTag 冻结面，暂以 GeneralHeap 预分配/FrameArena 边界内承接。

## 五、触碰面

- **触碰面**：方案 C 触 04 §1.1 MemTag v1.1 枚举冻结面，须 ARB-D06 v1.2 枚举递增；方案 A/B 借用既有 Tag 路径已被 R-ARB-6+S-ARB-5 人工决议先例关闭。
- **waiting-arbitration 口径**：触碰 MemTag v1.1 冻结枚举面，超出可对标放行范围；R2 候选面收窄仅为信息登记，不构成裁决。

## 六、判定来源

来源 = network 详设 §9；评审记录 = R1 通过 / R2 核销（R2 候选面收窄至 C）；guardian 初判 = 触 MemTag 冻结面，待人工输入。决议来源 = 待人工输入。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| network | 2026-11-28 | 详设评审通过后归档待人工仲裁（方案 C 触 MemTag v1.1 位段冻结面，须 ARB-D06 枚举递增；guardian 建议与 ⑪~⑭ 五模块同批一次 ARB-D06） | engine-architecture-guardian 评审提取（2026-11-28）；决议来源=待人工输入 |
