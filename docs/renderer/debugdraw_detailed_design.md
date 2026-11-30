# Renderer 叶子详细设计：debugdraw（调试绘制）

> 文档版本：v1（2026-11-29）　评审状态：**待 guardian 评审**
> 父详设：`docs/renderer_module_detailed_design.md` v1.1 —— 映射小节：§2.5（全部）、§1.2（UI 边界行）、§6（DebugDraw 池写入热点）、§8（调试绘制测试点）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：`docs/renderer/split_L1.md` —— 对应条目：REND-6（§2 第一层）；拓扑位置与特化禁令见其 §4/§5
> 模块级契约头：`renderer_common_types.h`（非叶子；顶点池类型消费）
> 行数预算：**≤500 行**（拆分预估业务 C++ ≈190：绘制 API/顶点写入 ≈90 + 环形缓冲 ≈60 + 双缓冲/裁剪 ≈40）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **待评审** | 精细设计初版，待 guardian 校验；特别校验项：DebugDraw 签名 v1-frozen 唯一归属、**禁用于运行时 UI**（DEP-R07 边界）、DebugDrawText Release 宏裁剪保留 |

---

## 1. 模块定位与边界

### 1.1 单一职责
DebugDrawLine/Box/Sphere/Text（**签名 v1-frozen**）：调试顶点池双缓冲交换（当帧池 [Game] 写 → DebugOverlay Pass [Render] 读——04 §2.3 双缓冲通道）；life>0 持久项自旋保护有界环形缓冲（≤64KB，溢出淘汰最旧）；Release 构建整体裁剪宏。写入侧 API + 池结构为一个双缓冲通道的两半（拆分 REND-6 不再下钻理由）。

### 1.2 明确不做什么（边界裁剪）
- **禁止用于运行时 UI**（DEP-R07 边界——DebugDraw 不可用于运行时 UI；HUD/调试数据呈现的唯一消费面 = post_passes.DebugOverlay 只读通道）；
- 不创建/持有 GPU 资源（CPU 池面；池 → RAHI 上传发生在 DebugOverlay 消费侧）；
- 不做场景数据提取/帧图；
- 不做文本渲染实现决策（呈现通道选型见 §9 RD-L-19 联动 post_passes）。

### 1.3 依赖上下
- **允许依赖**：模块内 common_types（顶点池类型）；外部 Math（Vec3/AABB/Sphere）、Core（容器/宏开关/自旋原语）；
- **禁止依赖**：split_L1 §5 统一禁令全集；**特化**：RAHI 零依赖（纯 CPU 池面）；post_passes 零依赖（被消费方不反向依赖——拓扑单向）。

---

## 2. 对外公开 API 契约

> 线程标注（THR-R01 继承）：绘制 API **[Game][Render]**（父详设 §2.5 冻结标注——双端可写当帧池）；交换入口 [Render]。
> ABI 档位：DebugDraw 全部签名 **v1-frozen**（父详设 §2.7）；池/环形缓冲布局 **internal**。

```
fn DebugDrawLine(Vec3 a, Vec3 b, Color c, f32 life=0)      // [Game][Render]；写入调试顶点池
fn DebugDrawBox(AABB, Color, life)
fn DebugDrawSphere(Sphere, Color, life)
fn DebugDrawText(Vec3 pos, string_view, life)              // Release 构建整体裁剪（宏开关，必须保留）
—— 消费面（post_passes.DebugOverlay 只读端，internal）——
fn SwapDebugFrame() -> DebugVertexView                     // [Render]；双缓冲交换，当帧只读视图
```

**错误码归因**：无自有错误码；池满/环形溢出为内部降级 + DEBUG 计数（非错误返回——绘制 API 零失败面）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **当帧池**：[Game] 端单写者追加；随帧槽（DoubleBufferArena 语义）帧 N/N-1 交替重置；池容量为帧槽配额的一部分（lifecycle 预分配，Tag=PerFrame）；
- **持久环形缓冲**：life>0 项；自旋保护、有界 ≤64KB、**溢出淘汰最旧**（v1-frozen 契约语义）；跨帧常驻（Shutdown 由 lifecycle 清理）；
- DebugVertexView 只读视图：**当帧有效性**（SwapDebugFrame 后至下次交换前）——消费方禁止缓存跨帧视图指针；
- **禁止持有**：GPU 句柄（零 RAHI 面）；ECS 指针；视图外泄指针（internal 面收口）。

