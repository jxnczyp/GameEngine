# Renderer 叶子详细设计：camera（相机管理）

> 文档版本：v1.1（2026-11-29 初版 v1；2026-11-28 工单包 ⑨ 决议回填）　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：`docs/renderer_module_detailed_design.md` v1.1 —— 映射小节：§2.1（全部）、§5（相机缺失行）
> 拆分文档：`docs/renderer/split_L1.md` —— 对应条目：REND-7（§2 第一层）；拓扑位置见其 §4（camera 为拓扑第 2 层无内部出边叶）
> 模块级契约头：`renderer_common_types.h`（非叶子；本叶无强消费面）
> 行数预算：**≤500 行**（拆分预估业务 C++ ≈90；v1.1 激活相机集 API ≈+25，仍在预算内）

## 0. 评审记录

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R1 | **待评审** | 精细设计初版，待 guardian 校验；特别校验项：Camera 类型 v1-frozen 唯一定义点归属（跨叶仅消费——split_L1 §8 移交说明 2）、M3 前 [Game] 合并运行兼容标注（ARB-D08/RD-ARB-2，split_L1 §8 挂账联动提示 3） |
| R2 | **决议回填（工单包 ⑨）** | RD-L-21 人工决议落地（路线①，2026-11-28，归档 LEAF-BATCH2-ARB6-10.md）：Camera API 由 MainCamera 唯一改为**激活相机集**——注册返回句柄、新增激活/句柄集 API、激活集由 App/Editor 维护；MainCamera 唯一原表述保留 v1.4 注记；**RD-L-20（覆盖更新）维持**（工单包 ⑨ 决议未触碰本项）；Camera 类型 v1-frozen 唯一定义点不变 |

---

## 1. 模块定位与边界

### 1.1 单一职责
Camera 类型（**v1-frozen 唯一定义点——定义于本叶契约头**，extract/framegraph/lifecycle 仅消费）；RegisterCamera（注册返回句柄，[Game]）+ **激活相机集 API（注册/激活/句柄集，v1.4——工单包 ⑨ RD-L-21 落定）**；相机句柄表（代际）与 NotFound 失败路径。单类型 + 注册/激活集入口的最小职责块。

### 1.2 明确不做什么（边界裁剪）
- 不派生视锥（frustum 由 extract 经 Math 派生——本叶只存参数，单一职责裁剪）；
- 不做相机控制逻辑/输入（Scene/游戏域）；
- 不做相机组件序列化（字段清单登记归 lifecycle 钩子段，Scene 经 ComponentSerializerHooks 遍历）；
- **不做激活相机集的维护决策**（v1.4 修订注记：激活集的维护归 **App/Editor**——本叶仅提供注册/激活/句柄集 API，激活集状态由上层维护后注入；原 v1 表述「不做多相机激活集调度（MainCamera 唯一——扩展面见 §9 RD-L-21）」保留于此作历史记录，工单包 ⑨ 落定后 MainCamera 唯一假设解除）。

### 1.3 依赖上下
- **允许依赖**：模块内无（无内部出边拓扑层）；外部 ECS（单例集组件注册消费）、Math（Mat4/Rect）、Core（Handle/Result/span）；
- **禁止依赖**：split_L1 §5 统一禁令全集；RAHI/Asset 零依赖（纯类型+句柄表面）。

---

## 2. 对外公开 API 契约

> 线程标注（THR-R01 继承）：全部 **[Game]**（父详设 §2.1）；M3 前合并运行兼容（ARB-D08/RD-ARB-2）——本叶 [Game] 单模式无 [Render] 面，双模式切换对本叶零影响（兼容条件注记）。
> ABI 档位：Camera 类型/RegisterCamera 签名 **v1-frozen**（父详设 §2.7，不变）；激活相机集 API 为 **v1.4 新增面**（工单包 ⑨ ARB-D06 授权，增量新增不改写既有签名——API-R03 演进通道合规）；MainCameraHandle 原表述保留 v1.4 注记。

```
type Camera {                        // v1-frozen 唯一定义点 = 本叶契约头（camera_contract.h 面内），v1.4 不变
  fovYDeg, aspect, nearZ, farZ       // 近远裁剪=正值，右手系
  Mat4 worldMatrix
  viewport: Rect(u16); clearFlags: ClearFlags{Color, Depth}
}
fn RegisterCamera(World&, Entity, Camera) -> CameraHandle   // [Game]；相机为 ECS 单例集组件；
                                                            //  注册返回句柄（v1.4 语义不变）
—— 激活相机集 API（v1.4 新增，工单包 ⑨ RD-L-21 落定；激活集由 App/Editor 维护后注入）——
fn SetActiveCameras(span<CameraHandle>) -> Result<void>     // [Game]；激活相机集整体设置
                                                            //（句柄代际校验失败 → InvalidParam 拒绝）
fn GetActiveCameras() -> span<const CameraHandle>           // [Game]；激活集句柄快照
                                                            //（当帧同步点内有效，extract 逐帧消费）
fn MainCameraHandle() -> CameraHandle                        // [Game]；未设置 → Result NotFound
                                                            //  【v1.4 注记】原「MainCamera 唯一」表述保留历史：
                                                            //  本入口语义降为单相机便捷面（等价=激活集单元素
                                                            //  便捷读取），非唯一激活假设；NotFound 行为不变
```

**错误码归因**：NotFound（Core 通用段）——激活集为空/相机未设置；InvalidParam（Core 通用段）——SetActiveCameras 传入失效句柄；无 0x0006 自有错误码。

---

## 3. 数据模型与所有权、生命周期、指针/引用约束

