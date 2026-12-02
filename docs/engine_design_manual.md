# Kestrel 引擎设计总览（人读版）

> 本文档是给**人**看的设计地图：一页看懂引擎长什么样、每个模块干什么、对外提供什么接口。
> 规则细节、仲裁记录、机读契约不在本文范围内——需要时按各章节末尾的"深读指引"去查原始文档。
> 生成时间：2026-12-02。代码状态截至当日。

---

## 1. 引擎是什么

**Kestrel**：C++20 + Vulkan 自研引擎，面向 1~3 人团队的小型 3D 游戏（单关卡 30 分钟~3 小时量级）。
目标不是技术 Demo，而是支撑"资产导入 → 关卡搭建 → 玩法编写 → 调试迭代 → 打包发布"的完整开发闭环。

**明确不做**（防范围漂移）：开放世界/流式大世界、可视化脚本/蓝图、音频中间件级方案、内置网络多人同步、移动端 UI 控件库。

**外部依赖白名单只有 4 项**：ImGui（仅编辑器）、Jolt（物理，类型不出 Physics 模块）、stb（解码，仅 Asset 内部）、tinygltf（仅导入器）。
其余——渲染、ECS、资源、数学、内存、任务系统——全部自研。

**平台**：macOS (Apple Silicon) 为主开发平台（P0），iOS 同级，Windows/Linux P1，Android P2。全部走 Vulkan（Mac 上为 MoltenVK）。

---

## 2. 总体架构图

### 2.1 分层结构（自下而上）

```
┌────────────────────────────────────────────────────────────┐
│ L4 App        平台入口、模块装配、主循环驱动、打包壳          │
├────────────────────────────────────────────────────────────┤
│ L3 Editor     ImGui 编辑器（构建开关可整体裁剪）              │
├────────────────────────────────────────────────────────────┤
│ L2 场景与领域  Scene ｜ Physics ｜ Animation ｜ Audio        │
│               UI ｜ Network ｜ Navigation                  │
├────────────────────────────────────────────────────────────┤
│ L1 核心系统    Asset ｜ Renderer ｜ Streaming                │
│               Input ｜ Localization                        │
├────────────────────────────────────────────────────────────┤
│ L0 基座        Math(纯数学) ｜ ECS(数据) ｜ RAHI(GPU抽象)     │
│               Profiler(观测) ｜ Core(平台/内存/任务/事件)    │
└────────────────────────────────────────────────────────────┘
```

铁律：**上层可以依赖下层，下层永远不认识上层**（DEP-R02）。同层依赖必须逐条登记在 DAG 边清单，未登记即构建失败。

### 2.2 模块依赖 DAG

```
                    Editor ──────────────┐
                     │（裁剪边）          │
                     ▼                   ▼
        Renderer ───► App ◄──── 所有模块的消费都最终汇聚于此
       ┌──┬──┬──┐        │
       │  │  │  │        │
       ▼  ▼  ▼  ▼        ▼

Math ◄─┐   ┌─◄ ECS ◄─┐
Core ◄─┼─┬─┼─◄ RAHI ◄─┼── Asset ──► (GPU上传直连RAHI，不经Renderer)
       │ │ │          │      │
       │ │ └── Scene ──┤      ├── Physics（Jolt 封装）
       │ └──── Renderer┤      ├── Animation（姿态写ECS组件）
       │      └────────┴──────┴── UI
       │
       ├── Input ────────── 仅 Core
       ├── Audio ────────── Core + Asset（不注册ECS组件）
       ├── Network ──────── 仅 Core（禁止碰 ECS/Scene）
       ├── Navigation ───── Core + Math + Asset
       ├── Localization ─── Core + Asset
       └── Streaming ────── Core + Asset（纯调度，加载委托 Asset）

各业务模块 ──打点观测──► Profiler（12 条显式允许边；Profiler 只依赖 Core）
```

几条容易误解的依赖决策：

| 决策 | 原因 |
|---|---|
| `Asset → RAHI`（不经 Renderer） | 资源加载时序与渲染时序解耦：GPU 上传直接走 RAHI 上传队列 |
| `Scene ✗ Renderer` | 渲染数据由 Renderer 自己通过 ECS 查询"拉取"，场景层不推送 |
| `Editor ✗ RAHI` | 编辑器只通过 Renderer 的调试接口（拾取/线框/调试绘制）工作 |
| `Network ✗ ECS/Scene` | 引擎不做内置网络快照/自动复制；到实体的映射由上层 App 适配 |
| `Audio/Nav/Loc ✗ Scene/Renderer` | 纯领域服务，几何/文本由上层注入，结果用值语义返回 |

