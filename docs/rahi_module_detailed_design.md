# RAHI 模块详细设计（渲染硬件抽象层）

> 文档版本：v1.1（2026-11-27）　评审状态：**通过**（架构收口官 R2 复审，2026-11-27）
> 【叶子层冻结落卷 2026-11-29】14 叶全部冻结，模块进入拆分后冻结态
> 上位文档：[03 宪法](03_constitution.md)（GPU-R01~R06、DEP-R04/R05）· [04 运行时模型](04_memory_thread_gpu.md) §3 · [01 模块DAG](01_modules_dag.md)
> 公共类型引用：Handle/Result/错误码（[Core 详设](core_module_detailed_design.md)）。
> 本模块是全引擎**唯一**允许出现 Vulkan 原生符号的位置（DEP-R04）。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | 不通过 | P1×2（授权名单机读缺失 / staging MemTag 越权拍板）+ P2×6 |
| R2 | **通过** | P1 落实（YAML 授权名单 + R-ARB-6 工单），P2 全部清理；3 条非阻塞勘误已并入正文 |

---

## 1. 模块定位与边界

### 1.1 单一职责
把 Vulkan（及未来 Metal 原生兜底后端）封装为**与后端无关的命令式 GPU API**：逻辑设备、交换链、命令录制、GPU 资源句柄、上传队列、同步原语、能力查询。RAHI 是"无游戏知识的 GPU 硬件驱动层"——它理解 Buffer/Texture/Pipeline，不理解 Mesh/材质/Pass。

### 1.2 明确不做什么（边界裁剪）
- 不做帧图、剔除、材质系统（Renderer 的职责，DEP-R02）；
- 不做资源解码/格式转换（Asset 职责；RAHI 只接收已解码的字节块）；
- 不做自动屏障推理的**策略**层（屏障自动推导在 FrameGraph；RAHI 只提供显式屏障 API 与必要内置屏障——present/upload 固定点，GPU-R03）;
- 不做 GPU 内存预算决策（账本归 Asset，MEM-R07；RAHI 只上报占用）；
- 不做多 GPU/多窗口高级策略（单设备 + 主交换链；多窗口属扩展点 R-ARB-4）；
- 不做 shader 编译管线（只消费已编译的字节码/IR，语言决策挂 ARB-D11）。

### 1.3 依赖上下（对照 DAG）
- **本模块依赖**：Core、Math（`RAHI → [Core, Math]`）；
- **允许依赖本模块**：Asset、Renderer、App（Scene/Physics/ECS **不允许**）；
- **禁止的跨模块调用**：RAHI 调用 Renderer/ECS/Asset/Scene/Physics/Editor/App（banned_edges）；Vulkan 符号仅限 `src/rahi/backends/vulkan/`（DEP-R04 [AUTO]）；Null 后端必须可编译（DEP-R05 [AUTO]）。

---

## 2. 对外 API 契约

> 线程标注：录制类接口 `[Render]`（M3 前允许 [Game] 合并运行，ARB-D08）；资源管理类 `[Game]`（与主控同步点对齐）；查询类 `[Any]`。
> 指针定性（API-R01；02 文档 §5 X09 定性）：`RhiDevice*`/`CmdBuffer*` 为**模块自有不透明接口对象**（非内部实现对象），由 CreateDevice/AcquireCmdBuffer 合法返回——该定性供静态扫描豁免误报，禁止对其做任何非 RAHI 生命周期管理。
> ABI 档位：句柄类型/枚举值/命令录制签名 **v1-frozen**；Desc 结构字段 v1-evolving（只增）。

### 2.1 设备与初始化（v1-frozen）

