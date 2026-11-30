# NW-ARB-3 · 传输后端形态与第三方依赖 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/network_module_detailed_design.md §9（v1.1）。评审记录：R1 评审【通过】+ R2 修订复核【通过】。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担（UE 对标预判：自研 PacketDriver 同构兼容）；本工单触碰 DEP-R08/ARB-D01 白名单面，维持 waiting-arbitration 口径。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | NW-ARB-3 |
| 模块 | Network |
| 标题 | 传输后端形态与第三方依赖 |
| 状态 | 【待人工仲裁】未决议（设计文档默认表述不构成裁决） |
| 涉及规约 | DEP-R08（第三方库白名单）/ ARB-D01 / §5 ProtocolMismatch 行 / §7 帧格式 v1-frozen 面 |
| 关联 | 拥塞控制归属（R2/建-3 登记：拥塞控制属传输层 internal 实现面，策略选择随本工单落定）；运行时协议版本协商策略（§7 v1 不做）随本工单一并裁决 |

## 二、决策点

传输后端形态（TransportType = Udp / Tcp / Loopback）与第三方依赖取舍；运行时协议版本协商策略随本工单一并裁决。

## 三、候选方案（详设 §9 全文转录）

- **候选方案（A，设计文档默认表述）**：UDP 可靠层自研 + TCP + Loopback 三形态——与 DEP-R08/ARB-D01 白名单面**默认无冲突**（自研不引入第三方依赖；拥塞控制随 A 归传输层 internal 自研面）。
- **候选方案（B）**：仅 TCP 起步——可靠通道简化为流封装，**UnreliableLatest 语义受限**（简化代价留档）。
- **候选方案（C）**：引入第三方网络库——**触 DEP-R08 / ARB-D01 白名单面，须另立工单独立仲裁**，本工单不承接其裁决。

## 四、UE 对标与候选路线

- **UE 对标预判**（guardian UE 参照判定承担，ue-arch-reference 代理不可用降级，2026-11-28）：**UE 自研 PacketDriver（UNetDriver/UDPPacketDriver）同构兼容**——UE 网络传输面为自研，与方案 A 同构。
- **候选路线**：① 对齐 UE 方案 A（自研三形态，规约侧零修订）；② 方案 B 仅 TCP 简化（UnreliableLatest 语义受限登记）；③ 方案 C 第三方库白名单另立工单（DEP-R08/ARB-D01 独立仲裁，非本单范围）。
- **协议魔数/版本不匹配路径**（§5）：ProtocolMismatch（致命级）→ 该连接立即断开迁移 Dropped；不做运行时协议协商降级（版本协商策略随本工单裁决）。

## 五、触碰面与编码时点约束

- **触碰面**：方案 C 触 DEP-R08/ARB-D01 第三方库白名单面（须独立仲裁工单）；方案 A/B 均不触白名单面，但后端形态取舍影响 §2.1 NetworkConfig（fragMax/mtuBytes 等 v1-evolving 字段语义）与 §7 线上帧格式 v1-frozen 面的演进路径。
- **waiting-arbitration 口径**：触碰 DEP-R08/ARB-D01 宪法面（第三方依赖白名单），超出可对标放行范围，维持 waiting-arbitration 登记口径；设计文档默认表述（Udp 可靠层自研 + TCP + Loopback）不构成裁决。
- **编码时点约束**：裁决落定前禁止 Network 叶子实现触碰 DEP-R08/ARB-D01 白名单面（不得引入任何第三方网络库）；拥塞控制策略实现随裁决形态落定（归 internal 面，与 §1.2"不做网络模拟高级面"测试注入器不同域，不构成禁项）。

## 六、判定来源

来源 = network 详设 §9；评审记录 = R1 通过 / R2 核销；UE 对标预判 = guardian UE 参照判定（ue-arch-reference 代理不可用降级承担）；guardian 初判 = 方案 C 触 DEP-R08/ARB-D01 白名单面须另立工单，待人工输入。决议来源 = 待人工输入。

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| network | 2026-11-28 | 详设评审通过后归档待人工仲裁（方案 C 引入第三方网络库触 DEP-R08/ARB-D01 白名单面，须另立工单独立仲裁） | engine-architecture-guardian 评审提取（2026-11-28）；决议来源=待人工输入 |
