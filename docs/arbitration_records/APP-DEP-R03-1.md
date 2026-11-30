# APP-DEP-R03-1 · App 平台入口目录白名单冲突 —— 待人工仲裁工单归档

> 归档性质：**【已决议】**。本文件为 guardian 待人工仲裁工单包的完整转录归档，取舍由人类架构师裁决。
> 来源：guardian 2026-11-28 math/app **拆分评审**输出（非批量对标；app 拆分驳回时随单提出）。本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。

## 一、工单标识

| 项 | 内容 |
|---|---|
| 工单 ID | APP-DEP-R03-1 |
| 模块 | app |
| 标题 | App 平台入口目录白名单冲突（平台薄壳必然含平台差异 vs DEP-R03 allowed_dirs 不含 src/app/） |
| 判定 | ✅ 已人工仲裁（已决议） |
| 诞生场景 | math/app 拆分评审（非批量 UE 对标） |
| 涉及宪法/规约 | 02 §4 / DEP-R03（platform_ifdef_leak allowed_dirs）/ 宪法 [AUTO] 校验面 / ARB-D06 |

## 二、权衡背景（guardian 原文转录，逐字）

App 作为 L4 唯一合法的平台入口宿主（02 §4），其平台薄壳必然包含平台差异；但 DEP-R03 allowed_dirs 白名单不含 `src/app/`，[AUTO] 扫描与架构事实冲突。split 文档未标注，guardian 不拍板。

## 三、候选自研方案（guardian 原文，逐字）

- **候选自研方案A**：分平台编译单元（每平台一个 main_*.cpp，构建系统按平台选择，源码零平台宏）+ EXEMPT 登记 App 目录级豁免（含过期里程碑）。
- **候选自研方案B**：平台入口薄壳整体迁入 Core 平台子层（allowed_dirs 内合规），App 仅保留 EngineMain 壳。

## 四、UE 方案（guardian 原文，逐字）

独立 Launch 目标模块承担平台入口，按平台分编译单元组织（LaunchWindows.cpp/LaunchMac.cpp/LaunchIOS.cpp/LaunchAndroid.cpp 等），平台差异靠"每平台只编译对应文件"而非 #ifdef 泛滥，Launch 独立于 Engine/Core 模块体系。

## 五、冲突详情（guardian 原文，逐字）

与 DEP-R03（platform_ifdef_leak allowed_dirs）及宪法规则归属标记 [AUTO] 校验面直接冲突；两自研方案均无法在现行白名单内零豁免通过。

## 六、冲突代价（guardian 原文，逐字）

方案A 需维护 EXEMPT 登记（永久性豁免须说明，规约要求豁免带过期里程碑，此豁免实质永续）；方案B 违背 02 §4 "L4 含平台入口薄壳"的既有职责划分，且平台壳依赖 EngineMain 声明会新增 Core→App 反向感知风险（触碰 banned_edges Core→*）。

## 七、可选路线（guardian 原文，未拍板）

1. ① 修订 DEP-R03 allowed_dirs 增补 `src/app/platform_entry/`（宪法级，ARB-D06）
2. ② 采纳方案A + EXEMPT 永续豁免登记
3. ③ 采纳方案B（需同步修订 02 §4 与 App 详设 §1.1，改动面大）

## 八、人工决议

> 以下为人工仲裁决议（权威输入 2026-11-28），已生效归档。

| 项 | 内容 |
|---|---|
| 决议 | **选路线③**——ARB-D06 修订 DEP-R03 allowed_dirs，增补 `src/app/platform_entry/`（宪法版本递增 + YAML 同步 + 修订记录，原句保留）；同时采纳方案 A 的工程实践（分平台编译单元，每平台一个 main_*.cpp、源码零平台宏）作为 app 平台入口的强制写法约束 |
| 方案取舍 | 方案 B **否决**；② 的 EXEMPT 永续豁免路线**不采纳**（不留永续豁免债务） |
| 措辞限定 | DEP-R03 allowed_dirs 修订措辞须限定为仅 `src/app/platform_entry/` 一个目录，不得泛化 |
| 是否触发 ARB-D06 | 是（DEP-R03 allowed_dirs 增补，宪法版本递增 + YAML 同步 + 修订记录，原句保留） |
| 影响面 | ① 03_constitution.md DEP-R03 修订（module-designer 执行中）；② rules/engine_rules.yaml allowed_dirs 同步；③ 02_layers_contracts.md 若有 allowed_dirs/DEP-R03 关联引用同步；④ app 拆分文档 split_L1.md 由 module-splitter 补正（依赖图 3 项缺陷 + DEP-R03 项闭环） |
| 后续复用声明 | 后续同类"模块目录需平台差异/目录白名单"权衡直接引用本决议（允许 ARB-D06 单目录增补模式），无需重复对标 UE、无需重复人工仲裁 |
| 决议来源 | 人工架构师（权威人工输入，2026-11-28） |
| 决议日期 | 2026-11-28 |

> **勘误注**：guardian 原始口径为"候选方案A / 候选方案B + 可选路线①②③"三段式；§七 将其转写为①②③时发生编号错位（本文档 §七 的③=方案B，而决议所指路线③=ARB-D06 修订 DEP-R03）；决议实质内容以 §八 为准，编号勘误不影响决议效力（2026-11-28 orchestrator 记）。

## 九、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| app | 2026-11-28 | math/app 拆分评审（非批量对标）触发 DEP-R03 allowed_dirs 宪法级权衡（[AUTO] 校验面与架构事实冲突），归档待人工仲裁 | engine-architecture-guardian 拆分评审输出；决议来源=待人工输入 |
| app | 2026-11-28 | 人工仲裁已决议：路线③（ARB-D06 修订 DEP-R03 增补 src/app/platform_entry/，分平台编译单元为强制写法，方案 B 否决、不留永续豁免），状态由【待人工仲裁·未决议】改为【已决议】 | 人工架构师（权威人工输入，2026-11-28） |
