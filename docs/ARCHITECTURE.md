## 自动化流水线规约
1. 流水线由 engine-orchestrator 统一调度，严格串行闸门，禁止跳阶段、并行跨阶段。
2. 所有模块必须依次经过：outline → 逐层拆分评审 → 叶子精细设计 → 架构收口评审 → 按需UE对标 →（冲突则人工仲裁）→ 编码 → 单元测试 → 全局集成校验 → 归档完成。
3. 仅当 ue-arch-reference 判定【架构冲突】时，流水线暂停进入 waiting-arbitration，等待人工决议；其余权衡点兼容UE方案自动放行。
4. 叶子模块预估代码上限500行；强耦合无法拆分的，必须走仲裁豁免。
5. 未冻结的叶子模块，禁止启动 module-implementer 编码。
6. 所有仲裁决议必须归档至 docs/arbitration_records/，knowledge-archiver 检索历史决议，避免重复仲裁。
7. 全局依赖遵循 global_deps.md DAG，任何阶段发现循环依赖直接驳回。
