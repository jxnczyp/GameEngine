# Audio 模块详细设计

> 文档版本：v1.2（2026-11-28，⑪~⑲批次决议回填）　评审状态：**R1 通过 · R2 修订完成 · ⑪~⑲批次决议回填完成**（R1 评审方 engine-architecture-guardian；决议归档：[MODULE-BATCH-ARB11-19](arbitration_records/MODULE-BATCH-ARB11-19.md)）
> 模块定性：**L2 顶层复合模块**（受人工执行令跳过 outline 阶段直接产出顶层详设；后续经 module-splitter 拆分 ≤500 行叶子，叶子走标准闸门）
> 上位文档：[01 模块DAG](01_modules_dag.md) §2/§3.1/§3.2/§5/§5.1/§6 · [03 宪法](03_constitution.md)（DEP-R01/R02/R11、API-R01/R04/R05/R06、MEM-R01/R02/R05、ASSET-R01/R02/R03/R06、THR-R01/R03/R06/R08/R09）· [04 运行时模型](04_memory_thread_gpu.md) §2 · [06 性能红线](06_performance_redlines.md)
> 公共类型引用：Handle/Result/ErrorCode 分段/MemTag/SPSC·MPSC 有界队列/EventBus（EventId/Event/SubToken）/CPU Profile Zone/FrameTime（[Core](core_module_detailed_design.md)）；Guid/AssetHandle/LoadFlags/LoadState/Retain/SetPinned（[Asset](asset_module_detailed_design.md)）。
> 职责口径（01 §2 一句话）：**音频资源播放与混音输出（不反向依赖 scene/renderer，见 §5 规则 2）**。
> 历史口径留档：01 §2 注（2026-11-28）——旧"M7 前占位"口径已废止，Audio 为 L2 正式领域模块，本设计按正式模块产出。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **待评审** | 2026-11-28 生成（人工执行令跳过 outline 直接出顶层详设，同批次先例 = Animation/Input），提交 engine-architecture-guardian 评审；§9 工单 AU-ARB-1~10 随评审提取 |
| R2 | **修订完成**（R1 结论 = 通过） | 2026-11-28 核销 guardian R1 意见 8 项：P2-1 命令入队时点与失败语义收口为单一口径（Play/Stop 调用点即时 TryPush，Update② 改为状态刷新与命令确认消费，不做批量入队暂存；满载失败语义按命令类别收口，droppedCommands 归 Stats 单一真值源）；P2-2 AudioStats.deviceName 补 string_view 生命周期契约；P2-3 GetVoiceState/QueryAudioStats [Any] 补状态镜像原子发布可见性口径；P2-4 Init 失败语义对齐 Input §5（Err = 状态上报，模块不自裁；Null 后端全量 API 可用）；P2-5 AU-ARB-1/4 补编码时点约束（对齐 IN-ARB-5）；建-1 回写通道 MPSC 选型理由登记；建-2 §4.2 零额外延迟口径改写；建-3 §8 合规行补无边即禁显式全集列举。AU-ARB-1/4 维持 waiting-arbitration 口径（guardian 预判倾向性表述保留为"预判"，不构成裁决）；模块边界与 DAG 边集零改动 |
| R3 | **⑪~⑲批次决议回填** | 2026-11-28 module-designer 执行工单包 ⑪~⑲ 决议回填（决议归档 = MODULE-BATCH-ARB11-19；宪法 v1.5 由并行任务落地——MemTag v1.2 九新 Tag、THR-R06 allowed_dirs 三增补）：**AU-ARB-1 = 路线①**（Audio 自建专用混音线程落定——线程标注 **[Audio]**，创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/audio/`，关停序归模块 lifecycle §4.4）；**AU-ARB-4 = 方案 C**（MemTag=Audio，MemTag v1.2 枚举递增落定）；正文 §1.1/§2/§3.1/§3.2/§4.1/§4.2/§4.4/§6/§9 记账与线程口径同步修订；其余工单口径零改动 |

---

## 1. 模块定位与边界

### 1.1 单一职责

音频**资源播放与混音输出**：消费 Asset 音频资源（AudioClip，形态登记 = AU-ARB-3），管理并发播放声部（Voice）、执行音量/速率/循环/淡入淡出与空间化增益求值、按输出设备回调驱动的混音周期执行**多声部求和混音**，输出至平台音频设备。Audio 是"**音频资源 + 播放命令 → 设备音频流**"的混音器：Game 主循环只提交命令（非阻塞），实时混音由**专用混音线程 [Audio]**按设备回调驱动（与帧循环解耦，同 Physics 固定步进与主循环解耦的同构口径；**线程归属已落定 = AU-ARB-1 路线①，§4.2**）。

**与主循环的驱动关系（硬约束 4 落点，权威口径）**：
- **命令提交端（Game 线程）**：App 主循环每帧调用 `Audio::Update(FrameTime)`——消费混音侧回写（状态镜像/设备事件）并做**状态刷新与命令确认消费**；Play/Stop/Set* 命令在**各自 API 调用点即时 TryPush 入队（O(1)）**，队列满即拒绝（§5），Update 不做批量入队暂存（单一口径，§2.1/§2.3/§3.1）；
- **混音输出端（设备回调驱动，[Audio] 专用线程执行）**：混音执行由平台音频设备回调（请求下一缓冲块）驱动，**不受帧率/卡顿影响**——Game 线程掉帧不产生音频断流（混音周期内命令队列数据可用即可），此为音频领域与渲染/逻辑的根本差异，也是专用混音线程（AU-ARB-1 路线①已落定）的核心依据。

### 1.2 明确不做什么（边界裁剪）

- **不反向依赖 scene/renderer**（DEP-R11 字面条目；01 §3.1 无 `Audio→Scene/Renderer` 边 = DEP-R01 违规）：Audio 不感知实体、世界、相机、渲染数据面；空间化所需的监听者/声源位置由 **App 以值语义参数传入**（自足类型，§2.3，不引入 Math 类型——无边即禁，Input §1.3 同口径）；
- **不注册任何 ECS 组件、不消费 ECS**（`Audio→ECS` 无登记边；区别于 Animation 双消费口径）：音源/播放器状态归上层 App 自持（值语义），Audio 只见显式命令与句柄（归属权衡 = AU-ARB-10）；
- **不做音频资源格式定义与解码归属决策**（AudioClip/.kaudio 格式、导入器、迁移器归 Asset，本模块只消费 Ready 后的 PCM 数据；Asset §2.2/§7 现未登记音频资源形态，登记工单 = AU-ARB-3，**不自行落账**）；
- **不做音频中间件集成决策**（Wwise/FMOD 等第三方中间件引入 = DEP-R08/ARB-D01 面，超出"播放与混音输出"职责，本设计不预设、不评审）；
- **不做 DSP 特效编辑器/可视化音频编辑**（编辑器侧任何音频 UI 归 Editor；且 Editor 无 Audio 直连边，§1.3）；
- **不做高级 DSP 效果链**（混响/均衡/压缩器/滤波链 = 职责扩权项，登记 = AU-ARB-6 关联；v1 仅提供逐声部音量/速率增益与空间化衰减求值）；
- **不做音频录制/捕获输入**（麦克风采集超出"混音输出"口径；确需扩展须职责修订仲裁，此处登记防自行实现）;
- **不做流式音乐播放调度**（长音频流式解码编排归 Streaming/Asset 面，01 §5.1 规则 4 同族边界精神；v1 全量驻留 Pinned 模型，超长音频的流式策略 = AU-ARB-7 关联权衡）；
- **不触碰 Core Event ABI 冻结面**（仅作为发布方使用总线既有 ABI，§2.5）；
- **不触碰存量 v1-frozen 面**（MemTag 既有枚举、Event ABI、THR-R02 v2、RenderView/Camera、GPU-R06 等；必需触碰处全部登记 §9 工单，不自行裁决）。

### 1.3 依赖上下（对照 DAG）

- **本模块依赖**（DAG 权威边，禁止增删，01 §3.1）：**Core、Asset**（`Audio → [Core, Asset]`）；另有**显式允许观测边** `Audio → Profiler`（低侵入打点，业务→Profiler 12 条边之一，01 §3.1 已登记，global_deps.md `audio: [core, asset, profiler]` 口径一致——无需登记回填工单，区别于 Input→Profiler 先例）；
- **允许依赖本模块**：**App**（`App→Audio` 已在 DAG 边清单，01 §3.1 App 行）；**Editor 无 Audio 直连边**（01 §3.1 Editor 行无 Audio——已核实，Editor 不得 include Audio 头文件，编辑器音频预览 v1 不做；若未来需要，须新增边走仲裁或经 App 服务注入接口头归属决策，登记 = AU-ARB-10 范围说明）；
- **禁止的跨模块调用**：Audio 调用 Scene/Renderer/ECS/Math/Physics/Animation/UI/Network/Navigation/Streaming/Localization/Editor（均无登记边，DEP-R01 未登记即违规；DEP-R11 对 Scene/Renderer 禁边为宪法字面条目）；Core/Asset/Profiler 不得感知 Audio（下层禁反向，DEP-R02）；
- **消费通道**：App 经直接调用公共 API（有边即可 include）与事件总线订阅（API-R05 通道 ②）；无 ECS 数据拉取通道（无 ECS 边）；
- **装配路径**：启动期静态装配（App 装配序显式 Init；与 Input §1.3 同口径），生命周期与主循环全程绑定。

---

## 2. 对外 API 契约

> 线程标注总口径（THR-R01，逐签名标注）：模块生命周期/Update/播放控制/资源生命周期/命令提交 **[Game]**；查询/统计 **[Any]**（只读 POD 值拷贝）；事件订阅回调经 Core 总线同步点派发（回调天然 [Game]）。混音执行面不对外暴露（internal 线程面，**已落定 = AU-ARB-1 路线①：Audio 自建专用混音线程 [Audio]**，创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/audio/`）。跨线程调用未标注接口需走消息队列（THR-R01）。
> ABI 档位：VoiceHandle/播放控制与生命周期签名/失败语义 **v1-frozen**；PlayDesc/SpatialParams/配置字段/Stats 字段/事件载荷 **v1-evolving**（只增不改，API-R03）。
> 失败表达统一口径（Animation §2.1 先例）：可失败 API 一律 `Result<T>`——错误码经 Result.code 携带，失败上下文经 MakeErr 走 Log（API-R04 错误不静默）；只读查询无失败路径。
> 签名记法：伪签名（意图级，非实现，零代码——遵循 Core §2 记法约定）。

