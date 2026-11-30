# Core 模块拆分文档（split_L1）

> 文档版本：v1（2026-11-28）
> 冻结落卷（2026-11-29）：本层拆分契约冻结，叶子详设为权威生效版本
> 输入：`docs/core_module_detailed_design.md` v1.1（评审通过；对标闸门已关闭：C-ARB-1~5 放行、C-ARB-6 关联 A-ARB-4 放行；MemTag 枚举 v1.1 修订冻结面（11 值含 RAHI/Scene）；错误码登记表见详设 §7）
> 基准：`docs/ARCHITECTURE.md`、`docs/01_modules_dag.md`（v1.3 边集，含 13 条业务→Profiler 显式边）、`docs/02_layers_contracts.md`、`docs/03_constitution.md`（v1.3，THR-R02 v2 / DEP-R10/R11）、`rules/engine_rules.yaml`、`docs/global_deps.md`（v1.3 同步版，拆分派发参照表）
> 输出目录：`docs/core/`（本文档为该模块拆分根文档；因第一层聚合后各子块均 ≤500 行或走豁免，**无第二层下钻，不出 split_L2.md**）
> 上限规约：叶子模块预估业务 C++ 代码 ≤500 行（ARCHITECTURE.md 规约 4）

---

## 1. 拆分依据

1. **详设 §1.1 九个子系统 + §2 契约分组**：公共类型源（Handle/Result/MemTag）、内存、容器、日志断言、时间、任务系统、事件总线、平台层、CPU 打点、二进制序列化基元——天然对应高内聚职责，按**数据/职责**拆分（不按文件/目录随意切分）。
2. **依赖防环优先**：详设内部存在三处天然强耦合，拆分线必须保证模块内 DAG 无环：
   - `Result::MakeErr → Log`（API-R04 错误不静默）⇒ Result 与 Log/KASSERT/Verify 同叶（base_types）；
   - `FrameArena 溢出 → GeneralHeap`（C-ARB-2 放行口径）⇒ Arena 与 GeneralHeap 同叶（memory）；
   - `崩溃报告含事件队列快照`（§5.1）⇒ 诊断为 diag→eventbus 单向边，事件总线告警（单帧 ≤1000 事件）上移至 runtime 帧同步点，**禁止 eventbus→diag 反向边**。
3. **冻结面集中**：v1-frozen 项（Handle/HandleTable、Result/ErrorCode 分段、MemTag v1.1 枚举 11 值、FrameTime、Job 语义、FrameArena 语义、容器语义）在拆分后各自归属唯一叶子，避免冻结语义跨叶漂移。MemTag 枚举唯一归属 base_types（`rules/engine_rules.yaml mem_tag_enum` 与详设 §2.3 对齐）。
4. **仲裁决议内化**：C-ARB-1（Job 无完成回调契约）落 jobs 叶；C-ARB-2（Arena 溢出降级）落 memory 叶；C-ARB-3（-fno-exceptions）落 runtime 公共边界 catch-all；C-ARB-4（Compact 帧同步点预算）落 base_types（HandleTable）；C-ARB-5（Event Payload 生命周期契约）落 eventbus，其 ABI 挂起冻结随之解锁（升级 v1-frozen 的动作归精细设计阶段，本文档不展开）；C-ARB-6（IO 线程归属=资源模块自建，Core 仅提供 ioThreadQuota 配额）落 runtime 的 EngineConfig 与 platform 的 FileSystem 线程标注。
5. **白名单目录归属**：`src/core/platform/` 为 DEP-R03 平台条件编译三白名单目录之一，归属 platform 叶；`src/core/memory/` 为 MEM-R01 new/delete 唯一白名单，归属 memory 叶；`src/core/jobs/` 为 THR-R06 线程创建白名单，归属 jobs 叶。
6. **行数收敛**：全模块预估业务 C++ ≈3360 行，第一层按子系统聚合为 10 叶，9 叶 ≤500 行，1 叶（jobs ≈520）走【拆分豁免，待仲裁】。

