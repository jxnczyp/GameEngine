# Animation 叶子详设：AN-1 组件契约与播放原语（playback_primitives）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[animation_module_detailed_design.md](../animation_module_detailed_design.md) v1.2 §2.1 全部 / §2.5 错误码段 / §2.6 ABI 总表组件与签名行 / §3.1 / §3.4 第一条 · [Core](../core_module_detailed_design.md) §2.2（错误码分段登记表，0x000B Animation 段权威登记位置）
> 拆分引用：[split_L1.md](split_L1.md) §3 AN-1 行 + §2 层内依赖记法（AN-1 为契约底座，零层内出边）
> 宪法锚点：ECS-R02（组件纯 POD）/ ECS-R05/R06 / API-R04/R05/R06 / THR-R01 / MEM-R01/R05 · MemTag 引用：宪法 v1.5 / MemTag v1.2（20 值枚举，`mem_tag_enum` 第 12 值 = Animation）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈280 行（**≤500 达标，零豁免**）
> 决议内化（MODULE-BATCH-ARB11-19，归档 [MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)）：**AN-ARB-1 = 方案 A**（PoseOutput 固定容量内联组件，MAX_POSE_BONES=128，本叶为载体常量与布局唯一定义点）；**AN-ARB-6 = 方案 A**（根运动 v1 不做，仅本叶 API 预留位注释占位，零签名参数、零实现）；**AN-ARB-9 = 方案 A**（仅播放原语 + 双 clip CrossFade，本叶为混合深度边界落地面）；**AN-ARB-3 = 方案 C**（MemTag=Animation，本叶为零分配面，约定引用见 §3）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，提交 engine-architecture-guardian 叶子评审；§9 含新登记工单 AN-LEAF-1（waiting-arbitration 候选） |
| guardian 叶子评审 | 评审通过 | 新模块第一批叶子评审（2026-11-29，归档 MODULE1-LEAF-RELEASE.md）：无硬违规，叶内 internal 权衡（AN1-2/AN1-3）放行；AN-LEAF-1 已判定=A（归档 AN-LEAF-1.md）——文档级回填 = 批处理 BP-3/BP-4（§9 改标 + 默认表述转正式口径，本批回填，未冻结落卷） |

---

## 1. 模块定位与边界

### 1.1 单一职责

Animation 层内**唯一类型定义点与播放控制面**：三 POD 组件类型（SkeletonRef / AnimPlayerState / PoseOutput）与 MAX_POSE_BONES 常量的权威定义；播放原语 Play/Stop/CrossFade/SetSpeed/SetNormalizedTime/GetPlaybackInfo 的 O(1) 状态翻转实现；错误码 Animation 段（0x000B_xxxx）映射定义；根运动 API 预留位（注释占位）。

### 1.2 做什么 / 不做什么

- **做**：
  - 组件 POD 定义（v1-frozen 布局；PoseOutput 载体形态 = AN-ARB-1 方案 A 固定容量内联 128 骨，唯一权威，方案 B/C 已排除留档）；
  - 播放原语实现：仅翻转 AnimPlayerState，**不触骨骼数据、不做 clip 资源结算**（Retain/Unpin 归 AN-2，Play 仅记录待绑定 Guid 对，同步点批量结算不在本叶）；失败表达统一 `Result<void>`（顶层 R2 建-2 口径）；
  - GetPlaybackInfo 只读查询（无失败路径）；
  - 错误码 0x000B_0001/0002/0003 映射定义（EntityInvalid 复用 Core 通用段；段登记权威位置 = Core §2.2，回填批处理 = AN-ARB-8，非本叶产出）；
  - 根运动预留位：注释性占位（AN-ARB-6 方案 A——v1 不做、不实现、无根运动语义，签名面零根运动参数；消费方按局部姿态自行处理位移归属）；
  - 混合深度边界落地（AN-ARB-9 方案 A）：仅播放原语 + 双 clip CrossFade；CrossFade 的 A/B 双态内联于 AnimPlayerState（无混合节点池）。
