# Renderer 叶子详细设计：lifecycle（模块生命周期）

> 文档版本：v1.2（2026-11-29 架构收口修订批：新增 §4.5「跨模块 GPU 关停统一时序」权威节 + 五场景处置矩阵；§4.4/§5 关停 Job 超时口径对齐四段状态机；**用户直接授权修订批，待 guardian 事后复核**；v1.1 = 2026-11-29 初版 + 工单包 ⑧ 回填）　评审状态：**已冻结落卷 2026-11-29**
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

### 4.5 跨模块 GPU 关停统一时序（**权威节，v1.2 新增，2026-11-29 架构收口修订**）

> 本节为 Asset/Renderer/RAHI 三模块 GPU 关停的唯一权威时序（App 关停全序中的"阶段 P 预关停段 + Renderer 段 + Asset 段"展开）；asset/facade §4、asset_module §4.4、rahi/device §4.4、App §4.3 均以本节为序引用。**取代既有表述**：asset/facade §4 关停段"GPU 侧步骤归 Renderer 关停段句柄归还链"、App §4.3 v1.0"Renderer 段内完成 Asset 管辖句柄的全部 Release/Unload 归还"——归还语义保留，但 Asset **自有** GPU 资产的退役上移至预关停段（设备有效窗口内由 Asset 自己执行，不再寄宿于 Renderer 段）。生效口径 = v1.2 本节。

| 步 | 动作 | 调用方 | 资源归属 | 完成条件（可进入下一步的证明） |
|---|---|---|---|---|
| 0 | 停产帧（停止新增渲染帧提交） | APP-4 退出帧边界（RunMainLoop 返回前） | 帧管线归 Renderer | 停产帧执行完毕，此后无新帧进入 |
| 1 | 停止新增资产请求与上传（拒收态置位） | APP-3 阶段 P 调 Asset.PreShutdownQuiesce 第一段 | 加载/上传管线归 Asset | 拒收态生效，新 Load/上传提交 → 具名拒绝 |
| 2 | 收口在途任务及回调（IO 线程 + 上传管线 join/收口，四段状态机段 ①→③） | Asset（自查自有线程与管线） | IO 线程/上传队列归 Asset | join 成功 / 收口原语 Ok（App §4.5 口径） |
| 3 | 消费者归还引用（Scene/Editor/插件/Audio 对 Asset 句柄 Release/Unload） | 各消费者模块在**各自关停段**内执行（先于本表） | 句柄引用计数归 Asset | 归还后引用计数归零（残余 = 计数告警不阻塞） |
| 4 | Asset 退役**自有** GPU 资产（全部 Ready 资源 Unload 编排 → evictor 销毁 GPU 实体，入 RAHI 帧尾安全队列——**设备有效窗口内执行**） | Asset（evictor 调用权归 Asset；销毁经 RAHI-5 帧尾安全队列，MEM-R06） | GPU 实体归 Asset | Unload 编排完成、evictor 队列零在飞（CPU 侧账面归零） |
| 5 | Renderer 归还 Asset 管辖残余句柄引用（Release/Unload，无 Destroy 权）+ 退役**自有** GPU 资源（非池化 Destroy 入帧尾安全队列） | Renderer（lifecycle 关停段） | 池化/非池化目标归 Renderer（池 = RenderTargetPool） | 归还计数一致；自有 Destroy 全部入队 |
| 6 | RAHI FlushIdle（第一轮）→ 排空帧尾安全队列（含步 4/5 销毁项）→ swapchain 销毁 → 池化目标释放（清池、代际失效并入队 Destroy）→ FlushIdle（第二轮）→ 排空队列 → 核对句柄统计 | Renderer（编排）；FlushIdle/队列排空/句柄统计归 RAHI | 帧尾安全队列/句柄表归 RAHI | 两轮均确认相应 GPU 工作已完成。设备仍有效时，仅纯账本残留可告警后继续 |
| 7 | 销毁设备（DestroyDevice：钩子逆序 teardown → 后端实例销毁） | Renderer 经 RAHI（RAHI-1 唯一编排） | 设备归 RAHI | DestroyDevice 返回。已确认 DeviceLost 走下表短路路径 |
| 8 | CPU 残余清理（**设备销毁后合法**）：Asset CPU 注册表/账本/统计复核、IO 线程收尾、Renderer 各叶逆序反初始化、RAHI 非设备态残余 | Asset 段 / Renderer 段 / RAHI 段 | 各自 CPU 态 | 各段自检通过（非零残留 = Error 告警不阻塞） |

