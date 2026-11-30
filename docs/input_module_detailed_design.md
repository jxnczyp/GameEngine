# Input 模块详细设计

> 文档版本：v1.2（2026-11-28，⑪~⑲批次决议回填）　评审状态：**R2 修订完成 + ⑪~⑲批次决议回填完成**（R1 结论=通过；决议归档：[MODULE-BATCH-ARB11-19](arbitration_records/MODULE-BATCH-ARB11-19.md)）
> 模块定性：**L1 顶层复合模块**（受人工执行令跳过 outline 阶段直接产出顶层详设；层级归属 L1 经 G-ARB-20261128-2 推荐方案 A 留档放行，用户可改判；后续经 module-splitter 拆分 ≤500 行叶子，叶子走标准闸门）
> 上位文档：[01 模块DAG](01_modules_dag.md) §2/§3.1/§3.2/§5/§6 · [03 宪法](03_constitution.md)（DEP-R01/R02/R03、API-R01/R04/R05/R06、MEM-R01/R02/R05、THR-R01/R03/R06/R08/R09）· [04 运行时模型](04_memory_thread_gpu.md) §2 · [06 性能红线](06_performance_redlines.md)
> 公共类型引用：Handle/Result/ErrorCode 分段/MemTag/EventBus（EventId/Event/SubToken）/MPSC·SPSC 队列/CPU Profile Zone/FrameTime（[Core](core_module_detailed_design.md)）；Core 平台层窗口事件（WindowSizeChanged/FocusLost/FocusGained/CloseRequested，Core §2.9）。
> 职责口径（01 §2 一句话）：**平台输入事件采集与抽象分发（设备层服务，仅依赖 Core）**。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **通过** | 2026-11-28 生成（人工执行令跳过 outline 直接出顶层详设，批次 9 模块第 2 份），提交 engine-architecture-guardian 评审；结论=通过，提出 P2×6（P2-1~P2-6）+ 建议项×6（建-1~建-6），工单 IN-ARB-1~10 随评审提取 |
| R2 | 修订完成 | 2026-11-28 执行 R2 修订，评审方 engine-architecture-guardian；逐条核销 P2-1~P2-6 与建-1~建-6（核销清单见各修订点，汇总见 §9 各工单 R2 补记）；未改动模块边界、DAG 边集与 IN-ARB-3 waiting-arbitration 口径（候选面收窄仅信息登记，默认表述不构成裁决）；无代码改动 |
| R3 | **⑪~⑲批次决议回填** | 2026-11-28 module-designer 执行工单包 ⑪~⑲ 决议回填（决议归档 = MODULE-BATCH-ARB11-19；宪法 v1.5 由并行任务落地——MemTag v1.2 九新 Tag、THR-R06 allowed_dirs 三增补）：**IN-ARB-3 = 方案 C**（MemTag=Input，MemTag v1.2 枚举递增落定；正文 §3.2/§4.1/§9 记账口径同步修订）；**IN-ARB-10 的 Core 回填时点约束注记保持不变**（Core §2.9 输入采集原语增补回填完成前相关面维持既有口径）；其余工单口径零改动 |

---

## 1. 模块定位与边界

### 1.1 单一职责

平台输入事件的**采集与抽象分发**。包含：原生输入事件泵取与转译（键盘/鼠标/手柄/触控/文本输入）、引擎统一键码与标准手柄布局抽象（吸收平台差异）、轮询态快照聚合（帧界边沿语义）、离散事件经 Core 事件总线分发、设备热插拔管理。Input 是"**OS 原始输入事件 → 引擎统一输入抽象**"的转译器 + 分发器：消费方（Editor/App/游戏插件）只见抽象事件与轮询态快照，不见任何平台细节。

**采集实现边界（DEP-R03 硬约束落点）**：Input 目录内**零平台条件编译**（平台宏仅允许出现在 `src/core/platform/` 与 RAHI 后端子层）。"采集"= 驱动 **Core 平台子层注入的输入采集原语**（原生事件泵/手柄轮询/文本输入原语）+ 转译 + 分发。Core §2.9 平台层现有窗口事件（WindowSizeChanged/FocusLost/FocusGained）不含键鼠手柄原生事件泵——平台输入原语的 Core 侧增补 = IN-ARB-10 工单（Core §2.9 v1-evolving 只增档位可承接，登记回填，本文按"原语由 Core 提供"默认表述）。

### 1.2 明确不做什么（边界裁剪）

- 不做**窗口生命周期与窗口事件发布**（WindowSizeChanged/FocusLost/FocusGained/CloseRequested 归 Core §2.9 平台层既有事件；Input 仅**订阅** FocusLost/FocusGained 做输入态清理，不重复建设、不重复发布——复用既有契约，不重复建设约束的落点）；
- 不做 **UI 焦点管理**（人工约束 6；编辑器/游戏 UI 的焦点归属与路由归 Editor/上层，Input 无 UI 概念）；
- 不做**键位映射编辑器**（人工约束 6）；**动作映射层**（key→action 绑定/输入上下文切换）v1 亦不做 = IN-ARB-2（候选方案登记，不自行扩权）；
- 不做**手柄震动/LED/自适应触发**等输出型设备功能（人工约束 6，超出"采集与抽象分发"口径；确需扩展 = IN-ARB-7 登记留档，禁止自行实现）；
- 不做**手势识别原语**（tap/swipe/pinch 属映射层延伸 = IN-ARB-8）；
- 不做**IME 候选窗管理/输入法切换控制**（候选窗定位涉及窗口原生面 = IN-ARB-6；v1 仅透传文本输入事件与合成态标志）；
- 不做**输入录制/回放系统**（仅提供 DEBUG 构建的事件注入钩子作测试设施，§2.6）；
- 不做**光标捕获/相对鼠标模式**等采集模式控制（v1 默认不做 = IN-ARB-6，不自行扩权）；
- 不做**输入捕获仲裁机制**（Editor 视口捕获期间游戏侧是否抑制 = Input↔Editor 消费契约决策点，归 IN-ARB-6 范围说明，§2.5；v1 默认无捕获仲裁概念）；
- 不触碰 **Core Event ABI 冻结面**（事件载荷 POD、span 传递、签名零修改——仅作为发布方使用总线，§2.3）；
- **不反向依赖任何业务模块**（Editor→Input、App→Input 为 DAG 合法上行边，Input 不得反向感知；DEP-R02/DEP-R01）；
- 不注册任何 ECS 组件（Input→ECS 无登记边；输入态经本模块 API 查询消费，不入 ECS 数据面）。

