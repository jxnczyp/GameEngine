# APP-2 配置源（config_source）详细设计

> 文档版本：v1.0（2026-11-28）　评审状态：**待 engine-architecture-guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[../app_module_detailed_design.md](../app_module_detailed_design.md) v1.1（R3 通过）——承接其 §2 `type EngineConfig`、§3 自有状态第一条、§7 序列化/持久化规则全部、§8 隐含配置注入路径
> 拆分文档：[app/split_L1.md](app/split_L1.md) v1.1（split-reviewed）——依据 §2 依赖链图（APP-2 纯输入侧，无 App 内出边）+ §3 "APP-2 配置源"叶子明细；§4 待办"未知键行为须落入精细设计"在本篇 §1.2/§2/§5/§8 落实
> 行数预算：**~150 行业务 C++**（split_L1 §3 口径：命令行 ~80 + 清单读取/校验 ~70）
> 契约头归属：**`engine_config.h` = EngineConfig 类型全文唯一定义点**（APP-3/APP-4 仅消费，禁止在任何叶子或模块级头中重复定义——split_L1 v1.1 补正记录第 5 条）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| 初稿 | 待评审 | split_L1 v1.1 通过后由 module-designer 生成；提交 guardian 评审 |

---

## 1. 模块定位与边界

### 1.1 单一职责
将**命令行参数 + 打包清单**两个输入源归并为 `EngineConfig` 单一数据结构，供 APP-1 转调 `EngineMain`、供 APP-3 装配消费；装配期开始后 EngineConfig **冻结只读**（父详设 §3）。纯输入侧，无任何 App 内出边。

### 1.2 明确不做什么（边界裁剪）
- 不做清单 schema 定义与版本迁移（AP-ARB-3：随 ARB-D10 落定；本叶仅按约定键读取——split_L1 §3 口径）；
- 不做配置语义决策（如 `editorEnabled` 失败后的降级处置归 APP-3 阶段 4 分流；本叶只做**合法性初检**，产出 Result 不做降级）；
- 不调用除 Core 外任何模块（RAHI/Renderer/ECS/… 全禁——纯输入侧）；
- 不做文件写入（App 无持久化，父详设 §7）；
- **禁止读取打包清单 schema 之外的键（未知键 = 忽略 + 告警计数——split_L1 §3 强制约束，本篇 §2/§5/§8 落实）**；
- 不含任何稳态路径（一次性构建，无每帧/每事件参与）。

### 1.3 依赖上下
- **层内依赖**：无（纯输入侧，无 App 内出边；被 APP-1/APP-3 消费——权威边集 {APP-1→APP-2, APP-3→APP-2}）；
- **模块级**：仅 Core（路径/字符串原语、日志面）；
- **禁止调用清单**：除 Core 外一切模块符号；文件写入；清单 schema 演进/迁移逻辑；schema 外键读取。

---

## 2. 对外公开 API 契约

> 线程标注：全部 [装配前主线程]（EngineMain 之前的单线程窗口）；ABI 档位：EngineConfig 字段 **v1-evolving**（父详设 §2 口径，字段集随平台/阶段演进）；解析行为 v1-frozen（last-wins 归并规则、未知键忽略语义）。

```
type EngineConfig {                        // 唯一定义点 = 本叶契约头 engine_config.h；v1-evolving 字段
  windowDesc; workerCount; ioThreadQuota; arenaSizes;
  editorEnabled: bool; gameModulePath?;    // 游戏插件路径（缺省 → APP-3 静态注册表默认项）
  logLevel; assetRoots; watchdogTimeouts
}                                          // 构建返回后冻结只读（const 语义，唯一可变窗口=装配期前）

fn BuildEngineConfig(platformRawArgs, manifestPath?) -> Result<EngineConfig>
  // 归并入口（APP-1 调用；APP-3 亦可带重试路径调用）：
  //   ① LoadManifest（存在时）→ 白名单键读取 → ② ParseCommandLine 覆盖 → ③ 默认值回填 → ④ 合法性初检
  //   归并规则 v1-frozen：清单为底、命令行覆盖、默认值兜底；重复键 last-wins
fn ParseCommandLine(args) -> Result<CmdOverrides>    // internal；无兼容承诺（父详设 §7）
fn LoadManifest(manifestPath) -> Result<ManifestValues>   // 最小面：assetRoots/workerCount/
  // editorEnabled/logLevel/watchdogTimeouts 五键白名单；返回值含 unknownKeyCount 告警计数
错误码归因：复用 Core 通用段 0x0001（父详设 §4 P2-8 口径——InvalidParam/Malformed/NotFound）；
  未知键**不是错误**（Result 成功 + 告警计数递增）
```

- **线程约束**：BuildEngineConfig 全链单线程调用（装配前窗口，无并发入口；§8 并发类仅做单线程断言）；
- **告警计数**（未知键约束落实）：`unknownKeyCount` + 逐键去重名单，随构建完成一次性输出告警日志（Core 日志面），不进错误码、不中断构建。

## 3. 数据模型（所有权、生命周期、指针/引用约束）