### 2.3 模块间通信的三种合法通道

没有依赖边的模块 A、B 之间，只允许：

1. **数据拉取**：B 写 ECS 组件，A 查询读取（最常用）；
2. **事件总线**：Core 的单向发布/订阅，发布者不知道订阅者；
3. **服务接口注入**：App 在启动时把 B 的抽象接口指针交给 A（A 只 include 接口头，不 include B 的实现）。

---

## 3. 引擎一帧的生命周期

### 3.1 启动装配（顺序 v1-frozen，总预算 ≤800ms）

```
阶段 0    Core::Init（内存、任务系统、事件总线）
阶段 0.5  Profiler::Init
阶段 1    Math / ECS
阶段 2    游戏插件注册（只登记声明，读写集校验延后）
阶段 3    Asset → Renderer（内部创建 RAHI 设备）→ Physics → Scene
阶段 3.5  服务注入：Audio → Network → Input → Streaming/Localization/Navigation
          （接口注入）→ Animation → UI
阶段 4    Editor::Init（失败则软降级：无编辑器继续跑）
阶段 5    插件就绪，进主循环
```

### 3.2 主循环（App 固定开销 ≤0.1ms/帧）

```
BeginFrame
 ├─ 输入聚合（Input.AggregateFrame）
 ├─ EditorTick（编辑器可见态才有）
 ├─ RunSystems(PrePhysics) + Physics.Step（固定 60Hz 专线程，S1 同步点消费物理写回）
 ├─ RunSystems(PostPhysics)      ← S1 命令缓冲 flush 同步点
 ├─ 游戏插件 OnUpdate
 ├─ RunSystems(PreRender)        ← S2 命令缓冲 flush 同步点，Renderer 数据提取在此
 ├─ 场景事务轮询（切换/Prefab 完成态）
 ├─ 渲染执行（帧图 Compile + Execute → RAHI 提交）
 └─ EndFrame
平台事件泵（Input.PumpPlatformEvents）
退出判定
```

### 3.3 关停

严格按装配的**逆序**：插件 → Editor → Scene → Physics → 预关停（Asset 静默）→ Renderer（GPU 资源退役+销毁设备）→ Asset → ECS → Core。任一段超时直接进程级终止兜底。

---

## 4. 模块分述（功能 + 接口 + 状态）

> 状态标记含义：**已实现** = include/ 和 src/ 有代码且有测试；**契约已落盘** = 公共头文件在 include/，实现进行中；**设计冻结** = 设计文档评审冻结，无代码。

---

### 4.1 Math —— 全引擎的数值定义点 【已实现】

**功能**：向量/矩阵/四元数、AABB/球/平面/射线、视锥剔除、确定性随机、数值工具。header-only 纯函数库。全引擎不允许出现"第二份 Vec3"。

**接口**（`include/math/`，7 个头）：

| 头文件 | 主要内容 |
|---|---|
| `vec.hpp` | `Vec2/Vec3/Vec4` + Dot/Cross/Normalize/Lerp/Reflect 等纯函数 |
| `mat.hpp` | `Mat3/Mat4`（列主序）+ Perspective/Ortho/LookAt/Transform/FromQuat |
| `quat.hpp` | `Quat` + FromAxisAngle/FromEuler(YXZ)/Slerp |
| `geometry.hpp` | `AABB/Sphere/Plane/Ray` + Raycast/Intersects/Contains/Merge |
| `frustum.hpp` | `Frustum::FromMat4` + Intersects/Contains |
| `rand.hpp` | `Rand`（PCG 确定性随机）+ NextF32/NextUnitVec3/NextInside |
| `numeric.hpp` | Lerp/SmoothStep/Damp（帧率无关）/Saturate/AlmostEqual |

**关键设计**：
- 零依赖、零分配、值语义；错误不用异常不用 Result，而是 NaN/饱和语义 + thread_local 异常计数器。
- **布局冻结**：Vec3 刻意 12 字节不填充——这是 Scene 二进制序列化和确定性回放的前提。
- 跨平台确定性：Euler 顺序全局唯一 YXZ，确定性 TU 禁 fast-math 和 FMA 收缩。

---

### 4.2 Core —— 平台吸收层 + 公共基础设施 【已实现】

**功能**：吸收一切平台差异；提供全引擎公共类型（句柄/错误码/内存标签）、内存分配器、容器、日志断言、时间、任务系统、事件总线、CPU 打点、二进制序列化基元。其他所有模块的地基。

**接口**（`include/core/`，10 个头）：

