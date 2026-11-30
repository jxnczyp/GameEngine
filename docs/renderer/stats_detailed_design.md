# Renderer 叶子详细设计：stats（观测/显存记账）

> 文档版本：v1.1（2026-11-29 初版 v1；2026-11-28 工单包 ⑧ 决议回填 + RD-L 编号重编号沿用）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/renderer_module_detailed_design.md` v1.1 —— 映射小节：§2.6（全部·观测与错误码）、§3.3（全部·渲染目标显存）、§4.2（回写段）、§8（性能测试点数据源侧）
> 拆分文档：`docs/renderer/split_L1.md` —— 对应条目：REND-8（§2 第一层）；拓扑位置与特化禁令见其 §4/§5
> 模块级契约头：`renderer_common_types.h`（非叶子；**RenderStats 类型唯一定义点**，本叶为聚合/查询/记账逻辑方）
> 行数预算：**≤500 行**（拆分预估业务 C++ ≈130：统计聚合/查询 ≈60 + 显存记账 ≈40 + 事件/错误码 ≈30）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **待评审** | 精细设计初版，待 guardian 校验；特别校验项：**Profiler 打点供给面定位（guardian 意见 2 收口承载点——建议面非强制面）**、预警阈值禁硬编码（06 §3） |
| R2 | **决议回填（工单包 ⑧ + 批处理）** | 工单包 ⑧ 落地（2026-11-28）：显存记账口径变更——renderTargetBytes 按池化持有量记账（RenderTargetPool 池内存量），不再按逐帧分配量累计（宪法 GPU-R06 v1.4 连带变更）；**RD-L 编号沿用**：本叶 §9 编号按跨叶冲突重编号批处理沿用 RD-L-23/24（原 RD-L-13/14，与 extract RD-L-13/culling RD-L-14 解冲突） |

---

## 1. 模块定位与边界

### 1.1 单一职责
RenderStats 聚合与 QueryRenderStats（**[Any]**，PERF-R01/R03 红线数据源）；StatsBudgetBreach 事件发布（Core 事件总线；drawCalls 超预警线——阈值来自 RendererConfig.drawCallWarnRatio，**不硬编码 PERF 副本**）；渲染目标显存本地记账 renderTargetBytes（MEM-R07 Renderer 份额，**不入 Asset 账本**；**v1.4 记账口径变更（工单包 ⑧）：按池化持有量记账（RenderTargetPool 池内存量），而非逐帧分配量**）；错误码 0x0006 段子表（唯一定义点）；**Profiler 打点供给面**（各叶打点登记消费入口——guardian 意见 2 收口承载点）。

### 1.2 明确不做什么（边界裁剪）
- 不做性能决策/动态调优（观测面——超线走 PERF-R01 升级流程，上层处置）；
- **禁止硬编码 DrawCall 预警阈值**（从 RendererConfig.drawCallWarnRatio 读取，split_L1 §5 特化禁令）；
- 不做 GPU 显存全局账本（MEM-R07 总账归 Asset；本叶仅 Renderer 份额本地记账 + 与 RAHI GpuStats memoryClass 分列对账）；
- 不做渲染目标 Destroy（记账面只收 delta，销毁编排归 lifecycle；**v1.4：池化目标物理 Destroy 编排亦归 lifecycle——清池释放产生持有量负 delta 投递**）。

### 1.3 依赖上下
- **允许依赖**：模块内 common_types（RenderStats 类型消费）；外部 Core（事件总线/Result）、Profiler（只读消费侧对接）；
- **禁止依赖**：split_L1 §5 统一禁令全集；RAHI 句柄面零依赖（记账为数值面，delta 由调用方投递）。

---

## 2. 对外公开 API 契约

> 线程标注（THR-R01 继承）：QueryRenderStats **[Any]**；投递/记账入口 [Render]（fg_execute/passes/lifecycle 调用）；事件发布 [Render]。
> ABI 档位：QueryRenderStats 签名 **v1-frozen**（父详设 §2.7）；RenderStats 字段集 **v1-evolving**；打点供给面 **internal（建议面）**。

```
fn QueryRenderStats() -> RenderStats                    // [Any]；签名 v1-frozen；PERF-R01/R03 数据源
  type RenderStats { u32 drawCalls; u32 instances; u64 triangles;
                     f64 extractMs, compileMs, recordMs, submitMs;
                     u32 visibleCount, culledCount; u64 renderTargetBytes }   // 类型定义点=common_types
—— 内部投递面（各叶打点登记消费，guardian 意见 2 收口建议承载点）——
fn ReportFrameStats(FrameTimingReport) -> void          // [Render]；fg_compile/fg_execute/extract/
                                                        //  passes/debugdraw 打点投递（低侵入一致性建议面）
fn AccumulateRenderTargetBytes(delta: i64) -> void      // [Render]；lifecycle 池化持有量增减
                                                        //（租借入池/池项新建/清池释放）时调用
                                                        //——v1.4 口径：renderTargetBytes=池化持有量（RenderTargetPool
                                                        //  池内存量），非逐帧分配量（工单包 ⑧）
