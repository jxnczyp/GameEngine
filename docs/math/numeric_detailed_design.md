# Math 叶子详细设计：numeric（数值标量工具 + 零依赖计数设施）

> 文档版本：v1.0（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父模块详设：docs/math_module_detailed_design.md（v1.1，评审通过，M-ARB-1~5 全部决议）
> 拆分文档：docs/math/split_L1.md（v2，guardian 复审通过）——对应小节：§2 L1-3、§4 依赖子图、§5 统一禁令、§6 汇总表 #1、§7 移交说明
> 行数预算：业务 C++ ≈70（纯工具口径）/ ≈110（含计数设施口径）——split_L1 §6 表 #1
> 冻结面归属（split_L1 §7 提示）：**Damp 公式、AlmostEqual 混合容差语义在本叶子唯一定义**；确定性编译约束（禁 fast-math / 禁 FMA contraction）在本叶子落地（另覆盖 rand 叶子，父详设 §4.2）
> 叶子内依赖（split_L1 §4 DAG）：**零模块内依赖（全模块 DAG 最底层）**

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版提交 engine-architecture-guardian：重点核查零依赖声明（含 Core，M-ARB-5）、计数设施私有头不进公共 API 面、确定性编译约束表述完整 |

## 1. 模块定位与边界

### 1.1 做什么
- 标量数值工具唯一定义点：常量（EPS/DEG2RAD/RAD2DEG）、Lerp/SmoothStep/Damp/Saturate/Sign/Snap/AlmostEqual（父详设 §2.5）；
- M-ARB-5 方案 A 落点：模块内零依赖异常计数设施 `MathInvalidOpCounter`，以**模块内私有头**（math_detail/ 目录，不进公共 API 面）形式归宿本叶子（父详设 §5、split_L1 §1 第 5 条）；
- 为全部上游叶子（vec/quat/mat/geometry/frustum/rand）提供 EPS 容差与计数设施的最底座。

### 1.2 不做什么
- 不做向量/矩阵/四元数代数（vec/quat/mat 叶子职责）；
- 不做确定性随机（rand 叶子职责）；
- 不做几何类型与求交（geometry/frustum 叶子职责）；
- **零 Core 依赖**：DEBUG 断言用标准 `<cassert>`，计数器为模块内 POD 设施；禁止引入 Math→Core 受控边（M-ARB-5 方案 B 永久否决，split_L1 §5 统一禁令）；
- 不提供 f64 标量模板（M-ARB-1 放行：f64 仅时间/平滑累积，归 Core/Time，几何数值不进本叶子）。

### 1.3 依赖声明
- 模块内：**无**（DAG 最底层，禁止 include 任何同模块叶子）；
- 外部：仅标准库 `<cmath>`/`<cstdint>`/`<atomic>`/`<cassert>`；
- 禁止：任何引擎模块头（含 Core）、平台 OS 条件编译宏（DEP-R03）、堆分配、指针/引用成员、Result/哨兵值失败表达；全局可变状态唯一例外见 §3（计数设施，M-ARB-5 决议范围内）。

## 2. 对外公开 API 契约

> 线程约束：全部接口 [Any]（纯函数、无状态；计数设施为 thread_local POD 计数 + 查询期 atomic 聚合，见 §3）。
> ABI 档位：Damp 公式、AlmostEqual 混合容差语义 **v1-frozen**（回放兼容前提，父详设 §2.5/§2.6）；函数集 v1-evolving（只增不改签名，新增默认 [Any]）。

### 2.1 常量（头文件视角）

```
constexpr f32 EPS     = 1e-6f;
constexpr f32 DEG2RAD = π/180；
constexpr f32 RAD2DEG = 180/π；
```

### 2.2 标量函数集（签名级，全部按值传递/返回）

| 签名 | 参数 | 返回 | 约定 |
|---|---|---|---|
| `fn Lerp(a: f32, b: f32, t: f32) -> f32` | t 无钳制 | 线性插值 | t 越界=线性外推合法（文档化） |
| `fn SmoothStep(edge0: f32, edge1: f32, x: f32) -> f32` | — | Hermite 平滑 | 前置条件 edge0<edge1，DEBUG 断言 |
| `fn Damp(current: f32, target: f32, rate: f32, dt: f32) -> f32` | dt≥0 | 帧率无关阻尼值 | **公式 v1-frozen（回放依赖，唯一定义点）** |
| `fn Saturate(x: f32) -> f32` | — | clamp [0,1] | NaN 行为见 §5 |
| `fn Sign(x: f32) -> f32` | — | -1/0/+1 | x==0 → 0 |
| `fn Snap(value: f32, step: f32) -> f32` | step>0 | 步进对齐值 | DEBUG 断言 step>0 |
| `fn AlmostEqual(a: f32, b: f32, absTol: f32 = EPS) -> bool` | — | 容差相等判定 | **混合容差 v1-frozen**：\|a-b\|≤absTol 或相对容差 ≤ 4*EPS*max(\|a\|,\|b\|) |

### 2.3 计数设施（设施头模块内私有 math_detail/；公共面唯一查询门面）

设施头保持**模块内私有**（math_detail/，不进公共 API 面），被 vec（Normalize 零向量）/mat（奇异求逆）叶子的 DEBUG 路径调用；消费方（打点/面板层）**只经公共查询门面消费**（父详设 §5），不得直接 include 设施头：

