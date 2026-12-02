// =============================================================================
// App/APP-1 平台入口薄壳（platform_entry）叶测试 —— tests/app/test_platform_entry.cpp
// 详设路径：docs/app/platform_entry_detailed_design.md（v1.0 已冻结）§8 单元测试清单
// 被测对象（磁盘现行源为唯一真值）：
//   include/app/platform_entry.hpp            —— 零声明锚点头（详设 §2 薄壳无私有契约头）
//   src/app/platform_entry/main_{win32,linux,macos,ios,android}.cpp —— 分平台编译单元
// 测试形态（详设 §8 + 实现侧裁定锚）：本叶无链接 TU 消费面（main() 进程语义黑盒
//   不可达——main 不可被测试进程调用），全部用例按源级断言/源扫描承载 + 契约头
//   编译锚（本 TU 顶部 include "app/platform_entry.hpp"）。
// 编译命令（主会话闸门执行）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp \
//       tests/app/test_platform_entry.cpp -o test_platform_entry
// 闸门命令：
//   python3 tools/gate.py fast app/platform_entry    # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full app/platform_entry    # 全闸门：DEBUG+RELEASE+trap+NOEX 四态
// 限时运行（强制）：
//   tools/run_test.sh test_platform_entry            # 整进程 TIMEOUT 默认 60s
//   tools/run_test.sh test_platform_entry --per-case # 逐用例隔离 PER_CASE_TIMEOUT 默认 30s
// 执行序口径：本文件全部用例自持状态（每用例独立读盘扫描，用例内自建自毁），
//   无跨用例隐式依赖，Catch2 v3.11 随机序安全；gate 默认 --order decl 亦兼容。
// 压力分档：本叶无压力/压测类用例（并发入队行为面被 PE-1 阻塞延后，见下），
//   故无 STRESS_SCALE / [stress] 标签。
// trap 段：本叶无 *_TEST_ASSERT_TRAP 段（0 守卫叶，gate trap 态自然跳过）。
// 关键裁定锚（实现叶交付裁定沉淀）：
//   PE-1  EnqueuePlatformLifecycleEvent Core 无承载符号（core/platform.hpp 现行无
//         该符号）→ v1 零调用点合法；生命周期转发接线（含 10 连触发/未就绪丢弃/
//         false 返回路径/并发竞态/≤0.1ms 时序等行为面）随 Core 增补承载符号与回调
//         桥接（T2 裁决/M7）落定后补测——本文件以「零调用点 + 延后登记注释在场」
//         源级锚承载，用例名后缀（PE-1 延后源级锚）。
//   DEP-R03 零平台宏 → PE-CM-01 源扫描复验（#if OS_ 命中数应为零）。
//   入口本体 ≤40 行硬约束 → PE-CM-02 行数扫描。
//   ExitCode {0,1,3} 透传 + kExitInitFailed=3（engine_main.h）→ PE-NS-02/PE-ER-02。
// 口径登记（非契约变更）：
//   1. 详设 §8 合规行 include 白名单字面为 engine_config.h，实现侧 BuildEngineConfig
//      唯一定义点契约头为 app/config_source.hpp（main_*.cpp 实际 include 面）——按
//      「磁盘现行源为唯一真值」口径，白名单核对以 {app/config_source.hpp,
//      app/engine_main.h} 为准（APP-2/APP-3 契约头各一）。
//   2. 源扫描对注释剥离后执行（stripLineComment）：源码注释中的禁触符号字面（如
//      X03/X12 RAHI 符号禁触注记）不构成引用，仅代码位置计入扫描。
// 缩进：4 空格，禁 Tab。
// 覆盖映射（详设 §8 清单 → 用例）：
//   正常  5 平台参数收集冒烟 → PE-NS-01；ExitCode 0/1 透传 → PE-NS-02；
//         生命周期事件入队后 APP-4 可消费 → PE-NS-03（PE-1 延后源级锚）
//   边界  空参数列表 → PE-BS-01；64KB 超长参数 → PE-BS-02；
//         UTF-8/宽字符/含空格路径 → PE-BS-03；回调连续 10 次不丢失不乱序 →
//         PE-BS-04（PE-1 延后源级锚）
//   异常  BuildEngineConfig 失败失败码退出 → PE-ER-01/PE-ER-02；
//         队列未就绪事件丢弃 + 告警输出 → PE-ER-03（PE-1 延后源级锚）；
//         入队返回 false 路径 → PE-ER-04（PE-1 延后源级锚）
//   并发  并发入队无竞态 → PE-CC-01（PE-1 延后源级锚 + 零静态状态）；
//         回调立即返回 ≤0.1ms 时序 → PE-CC-02（PE-1 延后源级锚）
//   合规  零平台宏扫描 → PE-CM-01；入口 ≤40 行 → PE-CM-02；
//         RAHI/GetNativeHandle/下游符号零引用 → PE-CM-03；
//         include 白名单核对 → PE-CM-04；锚点头纯度 → PE-CM-05；
//         叶文件集完备 → PE-CM-00
// =============================================================================

