# Core 模块详细设计

> 文档版本：v1.2（2026-11-29）　评审状态：**通过**（架构收口官复审，2026-11-27；v1.2 = 工单包 ⑪~⑲ 批次决议签名级回填修订）
> 【叶子层冻结落卷 2026-11-29】10 叶全部冻结，模块进入拆分后冻结态
> 上位文档：[01 模块DAG](01_modules_dag.md) · [02 分层契约](02_layers_contracts.md) · [03 宪法](03_constitution.md) · [04 运行时模型](04_memory_thread_gpu.md)
> **本模块是全引擎公共类型定义源**：`Handle<T>`、`Result<T>`、`MemTag`、错误码、Job、EventBus 在本文冻结，其余 9 份模块详设只引用不重复定义。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | 不通过 | P1×5（Wait 无界默认值/Event 裸指针/线程标注缺口/Core 感知下游/Arena 溢出回收）+ P2×9 |
| R2 | **通过** | P1 全部落实，P2 全部清理；遗留非阻塞项已并入正文（见 C-ARB-5/6） |
| 回填 | 同步批处理 | 批次 2 叶子评审 UE 对标放行项回填（2026-11-28）：§2.8 Event 类型删冗余 payloadSize + §2.12 Event 签名冻结状态回填（EB-1 已放行，来源 docs/core/eventbus_detailed_design.md v1.1 与归档 docs/arbitration_records/BATCH2-REF-20261128.md） |
| 回填 | 宪法 v1.5 | 工单包 ⑪~⑲ 决议落地（2026-11-29）：§1.2 线程创建权封闭面修订（登记归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md） |
| 回填 | 签名级增补 | 工单包 ⑪~⑲ 决议回填缺口（2026-11-29，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md）：§2.3 MemTag 权威定义 v1.1→v1.2（九新 Tag 增补，枚举 20 值）+ §2.9 增补网络原语组（NW-4）与统一 IO 投递通道（PF-9 ②，§1.2 划界注记同步）；均为签名级增补，不改既有冻结签名、不触碰模块边界与 DAG 边集 |
| 回填 | W-A2 决议回填 | 批次 3 人工仲裁决议回填（2026-11-29，归档 docs/arbitration_records/BATCH3-WA-EDGZ-20261129.md）：错误码登记位 §2.2 的 0x0005 段增补具名码 **NotChunked = 0x0005_0009**（编号分配落定占用）——各模块文档口径所称「Core §7 错误码登记表」即本节错误码编号分段登记位。登记级增补，不改既有登记条目、不触碰模块边界与 DAG 边集 |
| 回填 | 错误码分段登记 | 撞号回填合并执行单（NV-ARB-6 ∪ LC-ARB-6 ∪ ST-ARB-5，含既往 0x000B~0x000E 各段批处理：AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5/NW-ARB-8/PF-ARB-5）——§2.2 分段登记表登记 0x000B~0x0013 九段（合并执行单 2026-11-29，guardian 批处理裁定，依据 guardian 评审报告 2026-11-29）；机读镜像 = rules/engine_rules.yaml error_segments 节同批新建；登记级增补，不改既有登记条目、不触碰模块边界与 DAG 边集 |

---

## 1. 模块定位与边界

### 1.1 单一职责
**吸收一切平台差异 + 提供全引擎公共基础设施**。包含九个子系统：内存、容器、句柄、结果/错误、日志、断言、时间、任务系统、事件总线、平台层（窗口/文件/动态库/路径）、CPU 打点、二进制序列化基元。

### 1.2 明确不做什么（边界裁剪）
- 不含任何渲染/GPU/资源/ECS/游戏概念（连"Mesh""Entity"字样都不允许出现）；
- 不做**异步文件 IO**——异步加载编排属于 Asset 模块，Core 只提供同步阻塞原语供 IO 线程使用（04 §2.1 线程角色；**PF-9 ② 增补注记（2026-11-29）：异步加载编排归 Asset 的划界不变，通用后台落盘投递设施经工单包 ⑪~⑲ 决议增补至 §2.9 统一 IO 投递通道——已决议的跨模块接口增补，非自行扩权**）；
- 不做线程创建的通用封装对外暴露——线程创建权为**封闭白名单面**：经 ARB-D06 登记的**模块自建线程白名单** = Core 内部（Job 工作线程）+ 资源模块专属线程（Asset IO 线程 / Physics 步进线程 + Jolt JobSystem 内部线程池，C-ARB-6 先例）+ Audio 混音线程 + Network 收发线程 + Profiler 采样线程（**v1.5 增补**，工单 AU-1①/NW-1①/PF-2B，登记归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md；白名单封闭、逐条登记、不得泛化）；白名单外模块（含游戏代码）仍一律禁自建，并行只能经 Job System 提交（THR-R06 v1.5）；
- 不提供 GUI/字符串格式化高级库（仅最小 `Log` 格式化）；
- 不做反射系统（组件注册的静态反射由 ECS 模块的编译期设施承担）。

### 1.3 依赖上下（对照 DAG）
- **本模块依赖**：无（仅 C++ 标准库）；
- **允许依赖本模块**：全部模块（Math、RAHI、ECS、Asset、Renderer、Physics、Scene、Editor、App）；
- **禁止的跨模块调用**：Core 调用任何其他模块（DEP-R01，机读 `banned_edges` 首条）；平台条件编译仅限 `src/core/platform/` 目录（DEP-R03）。

---

## 2. 对外 API 契约

> 记法：伪签名（意图级，非实现）。线程标注列遵循 THR-R01。ABI 档位：**v1-frozen**（签名冻结）/ **v1-evolving**（只增不改）/ internal。
> 约定：所有公开类型满足 API-R01（值语义/句柄/span/string_view）；接口不抛异常（API-R04）；类型命名 `PascalCase`，函数 `PascalCase`，成员 `m_` 前缀不用于公共 POD（纯字段）。

### 2.1 句柄（公共类型定义源 ①）— v1-frozen

