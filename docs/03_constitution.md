# 03 · 架构规约宪法（Constitution v1.8）

> **本文档是全部规则的唯一权威源**。其他文档引用规则条目，不得复制修改后的版本。
> 机读同步清单：`../rules/engine_rules.yaml`（校验 Agent 消费，编号与本文一一对应）。
> 修改宪法：每条规则变更需记录修订记录（§10），破坏性规则变更走人工仲裁（ARB-D06）。

规则归属标记：**[AUTO]** 静态可自动校验（CI/校验 Agent 执行）｜**[ARB]** 语义级规则，静态工具只能部分检测，需评审与人工裁决。

---

## 第 1 章 依赖规则（DEP）

| 编号 | 规则 | 归属 | 校验方式 |
|---|---|---|---|
| **DEP-R01** | 模块依赖必须且只能来自 01 文档 §3.1 边清单；构建后 include 图必须与 YAML `dag_edges` 一致，**禁止循环依赖** | [AUTO] | include 图扫描 + 拓扑排序 |
| **DEP-R02** | 上层可依赖下层，下层禁止依赖上层；未在边清单中的同层依赖一律违规 | [AUTO] | 同上 |
| **DEP-R03** | 平台适配（macOS/iOS/Win/Linux/Android）只能出现在 Core 的平台子层与 RAHI 后端子层；其余模块禁止出现平台条件编译（`#ifdef _WIN32` 等），平台差异须经 Core 注入的平台接口。例外白名单增补：App 平台入口目录 `src/app/platform_entry/`（v1.2，仅此单目录，不得泛化）；该目录强制采用分平台编译单元写法——每平台一个 `main_*.cpp`，构建系统按平台选择性编译，源码内零平台宏 | [AUTO] | ifdef 扫描（白名单目录外报警） |
| **DEP-R04** | Vulkan 原生 API 只允许出现在 `src/rahi/backends/vulkan/` 目录 | [AUTO] | 符号/头文件扫描 |
| **DEP-R05** | 后端可替换性：RAHI 必须维护 Null 后端（无 GPU 空实现）可编译，保证 RAHI 抽象未泄漏后端细节 | [AUTO] | CI 编译配置 |
| **DEP-R06** | Jolt 符号只允许出现在 `src/physics/` | [AUTO] | 符号扫描 |
| **DEP-R07** | ImGui 符号只允许出现在 `src/editor/` 与 Core 调试覆盖层白名单目录 | [AUTO] | 符号扫描 |
| **DEP-R08** | 新增第三方依赖必须走仲裁 ARB-D01；白名单外 include 直接拒绝 | [AUTO] | 依赖清单核对 |
| **DEP-R09** | 事件总线只允许单向发布/订阅；禁止用事件实现"回调后修改发布者状态"的隐式循环 | [ARB] | 评审 |
| **DEP-R10** | Network 不允许直接依赖 ecs、scene；网络到实体的映射必须通过上层 App/Scene 的适配层转发，引擎不做内置网络快照/自动复制 | [AUTO] | include 图扫描（banned_edges） |
| **DEP-R11** | audio/navigation/localization 不能反向依赖 scene/renderer；profiler 不依赖任何业务模块（Profiler 对 Core/Math 等基座/L1 数据模块的引用不触禁；业务→Profiler 方向为显式允许边，逐条登记于 01 §3.1） | [AUTO] | include 图扫描（banned_edges） |
| **DEP-R12** | `include/` 下公共头文件禁止以任何方式引用 `src/` 下头文件（含 `../src/...` 相对路径引用，同模块契约头也不例外）；凡被公共头消费的契约/公共类型头必须物理落于 `include/`（实现细节头仍归 `src/`，且 src 侧经 `-Iinclude` 以 `模块/头名` 形式引用公共头） | [AUTO] | include 图扫描（include/ 全域 `#include` 落点解析检查） |

## 第 2 章 接口兼容规则（API）

