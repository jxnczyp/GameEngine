# Asset 叶子详设：AS-7 迁移器链（migrator）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，批次 3）**
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 W-A1/W-A2 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> 上位文档：[asset_module_detailed_design.md](../asset_module_detailed_design.md) v1.3 §2.9 全部（RegisterMigrator 语义/失败终态逐字）、§7 版本兼容策略（**方案 B 落点**）、§5 版本不匹配行（失败码口径对齐）、§8 版本迁移行 · 拆分：[split_L1.md](split_L1.md) §3 AS-7 行 + §5 迁移链用例落位表
> 宪法锚点：Core §7 统一迁移器规则（**A-ARB-5 已决议 2026-11-28：方案 B——一切运行时格式均配迁移器，迁移器为正式实现项，非预留接口位**）· API-R04（不静默降级/不回退）· THR-R04（[IO] 纯数据变换）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈280 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责
运行时格式版本迁移的**唯一执行者**：迁移器注册表（落库）、链式执行引擎（vN→vN+1 逐级、不跳步、整链幂等）、MigratorMissing/MigrationFailed 两类失败终态产出、内置迁移器实现（A-ARB-5 方案 B 正式实现项）。

### 1.2 做什么 / 不做什么
- **做**：
  - RegisterMigrator **落库**（幂等覆盖同 (schemaId, fromVer)；**API 签名对外归 AS-11 `asset.h`**，落库与执行归本叶）；
  - 链执行引擎（AS-3 解码前 [IO] 调用位：按 Record 版本逐级迁移 vN→vN+1→…→vCurrent；重复加载同 Record version==vCurrent 直通不二次迁移）；
  - 失败终态区分：链缺失 → 0x0005_0007 MigratorMissing；链完整执行失败 → 0x0005_0008 MigrationFailed；**不静默降级、不回退 Unloaded**（API-R04 禁令）；
  - [IO 线程] 纯数据变换契约执行（不触 GPU/句柄）；
  - 内置迁移器（.ktex/.kmesh/.kmat/.kanim 各版本；v1→v3 合成用例集的正式实现位）。
- **不做**：schema 布局定义（AS-9 `asset_formats.h` 唯一）、版本判定来源（Record.version 读自 AS-2，经 AS-3 管线调用边界供入）、对外注册 API 签名（AS-11）、调用时机编排（AS-3）、迁移器 UI（tools/）。

### 1.3 允许依赖
- 模块内：AS-9（**仅 `asset_formats.h` schema 布局契约头**，不含 IO 面）；
- 模块级：Core（缓冲/FrameArena/错误码语义）。

### 1.4 禁止依赖 / 禁止调用清单
- Renderer/ECS/Scene/Physics/Editor/App/Streaming 一切符号；
- RAHI/GPU 一切触碰（纯数据变换红线）；
- AS-2/AS-3 私有头（版本入参与结果回传经 AS-3 管线调用边界）；
- 静默降级/回退重载（API-R04 禁令）；
- 跳步执行/自研"整库重导"捷径（**A-ARB-5 方案 B 决议禁止**——逐级不跳步为结构保证，§2 注册校验）；
- Scene 迁移器注册表触碰（双模块各自自有，命名/签名一致即可——split_L1 禁令）。

---

## 2. 对外公开 API 契约

> 模块内消费面（注册落库被 AS-11 编排调用；链执行被 AS-3 [IO] 调用）；对外签名唯一定义点在 AS-11 `asset.h`（RegisterMigrator，v1-evolving，与 Scene §7 命名/签名双模块一致）。错误码编号权归 AS-11 `asset_errors.h`。

```
// ── 注册落库（AS-11 RegisterMigrator 下发面）──
fn RegisterMigratorStorage(schemaId: u32, fromVer: u32, toVer: u32, fn: MigratorFn) -> ErrorCode
    // [Game]（初始化期）；幂等：同 (schemaId, fromVer) 覆盖旧项（详设 §2.9 逐字）；
    //  toVer != fromVer+1 → 注册拒绝（不跳步的结构保证）；toVer 超 asset_formats.h vCurrent → 拒绝
// ── 链执行（AS-3 解码前 [IO] 调用位）──
fn RunMigrationChain(schemaId: u32, fromVer: u32, blob: OwnedBuffer) -> Result<OwnedBuffer>
    // [IO]；逐级 vN→vN+1（不跳步）；整链幂等（对同一输入重复应用整链结果逐字节一致）；
    //  任一相邻级未注册 → Err(0x0005_0007 MigratorMissing)；
    //  链完整但执行失败（结构校验不通过/变换非法）→ Err(0x0005_0008 MigrationFailed)；
    //  fromVer==vCurrent → 直通返回原 blob（零拷贝语义，重复加载不二次迁移的执行位）
fn QueryChainComplete(schemaId: u32, fromVer: u32, toVer: u32) -> bool
    // 诊断面（启动期自检/面板可视化链缺口）
fn ChainCovered(schemaId: u32, fromVer: u32) -> bool
    // AS-3 快速判定位：该 (schemaId, fromVer) 起点链是否完整（缺省直达失败路径）

type MigratorFn = fn(input: byteSpan, scratch: FrameArena) -> Result<OwnedBuffer>
    // [IO] 纯数据变换：禁触 GPU/句柄/文件/全局可变态；输出 Tag=Asset OwnedBuffer；
    //  单级迁移必须幂等（同输入重复应用结果逐字节一致——整链幂等的前提）
```

