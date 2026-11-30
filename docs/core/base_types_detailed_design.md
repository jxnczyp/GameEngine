# Core/base_types 叶子详细设计（L1-1 公共类型源与故障表达原语）

> 文档版本：v1.1（v1 初版 2026-11-28；工单包 ⑥ BT-3 决议注记回填）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：docs/core_module_detailed_design.md v1.1（映射小节：§2.1、§2.1.1、§2.2、§2.3 仅枚举、§2.5、§2.12、§3.1、§3.2、§5.2 Verify 调用点边界、§8 句柄/Result 行）
> 拆分文档：docs/core/split_L1.md（L1-1；§3 模块内 DAG 拓扑序第 1 位，零模块内依赖）
> 行数预算：≈420 业务 C++ 行（≤500 规约内，无豁免）
> 模板结构：遵循 docs/editor_module_detailed_design.md §0~§9

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版详设，提交 guardian 校验：冻结面唯一归属（Handle/Result/ErrorCode 分段/MemTag v1.1 枚举 11 值）、零模块内依赖、Verify→diag 零反向边设计 |
| R1 | 决议回填（工单包 ⑥） | BT-3 人工决议落地（路线③，2026-11-28，归档 LEAF-BATCH2-ARB6-10.md 决议⑥）：§9 BT-3 关闭——维持 11 值紧凑、拒绝扩展位预留；MemTag v1.1 冻结面不变；本叶其余章节零改动 |

---

## 1. 模块定位与边界

### 1.1 做什么（唯一职责）
- **全引擎公共类型定义源唯一定义点**：Handle\<T\> / HandleTable\<T\>（父 §2.1）、Result\<T\> / ErrorCode 分段（父 §2.2）、MemTag 枚举（v1.1，11 值，父 §2.3 枚举部分）；
- **故障表达原语**：Log / LogLevel / KASSERT / Verify（父 §2.5）——Result.MakeErr→Log 强耦合（API-R04 错误不静默）在本叶内消解，不产生跨叶边。

### 1.2 明确不做什么（边界裁剪）
- **不含**崩溃报告与 CPU 打点（归 diag 叶）——本叶 Verify 失败仅终止进程，不感知报告生成（见 §4.4 调用点边界）；
- **不含**分配器实现（归 memory 叶）——本叶仅定义 MemTag 枚举，不做 Tag 记账；
- **不含**容器、并发队列、事件、任务、平台、序列化类型；
- **MemTag 枚举（11 值）唯一归属本叶**：其余 9 叶与全部下游模块禁止复述/改写枚举定义（冻结面唯一归属，split §7 移交说明）；
- HandleTable\<T\> 仅作为句柄表 Owner 模块的内部工具类，禁止作为跨模块公共 API 出现（父 §2.1 / X09 定性）。

### 1.3 依赖上下（split §3 拓扑序第 1 位）
- **允许依赖**：仅 C++ 标准库；**零模块内依赖（Core 内 DAG 最底层）**；
- **禁止依赖**：Core 内其余 9 叶（反向即成环）；任何其他引擎模块（DEP-R01：Core→\* banned_edges，含 Profiler）；
- **被依赖**：memory、containers、chan、eventbus、binser、platform、diag、jobs、runtime 全部 9 叶（允许，单向）。

---

## 2. 对外公开 API 契约

> 记法：伪签名（签名级占位，零实现代码）；线程标注遵循 THR-R01；本叶 ABI 档位承父 §2.12 总表。

### 2.1 句柄（v1-frozen）
```
type Handle<T>            // 8 bytes, align 4, trivially copyable
  fields: u32 index; u32 generation
  fn IsValid() -> bool                          // [Any]；index != INVALID && gen != 0
  constant: Handle<T> Null                      // {0xFFFFFFFF, 0}

type HandleTable<T>        // 【Owner 模块内部专用工具类，禁止跨模块公共 API】
  fn Acquire() -> Handle<T>                     // [Owner 主控线程] O(1) 摊还；耗尽返回 Null 并 Warn
  fn Release(Handle<T>)                         // [Owner 主控线程] O(1)；代际递增；重复释放 = 违规断言
  fn TryGet(Handle<T>) -> T*                    // [Owner 主控线程] O(1)；失效返回 nullptr（MEM-R04）；
                                                //  返回指针仅限当帧同步点内使用（API-R06）
  fn GetUnsafe(Handle<T>) -> T&                 // [Owner 主控线程] O(1)；DEBUG 校验，RELEASE 无校验；
                                                //  【本叶唯一实现点】其他叶禁止复刻该语义
  fn Compact() -> void                          // [Owner 主控线程] O(n)；仅限编译期标记的帧同步点，
                                                //  调用前必须 Publish 槽位迁移事件（C-ARB-4 放行落点；
                                                //  分帧 Compact 策略归各 Owner 模块，本叶不设策略）
```

