# 05 · 资源管线、场景序列化与 ECS 详细设计

> 上位文档：[02 分层契约](02_layers_contracts.md)　规则源：宪法 ECS-/ASSET- 章节
> 交付物 5 的详细设计文档。

---

## 1. ECS 详细设计（ECS-R01~R06）

### 1.1 存储结构：Archetype + 稀疏集

```
World
 ├─ ArchetypeStorage            // 按"组件类型组合"分组
 │    ├─ Archetype { TypeIdSet, chunks: Vector<Chunk>, entitySparse: SparseSet }
 │    └─ Chunk (16KB, ECS-R01)  // 定长 SoA 块：所有实体的某组件数据连续存放
 ├─ EntityDirectory             // entity index → {archetype*, row, generation}
 ├─ SparseSet<Entity>           // 每 archetype 一份稀疏集：entity→row O(1)
 └─ SystemScheduler             // 系统注册表 + 读写集排序
```

**为什么 Archetype + 稀疏集混合**（而非纯稀疏集 ECS）：原型分组让同类实体在内存连续（查询/迭代快、缓存友好、可整块拷贝迁移），稀疏集保证任意实体→组件 O(1) 访问与快速增删。这是两者的标准折中，符合价值优先级②③。

**查询**：`Query<Read<T>, Write<U>, With<V>, Without<W>>` 在注册时解析为 archetype 过滤器（组件位掩码），迭代时逐 chunk 批量访问。查询结果在同步点之间有效。

### 1.2 实体与组件

- `Entity { u32 index; u32 gen }`（ECS-R03）；目录页表式存储，销毁后槽位复用 + 代际递增。
- 组件是纯 POD（ECS-R02）：注册时静态反射校验字段类型（禁指针/引用/智能指针）；组件通过 `Handle<T>` 引用外部资源（如 `MeshRenderer{ MeshHandle mesh; MaterialHandle mat; }`）。
- **单例组件**：挂在一个伪实体上的全局单例（如 `TimeSingleton`、`InputSingleton`）。
- **Tag 组件**：零大小组件（`Tag{}`），参与过滤不占存储。

### 1.3 结构变更与命令队列（ECS-R04）

```
Game 帧：
  [同步点 S1] 执行上一帧累积的结构命令队列（增删实体/组件、archetype 迁移）
  [系统更新]  系统内一切结构变更 → 写入 CommandBuffer（命令缓冲，主线程flush）
  [同步点 S2] flush + 渲染提取
```

系统循环内删除实体不立即生效——写入命令，防止迭代器失效（ECS-R04 [ARB] 部分由调度器断言兜底）。

### 1.4 系统与调度（ECS-R05）

```cpp
struct MoveSystem {
  RW_SET(read: Transform, LocalPlayer, Input;  write: Transform)
  void Update(World& w, Query<Write<Transform>, Read<LocalPlayer>> q);
};
```

调度器按读写集做拓扑排序：读-读并行（Job 化）、写冲突串行。M2 先实现串行按序执行 + 读写集校验；并行化是 M8 优化项（不改变接口，只改调度器）——符合价值优先级①（接口先行冻结）。

## 2. 资源系统详细设计（ASSET-R01~R06）

### 2.1 资源类型与生命周期状态机

```
状态：Unloaded → Loading(IO→解码→上传) → Ready ⇄ Evicting → Unloaded
                                   ↘ Failed(reason)
驱动：引用计数(refcount) / 常驻标记(Pinned) / 预热(Warmup)
LRU 只驱逐 refcount==0 且非 Pinned 的 Ready 资源（ASSET-R03）
```

| 内建资源类型 | 产物句柄 | 解码方 |
|---|---|---|
| Texture2D / Cubemap | RAHI TexHandle | stb_image |
| StaticMesh | 顶点/索引 Buffer 句柄集 | tinygltf（导入期）+ 运行时格式 |
| Material / Shader | 材质参数块 + PipeHandle | 自研（着色器管线见 ARB-D11） |
| Level / Prefab | 实体序列化数据 | 自研 |
| AnimationClip | 关键轨道数据 | 自研 |
| PhysicsMesh | 三角网格/凸包描述 | Jolt 内部（CPU 数据） |

