# Math 叶子详细设计：vec（Vec2/Vec3/Vec4 向量类型与函数集）

> 文档版本：v1.0（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父模块详设：docs/math_module_detailed_design.md（v1.1，评审通过，M-ARB-1~5 全部决议）
> 拆分文档：docs/math/split_L1.md（v2，guardian 复审通过）——对应小节：§3 L2-1a、§4 依赖子图、§5 统一禁令、§6 汇总表 #2、§7 移交说明
> 行数预算：业务 C++ ≈250——split_L1 §6 表 #2
> 冻结面归属（split_L1 §7 提示）：**Vec2/3/4 布局表（v1-frozen）、Vec3=12B 不做 16B 填充（M-ARB-3 放行）、Normalize 零向量→Zero 语义、NormalizeSafe 失败语义在本叶子唯一定义**；本叶子不复述/不改写其他叶子的冻结语义
> 叶子内依赖（split_L1 §4 DAG）：numeric（EPS 与计数设施私有头）；外部仅标准库

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版提交 engine-architecture-guardian：重点核查 12B 布局冻结表述、Normalize/NormalizeSafe 语义唯一归属、对 numeric 的依赖方向（无反向边） |

## 1. 模块定位与边界

### 1.1 做什么
- Vec2/Vec3/Vec4 类型布局唯一定义点（v1-frozen，父详设 §2.1 前三行）：全引擎不允许出现"第二份 Vec3"；
- 逐分量代数函数集（父详设 §2.2 Vec 组）：Dot/Cross/Length/LengthSqr/Normalize/NormalizeSafe/Lerp/Reflect/Refract/Min/Max/Abs/ClampPerComp 及加减缩放；
- Normalize 零向量语义（返回 Zero + DEBUG 计数）与 NormalizeSafe 失败语义（out=Zero + false）在此唯一定义；
- 提供 Vec2::Zero/One、Vec3::Zero/One 等常量（v1-evolving 允许范围内的既有约定）；
- 为 quat/mat/geometry/frustum/rand 五个上游叶子提供基元类型（DAG 拓扑序第 2 位）。

### 1.2 不做什么
- 不做 16B 填充的 Vec3 布局（M-ARB-3 放行：12B + SOA 由容器侧保证批量 SIMD 效率）；
- 不做 Quat/Mat/几何类型及其转换（quat/mat/geometry 叶子职责）；
- 不做 SOA 批量容器（调用方/容器侧职责，父详设 §6 性能风险点 ①）；
- 不提供 f64 向量模板（M-ARB-1 放行：无双精度全局切换）；
- 不做角度/旋转语义（弧度制约定唯一定义于 quat 叶子，本叶子函数无角度参数）；
- 不依赖 Core（错误处理走 NaN/语义返回，父详设 §1.3）。

### 1.3 依赖声明
- 模块内：**仅 numeric**（EPS 常量、MathInvalidOp 计数设施私有头）——严格按 DAG，禁止 include quat/mat/geometry/frustum/rand；
- 外部：仅标准库 `<cmath>`/`<cstdint>`/`<cassert>`；
- 禁止：任何引擎模块头（含 Core，M-ARB-5）、平台 OS 条件编译宏（DEP-R03）、堆分配、指针/引用成员、全局/静态可变状态、Result/哨兵值失败表达（split_L1 §5 统一禁令全项适用）。

## 2. 对外公开 API 契约

> 线程约束：全部接口 **[Any]**（纯函数、无状态、无副作用）——v1-frozen 声明，v1-evolving 新增函数默认 [Any]（THR-R01）。
> ABI 档位：类型布局 **v1-frozen**（可 memmove/序列化，Scene 二进制格式依赖此性质）；函数集 **v1-evolving**（只增不改签名，语义改动=冻结违约）。

### 2.1 类型布局（v1-frozen，唯一定义点）

