# RAHI 模块 · 第一层拆分文档（split_L1）

> 上位文档：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1（评审 R2 通过，2026-11-27；R-ARB-1~6 全部关闭，R-ARB-6 已决议方案 A：RAHI 内部内存记 Tag=RAHI）
> 冻结落卷（2026-11-29）：本层拆分契约冻结，叶子详设为权威生效版本
> 依赖规则权威：[01_modules_dag.md](../01_modules_dag.md) §3.1（`RAHI → [Core, Math, Profiler]`，v1.3 含 →Profiler 显式边）· [global_deps.md](../global_deps.md) v1.3
> 层契约：[02_layers_contracts.md](../02_layers_contracts.md) · 宪法：[03_constitution.md](../03_constitution.md) v1.3（GPU-R01~R06、DEP-R03/R04/R05）· 机读规则：rules/engine_rules.yaml
> 拆分者：module-splitter　状态：**v1.1 待 engine-architecture-guardian 复审**（v1.1 = 2026-11-28 批次 2 叶子评审 TW-DEV-2 勘误回填）
>
> 记法统一：全文依赖箭头 **A→B = A 依赖 B**（箭头指向被依赖方），与 DAG YAML `from/to` 口径一致。

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1 —— RAHI = 与后端无关的命令式 GPU API（逻辑设备、交换链、命令录制、GPU 资源句柄、上传队列、同步原语、能力查询），是"无游戏知识的 GPU 硬件驱动层"。
2. **天然断层**（按数据/职责切分，非按 UI/文件位置）：
   - **设备能力轴**（详设 §2.1 + §5.4）：CreateDevice/QueryCaps/队列族选择与退化合并——一次装配期行为，状态为只读 GpuCaps，是其余子块的输入；
   - **资源生命周期轴**（§2.2 + §3.1 + §4.3）：四类句柄表族、Create/Destroy 代际失效、帧尾安全队列（MEM-R06）、显存占用上报——同一份句柄表状态上的强内聚数据管理；
   - **帧同步轴**（§2.5 + §4.2）：帧槽环、fence/semaphore、FrameBegin/End、FlushIdle——GPU-R01 唯一合法等待点所在；
   - **命令录制轴**（§2.3）：命令池、AcquireCmdBuffer、录制 API 分派、Submit/Present——[Render] 线程核心路径；
   - **上传数据轴**（§2.4 + GPU-R05）：staging 复用、批次/票据、16MB 拆分——独立并行流（[Game] 装配 → Transfer 队列执行）；
   - **交换链轴**（§2.6 + GPU-R06）：重建流程、Outdated/SurfaceLost——iOS 前后台高频独立路径；
   - **观测轴**（§2.7 + MEM-R07）：GpuStats 聚合、CmdTimestamp 汇总、Profiler 上报——纯消费侧，→Profiler 显式边的唯一出口；
   - **后端实现轴**（DEP-R03/R04）：Vulkan / Null（Metal 预留）——天然按图形 API 分目录/分文件。
3. **仲裁决议对拆分的影响**：
   - R-ARB-6（方案 A，2026-11-28）：RAHI 内部内存（命令池/staging/句柄表）一律记 `Tag=RAHI`——落为 RAHI-2/RAHI-4/RAHI-5 三个叶子各自的分配口径注记，不设独立"内存管理"子块；
   - R-ARB-1（Metal 原生兜底后端）：立项阈值未到，**不建目录、不设叶子**，仅作为后端扩展点预留（届时为新后端实现叶子，进后端拆分层）；
   - R-ARB-3（绑定模型）：绑定类录制签名 v1-evolving，ABI 契约头中该组字段按 evolving 档位登记，不影响本层拆分边界；
   - R-ARB-2（帧尾安全队列溢出阈值 4096 与分批节奏）：参数级，归 RAHI-2 叶内精细设计，不设独立子块；
   - R-ARB-4（多窗口）/ R-ARB-5（上传回调上下文）：均为契约级待决点，不改变本层拆分结构（多窗口若立项，扩展点在 RAHI-6）。
4. **粒度务实原则**：抽象面预估约 2170 行业务 C++，7 叶全部 ≤500 行；Vulkan 后端预估 1800~2400 行（后端大文件），**下钻第二层 split_L2.md**（停止条件允许）；Null 后端 ~150 行即叶子。

## 2. 子模块总览