- **不做**：clip 资源加载/结算/Pinned（AN-2）；采样求值与 PoseOutput 写（AN-4）；曲线插值算法本体（AN-3）；组件类型注册/序列化钩子/Zone 登记（AN-5）；状态机/蓝图/混合树/1D 混合/加法混合原语（AN-ARB-9 方案 A 禁止，归游戏逻辑与 Editor，Editor/App 经播放原语在上层自行构建状态逻辑）；根运动任何实现（AN-ARB-6 方案 A）。

### 1.3 允许依赖

- 层内：**零出边**（纯契约底座；AN-2/AN-3/AN-4/AN-5 单向依赖本叶，split_L1 §2 边集）；
- 模块级（均落在 global_deps v1.4 `animation: [core, math, asset, ecs, profiler]` 允许集合内）：Core（Result/Handle/Entity/EntityInvalid 通用错误段）、Math（Vec3/Quat 值类型）、ECS（Entity/World 组件访问授权模型，E-ARB-5 方案 A）。

### 1.4 禁止依赖 / 禁止调用清单

- **Asset 全部符号**（结算归 AN-2；本叶 Asset 引用零登记）；
- **Profiler 符号**（本叶无打点路径）；
- AN-2/AN-3/AN-4 任何私有符号（采样/求值/结算实现面）；
- Scene/Renderer/Physics/Audio/UI/Network/Navigation/Streaming/Editor/App 一切符号（DEP-R01：未登记边即违规）；
- **PoseOutput 写**：本叶不提供任何 PoseOutput 写 API（全模块唯一写路径在 AN-4 采样系统上下文，§3.4 结构性禁令）；
- 状态机/混合树/1D 混合/加法混合原语实现（AN-ARB-9 方案 A 禁止清单）；
- 根运动任何实现（AN-ARB-6 方案 A，仅注释占位）；
- 稳态路径堆分配（MEM-R05；本叶设计为零分配面）。

---

## 2. 对外公开 API 契约

> 本叶承载模块对外公开面的一部分（顶层 §2.1 播放控制组），同时是层内契约头唯一定义点（组件类型被 AN-2/AN-3/AN-4/AN-5 消费）。零实现代码，签名级契约。
> **线程约束总口径（THR-R01）**：播放控制 [Game]；只读查询 [Any]；跨线程调用未标注 [Any] 的接口一律经消息队列投递至 Game 线程帧内执行，本叶不提供任何线程安全内联版本。

### 2.1 组件值类型契约（v1-frozen 布局）

```
const MAX_POSE_BONES = 128        // 编译期常量；AN-ARB-1 方案 A 载体权威；调整须回归 §6 chunk 占用矩阵

type SkeletonRef {                // [Game] 写 / [Any] 读（ECS Get 授权模型）
  skeletonGuid: Guid              // 骨骼定义资源引用（ASSET-R01，禁路径引用）；
                                  // 资源化形态 = AN-ARB-2 waiting-arbitration，默认表述=并入 .kanim 扩展字段
  boneCount: u16                  // ≤ MAX_POSE_BONES
  clipGuid: Guid                  // 绑定资产清单入口（首个默认 clip，可为 Null）
}

type AnimPlayerState {            // [Game] 写 / [Any] 读
  activeClipGuid: Guid            // 主激活 clip
  fadeClipGuid: Guid              // 交叉淡化目标 clip（fade 期间有效，否则 Null）
  timeSec: f32                    // 主 clip 播放时间（推进方 = AN-4 采样系统）
  fadeTimeSec: f32                // 淡化已进行时长
  fadeDuration: f32               // 淡化总时长
  speed: f32                      // ≤0 = 暂停/倒放语义（合法）
  loop: bool
  playing: bool
  weightA: f32                    // A/B 混合权重（CrossFade 期间 1→0，推进方 = AN-4）
}

type PoseOutput {                 // 写授权唯一在 AN-4 采样系统上下文（GetMutable）/ [Any] 读
  boneCount: u16                  // 与 SkeletonRef.boneCount 一致（校验契约）
  localPose: FixedArray<MAX_POSE_BONES> of BoneLocalPose
}   // 语义 = 骨骼局部姿态（相对父骨）；级联归属 = AN-ARB-7 waiting-arbitration（默认消费方做）
   // 128 骨 ≈ 5.1KB/实体（16KB chunk ≈3 实体/chunk）；载体 = AN-ARB-1 方案 A 固定容量内联，唯一权威

type BoneLocalPose { quat: Quat; pos: Vec3; scale: Vec3 }   // 16B+12B+12B = 40B/骨

type PlaybackInfo { playing: bool; normalizedT: f32; fading: bool; weightA: f32 }
                                  // 字段集 v1-evolving（扩展只增）；结构本体随 GetPlaybackInfo 返回
```

