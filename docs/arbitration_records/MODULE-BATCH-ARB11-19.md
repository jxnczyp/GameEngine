# 工单包 ⑪~⑲ 人工决议归档（新增 9 模块批次详设待仲裁单）

> 归档时间：2026-11-29
> 归档人：knowledge-archiver（只写归档目录，不改 ARCHITECTURE.md 与业务设计文档）
> 决议来源：人工输入（人工架构师，2026-11-29）
> 覆盖范围：工单包 ⑪animation / ⑫input / ⑬audio / ⑭ui / ⑮network / ⑯profiler / ⑰navigation / ⑱localization / ⑲streaming，共 **28 单全部决议落地**，状态【已决议】。
> 关联背景：批次闭环注记见 changelog.md 2026-11-28 行（工单包⑪~⑲ 28 单待仲裁 + NW-ARB-9 边口径确认前置，MemTag 九候选建议同批 ARB-D06）。

## 一、决议全文（每单一行：单号=路线+一句话落定+状态）

### ⑪ animation（4 单）

- AN-ARB-1=路线A：姿态输出载体采用固定容量内联 PoseOutput 组件（128 骨骼），RenderView v1-frozen 零触碰。【已决议】
- AN-ARB-3=路线C：新增 Tag=Animation，走 ARB-D06 MemTag 枚举递增（MemTag 九候选同批 v1.2）。【已决议】
- AN-ARB-6=路线A：v1 不做根运动，留预留位，职责扩权面零触碰。【已决议】
- AN-ARB-9=路线A：混合深度边界收敛为仅播放原语+CrossFade，混合原语扩权不采纳。【已决议】

### ⑫ input（1 单）

- IN-ARB-3=路线C：新增 Tag=Input，走 ARB-D06 MemTag 枚举递增（MemTag 九候选同批 v1.2）。【已决议】

### ⑬ audio（2 单）

- AU-ARB-1=路线①：对齐 UE——Audio 自建专用混音线程，修订 THR-R06 allowed_dirs / 04 §2.1 / Core §1.2 三冻结面（线程面修订入宪 v1.5）。【已决议】
- AU-ARB-4=路线C：新增 Tag=Audio，走 ARB-D06 MemTag 枚举递增（MemTag 九候选同批 v1.2）。【已决议】

### ⑭ ui（1 单）

- UI-ARB-4=路线C：新增 Tag=UI，走 ARB-D06 MemTag 枚举递增（MemTag 九候选同批 v1.2）。【已决议】

### ⑮ network（4 单）

- NW-ARB-1=路线①：对齐 UE——Network 自建收发线程，修订 THR-R06 allowed_dirs；C-ARB-6"资源模块自建"先例不适用已登记，随本单裁决落定。【已决议】
- NW-ARB-2=路线C：新增 Tag=Network，走 ARB-D06 MemTag 枚举递增（MemTag 九候选同批 v1.2）。【已决议】
- NW-ARB-3=路线A：传输后端采用 UDP 可靠层自研+TCP+Loopback，DEP-R08/ARB-D01 零触碰。【已决议】
- NW-ARB-4=路线A：Core §2.9 网络原语组增补（跨模块接口增补项，回填完成前 Network 不视为可编码）。【已决议】

### ⑯ profiler（3 单）

- PF-ARB-1=路线A：新增 Tag=Profiler，走 ARB-D06 MemTag 枚举递增（MemTag 九候选同批 v1.2）。【已决议】
- PF-ARB-2=路线B：采用专属采样线程，触 04 §2.1 / THR-R06 / 关停序三面修订（线程面修订入宪 v1.5）。【已决议】
- PF-ARB-9=路线②：Core 增补统一 IO 投递通道（跨模块接口增补工单，NW-ARB-4/IN-ARB-10 同构，Core 回填前不视为可编码）。【已决议】

### ⑰ navigation（4 单）

- NV-ARB-1=路线A：维持无边，服务接口注入承接上行消费（G-ARB-20261128-1 推荐方案 B 一致）。【已决议】
- NV-ARB-2=路线C：新增 Tag=Navigation，走 ARB-D06 MemTag 枚举递增（MemTag 九候选同批 v1.2）。【已决议】
- NV-ARB-3=路线A：v1 自研导航，零新依赖，DEP-R08/ARB-D01 零触碰。【已决议】
- NV-ARB-4=路线①A：烘焙完成通知采用轮询拉取主通道（NW-ARB-5 先例同构，与帧节拍对齐、零事件风暴）。【已决议】

### ⑱ localization（4 单）

