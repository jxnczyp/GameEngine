# MODULE1-LEAF-RELEASE · 新模块第一批叶子评审放行归档（animation 5 + input 6 + audio 7 = 18 叶全通过）

> 归档性质：叶子评审放行归档（非人工仲裁）。本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档（由人或对应设计 Agent 修改）。
> 结论来源：engine-architecture-guardian 叶子评审（2026-11-29），本文件按评审结论照实转录，不做二次判断。

## 1. 批次信息

| 项 | 内容 |
|---|---|
| 批次范围 | 新模块第一批叶子评审（animation 5 叶 + input 6 叶 + audio 7 叶 = 18 叶） |
| 评审结果 | 18 叶全部【通过】，无硬违规 |
| 文档级缺口 | 2 项，归批处理（BP-1/BP-2，见 §4） |
| 叶内放行 | AN1-2~AN5-4、IN-1-R1~IN-6-R5、AU1-R1~AU7-R4 全部叶内 internal 权衡放行（见 §3） |
| 判定单 | AN-LEAF-1 guardian 判定放行（归档 AN-LEAF-1.md，状态【已判定·放行】） |
| waiting-arbitration 沿用 | AN-ARB-2/4/5/7、IN-ARB-1/2/6/7/8/9、AU-ARB-2/3/6/7/8/9/10 维持原口径（见 §5） |
| 状态 | 【评审通过·放行】 |

## 2. 工单实点计数（计数口径权威）

逐叶 §9 实点：**AN 18 + IN 29 + AU 30 = 共 77**（animation 20 行中 AN-2/AN-5 两行"（关联）AN-LEAF-1"为关联登记不计实点；AN-LEAF-1 主登记 1 行已单独判定，其余 77 项叶内 internal 权衡全部放行）。任何计数口径差异复核以此为准。

## 3. 放行清单（18 叶叶内 internal 权衡，全部放行）

| 模块 / 叶 | 放行范围 | guardian 关键判定要点 |
|---|---|---|
| animation 5 叶（AN-1~AN-5） | AN1-2 ~ AN5-4（17 项，AN-LEAF-1 另行判定） | AN-LEAF-1 = 候选 A 放行（AN-5 装配期注入 AN-2.IsClipReady，层内边集零改动；B 违 DEP-R01 排除、C 触顶层 §4.3 v1-frozen 契约面须 ARB-D06 排除——归档 AN-LEAF-1.md） |
| input 6 叶（IN-1~IN-6） | IN-1-R1 ~ IN-6-R5（29 项） | **IN-1-R1 KeyCode u16：冻结窗口限定**——倾向仅在 v1-frozen 冻结前落定窗口内有效，冻结后翻案走 ARB-D06 不预设（u16 为核算表 538B 口径基线；u32 候选 B 逼近 1KB 上限留档） |
| audio 7 叶（AU-1~AU-7） | AU1-R1 ~ AU7-R4（30 项） | **AU2-R2 SetMasterVolume：候选 B 排除**——Game 侧原子直写主音量槽违"混音态唯一归 [Audio]"结构性禁令；**AU6-R4 join 超时强制终止：候选 B 排除**——无强制终止违 THR-R08 不无限等待，A（detach+停机位收敛+Fatal）放行；**AU3-R1 多字节镜像发布：候选 A seqlock 载体**（双缓冲+版本对，写侧翻转/读侧校验重试）；**AU5-R2 求和累加顺序：候选 A 放行**——voice 槽序固定顺序 f32 累加为确定性混音（golden 逐位一致承诺）实现前提，B 横向求和仅当确定性基准重建机制就绪后评估 |

其余各叶放行项均为默认倾向（A）口径放行，方案对比照 §9 原文留档；叶内实现演进走 internal 面，翻案触冻结面者走 ARB-D06。

## 4. 批处理清单（文档级，非裁决项，回填归 module-designer）

| # | 项 | 内容 |
|---|---|---|
| BP-1 | AN-3（track_evaluator）§1.3 依赖清单补登 | 依赖清单遗漏模块级 Core（FrameArena）——补登模块级 Core（FrameArena），与 global_deps v1.4 `animation: [core, math, asset, ecs, profiler]` 对齐 |
| BP-2 | AN-2（clip_lifecycle）SyncSettle 驱动编排点显式落位 | SyncSettle 的驱动编排点（S1/S2 flush 段调用方归属）未显式落位，补显式登记 |
| BP-3~BP-4 | AN-1/AN-2/AN-5 三叶 §9 AN-LEAF-1 改标 | 主登记 + 两关联行改标"已判定 = A"（对应 AN-LEAF-1.md 执行要求，占批处理 BP-3/BP-4 两项） |
| BP-5 | IN-ARB-4 0x000C 段回填 | 维持原登记口径（Core §2.2 + engine_rules.yaml error_segments 合并执行单，原批处理序不变） |
| BP-6 | AU-ARB-5 0x000D 段回填 | 维持原登记口径（0x000B→0x000C→0x000D 三段合并执行单，原批处理序不变） |
| BP-7 | 计数口径差异复核 | 以逐叶 §9 实点 **AN18 / IN29 / AU30 共 77** 为准（见 §2） |

## 5. waiting-arbitration 沿用清单（维持原登记口径，未随本批收口）

| 工单 | 口径 |
|---|---|
| AN-ARB-2 / AN-ARB-4 / AN-ARB-5 / AN-ARB-7 | 维持原登记口径（叶内默认表述承接，落定后叶内修订） |
| IN-ARB-1 / IN-ARB-2 / IN-ARB-6 / IN-ARB-7 / IN-ARB-8 / IN-ARB-9 | 维持原登记口径 |
| AU-ARB-2 | 维持原登记口径；**回填前 AU-6/AU-7 不视为可编码**（Core §2.9 音频输出原语回填时点约束，NW-ARB-4/IN-ARB-10 先例同构） |
| AU-ARB-3 | 维持原登记口径；**回填先于 AU-4 编码**（Asset §2.2/§7 v1-evolving 只增档登记时点约束） |
| AU-ARB-6 / AU-ARB-7 / AU-ARB-8 / AU-ARB-9 / AU-ARB-10 | 维持原登记口径 |

## 6. 复用说明

后续收口 Agent 遇到同类权衡时，可检索本文件与 AN-LEAF-1.md 及 MODULE-BATCH-ARB11-19.md 等历史仲裁记录，复用本批放行口径与 AN-LEAF-1 判定，避免重复对标 UE、重复人工仲裁。工单状态回写须对照 guardian 清单终态（PF-ARB-lessons 教训② / localization R2 教训在档）。
