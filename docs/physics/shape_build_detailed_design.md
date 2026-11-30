# shape_build 叶子详细设计（Physics L2-2b：形状构建与缓存）

> 文档版本：v1.1（2026-11-28）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/physics_module_detailed_design.md` v1.2 ——章节映射 §2.1（ShapeDesc）、§3（碰撞网格数据来源）、§4.3（形状缓存）、§5（网格缺失行 / 非法 Payload 行）、§6（体创建预算）；P-ARB-1 全收敛于本叶
> 拆分文档：`docs/physics/split_L1.md` ——L2-2b（§3）、§4 依赖子图、§5 统一禁令 + shape_build 特化禁令
> 上位引用：03 宪法（DEP-R06 加严 / MEM-R01 / THR-R01）· 04 运行时模型 · Asset 模块详设（PhysicsMesh CPU 块）· A-ARB-6（访问合规性，未决）、工单③（随 A-ARB-6 联动，未决）
> 公共类型引用：contracts（ShapeDesc/错误码 0x0007_0002/0x0007_0003）、Core（分配器/日志）、Math、Asset

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 首版 | — | 未评审；待 guardian 校验（P-ARB-1 候选清单完整性、A-ARB-6 分支语义无预设立场） |
| v1.1 决议回填 | — | 工单包⑩ W-2 已决议（路线②，2026-11-28）：本叶经 JoltPassport 持有受限引用，注记落位见 §1.3/§9 |

## 1. 模块定位与边界

### 1.1 单一职责
ShapeDesc 值描述符 → Jolt 形状的转换与缓存：Box/Sphere/Capsule/Convex/Mesh 五类转换、PhysicsMesh CPU 块读取（Asset，A-ARB-6 访问合规性分支语义执行点）、形状缓存表（Tag=Physics）、非法 Shape 拒绝（零尺寸/NaN）。

### 1.2 明确不做什么（边界裁剪）
- 不做体创建/销毁（body_sync 驱动，本叶仅供形状）；不做网格导入/烘焙（Asset 模块职责）；
- 不做缓存持久化（进程内缓存，无持久化承诺——父详设 §7）；
- **P-ARB-1 不预设立场**：构建时机（急建/惰建）、缓存上限、运行期 Mesh 体构建语义均列为候选（§9），文档按"现状口径 = 同步点内急建"表述但不预设裁决；
- 禁止缓存 Asset 资源句柄跨同步点（特化禁令）：CPU 块仅在构建窗口内访问。

### 1.3 依赖上下（对照拆分子图）
- **外部依赖**：Asset（PhysicsMesh CPU 块）、Math、Core；**模块内依赖**：contracts；
- **Jolt 叶白名单声明**：允许 include Jolt（六叶之一），JPH:: 形状类型仅限叶内，出叶一律内部 ShapeRef 句柄（不出 6 Jolt 叶集）；
- **通行证注记（W-2 决议·路线②，2026-11-28）**：本叶经 world 唯一签发的 **JoltPassport** 持有受限引用（JPH:: 系统面访问通道），**Passport 禁出叶**（不得传至 6 Jolt 叶集之外的任何叶或模块外）；本叶持有者身份登记于 `rules/engine_rules.yaml` DEP-R06 注记（6 白名单持有者名单：world/shape_build/body_registry/body_sync/stepper/query）；
- 显式禁令：禁 ECS 头（不感知 Entity）、禁 Renderer/RAHI/Scene/Editor/App、禁绕过缓存表直接构建 Mesh 形状。

## 2. 对外 API 契约

> 线程标注（THR-R01 逐 API）：构建 [Game·S1] 或加载期预建 [Game·加载期]——全部单线程（Game 主控），无并发入口；缓存查询 [Any 只读]（供压测/观测）；缓存清理 [Game·关停]。
> ABI 档位：全部 internal（父详设 §2.6——网格构建缓存 internal）。

```
fn BuildShape(const ShapeDesc&) -> Result<ShapeRef>            // [Game·S1/加载期]；非 Mesh 直接转换+缓存
fn BuildMeshShape(const MeshRef&) -> Result<ShapeRef>          // [Game·S1/加载期]；读 PhysicsMesh CPU 块构建
                                                               //  A-ARB-6 分支语义见 §4 时序
