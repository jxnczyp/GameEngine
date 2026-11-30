# Asset 模块详细设计

> 文档版本：v1.4（2026-11-29 架构收口修订批：§4.4 关停段对齐跨模块 GPU 关停统一时序（renderer/lifecycle §4.5 权威节）——Asset 自有 GPU 资产退役上移至预关停段，IO 线程 join 超时 → 进程级终止兜底；**用户直接授权修订批，待 guardian 事后复核**；v1.3 = 2026-11-29 ST-ARB-4 回填）　评审状态：**通过**（架构收口官 R2 复审，2026-11-27）
> 上位文档：[03 宪法](03_constitution.md)（ASSET-R01~R06）· [05 资源/场景/ECS](05_asset_scene_ecs.md) §2 · [04 运行时模型](04_memory_thread_gpu.md)
> 公共类型引用：Handle/Result/FrameArena/Watch（[Core](core_module_detailed_design.md)）；TexHandle/BufHandle/UploadQueue（[RAHI](rahi_module_detailed_design.md)）。

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | 不通过 | P1×2（显存账本口径 / 可再生策略偏离 Core §7）+ P2×9 + 工单①② |
| R2 | **通过** | P1/P2 全部落实；工单①②转为 A-ARB-5/6，新增 A-ARB-7（驱逐阈值分母口径）；Core §2.4 补有界 MPSC 契约；A-ARB-5 已决议（2026-11-28）：方案 B |
| 增补 | ST-ARB-4 路线 A 回填 | 工单包 ⑪~⑲ 决议回填（2026-11-29，归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md）：§2.2 增补**类型擦除异步加载入口**（泛化提交 + ErasedLoadHandle 句柄返回）与**流式分块入口**（UE FAsyncLoadingThread 泛化通道同构；v1-evolving 只增通道，IN-ARB-10 同构时点约束；不改本节既有 v1-frozen 签名）+ §2.8 ABI 总表增行；**回填完成注记 = Streaming 派发面可编码时点解除**（Streaming 详设 v1.2 §4.2③ 同步落定，归档同上）；§8 既有用例（含迁移链）零改动 |
| 回填 | W-A1/W-A2 决议回填 | 批次 3 人工仲裁决议回填（2026-11-29，归档 docs/arbitration_records/BATCH3-WA-EDGZ-20261129.md）：§2.8 ABI 总表 SubmitRefDeltas 行档位经 ARB 通道修正 v1-evolving → **v1-frozen**【W-A1 决议 A】；§2.2 LoadChunked 注记增补非分块资产具名失败码 0x0005_0009 NotChunked 占用落定【W-A2 决议 A】。均为登记级/签名级档位修正，不改模块边界与 DAG 边集 |

---

## 1. 模块定位与边界

### 1.1 单一职责
资源**生命周期**的唯一管理者：GUID 注册表、异步加载管线、引用计数与 LRU 驱逐、常驻标记、热重载、导入器。Asset 是"数据从磁盘到 GPU 句柄的运输系统"——不理解实体、不理解 Pass。

### 1.2 明确不做什么（边界裁剪）
- 不理解 ECS（DAG 无 `Asset→ECS` 边）：加载产物是 RAHI 句柄与数据块，"句柄如何被组件引用"是使用方的事；
- 不做渲染策略（mip 生成策略、格式选择归 Renderer/导入器离线决策；运行时只按元数据执行）；
- 不做场景序列化（.kscene/.kprefab 归 Scene，Asset 只把 Level/Prefab 当作可加载资源类型）；
- 不做物理网格碰撞构建（Jolt 侧解析，Asset 只提供原始顶点块的只读访问）；
- 不做文件监视以外的编辑器交互（assetc 导入工具属 tools/，接口在此登记但不在本模块内实现 UI）。

### 1.3 依赖上下（对照 DAG）
- **本模块依赖**：RAHI、Core、Math（`Asset → [RAHI, Core, Math]`）；
- **允许依赖本模块**：Renderer、Physics、Scene、Editor、App（ECS **不允许**）；
- **禁止的跨模块调用**：Asset 调用 Renderer/ECS/Scene/Physics/Editor/App（banned_edges）；stb 限 `src/asset/loaders/`、tinygltf 限 `src/asset/importers/` 与 tools/（DEP-R08 机读名单）；IO 线程创建权在本模块（Core 仅给配额，C-ARB-6 当前表述）；主线程同步加载仅限启动白名单（ASSET-R02）。