### 2.1 模块生命周期与配置（v1-frozen 语义 / 配置字段 v1-evolving）

```
type AudioConfig {                                  // 字段 v1-evolving（只增）
  maxVoices: u32 = 64                               // 并发声部硬上界（voice 池容量，启动期预分配）
  mixerQueueCapacity: u32 = 256                     // Game→混音命令队列有界容量（THR-R03 禁无界）
  masterVolume: f32 = 1.0                           // 主音量（[0,1]，越界钳位）
  mixBufferMs: u32 = 10                             // 单混音周期缓冲时长（端到端延迟主参数）
  deviceHint: string_view = ""                      // 首选输出设备标识（空 = 系统默认）
}
fn Init(AudioConfig) -> Result<void>                // [Game]；输出设备打开（经 Core 音频输出原语，
                                                    //  原语缺口 = AU-ARB-2，§1.2/§4.1 降级矩阵）+
                                                    //  混音执行面启动（已落定 = AU-ARB-1 路线①：
                                                    //  自建专用混音线程 [Audio]，创建权 = 宪法 v1.5
                                                    //  白名单成员）+
                                                    //  voice 池/命令队列/回写队列一次性预分配
                                                    //  （稳态零堆分配，MEM-R05；记账 Tag=Audio，
                                                    //  AU-ARB-4 方案 C 落定）；失败 = Result 错误码
                                                    //  （0x000D_0001 DeviceOpenFailed）→ §5 静音降级矩阵。
                                                    //  Err 失败语义：**状态上报，App 裁量退出或降级运行
                                                    //  （模块不自裁，Input §5 口径同构）**；Null 后端下
                                                    //  **全量 API 可用（静音输出，非部分禁用）**
fn Update(FrameTime) -> void                        // [Game]；App 主循环每帧驱动（帧 N 逻辑段）：
                                                    //  ① 排空混音侧回写（状态镜像更新 + 设备事件
                                                    //    经 Core 总线 [Any→Game 投递] 语义在同步点派发）；
                                                    //  ② 状态刷新与命令确认消费：镜像推进、终止事件
                                                    //    结算确认——Play/Stop/Set* 命令已于**各自 API
                                                    //    调用点即时 TryPush 入队（O(1)）**，Update
                                                    //    **不做批量入队暂存**（单一口径，§2.3/§3.1/§4.2）；
                                                    //  Update 不做 IO、不等待混音线程（THR-R08）
fn Shutdown() -> void                               // [Game]；THR-R09 段位（§4.4，混音线程关停序
                                                    //  归模块 lifecycle）
```

### 2.2 音频资源消费（Asset 单消费通道，v1-frozen 签名）

