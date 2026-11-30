# Audio 叶子详设：AU-7 模块生命周期与观测（module_lifecycle）

> 文档版本：v1.1（2026-11-29 架构收口修订批：§2/§5 关停段线程退出证明口径修订——join 成功为唯一证明，超时 → 进程级终止兜底 ProcessTerminate(3)（App §4.5）；**用户直接授权修订批，待 guardian 事后复核**；v1.0 = 2026-11-29 module-designer 首版）　评审状态：**已冻结落卷（2026-11-29，9 新模块叶子批次）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 上位文档：[audio_module_detailed_design.md](../audio_module_detailed_design.md) v1.2 §2.1/§4.1/§4.2 Game 侧/§4.4/§2.4/§5 Init 两行/§6 Update 行/§7/§8 合规类 · 拆分：[split_L1.md](split_L1.md) §3 AU-7 行
> 决议归档：[MODULE-BATCH-ARB11-19](../arbitration_records/MODULE-BATCH-ARB11-19.md)
> 宪法锚点：**AU-ARB-1=路线①（关停序 lifecycle 落位本叶；THR-R09 段位编排唯一执行点）**· THR-R01/R08/R09 · MEM-R01/R05 · API-R04/R05（事件通道②）· ASSET-R02（LoadSync 零调用点）· Core §4.3（分配器残留自检口径）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈280 行（**≤500 达标，零豁免**）
> 依赖边核对：AU-7→AU-1/AU-2/AU-3/AU-4/AU-5/AU-6（split_L1 层内边集，六叶全集——模块唯一门面叶）+ 模块级 Core（EventBus/FrameTime/MemTag/Zone 原语）+ **Profiler（观测边打点调用——业务→Profiler 显式允许边，global_deps v1.4 `audio: [core, asset, profiler]` 一致，无需回填工单）**；Asset 符号零直连（经 AU-4 接缝），**零缺边零冲突**。
> **编码时点约束（登记）**：Core §2.9 音频输出原语（AU-ARB-2）回填完成前本叶 Init/Shutdown 设备相关步不视为可编码（NW-ARB-4/IN-ARB-10 先例同构）。
> 决议内化（工单包⑬）：AU-ARB-1=路线①（**§4.4 关停序唯一编排落位本叶**：停命令断言 → 全 voice 快停 → 调 AU-6 有界 join 原语（超时强制终止 + Fatal——**2026-11-29 收口修订：该决议的"强制终止 + 继续关停序"处置已被取代为"join 成功 = 退出唯一证明，超时 → Fatal + 进程级终止兜底 ProcessTerminate(3)，不再继续关停序"，见本叶 v1.1 §2/§5；AU6-R4 原文保留作历史记录**）→ 关设备 → clip 全量结算 → 释放预分配 → Tag=Audio 残留自检；创建权在 AU-6、本叶仅调其生命周期原语，零 spawn/join 直接符号）；AU-ARB-4=方案 C（**核账面落位本叶**：Shutdown 残留自检，Tag=Audio 统计非零 = Error 日志不阻塞退出；MemTag 合规扫描"仅 Tag=Audio"核账点）；命令入队 = 调用点即时 TryPush 单一口径（**Update 无批量入队暂存**——R2 P2-1，本叶 Update② 仅状态刷新与命令确认消费）；Init 失败 = **状态上报，模块不自裁**（App 裁量退出或降级；Null 后端全量 API 可用）；deviceName string_view 契约**取严者适用**（本叶 QueryAudioStats/事件载荷出口执行）；GetVoiceState 原子发布口径（翻转方写 = 本叶 Update① 执行）。

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

模块唯一 Init/Update/Shutdown 入口与观测统计面：Init 装配（设备能力查询/打开 + 预分配转发 + [Audio] 线程启动转发 + 事件注册）、Update（排空回写 + 状态镜像刷新 + 命令确认消费 + 事件 Publish）、Shutdown（**THR-R09 关停序编排**：调 AU-6 有界 join 原语的 lifecycle 落位）、QueryAudioStats、AudioDeviceChanged 发布面、MemTag=Audio 核账。

### 1.2 做什么 / 不做什么

