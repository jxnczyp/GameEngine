# Animation 叶子详设：AN-5 模块生命周期与观测（module_lifecycle）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[animation_module_detailed_design.md](../animation_module_detailed_design.md) v1.2 §4.1 初始化全部 / §4.4 关停全部（THR-R09 段位）/ §2.5 观测与错误码段口径 / §3.1 MemTag 落位 / §7 序列化规则 / §8 测试点"合规"类 · [ECS](../ecs_module_detailed_design.md) §5（工程错误）/ §7（ComponentSerializerHooks 契约）· [Core](../core_module_detailed_design.md) §2.10（Zone 登记）
> 拆分引用：[split_L1.md](split_L1.md) §3 AN-5 行（**唯一 Init/Shutdown 入口**；层内边 AN-5→AN-1/AN-2/AN-4）
> 宪法锚点：ECS-R06（全局注册）/ ECS-R05 / THR-R01/R08/R09 / API-R04 / MEM-R01/R05 / 06 §3（Zone 口径）· MemTag 引用：宪法 v1.5 / MemTag v1.2（20 值枚举，Tag=Animation 第 12 值——**本叶为零分配面，承担 Tag=Animation 核账执行点**）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈210 行（**≤500 达标，零豁免**）
> 决议内化（MODULE-BATCH-ARB11-19）：**AN-ARB-3 = 方案 C**（MemTag=Animation——本叶为核账面执行点，§2 落位段）；**AN-ARB-6 = 方案 A**（根运动预留位唯一落位 AN-1，本叶零根运动注册/实现）；**AN-ARB-9 = 方案 A**（本叶零混合树/状态机注册面）；**AN-ARB-1 = 方案 A**（三组件注册即含 PoseOutput 固定容量内联载体）；采样时序对齐 ECS §4.2 权威流水线（本叶转发注册，执行点归属 AN-4）；错误码 0x000B 段指 Core §2.2 权威登记

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，提交 engine-architecture-guardian 叶子评审；§9 含 AN-LEAF-1 装配注入落位引用 |
| guardian 叶子评审 | 评审通过 | 新模块第一批叶子评审（2026-11-29，归档 MODULE1-LEAF-RELEASE.md）：无硬违规，叶内 internal 权衡（AN5-1~AN5-4）放行；AN-LEAF-1 已判定=A（归档 AN-LEAF-1.md）；文档级缺口 = AN-2.SyncSettle 驱动编排点对齐注记 + §9 改标，归批处理 BP-2/BP-3/BP-4 回填（本批回填，未冻结落卷） |

---

## 1. 模块定位与边界

### 1.1 单一职责

模块**唯一 Init/Shutdown 入口**与观测统计面：三组件类型注册、采样系统注册转发、序列化钩子登记（提供给 Scene）、Profiler Zone 登记、关停序列（停产帧全停 + Pinned 逐一释放 + 有界超时）、QueryAnimationStats/AnimationStats 聚合、MemTag=Animation 记账核账面、事件总线发布面持有确认、AN-1 就绪查询面装配注入（AN-LEAF-1 已判定=A——装配期注入=正式机制）。

### 1.2 做什么 / 不做什么

- **做**：
  - **Init（[Game]，App 装配调用，预算 <50ms）**：
    - 三组件类型全局注册（ECS-R06：SkeletonRef/AnimPlayerState/PoseOutput——重名/ID 冲突 → Result 失败 = App 启动终止，ECS §5 工程错误口径）；
    - 转发 RegisterAnimationSystems（AN-4 面；ECS-R05 校验失败 = 启动失败）；
    - ComponentSerializerHooks 三组件登记提供给 Scene（Scene 遍历序列化，ECS §7 契约；**PoseOutput 不序列化**——每帧派生数据，登记即标注跳过）；
    - Profiler Zone 登记：SampleMs/BlendMs 两 Zone（低侵入打点；Zone 标识供给 AN-4 调用面；调用归属 = Animation→Profiler 观测边）；
    - AN-1 就绪查询面装配注入（AN-2.IsClipReady → AN-1 播放原语就绪判定——数据通路 = AN-LEAF-1 已判定=A（2026-11-29，guardian 判定，归档 AN-LEAF-1.md），装配期注入=正式机制，本项为本叶正式装配职责）；
    - 事件总线发布面持有确认（AnimationClipFinished 发布通道就绪性校验）；
    - 无资源加载、无 GPU 依赖（顶层 §4.1 口径）。
  - **关停（[Game]，THR-R09 段位）**：停产帧最后一次 RunSystems 完成后 → 全部激活播放器 Stop（AN-1 原语）→ Pinned clip 逐一 ReleaseClip（调 AN-2，Unpin + 结算；**资源销毁权归 Asset evictor**——本模块对 Asset 管辖句柄无 Destroy 权，防双重销毁）→ 有界超时（THR-R08）→ 组件注销随 World 析构（模块逆序析构段）→ 无自有帧尾安全队列依赖（无 GPU 资源）。
  - **观测**：QueryAnimationStats/AnimationStats 聚合（[Any] 只读，性能面板数据源；本叶聚合 AN-4 采集数据源——拆分口径见 §9 AN4-4 关联）；MemTag=Animation 核账面（模块自有分配面面板口径核账：AN-3/AN-4 FrameArena 临时为预期仅有的两个分配点）；错误码 0x000B 段登记口径确认（权威位置 = Core §2.2，回填批处理 = AN-ARB-8）。
