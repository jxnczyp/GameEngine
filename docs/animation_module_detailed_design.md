# Animation 模块详细设计

> 文档版本：v1.2（2026-11-28）　评审状态：**R2 通过（修订核销）+ ⑪~⑲批次决议回填完成**（决议归档：[MODULE-BATCH-ARB11-19](arbitration_records/MODULE-BATCH-ARB11-19.md)）
> 模块定性：**L2 顶层复合模块**（受人工执行令跳过 outline 阶段直接产出顶层详设；后续经 module-splitter 拆分 ≤500 行叶子，叶子走标准闸门）
> 上位文档：[03 宪法](03_constitution.md)（API-R01/R05/R06、ECS-R02/R05、THR-R02 v2）· [01 模块 DAG](01_modules_dag.md) §3.1/§3.2/§5 · [04 运行时模型](04_memory_thread_gpu.md) §2 · [06 性能红线](06_performance_redlines.md)
> 公共类型引用：Handle/Result/JobHandle/EventBus/FrameTime（[Core](core_module_detailed_design.md)）；Vec3/Quat/Slerp 短弧语义（[Math](math_module_detailed_design.md)）；Guid/AssetHandle/LoadFlags/LoadState（[Asset](asset_module_detailed_design.md)）；Entity/World/Query/System/GetMutable（[ECS](ecs_module_detailed_design.md)）。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | 待评审 | 2026-11-28 生成，提交 engine-architecture-guardian 评审（§9 工单 AN-ARB-1~9 随评审提取） |
| R2 | **通过**（修订核销） | engine-architecture-guardian R1 评审结论=**通过**；R2 轮逐条核销 P2×3（P2-1 §4.2 采样系统时序位置对齐 ECS §4.2 权威流水线；P2-2 错误码段登记位置改指 Core §2.2；P2-3 资源形态命名统一为 Asset 登记名 AnimationClip）+ 建议项×3（建-1 AN-ARB-5 关联修正并降为可对标工单；建-2 §2.1 播放控制失败表达统一 Result<void>；建-3 §2.5 打点双通道边归属口径说明）。评审方：engine-architecture-guardian |
| R3 | **⑪~⑲批次决议回填** | 2026-11-28 module-designer 执行工单包 ⑪~⑲ 决议回填（决议归档 = MODULE-BATCH-ARB11-19；宪法 v1.5 由并行任务落地——MemTag v1.2 九新 Tag、THR-R06 allowed_dirs 三增补）：**AN-ARB-1 = 方案 A**（PoseOutput 固定容量内联组件 128 骨骼落定）、**AN-ARB-3 = 方案 C**（MemTag=Animation，MemTag v1.2 枚举递增落定）、**AN-ARB-6 = 方案 A**（v1 不做根运动，仅留 API 预留位落定）、**AN-ARB-9 = 方案 A**（v1 仅播放原语+双 clip CrossFade 落定）；正文口径同步修订（§1.2/§2.1/§3.1/§3.4/§6/§9）。AN-ARB-2/4/5/7/8 口径零改动 |

---

## 1. 模块定位与边界

### 1.1 单一职责

骨骼/关键帧动画的**采样与播放**（01 §2 职责一句话）：消费 ECS 骨骼/播放器组件数据与 Asset 动画资源（.kanim），执行关键帧轨道求值与播放状态推进，**输出姿态数据写入 ECS 组件供上层消费**。Animation 是"动画资源 + 播放状态 → 每帧姿态"的求值器，定位为 01 §3.2 第 6 条所述 ECS+Asset **双消费**模块——数据**拉取不推送**（读组件与资源，写回姿态组件；不感知任何消费方身份）。

### 1.2 明确不做什么（边界裁剪）

- 不做**渲染提交、不驱动渲染**（01 §2 职责口径；姿态经 ECS 数据拉取通道由 Renderer/Editor 自行提取，本模块不产 RenderView、不触碰渲染数据面）；
- 不做**动画状态机/蓝图/混合树图编辑**（属于游戏逻辑与 Editor 领域；本模块仅提供播放原语：播放/停止/交叉淡化/速率/时间控制——**混合深度边界已落定 = AN-ARB-9 方案 A**（仅播放原语+双 clip CrossFade；1D 混合/加法混合原语 v1 不做，禁止自行实现））；
- 不做**动画资源格式定义与解码**（.kanim 格式、导入器、迁移器归 Asset，schemaId 0x0002_0004，Asset 详设 §7 登记表；本模块只消费 Ready 后的轨道数据）；
- 不做**骨骼定义资源的归属决策**（骨骼层级数据的资源化形态 = AN-ARB-2，落定前按 §2.3 默认表述）；
- 不做**根运动提取与Apply**（**已落定 = AN-ARB-6 方案 A**：v1 不做，仅留 API 预留位不实现；未来纳入须职责边界修订人工确认扩权）；
- 不做**IK/物理驱动动画**（与 Physics 无依赖边；锚定/两脚 IK 等后期项须新增边走仲裁，本设计不预设）；
- 不做**GPU 蒙皮**（蒙皮矩阵在 GPU 的计算属 Renderer/RAHI 面；CPU 侧骨骼级联归属 = AN-ARB-7，本模块对消费方不可见）；
- 不反向依赖 scene/renderer（Animation→Scene/Renderer 未登记于 01 §3.1 边清单 = DEP-R01 违规；DEP-R11 同族口径——领域模块禁反向依赖 scene/renderer——的字面条目为 audio/navigation/localization，Animation 禁边由 DEP-R01 未登记即违规兜底，双保险口径在此显式声明）。

