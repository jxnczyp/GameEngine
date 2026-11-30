# Animation 模块 · 第一层拆分文档（split_L1）

> 上位文档：[animation_module_detailed_design.md](../animation_module_detailed_design.md) v1.2（评审 R2 通过 + R3 ⑪~⑲批次决议回填：**AN-ARB-1=A / AN-ARB-3=C / AN-ARB-6=A / AN-ARB-9=A**）
> 依赖规则权威：[01_modules_dag.md](../01_modules_dag.md) §3.1 + [global_deps.md](../global_deps.md) v1.4（`animation: [core, math, asset, ecs, profiler]`；profiler 为显式允许观测边——业务打点调用归属此边，Zone 原语设施经 Animation→Core 边，详设 §2.5 双通道口径）
> 拆分者：module-splitter　状态：**v1.0 待 engine-architecture-guardian 校验**（依赖方向、循环依赖、粒度合理性）
> 拆分文档随叶子冻结落卷（2026-11-29，9 新模块叶子批次）一并冻结
> 约束遵守声明：本文档只做拆分（职责边界 + 禁止清单 + 行数预估），不设计 API 细则、不写时序、不写代码；层内依赖全部落在父模块 DAG 允许集合内（global_deps v1.4 五边）。

---

## 1. 拆分依据

1. **职责来源**：详设 §1.1 —— Animation = "动画资源 + 播放状态 → 每帧姿态"的求值器；ECS+Asset 双消费，数据拉取不推送，输出姿态经 ECS 组件供上层消费。
2. **天然断层**：详设内容存在四条低耦合轴线，按"数据/职责"切分（非按文件位置）：
   - **播放控制轴**（§2.1 v1-frozen 组件布局 + 播放原语签名）：三 POD 组件类型定义点 + Play/Stop/CrossFade/SetSpeed/SetNormalizedTime/GetPlaybackInfo——O(1) 状态翻转面，与采样求值零共享算法状态；**根运动 API 预留位（AN-6 方案 A）天然落位于此契约面**；
   - **资源消费轴**（§2.3 + §4.3 异步路径）：clip 加载/Pinned 驱动/句柄代际校验/同步点结算/帧末对账——单一对接 Asset 的接缝，其余叶不触碰 Asset 符号；
   - **求值算法轴**（§2.4 插值语义）：轨道二分寻轨、Slerp 短弧 + Lerp、权重曲线、越界丢弃/缺轨回退——纯函数面，无 ECS 无 Asset，输入输出皆值语义；
   - **系统编排轴**（§2.2 采样系统 + §4.2 每帧展开）：读写集声明、PreRender 单执行点、GetMutable 授权写、事件发布、Stats 更新——唯一 PoseOutput 写路径所在。
   - 另有横切面**模块生命周期与观测**（§4.1 Init / §4.4 关停 / §2.5 观测），体量不足以各叶分摊注册逻辑，独立成叶收敛 Init/Shutdown 唯一入口。
3. **仲裁决议对拆分的影响**：
   - AN-1 方案 A（PoseOutput 固定容量内联组件 128 骨为唯一权威载体）：**不设姿态池/快照共享子块**；载体常量与布局定义归播放控制契约叶，chunk 压力为已接受设计代价（详设 §6），不产生额外子块；
   - AN-3 方案 C（MemTag=Animation）：**不设独立记账子块**——Tag 落位为模块级约定（见 §2 MemTag 落位段），分配点仅存在于求值/编排两叶的 Arena 临时；
   - AN-6 方案 A（根运动仅 API 预留位、不实现）：**不设根运动子块**——预留位以注释性占位落位播放控制契约叶，零签名参数、零实现；
   - AN-9 方案 A（仅播放原语 + 双 clip CrossFade）：**不设混合树/状态机子块**——状态机/蓝图/混合树归游戏逻辑与 Editor 领域，在播放控制叶禁止清单中显式封口。
4. **AN-ARB-2/4/5/7 未决议项对拆分零影响**：骨骼定义资源形态（AN-2）、采样线程归属（AN-4）、执行阶段（AN-5）、级联归属（AN-7）均为叶内实现口径工单，不改变叶边界——split 层按详设默认表述（并入 .kanim / Game 串行 / 仅 PreRender / 仅输出局部姿态）登记，落定后仅在叶内修订，无需重拆。
5. **粒度务实原则**：详设 344 行，预估业务 C++ 总量 ≈1230 行；**5 叶子为合理区间，全部 ≤500 行，无需 split_L2**。