| 头文件 | 主要内容 |
|---|---|
| `base_types.hpp` | `Handle<T>{index,generation}`（8B 代际句柄）、`Result<T>`、全局错误码分段、`MemTag`、Log/KASSERT |
| `memory.hpp` | `FrameArena`（帧内存 bump 分配+回滚）、`PoolAllocator<T>`、内存统计 |
| `containers.hpp` | `Vector/HashMap/String/SparseSet/RingBuffer`（绑定引擎分配器） |
| `chan.hpp` | `MPSCQueue/SPSCQueue`（有界无锁队列，溢出策略可选） |
| `jobs.hpp` | 任务系统：`Submit(JobDesc)->JobHandle`、`Wait(handle, timeout)`（超时必填）、fork/join |
| `eventbus.hpp` | 事件发布/订阅（payload 本帧末有效，零拷贝） |
| `diag.hpp` | CPU 打点 Zone（RAII 守卫，嵌套≤32，单次 <100ns） |
| `platform.hpp` | 窗口、文件系统（IO 线程专用）、统一 IO 投递通道、socket 原语、动态库 |
| `runtime.hpp` | `FrameTime/EngineConfig`、BeginFrame/NowSeconds |
| `binser.hpp` | `BinaryWriter/BinaryReader`（little-endian，POD 块拷贝） |

**关键设计**：
- **代际句柄**是全引擎的弱引用票据：`Handle<T>` 解引用时经 Owner 表校验 generation，悬垂引用立即失效而非崩溃。
- 错误码全局分段登记（0x0001~0x0013 按模块分段）；`Result::Unwrap` 仅 DEBUG 可用，RELEASE 必须显式处理。
- 线程创建权白名单封闭：只有 Job worker/Asset IO/Physics/Audio/Network/Profiler 六处可自建线程，其余并行一律走 Job System。

---

### 4.3 ECS —— 全引擎的数据交换所 【已实现】

**功能**：实体数据的存储与查询。Archetype 存储、实体生命周期、组件注册、查询、结构变更命令缓冲、系统调度与读写集校验。Scene/Renderer/Physics/Editor 之间靠"一切经 ECS 组件"解耦。

**接口**（`include/ecs/`）：

| 头文件 | 主要内容 |
|---|---|
| `ecs_public_types.h` | `Entity{index,gen}`、`ComponentId`、`SystemStage{PrePhysics,PostPhysics,PreRender}`、`ChunkView/QueryView`（SOA 列访问）、各类 Desc |
| `ecs.hpp` | `World`：Create/Destroy/Add<T>/Remove<T>/Get<T>/Has<T>/RunSystems(stage)/EndFrame；`CommandBuffer`：结构变更命令 O(1) 入队 |

**关键设计**：
- **Archetype + 16KB chunk**：每组件一列（SOA），增删组件 = 跨 archetype 迁移；稳态零堆分配。
- 组件注册强校验：必须 trivially copyable、禁指针/智能指针/虚函数（保证块拷贝序列化），重名/碰撞 = 启动失败，无静默避让。
- **同步点契约**：每帧 S1/S2 两次命令缓冲 flush；同步点之间结构不可变、`Get<T>` 指针有效至下次 flush。写冲突的系统串行，读写集漏声明 DEBUG 会断言。

---

### 4.4 Profiler —— 低侵入性能观测 【已实现】

**功能**：CPU Zone 聚合、帧指标统计与预算预警、离线导出。全引擎唯一权威出边是 Core，所有业务模块可以打点，Profiler 对业务零感知。

**接口**（`include/profiler/`，6 个头）：

| 头文件 | 主要内容 |
|---|---|
| `prof_macros_contracts.hpp` | `PROF_ZONE/PROF_COUNTER/PROF_FRAME_MARK` 三态宏、裁剪守卫、预算与帧统计类型 |
| `collection.hpp` | per-thread 无锁环形收集、溢出丢样本计数 |
| `aggregation_snapshot.hpp` | 聚合树 + 引用计数快照（读侧持权期内绝对有效） |
| `query_budget.hpp` | 查询面 + 预算比对（超预算只发预警事件，不刹车） |
| `sampling_thread_lifecycle.hpp` | 专属采样线程生命周期、导出请求 |
| `export_chain.hpp` | 两段式导出链（采样线程组装 → Core IO 通道落盘） |

**关键设计**：
- 三态裁剪：编译期整体裁剪零符号残留；运行关断 = 单原子读门控（<5ns）。
- 帧末聚合全部移入专属采样线程，Game 线程只做微秒级移交。
- 无锁收集，溢出绝不阻塞——丢样本并计数。

---

### 4.5 RAHI —— 渲染硬件抽象层 【契约已落盘】

