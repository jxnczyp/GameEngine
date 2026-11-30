# Core/diag 叶子详细设计（L1-7 诊断：崩溃隔离 + CPU 打点）

> 文档版本：v1.1（2026-11-28 批次 2 叶子评审 UE 对标放行项回填：DG-5）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：docs/core_module_detailed_design.md v1.1（映射小节：§2.10、§5.1 断言失败→崩溃报告内容、§5.2 崩溃隔离、§6 Zone 开销预算、§8 崩溃用例）
> 拆分文档：docs/core/split_L1.md（L1-7；§3 拓扑序第 6 位，与 jobs 并行层）
> 行数预算：≈270 业务 C++ 行（≤500 规约内，无豁免）
> 模板结构：遵循 docs/editor_module_detailed_design.md §0~§9

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版详设，提交 guardian 校验：diag→eventbus 单向（事件队列快照仅 internal 访问器，禁止反向）、diag→platform 时钟单向、minidump 通道不暴露公共 API、base_types Verify 终止路径承接设计 |
| 回填 | 已放行注记 | 批次 2 叶子评审 UE 对标（2026-11-28）：DG-5 落定（与 memory 叶 MEM-3 同点收口：应急储备 Init 期预扣固化分区，UE 崩溃路径零分配口径），两叶接口时序契约一并写定（§4 初始化时序）；工单包 1~5 相关内容不触碰 |

---

## 1. 模块定位与边界

### 1.1 做什么（唯一职责）
- **崩溃隔离**：CrashReporter——信号处理器（SIGSEGV/BUS/ABRT/FPE）→ 受限分配器（应急储备，经 memory 叶）写 minidump + 日志快照 → `std::abort`；崩溃报告内容聚合（线程、MemTag 统计、打点尾部、事件队列快照）；
- **CPU 打点**：BeginZone / EndZone / ZoneCounter / ZoneScoped（嵌套深度 ≤32，开销 <100ns）；打点缓冲换页；
- 与 base_types 的承接关系：Verify/KASSERT 失败的进程终止路径（Fatal 日志 + abort）由本叶信号处理器（SIGABRT 已注册）承接生成崩溃报告——**零反向边**（base_types 不依赖本叶）。

### 1.2 明确不做什么（边界裁剪）
- **不消费打点数据**：Profiler 是打点数据消费方（13 条业务→Profiler 显式边不含 Core）；本叶仅提供只读访问器，**禁止反向依赖 Profiler**（split §3）；
- **禁止把 minidump 通道暴露为公共 API**（split 特化禁令）；CrashReporter 安装/快照生成为 internal 符号（runtime Init 装配调用）；
- **不做**日志/断言（base_types 叶）——本叶快照只读消费日志缓冲，不实现日志后端；
- **不做**事件风暴告警（归 runtime；本叶仅崩溃时快照事件队列）；
- 打点缓冲与崩溃报告为诊断产物 internal，非兼容承诺接口（父 §7）。

### 1.3 依赖上下（split §3 拓扑序第 6 位）
- **允许依赖**：模块内 base_types（Log/断言）、memory（应急储备 ReserveEmergency / MemTag 统计 / 溢出统计轮询）、platform（CpuTick/CpuTickToSeconds）、**eventbus（事件队列快照，仅 internal 访问器，单向 diag→eventbus，禁止反向）**；外部仅 C++ 标准库；
- **禁止依赖**：jobs/runtime（拓扑序后位）；Profiler 及任何其他引擎模块（DEP-R01）；
- **被依赖**：runtime（装配调用，允许，单向）。

---

## 2. 对外公开 API 契约

> 记法：伪签名（签名级占位，零实现代码）；打点 API v1-frozen（父 §2.12）；CrashReporter 组 internal。

### 2.1 CPU 打点（v1-frozen）
```
fn BeginZone(name: string_view) / EndZone()      // [Any]；嵌套深度上限 32；开销 <100ns
fn ZoneCounter(name, delta)                      // [Any]；计数器式打点（DrawCall 等）
宏 ZoneScoped(name)                              // RAII 便捷形式（标注设施，非实现细节）
fn ReadZones() -> 只读快照访问器                  // [Any]；Profiler 数据源（Core 禁止调用 Profiler，
                                                 //  仅提供只读面，消费连接由 Profiler 侧建立）
```

