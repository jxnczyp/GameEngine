# Scene 叶子详设：S-5b 序列化编排/迁移/快照（level_ops）

> 文档版本：v1.1（2026-11-28，module-designer 首版产出；v1.1 = 批次 2 叶子评审 UE 对标放行项回填）　评审状态：**评审通过（批次 2 叶子评审，2026-11-28）**（叶子精细设计闸门）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 上位文档：`docs/scene_module_detailed_design.md` v1.2 §2.4（四 API）、§4.1（钩子归属口径登记侧）、§4.4（迁移器注册表保留）、§5（版本不匹配/钩子缺失/Restore 失败行）、§6（往返预算）、§7 全部、§8（迁移链 v1→v3 等用例）
> 拆分文档：`docs/scene/split_L1.md` §3 S-5b 行（**解码 IR 唯一定义点**）、§4 依赖子图（拓扑序第 2 位）、§5 特化禁令；§8 移交说明第 3 条（Asset 侧对齐基准唯一消费点）
> 叶子标记：S-5b【叶子，停止拆分】· 预估业务 C++ ≈280 行（**≤500 达标**）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 评审（无历史轮次） |
| R1 | 通过（批次 2 叶子评审，2026-11-28） | 63 叶全通过；本叶放行结论与倾向值回填见 §9 对应项（推荐结论留档可人工改判，LEAF-BATCH2-RELEASE 复用口径）；S-5b-ARB-4 经 UE 对标落定方案 A（回填见 §1.2/§2/§9） |

---

## 1. 模块定位与边界

### 1.1 单一职责
序列化的**实体级编排者**：SerializeLevel/DeserializeLevel 实体遍历与 ComponentSerializerHooks 分发、迁移器注册表与链式迁移执行、解码 IR 唯一定义点、Play 快照（SnapshotWorld/RestoreWorld）事务载体。

### 1.2 明确不做什么
- 不做文本/二进制字节级编解码（S-5a，经 Reader/Writer 接口单向消费）；
- 不做实例化执行（S-2——但 DeserializeLevel 的实体构建经钩子直接写入 CommandBuffer，与 S-2 的 InstantiateLevel **共享同一钩子分发实现单元**（S-5b-ARB-4 已放行落定，见 §2 注记/§9）；**禁 S-5b→S-2 反向出边**——本叶保持"无任何向下游出边"的不变量）；
- 不做事务状态机（S-4）；
- 不设迁移器注册表之外的任何序列化注册表（组件 serializer 钩子归 ECS 注册表——详设 §4.1 口径）；
- 不理解组件字段语义（一切经钩子通用读写）；
- 不对 Physics/Renderer 组件特判（"物理与渲染态不快照"以 serializableSet 声明实现，不按模块分支）。

### 1.3 依赖边界
- **允许依赖**：模块内 S-5a（Reader/Writer/NodeTree 接口，单向）；模块级 ECS（World 遍历/CommandBuffer/serializer 钩子/§4.3 事务级回滚）、Core（Result/arena——序列化经调用方 arena，MEM-R05）、Math（POD 块拷贝口径引用）；
- **禁止依赖**：Renderer/RAHI/Physics/Editor/App 一切符号（X08 同上）；**Asset 全部符号**（版本头校验失败码复用 0x0005_0003 为错误码复用声明，不产生 Asset 调用依赖）；跳过钩子直读组件布局。

---

## 2. 对外公开 API 契约

> 线程标注：全部 [Game]（结构变更经 CommandBuffer，ECS-R04）。迁移器注册 [Game] 初始化期。
> ABI 档位：四 API 签名 **v1-frozen**（详设 §2.6 序列化 API 签名行）；RegisterMigrator 签名 **v1-evolving**（与 Asset §2.9 双模块一致命名/签名，随迁移器实现落地评估升档——对齐 Asset ABI 总表同口径）；**解码 IR（LevelIR）= 本叶契约头唯一定义点，v1-evolving（演进须联动 S-2 消费面评审）**。

