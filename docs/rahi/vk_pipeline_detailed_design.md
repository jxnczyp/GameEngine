# VK-5 Vulkan 管线与绑定（vk_pipeline）叶子详细设计

> 文档版本：v1.0　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§2.3（CreatePipeline/绑定组 v1-evolving 例外注记）、§5（ShaderCompileFailed 行）、§8（失败类后端侧）、§9（R-ARB-3）
> 拆分依据：[split_L2.md](split_L2.md) §3 VK-5（上位 [split_L1.md](split_L1.md) §3 RAHI-B1；条款①~⑤继承）　层内边集（权威）：{VK-5→VK-1}
> 行数预算：业务 C++ 预估 ~400 / 红线 500（超限裁剪预案：状态组装参数表数据化收拢，见 §1.4）
> 契约头：接缝 `src/rahi/rahi_backend.h`（经 VK-1 门面承接，含**执行协作分发路径**——VK-1 分发表显式登记）；公共 ABI `src/rahi/rahi_abi.h` 绑定类组 v1-evolving 挂 R-ARB-3 仅消费。平级源文件（条款④）。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（R-ARB-3 执行形态落点核验 / VkPipelineCache 作用域） |

权衡工单候选：TW-VKP-1 绑定模型执行形态（R-ARB-3 落点，open 不预设，跨叶联动 rahi_abi.h/RAHI-4/VK-1，见 §9 VKP-1）。

## 1. 模块定位与边界

### 1.1 单一职责
VkPipeline 执行侧：shaderBytecode 消费（**只消费不编译**，父 §1.2）、pipeline layout/descriptor 布局创建、ShaderCompileFailed 失败映射、绑定模型执行形态（R-ARB-3 落点）。

### 1.2 做 / 不做
- **做**：SPIR-V 字节码消费（ARB-D11 已落定 2026-11-29 = GLSL + glslc 前端；编译管线仍归 Renderer/工具链侧，本叶边界不变）；VkPipeline/layout/renderPass 兼容性创建；绑定模型执行形态（descriptor set 直映 vs 自管绑定表——**R-ARB-3 open**，落定前按 v1-evolving 契约面登记，落点在本叶内部形态，不改拆分边界）；Pipeline 创建失败 → ShaderCompileFailed(含日志) 映射（父 §5 表）；CmdBindPipeline/CmdPushConstants 执行协作（**执行面在 VK-3，实体归本叶**；协作经 VK-1 门面分发——guardian 意见3，VK-3 不直连本叶）。
- **不做**：shader 编译管线（父 §1.2 边界裁剪）；fallback 粉红材质决策（Renderer）；绑定模型契约形态（rahi_abi.h v1-evolving 面归 RAHI-4/契约头）；shader 字节码缓存持久化（Renderer/着色器管线，schemaId 0x0004——VkPipelineCache 为执行优化 internal，见 §9 VKP-2）。

### 1.3 允许依赖 / 禁止依赖
- **允许**：VK-1（设备句柄——DeviceCtx 只读消费）；模块级 Core、Math。
- **禁止**：抽象面叶子头；VK-2/3/4/6（平级无依赖；VK-3 执行路径的协作仅经 VK-1 门面）；Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；**Profiler 一切符号（V-1）**；`vk*`/`Vk*` 符号出本目录（DEP-R04）；shader 源码编译/着色器缓存；对抽象面任何出边（条款①）。

### 1.4 裁剪预案
预估 >470 行：管线状态组装参数表数据化（blend/depth/topology→状态结构映射表）。叶内收拢，禁止叶间挪职责。

## 2. 对外公开 API 契约

> 线程约束：创建 [Game]（镜像 RAHI-2 CreatePipeline）；BindEntityResolve 执行协作 [Render]（经 VK-1 门面，由 VK-3 执行路径触发）。
> ABI 档位：接缝 internal；PipelineDesc 绑定类组 v1-evolving（R-ARB-3），其余 v1-frozen 消费。

```
// —— 经 VK-1 门面承接（IBackend Pipeline_* 落点）——
fn PipelineEntity_Create(PipelineDesc{shaderBytecode, formats, blend, depth, topology})
   -> Result<EntityRef>
   // SPIR-V 消费（不编译）→ layout/renderPass 兼容创建 → VkPipeline
   // 失败 → ShaderCompileFailed(0x0003 段, 含校验日志) 映射（父 §5 表）
fn PipelineEntity_Destroy(EntityRef)                       // 帧尾排空后经接缝到达
// —— 执行协作分发承接（VK-1 分发表登记路径；VK-3 经门面到达，不直连）——
fn BindEntity_Resolve(EntityRef) -> BackendPipelineHandle  // VK-3 Translate_CmdBindPipeline 消费
fn PushConstantsLayout_Get(EntityRef) -> LayoutSpec        // VK-3 CmdPushConstants 执行消费
// —— 绑定形态预留（R-ARB-3 open）——
fn BindShape_Register(shape)                               // 落定前占位接口；形态=§9 VKP-1
```

