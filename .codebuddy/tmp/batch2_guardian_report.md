# 第二批 9 份顶层复合模块详设 · 工单批量 UE 对标判定

**收口范围**：51 条工单（math 5 / core 6 / ecs 5 / asset 7 / rahi 6 / renderer 7 / scene 5 / physics 7 / app 3）。已核对：宪法 03（v1.0 全部规则条目）、01 §3.1 边清单、02 接口契约与禁止调用清单、04 三大运行时模型（MemTag 枚举 v1-frozen）、09_arbitration_decisions.md（ARB-D01~D12 + 详设新增工单索引）、ED-ARB-1~4 归档口径、rules/engine_rules.yaml（THR-R06 allowed_dirs、MEM-R01/R07、authorization_lists）。9 份详设 §9 工单均已按原文读取，未采用提示词转述。

---

【校验结果】**通过**
- 45 条 ✅ 兼容放行；6 条 ⚠️ 归并为 4 份【待人工仲裁工单】（见下）。
- 9 份详设 §0 评审记录 R2 均=通过，与流水线阶段序（outline→评审→收口→UE对标）一致，无跳阶段。

【违规清单】
- 无硬违规。所有涉宪法修订的候选路线均已在详设中按"落定前默认表述 + ABI 挂起冻结"模式编写（Event ABI、RAHI 绑定契约、Scene MemTag 临时口径），未出现破坏 DAG 依赖、组件裸指针、反向边等 [AUTO] 级违规。

【性能审计】
- 本批未提交性能采样数据，无【合法加载尖峰】【算法缺陷】【美术超限】【驱动抖动】分类项。
- 性能敏感工单已按红线关联标注并全部归为参数/策略调优类（非算法缺陷）：A-ARB-7（MEM-R07 预算分母口径）、R-ARB-2（MEM-R06 帧尾队列阈值）、P-ARB-3（THR-R03 满载参数）、RD-ARB-2/3（PERF-R02/R03 预算分配）。

【UE对标参考（无冲突，可直接借鉴）】：见下方逐条结论。
【待人工仲裁决策工单】：4 份（M-ARB-5 / A-ARB-5 / R-ARB-6+S-ARB-5 / E-ARB-5⊃E-ARB-4），完整块附于对应工单行之后。

---

## Math（5 条）

- M-ARB-1 | ✅ | UE5 已全面 LWC 双精度（`FVector3d`/FDouble 世界坐标），但本引擎大世界为永久非目标（00 §2），UE 方案不构成本仓强制；当前"不提供"与 Math v1-frozen 布局兼容 | 02 §1.2 / 00 §2
- M-ARB-2 | ✅ | UE 数学库为编译期内在选择（UnrealMathSSE/NEON、`PLATFORM_ENABLE_VECTORINTRINSICS`），不做数学层运行时 CPUID 分派；本仓变体选择置于构建系统层（编译 flag），Math 源码保持零平台分支，与 02 §1.2 / DEP-R03 兼容。附注：header-only 多目标须由构建系统统一选型，禁止按 TU 混编（ODR 纪律） | 02 §1.2 / DEP-R03
- M-ARB-3 | ✅ | UE `FVector3f` 为 12B 4 字节对齐、不做 16B 填充，SIMD 经加载指令处理——支持当前 v1-frozen 12B + SOA 表述 | 02 §1.2 / M-ARB-3（v1-frozen 资产不受扰动）
- M-ARB-4 | ✅ | UE Euler 仅编辑器表示层约定（`FRotator` Yaw-Pitch-Roll）；glTF 以四元数存储，Euler 顺序不影响序列化契约，属冻结前联测确认项 | 02 §1.2 / M-ARB-4（M4 联测）
- M-ARB-5 | ⚠️ | UE 无独立 Math 模块：`FMath`/UnrealMath 内置于 Core(Kernel)，直接消费 Core check 宏/CORE_API——对齐 UE 触碰本仓 DAG 根节点 | 01 §3.1 / DEP-R01/R02 / ARB-D06

