# AU-ARB 放行工单归档（AU-ARB-3 / 6 / 7 / 8 / 9 / 10）

> 归档性质：**登记放行归档**（非人工仲裁，无冲突项；均为方案对比登记口径，触发条件出现时按升级路径流转）。audio 顶层详设（docs/audio_module_detailed_design.md，v1.1）经 engine-architecture-guardian R1 评审【通过】+ R2 修订复核【通过】（R2 核销 P2×5 + 建议项×3）后，§9 工单中的登记口径条目在本文件逐条登记放行结论。
>
> **流程降级记档**：ue-arch-reference 代理当前不在可用代理清单，UE 对标环节由 guardian UE 参照判定承担（降级原因：对标代理不可用，2026-11-28）。UE 对标预判：AU-ARB-1 专用混音线程与 UE FAudioThread 同构兼容、AU-ARB-6/7/9 兼容。对标冲突兜底路径维持 waiting-arbitration 口径不变。
>
> 本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档。待人工仲裁条目（AU-ARB-1/4）另见同目录 AU-ARB-1.md / AU-ARB-4.md；批处理条目（AU-ARB-2/5）另见同目录 AU-ARB-batch.md。

## 一、工单来源与评审记录

| 项 | 内容 |
|---|---|
| 工单来源 | docs/audio_module_detailed_design.md §9（AU-ARB-1~10 随评审提取） |
| 评审记录 | R1 评审【通过】（engine-architecture-guardian）；R2 修订复核【通过】（核销 P2×5 + 建议项×3，其中 P2-5 为 AU-ARB-1/4 补编码时点约束） |
| 对标执行 | engine-architecture-guardian UE 参照判定（ue-arch-reference 代理不可用，降级承担） |
| 归档日期 | 2026-11-28 |

## 二、放行工单逐条登记（6 条，方案对比登记口径）

### AU-ARB-3 · AudioClip 音频资源形态登记

| 项 | 内容 |
|---|---|
| 决策点 | AudioClip 音频资源形态登记（Asset §2.2 资源形态登记表 / Asset §7 子格式登记表，均 v1-evolving；登记工单不自行落账） |
| 判定 | ③ 批处理（Asset 登记面只增档承接，无对标冲突） |
| 放行依据 | Asset §2.2/§7 均为 v1-evolving 只增档，允许增行；登记范围 = .kaudio 子格式 0x0002_0005（Asset §7 增行）+ 资源形态 AudioClip→PCM 数据块（Asset §2.2 增行，登记名以 Asset 侧落定为准）；**登记时点约束：先于 Audio 叶子编码**（Load\<AudioClip\> 编译依赖登记名）；AN-ARB-2 同构先例（Skeleton 独立资产登记） |

### AU-ARB-6 · 空间化与 DSP 深度边界

| 项 | 内容 |
|---|---|
| 决策点 | 空间化与 DSP 深度边界（职责口径 01 §2"播放与混音输出"） |
| 判定 | ✅ ① 放行（默认 A 值语义求值在职责面内） |
| 放行依据 | A = v1 值语义最小空间化（声像 + 距离衰减，App 传值不触边界，设计文档默认表述）在"播放与混音输出"职责面内，UE 对标预判兼容；**B（HRTF/混响/滤波 DSP 链原语）与 C（零空间化）作为扩权候选留档，落定时须人工确认**（职责扩权确认项，禁止自行实现）；SetSpatialParams 签名已按 v1-frozen 预留，落定 A 以外方案时参数面演进走 v1-evolving |

### AU-ARB-7 · 压缩格式与流式播放策略

| 项 | 内容 |
|---|---|
| 决策点 | 压缩格式与流式播放策略（DEP-R08/ARB-D01 第三方依赖面 / ASSET-R03 / 职责口径） |
| 判定 | ✅ ① 放行 v1（默认 A 纯 PCM，零第三方依赖） |
| 放行依据 | A = v1 仅无压缩 PCM 全量驻留（.kaudio 内 PCM 块，零第三方解码依赖，设计文档默认表述），UE 对标预判兼容；**触发路径已标注（触发条件出现时按升级路径流转）**：① B 触发 = 引入 Vorbis 等压缩解码须走 DEP-R08/ARB-D01 第三方依赖人工仲裁（+ Asset loader 扩展 + 解码器实现目录约束）；② C 触发 = 流式解码编排触碰 Streaming 边界，按 01 §5.1 规则 4 须职责修订仲裁。长音乐/语音刚需出现时必须三选一 |

### AU-ARB-8 · 设备丢失/热切换行为策略