```
type Handle<T>            // 8 bytes, align 4
  fields: u32 index; u32 generation
  methods: bool IsValid()                       // index != INVALID && gen != 0
  constant: Handle<T> Null                      // {0xFFFFFFFF, 0}
  语义: 解引用点必须校验代际（MEM-R04）；gen=0 表示从未分配过的空槽

type HandleTable<T>        // 【Owner 模块内部专用工具类】——仅供句柄表 Owner 的实现单元使用，
                           //  禁止作为跨模块公共 API 出现（API-R01/X09 定性说明，非豁免公共接口）
  fn Acquire() -> Handle<T>                     // [Owner 主控线程] O(1) 摊还；耗尽返回 Null 并告警
  fn Release(Handle<T>)                         // [Owner 主控线程] O(1)；代际递增；重复释放 = 违规断言
  fn TryGet(Handle<T>) -> T*                    // [Owner 主控线程] O(1)；失效返回 nullptr（MEM-R04 语义）；
                                                //  返回指针仅限当帧同步点内使用（API-R06）
  fn GetUnsafe(Handle<T>) -> T&                 // [Owner 主控线程] O(1)；DEBUG 校验，RELEASE 不校验（热路径）
  fn Compact() -> void                          // [Owner 主控线程] O(n)；仅限编译期标记的帧同步点调用（2.1.1），
                                                //  调用前必须 Publish 槽位迁移事件
```

**2.1.1 句柄所有权语义（全引擎约定，v1-frozen）**
- 句柄表由**单一 Owner 模块**持有；句柄是弱引用票据——持有没有所有权含义；
- 句柄可以被任意模块缓存，但每次解引用都经 Owner 的表校验代际；
- `Compact()` 导致句柄失效，Owner 必须在**编译期标记的帧同步点**调用，且调用前发布事件（见 2.8）。

### 2.2 Result 与错误码（公共类型定义源 ②）— v1-frozen

```
type ErrorCode = u32                       // 0 = OK
  编号分段（全局唯一，新模块申请新段须登记本文档）：
  0x0000_0000        OK
  0x0001_xxxx  Core      （含通用段：0x0001_0001 OutOfMemory / 0002 InvalidParam
                          0003 Timeout / 0004 Cancelled / 0005 NotFound / 0006 AlreadyExists
                          0007 NotSupported / 0008 Busy / 0009 InternalFatal）
  0x0002_xxxx  Math      （预留给数值域错误）
  0x0003_xxxx  RAHI      （0001 DeviceLost / 0002 OutOfDeviceMemory / 0003 ShaderCompileFailed
                          0004 SurfaceLost / 0005 UnsupportedFeature / 0006 InvalidHandle
                          ……000F InternalUnexpected / 0010 UploadQueueFull——上传排队满
                          backpressure 具名上报【M6-ARB-20261201 决议 A，2026-12-01】登记级增补，
                          rahi_abi.h 权威定义；归档 docs/arbitration_records/M6-ARB-20261201.md）
  0x0004_xxxx  ECS
  0x0005_xxxx  Asset     （0001 NotFound / 0002 CorruptData / 0003 VersionMismatch
                          0004 DependencyCycle / 0005 DecodeFailed / 0006 UploadFailed
                          0007 MigratorMissing / 0008 MigrationFailed（A-ARB-5 配套，asset_errors.h 镜像登记）
                          0009 NotChunked——非分块资产请求块表/块表不可用
                          【W-A2 决议 A，2026-11-29】经 ARB 通道落定占用；归档 BATCH3-WA-EDGZ-20261129.md）
  0x0006_xxxx  Renderer
  0x0007_xxxx  Physics
  0x0008_xxxx  Scene
  0x0009_xxxx  Editor
  0x000A_xxxx  App
  0x000B_xxxx  Animation （动画采样/骨骼姿势/混合域错误——姿势上限/采样失败类；AN-ARB-8 批处理）
  0x000C_xxxx  Input     （输入设备/绑定映射域错误——设备不可用/绑定失效类；IN-ARB-4 批处理）
  0x000D_xxxx  Audio     （音频设备/混音/资源解码域错误——DeviceLost/MixerFail 类；AU-ARB-5 批处理）
  0x000E_xxxx  UI        （0001 GraphicNotReady / 0002 StyleResourceMismatch / 0003 ElementNotFound；UI-ARB-5 批处理）
  0x000F_xxxx  Network   （socket/监听/帧收发域错误——ListenFailed 等；NW-ARB-8 批处理）
  0x0010_xxxx  Profiler  （0001 ExportFailed / 0002 NotEnabled / 0003 ZoneRegisterFailed / 0004 ExportConflict；PF-ARB-5 批处理）
  0x0011_xxxx  Navigation（导航查询/烘焙/存储域错误——PathNotFound/OutOfRange 等；NV-ARB-6 批处理）
  0x0012_xxxx  Localization（本地化表回退链/表槽位耗尽域错误——TextNotFound/TableSlotExhausted 等；LC-ARB-6 批处理）
  0x0013_xxxx  Streaming （0001 RequestInvalid / 0002 QueueCapacityExceeded / 0003 AlreadyFinished / 0004 BatchHandleInvalid / 0005 PolicyInvalid；ST-ARB-5 批处理）

type Result<T>
  fields: ErrorCode code; T value               // T 为 void 特化时仅存 code
  methods: bool IsOk(); bool IsErr()
           T Unwrap()            // 仅 DEBUG 构建可用：Err 时断言；RELEASE 构建编译期禁用，
                                 //  调用点必须改用 TryUnwrap / ValueOr
           ErrorCode TryUnwrap(T& out)   // [RELEASE 安全] 返回错误码，成功时写出值
           T ValueOr(T fallback)         // [RELEASE 安全] Err 时返回 fallback 并记 Warn 日志（不静默，API-R04 精神）
  fn MakeOk(T) -> Result<T>; fn MakeErr(ErrorCode, ctx: string_view) -> Result<T>
     // MakeErr 额外经 Log 输出上下文（错误不静默，API-R04）
```

