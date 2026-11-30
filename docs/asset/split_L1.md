# Asset 模块 · 第一层拆分文档（split_L1）

> 上位文档：[asset_module_detailed_design.md](../asset_module_detailed_design.md) v1.3（评审通过；ST-ARB-4 路线 A 增补已回填，归档 MODULE-BATCH-ARB11-19.md）
> 依赖规则权威：[global_deps.md](../global_deps.md) v1.4（`asset: [rahi, core, math, profiler]`）
> 上位约束：[03_constitution.md](../03_constitution.md)（ASSET-R01~R06 / DEP-R08 / MEM-R05~R07 / API-R04 / THR-R03/R09）· [05_asset_scene_ecs.md](../05_asset_scene_ecs.md) §2 · [04_memory_thread_gpu.md](../04_memory_thread_gpu.md)
> 拆分者：module-splitter　状态：**v1.0 初版，guardian 收口评审【通过】（2026-11-29）**
> 拆分文档随叶子冻结落卷（2026-11-29，批次 3）一并冻结
>
> **勘误注记（任务书 vs 权威源，随本文档提交 guardian 核对）**：
> 1. 任务书引依赖面 "asset:[core]"，权威源 global_deps.md v1.4 实为 `asset: [rahi, core, math, profiler]`（01 §3.1 / engine_rules.yaml dag_edges 三处一致）。本拆分按权威源执行，全部叶子模块级依赖继承该四元组。
> 2. 任务书称 "Asset 为 DEP-R06 资源模块"；经核对宪法 v1.3，DEP-R06 实为 **Jolt 符号目录边界**（`src/physics/`），与 Asset 无关。Asset 作为资源模块的实质特别义务按以下三条执行并落位（见 §6）：
>    - **ASSET-R01~R06 宪法资源段**全部落实；
>    - **被依赖面枢纽义务**：Asset 被 10 个模块消费（renderer/physics/scene/animation/audio/ui/navigation/localization/streaming/editor/app），对外契约面必须**唯一声明点收口于 AS-11 facade**，任何叶子不得对外暴露 internal 头（跨模块 include 只允许模块级公共契约头）；
>    - **DEP-R08 第三方目录边界**：stb 限 `src/asset/loaders/`、tinygltf 限 `src/asset/importers/` 与 tools/（规则引用源：authorization_lists/engine_rules.yaml 机读白名单；宪法 DEP-R08 为仲裁通道条文；§8 合规扫描）。
> 3. 加载契约面口径（任务书确认项）：**§2.1/§2.2 既有加载 API = v1-frozen 面**；**ErasedLoadHandle 族（LoadErased/GetLoadStateErased/GetFailureErased/UnloadErased）+ LoadChunked = v1-evolving 只增通道**（ST-ARB-4 路线 A，工单包 ⑪~⑲，2026-11-29）。两类档位的契约面归属见 §4。

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1——Asset = 资源生命周期唯一管理者（"数据从磁盘到 GPU 句柄的运输系统"），不理解实体、不理解 Pass。
2. **天然断层**（按数据/职责轴切分，非按 UI/文件位置）：
   - **共享数据轴**（§3.1 GUID 注册表 + §2.3 类型注册表）：Record 状态机、句柄代际、引用计数、类型登记——全部叶子共同读写的数据 Owner，天然单点；
   - **管线轴**（§3.2 加载管线数据流 + §4.2/4.3 时序）：IO 线程池、MPSC、依赖解析、解码调度、装配、驱逐——运输系统的执行侧；
   - **格式数据轴**（§7 序列化/持久化 + §2.9 迁移器）：子格式 schema、清单索引、块索引、迁移器链——磁盘形态与版本演进侧；
   - **入口/门面轴**（§2 对外 API 全部 + §4.1 Init）：v1-frozen 加载契约 + ST-ARB-4 Erased 族提交分派 + 观测 + 错误码——对外唯一声明点。
3. **仲裁决议对拆分的影响**：
   - A-ARB-5（方案 B）：迁移器链为正式实现项 → 迁移链执行引擎独立成叶 AS-7（非预留接口位）；
   - ST-ARB-4（路线 A）：Erased 族为提交面泛化、管线语义零改动 → 不为类型擦除单独开新管线叶，类型唯一定义点归共享数据轴（AS-2），提交分派归门面（AS-11）；
   - A-ARB-1（打包格式待决）：清单/块索引持久化面独立成叶 AS-9，A-ARB-1 裁决只改其内部实现不改边集；
   - A-ARB-2/6（mesh CPU 块保留）：影响 AS-2 cpuBlob 表述与 AS-5 装配路径，裁决前保持详设默认值，不预设结论（§6 跟踪注记）；
   - A-ARB-7（驱逐分母口径）：85%/95% 阈值实现归 AS-4，裁决只改分母常量不改边界；
   - A-ARB-4（IO 线程策略）：IO 线程池归 AS-3 内部，裁决不产生新叶子。
4. **粒度务实原则**：Asset 详设 359 行、对外 API 面宽（6 组 API + 6 类资源形态 + 迁移器 + 观测），预估总量 ≈3480 行业务 C++；11 叶、最大叶 470 行，全部满足 ≤500 停止条件，**无需 split_L2**。

## 2. 子模块总览

| # | 子模块 | 标记 | 预估业务 C++ 行数 | 是否豁免 |
|---|---|---|---|---|
| AS-1 | GUID 基元（guid） | 【叶子，停止拆分进入精细设计】 | ~180 | 否 |
| AS-2 | 注册表与生命周期核心（registry） | 【叶子，停止拆分进入精细设计】 | ~450 | 否 |
| AS-3 | 异步加载管线（load_pipeline） | 【叶子，停止拆分进入精细设计】 | ~470 | 否（接近红线，裁剪方向见叶内注记） |
| AS-4 | LRU 驱逐与账本（eviction） | 【叶子，停止拆分进入精细设计】 | ~220 | 否 |
| AS-5 | GPU 装配面（gpu_assembly） | 【叶子，停止拆分进入精细设计】 | ~260 | 否（含 Scene S-6 确认项表达位，见 §6） |
| AS-6 | 解码钩子实现（decoders） | 【叶子，停止拆分进入精细设计】 | ~380 | 否（DEP-R08 stb 目录边界） |
| AS-7 | 迁移器链（migrator） | 【叶子，停止拆分进入精细设计】 | ~280 | 否 |
| AS-8 | 热重载（hot_reload） | 【叶子，停止拆分进入精细设计】 | ~200 | 否 |
| AS-9 | 序列化/清单/块索引持久化面（persistence） | 【叶子，停止拆分进入精细设计】 | ~300 | 否（A-ARB-1 裁决落点） |
| AS-10 | 导入器（importers） | 【叶子，停止拆分进入精细设计】 | ~320 | 否（DEP-R08 tinygltf 目录边界） |
| AS-11 | 模块门面（facade） | 【叶子，停止拆分进入精细设计】 | ~420 | 否 |

