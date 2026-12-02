// =============================================================================
// App 契约头 engine_config.h：EngineConfig 类型全文唯一定义点（APP-2 config_source 叶）
// 详设路径：docs/app/config_source_detailed_design.md（v1.0，已冻结落卷 2026-11-29）
// 契约锚点：父详设 docs/app_module_detailed_design.md §2（type EngineConfig）、
//           §3（自有状态第一条：装配期开始后 EngineConfig 冻结只读）、§7、§8；
//           split_L1 v1.1 补正记录第 5 条（本头 = EngineConfig 全文唯一定义点，
//           APP-3/APP-4 仅消费；任何叶子/模块级头禁止重复定义——§8 全仓扫描为零）
// ABI 档位：字段 v1-evolving（父详设 §2 口径，只增通道随平台/阶段演进）；
//           解析行为 v1-frozen（last-wins 归并规则、未知键忽略语义）；
//           构建返回后冻结只读（const 语义生效点 = BuildEngineConfig 返回）
// 依赖：仅 Core 公共头（base_types/runtime；DEP-R01 合法边 App→Core）；
//       DEP-R12：本头物理落于 include/，仅以 "core/..." 公共头形式引用
// 线程：全部字段 [装配前主线程] 写入（EngineMain 之前的单线程窗口）；装配期起
//       只读；EngineConfig 构建临时上下文随构建返回回收（详设 §3）
// 先例注记（2026-12-02 主会话注入，头注沉淀）：
//   - 字符串所有权 = 自持有 std::string——结构上消除"指向清单临时解析缓冲的
//     悬垂引用"（详设 §3 禁令；与 platform.hpp WatchEvent::path 公共头
//     std::string 承载先例同构）；
//   - windowDesc 取叶内具象化 WindowConfig（title 自持有）而非借用型
//     core::platform::WindowDesc（其 string_view title 在值拷贝/移动下悬垂，
//     落详设 §3 禁令面）；APP-3 装配期转换为平台 WindowDesc 消费；
//   - LP-S12 先例（Start 前可达路径禁直用生命周期注入指针）：本类型纯值聚合，
//     零注入指针，天然合规；
//   - 终态去重 = 状态字 + 发布账双读先例不适用本叶（一次性构建，无发布面）；
//     重入拒绝经 BuiltFlag 状态字承接（见 config_source.cpp，§8 并发用例）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "core/runtime.hpp"

#include <string>
#include <vector>

namespace engine::app {

// ---- 窗口装配参数（详设计法 windowDesc 字段的叶内具象化；v1-evolving）--------
// title 自持有（消除借用悬垂面）；APP-3 装配期转 core::platform::WindowDesc。
struct WindowConfig {
    core::u32 width = 1280;    // 内置默认对齐 core::platform::WindowDesc（1280x720）
    core::u32 height = 720;
    std::string title;   // 空 = 平台缺省标题
};

// ---- 关停监督超时组（详设计法 watchdogTimeouts 字段；v1-evolving）------------
struct WatchdogTimeouts {
    // THR-R08：各关停步骤共享 5 秒单调时钟截止时间（App 四段关停状态机口径）。
    double shutdownStepSeconds = 5.0;
};

// ---- EngineConfig（v1-evolving 字段；构建返回后冻结只读）---------------------
// 所有权链 = config_source 构建 → 调用方（APP-1/APP-3）持有并冻结；本叶返回后
// 不留存任何内部引用（详设 §3）。值语义自持有（成员全为值类型/自持有字符串）。
struct EngineConfig {
    WindowConfig windowDesc;               // 窗口装配参数（内置默认 1280x720）
    core::u32 workerCount = 1;                   // Job worker 数（默认对齐 core::EngineConfig）
    core::u32 ioThreadQuota = 0;                 // IO 线程配额（C-ARB-6 透传语义，Core 不感知下游）
    core::ArenaSizes arenaSizes;           // 各线程 FrameArena 容量（Core 权威类型，runtime 叶）
    bool editorEnabled = false;            // 编辑器装配开关（失败降级处置归 APP-3 阶段 4 分流）
    std::string gameModulePath;            // 游戏插件路径；空 = 缺省 → APP-3 静态注册表默认项
    core::LogLevel logLevel = core::LogLevel::Info; // 日志后端最低级别
    std::vector<std::string> assetRoots;   // 资产根集（缺省 = core::Paths::AssetsRoot()）
    WatchdogTimeouts watchdogTimeouts;     // 关停监督超时组
};

} // namespace engine::app