```
type ClipHandle                                     // 复用 Core 句柄语义的 Audio 侧声源资源票据
                                                    // （Owner = Audio clip 表，[Game] 主控；映射至
                                                    //  Asset AssetHandle<AudioClip>——AudioClip 资源形态
                                                    //  登记名 = AU-ARB-3 落定前默认表述）
fn EnsureClipLoaded(clipGuid: Guid) -> Result<ClipHandle>   // [Game]；Load<AudioClip>(guid, None)
                                                            //  异步语义（ASSET-R02：同步加载禁用，
                                                            //  LoadSync 白名单零登记）；重复调用返回同一
                                                            //  ClipHandle（幂等，引用计数不重复 +1）
fn ReleaseClip(ClipHandle) -> Result<void>          // [Game]；引用结算 + Unpin。
                                                    //  前置契约：该 clip 活跃 voice 计数 > 0 时拒绝，
                                                    //  返回 Busy（复用 Core 通用段 0x0001_0008）——
                                                    //  保证混音执行面对 PCM 只读访问窗口内数据驻留
                                                    //  （ASSET-R03 Pinned 语义 + §3.2 生命周期论证）
消费契约：
  - AudioClip 解码产物（PCM 数据块）归 Asset Record（Asset §3.1 所有权条款），本模块只读访问，
    禁止跨同步点缓存 Record 内部指针（Asset §3.1 禁持条款适用）；
  - 播放中 clip（存在活跃 voice）必须 Pinned（防 LRU 驱逐撕裂，ASSET-R03）——首个 Play 命令
    **入队成功点**（TryPush 成功后，§2.3）经 SetPinned(true) 置位；最后一个 voice 终止时 Unpin；
  - 热重载（ASSET-R05）：句柄不变只换内容版本；新 Play 经代际感知取新内容，播放中 voice
    不中断（旧内容至 voice 终止，新命令取新版本——实现归 internal，契约级表述）
```

### 2.3 声部（Voice）播放控制（v1-frozen 签名 / 参数结构 v1-evolving）

```
type VoiceHandle = Handle<Voice>                    // Owner = Audio voice 表（[Game] 主控，
                                                    //  Core §2.1 句柄所有权语义：弱票据 + 代际校验）
type PlayDesc {                                     // v1-evolving（只增）
  volume: f32 = 1.0                                 // 声部音量 [0,1]，越界钳位
  loop: bool = false
  speed: f32 = 1.0                                  // 播放速率（重采样比，0.25~4.0 钳位；= 变速不变调的最小近似口径，AU-ARB-6 关联）
  fadeInSec: f32 = 0.0
  spatial: SpatialParams?                           // null = 2D 立体声直通
}
type SpatialParams {                                // Audio 自足类型（无边即禁，不引入 Math 类型）：
  pos: (f32, f32, f32)                              // 声源位置（世界空间值语义，由 App 传入）
  listenerPos: (f32, f32, f32)                      // 监听者位置
  listenerFwd: (f32, f32, f32)                      // 监听者前向
  attenuation: AttenuationModel                     // 枚举 { Linear, InverseSquare }（v1-evolving）
  minDist/maxDist: f32                              // 衰减距离范围
}                                                   // 输出 = 立体声声像+距离增益（计算归 internal）；
                                                    // 3D 深度边界（HRTF/混响）= AU-ARB-6
fn Play(ClipHandle, PlayDesc) -> Result<VoiceHandle>    // [Game]；O(1)。**入队时点 = Play 调用点
    失败码：ClipNotReady(0x000D_0003)——clip 未 Ready 即 Play（降级见 §5，不排队自动接续）；   即时 TryPush（单一口径，Update 无批量暂存）**；
            VoiceLimitReached(0x000D_0004)——maxVoices 满（最旧可停策略不做，拒绝语义）；
            InvalidParam（复用 Core 通用段——clip 句柄代际失效等）
            CommandQueueOverflow(0x000D_0005)——命令队列满载，TryPush 失败：
            **失败即无句柄返回、clip 不置 Pinned**（若 clip 已因既有活跃 voice 处于
            Pinned，维持现状不受影响——见 §2.2/§3.1）
    契约：Play 仅入队命令（不触混音态、无 IO 阻塞）；clip 置 Pinned 于首个 Play 命令
    **入队成功点**（TryPush 成功后、返回句柄前）
fn Stop(VoiceHandle, fadeOutSec: f32) -> Result<void>   // [Game]；fade 后终止；句柄已失效 =
                                                        //  幂等成功（Stop 是终态操作，不报错）。
                                                        //  **TryPush 失败（队列满）= 仍幂等成功（终态
                                                        //  幂等语义）：voice 由自然播放至 clip 时长上限
                                                        //  （MaxDuration）终止兜底 + OverflowDropped 统计
                                                        //  （droppedCommands，Stats 单一真值源）+ Warn**
                                                        //  ——上层无需重试 Stop（§3.1/§5）
fn SetVolume(VoiceHandle, f32) -> Result<void>          // [Game]；下一混音周期生效（≤1 周期滞后）
fn SetSpeed(VoiceHandle, f32) -> Result<void>           // [Game]；同上
fn SetSpatialParams(VoiceHandle, SpatialParams) -> Result<void>  // [Game]；每帧追踪声源时调用
fn SetMasterVolume(f32) -> Result<void>                 // [Game]；全局主音量（总线深度 = AU-ARB-9）
fn GetVoiceState(VoiceHandle) -> VoiceState             // [Any]；{ Stopped, Playing, Fading, Invalid }
                                                        //  读 Game 侧状态镜像（回写滞后 ≤1 混音周期，
                                                        //  §3.2 口径——实时精确态在混音执行面，不外泄）。
                                                        //  **[Any] 跨线程可见性口径：状态镜像字段由回写
                                                        //  消费侧（[Game] Update①）原子发布——翻转方写、
                                                        //  [Any] 读（单写多读，THR-R03；对照 Asset §3.1
                                                        //  Record.state 原子 u8 先例），无锁、无撕裂读取**
```

### 2.4 观测与错误码 — v1-evolving

