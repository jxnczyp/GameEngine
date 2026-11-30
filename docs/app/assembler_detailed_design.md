# APP-3 装配器（assembler）详细设计

> 文档版本：v1.1（2026-11-29 架构收口修订批：§1.1/§4.1/§4.3/§4.5/§5/§6/§8/§9——关停四段状态机与进程级终止兜底、装配序模块 Init 位落定、跨模块 GPU 关停统一时序引用；**用户直接授权修订批，待 guardian 事后复核**）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成；2026-11-29 架构收口修订批经用户直接授权落笔，guardian 事后制衡复核
> 父详设：[../app_module_detailed_design.md](../app_module_detailed_design.md) v1.1（R3 通过）——承接其 §2 装配流程全部（阶段 0~5 + 关停序）、§2 IGameModule/EngineMain、§3 所有权规则、§4 退出链/错误码归因、§5 失败路径表全部行、§6 性能风险点第一条、§8 测试点"装配/关停/插件"三类
> 拆分文档：[app/split_L1.md](app/split_L1.md) v1.1（split-reviewed）——依据 §2 依赖链图 + §3 "APP-3 装配器"叶子明细；装配序与关停逆序**共享同一份阶段依赖矩阵（编译期常量表），不切分**（R-AP-1 教训）
> 行数预算：**~430 行业务 C++**（split_L1 §3 口径：装配序编排 ~180 + 关停逆序/超时 ~120 + 失败分流 ~80 + IGameModule 注册表与 ABI 静态校验 ~50）；App 内最大子块，仍低于 500 行红线
> 契约头归属：**`engine_main.h` = EngineMain 入口契约全文唯一定义点**（APP-1 仅调用，split_L1 v1.1 补正记录第 2 条）；**`game_module_abi.h` = IGameModule ABI 面 + static_assert 编译期校验 + 静态注册表登记面**（AP-ARB-1：静态注册为当前默认，无动态库加载器）；模块级 `app_runtime_state.h` 由本叶**装配期填充**并单向移交 APP-4

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 初稿 | 待评审 | split_L1 v1.1 通过后由 module-designer 生成；提交 guardian 评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责
执行 **v1-frozen 装配顺序（阶段 0~5 + 预关停段 P，v1.1）**、按 DAG 注入服务、执行**严格逆序关停**（四段关停状态机：停止接收新工作 → 发出取消 → 等待退出确认 → 释放资源；每段 5s 有界等待，**超时未确认退出不走"跳过继续析构"，转进程级终止兜底**——2026-11-29 收口修订，取代 v1.0"每阶段 5s 超时跳过 + 继续逆序"表述，见 §4.3/§4.5）、产出退出码 `ExitCode ∈ {0,1,3}`（P2-2 收窄口径）；持有 EngineMain 入口契约与 IGameModule 静态注册表。App 全部价值（装配顺序与生命周期正确性）的核心承载叶。

### 1.2 明确不做什么（边界裁剪）
- 不做每帧任何动作（主循环归 APP-4；本叶在 `RunMainLoop` 返回后仅接收运行态关停结果）；
- 不做平台事件处理与生命周期消费（APP-4；本叶仅接收 APP-4 置位的关停请求结果——传输机制闭环见 §4）；
- 不做配置解析（APP-2；本叶仅消费冻结 EngineConfig）；
- **RAHI CreateDevice/DestroyDevice 由 Renderer 在其 Init/关停段内部调用**，本叶只编排模块级 Init/Shutdown（P1-2 边界定性——02 §4 "App 不直接调用 RAHI 细节 API"禁令内的设备 API 本叶零调用）；
- 不编排业务时序（装配只做服务注入，不调用 Scene→Physics 通道等业务方法串联）；
- 不做崩溃后自恢复（CrashReporter 归 Core，Fatal 路径不经本叶——P2-2）；
- 不做多引擎实例（进程级唯一假设）。

