# Renderer 模块拆分文档（split_L1）

> 文档版本：v1（2026-11-28）
> 输入：`docs/renderer_module_detailed_design.md` v1.1（评审 R2 **通过**；RD-ARB-1~6 放行、RD-ARB-7 挂账待 Core 回填；**RD-ARB-6↔P-ARB-5 联动放行**——提取线程归属按方案 A 表述：提取属 Game 帧 S2 同步点内，[Game]，不预设方案 B）
> 冻结落卷（2026-11-29）：本层拆分契约冻结，叶子详设为权威生效版本
> 基准：`docs/ARCHITECTURE.md`、`docs/01_modules_dag.md` v1.3（`Renderer → [RAHI, Asset, ECS, Core, Math, Profiler]`，全图最宽合法边集；banned：`Renderer → Scene/Physics/Editor/App`）、`docs/02_layers_contracts.md`、`docs/03_constitution.md` v1.3、`rules/engine_rules.yaml`、`docs/global_deps.md` v1.3
> 输出目录：`docs/renderer/`（本文档为该模块拆分根文档）
> 上限规约：叶子模块预估业务 C++ 代码 ≤500 行（ARCHITECTURE.md 规约 4）
>
> **前置注记（边界口径，拆分全程遵守）**：
> 1. **RAHI 抽象面**：本模块全部 GPU 访问经 RAHI 抽象面（GPU-R03/DEP-R04）；模块内唯一允许触碰显式屏障授权面的位置见 fg_compile 特化禁令（authorization_lists，挂 ARB-D07）。
> 2. **帧图 Pass 组织**：除内建 Pass 清单（v1-evolving）外无裸 Pass（RD-ARB-1：当前无，准入挂 ARB-D07）。
> 3. **UI 呈现边界**（01 §2 UI 职责口径 + 本模块详设 §1.2）：UI 模块不依赖 renderer、无反向诉求；运行时 HUD 仅经调试绘制通道（DEP-R07），ImGui 属 Editor、本模块零 ImGui 符号；DebugDraw 不可用于运行时 UI。
> 4. **线程标注继承**：各叶子公共面线程标注（THR-R01）逐条继承详设 §2 口径（提取 [Game]/方案 A；帧图编译与录制 [Render]，M3 前 [Game] 合并运行，ARB-D08/RD-ARB-2 双模式兼容表述；查询/统计 [Any]），精细设计不得改写。

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1——Renderer = "场景数据 → GPU 命令的编译器"，三条主轴：数据轴（提取/剔除 → RenderView）、编译轴（帧图声明/编译/执行）、呈现轴（内建 Pass/材质/调试绘制）+ 两条支撑轴（相机/观测）与一条编排轴（模块生命周期）。
2. **按数据/职责拆分，不按文件/UI 切分**：帧图（声明模型/编译/屏障推导）与内建 Pass 实现（GPU 侧录制逻辑）是两类截然不同的职责——前者是"图与资源生命周期推导器"，后者是"各 Pass 的录制内容"，强行合并或按文件切都会破坏 v1-frozen 声明模型与 evolving Pass 清单的 ABI 档位边界（§2.7）。
3. **仲裁决议对拆分的影响**：
   - RD-ARB-6（方案 A）：提取为独立 [Game] 侧子块（extract+culling），与 [Render] 侧帧图编译/执行（framegraph）物理分离——方案 A/B 的切换点天然落在这两块的接缝（RenderView），拆分结构对方案 B 兼容（仅边界标注变化，不改叶子框架）；
   - **v1.4 修订**：RenderView→RenderViewSet（views 数组）/Camera 激活集/ExtractFrame 签名 Result<RenderViewSet>；本节 v1 表述（接缝=RenderView）为历史口径，叶层详设为权威（宪法 v1.4，工单包 ⑨）。
   - RD-ARB-1：不设裸 Pass 基建子块；
   - RD-ARB-3（2 级联 CSM 当前）：ShadowCSM 归 scene_passes 叶内，不设独立阴影子块；
   - RD-ARB-4（遮挡剔除 M8+ 预留）：culling 叶内仅预留接口位，不实现、不设子块；
   - RD-ARB-5（排序键=实体序号，v1-frozen）：排序语义归属 extract 叶子唯一定义点；
   - RD-ARB-7（Core DoubleBufferArena 契约回填挂账）：arena 实例归属/容量配置归 lifecycle 叶，溢出路径按 Core 详设现状表述，回填不改变拆分框架。
