# stats 叶子详细设计（Physics L1-5：观测快照聚合）

> 文档版本：v1（2026-11-28）　评审状态：**待 guardian 评审**
> 父详设：`docs/physics_module_detailed_design.md` v1.2 ——章节映射 §2.5（全部）、§2.4（dropped 计数**产出口径**引用——计数产出在 events 叶、归集在本叶）、§6（内存预算观测）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：`docs/physics/split_L1.md` ——L1-5（§2）、§4 依赖子图、§5 统一禁令 + stats 特化禁令
> 上位引用：03 宪法（THR-R01 / **THR-R03 原子/锁快照防撕裂** / DEP-R06 加严）· 01 模块DAG v1.3（**Physics → Profiler 显式边**）· 04 运行时模型 §2.1
> 公共类型引用：Core（原子原语）、Profiler（打点接口）、contracts（PhysicsStats）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 首版 | — | 未评审；待 guardian 校验（快照防撕裂实现口径、各叶上报面契约、Profiler 边低侵入性） |

## 1. 模块定位与边界

### 1.1 单一职责
PhysicsStats 观测：原子/锁快照聚合发布（防 u32/f64 撕裂，THR-R03）；bodyCount / activeBodies / lastStepMs / eventsPerFrame / droppedStayEvents / droppedAll 六计数归集；QueryPhysicsStats 快照读取；Physics→Profiler 低侵入打点（v1.3 显式允许边）。

### 1.2 明确不做什么（边界裁剪）
- **禁止写任何模拟状态**（特化禁令——纯观测只读侧）；
- 不做 dropped 计数产出（events 叶）、不做步进耗时产生（stepper 叶）——本叶仅**归集与快照**；
- 不做面板/UI（Editor 消费 QueryPhysicsStats 自行呈现——红色告警链路的呈现归 Editor）；
- 不做告警决策（droppedAll 的 Error 级诊断告警由 events 叶产出，本叶不重复告警）。

### 1.3 依赖上下（对照拆分子图）
- **外部依赖**：Core（原子原语）、Profiler（打点，显式边）；**模块内依赖**：contracts；
- **显式禁令（DEP-R06 模块内加严）**：本叶**对 Jolt 零感知**（五零感知叶之一）——内存观测的 Jolt 数据经 world 叶 ReportJoltMemoryBytes 归集，本叶不接触 JPH::；
- 其余禁令：禁 ECS/Asset/Math 深依赖（子图未授权 Math）；禁 Renderer/RAHI/Scene/Editor/App（banned_edges）；快照聚合禁止无锁读撕裂字段（原子/锁快照强制）。

## 2. 对外 API 契约

> 线程标注（THR-R01 逐 API）——上报面按来源叶线程分开列示：

>
> **[Physics] 上报面**（stepper 步末调用）：
```
fn ReportStepTiming(lastStepMs: f64, activeBodies: u32) -> void     // [Physics]；步末原子写
fn ReportSimCounts(bodyCount: u32) -> void                          // [Physics]（或 [Game·S1]，随 bodyCount
                                                                    //  权威源裁决挂 §9-ST2）
```
>
> **[Game·S1] 上报面**（events/body_sync 归集链）：
```
fn ReportEventCounters(droppedStay: u32, droppedAll: u32, eventsPerFrame: u32) -> void   // [Game·S1]
                                                                        //  来源 = events 叶计数读取
fn ReportWorldMemory(bytes: u64) -> void                            // [Game·S1 或 [Any]]；来源 = world
                                                                    //  ReportJoltMemoryBytes（≤32MB 观测）
fn SnapshotAndPublish() -> void                                     // [Game·S1]；聚合原子字段 → 锁内快照
                                                                    //  发布（防撕裂写侧屏障，THR-R03）
```
>
> **[Any] 读面**：
```
fn QueryPhysicsStats() -> PhysicsStats      // [Any 只读]；读侧快照语义——返回已发布的完整快照副本，
                                            //  字段一致（同一快照代），无撕裂（THR-R03 父详设 §2.5 口径）
fn ReportToProfiler() -> void               // [Game·S1]；低侵入打点（lastStepMs/内存——Profiler 显式边）
```

