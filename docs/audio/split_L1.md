# Audio 模块 · 第一层拆分文档（split_L1）

> 上位文档：[audio_module_detailed_design.md](../audio_module_detailed_design.md) v1.2（评审 R1 通过 · R2 修订完成 · R3 ⑬批次决议回填：**AU-ARB-1=路线① Audio 自建专用混音线程 [Audio]**——线程创建权 = 宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs 增补 `src/audio/`、关停序归模块 lifecycle §4.4；**AU-ARB-4=方案 C MemTag=Audio**，宪法 v1.5 MemTag v1.2 枚举递增）
> 依赖规则权威：[01_modules_dag.md](../01_modules_dag.md) §3.1 + [global_deps.md](../global_deps.md) v1.4（`audio: [core, asset, profiler]`；profiler 为显式允许观测边——业务打点调用归属此边，Zone 原语设施经 Audio→Core 边，详设 §2.4 双通道口径；DEP-R11 字面条目：audio 禁反向依赖 scene/renderer）
> 拆分者：module-splitter　状态：**v1.0 待 engine-architecture-guardian 校验**（依赖方向、循环依赖、粒度合理性）
> 拆分文档随叶子冻结落卷（2026-11-29，9 新模块叶子批次）一并冻结
> 约束遵守声明：本文档只做拆分（职责边界 + 禁止清单 + 行数预估），不设计 API 细则、不写时序、不写代码；层内依赖全部落在父模块 DAG 允许集合内（global_deps v1.4 三边）。

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1 —— Audio = "音频资源 + 播放命令 → 设备音频流"的混音器；Game 主循环只提交命令（非阻塞），实时混音由**专用混音线程 [Audio]** 按设备回调驱动（AU-ARB-1 路线①落定，与帧循环解耦）。
2. **天然断层**：详设内容存在五条低耦合轴线，按"数据/职责"切分（非按文件位置）：
   - **契约轴**（§2 全部类型 + §2.4 错误码段）：ClipHandle/VoiceHandle/PlayDesc/SpatialParams/AudioConfig/AudioStats/VoiceState 类型定义 + 0x000D 段错误码映射——层内唯一类型定义点，纯 POD 面，零行为；
   - **命令提交轴**（§2.3 播放控制 + §3.1 命令通道提交侧）：Play/Stop/Set*/GetVoiceState——调用点即时 TryPush（O(1)）+ 失败语义按命令类别收口（Play 被拒无句柄不置 Pinned / Stop 终态幂等 / Set* 不生效），单一口径为详设 R2 P2-1 落定项；
   - **资源消费轴**（§2.2 + §4.3 异步路径）：EnsureClipLoaded/ReleaseClip、Pinned 驱动、活跃 voice 计数、Busy 前置、热重载代际感知——单一对接 Asset 的接缝，其余叶不触碰 Asset 符号；
   - **混音执行轴**（§4.2 混音执行面展开）：可再切两层——**纯求值层**（逐 voice 重采样/增益/空间化衰减/求和/限幅，纯函数，无线程无队列）与**线程运行时层**（[Audio] 专用线程创建、设备回调驱动循环、Core 音频原语接缝、underrun/重路由检测）——纯函数与线程调度天然解耦，混音算式可独立 golden 对账测试（详设 §8 确定性混音项）；
   - **横切面**（双队列/voice 池数据载体 + §4.1/§4.4 lifecycle + §2.4 观测）：命令 SPSC/回写 MPSC/voice 池/状态镜像原子发布为全模块共享数据底座（独立成叶收敛单一真值源）；Init/Update/Shutdown 与 MemTag 核账、Stats/事件面独立成叶收敛唯一入口。
3. **⑬批次决议对拆分的影响**：
   - **AU-ARB-1 = 路线①（自建专用混音线程 [Audio]）**：设独立线程运行时叶（AU-6）承载线程创建权（宪法 v1.5 Core 线程创建权白名单成员、THR-R06 allowed_dirs `src/audio/` 落地面）与设备回调驱动循环；**关停序（§4.4 有界 join/强制终止）归 lifecycle 叶（AU-7）编排，AU-6 提供有界排空/join 原语**——不设"Core 租借线程"任何子块（方案 B 随决议排除留档）；无专用线程的帧驱动形态零落位（方案 C 排除）；
   - **AU-ARB-4 = 方案 C（MemTag=Audio）**：**不设独立记账子块**——Tag=Audio 落位为模块级约定（见 §2 MemTag 落位段）；启动期一次性预分配执行点唯一落位数据底座叶（AU-3），Shutdown 残留核账落位 lifecycle 叶（AU-7）；
   - **AU-ARB-2（Core 音频原语缺口，未随批决议）**：AU-6 按详设默认表述"原语由 Core §2.9 提供"登记接缝，不自行实现平台代码（DEP-R03：Audio 目录零平台宏）；落定后仅叶内修订，无需重拆；
   - **AU-ARB-3/6/7/8/9/10 维持登记口径**：均为叶内实现口径工单（clip 形态登记名/空间化深度/流式/重路由策略/总线深度/音源归属），不改变叶边界——split 层按详设默认表述（v1 值语义最小空间化 + 单 master bus + 自动重路由 + PCM 全量驻留）登记，落定后在叶内修订。
