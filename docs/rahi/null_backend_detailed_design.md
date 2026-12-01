# RAHI-B2 Null 后端（backends/null）叶子详细设计

> 文档版本：v1.2（2026-12-01）　评审状态：**已冻结落卷（v1.2 修订经 guardian 闸门，M6-ARB-20261201 附修正裁决）**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 【v1.2 修订 2026-12-01 · M6-ARB-20261201】DEF-RAHI-1 决议方案 B（附修正）落卷：§2 `Swapchain_Images_Get` 条目由「空列表透传」改写为「1 枚稳定伪实体」（NB-3 字面口径废止，见 §9 追注）；伪实体 id=构造期从统一记账计数器取号（禁固定值，撞号缺陷修正裁决）；伪实体生命周期随后端实例，无独立注销面（teardown 经 `Resource_UnregisterBackbuffers` + `UnregisterImages` 全量注销覆盖；UE `FNullRHI` 占位对象后端自管口径同构对标）。
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§1.3（DEP-R05）、§2.1（RhiBackend.Null）、§5（Null 全保守行）、§8（Null 全 API 空跑）
> 拆分依据：[split_L1.md](split_L1.md) §3 RAHI-B2（后端实现叶子；后端边**仅经 `rahi_backend.h` 接缝单向进入，本叶对抽象面零出边**）
> 行数预算：业务 C++ 预估 ~150 / 红线 500（余量大；无裁剪预案需求）
> 契约头：后端接缝唯一 internal 定义点 `src/rahi/rahi_backend.h`——本叶**只允许实现此接口**（**接缝形态已定稿冻结，见 §2 注记**）；公共 ABI `src/rahi/rahi_abi.h`（v1-frozen 主体 + 绑定类组 v1-evolving 挂 R-ARB-3）仅消费。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（Null 下 GPU-R01 等待点退化语义 / 记账透传边界） |
| v1.1 决议回填 | — | 工单包⑦ 接缝冻结形态定稿确认（路线③，2026-11-28）：**NB-3 镜像同步义务按定稿形态确认**——单一权威=VK-1 精详（细粒度多接口分发）+ `rahi_backend.h` 冻结形态（images 经门面中转注册），本叶镜像面覆盖定稿形态全接口；同步义务维持登记为契约治理点（split_L1 §2 定稿注记同源） |

权衡工单候选：TW-NB-1 Null 下 fence/semaphore 语义精确定义（联动 RAHI-3，见 §9 NB-1）；NB-3 维持契约治理点登记（镜像义务按定稿形态确认）。

## 1. 模块定位与边界

### 1.1 单一职责
DEP-R05 全保守空跑后端：IBackend 全接口 no-op/最小实现，能力查询全 false，供无 GPU 环境（CI/服务器）编译运行与保守路径验证；句柄记账透传（供 RAHI-2 生命周期逻辑在 Null 后端下仍可全链路测试）。

### 1.2 做 / 不做
- **做**：IBackend 全接口空跑（DEP-R05）；能力查询全 false → 上层保守路径（C7）可编译运行；FrameBegin 等待点在 Null 下**立即通过**（GPU-R01 零阻塞退化语义，见 §9 NB-1）；Submit 立即完成（fence 立即信号候选语义）；实体创建/销毁的**记账透传**（返回成功 + 最小元数据，账本真实数据仍由 RAHI-2 管理）；失败码映射表空集（无 GPU 即无后端失败路径，防御断言）。
- **不做**：任何真实 GPU 行为；任何 Vulkan 符号（DEP-R04：即便在白名单目录内也不得引入）；Metal 预留分支（R-ARB-1）；任何记账决策（账本语义归 RAHI-2）。

### 1.3 允许依赖 / 禁止依赖
- **允许**：`rahi_backend.h` 接缝（唯一层内入边）；模块级 Core。
- **禁止**：Vulkan 一切符号；除接缝外的层内叶子头（RAHI-1~7 头文件零 include——后端零层内出边/抽象面零出边双向成立）；全部上层模块符号（Renderer/ECS/Asset/Scene/Physics/Editor/App）；**Profiler 一切符号（V-1）**；Math 之外的模块级依赖（Math 允许但预计不使用）。

### 1.4 裁剪预案
~150 行余量大；无需预案（登记：若 IBackend 形态扩张导致超 500，优先评估接口 no-op 宏表收拢，仍叶内）。

