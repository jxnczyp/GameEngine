# Core/platform 叶子详细设计（L1-8 平台层）

> 文档版本：v1（2026-11-28）　评审状态：**待 guardian 评审**
> 父详设：docs/core_module_detailed_design.md v1.1（映射小节：§2.9 全部、§2.6 NowSeconds/CpuTick 两行、§2.13 补录占位、§5.1 平台 API 失败、§8 5 平台 CI 冒烟、C-ARB-6）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：docs/core/split_L1.md（L1-8；§3 拓扑序第 5 位）
> 行数预算：≈440 业务 C++ 行（≤500 规约内，无豁免）
> 模板结构：遵循 docs/editor_module_detailed_design.md §0~§9

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版详设，提交 guardian 校验：DEP-R03 平台宏白名单唯一落位（`src/core/platform/`）、GetNativeHandle 授权名单、时钟基元归属、**§2.13 WindowBinding 归属暂挂（GOV-DEP-R07-1，随常规评审收口，本文档不预设结论）** |

---

## 1. 模块定位与边界

### 1.1 做什么（唯一职责）
- **吸收一切平台差异的唯一落点**：PlatformWindow（含授权 API GetNativeHandle）、FileSystem（阻塞 IO 原语族 + Watch）、LoadDynamicLibrary、Paths；
- **平台时钟基元**：NowSeconds / CpuTick / CpuTickToSeconds（供 diag 打点换算、jobs watchdog 计时、runtime FrameTime 消费）；
- `src/core/platform/` 为 **DEP-R03 平台条件编译宏唯一白名单目录**（`#ifdef _WIN32` 等仅限本叶）。

### 1.2 明确不做什么（边界裁剪）
- **不做**异步文件 IO（异步加载编排归 Asset；本叶仅同步阻塞原语供 IO 线程使用，04 §2.1）；
- **不做**重试策略（§5.1：窗口类失败交 App 决定、文件类交 Asset 决定，split 特化禁令）；
- **不创建 IO 线程**：C-ARB-6 口径——IO 线程由资源模块自建，本叶仅提供 [IO 线程专用] 线程标注与配额配合；本叶 THR-R06 白名单（`src/core/platform/`）仅覆盖 **Watch 内部监视线程**的平台实现细节，不构成对外线程创建能力；
- **不做**窗口创建编排决策（窗口实例创建由 App 装配期经本叶 API 完成，生命周期归 App 调用序）；
- **§2.13 归属暂挂**：调试覆盖层 WindowBinding 封装 API（父 §2.13 补录）的叶子归属（platform 叶扩展 vs 独立小叶）**随常规评审收口，本文档不预设结论**——占位表述见 §2.5，暂挂工单 GOV-DEP-R07-1。

### 1.3 依赖上下（split §3 拓扑序第 5 位）
- **允许依赖**：模块内 base_types（Result/Log）、memory（OwnedBuffer allocator）、eventbus（窗口事件/Watch 回调入队）；外部 C++ 标准库 + OS API（平台条件编译仅限本目录）；
- **禁止依赖**：diag/jobs/runtime（拓扑序后位；jobs→platform 为唯一方向，本叶禁止反向）；任何其他引擎模块（DEP-R01）；
- **被依赖**：diag（时钟）、jobs（watchdog 单调时钟）、runtime（时钟/FrameTime 基元）（允许，单向）。

---

## 2. 对外公开 API 契约

> 记法：伪签名（签名级占位，零实现代码）；抽象层 v1-frozen、能力查询字段 v1-evolving（父 §2.12）。

### 2.1 窗口（v1-frozen 抽象）
```
type PlatformWindow { 内部句柄不外泄 }
  fn GetNativeHandle() -> OpaqueHandle           // 【授权 API】仅暴露给图形后端适配层（RAHI）；
                                                 //  authorization_lists: allowed_modules=[RAHI]
                                                 //  登记于 rules/engine_rules.yaml；其余模块调用违规
  fn GetFramebufferSize() -> (u32 w, u32 h)      // [Any]
  fn SetTitle(string_view); fn RequestClose()    // [Game]
  fn ShouldClose() -> bool                       // [Game]
  事件（经 eventbus 入队）：WindowSizeChanged / FocusLost / FocusGained / CloseRequested
```

