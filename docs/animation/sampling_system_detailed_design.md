# Animation 叶子详设：AN-4 采样系统与姿态输出（sampling_system）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[animation_module_detailed_design.md](../animation_module_detailed_design.md) v1.2 §2.2 全部 / §4.2 每帧更新 Animation 侧展开 / §3.3 帧内临时 / §5 表句柄失效/PoseOutput 写冲突/采样超预算行 / §6 预算表前三行与风险点① / §2.5 打点双通道口径 · [ECS](../ecs_module_detailed_design.md) §2.5（SystemStage v1-frozen）/ §4.2（权威流水线）/ §7（ECS-R05 读写集）· [Core](../core_module_detailed_design.md) §2.10（CPU Zone 原语）
> 拆分引用：[split_L1.md](split_L1.md) §3 AN-4 行（**唯一 PoseOutput 写路径**；层内边 AN-4→AN-1/AN-2/AN-3）
> 宪法锚点：ECS-R05（读写集声明）/ ECS-R06 / THR-R01/R02 v2（读写授权）/ API-R05 通道 1（数据拉取）/ DEP-R09（事件单向发布）/ MEM-R02/R05 / 06 §3（CPU Zone ≤100ns）· MemTag 引用：宪法 v1.5 / MemTag v1.2（20 值枚举，Tag=Animation 第 12 值——**本叶为模块仅有的两个分配点之一**：帧内求值临时）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈250 行（**≤500 达标，零豁免**；超限裁剪方向已预留 = Stats 采集外置 AN-5，见 §9 AN4-4，非本层决策）
> 决议内化（MODULE-BATCH-ARB11-19）：**AN-ARB-1 = 方案 A**（GetMutable 写 PoseOutput 固定容量内联组件——本叶为唯一写路径）；**AN-ARB-3 = 方案 C**（帧内求值临时记账 Tag=Animation）；**AN-ARB-6 = 方案 A**（零根运动语义，本叶无根运动分支）；**AN-ARB-9 = 方案 A**（仅双 clip CrossFade 混合，无树/多轨编排）；**采样时序对齐 ECS §4.2 权威流水线**（采样系统位于 S2 之后 RunSystems(PreRender)，不在 S1~S2 之间）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，提交 engine-architecture-guardian 叶子评审；§9 沿用 AN-ARB-4/5/7 上位工单登记 |

---

## 1. 模块定位与边界

### 1.1 单一职责

采样 System 的编排与**全模块唯一 PoseOutput 写路径**：系统注册与读写集声明（ECS-R05）、PreRender（S2 后）单执行点帧遍历、timeSec/weightA 推进、求值调度（调 AN-3）、GetMutable 授权写 localPose、AnimationClipFinished 事件发布、SampleMs/BlendMs Zone 打点、AnimationStats 采集、降级编排。

### 1.2 做什么 / 不做什么

- **做**：
  - RegisterAnimationSystems 实现（读写集声明：读 SkeletonRef + AnimPlayerState，写 PoseOutput；ECS-R05 校验，**漏声明 = 启动失败**——工程错误不静默放行）；
  - S2 后 PreRender 阶段帧遍历（dt 来自 FrameTime，与 App 帧时钟同源）：遍历激活播放器（Query 读 SkeletonRef+AnimPlayerState）；
  - 调 AN-2 代际校验取只读视图（AcquireTrackView/AcquireBindPoseView）；
  - 调 AN-3 双 clip 求值（EvaluateClip/AdvanceFadeWeight/BlendPoses——编排方）；
  - GetMutable\<PoseOutput\> 授权写 localPose（E-ARB-5 方案 A 授权模型，THR-R02 v2；**禁止采样系统外的任何 PoseOutput 写路径**——消费方只读）；
  - 状态推进写回：timeSec/fadeTimeSec/weightA 推进后经授权写回 AnimPlayerState（推进权在本叶，AN-1 原语只翻转初值）；
  - 状态翻转点发布 AnimationClipFinished { entity; clipGuid }（经 Core 事件总线单向发布，DEP-R09：发布者不知订阅者；载荷 POD v1-evolving，复用总线既有 Event ABI，冻结面不触碰）；
  - SampleMs/BlendMs 两 Zone 打点（**调用归属 = Animation→Profiler 显式允许观测边**，global_deps v1.4 登记边；Zone 原语设施能力经 Animation→Core 依赖边获取——双通道并存各归其边，顶层 §2.5 口径；≤100ns/Zone，仅 2 Zone/帧，低侵入不做逐实体 Zone）；
  - AnimationStats 采集面（sampleMs/blendMs/skippedSamples/activePlayers/fadingPlayers 计数）；
  - 降级编排：视图校验失败 → 本帧绑定姿态回退 + skippedSamples 计数；淡化对去重编排（ComputeFadeDedupKey 分组，AN-3 纯键函数消费）；
  - 帧内求值临时管理（双 clip 求值缓冲等走 Core FrameArena，MEM-R02 禁跨帧持有；分配记账 Tag=Animation）；
  - 串行默认执行（500 蒙皮实体预算内；Job 并行采样 = AN-ARB-4 waiting-arbitration，落定前不预设）。