```
enum InvalidOpKind { NormalizeZero, SingularInverse }   // 私有设施面（math_detail/）
fn MathInvalidOpInc(kind: InvalidOpKind) -> void        // 私有设施：thread_local POD 计数 +1；DEBUG 构建生效
fn MathInvalidOpQuery() -> u64                          // 公共查询门面（签名级，唯一公共入口）：
                                                        //   内部调聚合实现——查询时 atomic 聚合全线程计数；仅诊断用途
```

原 `MathInvalidOpQueryAggregated` 私有声明处置：**退化为查询门面的内部实现**（不单独对外暴露，保持单一公共查询入口——模块内私有面与公共面边界一致，无第二公共符号）。

### 2.4 错误码与线程/ABI 总表

- 错误码：**零 Result、零哨兵值**（0x0002_xxxx Math 段维持预留，父详设 §2.3）；
- 线程标注 v1-frozen（声明）：全部 [Any]；ABI：语义冻结项变更走 ARB-D06。

## 3. 数据模型

- 全部函数为标量值传递/返回：无自有类型定义、无所有权概念、无生命周期对象；
- **全局可变状态唯一例外**：计数器为 `thread_local` POD 计数块 + 查询期 atomic 聚合（M-ARB-5 方案 A 决议范围；仅影响诊断正确性，不影响数值结果与确定性，父详设 §5）；
- 禁止持有：无指针/引用成员、无堆分配、除计数设施外无任何全局/静态可变状态（静态扫描：私有头外禁止出现可变静态对象）。

## 4. 关键时序流程

- **无初始化/更新/异步/销毁流程**（header-only 纯函数库，父详设 §4）；
- 调用时序约定：① Damp 于各系统每帧更新调用（ECS Transform 平滑、相机跟随等上层场景）；② 计数器写入发生在 vec/mat 叶子 DEBUG 失败路径（§2.3）；③ 聚合查询发生在诊断打点/面板层（上层模块经公共查询门面按帧或按需轮询，无推送）。

## 5. 异常失败路径与降级策略

| 场景 | 处理 | 契约 |
|---|---|---|
| 除零（Damp 内部归一化因子等） | IEEE 语义 inf/NaN，不拦截 | 文档化；随机/采样类自防护在 rand 叶子，本叶子不拦截 |
| NaN 输入 | NaN 透传（比较恒 false，Saturate 返回 NaN） | 不做静默修正，文档化 |
| SmoothStep edge0≥edge1 / Snap step≤0 | DEBUG 断言触发；RELEASE 未定义 | 违约属调用方 |
| 计数器 u64 溢出 | wrap（回绕） | 诊断语义，不构成正确性风险 |

降级策略：无降级路径（零分配、零状态；模块本身不可能失败）。

## 6. 性能预算、复杂度与压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 模块单帧固定开销 | **0** | 无状态无任务（继承父详设 §6 第 1 行） |
| 全部函数复杂度 | O(1) 标量 | 无热点、无 SIMD 需求 |
| 计数设施开销 | DEBUG 写入 O(1) thread_local；RELEASE 零开销 | 查询聚合仅诊断路径调用 |

**确定性编译约束（本叶子落地，v1-frozen 声明，父详设 §4.2）**：
- 本叶子全部 TU 禁用 fast-math；禁用 FMA contraction（`-ffp-contract=off`）；
- Damp/SmoothStep 的中间精度选择随公式一并 v1-frozen；
- 压测分配（继承父详设 §6 压测三项）：**golden value 跨平台全等项的 Damp/AlmostEqual/SmoothStep 部分归本叶子**（Rand 序列部分归 rand 叶子）；全等前提=上述编译约束（构建变体进入回归基准）。

## 7. 序列化/持久化规则

- 本叶子无自有类型进入 Scene/Asset schema，**不直接持久化**；
- Damp 公式 v1-frozen 是确定性回放兼容前提——公式或中间精度变更视同破坏性变更（走 ARB-D06），禁止绕过冻结流程调整。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Lerp 端点/中点 golden 值；SmoothStep 单调性与端点；Damp 收敛终态与 60/30/144fps 无关（父详设 §8 确定性行）；AlmostEqual 小数值域 abs 路径 + 大数值域相对容差路径 |
| 边界 | dt=0 → 返回 current；rate=0 → 恒不收敛；t 越界外推；Snap step 极小/极大；AlmostEqual absTol=0 |
| 异常 | NaN 透传行为；SmoothStep/Snap 前置条件 DEBUG 断言触发；计数器溢出 wrap |
| 并发 | 多线程并发 MathInvalidOpInc 后经公共查询门面聚合查询计数准确；thread_local 隔离性（线程 A 计数不影响线程 B 查询差分） |
| 合规 | 零引擎 include 扫描（**含 Core**，M-ARB-5/banned_edges）；零平台 OS 宏扫描（DEP-R03）；禁 fast-math/禁 FMA contraction 构建变体下 golden 逐位全等；**消费方零私有头 include 扫描**（打点/面板层仅经 MathInvalidOpQuery 公共门面） |

## 9. 遗留待决策点

无。（计数设施聚合方式与门面内部实现为实现细节，非决策点；Damp 公式已 v1-frozen，无开放权衡。）
