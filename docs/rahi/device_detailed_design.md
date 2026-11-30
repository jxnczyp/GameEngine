# RAHI-1 设备与能力（device）叶子详细设计

> 文档版本：v1.2（2026-11-29 架构收口修订批：§4.4 销毁序 RAHI 收口确认义务显式化（GPU 工作完成确认点 + 延迟销毁队列零残留收口证明 + DeviceLost 短路路径），权威节 = renderer/lifecycle §4.5；**用户直接授权修订批，待 guardian 事后复核**；v1.1 = 2026-11-28 批次 2 回填 TW-DEV-1/2）　评审状态：**已冻结落卷 2026-11-29**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§2.1、§2.8、§4.1、§4.4、§5（requiredFeature/设备丢失行）、§5.4、§8
> 拆分依据：[split_L1.md](split_L1.md) §3 RAHI-1　层内边集（权威）：本叶**无层内出边**（纯输入侧，被 RAHI-2/3/4/6 消费）
> 行数预算：业务 C++ 预估 ~350 / 红线 500（超限裁剪预案：Desc 校验与后端分发合并为单一校验-分发表，见 §1.4）
> 契约头：公共 ABI 唯一定义点 `src/rahi/rahi_abi.h`（v1-frozen 主体 + 绑定类组 v1-evolving 挂 R-ARB-3）；后端接缝唯一internal 定义点 `src/rahi/rahi_backend.h`。本叶不重复定义任何公共 ABI 类型。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（依赖方向 / 钩子装配机制 / Profiler 勘误确认） |
| 回填 | 登记备查 | 批次 2 叶子评审（2026-11-28）：TW-DEV-1 装配机制（钩子注册）**登记备查**——推荐方案 A 维持现有边集不变（§9 DEV-1 标注）；TW-DEV-2 勘误**落文档**：split_L1 §3 RAHI-1 依赖行"Profiler（可选）"改为禁触（V-1 口径，模块级 →Profiler 边不变、唯一出口 RAHI-7）；TW-VKD-1/TW-VKS-1 接缝冻结属工单包 2 待人工，不触碰 |

权衡工单候选（提交 guardian 收集）：
- TW-DEV-1：装配钩子机制 vs 模块聚合根直构（见 §4.1 与 §9 DEV-1，跨叶联动 RAHI-2/3/4/5/6）——**登记备查（2026-11-28）：推荐钩子注册机制（方案 A）维持边集，作为本叶装配机制的工作基线推进；后续若实测推翻再提请权衡收口**。
- TW-DEV-2：split_L1 §3 RAHI-1 依赖列含"Profiler（可选）"，与 V-1 收敛口径（模块级 →Profiler 显式边唯一出口 = RAHI-7）冲突——**勘误已落文档（2026-11-28）**：本叶禁触 Profiler，split_L1 §3 依赖行已修正；不改边集，仅禁令收紧。

## 1. 模块定位与边界

### 1.1 单一职责
设备生命周期一次性编排：CreateDevice/DestroyDevice/QueryCaps、能力探测与 requiredFeatures 校验、队列族选择与移动端退化合并（父 §5.4）、RhiBackend 后端选择分发、各子块内部状态的构造触发。

### 1.2 做 / 不做
- **做**：DeviceDesc 校验（maxInFlightFrames ∈ {2,3}，越界 → InvalidParam）；实例级能力查询；required 缺失 → NotSupported（Renderer 降级路径触发源）；QueueAccess=Shared 退化合并（上层契约不变）；装配钩子按序触发（句柄表/帧槽环/上传队列/安全队列/交换链构造）；初始化 <300ms 预算满足；DestroyDevice 的 THR-R09 排空编排。
- **不做**：每帧任何动作（稳态路径零占用）；资源/命令/上传/交换链运行态逻辑（各归 RAHI-2/4/5/6）；PlatformWindow 原语获取**执行**（经接缝下沉后端，本叶仅转发 Core 授权 OpaqueHandle——授权名单限定 backends 子层可用，engine_rules.yaml）；绑定模型形态（R-ARB-3）。

### 1.3 允许依赖 / 禁止依赖
- **允许**：`rahi_abi.h`（消费）、`rahi_backend.h`（接缝调用）、模块级 Core（授权句柄传递、告警）、Math；层内：无出边（被 2/3/4/6 单向消费）。
- **禁止**：Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号（DEP-R02 banned_edges）；`vk*`/`Vk*` 符号与 `#include <vulkan>`（DEP-R04，抽象面零 Vulkan 符号）；**Profiler 一切符号**（V-1 收敛口径，TW-DEV-2 勘误已落 split_L1 §3 依赖行，2026-11-28）；Core.PlatformWindow.GetNativeHandle **直接调用**（仅转发授权句柄）；RAHI-2/3/4/5/6/7 的头文件 include（防反向边）。

