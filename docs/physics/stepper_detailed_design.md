# stepper 叶子详细设计（Physics L2-3a：步进循环与 ContactListener 适配）

> 文档版本：v1.1（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/physics_module_detailed_design.md` v1.2 ——章节映射 §2.2（Step 语义，**v1-frozen**）、§3（输入命令消费时机）、§4.2（步进段）、§5（步进超时行 / Physics 线程崩溃行）、§6（单步 <4ms）、§8（步进用例组）
> 拆分文档：`docs/physics/split_L1.md` ——L2-3a（§3）、§4 依赖子图（stepper → world/body_registry/writeback/events/contracts，单向）、§5 统一禁令 + stepper 特化禁令；P-ARB-2 收敛于本叶
> 上位引用：03 宪法（**THR-R06 线程创建唯一叶** / THR-R01 / THR-R03 / THR-R07 / THR-R08 / DEP-R06 加严）· 04 运行时模型 §2.2/§2.3 · Core §5.2（崩溃契约）
> 公共类型引用：contracts（PhysicsConfig/InputCommand/WritebackCommand/CollisionEvent/EventPhase）、Core（线程原语）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 首版 | — | 未评审；待 guardian 校验（THR-R06 唯一线程创建叶合规、P-ARB-2 双模式 API 无预设立场、THR-R07 监听器零 ECS 直写） |
| v1.1 决议回填 | — | 工单包⑩ W-2 已决议（路线②，2026-11-28）：本叶经 JoltPassport 持有受限引用，注记落位见 §1.3/§9 |

## 1. 模块定位与边界

### 1.1 单一职责
物理线程生命周期与固定步进循环：h=1/60 固定步、追赶 ≤maxSubSteps、超限时间缩放防死亡螺旋；确定性模式（同输入同结果）；**步进循环起点消费 Game→Physics 输入命令队列**；写回命令产出（writeback 生产端）；**Jolt ContactListener 适配器**——物理线程内将 Jolt 接触回调转译为 CollisionEvent 并调用 events 叶入队 API（Jolt 触点收敛于此，events 叶对 Jolt 无感知）。

### 1.2 明确不做什么（边界裁剪）
- 不做队列/满载策略实现（events 所有）、不做 Publish（events [Game·S1]）、不做写回应用（writeback 消费面）；
- 步进循环内**禁止调用 facade/S1 侧任何 API**（特化禁令，单向）；
- ContactListener 转译**只允许调用 events 入队 API，禁止直接 Publish Core 总线**（特化禁令）；
- **步进回调路径上禁止直接修改任何 ECS 状态（THR-R07）**——写 ECS 仅允许经 writeback 命令 / ECS CommandBuffer 在 S1 完成；
- 不做体创建销毁（body_sync）、不做世界创建（world）。

### 1.3 依赖上下（对照拆分子图）
- **外部依赖**：Core（线程原语——src/physics/ 在 THR-R06 allowed_dirs 白名单内，**模块内线程创建收敛于本叶唯一**，split §5 统一禁令）；**模块内依赖**：contracts、world、body_registry、writeback、events；
- **Jolt 叶白名单声明**：允许 include Jolt（六叶之一）——ContactListener/UpdateWorld 调用点收敛于此叶；
- **通行证注记（W-2 决议·路线②，2026-11-28）**：本叶经 world 唯一签发的 **JoltPassport** 持有受限引用（JPH:: 系统面访问通道，供 ContactListener/步进内 Jolt 访问），**Passport 禁出叶**（不得传至 6 Jolt 叶集之外的任何叶或模块外）；本叶持有者身份登记于 `rules/engine_rules.yaml` DEP-R06 注记（6 白名单持有者名单：world/shape_build/body_registry/body_sync/stepper/query）；
- 显式禁令：禁 ECS 头（THR-R07 结构性保证：无 ECS include 即无直写面）、禁 Asset、禁 facade 依赖（下层禁上）。

## 2. 对外 API 契约

> 线程标注（THR-R01 逐 API）——**本叶是全模块唯一 [Physics] 线程属主**（THR-R06）：

```
fn StartPhysicsThread() -> Result<void>               // [Game·由 facade 驱动]；创建物理线程（全模块唯一
                                                      //  std::thread 创建点，THR-R06）；线程待命
fn RequestStep(frameDelta: f64) -> void               // [Game]；投递步进请求（P-ARB-2 异步模式语义）；
                                                      //  不阻塞（父详设 §4.2 等待点）