```
enum RhiBackend : u8 { Vulkan, Null }                     // v1-frozen；Metal 原生兜底 = R-ARB-1 预留
type DeviceDesc {
  backend: RhiBackend
  platformWindow: Core::授权 OpaqueHandle                  // 来自 Core PlatformWindow（授权名单内）
  maxInFlightFrames: u32 = 2                               // GPU-R01：允许 {2,3}，越界值 → Result InvalidParam
  enableDebugLabels: bool = DEBUG 构建默认 true
  requiredFeatures / optionalFeatures: span<GpuFeature>    // 能力声明；required 缺失 → 启动失败
}
fn CreateDevice(DeviceDesc) -> Result<RhiDevice*>          // [Game]；失败码 0x0003_xxxx RAHI 段
fn DestroyDevice(RhiDevice*)                               // [Game]；内部按 THR-R09 序排空后销毁
fn QueryCaps(RhiDevice*) -> GpuCaps                        // [Any]；{maxTextureSize, 支持的格式表,
                                                           //  queueFamilies(退化合并后), timestampPeriod, …}
GpuFeature 枚举（v1-frozen）：{ AsyncCompute, Timestamps, BC7, ASTC, RayTracingQuery(预留), … }
```

### 2.2 GPU 资源句柄（v1-frozen；MEM-R04 语义）

```
type TexHandle = Handle<Texture>          // 8B {index, gen}
type BufHandle = Handle<Buffer>
type PipeHandle = Handle<Pipeline>
type SamplerHandle = Handle<Sampler>
fn CreateBuffer(RhiDevice*, BufferDesc{size, usage, memoryClass}) -> Result<BufHandle>     // [Game]
fn CreateTexture(RhiDevice*, TextureDesc{w,h,depth,format,usage,mips,samples}) -> Result<TexHandle>  // [Game]
fn CreatePipeline(RhiDevice*, PipelineDesc{shaderBytecode, formats, blend, depth, topology}) -> Result<PipeHandle>  // [Game]
fn CreateSampler(...) -> Result<SamplerHandle>                                             // [Game]
fn Destroy(RhiDevice*, 句柄)                                // [Game]；MEM-R06：入帧尾安全队列，
                                                            //  句柄立即失效（gen 递增），GPU 实体延迟释放
fn GpuBytes(handle) -> u64                                  // [Any]；上报显存占用（MEM-R07 账本数据源）；
                                                            //  失效句柄返回 0 + DEBUG 告警（MEM-R04 风格）
```

`memoryClass`（v1-frozen）：`DeviceLocal` / `UploadHostVisible` / `ReadbackHostVisible`——绑定 04 §1.3 三堆策略；具体堆选择为 internal。

### 2.3 命令录制（v1-frozen）

```
enum QueueType : u8 { Graphics, Transfer, Compute }         // GPU-R02 队列分族（v1-frozen）
enum QueueAccess { Exclusive, Shared }                      // 移动端队列退化合并（§5.4）
fn AcquireCmdBuffer(RhiDevice*, QueueType, frameSlot) -> CmdBuffer*   // [Render]；O(1) 池取
  // frameSlot ∈ [0, maxInFlightFrames)；跨 slot 取池 = 违规断言（GPU-R01）

CmdBuffer 录制 API（全部 [Render]；签名 v1-frozen；只列契约面，非穷举）：
  Begin/End
  CmdBindPipeline(PipeHandle)
  CmdBindVertexBuffers(span<BufHandle>); CmdBindIndexBuffer(BufHandle, IndexFormat)
  CmdSetViewport/Scissor(Rect)
  CmdDraw/DirectDrawIndexed(u32 indexCount, u32 instanceCount, ...)
  CmdBindDescriptor/bind resources（绑定模型整组 = v1-evolving【例外注记】：
    含 BindGroupHandle 的绑定类签名不冻结，随 R-ARB-3 落定后统一升档）
  CmdCopyBuffer/CopyTexture（Transfer 队列合法；Graphics 内小块拷贝允许）
  CmdPipelineBarrierExplicit(BarrierDesc)                    // 【显式屏障唯一入口】GPU-R03：
                                                             //  仅限 RAHI 内部与 FrameGraph 授权调用
                                                             //  （授权名单登记于机读规则，ARB-D07 联动）
  CmdTimestamp(name)                                          // GPU 打点（能力缺失时 no-op）
  CmdSetDebugLabel(string)                                    // DEBUG 强制（观测性约定，04 §3；
                                                              //  GpuStats/RenderDoc 对账数据源）
  CmdPushConstants(span<const u8>)                            // 大小上限=能力查询值
提交：
  fn Submit(CmdBuffer*, waitSems, signalSems, fence) -> Result<void>    // [Render]；fence 仅接受帧槽自有
                                                                        //  fence（RAHI 内部语义，GPU-R04
                                                                        //  完成回调回收帧池的可校验前提）
  fn Present(swapchain, imageReadySem) -> Result<void>                  // [Render]；SurfaceLost → 见 §5 表
```

