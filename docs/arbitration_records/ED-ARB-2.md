# ED-ARB-2 · Gizmo 拾取实现归属 —— 对标归档记录

> 归档性质：ue-arch-reference 对标放行归档（非人工仲裁）。本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单背景（摘自 docs/editor_module_detailed_design.md §9）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| ED-ARB-2 | Gizmo 拾取实现归属：Editor 直调 Physics Raycast（合法依赖边，直查世界）vs 经 IRendererServices 屏幕空间拾取（GPU 拾取） | 新增 | Raycast 是 Physics 公共 API（Physics §2.3），Editor 直调无需中转；两案取舍归仲裁 |

## 二、候选方案

1. Editor 直调 Physics Raycast（Physics 公共 API，合法依赖边，直查世界）。
2. 经 IRendererServices 屏幕空间拾取（GPU 拾取）。

## 三、UE 对标参考结论与源码依据（guardian 原文，照实归档）

**结论：✅ 兼容无冲突。**

UE 依据：
- 点击选中走 GPU Hit-Proxy 通道：Renderer 侧 `FHitProxyMap` + Slate `FSceneViewport` 鼠标回读。
- Gizmo 拖拽本体是 `FWidget` 的 CPU 射线求交。
- Physics LineTrace 仅作为拖拽对齐 / 表面吸附的辅助手段。

本仓对照：两候选方案在本仓均为合法依赖边；UE 以 Renderer 通道为主、Physics 公共 API 为辅，按 UE 口径放行，取舍细节随 M6 面板迭代。

## 四、判定

✅ 兼容无冲突 —— 自动放行，取舍细节随 M6 面板迭代。

## 五、判定来源

engine-architecture-guardian 提交 ue-arch-reference 对标判定，2026-11-28 收口；非人工仲裁。

## 六、关联条款

- 新增（无既有宪法条款挂钩）
- 参考：Physics §2.3 公共 API（Raycast）

## 七、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| editor | 2026-11-28 | 详设评审通过后对标放行 | ue-arch-reference 对标，非人工仲裁 |