### 2.2 CrashReporter（internal，非公共 API）
```
internal：
  fn CrashReporterInstall()                      // [Game，Init 装配期]；信号处理器注册（SIGSEGV/BUS/ABRT/FPE）；
                                                 //  【两叶接口时序契约（memory↔diag，DG-5+MEM-3 已放行）：
                                                 //  安装时序在 memory::GeneralHeapInit（应急分区预扣固化）
                                                 //  与 diag 侧储备登记之后、jobs 启动之前——
                                                 //  安装后信号上下文调用 ReserveEmergency = O(1) 划拨零分配】
  fn CrashReporterShutdown()                     // [Game，关停期]；卸载处理器
  快照聚合（信号处理器内执行，异步信号安全约束见 §5）：
  输出 = minidump + 日志快照 + MemTag 统计 + 打点尾部 + 事件队列快照（经 eventbus internal 访问器）
```

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- 打点缓冲：每线程缓冲 + 换页结构（策略见 §9 DG-2）；Zone 记录为 POD（name 偏移 + tick 对）；缓冲内存经 engine allocator（Tag=Temp 口径，父 §6 Core 总驻留记账）；
- 受限分配器：应急储备租借（memory::ReserveEmergency，白名单消费者之一）；**储备分区由 memory 叶于 GeneralHeapInit 期预扣固化（DG-5 已放行：Init 预租常驻形态，非崩溃时临时分配）**；仅信号处理器上下文可用；
- 快照结构：聚合值拷贝（线程信息、MemStats 值、Zone 尾部环、Event 快照片段），无内部指针逃逸；
- **指针/引用约束**：ReadZones 返回只读视图，禁止调用方缓存跨换页周期（视图随缓冲换页失效，契约文档化）；信号处理器内禁止常规 allocator（仅受限分配器）；快照聚合零裸指针输出（internal 格式）。

---

## 4. 关键时序流程

- **初始化**（runtime Core::Init 编排，两叶接口时序契约——memory↔diag 联动已写定）：memory::GeneralHeapInit（应急储备分区 Init 期预扣固化，DG-5/MEM-3 已放行口径）→ diag 侧应急储备登记（配额票据登记，无运行时分配动作）→ CrashReporterInstall（信号处理器注册，须先于 jobs 启动以覆盖 worker 线程崩溃）→ 打点缓冲惰性创建；
- **每帧更新**：Zone 入栈/出栈（每线程栈，深度 ≤32）；EndFrame 时打点缓冲换页触发（runtime 编排调用本叶原语）；
- **异步**：worker 线程 Zone 打点写入线程本地缓冲（无跨线程同步，换页时归并）；溢出统计轮询（memory::QueryArenaOverflowStats）并入 ZoneCounter 流供性能面板（消费方在下游模块）；
- **崩溃时序**：信号到达 → 切受限分配器（ReserveEmergency O(1) 划拨，零分配——预扣固化分区内）→ 收集快照（线程、MemTag 统计、打点尾部、事件队列快照）→ 写 minidump + 日志快照 → `std::abort`；
- **销毁**：CrashReporterShutdown → 打点缓冲落盘（若启用导出）→ 应急储备归还核销（memory 侧随 GeneralHeap 销毁一并回收预扣分区）。

---

## 5. 异常失败路径、降级策略

