# Audio 叶子详设：AU-1 契约底座与错误码段（audio_contracts）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[audio_module_detailed_design.md](../audio_module_detailed_design.md) v1.2（R3 ⑬批次决议回填）§2 头部/§2.1~§2.5/§7 · 拆分：[split_L1.md](split_L1.md) §3 AU-1 行
> 决议归档：[MODULE-BATCH-ARB11-19](../arbitration_records/MODULE-BATCH-ARB11-19.md)（AU-ARB-1=路线①、AU-ARB-4=方案 C）
> 宪法锚点：API-R01/R03/R04 · MEM-R01（契约面零分配）· DEP-R01/R11（无边即禁）· THR-R01（标注总口径承载）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈200 行（**≤500 达标，零豁免**）
> 依赖边核对：模块级仅 Core（Handle/Result/ErrorCode 分段/string_view 契约）——global_deps v1.4 `audio: [core, asset, profiler]` 一致；**本叶 Asset/Profiler 符号零引用，层内零出边**。零缺边零冲突。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

Audio 模块全部公共类型与错误码的**层内唯一类型定义点**：AudioConfig/ClipHandle/VoiceHandle/PlayDesc/SpatialParams（含 AttenuationModel）/AudioStats/VoiceState POD 定义、v1-frozen/v1-evolving ABI 档位承载、0x000D 段错误码常量与 Result 映射、句柄代际语义登记、deviceName string_view 生命周期契约登记。**纯 POD 面，零行为、零逻辑、零分配**。

### 1.2 做什么 / 不做什么

- **做**：
  - 全部公共 POD 类型定义（API-R01 纯值语义）；PlayDesc/SpatialParams/AttenuationModel/AudioConfig 字段/AudioStats 字段 = v1-evolving（只增不改，API-R03）；生命周期/句柄/播放控制签名语义 = v1-frozen；
  - 句柄类型语义登记：ClipHandle/VoiceHandle 均为 Core Handle 弱票据 + 代际校验（Core §2.1）；Voice 表 Owner = **Audio 主控线程 [Game]**；
  - 错误码 0x000D 段常量与 Result 映射登记（0001 DeviceOpenFailed / 0002 DeviceLost / 0003 ClipNotReady / 0004 VoiceLimitReached / 0005 CommandQueueOverflow）；InvalidParam/OutOfMemory/Busy 等通用错误复用 Core 通用段 0x0001；
  - ABI 稳定性总表（详设 §2.5）承载与档位注释；
  - deviceName string_view 生命周期契约**注释性登记**：指向内部设备名缓冲，至下次 QueryAudioStats 调用前有效；事件载荷 deviceName 与 Core §2.8"本帧末有效"契约**取严者**适用（DeviceChanged 后须重新 Query）；
  - 线程标注总口径（THR-R01）与签名记法约定在本叶登记一次，供层内其余六叶引用。
- **不做**：任何行为实现（TryPush/混音/加载/线程创建**零符号**）；队列与池结构定义（归 AU-3）；事件发布/订阅编排（本叶仅定义 AudioDeviceChanged 载荷类型，发布归 AU-7）；混音算式与 [Audio] 线程符号（归 AU-5/AU-6）；MemTag 记账执行（本叶零分配面，Tag=Audio 记账落位见 split_L1 §2 模块级约定）。

### 1.3 允许依赖

- 层内：**零出边**（纯契约底座，被 AU-2~AU-7 单向消费）；
- 模块级：Core（Handle/Result/ErrorCode 分段/string_view 契约——均为既有 v1 冻结/演进公共面）。

### 1.4 禁止依赖 / 禁止调用清单

- Asset/Profiler 一切符号（纯契约底座）；
- 队列/池/镜像结构（AU-3 私有面）；混音算式与线程符号（AU-5/AU-6 私有面）；
- 任何函数行为实现（本叶零逻辑）；
- Scene/Renderer/ECS/Math/Physics/Animation/UI/Network/Navigation/Streaming/Localization/Editor 一切符号（DEP-R01 无登记边 + DEP-R11 字面条目；**SpatialParams 自足三元组，不引入 Math 类型**——无边即禁）；
- 稳态/任何路径堆分配（类型为 POD 值语义，string_view 仅视图）。

