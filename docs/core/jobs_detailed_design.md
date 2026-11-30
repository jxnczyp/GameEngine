# Core/jobs 叶子详细设计（L1-6 任务系统，拆分豁免叶）

> 文档版本：v1.2（2026-11-29 架构收口修订批：§4.4 关停第二段 join 失败处置——detach 废止、进程级终止兜底 ProcessTerminate(3)；**用户直接授权修订批，待 guardian 事后复核**；v1.1 = 2026-11-28 批次 2 UE 对标放行回填 JB-6）　评审状态：**已冻结落卷（2026-11-29）**；本次修订经用户直接授权落笔，guardian 事后制衡复核
> 父详设：docs/core_module_detailed_design.md v1.1（映射小节：§2.7、§4.1 Job 启动、§4.3 关停序列、§4.4 fork/join 样例、§5.1 死锁嫌疑/watchdog、§8 Job 行）
> 拆分文档：docs/core/split_L1.md（L1-6；§3 拓扑序第 6 位，与 diag 并行层）
> 行数预算：≈520 业务 C++ 行（超 500 上限，走拆分豁免——见 §0 豁免登记条款）
> 模板结构：遵循 docs/editor_module_detailed_design.md §0~§9

## 0. 评审记录与豁免登记条款

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版详设；提交 guardian 校验：THR-R06 线程创建白名单唯一落位、C-ARB-1 无完成回调契约、watchdog+关停不外置（备选切割线已否决）、豁免复核条款 |
| 回填 | 已放行注记 | 批次 2 叶子评审 UE 对标（2026-11-28）：JB-6 落定（异常支持范围 = 错误码通道），与 runtime 叶 RT-4 及 C-ARB-3 口径统一 UE 方向（-fno-exceptions 收紧、UE check 直接 crash 无逐点包边界），见 §5/§9 标注；工单包 1~5 相关内容不触碰 |

**豁免登记条款（expires_at_milestone = 精细设计复核；本详设即复核载体）**：
- 本叶预估 ≈520 业务 C++ 行，超 500 上限 ≈4%，拆分仲裁已批准豁免；
- 豁免有效期至里程碑"**精细设计复核**"——**本文档即复核载体**：若本详设的实施口径实测可将业务代码压回 ≤500 行（如模板化去重、调度器与依赖计数合并实现），**或** §1.4 共享状态论证被推翻（watchdog/统计实际可无共享切割），则**豁免失效**，须回拆分文档补第二层下钻（split_L2）；
- 实施阶段须在叶内登记实测行数对账（≤500 或豁免维持论证），随本评审闭环；
- **备选切割线（watchdog+关停序列外置 ≈-60 行，代价：新增 jobs→runtime 内部回调边）已在拆分仲裁中否决**——watchdog 与关停序列保留在本叶，本文档不再列为候选方案。

---

## 1. 模块定位与边界

### 1.1 做什么（唯一职责）
- **Job System 全量**：Submit / Wait / WaitAll / JobHandle / JobContext（fork/join，深度上限 64）；JobQueue（Parallel 帧内短任务 / Background 后台长任务）工作线程池；依赖计数调度；
- **watchdog**：10s 无进展依赖环检测（计时用 platform 叶单调时钟——jobs→platform 单向边，platform 不依赖 jobs）；
- **关停序列**：两段有界 join（§4.4）；
- "无完成回调"契约 = **C-ARB-1 放行落点**（回调 = 提交后续 Job，本叶禁止提供完成回调接口）；
- `src/core/jobs/` 为 **THR-R06 线程创建白名单**（worker 线程仅在本目录创建）。

### 1.2 明确不做什么（边界裁剪）
- **不创建**非本叶授权线程；**Job 内禁止创建线程**（THR-R06）；
- **不感知下游模块 IO 线程**：C-ARB-6 口径——IO 线程由资源模块自建，本叶仅通过 EngineConfig.ioThreadQuota 配额声明间接配合（配额字段宿主在 runtime 叶）；
- **不提供**完成回调接口（C-ARB-1）；**Job 回调内禁止阻塞等待未提交依赖**（死锁 = 违规断言）；
- **不含**事件投递（Job 侧结果传递经句柄依赖链，不经 eventbus）；
- **不含**异常通道（JB-6 已放行口径：本叶异常支持范围 = 错误码返回通道；Job 边界不引入 try/catch 包边界——见 §5）；
- Wait timeout_ms **必填参数（无默认值）= THR-R08 禁无界等待冻结语义，唯一归属本叶**。