### 1.4 裁剪预案
预估 >470 行时：Desc 校验规则表数据化 + 后端分发合并为单一校验-分发表；**叶内收拢，禁止叶间挪职责**。

## 2. 对外公开 API 契约

> 线程标注：Create/DestroyDevice `[Game]`（与主控同步点对齐）；QueryCaps `[Any]`。
> ABI 档位：本节签名 v1-frozen，于 `rahi_abi.h` 唯一定义，本叶为实现侧；DeviceDesc 字段 v1-evolving（只增）。

```
// —— rahi_abi.h 唯一定义点摘录（父详设 §2.1，本叶承接实现）——
type DeviceDesc { backend: RhiBackend; platformWindow: Core::授权 OpaqueHandle;
                  maxInFlightFrames: u32 = 2 {2,3}; enableDebugLabels: bool;
                  requiredFeatures/optionalFeatures: span<GpuFeature> }
enum RhiBackend : u8 { Vulkan, Null }        // v1-frozen；Metal = R-ARB-1 预留（见 §9 DEV-4 注记）
fn CreateDevice(DeviceDesc) -> Result<RhiDevice*>      // [Game]；错误码 0x0003_xxxx 段
fn DestroyDevice(RhiDevice*)                           // [Game]；内部按 THR-R09 序排空后销毁
fn QueryCaps(RhiDevice*) -> GpuCaps                    // [Any]；{maxTextureSize, 格式表,
                                                       //  queueFamilies(退化合并后), timestampPeriod, …}
// —— rahi_backend.h 接缝侧（internal 档位；接口形态唯一权威 = vk_device 详设 VKD-1）——
fn Backend_Select(RhiBackend) -> IBackend*             // 后端选择分发，唯一决策点
// —— 本叶 internal（装配钩子，子叶→本叶方向注册，保持边集 {2→1,3→1,4→1,6→1} 单向）——
fn LeafHook_Register(stage, hook: fn(AssembleCtx)) -> Result<void>
   // stage ∈ {Resource, FrameSync, Command, Upload, Swapchain}；AssembleCtx 携带 Caps/QueueMap 快照
```

- 返回/错误：NotSupported（required 缺失/后端不可用）、InvalidParam（Desc 越界）、DeviceLost（实例级失败映射，0x0003 段）。
- 线程约束：Create/DestroyDevice 单 [Game] 线程；DEBUG 断言并发调用。QueryCaps 无锁只读快照。
- ABI 稳定标记：Create/Destroy/QueryCaps 签名 v1-frozen；AssembleCtx 字段 v1-evolving（internal 档位，不构成兼容承诺）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 实体 | 说明 | 所有权/生命周期 |
|---|---|---|
| GpuCaps | 能力只读快照（探测一次，装配期定稿） | 归本叶；QueryCaps 返回值语义（拷贝 vs 引用）= §9 DEV-2 |
| QueueFamilyMap | 三族→物理队列映射 + QueueAccess 结果 | 归本叶；供 RAHI-3/4 消费（经 AssembleCtx 下发） |
| IBackend* | 后端实例（接缝持有） | 归本叶创建/销毁；抽象面其余叶子经接缝触达，禁止直接持有 |
| 装配钩子表 | stage→hook 有序表 | 归本叶；hook 由子叶注册（RAHI-2/3/4/5/6→本叶单向）——**装配机制基线 = 钩子注册（TW-DEV-1 登记备查，2026-11-28）** |
| RhiDevice* | 模块自有不透明接口对象 | API-R01 定性（非内部实现对象，静态扫描豁免）；禁止任何非 RAHI 生命周期管理 |

- **禁止持有**：后端原生对象指针出接缝（DEP-R04）；子叶内部状态指针（本叶只见钩子与 Caps 快照）。
- MemTag：本叶自有内存记 `Tag=RAHI`（R-ARB-6 方案 A，2026-11-28 已决议，走 Core 分配原语 MEM-R01）。

## 4. 关键时序流程

### 4.1 初始化（父 §4.1 编排）
```
CreateDevice：Desc 校验（越界→InvalidParam）→ Backend_Select（R-ARB-1：仅 Vulkan/Null 两分支）
→ 接缝实例级能力探测 → requiredFeatures 校验（缺失→NotSupported，Renderer 降级触发源）
→ 队列族选择 + 退化合并（Shared → QueueMap 定稿）→ Caps 快照冻结
→ 装配钩子依序触发：Resource(句柄表/安全队列) → FrameSync(帧槽环) → Command(命令池)
   → Upload(上传队列) → Swapchain(初始创建；SurfaceLost → Result 返回、Renderer 重试循环)
→ 返回 RhiDevice*；等待点：无（同步完成）；预算 <300ms（冷启动）
```

### 4.2 更新
无每帧动作（§1.2 禁令，稳态路径零占用）。

### 4.3 异步
无（装配期全同步；能力探测不引入后台线程）。

