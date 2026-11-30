# ECS-6 查询（query）详细设计

> 文档版本：v1.2（2026-11-29 架构收口修订批：QueryView = 声明派生受限访问面口径登记（宪法 ECS-R05 v1.6 / ECS-8 §2.6 联动——QueryView 仅暴露声明读写集内的组件访问面，系统 Update 侧组件值写访问必经本面）；**用户直接授权修订批，待 guardian 事后复核**；v1.1 = 2026-11-28 W2 回填）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：docs/ecs_module_detailed_design.md v1.1（映射小节：§2.4 全部、§5 QueryView 过期行、§6 查询迭代预算行、§8 查询类测试行）
> 拆分文档：docs/ecs/split_L1.md——对应 §3 ECS-6、§4 中层（依赖 ECS-5 + 契约头纪元计数器只读）、§5 统一禁令+特化
> 行数预算：业务 C++ **≤500**（拆分预估 ~280：注册/匹配 ~90 + ChunkView/ForEachChunk ~110 + 过期检测/便利形式 ~80）
> 拓扑位置：{ECS-2,3,4} → ECS-5 → **ECS-6** → {ECS-7,8} → ECS-9 → ECS-10 → ECS-1；依赖 ECS-5（匹配与 chunk 收集）+ 契约头 ecs_public_types.h（src/ecs/ 模块根目录，维护责任 ECS-1——本叶为**契约头消费**，非依赖 ECS-1 叶）；下游：ECS-9（系统查询视图）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| D1 | 首次产出 | 待 guardian 评审 |
| 回填 | 已放行注记 | 批次 2 叶子评审 UE 对标（2026-11-28）：W2 落定——SystemDecl（ECS-9 注册链）为**权威声明源**、本叶 QueryDesc 读写集为**消费派生副本**（UE Mass FMassProcessor 声明源同构）；与 ECS-8（F8-4）/ECS-9 三叶口径同步，见 §2.1/§3/§9 F6-5 标注 |

---

## 1. 模块定位与边界

### 1.1 单一职责
声明式查询：QueryDesc 注册（with/without + 读写集声明）、QueryView/ChunkView 迭代语义、QueryView 有效性（结构变更纪元计数器过期检测——**读侧唯一**）。

### 1.2 冻结面声明
Query/ChunkView 语义（父 §2.4）**唯一归属本叶**：类型物理落点=契约头（维护责任 ECS-1，guardian 意见 1 口径），语义演进/解释唯一归本叶；其余叶只消费，禁止跨叶复述或改写冻结语义（含"with/without 过滤不得改为隐式全量遍历"）。

### 1.3 明确不做什么
- 不做读写集校验（ECS-8：本叶 QueryDesc.read/write 仅为**声明载体**，校验归 ECS-8）；不做系统执行（ECS-9）；不做匹配底层的 archetype/chunk 物理（ECS-5/4）；
- **不做读写集声明的权威定义**（W2 已放行口径：权威声明源 = SystemDecl，归 ECS-9 注册链；本叶 QueryDesc.read/write 为消费派生副本——with/without 过滤语义仍为本叶权威）；
- 不承诺查询结果跨同步点有效（有效至下次结构变更 flush，v1-frozen 语义）。

### 1.4 依赖与禁令
- **依赖**：ECS-5（Match 收集）、契约头（StructureEpoch 只读）；Core；
- **统一禁止清单（全叶）**：banned_edges 七模块（X02）；越层概念；std::thread（THR-R06）；直接 malloc/free（MEM-R01）；稳态零堆分配（MEM-R05：视图缓冲池化复用）；internal 档外泄（API-R02）；
- **本叶特化（E-ARB-5/THR-R02 v2 内化）**：**本叶任何路径禁止对 World/组件写入**（查询 [Any] 只读面；组件值并行写按声明读写集在系统执行上下文授权，授权模型管理不在本叶）；**禁止跨同步点缓存 archetype 内部指针**（API-R06/父 §3.1 禁止持有行）；**纪元计数器读侧唯一**——本叶仅读取 StructureEpoch，全模块唯一写者为 ECS-7（单写者保证 v1-frozen 有效性语义可静态审计）。

