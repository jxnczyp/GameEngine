# NW-ARB 放行工单批量对标归档（NW-ARB-5 / 6 / 7）

> 归档性质：**对标放行归档**（非人工仲裁，无冲突项）。network 顶层详设（docs/network_module_detailed_design.md，v1.1）经 engine-architecture-guardian R1 评审【通过】+ R2 修订复核【通过】后，§9 工单中对标兼容条目在本文件逐条登记放行结论。
>
> **流程降级记档（沿用）**：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担（ISocketSubsystem / UNetDriver 连接通道模型对标兼容；拥塞控制归传输层 internal，降级原因：对标代理不可用，2026-11-28）。对标冲突兜底路径维持 waiting-arbitration 口径不变。
>
> **最高硬红线全程守住**：零自动实体复制 / 零快照同步 / 零 ecs·scene 引用；DEP-R10 合规。
>
> **叶子拆分前置禁令（module-splitter 发单必附）**：UE 复制层——FRepLayout / ReplicationGraph / 快照复制体系——为 **DEP-R10 禁止对标面**；network 叶子拆分发单时必须附带该前置禁令，禁止收口 Agent 以 UE 复制层为对标依据。
>
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。待人工仲裁条目（NW-ARB-1/2/3/4）另见同目录 NW-ARB-1.md / NW-ARB-2.md / NW-ARB-3.md / NW-ARB-4.md；批处理工单（NW-ARB-8/9）另见同目录 NW-ARB-batch.md。

## 一、工单来源与评审记录

| 项 | 内容 |
|---|---|
| 工单来源 | docs/network_module_detailed_design.md §9（NW-ARB-1~9 随评审提取） |
| 评审记录 | R1 评审【通过】（engine-architecture-guardian，附 P2×4 + 建议项×4）；R2 修订复核【通过】（核销 P2-1 分片阈值统一口径 / P2-2 排空双口径收口 / P2-3 §1.3 NW-ARB-9 口径勘误 / P2-4 pipeline_status 漏记登记批处理附带项；建-1~建-4 逐项核销） |
| 对标执行 | engine-architecture-guardian UE 参照判定（ue-arch-reference 代理不可用，降级承担） |
| 归档日期 | 2026-11-28 |

## 二、放行工单逐条登记（3 条）

### NW-ARB-5 · 接收通道形态

| 项 | 内容 |
|---|---|
| 决策点 | 接收通道形态（§2.3 / API-R05）：A=轮询拉取 PollMessages vs B=事件推送 vs C=混合（状态事件走总线 + 消息走轮询） |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。**A 轮询拉取 = 唯一排空点 PollMessages**（R2/P2-2 后口径：App 于 Update 后同帧调用、传入 arena 排空消费，Update 仅做 recvQueueDepth 水位统计 + 状态机推进，不做消息搬运；与帧节拍对齐、零事件风暴风险）；**B 事件推送已排除**——违背 Core 单帧 ≤1000 事件告警口径的高频面，且 Event payload 帧末契约与网络缓冲生命周期耦合；C 混合为 A 的补充说明（现状形态）；叶子期落定 |
| 放行依据 | R2/P2-2 排空双口径收口后全文唯一（§2.1/§2.3/§3.2/§3.4/§4.2/§4.3/§5/§6/§8 同步）；B 违 Core 事件总线高频面口径已排除留档；UE 连接通道模型对标兼容（UNetDriver 连接通道拉取式消费同构） |

### NW-ARB-6 · 加密/压缩/大厅级扩展归属

| 项 | 内容 |
|---|---|
| 决策点 | 加密/压缩/大厅级扩展归属（职责口径 01 §2"网络传输与会话管理"/ 硬约束 8）：A=v1 不做仅登记 vs B=预留加密 Hook 接口位 |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。A 默认：v1 不做，仅登记防自行实现（通道加密 TLS/DTLS 选型落地、载荷压缩、大厅/匹配/房间业务均属扩权项，确需时走职责边界修订仲裁）；B 接口占位亦属 API 面扩张，保守不做 |
| 放行依据 | 职责口径内零扩权；防自行实现登记落位（§1.2 禁项：不做加密协议选型落地、不做大厅/匹配/房间业务）；**触发时须人工确认扩权**——任何一项确需实现时走职责边界修订仲裁，不自行实现 |

### NW-ARB-7 · 会话/连接抽象对称性

| 项 | 内容 |
|---|---|
| 决策点 | 会话/连接抽象对称性（§2.2 / 职责口径）：A=C/S 双角色显式 vs B=对称 Peer 抽象 vs C=A 基础上预留 Peer 统一视图 |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。**A C/S 显式分列**（Listen/Connect API 分列，状态机单权威清晰，设计文档默认表述）；C 对称 Peer 抽象以 **v1-evolving 零签名改动预留**通道登记（消除 Listen/Connect 分叉的统一端点模型不触 v1-frozen 签名面）；B 直改 v1-frozen 签名面须在叶子拆分前人工落定，非本单放行范围 |
| 放行依据 | A 不触任何冻结面；C 走 v1-evolving 只增通道零签名改动；UE UNetDriver 连接通道模型对标兼容（Client/Server 连接形态同构） |

## 三、放行汇总表

| 工单 | 决策点 | 判定 | 放行依据（要点） |
|---|---|---|---|
| NW-ARB-5 | 接收通道形态 | ✅ ① 放行 | A 轮询拉取 = 唯一排空点 PollMessages（R2/P2-2 口径）；B 事件推送违 Core 单帧 ≤1000 事件告警口径已排除；叶子期落定 |
| NW-ARB-6 | 加密/压缩/大厅级扩展归属 | ✅ ① 放行 | A v1 不做、登记防自行实现；触发时须人工确认扩权（职责边界修订仲裁） |
| NW-ARB-7 | 会话/连接抽象对称性 | ✅ ① 放行 | A C/S 显式分列；C 对称 Peer 抽象 v1-evolving 零签名改动预留；B 签名面改动须叶子拆分前人工落定 |

> 复用口径：后续收口 Agent 遇同类权衡（接收通道轮询/推送取舍 / 加密压缩大厅类扩展职责归属 / C-S 与对称 Peer 抽象取舍）可直接引用本文件对应条目，避免重复对标 UE、重复人工仲裁。**注意：任何以 UE 复制层（FRepLayout/ReplicationGraph/快照复制）为对标依据的引用一律无效**——该体系为 DEP-R10 禁止对标面。

## 四、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| network | 2026-11-28 | 详设 R1 通过 + R2 修订复核通过后，3 条工单对标放行归档（NW-ARB-5/6/7） | engine-architecture-guardian UE 参照判定（ue-arch-reference 代理不可用降级承担，2026-11-28）；对标放行，非人工仲裁 |
