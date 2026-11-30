# Scene 叶子详设：S-5a 编解码器（codec）

> 文档版本：v1.1（2026-11-28，module-designer 首版产出；v1.1 = 批次 2 叶子评审放行项回填）　评审状态：**评审通过（批次 2 叶子评审，2026-11-28）**（叶子精细设计闸门）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 上位文档：`docs/scene_module_detailed_design.md` v1.2 §2.4（FormatKind/双格式）、§3（8B 对齐条目）、§7（schemaId=0x0003、文本格式规则）、§8（往返/Guid/POD/损坏用例）
> 拆分文档：`docs/scene/split_L1.md` §3 S-5a 行、§4 依赖子图（拓扑序第 1 位）、§5 统一禁令
> 叶子标记：S-5a【叶子，停止拆分】· 持久化轴最底层 · 模块内零依赖 · 预估业务 C++ ≈340 行（**≤500 达标**）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 评审（无历史轮次） |
| R1 | 通过（批次 2 叶子评审，2026-11-28） | 63 叶全通过；本叶放行结论与倾向值回填见 §9 对应项（推荐结论留档可人工改判，LEAF-BATCH2-RELEASE 复用口径），无实质设计改动 |

---

## 1. 模块定位与边界

### 1.1 单一职责
双格式的**纯编解码**：缩进 JSON 超集文本（.kscene/.kprefab）与 .kbin 二进制的节点读写、资源 Guid 文本引用编解码、Math POD 块拷贝。**不认识实体/组件/关卡语义**——只认节点树与字节块。

### 1.2 明确不做什么
- 不做实体遍历与 ComponentSerializerHooks 分发（S-5b）；
- 不做版本迁移（S-5b）——本叶只**读写原始版本头字段**，不比较、不决策；
- 不做 Play 快照事务载体（S-5b）；
- 不理解任何组件字段语义（一切字段为不透明键值/字节块）；
- 不做格式 schema 演进决策（"字段只增不改位宽、废弃字段保留编号"的执行归 S-5b 迁移链）；
- 不做损坏数据的静默修复/截断（显式失败原则）。

### 1.3 依赖边界
- **允许依赖**：模块内无（序列化轴最底层）；模块级 Core（BinaryWriter/BinaryReader/Result/arena 语义）、Math（POD 类型块拷贝，MEM-R08 口径经 Math 类型定义）；
- **禁止依赖**：Renderer/RAHI/Physics/Editor/App 一切符号（banned_edges Scene 行 + X08）；**ECS/Asset 全部符号**（本叶无实体/资源概念，Guid 仅作文本处理）；版本迁移逻辑；组件字段语义。

---

## 2. 对外公开 API 契约

> 线程标注：全部 [Game]（与调用方同线程）；本叶为纯函数式无全局态，**不同实例可并发使用**（无共享可变状态）。
> ABI 档位：FormatKind 枚举 **v1-frozen**（详设 §2.4 定义落位本叶）；文本 Transform 字段名（position/rotation/scale）**冻结**；节点树视图 NodeTree 为 **internal**（结构演进不承诺，唯一定义点本叶契约头）。

```
enum FormatKind { TextDebug(.kscene/.kprefab), BinaryRuntime(.kbin) }   // 05 §3.2 双格式

// 节点树视图（编解码中间形态，内存归调用方 arena；非实体语义——节点/键值块/字节块三层）
type NodeTree { ... }                                    // internal；唯一定义点=本叶契约头

fn EncodeText(const NodeTree&, TextWriter&) -> Result<void>            // [Game]；缩进 JSON 超集写出
fn DecodeText(TextReader&, FrameArena&) -> Result<NodeTree>            // [Game]；近零分配解析（arena 承载）
fn EncodeBinary(const NodeTree&, BinaryWriter&) -> Result<void>        // [Game]；数据段 8B 对齐写出
fn DecodeBinary(BinaryReader&, FrameArena&) -> Result<NodeTree>        // [Game]
fn EncodeGuidRef(Guid, TextWriter&) -> Result<void>                    // [Game]；Guid→文本（ASSET-R01）
fn DecodeGuidRef(string_view) -> Result<Guid>                          // [Game]；文本→Guid
fn CopyMathPodBlocks(const NodeTree& src, NodeTree& dst) -> Result<void>
                                                       // [Game]；Math POD 块拷贝（MEM-R08 位精确）
// 版本头字段原语（只读写字段本身；校验与迁移决策归 S-5b）
fn ReadSchemaVersionHeader(Reader&) -> Result<SchemaVersionFields>     // [Game]
fn WriteSchemaVersionHeader(Writer&, SchemaVersionFields) -> Result<void>  // [Game]
```

- **错误码**：结构损坏/解析失败 → Result{0x0001 段 InvalidParam}（Core 通用段，不新增 Scene 段编号）；版本头**字段读取**失败同上；版本头**校验失败**（不匹配）的失败码归 S-5b 判定侧（复用 0x0005_0003，声明见 `scene_errors.h` 模块级契约头——本叶不引用判定）。所有 Scene 段编号唯一定义点 = `scene_errors.h`，本叶零私增。
- **约束**：签名级契约，无实现体；NodeTree 内存生命周期 = 调用方 arena（见 §3）。

---

## 3. 数据模型、所有权、生命周期、指针约束

