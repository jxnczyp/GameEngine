# Core/memory 叶子详细设计（L1-2 分配器族）

> 文档版本：v1.1（2026-11-28 批次 2 叶子评审 UE 对标放行项回填：MEM-3）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：docs/core_module_detailed_design.md v1.1（映射小节：§2.3、§3.3、§4.1 分配器族就绪、§4.3 残留自检、§5.1 MemAlloc 失败/Arena 溢出降级、C-ARB-2 放行落点）
> 拆分文档：docs/core/split_L1.md（L1-2；§3 拓扑序第 2 位）
> 行数预算：≈470 业务 C++ 行（≤500 规约内，无豁免）
> 模板结构：遵循 docs/editor_module_detailed_design.md §0~§9

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版详设，提交 guardian 校验：MEM-R01 白名单唯一落位（new/delete 直呼仅限 `src/core/memory/`）、C-ARB-2 溢出降级语义落位、Tag 记账无旁路 |
| 回填 | 已放行注记 | 批次 2 叶子评审 UE 对标（2026-11-28）：MEM-3 落定推荐 B（Init 预扣固化分区，UE 崩溃路径零分配口径），与 diag 叶 DG-5 同点收口，两叶接口时序契约一并写定（§2 internal ReserveEmergency 注记 + §4.1 时序）；BT-3（MemTag 扩展位）属工单包 1 待人工，本版不触碰 |

---

## 1. 模块定位与边界

### 1.1 做什么（唯一职责）
- **分配器族唯一定义点**：MemAlloc / MemFree / MemQueryStats / MemStats（Tag 记账）、GeneralHeap（含 16MB 应急储备）、FrameArena（bump + SavePoint + 溢出链表降级）、PoolAllocator\<T\>；
- Arena 溢出降级到 GeneralHeap（C-ARB-2 放行口径）**仅本叶有权执行**；
- 应急储备分区于 GeneralHeapInit **Init 期预扣固化**（MEM-3 已放行口径）——崩溃路径租借零分配；
- `src/core/memory/` 为 MEM-R01 白名单：引擎内 `new/delete` 直呼**仅允许本目录**实现内部使用。

### 1.2 明确不做什么（边界裁剪）
- **不含** MemTag 枚举定义（归 base_types 叶，本叶只消费）；
- **不含**容器类型（containers 叶绑定本叶 allocator API）；
- **不含**跨线程通道/队列（归 chan 叶）；
- **不含**内存预算仲裁逻辑（MEM-R05 稳态 0 分配的守约检查由各模块自查 + diag/runtime 观测口径，本叶仅提供统计）；
- 禁止在本叶之外出现 Tag 记账旁路（split 特化禁令）。

### 1.3 依赖上下（split §3 拓扑序第 2 位）
- **允许依赖**：模块内 base_types（MemTag 枚举 / Log）；外部仅 C++ 标准库；
- **禁止依赖**：containers/chan/eventbus/binser/platform/diag/jobs/runtime（反向即成环）；任何其他引擎模块（DEP-R01）；
- **被依赖**：containers、chan、eventbus、binser、platform、diag、jobs、runtime（允许，单向）；溢出统计的打点消费由 diag 轮询（diag→memory 合法方向）。

---

## 2. 对外公开 API 契约

> 记法：伪签名（签名级占位，零实现代码）；线程标注遵循 THR-R01。

