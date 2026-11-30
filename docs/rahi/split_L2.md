# RAHI 模块 · 第二层拆分文档（split_L2）— RAHI-B1 Vulkan 后端下钻

> 上位文档：[split_L1.md](split_L1.md) v1.0（RAHI-B1 定位：【非叶子，继续拆分】；本文件为其唯一 L2 下钻产物）
> 冻结落卷（2026-11-29）：本层拆分契约冻结，叶子详设为权威生效版本
> 职责权威：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 §1.3 / §2 / §5 / §6 / §8（Vulkan 后端相关落点）
> 宪法：[03_constitution.md](../03_constitution.md) v1.3（DEP-R03/R04/R05、MEM-R01/R04/R06、GPU-R01~R06、THR-R09）
> 拆分者：module-splitter　状态：**v1.0 待 engine-architecture-guardian 复审**（guardian 特别判定 B 放行，前置条款见 §1）
>
> 记法统一：依赖箭头 **A→B = A 依赖 B**，与 split_L1 及 DAG YAML 口径一致。

---

## 1. 前置条款（guardian 特别判定 B 放行的四条约束 + V-1 修正要求）

以下五条为本层拆分的**先决条件，全部子叶无条件继承**：

| # | 条款 | 内容 | L2 落实方式 |
|---|---|---|---|
| ① | 接缝唯一性 | 后端子叶仅经 `rahi_backend.h` 接缝被抽象面触达；后端子叶间依赖**单向无环**、对抽象面**零出边**（继承自 L1） | §3 子叶依赖图：层内入边仅接缝一处；子叶间边集全部单向（见 §3 图）；禁止任何子叶 include 抽象面叶子头（RAHI-1~7） |
| ② | 行数红线 | 子叶全部预估 ≤500 行 | §3 六子叶：450/450/450/330/400/320，最大 450 ✅ |
| ③ | 出边禁令 | 不新增模块级出边（仅 Core/Math 合法） | 六子叶模块级依赖收拢为 {Core, Math}；Profiler 见条款⑤禁触 |
| ④ | 符号扫描范围 | `vk*`/`Vk*` 符号扫描 allowed_dirs 仍以 `src/rahi/backends/vulkan/` 为**唯一**目录，L2 不得新增目录 | 六子叶全部落为该目录内**平级源文件**（`vk_*.cpp/.h`），不建子目录；DEP-R04 扫描配置零变更 |
| ⑤ | **V-1 修正（guardian 收口）** | 后端子叶**禁触 Profiler**；GpuStats 对账数据统一经 RAHI-7 供给面 | 六子叶禁止 include/调用任何 Profiler 符号；真实显存分列/内存类别数据（VK-2）、timestamp 原始值（VK-3）仅经 `rahi_backend.h` 接缝输出，由 RAHI-7 拉取聚合后上报 Profiler（RAHI-7 为模块级 →Profiler 显式边唯一出口） |

---

## 2. 拆分依据

1. **下钻触发**：split_L1 §3 RAHI-B1 预估 ~1800~2400 行，超 500 行红线，按停止条件下钻；L1 预告"按 IBackend 能力面切分，预计 4~6 个后端子叶"。
2. **切分轴 = IBackend 能力面**（按数据/职责，非按文件位置；与抽象面六轴形成一一镜像，保证接缝面各自叶子可独立对接）：
   - **设备上下文面**：VkInstance/物理设备/逻辑设备装配、队列族**执行**映射（§5.4 退化合并的执行侧）、IBackend 门面分发、内存分配器装配——一次装配期行为，是其余子叶的输入；
   - **资源实体面**：VMA 类内存分配策略（internal，详设 §2.8）、Buffer/Texture/Sampler GPU 实体创建/销毁、显存占用真实值（V-1 供给源）——同一份 GPU 实体账本上的强内聚；
   - **命令与同步面**：VkCommandPool/CmdBuffer 执行、fence/semaphore 原语、Submit 执行、timestamp query 采集——[Render] 线程核心执行路径；
   - **交换链面**：VkSwapchain 创建/Acquire/Present 执行、Outdated/SurfaceLost **原始结果**返回（处置策略归抽象面 RAHI-6，GPU-R06）；
   - **管线面**：shaderBytecode 消费（仅消费不编译，§1.2）、VkPipeline/layout 创建、ShaderCompileFailed 失败映射（§5 表）——R-ARB-3（绑定模型）落点，open 状态只影响本叶内部形态，不改拆分边界；
   - **上传执行面**：staging 分块分配与复用执行侧、Copy 命令录制与 Transfer 队列执行（GPU-R05/GPU-R02 执行侧）——独立并行流的后端执行侧。
