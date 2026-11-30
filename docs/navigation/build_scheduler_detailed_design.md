# Navigation 叶子详设：NV-3 烘焙编排与自持限流队列（build_scheduler）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**待评审**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE3-LEAF-REVIEW.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放（受同模块挂起叶仲裁单时点约束的联动面除外）
> 上位文档：[navigation_module_detailed_design.md](../navigation_module_detailed_design.md) v2.1 §2.2/§3.2/§4.3/§4.1（预分配行）/§5（前四行）/§6（深拷贝与烘焙全程行）· 拆分：[split_L1.md](split_L1.md) §3 NV-3 行（纯编排面，不含任何几何算法）
> 宪法锚点：THR-R01/R03/R06/R08/R09 · MEM-R01/R02/R05 · DEP-R11 · MemTag v1.2（Tag=Navigation，NV-ARB-2=C）
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈300 行（**≤500 达标，零豁免**）

## 内化决议清单（工单包⑰，归档 [docs/arbitration_records/MODULE-BATCH-ARB11-19.md](../arbitration_records/MODULE-BATCH-ARB11-19.md)，2026-11-29）

| 决议 | 落定值 | 本叶承接点 |
|---|---|---|
| NV-ARB-1=A | App→Navigation 边维持未登记（终态），消费面经服务接口注入 | BeginBuild/GetBuildState/GetBuildFailure/CancelBuild/TakeBuildResult 对外签名经 NV-1 接口锚点被服务对象聚合转发，本叶对注入机制零感知 |
| NV-ARB-2=C | MemTag=Navigation（Core §2.3 v1.2，宪法 v1.5） | copyBuffer（入口深拷贝宿主）与 tileBuffer 集记账 Tag=Navigation（核账锚点①，split_L1 §2）；NV-4 栅格中间缓冲随 tileBuffer 宿主面归本叶提供 |
| NV-ARB-3=A | v1 自研，零第三方依赖 | 编排面零第三方库符号；算法调用 NV-4/NV-5 自研纯函数 |
| NV-ARB-4=①A | **轮询拉取主通道**（GetBuildState 同步点轮询，NW-ARB-5 方案 A 先例同构）；①B 事件推送不采纳留档关闭，零 Event ABI 触碰终态 | **轮询面唯一落位叶**：GetBuildState/GetBuildFailure [Any] 轮询读 + CancelBuild [Game]；全叶零事件/回调原语 |
| 撞号收口 | 0x0002_0005 登记序 Audio 在先（AU-ARB-3）；navigation 子格式编号顺延勘误，changelog 收口规则落账（NV-ARB-8 承接） | 本叶无 blob 面，仅错误码 0x0011 段引用（0001/0002/0003/0005），不涉子格式编号 |
| 0x0011 段含 0009 | 0001~0009 全集已落定（三处同步） | 本叶触发面 = 0001/0002/0003/0005；0009 触发面归 NV-6（经 TakeBakedView 后查询域） |
| NavGenerationSlot | 模块自持原子代际槽 | 发布点代际落地经 NV-2 注册缝（GenSlotPublish）执行，本叶不直触槽结构（§1.4） |
| BuildRecord+Queued | **BuildRecord 自持承载 + Queued 态自持排队**（Core JobSystem 无限流原语，PF-ARB-lessons 教训③——不虚构 Core 限流器） | **本叶为 BuildRecord 落位 Owner**：GetBuildState/GetBuildFailure/CancelBuild 三签名读写侧载体均落本叶持有的 BuildRecord（§3.1） |
| 零文件 IO | R2 勘误口径 | 本叶零文件 IO 原语 |
| 代际校验解析结构 | NavGenerationSlot（[Game] 写 / [Any] 读，THR-R03） | TakeBuildResult 发布链：本叶 [Game] 调 NV-2 注册缝，代际写侧执行点归 NV-2 |

---

## 1. 模块定位与边界

### 1.1 单一职责

烘焙请求**编排面**：BeginBuild 入口几何深拷贝、BuildRecord 槽表、模块自持 Queued 限流队列（maxConcurrentBuildJobs 承载态）、Job 提交/撤销信号、GetBuildState/GetBuildFailure 轮询面、CancelBuild 两态语义、TakeBuildResult 唯一发布点。纯编排——不含任何几何算法本体。

### 1.2 做什么 / 不做什么

