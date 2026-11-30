# RAHI-2 资源句柄与生命周期（resource）叶子详细设计

> 文档版本：v1.0　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§2.2、§3.1~§3.3、§4.3、§5（OOM/表耗尽/溢出三行）、§8
> 拆分依据：[split_L1.md](split_L1.md) §3 RAHI-2　层内边集（权威）：{RAHI-2→RAHI-1}
> 行数预算：业务 C++ 预估 ~450 / 红线 500（超限裁剪预案：四表泛型化收拢，见 §1.4；**逼近 500 禁止叶间挪职责**）
> 契约头：公共 ABI 唯一定义点 `src/rahi/rahi_abi.h`（v1-frozen 主体 + 绑定类组 v1-evolving 挂 R-ARB-3）；后端接缝 `src/rahi/rahi_backend.h`。本叶不重复定义任何公共 ABI 类型。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（帧尾安全队列数据/触发切分核验 / 引用集粒度） |

权衡工单候选：TW-RES-1 引用集登记粒度（per-CmdBuffer 集合 vs per-slot 位图，跨叶联动 RAHI-4，见 §9 RES-3）。

## 1. 模块定位与边界

### 1.1 单一职责
四类 GPU 资源句柄表族（Texture/Buffer/Pipeline/Sampler）Create/Destroy 全链路与代际失效（MEM-R04）；**帧尾安全队列数据所有权**（MEM-R06）；显存占用上报（MEM-R07 数据源侧 GpuBytes）。

### 1.2 做 / 不做
- **做**：四表 O(1) Create/Destroy（Create<2µs/Destroy<1µs 入队成本）；gen 递增立即失效；Null 句柄安全 + DEBUG 告警；表耗尽 → Null 句柄 + 告警；`{待销毁句柄, 关联 fence 槽位}` 入帧尾安全队列；GpuBytes（失效 → 0 + DEBUG 告警）；溢出（单帧 >4096，R-ARB-2 叶内参数）跨帧分批释放；录制引用集**登记数据接口**（校验执行归 RAHI-4）。
- **帧尾安全队列拆分归属**：队列**数据与释放执行**归本叶；排空**触发**归 RAHI-3 FrameEnd（单向边 RAHI-3→RAHI-2，无环，不申请拆分豁免）。
- **不做**：fence 信号判定（RAHI-3）；后端实体真实销毁 API 执行（经接缝下沉，本叶发起）；GPU 实体所有权以外任何语义；账本决策（MEM-R07 归 Asset）。

### 1.3 允许依赖 / 禁止依赖
- **允许**：RAHI-1（texelRowAlignment/minUniformOffsetAlignment 等对齐与能力值，§3.2）；模块级 Core（Arena/64B 对齐、分配原语）；Math；后端经 `rahi_backend.h` 接缝。
- **禁止**：Renderer/ECS/Asset/Scene/Physics/Editor/App 一切符号；除 RAHI-1 外的层内叶子头（**禁反向调 RAHI-3 fence 判定、禁直驱 RAHI-4**）；`vk*`/`Vk*` 符号（DEP-R04）；通用堆分配（MEM-R01）。

### 1.4 裁剪预案
预估 >470 行：四表合并为单一泛型表模板化收拢（split_L1 预案）；Destroy 分派与 Create 分派共用校验-分派表。**叶内收拢，禁止叶间挪职责**。

## 2. 对外公开 API 契约

> 线程标注：Create/Destroy `[Game]`（Owner=RAHI 主控线程）；GpuBytes `[Any]`；TryGet/RefSet `[Render]` 只读。
> ABI 档位：句柄类型与签名 v1-frozen（rahi_abi.h 唯一定义）；Desc 字段 v1-evolving（只增）。

