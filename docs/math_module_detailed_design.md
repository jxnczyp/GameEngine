# Math 模块详细设计

> 文档版本：v1.1（2026-11-27）　评审状态：**通过**（架构收口官 R2 复审，2026-11-27）
> 【叶子层冻结落卷 2026-11-29】7 叶全部冻结，模块进入拆分后冻结态
> 上位文档：[01 模块DAG](01_modules_dag.md) · [03 宪法](03_constitution.md) · 公共类型源：[Core 详设](core_module_detailed_design.md)（Handle/Result/错误码分段，本文只引用）
> 本模块为 header-only 优先的纯函数库，是全引擎唯一的数值定义点。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | 不通过 | P0×1（Result 隐藏依赖）+ P1×3（断言/SIMD/确定性约束）+ P2×5 |
| R2 | **通过** | P0/P1 全部落实；非阻塞观察已并入正文（计数器 thread_local、出参定性）；M-ARB-5 维持挂起（已于 2026-11-28 人工决议：方案 A，见 §9） |

---

## 1. 模块定位与边界

### 1.1 单一职责
线性代数与几何基元的**唯一定义点**：向量/矩阵/四元数、包围体、射线与视锥、确定性随机、常用数值工具。所有模块（物理、渲染、ECS、Asset）的坐标与数值约定从这里发出，不允许出现"第二份 Vec3"。

### 1.2 明确不做什么（边界裁剪）
- 不做分配：全部类型栈/寄存器存储，无堆操作（DEP-R01 派生：Math 不依赖 Core，无 allocator 接触点）；
- 不做几何求解器（三角剖分、凸包构造、网格简化）——属 Asset/Physics 领域；
- 不做噪声音频/复杂曲线编辑器数据结构（仅最小关键轨道采样基元，属 Animation 未来模块）；
- 不做四元数微分方程等高级物理数学——Jolt 内部自理；
- 不做 SIMD 显式intrinsics 的跨平台抽象封装层之外的"向量数学框架"（不支持双精度全局切换，见 M-ARB-1）。

### 1.3 依赖上下（对照 DAG）
- **本模块依赖**：无（仅标准库 `<cmath>` 等；连 Core 都不依赖——错误处理通过 NaN/饱和语义而非 Result）；
- **允许依赖本模块**：全部模块；
- **禁止的跨模块调用**：Math 调用任何其他模块（banned_edges），**包括 Core**——Math 零 include 下游头文件；Math 内禁止平台 OS 条件编译（DEP-R03）；SIMD 档位宏由**构建系统命令行**注入（不经 Core 头文件），Math 内不出现平台 OS 宏（分派机制细节见 M-ARB-2）。DEBUG 断言使用标准 `<cassert>`，异常计数为模块内 POD 计数器（设施归属 = M-ARB-5 已决议：方案 A，模块内零依赖设施）。

---

## 2. 对外 API 契约

> 线程标注：本模块**全部接口 [Any]**（纯函数、无状态、无副作用），下表不再重复该列。
> ABI 档位：类型布局全部 **v1-frozen**（可 memmove/序列化，Scene 二进制格式依赖此性质）；函数集 **v1-evolving**（只增不改签名）。

### 2.1 基础类型（v1-frozen 布局）

| 类型 | 布局 | 对齐 | 语义 |
|---|---|---|---|
| `Vec2 { f32 x,y }` | 8B | 4 | trivially copyable |
| `Vec3 { f32 x,y,z }` | 12B | 4 | **不做 16B 填充**（M-ARB-3：SOA 布局由容器侧保证 SIMD 效率） |
| `Vec4 { f32 x,y,z,w }` | 16B | 16 | SIMD 友好路径 |
| `Mat3 { Vec3 c0,c1,c2 }` | 36B | 4 | 列主序（与 glTF/Jolt/着色器上传约定一致） |
| `Mat4 { Vec4 c0,c1,c2,c3 }` | 64B | 16 | 列主序；`Transform()` 构造=平移在 c3 |
| `Quat { f32 x,y,z,w }` | 16B | 16 | 归一化约定：单位四元数；w 为标量部 |
| `AABB { Vec3 min,max }` | 24B | 4 | min≤max 不变量（DEBUG 校验） |
| `Sphere { Vec3 center; f32 radius }` | 16B | 4 | — |
| `Plane { Vec3 normal; f32 d }` | 16B | 4 | n·p + d = 0，normal 单位化 |
| `Ray { Vec3 origin, dir }` | 24B | 4 | dir 单位化约定（调用方负责，函数内部不做隐式归一化并文档化） |
| `Frustum` | 6×Plane=96B | 4 | 由相机矩阵构建（2.3） |

