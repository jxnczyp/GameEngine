# ECS-4 Chunk 存储与池化（chunk_store）详细设计

> 文档版本：v1（2026-11-29，module-designer 首次产出）　评审状态：**待 guardian 评审**
> 父详设：docs/ecs_module_detailed_design.md v1.1（映射小节：§3.1 chunk/列/对齐行、§6 World 内存预算行、§8 查询类"chunk 满追加/stride 对齐"与边界类"有效率告警线"行）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：docs/ecs/split_L1.md——对应 §3 ECS-4、§4 底座三叶、§5 统一禁令+特化
> 行数预算：业务 C++ **≤500**（拆分预估 ~260：池化分配/复用 ~90 + 列布局/stride/对齐 ~90 + ChunkView 原语与告警线 ~80）
> 拓扑位置：**底座三叶之一**（仅依赖 Core）；下游：ECS-5（chunk 分配与列搬运原语）、ECS-6（列访问原语消费）、ECS-10（chunkCount/告警计数只读）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| D1 | 首次产出 | 待 guardian 评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责
chunk 物理存储层：16KB/64B 对齐 chunk 的分配与池化（MEM-R05 稳态零分配）、SOA-in-chunk 列布局（每组件一列、列起始对齐到组件 align、stride 计算）、chunk 空间管理与有效率告警线。

### 1.2 明确不做什么
- 不做 Archetype 组织与实体行归属（ECS-5）；不做跨 archetype 数据搬运（ECS-5）；
- 不做对列内容的任何解释（组件是纯数据，父 §1.2；越层概念禁令 02 §1.4）；
- **冻结面声明**：chunk=16KB + SOA-in-chunk（ECS-R01）的**唯一归属本叶**——契约头（维护责任 ECS-1）中仅作标注，断言与实现语义落在本叶（guardian 意见 1 口径）。

### 1.3 依赖与禁令
- **依赖**：仅 Core（PoolAllocator/内存统计）；
- **统一禁止清单（全叶）**：banned_edges 七模块（X02）；越层概念；std::thread（THR-R06）；直接 malloc/free（MEM-R01）；稳态零堆分配（MEM-R05）；internal 档外泄（API-R02）；
- **本叶特化**：**禁止 chunk 大小偏离 16KB**（ECS-R01 struct_assert；调整走 ARB-D12 回归基准，本叶不做配置化——含 DEBUG 构建不做小 chunk 诊断模式，见 §9-5）；**禁止对列指针有效性作任何承诺**（列指针有效性归 ECS-7 同步点契约）；**禁止未定义布局类型入列**（MEM-R08 门槛由 ECS-3 注册校验保证，本叶信任上游并复核 size/align 合法性）。

**关键边界澄清（防隐式依赖）**：本叶接收的列布局参数为**纯数值**（size/align 列表，由 ECS-5 从 ECS-3 取得后传入），本叶**不 include ECS-3、不认识 ComponentId 语义**（仅作不透明标识透传）——保持底座三叶互不依赖。

---

## 2. 对外公开 API 契约

> 全部为模块内接口（internal 档：Chunk 布局属父 §2.7 internal）；模块外经 ECS-6 ChunkView 语义间接暴露。

### 2.1 常量（v1-frozen，唯一归属本叶）
```
constants: CHUNK_SIZE = 16KB (16384B); CHUNK_ALIGN = 64B（缓存行）   // struct_assert 落点
```

### 2.2 布局计算与分配
```
type ColumnSpec { componentKey: opaque u16 标识透传; size: u16; align: u16 }
type ChunkLayout { columnCount; offsets[]; strides[]; maxRows }   // internal
fn ComputeLayout(span<ColumnSpec>) -> Result<ChunkLayout>
  // 列起始对齐到组件 align；实体列（Entity span，见 §9-3）计入布局；总占用 >16KB → Result 失败
  //（16KB 上限 = 布局失败路径，调用方 ECS-5 拆分 archetype，本叶不自动降级）
fn AllocChunk(ChunkLayout) -> ChunkHandle     // PoolAllocator Tag=ECS；OOM → Result（Core 失败路径）
fn ReleaseChunk(ChunkHandle)                  // 归还池空闲链；复用不重新布局（布局同型才复用）
```

### 2.3 列访问原语（ECS-6 ChunkView 消费面）
```
fn Entities(handle) -> span<Entity>           // 实体列（SOA 第 0 契约列）
fn Field(handle, columnIndex) -> span<byte>   // SOA 列访问（连续、stride=组件 size）
fn UsedRows(handle) / Capacity(handle) -> u32
fn Efficiency(handle) -> f32                  // 有效率 = UsedRows/maxRows；<85% 触发告警线计数
```

### 2.4 ABI 稳定标记
| 接口组 | 档位 |
|---|---|
| CHUNK_SIZE/CHUNK_ALIGN、SOA-in-chunk 列语义 | v1-frozen（ECS-R01） |
| ColumnSpec/ChunkLayout/ChunkHandle 形态、池策略 | v1-evolving→internal（演进不得破坏 ECS-6 ChunkView v1-frozen 语义） |

