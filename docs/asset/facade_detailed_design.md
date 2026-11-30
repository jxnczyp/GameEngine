# Asset 叶子详设：AS-11 模块门面（facade）

> 文档版本：v1.2（2026-11-29 架构收口修订批：§4 关停段对齐跨模块 GPU 关停统一时序——新增 PreShutdownQuiesce 预关停段（Asset 自有 GPU 资产退役上移至设备有效窗口），取代 v1.1"GPU 侧步骤归 Renderer 关停段句柄归还链"表述，权威节 = renderer/lifecycle §4.5；**用户直接授权修订批，待 guardian 事后复核**；v1.1 = 2026-11-29 签名级修订 W-1/W-3 闭合）　评审状态：**评审通过+冻结落卷（2026-11-29，批次 3）**
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 W-A1/W-A2 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> 上位文档：[asset_module_detailed_design.md](../asset_module_detailed_design.md) v1.3 §2 全部（对外 API 契约 + §2.8 ABI 总表模块级登记位——**v1-frozen 签名逐字收口**）、§4.1/§4.4（Init/Shutdown 编排）、§5 全表分流入口、§6（AssetStats 数据源/注册表常驻对账）、§8 合规行（banned_edges 扫描/白名单核对——扫描口径在本叶登记）、§7 错误码段对齐（0x0005_xxxx → Core §7 错误码登记表）· 拆分：[split_L1.md](split_L1.md) §3 AS-11 行 + §4 契约面归属总表
> 宪法锚点：ASSET-R01~R06 全段（被依赖面枢纽义务——10 模块消费、唯一声明点收口）· DEP-R08（扫描口径登记位）· API-R01~R04/R06 · THR-R03/R09 · **仲裁锚点：ST-ARB-4 路线 A（Erased 族 = v1-evolving 只增通道，提交分派归本叶，管线语义零改动；工单包 ⑪~⑲，2026-11-29）**
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈420 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（含 v1-frozen 签名逐字比对闸门项） |
| W 批次 | 签名级修订闭合（编码前） | W-1：§2.1 标题 RegisterResourceType/RegisterMigrator 改标 v1-evolving（与 ABI 表一致）+ SubmitRefDeltas 档位与 split_L1 §4 统一（= v1-frozen）+ §8 v1-frozen 签名计数 15→12 更正；W-3：§4 关停段 RAHI FlushIdle 标注"（Renderer 关停段步骤，本叶不直接调用，仅编排顺序引用）" |
| W-A1 决议回填 | 已决议（2026-11-29，人工仲裁） | W-A1 = 方案 A：SubmitRefDeltas 档位终态落定 **v1-frozen**（split_L1 §4 口径），父详设 §2.8 同步修订项经本决议闭环；本叶 §1.2/§2.1/§2.3 保留【W-1】历史标注并追加【W-A1 终态】注记；归档 docs/arbitration_records/BATCH3-WA-EDGZ-20261129.md |

---

## 1. 模块定位与边界

### 1.1 单一职责
Asset 模块**对外唯一声明点**与生命周期编排：Init/Shutdown 编排、全部对外 API 契约头（v1-frozen 加载面 + ST-ARB-4 Erased 族/LoadChunked v1-evolving 只增通道的分派）、LoadSync 白名单登记核对、错误码段契约头维护、QueryAssetStats 观测聚合、内置资源类型注册编排。