- **做**：
  - **Init**（[Game]，预算 <20ms）：Core 音频输出原语能力查询（AU-ARB-2 默认表述）→ 设备枚举 + 按配置打开（失败 → Result{DeviceOpenFailed} → **Null 后端静音降级，Err = 状态上报，模块不自裁**；Null 后端全量 API 可用）→ 预分配转发 AU-3（Tag=Audio）→ 混音线程启动转发 AU-6（SpawnMixerThread）→ RegisterEvent 注册（重名 → Result 失败 = App 启动终止，工程错误口径）；
  - **Update**（[Game]，≤0.1ms）：① 排空 AU-3 回写 MPSC：voice 终止 → RetireVoiceSlot（槽位回收 + 代际递增）+ AU-4 NotifyVoiceDetached（活跃计数归零 Unpin 结算）；设备翻转 → AudioDeviceChanged Publish 入总线（[Any→Game 投递] 同步点派发语义）；② 状态刷新与命令确认消费（镜像推进——**无批量入队暂存**，R2 P2-1 单一口径）；③ AudioStats 更新（droppedCommands/underrunCount 非零 → 面板可见）；漏调 Update DEBUG 断言（回写积压检测，AU7-R3）；
  - **Shutdown**（[Game]，THR-R09 段位）：停命令断言（Shutdown 后 Play/Update 调用 = 违规断言）→ 全 voice 快停（fadeOut=0 命令经 AU-2 面）→ SetPausedDeviceOutput → **调 AU-6 RequestDrainAndJoin（有界等待消费完成；join 成功返回 = [Audio] 线程退出唯一证明；超时未确认退出 → 记 Fatal 日志 + 本段失败上报编排面 → 触发进程级终止兜底 ProcessTerminate(3)（App §4.5，2026-11-29 收口修订——取代 v1.1 原"超时强制终止 + 继续关停序"表述：超时后线程最后一次访问未证明结束，继续关设备/释放预分配与其构成竞态））** → 关闭输出设备（经 Core 原语；仅 join 确认后执行）→ AU-4 clip 全量 ReleaseClip（Unpin + 引用结算；资源销毁权归 Asset evictor）→ AU-3 ReleaseAll（释放预分配缓冲）→ **Tag=Audio 残留自检**（统计非零 = Error 日志，不阻塞退出，Core §4.3 口径）→ 模块逆序析构；
  - **QueryAudioStats**（[Any]）：AU-3 镜像 POD 值拷贝 + **deviceName string_view 出口**（至下次 Query 前有效；DeviceChanged 后须重新 Query——与 Core §2.8 本帧末有效契约**取严者**适用）；
  - Zone 登记：UpdateMs（本叶 Update 包裹）/ MixComputeMs（AU-6 周期包裹）共 **2 Zone**（设施经 Core 边、调用归属 Audio→Profiler 观测边，低侵入口径）；
  - 无自有帧尾安全队列依赖（无 GPU 资源）、无 Job 依赖（零 Job 提交）登记。
- **不做**：每帧播放/混音业务（AU-2/5/6）；命令入队（调用点即时，AU-2）；Pinned/结算实现（AU-4，本叶仅编排调用）；队列/池结构（AU-3）；混音算式（AU-5）；线程 spawn/join 直接调用（创建权唯一在 AU-6）；Asset 直连（经 AU-4）；平台条件编译与设备直接访问（全经 AU-6 原语接缝）；序列化（模块无自有持久化格式，Core §7 schemaId 零新增——仅登记口径）。

### 1.3 允许依赖

- 层内：AU-1（Stats/事件载荷/错误码）、AU-2（Shutdown 全 voice 快停命令面）、AU-3（排空/镜像刷新/预分配与释放调用）、AU-4（Update① 结算 + Shutdown clip 全量结算）、AU-5（MixComputeMs Zone 语义登记）、AU-6（Init 线程启动转发 + 关停序有界 join 原语调用）；
- 模块级：Core（EventBus/FrameTime/MemTag/Zone 原语/Result）、**Profiler（观测边打点调用——显式允许边）**。

### 1.4 禁止依赖 / 禁止调用清单

