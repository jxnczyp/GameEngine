# Input 叶子详设：IN-1 抽象类型与布局契约（input_types）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈160 行（**≤500 达标，零豁免**）
> 上位文档：[input_module_detailed_design.md](../input_module_detailed_design.md) v1.2（R2 通过 + ⑪~⑲批次决议回填完成）· 拆分：[split_L1.md](split_L1.md) §3 IN-1 行
> 宪法锚点：API-R01/R03/R04 · DEP-R01/R03 · MEM-R01/R05 · THR-R01（本叶无函数面，线程约束随消费方 API）
> 决议内化：**IN-ARB-3 = 方案 C（MemTag=Input 落定，宪法 v1.5 MemTag v1.2）——本叶零分配，不产生记账面**；**IN-ARB-9 = 方案 A（最小离散事件集 + 轮询态主通道，MouseMove/触摸移动不发事件，v1-frozen 语义）——本叶事件载荷类型集按最小集落档**；**IN-ARB-6（捕获仲裁归属）评审中口径不落定——本叶类型集零捕获仲裁概念字段**；IN-ARB-2/7/8 对应面（动作映射/输出型功能/手势）零类型预留，不为其建模

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

Input 全部引擎抽象输入类型的**唯一权威定义点**：KeyCode / GamepadButton / GamepadAxis / DeviceId / DeviceClass / DeviceInfo / InputSnapshot 布局 / InputConfig / InputStats / 9 事件载荷 POD / InputEvent 注入 union。**纯声明叶**：零逻辑、零函数实现、零分配。ABI 档位标注随类型落档（对齐顶层 §2.7 总表）。

### 1.2 做什么 / 不做什么

- **做**：
  - 枚举与 POD 类型定义（v1-frozen 集 / v1-evolving 只增通道逐项标注）；
  - InputSnapshot 逐字段占用核算表落档（538B ≤1KB，顶层 R2 落档由本叶承接，见 §3.2）；
  - 快照布局 v1-frozen 冻结声明（布局翻案走 ARB-D06，本叶不预设翻案结论）；
  - 事件载荷 POD 类型集（最小离散集 9 事件，IN-ARB-9 方案 A 落档）与 InjectEvent 用 InputEvent union 声明。
- **不做**：
  - 任何逻辑：转译查表（IN-2）、边沿运算（IN-3）、槽位处置（IN-4）、发布（IN-5）、编排/预分配（IN-6）；
  - 任何函数实现（纯声明叶，无出边）；
  - **KeyCode/手柄布局的平台差异映射表**（归 IN-2 internal，本叶只定义目标抽象域）；
  - 捕获仲裁/动作映射/手势/输出型功能/IME 控制的任何类型位（IN-ARB-2/6/7/8 评审中，零预留）。

### 1.3 允许依赖

- 层内：**无出边**（纯被消费叶，IN-2/3/4/5/6 全部依赖本叶）；
- 模块级：仅 Core 通用类型引用（Handle/Result 的**类型面引用**，零调用面——本叶无任何可调用函数）。

### 1.4 禁止依赖 / 禁止调用清单

- 一切其他叶子符号（IN-2/3/4/5/6 全禁——纯类型叶不得反向感知消费方）；
- 一切业务模块符号（Scene/Renderer/Physics/Audio/UI/Network/Navigation/Streaming/Animation/Asset/ECS/RAHI/Editor/App 全禁，banned_edges）；
- **Math 无边即禁**（顶层 §1.3：键码/枚举/布局本模块自足定义，禁引入 Math 类型）；
- 任何分配/系统调用/线程原语（纯声明叶，MEM-R01 面零出现）；
- Core Event ABI 修改面（本叶仅定义**发布载荷类型**，EventBus 侧类型归 Core）。

---

## 2. 对外公开 API 契约

> 本叶为**类型契约叶**：无函数签名。对外（IN-2/3/4/5/6 与跨模块消费方）暴露的全部为类型定义；ABI 档位逐项标注如下。契约头归属：`input_types.h`（本叶唯一契约头）。

