# VK-1 Vulkan 设备上下文（vk_device）叶子详细设计

> 文档版本：v1.1（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§2.1（后端执行侧）、§2.8（internal）、§4.1（初始化后端段）、§5（映射列）、§5.4（退化执行侧）、§8（合规）
> 拆分依据：[split_L2.md](split_L2.md) §3 VK-1（上位 [split_L1.md](split_L1.md) §3 RAHI-B1；前置条款①~⑤无条件继承）　层内边集（权威）：{VK-2/3/4/5/6→VK-1}，本叶**零层内出边**
> 行数预算：业务 C++ 预估 ~450 / 红线 500（超限裁剪预案：门面分发表数据化收拢，见 §1.4）
> 契约头：**`src/rahi/rahi_backend.h` 唯一 internal 定义点（IBackend 形态在本叶精详中定义，VKD-1 已落定）**；公共 ABI `src/rahi/rahi_abi.h` 仅消费。六子叶全部为 `src/rahi/backends/vulkan/` 平级文件（条款④，DEP-R04 allowed_dirs 零变更）。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（IBackend 粒度 / VK-5 协作分发路径形态——guardian 意见3 落实核验） |
| v1.1 决议回填 | — | 工单包⑦ TW-VKD-1 已决议（路线③，2026-11-28）：IBackend **维持细粒度多接口分发**（VKD-1 落定，见 §9 注记）——`rahi_backend.h` 形态即冻结，接缝冻结挂起解除（split_L1 §2 定稿注记同源） |

权衡工单候选：TW-VKD-1 IBackend 接口粒度——**已决议（路线③，2026-11-28）**，见 §9 VKD-1 注记；TW-VKD-2~4 维持登记。

## 1. 模块定位与边界

### 1.1 单一职责
IBackend 门面分发 + Vulkan 设备装配：VkInstance/物理设备/逻辑设备创建、requiredFeatures 探测执行、队列族**执行侧**映射（§5.4 退化合并落 QueueAccess=Shared 后的三族→物理队列映射）、内存分配器（VMA 类）装配、Core 授权窗口句柄接收。

### 1.2 做 / 不做
- **做**：IBackend 全接口入口分发到各子叶（唯一门面，分发表见 §4.2，**显式登记 VK-5 执行协作分发路径——guardian 意见3**）；实例/设备初始化失败映射（0x0003 段 DeviceLost/NotSupported 等）；队列族查询结果→物理队列执行映射与退化 no-op 语义（同队自然有序，上层无感知）；VMA 分配器唯一实例装配；PlatformWindow 授权 OpaqueHandle 的执行侧接收（surface 创建执行交 VK-4）；初始化 <300ms 预算执行侧满足。
- **不做**：退化**决策**（归 RAHI-1/RAHI-6 抽象面）；资源/命令/swapchain 实体创建（VK-2/3/4）；绑定模型形态（R-ARB-3，VK-5）；任何跨子叶策略。

### 1.3 允许依赖 / 禁止依赖
- **允许**：`rahi_backend.h` 接缝（唯一层内入边）；模块级 Core（**授权名单 Core.PlatformWindow.GetNativeHandle——仅 backends 子层可用**，engine_rules.yaml）；Math。
- **禁止**：抽象面叶子头 RAHI-1~7 与 `rahi_abi.h` 之外的任何层内头；Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号（DEP-R02）；**Profiler 一切符号（V-1，条款⑤）**；`vk*`/`Vk*` 符号出本目录（DEP-R04）；退化决策逻辑（属抽象面）；对抽象面任何出边（条款①）。

### 1.4 裁剪预案
预估 >470 行：门面分发表数据化（接口 ID→子叶 handler 表）。**叶内收拢，禁止叶间挪职责**（门面职责不得下沉至任何子叶）。

## 2. 对外公开 API 契约

