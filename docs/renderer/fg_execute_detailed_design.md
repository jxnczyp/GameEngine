# Renderer 叶子详细设计：fg_execute（帧图执行编排/Submit/Present）

> 文档版本：v1.2（2026-11-29 架构收口修订批：新增 §4.1 重建发现边界与录制中止收口语义（GPU-R06 v1.6 修订联动）；**用户直接授权修订批，待 guardian 事后复核**；v1.1 = 2026-11-29 初版 + 工单包 ⑨ 回填）　评审状态：**已冻结落卷 2026-11-29**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/renderer_module_detailed_design.md` v1.1 —— 映射小节：§2.3（Execute 行）、§4.2（渲染帧段）、§4.3（交换链重建·消费侧）、§5（DeviceLost 行）、§8（重建/降级测试点）
> 拆分文档：`docs/renderer/split_L1.md` —— 对应条目：REND-1c（§3 第二层）；拓扑位置与特化禁令见其 §4/§5
> 模块级契约头：`renderer_common_types.h`（非叶子；RenderViewSet 消费位——v1.4 多 View 化）
> 行数预算：**≤500 行**（拆分预估业务 C++ ≈200：每帧编排 ≈90 + 异步降级 ≈50 + Submit/Present ≈40 + 重建检查 ≈20）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **待评审** | 精细设计初版，待 guardian 校验；特别校验项：**RD-ARB-2 双模式兼容表述**（[Render] 常态 / M3 前 [Game] 合并运行，ARB-D08）与重建回调注入形态（§9 RD-L-05） |
| R2 | **决议回填（工单包 ⑨）** | 多 View 执行面注记（2026-11-28）：RenderFrame 消费 RenderViewSet（v1.4 多 View 化），**逐 View 展开**声明→Compile→Execute 编排；**单 QueueType 维持**（本叶 RD-L-05/06/07 结论不受多 View 化影响；fg_declare RD-L-01 单 QueueType 维持不动）；Execute 冻结签名不变 |

---

## 1. 模块定位与边界

### 1.1 单一职责
Execute 与每帧编排：取 builder → 消费 fg_declare 注册表逐个声明内建 Pass → 调 fg_compile.Compile → 按 CompiledFrame.passSequence 逐 Pass 录制（CmdBuffer 经 RAHI AcquireCmdBuffer）→ RAHI Submit/Present；async Compute 能力缺失降级（C7）；交换链重建标志的 **Pass 边界检查点**；DeviceLost 隔离路径消费（RAHI §5，跳帧重试，连续 N 帧 → 上层决策）。

### 1.2 明确不做什么（边界裁剪）
- 不做屏障推导/别名（fg_compile 唯一落点——本叶对屏障**仅按表转发**，零推导逻辑）；
- 不做 Pass 录制内容（passes 叶）；
- 不做交换链重建编排本体与渲染目标重建（lifecycle——本叶只持有检查点与注入回调）；
- 不做统计聚合/阈值判断（stats——只投递计时数据）；
- **禁止对 DeviceLost 自行 Fatal 决策**（连续 N 帧上交上层，split_L1 §5 特化禁令）；
- **禁止绕过注册表直接调用 Pass 私有实现**（编排面仅经 fg_declare 注册表）；
- 不做激活相机集维护（camera API + App/Editor——本叶仅逐 View 展开消费 RenderViewSet，v1.4）。

### 1.3 依赖上下
- **允许依赖**：模块内 fg_compile（CompiledFrame）、fg_declare（builder/注册表）、scene_passes + post_passes（注册表消费）、stats（计时投递）、common_types（RenderViewSet——v1.4 多 View 化）；外部 RAHI（AcquireCmdBuffer/Submit/Present 抽象面）、Core、Profiler；
- **禁止依赖**：split_L1 §5 统一禁令全集；**特化**：`vk*` 零符号（DEP-R04）；无 lifecycle 编译单元依赖（重建入口经 Init 注入回调消费——编排单向边 lifecycle→fg_execute，见 §9 RD-L-05）。

---

## 2. 对外公开 API 契约

> 线程标注（THR-R01 继承）：**[Render]**；M3 前合并运行 = **[Game]**（双模式兼容表述，入口签名两模式一致——ARB-D08 切换点不改 API 面，RD-ARB-2）。
> ABI 档位：Execute 签名 **v1-frozen**（父详设 §2.7，v1.4 多 View 化不改此签名）；每帧编排入口 RenderFrame 为 **internal**（父详设 §2.3 未冻结面）。

```
fn Execute(CompiledFrame) -> Result<void>    // [Render]；父详设 §2.3 冻结签名；
                                             //  DeviceLost 隔离路径见 RAHI §5
