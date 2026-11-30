# Input 叶子详设：IN-2 平台事件转译器（translator）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈340 行（**≤500 达标，零豁免**）
> 上位文档：[input_module_detailed_design.md](../input_module_detailed_design.md) v1.2 §1.1/§2.4/§5/§6/§8 · 拆分：[split_L1.md](split_L1.md) §3 IN-2 行 + §4 接缝 S-2/S-4/S-5
> 宪法锚点：DEP-R03（零平台条件编译）· MEM-R01/R05 · THR-R01/R08 · API-R01
> 决议内化：**IN-ARB-3 = 方案 C（MemTag=Input）——本叶零分配，映射表由 IN-6 以 Tag=Input 预分配后移交只读（S-1）**；**IN-ARB-9 = 方案 A——本叶对连续量（MouseMove/触摸移动）只产出状态增量、不产出离散事件类型，为该取舍的第一执行点（发布面第二执行点在 IN-5）**；**IN-ARB-6（捕获仲裁归属）评审中口径不落定——本叶零捕获过滤概念**；IN-ARB-2/7/8 对应面零预留
> **⏳ IN-ARB-10 时点约束（头部显式登记）：本叶依赖 Core §2.9 平台输入采集原语——Core 输入采集原语增补回填完成前，本叶依赖该原语的编码面维持既有口径、不启动编码；对原语只做"经 Core 注入原语调用"的接口面引用登记，不预设原语签名（S-5）**

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

将 **Core 平台输入原语泵取的原生事件**转译为引擎抽象事件/状态增量：键码映射查表、手柄标准布局映射、6 轴死区归一化双值产出、文本输入合成合并。平台差异吸收的**唯一落点**（映射表 internal）。

### 1.2 做什么 / 不做什么

- **做**：
  - 键码映射查表（扫描码驱动式，原生码 → KeyCode + 修饰键 + repeat）；
  - 手柄布局映射表（XInput/DualSense/NS 等平台差异 → 标准布局 GamepadButton/GamepadAxis，internal）；
  - 6 轴死区归一化（raw u16 → normalized f32 双值输出，死区参数来自 InputConfig）；
  - 文本输入合成合并策略（composition 标志透传 + 超长截断，顶层 §5）；
  - 原生热插拔通知 → 抽象 DeviceId/DeviceClass 设备事件转译（S-4 单向上报 IN-4）；
  - 未知/未登记平台事件忽略 + DEBUG 计数（前向兼容，顶层 §5）。
- **不做**：
  - 缓冲管理与交换（IN-3；本叶经 S-2 写入面单向写入）；
  - 设备槽位登记/清零处置（IN-4；本叶只上报抽象设备事件，槽位处置归 IN-4）；
  - 事件 Publish 入总线（IN-5；本叶只产出抽象事件数据）；
  - 捕获仲裁/动作映射/手势识别/输出型功能（IN-ARB-2/6/7/8 评审中，零预留）；
  - **零平台条件编译**（DEP-R03：平台宏仅存在于 `src/core/platform/`，本叶只见 Core 注入原语）。

### 1.3 允许依赖

- 层内：IN-1（枚举/载荷类型）；**IN-3 采集缓冲写入面（单向写入边，S-2）**；IN-4（仅 S-4 转译回调接缝，单向，禁止反向）；
- 模块级：Core（平台输入采集原语——**受 IN-ARB-10 回填时点约束，见头部**；Result/错误码 0x000C 段；Zone 设施不直接使用——打点归 IN-6）。

### 1.4 禁止依赖 / 禁止调用清单

- IN-3 快照**读取面**与交换接口（S-2 约束：只写不读）；
- IN-5 Publish 通道（发布动作不归本叶）；
- IN-4 槽位登记/清零**写接口**（本叶只上报抽象设备事件，槽位处置归 IN-4）；
- 平台宏条件编译（DEP-R03，`src/input/` ifdef 扫描报警面）；
- 一切业务模块符号（banned_edges 全集）；Math 符号（无边即禁）；
- 直接 new/delete（MEM-R01：转译零堆分配，查表数据由 IN-6 启动期预分配移交）；
- 自建线程/阻塞等待（THR-R06/R08：泵取在 [Game] 由 IN-6 驱动，本叶同步转译）。

