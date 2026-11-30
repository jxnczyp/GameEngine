# Navigation 叶子详设：NV-2 网格实例存储与句柄生命周期（navmesh_store）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[navigation_module_detailed_design.md](../navigation_module_detailed_design.md) v2.1 §2.3/§3.1/§5（三行）/§7（编解码伴随面）· 拆分：[split_L1.md](split_L1.md) §3 NV-2 行（实例数据唯一 Owner，代际写侧唯一执行点）
> 宪法锚点：MEM-R01/R04/R05 · THR-R01/R03 · DEP-R11 · MemTag v1.2（Tag=Navigation，NV-ARB-2=C）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈300 行（**≤500 达标，零豁免**）

## 内化决议清单（工单包⑰，归档 [docs/arbitration_records/MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)，2026-11-29）

| 决议 | 落定值 | 本叶承接点 |
|---|---|---|
| NV-ARB-1=A | App→Navigation 边维持未登记（终态），消费面经服务接口注入 | 本叶为纯内部存储面，对注入机制零感知（经 NV-1 接口锚点被服务对象聚合转发） |
| NV-ARB-2=C | MemTag=Navigation（Core §2.3 v1.2，宪法 v1.5） | baked 只读驻留 OwnedBuffer + 实例表/句柄表 Init 预分配 + 常驻记账全量记 Tag=Navigation（核账锚点②，split_L1 §2） |
| NV-ARB-3=A | v1 自研，零第三方依赖 | blob 编解码自研实现，零第三方库符号 |
| NV-ARB-4=①A | 轮询拉取主通道，零 Event ABI 触碰 | 本叶零事件/回调原语；注册完成不推送，感知面归 NV-3 轮询 |
| 撞号收口 | 0x0002_0005 登记序 Audio 在先（AU-ARB-3 已主张）；navigation .knav 子格式编号顺延勘误，changelog 收口规则落账（NV-ARB-8 批处理承接） | 本叶 blob 编解码**不预设子格式编号**，版本头仅校验 magic/版本/摘要（§7） |
| 0x0011 段含 0009 | 0001~0009 全集已落定（三处同步） | 本叶触发面 = 0007 CapacityExceeded / 0008 NavMeshFormatInvalid；代际失效走通用段 NotFound（§2.5） |
| NavGenerationSlot | 模块自持原子代际槽（非 Core 设施，PF-ARB-lessons 教训③） | **本叶为落名结构 Owner 与写侧唯一执行点**（§3.1） |
| BuildRecord+Queued | 自持排队（Core JobSystem 无限流原语，零虚构设施） | BuildRecord 归 NV-3，与实例表分治——本叶不承载烘焙期结构（§1.2 不做项） |
| 零文件 IO | R2 勘误口径，落盘/加载归 Asset/工具链 | 本叶只收字节块/只产字节块；LoadSync 零调用点、Asset Load 零直调 |
| 代际校验解析结构 | NavGenerationSlot（[Game] 写 / [Any] 读，THR-R03） | 写侧唯一执行点 = 本叶（Register 落代际/Unregister 递增/TakeBuildResult 发布点代际落地经 NV-3 调本叶原语） |

---

## 1. 模块定位与边界

### 1.1 单一职责

实例数据**唯一 Owner**：NavMeshStore（HashMap + HandleTable）、Record（state 原子 u8 / failure / baked / generation）、**NavGenerationSlot 模块自持原子代际槽**（写侧唯一执行点）、RegisterNavMesh blob 校验与 .knav 值语义编解码、UnregisterNavMesh 代际递增、ExportBaked 导出、meshResidentBytesCap 常驻记账硬顶；对 NV-3/NV-6 供给"代际校验 + baked 只读视图"唯一数据缝。

### 1.2 做什么 / 不做什么

- **做**：
  - 实例表/句柄表结构承载（[Game] 主控，HandleTable 槽内嵌 NavGenerationSlot）；
  - NavGenerationSlot 原子代际槽：单写多读——[Game] 写（Register 落代际 / Unregister 递增 epoch / 发布点代际落地原语）、[Any] 读（句柄 epoch 无锁比对，THR-R03 可见性契约）；**模块自持结构，非虚构"经 Core 代际管理器"**；
  - blob 校验（magic/版本/摘要 → 0x0011_0008，区别于通用段 CorruptData 的格式契约违约语义）与 .knav 值语义编解码（零文件 IO）；
  - 常驻字节记账与超限拒绝（0x0011_0007）；
  - ExportBaked 产出值语义字节块写入调用方 FrameArena（落盘归上层工具链）；
  - 对 NV-6 供给"代际校验 + baked 只读视图"（唯一数据供给缝）；对 NV-3 供给"注册 + 代际落地"发布缝。