### 2.1 类型契约清单（签名级，零实现）

```
type DeviceId = u16                    // v1-frozen；0=无效；槽位型（手柄 4 槽），无代际——
                                       //  断开以 DeviceDisconnected 事件 + 槽位清零为准（顶层 §2.4）
enum DeviceClass { Keyboard, Mouse, Gamepad, Touch }        // v1-frozen；新增值走 v1-evolving 增补
enum KeyCode                           // v1-frozen 集（扫描码驱动式，引擎统一键码，吸收平台差异；
                                       //  码域宽度=冻结前落定窗口，候选见 §9 R-1）；新增值 v1-evolving
enum GamepadButton                     // v1-frozen：A/B/X/Y、Start/Select、DPad×4、L1/R1/L3/R3
                                       //  （标准手柄布局，对称布局基准，顶层 §2.4）
enum GamepadAxis { LX, LY, RX, RY, LT, RT }                 // v1-frozen（6 轴）
type DeviceInfo { deviceId, deviceClass, name, connected }  // v1-evolving（字段只增）

type InputSnapshot                     // v1-frozen 布局（冻结声明见 §3.2 核算表）；
                                       //  POD 值语义，≤1KB，值拷贝返回（API-R01）
  keyboard: 键状态位图 + 修饰键集
  mouse:    屏幕坐标、帧内累计 wheel 增量、帧内累计位移 delta、按钮位集
  gamepads: MAX_GAMEPADS=4 槽位 × { connected, 标准按钮位集, 6 轴 raw + 死区归一化双值 }
  touch:    MAX_TOUCHES=10 触点 × { active, pos, phase }（桌面恒空）

type InputConfig { maxQueuedEvents: u32 = 4096; textInputEnabled: bool = true;
                   gamepadDeadzone: 死区参数组 }              // v1-evolving（字段只增，API-R03）
type InputStats { pumpedEvents, queuedEvents, droppedEvents, deviceCount: u32;
                  pumpMs, aggregateMs: f64 }                  // v1-evolving（字段只增）

// ── 离散事件载荷 POD（最小事件集 9 事件，IN-ARB-9 方案 A 落档；载荷均 POD、span 传递 API-R01；
//    字段 v1-evolving 只增）──
type KeyPressed    { keyCode, scancode, modifiers, repeat }
type KeyReleased   { keyCode, scancode, modifiers }
type MouseButtonPressed / MouseButtonReleased { button, pos, modifiers }
type TextInput     { codepoints: span, composition: bool }   // 合成态标志透传（IME 控制不做，IN-ARB-6 口径）
type GamepadButtonPressed / GamepadButtonReleased { deviceId, button }
type DeviceConnected    { deviceId, deviceClass, name }
type DeviceDisconnected { deviceId }
// 显式不含：MouseMove / 触摸移动载荷类型（IN-ARB-9 方案 A：连续量不发事件，v1-frozen 语义落档）

// ── InjectEvent 注入 union（DEBUG 测试设施载荷；internal 面，随 IN-6 出口）──
type InputEvent { typeTag; POD 载荷 union }                  // v1-evolving；生产构建整体裁剪（符号不进发布面）
```

### 2.2 线程约束 / ABI 稳定标记

- **线程约束**：本叶无函数面，THR-R01 无逐签名标注落点；全部类型为 POD 值语义，消费方线程约束随持有 API 落点（IN-6 §2）；
- **ABI 稳定标记汇总**：DeviceId/DeviceClass/KeyCode/GamepadButton/GamepadAxis/InputSnapshot 布局 = **v1-frozen**；DeviceInfo/InputConfig/InputStats/事件载荷字段/InputEvent = **v1-evolving**（只增，API-R03）；快照内部 padding 与枚举底层编码 = **internal**（§9 R-1/R-3 候选面）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

### 3.1 所有权与生命周期