---

## 2. 对外 API 契约

> 线程标注：加载/生命周期管理 [Game]（装配提交点与同步点对齐）；查询 [Any]；IO 原语 [IO 线程]。
> ABI 档位：Guid/AssetHandle/LoadFlags/状态机枚举 **v1-frozen**；资源类型注册与导入器清单 v1-evolving。

### 2.1 GUID 与句柄（v1-frozen）

```
type Guid { u64 hi; u64 lo }                 // 16B；导入期由内容哈希生成，.guid 元文件固化（05 §2.4）
constants: Guid::Null
fn GuidToString(Guid) -> FixedStr16          // [Any]；"0123456789abcdef0123456789abcdef"（调试/序列化文本形式）
fn GuidFromString(string_view) -> Result<Guid>   // [Any]

type AssetHandle<T> = Handle<T>              // 复用 Core 句柄语义；Owner=Asset 注册表
  用法契约：句柄可长期缓存；解引用经注册表代际校验；热重载不改变句柄（只换内容版本，ASSET-R05）
```

### 2.2 加载 API（v1-frozen）

```
enum LoadFlags : u32 { None, Pinned(常驻), Warmup(预热), PriorityHigh, NoDecompressFallback }  // ASSET-R03

fn Load<T>(Guid, LoadFlags) -> AssetHandle<T>            // [Game]；立即返回，O(依赖图登记)
                                                         //  重复加载 = 返回同一句柄（计数+1）
fn GetLoadState(AssetHandle<T>) -> LoadState             // [Any]；O(1)
enum LoadState : u8 { Unloaded, Loading, Ready, Failed, Evicting }   // v1-frozen（05 §2.1 状态机）
type FailureInfo { ErrorCode code; FixedStr256 message } // Failed 态可查询原因（API-R04 不静默）
fn GetFailure(AssetHandle<T>) -> FailureInfo             // [Any]

fn SetPinned(Guid, bool) -> ErrorCode                    // [Game]；ASSET-R03。运行时调用 Unpin(=false)
                                                         //  恒返回 0x0001_0007 NotSupported（运行时禁令）；
                                                         //  编辑器解除 Pinned 经服务注入的专用接口
fn Unload(AssetHandle<T>) -> ErrorCode                   // [Game]；引用计数-1，归零且非 Pinned → 进入 Evicting
fn LoadSync<T>(Guid) -> Result<T>                        // [Game]；【启动白名单专用】编译期登记的调用点
                                                         //  之外使用 = 违规（ASSET-R02，机读清单核对）
fn Warmup(span<Guid>) -> void                            // [Game]；低优先级批量预热。失败终态：
                                                         //  生成 Loading→Failed 的 Record，经
                                                         //  GetLoadState/GetFailure 可查（API-R04），
                                                         //  不计入 Failed 告警面板（预热失败非用户路径）

type T 的资源形态约定（按资源类型注册表分派）：
  Texture2D → RAHI TexHandle；StaticMesh → MeshData{BufHandle 集, CPU 顶点块只读访问}
  Material → MaterialData（参数块+PipelineHandle 引用）；Level/Prefab → 序列化数据块（归 Scene 消费）
  AnimationClip → 轨道数据块；PhysicsMesh → CPU 顶点块只读访问（Jolt 侧构建）

── 类型擦除异步加载入口（ST-ARB-4 路线 A 落定增补，2026-11-29，归档 docs/arbitration_records/
   MODULE-BATCH-ARB11-19.md；UE FAsyncLoadingThread 泛化通道同构——泛化提交不感知具体资源类型，
   跨模块接口增补走 v1-evolving 只增通道，IN-ARB-10 同构时点约束；不改本节既有 v1-frozen 签名）──
type ErasedLoadHandle                                    // 类型擦除加载回执（值语义句柄票据；
                                                         //  Owner=Asset 注册表，代际校验同
                                                         //  AssetHandle 语义；不携带具体资源
                                                         //  类型信息——派发方零类型感知）
fn LoadErased(Guid, LoadFlags) -> Result<ErasedLoadHandle>        // [Game]；泛化异步提交——内部经
                                                         //  Guid → 资源类型注册表（§2.3）分派
                                                         //  重入类型化加载管线（依赖解析/解码/
                                                         //  装配/迁移器链语义与 Load<T> 完全一致）；
                                                         //  Guid 未登记 → 0x0005_0001 NotFound
fn GetLoadStateErased(ErasedLoadHandle) -> LoadState     // [Any]；O(1)
fn GetFailureErased(ErasedLoadHandle) -> FailureInfo     // [Any]
fn UnloadErased(ErasedLoadHandle) -> ErrorCode           // [Game]；引用计数-1 语义同 Unload

ST-D-R2 语义承诺注记（登记级注记——不改既有签名、不改 DAG 边集）：LoadErased 泛化提交对
  分块资产自动路由块表（依据资源类型注册表（§2.3）分块元数据自决，调用方无需感知分块形态）
  ——【ST-D-R2 决议 A，2026-11-29，归档 MODULE3-LEAF-REVIEW.md §9】；LoadChunked 保留为
  显式绕过自决的路径（调用方显式指定分块入口时使用，非分块资产 → 0x0005_0009 NotChunked
  语义不变）；声明分块但块表缺失或损坏时按 CorruptData 失败。

── 流式分块入口（ST-ARB-4 同批增补）──
fn LoadChunked(Guid, LoadFlags) -> Result<ErasedLoadHandle>       // [Game]；分块资产渐进加载提交
                                                         //  （块索引解析归 §7 资源清单持久化面；
                                                         //  渐进进度经 GetLoadStateErased 轮询，
                                                         //  零事件发布面）；非分块资产请求块表 →
                                                         //  0x0005_0009 NotChunked 具名失败
                                                         //  （AS-9 ResolveBlockTable 上抛，AS-3 分流；
                                                         //  【W-A2 决议 A，2026-11-29】经 ARB 通道落定
                                                         //  占用，归档 BATCH3-WA-EDGZ-20261129.md）

回填完成注记（2026-11-29）：本增补面已落账 = **Streaming 派发面可编码时点解除**（Streaming
  详设 v1.2 §3.1/§4.2③ 同步落定——其 ItemRecord 持 ErasedLoadHandle 类型擦除票据，经
  LoadErased 统一派发、UnloadErased 提交 Unload 意图）；本增补为提交面泛化，
  管线语义（ASSET-R02 异步 / ASSET-R04 依赖取消 / 迁移器链 / RefDeltas 结算）零改动
```

