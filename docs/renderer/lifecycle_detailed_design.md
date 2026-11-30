# Renderer 叶子详细设计：lifecycle（模块生命周期）

> 文档版本：v1.1（2026-11-29 初版 v1；2026-11-28 工单包 ⑧ 决议回填 + RD-L 编号重编号）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/renderer_module_detailed_design.md` v1.1 —— 映射小节：§4.1、§4.3、§4.4（全部）、§3.1（arena 所有权段）、§3.3（渲染目标销毁口径）、§7（序列化钩子段）、§8（合规测试点关联）
> 拆分文档：`docs/renderer/split_L1.md` —— 对应条目：REND-9（§2 第一层）；拓扑位置（唯一全向编排边·单向出边）与特化禁令见其 §4/§5
> 模块级契约头：`renderer_common_types.h`（非叶子；配置/状态类型消费）
> 行数预算：**≤500 行**（拆分预估业务 C++ ≈330：Init ≈120 + 关停序 ≈90 + 重建编排 ≈60 + 组件注册/序列化钩子 ≈60；v1.1 增补池化释放编排 ≈+15，仍在预算内）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **待评审** | 精细设计初版，待 guardian 校验；特别校验项：**唯一全向编排边单向性**（无回边）、RAHI CreateDevice/DestroyDevice 唯一调用叶（对齐 App 详设 P1-2 边界定性）、RD-ARB-7 挂账（arena 按 Core 现状表述） |
| R2 | **决议回填（工单包 ⑧ + 批处理）** | 工单包 ⑧ 落地（2026-11-28，归档 LEAF-BATCH2-ARB6-10.md）：Destroy 序重排——池化目标释放序列置于 swapchain 销毁之后（§4 v1.4 重排）；重建期池化目标代际失效处理（GPU-R06 v1.4 细则）；**RD-L 编号沿用重编号**：本叶 §9 编号 20/21/22 → RD-L-25/26/27（与 camera RD-L-20/21 解冲突；fg_execute §9 RD-L-05 交叉引用已按 RD-L-25 口径），RD-L-25/26 加落定注记 |

---

## 1. 模块定位与边界

### 1.1 单一职责
模块生命周期编排（**唯一全向编排边，单向出边**）：Init（RAHI CreateDevice 经 RAHI 流程、内建 Pass 注册至 fg_declare 注册表、材质变体表构建、DebugDraw 池/双缓冲 arena 预分配、ECS 组件注册 + ComponentSerializerHooks 提供 Scene、预算 <200ms 不含 shader 编译）；关停（THR-R09 渲染段全序，**v1.4 重排：池化目标释放序列置于 swapchain 销毁之后**）；交换链重建编排（重建标志 → Pass 边界检查由 fg_execute 触发 → **非池化渲染目标随建随毁；池化目标不随建随毁、经代际失效处理（GPU-R06 v1.4 细则，工单包 ⑧）**）；RenderTargetPool 物理 Destroy 编排归本叶（帧尾安全队列唯一入口，MEM-R06）；DoubleBufferArena 实例归属与容量配置（物理分配启动期一次性，稳态零分配）。

### 1.2 明确不做什么（边界裁剪）
- 不做每帧渲染逻辑（编排面零每帧路径——重建检查点在 fg_execute，本叶只提供入口）；
- **对 Asset 管辖句柄只走 Release/Unload 归还，无 Destroy 权**（GPU 实体由 Asset evictor 销毁，防双重销毁——父详设 §4.4）；
- **渲染目标 Destroy 必须入帧尾安全队列**（MEM-R06 唯一入口；**v1.4：池化目标（RenderTargetPool 管辖）的清池释放同走此唯一入口，释放时点在 swapchain 销毁之后**）；
- 不做 PERF 阈值定义（Config 从 06 §3 预算派生，无硬编码副本）；
- 不做场景持久化格式（仅序列化钩子登记）。

### 1.3 依赖上下
- **允许依赖**：模块内**全部其他叶子**（编排 Init/关停/注册/重建——唯一全向编排边，单向出边，无回边）；外部 RAHI（CreateDevice/DestroyDevice/FlushIdle——**模块内唯一调用叶**）、Asset（句柄 Release/Unload）、ECS（组件注册）、Core；
- **禁止依赖**：split_L1 §5 统一禁令全集；Scene/Physics/Editor/App（序列化钩子为 Scene 消费本叶提供的 Hook 面，非本叶调 Scene——方向不可反）。

---

## 2. 对外公开 API 契约

> 线程标注（THR-R01 继承）：Init/Shutdown **[Game]**（父详设 §2 头注：初始化/资源管理 [Game]）；RecreateSwapchain [Game]/[Render]（fg_execute 回调触发时在 [Render] 上下文——双模式兼容 RD-ARB-2）。
> ABI 档位：Init/Shutdown 签名 **v1-frozen**；RendererConfig 字段集 **v1-evolving**。

```
fn Init(RendererConfig) -> Result<void>          // [Game]；装配期由 App 调用（父详设 §4.1）
type RendererConfig {                            // v1-evolving
  drawCallWarnRatio = 0.8                        // 从 PERF-R01 预算派生，不硬编码阈值副本（06 §3）
  shadowCascade = 2                              // RD-ARB-3 当前口径
  arenaCapacity = 8MB/帧                         // DoubleBufferArena 默认容量
  // …（重建重试上限等派生配置透传面，见 fg_execute §9 RD-L-07）
}
fn Shutdown() -> Result<void>                    // [Game]；THR-R09 渲染段（v1.4 重排后全序，见 §4）
fn RecreateSwapchain() -> Result<void>           // 重建编排入口；经 Init 注入回调供 fg_execute 消费
                                                 //  （编排单向边 lifecycle→fg_execute，编译单元无反向依赖）
