# ECS-2 实体目录与代际句柄（entity_directory）详细设计

> 文档版本：v1（2026-11-29，module-designer 首次产出）　评审状态：**待 guardian 评审**
> 父详设：docs/ecs_module_detailed_design.md v1.1（映射小节：§2.1 行为行、§3.2 Entity 目录全部、§5 悬垂访问行、§6 Create/Destroy/Get 预算行、§8 生命周期/边界/异常测试行）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：docs/ecs/split_L1.md——对应 §3 ECS-2、§4 底座三叶、§5 统一禁令+特化
> 行数预算：业务 C++ **≤500**（拆分预估 ~280：分页目录 ~120 + Create/Destroy/复用链 ~80 + 稀疏集 ~40 + 悬垂告警/校验 ~40）
> 拓扑位置：**底座三叶之一**（与 ECS-3/ECS-4 互不依赖）；下游：ECS-5（经 ECS-7 间接）、ECS-7、ECS-10；仅依赖 Core

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| D1 | 首次产出 | 待 guardian 评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责
Entity 生命周期底座：分页实体目录（页 64K 槽位，惰性分配）、槽位复用 + 代际递增、Entity→位置记录的 O(1) 定位、通用稀疏集原语（Get 热点路径两次间接之一，供 ECS-5 行索引复用）。

### 1.2 明确不做什么
- 不做 archetype 行内数据搬运（ECS-5）；不做组件存取（ECS-4/5）；
- 不定义 Entity 布局/代际语义（契约头物理落点=src/ecs/ecs_public_types.h，维护责任归 ECS-1；本叶只实现行为——guardian 意见 1 口径：消费契约头 ≠ 依赖 ECS-1 叶）；
- 不解释位置记录内容（目录记录为**不透明位置记录**：槽位指针占位 + row，指向类型由 ECS-5 填充/消费——避免 ECS-2→ECS-5 依赖边）。

### 1.3 依赖与禁令
- **依赖**：仅 Core（池分配器 Tag=ECS、DEBUG 告警日志）；
- **统一禁止清单（全叶）**：banned_edges 七模块（X02）；越层概念（02 §1.4）；std::thread（THR-R06）；直接 malloc/free（MEM-R01）；稳态零堆分配（MEM-R05：目录页池化复用）；internal 档外泄（API-R02）；
- **本叶特化**：禁止绕过代际校验的裸索引访问（ECS-R03，API 层面封死——不暴露 raw index 访问原语）。

---

## 2. 对外公开 API 契约

> Entity 类型来自契约头（v1-frozen，8B：u32 index + u32 gen，同 Handle 语义 Core §2.1）。线程标注 THR-R02 v2。

### 2.1 模块外可见（经 ECS-1 门面转发）
```
fn Create() -> Entity                 // [Game]；O(1) 摊还（目录槽位复用 + gen 递增）
fn Destroy(Entity) -> ErrorCode       // [Game]；死实体/Null → NotFound（错误码归段见 §9-2）
fn IsAlive(Entity) -> bool            // [Any]；O(1)；Null → false
```

### 2.2 模块内可见（internal 档）
```
type DirectoryRecord                  // 不透明位置记录：占位指针（指针宽度）+ row: u32；本叶不解释指向类型
fn Locate(Entity) -> DirectoryRecord*      // [Any 只读]；悬垂 → nullptr + DEBUG 告警（ECS-R03 无崩溃）
fn Bind(index, DirectoryRecord)             // [Game]；ECS-5 迁移完成后回写新位置
fn AllocSlotSet(n) / FreeSlotSet(...)       // 目录页批量供给（Init 预分配用）
fn SparseSetCreate(cap) -> SparseSetHandle  // 通用稀疏集原语（稠密数组 + swap 回填），供 ECS-5 entitySparse 复用
fn SparseSetAdd/Remove/At(handle, key) -> row   // O(1)；属 internal 档（父 §2.7 稀疏集）
```

### 2.3 ABI 稳定标记
| 接口组 | 档位 |
|---|---|
| Create/Destroy/IsAlive 语义 | v1-frozen（父 §2.1） |
| DirectoryRecord/SparseSet 原语、页表布局 | internal（父 §2.7 目录页表/稀疏集） |

**线程约束**：目录结构变更仅 [Game]（THR-R02 v2：Entity 创建/销毁属结构变更面）；Locate/IsAlive 只读 [Any]（并行 Job 可并发读，无锁读保证——目录页只增不缩、复用链仅 [Game] 消费）。

---