### 1.3 依赖上下（对照权威边集 split_L1 §2）
- **层内出边（全部单向）**：APP-3→APP-2（消费 EngineConfig，唯一定义点在 APP-2 契约头 `engine_config.h`，仅消费）；APP-3→APP-4（**单向移交边**：经模块级契约头 `app_runtime_state.h` 装配期填充移交，**不 include APP-4 叶子私有头**，调 APP-4 公共入口声明见 §2/§9 APP3-T4）；
- **模块级**：全部下层模块公共接口（DAG 合法边：Editor, Renderer, Physics, Scene, Asset, ECS, RAHI, Core, Math——RAHI 仅允许触碰与装配编排相关的公共面，不含设备/命令面）；
- **禁止调用清单**：RAHI 细节 API（CreateDevice/DestroyDevice 及一切设备/命令面）；`PlatformWindow.GetNativeHandle`；下游模块 internal 符号（§8 合规扫描：internal 符号引用应为零）；模块间私传指针（一切经装配注入与公共接口，父详设 §1.2）；业务方法串联（仅注入不编排）；配置解析（APP-2）。

---

## 2. 对外公开 API 契约

> 线程标注：装配/关停 [Game]（主线程）；IGameModule 全部方法 [Game]——THR-R01。ABI 档位：**装配流程顺序 v1-frozen**（模块间契约依赖此序）+ `EngineMain` 签名 v1-frozen + IGameModule v1-frozen（插件 ABI 面）；内部编排函数 internal 不冻结。

```
=== 契约头 engine_main.h（EngineMain 全文唯一定义点；APP-1 唯一调用）===
fn EngineMain(EngineConfig) -> ExitCode     // [Game]；阻塞至装配→主循环→逆序关停全程结束；
                                            // 返回值 ∈ {0=正常, 1=用户退出, 3=初始化/装配失败}（P2-2 收窄）

=== 契约头 game_module_abi.h（IGameModule ABI 面；游戏插件实现方 include）===
type IGameModule {                          // v1-frozen（插件 ABI 面；全部方法 [Game]——THR-R01）
  fn RegisterComponents() -> Result<void>   // 阶段 2 调用（仅声明登记）
  fn RegisterSystems() -> Result<void>      // 阶段 2 调用（系统化逻辑走 RegisterSystems 受调度器
                                            //  读写集管理；OnUpdate 仅承载非系统杂项，不重复驱动——P2-6）
  fn OnUpdate(const FrameTime&) -> void     // 每帧 [Game]（RunSystems 之后）；由 APP-4 经运行态调用
  fn OnShutdown() -> void                   // 关停逆序第一段调用
}
static_assert 面：IGameModule 布局/签名/调用约定编译期校验（ABI 面校验归本契约头，AP-ARB-1）
fn RegisterGameModule(fn() -> IGameModule*)   // 静态注册表登记面（静态注册 = 当前默认，
                                            // 无动态库加载器子块——AP-ARB-1）

=== 内部面（internal，不冻结）===
fn RunAssemblyPhases(const EngineConfig&) -> Result<AssemblyContext>
  // 阶段 0~5 顺序编排；阶段依赖矩阵编译期常量表 + 启动断言（父详设 §6 性能风险点第一条）
fn ExecuteShutdownSequence(exitSource) -> ExitCode
  // 预关停段 P + 严格逆序关停（四段状态机：停止接收新工作→发出取消→等待退出确认→
  // 释放资源，§4.5）+ 每段 5s 有界等待；任一段未确认完成 → 进程级终止兜底（§4.5，
  // 不跳过继续析构）+ ExitCode 映射
错误码归因：App 段 0x000A 预留（首版无自有错误码）；内部 Result 复用 Core 通用段 0x0001（P2-8）
```

- **服务注入约束**（只注入不编排）：只经各模块公共接口注入（API-R05 通道③口径）；注入的接口引用有效期至该模块 Shutdown，消费方禁止缓存其内部指针（API-R01/R06 口径，与 EditorContext 同规）；禁止注入裸内部指针/模块 internal 对象。

## 3. 数据模型（所有权、生命周期、指针/引用约束）

- 自有状态：AssemblyContext（模块句柄集合，装配产物，关停逆序依赖此序）、IGameModule 注册表（静态存储期，进程级唯一）、ExitCode 产出值；
- **运行态句柄集合（模块级 `app_runtime_state.h`）**：本叶装配期**填充**（模块句柄 + APP-4 消费的配置面快照如 watchdogTimeouts——APP-4 无 APP-3→APP-2 直读权，配置面经运行态移交）→ `RunMainLoop` 调用时**单向移交** APP-4 → 之后**装配态冻结只读**（本叶运行期不再写句柄字段；唯一例外 = 关停请求单元的**读侧**，写入语义划分见 §4/§9 APP3-T1）；
- **所有权**：模块生命周期归 App（创建者/销毁者唯一）；模块间互相不持有销毁责任；
- **禁止持有**：模块 internal 对象、PlatformWindow 原生句柄（授权名单外）、跨阶段缓存装配期临时对象（FrameArena 语义——阶段间传递仅限 AssemblyContext 句柄，见 §9 APP3-T3）。

