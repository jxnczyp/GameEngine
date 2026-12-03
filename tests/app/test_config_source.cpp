// =============================================================================
// tests/app/test_config_source.cpp —— app/config_source 叶测试（APP-2，APP-A 簇）
// 被测面（只读禁改）：include/app/config_source.hpp 契约头 +
//                     include/app/engine_config.h（EngineConfig 唯一定义点）+
//                     src/app/config_source.cpp
// 详设锚点：docs/app/config_source_detailed_design.md §2（API 契约）/ §4（归并
//           时序 ①清单→②命令行→③默认回填→④初检→⑤冻结）/ §5（失败路径表）/
//           §8（单元测试清单）
// =============================================================================
// 编译命令（主会话闸门执行口径）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp \
//       tests/app/test_config_source.cpp -o test_config_source
// 闸门命令：
//   python3 tools/gate.py fast app/config_source   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full app/config_source   # 全闸门：DEBUG+RELEASE+trap 三态并行（收官）
// 运行口径（强制时间限制）：
//   tools/run_test.sh <bin>              整进程限时（TIMEOUT 默认 60s）
//   tools/run_test.sh <bin> --per-case   逐用例独立进程限时（PER_CASE_TIMEOUT 默认 30s/用例）
// 用例执行序口径（陷阱 #10）：
//   - gate 默认 --order decl 整进程实跑；本文件除 build_* 成功消费类用例外均
//     每用例自持状态（TempDir 自建自毁 + RAII 收口），跨用例零隐式依赖。
//   - BuildEngineConfig 重入契约 = 仅成功构建占坑（BuiltFlag function-local
//     static，进程内一次成功语义，config_source.cpp:203）：进程内恰一次成功
//     构建可达。build_* 四个成功消费类用例统一 probe-guard：先以必败参数
//     （--workerCount=0 → InvalidParam = 未占坑）探测，已占坑（AlreadyExists）
//     则 SKIP。三种运行模式下全绿：
//       ① 整进程 --order decl：case 16（归并主用例）先声明先执行占坑，
//          17/18/19 SKIP（预期登记，见交付报告 SKIP 清单）；
//       ② 整进程随机序：恰好一个 build_* 用例全量执行，其余 SKIP，零失败；
//       ③ --per-case：每用例独立进程，四个用例全量执行，零 SKIP。
//   - 测试名/标签零 "&&"（陷阱 #11，macOS clang 语义）。
//   - 1MB 上限用例为真实 1MiB 文件（非 ≥2^40 虚假分配，陷阱 #12）；并发用例
//     等待一律 steady_clock 截止时间（超时置失败），零无限阻塞等待。
//   - 压力分档（陷阱 #14）：并发竞态用例 [stress] 标签，线程规模
//     kStressThreads 受 STRESS_SCALE 控制（调试档 8，-DSTRESS_FULL 64）。
// 主会话注入裁定锚（七项）落位：
//   ① 同名异域 engine::app::EngineConfig vs engine::core::EngineConfig —— 合规
//     用例全限定核对（case 23）；
//   ② 错误码零私增：Malformed 以 InvalidParam 0x0001'0002 承载（API 面仅错误码
//     可观测，ctx 字样走日志面）、重入 AlreadyExists 0x0001'0006（case 7/16）；
//   ③ WindowConfig 叶内具象化（title 自持有 std::string）（case 16/17）；
//   ④ 1MB 清单上限 fail-closed（超限 InvalidParam；恰好 1MB 通过）（case 9）；
//   ⑤ 未知键忽略 + 计数 + 去重名单（APP-2-T1 方案 A 单条 Warn）（case 5/16）；
//   ⑥ 清单缺失软降级（NotFound→默认+命令行兜底成功）（case 8/17）；
//   ⑦ 重入 = 仅成功构建占坑，失败可重入（case 16 失败序列后成功 + 17/19 probe）。
// trap 段：本叶被测源码零 KASSERT/Verify 防御路径承载（逐字核对内联实现全文），
//   EXPECT_GUARDS = 0（0 守卫叶自然通过，先例 importers/facade）。
// 缩进：4 空格，禁 Tab。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <regex>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include "app/config_source.hpp"
#include "core/platform.hpp" // Paths::AssetsRoot（build 缺省回填用例的默认资产根）