---

## 2. 第一层拆分（L1）

### L1-1 公共类型源与故障表达原语 base_types【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 全引擎公共类型定义源唯一定义点：Handle\<T\>/HandleTable\<T\>（§2.1）、Result\<T\>/ErrorCode 分段（§2.2）、MemTag 枚举（v1.1，11 值，§2.3）、日志 Log/LogLevel（§2.5）、断言 KASSERT/Verify（§2.5）。**不含**崩溃报告与打点（归 L1-7 diag） |
| 详设章节映射 | §2.1、§2.1.1、§2.2、§2.3（仅枚举）、§2.5、§2.12（冻结面总表）、§3.1、§3.2、§5.2（Verify→崩溃报告的调用点边界）、C-ARB-4（Compact 同步点语义） |
| 依赖 | 仅 C++ 标准库；**零模块内依赖（Core 内 DAG 最底层）** |
| 预估业务 C++ 行数 | ≈420（Handle/HandleTable ≈150、Result/ErrorCode ≈100、MemTag ≈20、Log 后端 ≈100、KASSERT/Verify ≈50） |
| 不再下钻理由 | ≤500 行；Result.MakeErr→Log（API-R04）为强耦合，与 Log/断言同叶可避免 types→log 与 diag→types 成环；HandleTable/Result/MemTag 均为 header 级冻结类型，切开反而复制冻结语义 |
| 豁免标注 | 无 |

### L1-2 内存 memory【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 分配器族唯一定义点：MemAlloc/MemFree/MemQueryStats/MemStats（Tag 记账）、GeneralHeap（含 16MB 应急储备）、FrameArena（bump + SavePoint + 溢出链表降级）、PoolAllocator\<T\>。`src/core/memory/` 为 MEM-R01 new/delete 唯一白名单目录 |
| 详设章节映射 | §2.3、§3.3、§5.1（MemAlloc 失败 / Arena 溢出降级 / 分配器自检）、§4.1（分配器族就绪）、§4.3（MemTag 残留自检）、C-ARB-2（溢出降级方案放行落点） |
| 依赖 | 模块内：base_types（MemTag/日志）；外部：仅标准库 |
| 预估业务 C++ 行数 | ≈470（GeneralHeap+Tag 记账 ≈200、FrameArena+溢出链表 ≈180、Pool ≈50、Stats/自检 ≈40） |
| 不再下钻理由 | ≤500 行；Arena 溢出→GeneralHeap 降级（C-ARB-2）共享同一 Tag 记账基础设施，切开会扩大共享可变状态面（MEM-R01 白名单目录也将被撕裂为二） |
| 豁免标注 | 无 |

### L1-3 顺序容器 containers【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 非并发容器：Vector/HashMap/String/StringView 包装/SparseSet/RingBuffer（引擎 allocator 绑定，MEM-R01）。**不含** MPSC/SPSC 队列（归 L1-4 chan） |
| 详设章节映射 | §2.4（顺序容器部分）、§8（SparseSet 密集性不变量 / RingBuffer 覆写用例） |
| 依赖 | 模块内：memory（allocator）、base_types；外部：仅标准库 |
| 预估业务 C++ 行数 | ≈380（Vector ≈90、HashMap ≈110、String/StringView ≈80、SparseSet ≈50、RingBuffer ≈50） |
| 不再下钻理由 | ≤500 行；共享 allocator 绑定与增删接口线程标注 [非并发] 约定，属适度内聚 |
| 豁免标注 | 无 |