- **做**：
  - BeginBuild 入口校验委托（0002/0003 判定调 NV-1 校验原语，失败 Job 不启动）+ 几何深拷贝（copyBuffer 一次性分配，O(输入字节数) 带宽）+ BuildRecord 创建 + 飞行数限流入队（按提交序放行）；
  - tile Job 编排（逐 tile 调 NV-4/NV-5 纯函数，tile 独立输出缓冲无共享可变状态）与 merge Job 依赖编排（依赖前序 tile 集）；
  - 产物自检调度（连通性采样校验函数面归 NV-5 提供，调度与失败转 Failed 归本叶）；
  - Building→Ready/Failed 原子发布 + FailureInfo 写入（发布契约：翻转前写入并此后不可变）；
  - TakeBuildResult 唯一发布点（调 NV-2 注册缝：注册进实例表 + GenSlotPublish 代际落地 + BuildRecord 终结缓冲释放）；
  - CancelBuild 两态语义（Queued = 队列纯出队零 Job 取消开销；Building = 撤销信号 → Job 检查点响应，tile 边界粒度）；
  - 烘焙全程 Zone 打点**调用点**（体素化/合并分段，经 Navigation→Profiler 显式观测边，打点宏形态遵从 Profiler v1.2 守卫口径——PROF_GUARDED 覆盖全部调用点）；
  - 关停排空/取消/在飞等待**原语**供给（编排执行归 NV-7）。
- **不做**：任何几何算法本体（归 NV-4/NV-5）、实例表结构与代际槽本体（归 NV-2，仅调用其注册/代际面）、轮询策略与调用频次（上层决策）、关停排空编排（归 NV-7）、烘焙完成事件推送（NV-ARB-4=①A 已决议不采纳）、FindPath 查询符号（NV-6 互不感知）。

### 1.3 允许依赖

- 层内：NV-1（类型/校验原语）、NV-2（发布注册与代际落地唯一缝）、NV-4（体素化链纯函数）、NV-5（网格构建链纯函数）；
- 模块级：Core（JobSystem 提交/撤销契约面、FrameArena、原子原语、分配原语记 Tag=Navigation）、Math（AABB/Vec3）。

### 1.4 禁止依赖 / 禁止调用清单

- NV-6 查询符号（编排与查询互不感知）；NV-7 内部符号（被 NV-7 调用，禁止反向）；
- NV-4/NV-5 内部结构裸指针逃出编排边界（仅经中间数据结构约定交接）；
- Scene/Renderer/ECS 一切符号（DEP-R11 宪法字面禁令——纯几何计算零 ECS 组件写路径，E-ARB-5 方案 A 写集授权模型不适用不复用不外溢）；
- 自行 std::thread（THR-R06 合规通道 = Core JobSystem 提交）；**虚构 Core 限流器/代际管理器**（PF-ARB-lessons 教训③——限流面与代际均模块自持）；
- 文件 IO 原语（零文件 IO）；第三方导航库（NV-ARB-3=A）；事件/回调原语（NV-ARB-4=①A 零事件面终态）；
- 直接 new/delete（MEM-R01，分配全量 Tag=Navigation）。

---

## 2. 对外公开 API 契约

> 本叶为模块内编排消费面（被 NV-7 调用编排）+ 对外签名**读写侧载体落位叶**：对外签名唯一定义点在 NV-1（服务接口锚点），GetBuildState/GetBuildFailure/CancelBuild/TakeBuildResult 的状态翻转与数据宿主归本叶 BuildRecord。

### 2.1 烘焙请求编排（对外签名载体实现）

