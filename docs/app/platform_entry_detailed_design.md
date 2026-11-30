# APP-1 平台入口薄壳（platform_entry）详细设计

> 文档版本：v1.0（2026-11-28）　评审状态：**待 engine-architecture-guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[../app_module_detailed_design.md](../app_module_detailed_design.md) v1.1（R3 通过；AP-ARB-1/2/3 已放行）——承接其 §2 入口调用点注释、§2 生命周期转发事件来源侧、§6 性能风险点（平台回调重入）、§8 测试点"平台"类
> 拆分文档：[app/split_L1.md](app/split_L1.md) v1.1（guardian 复审通过，split-reviewed）——依据 §2 权威依赖链图 + §3 "APP-1 平台入口薄壳"叶子明细
> 行数预算：**~180 行业务 C++**（split_L1 §2/§3 口径：5 平台 × 入口 ~30 + 事件入队转发 ~30）
> 契约头归属：**本叶无私有契约头**（薄壳不定义任何类型）；消费 APP-2 契约头 `engine_config.h`（BuildEngineConfig 调用面）、APP-3 契约头 `engine_main.h`（EngineMain 唯一调用点）；写法约束权威 = APP-DEP-R03-1 决议（DEP-R03 v1.2 `allowed_dirs` 增补 `src/app/platform_entry/`）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 初稿 | 待评审 | split_L1 v1.1 通过后由 module-designer 生成；提交 guardian 评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责
承载 5 平台（Win32 / Linux / macOS / iOS / Android）的**原生入口薄壳**：`main` / `AppDelegate` / `AndroidActivity` 等原生入口函数，收集平台原始参数 → 经 APP-2 归并为 EngineConfig → **唯一调用点转调 `EngineMain`**（APP-3）；平台生命周期**原始事件**仅做入队转发。全叶**零决策、零语义解释、零分支逻辑蔓延**。

### 1.2 明确不做什么（边界裁剪）
- 不做配置语义解释（清单/命令行的归并与初检归 APP-2；本叶只透传平台原始参数）；
- 不做退出码判定（`ExitCode {0,1,3}` 语义定义于 APP-3，本叶**原样透传**给 OS）；
- 不执行任何生命周期决策（AppSuspended/WindowCloseRequested 只入队，消费侧归 APP-4——父详设 §6"转发到主循环队列而非直接执行"）；
- 不做装配、不触碰模块句柄、不感知引擎内部结构（薄壳只认 `EngineMain` 一个符号）；
- **写法约束（APP-DEP-R03-1 强制，违反 = 合规扫描失败）**：
  - 分平台编译单元，每平台一个 `main_*.cpp`：`main_win32.cpp` / `main_linux.cpp` / `main_macos.cpp` / `main_ios.cpp` / `main_android.cpp`；
  - 平台差异**仅经构建系统选择编译单元**实现，**源码零平台宏**（禁用 `#if OS_*` 类条件编译，全目录扫描断言）；
  - 每平台入口函数 **≤40 行**硬约束（split_L1 §3）；
- 不注册 `atexit`、不持静态缓存（避免静态初始化顺序问题）。

### 1.3 依赖上下（对照权威边集 split_L1 §2）
- **层内出边（全部单向消费）**：APP-1→APP-2（配置归并调用）、APP-1→APP-3（`EngineMain` 调用，经其契约头 `engine_main.h`）；
- **禁止的层内边**：APP-1→APP-4（权威边集无此边）；除上两条边外的一切叶子头 include；
- **模块级**：仅 Core 平台原语（原始事件队列、线程/同步原语）；继承 App 的 DAG 合法边但本叶**只触碰 Core**（split_L1 §3 限定）；
- **禁止调用清单**：RAHI 一切符号（X03/X12）；`PlatformWindow.GetNativeHandle`（授权名单不含 App，父详设 §1.3）；各下游模块任何公共 API（薄壳只认 EngineMain）；ImGui/JPH 符号；直接执行生命周期决策；平台宏条件编译（写法约束）。

---

## 2. 对外公开 API 契约

> 本叶**无对外自有 API**——薄壳不定义类型、不暴露函数给任何模块或叶子；下表为消费面（签名级，唯一定义点均在被消费侧，本叶不得重复声明）。

```
消费面 1（APP-2 契约头 engine_config.h）：
fn BuildEngineConfig(platformRawArgs) -> Result<EngineConfig>
  // [入口主线程]；platformRawArgs = 平台 argv / Intent extras / Info.plist 注入参数的原样打包
消费面 2（APP-3 契约头 engine_main.h）：
fn EngineMain(EngineConfig) -> ExitCode
  // [入口主线程，阻塞至引擎整个生命周期结束]；全文唯一调用点在本叶
消费面 3（Core 平台原语）：
fn EnqueuePlatformLifecycleEvent(raw: PlatformLifecycleEvent) -> bool
  // [平台回调线程]；bool = 入队成功与否（仅供告警，不做重试决策）
type PlatformLifecycleEvent = AppSuspended | AppResumed | WindowCloseRequested
  // 原始事件枚举；事件语义 v1-frozen（父详设 §2），本叶只透传不解释
```

- **线程约束**：入口函数 [平台主线程]；生命周期回调 [平台回调线程] → **一律入队后立即返回**，禁止在回调内直接调用任何引擎符号（防重入，父详设 §6 性能风险点）；
- **ABI 档位**：入口签名 **v1-evolving**（平台差异，随平台不冻结——父详设 §2 口径）；"参数透传 + 事件只入队"的**行为语义 v1-frozen**；
- **错误码**：本叶不产出错误码；失败退出码取值与语义引用 APP-3 定义（等价 ExitCode=3 透传）；薄壳阶段 Core 未初始化 → 引擎日志不可用，错误输出走平台原生 stderr / OS Log（internal，无格式承诺）。