合计 ≈3480 行。**全部叶子 ≤500 行，满足停止条件，无需 split_L2**。

层内依赖关系（**唯一权威依赖图**；记法统一：**A→B = A 依赖 B**，箭头指向被依赖方）：

```
                     AS-11 facade（门面：Init/Shutdown/加载契约/Erased 提交分派/观测/错误码）
                       │（编排 Init 装配钩子、消费各叶能力）
        ┌──────────────┼───────────────┬──────────────┐
        ▼              ▼               ▼              ▼
   AS-8 hot_reload  AS-4 eviction  AS-9 persistence  AS-3 load_pipeline
        │ │(重走管线)   │(LRU 键/Record)   │(.guid 固化)    │ │ │ │ │
        │ └────→ AS-2 ─┴────────────────┼────────────────┘ │ │ │ │
        │          ▲  ▲  ▲             │                  │ │ │ │
        │(原子替换/版本)│  │             │        ┌───────────┘ │ │ │
                       │             │        ▼             ▼ │ ▼
                    AS-2 registry（Record/句柄代际/RefDelta/类型注册表存储）──→ AS-1 guid
                       ▲                ▲                                 │（Hook 契约头仅存指针）
        ┌──────────────┘                │                                 ▼
   AS-5 gpu_assembly（装配/上传回调）  AS-4（同上）            asset_type_hooks.h（模块级契约头）
                                                            
   AS-3 → AS-6 decoders（loader 钩子调用；AS-6 无模块内出边）      AS-9 → AS-1
   AS-3 → AS-7 migrator（解码前 [IO] 调用）；AS-7 → AS-9（仅 schema 布局契约头）
   AS-10 importers → AS-1（GUID 生成）、AS-9（schema 契约头写出）；AS-10 为工具侧，无运行时入边
```

即：
- 层内边集 = {AS-2→AS-1, AS-3→AS-1, AS-3→AS-2, AS-3→AS-5, AS-3→AS-6, AS-3→AS-7, AS-3→AS-9, AS-4→AS-2, AS-5→AS-2, AS-7→AS-9(仅契约头), AS-8→AS-2, AS-8→AS-3, AS-9→AS-1, AS-10→AS-1, AS-10→AS-9(仅契约头), AS-11→AS-2, AS-11→AS-3, AS-11→AS-4, AS-11→AS-8, AS-11→AS-9}，全部单向，无环；AS-6 为纯被调用叶（零模块内出边）；
- **共享类型唯一定义点收敛**（消除文件级 include 环的全部隐患）：
  - `asset_guid.h`（AS-1）：Guid 类型/Null 常量（v1-frozen）；
  - `asset_handle.h`（AS-2）：AssetHandle（复用 Core Handle）、ErasedLoadHandle（v1-evolving，ST-ARB-4 只增通道）、LoadState/FailureInfo 值类型；
  - `asset_type_hooks.h`（**模块级契约头，登记归属 AS-2**）：ResourceTypeDesc/LoaderHooks/GpuAssemblerHooks/EvictHooks 函数指针集（v1-evolving）——AS-2 仅存储指针，AS-3/AS-5/AS-4 仅经该契约头调用，**AS-2 不 include AS-5/AS-6 私有头**；
  - `asset_formats.h`（AS-9）：schemaId 0x0002 子格式内存布局/版本字段（v1-evolving）；
  - `asset_errors.h` + `asset.h`（AS-11）：错误码段 0x0005_xxxx 契约头（模块级）+ 对外 API 聚合头（模块唯一公共面）；
- 模块级出边不变：Asset → [RAHI, Core, Math, Profiler]（global_deps.md v1.4 逐字一致）；banned_edges Asset 行（→ Renderer/ECS/Scene/Physics/Editor/App）在 §3 各叶禁止清单逐叶落实。

---

## 3. 叶子明细

### AS-1 GUID 基元（guid）【叶子，停止拆分进入精细设计】

- **单一职责**：Guid 值类型的全部纯函数：内容哈希生成（导入期）、文本往返、Null 安全语义。零状态、零 IO。
- **职责边界**：做：Guid{hi,lo} 布局与 Null 常量（v1-frozen 唯一定义点 `asset_guid.h`）、GuidToString（FixedStr16）/GuidFromString、导入期内容哈希→Guid 生成（幂等性 = 导入器幂等的根基）；不做：.guid 元文件读写（AS-9）、注册表查找（AS-2）、任何文件/线程操作。
- **详设章节映射**：§2.1 全部、§7 "GUID 稳定性"（哈希生成幂等段）、§8 GUID 行。
- **依赖**：模块内无（全模块最底层）；模块级仅 Core（哈希原语/字符串）。
- **禁止调用清单**：除 Core 外一切模块符号（RAHI/Math/Profiler 含）；文件 IO；注册表/句柄符号；stb/tinygltf（DEP-R08 白名单不含本叶）。
- **预估业务 C++ 行数**：~180（类型+Null 语义 ~40、哈希生成 ~60、文本往返 ~50、自检辅助 ~30）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AS-2 注册表与生命周期核心（registry）【叶子，停止拆分进入精细设计】

