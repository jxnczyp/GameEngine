# VK-6 Vulkan 上传执行（vk_upload）叶子详细设计

> 文档版本：v1.0　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§2.4（后端执行侧）、§3.1（上传批次执行侧）、§4.2（上传并行流后端段）、§6（吞吐预算/风险点②）、§8（上传后端项）
> 拆分依据：[split_L2.md](split_L2.md) §3 VK-6（上位 [split_L1.md](split_L1.md) §3 RAHI-B1；条款①~⑤继承）　层内边集（权威）：{VK-6→VK-1, **VK-6→VK-3（后端内唯一平级边**：上传 Copy 录制复用命令执行面，避免命令逻辑复制两份）}
> 行数预算：业务 C++ 预估 ~320 / 红线 500（超限裁剪预案：staging 分块与 Copy 录制执行合并收拢，见 §1.4）
> 契约头：接缝 `src/rahi/rahi_backend.h`（经 VK-1 门面承接）；公共 ABI `src/rahi/rahi_abi.h` 仅消费。平级源文件（条款④）。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（VK-6→VK-3 唯一平级边核验 / 行距对齐实现路径） |

权衡工单候选：TW-VKU-1 行距对齐执行的实现路径（CPU 重排 vs 后端特性支持，性能权衡，见 §9 VKU-2）。

## 1. 模块定位与边界

### 1.1 单一职责
上传并行流执行侧：staging 分块分配与复用执行、Copy 命令录制、Transfer 队列执行（GPU-R05/GPU-R02 后端段）。

### 1.2 做 / 不做
- **做**：host-visible staging 分块分配与按块复用执行（**staging 内存 Tag=RAHI，R-ARB-6**）；CopyBuffer/CopyTexture 录制执行（含行距对齐执行，能力值经 RAHI-1 下沉）；Transfer 队列提交执行与 Graphics semaphore 衔接执行（GPU-R02）；单块 ≤16MB 拆分的执行侧承载；上传吞吐 ≥1GB/s 预算执行侧（M1 基准）。
- **不做**：拆分**决策**与票据/取消/回调语义（抽象面 RAHI-5——16MB 阈值判定在 RAHI-5，本叶仅承载拆分后的块执行）；上传归因（Asset 回调包装层）；解码/格式转换（Asset）；staging 块池容量决策（参数与 RAHI-5 UPL-2 单一定义源对齐，执行侧只消费）。

### 1.3 允许依赖 / 禁止依赖
- **允许**：VK-1（分配器/设备——DeviceCtx 只读消费）；**VK-3（Copy 录制与 Transfer 提交执行面——后端内唯一平级边）**；模块级 Core、Math。
- **禁止**：抽象面叶子头；VK-2/4/5（平级无依赖）；Asset/Renderer/ECS/Scene/Physics/Editor/App 一切符号（Asset→RAHI 为 DAG 上层边，本叶禁反向）；**Profiler 一切符号（V-1）**；`vk*`/`Vk*` 符号出本目录（DEP-R04）；回调内缓存 staging 指针语义的任何配合实现（父 §3.3 回调即失权）；对抽象面任何出边（条款①）。

### 1.4 裁剪预案
预估 >470 行：staging 分块执行与 Copy 录制执行合并为单一分块-执行核。叶内收拢，禁止叶间挪职责（Copy 录制不得自研直译、必须经 VK-3 执行面）。

## 2. 对外公开 API 契约

> 线程约束：staging 装配 [Game]（镜像 RAHI-5 入队段）；Transfer 提交执行经 VK-3 执行面时序（镜像 TransferFace 适配段）。
> ABI 档位：接缝 internal；本叶无对外公共 API，全部经 VK-1 门面承接。

```
// —— 经 VK-1 门面承接（IBackend Upload_* 落点）——
fn Staging_AcquireBlock(size) -> StagingBlock       // host-visible 分块分配执行；复用优先
fn Staging_ReleaseBlock(StagingBlock)               // 复用池归还（回调后即失权语义的执行侧）
fn CopyRecord_Execute(dst: EntityRef, blocks, mipsRange, rowAlignment)
   // CopyBuffer/CopyTexture 录制执行——经 VK-3 执行面（唯一平级边）；行距对齐执行内嵌
fn TransferSubmit_Execute(cb, graphicsSem) -> Result<void>
   // Transfer 队列提交执行 + Graphics semaphore 衔接执行（GPU-R02）
```

- 返回/错误：StagingExhausted（池耗尽——执行侧不扩容决策，参数归 RAHI-5 UPL-2）、MappingFailed。
- 线程约束：Staging_Acquire 单 [Game]；CopyRecord/TransferSubmit 经 VK-3 执行面（[Render] 适配段）；DEBUG 断言跨线程。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 实体 | 说明 | 约束 |
|---|---|---|
| staging 块池 | host-visible 分块按块复用；64B 对齐（Core Arena） | **Tag=RAHI**（R-ARB-6）；容量参数单一定义源=RAHI-5 UPL-2（本叶只消费） |
| 拷贝批次执行记录 | {dst EntityRef, blocks, mips, rowAlignment} | 会话级；提交后释放；载荷内存 Tag 遵循调用方（RAHI-5 侧语义） |
| semaphore 衔接标记 | Transfer→Graphics 依赖（GPU-R02） | 退化 Shared 队列时经 VK-3 no-op 执行 |