### 2.4 上传队列（v1-frozen；GPU-R05）

```
type UploadDesc { dst: BufHandle|TexHandle; srcData: span<const u8>; mips?: 范围 }
type UploadTicket { u64 batchId }                            // 代际票据
fn EnqueueUpload(RhiDevice*, UploadDesc) -> UploadTicket     // [Game]（装配提交点）；O(1) 入队
fn CancelUpload(UploadTicket) -> bool                        // [Game]；仅未开始批次可取消
回调契约：批次完成 → 主线程提交点触发 onUploadComplete(ticket, Result)
  （回调只做状态翻转与计数，重活转 Job——GPU-R05；单块 ≤16MB，超限入队时拆分并告警；
   失败错误码归属：RAHI 侧执行失败用 0x0003 段，"资源装配层语义的 UploadFailed"= Asset 段 0006，
   由 Asset 模块在其回调包装层归因——RAHI 不抢注 Asset 错误语义）
```

### 2.5 同步原语与帧槽（v1-frozen）

```
fn FrameBegin(RhiDevice*, frameSlot) -> FrameBeginResult     // [Render]；等待并回收该 slot 的 fence
                                                             //（CPU 在此点最多等待 2 帧前 GPU 完成——
                                                             //  GPU-R01 的唯一合法等待点）
fn FrameEnd(RhiDevice*)                                      // [Render]；执行帧尾安全队列中
                                                             //  fence 已信号的销毁项（MEM-R06）
fn FlushIdle() -> ErrorCode                                  // [Game]；关停路径专用全量等待（白名单）
```

### 2.6 交换链（v1-frozen）

```
fn RecreateSwapchain(RhiDevice*) -> bool                     // [Render]；resize/旋转后由 Renderer 触发，
                                                             //  返回 false = 重建失败待重试（见 §5 表）
fn AcquireBackbuffer() -> Result<TexHandle>                  // [Render]；Outdated → 触发重建流程
事件：SwapchainRecreated → Core 事件总线（Renderer 在任意 Pass 边界消费，GPU-R06）
```

### 2.7 观测与统计 — v1-evolving

```
type GpuStats { u64 vramUsedBytes(按 memoryClass 分列); u32 liveHandles;
                f64 lastFrameGpuMs(按 CmdTimestamp 汇总); u32 uploadQueueDepth }
fn QueryGpuStats(RhiDevice*) -> GpuStats                     // [Any]；MEM-R07/PERF 面板数据源
```

### 2.8 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| 句柄类型、枚举（RhiBackend/QueueType/memoryClass/GpuFeature）、录制 API 签名（**绑定类除外，见例外**）、上传契约、FrameBegin/End 语义 | **v1-frozen**（绑定类签名组 v1-evolving，随 R-ARB-3 升档） |
| Desc 结构字段、GpuCaps/GpuStats 字段、BindGroup 模型 | v1-evolving |
| 后端实现、内存堆选择、队列退化策略、命令池管理 | internal |

---

## 3. 数据模型

### 3.1 核心结构