- **单一职责**：Asset 模块共享数据轴的唯一 Owner：GUID 注册表（Record/HandleTable）、LoadState 状态机的状态翻转与原子发布契约、句柄代际校验（AssetHandle + ErasedLoadHandle 双面）、引用计数与 RefDelta 结算、资源类型注册表的存储（仅存 Hook 指针）。
- **职责边界**：
  - 做：Record 结构与生命周期状态翻转（§3.1：原子 u8 state、failure 发布契约——Failed 前写入并此后不可变、refcount/pinned/version/deps/cpuBlob/gpuHandles/lastUseFrame）、Retain/Release/SubmitRefDeltas 结算（同帧合并、瞬时负值语义）、句柄代际校验（热重载不换句柄、驱逐后代际递增旧句柄失效）、类型注册表存储 + memoryBudgetShare 合计=1.0 校验（**0.0 分量合法 = Scene S-6 CPU-only 表达位，见 §6 跟踪注记**）、注册表常驻 ≤16MB @1 万条（MemTag=Asset）；
  - 不做：加载执行/IO/线程（AS-3）、LRU 选择与账本阈值（AS-4）、GPU 上传（AS-5）、解码（AS-6）、迁移执行（AS-7）、热重载触发（AS-8）、对外 API 签名（AS-11）。
- **详设章节映射**：§2.4 引用计数（Retain/Release/结算语义）、§2.5 全部（RefDelta）、§2.3 存储段（RegisterResourceType 落库侧；API 签名归 AS-11）、§3.1 全部、§5 "Pinned 冲突"数据侧（拒绝判定数据归本叶，执行归 AS-11）、§8 状态机/引用计数行。
- **依赖**：模块内 AS-1（`asset_guid.h`）；`asset_type_hooks.h` 模块级契约头（Hook 指针存储）；模块级 Core（Handle/原子/容器）。**不依赖 AS-5/AS-6/AS-4**（Hook 仅指针，调用方为下游叶）。
- **禁止调用清单**：Renderer/ECS/Scene/Physics/Editor/App/Streaming 一切符号（banned_edges）；RAHI 符号（gpuHandles 是 Record 字段值，销毁/上传全归 AS-5/AS-4）；文件 IO/线程创建（IO 线程权在 AS-3）；组件/场景直接引用（§3.1 禁止持有条目）；稳态路径堆分配（RefDelta 结算/GetLoadState 每帧路径零分配，MEM-R05，复用 FrameArena/池空闲链）。
- **预估业务 C++ 行数**：~450（Record 状态机与发布契约 ~120、句柄代际表 ~90、Retain/Release/RefDelta 结算 ~100、类型注册表存储+份额校验 ~80、常驻内存管理 ~60）。
- **豁免标注**：无。注：Record 为全模块共享数据，各叶依赖本叶是"数据 Owner 单点"的刻意设计（高内聚），不构成强耦合豁免情形。
- **标记**：【叶子，停止拆分进入精细设计】

### AS-3 异步加载管线（load_pipeline）【叶子，停止拆分进入精细设计】

- **单一职责**：异步加载管线的执行编排：IO 线程池（本模块自有线程）、有界 MPSC 装配消息队列、依赖图解析（DFS/环检测/失败传播/整链取消）、解码调度（loader 钩子 + 解码前迁移器链调用）、Warmup/PriorityHigh 优先级调度、状态翻转协调。
- **职责边界**：
  - 做：IO 线程池启动/关闭/排空（§4.1/§4.4，配额来自 Core EngineConfig，C-ARB-6 口径）、有界 MPSC（容量 1024、满载背压 IO 阻塞投递、饥饿阈值 512 告警，THR-R03）、依赖 DFS + 环检测（DependencyCycle 整链取消，ASSET-R04）+ 失败传播链（保留最深失败码）、hash 校验/CorruptData 分流、[Game 提交点] 装配消息投递与 1ms/帧预算顺延（进度不回退）、Warmup 降级暂停（IO 饥饿时）、LoadSync 白名单执行体（调用点登记核对归 AS-11，本叶只提供执行体）、关停排空（未完成项标 Cancelled）；
  - 不做：gpuAssembler 调用（AS-5 在提交点消费本叶消息）、LRU/账本（AS-4）、迁移器实现（AS-7，本叶仅调用）、持久化读包（AS-9 提供读原语）、对外 API。
- **详设章节映射**：§2.2 管线语义段（Load/LoadErased 共用管线：依赖解析/解码/装配/迁移器链/RefDeltas 结算语义一致——ST-ARB-4 口径）、§3.2 全部、§4.2/§4.4、§5（依赖环/IO 饥饿/装配超预算/CorruptData 行）、§6（Load <2µs、IO ≥800MB/s、解码调度、稳态 0 分配）、§8 依赖/失败/IO 饥饿行。
- **依赖**：模块内 AS-2（Record 翻转）、AS-5（装配消息投递接口）、AS-6（loader 钩子经 `asset_type_hooks.h` 调用）、AS-7（解码前迁移链 [IO] 调用）、AS-9（读包/块索引原语）、AS-1；模块级 Core（线程池配额/MPSC 原语）、RAHI（仅上传完成回调事件接收侧——上传编排本身在 AS-5）。
- **禁止调用清单**：Renderer/ECS/Scene/Physics/Editor/App 一切符号（banned_edges）；RAHI EnqueueUpload（上传编排归 AS-5）；主线程同步 IO（LoadSync 白名单路径之外，ASSET-R02）；无界队列（THR-R03）；stb/tinygltf 直接 include（DEP-R08 目录边界——解码钩子实现在 AS-6，本叶仅经 Hook 指针调用）；事件总线发布加载完成事件（AssetLoaded/AssetReloaded 发布权归 AS-5/AS-8，避免双发布点）。
- **预估业务 C++ 行数**：~470（IO 线程池 ~90、MPSC/背压 ~60、依赖 DFS/环检测/失败传播 ~110、解码调度/取消/顺延 ~90、状态翻转协调 ~70、Warmup/PriorityHigh 调度 ~50）。**接近 500 红线的裁剪方向（预先登记）**：优先级调度策略表外置为数据表；若精细设计仍超限，回本层评审"IO 线程池"是否独立成叶（届时评估，非本层决策）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AS-4 LRU 驱逐与账本（eviction）【叶子，停止拆分进入精细设计】