**功能**：把 Vulkan 封装成后端无关的命令式 GPU API。它是"无游戏知识的 GPU 驱动层"：懂 Buffer/Texture/Pipeline，不懂 Mesh/材质/Pass。**全引擎唯一允许出现 Vulkan 符号的模块**（且仅限 `src/rahi/backends/vulkan/`）；必须同时提供可编译的 Null 后端。

**接口**（`include/rahi/rahi_abi.h`，唯一权威定义点）：

| 类别 | API |
|---|---|
| 设备 | CreateDevice / DestroyDevice / QueryCaps |
| 资源 | CreateBuffer / Texture / Pipeline / Sampler（返回 8B 代际句柄） |
| 命令 | AcquireCmdBuffer / Submit / Present |
| 帧同步 | FrameBegin（唯一合法 CPU 等待点）/ FrameEnd / FlushIdle |
| 上传 | EnqueueUpload / CancelUpload（单块 ≤16MB 自动拆分） |
| 交换链 | RecreateSwapchain / AcquireBackbuffer |
| 观测 | QueryGpuStats |

**关键设计**：句柄销毁不立即释放真实 GPU 实体——走"帧尾安全队列"延迟释放；帧槽环 maxInFlight ∈ {2,3}；显式屏障唯一入口 `CmdPipelineBarrierExplicit` + 授权名单。

---

### 4.6 Asset —— 资源生命周期唯一管理者 【契约已落盘，部分实现】

**功能**：GUID 注册表、异步加载管线、引用计数与 LRU 驱逐、常驻标记、热重载、导入器。"数据从磁盘到 GPU 句柄的运输系统"。

**接口**（`include/asset/`，6 个头，核心冻结面）：

| 头文件 | 主要内容 |
|---|---|
| `asset.h` | `Guid{hi,lo}`、`Load<T>(Guid, LoadFlags)`、`GetLoadState`、`SubmitRefDeltas`（引用计数结算） |
| `asset_handle.h` | `AssetHandle<T>`（弱票据：可长期缓存，热重载不换句柄） |
| `guid.hpp` | GUID 文本转换、内容哈希生成（幂等纯函数） |
| `registry.hpp` | 注册表内部面（模块内消费，不对外） |
| `persistence.hpp` | 资源清单/块索引/.guid 格式、schemaId 0x0002、16MB 分块 |
| `decoders.hpp` | .ktex/.kmesh/.kmat/.kanim 四类解码器（IO 线程） |

**关键设计**：
- GUID = 内容哈希 + .guid 元文件固化，重命名不破引用；热重载只换内容版本，句柄不变。
- LRU 驱逐：账本 ≥85% 预算触发尾部驱逐（仅 refcount==0 且非 Pinned），≥95% 强制全量。
- 加载管线：自有 IO 线程 → 有界 MPSC（1024）→ 主线程装配每帧 ≤1ms。

---

### 4.7 Scene —— 世界组织与持久化 【契约已落盘】

**功能**：Level（关卡）实体容器、Transform 层级、序列化（双格式）与版本迁移、Prefab 实例化、场景切换事务。"实体数据的编目员：懂结构，不懂渲染与物理"。

**接口**（`include/scene/`，9 个头）：

| 头文件 | 主要内容 |
|---|---|
| `scene.h` | 公共 API 聚合（App 只读面冻结为 GetTransitionState + QuerySceneStats） |
| `scene_hierarchy.h` | `TransformPayload/HierarchyPayload`、SetParent（带环检测）、GetWorldTransform、GetRootEntities |
| `codec.hpp` | 双格式编解码：文本=.kscene/.kprefab（JSON 超集）、二进制=.kbin；schemaId=0x0003 |
| `level_ops.hpp` | SerializeLevel/DeserializeLevel、SnapshotWorld/RestoreWorld（Play 模式用）、版本迁移器 |
| `instantiate.hpp` | InstantiateLevel / DestroyLevel |
| `prefab.hpp` | InstantiatePrefab / CreatePrefabFromEntities |
| `transition.hpp` | StartTransition / GetTransitionState / CancelTransition + 完成事件 |
| `facade.hpp` | SceneInit / SceneShutdown / QuerySceneStats |

**关键设计**：
- 层级不是独立场景图，而是 ECS 邻接链组件（parent/next/firstChild/depth）。
- 场景切换 = 单次命令缓冲 flush 原子提交（销旧+建新），失败事务级回滚；小关卡 <2ms，大关卡单帧尖峰 <5ms。
- 序列化双格式共用一个 schema，版本兼容走迁移器链 v1→vN。

---

### 4.8 Renderer —— 渲染前端 【设计冻结】