- **不做**：播放状态初值翻转（AN-1 原语）；结算/Pinned（AN-2）；插值算法本体（AN-3）；组件类型注册/Zone 登记/序列化钩子（AN-5）；级联/palette 计算（AN-ARB-7 waiting-arbitration——默认归消费方提取期，本叶零实现，输出仅局部姿态）；GPU 蒙皮（Renderer/RAHI 面）；根运动（AN-ARB-6 方案 A，零实现）。

### 1.3 允许依赖

- 层内：AN-3（求值核心纯函数面）、AN-2（只读视图与代际校验）、AN-1（组件类型/值类型；split_L1 边集 AN-4→AN-1/AN-2/AN-3）；
- 模块级：ECS（Query/GetMutable/SystemStage/FrameTime 授权模型）、Core（FrameTime/EventBus/FrameArena——Arena 分配记账 Tag=Animation）、Profiler（观测边打点调用，global_deps v1.4 `Animation→[...] Profiler` 显式允许边）。

### 1.4 禁止依赖 / 禁止调用清单

- **Asset 一切符号**（经 AN-2 接缝，本叶直连 Asset = 接缝泄漏——机读扫描项）；
- AN-1 播放原语内部实现符号（本叶只读播放状态 + 授权推进时序字段，不调 Play/Stop/CrossFade）；
- **PoseOutput 采样系统外写路径**（任何"消费方写/Editor 写"形态禁止，顶层 §3.4 结构性禁令；GetMutable 仅系统执行上下文内合法）；
- Renderer/Scene/Editor 感知与符号（姿态经 ECS 数据拉取通道交付，API-R05 通道 1；消费方不 include Animation 头，本叶不感知消费方——DEP-R01/R02）；
- GPU 蒙皮/级联 palette 计算（AN-ARB-7 未决，默认消费方做）；
- Job 并行化自作主张（AN-ARB-4 落定前不预设，串行为唯一默认实现）；
- 状态机/混合树概念（AN-ARB-9 边界）；根运动实现（AN-ARB-6）；
- 稳态堆分配（临时仅 FrameArena，Tag=Animation）；
- Physics/Audio/UI/Network/Navigation/Streaming/App 一切符号（DEP-R01）。

---

## 2. 对外公开 API 契约

> 本叶承载模块对外公开面的采样系统组（顶层 §2.2）；System Execute 为 ECS 框架回调面（非直接公开函数）。零实现代码，签名级契约。
> **线程约束总口径（THR-R01/R02 v2）**：RegisterAnimationSystems [Game]（初始化期）；System Execute [Game]（S2 后 PreRender 单执行点，串行默认）；Stats 查询 [Any]（只读聚合面）。

