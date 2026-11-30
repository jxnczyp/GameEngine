# App 模块 · 第一层拆分文档（split_L1）

> 上位文档：[app_module_detailed_design.md](../app_module_detailed_design.md) v1.1（评审 R3 通过；AP-ARB-1/2/3 已放行）
> 依赖规则权威：[01_modules_dag.md](../01_modules_dag.md) §3（`App → Editor, Renderer, Physics, Scene, Asset, ECS, RAHI, Core, Math`）
> 层契约：[02_layers_contracts.md](../02_layers_contracts.md) §4
> 拆分者：module-splitter　状态：**v1.2 变更已落，待 engine-architecture-guardian 复审**
> 冻结落卷（2026-11-29）：本层拆分契约冻结，叶子详设为权威生效版本
>
> **v1.2 变更记录（2026-11-28）**：按 engine-architecture-guardian 叶子评审判定（**APP4-T4 成立**）出本变更单：
> 1. §3 APP-4（mainloop_driver）"依赖"增补：**模块级 Scene（仅公共只读查询面——场景事务轮询）**；APP-4 禁止调用 **Asset 全部符号**与 **Scene 除只读查询面外的一切方法**。依据：01 §3.1 dag_edges 与 engine_rules.yaml 均含 App→Scene 合法边（App 顶层汇聚），属 split 层漏登而非缺边；方案 B（轮询改经 ECS 通道）已否决（02 §1.4：ECS 不知道"关卡"，越层概念泄漏）。**层内边集不变（{1→2, 1→3, 3→2, 3→4}），不触碰 DAG/宪法。**
> 2. §3/§4 增补一行注记：**shutdownRequest 字段级写语义细化（APP-4 写关停单元 / APP-3 读，句柄集合反向只读）**——为 APP4-T2/APP3-T1 叶内落定方案的 split 层登记（非变更单级，仅注记）。
> 3. 意见采纳：全文依赖箭头记法核对统一为 **A→B = A 依赖 B**（箭头指向被依赖方），消除歧义（原"依赖单向 geometry→frustum"类记法按此口径核对，本图依赖方向即 frustum→geometry 一致的 A 依赖 B 方向）。
> 4. 其余判定（四叶子框架、粒度区间、层内边集、"APP-3 装配序 + 关停逆序不切分"）不变。
>
> **v1.1 补正记录（2026-11-28）**：按 engine-architecture-guardian 评审驳回意见与 **APP-DEP-R03-1 决议**（路线③：DEP-R03 `allowed_dirs` 增补 `src/app/platform_entry/`，宪法 v1.2 回填中；写法约束 = APP-1 分平台编译单元、源码零平台宏）补正：
> 1. §2 依赖链图与叶子表矛盾——重画为唯一权威依赖图（APP-2 纯输入侧，无 App 内出边）；
> 2. EngineMain 入口契约归属修正为 APP-3（装配器契约头 `engine_main.h`），全文统一；
> 3. APP-3↔APP-4 运行态句柄集合类型唯一定义点定为 App 模块级独立契约头 `app_runtime_state.h`，消除文件级 include 环，APP-3→APP-4 标注单向移交边；
> 4. APP-1 豁免标注列改为已决议口径（APP-DEP-R03-1）；
> 5. 采纳非阻塞意见：EngineConfig 类型唯一定义点归 APP-2；APP-4 禁止清单补"仅触发优雅关停请求，逆序关停执行权归 APP-3"；APP-2 补"禁止读取打包清单 schema 之外的键（未知键：忽略 + 告警计数）"。
> 四叶子框架与"APP-3 装配序 + 关停逆序不切分"的既有判定经评审确认合理，本次不动。

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1 —— App = 装配器 + 主循环驱动器，无领域逻辑；全部价值在装配顺序与生命周期正确性。
2. **天然断层**：详设内容存在三条低耦合轴线，按"数据/职责"而非 UI/文件位置切分：
   - **平台差异轴**（§2 入口签名 v1-evolving）：5 平台薄壳，与装配逻辑零共享状态，仅一个 `EngineMain` 调用点；
   - **配置数据轴**（§2 EngineConfig + §7 无持久化）：命令行 + 打包清单 → EngineConfig，纯输入侧，装配期后冻结只读；
   - **装配/运行控制轴**（§2 装配流程 v1-frozen + §4/§5 时序与失败路径）：装配序、关停逆序、主循环、生命周期转发、退出收集——同一份状态（模块句柄集合、退出码）上的强内聚序列逻辑。