- **所有权**：staging 块池归本叶；Copy 命令录制归 VK-3 执行面（本叶不持有命令池）。
- **禁止持有**：回调上下文指针（回调即失权——不配合任何缓存语义）；VK-2/4/5 状态指针；dst 后端实体裸指针（仅 EntityRef，分配执行经 VK-2？——**否**：dst 实体已由 VK-2 创建，本叶仅以 EntityRef 经 VK-3 面引用，不直连 VK-2）。

## 4. 关键时序流程

### 4.1 初始化
staging 块池构造（容量参数消费自 RAHI-5 UPL-2 下沉值）→ 复用池预热。

### 4.2 上传并行流执行（父 §4.2 后端段，GPU-R05/GPU-R02）
```
[Game] RAHI-5 拆分决策后的分块 → 门面 Staging_AcquireBlock × n → 载荷写入（memcpy 执行）
→ [Render 适配段] CopyRecord_Execute（经 VK-3 执行面录制 Copy；行距对齐执行）
→ TransferSubmit_Execute（VK-3 提交面）→ Graphics semaphore 衔接（GPU-R02）
→ 上游 RAHI-5 完成回调 [Game]（本叶无回调参与；staging 块归还=Staging_ReleaseBlock）
```

### 4.3 异步
上传为独立并行流（[Game] 装配 → Transfer 执行）；本叶不引入新线程；吞吐预算 ≥1GB/s 执行侧满足。

### 4.4 销毁
teardown：在途 Transfer 提交排空（RAHI-1 编排 FlushIdle 之后）→ staging 块池销毁（复用无泄漏验证）。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| staging 池耗尽 | StagingExhausted 上抛（不自主扩容） | RAHI-5 侧批次排队/告警（参数归 UPL-2） |
| 映射失败（host-visible） | MappingFailed 上抛 | 无降级（结构性环境错误） |
| 行距非 4 对齐 | 执行侧处理（路径=§9 VKU-2） | 不支持格式 → 上抛 RAHI-2 AlignmentSpec 侧拒绝 |
| Transfer 提交失败（DeviceLost） | 经 VK-3 失败映射上抛 | 隔离帧（RAHI-3/4 链路） |
| dst 实体提交前销毁 | RAHI-5 侧校验前置；本叶防御断言 | 不写悬亡实体 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| 上传吞吐执行侧 | ≥1GB/s（设备本地，M1 基准） | GPU-R05 |
| staging 复用 | 复用命中率观测（观测面联动 RAHI-7 决策） | 父 §6 |
| CopyRecord/TransferSubmit | O(块数) | — |

热点：载荷 memcpy、staging 块取还、行距对齐执行。压测：1GB 数据集吞吐基准进回归（执行侧）；16MB 边界拆分执行正确性；staging 复用无泄漏。

## 7. 序列化/持久化规则
无持久化；staging 池为会话级运行时实体；拷贝批次记录不落盘。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Buffer/Texture 上传执行全链路；staging 复用命中路径；GPU-R02 衔接执行验证 |
| 边界 | 恰 16MB 块执行（执行侧承载验证）；行距非 4 对齐纹理（MoltenVK 特例执行侧）；复用池满载 |
| 异常 | 池耗尽上抛；DeviceLost 注入经 VK-3 链路；dst 提交前销毁防御断言 |
| 并发 | [Game] staging 写与 [Render] Copy 录制段流水无竞态；与 VK-3 执行面并发消费 |
| 合规 | vk 符号 ⊆ backends/vulkan；**Profiler 符号零引用（V-1）**；VK-2/4/5 零 include 扫描；回调缓存语义零配合实现扫描（父 §3.3） |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| VKU-1 | staging 块池容量/水位参数：执行侧消费定义源位置（RAHI-5 UPL-2 单一定义源 vs 接缝参数下发） | 跨叶联动：RAHI-5（UPL-2）、VK-1 接缝形态 | 两侧参数须同源；登记定稿点 |
| VKU-2 | 行距对齐执行实现路径：A=CPU 重排（通用、带宽成本）vs B=后端线性纹理特性（快、可用性依赖） | 叶内；性能权衡（M1 基准） | TW-VKU-1 权衡工单；不预设结论 |
| VKU-3 | Transfer 提交与 Graphics semaphore 衔接的失败重试边界（衔接失败是否整批次重录，联动 VK-3/RAHI-4） | 跨叶联动：VK-3、RAHI-4、RAHI-5 | 不预设结论 |
