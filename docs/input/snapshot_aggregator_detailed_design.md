# Input 叶子详设：IN-3 双缓冲聚合与快照（snapshot_aggregator）

> 文档版本：v1.0（2026-11-29，module-designer 首版产出）　评审状态：**评审通过（guardian 2026-11-29，MODULE1-LEAF-RELEASE.md）**
> **冻结落卷（2026-11-29，9 新模块叶子批次）**——叶子评审通过（guardian 2026-11-29，归档 MODULE1-LEAF-RELEASE.md），叶内工单分流闭环（放行+批处理已闭合），接口冻结，module-implementer 编码闸门开放
> 叶子标记：【叶子，停止拆分】· 预估业务 C++ ≈260 行（**≤500 达标，零豁免**）
> 上位文档：[input_module_detailed_design.md](../input_module_detailed_design.md) v1.2 §2.2/§3.1/§5/§6/§8 · 拆分：[split_L1.md](split_L1.md) §3 IN-3 行 + §4 接缝 S-1/S-2/S-3
> 宪法锚点：API-R01 · MEM-R01/R05 · THR-R01/R03 · §3.3 结构性禁令（顶层）
> 决议内化：**IN-ARB-3 = 方案 C（MemTag=Input）——双缓冲存储所有权归本叶、分配动作归 IN-6（S-1 单点，Tag=Input），本叶零分配调用**；**IN-ARB-9 = 方案 A——本叶是轮询态主通道的数据底座（快照+边沿谓词单一事实源），连续量经 wheel/delta 累计器消费**；**IN-ARB-1 waiting-arbitration：专用采集线程预案不预设——本叶按默认同线程双缓冲形态拆分，落定后仅 S-2 接缝增补 SPSC 通道（Core §2.4 TryPush 失败口径），层内结构不变**；IN-ARB-6（捕获仲裁归属）评审中口径不落定——本叶零捕获过滤概念

---

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| — | 待评审 | 首版产出，待 engine-architecture-guardian 叶子评审（无历史轮次） |

---

## 1. 模块定位与边界

### 1.1 单一职责

采集缓冲/快照缓冲**双缓冲结构的唯一管理者**：原子交换、边沿重算、帧界累计器清零、FocusLost 全态清零。**快照与边沿谓词数据的单一事实源**。

### 1.2 做什么 / 不做什么

- **做**：
  - 双缓冲交换（同线程 O(1) 零锁，默认形态 §3.1；IN-ARB-1 专用线程预案不预设）；
  - pressed/released 边沿重算（§2.2 帧界语义：自上一聚合帧以来恰好发生一次翻转为真）；
  - wheel/delta 帧界累计器清零（AggregateFrame 末段）；
  - FocusLost 全键位/按钮/触点清零 + 边沿强制 Released（防切窗卡键，顶层 §5）；
  - 前帧态位图维护（internal，**不入快照**，边沿重算依据）；
  - 采集缓冲写入面（S-2，供 IN-2/IN-4 单向追加转译结果/槽位态）。
- **不做**：
  - 缓冲启动期分配（IN-6，S-1 单点 Tag=Input）；
  - 向缓冲写入转译结果的内容生成（IN-2 经写入面，本叶只提供面）；
  - 设备槽位语义（IN-4，经 S-3 写入面执行清零/强制释放）；
  - Pump/Aggregate 驱动权（归 IN-6，本叶为纯数据结构叶，不感知驱动序）；
  - 快照**读取出口**的公共 API 汇聚（GetSnapshot 值拷贝出口归 IN-6，本叶仅提供视图）；
  - 事件队列与溢出处置（IN-5；采集缓冲写入面容量保护 ≠ 事件队列溢出面）。

### 1.3 允许依赖

- 层内：IN-1（快照布局/枚举）；**无 IN-2/IN-4 出边**（本叶为被写入方，S-2/S-3 单向写入边指向本叶）；
- 模块级：Core（原子原语/位运算设施——默认同线程形态下实际用量极小；Zone 设施不直接使用，打点归 IN-6）。

### 1.4 禁止依赖 / 禁止调用清单

- IN-2 转译接口、IN-4 设备表管理接口、IN-5 发布通道、IN-6 编排接口（纯数据结构叶，全禁）；
- 对外暴露缓冲**裸指针**（快照仅值拷贝语义出口；写入面仅对 IN-2/IN-4 暴露，读取视图仅对 IN-6 暴露）；
- 堆分配（MEM-R05：存储归 IN-6 预分配 S-1，稳态零堆分配；本叶零 new/delete，MEM-R01）；
- 一切业务模块符号 / Math 符号（无边即禁）；平台宏（DEP-R03）；
- 消费方缓存快照引用超过一帧的通道（顶层 §3.3 结构性禁令：本叶出口设计即杜绝）。