事件发布（经 Core 总线）：StatsBudgetBreach{ratio}       // drawCalls > warnRatio×预算 → 预警（80% 线派生）
错误码 0x0006 段子表（唯一定义点，复用 Core 通用段不经此表）：
  0x0006_0001 InvalidPassGraph    // fg_declare/fg_compile 复用
  0x0006_0002 CompileFailed       // fg_compile 复用
```

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **RenderStats 快照双缓冲**：[Any] 读一致性（写端 [Render] 投递聚合，读端无锁快照翻转）；
- renderTargetBytes 记账：原子累加器（**v1.4：记账对象=RenderTargetPool 池化持有量；swapchain/Device 重建期池化目标不销毁 → 重建不再产生大额负 delta；仅清池释放/池项淘汰产生负 delta**）；与 RAHI GpuStats memoryClass 分列对账（父详设 §3.3）；
- **禁止持有**：RAHI 句柄（数值面）；ECS 指针；跨帧投递数据缓存（FrameTimingReport 值语义）；
- 生命周期：聚合状态跨帧常驻；快照随帧交替。

---

## 4. 关键时序流程

- **初始化**：无自有 Init 面的一部分——warnRatio 配置由 lifecycle Init 透传（Config 派生，非硬编码）；
- **每帧**：各叶 ReportFrameStats 投递（extractMs/compileMs/recordMs/submitMs/drawCalls/…）→ 聚合 → 快照翻转 → 阈值判断（drawCalls > warnRatio×PERF-R01 预算派生线）→ StatsBudgetBreach 发布（Game 在同步点消费，父详设 §4.2 回写段）；
- **重建/销毁**：lifecycle 调 AccumulateRenderTargetBytes（±delta；**v1.4：投递内容=池化持有量增减——租借入池/池项新建为正，清池释放/池项淘汰为负；swapchain 重建期池化目标存续，无逐帧分配量 delta**）；
- **关停**：聚合状态清零；事件解订阅由 lifecycle 编排（关停期池化目标释放段序见 lifecycle §4 v1.4 重排）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 计数溢出（u32 drawCalls 等） | 饱和钳制 + DEBUG 告警 | 不回绕（防误报） |
| 连续超限（每帧 Breach） | 事件节流（同超限态不重发——防总线风暴） | 恢复正常后重新武装 |
| 记账负 delta 越界（释放多于持有） | 钳制至 0 + DEBUG 告警 | 配置错误信号（对账面暴露） |
| 投递方缺失（叶未打点） | 字段缺省（0/NaN 标记）——建议面不强制 | 面板显示缺省；不崩溃 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算/指标 | 依据 |
|---|---|---|
| 聚合/查询 | 聚合 ≤0.01ms/帧；QueryRenderStats O(1) 快照读 | 观测面零侵入目标 |
| 复杂度 | 全部 O(1)/O(叶数) | — |
| 压测 | RenderStats 与真实 GPU 对账（父详设 §8）；renderTargetBytes vs RAHI GpuStats memoryClass 分列对账（**v1.4：对账口径=池化持有量，重建期账面恒定断言**）；BudgetBreach 事件节流长跑 | 父详设 §6/§8 + 工单包 ⑧ |

**Profiler 打点供给面定性（guardian 意见 2 收口建议）**：本叶提供 ReportFrameStats 登记入口，各叶打点经此汇聚——**建议性注记，不强制单方落定**；正式化为契约面与否归 §9 RD-L-23。

---

## 7. 序列化/持久化规则

无自有持久化（注明项）：统计为纯会话级；面板历史曲线归 Editor 消费侧。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 全字段投递→聚合→查询等价；阈值派生（改 drawCallWarnRatio 生效，无硬编码副本——06 §3 合规）；Breach 事件内容正确 |
| 边界 | 0 投递（缺省字段）；warnRatio=1.0（不预警）/0.01（恒预警）；记账 delta 正负往返；**池化持有量记账往返（租借→释放归零，v1.4）** |
| 异常 | 溢出饱和；连续超限事件节流；负 delta 越界钳制告警 |
| 并发 | [Any] 读 vs [Render] 写快照一致性（无撕裂断言）；多叶并发投递聚合正确；原子记账累加竞态 |

---

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **编号沿用注记（2026-11-28 批处理：RD-L 编号跨叶冲突重编号）**：本叶原 RD-L-13/14 重编号沿用为 **RD-L-23/24**（与 extract RD-L-13、culling RD-L-14 解冲突；fg_declare §6 交叉引用已按 RD-L-23 口径）。工单包 ⑧ 的显存记账口径变更（renderTargetBytes 按池化持有量）为宪法 v1.4 连带变更直接回填 §1/§2/§3/§4，非本表议题。

| # | 决策点 | 跨叶联动 | 说明 |
|---|---|---|---|
| RD-L-23 | Profiler 打点面正式化：建议面（当前基线，guardian 意见 2——低侵入一致性建议注记）vs 冻结契约面（ReportFrameStats 入 ABI） | **跨全 12 叶联动**（全部叶子打点登记消费本面）| 正式化=各叶打点成为合规义务（新增叶子强制登记）；建议 M5 后观测打点覆盖率再定 |
| RD-L-24 | RenderStats 字段演进触发器：v1-evolving 字段集的新增审批口（PERF 红线数据源变更需 PERF-R01/R03 同步） | **联动 common_types 契约头** / PERF 红线文档 | 数据源字段与红线指标耦合，演进需双向同步 |