- 全部类型为**值语义 POD**，无堆所有权、无析构逻辑；生命周期随消费方栈帧/预分配缓冲（IN-6 S-1 单点），本叶零存储；
- TextInput.codepoints 为 span 只读视图：底层缓冲归 IN-3 采集缓冲（S-2 所有权链），生命周期 = 至本帧末（Core Event 契约，顶层 §2.3），消费方禁跨帧持有（顶层 §3.3 结构性禁令的类型面表达）。

### 3.2 快照逐字段占用核算表（538B，顶层 R2 落档 → 本叶承接）

| 字段组 | 占用明细 | 小计 |
|---|---|---|
| keyboard 键状态位图 | KeyCode 码域上界 512 键 × 1 bit（u16 码域） | 64 B |
| keyboard 边沿标志位图 | WasPressed/WasReleased 各 1 bit/键（2 × 512 bit，聚合期置位） | 128 B |
| keyboard 修饰键集 | u16 位集 | 2 B |
| mouse | pos 2×i32=8 B + delta 累计 2×f32=8 B + wheel 累计 i32=4 B + 按钮位集 u32=4 B + 按钮边沿位集 2×u32=8 B | 32 B |
| gamepads | 4 槽 × { connected u8=1 B + 标准按钮位集 u32（≤32 按钮）=4 B + 按钮边沿位集 u32=4 B + 6 轴 raw u16×6=12 B + 6 轴归一化 f32×6=24 B } = 45 B → 4 字节对齐 48 B | 192 B |
| touch | 10 触点 × { active u8=1 B + pos 2×f32=8 B + phase u8=1 B } = 10 B → 4 字节对齐 12 B | 120 B |
| **合计** | | **538 B ≈ 0.53 KB ≤ 1KB ✔** |

> 注：① 前帧态位图（边沿重算依据）**不入快照**，归 IN-3 双缓冲采集缓冲 internal（§9 R-2 候选面在 IN-3）；② 手柄"双值轴"= raw u16 + 归一化 f32 各 6 轴/槽，已按上表双列核算（备选单列方案见 §9 R-2）；③ 具体常量随实现定案复核，**总额必须守 ≤1KB**，超限 = 触碰 v1-frozen 冻结面，登记工单交人工仲裁（本叶不自行改布局）。

### 3.3 指针/引用约束

- 消费方禁缓存 InputSnapshot 引用超过一帧（值拷贝语义结构性杜绝，顶层 §3.3）；
- span 视图字段（TextInput.codepoints）禁跨帧持有；禁由本叶类型派生任何平台句柄别名（原生设备句柄不外泄，顶层 §3.2）。

---

## 4. 关键时序流程

**本叶无运行时时序**（纯声明叶）：

- **初始化/更新/异步/销毁**：不适用——类型随编译单元静态存在，零初始化、零帧路径、零关停动作；
- **类型演进时序（唯一流程）**：v1-evolving 类型新增字段走只增通道（API-R03）；v1-frozen 类型（KeyCode/快照布局等）翻案走 ARB-D06 人工仲裁，本叶登记不预设；事件集新增值（v1-evolving）只增不改。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 核算表复核超 1KB（实现定案时） | 不自行裁字段/改布局（v1-frozen 冻结面）→ 登记工单交人工仲裁 | 冻结前发现 = 设计期拦截，无运行时影响 |
| 枚举底层编码越界（如 KeyCode 超 u16 码域） | 冻结前落定窗口内修正（§9 R-1）；冻结后 = ARB-D06 | 编译期暴露 |
| v1-evolving 只增通道误改为改语义 | 评审合规扫描项（API-R03 违例） | 评审拦截 |

- 无运行时失败路径（零逻辑、零分配、零 IO）；降级策略不适用。

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| InputSnapshot sizeof | ≤1KB（核算表 538B 落档） | GetSnapshot 值拷贝成本载体（拷贝执行归 IN-6 路径，≤0.1µs 量级） |
| 类型面运行时开销 | 0 | 纯 POD 声明，零构造/析构/虚表 |
| 枚举宽度 | KeyCode/DeviceId ≤u16、按钮位集 ≤u32 | 冻结前定案窗口（§9 R-1） |