4. **粒度务实原则**：详设 425 行，预估业务 C++ 总量 ≈1800 行；**7 叶子为合理区间，全部 ≤500 行，无需 split_L2**。

## 2. 子模块总览

| # | 子模块 | 标记 | 预估业务 C++ 行数 | 是否豁免 |
|---|---|---|---|---|
| AU-1 | 契约底座与错误码段（audio_contracts） | 【叶子，停止拆分进入精细设计】 | ~200 | 否 |
| AU-2 | 播放控制与命令提交（play_control） | 【叶子，停止拆分进入精细设计】 | ~240 | 否 |
| AU-3 | 双通道队列与 voice 池底座（channels_voicepool） | 【叶子，停止拆分进入精细设计】 | ~260 | 否 |
| AU-4 | 资源消费与 clip 生命周期（clip_lifecycle） | 【叶子，停止拆分进入精细设计】 | ~230 | 否 |
| AU-5 | 混音求值核心（mixer_core） | 【叶子，停止拆分进入精细设计】 | ~260 | 否 |
| AU-6 | 专用混音线程与设备回调运行时（mixer_runtime） | 【叶子，停止拆分进入精细设计】 | ~330 | 否 |
| AU-7 | 模块生命周期与观测（module_lifecycle） | 【叶子，停止拆分进入精细设计】 | ~280 | 否 |

合计 ≈1800 行。**全部叶子 ≤500 行，满足停止条件，无需 split_L2**。

内部依赖关系（Audio 层内，仅允许单向；**记法统一：A→B = A 依赖 B**，箭头指向被依赖方）：

```
契约底座（AU-1 为层内唯一类型定义点，零层内出边）：
AU-1 (契约底座) ◀── 被以下各叶消费 ──
  AU-2 → AU-1（PlayDesc/SpatialParams/VoiceHandle/错误码）
  AU-3 → AU-1（命令 POD 载荷类型/配置）
  AU-4 → AU-1（ClipHandle/错误码）
  AU-5 → AU-1（SpatialParams/AudioStats 字段类型）
  AU-6 → AU-1（AudioConfig/mixBufferMs 等）
  AU-7 → AU-1（AudioStats/事件载荷/错误码）

数据底座（AU-3 为队列/池/镜像唯一真值源）：
  AU-2 → AU-3（调用点即时 TryPush + 状态镜像读）
  AU-4 → AU-3（clip 活跃 voice 计数归属 voice 池表）
  AU-5 → AU-3（VoiceMixState 混音态槽位布局）
  AU-6 → AU-3（命令 SPSC 消费 + 回写 MPSC 批量写）
  AU-7 → AU-3（Update 侧回写排空与镜像刷新 + 预分配调用）

资源/求值/运行时链：
  AU-2 → AU-4（Play 入队成功点置 Pinned 经 clip 接缝）
  AU-6 → AU-5（每混音周期逐 voice 调纯函数求值面）
AU-7 (lifecycle) → AU-2/AU-4/AU-5/AU-6（装配转发、关停序编排、Stats 聚合）
```

层内边集 = {AU-2→AU-1, AU-2→AU-3, AU-2→AU-4, AU-3→AU-1, AU-4→AU-1, AU-4→AU-3, AU-5→AU-1, AU-5→AU-3, AU-6→AU-1, AU-6→AU-3, AU-6→AU-5, AU-7→AU-1, AU-7→AU-2, AU-7→AU-3, AU-7→AU-4, AU-7→AU-5, AU-7→AU-6}——全部单向，无环。**AU-1 为纯契约底座（零层内出边）**；AU-4 为 Asset 唯一接缝叶；AU-3 为队列/池/镜像唯一真值源（Asset/Core-业务 符号零引用）；AU-5 为纯函数面（无线程无队列无 Asset 无 Profiler）；AU-6 为 [Audio] 线程与设备回调唯一落位；AU-7 为唯一 Init/Update/Shutdown 入口。