### 2.2 Result 与错误码（v1-frozen）
```
type ErrorCode = u32                       // 分段表承父 §2.2，本叶为登记表宿主（唯一权威）
type Result<T>
  fn IsOk() / IsErr() -> bool                  // [Any]
  fn Unwrap() -> T                             // 仅 DEBUG 可用；RELEASE 编译期禁用（调用点改 TryUnwrap/ValueOr）
  fn TryUnwrap(T& out) -> ErrorCode            // [Any][RELEASE 安全]
  fn ValueOr(T fallback) -> T                  // [Any]；Err 时记 Warn（不静默）
fn MakeOk(T) -> Result<T>
fn MakeErr(ErrorCode, ctx: string_view) -> Result<T>   // [Any]；ctx 经 Log 输出（API-R04，同叶内消解）
```

### 2.3 MemTag 枚举（v1-frozen，11 值）
```
enum MemTag : u8 { PerFrame, Asset, ECS, Renderer, Physics, Editor, String, Temp, Serialization, RAHI, Scene }
  // 枚举值定义唯一归属本叶；v1.1 修订（ARB-D06，增补 RAHI/Scene）冻结面随之唯一落位本叶；
  // 任何变更走 ARB-D06 流程，禁止其他叶私增枚举值
```

### 2.4 日志与断言（v1-frozen）
```
enum LogLevel : u8 { Trace, Debug, Info, Warn, Error, Fatal }
fn Log(LogLevel, channel: string_view, fmt...)   // [Any]；Fatal 输出后终止进程（见 §4.4，报告由 diag 承接）
fn KASSERT(cond, msg...)                         // [Any]；DEBUG 必然生效；RELEASE 由 KESTREL_ASSERT_LEVEL:
                                                 //  {Off, Minimal, Full} 构建开关决定
fn Verify(cond, msg...)                          // [Any]；RELEASE 也生效的硬断言；失败 = Fatal 日志 + 进程终止
```

### 2.5 线程约束与 ABI 稳定标记汇总
| 接口组 | 档位 | 线程约束 |
|---|---|---|
| Handle / HandleTable 语义 / Result / ErrorCode 分段 / MemTag 枚举值 | v1-frozen | HandleTable 全组 [Owner 主控线程]；其余 [Any] |
| 容器成员函数之外的本叶接口 | — | 无 evolving 项；本叶无 v1-evolving 接口 |

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

### 3.1 Handle\<T\>（承父 §3.1，冻结复述禁止，此处仅登记归属）
- 布局/Null 语义/代际回绕告警（≥2^32 次释放）唯一归属本叶；句柄为弱票据，表归 Owner 模块；
- 禁止：从句柄推导裸指针后跨同步点持有（MEM-R03/API-R06）。

### 3.2 Result\<T\>
- 布局 `{ ErrorCode(4B); T }`；值语义自带；禁止堆上持有（用完即弃）。

### 3.3 HandleTable 内部布局
- **internal，不承诺 ABI**：存储结构候选见 §9；Compact 迁移的槽位重排细节 internal；
- 生命周期：归 Owner 模块，随 Owner 创建/销毁；本叶不持有全局表实例。

### 3.4 指针/引用约束
- TryGet/GetUnsafe 返回指针仅限当帧同步点内使用；禁止缓存 T*；
- Log 的 fmt 参数为 string_view（非裸指针）；Result 禁止返回内部对象裸指针（API-R01）。

---

## 4. 关键时序流程

### 4.1 初始化
- Log 后端就绪（控制台 + 可选文件，由 runtime 叶在 Core::Init 编排中调用，本叶提供 Init 原语，签名 internal）；
- KASSERT/Verify 无状态，无初始化；MemTag 枚举为编译期常量。

### 4.2 更新
- 无每帧编排逻辑；HandleTable Compact 由各 Owner 模块在编译期标记的帧同步点自行调用（C-ARB-4：同步点语义本叶冻结，分帧预算归 Owner）。

### 4.3 异步
- 本叶无异步路径；MakeErr→Log 在任意线程调用，Log 后端须线程安全（串行化输出）。

### 4.4 销毁与 Verify→崩溃报告调用点边界（关键防环设计）
- **Verify/KASSERT 失败路径**：Fatal 日志 → 进程终止（abort 语义）；
- **零反向边设计**：本叶是 DAG 最底层，禁止调用 diag；崩溃报告由 diag 叶的信号处理器（SIGABRT 已注册）在终止时承接生成——本叶仅负责"判定失败 + 记录 + 终止"，不感知报告生成（split L1-1 映射 §5.2 调用点边界）；
- Log 后端 Shutdown：flush 后关闭（由 runtime 编排，本叶提供 Shutdown 原语）。

---

## 5. 异常失败路径、降级策略