### 1.3 依赖上下（对照 DAG）

- **本模块依赖**（DAG 权威边，禁止增删，01 §3.1）：Core、Math、Asset、ECS（`Animation → [Core, Math, Asset, ECS]`）；另有**显式允许观测边** `Animation → Profiler`（低侵入打点，业务→Profiler 12 条边之一，01 §3.1）；
- **允许依赖本模块**：Editor、App（顶层汇聚层，Editor 边为 2026-11-28 新增三条之一）；
- **禁止的跨模块调用**：Animation 调用 Scene/Renderer/Physics/Audio/UI/Network/Navigation/Streaming/Editor（均无登记边）；ECS/Asset 不得感知 Animation（下层禁反向，DEP-R02）；姿态消费方（Renderer 等）不得 include Animation 头——姿态全部经 ECS 组件数据拉取（API-R05 通道 1），消费方只见组件类型；
- 组件类型注册归属：骨骼/播放器/姿态组件类型由**本模块**在初始化期注册（ECS-R06 全局注册），但不要求 Scene 认识它们；组件序列化钩子清单提供给 Scene（同 Renderer §7 口径）。

---

## 2. 对外 API 契约

> 线程标注总口径：播放控制 [Game]；查询/统计 [Any]（只读 POD 经 ECS Get 授权模型，E-ARB-5 方案 A）；采样执行默认 [Game]（S2 同步点后 RunSystems(PreRender) 系统内；Job 并行 = AN-ARB-4，落定前不预设）；初始化/资源生命周期 [Game]。跨线程调用未标注接口需走消息队列（THR-R01）。
> ABI 档位：组件布局与播放原语签名 / 姿态输出契约 **v1-frozen**；采样参数结构 / 观测统计 / 事件载荷 **v1-evolving**。

### 2.1 组件类型与播放控制（v1-frozen 组件布局 / v1-evolving 扩展字段）

