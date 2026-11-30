# NV-ARB-2 · Navigation 内部记账 MemTag 归属 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/navigation_module_detailed_design.md §9（v2.0）。评审记录：R1 评审【通过】+ R2 修订复核【通过】（R2 核销项零改动本工单口径）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担（UE 对标预判：LLM tag 子系统独立注册支持候选 C）；本工单触碰 MemTag v1.1 枚举冻结面，维持 waiting-arbitration 口径。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | NV-ARB-2 |
| 模块 | Navigation |
| 标题 | Navigation 内部记账 MemTag 归属 |
| 状态 | 【待人工仲裁】未决议（设计文档默认表述 = 待仲裁不预设，不构成裁决） |
| 涉及规约 | MemTag v1.1 枚举冻结面（04 §1.1 / Core §2.3）/ MEM-R01 / ARB-D06（枚举递增修订授权通道） |
| 关联 | R-ARB-6+S-ARB-5（借 Tag=Temp 否决先例）；⑪AN-ARB-3 / ⑫IN-ARB-3 / ⑬AU-ARB-4 / ⑭UI-ARB-4 / ⑮NW-ARB-2 / ⑯PF-ARB-1（同批 ARB-D06 候选组） |

## 二、决策点

Navigation 内部记账（几何输入拷贝缓冲/网格常驻内存等分配归属，§3.1 BuildRecord.copyBuffer / §6 预算面 Tag 归属）使用哪个 MemTag。**MemTag v1.1 枚举为冻结面**，任何新增值须走 ARB-D06 枚举递增通道；落定前详设不写任何"借既有 Tag"默认口径。

## 三、候选方案（详设 §9 全文转录）

- **候选方案（A）**：借 Tag=Temp——**已被人工决议 R-ARB-6+S-ARB-5 否决（先例路径关闭）**。
- **候选方案（B）**：借 Tag=Asset（烘焙产物当资源驻留口径延伸）——语义失配（Asset Tag 为资源管线账本，网格实例生命周期不随 Asset LRU）。
- **实际候选面收窄至（C）**：新增 Tag=Navigation（ARB-D06 枚举递增，先例 R-ARB-6 流程成熟；UE 对标 LLM tag 子系统独立注册支持 C）。
- **guardian 建议**：与⑪AN-ARB-3/⑫IN-ARB-3/⑬AU-ARB-4/⑭UI-ARB-4/⑮NW-ARB-2/⑯PF-ARB-1 六候选同批一次性 ARB-D06 决议（本单为第七候选，合并递增降低枚举递增次数）。

**先例关闭登记**：A 借 Tag=Temp 已被人工决议 R-ARB-6+S-ARB-5 否决，后续同类"借 Temp 记账"权衡直接引用该决议，不重复仲裁。

## 四、UE 对标与候选路线

- **UE 对标预判**（guardian UE 参照判定承担，ue-arch-reference 代理不可用降级，2026-11-28）：**UE LLM tag 子系统支持独立注册 tag**（LLM_TAG 面按子系统独立登记），支持候选 C。
- **候选路线**：① 走 ARB-D06 新增 Tag=Navigation（与六候选同批一次性决议）；② 人工改判其他形态（须给出与 R-ARB-6+S-ARB-5 否决先例及 MEM-R01 的相容性说明）。

## 五、触碰面与编码时点约束

- **触碰面**：MemTag v1.1 枚举冻结面（04 §1.1/Core §2.3）——走 ARB-D06 新增值通道，不触碰既有枚举值。
- **waiting-arbitration 口径**：触碰存量冻结面，设计文档默认表述（Tag 归属待仲裁、面板按待仲裁口径呈现）不构成裁决。
- **编码时点约束**：裁决落定前禁止 Navigation 叶子实现触碰 MemTag 冻结面；§3.1 拷贝缓冲分配记账、§6 网格常驻 Tag 归属随裁决形态调整（落定前不预设借既有 Tag）。

## 六、判定来源

来源 = navigation 详设 §9；评审记录 = R1 通过 / R2 核销；UE 对标预判 = guardian UE 参照判定（ue-arch-reference 代理不可用降级承担）；先例 = R-ARB-6+S-ARB-5（借 Temp 否决，先例路径关闭）；决议来源 = 待人工输入（建议并入⑪~⑯七候选同批一次 ARB-D06）。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| navigation | 2026-11-28 | 详设评审通过后归档待人工仲裁（MemTag v1.1 冻结枚举面；候选面收窄至 C=新增 Tag=Navigation，借 Temp 已被 R-ARB-6+S-ARB-5 否决先例关闭；建议并入⑪~⑯七候选同批一次 ARB-D06） | engine-architecture-guardian 评审提取（2026-11-28）；决议来源=待人工输入 |