---

## 2. 对外公开 API 契约

> 本叶为**模块内消费面**（写入面给 IN-2/IN-4，交换/重算/清零/读面给 IN-6），不对外（跨模块）暴露。契约头归属：`input_snapshot_aggregator.h`（本叶）。

### 2.1 写入面（S-2/S-3，[Game]；专用者：IN-2 转译写入 / IN-4 槽位处置）

```
fn AppendKeyState(keyCode, isDown, modifiers) -> bool   // [Game]；键状态增量写入采集缓冲（S-2）；
                                                        //  返回 false = 采集缓冲容量保护（计数面归调用方）
fn AppendMouseButton(button, isDown, pos) -> bool       // [Game]；鼠标按钮 + 坐标增量（S-2）
fn AppendMouseMotion(delta, wheelDelta) -> bool         // [Game]；连续量状态增量（IN-ARB-9：只入快照通道，
                                                        //  不产出离散事件——轮询态主通道数据底座落点）
fn AppendGamepadSlot(deviceId, GamepadFrame) -> bool    // [Game]；手柄槽 raw/归一化双值 + 按钮位集（S-2）
fn AppendTouchSlot(index, active, pos, phase) -> bool   // [Game]；触点槽（≤10，S-2）
fn AppendTextInput(TextChunk) -> bool                   // [Game]；文本载荷驻留采集缓冲（S-2，
                                                        //  生命周期=至本帧末，Core Event 契约载体）
fn ForceReleaseEdges(scope) -> void                     // [Game]；边沿强制 Released + 状态清零
                                                        //  （scope=全态[FocusLost] / 指定设备[断开]——S-3：
                                                        //  IN-4 断开处置、IN-6 Focus 订阅均经本口，防卡键/幽灵按住）
```

### 2.2 交换与聚合面（[Game]；专用者：IN-6 AggregateFrame 编排）

```
fn SwapBuffers() -> void            // [Game]；同线程指针交换 O(1) 零锁（默认形态 §3.1；
                                    //  幂等性：任意交换序列终态一致——因交换语义=读写角色互换）
fn RecomputeEdges() -> void         // [Game]；快照缓冲 vs 前帧态位图 diff → pressed/released 边沿标志位图
                                    //  （帧界语义：恰好一次翻转为真；按下再抬起=Pressed/Released 同帧各真一次）
fn ResetFrameAccumulators() -> void // [Game]；wheel/delta 帧界累计器清零（聚合末段）
fn ClearAllState(reason) -> void    // [Game]；全键位/按钮/触点清零 + 边沿强制 Released（FocusLost 入口，
                                    //  由 IN-6 Focus 订阅驱动；reason 仅留痕）
```

### 2.3 读面（[Any]；专用者：IN-6 公共 API 汇聚底座）

```
fn ReadSnapshotView() -> const InputSnapshot&   // [Any]；聚合完成后的只读视图（IN-6 持有，
                                                //  值拷贝出口在 IN-6 GetSnapshot——API-R01 值语义单点）
fn QueryKeyEdge(keyCode) -> EdgeState           // [Any]；{ none, pressed, released } 本帧边沿态
                                                //  （IN-6 WasPressed/WasReleased 的数据底座）
fn QueryKeyState(keyCode) -> bool               // [Any]；IN-6 IsDown 底座
fn QueryMouseState() -> MouseState              // [Any]；pos/delta/wheel/按钮位集读
```

- **线程约束**：写入面/交换/重算/清零 [Game]（采集与聚合均由 IN-6 在 [Game] 驱动，默认同线程无跨线程面）；读面 [Any]（只读 POD 视图，无共享可变状态——IN-ARB-1 若落定专用线程，[Any] 无撕裂读契约与交换内存序须重审，**该重审随 IN-ARB-1 仲裁，本叶不预设结论**）；
- **ABI 稳定标记**：本叶全部签名 = internal（模块内接缝面）；帧界边沿**语义** = v1-frozen（顶层 §2.7：WasPressed/WasReleased 共用帧界语义冻结）；EdgeState/MouseState = internal。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

```
SnapshotAggregator {
  collectBuffer: 采集缓冲（帧 N 尾 Pump 写入：转译事件 + 状态增量 + 文本载荷驻留）
  snapshotBuffer: 快照缓冲（帧 N+1 全程只读；布局 = InputSnapshot，IN-1 v1-frozen）
  prevFrameBitmap: 前帧键/按钮态位图（internal，不入快照——边沿重算依据；候选落位见 §9 R-2）
  frameAccumulators: wheel 累计 / delta 累计（帧界清零对象）
}   // 存储所有权归本叶（逻辑视图）；分配动作归 IN-6（S-1 单点，Tag=Input，GeneralHeap，MemTag v1.2）
```