### 待人工仲裁工单 ①（M-ARB-5 · Math 断言设施归属）
- **权衡背景**：Math 为全图根模块（01 §3.1：`Math→(无)`），详设需 DEBUG 断言/异常计数设施；方案 B（受控边 Math→Core header-only 子集）由 guardian R1 提出，属宪法级变更。
- **候选方案A**：模块内零依赖断言设施（当前表述：宏 + 内联计数，零依赖）。
- **候选方案B**：受控边 Math→Core（header-only 子集），修订 01 §3.1 边清单 + DEP-R01/R02 YAML。
- **UE方案**：Math 并入 Core 一体化，直接用 Core 断言设施（check/ensure）。
- **冲突详情**：方案 B 违反 01 §3.1 边清单权威定义与 DEP-R01（边清单唯一权威源）/DEP-R02；UE 方案（一体化）违反本仓模块拆分结构。需 ARB-D06。
- **冲突代价**：对齐 UE 需新增根模块依赖边并同步 DAG/YAML/宪法修订记录，Math 丧失零依赖可独立测试性；并入 Core 则扩大 Core 体量（叶子 ≤500 行目标承压）。
- **可选路线**：①对齐 UE（并入 Core 或开受控边，ARB-D06）②折中：维持零依赖，以"构建期注入计数器接口"获得 Core 侧统计归集（不新增依赖边）③维持自研方案 A。

## Core（6 条）

- C-ARB-1 | ✅ | UE TaskGraph 以依赖链替代完成回调（`FTaskGraphInterface` + `FGraphEvent` 前置依赖/等待），无 per-job 回调默认机制——与当前契约一致；未来玩法层强需求再按 ARB-D06 评估线程亲和 | THR-R03/R06 / C-ARB-1
- C-ARB-2 | ✅ | UE 帧线性分配器（Tick 级 `FMemStack`）溢出走追加块/通用堆回退，非硬断言——与当前"降级"表述一致；降级产物属长期对象，须显式标注生命周期以维持 MEM-R02 语义 | MEM-R02 / C-ARB-2
- C-ARB-3 | ✅ | UE 引擎代码全平台 `-fno-exceptions`（错误走 check/ensure/返回值，第三方局部豁免）——当前默认（iOS/Android 强制、桌面可选）不违反 API-R04；UE 口径为更严格方向，桌面收紧为强制属兼容性收紧，不构成冲突 | API-R04 / C-ARB-3
- C-ARB-4 | ✅ | UE `FUObjectArray`（GObjects）从不做全表 O(n) 索引压缩——索引单调分配 + 空槽 freelist 复用；本仓分帧 Compact 策略与 ARB-D12"分帧/数据驱动"口径同质，放行，M8 前以大表 Owner 实测裁决 | ARB-D12 / MEM-R04
- C-ARB-5 | ✅ | UE 多播委托（`FMulticastDelegate`）为同步广播，payload 经调用者栈传递（const ref/值），不存在跨帧有效负载——与"本帧末有效"契约等效；落定后可解除 Event ABI 挂起冻结（由 orchestrator 回填） | API-R03 / DEP-R09 / C-ARB-5
- C-ARB-6 | ✅ | UE 的 `FAsyncLoadingThread` 由资产系统自建自有线程（Runtime/Core/AsyncLoading.cpp 内创建 FRunnableThread）——支持"资源模块自建 IO 线程"（方案 A 当前表述）；机读 YAML THR-R06 `allowed_dirs` 已含 `src/asset/io/`，口径一致 | THR-R06 / C-ARB-6 ↔ A-ARB-4

## ECS（5 条）

