# ST-ARB-2 · Streaming 内部记账 MemTag 归属 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/streaming_module_detailed_design.md §9（v1.1）。评审记录：R1 评审【通过】（P2×4 + 建×3）+ R2 修订复核【通过】（R2 核销项零改动本工单口径）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担（UE 对标预判：LLM tag 子系统独立注册支持候选 C）；本工单触碰 MemTag v1.1 枚举冻结面（04 §1.1/Core §2.3/MEM-R01），走 ARB-D06 新增值通道，维持 waiting-arbitration 口径。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | ST-ARB-2 |
| 模块 | Streaming |
| 标题 | Streaming 内部记账 MemTag 归属 |
| 状态 | 【待人工仲裁】未决议（设计文档默认表述 = 待仲裁不预设，不构成裁决） |
| 涉及规约 | MemTag v1.1 枚举冻结面（04 §1.1/Core §2.3）/ MEM-R01 / ARB-D06（枚举递增通道） |
| 关联 | 先例 = R-ARB-6+S-ARB-5（人工已决议否决借 Tag=Temp，流程先例）；同批候选 = AN-ARB-3/IN-ARB-3/AU-ARB-4/UI-ARB-4/NW-ARB-2/PF-ARB-1/NV-ARB-2/LC-ARB-2（八候选）+ 本单（第九候选） |

## 二、决策点

Streaming 内部记账 MemTag 归属——记账 Tag 走新增 Tag=Streaming 通道（ARB-D06 枚举递增）还是借既有 Tag。

## 三、候选方案（详设 §9 全文转录）

- **候选（A）**：借 Tag=Temp——**已被人工决议 R-ARB-6+S-ARB-5 否决（先例路径关闭）**。
- **候选（B）**：借 Tag=Asset——语义失配（Streaming 为调度层非资源管线账本主体，且与 Asset 自身记账混淆）。
- **候选面收窄至（C）**：新增 Tag=Streaming（ARB-D06 枚举递增，先例 R-ARB-6 流程成熟；UE 对标 LLM tag 子系统独立注册支持 C）——**实际候选面收窄至 C，本单为第九候选**。
- **guardian 建议**：与既有八候选（AN-ARB-3/IN-ARB-3/AU-ARB-4/UI-ARB-4/NW-ARB-2/PF-ARB-1/NV-ARB-2/LC-ARB-2）同批一次性 ARB-D06 决议——**序尾并入不破坏同批结构**。

## 四、UE 对标与候选路线

- **UE 对标预判**（guardian UE 参照判定承担，ue-arch-reference 代理不可用降级，2026-11-28）：**UE LLM tag 子系统独立注册**——新增 tag 不借道既有分类，与候选 C 新增 Tag=Streaming 口径同构兼容。
- **候选路线**：① 裁 C 新增 Tag=Streaming（建议与八候选同批一次性 ARB-D06，序尾并入）；② A/B 借道候选已被人工决议/语义评估关闭，不复提。

## 五、触碰面与编码时点约束

- **触碰面**：MemTag v1.1 既有枚举值**零触碰**（走 ARB-D06 新增值通道）；落定后回填面 = 04 §1.1 / Core §2.3 / engine_rules.yaml（随 ARB-D06 执行）。
- **waiting-arbitration 口径**：裁决落定前禁止 Streaming 叶子实现触碰 MemTag 冻结面（同批候选 AU-ARB-4/UI-ARB-4 编码时点约束同构口径）。
- **编码时点约束**：裁 C 后同批 ARB-D06 修订落账前，Streaming 叶子暂以 GeneralHeap 预分配/FrameArena 边界内承接（同 UI-ARB-4 暂行口径）。

## 六、判定来源

来源 = streaming 详设 §9；评审记录 = R1 通过（P2×4 + 建×3）/ R2 核销；UE 对标预判 = guardian UE 参照判定（ue-arch-reference 代理不可用降级承担）；决议来源 = 待人工输入（建议与八候选同批一次性 ARB-D06 决议）。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| streaming | 2026-11-28 | 详设评审通过后归档待人工仲裁（MemTag 记账归属候选面收窄至 C=新增 Tag=Streaming，第九候选；guardian 建议与既有八候选⑪~⑱同批一次性 ARB-D06 决议，序尾并入不破坏同批结构） | engine-architecture-guardian 评审提取（2026-11-28）；决议来源=待人工输入（同批 ARB-D06 决议） |
