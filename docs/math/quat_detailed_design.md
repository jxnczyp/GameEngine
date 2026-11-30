# Math 叶子详细设计：quat（Quat 四元数类型与旋转函数集）

> 文档版本：v1.0（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父模块详设：docs/math_module_detailed_design.md（v1.1，评审通过，M-ARB-1~5 全部决议）
> 拆分文档：docs/math/split_L1.md（v2，guardian 复审通过）——对应小节：§3 L2-1b、§4 依赖子图、§5 统一禁令（特化补充第 1 条）、§6 汇总表 #3、§7 移交说明
> 行数预算：业务 C++ ≈130——split_L1 §6 表 #3
> 冻结面归属（split_L1 §7 提示）：**Quat 布局（16B/16）、Euler 顺序 YXZ 全局唯一约定（M-ARB-4 放行）、Slerp 短弧约定在本叶子唯一定义**；Quat↔Mat 转换冻结语义归 mat 叶子，本叶子不复述
> 叶子内依赖（split_L1 §4 DAG）：vec、numeric；外部仅标准库；**不含 Quat↔Mat 转换（归 mat 叶子，保证依赖单向 vec→quat→mat 无环）**

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版提交 engine-architecture-guardian：重点核查"零 Mat3/Mat4 类型引用"特化禁令（split_L1 §5）、YXZ 唯一定义、Slerp 短弧约定表述 |

## 1. 模块定位与边界

### 1.1 做什么
- Quat 类型布局唯一定义点（16B/16 对齐，v1-frozen，父详设 §2.1）：归一化约定=单位四元数，w 为标量部；
- 旋转函数集（父详设 §2.2 Quat 组）：FromAxisAngle/FromEuler/ToEuler/Slerp/Nlerp/Mul(Vec3)/Conjugate/Identity；
- **Euler 顺序 YXZ 全局唯一约定（yaw-pitch-roll）在此唯一定义**（M-ARB-4 已放行，与 MoltenVK/常见相机约定对齐）；
- 角度 API 一律弧度制的约定在本叶子的角度参数函数上落地（FromAxisAngle/FromEuler/ToEuler）。

### 1.2 不做什么
- **不含 Quat↔Mat 转换**：Mat4::FromQuat/ToQuat、Quat↔Mat3 全部归 mat 叶子（split_L1 §3 L2-1c，保证依赖单向无环）；
- **禁止出现 Mat3/Mat4 类型引用**（split_L1 §5 特化禁令第 1 条——头文件扫描合规项）；
- 不做四元数微分方程等高级物理数学（Jolt 内部自理，父详设 §1.2）；Jolt 边界的 Quat 类型转换归 Physics 封装层；
- 不做双精度四元数（M-ARB-1）；
- 不依赖 Core（M-ARB-5，断言用标准 `<cassert>`）。

### 1.3 依赖声明
- 模块内：**vec**（Mul(Vec3) 旋转目标类型）、**numeric**（EPS、计数设施私有头）——严格按 DAG，禁止 include mat/geometry/frustum/rand；
- 外部：仅标准库 `<cmath>`/`<cassert>`；
- 禁止：任何引擎模块头（含 Core）、平台 OS 条件编译宏（DEP-R03）、堆分配、指针/引用成员、全局/静态可变状态、Result/哨兵值失败表达。

## 2. 对外公开 API 契约

> 线程约束：全部接口 **[Any]**（纯函数、无状态、无副作用），v1-frozen（声明）。
> ABI 档位：Quat 布局 **v1-frozen**（可 memmove/序列化）；函数集 **v1-evolving**（只增不改签名）。

### 2.1 类型布局（v1-frozen，唯一定义点）

| 类型 | 布局 | 对齐 | 语义与约束 |
|---|---|---|---|
| `Quat { f32 x, y, z, w }` | 16B | 16 | 归一化约定：单位四元数；w 为标量部；SIMD 友好路径（允许 intrinsics，M-ARB-2 档位宏注入） |

布局纪律：static_assert 锁定 size/align；无指针/引用成员（模式检查）。

### 2.2 函数集（签名级，全部按值传递/返回）

| 签名 | 返回 | 约定 |
|---|---|---|
| `fn Identity() -> Quat` | 单位四元数 | (0,0,0,1) |
| `fn FromAxisAngle(Vec3 axis, f32 rad) -> Quat` | 旋转四元数 | axis 前置条件单位化（DEBUG 断言）；角度弧度制 |
| `fn FromEuler(f32 yaw, f32 pitch, f32 roll) -> Quat` | 旋转四元数 | **顺序 YXZ（yaw-pitch-roll）v1-frozen 唯一定义点**（M-ARB-4 放行） |
| `fn ToEuler(Quat) -> Vec3` | (yaw, pitch, roll) | **YXZ 往返**；万向锁邻域行为见 §5 |
| `fn Slerp(Quat a, Quat b, f32 t) -> Quat` | 球面插值 | **短弧约定 v1-frozen**：θ>π 时取 b 的负四元数分支，保证最短路径；端点 t=0/1 恒等 |
| `fn Nlerp(Quat a, Quat b, f32 t) -> Quat` | 归一化线性插值 | 近似路径，结果归一化；短弧处理同 Slerp（取负分支） |
| `fn Mul(Quat, Quat) -> Quat` | 四元数乘积 | Hamilton 约定 |
| `fn Mul(Quat, Vec3) -> Vec3` | 旋转后的向量 | 旋转 + 单位化约定（父详设 §2.2） |
| `fn Conjugate(Quat) -> Quat` | 共轭 | 逆=共轭（单位四元数前提） |