### 1.3 依赖上下（对照 DAG）

- **本模块依赖**（DAG 权威边，禁止增删，01 §3.1）：**Core**（`Input → [Core]`）；另有**显式允许观测边** `Input → Profiler`（低侵入打点，人工执行令口径；注：01 §3.1 业务→Profiler 12 条边清单与 global_deps.md 现未含 Input→Profiler 行，登记回填 = **IN-ARB-5** 文档维护工单，回填时点约束：先于 Input 叶子编码——DEP-R01 [AUTO] 机读校验生效前，§9）；
- **允许依赖本模块**：Editor、App（Editor→Input、App→Input 已在 DAG 边清单）；
- **禁止的跨模块调用**：Input 调用 Scene/Renderer/Physics/Audio/UI/Network/Navigation/Streaming/Animation/Math/Asset/ECS/RAHI（均无登记边，DEP-R01 未登记即违规；注意 **Math 无边**——键码/枚举/布局本模块自足定义，不引入 Math 类型）；Core/Profiler 不得感知 Input（下层禁反向，DEP-R02）；
- **消费通道**：Editor 经服务接口注入 IInputServices（API-R05 通道 ③，Editor 详设已登记 inputServices 字段）；App/游戏插件经直接调用公共 API（有边即可 include）与事件总线订阅（通道 ②）；
- **装配路径**：Input 为启动期静态装配的基础服务（App 装配序显式 Init），不同于 G-ARB-20261128-1 所涉四个运行时聚合型模块的服务注入/懒挂接口径——Input 需在 EditorTick 前就绪且生命周期与主循环全程绑定，静态装配为默认表述（如 guardian 对标提出异议 → IN-ARB-1 关联复议）。

---

## 2. 对外 API 契约

> 线程标注总口径（THR-R01，逐签名标注）：模块生命周期/Pump/Aggregate/注入钩子 **[Game]**；轮询态查询/谓词/设备枚举/统计 **[Any]**（只读 POD 值拷贝，无共享可变状态）；事件订阅回调经 Core 总线 S0 同步点派发（Core §2.8/§4.2 语义，回调天然 [Game]）。跨线程调用未标注接口需走消息队列（THR-R01）。**采集与游戏线程分发的同步机制见 §3.1**（默认同线程双缓冲交换；专用采集线程预案 = IN-ARB-1）。
> ABI 档位：键码/设备类/标准手柄布局枚举、轮询态快照布局、Pump/Aggregate/谓词签名 **v1-frozen**；事件集与载荷字段、采集配置字段、Stats 字段 **v1-evolving**（只增不改，API-R03）。

### 2.1 模块生命周期与采集配置（v1-frozen 语义）

```
type InputConfig {                                  // 字段 v1-evolving（只增）
  maxQueuedEvents: u32 = 4096                       // 事件队列硬上界（有界，THR-R03 禁无界）
  textInputEnabled: bool = true                     // 文本输入通道开关（无文本原语平台自动禁用）
  gamepadDeadzone: 死区参数组                        // 各轴死区（v1-evolving 参数，默认值登记于实现）
}
fn Init(InputConfig) -> Result<void>                // [Game]；注册事件 ID 集 + 订阅 Core 平台事件 +
                                                    //  Core 平台输入原语能力查询（§5 降级矩阵）+
                                                    //  双缓冲/队列/设备表启动期一次性预分配
                                                    //  （稳态零堆分配，MEM-R05）；失败=Result 错误码交 App
fn Shutdown() -> void                               // [Game]；THR-R09 段位（§4.4）
fn PumpPlatformEvents() -> u32                      // [Game]；帧尾由 App 主循环"平台事件泵"段驱动：
                                                    //  经 Core 平台输入原语泵取原生事件 → 转译引擎抽象事件
                                                    //  → 离散事件 Publish 入总线队列（下帧 S0 派发）+
                                                    //  状态增量写采集缓冲；返回泵取事件数
                                                    //  注：Core 窗口事件泵与 Input 泵由 App 各自驱动，
                                                    //  Input 不代调 Core 泵（无越权）
fn AggregateFrame() -> void                         // [Game]；帧首由 App 主循环"输入聚合"段驱动
                                                    //  （BeginFrame S0 派发之后、EditorTick 之前）：
                                                    //  双缓冲交换 + 手柄轮询 + 边沿重算 + 帧界累计器清零
契约：Pump/Aggregate 必须由主循环成对驱动（帧界不变量，漏调 = DEBUG 断言，工程错误不静默）；
     本模块不自建线程、零阻塞等待（THR-R06 面 / THR-R08）
```

### 2.2 轮询态快照（v1-frozen 布局与谓词签名；轮询 = 主消费通道）