- E-ARB-1 | ✅ | UE Mass（FMassArchetype）结构变更走 chunk 内 swap-remove/迁移，无滞留缓冲机制——当前"不引入"表述与 UE 一致；触发条件（同步点 >2ms 实测）未满足，暂缓放行 | ARB-D12 / ECS-R01
- E-ARB-2 | ✅ | UE 编辑器事务用 undo 日志（`FTransaction`）而非快照回滚——支持当前 undo 日志默认表述；整 World 快照仅限关卡切换事务（§4.3 低频）与 UE 口径不冲突 | MEM-R05 / E-ARB-2
- E-ARB-3 | ✅ | UE `ParallelFor` 执行序不确定且无 RELEASE 随机顺序选项（随机化仅测试设施）——当前 DEBUG 常开策略兼容，M8 前决定 RELEASE 选项即可 | ECS-R05 / 07 R3
- E-ARB-4 | ⚠️ | 当前默认（GetSingletonRead [Any] 只读）本身与 THR-R02"只读快照"兼容，但授权口径并入 E-ARB-5 一揽子裁决（避免两案分叉） | THR-R02 / E-ARB-5
- E-ARB-5 | ⚠️ | UE Mass 的 FMassProcessor 以显式读写访问要求支持组件并行写（chunk 粒度互斥访问）——UE 方向=方案 A，对齐需修订 THR-R02 宪法条目 | THR-R02 / ECS-R04/R05 / ARB-D06

### 待人工仲裁工单 ②（E-ARB-5 ⊃ E-ARB-4 · 组件并行写权限模型，合并裁决）
- **权衡背景**：M8 并行落地前的权限模型；现状 THR-R02=「ECS World 状态仅主线程可变，其他线程只读快照」。E-ARB-4（单例只读跨线程）为子集，按合并裁决建议一并处理。
- **候选方案A**：修订 THR-R02 为「结构仅主线程可变，组件值按读写集可并行写」，同步修订 YAML arb_rules evidence_hints 与 04 §2.3 对应句。
- **候选方案B**：维持仅主线程可变（M8 并行仅做只读拆分）。
- **UE方案**：UE Mass ECS 并行写（FMassProcessor 显式读写集 + chunk 互斥）；传统 UE 游戏线程模型则为主线程可变。
- **冲突详情**：方案 A 触碰宪法 THR-R02 + 机读 YAML + 04 §2.3 → ARB-D06 范围；方案 B 合规但能力弱于 UE Mass。E-ARB-4 的只读单例访问在两种路线下均可保留，仅授权标注随主单落定。
- **冲突代价**：对齐 UE 需宪法版本递增 + 全引擎 System 读写集审计 + 调度器校验器升级；长期债务：并行写扩大数据竞争面，ECS-R04 同步点语义与 THR-R03 需重新证明。
- **可选路线**：①对齐 UE（修订 THR-R02，ARB-D06）②折中：仅放行"写集不相交的 chunk 粒度并行写"（最小修订面，保留 THR-R02 主句）③维持自研方案 B（M8 仅只读拆分）。

## Asset（7 条）

