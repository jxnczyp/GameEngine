# App 模块详细设计（轻量版：装配流程 + 生命周期为主）

> 文档版本：v1.3（2026-11-29 架构收口修订批：§2 装配序补齐模块 Init 精确阶段位（0.5/3.5）、主循环逐帧驱动归属指针、关停序对齐预关停段+四段状态机+进程级终止兜底；**用户直接授权修订批，待 guardian 事后复核**；v1.1 = 2026-11-27 R2 复审版）　评审状态：**R2 复审中**
> 【叶子层冻结落卷 2026-11-29】4 叶全部冻结，模块进入拆分后冻结态
> 上位文档：[01 模块DAG](01_modules_dag.md)（唯一顶层汇聚模块）· [03 宪法](03_constitution.md)（THR-R09）· [02 分层契约](02_layers_contracts.md) §4
> 轻量版说明：App 无领域逻辑，全部价值在**装配顺序与生命周期正确性**；平台入口薄壳随平台（不冻结）。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | 不通过 | P1×3（组件注册时点三处矛盾 / RAHI 设备生命周期归属冲突 / Asset-Renderer 装配顺序冲突）+ P2×8 |
| R2 | 不通过（收窄） | P1 主体落实；新残余 R-AP-1（关停序与装配序逆序矛盾且与 Renderer §4.4 冲突）+ R-AP-2/3（P2 残留） |
| R3 | **通过** | R-AP-1/2/3 全部落实（关停序修正/ExitCode 收窄/阶段 2 登记时点）；非阻塞观察全部并入（PlayModeChanged 消费登记/措辞/Editor 预算出处）；Asset §4.4 衔接句已协调 |

---

## 1. 模块定位与边界

### 1.1 单一职责
引擎**装配器与主循环驱动器**：创建/按序初始化全部模块、按 DAG 注入服务、驱动帧循环、平台生命周期转发、命令行/打包清单。App 不含任何玩法逻辑。

### 1.2 明确不做什么（边界裁剪）
- 不直接调用 RAHI 细节 API（走 Renderer，02 §4）；
- 不实现任何游戏系统（游戏以插件模块接入，由装配清单注册）；
- 不做崩溃后自恢复（CrashReporter 归 Core，App 仅接收退出码）；
- 不做模块间私传指针（一切经装配注入与公共接口）；
- 不做多引擎实例（单实例假设，进程级唯一）。

### 1.3 依赖上下（对照 DAG）
- **本模块依赖**：全部模块（`App → [Editor, Renderer, Physics, Scene, Asset, ECS, RAHI, Core, Math]`，顶层合法）；
- **允许依赖本模块**：无（全图终点）；
- **禁止的跨模块调用**：对下层模块的"细节 API"调用（各模块 internal 面）；PlatformWindow.GetNativeHandle 授权名单不含 App（rules/authorization_lists）。

---

## 2. 对外 API 契约（平台入口 + 装配）

> 线程标注：装配/关停 [Game]（主线程）；生命周期回调 [平台→Game 转发]。ABI 档位：装配流程顺序 v1-frozen（模块间契约依赖此序）；入口签名 v1-evolving（平台差异）。

```
type EngineConfig {                        // 来源：命令行 + 打包清单（v1-evolving 字段）
  windowDesc; workerCount; ioThreadQuota; arenaSizes;
  editorEnabled: bool; gameModulePath?;    // 游戏插件（动态库 or 静态注册）
  logLevel; assetRoots; watchdogTimeouts
}
fn EngineMain(EngineConfig) -> ExitCode    // [Game]；平台 main/AppDelegate 的唯一调用点（薄壳）
装配接口（游戏插件实现，App 调用）：
type IGameModule {                         // v1-frozen（插件 ABI 面；全部方法 [Game]——THR-R01）
  fn RegisterComponents() -> Result<void>  // 阶段 2 调用
  fn RegisterSystems() -> Result<void>     // 阶段 2 调用（玩法并行入口 = ECS System 注册，
                                           //  与 OnUpdate 双入口分工：系统化逻辑走 RegisterSystems
                                           //  受调度器读写集管理；OnUpdate 仅承载非系统杂项，
                                           //  不重复驱动同一逻辑——P2-6 定性）
  fn OnUpdate(const FrameTime&) -> void    // 每帧 [Game]（RunSystems 之后）
  fn OnShutdown() -> void
}
```

**装配流程（v1-frozen 顺序；关停序对齐 THR-R09 / 04 §2.3——装配顺序本身为 App 自有权威定义）：**