---

## 2. 对外公开 API 契约

> 线程标注 THR-R02 v2：Query/QueryView 全部 [Any 只读]（并行 Job 可用）；RegisterQuery 仅 [Game] 初始化期。

### 2.1 注册（v1-frozen，O(1)）
```
type QueryDesc {
  read/write: span<ComponentId>        // 读写集声明【W2 已放行（2026-11-28 批次 2 叶子评审）：
                                       //  权威声明源 = SystemDecl（ECS-9 注册链，UE Mass FMassProcessor
                                       //  声明源同构）；本字段为消费派生副本，本叶不作为权威源、
                                       //  不承担声明一致性主责】
  with/without: span<ComponentId>      // 过滤语义权威仍归本叶（Query/ChunkView 语义 v1-frozen）
}
fn RegisterQuery(QueryDesc) -> QueryId  // [Game] 初始化期；父 §2.4 注册式为准（05 §1.4 模板式为语义等价示意）
```

### 2.2 查询与视图（v1-frozen 语义）
```
fn Query(QueryId) -> QueryView          // [Any 只读]；有效至下次结构变更 flush
QueryView:
  fn ChunkCount() -> u32                // O(1)
  fn ForEachChunk(fn(chunk: ChunkView))     // 逐 chunk 批量访问（SOA 语义，缓存友好）
  fn ForEach(fn(entity: Entity, components...))  // 逐实体便利形式（闭包经 chunk 内指针，O(n)）
ChunkView:
  fn Entities() -> span<Entity>         // 实体列
  fn Field<T>(ComponentId) -> span<T>   // SOA 列访问（消费 ECS-4 原语）
```

### 2.3 有效性（过期检测）
QueryView 构造时快照 StructureEpoch（契约头读侧）；过期行为：DEBUG 断言 / RELEASE 返回空视图 + 告警计数（父 §5 行）。

### 2.4 ABI 稳定标记
| 接口组 | 档位 |
|---|---|
| QueryDesc/QueryView/ChunkView 语义、过期契约 | v1-frozen |
| 视图缓冲/匹配缓存实现 | internal |

---

## 3. 数据模型与所有权
- 查询注册表：QueryId → QueryDesc 副本（**read/write 为 SystemDecl 权威声明的消费派生副本，W2 已放行口径；with/without 过滤声明为本叶权威**——副本仅支撑匹配与只读呈现，校验素材一致性主责随权威源 ECS-9 注册链，见 §9-5）；
- 视图构造缓冲：匹配得到的 chunk 句柄列表（**仅 ECS-4 ChunkHandle/ECS-5 chunk 集合，不持 archetype 内部裸指针**——API-R06）；
- 所有权：注册表与视图缓冲归 World（Tag=ECS，池化复用，稳态零分配）；
- 指针/引用约束：Field 返回 span 有效期=至下次结构变更 flush（同步点契约，唯一归属 ECS-7）；本叶不提供任何超出该窗口的稳定性承诺。

## 4. 关键时序流程

### 4.1 初始化
RegisterQuery 逐条登记（[Game]）；读写集声明随 QueryDesc 存档（**派生副本，W2 口径；权威源随 SystemDecl 注册链（ECS-9），校验素材一致性由注册链保证**）。

### 4.2 Query 构造（[Any]）
快照 StructureEpoch → ECS-5 Match(with/without) 收集 archetype → 展开 chunk 句柄集 → ChunkCount/遍历可用。O(实体数) 迭代，chunk 级批量。

### 4.3 迭代（[Any]）
ForEachChunk 走 ECS-4 Field 列原语（SOA 批量）；ForEach 为便利封装（RELEASE 内联验证，父 §6 风险点）。

### 4.4 结构变更后（过期）
ECS-7 flush 递增纪元 → 本叶已存视图 epoch 不匹配 → DEBUG 断言 / RELEASE 空视图 + 告警计数。

### 4.5 销毁
注册表与缓冲池归还。

