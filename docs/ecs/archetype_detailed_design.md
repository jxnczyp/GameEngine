# ECS-5 Archetype 组织与迁移（archetype）详细设计

> 文档版本：v1.1（2026-11-28 批次 2 叶子评审 W1 口径回填）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：docs/ecs_module_detailed_design.md v1.1（映射小节：§3.1 archetypes/ChunkList/entitySparse 结构、§2.3 Add/Remove 行为行、§6 Add/Remove 与 flush 摊还预算行、§5 OOM 回滚行的迁移侧、§8 结构变更类测试行）
> 拆分文档：docs/ecs/split_L1.md——对应 §3 ECS-5、§4 中层、§5 统一禁令+特化、**§3 超限风险提示（非豁免）**
> 行数预算：业务 C++ **≤500**（拆分预估 **~380，模块内最大子块**）；**超限裁剪预案注记见 §1.4**
> 拓扑位置：{ECS-2,3,4} → **ECS-5** → ECS-6 → {ECS-7,8} → ECS-9 → ECS-10 → ECS-1；依赖 ECS-3（size/align/ComponentIdSet）、ECS-4（chunk 原语）、ECS-2（WriteBackLocation/稀疏集原语，缺边补登 2026-11-28）；下游：ECS-6（匹配）、ECS-7（迁移执行）、ECS-10（archetypeCount 只读）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| D1 | 首次产出 | 待 guardian 评审 |
| 回填 | 已放行注记 | 批次 2 叶子评审 UE 对标（2026-11-28）：W1 已放行——维持 undo 日志默认（E-ARB-2 放行：UE FTransaction undo 日志口径），随 E-ARB-2 联动注记落位（§1.2/§9）；工单包 1~5 相关内容不触碰 |

---

## 1. 模块定位与边界

### 1.1 单一职责
Archetype 逻辑组织层：typeMask 组件集管理、archetype 内 chunk 列表与实体行归属（entitySparse：row 索引）、增删组件导致的**跨 archetype 迁移**（O(组件数)，列数据拷贝 + 行交换）、批量同型迁移的 chunk 级摊还搬运、迁移路径上的 undo 记录上报入口。

### 1.2 明确不做什么
- 不持有/执行 undo 日志与回滚策略（ECS-7，单向接口：本叶只上报记录，不知道回滚策略——**E-ARB-2 已放行维持 undo 日志默认（W1 已放行注记，2026-11-28：UE 编辑器事务 FTransaction undo 日志口径，非快照回滚；整 World 快照仅限关卡切换事务低频路径），选型变更不触碰本叶边界**）；
- 不做命令入队（ECS-7）；不做查询迭代语义（ECS-6）；不做 chunk 物理分配/布局计算（ECS-4）；
- Archetype/Chunk 内部布局 internal 档唯一归属本叶（父 §2.7；chunk=16KB 例外归 ECS-4）；
- **预留块（不设独立叶子，不预支结构）**：E-ARB-1 滞留缓冲（高频结构变更的迁移抖动优化）为内部演进块，触发条件 = 实测同步点 >2ms 后立项，届时在本叶内演进、不新增叶子（split §1.3）。

### 1.3 依赖与禁令
- **依赖**：ECS-3（size/align 查询、ComponentIdSet）、ECS-4（AllocChunk/列搬运原语）、**ECS-2（WriteBackLocation 目录回写 + entitySparse 复用 ECS-2 稀疏集原语——叶子评审缺边补登 2026-11-28，split_L1 已同步登记）**；Core（Tag=ECS 分配）；
- **统一禁止清单（全叶）**：banned_edges 七模块（X02）；**越层概念含"关卡/Transform 层级"**——对组件字段的任何语义解释禁止（02 §1.4）；std::thread（THR-R06）；直接 malloc/free（MEM-R01）；稳态零堆分配（MEM-R05：迁移缓冲池化复用）；internal 档外泄（API-R02）；
- **本叶特化（E-ARB-5/THR-R02 v2 内化）**：**迁移本体仅 [Game] 线程**（结构变更仅主线程可变，组件值按声明读写集并行写的是"值写路径"而非迁移路径——值写授权管理归 ECS-6/7/9 声明侧，本叶不承载）；禁止同步点外迁移路径放行（调用侧守卫在 ECS-7，本叶 DEBUG 断言调用上下文为第二道防线）；禁止持有/执行 undo 日志与回滚策略。

### 1.4 超限裁剪预案注记（split §3 原文要求，非豁免）
若本详设实施超 500 行：①优先将"批量同型迁移的 chunk 级搬运"独立为 ECS-5 的**兄弟叶**（依赖 ECS-4，依赖方向不变）；②若裁剪后仍超限且与迁移执行强耦合，按规约提交**【拆分豁免，待仲裁】**交收口 Agent。本预案不改变当前文档边界。