| 项 | 内容 |
|---|---|
| 决策点 | 设备丢失/热切换行为策略（职责口径 / 平台面，AU-ARB-2 关联） |
| 判定 | ✅ ① 放行（A 默认；C 可配走 v1-evolving） |
| 放行依据 | A = 自动重路由系统默认设备（短暂静音窗口，设计文档默认表述）为职责面内行为策略，无冻结面冲突；B = 保持静音直到 App 显式重路由留档备选；C = 策略可配走 AudioConfig 增字段（v1-evolving 只增承接）；重路由细节（同型设备优先/采样率协商）归 internal，仅行为策略归属需裁决 |

### AU-ARB-9 · 混音总线图深度

| 项 | 内容 |
|---|---|
| 决策点 | 混音总线图深度（职责口径 01 §2"混音输出"）+ maxVoices 满载策略 |
| 判定 | ✅ ① 放行（默认 A 单 master bus） |
| 放行依据 | A = v1 单 master bus（SetMasterVolume 全局唯一，设计文档默认表述）在职责面内，UE 对标预判兼容；**B = 多 sub-bus 混音图（SFX/Music/VO 分总线音量与路由，UE SoundGroup 对标兼容）为扩权确认项，落定时须人工确认** + PlayDesc 路由字段扩展走 v1-evolving；**VoiceLimitReached 拒绝语义（最旧可停策略不做）为 v1-frozen，翻案走 ARB-D06**（C 满载抢占策略随 B 落定） |

### AU-ARB-10 · 上层音源状态归属与 Editor 试听通道

| 项 | 内容 |
|---|---|
| 决策点 | 上层音源状态归属与 Editor 试听通道（职责口径无 ECS 边 / API-R05 通道 ③ / DAG 边清单） |
| 判定 | ✅ ① 放行（A 值语义自持，零 ECS 边；方案 C 已排除） |
| 放行依据 | A = 音源/播放器状态归 App 自持（值语义，Audio 无 ECS 边不注册组件，App 以显式命令驱动，设计文档默认表述）与既有边集一致；**方案 C（音源状态 ECS 组件化，需新增 Audio→ECS 边违 DAG）已排除留档**；B（Audio 内建简易音源管理原语）为扩权确认项；范围说明：Editor 无 Audio 直连边（01 §3.1 已核实），编辑器音频预览 v1 不做，**若未来需要，候选 = App 服务注入 Audio 抽象接口（API-R05 通道 ③，接口头文件归属须登记 + Editor 消费面新增，扩边候选须人工确认）**，禁止 Editor 直接 include Audio 头 |

## 三、放行汇总表

| 工单 | 决策点 | 判定 | 放行依据（要点） |
|---|---|---|---|
| AU-ARB-3 | AudioClip 资源形态登记 | ③ 批处理 | Asset §2.2/§7 v1-evolving 只增档：.kaudio 0x0002_0005 + AudioClip→PCM 登记；先于 Audio 叶子编码；AN-ARB-2 同构先例 |
| AU-ARB-6 | 空间化/DSP 深度 | ✅ ① 放行 | 默认 A 值语义求值在职责面内；B/C 扩权候选留档，落定时须人工确认 |
| AU-ARB-7 | 压缩格式与流式 | ✅ ① 放行 v1 | 默认 A 纯 PCM 零第三方；B 触发=DEP-R08/ARB-D01 进人工仲裁、C 触发=01 §5.1 规则 4 职责修订仲裁（两触发路径已标注） |
| AU-ARB-8 | 设备丢失/热切换 | ✅ ① 放行 | A 默认（自动重路由）；C 可配走 v1-evolving |
| AU-ARB-9 | 混音总线图深度 | ✅ ① 放行 | 默认 A 单 master bus；B 扩权确认项（UE SoundGroup 对标兼容）；VoiceLimitReached 拒绝语义 v1-frozen 翻案走 ARB-D06 |
| AU-ARB-10 | 音源状态归属与 Editor 试听 | ✅ ① 放行 | A 值语义自持零 ECS 边；方案 C 已排除；Editor 扩边候选须人工确认 |

> 复用口径：后续收口 Agent 遇同类权衡（资源形态登记只增档 / 空间化-DSP 职责深度 / 第三方解码依赖触发路径 / 设备热切换策略 / 总线图深度与满载拒绝语义 / 音源状态归属与 Editor 扩边候选）可直接引用本文件对应条目，避免重复对标 UE、重复人工仲裁。

## 四、变更记录

| 模块 | 变更时间 | 变更原因 | 决议来源 |
|---|---|---|---|
| audio | 2026-11-28 | 详设 R1 通过 + R2 修订复核通过后，6 条工单登记放行归档（AU-ARB-3/6/7/8/9/10，均为方案对比登记口径，触发条件出现时按升级路径流转） | engine-architecture-guardian UE 参照判定（ue-arch-reference 代理不可用降级承担，2026-11-28）；登记放行，非人工仲裁 |
