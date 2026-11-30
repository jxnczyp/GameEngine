# AN-LEAF-1 · 播放控制就绪判定数据通路冲突 · 判定归档

> 归档性质：guardian 判定放行（非人工仲裁——对标兼容类）。本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档（由人或对应设计 Agent 修改）。
> 工单来源：animation/playback_primitives_detailed_design.md（AN-1 叶）§9 新登记工单；AN-2（clip_lifecycle）/AN-5（module_lifecycle）两叶 §9 含关联登记行，随本单一并判定。
> 判定日期：2026-11-29　判定人：engine-architecture-guardian（新模块第一批叶子评审）

## 1. 状态

**【已判定·放行】**（2026-11-29，guardian 判定，非人工仲裁——对标兼容类）

## 2. 工单全文（照实转录，AN-1 §9 主登记原文）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| AN-LEAF-1 | **【新登记，waiting-arbitration 候选】播放控制就绪判定数据通路冲突**：顶层详设 §4.3 要求 Play 在 clip Loading 期间同步返回 ClipNotReady，但 split_L1 §2 层内边集中 AN-1 为纯契约底座（零层内出边、Asset 符号零引用），AN-1 无就绪状态数据通路——详设契约与拆分边集存在结构性冲突，**不自行回填** | A=就绪查询面注入：AN-2 提供模块内就绪查询（IsClipReady 类只读面），AN-5 在 Init 装配期注入 AN-1（回调/函数对象面），静态层内边集不变（逻辑依赖经 AN-5 装配面登记留痕）；B=新增层内边 AN-1→AN-2（须修订 split_L1 §2 边集，随 split 工单重审）；C=Play 零就绪检查，ClipNotReady 改由 AN-4 采样链兜底产出（触碰顶层 §4.3 契约语义，须顶层详设修订） | AN-1/AN-2/AN-5 三叶接缝、顶层 §4.3 契约面、split_L1 边集 | 倾向 A（不改边集、保住顶层 §4.3 同步语义；B 触发 split 重审成本高；C 改契约面需顶层修订）。**属结构性冲突项，倾向仅供参考，结论待 guardian 仲裁** |

关联登记（AN-2/AN-5 两叶 §9，均注明"随 AN-LEAF-1 主登记，本叶不重复裁决"）：
- AN-2（clip_lifecycle）§9：就绪查询面提供方落位——本叶为 IsClipReady 的数据权威（LoadState 观测），注入方式随主登记。
- AN-5（module_lifecycle）§9：装配注入落位——本叶为装配执行点（Init 期把 AN-2.IsClipReady 注入 AN-1），注入机制选型随主登记。

## 3. 判定结论

**候选 A 放行**：AN-5 装配期注入 AN-2.IsClipReady，层内边集零改动（静态层内边集维持 split_L1 §2 口径；逻辑依赖经 AN-5 装配面登记留痕）。

## 4. 判定依据（三条）

1. **候选 B 排除**：新增层内边 AN-1→AN-2 构成层内双向依赖环，违 DEP-R01，排除。
2. **候选 C 排除**：Play 零就绪检查、ClipNotReady 改由 AN-4 采样链兜底产出，触碰顶层详设 §4.3 v1-frozen 契约面，须 ARB-D06，排除。
3. **候选 A 放行依据**：全规约兼容（层内边集零改动、顶层 §4.3 同步语义保住）；与 NV-ARB-1 / LC-ARB-1 / ST-ARB-1 服务注入先例同构（"维持无边 + 装配期服务注入承接上行消费"既有决议路径）；AN-1/AN-2/AN-5 三叶落定前默认表述已一致（AN-2.IsClipReady 数据权威 + AN-5 装配注入 + AN-1 消费），候选 A 即默认表述落定，零设计文档结构修订。

## 5. 执行要求（回填归 module-designer，非本归档职责）

- AN-1（playback_primitives）/ AN-2（clip_lifecycle）/ AN-5（module_lifecycle）三叶 §9 将 AN-LEAF-1（主登记 + 关联登记）改标 **"已判定 = A"**；
- 注入机制选型（函数指针 vs 索引表等实现形态）**维持 AN5-1 同族叶内 internal 权衡**，不升仲裁。

## 6. 复用说明

后续收口 Agent 遇到同类「拆分边集与详设契约面结构性冲突 / 装配期注入承接上行消费」权衡时，直接引用本判定（候选 A 路径 + B/C 排除依据），避免重复对标 UE、重复人工仲裁。
