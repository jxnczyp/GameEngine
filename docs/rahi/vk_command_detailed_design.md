# VK-3 Vulkan 命令与同步（vk_command）叶子详细设计

> 文档版本：v1.0　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§2.3（后端执行侧）、§2.5（原语侧）、§4.2（Submit 后端段）、§5（设备丢失行）、§6、§8（同步/性能）
> 拆分依据：[split_L2.md](split_L2.md) §3 VK-3（上位 [split_L1.md](split_L1.md) §3 RAHI-B1；条款①~⑤继承）　层内边集（权威）：{VK-3→VK-1}
> 行数预算：业务 C++ 预估 ~450 / 红线 500；**硬约束：行数逼近 500（预估 >470）时按 L1 裁剪预案机制叶内收拢（录制直译分派表数据化），禁止叶间挪职责**
> 契约头：接缝 `src/rahi/rahi_backend.h`（经 VK-1 门面承接）；公共 ABI `src/rahi/rahi_abi.h` 仅消费。平级源文件（条款④）。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（VK-5 协作中转开销基线 / timestamp 池粒度） |

权衡工单候选：TW-VKC-1 timestamp query 池粒度（per-slot 环 vs per-CB，跨叶联动 RAHI-3/RAHI-7，见 §9 VKC-1）。

## 1. 模块定位与边界

### 1.1 单一职责
命令执行与 GPU 同步原语执行侧：VkCommandPool/CmdBuffer 执行、录制命令 Vulkan 直译、Submit 执行、fence/semaphore 原语、timestamp query 采集、barrier 执行。

### 1.2 做 / 不做
- **做**：per-slot 命令池执行侧；AcquireCmdBuffer 池取还执行；录制命令直译（Bind/Draw/Copy/Barrier/DebugLabel/PushConstants）；CmdPipelineBarrierExplicit 执行点（**GPU-R03 授权调用链末端**——名单校验在 RAHI-4，本叶只执行合法到达）；Submit 执行（GPU-R04 fence 绑定执行侧，完成回收帧池资源的执行前提）；fence/semaphore 创建/信号/等待原语（含 Shared 队列退化下跨族 semaphore **no-op 执行**，§5.4）；timestamp query 采集与原始值经接缝供给（**V-1：仅供给，不上报**——RAHI-7 拉取聚合）；Submit/Present CPU 开销 <100µs/帧执行侧。
- **不做**：fence/semaphore **生命周期与槽位语义**（抽象面 RAHI-3）；Present 决策（VK-4 只执行）；上传 Copy 内容生成（VK-6 消费本叶执行面）；管线实体创建（VK-5，执行时经 VK-1 门面协作分发解析——VKD-2）。

### 1.3 允许依赖 / 禁止依赖
- **允许**：VK-1（队列执行映射、设备句柄——DeviceCtx 只读消费）；模块级 Core（**Tag=RAHI 命令池内存，R-ARB-6**）；Math。
- **禁止**：抽象面叶子头；VK-2/4/5/6（平级无依赖——**VK-5 实体解析经 VK-1 门面协作分发，不直连**）；Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；**Profiler 一切符号（V-1）**；`vk*`/`Vk*` 符号出本目录（DEP-R04）；CmdBuffer 后端指针跨帧缓存（父 §3.3 禁令）；对抽象面任何出边（条款①）。

### 1.4 裁剪预案（硬约束登记）
预估 >470 行：录制直译分派表数据化（Cmd ID→直译 handler），Begin/End 执行状态机合并。**叶内收拢，禁止叶间挪职责**（直译逻辑不得挪给 VK-6；原语不得挪给 VK-2）。

## 2. 对外公开 API 契约

> 线程约束：全部 [Render]（镜像 RAHI-4）；原语面镜像 RAHI-3 标注。
> ABI 档位：接缝 internal；本叶无对外公共 API，全部经 VK-1 门面承接。

```
// —— 经 VK-1 门面承接（IBackend Cmd_* 落点）——
fn Pool_Acquire(frameSlot, QueueType) -> BackendCmdBuffer   // per-slot 池取还执行；O(1)
fn Record_Begin/End(BackendCmdBuffer)
fn Translate_CmdBindPipeline(pipelineEntityRef)             // 实体解析经 VK-1 门面协作分发
fn Translate_CmdDraw/DirectDrawIndexed(...)
fn Translate_CmdCopyBuffer/CopyTexture(...)                 // 供 VK-6 消费的执行面
fn Translate_CmdPipelineBarrierExplicit(BarrierDesc)        // GPU-R03 调用链末端执行
fn Translate_CmdTimestamp(name) / CmdSetDebugLabel / CmdPushConstants(...)
fn Submit_Execute(cb, waitSems, signalSems, fence) -> Result<void>   // GPU-R04 执行侧
fn Present_Execute_ExecutePoint → VK-4（经门面转发，不直连）
// —— 同步原语（RAHI-3 生命周期镜像执行）——
fn Fence_Create/Wait/GetStatus/Reset(slot)                  // 等待执行（GPU-R01 等待点末端）
fn Semaphore_Create/Signal/Wait(pairId)                     // Shared 退化 → no-op 执行
// —— V-1 供给面 ——
fn TimestampRaw_Read() -> u64                               // 原始值仅供给，RAHI-3/RAHI-7 上游拉取
```

