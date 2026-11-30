# ECS-9 系统调度器（scheduler）详细设计

> 文档版本：v1.1（2026-11-28 批次 2 叶子评审 W2 口径回填）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：docs/ecs_module_detailed_design.md v1.1（映射小节：§2.5 全部（SystemDesc/RegisterSystem/RunSystems/SystemStage/执行策略）、§4.2 RunSystems 调用点、§6 RunSystems 开销预算行、§8 调度类测试行）
> 拆分文档：docs/ecs/split_L1.md——对应 §3 ECS-9、§4 上层（依赖 ECS-8 单向消费 + ECS-6 + 契约头 SystemStage）、§5 统一禁令+特化
> 行数预算：业务 C++ **≤500**（拆分预估 ~240：注册表/阶段分组 ~90 + RunSystems 执行编排 ~90 + 随机顺序/开销守卫 ~60）
> 拓扑位置：{ECS-2,3,4} → ECS-5 → ECS-6 → {ECS-7,8} → **ECS-9** → ECS-10 → ECS-1；依赖 ECS-8（校验结论，**单向消费**）、ECS-6（系统查询视图获取）+ 契约头；下游：ECS-10（观测）、ECS-1（门面转发）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| D1 | 首次产出 | 待 guardian 评审 |
| 回填 | 已放行注记 | 批次 2 叶子评审 UE 对标（2026-11-28）：W2 落定——本叶注册链的 SystemDecl 为**权威读写集声明源**、ECS-6 QueryDesc 消费派生（UE Mass FMassProcessor 声明源同构），与 ECS-6（F6-5）/ECS-8（F8-4）三叶口径同步，见 §2.1/§4.1 标注 |

---

## 1. 模块定位与边界

### 1.1 单一职责
系统注册与执行编排：RegisterSystem（[Game] 初始化期）、RunSystems(World&, stage) 按 SystemStage 三阶段执行、组内 order 排序、消费 ECS-8 串行化结论、调度开销 ≤10µs/帧（O(系统数)）。

### 1.2 明确不做什么
- 不做读写集校验（ECS-8，单向消费结论——9→8 单向，校验器纯"声明→结论"、不持执行状态，反向不感知本叶时序）；
- 不做并行调度实现（M2 按序串行；并行 = M8 项，接口不变——债务 07 D1）；
- 不做帧节拍（RunSystems 调用点由 App 驱动）；不做 System::Update 内部逻辑（领域模块）；
- 不执行 System 读写集审计（义务①数据来源关联本叶注册表，登记于父详设 §4.2，审计执行不在本模块）；
- **预留块（不设独立叶子，不预支结构）**：E-ARB-3（并行调度启用时机与 DEBUG 随机顺序常开策略）为内部演进块（split §1.3）。

### 1.3 依赖与禁令
- **依赖**：ECS-8（校验结论单向消费）、ECS-6（QueryView 获取）、契约头 ecs_public_types.h（src/ecs/，维护责任 ECS-1——契约头消费，非依赖 ECS-1 叶）；Core；
- **统一禁止清单（全叶）**：banned_edges 七模块（X02）；越层概念；**std::thread/系统内开线程**（THR-R06 符号扫描禁令）；直接 malloc/free（MEM-R01）；稳态零堆分配（MEM-R05：执行序/注册表池化复用）；internal 档外泄（API-R02）；
- **本叶特化（E-ARB-5/THR-R02 v2 内化）**：**禁止绕过 ECS-8 直接执行未校验的系统集**（ECS-R05 强保证——v1.2 口径：启动校验覆盖声明层，访问级一致性由声明派生 QueryView 受限访问面 + DEBUG ObserveRwsetAccess 承接，ECS-8 §2.6）；**禁止修改 QueryDesc/读写集声明**（只消费）；**禁止自行决定并行化开关**（E-ARB-3 未决，接口不变原则）；M8 并行写执行路径仅可经 ECS-8 升级后的校验结论驱动（义务②在 ECS-8，本叶不改写声明、只消费新结论）。

---

## 2. 对外公开 API 契约

> 线程标注 THR-R02 v2：RegisterSystem [Game] 初始化期；RunSystems [Game]（帧内由 App 驱动）；Update 回调内组件值按已声明读写集可并行写（M8 授权语义，v1 串行实现下自然成立）。

