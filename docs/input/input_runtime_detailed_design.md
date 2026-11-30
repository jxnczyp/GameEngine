# Input 叶子详设：IN-6 生命周期编排与运行时（input_runtime）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈330 行（**≤500 达标，零豁免**）
> 上位文档：[input_module_detailed_design.md](../input_module_detailed_design.md) v1.2 §2.1/§2.2/§2.5/§2.6/§3.2/§4/§5/§6 · 拆分：[split_L1.md](split_L1.md) §3 IN-6 行 + §4 接缝 S-1/S-2/S-5
> 宪法锚点：MEM-R01/R05 · THR-R01/R03/R06/R08/R09 · API-R05（通道 ③）· DEP-R01/R03
> 决议内化：**IN-ARB-3 = 方案 C（MemTag=Input 落定，宪法 v1.5 MemTag v1.2）——启动期一次性预分配单点落位 = 本叶 Init（S-1，GeneralHeap，Tag=Input）**；**IN-ARB-9 = 方案 A（最小离散事件集 + 轮询态主通道，v1-frozen 语义）——本叶公共 API 以轮询态快照/谓词为主消费出口**；**IN-ARB-6（捕获仲裁归属）评审中口径不落定——本叶公共面 v1 默认无捕获仲裁概念，是否引入/由谁定序随该工单裁决（顶层 §2.5 口径）**；IN-ARB-1 waiting-arbitration（线程模型预案不预设）；IN-ARB-2/7/8 对应面零预留
> **⏳ IN-ARB-10 时点约束（头部显式登记）：本叶依赖 Core §2.9 平台输入采集原语（能力查询/泵取/手柄轮询/文本原语）——Core 输入采集原语增补回填完成前，本叶依赖该原语的编码面维持既有口径、不启动编码；对原语只做"经 Core 注入原语调用"的接口面引用登记，不预设原语签名（S-5）；装配位回填（App 详设装配序补 Input::Init 阶段位）随该工单批处理**
> **IN-ARB-5 注记（依赖边）：PumpMs/AggregateMs 业务打点调用归属 Input→Profiler 显式允许观测边（人工执行令口径）；该边未在 global_deps v1.4 / engine_rules.yaml dag_edges 登记，回填先于本叶编码（DEP-R01 [AUTO] 机读校验生效前）——本叶依赖集不计入该边，仅登记注记；Zone 设施原语经 Input→Core 依赖边获取（Core §2.10），两者边归属区分登记（顶层 §2.6 口径）**

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

模块级驱动编排的**唯一汇聚点**：Init/Shutdown/Pump/Aggregate 驱动序、Core 原语能力查询与分通道降级矩阵、启动期一次性预分配单点（Tag=Input）、公共 API 汇聚（快照/谓词/枚举/Stats）、Focus 订阅、InjectEvent 注入钩子、错误码 0x000C 段出口。

### 1.2 做什么 / 不做什么

- **做**：
  - Init 全序（能力查询降级矩阵 §5 首行 + RegisterEvent 委托 IN-5 + FocusLost/Gained 订阅 + 预分配 + Tag=Input 记账）；
  - Shutdown 全序（THR-R09：停泵断言 + Unsubscribe + 排空 + 释放 + MemTag 残留自检）；
  - PumpPlatformEvents 编排（原语泵取 → 委托 IN-2 转译 → 委托 IN-5 发布）；
  - AggregateFrame 编排（交换 + 手柄轮询委托 + 边沿重算委托 + 累计器清零委托）；
  - Pump/Aggregate 成对驱动帧界不变量 DEBUG 断言；
  - QueryInputStats 汇聚（pumped/queued/dropped/deviceCount/pumpMs/aggregateMs 单一真值源）；
  - InjectEvent DEBUG 钩子（生产构建整体裁剪）；
  - 公共查询 API 出口（GetSnapshot/IsDown/WasPressed/WasReleased/EnumDevices——[Any] 只读面汇聚）；
  - IInputServices 接口化封装（API-R05 通道 ③，签名与公共 API 一一对应，显式不含 Pump/Aggregate 驱动权）；
  - PumpFailed/OverflowDropped 错误码 0x000C 段出口。
