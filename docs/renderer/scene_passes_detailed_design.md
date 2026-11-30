# Renderer 叶子详细设计：scene_passes（场景 Pass 集）

> 文档版本：v1.1（2026-11-29 初版 v1；2026-11-28 工单包 ⑧ 决议回填）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/renderer_module_detailed_design.md` v1.1 —— 映射小节：§2.3（内建 Pass 清单前 4 项）、§4.2（录制段）、§5（材质 fallback 行·消费侧）、§6（Pass 录制预算）、§8（排序消费侧测试）
> 拆分文档：`docs/renderer/split_L1.md` —— 对应条目：REND-2a（§3 第二层）；拓扑位置与特化禁令见其 §4/§5
> 模块级契约头：`renderer_common_types.h`（非叶子；RenderViewSet/实例 SOA 块消费——v1.4 多 View 化）
> 行数预算：**≤500 行**（拆分预估业务 C++ ≈440：ShadowCSM ≈130 + DepthPrepass ≈80 + ForwardOpaque ≈110 + ForwardTransparent ≈120）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **待评审** | 精细设计初版，待 guardian 校验；特别校验项：RD-ARB-3（2 级联 CSM 当前口径，叶内不设子块）、调试顶点池禁读写（特化禁令） |
| R2 | **决议回填（工单包 ⑧）** | RD-L-09 人工决议落地（路线①，2026-11-28，归档 LEAF-BATCH2-ARB6-10.md）：深度复用采纳——DepthPrepass 与 ForwardOpaque 共享深度目标，经 RenderTargetPool 池化分配；shadow/depth 目标物理生命周期表述随 GPU-R06 v1.4 细则同步（池化租借+代际失效）；Pass 录制面与排序消费契约不变 |

---

## 1. 模块定位与边界

### 1.1 单一职责
消费 RenderViewSet 场景数据的 4 个内建 Pass 的 setup/execute 录制实现：ShadowCSM（2 级联，RD-ARB-3 当前口径）、GBuffer-lite（前向 DepthPrepass）、ForwardOpaque、ForwardTransparent。

### 1.2 明确不做什么（边界裁剪）
- 不做帧图机制本身（声明模型/屏障推导归 fg_declare/fg_compile）；
- 不做材质变体逻辑（归 material——Pass 只调 BindMaterial）；
- **禁止读写调试顶点池**（归 post_passes 的 DebugOverlay 只读通道，split_L1 §5 特化禁令）；
- 不做排序语义决策（extract 唯一定义点，RD-ARB-5——本叶只消费已排序列表，**不重排**）；
- 不做后处理/呈现链 Pass（post_passes）；
- 后处理参数不属于本叶消费面。

### 1.3 依赖上下
- **允许依赖**：模块内 fg_declare（builder 声明面）、material（BindMaterial）、common_types（RenderViewSet/实例块）；外部 RAHI（CmdBuffer 录制抽象面）、Math（级联投影/矩阵派生）、Profiler；
- **禁止依赖**：split_L1 §5 统一禁令全集；debugdraw 符号零引用（特化）。

---

## 2. 对外公开 API 契约

> 线程标注（THR-R01 继承）：全部 **[Render]**（execute 录制；禁止写 ECS/游戏状态——父详设 §2.3 PassDesc 契约）。
> ABI 档位：Pass 录制实现 **v1-evolving**（Pass 清单档位）；无模块外直接公共面——注册载体经 fg_declare.RegisterBuiltinPass（lifecycle Init 期注册，本叶不自行暴露入口）。
> **v1.4 多 View 化注记**：execute 的 RenderView 消费参数随 RenderView → RenderViewSet 修订（fg_declare §2，工单包 ⑨）；本叶录制实现按 View 粒度消费，排序消费契约逐 View 不变。

```
—— 内部面（每 Pass 一对，经 fg_declare PassDesc 载体注册）——
ShadowCSM:
  setup(builder): 声明 N 张 shadow depth 虚拟目标（N = RendererConfig.shadowCascade = 2，RD-ARB-3）
  execute(params, CmdBuffer*, RenderView&): 级联裁剪（Math 派生）→ 深度录制（BindMaterial SHADOW 变体）
DepthPrepass（GBuffer-lite 前向路径）:
  setup: 声明深度虚拟目标（**v1.4 RD-L-09 落定：与 ForwardOpaque 共享同一深度虚拟目标**——
         经 RenderTargetPool 池化分配，预通道写入、Opaque 读取复用，省一次深度 pass 带宽）
  execute: 深度预通道录制（无材质绑定变体，最小状态）
ForwardOpaque:
  execute: 消费 RenderView.opaqueList（front-to-back 已排序——消费不重排）→ BindMaterial → draw
           （**v1.4：读取 DepthPrepass 共享深度目标**——经池化分配，见 §3）
ForwardTransparent:
  execute: 消费 RenderView.transparentList（back-to-back→front 已排序）→ BindMaterial → draw