- **单一职责**：显存/CPU 账本与 LRU 驱逐策略：ResidencyStats/budgetUsagePct、85%/95% 阈值触发、LRU 尾部选择、驱逐执行编排（evictor 钩子 + 帧尾安全队列联动）。
- **职责边界**：做：账本累计（按资源类型分列 gpuBytes/cpuBytes）、85%/95% 触发（分母 = Asset 管辖预算，A-ARB-7 当前默认口径，裁决只改分母常量）、LRU 时间轮增量维护（§6 风险点②：改增量时间轮，实现归 internal）、驱逐执行（state=Evicting → evictor 回调：RAHI Destroy 入帧尾安全队列 + cpuBlob 释放 → Record 留元数据 state=Unloaded + 代际递增）、驱逐风暴帧尾分批、ResidencyStats 快照（稳态零分配）；不做：Record 翻转本体（AS-2）、Unload API 语义（AS-11）、上传失败触发的一轮重试（AS-5 侧触发本叶执行）。
- **详设章节映射**：§2.4 驱逐策略段、§4.3 全部、§5（Pinned 冲突执行侧/上传失败重试触发侧）、§6（驱逐延迟 ≤1 帧、ResidencyStats 零分配）、§8 预算/驱逐行。
- **依赖**：模块内 AS-2（Record 读面：lastUseFrame/refcount/pinned/state；evictor 钩子经 `asset_type_hooks.h` 调用）；模块级 RAHI（仅帧尾安全队列 Destroy 投递，MEM-R06）、Core。
- **禁止调用清单**：Renderer/ECS/Scene/Physics/Editor/App 一切符号；RAHI 上传/创建面（本叶只有 Destroy 经帧尾队列）；直接修改 Record 业务字段（仅经 AS-2 状态接口）；Pinned 资源驱逐（ASSET-R03 硬语义）；驱逐策略自研绕过 evictor 钩子（GPU 句柄销毁必须走 Hook，类型 Owner 语义）；每帧堆分配快照（MEM-R05）。
- **预估业务 C++ 行数**：~220（账本/阈值 ~70、LRU 时间轮 ~80、驱逐执行/帧尾联动/分批 ~70）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AS-5 GPU 装配面（gpu_assembly）【叶子，停止拆分进入精细设计】

- **单一职责**：[Game 提交点] 的 GPU 装配编排：消费装配消息 → gpuAssembler 钩子调用 → RAHI EnqueueUpload → 上传完成回调 → Ready 翻转；含 CPU-only 资源直通路径与上传失败重试。
- **职责边界**：
  - 做：提交点每帧消息消费（1ms 预算内批量，超额顺延归 AS-3 消息侧）、gpuAssembler [Game] 钩子调用（经 `asset_type_hooks.h`）、RAHI EnqueueUpload 与上传完成回调 → Ready + Publish AssetLoaded 事件（**本叶为 AssetLoaded 唯一发布点**）、上传失败（RAHI OOM）→ Failed{UploadFailed} + 触发 AS-4 驱逐一轮后自动重试 1 次、**CPU-only 直通路径**（gpuAssembler=空实现 + memoryBudgetShare=0.0 的资源类型：Record 无 gpuHandles、解码完成即 Ready——Scene S-6 "Level/Prefab" 注册形态的表达位，确认项未闭，见 §6）；
  - 不做：上传策略（mip/格式归导入器离线，§1.2）、句柄销毁（AS-4 evictor 侧）、解码（AS-6）、API 签名（AS-11）。
- **详设章节映射**：§2.3 gpuAssembler Hook 线程契约、§3.2 [Game] 段、§4.2 装配段、§5（上传失败行）、§6（上传吞吐 ≥1GB/s、主线程装配 ≤1ms）、§8 失败行（上传重试路径）。
- **依赖**：模块内 AS-2（Record 句柄集写入/翻转）；模块级 RAHI（EnqueueUpload/帧尾队列回调）、Core。**注意：gpuAssembler 待 Asset 确认跟踪项（pipeline_status scene 行）落在 AS-5 + AS-2 两叶的精细设计义务**（§6）。
- **禁止调用清单**：Renderer 一切符号（RAHI 是唯一 GPU 通道，banned_edges + 02 层契约）；ECS/Scene/Physics/Editor/App/Streaming 符号；文件 IO/解码（AS-6/AS-9）；绕过 gpuAssembler 钩子直写句柄集；每帧堆分配（装配路径稳态零分配）。
- **预估业务 C++ 行数**：~260（提交点消费编排 ~80、EnqueueUpload/回调 ~90、CPU-only 直通 ~30、上传失败重试 ~60）。
- **豁免标注**：无（Scene S-6 确认项为**跟踪注记**而非拆分豁免——见 §6）。
- **标记**：【叶子，停止拆分进入精细设计】

### AS-6 解码钩子实现（decoders）【叶子，停止拆分进入精细设计】

- **单一职责**：内置资源类型的 loader 钩子实现体：stb 图像解码（.ktex）、tinygltf 解析（.kmesh 静态网格），产出解码数据块。**stb include 仅限本叶（src/asset/loaders/，DEP-R08 机读名单）**。
- **职责边界**：做：stb 路纹理解码（≥300MB/s/线程预算）、tinygltf 静态网格顶点/索引流抽取（meshlet 元数据预留）、解码失败原始错误上下文（DecodeFailed 不静默，API-R04）、[IO 线程] 线程契约遵守；不做：上传（AS-5）、迁移（AS-7，输入已迁移到 vCurrent）、运行时格式读写（AS-9）、GUID（AS-1）、任何其他格式（.kmat/.kanim 解码体落位随资源类型扩展在 AS-6 内增补实现文件，不新增叶子）。
- **详设章节映射**：§2.3 loader Hook 契约、§3.2 解码段、§5 解码失败行、§6 解码吞吐、§8 合规行（stb 目录扫描）。
- **依赖**：模块内无（纯被调用叶，零模块内出边）；模块级 Core（缓冲/错误码）、Math（网格变换用，DAG 合法边内）。
- **禁止调用清单**：Renderer/ECS/Scene/Physics/Editor/App/Streaming 一切符号；RAHI 符号（解码产物是 CPU 块，句柄在 AS-5）；AS-2/AS-3 及其他叶私有头（仅经 Hook 指针被调用）；stb 之外第三方库（DEP-R08）；堆分配无 Tag（MemTag=Asset 强制）。
- **预估业务 C++ 行数**：~380（stb 纹理 ~140、tinygltf 网格 ~180、错误上下文/Tag 内存封装 ~60）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AS-7 迁移器链（migrator）【叶子，停止拆分进入精细设计】

