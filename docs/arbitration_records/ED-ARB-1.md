# ED-ARB-1 · 编辑器崩溃隔离 —— 对标归档记录

> 归档性质：ue-arch-reference 对标放行归档（非人工仲裁）。本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单背景（摘自 docs/editor_module_detailed_design.md §9）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| ED-ARB-1 | 编辑器崩溃隔离（同进程维持 vs 独立进程/子面板隔离） | ARB-D05 / 07 D6 | M6 同进程起步；崩溃频率数据驱动复议 |

## 二、候选方案

1. 同进程维持（当前倾向，与 ARB-D05 选项 A 一致）：Play-In-Editor 快照恢复，M6 同进程起步。
2. 独立进程 + IPC 崩溃隔离。
3. 子面板级隔离（设计文档 §5 面板级 try-catch + 单面板禁用软隔离）。

## 三、UE 对标参考结论与源码依据（guardian 原文，照实归档）

**结论：✅ 兼容无冲突（同进程维持）。复用 ARB-D05 + 07 D6 存量记录，不重复仲裁。**

UE 依据：
- UnrealEd 模块的 `FUnrealEdEngine` / `UEditorEditorEngine` 与运行时引擎同进程运行。
- PIE 默认 "Run Under One Process"（同进程）；保留可选独立进程 PIE 作为逃生舱。
- 崩溃兜底依赖 CrashReporter 转储机制。

本仓对照：设计文档 §5 的面板级 try-catch + 单面板禁用软隔离超出 UE 基线，属加分项，不冲突。

## 四、判定

✅ 兼容无冲突 —— 同进程维持，自动放行；复用 ARB-D05 + 07 D6 存量记录，不重复仲裁。

## 五、判定来源

engine-architecture-guardian 提交 ue-arch-reference 对标判定，2026-11-28 收口；非人工仲裁。

## 六、关联条款

- ARB-D05（编辑器进程模型，09_arbitration_decisions.md，已倾向选项 A）
- 07 D6（risks_tech_debt 债务挂账）

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| editor | 2026-11-28 | 详设评审通过后对标放行 | ue-arch-reference 对标，非人工仲裁 |
