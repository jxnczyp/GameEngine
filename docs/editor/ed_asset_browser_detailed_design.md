# ED-D3 AssetBrowser 面板（asset_browser）· 叶子精细设计

> 上位文档：[split_L1.md](split_L1.md) §4.3 ED-D3（收口评审通过 2026-11-29）· [editor_module_detailed_design.md](../editor_module_detailed_design.md) v1.3 §2 面板清单第 3 项 · [global_deps.md](../global_deps.md) v1.4
> 叶子状态：v1.0 评审通过+冻结落卷（2026-11-29，批次 3）　预估业务 C++ 行数 ~350（≤500 ✅）
> **冻结落卷（2026-11-29，批次 3）**——叶子评审通过+叶内工单闭环（含仲裁 EDGZ-W1 决议落地，归档 BATCH3-WA-EDGZ-20261129.md），接口冻结，module-implementer 编码闸门开放
> **硬红线扫描项（§8 逐项对应）**：①ImGui 符号：**使用**（仅 `src/editor/` 白名单内绘制调用，DEP-R07 [AUTO]；后端生命周期符号禁入）；②ui 边界隔离：禁依赖 ui 模块任何符号；③不涉相机集义务；④拖放实例化一律转命令/请求面，CommandBuffer 唯一入队点在 ED-B；⑤不涉 Play 时序（播放态经事件转只读浏览）；⑥不涉 Physics→Renderer 符号。**导入裁剪项落位叶：导入仅为触发导入请求（assetc 工具层职责，详设 §1.2）**。

## 1. 模块定位与边界

### 1.1 做什么
- 资产树/缩略浏览（IAssetServices：浏览接口）；
- AssetReloaded 事件消费刷新（S8 订阅面）；
- 导入请求触发（**仅触发请求**——导入 UI 逻辑与导入实现归 assetc 工具层，详设 §1.2 裁剪项落位）；
- 拖放实例化请求提交：经 Scene 实例化请求面**转命令入 ED-B**（绕过 ED-B 的实例化直改禁止）。

### 1.2 不做什么
- 导入 UI 逻辑与导入实现（assetc 层）；资产持久化格式发明（§7：全部经 Scene 格式 0x0003）；场景结构直改；资产数据直改；缩略图生成实现（消费 IAssetServices 浏览面既有缩略查询，不自建渲染管线）。

### 1.3 允许依赖
- 层内：D3→B（实例化命令提交，权威边）；被 A3 构造注册（契约头接口，不 include A3 私有头）；
- 模块级：Asset（IAssetServices：浏览/导入请求）、Scene（实例化请求面）、Core（事件总线）——global_deps.md v1.4 editor 允许集内。

### 1.4 禁止依赖（禁止调用清单）
- 导入实现/导入 UI 逻辑符号（assetc 层裁剪项）；自有资产格式符号（§7 红线）；RAHI 一切符号；**ui 模块任何符号**（ui 边界隔离义务）；绕过 ED-B 的实例化直改；服务内部指针缓存跨 Shutdown；Asset 写路径符号（导入请求面除外）。

## 2. 对外公开API契约（签名级）

> 线程标注：全部 [Game]。ABI 档位：实现 editor_panel.h 契约头接口（v1-evolving，与 D1/D2 同款六接口签名，注册侧 ED-A3）。

| 签名 | 参数 | 返回 | 约束 |
|---|---|---|---|
| `fn Panel_Draw(ft) -> void` | 帧时间（契约头） | void | [Game]；A3 调度；try-catch 由 A3 施加 |
| `fn Panel_OnSelectionChanged(payload) -> void` | EditorSelectionChanged payload | void | [Game]；拖放目标实体上下文刷新 |
| `fn Panel_OnPlayModeChanged(payload) -> void` | EditorPlayModeChanged payload | void | [Game]；播放期实例化/导入请求锁定，浏览只读照常 |
| `fn Panel_OnAssetReloaded(payload) -> void` | AssetReloaded payload | void | [Game]；事件驱动缓存失效刷新（非轮询） |
| `fn Panel_SaveState() -> LayoutState` | 无 | 面板状态（浏览路径/视图模式/过滤词） | [Game]；A3 保存回调 |
| `fn Panel_LoadState(s) -> void` | 状态 | void | [Game]；A3 恢复回调 |