| # | 子模块 | 面 | 标记 | 预估业务 C++ 行数 | 是否豁免 |
|---|---|---|---|---|---|
| RAHI-1 | 设备与能力（device） | 抽象面叶子 | 【叶子，停止拆分进入精细设计】 | ~350 | 否 |
| RAHI-2 | 资源句柄与生命周期（resource） | 抽象面叶子 | 【叶子，停止拆分进入精细设计】 | ~450 | 否 |
| RAHI-3 | 帧槽与同步（framesync） | 抽象面叶子 | 【叶子，停止拆分进入精细设计】 | ~250 | 否 |
| RAHI-4 | 命令录制与提交（command） | 抽象面叶子 | 【叶子，停止拆分进入精细设计】 | ~450 | 否 |
| RAHI-5 | 上传队列（upload） | 抽象面叶子 | 【叶子，停止拆分进入精细设计】 | ~300 | 否 |
| RAHI-6 | 交换链（swapchain） | 抽象面叶子 | 【叶子，停止拆分进入精细设计】 | ~220 | 否 |
| RAHI-7 | 统计与观测（stats_obs） | 抽象面叶子 | 【叶子，停止拆分进入精细设计】 | ~150 | 否 |
| RAHI-B1 | Vulkan 后端（backends/vulkan） | 后端实现 | 【非叶子，继续拆分 → split_L2.md】 | ~1800~2400 | 否（DEP-R04/Vulkan 符号与 DEP-R03/平台宏白名单为**既有决议目录豁免**，非拆分豁免，见 §3 RAHI-B1） |
| RAHI-B2 | Null 后端（backends/null） | 后端实现 | 【叶子，停止拆分进入精细设计】 | ~150 | 否（DEP-R05 全保守空跑；白名单注记同上） |

抽象面 7 叶 + Null 后端合计 ≈ 2320 行，全部 ≤500；Vulkan 后端超限进入 L2。

**模块级契约头（非叶子，不计行数）**：
- `include/rahi/rahi_abi.h`——**公共 ABI 唯一定义点**（v1.8 注记：由 src/rahi/ 迁入，DEP-R12 契约头必须落 include/）：Handle/句柄类型、全部 v1-frozen 枚举（RhiBackend/QueueType/QueueAccess/memoryClass/GpuFeature）、Desc 结构、录制签名（绑定类组 v1-evolving，R-ARB-3）、GpuCaps/GpuStats、错误码段 0x0003_xxxx。任何叶子/后端禁止重复定义公共 ABI 类型。
- `src/rahi/rahi_backend.h`——**internal 接缝契约头**：抽象面与后端实现之间的唯一内部后端接口（IBackend 形态细节归叶子精细设计，本层不设计 API）。后端实现叶子（RAHI-B1/B2）**只允许实现此接口**；抽象面叶子**只允许经此接缝触达后端**。档位 internal（详设 §2.8）。
- **接缝冻结形态定稿注记（工单包⑦ · TW-VKD-1/TW-VKS-1 已决议·路线③，2026-11-28）**：`rahi_backend.h` 冻结形态定稿——**IBackend = 细粒度多接口分发**（VK-1 门面逐接口分派，权威定义见 vk_device 详设 §2/§4.2；粗粒度上下文透传方案关闭）+ **images→backbuffer 登记经门面中转**（Images_Get 列表供给，RAHI-2 注册 backbuffer TexHandle，权威定义见 vk_swapchain 详设 §2；IBackend 层登记回调方案关闭）。**接缝冻结挂起解除**，`rahi_backend.h` 形态即冻结（后续变更走 API-R03 签名 diff / ARB-D06）。

内部依赖关系（RAHI 层内，仅允许单向；记法 A→B = A 依赖 B）——**本图为唯一权威依赖图，与 §3 叶子表依赖列一致，如再有出入以 §3 叶子表为准**：

