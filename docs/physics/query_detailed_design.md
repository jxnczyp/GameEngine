# query 叶子详细设计（Physics L1-4：只读查询域）

> 文档版本：v1.1（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/physics_module_detailed_design.md` v1.2 ——章节映射 §2.3（全部）、§6（Raycast 预算）、§8（golden 对账、span 当帧失效用例锚点）
> 拆分文档：`docs/physics/split_L1.md` ——L1-4（§2）、§4 依赖子图、§5 统一禁令 + query 特化禁令
> 上位引用：03 宪法（DEP-R06 加严 / THR-R01 / THR-R03 / MEM-R02 当帧语义 / 0x0007 归因）· 04 运行时模型 §2.2（per-thread FrameArena）
> 公共类型引用：Core（FrameArena/Result）、Math（Vec3）、contracts（RayHitInfo/QueryFilter/错误码）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 首版 | — | 未评审；待 guardian 校验（per-thread FrameArena 并发封闭性、Arena 预算耗尽语义） |
| v1.1 决议回填 | — | 工单包⑩ W-2 已决议（路线②，2026-11-28）：本叶经 JoltPassport 持有受限引用，注记落位见 §1.3/§9 |

## 1. 模块定位与边界

### 1.1 单一职责
四类物理查询实现：Raycast / SweepCast / OverlapSphere / OverlapBox；QueryFilter 应用；**per-thread FrameArena 结果缓冲**（并发封闭性）；Result 化（0x0007 段 NoHit/InvalidParam，归因自有 0x0007 段——物理域语义，不消费 Math.RayHit）。

### 1.2 明确不做什么（边界裁剪）
- **严格只读**：禁写 ECS、禁写映射表、禁写世界状态（特化禁令）；
- 不做物理调试渲染（Editor 层承接——本叶仅保证只读状态可拉取，不调用 Renderer）；
- 不做查询缓存/加速结构维护（broadphase 归 Jolt 内部）；
- 不做事件/写回相关逻辑。

### 1.3 依赖上下（对照拆分子图）
- **外部依赖**：Math、Core（FrameArena/Result）；**模块内依赖**：contracts、world、body_registry；
- **Jolt 叶白名单声明**：允许 include Jolt（六叶之一）——broadphase 访问经 world 间接层形态（world §9-W2 权衡联动）；
- **通行证注记（W-2 决议·路线②，2026-11-28）**：broadphase/查询 Jolt 访问面经 world 唯一签发的 **JoltPassport** 持有受限引用，**Passport 禁出叶**（不得传至 6 Jolt 叶集之外的任何叶或模块外）；本叶持有者身份登记于 `rules/engine_rules.yaml` DEP-R06 注记（6 白名单持有者名单：world/shape_build/body_registry/body_sync/stepper/query）；
- 显式禁令：禁 ECS/Asset 头（Entity 归因经 body_registry 反查，不直连 ECS）；共享复用结果缓冲禁止。

## 2. 对外 API 契约

> 线程标注（THR-R01 逐 API）：**全部 [Any 只读]**——含 Worker 并行线程；并发封闭性由 per-thread FrameArena 缓冲保证（模块内共享复用缓冲 = 数据竞争，禁止）。ABI 档位：查询类型 v1-frozen（contracts）；API 签名 v1-frozen（父详设 §2.6）。

```
fn Raycast(origin: Vec3, dir: Vec3(unit), maxDist: f32, filter: QueryFilter)
  -> Result<RayHitInfo>                                  // [Any 只读]；无交 = 0x0007_0001 NoHit；
                                                         //  dir 非单位 = 0x0007_0002 InvalidParam
fn SweepCast(shape: ShapeDesc, origin, dir(unit), maxDist, filter)
  -> Result<span<RayHitInfo>>                            // [Any 只读]；结果缓冲 per-thread