---

## 3. 数据模型（所有权、生命周期、指针/引用约束）

- **零自有状态**：无静态变量、无全局对象、无缓存（薄壳生命周期 = 进程启动到 EngineMain 返回，无状态可存）；
- 平台 argv 原始数组：**只读透传**至 APP-2，不复制持有（`BuildEngineConfig` 返回后引用即失效——调用方约束：不得留存）；
- **禁止持有**：EngineConfig（所有权链 = APP-2 构建 → APP-3 冻结）、模块句柄、窗口原生句柄（授权名单外）、事件队列所有权（队列归 Core，本叶仅生产者侧）、任何下游模块对象。

## 4. 关键流程时序（初始化 / 更新 / 异步 / 销毁）

```
初始化（5 平台统一四步，逐平台入口函数内实现，≤40 行）：
  ① 原生入口获得控制权（main / applicationDidFinishLaunching / Activity onCreate 等）
  ② 平台参数收集（argv / Intent extras / Info.plist 注入键）——原样透传，不解释
  ③ APP-2 BuildEngineConfig（归并 + 初检）
  ④ APP-3 EngineMain(EngineConfig) —— 唯一调用点，阻塞至返回
  ⑤ 返回值透传 OS（return / exit()）
更新：无（薄壳无帧参与、无 Tick）
异步（生命周期原始事件转发）：
  平台回调触发 → 构造原始事件枚举 → EnqueuePlatformLifecycleEvent → 立即返回
  （≤16ms 有界约束的兑现与消费处置均归 APP-4；本叶 O(1) 入队、无等待、无分支）
销毁：无独立销毁路径（EngineMain 返回即进程收尾；不注册 atexit、不显式释放——随进程终止）
```

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| BuildEngineConfig 失败（平台参数非法/缺失必填项） | 平台原生输出（stderr/OS Log）+ 以 APP-3 预定义失败码直接退出（等价 ExitCode=3 透传语义） | 无（引擎未启动，无降级面；与父详设 §5"阶段 0~2 唯一无降级段"一致） |
| 队列未就绪期事件到达（EngineMain 返回前后的窗口） | 丢弃 + 平台原生输出告警（文档化：关闭事件晚于 EngineMain 返回 = OS 默认行为） | 文档化 |
| 平台回调内异常（NSException / Java 异常） | **不捕获**，交 OS 默认崩溃处理（与父详设 Fatal 崩溃路径不经 App 口径一致） | — |
| 参数超长 / 编码异常（>64KB、非 UTF-8 字节串） | 截断/替换为安全字节串后透传（APP-2 初检兜底，本叶不做合法性判断） | — |
| 入队失败（队列满，理论不可达） | 返回 false 记入平台原生告警计数，**不重试不阻塞** | 文档化 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 入口启动开销 | ≤5ms（参数收集 + 两次转调累计） | 不计入父详设 §6 装配 ≤800ms 预算（其口径不含薄壳参数收集） |
| 事件入队转发 | ≤0.1ms/次 | O(1) 入队，无锁争用敏感路径 |
| 复杂度 | 全部 O(1) | 无循环、无容器遍历 |
| 内存 | 零堆分配 | Tag=Temp 继承 App（P2-5 / MEM-R01 口径）；argv 透传不复制 |

**热点**：无（薄壳无稳态路径）。
**压测验收**：5 平台入口冒烟（父详设 §8）；64KB 参数上限注入不崩溃；每平台入口 ≤40 行 + 零平台宏构建期断言。

## 7. 序列化/持久化规则

无。平台参数为进程输入原样透传；Android Intent extras / iOS Info.plist 注入键的映射规则为 internal 文档化约定（无兼容承诺）；清单与命令行的持久化语义归 APP-2（父详设 §7）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 5 平台参数收集冒烟（各平台至少 1 例真实入口路径）；ExitCode 0/1 透传正确性；生命周期事件入队后 APP-4 可消费 |
| 边界 | 空参数列表；64KB 超长参数；UTF-8/宽字符/含空格路径；同一平台回调连续触发 10 次（入队不丢失不乱序） |
| 异常 | BuildEngineConfig 失败 → 失败码退出；队列未就绪事件丢弃 + 告警输出断言；入队返回 false 路径 |
| 并发 | 平台回调线程与主线程并发入队无竞态（队列线程安全断言）；回调立即返回时序断言（回调内耗时 ≤0.1ms 打点） |
| 合规 | **源码零平台宏扫描**（`#if OS_` 命中数应为零——APP-DEP-R03-1）；每平台入口 ≤40 行断言；RAHI / GetNativeHandle / 下游模块公共 API 符号零引用扫描；叶子头 include 白名单核对（仅 engine_config.h / engine_main.h / Core 平台原语） |

## 9. 待权衡候选方案清单

| # | 决策点 | 候选方案 | 说明 |
|---|---|---|---|
| APP-1-T1 | 早期生命周期事件处置（EngineMain 尚未消费队列前到达的 AppSuspended 等，如 Android 启动瞬间切后台） | A=丢弃+告警（当前默认，最小面）／B=静态小环形缓冲，EngineMain 接管后重放 | 建议 A；移动端实机观察丢失频率后复议（提交 guardian 收集） |
| APP-1-T2 | Android 原生入口形态（NativeActivity 纯 C 入口 vs Java Activity 桥接文件的仓归属） | A=NativeActivity（引擎仓内闭环）／B=Java 桥接文件归打包仓 | 影响打包工具链边界（与 AP-ARB-3 归属问题同域）；M7 移动端接入前裁决（提交 guardian 收集） |
