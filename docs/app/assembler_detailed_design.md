# APP-3 装配器（assembler）详细设计

> 文档版本：v1.0（2026-11-28）　评审状态：**待 engine-architecture-guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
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
执行 **v1-frozen 装配顺序（阶段 0~5）**、按 DAG 注入服务、执行**严格逆序关停**（含每阶段 5s 有界超时跳过）、产出退出码 `ExitCode ∈ {0,1,3}`（P2-2 收窄口径）；持有 EngineMain 入口契约与 IGameModule 静态注册表。App 全部价值（装配顺序与生命周期正确性）的核心承载叶。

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
  // 严格逆序关停 + 每阶段 5s 有界超时跳过 + P2-4 安全前提 + ExitCode 映射
错误码归因：App 段 0x000A 预留（首版无自有错误码）；内部 Result 复用 Core 通用段 0x0001（P2-8）
```

- **服务注入约束**（只注入不编排）：只经各模块公共接口注入（API-R05 通道③口径）；注入的接口引用有效期至该模块 Shutdown，消费方禁止缓存其内部指针（API-R01/R06 口径，与 EditorContext 同规）；禁止注入裸内部指针/模块 internal 对象。

## 3. 数据模型（所有权、生命周期、指针/引用约束）

- 自有状态：AssemblyContext（模块句柄集合，装配产物，关停逆序依赖此序）、IGameModule 注册表（静态存储期，进程级唯一）、ExitCode 产出值；
- **运行态句柄集合（模块级 `app_runtime_state.h`）**：本叶装配期**填充**（模块句柄 + APP-4 消费的配置面快照如 watchdogTimeouts——APP-4 无 APP-3→APP-2 直读权，配置面经运行态移交）→ `RunMainLoop` 调用时**单向移交** APP-4 → 之后**装配态冻结只读**（本叶运行期不再写句柄字段；唯一例外 = 关停请求单元的**读侧**，写入语义划分见 §4/§9 APP3-T1）；
- **所有权**：模块生命周期归 App（创建者/销毁者唯一）；模块间互相不持有销毁责任；
- **禁止持有**：模块 internal 对象、PlatformWindow 原生句柄（授权名单外）、跨阶段缓存装配期临时对象（FrameArena 语义——阶段间传递仅限 AssemblyContext 句柄，见 §9 APP3-T3）。

## 4. 关键流程时序（初始化 / 更新 / 异步 / 销毁）

### 4.1 装配序（v1-frozen，阶段 0~5）

```
阶段 0  Core::Init（分配器/Job/事件总线/日志）            ——失败无降级段
阶段 1  Math（无动作，编译期就绪）→ ECS::Init
阶段 2  游戏插件注册：IGameModule.RegisterComponents + RegisterSystems（仅声明登记；
        读写集完整性校验统一于全部组件注册完成后（阶段 3 后、主循环进入前）执行，
        失败=启动中止——R-AP-3：系统读写集引用引擎组件 ID，组件阶段 3 才注册）
        【引擎模块的组件注册不在此处——发生在各模块 Init 内部（阶段 3），P1-1 统一】
阶段 3  Asset::Init → Renderer::Init（内含 RAHI CreateDevice——P1-2；Asset 先于 Renderer
        就绪以满足材质变体表与上传路径前提，P1-3）→ Physics::Init → Scene::Init
阶段 4  Editor::Init（editorEnabled 时；失败→禁用编辑器继续运行——软降级）
阶段 5  IGameModule 注册回调就绪 → 读写集校验 → 填充 app_runtime_state.h 运行态句柄集合
        → 单向移交 APP-4 → 调 APP-4 RunMainLoop（阻塞至退出条件达成）
```

**主循环委托**：本叶在阶段 5 调 APP-4 公共入口（`RunMainLoop(const AppRuntimeState&)`，声明归属见 §9 APP3-T4），**本叶运行期零参与帧循环**（装配态冻结）。

### 4.2 关停传输机制接收侧（与 APP-4 §4 方案 A 闭环）

```
APP-4 帧边界置位关停请求单元（app_runtime_state.h 内 shutdownRequest：{requested; source; fatal}，
  运行期唯一写者=APP-4）→ RunMainLoop 返回 → 本叶 acquire 读取该单元 →
  ExecuteShutdownSequence(exitSource) → ExitCode 映射：
  {requested=false 或 source=Normal → 0}；{source=EditorRequestExit/WindowCloseRequested/
  PluginRequestExit → 1}；{fatal=true（watchdog 超时）→ 3}
```

### 4.3 关停逆序（对装配序严格逆序，THR-R09——R-AP-1 修正）

```
游戏插件 OnShutdown → Editor::Shutdown → Scene → Physics →
  Renderer（段内完成：对 Asset 管辖句柄的全部 Release/Unload 归还 + RAHI FlushIdle→DestroyDevice
  ——引用计数归零 + 排空校验为 Asset 段安全前提）→ Asset（此时仅 CPU 侧残余释放，不触发
  GPU 销毁路径）→ ECS → Core::Shutdown → 平台壳退出（ExitCode 交 APP-1 透传）
每阶段有界超时 5s → 跳过 + Fatal 日志 → 继续逆序（保退出，不悬挂进程）；
  跳过 Renderer 段的安全前提（P2-4）：RAHI FlushIdle 强排空 + 帧尾队列残留泄漏上报
  （MEM-R06 口径），随后方可 DestroyDevice
