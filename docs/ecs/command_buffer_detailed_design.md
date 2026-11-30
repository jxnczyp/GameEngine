# ECS-7 结构变更命令缓冲与同步点（command_buffer）详细设计

> 文档版本：v1（2026-11-29，module-designer 首次产出）　评审状态：**待 guardian 评审**
> 父详设：docs/ecs_module_detailed_design.md v1.1（映射小节：§2.3 CommandBuffer 全部 + 同步点契约段、§4.2 每帧 S1/S2 与帧末断言行、§4.3 配合行、§5 flush OOM/死实体行、§8 结构变更类测试行）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：docs/ecs/split_L1.md——对应 §3 ECS-7、§4 中层（依赖 ECS-2/ECS-5 + 契约头纪元写侧）、§5 统一禁令 + **本叶特化禁令**
> 行数预算：业务 C++ **≤500**（拆分预估 ~300：入队/占位语义 ~90 + 事务性 Execute/回滚编排 ~120 + 守卫断言/告警计数 ~90）
> 拓扑位置：{ECS-2,3,4} → ECS-5 → ECS-6 → **{ECS-7,8}** → ECS-9 → ECS-10 → ECS-1；依赖 ECS-2（实体创建/销毁）、ECS-5（迁移执行 + undo 上报入口单向接口）+ 契约头 ecs_public_types.h（src/ecs/，维护责任 ECS-1——契约头消费，非依赖 ECS-1 叶）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| D1 | 首次产出 | 待 guardian 评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责
结构变更的**唯一合法通道**（ECS-R04）：CommandBuffer 入队（O(1)）、同步点 S1/S2 事务性 Execute、undo 日志持有与逆序回滚编排（E-ARB-2 当前默认方案）、纪元计数器递增（**写侧唯一**）、同步点守卫（同步点外直接结构变更的 DEBUG 断言）。

### 1.2 冻结面声明
同步点契约 S1/S2（父 §2.3，ECS-R04）**唯一归属本叶**：契约头（维护责任 ECS-1）仅作线程标注；S1/S2 时机、同步点间"结构不可变 + 组件指针有效性成立"、指针失效于下次结构变更 flush（含经本缓冲的间接变更）——语义解释/演进唯一归本叶。

### 1.3 明确不做什么
- 不做迁移执行本体（ECS-5，经单向"带 undo 上报回调的迁移入口"调用）；undo 日志记录的产生归 ECS-5 上报；
- 不发起关卡切换事务（Scene 驱动——本叶只保证"批量入队 + 单次 Execute 原子切换"能力成立）；
- 不承载组件值写路径（THR-R02 v2：值并行写按声明读写集授权，属系统执行上下文——本叶只管**结构**变更）。

### 1.4 依赖与禁令
- **依赖**：ECS-2、ECS-5、契约头（StructureEpoch 写侧唯一 + CommandBuffer 方法集 v1-evolving）；Core；
- **统一禁止清单（全叶）**：banned_edges 七模块（X02）；越层概念（02 §1.4）；std::thread（THR-R06）；直接 malloc/free（MEM-R01）；稳态零堆分配（MEM-R05）；internal 档外泄（API-R02）；
- **本叶特化一（E-ARB-5/THR-R02 v2 内化）**：结构变更仅 [Game] 同步点（守卫断言在本叶）；**禁止改写同步点契约语义**（v1-frozen）；禁止把组件值并行写授权路径纳入本叶 API 面；
- **本叶特化二（越层概念，split §5 重点）**：**"关卡/Level"字样禁入本叶代码与注释**——批量原子切换能力的调用方语义（事务发起、命名）归 Scene，本叶 API/注释一律使用"批量结构变更事务"等中性表述；
- **本叶特化三**：禁止 undo 日志内存脱离 World 池化（父 §3.1：CommandBuffer 与 undo 日志内存归 World，Tag=ECS，稳态零分配）；
- **预留块（不设独立叶子）**：E-ARB-2 若仲裁改为"受影响 archetype 快照"，替换的是本叶内**回滚编排实现**，不改变叶子边界（迁移执行归 ECS-5 的单向接口不变）。

---

## 2. 对外公开 API 契约

> 线程标注 THR-R02 v2：CommandBuffer 全部 [Game]（系统内累积，同步点 flush）。

