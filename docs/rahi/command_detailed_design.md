# RAHI-4 命令录制与提交（command）叶子详细设计

> 文档版本：v1.0　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§2.3、§4.2（Submit/Present 段）、§5（设备丢失 / Swapchain 行上报侧）、§6、§8（同步/性能/合规项）
> 拆分依据：[split_L1.md](split_L1.md) §3 RAHI-4　层内边集（权威）：{RAHI-4→RAHI-1, RAHI-4→RAHI-2, RAHI-4→RAHI-3, RAHI-4→RAHI-6}
> 行数预算：业务 C++ 预估 ~450 / 红线 500（超限裁剪预案：录制分派表数据化收拢，见 §1.4；**逼近 500 禁止叶间挪职责**）
> 契约头：公共 ABI 唯一定义点 `src/rahi/rahi_abi.h`（v1-frozen 主体 + **绑定类组 v1-evolving 挂 R-ARB-3**）；后端接缝 `src/rahi/rahi_backend.h`。本叶不重复定义任何公共 ABI 类型。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（绑定类签名 v1-evolving 承接 / Present 上报通道形态） |

权衡工单候选：TW-CMD-1 Present 原始结果上报通道（返回码透传 vs 显式上报接口，跨叶联动 RAHI-6，见 §9 CMD-2）。

## 1. 模块定位与边界

### 1.1 单一职责
命令池与 CmdBuffer 池取还（O(1)）、录制 API 分派与校验、录制中引用跟踪断言、Submit/Present 执行点、GPU-R04 fence 绑定校验、CmdPipelineBarrierExplicit 授权名单登记点。

### 1.2 做 / 不做
- **做**：per-slot 命令池；AcquireCmdBuffer（跨 slot 取池 = 违规断言）；Begin/End；全部 Cmd* 分派（含 CmdPipelineBarrierExplicit——**授权名单 allowed_callers=[RAHI.internal, Renderer.FrameGraph]**，机读规则登记，ARB-D07 联动）；CmdTimestamp（能力缺失 no-op）/CmdSetDebugLabel（DEBUG 强制，GpuStats/RenderDoc 对账数据源）；录制器引用跟踪断言（数据接口由 RAHI-2 供给）；Submit（fence 仅接受帧槽自有 fence 校验，GPU-R04）；Present 执行点与 SurfaceLost/OutOfDate **原始结果上报**（处置归 RAHI-6）；Submit/Present CPU 开销 <100µs/帧预算。
- **不做**：fence/semaphore 生命周期（RAHI-3）；交换链重建策略（RAHI-6）；上传批次录制内容生成（RAHI-5 只消费本叶 Acquire/Submit 面）；绑定模型形态决策（R-ARB-3，绑定类签名 v1-evolving 契约面照实登记）。

### 1.3 允许依赖 / 禁止依赖
- **允许**：RAHI-1（QueueType→物理队列映射）；RAHI-2（TryGet/引用集登记数据面）；RAHI-3（fence/semaphore 供给）；RAHI-6（Present 目标与重建触发上报消费）；模块级 Core（MemTag=RAHI **R-ARB-6：命令池内存**、调试标签）；Math；后端经接缝。
- **禁止**：Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号（Renderer.FrameGraph 对 CmdPipelineBarrierExplicit 的调用属 Renderer 侧合法调用，不在本叶职责内）；RAHI-5 反向依赖（禁调上传队列）；RAHI-7（含 Profiler）；`vk*`/`Vk*` 符号（DEP-R04）；CmdBuffer 指针跨帧缓存（§3.3 禁令）；CmdPipelineBarrierExplicit 面向名单外调用方暴露。

### 1.4 裁剪预案
预估 >470 行：录制 Cmd* 分派表数据化收拢（命令 ID→handler 表），Begin/End 状态机合并。**叶内收拢，禁止叶间挪职责**。

## 2. 对外公开 API 契约

> 线程标注：全部录制/提交 `[Render]`；AcquireCmdBuffer `[Render]`。
> ABI 档位：录制签名 v1-frozen（**绑定类组例外 v1-evolving，挂 R-ARB-3**）；BarrierDesc 字段 v1-evolving。

