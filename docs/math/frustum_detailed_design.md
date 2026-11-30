# Math 叶子详细设计：frustum（Frustum 视锥体类型、平面提取与剔除测试）

> 文档版本：v1.0（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父模块详设：docs/math_module_detailed_design.md（v1.1，评审通过，M-ARB-1~5 全部决议）
> 拆分文档：docs/math/split_L1.md（v2，guardian 复审通过）——对应小节：§2 L1-5、§4 依赖子图、§5 统一禁令（特化补充第 2 条）、§6 汇总表 #6、§7 移交说明
> 行数预算：业务 C++ ≈130（FromMat4 ≈30、Intersects 组 ≈60、类型/平面提取/注释 ≈40）——split_L1 §6 表 #6
> 冻结面归属（split_L1 §7 提示）：**Frustum 布局（6×Plane=96B，v1-frozen）在本叶子唯一定义**；AABB/Sphere/RayHit 等几何基元冻结语义归 geometry 叶子，本叶子只消费不复述
> 叶子内依赖（split_L1 §4 DAG）：geometry、vec、mat、numeric；外部仅标准库

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版提交 engine-architecture-guardian：重点核查依赖方向（消费 geometry 类型、禁止被 geometry include）、6 相位剔除测试清单、压测项归账 |

## 1. 模块定位与边界

### 1.1 做什么
- `Frustum` 类型唯一定义点（6×Plane=96B，v1-frozen，父详设 §2.1 末行）——由相机矩阵构建；
- `Frustum::FromMat4(viewProj) -> Frustum`：**平面提取法，O(1)**（父详设 §2.3 Frustum 函数组）；
- 剔除测试函数集：`Intersects(AABB)`/`Intersects(Sphere)`/点测试（split_L1 §2 L1-5：对 AABB/Sphere/点）——O(6) 平面测试，供 Renderer 剔除；
- 负半径球体=全包含优化语义在此消费（Sphere 半径<0 视为无限大包含域，父详设 §2.3）。

### 1.2 不做什么
- 不做平面类型的定义与 Plane 基元函数（归 geometry 叶子，本叶子仅消费 Plane 类型与 Dot 语义）；
- 不做相机矩阵构造（Perspective/LookAt 归 mat 叶子，本叶子消费其产物 viewProj）；
- 不做遮挡剔除/遮挡查询（Occlusion 归 Renderer 领域，父详设 §1.2 边界裁剪精神）；
- 不做双精度视锥（M-ARB-1）；
- **禁止反向被 geometry include**（依赖单向 geometry→frustum，split_L1 §5 特化禁令第 2 条）；**禁止复述/改写 geometry 的 RayHit 失败表达约定文本**（只消费类型）。

### 1.3 依赖声明
- 模块内：**geometry**（AABB/Sphere 类型与求交语义）、**vec**（Vec3/Vec4 平面系数运算）、**mat**（FromMat4 消费 Mat4）、**numeric**（EPS）——严格按 DAG，禁止 include quat/rand；
- 外部：仅标准库 `<cmath>`/`<cassert>`；
- 禁止：任何引擎模块头（含 Core，M-ARB-5）、平台 OS 条件编译宏（DEP-R03）、堆分配、指针/引用成员、全局/静态可变状态、Result/哨兵值失败表达。

## 2. 对外公开 API 契约

> 线程约束：全部接口 **[Any]**（纯函数、无状态、无副作用），v1-frozen（声明）——Renderer 剔除为 Worker 并行调用（父详设 §4.1），[Any] 是并行剔除的前提。
> ABI 档位：Frustum 布局 **v1-frozen**（可 memmove，渲染提取快照依赖此性质）；函数集 **v1-evolving**（只增不改签名）。

### 2.1 类型布局（v1-frozen，唯一定义点）

| 类型 | 布局 | 对齐 | 语义与约束 |
|---|---|---|---|
| `Frustum`（6×Plane=96B） | 96B | 4 | 平面顺序约定（left/right/bottom/top/near/far）随实现文档化；Plane 类型/layout 由 geometry 叶子唯一定义，本叶子不重述 |

布局纪律：static_assert 锁定 size=96B/align=4；无指针/引用成员（模式检查）。

### 2.2 函数集（签名级，全部按值传递/返回）

| 签名 | 返回 | 约定 |
|---|---|---|
| `fn FromMat4(Mat4 viewProj) -> Frustum` | 视锥体 | **平面提取法，O(1)**（父详设 §2.3）；viewProj 前置条件=mat 叶子 Perspective/LookAt 合法产物（DEBUG 断言 isFinite） |
| `fn Intersects(Frustum, AABB) -> bool` | 是否相交 | **O(6) 平面测试**；供 Renderer 剔除；相交含部分重叠与全包含 |
| `fn Intersects(Frustum, Sphere) -> bool` | 是否相交 | O(6)；**负半径球体=全包含优化**（radius<0 直接返回 true，父详设 §2.3） |
| `fn Contains(Frustum, Vec3) -> bool` | 点包含 | O(6)，全部平面正侧 |

### 2.3 侧判与精度约定

- 点/平面侧判使用 geometry 叶子 Plane::Dot 语义（n·p+d 符号）；阈值容差使用 numeric EPS（平面边界相切=相交，与 AABB 相切判定同口径）；
- 提取法矩阵归一化（除以平面系数模长）随实现文档化（不冻结布局与函数签名之外的实现细节）。

### 2.4 错误码与 ABI 总表