- 相机数据本体驻 **ECS 组件**（单例集）；本叶维护句柄→实体映射表（代际句柄，悬亡实体 → 句柄失效）+ **激活集句柄表（v1.4：App/Editor 维护的激活集在本叶登记存续，Order 稳定——GetActiveCameras 快照序=设置序）**；
- 所有权：映射表/激活集登记归本叶（Tag=Renderer 常驻态）；Camera 值语义拷贝存表（不缓存组件内部指针）；激活集内句柄代际随实体销毁被动失效（ECS 域事件驱动）；
- **禁止持有**：ECS 组件内部指针（只存句柄+值拷贝）；跨帧 Raw Entity 指针；Math 矩阵派生缓存跨帧。

---

## 4. 关键时序流程

- **初始化**：组件注册（Camera 单例集）由 lifecycle 编排（本叶提供注册消费入口）；激活集初始为空（v1.4）；
- **每帧**：extract 消费 **GetActiveCameras 激活集快照**（激活集为空 → extract NotFound → 跳帧，v1.4）+ 各 Camera 参数（视锥派生上游化）；无自有每帧更新逻辑（被动数据面）；
- **异步**：无异步面；
- **销毁**：映射表/激活集登记随 Shutdown 清空（lifecycle 编排）；实体销毁 → 句柄代际失效（ECS 域事件驱动被动更新——激活集内失效句柄由 extract 消费侧剔除，v1.4）。

---

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 激活相机集为空/未设置（v1.4，原"主相机未设置"行随 RD-L-21 修订） | GetActiveCameras 空集 → extract NotFound 同路径 | 本帧跳过渲染（Game 逻辑照常）；编辑器面板告警（父详设 §5） |
| 激活集内相机实体销毁 | 句柄代际失效 → extract 消费侧剔除该 View + 计数（v1.4） | 全部失效 → 空集同路径 |
| SetActiveCameras 传入失效句柄 | Result InvalidParam 拒绝（整集原子设置，不部分生效） | 不崩溃 |
| 重复注册同实体 | 覆盖更新 + DEBUG 计数（设计默认，候选确认见 §9 RD-L-20） | 不崩溃 |
| 非法参数（负 nearZ 等） | Result InvalidParam（Core 通用段） | 拒绝注册 |

---

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算/指标 | 依据 |
|---|---|---|
| 注册/查询/激活集设置 | O(1)（哈希映射表）；GetActiveCameras O(激活集大小) 快照 | 最小职责块 |
| 压测 | 万级实体注册/销毁循环句柄代际不回绕（长期运行代际宽度校验）；多相机激活集（≥2）设置/读取往返回归（v1.4） | — |

无热点（父详设 §6 热点清单不含本叶）。**Profiler 打点注记**：无独立打点面（被动数据面）；若登记经 stats 叶供给面（低侵入一致性建议）。

---

## 7. 序列化/持久化规则

无自有持久化（注明项）：Camera 组件字段清单登记归 lifecycle 序列化钩子段（Scene schema 0x0003 域）；本叶零序列化面。

---

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | 注册→查询→extract 消费全链；参数往返一致（值语义拷贝）；激活集设置→快照读取→extract 消费全链（v1.4） |
| 边界 | 激活集为空 NotFound（v1.4）；未设置主相机 NotFound；nearZ/farZ 正值约束（右手系）；viewport 0 尺寸；fovYDeg 极值；单元素激活集（兼容原单相机语义） |
| 异常 | 激活集内相机实体销毁后代际失效剔除（v1.4）；SetActiveCameras 失效句柄整集拒绝（原子性断言）；主相机实体销毁后句柄失效；非法参数拒绝；重复注册覆盖+计数 |
| 并发 | [Game] 单线程断言（无 [Render] 面——RD-ARB-2 双模式对本叶零影响验证）；句柄代际并发失效安全；激活集快照当帧同步点内有效断言（v1.4） |

---

## 9. 待权衡候选方案清单（提交 guardian 收集为权衡工单）

> **决议状态注记（2026-11-28，工单包 ⑨ 落地）**：本叶 RD-L-21 已决议、RD-L-20 维持（见下表标注）；§9 保留条目仅作决策留档，不再作为开放权衡工单收集。

| # | 决策点 | 跨叶联动 | 说明 |
|---|---|---|---|
| RD-L-20 | 重复注册语义：覆盖更新+DEBUG 计数（当前基线）vs Result 报错拒绝 | **联动 extract**（消费端可见性）/ lifecycle | 需确认热重载场景语义（编辑器相机参数实时更新依赖覆盖路径）。**维持（工单包 ⑨ 决议未触碰本项，2026-11-28）**——覆盖更新+DEBUG 计数基线维持；热重载场景语义确认留作候选注记（推荐结论留档，可人工改判） |
| RD-L-21 | 多相机激活集语义：MainCamera 唯一（当前基线，v1-frozen）vs 激活相机数组（VR/分屏预留） | **联动 extract**（RenderView 单视口假设）/ fg_execute / common_types | 触碰 v1-frozen 面（RenderView 结构+Camera API）；M8+ 预留评估，M3 内维持唯一。**已决议（工单包 ⑨，路线①，2026-11-28，归档 LEAF-BATCH2-ARB6-10.md）**——激活相机集采纳：注册返回句柄、新增 SetActiveCameras/GetActiveCameras API（§2 v1.4 新增面），激活集由 App/Editor 维护；MainCamera 唯一表述改 v1.4 注记（§1.2/§2）；联动 extract RD-L-12（Result\<RenderViewSet\>）同批落定 |
