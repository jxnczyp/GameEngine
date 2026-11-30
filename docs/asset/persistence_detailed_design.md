# Asset 叶子详设：AS-9 序列化/清单/块索引持久化面（persistence）

> 文档版本：v1.1（2026-11-29，module-designer 签名级修订——11 叶评审批处理 3 项闭合：W-2，module-implementer 编码前必须闭合）　评审状态：**评审通过+冻结落卷（2026-11-29，批次 3）**
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 W-A1/W-A2 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> 上位文档：[asset_module_detailed_design.md](../asset_module_detailed_design.md) v1.3 §7 全部（schemaId 0x0002 子格式表/版本兼容/GUID 稳定性）、§2.2 LoadChunked 注记（**块索引归本面**——ST-ARB-4 增补落点）、§4.1 GUID 注册表扫描（开发期元文件/发布期包清单——两形态切换位）、§8 GUID 行（.guid 缺失重建）· 拆分：[split_L1.md](split_L1.md) §3 AS-9 行
> 宪法锚点：ASSET-R01（资源引用一律 Guid 文本）· MEM-R01（MemTag=Asset）· THR-R04（[IO] 读面）· **仲裁锚点：A-ARB-1（打包格式细节——散文件形态 = 当前默认表述，切换位在本叶内部，裁决不改边集，T-5 预案）**
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈300 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |
| W 批次 | 签名级修订闭合（编码前） | W-2：NotChunked 编码映射闭合——0x0005 段既有码（0001~0008）比对无合适映射，§7 注记登记 **Core §7 错误码登记表增补申请**（候选 0x0005_0009 仅作申请记法、不占新号），编号分配权在 Core §7 |
| W-A2 决议回填 | 已决议（2026-11-29，人工仲裁） | W-A2 = 方案 A：NotChunked 具名码 **0x0005_0009 已落定占用**（Core §7 错误码登记表增补，编号分配落定）——本叶 §3/§5/§7/§8/§9 相关表述刷新为终态；归档 docs/arbitration_records/BATCH3-WA-EDGZ-20261129.md |

---

## 1. 模块定位与边界

### 1.1 单一职责
Asset 磁盘形态与运行时格式的**唯一读写面**：schemaId 0x0002 子格式（.ktex/.kmesh/.kmat/.kanim/资源清单）内存布局与版本字段定义、.guid 元文件固化、发布包清单索引（GUID→偏移/长度）、**分块资产的块索引（LoadChunked 依赖面，ST-ARB-4 增补落点）**、读包原语（AS-3 [IO] 调用）。

### 1.2 做什么 / 不做什么
- **做**：
  - 子格式 schema 布局**唯一定义点**（`asset_formats.h`）：布局/版本字段/vCurrent 常量；字段只增不改位宽、废弃字段保留编号的演进原则**守护**（AS-7/AS-10 消费方）；
  - .guid 元文件读写（含校验位——**禁止"改 .guid 修复加载失败"**，详设 §7 禁令的执行位）；
  - 包清单索引（GUID→偏移/长度；ARB-D10 落定前散文件形态 = A-ARB-1 默认表述）；
  - **块索引解析**（LoadChunked 的块表来源：块序号/偏移/长度/checksum 表）；
  - 读包原语（[IO]：整资产读 + hash 校验、单块读 + checksum 校验）；
  - Init 扫描面（开发期 = .guid 元文件扫描；发布期 = 包清单索引——详设 §4.1 两形态切换位）。
- **不做**：schemaId 顶层编号登记（Core §7 权威，本叶禁改顶层）、迁移执行（AS-7）、导入器 UI/工具（tools/ + AS-10）、打包格式容器细节决策（A-ARB-1 待决——本叶留切换位）、解码（AS-6）。

### 1.3 允许依赖
- 模块内：AS-1（`asset_guid.h`——Guid 值类型/文本往返）；
- 模块级：Core（IO 原语/MemTag 分配器/错误码语义）。

