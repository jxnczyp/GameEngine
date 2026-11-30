# Asset 叶子详设：AS-1 GUID 基元（guid）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，批次 3）**
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 W-A1/W-A2 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> 上位文档：[asset_module_detailed_design.md](../asset_module_detailed_design.md) v1.3 §2.1（Guid/文本往返逐字）、§7 "GUID 稳定性"段（哈希生成幂等）· 拆分：[split_L1.md](split_L1.md) §3 AS-1 行（v1.0，收口评审通过 2026-11-29）
> 宪法锚点：ASSET-R01（资源引用一律 Guid 文本）· DEP-R08（stb/tinygltf 白名单**不含本叶**）· API-R04
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈180 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责
Guid 值类型的全部**纯函数**：内容哈希→Guid 生成（导入期）、文本往返、Null 安全语义。零状态、零 IO、零线程操作——全 Asset 模块的最底层叶子（无模块内出边）。

### 1.2 做什么 / 不做什么
- **做**：
  - `Guid{u64 hi; u64 lo}` 16B 布局与 `Guid::Null` 常量（**v1-frozen 唯一定义点 `asset_guid.h`**）；
  - `GenerateGuidFromContent`：导入期内容哈希→Guid 生成（幂等性 = AS-10 导入器幂等与 AS-9 `.guid` 固化的共同根基）；
  - `GuidToString`（FixedStr16，32 个 hex 字符）/ `GuidFromString`（严格 32 hex 校验，含大小写规范化）；
  - Null 语义：Null 与任何 Guid 的相等/比较/哈希安全；`IsNull(Guid)` 谓词；
  - 自检辅助：内部一致性诊断（仅测试与 Debug 断言路径使用，非对外契约）。
- **不做**：
  - `.guid` 元文件读写（AS-9）；
  - 注册表查找/句柄符号（AS-2）；
  - 任何文件 IO、线程创建、时钟/随机源访问（纯函数红线——幂等性的前提）；
  - stb/tinygltf 等**任何第三方库**（DEP-R08 机读白名单不含本叶）。

### 1.3 允许依赖
- 模块内：无（最底层）；
- 模块级：**仅 Core**（哈希原语、字符串/FixedStr16、Result）。

### 1.4 禁止依赖 / 禁止调用清单
- RAHI / Math / Profiler / Renderer / ECS / Scene / Physics / Editor / App / Streaming 一切符号；
- 文件 IO / 线程 / 时间原语（幂等纯函数红线）；
- 注册表 / 句柄 / Hook 契约头符号（asset_handle.h、asset_type_hooks.h、asset_formats.h、asset.h 均禁 include）；
- stb / tinygltf / 其他第三方库（DEP-R08 白名单不含本叶）。

---

## 2. 对外公开 API 契约

> 本叶 API 即模块级契约头 `asset_guid.h` 的内容（v1-frozen，逐字对齐详设 §2.1）；消费方 = AS-2/AS-3/AS-9/AS-10（模块内）+ 模块外经 `asset.h` 聚合头间接获得。线程标注 [Any]（纯函数无共享状态）。

```
// ── 值类型（v1-frozen，16B，POD，值语义）──
type Guid { u64 hi; u64 lo }
constants: Guid::Null                     // { 0, 0 }；语义 = "无资源"，注册表对 Null 的
                                          //  提交一律拒绝（拒绝语义归 AS-11/AS-2，本叶只提供常量）

// ── 文本往返（v1-frozen，详设 §2.1 逐字）──
fn GuidToString(Guid) -> FixedStr16       // [Any]；输出 "0123456789abcdef0123456789abcdef"
                                          //  （32 小写 hex 字符，无分隔符）；O(1)，零分配
fn GuidFromString(string_view) -> Result<Guid>   // [Any]
                                          //  输入容错：仅接受恰好 32 个 hex 字符（大小写均接受，
                                          //  输出统一小写规范化）；非法字符/长度不符/空串 →
                                          //  Result 失败（错误码 Core 通用段 InvalidArgument 语义）
                                          //  注意：Null 文本形式可往返（"000...0" → Guid::Null）

// ── 导入期内容哈希生成（v1-evolving 增补位；仅 AS-10/assetc 消费）──
fn GenerateGuidFromContent(span<const byte> content) -> Guid   // [Any]（工具线程安全）
                                          //  纯函数：相同 content 必产相同 Guid（幂等红线）；
                                          //  空 content 合法（产确定值，非 Null——生成器保证
                                          //  值域排除 Null，见 §3 冲突处理）

// ── Null 语义谓词（v1-frozen）──
fn IsNull(Guid) -> bool                   // [Any]
fn GuidEquals(Guid, Guid) -> bool         // [Any]；Null 参与：Null==Null 为真

// ABI 稳定标记：Guid/FixedStr16 文本形式/Null 常量 = v1-frozen；
// GenerateGuidFromContent 签名 = v1-evolving（随导入器落地评估升档；算法改变 = 破坏幂等，
//   属于破坏性变更，走仲裁，不属只增通道）
```

