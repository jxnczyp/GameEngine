# ST-ARB-3 · 流式调度线程归属 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/streaming_module_detailed_design.md §9（v1.1）。评审记录：R1 评审【通过】（P2×4 + 建×3）+ R2 修订复核【通过】（R2 核销项零改动本工单口径）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担（UE 对标预判：FStreamingManagerCollection::Tick Game tick 驱动支持候选 A）；本工单触碰 THR-R06 / 04 §2.1 / Core §1.2 三冻结面（若裁 B），维持 waiting-arbitration 口径。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | ST-ARB-3 |
| 模块 | Streaming |
| 标题 | 流式调度线程归属 |
| 状态 | 【待人工仲裁】未决议（默认表述 A = 零专属线程，不构成裁决） |
| 涉及规约 | THR-R06 / 04 §2.1 / Core §1.2（三冻结面）/ C-ARB-6（方向核对注记在档） |
| 关联 | 先例核对 = C-ARB-6（资源模块自建 IO 线程方向，不外溢）；PF-ARB-lessons 教训②（先例引用方向 + 适用域双一致）；同构工单 = AU-ARB-1/NW-ARB-1/PF-ARB-2/LC-ARB-3（线程归属类） |

## 二、决策点

流式调度线程归属——调度为轻量元数据操作，是否需要专属调度线程/Job 并行面。

## 三、候选方案（详设 §9 全文转录）

- **候选方案（A）**：零专属线程/零 Job，全部调度 [Game] tick 内（详设默认表述——调度为轻量元数据操作，预算 ≤0.1ms，无并行收益）。
- **候选方案（B）**：专属调度线程（触 THR-R06 allowed_dirs / 04 §2.1 线程角色 / Core §1.2 三冻结面，须 ARB-D06 修订）。
- **C-ARB-6 方向核对注记（PF-ARB-lessons 教训②自查）**：C-ARB-6 放行方向 = 资源模块自建 IO 线程，**Asset 是资源模块而 Streaming 不是**——该先例不外溢至本模块，详设零引用、零默认采纳；**B 方案若提请须独立举证，不以 C-ARB-6 为先例依据**。

## 四、UE 对标与候选路线

- **UE 对标预判**（guardian UE 参照判定承担，ue-arch-reference 代理不可用降级，2026-11-28）：**UE FStreamingManagerCollection::Tick 由 Game tick 驱动**——流式管理器在 world tick 内逐管理器更新，零专属流式调度线程，与候选 A 同构兼容，支持方案 A。
- **候选路线**：① 裁 A 零专属线程全 [Game] tick（UE 同构 + 预算 ≤0.1ms 无并行收益）；② 裁 B 专属调度线程须独立举证并走 ARB-D06 修订三冻结面（不以 C-ARB-6 为先例）。

## 五、触碰面与编码时点约束

- **触碰面**：A 口径零触碰（零专属线程/零 Job，无 THR/04/Core 面改动）；B 口径触 THR-R06 allowed_dirs / 04 §2.1 线程角色定义 / Core §1.2 三冻结面，须 ARB-D06 修订。
- **waiting-arbitration 口径**：默认表述 A 零触碰面，不构成裁决；B 若提请须独立举证并走人工仲裁。
- **编码时点约束**：裁 A 前后本模块线程面均按 [Game] tick 落位；裁 B 落定（ARB-D06 修订完成）前禁止 Streaming 叶子自建调度线程。

## 六、判定来源

来源 = streaming 详设 §9；评审记录 = R1 通过（P2×4 + 建×3）/ R2 核销；UE 对标预判 = guardian UE 参照判定（ue-arch-reference 代理不可用降级承担，FStreamingManagerCollection::Tick 同构支持 A）；决议来源 = 待人工输入（B 提请须独立举证，不以 C-ARB-6 为先例）。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| streaming | 2026-11-28 | 详设评审通过后归档待人工仲裁（默认 A=零专属线程全 [Game] tick 零触面，UE FStreamingManagerCollection::Tick 同构；B 触 THR-R06/04 §2.1/Core §1.2 三冻结面须独立举证，不以 C-ARB-6 为先例——方向核对注记在档：Asset 是资源模块、Streaming 不是） | engine-architecture-guardian 评审提取（2026-11-28）；决议来源=待人工输入 |