```
阶段 0  Core::Init（分配器/Job/事件总线/日志）
阶段 1  Math（无动作，编译期就绪）→ ECS::Init
阶段 2  游戏插件注册：IGameModule.RegisterComponents + RegisterSystems（**仅声明登记**；
        读写集完整性校验统一于全部组件注册完成后（阶段 3 后、主循环进入前）执行，
        失败=启动中止——R-AP-3：系统读写集引用引擎组件 ID，组件在阶段 3 才注册）
        【引擎模块的组件注册不在此处——发生在各模块 Init 内部（阶段 3），
        与 Physics/Renderer/Scene §4.1 一致，P1-1 统一】
阶段 3  Asset::Init → Renderer::Init（**内含 RAHI CreateDevice**——P1-2 对齐 Renderer §4.1；
        Asset 先于 Renderer 就绪以满足材质变体表构建与上传路径前提，P1-3）
        → Physics::Init → Scene::Init
阶段 3.5 服务注入模块装配段（v1.3 落定，展开序与注入契约见 APP-3 §4.1/§4.1.1）：
        Audio::Init → Network::Init（静态边直调）→ Input::Init → Streaming/Localization/
        Navigation 注入 + Init → Animation::Init → UI::Init
阶段 0.5 Profiler::Init（Core 之后业务 Init 前——PROF_GUARDED，序位列于阶段 0 后；
        精确全序见 APP-3 §4.1 v1.1 装配序）
阶段 4  Editor::Init（editorEnabled 且编辑器构建时；失败→禁用编辑器继续运行）
阶段 5  IGameModule 注册回调就绪 → Enter 主循环
主循环（每帧，骨架；**逐帧驱动归属 v1.3 落定见 APP-4 §4.2 v1.1 帧驱动归属表**——新增
  Profiler 帧界通知/Localization/Network.Update+PollMessages/Streaming/Animation Update③/
  Audio Update 驱动步）：BeginFrame → 输入聚合 → EditorTick（可见态）→ RunSystems(三阶段)
  +Physics.Step → OnUpdate（插件，RunSystems 之后，经运行态回调通道由主循环驱动器调用
  ——见 APP-4 详设 §4.2）→ 场景事务轮询 → 渲染执行（Compile+Execute；提取属 PreRender/S2 内
  ——RD-ARB-6 方案 A 现状口径，P2-7 消除"重复提取"误读）→ EndFrame → 平台事件泵 → 退出判定
关停（v1.3 对齐 APP-3 §4.3/§4.5：预关停段 P + 四段状态机 + 进程级终止兜底；跨模块 GPU 关停
  统一时序权威 = renderer/lifecycle §4.5）：游戏插件 OnShutdown → Editor::Shutdown → Scene
  → Physics → 【阶段 P 预关停段：Asset.PreShutdownQuiesce（停止新请求→收口在途→全量 Unload
  → Asset 自有 GPU 资产退役，设备有效窗口内）】→ **Renderer（归还残余句柄引用 + 退役自有
  GPU 资源 + FlushIdle×2 + swapchain 销毁→池化释放 + DestroyDevice）** → Asset（CPU 残余，
  不触发 GPU 销毁路径）→ ECS → Core::Shutdown → 平台壳退出；任一段等待超时未确认退出 →
  进程级终止兜底（ProcessTerminate(3)，不跳过继续析构）
边界定性（P1-2 闭合）：RAHI 生命周期 API（CreateDevice/DestroyDevice）由 Renderer 在其 Init/关停段
  内部调用，**不属 02 §4 "App 不直接调用 RAHI 细节 API" 的禁令范围**——App 永不直调设备 API
```

> **v1.4 注记（宪法 v1.4）**：激活相机集由 App 维护（SetActiveCameras/GetActiveCameras，运行态相机切换时在主循环 [Game] 段调用）——经既有 App→Renderer DAG 边调用，**无新增边**。

**平台生命周期转发**（v1-frozen 事件语义）：AppSuspended/AppResumed（iOS/Android 前后台）→ Renderer 停产帧+RAHI 重建路径、Physics 暂停步进、Job 系统低功耗；WindowCloseRequested → 优雅关停流程。**禁止**在回调内做长阻塞（≤16ms 上限，超限移入 Job）。

---

## 3. 数据模型

- App 自有状态：EngineConfig（装配期后冻结只读）、模块句柄集合（装配产物，关停逆序依赖）、退出码；
- 所有权：**模块生命周期归 App**（创建者/销毁者唯一）；模块间互相不持有销毁责任；
- **禁止持有**：模块 internal 对象、PlatformWindow 原生句柄（授权名单外）、跨阶段缓存装配期临时对象（FrameArena 语义）。

## 4. 关键流程时序

见 §2 装配流程（即初始化/更新/销毁时序本体——App 详设的核心就是这张图）。补充两条异步路径：