```
fn RegisterAnimationSystems() -> Result<void>
  // [Game]（初始化期，由 AN-5 转发编排）；注册采样 System（ECS-R06）；
  // 读写集声明（ECS-R05/THR-R02 v2）：读 SkeletonRef, AnimPlayerState；写 PoseOutput；
  // ECS-R05 校验失败（漏声明/写集冲突）→ Result 失败 = App 启动终止（工程错误口径）；
  // v1-frozen 签名（顶层 §2.6 ABI 总表行）

// ── System 回调面（ECS RunSystems(World&, PreRender) 驱动，非跨模块直接调用）──
fn SystemExecute(world: World&, stage: SystemStage, dt: f32) -> void        // internal
  // [Game]；仅 stage==PreRender 合法执行（S2 同步点 flush+事件派发之后——ECS §4.2 权威流水线；
  // 其他 stage 调用 = Debug 断言，采样系统不在 S1~S2 之间执行）；
  // 执行语义：Query(读 SkeletonRef+AnimPlayerState) 遍历激活播放器
  //   → AN-2.AcquireTrackView（代际校验；失效 → 本帧绑定姿态回退 + skippedSamples 计数）
  //   → timeSec 推进（dt=FrameTime）→ AN-3.AdvanceFadeWeight → weightA 授权写回 AnimPlayerState
  //   → AN-3.EvaluateClip（×2 若 fade 激活）→ AN-3.BlendPoses
  //   → GetMutable<PoseOutput> 写 localPose（授权模型，E-ARB-5 方案 A）；
  // 终态收敛点（weightA=0）→ 发布 AnimationClipFinished { entity, clipGuid }（Core 总线，
  //   下一同步点派发消费，DEP-R09）；
  // Job 并行 = AN-ARB-4 waiting-arbitration（落定前不预设，串行为唯一默认实现）

fn QueryAnimationStats() -> AnimationStats       // 见 AN-5 观测面（聚合面归属 AN-5；
  // 本叶仅提供采集数据源——采集面/聚合面拆分见 §9 AN4-4 权衡）
```

- **AnimationStats 采集数据源（本叶产出，聚合归 AN-5）**：sampleMs/blendMs（Zone 时长）、skippedSamples（降级计数）、activePlayers/fadingPlayers（遍历计数）——AnimationStats 结构 v1-evolving（顶层 §2.5）。
- **打点双通道口径**（顶层 §2.5，本叶为调用点）：SampleMs/BlendMs 两条关键路径打点，仅 2 Zone/帧；**调用归属 = Animation→Profiler 观测边**（Zone 原语 BeginZone/EndZone 设施经 Animation→Core 边获取，Core §2.10）——本叶不重复登记工单（详设 R2 已落定口径）。
- **ABI 稳定标记**：RegisterAnimationSystems 签名 + 读写集契约 + 执行语义（PreRender 单执行点/S2 后）= **v1-frozen**；AnimationStats 字段集/事件载荷 = v1-evolving；SystemExecute/采集实现/淡化对去重编排 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **组件读写授权**：读 SkeletonRef + AnimPlayerState（Query 只读视图）；写 PoseOutput（GetMutable，系统执行上下文内唯一合法写点）+ AnimPlayerState 时序字段推进（timeSec/fadeTimeSec/weightA——授权写回，与 AN-1 初值翻转分工：AN-1 写初值/控制位，本叶写每帧推进值）；写集漏声明 = 启动失败（ECS-R05）。
- **MemTag 落位（AN-ARB-3 方案 C）**：帧内求值临时（双 clip 求值缓冲、淡化对去重分组暂存）走 Core FrameArena 线性分配（MEM-R02 禁跨帧持有，帧末整体重置），记账 **Tag=Animation**（宪法 v1.5 / MemTag v1.2 20 值枚举）；稳态零堆分配（MEM-R05）——本叶为两分配点之一；chunk 内组件存储不重复记账（宿主口径归 Tag=ECS）。
- **指针/引用约束**：
  - TrackView/BindPoseView 生命周期 = 本叶采样段内，禁逃逸出 SystemExecute 调用帧（MEM-R02 同族）；
  - 禁缓存 Asset Record 内部指针（每帧经 AN-2 代际校验重取，Asset §3.1 禁持条款）；
  - 事件载荷 POD 值语义（AnimationClipFinished { entity; clipGuid }，禁引用字段）；
  - Zone 标识为登记期句柄值（AN-5 登记供给），非裸指针外泄。