> 错误码登记注记（编号分配权唯一登记位 = 本节错误码编号分段）：0007/0008 为 A-ARB-5 配套迁移器失败码（asset_errors.h 镜像登记）；**0009 NotChunked = 0x0005_0009【W-A2 决议 A，2026-11-29】经 ARB 通道落定占用**（语义 = 非分块资产请求块表/块表不可用；方案 B——复用 0001 NotFound + 原因链文本区分——否决留档，避免语义过载污染 AS-3 LoadChunked 分流失败链）；跨模块文档口径所称「Core §7 错误码登记表」即本节登记位；归档 docs/arbitration_records/BATCH3-WA-EDGZ-20261129.md。

> 错误码登记注记二（**合并执行单 2026-11-29，guardian 批处理裁定**——依据 guardian 评审报告 2026-11-29）：0x000B~0x0013 九段按登记序（0x000B→…→0x0013）一次性落定登记（撞号回填合并执行单 = **NV-ARB-6 ∪ LC-ARB-6 ∪ ST-ARB-5**，含既往 0x000B~0x000E 各段批处理工单 AN-ARB-8/IN-ARB-4/AU-ARB-5/UI-ARB-5/NW-ARB-8/PF-ARB-5——各段原批处理引用在案文档不逐一改，仅权威源两处落定：本节登记表 + rules/engine_rules.yaml error_segments 节）；各段语义一句话见上表，各模块详设段子表为其段内具名码权威子表；机读镜像 = rules/engine_rules.yaml **error_segments 节**（同批新建，先建键再登记——AN-ARB-8 执行注记先例口径）。**0x0002_0005 撞号收口注记同步**：该撞号发生于 Asset §7 schemaId 0x0002 子格式登记面（非本节错误码分段面），收口口径 = **登记序 Audio 在先（AU-ARB-3）**，navigation .knav 子格式编号顺延（NV-ARB-8 承接，Asset §7 落账）——注记随本合并执行单同步落账。登记级增补，不改既有登记条目、不触碰模块边界与 DAG 边集。

### 2.3 内存（MEM-R01/R02/R03）— v1-frozen（分配策略）/ v1-evolving（统计字段）

```
enum MemTag : u8 { PerFrame, Asset, ECS, Renderer, Physics, Editor, String, Temp, Serialization, RAHI, Scene,
                   Animation, Input, Audio, UI, Network, Profiler, Navigation, Localization, Streaming }
                                                  // 枚举 20 值
  // 枚举版本递增记录：
  //  v1-frozen → v1.1 修订（ARB-D06，人工决议 R-ARB-6+S-ARB-5，2026-11-28）——
  //   增补 MemTag=RAHI 与 MemTag=Scene 两值：RAHI 内部内存（命令池/staging/句柄表）记 Tag=RAHI，
  //   Scene 活跃 transition 上下文记 Tag=Scene（UE LLM tag 按子系统独立注册口径采纳，
  //   FLLMTagDef/LLM_SCOPE 同构）；方案 B（借用 Tag=Temp + 面板标注"含 RAHI"）否决，临时口径作废
  //  v1.1 → v1.2 修订（工单包 ⑪~⑲ 人工决议，2026-11-29，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md；
  //   同批宪法 THR-R06 v1.5 三增补）——增补九新 Tag：Animation/Input/Audio/UI/Network/Profiler/
  //   Navigation/Localization/Streaming，各模块内部记账归位（UE LLM 子系统 tag 独立注册同构口径）；
  //   各模块详设 §9 对应 MemTag 工单（AN-ARB-3/IN-ARB-3/AU-ARB-4/UI-ARB-4/NW-ARB-2/PF-ARB-1/
  //   NV-ARB-2/LC-ARB-2/ST-ARB-2）同批结项；既有 11 值编号与语义零改动

fn MemAlloc(size, align, MemTag) -> void*        // [Any]；失败返回 nullptr（不抛不 panic，策略见 §5）
fn MemFree(void*)                                // [Any]；O(1)
fn MemQueryStats(MemTag) -> MemStats             // [Any]；O(tag 数) 恒定
type MemStats { u64 liveBytes; u64 liveCount; u64 allocRatePerSec; u64 peakBytes }

type FrameArena                                  // [Game]（或绑定创建线程）
  fn Init(capacity_bytes); fn Shutdown()         // 前后两端显式
  fn Alloc(size, align) -> void*                 // O(1) bump；容量耗尽 → 报警 + 经溢出链表转 GeneralHeap
                                                 //  （Tag=PerFrame）；溢出分配登记于溢出链表，
                                                 //  Reset() 时统一 MemFree 回收（回收语义见 §5.1 表）
  fn Reset()                                     // O(1) + O(溢出项数)：复位指针并回收溢出链表；
                                                 //  禁止跨帧持有（MEM-R02）
  fn SavePoint()/RestoreTo(SavePoint)            // O(1) 栈式回滚（提取阶段局部使用）

type PoolAllocator<T>                            // [Game]；固定尺寸对象池
  fn Alloc() -> T*; fn Free(T*)                  // O(1)
```

约束：引擎容器必须绑定引擎 allocator（MEM-R01）；`new/delete` 直呼仅允许 `src/core/memory/` 内部实现。

### 2.4 容器 — v1-evolving（成员函数只增）

```
type Vector<T>, HashMap<K,V>, String, StringView包装, SparseSet<T>, RingBuffer<T>, MPSCQueue<T>, SPSCQueue<T>
  语义要点（契约级，非实现）：
  - SparseSet<T>: Add/Remove/Contains O(1)；密集数组连续（供 ECS 复用与缓存友好迭代）
  - MPSCQueue<T>: 多生产者单消费者，Pop O(1) 摊还，Lock-free；【有界变体契约】支持构造期容量
    上界，Push 满载时语义由构造参数选择 {TryPush(返回 false) / BlockingPush(阻塞节流)}
    （04 §2.3 跨线程通道合规载体；THR-R03 禁无界）
  - SPSCQueue<T>: 单生产者单消费者，TryPush/TryPop O(1)，有界容量（THR-R03 禁无界）
  - 全部容器的增删接口线程标注 [非并发]，除 MPSC/SPSC 显式标注并发语义
```

