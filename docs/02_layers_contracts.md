# 02 · 分层职责、接口契约与禁止跨模块调用清单

> 上位文档：[01 模块DAG](01_modules_dag.md)　规则权威源：[03 宪法](03_constitution.md)
> 本文给出每层每个子系统的：职责边界、对外接口契约（签名级）、禁止行为清单。

---

## 0. 接口契约通用规约（API-R01~R04）

适用于**所有**模块的公共接口，逐条违反均构成违规：

1. **API-R01**：公共接口只允许使用值语义类型、引擎句柄（`Handle<T>`）、`std::span`/`std::string_view`；**禁止**在公共接口中返回/持有裸指针到模块内部对象（API-R02 见下）。
2. **API-R02**：内部实现类（`*Internal`、Pimpl）不得出现在公共头文件；模块对外只暴露抽象接口或自由函数。
3. **API-R03**：接口版本兼容——已发布的公共接口**签名不可修改**；只允许：新增带默认参数的重载、新增新函数、废弃标记（`[[deprecated]]`）后走两个里程碑再移除。破坏性变更需人工仲裁（ARB-D06）。
4. **API-R04**：错误处理——同步接口用返回值（`Result<T>` 或错误码）；异步接口用回调/`std::future`；**公共接口禁止抛异常**（内部可用，边界必须拦截；`-fno-exceptions` 平台以错误码路径编译验证）。
5. **API-R05**：跨模块通信只允许三条通道（数据拉取 / 事件总线 / 服务注入，见 01 §6）。

---

## 1. L1 核心系统层

### 1.1 Core

**职责**：平台差异吸收（窗口、动态库、文件系统、路径、线程原语）、内存分配器族、引擎容器（哈希表、动态数组、代际句柄）、日志分级、时间/时钟、Job 任务系统、CPU 性能打点、事件总线、序列化二进制基元读写。

**对外接口契约**（示例签名，定义意图而非实现）：

```cpp
// 内存
void*   MemAlloc(size_t size, size_t align, MemTag tag);
void    MemFree(void* ptr);
MemStats MemQueryStats(MemTag tag);          // 按标签统计，用于红线监控

// 任务系统
JobHandle Submit(JobDesc desc);              // desc: fn, 依赖列表, 队列类型
void      Wait(JobHandle h);
uint32_t  WorkerCount();

// 事件总线（单向，发布者不知订阅者）
SubToken  Subscribe(EventId id, Fn<void(const Event&)>);
void      Publish(EventId id, const Event& e);

// 时间
FrameTime BeginFrame();                      // delta、缩放、帧号
```

**禁止**：
- 依赖任何其他模块（连 Math 都不依赖）；
- 在 Core 中出现渲染/游戏/资源概念；
- 公共接口中直接暴露平台句柄类型（`HWND`/`NSWindow*` 须包成 `PlatformWindow`）。

### 1.2 Math

**职责**：`Vec2/3/4`、`Mat3/4`、`Quat`、`AABB`、`Sphere`、`Frustum`、`Plane`、`Ray`、`Rand`（确定性随机流）、常用曲线/缓动。Header-only 优先，可内联 SIMD。

**契约**：所有类型为平凡可拷贝（trivially copyable），**可安全 memmove 序列化**（场景序列化依赖此性质）；坐标约定：**右手系，Y-up，米为单位**，与 glTF/Jolt/MoltenVK 对齐。

**禁止**：依赖 Core；出现任何分配行为；出现平台分支。

### 1.3 RAHI（渲染硬件抽象层）

**职责**：将 Vulkan 封装为与后端无关的 API：逻辑设备、交换链、命令缓冲录制、Pipeline/Shader/Buffer/Texture/Sampler 句柄、上传队列、同步原语包装、能力查询与降级。**本模块是全引擎唯一 include Vulkan 头文件的地方（DEP-R04）**。

**核心契约**：

```cpp
// 一切 GPU 资源都是句柄，禁止裸指针出 RAHI
using TexHandle  = Handle<Texture>;   // 32位 index + 32位 generation
using BufHandle  = Handle<Buffer>;
using PipeHandle = Handle<Pipeline>;

RhiDevice*  RhiCreate(const DeviceDesc&);    // desc 指定后端：Vulkan/Null

// 录制：命令缓冲按帧池化，每帧重置
CmdBuffer*  AcquireCmdBuffer(QueueType q);   // Graphics / Transfer / Compute
void        CmdBindPipeline(CmdBuffer&, PipeHandle);
void        CmdBindVertexBuffers(CmdBuffer&, Span<BufHandle>);
void        CmdDrawIndexed(CmdBuffer&, ...);
void        CmdSetDebugLabel(CmdBuffer&, ...);  // 调试命名强制支持

// 上传
UploadTicket EnqueueUpload(UploadDesc);      // 异步，回调在提交点触发
```