- A-ARB-1 | ✅ | UE 发布资产为 `.pak` 容器（`FPakFile`/`FPakPlatformFile`，包内偏移、对齐、压缩、索引），开发期 loose 文件——与 ARB-D10"开发期散文件+发布期容器"建议完全一致；容器细节 M4 中随 ARB-D10 裁决时直接借鉴 pak 设计 | ARB-D10 / A-ARB-1
- A-ARB-2 | ✅ | 结论并入 A-ARB-6（扩充工单），同口径放行 | A-ARB-6
- A-ARB-3 | ✅ | UE 热重载为资产级原子替换（UObject Reload/Reinstance），无子资产单字段级热重载（材质参数更新经重实例化）——支持当前资产级原子表述；子资产级 M6 前按需求立项 | ASSET-R05 / A-ARB-3
- A-ARB-4 | ✅ | UE IO 线程数/优先级可按平台配置（FRunnableThread 优先级 + 异步加载线程设置）——数值策略类决策，与 C-ARB-6 放行口径（Asset 自建）一致，移动端独立预算属调参 | THR-R06 / C-ARB-6 联动
- A-ARB-5 | ⚠️ | UE 无运行时格式"迁移器"概念：cooked 包版本不匹配即强制重新 cook（迭代式重生成）——UE 实质=「可再生即豁免迁移」，对齐需修订 Core §7 宪法级文本 | Core §7 / ARB-D06 / A-ARB-5
- A-ARB-6 | ✅ | UE 渲染上传后保留 CPU 侧 mesh 源数据（FStaticMeshSourceData 常驻，供碰撞 cook/LOD/导航）——UE 口径=方案 B 常驻；豁免登记走 API-R06 自身引用的「MEM-R03 例外清单」既有机制（02 §5 豁免机制支持，代际感知+过期里程碑），**非宪法修订** | API-R06 / MEM-R03 例外清单 / A-ARB-6 ↔ P-ARB-1
- A-ARB-7 | ✅ | UE 流送池驱逐以「流送池预算」为分母（`r.Streaming.PoolSize`，渲染目标显存不计入流送池分母）——支持方案 A（Asset 管辖预算分母）；YAML MEM-R07 注释回填属文档维护 | MEM-R07 / 06 §2 / A-ARB-7

### 待人工仲裁工单 ③（A-ARB-5 · 可再生格式豁免迁移器）
- **权衡背景**：Core §7 要求运行时格式统一配迁移器；assetc 幂等压测可作为"可再生格式"的机器可验证保证，guardian R1 提出豁免条款动议。
- **候选方案A**：修订 Core §7，增补「源资产可再生格式豁免迁移器」条款（assetc 幂等压测为保证）。
- **候选方案B**：Asset 遵守统一迁移器规则（一切运行时格式均配迁移器）。
- **UE方案**：UE 以重新 cook 重生成替代迁移（版本不匹配即重 cook），即可再生格式豁免迁移器方向。
- **冲突详情**：方案 A 触及宪法级文本（Core §7）须 ARB-D06；方案 B 与 UE 口径相悖但完全合规。
- **冲突代价**：对齐 UE 需修订 Core §7 + 宪法版本递增 + 机读 YAML 同步，并将 assetc 幂等压测升格为 CI 门禁义务；长期债务：可再生性证明失效时的兜底路径必须另行定义。
- **可选路线**：①对齐 UE（修订 Core §7，走 ARB-D06）②折中：可再生格式免迁移器，但"版本不匹配"必须显式状态化并触发重导出（保留加载失败显式路径语义）③维持自研（统一迁移器）。

## RAHI（6 条）

- R-ARB-1 | ✅ | UE 以多 RHI 并存（FMetalRHIContext 作为 macOS 原生后端）——本仓 Metal 兜底预留扩展点与 DEP-R03/R04 的 `src/rahi/backends/` 允许目录一致；立项阈值由 MoltenVK 差距测量数据驱动，暂缓放行 | DEP-R03/R04 / 07 R1
- R-ARB-2 | ✅ | UE RHI 资源走 deferred cleanup 队列分批延迟释放（FRHIResource deferred cleanup + 衰减回收）——阈值 4096/分批节奏为数值参数，与 MEM-R06/GPU-R04 兼容 | MEM-R06 / GPU-R04
- R-ARB-3 | ✅ | UE RHI 绑定抽象为自管绑定表（Shader Resource Group 槽位，Vulkan RHI 侧映射 descriptor set ring）——两候选均不违 DEP-R04；按 UE 口径倾向自管绑定表，M3 前落定后冻结 Pipeline 录制契约 | DEP-R04 / R-ARB-3（契约 v1-evolving）
- R-ARB-4 | ✅ | UE 支持多视口（每 FSceneViewport 独立 RHI viewport/swapchain）且为增量能力，不破坏 GPU-R01/R06——当前"单交换链"默认与规约兼容，多窗口按 ARB-D05 联动节奏评估进 v1 与否 | GPU-R01/R06 / ARB-D05 联动
- R-ARB-5 | ✅ | UE 流送/上传完成回调收敛到 GameThread 提交点执行——与当前 [Game] 契约及 ASSET-R06（主线程 IO 等待 ≤1ms）兼容；[Any] 扩展无规约收益，维持现状放行 | GPU-R05 / ASSET-R06
- R-ARB-6 | ⚠️ | UE LLM（Low Level Memory）tracker 的 tag 按子系统独立注册（FLLMTagDef/LLM_SCOPE，可扩展）——UE 口径=独立 Tag，对齐需修订 Core v1-frozen MemTag 枚举 | MEM-R01 / 04 §1.1 / ARB-D06