- **不做**：
  - 转译查表（IN-2）、缓冲结构内部逻辑（IN-3）、槽位语义（IN-4）、Publish 细节（IN-5）；
  - 捕获仲裁机制（IN-ARB-6 评审中：Editor 视口捕获期间游戏侧是否抑制 = Input↔Editor 消费契约决策点，本叶 v1 零过滤机制，不预设）；
  - 动作映射/键位映射编辑器/手势/输出型功能/IME 控制（IN-ARB-2/7/8/6 评审中，零预留）；
  - 自建线程（THR-R06：Core 线程创建权封闭；IN-ARB-1 预案不预设）；阻塞等待（THR-R08）。

### 1.3 允许依赖

- 层内：IN-1（Config/Stats 类型）+ IN-2/IN-3/IN-4/IN-5（全部编排边，单向——星形汇聚点）；
- 模块级：Core（平台输入原语能力查询与泵取——**受 IN-ARB-10 回填时点约束，见头部**；分配器 Tag=Input 记账；EventBus 订阅 Focus；Zone 设施；Result/错误码段）。**Input→Profiler 观测边：见头部 IN-ARB-5 注记（未计入依赖集）**。

### 1.4 禁止依赖 / 禁止调用清单

- 一切业务模块符号（Scene/Renderer/Physics/Audio/UI/Network/Navigation/Streaming/Animation/Asset/ECS/RAHI/Math 全禁，顶层 §1.3）；
- Editor 模块符号（运行时禁依赖 editor；IInputServices 注入后 Input 不感知消费方身份，DEP-R09 精神）；
- Core Event ABI 修改面；
- 自建线程（THR-R06）/阻塞等待（THR-R08）；
- **预分配散点化**（分配收敛至本叶 Init 单点，IN-2/3/4/5 零分配调用，S-1）；
- FrameArena 依赖（无 Arena 重置面，顶层 §3.2）；稳态堆分配（MEM-R05，0/帧）；
- 平台宏条件编译（DEP-R03）；
- 消费方驱动权外泄（IInputServices 显式不含 Pump/Aggregate——采集驱动权归 App 主循环装配序，顶层 §2.5）。

---

## 2. 对外公开 API 契约

> 本叶为 Input 模块**对外（跨模块）签名唯一定义点**：Editor 经服务接口注入 IInputServices（API-R05 通道 ③）；App/游戏插件经直接调用公共 API（有边即可 include）与事件总线订阅（通道 ②）。契约头归属：`input.h`（公共 API）+ `input_services.h`（IInputServices 接口），本叶维护。

### 2.1 模块生命周期与采集配置（v1-frozen 语义）

```
fn Init(InputConfig) -> Result<void>     // [Game]；注册事件 ID 集（委托 IN-5）+ 订阅 Core 平台事件 FocusLost/
                                         //  FocusGained（经 Core 总线）+ Core 平台输入原语能力查询（§5 降级矩阵，
                                         //  ⏳ IN-ARB-10 时点约束）+ 双缓冲/队列/设备表/转译映射表启动期一次性
                                         //  预分配（S-1 单点，Tag=Input，MemTag v1.2）——稳态零堆分配（MEM-R05）；
                                         //  失败=Result 错误码交 App；预算 <10ms（无资源加载/IO/GPU 依赖）
fn Shutdown() -> void                    // [Game]；THR-R09 段位（§4.4）
fn PumpPlatformEvents() -> u32           // [Game]；帧尾由 App 主循环"平台事件泵"段驱动：经 Core 平台输入原语
                                         //  泵取（⏳ IN-ARB-10 时点约束）→ 委托 IN-2 转译 → 离散事件委托 IN-5
                                         //  Publish 入总线队列（下帧 S0 派发）+ 状态增量经 S-2 写 IN-3；
                                         //  返回泵取事件数；Core 窗口事件泵与 Input 泵由 App 各自驱动（不代调，无越权）
fn AggregateFrame() -> void              // [Game]；帧首由 App 主循环"输入聚合"段驱动（BeginFrame S0 派发之后、
                                         //  EditorTick 之前）：委托 IN-3 双缓冲交换 + 手柄轮询（经 Core 原语，≤4 槽，
                                         //  ⏳ IN-ARB-10 时点约束）+ 委托 IN-3 边沿重算 + 帧界累计器清零
契约：Pump/Aggregate 必须由主循环成对驱动（帧界不变量，漏调 = DEBUG 断言，工程错误不静默）；
     本模块不自建线程、零阻塞等待（THR-R06 面 / THR-R08）
```