### 1.3 依赖上下（split §3 拓扑序第 6 位）
- **允许依赖**：模块内 chan（任务队列载体）、memory、base_types、platform（单调时钟，watchdog 计时，单向）；外部仅 C++ 标准库；
- **禁止依赖**：runtime（拓扑序末位，反向成环）；diag 及任何其他引擎模块（DEP-R01）；
- **被依赖**：runtime（允许，单向）。

### 1.4 共享状态论证（豁免维持依据）
调度器、依赖计数、worker 线程集、watchdog 共享**同一份任务图与队列内部状态**：watchdog 需读依赖计数原子与等待队列、关停序列需遍历线程集与任务图、Submit 热路径与调度循环共享游标——强行切割（如 watchdog 外置）将扩大跨叶共享可变状态面并违反 THR-R03 精神。本论证随豁免复核条款（§0）接受实测推翻。

---

## 2. 对外公开 API 契约

> 记法：伪签名（签名级占位，零实现代码）；Submit/Wait 语义 v1-frozen、API 扩展 v1-evolving（父 §2.12）。

```
enum JobQueue : u8 { Parallel, Background }      // Parallel: 帧内短任务; Background: 后台长任务
                                                 // 与 RAHI GPU QueueType 同名异义，故命名 JobQueue
type JobHandle { u32 id; u32 gen }               // 复用 Handle 语义（base_types Handle 族口径）
type JobDesc { fn: Fn<void(JobContext&)>; deps: span<JobHandle>; queue: JobQueue; tag: string_view }

fn Submit(JobDesc) -> JobHandle                  // [Any]；O(1)
fn Wait(JobHandle, timeout_ms: u32) -> ErrorCode // [Any]；timeout_ms 必填（无默认值，THR-R08）；
                                                 //  超时返回 Timeout（父 §2.2 通用段 0x0001_0003）
fn WaitAll(span<JobHandle>, timeout_ms) -> ErrorCode
fn WorkerCount() -> u32                          // 启动时确定
fn IsInWorkerThread() -> bool                    // Job 内嵌套 Wait 合法性检查用

type JobContext {                                // 仅回调期间有效（返回后失效）
  fn Sub(JobDesc) -> JobHandle                   // 子任务 fork/join；深度上限 64
  fn ShouldCancel() -> bool
}
```

**线程约束**：Submit/Wait [Any]；JobContext 仅回调线程内使用；worker 线程创建仅限本目录（THR-R06）。
**错误码**：Timeout（0x0001_0003）/ Cancelled（0x0001_0004）/ InternalFatal（0x0001_0009，**Job 内失败标记——JB-6 已放行：经错误码通道传递（回调返回码/失败标志位落 JobHandle 状态），非异常捕获通道**）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- 任务图节点：JobHandle（复用代际语义）→ 节点（回调、依赖计数原子、状态）；节点由内部池持有（Tag=Temp 记账，父 §6 Job 常驻 ≤8MB）；
- worker 局部结构：每 worker 本地队列（chan SPSC 承载候选）+ 全局并行队列（chan MPSC 承载候选，见 §9 JB-1）；
- JobContext 生命周期：回调调用期间有效，返回即失效（禁止缓存 Context 引用逃逸出回调）；
- 失败状态传递：JobHandle 状态位（失败码/Cancelled）为错误码通道载体（JB-6 已放行口径），无异常对象跨边界传递；
- **指针/引用约束**：JobDesc 的 deps span 仅 Submit 调用期有效（值拷贝进节点）；回调签名收 JobContext&，禁止逃逸；无完成回调 → 结果传递一律经依赖句柄链（C-ARB-1 契约）；Job tag 为 string_view 仅诊断用，不持久化。