3. **强耦合疑点处置**（不强行切割）：
   - **staging 与上传执行**：staging 分配与 Copy 录制/执行同属上传并行流执行侧，同叶内聚，不拆；
   - **内存分配器**：唯一实例装配归 VK-1（装配期），其余子叶仅经后端内部引用只读使用（资源创建在 VK-2 经其分配）——依赖方向 VK-2→VK-1 单向，无环；
   - **失败映射与调试标签**：不设独立子叶——各能力面叶子内联映射自身失败码（估算已含），避免为纯字符串映射单设叶子（L1 估算中 ~250 行失败映射/调试标签已分摊进各子叶）。
4. **粒度核验**：六子叶合计 ~2400 行，落在 L1 预估区间 [1800, 2400] 上沿；单叶最大 450，全部 ≤500，无需【拆分豁免，待仲裁】。

---

## 3. 子叶清单

**目录与文件形态（条款④落实）**：全部子叶为 `src/rahi/backends/vulkan/` 内平级文件，不建子目录、不改 DEP-R04 allowed_dirs。IBackend 门面分发归 VK-1。

### VK-1 Vulkan 设备上下文（vulkan_device）

- **单一职责**：IBackend 门面分发 + Vulkan 设备装配——VkInstance/物理设备/逻辑设备创建、requiredFeatures 探测执行、队列族**执行侧**映射（§5.4 退化合并落 QueueAccess=Shared 后的三族→物理队列映射）、内存分配器（VMA 类）装配、Core 授权窗口句柄接收。
- **职责边界**：
  - 做：IBackend 全接口入口分发到各子叶（唯一门面）；实例/设备初始化失败映射（0x0003 段 DeviceLost/NotSupported 等）；队列族查询结果→物理队列执行映射与退化 no-op 语义（同队自然有序，上层无感知）；VMA 分配器唯一实例装配；PlatformWindow 授权 OpaqueHandle 的**执行侧**使用（surface 创建交 VK-4）；初始化 <300ms 预算执行侧满足；
  - 不做：退化**决策**（归 RAHI-1/RAHI-6 抽象面）、资源/命令/swapchain 实体创建、任何跨子叶以外的策略。
- **详设章节映射**：§2.1（后端执行侧）、§2.8（internal：后端实现/内存堆选择/命令池管理）、§4.1 初始化时序后端段、§5 表"requiredFeature 缺失/设备丢失"行的后端映射列、§5.4 退化规约执行侧、§8 合规"vk* 调用文件清单"。
- **依赖**：`rahi_backend.h` 接缝（唯一层内入边）；模块级 Core（授权名单 PlatformWindow.GetNativeHandle——**仅 backends 子层可用**，engine_rules.yaml）、Math。**层内出边：零**（其余子叶→本叶单向）。
- **禁止调用清单**：抽象面叶子头 RAHI-1~7 与 `rahi_abi.h` 之外的任何层内头；Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号（DEP-R02 banned_edges）；**Profiler 一切符号（V-1，条款⑤）**；`vk*`/`Vk*` 符号出本目录（DEP-R04）；退化决策逻辑（属抽象面）。
- **预估业务 C++ 行数**：~450（门面分发 ~110 + 实例/物理/逻辑设备装配 ~180 + 队列族执行映射与退化语义 ~90 + VMA 装配与失败映射 ~70）。
- **标记**：【叶子，停止拆分进入精细设计】

### VK-2 Vulkan 内存与资源实体（vulkan_resource）

- **单一职责**：GPU 实体账本——VMA 分配策略执行、Buffer/Texture/Sampler GPU 实体创建/销毁、显存占用真实值供给（V-1 数据源）。
- **职责边界**：
  - 做：memoryClass→堆策略执行（DeviceLocal/UploadHostVisible/ReadbackHostVisible 三堆，§2.2 后端侧）；四类资源 GPU 实体创建（显存分配失败→OutOfDeviceMemory 映射，§5 表，不主动驱逐）；销毁执行（供抽象面帧尾安全队列排空后经接缝调用，MEM-R06 全链路后端段）；显存占用真实值与 memoryClass 分列经接缝输出（**GpuStats 对账数据唯一后端供给点，V-1**）；texelRowAlignment/非 4 对齐行距处理（§3.2 契约级，MoltenVK 特例）；
  - 不做：句柄语义（归抽象面 RAHI-2）、staging 复用策略（RAHI-5/VK-6）、任何账本决策（MEM-R07 归 Asset）。