| 类型 | 布局 | 对齐 | 语义与约束 |
|---|---|---|---|
| `Vec2 { f32 x, y }` | 8B | 4 | trivially copyable；可 memmove |
| `Vec3 { f32 x, y, z }` | 12B | 4 | **不做 16B 填充**（M-ARB-3 放行：SOA 布局由容器侧保证 SIMD 效率）；布局变更是 ARB-D06 级破坏性变更 |
| `Vec4 { f32 x, y, z, w }` | 16B | 16 | SIMD 友好路径（允许 intrinsics 实现，分派为构建系统档位宏注入，M-ARB-2 放行方案） |

布局纪律：
- static_assert 编译期锁定 size/align（测试锚点见 §8）；
- 头文件禁止 `*`/`&` 成员声明（父详设 §3 模式检查）；
- 全部类型 trivially copyable、无虚函数、无堆操作。

### 2.2 常量（v1-evolving 既有约定）

| 常量 | 值 | 说明 |
|---|---|---|
| `Vec2::Zero / Vec2::One` | (0,0) / (1,1) | — |
| `Vec3::Zero / Vec3::One` | (0,0,0) / (1,1,1) | Zero 参与 Normalize 失败语义（§2.5） |
| `Vec3::UnitX / UnitY / UnitZ` | 单位轴 | 供轴向构造（与 quat 叶子 FromAxisAngle 消费方对接） |
| `Vec4::Zero / Vec4::One` | (0,0,0,0) / (1,1,1,1) | — |

### 2.3 算子组（Vec2/Vec3/Vec4 同构，签名级，按值传递/返回）

| 签名（以 Vec3 为例） | 返回 | 约定 |
|---|---|---|
| `fn Add(Vec3, Vec3) -> Vec3` | 逐分量和 | — |
| `fn Sub(Vec3, Vec3) -> Vec3` | 逐分量差 | — |
| `fn Scale(Vec3, f32) -> Vec3` | 标量缩放 | — |
| `fn Negate(Vec3) -> Vec3` | 逐分量取反 | v1-evolving 既有约定 |

### 2.4 度量组

| 签名 | 返回 | 约定 |
|---|---|---|
| `fn Dot(Vec3, Vec3) -> f32` | 标量点积 | Vec4 的 Dot 含 w 分量 |
| `fn Length(Vec3) -> f32` | 欧氏模长 | — |
| `fn LengthSqr(Vec3) -> f32` | 模平方 | 供比较场景避开开方溢出（§5） |
| `fn Cross(Vec3, Vec3) -> Vec3` | 叉积 | 右手系约定；**仅 Vec3 提供** |

### 2.5 归一化组（冻结语义唯一归属，父详设 §2.2）

| 签名 | 返回 | 约定 |
|---|---|---|
| `fn Normalize(Vec3) -> Vec3` | 归一化向量 | **零向量→返回 Vec3::Zero（v1-frozen 唯一定义点）**：不 NaN 传播，DEBUG 计数器 +1（经 numeric MathInvalidOpInc(NormalizeZero)） |
| `fn NormalizeSafe(const Vec3& v, Vec3& out) -> bool` | 是否成功 | **失败语义 v1-frozen 唯一定义点**：失败时 out=Zero 并返回 false；非 const 引用出参 = API-R01 允许的 POD 出参形式（定性说明，父详设 §2.2） |

### 2.6 插值与逐分量组

| 签名 | 返回 | 约定 |
|---|---|---|
| `fn Lerp(Vec3, Vec3, f32 t) -> Vec3` | 插值 | t 无钳制（线性外推合法，文档化） |
| `fn Min(Vec3, Vec3) -> Vec3` / `fn Max(Vec3, Vec3) -> Vec3` | 逐分量极值 | — |
| `fn Abs(Vec3) -> Vec3` | 逐分量绝对值 | — |
| `fn ClampPerComp(Vec3, Vec3 lo, Vec3 hi) -> Vec3` | 逐分量钳制 | 前置条件 lo≤hi 逐分量（DEBUG 断言） |

### 2.7 Vec3 专属几何组