```
type InputSnapshot                                  // POD 值语义，≤1KB，值拷贝返回（API-R01）
  keyboard: 键状态位图（按 KeyCode 索引固定容量）+ 修饰键集
  mouse:    屏幕坐标、帧内累计 wheel 增量、帧内累计位移 delta、按钮位集
  gamepads: MAX_GAMEPADS=4 槽位 × { connected, 标准按钮位集, 6 轴 raw 值 + 死区归一化值 }
  touch:    MAX_TOUCHES=10 触点 × { active, pos, phase }（移动端；桌面恒空）
fn GetSnapshot() -> InputSnapshot                   // [Any]；聚合点原子交换后的只读视图值拷贝
fn IsDown(KeyCode) -> bool                          // [Any]；当前帧按住态
fn WasPressed(KeyCode) -> bool                      // [Any]；本聚合帧新按下边沿
fn WasReleased(KeyCode) -> bool                     // [Any]；本聚合帧新释放边沿
帧界语义（v1-frozen，WasPressed/WasReleased 两谓词共用）：
  自上一聚合帧以来恰好发生一次翻转才为真（按下再抬起 = 恰好一次翻转，
  Pressed 与 Released 同帧各为真一次）；边沿于 AggregateFrame 重算置位，
  下一聚合帧重算前有效；跨聚合帧持续按住两谓词均为假
语义：快照 = 聚合完成时刻的原子视图；"帧界累计器"（wheel/delta）在 AggregateFrame 清零，
     消费方（EditorTick/系统更新）于聚合后同帧读取；跨帧缓存快照无意义（值语义自保证）

快照逐字段占用核算表（对齐 Animation PoseOutput 逐字段 sizeof 核算口径；
  以下按 v1-frozen 集上界核算，具体常量随实现定案复核，总额须守 ≤1KB）：
| 字段组 | 占用明细 | 小计 |
|---|---|---|
| keyboard 键状态位图 | KeyCode 码域上界 512 键 × 1 bit（u16 码域） | 64 B |
| keyboard 边沿标志位图 | WasPressed/WasReleased 各 1 bit/键（2 × 512 bit，聚合期置位） | 128 B |
| keyboard 修饰键集 | u16 位集 | 2 B |
| mouse | pos 2×i32=8 B + delta 累计 2×f32=8 B + wheel 累计 i32=4 B + 按钮位集 u32=4 B + 按钮边沿位集 2×u32=8 B | 32 B |
| gamepads | 4 槽 × { connected u8=1 B + 标准按钮位集 u32（≤32 按钮）=4 B + 按钮边沿位集 u32=4 B + 6 轴 raw u16×6=12 B + 6 轴归一化 f32×6=24 B } = 45 B → 4 字节对齐 48 B | 192 B |
| touch | 10 触点 × { active u8=1 B + pos 2×f32=8 B + phase u8=1 B } = 10 B → 4 字节对齐 12 B | 120 B |
| **合计** | | **538 B ≈ 0.53 KB ≤ 1KB ✔** |
  注：前帧态位图（边沿重算依据）不入快照，归 §3.1 双缓冲采集缓冲 internal；
  手柄"双值轴"= raw u16 + 归一化 f32 各 6 轴/槽，已按上表双列核算
```

### 2.3 离散事件发布（复用 Core Event ABI v1-frozen，零触碰）

```
事件 ID 注册（初始化期，RegisterEvent [Game]，Core §2.8 契约）：
  InputKeyPressed / InputKeyReleased / InputMouseButtonPressed / InputMouseButtonReleased /
  InputTextInput / InputGamepadButtonPressed / InputGamepadButtonReleased /
  InputDeviceConnected / InputDeviceDisconnected          // 事件集 v1-evolving（只增）

发布点 = Pump（帧 N 尾）；派发点 = 下帧 BeginFrame S0 同步点（Core §4.2 语义）——
  Pump(N 尾) 发布 → S0(N+1) 派发 → AggregateFrame(N+1) → 消费方同帧可见（零额外延迟论证见 §4.2）
载荷生命周期：Core Event 契约"发布者保证至本帧末有效"——Pump(N 尾) 发布的载荷驻留采集缓冲，
  至 Pump(N+1) 才重置 → 覆盖消费窗（帧 N+1 全程），契约满足，无需拷贝
事件集最小表（载荷均 POD，span 传递，API-R01；字段 v1-evolving）：
  KeyPressed   { keyCode, scancode, modifiers, repeat }
  KeyReleased  { keyCode, scancode, modifiers }
  MouseButtonPressed/Released { button, pos, modifiers }
  TextInput    { codepoints: span, composition: bool }    // 合成态标志透传（IME 控制不做，IN-ARB-6）
  GamepadButtonPressed/Released { deviceId, button }
  DeviceConnected    { deviceId, deviceClass, name }
  DeviceDisconnected { deviceId }
取舍（v1-frozen 语义）：MouseMove/触摸移动**不发布离散事件**（防事件风暴，Core 单帧 ≤1000 事件
  告警口径联动）——经轮询态快照 delta 消费；该取舍的复核 = IN-ARB-9
```

### 2.4 设备抽象与枚举（枚举 v1-frozen / 设备类扩展 v1-evolving）

```
type DeviceId = u16                                  // 0=无效；槽位型（手柄 4 槽），无代际——
                                                     //  断开以 DeviceDisconnected 事件 + 槽位清零为准
enum DeviceClass { Keyboard, Mouse, Gamepad, Touch } // v1-frozen；新增值走 v1-evolving 增补
enum KeyCode                                        // 引擎统一键码（扫描码驱动式，吸收平台差异；
                                                     //  v1-frozen 集，新增值 v1-evolving 增补）
enum GamepadButton / GamepadAxis                    // 标准手柄布局（对称布局基准：A/B/X/Y、
                                                     //  Start/Select、DPad×4、L1/R1/L3/R3；
                                                     //  轴 LX/LY/RX/RY/LT/RT；v1-frozen）；
                                                     //  平台差异映射表（XInput/DualSense/NS 等）= internal
type DeviceInfo { deviceId, deviceClass, name, connected }
fn EnumDevices(span<DeviceInfo> out) -> u32          // [Any]；填充式返回登记设备数
热插拔语义：OS 异步通知经 Core 平台原语缓冲 → Pump 转译 → DeviceConnected/Disconnected 事件 +
  槽位状态清零 + 边沿强制释放（防"卡键"，§5）
```

