# RAHI-6 交换链（swapchain）叶子详细设计

> 文档版本：v1.1（2026-11-28 批次 2 叶子评审回填：Tag=RAHI 显式注记）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§2.6、§4.1（初始 swapchain 段）、§4.2（Acquire/重建标记段）、§5（Swapchain 行）、§6、§8
> 拆分依据：[split_L1.md](split_L1.md) §3 RAHI-6　层内边集（权威）：{RAHI-6→RAHI-1, RAHI-6→RAHI-2}
> 行数预算：业务 C++ 预估 ~220 / 红线 500（超限裁剪预案：重试状态机与处置逻辑合并收拢，见 §1.4）
> 契约头：公共 ABI 唯一定义点 `src/rahi/rahi_abi.h`（v1-frozen 主体 + 绑定类组 v1-evolving 挂 R-ARB-3）；后端接缝 `src/rahi/rahi_backend.h`。本叶不重复定义任何公共 ABI 类型。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（GPU-R06 处置/执行切分核验 / 重建过渡帧句柄语义） |
| 回填 | 注记 | 批次 2 叶子评审（2026-11-28）：补 MemTag=RAHI 显式注记（R-ARB-6 口径：叶内自有内存记 Tag=RAHI，见 §3）；TW-VKS-1 接缝冻结相关内容维持挂起不动 |

权衡工单候选：TW-SWP-1 重建期 backbuffer 句柄失效的过渡帧语义（跨叶联动 RAHI-2/RAHI-4，见 §9 SWP-3）。

## 1. 模块定位与边界

### 1.1 单一职责
交换链生命周期：RecreateSwapchain/AcquireBackbuffer、Outdated/SurfaceLost 处置策略、SwapchainRecreated 事件发布（GPU-R06）。

### 1.2 做 / 不做
- **做**：resize/旋转后重建（返回 false = 待重试）；AcquireBackbuffer → backbuffer TexHandle；Outdated → 触发重建流程；SurfaceLost 重试循环（跳 present、重录空帧的**编排配合**——执行侧归 RAHI-4/VK-4，本叶决策）；SwapchainRecreated → Core 事件总线发布（Renderer 在任意 Pass 边界消费）；重建 1000 次无泄漏预算；单交换链假设（R-ARB-4 多窗口 = 本叶预留扩展点）。
- **不做**：Present 执行（RAHI-4，本叶仅被其消费）；窗口原语获取执行（RAHI-1 授权句柄传递 + 接缝下沉）；帧内 present 时序决策（Renderer 帧图职责）；重建的 Vulkan 执行（VK-4 只执行、原始结果透传）。

### 1.3 允许依赖 / 禁止依赖
- **允许**：RAHI-1（surface 创建所需授权窗口句柄与能力）；RAHI-2（backbuffer TexHandle 注册）；模块级 Core（事件总线）；后端经接缝。
- **禁止**：Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号（事件只发 Core 总线，禁直调 Renderer）；RAHI-3/4/5（**禁反向**：重建触发由 RAHI-4 上报原始结果后本叶自主决策，禁本叶驱动提交路径）；`vk*`/`Vk*` 符号（DEP-R04）；多窗口策略实现（R-ARB-4 未立项，仅留扩展点）；Profiler 一切符号。

### 1.4 裁剪预案
预估 >470 行：重试状态机与 Outdated/SurfaceLost 处置合并。叶内收拢，禁止叶间挪职责。

## 2. 对外公开 API 契约

> 线程标注：全部 `[Render]`（重建/获取/事件发布均在 render 路径）。
> ABI 档位：v1-frozen（rahi_abi.h 唯一定义）；事件载荷 v1-evolving。

```
// —— rahi_abi.h 唯一定义点摘录（父详设 §2.6，本叶承接实现）——
fn RecreateSwapchain(RhiDevice*) -> bool     // [Render]；resize/旋转后由 Renderer 触发；
                                             //  false = 重建失败待重试（见父 §5 表）
fn AcquireBackbuffer() -> Result<TexHandle>  // [Render]；Outdated → 触发重建流程
事件：SwapchainRecreated → Core 事件总线（Renderer 在任意 Pass 边界消费，GPU-R06）
// —— 本叶 internal 消费面 / 协作面 ——
fn Swapchain_CreateInit(授权窗口句柄, Caps) -> Result<void>   // RAHI-1 装配钩子承接
fn PresentRaw_Consume(raw)               // RAHI-4 上报消费（PresentRaw_Report 入口；CMD-2）
fn RebuildFlag_Get() -> bool             // RAHI-4 下帧消费（重建标记查询；4→6 边方向合法）
```

- 返回/错误：RecreateSwapchain false（待重试，非错误码路径）；AcquireBackbuffer → Outdated 触发重建。
- 线程约束：单 [Render] 线程；事件发布经 Core 总线（异步消费安全）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

**MemTag 口径（R-ARB-6 显式注记，2026-11-28）**：本叶自有内存——重试状态机、重试计数器、事件载荷暂存缓冲等——一律记 `Tag=RAHI`（走 Core 分配原语，MEM-R01；UE 按子系统独立内存标签口径同构）。重建的 swapchain/surface GPU 实体内存归属经 RAHI-2 句柄账本记账（同为 Tag=RAHI 口径）。