```
type AudioStats { u32 activeVoices; u32 queuedCommands; u64 droppedCommands;
                  u64 underrunCount; f64 mixLoadPct;             // 最近混音周期计算占用比
                  deviceId: u32; deviceName: string_view;        // 当前输出设备。**deviceName
                                                                 //  生命周期契约：指向内部设备
                                                                 //  名缓冲，至下次 QueryAudioStats
                                                                 //  调用前有效；DeviceChanged 事件
                                                                 //  后须重新 Query 取最新**
                  f32 outputLatencyMs }                          // 端到端输出延迟实测
fn QueryAudioStats() -> AudioStats                  // [Any]；性能面板数据源。
                                                    //  **[Any] 跨线程可见性口径：镜像字段原子发布
                                                    //  （同 GetVoiceState 口径——翻转方写、[Any] 读，
                                                    //  THR-R03，Asset §3.1 Record.state 原子 u8 先例）+
                                                    //  POD 值拷贝返回，无撕裂读取**
打点：UpdateMs（Game 侧）/ MixComputeMs（[Audio] 混音侧）共 2 Zone（低侵入口径）。边归属说明
     （Animation §2.5 / Input §2.6 双通道口径）：Zone 设施原语（BeginZone/EndZone）经
     Audio→Core 依赖边获取（Core §2.10）；业务打点调用归属 = Audio→Profiler 显式允许
     观测边（01 §3.1 已登记，无需回填工单）
事件：AudioDeviceChanged { deviceId; deviceName } 经 Core 事件总线单向发布
     （DEP-R09：发布者不知订阅者；载荷 POD v1-evolving，Event ABI 冻结面零触碰——复用总线既有 ABI）；
     载荷 deviceName 生命周期同上（string_view 契约：至订阅方下次 QueryAudioStats 调用前有效；
     DeviceChanged 后须重新 Query——与 Core §2.8 事件载荷本帧末有效契约**取严者**适用）；
     设备变更事件由混音执行面检测（经 Core 音频原语回调），Publish 走 [Any→Game 投递]
     既有语义，App 在同步点消费
错误码 0x000D_xxxx Audio 段子表（InvalidParam/OutOfMemory/Busy 等通用错误复用 Core 通用段 0x0001）：
  0001 DeviceOpenFailed（输出设备打开失败——Init/重路由路径，§5 静音降级矩阵）
  0002 DeviceLost（运行中设备失效/拔出——重路由触发，§5）
  0003 ClipNotReady（clip 未 Ready 即 Play——非 Fatal）
  0004 VoiceLimitReached（并发声部达 maxVoices 上限）
  0005 CommandQueueOverflow（命令队列满载拒绝——单帧状态语义，droppedCommands 为累计
       单一真值源（仅 Stats 承载，无第二口径），Input OverflowDropped/Stats 双口径先例同构；
       失败语义按命令类别收口：Play 被拒 = 无句柄、不置 Pinned；Stop 被拒 = 终态幂等成功
       （voice 自然播完兜底终止）——§2.3/§3.1/§5）
段登记：0x000D 为 Audio 预留段（衔接 0x000C Input 之后；0x000B/0x000C 本身亦未登记，
  三者同批回填，序 = 0x000B→0x000C→0x000D）；分段权威登记位置 = Core 详设 §2.2
  错误码分段登记表（Core §7 是 schemaId 持久化格式登记表，与本段无关，勿混引）；
  批处理范围 = Core §2.2 分段表同批回填 0x000B/0x000C/0x000D + rules/engine_rules.yaml
  error_segments 节（Input 已发现现无该节，新建而非回填）= AU-ARB-5 文档维护工单
  （非裁决项；AN-ARB-8/IN-ARB-4 同构，批处理范围同批回填）
```

### 2.5 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| ClipHandle/VoiceHandle 语义、Init/Update/Shutdown/EnsureClipLoaded/ReleaseClip/Play/Stop/SetVolume/SetSpeed/SetSpatialParams/SetMasterVolume/GetVoiceState 签名、失败语义（Result 统一口径 + 满载按命令类别收口的语义分派）、"Pinned + voice 计数"资源驻留契约、GetVoiceState 镜像滞后口径、deviceName string_view 生命周期契约 | **v1-frozen** |
| AudioConfig 字段、PlayDesc/SpatialParams/AttenuationModel、AudioStats 字段、AudioDeviceChanged 载荷、播放 API 新增重载（总线路由、暂停/恢复等）、错误码段子表增补 | v1-evolving |
| 混音求和实现（定点/浮点、SIMD 组织）、声像/衰减计算、重采样实现、状态镜像回写策略（原子发布实现细节）、命令队列布局、设备重路由策略细节、[Audio] 混音线程内部排程（设备回调驱动模型实现形态） | internal |

---

## 3. 数据模型

### 3.1 Voice 池与双通道命令结构

```
Voice 池：maxVoices 槽位，启动期一次性预分配（GeneralHeap，**MemTag 记账 = Tag=Audio——
  AU-ARB-4 已决议落定 = 方案 C，宪法 v1.5 MemTag v1.2 九新 Tag 批次**；R2 登记史留档：
  借 Tag=Temp 先例否决、借 Tag=Asset 语义失配，均随决议排除）；每槽 = 混音态（只归
  [Audio] 混音执行面读写）+ 提交态摘要
  （Game 侧镜像，**原子发布：回写消费方（[Game] Update①）写、[Any] 读——Asset §3.1
  Record.state 原子 u8 先例，THR-R03 单写多读合规**）。Voice 表 Owner = Audio，
  主控线程 [Game]（Core §2.1 Owner 语义）；
  代际校验仅发生在 [Game] 命令提交点与 [Any] 查询点——混音执行面按命令 FIFO 语义序消费
  （单写者 Game + 单读者 [Audio] 混音 = SPSC，顺序一致性由队列保证，无需混音侧代际校验）
命令通道（Game → [Audio] 混音）：有界 SPSC 队列（容量 mixerQueueCapacity，Core §2.4 合规载体，
  THR-R03 禁无界）；命令 = POD（API-R01）；**入队时点 = 各 API 调用点即时 TryPush（O(1)，
  单一口径——Play/Stop/Set* 均在调用点入队，Update 不做批量入队暂存，§2.1②/§4.2）**；
  禁阻塞提交端（THR-R08）。满载 = TryPush 失败 → 拒绝该命令 + droppedCommands 累计
  （**单一真值源 = Stats，无第二口径**）+ Warn（§5）；**失败语义按命令类别收口：
  ① Play 被拒 = Result{CommandQueueOverflow}，无句柄返回、不置 Pinned；
  ② Stop 被拒 = 终态幂等成功（voice 由自然播放至 clip 时长上限 MaxDuration 终止兜底）；
  ③ Set* 被拒 = Result{CommandQueueOverflow}（参数不生效，下一混音周期不更新）**（§2.3/§5）
回写通道（[Audio] 混音 → Game）：有界 MPSC 队列（Core §2.4）；**MPSC 选型登记（非 SPSC 收窄的
  理由）：AU-ARB-1 已落定 = 路线①（自建专用混音线程 [Audio]），Core 租借形态（原方案 B）
  随决议排除——MPSC 布局保留用于容纳设备回调路径与混音周期路径分离回写的潜在扩围
  （若未来设备回调路径独立产生回写事件，MPSC 无需改 ABI 与环形存储结构）；当前单混音
  生产者下仅使用单生产者路径（等效 SPSC 子集，无运行时代价）**。混音执行面按周期批量回写
  voice 终止事件与设备状态；
  Game 在 Update 中排空——状态镜像滞后 ≤1 混音周期（§2.3 口径）
```

### 3.2 内存与所有权（MEM-R01/R02/R05）