## 5. 异常与失败路径
| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| QueryView 过期使用 | DEBUG 断言 / RELEASE 空视图 + 告警计数（父 §5） | 不崩溃；告警计数进监控面（§9-1） |
| RegisterQuery 重复语义（同读写集+同过滤） | 允许重复注册（各自 QueryId），不报错（v1 口径，§9-5） | — |
| 匹配结果为空 | 合法（空视图，ChunkCount=0） | — |
| Field 请求未含组件 | DEBUG 断言 + RELEASE 空 span | 不崩溃 |

## 6. 性能预算
| 项 | 预算 | 复杂度 |
|---|---|---|
| RegisterQuery | O(1) 注册（初始化期） | — |
| Query 构造 | O(archetype 数) 匹配 | Match 经 ECS-5 |
| 迭代 | O(实体数)，chunk 级批量 | **10 万实体全遍历 <1.5ms（含组件访问，父 §6 验收）** |
| queryTimeNs 计时 | 观测口径归 ECS-10（本叶提供计时埋点；ECS-10→ECS-6 只读消费边已补登 split_L1，2026-11-28） | — |

**热点**：ForEachChunk 列访问（剔除/物理写回热点）。**风险点**：ForEach 闭包间接层开销（RELEASE 内联验证）；匹配缓存失效重建抖动（§9-2）。

**压测指标**（父 §6）：10 万实体全遍历 <1.5ms 进回归基准。

## 7. 序列化/持久化规则
不落盘。查询无持久化语义；读写集声明不参与序列化（**权威声明源 = SystemDecl，归 ECS-9 注册链，W2 已放行口径**；校验归 ECS-8）。

## 8. 单元测试清单
| 类别 | 用例 |
|---|---|
| 正常 | with/without 过滤正确性（父 §8）；ForEachChunk SOA 列布局验证（stride/对齐，配合 ECS-4）；ChunkCount 一致性 |
| 边界 | 空匹配集；单实体单 chunk；with 与 without 交集声明（矛盾声明行为口径，§9-5） |
| 异常 | QueryView 过期检测（DEBUG 断言 + RELEASE 空视图两分支）；Field 请求未含组件；flush 后旧视图全 API 空视图验证 |
| 并发 | 多 Job 并发 Query/迭代只读安全；与 [Game] flush 的同步点隔离 |
| 合规 | 只读面扫描（本叶无任何 World 写路径——THR-R02 v2 特化禁令）；无 archetype 裸指针跨同步点缓存扫描（API-R06）；无 banned_edges 符号；QueryDesc 派生副本与 SystemDecl 权威源一致性用例（W2 口径，与 ECS-9 注册链联测） |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

| # | 决策点 | 候选 | 跨叶联动 |
|---|---|---|---|
| F6-1 | QueryView 过期 RELEASE 行为 | 空视图 + 告警计数（当前）vs 硬错误 | **跨叶**：ECS-10 告警计数口径、上层调用方容错；**未落定，维持待权衡** |
| F6-2 | 匹配缓存策略 | 每次 Query 全量匹配 vs flush 失效重建缓存 | **跨叶**：ECS-7 纪元失效通知口径（写侧事件）、ECS-5 Match 热度；**未落定，维持待权衡** |
| F6-3 | ForEach 便利形式实现 | 闭包经 chunk 指针（当前）vs 直接展开宏/内联形态 | RELEASE 内联验证；无跨叶；**未落定，维持待权衡** |
| F6-4 | without 过滤实现 | 逐 archetype mask 判定（当前）vs 补集索引 | 性能；无跨叶；**未落定，维持待权衡** |
| F6-5 | QueryDesc 读写集声明副本所有权 | 本叶持有（当前）vs ECS-8 持有权威副本 | **已放行（2026-11-28 批次 2 叶子评审 UE 对标，与 F8-4 合并同点收口）：W2 落定 SystemDecl（ECS-9 注册链）为权威声明源、本叶 QueryDesc 读写集为消费派生副本**（UE Mass FMassProcessor 声明源同构）；三叶（ECS-6/8/9）口径同步；ECS-8 ObserveRwsetAccess 声明副本来源指向权威源（消解"无状态"矛盾） |