- LC-ARB-1=路线A：维持无边，服务接口注入承接上行消费（G-ARB-20261128-1 推荐方案 B 一致）。【已决议】
- LC-ARB-2=路线C：新增 Tag=Localization，走 ARB-D06 MemTag 枚举递增（MemTag 九候选同批 v1.2）。【已决议】
- LC-ARB-3=路线A：语言切换采用 [Game] 帧同步点提交 + 延迟一同步点释放旧表（04 §2.2 合法段位零触碰）。【已决议】
- LC-ARB-4=路线①A：切换感知采用 LanguageChanged 事件推送（低频合规复用 Core 总线既有 ABI，零 Event ABI 触碰）。【已决议】

### ⑲ streaming（5 单）

- ST-ARB-1=路线A：维持无边，服务接口注入承接上行消费（G-ARB-20261128-1 推荐方案 B 同构）。【已决议】
- ST-ARB-2=路线C：新增 Tag=Streaming，走 ARB-D06 MemTag 枚举递增（MemTag 九候选同批 v1.2）。【已决议】
- ST-ARB-3=路线A：流式调度零专属线程、全 [Game] tick（预算 ≤0.1ms 无并行收益，UE FStreamingManagerCollection::Tick 同构）。【已决议】
- ST-ARB-4=路线A：Asset 增补类型擦除异步加载入口，含流式分块入口一并裁决（回填前 Streaming 派发面不视为可编码，工单交 Asset 侧）。【已决议】
- ST-ARB-8=路线A：加载完成通知采用轮询拉取主通道（§8 合规扫描项，零 Event ABI 触碰）。【已决议】

## 二、附注

1. **NW-ARB-9（App→Network 边口径确认）已于 2026-11-29 人工确认登记（见 NW-ARB-9.md）**，⑪~⑲+NW-ARB-9 全部闭环——App→Network 上行消费边登记为静态依赖边（DEP-R01 [AUTO] 机读），三处权威源（01 §3.1 dag_edges/global_deps.md/engine_rules.yaml）回填、network 详设 §1.3 边登记注记由"未登记/临时服务注入"改为已登记落定，状态【已决议】。
2. **未逐单输入项经人工确认"按推荐落定"**（确认记录 2026-11-29）：上述 28 单决议口径即最终裁决口径。
3. **MemTag 九候选同批枚举 v1.2**：AN-ARB-3 / IN-ARB-3 / AU-ARB-4 / UI-ARB-4 / NW-ARB-2 / PF-ARB-1 / NV-ARB-2 / LC-ARB-2 / ST-ARB-2 九单 Tag 增补已随本批一次性 ARB-D06 决议落定，后续同类"MemTag 枚举增补"权衡直接引用本批决议。
4. **线程面修订入宪 v1.5**：AU-ARB-1（Audio 专用混音线程）/ NW-ARB-1（Network 自建收发线程）/ PF-ARB-2（Profiler 专属采样线程）三单触发的 THR-R06 allowed_dirs / 04 §2.1 / Core §1.2 / 关停序修订随本批入宪，后续同类"模块自建线程"权衡直接引用本批决议，避免重复对标 UE、重复人工仲裁。
5. **Core 契约面/Asset 契约面增补**：PF-ARB-9=②（Core 统一 IO 投递通道）、NW-ARB-4=路线A（Core §2.9 网络原语组）、ST-ARB-4=路线A（Asset 类型擦除异步加载入口）为跨模块接口增补，回填由人或对应设计 Agent 执行；回填完成前对应模块叶子不视为可编码。

## 三、后续复用指引

| 同类权衡场景 | 直接引用 | 复用要点 |
|---|---|---|
| 新模块 MemTag 记账归属 | 本文件 ⑪~⑲ 九单 Tag=C 路线 + §二.3 | 新增 Tag 走 ARB-D06 枚举递增（v1.2 先例），禁借 Tag=Temp/PerFrame/Asset 等既有 Tag |
| 模块自建线程 | AU-ARB-1 / NW-ARB-1 / PF-ARB-2 | THR-R06 allowed_dirs 修订先例（v1.5），UE 专用线程同构对标依据 |
| 上行消费边未登记（DAG 三处权威源缺失） | NV-ARB-1 / LC-ARB-1 / ST-ARB-1 | 维持无边+服务接口注入（G-ARB-20261128-1 工单①推荐方案 B 落定） |
| 上行消费边人工确认登记（执行令与权威源冲突） | NW-ARB-9（见 NW-ARB-9.md） | 人工确认登记→静态依赖边承接（DEP-R01 [AUTO]），三处权威源同步回填，与上表服务注入落定为两条并行先例 |
| 加载/烘焙完成通知机制 | NV-ARB-4 / ST-ARB-8 / LC-ARB-4 | 轮询拉取为主通道默认；低频合规事件推送为同构备选（LC-ARB-4 先例） |
| Core/Asset 契约面增补 | NW-ARB-4 / PF-ARB-9 / ST-ARB-4 | 跨模块接口增补须工单裁决，回填前不视为可编码（NW-ARB-4/IN-ARB-10 时点约束同构） |
