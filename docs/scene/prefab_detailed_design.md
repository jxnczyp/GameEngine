# Scene 叶子详设：S-3 Prefab（prefab）

> 文档版本：v1.1（2026-11-28，module-designer 首版产出；v1.1 = 批次 2 叶子评审放行项回填）　评审状态：**评审通过（批次 2 叶子评审，2026-11-28）**（叶子精细设计闸门）
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 上位文档：`docs/scene_module_detailed_design.md` v1.2 §2.3 全部、§5（Prefab 嵌套超深行）、§8 Prefab 类测试点（含 CreatePrefabFromEntities 往返）
> 拆分文档：`docs/scene/split_L1.md` §3 S-3 行、§4 依赖子图（拓扑序：S-5a→S-5b→S-1→S-2→**S-3**→S-4→S-6）、§5 特化禁令（禁反向依赖 S-2）
> 叶子标记：S-3【叶子，停止拆分】· 预估业务 C++ ≈220 行（**≤500 达标**）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 评审（无历史轮次） |
| R1 | 通过（批次 2 叶子评审，2026-11-28） | 63 叶全通过；本叶放行结论与倾向值回填见 §9 对应项（推荐结论留档可人工改判，LEAF-BATCH2-RELEASE 复用口径），无实质设计改动 |

---

## 1. 模块定位与边界

### 1.1 单一职责
Prefab 资源形态的实例化与反向生成：扁平实例化（M6 口径）、从实体集创建 Prefab、嵌套深度防护。嵌套实例与覆盖 patch = 07 D5 债务（**S-ARB-2 挂起，拆分面预留不预设**）。

### 1.2 明确不做什么
- 不做 Level 实例化/销毁（S-2——本叶复用其核心，非重实现）；
- 不做 Prefab 资源类型注册（S-6）；
- 不做编解码（S-5a）与迁移器（S-5b）；
- 不做覆盖 patch/嵌套实例的提前实现（S-ARB-2 挂起，M6 扁平实现冻结）；
- 不私设资源 schema（共用 schemaId=0x0003，详设 §7）。

### 1.3 依赖边界
- **允许依赖**：模块内 S-2（实例化核心复用，**依赖单向 S-3→S-2**）、S-5b（CreatePrefabFromEntities 序列化路径消费）；模块级 ECS（CommandBuffer）、Asset（PrefabHandle）、Core、Math（TransformPayload）；
- **禁止依赖**：Renderer/RAHI/Physics/Editor/App 一切符号（X08 同 S-2）；S-2 的反向调用点（禁 S-2→S-3）；事务状态机直调（S-4）；缓存 Entity/组件指针。

---

## 2. 对外公开 API 契约

> 线程标注：全部 [Game]（结构变更经 CommandBuffer，ECS-R04）。
> ABI 档位：InstantiatePrefab/CreatePrefabFromEntities 签名 **v1-frozen**（详设 §2.6 Prefab 行：实例化语义 v1-frozen / **嵌套覆盖 v1-evolving**——S-ARB-2 立项后演进，签名不变）。

```
type PrefabHandle = Asset 句柄（资源类型 "Prefab"）     // v1-frozen

fn InstantiatePrefab(PrefabHandle, TransformPayload, CommandBuffer&) -> Entity
   // [Game]；返回根实体；扁平实现（M6）
   // 前置：Prefab 资源 state==Ready → 未 Ready → Result 通道 0x0008_0001 NotReady（不阻塞等待）
fn CreatePrefabFromEntities(span<Entity>, CommandBuffer&) -> Result<PrefabHandle>
   // [Game]；编辑器用；经 S-5b 序列化路径产出 Prefab 数据 + Asset 注册

// 深度防护（结构性防护，非业务逻辑）：
//   嵌套深度 >64 → InvalidParam + 递归栈上限（M6 扁平实现下为前瞻防护口径，S-ARB-2 立项即生效）
```

- **错误码**：NotReady → 0x0008_0001、嵌套超深 → InvalidParam（Core 通用段）；Scene 段编号唯一定义点 = `scene_errors.h`，本叶零私增。
- **约束**：签名级契约无实现体；TransformPayload 布局唯一定义点在 S-1 契约头（本叶仅消费冻结类型，不重复定义）。

---

## 3. 数据模型、所有权、生命周期、指针约束

| 项 | 规则 |
|---|---|
| 所有权 | Prefab 数据归 Asset Record（资源）；实例化产物 Entity 归 ECS World（详设 §3 所有权条目） |
| 生命周期 | 实例化产物 = CommandBuffer 待 flush 命令；CreatePrefabFromEntities 产出的 Prefab 数据生命周期 = Asset 注册时刻止（移交 Asset Record） |
| 指针/引用约束 | 仅 Entity/PrefabHandle 句柄；CreatePrefabFromEntities 输入 span 有效期=调用期间；禁止缓存 Entity/组件指针 |
| 分配约束 | 序列化路径临时经调用方 arena（MEM-R05）；深度防护计数无堆分配 |

---

## 4. 关键时序流程