- 返回/错误：ShaderCompileFailed（含日志文本，调用方可驱动 Renderer 粉红 fallback——模块外）；InvalidBytecode。
- 线程约束：创建单 [Game]；Resolve 执行单 [Render]；EntityRef 发布后只读。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 实体 | 说明 | 约束 |
|---|---|---|
| VkPipeline / VkPipelineLayout / renderPass 兼容记录 | 实体记录 {handle, layout, 字节码摘要} | 实体归本叶；生命周期由 RAHI-2 驱动（帧尾排空销毁） |
| 字节码摘要 | 消费侧校验用（非法字节码早失败） | **不驻留字节码副本**（只消费） |
| 绑定形态占位 | BindShape（R-ARB-3 open） | v1-evolving；落定前仅登记，不实现直映/自管任一形态 |
| 状态组装参数表 | blend/depth/topology→Vulkan 状态映射（裁剪预案落点） | internal |

- **所有权**：VkPipeline 族实体归本叶；EntityRef 为纯数值。
- **禁止持有**：VK-3 命令池/CmdBuffer 指针（仅经门面被解析）；RAHI-4 录制状态指针；字节码长期副本（缓存持久化属 Renderer）。

## 4. 关键时序流程

### 4.1 初始化
无独立装配（DeviceCtx 消费；BindShape 占位注册）。

### 4.2 创建链路（父 §5 失败映射列）
```
门面 PipelineEntity_Create（RAHI-2 CreatePipeline 接缝下游）→ 字节码校验（摘要/魔数）
→ InvalidBytecode 早失败 | layout 创建 → renderPass 兼容性创建 → VkPipeline 组装（参数表）
→ 失败：ShaderCompileFailed 含日志上抛（Renderer fallback 粉红材质——模块外）
→ 成功：实体登记 + EntityRef 返回（RAHI-2 句柄表登记）
```

### 4.3 执行协作时序（guardian 意见3 路径）
```
[Render] VK-3 Translate_CmdBindPipeline(entityRef) → VK-1 门面协作分发 → 本叶 BindEntity_Resolve
→ BackendPipelineHandle 返回 VK-3 直译执行 → CmdPushConstants 同路径取 LayoutSpec
   // 本叶在执行期零录制状态、零直连 VK-3——纯解析服务
```

### 4.4 异步/销毁
无独立异步流（管线创建为 [Game] 同步；VkPipelineCache 异步编译收益归 VKP-2 权衡）。销毁：帧尾排空后经接缝到达 Entity_Destroy（VMA 无关，纯对象销毁）。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 管线创建失败（驱动校验） | ShaderCompileFailed(含日志) 上抛 | Renderer fallback 粉红管线（模块外）；Editor 面板告警 |
| 非法字节码 | InvalidBytecode 早失败（摘要校验） | 同上 |
| renderPass 兼容性不匹配 | 创建失败映射（兼容表校验） | 上层格式决策（帧图） |
| EntityRef 悬亡（Resolve 阶段） | DEBUG 断言（RAHI-2 引用集校验前置保障） | Release 返回空 handle + 告警 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| PipelineEntity_Create | 创建为装配/加载期路径，无帧预算硬线；目标 <5ms/管线（叶内目标） | 父 §5 |
| BindEntity_Resolve | O(1) 查表 + 门面中转（VKC-3 基线） | 帧路径 |
| VkPipelineCache | 命中率观测（作用域=§9 VKP-2） | — |

热点：Resolve 查表（每帧每管线绑定）。压测：失败映射含日志完整性；Create/Destroy 1000 次往返无泄漏。

## 7. 序列化/持久化规则
**无自有持久化**：shader 字节码缓存属 Renderer/着色器管线（schemaId 0x0004，ARB-D11 落定前不生效——父 §7）；VkPipelineCache 为执行侧 internal 优化产物，可丢弃重建，不构成兼容承诺（边界注记，与 Renderer 缓存无重叠）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | SPIR-V 消费→创建→Resolve→销毁全链路；layout/兼容表正确组装 |
| 边界 | 状态参数表全部组合（blend×depth×topology 抽样全覆盖）；PushConstants 恰达能力上限 |
| 异常 | 非法字节码早失败；创建失败日志完整性；悬亡 EntityRef 断言；resolve 期间销毁竞态防护 |
| 并发 | [Game] 创建与 [Render] Resolve 并发（EntityRef 发布后只读）；同帧多管线绑定 |
| 合规 | vk 符号 ⊆ backends/vulkan；**shader 编译/缓存持久化零实现扫描（父 §1.2/§7 边界）**；Profiler 符号零引用（V-1）；VK-3 零直连扫描 |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| VKP-1 | **R-ARB-3 执行形态落点（open，不预设结论）**：绑定模型执行形态——A=Vulkan descriptor set 直映 vs B=自管绑定表；影响本叶内部形态、VK-1 分发表条目、rahi_abi.h 绑定类组升档时机 | 跨叶联动：rahi_abi.h（绑定组 v1-evolving）、RAHI-4（CMD-1）、VK-1、Renderer 消费面 | 父详设 §9 R-ARB-3 延续；M3 前裁决 |
| VKP-2 | VkPipelineCache 作用域：per-device 单例 vs per-pipeline-family 分片；生命周期与热加载交互 | 叶内；边界注记与 Renderer 缓存（0x0004）无重叠 | 不预设结论 |
| VKP-3 | renderPass 兼容性表述简化：动态渲染（VK_KHR_dynamic_rendering）可用时的布局创建路径（能力依赖探测经 VK-1） | 跨叶联动：VK-1 探测面 | 不预设结论 |
