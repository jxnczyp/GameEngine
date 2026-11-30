# Math 叶子详细设计：mat（Mat3/Mat4 矩阵类型、投影构造与 Quat↔Mat 转换）

> 文档版本：v1.0（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父模块详设：docs/math_module_detailed_design.md（v1.1，评审通过，M-ARB-1~5 全部决议）
> 拆分文档：docs/math/split_L1.md（v2，guardian 复审通过）——对应小节：§3 L2-1c、§4 依赖子图、§5 统一禁令、§6 汇总表 #4、§7 移交说明
> 行数预算：业务 C++ ≈300（含 FromQuat/ToQuat ≈40）——split_L1 §6 表 #4
> 冻结面归属（split_L1 §7 提示）：**Mat3/Mat4 布局表（v1-frozen，列主序、Transform 平移在 c3）、矩阵奇异求逆→零矩阵+计数器语义在本叶子唯一定义**；Quat 布局/YXZ/Slerp 语义归 quat 叶子，本叶子只消费不复述
> 叶子内依赖（split_L1 §4 DAG）：vec、quat、numeric；外部仅标准库

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版提交 engine-architecture-guardian：重点核查 Quat↔Mat 转换单向归属（mat 依赖 quat、quat 不依赖 mat）、奇异求逆语义与父详设 §5 一致、Jolt 边界排除表述 |

## 1. 模块定位与边界

### 1.1 做什么
- Mat3/Mat4 类型布局唯一定义点（v1-frozen，父详设 §2.1）：**列主序**（与 glTF/Jolt/着色器上传约定一致），Mat4 `Transform()` 构造=平移在 c3；
- 矩阵代数函数集（父详设 §2.2 Mat 组）：Mul/MulPoint/MulVector/Transpose/Inverse；
- 投影与视图构造：Perspective(fovy,aspect,near,far)/Ortho/LookAt/Transform(TRS)；
- **Quat↔Mat 转换唯一定义点**：Mat4::FromQuat/ToQuat、Quat↔Mat3（split_L1 §3 L2-1c——转换函数整体单向归属本叶子，不构成 vec→quat→mat 循环）；
- 为 geometry/frustum 叶子提供 Mat4 消费基础（Transformed/FromMat4 的被调方）。

### 1.2 不做什么
- 不做 Frustum::FromMat4 的实现（frustum 叶子消费 Mat4 类型，提取法归 frustum 叶子；本叶子不 include frustum）；
- 不做 Jolt 边界的 Mat3↔Jolt 矩阵转换（归 Physics 封装层，父详设 §1.2/§2.2）；
- 不做 SOA 批量矩阵运算容器（调用方职责）；
- 不做矩阵求逆的迭代求精/条件数诊断（v1-evolving 可后续新增独立函数）；
- 不做双精度矩阵（M-ARB-1）；
- 不依赖 geometry/frustum/rand（DAG 下游，禁止反向边）。

### 1.3 依赖声明
- 模块内：**vec**（Mat3/Mat4 列类型、MulPoint/MulVector）、**quat**（FromQuat/ToQuat/Quat↔Mat3 参数类型）、**numeric**（EPS、计数设施私有头）——严格按 DAG，禁止 include geometry/frustum/rand；
- 外部：仅标准库 `<cmath>`/`<cassert>`；
- 禁止：任何引擎模块头（含 Core，M-ARB-5）、平台 OS 条件编译宏（DEP-R03）、堆分配、指针/引用成员、全局/静态可变状态、Result/哨兵值失败表达。

## 2. 对外公开 API 契约

> 线程约束：全部接口 **[Any]**（纯函数、无状态、无副作用），v1-frozen（声明）。
> ABI 档位：Mat3/Mat4 布局 **v1-frozen**（可 memmove/序列化，Scene 二进制格式依赖此性质）；函数集 **v1-evolving**（只增不改签名）。

### 2.1 类型布局（v1-frozen，唯一定义点）