- 错误码：零 Result、零哨兵值（0x0002_xxxx Math 段维持预留）；
- 线程标注：全部 [Any]，v1-frozen（声明）；
- ABI：布局 v1-frozen；函数集 v1-evolving；语义改动（如侧判口径）= 冻结违约（走 ARB-D06）。

## 3. 数据模型

- Frustum：trivially copyable、无虚函数、无堆操作；成员为 6 个 Plane 值（geometry 叶子类型，值语义无引用）；
- **所有权**：值语义，无所有权概念；参数与返回按值；
- 禁止持有：无指针/引用成员；无全局/静态可变状态；无缓存（每相机每帧重建，父详设 §6）；
- POD 聚合可安全进入渲染提取快照（DoubleBufferArena memmove，依赖布局冻结）。

## 4. 关键时序流程

- **无初始化/更新/异步/销毁流程**（header-only 纯函数库）；
- 调用时序约定（父详设 §4.1 渲染提取段，本叶子为该时序的核心消费叶）：
  1. Renderer 每相机每帧：mat 叶子 Perspective/LookAt 构造 viewProj → **FromMat4 提取 6 平面**（O(1)，<30ns）；
  2. 剔除循环（Worker 并行，[Any] 合法）：对提取快照中的 AABB/Sphere 逐个 Intersects（O(6)）——500 物体 × 2 视锥 < 50µs（远低于提取预算 2ms，07 T4）；
  3. 双缓冲交换：Frustum POD 块拷贝进提取快照（无深拷贝需求）。

## 5. 异常失败路径与降级策略

| 失败场景 | 处理 | 契约 |
|---|---|---|
| viewProj 含 NaN/inf | DEBUG 断言 isFinite；RELEASE 提取结果未定义 | 违约属调用方（矩阵来自 mat 叶子合法构造路径） |
| viewProj 退化（零投影尺度） | 提取平面退化未定义；DEBUG 断言 | 违约属调用方 |
| 负半径球体输入 | **合法输入**：全包含优化路径直接 true | 文档化语义（父详设 §2.3）——与 geometry 叶子"DEBUG 拒绝负半径"口径差异在此显式声明，不视为冲突（入口语义不同） |
| NaN 点/包围体输入 | 判定结果未定义 | 不静默修正 |

降级策略：无分配无状态，无降级路径；剔除失败（误剔除）风险由 §8 一致性测试覆盖（vs 暴力参考实现）。

## 6. 性能预算、复杂度与压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 模块单帧固定开销 | **0** | 无状态无任务（继承父详设 §6） |
| Frustum::FromMat4 | **O(1)（6 平面提取），<30ns** | Renderer 每相机每帧 1 次（父详设 §6 行 4） |
| Frustum::Intersects(AABB) | **O(6) 平面测试，<25ns** | 剔除热点（父详设 §6 行 5） |
| Intersects(Sphere)/Contains(点) | O(6) | 同口径 |

**压测分配**（继承父详设 §6 压测三项，本叶子为主责叶子之一）：
- **单线程 10^7 次 Frustum-AABB < 200ms**——归账本叶子（AABB 基元来自 geometry 叶子）；进入 M1 回归基准集；
- golden value 跨平台全等项中 FromMat4 平面系数的 golden 对账随回归覆盖（1e-6 容差）。

**性能风险点**：① 剔除批量路径由 Renderer 按 SOA 组织（父详设 §6 风险 ① 的消费侧，实施在 Renderer 详设，本叶子不复述）；② 本叶子不新增叶子间依赖（SIMD 档位宏为构建系统注入的实现细节，M-ARB-2，split_L1 §4）。

## 7. 序列化/持久化规则

- Frustum **不持久化**（每帧由 viewProj 重建的会话期临时值）；
- 布局 v1-frozen（96B）仅服务于渲染提取快照的 memmove 安全性（父详设 §3），不进入 Scene/Asset schema；
- 禁止绕过提取快照通道持久化（无独立落盘场景）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 布局 | static_assert：Frustum=96B/4；trivially-copyable；无指针/引用成员扫描 |
| 正常 | FromMat4 平面系数 golden（与参考实现 1e-6 容差）；典型透视/正交矩阵提取结果一致；**6 相位姿态（内/外/跨/全包含负半径球）命中一致性 vs 暴力参考实现（父详设 §8）** |
| 边界 | 物体恰好相切平面判定（EPS 口径）；负半径球体全包含优化路径；far=near 退化矩阵断言；正交投影视锥提取 |
| 异常 | viewProj NaN 断言触发；NaN 包围体输入行为 |
| 并发 | [Any] 无状态验证：多 Worker 并行 Intersects 与单线程结果全等（无共享中间缓存）；FromMat4 并发重建独立性 |
| 性能 | FromMat4 <30ns、Intersects(AABB) <25ns 锚点；**10^7 次 Frustum-AABB < 200ms 回归基准（Mac M1）** |
| 合规 | **零 geometry 反向 include 扫描**（依赖单向 geometry→frustum，split_L1 §5）；**RayHit 约定文本不复述扫描**（仅 include 类型）；零引擎 include 扫描（含 Core）；零 OS 宏扫描 |

## 9. 遗留待决策点

无。（平面顺序约定与提取法归一化细节为实现文档化项，不构成决策点；剔除一致性已由 §8 vs 暴力参考实现覆盖。）

口径差异声明对（Sphere 负半径）：本叶 Intersects(Sphere) radius<0 合法消费（全包含优化，直接 true，§2.2/§5）/ geometry 叶入口 DEBUG 拒绝——声明对保持显式，**冻结单登记**（2026-11-28 guardian 评审）。