> 线程约束：装配接口 [Game]（镜像 RAHI-1 标注）；执行接口镜像抽象面标注（[Render]/[Game]/[Any]）。
> ABI 档位：IBackend 接缝 internal（父 §2.8）；形态变更不构成兼容承诺，但须同步 RAHI-B2 镜像（NB-3）。

```
// —— rahi_backend.h IBackend 形态（本叶精详定义，唯一权威；VKD-1 已落定=细粒度多接口，形态冻结）——
interface IBackend {
  Init(授权窗口句柄, requiredFeatures) -> Result<void>       // 装配总入口
  QueryCaps() -> GpuCaps                                     // 实例级探测执行
  QueueMap() -> QueueFamilyMap                               // 执行侧映射（§5.4）
  // —— 能力面分发（落点子叶见 §4.2 表）——
  Resource_Create/Destroy(...)        → VK-2
  Cmd_Acquire/Submit/Present/Fence/Semaphore/Timestamp/Barrier(...) → VK-3
  Swapchain_Create/Recreate/Acquire/Present(...) → VK-4
  Pipeline_Create/BindEntityResolve(...) → VK-5   // ← VK-5 执行协作分发路径显式登记
  Upload_Staging/Copy/TransferSubmit(...) → VK-6
}
// —— 本叶装配输出（子叶消费，{VK-X→1} 单向）——
fn DeviceCtx_Get() -> DeviceCtx{VkInstance, VkDevice, 物理设备, QueueMap, 分配器实例}
fn WindowHandle_Get() -> Core::授权 OpaqueHandle             // VK-4 surface 创建消费
```

- 返回/错误：Init 失败 → 0x0003 段映射（DeviceLost/NotSupported/ExtensionMissing，叶内映射表）。
- 线程约束：Init 单 [Game]；DeviceCtx 发布后只读（子叶并发消费安全）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 实体 | 说明 | 约束 |
|---|---|---|
| VkInstance/物理/逻辑设备 | 全后端唯一实例 | 归本叶持有；VkHandle 出本叶仅以 DeviceCtx 值拷贝给子叶（不出 RAHI 目录，DEP-R04） |
| QueueFamilyMap 执行映射 | 三族→物理队列 + Shared 退化标记 | 装配期定稿只读 |
| VMA 类分配器唯一实例 | 装配期创建 | 唯一实例归本叶；子叶只读引用（VK-2 经其分配） |
| 门面分发表 | 接口 ID→子叶 handler | 数据化；含 VK-5 协作分发条目（§4.2） |
| 内存 | 实例/设备/分配器 | Tag=RAHI（R-ARB-6，经 Core 原语，MEM-R01） |

- **所有权/生命周期**：全部 Vulkan 实例归本叶，随 RAHI-1 DestroyDevice 编排销毁（子叶实体先释放）。
- **禁止持有**：抽象面任何状态指针；子叶互持指针（仅经 DeviceCtx 只读消费与门面分发）。

## 4. 关键时序流程

### 4.1 初始化（父 §4.1 后端段执行侧）
```
IBackend.Init：VkInstance 创建（扩展/校验层 DEBUG）→ 物理设备枚举 → requiredFeatures 探测执行
→ 逻辑设备创建（失败 → 0x0003 映射）→ 队列族查询 → 执行映射构建（Shared 退化 no-op 语义）
→ VMA 分配器装配 → DeviceCtx 冻结发布 → 授权窗口句柄接收（登记，不执行 surface——VK-4）
```

### 4.2 门面分发表（唯一分发权威；**VK-5 执行协作分发路径显式登记——guardian 意见3**）
```
device.init/caps/queuemap      → 本叶
resource.create/destroy        → VK-2
cmd.acquire/submit/fence/sem/timestamp/barrier → VK-3
swapchain.create/recreate/acquire/present → VK-4
pipeline.create                → VK-5
cmd.bind_pipeline / cmd.push_constants 实体解析 → VK-5【执行协作分发路径】
   // VK-3 执行 CmdBindPipeline/CmdPushConstants 时不直连 VK-5：
   //  经本门面协作分发（VK-3→VK-1→VK-5），保持边集 {VK-6→VK-3} 为唯一平级边
upload.staging/copy/transfer   → VK-6
```