---

## 4. 关键时序流程

### 4.1 启动（runtime Core::Init 编排调用本叶启动原语）
```
JobInit(workerCount) → 创建 WorkerCount-1 个工作线程（THR-R06 白名单内，本目录执行）
  → 每 worker 领取线程本地 FrameArena（memory 叶惰性创建）
  → watchdog 启动（platform::NowSeconds 单调时钟计时）
```

### 4.2 fork/join 样例（父 §4.4 归属验证）
```
Game: h1 = Submit({任务A, deps:{}, Parallel}) → h2 = Submit({任务B, deps:{h1}})
Game: Wait(h2, timeout=8ms)                    // 帧内等待点；超时 → 下一帧重试（调用方策略）
Worker(任务A 完成) → 自动释放 h1 依赖 → 调度任务B；依赖次序由依赖计数保证
```

### 4.3 watchdog 周期
- 周期检测：10s 无进展的依赖环 → 记 Fatal 日志 + 强制打破等待（相关句柄标记 Cancelled），不进程级 panic（父 §5.1）。

### 4.4 关停（父 §4.3 Core 段，本叶执行；v1.2 修订——detach 废止，2026-11-29 收口修订）
```
Shutdown（runtime 编排调用）：
  第一段：等待全部活动 Job（有界超时 5s）
  → 超时项强制标记 Cancelled → 取消信号广播（取消标志不构成线程退出证明）
  → 第二段：有界 join（2s）→ 全部 worker join 成功 = 退出唯一证明 → 返回成功
  → 失败（仍有 worker 未退出）→ 本叶不提供 detach 兜底（v1.1 原"detach + Fatal 日志，
    其 JobContext 不再被触碰"表述废止：detach 后线程仍在运行，继续析构与其构成竞态，
    且 Fatal 日志非退出证明）→ 记 Fatal 日志 → 上报 runtime（编排层）→
    调用进程级终止路径 ProcessTerminate(3)（App §4.5 登记；Core::Shutdown 内执行）——
    worker 持有的队列/节点池/线程局部 Arena 全部交 OS 回收，永不销毁
```

---

## 5. 异常失败路径、降级策略

| 失败 | 处理 | 降级/隔离 |
|---|---|---|
| Wait 超时 | 返回 Timeout，Job 继续运行（不取消） | 调用方策略（下一帧重试等）；THR-R08 禁无界由签名强制 |
| 死锁嫌疑（watchdog 10s） | Fatal 日志 + 强制打破（句柄标记 Cancelled） | 不进程级 panic |
| Job 内嵌套 Wait 死锁 | IsInWorkerThread 检查 + 回调内阻塞未提交依赖 = 违规断言（DEBUG）；RELEASE 依赖 watchdog 兜底 | — |
| fork 深度超 64 | JobContext::Sub 返回失败/DEBUG 断言 | 调用方拆分任务 |
| Job 内失败（**JB-6 已放行：异常支持范围 = 错误码通道**） | 回调错误码/失败标志位落 JobHandle 状态 → Wait 返回 InternalFatal（不进程级传播，父 §5.2 语义承接）；**Job 边界不设 try/catch 包边界**（UE check 直接 crash 口径：-fno-exceptions 下无异常面，桌面异常构建亦不逐点包裹——与 runtime RT-4 四大入口最小 catch-all 分工，进程级兜底归 runtime） | — |
| Background 任务未完成即关停 | 关停两段序列（§4.4）；第二段 join 全部成功方返回；join 失败 → Fatal 日志 + 进程级终止兜底（ProcessTerminate(3)，App §4.5——v1.2 修订：detach 残留表述废止，detach/Cancelled 标志/Fatal 日志均非线程退出证明） | 进程退出兜底（终止路径 OS 回收，永不析构残留上下文） |
| 提交时关停中 | Submit 返回 Null 句柄 + Warn | — |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据（父 §6） |
|---|---|---|
| Submit / Wait | O(1)；Wait 忙等上限 64µs 后转阻塞 | 父 §6 |
| Job 系统常驻内存 | ≤8MB（队列+上下文，worker≤16 核假设） | 父 §6 |
| 本叶每帧固定开销 | 0（编排面；Submit/Wait 为调用点开销，不计入 0.2ms 帧预算固定项） | — |
| 压测验收 | 4 线程 fork/join 往返 <10µs（父 §6 M0 验收）；深度上限/依赖环/超时语义用例全绿（父 §8 Job 行） | — |