### 2.1 注册（v1-frozen 语义）
```
type SystemDesc {
  name: string_view                    // 唯一；重复 → Result 失败（错误归段见 §9-4）
  query: QueryId                       // ECS-6 注册的查询【过滤语义经 QueryId 关联（with/without
                                       //  为 ECS-6 权威）】
  decl: SystemDecl                     // 【W2 已放行（2026-11-28 批次 2 叶子评审）：权威读写集声明源
                                       //  （read/write/singletonRead/singletonWrite）——UE Mass
                                       //  FMassProcessor 声明源同构；注册链持有权威副本，
                                       //  ECS-6 QueryDesc.read/write 与 ECS-8 校验输入均为其
                                       //  派生/直传，本叶不改写声明（只消费禁令不变）】
  order: u16                           // 同组内排序
  fn Update(World&, QueryView, const FrameTime&)   // [Game]；领域模块提供，本叶只保存与调用
}
fn RegisterSystem(SystemDesc) -> SystemId         // [Game] 初始化期
```

### 2.2 执行（v1-frozen 语义 / 实现 evolving）
```
fn RunSystems(World&, stage: SystemStage) -> void    // [Game]；每帧由 App 驱动
enum SystemStage { PrePhysics, PostPhysics, PreRender }   // 帧内三阶段，v1-frozen；
                                     // 类型物理落点=契约头（ECS-1 维护），语义唯一归属本叶（guardian 意见 1 口径）
```

### 2.3 执行策略（父 §2.5，v1）
- 初始化期一次性消费 ECS-8 ValidationReport.serialGroups 建执行序（消费形态见 §9-2）；写冲突系统串行执行（读写集闭包相交即串行）；当前实现 = 按序串行，并行为 M8 项；
- DEBUG 随机执行顺序：暴露读写集竞争（配合 ECS-8 ObserveRwsetAccess 观测面）——E-ARB-3 内部演进块；
- 调度开销 ≤10µs/帧（O(系统数)）。

### 2.4 ABI 稳定标记
| 接口组 | 档位 |
|---|---|
| SystemStage、RegisterSystem/RunSystems 语义、串行化消费原则 | v1-frozen |
| 执行序实现、DEBUG 随机顺序策略、E-ARB-3 相关开关 | v1-evolving（接口不变原则） |
| SystemDesc.decl 字段（W2 权威声明源落位） | 签名级登记（2026-11-28 批次 2 回填；随 RegisterSystem v1-frozen 语义，字段集演进 v1-evolving） |

---

## 3. 数据模型与所有权
- 系统注册表：SystemId → SystemDesc（含 Update 回调指针——**本叶是全模块唯一持有系统函数指针的叶子**，ECS-8 硬约束的镜像；含 decl 权威声明副本——W2 口径下本注册链为声明源宿主）；阶段 → 系统 ID 有序列表；
- 执行序：由 ValidationReport 结论 + 组内 order 派生的固化序列（池化缓冲，Tag=ECS）；
- 所有权：注册表/执行序/decl 权威副本归 World（稳态零堆分配）；Update 回调指针归注册方（领域模块）生命周期承诺（进程级，与 ECS-3 钩子承诺同口径）；
- 指针/引用约束：RunSystems 传入 World 引用仅限单次调用期；QueryView 有效窗口遵循 ECS-6/ECS-7 同步点契约；DEBUG 观测插桩点向 ECS-8 ObserveRwsetAccess 就地传入 decl 只读引用（不产生 ECS-8 侧持有，W2 口径）。

## 4. 关键时序流程

### 4.1 初始化（[Game]，ECS-1 装配段）
各模块 RegisterSystem（**SystemDecl 权威声明随 SystemDesc 落注册链，W2 口径**）→ 收集 SystemDecl 交 ECS-8 校验（声明源直传）→ 失败 = 启动失败（0003）→ 成功：按 serialGroups + order 固化执行序（分阶段索引）；QueryDesc 读写集派生副本与权威源的一致性由注册链保证（ECS-6 侧为消费派生）。

### 4.2 每帧（父 §4.2 调用点）
```
App 驱动：S1 flush（ECS-7）→ RunSystems(PrePhysics) → Physics 步进 → RunSystems(PostPhysics)
        → S2 flush → RunSystems(PreRender)
RunSystems 内部：取阶段索引 → 按固化执行序逐系统：获取 QueryView（ECS-6）→ 调 Update → 下一个
DEBUG：随机化同组内顺序（暴露竞争，E-ARB-3 演进块）；
       观测插桩点经权威 decl 就地传参调用 ECS-8 ObserveRwsetAccess（W2 口径，副本不落 ECS-8）
```