| 失败 | 处理 | 降级/隔离 |
|---|---|---|
| 信号处理器内再入崩溃（快照生成中二次信号） | 恢复默认信号处理后直接 abort（放弃报告） | 防无限递归 |
| 应急储备耗尽（崩溃路径） | 退化为最小快照（仅日志尾部尝试）→ 直接 abort；memory 叶 ReserveEmergency 返回空租借 | 报告缺失优于无终止 |
| 快照聚合中 eventbus 访问异常（总线已销毁时崩溃） | 访问器返回空快照，继续其余聚合 | 单项缺失不阻断 |
| 异步信号安全违规风险 | 处理器内仅信号安全操作 + 受限分配器（白名单操作集，CI 静态检查口径）；储备划拨零分配零锁（预扣固化，DG-5 已放行） | — |
| Zone 嵌套超 32 | DEBUG 断言；RELEASE 静默丢弃深层记录 | 不崩溃 |
| 打点缓冲分配失败 | 该线程打点禁用 + Warn（Zone 变 no-op） | 诊断降级，业务无感 |
| 断言失败（Verify 终止承接） | SIGABRT 信号处理器路径（与 SIGSEGV 同管线） | 承接 base_types 终止路径，零反向边 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据（父 §6） |
|---|---|---|
| Zone 打点开销 | <100ns/次，嵌套 ≤32 | 父 §2.10/§6 |
| 本叶每帧固定开销 | 换页触发 O(缓冲页数)，常态 ≈0（0.2ms 帧预算份额可忽略） | 父 §6 分配 |
| 崩溃报告生成 | ≤1s（受限分配口径；储备划拨 O(1) 零分配计入） | 崩溃体验预算（新增指标，供压测口径） |
| 压测验收 | 受控 SIGSEGV 注入测试生成完整报告（父 §8）；应急储备预扣固化租借可用性（与 memory 叶 MEM-3 联测）；Zone 开销基准（<100ns） | 父 §8 崩溃行 |

**热点函数**：Zone 入栈/出栈（全引擎打点热路径，线程本地零原子操作设计倾向）。

---

## 7. 序列化/持久化规则

- 打点缓冲、MemTag 统计、崩溃报告、minidump 均为**诊断产物 internal，非兼容承诺接口**（父 §7）；
- minidump 格式在本叶内部约定，**不登记 schemaId**（schemaId 登记表宿主为 binser 叶）；打点落盘导出（若启用）同样 internal。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Zone 入栈/出栈嵌套往返；ZoneCounter 累计；换页后记录连续性；ReadZones 快照一致 |
| 边界 | 嵌套 32 层恰满/33 层丢弃；打点尾部截断长度；快照单项缺失降级 |
| 异常 | 受控 SIGSEGV 注入 → 完整崩溃报告生成（父 §8）；二次信号再入防护；应急储备耗尽最小快照；Verify 失败经 SIGABRT 承接（与 base_types 联测）；Init 期预扣固化储备的崩溃路径 O(1) 划拨零分配用例（与 memory 叶 MEM-3 联测，DG-5 已放行口径） |
| 并发 | 多线程 Zone 打点无交错损坏；worker 线程崩溃覆盖（安装先于 jobs 启动的顺序用例）；换页与打点并发安全 |
| 合规 | diag→eventbus 访问器仅 internal 符号扫描（无公共导出）；diag→jobs/runtime 零符号（拓扑序合规）；Profiler 符号零引用（DEP-R01） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 备注 |
|---|---|---|---|
| DG-1 | minidump 格式 | A=平台原生 minidump（调试器兼容）vs B=自有简化格式（跨端一致、体积小） | 影响崩溃分析工作流；**未落定，维持待权衡** |
| DG-2 | 打点缓冲策略 | A=双缓冲（换页原子切换）vs B=每线程环形 + 归并 | 影响换页开销与 Profiler 读一致性；**未落定，维持待权衡** |
| DG-3 | 事件队列快照上限 | A=截断最近 N 条（N=64）vs B=全量（崩溃时队列可能巨大） | 快照耗时 vs 完整性；**未落定，维持待权衡** |
| DG-4 | 打点数据导出通道 | A=内存只读访问器（Profiler 侧拉取）vs B=周期落盘文件 | Core 禁依赖 Profiler 的实现口径；**未落定，维持待权衡** |
| DG-5 | 应急储备租借时机 | A=Init 预租常驻 vs B=崩溃时临时租借（信号上下文分配风险） | **已放行（2026-11-28 批次 2 叶子评审 UE 对标）：落定 Init 期预扣固化分区/预租常驻（UE 崩溃路径零分配口径：信号上下文无分配动作，仅固化区间 O(1) 划拨）；与 memory 叶 MEM-3 同点收口（memory 侧候选 B 表述=同一落定），两叶接口时序契约一并写定（§2.2 注记 + §4 初始化时序）** |