4. **行数收敛**：全模块预估业务 C++ ≈3170 行（明细见 §2/§3 各叶）。第一层聚合后 framegraph ≈850、builtin_passes ≈740 两块超 500，标记【非叶子】下钻第二层；其余七块 ≤500 为叶子。

---

## 2. 第一层拆分（L1）

> **v1.4 修订**：RenderView→RenderViewSet（views 数组）/Camera 激活集/ExtractFrame 签名 Result<RenderViewSet>；本节各叶依赖列中 common_types=RenderView 单结构的表述为历史口径，叶层详设为权威（宪法 v1.4，工单包 ⑨）。

### REND-1 帧图核心 framegraph【非叶子，继续拆分 → 第二层 REND-1a/1b/1c】

| 项 | 内容 |
|---|---|
| 职责边界 | 帧图全部三阶段：声明（虚拟资源/Pass 声明模型，v1-frozen）、编译（生命周期分析/资源别名/屏障推导，internal）、执行编排（Pass 调度/异步队列降级/Submit/Present）。**不含**任何内建 Pass 的录制内容（归 REND-2） |
| 详设章节映射 | §2.3（FrameGraphBuilder/Compile/Execute 全部）、§4.2 帧图段、§4.3 交换链重建（执行侧触发点）、§5 帧图 Compile 失败/DeviceLost 两行、§8 帧图类测试点 |
| 依赖 | 模块内：common_types（模块级契约头）；外部：RAHI（CmdBuffer/Submit/Present/QueueType）、Core（容器/arena/Result）、Math（相机矩阵消费）、Profiler |
| 预估业务 C++ 行数 | ≈850（声明 ≈290 + 编译 ≈360 + 执行 ≈200） |
| 下钻理由 | 超 500 行上限；声明/编译/执行三阶段接口面清晰（builder → CompiledFrame → 执行编排），单向数据流无强耦合回边 |
| 豁免标注 | 无（越界预案见 §6 移交说明） |

### REND-2 内建 Pass 集 builtin_passes【非叶子，继续拆分 → 第二层 REND-2a/2b】

| 项 | 内容 |
|---|---|
| 职责边界 | 详设 §2.3 内建 Pass 清单（v1-evolving，M3 交付集）7 个 Pass 的 setup/execute 录制实现。**不含**帧图机制本身（声明模型/屏障推导归 REND-1）、不含材质变体逻辑（归 REND-5，Pass 只调 BindMaterial） |
| 详设章节映射 | §2.3 内建 Pass 清单行、§4.2 录制段、§5 材质 fallback 行（消费侧）、§6 Pass 录制预算、§8 重建/性能测试点消费侧 |
| 依赖 | 模块内：framegraph（builder 声明面）、material（BindMaterial）、debugdraw（DebugOverlay 只读顶点池）、common_types（RenderView）；外部：RAHI（CmdBuffer 录制）、Math、Profiler |
| 预估业务 C++ 行数 | ≈740（场景 Pass ≈440 + 后处理/调试 Pass ≈300） |
| 下钻理由 | 超 500 行上限；"几何/深度/光照路径 Pass"（消费 RenderView 几何与光照数据）与"呈现链 Pass"（Skybox/Tonemap/DebugOverlay，不消费场景实例数据）按数据消费面天然分组 |
| 豁免标注 | 无 |

