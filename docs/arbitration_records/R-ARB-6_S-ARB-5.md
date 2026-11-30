# R-ARB-6 + S-ARB-5 · MemTag 归属一揽子（含 RAHI/Scene 两 Tag 合并裁决）—— 人工仲裁决议归档

> 归档性质：**【已决议】**。本文件为 guardian 待人工仲裁工单包的完整转录归档，取舍由人类架构师裁决。人工决议已输入（2026-11-28），见「八、人工决议」。
> 来源：.codebuddy/tmp/batch2_guardian_report.md（2026-11-28 第二批判定报告）。本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档（影响面文档修订由人或对应设计 Agent 执行）。
> 合并说明：R-ARB-6 与 S-ARB-5 为同类权衡（Core v1-frozen MemTag 枚举增补），guardian 判定合并为一揽子裁决，避免两次 ARB-D06。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | R-ARB-6 + S-ARB-5（合并工单包） |
| 模块 | RAHI / Scene |
| 标题 | MemTag 归属一揽子（Core v1-frozen 枚举增补，RAHI/Scene 两 Tag 合并裁决） |
| 判定 | ✅ 已决议（方案 A 一揽子，2026-11-28 人工架构师裁决） |
| 硬前置时限 | M3 渲染线程独立、M6 Scene 编码为硬前置时限（报告 §汇总）；**决议后 M3/M6 时限风险已关闭** |
| 涉及宪法/规约 | MEM-R01 / 04 §1.1（MemTag 枚举 v1-frozen）/ ARB-D06 |

## 二、权衡背景（guardian 原文转录）

- **R-ARB-6**：UE LLM（Low Level Memory）tracker 的 tag 按子系统独立注册（FLLMTagDef/LLM_SCOPE，可扩展）——UE 口径=独立 Tag，对齐需修订 Core v1-frozen MemTag 枚举。
- **S-ARB-5**：UE LLM tag 按子系统独立（同 R-ARB-6）——方案 A（增补 MemTag=Scene）需 ARB-D06 修订 v1-frozen 枚举；与 R-ARB-6 合并为一揽子。
- 联动自检：两案均 ⚠️，并入同一 MemTag 一揽子工单（v1-frozen 枚举只动一次，避免两次 ARB-D06）；一揽子成立，临时口径统一按 Temp 统计 + 面板标注。

## 三、候选方案

- **候选方案A**：增补 Core v1-frozen MemTag 枚举（RAHI 独立 Tag；Scene 独立 Tag），修订 04 §1.1 与机读 YAML。
- **候选方案B**：不动 v1-frozen 枚举，RAHI/Scene 相关分配临时挂靠既有 Tag（当前临时口径：按 Temp 统计 + 面板标注）。

## 四、UE 方案

UE LLM（Low Level Memory）tracker 的 tag 按子系统独立注册（FLLMTagDef/LLM_SCOPE，可扩展）——UE 口径=独立 Tag（RAHI 与 Scene 各自独立注册）。

## 五、冲突详情（条款号）

方案 A（增补枚举）触及 04 §1.1 MemTag 枚举 v1-frozen 与 MEM-R01，须走 ARB-D06；方案 B（维持现状）合规但与 UE 口径（子系统独立 Tag）相悖，长期造成内存统计粒度不足。

## 六、冲突代价

对齐 UE 需修订 Core v1-frozen MemTag 枚举 + 机读 YAML 同步 + ARB-D06 会签；维持现状则 RAHI/Scene 内存占用长期混入 Temp 统计，观测粒度不足（面板标注为过渡手段）。

## 七、可选路线（guardian 原文，未拍板）

1. ① 对齐 UE：修订 v1-frozen 枚举，一次性增补 RAHI/Scene 两 Tag（ARB-D06，M3/M6 前完成）
2. ② 折中：仅增补被实测证明有观测需求的 Tag（按数据驱动逐项增补，其余维持 Temp 归并）
3. ③ 维持自研现状（不动 v1-frozen 枚举，Temp 统计 + 面板标注为长期口径）

## 八、人工决议

- **决议**：**采用方案 A（一揽子）**——触发 ARB-D06 修订 Core v1-frozen MemTag 枚举：
  - 增补 `MemTag=RAHI` 与 `MemTag=Scene` 两个枚举值；
  - RAHI 内部内存（命令池/staging/句柄表）记 `Tag=RAHI`；
  - Scene 活跃 transition 上下文记 `Tag=Scene`；
  - UE LLM tag 按子系统独立注册口径采纳（FLLMTagDef/LLM_SCOPE 同构）。
- **附带结论**：方案 B（维持借用 `Tag=Temp`）否决；放弃"面板标注'含 RAHI'"临时口径；M3 渲染线程独立后归因断裂的返工风险就此消除。
- **影响面（ARB-D06 修订授权已由本决议给出）**：
  - Core 详设 MemTag 枚举定义增补两值 + 枚举版本递增记录；
  - docs/04 §1.1 MemTag 模型同步；
  - 机读 YAML（MEM-R01 相关）同步；
  - rahi 详设 R-ARB-6 相关表述、scene 详设 S-ARB-5 相关表述由 module-designer 回填（另行执行）。
- **硬前置消除**：M3/M6 时限风险关闭。
- **决议来源**：人工输入（人工架构师，2026-11-28）。
- **后续复用**：后续收口 Agent 遇同类"Core v1-frozen 枚举增补"权衡时，可检索本记录直接复用历史决议，无需重复对标 UE、无需重复人工仲裁（涉及 ARB-D06 修订授权范围以本记录影响面为准）。

## 九、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| rahi / scene | 2026-11-28 | 第二批 UE 对标判定，两案同类权衡合并为一揽子（MemTag v1-frozen 枚举增补），归档待人工仲裁 | engine-architecture-guardian ue-arch-reference 对标判定（batch2_guardian_report.md）；决议来源=待人工输入 |
| rahi / scene / core | 2026-11-28 | 已决议：采用方案 A 一揽子（ARB-D06 增补 MemTag=RAHI/Scene 两枚举值），ARB-D06 修订授权已给出，方案 B 否决；影响面为 Core 详设 MemTag 枚举 + docs/04 §1.1 + 机读 YAML 同步 + rahi/scene 详设回填（由人或对应设计 Agent 另行执行），M3/M6 时限风险关闭 | 人工输入（人工架构师，2026-11-28） |
