# Core/runtime 叶子详细设计（L1-10 生命周期骨架）

> 文档版本：v1.2（2026-11-29 架构收口修订批：§4.3 关停 jobs 两段 join 语义修订——detach 废止、进程级终止兜底；**用户直接授权修订批，待 guardian 事后复核**；v1.1 = 2026-11-28 批次 2 UE 对标放行回填 RT-4）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成；2026-11-29 架构收口修订批经用户直接授权落笔，guardian 事后制衡复核
> 父详设：docs/core_module_detailed_design.md v1.1（映射小节：§2.6 BeginFrame/FrameTime、§4.1、§4.2、§4.3、§4.4 样例验证归属、§5.1 未知异常逃逸行、§6 0.2ms 帧预算、C-ARB-3 / C-ARB-6）
> 拆分文档：docs/core/split_L1.md（L1-10；§3 拓扑序末位，全 Core 唯一广依赖叶）
> 行数预算：≈300 业务 C++ 行（≤500 规约内，无豁免）
> 模板结构：遵循 docs/editor_module_detailed_design.md §0~§9

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版详设，提交 guardian 校验：全 Core 唯一广依赖叶（依赖全部 9 叶，无反向边）、唯一 Fatal 路径、0.2ms 帧预算切分表、单帧 ≤1000 事件告警落位、C-ARB-3 catch-all / C-ARB-6 ioThreadQuota 落位 |
| 回填 | 已放行注记 | 批次 2 叶子评审 UE 对标（2026-11-28）：RT-4 落定 A（四大入口最小 catch-all），与 jobs 叶 JB-6 及 C-ARB-3 口径统一 UE 方向（-fno-exceptions 收紧、UE check 直接 crash 无逐点包边界），见 §4.4/§9 标注；工单包 1~5 相关内容不触碰 |

---

## 1. 模块定位与边界

### 1.1 做什么（唯一职责）
- **Core 编排唯一落点**：Core::Init(EngineConfig) / Core::Shutdown（各子系统启动/关停序列编排）；
- BeginFrame / EndFrame：S0 事件派发调用点（eventbus::DispatchPending）、timeScale 更新、各线程 FrameArena.Reset 触发、打点缓冲换页触发；
- FrameTime 产出（v1-frozen 类型归属本叶）；
- **公共边界 catch-all**（API-R04）：**仅四大入口（Init/BeginFrame/EndFrame/Shutdown）最小 catch-all**（RT-4 已放行 A 口径）——拦截逃逸异常 → Fatal 日志 → 崩溃报告（-fno-exceptions 平台以错误码路径编译验证，C-ARB-3）；
- **单帧 ≤1000 事件告警**（自 eventbus 上移至此，防 eventbus→diag 成环，split L1-10）。

### 1.2 明确不做什么（边界裁剪）
- **不实现**任何子系统逻辑（纯编排调用，全部逻辑归 9 叶）；
- **禁止引入第二个 Fatal 路径**：唯一允许的 Fatal = 基础设施不可用（Core::Init 失败，父 §4.1，split 特化禁令）；
- **不做**窗口创建（App 装配期经 platform 叶 API 完成）；
- **不做**帧调度策略决策（超时重试等由调用方模块自行决定）；
- **不做**逐子系统编排调用点的 catch-all 包边界（RT-4 已放行 A 口径：UE check 直接 crash 无逐点包边界，编排调用点不逐点包裹）；
- 其余 9 叶**禁止反向依赖本叶**（唯一方向：runtime→各叶）。

### 1.3 依赖上下（split §3 拓扑序末位）
- **允许依赖**：模块内**全部 9 叶**（base_types/memory/containers/chan/eventbus/binser/platform/diag/jobs——**全 Core 唯一允许广依赖的叶子**）；外部仅 C++ 标准库；
- **禁止依赖**：任何其他引擎模块（DEP-R01：Core→\* banned，含 Profiler）；
- **被依赖**：无 Core 内叶；模块级被 App 依赖（App→Core 合法边，非本叶内部事项）。

---

## 2. 对外公开 API 契约

