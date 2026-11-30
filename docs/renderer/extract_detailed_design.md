# Renderer 叶子详细设计：extract（渲染数据提取与排序，[Game]）

> 文档版本：v1.1（2026-11-29 初版 v1；2026-11-28 工单包 ⑨ 决议回填）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/renderer_module_detailed_design.md` v1.1 —— 映射小节：§2.2（全部·THR-R05 核心契约）、§3.1（实例数据布局与"禁止持有"清单）、§4.2（提取段）、§5（相机缺失/句柄失效两行）、§6（ExtractFrame 预算与热点）、§8（提取/排序测试点）
> 拆分文档：`docs/renderer/split_L1.md` —— 对应条目：REND-3（§2 第一层）；拓扑位置与特化禁令见其 §4/§5
> 模块级契约头：`renderer_common_types.h`（非叶子；**RenderView/RenderViewSet/实例 SOA 块类型唯一定义点**，本叶只读消费）
> 行数预算：**≤500 行**（拆分预估业务 C++ ≈420：SOA 实例收集 ≈250 + 排序 ≈100 + 句柄校验/灯光/环境参数 ≈70；v1.1 多 View 集展开 ≈+15，仍在预算内）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **待评审** | 精细设计初版，待 guardian 校验；特别校验项：**RD-ARB-6 方案 A 内化**（提取 [Game]/帧图三叶 [Render] 物理分离，接缝=RenderView，方案 B 兼容）、RD-ARB-5 排序语义唯一定义点、THR-R05 只读面 |
| R2 | **决议回填（工单包 ⑨）** | RD-L-12 人工决议落地（路线①，2026-11-28，归档 LEAF-BATCH2-ARB6-10.md）：ExtractFrame 签名修订为 **Result\<RenderViewSet\>**（out-of-band Result 通道移除，历史注记保留 §2）；多 View 语义——[Game] 提取**激活相机集**（camera 叶 v1.4 激活集 API 供给）；RenderView 排序语义 v1-frozen（RD-ARB-5）逐 View 不变 |

---

## 1. 模块定位与边界

### 1.1 单一职责
ExtractFrame 全部（THR-R05 核心契约）：只读 World 按**激活相机集**（v1.4，camera 叶激活集 API 供给）逐 View 提取静态/动态网格实例（SOA 批量块）、灯光集（方向/点/聚光）、全局环境参数（天空盒 GUID/雾参数——ECS 单例组件）；Asset 句柄代际校验与失效跳过计数；调用 culling 并行剔除；**RenderView 排序语义 v1-frozen 唯一定义点（RD-ARB-5）**：不透明 = front-to-back（材质/管线分组）、透明 = back-to-front，稳定序 = 实体序号 tie-breaker（**逐 View 成立**）；产出 **RenderViewSet**（views 数组承载，v1.4 多 View 化）。

### 1.2 明确不做什么（边界裁剪）
- **不触碰 ECS 可变状态**（THR-R05：所需数据全部经 const QueryView 只读提取——合规口径：本叶编译单元对 World 可变 API 符号引用恒为零）；
- 不做剔除算法实现（调 culling 叶，独立数据变换职责）；
- 不做帧图/材质绑定/录制；
- **禁止缓存跨帧 ECS 指针**（只读快照）；**产物指针不得逃出 RenderViewSet 边界**；**除材质/Pipeline 句柄外禁持任何裸资源指针**（§3.1 禁止持有清单逐条落实）；
- **禁止实现遮挡剔除**（RD-ARB-4 未决——culling 叶预留接口位，本叶不触碰）；
- 不做激活相机集的维护（归 camera API + App/Editor——本叶只消费句柄集快照，v1.4）。

### 1.3 依赖上下
- **允许依赖**：模块内 camera（激活相机集句柄快照/视锥参数）、culling（并行剔除调用）、common_types（RenderViewSet/实例块消费）；外部 ECS（const QueryView 只读）、Asset（句柄代际校验）、Math（SOA 遍历/视锥派生）、Core（FrameArena/Result）；
- **禁止依赖**：split_L1 §5 统一禁令全集（含 fg 三叶——提取与帧图物理分离，接缝=RenderViewSet，RD-ARB-6 方案 A 内化）。

---

## 2. 对外公开 API 契约

> 线程标注（THR-R01 继承，不得改写）：**[Game]**（S2 同步点内，04 §2.2；RD-ARB-6 方案 A 默认表述；"提取上渲染线程"诉求已由 RD-ARB-6 收口，本叶不预设方案 B）。
> ABI 档位：RenderViewSet/ExtractFrame 签名 **v1.4-frozen**（工单包 ⑨ ARB-D06 一次修订后的冻结面；原 v1「RenderView + out-of-band 通道」表述保留历史注记）；排序语义 v1-frozen（RD-ARB-5）；SOA 块内部布局 **internal**。

```
type FrameExtractDesc { cameras: span<CameraHandle>（激活相机集快照——camera 叶 GetActiveCameras 供给，
                                                  v1.4）；world: const World&; arena: FrameArena& }
