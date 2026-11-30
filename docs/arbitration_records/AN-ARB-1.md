# AN-ARB-1 · 姿态输出载体 —— 待人工仲裁工单归档

> 归档性质：**【待人工仲裁】**（未决议）。本文件为 guardian 权衡工单全文转录归档，取舍由人类架构师裁决。
> 来源：docs/animation_module_detailed_design.md §9（v1.1）。评审记录：R1 评审【通过】+ R2 修订复核【通过】（engine-architecture-guardian）。
> 流程降级记档：ue-arch-reference 代理当前不在可用代理清单，对标环节由 guardian 评审内含 UE 参照判定承担；本工单触碰存量冻结面，冲突兜底走 waiting-arbitration。
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | AN-ARB-1 |
| 模块 | Animation |
| 标题 | 姿态输出载体 |
| 状态 | 【待人工仲裁】未决议（设计文档默认表述不构成裁决） |
| 涉及规约 | ECS-R02/R01 / RenderView v1-frozen 面 / API-R05 |

## 二、决策点

姿态数据唯一权威载体的形态：Animation 采样结果以何种结构输出给消费方（Renderer 等）。工单关联：AN-ARB-7（级联归属联动）。

## 三、候选方案（详设 §9 转录）

- **候选方案①（A，设计文档默认表述）**：固定容量内联组件（MAX_POSE_BONES=128，PoseOutput 组件）。chunk 压力换消费方纯 ECS 拉取。
- **候选方案②（B）**：Animation 池 + 句柄。要求 Renderer→Animation 边，违 DAG——**已排除**。
- **候选方案③（C）**：姿态经 Core 双缓冲快照共享。需 Renderer/Animation 共享快照面，**触碰 RenderView/Camera v1-frozen 冻结面，须 ARB-D06 窗口**。

## 四、触碰面（guardian 初判）

- 方案 B：新增 Renderer→Animation 边，违 01 §3.1 边清单权威定义（DEP-R01），已排除。
- 方案 C：触碰 RenderView/Camera **v1-frozen 冻结面**，须走 ARB-D06 修订窗口——guardian 初判：超出可对标放行范围，维持 waiting-arbitration 登记口径，须人工仲裁。
- 设计文档默认按方案 A 表述（§2.2 姿态唯一权威载体 = PoseOutput 组件；禁止任何"Animation 池 + 裸指针外泄"形态），默认表述不构成裁决。

## 五、判定来源

来源 = animation 详设 §9；评审记录 = R1 通过 / R2 核销；guardian 初判 = 触冻结面，待人工输入。决议来源 = 待人工输入。

## 六、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| animation | 2026-11-28 | 详设评审通过后归档待人工仲裁（方案 C 触 RenderView v1-frozen 冻结面） | engine-architecture-guardian 评审提取；决议来源=待人工输入 |