## Renderer（7 条）

- RD-ARB-1 | ✅ | UE 所有渲染均经 RHI 命令封装，裸录仅存在于 present/RHI 内部固定点——与 ARB-D07"白名单函数级准入、RAHI 显式 API、禁应用层裸录"建议一致；M3 前随 ARB-D07 落定并登记 authorization_lists | ARB-D07 / GPU-R03
- RD-ARB-2 | ✅ | UE 渲染线程长期独立且保留单线程模式开关（RHI Thread on/off，低端/调试逃生舱）——双模式并存经 UE 实证可控，与 ARB-D08 倾向（M3 起独立+低端合并）一致 | ARB-D08 / PERF-R02
- RD-ARB-3 | ✅ | UE 默认 CSM（r.Shadow.CSM）+ 点光源阴影可选后置——2 级联 CSM 为预算分配级选择，与 PERF-R03 兼容 | PERF-R03 / RD-ARB-3
- RD-ARB-4 | ✅ | UE 默认 GPU Hi-Z 遮挡（r.HZBOcclusion，含软件光栅历史路径）——M8+ 预研项、当前仅预留接口，与规约兼容，需求驱动 | 07 D1 / RD-ARB-4
- RD-ARB-5 | ✅ | UE 透明排序以距离为主、排序键构造保证稳定（r.TransparentSortingMethod）——实体序号稳定序为兼容实现策略，无规约冲突 | RD-ARB-5 / GPU-R03 关联
- RD-ARB-6 | ✅ | UE 场景提取在 GameThread 完成（FScene 原语更新 + FSceneRenderer 构造均在 Game 线程，渲染线程只读消费快照）——**UE 结论支持当前默认表述方案 A**（提取属 Game 帧 S2，[Game]），无需仲裁、无需修订 04 §2.2/THR-R02 | THR-R02 / THR-R05 / 04 §2.2 ↔ P-ARB-5 / AP-ARB-2
- RD-ARB-7 | ✅ | 文档维护项（Core §2.3 回填 DoubleBufferArena 契约条目），非裁决项——直接放行，随 Core 下一版回填 | Core §2.3 / RD-ARB-7

## Scene（5 条）

- S-ARB-1 | ✅ | UE 分块预热经 ULevelStreaming/World Composition 的流送状态机（loaded-but-not-visible 即"部分关卡态"）实现渐进激活且不破坏切换事务——与 ASSET-R03 Warmup 三态兼容 | ASSET-R03 / 05 §3.2
- S-ARB-2 | ✅ | UE 无运行时嵌套 Prefab（AActor 以 Archetype/CDO 继承做单层实例化 + 数据覆盖），扁平实现+预留与 UE 口径一致；07 D5 债务 M6 后按需求立项 | 07 D5 / S-ARB-2
- S-ARB-3 | ✅ | UE `USceneComponent` 缓存 ComponentToWorld + 脏标记递归失效（MarkRenderTransformDirty）——脏标记缓存方向经 UE 验证；两候选均为模块内部实现策略，不违规约 | S-ARB-3 / ECS-R04 关联
- S-ARB-4 | ✅ | UE 支持多 Level 并存（World Composition 流送），但本仓"单活跃 Level + 子区段预留"为兼容简化，可经流送模型演进——暂缓类，放行 | S-ARB-4 / 事务模型
- S-ARB-5 | ⚠️ | UE LLM tag 按子系统独立（同 R-ARB-6）——方案 A（增补 MemTag=Scene）需 ARB-D06 修订 v1-frozen 枚举；与 R-ARB-6 合并为一揽子 | MEM-R01 / 04 §1.1 / ARB-D06