**MemTag=Audio 落位（AU-ARB-4 方案 C）**：模块级约定 = 本模块一切自有分配面记账 Tag=Audio（宪法 v1.5 MemTag v1.2 枚举）。启动期一次性预分配**执行点唯一落位 AU-3**（voice 池 + 命令 SPSC 环形存储 + 回写 MPSC 环形存储 + clip 表，§3.2 MEM-R05 稳态零堆分配）；AU-1/AU-2/AU-4/AU-5/AU-6 设计为零分配面（AU-5 混音执行面恒零堆分配零阻塞锁为实时硬约束——违者按 underrun 红线追责）；AU-7 为核账面（Shutdown 残留自检，Tag=Audio 统计非零 = Error 日志不阻塞退出）。MemTag 合规扫描（详设 §8"仅 Tag=Audio"）在 AU-7 观测面核账。

**专用混音线程创建权/关停序落位（AU-ARB-1 路线① + lifecycle 联动）**：
- **创建权落位 AU-6**：[Audio] 线程 spawn/优先级配置唯一在本叶（线程标注 [Audio]，创建权 = 宪法 v1.5 Core 线程创建权白名单成员，THR-R06 allowed_dirs 增补 `src/audio/` 机读核对落点；线程角色登记 = 04 §2.1 增补项，随宪法 v1.5 并行任务落地）；
- **关停序落位 AU-7（lifecycle）**：§4.4 段位编排唯一在 AU-7——停命令断言 → 全 voice 快停命令入队 → **有界等待 [Audio] 消费完成（调 AU-6 提供的有界排空/join 原语，THR-R08；join 成功 = 线程退出唯一证明，超时未确认退出 → Fatal 日志 + 进程级终止兜底 ProcessTerminate(3)，不再继续关停序——2026-11-29 收口修订对齐 AU-7 v1.1，取代本行原"超时强制终止 + Fatal"表述）** → 关闭输出设备（AU-6 经 Core 原语）→ clip 全量结算（AU-4）→ 释放预分配缓冲（AU-3）→ Tag=Audio 残留自检（AU-7 核账）；
- AU-2/AU-3/AU-4/AU-5 禁止清单均封线程创建/join/优先级符号（全模块唯一线程面 = AU-6）。

**设备回调驱动与帧循环解耦接缝落位**：
- **解耦边界 = AU-3 双队列**（唯一跨线程接缝）：命令 SPSC（Game 单写 AU-2 × [Audio] 单读 AU-6）+ 回写 MPSC（AU-6 批量写 × AU-7 Update 排空）——Game 线程掉帧不产生音频断流的领域硬约束在此闭合；
- **回调驱动循环唯一落位 AU-6**：设备回调（Core 音频原语，AU-ARB-2 接缝）触发混音周期，与帧边界无绑定（详设 §4.2 零额外延迟口径）；AU-7 Update 侧只排空回写做状态刷新与命令确认消费（**不做批量入队暂存**，R2 P2-1 单一口径）；
- 状态镜像原子发布（翻转方 [Game] Update 写 / [Any] 读，单写多读 THR-R03）落位 AU-3 载体 + AU-2/AU-7 消费执行。

---

## 3. 叶子明细

### AU-1 契约底座与错误码段（audio_contracts）

- **单一职责**：模块全部公共类型与错误码的**层内唯一类型定义点**——AudioConfig/ClipHandle/VoiceHandle/PlayDesc/SpatialParams（含 AttenuationModel 枚举，自足值语义，无边即禁）/AudioStats/VoiceState POD 定义、v1-frozen/v1-evolving ABI 档位承载、0x000D 段错误码映射（DeviceOpenFailed/DeviceLost/ClipNotReady/VoiceLimitReached/CommandQueueOverflow）。
- **职责边界**：
  - 做：全部 POD 类型定义（API-R01 纯值语义；PlayDesc/SpatialParams/AudioConfig/Stats 字段 v1-evolving 只增）、句柄类型语义登记（弱票据 + 代际校验，Core §2.1）、错误码 0x000D 段常量与 Result 映射（通用错误复用 Core 0x0001 段）、ABI 稳定性总表（详设 §2.5）承载、deviceName string_view 生命周期契约注释性登记；
  - 不做：任何行为实现（TryPush/混音/加载/线程零符号）、队列与池结构定义（归 AU-3）、事件订阅（仅定义 AudioDeviceChanged 载荷类型，发布归 AU-7）。