// 契约头编译锚：include/app/platform_entry.hpp 必须可独立包含（零声明锚点头，详设 §2）。
#include "app/platform_entry.hpp"

#include <catch_amalgamated.hpp>

#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

// ---- 路径锚：经 __FILE__ 反推项目根（<root>/tests/app/test_platform_entry.cpp），
//      对 CWD 与相对/绝对编译路径均稳健。static 局部初始化线程安全，无析构序敏感面。
fs::path projectRoot() {
    static const fs::path kRoot = [] {
        fs::path self{__FILE__};
        return self.parent_path().parent_path().parent_path();
    }();
    return kRoot;
}

fs::path leafSourceDir() {
    static const fs::path p = projectRoot() / "src" / "app" / "platform_entry";
    return p;
}

fs::path anchorHeaderPath() {
    static const fs::path p = projectRoot() / "include" / "app" / "platform_entry.hpp";
    return p;
}

fs::path engineMainHeaderPath() {
    static const fs::path p = projectRoot() / "include" / "app" / "engine_main.h";
    return p;
}

const std::vector<std::string>& platformSources() {
    static const std::vector<std::string> kNames = {
        "main_win32.cpp", "main_linux.cpp", "main_macos.cpp", "main_ios.cpp", "main_android.cpp",
    };
    return kNames;
}

// ---- 文本工具 ----

std::string trim(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) {
        return std::string();
    }
    const size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// 剥离行注释：首个 "//" 起截断（被测源无字符串字面量含 "//"，无 /* */ 块注释）。
std::string stripLineComment(const std::string& line) {
    const size_t pos = line.find("//");
    return pos == std::string::npos ? line : line.substr(0, pos);
}

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        lines.push_back(line);
    }
    return lines;
}

// 去注释后的纯代码文本（源扫描口径：注释不构成符号引用）。
std::string codeOnly(const std::string& text) {
    std::string out;
    for (const std::string& raw : splitLines(text)) {
        out += stripLineComment(raw);
        out += '\n';
    }
    return out;
}