| 类型 | 布局 | 对齐 | 语义与约束 |
|---|---|---|---|
| `Mat3 { Vec3 c0, c1, c2 }` | 36B | 4 | 列主序；与 glTF/Jolt/着色器上传约定一致 |
| `Mat4 { Vec4 c0, c1, c2, c3 }` | 64B | 16 | 列主序；`Transform()` 构造=**平移在 c3**；SIMD 友好路径（M-ARB-2 档位宏注入） |

布局纪律：
- static_assert 锁定 size/align（测试锚点见 §8）；
- 无指针/引用成员（模式检查）；
- **列主序变更=布局冻结违约**（走 ARB-D06，牵动 Scene schema 与着色器上传约定）。

### 2.2 类型常量（v1-evolving 既有约定）

| 常量 | 值 |
|---|---|
| `Mat3::Identity / Mat4::Identity` | 单位矩阵 |
| `Mat4::Zero / Mat3::Zero` | 零矩阵——**奇异求逆失败返回值**（§2.3） |

### 2.3 代数函数集（签名级，全部按值传递/返回）

| 签名 | 返回 | 约定 |
|---|---|---|
| `fn Mul(Mat4, Mat4) -> Mat4` | 矩阵乘积 | 列主序约定下乘序（this×other）文档化；Mat3 同构重载 |
| `fn MulPoint(Mat4, Vec3) -> Vec3` | 变换点 | 含平移（隐式 w=1 齐次） |
| `fn MulVector(Mat4, Vec3) -> Vec3` | 变换方向 | 不含平移（隐式 w=0 齐次） |
| `fn Transpose(Mat4) -> Mat4` | 转置 | Mat3 同构 |
| `fn Inverse(Mat4) -> Mat4` | 逆矩阵 | **奇异→返回零矩阵（v1-frozen 唯一定义点）**：DEBUG 计数器 +1（MathInvalidOpInc(SingularInverse)），不抛错（父详设 §5）；Mat3 同构 |

### 2.4 投影与视图构造集

| 签名 | 返回 | 约定 |
|---|---|---|
| `fn Perspective(f32 fovy, f32 aspect, f32 near, f32 far) -> Mat4` | 透视投影 | **弧度制**；前置条件 near>0、aspect>0、far>near（DEBUG 断言）；深度范围约定随实现文档化（对齐渲染侧上传约定，不冻结） |
| `fn Ortho(f32 l, f32 r, f32 b, f32 t, f32 near, f32 far) -> Mat4` | 正交投影 | 前置条件 r>l、t>b、far>near（DEBUG 断言） |
| `fn LookAt(Vec3 eye, Vec3 target, Vec3 up) -> Mat4` | 视图矩阵 | up 前置条件非零且不平行于视线（DEBUG 断言） |
| `fn Transform(Vec3 translation, Quat rotation, Vec3 scale) -> Mat4` | TRS 变换矩阵 | 平移在 c3；rotation 单位性信任 quat 叶子约定（RELEASE 不重复校验） |

### 2.5 Quat↔Mat 转换（唯一定义点）

| 签名 | 约定 |
|---|---|
| `fn Mat4::FromQuat(Quat) -> Mat4` | 旋转部分构造，平移为零；单射精度 golden 锚点 |
| `fn Mat4::ToQuat(Mat4) -> Quat` | 提取旋转部分（要求旋转部分正交，DEBUG 断言） |
| `fn FromQuat3(Quat) -> Mat3` / `fn ToQuat3(Mat3) -> Quat` | Quat↔Mat3 同风格转换；**Jolt 边界转换不在本叶子**——Physics 封装层负责 Jolt 类型对接（父详设 §1.3） |

### 2.6 错误码与线程/ABI 总表

- 错误码：**零 Result、零哨兵值**（0x0002_xxxx Math 段维持预留）——奇异求逆失败以零矩阵返回值表达（父详设 §2.3 失败表达约定；上层 Result 化自理）；
- 线程标注：全部 [Any]，v1-frozen（声明）；
- ABI：布局 v1-frozen；函数集 v1-evolving；**奇异求逆语义（零矩阵）改动=冻结违约**（走 ARB-D06）。

