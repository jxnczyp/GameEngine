# world 叶子详细设计（Physics L2-2a：Jolt 世界封装）

> 文档版本：v1.1（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/physics_module_detailed_design.md` v1.2 ——章节映射 §2.2（PhysicsConfig 消费）、§4.1（世界创建）、§5（Jolt 初始化失败行 / Jolt 断言行）、§6（≤32MB 预算）
> 拆分文档：`docs/physics/split_L1.md` ——L2-2a（§3）、§4 依赖子图、§5 统一禁令 + world 特化禁令
> 上位引用：03 宪法（DEP-R06 加严 / THR-R01 / THR-R03 / THR-R06 / MEM-R01）· 04 运行时模型 §2.1/§2.3
> 公共类型引用：Core（分配器/日志/Result）、contracts（PhysicsConfig/错误码 0x0007_00FF）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 首版 | — | 未评审；待 guardian 校验（Jolt 叶白名单资格、降级状态跨叶消费面） |
| v1.1 决议回填 | — | 工单包⑩ W-2 已决议（路线②，2026-11-28）：JoltPassport 受限引用通行证设计落位——详见 §2/§3/§9 |

## 1. 模块定位与边界

### 1.1 单一职责
Jolt 物理世界的生命周期封装：PhysicsSystem/JobSystem 创建销毁（单精度、numThreads、collisionMatrix 应用）、Jolt 分配器挂钩（MemTag=Physics，MEM-R01）、**错误路径隔离**（P0-2 方案①：自定义 AssertFailedFcn 在触达 Core Verify/abort 之前拦截）、降级模式状态机。

### 1.2 明确不做什么（边界裁剪）
- 不做体创建/销毁与同步（body_sync）、不做形状构建（shape_build）、不做映射表（body_registry）；
- 不做步进调度与线程管理（stepper 是唯一线程创建叶——本叶的 Jolt JobSystem 工作线程为 Jolt 内部实现，不属 `std::thread` 直建，THR-R06 模块内口径见 §9-W3）;
- 不消费 ECS 命令、不感知 Entity；
- 不对外（其他叶子）暴露任何 `JPH::` 类型——降级状态以 bool/枚举对外表达（split §5 world 特化禁令）；对 6 Jolt 白名单叶的受限引用暴露仅经 JoltPassport 通行证通道（W-2 决议路线②，见 §3）。

### 1.3 依赖上下（对照拆分子图）
- **外部依赖**：Core（分配器/日志）；**模块内依赖**：contracts；
- **Jolt 叶白名单声明**：本叶**允许 include Jolt**（六叶白名单之一），但 Jolt 符号仅限 .cpp 与内部头，**叶间接口一律 contracts 值类型 / opaque 句柄**；
- **通行证签发义务（W-2 决议·路线②，2026-11-28）**：本叶为 JoltPassport **唯一签发点**——6 Jolt 白名单叶（shape_build/body_registry/body_sync/stepper/query + 本叶自身访问形态维持不变）经签发的 JoltPassport 持有受限引用，Passport 禁出 6 叶集；持有者名单机读核对登记于 `rules/engine_rules.yaml` DEP-R06 注记；
- 显式禁令：禁 ECS/Asset/Profiler 头、禁 Renderer/RAHI/Scene/Editor/App（banned_edges）、禁平台条件编译宏。

## 2. 对外 API 契约

> 线程标注（THR-R01 逐 API）：世界创建/销毁 [Game]（App 装配期/关停期，由 facade 驱动）；世界更新入口 stepper-only（[Physics]）；降级状态读取 [Any]；降级切换 [Game]+[Physics]（错误隔离回调线程）。
> ABI 档位：本叶 API 全部 internal（父详设 §2.6——Jolt 同步实现 internal），叶间消费面仅 6 Jolt 叶 + facade。

```
fn InitWorld(const PhysicsConfig&) -> Result<WorldHandle>     // [Game·装配期]；预算占 Init <100ms 份额
fn UpdateWorld(WorldHandle, h, subSteps) -> Result<void>      // [Physics·stepper-only]；Jolt Update 调用唯一入口
fn ShutdownWorld(WorldHandle) -> void                         // [Game·关停期]；facade THR-R09 序内调用
fn IsDegraded() -> bool                                       // [Any 只读]；原子读降级状态
fn EnterDegraded(reason: DegradedReason) -> void              // [Game]+[Physics]（双面：Init 失败由 [Game] 调，
                                                              //  AssertFailedFcn 拦截由 [Physics] 调）——THR-R01 双面标注
