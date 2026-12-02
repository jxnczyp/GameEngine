---
name: orchestrator-event-driven-scheduling
overview: 将 GameEngine 流水线派发从"一轮一簇同步等待"升级为事件驱动流水线调度（方案 B）：只改 .codebuddy/agents/engine-orchestrator.md 的派发纪律文本，不改 pipeline_runner.py 与状态库，闸门语义零改动。
todos:
  - id: rewrite-orchestrator-discipline
    content: 重写 engine-orchestrator.md：事件驱动调度节（槽位预算24+返修预留4+完成即补位+乱序对账），并拆分"跳闸门禁令"与"同阶段多簇并行合法"两条
    status: completed
  - id: append-pipeline-status-v112
    content: docs/pipeline_status.md 追加 v1.12 事件驱动派发口径条目（记录槽位预算与单写者纪律）
    status: completed
    dependencies:
      - rewrite-orchestrator-discipline
  - id: dryrun-validate
    content: 用 [subagent:engine-orchestrator] 按新纪律预演当轮派发，对照 pipeline_runner.py next 输出核对并行度与闸门未越界
    status: completed
    dependencies:
      - append-pipeline-status-v112
  - id: fix-memory-cap
    content: 用 update_memory 修正记忆 88110334：并发上限 10 agents 已过时，旗舰订阅 99 tasks、工作集预算 24
    status: completed
---

## User Requirements
- 将 GameEngine 多 agent 流水线的编码期派发从"一轮一簇、同步等待全部返回"升级为**事件驱动流水线调度**（已确认方案 B）：主会话维护在飞集合与槽位预算，任一异步成员完成即对账→回写状态→重算就绪→立即补位；簇 N 进 testing（test-writer 在飞）时簇 N+1 的 implementer 已开跑，实现与测试流水线重叠。
- 并发上限修正：CodeBuddy 旗舰订阅可同时启动 **99 个 task**（此前"10 agents 上限"口径作废），但为防主会话上下文过载与并行失败风暴，设工作集预算 MAX_IN_FLIGHT=24，其中预留 4 槽给返修插队。
- 改动落点（已确认）：**仅改 `.codebuddy/agents/engine-orchestrator.md` 派发纪律文本** + `docs/pipeline_status.md` 派发口径增补条目；**不改 `pipeline_runner.py`、不动 `docs/pipeline_state.json` 状态库**（runner 已有 `next --json` 机器输出，槽位计数为主会话内存维护）。

## Product Overview
总控调度纪律升级：闸门语义（block/unblock 子图锁、DAG 就绪计算）完全不变，移除的是执行层过度保守的"同步等待"习惯；保留的防乱跑约束（单写者、事实源冻结+哈希守卫、职责边界）全部不放松。

## Core Features
- 事件驱动循环：完成一个成员→`update` 回写→重跑 `next`→空槽立即补位，不等波次
- 同阶段多簇并行合法化：`next` 输出多少就绪簇就并行派发多少（受槽位预算约束）
- 乱序对账纪律：按簇 id + 产物哈希对账后方可 `update`（对应历史乱序返回教训）
- 返修预留槽：compile-fail/测试返修走预留 4 槽插队，不阻塞主流水线


## Tech Stack
- 被改文件：`.codebuddy/agents/engine-orchestrator.md`（29 行 agent 定义，frontmatter tools: Read/Grep/Glob/Write）
- 口径记录：`docs/pipeline_status.md` 追加"编码阶段派发口径 v1.12（事件驱动）"条目
- 只读依赖：`tools/pipeline_runner.py`（plan/next/update/block/unblock/status，簇相位机 per-cluster，`next` 已输出 `dispatch_implementers_parallel`/`dispatch_test_writers_parallel` 逐叶并行派发包）

## Implementation Approach
1. **改写 orchestrator 约束第 2 条**："严格按闸门顺序派发，禁止跳闸门、禁止跨阶段并行乱跑"拆成两半——"禁止跳闸门"保留（闸门由 runner 图计算 + block/unblock 锁兜底）；"跨阶段乱跑"收窄为精确表述：**跨阶段混跑（设计未冻结派编码、实现未 tested 派下游）仍禁止；同阶段多簇并行强制执行**。
2. **新增事件驱动调度节**：槽位预算（MAX_IN_FLIGHT=24，返修预留 4，旗舰订阅上限 99 只是硬顶不是预算）、在飞集合维护、完成即补位循环、乱序对账（簇 id+哈希）、单写者（成员只回报结果，`update` 只由主会话串行执行）。
3. **不改代码的理由**：runner 的 DAG 校验/就绪计算/block 锁已兜底正确性；改代码有回归风险，且状态库"禁手改"软约束有先例（v1.7 对账回填教训）。槽位计数器是主会话内存态，不落盘。

## Performance & Reliability
- 吞吐：事件驱动消除了"波次长尾等待"，实现/测试跨簇重叠；预期多簇并行时流水线空闲时间趋近于零。
- 失败半径：MAX_IN_FLIGHT=24 而非 99，防大量并行失败（编译错/契约误解）同时冲击主会话对账；返修走预留槽。
- 正确性：不依赖 LLM 自觉——闸门正确性由 `pipeline_runner` 拓扑校验 + block 子图锁保证，事实源冻结由派发哈希守卫保证。

## Architecture Design

```mermaid
graph LR
    M[主会话 调度器] -->|next| R[pipeline_runner.py]
    R -->|就绪簇+派发包| M
    M -->|异步派发 implementer/test-writer| A1[成员 1]
    M -->|异步派发| A2[成员 2]
    M -->|异步派发| An[成员 n ≤24]
    A1 -->|回报结果 簇id+哈希| M
    M -->|串行单写者 update| S[(pipeline_state.json)]
    S --> R
```

## Directory Structure
```
GameEngine/
├── .codebuddy/agents/engine-orchestrator.md   # [MODIFY] 重写派发纪律：事件驱动+槽位预算+乱序对账，保留闸门/单写者/哈希守卫约束
└── docs/pipeline_status.md                    # [MODIFY] 追加"编码阶段派发口径 v1.12（事件驱动流水线）"条目
```


## Agent Extensions
### SubAgent
- **engine-orchestrator**
  - Purpose：新纪律落盘后，派发该 subagent 按新纪律预演当轮调度（基于 `pipeline_runner.py next` 输出产出并行派发计划），验证纪律文本可执行、无歧义
  - Expected outcome：预演产出多簇并行派发方案（当前态应覆盖 asset-B testing 续管 + asset-C 就绪即派），且未触碰禁改文件
