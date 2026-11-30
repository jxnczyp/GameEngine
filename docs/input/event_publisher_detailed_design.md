# Input 叶子详设：IN-5 离散事件发布器（event_publisher）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈200 行（**≤500 达标，零豁免**）
> 上位文档：[input_module_detailed_design.md](../input_module_detailed_design.md) v1.2 §2.3/§3.1/§5/§8 · 拆分：[split_L1.md](split_L1.md) §3 IN-5 行 + §4 接缝 S-1/S-2
> 宪法锚点：API-R01 · MEM-R01/R05 · THR-R03（有界队列）· Core Event ABI 冻结面零触碰
> 决议内化：**IN-ARB-3 = 方案 C（MemTag=Input）——队列环形存储归本叶、分配动作归 IN-6（S-1 单点，Tag=Input），本叶零分配调用**；**IN-ARB-9 = 方案 A（最小离散事件集 + 轮询态主通道）——本叶为"MouseMove/触摸移动不发布"取舍的执行点（v1-frozen 语义，翻案走 ARB-D06，本叶不预设翻案结论）**；**IN-ARB-6（捕获仲裁归属）评审中口径不落定——本叶零捕获过滤概念**；IN-ARB-2/7/8 对应面零预留
> 依赖口径：本叶不依赖 Core §2.9 平台输入采集原语（仅依赖 Core EventBus 既有发布面），**不受 IN-ARB-10 回填时点约束**

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

离散事件经 Core 总线的**唯一发布面**：事件 ID 集注册、载荷构造（POD，span 视图）、Publish 入总线队列、有界队列溢出处置。

### 1.2 做什么 / 不做什么

- **做**：
  - Init 期事件 ID 集注册（9 事件：KeyPressed/KeyReleased/MouseButtonPressed/MouseButtonReleased/TextInput/GamepadButtonPressed/GamepadButtonReleased/DeviceConnected/DeviceDisconnected；重名 = Result 失败，顶层 §4.1）；
  - 抽象事件 → Core Event 载荷构造与 Publish（发布点 = Pump 帧尾；载荷生命周期 = 至本帧末，顶层 §2.3）；
  - 连续量过滤执行（MouseMove/触摸移动不发布——IN-ARB-9 方案 A 执行点；发布面断言级双保险，主防线在 IN-2 不产出）；
  - 有界队列溢出处置（丢弃最旧 + OverflowDropped 单帧状态位置位 + droppedEvents 累计 + Warn，顶层 §3.1/§5）。
- **不做**：
  - 事件派发（S0 同步点归 Core §4.2 既有语义，本叶零派发面）；
  - 事件语义转译（IN-2）；
  - 设备事件来源判定（IN-4 上报，本叶只收发布请求）；
  - Stats 聚合（IN-6 汇聚；本叶提供 queued/dropped/溢出状态位读面）；
  - 捕获仲裁/动作映射/手势/输出型功能（IN-ARB-2/6/7/8 评审中，零预留）。

### 1.3 允许依赖

- 层内：IN-1（事件载荷 POD）；**无其他层内出边**（被 IN-2/IN-4/IN-6 单向请求发布）；
- 模块级：Core（EventBus RegisterEvent/Publish——**仅发布面，Event ABI 零触碰**：载荷 POD、span 传递、签名零修改，顶层 §2.3 硬约束）。

### 1.4 禁止依赖 / 禁止调用清单

- Core Event ABI 任何修改面（冻结面审计项：载荷类型/派发签名零修改）；
- IN-3 缓冲结构（载荷驻留采集缓冲的所有权关系由 S-2 落定，本叶不直接操作缓冲——只持 span 视图构造载荷）；
- 无界队列（THR-R03：maxQueuedEvents 有界硬上界，InputConfig 语义）；
- 堆分配（环形存储由 IN-6 预分配 S-1；MEM-R01/R05）；
- 一切业务模块符号 / Math 符号（无边即禁）；平台宏（DEP-R03）；自建线程/阻塞等待（THR-R06/R08）；
- 连续量事件类型（MouseMove/触摸移动载荷在 IN-1 类型集显式不存在，IN-ARB-9 落档）。

