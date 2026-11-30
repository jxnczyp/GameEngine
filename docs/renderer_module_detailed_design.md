# Renderer 模块详细设计

> 文档版本：v1.1（2026-11-27）　评审状态：**通过**（架构收口官 R2 复审，2026-11-27）
> 【叶子层冻结落卷 2026-11-29】12 叶全部冻结，模块进入拆分后冻结态
> 上位文档：[03 宪法](03_constitution.md)（GPU-R03、DEP-R02/X08）· [04 运行时模型](04_memory_thread_gpu.md) §2.2 · [06 性能红线](06_performance_redlines.md)
> 公共类型引用：Handle/Result/Job/EventBus（[Core](core_module_detailed_design.md)）；TexHandle/BufHandle/PipeHandle/QueueType（[RAHI](rahi_module_detailed_design.md)）；Entity/Query/ChunkView（[ECS](ecs_module_detailed_design.md)）；MeshData/MaterialData（[Asset](asset_module_detailed_design.md)）。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | 不通过 | P1×3（提取线程归属矛盾 / 关停 Destroy 越权 / FrameGraph 标注缺失）+ P2×9 + 工单（提取归属→RD-ARB-6） |
| R2 | **通过** | P1 全部落实（提取改 [Game] S2 内、关停拆分 Destroy 归属+Job 撤销、标注补全）；P2 全部清理；RD-ARB-6/7 登记挂账 |

---

## 1. 模块定位与边界

### 1.1 单一职责
渲染**前端**：把 ECS 数据变换为帧图（FrameGraph）声明，经 RAHI 执行。包含：帧图（Pass 声明/资源生命周期/屏障推导）、可见性剔除、渲染数据提取、材质与相机管理、调试绘制。Renderer 是"场景数据 → GPU 命令的编译器"。

### 1.2 明确不做什么（边界裁剪）
- 不触碰 ECS 可变状态（THR-R05；渲染所需数据全部经只读 QueryView 提取）；
- 不做资源加载/解码/上传决策（Asset 职责；Renderer 只消费 Ready 的句柄）；
- 不做 GPU 内存预算（MEM-R07 账本归 Asset；Renderer 只上报渲染目标占用）；
- 不做游戏逻辑/后处理参数决策（后处理参数是场景数据，由 Scene/游戏配置）；
- 不做 GPU 资源屏障手写（帧图推导，GPU-R03；裸 Pass 准入挂 ARB-D07）；
- 不做 UI 控件（ImGui 属 Editor；运行时 HUD 仅经调试绘制通道）。

### 1.3 依赖上下（对照 DAG）
- **本模块依赖**：RAHI、Asset、ECS、Core、Math（`Renderer → [RAHI, Asset, ECS, Core, Math]`，全图最宽的合法边集）；
- **允许依赖本模块**：Editor、App；
- **禁止的跨模块调用**：Renderer 调用 Scene/Physics/Editor/App（DEP-R02 / banned_edges）；渲染所需组件类型由本模块注册（MeshRenderer 等），但**不得反向要求 Scene 认识它们**（Scene→Renderer 禁令同源 banned_edges；02 §5 X08 为 Scene→Physics 条目，勿混用）；帧图之外手写 Vulkan barrier 禁止（GPU-R03）。

---

## 2. 对外 API 契约

> 线程标注：**提取 [Game]**（S2 同步点内，04 §2.2/ECS §4.2 口径；"提取上渲染线程"的诉求 = RD-ARB-6 待仲裁，默认不预设）；帧图编译与录制 [Render]（M3 前允许 [Game] 合并运行，ARB-D08）；查询/统计 [Any]；初始化/资源管理 [Game]。
> ABI 档位：FrameGraph Pass 声明模型/提取接口/DebugDraw 签名 **v1-frozen**；Pass 清单/后处理参数结构 v1-evolving。

### 2.1 相机与视口（v1-frozen）

```
type Camera {
  fovYDeg, aspect, nearZ, farZ; Mat4 worldMatrix;           // 近远裁剪=正值，右手系
  viewport: Rect(u16); clearFlags: ClearFlags{Color,Depth}
}
fn RegisterCamera(World&, Entity, Camera) -> CameraHandle    // [Game]；相机为 ECS 单例集组件
fn MainCameraHandle() -> CameraHandle                        // [Game]；未设置 → Result NotFound
```

### 2.2 渲染数据提取（v1-frozen；THR-R05 核心契约）