```
RAHI-1 (设备与能力) ◀── 全体抽象面叶子的能力查询/队列族信息输入侧（RAHI-2/3/4/6 → RAHI-1）

数据轴：  RAHI-2 (资源句柄与生命周期，含帧尾安全队列数据)
同步轴：  RAHI-3 (帧槽与同步) ──FrameEnd 排空──▶ RAHI-2
命令轴：  RAHI-4 (命令录制与提交) ──▶ RAHI-3（fence/semaphore 绑定，GPU-R04）
                              ──▶ RAHI-2（录制引用跟踪/TryGet，MEM-R06 断言）
                              ──▶ RAHI-6（Present 执行点/重建触发上报）
上传轴：  RAHI-5 (上传队列) ──▶ RAHI-2（dst 句柄校验）
                        ──▶ RAHI-4（Transfer CB 录制与提交）
观测轴：  RAHI-7 (统计与观测) ──▶ RAHI-2（liveHandles/显存占用）
                        ──▶ RAHI-3（timestamp query 结果）
                        ──▶ RAHI-5（uploadQueueDepth）──▶ 模块级 Profiler 显式边唯一出口
交换链轴：RAHI-6 (交换链) ──▶ RAHI-1（surface 创建）、RAHI-2（backbuffer TexHandle）

抽象面 ══ rahi_backend.h 接缝 ══▶ RAHI-B1 (Vulkan) / RAHI-B2 (Null)
```

层内边集：{RAHI-2→1, RAHI-3→1, RAHI-3→2, RAHI-4→1, RAHI-4→2, RAHI-4→3, RAHI-4→6, RAHI-5→2, RAHI-5→4, RAHI-6→1, RAHI-6→2, RAHI-7→2, RAHI-7→3, RAHI-7→5}，全部单向无环；后端边仅经 `rahi_backend.h` 接缝，抽象面→后端单向，后端零层内出边。禁止任何反向边（含 RAHI-2→RAHI-3 反向通知、RAHI-6→RAHI-4 反向调用；SurfaceLost/Outdated 由 RAHI-4 上报原始结果、处置策略归 RAHI-6）。

## 3. 叶子明细

### RAHI-1 设备与能力（device）

- **单一职责**：设备生命周期一次性编排——CreateDevice/DestroyDevice/QueryCaps、能力探测与 requiredFeatures 校验、队列族选择与移动端退化合并（§5.4）、RhiBackend 后端选择分发。
- **职责边界**：
  - 做：DeviceDesc 校验（maxInFlightFrames ∈ {2,3} 越界 → InvalidParam）、能力查询（实例级）、required 缺失 → NotSupported（Renderer 降级路径的触发源）、队列族退化合并（QueueAccess=Shared，上层契约不变）、创建各子块内部状态（句柄表/帧槽环/上传队列/安全队列的构造触发，§4.1）、初始化预算 <300ms 的满足；
  - 不做：每帧任何动作、资源/命令/上传/交换链的具体运行态逻辑（各归对应叶子）、平台窗口原语获取的执行（经 IBackend 接缝下沉后端，本叶仅传 Core 授权 OpaqueHandle）。
- **详设章节映射**：§2.1 全部、§4.1 初始化时序、§5 表"requiredFeature 缺失"行、§5.4 队列退化合并规约、§8 测试点"Null 后端全 API 空跑"的设备侧。
- **依赖**：层内无入边依赖（纯输入侧，被 RAHI-2/3/4/6 消费）；模块级 Core（授权名单 `Core.PlatformWindow.GetNativeHandle` 的传递侧，engine_rules.yaml authorization_lists）、Math；后端经 `rahi_backend.h` 接缝。**Profiler 禁触（TW-DEV-2 勘误落文档，2026-11-28：V-1 收敛口径——模块级 →Profiler 显式边唯一出口 = RAHI-7，模块级 `RAHI → Profiler` 边不变，仅本叶依赖行勘误为禁触；原"Profiler（可选）"表述作废）**。
- **禁止调用清单**：Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号（banned_edges，DEP-R02）；PlatformWindow.GetNativeHandle 的**直接调用**（必须经后端执行——授权名单限定"RAHI backends 子层"可用，抽象面仅转发授权句柄）；Core/Math/Profiler 之外的任何模块符号；`vk*`/`Vk*` 符号与 `#include <vulkan>`（DEP-R04，抽象面零 Vulkan 符号）。
- **预估业务 C++ 行数**：~350（Desc 校验与后端分发 ~90 + 能力查询/feature 校验 ~110 + 队列族选择与退化合并 ~90 + 初始化编排与销毁排空 ~60）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### RAHI-2 资源句柄与生命周期（resource）