- **帧内业务实现符号**（AU-2 提交侧/AU-5 算式/AU-6 周期循环私有面——本叶无混音无提交逻辑）；
- **Asset 一切符号**（经 AU-4 接缝；LoadSync 零调用点，ASSET-R02 机读项）；
- **平台条件编译与设备直接访问**（全经 AU-6 原语接缝，DEP-R03）；
- **线程 spawn/join 直接调用**（创建权唯一在 AU-6，本叶仅调其暴露的生命周期原语——AU-ARB-1 联动分工）；
- **线程创建/join/优先级符号**（AU-6 唯一线程面的禁区回声——本叶禁直呼系统线程 API）；
- Scene/Renderer 一切符号（DEP-R11）+ 无边即禁全集其余符号（ECS/Math/Physics/Animation/UI/Network/Navigation/Streaming/Localization/Editor）；
- 稳态堆分配（零分配面；镜像/Stats 出口全值语义 POD）。

---

## 2. 对外公开 API 契约

> 本叶为**模块对外唯一门面叶**：Init/Update/Shutdown/QueryAudioStats 签名 = 详设 §2.1/§2.4 v1-frozen/v1-evolving 面的实现承接（签名逐字对齐，零新增/零修改）；层内六叶私有面经本叶编排，不外泄。
> 签名记法：伪签名（意图级，零实现代码）。

```
fn Init(cfg: AudioConfig) -> Result<void>
  // [Game]；预算 <20ms（无资源加载、无 GPU 依赖）。装配链：
  //   ① Core 音频输出原语能力查询（AU-ARB-2 默认表述；无任何输出设备原语 =
  //      Null 设备后端静音运行——非 Init 失败，音频缺失不阻断引擎可用性）
  //   ② 设备枚举 + 按配置打开（失败 → Result{DeviceOpenFailed} → Null 后端静音
  //      降级——Err = 状态上报，App 裁量退出或降级运行，模块不自裁；Null 后端
  //      全量 API 可用（静音输出，非部分禁用））
  //   ③ AU-3.Preallocate（Tag=Audio 一次性预分配；失败 → Result 上报，不自裁）
  //   ④ AU-6.SpawnMixerThread（[Audio] 创建权落位面，本叶仅转发）
  //   ⑤ RegisterEvent 注册 AudioDeviceChanged（重名 → Result 失败 = App 启动终止
  //      工程错误口径）
  // 装配点默认表述：Core/Asset 之后、Editor::Init 之前（App 装配序精确阶段位随
  // App 装配序回填——AU-ARB-2 一并提请，IN-ARB-10 先例同构，登记项非裁决项）

fn Update(ft: FrameTime) -> void
  // [Game]；App 主循环每帧驱动（帧 N 逻辑段）；预算 ≤0.1ms：
  //   ① 排空 AU-3 回写 MPSC（批量上限 = AU7-R1 预算感知口径）：voice 终止 →
  //      AU-3.RetireVoiceSlot（代际递增）+ AU-4.NotifyVoiceDetached（归零 Unpin 结算）；
  //      设备状态翻转 → AudioDeviceChanged Publish 入 Core 总线队列（下个同步点
  //      派发——[Any→Game 投递] 既有语义；发布时点 = AU7-R2）
  //   ② 状态刷新与命令确认消费：镜像推进（AU-3 Publish 原语调用 = 翻转方 [Game] 写）
  //      ——**无批量入队暂存**（Play/Stop/Set* 已于各 API 调用点即时 TryPush，
  //      R2 P2-1 单一口径，机读可核：本叶零 TryPush 符号）
  //   ③ AudioStats 更新；droppedCommands/underrunCount 非零 → 面板可见
  //  Update 不做 IO、不等待混音线程（THR-R08）

fn Shutdown() -> void
  // [Game]；THR-R09 段位编排（唯一落位本叶）：
  //   停命令断言（Shutdown 后 Play/Update 调用 = 违规断言，工程错误不静默）
  //   → 全 voice 快停（fadeOut=0，经 AU-2 Stop 面）
  //   → AU-6.SetPausedDeviceOutput(true)
  //   → AU-6.RequestDrainAndJoin（有界等待 [Audio] 消费完成；join 成功 = 线程退出唯一证明；
  //     超时未确认退出 → Fatal 日志 + 进程级终止兜底 ProcessTerminate(3)（App §4.5），
  //     THR-R08 不无限等待、不再继续关停序）
  //   → 关闭输出设备（经 Core 音频原语）
  //   → AU-4 clip 全量 ReleaseClip（Unpin + 引用结算；资源销毁权归 Asset evictor，
  //     防双重销毁）
  //   → AU-3.ReleaseAll（释放预分配缓冲）
  //   → Tag=Audio 残留自检（统计非零 = Error 日志，不阻塞退出——Core §4.3 口径）
  //   → 模块逆序析构；无自有帧尾安全队列依赖（无 GPU 资源）、无 Job 依赖

fn QueryAudioStats() -> AudioStats
  // [Any]；性能面板数据源；AU-3 镜像 POD 值拷贝（原子发布口径：翻转方写、[Any] 读，
  //  无撕裂读取）。
  //  **deviceName string_view 出口契约（取严者适用）**：指向内部设备名缓冲（AU-3
  //  DeviceNameBuffer），至下次 QueryAudioStats 调用前有效；DeviceChanged 后须重新
  //  Query——与 Core §2.8 事件载荷本帧末有效契约**取严者**适用（调用方禁跨 Query 缓存）
```