### 2.3 资源类型注册（v1-evolving）

```
fn RegisterResourceType<T>(desc: ResourceTypeDesc) -> ResourceTypeId     // [Game]（初始化期）
type ResourceTypeDesc {
  name: string_view                        // 全局唯一（"Texture2D"/"StaticMesh"/…）
  loader: LoaderHooks                      // 解码函数指针集（IO 线程调用；stb/tinygltf 限实现目录）
  gpuAssembler: GpuAssemblerHooks          // 上传编排（[Game] 提交点调用；产出句柄）
  evictor: EvictHooks                      // 驱逐回调（GPU 句柄销毁 + CPU 副本释放）
  memoryBudgetShare: f32                   // 显存份额。分母口径 = Asset 管辖预算
                                           //  （= MEM-R07 硬顶 × 06 §2 中 Asset 管辖份额 80%，
                                           //  渲染目标 20% 归 Renderer 不入账本）；合计 = 1.0 校验
}
Hook 线程契约：loader [IO]；gpuAssembler [Game]；evictor [Game]（帧尾安全队列联动）
```

### 2.4 引用计数与 LRU（v1-frozen 语义）

```
fn Retain(AssetHandle<T>)                  // [Game]；程序显式 +1（组件/场景引用的结算由 ECS/Scene
                                           //  在同步点批量提交——见 2.5）
fn Release(AssetHandle<T>)                 // [Game]；-1
fn QueryResidency() -> ResidencyStats      // [Any]
type ResidencyStats {
  u64 gpuBytes(按资源类型分列); u64 cpuBytes;
  u32 readyCount/loadingCount/failedCount;
  f32 budgetUsagePct(= gpuBytes / Asset 管辖预算，见 §2.3 分母口径); LruSnapshot(最近可驱逐序)
}
驱逐策略（ASSET-R03 + MEM-R07 联动）：账本 ≥85% **Asset 管辖预算**（分母口径与 budgetUsagePct 同源，
  与 YAML 数值语义的对齐 = 工单 A-ARB-7 待决）→ LRU 尾部驱逐（仅 refcount==0 且非 Pinned）；
  ≥95%（同分母）→ 强制全量驱逐一轮 + 面板红色。GPU 句柄销毁经 RAHI 帧尾安全队列（MEM-R06 顺序）。
```

