# VK-2 Vulkan 内存与资源实体（vk_resource）叶子详细设计

> 文档版本：v1.0　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§2.2（后端执行侧）、§3.1~§3.2（对齐/堆）、§3.3（持有执行）、§4.3（销毁后端段）、§5（OOM 行）、§8（对账）
> 拆分依据：[split_L2.md](split_L2.md) §3 VK-2（上位 [split_L1.md](split_L1.md) §3 RAHI-B1；条款①~⑤继承）　层内边集（权威）：{VK-2→VK-1}
> 行数预算：业务 C++ 预估 ~450 / 红线 500；**硬约束：行数逼近 500（预估 >470）时按 L1 裁剪预案机制叶内收拢（四类实体创建/销毁路径泛型化合并），禁止叶间挪职责**
> 契约头：接缝 `src/rahi/rahi_backend.h`（经 VK-1 门面承接）；公共 ABI `src/rahi/rahi_abi.h` 仅消费。平级源文件（条款④）。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（显存真实值采样口径——V-1 供给面 / 三堆退化映射） |

权衡工单候选：TW-VKR-1 显存真实值供给的采样口径（查询频率 vs 事件增量，跨叶联动 RAHI-7 STS-2，见 §9 VKR-2）。

## 1. 模块定位与边界

### 1.1 单一职责
GPU 实体账本执行侧：VMA 分配策略执行、Buffer/Texture/Sampler GPU 实体创建/销毁、显存占用真实值供给（**V-1 数据源：仅经接缝输出，RAHI-7 拉取聚合后上报 Profiler；本叶禁触 Profiler**）。

### 1.2 做 / 不做
- **做**：memoryClass→堆策略执行（DeviceLocal/UploadHostVisible/ReadbackHostVisible 三堆，父 §2.2 后端侧）；Buffer/Texture/Sampler GPU 实体创建（显存分配失败 → OutOfDeviceMemory 映射，**不主动驱逐**）；销毁执行（供抽象面帧尾安全队列排空后经接缝调用，MEM-R06 全链路后端段）；显存占用真实值与 memoryClass 分列经接缝输出（GpuStats 对账唯一后端供给点，V-1）；texelRowAlignment/非 4 对齐行距处理（父 §3.2 契约级，MoltenVK 特例）。
- **不做**：句柄语义（归 RAHI-2）；staging 复用策略（RAHI-5/VK-6）；任何账本决策（MEM-R07 归 Asset）；Pipeline 实体（VK-5）；命令池内存（VK-3）。

### 1.3 允许依赖 / 禁止依赖
- **允许**：VK-1（分配器实例、设备句柄——DeviceCtx 只读消费）；模块级 Core（MEM-R01 分配原语，**Tag=RAHI，R-ARB-6**）；Math。
- **禁止**：抽象面叶子头；VK-3/4/5/6（平级无依赖）；Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；**Profiler 一切符号（V-1）**；`vk*`/`Vk*` 符号出本目录（DEP-R04）；通用堆分配（MEM-R01）；显存预算决策；对抽象面任何出边（条款①）。

### 1.4 裁剪预案（硬约束登记）
预估 >470 行：四类实体创建/销毁路径泛型化合并（创建参数表 + 单一分配执行核）；**叶内收拢，禁止叶间挪职责**（不得把实体创建挪给 VK-6 或把账本挪给 VK-3）。

## 2. 对外公开 API 契约

> 线程约束：创建/销毁 [Game]（镜像 RAHI-2 标注）；VramActual 读 [Any] 安全。
> ABI 档位：接缝 internal；本叶无对外公共 API，全部经 VK-1 门面承接（IBackend Resource_* 条目）。

```
// —— 经 VK-1 门面承接（IBackend Resource_Create/Destroy 落点）——
fn Entity_CreateBuffer(BufferDesc) -> Result<EntityRef>     // 堆策略执行 + 分配
fn Entity_CreateTexture(TextureDesc) -> Result<EntityRef>   // 含行距处理；OOM → 映射
fn Entity_CreateSampler(SamplerDesc) -> Result<EntityRef>
fn Entity_Destroy(EntityRef)                                // MEM-R06 后端段：真实释放 + 账本减
   // 供抽象面 RAHI-2 SafeQueue_Drain 经接缝发起调用
fn Entity_AlignmentQuery(kind) -> AlignmentSpec             // texelRowAlignment 等（父 §3.2）
// —— V-1 供给面（仅经接缝输出；RAHI-7 拉取）——
fn VramActual() -> VramPerClass                             // 真实分列（GpuStats 对账唯一供给点）
```