- **不做**：烘焙期 BuildRecord 承载（归 NV-3，与实例表分治、终态即回收）、blob 落盘/加载（零文件 IO，归 Asset 面）、代际校验失败后的上层策略（逻辑降级归上层）、Asset 登记表回填（NV-ARB-8 工单）、实例注册完成的事件通知（NV-ARB-4=①A 零事件面）。

### 1.3 允许依赖

- 层内：NV-1（POD 类型/错误码映射）；
- 模块级：Core（Handle 语义 MEM-R04 契约级引用、OwnedBuffer、原子原语、FrameArena、哈希/摘要原语）、Math（值类型间接）；
- **Asset 符号零直连**（持久化归上层经 Asset 面：本叶零 Load 调用点、LoadSync 零调用点——ASSET-R02 机读核对项）。

### 1.4 禁止依赖 / 禁止调用清单

- NV-3~NV-7 内部符号（数据供给缝**只出不进**：本叶不感知烘焙编排与查询实现）；
- Scene/Renderer/ECS 一切符号（DEP-R11 宪法字面禁令 + banned_edges）；RAHI/Physics/Animation/Audio/UI/Network/Input/Localization/Streaming/Editor（无边即禁全集）；App/装配符号；
- 文件 IO 原语（零文件 IO 勘误口径）；Asset Load/LoadSync 直调；第三方导航库（NV-ARB-3=A）；
- JobSystem 提交/线程创建（本叶零异步面）；事件/回调原语（NV-ARB-4=①A）；
- 直接 new/delete（MEM-R01，经 Core 分配原语记账 Tag=Navigation）。

---

## 2. 对外公开 API 契约

> 本叶为模块内消费面（被 NV-3/NV-6/NV-7 调用），**不对外（跨模块）暴露**——对外签名唯一定义点在 NV-1 契约叶（服务接口锚点）。模块对外签名 RegisterNavMesh/UnregisterNavMesh/ExportBaked 的读写侧载体落本叶。

### 2.1 实例表承载与句柄代际（v1-frozen 语义）

```
type NavMeshHandle = Handle<NavMeshInstance>
                                          // 复用 Core Handle 语义（MEM-R04 契约级引用）；
                                          //  Owner=Navigation 实例表；代际校验解析结构 =
                                          //  NavGenerationSlot（本叶落名，§3.1）——非 Core 设施
fn StoreInit(u32 capacityHint) -> ErrorCode
                                          // [Game]；NV-7 Init 编排调用；实例表/句柄表一次性预分配
                                          //  （MemTag=Navigation）；返回失败 → NV-7 不进入服务态
fn RegisterBlob(span<const u8> blob) -> Result<NavMeshHandle>
                                          // [Game]；对外 RegisterNavMesh 的载体实现：blob 校验
                                          //  （magic/版本/摘要 → 0x0011_0008）→ 解码为内存形态 →
                                          //  常驻记账校验（超限 → 0x0011_0007，拒绝注册不改既有实例）
                                          //  → Record 落槽 + NavGenerationSlot 代际落地（写侧）→
                                          //  state 原子翻转 Ready（发布契约）
fn Unregister(NavMeshHandle) -> ErrorCode
                                          // [Game]；代际递增（写侧唯一执行点 = NavGenerationSlot）
                                          //  → baked/解码缓冲释放 → 槽回收；句柄失效 → 通用段 NotFound
fn ExportBlob(NavMeshHandle, FrameArena&) -> Result<OwnedBuffer>
                                          // [Game]；对外 ExportBaked 载体实现：baked → 值语义字节块
                                          //  写入调用方 arena（零文件 IO，落盘归上层工具链）
```

### 2.2 代际槽原语（单写多读，THR-R03）

```
fn GenSlotPublish(HandleSlotRef)          // [Game]；发布点代际落地（NV-3 TakeBuildResult 调用，
                                          //  经注册缝进入——本叶唯一写入口聚合，不暴露裸槽引用）
fn GenSlotBump(HandleSlotRef)             // [Game]；Unregister 代际递增（在飞查询经代际结构性消解）
fn GenSlotValidate(NavMeshHandle) -> RecordRef?
                                          // [Any]；句柄 epoch 与槽内 epoch 无锁比对；不符 → 空可选值
                                          //  （旧句柄失效）；O(1) 零分配——NV-6 唯一数据供给缝入口
fn ReadInstanceState(RecordRef) -> NavMeshState   // [Any]；原子 u8 读（THR-R03）；
                                          //  未 Ready → NV-6 转 0x0011_0004 表达
fn TakeBakedView(RecordRef) -> BakedView  // [Any]；baked 只读不可变视图 + NV-5 预构建空间索引
                                          //  只读引用（§3.2 不可变性契约——零写入、无锁）；
                                          //  视图生命周期 = 句柄代际有效期内单次查询
```