- **线程约束（逐 API，THR-R01）**：Init/Update/Shutdown = **[Game]**（App 主循环装配/驱动/逆序关停）；QueryAudioStats = **[Any]**（只读 POD 值拷贝 + string_view 视图）。跨线程调用未标注接口需走消息队列（THR-R01）。
- **ABI 稳定标记**：Init/Update/Shutdown 签名与失败语义（Err = 状态上报不自裁）= **v1-frozen**；AudioConfig 字段/AudioStats 字段/AudioDeviceChanged 载荷 = v1-evolving（只增）；deviceName string_view 生命周期契约 = v1-frozen。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- **所有权**：本叶无自有长命数据（Stats 镜像载体归 AU-3、事件载荷类型归 AU-1、设备会话归 AU-6/Core 原语）；模块门面状态（Init/Shutdown 阶段位、停命令断言旗标）为本叶唯一自有状态（原子 u8，[Game] 单写者）；
- **生命周期**：模块生命周期 = Init（<20ms）→ 稳态（Update 每帧驱动）→ Shutdown（THR-R09 全序）；门面状态生命周期随模块；无跨帧自有堆对象；
- **指针/引用约束**：
  - QueryAudioStats 返回 deviceName = string_view 视图（AU-3 DeviceNameBuffer 宿主；**取严者**口径出口执行；调用方禁跨 Query 缓存、DeviceChanged 后必须重新 Query）；
  - 事件载荷指针/引用禁跨帧持有（Core §2.8）；
  - 层内六叶私有面禁外泄（门面叶唯一暴露面 = 上列四签名 + AU-1 公共类型）；
  - 镜像翻转写仅经 AU-3 Publish 原语（本叶零直接原子操作符号——载体面单点）；
- **MemTag v1.2**：本叶零堆分配面（稳态与全路径）；**核账面** = Shutdown 残留自检执行点（Tag=Audio 统计非零 = Error 日志不阻塞退出；MemTag 合规扫描"仅 Tag=Audio"的核账落位——AU-ARB-4 方案 C）。

---

## 4. 关键时序流程