## 4. 关键流程时序（初始化 / 更新 / 异步 / 销毁）

### 4.1 装配序（v1-frozen 顺序骨架不变；模块 Init 精确阶段位 = v1.1 收口修订补齐——原"阶段 3/4"未覆盖 9 新模块与 Profiler 位序，2026-11-29 落定）

```
阶段 0  Core::Init（分配器/Job/事件总线/日志）            ——失败无降级段
阶段 0.5 Profiler::Init（PROF_GUARDED 守卫面；Core::Init 之后、各业务模块 Init 之前——
        RegisterZone 前置依赖，PF-ARB-4 口径落定；裁剪构建整体不在产物，零符号）
阶段 1  Math（无动作，编译期就绪）→ ECS::Init
阶段 2  游戏插件注册：IGameModule.RegisterComponents + RegisterSystems（仅声明登记；
        读写集完整性校验统一于全部组件注册完成后（阶段 3 后、主循环进入前）执行，
        失败=启动中止——R-AP-3：系统读写集引用引擎组件 ID，组件阶段 3 才注册）
        【引擎模块的组件注册不在此处——发生在各模块 Init 内部（阶段 3），P1-1 统一】
阶段 3  Asset::Init → Renderer::Init（内含 RAHI CreateDevice——P1-2；Asset 先于 Renderer
        就绪以满足材质变体表与上传路径前提，P1-3）→ Physics::Init → Scene::Init
阶段 3.5 服务注入模块装配段（静态边与服务注入并存，见 §4.1.1）：Audio::Init（Core/Asset
        之后、Editor 之前——AU-ARB-2 装配点口径落定）→ Network::Init（App→Network 静态
        依赖边直调，NW-ARB-9）→ Input::Init → StreamingSys 注入 + Init（晚于 Asset::Init，
        DAG 边向；构造者=Streaming ST-2 叶，交付形态=抽象接口指针，G-ARB-20261128-1 方案 B）
        → Localization Init + DeliverService 注入（LC-6 承载）→ Navigation Init +
        CreateServiceObject 注入（NV-7 承载）→ Animation::Init（编排面，Update 驱动见
        APP-4 §4.2 驱动归属表）→ UI::Init（ECS 系统驱动型，无独立每帧入口）
阶段 4  Editor::Init（editorEnabled 且编辑器构建（GE_WITH_EDITOR，§4.1.2）时；失败→
        禁用编辑器继续运行——软降级）
阶段 5  IGameModule 注册回调就绪 → 读写集校验 → 填充 app_runtime_state.h 运行态句柄集合
        → 单向移交 APP-4 → 调 APP-4 RunMainLoop（阻塞至退出条件达成）
```

**主循环委托**：本叶在阶段 5 调 APP-4 公共入口（`RunMainLoop(const AppRuntimeState&)`，声明归属见 §9 APP3-T4），**本叶运行期零参与帧循环**（装配态冻结）。逐帧驱动归属（各模块 Update 的帧阶段落位）= APP-4 §4.2 帧驱动归属表（v1.1）。

#### 4.1.1 服务注入模块的装配契约（Streaming/Localization/Navigation 等，v1.1 落定）

| 契约面 | 落定 |
|---|---|
| 具体服务构造者 | 模块自身（Streaming=ST-2 服务外壳叶；Localization=LC-6；Navigation=NV-7）——Init 成功进入服务态后构造服务接口对象并交付，App/装配层不构造模块内部对象 |
| 注入发生阶段 | 该模块 Init 成功后即时交付（阶段 3.5 内逐模块完成）；注入态冻结，零热插拔（LC-6/NV-7/ST-2 三叶口径一致） |
| 公共接口头归属 | `streaming_contract.h`（ST-1 契约面）/ `loc_contract.h`（LC-1 LocSys）/ `nav_contract.h`（NV-1 INavService）——App 仅 include 接口头，不依赖实现模块内部头（API-R05 通道③；模块级依赖边维持未登记终态：ST-1=A/NV-1=A/LC-ARB-1=A） |
| App 从哪里得到接口 | 阶段 3.5 注入槽（AssemblyContext 内按服务名登记的抽象接口指针；运行态移交 APP-4 消费） |
| 失败如何处理 | 模块不自裁（三叶统一口径）：Init 失败 → Result 上报，App 裁量——非关键服务（Streaming/Navigation）= 该服务禁用、帧循环继续（主循环对空注入槽跳过对应驱动步，APP-4 §4.2）；是否降级退出由 EngineConfig 关键性标记裁量 |
| 组装与链接 | App 构建目标链接各模块静态库并执行装配序（静态注册默认，AP-ARB-1）；模块实现目标的链接清单归 App 装配目标（CMake 顶层 target），模块自身不感知装配方 |