- 错误码：本叶无自有错误码（0x0009 预留）；IAssetServices/Scene 请求面 Err 转面板提示态；ED-B Err 转提示态；均不上抛；
- ABI 稳定标记：契约头接口 v1-evolving。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 数据 | 所有权 | 生命周期 | 指针/引用约束 |
|---|---|---|---|
| 资产树展示缓存（路径树 + 可见缩略引用句柄） | 本叶独有（Tag=Editor） | 会话级；AssetReloaded/目录切换失效重建 | 对资产数据**只持 Asset 句柄**（详设 §3 所有权）；禁资产内部指针；缩略引用经 IAssetServices 浏览面句柄 |
| 当前浏览路径/视图模式/过滤词 | 本叶独有 | 会话级；入 Panel_SaveState | 纯编辑器数据 |
| 拖放进行态（拖动资产句柄 + 目标上下文） | 本叶独有 | 帧级~放置 | 放置即转实例化命令；取消即弃 |
| 导入请求在途集（去重用） | 本叶独有 | 会话级 | 仅请求 id 集合，无资产数据 |
| IAssetServices 引用 | A1→A3 注入 | EditorInit → Shutdown | 禁缓存内部指针（API-R01/R06） |
| Scene 实例化请求面引用 | A1→A3 注入 | 同上 | 请求提交后不保留内部状态 |
| ED-B 门面引用 | A1 注入 | 同上 | 实例化命令唯一提交通道 |

## 4. 关键时序流程

### 4.1 初始化
A3 构造注入（IAssetServices + Scene 实例化面 + ED-B 门面 + Core 总线）→ 订阅 AssetReloaded / EditorPlayModeChanged / EditorSelectionChanged → Panel_LoadState 恢复浏览路径 → 首帧缓存重建。

### 4.2 每帧更新（Panel_Draw）
①缓存有效性：AssetReloaded 帧/路径切换失效重建（IAssetServices 浏览面按目录查询）→ ②树/缩略绘制（白名单内）→ ③交互提交：选中资产、拖放进行、放置到视口/层级目标 → 构造实例化请求（Scene 请求面）→ **转命令入 ED-B**（Cmd_Enqueue，可回滚）；导入按钮 → **导入请求触发**（IAssetServices 导入请求面，assetc 承接）。

### 4.3 异步/事件
无自有异步；AssetReloaded 事件驱动缓存失效刷新；播放态锁定实例化/导入请求（浏览只读照常）。

### 4.4 销毁
A3 关停：拖放态弃置 → Panel_SaveState（路径/视图/过滤）→ 实例销毁、订阅注销。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| IAssetServices 浏览查询失败 | 保持上帧缓存 + 具名日志；连续失败降级为路径名列表态（无缩略） | — |
| 缩略查询失败/未就绪 | 占位框绘制，不阻塞树浏览 | — |
| 实例化请求失败 | 提示态 + 拖放态弃置 | — |
| ED-B 命令入队 Err（栈满/锁定） | 提示，拖放态弃置 | — |
| 导入请求触发失败/重复触发 | 去重集拦截 + 提示；在途失败项移除允许重试 | — |
| AssetReloaded 高频风暴（批量重载） | 帧内合并失效（单帧至多一次重建） | — |
| 播放态拖放/导入请求 | 锁定拒绝 + 提示，浏览照常 | — |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| Panel_Draw @万级资产目录 | 编辑态 3ms 总账份额内 | 可见页绘制 O(可见项)；缓存重建按目录增量 |
| AssetReloaded 刷新 | 单帧合并 ≤1 次重建 | 防风暴 |
| 播放态 | 浏览绘制 ≤1ms 总账份额 | MEM-R05 稳态 0 堆分配（FrameArena/池，P2-2） |
| 复杂度 | 绘制 O(可见项)；重建 O(目录项) | 无全库遍历 |
| 热点 | 缩略查询批 | 经浏览面批量接口，禁逐项查询 |
| 压测指标（M6） | 万级目录滚动 60fps；AssetReloaded 1000 项批量重载单帧合并生效；拖放 1000 次无句柄泄漏 | 归入模块级 §6/§8 |

