// =============================================================================
// App config_source 实现：命令行 + 打包清单 → EngineConfig 归并（APP-2 叶）
// 详设路径：docs/app/config_source_detailed_design.md（v1.0，已冻结落卷 2026-11-29）
// 归并规则 v1-frozen（详设 §2/§4）：清单为底 → 命令行覆盖 → 默认值兜底；
//   重复键 last-wins；schema 外未知键 = 忽略 + 告警计数 + 去重名单（不失败、
//   不透传、不缓存）；清单缺失 = 软降级（内置默认兜底构建成功，详设 §5）；
//   清单损坏/非法值 = 失败直通（APP-3 路由 ExitCode=3）。
// 上游消费：仅 Core（FileSystem 阻塞读 / Paths / 日志面 / Result——详设 §1.3
//   禁止调用清单：除 Core 外一切模块符号）。
// THR-R04 接缝：装配前主线程读清单经 platform_detail::MarkCurrentThreadAsIO()
//   登记后走阻塞读原语（asset importers/load_pipeline 装配期阻塞读同构先例，
//   platform §2.9 internal 面）。
// 所有权（详设 §3）：ManifestValues/CmdOverrides 字符串自持有；EngineConfig
//   所有权链 = 本叶构建 → 调用方持有并冻结；清单临时缓冲（OwnedBuffer，析构
//   统一 MemFree 归还，Tag=Temp）在返回前消亡，零内部引用留存。
// 主会话注入沉淀（2026-12-02）：
//   - 终态去重先例（状态字 + 发布账双读）不适用本叶（一次性构建无发布面）；
//     重入拒绝经 BuildClaimFlag 三态状态字承接（CAS Idle→Building 原子认领，
//     失败 RAII 回 Idle——APP-3 重试路径可重入；tw 缺陷回传 2026-12-02 修复）；
//   - 静态析构序先例（bus 类静态先于排空析构面）：本叶零静态析构面——唯一
//     静态态为 function-local 惰性 atomic（magic static，无 bus/排空耦合）；
//   - 未知键告警粒度取 APP-2-T1 方案 A（汇总一条：计数 + 去重名单）。
// =============================================================================

#include "app/config_source.hpp"

#include "core/platform.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace engine::app {
namespace {

// ---- internal：构建认领三态（§8 并发用例：重入/并发 = 失败，恰一成功）----------
// Idle=0 / Building=1 / Built=2；入口 compare_exchange(Idle→Building) 原子认领，
// 消除 check-then-act TOCTOU 窗口（tw-app-config-source 缺陷回传 2026-12-02：
// bool 双读双写横跨全程可双成功占坑——三态 CAS 修复，保「失败可重入」契约）。
// 仅成功构建置 Built：构建者失败路径经 ClaimGuard RAII 回 Idle（APP-3 重试路径
// 可重入）；并发进入者 CAS 失败立即 AlreadyExists 拒绝（STRESS_FULL 8/64 线程
// 恰一成功用例口径）。function-local 惰性单例：规避静态初始化序/静态析构序耦合。
enum BuildClaimState : int {
    kClaimIdle = 0,     // 无构建进行，允许认领
    kClaimBuilding = 1, // 构建进行中（并发进入者拒绝）
    kClaimBuilt = 2,    // 构建已成功（重入拒绝）
};

std::atomic<int>& BuildClaimFlag() {
    static std::atomic<int> flag{kClaimIdle};
    return flag;
}

constexpr core::u64 kManifestMaxBytes = core::u64{1} << 20; // 清单 1MB 上限（详设 §6 压测口径）

constexpr const char* kLogChannel = "app.config";

// ---- 解析原语（internal；O(参数数 + 清单键数)，无嵌套解析、无递归，详设 §6）----

std::string_view Trim(std::string_view s) noexcept {
    while (!s.empty() &&
           (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) {
        s.remove_prefix(1);
    }
    while (!s.empty() &&
           (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1);
    }
    return s;
}

bool EqualsIgnoreCase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool ParseU32(std::string_view text, core::u32* out) noexcept {
    if (text.empty()) {
        return false;
    }
    core::u64 acc = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return false;
        }
        acc = acc * 10 + static_cast<core::u64>(c - '0');
        if (acc > 0xFFFFFFFFull) {
            return false;
        }
    }
    *out = static_cast<core::u32>(acc);
    return true;
}

// 布尔键写法变体（详设 §8 边界用例：true/false/1/0，大小写不敏感）。
bool ParseBool(std::string_view text, bool* out) noexcept {
    if (EqualsIgnoreCase(text, "true") || text == "1") {
        *out = true;
        return true;
    }
    if (EqualsIgnoreCase(text, "false") || text == "0") {
        *out = false;
        return true;
    }
    return false;
}