namespace {

namespace fs = std::filesystem;
namespace core = engine::core; // 测试内短别名（仅测试文件；被测头不动）
using engine::app::BuildEngineConfig;
using engine::app::CmdOverrides;
using engine::app::EngineConfig;
using engine::app::kErrorAppAlreadyExists;
using engine::app::kErrorAppInvalidParam;
using engine::app::kErrorAppNotFound;
using engine::app::LoadManifest;
using engine::app::ManifestValues;
using engine::app::ParseCommandLine;
using engine::core::ErrorCode;
using engine::core::LogLevel;
using engine::core::u32;
using engine::core::u64;

// ---- 错误码零私增锚（裁定锚②）：Core 通用段 0x0001 复用，字面量硬核对 --------
static_assert(kErrorAppInvalidParam == 0x0001'0002u, "InvalidParam = Core 通用段 0x0001'0002（零私增）");
static_assert(kErrorAppNotFound == 0x0001'0005u, "NotFound = Core 通用段 0x0001'0005（零私增）");
static_assert(kErrorAppAlreadyExists == 0x0001'0006u, "AlreadyExists = Core 通用段 0x0001'0006（零私增）");

// ---- 压力分档（陷阱 #14）：并发竞态线程规模 ------------------------------------
#ifdef STRESS_FULL
constexpr unsigned kStressThreads = 64; // 全量档：千次级竞态面
#else
constexpr unsigned kStressThreads = 8;  // 调试档：并发缺陷千级迭代即可复现
#endif

constexpr u64 kManifestMaxBytes = u64{1} << 20; // 与实现 kManifestMaxBytes 同源（详设 §6）

// ---- TempDir（RAII 自建自毁，陷阱 #10 每用例自持状态；tests/asset 先例同构）----
class TempDir {
public:
    TempDir() {
        static std::atomic<unsigned> seq{0};
        path_ = fs::temp_directory_path() / ("appcfg_" + std::to_string(::getpid()) + "_" +
                                             std::to_string(seq.fetch_add(1)));
        fs::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    const fs::path& Path() const { return path_; }

private:
    fs::path path_;
};

// ---- 清单写盘 helper（文本清单 v1 行式 key=value；失败即断言）------------------
void WriteManifest(const fs::path& p, const std::string& text) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    REQUIRE(out.is_open());
    out << text;
}

std::string ReadSourceOrEmpty(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f.good()) {
        return {};
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// 注释剥离：逐行截取首个 "//" 之后内容（本叶源码注释含模块词，须剥离后扫描；
// 行内字符串字面量经核对不含 "//"——LeafLint 口径先例）。
std::vector<std::string> StripCommentLines(const std::string& src) {
    std::vector<std::string> lines;
    std::istringstream in(src);
    std::string line;
    while (std::getline(in, line)) {
        const size_t cut = line.find("//");
        if (cut != std::string::npos) {
            line.resize(cut);
        }
        lines.push_back(line);
    }
    return lines;
}

// 首个 regex 命中的 1 基行号（0 = 零命中）。
size_t FirstMatchLine(const std::vector<std::string>& lines, const std::regex& re) {
    for (size_t i = 0; i < lines.size(); ++i) {
        if (std::regex_search(lines[i], re)) {
            return i + 1;
        }
    }
    return 0u;
}

// ---- BuiltFlag 占坑探测（裁定锚⑦：仅成功构建占坑，失败可重入）------------------
// 必败参数（--workerCount=0 触发初检 InvalidParam，不占坑）：
//   返回 InvalidParam = 未占坑（本用例可执行成功构建）；
//   返回 AlreadyExists = 已占坑（先前用例成功构建，本用例 SKIP）。
ErrorCode ProbeBuiltFlag() {
    const std::string_view args[] = {"--workerCount=0"};
    const core::Result<EngineConfig> r = BuildEngineConfig(args, {});
    return r.error;
}

// ---- span 构造 helper（C 数组 → span<const std::string_view>）------------------
template <size_t N>
std::span<const std::string_view> Args(const std::string_view (&a)[N]) {
    return std::span<const std::string_view>(a, N);
}

} // namespace

// =============================================================================
// LoadManifest（清单读取面：五键白名单 + 告警计数，§8 正常/边界/异常）
// =============================================================================

TEST_CASE("config_load 五键白名单逐键读取", "[config_source][load][normal]") {
    TempDir dir;
    const fs::path m = dir.Path() / "all_keys.txt";
    WriteManifest(m,
                  "# 测试清单（注释行）\n"
                  "\n"
                  "assetRoots = /tmp/cs_a , /tmp/cs_b\n"
                  "workerCount = 7\n"
                  "editorEnabled = true\n"
                  "logLevel = warn\n"
                  "watchdogTimeouts = 3.5\n");
    const core::Result<ManifestValues> r = LoadManifest(m.string());
    REQUIRE(r.IsOk());
    const ManifestValues& v = r.value;
    CHECK(v.assetRoots == std::vector<std::string>{"/tmp/cs_a", "/tmp/cs_b"}); // 逗号分隔 + trim
    CHECK(v.hasWorkerCount);
    CHECK(v.workerCount == 7u);
    CHECK(v.hasEditorEnabled);
    CHECK(v.editorEnabled);
    CHECK(v.hasLogLevel);
    CHECK(v.logLevel == LogLevel::Warn);
    CHECK(v.hasWatchdogTimeouts);
    CHECK(v.watchdogTimeoutSeconds == 3.5);
    CHECK(v.unknownKeyCount == 0u);
    CHECK(v.duplicateKeyCount == 0u);
    CHECK(v.unknownKeys.empty());
}

TEST_CASE("config_load 清单全缺省键（空行注释行空白行）", "[config_source][load][boundary]") {
    TempDir dir;
    for (const char* text : {"", "\n\n\n", "# 仅注释\n", "   \t \r\n", "# a\n   \n# b\n"}) {
        const fs::path m = dir.Path() / "empty.txt";
        WriteManifest(m, text);
        const core::Result<ManifestValues> r = LoadManifest(m.string());
        REQUIRE(r.IsOk());
        const ManifestValues& v = r.value;
        CHECK_FALSE(v.hasWorkerCount);
        CHECK_FALSE(v.hasEditorEnabled);
        CHECK_FALSE(v.hasLogLevel);
        CHECK_FALSE(v.hasWatchdogTimeouts);
        CHECK(v.assetRoots.empty());
        CHECK(v.workerCount == 0u);
        CHECK(v.unknownKeyCount == 0u);
        CHECK(v.duplicateKeyCount == 0u);
        CHECK(v.unknownKeys.empty());
    }
}

TEST_CASE("config_load 重复键 last-wins 与列表键追加", "[config_source][load][boundary]") {
    TempDir dir;
    const fs::path m = dir.Path() / "dup.txt";
    WriteManifest(m,
                  "workerCount = 2\n"
                  "workerCount = 5\n" // last-wins：5 胜出，重复计数 1
                  "editorEnabled = true\n"
                  "editorEnabled = false\n" // last-wins：false 胜出，重复计数 2
                  "assetRoots = /tmp/r1\n"
                  "assetRoots = /tmp/r2\n"); // 列表键：追加非 last-wins，重复计数不变
    const core::Result<ManifestValues> r = LoadManifest(m.string());
    REQUIRE(r.IsOk());
    const ManifestValues& v = r.value;
    CHECK(v.workerCount == 5u);
    CHECK_FALSE(v.editorEnabled);
    CHECK(v.assetRoots == std::vector<std::string>{"/tmp/r1", "/tmp/r2"});
    CHECK(v.duplicateKeyCount == 2u);
}

TEST_CASE("config_load 布尔键写法变体 true false 1 0", "[config_source][load][boundary]") {
    TempDir dir;
    struct Case {
        const char* text;
        bool want;
    };
    const Case cases[] = {
        {"editorEnabled = true\n", true},
        {"editorEnabled = false\n", false},
        {"editorEnabled = 1\n", true},
        {"editorEnabled = 0\n", false},
        {"editorEnabled = TRUE\n", true},   // 大小写不敏感
        {"editorEnabled = False\n", false}, // 大小写不敏感
    };
    int seq = 0;
    for (const Case& c : cases) {
        const fs::path m = dir.Path() / ("bool_" + std::to_string(seq++) + ".txt");
        WriteManifest(m, c.text);
        const core::Result<ManifestValues> r = LoadManifest(m.string());
        REQUIRE(r.IsOk());
        CHECK(r.value.hasEditorEnabled);
        CHECK(r.value.editorEnabled == c.want);
    }
}

TEST_CASE("config_load 未知键忽略计数去重名单不失败", "[config_source][load][unknown]") {
    TempDir dir;
    const fs::path m = dir.Path() / "unknown.txt";
    WriteManifest(m,
                  "foo = 1\n"
                  "foo = 2\n"   // 重复未知键：计数逐次累加，名单去重
                  "bar = 3\n"); // 异名未知键：名单第二项
    const core::Result<ManifestValues> r = LoadManifest(m.string());
    REQUIRE(r.IsOk()); // 未知键不是错误（Result 成功 + 告警计数递增，详设 §2）
    const ManifestValues& v = r.value;
    CHECK(v.unknownKeyCount == 3u); // 逐次出现计数（foo×2 + bar×1）
    REQUIRE(v.unknownKeys.size() == 2u); // 去重名单
    CHECK(v.unknownKeys[0] == "foo");
    CHECK(v.unknownKeys[1] == "bar");
    // 五键全部未触达：has* 全 false、值域缺省（不透传面，裁定锚⑤）
    CHECK_FALSE(v.hasWorkerCount);
    CHECK_FALSE(v.hasEditorEnabled);
    CHECK_FALSE(v.hasLogLevel);
    CHECK_FALSE(v.hasWatchdogTimeouts);
    CHECK(v.assetRoots.empty());
}

TEST_CASE("config_load 非法值 InvalidParam", "[config_source][load][invalid]") {
    TempDir dir;
    struct Case {
        const char* text;
        const char* why;
    };
    const Case cases[] = {
        {"workerCount = abc\n", "非数字"},
        {"workerCount = \n", "空值"},
        {"workerCount = -1\n", "负号非数字字符"},
        {"workerCount = 4294967296\n", "u32 溢出"},
        {"editorEnabled = yes\n", "布尔变体外取值"},
        {"logLevel = bogus\n", "枚举越界（解析期封死）"},
        {"watchdogTimeouts = abc\n", "秒值不可解析"},
        {"watchdogTimeouts = \n", "秒值空"},
    };
    int seq = 0;
    for (const Case& c : cases) {
        const fs::path m = dir.Path() / ("bad_" + std::to_string(seq++) + ".txt");
        WriteManifest(m, c.text);
        const core::Result<ManifestValues> r = LoadManifest(m.string());
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAppInvalidParam);
    }
}

TEST_CASE("config_load 清单损坏 Malformed 承载 InvalidParam", "[config_source][load][malformed]") {
    TempDir dir;
    const fs::path m = dir.Path() / "malformed.txt";
    WriteManifest(m,
                  "workerCount = 4\n"
                  "this_line_has_no_equals\n"); // 缺 '='：清单格式损坏
    const core::Result<ManifestValues> r = LoadManifest(m.string());
    REQUIRE(r.IsErr());
    // 裁定锚②：Malformed 无 Core 独立登记码，以 InvalidParam 0x0001'0002 承载
    // （binser BS-1 先例，禁私增）。ctx 字样（"清单格式损坏（Malformed）"）经
    // 日志面承载——Result 布局 { ErrorCode; T } 无 ctx 槽位，API 面不可观测，
    // 本用例核对错误码承载面。
    CHECK(r.error == kErrorAppInvalidParam);
    CHECK(r.error == 0x0001'0002u);
}

TEST_CASE("config_load 清单缺失 NotFound 与空路径 InvalidParam", "[config_source][load][missing]") {
    TempDir dir;
    // 清单缺失 → kErrorAppNotFound（0x0001'0005），Build 期软降级承接（裁定锚⑥）
    const core::Result<ManifestValues> missing = LoadManifest((dir.Path() / "not_exist.txt").string());
    REQUIRE(missing.IsErr());
    CHECK(missing.error == kErrorAppNotFound);
    CHECK(missing.error == 0x0001'0005u);
    // 空路径守卫 → InvalidParam（非 NotFound）
    const core::Result<ManifestValues> empty = LoadManifest("");
    REQUIRE(empty.IsErr());
    CHECK(empty.error == kErrorAppInvalidParam);
}

TEST_CASE("config_load 1MB 上限 fail-closed 与恰好 1MB 通过", "[config_source][load][limit]") {
    TempDir dir;
    // 恰好 1MiB：单行 '#' 注释（全注释清单），尺寸上限内 → 解析通过
    const fs::path ok_m = dir.Path() / "exact_1mb.txt";
    WriteManifest(ok_m, std::string(kManifestMaxBytes, '#'));
    {
        const core::Result<ManifestValues> r = LoadManifest(ok_m.string());
        REQUIRE(r.IsOk());
        CHECK_FALSE(r.value.hasWorkerCount);
    }
    // 1MiB + 1：超限 fail-closed → InvalidParam（裁定锚④；size 检查先于解析）
    const fs::path over_m = dir.Path() / "over_1mb.txt";
    WriteManifest(over_m, std::string(kManifestMaxBytes + 1u, '#'));
    const core::Result<ManifestValues> r = LoadManifest(over_m.string());
    REQUIRE(r.IsErr());
    CHECK(r.error == kErrorAppInvalidParam);
}

// =============================================================================
// ParseCommandLine（internal 面：--key=value，宽容解析恒成功，§8 正常/边界/异常）
// =============================================================================

TEST_CASE("cmd_parse 空命令行", "[config_source][cmd][boundary]") {
    const std::span<const std::string_view> args{}; // 空命令行
    const core::Result<CmdOverrides> r = ParseCommandLine(args);
    REQUIRE(r.IsOk());
    const CmdOverrides& c = r.value;
    CHECK_FALSE(c.hasWorkerCount);
    CHECK_FALSE(c.hasIoThreadQuota);
    CHECK_FALSE(c.hasEditorEnabled);
    CHECK_FALSE(c.hasLogLevel);
    CHECK_FALSE(c.hasGameModulePath);
    CHECK_FALSE(c.hasWindowWidth);
    CHECK_FALSE(c.hasWindowHeight);
    CHECK_FALSE(c.hasWindowTitle);
    CHECK(c.assetRoots.empty());
    CHECK(c.unknownArgCount == 0u);
    CHECK(c.invalidValueCount == 0u);
    CHECK(c.duplicateKeyCount == 0u);
    CHECK(c.unknownArgs.empty());
}

TEST_CASE("cmd_parse 白名单键逐键解析", "[config_source][cmd][normal]") {
    const std::string_view args[] = {
        "--workerCount=4",        "--ioThreadQuota=3",
        "--editorEnabled=1",      "--logLevel=trace",
        "--gameModulePath=/x/y",  "--windowWidth=100",
        "--windowHeight=50",      "--windowTitle=窗题",
        "--assetRoot=/r1",        "--assetRoots=/r2,/r3",
    };
    const core::Result<CmdOverrides> r = ParseCommandLine(Args(args));
    REQUIRE(r.IsOk());
    const CmdOverrides& c = r.value;
    CHECK(c.hasWorkerCount);
    CHECK(c.workerCount == 4u);
    CHECK(c.hasIoThreadQuota);
    CHECK(c.ioThreadQuota == 3u);
    CHECK(c.hasEditorEnabled);
    CHECK(c.editorEnabled);
    CHECK(c.hasLogLevel);
    CHECK(c.logLevel == LogLevel::Trace);
    CHECK(c.hasGameModulePath);
    CHECK(c.gameModulePath == "/x/y");
    CHECK(c.hasWindowWidth);
    CHECK(c.windowWidth == 100u);
    CHECK(c.hasWindowHeight);
    CHECK(c.windowHeight == 50u);
    CHECK(c.hasWindowTitle);
    CHECK(c.windowTitle == "窗题");
    CHECK(c.assetRoots == std::vector<std::string>{"/r1", "/r2", "/r3"}); // assetRoot 单值 + assetRoots 逗号分隔
    CHECK(c.unknownArgCount == 0u);
    CHECK(c.invalidValueCount == 0u);
    CHECK(c.duplicateKeyCount == 0u);
}

TEST_CASE("cmd_parse 重复键 last-wins", "[config_source][cmd][boundary]") {
    const std::string_view args[] = {
        "--workerCount=1",   "--workerCount=2", // 标量键 last-wins，重复计数 1
        "--windowTitle=a",   "--windowTitle=b", // 标量键 last-wins，重复计数 2
        "--assetRoot=/x",    "--assetRoot=/y",  // 列表键追加，重复计数不变
    };
    const core::Result<CmdOverrides> r = ParseCommandLine(Args(args));
    REQUIRE(r.IsOk());
    const CmdOverrides& c = r.value;
    CHECK(c.workerCount == 2u);
    CHECK(c.windowTitle == "b");
    CHECK(c.assetRoots == std::vector<std::string>{"/x", "/y"});
    CHECK(c.duplicateKeyCount == 2u);
}

TEST_CASE("cmd_parse 布尔键写法变体 true false 1 0", "[config_source][cmd][boundary]") {
    struct Case {
        std::string_view arg;
        bool want;
    };
    const Case cases[] = {
        {"--editorEnabled=true", true},
        {"--editorEnabled=false", false},
        {"--editorEnabled=1", true},
        {"--editorEnabled=0", false},
        {"--editorEnabled=TRUE", true},
        {"--editorEnabled=False", false},
    };
    for (const Case& c : cases) {
        const std::string_view args[] = {c.arg};
        const core::Result<CmdOverrides> r = ParseCommandLine(Args(args));
        REQUIRE(r.IsOk());
        CHECK(r.value.hasEditorEnabled);
        CHECK(r.value.editorEnabled == c.want);
        CHECK(r.value.invalidValueCount == 0u);
    }
}

TEST_CASE("cmd_parse 非法值宽容忽略计数恒成功", "[config_source][cmd][invalid]") {
    struct Case {
        std::string_view arg;
        bool want_has;
    };
    const Case cases[] = {
        {"--workerCount=abc", false},
        {"--workerCount=", false},          // 空值不可解析
        {"--workerCount=-1", false},        // 负号非数字
        {"--workerCount=4294967296", false}, // u32 溢出
        {"--editorEnabled=yes", false},
        {"--logLevel=bogus", false},
        {"--windowWidth=1x", false},
    };
    for (const Case& c : cases) {
        const std::string_view args[] = {c.arg};
        const core::Result<CmdOverrides> r = ParseCommandLine(Args(args));
        REQUIRE(r.IsOk()); // 恒成功：非法值走告警计数面（详设 §5 宽容解析）
        CHECK(r.value.invalidValueCount == 1u);
        CHECK(r.value.duplicateKeyCount == 0u);
    }
    // workerCount 非法 → hasWorkerCount 保持 false（覆盖不生效）
    {
        const std::string_view args[] = {"--workerCount=abc"};
        const core::Result<CmdOverrides> r = ParseCommandLine(Args(args));
        REQUIRE(r.IsOk());
        CHECK_FALSE(r.value.hasWorkerCount);
    }
}

TEST_CASE("cmd_parse 未知参数宽容计数去重", "[config_source][cmd][unknown]") {
    const std::string_view args[] = {
        "positional",      // 非 -- 前缀
        "--flagNoValue",   // -- 前缀但缺 '='
        "--bogus=1",       // schema 外键
        "--bogus=2",       // 重复 schema 外键：计数逐次，名单去重
    };
    const core::Result<CmdOverrides> r = ParseCommandLine(Args(args));
    REQUIRE(r.IsOk());
    const CmdOverrides& c = r.value;
    CHECK(c.unknownArgCount == 4u);
    REQUIRE(c.unknownArgs.size() == 3u);
    CHECK(c.unknownArgs[0] == "positional");
    CHECK(c.unknownArgs[1] == "--flagNoValue");
    CHECK(c.unknownArgs[2] == "bogus");
}

// =============================================================================
// BuildEngineConfig（归并入口：①清单→②命令行→③默认回填→④初检→⑤冻结，§8 全类）
// BuiltFlag 进程内一次成功语义 → 成功消费用例统一 probe-guard（见文件头注）。
// =============================================================================

TEST_CASE("build 归并三源优先级与重入拒绝", "[config_source][build][merge]") {
    // ---- probe-guard：已占坑（先前用例成功构建）→ SKIP --------------------------
    if (ProbeBuiltFlag() == kErrorAppAlreadyExists) {
        #if defined(__cpp_exceptions)
            SKIP("BuiltFlag 已占坑（整进程模式下归并主用例外的成功消费用例让位）");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }

    TempDir dir;

    // ---- 初检失败路径（失败不占坑 → 后续成功可达，裁定锚⑦ 失败可重入）----------
    {
        // manifest workerCount=0 → 初检 InvalidParam
        const fs::path zero_m = dir.Path() / "wc_zero.txt";
        WriteManifest(zero_m, "workerCount = 0\nassetRoots = /tmp/cs_x\n");
        const std::span<const std::string_view> no_args{};
        const core::Result<EngineConfig> r = BuildEngineConfig(no_args, zero_m.string());
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAppInvalidParam);
        CHECK(r.error == 0x0001'0002u);
    }
    {
        // 命令行覆盖 workerCount=0 → 初检 InvalidParam（cmd 值参与初检）
        const fs::path ok_m = dir.Path() / "wc_ok.txt";
        WriteManifest(ok_m, "workerCount = 7\nassetRoots = /tmp/cs_x\n");
        const std::string_view args[] = {"--workerCount=0"};
        const core::Result<EngineConfig> r = BuildEngineConfig(Args(args), ok_m.string());
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAppInvalidParam);
    }
    {
        // 清单损坏 → 失败直通（Malformed 以 InvalidParam 承载，裁定锚②）
        const fs::path bad_m = dir.Path() / "malformed.txt";
        WriteManifest(bad_m, "this_line_has_no_equals\n");
        const std::span<const std::string_view> no_args{};
        const core::Result<EngineConfig> r = BuildEngineConfig(no_args, bad_m.string());
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAppInvalidParam);
    }

    // ---- 三源归并主成功（THE 单成功占坑调用）------------------------------------
    // manifest 层：assetRoots/workerCount/editorEnabled/logLevel/watchdogTimeouts
    //              + 未知键（不失败不透传，裁定锚⑤）
    // 命令行层：workerCount/editorEnabled/ioThreadQuota/windowDesc/gameModulePath
    //           覆盖；assetRoots 缺省 → 清单值存活（清单 > 默认）
    // 默认层：arenaSizes（零输入触达 → 内置默认）
    const fs::path m = dir.Path() / "merge.txt";
    WriteManifest(m,
                  "# 归并测试清单\n"
                  "assetRoots = /tmp/cs_a , /tmp/cs_b\n"
                  "workerCount = 7\n"
                  "editorEnabled = true\n"
                  "logLevel = warn\n"
                  "watchdogTimeouts = 3.5\n"
                  "unknownKeyFoo = 1\n");
    const std::string_view args[] = {
        "--workerCount=3",              // 命令行 > 清单（7 → 3）
        "--editorEnabled=0",            // 命令行 > 清单（true → false）
        "--ioThreadQuota=2",            // 命令行 > 默认（0 → 2）
        "--windowWidth=800",            // 命令行 > 默认（1280 → 800）
        "--windowHeight=600",           // 命令行 > 默认（720 → 600）
        "--windowTitle=主窗",           // 命令行 > 默认（"" → 主窗）
        "--gameModulePath=/tmp/cs_gm.so", // 命令行 > 默认（"" → 路径）
        "--unknownArgX=9",              // 未知参数：忽略不失败不透传
    };
    const core::Result<EngineConfig> r = BuildEngineConfig(Args(args), m.string());
    REQUIRE(r.IsOk());
    {
        const EngineConfig& cfg = r.value;
        CHECK(cfg.workerCount == 3u);      // 命令行 > 清单
        CHECK(cfg.editorEnabled == false); // 命令行 > 清单（bool 变体 0）
        CHECK(cfg.ioThreadQuota == 2u);    // 命令行 > 默认
        CHECK(cfg.logLevel == LogLevel::Warn); // 清单 > 默认（命令行未触达）
        CHECK(cfg.assetRoots == std::vector<std::string>{"/tmp/cs_a", "/tmp/cs_b"}); // 清单 > 默认（命令行未触达）
        CHECK(cfg.watchdogTimeouts.shutdownStepSeconds == 3.5); // 清单（无命令行键）
        // 裁定锚③：WindowConfig 叶内具象化（title 自持有 std::string）
        CHECK(cfg.windowDesc.width == 800u);
        CHECK(cfg.windowDesc.height == 600u);
        CHECK(cfg.windowDesc.title == "主窗");
        // gameModulePath 缺省可选语义：命令行提供 → 覆盖（缺省 → APP-3 静态注册表）
        CHECK(cfg.gameModulePath == "/tmp/cs_gm.so");
        // 默认兜底：arenaSizes 零输入触达 → 内置默认（Game 线程 1MB）
        CHECK(cfg.arenaSizes.gameThreadBytes == (u64{1} << 20));
    }

    // ---- 重入拒绝（§8 并发：重入 = 返回失败，裁定锚⑦/⑧）------------------------
    {
        const core::Result<EngineConfig> again = BuildEngineConfig(Args(args), m.string());
        REQUIRE(again.IsErr());
        CHECK(again.error == kErrorAppAlreadyExists);
        CHECK(again.error == 0x0001'0006u);
    }
    {
        // 重入检查先于清单处理：缺失清单入参同样 AlreadyExists（flag 主导）
        const std::string_view retry_args[] = {"--workerCount=4"};
        const core::Result<EngineConfig> r2 =
            BuildEngineConfig(Args(retry_args), (dir.Path() / "not_exist.txt").string());
        REQUIRE(r2.IsErr());
        CHECK(r2.error == kErrorAppAlreadyExists);
    }
}

TEST_CASE("build 清单缺失软降级默认兜底", "[config_source][build][soft_degrade]") {
    // ---- probe-guard（见文件头注）----------------------------------------------
    if (ProbeBuiltFlag() == kErrorAppAlreadyExists) {
        #if defined(__cpp_exceptions)
            SKIP("BuiltFlag 已占坑（整进程模式下让位归并主用例；--per-case 下全量执行）");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }
    // 清单缺失 → NotFound 软降级：内置默认 + 命令行兜底构建成功（裁定锚⑥）
    const std::string_view args[] = {
        "--workerCount=3",
        "--assetRoots=/tmp/cs_soft_root", // 兜底 assetRoots（不依赖 AssetsRoot 环境）
        "--editorEnabled=true",
        "--logLevel=error",
        "--ioThreadQuota=1",
        "--gameModulePath=/tmp/cs_gm2.so",
        "--windowWidth=640",
        "--windowHeight=480",
        "--windowTitle=软降级",
    };
    const core::Result<EngineConfig> r =
        BuildEngineConfig(Args(args), "/nonexistent_appcfg_dir/no_such_manifest.txt");
    REQUIRE(r.IsOk()); // 清单缺失 = 软降级成功（详设 §5）
    const EngineConfig& cfg = r.value;
    CHECK(cfg.workerCount == 3u);
    CHECK(cfg.assetRoots == std::vector<std::string>{"/tmp/cs_soft_root"});
    CHECK(cfg.editorEnabled);
    CHECK(cfg.logLevel == LogLevel::Error);
    CHECK(cfg.ioThreadQuota == 1u);
    CHECK(cfg.gameModulePath == "/tmp/cs_gm2.so");
    CHECK(cfg.windowDesc.width == 640u);
    CHECK(cfg.windowDesc.height == 480u);
    CHECK(cfg.windowDesc.title == "软降级");
    // 默认兜底：清单/命令行均未触达的字段 = 内置默认
    CHECK(cfg.watchdogTimeouts.shutdownStepSeconds == 5.0); // THR-R08 关停 5 秒截止
    CHECK(cfg.arenaSizes.gameThreadBytes == (u64{1} << 20));
}

TEST_CASE("build assetRoots 缺省回填 AssetsRoot", "[config_source][build][backfill]") {
    // ---- probe-guard（见文件头注）----------------------------------------------
    if (ProbeBuiltFlag() == kErrorAppAlreadyExists) {
        #if defined(__cpp_exceptions)
            SKIP("BuiltFlag 已占坑（整进程模式下让位归并主用例；--per-case 下全量执行）");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }
    // 无清单 + 命令行零 assetRoots → ③ 默认回填 = core::Paths::AssetsRoot()
    const std::string_view args[] = {"--workerCount=2"};
    const core::Result<EngineConfig> r = BuildEngineConfig(Args(args), {});
    const std::string_view assets_root = engine::core::Paths::AssetsRoot();
    if (assets_root.empty()) {
        // 默认资产根不可用 → 初检 InvalidParam（fail-closed）
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAppInvalidParam);
    } else {
        REQUIRE(r.IsOk());
        REQUIRE(r.value.assetRoots.size() == 1u);
        CHECK(r.value.assetRoots[0] == assets_root);
        CHECK(r.value.workerCount == 2u);
    }
}

TEST_CASE("build 并发调用恰一成功余者拒绝", "[config_source][build][concurrency][stress]") {
    // ---- probe-guard（见文件头注）----------------------------------------------
    if (ProbeBuiltFlag() == kErrorAppAlreadyExists) {
        #if defined(__cpp_exceptions)
            SKIP("BuiltFlag 已占坑（整进程模式下让位归并主用例；--per-case 下全量执行）");
        #else
            return; // NOEX 档：SKIP 异常机制不可用，降级用例早退（gate NOEX 口径；主会话直修 2026-12-02，test_runtime DEBUG-only 守卫先例同族）
        #endif
    }
    // §8 并发：BuildEngineConfig 并发调用 = 恰一成功占坑，余者 AlreadyExists
    // （装配前窗口契约）。线程参数按值捕获（陷阱 #8）；等待带 steady_clock 截止
    // 时间（时间限制强制口径），超时置失败。
    const std::string_view args[] = {"--workerCount=4", "--assetRoots=/tmp/cs_conc_root"};
    std::atomic<unsigned> done{0};
    std::atomic<unsigned> ok_count{0};
    std::vector<ErrorCode> errors(kStressThreads, 0);
    std::vector<std::thread> threads;
    threads.reserve(kStressThreads);
    for (unsigned i = 0; i < kStressThreads; ++i) {
        threads.emplace_back([&done, &ok_count, &errors, i, args] {
            const core::Result<EngineConfig> r = BuildEngineConfig(args, {});
            if (r.IsOk()) {
                ok_count.fetch_add(1, std::memory_order_relaxed);
            } else {
                errors[i] = r.error;
            }
            done.fetch_add(1, std::memory_order_relaxed);
        });
    }
    // 截止时间等待（超时 = 用例失败；禁止无限阻塞等待）
    constexpr auto kDeadlineSec = std::chrono::seconds{20};
    const auto deadline = std::chrono::steady_clock::now() + kDeadlineSec;
    while (done.load(std::memory_order_relaxed) < kStressThreads &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    REQUIRE(done.load(std::memory_order_relaxed) == kStressThreads); // 超时即失败
    for (std::thread& t : threads) {
        t.join();
    }
    CHECK(ok_count.load() == 1u); // 恰一成功占坑
    for (unsigned i = 0; i < kStressThreads; ++i) {
        if (errors[i] != 0) {
            CHECK(errors[i] == kErrorAppAlreadyExists); // 余者 = 重入拒绝
        }
    }
}

// =============================================================================
// 合规扫描（§8 合规行；静态符号扫描 = 运行时读源文件 pattern 核对先例）
// =============================================================================

TEST_CASE("合规 include 图除 Core 外模块符号零引用", "[config_source][compliance]") {
    const fs::path root = fs::weakly_canonical(fs::path(__FILE__).parent_path() / ".." / "..");
    const std::string hpp = ReadSourceOrEmpty(root / "include/app/config_source.hpp");
    const std::string cfg_h = ReadSourceOrEmpty(root / "include/app/engine_config.h");
    const std::string cpp = ReadSourceOrEmpty(root / "src/app/config_source.cpp");
    REQUIRE_FALSE(hpp.empty());
    REQUIRE_FALSE(cfg_h.empty());
    REQUIRE_FALSE(cpp.empty());
    // ① include 图：quoted include 仅允许 app/ 与 core/ 前缀（DEP-R01 App→Core 单边）
    const std::regex inc_re("#include\\s+\"([^\"]+)\"");
    for (const std::string& src : {hpp, cfg_h, cpp}) {
        std::smatch m;
        std::string s = src;
        while (std::regex_search(s, m, inc_re)) {
            const std::string path = m[1].str();
            INFO("include 落点: " << path);
            CHECK((path.rfind("app/", 0) == 0 || path.rfind("core/", 0) == 0));
            s = m.suffix().str();
        }
    }
    // ② 除 Core 外模块符号零引用（注释剥离后；:: 限定名扫描）
    const std::regex sym_re(
        "\\b(asset|rahi|scene|ecs|math|physics|renderer|editor|network|audio|input|"
        "ui|animation|navigation|localization|streaming|profiler|jobs|eventbus|"
        "binser|containers|chan|diag|persistence|hot_reload|load_pipeline|"
        "importers|gpu_assembly|eviction|facade|migrator|assembler|"
        "platform_entry|mainloop)\\s*::");
    CHECK(FirstMatchLine(StripCommentLines(hpp), sym_re) == 0u);
    CHECK(FirstMatchLine(StripCommentLines(cfg_h), sym_re) == 0u);
    CHECK(FirstMatchLine(StripCommentLines(cpp), sym_re) == 0u);
}

TEST_CASE("合规 DEP-R12 公共头零 src 引用", "[config_source][compliance]") {
    const fs::path root = fs::weakly_canonical(fs::path(__FILE__).parent_path() / ".." / "..");
    const std::regex re("#include\\s+\"(\\.\\./src/|src/)");
    for (const char* rel : {"include/app/config_source.hpp", "include/app/engine_config.h"}) {
        const std::string src = ReadSourceOrEmpty(root / rel);
        REQUIRE_FALSE(src.empty());
        CHECK(FirstMatchLine(StripCommentLines(src), re) == 0u);
    }
}

TEST_CASE("合规 schema 外键读取扫描 manifest 键集等于白名单五键", "[config_source][compliance]") {
    const fs::path root = fs::weakly_canonical(fs::path(__FILE__).parent_path() / ".." / "..");
    const std::string cpp = ReadSourceOrEmpty(root / "src/app/config_source.cpp");
    REQUIRE_FALSE(cpp.empty());
    // ParseManifestText 区域（清单读取面）定位：函数签名起，至 LoadManifest 段注释止
    const size_t begin = cpp.find("core::Result<ManifestValues> ParseManifestText");
    REQUIRE(begin != std::string::npos);
    const size_t end = cpp.find("// ---- LoadManifest", begin);
    REQUIRE(end != std::string::npos);
    REQUIRE(end > begin);
    const std::string region = cpp.substr(begin, end - begin);
    // 提取 manifest 键比较面：key == "X" → 集合必须 ⊆ 白名单五键（裁定锚⑤/
    // schema 权威 AP-ARB-3：gameModulePath/window* 等仅命令行 schema，manifest 不读）
    const std::regex key_re("key\\s*==\\s*\"([A-Za-z]+)\"");
    std::smatch m;
    std::string s = region;
    std::vector<std::string> keys;
    while (std::regex_search(s, m, key_re)) {
        keys.push_back(m[1].str());
        s = m.suffix().str();
    }
    const std::vector<std::string> whitelist = {
        "assetRoots", "workerCount", "editorEnabled", "logLevel", "watchdogTimeouts",
    };
    REQUIRE(keys.size() == whitelist.size()); // 恰五键（多一 = schema 外读取）
    for (const std::string& k : whitelist) {
        INFO("白名单键核对: " << k);
        CHECK(std::find(keys.begin(), keys.end(), k) != keys.end());
    }
}

TEST_CASE("合规 engine_config.h EngineConfig 唯一定义点全仓扫描", "[config_source][compliance]") {
    // 裁定锚①（同名异域全限定核对）：engine::app::EngineConfig（engine_config.h）
    // 与 engine::core::EngineConfig（runtime.hpp）为两个异域类型，各自唯一；
    // 全仓（include/ + src/）不得出现第三处/重复定义。
    const fs::path root = fs::weakly_canonical(fs::path(__FILE__).parent_path() / ".." / "..");
    const std::regex def_re("(struct|class)\\s+EngineConfig\\b");
    std::vector<std::string> hit_files;
    for (const fs::path& base : {root / "include", root / "src"}) {
        REQUIRE(fs::exists(base));
        std::error_code ec;
        for (fs::recursive_directory_iterator it(base, ec), it_end; !ec && it != it_end;
             it.increment(ec)) {
            const fs::path& p = it->path();
            const std::string ext = p.extension().string();
            if (ext != ".h" && ext != ".hpp" && ext != ".cpp") {
                continue;
            }
            const std::string src = ReadSourceOrEmpty(p);
            if (src.empty()) {
                continue;
            }
            if (FirstMatchLine(StripCommentLines(src), def_re) != 0u) {
                hit_files.push_back(fs::weakly_canonical(p).string());
            }
        }
    }
    REQUIRE(hit_files.size() == 2u); // 全仓恰两处：app 域 + core 域（同名异域）
    const std::string app_h = fs::weakly_canonical(root / "include/app/engine_config.h").string();
    const std::string core_h = fs::weakly_canonical(root / "include/core/runtime.hpp").string();
    bool has_app = false;
    bool has_core = false;
    for (const std::string& f : hit_files) {
        has_app = has_app || (f == app_h);
        has_core = has_core || (f == core_h);
    }
    CHECK(has_app);
    CHECK(has_core);
    // app 域定义恰一次（唯一定义点，split_L1 v1.1 补正第 5 条）
    {
        const std::string src = ReadSourceOrEmpty(root / "include/app/engine_config.h");
        REQUIRE_FALSE(src.empty());
        size_t count = 0;
        for (const std::string& line : StripCommentLines(src)) {
            if (std::regex_search(line, def_re)) {
                ++count;
            }
        }
        CHECK(count == 1u);
        // 全限定异域核对：定义宿主命名空间为 engine::app（非 engine::core）
        CHECK(src.find("namespace engine::app") != std::string::npos);
    }
    // core 域定义宿主命名空间为 engine::core（同名异域，裁定锚①）
    {
        const std::string src = ReadSourceOrEmpty(root / "include/core/runtime.hpp");
        REQUIRE_FALSE(src.empty());
        CHECK(src.find("namespace engine::core") != std::string::npos);
    }
}