| 失败 | 处理 | 降级/隔离 |
|---|---|---|
| Log 后端写失败（文件不可写/磁盘满） | 降级到 stderr 输出；连续失败静默丢弃（防日志风暴） | 不抛异常；不影响业务路径 |
| HandleTable Acquire 耗尽 | 返回 Null + Warn 日志 | 调用方按容量规划失败处理，非 Fatal |
| Handle 代际回绕（≥2^32 次释放） | Warn 告警（加速模拟测试路径见 §8） | 不中断 |
| KASSERT 失败（DEBUG） | 中断进调试器 | — |
| Verify 失败（RELEASE） | Fatal 日志 → 终止进程（崩溃报告由 diag 信号处理器承接） | 进程级，唯一硬终止路径之一 |
| MakeErr 上下文写日志失败 | 错误码照常返回，日志降级按第 1 行策略 | 错误不静默的语义不因日志故障失效 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据（父 §6） |
|---|---|---|
| HandleTable TryGet/GetUnsafe | O(1)，RELEASE 无分支预测惩罚设计 | 全引擎热路径（热点函数） |
| Acquire/Release | O(1) 摊还 | 父 §2.1 |
| MemTag 枚举 | 编译期，零运行时开销 | — |
| Log（Trace 级关闭时判定开销） | <10ns/次（级别判定短路） | 日志不进帧预算热点 |
| 本叶每帧固定开销 | 0（无每帧路径；帧预算 0.2ms 中本叶份额 ≈0） | 父 §6 0.2ms 分配 |
| 压测验收 | 100 万句柄 Acquire/Release/GetUnsafe <50ms | 父 §6 M0 验收 |

**热点函数**：HandleTable.TryGet / GetUnsafe（全引擎热路径）。**风险**：GetUnsafe 绕过代际校验被滥用 → 悬垂访问（缓解：DEBUG 全校验 + R4 句柄追踪）。

---

## 7. 序列化/持久化规则

- **不涉及**。本叶无持久化格式；Handle 布局 trivially copyable 可被下游序列化（经 binser 叶），但格式 schema 归属各数据模块（父 §7）；
- ErrorCode 分段登记表（父 §2.2）与本叶绑定，新模块申请新段必须登记父详设 §2.2。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 句柄-正常 | Acquire/Release/TryGet/GetUnsafe 基本往返；Null 句柄全 API 幂等安全 |
| 句柄-边界 | Acquire 耗尽返回 Null 并告警；Release 后代际递增且旧句柄 TryGet=nullptr；2^31 次释放回绕告警（加速模拟） |
| 句柄-边界 | Compact 后旧句柄失效；Compact 前未 Publish 迁移事件（DEBUG 断言） |
| Result-正常 | Ok/Err 往返；TryUnwrap/ValueOr RELEASE 安全语义 |
| Result-异常 | Unwrap Err 断言（DEBUG）；MakeErr 上下文落日志；void 特化 |
| 断言-正常 | KASSERT 通过零开销；Verify 通过零开销 |
| 断言-异常 | Verify 失败终止路径（注入测试，验证 SIGABRT 可被 diag 承接——联调用例归 diag 叶） |
| 日志-并发 | 多线程 Log 无交错损坏、无死锁；日志风暴降级路径 |
| 并发-句柄表 | Owner 主控线程外调用 HandleTable（DEBUG 断言违规） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

> **决议状态注记（2026-11-28，工单包 ⑥ 落地）**：本叶 BT-3 已决议关闭（见下表标注）；§9 其余条目（BT-1/BT-2/BT-4/BT-5）维持开放收集状态不变。

| # | 权衡点 | 候选方案 | 备注 |
|---|---|---|---|
| BT-1 | Log 后端同步 vs 异步缓冲 | A=同步串行输出（简单、崩溃快照一致性强）vs B=异步缓冲批量 flush（低延迟，但 Fatal/崩溃时需 flush 协议，且 diag 日志快照一致性复杂化） | 影响与 diag 快照的协作口径 |
| BT-2 | HandleTable 内部布局 | A=开放寻址平铺数组（缓存友好）vs B=分块数组（Compact 迁移成本低） | internal，不承诺 ABI；影响 Compact O(n) 实际耗时（C-ARB-4 预算观测口径） |
| BT-3 | MemTag 枚举扩展位 | A=11 值紧凑占用 u8 全域 vs B=预留高 4 位为扩展段（未来新模块 Tag 免 ARB-D06 位段争议） | 冻结面变更须走 ARB-D06，此处仅预留提案。**已决议关闭（工单包 ⑥，路线③，2026-11-28，归档 docs/arbitration_records/LEAF-BATCH2-ARB6-10.md 决议⑥）**——路线③落定：维持 11 值紧凑（u8 全域占用），**拒绝扩展位预留**；MemTag v1.1 冻结面不变；**不登记扩展议题**（未来增 Tag 一律走 ARB-D06，复用 R-ARB-6+S-ARB-5 先例——UE 对标无放行扩展位依据，维持自研紧凑位段）。本条目不再作为开放权衡工单收集 |
| BT-4 | KASSERT RELEASE=Minimal 的断言集合 | A=仅句柄表重复释放等内存安全类 vs B=含关键契约校验（Owner 线程标注等） | 影响发布构建性能与安全平衡 |
| BT-5 | Result Unwrap RELEASE 编译期禁用的实现口径 | A=删除符号（链接期暴露违规）vs B=编译期属性标记 | 影响 API-R04 违规发现时机 |