---

## 2. 对外公开 API 契约

> 本叶为**纯类型/常量定义面**（无函数行为）；AU-2~AU-7 编译期消费。契约头归属：`audio_contracts.h`（本叶维护，Audio 层内唯一类型定义点）。
> 线程标注总口径（THR-R01，本叶登记、逐 API 由各行为叶标注）：生命周期/Update/播放控制/资源生命周期/命令提交 **[Game]**；查询/统计 **[Any]**（只读 POD 值拷贝）；混音执行面 **[Audio]**（AU-ARB-1 路线①落定，internal 不外泄）。跨线程调用未标注接口需走消息队列（THR-R01）。
> 签名记法：伪签名（意图级，零实现代码）。

```
// ── 配置与统计（v1-evolving 只增）──
type AudioConfig {
  maxVoices: u32 = 64               // 并发声部硬上界（voice 池容量，启动期预分配）
  mixerQueueCapacity: u32 = 256     // Game→混音命令队列有界容量（THR-R03 禁无界）
  masterVolume: f32 = 1.0           // [0,1] 越界钳位（钳位执行归 AU-2/AU-5，本叶只登记域）
  mixBufferMs: u32 = 10             // 单混音周期缓冲时长（端到端延迟主参数）
  deviceHint: string_view = ""      // 首选输出设备标识（空 = 系统默认）；
                                    //  生命周期契约：调用方（App）持有，至 Init 返回前有效
}
type AudioStats {
  u32 activeVoices; u32 queuedCommands; u64 droppedCommands;
  u64 underrunCount; f64 mixLoadPct;
  u32 deviceId; deviceName: string_view   // 生命周期契约（v1-frozen）：指向内部设备名缓冲，
                                          //  至下次 QueryAudioStats 调用前有效；
                                          //  DeviceChanged 后须重新 Query 取最新
  f32 outputLatencyMs
}

// ── 句柄（v1-frozen 语义；Core §2.1 弱票据 + 代际校验）──
type ClipHandle    // Owner = Audio clip 表（[Game] 主控）；映射 Asset AssetHandle<AudioClip>
                   // （AudioClip 资源形态登记名 = AU-ARB-3 落定前默认表述）
type VoiceHandle   // Owner = Audio voice 表（[Game] 主控）；槽位 + 代际（编码形态归 AU-3，AU3-R2）

// ── 播放控制参数（v1-evolving 只增）──
type PlayDesc {
  volume: f32 = 1.0         // [0,1] 越界钳位
  loop: bool = false
  speed: f32 = 1.0          // 0.25~4.0 钳位（变速不变调最小近似口径，AU-ARB-6 关联）
  fadeInSec: f32 = 0.0
  spatial: SpatialParams?   // null = 2D 立体声直通
}
type SpatialParams {        // Audio 自足类型（无边即禁，零 Math 引用）
  pos: (f32, f32, f32)      // 声源位置（世界空间值语义，App 传入）
  listenerPos: (f32, f32, f32)
  listenerFwd: (f32, f32, f32)
  attenuation: AttenuationModel   // { Linear, InverseSquare }（v1-evolving）
  minDist/maxDist: f32
}                           // 输出 = 立体声声像 + 距离增益（求值归 AU-5）；
                            // 3D 深度边界（HRTF/混响）= AU-ARB-6 封口

// ── 声部状态（镜像口径：标量单原子/多字节镜像分档，实现归 AU-3）──
type VoiceState : u8 { Stopped, Playing, Fading, Invalid }   // v1-frozen

// ── 事件载荷（POD，Event ABI 冻结面零触碰——复用 Core 总线既有 ABI）──
type AudioDeviceChanged { deviceId: u32; deviceName: string_view }
                            // 载荷 deviceName 生命周期：string_view 契约（至订阅方下次
                            //  QueryAudioStats 调用前有效）与 Core §2.8 本帧末有效契约
                            //  **取严者适用**；DeviceChanged 后须重新 Query

// ── 错误码 0x000D Audio 段（v1-evolving 只增）──
const ERR_AUDIO_DEVICE_OPEN_FAILED      = 0x000D_0001  // DeviceOpenFailed（Init/重路由路径）
const ERR_AUDIO_DEVICE_LOST             = 0x000D_0002  // DeviceLost（运行中设备失效/拔出）
const ERR_AUDIO_CLIP_NOT_READY          = 0x000D_0003  // ClipNotReady（clip 未 Ready 即 Play）
const ERR_AUDIO_VOICE_LIMIT_REACHED     = 0x000D_0004  // VoiceLimitReached（maxVoices 满）
const ERR_AUDIO_COMMAND_QUEUE_OVERFLOW  = 0x000D_0005  // CommandQueueOverflow（TryPush 满载）
// InvalidParam/OutOfMemory/Busy 等通用错误复用 Core 通用段 0x0001（含 Busy=0x0001_0008）
// 段登记权威 = Core 详设 §2.2 分段表 + rules/engine_rules.yaml error_segments 节
// （批处理回填 = AU-ARB-5 文档维护工单，0x000B→0x000C→0x000D 序；本叶不自行落账）
```

