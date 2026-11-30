# MODULE3-LEAF-REVIEW · 新模块第三批叶子评审归档（navigation 7 + localization 6 + streaming 8 = 21 叶全通过 · 3 单升人工仲裁）

> 归档性质：叶子评审归档（21 叶通过 + 3 单升人工仲裁工单全文转录）。本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档（由人或对应设计 Agent 修改）。
> 结论来源：engine-architecture-guardian 叶子评审（2026-11-29），本文件按评审结论照实转录，不做二次判断。
> 工单原文载体：各叶详设 §9（docs/navigation/*、docs/localization/*、docs/streaming/* 共 21 份叶子详设）；三张升单在人工决议落定前，对应叶实现按工单原文默认表述落笔（不预设升单结论）。

## 1. 批次信息

| 项 | 内容 |
|---|---|
| 批次范围 | 新模块第三批叶子评审（navigation 7 叶 + localization 6 叶 + streaming 8 叶 = 21 叶） |
| 评审结果 | 21 叶全部【通过】，**硬违规零** |
| 升人工仲裁 | 3 单（4 工单）：NV-QRY-1 ∪ LC5-R-1 并案、ST-D-R2、LC2-R-4（全文转录见 §3；决议来源=待人工输入） |
| 批处理 | 2 项：ST-RE-R1 顶层 §2.5 勘误（A 口径）+ 撞号回填合并执行单 NV-ARB-6∪LC-ARB-6∪ST-ARB-5（见 §4） |
| 联动 waiting | LC3-R-2（联动 LC2-R-4，不单独落定） |
| waiting 沿用 | LC-ARB-9（G-ARB-20261128-1 工单①推荐结论人工最终效力确认待办）维持原口径（见 §6） |
| 工单实点计数（计数口径权威） | **NV 27 + LC 18 + ST 25 = 共 70**（放行 64 + 升单 4（并案后 3 单）+ 批处理 1 + 联动 waiting 1）。任何计数口径差异复核以此为准 |
| 状态 | 【评审通过 · 3 单待人工仲裁】 |

## 2. 逐叶通过结论（21 叶）

### navigation 7 叶（全部通过；27 工单 = 放行 26 + NV-QRY-1 升单）

| 叶 | 工单分流 | guardian 结论要点 |
|---|---|---|
| NV-1 nav_contract | NV-CTR-1~4 放行 | T1 = A 虚接口类（v1 单实现方够用）；T2 = A 常量内联（B 为 v1-evolving 只增候选登记）；T3 = A 具名常量（机读扫描友好）；T4 = A 入口判定（失败前置，与顶层 §5 表述一致） |
| NV-2 poly_mesh_builder | NV-PLM-1~4 放行 | T1 = A 均匀网格（FindPath 预算主导面）；T2 = A 邻接约束配对（浮点失配由 SelfCheck 暴露不静默）；T3 = A 固定对数 + 上限钳位；T4 = A 早释（释放决策面归 NV-3 编排） |
| NV-3 voxelizer | NV-VOX-1~4 放行 | T1 = A 保守栅格化（漏可行面 = 寻路断路，代价不对称）；T2 = A 洪水填充（复杂度超预期的唯一裁剪方向 = 独立成叶经 split_L2 再评估——split_L1 NV-4 豁免注记承接，登记为裁剪方向观察项）；T3 = A 分层稠密位图；T4 = A Provider 抽象（NV-4 零独立记账决策面） |
| NV-4 navmesh_store | NV-STO-1~5 放行 | T1 = A xxHash64（预算内取质量上限）；T2 = A 偏移表（A-ARB-5 方案 B"字段只增不改位宽"先例同构）；T3 = A 同槽双原子；T4 = A chunk 分块（一次性预分配口径对齐）；T5 = A 预检（拒绝零副作用） |
| NV-5 build_scheduler | NV-SCH-1~5 放行 | T1 = A 侵入链（"Queued 态即承载态"同构）；T2 = A 原子 cancelFlag；T3 = A 单块起步（B 为超预算 internal 演进项，契约不变）；T4 = A 固定上限（超限具名拒绝与常驻硬顶同构）；T5 = A 惰性放行（与①A 轮询主通道节拍同构，零回调面） |
| NV-6 path_query | NV-QRY-2~5 放行；**NV-QRY-1 升人工仲裁（与 LC5-R-1 并案，见 §3-①）** | QRY-2 = A 暂不处理（回归基准实证退化后再评）；QRY-3 = A 二叉堆；QRY-4 = A 观测面宿主（零锁零反向调用，B 无实质增益）；QRY-5 = A 不做平滑（B 触职责扩权，走 NV-ARB-7 同路径仲裁） |
| NV-7 module_lifecycle | NV-LCY-1~5 放行 | T1 = A 单原子 u32；T2 = A 守卫返回 NotReady；T3 = A Init 一次性登记；T4 = A 直接拼装（弱一致已登记为契约面）；T5 = A 静态断言 + 脚本核账 |

### localization 6 叶（全部通过；18 工单 = 放行 13 + LC5-R-1 升单（并案）+ LC2-R-4 升单 + LC3-R-2 联动 waiting）

| 叶 | 工单分流 | guardian 结论要点 |
|---|---|---|
| LC-1 loc_contract | LC1-R-1~3 放行 | T1 = A 抽象接口面（G-ARB-20261128-1 推荐方案 B 承载形态）；T2 = A 逐链 DFS；T3 = A 显式 UTF-8 假定注记 |
| LC-2 loc_store | LC2-R-1~3 放行；**LC2-R-4 升人工仲裁（见 §3-③）** | T1 = A seqlock（读面低频决定性工况；两型均须 §8 无撕裂 TSAN 用例，契约面零改动）；T2 = A 一次性预建；T3 = A 全量出清 |
| LC-3 loc_assembly | LC3-R-1、LC3-R-3 放行；**LC3-R-2 联动 waiting（与 LC2-R-4 联动收集，不单独落定）** | T1 = A 全表轮询（登记上限 32，开销可忽略）；T3 = A 同帧校验（拒绝语义原子） |
| LC-4 switch_engine | LC4-R-1~2 放行 | T1 = A DEBUG 断言 + RELEASE 恢复路径（不可达假设不作 RELEASE 硬依赖）；T2 = A 复用 fallbackHitCount（避免同因双计；B 走 v1-evolving 只增通道留档） |
| LC-5 loc_query | LC5-R-2~3 放行；**LC5-R-1 升人工仲裁（与 NV-QRY-1 并案，见 §3-①）** | T2 = A 算法随 .kloc 子格式登记在 Asset §7 落账时固化（不预设具体算法——编号与算法以 Asset §7 批处理落账分配为准，撞号收口规则见 LC-1 §2 注记）；T3 = A 单遍扫描（arena 增长面成本低于二次扫描） |
| LC-6 module_lifecycle | LC6-R-1~3 放行 | T1 = A Update③ 拉取汇集（B 违单写面仅作对照留档）；T2 = A 先代际终递增后释放（关停期读面停运不作 RELEASE 硬依赖）；T3 = A 装配期静态登记集（可全量守卫审计，PF-ARB-lessons 教训①审计对齐） |

### streaming 8 叶（全部通过；25 工单 = 放行 23 + ST-D-R2 升单 + ST-RE-R1 批处理）

| 叶 | 工单分流 | guardian 结论要点 |
|---|---|---|
| ST-1 contract | ST-C-R1~3 放行 | T1 = A 紧凑布局 + static_assert（单编译器目标；B 留跨编译器分发演进）；T2 = A 逐条具名常量（防枚举截断/隐式转换歧义）；T3 = A 注释级语义声明（防双真值源） |
| ST-2 request_store | ST-R-R1~4 放行 | T1 = A 槽内嵌原子 epoch（读侧无锁硬约束倾向；Core Handle 语义复用冻结面零触碰）；T2 = A 终态即回收（epoch 递增同点，失效原子性最强）；T3 = A 一次性分配（B 登记为调容压测观察项）；T4 = A 复用票据定位（B 场景不存在——失败项随批次终态冻结） |
| ST-3 inflight_tracker | ST-T-R1~3 放行 | T1 = A 全量轮询（默认口径有界；B 登记为调容压测观察项）；T2 = A 命中即读（失败低频）；T3 = A 原子状态比对（THR-R03 同族，零跨叶序号面） |
| ST-4 dispatch_plane | ST-D-R1、ST-D-R3 放行；**ST-D-R2 升人工仲裁（见 §3-②）** | T1 = A 惰性重排（派发序语义不变承诺由测试断言锁定；C 留风暴压测不达标演进项）；T3 = A 经 ST-3 计数族（不新增层内边；B 属拆分权威文档修订须走工单） |
| ST-5 residency_policy | ST-RE-R2、ST-RE-R3 放行；ST-RE-R1 批处理（顶层 §2.5 勘误 = A 口径，见 §4） | T2 = A 快照整体原子替换（帧内策略一致性）；T3 = A 计数登记不重试（零 Asset 语义猜测；不预设 Asset 拒绝谱系结论） |
| ST-6 service_shell | ST-S-R1~3 放行 | T1 = A 直登记 ST-8 队列（结算队列所有权唯一归 ST-8）；T2 = A 抽象接口指针（G-ARB-20261128-1 推荐结论对齐）；T3 = A 幂等拒绝 + Debug 断言（不自行加严宪法面） |
| ST-7 tick_orchestrator | ST-OR-R1~3 放行 | T1 = A 有界 + 溢出拒收（容量值为调参项非裁决项）；T2 = A 固定帧数上限（关停确定性优先）；T3 = A 独立编译单元（**仅当逼近 500 行红线时行使**的预留裁剪方向观察项，行使时同步知会 guardian，非本叶自行切割行为） |
| ST-8 observability_stats | ST-O-R1~3 放行 | T1 = A 两分段 Zone（对账用例依赖分段归因）；T2 = A 自持计时供数（观测失效不拖累统计）；T3 = A 专用快照面（对账口径与面板面解耦） |

## 3. 三张人工仲裁工单全文转录（升人工仲裁 · 决议来源=待人工输入）

> 转录口径：**工单原文**逐字转录自对应叶子详设 §9（唯一原文载体）；**guardian 升单口径**为 guardian 叶子评审（2026-11-29）对该工单的并案/候选面/UE 对标/前置核对结论，按本次归档指令登记。

### 3-① NV-QRY-1 ∪ LC5-R-1 并案（查询面 [Game]→[Any] 放宽）

**guardian 升单口径**：两单并案处理——同一权衡本质（查询类公开签名的线程契约放宽），共同前置核对项 = Core FrameArena 冻结契约跨线程使用核对；候选面扩至 **A/B/C 三路线**并附 UE 对标与前置核对项；候选 A = 维持 [Game]、候选 B = 放宽 [Any]（工单原文已登记）；**候选 C 路线内容与 UE 对标结论细节原文未随本次归档指令下发，待补录（追加不覆盖）**。裁决落定前对应叶（NV-6 / LC-5）按工单原文默认表述 A 落笔。

**工单原文（逐字转录）——NV-QRY-1（来源：docs/navigation/path_query_detailed_design.md §9）**：

> | NV-QRY-1 | **NV-ARB-4② FindPath [Game]→[Any] 查询线程放宽（未决议项评估提请）** | A=维持 [Game]（FrameArena 线程归属契约零触碰，零新风险）；B=放宽 [Any]（要求调用方自带 arena 且其线程安全口径核对通过——FrameArena 若为单线程 arena 则 B 不可行，需 [Any] 专用 arena 形态） | FrameArena 线程契约（Core 面）、NV-2 供给缝读侧并发面、调用方使用模式 | **不预设结论**（涉及 Core FrameArena 冻结契约核对与潜在跨模块契约面核对——单独提请人工评估；本叶实现按 A 落笔，B 不预设） |

**工单原文（逐字转录）——LC5-R-1（来源：docs/localization/loc_query_detailed_design.md §9）**：

> | LC5-R-1 | **LC-ARB-4② GetText 查询线程放宽 [Game]→[Any]**（工单包⑱未纳入本批决议，随叶子拆分评估登记落位叶 = 本叶） | A=维持 [Game]（当前默认表述——arena 契约约束调用点为游戏逻辑帧内，依赖面最小，零 Core 冻结面核对项）；B=放宽 [Any]（Worker Job 自带 arena 调用形态——**须先核对 Core FrameArena 契约面是否承诺跨线程使用（冻结面核对项），并评估 arena 线程归属责任转移**） | 模块 §2.4 签名线程标注（v1-frozen 面）、Core FrameArena 契约面 | **不预设结论**（B 涉 Core 冻结面核对与本模块 v1-frozen 签名线程标注修订——宪法/冻结面触碰不预设；A 为 v1 默认表述维持）。交 guardian 收集为权衡工单 |

**前置核对项（工单原文已登记 + guardian 升单确认）**：① Core FrameArena 契约面是否承诺跨线程使用（冻结面核对项，Core 侧确认）；② arena 线程归属责任转移评估（LC5-R-1 原文登记）；③ v1-frozen 签名线程标注修订面（GetText §2.4 / FindPath [Game] 注记，翻案走 ARB-D06 通道评估）。

### 3-② ST-D-R2（LoadChunked 分块入口触发判定落位）

**guardian 升单口径**：候选面 = **A=Asset 语义增补 / B=提示位 v1-evolving / 折中③**；**UE 对标方向偏 A**；前置核对 = Asset 详设 v1.3 §2.2 增补面语义核对（随单移交 Asset 侧一并核对，不预设 Asset 侧能力边界结论）。裁决落定前 ST-4 派发面按工单原文倾向 A 口径编码可判定实现（零宪法/冻结面触碰）。

**工单原文（逐字转录）——ST-D-R2（来源：docs/streaming/dispatch_plane_detailed_design.md §9）**：

> | ST-D-R2 | **LoadChunked 分块入口触发判定落位**：Asset 泛化提交内部自决分块（Streaming 零感知）vs Streaming 携带块化提示位（ResidencyPolicy/StreamRequestDesc 增 v1-evolving 字段） | A=Asset 内部自决（Streaming 零资源大小感知——与"调度决策唯一输入 = 请求元数据 + Asset 契约面回查状态"口径一致，且零新增字段）；B=Streaming 提示位（派发侧可控，但引入资源大小/分块元数据感知，贴近 §5.1 规则 4 行为边界边缘且扩请求面） | Asset v1.3 §2.2 接缝对接、请求面 v1-evolving 字段集、规则 4 合规面 | 倾向 A（零新增感知字段、零请求面扩张；B 仅当 Asset 侧自决不可行的实证出现时提请——不预设 Asset 侧能力边界结论，交 guardian 连同 Asset 详设 v1.3 增补面语义核对） |

### 3-③ LC2-R-4（Failed 态重载语义，联动 LC3-R-2）

**guardian 升单口径**：候选面 = **A / B / 折中**；**联动 LC3-R-2**（LC-3 轮询集成员资格——Failed 态表是否移出轮询集依赖本单重载语义，不单独落定，随本单一并裁决）。裁决落定前 LC-2 按 A 口径落笔不预设（原文登记），LC3-R-2 维持联动 waiting。

**工单原文（逐字转录）——LC2-R-4（来源：docs/localization/loc_store_detailed_design.md §9）**：

> | LC2-R-4 | RegisterTable 幂等面与 Failed 态重载衔接：同 Guid 幂等句柄在 Failed 态的重新装载语义（状态可逆轮询回 Loading vs 须 Release 后重新登记） | A=幂等句柄 + 轮询面镜像可逆（上层重试经同句柄重进轮询——与详设 §5"上层决策重试"行一致，零新增 API；**需衔接 failure 不可变契约的重载 FailureInfo 覆盖规则评估**）；B=Failed 终态须 Release+重登记（句柄代际递增，消费方票据失效代价） | LC-3 轮询面、详设 §5 装载失败行、消费方句柄票据 | **不预设结论**（A 涉 failure 发布契约不可变面的解释边界、B 涉 v1-frozen 幂等语义解释边界——两向均有冻结面触碰面，交 guardian 收集为权衡工单） |

**联动工单原文（逐字转录）——LC3-R-2（来源：docs/localization/loc_assembly_detailed_design.md §9，维持联动 waiting）**：

> | LC3-R-2 | Failed 态表轮询集成员资格：移出轮询集（Failed 为轮询终态，重载经 LC2-R-4 决议语义重进）vs 持续轮询（轮询面零状态改动，代价 = 无效轮询） | A=移出集（终态语义清晰，零无效轮询；重进路径依赖 LC2-R-4 决议）；B=持续轮询（实现最简，但 Failed 态 GetLoadState 恒定返回造成稳态浪费） | LC-6 Update① 预算、LC2-R-4 衔接 | 倾向 A（与 LC2-R-4 联动收集，不单独落定） |

## 4. 批处理清单（文档级，非裁决项，回填归 module-designer）

| # | 项 | 内容 |
|---|---|---|
| BP-1 | ST-RE-R1 顶层 §2.5 勘误 | streaming 顶层详设 §2.5 表述勘误 = **A 口径**（"0 恒非法 + 缺省 = 未调用 SetResidencyPolicy 的初始未设置态"，两处注记协调为该口径；零字段面变更，ST-5 叶按 A 口径编码可判定实现） |
| BP-2 | 撞号回填合并执行单 NV-ARB-6 ∪ LC-ARB-6 ∪ ST-ARB-5 | 三既有批处理执行单合并执行：**Core §2.2 分段登记表同批回填（0x000B→0x0011→0x0012→0x0013 序，序尾追加不破坏已登记顺序）+ engine_rules.yaml 新建 error_segments 节**（动词统一"新建"）；三单原登记口径不变、合并后一次执行（既有合并执行单先例：AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5/NW-ARB-8/PF-ARB-5） |

## 5. 放行清单全表（64 项）

| 模块 / 叶 | 放行项 |
|---|---|
| navigation NV-1 | NV-CTR-1、NV-CTR-2、NV-CTR-3、NV-CTR-4 |
| navigation NV-2 | NV-PLM-1、NV-PLM-2、NV-PLM-3、NV-PLM-4 |
| navigation NV-3 | NV-VOX-1、NV-VOX-2、NV-VOX-3、NV-VOX-4（NV-VOX-2 附裁剪方向观察项：独立成叶经 split_L2 再评估） |
| navigation NV-4 | NV-STO-1、NV-STO-2、NV-STO-3、NV-STO-4、NV-STO-5 |
| navigation NV-5 | NV-SCH-1、NV-SCH-2、NV-SCH-3、NV-SCH-4、NV-SCH-5 |
| navigation NV-6 | NV-QRY-2、NV-QRY-3、NV-QRY-4、NV-QRY-5（NV-QRY-1 升单另列） |
| navigation NV-7 | NV-LCY-1、NV-LCY-2、NV-LCY-3、NV-LCY-4、NV-LCY-5 |
| localization LC-1 | LC1-R-1、LC1-R-2、LC1-R-3 |
| localization LC-2 | LC2-R-1、LC2-R-2、LC2-R-3（LC2-R-4 升单另列） |
| localization LC-3 | LC3-R-1、LC3-R-3（LC3-R-2 联动 waiting 另列） |
| localization LC-4 | LC4-R-1、LC4-R-2 |
| localization LC-5 | LC5-R-2、LC5-R-3（LC5-R-1 升单另列） |
| localization LC-6 | LC6-R-1、LC6-R-2、LC6-R-3 |
| streaming ST-1 | ST-C-R1、ST-C-R2、ST-C-R3 |
| streaming ST-2 | ST-R-R1、ST-R-R2、ST-R-R3、ST-R-R4（T3 附调容压测观察项） |
| streaming ST-3 | ST-T-R1、ST-T-R2、ST-T-R3（T1 附调容压测观察项） |
| streaming ST-4 | ST-D-R1、ST-D-R3（ST-D-R2 升单另列） |
| streaming ST-5 | ST-RE-R2、ST-RE-R3（ST-RE-R1 批处理另列） |
| streaming ST-6 | ST-S-R1、ST-S-R2、ST-S-R3 |
| streaming ST-7 | ST-OR-R1、ST-OR-R2、ST-OR-R3（T3 附 500 行红线触发行使的预留裁剪方向观察项） |
| streaming ST-8 | ST-O-R1、ST-O-R2、ST-O-R3 |

其余各叶放行项均为登记倾向口径放行，方案对比照各叶 §9 原文留档；叶内实现演进走 internal 面，翻案触冻结面者走 ARB-D06。

## 6. 评审时的 waiting 清单

> 三张升单和联动工单的现行状态见 §9。

| 工单 | 口径 |
|---|---|
| NV-QRY-1 ∪ LC5-R-1（并案） | 升人工仲裁 · 未决议（查询面 [Game]→[Any] 放宽；候选 A/B/C + UE 对标 + 前置核对项见 §3-①）；落定前对应叶按 A 口径默认表述落笔 |
| ST-D-R2 | 升人工仲裁 · 未决议（LoadChunked 触发判定；候选 A=Asset 语义增补/B=提示位 v1-evolving/折中③，UE 方向偏 A 见 §3-②）；落定前 ST-4 按倾向 A 口径编码可判定实现 |
| LC2-R-4 | 升人工仲裁 · 未决议（Failed 态重载语义；候选 A/B/折中见 §3-③）；落定前 LC-2 按 A 口径默认表述落笔 |
| LC3-R-2 | 联动 waiting（与 LC2-R-4 联动收集，不单独落定，原文登记见 §3-③联动工单） |
| LC-ARB-9（沿用） | G-ARB-20261128-1 工单①推荐结论人工最终效力确认待办，维持原登记口径（NV-ARB-5/LC-ARB-9/ST-ARB-6 同构在档；引用前按 PF-ARB-lessons 教训②核对放行状态） |

## 7. 非阻塞意见 5 条（已补录）

> **归档完整性注记（补录完成）**：guardian 第三批评审（2026-11-29）非阻塞意见 5 条中，仅第 1 条原文随归档指令下发、其余 4 条初归档时按条数占位登记"待补录"；2026-11-29 人工架构师提供原文，逐条替换占位补录如下（保留占位行号位次，追加不覆盖既有已转录内容）。

| # | 意见 | 状态 |
|---|---|---|
| NB-1 | navigation 7 叶缺 §0 节模板偏差（其余 20 叶均含 §0 评审记录节；补齐归批处理通道，回填归 module-designer） | 已转录 |
| NB-2 | 撞号回填权威面表述不统一：nav_contract 引"Core §2.2"；LC-1/ST-C 另引"engine_rules.yaml error_segments 节"——当时 engine_rules.yaml 无 error_segments 节（属批处理"新建"目标）；建议 NV-ARB-6/LC-ARB-6/ST-ARB-5 合并为单一执行单，统一回填三处权威源（Core §2.2 分段登记表+yaml 新建 error_segments 节+changelog）。【补录注：已按此建议执行闭合（合并执行单 2026-11-29，双权威源落定）】 | 已补录（2026-11-29 人工架构师提供原文；执行状态=已按建议闭合） |
| NB-3 | 先例引用措辞：LC-1 §5/LC-5 §2"引用已核对放行状态"建议改述为"引用先例状态已按 PF-ARB-lessons 教训②核对"，避免误读为"已放行决议"。 | 已补录（2026-11-29 人工架构师提供原文） |
| NB-4 | ST-3 行数监控：380 行为三批最重叶，账目分解齐平无注水；建议其 §8 增设行数预警点（>450 提交 guardian 复核，非裁决项），与 ST-OR-R3 预留裁剪方向衔接。 | 已补录（2026-11-29 人工架构师提供原文） |
| NB-5 | 计数宿主术语统一：navigation 计数宿主归 NV-7 观测面、localization 归 LC-5 自持——实质均为"自持原子+拉取汇集"形态，无违规；建议跨模块统一术语避免后续合规扫描双标准。 | 已补录（2026-11-29 人工架构师提供原文） |

## 8. 复用说明

后续收口 Agent 遇到同类权衡时，可检索本文件与各叶详设 §9 原文及 MODULE-BATCH-ARB11-19.md、LC-ARB-release.md、NV-ARB-release.md、ST-ARB-batch.md、撞号收口规则（2026-11-28 changelog 行）等历史仲裁记录，复用本批放行口径与批处理执行单，避免重复对标 UE、重复人工仲裁。三张升人工仲裁单落定后，同类「查询线程放宽 / 分块入口触发判定 / Failed 态重载语义」权衡直接引用对应决议复用；工单状态回写须对照 guardian 三清单终态（PF-ARB-lessons 教训② / localization R2 教训在档）；升单未落定前对应叶不视为相关冻结面可编码（对应叶其余面按 A 口径默认表述不受阻）。

## 9. 人工裁决（2026-11-29）

决议来源为用户确认三项采用推荐方案。§3 保留评审时的工单原文。

| 工单 | 状态 | 裁决与依据 |
|---|---|---|
| A · NV-QRY-1 ∪ LC5-R-1 | decided | A。FindPath 和 GetText 保持 [Game]。Core FrameArena 绑定单一线程，同一实例禁止跨线程共享。现有无 arena 查询沿用各自线程契约。 |
| B · ST-D-R2 | decided | A。Streaming 统一调用 LoadErased，Asset 在异步管线内根据资源清单选择整读或渐进分块。Asset §2.2 已明确该契约。显式 LoadChunked 对普通资产保留 NotChunked。 |
| C · LC2-R-4 / LC3-R-2 | decided | B / A。Failed 是本次登记的终态。失败原因在 Failed 前写入，直至释放保持不可变。发布 Failed 后退出轮询；成功 ReleaseTable 后重新 LoadTable，取得新代际句柄。 |

三单相关设计已回填，仲裁阻塞解除，后续按叶子冻结流程推进。LC-ARB-9 历史确认待办沿用原状态。