## 2. 子模块总览

| # | 子模块 | 标记 | 预估业务 C++ 行数 | 是否豁免 |
|---|---|---|---|---|
| AN-1 | 组件契约与播放原语（playback_primitives） | 【叶子，停止拆分进入精细设计】 | ~280 | 否 |
| AN-2 | 资源消费与句柄结算（clip_lifecycle） | 【叶子，停止拆分进入精细设计】 | ~250 | 否 |
| AN-3 | 轨道求值与插值核心（track_evaluator） | 【叶子，停止拆分进入精细设计】 | ~240 | 否 |
| AN-4 | 采样系统与姿态输出（sampling_system） | 【叶子，停止拆分进入精细设计】 | ~250 | 否 |
| AN-5 | 模块生命周期与观测（module_lifecycle） | 【叶子，停止拆分进入精细设计】 | ~210 | 否 |

合计 ≈1230 行。**全部叶子 ≤500 行，满足停止条件，无需 split_L2**。

内部依赖关系（Animation 层内，仅允许单向；**记法统一：A→B = A 依赖 B**，箭头指向被依赖方）：

```
契约底座（AN-1 为层内唯一类型定义点，零层内出边）：
AN-1 (组件契约与播放原语) ◀── 被以下各叶消费 ──
  AN-2 → AN-1（组件读写）
  AN-3 → AN-1（BoneLocalPose 等值类型）
  AN-4 → AN-1（组件读写集）
  AN-5 → AN-1（注册/关停面）

求值链：
AN-4 (采样系统) → AN-3 (轨道求值核心)     # 编排层调用纯函数求值面
AN-4 → AN-2 (资源消费)                    # 代际校验取只读视图
AN-5 (生命周期) → AN-4 (采样系统注册/关停等待)
AN-5 → AN-2 (关停期 ReleaseClip 逐一结算)
```

层内边集 = {AN-2→AN-1, AN-3→AN-1, AN-4→AN-1, AN-4→AN-2, AN-4→AN-3, AN-5→AN-1, AN-5→AN-2, AN-5→AN-4}——全部单向，无环。**AN-1 为纯契约底座（零层内出边）**；AN-2 为 Asset 唯一接缝叶；AN-3 为纯求值面（无 ECS 无 Asset 无 Profiler）；AN-4 为唯一 PoseOutput 写路径；AN-5 为唯一 Init/Shutdown 入口。

**MemTag=Animation 落位（AN-3 方案 C）**：模块级约定 = 本模块一切自有分配面记账 Tag=Animation（宪法 v1.5 MemTag v1.2 枚举）；具体分配点仅两处——AN-3/AN-4 的帧内求值临时（Core FrameArena 线性分配，MEM-R02 禁跨帧持有，稳态零堆分配 MEM-R05）；AN-1/AN-2/AN-5 设计为零分配面（组件驻留 ECS chunk 记账归 Tag=ECS 宿主口径，不重复记账）。MemTag 合规扫描（详设 §8）以"仅 Tag=Animation"在 AN-5 观测面核账。

**根运动 API 预留位落位（AN-6 方案 A）**：唯一落位 = AN-1 契约头（注释性占位，v1 零根运动签名参数、零实现、零根运动语义；消费方按局部姿态自行处理位移归属）。其余四叶禁止清单均封口根运动实现。

**状态机归游戏逻辑/Editor 边界注记（AN-9 方案 A）**：Animation 全层仅提供播放原语（播放/停止/交叉淡化/速率/时间控制）+ 双 clip CrossFade；状态机/蓝图/混合树/1D 混合/加法混合原语 v1 不做、禁止自行实现（纳入须职责扩权仲裁）——该边界在 AN-1 禁止清单显式封口，Editor/App 消费方经播放原语在上层自行构建状态逻辑。

---

## 3. 叶子明细

### AN-1 组件契约与播放原语（playback_primitives）