### 1.2 做什么 / 不做什么
- **做**：
  - **Init 编排**（详设 §4.1：IO 线程池启动 → 类型注册编排 → GUID 注册表扫描，预算 <50ms——类型注册编排 = 将 AS-6 loader/AS-5 gpuAssembler/AS-4 evictor 钩子桥入 RegisterResourceType 落库 AS-2；**接受外部（Scene S-6）RegisterResourceType 调用面**）；
  - **Shutdown 编排**（详设 §4.4：CPU 残余释放 + IO 线程关闭 + 统计复核；GPU 侧步骤归 Renderer 关停段，**禁止 DestroyDevice 之后触碰 RAHI**——THRA-R09 衔接口径原样保留）；
  - **对外 API 签名唯一定义点**（`asset.h`：Load/GetLoadState/GetFailure/SetPinned/Unload/LoadSync/Warmup/Retain/Release/QueryResidency/SubmitRefDeltas/EnableHotReload/QueryAssetStats/RegisterResourceType/RegisterMigrator——**v1-frozen 签名（12 项）逐字对齐详设 §2/split_L1 §4；QueryAssetStats/RegisterResourceType/RegisterMigrator = v1-evolving（§2.3/§2.1 标题注记）【W-1 修订；W-A1 终态：v1-frozen 已落定（2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md），父详设 §2.8 同步修订闭环】**）；
  - **Erased 族分派**（LoadErased/LoadChunked 提交面：经 AS-2 类型注册表分派重入 AS-3 管线；GetLoadStateErased/GetFailureErased/UnloadErased 薄转发；Guid 未登记 → 0x0005_0001 NotFound）；
  - LoadSync 白名单机读登记与违规核对（ASSET-R02）；
  - SetPinned 运行时 Unpin 恒返回 NotSupported + **编辑器专用解除接口注入点**（方向 = 编辑器经注入调用 Asset，本叶不反向调编辑器）；
  - QueryAssetStats 聚合（ioBytesQueued/装配耗时/重载计数/失败分列——PERF-R04/ASSET-R06 红线数据源）；
  - 错误码段 0x0005_xxxx 契约头维护（编号与 Core §7 错误码登记表对齐，§7）。
- **不做**：任何管线执行/数据变换/IO（全部下发）、事件发布（AssetLoaded 归 AS-5/AssetReloaded 归 AS-8——本叶零直发）、业务状态存储（AS-2）、驱逐执行（AS-4）、解码/迁移/持久化实现（AS-6/AS-7/AS-9）、导入（AS-10）。

### 1.3 允许依赖
- 模块内：AS-2/AS-3/AS-4/AS-8/AS-9（编排面；**禁止直调 AS-5/AS-6/AS-7/AS-10**——分别经 AS-3 管线、Init 钩子桥接、AS-2 落库触达）；
- 模块级：Core（Result/FrameArena/事件总线头）、Profiler（统计打点可选边，DAG 合法边内）。

### 1.4 禁止依赖 / 禁止调用清单
- Renderer/ECS/Scene/Physics/Editor/App 一切符号（banned_edges；**注意：Asset 不允许调用 Renderer，SetPinned 编辑器解除为"编辑器经注入调用 Asset"，方向相反**）；
- Streaming 符号（依赖方向：Streaming→Asset 单向，Erased 族为 Streaming 提供面而非消费面）；
- RAHI 一切符号（Init/Shutdown 编排不得触碰 RAHI 设备面，详设 §4.4 口径）；
- 对外暴露任何叶私有头（跨模块 include 仅 `asset.h`/`asset_errors.h`/`asset_handle.h`/`asset_type_hooks.h`/`asset_guid.h`/`asset_formats.h` 契约头）；
- v1-frozen 签名改动（ST-ARB-4 口径：只增不改，破坏性变更走仲裁）；
- 事件直发（发布权归 AS-5/AS-8）；
- 被依赖面之外的业务决策（Pinned 拒绝执行/面板可视化在本叶执行面，判定数据归 AS-2/AS-4）。

---

## 2. 对外公开 API 契约

> 本叶 = 模块对外唯一声明点。`asset.h` 公共聚合头 + `asset_errors.h` 错误码契约头均在本叶维护。线程标注/ABI 档位逐字对齐详设 §2。

### 2.1 v1-frozen 加载面（详设 §2.1/§2.2/§2.4/§2.5/§2.6 逐字，签名只读；**RegisterResourceType/RegisterMigrator = v1-evolving**——与 §2.3 ABI 稳定标记/详设 §2.8 总表一致【W-1 修订；W-A1 终态：SubmitRefDeltas = v1-frozen 已落定，2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md】）

