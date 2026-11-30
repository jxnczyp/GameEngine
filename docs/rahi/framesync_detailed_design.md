# RAHI-3 帧槽与同步（framesync）叶子详细设计

> 文档版本：v1.0　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§2.5、§3.1（帧槽环）、§4.2（FrameBegin/End 段）、§4.4、§5（设备丢失行）、§6（FrameBegin 等待预算）、§8
> 拆分依据：[split_L1.md](split_L1.md) §3 RAHI-3　层内边集（权威）：{RAHI-3→RAHI-1, RAHI-3→RAHI-2}
> 行数预算：业务 C++ 预估 ~250 / 红线 500（超限裁剪预案：FrameBegin/End 状态机合并收拢，见 §1.4）
> 契约头：公共 ABI 唯一定义点 `src/rahi/rahi_abi.h`（v1-frozen 主体 + 绑定类组 v1-evolving 挂 R-ARB-3）；后端接缝 `src/rahi/rahi_backend.h`。本叶不重复定义任何公共 ABI 类型。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（GPU-R01 唯一等待点语义 / FrameEnd 内部顺序契约） |

权衡工单候选：TW-FSY-1 DeviceLost 后 frameSlot 状态重建策略（全量重置 vs 逐槽恢复，见 §9 FSY-4）。

## 1. 模块定位与边界

### 1.1 单一职责
帧槽环（maxInFlightFrames）、FrameBegin/End/FlushIdle 语义、fence/semaphore 池管理、**GPU-R01 唯一合法 CPU 等待点**、帧尾安全队列排空触发（调用 RAHI-2 排空接口）。

### 1.2 做 / 不做
- **做**：frameSlot ∈ [0, maxInFlightFrames) 越界**断言**（禁静默容忍）；FrameBegin 等待并回收该 slot fence（正常 <1ms；>4ms×3 帧 GPU 背压告警）；FrameEnd 排空触发（SafeQueue_Drain→RAHI-2）+ GpuStats 数据置备（更新脏标记，RAHI-7 拉取口径）；FlushIdle 关停全量等待（白名单路径）；Submit 所需 semaphore 对供给；Shared 队列退化下跨族 semaphore no-op 化（§5.4，上层无感知）；THR-R09 关停段排空配合。
- **不做**：命令池管理（RAHI-4）；安全队列数据（RAHI-2）；Present（RAHI-4）；资源销毁释放执行（RAHI-2）；统计聚合（RAHI-7）。

### 1.3 允许依赖 / 禁止依赖
- **允许**：RAHI-1（队列族信息、maxInFlightFrames）；RAHI-2（FrameEnd 排空调用）；模块级 Core（等待原语、告警）；Math；后端经接缝。
- **禁止**：Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；RAHI-4/5/6/7（本叶仅被 RAHI-4/7 单向消费，**CPU 等待点语义不外泄**）；`vk*`/`Vk*` 符号（DEP-R04）；frameSlot 越界静默容忍；Profiler 一切符号。

### 1.4 裁剪预案
预估 >470 行：FrameBegin/End/FlushIdle 三态机与 semaphore 池管理合并收拢；叶内收拢，禁止叶间挪职责。

## 2. 对外公开 API 契约

> 线程标注：FrameBegin/FrameEnd `[Render]`；FlushIdle `[Game]`（关停白名单）。
> ABI 档位：三签名 v1-frozen（rahi_abi.h 唯一定义）；FrameBeginResult 字段 v1-evolving。

```
// —— rahi_abi.h 唯一定义点摘录（父详设 §2.5，本叶承接实现）——
fn FrameBegin(RhiDevice*, frameSlot) -> FrameBeginResult   // [Render]；等待并回收该 slot fence
                                                           //（GPU-R01 唯一合法 CPU 等待点：
                                                           //  CPU 在此最多等 2 帧前 GPU 完成）
fn FrameEnd(RhiDevice*)                                    // [Render]；排空安全队列已信号项
                                                           //（触发 RAHI-2 Drain）+ GpuStats 置备
fn FlushIdle() -> ErrorCode                                // [Game]；关停全量等待（白名单）
// —— 本叶 internal 消费面 ——
fn AcquireSemaphorePair(frameSlot, QueueType) -> SemPair   // RAHI-4 Submit 消费
fn Fence_Get(frameSlot) -> FenceRef                        // RAHI-4 Submit fence 绑定校验消费
fn Semaphore_NoOpBridge() -> bool                          // Shared 退化下跨族 sem no-op 化标记
fn GpuStats_Dirty() -> bool                                // 置备标记（RAHI-7 拉取触发条件）
```