- **单一职责**：三 POD 组件类型（SkeletonRef/AnimPlayerState/PoseOutput）与 MAX_POSE_BONES 常量的**层内唯一类型定义点**；播放原语 Play/Stop/CrossFade/SetSpeed/SetNormalizedTime/GetPlaybackInfo 的 O(1) 状态翻转实现；错误码 Animation 段（0x000B_xxxx）映射；根运动 API 预留位（注释占位）。
- **职责边界**：
  - 做：组件 POD 定义（v1-frozen 布局，ECS-R02 纯值语义）、播放原语实现（仅翻转 AnimPlayerState，不触骨骼数据；失败表达统一 Result<void>，详设 R2 建-2 口径）、GetPlaybackInfo 只读查询（[Any]，无失败路径）、错误码 ClipNotReady/SkeletonMismatch/PlayerNotFound 映射（EntityInvalid 复用 Core 通用段）、**根运动预留位注释占位（AN-6 方案 A：v1 不做、不实现、无根运动语义，签名面零根运动参数）**；
  - 不做：clip 资源结算（Retain/Unpin 归 AN-2，Play 仅记录待绑定 Guid 对，同步点批量结算不在本叶）、采样求值与 PoseOutput 写（归 AN-4）、曲线插值算法（归 AN-3）、组件注册/序列化钩子（归 AN-5）；
  - **状态机边界注记（AN-9 方案 A）**：本叶为混合深度边界落地面——仅播放原语 + 双 clip CrossFade；状态机/蓝图/混合树/1D/加法混合原语禁止在本叶出现。
- **详设章节映射**：§2.1 全部（组件类型 + 播放控制 + 错误码 + AN-6 决议口径）、§2.6 ABI 总表组件/签名行、§3.4 禁持条款第一条、§8 测试点"正常/边界"中播放控制类用例。
- **依赖**：层内零出边（纯契约底座）；模块级 Core（Result/Handle/EntityInvalid 通用段）、Math（Vec3/Quat 值类型）、ECS（Entity/World 组件访问授权模型）。**Asset 符号零引用**。
- **禁止调用清单**：Asset 全部符号（结算归 AN-2）；采样/求值任何符号（AN-3/AN-4 私有面）；Scene/Renderer/Physics/Editor 一切符号（DEP-R01 无登记边）；PoseOutput 写（本叶不写姿态——唯一写路径在 AN-4）；状态机/混合树/1D 混合/加法混合原语实现（AN-9 方案 A 禁止）；根运动任何实现（AN-6 方案 A，仅注释占位）。
- **预估业务 C++ 行数**：~280（组件 POD + 常量 ~120 + 播放原语六 API ~120 + 错误码映射/预留位 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AN-2 资源消费与句柄结算（clip_lifecycle）

- **单一职责**：模块对 Asset 的**唯一接缝**——clip 加载/释放（EnsureClipLoaded/ReleaseClip）、播放期 Pinned 驱动、同步点 Retain/Release 批量结算（Asset §2.5 SubmitRefDeltas 口径）、句柄代际校验与只读视图供给、帧末 Pinned 对账兜底。
- **职责边界**：
  - 做：EnsureClipLoaded（Load<AnimationClip> 异步语义，ASSET-R02 禁同步）、ReleaseClip（Unpin + 引用结算）、同步点批量结算提交、每帧代际校验取只读轨道视图（禁跨同步点缓存 Record 内部指针）、ClipNotReady/加载 Failed/句柄失效三降级路径的计数与视图兜底、实体销毁时 Pinned 漏项帧末对账（Retain/Release 守恒，Asset §8）、热重载代际感知（ASSET-R05，句柄不变内容换版，无契约动作）、AN-ARB-2 未决项登记面（骨骼定义资源默认表述=并入 .kanim 子格式扩展字段）；
  - 不做：轨道数据解析/寻轨（归 AN-3，本叶只交付只读视图）、播放状态翻转（归 AN-1）、采样期 Zone 打点（归 AN-4）、Asset LRU 驱逐决策（驱逐权归 Asset，本叶无）。