### 2.5 日志与断言 — v1-frozen

```
enum LogLevel : u8 { Trace, Debug, Info, Warn, Error, Fatal }
fn Log(LogLevel, channel: string_view, fmt...)   // [Any]；Fatal 在输出后触发崩溃报告（§5.3）
fn KASSERT(cond, msg...)                         // DEBUG 必然生效；RELEASE 由构建开关
                                                 // KESTREL_ASSERT_LEVEL: {Off, Minimal, Full}
fn Verify(cond, msg...)                          // RELEASE 也生效的硬断言（不可恢复错误）
```

### 2.6 时间 — v1-frozen

```
type FrameTime { u64 frameIndex; f64 deltaSeconds; f64 unscaledDelta; f32 timeScale; f64 elapsedTime }
fn BeginFrame() -> FrameTime                     // [Game]
fn NowSeconds() -> f64                           // [Any]；单调时钟
fn CpuTick()/CpuTickToSeconds(tick)              // [Any]；打点用
```

### 2.7 任务系统（Job System，THR-R03/R06）— v1-frozen（语义）/ v1-evolving（API 扩展）

```
enum JobQueue : u8 { Parallel, Background }      // Parallel: 帧内短任务; Background: 后台长任务
                                                 // 命名说明：与 RAHI 的 GPU QueueType（Graphics/Transfer/
                                                 //  Compute）同名异义，故本模块队列枚举命名为 JobQueue
type JobHandle { u32 id; u32 gen }               // 复用 Handle 语义
type JobDesc { fn: Fn<void(JobContext&)>; deps: span<JobHandle>; queue: JobQueue; tag: string_view }

fn Submit(JobDesc) -> JobHandle                  // [Any]；O(1)
fn Wait(JobHandle, timeout_ms: u32) -> ErrorCode             // [Any]；timeout_ms 为必填参数（无默认值，
                                                             // THR-R08：禁止无界等待）；超时返回 Timeout
fn WaitAll(span<JobHandle>, timeout_ms) -> ErrorCode
fn WorkerCount() -> u32                          // 启动时确定
fn IsInWorkerThread() -> bool                    // Job 内嵌套 Wait 的合法性检查用

JobContext { fn Sub(JobDesc) -> JobHandle        // 子任务（fork/join）；深度上限 64
             fn ShouldCancel() -> bool }
约束：Job 回调内禁止阻塞等待未提交依赖（死锁 = 违规）；Job 内禁止创建线程（THR-R06）
```

### 2.8 事件总线（API-R05 通道 ②，DEP-R09）— v1-frozen

```
type EventId = u32                               // 注册制：RegisterEvent(name) -> EventId，全局唯一
type Event { EventId id; u16 typeTag; span<const u8> payload }
  // payload：发布者提供的只读字节块（span 非裸指针，满足 API-R01），发布者保证至本帧末有效；
  // typeTag 标识载荷布局（注册制）。冗余 payloadSize 字段已删除（EB-1 已放行，2026-11-28 批次 2
  // 叶子评审 UE 对标：span 长度即唯一长度真值源，杜绝双源不一致；UE FMulticastDelegate 无独立
  // 长度字段的对标同构）。生命周期契约 = 本帧末有效零拷贝（C-ARB-5 放行口径）。
  // Event 签名随 EB-1 收口冻结 v1-frozen（2026-11-28 同步批处理，§2.12 总表已回填；
  // 后续任何变更走 ARB-D06）。
fn RegisterEvent(name) -> EventId                // [Game]（仅装配/初始化期调用）
fn Subscribe(EventId, fn: Fn<void(const Event&)>, group: u8=0) -> SubToken   // [Game]
fn Unsubscribe(SubToken)                         // [Game]
fn Publish(Event)                                // [Any→Game 投递]：非主线程 Publish 仅入队，
                                                 // 主线程同步点统一派发（THR-R02 保障，见 §4.2）
约束（DEP-R09 [ARB]）：发布者不得依赖订阅者行为；同一帧内事件投递顺序 = 订阅注册顺序，不可依赖跨组顺序
```

### 2.9 平台层 — v1-frozen（抽象）/ v1-evolving（能力查询字段）