3. **仲裁决议对拆分的影响**：
   - AP-ARB-1（静态注册为当前默认）：不设动态库加载器子块，插件接入为静态注册表 + IGameModule ABI 头（编译期校验），并入装配器职责；
   - AP-ARB-2（Suspended 全挂起）：生命周期转发无策略分支复杂度，不足以独立成块，并入主循环驱动器；
   - AP-ARB-3（打包清单 schema 随 ARB-D10 落定）：清单解析保持最小面（读取 assetRoots/开关字段），不设独立清单子模块。
4. **粒度务实原则**：App 详设仅 157 行，总量预估约 950~1100 行业务 C++，**2~4 叶子为合理区间，不做第二层拆分**。

## 2. 子模块总览

| # | 子模块 | 标记 | 预估业务 C++ 行数 | 是否豁免 |
|---|---|---|---|---|
| APP-1 | 平台入口薄壳（platform_entry） | 【叶子，停止拆分进入精细设计】 | ~180 | 否（DEP-R03 已决议增补目录，见 §3 APP-1 豁免标注列） |
| APP-2 | 配置源（config_source） | 【叶子，停止拆分进入精细设计】 | ~150 | 否 |
| APP-3 | 装配器（assembler） | 【叶子，停止拆分进入精细设计】 | ~430 | 否 |
| APP-4 | 主循环驱动器（mainloop_driver） | 【叶子，停止拆分进入精细设计】 | ~270 | 否 |

合计 ≈ 1030 行。**全部叶子 ≤500 行，满足停止条件，无需 split_L2**。

内部依赖关系（App 层内，仅允许单向）——**本图为唯一权威依赖图（v1.1 重画），与 §3 叶子表依赖列已一致化；如再有出入，以 §3 叶子表为准**。**记法统一（v1.2）：所有依赖箭头 A→B 一律表示"A 依赖 B"（箭头指向被依赖方）**：

```
主链（装配/运行控制轴）：
APP-1 (平台入口) ──调用 EngineMain──▶ APP-3 (装配器) ──单向移交运行态──▶ APP-4 (主循环驱动器)

消费边（配置数据轴；APP-2 为纯输入侧，无 App 内出边，仅被消费）：
APP-1 ──读取/调用──▶ APP-2 (配置源)
APP-3 ──消费 EngineConfig──▶ APP-2 (配置源)
```

即：平台薄壳收集平台原始参数、经 APP-2 归并为 EngineConfig 后调 `EngineMain`（入口契约声明于 **APP-3 契约头 `engine_main.h`**，全文唯一定义点）；APP-2 无任何 App 内出边；装配器完成阶段 0~5 后将运行态句柄集合**单向移交**主循环驱动器（按 A→B = A 依赖 B 记法：APP-3→APP-4 移交边即 APP-3 依赖 `app_runtime_state.h` 契约头完成填充移交）；主循环驱动器持有退出码产出。运行态句柄集合类型唯一定义于 **App 模块级独立契约头 `app_runtime_state.h`**（不属于任何叶子私有，APP-3 填充、APP-4 只读消费），两叶对该类型的文件依赖均为该契约头——**层内文件级 include 无环，APP-3→APP-4 为单向边**。禁止 APP-4 反向调用 APP-3 的装配期接口（装配态冻结，见详设 §3），亦禁止 APP-2 反向依赖任何叶子。

