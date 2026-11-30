# Math 叶子详细设计：geometry（AABB/Sphere/Plane/Ray/RayHit 几何基元与求交）

> 文档版本：v1.0（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父模块详设：docs/math_module_detailed_design.md（v1.1，评审通过，M-ARB-1~5 全部决议）
> 拆分文档：docs/math/split_L1.md（v2，guardian 复审通过）——对应小节：§2 L1-2、§4 依赖子图、§5 统一禁令、§6 汇总表 #5、§7 移交说明
> 行数预算：业务 C++ ≈380（AABB ≈90、Sphere ≈40、Plane ≈50、Ray/RayHit ≈90、类型/断言/文档注释合计 ≈110）——split_L1 §6 表 #5
> 冻结面归属（split_L1 §7 提示）：**RayHit 值语义（hit=false 表示无交、t 无意义）、AABB/Sphere/Plane/Ray/RayHit 布局（v1-frozen）、Plane 方程约定 n·p+d=0 在本叶子唯一定义**；本叶子显式排除 Frustum 函数组（归 frustum 叶子），不复述其冻结语义
> 叶子内依赖（split_L1 §4 DAG）：vec、mat、numeric；外部仅标准库

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版提交 engine-architecture-guardian：重点核查 Frustum 函数组显式排除（依赖单向 geometry→frustum，禁止反向）、RayHit 值语义唯一归属、零 Result/零哨兵失败表达约定完整性 |

## 1. 模块定位与边界

### 1.1 做什么
- 包围体/平面/射线基元类型唯一定义点（父详设 §2.1 后五行）：AABB（24B）、Sphere（16B）、Plane（16B）、Ray（24B）、RayHit；
- 求交与包围体函数集（父详设 §2.3 非 Frustum 部分）：
  - AABB：Intersects/Contains/Merge/Transformed/Surface/Volume；
  - Sphere：Intersects(AABB|Sphere)/Transformed；
  - Plane：Dot/Raycast(Ray)->RayHit；
  - Ray：IntersectAABB/IntersectSphere/IntersectPlane -> RayHit；
- **RayHit 值语义与"零 Result/零哨兵"失败表达约定在此唯一定义**（父详设 §2.3）；
- Ray.dir 入口 DEBUG 断言纪律（父详设 §5）在此落地。

### 1.2 不做什么
- **不含 Frustum 及其 FromMat4/Intersects 函数组**（独立归 frustum 叶子，split_L1 §1 第 3 条：勿并入，否则几何组合计越界且职责混杂）；
- 不做几何求解器（三角剖分、凸包构造、网格简化——Asset/Physics 领域，父详设 §1.2）；
- 不做物理 Raycast 语义（场景查询、命中过滤归 Physics；本叶子仅提供数学基元求交，Physics 已归因自有 0x0007 段且不消费 Math.RayHit）；
- 不做射线与三角网格求交（属 Physics/Renderer 拾取管线）；
- 不做双精度几何（M-ARB-1）；
- **禁止被 geometry 的上游反向 include 之外滥用**——依赖单向 geometry→frustum（split_L1 §5 特化禁令第 2 条：frustum 消费本叶子类型，本叶子不感知 frustum）。

### 1.3 依赖声明
- 模块内：**vec**（基元成员类型与求交内部运算）、**mat**（AABB/Sphere 的 Transformed 需 Mat4）、**numeric**（EPS、AlmostEqual）——严格按 DAG，禁止 include frustum/rand；
- 外部：仅标准库 `<cmath>`/`<cassert>`；
- 禁止：任何引擎模块头（含 Core，M-ARB-5）、平台 OS 条件编译宏（DEP-R03）、堆分配、指针/引用成员、全局/静态可变状态、Result/哨兵值失败表达。

## 2. 对外公开 API 契约

> 线程约束：全部接口 **[Any]**（纯函数、无状态、无副作用），v1-frozen（声明）。
> ABI 档位：类型布局 **v1-frozen**（可 memmove/序列化，Scene 二进制格式依赖此性质）；函数集 **v1-evolving**（只增不改签名）。

### 2.1 类型布局（v1-frozen，唯一定义点）