```
fn Load<T>(Guid, LoadFlags) -> AssetHandle<T>            // [Game]；立即返回，O(依赖图登记) <2µs；
                                                         //  重复加载 = 返回同一句柄（计数+1）
fn GetLoadState(AssetHandle<T>) -> LoadState             // [Any]；O(1)
fn GetFailure(AssetHandle<T>) -> FailureInfo             // [Any]；Failed 态可查（API-R04）
fn SetPinned(Guid, bool) -> ErrorCode                    // [Game]；ASSET-R03。运行时 Unpin(=false) 恒返回
                                                         //  0x0001_0007 NotSupported（运行时禁令）；
                                                         //  编辑器解除 Pinned 经服务注入的专用接口（注入点本叶）
fn Unload(AssetHandle<T>) -> ErrorCode                   // [Game]；引用计数-1，归零且非 Pinned → Evicting
fn LoadSync<T>(Guid) -> Result<T>                        // [Game]；【启动白名单专用】编译期登记调用点，
                                                         //  之外使用 = 违规（ASSET-R02，机读清单核对——本叶登记）
fn Warmup(span<Guid>) -> void                            // [Game]；低优先级批量预热；失败终态生成
                                                         //  Loading→Failed Record（可查），不计入告警面板
fn Retain(AssetHandle<T>) / fn Release(AssetHandle<T>)   // [Game]；程序显式 ±1
fn QueryResidency() -> ResidencyStats                    // [Any]；聚合源 = AS-4 LedgerSnapshot
fn SubmitRefDeltas(span<RefDelta>)                       // [Game]；同步点 S1/S2 前批量提交（详设 §2.5）；
                                                         //  档位 v1-frozen（split_L1 §4 口径——W-1 统一；
                                                         //  W-A1 已决议终态，2026-11-29，归档
                                                         //  BATCH3-WA-EDGZ-20261129.md）
fn EnableHotReload(span<path> watchRoots) -> ErrorCode   // [Game]（编辑器/开发构建）；落地归 AS-8
fn QueryAssetStats() -> AssetStats                       // [Any]；PERF-R04/ASSET-R06 红线数据源（v1-evolving，§2.3）
fn RegisterResourceType<T>(desc: ResourceTypeDesc) -> ResourceTypeId
                                                         // [Game]（初始化期）；落库归 AS-2；接受外部（Scene S-6）调用面；
                                                         //  **v1-evolving**（随 ResourceTypeDesc/Hook 结构档位，W-1 改标）
fn RegisterMigrator(schemaId, fromVer, toVer, fn)        // [Game]（初始化期）；签名与 Scene §7 一致；
                                                         //  落库/执行归 AS-7（§2.9，A-ARB-5 方案 B）；
                                                         //  **v1-evolving**（随迁移器实现落地评估升档，W-1 改标）
```

### 2.2 Erased 族 + LoadChunked 分派（v1-evolving 只增通道，ST-ARB-4 路线 A）

```
fn LoadErased(Guid, LoadFlags) -> Result<ErasedLoadHandle>       // [Game]；泛化异步提交——分派路径：
                                                                 //  AS-2 LookupTypeByGuid（未登记 → Err(0x0005_0001
                                                                 //  NotFound)；Null Guid 拒绝）→ AS-3 SubmitLoad
                                                                 //  重入类型化加载管线（依赖解析/解码/装配/迁移器链/
                                                                 //  RefDeltas 结算语义与 Load<T> 完全一致——零分叉）
fn GetLoadStateErased(ErasedLoadHandle) -> LoadState             // [Any]；薄转发：AS-2 ValidateErasedHandle →
                                                                 //  ReadLoadState；代际失效 → Unloaded 语义（票据无效）
fn GetFailureErased(ErasedLoadHandle) -> FailureInfo             // [Any]；薄转发 AS-2 ReadFailure
fn UnloadErased(ErasedLoadHandle) -> ErrorCode                   // [Game]；引用计数-1 语义同 Unload（薄转发）
fn LoadChunked(Guid, LoadFlags) -> Result<ErasedLoadHandle>      // [Game]；分块渐进提交——分派路径：
                                                                 //  AS-2 类型查（同上 NotFound 语义）→ AS-9 块索引
                                                                 //  可用性前置（ResolveBlockTable 路径由 AS-3 执行；
                                                                 //  非分块资产请求块表 → 0x0005_0009 NotChunked，
                                                                 //  W-A2 决议 A 落定占用，2026-11-29，归档
                                                                 //  BATCH3-WA-EDGZ-20261129.md）→
                                                                 //  AS-3 SubmitLoadChunked；渐进进度经
                                                                 //  GetLoadStateErased 轮询（零事件发布面）
```