| 签名 | 返回 | 约定 |
|---|---|---|
| `fn Reflect(Vec3 incident, Vec3 normal) -> Vec3` | 反射向量 | normal 前置条件单位化（DEBUG 断言） |
| `fn Refract(Vec3 incident, Vec3 normal, f32 eta) -> Vec3` | 折射向量 | 全内反射→返回 Zero（文档化） |

### 2.8 Vec2 / Vec4 差异

- Vec2：不含 Cross/Reflect/Refract（2D 无 3D 叉积语义），其余同构；
- Vec4：同构 §2.3~§2.6（Cross 不提供）；w 分量参与逐分量运算与 Dot；齐次用法由调用方取 xyz 子集；
- 不提供 Swizzle 生成函数（不属父详设 §2.2 函数面；如未来需要属 v1-evolving 新增路径）。

### 2.9 浮点语义（v1-frozen 约定，本叶子承载部分）

- Normalize 零向量 → 返回 `Vec3::Zero`（不 NaN 传播，DEBUG 计数器告警）；需严格语义用 NormalizeSafe（bool 版本）；
- 角度 API 不在本叶子（弧度制约定唯一定义于 quat 叶子）；
- `f32` 精度为主；f64 不提供（M-ARB-1）。

### 2.10 错误码与线程/ABI 总表

- 错误码：**零 Result、零哨兵值**（0x0002_xxxx Math 段维持预留，父详设 §2.3）；
- 线程标注：全部 [Any]，v1-frozen（声明）；
- ABI：布局 v1-frozen；函数集 v1-evolving；Normalize/NormalizeSafe 语义改动=冻结违约（走 ARB-D06）。

## 3. 数据模型

- 全部类型 trivially copyable、无虚函数、无堆操作；布局见 §2.1（对齐已列）；
- **所有权**：全部值语义，无所有权概念——参数与返回按值（NormalizeSafe 的 POD 出参引用为唯一例外形式，API-R01）；
- 禁止持有：本叶子不存在任何指针/引用成员（静态校验模式检查）；无全局/静态可变状态；
- POD 聚合可安全进入 ECS 组件与渲染提取快照（DoubleBufferArena memmove，父详设 §3）；
- 生命周期：无（类型即值，无构造/析构协议；默认零初始化语义=Zero 常量一致）。

## 4. 关键时序流程

- **无初始化/更新/异步/销毁流程**（header-only 纯函数库；父详设 §4 无生命周期声明对本叶子同样成立）；
- 调用时序约定（定义上游依赖点，不实现流程）：
  1. **每帧系统更新**：ECS 系统用 Vec3/Mat4 更新 Transform 组件（父详设 §4.1）——本叶子提供 Vec3 算子/度量/归一化；平滑类标量运算由 numeric 叶子 Damp 承担；
  2. **渲染提取（Worker 并行，[Any] 合法）**：剔除与变换批量向量运算由调用方（Renderer）按 SOA 组织——本叶子只提供标量/SIMD 单向量函数，批量路径 API 不在本叶子；
  3. **双缓冲交换**：Vec POD 块拷贝（无深拷贝需求，依赖 §2.1 布局冻结）；
  4. **DEBUG 失败链**：Normalize 零向量 → MathInvalidOpInc(NormalizeZero)（numeric 私有设施）→ 上层打点/面板层经聚合查询消费（父详设 §5）。

## 5. 异常失败路径与降级策略

| 场景 | 处理 | 契约 |
|---|---|---|
| 零向量 Normalize | 返回 Zero + DEBUG 计数器 +1（MathInvalidOpInc(NormalizeZero)） | 不报错不用哨兵；严格语义走 NormalizeSafe |
| 零向量 NormalizeSafe | out=Zero + 返回 false | 调用方拿到 false 自行降级（如跳过本帧方向更新） |
| 近零向量（‖v‖²<EPS²） | 同零向量路径（Zero 语义一致） | 阈值随 EPS（numeric）文档化 |
| 极大值溢出（Length 平方上溢→inf） | IEEE inf 语义 | 文档化；调用方用 LengthSqr 比较规避开方上溢 |
| 极小值下溢（非规格化数） | IEEE 语义透传 | 文档化 |
| NaN 输入 | 逐分量透传 | 不静默修正 |
| Reflect normal 非单位 / ClampPerComp lo>hi | DEBUG 断言；RELEASE 结果未定义 | 违约属调用方 |