**线程约束**：chunk 结构变更（分配/释放/追加行）仅 [Game]（THR-R02 v2 结构面）；列内容按声明读写集可并行写（值写路径不经本叶 API，本叶不承载授权）；列只读访问 [Any]。

---

## 3. 数据模型与所有权
- chunk 内存归 World（Tag=ECS，PoolAllocator 空闲链复用）；组件值随 chunk 生命周期；`Add<T>` 入参值由 ECS-5 按值拷入列内；
- 池扩容仅发生在实体规模增长期（增长期分配计入 EcsStats，父 §3.1）；稳态零堆分配（MEM-R05）；
- 指针/引用约束：列指针有效期至下次结构变更 flush（ECS-7 契约），本叶不提供跨同步点稳定性；列内数据 trivially copyable（ECS-3 门槛）保证块拷贝安全（MEM-R08）。

## 4. 关键时序流程

### 4.1 初始化
池预分配（EcsConfig.componentCapacity 参与的预分配口径，§9-1 联动）；struct_assert 校验常量。

### 4.2 Add/Remove 迁移（[Game]，由 ECS-5 驱动）
ECS-5 经本叶 AllocChunk（新 archetype 首块）/列拷贝原语完成数据搬运；本叶只供给物理层。

### 4.3 chunk 满追加
满 → AllocChunk 追加新 chunk（O(1)，无失败路径除 OOM，父 §5 行）。

### 4.4 销毁
逐 chunk 归还池 → Tag=ECS 统计归零校验（父 §4.4）。

## 5. 异常与失败路径
| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| AllocChunk OOM | Result 传播 → ECS-5 迁移失败 → ECS-7 事务回滚（undo 逆序） | World 保持一致（ECS-7 契约） |
| ComputeLayout 总占用 >16KB | Result 失败，不静默拆列 | ECS-5 拆分 archetype |
| 有效率 <85% | 告警线计数（父 §6 告警线；监控面见 ECS-10） | 不阻塞运行 |
| 释放同型复用失败（布局不匹配） | 重新分配，不复用 | 无正确性风险 |

## 6. 性能预算
| 项 | 预算 | 复杂度 |
|---|---|---|
| Alloc/ReleaseChunk | O(1)（池空闲链） | <200ns |
| ComputeLayout | 初始化期一次性 | O(列数) |
| Field 列访问 | O(1) 指针算术（span 构造） | stride = size，无跨步跳访 |
| World 内存总账 | ≤256MB @100 万实体 × 8 组件（假设均值 ≤24B、有效率 ≥85% 告警线；均值更大按比例上修并面板显示，父 §6） | Tag=ECS |

**热点**：Field 列访问（ForEachChunk SOA 批量、剔除/物理写回热点路径的下层）。**压测指标**：stride/对齐验证（父 §8 查询类）；chunk 满追加；有效率告警线触发。

## 7. 序列化/持久化规则
不落盘。向 Scene 序列化提供的间接支撑：列连续布局 + 块拷贝安全（ECS-3 门槛）使 Scene 可按钩子 offset 遍历字段——本叶不理解字段语义，仅保证物理连续性。

## 8. 单元测试清单
| 类别 | 用例 |
|---|---|
| 正常 | ComputeLayout 偏移/stride/对齐逐列验证（含 64B 对齐列起始）；Alloc/Release 往返；同型复用 |
| 边界 | 单组件占满 16KB（maxRows=1）；isTag 组件零占列（或零 stride 退化，口径随 §9-3）；有效率恰好 85% 边界 |
| 异常 | 布局超 16KB 失败；AllocChunk OOM 注入 → 上游回滚链路验证；布局不匹配复用拒绝 |
| 并发 | [Game] 结构变更断言；多 Job 并发 Field 只读安全 |
| 合规 | chunk 大小常量 struct_assert；无配置化入口扫描（特化禁令）；Tag=ECS 内存归零校验 |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

| # | 决策点 | 候选 | 跨叶联动 |
|---|---|---|---|
| F4-1 | 有效率告警线 85% 阈值可调性 | 常量冻结 vs EcsConfig 暴露 | **跨叶**：ECS-1 EcsConfig、ECS-10 告警口径 |
| F4-2 | 池增长策略 | 单 chunk 按需 vs 页批量预取 | **跨叶**：ECS-1 Init 预分配口径（F1-1 合并候选）、ECS-10 增长期分配显示 |
| F4-3 | 实体列在布局中的位置 | 固定第 0 契约列（当前）vs 布局外置独立数组 | **跨叶**：ECS-5 行拷贝口径、ECS-6 ChunkView.Entities stride 语义 |
| F4-4 | OOM 失败返回口径 | Result 统一传播（当前）vs 分配器回调重试钩子 | **跨叶**：ECS-7 事务回滚触发链、Core 分配器口径 |
| F4-5 | DEBUG 小 chunk 诊断模式 | 禁止（当前，ECS-R01 无例外）vs DEBUG-only 旁路 | ECS-R01 合规边界；倾向维持禁止以保冻结面纯净 |