- **详设章节映射**：§2.2 后端执行侧、§3.1/§3.2（对齐与堆选择）、§3.3 所有权模型（GPU 实体唯一归 RAHI 的持有执行）、§4.3 销毁时序"真实释放后端实体"段、§5 表"显存分配失败"行、§8 合规"GpuStats 与真实 Vulkan 内存对账"。
- **依赖**：VK-1（分配器实例、设备句柄）；模块级 Core（MEM-R01 分配原语，Tag=RAHI，R-ARB-6）、Math。
- **禁止调用清单**：抽象面叶子头；VK-3/4/5/6（平级无依赖）；Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；**Profiler 一切符号（V-1）**；`vk*`/`Vk*` 符号出本目录；通用堆分配（MEM-R01）；显存预算决策。
- **预估业务 C++ 行数**：~450（堆策略与分配失败映射 ~120 + Buffer/Texture 实体 ~160 + Sampler/销毁执行 ~100 + 显存账本供给与行距处理 ~70）。
- **标记**：【叶子，停止拆分进入精细设计】

### VK-3 Vulkan 命令与同步（vulkan_command）

- **单一职责**：命令执行与 GPU 同步原语——VkCommandPool/CmdBuffer 执行、Submit 执行、fence/semaphore 原语、timestamp query 采集、barrier 执行。
- **职责边界**：
  - 做：per-slot 命令池执行侧、AcquireCmdBuffer 的池取还执行、录制命令的 Vulkan 直译（Bind/Draw/Copy/Barrier/DebugLabel/PushConstants）；CmdPipelineBarrierExplicit 的执行点（GPU-R03 授权调用链末端）；Submit 执行（GPU-R04：fence 绑定执行侧，完成回收帧池资源的执行前提）；fence/semaphore 创建/信号/等待原语（含 Shared 队列退化下跨族 semaphore no-op 执行）；timestamp query 采集与原始值经接缝供给（**V-1：仅供给，不上报**）；Submit/Present CPU 开销 <100µs/帧预算执行侧；
  - 不做：fence/semaphore **生命周期与槽位语义**（抽象面 RAHI-3）、Present 决策（VK-4 只执行）、上传 Copy 内容生成（VK-6 消费本叶面）。
- **详设章节映射**：§2.3 后端执行侧、§2.5 后端原语侧、§4.2 主循环 Submit 段后端侧、§5 表"设备丢失"行提交返回错误侧、§6 Submit/录制开销预算、§8 测试点"同步"类后端验证、"性能（CmdTimestamp 对账）"数据源侧。
- **依赖**：VK-1（队列执行映射、设备句柄）；模块级 Core（Tag=RAHI 命令池内存，R-ARB-6）、Math。
- **禁止调用清单**：抽象面叶子头；VK-2/4/5/6（平级无依赖）；Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；**Profiler 一切符号（V-1）**；`vk*`/`Vk*` 符号出本目录；CmdBuffer 后端指针跨帧缓存（§3.3 禁令）。
- **预估业务 C++ 行数**：~450（命令池/取还与直译 ~180 + Submit/fence 绑定执行 ~120 + semaphore 原语与退化 no-op ~90 + timestamp 采集与 barrier 执行 ~60）。
- **标记**：【叶子，停止拆分进入精细设计】

### VK-4 Vulkan 交换链与呈现（vulkan_swapchain）

- **单一职责**：VkSwapchain 生命周期执行——创建/重建执行、AcquireImage/Present 执行、Outdated/SurfaceLost **原始结果**返回。
- **职责边界**：
  - 做：surface 创建（消费 VK-1 接收的 Core 授权窗口句柄执行侧）、swapchain 创建/重建执行（重建 1000 次无泄漏预算执行侧）、AcquireImage 执行、vkQueuePresentKHR 执行与原始结果码返回（SurfaceLost/OutOfDate 透传，**处置策略归 RAHI-6**）、DeviceLost 透传；交换链 images→backbuffer 实体登记协作（TexHandle 注册归 RAHI-2）；
  - 不做：重建触发决策/重试状态机（RAHI-6）、present 时序决策（Renderer 帧图）、重录空帧编排（RAHI-4）。
