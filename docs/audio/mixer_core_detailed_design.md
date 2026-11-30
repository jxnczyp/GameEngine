# Audio 叶子详设：AU-5 混音求值核心（mixer_core）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[audio_module_detailed_design.md](../audio_module_detailed_design.md) v1.2 §4.2 求值三步/§2.5 internal 行/§6 预算行 1/§8 确定性混音 · 拆分：[split_L1.md](split_L1.md) §3 AU-5 行
> 决议归档：[MODULE-BATCH-ARB11-19](../arbitration_records/MODULE-BATCH-ARB11-19.md)（AU-ARB-1=路线①、AU-ARB-4=方案 C）
> 宪法锚点：MEM-R05（恒零堆分配）· §6 混音实时红线（underrun=0 前提）· API-R01
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈260 行（**≤500 达标，零豁免**）
> 依赖边核对：AU-5→AU-1/AU-3（split_L1 层内边集，仅 VoiceMixState 槽位布局类型）——模块级 **零 Core 运行时符号依赖**（纯函数面）；global_deps v1.4 一致，**零缺边零冲突**。
> 决议内化（工单包⑬）：AU-ARB-1=路线①（本叶纯函数**仅可由 [Audio] 混音线程调用**——调用约束登记于每个求值面签名；无线程无队列概念，线程亲和性为零线程符号设计 + 调用方单线程约束闭合）；AU-ARB-4=方案 C（**实时硬约束：恒零堆分配零阻塞锁，违者按 underrun 红线追责**；临时仅栈/预分配缓冲，归 Tag=Audio 账本口径）；AU-ARB-6 维持 A 档默认表述（v1 值语义最小空间化，B 档 DSP 链封口，不预设结论）。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

**纯函数求值面**：逐 voice 的 PCM 只读读取、速率重采样、音量/淡入淡出增益、空间化衰减求值（声像 + 距离衰减，AU-ARB-6 默认 A 档）、立体声求和累加、主音量 + 输出限幅。输入输出皆值语义，**确定性可 golden 对账**（同命令序列 + 同 clip 集 → 输出样本逐位一致）。

### 1.2 做什么 / 不做什么

- **做**：
  - 重采样（0.25~4.0 速率；插值阶数 = AU5-R1 候选；SIMD 组织归 internal）；
  - fade 权重推进（单调 + 终态收敛——fade 期满值精确收敛，无浮点残留漂移）；
  - 空间化求值（Linear/InverseSquare 两衰减模型，SpatialParams 值入值出；minDist 内增益=1、maxDist 外增益=0 边界口径；输出 = 立体声声像 + 距离增益）；
  - 多 voice 求和 + 限幅（**voice 槽序固定顺序累加**——确定性混音的实现前提；限幅 = AU5-R3 候选）；
  - loop 取模边界（末样本循环无缝）；单样本 clip/空 clip（零 PCM，静音 voice 合法）边界；
  - 确定性混音保证（同输入 → 逐位一致输出，§8 确定性项实现落位）。
- **不做**：线程与设备回调（AU-6）；队列读写（AU-3 私有面，视图由 AU-6 传入）；Pinned/PCM 窗口契约执行（AU-4 保证 + AU-6 时序编排）；Zone 打点（MixComputeMs 调用点在 AU-6 周期包裹——本叶纯函数不可观测污染）；underrun 计数（载体 AU-3、触发 AU-6）；HRTF/混响/压缩器/滤波链实现（AU-ARB-6 B 档封口——职责扩权确认项，禁止自行实现，不预设结论）；设备原语符号（AU-6）。

### 1.3 允许依赖

- 层内：AU-1（SpatialParams/AttenuationModel/Stats 字段类型）、AU-3（VoiceMixState 混音态槽位**布局类型**——仅类型/布局引用，不触队列原语）；
- 模块级：**零**（无 Core 运行时符号、无 Asset、无 Profiler——纯求值面，§1.4 白名单内零模块级依赖）。

### 1.4 禁止依赖 / 禁止调用清单