### 1.4 禁止依赖 / 禁止调用清单
- Renderer/ECS/Scene/Physics/Editor/App 一切符号；
- RAHI 符号；
- **修改 schemaId 顶层编号**（Core §7 权威——违规扫描项）；
- **修改 .guid 文件以"修复"失败**（详设 §7 禁令——失败一律显式上抛，禁止写路径自愈）；
- stb/tinygltf（DEP-R08 白名单不含本叶）；
- 序列化字段内资源引用非 Guid 文本形式（ASSET-R01——字段引用必须经 GuidToString 产出）；
- 主线程 IO（全部读面 [IO] 线程契约）。

---

## 2. 对外公开 API 契约

> 模块内消费面（AS-3 [IO] 读包/块索引、AS-10 导入侧写出、AS-11 Init 扫描编排）；`asset_formats.h` 为模块级契约头（本叶维护）。本叶签名均 v1-evolving/internal。

```
// ── 契约头 asset_formats.h（schema 布局唯一来源；AS-7/AS-10 消费）──
const KTEX_SCHEMA_ID = 0x0002_0001; KTEX_VERSION_CURRENT = v1    // 各子格式同构登记
const KMESH_SCHEMA_ID = 0x0002_0002; ...
const KMAT_SCHEMA_ID = 0x0002_0003; KANIM_SCHEMA_ID = 0x0002_0004; MANIFEST_SCHEMA_ID = 0x0002_0100
type KtexLayout { header{magic, schemaId, version, flags}; mipMeta[]; pixelBlocks[] }
type KmeshLayout { header{...}; vertexStream; indexStream; meshletReserved（预留段，不解析——AS-6 D-5） }
type KmatLayout / KanimLayout / ManifestLayout                    // 同构布局登记（字段只增不改位宽）
    // 演进原则守护：新增字段只追加；废弃字段保留编号不回收；位宽/序号永不改动（详设 §7）

// ── .guid 元文件（文本形式经 AS-1 规范；校验位见 §9 PS-3）──
fn ReadGuidMeta(path) -> Result<Guid>         // [IO]；校验位不匹配 → 失败上抛（禁止静默修复/改写）
fn WriteGuidMeta(path, guid: Guid) -> ErrorCode   // [IO]（导入期 AS-10/开发期扫描重建——详设 §8"缺失重建"位）
// ── 包清单索引（A-ARB-1 散文件默认形态）──
fn OpenManifest(root) -> ManifestHandle       // [IO]；GUID→{offset,length} 索引驻留
fn ResolveAsset(manifest: ManifestHandle, guid: Guid) -> AssetEntry?
                                              // O(1)/O(log n)；未登记 → 空可选值（上抛 NotFound 链）
// ── 块索引（LoadChunked 依赖面，ST-ARB-4 增补落点）──
type BlockTable { blocks[]: { index: u32（序号单调，渐进进度依据）; offset: u64; length: u32;
                              checksum: u64 } }   // 块大小对齐上传分块（GPU-R05 ≤16MB 联动，§9 PS-4）
fn ResolveBlockTable(manifest: ManifestHandle, guid: Guid) -> Result<BlockTable>
    // [IO]；分块资产必有块表；非分块资产请求块表 → 具名失败上抛
    //  0x0005_0009 NotChunked（已落定占用【W-A2 决议 A，2026-11-29】，归档 BATCH3-WA-EDGZ-20261129.md；
    //  AS-3 LoadChunked 分流，失败原因链文本以"非分块形态"区分于 Guid 未登记——详见 §7 注记）
fn ReadBlock(manifest: ManifestHandle, block: BlockEntry) -> Result<OwnedBuffer>
    // [IO]；读后 checksum 校验，失败 → CorruptData 语义上抛（AS-3 分流）
// ── 读包原语（AS-3 [IO] 调用）──
fn ReadAssetBlob(manifest: ManifestHandle, guid: Guid) -> Result<OwnedBuffer>
    // [IO]；整资产读出 + hash 校验，失败 → CorruptData 语义上抛
// ── Init 扫描（AS-11 编排，详设 §4.1 GUID 注册表扫描两形态）──
fn ScanGuidRegistry(mode: RegistryScanMode) -> Result<GuidIndex>
    // [IO]（Init 期主线程编排内经本叶 [IO] 路径）；Dev = .guid 元文件目录扫描；
    //  Shipping = 包清单索引构建；产出 GuidIndex 供 AS-11 装配 AS-2 注册表数据面
```