**功能**：把 ECS 数据变成帧图（FrameGraph）并经 RAHI 执行——可见性剔除、渲染数据提取、帧图编译（屏障自动推导）、材质与相机、调试绘制。"场景数据 → GPU 命令的编译器"。

**规划接口**（12 叶：camera / culling / extract / fg_declare / fg_compile / fg_execute / scene_passes / post_passes / material / debugdraw / lifecycle / stats）：

- `Camera` 注册与激活相机集（Editor 经此维护视口）
- `ExtractFrame(desc) -> Result<RenderViewSet>`：在 S2 同步点内对 const World 只读提取
- `FrameGraphBuilder`：DeclareTexture/DeclareBuffer/AddPass → Compile → Execute
- `BindMaterial(MaterialHandle, CmdBuffer*)`；`DebugDrawLine/Box/Sphere/Text`；`QueryRenderStats`

**关键设计**：提取产物写入帧槽双缓冲 Arena（默认 8MB/帧，稳态零分配）；帧图声明式读写自动推导屏障，帧图外手写 barrier 禁止；材质缺失回退"粉红管线"，句柄失效实例跳过+告警计数（不崩溃）。

---

### 4.9 Physics —— Jolt 的隔离墙 【设计冻结】

**功能**：封装 Jolt 世界、ECS↔物理体同步、固定 60Hz 专线程步进、Raycast/Sweep/Overlap 查询、碰撞事件转译。**Jolt 类型绝不出模块边界**（模块内也仅 6 个叶子允许 include Jolt，其余叶子用值类型）。

**规划接口**（11 叶：contracts / world / shape_build / body_registry / body_sync / query / stepper / writeback / events / stats / facade）：

- `Init(PhysicsConfig) / SyncBodies(delta) / Step(frameDelta) / Shutdown()`
- `Raycast / SweepCast / OverlapSphere / OverlapBox -> Result<RayHitInfo>`
- 组件：`RigidBodyPayload / ColliderPayload`（POD，注册进 ECS）
- 碰撞事件走有界 MPSC（4096）→ S1 消费 → 发布到 Core 事件总线

**关键设计**：物理专线程固定 60Hz，写回命令消费点 = S1 同步点（延迟一帧）；事件满载分级丢弃（Begin/End 永不丢，Stay 可丢）；Jolt 断言被拦截转降级模式（无步进+查询 NoHit，游戏逻辑存活）。

---

### 4.10 Animation —— 姿态求值器 【设计冻结】

**功能**："动画资源 + 播放状态 → 每帧姿态"。消费 ECS 骨骼/播放器组件与 Asset 的 .kanim 资源，姿态写回 ECS 组件供上层（Renderer）拉取。自研采样，无第三方库。

**规划接口**（5 叶：playback_primitives / clip_lifecycle / track_evaluator / sampling_system / module_lifecycle）：

- 播放原语：`Play / Stop / CrossFade / SetSpeed / SetNormalizedTime -> Result<void>`，`GetPlaybackInfo` 只读
- 组件：`SkeletonRef / AnimPlayerState / PoseOutput`（128 骨固定容量内联组件，仅局部姿态）
- 采样系统在 PreRender 组单执行点运行，是 PoseOutput 唯一写路径

**关键设计**：v1 只有播放原语 + 双 clip CrossFade；状态机/混合树/1D 混合**明确归上层**，引擎不做；根运动只留 API 预留位。Slerp 短弧保证确定性回放逐位一致。

---

### 4.11 Audio —— 最小混音输出层 【设计冻结】

**功能**："音频资源 + 播放命令 → 设备音频流"。专用混音线程按设备回调驱动多声部求和混音；Game 主循环只非阻塞提交命令，掉帧不断流。范围刻意收窄：无压缩 PCM 全量驻留、单 master bus、最小空间化（声像+距离衰减），不做 DSP 链/流式/录制。

**规划接口**（7 叶：contracts / play_control / channels_voicepool / clip_lifecycle / mixer_core / mixer_runtime / module_lifecycle）：

- `Init(AudioConfig) / Update(FrameTime) / Shutdown()`
- `EnsureClipLoaded(Guid) -> ClipHandle`、`Play(ClipHandle, PlayDesc) -> VoiceHandle`、`Stop / SetVolume / SetSpeed / SetSpatialParams / SetMasterVolume / GetVoiceState / QueryAudioStats`

**关键设计**：自建 [Audio] 混音线程，与帧循环完全解耦；混音侧硬约束 = 恒零分配、零阻塞锁、underrun=0 红线；命令队列满的失败语义按命令类别收口（Play 拒绝 / Stop 幂等成功）。不注册 ECS 组件，Scene/Renderer 是宪法禁边。