- **Core 线程与队列运行时符号**（本叶无并发概念；原子/锁/条件变量/线程零引用）；
- **Asset 一切符号**（PCM 只读 span 由调用方 AU-6 传入值语义参数，本叶零 Asset 感知）；
- **Profiler Zone / EventBus**（可观测污染禁止——MixComputeMs 打点归 AU-6 周期包裹）；
- **任何堆分配与阻塞锁**（**实时硬约束：恒零堆分配零阻塞锁，违者按 underrun 红线追责**；临时仅栈缓冲与 AU-3 预分配混音缓冲）；
- HRTF/混响/压缩器/滤波 DSP 链实现（AU-ARB-6 封口）；设备原语符号（AU-6）；
- Scene/Renderer/ECS/Math/Physics/Animation/UI/Network/Navigation/Streaming/Localization/Editor 一切符号（无边即禁全集 + DEP-R11；空间化衰减求值为本叶自足算式，零 Math 库引用）；
- 任何全局可变状态（确定性前提：同输入同输出，无隐藏状态）。

---

## 2. 对外公开 API 契约

> 本叶为模块内纯函数面（**仅 AU-6 调用**），不对外（跨模块）暴露。契约头归属：`mixer_core.h`（本叶维护）。
> 线程标注总口径：本叶全部求值面签名**调用约束 = 仅 [Audio]**（AU-ARB-1 路线①落定：混音执行归专用混音线程；函数本身为纯函数无内部线程亲和，约束由调用方 AU-6 单线程执行闭合——每个签名标注 THR-R01 口径）。跨线程调用未标注接口需走消息队列（THR-R01——本叶全部走 [Audio] 内调用，无跨线程面）。
> 签名记法：伪签名（意图级，零实现代码）。

```
// ── 单 voice 求值（AU-6 混音周期逐 voice 调用）──
fn ResampleVoice(src: ReadOnlySpan<f32>, rate: f32, loop: bool,
                 out: Span<f32>, loopWrap: LoopState*) -> u32
  // 仅 [Audio]；速率重采样 0.25~4.0（rate 已由 AU-2 钳位）；loop 末样本无缝取模
  //  （loopWrap：跨周期相位状态，预分配载体归 VoiceMixState，禁堆分配）；
  //  返回产出样本数；单样本 clip/空 clip 静音边界

fn AdvanceFade(v: VoiceMixState) -> f32
  // 仅 [Audio]；fade 权重推进（fadeIn/fadeOut 单调推进，期满值精确收敛 0/1——
  //  终态收敛口径禁浮点残留）；返回本周期权重

fn EvalSpatial(sp: SpatialParams, atten: AttenuationModel,
               out: StereoGains*) -> void
  // 仅 [Audio]；距离衰减求值（Linear/InverseSquare；minDist 内=1、maxDist 外=0）+
  //  立体声声像求值 → StereoGains{L,R}（值语义输出，零全局状态）

fn MixVoice(dst: Span<f32>, pcm: ReadOnlySpan<f32>, gains: StereoGains,
            volume: f32, fade: f32) -> void
  // 仅 [Audio]；逐样本增益累加写入 dst（求和累加 = AU5-R2 口径：voice 槽序固定顺序，
  //  SIMD 纵向 within-voice、横向按槽序——确定性前提）；振幅守恒（golden 对账）

fn ApplyMasterAndLimiter(mixBuffer: Span<f32>, masterVolume: f32) -> void
  // 仅 [Audio]；主音量 + 输出限幅（策略 = AU5-R3 候选，A 档硬钳位 [-1,1]）；
  //  本函数为混音周期最后一步（输出写设备缓冲由 AU-6 承接）

// ── 周期求值编排面（AU-6 逐周期调用组合；本叶提供组合原语，不触设备/队列）──
fn MixOneVoicePeriod(slot: VoiceMixState, pcm: ReadOnlySpan<f32>,
                     cmdSnapshot: CommandSnapshot, dst: Span<f32>) -> void
  // 仅 [Audio]；单 voice 单周期组合（重采样→fade→空间化→增益求和）——
  //  AU-6 逐槽调用；CommandSnapshot 为 AU-6 消费命令后的值语义快照（POD）

fn MixPeriodFinalize(mixBuffer: Span<f32>, masterVolume: f32) -> void
  // 仅 [Audio]；= ApplyMasterAndLimiter 别名编排位（周期收尾单点）
```