—— 组件注册/序列化钩子（父详设 §4.1/§7）——
注册 MeshRenderer/Light/Camera/Environment 组件（Environment 为单例集）
提供 ComponentSerializerHooks 给 Scene（schemaId 沿用 Scene 0x0003；字段清单由本模块登记）
```

**错误码归因**：Init 失败复用 Core 通用段（InvalidParam 等）+ RAHI 失败语义透传；无自有 0x0006 新增。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **模块状态表**：各叶 Init 序依赖矩阵 + 已初始化集合（部分失败逆序回滚依据）；
- **DoubleBufferArena**：实例归属与容量配置归本叶（RD-ARB-7 挂账：Core 契约回填前按 Core 详设现状表述）；物理分配启动期一次性（Tag=PerFrame 语义，稳态零分配）；溢出走 Core FrameArena 溢出链表路径（MEM-R02）；
- **RenderTargetPool 池本体（v1.4，工单包 ⑧）**：物理实体跨帧存续（常驻态，Tag=RAHI）；租借/归还经代际句柄（MEM-R04）；池规划产出归 fg_compile resourcePlan，**物理创建与 Destroy 编排归本叶（帧尾安全队列唯一入口，MEM-R06）**；本叶持有池清空编排面（关停/淘汰时调用）；
- **帧尾安全队列**：自有渲染目标/虚拟资源物理句柄（含池化目标）RAHI Destroy 唯一入口（MEM-R06）；
- **禁止持有**：Asset 管辖句柄的 Destroy 权（结构性禁止）；ECS 组件内部指针；各叶内部状态越面访问（仅经各叶公共/编排面）。

---

## 4. 关键时序流程

- **初始化（父详设 §4.1 序）**：RAHI CreateDevice（失败→降级保守管线 C7）→ 内建 Pass 注册（fg_declare 注册表）+ 材质变体表构建（shader 字节码经 Asset Ready 后绑定）→ DebugDraw 池/双缓冲 arena 预分配 → ECS 组件注册 + ComponentSerializerHooks → 重建回调注入 fg_execute → 返回 Result；预算 <200ms（不含 shader 编译）；
- **每帧**：零编排路径（重建回调为被动触发）；
- **重建（§4.3）**：fg_execute Pass 边界触发回调 → RecreateSwapchain → 渲染目标重建（尺寸变化；**v1.4：非池化目标随建随毁重建；池化目标不随建随毁——旧规格池项句柄代际递增失效、新规格按池化分配（fg_compile §3.1 语义，GPU-R06 v1.4 细则）**）→ renderTargetBytes 记账 delta 投递（**v1.4：按池化持有量增减**，stats 叶）→ 正常执行；期间不崩溃（GPU-R06）；
- **关停（§4.4·THR-R09 渲染段；v1.4 重排）**：停产帧 → 最后一个 CompiledFrame 执行完毕 → 取消/等待剔除 Job（有界超时，Job 撤销段）→ 自有**非池化**渲染目标/虚拟资源物理句柄 RAHI Destroy（入帧尾安全队列）→ 材质/网格等 Asset 句柄经 Asset Release/Unload 归还引用计数（**无 Destroy 权**）→ RAHI FlushIdle → 帧尾安全队列排空校验（第一轮）→ **swapchain 销毁 → 池化目标释放（RenderTargetPool 清池：池化句柄代际递增失效 + 物理 Destroy 入帧尾安全队列——v1.4 重排：池化目标释放序列置于 swapchain 销毁之后，工单包 ⑧；对齐 GPU-R06 v1.4「池化目标不随重建随建随毁、关停期延后集中释放」）** → RAHI FlushIdle → 帧尾安全队列排空校验（第二轮）→ RAHI DestroyDevice → 各叶逆序反初始化。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| RAHI CreateDevice 失败 | 降级保守管线（C7，能力裁剪） | 再失败 → Result 失败上交 App |
| Init 部分失败 | **已初始化叶逆序回滚**（状态表驱动） | 无半初始化残留 |
| 剔除 Job 等待超时（关停期） | 有界超时 → 强制收敛 + DEBUG 告警 | 关停不挂死（THR-R08） |
| FlushIdle 排空校验失败（第一轮/第二轮） | DEBUG 告警 + 泄漏登记 → 继续 DestroyDevice | 开发期暴露（长跑零泄漏验收兜底；第二轮为池化释放段专项校验，v1.4） |
| 重建期间渲染目标重建失败 | 保守管线降档重试一次 → 失败跳帧；池化项代际失效路径按 fg_compile §3.1 重新租借 | 不崩溃（GPU-R06） |
| Asset 句柄归还失败 | 计数告警（引用计数不一致信号） | 不阻塞关停序 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算/指标 | 依据 |
|---|---|---|
| Init | **<200ms**（不含 shader 编译） | 父详设 §4.1 |
| 关停 | 有界（Job 等待超时上限内收敛；安全队列排空有界轮次——**v1.4：两轮排空（非池化段+池化释放段）**） | THR-R08/R09 |
| 复杂度 | 编排序 O(叶数)；无每帧路径 | — |
| 压测 | 30 分钟长跑零泄漏（§6 压测集）；重建 1000 次编排稳定（**v1.4：含池化代际失效/复用**）；Init/Shutdown 循环 100 次状态收敛 | 父详设 §6/§8 + 工单包 ⑧ |

**Profiler 打点注记**：Init 分段耗时/关停分段打点登记为 stats 叶供给面消费（低侵入一致性建议，不强制单方落定——guardian 意见 2）。

---

## 7. 序列化/持久化规则

- Renderer 无自有持久化格式（父详设 §7）；本叶为序列化钩子登记方：MeshRenderer/Light/Camera/Environment 字段清单经 ComponentSerializerHooks 登记，schemaId 沿用 Scene 0x0003；
- 组件字段演进：新增字段 = Scene schema 小版本；废弃走迁移器（Scene 职责），本叶只更新钩子；
- 着色器缓存 = 唯一未来持久化项（schemaId 0x0004 预留，**ARB-D11 落定前不生效**）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Init 全序（§4.1 逐段断言）；关停全序（§4.4 逐段断言：安全队列→归还→FlushIdle→**swapchain 销毁→池化目标释放→FlushIdle 二轮**→DestroyDevice——v1.4 段序断言）；重建编排全链（联动 fg_execute 用例；v1.4：含池化目标不销毁+代际失效断言） |
| 边界 | arena 容量 8MB 配置往返；Config 全字段缺省；Init 预算 <200ms 计时；空池关停（池化释放段零项退化） |
| 异常 | CreateDevice 失败降级链；Init 部分失败逆序回滚（无残留断言）；FlushIdle 一/二轮校验失败登记；关停 Job 超时收敛 |
| 并发 | [Game] 单线程 Init/Shutdown 断言；RecreateSwapchain 在 [Render] 回调上下文的双模式行为等价（RD-ARB-2）；重复 Init/Shutdown 拒绝 |
| 合规 | **对 Asset 管辖句柄 RAHI Destroy 零调用扫描**；CreateDevice/DestroyDevice 唯一叶断言；Scene/Physics/Editor/App 符号零引用；ImGui 零引用（DEP-R07）；渲染目标（含池化目标）Destroy 全部入帧尾安全队列（MEM-R06 路径扫描；v1.4：池化释放段序在 swapchain 销毁之后断言） |

---

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **编号沿用注记（2026-11-28 批处理：RD-L 编号跨叶冲突重编号）**：本叶原 RD-L-20/21/22 重编号为 **RD-L-25/26/27**（与 camera RD-L-20/21 解冲突；fg_execute §9 RD-L-05 交叉引用按 RD-L-25 口径一致）。工单包 ⑧ 的 Destroy 序重排（池化目标释放置于 swapchain 销毁之后）为决议连带变更直接回填 §1/§3/§4，非本表议题。

| # | 决策点 | 跨叶联动 | 说明 |
|---|---|---|---|
| RD-L-25 | 重建编排入口形态确认：Init 注入回调（当前基线，与其同源）vs 共享帧状态对象轮询 | **跨叶联动 fg_execute**（与其 §9 RD-L-05 同源同议，须合并为单一工单） | 两叶各自登记，guardian 收集时合并。**落定注记（2026-11-28）**：与 fg_execute RD-L-05 同源同议合并为单一工单，已放行（倾向=Init 注入回调，回调注入保持编译单元无反向依赖/拓扑合规；推荐结论留档，可人工改判） |
| RD-L-26 | arena 容量演进：8MB 固定默认+Config 可配（当前基线）vs 场景驱动自适应 | **联动 RD-ARB-7**（Core DoubleBufferArena 契约回填——回填不改变叶子框架，仅表述同步）/ extract | 自适应与"稳态零分配"承诺存在张力。**落定注记（2026-11-28）**：维持 8MB 固定默认+Config 可配基线（自适应留作演进项，稳态零分配承诺优先；推荐结论留档，可人工改判） |
| RD-L-27 | 组件字段清单演进触发验证面：钩子更新与 Scene schema 小版本的双向同步校验（新增字段漏登记的检测机制） | **联动 Scene**（ComponentSerializerHooks 消费方）/ extract（消费字段面） | 文档维护项属性居多，可降级为测试项而非仲裁项（编号沿用重编号 22→27，结论不变） |
