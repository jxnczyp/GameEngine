# RAHI-5 上传队列（upload）叶子详细设计

> 文档版本：v1.0　评审状态：**待 guardian 评审**
> 【已冻结落卷 2026-11-29】评审通过+工单清账完成，本详设为权威生效版本；此后修改须经 guardian 闸门
> 父详设：[rahi_module_detailed_design.md](../rahi_module_detailed_design.md) v1.1 —— 映射小节：§2.4、§3.1（上传批次）、§4.2（上传并行流）、§5（>16MB 行）、§6（吞吐预算与风险点②）、§8
> 拆分依据：[split_L1.md](split_L1.md) §3 RAHI-5　层内边集（权威）：{RAHI-5→RAHI-2, RAHI-5→RAHI-4}
> 行数预算：业务 C++ 预估 ~300 / 红线 500（超限裁剪预案：拆分与 staging 复用合并收拢，见 §1.4）
> 契约头：公共 ABI 唯一定义点 `src/rahi/rahi_abi.h`（v1-frozen 主体 + 绑定类组 v1-evolving 挂 R-ARB-3）；后端接缝 `src/rahi/rahi_backend.h`。本叶不重复定义任何公共 ABI 类型。
> 记法：A→B = A 依赖 B；本文全部 API 为签名级伪契约，零实现代码。

## 0. 评审记录与权衡工单候选

| 轮次 | 结论 | 意见摘要 |
|---|---|---|
| R0 | 待评审 | v1.0 提交 engine-architecture-guardian（R-ARB-5 叶内登记 / 取消判定窗口语义） |

权衡工单候选：TW-UPL-1 "未开始"取消判定的精确段位（联动 RAHI-4，见 §9 UPL-3）。

## 1. 模块定位与边界

### 1.1 单一职责
上传并行流独立管理：EnqueueUpload/CancelUpload、staging 分块与复用、16MB 拆分、代际票据（GPU-R05）、完成回调触发。

### 1.2 做 / 不做
- **做**：O(1) 入队；UploadTicket 代际语义；仅未开始批次可取消；单块 ≤16MB 超限拆分 + Warn（不可拆 → InvalidParam）；CPU staging 按块复用（**staging 内存 Tag=RAHI，R-ARB-6**；上传载荷 MemTag 遵循调用方——Asset 传 Tag=Asset）；Transfer CB 经 RAHI-4 面录制提交；与 Graphics semaphore 衔接（GPU-R02）；完成回调于 [Game] 提交点触发（只做状态翻转与计数，重活转 Job——GPU-R05；单次触发保证；执行上下文按 R-ARB-5 当前契约 [Game] 提交点登记）；错误码归因边界（执行失败 = 0x0003 段，**不抢注 Asset 段 0006 UploadFailed 语义**）；吞吐 ≥1GB/s 预算。
- **不做**：上传语义归因（Asset 回调包装层）；资源解码/格式转换（Asset）；行距对齐决策（能力值经 RAHI-1 下沉，执行经接缝）；拆分之外的 staging 策略决策（执行侧在 VK-6，决策侧在本叶）。

### 1.3 允许依赖 / 禁止依赖
- **允许**：RAHI-2（dst 句柄有效性校验）；RAHI-4（AcquireCmdBuffer/Submit 消费面）；模块级 Core（Job/内存原语）；Math；后端经接缝。
- **禁止**：Asset/Renderer/ECS/Scene/Physics/Editor/App 一切符号（**Asset 仅作为调用方存在于 DAG 边 Asset→RAHI，本叶禁反向调用 Asset**）；RAHI-1/3/6（禁越 RAHI-4 直取命令池与 fence）；`vk*`/`Vk*` 符号（DEP-R04）；回调内缓存 staging 指针（§3.3：回调即失权）；回调内长任务（重活转 Job）；Profiler 一切符号。

### 1.4 裁剪预案
预估 >470 行：16MB 拆分逻辑与 staging 块池复用合并为单一分块器收拢。叶内收拢，禁止叶间挪职责。

## 2. 对外公开 API 契约

> 线程标注：EnqueueUpload/CancelUpload `[Game]`（装配提交点）；回调 `[Game]` 提交点（R-ARB-5 当前契约登记）。
> ABI 档位：上传契约 v1-frozen（rahi_abi.h 唯一定义）；UploadDesc 可选字段 v1-evolving（只增）。

```
// —— rahi_abi.h 唯一定义点摘录（父详设 §2.4，本叶承接实现）——
type UploadDesc { dst: BufHandle|TexHandle; srcData: span<const u8>; mips?: 范围 }
type UploadTicket { u64 batchId }                       // 代际票据
fn EnqueueUpload(RhiDevice*, UploadDesc) -> UploadTicket // [Game]；O(1) 入队
fn CancelUpload(UploadTicket) -> bool                    // [Game]；仅未开始批次可取消
回调契约：批次完成 → 主线程提交点触发 onUploadComplete(ticket, Result)
  // 只做状态翻转与计数，重活转 Job（GPU-R05）；单块 ≤16MB，超限入队时拆分并告警
  // 单次触发保证；错误归因：RAHI 执行失败=0x0003 段；"资源装配层语义 UploadFailed"=Asset 0006
  //  由 Asset 回调包装层归因——RAHI 不抢注 Asset 错误语义
// —— 本叶 internal 消费面 ——
fn DstValidate(handle) -> bool                // RAHI-2 TryGet 消费（入队时校验）
fn TransferFace_Acquire/Submit                // RAHI-4 消费面（GPU-R02 衔接）
fn QueueDepth_Get() -> u32                    // RAHI-7 拉取（uploadQueueDepth）
```