```
type FrameExtractDesc { camera: CameraHandle; world: const World&; arena: FrameArena& }
fn ExtractFrame(FrameExtractDesc) -> RenderView              // [Game]（S2 同步点内，04 §2.2）；
                                                             //  O(可见实体数)；线程归属=RD-ARB-6 默认表述
  提取内容：静态/动态网格实例（transform+MeshRenderer）、灯光集（方向/点/聚光）、
  全局环境参数（天空盒 GUID、雾参数——来自 ECS 单例组件）
  契约：提取只读 World（const 引用，编译期阻断写入）；产物写入 DoubleBufferArena
       （调用方传入 arena，Arena 归属帧槽——双帧交替重置，04 §1.1）；
       Asset 句柄引用在提取期经代际校验，失效实例跳过 + DEBUG 告警计数

type RenderView { opaqueList; transparentList; lightList; envParams; frustum; stats }
  // 排序策略：不透明=front-to-back（材质/管线分组），透明=back-to-front——v1-frozen 语义
```

### 2.3 帧图（FrameGraph，v1-frozen 声明模型 / Pass 清单 evolving）

```
type FrameGraphBuilder                                        // 声明类方法全部 [Render]
                                                             //  （M3 前合并运行= [Game]，与提取同帧序）
  fn DeclareTexture(name, desc: TexDesc) -> FgTextureId      // [Render]；虚拟资源：声明读写，物理资源
                                                             //  由帧图按生命周期别名/分配
  fn DeclareBuffer(name, desc) -> FgBufferId                 // [Render]
  fn AddPass<T>(desc: PassDesc{                              // [Render]
      name: string_view
      reads/writes: span<FgTextureId|FgBufferId>             // 读写声明 → 屏障自动推导（GPU-R03）
      async: QueueType?                                      // Compute 异步 Pass 声明（能力缺失降级，C7）
      setup: Fn(builder) -> T                                // [Render]；Pass 参数构造（FrameArena 内）
      execute: Fn(T, CmdBuffer*, const RenderView&)          // [Render] 录制；禁止写 ECS/游戏状态；
                                                             //  CmdBuffer 经 RAHI AcquireCmdBuffer 取得
                                                             // （不透明接口对象定性见 RAHI §2 头注）
  }) -> PassId
fn Compile(FrameGraphBuilder, camera) -> CompiledFrame       // [Render]；剔除+排序+屏障表+资源别名
fn Execute(CompiledFrame) -> Result<void>                    // [Render]；调 RAHI Submit/Present；
                                                             //  DeviceLost 隔离路径见 RAHI §5

内建 Pass 清单（v1-evolving，M3 交付集）：ShadowCSM / GBuffer-lite(前向 DepthPrepass) /
  ForwardOpaque / ForwardTransparent / Skybox / DebugOverlay / Tonemap+Present
裸 Pass：暂无（准入条件挂 ARB-D07；例外将登记于机读 authorization_lists）
```

### 2.4 材质系统

```
type MaterialHandle = Asset 句柄（Asset 段 .kmat）
fn BindMaterial(MaterialHandle, CmdBuffer*) -> Result<void>  // [Render]；签名 v1-frozen
  管线变体：按 关键字集合（如 SKINNED/SHADOW/DEBUG）静态组合，变体表在初始化期注册
  （变体表/参数块结构 = v1-evolving；上限 256 变体，超限编译期报错）
  失败路径：Pipeline 缺失 → fallback 粉红管线（RAHI §5 联动）+ DEBUG 告警计数
```

### 2.5 调试绘制（v1-frozen）

```
fn DebugDrawLine(Vec3 a, Vec3 b, Color c, f32 life=0)        // [Game][Render]；写入调试顶点池
fn DebugDrawBox(AABB, Color, life); DebugDrawSphere(Sphere, Color, life)
fn DebugDrawText(Vec3 pos, string_view, life)                // Release 构建整体裁剪（宏开关）
契约：调试顶点池 = 双缓冲交换（当帧池 [Game] 写 → DebugOverlay Pass [Render] 读，
     04 §2.3 双缓冲通道）；life>0 的持久项存自旋保护的有界环形缓冲（≤64KB，溢出淘汰最旧）；
     不可用于运行时 UI（DEP-R07 边界）
```

### 2.6 观测与错误码 — v1-evolving

