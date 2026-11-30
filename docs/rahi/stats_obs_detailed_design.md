# RAHI-7 统计与观测（stats_obs）叶子详细设计

> 文档版本：v1.1（2026-11-28 批次 2 叶子评审回填：Tag=RAHI 显式注记）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§2.7、§2.8（GpuStats v1-evolving）、§6（显存口径行）、§8（GpuStats 收敛/对账）、DAG v1.3 RAHI→Profiler 显式边
> 拆分依据：[split_L1.md](split_L1.md) §3 RAHI-7　层内边集（权威）：{RAHI-7→RAHI-2, RAHI-7→RAHI-3, RAHI-7→RAHI-5}
> 行数预算：业务 C++ 预估 ~150 / 红线 500（超限裁剪预案：聚合口径表数据化收拢，见 §1.4）
> 契约头：公共 ABI 唯一定义点 `src/rahi/rahi_abi.h`（v1-frozen 主体 + 绑定类组 v1-evolving 挂 R-ARB-3）；后端接缝 `src/rahi/rahi_backend.h`。本叶不重复定义任何公共 ABI 类型。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（→Profiler 唯一出口边核验 / 对账口径） |
| 回填 | 注记 | 批次 2 叶子评审（2026-11-28）：补 MemTag=RAHI 显式注记（R-ARB-6 口径：叶内自有内存记 Tag=RAHI，见 §3） |

权衡工单候选：TW-STS-1 对账误差 <5% 的测量窗口与归因口径（跨叶联动 VK-2/VK-3 供给数据，见 §9 STS-2）。

## 1. 模块定位与边界

### 1.1 单一职责
GpuStats 聚合与查询（QueryGpuStats）、CmdTimestamp 汇总（lastFrameGpuMs）、显存占用分列上报、**模块级 RAHI→Profiler 显式边的唯一出口**（v1.3 DAG；其余全部叶子与后端子叶禁触 Profiler——V-1）。

### 1.2 做 / 不做
- **做**：vramUsedBytes 按 memoryClass 分列（数据源 RAHI-2 Occupancy_Snapshot）；liveHandles；uploadQueueDepth（数据源 RAHI-5）；lastFrameGpuMs（timestamp 结果经 RAHI-3 供给面读取后汇总）；QueryGpuStats `[Any]` 面；GpuStats 与真实后端内存对账口径（§8 合规项数据侧）；Profiler 上报（低侵入，v1-evolving 档位）。
- **不做**：GPU 内存预算决策（MEM-R07 账本归 Asset）；性能面板 UI（PERF/Editor 职责）；任何业务判断；timestamp 采集（RAHI-4/VK-3，本叶仅消费 RAHI-3 供给的结果）。

### 1.3 允许依赖 / 禁止依赖
- **允许**：RAHI-2（句柄/显存数据拉取）；RAHI-3（timestamp 结果 + 置备标记）；RAHI-5（队列深度）；模块级 **Profiler**（显式边，v1.3，本叶专属）；Core。
- **禁止**：RAHI-1/4/6（timestamp 采集点在 RAHI-4，但结果读取统一走 RAHI-3 供给面，避免扇入 RAHI-4 运行态路径）；Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；`vk*`/`Vk*` 符号（DEP-R04）；除 Profiler 外的任何新增模块边；**统计路径稳态堆分配**（X11/MEM-R05）。

### 1.4 裁剪预案
预估 >470 行（当前 ~150，余量大）：聚合口径表数据化；叶内收拢，禁止叶间挪职责。

## 2. 对外公开 API 契约

> 线程标注：QueryGpuStats `[Any]`；Profiler 上报随 FrameEnd 置备节拍（[Render] 侧节拍、上报实现无锁）。
> ABI 档位：GpuStats 字段 **v1-evolving**（父 §2.8）；QueryGpuStats 签名 v1-frozen。

```
// —— rahi_abi.h 唯一定义点摘录（父详设 §2.7）——
type GpuStats { u64 vramUsedBytes(按 memoryClass 分列); u32 liveHandles;
                f64 lastFrameGpuMs(按 CmdTimestamp 汇总); u32 uploadQueueDepth }
fn QueryGpuStats(RhiDevice*) -> GpuStats            // [Any]；MEM-R07/PERF 面板数据源
// —— 本叶 internal 拉取面（数据置备=拉取口径，非推送）——
fn Occupancy_Snapshot() -> VramPerClass             // ← RAHI-2
fn Timestamp_Frame_Get() -> f64                     // ← RAHI-3 供给面（VK-3 原始值经接缝上游）
fn GpuStats_Dirty() -> bool                         // ← RAHI-3 置备标记（FSY-2 顺序契约）
fn QueueDepth_Get() -> u32                          // ← RAHI-5
// —— Profiler 上报面（v1-evolving；模块级显式边唯一出口）——
fn Profiler_Report(snapshot: GpuStats)              // 触发方式=§9 STS-1（不预设）
```

- 返回/错误：QueryGpuStats 无失败路径（数据源缺失返回保守 0 值 + DEBUG 告警）。
- 线程约束：聚合缓存单写（[Render] 置备节拍）多读（[Any]）；快照原子性=§9 RES-4（RAHI-2）上游口径继承。