---

## 2. 对外公开 API 契约

> 全部为模块内接口（internal 档）；对外经 ECS-1 门面 Add/Remove/Get 转发。线程标注 THR-R02 v2。

### 2.1 组织与定位（internal）
```
type ArchetypeRef                     // internal 不透明引用；布局（typeMask/chunks/entitySparse）internal
type ComponentIdSet                   // 位集（位宽选型见 §9-1，联动 ECS-3 ComponentId 上限）
fn FindOrInsert(typeMask) -> ArchetypeRef        // [Game]；archetype 查找/创建
fn Locate(archetypeRef, Entity) -> (chunkHandle, row)   // [Any 只读]；Get 热点第二跳
fn WriteBackLocation(Entity, loc)     // [Game]；迁移完成后经 ECS-2 DirectoryRecord 回写
                                      // （ECS-5→ECS-2 边——叶子评审缺边补登 2026-11-28，split_L1 已登记）
```

### 2.2 迁移执行（v1-frozen 行为语义，仅 [Game]，仅经 ECS-7 迁移入口调用）
```
fn AddColumn(loc, ComponentId, valueBytes) -> loc'    // O(组件数)：目标 archetype 定位 → 列拷贝 → 行交换 → 回写
fn RemoveColumn(loc, ComponentId) -> loc'             // 同上（列清除 + 尾行交换回填）
fn MoveRow(srcLoc, dstLoc)                            // 行交换原语（批内复用）
fn BatchMoveChunk(同型迁移批次) -> void               // chunk 级摊还搬运（父 §6 flush 摊还口径的执行侧：
                                                      //  批量同型迁移按批摊还，1000×2µs=2ms 上界自洽）
```

### 2.3 查询匹配（[Any 只读]，供 ECS-6）
```
fn Match(with, without: ComponentIdSet) -> ArchetypeIter   // typeMask 包含/排除判定；收集 chunk 集素材
```

### 2.4 undo 记录上报入口（E-ARB-2 单向接口；ECS-7 初始化期注入一次；W1 已放行维持默认）
```
fn SetUndoRecorder(sink: fn(UndoRecord))     // 本叶不持日志、不知道回滚策略
type UndoRecord { kind: ColumnAdded/ColumnRemoved/RowMoved/ChunkBatchMoved;
                  before: 位置快照要素; payload: 复制缓冲引用（池化） }
```

### 2.5 ABI 稳定标记
| 接口组 | 档位 |
|---|---|
| Add/Remove 迁移行为语义（O(组件数)、值拷入语义） | v1-frozen（父 §2.3） |
| ArchetypeRef/ComponentIdSet/UndoRecord 形态、typeMask 布局 | internal（父 §2.7 Archetype 布局） |

---

## 3. 数据模型与所有权
- Archetype { typeMask: ComponentIdSet; chunks: ChunkList（ECS-4 ChunkHandle 列表）; entitySparse: SparseSet<u32 row>（复用 ECS-2 原语，§9-5） }；
- 所有权：archetype 表与迁移缓冲归 World（Tag=ECS，池化复用，稳态零分配）；chunk 内存归 World（ECS-4）；组件值随 chunk；
- 指针/引用约束：Locate 返回 (chunkHandle, row) 仅限同步点间有效（ECS-7 契约）；UndoRecord.payload 指向池化缓冲，所有权在 ECS-7 消费侧（记录消费完归还池）——**缓冲所有权边界见 §9-2**；
- 禁止持有（父 §3.1）：组件内指针/引用/智能指针（ECS-3 拦截）；组件字段引用他实体组件（仅 Entity 句柄/资源 Handle）。

## 4. 关键时序流程

### 4.1 初始化
archetype 表预分配；undo recorder 注入（ECS-7）；首 archetype（空组件集）建立。

### 4.2 AddColumn（[Game]，同步点内，经 ECS-7 守卫）
DEBUG 断言调用上下文（守卫主责在 ECS-7）→ FindOrInsert(新 typeMask) → 无该组件时跨 archetype 迁移：逐列拷贝（ECS-4 原语）→ 新值按值拷入 → 尾行交换回填 → WriteBackLocation（ECS-2）→ UndoRecord 上报。OOM 任一步失败 → 已执行步骤逆序上报由 ECS-7 回滚，返回失败。

### 4.3 批量同型迁移（flush 摊还，[Game]）
ECS-7 flush 中累积的同型命令聚合为批次 → BatchMoveChunk chunk 级搬运（ECS-4 列块拷贝）→ 单条 ChunkBatchMoved 记录上报（粒度见 §9-2）。

### 4.4 查询匹配（[Any]）
ECS-6 Query 构造时调用 Match 收集 archetype/chunk 集（本叶只读遍历）。

### 4.5 销毁
逐 archetype 释放 chunk 列表（ECS-4 Release）→ 表清空 → Tag=ECS 归零校验。

