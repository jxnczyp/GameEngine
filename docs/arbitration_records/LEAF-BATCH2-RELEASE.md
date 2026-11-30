# LEAF-BATCH2-RELEASE · 批次 2 叶子评审放行归档（63 叶全通过 + 16 单对标放行推荐结论）

> 归档性质：叶子评审放行归档 + ue-arch-reference 对标放行（非人工仲裁）。本文件仅为归档，不改 ARCHITECTURE.md 与业务设计文档（由人或对应设计 Agent 修改）。
> 推荐结论来自 guardian 分流报告（.codebuddy/tmp/batch2_guardian_report.md），本文件按原文照实转录，不做二次判断。

## 批次信息

| 项 | 内容 |
|---|---|
| 批次范围 | 批次 2 叶子评审 |
| 评审结果 | 63 叶全部通过 |
| 对标放行 | 16 单（见下表） |
| 待人工 | 5 工单包：BT-3 / TW-VKD / RD-L-04+09 / RD-L-12+21 / W-2 |
| 状态 | 【对标放行·推荐结论留档，待人工最终确认/可改判】 |

## UE 对标放行 16 单推荐结论（逐单一行）

| # | 单号 / 推荐结论 |
|---|---|
| ② | MEM-3+DG-5：推 B 预扣固化 |
| ③ | CTR-3+CHN-3：默认拒绝 + 显式覆盖 |
| ④ | CHN-2：推 B condition_variable（A 违 DEP-R03，永久排除） |
| ⑤ | EB-1：删 payloadSize + Event ABI 冻结 |
| ⑥ | JB-6+RT-4+C-ARB-3：UE 方向收紧 |
| ⑦ | W1：维持 undo 日志默认 |
| ⑧ | W2：SystemDecl 权威源 |
| ⑨ | W5：维持 v1 禁手动 flush |
| ⑪ | R-1：文字修正批处理 |
| ⑫ | W-3：JobSystem 单条目登记 |
| ⑬ | S-5b-ARB-4：共享分发器禁反向出边 |
| ⑭ | RD-L-01：v1 冻结单 QueueType |
| ⑯ | RD-L-06：批量屏障 API 确认 |
| ⑰ | RD-L-10：M3 固定终点 |
| ⑲ | WR-1/T-1：暂缓类放行 |
| ㉑ | ST-1：锁内一致快照 |

## 待人工工单包（5 个，未放行）

BT-3 / TW-VKD / RD-L-04+09 / RD-L-12+21 / W-2 —— 决议来源=待人工输入。

## 复用说明

后续收口 Agent 遇到同类权衡时，可检索本文件与 BATCH2-REF-20261128.md 等历史仲裁记录，复用上述 16 单推荐结论，避免重复对标 UE、重复人工仲裁。人工可改判：任何一单经人工最终确认或改判后，由 knowledge-archiver 在 changelog.md 追加决议来源=人工输入 的记录。