- 返回/错误：OutOfDeviceMemory（不驱逐，上抛 RAHI-2 → Asset LRU 协作）、FormatUnsupported。
- 线程约束：实体创建/销毁单 [Game] 侧（镜像 RAHI-2 Drain 时序——FrameEnd [Render] 触发的销毁经接缝段，须与 [Game] 创建互斥由接缝上游串行化保证——口径=§9 VKR-3 注记）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 实体 | 说明 | 约束 |
|---|---|---|
| 三堆策略表 | memoryClass→VMA 用途/堆映射 | 装配期由 VK-1 分配器能力定稿；退化映射=§9 VKR-1 |
| GPU 实体记录 | {VkBuffer/VkImage/VkSampler, VMA 分配, memoryClass, bytes} | **GPU 实体唯一归 RAHI 持有（父 §3.3 持有执行）**；EntityRef 为纯数值 |
| 显存真实值账本 | 按 memoryClass 分列增量维护 | 采样口径=§9 VKR-2；禁触 Profiler（V-1） |
| 内存 | 实体记录表 | Tag=RAHI（R-ARB-6），经 VMA/Core 原语 |

- **所有权/生命周期**：实体生命周期由 RAHI-2 驱动（Create→Destroy→帧尾排空）；本叶仅执行，不决策。
- **禁止持有**：抽象面句柄表指针；VK-3/4/5/6 任何状态指针（平级零依赖）。

## 4. 关键时序流程

### 4.1 初始化
无独立装配（分配器实例由 VK-1 装配发布；本叶消费 DeviceCtx）。

### 4.2 创建链路
```
门面 Resource_CreateXxx → Desc 校验（格式/用法组合）→ 三堆策略选择 → VMA 分配执行
→ 失败：OutOfDeviceMemory 映射上抛（不驱逐）→ 成功：实体记录登记 + 账本增 → EntityRef 返回
```

### 4.3 销毁链路（MEM-R06 后端段）
```
抽象面 RAHI-2 SafeQueue_Drain（fence 已信号，触发归 RAHI-3）→ 接缝发起 → 门面 Entity_Destroy
→ 真实释放（VMA free + Vk 对象销毁）→ 账本减 → VramActual 更新（RAHI-7 下次拉取可见）
```

### 4.4 异步
无独立异步流（销毁由抽象面排空节拍驱动；上传 staging 分配归 VK-6）。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 显存分配失败 | OutOfDeviceMemory 上抛，**不主动驱逐** | Asset LRU 驱逐重试（模块外协作，父 §5） |
| 堆不支持（内存类型不足） | 三堆退化映射（§9 VKR-1） | 记账分列保持 memoryClass 语义 |
| 非 4 对齐行距（MoltenVK 特例） | AlignmentSpec 上抛 + 执行侧处理 | 不支持格式 → FormatUnsupported |
| 双重销毁/悬亡 EntityRef | DEBUG 断言（结构性错误） | Release no-op + 告警 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| 实体创建执行侧 | 与 RAHI-2 Create<2µs 预算协同（接缝段 ≤1µs 叶内目标） | 父 §6 |
| 销毁执行 | O(1)；Drain 批量段 O(项数) | MEM-R06 |
| VramActual | O(分列数) 增量维护，读 O(1) | — |

热点：VMA 分配/释放、账本增量。压测：1000 次 Create/Destroy 往返执行侧无泄漏；GpuStats 与真实 Vulkan 内存对账（§8 合规，联动 STS-2）。

## 7. 序列化/持久化规则
无持久化；VMA 统计快照为诊断日志 internal 产物。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 三 memoryClass 实体创建/销毁全链路；账本分列增减与 VramActual 一致 |
| 边界 | 恰达堆边界分配；非 4 对齐行距纹理（MoltenVK 特例）；三堆退化映射路径 |
| 异常 | OOM 注入 → 失败映射且账本不变；双重销毁断言；悬亡 EntityRef |
| 并发 | 创建（[Game]）与排空销毁（[Render] 触发段）串行化口径验证（VKR-3）；VramActual 并发读 |
| 合规 | vk 符号 ⊆ backends/vulkan；**Profiler 符号零引用（V-1——显存数据仅经接缝供给）**；通用堆分配零扫描（MEM-R01） |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| VKR-1 | 三堆→Vulkan 内存类型映射的退化策略（无独立堆/统一内存设备：分列语义保持 vs 合并上报） | 跨叶联动：RAHI-2 账本、RAHI-7 分列展示 | 不预设结论 |
| VKR-2 | 显存真实值采样口径：A=事件增量维护（本设计登记，O(1) 读）vs B=周期查询 VMA 统计 | 跨叶联动：RAHI-7 STS-2 对账窗口 | TW-VKR-1 权衡工单 |
| VKR-3 | 裁剪预案触发确认（预估 >470 行 → 四类实体路径泛型化）与销毁串行化口径的契约定稿（[Game] 创建 vs [Render] 排空触发的接缝段互斥归属） | 跨叶联动：RAHI-2 Drain、VK-1 门面 | 硬约束登记；串行化归属须定稿 |