fn ReportJoltMemoryBytes() -> u64                             // [Any 只读]；供 stats 叶归集（≤32MB 预算观测）
// DegradedReason { InitFailed, AssertIntercepted, Manual }   // 枚举值类型，contracts 归属（演进挂 C-6）
// —— JoltPassport 签发（W-2 决议·路线②，2026-11-28）——
fn IssueJoltPassport(持有叶标识) -> JoltPassport              // [Game·装配期，facade 装配序内]；唯一签发点：
                                                              //  仅面向 6 Jolt 白名单叶（见 §3 持有者名单）；
                                                              //  本叶自身访问形态维持（不经 Passport）
```

- 错误码：InitWorld 失败 → 0x0007_00FF InternalFatal → App 决策降级模式；UpdateWorld 在降级态返回 NoOp 成功（语义见 §5）；
- 线程约束：WorldHandle 仅在创建线程族内传递（[Game] 创建 → [Physics] 使用经 facade 装配移交，移交点一次、不可逆）；JPH:: 系统指针不出本叶。

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：Jolt PhysicsSystem/JobSystem/分配器挂钩归本叶唯一所有；生命周期 = InitWorld 创建 → ShutdownWorld 销毁（随 facade THR-R09 序）；
- **降级状态**：原子量（单写多读：写侧 [Game]/[Physics] 置位，读侧 [Any]）——唯一跨线程可变状态，符合 THR-R03 快照口径；
- **指针/引用约束（W-2 已决议·路线②，2026-11-28）**：JPH:: 指针禁止出叶（含 WorldHandle 实现——opaque 包装）；body_sync/stepper/query 等 Jolt 白名单叶对系统能力的访问形态落定为 **JoltPassport 受限引用通行证**——
  - `JoltPassport`：world 叶内定义的受限引用类型，封装 PhysicsSystem 受限引用（内部头实现，出叶仅 opaque 包装符号）；
  - **world 叶为唯一签发点**（§2 IssueJoltPassport，装配期一次）；仅 6 个 Jolt 白名单叶（world / shape_build / body_registry / body_sync / stepper / query）可持有；
  - **Passport 禁出叶**：不得传递至 writeback/events/stats/facade 及模块外，不得复制出 6 叶集——持有者名单机读核对登记于 `rules/engine_rules.yaml` DEP-R06 注记；
  - **world 叶自身访问形态维持**：本叶内部直持 JPH:: 系统引用，不经 Passport 通道（原"opaque vs 受限引用通行证"权衡关闭，正文按决议口径收敛）。

## 4. 关键时序流程

```
初始化：App 装配 → facade::Init → InitWorld(config)
  ├─ 注册分配器挂钩（MemTag=Physics）→ PhysicsSystem 创建（单精度、collisionMatrix 应用）
  ├─ JobSystem 创建（numThreads 工作线程）
  ├─ 注册 AssertFailedFcn 拦截回调（§5）
  ├─ IssueJoltPassport × 5（面向 5 个消费叶，装配期一次签发，W-2 路线②）
  └─ 失败 → Result InternalFatal → facade 转 App 决策（建议降级）
更新（异步）：[Game] Step 请求 → [Physics] stepper 每固定步调 UpdateWorld(h, subSteps)
  → JobSystem 并行执行（Jolt 内部多线程，随 numThreads）
  → 断言拦截 → EnterDegraded(AssertIntercepted)（异步，物理线程内不阻塞）
销毁：facade THR-R09 → 停产帧 → stepper join 完成后 → ShutdownWorld（世界销毁，形状缓存由 shape_build 自清；
      Passport 随世界销毁失效，无独立生命周期）
