// =============================================================================
// App 公共头 config_source.hpp：配置源（APP-2 叶）——命令行 + 打包清单归并入口
// 详设路径：docs/app/config_source_detailed_design.md（v1.0，已冻结落卷 2026-11-29）
// 契约锚点：详设 §2（对外公开 API 契约全组）/ §3（数据模型：所有权/悬垂禁令）/
//           §4（归并时序 ①清单→②命令行→③默认回填→④初检→⑤冻结封装）/
//           §5（异常失败路径表）/ §7（序列化：本叶即清单读取面，无自有持久化
//           格式）/ §8（单元测试清单）
// 依赖：app/engine_config.h（EngineConfig 唯一定义点）+ Core 公共头（base_types
//       Result/LogLevel/ErrorCode；DEP-R01 合法边 App→Core）；除 Core 外一切
//       模块符号禁用（详设 §1.3 禁止调用清单——纯输入侧，无 App 内出边）
// 错误码：复用 Core 通用段 0x0001（详设 §2 归因——InvalidParam/NotFound）；
//       未知键不是错误（Result 成功 + 告警计数递增）。Malformed 无 Core 独立
//       登记码，按 binser BS-1 先例以 0x0001'0002 承载、日志上下文区分
//       （口径登记见交付报告，提请 guardian 裁定是否申请新码——禁私增）
// 线程：全组 [装配前主线程]（EngineMain 之前的单线程窗口）；BuildEngineConfig
//       重入/并发调用 = 返回失败（详设 §8 并发用例，仅成功构建占坑）
// 清单格式：v1 行式 key=value 为本叶实现内约定（schema 权威归打包工具链，
//       AP-ARB-3，详设 §1.2/§7——引擎 ABI 不承诺清单格式）
// =============================================================================

#pragma once

#include "app/engine_config.h"

#include "core/base_types.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace engine::app {

// ---- 错误码（Core 通用段 0x0001 复用镜像；asset_errors.h 前缀名承载先例）------
// 禁私增段/码（engine_rules error_segments；申请记法见交付报告口径登记）。
inline constexpr core::ErrorCode kErrorAppInvalidParam = 0x0001'0002;  // 初检非法值 / 清单损坏承载（binser BS-1 先例）
inline constexpr core::ErrorCode kErrorAppNotFound = 0x0001'0005;      // 清单路径不存在（Build 期软降级承接）
inline constexpr core::ErrorCode kErrorAppAlreadyExists = 0x0001'0006; // 重复构建拒绝（§8 重入/并发 = 失败）

// ---- ManifestValues：LoadManifest 返回值（五键白名单最小面，详设 §2）----------
// has* = 键存在标记（缺席键不参与归并覆盖）；字符串自持有（详设 §3 悬垂禁令）。
struct ManifestValues {
    std::vector<std::string> assetRoots; // assetRoots 键（逗号分隔 token；重复行追加）
    bool hasWorkerCount = false;
    core::u32 workerCount = 0;                 // hasWorkerCount 时有效
    bool hasEditorEnabled = false;
    bool editorEnabled = false;
    bool hasLogLevel = false;
    core::LogLevel logLevel = core::LogLevel::Info;
    bool hasWatchdogTimeouts = false;
    double watchdogTimeoutSeconds = 0.0; // hasWatchdogTimeouts 时有效
    core::u32 unknownKeyCount = 0;             // schema 外键告警计数（忽略不失败，详设 §2/§5）
    core::u32 duplicateKeyCount = 0;           // 重复键 last-wins 告警计数（详设 §5）
    std::vector<std::string> unknownKeys; // 未知键去重名单（日志承载，不透传 EngineConfig）
};

// ---- CmdOverrides：ParseCommandLine 返回值（internal 面，无兼容承诺，详设 §7）--
// 命令行约定 v1：--key=value 形式；重复键 last-wins；无法识别 = 忽略 + 告警计数。
struct CmdOverrides {
    std::vector<std::string> assetRoots; // assetRoot/assetRoots 键（非空 = 整组覆盖清单值）
    bool hasWorkerCount = false;
    core::u32 workerCount = 0;
    bool hasIoThreadQuota = false;
    core::u32 ioThreadQuota = 0;
    bool hasEditorEnabled = false;
    bool editorEnabled = false;
    bool hasLogLevel = false;
    core::LogLevel logLevel = core::LogLevel::Info;
    bool hasGameModulePath = false;
    std::string gameModulePath;
    bool hasWindowWidth = false;
    core::u32 windowWidth = 0;
    bool hasWindowHeight = false;
    core::u32 windowHeight = 0;
    bool hasWindowTitle = false;
    std::string windowTitle;
    core::u32 unknownArgCount = 0;             // 无法识别参数告警计数（宽容解析，详设 §5）
    core::u32 invalidValueCount = 0;           // 已知键值不可解析 → 忽略覆盖 + 告警（实现口径，详设 §5 告警面）
    core::u32 duplicateKeyCount = 0;           // 重复键 last-wins 告警计数（详设 §5）
    std::vector<std::string> unknownArgs; // 去重名单（日志承载）
};

// ---- 对外 API（全组 [装配前主线程]；Result 显式成功/失败终态，API-R04）--------

// 归并入口（APP-1 主用；APP-3 保留重试路径调用——仅成功构建占坑，失败可重入）：
//   ① LoadManifest（manifestPath 非空时）→ ② ParseCommandLine 覆盖 →
//   ③ 默认值回填 → ④ 合法性初检 → ⑤ 冻结封装返回。
// 归并规则 v1-frozen：清单为底、命令行覆盖、默认值兜底；重复键 last-wins。
// manifestPath 为空 = 无清单输入（纯默认 + 命令行构建）。
// 初检项（详设 §4 步骤④）：workerCount>0 / ioThreadQuota≥0（core::u32 值域恒成立）/
//   assetRoots 非空可解析路径 / logLevel 枚举合法（解析期封死越界）。
[[nodiscard]] core::Result<EngineConfig> BuildEngineConfig(
    std::span<const std::string_view> platformRawArgs,
    std::string_view manifestPath = {});

// 清单读取（最小面：五键白名单 assetRoots/workerCount/editorEnabled/logLevel/
// watchdogTimeouts；返回值含 unknownKeyCount 告警计数，详设 §2）。
// 缺失 → kErrorAppNotFound（Build 期软降级承接）；损坏/非法值 → kErrorAppInvalidParam。
[[nodiscard]] core::Result<ManifestValues> LoadManifest(std::string_view manifestPath);

// 命令行解析（internal；无兼容承诺，详设 §7。恒成功返回——无法识别/不可解析值
// 均走告警计数面，不失败）。
[[nodiscard]] core::Result<CmdOverrides> ParseCommandLine(
    std::span<const std::string_view> args);

} // namespace engine::app