**禁止**：
- 引入任何场景/实体/资产概念（不知道什么叫 Mesh、什么叫 Entity）；
- 自行决定资源生命周期——销毁由上层通过显式 `Destroy(handle)` + 帧尾安全队列执行；
- 平台后端 ifdef 泄漏到公共头文件（后端选择走 `DeviceDesc`）。

### 1.4 ECS

**职责**：Archetype 存储、实体生命周期（代际句柄）、查询迭代、组件增删（结构变更命令队列）、系统注册与调度（读写集声明）、单例组件。详设见 [05](05_asset_scene_ecs.md)。

**契约要点**：实体 `Entity{u32 index, u32 gen}`；组件访问经 `World::Get<T>(Entity)` 返回 `T*`，仅在当帧同步点内有效（ECS-R04）；公共 API 不暴露 archetype 内部指针。

**禁止**：依赖 RAHI/Asset/Scene——ECS 不知道"贴图"和"关卡"是什么；系统内开线程（并行由 Job 系统与调度器承担，THR-R06）。

### 1.5 Asset

**职责**：GUID 注册表、资源生命周期（引用计数 + LRU + 常驻标记）、异步加载管线（IO 线程池 → 解码 → 上传）、依赖图拓扑加载、热重载、导入器（glTF/贴图，内部使用 tinygltf/stb）。详设见 [05](05_asset_scene_ecs.md)。

**契约要点**：`AssetHandle<T> Load<T>(Guid, LoadFlags)` 立即返回、可查询状态；`SetPinned(Guid, bool)` 常驻标记；加载失败路径必须显式状态化（`Failed` + 原因），不得静默返回空对象。

**禁止**：依赖 Renderer/ECS/Scene；在主线程做同步 IO（除启动关键路径白名单）；解码失败的静默降级。

### 1.6 Renderer

**职责**：帧图（FrameGraph）声明式 Pass 管理、可见性剔除、材质/着色器管理、相机与视口、渲染数据提取（从 ECS 拉取）、调试绘制接口（线框/文本，供 Editor 与游戏内调试）、GPU 资源与 Asset 句柄的绑定。

**契约要点**：

```cpp
// 帧提取：Renderer 只读 ECS，不回写游戏状态（THR-R05）
void RenderFrame(WorldView& world, const Camera& cam);

// 调试绘制（Editor 与调试用，Release 包可整体裁剪）
void DebugDrawLine(Vec3 a, Vec3 b, Color c, float life);
```

**禁止**：依赖 Scene/Physics（渲染所需数据全部经 ECS 组件与 Asset 句柄获得）；在 Renderer 中修改 ECS 组件数据；绕过帧图直接录制裸命令（一次性提交须经 FrameGraph 的"裸 Pass"扩展点，ARB-D07）。

---

## 2. L2 场景层

### 2.1 Scene

**职责**：关卡（Level）作为实体的容器与持久化单元、Transform 层级（父子变换）、场景图遍历、实体序列化格式与版本迁移、Prefab 实例化、场景切换（切换期间的结构变更事务）。

**契约要点**：

```cpp
LevelHandle LoadLevel(Guid levelAsset);      // 异步，事务式切换
Entity      InstantiatePrefab(Guid prefab, TransformPayload xform);
// 序列化：文本格式（调试友好）.kscene / 二进制运行时格式，schema 带版本号
```

**禁止**：依赖 Renderer/RAHI（场景数据不含任何渲染专有字段；渲染相关组件如 `MeshRenderer` 的数据部分由 Asset/Renderer 侧定义组件类型并注册到 ECS——**组件定义可以位于 Renderer 模块**，Scene 只做通用序列化）；直接调用 Physics API（物理组件由 Physics 模块注册，Scene 仅序列化其 Payload）。

### 2.2 Physics

**职责**：Jolt 世界封装、`RigidBody/Collider` 组件的同步（ECS 变换 ↔ 物理体）、步进调度、Raycast/Sweep/Overlap 查询 API、碰撞事件到引擎事件总线的转换。

