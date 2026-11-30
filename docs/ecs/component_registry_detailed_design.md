# ECS-3 组件注册表（component_registry）详细设计

> 文档版本：v1.1（2026-11-28 批次 2 叶子评审违规修正回填：WorldSingletonId 重复表述统一）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：docs/ecs_module_detailed_design.md v1.1（映射小节：§2.2 全部、§7 三项冻结保证、§5 注册冲突行、§8 组件类测试行 + 合规行）
> 拆分文档：docs/ecs/split_L1.md——对应 §3 ECS-3、§4 底座三叶、§5 统一禁令+特化
> 行数预算：业务 C++ **≤500**（拆分预估 ~260：注册/ID 分配 ~90 + 静态校验反射检查 ~100 + 钩子类型/单例注册 ~70）
> 拓扑位置：**底座三叶之一**（仅依赖 Core）；下游：ECS-5（size/align/ComponentIdSet）、ECS-8（ID 已注册性校验）、ECS-1（注册入口透传）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| D1 | 首次产出 | 待 guardian 评审 |
| 修正 | 违规修正（guardian 违规 4） | 批次 2 叶子评审（2026-11-28）：§2.5 `WorldSingletonId` 的重复类型定义表述统一为"**契约头物理落点 + 本叶语义归属**"口径——类型物理落点 = 模块级契约头 `ecs_public_types.h`（ECS-1 维护），语义唯一归属本叶（单例组件注册制口径）；本叶不再复述类型定义行（与 ECS-1 world_facade §1.2 权威归属表对齐） |

---

## 1. 模块定位与边界

### 1.1 单一职责
组件类型全局注册制：ComponentId 分配、ComponentDesc 静态校验（ECS-R02/R06 校验入口）、ComponentSerializerHooks 函数指针填充结构类型定义、单例组件注册、size/align 供列布局查询。

### 1.2 明确不做什么
- 不做组件值的存储与读写（ECS-4/5）；不做序列化执行（Scene 消费钩子，ECS 不理解字段语义，父 §7）；
- 不定义任何领域组件类型（MeshRenderer/RigidBody/Hierarchy 归各领域模块注册——纯数据边界，父 §1.2）；
- ComponentId 类型行物理落点=契约头（维护责任 ECS-1），但**注册制语义/分配算法/错误码的冻结面唯一归属本叶**（guardian 意见 1 口径；变更须本叶评审）；
- WorldSingletonId 类型行物理落点=契约头（维护责任 ECS-1），**单例注册制语义唯一归属本叶**（同 guardian 意见 1 口径；本节 §2.5 仅消费，不重复定义——违规 4 修正，2026-11-28）。

### 1.3 依赖与禁令
- **依赖**：仅 Core（Result/字符串/DEBUG 断言）；
- **统一禁止清单（全叶）**：banned_edges 七模块（X02）；越层概念；std::thread（THR-R06）；直接 malloc/free（MEM-R01）；公共头 internal 泄漏（API-R01/R02）；
- **本叶特化**：**禁止哈希碰撞静默避让/探测机制**（与父 §7 冻结保证 #1 强稳定语义冲突——碰撞=启动失败 0004）；**ECS 公共头禁止 include Scene 或任何领域模块头**（P1-1/DEP-R02，X02）；禁止注册表局部静态重复注册放行（ECS-R06）；**禁止在叶内复述契约头类型定义**（WorldSingletonId 口径，违规 4 修正 2026-11-28——冻结面语义归属不随物理落点漂移）。

---

## 2. 对外公开 API 契约

> 线程约束：注册仅 [Game] 初始化期（进程级一次性）；Describe/IsRegistered 只读 [Any]。

### 2.1 注册（v1-frozen；失败走统一 Result，P2-1）
```
type ComponentDesc {
  name: string_view                    // 全局唯一；重复 → 0x0004_0001 DuplicateName
                                       //（DEBUG 断言仅快速反馈，正式路径 = Result）
  size/align: 由 T 静态推导
  serializer: ComponentSerializerHooks // 可选（空 = 不可序列化组件）
  isTag: bool                          // 零大小标签组件
}
fn RegisterComponent(ComponentDesc) -> Result<ComponentId>
// 错误码（ECS 段 0x0004）：0001 DuplicateName / 0002 InvalidComponentLayout / 0004 DuplicateId
```