| 实体 | 说明 | 约束 |
|---|---|---|
| 重试状态机 | {Idle, RebuildPending, Rebuilding, RetryWait} | 处置策略归本叶；执行经接缝下沉 VK-4；自有内存 Tag=RAHI（R-ARB-6） |
| backbuffer TexHandle | 经 RAHI-2 注册的交换链 image 句柄 | 重建时旧句柄失效语义=§9 SWP-3 |
| 重试计数器 | 连续失败计数（上限=§9 SWP-2） | 上限后交上层 Fatal 决策（模块外）；自有内存 Tag=RAHI（R-ARB-6） |
| 事件载荷 | SwapchainRecreated{新尺寸/格式} | v1-evolving，字段=§9 SWP-4 |

- **所有权**：交换链 GPU 实体归 RAHI（经接缝由 VK-4 创建）；本叶仅持策略状态与句柄。
- **禁止持有**：RAHI-4 CmdBuffer 指针；RAHI-3 fence；窗口原生句柄（仅转发授权 OpaqueHandle）。

## 4. 关键时序流程

### 4.1 初始化
RAHI-1 装配钩子：授权句柄经接缝下沉 VK-4 创建 surface/swapchain → images 经 RAHI-2 注册为 backbuffer TexHandle → 初始 Ready。

### 4.2 每帧主循环（父 §4.2）
```
AcquireBackbuffer() → 成功：backbuffer 句柄供帧
  → Outdated：置 RebuildPending → 本帧跳 present（配合 RAHI-4）→ RecreateSwapchain
Present 由 RAHI-4 执行 → PresentRaw_Consume(SurfaceLost/OutOfDate) → 置重建标记
RecreateSwapchain：接缝重建执行 → 成功：旧 backbuffer 句柄失效、新句柄注册（RAHI-2）
  → SwapchainRecreated 发布 Core 总线 → 重录空帧（RAHI-4 下帧配合）
  → 失败：false 待重试（重试计数+1）
```

### 4.3 异步
无独立异步流；重建在 [Render] 帧内同步完成，失败走重试（不阻塞事件发布——事件总线下帧消费）。

### 4.4 销毁
钩子 teardown：接缝销毁 swapchain/surface → backbuffer 句柄全量注销（RAHI-2）。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Outdated | 触发重建流程（跳 present → 重建 → 重录空帧） | GPU-R06：任意 Pass 边界可触发；iOS 前后台高频路径，自动化测试必配（§8） |
| SurfaceLost | 重试循环（跳 present、重录空帧编排配合） | 连续失败达上限 → 上层 Fatal 决策（模块外） |
| RecreateSwapchain 失败 | false 待重试 | 下帧再试；计数达上限见上 |
| 重建期 backbuffer 句柄访问 | 失效语义=§9 SWP-3（不预设） | — |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| AcquireBackbuffer | O(1) | 帧路径 |
| RecreateSwapchain | 单次重建无帧预算硬线（异常路径），1000 次循环无泄漏无崩溃 | 父 §6 压测 |

热点：AcquireBackbuffer（每帧）、事件发布（低频）。压测：resize 风暴重建 1000 次回归；iOS 前后台模拟。

## 7. 序列化/持久化规则
无持久化；交换链为运行时实体，重建不构成任何兼容承诺（父 §7）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 正常 resize → 重建 → 事件发布 → 新句柄可用全链路 |
| 边界 | Outdated 恰在 Acquire 前后两时点注入；重试计数上限触发；事件发布与消费跨帧 |
| 异常 | SurfaceLost 连续失败路径；重建中 RAHI-2 注册失败回滚；句柄失效后访问（SWP-3 语义验证） |
| 并发 | 事件消费（Renderer 任意 Pass 边界）与重建并发安全；Acquire 与 PresentRaw_Consume 同帧次序 |
| 合规 | vk 符号零扫描；直调 Renderer 零扫描（仅 Core 总线）；RAHI-3/4/5 反向 include 零扫描；叶内自有内存 Tag=RAHI 守恒（R-ARB-6 口径，memory 叶 MemQueryStats 联测） |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| SWP-1 | **R-ARB-4 叶内登记**：多窗口支持（编辑器第二视图/移动端多 surface）是否进 v1；扩展点形态（本叶单实例状态机的多实例化改造点） | ARB-D05 联动（✅ 已落定 2026-11-29 = 同进程 PIE） | 父详设 §9 R-ARB-4 放行口径（单交换链默认）+ ARB-D05 决议；多窗口维持仅预留、不实现 |
| SWP-2 | 重试上限与退避策略参数（连续失败 N 次交上层 Fatal；是否指数退避） | 叶内；模块外联动（App/Renderer Fatal 决策） | 不预设结论 |
| SWP-3 | 重建期 backbuffer 句柄失效的过渡帧语义：A=立即失效（调用方当帧失败）vs B=旧句柄保留至新句柄发布（平滑帧） | 跨叶联动：RAHI-2（注册/失效）、RAHI-4（帧内消费） | TW-SWP-1 权衡工单 |
| SWP-4 | SwapchainRecreated 事件载荷字段集（尺寸/格式/缩放系数） | 模块外联动：Renderer/Editor 消费方 | v1-evolving，冻结时机待定 |