## 3. 数据模型与所有权
- **分页目录**：页 64K 槽位，页惰性分配（Tag=ECS）；页内槽位 = { gen: u32; record: DirectoryRecord; alive: bool }；
- **复用链**：销毁槽位入空闲复用链 + gen 递增（代际防悬垂的唯一机制）；
- **所有权**：页内存归 World（经 ECS-1 Init 预分配），Tag=ECS，PoolAllocator；稳态零堆分配（MEM-R05）；
- **指针/引用约束**：Locate 返回的 record 指针有效期=至下次结构变更 flush（同步点契约，唯一归属 ECS-7）；禁止跨同步点缓存；禁止组件内引用本目录内部结构（ECS-R02 由 ECS-3 注册门槛保证）。

## 4. 关键时序流程

### 4.1 初始化（Init 阶段，由 ECS-1 编排）
预分配首目录页 + 复用链置空 + gen 基线 = 0。

### 4.2 Create（[Game]）
复用链非空 → 弹出槽位、gen+1、alive=true；否则追加新槽位（页满 → 惰性分配新页）。O(1) 摊还。

### 4.3 Destroy（[Game]）
代际校验（gen 不符 → NotFound，无崩溃）→ 清 record、alive=false、入复用链。行数据回收归 ECS-5（经 ECS-7 迁移入口），本叶仅回收身份槽位。

### 4.4 悬垂访问（[Any]）
IsAlive/Get 路径：gen 比对失败 → nullptr/false + DEBUG 告警（父 §3.2/§5，ECS-R03 结构性保证不崩溃）。

### 4.5 销毁
页内存全部归还池，Tag=ECS 统计归零校验（父 §4.4）。

## 5. 异常与失败路径
| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 目录页分配 OOM | Result 传播（Core 失败路径），Create 失败返回错误 | 上层重试；无静默降级 |
| 悬垂 Entity 访问 | Locate→nullptr + DEBUG 告警；Destroy→NotFound | 不崩溃（ECS-R03） |
| gen 回绕（10^7 压测窗口） | 槽位 gen 与句柄 gen 双向比对天然防护；回绕碰撞概率 = 10^7/2^32 量级，可接受（§9-5） | — |
| Null 实体全 API | 统一短路返回（false/nullptr/NotFound） | 无崩溃 |

## 6. 性能预算
| 项 | 预算 | 复杂度 |
|---|---|---|
| Create | <200ns（父 §6） | O(1) 摊还 |
| Destroy（身份回收侧） | 目录操作 <200ns；组件迁移 <2µs 归 ECS-5 | O(1) |
| IsAlive/Locate | <50ns 合计预算内（目录 + 稀疏集两次间接） | O(1) |
| 目录规模 | 100 万实体分页支持（父 §8 边界行） | 页数 = ceil(N/64K) |

**热点**：Locate（Get 热点路径第一跳）。**风险点**：页惰性分配的首次访问缺页抖动（Init 预分配缓解）。

**压测指标**（父 §8/§6）：10^7 次增删稳定性；100 万实体目录分页正确性；悬垂访问 100% 捕获（DEBUG 测试集）。

## 7. 序列化/持久化规则
不落盘。Entity 句柄的跨帧/跨存档有效性由 Scene 序列化层重建（本叶 gen 语义为其提供防悬垂基础）；本叶无持久化义务。

## 8. 单元测试清单
| 类别 | 用例 |
|---|---|
| 正常 | Create/Destroy 槽位复用 + gen 递增正确性；Locate/Bind 回写往返一致性 |
| 边界 | Null 实体全 API 安全；100 万实体目录分页；页满惰性分配；10^7 次增删稳定性 |
| 异常 | 悬垂访问 nullptr + DEBUG 告警捕获；死实体 Destroy→NotFound；目录页 OOM 注入 |
| 并发 | 多 Job 并发 Locate/IsAlive 只读正确性；[Game] 写侧互斥断言 |
| 合规 | 公共面无 raw-index 访问原语扫描（ECS-R03 特化禁令）；无 banned_edges 符号 |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

| # | 决策点 | 候选 | 跨叶联动 |
|---|---|---|---|
| F2-1 | 目录页 64K 槽位常量可配置性 | 冻结常量 vs EcsConfig 暴露 | **跨叶**：ECS-1 EcsConfig（F1-1 合并工单候选） |
| F2-2 | Destroy NotFound 错误码归段 | Core 通用段 0x0001 vs ECS 段 0x0004 扩充 0005 | **跨叶**：ECS-1 错误码总表、ECS-7 死实体命令口径 |
| F2-3 | 稀疏集原语实现选型 | 稠密数组+swap 回填（当前默认）vs 开放寻址哈希 | **跨叶**：ECS-5 entitySparse 复用口径 |
| F2-4 | 悬垂访问 RELEASE 告警计数 | 仅 DEBUG 告警 vs RELEASE 告警计数进 EcsStats | **跨叶**：ECS-10 计数口径 |
| F2-5 | gen 位宽与回绕策略 | 维持 u32 双向比对 vs gen 扩位 | **跨叶**：契约头 Entity 布局（v1-frozen，变更代价高——倾向维持） |