- **热点**：无（本叶零代码路径）；间接热点=消费方对快照位图/双值轴的读取（优化面在 IN-3/IN-6）；
- **压测指标**：不适用（无运行时行为）；合规扫描项代替：static 断言口径（快照尺寸/枚举值域）进编译期校验，`src/input/` 平台宏零出现（DEP-R03）。

---

## 7. 序列化/持久化规则

- **无自有持久化格式**：输入为瞬态数据（顶层 §7 全局口径）；Core §7 schemaId 登记表零新增；
- InputEvent 注入 union 为 DEBUG 测试设施载荷，非持久化承诺接口（internal）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常（编译期/静态） | 枚举集值域与语义核对（9 事件载荷字段名/类型与顶层 §2.3 逐项一致）；DeviceId=0 无效哨兵语义；标准手柄布局枚举完备性（对称布局基准全集） |
| 边界 | 快照 sizeof = 538B 复核（核算表逐字段 static 断言口径）；MAX_GAMEPADS=4 / MAX_TOUCHES=10 常量与快照槽位一致；键盘位图容量 = KeyCode 码域上界；修饰键集位宽覆盖全组合 |
| 异常 | Math 类型零引用扫描（无边即禁）；业务模块符号零引用（banned_edges 全集）；平台宏零出现（DEP-R03）；直接 new/delete 零出现（MEM-R01） |
| 并发 | 不适用（无函数面、无共享可变状态） |
| 冻结面审计 | v1-frozen 集零修改历史核对（快照布局/枚举集与顶层 §2.7 总表一致）；v1-evolving 只增通道无语义变更 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| IN-1-R1 | KeyCode 码域宽度：u16（512 键上界，核算表现行口径）vs u32（扩展余量） | A=u16（核算表 64B/128B 位图成立，内存紧凑）；B=u32（防码域耗尽，但位图翻倍、核算表重算 538B→~800B 级，逼近 1KB） | 快照布局（v1-frozen 冻结前落定窗口）、IN-3 位图运算、IN-2 键码查表 | 倾向 A（**冻结面相关：倾向仅在冻结前落定窗口内有效，冻结后翻案走 ARB-D06 不预设**） |
| IN-1-R2 | 手柄轴双值存储：raw u16 + 归一化 f32 双列（核算表现行）vs 单列 raw + 消费方惰性换算 | A=双列（快照自足、[Any] 读零换算、确定性回放逐位一致性强）；B=单列（省 24B/槽，但死区参数变更引发历史快照不可复算，回放一致性弱化） | IN-3 聚合、IN-2 归一化、消费方读面 | 倾向 A |
| IN-1-R3 | 快照对齐/padding 策略：显式 padding 字段锁布局 vs 编译器自然对齐 | A=显式 padding（布局跨编译器/跨版本逐字节可复现，回放与审计友好）；B=自然对齐（声明简洁，但布局随工具链漂移风险） | v1-frozen 布局冻结、IN-3 交换、跨平台一致性 | 倾向 A |
| IN-1-R4 | InputEvent union typeTag 编码：连续 u8 枚举 vs 直接复用事件 ID 低 8 位 | A=独立 u8 枚举（注入面与总线事件 ID 解耦，总线 ID 变更不波及 DEBUG 面）；B=复用事件 ID（单一事实源，但注入面被总线 ID 演进绑定） | IN-6 InjectEvent、IN-5 事件 ID 集 | 倾向 A（注入面为 DEBUG internal，解耦优先） |
| IN-1-R5 | 修饰键集承载：独立 u16 位集（现行）vs 并入 KeyCode 位图空间 | A=独立位集（语义清晰、组合查询 O(1)）；B=并入位图（省 2B，但键盘/修饰两级语义混杂，位图容量核算受扰） | IN-2 转译、IN-3 边沿、消费方查询 | 倾向 A |