---

## 3. 叶子明细

### APP-1 平台入口薄壳（platform_entry）

- **单一职责**：承载 5 平台（Win/Linux/macOS/iOS/Android）的 `main` / `AppDelegate` / `AndroidActivity` 等原生入口，收集平台原始参数并转调 EngineMain；转发平台生命周期原始事件，不做任何决策。
- **职责边界**：
  - 做：原生入口函数、平台参数收集、生命周期原始事件的**入队转发**（不直接执行，详设 §6 性能风险点）；
  - 不做：装配、配置语义解释（那是 APP-2）、退出码判定；薄壳内禁止任何分支逻辑蔓延（每平台入口 ≤40 行硬约束）；
  - **写法约束（APP-DEP-R03-1 强制）**：分平台编译单元，每平台一个 `main_*.cpp`（如 `main_win32.cpp` / `main_android.cpp`），平台差异仅经构建系统选择编译单元实现，**源码零平台宏**（禁用 `#if OS_*` 类条件编译）。
- **详设章节映射**：§2 `fn EngineMain` 调用点注释、§2 生命周期转发事件来源侧、§8 测试点"5 平台入口薄壳冒烟"。
- **依赖**：APP-2（配置源，读取/调用侧）、APP-3（EngineMain 入口契约所在契约头 `engine_main.h`，调用侧）；两条边均为单向消费（记法：A→B = A 依赖 B），与 §2 链图一致。模块级依赖继承 App 的 DAG 合法边，但本叶**只触碰 Core 平台原语与上述契约头**。
- **禁止调用清单**：RAHI 一切符号（X03/X12 关联）；PlatformWindow.GetNativeHandle（授权名单不含 App，详设 §1.3）；各下游模块任何公共 API（薄壳只认 EngineMain）；ImGui/JPH 符号；直接执行生命周期决策（只能入队）；平台宏条件编译（写法约束，见上）。
- **预估业务 C++ 行数**：~180（5 平台 × 入口 ~30 + 事件入队转发 ~30）。
- **豁免标注**：**已决议口径（APP-DEP-R03-1，2026-11-28，路线③）**：ARB-D06 修订 DEP-R03 `allowed_dirs` 增补 `src/app/platform_entry/`（宪法 v1.2，module-designer 回填中）；随决议附写法约束 = 分平台编译单元（每平台一个 `main_*.cpp`），源码零平台宏。**不构成【拆分豁免，待仲裁】项，无需收口 Agent 介入。**
- **标记**：【叶子，停止拆分进入精细设计】

### APP-2 配置源（config_source）

- **单一职责**：将命令行参数 + 打包清单归并为 EngineConfig 单一数据结构，装配期后冻结只读（详设 §3）。
- **职责边界**：
  - 做：命令行解析（internal，无兼容承诺，§7）、打包清单最小面读取（assetRoots/workerCount/editorEnabled/logLevel/watchdogTimeouts）、字段默认值与合法性初检（如 workerCount>0）；
  - 不做：清单 schema 定义与版本迁移（AP-ARB-3 随 ARB-D10 落定，本叶仅按约定键读取）、配置语义决策（editorEnabled 的降级处置归 APP-3）、任何模块调用。
- **详设章节映射**：§2 `type EngineConfig`（**EngineConfig 类型唯一定义点 = 本叶契约头 `engine_config.h`；APP-3/APP-4 仅消费，禁止在任何叶子或模块级头中重复定义**）、§3 App 自有状态第一条、§7 序列化/持久化规则全部、§8 测试点隐含（配置注入路径）。
- **依赖**：无 App 内依赖（纯输入侧，无 App 内出边；被 APP-1/APP-3 消费）；模块级仅 Core（路径/字符串原语）。
- **禁止调用清单**：除 Core 外一切模块符号（本叶为纯输入侧，RAHI/Renderer/ECS/… 全禁）；文件写入（App 无持久化，§7）；清单 schema 演进逻辑；**读取打包清单 schema 之外的键（未知键行为：忽略 + 告警计数，此约束须落入精细设计）**。
- **预估业务 C++ 行数**：~150（命令行 ~80 + 清单读取/校验 ~70）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### APP-3 装配器（assembler）