#### 4.1.2 编辑器构建裁剪（v1.1 落定，详见 editor_module_detailed_design.md §10）

裁剪开关 = **构建系统目标选项 `GE_WITH_EDITOR`（构建期常量，非 EngineConfig 运行时字段）**。裁剪构建（GE_WITH_EDITOR=OFF）：App 不链接 editor 目标、阶段 4 条目从阶段依赖矩阵编译期条件化剔除（App 对 Editor 符号零引用）、`banned_edges`/`dag_edges` 校验按无 Editor 边集执行（engine_rules.yaml `build_profiles` 口径）。运行时隐藏（编辑器构建内不可见）= EditorSetVisible(false) 裁剪态，仅控制可见性与帧内工作，与构建裁剪正交（三配置口径见 editor 详设 §10）。

### 4.2 关停传输机制接收侧（与 APP-4 §4 方案 A 闭环）

```
APP-4 帧边界置位关停请求单元（app_runtime_state.h 内 shutdownRequest：{requested; source; fatal}，
  运行期唯一写者=APP-4）→ RunMainLoop 返回 → 本叶 acquire 读取该单元 →
  ExecuteShutdownSequence(exitSource) → ExitCode 映射：
  {requested=false 或 source=Normal → 0}；{source=EditorRequestExit/WindowCloseRequested/
  PluginRequestExit → 1}；{fatal=true（watchdog 超时）→ 3}
```

### 4.3 关停逆序（v1.1：预关停段 P + 严格逆序段，THR-R09——R-AP-1 修正）

```
阶段 P  预关停段（v1.1 新增，位于 Physics 段之后、Renderer 段之前；跨模块统一时序权威 =
        renderer/lifecycle §4.5「跨模块 GPU 关停统一时序」，本叶仅触发）：
        Asset.PreShutdownQuiesce（停止新增加载/上传请求 → 收口在途管线任务与回调 →
        全量 Unload 编排 → evictor 退役 Asset 自有 GPU 资产——设备有效窗口内，经帧尾安全
        队列）→ Renderer 确认停产帧已生效（产帧停止于退出帧边界，无需新调用）
游戏插件 OnShutdown → Editor::Shutdown → Scene → Physics → 【阶段 P 预关停段】→
  Renderer（段内完成：对 Asset 管辖句柄的残余引用 Release/Unload 归还 + 退役自有 GPU
  资源 → RAHI FlushIdle（第一轮，排空帧尾安全队列——含预关停段 Asset GPU 退役项）→
  swapchain 销毁 → 池化目标释放 → FlushIdle（第二轮）→ RAHI 句柄统计归零校验 →
  DestroyDevice）→ Asset（此时仅 CPU 侧残余释放、IO 线程关闭与统计复核——设备销毁后
  合法，不触发 GPU 销毁路径）→ ECS → Core::Shutdown → 平台壳退出（ExitCode 交 APP-1 透传）
每段按四段状态机执行（§4.5）：停止接收新工作 → 发出取消 → 等待退出确认（有界 5s）→
  释放资源；任一段在预算内未确认完成 → **进程级终止兜底**（记 Fatal 日志 → 调用 Core
  platform 叶 ProcessTerminate(3) 终止进程，不再继续逆序、不再析构任何后续模块——
  取代 v1.0"超时跳过 + 继续逆序"表述，P2-4 仅允许已确认 GPU 完成且余项为纯账本残留时继续）
```

**v1.5 关停联动注记（2026-11-29，04 §2.1 v1.5）**：AudioMixer/NetworkIO/ProfilerSampler 三模块自建线程的停止/排空/join **编入各自模块关停段**（线程归属方自查，宪法 v1.5 Core 线程创建权白名单联动），App 关停全序按 **THR-R09 依次触发各模块关停段**；本叶逆序编排仅模块级触发与每段 5s 有界等待，不感知、不承担各模块段内线程停止/排空/join 的内部动作（边界不变）；**各段是否确认完成以模块关停段的退出确认为准（join 成功/收口原语成功返回），Fatal 日志与取消标志、Dropped 状态均不构成退出证明（§4.5）**。