```
fn SerializeLevel(Entity rootScope, Writer&, FormatKind) -> Result<void>       // [Game]；实体遍历→钩子→S-5a 写出
fn DeserializeLevel(Reader&, CommandBuffer&) -> Result<u32>                    // [Game]；解码→迁移→钩子写入；
                                                                               //  返回实体数
fn SnapshotWorld(span<ComponentId> serializableSet, BinaryWriter&) -> Result<void>
                                                                               // [Game]；声明式集合，非模块特判
fn RestoreWorld(BinaryReader&) -> Result<void>                                 // [Game]；单 CommandBuffer flush
                                                                               //  原子事务（唯一路径）
fn RegisterMigrator(schemaId, fromVer, toVer, fn) -> Result<void>              // [Game] 初始化期；
                                                                               //  命名/签名与 Asset §2.9 双模块一致
// 解码 IR 唯一定义点（契约头 scene_level_ir.h；S-2 仅消费类型，无行为语义——split_L1 §7 越界提示）
type LevelIR { schemaId; version; 实体表; 组件块序列 }                          // v1-evolving；arena 承载
```

- **错误码**：全部引用 `scene_errors.h` 模块级契约头（唯一定义点，本叶维护注册侧引用、不私增编号）：0x0008_0003 MigratorMissing（链缺失/中断，含跳级缺中间级/末级缺）；版本头校验失败 → 复用 Asset 段 0x0005_0003 VersionMismatch（.kbin 与运行时资源格式同源——复用声明，非依赖）。迁移执行失败的失败码口径见 §9（不单方私增编号）。
- **约束**：签名级契约无实现体；RegisterMigrator 仅初始化期合法（加载时自动执行链式迁移 vN→vN+1→…→vCurrent，逐级不跳步）。
- **共享分发器落定注记（S-5b-ARB-4，UE 对标放行 16 单⑬，2026-11-28）**：DeserializeLevel 与 S-2 InstantiateLevel 的钩子分发共用同一实现单元；**共享实现单元唯一归属本叶（无出边侧）**；S-2 经既有 S-2→S-5b 单向边消费（消费面由"仅 IR 类型头"扩展为"IR 类型头 + 钩子分发器实现单元"）；**禁 S-5b→S-2 反向出边**（split_L1 §4 无环声明与"本叶无向下游出边"不变量维持成立）；UE 共享实例化路径同构（UE Actor 实例化复用同一组件分发路径，无反向依赖）。共享面为模块内实现策略，不新增任何模块级出边。

---

## 3. 数据模型、所有权、生命周期、指针约束

| 项 | 规则 |
|---|---|
| LevelIR 所有权 | 归调用方 arena；DeserializeLevel 内部 IR 为栈上中间产物（解码→迁移→钩子写入后即弃） |
| 迁移器注册表 | Scene 自有、**进程级存续**（详设 §4.4：关停后保留）；本叶唯一注册表；禁第二注册表 |
| serializer 钩子 | 归 ECS 组件注册表（详设 §4.1）；本叶仅分发调用，不缓存钩子函数指针以外的任何组件内部指针 |
| 指针/引用约束 | 禁止缓存 Entity/组件指针（仅句柄）；钩子分发期间持有的组件写入视图有效期=单实体单组件处理窗内 |
| 生命周期 | DeserializeLevel→IR 生命周期短于调用；Snapshot 产物为内存 BinaryWriter（非持久化，不承诺跨版本） |

---

## 4. 关键时序流程