- **详设章节映射**：§2 头部线程标注总口径与 ABI 记法、§2.1/§2.2/§2.3/§2.4 全部类型定义与错误码子表、§2.5 ABI 总表、§7（无自有持久化格式的类型面登记）。
- **依赖**：层内零出边（纯契约底座）；模块级 Core（Handle/Result/ErrorCode 分段/string_view 契约）。**Asset/Profiler/业务符号零引用**。
- **禁止调用清单**：Asset 一切符号；队列/池/镜像结构（AU-3 私有面）；混音算式与线程符号（AU-5/AU-6 私有面）；任何函数行为实现（本叶零逻辑）；Scene/Renderer/ECS/Math/Physics/Animation/UI/Network/Navigation/Streaming/Localization/Editor 一切符号（DEP-R01 无登记边 + DEP-R11 字面条目；SpatialParams 自足不引入 Math 类型）。
- **预估业务 C++ 行数**：~200（类型 POD + 档位注释 ~120 + 错误码段映射 ~50 + 生命周期契约登记 ~30）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AU-2 播放控制与命令提交（play_control）

- **单一职责**：播放控制 API 的 [Game] 侧实现与**调用点即时 TryPush 单一口径执行**——Play/Stop/SetVolume/SetSpeed/SetSpatialParams/SetMasterVolume 命令构造入队、失败语义按命令类别收口、GetVoiceState 镜像读。
- **职责边界**：
  - 做：Play（O(1)，TryPush 成功后经 AU-4 置 Pinned、返回句柄；ClipNotReady/VoiceLimitReached/InvalidParam/CommandQueueOverflow 四失败码分派）、Stop（终态幂等语义：被拒 = 成功 + 自然播完 MaxDuration 兜底 + Warn）、Set* 三件（被拒 = 参数不生效）、SetMasterVolume、GetVoiceState（[Any]，读 AU-3 原子发布镜像，滞后 ≤1 混音周期）、命令 POD 构造与代际校验（仅 Game 提交点校验口径）；
  - 不做：队列结构本体（归 AU-3）、Pinned 实现与 clip 结算（归 AU-4，本叶仅调用其 Pinned 接缝）、混音消费命令（归 AU-6）、Update 侧镜像推进（归 AU-7）、droppedCommands 累计载体（归 AU-3 计数面，本叶触发）。
- **详设章节映射**：§2.3 全部、§3.1 命令通道提交侧口径、§5 表 maxVoices 满/队列满载/句柄失效/Stop 幂等四行、§8 测试点"正常/边界"播放控制与失败语义类别分派用例。
- **依赖**：AU-1（类型与错误码）、AU-3（TryPush/镜像读/计数触发）、AU-4（Play 入队成功点置 Pinned 接缝）；模块级 Core（Result）。
- **禁止调用清单**：Asset 一切符号（经 AU-4 接缝，直连 = 接缝泄漏）；回写 MPSC 写侧与混音态读写（AU-3/AU-6 私有面）；线程创建/join/优先级符号（唯一线程面 = AU-6）；阻塞等待混音侧（THR-R08）；LoadSync 调用点（ASSET-R02）；Scene/Renderer 一切符号（DEP-R11）。
- **预估业务 C++ 行数**：~240（Play + Pinned 联动 ~90 + Stop/Set* 幂等与拒绝语义 ~80 + GetVoiceState/SetMasterVolume ~40 + 代际校验与命令构造 ~30）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AU-3 双通道队列与 voice 池底座（channels_voicepool）

- **单一职责**：全模块共享数据底座的**唯一真值源**——命令 SPSC（Game→[Audio]）、回写 MPSC（[Audio]→Game）、voice 池（混音态槽 + 提交态摘要）、状态镜像原子发布载体、droppedCommands/underrunCount 计数面、**启动期一次性预分配执行点（MemTag=Audio，AU-ARB-4 方案 C）**。
- **职责边界**：
  - 做：双队列环形存储构建（有界容量，THR-R03 禁无界；Core §2.4 合规载体；MPSC 选型保留扩围理由按详设 §3.1 登记执行）、voice 池 maxVoices 槽位预分配与代际管理（Owner = Audio，[Game] 主控）、混音态/提交态摘要双区布局（跨线程裸引用共享可变混音态结构性禁令 §3.3 的载体落位）、状态镜像原子发布字段（单写多读，Asset Record.state 原子 u8 先例）、计数面（droppedCommands Stats 单一真值源 + underrunCount）、TryPush/排空原语、预分配一次性执行（Tag=Audio 记账，稳态零堆分配 MEM-R05）；
  - 不做：命令语义分派（归 AU-2 提交侧/AU-6 消费侧）、Pinned/结算（归 AU-4）、混音计算（归 AU-5/6）、镜像推进与事件发布编排（归 AU-7）、堆分配策略变体（本叶外任何叶的分配面 = 结构性违规）。
