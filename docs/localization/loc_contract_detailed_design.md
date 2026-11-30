# Localization 叶子详设：LC-1 契约与错误码基座（loc_contract）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[localization_module_detailed_design.md](../localization_module_detailed_design.md) v1.2（R1 通过 + R2/R2b 核销 + R3 批次决议回填）· 拆分：[split_L1.md](split_L1.md) §3 LC-1 行（权威叶子表）
> 依赖权威源核对（2026-11-29，逐处实证）：[global_deps.md](../global_deps.md) `localization: [core, asset, profiler]` 在位 / [engine_rules.yaml](../../rules/engine_rules.yaml) dag_edges `{from: Localization, to: [Core, Asset, Profiler]}` 在位 / banned_edges DEP-R11 `{from: Localization, to: [Scene, Renderer]}` 在位——**三处一致，无缺边、无冲突，本叶无需登记边回填工单**；本叶层内零出边（纯契约底座），模块级仅 Core 符号引用，**Asset/Profiler 符号零引用**。
> 决议内化（工单包⑱，归档 [MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)，2026-11-29）：**LC-ARB-1=A**（维持无边服务注入——本叶落位 LocSys 抽象接口定义，零 App/UI/Editor 静态直调边表述）· **LC-ARB-2=C**（MemTag=Localization——本叶设计为零堆分配面，不涉及记账点）· **LC-ARB-3=A** / **LC-ARB-4=①A**（LanguageChanged 载荷定义落位本叶，发布点唯一归 LC-4；本叶零事件发布原语）。
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈230 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

Localization 层内**唯一类型定义点**：模块全部对外 POD 类型（LanguageTag/LocText/LocTextView/LocArg/LocalizedRef/SwitchState）、LocConfig 字段集与入口校验规则原语、TextKey 语义判定原语、错误码 0x0012 段映射、LocSys 服务接口抽象定义（LC-1=A 方案 A 落位锚点）、LanguageChanged 事件载荷定义（v1-evolving）。零算法状态、零运行时可变存储——被 LC-2~LC-6 全叶单向消费。

### 1.2 做什么 / 不做什么

- **做**：
  - POD 类型定义（布局 v1-frozen 零改动）：LanguageTag（BCP-47 风格短标签，字节精确比较，无归一化——归一化策略 = LC-ARB-5② 登记项，本叶不裁决）、LocText/LocTextView（POD 布局零字段增改——帧序号锚定为契约面表述 + 调用侧内部捕获，不入结构）、LocArg/LocalizedRef/SwitchState；
  - LocConfig 字段集（v1-evolving 只增）与 Init 入口校验规则原语：maxResidentBytesCap=0 拒绝、回退链成环检测（链环检测失败不进入服务态）；
  - TextKey 语义判定原语：借视图语义（调用帧内有效）、空键/超长键 >256B 拒绝判定（0x0012_0004）；
  - 错误码 0x0012_xxxx 0001~0008 全段子表映射 + 三向区分口径注记（0001/0003/通用段 NotFound）；通用错误复用 Core 0x0001 段不经此表；
  - LocSys 服务接口抽象定义（仅接口形态，v1-frozen 签名即唯一实现锚点；接口对象构造归 LC-6，本叶不构造不挂载）；
  - LanguageChanged 载荷定义（oldTag/newTag/epoch，POD 值拷贝，v1-evolving；**载荷定义 ≠ 发布**）；
  - 0x0012 段登记注记：分段权威位置 = Core 详设 §2.2 错误码分段登记表 + engine_rules.yaml error_segments 节，批处理回填 = LC-ARB-6 工单（本叶不自行回填）。
- **不做**：任何状态存储与翻转（TableRecord/pending 单槽归 LC-2）、任何哈希查找/切换/格式化算法（LC-4/LC-5）、实例表/句柄表结构（LC-2）、镜像槽原语（LC-2）、事件发布（LC-4 唯一发布点）、服务接口对象构造与注入挂载（LC-6）、ICU MessageFormat 类格式化方案符号（LC-ARB-8① 扩权封口）。

### 1.3 允许依赖

- 层内：**零出边**（纯契约底座，被 LC-2~LC-6 单向消费，禁止反向）；
- 模块级：Core（Result/ErrorCode 分段/Handle 语义 MEM-R04 契约引用/FrameArena 契约引用/EventBus 载荷登记面类型）。

### 1.4 禁止依赖 / 禁止调用清单