- **生命周期**：System 注册存续期 = Init 至 Shutdown（AN-5 编排）；Stats 累计面随模块生命周期；帧内临时随 FrameArena 帧末重置。

---

## 4. 关键时序流程

- **系统注册（初始化，[Game]，AN-5 转发）**：AN-5.Init → RegisterAnimationSystems → 读写集声明落库 → ECS-R05 校验通过（失败 = App 启动终止）；Zone 句柄由 AN-5 登记供给。
- **每帧执行（顶层 §4.2 权威展开，ECS §4.2 流水线锚定）**：
  ```
  [Game 帧 N · S1 同步点] 结构变更命令 flush 后
  → RunSystems(PrePhysics) → RunSystems(PostPhysics)   （本叶无系统登记，流水线原样经过）
  → [S2 同步点] CommandBuffer flush + 事件派发
  → RunSystems(World&, PreRender)                       ← 本叶 SystemExecute 执行点（S2 之后）
      → Query 遍历激活播放器 → AN-2 代际校验取视图（失效 → 绑定姿态回退 + 计数）
      → timeSec 推进（dt=FrameTime）→ weightA 推进 → AN-3 双 clip 求值混合
      → GetMutable<PoseOutput> 写 localPose（唯一写路径）→ 授权写回 AnimPlayerState 时序字段
      → 终态收敛点发布 AnimationClipFinished（Core 总线，下一同步点派发）
  → 渲染提取：Renderer ExtractFrame 经 ECS 查询拉取 PoseOutput（数据拉取，API-R05 通道 1；
    Renderer 不 include Animation 头，仅见组件类型）
  ```
- **Zone 打点时序**：SystemExecute 入口 Begin(SampleMs) → 求值段包裹 Begin/End(BlendMs) → 出口 End(SampleMs)——仅 2 Zone/帧。
- **降级编排时序**：视图失效 → skip 本帧采样 + skippedSamples++ → 输出绑定姿态（AN-3 回退路径）→ 下帧重校验（不崩溃，MEM-R04 代际保证）。
- **关停时序**（被 AN-5 编排）：停产帧最后一次 RunSystems 完成 → 本叶无自有 Job 等待步（串行默认；AN-ARB-4 若落定并行，则此处插入取消/等待 + 有界超时 THR-R08——落定前不预设实现）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 播放中句柄失效（热重载期/驱逐竞态窗口） | AN-2 视图空可选值 → 本帧输出绑定姿态 + skippedSamples 计数；下帧重校验 | 不崩溃（句柄代际结构性保证，MEM-R04） |
| 读写集漏声明/写集冲突 | 启动期 ECS-R05 校验失败 = App 启动终止 | 工程错误，不静默放行 |
| PoseOutput 写冲突（系统外写企图） | 本叶为唯一写路径（结构性封口）；启动期校验兜底 | 不静默放行 |
| 采样耗时超预算 | Perf 面板红色 + Zone 数据定位；**不截断采样（正确性优先）** | 并行化 = AN-ARB-4（落定前不预设） |
| 稳态堆分配 >0（MemTag 监控） | PERF 面板按 Tag=Animation 定位分配点（AN-ARB-3 方案 C，MemTag v1.2） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现零分配 |
| 淡化对去重键冲突（同实体同帧重复 CrossFade） | 去重分组取最后一次声明（AN-1 覆盖语义对齐） | DEBUG 计数；不崩溃 |
| 非法 stage 调用 SystemExecute | Debug 断言（仅 PreRender 合法） | Release 构建为空操作（不执行不崩溃） |
| 事件总线发布时总线未就绪（关停窗口） | 发布面静默丢弃 + DEBUG 计数 | 关停期事件非持久语义；不崩溃 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 采样+混合（Game 线程串行默认，S2 后 PreRender 单执行点） | **≤0.5ms @200 蒙皮实体×64 骨** | PERF-R02 Game 线程 8ms 预算分配（≤6%）；AN-ARB-4 若并行收紧至 ≤0.2ms；AN-ARB-5 若落定双阶段按阶段 ×2 重算 |
| 单实体编排开销（本叶自身，不含 AN-3 求值） | ≤0.3µs/实体（Query 迭代 + 校验调度 + 写回） | 与 AN-3 单实体 ≤2.5µs 合计构成单实体全链 ≈2.8µs |
| PoseOutput chunk 占用 | 128 骨 ≈5.1KB/实体（16KB chunk ≈3 实体/chunk） | AN-ARB-1 方案 A 落定后为已接受设计代价；蒙皮 archetype 隔离为设计约束（非缺陷） |
| 打点开销 | ≤100ns/Zone，仅 2 Zone/帧 | 06 §3 CPU Zone 口径（调用归属 Animation→Profiler 观测边） |
| 稳态堆分配 | 0/帧（临时仅 FrameArena，Tag=Animation） | MEM-R05 |
| 主线程 IO 等待 | 0（本叶无 Asset 直连，经 AN-2 接缝） | ASSET-R02/R06 |