- 返回/错误：FrameBeginResult{gpuBackpressureMs?}（观测用，v1-evolving）；FlushIdle 非白名单调用 → 返回错误 + DEBUG 断言。
- 线程约束：FrameBegin/End 单 [Render] 线程；DEBUG 断言跨线程调用。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 实体 | 说明 | 约束 |
|---|---|---|
| 帧槽环 | maxInFlightFrames 槽位：命令池引用（属 RAHI-4，本叶只持槽位号）、提交 fence、semaphore 对 | fence/semaphore 生命周期归本叶；槽位复用经 FrameBegin 回收 |
| semaphore 池 | per-slot 信号对；Shared 退化下 no-op 化 | O(1) 获取 |
| 背压探测器 | FrameBegin 等待时长滚动窗口（3 帧） | 参数=§9 FSY-1 |
| MemTag | 本叶自有内存（fence/sem 池） | **Tag=RAHI**（R-ARB-6 方案 A，走 Core 原语） |

- **所有权/生命周期**：fence/semaphore 与槽位绑定，Device 销毁时随钩子 teardown 释放；禁止 fence 句柄出 RAHI 边界。
- **禁止持有**：RAHI-2 安全队列内部指针（仅经 Drain 接口交互）；RAHI-4 CmdBuffer 指针。

## 4. 关键时序流程

### 4.1 初始化
RAHI-1 钩子内：帧槽环构造（slot 数=maxInFlightFrames）→ per-slot fence/semaphore 创建（接缝原语）→ no-op 化标记按 QueueAccess 定稿。

### 4.2 每帧主循环（父 §4.2）
```
FrameBegin(N)：slot 越界断言 → 等待 fence(N-2)【GPU-R01 唯一等待点】→ 回收槽位
→ 等待时长入背压窗口（>4ms×3 → 告警）
…（RAHI-4 录制/Submit/Present）…
FrameEnd()：SafeQueue_Drain(已信号槽位集)→RAHI-2【触发侧】
→ GpuStats_Dirty 置备（RAHI-7 拉取口径；顺序契约见 §9 FSY-2）
```

### 4.3 异步
无独立异步流；等待全部收敛于 FrameBegin（GPU-R01）与 FlushIdle（关停）。

### 4.4 关停（父 §4.4）
FlushIdle：在 App 本步骤的剩余预算内等待全部相关队列 fence。成功证明本轮已提交 GPU 工作全部完成。超时或无法确认的后端错误由编排层上报 App 终止，已确认 DeviceLost 单独返回并走短路路径。延迟销毁队列由编排层在确认 GPU 完成后调用 RAHI-2 排空，与 fence 结果分别核对。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| fence 等待返回 DeviceLost | FrameBeginResult 标记失败帧 → 隔离：跳本帧渲染，Game 线程照常 | 连续 N 帧丢失 → 上层 Fatal 决策（模块外）；槽位重建策略=§9 FSY-4 |
| GPU 背压（>4ms×3 帧） | 告警（不阻塞） | 观测面联动 RAHI-7 |
| frameSlot 越界 | DEBUG 断言（禁静默容忍） | Release 侧钳制 + 告警 |
| FlushIdle 非白名单调用 | 返回错误 + DEBUG 断言 | 白名单登记机制=§9 FSY-3 |
| semaphore 耗尽 | 池扩容（装配期上界内）→ 失败即断言（结构性错误） | — |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| FrameBegin 等待 | 正常 <1ms；>4ms×3 帧 = 背压告警 | 父 §6 / GPU-R01 |
| semaphore 获取 / Fence_Get | O(1) | — |
| 热点 | FrameBegin 等待路径、semaphore 池取 | — |

压测：人为卡 GPU 模拟等待语义与背压告警触发；in-flight=2/3 双配置切换回归。

## 7. 序列化/持久化规则
无持久化；帧槽状态为崩溃报告 internal 诊断产物（父 §7）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 2/3 槽双配置全帧循环；semaphore 对供还配平；FrameEnd 排空触发计数正确 |
| 边界 | slot=0 与 slot=max-1；in-flight 切换后旧槽引用断言；背压窗口恰 3 帧/2 帧触发差 |
| 异常 | 越界断言；DeviceLost 注入 → 隔离帧 + 槽位重建；FlushIdle 白名单外拒绝 |
| 并发 | FrameBegin/End 跨线程调用 DEBUG 断言；FlushIdle 与 FrameBegin 互斥 |
| 合规 | vk 符号零扫描；Profiler 符号零引用；RAHI-4/5/6/7 头零 include 扫描 |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| FSY-1 | 背压告警参数（>4ms×3 帧）硬编码 vs 配置化 | 叶内；联动 RAHI-7 观测面 | 宪法口径为告警线，配置化可能弱化强约束 |
| FSY-2 | FrameEnd 内部顺序契约：先 SafeQueue_Drain 后 GpuStats 置备（本设计采纳）vs 反序 | 跨叶联动：RAHI-2（排空）、RAHI-7（拉取口径） | 顺序影响 stats 是否含本帧释放；登记为契约定稿点 |
| FSY-3 | FlushIdle 白名单登记机制：机读规则（engine_rules.yaml）vs 代码注记扫描 | 合规联动 | 不预设结论 |
| FSY-4 | DeviceLost 后 frameSlot 状态重建：A=全量重置（简单、丢一帧）vs B=逐槽恢复（复杂、保吞吐） | 跨叶联动：RAHI-4（命令池引用）、VK-3 | TW-FSY-1 权衡工单 |