## 3. 数据模型

- Mat3/Mat4：trivially copyable、无虚函数、无堆操作；列结构为 Vec3/Vec4 值成员（vec 叶子类型，值语义无引用）；
- **所有权**：值语义，无所有权概念；参数与返回按值；
- 禁止持有：无指针/引用成员；无全局/静态可变状态；无缓存（逆矩阵/投影缓存由调用方组件持有，不在本叶子）；
- POD 聚合可安全进入 ECS Transform 组件与渲染提取快照（memmove 安全，依赖 §2.1 布局冻结）；
- 生命周期：无（类型即值）。

## 4. 关键时序流程

- **无初始化/更新/异步/销毁流程**（header-only 纯函数库）；
- 调用时序约定（定义上游依赖点，父详设 §4.1）：
  1. **每帧系统更新**：ECS 系统经 Transform(TRS) 构造 Mat4 写入 Transform 组件；Physics 用 Quat/Mat3 同步 Jolt——Physics 封装层做类型转换，经 §2.5 Quat↔Mat3 函数（类型转换边界在 Physics，本叶子只供纯数学函数）；
  2. **渲染提取**：Renderer 经 Perspective/LookAt 构造 viewProj，随后 frustum 叶子 FromMat4 消费该矩阵（提取法归 frustum，本叶子不感知其存在）；MulPoint 供剔除/拾取坐标变换；
  3. **几何刷新**：geometry 叶子 Transformed(AABB/Sphere) 消费 MulPoint——超大缩放误差约束归 geometry 叶子表述（split_L1 §7 不跨叶子复述）；
  4. **双缓冲交换**：Mat POD 块拷贝（无深拷贝需求）；
  5. **奇异求逆诊断链**：Inverse 失败（DEBUG）→ MathInvalidOpInc(SingularInverse)（numeric 私有设施）→ 上层打点/面板层经聚合查询消费（父详设 §5：调用方拿到零矩阵即视为"该对象本帧跳过"，崩溃隔离在调用方语义层）。

## 5. 异常失败路径与降级策略

| 场景 | 处理 | 契约 |
|---|---|---|
| 矩阵奇异求逆 | 返回零矩阵 + DEBUG 计数器 +1（thread_local POD 计数 + 查询期聚合，父详设 §5） | 不抛错不用哨兵；调用方拿到零矩阵即"本帧跳过"语义，崩溃隔离在调用方 |
| 近奇异矩阵（行列式极小但非零） | 按非奇异求逆，数值误差放大 | 文档化；判定阈值属实现细节（§9 权衡工单） |
| LookAt up 与视线平行/零向量 | DEBUG 断言；RELEASE 未定义 | 违约属调用方 |
| Perspective 非法参数（near≤0、aspect≤0、far≤near）/ Ortho 非法区间 | DEBUG 断言；RELEASE 未定义 | 违约属调用方 |
| ToQuat 输入旋转部分非正交 | DEBUG 断言；RELEASE 结果未定义 | 正交性信任约定 |
| NaN 输入 | 透传 | 不静默修正 |

降级策略：无分配无状态；奇异求逆的"零矩阵"即内建降级信号——下游行为收敛由调用方语义层承担（父详设 §5 崩溃隔离口径）。本叶子不可能崩溃（无状态无分配）。

## 6. 性能预算、复杂度与压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 模块单帧固定开销 | **0** | 继承父详设 §6 |
| Mat4 乘法 | O(64) 次乘加（4×4），<20ns 标量 | 父详设 §6 行 3 |
| MulPoint/MulVector | O(16) 次乘加 | 允许 SIMD 路径（64B/16 对齐，M-ARB-2 档位宏注入） |
| Inverse | O(1) 固定算法步骤（4×4 常数阶，无循环迭代） | 不做迭代求精（v1-evolving 可新增 Refine 函数） |
| Perspective/Ortho/LookAt/Transform | O(1) 构造 | 每相机每帧 1 次量级（viewProj 构造） |
| FromQuat/ToQuat | O(1) | 转换含分支路径（对角化/无对角化情形） |