```
fn MemAlloc(size, align, MemTag) -> void*        // [Any]；失败返回 nullptr（不抛不 panic，§5.1）
fn MemFree(void*)                                // [Any]；O(1)
fn MemQueryStats(MemTag) -> MemStats             // [Any]；O(tag 数) 恒定
type MemStats { u64 liveBytes; u64 liveCount; u64 allocRatePerSec; u64 peakBytes }   // v1-evolving 字段
fn QueryArenaOverflowStats() -> ArenaOverflowStats  // [Any]；溢出计数/累计字节（diag 打点轮询入口，
                                                    //  免除 memory→diag 反向边）

type FrameArena                                  // [Game]（或绑定创建线程，单线程约束）
  fn Init(capacity_bytes)                        // [创建线程]
  fn Shutdown()                                  // [创建线程]；前后两端显式
  fn Alloc(size, align) -> void*                 // O(1) bump；容量耗尽 → 报警 + 溢出链表转 GeneralHeap
                                                 //  （Tag=PerFrame；C-ARB-2 放行落点）
  fn Reset()                                     // O(1) + O(溢出项数)：复位指针并统一 MemFree 回收溢出项；
                                                 //  禁止跨帧持有（MEM-R02）
  fn SavePoint() / RestoreTo(SavePoint)          // O(1) 栈式回滚

type PoolAllocator<T>                            // [Game]；固定尺寸对象池
  fn Alloc() -> T*; fn Free(T*)                  // O(1)

internal（非公共 API，由 runtime/diag 装配调用）：
  fn GeneralHeapInit(profile) / GeneralHeapSelfCheck() -> TagResidualReport
  fn ReserveEmergency() -> EmergencyPool         // 应急储备租借（白名单消费者：base_types Log 后端、
                                                 //  diag CrashReporter——名单登记于本文档，扩展须评审）；
                                                 //  【MEM-3 已放行口径：分区于 GeneralHeapInit 期预扣固化，
                                                 //  本接口为 O(1) 指针/配额划拨——信号处理器上下文调用
                                                 //  零分配、零锁（异步信号安全）】
                                                 //  【两叶接口时序契约（memory↔diag，见 §4.1）：Init 编排序 =
                                                 //  GeneralHeapInit（预扣固化分区）→ diag 侧预留登记
                                                 //  → CrashReporterInstall；租借仅发生在崩溃信号上下文；
                                                 //  Shutdown 期归还核销（§4.4）】
```

**ABI 档位**：分配策略 v1-frozen（MemAlloc/FrameArena/Pool 语义）；MemStats/统计字段 v1-evolving（只增）；GeneralHeap 内部结构 internal。

**约束**：引擎容器必须绑定引擎 allocator（MEM-R01）；`new/delete` 直呼仅限 `src/core/memory/` 内部（白名单唯一落位）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

### 3.1 FrameArena（承父 §3.3）
- 布局：单个连续块（启动时按配置一次性 MemAlloc，Tag=PerFrame）；bump 指针 + 可选 SavePoint 栈 + 溢出链表头；
- 所有权：Arena 分配出的内存归 Arena；所有者即 Arena 创建者（每线程独立 Arena）；
- **禁止**：Arena 内存写入生命周期超过一帧的容器（MEM-R02）；溢出项指针同样受此约束（Reset 即失效）。

### 3.2 GeneralHeap
- 内部布局 internal（候选见 §9）；**16MB 应急储备为 heap 内预扣固化分区**（MEM-3 已放行：GeneralHeapInit 期一次性划出，生命周期与 heap 等长，非崩溃时不参与常规分配——常态可用堆容量恒定减 16MB，UE 崩溃路径零分配口径：信号处理器上下文无任何分配动作，仅固化区间划拨）；
- 应急分区归 heap 所有，租借仅移交使用权（白名单消费者持配额票据，不转移所有权）；
- 生命周期：随 Core::Init 就绪（含预扣固化）、Core::Shutdown 自检后销毁（由 runtime 编排）。

### 3.3 PoolAllocator\<T\>
- 空闲链 internal；T 必须满足固定尺寸；Free 后对象内存归池（禁止悬挂访问）。

### 3.4 指针/引用约束
- MemAlloc 返回裸指针为引擎内合法形态（allocator 原语），但下游必须经容器/池语义管理，禁止长期裸持；
- MemStats 为值类型快照，不返回内部结构引用；
- 禁止跨线程共享同一 FrameArena（单线程约束，DEBUG 断言）。