### 2.2 轮询态快照与谓词（v1-frozen 签名；轮询 = 主消费通道，IN-ARB-9 口径）

```
fn GetSnapshot() -> InputSnapshot        // [Any]；IN-3 ReadSnapshotView 值拷贝出口（API-R01；538B ≤1KB，
                                         //  IN-1 核算表承接）；快照 = 聚合完成时刻的原子视图
fn IsDown(KeyCode) -> bool               // [Any]；当前帧按住态（IN-3 QueryKeyState 底座）
fn WasPressed(KeyCode) -> bool           // [Any]；本聚合帧新按下边沿（帧界语义 v1-frozen：恰好一次翻转为真，
                                         //  IN-3 QueryKeyEdge 底座）
fn WasReleased(KeyCode) -> bool          // [Any]；本聚合帧新释放边沿（同上）
fn EnumDevices(span<DeviceInfo> out) -> u32
                                         // [Any]；委托 IN-4 EnumDevicesFill 填充式返回登记设备数
```

### 2.3 观测、注入与错误码（v1-evolving）

```
fn QueryInputStats() -> InputStats       // [Any]；性能面板数据源（单一真值源：pumpedEvents=本叶 Pump 计数、
                                         //  queuedEvents/droppedEvents=IN-5 读面、deviceCount=IN-4 读面、
                                         //  pumpMs/aggregateMs=本叶 Zone 计时）
fn InjectEvent(InputEvent) -> Result<void>
                                         // [Game]；DEBUG 构建或显式编译开关；生产构建整体裁剪（符号不存在）；
                                         //  路径候选见 §9 R-3（倾向经 IN-2 转译复用，单一转译路径保证回放一致）
错误码 0x000C_xxxx Input 段出口（本叶）：
  0001 PumpFailed（平台泵原语调用失败——帧级降级 §5，非 Fatal）
  0002 OverflowDropped（最近一帧溢出状态查询位——实时对账用途；与 InputStats.droppedEvents
       累计计数（单一真值源）语义区分，对账冲突以 Stats 为准——顶层 §2.6 建-1 落档）
段登记：0x000C 段批处理回填 = IN-ARB-4 文档维护项（Core §2.2 分段表 + rules/engine_rules.yaml
  error_segments 新建节，按 0x000B→0x000C 序），非本叶裁决项
```

### 2.4 IInputServices 服务注入接口（API-R05 通道 ③）

```
type IInputServices                      // 抽象接口（无实现类外泄，API-R02）
  GetSnapshot / IsDown / WasPressed / WasReleased / EnumDevices
  —— 签名与 §2.2 一一对应（接口化封装，单一事实源）
  显式不含：Pump/Aggregate 驱动权（驱动权归 App 主循环装配序，消费方不可驱动采集）
  注入：App 装配期把接口指针交给 Editor/App（EditorConfig.inputServices 已登记）；
  Input 不感知消费方身份（DEP-R09 精神）
  捕获仲裁：v1 默认无捕获仲裁概念（归属 = IN-ARB-6 评审中，本接口零过滤方法预留）
```