- **句柄表族**：Texture/Buffer/Pipeline/Sampler 各一张 `HandleTable<T>`（Core §2.1 Owner 内部专用语义，Owner=RAHI 主控线程 [Game]）；池容量启动期配置（默认 8192/句柄类）；
- **帧槽环**：`maxInFlightFrames` 个槽位，各含：命令池、提交 fence、信号 semaphore 对、帧尾安全队列分节；
- **帧尾安全队列**（MEM-R06）：`{ 待销毁句柄, 关联 fence 槽位 }` 链表；FrameEnd 时排空已信号项；
- **上传批次**：批量结构 `{ 分块链表(≤16MB/块), 目标句柄, 完成回调 }`；CPU 侧 staging 缓冲按块复用；上传载荷的 MemTag 遵循调用方（Asset 传 Tag=Asset）；**RAHI 内部内存（命令池/staging/句柄表）的 MemTag 归属 = R-ARB-6 已决议（方案 A，2026-11-28）**——记 `Tag=RAHI`（ARB-D06 已修订 Core MemTag 枚举 v1-frozen → v1.1，增补 RAHI/Scene 两值）；原"按 Tag=Temp 临时统计 + 面板标注'含 RAHI'"临时口径作废。

### 3.2 内存布局与对齐要求（契约级）

| 项 | 约束 |
|---|---|
| Buffer 顶点/索引数据 | 设备本地堆；顶点属性对齐=格式要求（4B 基准）；uniform 块对齐=minUniformOffsetAlignment（能力查询） |
| Texture 行距 | 上传块行对齐=能力查询 texelRowAlignment（MoltenVK 非 4 对齐必须处理，契约级） |
| Chunk/命令池 | 64B 对齐（Core Arena） |
| Handle 表 | Owner 内部，O(1) 索引直达 |

### 3.3 所有权模型

- GPU 实体（VkImage/VkBuffer/VkPipeline 等后端对象）**唯一归 RAHI 持有**；上层只见句柄；
- 上层模块（Asset/Renderer）持有句柄 = 弱引用；`Destroy` 后句柄失效、帧尾后实体释放；
- **禁止持有**：任何后端原生对象指针/引用出 RAHI 边界（DEP-R04 符号扫描）；命令缓冲指针缓存跨帧（frameSlot 语义锁定）；上传回调中缓存 staging 指针（回调即失权）。

---

## 4. 关键流程时序

### 4.1 初始化

```
App（装配）→ Renderer → RAHI::CreateDevice(DeviceDesc)
  ├─ 能力查询（实例级）→ requiredFeatures 缺失 → Result NotSupported → Renderer 降级路径（见 §5 表）
  ├─ 队列族选择与退化合并（移动端共享队列 → QueueAccess=Shared，契约不变）
  ├─ 创建交换链（依赖 PlatformWindow 授权句柄）→ 失败（SurfaceLost）→ Renderer 重试循环
  ├─ 创建句柄表/帧槽环/上传队列/帧尾安全队列
  └─ 返回 RhiDevice*；预算 <300ms（冷启动）
等待点：无（同步完成）
```

### 4.2 每帧主循环（[Render] 线程，04 §2.2 流水线 RAHI 侧）

```
FrameBegin(frameSlot N)                 ← 唯一合法 CPU 等待点（fence N-2）
AcquireBackbuffer() → 背包句柄（Outdated → RecreateSwapchain 流程）
[Renderer 录制帧图命令 → 各 CmdBuffer]
Submit(Graphics CB, sems, fenceN)
Submit(Transfer CB)（若有上传伴随）→ 与 Graphics semaphore 衔接（GPU-R02）
Present(swapchain) → present 结果 SurfaceLost/OutOfDate → 标记重建
FrameEnd() → 排空帧尾安全队列（MEM-R06）→ GpuStats 更新
上传并行流：[Game] EnqueueUpload → Transfer 队列执行 → 完成回调于 [Game] 提交点
```

### 4.3 资源销毁时序（MEM-R06 全链路）

```
Asset LRU 驱逐 → Renderer/Asset 调 Destroy(handle) [Game]
  → 句柄 gen 递增（立即失效）→ {句柄, 当前 frameSlot} 入帧尾安全队列
→ 后续帧 FrameEnd：fence(该 slot) 已信号 → 真实释放后端实体 → 显存账本扣减
DEBUG 契约：Destroy 后任何 TryGet 失效；录制中的资源被销毁 = 违规断言（录制器跟踪引用集）
```

### 4.4 关停（THR-R09 GPU 段）

