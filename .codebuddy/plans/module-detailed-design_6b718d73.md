---
name: module-detailed-design
overview: 在 docs/ 下为全部 10 个模块产出可冻结接口的正式模块详细设计文档（8 份运行时模块完整详设 + Editor/App 两份轻量版），每份覆盖 9 项必选条目（定位边界/签名级 API 契约/数据模型/时序/失败路径/性能预算/序列化/测试点/待仲裁项），禁止任何代码/CMake/shader/实现细节。每份完成后立即提交 engine-architecture-guardian 逐模块评审，修复至通过，最后产出总评审报告；未通过不进入编码阶段。
todos:
  - id: core-detailed-design
    content: 撰写 docs/core_module_detailed_design.md（公共类型 Handle/Result/MemTag/Job/EventBus/分配器签名级契约），用 [subagent:engine-architecture-guardian] 评审并修复至通过
    status: completed
  - id: math-detailed-design
    content: 撰写 docs/math_module_detailed_design.md，用 [subagent:engine-architecture-guardian] 评审并修复至通过
    status: completed
    dependencies:
      - core-detailed-design
  - id: ecs-detailed-design
    content: 撰写 docs/ecs_module_detailed_design.md（Archetype+稀疏集签名级契约），用 [subagent:engine-architecture-guardian] 评审并修复至通过
    status: completed
    dependencies:
      - core-detailed-design
  - id: rahi-detailed-design
    content: 撰写 docs/rahi_module_detailed_design.md（句柄/命令缓冲/上传队列契约），用 [subagent:engine-architecture-guardian] 评审并修复至通过
    status: completed
    dependencies:
      - core-detailed-design
  - id: asset-detailed-design
    content: 撰写 docs/asset_module_detailed_design.md（资源状态机/加载管线契约），用 [subagent:engine-architecture-guardian] 评审并修复至通过
    status: completed
    dependencies:
      - rahi-detailed-design
  - id: renderer-detailed-design
    content: 撰写 docs/renderer_module_detailed_design.md（FrameGraph/提取/调试绘制契约），用 [subagent:engine-architecture-guardian] 评审并修复至通过
    status: completed
    dependencies:
      - rahi-detailed-design
      - ecs-detailed-design
      - asset-detailed-design
  - id: scene-physics-detailed-design
    content: 撰写 docs/scene_module_detailed_design.md 与 docs/physics_module_detailed_design.md，用 [subagent:engine-architecture-guardian] 分别评审并修复至通过
    status: completed
    dependencies:
      - ecs-detailed-design
      - asset-detailed-design
  - id: editor-app-detailed-design
    content: 撰写 docs/editor_module_detailed_design.md 与 docs/app_module_detailed_design.md（轻量版：装配+生命周期），用 [subagent:engine-architecture-guardian] 评审并修复至通过
    status: completed
    dependencies:
      - renderer-detailed-design
      - scene-physics-detailed-design
  - id: review-summary-consistency
    content: 校验 10 份文档跨文档类型引用与错误码编号一致性，汇总待仲裁项回写 docs/09，用 [subagent:engine-architecture-guardian] 出具 docs/review_report.md 总评审报告
    status: completed
    dependencies:
      - editor-app-detailed-design
---

## 需求概述
将既有架构文档体系（docs/00~09 + rules/engine_rules.yaml）中的粗糙模块方案，完善为**可冻结接口**的正式模块详细设计文档，供架构收口官逐模块评审。产出为纯设计文档（Markdown），**禁止任何代码、shader、CMake、实现细节**。

## 覆盖范围（用户已确认）
全量 10 模块，共 10 份文档（`docs/xxx_module_detailed_design.md`）：
- 完整详设 ×8：Core、Math、RAHI、ECS、Asset、Renderer、Physics、Scene
- 轻量版 ×2：Editor、App（装配流程 + 生命周期为主，接口少）