- **不做**：每帧任何动作（帧内逻辑全部在 AN-4——本叶无每帧路径；AN-2.SyncSettle 编排驱动调用除外，见 §4 BP-2 落位注记）；播放/采样/结算业务实现（AN-1/AN-4/AN-2）；根运动（预留位在 AN-1，本叶零注册零实现）；组件序列化**格式**定义（字段清单登记归本叶，schemaId 沿用 Scene 0x0003，格式归 Scene）；0x000B 段登记表本体维护（Core §2.2 权威，AN-ARB-8 批处理项非本叶产出）。

### 1.3 允许依赖

- 层内：AN-4（系统注册转发/关停等待）、AN-2（关停期 ReleaseClip）、AN-1（组件类型注册面/播放原语 Stop 调用/就绪查询注入目标；split_L1 边集 AN-5→AN-1/AN-2/AN-4）；
- 模块级：Core（Result/EventBus/FrameArena 约定）、ECS（R06 注册/序列化钩子契约）、Profiler（Zone 登记观测边，global_deps v1.4 显式允许边）。

### 1.4 禁止依赖 / 禁止调用清单

- **帧内业务逻辑**（一切采样/播放/结算实现符号——本叶无每帧路径；AN-3 求值符号禁止）；
- Renderer/Scene 一切符号（序列化钩子仅登记移交，Scene 遍历消费，ECS §7 契约——本叶不 include Scene 面）；
- **Asset 直接结算**（经 AN-2 接缝——本叶直连 Asset = 接缝泄漏，机读扫描项）；
- Math 求值符号（Slerp/Lerp——本叶零算法面）；
- 堆分配面（**本叶零分配设计**：Tag=Animation 仅核账不产生分配点；MEM-R05）；
- 根运动任何注册/实现（AN-ARB-6 方案 A）；状态机/混合树注册面（AN-ARB-9 方案 A）；
- Physics/Audio/UI/Network/Navigation/Streaming/App/Editor 一切符号（DEP-R01）；
- 组件类型重注册/重复登记（幂等防护：已注册 → 具名失败，不静默）。

---

## 2. 对外公开 API 契约

> 本叶承载模块对外公开面的生命周期与观测组（顶层 §4.1/§4.4/§2.5）。零实现代码，签名级契约。
> **线程约束总口径（THR-R01）**：Init/Shutdown [Game]（App 装配/析构段调用）；QueryAnimationStats [Any]（只读聚合面）。

```
type AnimationConfig { maxPoseBones: u16 = 128; … }        // v1-evolving（只增；maxPoseBones
                                                            // 上限受 MAX_POSE_BONES=128 编译期
                                                            // 常量钳制，AN-ARB-1 方案 A 载体权威）
fn Init(config: AnimationConfig) -> Result<void>
  // [Game]（App 装配段）；预算 <50ms（无资源加载、无 GPU 依赖）；
  // 序列：三组件类型注册（ECS-R06，重名/ID 冲突 → Result 失败 = App 启动终止）
  //   → 转发 RegisterAnimationSystems（AN-4；ECS-R05 校验失败 = 启动失败）
  //   → ComponentSerializerHooks 三组件登记（PoseOutput 标注不序列化）
  //   → Zone 登记（SampleMs/BlendMs 两 Zone，Animation→Profiler 观测边）
  //   → AN-1 就绪查询面装配注入（AN-LEAF-1 已判定=A——装配期注入=正式机制）
  //   → 事件总线发布面持有确认 → Result<void>；
  // 任一登记失败 → 原子回滚已登记项 + 失败原因链（API-R04 不静默）
fn Shutdown() -> Result<void>
  // [Game]（THR-R09 段位：停产帧最后一次 RunSystems 完成后）；
  // 序列：全部激活播放器 Stop（AN-1 原语）
  //   → Pinned clip 逐一 ReleaseClip（AN-2 接缝；资源销毁权归 Asset evictor，防双重销毁）
  //   → 有界超时（THR-R08；超时 → 中断剩余项 + DEBUG 计数，不无限阻塞）
  //   → 组件注销随 World 析构（模块逆序析构段；无自有帧尾安全队列依赖——无 GPU 资源）
  //   → Result<void>（超时中断非 Fatal，报告经 DEBUG 计数承载）
fn QueryAnimationStats() -> AnimationStats
  // [Any]；性能面板数据源；无失败路径（未初始化 → 全零缺省值）；
  // AnimationStats { activePlayers; fadingPlayers; skippedSamples;
  //                  sampleMs; blendMs; pinnedClips; clipResidentBytes }   // v1-evolving 字段集
  // 聚合源：AN-4 采集面（sampleMs/blendMs/skippedSamples/activePlayers/fadingPlayers）
  //         + AN-2 结算面（pinnedClips）+ Asset 侧账本读面（clipResidentBytes——账本归 Asset，
  //           本叶零预算决策权，06 §2 "其他 15%" 份额内，MEM-R07 联动）
```

