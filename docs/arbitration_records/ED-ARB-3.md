# ED-ARB-3 · 编辑器运行帧率与渲染帧率解耦 —— 对标归档记录

> 归档性质：ue-arch-reference 对标放行归档（非人工仲裁）。本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单背景（摘自 docs/editor_module_detailed_design.md §9）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| ED-ARB-3 | 编辑器运行帧率与渲染帧率解耦（编辑器 30Hz 节流省电） | 新增 | 影响手感；M6 观测后定 |

## 二、候选方案

编辑器 App/主循环 30Hz 节流省电，与渲染帧率解耦；M6 观测手感后决定是否落地。

## 三、UE 对标参考结论与源码依据（guardian 原文，照实归档）

**结论：✅ 兼容无冲突。**

UE 依据：
- `FEditorThrottleManager` + Editor Preferences "Use Less CPU when in Background"（后台降频）+ 视口 Realtime 开关。
- PIE 期间游戏全速、编辑器外壳降频，二者解耦。

本仓对照：30Hz 节流属 Editor/App 主循环内策略，不影响 S1/S2 共享同步点语义（跳帧时无命令入队即无 flush），可直接借鉴。

## 四、判定

✅ 兼容无冲突 —— 自动放行；M6 观测手感后决定落地节奏。

## 五、判定来源

engine-architecture-guardian 提交 ue-arch-reference 对标判定，2026-11-28 收口；非人工仲裁。

## 六、关联条款

- 新增（无既有宪法条款挂钩）
- 参考：ECS S1/S2 共享同步点语义（跳帧时无命令入队即无 flush）

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| editor | 2026-11-28 | 详设评审通过后对标放行 | ue-arch-reference 对标，非人工仲裁 |