---

## 2. 对外公开 API 契约

> 本叶为**模块内消费面**（被 IN-6 编排调用，经 S-2 写 IN-3、经 S-4 报 IN-4），不对外（跨模块）暴露。契约头归属：`input_translator.h`（本叶）。签名参数中的"原语原生事件视图"为 Core 平台输入原语的不透明读出结构——**签名不预设，随 IN-ARB-10 Core 回填对齐（时点约束，见头部）**；下列签名中原语参数以 `RawEventView` 占位表述。

```
// ── 表绑定（Init 期，S-1：存储归 IN-6 Tag=Input 预分配，本叶持只读视图）──
fn BindTranslationTables(TableView) -> void        // [Game]；Init 期 IN-6 移交键码映射/手柄布局映射
                                                   //  只读视图；重复绑定 = 工程错误断言；零拷贝零分配

// ── 转译主面（[Game]，PumpPlatformEvents 期被 IN-6 逐原语事件驱动）──
fn TranslateKey(RawEventView) -> TranslatedKey
                                                   // [Game]；查表 → { KeyCode, scancode, modifiers, repeat }；
                                                   //  未命中 → KeyCode 无效值 + DEBUG 计数（不失败）
fn TranslateMouse(RawEventView) -> MouseStateDelta
                                                   // [Game]；产出 { delta 增量, wheel 增量, 按钮抽象边沿, pos }
                                                   //  经 S-2 写入面写 IN-3；**连续量（位移/wheel）只产出状态增量、
                                                   //  不产出离散事件类型（IN-ARB-9 方案 A 第一执行点）**
fn TranslateGamepadFrame(deviceId, RawEventView) -> GamepadFrame
                                                   // [Game]；布局映射查表 + 6 轴死区归一化 → 双值
                                                   //  { 6×raw u16, 6×normalized f32 } + 按钮位集边沿；
                                                   //  经 S-2 写入面写 IN-3 槽位
fn TranslateText(RawEventView) -> TextChunk        // [Game]；合成合并（composition 标志透传）+ 超长截断
                                                   //  （截断上限登记于实现，顶层 §5）；经 S-2 写入面写 IN-3
fn TranslateDeviceHotplug(RawEventView) -> DeviceEventAbstract
                                                   // [Game]；原生热插拔通知 → 抽象 { DeviceClass, 连接/断开, 平台名 }；
                                                   //  S-4 单向上报 IN-4（槽位分配/清零归 IN-4，本叶不做）

// ── 容错读面（[Any]，DEBUG/诊断用）──
fn QueryUnknownEventCount() -> u32                 // [Any]；未知/未登记平台事件 DEBUG 计数（前向兼容，Release 归零）
```

- **错误码**：本叶无独立失败返回路径（转译=查表+POD 写，容错走"未命中→无效值+计数"口径）；Core 原语调用失败由 IN-6 编排层统一处置（PumpFailed，0x000C_0001，出口在 IN-6）；
- **线程约束**：全部转译 [Game]（Pump 期同步调用，零跨线程面）；QueryUnknownEventCount [Any]（只读 u32 计数读）；
- **ABI 稳定标记**：TranslatedKey/MouseStateDelta/GamepadFrame/TextChunk/DeviceEventAbstract = **internal**（模块内接缝面，不进公共 ABI）；映射表内容 = internal（顶层 §2.7）；"连续量不产出离散事件"语义 = v1-frozen（IN-ARB-9 落档）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
TranslationTables { 键码映射表（扫描码→KeyCode 索引数组）；手柄布局映射表（平台标识→标准布局映射）；
                    死区参数组（InputConfig 快照副本） }      // 存储归 IN-6 预分配（S-1，Tag=Input），
                                                             //  本叶持只读视图、生命周期 = Init→Shutdown