### 2.3 归一化与失败语义

- Quat 归一化失败（非单位输入接近零长度）→ DEBUG 计数器 +1（经 numeric MathInvalidOpInc），行为文档化；本叶子不提供 Quat::NormalizeSafe（v1-evolving 可后续新增）；
- 上游（mat 叶子）消费 Quat 时的单位性信任约定：RELEASE 信任输入，违约属调用方。

### 2.4 错误码与 ABI 总表

- 错误码：零 Result、零哨兵值（0x0002_xxxx Math 段维持预留）；
- 线程标注：全部 [Any]，v1-frozen（声明）；
- ABI：布局/YXZ 顺序/Slerp 短弧语义 v1-frozen；变更走 ARB-D06。

## 3. 数据模型

- Quat：trivially copyable、无虚函数、无堆操作；16B/16 对齐可进入 ECS Transform 组件与渲染提取快照（memmove 安全）；
- **所有权**：值语义，无所有权概念；参数与返回按值；
- 禁止持有：无指针/引用成员；无全局/静态可变状态；
- 与 vec 叶子关系：仅消费 Vec3 值类型（Mul/FromAxisAngle 参数），不持有 Vec 引用。

## 4. 关键时序流程

- **无初始化/更新/异步/销毁流程**（header-only 纯函数库）；
- 调用时序约定（定义上游依赖点）：
  1. ECS Transform 组件每帧：实体旋转以 Quat 存储，系统经 FromEuler（YXZ）构造或 Slerp 插值更新（父详设 §4.1）；
  2. 物理同步：Physics 用 Quat/Mat3 同步 Jolt——Jolt 边界类型转换在 Physics 封装层完成（父详设 §1.3/§4.1），本叶子仅提供纯数学函数；
  3. 相机系统：FromEuler(yaw, pitch, roll) 生成朝向，Mat 叶子 LookAt 消费；
  4. 动画/回放：Slerp 路径依赖短弧 v1-frozen 语义保证确定性回放一致。

## 5. 异常失败路径与降级策略

| 场景 | 处理 | 契约 |
|---|---|---|
| FromAxisAngle axis 非单位/零向量 | DEBUG 断言（isFinite && len≈1）；RELEASE 未定义 | 违约属调用方（对齐父详设 §5 Ray.dir 同款纪律） |
| ToEuler 万向锁邻域（pitch≈±90°） | 返回容差内等效表示（yaw/roll 分解不唯一），往返误差 ≤ 4*EPS 量级 | 文档化；测试锚点=万向锁邻域容差（父详设 §8） |
| Slerp 输入非单位四元数 | DEBUG 断言；RELEASE 未定义 | 单位性约定（§2.1） |
| Slerp t 越界 | 外推语义（短弧方向） | 文档化 |
| Nlerp 对跖点（θ≈π） | 插值方向退化未定义 | 调用方在对跖场景改用 Slerp（文档化） |

降级策略：无分配无状态，无降级路径；非单位输入风险由 DEBUG 断言 + 计数器覆盖。

## 6. 性能预算、复杂度与压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 模块单帧固定开销 | **0** | 继承父详设 §6 |
| 全部函数 | O(1) 标量；Mul(Vec3)/Nlerp 允许 SIMD 路径 | 16B 对齐 SIMD 友好 |
| Slerp | O(1)，含一次 acos/trig | 热点为动画插值循环——批量插值由调用方组织 |

**压测分配**（继承父详设 §6 压测三项）：本叶子无独立压测项；golden value 跨平台全等项中 FromEuler/ToEuler/Slerp 的 golden 对账随代数组回归基准覆盖（1e-6 容差，父详设 §8 代数行）。

## 7. 序列化/持久化规则

- Quat 不直接持久化——作为 Scene/Asset schema 字段类型（Transform.rotation 等）；
- 布局 v1-frozen = 块拷贝序列化前提（MEM-R08，序列化器内部）；字段永不增删改（ARB-D06 级变更）；
- **YXZ 顺序与 Slerp 短弧语义冻结是回放兼容前提**；禁止在本叶子之外另定义 Euler 转换语义。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 布局 | static_assert：Quat=16B/16；trivially-copyable；无指针/引用成员扫描 |
| 正常 | FromAxisAngle 已知值 golden；Identity 恒等；Mul 结合律/共轭逆验证；Mul(Quat,Vec3) 与参考实现旋转结果一致 |
| 边界 | **Slerp 短弧约定（θ>π 取负分支，父详设 §8）**；t=0/1 恒等；对跖点 Slerp 结果归一化；FromEuler/ToEuler **往返（万向锁邻域容差，父详设 §8）** |
| 异常 | axis 非单位 DEBUG 断言触发；非单位输入 DEBUG 断言；NaN 透传行为 |
| 并发 | [Any] 无状态验证：多线程并行 Slerp 与单线程结果全等 |
| 合规 | **零 Mat3/Mat4 类型引用扫描**（split_L1 §5 特化禁令）；零引擎 include 扫描（含 Core）；仅 include vec/numeric 的依赖方向扫描；零 OS 宏扫描 |

## 9. 遗留待决策点

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| — | **叶内权衡工单（移交 guardian 收集）**：ToEuler 万向锁邻域的表示选择——钳制 pitch 至容差边界 vs 保留多解等效输出（当前设计=后者，容差 4*EPS 量级） | 叶内实现权衡 | 不构成冻结面变更（YXZ 顺序已冻结，仅万向锁邻域表示法未冻结）；待 guardian 收集为权衡工单，随实现阶段定案 |
