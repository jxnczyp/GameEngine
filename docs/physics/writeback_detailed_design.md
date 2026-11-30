# writeback 叶子详细设计（Physics L2-3b：命令通道与插值快照）

> 文档版本：v1（2026-11-28）　评审状态：**待 guardian 评审**
> 父详设：`docs/physics_module_detailed_design.md` v1.2 ——章节映射 §2.2（Step 产出）、§3（写回命令/输入命令队列/插值状态三段）、§4.2（写回应用段）、§8（THR-R07/ECS-R04 时序验证锚点）；**工单①（写回消费点）与 P-ARB-5（插值归属）收敛于本叶边界**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：`docs/physics/split_L1.md` ——L2-3b（§3）、§4 依赖子图（writeback 被 stepper 生产端与 facade 消费端两侧使用、自身无上行依赖）、§5 统一禁令 + writeback 特化禁令
> 上位引用：03 宪法（**THR-R03 通道①②所有权唯一** / THR-R01 / THR-R07 / ECS-R04 / DEP-R06 加严）· 04 运行时模型 §2.2/§2.3 · Scene TransformPayload 契约 · ECS §4.2
> 公共类型引用：ECS（CommandBuffer/组件值更新）、Math（Vec3/Quat）、Core（MPSC 原语）、contracts（WritebackCommand/InputCommand/错误码 0x0007_0004）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 首版 | — | 未评审；待 guardian 校验（双面 API 线程标注压实、工单①/P-ARB-5 无预设立场、通道所有权唯一性） |

## 1. 模块定位与边界

### 1.1 单一职责
纯数据通道设施：①**写回命令缓冲**（Physics→Game MPSC，仅覆盖平移/旋转、保留层级 scale——Scene TransformPayload 契约）；②**Game→Physics 输入命令队列**（MPSC 1024 有界，满载 TryPush 失败返回错误不静默丢弃）；③**S1 写回应用助手**（经 ECS CommandBuffer 组件值更新，非结构变更）；④**插值状态快照**（上一物理步变换）。

### 1.2 明确不做什么（边界裁剪）
- **禁止触碰 Jolt**（特化禁令——§1.3 显式禁令见下）；不做事件（events）、不做步进（stepper）、不做体操作（body_sync）；
- 写回仅覆盖平移/旋转，**禁止改写 scale**（特化禁令，Scene TransformPayload 契约）；
- 不做结构变更（仅组件值更新——ECS CommandBuffer 值语义）；
- 不预设立场：工单①（消费点 S1 vs S2）与 P-ARB-5（插值归属）按详设现状口径（方案 A：S1 消费）表述，候选并列见 §9。

### 1.3 依赖上下（对照拆分子图）
- **外部依赖**：ECS（CommandBuffer/组件值更新）、Math、Core（MPSC 原语，THR-R03）；**模块内依赖**：contracts；
- **显式禁令（DEP-R06 模块内加严）**：本叶**对 Jolt 零感知**——禁止 include 任何 Jolt 头、禁止出现任何 `JPH::` 符号（五零感知叶之一：contracts/writeback/events/stats/facade）；
- 其余禁令：输入命令队列满载禁止静默丢弃；禁 Asset/Profiler；禁 Renderer/RAHI/Scene/Editor/App（banned_edges）。

## 2. 对外 API 契约

