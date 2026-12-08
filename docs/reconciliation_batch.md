# 跨簇对账批工单清单

> 编码期收官（27/27 簇 tested）+ 集成审计（int-audit-r1，2026-12-03）后统一执行面。
> 登记处分散于各 TU 头注/记忆的项在此集中登记状态，执行完成逐项打钩。

## A. 已完成（2026-12-03 直修波次）

- [x] **G1-a** rahi 簇 SKIP×NOEX 守卫——22 点 `__cpp_exceptions` 守卫（test_framesync 1/test_command 11/test_upload 10，mainloop 先例同族）+ test_device 2 点 FAIL 降级口径（防御占位语义，int-audit-r1 细化建议采信）；rahi 十一叶 fast 回归全绿
- [x] **G1-b 连带** gate.py TU 文件级去重直修（叶间 impl_extra 交叉 duplicate symbols）+ rahi/device、rahi/null_backend impl_extra 增补（glob 不匹配 vk_/null_ 前缀后端 TU + rahi 层公共 API 互调级联——G1 复验暴露，leaf_graph 注记登记）
- [x] **G2** test_assembler.cpp child 档 4 点裸 SKIP() 守卫（`__cpp_exceptions` else 早退降级；三态复验全绿 295 断言）

## B. 进行中（派发在飞）

- [ ] **① test_facade.cpp 替身段撤除（集成期必办优先）**——替身③④与 facade.hpp:132-148 真模板同签名 ODR 冲突实证；派发 = tw-rec-scene-facade；登记处 test_facade.cpp:28/:103-105
- [ ] **② asset.h 双头聚合 + F-S1 ResidencyStats 迁移**——派发 = impl-rec-asset-headers（择型理由 + 消费点改引清单交付后 guardian 背书）；登记处 asset.h:5-8/facade.hpp:10-13/eviction.hpp:13

## C. 待执行（工单化，待派发或随波次）

- [ ] **G3 HasPublishedFailure 提案登记锚**——src/asset/registry.cpp 或 registry.hpp 头注落 R-S6/AS-11 波次提案锚（全仓零登记处，唯一孤儿项）
- [ ] **G4 观测项 4 条落点**——profiler/ECS/Asset/Temp 恒量残留（assembler 测试期发现，原登记在会话侧）：归属裁定随簇审计或 gate 观测清单（本文件即为登记处之一）
- [ ] **G5 0x0001'0008 Busy 具名宿主**——src/profiler/export_chain.cpp:37（kIoSubmitPending）与 src/core/platform/io_channel.cpp:51（kErrChannelBusy）同值双字面量；裁定 = Core 通用段具名宿主增补（建议 core 公开错误码头），v1 双字面量容忍维持；guardian 闸门项
- [ ] **口径-2 回滚删除原语**——importers.cpp:18-20 申请 platform 增补 DeleteFileBlocking（guardian 闸门项，平台增补波次）
- [ ] **PE-1 EnqueuePlatformLifecycleEvent**——Core 无承载符号，v1 零调用点合法；Core 增补 + main_ios/android 转发点随 APP-1-T2/M7 波次；登记处 test_platform_entry.cpp:25 + main_ios/android 头注
- [ ] **eventbus 按名 EventId accessor**——eventbus.hpp:33-66 仅 RegisterEvent 顺序分配；登记处 mainloop_driver.cpp:49-53（缺陷候选⑤）；Core 增补波次
- [ ] **APP-3 插件回调槽位**——AppRuntimeState v1-evolving 只增（缺陷候选⑥）；随 APP-3 波次落位，同批接入：16ms 回调预算打点（A 裁定收窄面）+ RunMainLoop 消费面退役 + detail::BindPluginFrameStep 叶内接缝退役（mainloop_driver.hpp:16-26/56-63）
- [ ] **AS-9 vCurrent≥3 多级链补测**——DEF-M1 候选（tw-asset-migrator 待命口径，TU harness 直接续用）

## D. 详设勘误批（文档面，主会话直修）

- [x] app §8「1000 次冷启」进程语义重释——assembler.cpp:343-347 头注 + DEF-3 裁定 B 全文（tests/app/test_assembler.cpp 头注）
- [x] app §8 16ms 合规行收窄——mainloop_driver.cpp S3 用例 + 头注
- [x] platform_entry include 白名单——test_platform_entry.cpp:257-271 机读面 + platform_entry.hpp:9-11 注记
- [x] SF-2 stub S-4——test_facade.cpp:28/:103-105（随 ① 执行时收口）

## E. 观测项（G4 材料汇编）

| 残留面 | 发现处 | 归属建议 |
|---|---|---|
| profiler 恒量残留 | tests/app/test_assembler.cpp 观测项 | profiler 簇审计 |
| ECS 恒量残留 | 同上 | ecs 域审计 |
| Asset 恒量残留 | 同上 | asset 簇审计 |
| Temp Tag 残留 | 同上 | core/memory 审计 |
