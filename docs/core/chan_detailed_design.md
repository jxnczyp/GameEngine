# Core/chan 叶子详细设计（L1-4 有界并发队列）

> 文档版本：v1.1（2026-11-28 批次 2 叶子评审 UE 对标放行项回填：CHN-2/CHN-3）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：docs/core_module_detailed_design.md v1.1（映射小节：§2.4 MPSC/SPSC 条目及有界变体契约、§8 MPSC 多线程压测用例、04 §2.3 跨线程通道合规载体）
> 拆分文档：docs/core/split_L1.md（L1-4；§3 拓扑序第 3 位，与 containers 并行层）
> 行数预算：≈190 业务 C++ 行（≤500 规约内，无豁免）
> 模板结构：遵循 docs/editor_module_detailed_design.md §0~§9

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版详设，提交 guardian 校验：THR-R03 禁无界（容量上界构造期必填）、无 channels→containers 反向边、内存序契约落位 |
| 回填 | 已放行注记 | 批次 2 叶子评审 UE 对标（2026-11-28）：CHN-2 落定推荐 B、CHN-3 与 CTR-3 口径同构对齐（见 §9 标注）；BT-3（MemTag 扩展位）属工单包 1 待人工，本版不触碰 |

---

## 1. 模块定位与边界

### 1.1 做什么（唯一职责）
- **Lock-free 有界并发队列**：MPSCQueue\<T\>（多生产者单消费者，TryPush/BlockingPush 有界变体契约）、SPSCQueue\<T\>（单生产者单消费者，TryPush/TryPop）；
- **跨线程通道合规载体**（04 §2.3）：供 eventbus（跨线程 Publish 入队）与 jobs（任务队列）消费。

### 1.2 明确不做什么（边界裁剪）
- **不含**任务调度语义（归 jobs 叶）、事件派发语义（归 eventbus 叶）——本叶仅是字节级/对象级传输设施；
- **禁止提供无界容量构造**（THR-R03，split 特化禁令：容量上界为构造期必填参数）；
- **不含**线程创建（THR-R06 白名单不含本叶）；
- **禁止被 containers 反向 include**（拓扑序约束）；
- **禁止平台等待原语直用**（futex 族等平台系统调用属平台适配面，本叶不在 DEP-R03 平台白名单目录内——CHN-2 方案 A 据此永久排除，见 §9）。

### 1.3 依赖上下（split §3 拓扑序第 3 位）
- **允许依赖**：模块内 memory（节点/缓冲分配）、base_types（Log/断言）；外部仅 C++ 标准库（atomic；**等待原语经 condition_variable 族封装，CHN-2 已放行口径**）；
- **禁止依赖**：eventbus/binser/platform/diag/jobs/runtime（拓扑序后位）；任何其他引擎模块（DEP-R01）；
- **被依赖**：eventbus、jobs、runtime（允许，单向）。

---

## 2. 对外公开 API 契约

> 记法：伪签名（签名级占位，零实现代码）；语义契约 v1-frozen（父 §2.12 容器语义组）。

```
type MPSCQueue<T>                                // 多生产者单消费者；Pop 仅单消费者线程
  fn MPSCQueue(capacity: u32,                    // 【构造期必填上界，THR-R03 禁无界；无默认值——
               overflow: OverflowPolicy)         //   容量与满载策略均由调用方显式传入，CHN-3 已放行口径，
                                                 //   与 containers CTR-3 命名口径同构（UE TQueue 显式口径）】
                                                 // OverflowPolicy = {TryPush（满载拒绝，默认语义）,
                                                 //                   BlockingPush（阻塞节流，显式变体）}
  fn TryPush(T) -> bool                          // [生产者任意线程] O(1) 摊还；满载返回 false（默认拒绝语义）
  fn BlockingPush(T)                             // [生产者任意线程] O(1) 摊还；满载阻塞节流（显式变体）；
                                                 //  等待原语 = condition_variable 族封装（CHN-2 已放行，§9）
  fn Pop() -> T | Empty                          // [唯一消费者线程] O(1) 摊还；空返回 Empty
  fn TryPop() -> (bool, T)
  fn PopBatch(span<T>) -> u32                    // [消费者线程] 批量出队（减少原子往返）

type SPSCQueue<T>                                // 单生产者单消费者；有界容量（THR-R03）
  fn SPSCQueue(capacity: u32)                    // 构造期必填上界（CHN-3 同构口径：无默认值）
  fn TryPush(T) -> bool                          // [生产者线程] O(1)；满载拒绝（默认语义）
  fn TryPop() -> (bool, T)                       // [消费者线程] O(1)
```

**线程约束**：MPSC 消费端/SPSC 两端均为单线程绑定（DEBUG 断言线程身份）；生产端 MPSC 任意线程。
**错误码**：满载拒绝路径返回 bool（无错误码）；BlockingPush 被关停信号唤醒时返回关停态（见 §5）。
**ABI 档位**：语义 v1-frozen；成员函数 v1-evolving（只增）；内部内存序/布局 internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- 节点/环形缓冲内存经 engine allocator（memory 叶）分配；T 为值类型移动语义（不持裸指针契约——消费方负责载荷生命周期，如 eventbus Event payload 契约）；
- 缓存行对齐：生产/消费游标独立 cache line padding（false sharing 防护，internal）；
- **内存序约定**（internal 但冻结为契约注释）：入队 release、出队 acquire；游标单调回绕由容量上界（2 的幂）保证；
- **等待原语状态**（BlockingPush 关停唤醒通道）：condition_variable 族封装对象与关停标志位（internal），随队列实例生命周期；
- **指针/引用约束**：Pop 返回值所有权移交消费方；禁止持有指向队内元素的引用（出队后立即失效）；Empty 哨兵为值语义，非指针。