```
Renderer 停产帧 → FlushIdle()（全量 fence 等待，白名单）→ 排空帧尾安全队列
→ Destroy 交换链 → DestroyDevice（句柄表残留 = Error 日志 + 泄漏告警）
```

---

## 5. 异常与失败路径

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| requiredFeature 缺失 | CreateDevice → NotSupported | Renderer 切保守管线（C7 裁决方向）；Null 后端全保守（DEP-R05） |
| 设备丢失（DeviceLost） | 提交/Present 返回错误 → 帧标记失败 → 通知 Renderer | 隔离：跳过本帧渲染，Game 线程照常逻辑更新；连续 N 帧丢失 → 上层 Fatal 决策（移动端切后台常见，非崩溃） |
| 显存分配失败（OutOfDeviceMemory） | CreateXxx 返回错误；**不主动驱逐**（账本归 Asset，MEM-R07 职责边界） | 调用方（Asset LRU）收到失败后驱逐重试——降级策略归属显式化 |
| Shader 编译/管线创建失败 | Result ShaderCompileFailed（含日志） | Renderer 回退 fallback 管线（粉红材质模式），Editor 面板告警 |
| Swapchain Outdated/SurfaceLost | 重建流程：跳 present、重录空帧、RecreateSwapchain | GPU-R06：任意 Pass 边界可触发；iOS 前后台切换高频路径，必须有自动化测试（§8） |
| 上传块 >16MB | EnqueueUpload 自动拆分 + Warn | 不失败；拆分不可行（纹理 mip 结构不允许）→ Result InvalidParam |
| 句柄表耗尽 | 返回 Null 句柄 + 告警 | 调用方决策（默认：跳过该资源渲染）；阈值面板可见 |
| 帧尾队列溢出（单帧销毁 >4096 项） | 跨帧分批释放 + 告警 | 防止帧时间尖峰（关卡卸载场景） |
| 队列族无独立 Compute（移动端） | 能力查询返回退化，AsyncCompute=false | FrameGraph 保守路径（C7）；RAHI 契约不变 |

### 5.4 队列退化合并规约（GPU-R02 移动端特例）

查询到物理队列族共享时：`QueueType{Graphics,Transfer,Compute}` 映射到同一物理队列，`QueueAccess=Shared`；**上层契约不变**（仍按三族语义提交），跨族 semaphore 退化为 no-op（同队内自然有序）——上层无需感知。

---

## 6. 性能预算与约束

| 项 | 预算 | 依据 |
|---|---|---|
| FrameBegin 等待 | 正常态 <1ms（GPU 健康时 fence 几乎已信号）；>4ms 连续 3 帧 = GPU 背压告警 | GPU-R01 |
| Submit/Present CPU 开销 | O(提交数)：<100µs/帧（≤16 CB 假设） | PERF-R02 render 线程 |
| AcquireCmdBuffer/句柄 Create/Destroy | O(1)；Create<2µs、Destroy<1µs（入队成本） | — |
| 上传吞吐 | ≥1GB/s（设备本地，M1 基准）；单块 ≤16MB | GPU-R05 |
| RAHI 常驻 CPU 内存 | ≤64MB（命令池+staging+句柄表）；监控口径 = Tag=RAHI（R-ARB-6 已决议方案 A，2026-11-28，ARB-D06 枚举修订） | — |
| 显存 | 无自主预算——账本归 Asset；RAHI 上报 GpuStats 为唯一口径 | MEM-R07 边界 |
| 录制 API 语义开销 | 全部 O(1) 除 Copy/Clear（O(数据量)） | — |

**热点函数**：CmdBuffer 池取还、句柄 TryGet、帧尾队列排空。**性能风险点**：① MoltenVK 的 semaphore 开销（退化合并已缓解，需基准实测）；② 上传回调在提交点集中触发造成主线程尖峰（预算 ASSET-R06 1ms 联动监控）；③ 帧尾安全队列在资源风暴帧（关卡卸载）的长尾——分批释放规约已定。

