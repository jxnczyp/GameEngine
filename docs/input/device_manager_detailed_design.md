# Input 叶子详设：IN-4 设备管理器（device_manager）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈200 行（**≤500 达标，零豁免**）
> 上位文档：[input_module_detailed_design.md](../input_module_detailed_design.md) v1.2 §2.4/§4.3/§5/§8 · 拆分：[split_L1.md](split_L1.md) §3 IN-4 行 + §4 接缝 S-1/S-3/S-4
> 宪法锚点：DEP-R01/R02 · MEM-R01/R05 · THR-R01 · §3.2/§3.3 结构性禁令（顶层）
> 决议内化：**IN-ARB-3 = 方案 C（MemTag=Input）——设备表存储归本叶、分配动作归 IN-6（S-1 单点，Tag=Input），本叶零分配调用**；**IN-ARB-9 = 方案 A——设备事件走最小离散集（DeviceConnected/DeviceDisconnected），经 IN-5 通道发布**；**IN-ARB-6（捕获仲裁归属）评审中口径不落定——本叶零捕获仲裁概念**；IN-ARB-7（输出型功能）评审中维持不做——本叶零震动/LED/触发面，禁止自行实现
> **⏳ IN-ARB-10 时点约束（头部显式登记）：本叶依赖 Core 平台原语热插拔通知通道——Core 输入采集原语增补回填完成前，本叶依赖该通道的编码面维持既有口径、不启动编码；通道只做接口面引用登记，不预设原语签名（S-5；原生热插拔通知的转译归 IN-2，本叶只收抽象级设备事件）**

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

设备表与槽位态的**唯一管理者**：手柄 4 槽 / 触控 10 触点登记、热插拔槽位处置（登记/清零）、边沿强制释放（防卡键/幽灵按住）、EnumDevices 枚举出口。

### 1.2 做什么 / 不做什么

- **做**：
  - DeviceId 槽位分配与回收（槽位型，无代际；断开 = 事件 + 槽位清零，顶层 §2.4）；
  - DeviceConnected/Disconnected 处置链（槽位登记/清零 + 经 S-3 边沿强制释放 + 触发 IN-5 设备事件发布请求，顶层 §4.3）；
  - DeviceInfo 填充（EnumDevices，connected 字段语义——本模块无独立 IsConnected API，设备有效性判定 = connected 字段或 DeviceDisconnected 事件，顶层 §3.3 R2 修正口径）；
  - 断开设备槽位状态清零；
  - DeviceId 校验（0=无效哨兵）。
- **不做**：
  - 设备事件的转译（IN-2；本叶只收抽象级设备事件，S-4 单向）；
  - 设备事件的总线发布（IN-5；本叶只发发布请求，**禁止直接 Publish**，避免发布点分叉）；
  - 双缓冲结构管理（IN-3；经 S-3 写入面执行清零/强制释放）；
  - 能力查询降级（IN-6 Init 矩阵）；
  - 捕获仲裁/动作映射/手势/输出型功能（IN-ARB-2/6/7/8 评审中，零预留）；
  - 原生设备句柄/平台对象持有或外泄（顶层 §3.2：公共面只见 DeviceId 与抽象枚举）。

### 1.3 允许依赖

- 层内：IN-1（DeviceId/DeviceClass/DeviceInfo）；IN-3（槽位态/边沿强制释放写入面，单向，S-3）；IN-5（设备事件发布请求面，单向）；
- 模块级：Core（平台原语热插拔通知通道——**受 IN-ARB-10 时点约束，见头部**；Core 总线事件仅经 IN-5 通道，本叶不直接 Publish）。

### 1.4 禁止依赖 / 禁止调用清单

- IN-2 转译映射表（本叶不吸收平台差异；S-4 禁反向调用）；
- IN-3 快照**读取面**（枚举出口走 DeviceInfo 填充，不暴露缓冲）；
- 直接 Publish Core 总线（发布统一走 IN-5）；
- **原生设备句柄/平台对象外泄**（顶层 §3.2 GetNativeHandle 授权语义同构禁令）；
- 堆分配（设备表存储由 IN-6 预分配 S-1；MEM-R01/R05）；
- 一切业务模块符号 / Math 符号（无边即禁）；平台宏（DEP-R03）；自建线程/阻塞等待（THR-R06/R08）。

---

## 2. 对外公开 API 契约

> 本叶为**模块内消费面**（被 IN-6/IN-2(S-4) 调用），不对外（跨模块）暴露——跨模块设备枚举出口经 IN-6 公共 API 汇聚。契约头归属：`input_device_manager.h`（本叶）。

