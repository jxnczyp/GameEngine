# Asset 叶子详设：AS-10 导入器（importers）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过+冻结落卷（2026-11-29，批次 3）**
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 W-A1/W-A2 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> 上位文档：[asset_module_detailed_design.md](../asset_module_detailed_design.md) v1.3 §1.3（tinygltf 目录边界）、§7 GUID 稳定性段、§6 压测（导入器幂等）、§2.3 memoryBudgetShare 离线决策来源侧 · 拆分：[split_L1.md](split_L1.md) §3 AS-10 行
> 宪法锚点：DEP-R08（**tinygltf include 限 `src/asset/importers/`（本叶）与 tools/**——authorization_lists 机读白名单；stb 白名单不含本叶目录）· ASSET-R01 · **硬性边界：工具侧零运行时入边（运行时叶子 AS-2~AS-8/AS-11 禁止依赖本叶——依赖方向单向：仅本叶→AS-1/AS-9）**
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈320 行（**≤500 达标，零豁免**）

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（含 IM-1 边集登记复核项） |

---

## 1. 模块定位与边界

### 1.1 单一职责
assetc 导入工具的支撑库：源资产（PNG/glTF/材质/动画）→ 运行时格式的**离线**转换编排、GUID 生成与固化调用、幂等导出保证。接口在此登记、UI 不在本模块内（详设 §1.3 边界裁剪）。**零运行时生命周期**（无 Init/Shutdown、无线程契约、无每帧路径）。

### 1.2 做什么 / 不做什么
- **做**：
  - tinygltf→.kmesh/.kmat/.kanim 转换编排（tinygltf 解析仅在本叶与 tools/，DEP-R08）；
  - stb 源→.ktex 转换（**复用 AS-6 解码核为库形式**——依赖实现形式见 §9 IM-1 权衡工单，stb 符号仍限 `src/asset/loaders/` 编译单元）；
  - GUID 内容哈希生成（经 AS-1 GenerateGuidFromContent）+ .guid 固化（经 AS-9 WriteGuidMeta）；
  - 离线 mip/格式决策的执行位（渲染策略归离线决策，详设 §1.2——运行时只按元数据执行；memoryBudgetShare 离线决策来源侧）；
  - 幂等性保证（同源输入字节 → 同输出字节 → 同 Guid——hash/GUID 稳定，详设 §6 压测项）；
  - 迁移器首版产出（v1 格式随导入器落地——与 AS-7 方案 B 落地时序对齐）。
- **不做**：assetc CLI/编辑器 UI（tools/）、运行时加载（AS-3）、运行时格式 schema **定义权**（AS-9 `asset_formats.h` 唯一——本叶按契约头写出）、迁移链执行（AS-7）、任何运行时行为。

### 1.3 允许依赖
- 模块内：AS-1（GUID 生成）、AS-9（schema 契约头写出 + .guid 固化原语）；
- 模块级：Core（缓冲/哈希原语/错误码语义）、Math（网格变换/定序）；
- 第三方：tinygltf（仅本叶目录与 tools/，DEP-R08）。

### 1.4 禁止依赖 / 禁止调用清单
- Renderer/ECS/Scene/Physics/Editor/App 一切符号；
- RAHI 符号（离线产出 CPU 格式——GPU 形态归运行时装配）；
- **被任何运行时叶子 include（零运行时入边红线——依赖方向单向：仅本叶→AS-1/AS-9；AS-2~AS-8/AS-11 出现对本叶 include 即违规）**；
- stb/tinygltf 之外第三方（DEP-R08；stb 符号不在本叶目录直接出现——经解码核库形式，IM-1）；
- 非确定性输出（浮点/排序须定序——幂等红线，违规扫描项）；
- 主线程运行时 IO 契约无关（本叶仅工具进程内同步 IO，无运行时线程契约义务）。

---

## 2. 对外公开 API 契约

> 消费方 = tools/assetc（工具进程）；**零运行时消费方**（跨运行时叶 include 禁令见 §1.4）。本叶签名均 v1-evolving/internal；无对外（跨模块）公共面——`asset.h` 不聚合本叶签名（导入器接口登记归详设 §1.3 口径，UI 在 tools/）。

```
// ── 导入编排入口（工具进程内 [Any]；同步）──
fn ImportSource(srcPath, desc: ImportDesc) -> Result<ImportOutput>
type ImportDesc { targetType: {Ktex|Kmesh|Kmat|Kanim}; textureDecide: TextureImportMeta?; ... }  // v1-evolving
type ImportOutput { runtimeFormat: OwnedBuffer; guid: Guid; guidMetaPath; diagnostics: span<ImportDiagnostic> }
    // runtimeFormat 按 AS-9 asset_formats.h 布局写出；guid = GenerateGuidFromContent(AS-1)
fn ImportGltf(src, desc) -> Result<ImportOutput>     // tinygltf→.kmesh/.kmat/.kanim 编排
fn ImportTexture(src, desc) -> Result<ImportOutput>  // stb 源→.ktex（经 AS-6 解码核库形式，IM-1）
// ── GUID 生成/固化桥（AS-1/AS-9 原语编排）──
fn GenerateAndSolidify(outputPath, content: byteSpan) -> Result<Guid>
    // GenerateGuidFromContent（AS-1）→ WriteGuidMeta（AS-9）；同 content 恒同 Guid（幂等红线）
// ── 离线决策执行位（详设 §1.2/§2.3 来源侧）──
fn OfflineTextureDecide(src) -> TextureImportMeta    // mip 链/格式/压缩离线决策（运行时只按元数据执行）
fn OfflineBudgetShareSuggest(type) -> f32            // memoryBudgetShare 离线建议值（人工终审后入 ResourceTypeDesc）
// ── 迁移器首版产出（与 AS-7 方案 B 时序对齐）──
fn EmitFirstVersionSchema(schemaId) -> Result<FirstVersionArtifact>
    // v1 格式随导入器落地：初版布局经 AS-9 契约头写出（非 schema 定义权——按契约头登记）
```

- **错误码**：导入失败具名诊断（ImportDiagnostic 结构化承载，§9 IM-5）；不私增 0x0005 运行时段编号（工具侧失败不上运行时失败链）；
- **线程约束**：无运行时线程契约（工具进程内同步执行；多资产并行导入由 assetc 侧编排，本叶实现体无共享可变态——§8 并发用例）；
- **ABI 稳定标记**：本叶全部签名 = internal/v1-evolving；ImportDesc/ImportOutput 字段 = v1-evolving（工具侧演进自由度，不进 ABI 冻结面）。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **自有数据**：导入会话暂存（转换中间缓冲，会话内 Tag=Asset）；诊断累积缓冲（会话内）；**无进程级运行时状态**（工具侧库，无全局可变量）；
- **所有权**：ImportOutput.runtimeBuffer 一次性移交 assetc（写盘义务在工具侧编排/本叶写出原语）；源文件缓冲只读借用（调用期内）；
- **生命周期**：会话级（Import 调用期建/返回即释）；无跨会话缓存（幂等性要求——任何会话间缓存都可能引入非确定性）；
- **指针/引用约束**：tinygltf 解析树为会话内局部对象（禁止逃逸出 Import 调用）；输出缓冲指针一次性移交；禁止缓存 AS-1/AS-9 调用结果跨会话；
- **内存**：全部分配 MemTag=Asset（工具进程同规，MEM-R01）。

---

## 4. 关键时序流程

- **导入时序（assetc 调用，详设 §7 GUID 稳定性段闭环）**：读源资产 → 转换编排（tinygltf 解析 / 解码核调用 / Math 定序变换）→ 离线决策执行位（mip/格式元数据产出）→ 产出运行时格式 content → GenerateGuidFromContent(content)（AS-1，幂等）→ 写运行时格式文件（按 AS-9 契约头布局）→ WriteGuidMeta（.guid 固化，AS-9）→ 诊断汇总返回；
- **幂等验证时序（详设 §6 压测项的质量保证位）**：同源资产重导 → content 字节一致 → 同 Guid → 输出文件字节一致（Debug 双跑 diff 断言，§9 IM-3）；
- **迁移器首版产出时序**：新子格式/新版本布局 → EmitFirstVersionSchema（按 AS-9 契约头）→ AS-7 内置迁移器注册对齐（vCurrent 推进协调——人工评审位，非本叶自动执行）；
- **无运行时生命周期流程**（无 Init/Shutdown/每帧更新/异步——零运行时义务）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 源解析失败（非法 glTF/PNG/截断文件） | 具名诊断上抛（ImportDiagnostic），**不产半成品文件**（写盘前全量校验） | 工具侧失败不上运行时失败链；assetc UI 消费诊断 |
| GUID 碰撞（同 Guid 不同源路径名） | 导入期"同 Guid 不同源路径名"告警（AS-1 §5 联动防线） | 人工处置（引用污染不自动化解） |
| 浮点不确定性/排序非确定 | 定序红线：无序容器遍历强制定序 + Debug 双跑 diff 断言（违规即失败） | 幂等红线，无降级 |
| .guid 固化失败（写盘失败/权限） | 具名诊断上抛；已写格式文件回滚删除（不留无主文件） | — |
| tinygltf 版本漂移 | 版本锁定登记（DEP-R08 白名单版本登记，升级走 ARB-D01） | — |
| 解码核库形式调用失败（IM-1 路径） | 诊断透传（错误上下文语义与 AS-6 一致） | — |

- **降级策略**：本叶无降级路径（工具侧失败 = 导入终止 + 诊断，静默半成品为零容忍）。

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 导入吞吐 | 导入器幂等压测（详设 §6）支撑吞吐目标；无运行时红线 | 工具侧体验项 |
| GUID 生成 | O(n) ≥1GB/s 单线程（AS-1 §6 口径） | 批量导入体验 |
| 输出确定性 | 同源输入双导输出逐字节一致 | **幂等红线（硬指标）** |

- **热点**：tinygltf 解析树构建、顶点/索引流变换、内容哈希；
- **压测指标**：**导入器幂等（hash/GUID 稳定）——详设 §6 压测四项之一，进回归基准**；10 万级资产集批量导入总耗时报表（AS-1 生成分布抽检附带）。

---

## 7. 序列化/持久化规则

- **本叶的持久化 = 产出物**（非自有存储）：运行时格式文件（按 AS-9 `asset_formats.h` 布局写出）+ .guid 元文件（经 AS-9 WriteGuidMeta 固化）；
- **布局定义权在 AS-9**（本叶按契约头写出，禁私定 schema）；字段引用内资源引用一律 Guid 文本（ASSET-R01，经 AS-1 文本规范）；
- 迁移器首版产出（v1 格式）经 AS-9 契约头登记——本叶不绕过契约头直接定布局。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 四格式（.ktex/.kmesh/.kmat/.kanim）源→运行时格式全链产出经 AS-9 契约头校验回读一致；GUID 生成/固化往返（GenerateAndSolidify 幂等）；离线决策元数据产出与运行时执行位对齐 |
| 边界 | 空 glTF 场景/单顶点网格极小样本；大网格（顶点 >百万）定序稳定性；mip 链 0 级/满级边界；诊断缓冲满载截断 |
| 异常 | 非法源/截断文件具名诊断（零半成品断言）；GUID 碰撞告警触发；固化失败回滚（无主文件零残留）；浮点非确定注入 → Debug diff 断言失败 |
| 并发 | 多资产并行导入（工具侧编排）无共享可变态（TSAN 干净）；同源并发双导结果逐一致 |
| 性能 | 导入器幂等压测（双导字节一致 + hash/GUID 稳定，进回归基准）；10 万资产集批量导入耗时报表 |
| 集成 | 与 AS-1：内容哈希生成幂等闭环；与 AS-9：契约头写出/.guid 固化桥；与 AS-6：解码核库形式调用链（IM-1 落定后）；与 AS-7：v1 格式产出与迁移器注册对齐 |
| 合规 | **tinygltf include 仅本叶目录与 tools/ 扫描（DEP-R08）**；**stb 符号零直接出现（经解码核库形式，IM-1）**；**运行时叶子 include 本叶扫描 = 零（零运行时入边红线）**；RAHI 符号零引用；输出确定性扫描（时间戳/随机源/地址零渗入）；MemTag=Asset 全分配扫描 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| IM-1 | **AS-6 解码核复用的依赖实现形式**（split_L1 AS-10 职责行"复用 AS-6 解码核为库形式" vs 层内边集无 AS-10→AS-6 边 + DEP-R08 stb 白名单限 `src/asset/loaders/`）：A=解码核物理置于 loaders 目录、导出纯解码核接口文件被本叶 include（模块内新增边 AS-10→AS-6 仅解码核接口——工具→运行时方向，不产生运行时入边，DAG 无环性不变，需 guardian 边集追加登记）vs B=DEP-R08 stb 白名单增补 `src/asset/importers/`（ARB-D01 仲裁通道）vs C=解码核抽独立共享文件域 | A=最小改动、stb 符号仍限 loaders 编译单元；B=白名单扩张（边界复杂化）；C=新文件域（边界面更大） | split_L1 边集、DEP-R08 authorization_lists、AS-6 目录边界 | 倾向 A（**登记为权衡工单，边集追加须 guardian 裁定——本档不单方改边**；B 为 fallback） |
| IM-2 | tinygltf 版本/裁剪策略：全量引入 vs 裁剪编译（解析面最小化） | A=全量（升级简单）；B=裁剪编译（编译期/体积收益，升级需维护裁剪面） | 工具编译期、DEP-R08 版本锁定 | 倾向 B（裁剪编译；升级流程随白名单版本登记维护） |
| IM-3 | 幂等验证机制：Debug 双跑 diff 断言（当前）vs CI 幂等压测门禁 | A=Debug 断言为主 + CI 压测为质量保证手段（**A-ARB-5 口径：压测保证手段而非豁免依据**）；B=仅 CI（本地迭代反馈慢） | 详设 §6 压测项、A-ARB-5 | 倾向 A（双层） |
| IM-4 | meshlet 元数据产出：v1 预留空段（当前，与 AS-6 D-5 透传对偶）vs 离线预生成 | A=预留（meshlet 管线未立项）；B=预生成（提前产出，消费面未定风险） | AS-6 透传段、.kmesh 演进 | 倾向 A（预生成随 meshlet 管线立项） |
| IM-5 | 导入诊断通道：结构化 ImportDiagnostic 返回（当前）vs 日志直出 | A=结构化（assetc UI 可编程消费，汇总统计可做）；B=日志（实现简单，UI 消费需解析） | tools/assetc UI 消费面 | 倾向 A |