- **单一职责**：运行时格式版本迁移的唯一执行者：迁移器注册表、链式执行引擎（vN→vN+1 逐级、不跳步、整链幂等）、MigratorMissing/MigrationFailed 两类失败终态产出、内置迁移器实现（A-ARB-5 方案 B 正式实现项）。
- **职责边界**：
  - 做：RegisterMigrator 落库（幂等覆盖同 (schemaId, fromVer)——API 签名归 AS-11，落库与执行归本叶）、链执行（加载时按 Record 版本逐级迁移，重复加载不二次迁移）、失败终态区分（链缺失→0x0005_0007 MigratorMissing；链完整执行失败→0x0005_0008 MigrationFailed；不静默降级、不回退 Unloaded）、[IO 线程] 纯数据变换契约（不触 GPU/句柄）、内置迁移器（.ktex/.kmesh/.kmat/.kanim 各版本，v1→v3 合成用例集的正式实现位）；
  - 不做：schema 布局定义（AS-9 契约头唯一）、版本判定来源（Record.version 读自 AS-2）、对外注册 API 签名（AS-11）。
- **详设章节映射**：§2.9 全部、§7 版本兼容策略（方案 B 落点）、§5 版本不匹配行（失败码口径对齐）、§8 版本迁移行（**迁移链用例落位见 §5**）。
- **依赖**：模块内 AS-9（**仅 `asset_formats.h` schema 布局契约头**，不含 IO 面）；模块级 Core（缓冲/错误码）。
- **禁止调用清单**：Renderer/ECS/Scene/Physics/Editor/App 一切符号；RAHI/GPU 一切触碰（纯数据变换）；AS-2/AS-3 私有头（版本入参与结果回传经 AS-3 管线调用边界）；静默降级/回退重载（API-R04 禁令）；跳步执行/自研"整库重导"捷径（方案 B 决议禁止）；Scene 迁移器注册表触碰（双模块各自自有，命名/签名一致即可）。
- **预估业务 C++ 行数**：~280（注册表 ~60、链执行引擎 ~120、内置迁移器+合成用例支撑集 ~100）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AS-8 热重载（hot_reload）【叶子，停止拆分进入精细设计】

- **单一职责**：开发/编辑器构建的热重载机制：Core FileSystem.Watch 事件消费、按 GUID 重走加载管线、原子替换 + 版本递增、AssetReloaded 事件发布、失败保持旧版。
- **职责边界**：做：EnableHotReload 落地（watchRoots 注册）、变更事件 [Game] 队列化、重载触发（复用 AS-3 管线，不另建第二管线）、Ready 时原子替换内容 + version+1（ASSET-R05）、AssetReloaded 发布（Core 总线，**本叶唯一发布点**）、热重载失败保持旧版本（Failed 记录、版本号不递增）、旧内容释放走帧尾安全队列；不做：Watch 原语实现（Core 提供）、管线本体（AS-3）、子资产级粒度（A-ARB-3 待决，裁决前资产级原子替换为唯一口径）、发布构建裁剪（编译期开关归 AS-11 Init 决策）。
- **详设章节映射**：§2.6 全部、§5 热重载失败行、§6 压测（热重载贴图 <1s/网格 <2s 零泄漏）、§8 热重载行。
- **依赖**：模块内 AS-2（原子替换/版本字段）、AS-3（重走管线）；模块级 Core（Watch/事件总线）。
- **禁止调用清单**：Renderer/ECS/Scene/Physics/Editor/App 一切符号；自建文件监视（Watch 权在 Core，§1.3）；绕过管线直接解码替换（必须重走 Loading→Ready 全链）；运行时 Unpin（运行时禁令语义归属 AS-11 API 面）；事件双发布（AssetReloaded 唯一发布点在本叶）。
- **预估业务 C++ 行数**：~200（Watch 消费/队列 ~60、原子替换+版本 ~70、事件/失败保持 ~70）。
- **豁免标注**：无（A-ARB-3 若立项，落点在本叶内部扩展，不产生新叶子或新跨叶依赖）。
- **标记**：【叶子，停止拆分进入精细设计】

### AS-9 序列化/清单/块索引持久化面（persistence）【叶子，停止拆分进入精细设计】

- **单一职责**：Asset 磁盘形态与运行时格式的唯一读写面：schemaId 0x0002 子格式（.ktex/.kmesh/.kmat/.kanim/资源清单）内存布局与版本字段定义、.guid 元文件固化、发布包清单索引（GUID→偏移/长度）、分块资产的块索引（LoadChunked 依赖面）。
- **职责边界**：做：子格式 schema 布局唯一定义点（`asset_formats.h`）、字段只增不改位宽/废弃字段保留编号的演进原则守护、.guid 元文件读写（禁止"改 .guid 修复加载失败"的校验位）、包清单索引（ARB-D10 落定前散文件形态 = A-ARB-1 默认表述）、**块索引解析（LoadChunked 的块表来源，§2.2 ST-ARB-4 增补落点）**、读包原语（AS-3 调用）；不做：schemaId 顶层登记（Core §7）、迁移执行（AS-7）、导入器 UI/工具（tools/ + AS-10）、打包格式容器细节决策（A-ARB-1 待决，本叶留切换位）。
- **详设章节映射**：§7 全部、§2.2 LoadChunked 注释（块索引归本面）、§4.1 GUID 注册表扫描（开发期元文件/发布期包清单——两形态切换位）、§8 GUID 行（.guid 缺失重建）。
- **依赖**：模块内 AS-1（`asset_guid.h`）；模块级 Core（IO 原语）。
- **禁止调用清单**：Renderer/ECS/Scene/Physics/Editor/App 一切符号；RAHI 符号；修改 schemaId 顶层编号（Core §7 权威）；修改 .guid 文件以"修复"失败（§7 禁令）；stb/tinygltf（DEP-R08 不含本叶）；序列化字段内资源引用非 Guid 文本形式（ASSET-R01）。
- **预估业务 C++ 行数**：~300（子格式读写 ~120、.guid 元文件 ~60、包清单/块索引 ~120）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AS-10 导入器（importers）【叶子，停止拆分进入精细设计】