fn OverlapSphere(center: Vec3, radius: f32, filter) -> Result<span<RayHitInfo>>   // [Any 只读]
fn OverlapBox(halfExtents: Vec3, center, rotation, filter) -> Result<span<RayHitInfo>>  // [Any 只读]
// 结果缓冲契约：span 绑定调用方线程当前 FrameArena 分配；
// 生命周期 = 当帧（MEM-R02），帧尾失效——禁止跨帧持有（特化禁令）
// RayHitInfo.entity 归因：Jolt 命中 → body_registry.ReverseLookupEntity + IsEntityAlive 悬垂过滤
// 降级模式：world.IsDegraded → 全部返回 NoHit（父详设 §5 降级口径）
```

- 错误码：0x0007_0001 NoHit（含多结果查询空集）、0x0007_0002 InvalidParam（dir 非单位/radius≤0/半尺寸≤0）；
- 线程约束：无内部锁、无共享可变状态——每线程独立缓冲；filter.ignoreEntity 实现方式挂 §9-Q2（结果后过滤 vs Jolt 过滤器，均不改世界状态）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **结果缓冲**：每线程绑定其 FrameArena——查询结果在 Arena 内分配，所有权归 Arena（当帧统一释放）；本叶不管理 Arena 生命周期（Core 帧语义）；
- **所有权**：无持久状态；RayHitInfo 为值拷贝出 span；
- **生命周期**：span 当帧有效，帧尾 Arena 重置即失效；
- **指针/引用约束**：span 不出当帧；禁止缓存 JPH:: 命中结果跨调用；禁止共享缓冲（并发封闭性核心禁令）。

## 4. 关键时序流程

- **初始化**：无状态（降级态探测实时读 world）；
- **更新**：无常规更新；查询即时执行（broadphase 读 + 窄相计算 + Entity 归因）；
- **异步**：[Any] 并行查询——多线程同时调用，各自 Arena 缓冲互不干扰（并发封闭）；与 [Physics] 步进线程并发读世界（Jolt 读并发语义由 Jolt 保证——待验证项进 §8 并发测试）；
- **销毁**：无（span 帧尾自然失效）。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| dir 非单位 / 非法参数（radius≤0 等） | InvalidParam + DEBUG 告警 | 不执行查询 |
| 无交/空集 | NoHit（Result 化，不异常） | 正常路径 |
| 降级模式 | 全部返回 NoHit | 游戏逻辑存活（脚空场景语义，world 口径） |
| Arena 预算耗尽（结果超缓冲） | **语义待裁（§9-Q1）**：当前口径 = 截断至 Arena 容量 + 计数告警（有界，不阻塞） | 备选：返回错误。两案均保持有界与非阻塞 |
| 悬垂 Entity 命中 | IsEntityAlive=false → 过滤该命中（过滤后空集 → NoHit） | registry R-3 口径联动 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| Raycast | <5µs 常见；O(候选数)（Jolt broadphase） | 父详设 §6 |
| Overlap/Sweep | 随候选数线性；结果填充零堆分配（Arena） | 同上口径 |
| Entity 归因 | O(1)（registry 哈希） | registry §6 |

- 热点：broadphase 候选遍历、RayHitInfo 归因反查；压测：Raycast 精度 golden 对账（vs Jolt 直接调用）进 M5 回归；Worker 并行查询场景（4 线程 × 1000 次/帧）无竞争验证。

## 7. 序列化/持久化规则

不适用——查询为纯运行时即时操作，无状态无持久化。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 四类查询 golden 对账（vs Jolt 直接调用）；QueryFilter 层位掩码正反向；ignoreEntity 生效 |
| 边界 | maxDist=0；dir 贴单位容差边界；空集 → NoHit；span 长度=0；当帧末次查询帧尾失效验证 |
| 异常 | InvalidParam 矩阵（非单位 dir/radius≤0/半尺寸≤0）；降级模式全 NoHit；悬垂 Entity 命中过滤 |
| 并发 | **多线程并行查询无竞争**（per-thread 隔离验证）；查询与 [Physics] 步进并发读安全；同线程重复查询缓冲复用正确性 |
| 合规 | 严格只读扫描（禁写 ECS/映射/世界）；span 跨帧持有扫描；共享缓冲扫描（特化禁令三项）；Passport 禁出叶扫描（持有者名单对账 engine_rules.yaml DEP-R06 注记） |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **通行证注记（工单包⑩ · world W-2 已决议·路线②，2026-11-28）**：本叶经 world 唯一签发的 JoltPassport 持有受限引用（broadphase/查询 Jolt 访问通道），**Passport 禁出叶**；本叶在 6 白名单持有者名单内（名单登记于 `rules/engine_rules.yaml` DEP-R06 注记，机读核对：JPH:: 符号扫描限 6 白名单叶 + Passport 持有者名单核对）。

> **放行标注（批次 2 叶子评审 · LEAF-BATCH2-RELEASE，2026-11-28，对标放行·推荐结论留档可人工改判）**：Q-1~Q-4 已放行——倾向=①当前口径（截断+计数告警 / Jolt 过滤器回调 / Jolt 双读安全专项验证）；**Q-4 注**：多结果排序若补冻结口径，须经父详设修订登记（父详设未冻结面，不在叶内单方冻结）。

| # | 决策点 | 候选方案 | 联动标注 |
|---|---|---|---|
| Q-1 | Arena 预算耗尽语义 | ①截断+计数告警（当前口径，有界非阻塞）②Result 错误上浮 | 联动 Core FrameArena 帧预算口径（**跨模块联动**） |
| Q-2 | ignoreEntity 实现 | ①Jolt 过滤器回调（零结果浪费）②结果后过滤（简单，浪费候选） | 单叶内权衡；world 间接层 W-2 联动——**W-2 已决议（路线②，2026-11-28）：访问形态=JoltPassport，见 §1.3 通行证注记** |
| Q-3 | 查询与步进并发读的 Jolt 保证确认 | 依赖 Jolt 双读安全语义——需要专项验证还是加只读快照 | 联动 stepper P-ARB-2（异步模式下并发窗口更宽）（**跨叶联动**） |
| Q-4 | 多结果排序语义 | ①按距离升序（确定性）②broadphase 序（快） | 父详设未冻结排序——补冻结口径需 guardian 确认（**冻结面联动**） |