### 2.5 批量引用结算（SubmitRefDeltas 签名 = **v1-frozen**【W-A1 决议 A，2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md——原 v1-evolving 标注为登记偏差，经 ARB 通道修正】；与 ECS/Scene 的协作契约）

```
type RefDelta { Guid guid; i32 delta }
fn SubmitRefDeltas(span<RefDelta>)         // [Game]；同步点 S1/S2 前由 ECS（组件销毁）与
                                           //  Scene（Level 卸载）批量提交——避免高频原子操作
结算语义：同帧同资源多 delta 合并；计数可为瞬时负值（下帧结算后归正），仅 Ready 资源参与 LRU。
```

### 2.6 热重载（v1-frozen 语义）

```
fn EnableHotReload(span<path> watchRoots) -> ErrorCode    // [Game]（编辑器/开发构建）
机制：Core FileSystem.Watch → 文件变更事件（[Game] 队列）→ 按 GUID 重走 Loading 管线
  → Ready 时原子替换内容 + 资源版本号+1（ASSET-R05）→ 发布 AssetReloaded 事件（Core 总线）
旧内容释放走帧尾安全队列（GPU 句柄）——渲染线程录制中的旧数据本帧内有效（该帧内有效性为
  帧尾队列语义的直接推论；07 C2 为冲突预判记录，非契约背书）
```

### 2.7 观测 — v1-evolving

```
type AssetStats { u64 ioBytesQueued; u32 ioQueueDepth; f64 mainThreadAssemblyMsLastFrame;
                  u32 reloadsThisSession; u32 failuresByCode[...] }
fn QueryAssetStats() -> AssetStats         // [Any]；PERF-R04/ASSET-R06 红线数据源
```

### 2.8 ABI 稳定性总表

| 接口组 | 档位 |
|---|---|
| Guid/AssetHandle/LoadFlags/LoadState/FailureInfo/Load/Unload/SetPinned/**SubmitRefDeltas**/LRU 语义/热重载语义 | **v1-frozen** |
| 类型擦除异步加载入口族（ErasedLoadHandle/LoadErased/GetLoadStateErased/GetFailureErased/UnloadErased）与流式分块入口 LoadChunked（§2.2 ST-ARB-4 增补） | v1-evolving（只增不改；工单包 ⑪~⑲ 决议增补，2026-11-29，归档 MODULE-BATCH-ARB11-19） |
| ResourceTypeDesc/Hook 结构、ResidencyStats/AssetStats 字段 | v1-evolving |
| RegisterMigrator 签名、MigratorMissing/MigrationFailed 失败码（§2.9，A-ARB-5 配套新增） | v1-evolving（随迁移器实现落地评估升档） |
| IO 线程池实现、LRU 内部数据结构、导入缓存、解码器选型 | internal |

> **【W-A1 决议 A，2026-11-29】** SubmitRefDeltas 原列于 v1-evolving 行（"ResourceTypeDesc/Hook 结构、ResidencyStats/AssetStats 字段、SubmitRefDeltas"），经 ARB 通道修正后移入 v1-frozen 行——口径以 asset/split_L1.md §4 契约面归属总表为准（v1-frozen 签名计数与 facade 叶 §1.2/§8 的 **12 项**口径对齐）；方案 B（改回 v1-evolving）否决留档。归档 docs/arbitration_records/BATCH3-WA-EDGZ-20261129.md。

### 2.9 迁移器登记（v1-evolving）

> **补齐来源：A-ARB-5 决议（方案 B，2026-11-28）配套缺口——guardian 重评审非阻塞意见③④**；口径对齐 Scene §7 `RegisterMigrator`（命名/签名双模块一致），Core §7 统一迁移器规则（§7 已声明"迁移器为正式实现项，非预留接口位"）。

