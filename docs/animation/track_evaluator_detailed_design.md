# Animation 叶子详设：AN-3 轨道求值与插值核心（track_evaluator）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[animation_module_detailed_design.md](../animation_module_detailed_design.md) v1.2 §2.4 全部（插值语义 v1-frozen）/ §2.6 ABI"轨道求值实现/混合权重曲线实现"internal 行 / §5 表骨骼集不匹配行（算法侧）/ §6 热点前二项与单实体求值预算 · [Math](../math_module_detailed_design.md) §5/quat 叶 §4（Slerp 短弧 v1-frozen 语义）/ §6（批量插值组织归调用方口径）
> 拆分引用：[split_L1.md](split_L1.md) §3 AN-3 行（纯函数面——无 ECS 无 Asset 无 Profiler；层内边 AN-4→AN-3 唯一消费方）
> 宪法锚点：MEM-R01/R02/R05 / THR-R01（本叶无共享状态，天然无跨线程约束面）· MemTag 引用：宪法 v1.5 / MemTag v1.2（20 值枚举，Tag=Animation 第 12 值——**本叶为模块仅有的两个分配点之一**：帧内求值临时）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈240 行（**≤500 达标，零豁免**）
> 决议内化（MODULE-BATCH-ARB11-19）：**AN-ARB-1 = 方案 A**（产出值交付 AN-4 落盘 PoseOutput 内联组件，本叶零组件写）；**AN-ARB-3 = 方案 C**（求值临时分配记账 Tag=Animation）；**AN-ARB-9 = 方案 A**（仅播放原语 + 双 clip CrossFade——本叶权重混合仅 weightA 单标量曲线，无树/多轨概念）；Slerp 短弧 = Math v1-frozen 语义，确定性回放逐位一致

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，提交 engine-architecture-guardian 叶子评审 |
| guardian 叶子评审 | 评审通过 | 新模块第一批叶子评审（2026-11-29，归档 MODULE1-LEAF-RELEASE.md）：无硬违规，叶内 internal 权衡（AN3-1~AN3-4）全部放行；文档级缺口 = §1.3 依赖清单补登模块级 Core（FrameArena），归批处理 BP-1 回填（本批回填，未冻结落卷） |

---

## 1. 模块定位与边界

### 1.1 单一职责

**纯函数求值面**：clip 轨道二分寻轨、线性/阶跃两族插值、归一化时间与 loop 取模、speed 负值倒放语义、Quat Slerp 短弧 + Lerp 双 clip 混合、weightA 权重曲线推进、骨骼越界丢弃、缺轨绑定姿态回退；输入输出皆值语义。

### 1.2 做什么 / 不做什么

- **做**：
  - 轨道求值：v1 仅**线性关键帧轨道 + 阶跃轨道**两族（曲线族扩展 = v1-evolving，只增不改性）；二分寻轨（预排序数据由 Asset 解码侧保证有序，本叶不做排序）；
  - 时间语义（§2.4 v1-frozen）：clip 内归一化时间寻轨；loop 循环取模；speed 为负 = 倒放（合法语义）；
  - 双 clip 权重混合：weightA 线性 1→0 推进（CrossFade 终态收敛：weightA=0 时输出等价纯 B）；旋转 Slerp 短弧（Math v1-frozen，保证确定性回放一致）、平移/缩放线性 Lerp；
  - 骨骼越界：clip 轨道骨骼索引 ≥ SkeletonRef.boneCount → 该轨丢弃 + DEBUG 告警计数（不崩溃）；
  - 缺轨回退：clip 未覆盖的骨骼输出绑定姿态（BindPoseView 数据，由 AN-2 供给）；
  - 确定性求值：同输入序列姿态输出逐位一致（Slerp 短弧 golden 对账 1e-6 容差，quat 叶口径）；
  - 淡化对去重的实现预留（顶层 §6 风险点③，internal：去重键计算纯函数面，调用编排归 AN-4）。