| 类型 | 布局 | 对齐 | 语义与约束 |
|---|---|---|---|
| `AABB { Vec3 min, max }` | 24B | 4 | **min≤max 不变量（DEBUG 校验）**；空包围体用 inverted 约定（min=+inf, max=-inf）文档化 |
| `Sphere { Vec3 center; f32 radius }` | 16B | 4 | 本叶子入口 DEBUG 断言 radius≥0；负半径语义仅由 frustum 叶子按"全包含优化"消费 |
| `Plane { Vec3 normal; f32 d }` | 16B | 4 | **方程约定 n·p + d = 0（v1-frozen 唯一定义点）**；normal 单位化约定 |
| `Ray { Vec3 origin, dir }` | 24B | 4 | dir 单位化约定：**调用方负责，函数内部不做隐式归一化并文档化**（父详设 §2.1） |
| `RayHit { bool hit; f32 t }` | — | — | **纯值语义（v1-frozen 唯一定义点）**：hit=false 表示无交，t 无意义 |

布局纪律：全部 trivially copyable；static_assert 锁定 size/align（§8）；无指针/引用成员（模式检查）。

### 2.2 类型常量（v1-evolving 既有约定）

| 常量 | 值 | 说明 |
|---|---|---|
| `AABB::Empty` | inverted（min=+inf, max=-inf） | Merge 恒等元；Surface/Volume=0 |
| `Sphere::Empty` | center=任意, radius<0 | 仅供 frustum 全包含优化通道；本叶子函数入口拒绝 |

### 2.3 AABB 函数集（签名级，全部按值传递/返回）

| 签名 | 返回 | 约定 |
|---|---|---|
| `fn Intersects(AABB, AABB) -> bool` | 相交判定 | 含相切（边界接触=真，与 frustum 侧判 EPS 口径一致） |
| `fn Contains(AABB, Vec3) -> bool` | 点包含 | 边界含 |
| `fn Merge(AABB, AABB) -> AABB` | 并包围体 | 支持 inverted 空包围体参与合并（恒等元性质） |
| `fn Transformed(AABB, Mat4) -> AABB` | 变换包围体 | **角点变换法，O(8)**（父详设 §2.3）：8 角点经 MulPoint 后取逐分量 min/max；超大缩放误差约束见 §6 |
| `fn Surface(AABB) -> f32` | 表面积 | inverted 输入返回 0（文档化） |
| `fn Volume(AABB) -> f32` | 体积 | inverted 输入返回 0（文档化） |

### 2.4 Sphere 函数集

| 签名 | 约定 |
|---|---|
| `fn Intersects(Sphere, AABB) -> bool` | 球-AABB：中心到盒最近点距离 ≤ radius（含相切） |
| `fn Intersects(Sphere, Sphere) -> bool` | 球-球：中心距 ≤ radius 和 |
| `fn Transformed(Sphere, Mat4) -> Sphere` | 中心经 MulPoint 变换 + 半径取 Mat3 部分列模长上界（保守扩展，文档化） |

### 2.5 Plane 函数集

| 签名 | 约定 |
|---|---|
| `fn Dot(Plane, Vec3) -> f32` | 有符号距离 n·p + d（正=法线正侧） |
| `fn Raycast(Plane, Ray) -> RayHit` | Ray 求交；平行/背向/面上情形见 §5 |

### 2.6 Ray 函数集

| 签名 | 约定 |
|---|---|
| `fn IntersectAABB(Ray, AABB) -> RayHit` | slab 法；t 为参数化距离（沿单位 dir 的长度）；tmin/tmax 区间裁剪口径文档化 |
| `fn IntersectSphere(Ray, Sphere) -> RayHit` | 二次方程法；取近根（t≥0 优先，双正根取小） |
| `fn IntersectPlane(Ray, Plane) -> RayHit` | 与 §2.5 Raycast 同语义（便捷别名，两签名指向同一实现语义） |

### 2.7 RayHit 值语义与失败表达约定（v1-frozen，唯一定义点）

- `RayHit { bool hit; f32 t }`：hit=false 表示无交，**t 无意义**（不写 NaN/负哨兵）；
- **Math 模块内部零 Result/零哨兵值**——Result 化由持有依赖边的上层模块完成（父详设 §2.3）；
- **"t<0"不是失败信号**，仅为参数化距离语义（交点在射线反向延伸）；上层自行按 t≥0 过滤；
- 上层消费示例（非本叶子职责）：Renderer 拾取、Physics 射线查询封装层各自包装；
- 0x0002_xxxx Math 段维持预留（父详设 §2.3 注记）。

### 2.8 显式排除声明（Frustum 函数组）