- **失败表达统一口径**：Init/Shutdown 一律 `Result<void>`，失败原因链经 MakeErr 走 Log（API-R04）；QueryAnimationStats 无失败路径。
- **MemTag 核账口径（AN-ARB-3 方案 C 执行点）**：本模块一切自有分配面记账 Tag=Animation（宪法 v1.5 / MemTag v1.2，20 值枚举第 12 值）；预期分配点仅 AN-3/AN-4 的帧内求值临时（FrameArena 线性分配）；chunk 内组件存储不重复记账（宿主口径归 Tag=ECS）；面板区分宿主 Tag 与模块自有分配 Tag（split_L1 §2 落位段执行口径）；本叶自身零分配点。
- **ABI 稳定标记**：Init/Shutdown 签名 = **v1-frozen**；AnimationConfig 字段集/AnimationStats 字段集 = v1-evolving（只增）；核账/装配注入实现 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：本叶无自有长生命周期数据对象（组件归 ECS archetype、资源归 Asset Record、求值临时归 FrameArena）；本叶仅持有登记句柄值（Zone 标识、系统注册回执）与 Stats 聚合缓存。
- **生命周期**：Init 起至 Shutdown 止；Stats 聚合缓存随模块生命周期；关停后 QueryAnimationStats 返回全零缺省值（不悬挂）。
- **指针/引用约束**：
  - 序列化钩子以 Hook 函数指针登记移交 Scene（指针生命周期 = Init 后至 Shutdown，注册方保证存活期覆盖——与 Asset 类型注册表同族口径）；
  - Zone 标识为句柄值（非裸指针外泄）；
  - MemTag：本叶零分配面（Tag=Animation 仅核账；若未来引入分配点一律 Tag=Animation，禁止借用 Temp/ECS）；
  - 组件裸指针/引用/unique_ptr 零持有（ECS-R02）；
  - 对 AN-1/AN-2/AN-4 仅经各自公开/模块内消费面调用（不触私有实现符号）。

---

## 4. 关键时序流程

- **初始化（顶层 §4.1 全量落位，[Game]）**：
  ```
  App（装配）→ Animation::Init(AnimationConfig{ maxPoseBones=128, … })
    ├─ ECS 组件类型注册：SkeletonRef/AnimPlayerState/PoseOutput（ECS-R06；冲突=App 启动终止）
    ├─ RegisterAnimationSystems()（AN-4 转发；读写集漏声明 = 启动失败）
    ├─ 序列化钩子登记：三组件 ComponentSerializerHooks 提供给 Scene（PoseOutput 不序列化）
    ├─ Profiler Zone 登记：SampleMs/BlendMs 两 Zone（观测边）
    ├─ AN-1 就绪查询面装配注入（AN-LEAF-1 已判定=A——装配期注入=正式机制）
    └─ 返回 Result<void>；预算 <50ms
  ```