```
type RenderStats { u32 drawCalls; u32 instances; u64 triangles;
                   f64 extractMs, compileMs, recordMs, submitMs;
                   u32 visibleCount, culledCount; u64 renderTargetBytes }
fn QueryRenderStats() -> RenderStats                         // [Any]；PERF-R01/R03 红线数据源
事件：StatsBudgetBreach（drawCalls 超 PERF-R01 的 80% 预警线）→ Core 事件总线

错误码 0x0006_xxxx Renderer 段子表（复用 Core 通用段范围：InvalidParam/NotFound 等不经此表）：
  0001 InvalidPassGraph（帧图声明冲突：读写环/缺输出）
  0002 CompileFailed（编译期冲突汇总诊断）
```

### 2.7 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| Camera/RenderView/ExtractFrame/FrameGraph 声明模型（Declare/AddPass/Compile/Execute）/DebugDraw/BindMaterial 签名 | **v1-frozen** |
| Pass 清单、Material 变体表/参数块、RenderStats 字段、后处理参数 | v1-evolving |
| 帧图物理资源别名策略、排序实现、剔除实现（含 SOA 批量 Frustum） | internal |

> **v1.4 修订注记（宪法 v1.4，工单包 ⑨，UE FSceneViewFamily 同构）**：Camera API 由 MainCamera 唯一改为**激活相机集**——`fn SetActiveCameras(span<const CameraHandle>) -> Result<void>`（[Game]；激活集由 App/Editor 维护）/ `fn GetActiveCameras() -> span<const CameraHandle>`（[Game]）；`MainCameraHandle` 降为激活集**便捷面**（返回激活集首个，未设置 → NotFound 语义不变）。上表 Camera/RenderView/ExtractFrame 行的 v1-frozen 表述保留为历史口径；RenderView→RenderViewSet（views 数组）/ExtractFrame 签名→Result<RenderViewSet> 同批修订（权威登记=宪法 v1.4 注记），叶层详设为权威。

---

## 3. 数据模型

### 3.1 提取与双缓冲（04 §2.3 落地）

```
DoubleBufferArena（分配器类型归 Core 分配器族 04 §1.1；实例归属与容量配置归 Renderer）
  每帧槽一份，容量默认 8MB/帧，可配；RenderView 与全部实例数据驻留其中；
  帧 N 与 N-1 交替；渲染线程只读最新完成视图
  所有权：arena 内存归 Renderer 帧槽（Tag=PerFrame 语义，物理分配启动期一次性完成——稳态零分配；
  溢出走 Core FrameArena 溢出链表路径——Core 详设 DoubleBufferArena 契约条目回填 = RD-ARB-7 挂账）
```

- 实例数据布局：SOA 批量块（transform 数组 + mesh 句柄数组 + material 句柄数组对齐排布）——Math 详设 §6 的 SOA 策略落点；
- **禁止持有**：渲染线程缓存跨帧的 ECS 指针（只读快照）；ExtractFrame 产物的指针逃出 RenderView 边界；材质/Pipeline 句柄外的任何裸资源指针。

### 3.2 剔除

```
Worker 并行剔除：实例 SOA 分块 → Job 提交（Core JobSystem，Parallel 队列）→ 每块 SOA Frustum 测试
  （Math §6 批量预算：<50µs @500 物体）；结果位集写回 arena。
可见性层级：视锥剔除（必须）→ 距离裁剪（组件驱动）→ 遮挡剔除（预留，M8+）
```

### 3.3 渲染目标显存

渲染目标/临时 = MEM-R07/06 §2 的份额（**桌面 20% / 移动 15%**），**归 Renderer 管辖不入 Asset 账本**（Asset 详设 §2.3 分母口径；分母总口径若经 A-ARB-7 裁决变更，本节同步回改）。占用上报 = Renderer 本地记账 renderTargetBytes，与 RAHI GpuStats 的 memoryClass 分列对账。交换链重建时全部随建随毁（GPU-R06）。

> **v1.4 修订注记（宪法 v1.4，工单包 ⑧）**：池化目标（RenderTargetPool 管辖）**不随交换链/Device 重建随建随毁**，其句柄经代际失效语义处理（对齐 MEM-R04）；非池化目标随建随毁口径不变。原句保留为 v1 历史口径；权威细则见宪法 v1.4 GPU-R06 修订条目，池化记账口径（renderTargetBytes=池化持有量）与 Destroy 序重排以叶层详设（stats/lifecycle）为权威。

---

## 4. 关键流程时序

### 4.1 初始化