---

### 4.12 Network —— 传输层与会话管理 【设计冻结】

**功能**：连接/会话状态机、心跳，可靠有序/不可靠/不可靠最新三类通道，字节流序列化（帧封装/分片/重组/校验/去重）。**消息语义归上层**——引擎不做内置网络快照/自动复制（宪法禁边 Network→ECS/Scene）。

**规划接口**（8 叶：contracts / session_manager / message_plane / io_worker / wire_codec / reliability_layer / transport_backends / module_lifecycle）：

- `CreateSession / DestroySession / Listen / Connect / Disconnect / GetConnectionState`（返回值=命令受理，终态经事件对账）
- `SendMessage(ConnectionHandle, channelId, payload)` / `PollMessages(SessionHandle, FrameArena&)`
- `Update(FrameTime)` 只做水位统计与状态机推进，不搬运消息

**关键设计**：零第三方网络库——UDP 可靠层自研 + TCP 封装 + Loopback 三形态；自建 [Network] 收发线程，Game 侧只经队列端点交互。

---

### 4.13 Navigation —— 导航网格与寻路 【设计冻结】

**功能**："几何输入 → 网格烘焙 → 路径点序列输出"。体素化→区域划分→轮廓提取→多边形网格，加 FindPath/RaycastNav/ProjectPoint 查询。**v1 自研，不引入 recast/detour**。

**规划接口**（7 叶：contract / navmesh_store / build_scheduler / voxelizer / poly_mesh_builder / path_query / module_lifecycle）：

- `Init(NavConfig)`、`BeginBuild(NavBuildDesc) -> NavBuildHandle`、`GetBuildState / CancelBuild / TakeBuildResult -> NavMeshHandle`
- `FindPath -> Result<PathView>`、`RaycastNav`、`ProjectPoint`、`RegisterNavMesh / ExportBaked`

**关键设计**：世界静态几何由上层拉取后以值语义 span 注入——不查 Scene/ECS，路径应用归上层；tile 并行烘焙走 Core JobSystem，产物发布后只读不可变，查询无锁；App 消费面经服务接口注入（无静态依赖边）。

---

### 4.14 Input —— 输入采集与抽象分发 【设计冻结】

**功能**：OS 原始输入（键盘/鼠标/手柄/触控/文本）→ 引擎统一抽象事件 + 双缓冲轮询快照。不做动作映射层（v1）、UI 焦点、手柄震动、IME、录制回放。

**规划接口**（6 叶：input_types / translator / snapshot_aggregator / device_manager / event_publisher / input_runtime）：

- `Init(InputConfig)`；`PumpPlatformEvents()`（帧尾）/ `AggregateFrame()`（帧首）——主循环必须成对驱动
- `GetSnapshot() -> InputSnapshot`（POD ≤1KB）+ 谓词 `IsDown / WasPressed / WasReleased`
- 离散事件（按下/释放）经 Core 事件总线发布；服务注入通道 `IInputServices` 供 Editor/App

**关键设计**：Input 目录内零平台条件编译——原生事件泵由 Core 平台子层提供；MouseMove 等连续量不发离散事件（防事件风暴），走快照 delta；设备热插拔断开时强制释放边沿，防"卡键"。

---

### 4.15 UI —— UI 数据模型与布局求值 【设计冻结】

**功能**：UI 元素的 ECS 组件（树层级/锚点/视觉/文本/交互态）+ 每帧求值逐元素布局结果（屏幕矩形+绘制原语描述）。**只产数据，不画**——绘制归上层经 ECS 拉取。

**规划接口**（4 叶：ui_primitives / graphic_lifecycle / layout_system / module_lifecycle）：

- 六个 POD 组件（典型全量 ≈296B/元素）+ `UiViewportRect` 单例
- 纯函数原语：`ResolveRect / MeasureText / HitTest`
- `Init(UiConfig)` / `RegisterUiSystems()`（布局系统跑在 PreRender 组）；`EnsureGraphicLoaded(Guid) / ReleaseGraphic(Guid)`

**关键设计**：两条硬红线——① UI 零 ImGui 符号（ImGui 仅限编辑器层，出现即构建失败）；② UI 零渲染符号（不 include Renderer，消费方拉取 UiLayoutResult）。交互态由上层 App 写入，UI 只读。

---

### 4.16 Localization —— 本地化文本与资源检索 【设计冻结】

**功能**：登记经 Asset 装载的多语言表；键查询文本（回退链 + 最小 `{n}` 槽位替换）；资源 GUID → 当前语言变体 GUID 映射；运行时热切换（排定→下帧同步点原子提交→LanguageChanged 事件）。