### 2.1 CommandBuffer（方法集 v1-evolving）
```
type CommandBuffer                       // 内存归 World（Tag=ECS，池化复用）
fn CreateEntity() -> Entity              // O(1) 入队；返回占位 Entity（flush 前不可用，见 §2.3）
fn Add<T>(Entity, T value)               // O(1) 入队
fn Remove<T>(Entity)                     // O(1) 入队
fn Destroy(Entity)                       // O(1) 入队
fn Execute(World&) -> Result<void>       // [Game]；O(累积变更×迁移成本)；单次 flush 事务性
fn SingletonAdd<T>(T value) / SingletonRemove<T>()   // 单例组件挂伪实体的变更入口（注册归 ECS-3）
```

### 2.2 同步点契约（v1-frozen，唯一归属本叶）
每帧两个 flush 时机：**S1 系统更新前、S2 渲染提取前**（04 §2.3）。同步点之间：World 结构不可变、组件指针有效性成立；`Get<T>` 返回指针在下次结构变更 flush 后全部失效（含经 CommandBuffer 的间接变更）。执行编排：App 驱动节拍（归属口径见 §9-4 与 ECS-9 联动）。

### 2.3 守卫与纪元
```
fn GuardedAdd/Remove（World 直接结构变更入口的守卫层）   // 同步点外直接调用 → DEBUG 断言（ECS-R04）
纪元递增：Execute 成功后 StructureEpoch += 1             // 写侧唯一——全模块唯一写者（ECS-6 只读）
占位 Entity：flush 前不可用语义（IsAlive=false 口径，检测机制见 §9-2）
```

### 2.4 ABI 稳定标记
| 接口组 | 档位 |
|---|---|
| 同步点契约 S1/S2、指针失效语义 | v1-frozen |
| CommandBuffer 方法集、占位 Entity 检测机制、undo 编排实现 | v1-evolving |

---

## 3. 数据模型与所有权
- 命令队列：变长命令记录（池化缓冲，Tag=ECS）；undo 日志：ECS-5 上报的 UndoRecord 逆序栈（池化缓冲，稳态零分配）；
- 所有权：命令缓冲与 undo 日志内存归 World（父 §3.1）；UndoRecord.payload 所指池化缓冲的所有权口径见 §9-1（与 ECS-5 联动）；
- 指针/引用约束：命令中 Add<T> 的值按值拷入命令记录（flush 时再拷入 chunk）；命令引用 Entity 句柄（悬垂由代际校验兜底）；undo 缓冲引用仅存活于单次 Execute 事务内。

## 4. 关键时序流程

### 4.1 初始化
缓冲池预分配；向 ECS-5 注入 undo recorder（单向接口装配）；守卫层挂接 World 直接结构变更入口。

### 4.2 每帧更新（父 §4.2）
```
[同步点 S1] Execute（消费上一帧累积结构变更，含物理写回命令）
[RunSystems(PrePhysics)] → Physics 步进（自有线程）→ 写回命令入队
[RunSystems(PostPhysics)] → 玩法系统
[同步点 S2] Execute + 事件派发（Core 总线第二轮投递；S0=跨线程入队消费，两轮并存）
[RunSystems(PreRender)] → 渲染提取
帧末：结构变更统计落 EcsStats（ECS-10 只读消费）；未 flush 残留命令 = DEBUG 断言
```

### 4.3 Execute 事务（[Game]）
逐命令出队 → 死实体命令静默跳过 + Warn 计数（父 §5 行）→ 经 ECS-5 迁移入口执行（undo 记录实时上报入栈）→ 全部成功：释放 undo 栈、递增纪元；中途 OOM：按 undo 日志**逆序撤销已执行命令** → 返回 OutOfMemory，World 保持 S1 前一致状态（父 §5 行）。

### 4.4 批量结构变更事务能力
批量入队 + 单次 Execute = 原子切换（父 §4.3 配合行；调用方语义不在本叶——见 1.4 特化二）。

### 4.5 销毁
清空缓冲（未执行结构变更记 Warn）→ 池归还 → Tag=ECS 归零校验。