**压测分配**（继承父详设 §6 压测三项，本叶子为主责叶子之一）：
- **单线程 10^7 次 Mat4×Vec4 变换 < 120ms（Mac M1）**——归账本叶子（被调方 Vec4 来自 vec 叶子）；进入 M1 回归基准集；
- golden value 跨平台全等项中 Inverse（逆×原=I，非奇异）与投影构造的 golden 对账随代数组回归覆盖（1e-6 容差，父详设 §8）。

**性能风险点**：Transformed(AABB) 角点法在超大缩放下的误差约束**归 geometry 叶子**（消费本叶子 MulPoint），本叶子不复述（split_L1 §7 冻结语义不跨叶子漂移）；Mat4×Vec4 压测达成依赖 vec 叶子 <5ns 锚点口径下的标量路径优化（SIMD 路径为构建档位可选）。

## 7. 序列化/持久化规则

- Mat3/Mat4 不直接持久化——作为 Scene/Asset schema 字段类型出现（Transform 矩阵缓存、相机投影缓存等）；
- 布局 v1-frozen（列主序、64B/36B）= 块拷贝序列化前提（MEM-R08，仅发生在序列化器内部）；字段永不增删改（ARB-D06 级变更 + Scene schema 大版本升级 + 迁移器）；
- Perspective/Ortho 深度范围约定为实现文档化项（不冻结），变更不影响布局冻结面；
- 禁止绕过 Scene/Asset 序列化器独立落盘。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 布局 | static_assert：Mat3=36B/4、Mat4=64B/16；trivially-copyable；无指针/引用成员扫描 |
| 正常 | Mul 结合律/已知值 golden；**逆 × 原 = I（非奇异，父详设 §8）**；MulPoint/MulVector 含/不含平移差异验证；Transpose 自逆；FromQuat 已知值 golden；Transform(TRS) 与平移/旋转/缩放分步合成等价 |
| 边界 | 单位矩阵恒等；平移在 c3 的 Transform 布局验证；FromQuat(Identity)=I；ToQuat(纯旋转矩阵) 往返误差 ≤ 容差（父详设 §8 代数行）；Perspective near/far 端点投影深度；Mat3 与 Mat4 同构函数行为一致性 |
| 异常 | **奇异矩阵 Inverse→零矩阵 + 计数器 +1 准确性（经 MathInvalidOpQuery 门面差分，父详设 §8）**；近奇异矩阵误差行为记录；LookAt 平行 up 断言触发；Perspective/Ortho 非法参数断言触发；ToQuat 非正交断言触发；NaN 透传 |
| 并发 | [Any] 无状态验证：多线程并行 Inverse/Mul 与单线程结果全等（无共享缓存）；thread_local 计数器并发准确性 |
| 性能 | **10^7 次 Mat4×Vec4 变换 < 120ms（Mac M1）回归基准**；Mat4 乘法 <20ns 锚点 |
| 合规 | **零 geometry/frustum/rand include 扫描**（DAG 无反向边）；零引擎 include 扫描（含 Core）；零 OS 宏扫描；quat 引用仅限转换函数（不复述 quat 冻结语义文本，split_L1 §7） |

## 9. 遗留待决策点

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| — | **叶内权衡工单（移交 guardian 收集）①**：奇异判定准则——行列式阈值 vs 退化检查（当前设计=阈值法，阈值随实现文档化、不冻结） | 叶内实现权衡 | 零矩阵返回语义已 v1-frozen，仅判定阈值未冻结；随实现阶段定案——**✅ 叶内自决放行（2026-11-28 guardian 评审，随实现阶段定案）** |
| — | **叶内权衡工单（移交 guardian 收集）②**：4×4 求逆算法选择——cofactor 展开 vs Gauss-Jordan（当前设计=cofactor，O(1) 常数阶、无分支发散） | 叶内实现权衡 | 不影响 ABI 与压测预算口径；实现期基准数据定案——**✅ 叶内自决放行（2026-11-28 guardian 评审，随实现阶段定案）** |