**契约要点**：Jolt 类型（`JPH::*`）不出现在公共头文件（DEP-R06）；步进频率固定 60Hz + 插值（可配置，改动走仲裁）；碰撞回调只在物理线程产生事件，主线程在同步点消费（THR-R07）。

**禁止**：依赖 Renderer/Scene；在步进回调内直接修改任意 ECS 组件（经命令队列缓冲）。

---

## 3. L3 编辑器层

**职责**：ImGui 停靠式编辑器：层级/Inspector/资产浏览器/控制台/Gizmo/播放模式（Play-In-Editor）/场景与 Prefab 的可视化编辑/性能面板（读取红线监控数据）。

**契约要点**：编辑器通过 ECS/Asset/Scene/Renderer 的**公共接口**工作，与运行时游戏共用同一套 API——**编辑器是引擎第一个"用户"**，禁止为编辑器开后门直改内部状态；Play-In-Editor 通过场景快照 + 恢复实现（不回滚物理世界，仅回滚 ECS 序列化态 + 资产句柄）。

**禁止**：依赖 RAHI；在编辑器代码里做运行时性能敏感路径；ImGui 依赖泄漏到 L2 以下模块（DEP-R07）。

---

## 4. L4 应用层

**职责**：平台入口（`main`/`AppDelegate`/`AndroidActivity` 薄壳）、引擎装配（创建各模块、按 DAG 注入服务）、主循环驱动、命令行参数、打包清单（asset 包、shader 缓存）、平台生命周期事件（前后台切换、暂停）转发。

**契约要点**：App 不含任何玩法逻辑；游戏项目以"插件模块"形式接入（游戏代码依赖引擎各模块，由 App 装配层加载），引擎本体不感知具体游戏。

**禁止**：直接调用 RAHI 细节 API（走 Renderer）；绕过装配层在各模块间自行传递指针。

---

## 5. 禁止跨模块调用清单（汇总表）

> 此表是校验 Agent 的核心输入之一，与 `rules/engine_rules.yaml` 的 `banned_includes`/`banned_edges` 同步。**"A 调 B"指 A 的任何编译单元 include B 的头文件或调用 B 的符号。**

| # | 禁止的调用 | 规则 | 校验方式 |
|---|---|---|---|
| X01 | Core/Math 调用任何其他模块 | DEP-R01 [AUTO] | include 图扫描 |
| X02 | 任何 L1 模块调用 Scene/Physics/Editor/App | DEP-R02 [AUTO] | include 图扫描 |
| X03 | RAHI 之外出现 Vulkan 原生符号（`vk*` 函数、`Vk*` 类型） | DEP-R04 [AUTO] | 符号扫描（预编译头黑名单） |
| X04 | Physics 之外出现 `JPH::` 符号 | DEP-R06 [AUTO] | 同上 |
| X05 | Editor 之外出现 `ImGui::` 符号（调试覆盖层豁免点见 DEP-R07 例外清单） | DEP-R07 [AUTO] | 同上 |
| X06 | Asset/Renderer 之外出现 stb / tinygltf 符号 | 白名单边界 [AUTO] | 同上 |
| X07 | ECS 组件类型内出现裸指针/`std::unique_ptr` 成员 | ECS-R02 [AUTO] | 组件注册表静态反射检查 |
| X08 | Scene 调用 Physics API（序列化 Payload 除外，经注册表中转） | DEP-R02 派生 [AUTO] | include 图扫描 |
| X09 | 公共接口返回模块内部对象裸指针 | API-R01/R02 [AUTO+ARB] | 抽象语法扫描（启发式）+ 评审 |
| X10 | 运行时游戏路径调用 ImGui（调试覆盖层豁免） | DEP-R07 [ARB] | 运行时路径标注 + 抽查 |
| X11 | 主循环稳态路径调用通用堆分配（`malloc/new` 直呼，Core 分配器除外） | MEM-R05 [AUTO] | 分配器标签 + 打点回归 |
| X12 | 非 RAHI 模块直接创建/销毁 GPU 资源 | RAHI 隔离 [AUTO] | 符号扫描 |

**豁免机制**：所有 `[AUTO]` 规则支持在 YAML 中登记显式豁免（文件路径 + 理由 + 过期里程碑），豁免过期自动重新报警。