```
// —— rahi_abi.h 唯一定义点摘录（父详设 §2.3，本叶承接实现）——
enum QueueType : u8 { Graphics, Transfer, Compute }    // GPU-R02；v1-frozen
enum QueueAccess { Exclusive, Shared }                 // 移动端退化合并（§5.4）
fn AcquireCmdBuffer(RhiDevice*, QueueType, frameSlot) -> CmdBuffer*   // [Render]；O(1) 池取
   // frameSlot ∈ [0, maxInFlightFrames)；跨 slot 取池 = 违规断言（GPU-R01）
CmdBuffer 录制面（签名 v1-frozen，绑定类组除外）：
  Begin/End；CmdBindPipeline(PipeHandle)
  CmdBindVertexBuffers(span<BufHandle>)；CmdBindIndexBuffer(BufHandle, IndexFormat)
  CmdSetViewport/Scissor(Rect)；CmdDraw/DirectDrawIndexed(...)
  CmdBindDescriptor/bind resources（绑定类组 v1-evolving【R-ARB-3 例外注记】，升档统一处理）
  CmdCopyBuffer/CopyTexture（Transfer 合法；Graphics 内小块拷贝允许）
  CmdPipelineBarrierExplicit(BarrierDesc)              //【GPU-R03 显式屏障唯一入口】
                                                       //  allowed_callers=[RAHI.internal, Renderer.FrameGraph]
  CmdTimestamp(name)（能力缺失 no-op）；CmdSetDebugLabel(string)（DEBUG 强制）
  CmdPushConstants(span<const u8>)（上限=能力查询值）
fn Submit(CmdBuffer*, waitSems, signalSems, fence) -> Result<void>    // [Render]
   // GPU-R04：fence 仅接受帧槽自有 fence（Fence_Get 校验，RAHI-3 供给）
fn Present(swapchain, imageReadySem) -> Result<void>   // [Render]；SurfaceLost/OutOfDate 原始结果
                                                       //  上报 RAHI-6（通道形态=§9 CMD-2）
// —— 本叶 internal 消费面 ——
fn TransferFace_Acquire(frameSlot) / TransferFace_Submit(CmdBuffer*, ...)
   // RAHI-5 上传流专用（GPU-R02 衔接面；等价 Acquire/Submit，独立入口便于断言）
fn PresentRaw_Report(raw: PresentRaw{Outdated|SurfaceLost|DeviceLost})   // → RAHI-6（CMD-2）
```

- 线程约束：全部单 [Render] 线程；DEBUG 断言跨线程录制。
- 错误码：DeviceLost（提交失败，0x0003 段）、InvalidFence（GPU-R04 校验失败）、BarrierUnauthorized（名单外调用拒绝）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 实体 | 说明 | 约束 |
|---|---|---|
| per-slot 命令池 | 与帧槽环槽位对齐；池内存 **MemTag=RAHI**（R-ARB-6 注记） | 槽位回收归 RAHI-3 FrameBegin |
| CmdBuffer 池 | O(1) 取还；指针为模块自有不透明接口对象（API-R01 定性） | **禁跨帧缓存**（§3.3）；End 后回收 |
| 引用跟踪集 | cmdBuf→句柄集合（数据来自 RAHI-2 RefSet） | 断言执行在本叶（End 时校验引用资源仍有效） |
| 分派表 | Cmd ID→handler（数据化裁剪预案落点） | internal |

- **所有权/生命周期**：CmdBuffer 生命周期 = 帧 slot；BarrierDesc 为调用方值语义，本叶不驻留。
- **禁止持有**：RAHI-3 fence/semaphore 内部指针（仅经供给面）；RAHI-6 重建状态机内部指针（仅 PresentRaw_Report 上行）。

## 4. 关键时序流程

### 4.1 初始化
RAHI-1 钩子内：per-slot 命令池构造（容量按提交假设 ≤16 CB 配置）→ 分派表注册。

