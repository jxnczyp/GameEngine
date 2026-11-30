# UI-ARB 放行工单批量对标归档（UI-ARB-1 / 2 / 3 / 6 / 7 / 8 / 9 / 10）

> 归档性质：**对标放行归档**（非人工仲裁，无冲突项）。ui 顶层详设（docs/ui_module_detailed_design.md，v1.1）经 engine-architecture-guardian R1 评审【通过】+ R2 修订复核【通过】后，§9 工单中对标兼容条目在本文件逐条登记放行结论。
>
> **流程降级记档**：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担（UMG Anchors / Slate / LLM tag 对标预判兼容；Slate 顶点缓冲差异留档不采纳，采纳需违反 DAG 边集与人工硬红线 2）。对标冲突兜底路径维持 waiting-arbitration 口径不变。
>
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。待人工仲裁条目（UI-ARB-4）另见同目录 UI-ARB-4.md；批处理工单（UI-ARB-5 + 三附带项）另见同目录 UI-ARB-batch.md。

## 一、工单来源与评审记录

| 项 | 内容 |
|---|---|
| 工单来源 | docs/ui_module_detailed_design.md §9（UI-ARB-1~10 随评审提取） |
| 评审记录 | R1 评审【通过】（engine-architecture-guardian）；R2 修订复核【通过】 |
| 对标执行 | engine-architecture-guardian UE 参照判定（ue-arch-reference 代理不可用，降级承担） |
| 归档日期 | 2026-11-28 |

## 二、放行工单逐条登记（8 条）

### UI-ARB-1 · 布局线程归属

| 项 | 内容 |
|---|---|
| 决策点 | 布局计算执行线程：A=Game 线程串行（设计文档默认表述）vs B=并行化布局 |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。默认 A Game 串行；B 并行化不触冻结面（AN-ARB-4 先例） |
| 放行依据 | A 为默认（设计文档默认表述）；B 并行化不触冻结面，AN-ARB-4（采样线程归属）先例可复用 |

### UI-ARB-2 · 文本载体与排版边界

| 项 | 内容 |
|---|---|
| 决策点 | UI 文本载体与排版边界归属：A=FixedStr64 单行轻量载体 vs B/C=富排版/扩权方向 |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。A FixedStr64 单行；C 扩权禁自行实现留档，翻案走 ARB-D06 |
| 放行依据 | A 单行文本载体在职责面内，不触冻结面；方案 C 属排版职责扩权且禁自行实现，留档备查，翻案路径=ARB-D06 |

### UI-ARB-3 · 资源形态登记 + 装配位回填

| 项 | 内容 |
|---|---|
| 决策点 | UI 纹理/字体图集资源形态登记与模块装配位回填——文档维护 + 跨文档契约登记项（同 AU-ARB-3 性质） |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。附批处理子项（详见 UI-ARB-batch.md 口径） |
| 放行依据 | ① 批处理子项：Asset §2.2/§7 v1-evolving 只增档 UITexture/FontAtlas；App 装配序补 UI::Init；banned_edges 增补 {from: UI, to: [Scene, Renderer]}，硬红线 2 升格机读强度；**时点约束=先于 UI 叶子编码**；先例 AU-ARB-3/AN-ARB-2 |

### UI-ARB-6 · 绘制原语展开归属

| 项 | 内容 |
|---|---|
| 决策点 | 绘制原语展开归属：A=UI 产 quad 描述、合批归消费方 vs B=UI 侧自行合批/提交 |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。A 产 quad 描述、合批归消费方；UE Slate 顶点缓冲差异留档不采纳 |
| 放行依据 | A 与消费方合批分布同构；UE Slate 顶点缓冲（Slate 自持顶点缓冲合批）差异已留档**不采纳**——采纳需违反 DAG 边集与人工硬红线 2，维持 A 方案 |

### UI-ARB-7 · 容器布局族深度

| 项 | 内容 |
|---|---|
| 决策点 | 容器布局族深度：A=基础布局族（设计文档默认表述）vs B=更丰富的布局组件选项 |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。A 合规；B 组件 v1-evolving 只增增量选项 |
| 放行依据 | A 为默认，不触冻结面；B 的布局组件属 v1-evolving 只增面，增量选项可后续增档，不构成放行障碍 |