- **不做**：组件读写（输入由 AN-4 传入值/只读视图，本叶无 ECS 符号）；句柄校验（AN-2）；Zone 打点（打点调用点在 AN-4 编排层包裹，本叶纯函数不可观测污染）；PoseOutput 写（产出值交 AN-4 落盘，AN-ARB-1 方案 A 唯一写路径在 AN-4）；级联/palette 计算（AN-ARB-7 waiting-arbitration，默认归消费方）；时间推进本体（timeSec/fadeTimeSec 推进权在 AN-4，本叶只做归一化/取模/混合纯函数）。

### 1.3 允许依赖

- 层内：AN-1（BoneLocalPose 等值类型消费；split_L1 边集 AN-3→AN-1）；
- 模块级：Math（Quat Slerp 短弧 / Vec3 Lerp——单次插值原语由 Math 提供，**批量组织归本叶**调用方口径，Math quat 叶 §6）；**Core（FrameArena——本叶帧内求值临时唯一分配面，MEM-R02/R05 分配约束载体；global_deps v1.4 animation 允许集内，与 §1.4/§3/§6 已有分配面表述一致）**（批处理 BP-1，2026-11-29 补登——依赖清单遗漏登记，评审缺口回填）。

### 1.4 禁止依赖 / 禁止调用清单

- **ECS 一切符号**（无 World/Entity/Query——纯函数面）；
- **Asset 一切符号**（只消费 AN-2 传入的只读视图值/TrackView；Asset 符号零引用）；
- **Profiler Zone**（打点在 AN-4 编排层；本叶纯函数零观测污染）；
- AN-2 私有符号（视图类型经 AN-4 传值，本叶不依赖 AN-2——层内边集 AN-3 仅出边 AN-1）；
- **任何堆分配**：临时仅 Core FrameArena 线性分配（MEM-R02 禁跨帧持有；MEM-R05 稳态零堆分配；分配记账 **Tag=Animation**，AN-ARB-3 方案 C——本叶为两分配点之一）；
- 状态机/混合树/多轨/加法混合概念（AN-ARB-9 方案 A 边界——本叶权重模型仅单标量 weightA 双 clip）；
- 根运动任何实现（AN-ARB-6 方案 A）；
- Scene/Renderer/Physics/Audio/UI/Network/Navigation/Streaming/Editor/App 一切符号（DEP-R01）。

---

## 2. 对外公开 API 契约

> 本叶**零跨模块公开 API**——纯求值面为模块内消费面（唯一消费方 = AN-4 采样系统编排层）。零实现代码，签名级契约。
> **线程约束（THR-R01）**：本叶全部 API 为**无共享状态纯函数**，天然 [Any]（任意线程可调、无锁、无队列需求）；当前唯一调用点 = AN-4 采样系统 [Game] 执行上下文；若 AN-ARB-4 落定 Job 并行采样，本叶可直接 Job 调用（纯函数无改造）；输入视图生命周期约束见 §3。