> 线程标注（THR-R01 逐 API 压实，guardian 意见5）——**本叶为双线程面叶子，写侧与消费侧分开列示**：
>
> **[Physics] 写入面**（stepper 生产端调用）：
```
fn TryPushWriteback(cmds: span<WritebackCommand>) -> Result<void>   // [Physics]；步末批量推送；
                                                                    //  有界 MPSC——满载 Result 错误上浮（不静默）
fn TryPushInput(cmd: InputCommand) -> Result<void>                  // [Game]；玩法侧投递（PrePhysics 系统）；
                                                                    //  容量 1024 有界；满载 → 0x0007_0004
                                                                    //  ChannelFull 上浮调用方感知（P1-2 口径）
```
>
> **[Game·S1] 消费面**（facade 编排序内调用）：
```
fn DrainWriteback() -> span<WritebackCommand>       // [Game·S1]；排空写回命令（当帧有效）
fn ApplyWritebackToECS(cmds) -> ApplySummary        // [Game·S1]；经 ECS CommandBuffer 组件值更新
                                                    //  （TransformPayload position/rotation）——非结构变更；
                                                    //  仅覆盖平移/旋转，scale 不触碰（契约在实现端断言）
type ApplySummary { applied: u32; skippedDangling: u32 }
fn CaptureInterpSnapshot() -> void                  // [Game·S1]（现状口径，P-ARB-5 未裁——若裁决归
                                                    //  Renderer 提取期，此 API 移交外部调用时点，签名不变）
fn LastInterpState() -> (上一物理步 position/rotation 快照)   // [Any 只读]；插值因子使用方
                                                    //  （App/Renderer 侧）提取——归属挂 P-ARB-5 不预设
```

- ABI 档位：WritebackCommand/InputCommand 结构 v1-frozen（contracts）；通道容量/快照格式 internal；
- 线程约束：**三条 THR-R03 通道中本叶拥有两条**（写回 MPSC、输入 MPSC）——所有权唯一归本叶，stepper/facade 仅为端点使用者；第三条（事件 MPSC）归 events 叶；MPSC 有界保证物理线程/Game 线程双向均不阻塞（写满上浮错误而非阻塞）；快照数据为单写（S1）多读（渲染提取）原子口径（撕裂防护 THR-R03）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **写回 MPSC**：有界（容量参数未冻结——见 §9-WR3），元素 = WritebackCommand 值（POD ≤64B）；所有权归本叶；
- **输入 MPSC**：有界 1024，元素 = InputCommand 值；消费时机 = 步进循环起点（stepper，父详设 §3 口径）；所有权归本叶；
- **插值快照**：上一物理步变换（双态：previous/current），供渲染插值对齐（04 §2.2）；插值因子由 App/Renderer 侧计算使用；
- **生命周期**：通道随 Init 创建、关停排空后销毁（facade THR-R09 序）；命令值消费即失效；
- **指针/引用约束**：禁止缓存 ECS 组件指针跨同步点（Apply 期间临时访问，S1 窗口内）；span 不出当帧；值类型跨线程（无引用逃逸）。

## 4. 关键时序流程

```
初始化：facade::Init → 两通道创建 + 快照置零
更新（每帧，父详设 §4.2 现状口径——消费点归属挂工单①，不预设）：
  [Game·S1] …事件消费段之后 → DrainWriteback → ApplyWritebackToECS
    → 经 ECS CommandBuffer 提交组件值更新（父详设 §3：对齐 ECS §4.2 口径——写回命令随上一帧
      累积在 S1 经 CommandBuffer 提交；方案 B（PostPhysics 后 S2 前应用）为工单①候选，未裁）
  [Game·PrePhysics RunSystems] → 玩法输入 → TryPushInput（满载错误上浮，调用方感知）
  [Physics·stepper 步末] → TryPushWriteback（批量）
  [Game·S1] → CaptureInterpSnapshot（上一物理步快照；归属挂 P-ARB-5）
异步：双端异步协作——[Physics] 生产与 [Game·S1] 消费经 MPSC 解耦；满载路径两端均有界不阻塞
销毁：facade THR-R09 → stepper join 后 → 通道排空（残余命令 Warn 计数）→ 销毁
```

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 输入队列满载（[Game] 推送侧） | TryPushInput 失败 → ChannelFull 上浮——**调用方感知，不静默丢弃**（P1-2 口径） | 玩法侧重试/降级由调用方决策；队列有界、物理线程不阻塞 |
| 写回队列满载（[Physics] 推送侧） | TryPushWriteback 失败 → 计数 + Warn（写回丢帧语义——延迟一帧自愈） | 有界不阻塞物理线程；连续满载 → 诊断告警 |
| 悬垂 Entity 写回命令 | ApplyWritebackToECS 跳过 + skippedDangling 计数 | registry 代际口径联动 |
| 降级模式 | 通道保持运转（命令仍可积压/清空）——无步进产出即空转 | 无需特殊处理 |
| 关停残余命令 | 排空 + Warn 计数 | THR-R09 序（facade 驱动） |