fn StepSync(frameDelta: f64) -> void                  // [Game]；同步模式调用（P-ARB-2 M2 简化实现）；
                                                      //  等待上界 = maxSubSteps × 单步预算（有界，THR-R08
                                                      //  显式合规成立）；两 API 不共存——模式由 Init 配置
fn StopPhysicsThread(timeout=2s) -> Result<void>      // [Game·关停]；停产帧信号 → join；facade THR-R09
                                                      //  序内调用（顺序驱动归 facade，本叶仅提供原语）
// —— 以下仅 [Physics] 线程内部（非对外 API，标注供时序审计）——
// 内部循环：消费输入命令队列（writeback Game→Physics 通道，步进循环起点）
//          → 固定 h=1/60 × N 子步（追赶 ≤maxSubSteps）
//          → 每子步：UpdateWorld(h) → ContactListener 回调 → 转译 → events 入队 API
//          → 写回命令生成（registry LookupBody）→ writeback 生产端 push
//          → stats 原子快照发布（lastStepMs 等）
```

- 错误码：线程启动失败 → 0x0007_00FF InternalFatal（资源不足）；join 超时 → Result 超时错误 + Fatal 日志（父详设 §4.4 有界 2s 口径）；
- 线程约束：Step 语义为 **v1-frozen**（父详设 §2.6），本文不改写其语义只落实现面；确定性模式（Jolt 确定性配置）随 Init 启用；ContactListener 回调线程 = Jolt 作业线程池（多生产者），events 入队 API 需 MPSC 语义——队列所有权在 events 叶（THR-R03 第三条通道之外的口径澄清：事件 MPSC 生产者为 Jolt 多作业线程经本叶转译）。

## 3. 数据模型与所有权、生命周期、阈值

- **线程**：物理线程归本叶唯一所有（创建/join/生命周期）；Jolt JobSystem 工作线程口径见 world §9-W3；
- **消费/生产边界**：输入命令队列与写回命令队列的所有权在 writeback 叶——本叶仅为两端使用者（THR-R03 通道所有权各叶唯一，本叶不拥有通道）；
- **指针/引用约束**：禁止缓存 ECS 组件指针（无 ECS 依赖，结构性禁止）；禁止持有 facade 引用（下层禁上）；BodyRef 仅经 registry 只读接口获取。

## 4. 关键时序流程

```
初始化：facade::Init → world.InitWorld → StartPhysicsThread（线程待命；模式由 PhysicsConfig/Init 配置）
更新（异步模式，P-ARB-2 未裁——两模式并列描述，不预设）：
  [Game] RequestStep(delta) → 立即返回
  [Physics] 待命循环唤醒 → 消费输入命令队列（ApplyForce/SetVelocity/SetKinematicTarget/SetBodyType）
    → 追赶计算：N = clamp(floor(delta/h), 0, maxSubSteps)
    → N 子步循环：UpdateWorld(h,1)（world 唯一更新入口）
        → ContactListener 回调（Jolt 作业线程）→ 转译 CollisionEvent（registry 反查 Entity 归因）
        → events.TryEnqueueCollision（满载策略在 events 叶——丢弃/冻结分支不影响本叶不阻塞）
    → 写回命令生成（registry LookupBody + 体平移/旋转读取 → WritebackCommand 值）
    → writeback 生产端 push（仅平移/旋转，保留 scale——Scene TransformPayload 契约在值构造端执行）
    → stats 原子快照发布
    → 超限（delta/h > maxSubSteps）：时间缩放（慢动作）+ 告警（§5）