**热点函数**：Submit 入队（chan MPSC 承载）、依赖计数原子递减调度路径。

---

## 7. 序列化/持久化规则

- **不涉及**。任务图/句柄均为运行时结构；tag string_view 仅诊断不持久化。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Submit/Wait/WaitAll 往返；fork/join 深度内多层嵌套；Parallel 与 Background 双队列隔离；ShouldCancel 生效 |
| 边界 | fork 深度恰 64/超 64；deps 空集与多依赖汇聚；Wait timeout=0（立即判定）；WorkerCount 边界（1 核 = 0 额外 worker） |
| 异常 | Wait 超时语义（父 §8）；依赖环检测（watchdog 触发→Cancelled）；嵌套 Wait 死锁用例；Job 内失败 → 错误码通道落 JobHandle → Wait InternalFatal 不进程级传播（JB-6 已放行口径：无异常面依赖） |
| 并发 | 4 线程 fork/join 往返 <10µs 基准；高并发 Submit（8 线程 × 10^6）无丢失；关停两段序列（有任务运行中关停；超时项 Cancelled 广播；第二段 join 失败 → 进程级终止兜底断言——v1.2 修订，无 detach 路径） |
| 契约 | Job 内创建线程 DEBUG 断言（THR-R06）；Wait 无默认参数（签名级编译验证）；无完成回调接口（符号扫描零导出，C-ARB-1）；Job 边界无 try/catch 包边界扫描（JB-6 已放行，-fno-exceptions 编译验证联动） |
| 豁免复核 | 实施阶段行数对账登记（≤500 或豁免维持论证，随 §0 条款闭环）——工程验收项，非运行时用例 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 备注 |
|---|---|---|---|
| JB-1 | 队列承载结构 | A=work-stealing（worker 本地双端队列 + 窃取）vs B=全局 MPSC 队列 + 每 worker 本地 SPSC 混合 | 影响调度热点与 chan 叶承载复用口径；**未落定，维持待权衡** |
| JB-2 | Wait 忙等上限（64µs） | A=固定 64µs（父 §6 口径）vs B=EngineConfig 可配 | 参数进 runtime v1-evolving 字段需登记；**未落定，维持待权衡** |
| JB-3 | Background 队列 worker 归属 | A=共享 worker 集（队列优先级区分）vs B=独立 worker 子集（隔离但常驻成本升） | 8MB 常驻预算约束下的取舍；**未落定，维持待权衡** |
| JB-4 | watchdog 周期（10s）可配置性 | A=固定 10s vs B=EngineConfig 可配 | 同 JB-2 口径；**未落定，维持待权衡** |
| JB-5 | 依赖计数实现 | A=节点内原子计数（细粒度）vs B=集中调度器轮询（粗粒度，免原子争用） | 影响 <10µs 往返预算；**未落定，维持待权衡** |
| JB-6 | Job 内异常支持范围 | A=仅异常构建可用（父 §5.2 口径）vs B=错误码返回通道替代 | **已放行（2026-11-28 批次 2 叶子评审 UE 对标）：落定 B——本叶异常支持范围 = 错误码通道**（回调错误码/失败标志位 → JobHandle 状态 → Wait 返回 InternalFatal；Job 边界不设 try/catch 包边界）。与 C-ARB-3 UE 口径统一：UE 引擎全平台 `-fno-exceptions`（错误走 check/返回值），本仓方向 = 桌面收紧为强制（兼容性收紧，C-ARB-3 放行）；与 runtime 叶 RT-4（四大入口最小 catch-all）分工统一：逐点包边界不做，UE check 直接 crash 无逐点包边界，进程级兜底仅 runtime 四大入口 |