- **错误码**：本叶只产生 `GuidFromString` 的参数校验失败（复用 Core 通用段 InvalidArgument 语义）；**不私增 0x0005_xxxx 编号**（Asset 段编号权归 AS-11 `asset_errors.h`）。
- **线程约束**：全部 API [Any]，无内部同步原语；并发调用同一输入结果逐字节一致（幂等性测试项）。
- **ABI 稳定标记**：Guid 布局 16B POD、Null 常量值、FixedStr16 文本格式 = v1-frozen（05 §2.4 锚定）；任何增改走仲裁。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **自有状态：无**。本叶是全模块唯一"零自有状态"叶子（纯函数集），无注册表、无缓存、无全局量；
- **所有权**：Guid 为 16B 值类型，传值拷贝，无指针/引用所有权问题；`GenerateGuidFromContent` 对输入 span 只读借用（不持有、不拷贝超出调用期）；
- **生命周期**：无（无创建/销毁对象）；Guid 值生命周期由持有方（Record/.guid 文本/导入清单）决定；
- **指针/引用约束**：`GenerateGuidFromContent` 输入 span 生命周期仅限调用期（契约声明：函数返回后不得再解引用该 span）；
- **哈希生成算法约束（幂等性根基）**：生成器 = Core 哈希原语对 content 的两次独立域分隔哈希（hi/lo 各自带域标签），保证：① 同输入恒同输出；② 输出值域排除 Guid::Null（若哈希结果恰为 Null，则以确定规则偏移一次后取值——偏移规则本身确定，不破坏幂等）；③ 算法冻结入本文档（升级 = 破坏既有 .guid，走仲裁）。

---

## 4. 关键时序流程

> 本叶无初始化/更新/异步/销毁流程（纯函数叶，无生命周期）。

- **生成时序（导入期，调用方 = AS-10）**：assetc 读取源资产 → 产出运行时格式 content → `GenerateGuidFromContent(content)` → Guid 随 AS-9 `.guid` 元文件固化 → 重导同源资产（content 字节一致）→ 同 Guid（幂等闭环）；
- **消费时序（运行期，调用方 = AS-2/AS-9）**：注册表以 Guid 为 HashMap 键（AS-2）；`GuidToString` 仅用于序列化文本（ASSET-R01）/调试日志；`GuidFromString` 用于清单解析（AS-9）与开发期输入；
- **无异步流程**：全部同步纯函数；无销毁流程。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| GuidFromString 非法输入（长度≠32/非 hex 字符/空串） | Result 失败（InvalidArgument 语义），返回值未定义态不得使用 | 调用方（AS-9 清单解析）→ 资源 Failed{NotFound} 链；不静默返回 Null（防 Null 误吞真实错误） |
| Null 作为业务输入提交（Load/Register 等） | 本叶仅提供 `IsNull` 谓词；拒绝判定归 AS-2/AS-11（0x0005 段具名失败） | — |
| 哈希碰撞（两不同 content 同 Guid） | 概率性事件，不做运行时检测；防线 = 生成器哈希域分隔 + 导入期"同 Guid 不同源路径名"告警（AS-10 导入侧职责） | 不降级——碰撞即引用污染，须人工处置 |
| 纯函数禁令违反（本叶出现 IO/线程/时钟访问） | 合规扫描（§8）直接失败 | — |

