# Renderer 叶子详细设计：material（材质系统）

> 文档版本：v1（2026-11-29）　评审状态：**待 guardian 评审**
> 父详设：`docs/renderer_module_detailed_design.md` v1.1 —— 映射小节：§2.4（全部）、§5（材质 Pipeline 缺失行）、§6（材质排序键热点与变体爆炸风险点）、§8（材质测试点）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：`docs/renderer/split_L1.md` —— 对应条目：REND-5（§2 第一层）；拓扑位置与特化禁令见其 §4/§5
> 模块级契约头：`renderer_common_types.h`（非叶子；仅类型消费）
> 行数预算：**≤500 行**（拆分预估业务 C++ ≈240：变体表构建/查找 ≈120 + BindMaterial ≈80 + 排序键/fallback ≈40）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **待评审** | 精细设计初版，待 guardian 校验；特别校验项：BindMaterial 签名 v1-frozen 唯一归属（跨叶不得复述/改写冻结语义——split_L1 §8 移交说明 2） |

---

## 1. 模块定位与边界

### 1.1 单一职责
BindMaterial（**签名 v1-frozen**）：按关键字集合（如 SKINNED/SHADOW/DEBUG）静态组合的管线变体表（初始化期注册，上限 256，超限编译期报错）；材质排序键比较算子（热点）；Pipeline 缺失 fallback 粉红管线（RAHI §5 联动）+ DEBUG 告警计数。

### 1.2 明确不做什么（边界裁剪）
- 不做材质资源加载/解码/上传决策（Asset 职责——本叶只消费 Ready 的 MaterialHandle/.kmat 句柄）；
- **禁止自建 GPU 资源销毁路径**（split_L1 §5 特化禁令——变体 Pipeline 生命周期归创建来源，销毁经帧尾安全队列/lifecycle 编排）;
- 不做 Pass 录制（scene_passes 只调 BindMaterial）；
- **不定义排序语义方向**（extract 唯一定义点，RD-ARB-5——本叶只提供键比较算子，序方向/稳定序归 extract）。

### 1.3 依赖上下
- **允许依赖**：模块内 common_types 仅消费；外部 RAHI（Pipeline/管线面抽象）、Asset（MaterialHandle/.kmat 句柄消费）、Core（Result/告警计数）、Profiler；
- **禁止依赖**：split_L1 §5 统一禁令全集；scene_passes/post_passes 零依赖（被消费方不反向依赖消费方——拓扑单向）。

---

## 2. 对外公开 API 契约

> 线程标注（THR-R01 继承）：BindMaterial **[Render]**（父详设 §2.4）；变体表构建 **[Game]**（lifecycle Init 期）；比较算子 [Render]。
> ABI 档位：BindMaterial 签名 **v1-frozen**（父详设 §2.7）；变体表/参数块结构 **v1-evolving**；排序键结构 **internal**。

```
fn BindMaterial(MaterialHandle, CmdBuffer*) -> Result<void>   // [Render]；签名 v1-frozen（父详设 §2.4）
  管线变体：按关键字集合静态组合；变体表初始化期注册
fn BuildVariantTable(variantSpecs) -> Result<void>            // internal；[Game]（lifecycle Init 调用）；
                                                              //  变体数 >256 → 编译期报错（v1-evolving 上限）
fn CompareSortKey(a, b) -> Ordering                           // internal；[Render]；材质/管线分组键比较
                                                              //  （键结构 internal——语义序归 extract，RD-ARB-5 面）
失败路径（v1-frozen 语义，父详设 §2.4）：Pipeline 缺失 → fallback 粉红管线（RAHI §5 联动）+ DEBUG 告警计数
```

**错误码归因**：无自有 0x0006 错误码；失败经 Result 通道（粉红 fallback 为成功路径内的降级绑定，非错误返回）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **变体表**：关键字集合哈希 → Pipeline 变体记录；初始化期一次性构建（稳态只读）；上限 256（超限编译期报错——变体组合爆炸风险防线，父详设 §6）；
- Pipeline 物理实体：经 RAHI 抽象面创建；**本叶零销毁路径**（生命周期归创建编排方——lifecycle/Asset 归属面）；
- **禁止持有**：MaterialHandle 内部裸指针（只消费句柄代际）；跨帧缓存 CmdBuffer；ECS 指针；
- 排序键结构：internal（关键字哈希 + 距离面由 extract 侧组装——键值组装与比较算子分离）。