- **泛化加载分流（ST-D-R2=A）**：AS-11 统一提交至 AS-3，后者按清单选择整读或渐进分块。
- **分派语义硬约束**：Erased 族为提交面泛化——管线语义零改动（详设 §2.2 回填注记）；Streaming 经此面派发（其 ItemRecord 持 ErasedLoadHandle）——**本面为 Streaming 的上游供给，Asset 禁止反向依赖 Streaming**。

### 2.3 AssetStats（v1-evolving，详设 §2.7 逐字）

```
type AssetStats { u64 ioBytesQueued; u32 ioQueueDepth; f64 mainThreadAssemblyMsLastFrame;
                  u32 reloadsThisSession; u32 failuresByCode[...] }
fn QueryAssetStats() -> AssetStats   // [Any]；聚合源：AS-3（io 面装配消息）/AS-5（装配耗时打点）/
                                     //  AS-8（reloads）/AS-2（失败分列——failure 码分列计数）
```

- **线程约束**：全部 [Any] 查询面为快照读（与 [Game] 并发一致性经各叶原子读面）；提交/注册面 [Game]；
- **ABI 稳定标记**（模块级 ABI 总表登记位；**【W-1 修订；W-A1 终态，2026-11-29】SubmitRefDeltas 档位以 split_L1 §4 契约面归属总表为准 = v1-frozen——已落定；详设 §2.8 对应行 v1-evolving 登记偏差已经 ARB 通道修正闭环（归档 BATCH3-WA-EDGZ-20261129.md）**）：Guid/AssetHandle/LoadFlags/LoadState/FailureInfo/Load/Unload/SetPinned/**SubmitRefDeltas**/LRU 语义/热重载语义 = **v1-frozen**；Erased 族 + LoadChunked = v1-evolving 只增通道（工单包 ⑪~⑲，2026-11-29）；ResourceTypeDesc/Hook 结构、ResidencyStats/AssetStats 字段、RegisterResourceType/RegisterMigrator 签名 + 0x0005_0007/0008 失败码 = v1-evolving（随迁移器实现落地评估升档）；IO 线程池实现/LRU 内部结构/导入缓存/解码器选型 = internal。

### 2.4 错误码契约头 `asset_errors.h`（0x0005_xxxx 段）