**规划接口**（6 叶：contract / loc_store / loc_assembly / switch_engine / loc_query / module_lifecycle）：

- `LoadTable(Guid, LanguageTag) / ReleaseTable`
- `SetLanguage(tag)`（仅排定，下帧生效）/ `GetSwitchState`
- `GetText(TextKey, FrameArena&)` / `GetTextView(TextKey)`（零拷贝票据）/ `GetTextFormat` / `QueryLocalizedGuid(canonical)`

**关键设计**：纯数据服务——零实体遍历、零文件 IO、零呈现；消费通道 = 服务注入而非静态依赖边；切换一致性用 epoch 代际 + 旧表延迟一个同步点出清，保证无撕裂读。

---

### 4.17 Streaming —— 流式加载纯调度层 【设计冻结】

**功能**：接收上层注入的流式请求（值语义优先级权重），做优先级排序、每帧派发预算、排队/取消、驻留策略映射。**实际加载全部委托 Asset**——零自有 IO、零自有线程（调度全在 Game tick）、零事件发布（完成感知靠轮询）。

**规划接口**（8 叶：contract / service_shell / request_store / dispatch_plane / tick_orchestrator / inflight_tracker / residency_policy / observability_stats）：

- `Submit(span<StreamRequestDesc>) -> Result<StreamBatchHandle>`（整批接受/拒绝）
- `Update(StreamTickDesc) -> StreamTickResult`（每帧唯一调度入口）
- `GetBatchState / GetItemFailure / UpdatePriority / Cancel / SetResidencyPolicy / QueryStreamStats`

**关键设计**：派发回执用 Asset 的类型擦除票据 `ErasedLoadHandle`；默认每帧派发 8 个 + aging 饥饿补偿；驱逐唯一执行权归 Asset LRU，Streaming 只经意图面影响驻留。App 消费面经服务接口注入。

---

### 4.18 Editor —— ImGui 编辑器 【设计冻结】

**功能**：停靠式编辑器（层级/Inspector/资产浏览器/控制台/性能面板/Gizmo/Play-In-Editor）。定位是"引擎第一个用户"——只用各模块公共接口，不开后门。面板内部设计不冻结，接口面刻意最小。

**接口**（13 叶：lifecycle / imgui_backend / panel_registry / selection_command / play_mode / 五个功能面板 / viewport_camera / gizmo / physics_debug_view）：

- `EditorInit(EditorContext)`：服务注入通道（IWorldServices/ISceneServices/IAssetServices/IRendererServices/IPhysicsServices/IInputServices + 窗口绑定）
- `EditorTick(FrameTime) / EditorShutdown() / EditorSetVisible(bool)`
- 发布事件：EditorSelectionChanged / EditorPlayModeChanged / EditorRequestExit
- Play 契约：**Scene SnapshotWorld 必须先行** → App 切系统调度集 → 播放 → RestoreWorld 原子还原

**关键设计**：
- ImGui 符号仅限 `src/editor/` 与 Core 调试覆盖层（机读白名单，越界构建失败）。
- **GE_WITH_EDITOR 构建期裁剪**：OFF 时 App 不链接 editor/ImGui 目标代码、帧循环不含 EditorTick——三配置口径（可见/隐藏/完全移除）。
- 编辑器不发明自有场景格式，只持久化 .keditor 布局与偏好。

---

### 4.19 App —— 装配器与主循环驱动器 【设计冻结】

**功能**：按 DAG 顺序装配全部模块、注入服务、驱动帧循环、平台生命周期转发、命令行/打包清单。无任何领域逻辑，全部价值在**装配顺序与生命周期正确性**。

**规划接口**（4 叶：platform_entry / config_source / assembler / mainloop_driver）：

- `EngineMain(EngineConfig) -> ExitCode`（ExitCode 收窄为 {0=正常, 1=用户退出, 3=初始化失败}）
- 游戏以静态注册插件接入：`IGameModule` ABI（RegisterComponents/RegisterSystems/OnUpdate/OnShutdown）
- 装配/主循环/关停流程见本文第 3 节

**关键设计**：RAHI 设备生命周期归 Renderer 内部（App 永不直调 CreateDevice）；模块生命周期唯一归 App；失败分流（基础层失败即退出 / Scene 可降级 / Editor 失败软降级）。

---

## 5. 一页速查表