- 返回/错误：DeviceLost（vkQueueSubmit 失败映射）、ValidationLayerError（DEBUG）。
- 线程约束：录制/提交单 [Render]；原语调用镜像 RAHI-3 线程标注；DEBUG 断言跨线程。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 实体 | 说明 | 约束 |
|---|---|---|
| per-slot VkCommandPool | 与抽象面帧槽环槽位对齐；**Tag=RAHI**（R-ARB-6） | 槽位回收执行由 RAHI-3 FrameBegin 驱动 |
| BackendCmdBuffer | 池取还句柄（索引型，非裸指针驻留） | **禁跨帧缓存**（父 §3.3） |
| fence/semaphore 池 | 执行侧对象；生命周期归 RAHI-3，本叶仅原语执行 | 池容量=槽位环上界 |
| timestamp query pool | 池粒度=§9 VKC-1（不预设） | 采集结果经 TimestampRaw_Read 供给 |
| 直译分派表 | Cmd ID→直译 handler（裁剪预案落点） | internal |

- **所有权**：命令池/query pool 归本叶持有；fence/semaphore 对象归本叶创建但生命周期语义归 RAHI-3（槽位绑定）。
- **禁止持有**：抽象面 CmdBuffer* 接口对象内部指针（仅索引映射）；VK-2/4/5/6 状态指针。

## 4. 关键时序流程

### 4.1 初始化
per-slot 命令池创建（DeviceCtx）→ fence/semaphore 池预建 → query pool 粒度落定（VKC-1）→ 直译分派表注册。

### 4.2 每帧主循环（父 §4.2 后端段）
```
Pool_Acquire → Record_Begin → [抽象面 Cmd* 分派 → 直译执行；Bind 实体解析经 VK-1 门面→VK-5]
→ Submit_Execute（fence 绑定校验已由 RAHI-4 完成，本叶执行 vkQueueSubmit）
→ 失败 → DeviceLost 映射上抛（父 §5 设备丢失行）
→ RAHI-3 FrameBegin 等待 → Fence_Wait 执行（GPU-R01 末端）→ 槽位池回收
```

### 4.3 上传并行流执行（VK-6 消费面）
VK-6 经本叶执行面录制 Copy 并提交 Transfer（唯一平级边消费方；本叶不感知上传语义）。

### 4.4 销毁
teardown：命令池/query pool/同步池销毁（RAHI-1 编排，RAHI-3 FlushIdle 之后）。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| vkQueueSubmit 失败（DeviceLost） | 0x0003 映射上抛 → RAHI-4 帧标记失败 | 隔离帧（RAHI-3 配合）；连续丢失上层 Fatal |
| 校验层错误 | DEBUG 断言 + 日志（不静默） | Release 忽略校验层 |
| fence 等待超时异常 | 镜像 RAHI-3 背压/丢失口径执行侧返回 | 处置归 RAHI-3 |
| Shared 队列退化 | 跨族 semaphore no-op 执行（同队自然有序） | 上层契约不变（§5.4） |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| Submit/Present CPU 执行侧 | <100µs/帧（≤16 CB，含 VKD-2 中转开销） | PERF-R02 |
| 直译单命令 | O(1) 除 Copy/Clear（O(数据量)） | 父 §6 |
| Pool_Acquire | O(1) | — |

热点：直译分派表、Submit 执行、fence 等待末端。压测：CmdTimestamp 与 RenderDoc 对账误差 <5%（数据源侧）；≤16 CB 预算回归（执行侧含中转基线 VKC-3）。

## 7. 序列化/持久化规则
无持久化；命令池/query 状态为崩溃报告 internal 诊断产物。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 三队列录制提交执行全链路；GPU-R02 跨队列 sem 衔接执行；fence 回收配平 |
| 边界 | ≤16 CB 满载执行；Shared 退化 no-op 执行验证（同队有序）；query pool 满载 |
| 异常 | DeviceLost 注入 → 映射上抛；跨帧缓存断言；barrier 执行链末端校验（仅合法到达） |
| 并发 | 录制/提交跨线程 DEBUG 断言；VK-6 消费执行面与图形录制并行（Transfer 独立池） |
| 合规 | vk 符号 ⊆ backends/vulkan；**Profiler 符号零引用（V-1——timestamp 仅供给）**；VK-5 零直连扫描（仅经 VK-1 门面协作分发） |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| VKC-1 | timestamp query 池粒度：A=per-slot 环（复用、容量上界清晰）vs B=per-CB（粒度细、池数量大） | 跨叶联动：RAHI-3 供给面、RAHI-7 汇总（STS-2） | TW-VKC-1 权衡工单 |
| VKC-2 | 直译分派表数据化形态确认（裁剪预案叶内收拢方案；与 RAHI-4 CMD-3 分派层的两层表结构对齐） | 跨叶联动：RAHI-4 | 硬约束登记 |
| VKC-3 | CmdBindPipeline 经 VK-1 门面协作分发的中转开销基线（<0.1µs/次目标；实测超标才触发 VKD-2 复议） | 跨叶联动：VK-1（VKD-2）、VK-5 | 不预设开放平级边 |