```
// 组件均为纯数据 POD（ECS-R02：禁裸指针/引用/unique_ptr；对外引用一律句柄/GUID）
type SkeletonRef {                                   // [Game] 写 / [Any 只读]
  skeletonGuid: Guid                                 // 骨骼定义资源引用（ASSET-R01，禁路径引用）
  boneCount: u16                                     // ≤ MAX_POSE_BONES（编译期上限，默认 128）
  clipGuid: Guid                                     // 绑定资产清单入口（首个默认 clip，可为 Null）
}
type AnimPlayerState {                               // [Game] 写 / [Any 只读]
  activeClipGuid: Guid;  fadeClipGuid: Guid          // 交叉淡化双激活位（fade 时有效）
  timeSec: f32;  fadeTimeSec: f32;  fadeDuration: f32
  speed: f32;  loop: bool;  playing: bool
  weightA: f32                                       // A/B 混合权重（CrossFade 期间 1→0）
}
type PoseOutput {                                    // [Game]（采样系统授权写）/ [Any 只读]
  boneCount: u16                                     // 与 SkeletonRef.boneCount 一致（校验契约）
  localPose: FixedArray<MAX_POSE_BONES> of BoneLocalPose
}  // BoneLocalPose = { quat: Quat(16B); pos: Vec3(12B); scale: Vec3(12B) } = 40B/骨
  // 语义 = 骨骼**局部**姿态（相对父骨）；级联到世界/palette 归属 = AN-ARB-7（默认消费方做）
  // chunk 占用：128 骨 ≈ 5.1KB/实体（16KB chunk 下约 3 实体/chunk，蒙皮 archetype 隔离约束见 §6）
  // 姿态输出载体已落定 = AN-ARB-1 方案 A：固定容量内联组件（MAX_POSE_BONES=128）为唯一权威
  // 载体形态（chunk 压力换消费方纯 ECS 拉取；方案 B/C 随决议排除留档，§9）

fn Play(World&, Entity, clipGuid: Guid) -> Result<void>        // [Game]；O(1) 状态翻转+句柄结算
fn Stop(World&, Entity) -> Result<void>                        // [Game]；姿态保持末帧
fn CrossFade(World&, Entity, toClip: Guid, durationSec: f32)   // [Game]；写入双激活位与权重
     -> Result<void>
fn SetSpeed(World&, Entity, speed: f32) -> Result<void>        // [Game]；speed≤0 视为暂停语义（合法）
fn SetNormalizedTime(World&, Entity, t01: f32) -> Result<void> // [Game]；t 钳位 [0,1]
fn GetPlaybackInfo(World&, Entity) -> PlaybackInfo             // [Any]；{ playing, normalizedT,
                                                               //  fading, weightA } 只读 POD
  失败表达统一口径（R2 建-2）：播放控制类可失败 API（Play/Stop/CrossFade/SetSpeed/
  SetNormalizedTime）一律 Result<void>——错误码经 Result.code 携带，失败上下文经
  MakeErr 走 Log（API-R04 错误不静默）；GetPlaybackInfo 为只读查询，无失败路径。
  R2 修订说明：SetSpeed/SetNormalizedTime 返回类型由 ErrorCode 统一为 Result<void>，
  属 v1-frozen 签名面内的一致性修订（R1 评审通过口径，签名其余参数不变）。
  错误码：ClipNotReady(0x000B_0001)/SkeletonMismatch(0x000B_0002)/EntityInvalid(复用 Core 通用段)
  契约：Play/CrossFade 仅翻转 AnimPlayerState（不触骨骼数据）；clip 资源结算（Retain）在
       同步点经 Asset SubmitRefDeltas 批量提交（Asset 详设 §2.5 口径），本 API 无 IO 阻塞
  AN-ARB-6 决议口径（方案 A 落定）：根运动提取/Apply 的 API 预留位 v1 保留占位、不实现、
       无根运动语义（消费方按局部姿态自行处理位移归属）；v1 签名面零根运动参数
```

### 2.2 采样系统与姿态输出（v1-frozen 契约）

```
fn RegisterAnimationSystems() -> Result<void>        // [Game]（初始化期）；注册采样 System（ECS-R06）
  System 执行：S2 同步点 flush+事件派发之后 RunSystems(World&, PreRender) 由 App 驱动
           （SystemStage v1-frozen，ECS §2.5）；帧内权威流水线口径 = ECS §4.2：
           S1 flush → RunSystems(PrePhysics) → RunSystems(PostPhysics) →
           S2 flush+事件派发 → RunSystems(PreRender) → 渲染提取——
           采样系统位于 S2 之后，不在 S1~S2 之间
  读写集声明（ECS-R05/THR-R02 v2）：读 SkeletonRef, AnimPlayerState；写 PoseOutput
  授权模型：PoseOutput 写入经 GetMutable 在系统执行上下文内完成（E-ARB-5 方案 A 授权口径）；
           禁止采样系统外的任何 PoseOutput 写路径（含消费方——消费方只读）
  执行语义：推进 timeSec（dt 来自 FrameTime，与 App 帧时钟同源）→ 按 weightA 双 clip 求值混合
           → 写 localPose。单执行点（PreRender，S2 后）；双阶段采样 = AN-ARB-5（可对标工单，§9）
  线程归属：默认 [Game] 串行（500 蒙皮实体预算内，§6）；Job 并行采样 = AN-ARB-4（落定前不预设）
```

### 2.3 资源消费（Asset 双消费通道）

```
fn EnsureClipLoaded(World&, Entity, clipGuid: Guid) -> Result<void>   // [Game]；Load<AnimationClip>
                                                                     //  (guid, Pinned) 异步语义
                                                                     //  （ASSET-R02：同步加载禁用）
fn ReleaseClip(World&, Entity, clipGuid: Guid) -> Result<void>        // [Game]；Unpin + 引用结算
                                                                     //  （失败表达统一口径见 §2.1）
消费契约：
  - .kanim（schemaId 0x0002_0004）解码产物（轨道数据）归 Asset Record（Asset 详设 §3.1），
    本模块**只读访问**，禁止跨同步点缓存 Record 内部指针（Asset §3.1 禁持条款适用）；
    采样期每帧经句柄/注册表代际校验取只读视图
  - 资源类型名以 Asset 详设 §2.2 资源形态登记表为准：登记名 **AnimationClip** → 轨道数据块
    （本模块 Load<AnimationClip> 与 Asset 登记名一致；R2 修订：废弃此前 PackedClip 拼写；
    与 AN-ARB-2 关联——该工单仅涉骨骼定义资源的资源化形态归属，不改变 AnimationClip
    这一登记名本身）
  - 播放中 clip 必须 Pinned（防 LRU 驱逐撕裂，ASSET-R03）；Stop/Release 后 Unpin
  - 热重载（ASSET-R05）：句柄不变只换内容版本；采样系统经代际感知自动取新内容，无契约动作
  - 骨骼定义资源：skeletonGuid 引用的骨骼层级数据的资源化形态按 AN-ARB-2 落定前，默认表述 =
    并入 .kanim 子格式扩展字段（不改 Asset 登记表 schemaId 集）；落定为独立 .kskel 时 Asset §7
    登记表增行（Asset ABI 总表中资源类型注册面 v1-evolving，允许登记，仍提工单留痕）
```