### 2.2 播放原语签名（v1-frozen 签名面）

```
fn Play(World&, Entity, clipGuid: Guid) -> Result<void>
  // [Game]；O(1) 状态翻转 + 待绑定 Guid 对记录；不触骨骼数据；
  // clip 资源结算（Retain）在同步点经 AN-2 → Asset SubmitRefDeltas 批量提交，本 API 无 IO 阻塞；
  // clip 未 Ready → Result{ClipNotReady, 0x000B_0001}（就绪判定数据通路 = AN-2.IsClipReady 经
  //   AN-5 装配期注入 = 正式机制——AN-LEAF-1 已判定=A（2026-11-29，guardian 判定，归档 AN-LEAF-1.md），
  //   本叶静态边集不变，见批处理 BP-3/BP-4）；
  // 实体无 AnimPlayerState → Result{PlayerNotFound, 0x000B_0003}；
  // 实体无效 → Result{EntityInvalid}（复用 Core 通用段）
fn Stop(World&, Entity) -> Result<void>
  // [Game]；O(1)；姿态保持末帧（PoseOutput 不清零——由 AN-4 停止推进而非擦除）；
  // Pinned 解除经 AN-2 帧末结算（本叶不直接触 Asset）
fn CrossFade(World&, Entity, toClip: Guid, durationSec: f32) -> Result<void>
  // [Game]；O(1) 写入双激活位（activeClipGuid 保持、fadeClipGuid=toClip）与 fadeDuration；
  // durationSec ≤ 0 → Result{InvalidParam}（复用 Core 通用段，非法参数不静默钳位）；
  // 混合深度边界 = AN-ARB-9 方案 A：仅双 clip CrossFade，无多轨/树语义
fn SetSpeed(World&, Entity, speed: f32) -> Result<void>
  // [Game]；speed ≤ 0 视为暂停/倒放语义（合法值，不报错）；任何 f32 接受
fn SetNormalizedTime(World&, Entity, t01: f32) -> Result<void>
  // [Game]；t 钳位 [0,1]（合法钳位语义，非错误）
fn GetPlaybackInfo(World&, Entity) -> PlaybackInfo
  // [Any]；只读 POD 查询（ECS Get 授权模型，E-ARB-5 方案 A）；无失败路径；
  // 实体无播放器组件 → 全零/未播放缺省值（不报错，安全返回口径 = 顶层 §8 异常行）
```

- **失败表达统一口径**：可失败播放 API（Play/Stop/CrossFade/SetSpeed/SetNormalizedTime）一律 `Result<void>`，错误码经 `Result.code` 携带，失败上下文经 `MakeErr` 走 Log（API-R04 错误不静默）；GetPlaybackInfo 为无失败路径只读查询。
- **错误码映射定义（0x000B Animation 段）**：