- **每帧（零业务参与）**：本叶不在帧内执行任何帧内业务动作；帧内权威流水线（ECS §4.2）由 AN-4 在 PreRender（S2 后）承担。**编排驱动落位注记（批处理 BP-2，2026-11-29）**：AN-2.SyncSettle 的驱动调用点落位本叶模块生命周期编排——Update③（每帧编排第③项：S1/S2 CommandBuffer flush 段驱动调用）+ 关停前检查点（最后一次 SyncSettle 清空待结算队列）；编排驱动调用 ≠ 帧内业务实现（结算实现归 AN-2，本叶仅驱动）。
- **异步路径（clip 加载）**：归 AN-2（§4.3）；本叶仅在 Init 完成发布面/就绪面装配，使异步链路可用。
- **关停（顶层 §4.4 全量落位，THR-R09 段位）**：
  ```
  停产帧 → 最后一次 RunSystems 完成
    → 取消/等待采样 Job（若 AN-ARB-4 落定并行；默认串行无此步；有界超时 THR-R08）
    → 全部激活播放器 Stop（AN-1）
    → Pinned clip 逐一 ReleaseClip（AN-2；Unpin+结算；销毁权归 Asset evictor——防双重销毁）
    → 组件注销随 World 析构（模块逆序析构段）
    → 无自有帧尾安全队列依赖（无 GPU 资源）
  ```
- **观测链**：AN-4 每帧采集 → 本叶聚合 → 性能面板消费（[Any] 无锁读）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 组件类型注册重名/ID 冲突 | Result 失败 = App 启动终止（ECS §5 工程错误口径） | 不降级、不静默放行 |
| RegisterAnimationSystems 读写集校验失败（漏声明/冲突） | 转发失败 = App 启动失败（ECS-R05） | 不降级 |
| Init 中途失败（Zone 登记/注入/事件面任一） | 原子回滚已登记项 + 失败原因链 | 启动失败；无半初始化残留 |
| 关停期 ReleaseClip 失败（Asset 侧异常） | DEBUG 计数 + 继续（关停尽力而为）；资源销毁权仍归 Asset evictor | 不无限阻塞；不双重销毁 |
| 关停超时（THR-R08 有界超时） | 中断剩余项 + DEBUG 计数；Shutdown 返回非 Fatal 结果 | 不崩溃；漏项由 Asset 侧 LRU/evictor 最终态兜底 |
| 未初始化即 QueryAnimationStats | 全零缺省值安全返回 | 不崩溃 |
| 重复 Init / 未 Init 即 Shutdown | 具名失败（Result 错误，Core 通用段）+ DEBUG 计数 | 不静默幂等（状态机显式约束） |
| MemTag 核账发现非 Tag=Animation 分配点 | PERF 面板定位 + 合规扫描告警（§8 合规类） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现零分配 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Init 全程 | **<50ms**（无资源加载、无 GPU 依赖） | 顶层 §4.1；实际为四登记项 + 注入，O(1) 登记成本 |
| Shutdown 全程 | 有界（THR-R08 超时上限内；Pinned 逐一释放 O(激活 clip 数)） | 顶层 §4.4 |
| QueryAnimationStats | O(1) 聚合读（聚合缓存），≤1µs，[Any] 无锁 | 面板高频路径 |
| 稳态堆分配 | 0/帧（本叶零分配面；核账面预期模块仅 Tag=Animation 两分配点 = AN-3/AN-4） | MEM-R05 |
| Zone 登记 | 2 Zone（SampleMs/BlendMs），低侵入口径 | 06 §3；仅 2 Zone/帧调用（AN-4 承担） |
| 压测 | 30 分钟长跑零泄漏 + MemTag 速率表核账（Tag=Animation）——本叶核账面为核账数据出口 | 顶层 §6 压测验收联动 |

- **热点**：无（本叶不在每帧热路径）；唯一周期性成本 = Stats 聚合缓存刷新（O(1) 读 AN-4 采集面）。

---

## 7. 序列化/持久化规则