### L1-4 并发队列 chan【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | Lock-free 有界并发队列：MPSCQueue（TryPush/BlockingPush 有界变体契约）、SPSCQueue（THR-R03 禁无界）。是跨线程通道的合规载体（04 §2.3），供 eventbus/jobs 消费 |
| 详设章节映射 | §2.4（MPSC/SPSC 条目及有界变体契约）、§8（MPSC 多线程压测用例）、THR-R03 |
| 依赖 | 模块内：memory、base_types；外部：仅标准库（atomic） |
| 预估业务 C++ 行数 | ≈190（MPSC ≈110、SPSC ≈50、容量策略/测试钩子 ≈30） |
| 不再下钻理由 | ≤500 行；MPSC/SPSC 共享有界容量与内存序约定，属单一"跨线程通道"职责 |
| 豁免标注 | 无 |

### L1-5 事件总线 eventbus【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | API-R05 通道②：EventId 注册表、Subscribe/Unsubscribe 分组、跨线程 Publish 入队（MPSC 载体）、主线程同步点派发。Payload 生命周期契约 = C-ARB-5 放行口径落点；Event ABI 挂起冻结随之解锁 |
| 详设章节映射 | §2.8、§4.2（S0 同步点派发语义；派发调用时机归 L1-10 runtime）、§5.1（事件风暴告警上移说明）、DEP-R09（发布者不依赖订阅者行为） |
| 依赖 | 模块内：chan（跨线程入队）、memory、base_types；外部：仅标准库。**禁止依赖 diag（防环：diag→eventbus 为唯一方向）** |
| 预估业务 C++ 行数 | ≈210（注册表/订阅 ≈90、跨线程入队 ≈50、同步点派发 ≈70） |
| 不再下钻理由 | ≤500 行；注册/订阅/派发共享同一 Event ABI（v1-evolving），切开将把 ABI 冻结面撕裂 |
| 豁免标注 | 无 |

### L1-6 任务系统 jobs【叶子（超限），【拆分豁免，待仲裁】】

| 项 | 内容 |
|---|---|
| 职责边界 | Job System：Submit/Wait/WaitAll/JobHandle/JobContext（fork/join、深度上限 64）、JobQueue（Parallel/Background）工作线程池、依赖计数调度、watchdog（10s 无进展依赖环检测）、关停二次有界 join。"无完成回调"契约 = C-ARB-1 放行落点。`src/core/jobs/` 为 THR-R06 线程创建白名单 |
| 详设章节映射 | §2.7、§4.1（Job 启动，ioThreadQuota 配额声明）、§4.3（关停序列）、§4.4（fork/join 样例）、§5.1（死锁嫌疑/watchdog）、THR-R03/R06/R08 |
| 依赖 | 模块内：chan（任务队列）、memory、base_types、platform（单调时钟，watchdog 计时）；外部：仅标准库 |
| 预估业务 C++ 行数 | ≈520（调度器+依赖计数 ≈180、worker 池+队列 ≈200、Wait/JobContext/watchdog ≈140） |
| 豁免标注 | **【拆分豁免，待仲裁】**。理由：调度器、依赖计数、worker 线程集、watchdog 共享同一份任务图与队列内部状态，强耦合天然无法压到 500 行内；强行切割（如 watchdog/统计外置）会扩大跨叶共享可变状态面、违反 THR-R03 精神，且仅超限 ≈4%（520 vs 500）。若仲裁驳回豁免，备选切割线为"watchdog+关停序列外置 ≈-60 行"（代价：新增一条 jobs→runtime 内部回调边，需仲裁确认） |
| 详设章节映射补充 | Wait timeout_ms 必填（THR-R08 禁无界等待）为冻结语义，唯一归属本叶 |