- **热点**：Query 遍历、代际校验调度、PoseOutput 写回（40B×boneCount 拷贝）、Zone 包裹段；热点主体在 AN-3 求值（二分寻轨/Slerp）。
- **性能风险点**（顶层 §6 落位）：① 200+ 蒙皮实体时串行采样逼近预算（并行采样 = AN-ARB-4 预案）；② PoseOutput chunk 压力（AN-ARB-1 方案 A 落定后为已接受代价，MAX_POSE_BONES 调整须回归 chunk 矩阵）；③ CrossFade 多实例并发淡出权重求值重复计算（淡化对去重编排在本叶，internal）。
- **压测验收**（进回归基准，06 §3 联动）：200 蒙皮实体×64 骨×4 clip 交叉淡化 @60fps，sampleMs 中位 ≤0.5ms；30 分钟长跑零泄漏、稳态零堆分配（MemTag 速率表，Tag=Animation）；确定性回放逐位一致。

---

## 7. 序列化/持久化规则

- 本叶**无自有持久化格式**；PoseOutput 不序列化（每帧派生数据）；本叶不登记序列化钩子（归 AN-5）；
- AnimationStats/事件载荷为内存观测数据，零持久化面。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | RegisterAnimationSystems 读写集落库与 Query 一致性；单 clip 循环/单次播放时间线推进（dt 同源 FrameTime）；CrossFade weightA 1→0 单调推进与终态收敛（收敛点发布 AnimationClipFinished）；倒放取模循环；SetNormalizedTime 后采样跳转；PoseOutput 写回值 == AN-3 产出值 |
| 边界 | 激活播放器数=0（零遍历空跑）；boneCount=0/1/MAX_POSE_BONES；非 PreRender stage 调用断言；S1~S2 之间不执行验证（流水线位置用例）；同一实体同帧重复 CrossFade 去重分组 |
| 异常 | 句柄代际失效→绑定姿态回退 + skippedSamples 计数（下帧重校验）；AN-2 视图空可选值降级链；事件总线关停窗口发布丢弃；写集漏声明→启动失败（ECS-R05 联测） |
| 并发 | **采样系统写集校验（PoseOutput 外部写路径扫描 = 零）**；[Any] 只读查询（GetPlaybackInfo/QueryAnimationStats）与 [Game] 采样写并发无数据竞争（E-ARB-5 授权模型用例）；**S2 同步点 flush 后取 QueryView 一致性**（采样系统于 PreRender 阶段执行，ECS §4.2 口径）；若 AN-ARB-4 落定并行：分块写互斥/Job 超时降级串行（预案用例，落定前不实现） |
| 性能 | §6 压测项进回归基准（sampleMs 中位 ≤0.5ms @200 实体）；sampleMs/blendMs Zone 与 AnimationStats 对账；单实体编排 ≤0.3µs 回归；chunk 占用随 MAX_POSE_BONES 矩阵回归 |
| 合规 | **Asset 符号零引用扫描（接缝唯一性——本叶直连 Asset 明令禁止）**；PoseOutput 系统外写路径零扫描（结构性禁令）；Zone 仅 2 处审计（低侵入口径，调用归属 Animation→Profiler 观测边）；直接 new/delete 零引用（MEM-R01）；MemTag 记账仅 Tag=Animation（AN-ARB-3 方案 C，v1.2 枚举合规扫描）；Renderer/Scene/Editor 符号零引用（DEP-R01/R02）；根运动/状态机/混合树符号零引用（AN-6/AN-9 禁清单） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| （沿用）AN-ARB-4 | 采样线程归属：Game 线程串行（当前唯一默认实现，≤0.5ms 预算内）vs Job 并行分块采样（写集授权并行写，E-ARB-5 方案 A 已具备授权基础；收益=大实体数缩短帧尾，代价=写回同步与超时降级复杂度） | **waiting-arbitration（未决议，维持上位登记）**——本叶按串行默认实现，不预设；落定后叶内修订（SystemExecute 分块 + 关停等待步插入） | THR-R02 v2/ECS-R05/§6 预算 | 不预设结论（上位工单权威） |
| （沿用）AN-ARB-5 | 执行阶段：仅 PreRender 单执行（当前，S2 flush 后）vs PrePhysics+PreRender 双阶段（逻辑用姿态与渲染用姿态分离） | **未决议，维持可对标工单登记**（R2 澄清：方案 B 不触碰 SystemStage v1-frozen 冻结面——纯双倍预算与 A/B 姿态一致性权衡） | §6 预算（×2 重算）、A/B 姿态一致性 | 不预设结论（可对标工单，非裁决项） |
| （沿用）AN-ARB-7 | 骨骼级联/palette 计算归属：Animation 仅输出局部姿态（当前，级联归消费方提取期）vs Animation 输出世界姿态/palette（消费方零成本，代价=非蒙皮消费方承担级联成本 + 采样预算上浮） | **waiting-arbitration（未决议，维持上位登记）**——本叶零级联实现 | AN-1 PoseOutput 语义表述、Renderer 提取期 | 不预设结论（上位工单权威） |
| AN4-1 | AnimPlayerState 时序字段写回粒度：本叶整组件授权写回（timeSec/fadeTimeSec/weightA 一次写）vs 仅时序字段写入器（防控制位误写） | A=整组件写（GetMutable 授权模型内，简单直接；控制位由 AN-1 独占约定承载）；B=字段级写入器（防越权清晰，接口面复杂化） | THR-R02 v2 授权面、AN-1/AN-4 分工 | 倾向 A（E-ARB-5 授权模型语义即组件级；字段分工经 §8 合规扫描兜底） |
| AN4-2 | 淡化对去重编排落位：本叶编排（当前）vs 下沉 AN-3 纯函数分组 | A=本叶编排（去重需要遍历上下文与缓存判断，属编排职责；AN-3 保纯函数无状态）；B=AN-3 分组（破坏纯函数面/引入状态） | AN-3 纯函数边界、§6 风险点③ | 倾向 A（B 与 AN-3 零状态约束冲突，登记留档） |
| AN4-3 | 事件发布时机：状态翻转点即时发布（当前，下一同步点派发消费）vs 帧末统一批发布 | A=翻转点即时发布（语义精确，收敛即通知）；B=帧末批量（减少总线调用次数，代价=延迟 + 翻转上下文丢失） | DEP-R09 事件语义、消费方感知延迟 | 倾向 A（单执行点内事件量有限——每实体收敛一次，批量收益不显著） |
| AN4-4 | AnimationStats 采集/聚合拆分：本叶采集+AN-5 聚合（当前默认，split_L1 预留裁剪方向）vs 本叶采集+聚合一体 | A=拆分（AN-4 超限时的既定裁剪方向，观测面收敛 AN-5）；B=一体（少一层接缝，代价=AN-4 体量上升） | AN-5 观测面、AN-4 行数预算 | 倾向 A（split_L1 §4 越界风险点预留方向；当前 250 行内 A/B 均可，超限时执行 A——实现期决策留档） |