fn PeekCache(key) -> Option<ShapeRef>                          // [Any 只读]；命中探测（观测/压测用）
fn ClearShapeCache() -> void                                   // [Game·关停]；进程内缓存释放
type ShapeCacheStats { entries: u32; meshEntries: u32; bytes: u64; buildCount; hitCount }   // 供 stats 归集
fn CacheStats() -> ShapeCacheStats                             // [Any 只读]
```

- 错误码：零尺寸/NaN/参数非法 → 0x0007_0002 InvalidParam（DEBUG 告警）；CPU 块缺失/未保留 → 0x0007_0003 MeshDataMissing（A-ARB-6 方案 A 下运行期触达此路径 = 系统性不可行分支）；
- 线程约束：全部构建入口单线程（[Game]），无内部锁；ShapeRef 仅在 6 Jolt 叶集内传递（body_sync 消费），禁止传至 writeback/events/stats/facade。

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **缓存表**：key（ShapeDesc 归一化 key / MeshRef 身份 key——归一化算法为 §9-S2 权衡点）→ 缓存条目（JPH:: 形状 + 引用计数语义）；分配一律 Tag=Physics（MEM-R01）；
- **所有权**：缓存条目归本叶；ShapeRef 是缓存条目的借用句柄（非所有权）——条目生命周期 = 缓存驻留期（上限/逐出策略挂 P-ARB-1，不预设）；
- **生命周期**：缓存随进程存续至 ClearShapeCache；CPU 块仅在 BuildMeshShape 调用窗口内访问（构建完成即不再持有，A-ARB-6 方案 A 合规；方案 B 常驻豁免下同样不跨同步点缓存句柄——本叶侧统一保守执行，见 §9-S3）。

## 4. 关键时序流程

```
初始化：缓存表创建（随 InitWorld 之后，facade 序内）——空表
更新（S1 构建）：body_sync [S1] 调 BuildShape/BuildMeshShape
  ├─ 归一化 key 查缓存 → 命中返回（<50µs 预算）
  └─ 未命中 → 转换（Mesh: 读 CPU 块）→ 构建入缓存 → 返回（Mesh 首建 <5ms 预算）
加载期预建：A-ARB-6 方案 A 分支——运行期 Mesh 体构建系统性不可行
  → 预建清单（组件声明）在加载期同步点批量 BuildMeshShape 错峰
  → 运行期缺失触达 → MeshDataMissing → 调用方（body_sync）决策预建补跑或 Failed
  A-ARB-6 方案 B 分支——常驻豁免 → 运行期构建可行（语义仍挂 P-ARB-1 不预设）