### L1-7 诊断 diag【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 崩溃隔离与 CPU 打点：CrashReporter（信号处理器→受限分配器 minidump+日志快照→abort，应急储备经 memory 叶）、BeginZone/EndZone/ZoneCounter/ZoneScoped（嵌套 ≤32，<100ns）。打点缓冲为 internal（§2.12） |
| 详设章节映射 | §2.10、§5.1（断言失败→崩溃报告内容）、§5.2、§6（Zone 开销预算）、§8（崩溃用例） |
| 依赖 | 模块内：base_types、memory（应急储备/MemTag 统计）、platform（CpuTick/CpuTickToSeconds）、eventbus（事件队列快照，仅 internal 访问器，单向 diag→eventbus）；外部：仅标准库 |
| 预估业务 C++ 行数 | ≈270（CrashReporter ≈150、Zone 打点+缓冲 ≈100、快照聚合 ≈20） |
| 不再下钻理由 | ≤500 行；崩溃报告与打点同为诊断产物、共享"受限分配/缓冲换页"基础设施 |
| 豁免标注 | 无 |

### L1-8 平台层 platform【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 吸收一切平台差异的唯一落点：PlatformWindow（含 GetNativeHandle 授权 API，仅 RAHI 可调）、FileSystem（阻塞 IO 原语族 + Watch）、LoadDynamicLibrary、Paths；另含平台时钟基元 NowSeconds/CpuTick/CpuTickToSeconds（供 diag/jobs/runtime 消费）。`src/core/platform/` 为 DEP-R03 平台宏唯一白名单目录；Watch 回调投递 Game 线程事件队列 |
| 详设章节映射 | §2.9 全部、§2.6（NowSeconds/CpuTick 两行；BeginFrame/FrameTime 归 L1-10）、§5.1（平台 API 失败转错误码）、§8（5 平台 CI 冒烟）、C-ARB-6（IO 线程=资源模块自建，本叶仅 [IO 线程专用] 线程标注，不创建线程） |
| 依赖 | 模块内：base_types、memory（OwnedBuffer allocator）、eventbus（窗口事件/Watch 回调入队）；外部：仅 C++ 标准库 + OS API |
| 预估业务 C++ 行数 | ≈440（Window ≈180、FileSystem+Watch ≈170、动态库 ≈40、Paths ≈20、时钟基元 ≈30） |
| 不再下钻理由 | ≤500 行；窗口/文件/路径共享同一平台抽象层（DEP-R03 单目录约束），切开会把平台宏白名单撕裂为多目录，违反机读规则 |
| 豁免标注 | 无 |

### L1-9 二进制序列化基元 binser【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | BinaryWriter/BinaryReader：POD 标量/span 块读写、版本头（schemaId 登记表宿主）、little-endian 契约、非 trivially-copyable 拒绝编译（MEM-R08）。供 Asset/Scene 复用，schema 归属各数据模块（§7） |
| 详设章节映射 | §2.11、§7（版本头/兼容规则/schemaId 0x0001）、§8（序列化用例） |
| 依赖 | 模块内：memory（缓冲分配）、containers（缓冲复用）、base_types（Result）；外部：仅标准库 |
| 预估业务 C++ 行数 | ≈160 |
| 不再下钻理由 | ≤500 行；读写两端共享版本头与 endianness 契约，单一职责 |
| 豁免标注 | 无 |

### L1-10 生命周期骨架 runtime【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | Core 编排唯一落点：Core::Init(EngineConfig)/Shutdown（各子系统启动/关停序列）、BeginFrame/EndFrame（S0 事件派发调用点、timeScale 更新、各线程 Arena.Reset 触发、打点缓冲换页触发）、FrameTime、公共边界 catch-all（API-R04，-fno-exceptions 平台错误码路径编译验证 = C-ARB-3）、单帧 ≤1000 事件告警（从 eventbus 上移至此，防 eventbus→diag 环） |
| 详设章节映射 | §2.6（BeginFrame/FrameTime）、§4.1、§4.2、§4.3、§4.4（样例验证归属）、§5.1（未知异常逃逸行）、§6（0.2ms 帧预算）、C-ARB-6（EngineConfig.ioThreadQuota） |
| 依赖 | 模块内：**依赖全部 9 叶（编排角色）**；外部：仅标准库。**全 Core 唯一允许"广依赖"的叶子**，其余叶子禁止反向依赖本叶 |
| 预估业务 C++ 行数 | ≈300（Init/Shutdown ≈130、BeginFrame/EndFrame ≈90、FrameTime/时钟换算 ≈30、catch-all 边界 ≈50） |
| 不再下钻理由 | ≤500 行；Init/Shutdown/BeginFrame 是同一条编排时序（§4.1~4.3），切开将拆散唯一生命周期语义 |
| 豁免标注 | 无 |