- **单一职责**：执行 v1-frozen 装配顺序（阶段 0~5）、按 DAG 注入服务、执行严格逆序关停（四段关停状态机 + 每段 5s 有界等待；超时未确认退出 → 进程级终止兜底，2026-11-29 收口修订对齐 APP-3 详设 §4.3/§4.5——取代本行原"每阶段 5s 有界超时跳过"表述）、产出退出码；持有 EngineMain 入口契约。
- **职责边界**：
  - 做：阶段 0~5 顺序编排与阶段依赖矩阵编译期校验（§6 性能风险点）、阶段失败路径分流（§5 表：阶段 0~2 无降级 / 阶段 3 C7 降级 / 阶段 4 Editor 软降级 / 插件加载失败）、IGameModule 静态注册表调用 + ABI 面编译期校验（static_assert 面归本叶契约头）、读写集完整性校验触发时点（阶段 3 后、主循环前，R-AP-3）、关停逆序（四段状态机 + 预关停段 P）+ 超时进程级终止兜底（2026-11-29 收口修订，APP-3 §4.5）+ P2-4 安全前提（收窄为段完成但校验失败场景）、ExitCode ∈ {0,1,3} 产出（P2-2 收窄口径）；
  - **EngineMain 入口契约归本叶**：契约头 `engine_main.h`（全文唯一定义点，APP-1 仅调用，见 v1.1 补正记录第 2 条）；
  - **运行态句柄集合**：类型定义于模块级独立契约头 `app_runtime_state.h`（见 APP-4），本叶装配期**填充**并单向移交 APP-4，之后冻结只读；**v1.2 注记：shutdownRequest 字段级写语义细化——本叶为 shutdownRequest 的读取侧（APP-4 写关停单元），句柄集合对其反向只读；见 APP4-T2/APP3-T1 叶内落定方案的 split 层登记（非变更单级，仅注记）**；
  - 不做：每帧任何动作（主循环归 APP-4）、平台事件处理、配置解析（APP-2）。RAHI CreateDevice/DestroyDevice 由 Renderer 在其 Init/关停段内部调用，本叶只编排模块级 Init/Shutdown（P1-2 边界定性）。
- **详设章节映射**：§2 装配流程全部（阶段 0~5 + 关停序）、§2 IGameModule 类型定义、§2 `fn EngineMain`（入口契约声明归本叶契约头）、§3 所有权规则（模块生命周期归 App）、§4 退出链/错误码归因、§5 失败路径表全部行、§6 性能风险点第一条、§8 测试点"装配/关停/插件"三类。
- **依赖**：APP-2（EngineConfig 输入，唯一定义点在 APP-2 契约头，本叶仅消费）；对 APP-4 仅有单向移交边（经模块级契约头 `app_runtime_state.h` 填充移交，不 include APP-4 叶子私有头）；模块级依赖全部下层模块的公共接口（DAG 合法边：Editor, Renderer, Physics, Scene, Asset, ECS, RAHI, Core, Math——其中 RAHI 仅允许触碰与装配编排相关的公共面，不含设备 API，见禁止清单）。
- **禁止调用清单**：RAHI 细节 API（CreateDevice/DestroyDevice 及一切设备/命令面——02 §4 禁令 + 详设 P1-2 定性）；PlatformWindow.GetNativeHandle；下游模块 internal 符号（§8 合规扫描项：internal 符号引用应为零）；模块间私传指针（一切经装配注入与公共接口，§1.2）；直接调用 Scene→Physics 通道外的方法串联（装配只做服务注入，不编排业务时序）。
- **预估业务 C++ 行数**：~430（装配序编排 ~180 + 关停逆序/超时 ~120 + 失败分流 ~80 + IGameModule 注册表与 ABI 静态校验 ~50）。**本叶为 App 内最大子块，仍低于 500 行红线；关停序与装配序共享同一份阶段依赖矩阵（编译期常量表），强行拆为"装配/关停"两叶会引入矩阵数据双维护与顺序漂移风险（R-AP-1 教训），故不切分。**
- **豁免标注**：无（未触发豁免；若精细设计阶段超 500 行，裁剪方向优先为"失败分流表外置为数据表"，届时再评估）。
- **标记**：【叶子，停止拆分进入精细设计】

