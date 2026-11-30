# ST-ARB-4 · Asset 派发入口形态（类型擦除入口/流式分块入口）—— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决（工单交 Asset 侧，Streaming 侧不自行裁决）。
> 来源：docs/streaming_module_detailed_design.md §9（v1.1）。评审记录：R1 评审【通过】（P2×4 + 建×3）+ R2 修订复核【通过】（R2 核销项零改动本工单口径）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，对标由 guardian UE 参照判定承担（泛化通道同构偏候选 A，FAsyncLoadingThread 泛化通道口径）；本工单触碰 Asset 契约面增补申请（API-R03 跨模块接口增补），维持 waiting-arbitration 口径。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | ST-ARB-4 |
| 模块 | Streaming（工单交 Asset 侧） |
| 标题 | Asset 派发入口形态（类型擦除入口/流式分块入口） |
| 状态 | 【待人工仲裁】未决议（工单交 Asset 侧，不自行裁决；回填前 Streaming 派发面不视为可编码） |
| 涉及规约 | Asset 详设 §2.2/§2.3 / API-R03（跨模块接口增补）/ Asset 既有 v1-frozen 加载契约面（本单为增补申请非修改申请） |
| 关联 | NW-ARB-4/IN-ARB-10 同构（跨模块接口增补工单，Core/对应侧回填完成前不视为可编码）；教训③四处核实面实证 |

## 二、决策点

Streaming 调度层泛化派发所需的 Asset 契约面增补——Asset 公共契约面当前仅有类型参数化 Load\<T\>。**已核实（教训③四处核实面：Asset 详设对应章节 + 04 通道表 + THR-R06 allowed_dirs + banned_edges 可达性）**：**类型擦除异步加载入口当前不存在**——Asset 契约面增补 = 跨模块接口增补工单。

## 三、候选方案（详设 §9 全文转录）

- **候选方案（A）**：Asset 增补类型擦除异步加载入口（Asset §2.2/§2.3 面增补，**回填前 Streaming 派发面不视为可编码**——NW-ARB-4/IN-ARB-10 同构时点约束）。
- **候选方案（B）**：DispatchPlan 值语义输出、上层经 Asset Load\<T\> 执行 + 句柄回灌跟踪（零 Asset 契约面增补，代价 = 派发执行责任上移、跟踪面多一跳）。
- **流式分块加载入口**（分块资产渐进加载）若确需，并入本单一并提请 Asset 侧裁决；详设不预设形态、不虚构设施。

## 四、UE 对标与候选路线

- **UE 对标预判**（guardian UE 参照判定承担，ue-arch-reference 代理不可用降级，2026-11-28）：**UE FAsyncLoadingThread 泛化通道同构偏候选 A**——泛化异步加载请求通道不限定类型参数化形态，与 Asset 增补类型擦除异步入口方向同构；对标预判仅支持方向、不构成裁决。
- **候选路线**：① 裁 A Asset 侧增补类型擦除异步加载入口（+流式分块入口一并裁决），回填前 Streaming 派发面不可编码；② 裁 B DispatchPlan 值语义输出 + 上层执行 + 句柄回灌（零 Asset 契约面增补）；③ 由 Asset 侧与人工裁决，本目录仅登记。

## 五、触碰面与编码时点约束

- **触碰面**：Asset 既有 v1-frozen 加载契约面零修改（本单为**增补申请非修改申请**，裁决权在 Asset 侧与人工）；若裁 A，回填面 = Asset 详设 §2.2/§2.3。
- **waiting-arbitration 口径**：工单交 Asset 侧，不自行裁决；不虚构跨模块设施（详设全文零"经 Asset 类型擦除入口"实现表述）。
- **编码时点约束**：**回填前 Streaming 派发面不视为可编码**（NW-ARB-4/IN-ARB-10 同构时点约束）；裁 B 落定前同理不预设派发执行形态。

## 六、判定来源

来源 = streaming 详设 §9；评审记录 = R1 通过（P2×4 + 建×3）/ R2 核销；UE 对标预判 = guardian UE 参照判定（ue-arch-reference 代理不可用降级承担，FAsyncLoadingThread 泛化通道同构偏 A）；实证记录 = 类型擦除入口在 Asset 契约面不存在（教训③四处核实面，2026-11-28）；决议来源 = 待人工输入（Asset 侧裁决 + 人工确认）。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| streaming（工单交 asset 侧） | 2026-11-28 | 详设评审通过后归档待人工仲裁（类型擦除异步加载入口在 Asset 契约面不存在——教训③四处核实面实证属实；A=Asset 增补类型擦除异步入口+流式分块入口，回填前派发面不视为可编码（NW-ARB-4/IN-ARB-10 同构，工单交 Asset 侧）vs B=DispatchPlan 值语义输出+上层执行+句柄回灌） | engine-architecture-guardian 评审提取（2026-11-28）；决议来源=待人工输入（Asset 侧裁决 + 人工确认） |