### 2.4 采样与插值语义（v1-frozen 语义 / v1-evolving 曲线集）

```
旋转插值：Quat Slerp 短弧（Math 详设 §5/quat 叶 §4：短弧 v1-frozen 语义，保证确定性回放一致）
平移/缩放插值：线性 Lerp；v1 仅支持线性关键帧轨道 + 阶跃轨道两族（曲线族扩展 = v1-evolving）
时间归一化：clip 内部以归一化时间寻轨；speed 为负 = 倒放（合法语义）；loop 循环取模
骨骼越界：clip 轨道骨骼索引 ≥ SkeletonRef.boneCount → 该轨丢弃 + DEBUG 告警计数（不崩溃）
缺轨回退：clip 未覆盖的骨骼输出绑定姿态（资源内 bind pose 轨道）
```

### 2.5 观测与错误码 — v1-evolving

```
type AnimationStats { u32 activePlayers; u32 fadingPlayers; u32 skippedSamples;
                      f64 sampleMs; f64 blendMs; u32 pinnedClips; u64 clipResidentBytes }
fn QueryAnimationStats() -> AnimationStats                    // [Any]；性能面板数据源
打点：SampleMs/BlendMs 经 CPU Profile Zone（06 §3 口径，<100ns 开销）；边归属口径说明：
     CPU Zone 设施能力（BeginZone/EndZone 原语）归 Animation→Core 依赖边（Core §2.10），
     业务打点调用走 Animation→Profiler 显式允许观测边（01 §3.1）——双通道并存，各归其边；
     本模块打点 API 的**调用归属 = Animation→Profiler 观测边**（Zone 原语的依赖实现经
     Animation→Core 边获取，不改变观测边的登记语义）；打点仅采样/混合两条关键路径，
     低侵入（不做逐实体 Zone）
事件：AnimationClipFinished { entity: Entity; clipGuid: Guid } 经 Core 事件总线单向发布
     （DEP-R09：发布者不知订阅者；载荷 POD v1-evolving，Event ABI 冻结面不触碰——复用总线既有 ABI）
错误码 0x000B_xxxx Animation 段子表（InvalidParam/NotFound 等通用错误复用 Core 通用段 0x0001）：
  0001 ClipNotReady（clip 未 Ready 即 Play——降级见 §5，非 Fatal）
  0002 SkeletonMismatch（clip 骨骼集与 SkeletonRef 不匹配）
  0003 PlayerNotFound（实体无 AnimPlayerState 即调用播放 API）
段登记：0x000B 为 Animation 预留段（衔接 App 0x000A 之后）；分段权威登记位置 = Core 详设
       §2.2 错误码分段登记表（Core §7 是 schemaId 持久化格式登记表，与本段无关，勿混引）；
       批处理范围 = Core §2.2 错误码分段表回填 0x000B + rules/engine_rules.yaml
       error_segments 回填 0x000B = AN-ARB-8 文档维护工单（非裁决项）
```

### 2.6 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| SkeletonRef/AnimPlayerState/PoseOutput 组件布局（PoseOutput 载体形态 = AN-ARB-1 方案 A 落定）、Play/Stop/CrossFade/SetSpeed/SetNormalizedTime/GetPlaybackInfo 签名（R2：失败表达统一 Result<void>，返回类型一致性修订）、采样系统读写集契约、Slerp 短弧/线性插值语义 | **v1-frozen** |
| 曲线轨道族、AnimationStats 字段、事件载荷、PlaybackInfo 字段扩展、播放 API 新增重载（AN-ARB-9 方案 A 落定——1D/加法混合原语不在本集，纳入须职责扩权仲裁） | v1-evolving |
| 轨道求值实现（二分寻轨/预排序）、混合权重曲线实现、Stats 采集方式 | internal |

---

## 3. 数据模型

### 3.1 组件数据与所有权