### 2.2 代数函数集（签名组）

```
Vec:   Dot/Cross/Length/LengthSqr/Normalize(returns Vec3::Zero if len≈0, 不报错)/
       NormalizeSafe(Vec3& out) -> bool                 // 失败时 out=Zero 并返回 false（语义 v1-frozen）；
                                                        // 非 const 引用出参 = API-R01 允许的 POD 出参形式（定性说明）
       Lerp/Reflect/Refract/Min/Max/Abs/ClampPerComp
Quat:  FromAxisAngle/FromEuler(YXZ 约定, v1-frozen)/ToEuler/Slerp/Nlerp/
       Mul(Vec3)（旋转+单位化约定）/Conjugate/Identity
Mat:   Mul/MulPoint/MulVector/Transpose/Inverse(奇异性: 返回零矩阵，异常计数器 +1，
       不抛错——见 §5)/Perspective(fovy,aspect,near,far)/Ortho/LookAt/Transform(TRS)
转换:  Mat4::FromQuat/ToQuat; Quat↔Mat3（Jolt 边界转换属 Physics 封装层）
```

**浮点语义（v1-frozen 约定）**：
- `Normalize` 零向量 → 返回 `Vec3::Zero`（不 NaN 传播，DEBUG 计数器告警）；调用方需要严格语义时用 `NormalizeSafe`（返回 bool 版本）；
- 角度 API 一律弧度制；Euler 顺序全局唯一 YXZ（ yaw-pitch-roll，与 MoltenVK/常见相机约定对齐）；
- `f32` 精度为主；`f64` 仅用于时间/平滑累积（Time 在 Core），几何类型不提供双精度模板（M-ARB-1）。

### 2.3 几何函数集

```
AABB:  Intersects(AABB,AABB)->bool; Contains(Vec3)->bool; Merge(AABB,AABB)->AABB;
       Transformed(AABB, Mat4)->AABB（角点变换法，O(8)）; Surface/Volume
Sphere:Intersects(AABB|Sphere)->bool; Transformed
Plane: Dot(Vec3)->f32; Raycast(Ray)->RayHit
Frustum: FromMat4(viewProj)->Frustum（O(1)，平面提取法）
       Intersects(AABB|Sphere)->bool（O(6)，供 Renderer 剔除，负半径球体=全包含优化）
Ray:   IntersectAABB/IntersectSphere/IntersectPlane -> RayHit

type RayHit { bool hit; f32 t }        // 纯值语义：hit=false 表示无交，t 无意义（v1-frozen）
// 失败表达约定：Math 模块内部零 Result/零哨兵值——Result 化由持有依赖边的上层模块完成
// （Physics 已归因自有 0x0007 段且不消费 Math.RayHit；0x0002_xxxx Math 段维持预留）。
```

### 2.4 确定性随机 — v1-frozen（算法不变性为存档兼容前提）

```
type Rand { u64 state }                        // PCG 变体，算法与种子语义 v1-frozen
fn Seed(u64) -> Rand                           // 相同种子跨平台产生相同序列（M7 存档/回放依赖）
fn NextF32(Rand&, f32 lo, f32 hi) -> f32       // [lo,hi)；O(1)
fn NextU32(Rand&, u32 lo, u32 hi) -> u32;  NextBool/NextUnitVec3/NextInside(AABB)
约束：Rand 为值类型，按值持有于系统（禁全局单例——保证确定性回放，ECS 系统内传递）
```

### 2.5 数值工具

```
constexpr EPS = 1e-6f; DEG2RAD/RAD2DEG
fn Lerp/SmoothStep/Damp(current,target,rate,dt)   // 帧率无关阻尼（v1-frozen 公式，回放依赖）
fn Saturate/Sign/Snap(value, step)
fn AlmostEqual(a,b,absTol=EPS)->bool               // 混合容差 v1-frozen：absTol 满足 |a-b|≤absTol，
                                                   //  或相对容差 ≤ 4*EPS*max(|a|,|b|)（适用于大数值域）
```

### 2.6 ABI 稳定性总表