### 2.5 服务注入形态（API-R05 通道 ③；Editor/App 消费通道）

```
type IInputServices                                  // 抽象接口（无实现类外泄，API-R02）
  GetSnapshot / IsDown / WasPressed / WasReleased / EnumDevices
  —— 签名与 §2.2/§2.4 一一对应（接口化封装，单一事实源）
  显式不含：Pump/Aggregate 驱动权（驱动权归 App 主循环装配序，消费方不可驱动采集）
  注入：App 装配期把接口指针交给 Editor/App（Editor 详设 EditorConfig.inputServices:
       IInputServices [Game] 消费通道已登记）；Input 不感知消费方身份（DEP-R09 精神）
编辑器优先权窗口态（Editor 详设口径）的输入捕获仲裁（Editor 视口捕获期间游戏侧是否抑制）：
  归属 = **IN-ARB-6 范围说明**（Input↔Editor 消费契约决策点，§9 IN-ARB-6 已补充该决策点
  描述；R2 修正：R1 文本误归 IN-ARB-10，本轮回正）；本文不预设过滤机制，
  Input v1 默认无捕获仲裁概念
```

### 2.6 观测、测试注入与错误码 — v1-evolving

```
type InputStats { u32 pumpedEvents; u32 queuedEvents; u32 droppedEvents;
                  u32 deviceCount; f64 pumpMs; f64 aggregateMs }
fn QueryInputStats() -> InputStats                   // [Any]；性能面板数据源
打点：PumpMs/AggregateMs 共 2 Zone（低侵入口径）。边归属说明（同 Animation §2.5 双通道口径）：
  Zone 设施原语（BeginZone/EndZone）经 Input→Core 依赖边获取（Core §2.10）；
  业务打点调用归属 = Input→Profiler 显式允许观测边（01 §3.1 人工执行令口径；登记回填 = IN-ARB-5）
测试注入钩子（DEBUG 构建或显式编译开关；生产构建整体裁剪）：
  fn InjectEvent(InputEvent) -> Result<void>         // [Game]；InputEvent = { typeTag; POD 载荷 union }
                                                     //  用途：单元测试确定性回放 + 上层回归；
                                                     //  非录制/回放系统（§1.2 边界）
错误码 0x000C_xxxx Input 段子表（InvalidParam/OutOfMemory 等通用错误复用 Core 通用段 0x0001）：
  0001 PumpFailed（平台泵原语调用失败——帧级降级见 §5，非 Fatal）
  0002 OverflowDropped（**最近一帧溢出状态查询位——实时对账用途**；与 InputStats.droppedEvents
       语义区分：错误码位 = 单帧状态位（实时对账/断言用），Stats.droppedEvents = 累计计数
       **单一真值源**（历史曲线，性能面板呈现与趋势排查以此为准）；两者用途区分登记，
       对账冲突时以 Stats 为准 —— R2 建-1 落档）
段登记：0x000C 为 Input 预留段（衔接 0x000B Animation 之后；0x000B 本身亦未登记，
  两者同批回填，序 = 0x000B→0x000C）；分段权威登记位置 = Core 详设 §2.2
  错误码分段登记表（Core §7 是 schemaId 持久化格式登记表，与本段无关，勿混引）；
  批处理范围 = Core §2.2 分段表同批回填 0x000B（animation）与 0x000C（input）+
  rules/engine_rules.yaml **新建 error_segments 节**（现无该节，非回填既有节）
  = IN-ARB-4 文档维护工单（非裁决项；AN-ARB-8 同构）
```

### 2.7 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| DeviceId/DeviceClass/KeyCode/GamepadButton/GamepadAxis 枚举集、InputSnapshot 布局、Init/Shutdown/PumpPlatformEvents/AggregateFrame/GetSnapshot/IsDown/WasPressed/WasReleased 签名、帧界边沿语义、"MouseMove 不发布事件"取舍 | **v1-frozen** |
| InputConfig 字段、事件集与载荷字段、InputStats 字段、死区参数、设备类扩展、IInputServices 新增查询方法 | v1-evolving |
| 平台差异转译映射表（键码映射/手柄布局映射）、合成事件合并策略、双缓冲实现 | internal |

---

## 3. 数据模型

### 3.1 双缓冲采集结构与同步机制（硬约束 4 落点：采集与游戏线程分发的同步）

```
默认形态（本文 v1 表述）：**无专用采集线程**——泵取与聚合均在 [Game]：
  采集缓冲（帧 N 尾 Pump 写入：转译事件 + 状态增量）
    → AggregateFrame(N+1 首) 原子交换（同线程指针交换，O(1)，零锁）
    → 快照缓冲（帧 N+1 全程只读）
  离散事件：Pump 发布 → Core 总线队列 → S0 同步点派发（Core §2.8 [Any→Game 投递] 既有语义）
  依据：Core 详设 §1.2 线程创建权封闭（线程只由 Core 内部与 Asset/Physics 专属线程创建）+
  THR-R06（禁止自行 std::thread）→ Input 自建采集线程当前越面；专用线程预案 = IN-ARB-1
专用线程预案（IN-ARB-1 落定时启用，本文不预设）：
  采集线程 Pump 写 SPSC 有界队列（Core §2.4，THR-R03 合规载体），Game 线程聚合期 TryDrain；
  满载 = TryPush 失败 → 丢弃本次写入（最新）+ droppedEvents 累计 + OverflowDropped 置位
  （R2 修正：对齐 Core §2.4 SPSCQueue TryPush 失败契约口径；禁阻塞泵线程，THR-R08）；
  若裁决需"丢弃最旧"节流策略，须先明确 Core 侧合规载体（支持覆盖式写入的 SPSC 变体）
  = IN-ARB-1 方案 B 前置确认项（§9 已登记）；
  关停排空顺序并入 §4.4
```