---

## 2. 对外公开 API 契约

> 本叶为**模块内消费面**（发布请求面被 IN-2/IN-4/IN-6 单向调用），不对外（跨模块）暴露——订阅方只见 Core 总线契约。契约头归属：`input_event_publisher.h`（本叶）。

### 2.1 注册面（Init 期，[Game]）

```
fn RegisterEventIdSet() -> Result<void>   // [Game]；Init 期注册 9 事件 ID（Core §2.8 RegisterEvent 契约）；
                                          //  重名 → Result 具名失败 = App 启动终止（工程错误口径，顶层 §4.1）；
                                          //  事件集 v1-evolving 只增
```

### 2.2 发布面（[Game]，Pump 期被 IN-2/IN-4/IN-6 单向请求）

```
fn PublishKey(PressedOrReleased, keyCode, scancode, modifiers, repeat) -> PublishStatus
                                          // [Game]；构造 KeyPressed/KeyReleased POD 载荷 → Publish
fn PublishMouseButton(button, pos, modifiers, isDown) -> PublishStatus
                                          // [Game]；MouseButtonPressed/Released
fn PublishTextInput(codepoints: span, composition: bool) -> PublishStatus
                                          // [Game]；TextInput（span 只读视图指向 IN-3 采集缓冲驻留载荷，
                                          //  生命周期=至本帧末——S-2 所有权链，本叶零拷贝）
fn PublishGamepadButton(deviceId, button, isDown) -> PublishStatus
                                          // [Game]；GamepadButtonPressed/Released（deviceId 经 IN-4 槽位语义有效性前置）
fn PublishDeviceConnected(deviceId, deviceClass, name) -> PublishStatus
fn PublishDeviceDisconnected(deviceId) -> PublishStatus
                                          // [Game]；IN-4 断开处置链末端触发（本叶唯一设备事件入口）
fn Publish(InputEventView) -> PublishStatus
                                          // [Game]；IN-6 InjectEvent 注入路径的泛化入口（DEBUG 构建随注入面裁剪）
                                          //  连续量 typeTag → 拒绝 + 断言（IN-ARB-9 执行点双保险）
```

### 2.3 溢出与读面

```
fn PublishStatus 语义：{ Accepted, DroppedOldest(本次发布成功且触发丢弃最旧), RejectedOverflow(极端双满) }
                                          // 丢弃最旧 = 顶层 §3.1 溢出口径（v1 落定，非权衡项）
fn DrainQueuedCount() -> u32              // [Any]；当前队列深度（IN-6 Stats.queuedEvents 底座）
fn QueryOverflowFlag() -> bool            // [Any]；OverflowDropped 单帧状态位（实时对账用途，顶层 §2.6 建-1 口径；
                                          //  与 droppedEvents 累计计数语义区分，对账冲突以 Stats 为准）
fn QueryDroppedTotal() -> u32             // [Any]；droppedEvents 累计（单一真值源读面，IN-6 汇聚底座）
```