- LC-2~LC-6 任何内部符号（被依赖方，禁止反向）；
- Scene/Renderer/ECS/Entity 一切符号（DEP-R11 宪法字面禁令 + banned_edges 机读条目；查询输出结构零实体标识字段 = 本叶结构性证明点）；
- Asset/Profiler/RAHI/Math/Physics/Animation/Audio/UI/Network/Input/Navigation/Streaming/Editor（无边即禁全集，Asset/Profiler 符号零引用显式封口）；
- 文件 IO 原语（零文件 IO）；实体标识字段任何形态；事件发布原语（载荷定义 ≠ 发布）；ICU 类格式化符号（LC-ARB-8①）；
- 稳态堆分配（类型定义 + 纯函数校验面，设计为零堆分配面）。

---

## 2. 对外公开 API 契约

> 本叶为层内消费面（被 LC-2~LC-6 编译期引用），**不对外（跨模块）暴露**——对外签名唯一定义点在模块门面（§2 v1-frozen 签名集），本叶是其类型与校验原语锚点。契约头归属：`loc_contract` 单头（POD 类型 + 错误码映射 + LocSys 接口 + LanguageChanged 载荷）。签名记法 = Core §2 伪签名约定，零实现代码。

```
// ── POD 值类型（v1-frozen 布局；零实体标识字段的结构证明点）──
type LanguageTag { char code[16] }              // BCP-47 风格短标签；字节精确比较无归一化
                                                //  （归一化 = LC-ARB-5② 登记项，本叶不裁决）
type TextKey = string_view                      // 值语义借视图（API-R01）；调用帧内有效；
                                                //  空键/超长键（>256B）→ 0x0012_0004
type LocText { string_view text }               // 输出驻留调用方 FrameArena（MEM-R02 帧末失效）
type LocTextView { string_view text; u32 epoch }// 零拷贝视图票据（epoch = 发出时活动代际）；
                                                //  有效期锚定 issuing 时刻帧序号——契约面表述
                                                //  落位模块详设 §2.3 契约②，帧序号由调用侧内部
                                                //  捕获，不入本 POD 结构（v1-frozen 零字段增改）
type LocArg { kind: { I64, F64, Str }; value 联合 }   // Str 为调用帧内 string_view
type LocalizedRef { Guid guid; bool isVariant } // 资源变体映射查询输出（值语义）
type SwitchState { phase: { Idle, Pending }; LanguageTag pendingTag }   // v1-frozen

// ── LocConfig（字段 v1-evolving 只增）──
type LocConfig { LanguageTag defaultLanguage; u32 maxResidentBytesCap;
                 u32 maxRegisteredTables; span<const FallbackRule> fallbackRules }

// ── 校验规则原语（纯函数，零共享状态）──
fn ValidateConfig(LocConfig) -> ErrorCode       // [Game]；Init 装配段调用（LC-6）：
                                                //  cap=0 / maxRegisteredTables=0 / 回退链成环
                                                //  （链环检测）→ 具名失败 Err；不进入服务态
fn ValidateKey(TextKey) -> ErrorCode            // [Any]；纯判定零共享状态：空键/超长键 >256B
                                                //  → 0x0012_0004 InvalidKey；合法 → 0（零开销内联面）

// ── 错误码 0x0012 段映射（v1-frozen 全段子表；撞号收口规则登记）──
const ErrCode 0x0012_0001 TextNotFound          // 回退链穷尽未命中——合法领域结果非告警级
const ErrCode 0x0012_0002 TableNotReady
const ErrCode 0x0012_0003 LanguageNotAvailable
const ErrCode 0x0012_0004 InvalidKey
const ErrCode 0x0012_0005 AlreadyFinished       // 幂等回执，不告警
const ErrCode 0x0012_0006 CapacityExceeded
const ErrCode 0x0012_0007 TableFormatInvalid    // 格式契约违约（区别通用段 CorruptData 字节损坏）
const ErrCode 0x0012_0008 TableSlotExhausted
// 撞号收口规则（登记）：0x0012 顺延衔接 0x0011 Navigation 之后；0x000B~0x0012 八者同批回填
//  （LC-ARB-6，序 = 0x000B→…→0x0012，0x0012 序尾追加不破坏已登记顺序）；若与后续模块申请
//  撞号，按登记序在先者优先收口（AU-ARB-3 先例口径，引用已核对放行状态）——登记权威位置 =
//  Core §2.2 分段登记表 + engine_rules.yaml error_segments 节，本叶只持映射注记不回填

// ── LocSys 服务接口抽象定义（LC-ARB-1=A 落位锚点；仅接口形态，v1-frozen 签名即唯一实现锚点）──
interface LocSys {                              // 服务注入承接（G-ARB-20261128-1 推荐方案 B 承载
                                                //  形态；LC-1=A 已决议，App/UI/装配层持抽象接口
                                                //  指针调用，零静态直调边）
  // 表生命周期组：LoadTable/ReleaseTable（模块详设 §2.2 v1-frozen 签名锚定）
  // 切换组：SetLanguage/GetLanguage/GetSwitchState/CancelPendingSwitch（§2.3 v1-frozen）
  // 检索消费组：GetText/GetTextView/IsViewCurrent/GetTextFormat/QueryLocalizedGuid（§2.4 v1-frozen）
  // （接口方法集 = 模块详设 §2 v1-frozen 签名全集合的抽象映射；零新增方法，零静态依赖边）

// ── LanguageChanged 事件载荷（v1-evolving 只增；POD 值拷贝）──
type LanguageChanged { LanguageTag oldTag; LanguageTag newTag; u32 epoch }
                                                // 发布点唯一归 LC-4（提交点，Core 总线单向发布，
                                                //  Event ABI 冻结面零触碰）；本叶零发布原语
```