- **线程约束**：本叶零行为零数据，类型本身无线程约束；VoiceHandle/ClipHandle 代际校验仅发生在 [Game] 提交点与 [Any] 查询点（Core §2.1 语义登记）。
- **ABI 稳定标记**：ClipHandle/VoiceHandle 语义、VoiceState、错误码既有五常量 = v1-frozen；AudioConfig/PlayDesc/SpatialParams/AttenuationModel/AudioStats 字段/AudioDeviceChanged 载荷/错误码段子表增补 = v1-evolving；deviceName string_view 生命周期契约 = v1-frozen。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **无自有运行时数据**（纯契约面）；仅编译期常量与类型布局；
- **所有权登记**（契约级，实体归各叶）：ClipHandle → Audio clip 表（Owner = Audio，主控 [Game]，读写执行归 AU-4）；VoiceHandle → Audio voice 表（Owner = Audio 主控 **[Game]**，AU-ARB-1 联动口径；混音态槽归 AU-3 载体、仅 [Audio] 读写）；
- **指针/引用约束（契约级登记，违者由各执行叶拦截）**：
  - deviceName（AudioStats 与事件载荷）：string_view 视图，禁跨 QueryAudioStats 调用缓存；禁跨帧持有事件载荷（Core §2.8 + 取严者口径）；
  - AudioConfig.deviceHint：调用方持有，Init 返回后不保证有效（Audio 内部按需拷贝入预分配存储，记账 Tag=Audio）；
  - SpatialParams/PlayDesc：值语义，命令载荷 POD 值拷贝入队（API-R01），无指针逃逸面；
- **MemTag v1.2**：本叶零分配面（无记账条目）；模块级约定 = Audio 一切自有分配面记账 **Tag=Audio**（AU-ARB-4 方案 C，宪法 v1.5 MemTag v1.2 枚举）。

---

## 4. 关键时序流程

本叶**零运行时时序**（纯编译期契约）。仅登记契约引用关系：

- **初始化**：无（类型在编译期就绪；AudioConfig 由 App 构造传入 AU-7 Init）；
- **更新**：无；
- **异步**：无；
- **销毁**：无；
- 层内消费关系（编译期）：AU-2 → PlayDesc/SpatialParams/VoiceHandle/错误码；AU-3 → 命令 POD 载荷类型/配置；AU-4 → ClipHandle/错误码；AU-5 → SpatialParams/Stats 字段类型；AU-6 → AudioConfig；AU-7 → AudioStats/事件载荷/错误码。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 本叶无失败路径 | 纯类型/常量定义，无运行时行为 | — |
| 错误码段登记未回填（AU-ARB-5 未闭环） | 本叶常量先行定义（值与详设 §2.4 一致）；Core §2.2 分段表与 yaml error_segments 回填为文档批处理项 | 编译不受影响；登记时点约束 = **先于 AU-2 编码**（Result 映射编译依赖常量名） |
| AudioClip 资源形态登记名未落定（AU-ARB-3 未闭环） | ClipHandle 注释按"登记名落定前默认表述"维护，不引入编译依赖 | AU-4 编码时点约束登记于其详设；本叶零影响 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 运行时开销 | **0**（零符号零行为零数据） | 纯编译期契约面 |
| 类型布局 | 全 POD、无虚函数、无堆成员（API-R01） | 命令载荷值拷贝入队的前提（AU-3/AU-2 消费） |
| 头文件编译代价 | 单一头 `audio_contracts.h`，层内七叶共享 | 类型定义单点收敛，禁重复定义（违者 = 层内 ODR 违规，合规扫描项） |

