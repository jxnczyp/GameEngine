# VK-4 Vulkan 交换链与呈现（vk_swapchain）叶子详细设计

> 文档版本：v1.1（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§2.6（后端执行侧）、§4.1（初始化交换链后端段）、§5（原始结果列）、§6（重建 1000 次）、§8
> 拆分依据：[split_L2.md](split_L2.md) §3 VK-4（上位 [split_L1.md](split_L1.md) §3 RAHI-B1；条款①~⑤继承）　层内边集（权威）：{VK-4→VK-1}
> 行数预算：业务 C++ 预估 ~330 / 红线 500（超限裁剪预案：创建/重建与 Acquire/Present 执行合并收拢，见 §1.4）
> 契约头：接缝 `src/rahi/rahi_backend.h`（经 VK-1 门面承接；**形态已定稿冻结，见 §2 注记**）；公共 ABI `src/rahi/rahi_abi.h` 仅消费。平级源文件（条款④）。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（images→backbuffer 登记协作形态 / 呈现模式选择归属） |
| v1.1 决议回填 | — | 工单包⑦ TW-VKS-1 已决议（路线③，2026-11-28）：images 登记采用 **Images_Get 列表 + 门面中转 RAHI-2 注册**（VKS-1 落定，见 §2/§9 注记）；接缝冻结挂起解除（split_L1 §2 定稿注记同源） |

权衡工单候选：TW-VKS-1 images→backbuffer 登记协作接口形态——**已决议（路线③，2026-11-28）**，见 §9 VKS-1 注记；VKS-2/3 维持登记。

## 1. 模块定位与边界

### 1.1 单一职责
VkSwapchain 生命周期执行：surface 创建、swapchain 创建/重建执行、AcquireImage 执行、vkQueuePresentKHR 执行与 Outdated/SurfaceLost **原始结果**返回（处置策略归抽象面 RAHI-6，GPU-R06）。

### 1.2 做 / 不做
- **做**：surface 创建（消费 VK-1 接收的 Core 授权窗口句柄执行侧——**唯一合法使用 GetNativeHandle 的执行点之一，engine_rules.yaml 授权名单**）；swapchain 创建/重建执行（重建 1000 次无泄漏预算执行侧）；AcquireImage 执行；vkQueuePresentKHR 执行与原始结果码返回（SurfaceLost/OutOfDate 透传，**不处置**）；DeviceLost 透传；交换链 images→backbuffer 实体登记协作（TexHandle 注册归 RAHI-2）。
- **不做**：重建触发决策/重试状态机（RAHI-6）；present 时序决策（Renderer 帧图）；重录空帧编排（RAHI-4）；重建事件发布（抽象面经 Core 总线）；呈现模式策略决策（§9 VKS-2）。

### 1.3 允许依赖 / 禁止依赖
- **允许**：VK-1（设备句柄、授权窗口句柄传递——DeviceCtx/WindowHandle 只读消费）；模块级 Core（原始结果输出面所需类型）；Math。
- **禁止**：抽象面叶子头；VK-2/3/5/6（平级无依赖）；Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；**Profiler 一切符号（V-1）**；`vk*`/`Vk*` 符号出本目录（DEP-R04）；重建处置策略实现；对抽象面任何出边（条款①）。

### 1.4 裁剪预案
预估 >470 行：创建/重建执行与 Acquire/Present 执行合并收拢。叶内收拢，禁止叶间挪职责。

## 2. 对外公开 API 契约

> 线程约束：全部 [Render]（镜像 RAHI-6）；surface 创建 [Game]（装配期，镜像 RAHI-1）。
> ABI 档位：接缝 internal；本叶无对外公共 API，全部经 VK-1 门面承接。

```
// —— 经 VK-1 门面承接（IBackend Swapchain_* 落点）——
fn Surface_Create(授权窗口句柄) -> Result<SurfaceRef>        // GetNativeHandle 执行侧消费
fn Swapchain_Create(SurfaceRef, Caps) -> Result<SwapchainRef> // 初始创建（RAHI-1 装配钩子段）
fn Swapchain_Recreate(SwapchainRef) -> Result<SwapchainRef>   // 重建执行（失败=原始错误，不重试）
fn AcquireImage(SwapchainRef, sem) -> Result<ImageIndex>      // Outdated → 原始码返回
fn Present_Execute(SwapchainRef, ImageIndex, sem) -> Result<PresentRaw>
   // vkQueuePresentKHR 执行；原始结果码：OK | OutOfDate | SurfaceLost | DeviceLost —— 透传不处置
// —— images 登记协作（VKS-1 已落定·路线③，2026-11-28：Images_Get 列表 + 门面中转 RAHI-2 注册）——
fn Images_Get(SwapchainRef) -> span<EntityRef>               // 供 RAHI-2 注册 backbuffer TexHandle
   // 协作形态：A=本叶返回列表、门面中转 RAHI-2 注册（**已采纳**）vs B=IBackend 层登记回调（**关闭**）
```