```
// ── 表绑定（Init 期，S-1：存储归 IN-6 Tag=Input 预分配，本叶持所有权视图）──
fn BindDeviceTable(TableView) -> void           // [Game]；Init 期移交设备表存储视图（4 手柄槽 + 触点容量）；
                                                //  重复绑定 = 工程错误断言

// ── 热插拔处置链（[Game]；输入 = IN-2 S-4 转译后的抽象设备事件）──
fn HandleDeviceConnected(deviceClass, name) -> DeviceId
                                                // [Game]；槽位分配（手柄=4 槽；键盘/鼠标=常驻单实例登记）；
                                                //  槽满 → 无效 DeviceId + 槽满计数（§5）；成功 → 槽位登记 +
                                                //  触发 IN-5 发布请求 DeviceConnected
fn HandleDeviceDisconnected(deviceId) -> void   // [Game]；断开处置链（次序见 §4/§9 R-2）：槽位状态清零 +
                                                //  经 S-3 ForceReleaseEdges(指定设备) 边沿强制释放 +
                                                //  触发 IN-5 发布请求 DeviceDisconnected；
                                                //  deviceId 无效 → 忽略 + DEBUG 计数（不失败）

// ── 枚举与校验（[Any]；IN-6 公共 API EnumDevices 的底座）──
fn EnumDevicesFill(out: span<DeviceInfo>) -> u32
                                                // [Any]；填充式返回登记设备数（span 容量不足截断，返回值=实际总数）；
                                                //  DeviceInfo.connected 如实反映槽位态（断开槽位语义，顶层 §8 边界项）
fn ValidateDeviceId(deviceId) -> bool           // [Any]；0=无效；越界槽位=无效（O(1)）
fn QuerySlotCount(deviceClass) -> u32           // [Any]；统计读面（IN-6 Stats.deviceCount 底座）
```