### 2.2 ComponentId 分配算法（v1-frozen，冻结面唯一归属本叶）
- FNV-1a(name) 截断 u16；**哈希碰撞 = 启动失败**（0004 DuplicateId），无探测/避让——保证注册顺序无关的强稳定语义（父 §7 保证 #1）；新组件撞哈希属工程错误（报警不静默，重命名即解决）。

### 2.3 注册期静态校验（不通过 → 0002 InvalidComponentLayout，ECS-R02；P2-3 收紧）
- T 必须 trivially copyable 且 trivially destructible（保证父 §7 保证 #2 块拷贝 + MEM-R08）；
- 禁止成员裸指针/引用/unique_ptr/shared_ptr/std::function；
- 禁止虚函数/虚表（X07 校验入口：静态 traits + 注册期动态反射检查双重）。

### 2.4 序列化钩子类型（父 §7 保证 #3 的类型载体）
```
type ComponentSerializerHooks {        // 函数指针填充结构；类型物理落点=契约头，语义唯一归属本叶；
                                       // 禁 include Scene（P1-1）——领域模块注册期提供，Scene 按钩子遍历
  fieldCount: u32
  fields: span<FieldAccessor>
}
type FieldAccessor { name: string_view; offset: u16; size: u16; kind: FieldKind }
                                       // FieldKind = 数值/Handle/Entity 等纯数据类别，不含领域语义
```

### 2.5 查询与单例（类型消费口径）
```
fn Describe(ComponentId) -> const ComponentInfo*   // size/align/flags/isTag，供 ECS-4/5 列布局
fn IsRegistered(ComponentId) -> bool               // [Any]；供 ECS-8 读写集合法性校验
fn RegisteredCount() -> u32
// WorldSingletonId（单例组件，挂伪实体）：类型物理落点 = 模块级契约头 ecs_public_types.h
//（ECS-1 维护，唯一定义点），语义唯一归属本叶（注册同 2.1；伪实体挂载变更语义归 ECS-7）。
// 本叶不重复定义该类型（违规 4 修正：与 ECS-1 world_facade §1.2 权威归属表统一口径，
// 2026-11-28）。
```

### 2.6 ABI 稳定标记
| 接口组 | 档位 |
|---|---|
| ComponentId 注册制、分配算法、静态校验门槛、错误码 | v1-frozen |
| ComponentSerializerHooks/FieldAccessor 字段表、单例注册细节 | v1-evolving（演进不得破坏 §7 保证 #3 遍历契约） |

---

## 3. 数据模型与所有权
- 注册表：name→ComponentId 哈希索引 + id→ComponentInfo 稠密数组（ComponentInfo 含 size/align/flags/钩子副本）；
- 所有权：注册表内存归 World（Tag=ECS）；钩子函数指针归注册方（领域模块）生命周期承诺——**注册方须保证钩子在进程生命周期内有效**（登记进注册校验告警口径）；
- 生命周期：进程级（Shutdown 后保留至进程退出，父 §4.4）——归属形态见 §9-3 联动 ECS-1；
- 指针约束：Describe 返回指针指向注册表内部稠密数组（注册后永不迁移条目，指针注册期后恒有效——本叶向下游提供的唯一指针稳定性承诺）。

## 4. 关键时序流程

### 4.1 初始化
各领域模块 Init 内调用 RegisterComponent（装配序 App §2 阶段 3）→ 重复名/碰撞/非法布局 → Result 失败 → App 终止（启动失败路径，父 §4.1）。无等待点。

### 4.2 注册（[Game]，一次性）
name 查重 → FNV-1a 分配 ID → 碰撞检测（无避让，命中即失败）→ 静态校验三门槛 → ComponentInfo 落表。