```
SkeletonRef / AnimPlayerState / PoseOutput：POD 值语义，驻留 ECS chunk（chunk 存储宿主记账
  归 Tag=ECS 记账口径，ECS-R01 chunk 宿主权威口径不变）；
  所有权归 ECS Archetype 存储；本模块经系统读写集授权访问，无模块自有长生命周期实体对象
Animation 内部记账 MemTag 已落定 = **AN-ARB-3 方案 C：新增 Tag=Animation**（宪法 v1.5
  MemTag v1.2 九新 Tag 批次落定，ARB-D06 枚举递增通道；方案 A/B 随决议排除留档）：
  本模块自有分配面（若有）一律 Tag=Animation 记账；chunk 内组件存储不重复记账（宿主口径
  归 ECS，面板区分宿主 Tag 与模块自有分配 Tag）
播放器运行时无堆分配设计：激活 clip 对 = Guid 对 + 标量（无指针）；CrossFade 期间 A/B 双态内联于
  AnimPlayerState，无独立混合节点池（混合深度边界已落定 = AN-ARB-9 方案 A——仅播放原语
  +CrossFade，混合树池化面不存在，无需重评）
```

### 3.2 资源数据所有权

```
.kanim 解码产物（轨道数据）归 Asset Record（cpuBlob，Asset 详设 §3.1 所有权条款）；
  本模块仅持 Guid/AssetHandle（API-R06：长期存活引用一律代际句柄）；
  播放中 Pinned 由本模块经 SetPinned 驱动；驱逐由 Asset LRU 统一执行（本模块无驱逐决策权）
```

### 3.3 帧内临时

```
采样求值的临时（双 clip 求值缓冲、权重曲线暂存）走 Core FrameArena（MEM-R02：Arena 对象禁跨帧持有）；
稳态零堆分配（MEM-R05）：采样路径唯一允许的分配 = Arena 线性分配，帧末整体重置
```

### 3.4 禁止持有（结构性禁令）

- 组件内任何裸指针/引用/unique_ptr（ECS-R02，[AUTO] 扫描）；
- 跨同步点缓存 Asset Record 内部指针/cpuBlob 指针（Asset §3.1 禁持条款；只允许 Guid/AssetHandle）；
- 姿态数据任何"Animation 池 + 裸指针外泄"形态（**姿态唯一权威载体 = PoseOutput 固定容量内联组件，AN-ARB-1 方案 A 已落定**）；
- 对消费方（Renderer/Editor）的任何反向感知（无登记边，DEP-R01/R02）。

---

## 4. 关键流程时序

### 4.1 初始化

```
App（装配）→ Animation::Init(AnimationConfig{ maxPoseBones=128, … })
  ├─ ECS 组件类型注册：SkeletonRef/AnimPlayerState/PoseOutput（ECS-R06 全局注册，重名/ID 冲突
  │   → Result 失败 = App 启动终止，ECS §5 工程错误口径）
  ├─ RegisterAnimationSystems()：采样 System 登记（读写集声明，ECS-R05 校验，漏声明 = 启动失败）
  ├─ 序列化钩子登记：三组件 ComponentSerializerHooks 提供给 Scene（Scene 遍历序列化，ECS §7 契约）
  ├─ Profiler Zone 登记：SampleMs/BlendMs 两 Zone（低侵入打点，边归属见 §2.5 口径）
  └─ 返回 Result<void>；预算 <50ms（无资源加载、无 GPU 依赖）
```

### 4.2 每帧更新（ECS §4.2 权威流水线的 Animation 侧展开）

```
[Game 帧 N · S1 同步点] 结构变更命令 flush 后
  → RunSystems(PrePhysics) → RunSystems(PostPhysics)
    （Animation 无系统登记于这两阶段，流水线原样经过；ECS §4.2 权威口径）
→ [S2 同步点] CommandBuffer flush + 事件派发（物理/玩法事件第二轮投递，ECS §4.2）
→ RunSystems(World&, PreRender)                         ← 采样系统执行点（S2 之后，非 S1~S2 之间）
  → 采样 System：Query(读 SkeletonRef+AnimPlayerState) 遍历激活播放器
    → 代际校验 clip 句柄（失效 → 本帧绑定姿态回退 + 计数，见 §5）
    → timeSec 推进（dt=FrameTime）→ weightA 混合推进 → 双 clip 轨道求值（Slerp 短弧 + Lerp）
    → GetMutable<PoseOutput> 写 localPose（授权模型，THR-R02 v2）
→ 渲染提取：Renderer ExtractFrame 经 ECS 查询**拉取** PoseOutput（PreRender 系统产物，S2 后；
  01 §3.2 第 6 条数据拉取；Renderer 不 include Animation 头，仅见组件类型）
回写：AnimationStats 更新；AnimationClipFinished 事件在采样系统状态翻转点发布（经 Core 总线，
  下一同步点派发消费）
```

