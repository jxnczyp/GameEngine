# AN-ARB 放行工单批量对标归档（AN-ARB-2 / 4 / 5 / 7 / 8）

> 归档性质：**对标放行归档**（非人工仲裁，无冲突项）。animation 顶层详设（docs/animation_module_detailed_design.md，v1.1）经 engine-architecture-guardian R1 评审【通过】+ R2 修订复核【通过】后，§9 工单中对标兼容条目在本文件逐条登记放行结论。
>
> **流程降级记档**：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian 评审内含的 UE 参照判定承担（降级原因：对标代理不可用，2026-11-28）。对标冲突兜底路径维持 waiting-arbitration 口径不变。
>
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。待人工仲裁条目（AN-ARB-1/3/6/9）另见同目录 AN-ARB-1.md / AN-ARB-3.md / AN-ARB-6.md / AN-ARB-9.md。

## 一、工单来源与评审记录

| 项 | 内容 |
|---|---|
| 工单来源 | docs/animation_module_detailed_design.md §9（AN-ARB-1~9 随评审提取） |
| 评审记录 | R1 评审【通过】（engine-architecture-guardian）；R2 修订复核【通过】（核销 P2×3 + 建议项×3，其中建-1 将 AN-ARB-5 降为可对标工单） |
| 对标执行 | engine-architecture-guardian UE 参照判定（ue-arch-reference 代理不可用，降级承担） |
| 归档日期 | 2026-11-28 |

## 二、放行工单逐条登记（5 条）

### AN-ARB-2 · 骨骼定义资源归属

| 项 | 内容 |
|---|---|
| 决策点 | 骨骼层级数据的资源化形态：A=并入 .kanim 子格式扩展字段 vs B=新增 .kskel 格式独立登记（Asset §7 增行 + 导入器）vs C=骨骼层级内联 SkeletonRef 组件（体积爆炸，倾向排除） |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。A/B 均不触冻结面；Asset §7 登记表为 v1-evolving，允许增行；UE 同构 = Skeleton 为独立资产（USkeleton 独立资源，不并入动画资产） |
| 放行依据 | Asset §7 登记表 v1-evolving 允许增行（非冻结面）；UE 同构参照：USkeleton 独立资产形态。落定后若取 B 须同步 Asset §7 增行 + 导入器登记 |

### AN-ARB-4 · 采样线程归属

| 项 | 内容 |
|---|---|
| 决策点 | 采样执行线程：A=Game 线程串行（≤0.5ms 预算内，设计文档默认表述）vs B=Job 并行分块采样（写集授权并行写；收益=大实体数缩短帧尾，代价=写回同步与超时降级复杂度） |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。A 为默认（设计文档默认表述，预算内）；B 的依赖前提已具备授权基础 |
| 放行依据 | B 依赖 ECS M8 并行调度，E-ARB-5 方案 A（结构变更仅主线程可变，组件值按声明读写集可并行写）已具备授权基础（2026-11-28 人工决议）；落定并行则预算收紧至 ≤0.2ms 并增写回同步/超时降级设计 |

### AN-ARB-5 · 执行阶段

| 项 | 内容 |
|---|---|
| 决策点 | 执行阶段：A=仅 PreRender 单执行（S2 flush 后，设计文档默认表述）vs B=PrePhysics+PreRender 双阶段（逻辑用姿态与渲染用姿态分离） |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。R2 评审（建-1）已将本工单降级为**可对标工单**（非裁决项）；UE 双阶段评估同构兼容 |
| 放行依据 | PrePhysics/PreRender 均在 ECS §2.5 v1-frozen SystemStage 枚举内，方案 B 不触碰冻结面——实为双倍采样预算（§6 预算按阶段 ×2 重算）与 A/B 姿态一致性维护的纯权衡；UE 同构参照：双阶段评估（PrePhysics/PostPhysics 评估 + 渲染前终评估）同构兼容。落定 B 须重算 §6 采样预算 |

### AN-ARB-7 · 骨骼级联/palette 计算归属

| 项 | 内容 |
|---|---|
| 决策点 | 骨骼级联/蒙皮矩阵 palette 计算归属：A=Animation 仅输出局部姿态，级联归消费方提取期（Renderer 提取期做矩阵级联，Math 批量口径复用）vs B=Animation 输出世界姿态/palette（消费方零成本，代价=非蒙皮消费方也承担级联成本+采样预算上浮） |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。A 与 UE 骨骼级联/palette 分布同构 |
| 放行依据 | UE 同构参照：USkeletalMeshComponent 层级局部姿态由 Animation 输出，世界矩阵级联/palette 于渲染侧（分量/蒙皮计算）完成，与本仓 A 方案（消费方提取期级联）同构；与 AN-ARB-1 联动（PoseOutput 局部姿态载体）一致 |

### AN-ARB-8 · 0x000B Animation 错误码段登记

| 项 | 内容 |
|---|---|
| 决策点 | 0x000B Animation 错误码段回填（Core §2.2 分段登记表 + engine_rules.yaml error_segments）——文档维护项（同 RD-ARB-7 性质），非裁决项 |
| guardian 对标判定 | ③ 文档维护项批处理——按维护路径放行，无对标冲突 |
| 放行依据 | ① 批处理范围：Core §2.2 错误码分段登记表回填 0x000B（衔接 App 0x000A 之后）+ rules/engine_rules.yaml 新增 error_segments 键，并回填既有 0x0002~0x000A 补齐机读覆盖，随后登记 0x000B；② 附带记档：R1 P2-2 引用位置勘误——原误写 Core §7（该节为 schemaId 持久化格式登记表，与此无关），R2 已更正为 Core §2.2（分段权威位置），勘误一并留档 |

## 三、放行汇总表

| 工单 | 决策点 | 判定 | 放行依据（要点） |
|---|---|---|---|
| AN-ARB-2 | 骨骼定义资源归属 | ✅ ① 放行 | A/B 均不触冻结面，Asset §7 登记表 v1-evolving 允许增行，UE 同构=Skeleton 独立资产 |
| AN-ARB-4 | 采样线程归属 | ✅ ① 放行 | A 默认；B 依赖 ECS M8 并行调度，E-ARB-5 方案 A 已具备授权基础 |
| AN-ARB-5 | 执行阶段 | ✅ ① 放行 | R2 降级为可对标工单；UE 双阶段评估同构兼容，不触 SystemStage 冻结面 |
| AN-ARB-7 | 骨骼级联/palette 归属 | ✅ ① 放行 | A 与 UE 骨骼级联/palette 分布同构 |
| AN-ARB-8 | 错误码段登记 | ✅ ③ 文档维护项批处理 | Core §2.2 回填 0x000B + YAML error_segments 新增键（回填 0x0002~0x000A 补齐机读覆盖）；R1 P2-2 勘误一并记档 |

> 复用口径：后续收口 Agent 遇同类权衡（骨骼资源化形态 / 并行采样授权 / 双阶段评估 / 级联归属分布 / 错误码段批处理）可直接引用本文件对应条目，避免重复对标 UE、重复人工仲裁。

## 四、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| animation | 2026-11-28 | 详设 R1 通过 + R2 修订复核通过后，5 条工单对标放行归档（AN-ARB-2/4/5/7/8） | engine-architecture-guardian UE 参照判定（ue-arch-reference 代理不可用降级承担，2026-11-28）；对标放行，非人工仲裁 |