- **所有权**：双缓冲 + 前帧位图 + 累计器存储归本叶持有；内存记账 Tag=Input（IN-ARB-3 方案 C 落定）；IN-2/IN-4 经写入面写入的数据归本叶缓冲；文本载荷驻留采集缓冲、生命周期至本帧末（发布 span 视图契约载体）；
- **生命周期**：Init（IN-6 预分配后移交）→ 稳态双缓冲轮转 → Shutdown 释放（动作归 IN-6，S-1）；无 FrameArena 依赖（帧界语义靠双缓冲交换而非 Arena 重置，顶层 §3.2）；
- **指针/引用约束**：① ReadSnapshotView 仅授 IN-6，禁外泄；写入面仅授 IN-2/IN-4（编译可见性/接缝登记约束）；② 快照出口强制值拷贝语义（消费方禁缓存引用超一帧，顶层 §3.3）；③ 禁跨线程裸引用共享可变输入态（THR-R03：默认同线程无双线程共享面；IN-ARB-1 落定后仅 SPSC 通道，S-2 注记）；④ 前帧态位图禁入快照、禁外泄（internal 实现细节）。

---

## 4. 关键时序流程

- **初始化（被 IN-6 编排，[Game]）**：IN-6 以 Tag=Input 预分配双缓冲/前帧位图/累计器（S-1，容量参数由本叶声明）→ 移交本叶持有 → 零态初始化（全键/按钮/触点清零）；
- **每帧聚合时序（AggregateFrame 内，[Game]，帧 N+1 首）**：SwapBuffers（帧 N 尾写入的采集缓冲 → 快照缓冲角色）→ RecomputeEdges（边沿重算，帧界语义置位）→ 手柄轮询结果写入由编排序衔接（IN-6 轮询后经写入面落槽）→ ResetFrameAccumulators（wheel/delta 清零）→ 快照就绪，消费方（EditorTick/RunSystems）同帧读；
- **异步路径（FocusLost 清理，[Game] 经 Core 总线订阅回调）**：Core FocusLost 事件 → IN-6 订阅回调 → ClearAllState(全态) → 边沿强制 Released；FocusGained 恢复采集，状态不从零"补按"（顶层 §5）；
- **设备断开清理（S-3，被 IN-4 驱动，[Game]）**：IN-4 断开处置 → ForceReleaseEdges(指定设备) → 槽位清零（IN-3 侧执行清零面，IN-4 侧执行槽位语义）→ 事件发布另经 IN-5 通道；
- **销毁（Shutdown，被 IN-6 编排）**：停泵断言生效后 → 存储释放归 IN-6（本叶无自有释放动作）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 采集缓冲写入面满（容量保护） | 写入 API 返回 false，调用方（IN-2/IN-4）计数上报 → IN-6/IN-5 面走 OverflowDropped 口径 | 不阻塞写入方（THR-R08 零阻塞面）；容量候选见 §9 R-4 |
| FocusLost（切窗/失焦） | ClearAllState 全态清零 + 边沿强制 Released | 事件照常发布（消费方感知）；不崩溃、无卡键（顶层 §5） |
| 同帧多设备断开叠加 FocusLost | 清理幂等（重复清零终态一致） | 无幽灵按住态 |
| SwapBuffers 漏调/重复调（上层装配错误） | 帧界不变量断言归 IN-6（Pump/Aggregate 成对断言，本叶不重复设防） | 工程错误不静默；RELEASE 零开销（热路径不校验） |
| 写入面在非 Pump 段被调（越序写入） | DEBUG 断言（段位标记，写面仅 Pump/Inject 窗口合法） | 工程错误不静默 |
| 交换后旧缓冲残留脏数据 | 交换语义=角色互换 + 写前覆盖 + 边沿重算全量 diff | 不依赖初值假设（幂等性测试覆盖） |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 说明 |
|---|---|---|
| SwapBuffers | O(1) 同线程指针交换，零锁，<0.1µs | 默认形态零原子（§9 R-3） |
| AggregateFrame 本叶子预算 | ≤0.1ms（顶层 §6 总预算主体：交换 + 位图边沿运算 + 累计器清零） | 04 §2.2 帧首段 |
| 边沿重算 | O(键位图宽) 位运算批量 diff，非逐键循环 | 512 bit × 2 位图 XOR 型运算 |
| 读面 | O(1)/次，零分配 | [Any] 高频路径（IsDown/谓词底座） |
| 常驻内存 | 双缓冲 2×快照 538B + 前帧位图 128B + 采集缓冲（≤maxQueuedEvents 载荷量级）——计入 IN-6 ≤1MB 总预算 | Tag=Input（S-1） |
| 堆分配 | 0/帧稳态（MEM-R05） | 存储启动期一次性（S-1） |