### REND-3 提取与排序 extract【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | ExtractFrame 全部（THR-R05 核心契约）：只读 World 提取静态/动态网格实例（SOA 批量块）、灯光集、全局环境参数；Asset 句柄代际校验与失效跳过计数；RenderView 排序语义（不透明 front-to-back / 透明 back-to-front + 实体序号稳定序，v1-frozen，RD-ARB-5）唯一定义点。**线程归属 [Game]（方案 A，RD-ARB-6 默认表述）** |
| 详设章节映射 | §2.2 全部、§3.1 实例数据布局与"禁止持有"清单、§4.2 提取段、§5 相机缺失/句柄失效两行、§6 ExtractFrame 预算与热点、§8 提取/排序测试点 |
| 依赖 | 模块内：camera（相机句柄/视锥参数）、culling（并行剔除调用）、common_types（RenderView/实例块类型消费）；外部：ECS（const QueryView 只读）、Asset（句柄代际校验）、Math（SOA 遍历）、Core（FrameArena/Result） |
| 预估业务 C++ 行数 | ≈420（SOA 实例收集 ≈250 + 排序 ≈100 + 句柄校验/灯光/环境参数 ≈70） |
| 不再下钻理由 | ≤500 行；提取与排序共享 RenderView 产物与 v1-frozen 排序语义（RD-ARB-5），切开导致冻结语义跨文件漂移；剔除虽被调用但为独立数据变换职责（独立叶子） |
| 豁免标注 | 无 |

### REND-4 可见性剔除 culling【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 视锥剔除（必须）：实例 SOA 分块 → Core JobSystem 并行提交（Parallel 队列）→ 批量 SOA Frustum 测试 → 结果位集写回 arena；剔除统计（visible/culled）；遮挡剔除仅预留接口位（M8+，RD-ARB-4 未决不实现）；Job 超时降级串行路径 |
| 详设章节映射 | §3.2 全部、§5 剔除 Job 超时行、§6 剔除预算、§8 剔除测试点 |
| 依赖 | 模块内：common_types（实例 SOA 块）；外部：Math（批量 Frustum，§6 联动预算）、Core（JobSystem）、Profiler |
| 预估业务 C++ 行数 | ≈180（分块/Job 编排 ≈80 + SOA 测试回写 ≈60 + 降级/统计 ≈40） |
| 不再下钻理由 | ≤500 行；单算法域（一次数据变换：实例集 → 可见性位集），无内部职责断层 |
| 豁免标注 | 无 |

### REND-5 材质系统 material【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | BindMaterial（签名 v1-frozen）：按关键字集合静态组合的管线变体表（初始化期注册，上限 256 编译期报错）；材质排序键比较（热点）；Pipeline 缺失 fallback 粉红管线 + DEBUG 告警计数 |
| 详设章节映射 | §2.4 全部、§5 材质 Pipeline 缺失行、§6 材质排序键热点与变体爆炸风险点、§8 材质测试点 |
| 依赖 | 模块内：无（common_types 仅消费）；外部：RAHI（Pipeline/管线面）、Asset（MaterialHandle/.kmat 句柄消费）、Core（Result/告警计数）、Profiler |
| 预估业务 C++ 行数 | ≈240（变体表构建/查找 ≈120 + BindMaterial ≈80 + 排序键/fallback ≈40） |
| 不再下钻理由 | ≤500 行；变体表、绑定、fallback 共享同一份变体元数据与失败路径约定，单一职责内聚 |
| 豁免标注 | 无 |

### REND-6 调试绘制 debugdraw【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | DebugDrawLine/Box/Sphere/Text（签名 v1-frozen）：调试顶点池双缓冲交换（当帧池 [Game] 写 → DebugOverlay Pass [Render] 读）；life>0 持久项自旋保护有界环形缓冲（≤64KB，溢出淘汰最旧）；Release 构建整体裁剪宏 |
| 详设章节映射 | §2.5 全部、§6 DebugDraw 池写入热点、§8 调试绘制测试点 |
| 依赖 | 模块内：common_types（顶点池类型）；外部：Math（Vec3/AABB/Sphere）、Core（容器/宏开关） |
| 预估业务 C++ 行数 | ≈190（绘制 API/顶点写入 ≈90 + 环形缓冲 ≈60 + 双缓冲/裁剪 ≈40） |
| 不再下钻理由 | ≤500 行；"写入侧 API + 池结构"为一个双缓冲通道的两半（04 §2.3），切开破坏通道完整性 |
| 豁免标注 | 无 |