## 5. 异常与失败路径
| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 迁移中途 OOM | 立即停止 + 已执行步骤的 undo 记录全部上报 → ECS-7 逆序回滚 → OutOfMemory 返回 | World 保持 S1 前一致（ECS-7 契约）；下一帧重试，连续失败 Fatal 日志 |
| 同步点外迁移调用 | 本叶 DEBUG 断言（第二道防线，主守卫在 ECS-7） | DEBUG 捕获；RELEASE 依赖调用侧守卫 |
| FindOrInsert 表扩容 OOM | Result 失败（同上回滚链） | — |
| 批次内部分失败 | 批次原子性：整批上报回滚（chunk 级记录单条覆盖） | — |

## 6. 性能预算
| 项 | 预算 | 复杂度 |
|---|---|---|
| Add/Remove（迁移） | <2µs/实体（10 组件口径，父 §6） | O(组件数) |
| Locate | Get <50ns 预算的第二跳 | O(1)（稀疏集） |
| 批量同型迁移 | 按批摊还，flush 总账 <2ms @1000 次（父 §6） | chunk 级 memcpy |
| Match | 查询迭代 10 万实体 <1.5ms 的前置收集 | O(archetype 数) |

**热点**：AddColumn/RemoveColumn（迁移抖动风险，E-ARB-1 预留块对应）、Locate（稀疏集路径）。**压测指标**（父 §6）：≤1000 次结构变更 @10 万实体 flush <2ms；10 万实体 × 3 系统 full tick <8ms。

## 7. 序列化/持久化规则
不落盘。支撑项：列数据 trivially copyable 保证 Scene 可按钩子 offset 按列遍历（配合 ECS-4 物理连续性）；本叶不理解字段语义。

## 8. 单元测试清单
| 类别 | 用例 |
|---|---|
| 正常 | Add/Remove 迁移后数据逐列比对（值拷入语义）；行交换回填正确性；FindOrInsert 幂等 |
| 结构变更 | 同步点外直接 Add/Remove 的 DEBUG 断言捕获（父 §8 行）；迁移后 ECS-2 目录回写一致性 |
| 事务 | flush 中 OOM 注入 → undo 记录逆序回滚后逐列全量比对（配合 ECS-7 事务测试） |
| 边界 | 10 组件实体迁移 <2µs；typeMask 位宽上界（TypeMask 溢出处理，父 §8）；批量同型迁移批次摊还正确性 |
| 并发 | 迁移 [Game] 独占断言；Match/Locate 并发只读安全（与 [Game] 迁移的同步点隔离验证） |
| 合规 | 无 undo 日志持有/回滚执行逻辑扫描（特化禁令）；无组件语义解释/越层概念扫描 |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

**已放行注记（批次 2 叶子评审 UE 对标，2026-11-28）**：
- **W1 已放行：维持 undo 日志默认**（E-ARB-2 放行：UE 编辑器事务 `FTransaction` undo 日志口径而非快照回滚；本叶维持"只上报记录、不持日志"的单向接口不变）。随 E-ARB-2 联动注记：E-ARB-2 选型若后续变更（受影响 archetype 快照），替换的是 ECS-7 内回滚编排实现，本叶边界与 UndoRecord 上报面不触碰（split §1.3 口径）。

| # | 决策点 | 候选 | 跨叶联动 |
|---|---|---|---|
| F5-1 | typeMask 位宽选型 | u64 单字（≤64 组件）vs 多字 ComponentIdSet | **跨叶**：ECS-3 ComponentId 上限（F3-3 合并单工单候选）；**未落定，维持待权衡** |
| F5-2 | **undo 记录粒度** | 每实体记录 vs 每 chunk 批单条记录（当前 ChunkBatchMoved） | **跨叶（强联动）**：ECS-7 回滚编排与 undo 日志内存口径——建议与 F7-1 合并为 guardian 权衡工单；**未落定，维持待权衡** |
| F5-3 | 迁移算法 | 逐实体 swap-remove（当前）vs 目标 chunk 重排批量写 | 性能 vs 实现复杂度；影响 F5-2 记录粒度；**未落定，维持待权衡** |
| F5-4 | E-ARB-1 滞留缓冲（挂起） | 触发阈值与驻留上限；实测同步点 >2ms 后立项 | **跨叶**：ECS-7 flush 观测、ECS-10 结构变更计数口径；本叶内部演进块，不预支结构；**挂起仲裁，本版不触碰** |
| F5-5 | entitySparse 实现 | 复用 ECS-2 SparseSet 原语（当前）vs 本叶私有实现 | **跨叶**：ECS-2（F2-3 合并候选）；**未落定，维持待权衡**（当前实现按"复用 ECS-2 原语"推进，对应缺边补登 ECS-5→ECS-2） |