- **单一职责**：四类 GPU 资源句柄表族（Texture/Buffer/Pipeline/Sampler）的 Create/Destroy 全链路与代际失效（MEM-R04）、帧尾安全队列**数据所有权**（MEM-R06）、显存占用上报（MEM-R07 数据源侧 GpuBytes）。
- **职责边界**：
  - 做：四表 O(1) Create/Destroy（Create<2µs/Destroy<1µs 入队成本）、gen 递增立即失效、Null 句柄安全与 DEBUG 告警、句柄表耗尽返回 Null + 告警、`{待销毁句柄, 关联 fence 槽位}` 入帧尾安全队列、GpuBytes（失效句柄返回 0 + DEBUG 告警）、安全队列溢出（单帧 >4096）跨帧分批释放（R-ARB-2 参数叶内落定）、录制中销毁引用资源的断言数据支撑（引用集登记接口供 RAHI-4 校验，**校验执行在 RAHI-4**）；
  - **帧尾安全队列拆分归属**：队列**数据与释放执行**归本叶（资源生命周期语义内聚），排空**触发**归 RAHI-3 FrameEnd——单向边 RAHI-3→RAHI-2，不构成环，不申请拆分豁免；
  - 不做：fence 信号判定（RAHI-3）、后端实体真实销毁的 API 执行（经接缝下沉，本叶发起）、GPU 实体所有权以外任何语义。GPU 实体唯一归 RAHI 持有、上层仅句柄弱引用（§3.3）由本叶保证。
- **详设章节映射**：§2.2 全部、§3.1 句柄表族与帧尾安全队列、§3.2 内存布局（Handle 表 Owner 内部 O(1)）、§3.3 所有权模型、§4.3 资源销毁时序、§5 表"显存分配失败""句柄表耗尽""帧尾队列溢出"三行、§8 测试点"句柄"类全部。
- **依赖**：RAHI-1（对齐要求/能力查询值：texelRowAlignment、minUniformOffsetAlignment，§3.2）；模块级 Core（Arena/64B 对齐、MemTag=RAHI 分配原语，**R-ARB-6 决议：句柄表内存记 Tag=RAHI**）、Math；后端经接缝。
- **禁止调用清单**：Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；除 RAHI-1 外的层内叶子（**禁止反向调用 RAHI-3 的 fence 判定、禁止直接驱动 RAHI-4**）；`vk*`/`Vk*` 符号（DEP-R04）；通用堆分配（MEM-R01，须走 Core 分配原语且 Tag=RAHI）。
- **预估业务 C++ 行数**：~450（四表模板族与 TryGet/gen 逻辑 ~180 + Create/Destroy 分派与校验 ~120 + 帧尾安全队列含溢出分批 ~100 + GpuBytes/占用账本 ~50）。
- **豁免标注**：无（若精细设计超 500 行，裁剪方向优先为四表合并为单一泛型表模板化收拢，届时再评估）。
- **标记**：【叶子，停止拆分进入精细设计】

### RAHI-3 帧槽与同步（framesync）

- **单一职责**：帧槽环（maxInFlightFrames）、FrameBegin/End/FlushIdle 语义、fence/semaphore 池管理、GPU-R01 唯一合法 CPU 等待点、帧尾安全队列排空触发。
- **职责边界**：
  - 做：frameSlot ∈ [0, maxInFlightFrames) 越界断言、FrameBegin 等待并回收该 slot fence（正常 <1ms，>4ms×3 帧 GPU 背压告警）、FrameEnd 排空帧尾安全队列已信号项（**调用 RAHI-2 排空接口**）+ GpuStats 更新触发（通知 RAHI-7 的数据置备，见 RAHI-7 拉取口径）、FlushIdle 关停全量等待（白名单路径）、Submit 所需 semaphore 对的供给、Shared 队列退化下跨族 semaphore no-op 化（§5.4 上层无感知）、THR-R09 关停段排空；
  - 不做：命令池管理（RAHI-4）、安全队列数据（RAHI-2）、Present（RAHI-4）。
- **详设章节映射**：§2.5 全部、§3.1 帧槽环、§4.2 每帧主循环 FrameBegin/End 段、§4.4 关停 GPU 段、§5 表"设备丢失"行的隔离帧配合、§6 FrameBegin 等待预算、§8 测试点"帧槽"类全部。
- **依赖**：RAHI-1（队列族信息、maxInFlightFrames）、RAHI-2（FrameEnd 排空调用）；模块级 Core（fence 等待原语、告警）、Math；后端经接缝。
- **禁止调用清单**：Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；RAHI-4/5/6/7（**禁止反向**：本叶仅被 RAHI-4/7 单向消费，CPU 等待点语义不外泄）；`vk*`/`Vk*` 符号（DEP-R04）；frameSlot 越界静默容忍（必须断言）。
- **预估业务 C++ 行数**：~250（帧槽环与 slot 校验 ~70 + FrameBegin/End/FlushIdle ~110 + semaphore 池与退化 no-op ~70）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### RAHI-4 命令录制与提交（command）