- **详设章节映射**：§3.1 全部、§3.2 预分配与所有权第一/四条、§3.3 禁持条款最后一条（跨线程裸引用禁令载体）、§6 常驻内存 ≤4MB 预算行、§8 并发类前四项用例。
- **依赖**：AU-1（命令 POD 载荷/配置类型）；模块级 Core（SPSC/MPSC 有界队列/MemTag/句柄语义）。**Asset/Profiler 符号零引用**（纯数据底座）。
- **禁止调用清单**：Asset 一切符号；Core EventBus/Zone（事件与打点归 AU-7）；线程创建/join 符号（AU-6）；任何业务语义判断（命令内容不解读，仅搬运与计数）；设备原语符号（AU-6 接缝）。
- **预估业务 C++ 行数**：~260（双队列构建与原语 ~90 + voice 池/代际 ~70 + 镜像原子发布面 ~50 + 计数与预分配 ~50）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AU-4 资源消费与 clip 生命周期（clip_lifecycle）

- **单一职责**：模块对 Asset 的**唯一接缝**——EnsureClipLoaded/ReleaseClip、播放期 Pinned 驱动（首个 Play 入队成功点置位 / 最后 voice 终止 Unpin）、clip 活跃 voice 计数、Busy 前置契约、热重载代际感知、§4.3 异步路径降级计数。
- **职责边界**：
  - 做：EnsureClipLoaded（Load<AudioClip> 异步语义，幂等去重，LoadSync 白名单零登记）、ReleaseClip（引用结算 + Unpin + Busy 前置：活跃 voice >0 拒绝）、Pinned 驱动（Play 成功点 SetPinned(true) 接缝 + 终止归零 Unpin）、活跃计数维护（归 AU-3 voice 池表字段，本叶执行读写时序）、热重载（句柄不变内容换版，代际感知取新内容）、Loading→Play 的 ClipNotReady 降级计数与 Failed 告警计数（GetFailure 原因链可查）；
  - 不做：PCM 解析/读取（归 AU-5/6 只读视图消费）、播放命令入队（归 AU-2）、Asset LRU 驱逐决策与资源销毁权（归 Asset evictor，防双重销毁）、AssetLoaded 事件消费编排（订阅登记归 AU-7，回调用本叶结算逻辑）。
- **详设章节映射**：§2.2 全部、§4.3 异步路径全部、§3.2 PCM 所有权与访问窗口论证、§3.3 禁持条款前三条、§5 表 clip 未 Ready/加载 Failed/ReleaseClip Busy 三行、§8 测试点资源类 + PCM 访问窗口联测项。
- **依赖**：AU-1（ClipHandle/错误码）、AU-3（活跃计数读写）；模块级 Asset（Load/Unpin/SetPinned/LoadState/GetFailure——**唯一 Asset 直连叶**）、Core（Result/Guid/EventBus 消费 AssetLoaded 事件）。
- **禁止调用清单**：Math/混音算式符号（本叶不解算 PCM）；回写/命令队列写侧（AU-3 私有面）；线程符号（AU-6）；LoadSync 任何调用点（ASSET-R02 机读核对项）；Asset Record 内部指针/cpuBlob 指针跨同步点持有（禁持条款，只允许 Guid/ClipHandle/只读 span 载荷）；Asset LRU 驱逐与 Destroy 接口（销毁权归 Asset）。
- **预估业务 C++ 行数**：~230（Ensure/Release + Busy 前置 ~80 + Pinned 驱动与活跃计数 ~70 + 热重载代际感知 ~40 + 降级计数 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AU-5 混音求值核心（mixer_core）

- **单一职责**：**纯函数求值面**——逐 voice 的 PCM 只读读取、速率重采样、音量/淡入淡出增益、空间化衰减求值（声像 + 距离衰减，AU-ARB-6 默认 A 档）、立体声求和累加、主音量 + 输出限幅；输入输出皆值语义，确定性可 golden 对账。
- **职责边界**：
  - 做：重采样（0.25~4.0 速率，SIMD 组织归 internal）、fade 权重推进（单调 + 终态收敛）、空间化求值（Linear/InverseSquare 两模型，SpatialParams 值入值出）、多 voice 求和 + 限幅（振幅守恒，golden 对账）、loop 取模边界（末样本无缝）、单样本 clip/空 clip 边界、确定性混音保证（同命令序列 + 同 clip 集 → 输出逐位一致，§8 确定性项）；
  - 不做：线程与设备回调（归 AU-6）、队列读写（AU-3 私有面，视图由 AU-6 传入）、Pinned/PCM 窗口契约执行（归 AU-4 保证 + AU-6 时序编排）、Zone 打点（MixComputeMs 调用点在 AU-6 周期包裹，本叶纯函数不可观测污染）、underrun 计数（载体在 AU-3，触发在 AU-6）、HRTF/混响/滤波 DSP 链（AU-ARB-6 未决，B 档封口）。