---

## 4. 关键时序流程

### 4.1 初始化（runtime Core::Init 编排调用）
```
GeneralHeapInit(allocProfile)                    // 含 16MB 应急储备分区预扣固化（MEM-3 已放行 B 口径：
                                                 //  Init 期一次性划出，非崩溃时按需扣减）
  → 各线程 FrameArena 惰性创建（首次 Alloc 时按 arenaSizes 配置）
  → 返回 Result<void>；失败 = 基础设施不可用（runtime 唯一 Fatal 路径）
【两叶接口时序契约（memory↔diag 联动，MEM-3+DG-5 同点收口）】
runtime Core::Init 编排序：GeneralHeapInit（预扣固化应急分区，本叶）
  → diag 侧应急储备登记（diag 叶只登记配额票据，无运行时分配动作）
  → CrashReporterInstall（diag 叶；安装后崩溃信号上下文调用 ReserveEmergency = O(1) 划拨零分配）
  → jobs 启动（最后，保证崩溃覆盖）
崩溃时：ReserveEmergency 在信号处理器上下文 O(1) 划拨（零分配/零锁）→ 供受限分配器写 minidump/日志快照
```

### 4.2 每帧更新
```
帧末（runtime EndFrame 编排）：各线程 FrameArena.Reset()（仅在本线程调用）
  ├─ O(1) 复位 bump 指针
  └─ O(溢出项数) 逐项 MemFree 回收溢出链表（Tag=PerFrame）
连续 3 帧溢出 → 性能面板红色信号（本叶置位溢出计数，打点/面板消费归 diag/Runtime 侧）
```

### 4.3 异步
- 无异步编排；MemAlloc/MemFree [Any] 线程安全（Tag 记账并发结构见 §9 权衡点）；
- FrameArena 溢出降级路径：bump 耗尽 → Warn 日志 + 溢出量计数 → 经 GeneralHeap 分配（Tag=PerFrame）→ 登记溢出链表。

### 4.4 销毁（runtime Core::Shutdown 编排调用）
```
GeneralHeapSelfCheck()：MemTag 逐项残留统计 → 非零残留 = Error 日志（不阻塞退出）
  → 应急储备归还核销（预扣固化分区随 heap 销毁一并回收，两叶时序契约的关停侧）→ GeneralHeap 销毁
FrameArena.Shutdown()：各线程自负责（本线程），残留 = Error 日志
```

---

## 5. 异常失败路径、降级策略

| 失败 | 处理 | 降级/隔离 |
|---|---|---|
| MemAlloc 失败（OS 层） | 返回 nullptr；调用方转 `Result::OutOfMemory` | 非 Fatal：调用方决定（丢帧/驱逐资源）；16MB 应急储备（Init 预扣固化）供日志/崩溃报告使用 |
| FrameArena 容量耗尽 | Warn 日志 + 溢出计数 → 溢出链表经 GeneralHeap 分配（Tag=PerFrame） | 不崩溃（C-ARB-2 放行：可用性优先）；Reset 统一回收无泄漏；连续 3 帧溢出 = 配置错误信号 |
| Arena Reset 时溢出回收失败 | Error 日志 + 残留计入自检 | 不阻塞帧推进 |
| 池 Alloc 空闲耗尽 | 内部扩容一轮；扩容失败返回 nullptr | 调用方处理 |
| 分配器自检残留非零 | Error 日志（逐 Tag 列出） | 不阻塞退出（诊断优先于强校验） |
| 应急储备耗尽（崩溃路径） | diag 侧降级（归 diag 叶失败表）；本叶 ReserveEmergency 返回空租借 | 崩溃报告退化为最小快照 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据（父 §6） |
|---|---|---|
| MemAlloc 摊还（GeneralHeap 小对象路径） | O(1)，<200ns | 主要服务加载期（稳态 0 分配 MEM-R05） |
| FrameArena Alloc / Reset | O(1)（Reset 附加 O(溢出项)，常态溢出=0） | — |
| MemQueryStats | O(tag 数)=11，恒定 | — |
| ReserveEmergency（崩溃路径） | O(1) 划拨，零分配零锁 | MEM-3 已放行口径（预扣固化）；UE 崩溃路径零分配对标 |
| 本叶每帧固定开销 | ≈0（Arena.Reset 常态 O(1)，0.2ms 帧预算中份额可忽略） | 父 §6 分配 |
| 压测验收 | 溢出降级路径泄漏检查（Reset 后 liveBytes 回落基线）；Tag 守恒（Alloc/Free 配对）百万次；应急分区预扣固化后常态分配不触碰分区区间 | 父 §8 内存行 |