---

## 3. 模块内依赖子图（无环声明）

```
base_types (Handle/Result/ErrorCode/MemTag/Log/断言, 零模块内依赖, Core 内 DAG 最底层)
   ↑
memory (分配器族)
   ↑              ↑
containers      chan (MPSC/SPSC)
   ↑              ↑        ↑
binser        eventbus ────┘ (chan 为跨线程入队载体)
                 ↑            ↑
platform (窗口/文件/库/路径/时钟; →eventbus 为 Watch/窗口事件入队)
   ↑
diag (→platform 时钟, →eventbus 快照, 单向)
   ↑
jobs (→chan 队列, →platform 时钟)
   ↑
runtime (编排 Init/Shutdown/BeginFrame/EndFrame; 依赖全部 9 叶, 无反向边)
```

- 拓扑序：**base_types → memory → {containers, chan} → {eventbus, binser} → platform → {diag, jobs} → runtime**，无环；
- 模块级出边不变：`Core → 任何模块` 仍为 banned_edges（DEP-R01，机读首条）；Core 不在 13 条业务→Profiler 显式边之列，**Core 内 CPU 打点是 Profiler 的数据源，Core 禁止反向依赖 Profiler**；
- 防环设计说明（三条关键单向边）：
  1. `diag → eventbus`（事件队列快照）唯一方向，eventbus 的风暴告警上移至 runtime，eventbus→diag 被禁止；
  2. `Result.MakeErr → Log` 强耦合通过同叶（base_types）消解，未产生 types→diag 边；
  3. `jobs → platform`（watchdog 计时用单调时钟）与时钟基元落 platform 一致，platform 不依赖 jobs。

## 4. 各叶子禁止调用清单（统一 + 特化）

**统一禁令（全部叶子）**：
- 禁止 include 任何其他引擎模块头（Math/RAHI/ECS/Asset/Renderer/Physics/Scene/Editor/App/Profiler 等）——DEP-R01 `banned_edges: Core → *`，Core 连 Profiler 也不得依赖；
- 平台条件编译宏（`#ifdef _WIN32` 等）仅限 platform 叶（DEP-R03 白名单 `src/core/platform/`）；
- `new/delete/malloc/free` 直呼仅限 memory 叶（MEM-R01 白名单 `src/core/memory/`）；容器必须绑定引擎 allocator；
- 线程创建仅限 jobs 叶与 platform 叶（THR-R06 allowed_dirs `src/core/jobs/`、`src/core/platform/`）；
- 禁止无界等待：Wait 类调用必须显式有界超时（THR-R08）；
- v1-frozen 语义（Handle/Result/ErrorCode 分段/MemTag 11 值/FrameTime/Job 语义/FrameArena 语义/容器语义）不得跨叶复述或改写，冻结面唯一归属见各叶映射。