> 记法：伪签名（签名级占位，零实现代码）；线程标注遵循 THR-R01；FrameTime v1-frozen、EngineConfig 字段 v1-evolving（只增）。

```
type EngineConfig {                              // C-ARB-6 配额声明宿主
  u32 workerCount                                // Job worker 数
  ArenaSizes arenaSizes                          // 各线程 FrameArena 容量
  LogLevel logLevel
  AllocProfile allocProfile
  u32 ioThreadQuota                              // IO 线程配额（资源模块自建 IO 线程时读取，
                                                 //  Core 不感知下游模块——C-ARB-6 放行口径）
}

fn Core::Init(EngineConfig) -> Result<void>      // [Game，装配期]；失败 = 基础设施不可用（唯一 Fatal 路径）
fn Core::Shutdown() -> void                      // [Game，THR-R09 Core 段]

type FrameTime { u64 frameIndex; f64 deltaSeconds; f64 unscaledDelta; f32 timeScale; f64 elapsedTime }   // v1-frozen
fn BeginFrame() -> FrameTime                     // [Game]；含 S0 事件派发与告警判定（§4.2）
fn EndFrame() -> void                            // [Game]；Arena.Reset 触发与换页触发的编排点
```

**初始化预算**：Core::Init 同步完成，<50ms（父 §4.1 等待点声明）。
**错误码**：Init 失败逐子系统归因（Core 段 0x0001_xxxx：分配器/线程/总线初始化失败归因到叶）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- EngineConfig：纯值 POD（无指针）；Init 后由本叶持有副本，v1-evolving 只增；
- FrameTime：值类型，v1-frozen 布局（父 §2.6）；
- 全局生命周期状态：Init 前所有 Core 子系统不可用（调用即 DEBUG 断言）；Shutdown 后不可用；
- **指针/引用约束**：本叶不持有任何下游内部指针（仅编排调用）；FrameTime 值传递；EngineConfig 禁止携带回调（避免装配期反转依赖）。

---

## 4. 关键时序流程

### 4.1 初始化（父 §4.1 编排归属）
```
App → Core::Init(EngineConfig)
  ├─ base_types：日志后端就绪（logLevel）
  ├─ diag：应急储备租借（memory::ReserveEmergency）→ CrashReporterInstall（先于 jobs，覆盖 worker 崩溃）
  ├─ memory：GeneralHeap 就绪（allocProfile）；各线程 FrameArena 惰性创建（arenaSizes）
  ├─ platform：Paths 惰性定位（EngineRoot 等）；时钟基元无状态
  ├─ eventbus：注册表清空 → 注册内置事件（WindowSizeChanged 等）
  ├─ jobs：JobInit(workerCount)——创建 WorkerCount-1 工作线程（THR-R06 白名单内执行）
  └─ 返回 Result<void>；任一子系统失败 = 基础设施不可用 → App 直接退出（唯一 Fatal 路径）
等待点：无（同步完成，<50ms）
```
> 注：窗口创建由 App 装配期经 platform API 完成，不在 Core::Init 内（§1.2）。

### 4.2 每帧更新（父 §4.2，[Game] 主线程驱动）
```
BeginFrame() → FrameTime
  ├─ [同步点 S0] DispatchPending()：派发上一帧累积的跨线程 Publish（eventbus 语义）
  │   └─ 返回计数 > 1000 → 单帧事件告警（Warn + 性能面板信号；阈值判定落本叶）
  ├─ 更新 timeScale/delta → FrameTime 返回 App → 各模块以其为输入开始更新
帧末: EndFrame()
  ├─ 各线程 FrameArena.Reset()（各线程自触发本线程 Arena；本叶仅编排 Game 线程项）
  ├─ diag 打点缓冲换页触发
  └─ （平台事件泵由 App 驱动，非本叶职责）
```

