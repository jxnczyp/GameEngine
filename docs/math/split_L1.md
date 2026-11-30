# Math 模块拆分文档（split_L1）

> 文档版本：v2（2026-11-28，按 guardian 评审意见补正：补 frustum 叶子定义表、消除 L1-3 合并表述、统一行数三处口径、修正拓扑序、补充确定性编译约束移交提示；7 叶子方案本身经评审判定合规，未改动拆分方向）
> 冻结落卷（2026-11-29）：本层拆分契约冻结，叶子详设为权威生效版本
> 输入：`docs/math_module_detailed_design.md` v1.1（评审通过；M-ARB-1~4 放行、M-ARB-5 已决议=方案 A 模块内零依赖断言设施）
> 基准：`docs/ARCHITECTURE.md`、`docs/01_modules_dag.md`（Math 为 L1 根模块，出边=无，仅标准库）、`docs/02_layers_contracts.md`
> 输出目录：`docs/math/`（本文档为该模块拆分根文档）
> 上限规约：叶子模块预估业务 C++ 代码 ≤500 行（ARCHITECTURE.md 规约 4）

---

## 1. 拆分依据

1. **详设 §2 契约分组**：§2.2 代数函数集 / §2.3 几何函数集（含 Frustum 函数组）/ §2.4 确定性随机 / §2.5 数值工具，天然对应高内聚职责，优先按数据/职责拆分（而非按 UI/文件随意切分）。
2. **header-only 务实原则**：Math 为纯函数库、无生命周期、无状态（详设 §3/§4），拆分为"头文件粒度的叶子"，不引入任何编译单元/链接结构设计。
3. **行数收敛**：全模块预估业务 C++ 约 1350 行（numeric 按 ≈70 纯工具口径；含 M-ARB-5 计数设施 ≈1390，明细见 §3 各叶），第一层按契约组聚合后：
   - 代数组（Vec/Quat/Mat）预估 ≈680 行 **>500** → 标记【非叶子，继续拆分】，下钻第二层为 3 个叶子；
   - 几何组拆为两叶：geometry ≈380 行 ≤500 → 叶子；frustum ≈130 行 ≤500 → 独立叶子（勿并入 geometry，否则几何组合计 ≈510 且职责混杂）；
   - 数值工具 ≈70 行（纯工具口径；含计数设施 ≈110）≤500 → 叶子（模块内零依赖最底层）；Rand ≈90 行 ≤500 → 独立叶子。
4. **冻结面集中**：v1-frozen 项（类型布局 2.1、Euler 顺序、Normalize/Damp/Rand 语义）在拆分后各自归属唯一叶子，避免冻结语义跨文件漂移。
5. **M-ARB-5 落点**：`MathInvalidOpCounter`（thread_local POD 计数 + 查询聚合）为**模块内零依赖设施**，归宿于 numeric 叶子内部头（模块内私有头），**禁止**引入 Math→Core 依赖（banned_edges：`Core/Math → 任何模块`）。

---

## 2. 第一层拆分（L1）

### L1-1 代数组 algebra【非叶子，继续拆分 → 第二层 L2-1a/1b/1c】

| 项 | 内容 |
|---|---|
| 职责边界 | 线性代数类型与函数唯一定义点：Vec2/3/4、Quat、Mat3/4 类型布局 + 代数函数集（详设 §2.1 基础类型、§2.2 代数函数集） |
| 详设章节映射 | §2.1（基础类型前 6 行）、§2.2、§2.6（代数相关冻结项） |
| 依赖 | 仅标准库 `<cmath>`；模块内向依赖 numeric |
| 预估业务 C++ 行数 | ≈680（Vec ≈250 + Quat ≈130 + Mat ≈300） |
| 下钻理由 | 超 500 行上限；Vec/Quat/Mat 三者职责清晰可分、无强耦合算法（唯一交点是 Quat↔Mat 转换函数，整体单向归属于 Mat 叶子，不构成循环） |
| 豁免标注 | 无 |

### L1-2 几何基元 geometry【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 包围体/射线/平面基元与求交：AABB、Sphere、Plane、Ray、RayHit 及其 Intersects/Contains/Merge/Transformed/Raycast 函数集（详设 §2.3）。**不含** Frustum 及其 FromMat4/Intersects（独立归 L1-5 frustum 叶子） |
| 详设章节映射 | §2.1（AABB/Sphere/Plane/Ray/RayHit）、§2.3（**显式排除 Frustum 函数组**）、§5（RayHit 值语义失败路径、Ray.dir 入口断言）、§3（POD 聚合约束） |
| 依赖 | 模块内：vec、mat（Transformed 需 Mat4）、numeric；外部：仅标准库 |
| 预估业务 C++ 行数 | ≈380（AABB ≈90、Sphere ≈40、Plane ≈50、Ray/RayHit ≈90、类型/断言/文档注释合计 ≈110） |
| 不再下钻理由 | ≤500 行；AABB/Sphere/Plane/Ray 共享 RayHit 值语义与"零 Result/零哨兵"失败表达约定（§2.3），切开反而复制约定文本，属于适度内聚 |
| 豁免标注 | 无 |