### 2.2 文件系统（阻塞 IO 原语族）
```
type FileSystem                                  // 仅允许 IO 线程调用（THR-R04 边界）——[IO 线程专用]
  fn ReadFileBlocking(path, allocator) -> Result<OwnedBuffer>
  fn WriteFileBlocking(path, span<const u8>) -> ErrorCode
  fn QueryFileInfo(path) -> Result<FileInfo{size, mtime, isDir}>
  fn ListDirectory(path, allocator) -> Result<OwnedBuffer>   // 字节块内含 FileInfo 记录，
                                                             //  所有权归调用方（经 allocator 释放）
  fn Watch(path, callback) -> WatchToken         // [Game]；热重载文件监视，回调投递 Game 线程事件队列
  fn Unwatch(WatchToken)                         // [Game]
```

### 2.3 动态库与路径
```
fn LoadDynamicLibrary(path) -> Result<LibHandle>  // [Game]；插件装配用（App 依赖）
type Paths { fn EngineRoot(); fn AssetsRoot(); fn UserdataRoot(); fn CacheRoot() }  // [Any]
```

### 2.4 时钟基元（v1-frozen；供 diag/jobs/runtime）
```
fn NowSeconds() -> f64                           // [Any]；单调时钟（steady 口径）
fn CpuTick() -> u64                              // [Any]；打点用
fn CpuTickToSeconds(tick) -> f64                 // [Any]
```

### 2.5 §2.13 WindowBinding 封装 API（暂挂占位，GOV-DEP-R07-1）
```
// 归属待定（platform 叶扩展 vs 独立小叶），随父详设 §2.13 补录章节走常规评审收口，不预设结论。
// 以下为父 §2.13 签名级占位原样引用，不构成本叶冻结承诺：
type WindowBinding
  fn Bind(PlatformWindow&) -> Result<OverlayBinding>   // [Game]；不直接暴露 OpaqueHandle（授权语义对齐）
  fn Unbind(OverlayBinding) -> ErrorCode               // [Game]；重复 Unbind 返回 InvalidParam
fn OverlayBindingQuery(OverlayBinding) -> OpaqueHandle  // 【授权 API 候选】授权名单同步登记待收口
```
若收口结论为独立小叶：本节整节迁出，本叶删除该 API 与相关占位行；若为 platform 扩展：API 转正并入 §2.1，授权名单同步 rules/engine_rules.yaml。

---

### 2.1 关停监督与进程终止

APP3-T5 方案 2B。Core 平台层在 `src/core/platform/` 创建专用关停 watchdog，使用独立的原生计时等待和单调时钟。APP-3 只调用启动、设置截止时间、确认步骤完成和停用接口。状态与线程句柄由平台层持有，跨过 `Core::Shutdown` 存活，直到 APP-3 有界 join 确认。

步骤状态包括代号、绝对截止时间和完成或到期状态。确认和到期认领对同一代号原子互斥。确认时复核单调时钟，截止时刻及之后按超时处理。唤醒后复核代号及状态，已确认的步骤不能被迟到唤醒终止。

`ProcessTerminate(exitCode)` 为不返回的平台原语，由 APP-3、Core::Shutdown 的 Job 关停路径或关停 watchdog 调用。watchdog 终止路径不依赖 [Game]、Job 池、引擎日志锁、事件总线或动态分配。Fatal 诊断尽力记录，随后调用 OS 立即终止原语，绕过退出钩子和析构。

## 3. 数据模型与所有权、生命周期、指针/引用约束

- OwnedBuffer：所有权值语义（分配器 + 尺寸），调用方经 allocator 释放（ListDirectory/ReadFileBlocking 返回面）；
- WatchToken / LibHandle：句柄化票据（复用代际语义）；Watch 回调对象生命周期归调用方，Unwatch 后不再投递；
- PlatformWindow 内部句柄不外泄（仅 GetNativeHandle 授权通道）；
- **指针/引用约束**：公共接口零裸指针（API-R01）；Watch 回调签名收值参数（跨线程投递边界）；OpaqueHandle 仅经授权 API 交付且仅值传递。

---

## 4. 关键时序流程