- **启动期一次性预分配**：voice 池 + 命令 SPSC 环形存储 + 回写 MPSC 环形存储 + clip 表（**记账 Tag=Audio——AU-ARB-4 方案 C 落定，宪法 v1.5 MemTag v1.2**）；稳态零堆分配（MEM-R05）；**混音执行面恒零堆分配、零阻塞锁**（实时约束：仅 lock-free SPSC/MPSC 与原子计数，违反即 underrun——§6 混音红线）；
- **PCM 数据所有权**：归 Asset Record（cpuBlob）；Audio 只持 Guid/ClipHandle 与命令载荷中的只读 span 视图（API-R01/API-R06：长期存活引用一律代际句柄）；**访问窗口论证**：clip 在存在活跃 voice 期间 Pinned（ASSET-R03，LRU 永不驱逐）+ ReleaseClip 前置 Busy 契约（§2.2）→ 混音执行面对 PCM 的只读访问在数据驻留窗口内闭合，无驱逐撕裂窗口；
- **平台设备对象不外泄**（Core PlatformWindow GetNativeHandle 授权语义同构）：公共面只见 deviceId 与 AudioStats.deviceName，设备内部句柄 internal；deviceName 为 string_view 视图（生命周期契约见 §2.4，禁跨 Query 缓存）；
- 帧内临时（App 侧 PlayDesc 构造等）走调用方 FrameArena（MEM-R02）；Audio 命令载荷为 POD 值拷贝入队，不持 Arena 内存。

### 3.3 禁止持有（结构性禁令）

- 跨同步点缓存 Asset Record 内部指针/cpuBlob 指针（Asset §3.1 禁持条款；只允许 Guid/ClipHandle/命令载荷内只读 span）；
- 事件载荷指针/引用跨帧持有（本帧末有效契约，Core §2.8）；
- 跨 QueryAudioStats 调用缓存 deviceName string_view（内部设备名缓冲生命周期契约，§2.4——DeviceChanged 后必须重新 Query）；
- App 缓存 VoiceHandle 之外的任何 Audio 内部对象引用（句柄弱票据语义，Core §2.1）；
- 对 Core 音频原语设备对象的长期引用（授权 API 语义）；
- 组件化音频状态（无 ECS 边，结构上不存在；App 侧音源状态自持 = AU-ARB-10 口径）；
- 跨线程裸引用共享可变混音态（THR-R03：混音态唯一归 [Audio] 混音执行面，Game 侧只见镜像与命令通道）。

---

## 4. 关键流程时序

### 4.1 初始化（App 装配层驱动）

```
App（装配）→ Audio::Init(AudioConfig{…})
  ├─ Core 音频输出原语能力查询（原语缺口 = AU-ARB-2，本步按"原语由 Core 提供"默认表述；
  │   §5 降级矩阵：无任何输出设备原语 = 静音降级运行（Null 设备后端，DEP-R05 Null 后端
  │   精神同构），非 Init 失败——音频缺失不阻断引擎可用性）
  ├─ 输出设备枚举 + 按配置打开（失败 → Result{DeviceOpenFailed} → 静音降级，App 裁量——
  │   Err 为状态上报，模块不自裁；Null 后端下全量 API 可用（静音输出））
  ├─ 混音执行面启动（**已落定 = AU-ARB-1 路线①：Audio 自建专用混音线程 [Audio]**——
  │   线程标注 [Audio]，创建权 = 宪法 v1.5 Core 线程创建权白名单成员（04 §2.1 线程角色表
  │   增补 Audio 线程角色 + THR-R06 allowed_dirs 增补 src/audio/ 由宪法 v1.5 并行任务落地），
  │   驱动模型 = 设备回调驱动实时混音，§4.2）
  ├─ voice 池/命令队列/回写队列/clip 表一次性预分配（记账 Tag=Audio——AU-ARB-4 方案 C 落定）
  ├─ RegisterEvent 注册 AudioDeviceChanged（重名 → Result 失败 = App 启动终止，工程错误口径）
  └─ 返回 Result<void>；预算 <20ms（无资源加载、无 GPU 依赖）
装配点默认表述：Core/Asset 之后、Editor::Init 之前；App 详设装配序精确阶段位随 App 装配序回填
（文档维护项，随 AU-ARB-2 一并提请，Input IN-ARB-10 先例同构）
```

### 4.2 每帧更新（App 主循环的 Audio 侧展开 + 驱动模型权威口径）

```
Game 帧 N（App 主循环逻辑段）→ Audio::Update(FrameTime)
  ├─ 排空回写 MPSC：voice 终止事件 → voice 池槽位回收 + 代际递增（Owner 表语义）+
  │   clip 活跃计数-1（归零则 Unpin + 引用结算）；设备状态翻转 → AudioDeviceChanged
  │   Publish 入 Core 总线队列（下个同步点派发）
  ├─ 状态镜像刷新与命令确认消费（**Play/Stop/Set* 命令已于各 API 调用点即时 TryPush 入队
  │   SPSC——本步无批量入队暂存动作**，单一口径 §2.1②/§2.3/§3.1）
  ├─ AudioStats 更新；droppedCommands/underrunCount 非零 → 面板可见
混音执行面（**[Audio] 专用线程执行，设备回调驱动，与帧循环解耦——AU-ARB-1 路线①落定后的
  权威驱动模型**）：
  每混音周期（mixBufferMs）：
  ├─ 消费命令 SPSC（全部待处理命令，O(命令数)）：voice 激活/终止/参数更新
  ├─ 逐活跃 voice：PCM 读取（Asset 只读视图，Pinned 窗口保证）+ 速率重采样 + 音量/
  │   淡入淡出增益 + 空间化衰减求值 → 立体声求和累加
  ├─ 主音量 + 输出限幅 → 写设备缓冲（Core 音频原语）
  └─ underrun（缓冲欠载）计数 + mixLoadPct 更新 → 回写 MPSC
零额外延迟口径：帧 N 提交命令于**最近一个混音周期**被消费（设备回调时点不定，**与帧边界
  无绑定**——消费点 ∈ [帧 N 命令入队时刻, 下一混音周期边界]，不做"帧 N 末"绑定表述）；
  端到端声学延迟 = mixBufferMs × 缓冲深度（配置面，默认目标 ≤50ms，§6）
```

### 4.3 异步路径（clip 加载）

```
EnsureClipLoaded → Asset Load<AudioClip>（异步，IO 线程解码，THR-R04：IO 产物经队列交主线程装配）
  → LoadState=Loading 期间 Play 请求 → Result{ClipNotReady}（不排队自动接续，Animation §4.3 先例口径）
  → Ready（AssetLoaded 事件经总线，Game 同步点消费）→ 后续 Play 可成功（首个 Play 入队成功点置 Pinned）
  → Failed（原因链经 Asset GetFailure 查询，API-R04 显式失败终态）→ 告警计数，无自动重载
契约：主线程零 IO 等待（ASSET-R06 ≤1ms 红线由 Asset 侧保证；本模块无同步加载调用点，
     LoadSync 白名单零登记）
```

### 4.4 关停（THR-R09 段位）