```
0x000B_0001 ClipNotReady      // clip 未 Ready 即 Play（非 Fatal，降级见 §5）
0x000B_0002 SkeletonMismatch  // clip 骨骼集与 SkeletonRef 不匹配（抛出点在 AN-2 校验链/AN-4 求值链，本叶仅定义映射）
0x000B_0003 PlayerNotFound    // 实体无 AnimPlayerState 即调用播放 API
// EntityInvalid/InvalidParam/NotFound 等通用错误复用 Core 通用段 0x0001
// 段登记权威位置 = Core §2.2 错误码分段登记表（衔接 App 0x000A 之后）；
// rules/engine_rules.yaml error_segments 回填 = AN-ARB-8 文档批处理项（非裁决项，未随本批回填）
```

- **根运动预留位（AN-ARB-6 方案 A，注释性占位）**：本契约头内以注释占位登记——"根运动提取/Apply 预留位：v1 不做、不实现、无根运动语义；签名面零根运动参数；消费方按局部姿态自行处理位移归属；未来纳入须职责边界修订人工确认扩权"。**零签名、零 API、零字段**。
- **ABI 稳定标记**：三组件布局 + 六播放原语签名 = **v1-frozen**（含 R2 建-2 Result<void> 一致性修订）；PlaybackInfo 字段集 = v1-evolving（只增）；错误码 0x000B 子表 = v1-evolving（只增）；AnimPlayerState 内部字段排列 = internal（布局尺寸 v1-frozen，字段重排不构成契约）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：三组件均为 POD 值语义，驻留 ECS chunk，所有权归 ECS Archetype 存储（ECS-R01 chunk 宿主权威口径；chunk 存储记账归 Tag=ECS 宿主口径，不重复记账）；本模块经系统读写集授权访问，无模块自有长生命周期实体对象。
- **MemTag 落位（AN-ARB-3 方案 C）**：本叶为**零分配面**（组件驻留 chunk、播放原语纯状态翻转）；若未来出现本叶自有分配点，一律 Tag=Animation 记账（宪法 v1.5 / MemTag v1.2，20 值枚举第 12 值；ARB-D06 枚举递增通道产物）。合规扫描以 AN-5 观测面核账。
- **指针/引用约束（结构性禁令，顶层 §3.4 落位）**：
  - 组件内禁任何裸指针/引用/unique_ptr（ECS-R02，[AUTO] 扫描；对外引用一律 Guid/句柄，API-R06）；
  - 无姿态池/快照共享形态（AN-ARB-1 方案 A 落定：PoseOutput 固定容量内联组件为唯一权威载体）；
  - 无混合节点池（AN-ARB-9 方案 A：CrossFade 双态内联 AnimPlayerState）；
  - 无根运动数据字段（AN-ARB-6 方案 A）。
- **生命周期**：组件随 archetype 创建/销毁；AnimPlayerState 播放器态与实体生命周期一致；实体销毁时播放中的 Pinned 漏项由 AN-2 帧末对账兜底（本叶无对账职责）。

---

## 4. 关键时序流程