- **单一职责**：assetc 导入工具的支撑库：源资产（PNG/glTF/材质/动画）→ 运行时格式的离线转换编排、GUID 生成与固化调用、幂等导出保证。**tinygltf include 限本叶与 tools/（src/asset/importers/，DEP-R08 机读名单）**；接口在此登记、UI 不在本模块内（§1.3 边界裁剪）。
- **职责边界**：做：tinygltf→.kmesh/.kmat/.kanim 转换编排、stb 源→.ktex 转换（复用 AS-6 解码核为库形式）、GUID 内容哈希生成 + .guid 固化（经 AS-1/AS-9 原语）、离线 mip/格式决策的执行位（渲染策略归离线决策，§1.2——运行时只按元数据执行）、幂等性保证（hash/GUID 稳定，§6 压测项）、迁移器首版产出（v1 格式随导入器落地）；不做：assetc CLI/编辑器 UI（tools/）、运行时加载（AS-3）、运行时格式 schema 定义权（AS-9 唯一，本叶按契约头写出）。
- **详设章节映射**：§1.3（tinygltf 目录边界）、§7 GUID 稳定性段、§6 压测（导入器幂等）、§2.3 memoryBudgetShare 离线决策来源侧。
- **依赖**：模块内 AS-1（GUID 生成）、AS-9（schema 契约头写出）；模块级 Core、Math。**运行时叶子（AS-2~AS-8/AS-11）禁止依赖本叶**（离线/运行时分离，工具侧零运行时入边）。
- **禁止调用清单**：Renderer/ECS/Scene/Physics/Editor/App 一切符号；RAHI 符号（离线产出 CPU 格式）；被任何运行时叶子 include（依赖方向单向：仅本叶→AS-1/AS-9）；stb/tinygltf 之外第三方（DEP-R08）；非确定性输出（浮点/排序须定序，幂等红线）。
- **预估业务 C++ 行数**：~320（tinygltf 导入编排 ~150、GUID 生成/固化桥 ~70、幂等导出/元数据写出 ~100）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AS-11 模块门面（facade）【叶子，停止拆分进入精细设计】

- **单一职责**：Asset 模块对外唯一声明点与生命周期编排：Init/Shutdown、全部对外 API 契约头（v1-frozen 加载面 + ST-ARB-4 Erased 族 v1-evolving 只增通道的分派）、LoadSync 白名单登记核对、错误码段契约头、QueryAssetStats 观测聚合、内置资源类型注册编排。
- **职责边界**：
  - 做：Init 编排（§4.1：IO 线程池启动→类型注册编排→GUID 注册表扫描，预算 <50ms——类型注册编排 = 将 AS-6 loader/AS-5 gpuAssembler/AS-4 evictor 钩子桥入 RegisterResourceType 落库 AS-2）、Shutdown 编排（§4.4：CPU 残余释放 + IO 线程关闭 + 统计复核；GPU 侧步骤归 Renderer 关停段，禁止 DestroyDevice 之后触碰 RAHI——THRA-R09 衔接口径原样保留）、对外 API 签名唯一定义点（`asset.h`：Load/GetLoadState/GetFailure/SetPinned/Unload/LoadSync/Warmup/Retain/Release/QueryResidency/SubmitRefDeltas/EnableHotReload/QueryAssetStats/RegisterResourceType/RegisterMigrator——**v1-frozen 签名逐字对齐详设 §2**）、**Erased 族分派**（LoadErased/LoadChunked 提交面：经 AS-2 类型注册表分派重入 AS-3 管线；GetLoadStateErased/GetFailureErased/UnloadErased 薄转发；Guid 未登记→0x0005_0001 NotFound）、LoadSync 白名单机读登记与违规核对（ASSET-R02）、SetPinned 运行时 Unpin 恒返回 NotSupported + 编辑器专用解除接口注入点、QueryAssetStats 聚合（ioBytesQueued/装配耗时/重载计数/失败分列——PERF-R04/ASSET-R06 红线数据源）、错误码段 0x0005_xxxx 契约头维护；不做：任何管线执行/数据变换/IO（全部下发）、事件发布（AS-5/AS-8 唯一发布点）、业务状态存储（AS-2）。
- **详设章节映射**：§2 全部（对外 API 契约 + §2.8 ABI 总表模块级登记位）、§4.1/§4.4、§5 全表分流入口、§6（AssetStats 数据源、注册表常驻对账）、§8 合规行（banned_edges 扫描/白名单核对——扫描口径在本叶登记）。
- **依赖**：模块内 AS-2/AS-3/AS-4/AS-8/AS-9（编排面；**禁止直调 AS-5/AS-6/AS-7/AS-10**——分别经 AS-3 管线、Init 钩子桥接、AS-2 落库触达）；模块级 Core（Result/FrameArena）、Profiler（统计打点可选边，DAG 合法边内）。
- **禁止调用清单**：Renderer/ECS/Scene/Physics/Editor/App 一切符号（banned_edges；**注意：Asset 不允许调用 Renderer，SetPinned 编辑器解除为"编辑器经注入调用 Asset"，方向相反**）；RAHI 一切符号（Init/Shutdown 编排不得触碰 RAHI 设备面，§4.4 口径）；Streaming 符号（依赖方向：Streaming→Asset 单向，Erased 族为 Streaming 提供面而非消费面）；对外暴露任何叶私有头（跨模块 include 仅 `asset.h`/`asset_errors.h`/`asset_handle.h` 契约头）；v1-frozen 签名改动（ST-ARB-4 口径：只增不改）；事件直发。
- **预估业务 C++ 行数**：~420（Init/Shutdown 编排 ~110、v1-frozen 加载面门面 ~100、Erased 族+LoadChunked 分派 ~90、QueryAssetStats 聚合 ~50、错误码/白名单登记 ~70）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