```
fn RegisterMigrator(schemaId, fromVer, toVer, fn)          // [Game]（初始化期）；签名与 Scene §7 一致
  schemaId：本模块子格式编号 0x0002_xxxx（.ktex/.kmesh/.kmat/.kanim/资源清单，见 §7 登记表）
  语义：加载时按 Record 持有版本自动执行链式迁移 vN→vN+1→…→vCurrent（逐级执行，不跳步）；
       重复注册同 (schemaId, fromVer) 覆盖旧项（登记幂等）
  线程契约：迁移执行在 loader 解码前 [IO 线程]（纯数据变换，不触 GPU/句柄）

迁移失败终态（失败码口径与 §5 版本不匹配行对齐并显式区分两类，编号入 Asset 段 0x0005_xxxx，
  最终占用以 Core §7 错误码登记表为准）：
  MigratorMissing（迁移器链缺失/中断：无 fromVer→toVer 迁移器）→ Failed{0x0005_0007 MigratorMissing}
  MigrationFailed（链完整但执行失败：结构校验不通过/变换非法）→ Failed{0x0005_0008 MigrationFailed}
  两类终态均经 GetLoadState/GetFailure 可查（API-R04 不静默）；不静默降级、不回退为 Unloaded 静默重载
```

---

## 3. 数据模型

### 3.1 GUID 注册表

```
Registry { HashMap<Guid, Record>; HandleTable<Record> }   // Owner=Asset 主控线程 [Game]
Record { state: LoadState（原子 u8——IO/上传回调翻转、[Any] 读取，THR-R03 可见性契约）;
         failure: FailureInfo?（【发布契约】须在 state 翻转为 Failed 前完成写入并此后不可变，
           与 state 原子发布配对——[Any] 读取无数据竞争）;
         refcount: i32; pinned: bool;
         version: u32(热重载版本); deps: Guid[]; cpuBlob: OwnedBuffer?; gpuHandles: 句柄集;
         lastUseFrame: u64(LRU 键) }
```

- 内存布局：HashMap 节点 Tag=Asset；cpuBlob 为一次性 OwnedBuffer（解码产物，Ready 后仅 mesh 类保留，纹理类上传后释放）；
- **所有权**：Record 归注册表；cpuBlob 归 Record；RAHI 句柄归 Record（evictor 负责销毁）；
- **禁止持有**：组件/场景对 Record 的直接引用（只允许 Guid/AssetHandle）；跨同步点缓存 cpuBlob 内部指针。mesh 顶点只读 span 例外 = **A-ARB-2/A-ARB-6 当前默认表述**（保留 CPU 块 + 生命周期=Record 存活期、驱逐后失效），裁决落定前不构成契约豁免——若裁方案 A（上传后即释），span 仅限同步点内临时访问。

### 3.2 加载管线数据流（05 §2.2 契约化）

```
[IO 线程] 读包 → hash 校验 → loader 解码（Tag=Asset）→ 装配消息（MPSC）→ [Game 提交点]
[Game]    gpuAssembler → RAHI EnqueueUpload → 上传完成回调 → 状态 Ready → RefCount 落地
```

主线程装配预算：每帧 ≤1ms（ASSET-R06），超额消息自动顺延（进度不回退）。装配消息队列 = 有界 MPSC（容量 1024，THR-R03 禁无界）；满载背压 = IO 线程阻塞投递（天然节流，饥饿阈值 512 告警先行）。

---

## 4. 关键流程时序

### 4.1 初始化

```
App（装配）→ Asset::Init(AssetConfig{ ioThreadQuota(来自 EngineConfig), budgets(06 §2 表), watchRoots })
  ├─ IO 线程池启动（本模块自有线程，C-ARB-6 当前表述；配额来自 Core EngineConfig）
  ├─ 资源类型注册（Texture2D/StaticMesh/…，memoryBudgetShare 合计=1.0 校验
  │   【分母 = Asset 管辖预算 = 硬顶 × 80%，渲染目标份额归 Renderer】，失败=启动失败）
  ├─ GUID 注册表扫描（开发期：扫描 .guid 元文件；发布期：包清单索引）
  └─ 返回 Result<void>；预算 <50ms
```

### 4.2 加载流程（单资源，依赖 A→B→C 拓扑）