```
// ── 时间语义（值进出，v1-frozen 语义）──
fn NormalizeTime(timeSec: f32, durationSec: f32, loop: bool, speed: f32) -> f32
  // [Any]；归一化时间 + loop 取模 + 倒放语义（speed<0 合法）；
  // durationSec ≤ 0 → 返回 0（退化 clip 安全语义，DEBUG 计数由 AN-4 侧承担）
fn AdvanceFadeWeight(weightA: f32, fadeTimeSec: f32, fadeDuration: f32, dt: f32) -> f32
  // [Any]；weightA 线性 1→0 推进（v1-frozen 权重曲线 = 线性；曲线族扩展 v1-evolving）；
  // 终态收敛钳位：推进至 0 后保持 0（CrossFade 收敛语义）；fadeDuration ≤ 0 → 直接收敛 0

// ── 轨道求值（TrackView 为 AN-2 供给的只读视图值，本叶零 Asset 依赖）──
fn EvaluateClip(view: TrackView, normT: f32, boneCount: u16,
                bindPose: BindPoseView?, arena: FrameArena&,
                out pose: span<BoneLocalPose>) -> EvalReport
  // [Any]；单 clip 全骨骼求值：逐轨二分寻轨 → 线性/阶跃插值 → 写 out（值语义产出）；
  // 缺轨骨骼 → bindPose 回退（bindPose 空 → 缺省姿态，DEBUG 计数）；
  // 轨道骨骼索引越界 → 该轨丢弃 + EvalReport.droppedTracks 计数（不崩溃）；
  // arena = 帧内临时分配面（FrameArena 线性分配，MEM-R02；记账 Tag=Animation）；
  // EvalReport { droppedTracks: u32; fallbackBones: u32 }（internal，v1-evolving）
fn SampleStepTrack(view: TrackView, normT: f32, boneIndex: u16) -> BoneLocalPose
  // [Any]；阶跃轨道单骨取值（跳变语义：取 ≤ normT 的最近关键帧）
fn SampleLinearTrack(view: TrackView, normT: f32, boneIndex: u16) -> BoneLocalPose
  // [Any]；线性关键帧轨道单骨取值（相邻关键帧插值；Quat 分量 Slerp 短弧 / 平移缩放 Lerp）

// ── 双 clip 混合（CrossFade 核心，v1-frozen 语义）──
fn BlendPoses(poseA: span<BoneLocalPose>, poseB: span<BoneLocalPose>, weightA: f32,
              boneCount: u16, arena: FrameArena&,
              out blended: span<BoneLocalPose>) -> Result<void>
  // [Any]；逐骨混合：Quat Slerp 短弧（Math v1-frozen，确定性回放逐位一致）+
  // 平移/缩放 Lerp；weightA=1 → 纯 A，weightA=0 → 纯 B（终态收敛语义）；
  // boneCount 不一致 → Result{InvalidParam}（Core 通用段；不静默截断）；
  // 逐骨就地混写 or 双缓冲 → §9 AN3-3 权衡（落定前默认 = 就地混写，arena 承担单缓冲）
fn ComputeFadeDedupKey(playerEntity: EntityId, toClipGuid: Guid) -> FadeDedupKey
  // [Any]；淡化对去重键纯函数（顶层 §6 风险点③预留面，internal）；
  // 去重编排（同帧多实体淡化对合并求值）归 AN-4 调用侧
```

- **失败表达**：仅 BlendPoses 具可失败路径（Result<void>）；求值类 API 以计数/回退值表达降级（不抛错——纯函数面错误即数据问题，由 EvalReport/DEBUG 计数承载，API-R04 不静默口径经调用方 AN-4 落 Log）。
- **ABI 稳定标记**：NormalizeTime/AdvanceFadeWeight/BlendPoses 语义 = **v1-frozen**（确定性回放契约承载面）；EvaluateClip/SampleStepTrack/SampleLinearTrack 签名 = v1-evolving（轨道求值实现列为 internal，顶层 §2.6 ABI 总表行）；EvalReport/FadeDedupKey/TrackView/BindPoseView 结构 = v1-evolving。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **值语义面**：本叶无自有长生命周期状态（零成员状态、零全局状态、零缓存表——纯函数面）；所有输入输出为值/span 传参。
- **TrackView/BindPoseView 所有权**：归 AN-2（Asset Record 数据的只读视图）；生命周期 = 当帧采样上下文内（AN-4 调用段），本叶禁将其逃逸出调用帧（MEM-R02 同族口径：求值临时禁跨帧持有）。
- **输出缓冲**：out pose/blended span 的底层缓冲由 AN-4 提供（帧内求值临时，Core FrameArena 线性分配，MEM-R02 帧末整体重置）；本叶不分配输出缓冲、不拥有缓冲所有权。
- **MemTag 落位（AN-ARB-3 方案 C）**：本叶内部临时（寻轨中间量等若有）仅 FrameArena 线性分配，记账 **Tag=Animation**（宪法 v1.5 / MemTag v1.2 20 值枚举）；稳态零堆分配（MEM-R05）——本叶为模块仅有的两个分配点之一（另一处 = AN-4 帧内临时）。
- **确定性约束**：本叶禁任何依赖执行顺序/浮点环境差异的实现面（无并行归约、无未定序浮点混算）——确定性回放逐位一致是 §8 golden 对账的承载前提。

---

## 4. 关键时序流程