- **线程约束（逐签名，THR-R01）**：全部签名调用约束 = **仅 [Audio]**（AU-6 混音周期内单线程顺序调用；无内部同步原语、无原子操作、无全局可变状态——线程安全性由"纯函数 + 单调用线程"结构性闭合）。
- **ABI 稳定标记**：全部求值面 = **internal**（详设 §2.5"混音求和实现/声像衰减计算/重采样实现"internal 行）；SpatialParams/AttenuationModel 类型面 = v1-evolving（AU-1 唯一定义点）；确定性混音输出契约 = v1-frozen 行为承诺（golden 对账基准面）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：本叶无自有长命数据；mixBuffer（周期混音缓冲）与 loopWrap 相位状态载体归 AU-3 VoiceMixState 预分配面（Tag=Audio）；PCM span 归 Asset（只读视图，AU-4 Pinned 窗口保证，AU-6 传入）；
- **生命周期**：全部参数/返回值为调用周期内瞬时值；无跨周期状态（除 VoiceMixState 预分配载体内的相位/位置游标——所有权归 AU-3，本叶按引用更新）；
- **指针/引用约束**：
  - span 参数仅限本周期求值窗口内使用，禁存储/逃逸（环形存储覆写语义 + Pinned 窗口契约）；
  - 零全局可变状态（确定性混音前提）；零内部指针逃逸面（输出全值语义）；
  - VoiceMixState 引用仅限 AU-6 传入的单槽，禁跨槽遍历（池遍历归 AU-6）；
- **MemTag v1.2**：**恒零堆分配**（实时硬约束——栈缓冲 + AU-3 预分配缓冲；违者按 underrun 红线追责，非普通 MEM-R05 豁免路径）；无自有记账条目（载体归 AU-3 Tag=Audio 账本）。

---

## 4. 关键时序流程

- **初始化/销毁**：无（纯函数面，无生命周期事件）；
- **混音周期内调用时序（由 AU-6 编排，本叶仅展开求值三步）**：
  1. 命令快照已由 AU-6 消费（激活/终止/参数更新落入 VoiceMixState/CommandSnapshot）；
  2. 逐活跃 voice：MixOneVoicePeriod（ResampleVoice → AdvanceFade → EvalSpatial → MixVoice，PCM 只读 span 为 AU-4 Pinned 窗口保证的 Asset 只读视图）；
  3. MixPeriodFinalize（主音量 + 限幅）→ 输出交 AU-6 写设备缓冲；
- **异步**：无；
- **确定性时序约束**：同命令序列 + 同 clip 集 → voice 槽序固定 → 求和顺序固定 → 输出逐位一致（golden 对账实现落位）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 空 clip（零 PCM） | 静音 voice 合法（重采样产出 0 样本，求和零贡献） | 不报错（边界合法态） |
| 单样本 clip | 重采样边界特判（loop 时恒返回单样本；非 loop 播完即静音） | 不崩溃 |
| loop 末样本边界 | 取模无缝衔接（loopWrap 相位状态跨周期保持） | 无缝对账 golden 用例覆盖 |
| fade 时长 0/极值 | 0 = 立即满权重/立即静音；极值按周期权重推进封顶 | 终态收敛保证 |
| speed 越界 | 不可能到达（AU-2 入队前钳位）；本叶防御性钳位（0.25~4.0）后求值 | 双层防御，非依赖 AU-2 单点 |
| 衰减参数异常（maxDist < minDist 等） | 防御性归一处理（按 minDist 口径求值）+ DEBUG 断言（构造侧 AU-2 校验兜底） | 不产生非有限值（NaN/Inf 输入防御性清洗——确定性前提） |
| NaN/Inf 输入样本（异常 PCM） | 逐样本非有限值清洗为 0（防御性，避免污染求和链） | 不崩溃；golden 对账用例覆盖 |
| 本叶任何路径堆分配/锁 | **结构性禁止**（合规扫描 + 分配探针断言） | 违者按 underrun 红线追责（非 MEM-R05 豁免路径） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 单混音周期求值合计 | ≤2ms @64 voice 立体声（含 AU-6 编排开销的分摊主体系） | 详设 §6；mixBufferMs=10ms 实时余量，underrun=0 前提 |
| mixLoadPct | ≤50% 告警线（计算占用比，统计归 AU-6/AU-3） | 告警先行指标 |
| 逐 voice 求值 | O(周期样本数 × 声道数) | 重采样为热点主项 |
| 堆分配/锁 | **恒 0**（实时硬约束） | underrun 红线追责路径 |
| 确定性 | 同输入逐位一致（golden 基准） | §8 确定性混音项 |