```
type PlatformWindow { 内部句柄不外泄 }           // 图形后端通过它创建 surface
  fn GetNativeHandle() -> OpaqueHandle           // 【授权 API】仅暴露给图形后端适配层（授权名单登记于
                                                 //  rules/engine_rules.yaml；其余模块禁止调用）
  fn GetFramebufferSize() -> (u32 w, u32 h)      // [Any]
  fn SetTitle(string_view); fn RequestClose(); fn ShouldClose() -> bool   // [Game]
  事件：WindowSizeChanged / FocusLost / FocusGained / CloseRequested → 事件总线

type FileSystem                                  // 阻塞 IO 原语族：仅允许 IO 线程调用（THR-R04 边界）
  fn ReadFileBlocking(path, allocator) -> Result<OwnedBuffer>   // [IO 线程专用]
  fn WriteFileBlocking(path, span<const u8>) -> ErrorCode       // [IO 线程]
  fn QueryFileInfo(path) -> Result<FileInfo{size, mtime, isDir}>            // [IO 线程]
  fn ListDirectory(path, allocator) -> Result<OwnedBuffer>      // [IO 线程]；返回字节块内含 FileInfo 记录，
                                                                //  所有权归调用方（经 allocator 释放）
  fn Watch(path, callback) -> WatchToken          // [Game]；热重载文件监视（回调投递到 Game 线程事件队列）
  fn Unwatch(WatchToken)                         // [Game]

── 网络原语组（NW-4 落定增补，2026-11-29，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md；
   IN-ARB-10 跨模块接口增补先例同构——v1-evolving 只增通道，不改本节既有冻结签名）──
type SocketHandle                                // 句柄票据（复用 Handle 语义；Owner=Core 平台层）
type Endpoint                                    // POD 值语义（地址族/地址/端口三元）
fn ResolveEndpoint(host: string_view, port: u16) -> Result<Endpoint>   // [IO 线程专用]；端点地址解析
                                                 //  （阻塞解析限 IO 线程，THR-R04 边界）
fn SocketOpen(Endpoint, NonBlocking) -> Result<SocketHandle>   // [Game]；仅创建——非阻塞标记构造期固定，
                                                 //  不提供阻塞 socket 收发面
fn SocketSendNonBlocking(SocketHandle, span<const u8>) -> Result<u32>  // [Network 收发线程]；非阻塞收发；
                                                 //  部分写/EAGAIN → TryAgain（复用 Core 通用段
                                                 //  0x0001_0008 Busy），重试策略归调用方自持
fn SocketRecvNonBlocking(SocketHandle, span<u8>) -> Result<u32>        // [Network 收发线程]；无数据 → TryAgain
fn SocketPollWait(span<PollDesc>, timeout_ms: u32) -> Result<PollResult>  // 非阻塞超时原语（THR-R08 有界，
                                                 //  timeout_ms 必填无默认值）；[Network 收发线程]
fn SocketClose(SocketHandle) -> ErrorCode        // [Game]；终态幂等
边界：Core 仅提供 socket 非阻塞收发/端点解析/超时原语，不做协议栈——连接管理/重试策略/编解码/
分帧协议均归 Network 模块；Network 经该面获取 socket 能力（不自行封装平台 socket API，
DEP-R03 平台层封闭面）

── 统一 IO 投递通道（PF-9 ② 落定增补，2026-11-29 同批归档；跨模块接口增补，
   IN-ARB-10 同构时点约束——消费模块编码前需完成本回填，本回填完成即解除）──
type IoSubmitToken                               // 投递票据（值语义；Owner=Core 投递通道）
fn IoSubmitWrite(path, span<const u8>) -> Result<IoSubmitToken>  // [Any]；通用后台落盘投递设施：入队后
                                                 //  由 Core IO 执行面在 IO 线程完成写盘（THR-R04 边界），
                                                 //  投递点立即返回零阻塞（队列有界，满载 → 0x0001_0008）
fn IoSubmitPoll(IoSubmitToken) -> ErrorCode      // [Any]；有界轮询完成态（Pending/Done/Err——错误码透传）；
                                                 //  无完成回调派发面（对齐 Job"无完成回调"契约决策，
                                                 //  调用方经轮询感知，THR-R08 有界）
PF-F（4A）回执契约：Pending 包含取消请求已发出但执行尚未停止的状态。
Done 或终态 Err 只在对应票据的后台访问已结束时发布，包括文件提交或撤销清理。
已接单票据须保持可轮询至消费侧确认终态。未获票据的投递失败不产生后台工作。
边界：仅提供"投递 + 后台执行 + 有界完成感知"通用设施，不做任何业务格式/打包/压缩策略；
典型消费 = Profiler 导出组装后经该通道落盘（Profiler 导出面零自有落盘线程，PF-2B 白名单口径不变）

fn LoadDynamicLibrary(path) -> Result<LibHandle>  // [Game]；插件装配用（App 依赖）
type Paths { fn EngineRoot(); fn AssetsRoot(); fn UserdataRoot(); fn CacheRoot() }  // [Any]
```

关停监督及进程终止原语由 [Core platform §2.1](core/platform_detailed_design.md) 定义。平台持有的监督线程在普通 Core 运行态关停后继续有效，由 App 在最后一个关停步骤完成后停用并 join。

### 2.10 CPU 打点 — v1-frozen

```
fn BeginZone(name: string_view) / EndZone()      // [Any]；嵌套深度上限 32；开销 <100ns
fn ZoneCounter(name, delta)                      // 计数器式打点（DrawCall 等）
宏 ZoneScoped(name)                              // RAII 便捷形式（非"实现细节"，是标注设施）
```

### 2.11 二进制序列化基元（供 Asset/Scene 复用）— v1-evolving

```
type BinaryWriter / BinaryReader                 // [Any]；绑定引擎 allocator（MEM-R01）
  Write/Read: u8..u64, i8..i64, f32, f64, bool, span<T>（POD 块拷贝）
  fn WriteVersionedHeader(u16 schemaId, u16 version) / ReadVersionedHeader() -> Result<Header>
  契约：所有写出的多字节标量为 little-endian；非 trivially-copyable 类型禁止 POD 块写出（MEM-R08）
```

### 2.12 ABI 稳定性总表