---

## 4. 契约面归属总表（v1-frozen / v1-evolving / 迁移链）

> 本节为任务书特别义务的落位：加载契约 v1-frozen 面与 ErasedLoadHandle 族 v1-evolving 只增通道、迁移链 v1→vN 契约面归属，逐项登记唯一定义点。

| 契约面 | 档位 | 唯一定义点（叶） | 说明 |
|---|---|---|---|
| Guid/Null/GuidToString/From | v1-frozen | AS-1 `asset_guid.h` | 详设 §2.1 逐字 |
| AssetHandle/LoadState/FailureInfo/LoadFlags/Load<T>/GetLoadState/GetFailure/LoadSync/Unload/SetPinned/Warmup/Retain/Release/QueryResidency/SubmitRefDeltas/EnableHotReload/LRU 语义/热重载语义 | **v1-frozen** | AS-11 `asset.h`（API 签名）+ AS-2（语义实现） | 详设 §2.2/§2.4/§2.5/§2.6 逐字；**签名只读，任何增改走仲裁** |
| ErasedLoadHandle 类型 | v1-evolving（只增通道，ST-ARB-4） | AS-2 `asset_handle.h`（类型定义） | 值语义票据、Owner=注册表、代际校验同 AssetHandle、零类型感知 |
| LoadErased/GetLoadStateErased/GetFailureErased/UnloadErased/LoadChunked | v1-evolving（只增通道，ST-ARB-4） | AS-11 `asset.h`（提交分派面） | 分派经 AS-2 类型注册表重入 AS-3 管线；管线语义零改动（详设 §2.2 回填注记）；Streaming 经此面派发（其 ItemRecord 持 ErasedLoadHandle）——**本面为 Streaming 的上游供给，Asset 禁止反向依赖 Streaming** |
| ResourceTypeDesc/LoaderHooks/GpuAssemblerHooks/EvictHooks | v1-evolving | 模块级 `asset_type_hooks.h`（归属登记 AS-2） | Hook 线程契约 [IO]/[Game]/[Game] 逐字；内存份额分母口径（A-ARB-7 联动） |
| RegisterMigrator 签名 + MigratorMissing/MigrationFailed 失败码 | v1-evolving（随实现落地评估升档） | AS-11 `asset.h`（签名）+ `asset_errors.h`（失败码 0x0005_0007/0008） | §2.9；A-ARB-5 方案 B |
| **迁移链 v1→vN 契约面归属** | — | **链执行引擎+内置迁移器 = AS-7；schema 布局/版本字段 = AS-9 `asset_formats.h`；注册 API 签名 = AS-11；执行时点（loader 解码前 [IO]）= AS-3 调用位；Record 版本来源 = AS-2** | 与 Scene §7 RegisterMigrator 命名/签名双模块一致；逐级不跳步、整链幂等、不静默 |
| 子格式 schemaId 0x0002_xxxx 登记表 | v1-evolving | AS-9 | 顶层 schemaId=0x0002 归 Core §7 |
| ResidencyStats/AssetStats 字段 | v1-evolving | AS-11 | 字段聚合源：AS-4（ResidencyStats）+ 各叶打点（AssetStats） |
| 错误码段 0x0005_xxxx | — | AS-11 `asset_errors.h` | 最终占用以 Core §7 错误码登记表为准 |
| LoadSync 白名单机读清单 | — | AS-11 | ASSET-R02 合规核对口径登记位 |

---

## 5. 详设 §8 测试点清单落位（含迁移链用例落位）

> 详设 §8 各行 → 叶子测试面归属；**"版本迁移"行（A-ARB-5 方案 B 配套回填）的迁移链用例落位如下**，叶内测试面 = 该叶精细设计的测试章节义务，集成断言 = 跨叶链路用例。

| 详设 §8 类别 | 主落位叶 | 协同/集成断言落位 |
|---|---|---|
| 状态机（全迁移穷举/Evicting→Load 中断重入/Failed 原因链/重复 Load 计数） | AS-2 | 集成：AS-3（中断重入）+ AS-11（重复 Load 同句柄） |
| GUID（哈希幂等/文本往返/Null 安全/.guid 缺失重建） | AS-1；.guid 元文件部分 AS-9 | — |
| 引用计数（守恒/瞬时负值/Pinned 解除拒绝/LRU 合格项） | AS-2 | AS-4（LRU 合格项联动） |
| 依赖（拓扑排序/环检测 2·3·自环/失败传播链/取消后 Retain 释放） | AS-3 | AS-2（失败传播经 Record） |
| 预算/驱逐（85%/95%/句柄失效/驱逐风暴/Pinned 全额拒绝） | AS-4 | AS-5（上传失败触发重试联动） |
| 热重载（贴图/网格预算/失败保持旧版/版本单调/渲染中旧数据本帧有效） | AS-8 | AS-2（版本单调）、AS-4（帧尾释放） |
| **版本迁移（迁移链用例落位，详设 §8 ①②③）** | **AS-7（主落位：链执行引擎 + 内置迁移器合成用例集）** | **①多级链逐级不跳步（v1→v2→v3）+ 整链幂等（重复加载不二次迁移）：AS-7 为主断言，"重复加载同 Record 不二次迁移"跨 AS-2（version 持有）集成断言；②链缺失→Failed{0x0005_0007 MigratorMissing}：AS-7 产出终态，经 GetFailure 原因链可查 = AS-2 发布契约集成断言，依赖传播链保留最深失败码 = AS-3 集成断言；③链完整执行失败→Failed{0x0005_0008 MigrationFailed}：同上双集成。三类均比对 Scene §8 口径合成用例；schema 输入构造用 AS-9 `asset_formats.h` 合成 v1/v2/v3 数据** |
| 失败（OOM 注入/CorruptData 位翻转/上传失败重试/IO 饥饿调度） | AS-3（OOM/CorruptData/饥饿）、AS-5（上传重试） | — |
| 性能（§6 压测四项进回归基准） | AS-11（数据源聚合 + 回归登记） | 各叶预算行自测 |
| 合规（stb/tinygltf 目录边界 DEP-R08 / ECS 符号零引用 banned_edges / 同步加载白名单核对 ASSET-R02） | AS-11（扫描口径登记） | AS-6（stb 限域）、AS-10（tinygltf 限域）叶内自证 |

