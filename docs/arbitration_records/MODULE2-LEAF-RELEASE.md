# MODULE2-LEAF-RELEASE · 新模块第二批叶子评审放行归档（ui 4 + profiler 6 + network 8 = 18 叶全通过）

> 后续裁决（2026-11-29）：PFA-T3 / PF-ARB-3 已按 1A 关闭。本文件保留当时的叶级评审结论，生效口径见 [09 裁决记录](../09_arbitration_decisions.md)。

> 归档性质：叶子评审放行归档（非人工仲裁）。本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档（由人或对应设计 Agent 修改）。
> 结论来源：engine-architecture-guardian 叶子评审（2026-11-29），本文件按评审结论照实转录，不做二次判断。
> 工单原文载体：各叶详设 §9（docs/ui/*、docs/profiler/*、docs/network/* 共 18 份叶子详设），放行结论不回写设计文档（回填归 module-designer）。

## 1. 批次信息

| 项 | 内容 |
|---|---|
| 批次范围 | 新模块第二批叶子评审（ui 4 叶 + profiler 6 叶 + network 8 叶 = 18 叶） |
| 评审结果 | 18 叶全部【通过】，无硬违规 |
| P2 核销项 | 3 项（P2-1/P2-2/P2-3，见 §3） |
| P3 项 | 1 项（P3-1 NW-7 裁剪方向未登记，登记类，见 §3） |
| 批处理 | PFF-T1 改判批处理 + P2-2/附加批处理 DEP-R10 pattern 增补（见 §5） |
| 叶内放行 | UI U1-1~U4-2（8 项）全放行；profiler PFA-T1/T2 + PFB/PFC/PFD/PFE 各单 + PFF-T2/T3 放行（16 项中 15 放行 + PFF-T1 批处理）；network NW-T1~T10（10 项）全放行 |
| waiting 维持 | PFA-T3 维持 PF-ARB-3 在档工单口径 waiting（见 §6） |
| 叶期复核通道 | NW-T6/T7 附 split_L1 待办⑥/③复核义务（裁决后叶内回填，无需重拆） |
| 工单实点计数（计数口径权威） | **UI 8 + PF 18 + NW 10 = 共 36**（各叶 §9 实点；既有模块级工单引用行——UI 各叶 UI-ARB-2/3/5/6/7/8/9 引用留档行、NW 各叶 NW-ARB-5/6/7 维持登记行——为关联登记不计实点）。任何计数口径差异复核以此为准 |
| 状态 | 【评审通过·放行】 |

## 2. 逐叶通过结论摘要（18 叶）

### ui 4 叶（全部通过，U1-1~U4-2 共 8 项全放行）

| 叶 | 放行项 | guardian 结论要点 |
|---|---|---|
| UI-1 ui_primitives | U1-1、U1-2 | U1-1 = A 维持 v1-frozen（编排层兜底闭环，B 触 v1-frozen 签名须 ARB-D06 留档不预设）；U1-2 = A 钳位求值（零查询面污染）。附带核销：本叶 §9 工单归属错写（P2-1，见 §3） |
| UI-2 graphic_lifecycle | U2-1、U2-2 | U2-1 = A 拷贝值面（禁持条款最稳，B 运行时护栏复杂度不成比例）；U2-2 = A 逐资源登记（与 Ensure/Release 幂等语义同构；B 为引用量万级以上演进项） |
| UI-3 layout_system | U3-1、U3-2 | U3-1 = A 帧 Arena（split_L1 落位口径优先，B 为零分配演进项、记账面变化须随 MemTag 审计同步）；U3-2 = A 本叶单点汇聚（Stats 语义单源）。附带核销：本叶 §9 工单归属错写（P2-1，见 §3） |
| UI-4 module_lifecycle | U4-1、U4-2 | U4-1 = A 唯一门面叶（AS-11 先例同构，A/B 均不触冻结面）；U4-2 = A 文档级登记表（B 涉 rules 机读面增补，随批处理通道提请不预设） |

### profiler 6 叶（全部通过；放行 15 项 + PFF-T1 批处理 + PFA-T3 waiting）

| 叶 | 分流 | guardian 结论要点 |
|---|---|---|
| PF-A prof_macros_contracts | PFA-T1、PFA-T2 放行；PFA-T3 waiting | PFA-T1 = A 独立 cache line（<5ns 人工硬约束②隔离优先，B 留内存审计告警时复评）；PFA-T2 = A 直接替身（扫描口径唯一化）；PFA-T3 三态③裁剪态展开口径 = **维持 PF-ARB-3 在档工单 waiting**（v1-frozen 宏语义面不预设，PF-ARB-lessons 教训②口径——未放行不写入默认采纳） |
| PF-B collection | PFB-T1~T3 放行 | T1 = A 槽项数组（高频路径零间接）；T2 = A per-thread 计数（诊断能力 + 热路径零额外原子操作）；T3 = A 统一容量（B 留溢出频发演进项） |
| PF-C aggregation_snapshot | PFC-T1~T3 放行 | T1 = A 注册序数组（256 上限内全程占优）；T2 = A 固定预分配（MEM-R05 稳态零分配硬约束，B 冲突不采纳留档）；T3 = A 代际戳断言（不触碰公开契约形态） |
| PF-D query_budget | PFD-T1~T3 放行 | T1 = **B 沿触发**（持续超线 600 帧 × N 项事件量不可接受；载荷 PerfBudgetBreach 为 v1-evolving 只增通道可承载，Event ABI 冻结面零触碰；载荷面变更随批确认）；T2 = A 交换点序列内联；T3 = A 零值空 span（详设 §5 已落口径，本行备选留档非重开项） |
| PF-E sampling_thread_lifecycle | PFE-T1~T3 放行 | T1 = A 混合策略（C 纯自旋与观测者效应 ≤2% 冲突留档排除倾向）；T2 = A 原子标志轮询（零 syscall 优先）；T3 = A 固定上限（关停序可预测性优先，固定值登记进回归基准） |
| PF-F export_chain | PFF-T2、PFF-T3 放行；PFF-T1 批处理 | PFF-T2 = A 单次持权一次组装（跨版本拼段破坏 §7 回读校验语义，B 留档排除倾向）；PFF-T3 = A v1 交付（B 为超限预留裁剪方向当前不启用）；PFF-T1 组装缓冲策略 = **改判批处理**（P2-3 与 split_L1 口径相反未标注对账义务，见 §3/§5，对账完成前不落定） |

### network 8 叶（全部通过，NW-T1~T10 共 10 项全放行）

| 叶 | 放行项 | guardian 结论要点 |
|---|---|---|
| NW-3 transport_contracts | NW-T1 | A 固定 20B 初值（v1-evolving 常量登记 + §8 golden 对账锁定；非冻结面叶期核定项） |
| NW-4 session_manager | NW-T2 | A 入口即校验（失败前移，与 MessageTooLarge 入口拒绝口径同构；冻结面零触碰）。行内 NW-ARB-7 维持登记为既有工单引用（不计实点） |
| NW-5 message_plane | NW-T3 | A 复用 ConnectionStateChanged reason 码 + Stats 布尔位（零新事件类型；B 留 v1-evolving 演进）。行内 NW-ARB-5 维持登记为既有工单引用 |
| NW-7 io_worker | NW-T4 | B 分桶轮转（tick 超时上界可控；A 留低连接数退化实现） |
| NW-6 wire_codec | NW-T5 | B 通用 + 硬件 CRC 加速双路径分文件（同叶内组织非重拆） |
| NW-8 reliability_layer | NW-T6、NW-T7、NW-T8 | T6 = A TCP 旁路重传计时保留幂等守卫（**附 split_L1 待办⑥叶期复核通道**——裁决后叶内回填，无需重拆）；T7 = A 窗口系数 = 2 初值（**附 split_L1 待办③叶期复核通道**；B/C 随压测数据回评）；T8 = B AIMD-lite（复用既有 rtt 采样，internal 面零冻结触碰） |
| NW-9 transport_backends | NW-T9 | A 一对一管道（确定性回放语义优先）。行内 NW-ARB-6 维持登记为既有工单引用 |
| NW-10 module_lifecycle | NW-T10 | A 本叶直调编排单点（Zone 落点集中）。行内 NW-ARB-5/6 维持登记为既有工单引用 |

其余各叶放行项均为登记倾向口径放行，方案对比照各叶 §9 原文留档；叶内实现演进走 internal 面，翻案触冻结面者走 ARB-D06。

## 3. P2 核销项 ×3 + P3 项 ×1（guardian 评审结论转录）

| # | 级别 | 内容 | 处置 |
|---|---|---|---|
| P2-1 | P2（核销） | UI-1/UI-3 两叶 §9 工单归属错写——0x000E 段回填承接方归属按 **UI-ARB-5 边界纠正**（UI-1/UI-3 行内批处理引用归位至 UI-ARB-5 承接口径，两叶不各自承载回填义务） | 核销；归属纠正随批处理通道执行（回填归 module-designer） |
| P2-2 | P2（核销） | DEP-R10 rules symbol_bans 机读条目缺省——network 拆分前置禁令（UE 复制层禁对标面，NW-ARB-release 前言发单约束）在 engine_rules.yaml symbol_bans 节无机读条目（在档仅 DEP-R04 vulkan 等条目），[AUTO] 强度未落地 | 核销转批处理：DEP-R10 pattern 增补入 engine_rules.yaml symbol_bans（与"附加批处理 = DEP-R10 pattern 增补"同一执行项，见 §5；回填归 module-designer） |
| P2-3 | P2（核销） | PFF-T1 与 split_L1 口径相反未标注对账义务——PFF-T1 当前设计（导出期一次性分配）与 split_L1 承接口径方向相反，且未标注对账义务 | 核销转批处理：PFF-T1 不放行、改判批处理（对账义务标注后叶内复核落定，见 §5） |
| P3-1 | P3（登记类） | NW-7 裁剪方向未登记——NW-7（io_worker）预留裁剪方向未按 split_L1 越界风险点口径登记 | 登记类意见：补登记（随批处理通道一并执行，非裁决项） |

## 4. 工单分流三清单（guardian 终态口径）

| 模块 | 放行 | 批处理 | waiting |
|---|---|---|---|
| ui | **U1-1~U4-2 全放行**（8 项：U1-1/U1-2/U2-1/U2-2/U3-1/U3-2/U4-1/U4-2） | 无新增（UI-ARB-3/UI-ARB-5 既有批处理引用留档） | 无 |
| profiler | PFA-T1、PFA-T2；PFB-T1~T3；PFC-T1~T3；PFD-T1~T3；PFE-T1~T3；PFF-T2、PFF-T3（共 15 项） | PFF-T1（对账义务批处理） | PFA-T3（维持 PF-ARB-3 在档 waiting） |
| network | **NW-T1~T10 全放行**（10 项）；NW-T6/T7 附叶期复核通道（split_L1 待办⑥/③） | 附加批处理 = DEP-R10 pattern 增补（symbol_bans 机读条目） | 无 |

## 5. 批处理清单（文档级，非裁决项，回填归 module-designer）

| # | 项 | 内容 |
|---|---|---|
| BP-1 | PFF-T1 对账 | PFF-T1 与 split_L1 口径相反的对账义务标注 + 叶内复核落定（对账完成前导出链组装缓冲策略不落定） |
| BP-2 | DEP-R10 pattern 增补 | engine_rules.yaml symbol_bans 节增补 DEP-R10 机读条目（UE 复制层禁面对标符号 pattern；P2-2 核销承接项） |
| BP-3 | P2-1 归属纠正 | UI-1/UI-3 两叶 §9 批处理承接方归属按 UI-ARB-5 边界纠正（0x000E 段回填承接面归 UI-ARB-5 执行单） |
| BP-4 | P3-1 补登记 | NW-7 预留裁剪方向按 split_L1 越界风险点口径补登记 |

## 6. waiting 清单（维持在档口径，未随本批收口）

| 工单 | 口径 |
|---|---|
| PFA-T3（=PF-ARB-3 在档口径） | 三态③裁剪态展开口径（仅落 Core 原语 vs 全空展开）维持 PF-ARB-3 在档工单 waiting——v1-frozen 宏语义面确认项，不随本批收口；PF-ARB-lessons 教训②口径：未放行不写入默认采纳 |

## 7. 非阻塞意见 5 条（已补录）

> **归档完整性注记（补录完成）**：guardian 第二批评审（2026-11-29）非阻塞意见 5 条原文初归档时未随指令下发，曾按条数占位登记"待补录"；2026-11-29 人工架构师提供原文，逐条替换占位补录如下（保留占位行号位次，追加不覆盖既有已转录内容）。

| # | 意见 | 状态 |
|---|---|---|
| NB-1 | 工单号命名空间重叠：NW-1~NW-8 既是叶子编号又是工单包⑮决议缩写（NW-1=路线①线程/NW-2=C MemTag…），NW-4 叶头部"NW-1=路线① 本叶即落定主体"初读易与叶子 NW-1 混淆；建议 R2 在决议内化行统一写全称 NW-ARB-1~4（PF 组叶已用 PF-ARB-x 全称，口径可对齐）。 | 已补录（2026-11-29 人工架构师提供原文） |
| NB-2 | UI-3 降级计数双面登记：graphicNotReadyCount 同时出现在 UI-2 GraphicCounters（源）与 UI-3 UiStats（聚合）——U3-2 倾向 A 已声明单源语义，但 §8 对账用例建议显式登记"UI-3 聚合值 ≡ UI-2 计数面"逐帧等值断言，防双源漂移。 | 已补录（2026-11-29 人工架构师提供原文） |
| NB-3 | NW-8 Init 与 Loopback 预分配时点：NW-7 Loopback 管道"启动期一次性分配"由 OpenBackend（NW-8 编排）执行，与 NW-8 §4.1 四步序列中"③ 后端就绪"位置一致，建议叶内补一句"Loopback 分配计入③ 步、Tag=Network"防实现期归账歧义。 | 已补录（2026-11-29 人工架构师提供原文） |
| NB-4 | 编码闸门提示：NW-1/NW-2/NW-3/NW-8 叶引用的 NW-ARB-8（0x000F 段批处理）与 UI 组引用的 UI-ARB-5 均为"引用不自行落账"——error_segments 节当时确不存在（rules 已核），合并执行单落地前不阻塞叶子评审，但**先于对应模块叶子编码**（与 UI-ARB-3 登记时点约束同级）。【补录注：该合并执行单已于 2026-11-29 闭合（Core §2.2 九段 + rules error_segments 节双权威源落定），此意见已满足】 | 已补录（2026-11-29 人工架构师提供原文；执行状态=已闭合/意见已满足） |
| NB-5 | P2-1 核销后建议：UI-1/UI-3 修订时同步在 §0 评审记录表登记本轮意见摘要，保持评审链可追溯（模板先例 = asset/registry 叶）。 | 已补录（2026-11-29 人工架构师提供原文） |

## 8. 复用说明

后续收口 Agent 遇到同类权衡时，可检索本文件与各叶详设 §9 原文及 PF-ARB-lessons.md、NW-ARB-release.md（含 DEP-R10 拆分前置禁令前言）、MODULE-BATCH-ARB11-19.md 等历史仲裁记录，复用本批放行口径（如 PFD-T1 沿触发、NW-T4/T5 双路径、NW-T8 AIMD-lite、PFE-T2 零 syscall 帧界通知），避免重复对标 UE、重复人工仲裁。工单状态回写须对照 guardian 三清单终态（PF-ARB-lessons 教训② / localization R2 教训在档）；对账义务未完成的批处理项（PFF-T1）不视为可编码落定口径。