**顺序权威实现**：装配序与关停逆序共享**同一份阶段依赖矩阵（编译期常量表）**——关停序由矩阵逆序推导，杜绝双维护与顺序漂移（R-AP-1 教训；矩阵表达形式候选见 §9 APP3-T2）。启动断言校验阶段依赖矩阵完整性（每阶段依赖的上游阶段号均小于自身）。

**异步路径**：热重载触发链无 App 参与（Core Watch → Asset → Editor，零代码——父详设 §4）；EditorPlayModeChanged 消费在 APP-4（本叶仅保证调度集双集合在阶段 2 注册完毕）。

### 4.5 关停状态机、线程所有权与超时处置（v1.1 新增，2026-11-29 收口修订）

**四段关停状态机（每段统一口径，逐段确认后推进）**：

| 段 | 状态 | 完成信号（唯一有效证明） |
|---|---|---|
| ① | 停止接收新工作 | 模块公共面进入拒收态（新提交 → 具名拒绝），此后无新任务/连接/上传进入 |
| ② | 发出取消 | 取消原语返回（在途任务标记 Cancelled、会话级联断开等）——**不构成线程退出证明** |
| ③ | 等待退出确认 | **join 成功返回 / 段内收口原语成功返回**（对线程：线程函数已返回并 join；对异步管线：收口 API Ok 且无在飞计数） |
| ④ | 释放资源 | 段内释放序列执行完毕（队列/池/设备句柄），残留自检可执行（Error 级告警不回退） |

**所有权与归属**（谁持有什么、超时后由谁处置）：

- 线程持有者 = 创建模块（AudioMixerThread→Audio/AU-6；NetworkIOThread→Network/NW-4；ProfilerSamplerThread→Profiler/PF-E；Job worker→Core/jobs；IO 线程→Asset/AS-3；物理线程→Physics）；队列与回调缓冲 = 线程持有者模块；GPU 设备 = RAHI（由 Renderer 关停段编排销毁）；
- App（APP-3）持有模块级触发权与每个关停步骤的 5 秒预算。Core 平台层持有独立的关停 watchdog。
- **APP3-T5（2B）**：APP-3 在首次可能阻塞的关停调用前启动 watchdog，覆盖正常退出及初始化失败回滚中的关停调用。启动失败立即走 `ProcessTerminate(3)`。每个步骤调用前发布新代号及单调时钟绝对截止时间，步骤成功返回且完成校验后确认同一代号。步骤内等待共享该截止时间，重试不续期。最后一个关停步骤成功后停用并有界 join watchdog，确认完成后才返回 ExitCode。
- **超时处置归属**：模块可在失败返回时由 APP-3 立即终止。步骤迟迟不返回时，watchdog 独立执行终止。完成确认与超时认领须原子仲裁。到期后的迟到确认不得推进下一步，上一代的定时唤醒不得终止新步骤。平台层原语及状态所有权见 Core platform §2。

**进程级终止路径（项目唯一定义，2026-11-29 登记）**：

- 唯一入口 = Core platform 叶原语 `ProcessTerminate(exitCode)`。合法调用方为 APP-3 ExecuteShutdownSequence（启动或停用监督失败、关停失败或超时）、Core::Shutdown（jobs 第二段 join 失败）及 Core 平台关停 watchdog（步骤到期）。
- 语义：尝试非阻塞 Fatal 诊断后立即终止进程（**退出码 3**）。后续析构、信号处理器解绑和队列排空均跳过，线程、内存与 OS 句柄交 OS 回收。
- 与既有路径的关系：区别于 Fatal 崩溃（Core CrashReporter → abort，无 ExitCode 产出）与优雅关停（ExitCode ∈ {0,1}）——进程级终止是"优雅关停中途失败"的收尾，有确定退出码；watchdog 超时触发的 fatal 关停请求仍先走优雅关停，优雅关停本身失败才落终止路径。

**三路径推演（验收口径）**：