- **热点函数**：逐 voice 重采样读取与求和内环（SIMD 组织归 internal——AU5-R2 口径）；
- **性能风险点**：① 64 voice 满载 + 高速率重采样逼近混音预算（mixLoadPct 告警线先行）；② SIMD 组织变更（AU5-R2 横向求和方案）破坏确定性——任何实现演进须重跑 golden 基准；
- **压测指标**：64 voice 矩阵（8/16/32/64）负载曲线；**确定性混音：同命令序列 + 同 clip 集 → 混音输出样本逐位一致**（golden 对账进回归基准）；64 voice 满载 30 分钟长跑零 underrun 联测（与 AU-6/AU-3 联动）。

---

## 7. 序列化/持久化规则

- 本叶**无自有持久化产物**（混音为瞬态求值；详设 §7 口径）；Core §7 schemaId 零新增；
- golden 对账基准样本文件为测试资产（非运行时持久化承诺）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 重采样正确性 golden（音高/时长对账 @0.25/0.5/1.0/2.0/4.0）；fade 单调推进与终态收敛（fadeIn/fadeOut 权重曲线对账）；空间化求值对账（Linear/InverseSquare 两模型 golden，min/maxDist 边界）；多 voice 求和振幅守恒 golden；主音量全局缩放；MixOneVoicePeriod 组合链对账 |
| 边界 | loop 末样本无缝（取模边界 golden）；单样本 clip；空 clip 静音 voice；speed/volume 极值（0.25/4.0/0/1）；maxDist==minDist；衰减域外值（0 距离/超远距离）；fade 0 时长/极长时长 |
| 异常 | NaN/Inf PCM 输入清洗；NaN/Inf 参数防御（构造侧失效兜底）；非有限值零逃逸核对（输出恒有限）；堆分配/锁零命中断言（分配探针 + 符号扫描） |
| 并发 | 不适用（单调用线程纯函数）——以"调用约束仅 [Audio]"白盒核对替代（AU-6 周期外调用 = 装配错误，DEBUG 断言归 AU-6） |
| 确定性 | **同命令序列 + 同 clip 集 → 输出逐位一致**（golden 对账进回归基准，供上层复用）；重跑对账（SIMD 组织演进后基准不变性——AU5-R2 演进约束用例） |
| 性能 | 64 voice 矩阵负载曲线（8/16/32/64）；单周期 ≤2ms 预算回归；mixLoadPct 对账 |
| 合规 | Asset/Profiler/EventBus/线程/锁/堆分配符号零引用扫描（全清单机读）；AU-ARB-6 B 档 DSP 链符号零引用（封口核对）；Math 库零引用（自足算式）；无边即禁全集零引用 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| AU5-R1 | 重采样插值阶数 | A=线性插值（音质/成本平衡，当前倾向）；B=最近邻（最廉价，音质降级）；C=cubic（质量升，2ms 预算风险 + golden 基准重建） | §6 预算、golden 基准、AU-ARB-6 深度面 | 倾向 A（64 voice @2ms 预算下成本可控；B/C 若负载曲线或音质验收驱动再演进——演进走 internal 面 + golden 重跑） |
| AU5-R2 | 求和累加顺序与精度（确定性实现前提） | A=voice 槽序固定顺序 f32 累加（SIMD 纵向 within-voice、横向按槽序，当前倾向）；B=SIMD 横向求和（更快，但累加顺序随实现，确定性受实现演进威胁） | 确定性混音 v1-frozen 行为承诺、golden 基准稳定性 | 倾向 A（确定性为 §8 契约级承诺，横向求和的逐位一致性依赖编译器/指令集稳定性，演进风险高；B 仅在确定性基准重建机制就绪后评估） |
| AU5-R3 | 输出限幅策略 | A=硬钳位 [-1,1]（零查表 + 确定性，当前倾向）；B=软限幅曲线（tanh/多项式，音质更柔，但查表/多项式引入实现演进确定性风险） | 输出音质、golden 基准 | 倾向 A（v1 确定性优先；B 若音质仲裁需求出现走 internal 演进 + golden 重跑，不预设结论） |
| AU5-R4 | fade 曲线形态 | A=线性（v1 最小面，当前）；B=equal-power（听感更自然，PlayDesc 扩展候选） | PlayDesc v1-evolving 面、AU-2 命令载荷 | 倾向 A（v1 最小面；B 涉及 PlayDesc 字段扩展 = v1-evolving 只增通道 + AU-5 曲线双实现，随 AU-ARB-6/9 深度权衡联动，不预设结论） |

> 工单移交：AU5-R1~R4 由 engine-architecture-guardian 收集为叶子权衡工单（全部 internal 实现面；AU5-R4 涉及 v1-evolving 演进通道，倾向不构成 AU-ARB-6 预设结论）。