```
App（装配）→ Renderer::Init(RendererConfig{ drawCallWarnRatio=0.8（从 PERF-R01 预算派生，
                                              不硬编码阈值副本——06 §3）, shadowCascade=2, … })
  ├─ RAHI CreateDevice（经 §4.1 RAHI 流程；失败→降级保守管线，C7）
  ├─ 内建 Pass 注册 + 材质变体表构建（shader 字节码经 Asset Ready 后绑定）
  ├─ DebugDraw 池/双缓冲 arena 预分配（Tag=PerFrame）
  ├─ ECS 组件注册：MeshRenderer/Light/Camera/Environment 单例（ComponentSerializerHooks 提供给 Scene）
  └─ 返回 Result<void>；预算 <200ms（不含 shader 编译）
```

### 4.2 每帧（04 §2.2 流水线的 Renderer 侧展开）

```
[Game 帧 N · S2 同步点内] ExtractFrame(camera, world, arenaN) → Job 并行剔除 → RenderView 完成
   （提取属 Game 帧，04 §2.2——M3+ 拆分模式下 Compile/录制在 Render 线程消费最新完成的 RenderView）
[Render 帧 N] Compile(frameGraph, camera) → CompiledFrame（虚拟资源解析/别名/屏障表）
  → Execute(CompiledFrame)：各 Pass execute（录制 CmdBuffer）→ RAHI Submit → Present
  → RAHI FrameBegin(N+1)（下一帧唯一等待点）
回写：RenderStats 更新；DrawCall 超预算 → StatsBudgetBreach 事件（Game 在同步点消费）
```

### 4.3 交换链重建

```
Present 返回 Outdated/SurfaceLost → 置重建标志 → 下帧任意 Pass 边界检查
  → RecreateSwapchain → 渲染目标全部重建（尺寸变化）→ 正常执行；期间不崩溃（GPU-R06）
```

### 4.4 关停（THR-R09 渲染段）

```
停产帧 → 最后一个 CompiledFrame 执行完毕 → 取消/等待剔除 Job（有界超时，Job 撤销段）
→ 自有渲染目标/虚拟资源物理句柄 RAHI Destroy（入帧尾安全队列）
→ 材质/网格等 Asset 句柄经 Asset Release/Unload 归还引用计数（GPU 实体由 Asset evictor
   销毁——Renderer 对 Asset 管辖句柄无 Destroy 权，防双重销毁）
→ RAHI FlushIdle → 帧尾安全队列排空校验 → RAHI DestroyDevice
```

---

## 5. 异常与失败路径

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 相机缺失/句柄失效 | ExtractFrame → Result NotFound | 本帧跳过渲染（Game 逻辑照常）；编辑器面板告警 |
| Asset 句柄失效（提取期/录制期） | 跳过该实例 + DEBUG 计数 | 不崩溃（句柄代际结构性保证） |
| 材质 Pipeline 缺失/编译失败 | fallback 粉红管线 + 告警计数 | 场景仍可渲染（开发期可见性诊断） |
| DrawCall 超红线 80% | StatsBudgetBreach 事件（预警）；超线走 PERF-R01 升级流程 | 不截断渲染；面板红色 |
| 帧图 Compile 失败（声明冲突：同资源读写环） | Result + pass 名称诊断 | 跳过该帧渲染（开发期错误，启动/热载期暴露） |
| DeviceLost/SurfaceLost | RAHI 隔离帧路径（§5）→ Renderer 跳帧重试 | 连续 N 帧 → 上层 Fatal 决策 |
| 剔除 Job 超时 | Wait 超时 → 降级为主线程串行剔除本帧 | 帧时间保底（Math 批量测试足够快，罕见路径） |
| 双缓冲 arena 溢出 | Core FrameArena 溢出链表路径（MEM-R02 降级）+ 面板红色 | 不崩溃；连续 3 帧溢出 = 配置错误信号 |

---

## 6. 性能预算与约束

| 项 | 预算 | 依据 |
|---|---|---|
| ExtractFrame | ≤2ms @500 实体（含剔除 Job 并行） | 07 T4 提取预算；M3 验收 |
| Compile | ≤0.5ms @500 实体 | — |
| 各 Pass 录制合计 | ≤1ms | PERF-R02 render 线程 8ms 预算的分配（Submit/等待另计） |
| DrawCall | ≤1500 桌面 / ≤800 移动；80% 预警 | PERF-R01 |
| 三角形 | ≤3M / ≤1M | PERF-R03 |
| 渲染目标显存 | ≤ 总预算 20%（桌面）/15%（移动）——06 §2 份额 | MEM-R07 联动 |
| 双缓冲 arena | ≤8MB/帧（默认）；溢出=告警 | — |
| 剔除 | SOA Frustum <50µs @500 物体（并行化后 <15µs） | Math §6 联动 |