- 自有状态：EngineConfig 构建临时上下文（FrameArena 语义，随构建返回回收——父详设 §3"禁止跨阶段缓存装配期临时对象"）；
- **所有权**：EngineConfig 所有权链 = 本叶构建 → 调用方（APP-1/APP-3）持有并冻结；本叶返回后**不留存任何内部引用**；
- **生命周期**：一次性（进程启动单次调用）；无销毁路径（临时对象随装配期 FrameArena 回收）；
- **指针/引用约束**：返回的 EngineConfig 内字符串/路径字段由调用方持有的分配器管辖（Tag=Temp），**禁止返回指向清单临时解析缓冲的悬垂引用**（清单缓冲在 Build 返回前释放/移交完毕）；`gameModulePath?` 为可选字符串，缺省语义（静态注册表默认项）由消费方 APP-3 解释，本叶不展开。

## 4. 关键流程时序（初始化 / 更新 / 异步 / 销毁）

```
初始化：BuildEngineConfig 一次性调用（APP-1 入口路径主用；APP-3 保留重试路径）
  ① 清单存在？→ LoadManifest：打开 → 白名单五键读取 → schema 外键逐个忽略 + unknownKeyCount++
  ② ParseCommandLine：逐参数解析 → CmdOverrides
  ③ 归并：清单为底、命令行覆盖、默认值回填（windowDesc/arenaSizes 等内置默认）
  ④ 合法性初检：workerCount>0、ioThreadQuota≥0、assetRoots 非空可解析路径、logLevel 枚举合法
  ⑤ 冻结封装返回（const 语义生效点）
更新：无　异步：无（全同步）　销毁：无独立路径（临时上下文随 FrameArena 回收）
```

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 清单文件缺失 | 内置默认值 + 命令行兜底构建成功 + 告警计数（清单为可选输入；assetRoots 等均有内置默认） | 软降级 |
| 清单格式损坏（Malformed） | Result 失败（复用 Core 0x0001）→ 调用方 APP-3 路由 ExitCode=3 | 无 |
| 非法值（workerCount≤0、logLevel 越界等初检失败） | Result InvalidParam → APP-3 ExitCode=3 | 无 |
| **schema 外未知键** | **忽略 + unknownKeyCount 告警计数 + 去重名单日志**（不失败、不透传、不缓存） | 告警 |
| 命令行无法识别参数 | 忽略 + 告警计数（命令行无兼容承诺，宽容解析） | 告警 |
| 重复键冲突 | last-wins（v1-frozen 归并规则）+ 告警计数 | 告警 |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| BuildEngineConfig 总耗时 | ≤10ms（一次性） | 计入父详设 §6 装配 ≤800ms 预算的 App 段余量 |
| 复杂度 | O(参数数 + 清单键数) | 无嵌套解析、无递归 |
| 内存 | 临时上下文 ≤64KB（Tag=Temp） | 随构建返回回收 |
| 热点 | **无稳态热点** | 一次性路径，不做缓存优化 |

**压测验收**：64KB 参数串 / 200 个参数解析；100 个 schema 外未知键 → 计数与去重名单正确；清单 1MB 上限读取不超预算。

## 7. 序列化/持久化规则

- 本叶**即序列化输入面**（清单读取），但**无自有持久化格式**：清单 schema 归打包工具链，**不在引擎 ABI 承诺内**（父详设 §7 / AP-ARB-3）；
- 命令行解析 internal，无兼容承诺（仅文档化约定：`--key=value` 形式、last-wins）；
- 不写任何文件（含告警日志落盘——告警走 Core 日志面）。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 清单+命令行覆盖归并正确（三源优先级：命令行 > 清单 > 默认）；五键白名单逐键读取；初检通过路径 |
| 边界 | 空命令行；清单全缺省键；重复键 last-wins；布尔键写法变体（true/false/1/0）；`gameModulePath` 缺省可选语义 |
| 异常 | **未知键 → 忽略 + unknownKeyCount 断言（不失败不透传）**；非法值 → InvalidParam；清单损坏 → Malformed；清单缺失 → 默认值软降级 |
| 并发 | 单线程断言（BuildEngineConfig 重入/并发调用 = 返回失败——装配前窗口契约） |
| 合规 | 除 Core 外模块符号零引用扫描；schema 外键读取扫描（读取键集合 ⊆ 白名单五键的静态核对）；engine_config.h 为 EngineConfig 唯一定义点（全仓重复定义扫描为零） |

## 9. 待权衡候选方案清单

| # | 决策点 | 候选方案 | 说明 |
|---|---|---|---|
| APP-2-T1 | 未知键告警的日志粒度 | A=汇总一条（计数+名单，当前默认）／B=逐键一条 | B 利于打包工具联调但日志噪声大；建议 A，AP-ARB-3 schema 落定时一并复议（提交 guardian 收集） |
| APP-2-T2 | 清单路径发现规则（相对可执行文件 vs 相对 CWD vs 平台约定目录） | A=相对可执行文件（当前默认，可重定位）／B=平台约定目录（符合 OS 惯例但分散） | 影响 5 平台入口行为一致性；M7 打包验收前裁决（提交 guardian 收集） |
