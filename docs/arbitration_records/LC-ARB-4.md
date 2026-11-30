# LC-ARB-4 · 切换感知机制与查询线程放宽 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/localization_module_detailed_design.md §9（v1.1）。评审记录：R1 通过（P2×5+建×2）/ R2 核销（P2-3 SwitchState/LocStats 多字节镜像发布机制落名 seqlock/双缓冲，选型 internal，与本工单①轮询候选读取面联动）/ R2b 点位复核通过（LC-ARB-4 口径零改动）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担；本工单涉 API-R05 通道选型与查询线程契约面，维持 waiting-arbitration 口径。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | LC-ARB-4 |
| 模块 | Localization |
| 标题 | 切换感知机制与查询线程放宽 |
| 状态 | 【待人工仲裁】未决议（①本文默认 A 表述不构成裁决；②随叶子拆分评估不预设） |
| 涉及规约 | §2.5 / §2.4 / API-R05（通道选型）/ Core Event ABI 冻结面（① 仅复用既有总线契约面） |
| 关联 | audio AudioDeviceChanged 放行先例（事件推送同构）；NV-ARB-4 方案 A 先例（轮询拉取同构）；navigation FindPath 线程放宽同口径；P2-3 seqlock/双缓冲镜像发布口径 |

## 二、决策点

语言切换的下游感知机制选型（事件推送 vs 轮询拉取），与 GetText 查询线程放宽（[Game] → [Any]）的评估口径。

## 三、候选方案（详设 §9 全文转录）

### ① 感知机制

- **候选方案（A）**：**LanguageChanged 事件推送**（本文默认表述——低频事件合规，复用 Core 总线既有 ABI **零冻结面触碰**，载荷值拷贝；**audio AudioDeviceChanged 放行先例同构**）——默认零 Event ABI 触碰。
- **候选方案（B）**：**轮询 GetSwitchState 拉取**（**NV-ARB-4 方案 A 先例同构候选**：与帧节拍对齐、零事件风暴；读取面经 P2-3 落名的 seqlock/双缓冲镜像发布，契约面承诺无撕裂读）——候选留档不预设。

### ② 查询线程放宽

- **GetText 当前 [Game]**（arena 契约），跨线程自带 arena 调用形态是否放宽为 **[Any]** **随叶子拆分评估**（对齐 navigation FindPath 同口径）——不预设。

## 四、UE 对标与候选路线

- **UE 对标预判**（guardian UE 参照判定承担，ue-arch-reference 代理不可用降级，2026-11-28）：UE 语言切换通知走委托/事件广播（低频事件推送同构），与候选 A 兼容；候选 B 轮询形态在 UE 属上层按需查询面（NV-ARB-4 先例同构，留档不预设）。
- **候选路线**：① 裁 A 事件推送（默认表述，零 Event ABI 触碰）；② 裁 B 轮询拉取（NV-ARB-4 先例同构，零事件 ABI 面）；③ ②查询放宽随叶子拆分评估另行落定；④ 人工裁决后由对应设计侧执行，本目录仅登记。

## 五、触碰面与编码时点约束

- **触碰面**：① 两候选均零 Event ABI 冻结面触碰（A 复用既有总线契约面发布 POD 值拷贝载荷；B 零事件面）；② GetText 线程放宽涉 API-R05 通道选型与 arena 契约面。
- **waiting-arbitration 口径**：①默认 A 表述不构成裁决；②不预设、随叶子拆分评估。
- **编码时点约束**：②线程放宽落定前，GetText 维持 [Game]（arena 契约）口径，任何跨线程调用形态实现均为越权面。

## 六、判定来源

来源 = localization 详设 §9；评审记录 = R1 通过 / R2 核销（P2-3 镜像发布机制落名联动）/ R2b 点位复核通过；UE 对标预判 = guardian UE 参照判定（ue-arch-reference 代理不可用降级承担）；先例状态核对 = audio AudioDeviceChanged 放行先例、NV-ARB-4 方案 A 先例（PF-ARB-lessons 教训②）；决议来源 = 待人工输入。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| localization | 2026-11-28 | 详设评审通过后归档待人工仲裁（切换感知机制：①事件默认零 Event ABI 触碰（audio AudioDeviceChanged 先例同构）vs B 轮询（NV-ARB-4 先例同构）；②GetText 线程放宽随叶子拆分评估） | engine-architecture-guardian 评审提取（2026-11-28）；决议来源=待人工输入 |