- **单一职责**：命令池与 CmdBuffer 池取还（O(1)）、录制 API 分派与校验、录制中引用跟踪断言、Submit/Present 执行点、GPU-R04 fence 绑定校验。
- **职责边界**：
  - 做：per-slot 命令池、AcquireCmdBuffer（跨 slot 取池 = 违规断言）、Begin/End、全部录制 Cmd* 分派（含 CmdPipelineBarrierExplicit——**授权名单 allowed_callers=[RAHI.internal, Renderer.FrameGraph]**，本叶为名单登记点）、CmdTimestamp（能力缺失 no-op）/CmdSetDebugLabel（DEBUG 强制）、录制器跟踪引用集（销毁引用资源 = 违规断言，数据接口由 RAHI-2 供给）、Submit（fence 仅接受帧槽自有 fence 校验，GPU-R04）、Present 执行点与 SurfaceLost/OutOfDate 原始结果上报（处置归 RAHI-6）、Submit/Present CPU 开销 <100µs/帧预算；
  - 不做：fence/semaphore 生命周期（RAHI-3）、交换链重建策略（RAHI-6）、上传批次的录制内容生成（RAHI-5 只消费本叶 Acquire/Submit 面）、绑定模型形态（R-ARB-3，绑定类签名 v1-evolving 契约面照实登记）。
- **详设章节映射**：§2.3 全部、§4.2 主循环 Submit/Present 段、§5 表"设备丢失""Swapchain Outdated/SurfaceLost"行的上报侧、§6 Submit/Present 与录制语义开销预算、§8 测试点"同步""性能（CmdTimestamp 对账）"相关项、§8 合规"GPU-R03 手写屏障仅限授权点扫描"。
- **依赖**：RAHI-1（QueueType→物理队列映射）、RAHI-2（TryGet/引用集登记）、RAHI-3（fence/semaphore 供给）、RAHI-6（Present 目标与重建触发上报）；模块级 Core（MemTag=RAHI **R-ARB-6：命令池内存**、调试标签）、Math；后端经接缝。
- **禁止调用清单**：Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号（Renderer.FrameGraph 对 CmdPipelineBarrierExplicit 的调用属 Renderer 侧合法调用，不在本叶职责内）；RAHI-5 反向依赖（禁止本叶调用上传队列）；`vk*`/`Vk*` 符号（DEP-R04）；CmdBuffer 指针跨帧缓存（§3.3 禁令）；CmdPipelineBarrierExplicit 面向名单外调用方暴露。
- **预估业务 C++ 行数**：~450（命令池与 Acquire/取还 ~90 + 录制分派与校验 ~180 + 引用跟踪断言 ~70 + Submit/Present 与 fence 绑定校验 ~110）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### RAHI-5 上传队列（upload）

- **单一职责**：上传并行流独立管理——EnqueueUpload/CancelUpload、staging 分块与复用、16MB 拆分、代际票据、完成回调触发（GPU-R05）。
- **职责边界**：
  - 做：O(1) 入队、UploadTicket 代际语义、仅未开始批次可取消、单块 ≤16MB 超限拆分 + Warn（不可拆 → InvalidParam）、CPU staging 按块复用（**staging 内存记 Tag=RAHI，R-ARB-6**；上传载荷 MemTag 遵循调用方——Asset 传 Tag=Asset）、Transfer CB 经 RAHI-4 面录制提交、与 Graphics semaphore 衔接（GPU-R02）、完成回调于 [Game] 提交点触发（只做状态翻转与计数，重活转 Job；单次触发保证；执行上下文按 R-ARB-5 当前契约 [Game] 提交点登记）、错误码归因边界（执行失败 = 0x0003 段，**不抢注 Asset 段 0006 UploadFailed 语义**）、吞吐 ≥1GB/s 预算满足；
  - 不做：上传语义归因（Asset 回调包装层）、资源解码/格式转换（Asset 职责）、行距对齐执行（经 RAHI-1 能力值与接缝下沉）。