## 7. 序列化/持久化规则

- 仅 Panel_SaveState/LoadState 参与的面板状态项（浏览路径/视图模式/过滤词）经 ED-A3 落盘 .keditor（internal）；
- **资产/场景持久化全部经 Scene 格式 0x0003 与 Asset 既有管线——本叶不发明自有资产格式**（§7 红线落位）；导入产物归 assetc 工具层管线；无其他序列化规则。

## 8. 单元测试清单（工单编号 EDAB-1~）

| # | 类别 | 用例 |
|---|---|---|
| EDAB-1 | 正常 | 资产树浏览：IAssetServices 桩目录 → 树渲染层级正确；路径切换缓存重建 |
| EDAB-2 | 正常 | AssetReloaded 事件 → 缓存失效单帧合并重建（监听桩计数） |
| EDAB-3 | 正常 | 拖放放置 → Scene 实例化请求面调用 + ED-B 命令入队（两桩序断言） |
| EDAB-4 | 正常 | 导入按钮 → 导入请求触发（请求面桩），无导入实现调用 |
| EDAB-5 | 边界 | 空目录/深层级（≥16 层）/超长路径名：树渲染不崩溃、截断展示 |
| EDAB-6 | 边界 | 拖放取消（ESC/释放区外）：拖放态弃置无残留 |
| EDAB-7 | 边界 | 播放态：拖放/导入请求锁定拒绝，浏览照常；退出恢复 |
| EDAB-8 | 边界 | 重复导入触发同目标：去重集拦截 |
| EDAB-9 | 异常 | 浏览查询失败：上帧缓存 + 日志；连续失败降级路径名列表态 |
| EDAB-10 | 异常 | 实例化请求失败：提示 + 拖放态弃置，无半成场景变更 |
| EDAB-11 | 异常 | 缩略未就绪：占位框不阻塞 |
| EDAB-12 | 异常 | 命令入队 Err：提示且场景无变更 |
| EDAB-13 | 并发 | [Game] 线程外 Panel_Draw：断言触发 |
| EDAB-14 | 并发 | Draw 与 OnAssetReloaded 同帧交错：合并失效一致快照无撕裂 |
| EDAB-15 | 合规扫描 | ImGui 符号仅绘制调用类（后端生命周期符号零命中）；ui 符号零引用；**导入实现/自有资产格式符号零命中**（§1.2/§7）；绕过 ED-B 的实例化直改零命中；Asset 写路径（导入请求面除外）零命中；RAHI 零引用 |

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 权衡工单）

| # | 权衡点 | 候选 | 建议/倾向 |
|---|---|---|---|
| EDAB-W1 | 缩略缓存归属：本叶 LRU 缓存句柄 vs IAssetServices 全托管 | A=本叶 LRU；B=服务托管 | 倾向 A：句柄级缓存不触资产数据、随面板生命周期确定回收；B 若浏览面已有托管则直接删本叶缓存（接口核对后定） |
| EDAB-W2 | 拖放实例化的命令形态：放置即入队 vs 放置预览+确认入队 | A=即入队（可 Undo 兜底）；B=预览+确认 | 倾向 A：与 EDI-W3 口径一致（错放可 Undo）；B 仅对批量拖放保留 |
| EDAB-W3 | AssetReloaded 风暴合并窗口：单帧合并 vs 时间窗（如 100ms）合并 | A=单帧；B=时间窗 | 倾向 A：单帧已满足 60fps 预算；B 在极端批量（万级）压测数据出来后复议 |
