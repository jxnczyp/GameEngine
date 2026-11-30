# Core/binser 叶子详细设计（L1-9 二进制序列化基元）

> 文档版本：v1（2026-11-28）　评审状态：**待 guardian 评审**
> 父详设：docs/core_module_detailed_design.md v1.1（映射小节：§2.11、§7 版本头/兼容规则/schemaId 0x0001、§8 序列化用例）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 拆分文档：docs/core/split_L1.md（L1-9；§3 拓扑序第 4 位，与 eventbus 并行层）
> 行数预算：≈160 业务 C++ 行（≤500 规约内，无豁免）
> 模板结构：遵循 docs/editor_module_detailed_design.md §0~§9

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版详设，提交 guardian 校验：little-endian 契约、MEM-R08 非 POD 拒绝编译、schemaId 登记表宿主唯一落位、无自有格式私设 |

---

## 1. 模块定位与边界

### 1.1 做什么（唯一职责）
- **BinaryWriter / BinaryReader 基元**：POD 标量（u8..u64 / i8..i64 / f32 / f64 / bool）与 span\<T\> POD 块读写；
- **版本头设施**：WriteVersionedHeader / ReadVersionedHeader（{u16 schemaId, u16 version}）；schemaId 全局登记表宿主（0x0001 = 本叶自测块保留）；
- **兼容契约承载**：little-endian 固定、字段只增不改位宽、废弃字段保留编号不复用（父 §7 全引擎统一规则的本叶承载面）。

### 1.2 明确不做什么（边界裁剪）
- **不定义任何业务格式 schema**：格式归属各数据模块（Asset 0x0002、Scene 0x0003、Renderer 0x0004——父 §7 登记表）；本叶 schemaId 登记表（0x0001）之外**禁止私设格式**（split 特化禁令）；
- **不实现迁移器**：主版本升级迁移器由归属模块实现（父 §7；Scene 层已有迁移器链约定）；
- **不做**文本格式/XML/JSON（仅二进制基元）；
- **禁止**写出非 little-endian 标量、禁止 POD 块写出非 trivially-copyable 类型（MEM-R08，split 特化禁令）。

### 1.3 依赖上下（split §3 拓扑序第 4 位）
- **允许依赖**：模块内 memory（缓冲分配）、containers（Vector 缓冲复用）、base_types（Result/Log）；外部仅 C++ 标准库；
- **禁止依赖**：platform/diag/jobs/runtime（拓扑序后位）；任何其他引擎模块（DEP-R01）；
- **被依赖**：runtime（允许，单向）；下游模块 Asset/Scene 经模块级边消费（非 Core 内边）。

---

## 2. 对外公开 API 契约

> 记法：伪签名（签名级占位，零实现代码）；[Any] 线程标注（Writer/Reader 各自实例非并发，跨线程共享须外部同步）；ABI 档位 v1-evolving（父 §2.12，只允许新增）。

```
type BinaryWriter                                // [Any]；绑定引擎 allocator（MEM-R01）
  fn WriteScalar(u8..u64, i8..i64, f32, f64, bool)     // little-endian 固定（MEM-R08 契约）
  fn WritePodBlock(span<const T>)                // T 必须 trivially-copyable（否则拒绝编译）
  fn WriteVersionedHeader(u16 schemaId, u16 version)
  fn TakeBuffer() -> OwnedBuffer                 // 所有权移交调用方（经 allocator）

type BinaryReader                                // [Any]；可绑外部 span（零拷贝读）或 owned buffer
  fn ReadScalar(...) -> Result<T>
  fn ReadPodBlock(span<T> out) -> ErrorCode      // 越界 = 失败（§5）
  fn ReadVersionedHeader() -> Result<Header{schemaId, version}>
  fn Remaining() -> u64
```

**错误码**：读失败路径使用 Core 段（0x0001_xxxx）；具体码归属（复用通用段 vs 新增专用码）见 §9 BS-1。
**线程约束**：单实例 [非并发]；无全局状态。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- Writer 内部缓冲：containers::Vector\<u8\>（allocator 绑定，倍增复用）；TakeBuffer 后 Writer 缓冲复位；
- Reader 双模式：span 绑定（零拷贝，视图生命周期 ≤ 底层 buffer）或 owned buffer（所有权持有）；游标 internal；
- **指针/引用约束**：ReadPodBlock 的 out span 由调用方提供（无内部指针逃逸）；span 绑定模式下 Reader 禁止延命于底层 buffer（DEBUG 校验）；Header 为值类型。