**特化补充**：
- base_types：HandleTable 仅作为 Owner 模块内部工具类，禁止作为跨模块公共 API 出现（§2.1/X09）；GetUnsafe 的 RELEASE 无校验语义仅在本叶实现；
- memory：Arena 溢出降级仅此一叶有权执行 GeneralHeap 分配；禁止在 memory 叶外出现 Tag 记账旁路；
- chan：禁止提供无界容量构造（THR-R03）；禁止被 containers 反向 include；
- eventbus：禁止调用 diag（防环）；派发顺序 = 订阅注册顺序，禁止实现跨组顺序依赖（DEP-R09）；
- jobs：Job 回调内禁止阻塞等待未提交依赖；Job 内禁止创建线程（THR-R06）；禁止提供完成回调接口（C-ARB-1）；
- platform：GetNativeHandle 仅为授权 API（authorization_lists：allowed_modules=[RAHI]，其余模块调用违规）；禁止实现重试策略（§5.1）；
- diag：崩溃报告为诊断产物 internal，非兼容承诺接口（§7）；禁止把 minidump 通道暴露为公共 API；
- binser：禁止写出非 little-endian 标量、禁止 POD 块写出非 trivially-copyable 类型（MEM-R08）；schemaId 登记（0x0001）外不得私设格式；
- runtime：禁止在 Init 之外引入第二个 Fatal 路径（§4.1 唯一允许的 Fatal = 基础设施不可用）。

## 5. 汇总：叶子清单

| # | 叶子 | 职责摘要 | 预估业务 C++ 行数 | 豁免 |
|---|---|---|---|---|
| 1 | base_types（公共类型源+Log/断言） | Handle/Result/MemTag/错误码/日志/断言 | ≈420 | 否 |
| 2 | memory | 分配器族/Arena/Pool/Tag 记账 | ≈470 | 否 |
| 3 | containers | 顺序容器 | ≈380 | 否 |
| 4 | chan | MPSC/SPSC 有界并发队列 | ≈190 | 否 |
| 5 | eventbus | 事件总线 | ≈210 | 否 |
| 6 | jobs | Job System | ≈520 | **是【拆分豁免，待仲裁】** |
| 7 | diag | CrashReporter + CPU 打点 | ≈270 | 否 |
| 8 | platform | 窗口/文件/动态库/路径/时钟 | ≈440 | 否 |
| 9 | binser | 二进制序列化基元 | ≈160 | 否 |
| 10 | runtime | Init/Shutdown/BeginFrame/EndFrame 编排 | ≈300 | 否 |

全模块合计 ≈3360 行；口径对账：§1.6 聚合（3360 = 各叶之和）、§2 各叶明细、本表三处一致。9/10 叶 ≤500 行；jobs ≈520 超限 ≈4% 走豁免仲裁（备选切割线见 L1-6）。

## 6. 遗留标注（移交收口）

1. `rules/engine_rules.yaml` DEP-R07 白名单 `src/core/debug/overlay/`（imgui native）在 Core 详设 v1.1 中**无对应子系统定义**，本次拆分不为其设叶；若该目录启用，需补充详设并走仲裁登记，不属本文档范围。
2. Event ABI 由 v1-evolving 升级 v1-frozen 的动作（C-ARB-5 放行后）归精细设计阶段与 ABI 总表维护，本文档仅记录解锁事实。
3. C-ARB-1~6 全部放行，无 open 工单阻塞叶子精细设计。

## 7. 移交说明

1. 拆分文档完成，提交 **engine-architecture-guardian** 校验：模块内依赖子图无环（§3，拓扑序 base_types → memory → {containers, chan} → {eventbus, binser} → platform → {diag, jobs} → runtime）、粒度合理性（9 叶 ≤500 + 1 项豁免申请）、DEP-R01/MEM-R01/THR-R06/DEP-R03 白名单叶归属一致性、Core 零跨模块出边与 13 条业务→Profiler 边无关性。
2. Guardian 校验通过、jobs 豁免仲裁落定后，10 个叶子进入 **module-designer** 精细设计阶段（API 签名/时序不属于本文档范围）。
3. 冻结面提示给 designer：MemTag v1.1 枚举（11 值）与 ErrorCode 分段为全引擎引用面，精细设计不得在 base_types 之外的叶子复述枚举定义；HandleTable 的 Compact 帧同步点预算（C-ARB-4）语义落 base_types，分帧策略归各 Owner 模块。