- **线程约束**：注册/发布全 [Game]（Pump 期同步面）；读面 [Any]（只读计数/状态位）；派发侧跨线程性归 Core 总线（本叶零线程面，THR-R01/R06）；
- **ABI 稳定标记**：9 事件 ID 集与载荷字段 = v1-evolving（只增）；"连续量不发布"语义 = v1-frozen（IN-ARB-9 落档）；PublishStatus/内部队列布局 = internal；Core Event ABI = v1-frozen 零触碰（审计项）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
EventOutbox {
  ring: 有界事件队列环形存储（容量 = InputConfig.maxQueuedEvents，默认 4096，硬上界）
  overflowFlag: OverflowDropped 单帧状态位（单帧语义，聚合期不清——由发布侧翻转语义维护）
  droppedTotal: u32（累计计数，单一真值源）
}   // 环形存储所有权归本叶（逻辑视图）；分配动作归 IN-6（S-1 单点，Tag=Input，GeneralHeap，MemTag v1.2）
```

- **所有权**：环形存储归本叶；**事件载荷缓冲归 IN-3 采集缓冲所有**（本叶发布的 span 为只读视图指向驻留载荷，顶层 §3.2）——生命周期 = Pump(N 尾) 发布 → 至 Pump(N+1) 重置，覆盖消费窗（帧 N+1 全程），Core"发布者保证至本帧末有效"契约满足、无需拷贝；
- **生命周期**：RegisterEventIdSet（Init）→ 稳态发布/溢出轮转 → Shutdown 排空（动作归 IN-6 编排，O(n)）；
- **指针/引用约束**：① span 载荷禁跨帧持有（Core §2.8 契约 + 顶层 §3.3）；② 环形存储禁外泄（读面仅计数/状态位）；③ 丢弃最旧 = 环头推进，载荷本体不释放（归 IN-3 帧末重置，所有权链不破）；④ 队列容量硬上界不可绕过（THR-R03）。

---

## 4. 关键时序流程

- **初始化（被 IN-6 编排，[Game]）**：BindOutbox(IN-6 预分配移交环形存储) → RegisterEventIdSet（重名失败 = 启动终止）→ 就绪；
- **每帧发布时序（[Game]，帧 N 尾 Pump 段）**：IN-2 转译产出抽象事件 → IN-6 编排转发发布请求（或 IN-4 处置链末端设备事件请求）→ 本叶载荷构造（POD + span 视图）→ Publish 入 Core 总线队列 → 满载时丢弃最旧 + OverflowDropped 置位 + droppedTotal 累计 + Warn；
- **派发时序（归 Core，本叶零参与）**：S0(N+1) 同步点派发 → 订阅方到达 → AggregateFrame(N+1) → 消费方同帧可见（零额外延迟，顶层 §4.2）；
- **注入路径（DEBUG，被 IN-6 InjectEvent 驱动）**：InputEventView → 泛化 Publish（连续量拒绝断言）→ 与正常发布同通道（回放一致性）；
- **销毁（Shutdown，被 IN-6 编排，THR-R09）**：拒绝新发布 → 排空队列 O(n) → 环形存储释放归 IN-6；Unsubscribe/总线关停口径联动由 IN-6 执行（本叶无订阅面）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 事件队列溢出（maxQueuedEvents） | 丢弃最旧 + OverflowDropped 单帧状态位置位 + droppedTotal 累计（单一真值源）+ Warn | 不崩溃；持续溢出 = 配置信号（上限上调或事件风暴排查，面板可见，顶层 §5） |
| 双满极端（环满且本次再拒） | RejectedOverflow 返回 + 计数 | 不阻塞发布方（THR-R08）；理论路径（容量保护联防） |
| RegisterEventIdSet 重名冲突 | Result 具名失败 → App 启动终止（工程错误不静默） | 不降级 |
| Core Publish 调用失败 | 计数 + Warn，本帧该事件丢弃 | 下帧自然恢复（OS/采集侧队列不丢，顶层 §5 重泵语义联动） |
| 连续量载荷误入发布面 | 拒绝 + DEBUG 断言（IN-ARB-9 双保险执行点；主防线 IN-2 不产出） | 工程错误不静默；RELEASE 静默拒绝 |
| 注入钩子生产构建误调用 | 生产构建整体裁剪（符号不存在，编译期暴露，顶层 §5） | 测试设施不进发布面 |
| 队列/载荷生命周期违例（跨帧 span） | 结构性杜绝（载荷归 IN-3 帧末重置）+ DEBUG 段位断言 | 工程错误不静默 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 单次 Publish | O(1) 入队（载荷构造 = POD 写 + span 包装，零拷贝零分配） | 发布方路径 |
| 离散事件量 | 设计上限 ≤256 离散事件/聚合帧（顶层 §6：正常键鼠交互远低于此；超限走溢出丢弃路径） | Core 单帧 ≤1000 事件告警口径的子预算（06 §3 联动） |
| 溢出处置 | O(1)（环头推进） | 无搬运 |
| 常驻内存 | 环形存储 ≤ maxQueuedEvents × 载荷尺寸上界——计入 IN-6 ≤1MB 总预算（容量 × 尺寸复核随实现定案） | Tag=Input（S-1） |
| 堆分配 | 0/帧稳态（MEM-R05） | 存储启动期一次性（S-1） |

- **热点**：载荷构造与入队（事件量线性）；溢出路径为冷路径（设计上限内不触发）；
- **性能风险点**：IME 合成期文本事件风暴（合并归 IN-2 internal；发布面溢出处置兜底）；按住键 repeat 频率（repeat 事件量 = 平台原语决定，队列有界兜底）；
- **压测指标**：InjectEvent 注入 1000 事件/帧 @60fps × 30 分钟长跑（OverflowDropped=0 + 零泄漏 + 稳态零分配）；事件发布 → S0 派发次序与订阅序联测（Core §2.8 契约）；溢出双口径对账（§8）。

---

## 7. 序列化/持久化规则

- 无自有持久化格式（事件队列为瞬态内存结构；Core §7 schemaId 登记表零新增）；事件载荷 span 为内存视图，非序列化承诺接口。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 9 事件 ID 注册成功；各类载荷构造字段与 IN-1 定义逐项一致；发布 → Core 总线 → S0 派发次序与订阅序正确（Core §2.8 契约联测）；载荷生命周期覆盖消费窗（帧 N+1 全程可读） |
| 边界 | maxQueuedEvents 容量边界（满载丢弃最旧：环头推进正确、OverflowDropped 置位、droppedTotal 累计双口径）；恰好满载/恰好超载 1 事件；队列空排空；空 span 文本载荷；重复注册失败路径 |
| 异常 | RegisterEventIdSet 重名 → Result 失败；Core Publish 失败计数不崩溃；连续量载荷误入 → 拒绝 + 断言（IN-ARB-9 双保险）；OverflowDropped 单帧状态位 vs droppedTotal 累计语义区分对账（冲突以 Stats 为准，顶层 §2.6 建-1）；Shutdown 排空 O(n) 无残留 |
| 并发 | 发布 [Game] 单写者面（无竞争面）；Core 总线跨线程 Publish→S0 派发联测（发布点=帧尾，派发点=次帧 S0，顶层 §4.2）；排空与关停次序（THR-R9 联动，IN-6 编排联测） |
| 确定性回放 | InjectEvent 泛化通道与正常发布同输出（同注入序列 → 事件流逐位一致） |
| 性能 | ≤256 事件/帧子预算回归；单次 Publish <1µs 量级探针；零分配探针（MemTag=Input 速率表） |
| 合规 | Core Event ABI 零触碰审计（载荷 POD、span 传递、签名零修改）；无界队列零出现（THR-R03 扫描）；零业务/Math 符号引用 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| IN-5-R1 | 载荷构造时机：Pump 期逐事件构造入队（现行）vs 聚合期批量构造 | A=逐事件（载荷生命周期契约直配"至本帧末"、S0 派发前数据就绪）；B=批量（Pump 更薄，但聚合期重复泵出/缓存原语数据，复杂度上移） | Pump 预算、载荷生命周期契约、§4 时序 | 倾向 A |
| IN-5-R2 | 事件 ID 注册失败处理：fail-fast 启动终止（现行，顶层 §4.1 口径）vs 跳过失败通道降级运行 | A=fail-fast（工程错误不静默，事件面残缺不可接受）；B=降级（部分事件通道可用，但消费方契约不确定） | Init 流程、App 启动口径 | 倾向 A（顶层现行口径，不自行变更） |
| IN-5-R3 | 连续量过滤防线配置：单防线（IN-5 执行点）vs 双保险（IN-2 不产出为主 + IN-5 断言级过滤，现行） | A=单防线（面窄，但 IN-2 未来演进（如手势）误产连续量时无兜底）；B=双保险（成本=断言一次类型判别，可忽略） | IN-2/IN-5 职责分工、IN-ARB-9 语义守护 | 倾向 B（现行双保险口径） |
| IN-5-R4 | OverflowDropped 状态位翻转时机：发布侧置位/聚合侧清除 vs 置位后由查询方自判窗口 | A=置位/清除双点（语义明确，IN-6 聚合序联动）；B=查询自判（无清除点，但"单帧"语义模糊化） | IN-6 Stats 汇聚、§5/§8 对账口径 | 倾向 A |