```

**v1.5 关停联动注记（2026-11-29，04 §2.1 v1.5）**：AudioMixer/NetworkIO/ProfilerSampler 三模块自建线程的停止/排空/join **编入各自模块关停段**（线程归属方自查，宪法 v1.5 Core 线程创建权白名单联动），App 关停全序按 **THR-R09 依次触发各模块关停段**；本叶逆序编排仅模块级触发与 5s 有界超时兜底，不感知、不承担各模块段内线程停止/排空/join 的内部动作（边界不变）。

**顺序权威实现**：装配序与关停逆序共享**同一份阶段依赖矩阵（编译期常量表）**——关停序由矩阵逆序推导，杜绝双维护与顺序漂移（R-AP-1 教训；矩阵表达形式候选见 §9 APP3-T2）。启动断言校验阶段依赖矩阵完整性（每阶段依赖的上游阶段号均小于自身）。

**异步路径**：热重载触发链无 App 参与（Core Watch → Asset → Editor，零代码——父详设 §4）；EditorPlayModeChanged 消费在 APP-4（本叶仅保证调度集双集合在阶段 2 注册完毕）。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 阶段 0~2 失败（Core/ECS/注册校验） | ExitCode=3 + Fatal 日志，进程退出 | **唯一无降级段**（基础设施不可用） |
| 阶段 3 失败（RAHI 不支持等） | Result NotSupported → 保守管线重试 → 仍失败 ExitCode=3 | C7 降级路径 |
| 阶段 4 失败（Editor::Init） | 编辑器禁用，游戏照常运行（DED 裁剪路径验证点）；运行态句柄集合中 Editor 段标记空 | 软降级 |
| 游戏插件缺失（静态注册表空项） | 开发期 ExitCode=3 ／发布期退出 + 错误屏 | 分构建档位 |
| IGameModule 回调失败（Register* 返回失败） | 阶段 2 即中止 → ExitCode=3（读写集校验失败同路——R-AP-3） | 无 |
| 关停阶段超时（模块 Shutdown 卡死） | 每阶段 5s 超时 → 跳过 + Fatal 日志 → 继续逆序 | 保退出；跳过 Renderer 段须先满足 P2-4 前提（§4.3） |
| watchdog 超时 | Fatal 日志 + 经运行态关停请求单元置位（fatal=true）→ 优雅关停 ExitCode=3（触发侧 APP-4） | 不经崩溃报告路径（P2-2） |
| Fatal 崩溃 | **不经本叶**（Core CrashReporter → abort，无 ExitCode 产出） | 文档化 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 装配总耗时（阶段 0~5） | **≤800ms**（口径 P2-3：上游模块预算和 RAHI<300+Renderer<200+Asset<50+Physics<100+ECS<10+Scene<10+Editor<100 ≈ 770ms + 余量；不含 Core 预算与 shader/资产预热） | 本叶自身编排开销 ≤15ms（阶段间仅调用与注入，O(阶段数)） |
| 关停逆序总耗时 | 上界 = Σ(各阶段 5s 超时)（仅超时路径；正常路径由各模块 Shutdown 预算决定） | 超时跳过保证进程必然退出 |
| 复杂度 | 装配 O(阶段数)、关停 O(阶段数) | 矩阵断言 O(阶段数²) 编译期/启动一次性 |
| 内存 | 装配期临时 ≤1MB（Tag=Temp，P2-5 / MEM-R01） | AssemblyContext 句柄集合常驻 ≤数 KB |

**热点**：无稳态热点（装配/关停一次性路径）。**性能风险点**：装配顺序错误类错误（阶段依赖倒置）→ 编译期常量表 + 启动断言（internal）。
**压测验收**：冷启动 ≤1s（M7 验收联动）；优雅关停 1000 次全部 ExitCode ∈ {0,1} 且无残留进程；每阶段失败注入各 1 例；关停超时注入（人为阻塞某模块 Shutdown）→ 跳过路径 ExitCode 仍产出。

## 7. 序列化/持久化规则

无（App 无持久化格式，父详设 §7）；EngineConfig 为输入（唯一定义点 APP-2 `engine_config.h`，本叶仅消费冻结副本——**禁止修改任何字段**）；装配顺序/服务注入关系不持久化（编译期常量表为唯一权威）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 装配 | 阶段顺序矩阵断言（0~5 全序）；每阶段失败注入各 1 例（阶段 0~2 无降级 / 阶段 3 C7 / 阶段 4 软降级）；Editor 裁剪态（editorEnabled=false）全链通过；读写集校验失败 → ExitCode=3 |
| 关停 | 逆序断言（与矩阵推导序全等）；每阶段超时跳过路径注入；P2-4 前提断言（跳过 Renderer 段时 FlushIdle 先行）；1000 次冷启关停无泄漏 |
| 退出码 | ExitCode 映射表全路径（0/1/3 四来源）；**关停超时发生后 ExitCode 归属断言（按 §9 APP3-T1 落定值）** |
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
| APP3-T5 | 关停超时跳过后 ExitCode 归属 | A=按退出来源照常映射（0/1，超时仅记 Fatal 日志）／B=任一阶段超时强制 3 | 父详设 §4/§5 未明说；B 语义保守（超时=异常终止）但可能误伤"用户正常退出+某模块卡死"场景；建议 A + 观测数据复议，**提交 guardian 收集为权衡工单** |