### 4.3 M8 演进时序（实施期）
ECS-8 ValidateParallelWrite 上线 → 本叶消费新结论构建并行批次 → Update 回调内组件值按声明读写集并行写（THR-R02 v2 授权）；接口不变（债务 07 D1）；ECS-R04 同步点语义与 THR-R03 关联证据重新证明（父 §4.2 义务③，非本叶单方义务）。

### 4.4 销毁
拒绝新系统执行（父 §4.4 由 ECS-1 编排、本叶置拒绝标志）→ 注册表清空 → 池归还。

## 5. 异常与失败路径
| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 注册重名系统 | Result 失败（启动期） | 工程错误，不降级 |
| 未校验系统集执行请求 | 拒绝（ECS-R05 强保证，无旁路） | — |
| Shutdown 后 RunSystems | 空操作 + Warn（拒绝新执行） | — |
| DEBUG 随机顺序下竞争暴露 | 断言 + ECS-8 观测计数（父 §2.5） | 不静默 |
| Update 内抛出异常（桌面异常构建） | 进程级不隔离（同进程方案，模块级已知风险） | — |

## 6. 性能预算
| 项 | 预算 | 复杂度 |
|---|---|---|
| RunSystems 调度开销 | **<10µs/帧**（O(系统数)，父 §6） | O(系统数) |
| RegisterSystem | 初始化期一次性 | O(系统数) 查重 |
| 执行序固化 | 初始化期一次性 | O(系统数) |

**热点**：无帧内计算热点（开销为编排常量）。**风险点**：固化执行序与 DEBUG 随机顺序的切换成本（仅 DEBUG）；M8 并行批次的构建开销（实施期）。

**压测指标**（父 §6）：10 万实体 × 3 系统 full tick <8ms（含系统执行本体，调度开销占比 <10µs）；写冲突串行序正确性。

## 7. 序列化/持久化规则
不落盘。系统注册为进程级运行期状态；执行序为派生数据（可由校验结论重建）；无持久化义务。

## 8. 单元测试清单
| 类别 | 用例 |
|---|---|
| 正常 | SystemStage 分组执行顺序（父 §8）；组内 order 排序；串行组结论 → 执行序映射正确 |
| 调度 | **声明层违规捕获入口**（配合 ECS-8 注入错误系统，父 §8 行——v1.2 口径：访问级漏声明启动期不可见，由受限访问接口 + DEBUG 观测承接，ECS-8 §2.6）；写冲突串行序（相交系统不并发执行） |
| 边界 | 零系统阶段；全互斥大串行组；order 相同的稳定序；注册表上限 |
| 异常 | 未校验系统集执行拒绝；Shutdown 后 RunSystems 拒绝；重名注册失败 |
| 并发 | RunSystems [Game] 独占断言；系统内开线程扫描（THR-R06 零命中） |
| 合规 | 9→8 单向性扫描（本叶不向 ECS-8 回调/写状态）；无 QueryDesc 改写路径扫描；E-ARB-3 无自行并行开关扫描；**decl 权威声明与 QueryDesc 派生副本一致性用例（W2 口径，与 ECS-6 联测）** |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

| # | 决策点 | 候选 | 跨叶联动 |
|---|---|---|---|
| F9-1 | **E-ARB-3**（挂起仲裁） | DEBUG 随机顺序常开 vs RELEASE 构建选项；M8 前决定 | 本叶内部演进块；与 ECS-8 观测面口径相关（弱联动）；**挂起仲裁，本版不触碰** |
| F9-2 | 串行组结论消费形态 | 初始化期固化执行序（当前）vs 每帧重读结论 | **跨叶（强联动）**：ECS-8 输出格式（F8-2）——建议合并单工单；**未落定，维持待权衡** |
| F9-3 | 阶段间 barrier 归属 | S1/S2 flush 由 App 显式驱动（当前，父 §4.2）vs RunSystems 内隐含 flush | **跨叶（强联动）**：ECS-7 同步点契约（v1-frozen，变更代价高）——建议合并单工单明确归属；**未落定，维持待权衡** |
| F9-4 | SystemId/name 冲突错误归段 | Core 通用段 0x0001 vs ECS 段扩充 | **跨叶**：ECS-1 错误码总表（F2-2 合并候选）；**未落定，维持待权衡** |
| F9-5 | 系统运行期动态增删 | v1 仅初始化期（当前）vs 预留热插拔 | 接口面代价 vs 场景需求；M8 前不立项；**未落定，维持待权衡** |