- Animation 模块**无自有持久化格式**；.kanim（0x0002_0004）格式、导入器、迁移器全部归 Asset——本叶**零迁移器注册**（顶层 §7 口径）；
- 本叶唯一序列化职责 = **ComponentSerializerHooks 三组件字段清单登记**（提供给 Scene，Scene 遍历序列化，ECS §7 契约）：SkeletonRef/AnimPlayerState 全字段登记；**PoseOutput 登记即标注不序列化**（每帧派生数据，非持久状态）；schemaId 沿用 Scene 0x0003；
- 组件字段演进规则：新增字段 = Scene schema 小版本；废弃走迁移器（Scene 职责），本叶只更新钩子字段清单（同 Renderer §7 口径）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Init 全序列成功（四登记项 + 注入 + 事件面确认）；组件注册回执可查；Zone 登记后 AN-4 打点面可用；QueryAnimationStats 聚合值与 AN-4 采集面/AN-2 结算面对账一致；Shutdown 全序列（Stop→ReleaseClip→析构）后零悬挂 |
| 边界 | maxPoseBones 钳制（config 值 > 128 → 钳至 MAX_POSE_BONES + DEBUG 计数）；AnimationConfig 缺省值；未初始化 QueryAnimationStats 全零；重复 Init/未 Init Shutdown 具名失败；Pinned 数=0 关停空跑 |
| 异常 | 组件注册重名 → App 启动终止链；读写集漏声明 → 启动失败链（AN-4 联测）；Init 中途失败原子回滚（无半初始化残留验证）；关停期 ReleaseClip 失败继续 + 计数；超时中断路径（THR-R08） |
| 并发 | [Any] QueryAnimationStats 与 [Game] Init/Shutdown 并发安全（未就绪窗口返回缺省值）；Shutdown 期间 AN-4 采样系统已停（停产帧时序约束——最后一次 RunSystems 后才进入关停）；序列化钩子指针存活期覆盖（Shutdown 后 Scene 不再遍历） |
| 性能 | Init <50ms 回归；QueryAnimationStats O(1) 聚合回归；30 分钟长跑零泄漏 + MemTag 速率表核账（Tag=Animation） |
| 合规 | **MemTag 记账仅 Tag=Animation（核账面执行点验证——v1.2 枚举合规扫描，面板区分宿主 Tag=ECS 与模块 Tag=Animation）**；本叶零分配点断言（分配探针）；Zone 仅 2 处（低侵入审计，调用归属 Animation→Profiler 观测边）；Asset 符号零引用（经 AN-2 接缝扫描）；Scene/Renderer 符号零引用（钩子仅登记移交，DEP-R01）；PoseOutput 不序列化登记验证；错误码 0x000B 段口径与 Core §2.2 权威一致（AN-ARB-8 回填后联测）；根运动/状态机注册面零引用（AN-6/AN-9 禁清单） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| （关联）AN-LEAF-1 | AN-1 就绪查询面装配注入落位：本叶为装配执行点（Init 期把 AN-2.IsClipReady 注入 AN-1）——**已判定=A（2026-11-29，guardian 判定，归档 AN-LEAF-1.md）：装配期注入=正式机制；注入机制选型（函数指针 vs 索引表等实现形态）维持 AN5-1 同族 internal 权衡，不升仲裁**（批处理 BP-3，2026-11-29）；本叶不重复裁决 | **历史候选原文保留于 AN-1 §9 主登记（可追溯）**：A=AN-5 装配期注入（放行，正式机制）；B=层内新边 AN-1→AN-2（违 DEP-R01 层内双向依赖环，排除）；C=AN-4 采样链兜底产出 ClipNotReady（触顶层 §4.3 v1-frozen 契约面须 ARB-D06，排除） | AN-1/AN-2/AN-5 三叶接缝 | 已判定=A |
| AN5-1 | AnimationConfig 形态：单结构体入参（当前）vs 无参 Init（配置全走 EngineConfig 全局面） | A=单结构体（模块自治配置面，v1-evolving 只增；maxPoseBones 表达位明确）；B=无参（全局单点配置，但模块配置语义稀释进全局面） | App 装配面、AN-1 载体常量联动 | 倾向 A（模块自治；B 留作配置项膨胀至全局统一管理时的演进项） |
| AN5-2 | MemTag 核账方式：面板聚合读面（当前，核账数据出口 = MemTag 速率表零本叶状态）vs 本叶自持分配计数器 | A=面板聚合（零自有状态、零漂移；核账真相源 = 内存子系统面板）；B=自持计数器（本叶可控，但引入双源真值漂移风险） | §5/§8 核账用例、内存面板 | 倾向 A（真相源单点原则；B 登记留档） |
| AN5-3 | 关停超时阈值默认值：固定常量（当前，THR-R08 有界）vs AnimationConfig 可配项 | A=固定常量（关停为低频路径，简单可预期）；B=可配（灵活，代价=配置面膨胀 + 极端配置保护需求） | THR-R08、AnimationConfig 面 | 倾向 A（B 留作长跑场景暴露超时误杀时演进项） |
| AN5-4 | Stats 聚合缓存刷新策略：Query 时直读聚合（当前，O(1) 读缓存 + AN-4 每帧写采集面）vs Query 时现场汇总（零缓存，遍历采集源） | A=缓存聚合（Query O(1)，帧间一致性窗口可接受）；B=现场汇总（零缓存零漂移，但 Query 成本 O(采集源)） | QueryAnimationStats [Any] 高频路径、面板一致性 | 倾向 A（面板用途容忍帧级延迟；B 留作面板强一致需求出现时演进项） |

> 沿用上位工单（本叶关联，维持原登记口径）：AN-ARB-8（0x000B 段回填 Core §2.2 + engine_rules.yaml error_segments——文档批处理项，非裁决项；本叶 §2.5 口径确认消费方）。
