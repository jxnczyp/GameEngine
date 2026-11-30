# 04 · 内存模型、线程模型、GPU 同步模型

> 上位文档：[03 宪法](03_constitution.md)（MEM-/THR-/GPU- 规则的定义源）
> 本文给出三大运行时模型的**机制设计**；规则条目编号沿用宪法，本文不重复约束语义。

---

## 1. 内存模型（MEM-R01~R08）

### 1.1 分配器族

| 分配器 | 归属 | 用途 | 生命周期 |
|---|---|---|---|
| **GeneralHeap** | Core | 长期对象，带 MemTag 统计 | 手动管理 |
| **FrameArena（每帧线性分配器）** | Core | 帧内临时对象：命令、提取数据、字符串临时 | 每帧末整体重置（MEM-R02） |
| **DoubleBufferArena** | Core | 双缓冲数据（渲染提取快照） | 双帧交替重置 |
| **PoolAllocator<T>** | Core | 高频固定尺寸对象（组件 chunk 内、事件、消息） | 手动/池回收 |
| **StbAllocator 桥** | Asset | stb/tinygltf 的自定义 alloc 函数接入 MemTag | 随加载器 |

MemTag 枚举（MEM-R01）：`PerFrame / Asset / ECS / Renderer / Physics / Editor / String / Temp / Serialization / RAHI / Scene`。性能面板按 Tag 实时显示分配速率与驻留量，MEM-R05（稳态 0 分配）由 `PerFrame` Tag 的速率表监控。
> **ARB-D06 修订注记（枚举版本递增：v1-frozen → v1.1，2026-11-28）**：经人工决议 R-ARB-6+S-ARB-5（方案 A 一揽子）增补 RAHI/Scene 两值——RAHI 内部内存（命令池/staging/句柄表）记 `Tag=RAHI`；Scene 活跃 transition 上下文记 `Tag=Scene`；UE LLM tag 按子系统独立注册口径采纳（FLLMTagDef/LLM_SCOPE 同构）。方案 B（借用 `Tag=Temp` + 面板标注"含 RAHI"）否决，临时口径作废。权威定义见 Core 详设 §2.3 枚举版本递增记录。
> **v1.5 修订注记（枚举版本递增：v1.1 → v1.2，2026-11-29）**：工单包 ⑪~⑲ 同批一次性 ARB-D06 决议增补 9 值 `Animation / Input / Audio / UI / Network / Profiler / Navigation / Localization / Streaming`（11→20 值，`u8` 位段不变；既有 11 值与次序不变，⑥ 决议「维持 11 值紧凑」结论保留）。权威定义见 Core 详设 §2.3 枚举版本递增记录 v1.2 续记。

### 1.2 句柄与所有权

- 引擎统一句柄 `Handle<T> { u32 index; u32 generation; }`（MEM-R04）。使用点解引用时校验代际，失效返回空并告警——**悬垂引用被结构性消灭，而非靠纪律**。
- 所有权规则（MEM-R03）：模块内对象由模块池持有；跨模块只传句柄；`unique_ptr` 仅限模块内部实现；**全引擎禁用 shared_ptr 作所有权语义**（引用计数只存在于 Asset 系统，且是引擎自管的原子计数）。

### 1.3 GPU 资源内存

- GPU 资源（Buffer/Texture）由 RAHI 分配器统一管理，按用途分堆：设备本地（经usage排序）、host-visible 上传堆、host-coherent（调试只读数据）。
- 销毁路径（MEM-R06）：`Destroy(handle)` → 进入**帧尾安全队列**（绑定当前 fence）→ fence 信号后才真正释放 → 代际递增发生在入队时刻（此后句柄立即失效）。
- 显存预算（MEM-R07）：Asset 系统维护"GPU 驻留字节"总量账本；达到预算 85% 触发 LRU 驱逐回调，95% 硬告警。

## 2. 线程模型（THR-R01~R09）

### 2.1 线程角色

```
Game 主线程    ── 系统更新、ECS 结构变更同步点、游戏逻辑、输入聚合
Render 线程    ── 帧图编译、命令录制、提交、GPU 资源管理（M3 起独立；此前与 Game 合并，ARB-D08）
Worker 池      ── Job System：剔除、可见性、解码、粒子更新等无副作用并行任务
IO 线程(2~4)   ── 文件读取、导入解码；唯一允许做阻塞 IO 的线程
Physics 线程   ── Jolt 步进（固定 60Hz），产出变换写回命令与碰撞事件
```

**v1.5 增补（模块自建线程三角色，宪法 THR-R06 白名单登记，工单 AU-1①/NW-1①/PF-2B）**：

```
AudioMixerThread        ── Audio 自建：设备回调驱动的专用混音输出线程 [Audio]
NetworkIOThread         ── Network 自建：socket 收发/分片/心跳专用线程 [Network]
ProfilerSamplerThread   ── Profiler 自建：采样/聚合专属线程 [Profiler]
```

