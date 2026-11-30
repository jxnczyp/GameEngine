# AN-ARB-3 · MemTag 记账归属 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/animation_module_detailed_design.md §9（v1.1）。评审记录：R1 评审【通过】+ R2 修订复核【通过】（engine-architecture-guardian）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，对标环节由 guardian 评审内含 UE 参照判定承担；本工单触碰冻结面（MemTag 位段），冲突兜底走 waiting-arbitration。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | AN-ARB-3 |
| 模块 | Animation |
| 标题 | Animation 内部记账 MemTag 归属 |
| 状态 | 【待人工仲裁】未决议（设计文档默认表述不构成裁决） |
| 涉及规约 | MemTag v1.1 枚举冻结面（04 §1.1）/ MEM-R01 |

## 二、决策点

Animation 模块内部记账（播放状态、采样中间量等模块内分配）的内存 Tag 归属口径。工单关联：稳态堆分配 0/帧红线（MEM-R05）下的 Tag 口径登记（详设 §6）。

## 三、候选方案（详设 §9 转录）

- **候选方案①（A，零枚举改动）**：借 Tag=Temp + 面板标注。零枚举改动。
- **候选方案②（B）**：借 Tag=ECS（组件驻留口径延伸）。
- **候选方案③（C）**：新增 Tag=Animation。**触 MemTag v1.1 位段冻结面，须 ARB-D06 走 v1.2 枚举递增**——先例 = R-ARB-6+S-ARB-5 增补 RAHI/Scene（方案 A，2026-11-28 已决议）。

## 四、触碰面（guardian 初判）

- 方案 C：触碰 04 §1.1 MemTag v1.1 **位段冻结面**，须 ARB-D06 修订枚举递增至 v1.2——guardian 初判：超出可对标放行范围，维持 waiting-arbitration 登记口径，须人工仲裁（存在 R-ARB-6+S-ARB-5 的"Core v1-frozen 枚举增补"决议先例可参照复用）。
- 方案 A/B：不触冻结面，但属记账口径归属权衡，随方案 C 一并交人工裁决取舍。
- 设计文档默认表述 = 方案 A（§6 Tag 口径见 AN-ARB-3），默认表述不构成裁决。

## 五、判定来源

来源 = animation 详设 §9；评审记录 = R1 通过 / R2 核销；guardian 初判 = 方案 C 触 MemTag v1.1 位段冻结面（须 ARB-D06 v1.2 递增），待人工输入。决议来源 = 待人工输入。

## 六、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| animation | 2026-11-28 | 详设评审通过后归档待人工仲裁（方案 C 触 MemTag v1.1 位段，须 ARB-D06 v1.2 递增） | engine-architecture-guardian 评审提取；决议来源=待人工输入 |