## 每份文档必须覆盖的 9 项条目（缺项视为未完成）
1. **模块定位与边界**：单一职责、明确不做什么（边界裁剪）、依赖上下对照 DAG（docs/01）、禁止跨模块调用清单
2. **对外 API 契约（重点）**：全部公开类/结构体/函数签名、参数、返回值、错误码；线程约束（主线程/异步/GPU线程）；ABI 稳定性 v1 稳定接口标注
3. **数据模型**：核心数据结构、字段含义、内存布局、对齐要求；所有权模型；禁止持有的指针/引用类型（对照 ECS 规约 ECS-R02）
4. **关键流程文本时序图**：初始化/更新/销毁流程；异步路径、回调时机、等待点
5. **异常与失败路径**：分配失败/GPU报错/加载失败处理；降级策略；崩溃隔离方案
6. **性能预算与约束**：单帧 CPU 上限、内存/显存预估（对照 PERF-R01~R06）；热点函数复杂度 O(1)/O(n)；性能风险点、压测验收标准
7. **序列化/持久化规则**：版本兼容策略、字段新增/废弃规则（按需）
8. **测试点清单**：单元测试覆盖场景、边界 case、异常 case
9. **遗留待决策点**：灰色权衡项单独列出，交人工仲裁（关联 ARB-D01~D12）

## 评审流程（用户已确认）
逐模块评审：每份详设完成后立即提交 engine-architecture-guardian 评审 → 按评审意见修复 → 通过后进行下一份；全部通过后输出总评审报告。**未通过精细评审不进入编码阶段**。


## 技术方案
纯文档任务，无代码。采用“公共类型先行 → 依赖序逐模块下钻 → 逐模块评审收口”策略：

1. **公共类型定义源先行**：Core 模块详设最先完成，其中冻结全引擎公共类型（`Handle<T>{u32 index, u32 gen}`、`Result<T>` 错误码、MemTag、JobHandle、EventBus、分配器族），后续 9 份文档只引用不重复定义（DRY）。
2. **依赖序写作**：按 DAG 拓扑序（Math/Core:0 → RAHI/ECS:1 → Asset:2 → Physics/Scene:3 → Renderer:3 → Editor/App:4/5）逐份产出，保证上游契约冻结后再写下游，避免返工。
3. **契约复用既定约定**：签名级契约严格沿用已冻结约定——线程角色标注（[Game]/[Render]/[Any]/[IO]/[Physics]，THR-R01）、API-R01~R04 接口规约、坐标右手系 Y-up 米、chunk 16KB（ECS-R01）、in-flight=2（GPU-R01）；新增约定必须登记新编号并与宪法不冲突。
4. **评审闭环**：每份文档完成后调用 [subagent:engine-architecture-guardian] 执行评审（检查：9 项完整性、DAG 依赖一致性、禁调清单、线程约束、性能预算、与宪法规则冲突），评审意见回写修复后复审；每模块的评审结论记录在文档头部（评审状态/日期/意见摘要）。
5. **一致性收口**：全部完成后统一校验：跨文档类型引用一致、错误码编号无冲突、待仲裁项汇总登记到 docs/09、总评审报告产出（docs/review_report.md）。

### 性能与可靠性考量
- 文档间采用单向引用（下游引上游），禁止循环引用，与 DAG 同构。
- 每份文档的 API 契约表附带“复杂度列”（O(1)/O(n)/O(log n)）与“线程列”，供 guardian 直接审计。
- ABI 稳定接口分三档标注：`v1-frozen`（签名冻结）/ `v1-evolving`（允许新增）/ `internal`（不承诺）。

## 关键产物结构
```
docs/
├── core_module_detailed_design.md       # 公共类型定义源（Handle/Result/MemTag/Job/Event/Allocator）
├── math_module_detailed_design.md
├── rahi_module_detailed_design.md
├── ecs_module_detailed_design.md
├── asset_module_detailed_design.md
├── renderer_module_detailed_design.md
├── scene_module_detailed_design.md
├── physics_module_detailed_design.md
├── editor_module_detailed_design.md     # 轻量版
├── app_module_detailed_design.md        # 轻量版
└── review_report.md                     # 总评审报告（逐模块结论 + 遗留问题）
```


## Agent Extensions
### SubAgent
- **engine-architecture-guardian**
  - Purpose：逐模块评审详设文档——校验 9 项条目完整性、DAG 依赖与禁调清单一致性、签名级 API 契约的线程/ABI 标注、性能预算与宪法规则（DEP/API/MEM/THR/GPU/ECS/ASSET/PERF）冲突检测
  - Expected outcome：每份模块文档获得明确的通过/不通过结论与修复意见清单；全部修复后产出总评审报告，作为进入编码阶段的准入凭证