## 5. 异常与失败路径
| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| flush 中途 OOM | undo 日志逆序回滚 → OutOfMemory，World 保持 S1 前一致（父 §5） | 下一帧重试；连续失败 → Fatal 日志 |
| 命令引用已死实体 | 入队时 DEBUG 校验；flush 时静默跳过 + Warn 计数（父 §5） | 不中断事务 |
| 同步点外直接 Add/Remove | DEBUG 断言（守卫层，ECS-R04） | RELEASE 依赖调用纪律 + ECS-5 第二道断言 |
| 帧末残留未 flush 命令 | DEBUG 断言（父 §4.2） | — |
| 占位 Entity 的 flush 前访问 | 不可用语义（IsAlive=false）；检测机制选型 §9-2 | 不崩溃（ECS-R03） |

## 6. 性能预算
| 项 | 预算 | 复杂度 |
|---|---|---|
| 入队（各方法） | O(1)，<100ns 级（池化追加） | O(1) |
| 同步点 flush | O(累积变更×迁移成本)；**M2 验收：≤1000 次结构变更 @10 万实体，flush <2ms**（批量同型迁移按批摊还，与单次 <2µs 换算自洽，父 §6） | — |
| 纪元递增 | O(1) | — |
| 缓冲内存 | 归 World 池化，稳态零堆分配 | MEM-R05 |

**热点**：Execute 的迁移编排（委托 ECS-5）；undo 栈回滚（仅 OOM 路径，冷路径）。**风险点**：单帧结构变更软目标 ≤1000 次（超限→检查迁移抖动，07 R2；监控面 ECS-10）。

**压测指标**（父 §6）：≤1000 次结构变更 @10 万实体 flush <2ms 进回归基准；OOM 注入回滚正确性。

## 7. 序列化/持久化规则
不落盘。CommandBuffer 无持久化语义；undo 日志为运行期事务机制，不跨帧/不跨存档。Scene 层批量重建走正常命令通道，无独立序列化面。

## 8. 单元测试清单
| 类别 | 用例 |
|---|---|
| 正常 | 入队→Execute 全链成功；占位 Entity flush 后可用；纪元单调递增验证（配合 ECS-6 过期检测） |
| 结构变更 | 同步点外直接 Add/Remove 的 DEBUG 断言捕获（父 §8 行）；S1/S2 两时机 flush 顺序正确性 |
| 事务 | flush 中 OOM 注入 → undo 逆序回滚 → World 逐列全量比对一致（配合 ECS-5 记录上报）；连续 OOM → Fatal 日志触发 |
| 异常 | 命令引用已死实体跳过 + Warn 计数；帧末残留 DEBUG 断言；批量事务中途失败原子性 |
| 边界 | 1000 次结构变更 flush <2ms（回归基准）；空 Execute 零成本；缓冲池复用无增长 |
| 合规 | **"关卡/Level"字样代码与注释扫描（本叶特化禁令，02 §1.4）**；纪元写侧唯一扫描（全模块仅本叶写）；undo 日志池化扫描（MEM-R05）；无 banned_edges 符号 |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

| # | 决策点 | 候选 | 跨叶联动 |
|---|---|---|---|
| F7-1 | **E-ARB-2 回滚机制选型**（guardian 工单②） | undo 日志（**当前默认表述**）vs 受影响 archetype 快照 vs 整 World 快照（仅限低频批量事务）；选型变更只替换本叶回滚编排实现，叶边界不变 | **跨叶（强联动）**：ECS-5 undo 记录粒度/缓冲所有权（F5-2/F5-3）——建议合并单工单 |
| F7-2 | 占位 Entity flush 前检测机制 | IsAlive=false 口径（当前）vs 专用 pending 代际标记 | **跨叶**：ECS-2 代际语义、上层调用方容错 |
| F7-3 | 命令缓冲容量上限 | 无上限池化（当前）vs 软上限告警 | **跨叶**：ECS-10 监控口径、OOM 回滚触发频率 |
| F7-4 | S1/S2 之外的显式手动 flush | v1 禁止（当前）vs DEBUG-only 诊断钩子 | **跨叶**：ECS-9 阶段编排、App 驱动契约（同步点契约 v1-frozen，变更代价高——倾向维持禁止） |
| F7-5 | 纪元递增时机 | Execute 全量成功后（当前）vs 每命令递增 | **跨叶（强联动）**：ECS-6 读侧有效性语义（v1-frozen 窗口定义）、ECS-1 StructureEpoch 位宽（F1-4）——建议合并单工单 |