| 接口组 | 档位 | 说明 |
|---|---|---|
| Handle / Result / ErrorCode 分段 / MemTag 枚举值 / FrameTime | **v1-frozen** | 全引擎公共类型源，任何变更走 ARB-D06（MemTag 已按此流程完成 v1.1→v1.2 修订：v1.1 = ARB-D06 + 人工决议 R-ARB-6+S-ARB-5，2026-11-28，增补 RAHI/Scene 两值；v1.2 = 工单包 ⑪~⑲ 人工决议，2026-11-29，增补 Animation/Input/Audio/UI/Network/Profiler/Navigation/Localization/Streaming 九值，见 §2.3 枚举版本递增记录；ErrorCode 分段 0x0005 段 0009 NotChunked = W-A2 决议 A 落定占用增补，2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md——登记级具名码增补，非签名变更；ErrorCode 分段 0x000B~0x0013 九段登记 = 合并执行单 2026-11-29，guardian 批处理裁定——登记级分段落位，非签名变更） |
| Event 事件总线签名 | **v1-frozen** | **已随 EB-1 收口冻结（2026-11-28 批次 2 叶子评审 UE 对标放行，同步批处理回填）**：冗余 payloadSize 字段删除、span 长度即真值（docs/core/eventbus_detailed_design.md §2.2）；payload 生命周期契约"本帧末有效"零拷贝（C-ARB-5 放行口径）落定；后续任何变更走 ARB-D06 |
| Job Submit/Wait 语义、FrameArena 语义、容器语义 | v1-frozen（语义） | 实现可变，行为契约冻结 |
| 容器成员函数、MemStats 字段、Binary 基元、平台能力查询 | v1-evolving | 只允许新增 |
| §2.9 网络原语组（NW-4）与统一 IO 投递通道（PF-9 ②） | v1-evolving | **工单包 ⑪~⑲ 决议增补（2026-11-29，归档 MODULE-BATCH-ARB11-19）**：v1-evolving 只增通道，不改既有 §2.9 冻结签名；后续变更走 ARB-D06 |
| **§2.9 FileSystem 阻塞 IO 原语族**（ReadFileBlocking/WriteFileBlocking/QueryFileInfo/ListDirectory/Watch/Unwatch） | **v1-frozen** | **PF-9② IO 投递通道边界依据（显式档位登记，2026-11-29 工单包 ⑪~⑲ 同批）**：统一 IO 投递通道为 **v1-evolving 增补通道**，其落盘执行**复用 FileSystem 既有阻塞 IO 原语**（IO 线程执行面，THR-R04），投递通道增补不触碰、不扩写本族任何既有签名——**不越 v1-frozen 面**；后续本族任何变更走 ARB-D06 |
| overlay WindowBinding 封装 API（§2.13） | v1-evolving | 补录（GOV-DEP-R07-1，ED-ARB-4 方案 A）；叶子归属评审收口后定档 |
| HandleTable 内部布局、日志后端、打点缓冲 | internal | 不承诺 |

### 2.13 调试覆盖层窗口绑定（src/core/debug/overlay/）— v1-evolving（补录：GOV-DEP-R07-1）

> 来源标注：**ED-ARB-4 决议锚点 + guardian 批次 2 收口判定 C，2026-11-28**。本节为轻量补录工单 GOV-DEP-R07-1 的详设落点，随本章节走常规评审收口。

**职责边界（裁剪）**：
- 仅提供**窗口原生句柄绑定封装 API**——ED-ARB-4 方案 A：Editor 不直接持有窗口原生句柄，经本白名单目录的绑定封装 API 获取（机读规则 DEP-R07 `allowed_dirs` 已含 `src/core/debug/overlay/`，调试覆盖层白名单）；
- **零业务逻辑**：不含 GUI 面板/布局/绘制逻辑（编辑器 UI 归 Editor 模块），不含窗口创建与生命周期管理（归 §2.9 平台层），不含 imgui 后端装配决策（随叶子归属评审一并落定）；
- 本目录**叶子归属（platform 叶扩展 vs 独立小叶）随本补录章节走常规评审收口，收口不拍板**（登记于 §9：GOV-DEP-R07-1）。

**对外 API 契约（签名级占位，非实现）**：

```
type WindowBinding                                   // 封装入口（本目录仅此一组公开符号；内部布局不承诺）
  fn Bind(PlatformWindow&) -> Result<OverlayBinding>  // [Game]；经 PlatformWindow 抽象完成原生句柄绑定，
                                                      //  绑定票据 OverlayBinding 为值语义（API-R01），
                                                      //  不向调用方直接暴露 OpaqueHandle（对齐 2.9 授权语义）
  fn Unbind(OverlayBinding) -> ErrorCode              // [Game]；释放绑定；重复 Unbind 返回 InvalidParam
fn OverlayBindingQuery(OverlayBinding) -> OpaqueHandle  // 【授权 API 候选】仅 Editor/调试覆盖层调用；
                                                        //  授权名单同步 rules/engine_rules.yaml 待叶子归属
                                                        //  评审收口后一并登记
```

约束：本目录不得新增对其他模块的依赖边（DEP-R01）；线程标注遵循 THR-R01；错误码使用 Core 段（0x0001_xxxx）。

---

## 3. 数据模型

### 3.1 Handle<T>
- 布局：`{ u32 index; u32 gen }`，8 字节，align 4，trivially copyable，可安全 memmove/序列化；
- `index` 全 1 位（0xFFFFFFFF）+ `gen=0` 为 Null；`gen` 从 1 起递增，回绕由 Owner 表保证 ≥2^32 次释放才可能（回绕告警）；
- 所有权：表归 Owner 模块；句柄为弱票据；**禁止**：把 `T*`/`T&` 缓存超过同步点（MEM-R03/API-R06）；禁止从句柄推导裸指针后跨同步点持有。

### 3.2 Result<T>
- 布局：`{ ErrorCode (4B); T }`，align = alignof(T)，size = 4 + sizeof(T)（对齐到 max(4, alignof(T))）；
- 所有权：值语义自带；禁止堆上持有 Result（用完即弃）。

### 3.3 FrameArena
- 内存布局：单个连续块（启动时按配置一次性 MemAlloc，Tag=PerFrame）；bump 指针 + 可选 SavePoint 栈；
- 所有权：分配出的内存归 Arena，所有者即 Arena 创建者（每线程独立 Arena）；禁止 Arena 内存写入长期容器（MEM-R02，§5.1 有降级）。

### 3.4 禁止持有的指针/引用类型（对照 ECS-R02/API-R06/MEM-R03）
1. 公共接口返回/参数中的模块内部对象裸指针（API-R01）；
2. 组件内任何指针/引用/智能指针（ECS-R02，由 ECS 文档细化）；
3. FrameArena 分配内存的指针存入生命周期超过一帧的容器；
4. `std::shared_ptr` / `std::unique_ptr` 作为跨模块所有权语义（Asset 的引用计数为引擎自管原子计数，**非 shared_ptr**，MEM-R03）；
5. 跨线程裸引用共享可变对象（必须走队列/双缓冲，THR-R03）。

---

## 4. 关键流程时序（文本）

### 4.1 初始化（由 App 装配层驱动，Core 最先）