- **详设章节映射**：§4.2 混音执行面逐 voice 求值三步展开、§2.5 ABI"混音求和实现/声像衰减计算/重采样实现"internal 行、§6 单混音周期 ≤2ms 预算与热点函数第一项、§8 测试点"正常"混音/插值类 + "确定性混音"全项。
- **依赖**：AU-1（SpatialParams/AudioStats 字段类型）、AU-3（VoiceMixState 混音态槽位布局）；**线程/队列运行时/Asset/Profiler/EventBus 符号零引用**（纯求值面）。
- **禁止调用清单**：Core 线程与队列运行时符号（本叶无并发概念）；Asset 一切符号（PCM 只读 span 由调用方 AU-6 传入）；Profiler Zone；EventBus；任何堆分配与阻塞锁（**实时硬约束：恒零堆分配零阻塞锁，违者按 underrun 红线追责**；临时仅栈/预分配缓冲，Tag=Audio）；HRTF/混响/压缩器/滤波链实现（AU-ARB-6 封口）；设备原语符号（AU-6）。
- **预估业务 C++ 行数**：~260（重采样 ~80 + 增益/fade ~50 + 空间化求值 ~60 + 求和限幅与边界 ~50 + 确定性辅助 ~20）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AU-6 专用混音线程与设备回调运行时（mixer_runtime）

- **单一职责**：**[Audio] 专用混音线程唯一落位**（AU-ARB-1 路线①）——线程创建与优先级配置（宪法 v1.5 白名单成员 + THR-R06 `src/audio/` 落地面）、设备回调驱动的混音周期循环（Core 音频原语接缝，AU-ARB-2）、命令 SPSC 消费、逐 voice 调 AU-5 求值、回写 MPSC 批量写、underrun/mixLoadPct 更新、设备变更检测与重路由（AU-ARB-8 默认 A 档）、有界排空/join 原语（供 AU-7 关停序调用）。
- **职责边界**：
  - 做：[Audio] 线程 spawn/关停原语（join 有界超时 + 强制终止路径）、每混音周期（mixBufferMs）循环：命令消费（O(命令数)，voice 激活/终止/参数更新）→ 调 AU-5 逐 voice 求值（PCM 只读 span 经 AU-4 保证的 Pinned 窗口）→ 写设备缓冲（Core 原语）→ underrun 计数 + mixLoadPct → 回写批量写、设备变更检测（经 Core 原语回调）→ DeviceLost 重路由（策略细节 internal，AU-ARB-8 未决按默认表述登记）→ 设备状态翻转回写、设备优先级配置（AU-ARB-2 关联登记）、AU-7 关停序所需的有界等待/排空原语暴露；
  - 不做：关停序编排（归 AU-7 lifecycle，本叶仅提供原语——**创建权在 AU-6、关停序在 AU-7 的联动分工为决议口径**）、命令提交与失败语义（归 AU-2）、Pinned 执行（归 AU-4）、镜像发布与事件 Publish（归 AU-3 载体 + AU-7 编排）、混音算式本体（归 AU-5）、Core 音频原语实现（AU-ARB-2 = Core 侧工单，本叶零平台宏零平台代码，DEP-R03）。
- **详设章节映射**：§1.1 驱动关系硬约束第二落点、§4.1 初始化"混音执行面启动"步、§4.2 混音执行面全部、§4.4 关停序"停混音执行面/关闭输出设备"两步（原语供给）、§2.5 internal 行"[Audio] 混音线程内部排程/设备回调驱动模型实现形态/设备重路由策略细节"、§5 表 DeviceLost/underrun 两行、§6 预算表第 1/2 行与风险点③、§8 并发类第 5 项 + 设备拔插压测项。
- **依赖**：AU-1（AudioConfig/错误码）、AU-3（命令消费 + 回写写侧 + underrun 载体）、AU-5（周期求值调用）；模块级 Core（音频输出原语接缝——AU-ARB-2 默认表述、MemTag、Result）。
- **禁止调用清单**：Asset 一切符号（PCM 经 AU-4 窗口保证 + AU-3 载荷 span，直连 = 接缝泄漏）；EventBus Publish（设备事件经回写通道交 AU-7 发布，本叶不触总线）；阻塞锁与稳态堆分配（实时硬约束，仅 lock-free 队列 + 原子计数）；命令提交侧 TryPush 写符号（AU-2 私有面）；平台条件编译（DEP-R03：`src/audio/` 白名单内亦零平台宏，设备访问全经 Core 原语）；重路由策略自定夺（AU-ARB-8 未决，仅默认表述登记面）。
- **预估业务 C++ 行数**：~330（线程 spawn/关停原语与优先级 ~60 + 周期循环编排 ~100 + 命令消费分派 ~70 + 设备缓冲写入与变更检测/重路由 ~60 + underrun/回写批量 ~40）。
- **豁免标注**：无（最接近预算的叶；若精细设计超限，裁剪方向优先 = 设备变更检测/重路由拆为独立 internal 子单元并在 AU-7 统计面挂账，届时再评估，非本层决策）。
- **标记**：【叶子，停止拆分进入精细设计】