### 2.3 常驻记账（[Game] 写面）

```
fn AccountResident(RecordRef, u64 bytes) -> ErrorCode
                                          // [Game]；注册时点记账；累计 > meshResidentBytesCap →
                                          //  0x0011_0007 拒绝（本记账调用在 Record 落槽前的预检路径）
fn ReadResidentBytes() -> u64             // [Any]；NavStats.residentBytes 数据面（NV-7 拉取）
```

- **线程约束**：逐 API 已标注——Record.state 原子 u8（[Game] 写侧翻转 / [Any] 读取，THR-R03）；NavGenerationSlot 单写多读原子槽（[Game] 写 = Register/Unregister/发布点；[Any] 读 = epoch 无锁比对）；RegisterBlob/Unregister/ExportBlob/记账 [Game] 主控；failure 发布契约对齐 Asset §3.1（state 翻转 Failed 前完成写入并此后不可变）；跨线程调用未标注接口走消息队列（THR-R01）。
- **ABI 稳定标记**：NavMeshHandle 语义 / .knav blob 版本头校验契约 / 0x0011_0007/0008 编号 = v1-frozen；blob 内存形态细节（§3.2）/ HandleTable 槽结构 / 摘要算法选型 = internal；BakedView 形态 = internal（仅模块内供给缝）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

### 3.1 存储结构

```
NavMeshStore { HashMap<InstanceId, Record>; HandleTable<NavMeshInstance> }   // Owner=Navigation，[Game]
Record { state: NavMeshState（原子 u8——发布点翻转、[Any] 读取，THR-R03）;
         failure: FailureInfo?（发布契约：Failed 前写入、此后不可变）;
         baked: OwnedBuffer（烘焙产物只读驻留——发布后零写入，§3.2 不可变性契约）;
         generation（句柄代际——校验解析结构 = NavGenerationSlot） }
NavGenerationSlot（HandleTable 槽内嵌原子 epoch 计数槽——单写多读原子槽形态）
                                          // 模块自持结构，对齐 Asset GetLoadState [Any] +
                                          //  Record.state 原子 u8 同族先例；写侧 = [Game] 唯一
                                          //  执行点，读侧 = [Any] 无锁比对（结构性依据：原子槽
                                          //  单写多读并发安全，无需锁面）；非既成 Core 设施
```

### 3.2 blob 内存形态（internal）与不可变性契约

- .knav blob 内存形态：版本头（magic/版本号/摘要）+ 体素参数 + 多边形网格 + 邻接表 + 空间索引段——**编号/子格式登记归 NV-ARB-8（Asset 侧批处理），本叶不预设编号**（撞号收口口径见头部内化清单）；解码产物 = baked OwnedBuffer，Tag=Navigation；
- **不可变性契约（查询并发安全的结构性基础）**：baked 在发布点后只读零写入（运行时动态更新不在 v1 职责）——查询侧对 baked 全部只读访问、实例间互不影响、查询路径无锁；
- **所有权**：Record 归实例表；baked 归 Record；无 GPU 资源（烘焙产物纯 CPU 数据，不入 Asset 显存账本）；常驻字节记账本叶自持，受 meshResidentBytesCap 硬顶（0x0011_0007）；
- **生命周期**：RegisterBlob（解码 + 落槽 + 代际落地 + Ready 发布）→ 存续期（只读查询面）→ Unregister（GenSlotBump 代际递增 → 在飞查询结构性消解 → baked 释放 → 槽回收）；
- **指针/引用约束**：
  - **禁止持有**：Entity/组件指针/场景对象引用任何形态；JobSystem 句柄（零异步面）；
  - **禁止跨 Unregister 缓存**：baked 内部结构裸指针一律不逃出 BakedView 边界（NV-6 持 NavMeshHandle 经代际校验访问，外部零裸指针通路——§3.1 顶层详设禁持条款承接）；
  - failure 发布契约：Failed 前写入且此后不可变（二次写入拒绝），与 state 翻转配对。