- **线程约束**：全部读写面 [IO]（含 Init 扫描路径）；ManifestHandle 只读共享（多 IO 线程并发解析安全）；写面（WriteGuidMeta/清单写出）仅导入期/开发期工具单线程；
- **ABI 稳定标记**：`asset_formats.h` 子格式布局 = v1-evolving（字段只增原则守护）；块索引格式 = v1-evolving（ST-ARB-4 增补面）；本叶读/写签名 = internal；schemaId 顶层 0x0002 = Core §7（非本叶所有权）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **自有数据**：ManifestHandle（文件映射/句柄 + 索引驻留表，Tag=Asset）；BlockTable（解析产物，FrameArena/按 ticket 生命周期——消费方 AS-3 块游标持有）；GuidIndex（扫描产物，随 Init 移交 AS-11→AS-2）；.guid 校验位短摘要常量；
- **所有权**：ManifestHandle 归本叶（模块生命周期 = Init→Shutdown）；ReadAssetBlob/ReadBlock 产出的 OwnedBuffer 一次性移交 AS-3（Tag=Asset）；GuidIndex 移交后本叶不留存；
- **生命周期**：清单句柄随 Init 开/Shutdown 闭；块表随消费 ticket 存续（AS-3 LoadChunked 游标语义）；
- **指针/引用约束**：映射内存只读借用（禁止写穿透）；OwnedBuffer 内部指针禁止跨移交点缓存；路径→GUID 反查面（AS-8 消费）为只读读面，禁止暴露可变索引句柄；
- **内存**：清单索引驻留 ≤ 注册表常驻预算联动口径（万级资产条目，Tag=Asset，§6 压测）。

---

## 4. 关键时序流程

- **初始化（AS-11 编排，详设 §4.1 GUID 注册表扫描）**：ScanGuidRegistry——开发期：遍历 .guid 元文件（校验位逐一核验，缺失项走 §5 重建位）；发布期：包清单索引构建（GUID→偏移/长度驻留）→ GuidIndex 移交 AS-11→AS-2 装配注册表数据面；
- **整资产读时序（AS-3 [IO]）**：ResolveAsset → ReadAssetBlob（读 + hash 校验）→ 移交 AS-3 迁移/解码链；
- **分块读时序（LoadChunked 或 LoadErased 按清单选择分块，详设 §2.2）**：ResolveBlockTable（块表解析，序号单调校验）→ AS-3 按游标逐块 ReadBlock（checksum 校验）→ 渐进解码/装配（进度经 GetLoadStateErased 轮询，零事件发布面——发布权语义归 AS-5 既有口径）；
- **导入期写出时序（AS-10 编排）**：AS-10 转换产出 → WriteGuidMeta（.guid 固化）→ 运行时格式文件按 `asset_formats.h` 布局写出（本叶提供写出原语，布局定义权在本叶）；
- **销毁（Shutdown，AS-11 编排）**：ManifestHandle 关闭、映射解除、索引释放。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| .guid 校验位不匹配 | 失败上抛（**禁止"改 .guid 修复"**——详设 §7 禁令执行位，写路径自愈零出现） | 资源 Failed{CorruptData} 链 |
| .guid 缺失 | 开发期：扫描重建位（从清单/内容哈希重建并提示——详设 §8".guid 缺失重建"）；**发布期：NotFound**（不重建） | 开发期体验项；发布期显式失败 |
| 块/资产 checksum 失败 | CorruptData 语义上抛（AS-3 分流，不静默） | 原因链可查 |
| 清单版本不支持 | VersionMismatch 语义上抛（0x0005_0003——Scene 版本头校验复用同码声明） | 发布前 assetc 保证（详设 §5 口径） |
| 非分块资产请求块表 | 具名失败上抛（**0x0005_0009 NotChunked，已落定占用【W-A2 决议 A，2026-11-29】**，AS-3 LoadChunked 分流；原 0x0005 既有码无合适映射的增补申请已经 ARB 通道决议闭环——归档 BATCH3-WA-EDGZ-20261129.md【W-2 修订】） | — |
| 清单文件缺失/损坏 | OpenManifest 失败上抛 → Init 失败（AS-11 编排终止，启动失败） | 不降级 |
| A-ARB-1 切换位（散文件↔容器） | 切换仅在本叶内部实现（接口面/调用方零改动——split_L1 T-5 预案） | 裁决不改边集 |