| 编号 | 规则 | 归属 |
|---|---|---|
| **API-R01** | 公共接口参数/返回只允许：值类型、`Handle<T>`、`std::span`、`std::string_view`、引擎自有 POD | [AUTO+ARB] |
| **API-R02** | 实现类（Pimpl/`*Internal`）不得出现在公共头文件；公共头文件禁止 include 其他模块实现头 | [AUTO] |
| **API-R03** | 已发布接口签名冻结；演进仅允许：新增重载/新函数 → 标记废弃（≥2 个里程碑）→ 移除。破坏性变更需仲裁 ARB-D06 | [ARB] |
| **API-R04** | 公共接口禁止异常逃逸；异步接口必须有显式的成功/失败终态 | [AUTO](静态标注) + [ARB] |
| **API-R05** | 无依赖边的模块间通信仅限三条通道：数据拉取、事件总线、服务注入（01 §6） | [ARB] |
| **API-R06** | 一切跨模块共享的"长期存活对象"必须以代际句柄引用，禁止裸指针/引用缓存超过一帧（MEM-R03 例外清单除外） | [ARB] |

> **v1.4 修订注记（ARB-D06，工单包 ⑨，2026-11-28）——RenderView/多 View ABI 修订**（本注记为 ABI 修订权威登记，原 v1-frozen 表述保留于各归属文档并加 v1.4 注记）：
> - RenderView 单结构 → **RenderViewSet**（views 数组承载，与 UE FSceneViewFamily 同构）；类型唯一定义点不变（renderer_common_types.h）；
> - Camera API 由 MainCamera 唯一改为**激活相机集**（注册返回句柄；激活集由 App/Editor 维护）；
> - ExtractFrame 签名由 out-of-band Result 通道修订为 **Result\<RenderViewSet\>**（API-R04 显式成功/失败终态口径不变，out-of-band 通道废止、历史注记保留）。
> - 本修订经 ARB-D06 授权窗口一次性落定（API-R03 破坏性变更通道），不改变 API-R01~R06 任何规则正文。

## 第 3 章 内存规则（MEM）

| 编号 | 规则 | 归属 |
|---|---|---|
| **MEM-R01** | 所有堆分配必须经 Core 分配器并携带 MemTag（PerFrame / Asset / ECS / Renderer / Editor / Temp / String…），禁止直接调用 `malloc/free/new/delete` 于引擎代码（`std::vector` 等容器必须绑定引擎 allocator） | [AUTO] |
| **MEM-R02** | 帧内临时分配使用帧线性分配器（Frame Arena），每帧整体重置；Arena 分配的对象禁止跨帧持有 | [AUTO+ARB] |
| **MEM-R03** | 长期对象按模块使用独立 Arena/池；跨模块传递所有权必须显式（unique_ptr 或句柄），禁止共享裸所有权 | [ARB] |
| **MEM-R04** | 一切句柄（`Handle<T>`）携带代际计数；句柄使用点必须校验代际；销毁句柄指涉对象时代际递增 | [AUTO](模式检查) |
| **MEM-R05** | 游戏循环稳态（无加载、无场景切换）每帧 0 堆分配；超限必须优化或申请豁免（PERF 面板监控） | [AUTO](运行时打点) |
| **MEM-R06** | GPU 资源销毁必须经 RAHI 帧尾安全队列延迟执行；禁止在命令缓冲录制期间销毁其引用的资源 | [AUTO+ARB] |
| **MEM-R07** | 显存预算硬顶：桌面 4GB / 移动 1.5GB（详见 06），Asset LRU 必须在触顶前主动驱逐 | [AUTO](运行时监控) |
| **MEM-R08** | 禁止内存布局未定义的类型跨边界传递（序列化类型必须 trivially copyable 或走显式序列化器） | [ARB] |