### 4.3 关停（父 §4.3 编排归属；v1.1 修订——detach 不构成线程退出证明，2026-11-29 收口修订）
```
App → Core::Shutdown()
  ├─ jobs：两段有界 join（第一段 5s：等待全部活动 Job → 超时项 Cancelled 广播；
  │   第二段 2s：join 全部 worker → **成功 = 线程退出唯一证明** → 继续后续步；
  │   **失败（仍有 worker 未退出）→ 本叶不再返回**：记 Fatal 日志 → 调用 platform 叶
  │   ProcessTerminate(3) 进程级终止（App §4.5 登记的唯一入口调用方之一）——
  │   取代 v1.0/v1.1 原"2s → detach + Fatal 日志"表述：detach 后线程仍在运行，
  │   继续析构 eventbus/memory/diag 与其构成数据竞态，且日志非退出证明）
  ├─ eventbus：拒绝新订阅 → 清空队列（仅 jobs join 确认后执行）
  ├─ base_types：日志 flush；diag 打点缓冲落盘（若启用导出）
  ├─ memory：分配器自检（MemTag 逐项残留 → 非零残留 Error 日志，不阻塞退出）
  └─ diag：CrashReporterShutdown（最后卸载信号处理器）
```
> App 外层等待预算（APP-3 每段 5s）覆盖 Core::Shutdown 全程（jobs 内部 5s+2s 两段计为其段内实现，外层预算不变）；内部预算超限在外层预算耗尽前触发终止兜底，两层预算不冲突。

### 4.4 公共边界 catch-all（C-ARB-3 落位；RT-4 已放行 A 口径）
- **四大入口最小 catch-all**（Init/BeginFrame/EndFrame/Shutdown——RT-4 已放行 A）：仅此四处为公共边界 catch-all 拦截点，拦截未知异常逃逸 → Fatal 日志 → 崩溃报告（diag SIGABRT 管线承接）；
- **UE 方向口径统一（C-ARB-3 放行）**：UE 引擎代码全平台 `-fno-exceptions`（错误走 check/ensure/返回值，第三方局部豁免），UE check 直接 crash、无逐点包边界——本仓方向 = 桌面收紧为强制（兼容性收紧，C-ARB-3 放行），编排调用点不做逐点 catch-all 包边界（与 jobs 叶 JB-6 错误码通道口径统一）；
- `-fno-exceptions` 平台（UE 口径为全平台强制方向；本仓当前 iOS/Android 强制、桌面随收紧路线过渡）：以错误码路径编译验证（CI 门禁，见 §8）。

---

## 5. 异常失败路径、降级策略

| 失败 | 处理 | 降级/隔离 |
|---|---|---|
| Core::Init 子系统失败 | 逐叶归因错误码 → 返回 Err；已启动子系统逆序回滚 Shutdown | App 直接退出（**唯一 Fatal 路径**） |
| 未知异常逃逸到 Core 边界 | 四大入口最小 catch-all 拦截（RT-4 已放行 A 口径）→ Fatal 日志 → 崩溃报告 → abort（API-R04） | -fno-exceptions 平台编译期验证（C-ARB-3 UE 收紧口径） |
| 单帧事件 >1000 | Warn + 性能面板红色信号（阈值判定落本叶，日志经 base_types） | 非阻断；事件风暴由上游发布方治理 |
| BeginFrame 前调用（未 Init） | DEBUG 断言；RELEASE 未定义（契约文档化） | — |
| EndFrame 中 Arena.Reset 异常 | Error 日志（回收失败计入 memory 自检） | 不阻断帧推进 |
| 重复 Init / Shutdown 后再 Shutdown | DEBUG 断言 / 幂等安全 | — |

---

## 6. 性能预算、复杂度、热点、压测指标

**0.2ms Core 帧预算切分表（继承父 §6，逐叶分配）**：

| 叶 | 每帧固定开销份额 | 说明 |
|---|---|---|
| runtime | ≤0.05ms | BeginFrame/EndFrame 编排本体（S0 调用、timeScale、Reset/换页触发） |
| eventbus | ≤0.15ms | S0 派发（1 万订阅 <0.15ms 口径，含于 0.2ms 总账） |
| memory | ≈0 | Arena.Reset 常态 O(1)（溢出=0 时） |
| diag | ≈0 | 打点缓冲换页常态 O(页数)≈0 |
| base_types / chan / containers / binser / platform / jobs | 0 | 无每帧固定路径（Submit/Wait 为调用点开销，另行记账） |