- 本叶子**不提供** `Frustum` 类型、`Frustum::FromMat4`、`Frustum::Intersects(AABB|Sphere|点)`——全部归 frustum 叶子（split_L1 §2 L1-5）；
- 本叶子不 include frustum；frustum 叶子消费本叶子的 AABB/Sphere 类型与 Plane::Dot 侧判语义（依赖单向 geometry→frustum）；
- Sphere 负半径：本叶子入口拒绝（§5），frustum 叶子合法消费——口径差异在两叶各自显式声明，不视为冲突。

### 2.9 错误码与线程/ABI 总表

- 错误码：**零 Result、零哨兵值**（0x0002_xxxx Math 段维持预留；Physics 已归因自有 0x0007 段且不消费 Math.RayHit，父详设 §2.3）；
- 线程标注：全部 [Any]，v1-frozen（声明）；
- ABI：布局/RayHit 值语义/Plane 方程约定 v1-frozen；变更走 ARB-D06。

## 3. 数据模型

- 全部类型 trivially copyable、无虚函数、无堆操作；布局见 §2.1；
- **所有权**：全部值语义，无所有权概念——参数与返回按值；
- 禁止持有：本叶子不存在任何指针/引用成员（静态校验模式检查）；无全局/静态可变状态；
- AABB/Sphere 等 POD 聚合可安全进入 ECS 组件与渲染提取快照（DoubleBufferArena memmove，父详设 §3）；
- RayHit 为返回值临时对象，无持久化形态；
- 生命周期：无（类型即值；AABB/Sphere 由组件侧随 Transform 刷新，刷新协议归组件层）。

## 4. 关键时序流程

- **无初始化/更新/异步/销毁流程**（header-only 纯函数库）；
- 调用时序约定（定义上游依赖点）：
  1. **渲染剔除前置**：渲染提取期，组件侧由 Transform 矩阵（mat 叶子产物）经 Transformed(AABB/Sphere) 刷新世界包围体，随后 frustum 叶子做视锥剔除（Worker 并行，[Any] 合法）——本叶子只提供包围体刷新与求交基元，剔除流程不归本叶子；
  2. **拾取/查询链（示意）**：屏幕射线构造（调用方）→ IntersectAABB/IntersectSphere 粗筛 → 上层（Renderer/Physics 封装）精筛与语义包装（Result 化在上层完成）；
  3. **物理宽相辅助**：Physics 封装层可用 AABB::Intersects/Sphere 求交做宽相预筛（Jolt 边界类型转换归 Physics 封装层，父详设 §1.3）；
  4. **Ray.dir 约定链**：调用方保证单位 dir（构造侧文档化）→ 本叶子入口 DEBUG 断言校验 → RELEASE 信任输入（§5）；
  5. **双缓冲交换**：AABB/Sphere POD 块拷贝（无深拷贝需求）。

## 5. 异常失败路径与降级策略

| 失败场景 | 处理 | 契约 |
|---|---|---|
| Raycast/Intersect* 无交 | 返回 `RayHit{hit=false}`（纯值语义，§2.7） | 不用 NaN/负哨兵值表达失败；"t<0"不是失败信号 |
| Ray 与平面平行 | hit=false | 文档化（无唯一交点） |
| 射线起点在平面上（\|n·o+d\|<EPS） | hit=false（退化情形文档化） | 上层如需"起点即命中"语义自行包装 |
| 交点在射线反向（t<0） | 按 §2.7 语义返回 | 上层自行按 t≥0 过滤 |
| **Ray.dir 非单位/零向量输入** | 求交结果未定义；DEBUG 模式入口 `assert(isFinite && len≈1)`（性能敏感路径可开关，默认开——父详设 §5） | RELEASE 信任输入；违约属调用方 |
| AABB min>max（非 inverted 约定） | DEBUG 断言（min≤max 不变量校验） | 违约属调用方 |
| Sphere radius<0 | DEBUG 断言（负半径仅 frustum 全包含优化场景合法，本叶子入口拒绝，§2.8） | 违约属调用方 |
| Plane.normal 非单位 | Dot/Raycast 结果未定义；DEBUG 断言 len≈1 | 违约属调用方 |
| NaN 输入 | 透传/判定恒 false | 不静默修正 |

降级策略：无分配无状态，无降级路径；"无交"即内建降级信号（hit=false），上层语义包装自理。崩溃隔离：本叶子不可能崩溃（无状态无分配），风险收敛为下游数值行为。

