# 09 · 需要人工仲裁的决策点清单

> 上位文档：[03 宪法](03_constitution.md)　机读同步：`rules/engine_rules.yaml → arbitration_points`
> 状态：`open`（待决）/ `decided`（已决，附决策与依据）。决策记录在此追加，宪法随之更新版本号。

---

## 已决（随首版架构一并裁定，供追溯）

### ARB-D03 · Asset 是否直连 RAHI 做上传
**决策**：直连（`Asset → RAHI` 边），不经过 Renderer 中转。
**依据**：加载时序与渲染时序解耦（价值优先级①）；Renderer 不参与加载路径避免循环依赖风险。代价（队列竞争）由 07 T2 监控。

### ARB-D04 · Scene 是否依赖 Renderer
**决策**：不依赖。渲染数据由 Renderer 通过 ECS 查询拉取；渲染相关组件（MeshRenderer 等）由 Renderer 模块注册，Scene 只做通用序列化。
**依据**：Scene 可独立测试与替换；渲染专有字段不污染场景模型。

## 已决（2026-11-29 批量裁定：采纳各工单登记在案的推荐倾向，宪法无需修订）

### ARB-D01 · 新增第三方依赖的准入流程
**决策**：按登记的四条准入标准执行——无自研替代计划 + 许可证兼容 + 单模块内可用 + 不引入第二图形/物理后端。任何白名单外依赖（如 miniz、fmt、Audio 库）逐条过检后在此登记。
**依据**：持续项，标准即推荐结论；与 AU-ARB-7（压缩解码走 DEP-R08/ARB-D01）、NV-ARB-3（v1 自研零新依赖）既有口径一致。

### ARB-D02 · 性能红线豁免的审批标准
**决策**：审批人 = 架构负责人单签（与本文档"裁决流程约定"一致，豁免不涉宪法修订故无需会签）；豁免期限强制绑定里程碑；YAML `exemptions` 必填 `expires_at_milestone`，过期未复审自动失效回红线。
**依据**：推荐要素（期限绑定里程碑 + expires_at_milestone 必填）登记在案；单签取自现行裁决流程约定。

### ARB-D05 · 编辑器进程模型
**决策**：**选项 A——同进程 Play-In-Editor**（快照恢复）；D6 债务挂账，编辑器崩溃频率成为痛点再评估 B。面板级软隔离为加分项不冲突（ED-ARB-1 已按同进程口径放行）。
**依据**：UE PIE "Run Under One Process" + CrashReporter 兜底同构；ED-ARB-1 既有放行口径。

### ARB-D07 · 裸 Pass（绕过 FrameGraph）的准入条件
**决策**：**白名单函数级准入**——每个裸 Pass 必须在 RAHI 层有对应显式 API 与注释，禁止应用层直接裸录。授权名单落 `rules/engine_rules.yaml → authorization_lists`（RAHI.CmdPipelineBarrierExplicit 注记同步解除挂起）。
**依据**：RD-ARB-1 对标放行同口径（M3 登记）。

### ARB-D08 · 渲染线程独立 vs 主线程合并
**决策**：**M3 起独立渲染线程**（提取/录制/提交流水线化，兑现 PERF-R02 双 8ms 预算）；移动低端机允许合并模式运行；**两模式长期并存**（测试矩阵成本接受）。
**依据**：RD-ARB-2 对标放行"双模式并存"同口径。

### ARB-D09 · 物理步进频率与 ECS 结构变更时序
**决策**：固定 60Hz + 渲染插值；高频物理（快速子弹等）走**子步进（substep）可选通道**（P-ARB-2 口径：同步默认 + 异步 substepping 可选），CCD 专用通道待实际需求触发再评估；物理体创建/销毁同步点**每帧一次**（S1 消费，Physics 工单①方案 A 口径：写回命令 S1 消费延迟一帧；若需同帧插值再走 ARB-D06 修订 ECS §4.2）。
**依据**：P-ARB-2 / Physics 工单① / P-ARB-5（prev/cur 双态）既有放行口径。

### ARB-D10 · 资产打包格式
**决策**：**开发期散文件 + 目录清单、发布期打包容器 + 包内偏移**，两种形态由打包步骤转换，运行时同一读取接口；容器对齐/压缩细节为实现期参数，随打包工具落地（借鉴 pak，不阻塞本裁决）。
**依据**：A-ARB-1 对标放行同口径。

### ARB-D12 · 组件 chunk 大小与迁移策略调优
**决策**：16KB 初始值以 **M2 基准场景实测数据驱动校准**（M8 前完成）；高频增删组件的 archetype **不引入"滞留缓冲"**（E-ARB-1 口径：与 UE 一致，触发条件未满足暂缓，实测出现迁移抖动再重开）。
**依据**：E-ARB-1 放行 + C-ARB-4（分帧 Compact 同质项）口径。