```
停产帧 → Audio::Shutdown()（App 装配逆序段）
  ├─ 停命令：Shutdown 后 Play/Update 调用 = 违规断言（工程错误不静默）
  ├─ 全部活跃 voice 快停（fadeOut=0）→ 命令入队（各调用点即时 TryPush，同一口径）→
  │   有界等待 [Audio] 混音执行面消费完成（THR-R08：join 成功 = 线程退出唯一证明；
  │     超时未确认退出 → Fatal 日志 + 进程级终止兜底 ProcessTerminate(3)（App §4.5），
  │     不再继续关停序——2026-11-29 收口修订对齐 AU-7 v1.1 §2/§5）
  ├─ 停混音执行面（**AU-ARB-1 路线①已落定：自建专用混音线程 [Audio] 的关停序归模块
  │   lifecycle——join 有界超时，排空细节按 [Audio] 单线程设备回调驱动形态执行**）
  ├─ 关闭输出设备（Core 音频原语）
  ├─ clip 全量 ReleaseClip（Unpin + 引用结算；资源销毁权归 Asset evictor——本模块对
  │   Asset 管辖句柄无 Destroy 权，防双重销毁，Animation §4.4 同口径）
  ├─ 释放预分配缓冲（voice 池/队列/clip 表）
  ├─ 分配器残留自检：MemTag（Tag=Audio）统计非零残留 = Error 日志（不阻塞退出，Core §4.3 口径）
  └─ 模块逆序析构；无自有帧尾安全队列依赖（无 GPU 资源）、无 Job 依赖（零 Job 提交）
```

---

## 5. 异常与失败路径

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Init 无输出设备/设备原语缺失 | Null 设备后端静音运行（**全量 API 可用**，输出为零）+ Warn 留痕 | 非 Fatal（音频缺失不阻断引擎）；**Err 为状态上报，App 裁量退出或降级运行（模块不自裁，Input §5 口径同构）**；设备恢复后可经重路由激活 |
| Init 设备打开失败 | Result{DeviceOpenFailed} → 静音降级运行 | **同上（Err = 状态上报，App 裁量；模块不自裁；Null 后端全量 API 可用）**；降级形态面板可见 |
| 运行中设备丢失/拔出（DeviceLost） | 混音执行面检测 → 停止输出 → 尝试重路由系统默认设备（策略细节 = AU-ARB-8）→ AudioDeviceChanged 事件 | 重路由失败 → 静音运行（全量 API 可用）；短暂静音窗口可接受，不崩溃 |
| clip 未 Ready（Loading 中 Play） | Result{ClipNotReady}；不排队、不阻塞 | 上层可稍后重试；Animation §4.3 口径一致 |
| clip 加载 Failed | GetFailure 原因链可查；告警计数 | 不崩溃；依赖传播链由 Asset 保证 |
| maxVoices 满 | Result{VoiceLimitReached}，拒绝新 Play | 不抢占既有 voice（拒绝语义 = v1-frozen）；自动策略 = AU-ARB-9 关联权衡 |
| 命令队列满载（TryPush 失败，调用点即时拒绝） | 拒绝该命令 + droppedCommands 累计（**Stats 单一真值源，无第二口径**）+ Warn；**失败语义按命令类别收口：Play/Set* = Result{CommandQueueOverflow}（Play 失败即无句柄、不置 Pinned）；Stop = 终态幂等成功（voice 由自然播完 MaxDuration 终止兜底）** | 不阻塞提交端（THR-R08）；持续满载 = 配置信号（容量上调或命令风暴排查） |
| underrun（混音欠载） | underrunCount 累计 + mixLoadPct 面板可见 | 不崩溃；目标 0（§6）；持续 underrun = 混音负载超限信号（voice 数下调或预算仲裁） |
| Play 引用失效 clip 句柄 | Result{InvalidParam}（Core 通用段）+ DEBUG 计数 | 不崩溃（句柄代际结构性保证，MEM-R04） |
| Stop 幂等（句柄已失效/已停止/命令被拒） | 幂等成功（终态操作不报错；被拒时 voice 自然终止兜底，§2.3/§3.1） | 上层无需二次校验、无需重试 Stop |
| ReleaseClip 存在活跃 voice | Result{Busy}（Core 通用段 0x0001_0008） | 资源驻留窗口契约保护（§2.2/§3.2）；上层先停 voice 再释放 |
| 稳态堆分配 >0（Game 侧，MemTag 监控，Tag=Audio） | PERF 面板按 Tag=Audio 定位分配点（AU-ARB-4 方案 C 落定） | MEM-R05 豁免须仲裁（ARB-D02）；混音侧恒零分配为硬约束，违者按 underrun 红线处理 |
| App 漏调 Update（装配错误） | DEBUG 断言（回写积压 + 状态镜像滞后检测；命令入队已前置至 API 调用点，无命令积压暂存面） | 工程错误不静默；RELEASE 不校验（热路径零开销） |

---

## 6. 性能预算与约束

| 项 | 预算 | 依据 |
|---|---|---|
| 单混音周期计算（[Audio] 专用线程，AU-ARB-1 路线①落定） | ≤2ms @64 voice 立体声（含命令消费/重采样/增益/求和），mixLoadPct ≤50% 告警线 | mixBufferMs=10ms 周期的实时余量；underrun=0 的前提 |
| underrun（混音欠载） | 稳态 0；任何非零计数面板可见 | 混音实时红线（音频领域等价于丢帧红线） |
| Update（Game 线程） | ≤0.1ms/帧（排空回写 + 状态刷新与命令确认消费，O(回写事件数)；命令入队已前置至各 API 调用点 O(1)，无批量入队面） | PERF-R02 Game 线程 8ms 预算的分配（≤1.5%） |
| Play/Stop/参数命令提交 | O(1)，调用点即时 TryPush，拒绝即返回 | — |
| 端到端输出延迟 | 默认配置 ≤50ms（mixBufferMs × 缓冲深度），可配下调（低延迟模式收益 vs underrun 风险权衡） | 交互音频手感基线 |
| 常驻内存 | ≤4MB（voice 池 + 双队列环形存储 + clip 表，启动期一次性，**记账 Tag=Audio——AU-ARB-4 方案 C 落定**）；PCM 数据驻留归 Asset 账本（06 §2 "其他 15%" 份额内，clipResidentBytes 类比口径经 AudioStats 上报） | MEM-R07 联动；本模块无预算决策权 |
| 稳态堆分配（Game 侧） | 0/帧（MEM-R05 硬约束） | 混音侧恒零分配（实时约束，非红线条目但按 underrun 路径追责） |
| 主线程 IO 等待 | 0（无 LoadSync 调用点，ASSET-R02/R06） | — |
| 打点开销 | 2 Zone ≤100ns/次 | 06 §3 CPU Zone 口径（设施经 Core 边、调用归属 Audio→Profiler 观测边，§2.4） |
| 离散事件量 | AudioDeviceChanged 仅设备变更时发布（≤1 事件/变更） | Core 单帧 ≤1000 事件告警口径（正常远低于此） |