```
// —— rahi_abi.h 唯一定义点摘录（父详设 §2.2，本叶承接实现）——
type TexHandle/BufHandle/PipeHandle/SamplerHandle = Handle<T>   // 8B {index, gen}；v1-frozen
fn CreateBuffer(RhiDevice*, BufferDesc{size,usage,memoryClass}) -> Result<BufHandle>     // [Game]
fn CreateTexture(RhiDevice*, TextureDesc{w,h,depth,format,usage,mips,samples}) -> Result<TexHandle>
fn CreatePipeline(RhiDevice*, PipelineDesc{…}) -> Result<PipeHandle>   // 绑定类组 v1-evolving【R-ARB-3】
fn CreateSampler(...) -> Result<SamplerHandle>
fn Destroy(RhiDevice*, 句柄)          // [Game]；gen 递增立即失效 + 入帧尾安全队列（MEM-R06）
fn GpuBytes(handle) -> u64            // [Any]；失效 → 0 + DEBUG 告警（MEM-R04 风格）
// —— 本叶 internal 消费面 ——
fn TryGet(handle) -> Entry*           // [Render] DEBUG 校验用；失效即 null（RAHI-4 消费）
fn RefSet_Track(cmdBufId, handle) / RefSet_Untrack(cmdBufId, handle)
                                      // 录制引用集登记（数据接口；断言执行在 RAHI-4）
fn SafeQueue_Enqueue(entry{handle, frameSlot})            // Destroy 内部调用
fn SafeQueue_Drain(signaledSlots: span<SlotId>) -> u32    // RAHI-3 FrameEnd 触发调用；
                                                          // 返回本帧释放数；仅对已信号槽位项执行
                                                          // 后端实体销毁（经接缝发起）+ 账本扣减
fn Occupancy_Snapshot() -> VramPerClass                   // RAHI-7 拉取（MEM-R07 数据源，§9 RES-4）
```

- memoryClass（v1-frozen）：DeviceLocal / UploadHostVisible / ReadbackHostVisible；堆选择 internal。
- 线程约束：表写操作单 [Game]；TryGet/GpuBytes/Occupancy 快照读须无锁安全（§9 RES-4）。
- 错误码：创建失败 0x0003 段（OutOfDeviceMemory 等，映射归后端）；Destroy 失效句柄 = no-op + DEBUG 告警。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 实体 | 说明 | 约束 |
|---|---|---|
| HandleTable<T> ×4 | Owner 内部 O(1) 索引直达；{index, gen}；池容量启动期配置（默认 8192/类） | Core Arena 64B 对齐；**MemTag=RAHI**（R-ARB-6 方案 A 注记） |
| 帧尾安全队列 | `{待销毁句柄, 关联 fence 槽位}` 链表 | 数据归本叶；溢出 >4096 分批（R-ARB-2 叶内参数，§9 RES-1） |
| 占用账本 | 按 memoryClass 分列的字节数 | GpuBytes/Occupancy 唯一口径；无自主预算决策 |
| 录制引用集 | cmdBufId → 引用句柄集合 | 数据归本叶；断言执行归 RAHI-4（§9 RES-3 粒度待权衡） |

- **所有权**：GPU 实体唯一归 RAHI 持有；上层句柄 = 弱引用；Destroy 后句柄立即失效、帧尾后实体释放（§3.3）。
- **禁止持有**：任何后端原生对象指针出 RAHI 边界（DEP-R04）；跨帧缓存已销毁句柄的 Entry 指针。

## 4. 关键时序流程

### 4.1 初始化（RAHI-1 装配钩子内）
四表构造（容量配置 + Arena 预留）→ 安全队列构造 → 占用账本清零。

### 4.2 创建链路
```
CreateXxx [Game]：Desc 校验（对齐值取自 RAHI-1 Caps）→ 接缝发起后端实体创建
→ 失败（OutOfDeviceMemory）→ Result 返回，不驱逐（Asset LRU 协作，§5）
→ 成功 → 表登记 {index, gen} → 账本增 → 返回句柄
```

