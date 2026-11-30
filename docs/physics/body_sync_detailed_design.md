# body_sync 叶子详细设计（Physics L2-2d：ECS 结构变更→体同步）

> 文档版本：v1.1（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/physics_module_detailed_design.md` v1.2 ——章节映射 §2.2（SyncBodies）、§3（所有权）、§4.3（全部）、§5（非法 Payload 行 / 网格缺失行）、§8（同步用例组）
> 拆分文档：`docs/physics/split_L1.md` ——L2-2d（§3）、§4 依赖子图、§5 统一禁令 + body_sync 特化禁令
> 上位引用：03 宪法（DEP-R06 加严 / THR-R01 / THR-R07 / ECS-R02/R03/R04 / A-ARB-6）· 04 运行时模型 §2.3
> 公共类型引用：ECS（CommandBufferDelta/CommandBuffer）、Asset（PhysicsMesh）、contracts（ShapeDesc/Payload/错误码）、Math

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 首版 | — | 未评审；待 guardian 校验（S1 唯一执行窗口约束、销毁-事件过滤协调机制的跨叶接口面） |
| v1.1 决议回填 | — | 工单包⑩ W-2 已决议（路线②，2026-11-28）：本叶经 JoltPassport 持有受限引用，注记落位见 §1.3/§9 |

## 1. 模块定位与边界

### 1.1 单一职责
SyncBodies 数据通路：消费 ECS CommandBufferDelta（创建/销毁/组件增删）→ 体创建/销毁/迁移（BodyType 切换）；Payload 合法性校验（拒绝矩阵）；销毁立即 + 本帧事件过滤协调；Mesh 体加载期预建清单核对（A-ARB-6 方案 A 分支）。

### 1.2 明确不做什么（边界裁剪）
- 不做形状构建实现（shape_build）、不做映射表实现（body_registry）、不做世界管理（world）——本叶是**编排消费通路**，调用三叶窄接口；
- 不在 S1 之外执行任何体创建/销毁（特化禁令）；
- 非法 Payload 拒绝**不删 ECS 组件**（仅跳过体构建，数据保留）；
- 不做步进与命令通道消费（stepper/writeback 职责）。

### 1.3 依赖上下（对照拆分子图）
- **外部依赖**：ECS（CommandBufferDelta/组件读取）、Asset、Math、Core；**模块内依赖**：contracts、body_registry、shape_build、world；
- **Jolt 叶白名单声明**：允许 include Jolt（六叶之一）；出叶一律 contracts 值类型；
- **通行证注记（W-2 决议·路线②，2026-11-28）**：本叶经 world 唯一签发的 **JoltPassport** 持有受限引用（JPH:: 系统面访问通道），**Passport 禁出叶**（不得传至 6 Jolt 叶集之外的任何叶或模块外）；本叶持有者身份登记于 `rules/engine_rules.yaml` DEP-R06 注记（6 白名单持有者名单：world/shape_build/body_registry/body_sync/stepper/query）；
- 显式禁令：禁 Renderer/RAHI/Scene/Editor/App（banned_edges）；S1 之外的任何线程禁止调用本叶全部 API（THR-R01 硬约束）。

## 2. 对外 API 契约

> 线程标注（THR-R01 逐 API）：**本叶全部 API 仅 [Game·S1] 可调**——单线程执行窗口，叶内无锁。ABI 档位：全部 internal。

```
fn SyncBodies(const CommandBufferDelta& delta) -> Result<SyncSummary>   // [Game·S1]；唯一公共入口
type SyncSummary { created: u32; destroyed: u32; migrated: u32; skippedInvalid: u32; skippedMissingMesh: u32 }
fn VerifyPrebuildList(entity 清单) -> Result<void>                       // [Game·加载期]；A-ARB-6 方案 A
                                                                        //  加载期预建清单核对（缺失→MeshDataMissing 上浮）
fn HandleAssetReloaded(reloaded 集合) -> Result<void>                    // [Game·S1]；重载后下一同步点重建
                                                                        //  （§5 网格缺失降级路径的恢复入口）
```

- 错误码：非法 Payload（负质量/零尺寸/NaN/layer 越界）→ 0x0007_0002 InvalidParam + DEBUG 告警（**部分成功语义**：SyncSummary 记 skipped，delta 其余条目继续处理——非整体失败）；Mesh 缺失 → 0x0007_0003（同部分成功）；结构级致命错误（delta 本身不可解析）→ 整体 InvalidParam；
- 线程约束：调用必须发生在 S1 同步点且位于 Step 请求之前的写段窗口（与 body_registry R-2 happens-before 口径绑定）；delta 内 Entity 引用仅在调用窗口内有效，禁止缓存跨同步点（父详设 §3 禁止持有清单）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：本叶无持久数据（无状态通路）——体所有权经 world，映射记录经 body_registry，形状经 shape_build 缓存；
- **生命周期**：随 delta 调用窗口存续；SyncSummary 为当帧值；
- **指针/引用约束**：禁止缓存 ECS 组件指针跨同步点；禁止持有 PhysicsMesh 句柄跨同步点（A-ARB-6，读取窗口限于 shape_build 调用内——本叶透传 MeshRef 值描述，不持句柄）；BodyRef 不出 6 Jolt 叶集。

## 4. 关键时序流程

```
初始化：无状态（VerifyPrebuildList 在加载期同步点执行：预建清单核对 → shape_build 批量构建）
更新（S1 写段，序内各步）：
  1. 消费 delta 创建类：读 RigidBodyPayload+ColliderPayload → 校验（§5 拒绝矩阵）
     → shape_build.BuildShape（Mesh: A-ARB-6 分支语义——方案 A 运行期构建失败 → skipped+MeshDataMissing）
     → world 体创建（Static/Dynamic/Kinematic 初始化态）→ body_registry.Insert
  2. 消费 delta 销毁类：body_registry.Remove → world 体销毁（立即）
     → 本帧事件过滤协调：该实体的在途/后续事件经 IsEntityAlive 判定过滤（协调机制挂 registry §9-R3）
  3. 消费组件增删/迁移：BodyType 切换（Static↔Dynamic↔Kinematic）→ 体迁移（重建或 Jolt 切换——实现细节 internal）