### APP-4 主循环驱动器（mainloop_driver）

- **单一职责**：驱动每帧序列（BeginFrame → … → 退出判定）、平台生命周期事件的消费侧处置、退出请求统一收集、Editor PlayModeChanged 消费。
- **职责边界**：
  - 做：主循环帧序列编排（§2 主循环段，含 RD-ARB-6 方案 A 现状口径的提取归属注释）、AppSuspended/AppResumed 全挂起转发（AP-ARB-2 口径：Renderer 停产帧 + Physics 暂停 + Job 低功耗）、WindowCloseRequested 优雅关停触发（**仅触发优雅关停请求，逆序关停的实际执行权归 APP-3**）、三来源退出收集（EditorRequestExit / WindowCloseRequested / 插件 RequestExit）+ 重复请求幂等、EditorPlayModeChanged → 调度集切换时序（Scene SnapshotWorld 之后）、回调 ≤16ms 有界约束（超限移 Job）、watchdog 超时 → Fatal + 优雅关停（ExitCode=3）；
  - **运行态句柄集合**：类型唯一定义点为 App 模块级独立契约头 `app_runtime_state.h`（不属于任何叶子私有），本叶为**只读消费侧**（APP-3 填充、装配态冻结）——由此两叶对该类型的文件依赖均为该契约头，无文件级 include 环，层内依赖方向保持单向 APP-3→APP-4；**v1.2 注记：shutdownRequest 字段级写语义细化——本叶为 shutdownRequest 的写入侧（写关停单元），APP-3 为读取侧，句柄集合其余部分对本叶反向只读；为 APP4-T2/APP3-T1 叶内落定方案的 split 层登记（非变更单级，仅注记）**；
  - 不做：装配/关停编排（APP-3；主循环仅在其间运行；关停请求触发后由 APP-3 执行逆序关停，本叶不得直接 Shutdown 模块）、帧内业务逻辑（全部属下游模块，App 侧固定开销 ≤0.1ms/帧，§6）、崩溃路径（不经 App，P2-2）。
- **详设章节映射**：§2 主循环段、§2 平台生命周期转发段、§4 热重载触发链（确认无 App 参与，零代码）、§4 退出链/消费登记/Fatal 路径、§5 关停超时行（触发侧）、§6 主循环开销与生命周期回调预算、§8 测试点"主循环/平台"两类。
- **依赖**：APP-3（单向：装配期移交的运行态句柄集合，类型定义于模块级契约头 `app_runtime_state.h`，装配态冻结只读）；**模块级 Scene（v1.2 增补，APP4-T4：仅公共只读查询面——场景事务轮询；依据 01 §3.1 dag_edges 与 engine_rules.yaml 均含 App→Scene 合法边（App 顶层汇聚），属 split 层漏登而非缺边；方案 B 轮询改经 ECS 通道已否决——02 §1.4：ECS 不知道"关卡"，越层概念泄漏）**；模块级依赖 Editor/Renderer/Physics/ECS/Core 公共接口（DAG 合法边内）。
- **禁止调用清单**：RAHI 一切符号（挂起/复产经 Renderer 公共接口，02 §4）；**Asset 全部符号（v1.2 增补，APP4-T4）**；**Scene 除只读查询面（场景事务轮询）外的一切方法（v1.2 增补，APP4-T4）**；PlatformWindow.GetNativeHandle；ECS 组件直写（调度集切换经 ECS 公共注册接口）；稳态路径通用堆分配（X11 / MEM-R05）；回调内长阻塞 >16ms；修改 EngineConfig（冻结只读，唯一定义点在 APP-2）；**逆序关停执行（仅触发优雅关停请求，执行权归 APP-3，不得直接调用任何模块的 Shutdown）**。
- **预估业务 C++ 行数**：~270（帧循环编排 ~90 + 生命周期消费 ~70 + 退出收集/幂等 ~60 + watchdog/PlayMode ~50）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