- 返回/错误：InvalidParam（超限不可拆/dst 失效）；执行失败经回调 Result（0x0003 段）。
- 线程约束：入队/取消单 [Game]；TransferFace 提交经 RAHI-4（[Render] 面衔接，段位见 §9 UPL-3）。

## 3. 数据模型与所有权、生命周期、指针/引用约束

| 实体 | 说明 | 约束 |
|---|---|---|
| 上传批次 | `{分块链表(≤16MB/块), 目标句柄, 完成回调}` | 生命周期：入队→提交→回调→回收 |
| UploadTicket | 代际 {batchId}；取消窗口语义=§9 UPL-3 | 票据不复用（代际防重放） |
| staging 块池 | CPU 侧按块复用；64B 对齐（Core Arena） | **Tag=RAHI**（R-ARB-6 注记）；载荷 Tag 遵循调用方 |

- **所有权**：srcData 为调用方数据，入队时拷贝入分块（回调即与 staging 失权——§3.3）；dst 句柄为弱引用，销毁后批次执行前校验失效 → 取消 + 告警。
- **禁止持有**：回调内缓存 staging 指针；dst 后端实体指针（仅句柄）。

## 4. 关键时序流程

### 4.1 初始化
RAHI-1 钩子内：staging 块池构造（容量参数=§9 UPL-2）→ 票据代际器初始化。

### 4.2 上传并行流（父 §4.2）
```
[Game] EnqueueUpload：dst 校验（RAHI-2）→ >16MB 拆分（不可拆 → InvalidParam）→ 入队
→ [Game 提交点 / Render 适配段] TransferFace_Acquire → Copy 录制内容装配（行距能力值经 RAHI-1）
→ TransferFace_Submit → Graphics semaphore 衔接（GPU-R02）→ 接缝执行（GPU-R05）
→ 完成 → [Game 提交点] onUploadComplete(ticket, Result)（单次；状态翻转/计数，重活转 Job）
```

### 4.3 异步
上传为独立并行流：[Game] 装配 → Transfer 队列执行 → [Game] 提交点回调；不引入其他线程上下文（R-ARB-5 open，见 §9 UPL-1）。

### 4.4 销毁
钩子 teardown：取消全部未开始批次（回调 Cancelled）→ FlushIdle 后排空在途批次语义由编排层保证 → staging 块池销毁。

## 5. 异常失败路径、降级策略

| 失败场景 | 处理 | 降级/隔离 |
|---|---|---|
| 上传块 >16MB | 自动拆分 + Warn | 不失败；拆分不可行（mip 结构不允许）→ InvalidParam |
| 取消 | 仅未开始批次；已开始 → false | 窗口语义=§9 UPL-3 |
| 执行失败 | 回调 Result（0x0003 段） | 归因边界：不抢注 Asset 0006 |
| dst 句柄执行前失效 | 批次取消 + 告警（回调 Cancelled） | 不写悬亡句柄 |
| 回调尖峰（提交点集中触发） | 重活转 Job；计数监控 | ASSET-R06 1ms 预算联动（父 §6 风险点②） |

## 6. 性能预算、复杂度、热点、压测指标

| 项 | 预算 | 依据 |
|---|---|---|
| EnqueueUpload | O(1) | 父 §2.4 |
| 上传吞吐 | ≥1GB/s（设备本地，M1 基准） | GPU-R05 |
| staging 复用 | 命中率入观测（联动 RAHI-7 面板可见性决策） | — |

热点：分块拷贝、staging 块池取还、回调触发点。压测：1GB 数据集吞吐基准进回归；16MB 边界拆分正确性；回调单次触发验证。

## 7. 序列化/持久化规则
无持久化；上传批次为会话级运行时实体；票据不落盘。

## 8. 单元测试清单

| 类别 | 用例 |
|---|---|
| 正常 | Buffer/Texture 上传全链路；完成回调单次触发；Ticket 代际递增 |
| 边界 | 恰 16MB / 16MB+1 拆分；staging 块池满载复用；mips 范围部分上传 |
| 异常 | 不可拆超限 → InvalidParam；取消未开始/已开始两态；执行失败回调归因（0x0003 vs Asset 0006 边界用例）；dst 中途销毁 |
| 并发 | 入队与 [Render] 提交段并行无竞态；回调期间二次入队 |
| 合规 | vk 符号零扫描；回调内无长任务打点（GPU-R05）；staging Tag=RAHI 抽查；Asset 反向调用零扫描 |

## 9. 待权衡候选方案清单（新遗留决策点，提交 guardian）

| # | 决策点 | 关联 | 说明 |
|---|---|---|---|
| UPL-1 | **R-ARB-5 叶内登记（open，不预设结论）**：完成回调执行上下文（当前契约 [Game] 提交点）是否允许 [Any] | 跨叶联动：ASSET-R06 1ms 预算、物理写回命令共用提交点排队顺序 | 父详设 §9 R-ARB-5 延续；本叶仅登记契约现状 |
| UPL-2 | staging 块池容量/水位参数（与吞吐预算的平衡） | 跨叶联动：VK-6 执行侧（VKU-1 参数对齐） | 叶内参数，两侧须单一定义源 |
| UPL-3 | "未开始"取消判定的精确段位：入队→拆分→录制→提交四段中以哪段起点为界 | 跨叶联动：RAHI-4（TransferFace 提交时点） | TW-UPL-1 权衡工单 |
| UPL-4 | 拆分粒度：固定 16MB vs 按目标结构（mip 链）自适应 | 叶内；联动 RAHI-2 对齐约束 | 不预设结论 |