- **详设章节映射**：§2.6 后端执行侧、§4.1 初始化交换链段后端侧、§5 表"Swapchain Outdated/SurfaceLost"行的原始结果列、§6 压测"交换链重建 1000 次"、§8 测试点"交换链"类后端侧。
- **依赖**：VK-1（设备句柄、授权窗口句柄传递）；模块级 Core（事件所需原始结果的输出面）、Math。
- **禁止调用清单**：抽象面叶子头；VK-2/3/5/6（平级无依赖）；Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号（重建事件发布归抽象面经 Core 总线）；**Profiler 一切符号（V-1）**；`vk*`/`Vk*` 符号出本目录；重建处置策略实现。
- **预估业务 C++ 行数**：~330（surface/swapchain 创建与重建执行 ~140 + Acquire/Present 执行与结果码映射 ~110 + images 登记协作与泄漏防护 ~80）。
- **标记**：【叶子，停止拆分进入精细设计】

### VK-5 Vulkan 管线与绑定（vulkan_pipeline）

- **单一职责**：VkPipeline 执行侧——shaderBytecode 消费、pipeline layout/descriptor 布局创建、ShaderCompileFailed 失败映射、绑定模型执行形态（R-ARB-3 落点）。
- **职责边界**：
  - 做：SPIR-V 字节码消费（**只消费不编译**，§1.2；ARB-D11 已落定 2026-11-29 = GLSL + glslc 前端，编译管线归 Renderer/工具链侧，本层边界不变）、VkPipeline/layout/renderPass 兼容性创建、绑定模型执行形态（descriptor set 直映 vs 自管绑定表——**R-ARB-3 open**，落定前按 v1-evolving 契约面登记，落点在本叶内部形态，不改拆分边界）、Pipeline 创建失败→ShaderCompileFailed(含日志) 映射（§5 表）、CmdBindPipeline/CmdPushConstants 执行协作（执行面在 VK-3，实体归本叶）；
  - 不做：shader 编译管线（§1.2 边界裁剪）、fallback 粉红材质决策（Renderer）、绑定模型契约形态（rahi_abi.h v1-evolving 面）。
- **详设章节映射**：§2.3 CreatePipeline/绑定组（v1-evolving 例外注记）、§5 表"Shader 编译/管线创建失败"行映射列、§8 测试点"失败"类 ShaderCompileFailed/粉红 fallback 后端侧、§9 R-ARB-3。
- **依赖**：VK-1（设备句柄）；模块级 Core、Math。
- **禁止调用清单**：抽象面叶子头；VK-2/3/4/6（平级无依赖）；Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；**Profiler 一切符号（V-1）**；`vk*`/`Vk*` 符号出本目录；shader 源码编译/着色器缓存（Renderer/管线职责）。
- **预估业务 C++ 行数**：~400（字节码消费与 layout 创建 ~130 + VkPipeline 创建与状态组装 ~150 + 失败映射与日志 ~70 + 绑定执行形态预留（R-ARB-3）~50）。
- **标记**：【叶子，停止拆分进入精细设计】

### VK-6 Vulkan 上传执行（vulkan_upload）

- **单一职责**：上传并行流执行侧——staging 分块分配与复用执行、Copy 命令录制、Transfer 队列执行（GPU-R05/GPU-R02 后端段）。
- **职责边界**：
  - 做：host-visible staging 分块分配与按块复用执行（staging 内存 Tag=RAHI，R-ARB-6）、CopyBuffer/CopyTexture 录制执行（含行距对齐执行，能力值经 RAHI-1 下沉）、Transfer 队列提交执行与 Graphics semaphore 衔接执行（GPU-R02）、单块 ≤16MB 拆分的执行侧承载、上传吞吐 ≥1GB/s 预算执行侧（M1 基准）；
  - 不做：拆分**决策**与票据/取消/回调语义（抽象面 RAHI-5）、上传归因（Asset 回调包装层）、解码/格式转换（Asset）。
- **详设章节映射**：§2.4 后端执行侧、§3.1 上传批次结构执行侧、§4.2 上传并行流后端段、§6 上传吞吐预算与风险点②（执行侧配合）、§8 测试点"上传"类后端项（16MB 边界、staging 复用、非 4 对齐行距）。
- **依赖**：VK-1（分配器/设备）、VK-3（Copy 录制与 Transfer 提交执行面——后端内唯一平级边）；模块级 Core、Math。
- **禁止调用清单**：抽象面叶子头；VK-2/4/5（平级无依赖）；Asset/Renderer/ECS/Scene/Physics/Editor/App 一切符号（Asset→RAHI 为 DAG 上层边，本叶禁反向）；**Profiler 一切符号（V-1）**；`vk*`/`Vk*` 符号出本目录；回调内缓存 staging 指针语义的任何配合实现（§3.3 回调即失权）。
- **预估业务 C++ 行数**：~320（staging 分块复用执行 ~130 + Copy 录制与行距执行 ~100 + Transfer 提交与 semaphore 衔接 ~90）。
- **标记**：【叶子，停止拆分进入精细设计】