**热点函数**：逐 voice 重采样读取与求和内环（SIMD 组织归 internal）、命令 SPSC 调用点即时入队/出队、回写 MPSC 批量写。**性能风险点**：① 64 voice 满载 + 高速率重采样逼近混音预算（mixLoadPct 告警线先行，voice 上限调整须回归 §6）；② 低延迟配置（mixBufferMs 下调）放大 underrun 概率（配置面权衡，面板双指标联动）；③ 设备回调线程优先级不足导致 OS 调度抖动（平台面，经 Core 原语线程优先级配置，AU-ARB-2 关联）。

**压测验收**（进入回归基准，与 06 §3 机制联动）：64 voice 满载混音 @60fps × 30 分钟长跑（underrun=0 + 稳态零堆分配 + droppedCommands=0）；命令风暴注入（4× 超量 Play/Stop）→ 拒绝路径正确（含失败语义类别分派）+ 队列无泄漏；设备拔插 100 次（重路由正确 + 无崩溃 + 事件派发正确）；确定性混音：同命令序列 + 同 clip 集 → 混音输出样本逐位一致（golden 对账）。

---

## 7. 序列化/持久化规则

- Audio **无自有持久化格式**：音频为瞬态输出数据，混音态/voice 态/设备状态不序列化、不落盘；Core §7 schemaId 登记表**零新增**；
- 音频资源格式（.kaudio/PCM 容器）、导入器、迁移器全部归 Asset（Asset 详设 §7 登记表 + §2.9 迁移器规则）——Asset §2.2/§7 现未登记音频资源形态，**登记为工单（AU-ARB-3），不自行落账**；
- App 侧音源/播放器状态（位置追踪、播放器配置）的持久化由上层自行承担（音源状态归属 = AU-ARB-10；无 ECS 边 → 无 Scene 序列化钩子适用面，区别于 Animation §7 口径）；
- AudioConfig 为运行时装配配置（EngineConfig 域），非持久化承诺接口（internal 序列化面）。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 正常 | 单 clip 循环/单次播放时间线；多 voice 求和混音 golden 对账（振幅守恒）；fadeIn/fadeOut 权重单调推进与终态收敛；speed 重采样正确性（golden 音高/时长对账）；2D 直通与空间化衰减求值对账（Linear/InverseSquare 模型 golden）；SetMasterVolume 全局生效；GetVoiceState 状态迁移完整覆盖；调用点即时入队口径验证（Play 返回后命令于最近一个混音周期被消费，与帧边界无绑定） |
| 边界 | maxVoices 满载拒绝；mixerQueueCapacity 满载拒绝（**失败语义类别分派：Play 被拒无句柄且 clip 未新置 Pinned / Stop 被拒幂等成功且 voice 自然播完终止 / Set* 被拒参数不生效**）+ droppedCommands 累计对账（Stats 单一真值源）；volume/speed 越界钳位（0/1/0.25/4.0）；fade 时长 0/极值；Null clipGuid/Null VoiceHandle 全 API 安全；loop 取模边界（末样本循环无缝）；单样本 clip；空 clip（零 PCM，静音 voice 合法）；mixBufferMs 极值配置；deviceName string_view 生命周期（下次 Query 前有效 / DeviceChanged 后重新 Query） |
| 异常 | ClipNotReady 全链（Loading→Ready→Play 与 Loading→Failed 两分支）；Init 无设备/打开失败静音降级矩阵（三档：无原语/打开失败/运行中丢失——各档 Err 均为状态上报、全量 API 可用）；DeviceLost 重路由路径（成功/失败两分支）+ AudioDeviceChanged 事件派发；underrun 注入计数；ReleaseClip Busy 前置；Stop 幂等（含命令被拒自然终止兜底分支）；句柄代际失效 InvalidParam；Update 漏调 DEBUG 断言 |
| 并发 | 命令 SPSC 压测（Game 单写 × [Audio] 混音单读 × 10^6 命令零丢失，Core §8 口径）；回写 MPSC 批量一致性（voice 终止事件不丢不错序）；状态镜像滞后 ≤1 混音周期口径验证 + **[Any] 原子发布无撕裂读取**（GetVoiceState/QueryAudioStats 并发读压测）；混音执行面恒零分配断言（混音周期内分配探针）；[Audio] 混音线程关停排空无残留（Shutdown 有界 join + 强制终止路径，§4.4 lifecycle 口径）；PCM 访问窗口契约联测（ReleaseClip Busy + Unpin 时序，驱逐竞态窗口零撕裂） |
| 确定性混音 | 固定命令序列 + 固定 clip 集 → 输出样本逐位一致（供上层回归复用） |
| 性能 | §6 压测项进回归基准；mixLoadPct/underrunCount 与 AudioStats 对账；64 voice 矩阵（8/16/32/64）负载曲线；30 分钟长跑零泄漏 |
| 合规 | **无边即禁显式全集 = Scene/Renderer/ECS/Math/Physics/Animation/UI/Network/Navigation/Streaming/Localization/Editor 符号零引用**（banned_edges + DEP-R11 字面条目 + 无边即禁全集列举，Input §8 口径对齐）；LoadSync 零调用点（ASSET-R02 机读核对）；直接 new/delete 零引用（MEM-R01）；Core Event ABI 零触碰（载荷 POD、签名零修改审计）；Zone 仅 2 处（低侵入侵入性审计，调用归属 Audio→Profiler 观测边）；平台条件编译零出现（DEP-R03 ifdef 扫描，`src/audio/` 白名单外报警）；[Audio] 线程创建合规（AU-ARB-1 路线①落定——创建权 = 宪法 v1.5 白名单、THR-R06 allowed_dirs 含 src/audio/ 机读核对）；MemTag 记账仅 Tag=Audio（AU-ARB-4 方案 C 落定，v1.2 枚举合规扫描） |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明（含候选方案） |
|---|---|---|---|
| AU-ARB-1 | 混音/输出线程归属与驱动模型 | THR-R06 / 04 §2.1 线程角色表 / Core §1.2 线程创建权 / DEP-R11 | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 路线①：Audio 自建专用混音线程**——线程标注 **[Audio]**，创建权 = 宪法 v1.5 Core 线程创建权白名单成员（04 §2.1 线程角色表增补 Audio 线程角色 + THR-R06 allowed_dirs 增补 `src/audio/`，随宪法 v1.5 并行任务落地）；设备回调驱动实时混音（C-ARB-6"Core 给配额、资源模块自建"先例口径扩展至 Audio）；关停序归模块 lifecycle（§4.4 有界 join）。原方案 B=Core 统一创建租借、方案 C=无专用线程主循环驱动（帧卡顿断流实时性缺陷）均随决议排除留档。正文 §1.1/§2/§3/§4.1/§4.2/§4.4/§6/§8 已按落定值回填 |
| AU-ARB-2 | Core 平台子层音频输出原语增补 + Audio 装配位回填 | Core §2.9 平台层（抽象 v1-frozen / 原语 v1-evolving 只增）/ core/platform 叶详设 / App 详设装配序 | 文档维护 + 跨文档契约登记项（DEP-R03 落点：Audio 目录零平台宏，输出必须经 Core 注入原语；Core §2.9 现无音频设备原语——设备枚举/打开/关闭/回调式缓冲写入/设备变更通知/线程优先级配置）：批处理范围 = Core §2.9 增补音频输出原语条目 + platform 叶详设回填 + App 详设装配序补 Audio::Init 阶段位。若 guardian 判定 Core 抽象面 v1-frozen 不可只增 → 升级人工仲裁（候选：A=平台层 v1-evolving 只增档承接 vs B=独立平台扩展目录白名单，类比 DEP-R03 App 平台入口先例）；Core 音频原语内部回调线程是否属 Core 侧 THR-R06 白名单域 = 待 Core 侧确认（IN-ARB-10 先例同构），并入本工单回填范围。**⑬批次回填口径（MODULE-BATCH-ARB11-19）：本工单未随批决议，Core 回填时点约束保持** |
| AU-ARB-3 | AudioClip 音频资源形态登记 | Asset §2.2 资源形态登记表 / Asset §7 子格式登记表（均 v1-evolving）| Asset 登记表现无音频资源形态，**登记工单不自行落账**：A=新增 .kaudio 子格式 0x0002_0005（Asset §7 登记表增行）+ 资源形态 AudioClip→PCM 数据块（Asset §2.2 增行，登记名以 Asset 侧落定为准；本文默认表述）vs B=复用通用数据块形态（弱类型，失去 per-格式校验与迁移器挂载点，倾向排除留档）。登记时点约束：先于 Audio 叶子编码（Load<AudioClip> 编译依赖登记名） |
| AU-ARB-4 | Audio 内部记账 MemTag 归属 | MemTag 枚举面（宪法 v1.5 MemTag v1.2）/ MEM-R01 | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 方案 C：新增 Tag=Audio**（MemTag v1.2 九新 Tag 批次落定，ARB-D06 枚举递增通道，先例 = R-ARB-6 流程成熟）；方案 A=借 Tag=Temp（先例否决）、方案 B=借 Tag=Asset（voice 池/队列非资源数据语义失配）排除留档。正文 §3.1/§3.2/§4.1/§4.4/§5/§6/§8 已按落定值回填 |
| AU-ARB-5 | 0x000D 错误码段批处理回填 | Core §2.2 错误码分段登记表（分段权威位置）/ rules/engine_rules.yaml error_segments | 文档维护项（同 AN-ARB-8/IN-ARB-4 性质），非裁决项。批处理范围 = Core §2.2 分段表**同批回填 0x000B（animation）/0x000C（input）/0x000D（audio）**，按 0x000B→0x000C→0x000D 序登记 + rules/engine_rules.yaml **新建 error_segments 节**（现无该节，Input 已发现，非回填既有节） |
| AU-ARB-6 | 空间化与 DSP 深度边界 | 职责口径（01 §2"播放与混音输出"） | **waiting-arbitration（未决议，维持登记）**。A=v1 值语义最小空间化（声像 + 距离衰减，本文默认表述，App 传值不触边界）vs B=增加 HRTF/混响/滤波 DSP 链原语（职责扩权确认项 + 第三方/算法选型面，禁止自行实现）vs C=零空间化（纯 2D 立体声，AudioListener 类需求全部由 App 层自行求值增益后以 volume 传入）。SetSpatialParams 签名已按 v1-frozen 预留，落定 A 以外方案时参数面演进走 v1-evolving |
| AU-ARB-7 | 压缩格式与流式播放策略 | DEP-R08/ARB-D01（第三方依赖）/ ASSET-R03 / 职责口径 | **waiting-arbitration（未决议，维持登记）**。A=v1 仅无压缩 PCM 全量驻留（.kaudio 内 PCM 块，零第三方解码依赖，本文默认表述；内存代价大——长音乐不可承受）vs B=引入 Vorbis 等压缩解码（DEP-R08 仲裁新增第三方依赖 + Asset loader 扩展 + 解码器实现目录约束）vs C=流式解码编排（触碰 Streaming 边界——01 §5.1 规则 4 口径"仅负责资源流式加载，不介入播放逻辑"，编排归属须职责修订仲裁）。长音乐/语音刚需出现时必须三选一 |
| AU-ARB-8 | 设备丢失/热切换行为策略 | 职责口径 / 平台面（AU-ARB-2 关联） | **waiting-arbitration（未决议，维持登记）**。A=自动重路由系统默认设备（本文默认表述，短暂静音窗口）vs B=保持静音直到 App 显式重路由（App 全权）vs C=策略可配（AudioConfig 增字段，v1-evolving 承接）。重路由细节（同型设备优先/采样率协商）归 internal，仅行为策略归属需裁决 |
| AU-ARB-9 | 混音总线图深度 | 职责口径（01 §2"混音输出"）/ maxVoices 满载策略 | **waiting-arbitration（未决议，维持登记）**。A=v1 单 master bus（本文默认表述；SetMasterVolume 全局唯一）vs B=多 sub-bus 混音图（SFX/Music/VO 分总线音量与路由，UE SoundGroup 对标；扩权确认项 + PlayDesc 路由字段扩展）vs C=满载抢占策略随 B 落定（优先级抢占最旧 voice vs 维持拒绝语义）。v1-frozen 拒绝语义翻案走 ARB-D06 |
| AU-ARB-10 | 上层音源状态归属与 Editor 试听通道 | 职责口径（无 ECS 边）/ API-R05 通道 ③ / DAG 边清单 | **waiting-arbitration（未决议，维持登记）**。A=音源/播放器状态归 App 自持（值语义，本文默认表述——Audio 无 ECS 边，不注册组件；App 以显式命令驱动）vs B=Audio 内建简易音源管理原语（扩权确认项）vs C=音源状态 ECS 组件化（需新增 Audio→ECS 边，违 DAG，**已排除**留档）。范围说明：**Editor 无 Audio 直连边**（01 §3.1 已核实）——编辑器音频预览 v1 不做；若未来需要，候选 = App 服务注入 Audio 抽象接口（API-R05 通道 ③，接口头文件归属须登记 + Editor 消费面新增，须人工确认扩边），禁止 Editor 直接 include Audio 头 |

> 工单移交：以上工单由 engine-architecture-guardian 收集为权衡工单。**⑬批次决议（MODULE-BATCH-ARB11-19）已回填：AU-ARB-1=路线①（自建专用混音线程 [Audio] 落定，创建权 = 宪法 v1.5 白名单、关停序归 lifecycle）+ AU-ARB-4=C（MemTag=Audio 落定；正文线程与记账口径同步修订）**；AU-ARB-3/6/7/8/9/10 维持登记口径（本文档默认表述不构成裁决；AU-ARB-3 登记时点约束、AU-ARB-2 含 Core 抽象面解释分歧的升级条款与回调线程口径待确认项）；AU-ARB-5 为文档维护批处理项（非裁决项）。