### 4.3 异步路径（clip 加载）

```
EnsureClipLoaded → Asset Load<AnimationClip>（异步，IO 线程解码，THR-R04：IO 产物经队列交主线程装配）
  → LoadState=Loading 期间 Play 请求 → Result{ClipNotReady} + 玩家态保持空闲（不排队自动接续）
  → Ready（AssetLoaded 事件经总线，Game 同步点消费）→ Pinned 生效 → Play 可成功
  → Failed（原因链经 GetFailure 查询，API-R04 显式失败终态）→ 播放器保持空闲 + 告警计数
契约：主线程零 IO 等待（ASSET-R06 ≤1ms 红线由 Asset 侧保证；本模块无同步加载调用点，
     LoadSync 白名单零登记）
```

### 4.4 关停（THR-R09 段位）

```
停产帧 → 最后一次 RunSystems 完成 → 取消/等待采样 Job（若 AN-ARB-4 落定并行；默认串行无此步；
   有界超时，THR-R08）→ 全部激活播放器 Stop → Pinned clip 逐一 ReleaseClip（Unpin+结算，
   资源销毁权归 Asset evictor——本模块对 Asset 管辖句柄无 Destroy 权，防双重销毁）
→ 组件注销随 World 析构（模块逆序析构段）→ 无自有帧尾安全队列依赖（无 GPU 资源）
```

---

## 5. 异常与失败路径

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| clip 未 Ready（Loading 中 Play） | Result{ClipNotReady}；播放器保持空闲 | 上层可稍后重试；不排队、不阻塞主线程 |
| clip 加载 Failed | GetFailure 原因链可查；播放器空闲 + DEBUG 计数 | 不崩溃；依赖传播链由 Asset 保证 |
| 播放中句柄失效（热重载期/驱逐竞态窗口） | 本帧输出绑定姿态 + DEBUG 计数；下帧重校验 | 不崩溃（句柄代际结构性保证，MEM-R04） |
| 骨骼集不匹配（clip 骨骼数/索引越界） | 越界轨道丢弃 + SkeletonMismatch（可查） | 输出绑定姿态兜底；开发期可见性诊断 |
| boneCount 超 MAX_POSE_BONES | 钳位至上限 + 告警计数 | 不崩溃；上限=编译期常量，调整须回归 §6 |
| PoseOutput 写冲突（写集未声明误用） | 启动期 ECS-R05 校验失败 = App 终止 | 工程错误，不静默放行 |
| 采样耗时超预算 | Perf 面板红色 + Zone 数据定位 | 不截断采样（正确性优先）；并行化 = AN-ARB-4 |
| 稳态堆分配 >0（MemTag 监控，Tag=Animation） | PERF 面板按 Tag=Animation 定位分配点（AN-ARB-3 方案 C 落定，MemTag v1.2） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现零分配 |
| 实体销毁时播放中 | 组件随 archetype 销毁；Pinned 结算漏项由帧末对账兜底 | DEBUG 对账计数（Retain/Release 守恒，Asset §8 口径） |

---

## 6. 性能预算与约束

| 项 | 预算 | 依据 |
|---|---|---|
| 采样+混合（Game 线程串行默认，S2 后 PreRender 单执行点，§2.2/§4.2 同口径） | ≤0.5ms @200 蒙皮实体×64 骨 | PERF-R02 Game 线程 8ms 预算的分配（≤6%）；AN-ARB-4 若并行则收紧至 ≤0.2ms；AN-ARB-5 若落定双阶段，采样预算按阶段 ×2 重算 |
| 单实体求值 | ≤2.5µs @64 骨（Slerp+Lerp 主导，Math quat 叶 O(1) 口径） | 热点外推核算 |
| PoseOutput 组件 chunk 占用（载体形态 = AN-ARB-1 方案 A 落定） | 128 骨 ≈5.1KB/实体（16KB chunk ≈3 实体/chunk） | ECS-R01；蒙皮实体 archetype 隔离为设计约束（非缺陷），文档化于 §3.1 |
| 稳态堆分配 | 0/帧（Tag=Animation——AN-ARB-3 方案 C 落定，宪法 v1.5 MemTag v1.2） | MEM-R05 硬约束 |
| 打点开销 | ≤100ns/Zone，仅 2 Zone/帧 | 06 §3 CPU Zone 口径（设施依赖 Core §2.10，调用归属 Animation→Profiler 观测边） |
| 主线程 IO 等待 | 0（无 LoadSync 调用点） | ASSET-R02/R06 |
| clip CPU 驻留 | 记 clipResidentBytes 上报，账本归 Asset（06 §2 "其他 15%" 份额内） | MEM-R07 联动；本模块无预算决策权 |