### ARB-D11 · 着色器编写语言与预处理管线（2026-11-29 单独裁定）
**决策**：**方案 A——手写 GLSL + glslang/glslc 离线编译 → SPIR-V + 自研预处理宏最小集**（即采纳原登记倾向，经澄清"运行时依赖链与前端语言解耦"后人工确认）：
- 编写语言 = GLSL；assetc 离线经 glslc 编译为 SPIR-V（glslang 工具链按 ARB-D01 四标准登记，构建工具链依赖、非运行时依赖）；
- 预处理宏最小集范围：变体 permutation + 平台宏，禁图灵完备滥用；PBR 变体管理以此承载；
- **SPIR-V 唯一运行时格式契约不变**（RAHI 只消费不编译）；字节码缓存 schemaId 0x0004；热重载走 A-ARB-3 资产级原子替换口径；
- glslang/DXC 版本锁定 + SPIR-V 合法性回归用例进 assetc；Metal 兜底立项时再做 SPIR-V→MoltenVK→MSL 转译链兼容性验证（R-ARB-1 数据驱动，不前置）；
- 债务 D3（预处理宏演进）按原计划挂账。
**依据**：工具链零外部运行时依赖、编译最快、热重载体验好、与 Vulkan 优先架构最贴合；备选 B（HLSL+DXC，UE 同构）/C（Slang）/D（延迟前端选型）留档——若未来 UE 着色器资产复用成为显著需求，可经 ARB-D06 重开前端增补（SPIR-V 契约允许双前端并存，但 v1 只维护 GLSL 一条）。

### ARB-D06 · 宪法规则/公共 API 破坏性变更的修订流程（2026-11-29 单独裁定）
**决策**：**方案 A——确认现状为正式流程（裁决即修订）**：
- 架构负责人单签裁决 = ARB-D06 授权，guardian 重评审充当事后制衡（会签前置取消）；
- 同源工单可合并登记为一条修订（v1.3"不拆分"/v1.4 ⑧+⑨合并/v1.5 九工单同批先例为既成惯例）；
- 修订三件套强制：宪法版本号递增 + §10 修订记录（原句保留）+ `engine_rules.yaml` 同步；
- 本文档"裁决流程约定"第 2 条随之修订（原"涉及宪法修订时需评审组会签"废止，见下）。
**依据**：v1.1~v1.5 五次实践验证可行、零新成本；guardian 重评审实际承担了制衡职能；"会签前置"从未实际执行。备选方案 B（双签会签前置）/C（分级修订通道）/D（冻结窗模型）留档：若未来出现单签失误案例或修订频次失控，可升级为 C。

## 待决清单

（无——全部 ARB-D 决策点已裁决。最近遗留：ARB-D11 于 2026-11-29 落定，见"已决（2026-11-29 批量裁定）"节。）

## 模块详设阶段新增工单汇总（2026-11-27，详设评审产出，全部 open）