---

## 4. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 叶子预估行数 ≤500 | ✅ 180 / 150 / 430 / 270 |
| 是否需要 split_L2 | ❌ 不需要（最大叶 430 行） |
| 循环依赖 | ✅ 无：层内边集 = {APP-1→APP-2, APP-1→APP-3, APP-3→APP-2, APP-3→APP-4}（记法统一：A→B = A 依赖 B，箭头指向被依赖方），全部单向，v1.2 增补 APP-4→Scene 模块级边不改变层内边集；APP-3↔APP-4 共享类型（运行态句柄集合）唯一定义于模块级契约头 `app_runtime_state.h`，无文件级 include 环；模块级全部沿 DAG 合法边向下 |
| 依赖图一致性 | ✅ §2 链图与 §3 叶子表已一致化（v1.1 重画，声明叶子表为准）；v1.2 记法统一核对：全文箭头均为"A→B = A 依赖 B"口径（frustum→geometry 方向类歧义已消除） |
| 豁免项 | 无【拆分豁免，待仲裁】标记（APP-1 目录冲突已由 APP-DEP-R03-1 决议闭环，非豁免） |
| 详设文档改动 | 未修改 |
| API/时序/代码 | 未设计（仅职责边界与禁止清单，符合约束） |
| 仲裁决议落实 | AP-ARB-1→无动态库加载器子块；AP-ARB-2→无策略分支子块；AP-ARB-3→清单解析保持最小面；APP-DEP-R03-1→APP-1 豁免口径 + 分平台编译单元写法约束已写入叶子表 |
| guardian 叶子评审 APP4-T4 落实（v1.2） | ✅ APP-4 依赖增补模块级 Scene（仅公共只读查询面——场景事务轮询）；APP-4 禁止清单增补 Asset 全部符号 + Scene 除只读查询面外一切方法；层内边集不变，不触碰 DAG/宪法 |
| shutdownRequest 字段级写语义注记（v1.2） | ✅ 已注记（APP-4 写关停单元 / APP-3 读，句柄集合反向只读；APP4-T2/APP3-T1 叶内落定方案的 split 层登记，非变更单级，仅注记） |
| 非阻塞意见采纳 | EngineConfig 唯一定义点归 APP-2；APP-4 关停触发边界入禁止清单；APP-2 未知键约束入禁止清单（精细设计须落实）；v1.2：依赖箭头记法统一为 A→B = A 依赖 B |
| 越界风险点提示 | APP-3 若精细设计超限，裁剪方向=失败分流表数据化（已在叶内注明，非本层决策） |

**待办**：本文档 v1.2 提交 engine-architecture-guardian 复审（依赖方向、循环依赖与粒度合理性）；通过后四个叶子进入 module-designer 精细设计（APP-2 未知键约束、APP-1 分平台编译单元写法约束、APP-4 Scene 只读查询面与 Asset/Scene 禁令 + shutdownRequest 写侧语义（APP4-T2）、APP-3 shutdownRequest 读侧语义（APP3-T1）须落入各自精细设计）。