> **v1.5 修订注记（MemTag 枚举 v1.1 → v1.2，ARB-D06，工单包 ⑪~⑲ 合并登记为同批一次性 ARB-D06 决议，2026-11-29，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md）**：
> - MemTag 枚举新增 9 值：`Animation / Input / Audio / UI / Network / Profiler / Navigation / Localization / Streaming`（追加于既有 11 值之后，11→20 值；`u8` 底层位段与宽度不变）；
> - **既有 11 值及其编号次序不变**；工单包 ⑥ 决议（BT-3，维持 11 值紧凑、拒绝扩展位预留）的紧凑结论保留，本次增补系经 ARB-D06 授权窗口以同批一次性决议落定（即 ⑥ 决议预留的「未来增 Tag 一律走 ARB-D06」通道之正当行使），v1.2 增补来源 = 工单包 ⑪~⑲（AN-3/IN-3/AU-4/UI-4/NW-2/PF-1/NV-2/LC-2/ST-2）；
> - UE LLM tag 按子系统独立注册口径沿用（FLLMTagDef/LLM_SCOPE 同构，v1.1 已采纳，本次仅扩展注册面）；
> - 权威定义点不变：Core 详设 §2.3（枚举版本递增记录续记 v1.2）。

## 第 4 章 线程规则（THR）

线程角色定义：**主线程 Game**（逻辑/系统更新）、**渲染线程 Render**（帧图执行/提交，M3 前允许与主线程合并）、**工作线程池**（Job System）、**IO 线程**（Asset 加载）、**物理线程**（Jolt 步进）。**v1.5 增补（详见 04 §2.1）**：模块自建线程三角色 AudioMixerThread / NetworkIOThread / ProfilerSamplerThread（创建权 = 模块自建，v1.5 登记白名单）。

| 编号 | 规则 | 归属 |
|---|---|---|
| **THR-R01** | 每个 API/类在头文件标注线程归属：`[Game] / [Render] / [Any] / [IO] / [Physics]`；跨线程调用未标注接口需走消息队列 | [AUTO](标注检查) |
| **THR-R02** | 结构变更（archetype 迁移/增删组件）仅主线程可变；组件值按 System 声明读写集可并行写（v2，详见 04 §2） | [AUTO+ARB] |
| **THR-R03** | 跨线程通信仅允许：Job 依赖、SPSC/MPSC 消息队列、双缓冲交换；禁止无界共享可变状态 | [AUTO+ARB] |
| **THR-R04** | IO 线程禁止触碰 ECS/Renderer；其产物（解码后的 Blob）经消息队列交主线程装配 | [ARB] |
| **THR-R05** | Renderer 读 ECS 通过帧提取（Frame Extract）产生的只读渲染数据，渲染线程禁止回写 ECS | [ARB] |
| **THR-R06** | 游戏系统不得自行 `std::thread`；并行只能通过 Job System 提交（避免线程失控与优先级混乱）。**v1.5 修订（ARB-D06，工单包 ⑪~⑲，2026-11-29）**：增补「模块自建线程白名单」三个登记目录（系 C-ARB-6 资源模块先例的**性质扩展**——登记主体为模块专属线程、白名单封闭逐条登记、不得泛化）：`src/audio/`（AU-ARB-1 路线①，AudioMixerThread 专用混音线程，设备回调驱动）、`src/network/`（NW-ARB-1 路线①，NetworkIOThread 专用收发线程，socket 收发/分片/心跳）、`src/profiler/`（PF-ARB-2 路线B，ProfilerSamplerThread 专属采样线程）；登记依据工单 AU-1①/NW-1①/PF-2B，Network 的登记已含 NW-1 决议（C-ARB-6 先例不外溢 Network 之疑点由 NW-1 决议覆盖）。白名单外自行建线程仍一律违规 | [AUTO](符号扫描) |
| **THR-R07** | 物理步进回调内禁止直接修改任意 ECS 状态；事件经队列在同步点投递 | [ARB] |
| **THR-R08** | 主循环内禁止无限等待：任何 `Wait` 必须有超时或依赖闭环证明（防死锁评审项）。关停调用保留模块内有界等待，由 Core 平台层独立 watchdog 监督 App 各关停步骤的 5 秒截止时间。到期由 watchdog 直接执行进程级终止 | [ARB] |
| **THR-R09** | 关停顺序固定：停止产帧 → 排空队列 → 撤销 Job → 销毁 GPU 资源 → 关设备 → 关窗口；模块不得偏离此序自毁。正常设备的 GPU 完成状态须经确认方可销毁，纯账本残留可告警后继续。已确认 DeviceLost 按短路路径处置 | [ARB] |