---

## 4. 关键时序流程

- **初始化**：池/环形缓冲预分配由 lifecycle 编排（本叶提供容量登记入口）；
- **每帧**：[Game] 侧任意系统调 DebugDraw*（当帧池追加；life>0 同时入环形缓冲）→ [Render] 侧 DebugOverlay 调 SwapDebugFrame（交换 + 环形缓冲持久项并入当帧视图）→ 只读录制；
- **异步**：无 Job 面；环形缓冲自旋保护覆盖 [Game] 写 vs [Render] 并入读的窗口；
- **销毁**：当帧池随帧槽重置；环形缓冲随 Shutdown 清理（lifecycle 编排序）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 当帧池满 | 丢弃新项 + DEBUG 计数 | 不崩溃；不计入环形缓冲 |
| 持久环形缓冲满（64KB） | **淘汰最旧**（契约语义） | 不崩溃 |
| Release 构建 | DebugDraw* 全体宏裁剪（含 DebugDrawText） | 零运行时开销；调用点编译消失 |
| 视图越期访问（消费侧） | 消费方代际/有效性防御（post_passes 侧校验） | 本叶返回失效标记视图 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算/指标 | 依据 |
|---|---|---|
| 池写入 | **热点函数（父详设 §6）**：10 万线段/帧追加 <0.5ms 目标 | 拆分内化值，登记打点面 |
| 复杂度 | 追加 O(1)；环形淘汰 O(1)；交换 O(1) 指针翻转 | — |
| 压测 | 64KB 上限逼近长跑（淘汰正确性）；Release 裁剪编译验证 | 父详设 §8 |

**Profiler 打点注记（S-6-ARB-2 同口径收口，2026-11-28）**：池写入耗时打点经模块级 →Profiler 显式边（DAG 已登记合法边）就近打点，stats 叶仅聚合自身——低侵入一致性建议，不强制单方落定（guardian 意见 2）。

---

## 7. 序列化/持久化规则

无自有持久化（注明项）：调试数据为纯会话级；不落盘。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Line/Box/Sphere/Text 写入→交换→只读视图内容逐项等价（端到端）；life>0 持久项跨帧出现 |
| 边界 | 64KB 环形上限逼近（淘汰最旧断言）；当帧池满丢新项计数；life=0 与 life>0 分流；空帧视图 |
| 异常 | Release 构建宏裁剪（调用点编译消失验证）；失效视图标记；容量 0 配置退化 |
| 并发 | 多调用点并发追加（当帧池单写者约束的并发面验证——多生产者单消费者）；环形缓冲自旋正确性（无丢失/无重复）；交换与写入窗口竞态 |

---

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

| # | 决策点 | 跨叶联动 | 说明 |
|---|---|---|---|
| RD-L-18 | 池溢出策略一致性：当帧池丢新项（本叶当前基线）vs 统一淘汰最旧（与环形缓冲语义对齐） | **联动 post_passes**（呈现语义观测） | 两种语义并存需确认可接受性（丢新=保最新帧语义；淘汰旧=保持续面语义）。**已放行（倾向=当帧池丢新项，保最新帧语义）**——持久环形缓冲淘汰最旧契约不变（推荐结论留档，可人工改判） |
| RD-L-19 | 文本渲染实现通道：位图字集（当前基线）vs SDF | **联动 post_passes**（DebugOverlay 录制面，与其 RD-L-11 同源同议） | DebugDrawText 语义 v1-frozen 面内实现自由；仅影响池内容格式。**已放行（倾向=位图字集）**——与 post_passes RD-L-11 同源同议（推荐结论留档，可人工改判） |