## 6. 性能预算、复杂度、热点、压测指标

- S1 物理段 <0.5ms @1000 体预算内的写回应用份额（PERF-R02）；命令 push/drain 均摊 O(1)；快照读 O(1)；
- 热点：DrainWriteback + ApplyWritebackToECS（每帧 × 活动体）、TryPushWriteback（每步 × 活动体）——要求零堆分配（通道预分配环形缓冲）；
- 压测：写回→同步点→插值时序测试（THR-R07/ECS-R04 验证锚点，父详设 §8/§6）进 M5 回归；1000 体满速率推拉吞吐验证（无阻塞、无失序）。

## 7. 序列化/持久化规则

不适用——命令与快照为纯运行时数据；变换最终以 ECS 组件值存续（经 ECS 自身序列化面），本叶无自有持久化。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 写回 push→drain→apply 全链路值一致；输入命令五类 push→消费序一致；scale 不变性验证（apply 后层级 scale 保留） |
| 边界 | 输入队列 1024 边界（第 1025 条 → ChannelFull）；写回队列边界；空 drain；双态快照轮转正确性 |
| 异常 | 满载错误上浮（不静默）验证；悬垂 Entity 跳过计数；关停排空残余计数 |
| 并发 | **[Physics] 生产与 [Game·S1] 消费并发**（MPSC 正确性/无失序）；快照单写多读无撕裂（并发读验证）；S1 写段与物理线程活跃窗口 happens-before（联动 registry R-2）；**THR-R07/ECS-R04 时序验证锚点用例**（写回→S1→插值序） |
| 合规 | **`JPH::` 零感知扫描**（本叶为最高敏感叶之一）；scale 字段缺失扫描（WritebackCommand 无 scale + apply 路径断言）；结构变更扫描（apply 仅值更新） |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **放行标注（批次 2 叶子评审 · LEAF-BATCH2-RELEASE，2026-11-28，对标放行·推荐结论留档可人工改判）**：WR-2~WR-5 已放行——倾向=①当前口径（Renderer 提取期插值 / 容量参数随满载语义定值冻结 / 逐条 CommandBuffer 提交 / [Any 只读]）；WR-1（工单①）为**暂缓类放行**注记（LEAF-BATCH2-RELEASE ⑲，与 stepper T-1 同源）：UE 方案 B 同帧应用记录在案，M5 前 ARB-D09 裁决前维持方案 A，不预设。

| # | 决策点 | 候选方案 | 联动标注 |
|---|---|---|---|
| WR-1 | **工单①主项：写回消费点** | ①方案 A：对齐 ECS §4.2（S1 消费，延迟一帧，零契约改动——现状口径）②方案 B：PostPhysics 后 S2 前应用（同帧插值，需修订 ECS §4.2 + 04 §2.3）——**不预设立场**，影响 Physics/ECS/Renderer/Scene | **跨叶+跨模块联动**（stepper T-1/facade 编排序/ECS/Renderer） |
| WR-2 | **P-ARB-5 主项：插值归属** | ①Renderer 提取期插值（当前口径）②Physics 侧输出双态 | 依赖 WR-1 落定；联动 RD-ARB-6/Renderer（**跨模块联动**） |
| WR-3 | 写回 MPSC 容量参数 | ①与事件队列对齐（4096）②活动体数动态上界 ③固定较小值+满载丢帧自愈（当前满载语义已定，容量未冻结） | 新增参数冻结项；stepper T-5 节流联动（**跨叶联动**） |
| WR-4 | Apply 批量提交粒度 | ①逐条 CommandBuffer 提交（当前口径）②攒批单次提交 | 联动 ECS CommandBuffer 批量语义（**跨模块联动**） |
| WR-5 | LastInterpState 读取线程面 | ①[Any 只读]（当前口径）②限 [Game] | 随 WR-2 归属裁决联动（**跨叶联动**） |