```
[Game] Load<Texture2D>(g, Pinned)
  → 注册 Record{Loading} → 依赖解析（deps 图 DFS，环检测：遇环 → Failed{DependencyCycle}
    且整链取消，ASSET-R04）
  → [IO] 读文件 → hash 校验（失败 → Failed{CorruptData}）→ 解码
  → [Game 提交点] gpuAssembler → RAHI EnqueueUpload
  → [上传回调] Ready → Publish AssetLoaded 事件 → pinned=true（LRU 永不驱逐）
失败传播：依赖方 Failed 时，其依赖者同样标 Failed{原因链}（消息保留最深失败码）
```

### 4.3 驱逐流程

```
[Game 提交点] 检查账本 ≥85% → 取 LRU 尾部（refcount==0 且 !pinned 且 state==Ready）
  → state=Evicting → evictor 回调：RAHI Destroy 句柄（入帧尾安全队列）+ cpuBlob 释放
  → Record 留存元数据（state=Unloaded，句柄代际递增——旧句柄失效但 GUID 可重载）
```

### 4.4 关停（v1.1 修订对齐 renderer/lifecycle §4.5「跨模块 GPU 关停统一时序」权威节，2026-11-29 收口修订——取代 v1.0 衔接说明"本段 GPU 侧步骤由 Renderer 关停段句柄归还链完成"：Asset 自有 GPU 资产退役上移至预关停段，设备有效窗口内由 Asset 自行执行；THR-R09 资源段；禁止在 DestroyDevice 之后触碰 RAHI）

```
预关停段（阶段 P，App 触发 PreShutdownQuiesce——设备有效窗口内）：
  停止新增请求（拒收态）→ IO 队列排空（未完成加载项标记 Cancelled；IO 线程 join 有界
  超时，join 成功 = 线程退出唯一证明，超时 → Fatal + 本段失败上报 → 进程级终止兜底，
  App §4.5——不继续后续步）→ 全部 Ready 资源 Unload → 等待全部 Evicting 完成
  → evictor 退役自有 GPU 资产（销毁入帧尾安全队列，Asset 侧不自行等待 GPU——
  排空归 Renderer 段 FlushIdle）
Asset 段（设备销毁后，纯 CPU 清理）：
  RAHI 句柄统计归零校验顺序引用（执行点 = Renderer 段）→ 关闭/收尾 IO 线程残余
  → CPU 残余释放与账本对账 → 统计复核
```

---

## 5. 异常与失败路径

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 文件缺失/损坏 | Failed{NotFound/CorruptData}，原因链可查询（API-R04） | 使用方拿到 Failed 句柄：渲染跳过 + 粉红占位（Renderer 决策）；**不静默返回空对象**（05 §2.2） |
| 解码失败（非法 PNG/glTF） | Failed{DecodeFailed} + 原始错误上下文 | 同上；开发构建附加调用栈日志 |
| 版本不匹配（schemaId/version） | Failed{VersionMismatch} → 触发导入器重导提示（开发期） | 发布期：迁移失败 = Failed（发布前 assetc 保证） |
| 依赖环 | 整链取消（ASSET-R04） | 面板可视化环成员；启动期关卡资产必检 |
| 上传失败（RAHI OOM） | Failed{UploadFailed}（Asset 段 0006，归因边界见 RAHI §2.4） | 触发 LRU 驱逐一轮后自动重试 1 次；再失败保持 Failed |
| IO 线程饥饿（队列 >512 项） | PriorityHigh 优先调度 + 告警 | Warmup 任务自动降级暂停 |
| 主线程装配超预算 | 消息顺延下一帧（进度不回退） | 连续超限 → PERF-R04 告警流程 |
| Pinned 冲突（预算满但全 Pinned） | 拒绝新 Pinned + 面板告警 | 不驱逐常驻资源（ASSET-R03 语义）；提示预算调整 |
| 热重载失败（新文件损坏） | 保持旧版本内容，Failed 记录，版本号不递增 | 开发期体验：旧资产继续可用 |

---

## 6. 性能预算与约束