```
fn BuildStart(NavBuildDesc) -> NavBuildHandle
                                          // [Game]；对外 BeginBuild 载体实现：①NV-1 校验原语
                                          //  （ValidateGeometry/ValidateAgentParams/
                                          //  ValidateBuildBounds——0002/0003 失败 → Result，Job
                                          //  不启动）；②入口几何深拷贝至 copyBuffer（一次性分配，
                                          //  O(输入字节数)；拷贝完成上层即可释放源数据——异步 Job
                                          //  只读拷贝，无借视图生命周期耦合）；③BuildRecord{Queued}
                                          //  创建落槽；④飞行数达 maxConcurrentBuildJobs 上限 →
                                          //  停留模块自持 Queued 队列（按提交序），槽位空出放行
                                          //  后提交 JobSystem（放行即 Building 态翻转）
fn PollBuildState(NavBuildHandle) -> NavBuildState
                                          // [Any]；对外 GetBuildState 载体实现：O(1) 读
                                          //  BuildRecord.state 原子 u8（THR-R03 可见性契约）——
                                          //  **轮询主通道唯一落位**（NV-ARB-4=①A）
fn PollBuildFailure(NavBuildHandle) -> FailureInfo
                                          // [Any]；对外 GetBuildFailure 载体实现：Failed 态可查原因
                                          //  （API-R04 不静默；读侧载体 = BuildRecord.failure）
fn BuildCancel(NavBuildHandle) -> ErrorCode
                                          // [Game]；对外 CancelBuild 载体实现：Queued 态 = 自持队列
                                          //  纯出队（零 Job 取消开销）；Building 态 = 撤销信号 →
                                          //  Job 检查点响应（tile 边界粒度）→ Cancelled；终态后
                                          //  幂等返回 0x0011_0005 AlreadyFinished（不告警）
fn BuildPublish(NavBuildHandle) -> Result<NavMeshHandle>
                                          // [Game]；对外 TakeBuildResult 载体实现：**唯一发布点**——
                                          //  Ready 态下调 NV-2 注册缝（baked 落 Record +
                                          //  GenSlotPublish 代际落地 + Ready 发布）→ 返回句柄；
                                          //  BuildRecord 终结、copyBuffer/tileBuffer 释放；消费后
                                          //  BuildHandle 终结；Failed/Cancelled 态调用 → 对应错误码
```

### 2.2 编排内部缝（供 tile/merge Job 与 NV-7）

```
fn SubmitTileJobs(BuildRecordRef, tilePlan)   // [Job Worker 发起点，经 JobSystem 提交（THR-R06）]；
                                              //  逐 tile 调 NV-4/NV-5 纯函数，tile 独立输出缓冲
                                              //  （宿主 = BuildRecord.tileBuffer 集，无共享可变状态）
fn SubmitMergeJob(BuildRecordRef)             // 依赖前序 tile 集的 merge Job 提交（调 NV-5 合并纯函数）
fn ScheduleSelfCheck(BuildRecordRef)          // 产物自检调度（连通性采样校验函数面归 NV-5）；
                                              //  失败 → Failed + FailureInfo（发布契约配对）
fn DrainQueue() -> u32                        // [Game]；NV-7 关停原语：自持 Queued 队列排空（纯出队，
                                              //  零 Job 开销），返回排空数——**仅本叶掌握队列结构**
fn CancelInflightAll(timeoutMs) -> u32        // [Game]；NV-7 关停原语：在飞烘焙有界超时撤销
                                              //  （Core Job 撤销口径；超时项标记 Cancelled 不阻塞关停，
                                              //  THR-R08/R09），返回取消数
fn ReadActiveBuilds() -> u32                  // [Any]；NavStats.activeBuilds 数据面（NV-7 拉取）
fn ReadLastBakeMs() -> f64                    // [Any]；NavStats.lastBakeMs 数据面（NV-7 拉取）
```

- **线程约束**：逐 API 已标注——BuildRecord.state 原子 u8（[Game]/编排 Job 写侧翻转 + [Any] 无锁读，THR-R03）；Job 提交仅经 Core JobSystem（THR-R06 合规通道，不自行 std::thread——烘焙为纯几何计算，无 ECS 组件写路径，E-ARB-5 不适用）；CancelInflightAll 有界超时（THR-R08/R09 关停口径）；跨线程调用未标注接口走消息队列（THR-R01）。
- **ABI 稳定标记**：NavBuildHandle 语义 / NavBuildState 枚举 / 0x0011_0001/0002/0003/0005 编号 / Poll 系列对外语义 = v1-frozen；BuildRecord 内部布局 / 队列结构 / tile 分块策略 / 撤销信号机制 = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

### 3.1 BuildRecord（烘焙期承载结构，本叶 Owner；与实例表分治）