// 秒值解析（strtod + 终点全量校验；须 NUL 终止承载故限长 64）。
bool ParseSeconds(std::string_view text, double* out) noexcept {
    if (text.empty() || text.size() >= 64) {
        return false;
    }
    char buf[64];
    std::memcpy(buf, text.data(), text.size());
    buf[text.size()] = '\0';
    char* end = nullptr;
    const double v = std::strtod(buf, &end);
    if (end != buf + text.size()) {
        return false;
    }
    *out = v;
    return true;
}

// logLevel 枚举解析（越界在此封死——详设 §4 步骤④「logLevel 枚举合法」）。
bool ParseLogLevel(std::string_view text, core::LogLevel* out) noexcept {
    if (EqualsIgnoreCase(text, "trace")) { *out = core::LogLevel::Trace; return true; }
    if (EqualsIgnoreCase(text, "debug")) { *out = core::LogLevel::Debug; return true; }
    if (EqualsIgnoreCase(text, "info"))  { *out = core::LogLevel::Info;  return true; }
    if (EqualsIgnoreCase(text, "warn"))  { *out = core::LogLevel::Warn;  return true; }
    if (EqualsIgnoreCase(text, "error")) { *out = core::LogLevel::Error; return true; }
    if (EqualsIgnoreCase(text, "fatal")) { *out = core::LogLevel::Fatal; return true; }
    return false;
}

// 名单去重登记（键量级小，线性扫描；名单仅日志承载，不透传 EngineConfig）。
void AddDedup(std::vector<std::string>* list, std::string_view name) {
    const std::string key(name);
    if (std::find(list->begin(), list->end(), key) == list->end()) {
        list->push_back(key);
    }
}

// 逗号分隔 token 追加（assetRoots 值承载；空 token 忽略——初检在 Build 步骤④）。
void AppendSplitTokens(std::vector<std::string>* roots, std::string_view value) {
    size_t start = 0;
    while (start < value.size()) {
        const size_t comma = value.find(',', start);
        const size_t end = (comma == std::string_view::npos) ? value.size() : comma;
        const std::string_view token = Trim(value.substr(start, end - start));
        if (!token.empty()) {
            roots->emplace_back(token);
        }
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1;
    }
}

// ---- 行式清单解析（v1 实现内约定：key=value 行，'#' 注释行；schema 权威归
// 打包工具链，AP-ARB-3——五键白名单外 = 忽略 + 计数 + 去重名单，详设 §2/§5）----
core::Result<ManifestValues> ParseManifestText(std::string_view text) {
    ManifestValues out;
    core::u32 line_no = 0;
    size_t start = 0;
    while (start < text.size()) {
        const size_t eol = text.find('\n', start);
        const size_t end = (eol == std::string_view::npos) ? text.size() : eol;
        const std::string_view line = Trim(text.substr(start, end - start));
        start = (eol == std::string_view::npos) ? text.size() : eol + 1;
        ++line_no;
        if (line.empty() || line.front() == '#') {
            continue; // 空行/注释行
        }
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            // 清单格式损坏（Malformed 无 Core 独立登记码 → 0x0001'0002 承载，
            // binser BS-1 先例；日志上下文区分——口径登记见交付报告）
            return core::MakeErr<ManifestValues>(
                kErrorAppInvalidParam,
                std::format("清单格式损坏（Malformed）：行 {} 缺 '='", line_no));
        }
        const std::string_view key = Trim(line.substr(0, eq));
        const std::string_view value = Trim(line.substr(eq + 1));
        if (key == "assetRoots") {
            AppendSplitTokens(&out.assetRoots, value); // 重复行追加（列表键非 last-wins）
        } else if (key == "workerCount") {
            if (out.hasWorkerCount) {
                ++out.duplicateKeyCount;
            }
            if (!ParseU32(value, &out.workerCount)) {
                return core::MakeErr<ManifestValues>(
                    kErrorAppInvalidParam,
                    std::format("清单非法值：workerCount 不可解析（行 {}）", line_no));
            }
            out.hasWorkerCount = true;
        } else if (key == "editorEnabled") {
            if (out.hasEditorEnabled) {
                ++out.duplicateKeyCount;
            }
            if (!ParseBool(value, &out.editorEnabled)) {
                return core::MakeErr<ManifestValues>(
                    kErrorAppInvalidParam,
                    std::format("清单非法值：editorEnabled 不可解析（行 {}）", line_no));
            }
            out.hasEditorEnabled = true;
        } else if (key == "logLevel") {
            if (out.hasLogLevel) {
                ++out.duplicateKeyCount;
            }
            if (!ParseLogLevel(value, &out.logLevel)) {
                return core::MakeErr<ManifestValues>(
                    kErrorAppInvalidParam,
                    std::format("清单非法值：logLevel 枚举越界（行 {}）", line_no));
            }
            out.hasLogLevel = true;
        } else if (key == "watchdogTimeouts") {
            if (out.hasWatchdogTimeouts) {
                ++out.duplicateKeyCount;
            }
            if (!ParseSeconds(value, &out.watchdogTimeoutSeconds)) {
                return core::MakeErr<ManifestValues>(
                    kErrorAppInvalidParam,
                    std::format("清单非法值：watchdogTimeouts 不可解析（行 {}）", line_no));
            }
            out.hasWatchdogTimeouts = true;
        } else {
            // schema 外未知键 = 忽略 + 计数 + 去重名单（不失败、不透传、不缓存）
            ++out.unknownKeyCount;
            AddDedup(&out.unknownKeys, key);
        }
    }
    return core::MakeOk(std::move(out));
}

} // namespace