### 4.3 异步
无独立异步流；分发为同步直通（每调用一次表跳转 + handler 调用）。

### 4.4 销毁
RAHI-1 编排：子叶实体先释放（各子叶经门面 teardown）→ VMA 分配器销毁 → 逻辑设备/实例销毁。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 实例/设备创建失败 | 0x0003 段映射（DeviceLost/NotSupported） | 上抛接缝，RAHI-1 → Renderer 降级 |
| requiredFeatures 探测缺失 | NotSupported（具名缺失项） | Null 后端兜底（RAHI-1 决策） |
| 扩展缺失（surface/swapchain） | ExtensionMissing 映射 | 无头环境 → Null 路径 |
| 分发表未登记接口 | DEBUG 断言（结构性完整性错误） | Release 返回 NotImplemented |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| Init 执行侧 | <300ms 预算内（探测 ≤200ms 叶内目标） | 父 §4.1 |
| 门面分发间接开销 | 单次表跳转 <0.1µs；<100µs/帧（≤16 CB）执行侧含此开销 | PERF-R02 |

热点：分发表（每录制/提交调用）。压测：vk 调用文件清单 ⊆ backends/vulkan 扫描（§8 合规）；分发完整性（IBackend 每接口有且仅有唯一落点）。

## 7. 序列化/持久化规则
无持久化；校验层/扩展配置为启动参数（internal，无兼容承诺）；VMA 状态不落盘。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 全实例/设备装配链路；QueueMap 三族独立与 Shared 退化两形态；DeviceCtx 只读发布 |
| 边界 | 扩展恰缺一项（surface/swapchain）；requiredFeatures 恰缺一项；分发表全条目落点断言 |
| 异常 | 设备创建失败注入 → 0x0003 映射；分发表未登记断言；Init 中途失败无半状态发布 |
| 并发 | DeviceCtx 冻结后子叶并发消费；门面分发与 Init 互斥 |
| 合规 | vk 符号 ⊆ backends/vulkan 扫描；**Profiler 符号零引用（V-1）**；授权名单对账（GetNativeHandle 仅 backends 子层）；抽象面头零 include 扫描（条款①） |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| VKD-1 | IBackend 接口粒度：A=细粒度多接口（本设计登记，分发精确）vs B=粗粒度上下文透传（子叶自解析）——**已决议：路线③（2026-11-28，工单包⑦）：维持细粒度多接口（方案 A），粗粒度透传方案关闭；`rahi_backend.h` 形态即冻结，接缝冻结挂起解除；RAHI-B2 镜像同步义务按定稿形态确认（NB-3 注记，见 null_backend 详设）** | 跨叶联动：VK-2~6 承接面、RAHI-B2 镜像（NB-3）、RAHI-1 分发 | TW-VKD-1 权衡工单已关闭；后续形态变更走 API-R03 签名 diff / ARB-D06 |
| VKD-2 | VK-5 协作分发经门面中转的开销：实测进预算则维持（guardian 意见3 裁决）；**仅当中转开销实测显著超标才复议开放 VK-3→VK-5 平级边（预设不开放）** | 跨叶联动：VK-3（VKC-3 基线）、VK-5 | 复议须重过边集修订闸门 |
| VKD-3 | VMA 类策略：自研封装 vs 第三方库引入（第三方引入属模块级依赖决策，超出本叶边界） | 模块级依赖联动（DAG/合规） | 不预设结论；引入前登记仲裁 |
| VKD-4 | 队列族执行映射表构建时机与探测兜底（异常族数最小可用映射，联动 RAHI-1 DEV-3） | 跨叶联动：RAHI-1、VK-3 | 不预设结论 |