异步：无——本叶全同步（S1 写段内）；异步并发管理责任在调用序（facade 保证与 Step 窗口分离）
销毁：无独立销毁（依赖 body_registry.Clear + world 销毁，facade THR-R09 序驱动）
```

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 非法 Payload（负质量/零尺寸 Shape/NaN/layer 越界） | 体构建拒绝 + InvalidParam + DEBUG 告警 + SyncSummary.skippedInvalid++ | 该实体无物理体（渲染正常）；**组件保留**（数据在，特化禁令）；不崩溃 |
| 碰撞网格数据缺失（Asset Failed/未保留） | 体构建跳过 + Warn 计数 + skippedMissingMesh++ | Asset 重载后下一同步点重建（HandleAssetReloaded）；连续失败 → 面板红色（诊断链路） |
| A-ARB-6 方案 A 下运行期 Mesh 体构建 | 强制预建清单要求或 Failed | VerifyPrebuildList 前置核对是主防线；漏项运行期触达 → skipped+MeshDataMissing |
| 降级模式（world Degraded） | 体操作拒绝（world 契约）→ 全部记 skipped | 数据不丢（delta 为上一帧累积，降级恢复后语义待定——挂 §9-B3） |
| delta 中悬垂 Entity | ECS-R03 代际校验过滤 | 记 skipped，不触碰 body_registry |

## 6. 性能预算、复杂度、热点、压测指标

- 同步点 S1 物理段共享 <0.5ms @1000 体预算（PERF-R02）——本叶份额 = 体创建/销毁路径；体创建 O(形状复杂度)（Mesh 缓存命中 <50µs）；
- 热点：Payload 校验（逐 delta 条目，要求零分配）、BodyType 迁移路径（重建成本）；
- 压测：1000 体规模创建/销毁/迁移混合 delta 单次 SyncBodies <0.5ms 进 M5 回归基准；构建风暴场景与 shape_build S1 份额合并压测。

## 7. 序列化/持久化规则

不适用——本叶不持久化；组件 Payload 序列化经 Scene（钩子注册在 facade），本叶仅消费运行时组件值。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 体创建/销毁与 ECS 结构变更对齐（父详设 §8 同步组）；组件增删迁移（BodyType 三态切换矩阵） |
| 边界 | 空 delta；同帧创建+销毁同实体（净零）；多 Collider 实体；A-ARB-6 方案 A 预建清单核对（齐备/缺项） |
| 异常 | Payload 拒绝矩阵（负质量/零尺寸/NaN/layer 越界）+ 组件保留验证；Mesh 缺失 → 重载重建；悬垂 Entity 过滤；降级模式下全部 skipped |
| 并发 | S1 单线程契约验证（非 S1 线程调用断言）；delta 窗口外引用访问禁用验证 |
| 合规 | S1 之外体操作扫描（特化禁令）；THR-R07 关联（本叶在 S1，不在步进回调路径——回调路径零本叶调用扫描）；Passport 禁出叶扫描（持有者名单对账 engine_rules.yaml DEP-R06 注记） |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **通行证注记（工单包⑩ · world W-2 已决议·路线②，2026-11-28）**：本叶经 world 唯一签发的 JoltPassport 持有受限引用，**Passport 禁出叶**；本叶在 6 白名单持有者名单内（名单登记于 `rules/engine_rules.yaml` DEP-R06 注记，机读核对：JPH:: 符号扫描限 6 白名单叶 + Passport 持有者名单核对）。

> **放行标注（批次 2 叶子评审 · LEAF-BATCH2-RELEASE，2026-11-28，对标放行·推荐结论留档可人工改判）**：B-1~B-5 已放行——倾向=各条现状口径基线（B-1 倾向①体重建、B-2~B-5 倾向①），跨叶联动面不因放行改变。

| # | 决策点 | 候选方案 | 联动标注 |
|---|---|---|---|
| B-1 | BodyType 迁移实现 | ①体重建（销毁+创建，语义干净）②Jolt 原生切换（保序保速度态） | 影响 events 叶事件连续性语义（**跨叶联动**） |
| B-2 | 部分成功语义 vs 严格失败 | ①SyncSummary 部分（当前口径，健壮）②整体失败重放 | 联动 facade S1 编排错误路径（**跨叶联动**） |
| B-3 | 降级模式下 delta 处理 | ①记 skipped 丢弃（当前口径）②积压待降级解除重放 | 联动 world 降级语义 W-1（**跨叶联动**） |
| B-4 | 销毁-事件过滤协调接口形态 | ①实时 IsEntityAlive 判定（registry §9-R3 ①）②销毁黑名单下发 events | 联动 body_registry/events/stepper（**跨叶联动**） |
| B-5 | 预建清单核对失败严格度 | ①Warn+跳过（当前口径）②加载期 Failed（严格） | 随 A-ARB-6/工单③裁决联动（**跨模块联动**） |