### REND-7 相机管理 camera【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | Camera 类型（v1-frozen 唯一定义点）、RegisterCamera/MainCameraHandle（[Game]）、相机句柄表与 NotFound 失败路径；**Camera 类型定义于本叶契约头**（跨叶唯一定义点，extract/framegraph/lifecycle 仅消费） |
| 详设章节映射 | §2.1 全部、§5 相机缺失行 |
| 依赖 | 模块内：无；外部：ECS（单例集组件注册消费）、Math（Mat4/Rect）、Core（Handle/Result） |
| 预估业务 C++ 行数 | ≈90 |
| 不再下钻理由 | ≤500 行；单类型 + 两入口的最小职责块 |
| 豁免标注 | 无 |

### REND-8 观测与显存记账 stats【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | RenderStats 类型与 QueryRenderStats（[Any]，PERF-R01/R03 红线数据源）；StatsBudgetBreach 事件发布（Core 事件总线，drawCalls 超 80% 预警线——阈值来自 Init 配置，不硬编码 PERF 副本）；渲染目标显存本地记账 renderTargetBytes（MEM-R07 Renderer 份额，不入 Asset 账本）；错误码 0x0006 段子表 |
| 详设章节映射 | §2.6 全部、§3.3 全部、§4.2 回写段、§8 性能测试点数据源侧 |
| 依赖 | 模块内：common_types（RenderStats 类型消费）；外部：Core（事件总线/Result）、Profiler |
| 预估业务 C++ 行数 | ≈130（统计聚合/查询 ≈60 + 显存记账 ≈40 + 事件/错误码 ≈30） |
| 不再下钻理由 | ≤500 行；纯观测记账面，无逻辑断层 |
| 豁免标注 | 无 |

### REND-9 模块生命周期 lifecycle【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | Init（RAHI CreateDevice 经 RAHI 流程、内建 Pass 注册、材质变体表构建、DebugDraw 池/双缓冲 arena 预分配、ECS 组件注册 + ComponentSerializerHooks 提供 Scene、预算 <200ms）；关停（THR-R09 渲染段：停产帧 → 剔除 Job 取消/等待 → 自有渲染目标 RAHI Destroy 入帧尾安全队列 → Asset 句柄 Release/Unload 归还（**无 Destroy 权**）→ FlushIdle 排空校验 → DestroyDevice）；交换链重建编排（重建标志 → Pass 边界检查 → 渲染目标随建随毁，GPU-R06）；DoubleBufferArena 实例归属与容量配置（arena 物理分配启动期一次性，稳态零分配） |
| 详设章节映射 | §4.1、§4.3、§4.4 全部、§3.1 arena 所有权段、§7 序列化钩子段、§8 合规测试点关联 |
| 依赖 | 模块内：全部其他叶子（编排 Init/关停/注册/重建，**唯一全向编排边**）；外部：RAHI（CreateDevice/DestroyDevice/FlushIdle）、Asset（句柄归还）、ECS（组件注册）、Core |
| 预估业务 C++ 行数 | ≈330（Init ≈120 + 关停序 ≈90 + 重建编排 ≈60 + 组件注册/序列化钩子 ≈60） |
| 不再下钻理由 | ≤500 行；Init/关停/重建共享同一份模块状态表与依赖编排矩阵，切分将引入状态双维护（同 App 拆分 R-AP-1 教训） |
| 豁免标注 | 无 |

---

## 3. 第二层拆分（REND-1、REND-2 下钻）

### REND-1a 帧图声明 fg_declare【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | FrameGraphBuilder 声明模型（v1-frozen 唯一定义点）：DeclareTexture/DeclareBuffer（虚拟资源注册表、物理资源按生命周期别名/分配的声明侧数据）、AddPass（PassDesc 读写声明/setup/execute 载体、async QueueType 声明）；内建 Pass 注册表载体（REND-9 Init 期注册、REND-1c 每帧消费的对接面在此定义） |
| 详设章节映射 | §2.3 FrameGraphBuilder 段全部（声明方法）、§2.7 声明模型 v1-frozen 行 |
| 依赖 | 模块内：无（common_types 按需）；外部：RAHI（TexDesc/QueueType 类型面）、Core（容器/Result） |
| 预估业务 C++ 行数 | ≈290（builder API ≈90 + 虚拟资源注册表 ≈110 + 声明校验 ≈90） |
| 不再下钻理由 | ≤500 行；声明模型为 v1-frozen ABI 面，整体冻结防漂移 |
| 豁免标注 | 无 |