- **详设章节映射**：§2.4 全部、§3.1 上传批次结构、§4.2 上传并行流、§5 表"上传块 >16MB"行、§6 上传吞吐预算与风险点②、§8 测试点"上传"类全部。
- **依赖**：RAHI-2（dst 句柄有效性校验）、RAHI-4（AcquireCmdBuffer/Submit 消费面）；模块级 Core（Job/内存原语）、Math；后端经接缝。
- **禁止调用清单**：Asset/Renderer/ECS/Scene/Physics/Editor/App 一切符号（**Asset 仅作为调用方存在于 DAG 边 Asset→RAHI，本叶禁止反向调用 Asset**）；RAHI-1/3/6（禁止越过 RAHI-4 直取命令池与 fence）；`vk*`/`Vk*` 符号（DEP-R04）；回调内缓存 staging 指针（§3.3：回调即失权）；回调内长任务（重活必须转 Job，GPU-R05）。
- **预估业务 C++ 行数**：~300（入队/票据/取消 ~80 + 拆分与 staging 复用 ~110 + Transfer 录制提交衔接 ~60 + 回调触发与归因边界 ~50）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### RAHI-6 交换链（swapchain）

- **单一职责**：交换链生命周期——RecreateSwapchain/AcquireBackbuffer、Outdated/SurfaceLost 处置策略、SwapchainRecreated 事件发布（GPU-R06）。
- **职责边界**：
  - 做：resize/旋转后重建（返回 false = 待重试）、AcquireBackbuffer → backbuffer TexHandle、Outdated → 触发重建流程、SurfaceLost 重试循环（跳 present、重录空帧的编排配合）、SwapchainRecreated → Core 事件总线发布（Renderer 在任意 Pass 边界消费）、重建 1000 次无泄漏预算、单交换链假设（R-ARB-4 多窗口 = 本叶预留扩展点）；
  - 不做：Present 执行（RAHI-4，本叶仅被其消费）、窗口原语获取执行（RAHI-1 授权句柄传递 + 接缝下沉）、帧内 present 时序决策（Renderer 帧图职责）。
- **详设章节映射**：§2.6 全部、§4.1 初始化交换链段、§4.2 AcquireBackbuffer/重建标记段、§5 表"Swapchain Outdated/SurfaceLost"行、§8 测试点"交换链"类全部。
- **依赖**：RAHI-1（surface 创建所需的授权窗口句柄与能力）、RAHI-2（backbuffer TexHandle 注册）；模块级 Core（事件总线）；后端经接缝。
- **禁止调用清单**：Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号（事件只发 Core 总线，禁止直调 Renderer）；RAHI-3/4/5（**禁止反向**：重建触发由 RAHI-4 上报结果后本叶自主决策，禁止本叶驱动提交路径）；`vk*`/`Vk*` 符号（DEP-R04）；多窗口策略实现（R-ARB-4 未立项，仅留扩展点）。
- **预估业务 C++ 行数**：~220（重建流程与重试状态机 ~100 + AcquireBackbuffer/事件发布 ~60 + Outdated/SurfaceLost 处置 ~60）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### RAHI-7 统计与观测（stats_obs）

- **单一职责**：GpuStats 聚合与查询（QueryGpuStats）、CmdTimestamp 汇总（lastFrameGpuMs）、显存占用分列上报、**模块级 RAHI→Profiler 显式边的唯一出口**。
- **职责边界**：
  - 做：vramUsedBytes 按 memoryClass 分列（数据源 RAHI-2 GpuBytes）、liveHandles、uploadQueueDepth（数据源 RAHI-5）、lastFrameGpuMs（timestamp query 结果经 RAHI-3 读取后汇总）、QueryGpuStats [Any] 面、GpuStats 与真实后端内存对账口径（§8 合规项数据侧）、Profiler 上报（低侵入，v1-evolving 档位）；
  - 不做：GPU 内存预算决策（MEM-R07 账本归 Asset）、性能面板 UI（PERF/Editor 职责）、任何业务判断。