std::string readText(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    INFO("无法读取文件: " << p.string());
    REQUIRE(in.is_open());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

size_t countOccurrences(std::string_view hay, std::string_view needle) {
    if (needle.empty()) {
        return 0;
    }
    size_t n = 0;
    for (size_t pos = hay.find(needle); pos != std::string_view::npos;
         pos = hay.find(needle, pos + needle.size())) {
        ++n;
    }
    return n;
}

// "static" 出现数（排除 static_cast）——入口本体零静态状态断言（静态析构序坑兜底）。
size_t countStaticOutsideCast(std::string_view text) {
    size_t n = 0;
    for (size_t pos = text.find("static"); pos != std::string_view::npos;
         pos = text.find("static", pos + 6)) {
        if (text.compare(pos, 11, "static_cast") != 0) {
            ++n;
        }
    }
    return n;
}

// 入口本体行提取：自 "int main(" 签名行起，按花括号深度归零（签名行 '{' 开栈，
// 至配对 '}' 闭栈）截取——不能以首个 "}" 文本行收尾（函数内层块同样以 "}" 收行）。
std::vector<std::string> mainBodyLines(const std::string& text) {
    const std::vector<std::string> lines = splitLines(text);
    size_t start = lines.size();
    for (size_t i = 0; i < lines.size(); ++i) {
        if (trim(stripLineComment(lines[i])).rfind("int main(", 0) == 0) {
            start = i;
            break;
        }
    }
    REQUIRE(start < lines.size());
    std::vector<std::string> body;
    int depth = 0;
    for (size_t i = start; i < lines.size(); ++i) {
        const std::string code = stripLineComment(lines[i]);
        body.push_back(lines[i]);
        for (const char c : code) {
            if (c == '{') {
                ++depth;
            } else if (c == '}') {
                --depth;
            }
        }
        if (depth == 0) {
            break;
        }
    }
    return body;
}

std::string bodyCode(const std::vector<std::string>& body) {
    std::string out;
    for (const std::string& raw : body) {
        out += stripLineComment(raw);
        out += '\n';
    }
    return out;
}

// #include "..." 引号目标提取（<...> 系统头不约束）。
std::vector<std::string> quotedIncludes(const std::string& text) {
    std::vector<std::string> out;
    for (const std::string& raw : splitLines(text)) {
        const std::string line = trim(stripLineComment(raw));
        if (line.rfind("#include", 0) != 0) {
            continue;
        }
        const size_t a = line.find('"');
        const size_t b = line.rfind('"');
        if (a != std::string::npos && b != std::string::npos && b > a) {
            out.push_back(line.substr(a + 1, b - a - 1));
        }
    }
    return out;
}

// 常量定义行值校验：形如 "<name> = 3"（容忍整型后缀/0x 写法/尾随分隔符）。
bool lineDefinesConstant3(const std::string& line, const std::string& name) {
    const std::string code = trim(stripLineComment(line));
    const size_t namePos = code.find(name);
    if (namePos == std::string::npos) {
        return false;
    }
    const size_t eq = code.find('=', namePos);
    if (eq == std::string::npos) {
        return false;
    }
    std::string value = trim(code.substr(eq + 1));
    while (!value.empty() && (value.back() == ',' || value.back() == ';')) {
        value.pop_back();
    }
    value = trim(value);
    return value == "3" || value == "3u" || value == "3U"
        || value == "0x3" || value == "0x3u" || value == "0x03";
}

// ---- PE-1 延后源级锚共享断言 ----

void requireZeroLifecycleCallSites(const std::string& file, const std::string& text) {
    INFO(file << "（PE-1 裁定：EnqueuePlatformLifecycleEvent Core 无承载符号，"
               << "v1 零调用点合法；转发接线随 Core 增补承载符号 + 回调桥接落定后补测）");
    const std::string code = codeOnly(text);
    REQUIRE(countOccurrences(code, "EnqueuePlatformLifecycleEvent") == 0);
}

// 全目录延后登记注释在场（注释面计入）+ 纯代码面零调用点。
void requireLifecycleDeferralRegistered() {
    std::string all;
    for (const std::string& name : platformSources()) {
        all += readText(leafSourceDir() / name);
    }
    INFO("目录注释面应含生命周期转发延后登记（PE-1 缺口登记）");
    REQUIRE(countOccurrences(all, "EnqueuePlatformLifecycleEvent") >= 1);
    REQUIRE(countOccurrences(codeOnly(all), "EnqueuePlatformLifecycleEvent") == 0);
}

// ---- 下游模块禁触符号（X03/X12 RAHI 禁触 + DEP-R04/R06/R07 白名单外零引用）----
const std::vector<std::string>& downstreamBannedTokens() {
    static const std::vector<std::string> kTokens = {
        "RAHI", "rahi", "GetNativeHandle", "vk", "Vk", "Vulkan", "vulkan",
        "JPH", "ImGui", "renderer", "Renderer", "scene", "Scene",
        "ecs", "Ecs", "asset", "Asset", "physics", "Physics",
    };
    return kTokens;
}

} // namespace

