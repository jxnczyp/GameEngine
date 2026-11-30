# 全局模块DAG依赖表
维护：engine-architecture-guardian
2026-11-28 本次同步由 module-designer 代写、guardian 复核（guardian 红线不直接改文件）
版本：v1.5（2026-11-29 架构收口修订：新增维护源口径头注——机读唯一事实源 = rules/engine_rules.yaml dag_edges/banned_edges/allowed_dirs/build_profiles，本文件为文档镜像，须与 YAML 及 docs/01_modules_dag.md §3.1 同一提交内同步，M0 起三方一致性对账；v1.4 = 2026-11-29 NW-ARB-9 确认登记回填：app 行增补 network——App→Network 上行消费边 [AUTO]，归档 NW-ARB-9.md；v1.3 = 2026-11-28，对齐宪法 v1.3 与 docs/01_modules_dag.md §3.1 当前边集；旧名 resource→asset、render→renderer 已全量映射；2026-11-28 新增 9 个一级顶层模块全量登记，含业务→Profiler 13 条显式允许边）
**维护源口径（2026-11-29 架构收口修订登记）**：本表与 01 §3.1 均为 rules/engine_rules.yaml 的文档镜像；边集变更流程 = 先改 YAML（机读事实源）→ 同提交内同步本表与 01 §3.1；裁剪构建（GE_WITH_EDITOR=OFF）下 App→Editor 边不存在（build_profiles 口径）。
规则：单向依赖，禁止环；只能依赖上游，不能反向依赖
格式：模块名 → [依赖模块列表]

## 运行时模块
core: []
math: []
profiler: [core]
rahi: [core, math, profiler]
ecs: [core, math, profiler]
asset: [rahi, core, math, profiler]
input: [core]
renderer: [rahi, asset, ecs, core, math, profiler]
physics: [ecs, asset, core, math, profiler]
scene: [ecs, asset, core, math, profiler]
animation: [core, math, asset, ecs, profiler]
audio: [core, asset, profiler]
ui: [core, math, asset, ecs, profiler]
network: [core, profiler]
navigation: [core, math, asset, profiler]
localization: [core, asset, profiler]
streaming: [core, asset, profiler]
app: [editor, renderer, physics, scene, animation, input, audio, ui, network, profiler, asset, ecs, rahi, core, math]
  # ↑ 2026-11-29 增补 network：App→Network 上行消费边 [AUTO]，依据 NW-ARB-9 确认登记
  #   （2026-11-29，归档 NW-ARB-9.md；与 docs/01_modules_dag.md §3.1、rules/engine_rules.yaml
  #   dag_edges 三处权威源同步回填）

## 编辑器模块（editor 不能被运行时依赖）
editor: [renderer, physics, scene, animation, input, profiler, asset, ecs, core, math]

## 禁止依赖清单
- core/math 禁止依赖任何上层模块（宪法 DEP-R01/R02）
- 运行时模块禁止依赖 editor
- 叶子子模块依赖必须落在父模块允许依赖集合内
- DEP-R10（2026-11-28 人工规则逐字登记）：network 不允许直接依赖 ecs、scene；网络到实体的映射必须通过上层 App/Scene 的适配层转发（引擎不做内置网络快照/自动复制）
- DEP-R11（2026-11-28 人工规则逐字登记）：audio、navigation、localization 不能反向依赖 scene/renderer
- DEP-R11（2026-11-28 人工规则逐字登记）：profiler 是低侵入观测模块，所有模块可选依赖 profiler，profiler 不依赖任何业务模块
- 人工规则 4（2026-11-28 逐字登记，行为边界，非纯边禁令）：streaming 仅负责资源流式加载，不介入渲染、动画播放逻辑