- **线程约束**（THR-R01 逐 API）：ValidateConfig = [Game]（Init 装配段调用点）；ValidateKey = [Any]（纯函数零共享状态，无写面）；POD 类型与常量面为编译期定义，零运行时线程语义。本叶无镜像槽、无原子槽、无任何并发结构（全部归 LC-2）。
- **ABI 稳定标记**：LanguageTag/TextKey 语义/LocText/LocTextView/LocArg/LocalizedRef/SwitchState POD 布局、0x0012 段编号（0001~0008 全段）、LocSys 接口方法集（v1-frozen 签名锚定）= **v1-frozen**；LocConfig 字段、FallbackRule 模型参数面、LanguageChanged 载荷 = **v1-evolving（只增不改，API-R03）**；校验原语内部实现（链环检测算法）= internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **零运行时状态**：本叶无自有存储、无原子槽、无句柄表、无镜像槽——全部状态结构归 LC-2；本叶仅类型定义与纯函数；
- **所有权**：POD 类型为值语义（API-R01），无所有权面；LocSys 接口对象的所有权归装配系统（LC-6 构造交付，本叶仅定义形态）；
- **生命周期**：类型定义生命周期 = 编译期；无实例生命周期；
- **指针/引用约束**：TextKey/LocArg.Str 为借视图（调用帧内有效，API-R01）；LocText.text 驻留调用方 FrameArena（MEM-R02 帧末失效）；LocTextView 契约面仅含 text+epoch（帧序号不入结构）；**全部查询输出结构零实体标识字段**（DEP-R11 结构性证明点）；禁持 Asset Record 内部指针/cpuBlob 指针（Asset §3.1 禁持条款适用）；
- **内存**：零堆分配面（类型定义 + 纯函数；ValidateConfig 链环检测若需临时结构走调用方 FrameArena，MEM-R02）；MemTag 记账：本叶无分配点（split_L1 §2 MemTag 落位段口径：LC-1/LC-3 设计为零堆分配面）。

---

## 4. 关键时序流程

本叶无运行时时序主链（零状态叶），仅两条被调用路径：

- **初始化（被 LC-6 Init 编排）**：LC-6 → ValidateConfig(LocConfig)（[Game]，链环检测失败 → 具名 Err，App 裁量退出或降级运行，模块不自裁——Input §5 口径同构）→ 校验通过后 LC-6 构造 LocSys 接口对象（本叶仅提供接口锚点）；
- **校验路径（被 LC-5 查询入口调用）**：GetText/GetTextView 入口 → ValidateKey（[Any] 纯判定）→ 非法键短路返回 0x0012_0004（零哈希开销）；
- **销毁**：无（零状态，随模块关停无排空项）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| ValidateConfig 具名失败（cap=0 / 槽位上限=0 / 回退链成环） | Err 上抛（LC-6 Init 不进入服务态）；不静默（API-R04 经 Log） | 模块不自裁，App 裁量退出或降级运行 |
| ValidateKey 非法键 | 0x0012_0004 具名码 | 查询入口短路，零下游开销 |
| 错误码撞号（未来模块申请 0x0012 段冲突） | 按登记序在先者优先收口（AU-ARB-3 先例口径，本叶已在 §2 登记） | 无运行时影响（登记期收口） |
| 校验原语误用（非装配段调用 ValidateConfig） | 幂等纯函数，无状态可破坏 | 无 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| ValidateKey | O(1)（长度判定），零分配 | 查询入口内联面 |
| ValidateConfig | O(链长 × 平均链深)（回退链环检测），Init 期一次性 | 装配期执行，不计入帧预算 |
| POD 类型 | 零开销值语义（LanguageTag 16B 固定长） | — |
| 堆分配 | 0（全叶） | MEM-R05 |