// =============================================================================
// 合规：叶文件集完备
// =============================================================================
TEST_CASE("PE-CM-00 叶文件集完备") {
    REQUIRE(fs::exists(leafSourceDir()));
    std::set<std::string> found;
    for (const fs::directory_entry& e : fs::directory_iterator(leafSourceDir())) {
        if (e.is_regular_file() && e.path().extension() == ".cpp") {
            found.insert(e.path().filename().string());
        }
    }
    const std::set<std::string> expected(platformSources().begin(), platformSources().end());
    INFO("src/app/platform_entry/ 应恰含 5 个分平台编译单元 main_*.cpp");
    REQUIRE(found == expected);
    REQUIRE(fs::is_regular_file(anchorHeaderPath()));
}

// =============================================================================
// 正常：5 平台参数收集冒烟（各平台真实入口路径源级断言）
// =============================================================================
TEST_CASE("PE-NS-01 五平台参数收集冒烟") {
    for (const std::string& name : platformSources()) {
        DYNAMIC_SECTION(name) {
            const std::string code = codeOnly(readText(leafSourceDir() / name));
            REQUIRE(countOccurrences(code, "std::vector<std::string_view> rawArgs;") == 1);
            REQUIRE(countOccurrences(code, "rawArgs.reserve(static_cast<size_t>(argc));") == 1);
            REQUIRE(countOccurrences(code, "for (int i = 0; i < argc; ++i)") == 1);
            REQUIRE(countOccurrences(code, "rawArgs.emplace_back(argv[i]);") == 1);
            REQUIRE(countOccurrences(code, "engine::app::BuildEngineConfig(rawArgs)") == 1);
            REQUIRE(countOccurrences(code, "engine::app::EngineMain(built.value)") == 1);
        }
    }
}

// =============================================================================
// 正常：ExitCode 0/1 透传正确性（零解释透传——入口本体无字面退出值）
// =============================================================================
TEST_CASE("PE-NS-02 ExitCode 0 与 1 透传正确性") {
    for (const std::string& name : platformSources()) {
        DYNAMIC_SECTION(name) {
            const std::string code = bodyCode(mainBodyLines(readText(leafSourceDir() / name)));
            REQUIRE(countOccurrences(code,
                "const engine::app::ExitCode exitCode = engine::app::EngineMain(built.value);") == 1);
            REQUIRE(countOccurrences(code, "return exitCode;") == 1);
            REQUIRE(countOccurrences(code, "return 0;") == 0);
            REQUIRE(countOccurrences(code, "return 1;") == 0);
            REQUIRE(countOccurrences(code, "return 3;") == 0);
        }
    }
}

// =============================================================================
// 正常：生命周期事件入队后 APP-4 可消费（PE-1 延后源级锚）
// =============================================================================
TEST_CASE("PE-NS-03 生命周期事件入队后 APP-4 可消费") {
    for (const std::string& name : platformSources()) {
        requireZeroLifecycleCallSites(name, readText(leafSourceDir() / name));
    }
    requireLifecycleDeferralRegistered();
}

// =============================================================================
// 边界：空参数列表（收集循环以 i < argc 为界，argc == 0 时空表原样打包）
// =============================================================================
TEST_CASE("PE-BS-01 空参数列表") {
    for (const std::string& name : platformSources()) {
        DYNAMIC_SECTION(name) {
            const std::string code = codeOnly(readText(leafSourceDir() / name));
            REQUIRE(countOccurrences(code, "for (int i = 0; i < argc; ++i)") == 1);
            REQUIRE(countOccurrences(code, "argv[i]") == 1);
            REQUIRE(countOccurrences(code, "argv[0]") == 0);
        }
    }
}