fn RenderFrame(camera) -> Result<void>       // internal；[Render]（M3 前 [Game] 合并调用）；
                                             //  每帧编排：builder → 注册表声明 → Compile → Execute
                                             //  【v1.4 多 View 注记（工单包 ⑨）】camera 参数=
                                             //  RenderViewSet 激活集内单 View 句柄——本叶按激活集
                                             //  逐 View 展开上述编排链（每 View 一次声明/Compile/Execute）；
                                             //  RenderViewSet 整体由 extract 产出（v1.4）
—— 消费面（Init 注入，非编译依赖）——
fn BindRebuildCallback(lifecycle 重建入口回调)   // internal；lifecycle Init 期注入，编排单向
```

**错误码归因**：0x0006_0001/0002 透传（编译失败）；Present 层错误（Outdated/SurfaceLost/DeviceLost）经 RAHI Result 语义透传上层，本叶不新增错误码。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- 编排状态机：{Running, RebuildPending, **FrameAborted(录制中止收口态，v1.2 新增——单帧内态，收口后回到 RebuildPending)**, DeviceLostRetry(count)}——跨帧常驻，仅本叶所有；
- CompiledFrame 只读消费（写路径合规扫描为零）；RenderViewSet 只读消费（extract 产物——**v1.4 多 View 化：逐 View 只读遍历，View 间零交叉写**）；
- **禁止持有**：Pass 私有实现指针（仅注册表条目）；ECS 指针；跨帧缓存 RAHI 物理句柄（每帧按 resourcePlan 取用；**v1.4：池化目标经 RenderTargetPool 租借句柄使用，随用随取不缓存**）；CmdBuffer 跨帧引用。

---

## 4. 关键时序流程

- **初始化**：lifecycle 注入重建回调；无其他自有 Init；
- **每帧（[Render] 常态 / M3 前 [Game] 合并）**：RenderFrame → 按激活相机集**逐 View 展开**（v1.4）——View 循环体：fg_declare 建 builder + 注册表声明序执行 declareEntry → Compile（失败→跳帧+诊断透传）→ AcquireCmdBuffer → 按 passSequence 逐 Pass：**边界处检查重建标志**（RebuildPending → 调 lifecycle 注入回调，成功后继续；v1.4：重建=全局事件，池化目标经代际失效+重新租借，不随建随毁——GPU-R06 v1.4 细则）→ 按 barrierTable 经 RAHI 抽象面**按表转发**屏障 → Pass execute 录制 → Submit → Present → 帧计时投递 stats；
- **异步**：async 队列标记 Pass 提交至声明的 QueueType（**单 QueueType 维持，v1.4 多 View 化不改变队列面**）；能力缺失 → 主队列合并（C7，DEBUG 计数）；
- **销毁**：无自有 GPU 资源；DeviceLostRetry 计数复位；回调解绑（Shutdown 序由 lifecycle 编排）。

### 4.1 重建发现边界与录制中止收口（v1.2 新增，GPU-R06 v1.6 修订联动，2026-11-29）

**发现边界（三入口，全部收敛到 RebuildPending 标志）**：
1. 帧边界（安全点）：resize 事件等在帧开始前已置位 → RenderFrame 入口检查 → 本帧起以新规格重建后编译录制（原路径）；
2. Pass 边界检查点（§4 既有）：录制中在 Pass 间隙发现标志 → 当前帧**继续完成**（已录制段均引用重建前资源，本帧自洽），帧末 Present 前不销毁任何旧目标——重建执行推迟至帧边界；
3. **录制中发现（v1.2 新增收口语义）**：Present 返回 Outdated/SurfaceLost，或录制中途被外部置位且当前帧继续执行已不安全（如 Acquire 返回 Outdated）→ **本帧中止**，进入 FrameAborted 收口：
   - 已获取的交换链图像：不 Present、不回写，视为本次 Acquire 作废（下一次 Acquire 在重建后重新执行）；
   - 未提交命令：已录制 CmdBuffer **Reset（不经 Submit）**——命令引用的旧附件句柄全部作废；
   - 已提交仍在飞行的更早帧命令：**不受影响、不等待**（其引用的池化/非池化目标经代际句柄持有，安全队列延迟销毁保证在飞引用安全——MEM-R06）；
   - 同步状态：本帧新建的 semaphore/fence 语义废弃，帧同步资源按 RAHI 帧槽环契约回收，不跨重建复用；
   - 收口完成 → 置 RebuildPending → 下一帧边界（安全点）执行 lifecycle 注入回调 RecreateSwapchain → **重新 Compile（旧 CompiledFrame 全量作废，禁止沿用——fg_compile §4.2 失效边界）** → 重新 Acquire 图像 → 从头录制。

**重建后禁令（GPU-R06 v1.6）**：重建完成后不得继续执行或提交任何引用旧附件句柄的命令、不得沿用旧 CompiledFrame/旧屏障表/旧池租借计划——旧计划全部经编译期全量失效（fg_compile §4.2）。

**三类重建与设备丢失的处置边界（v1.2 落定）**：
| 类型 | 触发 | 处置 |
|---|---|---|
| 同设备交换链重建 | resize / Present Outdated | 全量重建入口（lifecycle RecreateSwapchain）+ 池化目标代际失效；**兼容池项复用条件 = 同一逻辑设备 + 设备仍有效 + GPU 完成条件满足（在飞 fence 确认零引用，GPU-R06 v1.6）** |
| Surface 丢失 | Present SurfaceLost | 走同一重建入口（Surface 重创建 ⊂ RecreateSwapchain）；Surface 重创建失败 → 事件上报上层（App 裁量退出/重试——本叶不自决，DeviceLost 行同口径） |
| Vulkan 逻辑设备丢失/更换 | DeviceLost | **进入明确终止路径，不做运行中完整设备热重建**（v1.2 落定——设备更换伴随全部句柄代际失效，跨设备池化复用为零；完整重建 = App 优雅关停 → 重启装配，其 GPU 关停按 renderer/lifecycle §4.5 矩阵"设备已丢失"行执行） |

DeviceLost 跳帧重试语义不变（RAHI §5：跳帧重试，连续 N 帧 → 事件上报上层 Fatal 决策，禁自决——§1.2 禁令原样保留）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Compile 失败 | Result 透传 + 诊断；本帧跳过渲染 | 开发期错误（启动/热载期暴露） |
| Present 返回 Outdated/SurfaceLost | 置 RebuildPending → 下一帧边界（安全点）执行重建（§4.1 收口语义：失败 Present 无图像返回，本帧自然终结） | 期间不崩溃（GPU-R06）；重建后重新 Compile/Acquire/录制（v1.4：池化目标代际失效+重新租借） |
| DeviceLost | RAHI 隔离帧路径（§5）→ 跳帧重试 | **连续 N 帧失败 → 事件上报上层 Fatal 决策（禁自决）** |
| async 能力缺失 | 主队列合并降级 | C7；DEBUG 计数 |
| Pass execute 内句柄失效 | 消费侧已过滤 + 本叶防御计数；池化句柄失效 → 代际校验拦截 + 重新租借（v1.4） | 不中断帧（单 Pass 跳过实例级失败不成立——实例过滤在提取期） |
| AcquireCmdBuffer 失败 | 跳帧 + 计数 | 不崩溃 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算/指标 | 依据 |
|---|---|---|
| 各 Pass 录制合计（经本叶编排） | ≤1ms（PERF-R02 render 线程 8ms 预算内分配份额，Submit/等待另计；**v1.4：多 View 按 View 数线性放大，单 View 份额不变**） | 父详设 §6 |
| 编排开销 | ≤0.05ms/帧（分发/检查/表转发） | — |
| 复杂度 | O(P×View 数) 每帧编排（v1.4）；重建标志检查 = 原子读 O(1) | — |
| 热点 | Pass 分发循环、屏障表转发 | — |
| 压测 | 交换链重建 1000 次（任意 Pass 边界触发，联动 RAHI 用例）；双模式行为等价；多激活 View 编排等价性（v1.4） | 父详设 §6/§8 + 工单包 ⑨ |

**Profiler 打点注记（S-6-ARB-2 同口径收口，2026-11-28）**：recordMs/submitMs 计时打点经模块级 →Profiler 显式边（DAG 已登记合法边）就近打点，stats 叶仅聚合自身——低侵入一致性建议，不强制单方落定（guardian 意见 2）。

---

## 7. 序列化/持久化规则

无自有持久化（注明项）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | RenderFrame 全链（声明→Compile→录制→Submit→Present）；barrierTable 按表转发与表条目一致；多激活 View 逐 View 编排序等价（v1.4） |
| 边界 | Compile 失败跳帧；Present Outdated → Pass 边界重建恢复；async 降级矩阵（能力缺失×队列声明组合）；单 View 激活集（兼容原单相机语义，v1.4） |
| 异常 | DeviceLost 跳帧重试序列 → 连续 N 帧事件上报（不 Fatal）；回调未注入时重建标志行为（告警+跳帧）；池化句柄失效重建租借路径（v1.4）；**录制中止收口（§4.1）：录制中置重建标志/Acquire Outdated → FrameAborted 收口断言（未提交命令 Reset、已获取图像作废、无旧计划沿用）** |
| 并发 | 双模式等价断言（[Game] 合并 vs [Render] 独立线程，输出序列一致）；重建标志原子检查无竞态；RenderViewSet 逐 View 只读（View 间零交叉写扫描，v1.4） |

---

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **v1.1 决议状态注记（2026-11-28，工单包 ⑨ 落地）**：多 View 化落定后，本叶 RD-L-05/06/07 已放行结论均不受影响（逐 View 展开复用同一注入回调/按表转发/常量基线口径）；**单 QueueType 维持**（fg_declare RD-L-01 维持单 QueueType 不动——多 View 不引入多队列面）。本表条目均已放行，仅作决策留档。

| # | 决策点 | 跨叶联动 | 说明 |
|---|---|---|---|
| RD-L-05 | 重建检查点注入形态：lifecycle Init 注入回调（当前基线）vs 共享帧状态对象轮询 | **联动 lifecycle**（与其 §9 RD-L-25 同源同议） | 回调注入保持编译单元无反向依赖（拓扑合规）；共享对象需引入模块内同步面。**已放行（倾向=Init 注入回调）**——与 lifecycle RD-L-25 同源同议合并为单一工单（推荐结论留档，可人工改判） |
| RD-L-06 | 屏障表执行面：RAHI 批量抽象面（按表转发，当前基线）vs fg_compile 生成完整命令单 | **联动 RAHI**（抽象面 API 形态）/ **fg_compile** / **ARB-D07** | 转发面须确认 RAHI 提供批量屏障应用 API；若 RAHI 面缺失，方案退化为 fg_compile 侧封装（授权面语义需仲裁确认）。**已放行（LEAF-BATCH2-RELEASE ⑯，2026-11-28）：按表转发基线**——RAHI 批量屏障 API 对标确认成立；authorization_lists 登记随 ARB-D07/M3 落定（推荐结论留档，可人工改判） |
| RD-L-07 | DeviceLost 重试上限 N 归属：模块常量 vs RendererConfig 可配 | **联动 lifecycle**（Config 透传）/ App（上层决策面） | 影响上层 Fatal 决策的观测窗口。**已放行（倾向=模块常量基线）**——RendererConfig 可配留作演进项（lifecycle 透传面），上层观测窗口需要时再透传（推荐结论留档，可人工改判） |