事件队列有界 maxQueuedEvents（Core §2.4 有界容器契约 + THR-R03 禁无界）；溢出丢弃最旧 + OverflowDropped 置位（单帧状态位）+ InputStats.droppedEvents 累计（单一真值源）+ Warn（§5）。

### 3.2 内存与所有权（MEM-R01/R02/R05）

- 启动期一次性预分配：双缓冲 + 事件队列环形存储 + 设备表（GeneralHeap，**MemTag 记账 = Tag=Input——IN-ARB-3 已决议落定 = 方案 C，宪法 v1.5 MemTag v1.2 九新 Tag 批次**；R2 候选面收窄登记史留档：A=借 Tag=Temp 已被 R-ARB-6+S-ARB-5 否决、B=借 Tag=PerFrame 语义失配，均随决议排除）；稳态零堆分配（MEM-R05）；
- 事件载荷缓冲归 Input 采集缓冲所有；发布的 span 为只读视图，生命周期 = 至本帧末（Core Event 契约，§2.3）；
- 原生设备句柄/平台对象**不外泄**（Core PlatformWindow GetNativeHandle 授权语义同构）：Input 公共面只见 DeviceId 与抽象枚举，平台转译映射表 internal；
- 无 FrameArena 依赖（输入数据全为启动期预分配结构，帧界语义靠双缓冲交换而非 Arena 重置）。

### 3.3 禁止持有（结构性禁令）

- 事件载荷指针/引用跨帧持有（本帧末有效契约，Core §2.8）；
- 消费方缓存 InputSnapshot 引用超过一帧（值拷贝语义结构性杜绝）；
- 断开设备的 DeviceId 继续当作有效输入源消费（校验责任在消费方：经 EnumDevices 返回的
  **DeviceInfo.connected 字段**或 **DeviceDisconnected 事件**判定设备有效性；
  R2 修正表述与契约一致——本模块无独立 IsConnected API，§2.4）；
- 对 Core 平台原语对象/窗口内部句柄的长期引用（授权 API 语义）；
- 跨线程裸引用共享可变输入态（THR-R03：当前同线程无双线程共享面；IN-ARB-1 落定后仅 SPSC 队列通道）。

---

## 4. 关键流程时序

### 4.1 初始化（App 装配层驱动）

```
App（装配）→ Input::Init(InputConfig{…})
  ├─ Core 平台输入原语能力查询（§5 降级矩阵：缺手柄原语=手柄通道禁用；
  │   缺文本原语=TextInput 禁用；缺键鼠泵原语=Init 失败——无输入的引擎不可用）
  ├─ RegisterEvent 注册 §2.3 事件 ID 集（重名 → Result 失败 = App 启动终止，工程错误口径）
  ├─ Subscribe(FocusLost/FocusGained)（[Game]，经 Core 总线；§5 切窗清键依据）
  ├─ 双缓冲/队列/设备表一次性预分配（Tag=Input——IN-ARB-3 方案 C 落定，MemTag v1.2）
  └─ 返回 Result<void>；预算 <10ms（无资源加载、无 IO、无 GPU 依赖）
装配点默认表述：Core 之后、Editor::Init 之前（EditorTick 消费输入需 Input 就绪）；
  App 详设装配序未显式列 Input 行，精确阶段位随 App 装配序回填（文档维护随 IN-ARB-10 一并提请）
```

### 4.2 每帧更新（App §4 主循环的 Input 侧展开，含零延迟论证）

```
帧 N 尾：EndFrame → App 主循环"平台事件泵"段
  → Core 窗口事件泵（既有，App 驱动）→ Input::PumpPlatformEvents()（本模块泵段）
    → 经 Core 平台输入原语泵取原生事件 → 转译抽象事件（键码映射查表/手柄布局映射）
    → 离散事件 Publish（入 Core 总线队列）→ 状态增量写采集缓冲
帧 N+1 首：Core BeginFrame → [S0 同步点] 派发上帧累积 Publish（Input 离散事件在此到达订阅方）
  → Input::AggregateFrame()（App 主循环"输入聚合"段，04 §2.2 帧流水线首段）
    → 双缓冲交换（O(1)）→ 手柄轮询（经 Core 原语，≤4 槽）→ pressed/released 边沿重算
    → 帧界累计器（wheel/delta）清零
  → EditorTick（Editor 经 IInputServices 读快照 + 已派发事件消费）
  → RunSystems / 游戏插件 OnUpdate（同通道消费）
零额外延迟论证：Pump(N 尾) 发布与状态写入 → S0(N+1) 事件派发 → AggregateFrame(N+1) 快照生效
  → 消费方同帧可见；事件通道与轮询通道时延对齐（无"事件晚一帧"问题）
```

### 4.3 异步路径（设备热插拔与 OS 异步通知）

```
OS 输入线程/系统热插拔通知 → Core 平台输入原语内部缓冲
  （原语归 Core 平台子层，Input 零线程；其内部监视线程是否属 Core 侧 THR-R06 白名单域
   = **待 Core 侧确认**——R2 修正：Input 不单方面定性该假设，合法性与口径登记
   并入 IN-ARB-10 回填范围，由 Core 侧给出权威口径）
  → Input Pump 转译（帧尾统一消费，不中断主循环）
  → DeviceConnected：槽位登记 + 事件发布；DeviceDisconnected：槽位状态清零 +
    边沿强制释放 + 事件发布（防幽灵按住态）
契约：Input 自身零阻塞等待（THR-R08）、零自建线程（THR-R06 面）；
     OS 侧事件队列在 Pump 失败帧不丢失（队列在 OS/Core 侧，§5 重泵语义）
```