---

## 6. 特别义务与跟踪注记

| # | 事项 | 状态 | 拆分层落位 | 义务归属 |
|---|---|---|---|---|
| T-1 | **Scene S-6 确认项**：Scene::Init 向 Asset 注册 "Level"/"Prefab"，gpuAssembler=空实现、evictor=释放反序列化块、memoryBudgetShare=0.0 CPU-only blob 不入 GPU 账本——【该口径需 Asset 侧确认可表达，随 A-ARB-2/6 联动确认】（scene 详设 §4.1 / scene split_L1 S-6 / pipeline_status scene 行 "gpuAssembler 待 Asset 确认跟踪"） | **跟踪中，未闭环** | ① AS-2：类型注册表存储须允许 memoryBudgetShare=0.0 分量（合计=1.0 校验不拒 0.0）；② AS-5：CPU-only 直通路径（无 gpuHandles 的 Ready 落地）为必答表达位；③ evictor=释放反序列化块经既有 Hook 面，零新增机制。**本拆分不预设 A-ARB-2/6 结论，只保证表达位存在**；确认结论随 A-ARB-2/6 裁决回填 scene/asset 双侧详设 | AS-2/AS-5 精细设计必须落"0.0 份额 + 空装配直通"可行性结论；AS-11 Init 编排接受外部（Scene）RegisterResourceType 调用面 |
| T-2 | **ErasedLoadHandle 族 = Streaming 派发面供给义务**（ST-ARB-4 路线 A，Streaming 详设 v1.2 §3.1/§4.2③ 同步落定） | 已落定 | §4 契约面归属表：类型 AS-2 / 分派 AS-11；依赖方向单向 Streaming→Asset；LoadChunked 块索引来源 = AS-9 | AS-11/AS-2/AS-9 精细设计对齐 Streaming ItemRecord 持票语义 |
| T-3 | **DEP-R06 勘误注记**（宪法 DEP-R06 = Jolt 符号边界，无涉 Asset；资源模块特别义务按 §头注记三条执行：ASSET-R01~R06 + 被依赖面枢纽 + DEP-R08 目录边界）——**勘误成立（DEP-R06=Jolt 目录边界）** | **guardian 确认，已闭环（评审 2026-11-29）** | §头注记 + AS-6/AS-10 目录边界禁止清单 + AS-11 唯一声明点收口 | 已闭环，无后续动作 |
| T-4 | 任务书依赖面 "asset:[core]" 勘误（权威源 global_deps.md v1.4 = [rahi, core, math, profiler]）——**勘误成立** | **guardian 确认，已闭环（评审 2026-11-29）** | 全文按权威源；AS-5/AS-4 的 RAHI 边与 AS-11 Profiler 可选边均在其内 | 已闭环，无后续动作 |
| T-5 | A-ARB-1/2/3/4/6/7 开放裁决项的拆分层预案 | 开放 | A-ARB-1→AS-9 内部切换位；A-ARB-2/6→AS-2 cpuBlob 表述 + AS-5 路径 + Scene S-6 联动（T-1）；A-ARB-3→AS-8 内部扩展位；A-ARB-4→AS-3 内部；A-ARB-7→AS-4 分母常量。**全部裁决不改变本层边集与叶集** | 各叶精细设计不得预设结论 |

---

## 7. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 叶子预估行数 ≤500 | ✅ 180 / 450 / 470 / 220 / 260 / 380 / 280 / 200 / 300 / 320 / 420 |
| 是否需要 split_L2 | ❌ 不需要（最大叶 AS-3 470 行，已预留裁剪方向） |
| 循环依赖 | ✅ 无：层内边集（§2，A→B = A 依赖 B）全部单向；共享类型唯一定义点收敛于模块级/叶级契约头（asset_guid.h→AS-1、asset_handle.h+asset_type_hooks.h→AS-2、asset_formats.h→AS-9、asset.h+asset_errors.h→AS-11），无文件级 include 环；AS-6 零出边、AS-10 零运行时入边 |
| 模块级 DAG 一致性 | ✅ 拆分未新增/削减跨模块边：Asset → [RAHI, Core, Math, Profiler]（global_deps.md v1.4 逐字）；banned_edges Asset 行（→Renderer/ECS/Scene/Physics/Editor/App）逐叶落实；ECS 禁依赖（§1.2）由 AS-11 唯一声明点守住 |
| 豁免项 | 无【拆分豁免，待仲裁】标记（T-1 Scene S-6 为跟踪注记，非豁免；AS-3 接近红线已预留数据表化裁剪方向） |
| v1-frozen 面保护 | ✅ §2.1/§2.2 既有签名零改动，全部归 AS-11 `asset.h` 唯一定义点；Erased 族按 v1-evolving 只增通道登记，不与 frozen 面混档 |
| 迁移链用例落位 | ✅ §5：AS-7 主落位 + AS-2/AS-3 集成断言，详设 §8 ①②③ 逐条映射 |
| 详设文档改动 | 未修改（T-1/T-3/T-4 勘误与跟踪仅在本拆分文档登记，回填义务移交后续工单） |
| API/时序/代码 | 未设计（仅职责边界、禁止清单、契约面归属与定义点，符合拆分约束） |
| 仲裁决议落实 | A-ARB-5→AS-7 正式实现叶；ST-ARB-4→Erased 族/LoadChunked 归属落位且管线叶不分叉；A-ARB-1~4/6/7→§6 T-5 预案不预设结论 |

**待办**：本文档 v1.0 提交 engine-architecture-guardian 复审（依赖方向、循环依赖、粒度合理性、T-3/T-4 勘误口径）；通过后 11 个叶子进入 module-designer 精细设计。硬性落款义务：AS-2/AS-5 须在精细设计中对 T-1（Scene S-6 确认项）给出"0.0 份额 + 空装配直通"可行性结论；AS-3 超限裁剪方向（优先级调度表数据化）须先落精细设计再评估是否回本层。