```
0x0005_0001 NotFound          // LoadErased/LoadChunked Guid 未登记；Null 拒绝同码
0x0005_0002 CorruptData       // hash/checksum 校验失败（AS-3/AS-9 分流）
0x0005_0003 VersionMismatch   // schemaId/version 不匹配（Scene 版本头校验复用本码声明——scene_errors.h 引用）
0x0005_0004 DependencyCycle   // 依赖环整链取消（ASSET-R04）
0x0005_0005 DecodeFailed      // 解码失败 + 原始错误上下文（API-R04）
0x0005_0006 UploadFailed      // 上传失败（RAHI OOM；归因边界见 RAHI §2.4）
0x0005_0007 MigratorMissing   // 迁移器链缺失（AS-7；v1-evolving）
0x0005_0008 MigrationFailed   // 链完整执行失败（AS-7；v1-evolving）
0x0005_0009 NotChunked        // 非分块资产请求块表/块表不可用（AS-9 ResolveBlockTable 具名失败上抛，
                              //  AS-3 LoadChunked 分流；【W-A2 决议 A，2026-11-29】经 ARB 通道落定占用，
                              //  与 Core §7 错误码登记表及 AS-9 §7 注记同源一致——归档
                              //  BATCH3-WA-EDGZ-20261129.md；方案 B（复用 0001 NotFound）否决留档）
    // 档位：0001~0006 随 v1-frozen 面冻结；0007/0008 随迁移器落地评估升档（§9 F-5）；
    //  0009 NotChunked 随 LoadChunked 只增通道登记占用（W-A2 决议 A 落定）；
    // 最终占用以 Core §7 错误码登记表为准（编号权对齐，本头为维护者非私增者——增补走父详设 + ARB）
```

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **自有数据**：模块生命周期位（Init/Shutdown 状态机）；LoadSync 白名单机读登记表（编译期登记的调用点清单——ASSET-R02 核对数据源）；编辑器 Unpin 注入接口槽（服务注入，API-R05 通道）；AssetStats 聚合缓存（当帧有效，§9 F-4）；错误码登记表镜像（与 Core §7 对齐核对位）；
- **所有权**：本叶**零业务状态所有权**（Record/Hook/账本/迁移器注册表归各 Owner 叶——AS-2/AS-4/AS-7）；注入接口槽生命周期 = Init 注入 → Shutdown 拆除；
- **生命周期**：Init 建立编排关系 / Shutdown 逆序拆除；Shutdown 后一切 API 拒绝（具名错误，Core 通用段 NotInitialized 语义）；
- **指针/引用约束**：仅持有各叶编排面接口引用与注入槽；禁缓存 Record/Hook/Manifest 指针（各叶 Owner 单点）；禁缓存注入服务内部指针（API-R01/R06 同口径）；跨模块仅暴露契约头（§1.4 清单）。

---

## 4. 关键时序流程

- **初始化（详设 §4.1，[Game]，预算 <50ms）**：
  1. `AssetInit(AssetConfig{ioThreadQuota（Core EngineConfig）, budgets（06 §2 表）, watchRoots})`；
  2. AS-3 PipelineStart（IO 线程池启动，本模块自有线程，C-ARB-6 当前表述）；
  3. 内置资源类型注册编排：AS-6 loader / AS-5 gpuAssembler / AS-4 evictor 钩子桥 → RegisterResourceType → AS-2 RegisterTypeStorage 落库（memoryBudgetShare 合计=1.0 校验，**0.0 分量合法**——T-1 表达位；失败 = 启动失败）；
  4. AS-7 内置迁移器落库（内置迁移器正式实现项）；
  5. AS-9 ScanGuidRegistry（开发期 .guid 元文件 / 发布期包清单——两形态）→ GuidIndex 装配 AS-2 注册表数据面；
  6. 返回 Result<void>（重复 Init 拒绝——AlreadyInitialized 语义）；