### 4.3 销毁全链路（父 §4.3 MEM-R06）
```
Destroy [Game] → gen 递增（立即失效）→ SafeQueue_Enqueue({handle, 当前 frameSlot})
→ 后续帧 FrameEnd [Render]（RAHI-3）：SafeQueue_Drain(已信号槽位)
→ 对每项：接缝发起后端实体销毁 → 账本扣减 → 表槽位回收
DEBUG 契约：Destroy 后 TryGet 即失效；录制中销毁引用资源 = 违规断言（RAHI-4 执行，本叶供给数据）
```

### 4.4 排空触发与异步
排空**触发**归 RAHI-3（FrameEnd）；本叶不感知 fence 时序。无用户可见异步回调。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 显存分配失败（OutOfDeviceMemory） | CreateXxx 返回错误；**不主动驱逐**（账本归 Asset，MEM-R07） | Asset LRU 收到失败后驱逐重试（模块外协作） |
| 句柄表耗尽 | Null 句柄 + 告警 | 调用方决策（默认跳过渲染）；阈值面板可见（经 RAHI-7） |
| 帧尾队列溢出（单帧 >4096） | 跨帧分批释放 + 告警 | 防帧时间尖峰（关卡卸载）；参数=§9 RES-1 open |
| Destroy 已失效句柄 | no-op + DEBUG 告警 | 不崩溃、不重复释放 |
| GpuBytes 失效句柄 | 返回 0 + DEBUG 告警 | MEM-R04 风格 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| Create / Destroy | <2µs / <1µs（Destroy 为入队成本） | 父 §6 |
| TryGet / 账本增减 | O(1)；Drain O(本帧项数) | — |
| 热点 | TryGet（录制路径高频）、Drain（帧尾）、SafeQueue_Enqueue | — |

压测：1000 次 Create/Destroy 往返无句柄泄漏；关卡卸载风暴模拟（单帧 >4096 销毁）分批释放帧长尾达标；GpuStats 收敛（联动 RAHI-7）。

## 7. 序列化/持久化规则
无持久化（GPU 资源运行时实体）；句柄表统计为崩溃报告 internal 诊断产物。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 四类句柄 Create/Destroy/代际失效全链路；账本增减与 GpuBytes 一致 |
| 边界 | 表满 8192 耗尽路径；gen 回绕；安全队列恰好 4096 / 4097（分批触发）；Drain 部分槽位信号 |
| 异常 | OOM 注入 → 失败返回且账本不变；失效句柄 GpuBytes/TryGet/Destroy 三态；录制中销毁（供 RAHI-4 断言的数据正确性） |
| 并发 | [Game] 写与 [Any] GpuBytes/Occupancy 快照并发安全；Drain 与 Enqueue 不重叠断言（FrameEnd 单线程） |
| 合规 | vk 符号零扫描；通用堆分配零扫描（MEM-R01）；MemTag=RAHI 抽查（R-ARB-6） |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| RES-1 | **R-ARB-2 叶内落点（open，不预设结论）**：溢出阈值 4096 与分批释放节奏（每帧上限/优先级序） | 跨叶联动：RAHI-3（FrameEnd 排空节拍）、RAHI-4（风暴帧录制断言） | 参数级；父详设 §9 R-ARB-2 延续 |
| RES-2 | 裁剪预案触发条件量化（预估 >470 行 → 四表泛型化收拢）与泛型化后 RefSet 接口签名稳定性承诺 | 跨叶联动：RAHI-4 消费面 | 收拢仅叶内 |
| RES-3 | 引用集登记粒度：A=per-CmdBuffer 哈希集合（精确、略贵）vs B=per-slot 位图（O(1)、粗粒度） | 跨叶联动：RAHI-4 校验执行 | TW-RES-1 权衡工单 |
| RES-4 | GpuBytes/Occupancy 快照一致性口径：原子宽快照（偶发偏旧）vs 严格一致（加锁成本进 [Any] 面） | 跨叶联动：RAHI-7 对账（STS-2） | 不预设结论 |