**P2-4（3A）**。每轮先检查 `FlushIdle`，再核对延迟销毁队列及句柄账本。fence 等待超时、后端错误导致完成未知，或残留仍涉及待执行的设备操作时，Renderer 上报关停失败，App 执行 `ProcessTerminate(3)`。只有已证明 GPU 完成且剩余项仅为统计或账本差异时，记录 Error 和泄漏记录后继续销毁。已确认 DeviceLost 按下表处理。

**CPU 清理与设备销毁的分界**：步 7 结束后仅允许纯 CPU 态操作（内存释放、账本对账、统计落盘）。

**五场景 GPU 资源最终处置矩阵**：

| 场景 | 处置 | 失败路径 |
|---|---|---|
| 正常退出 | 步 0~8 全序完成；GPU 资源按归属全退役 | — |
| 仍有常驻资产（Pinned 未归还） | 步 3 残余引用计数告警 → 步 4 强制 Unload 编排（Pinned 强解引用 = 策略裁量点，默认记 Error 强制退役）→ GPU 资产最终处置方 = Asset（evictor，步 4） | 强解失败 → 计数不一致告警继续；销毁项仍入步 6 排空 |
| 上传未完成（在途上传滞留） | 步 1/2 拒收 + 收口：在途上传取消/等待（取消点契约）；未能确认收口 → 本段失败上报 → **进程级终止兜底**（App §4.5） | GPU 资源交 OS 回收，不做部分销毁 |
| 初始化只完成一部分（Renderer/RAHI Init 部分失败回滚后退出） | 已初始化叶逆序回滚（lifecycle §5）；未创建的 GPU 资源不存在；已创建部分按步 4~7 同序退役（池为空则空转） | 回滚失败 → Result 失败上交 App（ExitCode=1）；不进入步 8 之后依赖完整状态的段 |
| 设备已丢失（关停前 DeviceLost） | 步 4~6 的 GPU 侧动作全部**跳过执行但保留账面注销**（销毁调用以 DeviceLost 短路返回，RAHI 侧标注设备无效）→ 直接步 7 DestroyDevice（短路清理路径）→ 步 8 CPU 清理；GPU 资源最终处置方 = OS/驱动（设备已失效，无destroy可执行） | DestroyDevice 失败 → Error 告警继续（设备丢失下唯一目标 = 进程干净退出） |

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| RAHI CreateDevice 失败 | 降级保守管线（C7，能力裁剪） | 再失败 → Result 失败上交 App |
| Init 部分失败 | **已初始化叶逆序回滚**（状态表驱动） | 无半初始化残留 |
| 剔除 Job 等待超时（关停期） | 有界超时未确认 → Fatal 日志 + 关停段失败上报编排面 → 进程级终止兜底（ProcessTerminate(3)，App §4.5——2026-11-29 收口修订，取代"强制收敛 + DEBUG 告警后继续关停"表述：Job 未确认退出时继续触碰 GPU 资源与其构成竞态） | 关停不挂死（THR-R08——以终止路径保退出，不以跳过续析构保退出） |
| FlushIdle 排空校验失败（第一轮/第二轮） | 按 §4.5 的 GPU 完成证明处理。GPU 完成未知时上报 App 终止，纯账本残留记 Error 并登记泄漏 | 两轮分别校验。已确认 DeviceLost 走短路清理 |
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