### 4.3 运行期
零写入（注册表只读）；Describe/IsRegistered 供 ECS-4/5/8 查询。

### 4.4 销毁
注册表保留（父 §4.4）；仅DEBUG 校验钩子提供方仍存活。

## 5. 异常与失败路径
| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 重复名 | 0001 DuplicateName，启动失败 | 工程错误，不降级 |
| 哈希碰撞 | 0004 DuplicateId，启动失败 | 报警不静默，重命名解决 |
| 非法布局（含指针成员/虚表） | 0002 InvalidComponentLayout，启动失败 | 静态 + 动态双重校验拦截 |
| 钩子提供方悬垂（进程退出前） | DEBUG 生命周期断言 | 正式路径无悬垂（进程级承诺） |

## 6. 性能预算
| 项 | 预算 | 复杂度 |
|---|---|---|
| RegisterComponent | 无帧预算（初始化期一次性） | O(已注册数) 查重 |
| Describe/IsRegistered | <20ns（注册表查询，非 Get 热点路径） | O(1) |
| 注册表内存 | O(组件数)，组件容量上限 u16 空间 | — |

**热点**：无（非帧内路径）。**风险点**：静态校验反射检查的编译期开销（模板实例化膨胀）——仅注册方模块承担，本叶运行期零成本。

## 7. 序列化/持久化规则
- 本叶不落盘，但承载父 §7 三项冻结保证中的三项载体：①ComponentId 跨启动稳定（2.2 算法）；②块拷贝门槛（2.3 trivially copyable）；③钩子遍历契约（2.4 类型，Scene 按钩子遍历，ECS 不理解字段语义）；
- 组件字段演进 = 对应领域模块的钩子演进 + Scene 迁移器，本叶契约不变；版本兼容归 Scene（schemaId 0x0003）。

## 8. 单元测试清单
| 类别 | 用例 |
|---|---|
| 正常 | 常规组件注册→Describe 往返；isTag 零占用；注册顺序无关性（乱序注册 ID 一致） |
| 边界 | u16 空间上界注册；空 serializer（不可序列化）；isTag + serializer 组合 |
| 异常 | 重复名 0001；构造碰撞对 0004（报警不静默）；含裸指针/引用/智能指针/std::function/虚函数组件逐一注册被拒（静态+动态双重校验用例） |
| 合规 | **组件注册表指针成员扫描**（父 §8 合规行）；公共头无 Scene include 扫描（P1-1）；无碰撞避让逻辑的代码审查项；**叶内无契约头类型复述定义扫描（WorldSingletonId 口径，违规 4 修正验证）** |
| 并发 | 初始化期单线程注册断言；Describe 并发只读安全 |

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

| # | 决策点 | 候选 | 跨叶联动 |
|---|---|---|---|
| F3-1 | 单例组件 ID 分配段 | 与普通组件同池 vs u16 保留段 | **跨叶**：ECS-7 伪实体挂载、ECS-8 单例纳入校验；**未落定，维持待权衡** |
| F3-2 | FieldKind 类别粒度 | 最小纯数据类别 vs 扩展枚举 | **跨模块（越层确认项）**：Scene 消费遍历信息量 vs ECS 不理解字段语义边界（02 §1.4）；**未落定，维持待权衡** |
| F3-3 | ComponentId 上限与 TypeMask 位宽联动 | u16 65536 vs 实际受 TypeMask 限制 | **跨叶**：ECS-5 ComponentIdSet 选型（强联动，建议合并单工单）；**未落定，维持待权衡** |
| F3-4 | 静态校验实现层级 | 编译期 traits + 注册期动态双重（当前）vs 仅注册期动态 | 注册方模块 DX（报错时机前移）vs 模板膨胀；**未落定，维持待权衡** |
| F3-5 | 钩子生命周期承诺的 enforcement | 注册期文档承诺 + DEBUG 断言 vs 注册表接管所有权 | **跨模块**：领域模块注册方负担；**未落定，维持待权衡** |
