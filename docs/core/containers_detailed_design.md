# Core/containers 叶子详细设计（L1-3 顺序容器）

> 文档版本：v1.1（2026-11-28 批次 2 叶子评审 UE 对标放行项回填：CTR-3）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：docs/core_module_detailed_design.md v1.1（映射小节：§2.4 顺序容器部分、§8 SparseSet 密集性不变量 / RingBuffer 覆写用例）
> 拆分文档：docs/core/split_L1.md（L1-3；§3 拓扑序第 3 位，与 chan 并行层）
> 行数预算：≈380 业务 C++ 行（≤500 规约内，无豁免）
> 模板结构：遵循 docs/editor_module_detailed_design.md §0~§9

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | 首版详设，提交 guardian 校验：不含 MPSC/SPSC（归 chan）、[非并发] 线程标注统一、allocator 绑定 MEM-R01 合规 |
| 回填 | 已放行注记 | 批次 2 叶子评审 UE 对标（2026-11-28）：CTR-3 落定并与 chan CHN-3 口径同构对齐（见 §9 标注） |

---

## 1. 模块定位与边界

### 1.1 做什么（唯一职责）
- **非并发引擎容器族**：Vector\<T\> / HashMap\<K,V\> / String / StringView 包装 / SparseSet\<T\> / RingBuffer\<T\>；
- 全部容器绑定引擎 allocator（MEM-R01）；增删接口线程标注统一 **[非并发]**。

### 1.2 明确不做什么（边界裁剪）
- **不含** MPSCQueue/SPSCQueue（归 chan 叶；禁止被 chan 反向 include——split 特化禁令反向：本叶不得 include chan）；
- **不含**分配器实现（消费 memory 叶 API）；
- **不含**线程安全包装（跨线程共享必须走 chan 载体，THR-R03）；
- **不含**序列化能力（binser 叶独立承担）。

### 1.3 依赖上下（split §3 拓扑序第 3 位）
- **允许依赖**：模块内 memory（allocator）、base_types（Result/Log）；外部仅 C++ 标准库；
- **禁止依赖**：chan/eventbus/binser/platform/diag/jobs/runtime（拓扑序后位，反向成环）；任何其他引擎模块（DEP-R01）；
- **被依赖**：binser（缓冲复用）、runtime（允许，单向）。

---

## 2. 对外公开 API 契约

> 记法：伪签名（签名级占位，零实现代码）；成员函数 v1-evolving（只增，父 §2.12）；语义契约 v1-frozen。

```
type Vector<T>                                   // [非并发]；引擎 allocator 绑定
  fn Push(T) / Pop() / Reserve(n) / Size() / Clear()
  fn 迭代：密集连续内存保证

type HashMap<K,V>                                // [非并发]；开放寻址族
  fn Insert(K, V) -> bool                        // 已存在返回 false
  fn Find(K) -> V*                               // 未找到 nullptr
  fn Remove(K) -> bool
  fn Rehash(capacity)

type String / StringView 包装                    // [非并发]；SSO 策略见 §9
type SparseSet<T>                                // [非并发]；契约 v1-frozen
  fn Add(T) / Remove(T) / Contains(T) -> bool    // 全部 O(1)
  密集数组连续（供 ECS 复用与缓存友好迭代）

type RingBuffer<T>                               // [非并发]；有界环形
  fn Push(T) -> bool                             // 满载默认拒绝（返回 false，CTR-3 已放行默认语义）
  fn PushOverwrite(T) -> 旧元素                  // 【显式覆盖变体：满载覆盖最旧，返回被驱逐元素】
                                                 //  命名口径与 chan 有界变体同构统一（CTR-3 已放行，
                                                 //  UE TQueue 显式口径：容量构造期必填、策略显式）
  fn Pop() -> bool / Peek()
```

**线程约束**：全部增删/迭代接口 [非并发]——跨线程共享必须经 chan 叶队列载体或外部同步（THR-R03）。
**错误码**：扩容失败路径返回失败态（不抛异常，API-R04）；具体码使用 Core 段 0x0001_0001 OutOfMemory。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- 全部容器持有 engine allocator 引用（构造期绑定，生命周期 ≤ allocator）；销毁时逐项释放；
- SparseSet 布局：sparse 数组（索引→密集位）+ dense 数组（连续对象）+ 反向索引，internal；
- HashMap 内部布局 internal（探测策略见 §9）；
- **指针/引用约束**：
  - Find 返回 V* 仅在下次 Insert/Remove/Rehash 前有效（失效规则进 DEBUG 断言）；
  - Vector 扩容后旧指针/迭代器全部失效（契约：调用方不得缓存）；
  - 禁止容器返回内部缓冲裸 span 供跨帧持有（API-R01；span 视图仅当次调用语义）。

---