### 4.4 关停（THR-R09 段位）

```
停产帧 → Input::Shutdown()（App 装配逆序段，Editor 之后）
  ├─ 停泵：Shutdown 后 Pump/Aggregate 调用 = 违规断言
  ├─ Unsubscribe Focus 订阅；拒绝新事件（Core 总线关停口径联动）
  ├─ 排空事件队列（有界，O(n)）
  ├─ 释放预分配缓冲（双缓冲/队列/设备表）
  ├─ 分配器残留自检：MemTag 统计非零残留 = Error 日志（不阻塞退出，Core §4.3 口径）
  └─ 模块逆序析构；无自有帧尾安全队列依赖（无 GPU 资源）、无 Job 依赖（零提交）
```

---

## 5. 异常与失败路径

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Core 平台输入原语缺失（平台能力差异） | Init 能力查询 → 分通道降级：无手柄原语=手柄通道禁用；无文本原语=TextInput 禁用；无键鼠泵原语=Init 失败返回 Result（无输入的引擎不可用） | 分通道降级不整体失败，键鼠不可用除外；降级形态 Warn 日志留痕 |
| Pump 平台原语调用失败 | 本帧返回 0 + PumpFailed 可查（QueryInputStats/Result 语义）+ Warn 计数 | 下帧重泵（OS 事件队列在 OS/Core 侧不丢失）；连续 N 帧 → Error 日志交 App 裁量 |
| 事件队列溢出（maxQueuedEvents） | 丢弃最旧 + OverflowDropped 置位（单帧状态位）+ droppedEvents 累计（单一真值源）+ Warn | 不崩溃；持续溢出 = 配置信号（上限上调或事件风暴排查，面板可见） |
| FocusLost（切窗/失焦） | 全键位/按钮/触点状态清零 + 边沿强制 Released（防切窗卡键） | 事件照常发布（消费方感知）；FocusGained 恢复采集，状态不从零"补按" |
| 设备断开（手柄拔出/触控设备离场） | 槽位状态清零 + 边沿强制释放 + DeviceDisconnected 事件 | 不崩溃；无幽灵按住态 |
| 文本输入超长载荷 | 截断至上限 + 计数 | 不崩溃；composition 合并策略归 internal（IME 风暴缓解） |
| 未知/未登记平台事件 | 忽略 + DEBUG 计数（前向兼容） | 不失败、不告警升级 |
| Init 预分配失败 | Result{OutOfMemory（Core 通用段）} | App 决定退出或无输入降级运行（可接受性 = App 裁量，Input 不自裁） |
| Pump/Aggregate 漏调（上层装配错误） | DEBUG 断言（帧界不变量，§2.1 契约） | 工程错误不静默；RELEASE 不校验（热路径零开销） |
| InjectEvent 生产构建误调用 | 生产构建整体裁剪（符号不存在，编译期暴露） | 测试设施不进入发布面 |

---

## 6. 性能预算与约束

| 项 | 预算 | 依据 |
|---|---|---|
| PumpPlatformEvents | ≤0.2ms @1000 事件/帧（转译 = 查表 + POD 写，零堆分配） | 帧尾预算；PERF-R02 Game 线程 8ms 预算的帧尾余量分配 |
| AggregateFrame | ≤0.1ms（交换 O(1) + 手柄轮询 + 位图边沿运算） | 04 §2.2 "输入聚合"帧首段 |
| 手柄轮询 | ≤50µs @4 手柄（Core 原语调用 + 布局映射查表） | — |
| 常驻内存 | ≤1MB（双缓冲 + 队列环形存储 + 设备表，启动期一次性；**记账 Tag=Input——IN-ARB-3 方案 C 落定，宪法 v1.5 MemTag v1.2**）；InputSnapshot 逐字段核算 538B ≤1KB（§2.2 核算表） | — |
| 稳态堆分配 | 0/帧 | MEM-R05 硬约束 |
| 离散事件量 | 设计上限 ≤256 离散事件/聚合帧（正常键鼠交互远低于此；超限走溢出丢弃路径） | Core 单帧 ≤1000 事件告警口径的子预算（06 §3 事件风暴监控联动） |
| 打点开销 | 2 Zone ≤100ns/次 | 06 §3 CPU Zone 口径（设施经 Core 边、调用归属 Profiler 观测边，§2.6） |
| 主线程 IO 等待 | 0（无文件/网络面） | — |

**热点函数**：原生事件转译查表（键码映射/手柄布局映射）、位图边沿运算、载荷构造与 Publish 入队。**性能风险点**：① IME 合成期高频文本事件风暴（合成合并策略归 internal + composition 标志）；② 手柄轴噪声抖动导致归一化值振荡（死区参数 v1-evolving 可调）；③ IN-ARB-1 若落定专用采集线程，SPSC 满载节流与丢弃语义复杂度上升（默认形态无此面；满载口径已修正为 Core §2.4 TryPush 失败契约对齐，§3.1）。

**压测验收**（进入回归基准，与 06 §3 机制联动）：InjectEvent 注入回放 1000 事件/帧 @60fps × 30 分钟长跑（零泄漏 + 稳态零堆分配 + OverflowDropped=0）；5 平台泵路径冒烟；pumpMs/aggregateMs 与 InputStats 对账；确定性回放：同注入序列 → 快照与事件输出逐位一致。

---

## 7. 序列化/持久化规则