- **详设章节映射**：§2.7 全部、§2.8 档位表（GpuStats 字段 v1-evolving）、§6 显存"上报 GpuStats 为唯一口径"行、§8 测试点"性能（GpuStats 收敛/对账）"、DAG v1.3 RAHI→Profiler 显式边。
- **依赖**：RAHI-2（句柄/显存数据拉取）、RAHI-3（timestamp query 结果）、RAHI-5（队列深度）；模块级 Profiler（显式边，v1.3）、Core；**不依赖 RAHI-1/4/6**（timestamp 采集点在 RAHI-4，但结果读取统一走 RAHI-3 供给面，避免扇入 RAHI-4 运行态路径）。
- **禁止调用清单**：Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；RAHI-1/4/6（禁止反向/越层拉取）；`vk*`/`Vk*` 符号（DEP-R04）；除 Profiler 外的任何新增模块边（→Profiler 为本叶专属，其余叶子禁触 Profiler）；统计路径稳态堆分配（X11/MEM-R05）。
- **预估业务 C++ 行数**：~150（GpuStats 聚合与分列 ~60 + timestamp 汇总与对账口径 ~50 + Profiler 上报 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### RAHI-B1 Vulkan 后端（backends/vulkan）——【非叶子，继续拆分】

- **单一职责**：DEP-R04 全引擎唯一允许 Vulkan 原生符号的位置——实现 `rahi_backend.h` internal 接缝的全部后端能力：VkInstance/Device 初始化、内存分配（VMA 类策略）、队列/命令池执行、swapchain/VkImage、同步原语、管线创建、上传执行。
- **职责边界**：做：IBackend 接口全实现 + Vulkan 特有失败码映射（DeviceLost/OutOfDeviceMemory/ShaderCompileFailed → 0x0003 段）；不做：任何抽象面策略（队列退化决策、帧尾队列节奏、上传拆分均属抽象面）、对上暴露任何 `Vk*` 类型（§3.3：后端原生对象禁止出 RAHI 边界）。
- **详设章节映射**：§1.3（Vulkan 符号限定）、§5 表失败映射列、§8 合规"vk* 调用文件清单 ⊆ backends/vulkan"。
- **依赖**：`rahi_backend.h` 接缝（唯一层内入边）；模块级 Core/Math/Profiler（DAG 合法边内）；Core 授权 PlatformWindow.GetNativeHandle（engine_rules.yaml 授权名单：**仅 backends 子层可用**）。
- **禁止调用清单**：除接缝外的全部层内叶子头（后端零层内出边）；Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；`Vk*` 类型/符号出现在本目录之外（DEP-R04 符号扫描红线）。
- **预估业务 C++ 行数**：~1800~2400（实例/设备初始化 ~300 + 内存分配 ~300 + 资源创建 ~400 + 命令/同步 ~450 + swapchain ~350 + 管线 ~350 + 上传执行 ~300 + 失败映射与调试标签 ~250）。**超 500 行红线，触发下钻：第二层按 IBackend 能力面切分（预计 4~6 个后端子叶），输出 docs/rahi/split_L2.md。**
- **豁免标注**：目录级白名单为**既有决议非拆分豁免**：DEP-R03（平台宏 allowed_dirs 含 `src/rahi/backends/`）、DEP-R04（Vulkan 符号 allowed_dirs 仅 `src/rahi/backends/vulkan/`）——均已在 engine_rules.yaml 登记为 [AUTO] 校验，无需收口 Agent 仲裁。**【拆分豁免，待仲裁】标记：无**（行数超限走的是"下钻 L2"路径而非豁免路径）。
- **标记**：【非叶子，继续拆分 → split_L2.md】

### RAHI-B2 Null 后端（backends/null）

- **单一职责**：DEP-R05 全保守空跑后端——IBackend 全接口 no-op/最小实现，能力查询全 false，供无 GPU 环境（CI/服务器）编译运行与保守路径验证。
- **职责边界**：做：全 API 空跑、句柄记账透传（供 RAHI-2 生命周期逻辑在 Null 后端下仍可全链路测试）；不做：任何真实 GPU 行为、任何 Vulkan 符号。
- **详设章节映射**：§1.3（DEP-R05）、§2.1 RhiBackend.Null、§5 表"Null 后端全保守"、§8 测试点"Null 后端全 API 空跑"。
- **依赖**：`rahi_backend.h` 接缝；模块级 Core。
- **禁止调用清单**：Vulkan 一切符号（DEP-R04 即便在白名单目录内也不得引入）；除接缝外的层内叶子头；全部上层模块符号。
- **预估业务 C++ 行数**：~150。
- **豁免标注**：无（DEP-R03 白名单注记同 RAHI-B1，既有决议非豁免）。
- **标记**：【叶子，停止拆分进入精细设计】

