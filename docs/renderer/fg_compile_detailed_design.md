# Renderer 叶子详细设计：fg_compile（帧图编译/别名/屏障推导）

> 文档版本：v1.2（2026-11-29 架构收口修订批：§4 重建期编译计划全量失效边界 + 兼容池项复用三条件显式化（GPU-R06 v1.6 修订联动）；**用户直接授权修订批，待 guardian 事后复核**；v1.1 = 2026-11-29 初版 + 工单包 ⑧ 回填）　评审状态：**已冻结落卷 2026-11-29**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/renderer_module_detailed_design.md` v1.1 —— 映射小节：§2.3（Compile 行）、§2.6（错误码 0001/0002）、§5（Compile 失败行）、§8（帧图类测试点：别名/读写环/屏障一致性/async 降级）
> 拆分文档：`docs/renderer/split_L1.md` —— 对应条目：REND-1b（§3 第二层）；拓扑位置与特化禁令见其 §4/§5
> 模块级契约头：`renderer_common_types.h`（非叶子；RenderViewSet 消费位类型来源——v1.4 多 View 化，见 §2 注记）
> 行数预算：**≤500 行**（拆分预估业务 C++ ≈360：图校验 ≈90 + 生命周期/别名 ≈130 + 屏障推导 ≈100 + CompiledFrame 组装 ≈40；v1.1 增补 RenderTargetPool 规划面 ≈+30，仍在预算内，超限预案不变）
> **预算超限预案（§0 注明）**：本叶为生命周期分析/别名/屏障推导强耦合算法集，若精细设计行数超 500，**不做二次切割**，整体标【拆分豁免，待仲裁】交收口 Agent（split_L1 §3 REND-1b / §6 预案登记）。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **待评审** | 精细设计初版，待 guardian 校验；**特别校验项：行数预算（超限预案=整体豁免仲裁，不做二次切割）与屏障授权面唯一性（ARB-D07）** |
| R2 | **决议回填（工单包 ⑧）** | RD-L-03/04 人工决议落地（路线①，2026-11-28，归档 LEAF-BATCH2-ARB6-10.md）：RD-L-03 落定=Pass 边界全屏障（维持帧内基线）；RD-L-04 落定=别名策略维持帧内基线 + 新增跨帧复用池（RenderTargetPool，§3.1）；GPU-R06 实施细则随宪法 v1.4 修订；本叶边界、ABI 档位、授权面（ARB-D07）不变 |

---

## 1. 模块定位与边界

### 1.1 单一职责
Compile 全部：Pass 图校验（读写环/缺输出 → InvalidPassGraph/CompileFailed 诊断）、资源生命周期分析、物理别名（生命周期不重叠虚拟资源 → 物理复用，**帧内基线维持**）、**屏障表自动推导（GPU-R03 模块内唯一合法落点；授权面仅此叶，挂 ARB-D07）**、CompiledFrame 组装（含剔除+排序消费位）、**RenderTargetPool 池租借规划（v1.1 工单包 ⑧ RD-L-04 落定：跨帧复用池的池键匹配/租借计划产出归本叶 resourcePlan 扩展位；池本体与物理创建/销毁不在本叶——物理创建归执行侧、物理 Destroy 编排归 lifecycle 帧尾安全队列）**。

### 1.2 明确不做什么（边界裁剪）
- 不做 Pass 声明（fg_declare 唯一定义点，v1-frozen 不得改写）；
- 不做 Pass 执行/Submit/Present（fg_execute）；
- 不做具体 GPU 命令录制内容（passes 叶）；
- 不做渲染目标物理创建（RAHI 句柄产生归执行侧按 resourcePlan；**v1.4 注记：池化目标物理实体跨帧存续于 RenderTargetPool，创建/销毁仍不在本叶——本叶仅产出池化租借计划与池化句柄**）；
- 不决策排序语义（extract 唯一定义点，RD-ARB-5——本叶只承载消费位）；
- 不做池化目标物理 Destroy（归 lifecycle，帧尾安全队列唯一入口 MEM-R06；关停期池化释放序列见 lifecycle §4 v1.4 重排）。

### 1.3 依赖上下
- **允许依赖**：模块内 fg_declare（消费声明产物，单向）、common_types；外部 RAHI（**CmdPipelineBarrierExplicit 授权调用面——模块内唯一调用点**，authorization_lists：`RAHI.internal, Renderer.FrameGraph`，FrameGraph 授权挂 ARB-D07；其余为类型面）、Core、Profiler；
- **禁止依赖**：split_L1 §5 统一禁令全集（Scene/Physics/Editor/App、ImGui、Vulkan 原生、ECS 可变 API、std::thread、平台宏、裸内存、PERF 阈值副本）；
- **特化定性**：屏障推导产物为 RAHI **抽象屏障描述表**（非 Vulkan 原生结构）；`vk*` 符号恒为零。

---

## 2. 对外公开 API 契约

> 线程标注（THR-R01 继承）：Compile **[Render]**；M3 前合并运行 = [Game]（ARB-D08/RD-ARB-2 双模式表述）。
> ABI 档位：Compile 签名 **v1-frozen**（父详设 §2.7）；CompiledFrame 结构 **internal**（模块内 fg_execute 消费，不入公共 ABI）。
> **v1.4 多 View 化注记（工单包 ⑨，宪法 §2 注记）**：Compile 的 camera 参数 = 激活相机集内单 View 句柄（RenderViewSet 逐 View 展开编排归 fg_execute，本叶签名不变、单 View 编译语义不变）；renderViewSlot 消费位类型随 RenderView → RenderViewSet 修订。

```
fn Compile(FrameGraphBuilder, camera) -> Result<CompiledFrame>   // [Render]；父详设 §2.3 冻结签名；
                                                                 //  camera = 激活集单 View 句柄（v1.4 多 View 逐 View 展开由 fg_execute 编排）
