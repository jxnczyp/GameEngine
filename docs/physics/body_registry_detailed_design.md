# body_registry 叶子详细设计（Physics L2-2c：Entity↔BodyID 双向映射）

> 文档版本：v1.1（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/physics_module_detailed_design.md` v1.2 ——章节映射 §3（映射表）、§4.3（悬垂实体事件过滤）、§3（禁止持有清单）
> 拆分文档：`docs/physics/split_L1.md` ——L2-2c（§3）、§4 依赖子图、§5 统一禁令 + body_registry 特化禁令
> 上位引用：03 宪法（DEP-R06 加严 / ECS-R03 代际语义 / THR-R01 / THR-R03 / THR-R07 / MEM-R01）· 04 运行时模型 §2.1
> 公共类型引用：Core（容器/分配器）、ECS（Entity 值类型+代际校验接口）、contracts

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 首版 | — | 未评审；待 guardian 校验。**提交澄清项：split §5 特化禁令"禁止在步进回调线程之外的线程写入"与父详设 §3"Owner=本模块主控线程 [Game]"表述冲突**——本文按父详设口径（写侧唯 Owner=[Game·S1]）设计，冲突移交 guardian 裁定（§9-R1） |
| v1.1 决议回填 | — | 工单包⑩ W-2 已决议（路线②，2026-11-28）：本叶经 JoltPassport 持有受限引用，注记落位见 §1.3/§9 |

## 1. 模块定位与边界

### 1.1 单一职责
Entity↔BodyID 双向哈希映射（O(1)）：映射增删的**唯一变更入口**、悬垂实体判定与过滤（ECS-R03 代际语义）、BodyID 隔离（Jolt 内部类型不外泄——出叶接口一律 Entity 或 opaque BodyRef）。

### 1.2 明确不做什么（边界裁剪）
- 不做体创建/销毁（仅记录映射，体操作归 body_sync/world）；
- 不做事件过滤策略本体（events 叶消费本叶的存活判定结果做过滤协调）；
- 不含业务逻辑（纯数据结构 + 唯一变更入口）；不做序列化。

### 1.3 依赖上下（对照拆分子图）
- **外部依赖**：ECS（Entity 值类型与代际校验）、Core（容器/分配器）；**模块内依赖**：contracts；
- **Jolt 叶白名单声明**：允许 include Jolt（六叶之一）——**仅 BodyID 存储需要**，BodyID 不得出现在任何出叶接口签名中（以 opaque BodyRef 包装）；
- **通行证注记（W-2 决议·路线②，2026-11-28）**：本叶经 world 唯一签发的 **JoltPassport** 持有受限引用（JPH:: 系统面访问通道），**Passport 禁出叶**（不得传至 6 Jolt 叶集之外的任何叶或模块外）；本叶持有者身份登记于 `rules/engine_rules.yaml` DEP-R06 注记（6 白名单持有者名单：world/shape_build/body_registry/body_sync/stepper/query）；
- 显式禁令：禁 Asset/Math 依赖（子图未授权）、悬垂判定必须走 ECS 代际校验、禁止裸索引。

## 2. 对外 API 契约

> 线程标注（THR-R01 逐 API）：
> - **写侧**：Insert/Remove/Clear 仅 [Game·S1]（body_sync 消费点）——Owner=[Game] 主控（父详设 §3 口径；split 特化文字冲突见 §0/§9-R1）；
> - **读侧**：Lookup/ReverseLookup/IsAlive [Any 只读]——含 [Physics] 步进线程（stepper 写回命令生成、ContactListener Entity 归因）与 [Any]（query）。

```
fn Insert(entity: Entity, body: BodyRef) -> Result<void>       // [Game·S1]；唯一变更入口；重复插入 → 错误
fn Remove(entity: Entity) -> Result<BodyRef>                   // [Game·S1]；返回被移除 BodyRef 供体销毁
fn Clear() -> void                                             // [Game·关停]；THR-R09 世界销毁段
fn LookupBody(entity: Entity) -> Option<BodyRef>               // [Any 只读]
fn ReverseLookupEntity(body: BodyRef) -> Option<Entity>        // [Any 只读]；ContactListener 归因路径
fn IsEntityAlive(entity: Entity) -> bool                       // [Any 只读]；ECS-R03 代际校验
                                                               //  （悬垂过滤协调的判定供给点，§4 消费序）
type BodyRef = opaque u64 包装                                  // JPH::BodyID 不外泄的叶内包装
```

- 错误码：DuplicateInsert / UnknownEntity → 模块 0x0007 段内部错误（internal 档位，contracts §2.6 扩展登记挂 C-4）；
- 线程约束：**读写并发窗口是本叶核心约束**——[Game·S1] 写与 [Physics] 读可能重叠（P-ARB-2 异步模式下上一帧 Step 仍在执行时 S1 写映射）→ 并发策略为 §9-R2 权衡点，当前口径 = S1 写窗口与物理线程活跃窗口不重叠时零锁、重叠时由 facade 在 Step 调用前完成 S1 写段保证 happens-before（现状表述，不预设）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **结构**：双向哈希表（Entity→BodyRef、BodyRef→Entity）+ 代际快照缓存（IsAlive 判定所需 ECS 代际的读取策略挂 §9-R2）；分配 Tag=Physics（MEM-R01）；
- **所有权**：映射表归本叶；BodyRef 为借用语义（体所有权在 world 域，由 body_sync 驱动）；
- **生命周期**：随世界创建/销毁（InitWorld 后 Clear，ShutdownWorld 前排空）；
- **指针/引用约束**：禁止缓存 ECS 组件指针（父详设 §3 禁止持有清单）；禁止缓存 JPH::BodyID 出叶——仅叶内存储；悬垂判定禁止裸索引（必须代际校验）。

## 4. 关键时序流程

```
初始化：随世界初始化清空（facade 序内）
更新（S1 写段）：body_sync 体创建 → Insert（唯一变更入口）
                体销毁 → Remove（立即销毁语义）→ 事件过滤协调（本帧该实体事件被过滤：
                stepper/events 消费 IsEntityAlive 判定——§9-R3 协调机制权衡）