## 第 5 章 GPU 同步规则（GPU）

| 编号 | 规则 | 归属 |
|---|---|---|
| **GPU-R01** | 帧并发（in-flight）固定 N=2（可经仲裁调至 3）；CPU 永远不等待第 N 帧之前的 fence（除非显式 Flush 白名单） | [AUTO](运行时断言) |
| **GPU-R02** | 队列分族：Transfer 队列负责上传、Graphics 队列负责渲染、Compute 队列负责异步计算；跨队列同步只用 semaphore，同队列内只用 barrier | [ARB] |
| **GPU-R03** | 资源屏障由 FrameGraph 自动推导；手写 barrier 必须出现在 RAHI 的显式屏障 API 且带注释 | [AUTO+ARB] |
| **GPU-R04** | 每个提交的命令缓冲必须绑定 fence 并在完成回调中回收其帧池资源 | [AUTO](RAHI 内部断言) |
| **GPU-R05** | 上传必须经 RAHI UploadQueue 分块执行，单次上传块 ≤ 16MB（移动端友好），上传完成回调不得做重活 | [ARB] |
| **GPU-R06** | Swapchain 重建（resize/旋转）是全局事件，帧图必须支持在任意 Pass 边界处理重建。**v1.4 实施细则修订（ARB-D06，工单包 ⑧，2026-11-28）**：重建=全局事件不变；池化目标（RenderTargetPool 管辖）**不随 swapchain/Device 重建随建随毁**，重建期池化目标句柄经**代际失效语义**处理（对齐 MEM-R04）；非池化目标随建随毁口径不变（原 v1.0~v1.3 细则原文=「Swapchain 重建（resize/旋转）是全局事件，帧图必须支持在任意 Pass 边界处理重建（渲染目标随建随毁）」，保留于 §10 修订记录作历史记录）。**v1.6 重建执行点与失效语义修订（2026-11-29 架构收口修订批，用户直接授权，待 guardian 事后复核）**：① 重建**执行点 = 帧边界安全点**（Pass 边界检查点仅承担发现与推迟——发现后当前帧若可自洽则完成，否则本帧中止收口：未提交命令 Reset、已获取交换链图像作废、本帧同步状态废弃，fg_execute §4.1）；② 重建完成后**禁止沿用任何引用旧附件句柄的命令/旧 CompiledFrame/旧屏障表/旧池租借计划**（编译计划全量失效，fg_compile §4）；③ **兼容池项复用三条件 = 同一逻辑设备 + 设备仍有效 + GPU 完成条件满足（在飞 fence 确认零引用）**；④ **DeviceLost = 进入明确终止路径（App 优雅关停 → 重启装配），不做运行中完整设备热重建**，跨设备池化复用为零；⑤ 三类重建处置边界（同设备交换链重建/Surface 丢失/逻辑设备丢失更换）落定于 fg_execute §4.1 | [ARB] |

## 第 6 章 ECS 规则（ECS）