| 模块 | 层 | 一句话职责 | 当前状态 | 上层谁在用 |
|---|---|---|---|---|
| Math | L0 | 全引擎唯一数值定义点 | ✅ 已实现+测试 | 所有模块 |
| Core | L0 | 平台吸收 + 内存/任务/事件/句柄 | ✅ 已实现+测试 | 所有模块 |
| ECS | L0 | Archetype 实体数据存储与查询 | ✅ 已实现+测试 | Scene/Renderer/Physics/Editor/App |
| Profiler | L0 | 低侵入性能观测（只依赖 Core） | ✅ 已实现+测试 | 13 个业务模块打点 |
| RAHI | L0 | GPU 硬件抽象（Vulkan 隔离墙） | 🔶 契约已落盘 | Asset/Renderer/App |
| Asset | L1 | 资源生命周期（GUID/异步/LRU） | 🔶 契约已落盘，部分实现 | Renderer/Physics/Scene/Editor/App |
| Scene | L2 | 关卡/层级/序列化/Prefab/切换 | 🔶 契约已落盘 | Editor/App |
| Renderer | L1 | 帧图渲染前端 | 📐 设计冻结 | Editor/App |
| Physics | L2 | Jolt 封装与物理编排 | 📐 设计冻结 | Editor/App |
| Animation | L2 | 动画采样求值 | 📐 设计冻结 | Editor/App |
| Audio | L2 | 最小混音输出 | 📐 设计冻结 | 仅 App |
| UI | L2 | UI 组件与布局求值（只产数据） | 📐 设计冻结 | 仅 App |
| Network | L2 | 传输层与会话（不做快照同步） | 📐 设计冻结 | 仅 App |
| Navigation | L2 | 导航网格烘焙与寻路 | 📐 设计冻结 | 无（服务注入） |
| Input | L1 | 输入采集与抽象分发 | 📐 设计冻结 | Editor/App |
| Localization | L1 | 多语言文本/资源检索 | 📐 设计冻结 | 无（服务注入） |
| Streaming | L1 | 流式加载调度（加载委托 Asset） | 📐 设计冻结 | 无（服务注入） |
| Editor | L3 | ImGui 编辑器（可构建裁剪） | 📐 设计冻结 | 仅 App |
| App | L4 | 装配器 + 主循环驱动器 | 📐 设计冻结 | 无（终点） |

**已落盘的公共契约头**：`include/math/`（7）· `include/core/`（10）· `include/ecs/`（2）· `include/profiler/`（6）· `include/rahi/`（2）· `include/asset/`（6）· `include/scene/`（9），共 42 个头文件。

---

## 6. 贯穿全引擎的六条工程纪律

1. **代际句柄防悬垂**：所有跨帧引用都是 `Handle{index, gen}` 弱票据，失效即返回失败，不崩溃。
2. **稳态零堆分配**：帧循环内用 FrameArena/池分配器；每个模块有独立 MemTag 核账。
3. **Result + 分段错误码**：不用异常；错误码 0x0001~0x0013 按模块分段全局登记；RELEASE 禁 Unwrap。
4. **线程创建白名单**：只有 6 处可自建线程，其余并行走 Job System；`Wait` 必须带超时。
5. **v1-frozen / v1-evolving / internal 三档 ABI**：冻结面改动要过评审，演进面只增不改，internal 不出模块。
6. **低依赖 + 服务注入**：能不建静态依赖边就不建（Navigation/Localization/Streaming 均为服务注入消费），依赖边变更必须三处权威源同步（engine_rules.yaml ↔ 01_modules_dag.md ↔ global_deps.md）。

---

## 7. 深读指引（原始文档地图）

| 想了解 | 去看 |
|---|---|
| 项目定位、验收标准、非目标 | `docs/00_overview.md` |
| 依赖 DAG 权威边清单、禁边 | `docs/01_modules_dag.md`、`rules/engine_rules.yaml`、`docs/global_deps.md` |
| 分层职责与接口契约 | `docs/02_layers_contracts.md` |
| 全部规则条目（编号宪法） | `docs/03_constitution.md`、`rules/engine_rules.yaml` |
| 内存/线程/GPU 同步三大模型 | `docs/04_memory_thread_gpu.md` |
| 资源管线/场景序列化/ECS 详设 | `docs/05_asset_scene_ecs.md` |
| 性能红线与预算 | `docs/06_performance_redlines.md` |
| 某模块的完整设计 | `docs/<模块名>_module_detailed_design.md` |
| 某模块叶子拆分与逐叶设计 | `docs/<模块名>/split_L1.md` + `docs/<模块名>/<叶子>_detailed_design.md` |
| 人工仲裁记录 | `docs/arbitration_records/`（69 份） |
| 里程碑计划 | `docs/08_roadmap.md` |
| 流水线当前进度（机读） | `docs/pipeline_state.json`、`docs/pipeline_status.md` |