更新（读段）：[Physics] stepper 写回命令生成（LookupBody）+ ContactListener 归因（ReverseLookupEntity）
             [Any] query RayHitInfo.entity 填充（ReverseLookupEntity + IsEntityAlive 悬垂过滤）
异步：P-ARB-2 异步模式下 [S1 写] 与 [Physics 读] 并发窗口管理（§9-R2）
销毁：facade THR-R09 → Clear
```

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 重复 Insert（同 Entity 二次插入） | 错误返回 + DEBUG 告警 | body_sync 侧兜底（SyncBodies 校验链前置） |
| Remove 未知 Entity | 错误返回（幂等宽容度挂 §9-R4） | 不崩溃，调用方计数 |
| 悬垂实体（代际失效） | IsEntityAlive=false → 消费叶过滤（query 填无效 Hit 拒绝 / events 过滤该实体事件） | 悬垂映射条目在 S1 写段统一清理 |
| 降级模式 | 映射表保留（数据在），查询返回 NoHit 与本叶无关（query/world 语义） | 无需本叶动作 |

## 6. 性能预算、复杂度、热点、压测指标

- 查找 O(1)（父详设 §6 热点列名项）；Insert/Remove 均摊 O(1)；内存 O(体数)，并入 ≤32MB 预算；
- 热点：LookupBody（stepper 每步 × 活动体）、ReverseLookupEntity（接触事件风暴路径）；
- 压测：1000 动态体下映射查找占比 <1% 单步预算（<40µs/步）；悬垂过滤路径无额外分配。

## 7. 序列化/持久化规则

不适用——映射为纯运行时状态，随模拟从组件 Payload 重建（父详设 §7 口径）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Insert/Lookup/Remove/ReverseLookup 往返一致；双向一致性（双向表同步） |
| 边界 | 大批量（10万级）插入性能不退化；BodyRef 包装可逆性；Clear 后全空 |
| 异常 | 重复 Insert 拒绝；未知 Remove；悬垂实体（代际失效）过滤全路径（query/events/stepper 消费面） |
| 并发 | **[S1 写] 与 [Physics 读] 并发 case**（P-ARB-2 异步模式）：并发读写无撕裂/无迭代器失效；IsAlive 判定与写段竞态下过滤正确性 |
| 合规 | BodyID 零外泄扫描（出叶接口签名无 JPH::）；裸索引扫描（代际校验强制）；Passport 禁出叶扫描（持有者名单对账 engine_rules.yaml DEP-R06 注记） |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **通行证注记（工单包⑩ · world W-2 已决议·路线②，2026-11-28）**：本叶经 world 唯一签发的 JoltPassport 持有受限引用，**Passport 禁出叶**；本叶在 6 白名单持有者名单内（名单登记于 `rules/engine_rules.yaml` DEP-R06 注记，机读核对：JPH:: 符号扫描限 6 白名单叶 + Passport 持有者名单核对）。

> **放行标注（批次 2 叶子评审 · LEAF-BATCH2-RELEASE，2026-11-28，对标放行·推荐结论留档可人工改判）**：R-2~R-5 已放行——倾向=①当前口径（happens-before 零锁 / 实时 IsEntityAlive 判定 / R-4 严格错误返回为保守登记 / 代际逐次判定），R-4/R-5 随 body_sync 重试与热路径实测可复议；R-1 维持已修正口径不动（不在本批放行面）。

| # | 决策点 | 候选方案 | 联动标注 |
|---|---|---|---|
| R-1 | **写侧线程口径澄清** | split §5 特化文字（"禁止在步进回调线程之外的线程写入"）vs 父详设 §3（Owner=[Game] 主控）——本文按父详设设计，需 guardian 定文字修订 | **跨文档冲突，guardian 裁定项** |
| R-2 | S1 写段与 [Physics] 读并发策略 | ①happens-before 保证（S1 写段在 Step 调用前完成，零锁——当前口径）②shared_mutex ③双缓冲快照（写侧写影子表，步首交换） | 联动 P-ARB-2 裁决（异步模式下①是否充分需重审）；body_sync/stepper/query 消费面（**跨叶联动**） |
| R-3 | 悬垂过滤协调机制 | ①消费点实时 IsEntityAlive 判定（当前口径）②S1 下发销毁黑名单给 events/stepper | 联动 events/stepper/body_sync（**跨叶联动**） |
| R-4 | Unknown Remove 语义 | ①错误返回（严格）②幂等成功（宽容） | 单叶内权衡，影响 body_sync 重试逻辑（**弱跨叶联动**） |
| R-5 | 代际校验调用时机 | ①每次读判定都查 ECS（正确但热路径开销）②本叶缓存代际快照 + S1 刷新 | 联动 ECS 接口面与 R-2 并发策略（**跨叶联动**） |