// ---- LoadManifest（详设 §2：五键白名单最小面 + unknownKeyCount 告警计数）------
core::Result<ManifestValues> LoadManifest(std::string_view manifestPath) {
    if (manifestPath.empty()) {
        return core::MakeErr<ManifestValues>(kErrorAppInvalidParam,
                                             "LoadManifest：manifestPath 为空");
    }
    // THR-R04 接缝：装配前主线程登记 IO 线程身份后走阻塞读原语（platform §2.9
    // internal 面；asset importers/load_pipeline 装配期阻塞读同构先例）。
    core::platform_detail::MarkCurrentThreadAsIO();
    core::Result<core::OwnedBuffer> file =
        core::FileSystem::ReadFileBlocking(manifestPath, core::MemTag::Temp);
    if (file.IsErr()) {
        // NotFound（缺失/不可达）原样透传——Build 期软降级承接（详设 §5）
        return core::Result<ManifestValues>{file.error, {}};
    }
    // 析构统一 MemFree 归还（Tag=Temp）——清单缓冲在返回前消亡（详设 §3 悬垂禁令）
    core::OwnedBuffer buffer = std::move(file.value);
    if (buffer.size > kManifestMaxBytes) {
        return core::MakeErr<ManifestValues>(
            kErrorAppInvalidParam,
            std::format("清单超 1MB 上限（size={}）", buffer.size));
    }
    const auto* base = reinterpret_cast<const char*>(buffer.data);
    return ParseManifestText(std::string_view(base, buffer.size));
}

// ---- ParseCommandLine（internal；无兼容承诺，详设 §7；恒成功返回）------------
// 约定 v1：--key=value；重复键 last-wins；无法识别参数/不可解析值 = 宽容忽略 +
// 告警计数（详设 §5「命令行无兼容承诺，宽容解析」行）。
core::Result<CmdOverrides> ParseCommandLine(std::span<const std::string_view> args) {
    CmdOverrides out;
    for (const std::string_view arg : args) {
        if (!arg.starts_with("--")) {
            ++out.unknownArgCount;
            AddDedup(&out.unknownArgs, arg);
            continue;
        }
        const std::string_view body = arg.substr(2);
        const size_t eq = body.find('=');
        if (eq == std::string_view::npos) {
            ++out.unknownArgCount; // 非 --key=value 形式：宽容忽略
            AddDedup(&out.unknownArgs, arg);
            continue;
        }
        const std::string_view key = body.substr(0, eq);
        const std::string_view value = body.substr(eq + 1);
        if (key == "workerCount") {
            if (out.hasWorkerCount) {
                ++out.duplicateKeyCount;
            }
            if (ParseU32(value, &out.workerCount)) {
                out.hasWorkerCount = true;
            } else {
                ++out.invalidValueCount;
            }
        } else if (key == "ioThreadQuota") {
            if (out.hasIoThreadQuota) {
                ++out.duplicateKeyCount;
            }
            if (ParseU32(value, &out.ioThreadQuota)) {
                out.hasIoThreadQuota = true;
            } else {
                ++out.invalidValueCount;
            }
        } else if (key == "editorEnabled") {
            if (out.hasEditorEnabled) {
                ++out.duplicateKeyCount;
            }
            if (ParseBool(value, &out.editorEnabled)) {
                out.hasEditorEnabled = true;
            } else {
                ++out.invalidValueCount;
            }
        } else if (key == "logLevel") {
            if (out.hasLogLevel) {
                ++out.duplicateKeyCount;
            }
            if (ParseLogLevel(value, &out.logLevel)) {
                out.hasLogLevel = true;
            } else {
                ++out.invalidValueCount;
            }
        } else if (key == "gameModulePath") {
            if (out.hasGameModulePath) {
                ++out.duplicateKeyCount;
            }
            out.gameModulePath.assign(value);
            out.hasGameModulePath = true;
        } else if (key == "assetRoot") {
            const std::string_view token = Trim(value);
            if (!token.empty()) {
                out.assetRoots.emplace_back(token);
            }
        } else if (key == "assetRoots") {
            AppendSplitTokens(&out.assetRoots, value);
        } else if (key == "windowWidth") {
            if (out.hasWindowWidth) {
                ++out.duplicateKeyCount;
            }
            if (ParseU32(value, &out.windowWidth)) {
                out.hasWindowWidth = true;
            } else {
                ++out.invalidValueCount;
            }
        } else if (key == "windowHeight") {
            if (out.hasWindowHeight) {
                ++out.duplicateKeyCount;
            }
            if (ParseU32(value, &out.windowHeight)) {
                out.hasWindowHeight = true;
            } else {
                ++out.invalidValueCount;
            }
        } else if (key == "windowTitle") {
            if (out.hasWindowTitle) {
                ++out.duplicateKeyCount;
            }
            out.windowTitle.assign(value);
            out.hasWindowTitle = true;
        } else {
            ++out.unknownArgCount;
            AddDedup(&out.unknownArgs, key);
        }
    }
    return core::MakeOk(std::move(out));
}