- Input **无自有持久化格式**：输入为瞬态数据，不序列化、不落盘；Core §7 schemaId 登记表**零新增**；
- 键位映射/动作绑定若经 IN-ARB-2 落定为上层职责，其配置文件格式归上层模块登记（本模块零迁移器、零 schema）；
- InjectEvent 注入钩子为 DEBUG 构建测试设施，非持久化承诺接口（internal）。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 正常 | 键盘按下/释放/长按 repeat 转译正确；鼠标 delta/wheel 帧内累计与帧界清零；手柄轴 raw + 死区归一化双值输出；边沿谓词帧界语义（WasPressed/WasReleased 恰好一次翻转为真；按下再抬起同帧双真路径）；事件发布 → S0 派发次序与订阅序（Core §2.8 契约联测） |
| 边界 | maxQueuedEvents 容量边界（满载丢弃最旧 + OverflowDropped 置位/droppedEvents 累计双口径）；4 手柄槽满登记；10 触点满；修饰键全组合；wheel 极值累计不溢出；KeyCode/布局枚举首尾值；TextInput 空串/超长截断；DeviceId=0 无效值全 API 安全；EnumDevices 返回 DeviceInfo.connected 断开槽位语义 |
| 异常 | 队列溢出计数与告警路径（Stats 真值源 vs 错误码状态位对账）；FocusLost 全态清零 + 边沿强制释放；设备断开槽位清零无幽灵按住；平台泵失败跳帧重泵不丢 OS 队列事件；未知平台事件忽略计数；Init 原语缺失分通道降级矩阵（手柄/文本/键鼠三档）；Pump/Aggregate 漏调 DEBUG 断言 |
| 并发 | 当前同线程形态：双缓冲交换幂等性（任意交换序列终态一致）；Core 总线跨线程 Publish→S0 派发联测（§2.3 发布点为帧尾，派发点次帧 S0）；IN-ARB-1 若落定专用线程：SPSC 8 生产压测零丢失（Core §8 口径）+ 满载丢弃语义（TryPush 失败口径，对齐 Core §2.4）+ 关停排空无残留 |
| 确定性回放 | InjectEvent 固定序列 → InputSnapshot 与离散事件输出逐位一致（供上层回归复用） |
| 性能 | §6 压测项进回归基准；pumpMs/aggregateMs 与 InputStats 对账；30 分钟长跑零泄漏 + 稳态零分配（MemTag 速率表，Tag=Input） |
| 合规 | 平台条件编译零出现（DEP-R03 ifdef 扫描，`src/input/` 白名单外报警）；业务模块符号零引用（Scene/Renderer/Physics/ECS/Asset/Editor 等 banned_edges 全集）；Math/Asset/ECS 零引用（无边即禁）；直接 new/delete 零引用（MEM-R01）；Core Event ABI 零触碰（载荷 POD 值拷贝、签名零修改审计）；Zone 仅 2 处（低侵入侵入性审计，调用归属 Profiler 观测边）；MemTag 记账仅 Tag=Input（IN-ARB-3 方案 C 落定，v1.2 枚举合规扫描） |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明（含候选方案） |
|---|---|---|---|
| IN-ARB-1 | 采集线程模型 | THR-R06/THR-R01/04 §2.1 线程角色表 / Core §1.2 线程创建权 | **waiting-arbitration（未决议，维持登记）**。A=Game 线程帧尾泵 + 同线程双缓冲交换（本文默认表述，零线程零锁）vs B=专用采集线程（泵取耗时移出主循环帧尾，移动端卡顿敏感场景收益）。R2 方案 B 候选代价补记：① 需 Core 线程创建权扩围 + 04 §2.1 线程角色表增补 + SPSC 满载节流复杂度（触 THR 面须 ARB-D06）；② **SPSC 满载策略前置确认项**——Core §2.4 SPSCQueue 契约为 TryPush 失败口径，若需"丢弃最旧"须先明确 Core 侧合规载体（§3.1 预案已同步修正为 TryPush 失败口径）；③ **GetSnapshot/谓词 [Any] 无撕裂读契约重审**——跨线程化后原子交换内存序须重审（默认形态同线程交换无此面） |
| IN-ARB-2 | 动作映射层归属 | 职责口径（01 §2"采集与抽象分发"）/ UE Enhanced Input 对标 | **waiting-arbitration（未决议，维持登记）**。A=Input 仅原始设备事件抽象分发，动作映射（key→action 绑定/输入上下文）归上层适配（App/游戏插件/Editor 各自实现，本文默认表述）vs B=Input 内建轻量动作映射原语（扩权确认项；**键位映射编辑器明确不做**，人工约束不变） |
| IN-ARB-3 | Input 内部记账 MemTag 归属 | MemTag 枚举面（宪法 v1.5 MemTag v1.2）/ MEM-R05 | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 方案 C：新增 Tag=Input**（MemTag v1.2 九新 Tag 批次落定，ARB-D06 枚举递增通道，先例=R-ARB-6 流程成熟；R2 候选面收窄登记史：A=借 Tag=Temp 已被 R-ARB-6+S-ARB-5 否决、B=借 Tag=PerFrame 语义失配——均随决议排除留档）。正文 §3.2/§4.1/§6/§8 已按落定值回填 |
| IN-ARB-4 | 0x000B/0x000C 错误码段批处理回填 | Core §2.2 错误码分段登记表（分段权威位置）/ rules/engine_rules.yaml error_segments | 文档维护项（同 AN-ARB-8 性质），非裁决项。R2 批处理范围修正：rules/engine_rules.yaml **新建 error_segments 节**（现无该节，非回填既有节）+ Core §2.2 分段登记表**同批回填 0x000B（animation）与 0x000C（input）**，按 **0x000B→0x000C 序**登记（0x000C 衔接 0x000B 之后） |
| IN-ARB-5 | Input→Profiler 观测边登记回填 | 01 §3.1 边清单 / global_deps.md / engine_rules.yaml dag_edges | 文档维护项，非裁决项（人工执行令已定性为显式允许观测边）：01 §3.1 业务→Profiler 12 条边清单与 global_deps.md 均未含 Input→Profiler 行，须回填登记，消除机读校验口径与人工口径的偏差。R2 两路线决策记录：**orchestrator 拍板 = 路线 A（回填 Input→Profiler 观测边）**，理由：① 01 §5.1 规则 3"所有模块可选依赖 profiler"逐条登记政策——有观测用法即须登记，不留隐性偏差；② 与 Animation 批次口径一致性（Animation 同批已按逐条登记处理）。路线 B（Input 零 Profiler 符号引用 → 免登记，S-6-ARB-2 先例）**留档为备选**（若后续裁定 Input 打点全部走 Core Zone 设施、无直接 Profiler 符号，可改走 B 免登记）。回填时点约束：**先于 Input 叶子编码**（DEP-R01 [AUTO] 机读校验生效前，§1.3 已同步登记）。另登记批处理待办（不在本文档改动范围）：global_deps.md L4 版本头"13 条"陈旧计数随本批处理顺带修正为 **12 条 + Input 新增** |
| IN-ARB-6 | 光标捕获/相对鼠标模式与 IME 控制归属 | Core §2.9 平台层职责边界 / 职责口径 | **waiting-arbitration（未决议，维持登记）**。A=v1 不做，上层经 Core 平台层原语扩展申请（本文默认表述）vs B=Input 提供最小采集模式配置 API（相对鼠标模式开关、IME 状态控制透传）——相机操控与 Editor 文本框刚需，扩权涉及 Core 平台层边界，须人工确认；候选窗定位涉窗口原生面，倾向 Core 侧。R2 范围补充（修正 R1 误归 IN-ARB-10 的归属）：**编辑器优先权窗口态的输入捕获仲裁（Editor 视口捕获期间游戏侧是否抑制）= Input↔Editor 消费契约决策点，并入本工单范围说明**（§2.5 已同步回正归属；Input v1 默认无捕获仲裁概念，是否引入/由谁定序随本工单裁决） |
| IN-ARB-7 | 手柄震动/LED/自适应触发等输出型功能 | 职责口径（人工约束 6 明确不做） | **waiting-arbitration（未决议，维持登记）**。A=维持不做（本文默认表述，登记留档防自行实现）vs B=确需时经 Core 平台层平台接口扩展 vs C=Input 扩权输出指令通道（超出"采集与抽象分发"口径，须职责边界修订） |
| IN-ARB-8 | 触控事件集深度（手势识别） | 职责口径 / 移动端路线图 | **waiting-arbitration（未决议，维持登记）**。A=仅原始触点事件采集分发（本文默认表述）vs B=手势识别原语（tap/swipe/pinch，属映射层延伸，与 IN-ARB-2 联动裁决） |
| IN-ARB-9 | 离散事件集范围（连续量事件化） | Core 单帧 ≤1000 事件告警口径 / DEP-R09 | **waiting-arbitration（未决议，维持登记）**。A=最小离散集 + 轮询态主通道（MouseMove/触摸移动不发事件，本文默认 v1-frozen 语义）vs B=全事件发布（消费便利 vs 事件总线压力与风暴风险）；A 已按 v1-frozen 登记，翻案走 ARB-D06 |
| IN-ARB-10 | Core 平台子层输入采集原语增补 + Input 装配位回填 | Core §2.9 平台层（抽象 v1-frozen / 原语 v1-evolving 只增）/ core/platform 叶详设 / App 详设装配序 | 文档维护 + 跨文档契约登记项（DEP-R03 落点：Input 目录零平台宏，采集必须经 Core 注入原语；Core §2.9 现只有窗口事件无键鼠手柄泵）：批处理范围 = Core §2.9 增补输入采集原语条目（原生事件泵/手柄轮询/文本输入原语）+ platform 叶详设回填 + App 详设装配序补 Input::Init 阶段位。R2 范围增补：**Core 平台原语内部监视线程是否属 Core 侧 THR-R06 白名单域 = 待 Core 侧确认，该假设合法性与口径登记并入本工单回填范围**（§4.3 正文已改为"待 Core 侧确认"表述，Input 不单方面定性）；另注：R1 曾误将 Editor 捕获仲裁归属本工单，R2 已回正至 IN-ARB-6（见该行范围补充）。若 guardian 判定 Core 抽象面 v1-frozen 不可只增 → 升级人工仲裁（候选：A=平台层 v1-evolving 只增档承接 vs B=独立平台扩展目录白名单，类比 DEP-R03 App 平台入口先例）。**⑪批次回填口径（MODULE-BATCH-ARB11-19）：本工单未随批决议，Core 回填时点约束注记保持——Core §2.9 输入采集原语增补回填完成前，依赖该原语的编码面维持既有口径（IN-ARB-10 先例同构时点约束）** |

> 工单移交：以上工单由 engine-architecture-guardian 收集为权衡工单。**⑫批次决议（MODULE-BATCH-ARB11-19）已回填：IN-ARB-3=C（MemTag=Input 落定，正文记账口径同步修订；IN-ARB-10 的 Core 回填时点约束注记保持不变）**；IN-ARB-1/2/6/7/8/9 为设计权衡/扩权确认项，维持 waiting-arbitration 登记口径（本文档默认表述不构成裁决；IN-ARB-9 已登记 v1-frozen 语义，翻案须 ARB-D06）；IN-ARB-4/5/10 为文档维护/契约登记批处理项（非裁决项；IN-ARB-10 含 Core 抽象面解释分歧的升级条款与监视线程口径待确认项）。