| 路径 | 时序 | 依赖何时可销毁 |
|---|---|---|
| 正常关停 | 各段 ①→④ 全确认（<5s/段）→ 逆序走完全程 → ExitCode ∈ {0,1} | 每段 ④ 确认后其依赖（线程/队列/设备）即可销毁：段 ③ 确认 = 线程最后一次访问已结束 |
| 任务响应取消 | 段 ① 拒收 → 段 ② 取消生效 → 任务在取消点返回 → 段 ③ join 确认 → 段 ④ 释放 → 继续逆序 | 同上；取消生效不提前触发释放（④ 仅在 ③ 确认后） |
| 任务始终不响应取消 | 段 ①② 正常 → 段 ③ 5s 超时（join 未返回 = 最后一次访问未证明结束，该线程持有的队列/回调/分配不可安全释放）→ **不进入段 ④、不跳过继续析构** → APP-3 记 Fatal 日志 → ProcessTerminate(3) | 被卡线程持有的资源**永不销毁**（进程终止交 OS）；后续全部模块段不再执行 |
| 同步关停调用不返回 | watchdog 检测到当前步骤的 5 秒截止时间已到 → 直接执行 `ProcessTerminate(3)` | 后续关停调用与析构均跳过 |

> 被取代条款登记（生效口径 v1.1，2026-11-29）：① APP-3 §4.3 v1.0"每阶段 5s 超时 → 跳过 + 继续逆序"；② APP3-T5 候选 A（超时仅记日志、ExitCode 照常映射 0/1）——原因：跳过继续析构无法证明被卡线程最后一次访问已结束，续行析构与被卡线程构成数据竞态，detach/取消标志/Dropped 状态/Fatal 日志均非退出证明；生效口径 = §4.5 进程级终止兜底（ExitCode=3）。P2-4 按 Renderer §4.5 的 3A 生效。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 阶段 0~2 失败（Core/ECS/注册校验） | ExitCode=3 + Fatal 日志，进程退出 | **唯一无降级段**（基础设施不可用） |
| 阶段 3 失败（RAHI 不支持等） | Result NotSupported → 保守管线重试 → 仍失败 ExitCode=3 | C7 降级路径 |
| 阶段 4 失败（Editor::Init） | 编辑器禁用，游戏照常运行（DED 裁剪路径验证点）；运行态句柄集合中 Editor 段标记空 | 软降级 |
| 游戏插件缺失（静态注册表空项） | 开发期 ExitCode=3 ／发布期退出 + 错误屏 | 分构建档位 |
| IGameModule 回调失败（Register* 返回失败） | 阶段 2 即中止 → ExitCode=3（读写集校验失败同路——R-AP-3） | 无 |
| 关停步骤超时或失败 | 模块失败返回由 APP-3 终止，同步调用未返回由独立 watchdog 终止（§4.5） | GPU 完成未知走进程终止。已确认 GPU 完成且仅有账本残留时按 Renderer §4.5 告警并销毁设备 |
| watchdog 超时 | Fatal 日志 + 经运行态关停请求单元置位（fatal=true）→ 优雅关停 ExitCode=3（触发侧 APP-4） | 不经崩溃报告路径（P2-2） |
| Fatal 崩溃 | **不经本叶**（Core CrashReporter → abort，无 ExitCode 产出） | 文档化 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 装配总耗时（阶段 0~5） | **≤800ms**（口径 P2-3：上游模块预算和 RAHI<300+Renderer<200+Asset<50+Physics<100+ECS<10+Scene<10+Editor<100 ≈ 770ms + 余量；不含 Core 预算与 shader/资产预热） | 本叶自身编排开销 ≤15ms（阶段间仅调用与注入，O(阶段数)） |
| 关停逆序总耗时 | 上界 = Σ(各段 5s 等待)（仅超时路径；正常路径由各模块 Shutdown 预算决定） | 超时段触发进程级终止兜底，保证进程必然退出（v1.1：以终止代替跳过续析构） |
| 复杂度 | 装配 O(阶段数)、关停 O(阶段数) | 矩阵断言 O(阶段数²) 编译期/启动一次性 |
| 内存 | 装配期临时 ≤1MB（Tag=Temp，P2-5 / MEM-R01） | AssemblyContext 句柄集合常驻 ≤数 KB |

**热点**：无稳态热点（装配/关停一次性路径）。**性能风险点**：装配顺序错误类错误（阶段依赖倒置）→ 编译期常量表 + 启动断言（internal）。
**压测验收**：冷启动 ≤1s（M7 验收联动）；优雅关停 1000 次全部 ExitCode ∈ {0,1} 且无残留进程；每阶段失败注入各 1 例；关停超时注入（人为阻塞某模块 Shutdown）→ 进程级终止路径 ExitCode=3 且无后续析构（§4.5 三路径注入用例）。