```
BuildRecordSlotTable { 槽表（Init 预分配，Tag=Navigation） }
BuildRecord { state: NavBuildState（原子 u8——与 Record.state 同族形态：[Game] 写侧翻转 +
                        [Any] 无锁读，THR-R03）;
              failure: FailureInfo?（Failed 态写入后不可变——发布契约对齐 Asset §2.2 同名契约）;
              copyBuffer（BeginBuild 入口几何深拷贝宿主——一次性分配缓冲，Tag=Navigation）;
              tileBuffer 集（tile 独立输出缓冲，Tag=Navigation；NV-4 栅格中间缓冲随本宿主面记账）;
              cancelFlag（原子撤销信号——Job tile 边界检查点读取）;
              queuedLink（自持 Queued 队列链接位） }
                                          // 归属声明：GetBuildState/GetBuildFailure/CancelBuild
                                          //  三签名读写侧载体均落本结构；BeginBuild [Game] 创建，
                                          //  终态（Ready/Failed/Cancelled）经 TakeBuildResult 发布
                                          //  或释放路径终结
```

### 3.2 排队与缓冲契约

- **模块自持 Queued 限流队列（BuildRecord+Queued 决议落位）**：Core JobSystem 为通用执行面、**无限流原语**（教训③——不虚构"经 Core 限流器"）：飞行数达 NavConfig.maxConcurrentBuildJobs 上限时 BuildRecord 停留 **Queued 态（即模块自持排队的承载态）**，按提交序在槽位空出时放行至 JobSystem 提交；Queued 态取消为队列纯出队，零 Job 取消开销；
- **几何拷贝缓冲**：BeginBuild 入口一次性深拷贝（宿主 = copyBuffer，Tag=Navigation）；烘焙终态（Ready/Failed/Cancelled）即整体释放；tileBuffer 集同终态释放；
- **所有权**：BuildRecord 归烘焙槽表（与实例表分治，终态即回收）；copyBuffer/tileBuffer 归 BuildRecord；
- **生命周期**：Queued → Building → Ready（TakeBuildResult 发布后终结）/ Failed（+failure 不可变）/ Cancelled → 槽回收 + 缓冲释放；
- **指针/引用约束**：
  - Job Worker 对 copyBuffer 只读（入口深拷贝后无借视图耦合，源数据可即释放）；
  - tileBuffer 各 tile 独立、无共享可变状态（tile 间零交叉写——并行合规结构性依据）；
  - 禁止 BuildRecord 内部指针逃出编排边界（NV-4/NV-5 仅经中间数据结构约定交接）；
  - 禁止持有 Entity/场景对象引用任何形态（DEP-R11）；禁止缓存 NavMeshHandle 之外的实例表内部引用（发布只经 NV-2 缝）。

---

## 4. 关键时序流程

### 4.1 异步烘焙主流程（核心异步流程，编排侧）

```
[Game] BuildStart(desc)
  → NV-1 校验（0002/0003 失败 → Result，Job 不启动）
  → 几何深拷贝（O(输入字节数) 带宽；宿主 = copyBuffer，Tag=Navigation）
  → BuildRecord{Queued}；飞行数达上限 → 自持 Queued 队列（按提交序等待放行）
  → 槽位空出 → JobSystem 提交（THR-R06）→ Building 态翻转
[Job Worker] 逐 tile：调 NV-4（体素化→区域划分→轮廓提取）→ 调 NV-5（tile 多边形网格）；
  tile 集齐 → merge Job（调 NV-5 合并邻接）→ 自检调度（NV-5 连通性采样）
  → Building→Ready 原子发布（失败 → Failed + FailureInfo，缓冲释放）
  ——各阶段 Zone 打点调用点在本叶包裹（体素化/合并分段，PROF_GUARDED 守卫形态）
[Game 同步点] 上层轮询 PollBuildState（①A 主通道）→ BuildPublish：
  调 NV-2 注册缝（baked 落 Record + 代际落地 + Ready 发布）→ 返回 NavMeshHandle；
  BuildRecord 终结、缓冲释放
取消路径：[Game] BuildCancel → Queued = 纯出队（零 Job 开销）；Building = cancelFlag
  撤销信号 → Job tile 边界检查点响应 → Cancelled + 缓冲释放
```

### 4.2 初始化 / 每帧 / 关停