## 2. 对外公开 API 契约

> 线程约束：镜像 IBackend 接缝档位（internal）；本叶无对外公共 API——全部经接缝被 RAHI-1 Backend_Select 分发到达。
> ABI 档位：**IBackend 形态唯一权威 = vk_device 详设（VKD-1 已落定于 `rahi_backend.h`：细粒度多接口分发；images→backbuffer 登记定稿=Images_Get 列表经门面中转，VKS-1 路线③，2026-11-28）**；本叶为镜像实现，形态变更时本叶同步（**同步义务=NB-3，按定稿形态确认：镜像面覆盖定稿 IBackend 全接口——含 Swapchain_Images_Get 门面中转承接与 Pipeline/BindEntityResolve 协作分发条目的 no-op 镜像；镜像漂移 CI 检测维持登记**）。

```
// —— rahi_backend.h 接缝全实现（no-op/最小实现清单，逐项登记；形态=定稿冻结版）——
Backend_Init(授权窗口句柄, requiredFeatures) -> Result<void>   // 恒成功；features 全接受（保守）
Backend_QueryCaps() -> GpuCaps                // 全 false：{AsyncCompute=false, Timestamps=false,
                                              //  BC7=false, ASTC=false, …}；保守格式表最小集
Backend_CreateBuffer/Texture/Pipeline/Sampler(Desc) -> Result<BackendEntityRef{u64 id}>
                                              // 记账透传：恒成功 + 递增 id；不做任何分配
Backend_DestroyEntity(ref)                    // no-op；记账注销事件透传（RAHI-2 账本扣减触发）
Backend_QueueMap() -> QueueFamilyMap          // 三族→单虚拟队列，QueueAccess=Shared（§5.4 退化）
Backend_AcquireCmdBuffer / Submit / Present   // 全 no-op；Submit 立即完成；Present 恒成功
Backend_Swapchain_Images_Get(ref) -> span<EntityRef>   // 1 枚稳定伪实体（v1.2 修订，M6-ARB-
                                              //  20261201 方案 B：id=构造期统一记账计数器
                                              //  取号；同时满足 RegisterImages 非空校验与
                                              //  AcquireImage 恒 0 槽位索引面；原「空列表
                                              //  透传」条目废止，§9 NB-3 追注）
Backend_FrameBegin_Wait(slot)                 // 零阻塞立即通过（GPU-R01 退化，§9 NB-1）
Backend_FenceSignal(slot) / Semaphore_*       // 立即信号语义（NB-1 定义）
Backend_Timestamp_Read()                      // 恒 0（Timestamps=false 一致）
Backend_VramActual() -> VramPerClass          // 全 0（对账口径：RAHI-2 账本为唯一非零侧，
                                              //  Null 下 GpuStats 收敛验证基线）
```

- 返回/错误：全接口除 Init 外无失败路径；Init 恒成功（Null 不应失败——防御断言兜底）。
- 线程约束：镜像接缝调用方线程标注（[Game]/[Render]/[Any]）；本叶无自有线程。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 实体 | 说明 | 约束 |
|---|---|---|
| 能力全 false 表 | 静态常量 GpuCaps | 编译期定稿，与保守路径断言联动 |
| 伪实体 id 计数器 | u64 递增 | 仅记账透传；无实体驻留 |
| 虚拟队列/槽位标记 | Shared 单队列退化态 | 与 §5.4 上层无感知语义对齐 |

- **所有权**：本叶不拥有任何 GPU 实体（无实体）；BackendEntityRef 为纯数值 id，非指针——**禁止持有任何抽象面叶子状态指针**（零出边约束）。
- **生命周期**：随 RAHI-1 装配钩子构造/销毁；无独立生命周期。

## 4. 关键时序流程

### 4.1 初始化
RAHI-1 Backend_Select(Null) → Backend_Init（恒成功，全 features 接受）→ 能力表定稿 → RAHI-2/3/4/6 在全 false 能力下保守装配。

### 4.2 每帧主循环
```
FrameBegin → 零阻塞（NB-1）→ 录制全链路空跑（RAHI-4 分派→接缝 no-op）
→ Submit 立即完成（fence 立即信号）→ Present 恒成功
→ FrameEnd → RAHI-2 Drain（全部槽位视为已信号，NB-1 语义）→ 销毁执行 no-op + 注记账本
```