```
App → Core::Init(EngineConfig{ workerCount, arenaSizes, logLevel, allocProfile })
  ├─ 分配器族就绪（GeneralHeap + 各线程 FrameArena 惰性创建）
  ├─ Job 系统启动：仅创建 WorkerCount-1 工作线程；IO 线程创建权归资源模块自身（Core 不感知下游模块，
  │   仅在 EngineConfig 提供 ioThreadQuota 配额与线程优先级原语）——IO 线程归属 = C-ARB-6 待仲裁，
  │   当前表述按"资源模块自建"方案（机读规则 THR-R06 allowed_dirs 与此一致）
  ├─ 事件总线注册表清空，注册内置事件（WindowSizeChanged 等）
  ├─ 日志后端初始化（控制台 + 可选文件）
  └─ 返回 Result<void>；失败 = 基础设施不可用，App 直接退出（唯一允许的 Fatal 路径）
等待点：无（Core 初始化必须同步完成，<50ms 预算）
```

### 4.2 每帧更新（Game 主线程驱动）

```
BeginFrame() → FrameTime
  ├─ [同步点 S0] 派发事件队列中上一帧累积的跨线程 Publish（2.8 语义）
  ├─ 更新 timeScale/delta
  └─ 返回 FrameTime 给 App → 各模块以 FrameTime 为输入开始更新
帧末: EndFrame() → 各线程 FrameArena.Reset()（仅在本线程）→ 打点缓冲换页
```

### 4.3 关停（THR-R09 的 Core 部分）

```
App → Core::Shutdown()
  ├─ Job: 等待全部活动 Job（有界超时 5s）→ 超时项强制标记 Cancelled → 取消信号广播后二次有界 join（2s）
  │   → 仍未退出者 = join 未确认退出（2026-11-29 收口修订：detach 废止——detach/Fatal 日志
  │     非线程退出证明，续行析构与 worker 构成竞态）→ Fatal 日志 + 进程级终止兜底
  │     ProcessTerminate(3)（core/jobs §4.4 v1.2、App §4.5；残留上下文交 OS 回收）
  ├─ 事件总线：拒绝新订阅，清空队列
  ├─ 日志 flush；打点缓冲落盘（若启用导出）
  └─ 分配器自检：MemTag 逐项残留统计 → 非零残留 = Error 日志（不阻塞退出）
```

### 4.4 异步路径样例（Job fork/join）

```
Game: h1 = Submit({任务A, deps:{} , Parallel})
Game: h2 = Submit({任务B, deps:{h1}})            // 依赖由 Job 系统保证次序
Game: Wait(h2, timeout=8ms)                       // 帧内等待点；超时 → 下一帧重试（调用方策略）
Worker(任务A 完成) → 自动释放 h1 依赖 → 调度任务B
回调时机：Job 无"完成回调"概念（回调=提交后续 Job），避免回调地狱与线程亲和混乱（契约决策）
```

---

## 5. 异常与失败路径

### 5.1 失败路径表

| 失败 | 处理 | 降级/隔离 |
|---|---|---|
| MemAlloc 失败（OS 层） | 返回 nullptr；调用方转 `Result::OutOfMemory` | 非 Fatal：调用方决定（丢帧/驱逐资源）；GeneralHeap 预留 16MB 应急储备供日志/崩溃报告使用 |
| FrameArena 容量耗尽 | 报警日志 + ZoneCounter 记录溢出量 + 转溢出链表经 GeneralHeap 分配（Tag=PerFrame） | 不崩溃；溢出项登记于链表，`Reset()` 统一 MemFree 回收（无泄漏）；连续 3 帧溢出 → 性能面板红色（配置错误信号） |
| Job 死锁嫌疑 | Wait 全部必须显式传入有界超时（THR-R08）；Job 系统启动 watchdog 线程检测 10s 无进展的依赖环 | 记 Fatal 日志 + 强制打破等待（相关句柄标记 Cancelled），不进程级 panic |
| 断言失败（KASSERT/Verify） | DEBUG：中断进调试器；RELEASE Verify：写崩溃报告后走 §5.3 | 崩溃报告含：线程、MemTag 统计、打点尾部、事件队列快照 |
| 平台 API 失败（窗口/文件） | 转 Result 错误码，Core 不做重试策略 | 窗口类失败交 App 决定；文件类失败交 Asset 决定 |
| 未知异常逃逸到 Core 边界 | 公共边界 catch-all（API-R04）：拦截 → Fatal 日志 → §5.3 | `-fno-exceptions` 平台：以错误码路径编译验证（CI） |
| IO 投递队列满载（§2.9 投递通道） | IoSubmitWrite 返回 0x0001_0008 Busy（不静默丢弃） | 调用方下帧重试投递；已入队票据不受影响 |

### 5.2 崩溃隔离方案
- Core 提供 CrashReporter：信号处理器（SIGSEGV/BUS/ABRT/FPE）→ 受限分配器（应急储备）写 minidump + 日志快照 → `std::abort`；
- 模块级隔离由 App 层实现（Editor 面板崩溃不拖垮 Runtime 是 ARB-D05 选项 B 的动机，当前同进程方案接受此风险，见 07 D6）；
- Job 内异常（若启用异常构建）：JobContext 捕获 → JobHandle 标记 Failed → Wait 返回 InternalFatal（不进程级传播）。

---

## 6. 性能预算与约束

| 项 | 预算 | 依据 |
|---|---|---|
| Core 每帧固定开销（BeginFrame/EndFrame/事件派发） | ≤ 0.2ms [Game] | PERF-R02 8ms 预算的 2.5% |
| Zone 打点开销 | <100ns/次，嵌套 ≤32 | §2.10 |
| MemAlloc 摊还 | O(1)，<200ns（GeneralHeap 小对象路径） | 稳态 0 分配（MEM-R05）使其主要服务加载期 |
| 事件派发 | O(订阅数)；1 万订阅 <0.15ms（含于 0.2ms 帧预算内）；单帧 ≤1000 事件告警 | 07 T6 事件风暴监控 |
| Submit/Wait | O(1)；Wait 忙等上限 64µs 后转入阻塞 | Job 通用基准 |
| FrameArena Alloc/Reset | O(1) | — |
| IO 投递点（IoSubmitWrite） | O(1) 入队 <1µs（[Any]，零阻塞） | §2.9 投递通道增补面 |
| Job 系统常驻内存 | ≤ 8MB（队列+上下文，worker≤16 核假设） | — |
| Core 总驻留（不含 Arena 容量） | ≤ 32MB | MemTag=Temp（O-7 统一表述） |