| 接口组 | 档位 | 说明 |
|---|---|---|
| 全部类型内存布局（2.1 表）、Euler 顺序、Normalize/Damp/Rand 语义 | **v1-frozen** | 布局冻结是 .kbin 序列化与确定性回放的前提；变更走 ARB-D06 |
| 函数集（2.2~2.5） | v1-evolving | 只允许新增函数；已有函数语义改动=冻结违约 |
| 线程标注 | v1-frozen（声明） | 全部接口 [Any]（纯函数、无状态、无副作用）；v1-evolving 新增函数默认 [Any]，例外必须显式标注（THR-R01） |
| SIMD 分派细节 | internal | 不承诺（2.7） |

---

## 3. 数据模型

- 全部类型：trivially copyable、无虚函数、无成员函数堆操作；布局见 2.1（对齐已列）；
- **所有权**：全部值语义，无所有权概念——分配者/释放者不存在；参数与返回全部按值；
- 禁止持有：Math 内**不存在任何指针/引用成员**（静态校验：Math 头文件禁止出现 `*`/`&` 成员声明，模式检查）；禁止全局/静态可变状态（Rand 单例禁令，2.4）；
- `Frustum`/`AABB` 等聚合体均为 POD，可安全进入 ECS 组件与渲染提取快照（DoubleBufferArena memmove）。

---

## 4. 关键流程时序

本模块无生命周期（header-only 纯函数库），不存在初始化/更新/销毁流程。仅列出两个**调用时序约定**：

### 4.1 每帧中的调用时序（示意，定义其他模块的依赖点）

```
Game 帧: [系统更新] — Physics 用 Quat/Mat3 同步 Jolt（Physics 封装层做类型转换）
                 — ECS 系统用 Vec3/Mat4 更新 Transform 组件
         [渲染提取] — Renderer 用 Frustum::FromMat4 + Intersects 剔除（Worker 并行，[Any] 合法）
         [双缓冲交换] — 全部 POD 类型 memmove（无深拷贝需求）
```

### 4.2 跨平台一致性等待点

```
无运行时同步点。唯一"一致性约束"：Rand 序列与 Damp 公式跨平台逐位一致（2.4/2.5 冻结），
验证手段 = 单元测试跨平台 golden value 对账（§8），不设运行时检查。
硬前提（确定性编译约束，v1-frozen 声明）：
  - 确定性相关 TU 禁用 fast-math；
  - 禁用 FMA contraction（-ffp-contract=off）；
  - Rand 的 u32→f32 映射公式（含中间精度选择）随算法一并 v1-frozen。
```

---

## 5. 异常与失败路径

| 失败场景 | 处理 | 契约 |
|---|---|---|
| 矩阵奇异求逆 | 返回零矩阵 + 模块内 DEBUG 计数器 +1（`MathInvalidOpCounter`，`thread_local` POD 计数 + 查询时 atomic 聚合；仅影响诊断正确性，不影响数值结果与确定性），上层在打点/面板层消费 | 调用方（物理/渲染）拿到零矩阵即视为"该对象本帧跳过"，崩溃隔离在调用方语义层 |
| 零向量归一化 | 返回 Zero（Normalize）/ false+Zero（NormalizeSafe）+ DEBUG 计数器 +1 | 同上 |
| Raycast 无交 | 返回 `RayHit{hit=false}`（纯值语义，2.3）；Result 化由上层完成（0x0002_xxxx Math 段） | 不用 NaN/负哨兵值表达失败；"t<0"不是失败信号，仅为参数化距离语义 |
| Ray.dir 非单位/零向量输入 | 求交结果未定义；DEBUG 模式在入口 `assert(isFinite && len≈1)`（性能敏感路径可开关，默认开） | RELEASE 信任输入；违约属调用方 |
| 除零 | 按浮点 IEEE 语义产生 inf/NaN，不拦截 | 文档化；随机数与采样函数内部自防护 |

无分配失败路径（模块零分配）。崩溃隔离：Math 本身不可能崩溃（无状态无分配）；风险全部收敛为"数值异常导致的下游行为"，由计数器 + 压测覆盖。

---

## 6. 性能预算与约束

| 项 | 预算 | 说明 |
|---|---|---|
| 模块单帧固定开销 | **0**（无状态无任务） | — |
| Vec3 加/点积 | O(1)，标量路径 <5ns | SOA 批量路径由调用方组织 |
| Mat4 乘法 | O(64) 次乘加（4×4），<20ns 标量 | — |
| Frustum::FromMat4 | O(1)（6 平面提取）<30ns | Renderer 每相机每帧 1 次 |
| Frustum::Intersects(AABB) | O(6) 平面测试 <25ns | 剔除热点：500 物体 × 2 视锥 < 50µs（远低于提取预算 2ms，07 T4） |
| AABB::Transformed | O(8) 角点 <40ns | — |
| SIMD | Vec4/Mat4/Quat 允许 intrinsics 路径；Vec3 保留标量（12B 非对齐） | 分派方式见 M-ARB-2 |