- **类型供给时序（初始化期，[Game]）**：本叶仅提供三组件的类型描述与布局常量；组件类型全局注册（ECS-R06）、序列化钩子登记、采样系统注册均由 AN-5 编排调用（重名/ID 冲突 = App 启动终止，ECS §5 工程错误口径）。
- **Play 调用时序（[Game] 帧内）**：调用方（Game 逻辑层）→ Play：校验实体/播放器组件（PlayerNotFound/EntityInvalid）→ 就绪判定（数据通路 = AN-2.IsClipReady 经 AN-5 装配期注入——AN-LEAF-1 已判定=A，装配期注入=正式机制）→ 未 Ready 返回 ClipNotReady（播放器态保持空闲，不排队）→ 翻转 AnimPlayerState（activeClipGuid/playing/待绑定 Guid 对）→ 返回 OK。**clip 结算延迟至同步点**：AN-2 在同步点经 Asset SubmitRefDeltas 批量提交 Retain。
- **CrossFade 时序**：写入 fadeClipGuid + fadeDuration（weightA 保持当前值）→ AN-4 采样系统逐帧推进 fadeTimeSec/weightA（1→0 单调）→ 终态收敛（weightA=0，activeClipGuid=toClip，fadeClipGuid 清 Null）——状态翻转点事件发布归 AN-4。
- **Stop 时序**：playing=false；姿态保持末帧（PoseOutput 不擦除）；Pinned 解除归 AN-2 结算链。
- **每帧交界（与 AN-4）**：本叶只产/改播放器状态；AN-4 采样系统读 SkeletonRef+AnimPlayerState、写 PoseOutput（唯一写路径）；本叶与 AN-4 之间无调用（纯数据交界，经 ECS 组件）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| clip 未 Ready（Loading 中 Play） | Result{ClipNotReady, 0x000B_0001}；播放器态保持空闲 | 上层可稍后重试；不排队、不阻塞主线程；不自动接续（顶层 §4.3 口径） |
| 实体无播放器组件 / 实体无效 | Result{PlayerNotFound} / Result{EntityInvalid}（Core 通用段） | 不崩溃；开发期 DEBUG 告警计数 |
| CrossFade durationSec ≤ 0 | Result{InvalidParam}（Core 通用段） | 不静默钳位（非法参数显式失败，区别于 SetNormalizedTime 合法钳位） |
| boneCount 超 MAX_POSE_BONES | 钳位至上限 + 告警计数（登记点在组件装配/校验链，AN-2/AN-4 消费侧执行） | 不崩溃；上限=编译期常量，调整须回归 §6 chunk 矩阵 |
| PoseOutput 外部写企图 | 本叶无写 API 提供面（结构性封口）；启动期 ECS-R05 读写集校验兜底（漏声明 = App 终止） | 工程错误，不静默放行 |
| 播放 API 调用于非 Game 线程 | THR-R01：未标注 [Any] 接口经消息队列投递至 Game 帧执行；直接调用 = Debug 断言 | 机读扫描项（[Game] 标注符号的跨线程直调检测） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 播放原语单调用 | O(1)，≤1µs（不含就绪判定链路） | 纯状态翻转；无堆分配 |
| GetPlaybackInfo | O(1)，[Any] 无锁读 | 高频面板/调试路径 |
| 组件 chunk 占用 | PoseOutput 128 骨 ≈5.1KB/实体（16KB chunk ≈3 实体/chunk） | AN-ARB-1 方案 A 落定后为已接受设计代价；蒙皮 archetype 隔离为设计约束（非缺陷） |
| 稳态堆分配 | 0/帧（本叶零分配面；若有分配一律 Tag=Animation） | MEM-R05 |
| 热点 | 无（播放原语为低频控制路径；本叶不在每帧热路径上——每帧推进归 AN-4） | — |
| 压测 | 播放原语不设独立压测项；随 AN-4 采样链路整体压测（顶层 §6 压测验收） | — |

---

## 7. 序列化/持久化规则