---

## 4. 关键时序流程

- **初始化（被 NV-7 编排）**：StoreInit（实例表/句柄表预分配，一次性，Tag=Navigation）→ 常驻记账清零 → 返回；预算并入 Init <50ms 总额；
- **注册时序（blob 路径）**：上层经 Asset Load\<NavMeshData\>（ASSET-R02 异步，本叶零调用点）取字节块 → RegisterBlob：校验（0008 路径）→ 解码 → 常驻预检记账（0007 路径）→ Record 落槽 + GenSlotPublish 代际落地 → state 原子翻转 Ready；
- **发布时序（烘焙路径，被 NV-3 驱动）**：NV-3 TakeBuildResult → 本叶注册缝（baked 落 Record + GenSlotPublish 代际落地 + Ready 发布）→ 返回 NavMeshHandle；BuildRecord 终结归 NV-3；
- **查询供给时序（被 NV-6 驱动）**：GenSlotValidate（[Any] 无锁）→ 失效 → 空可选值（NV-6 转通用段 NotFound）；有效 → ReadInstanceState（未 Ready → NV-6 转 0x0011_0004）→ TakeBakedView 只读视图；
- **每帧更新**：无帧钩子（零固定开销）；
- **销毁（被 NV-7 编排，THR-R09 导航段）**：逐项 Unregister（GenSlotBump）→ baked 全释放 → 记账清零；无 IO 线程、无自有持久化队列排空项（零文件 IO）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| blob 注册校验失败（magic/版本/摘要违约） | RegisterBlob → 0x0011_0008 NavMeshFormatInvalid（格式契约违约；区别于通用段 CorruptData 字节损坏语义） | 拒绝注册，不影响既有实例 |
| 常驻超限 | AccountResident 预检 → 0x0011_0007 CapacityExceeded | 拒绝注册 + 面板告警；上层卸载低优先级实例后重试 |
| 代际失效句柄访问 | GenSlotValidate epoch 不符 → 空可选值（NV-6 转通用段 NotFound） | 结构性悬垂消灭（MEM-R04）；上层跳过该次寻路（降级归上层） |
| 查询时实例未就绪 | ReadInstanceState ≠ Ready → NV-6 转 0x0011_0004 NavMeshNotReady | NV-6 侧降级表达（本叶只供状态事实） |
| 查询与 Unregister 竞态 | 代际句柄结构性消解：撤销先 GenSlotBump 递增代际，在飞查询持旧代际 → 返回失效 | 不崩溃、无撕裂（baked 只读不可变 + 代际双重保证） |
| 解码 OOM | RegisterBlob → 通用段 OutOfMemory；半成品缓冲回滚释放 | 既有实例不受影响；不崩溃 |
| ExportBlob 目标 arena 容量不足 | 通用段错误返回（arena 契约，MEM-R02） | 上层扩容重试；baked 不受损 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| GenSlotValidate | O(1)，≤0.1µs，零分配 | [Any] 查询供给缝入口，每查询一次 |
| ReadInstanceState / TakeBakedView | O(1)，零分配 | 视图为 span 形态零拷贝 |
| RegisterBlob 校验 | O(blob 字节数)（摘要计算主导），≤10ms @16MB blob | 注册路径一次性，非稳态热点 |
| Unregister | O(1)（代际递增 + 缓冲释放记账） | — |
| 常驻上限 | ≤meshResidentBytesCap（默认 64MB），Tag=Navigation（NV-ARB-2=C 内化） | 超限拒绝（0x0011_0007） |
| 本叶稳态堆分配 | 查询供给缝 0（Register/Export 为一次性分配面，Tag=Navigation） | MEM-R05 |

- **热点**：GenSlotValidate（每查询入口）、baked 视图 span 构造；
- **复杂度**：全部原语 O(1) 摊还（校验/解码 O(blob)）；
- **压测指标**：满载 64MB 实例集下 GenSlotValidate p99 <0.2µs；注册/注销/查询三方并发 TSAN 干净（顶层详设 §6 压测项的存储面分量）；Unregister 与在飞查询竞时代际消解正确率 100%（结构验证）。

---

## 7. 序列化/持久化规则