### L1-3 数值工具 numeric【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 数值标量工具：EPS/DEG2RAD/Lerp/SmoothStep/Damp/Saturate/Sign/Snap/AlmostEqual（详设 §2.5）；以及模块内零依赖异常计数设施 `MathInvalidOpCounter`（M-ARB-5 方案 A，详设 §5），以模块内私有内部头形式归宿于此叶子 |
| 详设章节映射 | §2.5、§4.2（确定性编译约束声明）、§5（计数器行） |
| 依赖 | **零模块内依赖（全模块 DAG 最底层）**；外部：仅标准库 `<cmath>`/`<cstdint>` 等；**零 Core 依赖（M-ARB-5 硬约束）** |
| 预估业务 C++ 行数 | ≈70 纯工具口径 / ≈110 含计数设施口径（计数器设施 ≈40） |
| 不再下钻理由 | ≤500 行；标量工具与计数设施同为"无模块内依赖的底座"，单叶子不过度拆分 |
| 豁免标注 | 无 |

### L1-4 确定性随机 rand【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 确定性随机 Rand：PCG 变体、Seed/NextF32/NextU32/NextBool/NextUnitVec3/NextInside（详设 §2.4） |
| 详设章节映射 | §2.4、§7（Rand 算法冻结）、§4.2（确定性编译约束声明） |
| 依赖 | 模块内：vec（NextUnitVec3 用 Vec3）、geometry（NextInside 用 AABB）、numeric；外部：仅标准库 `<cstdint>` 等；**零 Core 依赖** |
| 预估业务 C++ 行数 | ≈90 |
| 不再下钻理由 | ≤500 行；Rand 的 u32→f32 映射公式随算法 v1-frozen，语义自洽单叶子 |
| 豁免标注 | 无 |

### L1-5 视锥体 frustum【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | 视锥体类型 Frustum（6 平面）与 Frustum::FromMat4（从 ViewProj 矩阵构建）、Intersects（对 AABB/Sphere/点）函数集（详设 §2.3 Frustum 函数组） |
| 详设章节映射 | §2.1（Frustum 类型行）、§2.3（Frustum 函数组） |
| 依赖 | 模块内：geometry（对 AABB/Sphere 求交）、vec、mat（FromMat4 需 Mat4）、numeric；外部：仅标准库 |
| 预估业务 C++ 行数 | ≈130（FromMat4 ≈30、Intersects 组 ≈60、类型/平面提取/注释 ≈40） |
| 不再下钻理由 | ≤500 行；FromMat4 与 Intersects 共享 6 平面布局与点/平面侧判约定，属单一职责 |
| 豁免标注 | 无 |

---

## 3. 第二层拆分（仅 L1-1 代数组下钻）

### L2-1a vector【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | Vec2/Vec3/Vec4 类型布局（v1-frozen，Vec3=12B 不做 16B 填充，M-ARB-3 已放行）与逐分量/点积/叉积/长度/归一化/Lerp/Reflect/Refract/Min/Max/Abs/ClampPerComp 函数集；Normalize 零向量语义（返回 Zero + DEBUG 计数器）在此定义 |
| 详设章节映射 | §2.1（Vec2/3/4 行）、§2.2（Vec 组）、§2.2 浮点语义（Normalize/NormalizeSafe）、§5（零向量归一化行） |
| 依赖 | 模块内：numeric（EPS 与计数器设施）；外部：仅标准库 |
| 预估业务 C++ 行数 | ≈250 |
| 豁免标注 | 无 |

### L2-1b quaternion【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | Quat 类型布局（16B/16B 对齐）与 FromAxisAngle/FromEuler/ToEuler/Slerp/Nlerp/Mul(Vec3)/Conjugate/Identity；Euler 顺序 YXZ 全局唯一约定（M-ARB-4 已放行）在此唯一定义 |
| 详设章节映射 | §2.1（Quat 行）、§2.2（Quat 组）、§2.2 浮点语义（弧度制/Euler 顺序）、§8（Slerp 短弧/万向锁测试锚点） |
| 依赖 | 模块内：vec、numeric；外部：仅标准库。**不含** Quat↔Mat 转换（归 L2-1c，保证依赖单向 vec→quat→mat 无环） |
| 预估业务 C++ 行数 | ≈130 |
| 豁免标注 | 无 |

### L2-1c matrix【叶子，停止拆分进入精细设计】