**热点函数**：FrameArena bump（全引擎每帧热路径）。**风险**：溢出被滥用为常态（计数告警暴露）；Tag 记账误标（统计失真，DEBUG 构建提供分配点标记工具）。

---

## 7. 序列化/持久化规则

- **不涉及**。MemTag 统计为诊断产物，非兼容承诺接口（父 §7 internal 口径）；分配器无持久化格式。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | MemAlloc/Free 往返各 Tag；Pool Alloc/Free 复用；SavePoint/RestoreTo 嵌套回滚 |
| 边界 | 对齐边界（align=64/256）；Arena 恰满容量分配；SavePoint 回滚越过溢出项 |
| 异常 | FrameArena 溢出降级路径（溢出项登记→Reset 统一回收→无泄漏）；MemAlloc 失败返回 nullptr 路径；GeneralHeap 预扣固化应急租借可用性（Init 期划出 + 崩溃路径 O(1) 划拨零分配用例——MEM-3 联测 diag 叶） |
| 异常 | Reset 后 Arena 内存写入违规（DEBUG 检测，MEM-R02 用例） |
| 并发 | 多线程 MemAlloc/Free Tag 记账守恒（8 线程 × 10^6 次，liveBytes 终值=基线）；FrameArena 跨线程使用 DEBUG 断言 |
| 统计 | MemQueryStats 各字段单调性；allocRatePerSec 计算；自检残留报告准确性 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 备注 |
|---|---|---|---|
| MEM-1 | GeneralHeap 实现选型 | A=size-class 分级隔离 freelist（小对象 <200ns 目标契合）vs B=TLSF（确定性 O(1)，实现重）vs C=简单 segregated list | 影响 MemAlloc <200ns 预算达成口径；**未落定，维持待权衡** |
| MEM-2 | Tag 记账并发结构 | A=每 Tag 全局原子计数（简单，高并发下 cache line 争用）vs B=线程本地缓存 + 帧末合并（快，但 MemQueryStats 有合并延迟） | 影响统计实时性 vs 性能；**未落定，维持待权衡** |
| MEM-3 | 应急储备扣减时机 | A=崩溃时按需扣减 vs B=Init 时预扣固化分区 | **已放行（2026-11-28 批次 2 叶子评审 UE 对标）：落定推荐 B——GeneralHeapInit 期预扣固化分区（UE 崩溃路径零分配口径：信号上下文仅固化区间划拨、无任何分配动作）；与 diag 叶 DG-5 同点收口（diag 侧候选 A 表述=同一落定），两叶接口时序契约一并写定（§2 ReserveEmergency 注记 + §4.1 编排序）** |
| MEM-4 | 溢出告警阈值（连续 3 帧） | A=固定 3 帧 vs B=EngineConfig 可配 | 影响与 runtime 叶 EngineConfig 契约（v1-evolving 只增）；**未落定，维持待权衡** |
| MEM-5 | Arena 溢出降级 vs 硬断言 | C-ARB-2 已放行"降级"（可用性优先）；如实测溢出掩盖配置错误，可提请复议硬断言派 | 已放行项，仅观测后复议通道 |