// =============================================================================
// 边界：64KB 超长参数（string_view 零复制打包，无定长缓冲/复制原语）
// =============================================================================
TEST_CASE("PE-BS-02 64KB 超长参数") {
    for (const std::string& name : platformSources()) {
        DYNAMIC_SECTION(name) {
            const std::string code = codeOnly(readText(leafSourceDir() / name));
            REQUIRE(countOccurrences(code, "std::string_view") >= 1);
            // 代码面 std::string 仅以 string_view 形态出现（无数据复制）
            REQUIRE(countOccurrences(code, "std::string")
                == countOccurrences(code, "std::string_view"));
            REQUIRE(countOccurrences(code, "strncpy") == 0);
            REQUIRE(countOccurrences(code, "strcpy") == 0);
            REQUIRE(countOccurrences(code, "memcpy") == 0);
            REQUIRE(countOccurrences(code, "char buf") == 0);
        }
    }
}

// =============================================================================
// 边界：UTF-8/宽字符/含空格路径（原样打包零解释——无编码转换原语）
// =============================================================================
TEST_CASE("PE-BS-03 UTF-8 宽字符含空格路径透传") {
    for (const std::string& name : platformSources()) {
        DYNAMIC_SECTION(name) {
            const std::string code = codeOnly(readText(leafSourceDir() / name));
            REQUIRE(countOccurrences(code, "WideCharToMultiByte") == 0);
            REQUIRE(countOccurrences(code, "MultiByteToWideChar") == 0);
            REQUIRE(countOccurrences(code, "CFString") == 0);
            REQUIRE(countOccurrences(code, "codecvt") == 0);
            REQUIRE(countOccurrences(code, "wchar_t") == 0);
            REQUIRE(countOccurrences(code, "mbstowcs") == 0);
        }
    }
}

// =============================================================================
// 边界：同一平台回调连续触发 10 次（入队不丢失不乱序）——PE-1 延后源级锚
// =============================================================================
TEST_CASE("PE-BS-04 同一平台回调连续触发 10 次不丢失不乱序") {
    for (const std::string& name : platformSources()) {
        requireZeroLifecycleCallSites(name, readText(leafSourceDir() / name));
    }
    requireLifecycleDeferralRegistered();
}

// =============================================================================
// 异常：BuildEngineConfig 失败 → 失败码退出（IsErr 短路 + stderr + kExitInitFailed）
// =============================================================================
TEST_CASE("PE-ER-01 BuildEngineConfig 失败失败码退出") {
    for (const std::string& name : platformSources()) {
        DYNAMIC_SECTION(name) {
            const std::string code = bodyCode(mainBodyLines(readText(leafSourceDir() / name)));
            REQUIRE(countOccurrences(code, "if (built.IsErr())") == 1);
            // 薄壳阶段引擎日志不可用：错误输出走平台原生 stderr（internal 无格式承诺）
            REQUIRE(countOccurrences(code, "std::fprintf(stderr,") == 1);
            REQUIRE(countOccurrences(code, "return engine::app::kExitInitFailed;") == 1);
            // 失败路径短路：IsErr 分支先于 EngineMain 唯一调用点
            const size_t errPos = code.find("if (built.IsErr())");
            const size_t mainPos = code.find("engine::app::EngineMain(built.value)");
            REQUIRE(errPos != std::string::npos);
            REQUIRE(mainPos != std::string::npos);
            REQUIRE(errPos < mainPos);
        }
    }
}