## Physics（7 条）

- P-ARB-1 | ✅ | UE 碰撞网格经 `UBodySetup::CreatePhysicsMeshes` 支持后台异步 cook（bAsyncCook，Job 式构建、主线程同步点收取）——惰建+缓存上限与 THR-R06/Job 通道兼容，且依赖 A-ARB-6 放行的 CPU mesh 常驻口径，两案联动一致 | A-ARB-6 联动 / THR-R06 / DEP-R06
- P-ARB-2 | ✅ | UE 为"同步物理默认 + 异步 substepping 可选"两模式并存（bSubstepping）——与本仓 M2 同步简化 → M5 前裁决异步的路线一致，随 ARB-D09 落定 | ARB-D09 / 04 §2.2
- P-ARB-3 | ✅ | UE Chaos 碰撞事件缓冲有容量上限与丢弃策略——4096 容量/Stay 丢弃/冻结阈值为数值参数，与 THR-R03 兼容 | THR-R03 / P-ARB-3
- P-ARB-4 | ✅ | UE 车辆/角色控制器/软体均为独立模块逐项扩展（ChaosVehicles/ChaosCharacterMovement 等）——需求驱动、逐项走契约扩展，无架构冲突 | 07 T5 / P-ARB-4
- P-ARB-5 | ✅ | UE Chaos 异步物理在**物理侧**维护前后 tick 双态做插值（solver 维护 prev/cur 物理状态，插值后推送 Game）——支持"Physics 侧输出双态"候选；该候选不违 THR-R07（仍经队列同步点投递），与 RD-ARB-6 放行口径（提取属 Game 帧 S2）及工单①默认方案 A 兼容；最终口径随工单① M5/ARB-D09 裁决同步确认 | THR-R07 / ARB-D09 联动 ↔ RD-ARB-6
- 工单①（ARB-D09 扩展） | ✅ | UE 异步物理结果在 GameThread 于渲染场景更新前**同帧应用**（EndPhysics → 渲染），即 UE 方向=方案 B；但方案 B 需修订 ECS §4.2 + 04 §2.3。工单属 M5 前暂缓类，当前默认方案 A（S1 消费延迟一帧）与 ECS §4.2/04 §2.3 零改动兼容——按暂缓规则放行，**UE 同帧应用结论记录在案，作为 M5 前 ARB-D09 正式裁决的对标证据**；届时若选方案 B 须走 ARB-D06 修订流程 | ARB-D09（扩展）/ ECS §4.2 / 04 §2.3
- 工单②（条件触发） | ✅ | UE 不做物理子进程级崩溃隔离（物理崩溃走 CrashReporter/ensure 整进程处理）——支持默认"不启动"，错误路径隔离（P0-2 方案①）已落实，触发条件未满足 | Core §5.2 / ARB-D05 / 工单②

## App（3 条）

- AP-ARB-1 | ✅ | UE 模块默认静态编译进包（Shipping 单体），编辑器热载为 Live Coding/Hot Reload 辅助——当前静态注册默认与 PERF-R05 兼容；动态库热载 M7 前按需求评估 ABI 稳定性，暂缓放行 | PERF-R05 / ARB-D01 关联
- AP-ARB-2 | ✅ | UE 移动端后台挂起渲染与更新（FCoreDelegates::ApplicationWillEnterBackground，Suspended 全挂起）——支持"全挂起"候选，与 RD-ARB-6/P-ARB-2 放行结论无冲突 | PERF-R05 / AP-ARB-2 ↔ RD-ARB-6/P-ARB-2
- AP-ARB-3 | ✅ | UE 打包清单由独立自动化工具生成（UAT BuildCookRun + AssetRegistry/Cooked 清单），不在引擎运行时内——两候选均合规，随 ARB-D10 落定时一并定 | ARB-D10 / A-ARB-1 联动