## 4. 关键时序流程

- **初始化**：无全局状态；容器实例构造期绑定 allocator 与容量策略（容量构造期必填、调用方显式——CTR-3/CHN-3 同构口径）；
- **更新**：扩容路径（Vector Reserve → 新块 MemAlloc(Tag 归调用方指定) → 迁移 → MemFree 旧块；HashMap Rehash 同构）；失败路径见 §5；
- **异步**：无异步路径（[非并发] 契约下无内部同步设施）；
- **销毁**：Clear + 释放缓冲；Arena 绑定容器（若使用 Tag=PerFrame 分配）随 Arena.Reset 失效——禁止此类容器跨帧持有（MEM-R02）。

---

## 5. 异常失败路径、降级策略

| 失败 | 处理 | 降级/隔离 |
|---|---|---|
| 扩容 MemAlloc 失败 | 保持原缓冲与内容不变，操作返回失败态 | 不抛异常；调用方决定（API-R04） |
| HashMap Rehash 中途失败 | 原表完好（先分配新表再迁移） | 同上 |
| RingBuffer 满载 | Push 默认拒绝（返回 false）；PushOverwrite 显式变体覆盖最旧（CTR-3 已放行口径） | 不阻塞 |
| 非法索引/键越界 | DEBUG 断言；RELEASE 定义为未定义操作（契约文档化） | — |
| 迭代中修改（Remove 当前元素除外约定） | DEBUG 断言失效访问 | — |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| SparseSet Add/Remove/Contains | O(1)；密集迭代缓存友好 | 父 §2.4（ECS 复用热点） |
| Vector Push | 摊还 O(1) | — |
| HashMap Insert/Find/Remove | O(1) 摊还 | — |
| 本叶每帧固定开销 | 0（容器为被动设施，0.2ms 帧预算无份额） | — |
| 压测验收 | SparseSet 密集性不变量（10^6 次随机 Add/Remove 后 dense 无洞）；百万级 Vector 增删无泄漏（Tag 守恒） | 父 §8 |

**热点函数**：SparseSet 迭代（ECS 查询热路径复用）、Vector Push。**风险**：扩容失配反复 Rehash（Reserve 引导）；Arena 绑定容器误跨帧（MEM-R02 违规）。

---

## 7. 序列化/持久化规则

- **不涉及**。容器不定义持久化格式；数据模块经 binser 叶写出内容（密集数组等布局仅为运行时 internal 实现，非兼容承诺）。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 六容器基本增删改查往返；SparseSet Add/Remove/Contains 全 O(1) 路径；RingBuffer 环绕回卷 |
| 边界 | Vector Reserve 精确容量；HashMap 装载因子上限触发 Rehash；RingBuffer 满载两路径（Push 拒绝 / PushOverwrite 覆写驱逐旧元素并返回）；空容器 Pop/Peek |
| 异常 | 扩容失败原缓冲完好；Rehash 失败回滚；迭代器失效 DEBUG 断言；MEM-R02：Arena 绑定容器跨帧违规断言 |
| 并发-契约 | [非并发] 违规检测（DEBUG 线程标注断言，单用例覆盖全部容器基类路径） |
| 统计 | 全容器销毁后 Tag 守恒（memory 叶 MemQueryStats 联测） |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 备注 |
|---|---|---|---|
| CTR-1 | HashMap 探测策略 | A=线性探测（缓存友好，聚集风险）vs B=Robin Hood（分布均匀）vs C=链地址 | 影响 Find 热点性能；internal；**未落定，维持待权衡** |
| CTR-2 | String SSO 阈值与编码 | A=SSO 22 字节 + UTF-8 内部编码 vs B=无 SSO 全堆（简单） | 引擎字符串面广，影响分配率（MEM-R05）；**未落定，维持待权衡** |
| CTR-3 | RingBuffer 覆写策略默认值 | A=默认拒绝（安全）vs B=默认覆盖最旧（日志/打点场景友好） | **已放行（2026-11-28 批次 2 叶子评审 UE 对标）：落定 A——默认拒绝；覆盖为显式命名变体 PushOverwrite（签名级：返回被驱逐旧元素）；与 chan 叶 CHN-3 口径同构统一（默认拒绝为默认语义、覆盖/阻塞为显式命名变体，容量构造期必填、策略调用方显式，UE TQueue 显式口径）** |
| CTR-4 | SparseSet Remove 语义 | A=swap-remove（O(1)，破坏 dense 顺序）vs B=保序移除（O(n)） | ECS 复用方对顺序稳定性有诉求时需 B 变体共存；**未落定，维持待权衡** |
| CTR-5 | 容器错误传播形态 | A=bool 返回 vs B=Result\<bool\>（统一但重） | API-R04 口径下的签名面取舍；**未落定，维持待权衡** |