更新（同步模式，M2 简化）：[Game] StepSync 内联上述循环后返回（等待上界有界）
异步（P-ARB-2 异步收益）：物理步进与 Game 帧重叠；代价 = 写回延迟一帧（父详设 §9 P-ARB-2 行口径复述）
销毁：facade THR-R09 → 停产帧信号 → StopPhysicsThread（join 有界 2s，超时 Fatal 日志）
```

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 步进追赶失败（帧率 <15fps） | 时间缩放（慢动作）+ 告警；**不堆积子步**（maxSubSteps 封顶防死亡螺旋） | 有界，THR-R08 |
| 降级模式 | 循环空转待命（UpdateWorld NoOp） | 不退出线程，降级解除即恢复（world W-1 联动） |
| Physics 线程硬崩溃（SIGSEGV） | 遵循 Core §5.2 崩溃隔离契约：信号处理器 → 崩溃报告 → abort（**进程终止，不承诺进程内隔离**）；工单②子进程模型默认不启动（不预设变更） | — |
| join 超时（2s） | Fatal 日志 + Result 错误上浮 facade | 关停序继续（facade 裁决后续段） |
| 输入命令队列满载消费侧 | 消费为 drain 语义（清空即收），无满载失败面 | — |
| Jolt 断言触发 | world AssertFailedFcn 拦截 → EnterDegraded（本叶不自行捕获） | world §5 口径 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| 单步耗时 | <4ms @1000 动态体（桌面基准，Jolt 多线程） | 父详设 §6，M5 验收 |
| 追赶封顶 | ≤maxSubSteps（默认 4） | PhysicsConfig |
| 确定性 | 同输入同结果（Jolt 确定性模式） | 父详设 §8 |

- 热点：写回命令生成（每步 × 活动体 × registry 查找）、ContactListener 转译（接触风暴路径，要求转译零分配——CollisionEvent 值直入队）；压测：1000 动态体 60Hz 回归基准 + 确定性对账（同输入双跑哈希一致）进 M5。

## 7. 序列化/持久化规则

不适用——步进为纯运行时行为，无持久化状态；确定性模式不依赖持久化（模拟从 Payload 重建）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 固定 60Hz 步进节奏对账；输入命令五类逐一消费生效；写回命令产出与体状态一致 |
| 边界 | 追赶封顶（delta 巨大 → maxSubSteps 截断 + 时间缩放）；delta=0（零子步）；maxSubSteps=1 极端配置 |
| 异常 | join 超时注入；降级模式空转/恢复；Jolt 断言注入 → world 降级联动 |
| 并发 | **THR-R07 合规扫描：步进回调路径零 ECS 直写**（静态扫描 + 行为验证：写回仅经命令）；RequestStep 与 [Physics] 循环的 MPSC 竞态；ContactListener 多作业线程并发入队（MPSC 多生产者）；StopPhysicsThread 与在途步进竞态（停产帧语义） |
| 合规 | std::thread 创建唯一性扫描（其余十叶零命中，THR-R06）；`JPH::` 出叶扫描；禁调 facade/S1 API 扫描；Passport 禁出叶扫描（持有者名单对账 engine_rules.yaml DEP-R06 注记） |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **通行证注记（工单包⑩ · world W-2 已决议·路线②，2026-11-28）**：本叶经 world 唯一签发的 JoltPassport 持有受限引用（ContactListener/步进内 Jolt 访问通道），**Passport 禁出叶**；本叶在 6 白名单持有者名单内（名单登记于 `rules/engine_rules.yaml` DEP-R06 注记，机读核对：JPH:: 符号扫描限 6 白名单叶 + Passport 持有者名单核对）。

> **放行标注（批次 2 叶子评审 · LEAF-BATCH2-RELEASE，2026-11-28，对标放行·推荐结论留档可人工改判）**：T-2~T-5 已放行——倾向=①当前口径（步内即时转译 / PhysicsConfig 字段 v1-evolving / 条件变量待命 / 每步全量生成）；T-1（P-ARB-2）与 WR-1（工单①）为**暂缓类放行**注记（LEAF-BATCH2-RELEASE ⑲）：UE 方向=方案 B（同帧应用，EndPhysics→渲染）记录在案作 M5 前 ARB-D09 正式裁决的对标证据，裁决前维持方案 A 现状口径，两模式并列不预设。

| # | 决策点 | 候选方案 | 联动标注 |
|---|---|---|---|
| T-1 | **P-ARB-2 主项：同步 vs 异步步进** | ①同步（M2 简化，等待上界=maxSubSteps×单步预算，已显式）②异步（收益=帧重叠；代价=写回延迟一帧）——M5 前裁决，本文两模式并列不预设 | 联动 writeback 工单①（写回延迟语义）/query Q-3（并发窗口）/facade 编排序（**跨叶联动**） |
| T-2 | ContactListener 转译时点 | ①步内即时转译入队（当前口径，事件延迟最小）②步末批量转译（低开销窗口） | 联动 events 满载策略时序（P-ARB-3）（**跨叶联动**） |
| T-3 | 确定性模式开关暴露面 | ①PhysicsConfig 字段（v1-evolving）②固定开启 | contracts C 系联动（**跨叶联动**） |
| T-4 | 物理线程等待原语 | ①条件变量待命循环（当前口径）②Job 系统托管 | 单叶内权衡，THR-R06 口径不变 |
| T-5 | 写回命令生成节流 | ①每步全量生成（当前口径）②仅变更体生成（脏标记） | 联动 writeback 通道容量参数（**跨叶联动**） |