---

## 4. 关键时序流程

- **初始化**：构造期分配环形缓冲/节点池（容量上界一次性分配，运行时零分配——MEM-R05 配合）；等待原语对象随实例构造；无全局状态，无 Init 编排需求；
- **更新（生产路径）**：MPSC 多生产者竞争尾游标 → CAS 成功者写节点 → release 头游标；满载走构造期策略（默认拒绝；BlockingPush 显式变体经 condition_variable 等待）；
- **更新（消费路径）**：消费者 acquire 读游标 → 批量搬运 → release 新游标 → notify 唤醒 BlockingPush 等待者；
- **异步**：本叶本身即异步通道原语；无内部线程；
- **销毁**：DEBUG 构建非空销毁断言（防静默丢数据）；RELEASE 允许丢弃残留（关停终止路径场景——2026-11-29 收口修订对齐 jobs §4.4 v1.2：join 失败 → 进程级终止兜底，chan 残留交 OS 回收；原"detach 场景"表述废止）。

---

## 5. 异常失败路径、降级策略

| 失败 | 处理 | 降级/隔离 |
|---|---|---|
| 满载 TryPush | 返回 false（调用方重试/丢弃/告警） | 不阻塞——eventbus 跨线程 Publish 风暴由 runtime 单帧 ≤1000 告警监控（上游） |
| 满载 BlockingPush | 阻塞节流（自旋 + condition_variable 族封装等待原语混合，CHN-2 已放行口径；futex 直用永久排除——违 DEP-R03） | Core::Shutdown 广播关停信号时唤醒并返回关停态（防关停死锁） |
| 构造期容量分配失败 | 返回构造失败（Result 形态或 DEBUG 断言，按调用方） | 不降级为无界（THR-R03 红线，禁止"失败转无界"路径） |
| 消费端线程违规（多消费者） | DEBUG 断言 | — |
| 非空销毁 | DEBUG 断言；RELEASE 记 Warn 后丢弃 | jobs 关停终止路径残留场景（OS 回收——jobs §4.4 v1.2 口径） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据（父 §6） |
|---|---|---|
| MPSC 入队 | O(1) 摊还 | 全引擎热点（父 §6 热点函数：MPSC 入队） |
| SPSC TryPush/TryPop | O(1) | — |
| 本叶每帧固定开销 | 0（被动设施） | 0.2ms 帧预算无份额 |
| 压测验收 | 8 生产者 × 10^6 项零丢失；满载策略行为验证；生产者间无饥饿（统计口径） | 父 §8 MPSC 行 |

**热点函数**：MPSC 入队（eventbus Publish 与 jobs Submit 的承载路径）。

---

## 7. 序列化/持久化规则

- **不涉及**。队列状态不持久化；容量策略为运行时构造参数（调用方显式，CHN-3 已放行口径）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | MPSC 单生产者往返；SPSC 往返；PopBatch 批量语义；满载 TryPush 拒绝后腾空恢复 |
| 边界 | 容量恰满（cap-1 与 cap 行为差）；容量 2 的幂约束校验；Empty 哨兵 |
| 异常 | 构造失败路径（不降级无界断言）；非空销毁 DEBUG 断言；消费端线程违规断言 |
| 并发 | 8 生产 × 10^6 项零丢失（父 §8 指标）；MPSC 多生产者游标竞争正确性；SPSC 乒乓交替满/空；BlockingPush 关停唤醒（防死锁用例，condition_variable 路径验证）；生产者重试（false 后重推）无丢失 |
| 顺序 | 单生产者 FIFO 保序（同一生产者视角） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 备注 |
|---|---|---|---|
| CHN-1 | MPSC 结构选型 | A=有界环形数组（缓存友好、容量硬上界天然）vs B=有界预分配节点链表（任意容量） | THR-R03 有界为硬约束，两案均合规；**未落定，维持待权衡** |
| CHN-2 | BlockingPush 阻塞原语 | A=平台 futex 族 vs B=condition_variable（可移植）vs C=自旋+yield 混合 | **已放行（2026-11-28 批次 2 叶子评审 UE 对标）：落定推荐 B——condition_variable 族封装等待原语**（可移植、经标准库封装无平台分支）；**方案 A（futex 直用）永久排除**——违 DEP-R03（平台适配仅限 Core 平台子层与 RAHI 后端子层，chan 叶非白名单目录）；方案 C 并入 B 的混合策略实现细节（自旋退避 + cv 阻塞），不再单列 |
| CHN-3 | 容量上界默认值口径 | A=必填无默认（强制显式）vs B=常用默认值（eventbus/jobs 各自给默认） | **已放行（2026-11-28 批次 2 叶子评审 UE 对标）：落定 A——容量上界与满载策略均为构造期必填、调用方显式传入（UE TQueue 显式容量口径）；与 containers 叶 CTR-3 命名口径同构统一（默认拒绝为默认语义、覆盖/阻塞为显式命名变体），两叶契约面同构对齐** |
| CHN-4 | PopBatch 批量上限 | A=固定 64 vs B=调用方 span 容量决定 | 影响 jobs 批量调度路径；**未落定，维持待权衡** |
| CHN-5 | 满载计数暴露 | A=内部丢弃/阻塞计数并入 MemStats 族旁路统计 vs B=不暴露（消费方自查） | 供 diag/runtime 风暴观测，避免反向边；**未落定，维持待权衡** |