降级策略：无分配无状态，模块本身无失败路径；数值异常风险由计数器 + 压测覆盖（父详设 §5）。崩溃隔离：本叶子不可能崩溃（无状态无分配），风险收敛为下游数值行为。

## 6. 性能预算、复杂度与压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 模块单帧固定开销 | **0** | 无状态无任务（继承父详设 §6） |
| Vec3 加法/点积 | O(1)，标量路径 <5ns | 父详设 §6 行 2；压测基准锚点 |
| Normalize | O(1)（LengthSqr + 开方路径） | Vec4 允许 intrinsics；Vec3 保留标量（12B 非对齐） |
| Dot/Length/Cross（Vec2/Vec4） | O(1) | — |
| Vec4 运算 | O(1)，允许 SIMD 路径 | 分派=构建系统命令行档位宏注入（M-ARB-2），不经 Core 头文件，不产生叶子间新依赖（split_L1 §4） |

**性能风险点**（继承父详设 §6）：① Vec3 12B 布局导致 SIMD 碎片——批量数值计算应使用 SOA 容器，批量路径归属调用方（Renderer 剔除 SOA 组织在 Renderer 详设），本叶子不提供 SOA API；
**压测分配**（继承父详设 §6 压测三项）：本叶子无独立压测项；作为 mat 叶子 10^7 次 Mat4×Vec4 变换压测的被调方参与回归基准（归账 mat 叶子）；Vec3 <5ns 锚点进入基准集。

## 7. 序列化/持久化规则

- Vec2/3/4 本身不直接持久化——作为 Scene/Asset schema 的**字段类型**出现（Transform.position/scale、灯光方向、顶点数据等，父详设 §7）；
- 约束：Math POD 类型可块拷贝写出（MEM-R08，仅发生在 Scene/Asset 序列化器内部）；**布局冻结（§2.1）= 序列化格式稳定的前提**；
- 版本兼容策略：Vec 字段永不增删改（Vec3 加 w 即破坏 v1-frozen → ARB-D06 + Scene schema 大版本升级 + 迁移器）；
- 禁止绕过 Scene/Asset 序列化器独立落盘。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 布局 | static_assert：Vec2=8B/4、Vec3=12B/4、Vec4=16B/16；trivially-copyable 断言；无指针/引用成员模式扫描通过 |
| 正常 | Dot/Cross 已知值 golden（与参考实现 1e-6 容差）；Add/Sub/Scale 逐分量 golden；Lerp 端点/中点；Reflect 入射=法线时镜像验证；Refract 常规折射角 golden |
| 边界 | 零向量 Normalize→Zero；近零向量（‖v‖²<EPS²）NormalizeSafe→false+Zero；平行向量 Cross→Zero；分量极值 Min/Max；UnitX/Y/Z 常量正确性；LengthSqr 大数值域（避开上溢的比较路径） |
| 异常 | NaN 透传；Reflect normal 非单位 DEBUG 断言触发；ClampPerComp lo>hi 断言触发；Normalize 零向量计数器 +1 准确性（MathInvalidOpQueryAggregated 差分） |
| 并发 | [Any] 无状态验证：多线程并行调用与单线程结果全等（无静态中间缓存）；NormalizeSafe 出参为局部变量的重入安全 |
| 性能 | Vec3 加/点积 <5ns 锚点进入回归基准 |
| 合规 | 零引擎 include 扫描（含 Core）；仅 include numeric 的叶子依赖方向扫描（DAG 无反向边）；零 OS 宏扫描（DEP-R03）；SIMD 档位宏仅来自构建系统命令行（无源内平台分派扫描） |

## 9. 遗留待决策点

无。（Vec4 Swizzle 是否提供为 v1-evolving 后续新增候选，不构成决策点；布局与 Normalize/NormalizeSafe 语义均已冻结。）