- **初始化**：App 装配期经 S-6 桥接调用 RegisterMigrator（各格式版本迁移器注册；[Game] 初始化期）；迁移器注册表随进程存续；
- **DeserializeLevel 时序**：Reader → S-5a ReadSchemaVersionHeader → 版本头校验（不匹配 → 0x0005_0003）→ 迁移链自动执行（缺级 → MigratorMissing）→ S-5a 解码为 LevelIR → 逐实体逐组件经共享钩子分发器（S-5b-ARB-4 落定，S-2 同源消费）写入 CommandBuffer → 返回实体数；
- **SerializeLevel 时序**：rootScope 子树遍历（经 S-1 层级结构只读访问）→ 逐组件钩子读出 → S-5a EncodeText/EncodeBinary 写出；
- **异步语义**：本叶自身无异步编排（loader 钩子在 Asset IO 线程执行的并发约束见 §8）；Play 快照 Restore = 单 CommandBuffer flush 原子事务，**复用 ECS §4.3 事务级回滚载体**（不自建快照回滚机制）；
- **销毁**：迁移器注册表保留（进程级）；其余无状态。

---

## 5. 异常失败路径与降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 版本头校验失败 | Result{0x0005_0003 VersionMismatch 复用} | 提示编辑器重存（开发期）；迁移链完整时该路径不可达（CI 校验迁移链闭合） |
| 迁移链缺失/中断（跳级缺中间级/末级缺） | Result{0x0008_0003 MigratorMissing} | 不静默跳过、不回退为未迁移装载 |
| 迁移链完整但执行失败（结构校验不通过/变换非法） | 失败路径显式可查（原因链保留最深失败）；失败码编号口径见 §9 S-5b-ARB-1 放行结论 | 同上 |
| serializer 钩子缺失（未注册组件） | 字段跳过 + Warn 计数（不失败）——**丢数据显式化** | 面板列出未序列化组件清单；发布前 CI 校验全注册 |
| RestoreWorld 中途失败（OOM/结构非法） | 事务回滚至播放前状态（ECS §4.3 载体）+ 快照保留可重试 | 编辑器保持播放前状态（P1-5 用例） |
| 损坏输入（位翻转） | S-5a 显式失败透传，本叶不产出半截实体集 | — |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 复杂度 |
|---|---|---|
| 序列化往返 | 1 万实体保存+加载 <20ms（详设 §6；编解码份额划分见 S-5a §9 联动） | O(实体数×组件数) |
| 迁移链执行 | 单级迁移 O(数据量)；链长 = 版本差 | 加载期一次性 |
| 分配 | 序列化临时经**调用方 arena**（稳态 0 通用堆分配，MEM-R05/X11） | — |
| Restore 原子事务 | 不受帧预算约束（低频事务豁免口径，05 §4——最终口径随 E-ARB-2 裁决，非本叶发起） | — |
| 热点 | 逐实体钩子分发、子树遍历 | 钩子调用为外部契约，本叶摊薄分发开销 |

**压测验收**：v1→v3 合成迁移链用例（§8）；往返 diff 为空进回归基准；RestoreWorld OOM 注入回滚；未注册组件跳过告警计数准确。

---

## 7. 序列化/持久化规则

