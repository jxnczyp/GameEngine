# Renderer 叶子详细设计：post_passes（呈现链 Pass 集）

> 文档版本：v1（2026-11-29）　评审状态：**待 guardian 评审**
> 父详设：`docs/renderer_module_detailed_design.md` v1.1 —— 映射小节：§2.3（内建 Pass 清单后 3 项）、§1.2（HUD 边界行）、§2.5（消费侧契约）、§4.3（Present 出口）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：`docs/renderer/split_L1.md` —— 对应条目：REND-2b（§3 第二层）；拓扑位置与特化禁令见其 §4/§5
> 模块级契约头：`renderer_common_types.h`（非叶子；envParams/RenderView 消费）
> 行数预算：**≤500 行**（拆分预估业务 C++ ≈300：Skybox ≈80 + Tonemap+Present ≈110 + DebugOverlay ≈110）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **待评审** | 精细设计初版，待 guardian 校验；特别校验项：DebugOverlay 对调试顶点池**只读**（特化禁令）、HUD 唯一通道定性（DEP-R07）、后处理参数禁模块内决策 |

---

## 1. 模块定位与边界

### 1.1 单一职责
不消费场景实例数据的 3 个内建 Pass 的 setup/execute 录制实现：Skybox（消费 envParams 天空盒 GUID）、Tonemap+Present（**Present 为帧尾出口**）、DebugOverlay（**只读**调试顶点池——运行时 HUD 唯一呈现通道）。

### 1.2 明确不做什么（边界裁剪）
- **DebugOverlay 对调试顶点池只读——禁止反向写 debugdraw 池**（split_L1 §5 特化禁令）；
- 不做场景实例数据消费（scene_passes 面）；
- **后处理参数禁止模块内决策**（参数为场景数据，v1-evolving 结构，本叶只消费——详设 §1.2）；
- 不做 UI 控件（ImGui 属 Editor，DEP-R07；HUD 仅经 debugdraw 通道到达本叶呈现）；
- 不做帧图机制/材质变体逻辑。

### 1.3 依赖上下
- **允许依赖**：模块内 fg_declare（builder 声明面）、debugdraw（顶点池**只读**消费）、common_types；外部 RAHI（CmdBuffer 抽象面）、Math、Profiler；
- **禁止依赖**：split_L1 §5 统一禁令全集；material 符号零引用（呈现链无材质变体面——降本叶依赖宽度）。

---

## 2. 对外公开 API 契约

> 线程标注（THR-R01 继承）：全部 **[Render]**（录制；禁止写 ECS/游戏状态）。
> ABI 档位：Pass 录制实现 **v1-evolving**（Pass 清单档位）；无模块外直接公共面——注册经 fg_declare.RegisterBuiltinPass（lifecycle Init 期）。

```
—— 内部面（每 Pass 一对，经 fg_declare PassDesc 载体注册）——
Skybox:
  setup: 声明颜色虚拟目标读写
  execute: envParams.skyboxGuid → RAHI 采样录制（MeshData Ready 句柄消费，Asset 侧语义）
Tonemap+Present:
  setup: 声明交换链目标写
  execute: tonemap 参数（场景数据）→ RAHI Present 录制（帧尾唯一出口）
DebugOverlay:
  setup: 声明交换链/Overlay 目标写 + debugdraw 池只读绑定
  execute: SwapDebugFrame() 只读视图 → 线/框/文本批量录制（CPU 池 → RAHI 每帧上传，池上传经抽象面）
```

**错误码归因**：无自有错误码；Present 层错误（Outdated/SurfaceLost/DeviceLost）经 RAHI Result **透传 fg_execute**（本叶不处置）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- 调试顶点池只读视图：**当帧有效性**（debugdraw 双缓冲约定，04 §2.3 通道的读端）；禁止缓存跨帧池指针；
- 后处理参数结构（v1-evolving）：来自 RenderView.envParams/场景数据，本叶零所有权；
- **禁止持有**：debugdraw 池写句柄（只读面外零接口）；ECS 指针；跨帧 RAHI 物理句柄；
- Present 目标 = 交换链（RAHI 管理），本叶零所有权——交换链重建时随建随毁（GPU-R06，消费侧）。

