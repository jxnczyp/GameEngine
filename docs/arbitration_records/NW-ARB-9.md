# NW-ARB-9 · App→Network 上行消费边登记确认 —— 人工决议归档

> 归档性质：**【已决议】**（2026-11-29 人工确认登记落定）。工单原文批处理登记归档见同目录 NW-ARB-batch.md §二（R2/P2-3 口径改写版，含确认/撤回双路径与执行前置闸门）。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档；三处权威源与 network 详设 §1.3 的实际回填由人或对应设计 Agent 执行。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | NW-ARB-9 |
| 模块 | Network（含 App 侧边登记） |
| 标题 | App→Network 上行消费边登记核实回填 |
| 状态 | 【已决议】（2026-11-29 人工输入"确认登记"） |
| 性质 | 文档维护项（含人工口径确认闸门，R2/P2-3 口径改写） |
| 涉及规约 | DEP-R01 [AUTO] 机读（未登记即违规）/ 01 §3.1 边清单 / global_deps.md / engine_rules.yaml dag_edges / network 详设 §1.3 允许依赖表 |
| 关联 | NV-ARB-1 / LC-ARB-1 / ST-ARB-1（同构上行消费边工单，取 A 维持无边）；NW-ARB-batch.md 附带项（pipeline_status network 行 Profiler 观测边漏记订正，随同批执行） |

## 二、决策点与双路径（原文转录）

人工执行令口径"App→Network 上行消费边已在 DAG"与三处权威源现状冲突（01 §3.1 App 行 / global_deps.md / engine_rules.yaml dag_edges 均未登记该边），须人工一句话确认：

- **确认路径**：人工确认后三处权威源同步回填 App→Network 边 + pipeline_status.md network 行勘误随同批执行。
- **撤回路径**：口径撤回则 network 详设 §1.3 允许依赖维持 [core]（+Profiler 显式观测边）不变，App 消费面以未来新增边仲裁流程另行提请。

## 三、人工决议（2026-11-29）

- **人工输入：确认登记**——App→Network 上行消费边**登记为静态依赖边**（DEP-R01 [AUTO] 机读生效）。
- **三处权威源回填（确认路径全部生效）**：
  1. 01 §3.1 边清单 App 行增补 → Network 出边；
  2. global_deps.md 登记 App→Network 上行消费边；
  3. engine_rules.yaml dag_edges 登记 App→Network（DEP-R01 [AUTO] 机读校验生效面）。
- **network 详设 §1.3 边登记注记变更**：由"未登记 / 临时服务注入"（waiting-arbitration 口径）**改为已登记落定**——允许依赖表 App 消费面由临时服务注入路径转为静态依赖边承接，§1.3 注记随回填同步修订。
- **撤回路径关闭**：不启用；§1.3 维持 [core] 的口径不再适用。
- **同批附带项**：pipeline_status.md network 行 Profiler 观测边漏记订正（[core, profiler]，NW-ARB-batch.md 附带项口径）随本决议回填执行单同批执行，其余同构漏记行同批核查。

## 四、时点约束与执行面

- **回填时点**：先于 Network 叶子编码（DEP-R01 [AUTO] 机读校验生效前完成三处权威源同步，避免未登记即违规面）。
- **回填执行方**：人或对应设计 Agent（本目录仅登记归档，不改业务设计文档）。
- **编码约束解除**：确认前"任何 App→Network include 均为违规面"的禁令随登记落定解除，Network/App 叶子编码可依静态依赖边承接 App 消费面。

## 五、后续复用指引

| 同类权衡场景 | 直接引用 | 复用要点 |
|---|---|---|
| 上行消费边确认类工单（确认/撤回双路径 + 人工一句话确认闸门） | NW-ARB-9（本文件） | 执行令与权威源冲突必须先人工确认，确认即三处权威源同步回填，禁止回填前自行改边 |
| 上行消费边落定方式选择（静态边 vs 服务注入） | NW-ARB-9 vs NV-ARB-1/LC-ARB-1/ST-ARB-1 | Network 取确认登记静态边；Navigation/Localization/Streaming 取维持无边+服务接口注入——两种落定均为人工/对标放行先例，勿混引 |

## 六、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| network（含 app 边登记回填：01 §3.1 / global_deps.md / engine_rules.yaml dag_edges） | 2026-11-29 | 人工输入"确认登记"，App→Network 上行消费边登记为静态依赖边（DEP-R01 [AUTO] 机读），三处权威源回填、network 详设 §1.3 边登记注记由"未登记/临时服务注入"改为已登记落定；NW-ARB-9 闭环 | 人工输入（人工架构师，2026-11-29）；归档=knowledge-archiver（NW-ARB-9.md）；三处权威源与 §1.3 回填由人或对应设计 Agent 执行 |