type CompiledFrame {
  passSequence: 顶层序 Pass 执行序（async 队列分组标记）
  barrierTable: Pass 边界屏障表（RAHI 抽象屏障描述；模块内唯一推导源，fg_execute 按表转发）
  aliasTable:   虚拟→物理别名映射表
  resourcePlan: 物理资源分配计划（执行侧据此经 RAHI 获取——v1.4 修订：非池化目标随建随毁；
                池化目标经 RenderTargetPool 租借/归还，GPU-R06 v1.4 细则）
  renderViewSlot: RenderViewSet 只读消费位（extract 产物绑定，v1.4 多 View 化——本叶逐 View 编译消费）
}
错误码（0x0006 段，唯一定义点=stats 叶子表）：
  0x0006_0001 InvalidPassGraph   // 读写环/缺输出，带 pass 名称诊断（父详设 §2.6）
  0x0006_0002 CompileFailed      // 编译期冲突汇总诊断
```

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **资源生命周期图**：虚拟资源 → [firstUse, lastUse] use 点区间（消费 fg_declare 声明序标记 + Compile 期校验修正）；区间不重叠 → 别名候选；
- **别名表**：虚拟 id → 物理 id；物理 id 由本叶编号分配（执行侧按 plan 获取——**v1.4 修订：非池化目标随建随毁；池化目标经 RenderTargetPool 租借，swapchain 重建期随代际失效处理、不物理销毁**）；
- **屏障表**：条目 = {barrier 点（Pass 边界），RAHI 抽象屏障描述（源/目标使用态）}；推导规则 = 读写状态迁移闭包（读→写、采样→渲染等使用态变化经 RAHI 抽象语义表达）；
- CompiledFrame 全部驻 FrameArena，生命周期止于 fg_execute 消费完毕；**禁止持有**：builder 引用（移交即失权）、ECS 指针、RAHI 物理句柄缓存跨帧。

### 3.1 RenderTargetPool（跨帧复用池——工单包 ⑧ RD-L-04 落定，路线①，GPU-R06 v1.4 细则）

- **池键**：{TexDesc 规格（尺寸/格式/用法态）}；池项命中 → 复用既有物理实体（免逐帧重建），未命中 → 新建并登记入池；**帧内别名基线维持**（生命周期不重叠虚拟资源仍先行别名复用，别名余量作为池租借的前置削减层）；
- **池化目标生命周期**：物理实体跨帧存续（不驻 FrameArena；常驻态，Tag=RAHI）；帧内使用期仍登记 use 区间参与屏障推导；租借/归还一律经**代际句柄**（Handle\<T\>，MEM-R04——租借出借代际、归还/失效递增代际）；
- **重建期代际失效处理（GPU-R06 v1.4 细则）**：swapchain/Device 重建 = 全局事件，池化目标**不随建随毁**；重建使旧规格（尺寸/格式失配）池项句柄代际递增失效，使用方经代际校验感知失效后向池重新租借新规格项（语义对齐 MEM-R04/ASSET-R05 代际感知替换）；同规格池项不受重建影响、直接复用；
- **归属与编排**：池规划（池键匹配/租借计划）归本叶 resourcePlan 扩展位；池本体、物理创建与 Destroy 编排归 lifecycle（帧尾安全队列唯一入口，MEM-R06）；**关停期池化目标释放序列置于 swapchain 销毁之后**（lifecycle §4 v1.4 重排，本叶不参与关停序）；
- **记账**：池化持有量增减经 lifecycle 投递 stats.AccumulateRenderTargetBytes（renderTargetBytes 按池化持有量记账，v1.4 口径，stats 叶）。

---

## 4. 关键时序流程

- **初始化**：无自有状态（无 Init 面——纯函数式编译器定位；debug 配置经 Init 透传）；
- **每帧（[Render]，M3 前 [Game] 合并）**：接收 fg_declare 移交产物 → 图校验（读写环 DFS / 缺输出检测）→ 生命周期区间分析 → 别名分配（帧内基线）→ 池租借计划（余量虚拟资源经 RenderTargetPool 匹配，v1.1）→ 屏障表推导 → CompiledFrame 组装 → 交 fg_execute；
- **异步**：async Pass 分组进 passSequence 队列标记；能力缺失 → 合并主队列（C7 降级，推导仍产出单张屏障表）；
- **重建期（全局事件，本叶被动面）**：池化目标句柄代际失效经 §3.1 语义由下一帧 Compile 期池校验承接（失效项不参与租借、触发新规格新建登记）；
- **重建期编译计划失效边界（v1.2 新增，GPU-R06 v1.6 修订联动，2026-11-29）**：重建完成后的首次 Compile = **全量失效边界**——旧 CompiledFrame、旧屏障表、旧别名表、旧池租借计划全部作废，禁止跨重建沿用/缓存任何编译产物（CompiledFrame 虽本就驻 FrameArena 单帧存续，此边界为语义确认：重建后必须重新 Compile 产出全新 CompiledFrame，fg_execute §4.1 收口路径承接）；重建后屏障推导基于新声明序与新规格池重新计算；
- **兼容池项复用条件（GPU-R06 v1.6 显式化）**：同规格池项跨重建复用须同时满足——① 同一逻辑设备（跨设备复用为零：设备丢失/更换 = 全池随设备失效，lifecycle §4.5 矩阵）；② 设备仍有效（DeviceLost 态不参与复用判定）；③ GPU 完成条件满足（池项无在飞引用——在飞 fence 确认零引用，否则该项保持失效待在飞耗尽后回归池）；三者任一不满足 → 该池项不进入重建后租借候选；
- **销毁**：CompiledFrame 随 arena 重置失效；无独立释放路径。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 读写环（同资源声明冲突） | Result 0x0006_0001 + pass 名称诊断链 | 跳帧渲染（开发期错误，启动/热载期暴露——父详设 §5） |
| 缺输出（Present 链必需 Pass 缺失） | Result 0x0006_0002 汇总诊断 | 同上；空图但 Present 链完整 → 空帧合法执行 |
| async 能力缺失（Compute 队列不可用） | 分组合并至主队列 + DEBUG 计数 | C7 降级；屏障表仍单表完整 |
| 别名分配失败（物理上限） | 超额资源独立分配（放弃别名）+ 计数 | 不失败——别名是优化非正确性依赖 |
| 池租借未命中（池空/规格失配） | 新建并登记入池 + 计数（v1.1）；失效句柄被引用 | 代际校验拦截 → 触发重新租借；不崩溃 |
| 屏障推导不可判定使用态 | CompileFailed 汇总（保守全屏障回退面为候选方案，见 §9） | 跳帧（不可静默错误） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算/指标 | 依据 |
|---|---|---|
| Compile 全程 | ≤0.5ms @500 实体 | 父详设 §6 |
| 复杂度 | 校验 O(V+E)；生命周期区间 O(R log R)；屏障推导 O(边界数×迁移数)；池键匹配 O(租借数)（哈希） | — |
| 热点 | 区间排序、屏障表推导闭包、别名映射构建、池键哈希查找 | — |
| 压测 | 屏障表 vs RenderDoc 实际屏障一致性 <5% 偏差；手写 barrier=0 审计（全模块）；重建 1000 次池化代际失效/复用正确性（联动 fg_execute/lifecycle 用例） | 父详设 §6 压测集 + 工单包 ⑧ |

**Profiler 打点注记（S-6-ARB-2 同口径收口，2026-11-28）**：Compile 耗时打点经模块级 →Profiler 显式边（DAG 已登记合法边）就近打点，stats 叶仅聚合自身——低侵入一致性建议，不强制单方落定（guardian 意见 2）。

---

## 7. 序列化/持久化规则

无自有持久化（注明项）：屏障表/别名表为纯帧内推导产物；不做跨帧编译缓存（着色器缓存归 Asset/ARB-D11，与本叶无关）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 线性图编译通过；别名正确性（生命周期不重叠→物理复用断言）；屏障表覆盖全部使用态迁移；async 分组正确；池租借命中/归还往返（同规格二次租借复用断言） |
| 边界 | 空图（Present 链完整→空帧合法）；单 Pass 图；资源全生命周期重叠（别名退化为 1:1）；257 虚拟资源超额；池空全量新建（首帧）；重建后同规格池项直接复用 |
| 异常 | 读写环检测（含自环）；缺输出诊断带名；使用态不可判定 → CompileFailed；别名失败退化路径；失效池化句柄引用被代际校验拦截（不崩溃）；池租借规格失配新建登记 |
| 并发 | [Game] 合并模式与提取同帧序断言；同 builder 单线程编译（无内部并行面）；CompiledFrame 只读消费（fg_execute 写路径扫描为零）；重建期代际递增与租借的时序断言（失效先于重新租借） |

---

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **v1.1 决议状态注记（2026-11-28，工单包 ⑧ 落地，归档 LEAF-BATCH2-ARB6-10.md）**：本叶 RD-L-03/RD-L-04 已决议（见下表逐项标注）；§9 保留条目仅作决策留档与演进通道，不再作为开放权衡工单收集。

| # | 决策点 | 跨叶联动 | 说明 |
|---|---|---|---|
| RD-L-03 | 屏障推导粒度：Pass 边界全屏障（保守，当前基线）vs 精确读写区间屏障（细粒度） | **联动 fg_execute / RAHI 抽象面**；授权语义挂 **ARB-D07** | 细粒度收益=GPU 空泡减少；风险=推导正确性论证复杂化；授权面仅本叶不变。**已放行（倾向=Pass 边界全屏障（保守））**——细粒度屏障留作 M5+ 实测后的演进候选（推荐结论留档，可人工改判） |
| RD-L-04 | 物理别名策略：生命周期不重叠→别名（当前基线）vs 统一分配复用池（含跨帧复用） | **联动 stats**（renderTargetBytes 记账口径）/ **lifecycle**（渲染目标 Destroy 序·随建随毁） | 跨帧复用与 GPU-R06 随建随毁存在张力，需仲裁定语义。**已决议（工单包 ⑧，路线①，2026-11-28）**——别名策略维持帧内基线 + 新增跨帧复用池（RenderTargetPool，§3.1）采纳；GPU-R06 实施细则随宪法 v1.4 修订（池化目标不随 swapchain/Device 重建随建随毁，重建期代际失效处理）；连带 stats 记账口径与 lifecycle Destroy 序已同批回填 |