### UI-ARB-8 · 交互状态通道

| 项 | 内容 |
|---|---|
| 决策点 | 交互状态（hover/focus/press 等）通道归属：A=App 双边适配层 vs B=UI 服务注入（IUiServices 服务注入） |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。A App 双边适配层，S1 写→S2 flush→PreRender 读时序隔离 |
| 放行依据 | A 经 App 双边适配层承接，S1 写→S2 flush→PreRender 读三段时序隔离，职责面内；判定**无需升级 IUiServices 服务注入** |

### UI-ARB-9 · 裁剪与深度排序归属

| 项 | 内容 |
|---|---|
| 决策点 | 裁剪与深度排序归属：A=UI 侧产出裁剪/排序信息 vs B=消费方（Renderer）侧承接——纯权衡项 |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。A/B 纯权衡，两侧均不触冻结面 |
| 放行依据 | A/B 为纯权衡，无对标冲突；**附带核销义务**=视口单例落名 P2-2 已执行 + Renderer PreRender order ≥2000 区间预留批处理（与 UI-ARB-batch.md 附带项① 联动） |

### UI-ARB-10 · 动效原语边界

| 项 | 内容 |
|---|---|
| 决策点 | UI 动效原语边界：A=轻量动效默认方案 vs C=完整动画编辑器方向 |
| guardian 对标判定 | ✅ 兼容无冲突——① 放行。A 默认；人工约束=UI 动画编辑器任何轮次不重开，终局约束；C 已排除 |
| 放行依据 | A 为默认方案；**人工终局约束登记：UI 动画编辑器任何轮次不重开**（不可翻案）；方案 C 已排除 |

## 三、放行汇总表

| 工单 | 决策点 | 判定 | 放行依据（要点） |
|---|---|---|---|
| UI-ARB-1 | 布局线程归属 | ✅ ① 放行 | 默认 A Game 串行；B 并行化不触冻结面（AN-ARB-4 先例） |
| UI-ARB-2 | 文本载体与排版边界 | ✅ ① 放行 | A FixedStr64 单行；C 扩权禁自行实现留档，翻案走 ARB-D06 |
| UI-ARB-3 | 资源形态登记+装配位回填 | ✅ ① 放行 | 附批处理子项：Asset §2.2/§7 只增档 UITexture/FontAtlas + App 装配序补 UI::Init + banned_edges 增补 UI→Scene/Renderer（硬红线 2 升格机读强度），先于 UI 叶子编码（先例 AU-ARB-3/AN-ARB-2） |
| UI-ARB-6 | 绘制原语展开归属 | ✅ ① 放行 | A 产 quad 描述、合批归消费方；UE Slate 顶点缓冲差异留档不采纳（采纳违反 DAG 边集与人工硬红线 2） |
| UI-ARB-7 | 容器布局族深度 | ✅ ① 放行 | A 合规；B 组件 v1-evolving 只增增量选项 |
| UI-ARB-8 | 交互状态通道 | ✅ ① 放行 | A App 双边适配层，S1 写→S2 flush→PreRender 读时序隔离；判定无需升级 IUiServices 服务注入 |
| UI-ARB-9 | 裁剪与深度排序归属 | ✅ ① 放行 | A/B 纯权衡；附带核销义务=视口单例落名 P2-2 已执行 + Renderer PreRender order ≥2000 区间预留批处理 |
| UI-ARB-10 | 动效原语边界 | ✅ ① 放行 | A 默认；人工约束=UI 动画编辑器任何轮次不重开（终局约束）；C 已排除 |

> 复用口径：后续收口 Agent 遇同类权衡（布局线程并行化授权 / 文本载体边界 / UI 资源形态登记与 banned_edges 机读化 / quad 描述与合批分布 / 布局组件只增 / 交互状态时序隔离 / 裁剪排序纯权衡 / 动效边界终局约束）可直接引用本文件对应条目，避免重复对标 UE、重复人工仲裁。

## 四、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| ui | 2026-11-28 | 详设 R1 通过 + R2 修订复核通过后，8 条工单对标放行归档（UI-ARB-1/2/3/6/7/8/9/10） | engine-architecture-guardian UE 参照判定（ue-arch-reference 代理不可用降级承担，2026-11-28）；对标放行，非人工仲裁 |