- ABI 档位：PhysicsStats 字段 v1-evolving（父详设 §2.6——字段增删不改快照机制）；API internal；
- 线程约束：写侧原子字段（多写者：[Physics]+[Game·S1] 不同字段组）、发布为锁内一致性快照（整组一致读）——原子粒度 vs 锁粒度为 §9-ST1 权衡点；禁止读撕裂（禁止直接逐字段裸读原子量组作为返回值）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **原子字段组**：lastStepMs(f64)/bodyCount/activeBodies/eventsPerFrame/droppedStayEvents/droppedAll/joltMemoryBytes——各组原子量，Cache 行隔离防伪共享（§9-ST3）；分配 Tag=Physics；
- **快照结构**：PhysicsStats（contracts，v1-evolving）+ 发布代次（读侧取一致代快照）；
- **所有权**：全部归本叶；上报面为推送语义（各叶主动上报——§9-ST4 拉式备选）；
- **生命周期**：随 Init 创建清零、随 Shutdown 销毁（组件注册表同进程级，本叶数据无进程级保留需求）；
- **指针/引用约束**：无引用跨界；快照为值拷贝出读接口；禁止缓存他叶内部状态指针。

## 4. 关键时序流程

- **初始化**：facade::Init → 字段组清零 + 快照代次置零 + Profiler 打点注册；
- **更新**：[Physics] 步末 ReportStepTiming/ReportSimCounts → [Game·S1] ReportEventCounters/ReportWorldMemory → SnapshotAndPublish（快照代++）→ ReportToProfiler；
- **异步**：多线程写不同原子字段组 + 锁内一致快照发布——读侧随时 QueryPhysicsStats 无阻塞（锁竞争窗极小，发布 <1µs 量级）；
- **销毁**：无特殊路径（随 Shutdown 清理）。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 计数溢出（u32 回绕） | 回绕容忍（观测值，非语义数据）+ DEBUG 告警 | 不崩溃 |
| 上报缺失（某叶未上报） | 快照保留上一代值（stale）+ 快照代不推进该字段组口径 | Editor 侧呈现 stale 标记（可选演进） |
| 降级模式 | 上报照常（步进耗时=0/活动体=0——降级态可见） | 观测面连续 |
| Profiler 不可用 | 打点静默降级（空实现） | 低侵入原则，不影响主链路 |

## 6. 性能预算、复杂度、热点、压测指标

- 零堆分配；上报 O(1) 原子写；快照发布 O(字段数)（常量级）；
- 热点：无（观测面刻意低频低耗——步末一次上报 + 帧内一次发布）；压测：并发上报 + 并发读撕裂注入验证（无撕裂进 M5 合规项）；内存观测支撑 ≤32MB 预算验收（父详设 §6）。

## 7. 序列化/持久化规则

不适用——统计为纯运行时观测，无持久化承诺。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 六字段全链路上报→快照→读取一致；Profiler 打点值与快照一致 |
| 边界 | u32 回绕；字段缺省上报（stale 语义）；快照代次单调 |
| 异常 | 上报缺失降级；Profiler 空实现注入 |
| 并发 | **撕裂注入测试**：[Physics]+[Game·S1] 并发上报 × 多线程 QueryPhysicsStats——快照内字段组一致性（同一代）；伪共享性能验证（Cache 行隔离前后对比） |
| 合规 | `JPH::` 零感知扫描；禁写模拟状态扫描；无锁裸读撕裂模式扫描（特化禁令） |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **放行标注（批次 2 叶子评审 · LEAF-BATCH2-RELEASE，2026-11-28，对标放行·推荐结论留档可人工改判）**：ST-1~ST-5 已放行——ST-1 经 LEAF-BATCH2-RELEASE ㉑ 明确倾向=**①锁内一致快照**；ST-2~ST-5 倾向=①当前口径（[Physics] 步末权威 / padding 隔离 / 推式上报 / 上报面维持 v1-evolving 不入 frozen）。

| # | 决策点 | 候选方案 | 联动标注 |
|---|---|---|---|
| ST-1 | 快照一致性实现 | ①锁内一致快照发布（当前口径，读写屏障简单）②seqlock 双缓冲代次 ③全字段打包原子（128B 限制内打包困难） | THR-R03 实现口径，需 guardian 确认（**宪法实现口径**） |
| ST-2 | bodyCount 权威源与上报线程面 | ①[Physics]（步末真实态）②[Game·S1]（registry 权威态） | registry/body_sync 联动（**跨叶联动**） |
| ST-3 | 原子字段 Cache 行隔离 | ①padding 隔离（当前口径）②接受伪共享（字段少，影响小） | 单叶内性能权衡 |
| ST-4 | 上报模型 | ①推式（各叶主动上报，当前口径）②拉式（stats 快照时点向各叶查询——引入跨叶读接口） | 联动 events E-3 / world 上报面（**跨叶联动**） |
| ST-5 | 上报 API 冻结建议 | 各叶上报面是否纳入 v1-frozen（上报签名变更会牵动三叶） | contracts C-5 演进纪律联动（**跨叶联动**） |