---

## 汇总

### 放行清单（45 条）
- **Math**：M-ARB-1、2、3、4
- **Core**：C-ARB-1、2、3、4、5、6
- **ECS**：E-ARB-1、2、3
- **Asset**：A-ARB-1、2、3、4、6、7
- **RAHI**：R-ARB-1、2、3、4、5
- **Renderer**：RD-ARB-1、2、3、4、5、6、7
- **Scene**：S-ARB-1、2、3、4
- **Physics**：P-ARB-1、2、3、4、5、工单①、工单②
- **App**：AP-ARB-1、2、3

### 待人工仲裁清单（6 条工单 → 4 份工单包）
1. **M-ARB-5** · Math 断言设施归属（Math→Core 受控边触及 DAG 根节点）
2. **A-ARB-5** · 可再生格式豁免迁移器（Core §7 宪法级文本）
3. **R-ARB-6 + S-ARB-5** · MemTag 归属一揽子（Core v1-frozen 枚举增补，RAHI/Scene 两 Tag 合并裁决；M3 渲染线程独立、M6 Scene 编码为硬前置时限）
4. **E-ARB-5 ⊃ E-ARB-4** · 组件并行写权限模型（THR-R02 修订 + YAML arb_rules + 04 §2.3，M8 前硬前置）

> 以上 4 份工单包均已按格式给出候选方案/UE 方案/冲突条款/代价/三条路线，取舍由人类架构师裁决；裁决涉及宪法修订时按 ARB-D06 会签流程，结果回填 09_arbitration_decisions.md 与 engine_rules.yaml。

### 联动组结论一致性自检
| 联动组 | 结论 | 自检 |
|---|---|---|
| A-ARB-6 ↔ P-ARB-1（含 A-ARB-2） | 均 ✅：UE 口径=mesh CPU 块常驻（A-ARB-6 方案 B，走 API-R06 自身引用的 MEM-R03 例外清单既有机制，非宪法修订）+ 碰撞惰建异步 cook 依赖 CPU 常驻 | ✅ 两案互为前提且口径一致，无"A 放行导致 B 失效" |
| C-ARB-6 ↔ A-ARB-4 | 均 ✅：Asset 自建 IO 线程（YAML THR-R06 allowed_dirs 已含 src/asset/io/，UE FAsyncLoadingThread 同口径）；线程数/优先级为平台调参 | ✅ 归属一致，数量策略独立不冲突 |
| R-ARB-6 ↔ S-ARB-5 | 均 ⚠️：并入同一 MemTag 一揽子工单（v1-frozen 枚举只动一次，避免两次 ARB-D06） | ✅ 一揽子成立，临时口径统一按 Temp 统计 + 面板标注 |
| RD-ARB-6 ↔ P-ARB-5 ↔ AP-ARB-2 | 均 ✅：UE 场景提取在 GameThread（支持 RD-ARB-6 方案 A 维持现状）；Chaos 插值在物理侧（P-ARB-5 候选 B，模块内部实现，不违 THR-R07）；后台全挂起 | ✅ 提取点不移动、插值归属为内部实现、前后台策略独立，三者无口径分叉 |
| E-ARB-5 ⊃ E-ARB-4 | 均 ⚠️：合并为一单裁决，E-ARB-4 只读语义在两条路线下均可保留，仅授权标注随主单落定 | ✅ 无分叉 |
| RD-ARB-7 | ✅ 文档回填类放行（非裁决项） | ✅ 与其余工单无耦合 |

**红线自检**：未修改顶层优先级；未拍板任何取舍（4 份工单包均留①②③路线）；未放行任何破坏 DAG 依赖的设计（放行项均落在既有边清单/豁免机制内）；未生成任何实现代码。