- **详设章节映射**：§2.3 全部、§4.3 异步路径全部、§3.2 资源数据所有权、§3.4 禁持条款第二条、§5 表 clip 未 Ready/加载 Failed/句柄失效/实体销毁四行、§8 测试点"资源"类。
- **依赖**：AN-1（组件读写：SkeletonRef/AnimPlayerState 的 Guid 消费）；模块级 Asset（Load/Unpin/SetPinned/SubmitRefDeltas/LoadState/GetFailure）、Core（Result/Handle/EventBus 消费 AssetLoaded 事件）。
- **禁止调用清单**：Math 姿态语义符号（Slerp/Lerp/Quat 插值——本叶不解算）；PoseOutput 写；LoadSync 任何调用点（ASSET-R02，LoadSync 白名单零登记）；Asset Record 内部指针/cpuBlob 指针跨同步点持有（禁持条款，只允许 Guid/AssetHandle）；Asset LRU 驱逐接口（无驱逐决策权）；采样/求值/播放原语内部符号。
- **预估业务 C++ 行数**：~250（Ensure/Release + Pinned 驱动 ~120 + 代际校验只读视图 ~60 + 降级计数与对账 ~70）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AN-3 轨道求值与插值核心（track_evaluator）

- **单一职责**：纯函数求值面——clip 轨道二分寻轨、线性/阶跃两族插值、归一化时间与 loop 取模、speed 负值倒放、Quat Slerp 短弧 + Lerp 双 clip 混合、权重曲线推进、骨骼越界丢弃、缺轨绑定姿态回退；输入输出皆值语义。
- **职责边界**：
  - 做：轨道求值（v1 仅线性关键帧 + 阶跃两族，曲线族扩展 v1-evolving）、时间归一化/取模/倒放语义（§2.4 v1-frozen）、双 clip 权重混合（weightA 线性 1→0，CrossFade 终态收敛）、越界轨道丢弃 + DEBUG 告警计数、缺轨输出绑定姿态、确定性求值（Slerp 短弧 v1-frozen，回放逐位一致）、淡化对去重的实现预留（详设 §6 风险点③，internal）；
  - 不做：组件读写（输入由 AN-4 传入值/只读视图，本叶无 ECS 符号）、句柄校验（归 AN-2）、Zone 打点（Zone 调用点在 AN-4 编排层包裹，本叶纯函数不可观测污染）、PoseOutput 写（产出值交 AN-4 落盘）。
- **详设章节映射**：§2.4 全部、§2.6 ABI"轨道求值实现/混合权重曲线实现"internal 行、§5 表骨骼集不匹配行（算法侧）、§6 热点函数前二项与单实体求值预算 ≤2.5µs、§8 测试点"插值语义/边界"算法类用例。
- **依赖**：AN-1（BoneLocalPose 等值类型）；模块级 Math（Quat Slerp 短弧/Vec3 Lerp——批量组织归本叶调用方口径，Math quat 叶 §6）；**ECS/Asset/Profiler 符号零引用**（纯求值面）。
- **禁止调用清单**：ECS 一切符号（无 World/Entity/Query——纯函数）；Asset 一切符号（只消费传入只读视图值）；Profiler Zone（打点在 AN-4）；PoseOutput 组件写；任何堆分配（临时仅 Core FrameArena 线性分配，MEM-R05，**分配记账 Tag=Animation**）；状态机/混合树概念（AN-9 边界）。
- **预估业务 C++ 行数**：~240（寻轨 + 两族插值 ~90 + 时间语义 ~30 + Slerp/Lerp 混合与权重曲线 ~80 + 越界/缺轨回退 ~40）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

### AN-4 采样系统与姿态输出（sampling_system）

- **单一职责**：采样 System 的编排与唯一 PoseOutput 写路径——系统注册与读写集声明（ECS-R05）、PreRender（S2 后）单执行点帧遍历、timeSec/weightA 推进、求值调度（调 AN-3）、GetMutable 授权写 localPose、AnimationClipFinished 事件发布、Stats 更新。
- **职责边界**：
  - 做：RegisterAnimationSystems 实现（读写集声明：读 SkeletonRef+AnimPlayerState，写 PoseOutput；漏声明=启动失败）、S2 后 PreRender 阶段遍历激活播放器（dt 来自 FrameTime）、调 AN-2 代际校验取视图、调 AN-3 双 clip 求值、GetMutable<PoseOutput> 写回（E-ARB-5 方案 A 授权模型，**全模块唯一 PoseOutput 写路径**）、状态翻转点发布 AnimationClipFinished（经 Core 总线，DEP-R09）、SampleMs/BlendMs 两 Zone 打点（调用归属 Animation→Profiler 观测边，≤100ns/Zone 仅 2 Zone/帧）、AnimationStats 采集面（sampleMs/blendMs/skippedSamples 计数）、降级编排（校验失败本帧绑定姿态 + 计数）、单实体求值预算内串行默认（Job 并行 = AN-ARB-4 未落定，不预设）；
  - 不做：播放状态翻转（归 AN-1，只读 AnimPlayerState 推进后的值由本叶经授权写回）、结算/Pinned（归 AN-2）、插值算法本体（归 AN-3）、组件注册/Zone 登记（归 AN-5）、级联/palette 计算（AN-ARB-7 默认归消费方，本叶零实现）。