- **每帧更新**：无主动轮询（提交点消费由 AS-5 在 [Game 提交点] 驱动；观测面按需查询）；
- **异步语义**：全部异步经 AS-3 管线（ASSET-R02）；LoadSync 仅白名单路径（本叶核对）；
- **关停（v1.1 修订对齐 renderer/lifecycle §4.5「跨模块 GPU 关停统一时序」权威节，2026-11-29 收口修订；详设 §4.4，[Game]，THR-R09 资源段）**：
  - **预关停段（阶段 P，App 触发 `PreShutdownQuiesce`——本叶新增编排面，设备有效窗口内执行）**：停止新增请求（拒收态：新 Load/上传提交 → 具名拒绝）→ AS-3 PipelineDrainAndStop（未完成标 Cancelled；IO 线程 join 有界超时，join 成功 = 线程退出唯一证明，超时 → Fatal + 本段失败上报 → 进程级终止兜底，App §4.5——不继续后续步）→ 全部 Ready 资源 Unload 编排（AS-2 引用计数语义）→ 等待全部 Evicting 完成 → evictor 退役**自有** GPU 资产（销毁入 RAHI 帧尾安全队列，本叶不等待 GPU——排空归 Renderer 段 FlushIdle）；
  - **Asset 段（设备销毁后，纯 CPU 清理）**：RAHI 句柄统计归零校验顺序引用（执行点 = Renderer 段步 6，【W-3 修订】口径不变）→ AS-2 清 CPU 残余 + AS-4 账本对账复核 → 统计复核（AssetStats 终值快照）→ 桥接拆除；
  - **取代条款登记**：v1.0"GPU 侧步骤归 Renderer 关停段句柄归还链"表述废止——Asset 自有 GPU 资产退役由本叶在预关停段（设备有效期间）自行执行，不再寄宿 Renderer 段；生效口径 = renderer/lifecycle §4.5 v1.2；**禁止在 DestroyDevice 之后触碰 RAHI**（THRA-R09 衔接口径原样保留）。
- **Erased 分派时序**（§2.2）：见分派路径——Guid 查 → 分派重入 AS-3（零分叉）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Init 类型注册失败（重名/合计≠1.0/share 越界） | 具名失败 → 启动失败（编排终止） | 不降级（详设 §4.1 口径） |
| LoadErased/LoadChunked Guid 未登记 / Null | Err(0x0005_0001 NotFound) | 不静默返回空票据 |
| LoadSync 白名单外调用 | 违规具名失败 + 机读清单核对告警（ASSET-R02） | 开发构建阻断级告警流程 |
| SetPinned 运行时 Unpin(false) | 恒返回 0x0001_0007 NotSupported（运行时禁令） | 编辑器专用解除经注入点（方向相反，§1.4） |
| Warmup 失败 | Loading→Failed Record 生成（可查），**不计入 Failed 告警面板**（预热失败非用户路径） | — |
| Pinned 冲突执行面（预算满但全 Pinned） | 拒绝新 Pinned + 面板告警（判定数据归 AS-4 合格集，执行面本叶） | 不驱逐常驻资源（ASSET-R03） |
| 重复 Init / Shutdown 后调用 | 具名拒绝（AlreadyInitialized / NotInitialized，Core 通用段） | — |
| 注册表常驻对账超预算（>16MB @1 万条） | PERF-R04 告警流程（§6 数据源） | — |

- **降级策略**：本叶为分流入口（详设 §5 全表——各失败场景的第一接触面），处理原则 = 具名上抛/拒绝 + 分流到 Owner 叶执行；**本叶零静默降级、零兜底吞错**。

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| AssetInit | <50ms（详设 §4.1） | O(注册项数 + 扫描条目数) |
| Load/LoadErased 调用开销 | O(依赖图登记) <2µs（无 IO） | 详设 §6 |
| GetLoadState/GetLoadStateErased | O(1)（薄转发原子读） | 每帧 [Any] 高频路径 |
| QueryResidency/QueryAssetStats | O(类型数/聚合源读取)，零分配快照 | [Any] 低频 |
| 注册表常驻对账 | ≤16MB @1 万资源条目（Tag=Asset） | MEM-R05/R07；本叶为对账口径登记位 |