### 4.4 销毁（父 §4.4 THR-R09 GPU 段编排；v1.2 修订——RAHI 侧收口确认义务显式化，跨模块统一时序权威 = renderer/lifecycle §4.5）
```
DestroyDevice：钩子逆序 teardown 触发（Swapchain → Upload → Command → FrameSync）
→ FrameSync 钩子内 FlushIdle（全量 fence 等待——**GPU 工作全部完成确认点**）
→ Resource 钩子内安全队列全量排空（**延迟销毁队列收口确认：队列零残留 = 收口证明**；
  排空前已入队的销毁项含 Asset 预关停段（GPU 资产退役）与 Renderer 段（自有资源+池化释放）
  全部条目——统一时序步 4~6，本叶只执行排空与确认，不做归属判定）
→ Swapchain 销毁 → 后端实例销毁（接缝）→ 句柄表残留检查（残留 = Error + 泄漏告警）
→ 设备丢失态（关停前 DeviceLost）：上述 GPU 侧动作以 DeviceLost 短路返回（账面注销
  保留，无 destroy 可执行）→ 走统一时序步 7 短路清理路径（lifecycle §4.5 矩阵）
```

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| requiredFeature 缺失 | CreateDevice → NotSupported（含缺失项具名报告） | Renderer 切保守管线（C7 方向，模块外）；Null 后端全保守 |
| maxInFlightFrames 越界 | InvalidParam | 不进入装配 |
| 后端实例/设备创建失败 | 0x0003 段映射（DeviceLost/NotSupported） | 返回错误，无部分状态外泄 |
| 装配中途失败（钩子段） | 逆序回滚已触发钩子的 teardown → 销毁后端实例 → 返回错误 | 保证无半装配 RhiDevice 外泄 |
| 初始 swapchain SurfaceLost | Result 返回原始失败（处置策略归 RAHI-6/Renderer 重试） | 不在本叶重试 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| CreateDevice 冷启动 | <300ms（叶内分配：后端探测 ≤200ms、钩子装配 ≤80ms、校验 ≤20ms，叶内目标） | 父 §4.1 |
| QueryCaps | O(1) 只读快照 | [Any] 面 |
| 稳态帧路径占用 | **0**（禁令保障） | 父 §1.2 |

热点：装配钩子依序触发（一次性）。压测指标：CI 全后端（Vulkan/Null）冷启动预算回归；装配失败回滚 100 次无残留泄漏。

## 7. 序列化/持久化规则
无持久化。GpuFeature/GpuCaps 枚举值 v1-frozen；能力探测结果可写诊断日志，不构成兼容承诺（父 §7）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 三族物理队列全独立映射；Null 后端直通装配；Caps 快照冻结后不可变 |
| 边界 | maxInFlightFrames∈{2,3} 合法 / {1,4} 越界；optionalFeatures 缺失不阻塞；钩子 stage 缺注册 → InvalidParam |
| 异常 | required 缺失 → NotSupported 具名；后端选择失败；钩子装配中途失败逆序回滚无残留 |
| 并发 | Create/DestroyDevice 并发调用 DEBUG 断言；QueryCaps 与 DestroyDevice 并发 → 快照安全 |
| 合规 | vk 符号零扫描（DEP-R04）；Profiler 符号零引用（TW-DEV-2 勘误落档验证）；PlatformWindow 直调零扫描；banned_edges 扫描 |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| DEV-1 | 装配机制：A=子叶向本叶注册 Init/Teardown 钩子、本叶按序触发（本设计采纳，保持边集单向）vs B=模块聚合根（非叶子装配层）直调子叶 Init | 跨叶联动：RAHI-2/3/4/5/6（钩子实现方） | **登记备查（2026-11-28 批次 2 叶子评审 TW-DEV-1）：推荐方案 A（钩子注册）维持现有边集不变**——A 不引入 1→X 反向 include（2/3/4/5/6→1 注册方向均为既有边集内单向），B 引入非叶子装配代码不采纳；作为装配机制工作基线推进，后续若实测推翻再提请权衡收口 |
| DEV-2 | QueryCaps 返回语义：值拷贝（无锁零成本扩散）vs 只读引用（调用方禁存） | 叶内；联动 RAHI-3/4 消费面 | 低风险，叶内可定，登记备查 |
| DEV-3 | 队列族退化合并的探测兜底（探测返回异常族数时的最小可用映射） | 叶内；联动 VK-1 执行映射（VKD-4） | 不预设结论 |
| DEV-4 | R-ARB-1（Metal）注记：本叶 Backend_Select 仅两分支、不设 Metal 残桩；立项时增分支 + 新后端叶子进后端拆分层 | split_L1 §3 预留位 | 维持预留，不重开 |
| DEV-5 | （模块外联动，登记不裁决）requiredFeature 缺失 → Renderer 保守管线降级矩阵的维护责任 | Renderer 详设域 | RAHI 侧仅保证 NotSupported 具名报告 |