| 编号 | 规则 | 归属 |
|---|---|---|
| **ECS-R01** | 存储结构：Archetype + 稀疏集索引；chunk 大小 16KB（可调但改动须回归性能测试） | [AUTO](结构断言) |
| **ECS-R02** | 组件是纯数据 POD/值类型；**禁止组件内裸指针、`std::unique_ptr`、引用**；对外引用一律 `Handle<T>` | [AUTO] |
| **ECS-R03** | 实体是代际句柄；悬垂访问返回空且告警，禁止通过索引直访 | [AUTO](API 层面封死) |
| **ECS-R04** | 组件指针仅在本帧同步点内有效；结构变更（增删组件）经命令队列在同步点执行 | [AUTO+ARB] |
| **ECS-R05** | System 必须声明读写组件集（用于调度排序与未来并行）；读写冲突的 System 串行化。**v1.6 校验边界修订（2026-11-29 架构收口修订批，用户直接授权，待 guardian 事后复核）**：启动期校验**仅覆盖声明层**（引用组件 ID 已注册、单例漏纳入、闭包相交/串行组划分——仅凭 SystemDecl 可判定项）；**实际访问与声明的一致性不在启动期判定**（条件分支中的未声明访问启动时不可见），由**受限访问接口 + DEBUG 观测面**承接：并行执行前系统组件写访问必须经声明派生的 QueryView 访问面（越界写无接口入口，RELEASE 在违规访问发生前即不可达），DEBUG 下经 ObserveRwsetAccess 断言拦截；系统经受限接口外入口访问 World = 违规（world_facade 对系统上下文暴露受限 WorldView）——rwset_validator §2.6 为权威细则 | [AUTO](调度器校验) |
| **ECS-R06** | 组件类型全局注册，禁止局部静态重复注册；类型 ID 稳定（序列化依赖） | [AUTO] |

## 第 7 章 资源规则（ASSET）

| 编号 | 规则 | 归属 |
|---|---|---|
| **ASSET-R01** | 一切资源以 GUID 引用；禁止以路径/文件名跨模块引用资源 | [AUTO](扫描字符串字面量) |
| **ASSET-R02** | 加载 API 一律异步语义；同步加载仅限启动关键路径白名单（编译期登记） | [ARB] |
| **ASSET-R03** | 资源生命周期三态：临时（引用计数）/常驻（Pinned）/预加载（Warmup）；LRU 只驱逐临时态 | [AUTO](状态机检查) |
| **ASSET-R04** | 依赖加载必须拓扑排序，禁止循环依赖的资产引用 | [AUTO] |
| **ASSET-R05** | 热重载以资产为单位原子替换；持有旧句柄的使用方经句柄代际感知替换 | [ARB] |
| **ASSET-R06** | 主线程每帧等待 IO 完成的累计时间 ≤ 1ms（超限即回调改异步/分帧） | [AUTO](运行时打点) |

## 第 8 章 性能红线（PERF）

性能红线详见 [06 性能红线](06_performance_redlines.md)；宪法收录其硬红线子集（PERF-R01~R06），语义同源，此处不重复列值。**红线被突破时的流程**：构建标签警告 → 连续 3 个构建超线升级为构建失败 → 豁免须仲裁（ARB-D02）。

## 第 9 章 静态可校验 vs 人工仲裁的分界原则

- **[AUTO] 判据**：规则可以表达为"结构/符号/数值"层面的可判定条件（include 图、符号扫描、打点阈值、状态机检查）→ 交给校验 Agent。
- **[ARB] 判据**：规则需要理解意图、上下文或权衡（接口演进、豁免审批、线程交互正确性、结构变更时序）→ 人工评审；静态工具仅提供**辅助证据**（标注、启发式警告）。
- 机读清单中 `[AUTO]` 条目必须给出 `check_type`（include_graph / symbol_scan / runtime_metric / pattern）；`[ARB]` 条目只需 `evidence_hints`。

## 第 10 章 修订记录