### 预留位（非叶子，无代码）

- **Metal 原生兜底后端**：R-ARB-1 open（MoltenVK 性能差距测量后决定立项阈值）；立项时为 `src/rahi/backends/metal/` 新后端实现叶子，进后端拆分层（split_L2 或同级）。本层不建目录、不预估行数。
- **绑定模型**：R-ARB-3 open；`rahi_abi.h` 绑定类签名组按 v1-evolving 登记（abi_pending_freeze 已挂 R-ARB-3），落定后统一升档 v1-frozen，不影响本层边界。

---

## 4. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 抽象面叶子预估行数 ≤500 | ✅ 350 / 450 / 250 / 450 / 300 / 220 / 150；后端实现 RAHI-B2 150 ✅ |
| 是否需要 split_L2 | ✅ 需要，且仅一处：RAHI-B1（Vulkan 后端 ~1800~2400 行，后端大文件按停止条件下钻）；抽象面无需 L2 |
| 循环依赖 | ✅ 无：层内边集 14 条全部单向（{2→1, 3→1, 3→2, 4→1, 4→2, 4→3, 4→6, 5→2, 5→4, 6→1, 6→2, 7→2, 7→3, 7→5}，记法 A→B = A 依赖 B）；帧尾安全队列按"数据归 RAHI-2 / 触发归 RAHI-3"切分，RAHI-3→RAHI-2 单向；后端边仅经 `rahi_backend.h` 接缝单向进入，后端零层内出边；模块级全部沿 DAG v1.3 合法边（Core/Math/Profiler）向下 |
| 依赖图一致性 | ✅ §2 链图与 §3 叶子表依赖列已一致化，声明叶子表为准 |
| 粒度合理性 | ✅ 按数据/职责六轴切分（设备/资源/同步/命令/上传/交换链/观测），非按文件位置；RAHI-2（450）与 RAHI-4（450）为最大叶，均有明确裁剪预案（泛型表收拢 / 分派表数据化），未达豁免门槛 |
| 豁免项 | **无【拆分豁免，待仲裁】标记**。RAHI-B1/B2 的 DEP-R03/R04 目录白名单为 engine_rules.yaml 既有 [AUTO] 决议（非收口仲裁事项）；强耦合疑点"帧尾安全队列"已用数据/触发单向切分解耦，无需豁免 |
| 详设文档改动 | 未修改 |
| API/时序/代码 | 未设计（仅职责边界与禁止清单；`rahi_abi.h`/`rahi_backend.h` 仅声明唯一定义点归属与档位，未定义任何新 API 形态） |
| 仲裁决议落实 | R-ARB-6（方案 A）→ RAHI-2/4/5 分配口径注记 Tag=RAHI；R-ARB-1 → Metal 仅预留不建目录；R-ARB-2 → 溢出参数归 RAHI-2 叶内；R-ARB-3 → 绑定类签名 v1-evolving 登记 + abi_pending_freeze 对齐；R-ARB-4 → RAHI-6 扩展点预留；R-ARB-5 → 上传回调上下文按当前契约 [Game] 提交点登记 |
| 头文件抽象面稳定性档位 | ✅ 公共 ABI 集中于 `rahi_abi.h` 唯一定义点（v1-frozen 主体 + 绑定组 v1-evolving）；`rahi_backend.h` 为 internal 档位接缝——与详设 §2.8 总表一致 |
| →Profiler 显式边（v1.3） | ✅ 收敛为 RAHI-7 单一出口，其余 6 抽象叶 + 2 后端叶均禁触 Profiler（**TW-DEV-2 勘误已落文档 2026-11-28：§3 RAHI-1 依赖行原"Profiler（可选）"改为禁触，模块级 →Profiler 边不变、唯一出口 RAHI-7**） |

**待办**：本文档 v1.1 提交 engine-architecture-guardian 复审（依赖方向、循环依赖、粒度合理性、接缝契约头归属）；通过后 9 个叶子（含 RAHI-B2）进入 module-designer 精细设计，同时 module-splitter 启动 **RAHI-B1 下钻拆分 → docs/rahi/split_L2.md**（按 IBackend 能力面切分，预估 4~6 后端子叶，同样遵守 ≤500 停止条件；RAHI-B1 的 L2 拆分与抽象面叶子精细设计可并行推进，互不阻塞）。