DebugCounters { unknownEvents: u32 }                          // DEBUG 构建计数器，Release 恒零（编译裁剪）
```

- **所有权**：映射表存储归 IN-6（S-1 单点，Tag=Input 记账）；本叶持**只读视图**，禁写禁释放；转译结果数据归 IN-3 采集缓冲（S-2 写入后所有权移交）；
- **生命周期**：视图生命周期 = BindTranslationTables 至 Shutdown（IN-6 关停释放后视图失效，Shutdown 后本叶全 API 调用 = 违规断言，断言面归 IN-6）；
- **指针/引用约束**：映射表视图禁外泄至其他叶子/模块（internal 面）；RawEventView 为 Core 原语帧内有效读出视图，禁跨帧缓存（原语缓冲语义，随 IN-ARB-10 回填对齐）；零堆分配路径（MEM-R05：转译全程查表 + POD 写）。

---

## 4. 关键时序流程

- **初始化（被 IN-6 编排，[Game]）**：BindTranslationTables(IN-6 预分配移交的只读视图) → 绑定断言（单次）→ 就绪。映射表内容构建由 IN-6 启动期完成（本叶只消费）；
- **每帧转译主流程（PumpPlatformEvents 内，[Game]，帧 N 尾）**：IN-6 经 Core 平台输入原语泵取原语事件 → 逐事件分派：键盘 → TranslateKey；鼠标 → TranslateMouse；手柄 → TranslateGamepadFrame；文本 → TranslateText；热插拔 → TranslateDeviceHotplug（S-4 报 IN-4）；未知 → 忽略 + DEBUG 计数。各转译产出经 S-2 写入面写 IN-3 采集缓冲；离散事件数据（按键/按钮边沿/文本/设备事件）随编排交 IN-5 发布（本叶不触碰发布）；
- **异步路径（热插拔）**：OS 异步通知经 Core 平台原语内部缓冲 → 帧尾 Pump 统一泵出 → TranslateDeviceHotplug → IN-4 处置链（本叶零线程零阻塞，THR-R06/R08）；
- **销毁（Shutdown，被 IN-6 编排）**：无自有资源释放（存储归 IN-6）；视图失效，API 进入断言面。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 原生键码/按钮未命中映射表 | KeyCode/按钮无效值返回 + DEBUG unknownEvents 计数 | 不失败、不告警升级（前向兼容，新设备旧表容忍） |
| 未知/未登记平台事件 | 忽略 + DEBUG 计数（Release 归零） | 不失败（顶层 §5 前向兼容行） |
| 文本输入超长载荷 | 截断至上限 + 计数（上限登记于实现） | 不崩溃；composition 合并策略 internal（IME 风暴缓解） |
| 文本原语缺失（平台能力差异，Init 已降级） | IN-6 侧已禁用文本通道 → 本叶 TranslateText 不被驱动（通道级隔离，非本叶分支） | 分通道降级（顶层 §5 矩阵），本叶零特殊分支 |
| 手柄原语缺失（同上） | TranslateGamepadFrame 不被驱动 | 同上 |
| 死区参数非法（Config 越界） | IN-6 Init 校验拦截（参数进入前钳制），本叶不校验（单一校验点原则） | 工程错误在 Init 暴露 |
| BindTranslationTables 重复/视图为空 | 工程错误断言（DEBUG），不静默 | RELEASE 行为 = 视图空表返回无效值（不崩溃底线） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 转译总预算（Pump 内子项） | ≤0.2ms @1000 事件/帧（顶层 §6 PumpPlatformEvents 预算的主体） | 转译 = 查表 + POD 写，零堆分配 |
| 单事件转译 | 键码查表 O(1)；手柄帧 O(槽数×轴数)=O(24) 固定步；文本 O(载荷长) | 查表数据结构候选见 §9 R-1 |
| 死区归一化 | 6 轴/槽固定算术，无查表 | raw u16 → f32 单次除法 + 钳制 |
| 堆分配 | 0/帧（MEM-R05） | 表预分配于 IN-6（S-1） |

- **热点**：键码映射查表（键盘事件量最大）、手柄布局映射 + 归一化（4 槽轮询路径）、文本合并缓冲（IME 风暴场景）；
- **性能风险点**：① IME 合成期高频文本事件（合并策略 internal，顶层 §6 风险①落点）；② 手柄轴噪声抖动（死区参数 v1-evolving 可调，顶层 §6 风险②落点）；
- **压测指标**：InjectEvent 回放 1000 事件/帧 @60fps × 30 分钟长跑中转译路径零泄漏零分配；5 平台泵路径冒烟（转译正确性，**执行受 IN-ARB-10 回填时点约束**）；确定性回放逐位一致（§8）。

---

## 7. 序列化/持久化规则

- 无自有持久化格式（映射表为编译期/启动期构建的内存只读数据，不落盘、零 schemaId 登记）；
- 平台差异映射表内容变更 = internal 演进，无版本承诺（顶层 §2.7 internal 档）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 键盘按下/释放/长按 repeat 转译正确（扫描码 → KeyCode/modifiers/repeat）；手柄 4 槽布局映射 + 6 轴 raw/归一化双值输出；鼠标按钮边沿抽象产出；热插拔通知 → 抽象设备事件（S-4 上报次序）；文本 composition 标志透传 |
| 边界 | 死区边界值（恰好等于/略超阈值）归一化钳制；轴极值 u16 上/下界；文本空串/恰好上限/超限截断；映射表首尾扫描码；4 手柄同时驱动；修饰键全组合映射 |
| 异常 | 未知键码/按钮 → 无效值 + 计数不失败；未知平台事件忽略计数；表未绑定断言；文本原语缺失通道不被驱动（降级矩阵联测）；S-2 写入面容量保护返回路径 |
| 并发 | 不适用（全 [Game] 同步面）；与 Core 总线 Publish→S0 派发联测中本叶零直接参与（发布归 IN-5，间接覆盖） |
| 确定性回放 | 同注入序列 → 转译输出（含双值轴）逐位一致（供 IN-6 §8 回放联测） |
| 合规 | `src/input/` 平台宏零出现（DEP-R03 扫描）；零堆分配探针（转译热路径）；零业务/Math 符号引用 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| IN-2-R1 | 键码映射表数据结构：直接索引数组（扫描码→KeyCode，O(1)）vs 哈希表 vs 二级稀疏表 | A=直接索引数组（O(1) 零哈希开销，代价=码域全幅存储，u16 码域 512~64K 项 × 2B 可控）；B=哈希（省内存，常数大，转译热路径不友好）；C=二级稀疏表（折中，结构复杂） | Pump 热路径预算、IN-6 预分配容量（S-1） | 倾向 A（码域宽度联动 IN-1-R1） |
| IN-2-R2 | 死区归一化算法：单阈值线性钳制（v1 默认）vs 内/外双阈值 + 缓动曲线 | A=单阈值（算术最简、确定性回放友好）；B=双阈值+曲线（手感更好，参数面膨胀，v1-evolving 参数组可承接） | 手柄手感、InputConfig 参数组、回放一致性 | 倾向 A（B 作为 v1-evolving 参数组预留演进位，不改变双值输出契约） |
| IN-2-R3 | 文本合成合并落点：IN-2 internal 合并（现行顶层口径）vs 原样透传由消费方合并 | A=IN-2 合并（IME 风暴在采集侧收敛，消费方简单）；B=透传（本叶最薄，但每消费方重复实现合并、风暴风险外溢） | IN-5 文本载荷、上层消费方、§6 风险① | 倾向 A（顶层 §5"合成合并策略归 internal"现行口径） |
| IN-2-R4 | DEBUG unknownEvents 计数是否并入 InputStats：仅 DEBUG 读面（现行）vs 并入 Stats 字段（v1-evolving 只增可承接） | A=仅 DEBUG 读面（Stats 面保持运行时语义纯净）；B=并入（面板可见性好，但 Release 恒零字段进 Stats 有噪声） | IN-6 Stats 汇聚、性能面板 | 倾向 A（若面板确需，走 v1-evolving 只增通道补字段，不预设） |
| IN-2-R5 | 原生热插拔转译与 IN-4 交接形态：同步函数返回值上报（现行 S-4）vs 注册回调由 IN-4 持钩子 | A=同步返回值（IN-6 编排显式转发，驱动序单点可查）；B=回调（耦合 IN-2↔IN-4 双向注册面，S-4 单向性弱化） | S-4 接缝、IN-6 编排、层内无环证明 | 倾向 A（保持 S-4 严格单向） |