## 3. 数据模型与所有权、生命周期、指针/引用约束

**MemTag 口径（R-ARB-6 显式注记，2026-11-28）**：本叶自有内存——聚合双缓冲、timestamp 分桶表等——一律记 `Tag=RAHI`（走 Core 分配原语，MEM-R01；UE 按子系统独立内存标签口径同构）。统计路径稳态 0 堆分配禁令不变（分配仅发生在 Init 期预分配）。

| 实体 | 说明 | 约束 |
|---|---|---|
| GpuStats 聚合缓存 | 最新一帧聚合快照（双缓冲交换） | 稳态 0 堆分配（预分配双缓冲，MEM-R05/X11）；自有内存 Tag=RAHI（R-ARB-6） |
| timestamp 累计器 | 按 CmdTimestamp name 分桶求和 → lastFrameGpuMs | 分桶预分配；name 桶上限溢出合并为 OTHER；自有内存 Tag=RAHI（R-ARB-6） |
| 对账基线 | GpuStats vs 后端真实分列（VK-2 经接缝供给） | 误差 <5% 目标，窗口口径=§9 STS-2 |

- **所有权**：全部统计状态归本叶；数据源侧仅持快照值，**禁止持有 RAHI-2/3/5 内部指针**。
- **禁止持有**：后端原生对象指针；Profiler 回调上下文驻留数据。

## 4. 关键时序流程

### 4.1 初始化
RAHI-1 钩子内：聚合双缓冲构造 → 分桶表预分配 → Profiler 上报通道登记（v1-evolving）。

### 4.2 每帧（置备-拉取-上报）
```
FrameEnd（RAHI-3）：GpuStats_Dirty 置备（FSY-2：排空之后）
→ [Render 侧聚合点] 读 Dirty → 拉取 Occupancy/Timestamp/QueueDepth → 聚合写双缓冲
→ Profiler_Report（触发方式 STS-1；低侵入）
QueryGpuStats（[Any]，任意时刻）：读双缓冲最新快照（无锁）
```

### 4.3 异步
无独立异步流（Profiler 上报同步低开销；不做后台线程聚合——稳态分配禁令约束）。

### 4.4 销毁
钩子 teardown：上报通道注销 → 双缓冲释放（无泄漏验证）。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 数据源失效（句柄表不可达等结构性异常） | 保守 0 值 + DEBUG 告警（不阻塞查询） | 不上抛错误码 |
| 对账超差（>5%） | 告警（M3 验收联动） | 归因口径=§9 STS-2 |
| timestamp 能力缺失 | lastFrameGpuMs=0（RAHI-4 no-op 上游一致） | 保守路径 |
| 分桶溢出 | 合并 OTHER 桶 + 告警 | 不丢弃统计 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| QueryGpuStats | O(1) 无锁快照读 | [Any] 面 |
| 每帧聚合 | O(分桶数)，微秒级；**稳态 0 堆分配** | MEM-R05/X11、split_L1 禁令 |
| Profiler 上报 | 低侵入（单快照写） | v1.3 显式边 |

热点：双缓冲交换、timestamp 分桶求和。压测：30 分钟长跑 GpuStats 收敛（零显存泄漏口径）；对账误差 <5% 回归。

## 7. 序列化/持久化规则
无持久化；GpuStats 快照可写诊断日志（internal，无兼容承诺）；崩溃报告 GPU 统计段数据源（父 §7）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 三数据源聚合正确；分桶求和与 lastFrameGpuMs 一致；双缓冲读写隔离 |
| 边界 | 分桶恰好满载/溢出合并；Dirty 未置备时 Query 返回上一帧快照；timestamp 能力缺失退化 |
| 异常 | 数据源失效保守 0 值；对账超差告警注入；上报通道注销后零外调 |
| 并发 | [Any] Query 与 [Render] 聚合并发无竞态；双缓冲无撕裂 |
| 合规 | **Profiler 边唯一出口核验**（RAHI 其余 6 叶 + 2 后端叶 Profiler 符号零引用——V-1 全局扫描）；vk 符号零扫描；稳态 0 分配打点（MEM-R05）；叶内自有内存 Tag=RAHI 守恒（R-ARB-6 口径，memory 叶 MemQueryStats 联测） |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| STS-1 | Profiler 上报触发方式：A=FrameEnd 聚合点内联上报（每帧）vs B=节流周期（如 100ms）vs C=事件通知由 Profiler 拉取 | 跨叶联动：RAHI-3 置备节拍；Profiler 侧契约（模块外） | 不预设结论；影响上报开销与面板时效 |
| STS-2 | 对账误差 <5% 的测量窗口与归因口径（瞬时 vs 滚动平均；帧内分配归属） | 跨叶联动：VK-2 显存分列（VKR-2 采样口径）、VK-3 timestamp 原始值 | TW-STS-1 权衡工单 |
| STS-3 | GpuStats v1-evolving 字段演进与消费方兼容（Editor/PERF 面板） | 模块外联动：Editor/PERF | 冻结时机登记待定 |