> 来源：10 份模块详设（docs/*_module_detailed_design.md）经 engine-architecture-guardian 逐模块评审登记。各模块详设 §9 为权威原文，此处汇总索引。

| 工单 | 模块 | 议题 | 关联 |
|---|---|---|---|
| C-ARB-1 | Core | Job"无完成回调"契约确认 | 宪法修订须 ARB-D06 |
| C-ARB-2 | Core | FrameArena 溢出降级 vs 硬断言 | MEM-R02 |
| C-ARB-3 | Core | -fno-exceptions 全平台强制范围 | API-R04 |
| C-ARB-4 | Core | HandleTable Compact 分帧策略 | ARB-D12 |
| C-ARB-5 | Core | 事件 Payload 生命周期（零拷贝 vs 值拷贝；落定前 Event ABI 挂起冻结） | API-R01 |
| C-ARB-6 | Core | IO 线程创建权归属（资源模块自建 vs Core 统一租借） | THR-R06 |
| M-ARB-1~5 | Math | f64 几何 / SIMD 分派 / Vec3 布局 / Euler 顺序 / 断言设施归属 | Math 详设 §9 |
| E-ARB-1~5 | ECS | 滞留缓冲 / flush 回滚选型 / 并行调度时机 / 单例跨线程读 / **组件并行写权限模型（修订 THR-R02，ARB-D06）** | ECS 详设 §9 |
| R-ARB-1~6 | RAHI | Metal 兜底 / 帧尾队列阈值 / 绑定模型 / 多窗口 / Upload 回调上下文 / **RAHI MemTag 归属** | RAHI 详设 §9 |
| A-ARB-1~7 | Asset | 打包格式 / mesh CPU 保留+span 豁免 / 热重载粒度 / IO 线程策略 / **可再生格式豁免迁移器（修订 Core §7）** / 驱逐阈值分母口径 | ASSET 规则 |
| RD-ARB-1~7 | Renderer | 裸 Pass 准入 / 渲染线程切换点 / 阴影深度 / 遮挡剔除 / 排序稳定序 / **提取线程归属（修订 04 §2.2）** / Core DoubleBufferArena 契约回填 | GPU-R03/04 |
| S-ARB-1~5 | Scene | Warmup 分块 / Prefab 嵌套 / Transform 缓存 / 多 Level 并存 / **Scene MemTag 归属（F-2，M6 硬前置）** | 05 §3 / MEM-R01 |
| P-ARB-1~5 | Physics | MeshCollider 构建时机 / 同步 vs 异步步进 / 事件满载参数 / Jolt 高级特性 / 插值归属 | ARB-D09 联动 |
| ED-ARB-1~4 | Editor | 崩溃隔离 / 拾取归属 / 编辑器帧率 / **ImGui 窗口句柄授权（A/B/C 三案，修订 DEP-R07 配套）** | ARB-D05/07 |
| AP-ARB-1~3 | App | 插件形态 / 前后台资源策略 / 打包清单归属 | PERF-R05/ARB-D10 |
| ARB-D09（扩展） | Physics/ECS | 物理写回命令消费同步点（方案 A=S1 消费延迟一帧 vs B=同帧插值需修订 ECS §4.2） | 详见 Physics 详设 §9 工单① |
| 工单②（条件触发） | Physics/Core | Physics 线程进程级崩溃隔离（默认不启动，按错误路径隔离执行） | Core §5.2 |

**冻结挂起项**（工单落定前相应 ABI 档位维持 v1-evolving）：Core Event（C-ARB-5/6）· Editor EditorInit（ED-ARB-4）· RAHI 绑定类签名（R-ARB-3）。

## 第三批叶子工单裁决（2026-11-29）

| 工单 | 状态 | 决策与依据 |
|---|---|---|
| NV-QRY-1 ∪ LC5-R-1 | decided | 方案 A，FindPath/GetText 维持 [Game]，沿用 FrameArena 单线程归属。 |
| ST-D-R2 | decided | 方案 A，Asset 按清单选择普通或分块加载，Streaming 统一调用 LoadErased。 |
| LC2-R-4 / LC3-R-2 | decided | 方案 B / A，Failed 为本次登记终态，失败后退出轮询。释放后重新登记，旧句柄失效，以保留每次登记的失败信息不可变契约。 |

决议原文与历史候选见 [第三批叶子评审归档](arbitration_records/MODULE3-LEAF-REVIEW.md) §9。

## Profiler 裁剪与关停裁决（2026-11-29）

| 工单 | 状态 | 决策与依据 |
|---|---|---|
| PF-ARB-3 / PFA-T3 | decided | **1A**。裁剪态打点宏只调用 Core Zone 原语，非宏 API 由守卫消除，保留裁剪构建的 Core 观测能力。链接产物校验零 Profiler 实现符号。 |
| APP3-T5（关停兜底） | decided | **2B**。保留模块内有界等待，Core 平台层独立 watchdog 覆盖同步关停调用卡死。到期执行 `ProcessTerminate(3)`。 |
| P2-4（GPU 关停） | decided | **3A**。正常设备仅在 GPU 工作已确认完成后销毁，纯账本残留记账告警。GPU 完成未知时终止进程。已确认 DeviceLost 使用既有短路路径。 |
| PF-F（关停导出） | decided | **4A**。组装执行已结束、已接收的 IO 票据均达终态后，才允许 Profiler 关停继续。两段共享关停预算，超时未确认时终止进程。 |

来源为用户确认采用 1A / 2B / 3A / 4A。宪法规则细化按 ARB-D06 登记为 v1.7。配套验收见 App、Renderer 和 Profiler 叶子详设。

## 裁决流程约定（v2，2026-11-29 随 ARB-D06 方案 A 修订）

1. 提案人提交：问题、选项、涉及规则条目、对价值优先级的影响分析；
2. 裁决人：**架构负责人单签**（v2 修订：原"涉及宪法修订时需评审组会签"废止——宪法修订由架构负责人单签授权 ARB-D06，guardian 重评审充当事后制衡；同源工单可合并登记为一条修订）；
3. 裁决结果更新本文档（decided + 决策 + 依据 + 日期）与 `engine_rules.yaml`；
4. 若裁决改变了宪法规则，宪法版本号递增并在修订记录登记（原句保留）。