// ---- BuildEngineConfig（详设 §4 归并时序 ①→⑤）--------------------------------
core::Result<EngineConfig> BuildEngineConfig(std::span<const std::string_view> platformRawArgs,
                                             std::string_view manifestPath) {
    // 并发用例承载（详设 §8：重入/并发 = 失败，恰一成功）——CAS 原子认领
    // Building；CAS 失败即重入（Built）/并发进行中（Building），均 AlreadyExists。
    int expected = kClaimIdle;
    if (!BuildClaimFlag().compare_exchange_strong(
            expected, kClaimBuilding, std::memory_order_acq_rel,
            std::memory_order_acquire)) {
        return core::MakeErr<EngineConfig>(
            kErrorAppAlreadyExists,
            "BuildEngineConfig 重复/并发构建拒绝（装配前窗口契约）");
    }
    // 失败回退承载：构建者失败路径 RAII 回 Idle（失败可重入契约，详设 §4）；
    // 成功路径置 committed 后由 §5 显式 store Built（所有权移交出 guard）。
    struct ClaimGuard {
        std::atomic<int>* flag;
        bool committed = false;
        ~ClaimGuard() {
            if (!committed) {
                flag->store(kClaimIdle, std::memory_order_release);
            }
        }
    } claim{&BuildClaimFlag()};

    EngineConfig cfg; // ③ 默认值兜底已内置于成员默认（windowDesc/arenaSizes 等）
    core::u32 alert_unknown_keys = 0;
    core::u32 alert_unknown_args = 0;
    core::u32 alert_duplicates = 0;
    core::u32 alert_invalid_values = 0;
    core::u32 alert_manifest_missing = 0;
    std::vector<std::string> alert_names; // 去重名单（汇总一条日志，APP-2-T1 方案 A）

    // ① 清单（可选输入；缺失 = 软降级；损坏/非法值 = 失败直通 APP-3 ExitCode=3）
    if (!manifestPath.empty()) {
        core::Result<ManifestValues> manifest = LoadManifest(manifestPath);
        if (manifest.IsErr()) {
            if (manifest.error == kErrorAppNotFound) {
                ++alert_manifest_missing; // 内置默认 + 命令行兜底构建成功（详设 §5）
            } else {
                return core::Result<EngineConfig>{manifest.error, {}};
            }
        } else {
            const ManifestValues& m = manifest.value;
            cfg.assetRoots = m.assetRoots;
            if (m.hasWorkerCount) {
                cfg.workerCount = m.workerCount;
            }
            if (m.hasEditorEnabled) {
                cfg.editorEnabled = m.editorEnabled;
            }
            if (m.hasLogLevel) {
                cfg.logLevel = m.logLevel;
            }
            if (m.hasWatchdogTimeouts) {
                cfg.watchdogTimeouts.shutdownStepSeconds = m.watchdogTimeoutSeconds;
            }
            alert_unknown_keys += m.unknownKeyCount;
            alert_duplicates += m.duplicateKeyCount;
            for (const std::string& name : m.unknownKeys) {
                AddDedup(&alert_names, name);
            }
        }
    }

    // ② 命令行覆盖（internal 面无兼容承诺；宽容解析详设 §5）
    core::Result<CmdOverrides> cmd = ParseCommandLine(platformRawArgs);
    if (cmd.IsErr()) {
        return core::Result<EngineConfig>{cmd.error, {}};
    }
    {
        const CmdOverrides& c = cmd.value;
        if (c.hasWorkerCount) {
            cfg.workerCount = c.workerCount;
        }
        if (c.hasIoThreadQuota) {
            cfg.ioThreadQuota = c.ioThreadQuota;
        }
        if (c.hasEditorEnabled) {
            cfg.editorEnabled = c.editorEnabled;
        }
        if (c.hasLogLevel) {
            cfg.logLevel = c.logLevel;
        }
        if (c.hasGameModulePath) {
            cfg.gameModulePath = c.gameModulePath;
        }
        if (c.hasWindowWidth) {
            cfg.windowDesc.width = c.windowWidth;
        }
        if (c.hasWindowHeight) {
            cfg.windowDesc.height = c.windowHeight;
        }
        if (c.hasWindowTitle) {
            cfg.windowDesc.title = c.windowTitle;
        }
        if (!c.assetRoots.empty()) {
            cfg.assetRoots = c.assetRoots; // 命令行提供 = 整组覆盖清单值（last-wins）
        }
        alert_unknown_args += c.unknownArgCount;
        alert_invalid_values += c.invalidValueCount;
        alert_duplicates += c.duplicateKeyCount;
        for (const std::string& name : c.unknownArgs) {
            AddDedup(&alert_names, name);
        }
    }

    // ③ assetRoots 缺省回填（platform Paths::AssetsRoot() 惰性自定位，call_once
    //    线程安全，Core::Init 前可用——platform §2.3 口径）
    if (cfg.assetRoots.empty()) {
        const std::string_view assets_root = core::Paths::AssetsRoot();
        if (!assets_root.empty()) {
            cfg.assetRoots.emplace_back(assets_root);
        }
    }

    // ④ 合法性初检（详设 §4 步骤④；失败 → InvalidParam → APP-3 ExitCode=3）
    if (cfg.workerCount == 0) {
        return core::MakeErr<EngineConfig>(kErrorAppInvalidParam,
                                           "初检失败：workerCount 必须 > 0");
    }
    if (cfg.assetRoots.empty()) {
        return core::MakeErr<EngineConfig>(
            kErrorAppInvalidParam, "初检失败：assetRoots 为空且默认资产根不可用");
    }
    for (const std::string& root : cfg.assetRoots) {
        if (root.empty()) {
            return core::MakeErr<EngineConfig>(kErrorAppInvalidParam,
                                               "初检失败：assetRoots 含空路径");
        }
    }
    // ioThreadQuota ≥ 0：core::u32 值域恒成立（详设 §4 口径）
    // logLevel 枚举合法：ParseLogLevel 已在清单/命令行两入口解析期封死越界

    // 告警汇总一次性输出（详设 §2：计数 + 逐键去重名单；APP-2-T1 方案 A）
    if (alert_unknown_keys != 0 || alert_unknown_args != 0 || alert_duplicates != 0 ||
        alert_invalid_values != 0 || alert_manifest_missing != 0) {
        std::string names;
        for (const std::string& n : alert_names) {
            if (!names.empty()) {
                names += ',';
            }
            names += n;
        }
        core::Log(core::LogLevel::Warn, kLogChannel,
                  "配置归并告警汇总：未知键={} 未识别参数={} 重复键={} 非法值忽略={} "
                  "清单缺失={} 名单=[{}]",
                  alert_unknown_keys, alert_unknown_args, alert_duplicates,
                  alert_invalid_values, alert_manifest_missing, names);
    }

    // ⑤ 冻结封装返回（const 语义生效点）；Built 落位（release 配对入口 acquire，
    //    后续 CAS 失败者必见终态）；committed 出 guard（失败回退不再触发）
    BuildClaimFlag().store(kClaimBuilt, std::memory_order_release);
    claim.committed = true;
    core::Log(core::LogLevel::Info, kLogChannel,
              "EngineConfig 构建完成（workerCount={} assetRoots={} editor={}）",
              cfg.workerCount, cfg.assetRoots.size(), cfg.editorEnabled);
    return core::MakeOk(std::move(cfg));
}

} // namespace engine::app