| 项 | 预算 | 依据 |
|---|---|---|
| 主线程装配等待 | ≤1ms/帧（均值目标 <0.5ms） | ASSET-R06 / PERF-R04 |
| Load() 调用开销 | O(依赖登记) <2µs（无 IO） | — |
| GetLoadState/RefDelta 结算 | O(1) / O(批量) | — |
| IO 吞吐 | ≥800MB/s（NVMe 基准，顺序读） | — |
| 解码吞吐 | 纹理 ≥300MB/s/线程（stb 路径） | M4 验收 |
| 上传吞吐 | ≥1GB/s（RAHI 契约联动） | GPU-R05 |
| 注册表常驻 | ≤16MB @1 万资源条目 | Tag=Asset |
| 稳态 0 分配（MEM-R05 闭环） | RefDelta 结算、LRU 快照、GetLoadState 等每帧路径稳态零堆分配（复用 FrameArena/池空闲链）；增长期分配计入 AssetStats | MEM-R05 |
| 驱逐延迟 | 单资源 Evicting→Unloaded ≤1 帧（帧尾队列） | MEM-R06 |

**热点函数**：注册表 HashMap 查找（O(1) 摊还）、RefDelta 合并、LRU 快照。**性能风险点**：① 大 Level 加载的消息风暴（装配消息批量合并）；② LRU 快照每帧重建开销（改增量时间轮，实现归 internal，契约不变）；③ Pinned 大量常驻导致预算失真（面板份额可视化）。

**压测验收**（M4，进入回归基准）：1GB 资产集异步加载主线程等待均值 <0.5ms/帧；触顶 85% 自动驱逐且驱逐后旧句柄 100% 安全失效（测试集）；热重载贴图 <1s、网格 <2s 零泄漏；导入器幂等（hash/GUID 稳定）。

---

## 7. 序列化/持久化规则

- **运行时格式 schemaId=0x0002**（[Core §7 登记表](core_module_detailed_design.md)）；子格式编号由本模块登记表维护：

| 子格式 | 编号 | 内容 |
|---|---|---|
| .ktex | 0x0002_0001 | 像素块 + mip 元数据 |
| .kmesh | 0x0002_0002 | 顶点/索引流 + meshlet 元数据（预留） |
| .kmat | 0x0002_0003 | 材质参数块 + 着色器 GUID 引用 |
| .kanim | 0x0002_0004 | 关键轨道 |
| 资源清单 | 0x0002_0100 | 发布包索引（GUID→偏移/长度，ARB-D10 已落定 2026-11-29：开发期散文件、发布期容器） |

- 版本兼容策略（工单 A-ARB-5 **已决议**：**方案 B**，人工架构师 2026-11-28）：**遵守 Core §7 统一迁移器规则**——一切运行时格式均配迁移器，主版本升级 = 迁移器链 v1→vN（与 Scene 等模块同口径，不存在"源资产可再生格式豁免"例外）；字段只增不改位宽、废弃字段保留编号的增量演进原则不变；迁移器为**正式实现项**（非预留接口位）；assetc 幂等压测保留为质量保证手段，但不作为豁免依据；
- GUID 稳定性：内容哈希生成 + .guid 固化；重命名不破引用；**禁止**修改 .guid 文件来"修复"加载失败；
- 序列化字段内的资源引用一律 Guid 文本（ASSET-R01）。

---

## 8. 测试点清单

| 类别 | 用例 |
|---|---|
| 状态机 | 全状态迁移穷举（含 Evicting→Load 中断重入）；Failed 原因链查询；重复 Load 计数 |
| GUID | 哈希生成幂等；文本往返；Null GUID 全 API 安全；.guid 缺失重建 |
| 引用计数 | Retain/Release 守恒；瞬时负值结算；Pinned 解除拒绝；LRU 仅驱逐合格项 |
| 依赖 | 拓扑排序正确性；环检测（2/3/自环）；失败传播链；依赖者取消后依赖者自身 Retain 释放 |
| 预算/驱逐 | 85%/95% 触发；驱逐后句柄失效；驱逐风暴（关卡卸载 1000 资源）帧尾分批；Pinned 全额场景拒绝 |
| 热重载 | 贴图/网格替换 <预算；失败保持旧版；版本号单调；渲染中旧数据本帧有效（07 C2 场景） |
| 版本迁移 | 迁移器链 v1→v3 合成用例（比照 Scene §8 口径）：① 多级链逐级执行不跳步（v1→v2→v3）且整链幂等（对同一 v1 输入重复应用整链结果不变，重复加载同 Record 不二次迁移）；② 迁移器链缺失（跳级缺中间级/末级缺）→ Failed{MigratorMissing}（0x0005_0007）；③ 链完整但执行失败（结构非法注入）→ Failed{MigrationFailed}（0x0005_0008）——两类终态失败码显式区分（§2.9 口径，与 §5 版本不匹配行对齐），均经 GetFailure 原因链可查且依赖传播链保留最深失败码 |
| 失败 | OOM 注入；CorruptData 注入（位翻转）；上传失败重试路径；IO 饥饿调度 |
| 性能 | §6 压测四项进回归基准 |
| 合规 | stb/tinygltf 目录边界扫描（DEP-R08）；ECS 符号零引用（banned_edges）；同步加载调用点白名单核对（ASSET-R02） |