- **本叶无自有文件持久化**（零文件 IO 勘误口径：落盘归上层经 assetc/工具链、加载归上层经 Asset Load 面——本叶零 Load 调用点、LoadSync 零调用点）；
- **.knav 编解码为内存伴随面**：blob 校验（magic/版本/摘要）与值语义编解码实现归本叶（注册入口/ExportBaked 出口），字节块进出均为调用方提供/取走——本叶只对内存形态负责；
- **子格式登记（NV-ARB-8 承接，非本叶产物）**：Asset §2.2 NavMeshData 形态行 + Asset §7 .knav 子格式行 + 迁移器归属 Asset 面；**编号 = 下一可用顺延号，以 Asset §7 批处理落账分配为准；撞号收口 = 0x0002_0005 登记序 Audio 在先（AU-ARB-3 已主张），navigation 子格式编号顺延勘误，changelog 收口规则落账——本叶不预设编号、不自行回填 Asset 登记表**；
- 版本迁移遵守 Core §7 统一迁移器规则（迁移器归属 Asset 面，本叶解码入口仅按版本头分发）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | RegisterBlob 合法 blob → Ready + 句柄有效 + 常驻记账准确；ExportBlob 往返等价（Register(Export(x)) 语义对账）；代际落地/递增/校验全链；烘焙路径发布缝（NV-3 调 GenSlotPublish）句柄可用 |
| 边界 | meshResidentBytesCap 恰好等于累计值 → 通过（边界含）；+1 字节 → 0007 拒绝；同实例重复 Register（独立 blob）→ 独立 Record 独立代际；Unregister 后同槽位重注册代际递增（旧句柄不复用） |
| 异常 | 魔数违约/版本违约/摘要违约 → 0008（与通用段 CorruptData 三向区分断言）；解码 OOM 注入 → 半成品零泄漏；Unregister 后旧句柄 GenSlotValidate → 空可选值；未 Ready 实例 TakeBakedView → 状态事实返回（NV-6 转 0004） |
| 并发 | 多线程并发 GenSlotValidate/ReadInstanceState/TakeBakedView 同实例 TSAN 干净（只读不可变性验证）；Unregister 与在飞 TakeBakedView 竞时代际消解（NavGenerationSlot 单写多读原子槽验证）；RegisterBlob 与并发查询其他实例隔离性；state 发布点 THR-R03 可见性（[Any] 轮询读断言） |
| 性能 | 满载 64MB 实例集 GenSlotValidate p99 回归；注册路径摘要耗时回归 |
| 合规 | 零文件 IO 符号扫描；LoadSync 零调用点（ASSET-R02 机读核对）；Asset Load 直调 = 0；零 JobSystem 提交符号（零异步面）；零事件/回调符号（NV-ARB-4=①A）；DEP-R11 + 无边即禁全集符号扫描；MemTag 全量归属（分配全量 Tag=Navigation）；零虚构 Core 设施（无"经 Core 代际管理器"表述残留——NavGenerationSlot 自持落名） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

> 以下均为本叶 internal 面（不触碰模块边界、DAG 边集、v1-frozen 签名与宪法禁边），可判定倾向；涉及冻结面/宪法触碰的候选不预设结论。

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NV-STO-1 | blob 摘要算法：FNV-1a 64 vs xxHash64 vs CRC32 | A=xxHash64（质量/速度均衡）；B=FNV-1a（实现最简）；C=CRC32（通用性） | RegisterBlob 校验耗时、blob 版本头布局 | 倾向 A（16MB blob ≤10ms 预算内三者均达标，取质量上限） |
| NV-STO-2 | blob 内存形态：版本头+偏移表（分段寻址） vs 固定顺序段 | A=偏移表（向前兼容只增段——.knav 编号顺延勘误后的版本演进友好）；B=固定序（解码最简，演进需重排） | NV-ARB-8 版本迁移器对接面 | 倾向 A（与 A-ARB-5 方案 B"字段只增不改位宽"先例同构） |
| NV-STO-3 | NavGenerationSlot 与 Record.state 的关系：同槽双原子字段 vs 分离双槽 | A=同槽（校验一次原子读取两事实，供给缝最少触碰）；B=分离（各自独立演进，但校验需两次读） | NV-6 供给缝路径、THR-R03 发布点 | 倾向 A |
| NV-STO-4 | HandleTable 槽结构：chunk 分块数组 vs 逐槽独立分配 | A=chunk 分块（预分配友好、Locality 好）；B=逐槽（碎片少但分配次数多） | Init 预分配、常驻记账 | 倾向 A（一次性预分配口径对齐） |
| NV-STO-5 | 常驻记账时点：落槽前预检（当前） vs 落槽后回滚 | A=预检（拒绝零副作用）；B=后回滚（需补偿释放路径） | 0007 触发路径 | 倾向 A |