### AU-7 模块生命周期与观测（module_lifecycle）

- **单一职责**：模块唯一 Init/Update/Shutdown 入口与观测统计面——Init 装配（设备能力查询/打开 + 预分配转发 + [Audio] 线程启动转发 + 事件注册）、Update（排空回写 + 状态镜像刷新 + 命令确认消费 + 事件 Publish）、Shutdown（**THR-R09 关停序编排**：调 AU-6 有界 join 原语的 lifecycle 落位）、QueryAudioStats、AudioDeviceChanged 发布面、MemTag=Audio 核账。
- **职责边界**：
  - 做：Init（能力查询 → 设备枚举打开经 AU-6 原语接缝（失败 → DeviceOpenFailed → Null 后端静音降级，Err = 状态上报模块不自裁）→ 预分配转发 AU-3 → 混音线程启动转发 AU-6 → RegisterEvent 注册（重名 = App 启动终止工程错误口径）；预算 <20ms）、Update（① 排空 AU-3 回写 MPSC：voice 终止 → 池槽回收代际递增 + 调 AU-4 活跃计数归零 Unpin 结算；设备翻转 → AudioDeviceChanged Publish 入总线（[Any→Game 投递] 同步点语义）；② 状态刷新与命令确认消费——**无批量入队暂存**（R2 P2-1 单一口径）；③ Stats 更新；≤0.1ms 预算）、Shutdown（§4.4 全序编排：停命令断言 → 全 voice 快停入队 → 调 AU-6 有界等待消费完成（join 成功 = 线程退出唯一证明；超时 → Fatal + 进程级终止兜底，不再继续关停序——2026-11-29 收口修订，AU-7 v1.1 口径）→ 停线程 join → 关设备 → AU-4 clip 全量结算 → AU-3 释放预分配 → Tag=Audio 残留自检 Error 不阻塞）、QueryAudioStats（[Any] 镜像 POD 值拷贝）、UpdateMs/MixComputeMs 两 Zone 登记（设施经 Core 边、调用归属 Audio→Profiler 观测边）、漏调 Update DEBUG 断言（回写积压检测）；
  - 不做：每帧播放/混音业务（归 AU-2/5/6）、命令入队（调用点即时，归 AU-2）、Pinned/结算实现（归 AU-4，本叶仅编排调用）、队列/池结构（归 AU-3）、序列化（模块无自有持久化格式，Core §7 schemaId 零新增——仅登记口径）。
- **详设章节映射**：§2.1 全部、§4.1 全部、§4.2 Game 侧三步展开、§4.4 全部、§2.4 观测面（Stats/打点/事件/错误码段登记口径）、§5 表 Init 两行 + App 漏调 Update 行、§6 Update 预算行、§7 无持久化口径、§8 合规类（MemTag 仅 Tag=Audio / Zone 仅 2 处 / 线程创建合规机读核对核账点）。
- **依赖**：AU-1（Stats/事件载荷/错误码）、AU-2（Shutdown 全 voice 快停命令面）、AU-3（排空/镜像刷新/预分配与释放调用）、AU-4（Update① 结算 + Shutdown clip 全量结算）、AU-5（MixComputeMs Zone 语义登记）、AU-6（Init 线程启动转发 + 关停序有界 join 原语调用）；模块级 Core（EventBus/FrameTime/MemTag/Zone 原语）、Profiler（观测边打点调用）。
- **禁止调用清单**：帧内业务实现符号（AU-2 提交侧/AU-5 算式/AU-6 周期循环私有面——本叶无混音无提交逻辑）；Asset 一切符号（经 AU-4 接缝）；平台条件编译与设备直接访问（全经 AU-6 原语接缝）；线程 spawn/join 直接调用（创建权唯一在 AU-6，本叶仅调其暴露的生命周期原语）；LoadSync（ASSET-R02）；Scene/Renderer 一切符号（DEP-R11）。
- **预估业务 C++ 行数**：~280（Init 装配链 ~80 + Update 排空/镜像/事件/Stats ~90 + Shutdown 关停序编排 ~70 + 核账/断言/Zone 登记 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

---