## 7. 序列化/持久化规则

无（App 无持久化格式，父详设 §7）；EngineConfig 为输入（唯一定义点 APP-2 `engine_config.h`，本叶仅消费冻结副本——**禁止修改任何字段**）；装配顺序/服务注入关系不持久化（编译期常量表为唯一权威）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 装配 | 阶段顺序矩阵断言（0~5 全序）；每阶段失败注入各 1 例（阶段 0~2 无降级 / 阶段 3 C7 / 阶段 4 软降级）；Editor 裁剪态（editorEnabled=false）全链通过；读写集校验失败 → ExitCode=3 |
| 关停 | 验证逆序、初始化回滚及四段确认。子进程注入同步关停卡死（含 Core 关停与日志锁占用），检查退出码 3 及零后续析构。验证到期与完成并发、旧代号唤醒、正常停用及 join。按 Renderer §4.5 注入 GPU 完成未知和纯账本残留，核对销毁行为。1000 次冷启关停无泄漏 |
| 退出码 | ExitCode 映射表全路径（0/1/3 四来源）；**关停超时发生后 ExitCode=3 断言（进程级终止路径，§4.5——取代 APP3-T5 候选 A 映射）** |
| 插件 | IGameModule ABI 面编译期校验（static_assert 命中用例：布局/签名不符应编译失败）；静态注册表空项 → 开发/发布双档位行为；缺失回调默认行为（OnUpdate 空实现） |
| 运行态移交 | app_runtime_state.h 填充→移交→冻结断言（移交后本叶写句柄字段 = 断言失败）；APP-4 消费面快照完整性（watchdogTimeouts 等） |
| 合规 | App 编译单元无 RAHI 细节符号（CreateDevice/DestroyDevice 零引用）；GetNativeHandle 授权名单核对；模块间私传指针扫描（internal 符号引用应为零）；engine_main.h / game_module_abi.h 唯一定义点扫描 |

## 9. 待权衡候选方案清单

| # | 决策点 | 候选方案 | 说明 |
|---|---|---|---|
| APP3-T1 | **运行态关停请求单元的写入语义划分**：app_runtime_state.h 内 shutdownRequest 字段运行期由 APP-4 独占写、本叶只读，与"APP-3 填充、APP-4 只读消费"的 split 口径存在字段级细化 | A=同头分单元写语义（当前落定：句柄集合=APP-3 写/APP-4 读，关停请求单元=APP-4 写/APP-3 读，头注释固化）／B=关停请求独立小契约头 | A 维持契约头三件套口径；与 APP-4 §4 方案 A 闭环一致；**提交 guardian 评审确认（不单独立工单，随本叶评审收口）** |
| APP3-T2 | 阶段依赖矩阵表达形式 | A=编译期常量表唯一真源，装配序正向推导+关停序逆序推导（当前落定）／B=两份显式序列 + 运行期互逆断言 | B 有双维护漂移风险（R-AP-1 教训）；A 为默认，评审确认后冻结 |
| APP3-T3 | 阶段间装配上下文载体 | A=AssemblyContext 单一结构传递（当前默认）／B=FrameArena 会话对象逐阶段传递 | B 引入跨阶段临时对象生命周期风险（父详设 §3 禁跨阶段缓存）；倾向 A |
| APP3-T4 | APP-4 公共入口 `RunMainLoop` 声明归属 | A=并入模块级 `app_runtime_state.h`（维持契约头三件套口径）／B=新增第四个模块级契约头 `app_mainloop.h` | 与 APP-4 §9 APP4-T1 同点联动；本叶倾向 A；**提交 guardian 裁决（与 APP-4 侧同票合并为一张权衡工单）** |
| APP3-T5 | 关停超时跳过后 ExitCode 归属 | A=按退出来源照常映射（0/1，超时仅记 Fatal 日志）／B=任一阶段超时强制 3 | **已被 2026-11-29 收口修订取代（§4.5）：不再"跳过继续析构"——任一段等待超时（未确认退出）→ 进程级终止兜底，ExitCode=3（语义等同候选 B，但处置从"映射退出码后继续逆序"改为"立即终止进程，不做后续析构"）。取代原因：候选 A 的续行析构无法证明被卡线程最后一次访问已结束；本行保留作历史记录** |