---

## 4. 关键时序流程

- **初始化**：lifecycle Init → BuildVariantTable（shader 字节码经 Asset Ready 后绑定——父详设 §4.1）→ 表只读就绪；
- **每帧**：scene_passes 各 Pass execute 内调 BindMaterial → 关键字集合解析 → 变体表查找 → Pipeline 绑定至 CmdBuffer（RAHI 抽象面）；
- **异步**：无自有异步面；
- **销毁**：变体表随 Shutdown 由 lifecycle 编排清理（本叶提供清空入口，物理销毁经帧尾安全队列/MEM-R06 口径）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Pipeline 缺失/编译失败 | **fallback 粉红管线 + DEBUG 告警计数** | 场景仍可渲染（开发期可见性诊断） |
| MaterialHandle 代际失效 | Result 失败 + 计数（调用方跳过该实例） | 不崩溃（代际结构性保证） |
| 变体数 >256 | **编译期报错**（BuildVariantTable/静态断言面） | 不允许运行时静默截断 |
| 关键字集合未命中变体 | 邻近基变体 fallback + DEBUG 计数（v1-evolving 表内策略） | 不崩溃 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算/指标 | 依据 |
|---|---|---|
| BindMaterial | ≤5µs 目标（最近变体缓存命中路径 ≤1µs） | 热点预算（拆分内化值，登记打点面） |
| 变体表查找 | O(1) 哈希 | — |
| 复杂度 | 比较算子 O(1) | — |
| 热点 | **材质排序键比较**（父详设 §6 命名热点）、变体哈希查找 | — |
| 压测 | 变体组合穷举（256 上限）通过；500 物体 PBR 帧内绑定开销对账 | 父详设 §6/§8 |

**性能风险注记（继承父详设）**：材质变体组合爆炸——变体表上限 256，超限编译期报错；MoltenVK descriptor 开销（R-ARB-3 联动，面外风险登记）。**Profiler 打点注记（S-6-ARB-2 同口径收口，2026-11-28）**：绑定耗时打点经模块级 →Profiler 显式边（DAG 已登记合法边）就近打点，stats 叶仅聚合自身——低侵入一致性建议，不强制单方落定（guardian 意见 2）。

---

## 7. 序列化/持久化规则

无自有持久化（注明项）：材质数据持久化为 Asset 段 .kmat（Asset 域）；变体表为运行期派生结构。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 关键字组合 → 变体映射全链；BindMaterial 绑定至 CmdBuffer（RAHI Null 后端）；比较算子序一致性（同键相等） |
| 边界 | 256 变体满表；第 257 变体编译期报错；空关键字集合；同 MaterialHandle 重复绑定 |
| 异常 | Pipeline 缺失 → 粉红 fallback + 计数；句柄代际失效 Result；未命中关键字 fallback 计数 |
| 并发 | Init 后变体表只读性（写路径扫描为零）；BindMaterial [Render] 单线程断言；缓存命中路径无竞态 |

---

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

| # | 决策点 | 跨叶联动 | 说明 |
|---|---|---|---|
| RD-L-16 | 变体上限演进：256 固定（当前基线，编译期报错）vs RendererConfig 可配 | **联动 lifecycle**（Config 面）/ scene_passes | 可配化削弱"编译期报错"防线——需权衡；M3 内维持固定。**已放行（倾向=256 固定，编译期报错防线）**——可配化 M3 后按需评估（推荐结论留档，可人工改判） |
| RD-L-17 | 排序键结构归属复核：本叶 internal（当前基线）vs 上移 common_types（若 extract 需独立组装键值面） | **联动 extract**（RD-ARB-5 语义面）/ common_types 契约头 | 键值组装（extract）与比较算子（本叶）分离的边界确认。**已放行（倾向=本叶 internal）**——上移 common_types 仅在 extract 需独立键值组装面时复议（推荐结论留档，可人工改判） |