| 项 | 规则 |
|---|---|
| NodeTree 所有权 | 归**调用方 arena**（FrameArena）——近零分配加载，arena 释放即全量回收；本叶不持有跨调用状态 |
| 生命周期 | Decode 产物有效期 ≤ arena 生命周期；Encode 消费输入的有效期 = 调用期间；无缓存、无惰性句柄 |
| 指针/引用约束 | 输出 span/视图全部指向调用方 arena 内存，禁止本叶内部分配后外借；"禁止缓存 Entity/组件指针"统一禁令在本叶**天然不适用**（无实体概念），以声明式禁令登记防越界 |
| 对齐 | 二进制数据段一律 8B 对齐写出（详设 §3 对齐条目）；Math POD 块按源布局位精确拷贝 |
| MemTag | 全部临时内存随调用方 arena，本叶无常驻内存；统一禁令中 Tag=Scene 口径与本叶无关（transition 上下文归 S-4） |

---

## 4. 关键时序流程

- **初始化**：无（纯函数层，无 Init/Shutdown，无注册表）；
- **编码时序**：调用方（S-5b）构建 NodeTree → EncodeText/EncodeBinary 单遍写出 → 校验和对齐收尾 → Result 返回；
- **解码时序（异步/同步均适用）**：Reader → ReadSchemaVersionHeader（仅字段读出）→ 结构解析（近零分配）→ 交叉引用（Guid 文本）解析 → NodeTree 返回；任何步骤失败即中止返回错误（不产出半截 NodeTree）；
- **销毁**：无（无资源）；arena 由调用方释放。

---

## 5. 异常失败路径与降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 文本结构损坏（非法 JSON 超集/嵌套不闭合） | DecodeText 显式失败 InvalidParam（带行列定位建议信息通道） | 不静默截断、不跳过 |
| 二进制位翻转/截断 | DecodeBinary 校验失败显式失败 | 不静默；损坏用例见 §8 |
| Guid 文本格式非法 | DecodeGuidRef 失败（不产出空 Guid） | 不静默 |
| 对齐违规输入 | DecodeBinary 显式失败 | — |
| arena 耗尽（OOM） | 透传调用方 arena 分配失败结果 | 本叶不做内存降级策略 |
| 未知字段/版本号 | **保留透传**（节点/字节块原样保留）——解释与迁移决策归 S-5b | 本叶不丢弃未知数据（字段只增原则的承载侧配合） |

**降级策略声明**：本叶唯一口径为"显式失败，无静默降级"。

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 复杂度 |
|---|---|---|
| 双格式编解码（Scene 往返总账 <20ms @1 万实体的份额） | 编解码份额以基准测定为准，约束=总账 <20ms（详设 §6 序列化往返行，份额划分待基准数据，见 §9） | O(字节数) |
| 解码分配 | 近零分配（arena 预留 + 单遍解析，无逐节点堆分配） | MEM-R05 |
| 热点 | 文本 parser、二进制数据段拷贝 | 单遍扫描 |

**压测验收**：双格式往返 diff 为空；Math POD 块拷贝位精确（golden 字节比对）；损坏注入（位翻转/截断/非法 JSON）全显式失败；1 万实体 .kbin 解码在 arena 预算内完成（分配计数=0 通用堆分配）。

---

## 7. 序列化/持久化规则

- 本叶即 Scene 持久化的格式底层：schemaId=0x0003（Core §7 登记表）共用——文本与二进制同 schema 同版本号（05 §3.2）；
- 文本格式规则：缩进 JSON 超集——节点=实体占位、键值块=组件占位、资源=GUID 字符串、Transform 字段名冻结（position/rotation/scale）；
- 版本兼容原则（字段只增不改位宽、废弃字段保留编号）在本叶的落实方式 = **未知数据透传不丢弃**；演进执行归 S-5b 迁移链；
- Play 快照与本叶无关（归 S-5b，非持久化产物）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 双格式往返 diff 为空（文本→树→二进制→树→文本 全等）；Guid 文本引用往返；Math POD 块拷贝位精确（golden）；Transform 冻结字段名写出校验；未知字段透传保留 |
| 边界 | 空节点树；超深嵌套文本（解析栈上限行为=显式失败）；大字节块（arena 边界）；8B 对齐边界值；空 Guid 引用 |
| 异常 | 位翻转注入 → 显式失败；截断注入；非法 JSON 定位信息正确；对齐违规注入；版本头字段缺失 |
| 并发 | 多实例并行编/解码无共享态（无全局可变数据断言）；同一 NodeTree 并发只读 Encode 安全 |

---

## 9. 待权衡候选方案清单

| # | 决策点 | 候选方案 | 联动 |
|---|---|---|---|
| S-5a-ARB-1 | 文本 parser 容错等级 | A=严格（超集外全拒）；B=宽松（容忍尾随逗号/注释） | **跨叶**：影响 S-5b 编辑器重存路径与 CI 校验口径。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（严格——与 §5 "显式失败，无静默降级"唯一口径一致；推荐结论留档，可人工改判） |
| S-5a-ARB-2 | .kbin 是否引入完整性校验字段（checksum） | A=版本头扩展 checksum；B=依赖外部完整性手段 | **跨叶**：版本头布局变更牵动 S-5b 校验侧与 Asset .kbin 同源口径（0x0005_0003 复用）。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=B**（依赖外部完整性手段——维持版本头 v1-frozen 布局不扩张；checksum 需求立项时随版本头演进一并评估——推荐结论留档，可人工改判） |
| S-5a-ARB-3 | 二进制端序口径 | A=固定小端（跨平台一致）；B=本机端序（性能优先） | **跨叶**：S-5b/Asset .kbin 同源格式声明。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（固定小端——跨平台一致，与 Asset .kbin 同源格式声明统一；端序换算开销可忽略——推荐结论留档，可人工改判） |
| S-5a-ARB-4 | 编解码在 20ms 总账中的份额划分 | A=按字节占比实测后定子预算；B=仅约束总账不拆分 | **跨叶**：S-5b（遍历/钩子份额）联合压测口径。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（实测后定子预算——与"份额划分待基准数据"现行口径一致，M4 联测承载；推荐结论留档，可人工改判） |