- **热点**：Load 分派查表、GetLoadState 转发（每帧路径）；
- **压测指标**：§6 压测四项进回归基准（详设 §6——本叶为数据源聚合 + 回归登记位）；1GB 资产集异步加载主线程等待均值 <0.5ms/帧（数据源 AS-3/AS-5）；Erased 与类型化提交同 Guid 双面状态一致性（§8）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（磁盘面全归 AS-9；观测统计为内存态）；
- **错误码段对齐义务（任务书契约锚）**：`asset_errors.h` 0x0005_xxxx 段编号与 **Core §7 错误码登记表**逐条对齐（§2.4 全表——0001~0006 随 v1-frozen 面冻结、0007/0008 v1-evolving、0009 NotChunked = W-A2 决议 A 落定占用，2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md）；本叶为段头维护者，编号增补须经父详设 + ARB，最终占用以 Core §7 登记表为准；跨模块复用码（0x0005_0003 被 scene_errors.h 版本头校验声明复用）在本头单点登记，各叶共用禁止重复定义；
- 唯一关联：AssetConfig/watchRoots 为运行时配置（非持久化）；统计复核为关停期内存快照。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Init 编排顺序断言（IO 池→类型注册→迁移器落库→GUID 扫描，<50ms）；v1-frozen 全 API 转发语义与详设 §2 逐字比对（**12 项 v1-frozen 签名逐一**——split_L1 §4 口径【W-1 修订：原"15 项"计数更正；W-A1 终态：SubmitRefDeltas = v1-frozen 已落定，2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md】）；Erased 分派与 Load<T> 语义一致（同 Guid 双面提交状态一致——ST-ARB-4 零分叉断言）；LoadChunked 分派经块索引链；QueryAssetStats 五字段聚合源正确 |
| 边界 | 重复 Init 拒绝；Shutdown 后全 API 拒绝；空白名单 LoadSync 违规核对触发；0.0 份额外部注册（Scene S-6 形态）走 RegisterResourceType 调用面通过；UnloadErased 与 Unload 计数语义一致 |
| 异常 | 类型注册合计≠1.0 → 启动失败具名；LoadErased 未登记 Guid → 0x0005_0001；Null Guid 提交拒绝；SetPinned Unpin → 0x0001_0007 NotSupported；Warmup 失败不入告警面板；Pinned 冲突执行面拒绝+告警 |
| 并发 | [Any] Query* 与 [Game] 提交/注册并发（快照一致性）；并发 LoadErased 同 Guid（复用在途 Record）；注入槽 Shutdown 竞争（TSAN） |
| 性能 | Load/LoadErased <2µs；Init <50ms；AssetInit 幂等/重复拒绝压测；查询面零分配探针 |
| 集成 | 与 AS-2：落库/转发语义；与 AS-3：分派重入/白名单执行体；与 AS-4：QueryResidency 聚合；与 AS-8：EnableHotReload 落地；与 AS-9：扫描编排；与 Streaming：Erased 族供给面（ItemRecord 持票语义，反向依赖零出现）；与 Scene：S-6 外部注册调用面 |
| 合规 | **对外仅契约头暴露扫描**（asset.h/asset_errors.h/asset_handle.h/asset_type_hooks.h/asset_guid.h/asset_formats.h——叶私有头外泄零出现）；banned_edges 扫描（Renderer/ECS/Scene/Physics/Editor/App/Streaming 符号零引用）；RAHI 零触碰（Init/Shutdown 设备面；§4 关停段 RAHI FlushIdle/句柄统计归零校验均为 Renderer 关停段步骤的顺序引用，非本叶直接调用【W-3 联动核对项】）；stb/tinygltf 目录边界扫描登记（DEP-R08——扫描口径在本叶）；事件直发零出现（发布权 AS-5/AS-8）；LoadSync 白名单机读清单核对（ASSET-R02）；**v1-frozen 签名逐字比对（闸门项：与详设 §2 的 12 项 v1-frozen 签名零漂移——split_L1 §4 口径【W-1 修订：原"15 项"计数更正；W-A1 终态，归档 BATCH3-WA-EDGZ-20261129.md】）** |
| ABI | asset_errors.h 编号与 Core §7 登记表逐条比对（零私增，含 0x0005_0009 NotChunked = W-A2 决议 A 落定占用镜像核对）；ABI 总表档位与详设 §2.8 逐字一致（Erased 族/LoadChunked 只增通道登记；SubmitRefDeltas 档位按 split_L1 §4 = v1-frozen 口径核对——详设 §2.8 已同步修订闭环【W-1 联动；W-A1 终态，归档 BATCH3-WA-EDGZ-20261129.md】） |
