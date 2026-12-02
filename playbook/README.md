# Playbook 条款库索引

> 本项目（多 agent 引擎流水线）踩坑经验的终态形态：可编译进 agent 定义的约束条款。
> 新项目设计 agents 时的用法见 `_meta/FORMAT.md` §4 编译规则。

## 目录

| 文件 | 角色 | 条款数 |
|---|---|---|
| `_meta/FORMAT.md` | 条目格式 + 编译规则 + 回流规则 | — |
| `universal.clausepack.md` | 全角色共用（落盘/回报/零再读/单写者/乱序对账/超时/哈希守卫） | U01–U09 |
| `roles/orchestrator.clausepack.md` | 总控/调度 | O01–O09 |
| `roles/designer.clausepack.md` | 详设 | D01–D07 |
| `roles/implementer.clausepack.md` | 编码 | I01–I07 |
| `roles/reviewer.clausepack.md` | 评审/guardian | R01–R06 |
| `roles/analyst.clausepack.md` | 需求分析 | A01–A07 |
| `roles/testwriter.clausepack.md` | 测试 | T01–T06 |

## 快速编译示例

```
新项目 implementer agent =
  基础模板（frontmatter + 职责一句话）
  + universal.clausepack（U01–U09 全量）
  + roles/implementer.clausepack（I01–I07）
  + 项目特化段（宪法摘要 / layout 契约 / model 字段）
  → .codebuddy/agents/implementer.md
```

编译时执行：条款冲突检查（FORMAT §4.2）→ 体积上限裁剪（§4.1）→ 保留证据号（§4.3）。

## 标签过滤

按 `_meta/FORMAT.md` §6 标签取用：`[通用]` 全编入；`[领域:cpp]`/`[领域:引擎]`/`[环境:codebuddy]` 按目标项目过滤；`[无效法]` 条目用于阻止重试。

## 回流

新项目踩坑 → 按 FORMAT §1 三级编译 → 修订条款 + 升证据版本 → git 版本化。