| 项 | 内容 |
|---|---|
| 职责边界 | Mat3/Mat4 类型布局（列主序，Transform 平移在 c3）与 Mul/MulPoint/MulVector/Transpose/Inverse（奇异→零矩阵+计数器+1）/Perspective/Ortho/LookAt/Transform(TRS)，以及 Mat4::FromQuat/ToQuat、Quat↔Mat3 转换（Jolt 边界转换归 Physics 封装层，不在本叶子） |
| 详设章节映射 | §2.1（Mat3/Mat4 行）、§2.2（Mat/转换组）、§5（矩阵奇异求逆行） |
| 依赖 | 模块内：vec、quat、numeric；外部：仅标准库 |
| 预估业务 C++ 行数 | ≈300（含 FromQuat/ToQuat ≈40） |
| 豁免标注 | 无 |

---

## 4. 模块内依赖子图（无环声明）

```
numeric (EPS/数值工具/计数器设施, 零模块内依赖, DAG 最底层)
   ↑
vec (Vec2/3/4)
   ↑
quat (Quat, 不含 Mat 转换)
   ↑
mat (Mat3/4 + Quat↔Mat 转换)
   ↑
geometry (AABB/Sphere/Plane/Ray/RayHit)
   ↑                    ↑
frustum (Frustum)    rand (Rand; 另直连 vec)
```

（rand 对 vec 的直连为冗余边，因 vec 已是 geometry 的上游，不产生环。）

- 拓扑序：**numeric → vec → quat → mat → geometry → {frustum, rand}**，无环；
- 模块级出边不变：Math → 任何模块 仍为 banned_edges（含 Core，M-ARB-5 约束在 numeric/计数器设施上落实）；
- SIMD 分派（M-ARB-2 放行方案）为构建系统命令行注入档位宏，属各叶子的实现细节，不产生叶子间新依赖。

## 5. 各叶子禁止调用清单（统一 + 特化）

**统一禁令（全部叶子）**：
- 禁止 include 任何引擎模块头文件（Core/RAHI/ECS/Asset/Physics/Scene/Renderer/Editor/App），**Core 亦在禁令内**（M-ARB-5：断言用标准 `<cassert>`，计数器为模块内 POD 设施）；
- 禁止平台 OS 条件编译宏（DEP-R03）；SIMD 档位宏仅接受构建系统命令行注入；
- 禁止堆分配、指针/引用成员、全局/静态可变状态、Result/哨兵值失败表达（详设 §2.3/§3/§5）。

**特化补充**：
- quat：禁止出现 Mat3/Mat4 类型引用（转换函数归 mat 叶子）；
- frustum：禁止反向被 geometry include（依赖单向 geometry→frustum）；禁止复述/改写 geometry 的 RayHit 失败表达约定文本（只消费类型）；
- rand：禁止任何全局/静态 Rand 实例（确定性回放前提，§2.4）。

## 6. 汇总：叶子清单

| # | 叶子 | 预估业务 C++ 行数 | 豁免 |
|---|---|---|---|
| 1 | numeric（数值工具 + 零依赖计数设施私有头） | ≈70 纯工具 / ≈110 含计数设施 | 否 |
| 2 | vec | ≈250 | 否 |
| 3 | quat | ≈130 | 否 |
| 4 | mat | ≈300 | 否 |
| 5 | geometry（AABB/Sphere/Plane/Ray/RayHit） | ≈380 | 否 |
| 6 | frustum | ≈130 | 否 |
| 7 | rand | ≈90 | 否 |

全模块合计 ≈1350 行（numeric 按纯工具 ≈70 口径；含计数设施口径 ≈1390；header-only inline 计），全部叶子 ≤500 行，无【拆分豁免，待仲裁】项。三处口径对账：§1.3 聚合（680 = 250+130+300；380/130/70/90 各叶单列）与 §2/§3 各叶明细、本表一致。

## 7. 移交说明

1. 拆分文档已完成，提交 **engine-architecture-guardian** 校验：模块内依赖子图无环（§4，拓扑序 numeric → vec → quat → mat → geometry → {frustum, rand}）、粒度合理性（全部 ≤500）、Math 零跨模块出边一致性（banned_edges）。
2. Guardian 校验通过后，7 个叶子进入 **module-designer** 精细设计阶段（API 签名/时序不属于本文档范围）。
3. 冻结面提示给 designer：v1-frozen 项（布局表、Euler YXZ、Normalize/Damp/Rand 语义、RayHit 值语义）各自归属唯一叶子（见各叶子"详设章节映射"列），精细设计不得跨叶子复述或改写冻结语义。
4. **确定性编译约束提示**（详设 §4.2：禁 fast-math / 禁 FMA contraction）覆盖 numeric 与 rand 两叶——Damp/SmoothStep 等浮点累积语义在 numeric，Rand 的 u32→f32 映射与位级确定性在 rand；此提示仅作移交标注，约束细则归详设与精细设计，不在本文档展开。