fn ExtractFrame(FrameExtractDesc) -> Result<RenderViewSet>   // [Game]（S2 同步点内）；
                                                             //  O(可见实体数 × 激活 View 数)；
                                                             //  v1.4 签名（工单包 ⑨ RD-L-12 落定）
type RenderViewSet { views: []RenderView }                   // v1.4 多 View 化（UE FSceneViewFamily 同构）
type RenderView { opaqueList; transparentList; lightList; envParams; frustum; stats }
  —— 类型唯一定义点 = renderer_common_types.h（本叶为语义产出方，非类型定义方）
排序契约（v1-frozen，RD-ARB-5 唯一定义点 = 本叶；逐 View 独立成立）：
  opaqueList：front-to-back（材质/管线分组键序）
  transparentList：back-to-front；同深度稳定序 = 实体序号 tie-breaker
失败语义（v1.4 修订注记）：签名冻结为 Result<RenderViewSet>（显式成功/失败终态，API-R04）；
  激活集为空/任一相机句柄失效 → NotFound 通道（错误码归因见下）
  【历史注记保留】v1 曾以「签名冻结为 RenderView 返回 + out-of-band Result 通道（internal 承载）」
  表述（父详设 §5 行为口径——承载方式为 internal，见 §9 RD-L-12）；工单包 ⑨ 落定后
  out-of-band 通道移除，本注记仅作历史留档，不作为实现依据
