# AU-ARB-4 · Audio 内部记账 MemTag 归属 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/audio_module_detailed_design.md §9（v1.1）。评审记录：R1 评审【通过】+ R2 修订复核【通过】（R2 核销项 P2-5 为本工单补编码时点约束；R2 候选面收窄仅为信息登记，不构成裁决）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担（UE 对标：LLM tag 子系统独立注册口径支持方案 C）；本工单触碰 MemTag v1.1 枚举冻结面，维持 waiting-arbitration 口径。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | AU-ARB-4 |
| 模块 | Audio |
| 标题 | Audio 内部记账 MemTag 归属 |
| 状态 | 【待人工仲裁】未决议（设计文档默认表述不构成裁决） |
| 涉及规约 | MemTag v1.1 枚举冻结面（04 §1.1）/ MEM-R01 |
| 关联 | IN-ARB-3 / AN-ARB-3（三模块 Tag 增补同构工单，guardian 建议同批仲裁） |

## 二、决策点

Audio 启动期一次性预分配面（voice 池 + 命令 SPSC 环形存储 + 回写 MPSC 环形存储 + clip 表，详设 §3.2）的 MemTag 记账归属。

## 三、候选面（详设 §9 转录 + R2 收窄登记）

- **候选方案（A）**：借 Tag=Temp——**已被人工决议 R-ARB-6+S-ARB-5 明确否决，先例路径关闭**（IN-ARB-3 同判），候选面关闭。
- **候选方案（B）**：借 Tag=Asset（PCM 驻留口径延伸）——但 voice 池/队列非资源数据，**语义不匹配**，倾向排除。
- **候选方案（C）**：新增 Tag=Audio（ARB-D06 枚举递增，先例 = R-ARB-6 流程成熟；UE LLM tag 按子系统独立注册口径支持）——**R2 候选面收窄至 C**，走 ARB-D06 v1.2 递增（收窄仅为信息登记，不构成裁决）。

## 四、UE 对标与 guardian 建议

- **UE 对标**：UE LLM tag 按子系统独立注册口径**支持 C**（新增 Tag=Audio 独立注册）。
- **guardian 建议**：与 IN-ARB-3 / AN-ARB-3 **三模块 Tag 增补同批一次性 ARB-D06 处理，降低枚举递增次数**（建议仅为仲裁组织方式建议，不构成裁决）。

## 五、触碰面与编码时点约束

- **触碰面**：MemTag v1.1 枚举冻结面（04 §1.1），方案 C 须走 ARB-D06 修订窗口（枚举递增）。
- **waiting-arbitration 口径**：设计文档默认表述（叶子记账面暂以 GeneralHeap 预分配的边界内表述承接）不构成裁决。
- **编码时点约束（R2 P2-5 补录，IN-ARB-5 口径同构）**：裁决落定前禁止 Audio 叶子实现触碰对应冻结面（MemTag v1.1 枚举，含新增 Tag=Audio 的枚举递增）；叶子记账面暂以 GeneralHeap 预分配的边界内表述承接，随裁决改写。

## 六、判定来源

来源 = audio 详设 §9；评审记录 = R1 通过 / R2 核销（P2-5 补编码时点约束；候选面收窄至 C）；UE 对标 = guardian UE 参照判定（ue-arch-reference 代理不可用降级承担）；guardian 初判 = 触 MemTag 冻结面，待人工输入。决议来源 = 待人工输入。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| audio | 2026-11-28 | 详设评审通过后归档待人工仲裁（方案 C 触 MemTag v1.1 枚举冻结面，须 ARB-D06 v1.2 递增；A 已被 R-ARB-6+S-ARB-5 否决，B 语义失配） | engine-architecture-guardian 评审提取（2026-11-28）；决议来源=待人工输入 |