**热点函数**：ExtractFrame 实例收集（ChunkView SOA 遍历）、剔除、材质排序键比较、DebugDraw 池写入。**性能风险点**：① 透明排序的稳定性（同深度闪烁——排序键加入实体序号，v1-frozen）；② 材质变体组合爆炸（变体表上限 256，超限编译期报错）；③ MoltenVK descriptor 开销（R-ARB-3 联动）。

**压测验收**（M3，进入回归基准）：500 物体 PBR @60fps 且 DrawCall<500（PERF-R01 的 1/3）；手写 barrier=0 审计；Null 后端全帧图跑通；GPU Pass 耗时与 RenderDoc 对账 <5%；30 分钟长跑零泄漏。

---

## 7. 序列化/持久化规则

- Renderer **无自有持久化格式**；渲染相关组件（MeshRenderer/Light/Camera/Environment）的序列化由 Scene 经 ComponentSerializerHooks 遍历（ECS §7 契约）——字段清单由本模块登记，schemaId 沿用 Scene 0x0003；
- 着色器缓存 = 唯一未来持久化项（schemaId 0x0004 预留，ARB-D11 落定前不生效）；
- 组件字段演进规则：新增字段 = Scene schema 小版本；废弃走迁移器（Scene 职责），Renderer 只更新钩子。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 提取 | const World 编译期阻断写入验证；句柄失效跳过计数；双缓冲交替正确性；arena 溢出降级 |
| 帧图 | 虚拟资源别名正确性（生命周期不重叠验证）；读写环检测（Compile 失败诊断）；屏障表 vs RenderDoc 实际屏障一致性；async Compute 降级路径（能力缺失） |
| 剔除 | Frustum 一致性（vs Math golden）；Job 超时降级串行；剔除统计准确性（visible+culled=total） |
| 材质 | 变体组合穷举（256 上限）；粉红 fallback 路径；句柄失效跳过 |
| 排序 | 不透明 front-to-back/透明 back-to-front 序断言；同深度稳定序（实体序号） |
| 调试绘制 | 持久项环形缓冲淘汰；Release 裁剪编译；64KB 上限 |
| 重建 | 交换链重建 1000 次（联动 RAHI 用例）；任意 Pass 边界触发 |
| 性能 | §6 压测项进回归基准；RenderStats 与真实 GPU 对账 |
| 合规 | ECS 写路径扫描（THR-R05——Renderer 编译单元对 World 可变 API 的符号引用应为零）；Scene/Physics 符号零引用（banned_edges）；ImGui 零引用（DEP-R07） |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| RD-ARB-1 | 裸 Pass 准入条件（当前无裸 Pass） | ARB-D07 / GPU-R03 | M3 前裁决；例外须登记 authorization_lists |
| RD-ARB-2 | 渲染线程独立切换点（M3 实施 vs M5 后） | ARB-D08 | 双模式测试矩阵成本 vs 流水线收益 |
| RD-ARB-3 | 阴影方案深度（2 级联 CSM = 当前 vs 点光源阴影完全后置） | 新增 | PERF-R03 预算分配 |
| RD-ARB-4 | 遮挡剔除技术选型（GPU Hi-Z vs 软件光栅） | 07 D1 类 | M8+ 预研项，当前仅预留接口 |
| RD-ARB-5 | 透明排序键精度与稳定序策略（实体序号 = 当前） | 新增 | 深度精度冲突场景的最终策略 |
| RD-ARB-6 | 渲染提取的线程归属（guardian 工单）：A=维持 04 §2.2 现状（提取属 Game 帧 S2 内，[Game]，本文档默认表述）vs B=提取移至 Render 线程（需 ARB-D06 修订 04 §2.2、ECS §4.2 与 THR-R02 关联证据链；收益=缩短 Game 帧尾，代价=World 跨线程冻结握手） | guardian R1 / THR-R02 / 04 §2.2 | 落定前本文档按方案 A 表述 |
| RD-ARB-7 | Core 详设回填 DoubleBufferArena 契约条目（guardian P2-7：Core §2.3 现无该分配器契约，Renderer/Asset 依赖其溢出路径语义） | guardian R1 / Core §2.3 | 文档维护项，非裁决项；随 Core 下一版回填 |