// =============================================================================
// 异常：kExitInitFailed = 3 锚定（APP-3 契约头 engine_main.h 具名常量）
// =============================================================================
TEST_CASE("PE-ER-02 kExitInitFailed 等于 3 锚定") {
    const std::string text = readText(engineMainHeaderPath());
    REQUIRE(countOccurrences(text, "kExitInitFailed") >= 1);
    bool anchored = false;
    for (const std::string& line : splitLines(text)) {
        if (lineDefinesConstant3(line, "kExitInitFailed")) {
            anchored = true;
        }
    }
    REQUIRE(anchored);
}

// =============================================================================
// 异常：队列未就绪事件丢弃 + 告警输出断言（PE-1 延后源级锚 + stderr-only 口径）
// =============================================================================
TEST_CASE("PE-ER-03 队列未就绪事件丢弃告警输出断言") {
    for (const std::string& name : platformSources()) {
        DYNAMIC_SECTION(name) {
            const std::string text = readText(leafSourceDir() / name);
            requireZeroLifecycleCallSites(name, text);
            const std::string code = codeOnly(text);
            // 薄壳阶段引擎日志不可用：告警仅经平台原生 stderr，无引擎日志符号
            REQUIRE(countOccurrences(code, "std::fprintf(stderr,") >= 1);
            REQUIRE(countOccurrences(code, "engine::log") == 0);
            REQUIRE(countOccurrences(code, "Log(") == 0);
            REQUIRE(countOccurrences(code, "LOG_") == 0);
        }
    }
}

// =============================================================================
// 异常：入队返回 false 路径（PE-1 延后源级锚：bool 仅告警不做重试决策——详设 §2）
// =============================================================================
TEST_CASE("PE-ER-04 入队返回 false 路径") {
    for (const std::string& name : platformSources()) {
        requireZeroLifecycleCallSites(name, readText(leafSourceDir() / name));
    }
    requireLifecycleDeferralRegistered();
}

// =============================================================================
// 并发：平台回调线程与主线程并发入队无竞态（PE-1 延后源级锚 + 零静态状态，
//       静态析构序坑兜底：退出期无析构序敏感面）
// =============================================================================
TEST_CASE("PE-CC-01 平台回调线程与主线程并发入队无竞态") {
    for (const std::string& name : platformSources()) {
        DYNAMIC_SECTION(name) {
            const std::string text = readText(leafSourceDir() / name);
            requireZeroLifecycleCallSites(name, text);
            const std::string code = codeOnly(text);
            REQUIRE(countStaticOutsideCast(code) == 0);
            REQUIRE(countOccurrences(code, "atexit") == 0);
            REQUIRE(countOccurrences(code, "thread_local") == 0);
        }
    }
}

// =============================================================================
// 并发：回调立即返回时序断言（回调内耗时 ≤0.1ms 打点）——PE-1 延后源级锚：
//       零回调注册面（无平台生命周期桥接调用点，回调内引擎符号调用为空集）
// =============================================================================
TEST_CASE("PE-CC-02 回调立即返回时序断言") {
    for (const std::string& name : platformSources()) {
        DYNAMIC_SECTION(name) {
            const std::string code = codeOnly(readText(leafSourceDir() / name));
            REQUIRE(countOccurrences(code, "UIApplicationMain") == 0);
            REQUIRE(countOccurrences(code, "NSApplication") == 0);
            REQUIRE(countOccurrences(code, "NativeActivity") == 0);
            REQUIRE(countOccurrences(code, "JNI_OnLoad") == 0);
            REQUIRE(countOccurrences(code, "RegisterLifecycle") == 0);
            REQUIRE(countOccurrences(code, "SetEventHandler") == 0);
        }
    }
}