---

## 4. 关键时序流程

- **初始化**：无自有 Init（lifecycle 注册 3 个 declareEntry）；
- **每帧**：fg_execute 分发 → Skybox（envParams 就绪则录制，否则跳过）→ DebugOverlay（池非空则录制）→ **Tonemap+Present（帧尾出口，末位执行）**；
- **异步**：3 Pass 均为主队列（Present 必须主队列语义）；
- **销毁**：无自有资源；Present 出口返回值交 fg_execute（重建标志/DeviceLost 判定上游化）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 天空盒 GUID 失效（Asset 未 Ready） | 跳过 Skybox Pass + DEBUG 计数 | 清屏色兜底（clearFlags 语义），不崩溃 |
| 调试顶点池空 | DebugOverlay 零开销跳过 | 无录制成本 |
| tonemap 参数缺省 | 场景缺省值消费（evolving 结构默认档） | 不决策、不报错 |
| Present 失败（Outdated/SurfaceLost/DeviceLost） | 透传 fg_execute（重建标志/隔离路径） | 本叶无降级自决 |
| 池视图当帧失效（时序异常） | 防御性代际校验 → 跳过 Overlay + 告警 | 不崩溃 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算/指标 | 依据 |
|---|---|---|
| 呈现链录制合计 | ≤0.3ms（父详设 1ms 总额内建议份额，非红线硬分） | 父详设 §6 |
| DebugOverlay | DrawCall 常数级（池 ≤64KB + 当帧池，批量录制） | 父详设 §2.5 |
| 复杂度 | O(池顶点数) 单遍；Present O(1) | — |
| 热点 | DebugOverlay 批量上传、Tonemap 全屏 draw | — |
| 压测 | 重建 1000 次 Present 路径稳定；Null 后端呈现链跑通 | 父详设 §6/§8 |

**Profiler 打点注记（S-6-ARB-2 同口径收口，2026-11-28）**：呈现链录制耗时打点经模块级 →Profiler 显式边（DAG 已登记合法边）就近打点，stats 叶仅聚合自身——低侵入一致性建议，不强制单方落定（guardian 意见 2）。

---

## 7. 序列化/持久化规则

无自有持久化（注明项）：后处理参数为场景数据（Scene schema 0x0003 域），本叶零序列化面。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 3 Pass 声明/录制全链；DebugOverlay 只读视图内容与池写入一致（端到端）；HUD 线/框/文本呈现 |
| 边界 | 空池跳过；天空盒 GUID 缺失兜底清屏；tonemap 缺省参数；Present 为帧尾末位（执行序断言） |
| 异常 | Present 失败透传 fg_execute；池视图失效防御路径；GUID 失效跳过计数 |
| 并发 | 池只读性（对 debugdraw 写路径符号扫描恒为零）；单线程录制断言；ImGui 符号零引用扫描（DEP-R07） |

---

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

| # | 决策点 | 跨叶联动 | 说明 |
|---|---|---|---|
| RD-L-10 | 后处理链扩展机制：Tonemap+Present 固定终点（当前基线）vs 可插拔后处理链（清单 evolving 的插入点协议） | **联动 fg_declare**（声明模型 PassDesc v1-frozen 面）/ scene_passes | 可插拔链需声明序协议扩展，触碰 v1-frozen ABI——M3 内维持固定终点。**已放行（LEAF-BATCH2-RELEASE ⑰，2026-11-28）：M3 内固定终点（Tonemap+Present）**——可插拔后处理链 M8+ 立项走 ARB-D06（推荐结论留档，可人工改判） |
| RD-L-11 | DebugDraw 文本渲染实现通道：位图字集（当前基线）vs SDF | **联动 debugdraw**（DebugDrawText 语义 v1-frozen 面内实现自由） | 仅影响 DebugOverlay 录制与池内容格式；API 面不变。**已放行（倾向=位图字集）**——与 debugdraw RD-L-19 同源同议（推荐结论留档，可人工改判） |