```
热重载触发链：Core Watch 事件 → Asset（[Game] 队列）→ 重载完成事件 → Editor 消费刷新（无 App 参与）
退出链：EditorRequestExit / WindowCloseRequested / 游戏插件 RequestExit
  → App 统一收集 → 优雅关停（§2 逆序）→ ExitCode{0=正常, 1=用户退出, 3=装配失败}
消费登记（Editor 闭环观察③）：EditorPlayModeChanged 由 App 消费——执行系统调度集切换
  （编辑器系统 ↔ 游戏系统），时序在 Scene SnapshotWorld 之后（Editor §4 快照先行口径）
Fatal 崩溃路径：不经 App（Core CrashReporter → abort，无 ExitCode 产出——P2-2：ExitCode 语义
  收窄为 {0=正常, 1=用户退出, 3=初始化/装配失败}）；watchdog 超时 = 记 Fatal 日志 + 优雅关停
  （ExitCode=3），不经崩溃报告路径
错误码归因（P2-8）：App 段 0x000A 预留（首版无自有错误码）；App 内部 Result 复用 Core 通用段 0x0001
```

## 5. 异常与失败路径

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 阶段 0~2 失败（Core/ECS/注册校验） | ExitCode=3 + Fatal 日志，进程退出 | **唯一无降级段**（基础设施不可用） |
| 阶段 3 失败（RAHI 不支持等） | Result NotSupported → 保守管线重试 → 仍失败 ExitCode=3 | C7 降级路径 |
| 阶段 4 失败（Editor） | 编辑器禁用，游戏照常运行（DED 裁剪路径验证点） | 软降级 |
| 游戏插件加载失败 | ExitCode=3（开发期）/ 退出 + 错误屏（发布期） | — |
| 平台生命周期异常（后台被杀） | 无法拦截（OS 行为）；恢复路径 = 冷启动 + 存档（游戏层） | 文档化 |
| 关停阶段超时（模块 Shutdown 卡死） | 每段有界等待（5s，四段状态机）→ 超时未确认退出 → **进程级终止兜底**（Fatal 日志 → ProcessTerminate(3)，不跳过继续析构——APP-3 §4.5，2026-11-29 收口修订） | 保退出且无竞态析构。段完成但校验失败场景保留 P2-4 降级：RAHI FlushIdle 强排空 + 帧尾队列残留泄漏上报（MEM-R06 口径），随后方可 DestroyDevice |

## 6. 性能预算与约束

| 项 | 预算 | 说明 |
|---|---|---|
| App 装配总耗时 | **≤800ms**（口径 P2-3：含上游模块预算之和 RAHI<300+Renderer<200+Asset<50+Physics<100+ECS<10+Scene<10+Editor<100 ≈ 770ms + 余量；**不含** Core 预算与 shader/资产预热） | 阶段 0~5 累计 |
| 主循环 App 侧固定开销 | ≤0.1ms/帧（事件泵+退出判定+顺序调用） | 其余全为模块消耗 |
| 生命周期回调 | ≤16ms/次 | THR-R08 有界 |
| App 自身内存 | ≤1MB | Tag=Temp（装配期临时，P2-5——MEM-R01 一切分配带 Tag） |

**性能风险点**：装配顺序错误类错误（阶段依赖倒置）→ 编译期常量表 + 启动断言（阶段依赖矩阵校验，internal）；平台回调重入（转发到主循环队列而非直接执行）。

**压测验收**：冷启动 ≤1s（M7 验收联动）；前后台切换 100 次无泄漏无崩溃（移动端）；优雅关停 1000 次全部 ExitCode ∈ {0,1} 且无残留进程；裁剪态（editorEnabled=false）包体/内存对比验证。

## 7. 序列化/持久化规则

- App **无持久化格式**；EngineConfig/打包清单为输入（清单 schema 属打包工具链，不在引擎 ABI 承诺内）；
- 命令行解析为 internal（无兼容承诺，文档化约定）。

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 装配 | 阶段顺序矩阵断言；各阶段失败注入（每阶段一个用例）；Editor 裁剪态 |
| 主循环 | 帧循环驱动正确性（FrameTime 传播）；退出三来源统一；重复退出请求幂等 |
| 关停 | 逆序断言（含预关停段 P）；超时 → 进程级终止兜底路径（ExitCode=3，APP-3 §4.5）；1000 次冷启关停无泄漏 |
| 平台 | 5 平台入口薄壳冒烟；前后台切换 100 次（移动端）；CloseRequested 优雅路径 |
| 插件 | IGameModule ABI 面编译期校验；缺失回调默认行为 |
| 合规 | App 编译单元无 RAHI 细节符号；GetNativeHandle 授权名单核对；模块间私传指针扫描（internal 符号引用应为零） |

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| AP-ARB-1 | 游戏插件形态（动态库热载 vs 静态注册 = 当前默认） | PERF-R05 增量编译 | 动态库热载可缩短迭代但牵动 ABI 稳定性；M7 前裁决 |
| AP-ARB-2 | 移动端前后台的资源策略（Suspended 全挂起 vs 低频步进） | 新增 | 与 RD-ARB-3、P-ARB-2 联动 |
| AP-ARB-3 | 打包清单 schema 归属（引擎内 vs 独立打包工具） | A-ARB-1 联动 | ARB-D10 落定时一并定 |