- **错误码**：本叶无独立错误码返回面（槽满/无效 ID 走"无效值 + 计数"容错口径；错误码 0x000C 段出口统一在 IN-6）；
- **线程约束**：热插拔处置 [Game]（Pump/订阅回调语境，经 IN-6 编排）；枚举/校验/统计 [Any]（只读 POD 值填充，无共享可变状态——填充目标为调用方 span，非共享缓冲）；
- **ABI 稳定标记**：本叶全部签名 = internal（模块内接缝面）；DeviceId 槽位型无代际语义 = v1-frozen（顶层 §2.4）；DeviceClass/DeviceInfo = 沿 IN-1 档位（v1-frozen / v1-evolving）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
DeviceTable {
  gamepadSlots: 4 × { occupied: bool, deviceId, DeviceInfo }
  touchCapacity: 触点槽容量参考（触点态本体在 IN-3 快照槽位，本叶只管设备级登记）
  keyboard/mouse: 常驻单实例登记行
}   // 存储所有权归本叶（逻辑视图）；分配动作归 IN-6（S-1 单点，Tag=Input，GeneralHeap，MemTag v1.2）
```

- **所有权**：设备表存储归本叶；内存记账 Tag=Input（IN-ARB-3 方案 C）；槽位态数据的快照面归 IN-3（S-3 写入面分工：本叶管设备级槽位语义，IN-3 管缓冲态）；
- **生命周期**：BindDeviceTable（Init）→ 稳态登记/回收轮转 → Shutdown（存储释放归 IN-6；槽位态随缓冲释放）；
- **指针/引用约束**：① DeviceInfo.name 为**固定长度内联存储**（零堆分配；候选见 §9 R-4）；② 禁外泄槽位内部指针（出口仅 DeviceInfo 值填充 / DeviceId 值语义）；③ 断开设备 DeviceId 禁继续当有效输入源消费——校验责任在消费方（connected 字段或 DeviceDisconnected 事件，顶层 §3.3；本叶无独立 IsConnected API）；④ 原生设备句柄禁入本叶数据面（转译归 IN-2，抽象边界落点）。

---

## 4. 关键时序流程

- **初始化（被 IN-6 编排，[Game]）**：BindDeviceTable(IN-6 预分配移交) → 键鼠常驻单实例预登记（平台能力查询结果由 IN-6 传入决定登记与否）→ 就绪；
- **热插拔处置时序（[Game]，帧尾 Pump 统一消费，不中断主循环——顶层 §4.3）**：
  `OS 异步通知 → Core 平台原语内部缓冲（⏳ 监视线程归属口径随 IN-ARB-10 Core 侧确认，本叶不单方面定性）→ IN-2 TranslateDeviceHotplug（S-4）→ 本叶处置链`：
  - 连接：HandleDeviceConnected → 槽位分配 → IN-5 发布请求 DeviceConnected；
  - 断开：HandleDeviceDisconnected → 槽位状态清零（含 IN-3 侧边沿强制释放，S-3）→ IN-5 发布请求 DeviceDisconnected（次序候选见 §9 R-2：倾向先清后发布，消费方收到事件时态已一致）；
- **每帧（AggregateFrame 语境）**：本叶无每帧动作（手柄轮询由 IN-6 经 Core 原语驱动、结果经 IN-2/写入面落 IN-3；本叶仅在设备级事件发生时介入）；
- **销毁（Shutdown，被 IN-6 编排）**：无自有资源释放（存储归 IN-6）；处置链随停泵自然终止。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 手柄槽满（>4 并发连接） | HandleDeviceConnected 返回无效 DeviceId + 槽满 DEBUG/Warn 计数 | 不崩溃；不挤占既有槽位（候选策略见 §9 R-1） |
| 断开未知/无效 DeviceId | 忽略 + DEBUG 计数 | 不失败（重复断开幂等） |
| 断开时有按住态未释放 | 处置链内边沿强制释放（S-3）——防幽灵按住态（顶层 §5 设备断开行） | 无幽灵按住 |
| 触控设备离场 | 同断开链（触点槽清零经 S-3） | 桌面平台恒空、无路径 |
| 键鼠常驻实例重复登记 | 幂等（登记去重，单实例语义） | 不失败 |
| 设备名超长 | 固定长度内联截断（零分配底线） | 不崩溃 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 槽位分配/回收 | O(槽数)=O(4) 线性扫描，<1µs | 槽位分配策略候选见 §9 R-1 |
| EnumDevicesFill | O(登记设备数)，填充式零分配 | span 容量不足截断语义 |
| ValidateDeviceId | O(1) | [Any] 消费方高频校验 |
| 常驻内存 | 设备表 ≤ 数百字节——计入 IN-6 ≤1MB 总预算 | Tag=Input（S-1） |
| 堆分配 | 0（全路径） | MEM-R01/R05 |

- **热点**：无每帧热路径（事件驱动叶）；EnumDevicesFill 为编辑器设备面板刷新路径，低频；
- **压测指标**：设备反复插拔压测（连接/断开 1000 轮）槽位不泄漏、终态一致；断开时按住态强制释放全覆盖（无幽灵按住断言）。

---

## 7. 序列化/持久化规则

- 无自有持久化格式（设备表为瞬态内存结构，热插拔态不落盘；零 schemaId 登记）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 手柄连接 → 槽位登记 + DeviceConnected 发布请求；断开 → 清零 + 强制释放 + DeviceDisconnected 发布请求（次序正确）；EnumDevicesFill connected 字段语义（断开槽位如实反映）；键鼠常驻单实例登记 |
| 边界 | 4 手柄槽满登记（第 5 连接拒绝 + 无效 DeviceId）；10 触点满；DeviceId=0 无效值全 API 安全；重复连接/重复断开幂等；设备名超长截断；span 容量不足截断返回值=实际总数 |
| 异常 | 断开时按住态 → 边沿强制释放（无幽灵按住态，S-3 联测）；无效 DeviceId 断开忽略计数；槽满不挤占既有槽位；直接 Publish 禁令（发布仅经 IN-5 通道，合规扫描项） |
| 并发 | 处置链全 [Game] 单线程面（无并发竞争面）；与 IN-3/IN-5 联测：清零→强制释放→发布次序在事件派发语义下消费方视图一致 |
| 确定性回放 | 固定插拔序列 → 槽位登记态与设备事件序列逐位一致 |
| 合规 | 原生设备句柄零外泄（§3.2 扫描）；零堆分配探针；零业务/Math 符号引用；平台宏零出现（DEP-R03） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| IN-4-R1 | 手柄槽位分配策略：线性首空闲槽（现行）vs 最近释放槽优先（复用友好） | A=线性首空闲（确定性最强，回放/排查友好）；B=最近释放优先（设备复用 deviceId 稳定，但需回收序记录） | 槽位语义（v1-frozen 槽位型无代际框架内）、回放一致性 | 倾向 A |
| IN-4-R2 | 断开处置次序：先清槽+强制释放、后触发发布（现行）vs 先发布、后清理 | A=先清后发布（消费方收到 DeviceDisconnected 时快照/槽位态已一致，无竞态窗口）；B=先发布（事件即时性强，但派发在次帧 S0，实际无收益且制造窗口） | S-3/S-4 时序、消费方一致性、§4 处置链 | 倾向 A |
| IN-4-R3 | DeviceId 复用策略：断开后槽位立即复用（现行槽位型语义）vs 回收冷却期（N 帧内不复用） | A=立即复用（顶层 §2.4 槽位型无代际语义的最直执行）；B=冷却期（缓解消费方误持旧 DeviceId 风险，但引入额外态与帧计数器） | DeviceId v1-frozen 语义框架内、消费方误用面 | 倾向 A（误持防护责任已在消费方校验口径登记，顶层 §3.3） |
| IN-4-R4 | DeviceInfo.name 存储：固定长度内联（现行）vs 设备名外部字符串表 | A=内联（零分配、零间接；代价=DeviceInfo 尺寸固定上限）；B=外部表（省表内存，但引入字符串生命周期与 [Any] 读面分配风险） | 设备表常驻内存、EnumDevicesFill 零分配、MEM-R05 | 倾向 A |
| IN-4-R5 | 键盘/鼠标登记形态：常驻单实例预登记（现行）vs 与手柄同构动态槽位 | A=常驻预登记（平台能力查询驱动，EnumDevices 语义稳定）；B=同构动态（结构统一，但键鼠热插拔真实语义稀有、徒增槽位管理面） | Init 登记、EnumDevicesFill、降级矩阵（IN-6） | 倾向 A |