## 4. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 叶子预估行数 ≤500 | ✅ 200 / 240 / 260 / 230 / 260 / 330 / 280 |
| 是否需要 split_L2 | ❌ 不需要（最大叶 330 行） |
| 循环依赖 | ✅ 无：层内边集 = {AU-2→AU-1, AU-2→AU-3, AU-2→AU-4, AU-3→AU-1, AU-4→AU-1, AU-4→AU-3, AU-5→AU-1, AU-5→AU-3, AU-6→AU-1, AU-6→AU-3, AU-6→AU-5, AU-7→AU-1, AU-7→AU-2, AU-7→AU-3, AU-7→AU-4, AU-7→AU-5, AU-7→AU-6}（记法 A→B = A 依赖 B），全部单向无环；AU-1 纯契约底座零层内出边；模块级依赖全部落在 global_deps v1.4 允许集合 [core, asset, profiler] 内 |
| 依赖接缝唯一性 | ✅ Asset 唯一接缝 = AU-4（其余六叶禁止清单均封 Asset 符号，AU-5/AU-6 经只读 span 消费 PCM 不触 Asset 符号）；Core 音频原语唯一接缝 = AU-6（DEP-R03：全目录零平台宏）；线程创建唯一落位 = AU-6（AU-2/3/4/5/7 禁止清单封线程符号）；Init/Update/Shutdown 唯一入口 = AU-7；预分配唯一执行点 = AU-3（MemTag=Audio） |
| 豁免项 | 无【拆分豁免，待仲裁】标记——模块强内聚点（调用点即时 TryPush 单一口径、双队列+池数据底座、设备回调驱动循环）均可压至 500 行内，无需豁免 |
| 决议落实 | AU-ARB-1 路线① → 线程创建权落位 AU-6 + 关停序 lifecycle 落位 AU-7（AU-6 供有界 join 原语）+ 设备回调驱动循环唯一在 AU-6，方案 B/C 零落位；AU-ARB-4 方案 C → MemTag=Audio 落位段（§2）+ 预分配执行点 AU-3 + AU-5 实时零分配硬约束 + AU-7 核账面；AU-ARB-2 → Core 原语接缝按默认表述登记于 AU-6，零平台宏封口；AU-ARB-8 → 默认 A 档重路由表述登记于 AU-6；AU-ARB-6 → A 档空间化落位 AU-5，B 档封口 |
| 未决议工单影响 | AU-ARB-2/3/6/7/8/9/10（Core 原语/clip 形态登记名/空间化深度/流式/重路由/总线深度/音源归属）均为叶内实现口径工单，不改变叶边界，落定后叶内修订；AU-ARB-5 为文档批处理项（Core §2.2 分段表 + engine_rules.yaml error_segments 回填 0x000D），非本层产出 |
| 详设文档改动 | 未修改 |
| API/时序/代码 | 未设计（仅职责边界、依赖接缝与禁止清单，符合拆分约束） |
| R2 P2-1 单一口径落位 | ✅ 调用点即时 TryPush = AU-2（Play/Stop/Set* 各调用点 O(1) 入队）；Update 无批量入队暂存 = AU-7 仅状态刷新与命令确认消费；失败语义类别分派 = AU-2 执行；droppedCommands Stats 单一真值源 = AU-3 计数载体 + AU-2 触发 + AU-7 面板出口 |
| 设备回调与帧循环解耦 | ✅ 解耦接缝 = AU-3 双队列；回调驱动循环 = AU-6（与帧边界无绑定）；Game 掉帧不断流约束在此闭合；AU-7 Update 仅排空回写（THR-R08 不等待混音侧） |
| 越界风险点提示 | AU-6 为最可能超限叶（线程 + 循环 + 命令消费 + 设备面），已预留裁剪方向（重路由拆 internal 子单元）；AU-7 Update① 若超限，裁剪方向 = 结算编排出调用下沉 AU-3 原语 |

**待办**：本文档 v1.0 提交 engine-architecture-guardian 校验（依赖方向、循环依赖、粒度合理性）；通过后七叶进入 module-designer 精细设计。精细设计必落项：① AU-2 调用点即时 TryPush 与失败语义类别分派的单一口径执行（机读可核）；② AU-3 预分配一次性执行与 Tag=Audio 记账（稳态零堆分配探针）+ 状态镜像原子发布单写多读合规；③ AU-4 LoadSync 零调用点与禁跨同步点持指针（机读扫描项）；④ AU-5 恒零分配零阻塞锁断言 + 确定性混音 golden 逐位一致；⑤ AU-6 [Audio] 线程创建合规（宪法 v1.5 白名单 + THR-R06 `src/audio/` 机读核对）与有界 join/强制终止双路径；⑥ AU-7 关停序全步编排与 MemTag=Audio 残留自检、Zone 仅 2 处审计。
