# Renderer 叶子详细设计：fg_declare（帧图声明模型）

> 文档版本：v1.1（2026-11-29 初版 v1；2026-11-28 工单包 ⑨ 多 View 执行面注记回填）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/renderer_module_detailed_design.md` v1.1 —— 映射小节：§2.3（FrameGraphBuilder 段全部·声明方法）、§2.7（声明模型 v1-frozen 行）、§5（帧图 Compile 失败行·声明侧诊断来源）
> 拆分文档：`docs/renderer/split_L1.md` —— 对应条目：REND-1a（§3 第二层）；拓扑位置与禁令见其 §4/§5
> 模块级契约头：`renderer_common_types.h`（RenderView/RenderViewSet/实例 SOA 块/RenderStats 唯一定义点，非叶子；本叶按需只读消费——v1.4 多 View 化）
> 行数预算：**≤500 行**（拆分预估业务 C++ ≈290：builder API ≈90 + 虚拟资源注册表 ≈110 + 声明校验 ≈90）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **待评审** | 精细设计初版，待 guardian 校验（拆分闸门已于 2026-11-28 通过）；本表由评审流程回填 |
| R2 | **决议回填（工单包 ⑨）** | 多 View 执行面注记（2026-11-28）：PassDesc.execute 消费参数随 RenderView → RenderViewSet 修订（ARB-D06 一次修订授权，工单包 ⑨）；**RD-L-01 维持单 QueueType 不动**（多 View 化不引入多队列面）；RD-L-02 声明序结论维持 |

---

## 1. 模块定位与边界

### 1.1 单一职责
FrameGraphBuilder 声明模型（**v1-frozen 唯一定义点**）：DeclareTexture/DeclareBuffer 虚拟资源注册（物理资源分配的声明侧数据登记，生命周期首/末用点随声明序自动标记）；AddPass（PassDesc：读写声明/setup/execute 载体/async QueueType 声明）；**内建 Pass 注册表载体**（lifecycle Init 期注册、fg_execute 每帧消费的对接面在本叶定义）。

### 1.2 明确不做什么（边界裁剪）
- **禁止出现屏障推导/资源别名/生命周期分析逻辑**（归 fg_compile——防声明→编译职责渗透，split_L1 §5 特化禁令）；
- 不做 Pass 录制内容（归 scene_passes/post_passes）；
- 不做物理资源创建/分配决策（RAHI 句柄产生不在本叶）；
- 不消费 RenderView、不调用剔除/提取（**v1.4 注记：PassDesc.execute 载体消费 RenderViewSet 为类型面引用——消费语义归 fg_execute 逐 View 分发，本叶零提取/剔除逻辑**）；
- 不持有跨帧状态（builder 为一次性帧内对象）。

### 1.3 依赖上下（对照 split_L1 §4 子图）
- **允许依赖**：模块内 common_types（按需）；外部 RAHI（TexDesc/BufferDesc/QueueType **类型面**）、Core（容器/Result/FrameArena）；
- **禁止依赖**：Scene/Physics/Editor/App 全部符号（banned_edges/DEP-R02）；ImGui 一切符号（DEP-R07）；Vulkan 原生 `vk*/Vk*` 符号（DEP-R04——GPU 全程经 RAHI 抽象面）；ECS World 可变 API（THR-R05）；std::thread/pthread（THR-R06）；平台条件编译宏（DEP-R03）；裸 new/malloc/free（MEM-R01）；PERF 阈值硬编码副本（06 §3）。
- **特化禁令**：屏障推导/别名逻辑符号在本叶编译单元恒为零（合规扫描口径）。

---

## 2. 对外公开 API 契约

> 线程标注（THR-R01 继承，不得改写）：声明类方法全部 **[Render]**；M3 前合并运行 = **[Game]**（与提取同帧序，ARB-D08/RD-ARB-2 双模式表述）。注册入口 RegisterBuiltinPass 为 **[Game]**（lifecycle Init 期调用）。
> ABI 档位：声明模型（DeclareTexture/DeclareBuffer/AddPass 签名）**v1-frozen**；PassDesc 字段集与内建 Pass 注册表机制 **v1-evolving / internal**（Pass 清单 evolving 档位联动）。**v1.4 修订注记（工单包 ⑨）**：PassDesc.execute 消费参数 RenderView → RenderViewSet 为 ARB-D06 授权的一次性修订（宪法 §2 v1.4 注记），声明模型其余冻结面不变。

```
type FgTextureId / FgBufferId = 代际句柄（声明期悬亡引用即报错，不让问题流入编译期）
type PassId
type PassDesc {
  name: string_view
  reads: span<FgResourceId>; writes: span<FgResourceId>   // 读写声明 → 屏障自动推导的数据源（GPU-R03）
  async: QueueType?                                       // Compute 异步声明；能力缺失降级由下游（C7）
                                                          //  【RD-L-01 维持：单 QueueType 不动（v1.4 多 View 化
                                                          //  不引入多队列面）】
  setup: Fn(builder) -> T                                 // [Render]；Pass 参数 T 构造于 FrameArena
  execute: Fn(T, CmdBuffer*, const RenderViewSet&)        // [Render] 录制；禁止写 ECS/游戏状态；
                                                          //  【v1.4 多 View 化（工单包 ⑨）】原参数 const RenderView&
                                                          //  修订为 const RenderViewSet&；Pass 录制按 View 粒度
                                                          //  消费（View 上下文经 Pass 参数 T 或逐 View 分发约定承载
                                                          //  ——internal 约定，本叶不新增公共类型）
}
fn DeclareTexture(name, desc: TexDesc) -> FgTextureId      // [Render]；虚拟资源声明
fn DeclareBuffer(name, desc: BufferDesc) -> FgBufferId     // [Render]
fn AddPass(desc: PassDesc) -> PassId                       // [Render]；声明校验失败 → 0x0006_0001 声明侧诊断