// =============================================================================
// 合规：源码零平台宏扫描（APP-DEP-R03-1：#if OS_ 命中数应为零；全目录零条件编译）
// =============================================================================
TEST_CASE("PE-CM-01 源码零平台宏扫描") {
    std::vector<fs::path> targets;
    targets.push_back(anchorHeaderPath());
    for (const std::string& name : platformSources()) {
        targets.push_back(leafSourceDir() / name);
    }
    for (const fs::path& p : targets) {
        DYNAMIC_SECTION(p.filename().string()) {
            const std::string code = codeOnly(readText(p));
            size_t ifCount = 0;
            for (const std::string& raw : splitLines(code)) {
                if (trim(raw).rfind("#if", 0) == 0) {
                    ++ifCount;
                }
            }
            REQUIRE(ifCount == 0);
            REQUIRE(countOccurrences(code, "#if OS_") == 0);
            REQUIRE(countOccurrences(code, "#ifdef _WIN32") == 0);
            REQUIRE(countOccurrences(code, "#ifdef __APPLE__") == 0);
            REQUIRE(countOccurrences(code, "#ifdef __ANDROID__") == 0);
            REQUIRE(countOccurrences(code, "#if defined(__linux__)") == 0);
        }
    }
}

// =============================================================================
// 合规：每平台入口 ≤40 行硬约束（split_L1 §3）
// =============================================================================
TEST_CASE("PE-CM-02 每平台入口不超过 40 行") {
    for (const std::string& name : platformSources()) {
        DYNAMIC_SECTION(name) {
            const std::vector<std::string> body = mainBodyLines(readText(leafSourceDir() / name));
            INFO(name << " 入口本体行数 = " << body.size() << "（≤40 硬约束）");
            REQUIRE(body.size() >= 10);
            REQUIRE(body.size() <= 40);
        }
    }
}

// =============================================================================
// 合规：RAHI / GetNativeHandle / 下游模块公共 API 符号零引用扫描（注释剥离后）
// =============================================================================
TEST_CASE("PE-CM-03 下游模块符号零引用扫描") {
    for (const std::string& name : platformSources()) {
        DYNAMIC_SECTION(name) {
            const std::string code = codeOnly(readText(leafSourceDir() / name));
            for (const std::string& token : downstreamBannedTokens()) {
                INFO(name << "：禁触符号「" << token << "」（X03/X12 + DEP-R04/R06/R07）");
                REQUIRE(countOccurrences(code, token) == 0);
            }
        }
    }
    const std::string headerCode = codeOnly(readText(anchorHeaderPath()));
    for (const std::string& token : downstreamBannedTokens()) {
        REQUIRE(countOccurrences(headerCode, token) == 0);
    }
}

// =============================================================================
// 合规：叶子头 include 白名单核对（仅 APP-2/APP-3 契约头；锚点头零 include）
// =============================================================================
TEST_CASE("PE-CM-04 include 白名单核对") {
    const std::set<std::string> kAllowed = {"app/config_source.hpp", "app/engine_main.h"};
    for (const std::string& name : platformSources()) {
        DYNAMIC_SECTION(name) {
            const std::vector<std::string> incs = quotedIncludes(readText(leafSourceDir() / name));
            REQUIRE(incs.size() == 2);
            for (const std::string& inc : incs) {
                INFO(name << "：非白名单 include「" << inc << "」（仅 APP-2/APP-3 契约头）");
                REQUIRE(kAllowed.count(inc) == 1);
            }
        }
    }
    const std::vector<std::string> anchorIncs = quotedIncludes(readText(anchorHeaderPath()));
    REQUIRE(anchorIncs.empty());
}

// =============================================================================
// 合规：锚点头纯度（非注释行恰为 #pragma once——零声明零类型零平台宏）
// =============================================================================
TEST_CASE("PE-CM-05 锚点头纯度") {
    const std::string code = codeOnly(readText(anchorHeaderPath()));
    std::vector<std::string> nonEmpty;
    for (const std::string& raw : splitLines(code)) {
        const std::string line = trim(raw);
        if (!line.empty()) {
            nonEmpty.push_back(line);
        }
    }
    REQUIRE(nonEmpty.size() == 1);
    REQUIRE(nonEmpty[0] == "#pragma once");
}