### REND-1b 帧图编译 fg_compile【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | Compile 全部：Pass 图校验（读写环/缺输出 → InvalidPassGraph/CompileFailed 诊断）、资源生命周期分析与物理别名、**屏障表自动推导（GPU-R03 唯一合法落点）**、CompiledFrame 组装（含剔除+排序消费位） |
| 详设章节映射 | §2.3 Compile 行、§2.6 错误码 0001/0002、§5 Compile 失败行、§8 帧图测试点（别名/读写环/屏障一致性/async 降级） |
| 依赖 | 模块内：fg_declare（消费声明产物）、common_types；外部：RAHI（**CmdPipelineBarrierExplicit 授权调用面，见特化禁令**）、Core、Profiler |
| 预估业务 C++ 行数 | ≈360（图校验 ≈90 + 生命周期/别名 ≈130 + 屏障推导 ≈100 + CompiledFrame 组装 ≈40） |
| 不再下钻理由 | ≤500 行；生命周期分析/别名/屏障推导三者共享同一张资源生命周期图，为强耦合算法集，**不强行切割**（拆开会破坏 GPU-R03 推导正确性论证的整体性） |
| 豁免标注 | 无（若精细设计超 500 行，**不做二次切割**，整体走【拆分豁免，待仲裁】交收口 Agent；预案登记见 §6） |

### REND-1c 帧图执行 fg_execute【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | Execute 与每帧编排：取 builder → 内建 Pass 逐个声明（消费 fg_declare 注册表）→ Compile 调用 → 各 Pass execute 录制（CmdBuffer 经 RAHI AcquireCmdBuffer）→ RAHI Submit/Present；async Compute 能力缺失降级（C7）；交换链重建标志的 Pass 边界检查点；DeviceLost 隔离路径消费（RAHI §5，跳帧重试，连续 N 帧 → 上层决策）；线程双模式兼容（M3 前 [Game] 合并运行，ARB-D08/RD-ARB-2） |
| 详设章节映射 | §2.3 Compile/Execute 行、§4.2 渲染帧段、§4.3 全部（消费侧）、§5 DeviceLost 行、§8 重建/降级测试点 |
| 依赖 | 模块内：fg_compile（CompiledFrame）、fg_declare（builder/注册表）、REND-2a/2b（内建 Pass 注册表消费）、stats（计时埋点）、common_types（RenderView 消费）；外部：RAHI（AcquireCmdBuffer/Submit/Present）、Core、Profiler |
| 预估业务 C++ 行数 | ≈200（每帧编排 ≈90 + 异步降级 ≈50 + Submit/Present ≈40 + 重建检查 ≈20） |
| 不再下钻理由 | ≤500 行；编排逻辑单一序列轴 |
| 豁免标注 | 无 |

### REND-2a 场景 Pass 集 scene_passes【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 消费 RenderView 场景数据的 4 个 Pass：ShadowCSM（2 级联，RD-ARB-3 当前口径）、GBuffer-lite/前向 DepthPrepass、ForwardOpaque、ForwardTransparent；各自 setup/execute 录制实现 |
| 详设章节映射 | §2.3 内建 Pass 清单前 4 项、§4.2 录制段、§6 录制预算分配、§8 排序消费侧测试 |
| 依赖 | 模块内：fg_declare（builder 声明面）、material（BindMaterial）、common_types（RenderView/实例块消费）；外部：RAHI（CmdBuffer）、Math |
| 预估业务 C++ 行数 | ≈440（ShadowCSM ≈130 + DepthPrepass ≈80 + ForwardOpaque ≈110 + ForwardTransparent ≈120） |
| 不再下钻理由 | ≤500 行；四 Pass 共享同一份 RenderView 几何/灯光消费约定与 BindMaterial 调用面 |
| 豁免标注 | 无 |