- **初始化（§4.1，App 装配层驱动）**：App（装配）→ Init 五步链（能力查询 → 设备打开 → 预分配转发 → 线程启动转发 → 事件注册）→ 返回 Result<void>；失败语义 = 状态上报，App 裁量（模块不自裁）；装配点默认表述 Core/Asset 之后、Editor::Init 之前（精确阶段位随 AU-ARB-2 提请回填，登记项）；
- **每帧更新（§4.2 Game 侧展开）**：Update 三步（① 排空回写/结算/事件 Publish → ② 镜像刷新与命令确认消费（无批量入队）→ ③ Stats 更新）；混音执行面在 [Audio] 侧经设备回调驱动（与帧边界无绑定——AU-6 承接）；
- **异步路径**：无自有异步（clip 加载异步 = AU-4/Asset 面；事件订阅登记 = 本叶 Init 步⑤，回调解耦至 AU-4/AU-6）；
- **关停（§4.4，THR-R09 段位，唯一编排落位）**：见 §2 Shutdown 全序（九步）；
- **销毁**：模块逆序析构收尾（关停序末段）；Tag=Audio 残留自检为最后核账点。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Init 无输出设备/设备原语缺失 | Null 设备后端静音运行（**全量 API 可用**，输出为零）+ Warn 留痕 | 非 Fatal（音频缺失不阻断引擎）；**Err = 状态上报，App 裁量退出或降级运行（模块不自裁）**；设备恢复后可经重路由激活 |
| Init 设备打开失败 | Result{DeviceOpenFailed} → 静音降级运行 | 同上（Err = 状态上报，模块不自裁；Null 后端全量 API 可用）；降级形态面板可见 |
| Init 预分配失败（AU-3） | Result{OutOfMemory/InvalidParam} 透传 → 状态上报 | 模块不自裁；App 裁量 |
| RegisterEvent 重名 | Result 失败 = App 启动终止（工程错误口径） | 不降级 |
| Shutdown 后 Play/Update 调用 | 违规断言（工程错误不静默） | DEBUG 拦截；RELEASE 停机位短路返回 |
| join 超时（AU-6 Forced） | Fatal 日志 + 本段失败上报 → **进程级终止兜底**（ProcessTerminate(3)，App §4.5；不无限等待，THR-R08） | 不再继续关停序（关设备/释放预分配全部交 OS 回收，永不析构——2026-11-29 收口修订；Fatal 日志非线程退出证明） |
| App 漏调 Update（装配错误） | DEBUG 断言（回写积压超阈值检测，AU7-R3 窗口口径；命令入队已前置至 API 调用点，无命令积压暂存面） | 工程错误不静默；RELEASE 不校验（热路径零开销） |
| Update 排空上限触发（回写风暴） | 分批排空，余量下帧续排（AU7-R1 口径） | Game 线程预算保护（≤0.1ms）；终止结算最终一致性收敛 |
| Tag=Audio 残留非零（Shutdown 自检） | Error 日志（不阻塞退出） | Core §4.3 口径；MEM-R05 违例追责面 |
| 稳态堆分配 >0（Tag=Audio 监控） | PERF 面板按 Tag=Audio 定位分配点 | MEM-R05 豁免须仲裁（ARB-D02） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Update | ≤0.1ms/帧（O(回写事件数)；命令入队已前置至各 API 调用点 O(1)，无批量入队面） | PERF-R02 Game 线程 8ms 预算的分配（≤1.5%） |
| Init | <20ms（无资源加载、无 GPU 依赖） | 详设 §4.1 |
| QueryAudioStats | O(1)，<1µs，零分配 | [Any] 面板高频路径 |
| Shutdown | 有界（join timeoutMs 配置面） | THR-R08/R09 |
| 全路径堆分配 | 稳态 0（MEM-R05） | 零分配面 + Shutdown 核账兜底 |
| 打点开销 | 2 Zone ≤100ns/次（UpdateMs/MixComputeMs） | 06 §3 低侵入口径；Zone 仅 2 处审计 |
| 事件量 | AudioDeviceChanged 仅设备变更时发布（≤1 事件/变更） | Core 单帧 ≤1000 事件告警口径 |

- **热点**：Update① 排空/结算循环（O(回写数)）、镜像 Publish 翻转写；
- **复杂度**：Update O(回写事件数)；其余 O(1)/O(装配常数)；
- **压测指标**：Update ≤0.1ms 回归（回写风暴注入下 p99）；回写积压 DEBUG 断言窗口验证；Init/Shutdown 预算回归；30 分钟长跑零泄漏（与 Tag=Audio 核账联动）；Zone 仅 2 处侵入性审计。

---

## 7. 序列化/持久化规则

