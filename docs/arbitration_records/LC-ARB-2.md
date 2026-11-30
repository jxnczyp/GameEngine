# LC-ARB-2 · Localization 内部记账 MemTag 归属 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/localization_module_detailed_design.md §9（v1.1）。评审记录：R1 通过（P2×5+建×2）/ R2 核销（P2-4 本工单先例引述口径勘误："八候选同批"勘误为"入列后候选集由七项增为八项，NV-ARB-2 七候选基础上顺延"——NV-ARB-2 原文 = 六候选列举 + 自身合计七项，教训②自查）/ R2b 点位复核通过（LC-ARB-2 口径零改动）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担（UE 对标预判：LLM tag 子系统独立注册支持候选 C）；本工单触碰 MemTag v1.1 枚举冻结面（04 §1.1/Core §2.3），维持 waiting-arbitration 口径。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | LC-ARB-2 |
| 模块 | Localization |
| 标题 | Localization 内部记账 MemTag 归属 |
| 状态 | 【待人工仲裁】未决议（默认表述 = 待仲裁不预设） |
| 涉及规约 | MemTag v1.1 枚举冻结面（04 §1.1 / Core §2.3）/ MEM-R01 |
| 关联 | R-ARB-6+S-ARB-5 已决议先例（MemTag 一揽子，方案 A ARB-D06 增补流程成熟）；NV-ARB-2 七候选集（原文核对）；AN-ARB-3/IN-ARB-3/AU-ARB-4/UI-ARB-4/NW-ARB-2/PF-ARB-1 各模块 MemTag 候选 |

## 二、决策点

Localization 内部记账（表驻留/槽位镜像/代际槽等内部分配）MemTag 归属——是否借既有 Tag 或新增 Tag（ARB-D06 枚举递增）。

## 三、候选方案（详设 §9 全文转录）

- **候选方案（A）**：借 Tag=Temp——**已被人工决议 R-ARB-6+S-ARB-5 否决，先例路径关闭**。
- **候选方案（B）**：借 Tag=Asset（表内容当资源驻留口径延伸）——**语义失配**（Asset Tag 为资源管线账本，表生命周期由激活/退役契约驱动，不随 Asset LRU）。
- **候选方案（C）**：**新增 Tag=Localization**（ARB-D06 枚举递增，先例 R-ARB-6 流程成熟）——**实际候选面已收窄至 C**（UE 对标 LLM tag 子系统独立注册支持 C）。
- **guardian 建议**：与既有各模块 MemTag 候选（animation/input/audio/ui/network/profiler/navigation 共七候选）**同批一次性 ARB-D06 决议**——本工单入列后候选集**由七项增为八项**（NV-ARB-2 七候选基础上顺延；NV-ARB-2 原文 = "与 AN-ARB-3/IN-ARB-3/AU-ARB-4/UI-ARB-4/NW-ARB-2/PF-ARB-1 六候选同批" 列举 + Navigation 自身 = 合计七候选，教训②自查：先例原文不存在"八候选同批"表述，引述以原文为准）。
- **默认表述 = 待仲裁不预设**。

## 四、UE 对标与候选路线

- **UE 对标预判**（guardian UE 参照判定承担，ue-arch-reference 代理不可用降级，2026-11-28）：**UE LLM tag 子系统独立注册**——独立 Tag 通道同构，支持候选 C。
- **候选路线**：① 裁 C 新增 Tag=Localization（随八候选同批一次性 ARB-D06）；② 人工另择路径（借既有 Tag 已两条关闭/失配，重新开题须给出新依据）；③ 决议后由 Core/04/YAML 侧按 ARB-D06 流程回填，本目录仅登记。

## 五、触碰面与编码时点约束

- **触碰面**：MemTag v1.1 枚举冻结面（04 §1.1 / Core §2.3）——**走新增值通道（ARB-D06），不触碰既有枚举值**。
- **waiting-arbitration 口径**：落定前不预设 Tag 归属；详设无 MemTag 新值自行写入。
- **编码时点约束**：裁决落定前禁止 Localization 叶子实现触碰 MemTag 冻结面（暂以既有通用记账口径承接，落定后按决议回填）。

## 六、判定来源

来源 = localization 详设 §9；评审记录 = R1 通过 / R2 核销（P2-4 引述勘误）/ R2b 点位复核通过；UE 对标预判 = guardian UE 参照判定（ue-arch-reference 代理不可用降级承担）；先例状态核对 = R-ARB-6+S-ARB-5 已决议否决借 Temp（PF-ARB-lessons 教训②）；决议来源 = 待人工输入（八候选同批 ARB-D06）。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| localization | 2026-11-28 | 详设评审通过后归档待人工仲裁（MemTag 记账归属：A 借 Temp 已被 R-ARB-6+S-ARB-5 否决先例关闭、B 借 Asset 语义失配、候选面收窄至 C=新增 Tag=Localization；入列后候选集由七项增为八项，建议八候选同批一次性 ARB-D06） | engine-architecture-guardian 评审提取（2026-11-28）；决议来源=待人工输入 |