**合计**：450 + 450 + 450 + 330 + 400 + 320 = **~2400 行**，落在 L1 预估区间 [1800, 2400]；单叶最大 450，全部 ≤500。

**子叶间依赖图（后端层内，唯一权威，与 §3 各叶依赖列一致）**：

```
接缝（唯一层内入边）：抽象面 ══ rahi_backend.h ══▶ VK-1（门面分发）

VK-1 (设备上下文/门面) ◀── 装配期输出：设备句柄/队列映射/分配器实例（VK-2/3/4/5/6 → VK-1）
命令执行面：VK-3 (命令与同步)
上传执行：VK-6 (上传执行) ──▶ VK-1（分配器）
                        ──▶ VK-3（Copy 录制/Transfer 提交执行面）
```

层内边集：{VK-2→1, VK-3→1, VK-4→1, VK-5→1, VK-6→1, VK-6→3}，全部单向无环；VK-1/2/3/4/5 相互零依赖（VK-6→VK-3 为唯一平级边，理由：上传 Copy 录制必须复用命令执行面，避免命令逻辑复制两份）；**对抽象面零出边**（条款①）；模块级依赖收拢 {Core, Math}（条款③）。

## 4. 拓扑序（装配/实现顺序）

```
L0：VK-1（设备上下文 + IBackend 门面 + 分配器装配）
L1：VK-2（内存与资源） / VK-3（命令与同步） / VK-4（交换链） / VK-5（管线）  ← 均仅依赖 VK-1，可并行实现
L2：VK-6（上传执行）  ← 依赖 VK-1 + VK-3
```

## 5. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 子叶预估行数 ≤500 | ✅ 450 / 450 / 450 / 330 / 400 / 320（最大 450） |
| 循环依赖 | ✅ 无：层内边集 6 条全部单向 {2→1, 3→1, 4→1, 5→1, 6→1, 6→3}；VK-1 为纯输入侧无入边；抽象面→后端仅经 rahi_backend.h 接缝单向，后端对抽象面零出边 |
| 目录红线（条款④） | ✅ 六子叶为 `src/rahi/backends/vulkan/` 平级文件（vk_device / vk_resource / vk_command / vk_swapchain / vk_pipeline / vk_upload），不建子目录，DEP-R04 allowed_dirs 零变更 |
| 模块级出边（条款③） | ✅ 收拢 {Core, Math}；Profiler 全子叶禁触（V-1，条款⑤）；GpuStats 对账数据仅经接缝由 RAHI-7 供给面拉取 |
| 粒度合理性 | ✅ 按 IBackend 能力面六轴切分（设备/资源/命令/交换链/管线/上传执行），与抽象面六轴一一镜像；强耦合点（staging×上传执行、分配器×资源）同叶内聚或单向收拢，无【拆分豁免，待仲裁】标记 |
| DEP-R05 | ✅ 不受影响：Null 后端（RAHI-B2）维持独立叶子，本层拆分不触碰 backends/null/ |
| 仲裁决议落实 | ✅ R-ARB-6 → VK-2/VK-3/VK-6 分配口径注记 Tag=RAHI；R-ARB-3 → VK-5 落点（open，不改边界）；R-ARB-1 → Metal 预留不动（届时进后端拆分层，不在本层） |
| 详设 / split_L1 改动 | 未修改 |
| API/时序/代码 | 未设计（仅职责边界与禁止清单；IBackend 接口形态归叶子精细设计，本层不定义任何新 API） |
| V-1 落实（条款⑤） | ✅ VK-2 显存分列 / VK-3 timestamp 原始值均为"经接缝供给、RAHI-7 拉取聚合上报"单向数据流；六子叶禁止清单均含 Profiler 禁触 |

**待办**：本文件 v1.0 提交 engine-architecture-guardian 复审（依赖方向、循环依赖、条款①~⑤落实核验）；通过后 VK-1~VK-6 六个子叶进入 module-designer 精细设计（IBackend 接口形态在 VK-1 精细设计中定义，其余子叶按能力面承接）。