- **本叶无初始化/无每帧自主时序**（纯函数面，无生命周期事件）；关键调用时序从 AN-4 编排视角展开：
  - **求值链（AN-4 PreRender 阶段，S2 后）**：AN-4 推进 timeSec/fadeTimeSec（dt=FrameTime）→ NormalizeTime（主 clip）→ EvaluateClip（主 clip，normT）→ 若 fade 激活：NormalizeTime（B clip）→ EvaluateClip（B clip）→ AdvanceFadeWeight（weightA 推进）→ BlendPoses（双 clip 混合，weightA）→ 产出值交 AN-4 经 GetMutable 落盘 PoseOutput；
  - **降级分支**：bindPose 视图缺失 → 缺省姿态回退（EvalReport.fallbackBones 计数）；越界轨道 → 丢弃（EvalReport.droppedTracks 计数）→ AN-4 汇总进 AnimationStats.skippedSamples 口径；
  - **去重预留链**：AN-4 编排层对同帧 CrossFade 多实例先经 ComputeFadeDedupKey 分组 → 同淡化对只求值一次混合结果 → 分发（internal，实现归 AN-4 编排，本叶提供纯键函数）。
- **确定性回放链**：同输入序列（clip 集 + 播放指令时序 + dt 序列）→ 本叶输出逐位一致（Slerp 短弧 v1-frozen 语义验证，§8 golden 对账）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 骨骼集不匹配（clip 轨道骨骼索引 ≥ boneCount） | 该轨丢弃 + EvalReport.droppedTracks 计数（不崩溃） | 其余轨道正常求值；开发期 AN-4 侧 DEBUG 告警（SkeletonMismatch 诊断可见性） |
| 缺轨（clip 未覆盖骨骼） | 输出绑定姿态（BindPoseView） | bindPose 视图缺失 → 缺省姿态 + fallbackBones 计数 |
| durationSec ≤ 0（退化 clip） | NormalizeTime 返回 0 安全语义 | 不崩溃；DEBUG 计数（AN-4 侧落 Log） |
| BlendPoses boneCount 不一致 | Result{InvalidParam}（Core 通用段） | 不静默截断（AN-4 编排侧保证一致——校验契约在 AN-4 调用前） |
| 求值耗时超单实体预算（≤2.5µs @64 骨） | 不截断采样（正确性优先） | Perf 面板红色 + AN-4 Zone 数据定位；并行化 = AN-ARB-4（落定前不预设） |
| weightA 域外输入（<0 / >1） | 钳位 [0,1] + DEBUG 计数 | 终态收敛语义不受影响 |
| 空轨道 clip / 空视图 | 全骨骼走缺轨回退路径 | EvalReport 全 fallback 计数；不崩溃 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 单实体求值 | **≤2.5µs @64 骨**（Slerp+Lerp 主导，Math quat 叶 O(1) 口径；热点外推核算） | 顶层 §6 预算表行 |
| 二分寻轨 | O(log n)/轨，n=轨道关键帧数 | 预排序由 Asset 解码侧保证（本叶零排序成本） |
| BlendPoses | O(boneCount)，≤2µs @64 骨 | 双 clip 全骨骼混合 |
| EvaluateClip（单 clip 全骨骼） | O(轨道数 × log n + boneCount) | 求值主体 |
| 稳态堆分配 | 0 堆分配（临时仅 FrameArena 线性分配，Tag=Animation） | MEM-R05；本叶为两分配点之一 |
| 压测 | 200 蒙皮实体 × 64 骨 × 4 clip 交叉淡化 @60fps，sampleMs 中位 ≤0.5ms（AN-4 Zone 对账）；确定性回放逐位一致 | 顶层 §6 压测验收，进回归基准 |

- **热点函数**（顶层 §6 前二项落位本叶）：轨道二分寻轨、Quat Slerp（批量插值由本叶采样循环组织——Math quat 叶 §6 调用方口径）、混合权重推进；次热点：逐骨 Lerp、越界判定。
- **风险点**：CrossFade 多实例并发淡出的权重求值重复计算（淡化对去重 = 预留面，编排归 AN-4，internal）。

---

## 7. 序列化/持久化规则