**压测验收**（M1，进入回归基准）：30 分钟压力长跑零 device lost、零显存泄漏（GpuStats 收敛）；1000 次 Create/Destroy 往返无句柄泄漏；交换链重建 1000 次无泄漏无崩溃；上传 1GB 数据集吞吐基准。

---

## 7. 序列化/持久化规则

- RAHI **无持久化格式**（GPU 资源为运行时实体）；shader 字节码缓存属 Renderer/着色器管线（schemaId 0x0004 预留，ARB-D11 落定前不生效）；
- 唯一"持久化相邻"约定：`GpuFeature`/`GpuCaps` 枚举值 v1-frozen，能力探测结果可写诊断日志但不构成兼容承诺；
- 崩溃报告中的 GPU 状态快照（句柄表统计、帧槽状态）为 internal 诊断产物。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 句柄 | 四类句柄 Create/Destroy/代际失效全链路；Null 句柄安全；句柄表耗尽；录制中销毁引用资源 = DEBUG 断言 |
| 帧槽 | frameSlot 越界断言；in-flight=3 配置切换；FrameBegin 等待语义（人为卡 GPU 模拟）；帧尾队列溢出分批释放 |
| 上传 | 16MB 边界拆分；取消未开始批次；完成回调只触发一次；staging 复用无泄漏；非 4 对齐行距纹理（MoltenVK 特例） |
| 同步 | 跨队列 semaphore 依赖正确性（Transfer→Graphics）；Shared 队列退化 no-op 验证；GPU-R03 手写屏障仅限授权点扫描 |
| 交换链 | 重建 1000 次循环（resize 风暴）；Outdated/SurfaceLost 路径；iOS 前后台模拟 |
| 设备丢失 | 注入 DeviceLost → 隔离帧 + 恢复；连续丢失 Fatal 决策路径 |
| Null 后端 | 全 API 空跑（DEP-R05）；能力查询全 false → 保守路径编译运行 |
| 失败 | OOM 注入（句柄创建失败→Asset 驱逐重试协作）；ShaderCompileFailed fallback 粉红材质 |
| 性能 | §6 压测四项进回归基准；CmdTimestamp 与 RenderDoc 对账误差 <5%（M3 验收联动） |
| 合规 | Vulkan 符号扫描（DEP-R04）；`vk*` 调用文件清单 ⊆ backends/vulkan；GpuStats 与真实 Vulkan 内存对账 |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| R-ARB-1 | Metal 原生兜底后端的立项阈值（MoltenVK 性能差距测量后决定） | 07 R1 | RAHI 后端扩展点已预留；立项即新模块子目录 |
| R-ARB-2 | 帧尾安全队列溢出阈值（4096）与分批释放节奏 | 新增 | 关卡卸载风暴的帧时间预算分配 |
| R-ARB-3 | 绑定模型（BindGroup/descriptor 抽象形态：Vulkan descriptor set 直映 vs 自管绑定表） | 新增 | 影响 Pipeline 录制契约 v1-evolving 的冻结时机；M3 前裁决 |
| R-ARB-4 | 多窗口支持（编辑器第二视图/移动端多 surface）是否进 v1 | ARB-D05 联动 | 当前单交换链假设 |
| R-ARB-5 | Upload 完成回调的执行上下文（[Game] 提交点 = 当前契约）是否允许 [Any] | 新增 | 与 ASSET-R06 1ms 预算、物理写回命令共用提交点时的排队顺序相关 |
| R-ARB-6 | RAHI 内部内存的 MemTag 归属（guardian 工单）：A=新增 MemTag=RAHI（ARB-D06 修订 Core v1-frozen 枚举+YAML）vs B=维持借用（落定借用哪个 Tag 由本工单一并裁决） | guardian R1 / MEM-R01/R05 | ✅ **已决议（2026-11-28）方案 A**（与 S-ARB-5 一揽子）：RAHI 内部内存记 Tag=RAHI，ARB-D06 已修订枚举（v1-frozen → v1.1）+ YAML 同步；方案 B 否决，Tag=Temp 临时口径与面板标注作废；M3 时限风险关闭 |