- schemaId=0x0003（Core §7 登记表），.kscene/.kprefab 文本 + .kbin 二进制共用 schema 与版本号；
- 版本兼容：字段只增不改位宽、废弃字段保留编号；主版本升级 = 迁移器链 v1→vN（本叶是 Scene 侧标准执行者；A-ARB-5 已决议方案 B——Asset 同样遵守统一迁移器规则，无可再生格式豁免，双模块同口径）；
- RegisterMigrator 口径（**与 Asset §2.9 逐条对齐，Scene 侧唯一对齐消费点**）：[Game] 初始化期；链式逐级执行不跳步；链缺失/中断 = MigratorMissing 显式终态，不静默降级、不回退为未迁移装载；
- Play 快照为**非持久化产物**（内存 BinaryWriter），不承诺跨版本兼容——禁跨版本承诺（split_L1 特化禁令）；
- 文本格式规则的字节级落实归 S-5a（见该叶 §7）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | **v1→v3 合成迁移链用例（Asset §8 同口径）**：① 多级链逐级执行不跳步（v1→v2→v3）且整链幂等（同一 v1 输入重复应用整链结果不变；重复加载同 Record 不二次迁移）；② Serialize/Deserialize 双格式往返（编解码细节归 S-5a 用例）；③ Guid 文本引用经钩子分发往返；④ Math POD 块拷贝位精确（经分发链） |
| 边界 | serializableSet 为空集（全跳过 + 全量告警清单）；rootScope 非根实体（子树限定）；版本号相等（零迁移直通）；迁移器重复注册同 (fromVer,toVer) 的拒绝语义 |
| 异常 | 链缺失（跳级缺中间级/末级缺）→ MigratorMissing；链完整执行失败注入（结构非法）→ 显式失败可查；未注册组件跳过 + Warn 计数；损坏 Level（位翻转）失败路径；**RestoreWorld 中途 OOM 注入 → 事务回滚至播放前状态（P1-5）**；快照还原对比全等；非序列化组件（如 Physics 体力值）不还原的声明验证 |
| 并发 | DeserializeLevel/loader 钩子在 [IO] 执行时与 [Game] World 遍历的隔离口径（钩子产物先入 arena，实体写入仅 [Game] CommandBuffer）；Restore 期间 QuerySceneStats（S-6）读一致性；迁移器注册表初始化期单线程断言 |
| CI 联动 | 迁移链闭合校验（全格式版本图无断链）——asset 侧对齐基准的 Scene 消费面（split_L1 §8.3） |

---

## 9. 待权衡候选方案清单

| # | 决策点 | 候选方案 | 联动 |
|---|---|---|---|
| S-5b-ARB-1 | 迁移执行失败的失败码编号：Scene 段是否增补 MigrationFailed 编号（对齐 Asset §2.9 双失败码 MigratorMissing/MigrationFailed 显式区分口径） | A=增补 0x0008_xxxx 新编号（走 §2.5 表 + ARB，不私增）；B=维持单编码 0x0008_0003 + 原因链区分 | **跨叶**：`scene_errors.h` 模块级契约头（S-6 维护）；Asset §2.9 对齐口径；本详设不单方落定。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（对齐 Asset §2.9 双失败码区分口径；编号增补仍走 scene_errors.h + 父详设 §2.5 表 + ARB 登记通道，不私增——推荐结论留档，可人工改判） |
| S-5b-ARB-2 | LevelIR 是否携带迁移元数据（迁移来源版本/链路记录，诊断用） | A=IR 头扩展；B=日志通道承载 | **跨叶**：S-2 消费面与 IR 契约头稳定性（split_L1 §7 越界提示：IR 膨胀出行为语义需回拆分层评审）。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=B**（日志通道承载——保持 IR 契约头最小稳定面，规避越界提示） |
| S-5b-ARB-3 | SnapshotWorld 的 serializableSet 缺省语义 | A=缺省=全已注册组件；B=显式必填 | **跨叶**：Editor Play-In-Editor 契约（Editor 详设 §2 快照先行时序的调用侧）。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（缺省=全已注册组件，匹配 Play 快照全量语义；空集显式传入仍为合法边界用例——推荐结论留档，可人工改判） |
| S-5b-ARB-4 | DeserializeLevel 与 S-2 实例化的钩子分发代码共享方式 | A=同一分发器（模块内共享实现单元）；B=各自实现（IR 路径独立） | **跨叶**：S-2 边界；纯模块内实现策略，低优先级；若选 A 需确认不构成 S-5b→S-2 反向出边（保持 S-5b 无向下游出边的不变量）。**已放行落定（UE 对标放行 16 单⑬，2026-11-28）：方案 A 共享分发器**——共享实现单元置于无出边侧（本叶），S-2 单向消费（经既有 S-2→S-5b 边，消费面扩展见 §2 注记），禁 S-5b→S-2 反向出边，UE 共享实例化路径同构；instantiate 叶相应节已同步回填；split_L1 §4 无环声明维持成立（推荐结论留档，可人工改判） |