- **本叶无序列化/持久化面**（纯求值函数，无自有数据格式、无组件字段、无资源登记）；轨道数据磁盘形态（.kanim 0x0002_0004）归 Asset，本叶只消费 AN-2 解包后的只读视图值。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 线性轨道中点取值精确性（golden 值）；阶跃轨道跳变语义（≤ normT 最近关键帧）；loop 取模（timeSec 跨周期）；倒放（speed<0）语义；weightA 1→0 单调推进与终态收敛（weightA=0 输出≡纯 B）；BlendPoses 权重 0/1/0.5 三点 golden 对账 |
| 插值语义 | **Slerp 短弧与 Math golden 对账（1e-6 容差，quat 叶口径）**；确定性回放逐位一致（同输入序列两次运行输出 memcmp 相等）；平移/缩放 Lerp 线性精确性 |
| 边界 | boneCount=0/1/MAX_POSE_BONES（128）；空轨道 clip（全 fallback）；durationSec=0/负值；weightA 域外钳位；单关键帧轨道（二分退化）；fadeDuration=0 直接收敛 |
| 异常 | 轨道骨骼索引越界→丢弃 + droppedTracks 计数；bindPose 视图缺失→缺省姿态 + fallbackBones 计数；BlendPoses boneCount 不一致→InvalidParam；TrackView 跨帧持有企图（Debug 断言，MEM-R02 口径） |
| 并发 | 纯函数无共享状态断言（两次并发调用互不干扰）；Job 上下文可调用性验证（AN-ARB-4 若落定的前置就绪性——本叶零改造） |
| 性能 | 单实体 ≤2.5µs @64 骨回归基准；BlendPoses O(boneCount) 线性度回归；FrameArena 临时用量上界（64 骨场景）记录 |
| 合规 | ECS/Asset/Profiler 符号零引用扫描（纯函数面）；堆分配零引用扫描（直接 new/delete 零引用，MEM-R01；FrameArena 分配记账 Tag=Animation 核账）；状态机/混合树/多轨概念零引用（AN-ARB-9 禁清单）；根运动符号零引用（AN-ARB-6）；Scene/Renderer 等禁边符号零引用（DEP-R01） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| AN3-1 | 寻轨实现：无状态二分（当前，纯函数面保住确定性）vs 跨帧游标缓存（O(1) 摊还，但引入帧间状态、破坏纯函数面与并行就绪性） | A=无状态二分（确定性、可并行、零状态）；B=预排序+游标缓存（吞吐↑，代价=状态污染 + AN-ARB-4 并行改造复杂化） | 单实体预算、确定性回放契约、AN-ARB-4 就绪性 | 倾向 A（64 骨规模内 log n 成本可忽略；B 仅在曲线族扩展带来超长轨道时再评估） |
| AN3-2 | 预排序责任归属：Asset 解码侧保证轨道有序（当前，本叶零排序）vs 本叶求值前惰性排序 | A=Asset 解码侧保证（接缝清晰，解码一次性成本）；B=本叶惰性排序（重复成本、违反纯函数无状态约束） | AN-2 视图契约、解码成本归属 | 倾向 A（B 与纯函数面结构性冲突，登记留档） |
| AN3-3 | BlendPoses 缓冲策略：就地混写（单缓冲，当前默认）vs 双缓冲（A/B 求值缓冲独立后混合） | A=就地混写（arena 单缓冲，内存占用减半，cache 友好）；B=双缓冲（A/B 求值与解耦更清晰，代价=arena 占用 ×2） | FrameArena 临时用量、AN-4 编排结构 | 倾向 A（64 骨 × 40B 规模内单缓冲充足；B 留作曲线族扩展/更大骨骼规模时演进项） |
| AN3-4 | 权重曲线族扩展位：v1 冻结线性（当前）vs 预留曲线接口位（ease 曲线族） | A=线性冻结（v1-frozen 语义，确定性回放契约面最小）；B=曲线接口位（v1-evolving 只增通道提前开槽） | AdvanceFadeWeight 签名面、AN-9 混合深度边界、确定性回放 | 倾向 A（扩展走 v1-evolving 只增，不提前开槽——冻结面最小化；B 需求出现时走叶内修订） |

> 沿用上位工单：无本叶专属 waiting-arbitration 项（AN-ARB-2/4/5/7 均不改变本叶纯函数边界；AN-ARB-4 若落定 Job 并行，本叶因零状态天然就绪，见 §8 并发类说明）。