- **详设章节映射**：§2.2 全部、§4.2 每帧更新 Animation 侧展开全部、§3.3 帧内临时、§5 表句柄失效/PoseOutput 写冲突/采样超预算行、§6 预算表前三行与风险点①、§8 测试点"并发/性能"类。
- **依赖**：AN-3（求值核心）、AN-2（只读视图与校验）、AN-1（组件类型）；模块级 ECS（Query/GetMutable/SystemStage）、Core（FrameTime/EventBus/FrameArena——**Arena 分配记账 Tag=Animation**）、Profiler（观测边打点调用）。
- **禁止调用清单**：Asset 一切符号（经 AN-2 接缝，本叶直连 Asset = 接缝泄漏）；播放控制 API 内部实现（只读播放状态）；PoseOutput 采样系统外写路径预留（任何"消费方写/Editor 写"形态禁止，结构性禁令 §3.4）；Renderer/Scene/Editor 感知与符号（姿态经 ECS 数据拉取，API-R05 通道 1）；GPU 蒙皮/级联 palette 计算（AN-ARB-7 未决，默认消费方做）；Job 并行化自作主张（AN-ARB-4 落定前不预设）；状态机/混合树概念（AN-9 边界）；根运动实现（AN-6）。
- **预估业务 C++ 行数**：~250（系统注册+读写集 ~40 + 帧遍历编排/推进 ~70 + 校验调度与写回 ~70 + 事件/Stats/Zone ~70）。
- **豁免标注**：无（若精细设计超限，裁剪方向优先 = Stats 采集外置 AN-5 观测面，届时再评估，非本层决策）。
- **标记**：【叶子，停止拆分进入精细设计】

### AN-5 模块生命周期与观测（module_lifecycle）

- **单一职责**：模块唯一 Init/Shutdown 入口与观测统计面——三组件类型注册、采样系统注册转发、序列化钩子登记（提供给 Scene）、Profiler Zone 登记、关停序列（停产帧全停 + Pinned 逐一释放 + 有界超时）、QueryAnimationStats。
- **职责边界**：
  - 做：Init（组件类型全局注册 ECS-R06，冲突=App 启动终止；转发 RegisterAnimationSystems；ComponentSerializerHooks 三组件登记——PoseOutput 不序列化（每帧派生数据）；SampleMs/BlendMs 两 Zone 登记；预算 <50ms）、关停（停产帧最后一次 RunSystems 后：全部激活播放器 Stop → Pinned clip 逐一 ReleaseClip——调 AN-2，资源销毁权归 Asset evictor 防双重销毁；有界超时 THR-R08；组件注销随 World 析构）、QueryAnimationStats/AnimationStats 聚合（[Any] 只读，性能面板数据源）、MemTag=Animation 记账核账面（§2 落位段执行点）、事件总线发布面持有确认；
  - 不做：每帧任何动作（帧内逻辑全部在 AN-4）、播放/采样/结算业务实现、根运动（预留位在 AN-1，本叶零实现）、组件序列化格式定义（字段清单登记归本叶，schemaId 沿用 Scene 0x0003，格式归 Scene）。