**热点函数**：HandleTable.TryGet/GetUnsafe（全引擎热路径，O(1) 且 RELEASE 无分支预测惩罚设计）、MPSC 入队、FrameArena bump。**压测验收**：M0 验收含 100 万句柄 Acquire/Release/GetUnsafe 基准（<50ms）、4 线程 Job fork/join 往返 <10µs、事件 1 万订阅派发 <0.15ms。

**性能风险点**：GetUnsafe 绕过代际校验被滥用 → 悬垂访问（缓解：DEBUG 全校验 + R4 句柄追踪）；事件 Payload 生命周期违规（契约：本帧末有效）。

---

## 7. 序列化/持久化规则

- Core 仅提供基元（2.11）；**所有持久化格式 schema 归属各数据模块**（Asset 归 Asset、Scene 归 Scene）；
- 版本头统一：`{ u16 schemaId, u16 version }`；schemaId 全局登记表（新增持久化格式必须先在此登记）：

| schemaId | 归属模块 | 格式 |
|---|---|---|
| 0x0001 | Core | 序列化基元自测块（保留） |
| 0x0002 | Asset | 资源运行时格式（.ktex/.kmesh/…，子格式编号由 Asset 详设登记） |
| 0x0003 | Scene | .kscene / .kprefab / .kbin |
| 0x0004 | Renderer | 着色器缓存（待 ARB-D11 落定后生效） |
- 兼容规则（全引擎统一）：字段只增不改位宽；废弃字段保留编号不复用；主版本升级 = 新文件分身 + 迁移器（由归属模块实现，Scene 层已有迁移器链约定，05 §3.2）；
- MemTag 统计、打点缓冲、崩溃报告为诊断产物，非兼容承诺接口（internal）。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 句柄 | Acquire 耗尽返回 Null；Release 后代际递增且旧句柄 TryGet=nullptr；Null 句柄全 API 幂等安全；Compact 后旧句柄失效；2^31 次释放回绕告警（加速模拟） |
| Result | Unwrap Err 断言；MakeErr 上下文落日志；void 特化 |
| 内存 | FrameArena 溢出降级路径；SavePoint/Restore 嵌套；MemTag 统计守恒（Alloc/Free 配对）；对齐边界（align=64/256）；MemTag v1.2 九新 Tag 统计隔离（各新 Tag 独立计数互不串账） |
| 容器 | MPSC 多线程压测（8 生产 × 10^6 项零丢失）；SparseSet 密集性不变量；RingBuffer 覆写策略 |
| Job | fork/join 深度上限；依赖环检测（watchdog）；Wait 超时语义；嵌套 Wait 死锁用例；Worker 内嵌套 Wait 合法性 |
| 事件 | 注册唯一性；跨线程 Publish 次序（同步点派发）；Unsubscribe 后不再投递；Payload 本帧有效契约测试 |
| 平台 | 5 平台 CI 冒烟：窗口创建/销毁、文件读写权限失败路径、动态库加载失败路径、路径常量存在性 |
| 网络 | socket 非阻塞收发往返；EAGAIN→TryAgain 语义；PollWait 超时有界性（THR-R08）；解析失败路径 |
| IO 投递 | 投递→后台落盘→轮询完成全链；队列满载 Busy 拒绝不静默丢弃；错误码透传；投递票据幂等 |
| 序列化 | 版本头往返；endianness 固定；非 POD 类型拒绝编译（static_assert 路径） |
| 崩溃 | 崩溃报告生成（受控 SIGSEGV 注入测试）、应急储备分配器可用性 |
| 错误码分段 | 0x000B~0x0013 九段机读镜像核对（engine_rules.yaml error_segments 与本节登记表逐段 module/语义一致——合并执行单 2026-11-29，guardian 批处理裁定） |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| C-ARB-1 | Job"无完成回调"的契约是否接受（后续 Job 依赖替代回调） | 新增 | 若玩法层强需求回调，需评估线程亲和语义（ARB-D06 走宪法修订） |
| C-ARB-2 | FrameArena 溢出降级到 GeneralHeap vs 硬断言 | 新增 | 当前选择降级（可用性优先）；硬断言派主张尽早暴露配置错误 |
| C-ARB-3 | `-fno-exceptions` 是否为全平台强制（当前：iOS/Android 强制，桌面可选） | API-R04 | 影响第三方库选型（Jolt 无异常构建官方支持良好） |
| C-ARB-4 | HandleTable Compact 的帧同步点预算（全表 O(n) 迁移可能 >1ms） | ARB-D12 关联 | 大表 Owner（如 Asset 数万句柄）需分帧 Compact 策略 |
| C-ARB-5 | 事件 Payload 的生命周期契约（"本帧末有效"）是否改为值拷贝 | 新增 | 拷贝成本 vs 误用风险；落定前 Event ABI 挂起冻结 |
| C-ARB-6 | IO 线程创建权归属：资源模块自建（当前表述，Core 仅给配额）vs Core 统一创建租借 | guardian T1 | 方案 B 需修订机读规则 THR-R06 allowed_dirs 并登记豁免（v1.5 注记：本条性质已作为模块自建线程白名单先例扩展至 Audio/Network/Profiler，见 §1.2；工单包 ⑪~⑲ 决议后白名单面封闭不变，本项仅余"Core 统一创建租借"替代形态的权衡登记） |
| GOV-DEP-R07-1 | debug/overlay 目录叶子归属（platform 扩展 vs 独立小叶），随补录章节常规评审收口 | ED-ARB-4 / guardian 批次 2 收口判定 C | 见 §2.13 补录章节；收口不拍板，授权名单同步机读规则待收口后一并登记 |