- **降级策略**：本叶无降级路径（无外部依赖可失败；Core 原语为编译期契约）。**不静默**原则体现：FromString 失败必显式上抛。

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| GuidToString / GuidFromString / IsNull | O(1)，<100ns，零分配 | 调试日志高频路径（MEM-R05 每帧路径零分配的间接相关项） |
| GenerateGuidFromContent | O(n)，n=content 字节数；导入期一次性，无运行时预算 | 吞吐目标 ≥1GB/s（单线程，导入工具侧体验项，非运行时红线） |
| 哈希质量 | 消费方（AS-2 HashMap）摊还 O(1) 的前提 = 生成值在 128 位空间近似均匀；导入期对 10 万级资产集做分布偏度抽检 | AS-2 注册表性能的间接保障 |
| 常驻内存 | 0 | 零状态 |

- **热点**：GuidToString（调试/序列化）、GenerateGuidFromContent（导入批处理）；
- **压测指标**：导入器幂等压测（详设 §6）中"同源资产重导 → hash/GUID 稳定"项由本叶生成器提供根保证；10 万资产集生成总耗时报表（导入器回归基准附带）。

---

## 7. 序列化/持久化规则

- **本叶不执行任何序列化/持久化**（.guid 元文件读写归 AS-9）；
- 本叶**产出**序列化的规范形式：Guid 文本 = FixedStr16 的 32 hex 小写（ASSET-R01"资源引用一律 Guid 文本"的格式权威）；AS-9/AS-10 写出的 Guid 字段必须经 `GuidToString` 产生、经 `GuidFromString` 解析（往返闭环 = 测试项）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 文本往返（随机 1 万 Guid 全往返一致）；GenerateGuidFromContent 幂等（同输入两次生成逐字节相等）；Null 常量值 = {0,0}；Equals/IsNull 基本语义 |
| 边界 | 空 content 生成（确定值且 ≠Null）；1 字节 content；大 content（64MB span）生成；FromString 大写输入规范化输出小写；"000...0" 文本 ↔ Null 往返 |
| 异常 | FromString 长度 31/33/0；含非 hex 字符（g、空格、'-'分隔符拒绝）；Null 输入下全 API 安全（ToString(Null) 合法、生成器值域排除 Null） |
| 并发 | 同输入多线程并发 GenerateGuidFromContent / GuidToString 结果逐一致（纯函数无共享态断言，TSAN 干净） |
| 哈希质量 | 10 万合成 content 生成值 Null-碰撞率=0、hi/lo 分布偏度抽检阈值内；域分隔验证（同 content 加不同域标签结果不同） |
| 合规 | 本叶编译单元零 RAHI/Math/Profiler/stb/tinygltf 符号引用扫描；零文件 IO/线程原语扫描（DEP-R08 白名单不含本叶 + 幂等红线） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| G-1 | GenerateGuidFromContent 算法载体：复用 Core 通用哈希原语（域分隔双哈希）vs 引入专用 128 位哈希（如非加密 MD5 类裁剪版） | A=Core 原语复用（零新增第三方/零新边）；B=专用 128 位哈希（碰撞空间更优，但引入非白名单算法实现，DEP-R08 边界存疑） | AS-10 幂等红线、AS-2 HashMap 分布、DEP-R08 | 倾向 A（Core 原语 + 域分隔已满足 10 万级资产集；B 仅当 AS-10 大规模压测出现碰撞告警时立仲裁工单） |
| G-2 | FromString 输入容错口径：严格 32 hex（当前）vs 接受连字符分组格式（8-4-4-4-12 类） | A=严格 32 hex；B=扩展分组格式（方便人读，但出现多规范形式破坏往返唯一性） | AS-9 清单解析、ASSET-R01 格式权威 | 倾向 A（单一规范形式；人读需求由工具侧格式化，不入契约） |
| G-3 | GenerateGuidFromContent 档位：当前 v1-evolving 是否随 AS-10 首版落地直接升 v1-frozen（导入产物固化后算法即不可变） | A=保持 evolving 待 AS-10 落地评估；B=提前冻结 | ABI 表、.guid 长期稳定性 | 倾向 A（随实现落地评估升档，与 RegisterMigrator 同口径） |