### REND-2b 呈现链 Pass 集 post_passes【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 不消费场景实例数据的 3 个 Pass：Skybox、Tonemap+Present（Present 为帧尾出口）、DebugOverlay（只读调试顶点池——**只读，禁止反向写 debugdraw 池**）；后处理参数为场景数据（v1-evolving 结构），本叶只消费不决策 |
| 详设章节映射 | §2.3 内建 Pass 清单后 3 项、§1.2 HUD 边界行、§2.5 消费侧契约 |
| 依赖 | 模块内：fg_declare（builder 声明面）、debugdraw（顶点池只读消费）、common_types；外部：RAHI（CmdBuffer）、Math |
| 预估业务 C++ 行数 | ≈300（Skybox ≈80 + Tonemap+Present ≈110 + DebugOverlay ≈110） |
| 不再下钻理由 | ≤500 行；三 Pass 同属"呈现链"数据消费面（与场景数据无关），分组依据为数据轴而非 UI 面板 |
| 豁免标注 | 无 |

---

## 4. 模块内依赖子图（无环声明）

**记法统一：A→B = A 依赖 B（箭头指向被依赖方）**。模块级契约头 `renderer_common_types.h`（RenderView/实例 SOA 块/RenderStats 类型唯一定义点，仅类型无逻辑，不属于任何叶子私有；先例 = App `app_runtime_state.h`）：

> **v1.4 修订**：RenderView→RenderViewSet（views 数组）/Camera 激活集/ExtractFrame 签名 Result<RenderViewSet>；本节 common_types=RenderView 单结构的表述为历史口径，叶层详设为权威（宪法 v1.4，工单包 ⑨）。

```
                    renderer_common_types.h（模块级契约头，纯类型）
                         ↑ 全体叶子只读消费
camera（Camera 类型契约头, 无内部出边）    stats（RenderStats 聚合/事件/显存记账）
   ↑                                        ↑
extract（[Game] 提取+排序） ──调用──▶ culling（并行剔除）          
   ↑                                       
fg_declare（声明模型 v1-frozen）◀── fg_compile（校验/别名/屏障推导）◀── fg_execute（每帧编排/执行）
   ↑              ↑                                ↑（builder/注册表）
   │              └── material（BindMaterial）◀── scene_passes（Shadow/Depth/Forward×2）
   │                                                  fg_execute ──注册表消费──▶ post_passes（Skybox/Tonemap/DebugOverlay）
   └──（scene_passes / post_passes 经 builder 声明面）                     post_passes ──只读──▶ debugdraw（调试顶点池）

lifecycle（Init/关停/重建/组件注册）──编排──▶ 全部其他叶子（唯一全向编排边，单向出边）
```

- **拓扑序**：common_types → {camera, stats, fg_declare, material, debugdraw, culling} → extract（→camera,culling）→ fg_compile（→fg_declare）→ {scene_passes, post_passes}（→fg_declare/material/debugdraw）→ fg_execute（→fg_compile,fg_declare,scene_passes,post_passes,stats）→ lifecycle（→全部）。**无环**；
- RAHI.CmdPipelineBarrierExplicit 调用面仅 fg_compile 一叶（authorization_lists：`RAHI.internal, Renderer.FrameGraph`；FrameGraph 授权挂 ARB-D07）；
- RAHI CreateDevice/DestroyDevice 调用仅 lifecycle 一叶（对齐 App 详设 P1-2 边界定性）；
- 模块级出边全部落在 DAG 合法集 `[RAHI, Asset, ECS, Core, Math, Profiler]` 内（global_deps.md v1.3 line 16 / engine_rules.yaml dag_edges），**叶子级依赖不引入父模块边集之外的新模块**。

---

## 5. 各叶子禁止调用清单（统一 + 特化）

**统一禁令（全部叶子）**：
- Scene/Physics/Editor/App 全部符号（banned_edges / DEP-R02）；ImGui/ImVec 一切符号（DEP-R07）；Vulkan 原生符号（`vk*/Vk*`/vulkan 头，DEP-R04——GPU 全程经 RAHI 抽象面）；
- ECS World **可变** API 一切符号（THR-R05；只允许 const QueryView/只读面；合规测试口径：对 World 可变 API 符号引用恒为零）；
- 裸 new/malloc/free（MEM-R01，容器绑引擎 allocator）；std::thread/pthread_create（THR-R06，并行只经 Core JobSystem）；平台 OS 条件编译宏（DEP-R03）；
- 帧图之外手写任何 barrier（GPU-R03）；对 Asset 管辖句柄（材质/网格等）调用 RAHI Destroy（§4.4：GPU 实体由 Asset evictor 销毁，防双重销毁）；
- PERF 阈值硬编码副本（06 §3：预警线从 Init 配置派生）。

