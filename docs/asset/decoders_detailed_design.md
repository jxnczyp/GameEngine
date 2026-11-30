# Asset 叶子详设：AS-6 解码钩子实现（decoders）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，批次 3）**
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 W-A1/W-A2 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> 上位文档：[asset_module_detailed_design.md](../asset_module_detailed_design.md) v1.3 §2.3（loader Hook 契约）、§3.2 解码段、§5 解码失败行、§6 解码吞吐、§8 合规行（stb 目录扫描）· 拆分：[split_L1.md](split_L1.md) §3 AS-6 行
> 宪法锚点：DEP-R08（**stb include 仅限本叶目录 `src/asset/loaders/`**——authorization_lists 机读白名单）· THR-R04（IO 线程禁触 ECS/Renderer）· MEM-R01（MemTag=Asset 强制）· API-R04（失败不静默）· LoadFlags.NoDecompressFallback 语义联动（详设 §2.2）
> **勘误注记（任务面措辞 vs DEP-R08 权威源，随本档提交 guardian 核对）**：split_L1 AS-6 行"tinygltf 解析（.kmesh 静态网格）"措辞与 DEP-R08 目录边界（tinygltf 限 `src/asset/importers/` 与 tools/）冲突——按白名单权威源执行：**运行时解码面只消费运行时二进制格式（schemaId 0x0002_xxxx），tinygltf 源解析仅存在于导入侧 AS-10/tools/**；本档按此口径设计并登记权衡工单 D-3（guardian 复核项）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈380 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（含 D-3 勘误注记复核） |

---

## 1. 模块定位与边界

### 1.1 单一职责
内置资源类型的 loader 钩子实现体：stb 图像解码路径（.ktex 像素块）、运行时 .kmesh 静态网格顶点/索引流抽取（meshlet 元数据预留透传），产出解码数据块。**纯被调用叶：零模块内出边**——仅经 `asset_type_hooks.h` Hook 指针被 AS-3 管线在 [IO] 解码调度点调用。

### 1.2 做什么 / 不做什么
- **做**：
  - stb 路纹理解码（.ktex 0x0002_0001 像素块；吞吐预算 ≥300MB/s/线程）；LoadFlags.NoDecompressFallback 语义联动（像素块已就绪格式跳过解码分支，§9 D-1）；
  - 运行时 .kmesh（0x0002_0002）顶点/索引流抽取（meshlet 元数据预留段透传，不解析——§9 D-5）；
  - .kmat/.kanim（0x0002_0003/0004）基础解析位（v1 透传/参数块装载；其余格式解码体随资源类型扩展在本叶**增补实现文件**，不新增叶子）；
  - 解码失败**原始错误上下文**产出（DecodeFailed 不静默，API-R04；上下文承载口径见 §9 D-4）；
  - [IO 线程] 线程契约遵守（THR-R04：产物为 CPU 块，经 AS-3 MPSC 装配消息交主线程）。
- **不做**：上传（AS-5）、迁移（AS-7——输入已迁移到 vCurrent 后才进本叶）、运行时格式读写/schema 定义（AS-9 唯一）、GUID（AS-1）、任何其他第三方库（stb 之外，DEP-R08）、tinygltf 源解析（AS-10 导入侧——见头部勘误注记）。

### 1.3 允许依赖
- 模块内：**无**（纯被调用叶，零模块内出边）；
- 模块级：Core（缓冲/错误码/MemTag 分配器）、Math（网格变换用，DAG 合法边内）；
- 第三方：**仅 stb，include 仅限本叶目录 `src/asset/loaders/`**（DEP-R08 机读白名单）。

### 1.4 禁止依赖 / 禁止调用清单
- Renderer/ECS/Scene/Physics/Editor/App/Streaming 一切符号；
- RAHI 符号（解码产物是 CPU 块，句柄在 AS-5）；
- AS-2/AS-3 及其他叶私有头（仅经 Hook 指针被调用；`asset_guid.h`/`asset_formats.h` 等模块级契约头亦不 include——输入数据由调用方 AS-3 供入）；
- stb 之外第三方库（DEP-R08；tinygltf 明确不在本叶）；
- 堆分配无 Tag（MemTag=Asset 强制，MEM-R01）；
- 文件 IO（读包由 AS-3/AS-9 完成，本叶只收内存缓冲）。

---

## 2. 对外公开 API 契约

> 本叶 API = 内置 loader 钩子的**实现体**，签名对齐模块级契约头 `asset_type_hooks.h` 的 LoaderHooks 函数指针集（v1-evolving）；注册编排归 AS-11 Init 桥接、存储归 AS-2、调用方为 AS-3 [IO] 解码调度点。**本叶零对外签名定义权**。

```
// 内置 loader 钩子实现体（签名对齐 asset_type_hooks.h LoaderHooks；以下为本叶实现体登记面）
fn DecodeKtexImpl(ctx: DecodeContext) -> DecodeResult
    // [IO]；.ktex 0x0002_0001：stb 路纹理解码路径；ctx.flags 含 NoDecompressFallback 分支位；
    //  输入 = AS-3 供入的整资产缓冲（已过 hash 校验、已迁移 vCurrent），输出 = Tag=Asset OwnedBuffer
fn DecodeKmeshImpl(ctx) -> DecodeResult
    // [IO]；.kmesh 0x0002_0002：顶点/索引流抽取（Math 变换位内联）；meshlet 元数据预留段透传不解析
fn DecodeKmatImpl(ctx) -> DecodeResult    // [IO]；0x0002_0003：材质参数块装载（v1 基础解析位）
fn DecodeKanimImpl(ctx) -> DecodeResult   // [IO]；0x0002_0004：关键轨道装载（v1 基础解析位）

type DecodeContext { blob: byteSpan（只读借用，调用期内有效）; flags: LoadFlags; scratch: FrameArena }
type DecodeResult { cpuBlob: OwnedBuffer(Tag=Asset)?; errorCtx: FixedStr256? }
    // 成功：cpuBlob 必填、errorCtx 空；失败：cpuBlob 空、errorCtx 必填（API-R04；截断规则见 §9 D-4）
```

- **错误码**：失败语义映射为 DecodeFailed（0x0005_0005 段语义，编号权 AS-11 `asset_errors.h`）由 AS-3 管线落账；本叶不私增编号，只产出原始错误上下文字符串；
- **线程约束**：全部实现体 [IO]（THR-R04）；无内部共享可变状态（多 IO 线程并发调用同一实现体安全——stb 调用无跨调用可变态，§8 并发用例断言）；
- **ABI 稳定标记**：实现体签名跟随 `asset_type_hooks.h` LoaderHooks = v1-evolving；DecodeResult 布局 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **自有状态：无**（纯函数式实现体集——无注册表、无缓存、无全局量；stb 上下文全部栈/scratch 局部化）；
- **所有权**：DecodeResult.cpuBlob 归调用方（AS-3 移交 Record 一次性所有权链）；输入 blob 为只读借用（生命周期仅调用期，契约声明返回后不得解引用）；
- **生命周期**：无自有生命周期对象（零状态叶）；
- **指针/引用约束**：scratch FrameArena 由 AS-3 提供（帧/任务生命周期，禁止跨任务持有其指针）；cpuBlob 内部指针一次性移交，本叶不留存；
- **内存**：全部堆分配经 Core 分配器 MemTag=Asset（MEM-R01；stb 内部分配经自定义内存回调绑定 Tag——封装层义务，§9 D-5 相关注记）。

---

## 4. 关键时序流程

> 本叶无自有初始化/销毁流程（零状态叶；注册编排归 AS-11，存储归 AS-2）。

- **解码时序（被 AS-3 [IO] 解码调度点驱动，详设 §3.2 解码段）**：[IO] 读包（AS-9）→ hash 校验 → 迁移链（AS-7，产物已 vCurrent）→ loader 钩子调用（本叶实现体，scratch=FrameArena）→ 产出 DecodeResult → AS-3 装配消息（MPSC）→ [Game 提交点] AS-5 消费；
- **NoDecompressFallback 时序**：ctx.flags 命中 → DecodeKtexImpl 走直通分支（像素块已就绪格式，跳过 stb 解码，仅元数据整理）——语义联动详设 §2.2 LoadFlags；
- **失败时序**：实现体产出 errorCtx（原始 stb 错误上下文，不静默）→ AS-3 PublishFailure{DecodeFailed} → 原因链可查；开发构建附加调用栈日志由 AS-11 侧补充（本叶只供上下文）；
- **无异步流程**：全部同步 [IO]；无销毁流程。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 解码失败（非法 PNG/像素块/网格流） | errorCtx = 原始错误上下文（不截断语义信息，截断规则 D-4）→ AS-3 Failed{DecodeFailed} | **不静默返回空对象**（详设 §5）；渲染跳过决策在下游（Renderer 决策，粉红占位） |
| 输入缓冲不足/截断 | 失败上抛（不猜测补齐） | CorruptData 分流已在 AS-3 hash 段先行，漏网截断由解析长度校验兜底 |
| scratch FrameArena 耗尽（超大纹理/网格） | Failed{DecodeFailed}（资源不足归入解码失败，不静默） | 失败原因链注明容量；不做降分辨率静默解码 |
| 线程契约违例（实现体内触 GPU/文件/组件） | Debug 断言 + 合规扫描（§8） | — |
| stb 内部分配绕 Tag | 封装层自定义内存回调强制绑定 MemTag=Asset（MEM-R01） | 违规扫描项 |

- **降级策略**：本叶无静默降级路径——一切失败显式上抛原始上下文（API-R04）。

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 纹理解码吞吐 | ≥300MB/s/线程（stb 路径） | 详设 §6，M4 验收 |
| 网格流抽取 | O(顶点+索引数) 单遍 | 无重排序（导入期已定序，AS-10 幂等红线） |
| 直通分支（NoDecompressFallback） | O(元数据)，<50µs | 跳过 stb 主体 |
| 分配 | scratch=FrameArena，任务内零外部堆分配（cpuBlob 除外） | MEM-R01/MEM-R02 |

- **热点**：stb 主解码循环、顶点/索引 memcpy 段；
- **压测指标**：纹理解码吞吐回归基准（≥300MB/s/线程）；多 IO 线程并发解码总吞吐线性度抽检；直通分支开销回归。

---

## 7. 序列化/持久化规则

- **本叶不执行任何序列化/持久化**（运行时格式 schema 布局唯一定义点 = AS-9 `asset_formats.h`；本叶按该布局读取，不做布局定义与版本判定）；
- 输入版本保证：进本叶前已完成迁移链（AS-7 义务），本叶只消费 vCurrent 布局。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | .ktex/.kmesh/.kmat/.kanim 四格式合成样本解码正确（对照 AS-9 布局生成）；顶点/索引流字段逐一比对；meshlet 预留段透传字节一致；errorCtx 成功态为空 |
| 边界 | 1×1 纹理/0 索引网格极小样本；scratch 耗尽临界（恰满/差一字节）；NoDecompressFallback 直通分支与解码分支产物一致；多 mip 层级块序 |
| 异常 | 非法 PNG/截断网格流 → 失败 + 原始上下文非空（API-R04 断言）；魔法数不匹配；mip 元数据越界读拒绝 |
| 并发 | 多 IO 线程并发调用同一实现体（零共享可变态，TSAN 干净）；并发解码结果逐一致（纯函数性断言） |
| 性能 | ≥300MB/s/线程吞吐回归；直通分支 <50µs；scratch 内零外部堆分配探针 |
| 集成 | 与 AS-3：Hook 指针调用链 + 失败上传播；与 AS-7：输入已 vCurrent 断言（版本前置条件）；与 AS-5：cpuBlob 一次性移交链 |
| 合规 | **stb include 仅 `src/asset/loaders/` 目录扫描（DEP-R08 机读白名单，本叶为唯一落点）**；tinygltf 符号零引用（勘误口径 D-3）；RAHI/AS-2/AS-3 私有头零 include 扫描；MemTag=Asset 全分配扫描（含 stb 回调绑定） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| D-1 | .ktex 解码触发口径：钩子内按 LoadFlags 分支（解码/直通双路径，当前）vs 拆分两个钩子位 | A=单钩子分支（契约面零增）；B=双钩子位（意图显式，LoaderHooks 结构增字段） | asset_type_hooks.h、AS-3 调度、详设 §2.2 | 倾向 A（B 留作只增通道演进项） |
| D-2 | stb 解码并行度：[IO] 任务级并行（每资产一 IO 任务，当前）vs 单资产内行块并行（Job 提交） | A=任务级（IO 池吞吐已达标口径，实现简单）；B=行内并行（单巨纹理延迟优化，牵动 Job/IO 混部与 THR-R04 语义） | 吞吐红线、THR-R04 | 倾向 A（B 留作单资产解码延迟实测不达标演进项） |
| D-3 | **split_L1 AS-6 行"tinygltf 解析"措辞勘误**（见头部注记）：A=按 DEP-R08 权威源勘误为"运行时二进制流抽取，tinygltf 仅 AS-10"（本档执行口径）vs B=扩 DEP-R08 白名单将 tinygltf 增补至 loaders 目录（ARB-D01 仲裁通道） | A=零白名单改动，导入/运行时职责清晰；B=运行时引入 tinygltf（体积/攻击面/边界复杂化） | DEP-R08 authorization_lists、AS-10、宪法 | 倾向 A（B 不建议；请 guardian 对勘误注记复核落账） |
| D-4 | 错误上下文容量：FixedStr256 截断（对齐 FailureInfo，当前）vs 动态扩展缓冲 | A=256 截断（跨叶承载统一，零分配）；B=动态（上下文完整但引入堆生命周期问题） | API-R04、FailureInfo、AS-3 传播链 | 倾向 A（截断保留头部语义段——约定"原因在前"） |
| D-5 | meshlet 元数据预留：透传字节段不解析（当前）vs 解析校验 | A=透传（预留语义，版本演进归 AS-9 schema）；B=解析校验（提前暴露非法段） | AS-9 演进、AS-10 产出 | 倾向 A |