- 热点：无；复杂度：无（编译期）；
- 压测指标：无（不适用；层内压测回归引用本叶常量做对账，如错误码逐位核对）。

---

## 7. 序列化/持久化规则

- 本叶**无自有持久化产物**；Core §7 schemaId 登记表**零新增**（详设 §7 口径：Audio 无自有持久化格式）；
- AudioConfig 为运行时装配配置（EngineConfig 域），非持久化承诺接口；
- PlayDesc/SpatialParams/AudioStats/事件载荷均瞬态值语义，不落盘。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 全类型 POD 布局静态断言（is_pod/无堆成员/无虚表）；错误码常量与详设 §2.4 子表逐位对账；ABI 档位注释与详设 §2.5 总表一致性核对 |
| 边界 | AudioConfig 默认值域核对（maxVoices=64/mixerQueueCapacity=256/masterVolume=1.0/mixBufferMs=10）；speed/volume 域注释与钳位执行叶（AU-2/AU-5）一致；SpatialParams 三元组零 Math 符号（编译期符号扫描） |
| 异常 | 错误码 0x000D 与 Core 通用段 0x0001 复用边界核对（InvalidParam/OutOfMemory/Busy 不入 0x000D 子表）；VoiceState 四态枚举完备性（Stopped/Playing/Fading/Invalid） |
| 并发 | 不适用（零数据零行为）；代际语义登记与 AU-3 载体实现一致性（契约对账用例，执行归 AU-3 并发类） |
| 合规 | Asset/Profiler/业务符号零引用扫描（banned_edges + 无边即禁全集 = Scene/Renderer/ECS/Math/Physics/Animation/UI/Network/Navigation/Streaming/Localization/Editor 零引用）；v1-frozen 面签名零修改审计（对照详设 §2.5）；Event ABI 零触碰（载荷 POD、复用总线既有 ABI） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| AU1-R1 | SpatialParams 位置三元组表示 | A=(f32,f32,f32) 裸元组（无边即禁最小面，当前）；B=Audio 自足 Vec3 POD（预留点积/归一化运算，为未来空间化扩展铺垫） | AU-2 命令载荷、AU-5 空间化求值、AU-ARB-6 演进面 | 倾向 A（v1 最小面；B 仅当 AU-ARB-6 落定 B/C 档深度扩展时随 v1-evolving 演进） |
| AU1-R2 | ClipHandle 载体形态 | A=复用 Core Handle 语义的 Audio 侧别名（Core §2.1 句柄语义单点复用，当前登记）；B=Audio 自定义票据结构（独立编码，与 Core 代际表脱钩） | AU-3 代际载体、AU-4 Asset 映射 | 倾向 A（Core §2.1 语义单点；B 引入双套代际语义成本，无收益） |
| AU1-R3 | 错误码通用段/专用段边界判定表落位 | A=按详设口径维持（InvalidParam/OutOfMemory/Busy 用 Core 0x0001，域内专属失败用 0x000D，当前）；B=Audio 全量失败专用化（0x0001 复用面收缩） | AU-2/AU-4/AU-7 Result 映射、AU-ARB-5 批处理范围 | 倾向 A（分段一致性 + 批处理范围最小化） |
| AU1-R4 | ABI 档位注释承载方式 | A=头文件文档注释登记（当前）+ 详设 §2.5 为权威；B=rules/engine_rules.yaml 机读 abi_tiers 节（扫描自动化增强） | 合规扫描自动化、AU-ARB-5 同批文档维护面 | 倾向 A（详设 §2.5 已为权威单点；B 为可选增强项，随 AU-ARB-5 批处理一并提请，非阻塞） |

> 工单移交：AU1-R1~R4 由 engine-architecture-guardian 收集为叶子权衡工单（均不触碰宪法/冻结面预设结论）；AU-ARB-1/4 已决议项在本叶内化为登记口径，零新登记待仲裁单。