**特化补充**：
- extract：禁止缓存跨帧 ECS 指针（只读快照）；产物指针不得逃出 RenderView 边界；除材质/Pipeline 句柄外禁持任何裸资源指针（§3.1"禁止持有"清单逐条落实）；禁止实现遮挡剔除（RD-ARB-4 未决）；
  - **v1.4 修订**：RenderView→RenderViewSet（views 数组）/Camera 激活集/ExtractFrame 签名 Result<RenderViewSet>；本条"逃出 RenderView 边界"的 v1 表述为历史口径（语义不变，边界对象随 RenderViewSet 更名），叶层详设为权威（宪法 v1.4，工单包 ⑨）。
- culling：遮挡剔除仅预留接口位，禁止任何实现体；Job Wait 必须有界超时（THR-R08）；
- fg_declare：禁止出现屏障推导/别名逻辑（归 fg_compile，防声明/编译职责渗透）；
- fg_compile：CmdPipelineBarrierExplicit 为**模块内唯一授权调用点**（authorization_lists，ARB-D07 落定前语义按现行名单）；
- fg_execute：禁止对 DeviceLost 自行 Fatal 决策（连续 N 帧上交上层）；禁止绕过注册表直接调用 Pass 私有实现（编排面仅经 fg_declare 注册表）；
- material：变体表超 256 必须编译期报错；禁止自建 GPU 资源销毁路径；
- debugdraw：禁止用于运行时 UI（DEP-R07 边界）；DebugDrawText 必须保留 Release 宏裁剪；
- scene_passes：禁止读写调试顶点池（归 post_passes 的 DebugOverlay 只读通道）；
- post_passes：DebugOverlay 对调试顶点池**只读**；后处理参数禁止模块内决策（场景数据，详设 §1.2）；
- stats：禁止硬编码 DrawCall 预警阈值（从 RendererConfig.drawCallWarnRatio 读取）；
- lifecycle：对 Asset 管辖句柄只走 Release/Unload 归还；渲染目标 Destroy 必须入帧尾安全队列（MEM-R06 唯一入口）。

---

## 6. 叶子清单汇总

| # | 叶子 | 层级 | 预估业务 C++ 行数 | 豁免 |
|---|---|---|---|---|
| 1 | fg_declare（帧图声明模型） | L2 | ≈290 | 否 |
| 2 | fg_compile（编译/别名/屏障推导） | L2 | ≈360 | 否（超限预案=整体豁免仲裁，见 §4 越界提示） |
| 3 | fg_execute（执行编排/Submit/Present） | L2 | ≈200 | 否 |
| 4 | scene_passes（Shadow/Depth/Forward×2） | L2 | ≈440 | 否 |
| 5 | post_passes（Skybox/Tonemap/DebugOverlay） | L2 | ≈300 | 否 |
| 6 | extract（提取+排序，[Game]） | L1 | ≈420 | 否 |
| 7 | culling（并行剔除） | L1 | ≈180 | 否 |
| 8 | material（材质系统） | L1 | ≈240 | 否 |
| 9 | debugdraw（调试绘制） | L1 | ≈190 | 否 |
| 10 | camera（相机管理） | L1 | ≈90 | 否 |
| 11 | stats（观测/显存记账） | L1 | ≈130 | 否 |
| 12 | lifecycle（模块生命周期） | L1 | ≈330 | 否 |

全模块合计 ≈3170 行；**全部 12 个叶子 ≤500 行（最大 scene_passes ≈440），满足停止条件**；无【拆分豁免，待仲裁】项（fg_compile 为登记在案的潜在豁免点，见下）。

---