### 4.2 每帧主循环（父 §4.2）
```
[Renderer 录制帧图命令 → 各 CmdBuffer]（经 Acquire/Cmd* 面）
Submit(Graphics CB, sems, fenceN)：fence 校验（GPU-R04）→ 接缝提交执行
Submit(Transfer CB)（若有上传伴随）→ 与 Graphics semaphore 衔接（GPU-R02；RAHI-5 经 TransferFace）
Present(swapchain) → 原始结果 OK | Outdated | SurfaceLost | DeviceLost
  → Outdated/SurfaceLost：PresentRaw_Report → RAHI-6（处置：重建触发归 RAHI-6 自主决策）
  → DeviceLost：帧标记失败 → 隔离路径（RAHI-3 配合）
```

### 4.3 异步
无独立异步流（上传并行流的录制内容生成归 RAHI-5，本叶仅供给执行面）。

### 4.4 销毁
RAHI-1 销毁编排钩子：确保全部 CmdBuffer 已回收 → 命令池销毁（RAHI-3 FlushIdle 之后）。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| DeviceLost（提交返回） | Result 错误 → 帧标记失败 → 通知 RAHI-3/上层 | 隔离：跳本帧渲染；连续丢失 → 上层 Fatal（模块外） |
| Present Outdated/SurfaceLost | 原始结果上报 RAHI-6（**不做处置**） | 重建流程归 RAHI-6（GPU-R06） |
| fence 非槽位自有 | InvalidFence 拒绝（GPU-R04） | DEBUG 断言 |
| 录制中销毁引用资源 | 违规断言（End 时引用集校验，数据来自 RAHI-2） | DEBUG 强制 |
| Barrier 名单外调用 | BarrierUnauthorized 拒绝 + 机读规则对账 | GPU-R03 合规 |
| 跨 slot 取池 / CmdBuffer 跨帧缓存 | 违规断言 | GPU-R01/§3.3 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| Submit/Present CPU | O(提交数)，<100µs/帧（≤16 CB 假设） | PERF-R02 |
| 录制语义开销 | 全部 O(1) 除 Copy/Clear（O(数据量)） | 父 §6 |
| AcquireCmdBuffer | O(1) | — |

热点：AcquireCmdBuffer 池取还、Cmd* 分派表间接、引用集校验。压测：≤16 CB/帧混合录制回归 100µs 预算；CmdTimestamp 与 RenderDoc 对账误差 <5%（M3 联动，数据侧 RAHI-7）。

## 7. 序列化/持久化规则
无持久化；命令流为运行时实体，不落盘（帧捕获属外部工具，不在边界内）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Graphics/Transfer/Compute 三队列录制提交全链路；GPU-R02 跨队列 sem 衔接（Transfer→Graphics） |
| 边界 | ≤16 CB 满载提交；frameSlot=0/max-1 取池；PushConstants 恰达能力上限/超限拒绝 |
| 异常 | 跨 slot 取池断言；InvalidFence 拒绝；名单外 Barrier 拒绝；录制中销毁引用资源断言；DeviceLost 注入 |
| 并发 | 跨线程录制 DEBUG 断言；TransferFace 与 Graphics 面并行（[Game] 装配 + [Render] 提交）无竞态 |
| 性能 | 100µs/帧预算回归；CmdTimestamp 对账 |
| 合规 | vk 符号零扫描；CmdPipelineBarrierExplicit 授权名单机读对账（GPU-R03）；RAHI-5/7 头零 include |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| CMD-1 | **R-ARB-3 关联（open，不预设结论）**：绑定类录制 API 形态在本叶分派层的承接方案（直映射 vs 中间绑定表） | 跨叶联动：rahi_abi.h 绑定组档位、VK-5（VKP-1）、Renderer 消费面 | 落定后绑定组统一升档 v1-frozen |
| CMD-2 | Present 原始结果上报通道：A=Present 返回码透传（调用方转报）vs B=显式 PresentRaw_Report 接口（本设计登记，消费点唯一） | 跨叶联动：RAHI-6 处置状态机 | TW-CMD-1 权衡工单 |
| CMD-3 | 裁剪预案触发条件（预估 >470 行 → 分派表数据化）与分派表对 GPU-R03 授权断言的影响 | 叶内；合规联动 | 收拢仅叶内 |
| CMD-4 | CmdTimestamp 能力缺失 no-op 的查询槽预留策略（预留退化 vs 完全跳过） | 跨叶联动：RAHI-3（timestamp 供给）、RAHI-7 汇总 | 不预设结论 |