—— 内建 Pass 注册表载体（对接面，机制 internal）——
fn RegisterBuiltinPass(name, declareEntry) -> Result<void> // [Game]；lifecycle Init 期注册
fn IterateBuiltinRegistry() -> BuiltinPassView             // [Render]；fg_execute 每帧声明序只读遍历
```

**错误码归因**：声明侧校验失败复用 0x0006_0001 InvalidPassGraph（错误码子表唯一定义点 = stats 叶；本叶只上报，不定义新码）：重名资源/重名 Pass/读写列表全空/悬亡句柄引用。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **虚拟资源注册表**：name → record{kind, TexDesc|BufferDesc, firstUse/lastUse 声明序标记}；代际句柄表防悬亡；
- **Pass 列表**：声明序线性表；PassDesc.setup 产出的 Pass 参数 T **驻 FrameArena**（per-frame builder 实例自带 arena 段）；
- 所有权：全部声明产物归当帧 builder（arena 驻留），**移交 fg_compile 即失权**——builder 不可复用、不可二次遍历后修改；
- **禁止持有**：跨帧缓存的声明状态；ECS 指针（本叶无 ECS 面）；RAHI 物理句柄（只存 desc 类型面）；Pass execute 载体内的 ECS/游戏状态引用（契约约束，违规= Compile 期/测试期扫描）。

---

## 4. 关键时序流程

- **初始化**：lifecycle Init → RegisterBuiltinPass × 7（内建 Pass 清单 v1-evolving，M3 交付集）→ 注册表就绪；
- **每帧（[Render]，M3 前 [Game] 合并）**：fg_execute 构造 builder → 按注册表声明序逐个执行内建 Pass 的 declareEntry（DeclareTexture/Buffer/AddPass；**v1.4：按激活相机集逐 View 展开执行，每 View 一轮声明**）→ 声明产物整体移交 fg_compile；
- **异步**：async QueueType 仅做声明登记（**单 QueueType 维持**），队列分组解析/降级归 fg_compile/fg_execute（C7）；
- **销毁**：builder 随帧槽 arena 整体重置，无独立释放路径（稳态零分配）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 资源/Pass 重名声明 | 即时拒绝 → 0x0006_0001 声明侧诊断（带名） | 本帧 Compile 不启动（fg_execute 跳帧渲染） |
| Pass 读写列表全空 | 即时拒绝（同上诊断） | 同上 |
| 悬亡 FgResourceId 引用 | **声明期即报**（代际校验） | 不流入编译期 |
| 注册重名内建 Pass | RegisterBuiltinPass → Result 失败 | lifecycle Init 期失败处理（Init 逆序回滚） |
| setup 抛出/返回失败 | PassId 不产出，诊断透传 fg_compile | 跳帧渲染（开发期错误，启动/热载期暴露） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算/指标 | 依据 |
|---|---|---|
| 声明阶段全程 | ≤0.1ms/帧（Compile ≤0.5ms 总额内的声明份额，分配值；**v1.4：多 View 按 View 数线性放大，单 View 份额不变**） | 父详设 §6 |
| 复杂度 | O(P + R)（P=Pass 数，R=资源数）；注册表查找 O(1) 哈希 | — |
| 热点 | 注册表哈希查找、PassDesc 读写 span 登记arena 分配 | — |
| 压测 | 100 Pass / 200 虚拟资源声明 <0.1ms；Null 后端全图声明跑通；多激活 View 声明序等价（v1.4） | 父详设 §6 压测集 |

**Profiler 打点注记（S-6-ARB-2 同口径收口，2026-11-28）**：本叶声明耗时打点经模块级 →Profiler 显式边（DAG 已登记合法边）就近打点，stats 叶仅聚合自身——低侵入一致性建议，不强制单方落定（guardian 意见 2；打点面正式化权衡归 stats 叶 §9 RD-L-23）。

---

## 7. 序列化/持久化规则

无自有持久化（注明项）：声明产物为纯帧内对象；着色器缓存等持久化项与本叶无关（父详设 §7：schemaId 0x0004 预留，ARB-D11 落定前不生效）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 声明→遍历→移交 fg_compile 产物完整性（资源 desc/Pass 读写集逐项等价）；注册表 7 个内建 Pass 注册与遍历序一致 |
| 边界 | 重名资源/重名 Pass 拒绝；空读写 Pass 拒绝；0 Pass 空图（合法性由 fg_compile 判定，本叶只透传）；PassDesc 全字段缺省值；单 View 声明轮（兼容原单相机语义，v1.4） |
| 异常 | 悬亡句柄引用声明期报错；setup 失败诊断透传；重复 RegisterBuiltinPass 失败 |
| 并发 | [Game] 合并模式下与提取同帧序（无并发面断言）；多 builder 实例隔离（arena 段互不越界）；注册表 Init 后只读性 |

---

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **v1.1 决议状态注记（2026-11-28，工单包 ⑨ 落地）**：多 View 化落定后，**RD-L-01 维持单 QueueType 不动**（多 View 不引入多队列面，v1-frozen 冻结结论不变）；RD-L-02 结论维持。本表条目均已放行，仅作决策留档。

| # | 决策点 | 跨叶联动 | 说明 |
|---|---|---|---|
| RD-L-01 | PassDesc.async 字段演进：单 QueueType（当前，v1-frozen 内冻结）vs 队列组数组（多异步队列预留） | **联动 fg_compile / fg_execute** | 声明模型 v1-frozen 面的冻结时机窗口；改字段= ABI 破坏。**已放行（LEAF-BATCH2-RELEASE ⑭，2026-11-28）：v1 冻结单 QueueType**（UE RDG 单标志同构；多异步队列 M8+ 立项走 ARB-D06 修订——推荐结论留档，可人工改判）。**v1.4 注记：工单包 ⑨ 多 View 化落定后本项维持不动** |
| RD-L-02 | 注册表遍历序暴露策略：声明序（当前）vs 依赖拓扑序（可读性） | **联动 fg_compile**（编译期必须自做拓扑排序，暴露序仅影响诊断） | 建议维持声明序；诊断排序归 fg_compile。**已放行（倾向=声明序）**——编译期拓扑排序归 fg_compile 不变（推荐结论留档，可人工改判） |