## 6. 性能预算、复杂度与压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 模块单帧固定开销 | **0** | 继承父详设 §6 |
| AABB::Intersects/Contains/Merge | O(1) | 求交为宽相热点基础操作 |
| AABB::Transformed | **O(8) 角点，<40ns** | 父详设 §6 行 6；每实体每帧刷新（变换变更时） |
| Sphere::Transformed | O(1)（中心变换 + 列模长上界） | — |
| Ray-AABB（slab）/Ray-Sphere/Plane::Dot/Raycast | O(1) | Ray.dir 单位化前提使 t 即距离 |
| 求交函数组整体 | O(1) 标量 | 无 SIMD 特化需求（12B 基元），v1-evolving 可后续新增 |

**性能风险点**（继承父详设 §6 风险 ②）：Transformed(AABB) 角点法在**超大缩放下的误差**——要求组件约束缩放范围（文档化）；约束文本归本叶子（Transformed 定义点），实施归组件层文档。
**压测分配**（继承父详设 §6 压测三项）：本叶子无独立压测项；作为 frustum 叶子 10^7 次 Frustum-AABB 压测的被调方（AABB 判定基元）参与回归基准（归账 frustum 叶子）；AABB::Transformed <40ns 锚点进入基准集。

## 7. 序列化/持久化规则

- AABB/Sphere/Plane 作为 Scene/Asset schema 字段类型出现（碰撞盒、包围体缓存、平面刷子等）；Ray/RayHit **不持久化**（会话期临时值）；
- 布局 v1-frozen = 块拷贝序列化前提（MEM-R08，仅发生在序列化器内部）；字段永不增删改（AABB 加字段即破坏 v1-frozen → ARB-D06 + Scene schema 大版本升级 + 迁移器）；
- Plane 方程约定（n·p+d=0）冻结 = 存档语义稳定前提；
- 禁止绕过 Scene/Asset 序列化器独立落盘。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 布局 | static_assert：AABB=24B/4、Sphere=16B/4、Plane=16B/4、Ray=24B/4；trivially-copyable；无指针/引用成员扫描 |
| 正常 | AABB 相交/包含/Merge 已知值 golden；Transformed 与逐角点变换参考实现一致（1e-6 容差）；Surface/Volume golden；Plane::Dot 有符号距离 golden；Ray-AABB slab 法 vs 暴力参考实现一致；Ray-Sphere 双根情形取根规则 golden |
| 边界 | 相切/边界接触判定；inverted 空包围体 Merge 恒等元/Surface=0/Volume=0；射线起点在包围体内（t=0 命中）；Ray 与平面平行；**起点在面上（\|n·o+d\|<EPS）**；t<0 反向交语义；双正根取小规则；Sphere::Transformed 非均匀缩放保守扩展上界；IntersectPlane 与 Plane::Raycast 结果一致性 |
| 异常 | RayHit 失败路径全覆盖（平行/背向/起点在面上——父详设 §8）；Ray.dir 非单位/零向量 DEBUG 断言触发；AABB min>max 断言触发；radius<0 断言触发；Plane.normal 非单位断言触发；NaN 输入判定恒 false |
| 并发 | [Any] 无状态验证：多线程并行求交与单线程结果全等；无共享中间缓存 |
| 性能 | AABB::Transformed <40ns 基准锚点；作为 frustum 压测被调方参与回归 |
| 合规 | **零 frustum/rand include 扫描**（DAG 无反向边；geometry→frustum 单向由 frustum 文档核查）；零引擎 include 扫描（含 Core）；零 OS 宏扫描；零 Result/哨兵模式扫描（失败表达约定合规）；Frustum 类型零引用扫描（§2.8 排除声明） |

## 9. 遗留待决策点

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| — | **叶内权衡工单（移交 guardian 收集）**：Ray.dir 入口 DEBUG 断言开关默认值——父详设 §5 表述"默认开（性能敏感路径可开关）"，本叶子维持默认开；若 Renderer 拾取高频路径出现断言开销实测问题，是否降级为抽样断言 | 叶内实现权衡 / 父详设 §5 | 不构成冻结面变更（RELEASE 信任输入的契约不变，仅 DEBUG 检测强度）；实测数据驱动，随实现阶段定案——**✅ 叶内自决放行（2026-11-28 guardian 评审，随实现阶段定案）** |

口径差异声明对（Sphere 负半径）：本叶入口 DEBUG 拒绝（§2.8/§5）/ frustum 叶 Intersects(Sphere) 全包含优化合法消费——声明对保持显式，**冻结单登记**（2026-11-28 guardian 评审）。