- **线程约束（THR-R01 逐签名）**：Init/Shutdown/PumpPlatformEvents/AggregateFrame/InjectEvent = [Game]；GetSnapshot/IsDown/WasPressed/WasReleased/EnumDevices/QueryInputStats = [Any]（只读 POD 值拷贝/填充，无共享可变状态）；IInputServices 各方法线程约束随 §2.2 对应签名；跨线程调用未标注接口需走消息队列（THR-R01）；
- **ABI 稳定标记**：Init/Shutdown/PumpPlatformEvents/AggregateFrame/GetSnapshot/IsDown/WasPressed/WasReleased 签名、帧界边沿语义、IInputServices 现有方法集 = **v1-frozen**；InputConfig 字段/InputStats 字段/错误码段/IInputServices 新增查询方法/InjectEvent = **v1-evolving**（只增）；Stats 聚合实现、预分配容量、降级矩阵内部 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
InputRuntime {
  config: InputConfig（Init 期快照副本）
  prealloc: S-1 预分配清单——
    IN-3 双缓冲 + 前帧位图 + 采集缓冲
    IN-5 事件队列环形存储（maxQueuedEvents）
    IN-4 设备表
    IN-2 转译映射表（键码映射 + 手柄布局映射）
  stats: InputStats 聚合寄存（各叶读面汇聚，单一真值源）
  frameFlags: Pump/Aggregate 成对驱动断言标记（DEBUG）
}   // 全部启动期一次性预分配，GeneralHeap，MemTag=Input（IN-ARB-3 方案 C 落定，MemTag v1.2）
```

- **所有权**：全部预分配存储由本叶 Init 分配（S-1 单点，容量参数由各叶声明）、按所有权视图移交 IN-2/3/4/5、Shutdown 本叶统一释放 + MemTag 残留自检（Core §4.3 口径）——记账口径单点，无碎片化；事件载荷缓冲归 IN-3 采集缓冲（span 只读视图发布，顶层 §3.2）；
- **生命周期**：App 装配序静态装配（Core 之后、Editor::Init 之前——EditorTick 消费输入需 Input 就绪；装配序精确阶段位随 App 详设回填，随 IN-ARB-10 一并提请）→ 稳态 Pump/Aggregate 成对轮转 → Shutdown（App 装配逆序段，Editor 之后，THR-R09）；
- **指针/引用约束**：① 原生设备句柄/平台对象不外泄（公共面只见 DeviceId 与抽象枚举）；② IInputServices 接口指针生命周期 = 注入方保证覆盖 Editor/App 存续期（注入契约）；③ 快照出口强制值拷贝（消费方禁缓存引用超一帧，顶层 §3.3）；④ 禁跨线程裸引用共享可变输入态（THR-R03；IN-ARB-1 落定后仅 SPSC 通道）；⑤ 分配器残留自检非零 = Error 日志不阻塞退出。

---

## 4. 关键时序流程

- **初始化（§4.1，App 装配层驱动，[Game]）**：
  `App（装配）→ Init(InputConfig)`：
  1. Core 平台输入原语能力查询（⏳ IN-ARB-10 时点约束）→ 降级矩阵：缺手柄原语=手柄通道禁用；缺文本原语=TextInput 禁用；缺键鼠泵原语=Init 失败（无输入的引擎不可用）；
  2. 委托 IN-5 RegisterEventIdSet（重名 → Result 失败 = App 启动终止，工程错误口径）；
  3. Subscribe(FocusLost/FocusGained)（[Game]，经 Core 总线；§5 切窗清键依据）；
  4. S-1 预分配（Tag=Input）：双缓冲/队列环形存储/设备表/转译映射表 → 移交各叶 Bind；
  5. 返回 Result<void>；预算 <10ms。
- **每帧更新（§4.2，App §4 主循环 Input 侧展开）**：帧 N 尾 EndFrame → App"平台事件泵"段 → Core 窗口事件泵（既有，App 驱动）→ 本叶 PumpPlatformEvents（原语泵取 → IN-2 转译 → IN-5 发布 + S-2 写 IN-3）→ 帧 N+1 首 Core BeginFrame → S0 派发（离散事件到达订阅方）→ 本叶 AggregateFrame（交换/轮询/边沿重算/累计器清零）→ EditorTick / RunSystems 同帧消费。零额外延迟论证：事件通道与轮询通道时延对齐（顶层 §4.2）；
- **异步路径（§4.3）**：OS 热插拔通知 → Core 平台原语内部缓冲（⏳ 监视线程归属口径随 IN-ARB-10 Core 侧确认，本叶不单方面定性）→ Pump 统一消费转译（不中断主循环）；本叶零阻塞等待、零自建线程；
- **关停（§4.4，THR-R09 段位，App 装配逆序段）**：停泵（Shutdown 后 Pump/Aggregate 调用 = 违规断言）→ Unsubscribe Focus 订阅 + 拒绝新事件（Core 总线关停口径联动）→ 委托 IN-5 排空事件队列 O(n) → 释放预分配缓冲（双缓冲/队列/设备表/映射表）→ MemTag 残留自检（非零残留 = Error 日志，不阻塞退出）→ 模块逆序析构；无自有帧尾安全队列依赖（无 GPU 资源）、无 Job 依赖（零提交）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Core 平台输入原语缺失（平台能力差异，⏳ IN-ARB-10 时点约束） | Init 能力查询 → 分通道降级：无手柄原语=手柄通道禁用；无文本原语=TextInput 禁用；无键鼠泵原语=Init 失败返回 Result（无输入的引擎不可用） | 分通道降级不整体失败，键鼠不可用除外；降级形态 Warn 日志留痕 |
| Init 预分配失败 | Result{OutOfMemory（Core 通用段）} | App 决定退出或无输入降级运行（可接受性 = App 裁量，本叶不自裁） |
| Pump 平台原语调用失败 | 本帧返回 0 + PumpFailed（0x000C_0001）可查 + Warn 计数 | 下帧重泵（OS 事件队列在 OS/Core 侧不丢失）；连续 N 帧 → Error 日志交 App 裁量（N 值候选见 §9 R-4） |
| Pump/Aggregate 漏调（上层装配错误） | DEBUG 断言（帧界不变量，§2.1 契约） | 工程错误不静默；RELEASE 不校验（热路径零开销） |
| Shutdown 后 Pump/Aggregate 调用 | 违规断言（停泵段位） | 工程错误不静默 |
| FocusLost（切窗/失焦） | 订阅回调 → 委托 IN-3 ClearAllState 全态清零 + 边沿强制 Released | 事件照常发布；FocusGained 恢复采集，不"补按" |
| 事件队列溢出 | IN-5 丢弃最旧处置链（OverflowDropped 置位 + droppedEvents 累计 + Warn）；本叶 Stats 汇聚与错误码状态位双口径对账 | 不崩溃；持续溢出 = 配置信号（面板可见） |
| InjectEvent 生产构建误调用 | 生产构建整体裁剪（符号不存在，编译期暴露） | 测试设施不进发布面 |
| MemTag 残留自检非零 | Error 日志（不阻塞退出，Core §4.3 口径） | 记账面问题不阻断关停 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| PumpPlatformEvents | ≤0.2ms @1000 事件/帧（转译 = 查表 + POD 写，零堆分配） | 帧尾预算；PERF-R02 Game 线程 8ms 预算的帧尾余量分配 |
| AggregateFrame | ≤0.1ms（交换 O(1) + 手柄轮询 + 位图边沿运算） | 04 §2.2 帧首段；手柄轮询子项 ≤50µs @4 手柄 |
| Init | <10ms | 无资源加载/IO/GPU 依赖 |
| 常驻内存 | ≤1MB（双缓冲 + 队列环形存储 + 设备表 + 转译映射表，启动期一次性） | 记账 Tag=Input（IN-ARB-3 方案 C，S-1 单点）；快照 538B ≤1KB（IN-1 核算表） |
| 稳态堆分配 | 0/帧 | MEM-R05 硬约束 |
| 打点开销 | PumpMs/AggregateMs 共 2 Zone ≤100ns/次 | 06 §3 口径：Zone 设施经 Core 边，业务打点调用归属 Input→Profiler 观测边（IN-ARB-5 注记，边回填先于编码） |
| 主线程 IO 等待 | 0（无文件/网络面） | — |

- **热点函数**：原生事件转译查表（IN-2）、位图边沿运算（IN-3）、载荷构造与 Publish 入队（IN-5）——编排层自身为薄转发，零热点面；
- **性能风险点**：① IME 合成期高频文本事件风暴（IN-2 合并 + IN-5 溢出兜底）；② 手柄轴噪声抖动（死区参数 v1-evolving 可调）；③ IN-ARB-1 若落定专用采集线程，SPSC 满载节流与丢弃语义复杂度上升（默认形态无此面；满载口径已对齐 Core §2.4 TryPush 失败契约）；
- **压测指标**：InjectEvent 注入回放 1000 事件/帧 @60fps × 30 分钟长跑（零泄漏 + 稳态零堆分配 + OverflowDropped=0）；5 平台泵路径冒烟（⏳ 受 IN-ARB-10 时点约束）；pumpMs/aggregateMs 与 InputStats 对账；确定性回放：同注入序列 → 快照与事件输出逐位一致。

---

## 7. 序列化/持久化规则

- Input 模块级无自有持久化格式（顶层 §7）：输入为瞬态数据，不序列化、不落盘；Core §7 schemaId 登记表零新增；
- 键位映射/动作绑定若经 IN-ARB-2 落定为上层职责，其配置文件格式归上层模块登记（本模块零迁移器、零 schema）；
- InjectEvent 注入钩子为 DEBUG 构建测试设施，非持久化承诺接口（internal）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Init 全序（能力查询 → 注册 → 订阅 → 预分配移交各叶 Bind 成功）；Pump/Aggregate 成对驱动稳态轮转；快照/谓词/枚举/Stats 汇聚读面与各叶底座一致性；IInputServices 签名与公共 API 一一对应 |
| 边界 | maxQueuedEvents 容量边界（IN-5 联测满载丢弃最旧双口径）；4 手柄槽满登记（IN-4 联测）；10 触点满；修饰键全组合；wheel 极值累计不溢出；KeyCode/布局枚举首尾值；EnumDevices 容量不足截断返回实际总数；DeviceId=0 无效值全 API 安全 |
| 异常 | Init 原语缺失分通道降级矩阵三档（手柄/文本/键鼠）；Init 预分配失败 Result 路径；Pump 失败跳帧重泵不丢 OS 队列事件（连续失败 Error 阈值路径）；Pump/Aggregate 漏调 DEBUG 断言；Shutdown 后调用违规断言；MemTag 残留自检非零 Error 路径；InjectEvent 生产构建裁剪（符号不存在的编译期验证） |
| 并发 | 当前同线程形态：双缓冲交换幂等性（IN-3 联测，任意交换序列终态一致）；Core 总线跨线程 Publish→S0 派发联测（发布点帧尾、派发点次帧 S0）；FocusLost 订阅回调时序（S0 派发语境下清理先于消费）；IN-ARB-1 若落定专用线程：SPSC 8 生产压测零丢失（Core §8 口径）+ 满载 TryPush 失败丢弃语义 + 关停排空无残留（预案，随仲裁启用） |
| 确定性回放 | InjectEvent 固定序列 → InputSnapshot 与离散事件输出逐位一致（供上层回归复用） |
| 性能 | §6 压测项进回归基准；pumpMs/aggregateMs 与 InputStats 对账；30 分钟长跑零泄漏 + 稳态零分配（MemTag 速率表，Tag=Input） |
| 合规 | 平台条件编译零出现（DEP-R03 ifdef 扫描，`src/input/` 白名单外报警）；业务模块符号零引用（banned_edges 全集）；Math/Asset/ECS 零引用（无边即禁）；editor 符号零引用（运行时禁依赖）；直接 new/delete 零引用（MEM-R01，分配仅 Init 单点）；Core Event ABI 零触碰审计；Zone 仅 2 处（低侵入侵入性审计）；MemTag 记账仅 Tag=Input（v1.2 枚举合规扫描）；预分配散点化零出现（S-1 合规项） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| IN-6-R1 | 预分配容量参数来源：编译期常量默认 + InputConfig 只增通道覆盖（现行 InputConfig 仅 3 字段）vs Config 扩容全量参数化 | A=常量默认 + 只增覆盖（S-1 单点简单、零配置爆炸，演进走 v1-evolving 字段）；B=全量参数化（灵活，但 Init 契约面膨胀、校验矩阵扩大） | S-1 单点、InputConfig v1-evolving、降级矩阵 | 倾向 A |
| IN-6-R2 | Stats 聚合实现：各叶路径即时更新聚合寄存（现行）vs QueryInputStats 查询时现场汇总 | A=即时更新（[Any] 读 O(1)、单一真值源直读）；B=查询汇总（寄存零更新，但 [Any] 读路径触各叶内部态、时点不一致风险） | QueryInputStats [Any] 读契约、各叶读面 | 倾向 A |
| IN-6-R3 | InjectEvent 注入路径：经 IN-2 转译复用（单一转译路径）vs 直写 IN-3 写入面（旁路转译） | A=经 IN-2（注入=真实平台事件等价面，回放与实跑路径逐位一致性强）；B=直写（注入更灵活，但绕过映射/死区语义，回放与实跑路径分叉） | IN-2/IN-3/IN-5 接缝、确定性回放契约 | 倾向 A |
| IN-6-R4 | Pump 连续失败 Error 阈值 N：固定常量（如 N=3）vs InputConfig 可配 | A=固定常量（阈值非业务语义，配置面不膨胀）；B=可配（运维灵活，但 v1-evolving 字段占位） | §5 降级行、InputConfig 面 | 倾向 A（N 具体值随实现定案复核） |
| IN-6-R5 | IInputServices 接口演进形态：签名镜像公共 API（现行，一一对应）vs 接口最小化（仅快照/谓词，枚举走公共 API） | A=镜像（消费方单一通道，Editor 无需双路径）；B=最小化（接口面窄，但 Editor 设备面板需绕行公共 API，消费路径分裂） | API-R05 通道 ③、Editor 消费面、IInputServices v1-evolving | 倾向 A |