- **热点**：边沿重算位图 diff（每帧）、写入面追加（事件量线性）、读面谓词查询（消费方高频）；
- **压测指标**：双缓冲交换幂等性（任意交换序列终态一致，§8 并发项）；确定性回放：同注入序列 → 快照与边沿输出逐位一致；30 分钟长跑零泄漏零分配（MemTag 速率表，Tag=Input）。

---

## 7. 序列化/持久化规则

- 无自有持久化格式（双缓冲为纯内存瞬态结构，不落盘、零 schemaId 登记）；快照布局冻结（v1-frozen）不构成序列化承诺。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 边沿谓词帧界语义全路径（恰好一次翻转为真；按下再抬起同帧 Pressed/Released 双真；跨帧持续按住双假）；wheel/delta 帧内累计与聚合末清零；双值轴槽位写入/读出一致；文本载荷驻留至帧末 |
| 边界 | 键位图首尾键位；4 手柄槽满/10 触点满写入；修饰键全组合；写入面容量边界（满载返回 false 计数路径）；交换幂等性（多序列终态一致） |
| 异常 | FocusLost 全态清零 + 边沿强制 Released（无卡键）；指定设备 ForceReleaseEdges 仅清该设备（其余设备态保持）；写入面越序调用 DEBUG 断言；快照引用缓存超帧的结构性杜绝（值拷贝出口验证） |
| 并发 | 默认同线程形态：交换幂等性压测；Core 总线 Publish→S0 派发联测中快照通道与事件通道时延对齐（零"事件晚一帧"，顶层 §4.2 论证联测）；IN-ARB-1 若落定专用线程：SPSC 8 生产压测零丢失（Core §8 口径）+ 满载 TryPush 失败丢弃语义 + 关停排空无残留（预案，随仲裁启用） |
| 确定性回放 | InjectEvent 固定序列 → 快照与边沿输出逐位一致（IN-6 回放联测底座） |
| 性能 | AggregateFrame 子预算回归（≤0.1ms）；每帧路径零分配探针；MemTag=Input 速率表对账 |

---

## 9. 待权衡候选方案清单（提交 engine-architecture-guardian 收集为权衡工单）

| # | 权衡点 | 候选方案 | 影响面 | 倾向 |
|---|---|---|---|---|
| IN-3-R1 | 边沿重算实现：快照 vs 前帧态位图批量 diff（现行口径）vs 写入时逐事件直置边沿标志 | A=批量 diff（重算单点、写入面薄、确定性回放强）；B=直置（写入面重，FocusLost 清理与重复写入需复杂去重） | AggregateFrame 预算、写入面契约、回放一致性 | 倾向 A |
| IN-3-R2 | 前帧态位图落位：交换后旧缓冲直接充当前帧态（省独立位图）vs 独立前帧位图（现行核算口径 128B） | A=复用旧缓冲（省 128B，但旧缓冲与快照布局耦合、diff 范围含非态字段需掩码）；B=独立位图（现行核算表口径，diff 纯态位、逻辑最简） | 常驻内存、边沿重算实现 | 倾向 B（维持核算表 538B 落档口径；A 若复核后取舍再登记变更，不自行改） |
| IN-3-R3 | 交换原子化预留：默认同线程零原子（现行默认形态）vs 预置 atomic 交换为 IN-ARB-1 预案铺路 | A=零原子（默认形态零开销，IN-ARB-1 落定后再改，变更面局部）；B=预置 atomic（提前兼容但默认形态白付内存序开销） | IN-ARB-1 仲裁面、THR 面（触宪法，不预设结论） | **不预设结论**（IN-ARB-1 waiting-arbitration 直接关联面——本条登记为 IN-ARB-1 关联输入，倾向表述仅指"默认形态下零原子为实现自然形态"，不构成对线程模型裁决的预设） |
| IN-3-R4 | 采集缓冲容量保护口径：写面满=返回 false 交调用方计数（现行）vs 写面满=覆盖最旧状态增量 | A=返回 false（不静默覆盖，溢出面统一收敛 IN-5 事件队列口径）；B=覆盖（状态类增量可覆盖，事件类不可，双语义混杂） | IN-2/IN-4 写入路径、OverflowDropped 口径、§5 容量行 | 倾向 A |
| IN-3-R5 | FocusLost 清理入口归属：ClearAllState 由 IN-6 订阅驱动（现行）vs IN-3 自订阅 Focus 事件 | A=IN-6 驱动（编排序单点，本叶保持纯数据叶无总线依赖）；B=自订阅（少一层转发，但数据叶持总线订阅权、职责漂移） | IN-6 Focus 订阅、层内依赖图（IN-3 无 Core 总线出边） | 倾向 A |