### 4.3 异步
无异步流（上传流在 Null 下：staging 拷贝可跳过或立即完成——口径=§9 NB-2）。

### 4.4 销毁
RAHI-1 编排：FlushIdle 立即返回 → 安全队列全量排空（no-op 销毁 + 账本清零验证）→ 后端实例销毁。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 全部后端失败码路径 | **结构性不可达**——DEBUG 断言兜底（触发即本叶缺陷） | 无降级需求（Null 即为降级终点） |
| requiredFeatures 含 Null 不支持概念 | 全接受（Null 无能力概念，保守路径由上层 Caps=false 决策） | DEP-R05 全保守 |
| 空跑期间上层违规（如等待真实 GPU 事件） | 断言暴露（测试价值所在） | — |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| 每帧空跑开销 | ≤10µs/帧（全 no-op 直通） | CI 吞吐目标 |
| 复杂度 | 全接口 O(1) 常数 | — |

压测：CI 全 API 空跑长跑零失败；与 Vulkan 后端同一测试集跑通（DEP-R05 编译运行验证）。

## 7. 序列化/持久化规则
无持久化；无诊断产物（能力表为编译期常量）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 全 API 空跑全链路（设备→资源→录制→提交→FrameEnd→销毁）；Caps 全 false 下 RAHI-1~7 保守路径编译运行 |
| 边界 | maxInFlightFrames=3 槽位环空跑；安全队列全量排空（全部槽位视为已信号）；账本透传增减配平 |
| 异常 | 结构性失败断言注入（验证防御兜底）；上层违规等待暴露 |
| 并发 | 镜像线程标注断言；空跑下 [Any] Query 面（GpuStats 收敛为 0 路径） |
| 合规 | **Vulkan 符号零扫描**（DEP-R04，即便白名单目录内）；抽象面叶子头零 include；Profiler 符号零引用（V-1）；**IBackend 镜像完整性扫描（NB-3：本叶实现接口集 == 定稿 IBackend 接口集，漂移 CI 报警）** |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| NB-1 | Null 下 fence/semaphore/Drain 语义精确定义：A=立即信号（全槽位视为已信号，FrameBegin 零阻塞——本设计登记）vs B=虚拟延迟（模拟 in-flight 时序以测上层排队逻辑） | 跨叶联动：RAHI-3（GPU-R01 等待点零阻塞）、RAHI-2（Drain 全量触发） | A 利于 CI 吞吐、B 利于时序覆盖；TW-NB-1 权衡工单 |
| NB-2 | 记账透传边界：A=Null 后端零账本（RAHI-2 账本唯一）vs B=镜像账本（供双账本对账测试） | 跨叶联动：RAHI-2（RES-4）、RAHI-7（STS-2 对账） | 不预设结论 |
| NB-3 | IBackend 形态变更同步义务机制（单一权威=VK-1 精详/`rahi_backend.h`；Null 镜像漂移的 CI 检测）——**按定稿形态确认（工单包⑦，路线③，2026-11-28）**：定稿形态=细粒度多接口分发（VKD-1）+ images 经门面中转注册（VKS-1 方案 A）；本叶镜像面覆盖定稿全接口（§2 已落 Swapchain_Images_Get 空列表透传镜像条目）；形态变更时同步义务与镜像漂移 CI 检测维持登记为契约治理点。**【v1.2 追注 · M6-ARB-20261201 废止决议】§2 原「空列表透传」字面口径废止——改为「1 枚稳定伪实体」（DEF-RAHI-1 方案 B 附修正裁决：方案 A 放宽 swapchain 校验驳回（破坏防御面）、方案 C 加注入点驳回（接缝冻结面扩权），方案 B 经裁决采纳并落卷本修订）；镜像漂移 CI 扫描口径同步由「空列表镜像」改为「1 枚稳定伪实体镜像」，防误报。另同批次 M6-EVO-20261201：IBackend 值序只增追加 `CmdRelease` 弃用归还原语（Abort 链路记账闭环），本叶镜像实现同步落地。** | 跨叶联动：VK-1（VKD-1 已落定）、RAHI-1（分发） | 登记为契约治理点（义务面已按定稿形态固化） |