- 返回/错误：全部为**原始结果码透传**（无处置逻辑、无重试内嵌）；错误映射仅原始码 → PresentRaw 枚举。
- 线程约束：Present/Acquire 单 [Render]；Surface_Create 单 [Game]（装配期）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 实体 | 说明 | 约束 |
|---|---|---|
| SurfaceRef/VkSwapchain/ImageViews | 交换链执行实体 | 归本叶持有；生命周期由 RAHI-6 状态机驱动（本叶只执行） |
| ImageIndex 环 | acquire/present 配对执行状态 | 与 semaphore 消费衔接（RAHI-3 供给的 sem 经门面）【RAHI-6 偏差追认注记，2026-12-01，M6-ARB-20261201 方案 A：acquire 配对信号量归 RAHI-6 交换链配对状态自持（经接缝原语面创建/销毁，生命周期随 swapchain），不触碰 RAHI-3 fence/semaphore 槽位语义——本行「RAHI-3 供给的 sem」表述仅指 present 侧信号量，acquire 侧由 RAHI-6 自持；vk 执行侧落地时按此口径】 |
| 授权窗口句柄 | 透传自 VK-1 | **仅执行侧使用，禁驻留副本出接缝** |

- **所有权**：swapchain/surface 实体归本叶；images 的句柄语义归 RAHI-2（本叶仅 EntityRef 列表供给）。
- **禁止持有**：RAHI-6 重试状态机指针；RAHI-4 CmdBuffer；RAHI-3 fence/semaphore 内部指针（经门面索引交互）。

## 4. 关键时序流程

### 4.1 初始化（父 §4.1 后端段）
```
VK-1 授权句柄传递 → Surface_Create → Swapchain_Create → Images_Get → 门面协作登记
（RAHI-2 注册 backbuffer TexHandle——VKS-1 定稿形态：Images_Get 列表经门面中转）→ 执行侧就绪
```

### 4.2 每帧主循环（父 §4.2 后端段）
```
AcquireImage(sem) → OK：ImageIndex 供 RAHI-4 帧录制 | Outdated：原始码上抛（RAHI-6 处置）
Present_Execute（RAHI-4 调用，经门面）→ vkQueuePresentKHR → 原始码透传
  → OutOfDate/SurfaceLost：上抛 RAHI-4 → PresentRaw_Report → RAHI-6（GPU-R06 决策点）
```

### 4.3 重建执行（RAHI-6 决策后经接缝下达）
```
Swapchain_Recreate → 旧 swapchain 销毁（在途 image 依赖由抽象面重录空帧配合保证）→ 新建
→ Images_Get → 登记协作刷新 → 执行侧无泄漏（1000 次循环压测）
```

### 4.4 异步
无独立异步流；present 阻塞语义由呈现模式执行侧承担（策略=§9 VKS-2）。

### 4.4 销毁
teardown：swapchain/surface 销毁（RAHI-1 编排，RAHI-6 钩子先注销 backbuffer 句柄）。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| SurfaceLost/OutOfDate/DeviceLost | **原始结果码透传，零处置** | 处置策略归 RAHI-6（GPU-R06）；父 §5 表原始结果列 |
| Surface_Create 失败 | NotSupported/SurfaceLost 映射上抛 | RAHI-1 → Renderer 重试循环 |
| Recreate 执行失败 | 原始错误上抛（不做重试内嵌） | RAHI-6 false 待重试 |
| 重建期在途 image 访问 | 执行侧无悬亡保证（销毁顺序契约） | 配合 RAHI-6 过渡帧语义（SWP-3） |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| Acquire/Present 执行 | O(1)（含门面中转） | 帧路径 |
| 重建执行 | 单次异常路径无硬线；**1000 次循环无泄漏无崩溃** | 父 §6 压测 |

热点：Acquire/Present 执行点。压测：resize 风暴 1000 次重建回归（执行侧）；iOS 前后台模拟（联动 RAHI-6 测试集）。

## 7. 序列化/持久化规则
无持久化；surface/swapchain 能力（格式/呈现模式支持）经 Caps 只读输出，无兼容承诺。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 创建→Acquire→Present→重建→登记刷新全链路；images 列表与 imageIndex 环配平 |
| 边界 | Outdated 恰在 Acquire 前后两时点注入；present 配对 sem 缺失拒绝；最小 imageCount/最大 imageCount |
| 异常 | SurfaceLost 注入 → 原始码透传且无处置痕迹；DeviceLost 透传；重建中在途 image 访问防护 |
| 并发 | Present/Acquire 跨线程 DEBUG 断言；Surface_Create（[Game]）与帧路径隔离 |
| 合规 | vk 符号 ⊆ backends/vulkan；**GetNativeHandle 授权名单对账（仅 backends 子层执行侧）**；Profiler 符号零引用（V-1）；处置策略零实现扫描（原始码透传） |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| VKS-1 | images→backbuffer 登记协作接口形态：A=Images_Get 列表 + 门面中转 RAHI-2 注册（本设计登记）vs B=IBackend 层登记回调——**已决议：路线③（2026-11-28，工单包⑦）：采纳方案 A（Images_Get 列表 + 门面中转），方案 B 关闭；见 §2 注记与 split_L1 §2 定稿注记** | 跨叶联动：VK-1 门面、RAHI-2 句柄注册 | TW-VKS-1 权衡工单已关闭；接缝面形态定稿冻结 |
| VKS-2 | 呈现模式（FIFO/MAILBOX/IMMEDIATE）选择归属：执行侧按能力映射 vs 抽象面 Caps 输出由上层决策 | 跨叶联动：RAHI-1 Caps 面、RAHI-6 | 叶内能力映射可先行，策略归属登记 |
| VKS-3 | surface 兼容性探测深度（窗口销毁后 surface 失效检测） | 叶内；联动 SWP-2 重试上限 | 不预设结论 |