| 版本 | 日期 | 变更 |
|---|---|---|
| v1.0 | 2026-11-27 | 首次颁布：DEP×9 / API×6 / MEM×8 / THR×9 / GPU×6 / ECS×6 / ASSET×6 条规则 |
| v1.1 | 2026-11-28 | THR-R02 修订（ARB-D06，人工决议 E-ARB-5⊃E-ARB-4）：主句「ECS World 状态仅主线程可变；其他线程只读快照」→「结构变更（archetype 迁移/增删组件）仅主线程可变；组件值按 System 声明读写集可并行写」（原句保留于此作历史记录，UE Mass FMassProcessor 读写集口径为对标依据）；同步修订 engine_rules.yaml 与 docs/04 §2.3。E-ARB-4（单例非 Game 线程只读访问）作为子集一并落定：GetSingletonRead [Any] 只读语义保留 |
| v1.2 | 2026-11-28 | DEP-R03 修订（ARB-D06，人工决议 APP-DEP-R03-1）：allowed_dirs 白名单增补 `src/app/platform_entry/`（原句保留于此作历史记录：平台适配只能出现在 Core 的平台子层与 RAHI 后端子层，其余模块禁止出现平台条件编译；仅增补此单目录，措辞限定不得泛化；UE 独立 Launch 模块 + 分平台编译单元为同构对标依据）。同步采纳方案 A 工程实践为强制写法约束：app 平台入口采用分平台编译单元（每平台一个 main_*.cpp，构建系统按平台选择性编译，源码内零平台宏）。方案 B（薄壳迁入 Core 平台子层）否决；EXEMPT 永续豁免路线不采纳。同步修订 engine_rules.yaml DEP-R03 allowed_dirs |
| v1.3 | 2026-11-28 | 9 模块 DAG 追加（animation/input/audio/ui/network/profiler/navigation/localization/streaming）+ DEP-R10/R11 新增（同源人工输入 2026-11-28，合并登记为一条修订，不拆分）：DEP-R10 登记 Network 禁直连 ecs/scene、网络到实体映射经上层 App/Scene 适配层转发、引擎不做内置网络快照/自动复制；DEP-R11 登记 audio/navigation/localization 禁反向依赖 scene/renderer、profiler 不依赖任何业务模块。同步修订 engine_rules.yaml（banned_edges 正式编号落定、dag_edges 业务→Profiler 13 条显式允许边）与 docs/01 §3.1/§3.2/§5.1 |
| v1.4 | 2026-11-28 | GPU-R06 实施细则修订 + RenderView/多 View ABI 修订（ARB-D06，人工决议=同源批次 2 叶子评审工单包 ⑧+⑨ 合并登记，2026-11-28，**不拆两行**；归档 docs/arbitration_records/LEAF-BATCH2-ARB6-10.md）。工单包 ⑧（RD-L-04+09，路线①，UE 池化口径支持）：GPU-R06 原细则「重建=全局事件、帧图任意 Pass 边界处理重建、渲染目标随建随毁」修订为——重建=全局事件不变，池化目标（RenderTargetPool 管辖）不随 swapchain/Device 重建随建随毁，池化目标句柄经代际失效语义处理（对齐 MEM-R04）；非池化目标随建随毁口径不变；连带 stats 显存记账口径变更（renderTargetBytes 按池化持有量记账）与 lifecycle Destroy 序重排（池化目标释放序列置于 swapchain 销毁之后）。工单包 ⑨（RD-L-12+RD-L-21-camera，路线①，UE FSceneViewFamily 同构）：RenderView 单结构→RenderViewSet（views 数组承载）、Camera API 由 MainCamera 唯一改为激活相机集（注册返回句柄、激活集由 App/Editor 维护）、ExtractFrame 签名由 out-of-band Result 通道修订为 Result\<RenderViewSet\>（原 v1-frozen 表述保留于 §2 注记及各归属文档加 v1.4 注记）。同步修订 engine_rules.yaml（GPU-R06 evidence_hints、abi_pending_freeze 三项挂起清账注记「v1.4 已修订（多 View 化）」）与 renderer 各叶详设 |
| v1.5 | 2026-11-29 | 合并登记工单包 ⑪~⑲（ARB-D06 同批一次性决议，2026-11-29，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md）：① MemTag 枚举 v1.1→v1.2 九 Tag 增补（Animation/Input/Audio/UI/Network/Profiler/Navigation/Localization/Streaming，11→20 值，u8 位段不变；工单 AN-3/IN-3/AU-4/UI-4/NW-2/PF-1/NV-2/LC-2/ST-2；⑥ 决议「维持 11 值紧凑」结论保留，UE LLM tag 独立注册口径沿用）；② THR-R06 allowed_dirs 三增补（src/audio/ AU-ARB-1 路线①专用混音线程、src/network/ NW-ARB-1 路线①专用收发线程、src/profiler/ PF-ARB-2 路线B专属采样线程；模块自建线程白名单性质 = C-ARB-6 资源模块先例扩展，C-ARB-6 先例不外溢 Network 的登记已含 NW-1 决议）；③ 04 §2.1 三线程角色增补（AudioMixerThread/NetworkIOThread/ProfilerSamplerThread，创建权=模块自建 v1.5 登记白名单，关停序归 lifecycle 模块关停段联动）；④ Core 详设 §1.2 线程创建权封闭面修订（扩展为 ARB-D06 登记白名单：资源模块 C-ARB-6 + Audio 混音 + Network 收发 + Profiler 采样，工单 AU-1①/NW-1①/PF-2B）。同步修订 engine_rules.yaml（mem_tag_enum v1.2 九值、THR-R06 allowed_dirs 三行） |
| v1.6 | 2026-11-29 | 架构收口修订批（用户直接授权修订批，**待 guardian 事后复核**——不属 ARB-D06 通道既有批处理，生效口径以本行登记为准）：① **GPU-R06 重建执行点与失效语义细化**：重建执行点=帧边界安全点（Pass 边界仅发现与推迟）、录制中止收口语义（未提交命令 Reset/已获取图像作废/同步状态废弃，fg_execute §4.1）、重建后禁止沿用旧附件命令与旧编译计划（fg_compile §4 全量失效边界）、兼容池项复用三条件（同设备+设备有效+GPU 完成零在飞）、DeviceLost=终止路径不做运行中热重建；既有 v1.4 池化细则不取代、叠加生效。② **ECS-R05 校验边界修订**：启动期校验范围收窄至声明层可判定项（取代 rwset_validator 既有"任意漏声明均在启动时捕获"表述与 M2 验收项同措辞——原因：条件分支中的未声明访问仅凭 SystemDecl 不可判定，原表述不可兑现）；访问级一致性由受限访问接口（声明派生 QueryView）+ DEBUG ObserveRwsetAccess 断言 + RELEASE 接口封闭承接（rwset_validator §2.6 权威细则）。③ 跨模块 GPU 关停统一时序（renderer/lifecycle §4.5 权威节）与 App 四段关停状态机 + 进程级终止兜底 ProcessTerminate(3)（App §4.5、THR-R09 v1.6 注记）登记。同步修订 engine_rules.yaml（GPU-R06/ECS-R05 evidence_hints、THR-R09 v1.6 注记、build_profiles 新增） |
| v1.7 | 2026-11-29 | ARB-D06 同批裁决 1A / 2B / 3A / 4A。THR-R08 登记 Core 平台独立关停 watchdog，THR-R09 明确正常设备销毁前的 GPU 完成证明。Profiler 裁剪及导出完成条件见 09 裁决记录。 |
| v1.8 | 2026-12-01 | DEP-R12 新增（人工直接指令，工程目录分层规则）：`include/` 公共头禁止引用 `src/` 下任何头文件（含同模块契约头）；被公共头消费的契约头必须物理落于 `include/`。同步修复既有违规两处：`rahi_abi.h` 由 `src/rahi/` 迁至 `include/rahi/`（src/rahi 14 处 include 改为 `rahi/rahi_abi.h`）、`ecs_public_types.h` 由 `src/ecs/` 迁至 `include/ecs/`（src/ecs 9 处 include 改为 `ecs/ecs_public_types.h`）；`docs/rahi/split_L1.md` §2 契约头归属路径同步。guardian 批次 2 意见记档「ecs_public_types.h/scene_errors.h 模块级头物理位置口径」由此落定。同步修订 engine_rules.yaml（symbol_bans 增 DEP-R12 条目） |