> **补齐说明**："版本迁移"行来源 = A-ARB-5 决议（方案 B）配套缺口回填（guardian 重评审非阻塞意见③④），2026-11-28；其余行未改动。

---

## 9. 遗留待决策点（提交人工仲裁）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| A-ARB-1 | 资产打包格式细节（容器/散文件、对齐、压缩） | ARB-D10 / schemaId 0x0002_0100 | ✅ **ARB-D10 已落定（2026-11-29）**：开发期散文件 + 目录清单、发布期容器 + 包内偏移，打包步骤转换、运行时同一读取接口；容器对齐/压缩为实现期参数随打包工具落地（借鉴 pak） |
| A-ARB-2 | mesh CPU 块保留策略（上传后即释 vs 常驻供物理/Lod） | 新增 | 内存与再加载延迟的权衡；PhysicsMesh 依赖它 |
| A-ARB-3 | 热重载粒度（资产级原子替换 = 当前）是否需要子资产级（材质参数单字段） | ASSET-R05 | 编辑器体验 vs 复杂度；M6 前裁决 |
| A-ARB-4 | IO 线程数与优先级策略（固定 2 vs 按平台能力） | C-ARB-6 联动 | 移动端 IO 成本高，可能需要独立预算 |
| A-ARB-5 | 运行时格式版本兼容策略（guardian 工单①）：A=修订 Core §7 增加"源资产可再生格式豁免迁移器"条款（assetc 幂等压测为保证）vs B=Asset 遵守统一迁移器规则 | guardian R1 / Core §7 / ARB-D06 | ✅ **已决议（2026-11-28）方案 B**：Asset 遵守 Core §7 统一迁移器规则，主版本升级 = 迁移器链 v1→vN；不修订 Core §7、不触发 ARB-D06、不新增宪法条款；assetc 幂等压测仅为质量保证手段 |
| A-ARB-6 | mesh CPU 块保留与裸 span 合规化（guardian 工单②，扩充 A-ARB-2）：A=上传后即释 + Physics 加载期同步点内临时访问（无例外）vs B=常驻 + 在 MEM-R03/API-R06 例外清单正式登记"Asset CPU 顶点块 span"豁免（代际感知+过期里程碑） | guardian R1 / A-ARB-2 / API-R06 / MEM-R03 | 影响 Physics（Jolt 构建）、Renderer（Lod）与宪法例外清单；裁决前 §3.1 mesh 表述仅为默认值 |
| A-ARB-7 | 驱逐触发阈值 85%/95% 的分母口径（guardian 工单③）：A=统一以 Asset 管辖预算为分母（当前默认表述，需修订 YAML MEM-R07 注释）vs B=维持全量硬顶分母（账本并入渲染目标占用，牵动 RAHI 对账） | guardian R2 / MEM-R07 / 06 §2 | 方案 A 使阈值与 budgetUsagePct 同口径；方案 B 需扩大账本口径 |

> 增补记录：ST-ARB-4 路线 A 的契约面增补（类型擦除异步加载入口 + 流式分块入口，§2.2）为跨模块接口增补工单的 Asset 侧落账——工单归档 docs/arbitration_records/MODULE-BATCH-ARB11-19.md（2026-11-29），工单发起方与消费方 = Streaming 详设（ST-ARB-4 行已同步结项）；本表既有 A-ARB-1~7 工单不受影响、零新增裁决项。
