# Renderer 叶子详细设计：culling（可见性剔除）

> 文档版本：v1（2026-11-29）　评审状态：**待 guardian 评审**
> 父详设：`docs/renderer_module_detailed_design.md` v1.1 —— 映射小节：§3.2（全部）、§5（剔除 Job 超时行）、§6（剔除预算）、§8（剔除测试点）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：`docs/renderer/split_L1.md` —— 对应条目：REND-4（§2 第一层）；拓扑位置与特化禁令见其 §4/§5
> 模块级契约头：`renderer_common_types.h`（非叶子；实例 SOA 块类型消费）
> 行数预算：**≤500 行**（拆分预估业务 C++ ≈180：分块/Job 编排 ≈80 + SOA 测试回写 ≈60 + 降级/统计 ≈40）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **待评审** | 精细设计初版，待 guardian 校验；特别校验项：RD-ARB-4（遮挡剔除**仅预留接口位**，不实现）、Job Wait 有界超时（THR-R08） |

---

## 1. 模块定位与边界

### 1.1 单一职责
视锥剔除（必须）：实例 SOA 分块 → Core JobSystem 并行提交（Parallel 队列）→ 批量 SOA Frustum 测试（Math §6 联动预算）→ 结果位集写回 arena；剔除统计（visible/culled）；Job 超时降级串行路径；**遮挡剔除仅预留接口位（M8+，RD-ARB-4 未决不实现）**。

### 1.2 明确不做什么（边界裁剪）
- **遮挡剔除禁止任何实现体**（RD-ARB-4：GPU Hi-Z vs 软件光栅未决——仅类型声明+桩位，split_L1 §5 特化禁令）；
- 不做实例收集/排序（extract 叶——本叶为纯数据变换：实例集 → 可见性位集）；
- 不做视锥派生（camera 参数 + Math，extract 侧派生后传入）；
- 不消费 RenderView/不做帧图。

### 1.3 依赖上下
- **允许依赖**：模块内 common_types（实例 SOA 块）；外部 Math（批量 Frustum 测试）、Core（JobSystem）、Profiler；
- **禁止依赖**：split_L1 §5 统一禁令全集；**特化**：std::thread/pthread 零符号（THR-R06——并行只经 Core JobSystem）；RAHI 零依赖（纯 CPU 面）。

---

## 2. 对外公开 API 契约

> 线程标注（THR-R01 继承）：**[Game]**（调用方 extract 线程归属随迁——RD-ARB-6 方案 A；方案 B 翻案时本叶标注随调用方联动修订）。
> ABI 档位：全部 **internal**（extract 为唯一调用方，模块内面）；位集布局 internal。

```
fn CullInstances(input: CullInput{实例 SOA 块, frustum, 位集 arena 区段}) -> CullResult
    // [Game]；并行路径：分块 → JobSystem Parallel 提交 → 同步等待（有界超时）
fn CullInstancesSerial(input) -> CullResult      // [Game]；降级路径（Job 超时/JobSystem 不可用）
type CullResult { visibleBitset; stats: { visibleCount; culledCount } }   // visible+culled=total
—— 预留接口位（RD-ARB-4，无实现体）——
type OcclusionStageSlot                          // 仅类型声明 + 桩位；M8+ 技术选型后落位（§9 RD-L-14）
```

**错误码归因**：无自有错误码；超时降级为内部策略（非错误），计数经 stats 打点面观测。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- 可见性位集：驻调用方传入 arena 区段（extract 的 DoubleBufferArena）——本叶零内存所有权；
- 分块策略（块尺寸/数量 = Worker 数自适应）internal，无跨帧状态；
- **禁止持有**：ECS 指针；跨帧位集缓存；Job 句柄跨帧存续（同步等待有界内收敛）。

---

## 4. 关键时序流程

- **初始化**：无自有 Init（Worker 数经 RendererConfig 派生，lifecycle 透传）；
- **每帧（[Game]，extract 调用）**：SOA 分块 → 每块 Job 提交（Parallel 队列）→ 批量 SOA Frustum（Math §6）→ 各块写回**隔离 arena 区段**（无锁并发写）→ 同步等待（有界超时）→ 汇总统计；
- **异步**：全部并行经 Core JobSystem；超时 → Wait 超时 → **降级为主线程串行剔除本帧**（已完成块结果保留，仅未完成块串行重测——降级粒度见 §9 注）；
- **销毁**：无自有资源；关停时 Job 取消/等待由 lifecycle 编排（本叶配合撤销语义）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Job Wait 超时（有界，THR-R08） | 未完成块转主线程串行（父详设 §5：整帧串行降级——当前基线取整帧串行，块粒度优化为候选见 §9） | 帧时间保底（Math 批量测试足够快，罕见路径） |
| JobSystem 不可用（关停期） | 直接串行路径 | 不失败 |
| 输入 0 实例 | 空位集返回 | O(1) |
| frustum 参数退化（非法矩阵） | 防御校验 → 全可见保守 + 告警计数 | 不剔除错误优于误剔除 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算/指标 | 依据 |
|---|---|---|
| SOA Frustum 测试 | **<50µs @500 物体；并行化后 <15µs** | Math §6 联动预算；父详设 §6 |
| 复杂度 | O(n)（n=实例数）；分块开销 O(块数) | — |
| 热点 | 批量 Frustum 内循环（SIMD 面，Math 侧）、位集写回 | — |
| 压测 | 500 实体剔除进回归基准；visible+culled=total 长跑恒等 | 父详设 §6 |

**Profiler 打点注记（S-6-ARB-2 同口径收口，2026-11-28）**：剔除耗时（计入 extractMs 内）打点经模块级 →Profiler 显式边（DAG 已登记合法边）就近打点，stats 叶仅聚合自身——低侵入一致性建议，不强制单方落定（guardian 意见 2）。

---

## 7. 序列化/持久化规则

无自有持久化（注明项）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Frustum 一致性（**vs Math golden**）；位集过滤与 extract 排序链路端到端；分块边界对齐 |
| 边界 | 0 实例；全部可见/全部不可见；块数 > Worker 数；块尺寸=1 |
| 异常 | Job 超时 → 串行降级（结果与并行路径等价断言）；非法 frustum 保守回退；JobSystem 不可用路径 |
| 并发 | 多块并行写回隔离区段（无交叠断言）；Wait 有界超时恒成立（不挂死）；visible+culled=total（并行汇总正确性） |

---

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

| # | 决策点 | 跨叶联动 | 说明 |
|---|---|---|---|
| RD-L-14 | 遮挡剔除接口形态与选型（GPU Hi-Z vs 软件光栅——RD-ARB-4 主决策的前置形态问题）：OcclusionStageSlot 的回调注入 vs 独立阶段位 | **联动 RD-ARB-4 / extract**（调用序插入点）/ fg_compile（若 GPU Hi-Z 需深度目标联动） | M8+ 预研项；当前仅预留接口位，不实现。**已放行（倾向=仅预留接口位）**——Hi-Z/软光栅形态选型随 RD-ARB-4 M8+ 预研定（推荐结论留档，可人工改判） |
| RD-L-15 | Job 超时降级粒度：整帧串行（当前基线，父详设 §5 口径）vs 未完成块粒度续测 | **联动 extract**（调用方等待语义） | 块粒度收益小（罕见路径），基线维持整帧串行。**已放行（倾向=整帧串行，父详设 §5 口径）**（推荐结论留档，可人工改判） |