- **初始化（被 NV-7 编排）**：BuildRecord 槽表预分配 + 自持 Queued 队列初始化（并入 Init <50ms 预算）；零外部资源加载；
- **每帧更新**：无帧钩子——上层同步点轮询 PollBuildState 驱动（①A 轮询主通道，与帧节拍对齐、零事件风暴）；
- **销毁（被 NV-7 编排，THR-R09 导航段）**：NV-7 调 DrainQueue（停产帧首步排空，纯出队零 Job 开销）→ CancelInflightAll（有界超时，超时项标记 Cancelled 不阻塞关停）→ 缓冲全释放。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 几何输入非法（空块/索引越界/退化面超阈） | BuildStart 入口校验 → Result{0x0011_0002}，Job 不启动 | 上层修正注入数据重试；不崩溃 |
| 代理参数越出可行域 | Result{0x0011_0003}（判定依据 = NV-1 校验原语） | 同上 |
| 烘焙执行失败（体素化/合并阶段内部失败，含 OOM 注入） | Failed + FailureInfo（BuildRecord.failure 承载）；copyBuffer/tileBuffer 整体释放 | 不崩溃；实例表无半成品残留（终态才注册） |
| Queued 态取消 | 自持队列纯出队（零 Job 取消开销）；BuildRecord{Cancelled} 即刻终结 | 零残留 |
| Building 态取消 | cancelFlag 撤销信号 → Job tile 边界检查点响应 → Cancelled | tile 粒度有界响应；零残留 |
| 关停期烘焙未完成 | NV-7 编排：DrainQueue（纯出队）→ CancelInflightAll（有界超时 → Cancelled，超时项不阻塞关停） | 关停不阻塞（THR-R08/R09）；无残留缓冲 |
| 对终态句柄 Cancel | 幂等返回 0x0011_0005 AlreadyFinished（不告警） | 幂等回执语义 |
| Job 提交失败（JobSystem 拒绝） | BuildRecord{Failed} + FailureInfo；缓冲释放 | 上层重试；不崩溃 |
| 稳态堆分配 >0（编排热路径） | 分配探针定位（Tag=Navigation，NV-ARB-2=C 内化） | MEM-R05 豁免须仲裁（ARB-D02）；默认实现热路径零分配 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| 几何输入深拷贝（含 NV-1 校验） | O(输入字节数) 带宽；≤0.5ms @50MB 注入 | BeginBuild [Game] 提交点预算（顶层详设 §6） |
| PollBuildState | O(1)，≤0.05µs，零分配 | [Any] 轮询主通道高频读（①A） |
| 烘焙全程 | ≤2s @100 万三角形（tile 并行，maxConcurrentBuildJobs=1 默认；限流面 = 自持 Queued 队列） | 离线/加载期执行，不计入帧预算；上限为告警级非红线 |
| 入队/放行 | O(1) | 按提交序 FIFO 语义 |
| 编排面稳态堆分配 | 热路径 0（BuildRecord/缓冲为一次性分配，Tag=Navigation） | MEM-R05 |
| Zone 打点开销 | ≤100ns/Zone（对齐 06 §3 与 Profiler §6）；PROF_GUARDED 守卫覆盖全部调用点 | Navigation→Profiler 显式观测边 |

- **热点函数**：深拷贝（memcpy 主导）、PollBuildState（轮询高频）、队列出队/放行；
- **复杂度**：编排面全部 O(1)/O(n)（n=输入规模），零嵌套同步原语（tile 间无共享可变状态）；
- **压测指标**：100 万三角烘焙 ≤2s 且中途取消零残留（回归基准）；多请求并发 BuildStart 下排队序与放行序一致性 + 飞行数不超限断言；GetBuildState 轮询与原子发布点可见性（THR-R03 契约）；烘焙/查询/注销三方并发 TSAN 干净。

---

## 7. 序列化/持久化规则