### 2.2 加载管线（异步）

```
Load<T>(Guid, flags)                       // 立即返回 AssetHandle<T>（可查询状态）
  → 依赖解析（asset 依赖图，拓扑序，ASSET-R04，环检测报警）
  → IO 线程：读包 → 校验(hash) → 解码（stb/tinygltf，CPU 重活可拆 Job）
  → 主线程提交点：RAHI UploadQueue 入队（分块，见 04 §3.4）
  → 上传完成回调：状态 Ready，句柄代际不变，内容原子替换（热重载路径同）
```

主线程每帧消费装配消息的预算 1ms（ASSET-R06 / PERF-R04），超额自动延后到下一帧（进度不回退）。

### 2.3 引用计数与 LRU

- 引用来源：ECS 组件持有句柄（+1）、场景序列化引用（+1）、程序显式 `Load`（+1）。
- **计数不是 shared_ptr**：Asset 注册表单点计数，句柄只是键；组件销毁/替换时经 ECS 命令同步点统一结算 delta，避免高频原子操作。
- 驱逐策略（MEM-R07 联动）：驻留显存账本 ≥85% → 从 LRU 尾部驱逐（先 CPU 副本后 GPU 资源）；Pinned 资源永不驱逐（ASSET-R03）。
- 热重载（ASSET-R05）：文件监视 → 重新走 Loading 管线 → Ready 时原子替换内容并递增**资源版本号**；使用方下帧从句柄读到新版本，句柄本身不变。

### 2.4 导入管线（离线）

`tools/assetc` 命令行导入：glTF/PNG/JPG → 引擎运行时格式（二进制、带 hash、schema 版本）；源资产与导入产物分离目录；导入产物 GUID 在首次导入时由内容哈希生成并固化为 `.guid` 元文件（重命名不破引用）。

## 3. 场景序列化设计

### 3.1 数据组织

- **Level（关卡）**：实体集合 + 根 Transform 层级 + 环境设置（天空盒 GUID、后处理参数）。
- **Prefab**：实体子树的模板，支持嵌套实例与实例覆盖（override patch）。
- 组件序列化由各模块注册 `ComponentSerializer`（类型 ID → 读写字段清单），Scene 模块只提供容器与遍历——Scene 不认识 Mesh/RigidBody 的具体字段（DEP-R02 派生规则 X08）。

### 3.2 格式与版本

| 格式 | 用途 | 特性 |
|---|---|---|
| `.kscene` / `.kprefab` 文本 | 编辑器保存、diff 友好、人工可改 | 缩进 JSON 超集：实体=节点，组件=键值块，资源=GUID 字符串 |
| `.kbin` 二进制 | 打包运行时 | 预解析表 + trivially copyable 数据段（MEM-R08），加载近零分配 |

- 两种格式共享同一 schema 版本号；版本迁移器链（v1→v2→…）在加载时自动执行。
- 场景切换是**事务**：新 Level 资源 Ready 后，在单个同步点内销毁旧实体 + 实例化新实体（原子，失败回滚到旧场景）。
- Play-In-Editor 快照：进入播放模式前序列化 ECS 可序列化组件 → 退出时反序列化恢复（物理与渲染态不快照，重建）。

## 4. 三者交互时序（加载一个关卡）

```
Game: LoadLevel(guid)
  Asset: Level 资源 Loading → 依赖纹理/网格/材质全部拓扑加载（IO+Worker 并行）
  Asset: 全部 Ready → 发 Ready 事件
  Game(同步点): 销毁旧 Level 实体 → Scene Instantiate(新 Level) → 组件写入 Mesh/RigidBody 等 Handle
  Physics: 监听结构同步点，为 RigidBody 组件创建 Jolt 体
  Renderer: 下一帧提取自动纳入新实体（无需通知）
```

全程主线程无阻塞等待（除 1ms/帧装配预算）；GPU 上传与场景实例化重叠进行。