- **降级策略**：本叶零静默降级（一切形态异常显式上抛）；"重建"仅限开发期 .guid 缺失单项，且为显式提示路径。

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| IO 顺序读吞吐 | ≥800MB/s（NVMe 基准） | 详设 §6（与 AS-3 共担——本叶提供原语） |
| ResolveAsset | O(1)/O(log n)，p99 <1µs @10 万条目 | 热路径（Load/LoadErased 前置） |
| 块表解析 | O(块数)，单资产一次 | LoadChunked 前置 |
| 清单索引驻留 | 万级条目 ≤ 注册表常驻预算联动口径（Tag=Asset） | MEM-R05/R07 联动 |
| 块大小 | 对齐 GPU-R05 单块 ≤16MB | 上传分块直通 |

- **热点**：ResolveAsset 查找、ReadAssetBlob 顺序读；
- **压测指标**：10 万条目清单构建耗时 + ResolveAsset p99（回归基准）；≥800MB/s 顺序读吞吐；块 checksum 校验吞吐不劣化读吞吐超过 10%（回归项）。

---

## 7. 序列化/持久化规则

> 本叶为 Asset 模块序列化规则的**唯一承载叶**（详设 §7 全部落位）：

- **运行时格式 schemaId=0x0002**（Core §7 登记表权威；本叶禁改顶层编号）；子格式编号登记表（详设 §7 逐字）：.ktex=0x0002_0001 / .kmesh=0x0002_0002 / .kmat=0x0002_0003 / .kanim=0x0002_0004 / 资源清单=0x0002_0100（发布包索引，ARB-D10 落定前散文件形态）；
- **版本兼容策略**：A-ARB-5 已决议方案 B——一切运行时格式均配迁移器（执行归 AS-7，本叶只提供 schema 布局/版本字段/vCurrent 常量唯一定义点）；**字段只增不改位宽、废弃字段保留编号**的增量演进原则由本契约头守护；
- **GUID 稳定性**：内容哈希生成（AS-1）+ .guid 固化（本叶）；重命名不破引用；**禁止修改 .guid 文件来"修复"加载失败**（校验位 + 写路径禁令双保险）；
- **资源引用形式**：序列化字段内的资源引用一律 Guid 文本（ASSET-R01；产出必须经 AS-1 GuidToString、解析经 GuidFromString——往返闭环为测试项）；
- checksum/hash 算法登记：资产 hash = Core 哈希原语（与 AS-3 校验段同一算法，单点登记于本契约头）；块 checksum 算法同源；
- **NotChunked 编码映射注记（W-2 → W-A2 已决议终态，2026-11-29）**：ResolveBlockTable 对非分块资产的具名失败（§5"非分块资产请求块表"行）经与 0x0005 段既有码逐一比对无合适映射（0001 NotFound 已被 `asset_errors.h` 定义为"Guid 未登记"专用——语义过载将污染 AS-3 LoadChunked 分流失败链；0002~0006/0007/0008 语义均不适用），**0x0005_0009 NotChunked 已落定占用【W-A2 决议 A，2026-11-29】**（编号分配权在 Core §7 错误码登记表，本决议即分配落定；Core §7 已增补登记，AS-11 `asset_errors.h` 镜像已同步；方案 B——复用 0001 NotFound + 原因链文本区分——否决留档）；上抛路径/分流语义不变（失败原因链文本以"非分块形态"区分于 Guid 未登记）；归档 docs/arbitration_records/BATCH3-WA-EDGZ-20261129.md。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | .guid 读写往返（经 AS-1 文本规范）；清单解析/ResolveAsset 全集命中；块表解析（序号单调断言）；ReadBlock/ReadAssetBlob 校验通过链；Dev/Shipping 两扫描形态各自正确 |
| 边界 | 块大小 16MB 对齐边界（恰满/越界）；单块资产/0 块拒绝；10 万条目清单索引驻留与 p99；.guid 校验位边界（位翻转即失败） |
| 异常 | .guid 校验位不匹配上抛（**写路径自愈零出现**断言）；块 checksum 翻转 → CorruptData；清单版本不支持 → VersionMismatch；非分块资产请求块表 → 0x0005_0009 NotChunked 具名失败（已落定占用——§7 注记【W-2 联动核对项；W-A2 决议 A 终态】）；清单缺失 → Init 失败链；.guid 缺失：开发期重建/发布期 NotFound 两态 |
| 并发 | 多 IO 线程并发 ResolveAsset/ReadBlock（只读映射安全，TSAN）；写面单线程断言（WriteGuidMeta 并发调用拒绝）；GuidIndex 移交后本叶零持有断言 |
| 性能 | ≥800MB/s 顺序读吞吐；ResolveAsset p99 <1µs；checksum 吞吐劣化 <10%；扫描万级元文件耗时 |
| 集成 | 与 AS-3：读包/块索引原语调用链 + LoadChunked 块游标；与 AS-10：布局写出/固化桥；与 AS-11：Init 扫描编排；与 AS-1：Guid 文本往返闭环 |
| 合规 | schemaId 顶层零修改扫描；序列化字段资源引用全 Guid 文本扫描（ASSET-R01）；stb/tinygltf 符号零引用；主线程 IO 零出现（全 [IO] 契约）；"改 .guid 修复"路径扫描零出现；NotChunked 编号与 Core §7 登记表逐条对齐扫描（0x0005_0009 已落定占用【W-A2 决议 A，2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md】——本叶/AS-11 镜像零私增【W-2 联动核对项】） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| PS-1 | **A-ARB-1 打包格式**（T-5 预案落点）：散文件（当前默认表述）vs 容器（对齐/压缩） | A=散文件（开发期调试友好、零对齐约束）；B=容器（发布包紧凑、IO 次数少） | M4 裁决面、AS-3 读原语、发布管线 | 倾向维持散文件待 A-ARB-1 人工裁决；切换位在本叶内部（接口面/调用方零改动），裁决不改边集 |
| PS-2 | 块索引驻留形态：随 Manifest 全量驻留（当前）vs 按需解析单资产块表 | A=全量驻留（LoadChunked 首块延迟最低，万级驻留内存可控）；B=按需（内存最省，首块延迟 +1 次解析 IO） | LoadChunked 首块延迟、常驻内存 | 倾向 A（B 留作大包压测内存实证问题时的演进项） |
| PS-3 | .guid 校验位强度：内容哈希短摘要（当前，防误编辑）vs 全量内容哈希 | A=短摘要（完整校验在 ReadAssetBlob hash 段，双段职责清晰）；B=全量（单文件自足，读 .guid 变重） | AS-1 生成器、校验吞吐 | 倾向 A |
| PS-4 | 读包缓冲策略：一次性 OwnedBuffer（当前）vs 流式分段读 | A=整块读（块读原语已天然分块；整资产读仅启动白名单/小资产场景）；B=流式（回调式，调用方复杂化） | AS-3 解码链、GPU-R05 分块 | 倾向 A |
| PS-5 | 清单格式：文本（可调试，当前散文件形态默认）vs 二进制（紧凑） | A=文本（开发期调试/差异比对友好）；B=二进制（发布期紧凑） | A-ARB-1 联动、AS-8 反查 | 倾向 A（发布期形态随 A-ARB-1 合并裁决，不单独预设） |
| PS-6 | **NotChunked 错误码增补（W-2 闭合项）——已决议【W-A2 决议 A，2026-11-29，归档 BATCH3-WA-EDGZ-20261129.md】**：0x0005 段既有码无合适映射 | A=Core §7 增补 NotChunked 具名码 0x0005_0009 落定占用（**已采纳**）；B=复用 0001 NotFound + 原因链文本区分（否决留档：语义过载污染 AS-3 分流失败链） | Core §7 错误码登记表（已增补登记）、AS-11 `asset_errors.h` 镜像（已同步增补）、AS-3 LoadChunked 分流断言 | **已决议（方案 A）**；上抛/分流语义不变 |
