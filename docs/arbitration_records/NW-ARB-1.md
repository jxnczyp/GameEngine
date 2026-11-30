# NW-ARB-1 · 收发执行面线程归属 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/network_module_detailed_design.md §9（v1.1）。评审记录：R1 评审【通过】+ R2 修订复核【通过】（R2 核销项零改动本工单口径）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担（UE 对标预判：FSocket 独立 IO 线程同构兼容）；本工单触碰存量冻结面（THR-R06 豁免面），维持 waiting-arbitration 口径。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | NW-ARB-1 |
| 模块 | Network |
| 标题 | 收发执行面线程归属 |
| 状态 | 【待人工仲裁】未决议（设计文档默认表述不构成裁决） |
| 涉及规约 | THR-R06 / Core §2.7 JobQueue / C-ARB-6（IO 线程先例口径=资源模块自建） |
| 关联 | NW-ARB-4（socket 能力获取面） |

## 二、决策点

收发执行面（socket 收发/分片打包/心跳计时）线程归属：收发执行面不对外暴露（internal 线程面，§4.2），其线程创建权与执行载体须裁决。**C-ARB-6"资源模块自建"先例口径是否适用 Network 须随本工单裁决——Network 非资源模块，自建与 THR-R06"游戏系统不得自行 std::thread"的字面豁免关系需确认。**

## 三、候选方案（详设 §9 全文转录）

- **候选方案（A，设计文档默认表述，waiting-arbitration 口径）**：模块自建专用收发线程——收发执行面独立线程、与帧循环解耦（每 tick 1/tickRateHz）；**C-ARB-6 口径是否适用 Network 须随本工单裁决**——Network 非资源模块，自建与 THR-R06"游戏系统不得自行 std::thread"的字面豁免关系需确认（A 自建触 THR-R06 allowed_dirs 字面 [AUTO]，需机读规则修订）。
- **候选方案（B）**：Job System Background 提交——需 tick 级周期 Job + socket 阻塞面的 Job 语义豁免评估。
- **候选方案（C）**：Core 统一创建租借——方案 B 若成立则需修订机读规则 THR-R06 allowed_dirs，C-ARB-6 同构路径。

**先例不适登记**：C-ARB-6"资源模块自建"先例（Core 给配额、资源模块自建 IO 线程）**不适用 Network**——Network 非资源模块，该先例豁免路径不可直接援引，须本工单裁决确认豁免关系。

## 四、UE 对标与候选路线

- **UE 对标预判**（guardian UE 参照判定承担，ue-arch-reference 代理不可用降级，2026-11-28）：**UE FSocket 独立 IO 线程同构兼容**（UNetDriver 独立收发执行面与帧循环解耦同构）。
- **候选路线**：① 对齐 UE 方案 A（修订 allowed_dirs 增补 Network 收发线程——走 ARB-D06 修订机读规则 THR-R06 allowed_dirs）；② 折中方案 B（Job 形态 + socket 阻塞面 Job 语义豁免登记）；③ 维持方案 A 自研自建形态不变（规约侧修订留待统一裁决窗口）。

## 五、触碰面与编码时点约束

- **触碰面**：方案 A 触 THR-R06 allowed_dirs 机读面（[AUTO] 字面，须 ARB-D06 修订）；方案 B 依赖 Core §2.7 JobQueue 周期 Job 语义 + 阻塞豁免；方案 C 依赖 Core 线程创建权面。
- **waiting-arbitration 口径**：触碰存量冻结面，设计文档默认表述（落定前 §4.2 收发执行面按方案 A 表述）不构成裁决。
- **编码时点约束**：裁决落定前禁止 Network 叶子实现触碰对应冻结面（线程创建 / THR-R06 allowed_dirs / Job 阻塞豁免登记）；§4.2 收发执行面启动（落定前按默认表述登记）、§4.4 排空细节随裁决形态调整。

## 六、判定来源

来源 = network 详设 §9；评审记录 = R1 通过 / R2 核销；UE 对标预判 = guardian UE 参照判定（ue-arch-reference 代理不可用降级承担）；guardian 初判 = 触 THR-R06 冻结面 + C-ARB-6 先例适用性未决，待人工输入。决议来源 = 待人工输入。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| network | 2026-11-28 | 详设评审通过后归档待人工仲裁（方案 A 触 THR-R06 allowed_dirs 字面 [AUTO]；C-ARB-6"资源模块自建"先例不适用 Network，须人工确认豁免关系） | engine-architecture-guardian 评审提取（2026-11-28）；决议来源=待人工输入 |
