# NV-ARB-4 · 烘焙完成通知机制与查询线程放宽 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/navigation_module_detailed_design.md §9（v2.0）。评审记录：R1 评审【通过】+ R2 修订复核【通过】（R2 核销项零改动本工单口径）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担（UE 对标预判：NavSys 烘焙/加载完成消费形态对标兼容）；本工单触碰 API-R05 通道选型与 FindPath 线程契约放宽评估面，维持 waiting-arbitration 口径。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | NV-ARB-4 |
| 模块 | Navigation |
| 标题 | 烘焙完成通知机制与查询线程放宽（§4.2 / §2.4 / API-R05） |
| 状态 | 【待人工仲裁】未决议（设计文档默认表述不构成裁决；候选登记不预设） |
| 涉及规约 | API-R05（通道选型）/ Core 事件总线单帧 ≤1000 事件告警口径 / THR 契约面（FindPath [Game]）/ Event ABI 冻结面（候选 B 触发时走专项评估） |
| 关联 | NW-ARB-5（轮询拉取放行先例，方案 A 同构）；PF-ARB-9（无关面参照，仅 API-R05 通道口径同族） |

## 二、决策点

①**烘焙完成通知机制**：轮询拉取（GetBuildState [Any]）为主通道 vs 烘焙完成事件经 Core 总线发布——事件载荷生命周期与 baked 归属耦合需专项评估，候选登记不预设。②**FindPath 线程放宽**：FindPath 当前 [Game]（arena 契约约束，调用点为游戏逻辑帧内），跨线程自带 arena 调用形态是否放宽为 [Any] 随叶子拆分评估。

## 三、候选方案（详设 §9 全文转录）

- **①通知——候选方案（A，设计文档默认表述）**：轮询拉取为主通道（NW-ARB-5 方案 A 先例同构：与帧节拍对齐、零事件风暴风险；GetBuildState [Any] 轮询 + BuildRecord.state 原子发布点可见性）。
- **①通知——候选方案（B）**：烘焙完成事件经 Core 总线发布（低频事件合规，但 Event payload 帧末契约与 baked 归属耦合需专项评估——候选留档不预设；若涉及 Event ABI 冻结面走专项评估）。
- **②查询放宽**：FindPath 默认 [Game]（arena 契约约束）；跨线程自带 arena 调用形态是否放宽为 [Any] = 触面评估项（放宽即扩 [Any] 契约面 + arena 跨线程合法性评估），随叶子拆分评估，v1 不预设。

## 四、UE 对标与候选路线

- **UE 对标预判**（guardian UE 参照判定承担，ue-arch-reference 代理不可用降级，2026-11-28）：**UE NavSys 烘焙/加载完成消费形态对标兼容**（异步烘焙完成以状态查询/委托回调消费，与轮询拉取及事件候选两形态均同构不构成排他）。
- **候选路线**：① 维持 A 轮询拉取默认（NW-ARB-5 先例复用，通知机制叶子期落定）；② 评估 B 事件候选（须先完成 payload 生命周期与 baked 归属耦合专项评估，触 Event ABI 冻结面则升级）；③ FindPath 放宽评估随叶子拆分提请，v1 维持 [Game]。

## 五、触碰面与编码时点约束

- **触碰面**：候选 B 触 Core 事件总线 + Event ABI 冻结面（专项评估前置）；② 放宽触 FindPath [Game]→[Any] 线程契约面 + FrameArena 跨线程合法性。
- **waiting-arbitration 口径**：触碰 API-R05 通道选型与线程契约面，设计文档默认表述（A 轮询 + [Game]）不构成裁决；事件候选留档不预设。
- **编码时点约束**：裁决落定前禁止 Navigation 叶子实现预设事件发布通道或放宽 FindPath 线程契约；§4.2 通知机制、§2.4 查询契约随裁决形态调整。

## 六、判定来源

来源 = navigation 详设 §9；评审记录 = R1 通过 / R2 核销；UE 对标预判 = guardian UE 参照判定（ue-arch-reference 代理不可用降级承担）；先例 = NW-ARB-5（轮询拉取放行，方案 A 同构）；决议来源 = 待人工输入（B 触 Event ABI 走专项评估；FindPath 放宽触面评估随叶子拆分）。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| navigation | 2026-11-28 | 详设评审通过后归档待人工仲裁（通知机制 A 轮询默认 vs B 事件候选留档不预设——payload 生命周期与 baked 归属耦合须专项评估；FindPath 线程放宽默认 [Game]，放宽触面评估随叶子拆分） | engine-architecture-guardian 评审提取（2026-11-28）；决议来源=待人工输入 |