- **初始化**：Paths 在 EngineRoot 定位后惰性求值（runtime Init 编排调用）；时钟基元无状态；窗口由 App 装配期创建（本叶 API，不属 Core::Init）；
- **每帧更新**：窗口事件泵入队（[Game] 调用点由 App 驱动）→ 经 eventbus 入队 → S0 派发（runtime）；Watch 回调同样入 Game 线程事件队列；
- **异步**：Watch 内部监视线程（平台后端实现，THR-R06 白名单内）仅监视文件系统事件并入队，不做任何业务逻辑；IO 线程由资源模块自建后调用 [IO 线程专用] 接口（C-ARB-6）；
- **销毁**：Unwatch 全量清理 → 窗口销毁由 App 调用序决定；动态库句柄卸载（App 装配层负责调用 Unload 语义）。

---

## 5. 异常失败路径、降级策略

| 失败 | 处理 | 降级/隔离 |
|---|---|---|
| 窗口 API 失败（创建/resize 等） | 转 Result 错误码，**不做重试策略**（§5.1） | 窗口类失败交 App 决定 |
| 文件 API 失败（权限/不存在/磁盘满） | 转 Result 错误码（Core 段） | 文件类失败交 Asset 决定；本叶不重试 |
| 动态库加载失败 | NotFound（路径）/ NotSupported（格式） | 插件装配降级归 App |
| Watch 后端不可用（平台不支持） | **候选降级：轮询模式**（见 §9 PLT-2）；降级即 Warn 日志 | 热重载功能降级，不致命 |
| 事件入队失败（总线满载） | 丢弃 + Warn（与 eventbus 满载策略一致） | 风暴监控归 runtime |
| 时钟异常（理论不可失败） | DEBUG 断言（CpuTickToSeconds 频率校准） | — |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| 时钟基元调用 | <100ns 量级（diag Zone 打点与 jobs watchdog 依赖其低开销） | 父 §6 Zone <100ns 链路 |
| 窗口/文件/Watch 接口 | 无帧预算（事件入队摊还 O(1)） | 0.2ms 帧预算无份额 |
| 压测验收 | 5 平台 CI 冒烟（父 §8）；Watch 事件端到端延迟基准（热重载体验） | 父 §8 平台行 |

---

## 7. 序列化/持久化规则

- **不涉及**。本叶无自有持久化格式；FileInfo/路径为运行时结构。文件内容读写仅为字节通道（格式归数据模块）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 5 平台 CI 冒烟：窗口创建/销毁、路径常量存在性、动态库加载/卸载往返 |
| 边界 | 文件读写权限失败路径；不存在路径；空目录 ListDirectory；重复 Unwatch/Unbind 幂等 |
| 异常 | 动态库加载失败两态（NotFound/NotSupported）；Watch 后端缺失降级路径；关闭中窗口 API 调用安全 |
| 并发 | [IO 线程专用] 接口在非 IO 线程调用 DEBUG 断言；Watch 回调仅出现在 Game 线程（线程标注用例） |
| 合规 | GetNativeHandle 授权静态扫描（仅 RAHI 符号引用，其余模块零引用）；平台条件编译宏零泄漏扫描（仅 `src/core/platform/` 内出现，DEP-R03 合规用例） |
| 占位 | §2.13 占位 API 若转正：Bind/Unbind 往返与重复 Unbind InvalidParam（收口后补充完整用例） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 备注 |
|---|---|---|---|
| PLT-1 | **§2.13 WindowBinding 归属** | A=platform 叶扩展（API 转正并入 §2.1）vs B=独立小叶（新 L1 叶，叶数 10→11） | **暂挂 GOV-DEP-R07-1，随常规评审收口，不预设结论**；授权名单同步机读规则待收口 |
| PLT-2 | Watch 每平台后端选型 | A=平台原生 API（inotify/kqueue/ReadDirectoryChangesW）vs B=统一轮询降级（延迟换可移植） | 5 平台覆盖成本 vs 热重载延迟 |
| PLT-3 | 窗口抽象层深度 | A=薄包装直通 OS 句柄（GetNativeHandle 直达）vs B=中间抽象层（跨端语义统一） | 影响授权 API 语义与 RAHI surface 适配 |
| PLT-4 | OwnedBuffer 返回通道 | A=值语义 OwnedBuffer（当前）vs B=span + 调用方 allocator 组合 | API-R01 值语义倾向 A；B 减少一次拷贝 |
| PLT-5 | NowSeconds 时钟源映射 | A=std::chrono::steady_clock 全平台统一 vs B=平台高精度 API（QPC/mach_absolute_time）直通 | 精度 vs 可移植；watchdog 计时精度依赖此项 |