## 7. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 叶子预估行数 ≤500 | ✅ 12 叶全过，最大 440（scene_passes） |
| 是否需要 split_L2 | ✅ 已内嵌完成（REND-1/REND-2 下钻 → REND-1a/1b/1c、REND-2a/2b），无第三层需要 |
| 循环依赖 | ✅ 无：模块内依赖子图（§4）拓扑序单向；REND-2 ↔ REND-1 的 Pass↔builder 关系为注册表单向消费（passes→fg_declare，fg_execute→passes），无回边；lifecycle 全向编排为单向出边 |
| DAG 合法性 | ✅ 全部叶子外部依赖 ⊆ 父模块边集 [RAHI, Asset, ECS, Core, Math, Profiler]（global_deps.md v1.3 / engine_rules.yaml dag_edges / 01 §3.1 三方一致）；未触碰 banned_edges（无 Scene/Physics/Editor/App、无 ImGui、无 Vulkan 原生） |
| 依赖图一致性 | ✅ §4 子图与 §2/§3 各叶依赖列一致；记法统一 A→B = A 依赖 B |
| 粒度合理性 | ✅ 按数据/职责轴切分（数据轴：extract/culling；编译轴：fg×3；呈现轴：passes×2/material/debugdraw；支撑轴：camera/stats；编排轴：lifecycle）；未按文件或 UI 面板切分 |
| 仲裁决议落实 | RD-ARB-1→无裸 Pass 基建；RD-ARB-2/ARB-D08→fg_execute 双模式兼容表述；RD-ARB-3→ShadowCSM 叶内不设子块；RD-ARB-4→culling 仅预留接口；RD-ARB-5→排序语义 extract 唯一定义点；RD-ARB-6（方案 A）→extract [Game] 与 framegraph [Render] 物理分离，接缝=RenderView，方案 B 兼容；RD-ARB-7→arena 归属 lifecycle、按 Core 现状表述不预设回填内容 |
| 详设文档改动 | 未修改 |
| API/时序/代码 | 未设计（仅职责边界、依赖与禁止清单；注册表机制等细节留精细设计） |
| UI 边界 | ✅ 无 UI 反向诉求面：UI 模块不入本模块任何叶子依赖；HUD 仅 debugdraw 通道；ImGui 零引用入统一禁令 |
| 越界风险点提示 | ① fg_compile（生命周期/别名/屏障推导强耦合算法集）：若精细设计超 500 行，**不做二次切割**，整体标【拆分豁免，待仲裁】交收口 Agent；② scene_passes 若 ShadowCSM 级联逻辑膨胀超限，裁剪方向=ShadowCSM 独立成叶（届时再评估，非本层决策）；③ extract 若排序/校验膨胀，优先将灯光/环境参数收集数据表化 |

---

## 8. 移交说明

1. 本拆分文档提交 **engine-architecture-guardian** 校验：模块内依赖子图无环（§4 拓扑序）、叶子依赖 ⊆ 父模块 DAG 边集、粒度合理性（12 叶全部 ≤500）。
2. Guardian 通过后，12 个叶子进入 **module-designer** 精细设计：各叶公共 API 线程标注（THR-R01）逐条继承详设 §2 口径（前置注记 4）；v1-frozen 面（Camera/RenderView/ExtractFrame/帧图声明模型/DebugDraw/BindMaterial 签名）各自归属唯一叶子（camera/extract/fg_declare/debugdraw/material），精细设计不得跨叶复述或改写冻结语义。
   - **v1.4 修订**：RenderView→RenderViewSet（views 数组）/Camera 激活集/ExtractFrame 签名 Result<RenderViewSet>；本条 v1-frozen 清单中 Camera/ExtractFrame 的 v1 表述为历史口径，叶层详设为权威（宪法 v1.4，工单包 ⑨）。
3. 挂账联动提示：RD-ARB-6 若裁决改方案 B，extract 线程标注与 extract↔framegraph 接缝标注随之修订，叶子框架不变；RD-ARB-7 回填 Core DoubleBufferArena 契约后，lifecycle/extract 的 arena 表述同步更新；ARB-D07 落定 fg_compile 屏障授权语义；fg_execute 与 camera 精细设计需标注 M3 前 [Game] 合并运行的兼容条件（ARB-D08/RD-ARB-2）。