---

## 4. 关键时序流程

- **初始化**：无全局初始化；实例构造即用；
- **写路径**：WriteVersionedHeader（先写）→ 逐字段/块写 → TakeBuffer/交由文件层（platform 叶阻塞 IO 原语由上游 Asset 侧组合）；
- **读路径**：ReadVersionedHeader → schemaId/version 校验（调用方比对登记表）→ 逐字段/块读；
- **异步**：无；实例可各线程独立使用；
- **销毁**：缓冲经 allocator 释放；Tag 守恒（联测 memory 叶）。

---

## 5. 异常失败路径、降级策略

| 失败 | 处理 | 降级/隔离 |
|---|---|---|
| 读越界（块长超 Remaining） | 返回失败码，游标不动（事务性：失败不留半读态） | 调用方决定（CorruptData 上层归因归 Asset） |
| 版本头不匹配 | ReadVersionedHeader 返回失败，头部原样可再读（供调用方诊断） | 迁移器决策归归属模块，本叶不做版本转换 |
| 写缓冲分配失败 | 失败态返回（容器扩容失败透传），已写内容完好 | 不抛异常（API-R04） |
| 非 trivially-copyable POD 块 | 编译期拒绝（static_assert 路径，MEM-R08） | 无运行时降级 |
| schemaId 未登记（DEBUG） | 断言提示登记表缺失 | RELEASE 不校验（登记表为流程约束） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| POD 块读写 | memcpy 量级（O(块长)）；标量 O(1) | — |
| 本叶每帧固定开销 | 0（加载期/存档期设施，非帧路径） | 0.2ms 帧预算无份额 |
| 压测验收 | 版本头往返；endianness 固定（跨端读写比特一致）；大块（MB 级）吞吐基准 | 父 §8 |

---

## 7. 序列化/持久化规则（本叶即该规则宿主）

- **版本头统一**：`{ u16 schemaId, u16 version }`；schemaId 全局登记表唯一宿主（父 §7 表：0x0001 Core 自测块 / 0x0002 Asset / 0x0003 Scene / 0x0004 Renderer 待 ARB-D11）；
- **兼容规则（全引擎统一，本叶契约承载）**：字段只增不改位宽；废弃字段保留编号不复用；主版本升级 = 新文件分身 + 迁移器（归属模块实现）；
- **endianness**：所有写出多字节标量固定 little-endian（读端负责异端转换）；
- schemaId 登记表新增条目须登记父详设 §7（流程约束，非运行时校验）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 全标量类型往返；POD 块往返；TakeBuffer/own/-span 双模式 Reader；版本头往返 |
| 边界 | 空缓冲 Reader；恰满边界块读；0 版本/最大版本头；bool 位宽固定（1 字节契约） |
| 异常 | 读越界事务性（游标不动）；版本不匹配返回路径；写分配失败透传；非 POD 类型拒绝编译（static_assert 编译期用例） |
| 并发 | 双实例跨线程独立使用（无共享状态验证） |
| 契约 | endianness 固定（大端平台模拟转换用例）；schemaId 登记表 0x0001 自测块往返 |
| 统计 | 缓冲销毁 Tag 守恒（memory 联测） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 备注 |
|---|---|---|---|
| BS-1 | 读失败/版本不匹配错误码归属 | A=复用 Core 通用段 0x0001_0002 InvalidParam vs B=Core 段新增专用码（0x0001_000A CorruptBinary 等，需登记父 §2.2 分段表） | B 需错误码登记流程 |
| BS-2 | Reader 模式取舍 | A=仅 span 零拷贝 + 调用方持 buffer vs B=own/span 双模式（当前设计） | 影响签名面与 ABI 演进 |
| BS-3 | 块级结构扩展 | A=仅 POD 块（当前契约）vs B=增加长度前缀块/嵌套结构原语 | v1-evolving 只增通道；B 需防与 Asset 格式重叠 |
| BS-4 | 写缓冲增长策略 | A=倍增（containers::Vector 默认）vs B=精确 Reserve 引导（调用方契约） | 大块写出场景的分配率 |
| BS-5 | schemaId 登记表运行时校验深度 | A=仅 DEBUG 断言 vs B=Header 校验内嵌登记表快照 | 表为流程约束 vs 运行时防错 |