```

**错误码归因**：无自有错误码；BindMaterial 失败语义（fallback 粉红）由 material 叶定义，本叶消费侧透传。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- Pass 参数 T 驻 FrameArena（fg_declare setup 载体约定）；实例 SOA 块只读消费；
- **禁止持有**：调试顶点池任何指针（禁令）；材质句柄外的裸资源指针；跨帧缓存 RenderView/CompiledFrame 引用；ECS 指针；
- shadow/depth 虚拟目标物理实体生命周期归帧图（fg_compile resourcePlan → 执行侧获取，GPU-R06）。**v1.4 修订注记（工单包 ⑧）**：非池化目标随建随毁；池化目标经 RenderTargetPool 租借跨帧复用、重建期代际失效不销毁（GPU-R06 v1.4 细则，fg_compile §3.1）——本叶仍零物理资源所有权；DepthPrepass 与 ForwardOpaque 共享深度目标经池化分配（RD-L-09 落定）。

---

## 4. 关键时序流程

- **初始化**：无自有 Init（lifecycle 经 fg_declare 注册表注册 4 个 declareEntry）；
- **每帧**：fg_execute 按 passSequence 分发 → setup 期已声明虚拟资源（深度目标 = DepthPrepass/Opaque 共享池化项，v1.4）→ execute：遍历 RenderView 对应列表 → BindMaterial（SHADOW/DEBUG/默认变体关键字组合）→ CmdBuffer 录制 draw；
- **异步**：4 个场景 Pass 均为主队列（无 async 声明）；
- **销毁**：无自有资源；重建期虚拟目标随帧图重建（消费侧——v1.4：非池化随建随毁，池化目标经代际失效+重新租借）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| BindMaterial 返回粉红 fallback | 消费侧透传（不自建兜底），继续录制 | 场景仍可渲染（开发期可见性诊断） |
| Mesh/Material 句柄失效 | RenderView 提取期已过滤；本叶防御性代际再校验 → 跳过该实例 + 计数 | 不崩溃（句柄代际结构性保证） |
| Shadow 能力不足（级联目标创建失败） | 级联数降 0 = 无阴影（C7 保守管线口径）+ DEBUG 计数 | 主渲染路径不受影响 |
| 深度目标声明冲突 | Compile 期报错（fg_compile），本叶 setup 侧无兜底 | 跳帧渲染 |
| 共享池化深度句柄失效（重建期，v1.4） | 代际校验拦截 → 重新租借（fg_compile §3.1 语义）；当帧防御跳过深度复用回退独立声明 + 计数 | 不崩溃 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算/指标 | 依据 |
|---|---|---|
| 4 Pass 录制合计 | 场景侧份额 ≤0.7ms（父详设 1ms 总额内的建议分配：Shadow ≤0.3 / DepthPrepass ≤0.15 / Opaque ≤0.3 / Transparent ≤0.25 之外的差额为容差——分配值，非红线硬分；**v1.4：深度复用落地后 DepthPrepass 份额预期下调**） | 父详设 §6 |
| DrawCall / 三角形 | 消费端预算：≤1500/800 桌面·移动；≤3M/1M（PERF-R01/R03） | 父详设 §6 |
| 复杂度 | O(可见实例数) 线性遍历；排序键比较 O(1)（已排序消费） | — |
| 热点 | BindMaterial 变体查找、CSM 级联裁剪矩阵派生、draw 批量提交 | 父详设 §6 |
| 压测 | 500 物体 PBR @60fps 且 DrawCall<500；GPU Pass 耗时与 RenderDoc 对账 <5%；深度复用带宽节省对账（联动 RenderDoc，v1.4） | 父详设 §6 压测集 + 工单包 ⑧ |

**Profiler 打点注记（S-6-ARB-2 同口径收口，2026-11-28）**：各 Pass 录制耗时打点经模块级 →Profiler 显式边（DAG 已登记合法边）就近打点，stats 叶仅聚合自身——低侵入一致性建议，不强制单方落定（guardian 意见 2）。

---

## 7. 序列化/持久化规则

无自有持久化（注明项）：shadowCascade 等参数来自 RendererConfig（lifecycle），不自行读取配置源。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 4 Pass 声明/录制全链；排序消费断言（opaque/transparent 与 extract 产出序一致——**不重排**验证）；CSM 2 级联裁剪正确性（golden）；DepthPrepass 写 / ForwardOpaque 读共享深度目标正确性（v1.4） |
| 边界 | 空列表（零 draw）；句柄失效实例跳过；级联降 0 路径；DepthPrepass 与 Opaque 深度目标共享池化项租借往返（v1.4，见 §9 RD-L-09 已落定） |
| 异常 | BindMaterial 粉红 fallback 透传；虚拟目标声明冲突 → Compile 失败透传；重建期非池化目标随建随毁 + 池化目标代际失效回退路径（v1.4） |
| 并发 | execute 内零 ECS 写（合规扫描）；录制单线程断言（CmdBuffer 无并发面）；调试顶点池零读写扫描（特化禁令） |

---

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

| # | 决策点 | 跨叶联动 | 说明 |
|---|---|---|---|
| RD-L-08 | ShadowCSM 级联数演进（2→4）与 shadow 目标显存份额 | **联动 stats**（renderTargetBytes 记账）/ **RD-ARB-3 复议通道** | 当前 2 级联 = RD-ARB-3 决议口径；演进触发 = PERF-R03 预算分配复议。**已放行（倾向=维持 2 级联，RD-ARB-3 决议口径）**——2→4 演进触发=PERF-R03 预算分配复议（推荐结论留档，可人工改判） |
| RD-L-09 | DepthPrepass 与 ForwardOpaque 深度复用：独立 depth 目标（当前基线）vs 预通道深度复用 | **联动 fg_compile**（别名策略 RD-L-04）/ post_passes（Tonemap 深度输入面） | 复用可省一次深度 pass 带宽；依赖别名表正确性论证。**已决议（工单包 ⑧，路线①，2026-11-28，归档 LEAF-BATCH2-ARB6-10.md）**——深度复用采纳：DepthPrepass 与 ForwardOpaque 共享深度目标，经 RenderTargetPool 池化分配（fg_compile §3.1）；别名表正确性论证由 fg_compile 屏障推导面承接，post_passes Tonemap 深度输入面不受影响 |