- **本叶无自有持久化产物**（编排面零 IO、零序列化；零文件 IO 勘误口径）；
- 关联登记：烘焙产物 blob 化与落盘分属 NV-2（编解码伴随面）与上层工具链（Asset 面）——产物组装形态由 NV-5 定义、字节编解码归 NV-2，本叶只搬运缓冲所有权（tileBuffer → NV-2 注册缝）；
- .knav 子格式编号登记归 NV-ARB-8（撞号收口：0x0002_0005 登记序 Audio 在先，navigation 编号顺延勘误，changelog 收口规则落账——本叶不涉编号面）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | BuildStart→轮询→BuildPublish 全链（盒形场地）；拷贝完成后源数据即刻释放的借视图解耦断言；tile Job/merge Job 编排序（tile 集齐才 merge）；Ready 发布后 BuildRecord 终结 + 缓冲零残留 |
| 边界 | maxConcurrentBuildJobs==1 时第二请求停留 Queued 态、槽位空出按提交序放行；Queued 态 BuildCancel 纯出队（零 Job 取消开销断言——无 JobSystem 取消调用）；maxPathPoints 钳位传导；终态句柄 BuildCancel 幂等（0005）；单 tile 烘焙（merge 退化直通） |
| 异常 | 索引越界/空几何注入 → 0002（Job 不启动断言）；代理参数越界 → 0003；烘焙 OOM 注入 → 0001 + copyBuffer/tileBuffer 回收零泄漏；Building 态取消 → tile 边界检查点响应 → Cancelled 零残留；Job 提交拒绝 → Failed + FailureInfo 可查 |
| 并发 | 多请求并发 BuildStart 下模块自持排队序与放行序一致性（maxConcurrentBuildJobs 约束下飞行数不超限断言）；PollBuildState [Any] 轮询与 BuildRecord.state 原子发布点可见性（THR-R03）；BuildCancel 与 tile Job 检查点竞态；tileBuffer 各 tile 独立写 TSAN 干净（无共享可变状态验证）；CancelInflightAll 与 Job 正常完成竞态 |
| 性能 | 深拷贝 ≤0.5ms @50MB 回归；100 万三角 ≤2s 且中途取消零残留；烘焙耗时与 tile 分块矩阵回归 |
| 合规 | 零 std::thread 符号（THR-R06 = JobSystem 通道）；零 ECS/渲染状态触碰符号扫描；零虚构 Core 限流器/代际管理器表述与符号（教训③）；零事件/回调原语（NV-ARB-4=①A 终态）；DEP-R11 + 无边即禁全集符号扫描；MemTag 全量归属（copyBuffer/tileBuffer/槽表 Tag=Navigation）；直接 new/delete = 0；Profiler 调用点经 PROF_GUARDED 守卫且总数审计（观测边内） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

> 以下均为本叶 internal 面（不触碰模块边界、DAG 边集、v1-frozen 签名与宪法禁边），可判定倾向；涉及冻结面/宪法触碰的候选不预设结论。

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| NV-SCH-1 | 自持 Queued 队列结构：侵入式 FIFO 链（queuedLink 位） vs 独立环形缓冲 | A=侵入链（零额外分配、BuildRecord 自承载排队态）；B=环形缓冲（缓存友好，但需索引管理） | 排队/出队/放行路径、BuildRecord 布局 | 倾向 A（与"Queued 态即承载态"语义同构） |
| NV-SCH-2 | Building 态撤销信号机制：原子 cancelFlag（tile 边界检查） vs JobSystem 撤销令牌透传 | A=原子标志（实现面最小，tile 粒度有界响应）；B=令牌透传（语义正规，但依赖 Core JobSystem 撤销面细节） | CancelBuild 路径、NV-4/NV-5 检查点 | 倾向 A（Core JobSystem 撤销契约面已够用，B 无增益） |
| NV-SCH-3 | copyBuffer 分配策略：单块整拷 vs 分块拷贝（超大注入峰值削减） | A=单块（一次性分配语义最简）；B=分块（提交点峰值降低，顶层详设 §6 风险点②预留的 internal 优化面） | BeginBuild 提交点预算 | 倾向 A 起步，B 作为超预算时的 internal 演进项（契约不变） |
| NV-SCH-4 | BuildRecord 槽表容量策略：固定上限 vs 动态扩容 | A=固定上限（预分配 + 拒绝语义清晰）；B=动态（灵活但增长路径分配） | Init 预算、并发 BuildStart 行为 | 倾向 A（超限 → 通用段 OutOfMemory/InvalidParam 具名拒绝，与常驻硬顶口径同构） |
| NV-SCH-5 | 放行时机：完成回调驱动（Job 内槽位空出即放行） vs 下次 BuildStart/Cancel 调用时惰性放行 | A=惰性放行（零 Job 回调、纯 [Game] 面，节拍对齐）；B=回调驱动（放行更及时，但引入 Job→编排回调面） | 排队延迟、①A 轮询节拍一致性 | 倾向 A（与轮询拉取主通道节拍同构，零回调面） |