**热点函数**：轨道二分寻轨、Quat Slerp（批量插值由采样循环组织，Math quat 叶 §6 明示批量组织归调用方）、混合权重推进、PoseOutput 写回。**性能风险点**：① 200+ 蒙皮实体时串行采样逼近预算（并行采样 = AN-ARB-4 预案）；② PoseOutput chunk 压力导致蒙皮 archetype 碎片化（载体形态经 AN-ARB-1 方案 A 落定后为已接受的设计代价——MAX_POSE_BONES 调整须回归 chunk 占用测试）；③ CrossFade 多实例并发淡出的权重求值重复计算（淡化对去重，实现归 internal）。

**压测验收**（进入回归基准，与 06 §3 机制联动）：200 蒙皮实体×64 骨×4 clip 交叉淡化 @60fps，sampleMs 中位 ≤0.5ms；30 分钟长跑零泄漏、稳态零堆分配（MemTag 速率表，Tag=Animation）；确定性回放：同输入序列姿态输出逐位一致（Slerp 短弧 v1-frozen 语义验证）。

---

## 7. 序列化/持久化规则

- Animation **无自有持久化格式**；.kanim（0x0002_0004）格式、导入器、迁移器全部归 Asset（Asset 详设 §7 登记表 + §2.9 迁移器规则），本模块零迁移器注册；
- 动画相关组件（SkeletonRef/AnimPlayerState/PoseOutput）序列化由 Scene 经 ComponentSerializerHooks 遍历（ECS §7 契约）——字段清单由本模块登记，schemaId 沿用 Scene 0x0003；PoseOutput **不序列化**（每帧派生数据，非持久状态）；
- 组件字段演进规则：新增字段 = Scene schema 小版本；废弃走迁移器（Scene 职责），本模块只更新钩子（同 Renderer §7 口径）。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 正常 | 单 clip 循环/单次播放时间线；CrossFade 权重 1→0 单调推进与终态收敛；倒放（speed<0）与取模循环；SetNormalizedTime 钳位 |
| 插值语义 | Slerp 短弧与 Math golden 对账（1e-6 容差，quat 叶口径）；确定性回放逐位一致；阶跃轨道跳变；缺轨骨骼输出绑定姿态 |
| 边界 | boneCount=0/1/MAX_POSE_BONES；超限钳位告警；空轨道 clip；Null clipGuid；speed=0 暂停语义；双 clip 同 Guid 自交叉淡化 |
| 异常 | ClipNotReady 路径全链（Loading→Ready→Play 与 Loading→Failed 两分支）；句柄代际失效回退绑定姿态；骨骼索引越界轨道丢弃计数；GetPlaybackInfo 对无播放器实体安全返回 |
| 资源 | Pinned 生效/解除守恒（Retain/Release 守恒，Asset §8 联测）；播放中热重载版本切换无契约动作验证；播放中驱逐竞态窗口（Unpin 后 LRU 立即驱逐）句柄安全 |
| 并发 | 采样系统写集校验（PoseOutput 外部写路径扫描 = 零）；[Any] 只读查询与 [Game] 写并发无数据竞争（E-ARB-5 授权模型用例）；S2 同步点 flush 后取 QueryView 一致性（采样系统于 PreRender 阶段执行，ECS §4.2 口径）；若 AN-ARB-4 落定并行：分块写互斥/Job 超时降级串行 |
| 性能 | §6 压测项进回归基准；sampleMs/blendMs Zone 与 AnimationStats 对账；chunk 占用随 MAX_POSE_BONES 矩阵回归 |
| 合规 | 组件裸指针扫描（ECS-R02）；Scene/Renderer/Physics 符号零引用（banned_edges/DEP-R01）；LoadSync 零调用点（ASSET-R02 机读核对）；直接 new/delete 零引用（MEM-R01）；Profiler Zone 仅 2 处（低侵入口径审计，调用归属 Animation→Profiler 观测边）；MemTag 记账仅 Tag=Animation（AN-ARB-3 方案 C 落定，v1.2 枚举合规扫描） |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明（含候选方案） |
|---|---|---|---|
| AN-ARB-1 | 姿态输出载体 | ECS-R02/R01 / RenderView v1-frozen 面 / API-R05 | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 方案 A：固定容量内联组件（MAX_POSE_BONES=128）**——chunk 压力换消费方纯 ECS 拉取；方案 B=Animation 池+句柄（违 DAG，排除）、方案 C=Core 双缓冲快照共享（触 RenderView/Camera v1-frozen，排除）留档。正文 §2.1/§3.1/§3.4/§6 已按落定值回填 |
| AN-ARB-2 | 骨骼定义资源归属 | Asset §7 登记表（v1-evolving） | **waiting-arbitration（未决议，维持登记）**。A=并入 .kanim 子格式扩展字段（本文默认表述，不改登记表）vs B=新增 .kskel 格式独立登记（Asset §7 增行 + 导入器）vs C=骨骼层级内联 SkeletonRef 组件（体积爆炸，倾向排除，留档理由） |
| AN-ARB-3 | Animation 内部记账 MemTag 归属 | MemTag 枚举面（宪法 v1.5 MemTag v1.2）/ MEM-R01 | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 方案 C：新增 Tag=Animation**（MemTag v1.2 九新 Tag 批次落定，ARB-D06 枚举递增通道，先例=R-ARB-6+S-ARB-5 流程）；方案 A=借 Tag=Temp（先例否决）、方案 B=借 Tag=ECS（语义失配）排除留档。正文 §3.1/§5/§6/§8 已按落定值回填 |
| AN-ARB-4 | 采样线程归属 | THR-R02 v2 / ECS-R05 / AN 预算 | **waiting-arbitration（未决议，维持登记）**。A=Game 线程串行（本文默认表述，≤0.5ms 预算内）vs B=Job 并行分块采样（写集授权并行写，E-ARB-5 方案 A 已具备授权基础；收益=大实体数缩短帧尾，代价=写回同步与超时降级复杂度） |
| AN-ARB-5 | 执行阶段 | SystemStage v1-frozen（ECS §2.5）/ 可对标工单（R2 降级） | **未决议，维持可对标工单登记**。A=仅 PreRender 单执行（S2 flush 后，本文默认表述）vs B=PrePhysics+PreRender 双阶段（逻辑用姿态与渲染用姿态分离）。R2 澄清（guardian 建-1）：PrePhysics/PreRender 均在 ECS §2.5 v1-frozen SystemStage 枚举内，方案 B **不触碰冻结面**——实为双倍采样预算（§6 预算按阶段 ×2 重算）与 A/B 姿态一致性维护的纯权衡，无冻结面风险，整体降为可对标工单（非裁决项） |
| AN-ARB-6 | 根运动提取与应用 | 职责边界（01 §2） | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 方案 A：v1 不做，仅留 API 预留位**（§2.1 已按落定值标注预留位口径）；方案 B=纳入职责（须人工确认扩权）排除留档，未来需求走职责边界修订仲裁 |
| AN-ARB-7 | 骨骼级联/palette 计算归属 | AN-ARB-1 联动 / 职责口径 | **waiting-arbitration（未决议，维持登记）**。A=Animation 仅输出局部姿态，级联归消费方提取期（本文默认表述；Renderer 提取期做矩阵级联，Math 批量口径复用）vs B=Animation 输出世界姿态/palette（消费方零成本，代价=非蒙皮消费方也承担级联成本+采样预算上浮） |
| AN-ARB-8 | 0x000B Animation 错误码段回填（Core §2.2 分段登记表 + engine_rules.yaml error_segments） | Core §2.2 错误码分段登记表（分段权威位置；Core §7 为 schemaId 持久化格式登记表，与此无关）/ engine_rules.yaml error_segments / 错误码分段连续性 | **文档维护项（同 RD-ARB-7 性质），非裁决项；未随本批回填（批处理单另行执行）**。批处理范围 = Core §2.2 错误码分段表回填 0x000B（衔接 App 0x000A 之后）+ rules/engine_rules.yaml error_segments 回填 0x000B；随 Core 下一版批处理回填登记 |
| AN-ARB-9 | 混合深度边界 | 职责口径（01 §2"仅动画领域"） | **【已决议 2026-11-28，MODULE-BATCH-ARB11-19】落定 = 方案 A：v1 仅播放原语+双 clip CrossFade**（状态机/混合树归游戏逻辑与 Editor）；方案 B=模块内 1D 混合/加法混合原语（扩权项）排除留档，禁止自行实现，未来需求走职责边界修订仲裁。正文 §1.2/§3.1/§2.6 已按落定值回填 |

> 工单移交：以上工单由 engine-architecture-guardian 收集为权衡工单。**⑪批次决议（MODULE-BATCH-ARB11-19）已回填：AN-ARB-1=A / AN-ARB-3=C / AN-ARB-6=A / AN-ARB-9=A（正文口径同步修订，本文档默认表述即落定值）**；AN-ARB-2/4/7 维持方案对比登记口径（waiting-arbitration）；AN-ARB-5 经 R2 评审降为可对标工单、AN-ARB-8 为文档维护批处理项（均非裁决项，未随本批决议）。