```

**错误码归因**：NotFound（Core 通用段）——激活相机集为空/相机句柄失效；无 0x0006 自有错误码新增。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **实例数据布局**：SOA 批量块（transform 数组 + mesh 句柄数组 + material 句柄数组对齐排布）——Math 详设 §6 SOA 策略落点；全部驻调用方传入的 DoubleBufferArena；
- **DoubleBufferArena**（实例归属/容量配置归 lifecycle 叶）：帧 N 与 N-1 交替；RenderViewSet 与全部实例数据驻其中；渲染线程只读最新完成视图（04 §2.3 双缓冲通道）；
- RenderViewSet 生命周期 = 当帧（发布至帧槽后由帧图三叶 [Render] 侧只读消费——**RD-ARB-6 接缝点**；v1.4：views 数组逐 View 只读消费）；
- **禁止持有**（§3.1 清单）：跨帧 ECS 指针；逃出 RenderViewSet 边界的产物指针；材质/Pipeline 句柄外任何裸资源指针；arena 外部引用（arena 归帧槽）。

---

## 4. 关键时序流程

- **初始化**：无自有状态（纯函数式提取；组件类型注册归 lifecycle）；
- **每帧（[Game] 帧 N · S2 同步点内）**：取激活相机集快照（camera 叶 GetActiveCameras，v1.4）→ 逐 View：const World Query（MeshRenderer/Light/Environment 只读）→ SOA 实例收集（ChunkView 遍历）→ 灯光集/环境参数收集 → Asset 句柄代际校验（失效跳过 + DEBUG 告警计数）→ 视锥派生（该 View camera 参数 + Math）→ **culling 并行剔除** → 位集过滤 → 排序（opaque front-to-back / transparent back-to-front + 实体序号稳定序）→ RenderView 完成入 views 数组 → RenderViewSet 发布帧槽；
- **异步**：剔除经 Core JobSystem（culling 叶内部，本叶同步等待有界）；
- **销毁**：无自有资源；产物随 arena 帧槽交替重置。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 激活相机集为空/相机句柄失效（v1.4，原"主相机"行随 RD-L-21 修订） | NotFound Result → 本帧跳过渲染（Game 逻辑照常） | 编辑器面板告警（父详设 §5） |
| 激活集中部分句柄失效（v1.4） | 失效 View 剔除出 views 数组 + DEBUG 计数；其余 View 正常产出 | 不崩溃（句柄代际结构性保证）；全部失效 → NotFound 同路径 |
| Asset 句柄失效（提取期） | 跳过该实例 + DEBUG 告警计数 | 不崩溃（句柄代际结构性保证） |
| 双缓冲 arena 溢出 | Core FrameArena 溢出链表路径（MEM-R02 降级；RD-ARB-7 回填后同步表述） | 不崩溃；**连续 3 帧溢出 = 配置错误信号** |
| 剔除 Job 超时 | culling 叶内部降级串行（本叶等待有界） | 帧时间保底 |
| World 只读快照时序异常（S2 外调用） | DEBUG 断言（开发期暴露） | 不进 Release 行为面 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算/指标 | 依据 |
|---|---|---|
| ExtractFrame 全程 | **≤2ms @500 实体、单激活 View**（含剔除 Job 并行；多 View 按 View 数线性放大，单 View 增量 ≤1ms/View——v1.4 口径） | 07 T4 提取预算；M3 验收 |
| 复杂度 | O(可见实体数×View 数) 收集 + O(n log n) 排序/View + O(n) 过滤 | — |
| 热点 | ChunkView SOA 遍历（实例收集）、透明排序比较 | 父详设 §6 |
| 压测 | 500 实体提取进回归基准；双缓冲交替长跑（30 分钟零泄漏）；多激活 View（≥2）提取等价性回归（v1.4） | 父详设 §6 + 工单包 ⑨ |

**性能风险注记（继承父详设）**：透明排序稳定性（同深度闪烁）——排序键含实体序号，v1-frozen（RD-ARB-5）。**Profiler 打点注记（S-6-ARB-2 同口径收口，2026-11-28）**：extractMs 打点经模块级 →Profiler 显式边（DAG 已登记合法边）就近打点，stats 叶仅聚合自身——低侵入一致性建议，不强制单方落定（guardian 意见 2）。

---

## 7. 序列化/持久化规则

无自有持久化（注明项）：渲染组件字段清单（MeshRenderer/Light/Camera/Environment）登记归 lifecycle 序列化钩子段；本叶只读消费 schema 已解析的 QueryView。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 500 实体提取全链（实例/灯光/环境逐项等价）；排序断言（front-to-back / back-to-front）；同深度稳定序（实体序号）；剔除位集过滤正确；多激活 View 逐 View 产出等价（v1.4） |
| 边界 | 空场景（空 RenderViewSet 合法——views 空/单 View 空）；单实例；句柄全部失效（空列表+计数）；arena 容量临界；单相机激活集（v1.4 兼容单 View 语义） |
| 异常 | **const World 编译期阻断写入验证**；句柄失效跳过计数；激活集为空/句柄失效 NotFound Result（v1.4）；arena 溢出降级；连续 3 帧溢出信号 |
| 并发 | 双缓冲交替正确性（帧 N/N-1 隔离）；S2 同步点内单线程断言（本叶无自有并行面，并行在 culling）；合规扫描：World 可变 API 符号引用恒为零（THR-R05） |

---

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **决议状态注记（2026-11-28，工单包 ⑨ 落地）**：本叶 RD-L-12 已决议（见下表标注）；§9 保留条目仅作决策留档，不再作为开放权衡工单收集。

| # | 决策点 | 跨叶联动 | 说明 |
|---|---|---|---|
| RD-L-12 | ExtractFrame 失败通道承载方式：out-of-band Result 通道（当前基线，签名 v1-frozen 不变）vs 修订签名为 Result\<RenderView\> | **联动 camera**（NotFound 来源）/ lifecycle（跳帧编排） | 触碰 v1-frozen 签名需 ABI 仲裁；建议 M3 内维持 out-of-band。**已决议（工单包 ⑨，路线①，2026-11-28，归档 LEAF-BATCH2-ARB6-10.md）**——签名修订为 **Result\<RenderViewSet\>**（多 View 化，§2 v1.4）；out-of-band 通道移除（历史注记保留 §2）；RenderView 单视口假设随 RenderViewSet 多 View 化解除，联动 camera RD-L-21 同批落定 |
| RD-L-13 | 方案 B 迁移预案（RD-ARB-6 若翻案）：本叶线程标注 [Game]→[Render] 的修订点清单 | **联动 fg_compile / fg_execute / camera**（标注随迁）；关联 ARB-D06 / THR-R02 / 04 §2.2 | 接缝=RenderViewSet 不变（v1.4 修订后接缝类型随 RenderViewSet，叶子框架不变），叶子框架不变（split_L1 §2 REND-3 兼容声明）；仅边界标注与合并运行断言修订。**已放行（倾向=预案仅登记不执行）**——RD-ARB-6 已放行方案 A（提取属 Game 帧 S2，[Game]），翻案前本预案不迁移（推荐结论留档，可人工改判） |
