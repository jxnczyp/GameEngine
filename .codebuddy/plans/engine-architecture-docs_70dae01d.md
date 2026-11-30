---
name: engine-architecture-docs
overview: 在 /Volumes/data/work/GameEngine/docs/ 下产出一套分章节的非Demo级自研3D引擎架构文档（C++20 + Vulkan，多平台），包含架构总纲、规约宪法、各领域模型、路线图与人工仲裁决策点清单，并额外产出一份供校验Agent消费的机读规则清单（YAML）。不生成任何代码。
todos:
  - id: docs-structure-overview
    content: 撰写 docs/00_overview.md（项目定位、Demo与可用引擎验收标准）与 docs/01_modules_dag.md（顶层模块划分、依赖DAG文字描述、禁循环依赖）
    status: completed
  - id: docs-layers-contracts
    content: 撰写 docs/02_layers_contracts.md（五层各子系统职责、接口契约、禁止跨模块调用清单）
    status: completed
    dependencies:
      - docs-structure-overview
  - id: docs-constitution
    content: 撰写 docs/03_constitution.md（架构规约宪法：依赖/接口兼容/内存/线程规则、性能红线，区分静态可校验规则与人工仲裁点）
    status: completed
    dependencies:
      - docs-layers-contracts
  - id: rules-machine-readable
    content: 撰写 rules/engine_rules.yaml 机读规则清单（模块DAG边、API禁用清单、内存/线程规则、性能预算），条目编号与宪法双向映射
    status: completed
    dependencies:
      - docs-constitution
  - id: docs-memory-thread-gpu
    content: 撰写 docs/04_memory_thread_gpu.md（内存模型、线程模型、GPU同步模型，含帧并行与队列分族规约）
    status: completed
    dependencies:
      - docs-constitution
  - id: docs-asset-ecs
    content: 撰写 docs/05_asset_scene_ecs.md（资源管线异步加载/LRU/常驻标记、场景序列化、Archetype稀疏集ECS详设）
    status: completed
    dependencies:
      - docs-layers-contracts
  - id: docs-perf-risk-roadmap
    content: 撰写 docs/06_performance_redlines.md、docs/07_risks_tech_debt.md（权衡点、规则冲突场景、架构债预警）、docs/08_roadmap.md（分阶段路线图含验收标准）
    status: completed
    dependencies:
      - docs-constitution
      - docs-asset-ecs
  - id: docs-arbitration-review
    content: 撰写 docs/09_arbitration_decisions.md（人工仲裁决策点清单），并全库交叉校验编号一致性与DAG无环
    status: completed
    dependencies:
      - docs-perf-risk-roadmap
---


## 项目概述
为 /Volumes/data/work/GameEngine（当前为空目录）设计一套**非Demo、可实际开发小型3D游戏**的自研C++引擎总体架构。本任务为纯架构设计产出，**只输出架构文档，不生成任何代码**。

## 核心约束（全部写入架构规约文档）
- 语言 C++20；图形后端 Vulkan（RAHI 抽象层隔离），Mac 优先，需支持 iOS / Windows / macOS / Android / Linux 五平台
- 外部依赖白名单：ImGui（编辑器）、Jolt（物理）、stb、tinygltf；核心渲染/ECS/资源/数学库全部自研
- 顶层价值优先级固定不可漂移：① 架构可维护、模块低耦合 > ② 可控性能 > ③ 开发迭代速度 > ④ 极致极限性能
- 分层：RAHI渲染抽象层 / 核心系统层 / 场景层 / 编辑器层 / 应用层
- ECS：Archetype 稀疏集，禁止组件裸指针；资源系统：异步加载、LRU回收、常驻资源标记

## 交付物（用户已确认组织方式）
分章节多份 Markdown，存放于 `docs/`（总纲、模块DAG、分层契约、宪法、内存/线程/GPU模型、资源管线、ECS设计、性能红线、风险清单、路线图、仲裁清单），另附一份 `rules/engine_rules.yaml` 机读规则清单（模块依赖DAG、API禁用清单等）供校验Agent直接消费。文档需明确区分【静态可自动校验规则】与【人工冲突仲裁点】。

## 验收要求
覆盖9项交付内容：项目定位与验收标准（明确区分Demo与可用引擎）、模块DAG（禁循环依赖）、分层职责与禁止跨模块调用清单、三大模型（内存/线程/GPU同步）、资源管线与序列化与ECS详设、性能红线、风险与架构债预警、分阶段路线图（含验收标准）、人工仲裁决策点清单；全部文档交叉引用一致。
	

## 技术方案
本任务为纯文档产出，工作区为空目录，无需代码探索。采用"总纲先行、分层下钻、宪法收口"的写作策略：

1. **文档体系设计**：按用户确认的"分章节多份"方式建立 `docs/` 结构，每份文档单一职责，通过编号+交叉引用链接保持一致性；宪法文档为唯一权威规则源，其他文档引用而不复制规则条目，避免漂移。
2. **机读规则清单**：`rules/engine_rules.yaml` 采用 schema 化结构（modules/dag_edges/banned_apis/memory_rules/thread_rules/perf_budgets），与宪法文档条目一一对应（双向编号映射），供校验Agent消费。
3. **架构核心技术决策**（写入文档的技术内容）：
   - RAHI 层以 CommandBuffer + RHI 资源句柄（句柄索引而非裸指针）抽象 Vulkan，平台后端以编译期模块注册，Vulkan-first，其他后端留扩展点
   - ECS：Archetype + 稀疏集，实体=代际索引（generation counter 防悬垂），组件按值存储（SoA chunk），system 声明读写集支持未来并行
   - 资源系统：GUID 引用计数 + LRU 常驻分层，异步 IO 线程池 + 主线程提交，依赖图拓扑加载
   - 线程模型：主线程/渲染线程/工作线程池/IO线程 四角色，跨线程通信以任务队列+帧栅栏约束
   - GPU 同步：帧并行（N帧 in-flight）、按队列分族的 semaphore/fence 规约、传输/图形/计算队列分离
4. **一致性控制**：所有规则条目带唯一编号（如 CON-D01、MEM-R03、PERF-L01），机读 YAML 与宪法同步编号，风险清单中每条架构债关联到仲裁决策点。