```

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Jolt 初始化失败（内存/线程） | Result InternalFatal（0x0007_00FF）→ App 决策 | 建议降级模式：查询 NoHit、无步进，游戏逻辑存活（脚空场景） |
| Jolt 内部断言/可恢复错误 | AssertFailedFcn 在触达 Core Verify/abort **之前**拦截 → 记日志 → EnterDegraded | 本叶物理线程可失败路径不使用 Core Verify；Jolt API 层错误转 Result 路径 |
| 降级态下的 Update/查询/体操作 | UpdateWorld → NoOp 成功；query 叶返回 NoHit；body_sync 体操作拒绝 | 单一降级状态原子量统一裁决，无部分降级 |
| Physics 线程硬崩溃 | 不在本叶处理——遵循 Core §5.2 崩溃契约（信号→报告→abort），进程终止；工单②子进程模型默认不启动 | — |

## 6. 性能预算、复杂度、热点、压测指标

- 内存：Jolt 世界 + JobSystem ≤32MB（Tag=Physics，ReportJoltMemoryBytes 供 stats 归集压测验收）；
- InitWorld 耗时：占 Init <100ms 总预算份额；世界创建复杂度 O(1)（配置驱动）；
- 热点：UpdateWorld 转发层（要求零额外开销——薄转发，禁在调用路径做日志/统计逻辑，观测归 stats 叶）；Passport 转发同为薄引用解包（零校验开销进热路径——名单核对属机读扫描期，非运行时）；
- 压测关联：单步 <4ms @1000 动态体的承载方（实际计算在 Jolt 内部，本叶保证转发零膨胀 + 分配器挂钩可统计内存）。

## 7. 序列化/持久化规则

不适用——Jolt 世界为纯运行时状态，不持久化；模拟从组件 Payload 重建（父详设 §7）；JoltPassport 为纯运行时受限引用，不持久化。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 配置驱动的世界创建/销毁往返；collisionMatrix 应用结果验证；numThreads 生效 |
| 边界 | numThreads=0/超核数钳制；collisionMatrix 全关（隔离世界）；Passport 重复签发拒绝（唯一签发点幂等） |
| 异常 | 初始化失败注入（内存不足模拟）→ InternalFatal；Jolt 断言注入 → 拦截 → 降级态；降级态下 Update/查询/体操作行为矩阵；世界销毁后 Passport 失效验证（无悬垂引用路径） |
| 并发 | [Physics] 更新与 [Any] IsDegraded 原子读无撕裂；EnterDegraded 双线程竞态（幂等）；Jolt JobSystem 并行步进无数据竞争 |
| 合规 | `JPH::` 符号不出叶边界扫描（叶间接口零 JPH 命中）；Passport 出叶面扫描（禁传 writeback/events/stats/facade，持有者名单对账 engine_rules.yaml DEP-R06 注记） |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

| # | 决策点 | 候选方案 | 联动标注 |
|---|---|---|---|
| W-1 | 降级模式粒度 | ①全模块单一降级态（当前口径）②分域降级（仅步进停、查询可用） | 跨叶：query/body_sync/stepper 全部消费降级态（**跨叶联动**） |
| W-2 | JPH:: 系统间接层形态 | ①opaque WorldHandle + 本叶内完成全部 JPH 调用 ②受限引用通行证（6 Jolt 叶可持 PhysicsSystem 引用，禁出叶）——**已决议：路线②（2026-11-28，工单包⑩）：JoltPassport 受限引用类型，world 唯一签发点，6 白名单叶可持有、禁出叶，world 叶自身访问形态维持；设计落位见 §2/§3，持有者名单登记于 engine_rules.yaml DEP-R06 注记** | 跨叶：body_sync/stepper/query 的 Jolt 访问面设计（**跨叶联动，已关闭**） |
| W-3 | Jolt JobSystem 工作线程与 THR-R06 口径 | ①认定 JobSystem 内部线程不属模块线程创建（当前口径）②将其纳入 THR-R06 白名单登记 | 宪法解释口径，需 guardian 裁定（**宪法联动**） |
| W-4 | 分配器挂钩范围 | ①全局挂钩 + Tag 过滤（当前口径）②域内作用域挂钩（避免 Tag 污染） | MEM-R01 合规实现细节（**单叶内权衡**） |
| W-5 | DegradedReason 枚举归属 | contracts（当前口径）vs world 内部 | 联动 contracts C-6（**跨叶联动**） |