- **详设章节映射**：§4.1 初始化全部、§4.4 关停全部、§2.5 观测与错误码段（Stats/打点/事件/分段登记口径）、§7 序列化规则、§8 测试点"合规"类（MemTag/Zone/错误码段扫描核账）。
- **依赖**：AN-4（系统注册转发/关停等待）、AN-2（关停期 ReleaseClip）、AN-1（组件类型注册）；模块级 Core（Result/EventBus/FrameArena 约定）、ECS（R06 注册/序列化钩子契约）、Profiler（Zone 登记观测边）。
- **禁止调用清单**：帧内业务逻辑（一切采样/播放实现符号——本叶无每帧路径）；Renderer/Scene 一切符号（序列化钩子仅登记移交，Scene 遍历消费，ECS §7 契约）；Asset 直接结算（经 AN-2 接缝）；Math 求值符号；堆分配面（本叶零分配设计，Tag=Animation 仅核账不产生分配点）；根运动任何注册/实现（AN-6）。
- **预估业务 C++ 行数**：~210（Init 四登记项 ~80 + 关停序列 ~60 + Stats 聚合 ~40 + MemTag 核账/事件面 ~30）。
- **豁免标注**：无。
- **标记**：【叶子，停止拆分进入精细设计】

---

## 4. 拆分校验自查（提交 engine-architecture-guardian 前的预检记录）

| 检查项 | 结果 |
|---|---|
| 叶子预估行数 ≤500 | ✅ 280 / 250 / 240 / 250 / 210 |
| 是否需要 split_L2 | ❌ 不需要（最大叶 280 行） |
| 循环依赖 | ✅ 无：层内边集 = {AN-2→AN-1, AN-3→AN-1, AN-4→AN-1, AN-4→AN-2, AN-4→AN-3, AN-5→AN-1, AN-5→AN-2, AN-5→AN-4}（记法 A→B = A 依赖 B），全部单向；AN-1 为纯契约底座零层内出边；模块级依赖全部落在 global_deps v1.4 允许集合 [core, math, asset, ecs, profiler] 内 |
| 依赖接缝唯一性 | ✅ Asset 唯一接缝 = AN-2（AN-1/AN-3/AN-4/AN-5 禁止清单均封 Asset 符号，AN-4 直连 Asset 明令禁止）；PoseOutput 唯一写路径 = AN-4（§3.4 结构性禁令落位）；Init/Shutdown 唯一入口 = AN-5 |
| 豁免项 | 无【拆分豁免，待仲裁】标记——模块强内聚点（播放原语六 API、求值核心、采样编排）均可压至 500 行内，无需豁免 |
| 决议落实 | AN-1 方案 A → 无姿态池/快照子块，载体常量与布局落位 AN-1；AN-3 方案 C → MemTag=Animation 落位段（§2）+ AN-3/AN-4 分配点标注 + AN-5 核账面；AN-6 方案 A → 预留位唯一落位 AN-1，五叶禁止清单封根运动实现；AN-9 方案 A → 无混合树/状态机子块，AN-1/AN-3/AN-4 禁止清单封口 |
| 未决议工单影响 | AN-ARB-2/4/5/7（骨骼资源形态/线程归属/执行阶段/级联归属）均为叶内口径工单，不改变叶边界；AN-ARB-8 为文档批处理项（Core §2.2 + engine_rules.yaml 回填 0x000B），非本层产出 |
| 详设文档改动 | 未修改 |
| API/时序/代码 | 未设计（仅职责边界、依赖接缝与禁止清单，符合拆分约束） |
| 状态机/Editor 边界注记 | ✅ §2 边界注记段 + AN-1/AN-3/AN-4 禁止清单三处封口（状态机/蓝图/混合树/1D/加法混合归游戏逻辑与 Editor） |
| 越界风险点提示 | AN-4 为最可能超限叶（编排+降级+事件+Stats），已预留裁剪方向（Stats 采集外置 AN-5）；AN-2 对账逻辑若超限，裁剪方向 = 降级计数表数据化 |

**待办**：本文档 v1.0 提交 engine-architecture-guardian 校验（依赖方向、循环依赖、粒度合理性）；通过后五叶进入 module-designer 精细设计。精细设计必落项：① AN-1 根运动预留位的注释性占位写法（零签名参数）；② AN-2 禁跨同步点持指针与 LoadSync 零调用点（机读扫描项）；③ AN-3 确定性求值（Slerp 短弧 golden 对账 1e-6）；④ AN-4 读写集声明完整性（漏声明=启动失败）与 Zone 仅 2 处审计；⑤ AN-5 MemTag=Animation 核账与 PoseOutput 不序列化登记。