| 项 | 预算 | 依据（父 §4.1/§6） |
|---|---|---|
| Core::Init | <50ms 同步完成 | 父 §4.1 等待点 |
| Core::Shutdown | 有界（jobs 5s+2s 上限 + 其余秒级内） | 父 §4.3 |
| 复杂度 | 编排为 O(子叶数) 调用序列，无内部算法热点 | — |
| 压测验收 | 帧预算切分表逐项基准；Init/Shutdown 100 次循环无泄漏（Tag 守恒+残留自检零输出） | — |

---

## 7. 序列化/持久化规则

- **不涉及**。Core 无自有持久化格式；EngineConfig 来源（配置文件解析）归 App 装配层；打点落盘为 diag internal 诊断产物。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Init→BeginFrame/EndFrame×N→Shutdown 全序列；FrameTime 字段单调性；timeScale 更新生效 |
| 边界 | workerCount=1（零额外 worker）；arenaSizes 极小值（溢出降级联动）；ioThreadQuota 透传；Init 失败逐叶归因错误码 |
| 异常 | Init 失败回滚（已启动子系统逆序 Shutdown）；重复 Init 拒绝；Shutdown 幂等；未 Init 调用 BeginFrame 断言 |
| 异常 | catch-all：注入异常逃逸至四大入口 → Fatal+崩溃报告管线触发（RT-4 已放行 A 口径）；**-fno-exceptions 平台错误码路径编译验证（CI 门禁用例，C-ARB-3 UE 收紧口径）** |
| 并发 | S0 派发与 worker 线程 Publish 并发（THR-R02 用例联测 eventbus）；EndFrame 与 worker Arena.Reset 并发安全 |
| 告警 | 单帧 1000 事件阈值触发/不触发边界；连续多帧告警去抖 |
| 编排顺序 | Init 顺序依赖（diag 安装先于 jobs 启动——worker 崩溃覆盖用例，与 diag 叶联测）；Shutdown 逆序（CrashReporter 最后卸载） |
| 性能 | 0.2ms 帧预算切分表逐项基准；Init <50ms |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 备注 |
|---|---|---|---|
| RT-1 | EndFrame 各线程 Arena.Reset 触发机制 | A=各线程自触发（worker 收尾自 Reset，本叶仅 Game 线程项）vs B=集中编排（本叶逐线程通知，需跨线程信令） | A 契合单线程 Arena 所有权；B 集中可控；**未落定，维持待权衡** |
| RT-2 | 单帧 ≤1000 事件告警阈值可配置性 | A=固定 1000（父口径）vs B=EngineConfig v1-evolving 扩展字段 | 扩展须登记字段变更；**未落定，维持待权衡** |
| RT-3 | Init 子系统启动顺序最小可依赖序 | A=当前顺序（diag 先于 jobs）vs B=diag 简化安装（仅 Game 线程覆盖，worker 崩溃降级为无报告） | 与 DG 组崩溃覆盖权衡联动；**未落定，维持待权衡** |
| RT-4 | catch-all 边界粒度 | A=仅四大入口（Init/BeginFrame/EndFrame/Shutdown）vs B=逐子系统编排调用点包边界 | **已放行（2026-11-28 批次 2 叶子评审 UE 对标）：落定 A——四大入口最小 catch-all**；UE 口径统一：UE check 直接 crash 无逐点包边界（B 归因更细但违背 UE 方向，编排开销与代码面增加，不采纳）；与 jobs 叶 JB-6（错误码通道）及 C-ARB-3（-fno-exceptions 收紧方向）口径统一 |
| RT-5 | Init 失败回滚深度 | A=逆序全量回滚后返回 Err vs B=快速失败（残留由进程退出兜底） | 影响 App 侧重试可行性；**未落定，维持待权衡** |
| RT-6 | -fno-exceptions 错误码路径 CI 门禁形式 | A=编译验证（仅确认可编译）vs B=运行时注入用例（错误码路径行为验证） | C-ARB-3 口径下的验证深度；**未落定，维持待权衡** |