- **线程约束**：注册落库 [Game]（初始化期单写者）；RunMigrationChain [IO]（THR-R04）；注册表运行期只读（Init 后冻结——重注册仅初始化期，详设 §2.9"初始化期"口径）；
- **ABI 稳定标记**：RegisterMigrator 对外签名 + MigratorMissing/MigrationFailed 失败码 = v1-evolving（随迁移器实现落地评估升档，详设 §2.8 口径）；本叶落库/执行签名 = internal；MigratorFn 签名档位见 §9 M-3。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
MigratorRegistry { HashMap<(schemaId, fromVer), {toVer, MigratorFn}> }
    // 键 = (schemaId, fromVer)；值含 toVer（校验 = fromVer+1）与函数指针；Init 后冻结只读
ChainCache { per-(schemaId, fromVer) 链完整性位图 }   // 注册期一次性推导，运行期 O(1) 查询
```

- **所有权**：注册表归本叶（Tag=Asset）；MigratorFn 指针生命周期 = 注册方保证 Init→Shutdown 存活（内置迁移器为静态实现体；外部注册方契约同 AS-2 Hook 指针口径）；
- **生命周期**：注册表随 Init 建 / 进程级存续（迁移器注册表保留至进程级——对齐 Scene S-5b 口径）；blob 缓冲归调用链（入参所有权归 AS-3/调用方，返回值一次性移交）；
- **指针/引用约束**：MigratorFn 为纯数据变换函数指针，禁止闭包捕获可变态；input byteSpan 只读借用（调用期内有效）；scratch FrameArena 由 AS-3 提供，禁止跨任务持有；
- **内存**：注册表节点 Tag=Asset；迁移产出缓冲 Tag=Asset（OwnedBuffer 一次性移交链）。

---

## 4. 关键时序流程

- **初始化（AS-11 编排）**：注册表构造 → **内置迁移器落库**（.ktex/.kmesh/.kmat/.kanim 各已实现版本级——A-ARB-5 方案 B 正式实现项）→ 链完整性自检（ChainCovered 全集扫描，缺口 = 启动期警告日志，非失败）→ 冻结；
- **加载时迁移（详设 §2.9/§4.2，AS-3 [IO] 调用位）**：[IO] 读包 → hash 校验 → **RunMigrationChain(schemaId, Record.version, blob)**（Record.version 供入经 AS-3 管线边界，来源 AS-2）→ 逐级执行 → 产出 vCurrent blob → loader 解码（AS-6）→ 装配（AS-5）；Record.version==vCurrent → 直通（重复加载不二次迁移）；
- **外部注册时序（开发期/扩展类型）**：AS-11 RegisterMigrator 签名下发 → RegisterMigratorStorage 落库（幂等覆盖/相邻级校验）→ 链位图重推导（仍限初始化期）；
- **无每帧更新流程**；**销毁（进程级）**：注册表随进程关停释放（指针存活期由注册方契约覆盖）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 链缺失——跳级缺中间级（v1→v3 缺 v2→v3） | RunMigrationChain → Err(0x0005_0007 MigratorMissing) | Failed 终态经 GetFailure 原因链可查（API-R04）；不静默降级、不回退 Unloaded |
| 链缺失——末级缺（v2→vCurrent 缺） | 同上 0x0005_0007（两类形态同码，message 区分位置） | 同上 |
| 链完整但执行失败（结构校验不通过/变换非法） | Err(0x0005_0008 MigrationFailed) | 同上；两类终态**显式区分**（详设 §2.9 口径） |
| scratch 耗尽（超大资产迁移） | Err(0x0005_0008 MigrationFailed)（资源不足归入执行失败，不静默） | 不降级为跳过迁移 |
| 注册跳级（toVer ≠ fromVer+1）/ toVer 超 vCurrent | 注册拒绝（具名失败，初始化期暴露） | 不跳步的结构保证 |
| 迁移器线程契约违例（触 GPU/句柄/文件） | Debug 断言 + 合规扫描（§8）；运行期不可检部分为评审义务 | — |
| 同 Record 并发重复迁移触发 | 单 Record 迁移执行经 AS-3 管线在途去重（同 Guid 复用在途 Record——AS-3 SubmitLoad 语义），本叶无并发同键执行 | — |

- **降级策略**：本叶**零静默降级**（API-R04/A-ARB-5 方案 B 双重锚定）；失败一律终态化并沿 AS-3 传播链保留最深失败码。

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 链完整性查询 | O(1)（位图） | 加载热路径前置判定 |
| 单级迁移 | O(资产字节数)（线性变换为主） | [IO] 线程执行，不占主线程预算 |
| 整链执行 | O(级数 × 资产字节数) | v1→v3 合成用例集回归基准项 |
| 直通判定 | O(1) | version==vCurrent 零拷贝 |
| 分配 | scratch=FrameArena；产出 OwnedBuffer 一次性 | MEM-R01 |

- **热点**：字节级变换主循环（逐级 memcpy/字段重排）；
- **压测指标**：v1→v3 多级链（1GB 级资产）总耗时回归基准；整链幂等性断言（同输入双跑逐字节一致）；重复加载同 Record 零二次迁移（计数探针）。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（迁移为内存内纯变换；磁盘读面归 AS-9）；
- 唯一关联：schema 布局/版本字段/vCurrent 常量的**唯一来源 = AS-9 `asset_formats.h`**（本叶消费不定义——§9 M-4）；字段只增不改位宽、废弃字段保留编号的演进原则由 AS-9 守护，本叶迁移器按该原则编写。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | ① 多级链逐级执行不跳步（v1→v2→v3，中间产物序列断言）且整链幂等（对同一 v1 输入重复应用整链结果不变）；重复加载同 Record 不二次迁移（version 直通——**跨 AS-2 集成断言**）；内置迁移器四格式各版本级逐级回归 |
| 边界 | fromVer==vCurrent 直通零拷贝；单级链（v1→v2）；注册表幂等覆盖（同 (schemaId, fromVer) 旧项被替换）；链位图重推导一致性 |
| 异常 | ② 链缺失两形态（跳级缺中间级/末级缺）→ Failed{0x0005_0007} 经 GetFailure 原因链可查（**AS-2 发布契约集成**）+ 依赖传播链保留最深失败码（**AS-3 集成**）；③ 链完整执行失败（结构非法注入）→ Failed{0x0005_0008}（同上双集成）；注册跳级拒绝；toVer 超 vCurrent 拒绝；两类失败码显式区分断言 |
| 并发 | 不同 Guid 多 IO 线程并发迁移（注册表只读并发安全，TSAN）；同 Guid 在途去重（零同键并发执行）；schema 输入构造用 AS-9 `asset_formats.h` 合成 v1/v2/v3 数据 |
| 性能 | 1GB 级 v1→v3 链回归基准；整链幂等双跑断言；直通 O(1) 探针 |
| 集成 | 与 AS-3：解码前 [IO] 调用位时序；与 AS-2：version 来源/发布契约；与 AS-9：asset_formats.h 合成数据闭环；与 Scene §8 口径合成用例逐条比对 |
| 合规 | RAHI/GPU 符号零引用；跳步执行路径零出现（结构保证断言）；静默降级/回退重载路径零出现（API-R04）；Scene 注册表符号零引用 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| M-1 | 链执行缓冲策略：逐级新缓冲（当前，幂等易证）vs 原地变换（省内存，需迁移器声明原地安全性） | A=逐级新缓冲（每级 OwnedBuffer 一次性移交，幂等天然成立）；B=原地（内存峰值降，但幂等证明复杂化、失败回滚不可行） | 内存峰值、整链幂等红线、失败语义 | 倾向 A（B 仅当超大资产内存压测实证峰值问题时立工单） |
| M-2 | 内置迁移器实现组织：按子格式单文件（当前）vs 通用变换原语库+薄壳 | A=单文件（v1 内置集小，直白）；B=原语库（.kmat/.kanim 版本膨胀后去重） | 本叶行数红线（~280 行）、可维护性 | 倾向 A（B 留作版本级数增长后的演进项，叶内重构不改边集） |
| M-3 | MigratorFn 签名档位：v1-evolving 随实现落地评估升档（当前，与 RegisterMigrator/GenerateGuidFromContent 同口径）vs 提前冻结 | A=随落地评估；B=提前冻结（实现期返工风险高） | ABI 表、外部扩展类型注册方 | 倾向 A |
| M-4 | vCurrent 判定来源：asset_formats.h 常量（AS-9 唯一，当前）vs 注册表动态推导（最高已注册 toVer） | A=常量（单一事实源，与 AS-9 schema 演进同步）；B=动态推导（新增未发布版本即生效，语义漂移风险） | AS-9 契约头、导入器产出对齐 | 倾向 A |
| M-5 | 与 Scene RegisterMigrator 一致性维护：命名/签名逐字对齐（评审闸门项，当前——split_L1 禁令口径）vs 抽跨模块公共契约头 | A=双模块各自自有+一致性比对；B=公共头（产生 Asset↔Scene 共享头归属问题，DEP 边界复杂化） | Scene §7/S-5b、模块级契约头面 | 倾向 A（一致性由 guardian 叶子评审比对承担；B 仅当双模块签名漂移实际频发时立工单） |