- **热点**：ValidateKey（查询入口高频短路判定）；
- **压测指标**：万键表查询链路 ValidateKey 开销并入 LC-5 GetTextView ≤200ns 总预算回归（不单列）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（纯类型定义与纯函数面）；
- 关联注记：LocTableData 资源形态 + .kloc 子格式登记归 Asset 侧批处理工单（LC-ARB-7，非本层产物，本叶不预设编号不回填 Asset 登记表）；本叶零文件 IO。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 全 POD 类型布局静态断言（v1-frozen 面回归基线）；ValidateConfig 合法配置全通过；ValidateKey 合法键全通过；0x0012 段 0001~0008 映射值对账（与 Core §2.2 登记表批处理结果一致——LC-ARB-6 落账后回归）；LocSys 接口方法集与模块详设 §2 v1-frozen 签名集逐一对账 |
| 边界 | 255B/256B/257B 键长钳位边界（0004 仅 >256B 拒绝）；LanguageTag 满长 16B 标签；回退链自环（A→A）/双环（A→B→A）/深层链（≤上限）检测；cap/maxRegisteredTables=0 与 =1 边界 |
| 异常 | cap=0 拒绝；回退链成环拒绝；空键拒绝；LocConfig 未知名段（evolving 通道只增回归——新增字段旧配置兼容） |
| 并发 | ValidateKey 多线程并发调用无共享状态（TSAN 干净——纯函数验证） |
| 合规 | **零实体标识字段扫描**（全部 POD 输出结构无 entity/id 引用字段——DEP-R11 结构证明点）；零 Scene/Renderer/ECS 符号；零 Asset/Profiler 符号（无边即禁全集扫描）；零文件 IO 符号；零事件发布原语（载荷类型定义 ≠ 发布点）；零堆分配探针（全叶 0 分配） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| LC1-R-1 | LocSys 接口形态：抽象接口面（虚接口形态，v1-frozen 签名映射）vs C 风格函数指针表（struct of fn-ptr） | A=抽象接口面（与服务注入通道语义对齐，G-ARB-20261128-1 推荐方案 B 承载形态；实现锚点唯一）；B=函数指针表（零虚开销，但类型安全弱、v1-frozen 签名锚定面漂移风险） | LC-6 挂载、LC-1=A 承载形态、消费方调用面 | 倾向 A |
| LC1-R-2 | 回退链环检测算法：逐链路径追踪（DFS per chain）vs 全局拓扑归并（合并全部链后统一判环） | A=逐链 DFS（链数 ≤maxRegisteredTables 上限 32、链深有限，Init 期一次性，实现最小）；B=全局归并（理论更优，但装配复杂度不值得） | LC-6 Init、ValidateConfig | 倾向 A |
| LC1-R-3 | LocArg.Str 分支字符集契约：显式注明 UTF-8 假定（与表内编码一致，模块详设 §7）vs 透传字节不假定 | A=显式 UTF-8 假定注记（与表内 UTF-8 单一编码对齐，验证 golden 可构造）；B=透传不假定（格式化输出可能编码混搭） | LC-5 GetTextFormat、文档口径 | 倾向 A（注记级落位，非运行时校验面） |

**既有工单分流状态对照（guardian 三清单终态口径，PF-ARB-lessons 教训②延伸案例——本叶不改判、仅对照登记）**：LC-ARB-1/2/3/4 = 已决议结项（2026-11-29，归档 MODULE-BATCH-ARB11-19.md；LC-4② 查询线程放宽子项除外——落位叶 LC-5 登记评估）；LC-ARB-5 = 放行（登记类）②子项（键归一化）在本叶消费面呈现，登记不裁决；LC-ARB-6 = 文档维护批处理项（0x0012 段回填承接方）；LC-ARB-7 = 文档维护批处理项（Asset 侧）；LC-ARB-8 = 扩权出口登记（①④⑤⑥ 封口在本叶禁止清单）；LC-ARB-9 = 人工确认待办（随 LC-1=A 承载形态）。