- 本叶**无自有持久化产物**；模块级口径：Audio 无自有持久化格式（混音态/voice 态/设备状态不序列化不落盘），Core §7 schemaId 登记**零新增**；
- AudioConfig 为运行时装配配置（EngineConfig 域），非持久化承诺接口（internal 序列化面）；
- App 侧音源/播放器状态持久化由上层自担（AU-ARB-10 口径；无 ECS 边 → 无 Scene 序列化钩子适用面）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Init 五步链全通（含装配点顺序对账）；Update 三步（排空→结算→Publish→镜像推进→Stats）全链对账；Shutdown 九步全序对账（THR-R09 段位逐步核对）；QueryAudioStats 镜像读回一致 + deviceName 契约（下次 Query 前有效）；2 Zone 触发核对（UpdateMs/MixComputeMs 各一次周期一次） |
| 边界 | Null 后端三档降级矩阵（无原语/打开失败/运行中丢失——各档 Err 均为状态上报、全量 API 可用）；回写风暴分批排空（上限触发 + 下帧续排收敛）；deviceName string_view 生命周期（DeviceChanged 后重新 Query 取严者口径）；RegisterEvent 重名终止 |
| 异常 | Update 漏调 DEBUG 断言（回写积压窗口）；Shutdown 后 Play/Update 违规断言；join 超时 Forced 路径（Fatal 触达 + 进程级终止兜底，关停序不再继续——App §4.5 口径）；Init 各步失败透传（预分配失败/线程 spawn 失败——全部状态上报不自裁核对）；Tag=Audio 残留非零 Error 核账 |
| 并发 | Update① 翻转方写 × [Any] QueryAudioStats/GetVoiceState 读并发一致性（无撕裂读取，Asset Record.state 先例口径）；事件 Publish 与总线同步点派发时序（≤1 事件/变更）；Shutdown 与 [Audio] 迟到回调竞态（AU-6 联测） |
| 性能 | Update ≤0.1ms p99 回归（含回写风暴）；Init <20ms / Shutdown 有界回归；QueryAudioStats <1µs 零分配探针 |
| 合规 | **MemTag 记账仅 Tag=Audio**（残留自检 + 合规扫描核账点，AU-ARB-4 方案 C）；**Zone 仅 2 处**（低侵入侵入性审计，调用归属 Audio→Profiler 观测边——设施经 Core 边双通道口径核对）；**[Audio] 线程创建合规核账点**（spawn/join 直接符号零命中——创建权唯一在 AU-6，本叶仅调原语）；**LoadSync 零调用点**（ASSET-R02）；Asset 直连符号零命中（经 AU-4 接缝）；平台条件编译零出现（DEP-R03）；banned_edges + DEP-R11 全集符号零引用（无边即禁显式全集 = Scene/Renderer/ECS/Math/Physics/Animation/UI/Network/Navigation/Streaming/Localization/Editor）；Core Event ABI 零触碰（载荷 POD、签名零修改审计） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| AU7-R1 | Update① 排空批量上限 | A=预算感知上限（≤0.1ms 分批，余量下帧续排，当前倾向）；B=每帧全排空（实现最简，回写风暴时 Game 线程预算失守） | §6 Update 预算、终止结算最终一致性 | 倾向 A（Game 线程预算保护 + 回写风暴隔离；终止事件经续排收敛，无丢失面） |
| AU7-R2 | AudioDeviceChanged 发布时点 | A=Update① 排空时即入总线队列（下个同步点派发，当前倾向）；B=帧末统一发布（批量聚合，时序复杂化） | Core 总线派发语义、[Any→Game 投递] 口径 | 倾向 A（派发语义不变——同步点消费；A 实现最直，事件量 ≤1/变更无聚合收益） |
| AU7-R3 | Update 漏调 DEBUG 断言窗口 | A=回写积压超阈值（连续 2 帧，当前倾向）；B=单帧积压即触发（mixBufferMs < 帧周期时单帧积压可为合法时序噪声，误报风险） | §5 装配错误检测、DEBUG 误报面 | 倾向 A（2 帧窗口滤除合法时序噪声；漏调必为持续性积压，检出性不降） |
| AU7-R4 | deviceHint 首选设备无效时的回退策略 | A=回退系统默认设备（一次重试语义）；B=严格失败（DeviceOpenFailed）——**与 AU-ARB-8 重路由策略面联动，倾向表述不构成对 AU-ARB-8 的预设结论** | §4.1 Init 失败语义、AU-6 设备面、AU-ARB-8 | 倾向 A（与 AU-ARB-8 默认 A 档"自动重路由"精神一致；但行为策略归属随 AU-ARB-8 裁决联动，本工单仅登记 Init 期单点口径，落定后叶内修订） |

> 工单移交：AU7-R1~R4 由 engine-architecture-guardian 收集为叶子权衡工单。AU7-R4 与 AU-ARB-8（waiting-arbitration）联动，不预设其结论。**编码时点约束**：AU-ARB-2 Core 原语回填完成前本叶 Init/Shutdown 设备相关步不视为可编码（NW-ARB-4/IN-ARB-10 先例同构）。