- **创建权 = 模块自建**（v1.5 登记白名单：宪法 THR-R06 v1.5 allowed_dirs 增补 `src/audio/`、`src/network/`、`src/profiler/` 三目录；登记性质为 C-ARB-6 资源模块先例的扩展，白名单封闭、逐条登记、不得泛化；白名单外模块仍一律禁自建）；
- **关停序归 lifecycle 模块关停段联动**：三线程不得偏离 THR-R09 顺序自毁，各自线程的停止/排空/join 步骤编入 lifecycle 模块关停段对应模块的关停小节（Audio 混音线程排空 → Network 收发线程断链排空 → Profiler 采样线程停采落盘，均置于「撤销 Job」之前的各自模块关停段）。

**v1.7 关停监督**。Core 平台层在既有 `src/core/platform/` 白名单内持有关停 watchdog，APP-3 控制关停步骤和预算。该执行上下文独立于 [Game]、Job 池及被监督模块，超时时直接执行平台进程终止。详见 [App 关停状态机](app/assembler_detailed_design.md)。

### 2.2 帧流水线（静态时序，M3 后）

```
Game 帧 N:      [输入聚合] → [系统更新(可并行Job)] → [结构变更同步点] → [渲染提取] →
                (下一帧继续，不等待 GPU)
Render 帧 N:    [帧图编译] → [命令录制] → [提交] → [present]     —— 落后 Game ≤ N 帧
GPU:            执行帧 N-1 与 N（in-flight=2，GPU-R01）
Physics:        固定步进循环，与 Game 帧解耦，通过插值对齐渲染
```

### 2.3 同步点与数据流约定

| 通道 | 机制 | 规则 |
|---|---|---|
| Game → Render | **渲染提取快照**：提取阶段将渲染所需数据（变换、可见集、材质句柄）写入 DoubleBufferArena | THR-R05：Render 只读快照 |
| 物理 → Game | 写回命令队列 + 碰撞事件队列（MPSC），Game 在同步点消费 | THR-R07 |
| IO → Game | 装配完成消息队列；IO 线程不触碰 ECS/Renderer | THR-R04 |
| 任意 → 任意 | Job 依赖图（DAG 任务），Job 内禁止阻塞等待 | THR-R03/R06 |

**ECS 同步点**（THR-R02 v2，ARB-D06 2026-11-28）：每帧固定两个——①系统更新前（执行结构变更命令队列）；②渲染提取前。同步点之间 World 结构只读（ECS-R04，结构变更仅主线程、仅同步点执行）；**结构变更（archetype 迁移/增删组件）仅主线程可变；组件值按 System 声明读写集可并行写**（ECS-R05）。

**关停顺序**（THR-R09）：停产帧 → 排空 Render/IO 队列 → 撤销全部 Job → RAHI 排空帧尾安全队列 → 销毁设备 → 销毁窗口 → 模块逆序析构。

## 3. GPU 同步模型（GPU-R01~R06）

### 3.1 帧并发

- `in-flight = 2`（GPU-R01）：Game/Render 永远领先 GPU 两帧；`AcquireCmdBuffer` 从当前帧的命令池取用，fence 完成回调把池归还给"两帧后"的槽位。
- 每帧三组同步原语：`imageAvailable(sem)` / `renderFinished(sem)` / `frameFence(fence)`，一一对应，禁止混用。

### 3.2 队列分族（GPU-R02）

| 队列 | 用途 | 同步方式 |
|---|---|---|
| Transfer | 上传（分块 ≤16MB，GPU-R05） | 与 Graphics 用 semaphore 单向衔接 |
| Graphics | 全部渲染 Pass | 同族内 barrier 由帧图推导（GPU-R03） |
| Compute | 异步计算（遮挡剔除/粒子/光照探针烘焙） | 与 Graphics 资源竞争处由帧图插 semaphore |

移动端注意：MoltenVK 下队列分族是逻辑的（物理队列可能共用），RAHI 必须在能力查询后做队列退化合并，上层 API 不变。

### 3.3 资源屏障与帧图

- 读写状态由 FrameGraph 以 Pass 声明（读/写/异步读），**屏障自动推导**（GPU-R03）；手写屏障只允许 RAHI 内部实现（交换链 present、upload 提交点等固定位置）。
- Swapchain 重建（GPU-R06）：帧图在每个 Pass 边界检查 `swapchain_invalid` 标志，重建期间跳过 present 但继续录制（或整体重提交一帧空帧），对上层透明。

### 3.4 上传管线

```
Asset IO 线程解码 → 装配请求(主线程) → UploadQueue 分块入队(Transfer 队列)
  → 批次完成回调(主线程提交点) → 句柄生效 + 引用计数落地
```

上传回调只做状态翻转与计数（GPU-R05），重活（mipmap 生成等）转 Job。