**性能风险点**：① Vec3 12B 布局导致 SIMD 碎片——批量数值计算应使用 SOA 容器（Renderer 剔除按 SOA 组织，详设在 Renderer 文档）；② `Transformed(AABB)` 角点法在超大缩放下的误差——要求组件约束缩放范围（文档化）。

**压测验收标准**（进入 M1 基准集）：单线程 10^7 次 Mat4×Vec4 变换 < 120ms（Mac M1）；10^7 次 Frustum-AABB < 200ms；Rand 吞吐 ≥ 200M number/s；golden value 跨平台全等（前提：满足 §4.2 确定性编译约束）。

---

## 7. 序列化/持久化规则

- Math 类型本身不直接持久化——作为 Scene/Asset schema 的**字段类型**出现；
- 约束（引用 Core §7 版本头 + MEM-R08）：Math POD 类型可块拷贝写出；布局冻结（2.1）= 序列化格式稳定的前提；
- **版本兼容策略**：Math 类型字段永不增删改（Vec3 加 w 即破坏布局 → 违反 v1-frozen，走 ARB-D06 + Scene schema 大版本升级 + 迁移器）；
- **Rand 算法冻结**：更换随机算法 = 破坏存档/回放兼容，视同破坏性变更；
- 禁止绕过 Scene/Asset 序列化器独立落盘：Math 类型仅可作为 Scene/Asset 序列化器的**字段块**写出（MEM-R08 块拷贝仅发生在序列化器内部）。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 布局 | static_assert 全部类型 size/align 与 2.1 表一致；trivially-copyable 断言 |
| 代数 | 已知值 golden 对账（与参考实现逐位/1e-6 容差）；Quat Slerp 短弧约定（θ>π 分支）；FromEuler/ToEuler 往返（万向锁邻域容差）；Mat4 逆 × 原 = I（非奇异） |
| 边界 | 零向量 Normalize→Zero；奇异矩阵 Inverse→零矩阵+计数器；Ray 与平面平行/起点在面上；AABB min>max 的 DEBUG 断言 |
| 几何 | Frustum 6 相位姿态（内/外/跨/全包含负半径球）命中一致性 vs 暴力参考实现；RayHit.t 值单调性；RayHit 失败路径（平行/背向/起点在面上） |
| 确定性 | 同种子 10^6 数值跨平台 golden 全等（含禁 fast-math/禁 FMA contraction 构建变体）；Rand 值拷贝独立性（拷贝后互不影响）；Damp 收敛与帧率无关性（60/30/144fps 同终态） |
| 异常 | Ray.dir 违约输入 DEBUG 断言触发；MathInvalidOpCounter 计数准确性 |
| 性能 | §6 压测三项进入回归基准 |
| 合规 | Math 头文件零指针成员扫描；零平台 OS 宏扫描（DEP-R03）；**零 Core include 扫描**（banned_edges） |

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| M-ARB-1 | 是否提供 f64 几何类型（双精度世界坐标） | 新增 | 大世界为永久非目标（00 §2）；Jolt 双精度模式联动。当前：不提供，不做 |
| M-ARB-2 | SIMD 分派机制：编译期多目标（-msse4/-mavx2 变体库）vs 运行时 CPUID 分派 vs 统一 baseline | 新增 | 影响 ABI 与发布包数量；DEP-R03 平台分支归属约束 |
| M-ARB-3 | Vec3 是否改为 16B 填充布局 | 新增 | 改动即破坏 v1-frozen 布局与 Scene schema；当前 12B + SOA 策略 |
| M-ARB-4 | Euler 顺序 YXZ 的最终确认（与美术工具导出约定核对） | 新增 | 冻结前与资产管线（tinygltf 导入器）联测确认 |
| M-ARB-5 | Math 的 DEBUG 断言/异常计数设施归属：A=模块内零依赖设施（当前表述）vs B=受控边 Math→Core(header-only 子集，需修订 DAG/宪法) | guardian R1 | ✅ 已决议（2026-11-28）方案 A（模块内零依赖断言设施；方案 B 永久否决）（归档见 docs/arbitration_records/M-ARB-5.md） |