异步：当前口径无异步构建（P-ARB-1 候选②后台 Job 惰建若采纳，将引入构建完成前体挂起语义——见 §9-S1，本版不实现）
销毁：facade THR-R09 → ClearShapeCache
```

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 非法 Shape（零尺寸/NaN/越界参数） | 拒绝 + InvalidParam + DEBUG 告警 | 调用方（body_sync）→ 该实体无物理体，组件保留，不崩溃 |
| PhysicsMesh 数据缺失（Asset Failed/未保留） | MeshDataMissing + Warn 计数 | 触发 Asset 重载后下一同步点重建；连续失败 → 面板红色（诊断链路经 stats/Editor） |
| 构建失败（Jolt 内部错误） | 转 Result 路径（Jolt API 层错误不出本叶） | 同上跳过语义 |
| CPU 块访问窗口外触达 | 禁止（特化禁令）——返回 MeshDataMissing 而非悬垂访问 | A-ARB-6 方案 A 下为正常拒绝路径 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| Mesh 形状首建 | <5ms | 父详设 §6（P-ARB-1 关联） |
| 缓存命中返回 | <50µs | 父详设 §6 |
| 体创建整体 | O(形状复杂度) | 父详设 §6 |
| 缓存内存 | 并入 Physics 线程 ≤32MB 预算（Tag=Physics） | world 叶观测归集 |

- 热点：归一化 key 计算、缓存查找（要求 O(1) 哈希）；风险：关卡加载形状构建风暴（候选缓解：加载期错峰预建——P-ARB-1 候选）；
- 压测：Mesh 首建/缓存命中预算进 M5 回归基准；构建风暴场景（批量 500 Mesh 体）单帧 S1 份额不超 PERF-R02。

## 7. 序列化/持久化规则

不适用——形状构建结果为进程内缓存，无持久化承诺（父详设 §7）；ShapeDesc 本身经组件 Payload 随 Scene 0x0003 schema 序列化（contracts 布局约定）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 五类形状转换 golden 对账（vs Jolt 直接调用）；缓存命中/未命中路径 |
| 边界 | 零尺寸/极小尺寸/NaN 参数拒绝矩阵；layer 越界；缓存上限边界（若采纳上限，P-ARB-1）；同 key 重复构建幂等 |
| 异常 | PhysicsMesh 缺失 → MeshDataMissing；重载后重建成功；非法 Shape 后组件保留验证（联动 body_sync） |
| 并发 | 本叶单线程契约验证（构建入口禁并发调用断言）；[Any] 只读 PeekCache/CacheStats 与 [Game] 构建并发读安全 |
| 合规 | `JPH::` 不出叶扫描；Asset 句柄不跨同步点扫描（特化禁令）；Passport 禁出叶扫描（持有者名单对账 engine_rules.yaml DEP-R06 注记） |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **通行证注记（工单包⑩ · world W-2 已决议·路线②，2026-11-28）**：本叶经 world 唯一签发的 JoltPassport 持有受限引用，**Passport 禁出叶**；本叶在 6 白名单持有者名单内（名单登记于 `rules/engine_rules.yaml` DEP-R06 注记，机读核对：JPH:: 符号扫描限 6 白名单叶 + Passport 持有者名单核对）。

> **放行标注（批次 2 叶子评审 · LEAF-BATCH2-RELEASE，2026-11-28，对标放行·推荐结论留档可人工改判）**：P-ARB-1 已放行——**收敛不预设**（①②③候选保留随 M5 实测收敛；UE 口径 bAsyncCook 后台异步 cook 与 THR-R06/Job 通道兼容）；A-ARB-6 已放行（方案 B=CPU mesh 常驻，走 MEM-R03 例外清单既有机制，非宪法修订）——本叶方案 A/B 双分支语义维持，S-1~S-5 取舍随联测收敛。

| # | 决策点 | 候选方案 | 联动标注 |
|---|---|---|---|
| S-1 | **P-ARB-1 主项：构建时机** | ①同步点急建（现状口径）②加载期急建+清单预建 ③后台 Job 惰建（引入体挂起/形状未就绪语义，牵动 body_sync/stepper） | 联动 A-ARB-6/工单③；body_sync 消费面（**跨叶联动**） |
| S-2 | 归一化 key 设计 | ①逐字段数值哈希 ②ShapeDesc 规范化序列化字节哈希 | 影响缓存命中率与 contracts 布局承诺（**跨叶联动**） |
| S-3 | 缓存上限与逐出 | ①无上限（现状，受 ≤32MB 全局预算约束）②LRU 容量封顶 ③Mesh 专用上限 | P-ARB-1 组成部分；world 内存观测归集（**跨叶联动**） |
| S-4 | CPU 块访问窗口策略（方案 B 分支） | ①统一保守：方案 B 下同样不跨同步点持有（当前口径）②方案 B 放宽允许句柄常驻 | 随 A-ARB-6 裁决联动（**跨叶/跨模块联动**） |
| S-5 | Convex/Mesh 构建参数透传面 | ①透传配置结构（父详设 §1.2 裁剪口径）②引擎内置合理默认 + 少量旋钮 | 单叶内权衡，v1-evolving 档位 |
