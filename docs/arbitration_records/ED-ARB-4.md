# ED-ARB-4 · ImGui 窗口原生句柄授权 —— 对标归档记录

> 归档性质：ue-arch-reference 对标放行归档（非人工仲裁）。本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单背景（摘自 docs/editor_module_detailed_design.md §9）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| ED-ARB-4 | ImGui 平台后端绑定的窗口原生句柄授权（guardian 工单）：A=Core 在 DEP-R07 白名单目录提供绑定封装 API（扩展 authorization_lists 登记 Core 内部授权点）vs B=绑定上移 App 薄壳（扩名单含 App）vs C=authorization_lists 直加 Editor（ARB-D06 宪法变更） | guardian / DEP-R07 / API-R01 | 落定前 EditorInit 的 windowBinding 字段挂起冻结；方案 A 暴露面最小（倾向证据见评审报告） |

## 二、候选方案

1. **方案 A**：Core 在 DEP-R07 白名单目录提供绑定封装 API（扩展 authorization_lists 登记 Core 内部授权点）。
2. **方案 B**：绑定上移 App 薄壳（扩名单含 App）。
3. **方案 C**：authorization_lists 直加 Editor（需 ARB-D06 宪法变更）。

## 三、UE 对标参考结论与源码依据（guardian 原文，照实归档）

**结论：✅ 兼容无冲突（按方案 A 放行）。**

UE 依据：
- Slate `FSlateApplication` 持有窗口；`FGenericWindow` / `FWindowsWindow` 等平台实现独占原生句柄。
- UnrealEd 等上层模块零 HWND 直接接触。

本仓对照：方案 A = Core 在 DEP-R07 白名单目录提供绑定封装 API，Editor 经 windowBinding 消费抽象，无需宪法变更。

**附带合规判据（归档备查）：**
- 方案 B 违反 DEP-R03（平台条件编译仅限 Core 平台子层与 RAHI 后端子层）。
- 方案 C 同时违反 DEP-R03 与 API-R01，且需 ARB-D06 宪法变更。

## 四、判定

✅ 兼容无冲突 —— 按方案 A 放行，无需宪法变更。

**后续动作提示（归档备查）：** ED-ARB-4 按 A 落定后，由 orchestrator 回填设计文档 §2 windowBinding 与 §4 方案编号，EditorInit 由 v1-evolving 升档冻结。

## 五、判定来源

engine-architecture-guardian 提交 ue-arch-reference 对标判定，2026-11-28 收口；非人工仲裁。

## 六、关联条款

- DEP-R07（白名单目录 / authorization_lists 授权点）
- DEP-R03（平台条件编译仅限 Core 平台子层与 RAHI 后端子层）
- API-R01
- ARB-D06（宪法变更流程，方案 C 才需触发）
- 09_arbitration_decisions.md 冻结挂起项：Editor EditorInit（ED-ARB-4）

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| editor | 2026-11-28 | 详设评审通过后对标放行 | ue-arch-reference 对标，非人工仲裁 |