- 本叶**无自有持久化格式**；组件序列化由 Scene 经 ComponentSerializerHooks 遍历（ECS §7 契约）；
- 字段清单：SkeletonRef / AnimPlayerState 全字段登记（schemaId 沿用 Scene 0x0003；登记动作归 AN-5）；**PoseOutput 不序列化**（每帧派生数据，非持久状态）；
- 组件字段演进：新增字段 = Scene schema 小版本；废弃走迁移器（Scene 职责），本叶只更新字段清单定义（同 Renderer §7 口径）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Play→playing=true 且 activeClipGuid 置位（待绑定 Guid 对记录）；Stop→末帧保持（PoseOutput 不擦除）；SetSpeed 负值接受（倒放语义）；SetNormalizedTime [0,1] 内直通；GetPlaybackInfo 字段与 AnimPlayerState 一致性 |
| 边界 | boneCount=0/1/MAX_POSE_BONES；超限钳位告警；Null clipGuid 的 Play；CrossFade durationSec=0/负值拒绝；speed=0 暂停语义；双 clip 同 Guid 自交叉淡化（activeClipGuid==fadeClipGuid）；weightA 初始=1 |
| 异常 | ClipNotReady 全链（Loading→Ready→Play 与 Loading→Failed 两分支）；PlayerNotFound；EntityInvalid；GetPlaybackInfo 对无播放器实体安全返回缺省值；CrossFade 后重复 CrossFade 的覆盖语义（fadeClipGuid 重置） |
| 并发 | [Any] GetPlaybackInfo 与 [Game] 播放原语并发无数据竞争（POD 读 + Game 单写者）；THR-R01：[Game] 接口跨线程直调断言触发；[Any] 只读与采样系统写（AN-4）并发授权模型用例 |
| 合规 | 组件 POD 裸指针扫描（ECS-R02 [AUTO]）；Asset 符号零引用扫描（本叶禁清单）；PoseOutput 写 API 零提供面扫描；状态机/混合树/1D/加法混合符号零引用（AN-ARB-9 禁清单扫描）；根运动签名/字段/实现零引用（AN-ARB-6 禁清单扫描）；MemTag 记账仅 Tag=Animation（本叶预期零分配点） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| AN-LEAF-1 | **【已判定=A（2026-11-29，guardian 判定，归档 AN-LEAF-1.md）】判定结论：AN-5 装配期注入 AN-2.IsClipReady，层内边集零改动；注入机制选型（函数指针 vs 索引表等实现形态）维持 AN5-1 同族 internal 权衡，不升仲裁。**历史登记原文保留可追溯——播放控制就绪判定数据通路冲突：顶层详设 §4.3 要求 Play 在 clip Loading 期间同步返回 ClipNotReady，但 split_L1 §2 层内边集中 AN-1 为纯契约底座（零层内出边、Asset 符号零引用），AN-1 无就绪状态数据通路——详设契约与拆分边集存在结构性冲突 | **历史候选 A/B/C 原文保留**：A=就绪查询面注入：AN-2 提供模块内就绪查询（IsClipReady 类只读面），AN-5 在 Init 装配期注入 AN-1（回调/函数对象面），静态层内边集不变（逻辑依赖经 AN-5 装配面登记留痕）；B=新增层内边 AN-1→AN-2（须修订 split_L1 §2 边集，随 split 工单重审）；C=Play 零就绪检查，ClipNotReady 改由 AN-4 采样链兜底产出（触碰顶层 §4.3 契约语义，须顶层详设修订） | AN-1/AN-2/AN-5 三叶接缝、顶层 §4.3 契约面、split_L1 边集 | **已判定=A（批处理 BP-3，2026-11-29）**：B 违 DEP-R01（层内双向依赖环）排除；C 触顶层 §4.3 v1-frozen 契约面须 ARB-D06，排除（判定依据三条见归档 AN-LEAF-1.md §4） |
| AN1-2 | PlaybackInfo 获取形态：组件直读聚合（当前，ECS Get 授权模型零拷贝）vs 独立快照结构返回 | A=直读聚合（零分配、零拷贝，与 E-ARB-5 授权模型一致）；B=快照结构（跨帧快照能力，超出现语义需求且引入一致性窗口） | 面板/调试消费方 | 倾向 A |
| AN1-3 | 错误码 0x000B 子表常量定义位置：本叶契约头（当前）vs 集中至 Core 错误码头 | A=本叶定义（模块自治，Core §2.2 仅登记段）；B=Core 集中定义（单点，但 Core 需感知 Animation 具名错误，违依赖方向） | Core §2.2 段登记、AN-2/AN-4 消费 | 倾向 A（B 存在 Core→Animation 反向感知嫌疑，登记留档备查） |

> 沿用上位工单（本叶关联，维持原登记口径，不重复展开）：AN-ARB-2（骨骼定义资源形态，waiting-arbitration——影响 SkeletonRef.skeletonGuid 语义表述）、AN-ARB-8（0x000B 段回填 Core §2.2 + engine_rules.yaml，文档批处理项）。