- **初始化**：无独立初始化（依赖 S-2/S-5b 就绪，由 S-6 Init 编排顺序保证）；
- **InstantiatePrefab 时序**：LoadState 查询（NotReady 即返）→ 经 S-2 BuildEntitiesFromIR 复用实例化核心（钩子分发经 S-5b 共享分发器——S-5b-ARB-4 落定，同 S-2 口径）→ 根实体应用传入 TransformPayload（经 S-1 挂接规则）→ 返回根实体句柄；
- **CreatePrefabFromEntities 时序**：实体集校验（句柄有效性/空集拒绝）→ 经 S-5b 序列化路径（SerializeLevel 同链路，scope=实体集）产出 Prefab 数据（文本调试态为 .kprefab）→ Asset 注册返回 PrefabHandle；
- **异步语义**：无（Prefab 加载就绪性由调用方轮询驱动，同 S-2 口径）；
- **销毁**：Prefab 实例为普通实体，销毁随实体集/S-2 路径，无专属流程。

---

## 5. 异常失败路径与降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| Prefab 未 Ready 即请求实例化 | Result 通道 0x0008_0001 NotReady（不阻塞等待） | 调用方重试驱动 |
| Prefab 嵌套超深（>64） | Result InvalidParam + 告警 | 结构性防护（递归栈上限），不崩溃 |
| CreatePrefabFromEntities 输入含悬垂/无效实体 | 代际校验失败 → Result InvalidParam（集合整体拒绝，不部分生成） | 不静默 |
| 序列化路径失败（钩子缺失/编码失败） | 失败上抛（与 S-5b/S-5a 显式失败口径一致） | 编辑器侧提示；无静默降级 |
| Asset 注册失败 | Result 失败上抛，临时数据随 arena 释放 | 不产出半成品 PrefabHandle |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 复杂度 |
|---|---|---|
| InstantiatePrefab | 复用 S-2 核心：O(实体数×组件数)；单 Prefab 典型规模 <1ms（同 S-2 预算框架内，无独立阈值） | — |
| CreatePrefabFromEntities | O(实体数)，序列化路径同 S-5b 往返预算 | — |
| 分配 | 稳态 0 通用堆分配（arena/命令缓冲承载，MEM-R05） | — |
| 热点 | 实例化核心复用路径（与 S-2 共享基准） | — |

**压测验收**：CreatePrefabFromEntities 往返（生成→实例化→结构对账全等）；深度防护边界（64 通过/65 拒绝）无栈溢出。

---

## 7. 序列化/持久化规则

- Prefab 数据走 Scene 共用格式：schemaId=0x0003、.kprefab 文本调试态（详设 §7；禁私设 schema）；
- 反向生成经 S-5b 序列化路径（组件读写经钩子，资源引用 Guid 文本 ASSET-R01）；
- 嵌套/覆盖 patch 的格式表示**未定义**（S-ARB-2 挂起——若立项，覆盖 patch 表示随该裁决在 S-5b schema 口径与本叶语义联动演进，本详设不预设）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 扁平实例化正确性（实体数/组件/层级与 Prefab 数据对账）；CreatePrefabFromEntities 往返全等；根实体 TransformPayload 应用正确 |
| 边界 | 空 Prefab（0 实体）；输入 span 空集拒绝；嵌套深度 64/65 边界（防护生效）；重复实例化同 Prefab（多实例共存） |
| 异常 | Prefab NotReady 即返（0x0008_0001）；嵌套超深 → InvalidParam + 告警；悬垂输入实体集合整体拒绝；Asset 注册失败无半成品句柄 |
| 并发 | [Game] 单线程口径断言；CreatePrefabFromEntities 与 [Any] 查询并发的代际句柄安全 |
| 合规 | 零 Renderer/RAHI/Physics/Editor/App 符号（X08）；禁覆盖 patch/嵌套实例提前实现（S-ARB-2 冻结口径扫描） |

---

## 9. 待权衡候选方案清单

| # | 决策点 | 候选方案 | 联动 |
|---|---|---|---|
| **S-ARB-2** | Prefab 嵌套实例与覆盖 patch（07 D5 债务还款方案）——父详设 §9 原生决策点，落点**本叶内扩展**，不预设结论 | A=嵌套实例+实例级覆盖 patch；B=嵌套仅组合不覆盖；C=维持扁平（不还款） | **跨叶**：S-5b schema（覆盖 patch 格式表示）、S-2 实例化核心递归化、Asset Prefab 资源形态；立项时若行数破 500 再评估下钻（split_L1 §3 S-3 注记）；本详设不落定。**放行结论（批次 2 叶子评审 + UE 对标放行 BATCH2-REF S-ARB-2，2026-11-28）：倾向=C 维持扁平**（UE 无运行时嵌套 Prefab——AActor 以 Archetype/CDO 继承做单层实例化 + 数据覆盖，与 M6 扁平实现冻结口径一致；嵌套债务 M6 后按需求立项——推荐结论留档，可人工改判） |
| S-3-ARB-2 | CreatePrefabFromEntities 的 Asset 注册通道形态 | A=经 Asset 公共 API 注册调用；B=返回数据由调用方（Editor）注册 | **跨叶**：Asset 注册 API 面、Editor 调用侧；落定前维持 A。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（经 Asset 公共 API 注册调用——维持现状口径；推荐结论留档，可人工改判） |
| S-3-ARB-3 | 深度防护上限 64 的语义定位 | A=硬上限（结构防护）；B=可配置（SceneConfig，经 S-6） | **跨叶**：S-6 SceneConfig 字段集候选（S-6 §9 联动）；M6 维持 A。**放行结论（批次 2 叶子评审，2026-11-28）：倾向=A**（硬上限结构防护——维持 M6 口径；可配置随 S-6-ARB-3 预留字段需求立项——推荐结论留档，可人工改判） |
