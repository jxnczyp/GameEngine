// =============================================================================
// Asset/asset·persistence 叶（AS-9 序列化/清单/块索引持久化面）· 单元测试
// 依据：docs/asset/persistence_detailed_design.md（v1.1，冻结落卷 2026-11-29 批次 3）
//       §8 单元测试清单（权威，逐条覆盖）
// 被测面（只读禁改）：include/asset/persistence.hpp 公共契约 + src/asset/persistence.cpp
//       实现（D1 schema 布局物理承载于本头；D2 CorruptData 申请记法；D3 清单全量
//       驻留；D4 BlockEntry.asset；D5 BlockTable 视图；D6 整文件读 + 内存切片）
// harness 风格：同构 tests/asset/test_guid.cpp / tests/core/test_platform.cpp
//       （Catch2 amalgamated 自带 main / "asset_ps.tNN" 命名 / 用例 ↔ §8 清单映射
//       头注 / 4 空格缩进 / steady_clock 截止纪律）
// 替身 TU 口径：无——真值 TU 入链（src/asset/persistence.cpp + src/asset/guid.cpp
//       + core 全量；GuidFromString/GuidToString/AssetContentHash 用 AS-1 真值；
//       FileSystem 原语 platform.cpp 真值）；零替身段。

// ============================ 运行口径声明（强制） ===========================
// 1. [IO] 线程标注（THR-R04）：被测叶全部读写面为 [IO]；本 TU 全部用例主线程经
//    core::platform_detail::MarkCurrentThreadAsIO() 登记 IO 线程身份（persistence
//    内部 FileSystem 阻塞原语 DEBUG 违规断言的前置），并发 worker 线程各自登记。
//    测试主体单线程语义；无等待型轮询循环（并发用例 = worker 有界轮数 + join +
//    steady_clock 截止超时置失败标志）。
// 2. 临时目录 fixture 策略：
//      ① 文件类用例（清单/.guid/资产文件）= /tmp 注册区 TempDir
//        （fs::temp_directory_path + pid + 序号，RAII 收口清理；
//        tests/core/test_platform.cpp TempDir 先例同构）；
//      ② Init 扫描面（ScanGuidRegistry 扫描根 = core::Paths::AssetsRoot() 具象化，
//        无 root 注入参数）= AssetsRoot 注册区（约定运行根 build/bin 下 →
//        build/assets，测试专用注册区纪律）：ScanFixture 构造时清空既有条目、
//        析构收口清理（目录由本 fixture 创建则整目录移除）。
//    测试产物一律落 /tmp 或 build/ 注册区，用例收口清理，零仓库残留。
// 3. 双模式兼容：全部用例自持 fixture（零跨用例依赖、零声明序耦合），整进程与
//    --per-case 两种运行模式均成立，无需 --order decl。
// 4. 时间限制（强制）：全部执行经 tools/run_test.sh 限时；并发用例一律
//    steady_clock 截止时间退出（超时置失败标志），无无限阻塞等待；任何 TIMEOUT
//    视为测试失败：
//      tools/run_test.sh build/bin/test_persistence             # 整进程 60s
//      tools/run_test.sh build/bin/test_persistence --per-case  # 逐用例 30s
// 5. 直修背景锚定：KtexMipMeta 尺寸锚 32B（主会话直修勘误——4×u32+2×u64=32B，
//    详设无 24 字面真值）；D2 kErrorAssetCorruptData=0x0005'000A 申请记法（未占号，
//    guardian 闸门）——CorruptData 断言按实现当前常量锚定并注记「待批码」；
//    R-S5 const Data const_cast ×3（实现侧缝适配，测试侧零感知）；
//    gate 直修 2026-12-02（主会话直修，测试侧语义零变更）：17 处
//    `const core::Result<T>` 声明去 const——const 传播使 `value.Free()`
//    （非 const 成员，MemFree 归还语义禁 const 化）编译失败；仅改声明
//    限定符，Free 调用点与断言零改动。

// ============================ 编译命令（主会话执行） =========================
// 真值闭包（persistence.cpp + guid.cpp + core 全量；零第三方/零 math/零 RAHI）：
//   mkdir -p build/bin
//   clang++ -std=c++20 -Iinclude -Itests/third_party -pthread \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_persistence.cpp \
//     src/asset/persistence.cpp src/asset/guid.cpp \
//     src/core/*.cpp src/core/*/*.cpp \
//     -o build/bin/test_persistence
// trap 变体（DEBUG 断言触发段，单独 TU 编译 + 逐用例名过滤运行，期望 SIGABRT
// 退出码 134 / 信号 -6 = 通过；默认构建不编译本段）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -pthread \
//     -DASSET_PERSISTENCE_TEST_ASSERT_TRAP \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_persistence.cpp \
//     src/asset/persistence.cpp src/asset/guid.cpp \
//     src/core/*.cpp src/core/*/*.cpp \
//     -o build/bin/test_persistence_trap
// 闸门（主会话执行）：
//   python3 tools/gate.py fast asset/persistence   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full asset/persistence   # 全闸门：DEBUG+RELEASE+trap 三态

// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常① .guid 读写往返（经 AS-1 文本规范）→ t03
// 正常② 清单解析/ResolveAsset 全集命中 → t05（乱序注册 → guid 字典序冻结二分全命中）
// 正常③ 块表解析（序号单调断言）→ t05（3 块严格单调 + 单块资产 + 字段全对账）
// 正常④ ReadBlock/ReadAssetBlob 校验通过链 → t08/t09（整文件读 + 内存切片逐字节）
// 正常⑤ Dev/Shipping 两扫描形态各自正确 → t12/t13/t14
// 边界① 块大小 16MB 对齐边界（恰满/越界）→ t10
// 边界② 单块资产 → t05（C 单块）/0 块拒绝 → t06（块长 0）+ t11（非分块 NotChunked）
// 边界③ 10 万条目清单索引驻留与 p99 → t16（p99 <1µs + 构建耗时总预算）
// 边界④ .guid 校验位边界（位翻转即失败）→ t04
// 异常① .guid 校验位不匹配上抛（写路径自愈零出现断言）→ t04
// 异常② 块 checksum 翻转 → CorruptData → t09
// 异常③ 清单版本不支持 → VersionMismatch（不降级）→ t06
// 异常④ 非分块资产请求块表 → 0x0005'0009 NotChunked 具名失败（W-A2 决议 A）→ t11
// 异常⑤ 清单缺失 → Init 失败链 → t07
// 异常⑥ .guid 缺失：开发期重建/发布期 NotFound 两态 → t12（重建位【DEF-1 已闭环】）/
//        t13（Shipping NotFound 不重建）
// 并发① 多 IO 线程并发 ResolveAsset/ReadBlock（只读映射安全）→ t15（TSAN 归全闸门）
// 并发② 写面单线程断言（WriteGuidMeta 并发调用拒绝）→ trap 段（DEBUG KASSERT abort）
// 并发③ GuidIndex 移交后本叶零持有断言 → t13（独立缓冲 + Free 幂等行为面）
// 性能① ResolveAsset p99 <1µs @10 万条目 → t16；扫描万级元文件耗时 → t17；
//        ≥800MB/s 吞吐 / checksum 劣化 <10% → 口径-5（集成期 AS-3 共担压测）
// 集成 → 口径-7（跨模块链路归集成期；本 TU 原语级对账：块表→ReadBlock 链 t09、
//        WriteGuidMeta 固化 t03、GuidIndex 移交 t12/t13、AS-1 文本往返闭环 t03）
// 合规 → 口径-6（静态扫描归主会话闸门；本 TU 承接 t01 常量镜像 + t04 行为级）

// ================== 缺陷/口径登记（比对设计契约 vs 实现） ====================
// DEF-1（中高·返修项，代码比对确认，src/asset/persistence.cpp:437-448）：
//   开发期 .guid 缺失重建写路径错误——重建分支 WriteGuidMeta(pathBuf) 的 pathBuf =
//   JoinPath(root, entry.fileName)（资产文件本体路径），.guid 元文本
//   ("<guid32> <chk16>\n" 50B) 覆盖资产文件内容（数据破坏）；且 <file>.guid 元文件
//   未产出（meta 在席分支 :426-427 的 nameBuf = fileName + ".guid" 构造未被重建
//   分支复用）。契约：详设 §8「.guid 缺失重建（从清单/内容哈希重建并提示）」+
//   §4.1 开发期扫描「缺失项走 §5 重建位」——重建对象 = .guid 元文件，资产文件为
//   只读数据源（§3 只读借用/禁写穿透语义域）。连锁：重建后再次扫描因资产内容被毁
//   → GenerateGuidFromContent(元文本) ≠ 清单 guid → kErrorAssetCorruptData
//   （重建位自毁死循环）。返修方向：重建分支写 root/nameBuf（.guid 路径）。
//   【已闭环 2026-12-02】返修落盘验证通过（persistence.cpp:415-452：pathBuf 恒定
//   = <file>.guid 元文件路径 + 新增 assetBuf 专载资产只读数据源；WriteGuidMeta
//   写元文件，资产文件逐字节不动）——t12 重建子段已按设计契约口径断言：资产文件
//   逐字节不变 + <file>.guid 产出 + 再次扫描无 CorruptData（自毁死循环链消除）。
// 口径-2（低·对齐项）：块序号 1 基——解析器 lastBlockIndex 初值 0 + index ≤
//   lastBlockIndex 单调校验 ⇒ 首块 index=0 被「块序号单调破坏」拒绝
//   （persistence.cpp:240/247）。详设 §2 BlockTable.index 仅约束「序号单调」，未
//   规定基；若 AS-3/AS-10 写出侧按 0 基编号将全量清单解析失败。当前按实现 1 基
//   锚定（t06 子段「首块 index 0」+ t05 块表 index 从 1 起），AS-3 写出侧对齐项。
// 口径-3（注记）：「0 块声明」形式不存在（实现头注明文）——非分块 = 该 guid 零
//   block 行 → NotChunked；§8 边界「0 块拒绝」经解析器 block length 0 拒绝
//   （t06）+ 非分块请求块表 NotChunked（t11）双面承接。
// 口径-4（D2 注记）：kErrorAssetCorruptData = 0x0005'000A 申请记法（不占号，
//   guardian 闸门）——全部 CorruptData 断言按实现当前常量锚定（t01/t04/t08/t09）。
// 口径-5（性能面）：§8 性能行「≥800MB/s 顺序读吞吐 / checksum 吞吐劣化 <10%」——
//   D6 承载 = 整文件阻塞读 + 内存切片（platform 冻结面无偏移读原语），吞吐公平
//   基准归集成期 AS-3 共担压测（本 TU 无独立计时通道可构造）；本 TU 承接
//   「ResolveAsset p99 <1µs @10 万条目」（t16）+「扫描万级元文件耗时」（t17，
//   预算内完成性）；「10 万条目清单构建耗时」回归基准并入 t16 总预算断言。
// 口径-6（合规行）：§8 合规项（schemaId 顶层零修改/序列化引用全 Guid 文本/
//   stb·tinygltf 零引用/主线程 IO 零出现/「改 .guid 修复」路径零出现/NotChunked
//   编号与 Core §7 登记表对齐）——静态扫描归主会话闸门（test_decoders 同口径）；
//   本 TU 承接 t01 常量/尺寸锚镜像 + t04「写路径自愈零出现」行为级断言。
// 口径-7（集成行）：§8 集成项（AS-3 LoadChunked 块游标/AS-10 布局写出桥/AS-11
//   Init 编排编排链）——跨模块链路归集成期；本 TU 原语级对账承接（见映射「集成」行）。
// 比对结论：DEF-1 已返修闭环（见上）；其余实现行为与冻结契约逐条一致（清单解析全拒绝面/字典序冻结/
//   NotChunked 具名码/VersionMismatch 不降级/校验双段职责/GuidIndex 移交即焚/
//   Free 幂等/ManifestHandle 生命周期 全部对账通过）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include "asset/persistence.hpp"

namespace fs = std::filesystem;
using namespace engine::asset;
namespace core = engine::core;

namespace {

using core::u32;
using core::u64;
using core::u8;
using Clock = std::chrono::steady_clock;

// ---- 错误码预期值（断言一律常量名锚定，禁字面量——2026-12-02 主会话仲裁口径）----
// InvalidParam 断言经 persistence.hpp 权威镜像常量 kErrorAssetInvalidParam
// （= Core 通用段 0x0001'0002；binser kErrorCoreInvalidParam 同值权威名）。
// Core 段 NotFound（0x0001'0005）：include/core 头面未登记常量——本地别名 +
// 注记（tests/core/test_platform.cpp kExpectNotFound 先例同口径）。
constexpr core::ErrorCode kExpectNotFoundCore = 0x0001'0005u;
// memory.cpp 重复 GeneralHeapInit 占位段（test_platform/test_memory 同口径）。
constexpr core::ErrorCode kExpectMemoryInfra = 0x0014u;

// ---- 确定性测试数据源（splitmix64；可复现，无随机源依赖；test_guid 先例）----
class TestPrng {
public:
    explicit TestPrng(u64 seed) noexcept : state_(seed) {}

    u64 Next() noexcept {
        state_ += 0x9e37'79b9'7f4a'7c15ULL;
        u64 z = state_;
        z ^= z >> 30;
        z *= 0xbf58'476d'1ce4'e5b9ULL;
        z ^= z >> 27;
        z *= 0x94d0'49bb'1331'11ebULL;
        z ^= z >> 31;
        return z;
    }

private:
    u64 state_;
};

// ---- 就绪 helper（幂等；整进程/逐用例隔离两种运行模式均成立）----------------
bool EnsureHeapReady() {
    static bool s_ready = false;
    if (s_ready) {
        return true;
    }
    core::AllocProfile profile;
    profile.generalHeapBytes = u64{256} << 20; // 16MB 块边界用例双缓冲 + 10 万条目驻留预算
    profile.emergencyReserveBytes = u64{16} << 20;
    const core::Result<void> r = core::GeneralHeapInit(profile);
    s_ready = r.IsOk() || r.error == kExpectMemoryInfra;
    return s_ready;
}

void EnsureIOMarked() {
    // THR-R04 登记入口：本 TU 主线程承担 FileSystem 阻塞原语调用面
    // （persistence 内部读面经 [IO] 原语，DEBUG 违规断言前置）。
    core::platform_detail::MarkCurrentThreadAsIO();
}

u64 AssetTagLiveBytes() noexcept {
    return core::MemQueryStats(core::MemTag::Asset).liveBytes;
}

// ---- 文本/哈希 helper --------------------------------------------------------
std::string Hex16(u64 v) {
    char buf[17];
    for (int i = 15; i >= 0; --i) {
        buf[i] = "0123456789abcdef"[v & 0xFu];
        v >>= 4;
    }
    buf[16] = '\0';
    return std::string(buf, 16);
}

std::string Guid32(Guid g) {
    return std::string(GuidToString(g).View());
}

u64 HashBytes(const void* p, std::size_t n) {
    return AssetContentHash(std::span<const u8>(static_cast<const u8*>(p), n));
}

// .guid 元文件精确期望文本（WriteGuidMeta 行缓冲 50B = guid32 + ' ' + chk16 + '\n'；
// chk = AssetContentHash(guid 文本)——PS-3 方案 A 短摘要）。
std::string ExpectedGuidMetaText(Guid g) {
    const FixedStr16 t = GuidToString(g);
    std::string s(t.text, FixedStr16::kLength);
    s += ' ';
    s += Hex16(HashBytes(t.text, FixedStr16::kLength));
    s += '\n';
    return s;
}

// ---- fixture 类：/tmp 注册区临时目录（test_platform TempDir 先例同构）--------
class TempDir {
public:
    TempDir() {
        static std::atomic<u32> seq{0};
        path_ = fs::temp_directory_path() /
                ("ps_ut_" + std::to_string(static_cast<long>(::getpid())) + "_" +
                 std::to_string(seq.fetch_add(1)));
        std::error_code ec;
        fs::create_directories(path_, ec);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    const fs::path& path() const { return path_; }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

private:
    fs::path path_;
};

// ---- fixture 类：AssetsRoot 扫描注册区（ScanGuidRegistry 扫描根具象化锚）----
// 纪律：build/assets = 测试专用注册区（运行口径声明 §2②）；构造时清空既有条目，
// 析构收口清理（目录由本 fixture 创建则整目录移除）。
class ScanFixture {
public:
    ScanFixture() {
        root_ = fs::path(std::string(core::Paths::AssetsRoot()));
        std::error_code ec;
        created_ = !fs::exists(root_);
        fs::create_directories(root_, ec);
        Clear();
    }
    ~ScanFixture() {
        std::error_code ec;
        if (created_) {
            fs::remove_all(root_, ec);
        } else {
            Clear();
        }
    }
    const fs::path& root() const { return root_; }

    void Clear() {
        std::error_code ec;
        fs::directory_iterator it(root_, ec);
        if (ec) {
            return;
        }
        for (fs::directory_iterator end; it != end; it.increment(ec)) {
            if (ec) {
                break;
            }
            std::error_code ec2;
            fs::remove_all(it->path(), ec2);
        }
    }

    ScanFixture(const ScanFixture&) = delete;
    ScanFixture& operator=(const ScanFixture&) = delete;

private:
    fs::path root_;
    bool created_ = false;
};

// ---- 清单/资产 fixture 构造 --------------------------------------------------
struct BlockDesc {
    u32 index = 0;
    u64 offset = 0;
    u32 length = 0;
    u64 checksum = 0;
};

struct AssetFixture {
    Guid guid{};
    std::string name;
    std::vector<u8> bytes;
    u64 hash = 0;
    u64 declaredLength = 0; // 0 = 按 bytes.size() 登记（越界实际文件用例覆写）
    std::vector<BlockDesc> blocks;
};

std::vector<u8> MakeBytes(TestPrng& prng, std::size_t len) {
    std::vector<u8> bytes(len);
    for (std::size_t i = 0; i < len; i += 8) {
        const u64 w = prng.Next();
        for (std::size_t j = 0; j < 8 && i + j < len; ++j) {
            bytes[i + j] = static_cast<u8>((w >> (8 * j)) & 0xFFu);
        }
    }
    return bytes;
}

// blockSize = 0 → 非分块；否则按固定块长切分（末块可小），index 从 1 起
// （口径-2：实现 1 基锚定）。
AssetFixture MakeAsset(TestPrng& prng, Guid g, std::string name, std::size_t size,
                       std::size_t blockSize) {
    AssetFixture a;
    a.guid = g;
    a.name = std::move(name);
    a.bytes = MakeBytes(prng, size);
    a.hash = HashBytes(a.bytes.data(), a.bytes.size());
    if (blockSize != 0) {
        u32 index = 1;
        for (std::size_t off = 0; off < size; off += blockSize) {
            const std::size_t len = std::min(blockSize, size - off);
            BlockDesc b;
            b.index = index++;
            b.offset = off;
            b.length = static_cast<u32>(len);
            b.checksum = HashBytes(a.bytes.data() + off, len);
            a.blocks.push_back(b);
        }
    }
    return a;
}

std::string AssetLine(const AssetFixture& a) {
    const u64 length = a.declaredLength != 0 ? a.declaredLength : a.bytes.size();
    return "asset " + Guid32(a.guid) + " file " + a.name + " offset 0 length " +
           std::to_string(length) + " hash " + Hex16(a.hash) + "\n";
}

std::string BlockLine(const AssetFixture& a, const BlockDesc& b) {
    return "block " + Guid32(a.guid) + " index " + std::to_string(b.index) +
           " offset " + std::to_string(b.offset) + " length " + std::to_string(b.length) +
           " checksum " + Hex16(b.checksum) + "\n";
}

// PS-5 方案 A 文本清单：头行 + format + version + 资产/块行（含注释行/空行容忍）。
std::string MakeManifest(const std::vector<AssetFixture>& assets) {
    std::string s = "# kengine asset manifest（PS-5 方案 A 文本形态）\n\n";
    s += "kasset-manifest v1\n";
    s += "format 0x00020100\n";
    s += "version 1\n";
    for (const AssetFixture& a : assets) {
        s += AssetLine(a);
        for (const BlockDesc& b : a.blocks) {
            s += BlockLine(a, b);
        }
        s += "\n";
    }
    return s;
}

// 头三行（variant 拼装用）。
std::string ManifestHeader3(std::string_view version = "1") {
    std::string s = "kasset-manifest v1\nformat 0x00020100\nversion ";
    s += version;
    s += "\n";
    return s;
}

// ---- 引擎真值原语写面（被测叶同源 FileSystem 通道；REQUIRE 断言写成功）------
void WriteBytesViaEngine(const fs::path& p, const void* data, std::size_t n) {
    REQUIRE(core::FileSystem::WriteFileBlocking(
                p.string(), std::span<const u8>(static_cast<const u8*>(data), n)) ==
            core::kErrorOk);
}

void WriteTextViaEngine(const fs::path& p, std::string_view text) {
    WriteBytesViaEngine(p, text.data(), text.size());
}

// ---- 测试侧独立读面（std::ifstream；与被测叶通道交叉核对）--------------------
std::string ReadAllStd(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::vector<std::string> ListNames(const fs::path& dir) {
    std::vector<std::string> names;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; it != end; it.increment(ec)) {
        names.push_back(it->path().filename().string());
    }
    std::sort(names.begin(), names.end());
    return names;
}

bool BytesEqual(const core::OwnedBuffer& b, const std::vector<u8>& ref) {
    return b.size == ref.size() &&
           (ref.empty() || std::memcmp(b.data, ref.data(), ref.size()) == 0);
}

// 并发用例参数：线程数 / 轮数 / steady_clock 截止（时间纪律）。
constexpr int kConcurrentThreads = 4;
constexpr int kConcurrentRounds = 40;
constexpr auto kConcurrentDeadline = std::chrono::seconds(20);

} // namespace

// =============================================================================
// t01 合规锚点：schemaId 子格式登记表 + vCurrent 常量 + 六结构 v1 尺寸锚
//     （头 static_assert 镜像——双保险防头断言被删，test_guid t01 先例）+
//     错误码镜像（NotChunked 0x0005'0009 = W-A2 决议 A 落定占用；CorruptData
//     0x0005'000A = D2 申请记法待批码；InvalidParam/OOM = Core 通用段镜像）。
// =============================================================================
TEST_CASE("asset_ps.t01 合规锚点 schemaId 尺寸锚 错误码镜像") {
    // schemaId 子格式登记表（详设 §7 逐字；顶层 0x0002 = Core §7 权威）。
    STATIC_REQUIRE(kKtexSchemaId == 0x0002'0001u);
    STATIC_REQUIRE(kKmeshSchemaId == 0x0002'0002u);
    STATIC_REQUIRE(kKmatSchemaId == 0x0002'0003u);
    STATIC_REQUIRE(kKanimSchemaId == 0x0002'0004u);
    STATIC_REQUIRE(kManifestSchemaId == 0x0002'0100u);
    STATIC_REQUIRE(kKtexVersionCurrent == 1u);
    STATIC_REQUIRE(kKmeshVersionCurrent == 1u);
    STATIC_REQUIRE(kKmatVersionCurrent == 1u);
    STATIC_REQUIRE(kKanimVersionCurrent == 1u);
    STATIC_REQUIRE(kManifestVersionCurrent == 1u);

    // 逐格式 fourcc（小端 "KTEX"/"KMES"/"KMAT"/"KANI"）。
    STATIC_REQUIRE(kKtexMagic == 0x5845'544Bu);
    STATIC_REQUIRE(kKmeshMagic == 0x5345'4D4Bu);
    STATIC_REQUIRE(kKmatMagic == 0x5441'4D4Bu);
    STATIC_REQUIRE(kKanimMagic == 0x494E'414Bu);

    // 六结构 v1 尺寸锚（字段只增不改位宽守护；KtexMipMeta 32B = 主会话直修勘误锚：
    // 4×u32 + 2×u64 = 32B、8 对齐无填充，详设无 24 字面真值）。
    STATIC_REQUIRE(sizeof(VersionedAssetHeader) == 16);
    STATIC_REQUIRE(sizeof(KtexLayout) == 24);
    STATIC_REQUIRE(sizeof(KtexMipMeta) == 32);
    STATIC_REQUIRE(sizeof(KmeshLayout) == 72);
    STATIC_REQUIRE(sizeof(KmatLayout) == 32);
    STATIC_REQUIRE(sizeof(KanimLayout) == 40);

    // GPU-R05 上传分块联动常量（§9 PS-4：单块 ≤16MB）。
    STATIC_REQUIRE(kMaxBlockBytes == u64{16} * 1024u * 1024u);

    // 错误码镜像（权威值序 = Core §7 分段登记表）。
    STATIC_REQUIRE(kErrorAssetNotFound == 0x0005'0001u);            // Guid 未登记
    STATIC_REQUIRE(kErrorAssetVersionMismatch == 0x0005'0003u);     // 清单版本不支持
    STATIC_REQUIRE(kErrorAssetNotChunked == 0x0005'0009u);          // W-A2 决议 A 落定占用
    STATIC_REQUIRE(kErrorAssetCorruptData == 0x0005'0002u);         // 主会话直修（asset_errors.h 落位裁定）：归位 Core §7 终态 0002——原 D2 申请记法 000A 撤销
    STATIC_REQUIRE(kErrorAssetInvalidParam == 0x0001'0002u);        // Core 通用段镜像
    STATIC_REQUIRE(kErrorAssetOutOfMemory == 0x0001'0001u);         // Core 通用段镜像

    // Init 扫描两形态枚举 + Null 句柄契约。
    STATIC_REQUIRE(static_cast<u8>(RegistryScanMode::Dev) == 0);
    STATIC_REQUIRE(static_cast<u8>(RegistryScanMode::Shipping) == 1);
    STATIC_REQUIRE(ManifestHandle::Null().state == nullptr);
    REQUIRE_FALSE(ManifestHandle::Null().IsValid()); // 主会话直修：IsValid 非 constexpr，STATIC→运行期
}

// =============================================================================
// t02 checksum/hash 算法登记锚：AssetContentHash = FNV-1a 64（与 AS-3 校验段/
//     AS-1 同源，单点登记）——已发布测试向量 + 登记常量独立参考实现 + 扰动敏感。
// =============================================================================
TEST_CASE("asset_ps.t02 AssetContentHash FNV1a64 登记锚") {
    // 已发布 FNV-1a 64 测试向量（""/"a"/"foobar"——算法/常量冻结的对外可观测锚）。
    CHECK(AssetContentHash(std::span<const u8>()) == 0xcbf2'9ce4'8422'2325ULL);
    {
        const char* one = "a";
        CHECK(AssetContentHash(std::span<const u8>(reinterpret_cast<const u8*>(one), 1)) ==
              0xaf63'dc4c'8601'ec8cULL);
        const char* foobar = "foobar";
        CHECK(AssetContentHash(std::span<const u8>(reinterpret_cast<const u8*>(foobar), 6)) ==
              0x8594'4171'f739'67e8ULL);
    }

    // 登记常量独立参考实现（kFnvOffsetBasis/kFnvPrime 同源；全量字节一致性）。
    {
        TestPrng prng(0x9e37'79b9U);
        const std::vector<u8> bytes = MakeBytes(prng, 4096);
        u64 ref = 0xcbf2'9ce4'8422'2325ULL;
        for (const u8 b : bytes) {
            ref = (ref ^ b) * 0x0000'0100'0000'01b3ULL;
        }
        CHECK(AssetContentHash(bytes) == ref);
    }

    // 扰动敏感：单字节翻转必变；空/非空分离。
    {
        TestPrng prng(0x0d15'ea5eU);
        const std::vector<u8> base = MakeBytes(prng, 256);
        std::vector<u8> perturbed = base;
        perturbed[128] = static_cast<u8>(perturbed[128] ^ 0x01u);
        CHECK(AssetContentHash(base) != AssetContentHash(perturbed));
        CHECK(AssetContentHash(std::span<const u8>()) != AssetContentHash(base));
    }
}

// =============================================================================
// t03 正常①：.guid 元文件写读往返（经 AS-1 文本规范）——WriteGuidMeta →
//     ReadGuidMeta 逐值还原（随机 64 Guid + Null）；文件字节精确锚
//     "<guid32> <chk16>\n"（chk = AssetContentHash(guid 文本)，PS-3 方案 A）；
//     AS-1 文本往返闭环（GuidToString 产出 → GuidFromString 解析还原）；
//     读面零 Asset tag 残留（读缓冲 Temp 承载，MEM 记账口径）。
// =============================================================================
TEST_CASE("asset_ps.t03 guid元文件写读往返 文本精确锚") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    const u64 assetBase = AssetTagLiveBytes();

    TestPrng prng(0x6b17'3a1dU);
    for (int i = 0; i < 64; ++i) {
        const Guid g{prng.Next(), prng.Next()};
        const fs::path p = dir.path() / ("g" + std::to_string(i) + ".guid");

        CHECK(WriteGuidMeta(p.string(), g) == core::kErrorOk);

        // 文件字节精确锚（逐用例全量核对）。
        CHECK(ReadAllStd(p) == ExpectedGuidMetaText(g));

        // 读回还原（AS-1 往返闭环）。
        const core::Result<Guid> r = ReadGuidMeta(p.string());
        REQUIRE(r.IsOk());
        REQUIRE(GuidEquals(r.value, g));
    }

    // Null Guid 往返合法（"000...0" 规范形式可往返——GuidToString 契约）。
    {
        const fs::path p = dir.path() / "null.guid";
        CHECK(WriteGuidMeta(p.string(), Guid::Null()) == core::kErrorOk);
        CHECK(ReadAllStd(p) == ExpectedGuidMetaText(Guid::Null()));
        const core::Result<Guid> r = ReadGuidMeta(p.string());
        REQUIRE(r.IsOk());
        CHECK(GuidEquals(r.value, Guid::Null()));
    }

    // 读面零 Asset tag 残留（ReadGuidMeta 读缓冲 = Temp tag 承载）。
    CHECK(AssetTagLiveBytes() == assetBase);
}

// =============================================================================
// t04 异常① + 边界④：.guid 校验位不匹配/文本损坏 → kErrorAssetCorruptData
//     （D2 待批码）显式上抛；「写路径自愈零出现」行为级断言（§7 禁令执行位——
//     每次失败后文件逐字节不变 + 目录条目集合不变）；校验位位翻转即失败边界；
//     .guid 缺失 → 读失败透传（Core NotFound——缺失 ≠ 损坏两态区分）。
// =============================================================================
TEST_CASE("asset_ps.t04 guid校验位损坏 异常上抛 自愈零出现") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    const Guid g{0x1a2b'3c4d'5e6f'7788ULL, 0x99aa'bbcc'ddee'ff00ULL};

    // 各变体独立文件（互不干扰）；成功基线先建立。
    const std::string good = ExpectedGuidMetaText(g);
    const std::string guidText = Guid32(g);
    const u64 trueChk = HashBytes(guidText.data(), guidText.size());

    struct BadCase {
        std::string label;
        std::string text;
    };
    const std::vector<BadCase> bad = {
        // 校验位边界：末位 nibble 翻转（合法 hex 字型、值 ≠ 真值）——位翻转即失败。
        {"chk末位翻转", guidText + " " + Hex16(trueChk ^ 0x1u) + "\n"},
        // 校验位文本形状非法（15 位）。
        {"chk15位", guidText + " " + Hex16(trueChk).substr(0, 15) + "\n"},
        // Guid 文本非法（含非 hex 'g'）。
        {"guid含g", guidText.substr(0, 31) + "g " + Hex16(trueChk) + "\n"},
        // 空文件（token 0）。
        {"空文件", ""},
        // 仅 guid 无 chk（token 1）。
        {"单token", guidText + "\n"},
        // 两行（token 4）。
        {"两行", good + good},
    };

    for (const BadCase& c : bad) {
        CAPTURE(c.label);
        const fs::path p = dir.path() / ("bad_" + std::to_string(static_cast<int>(&c - bad.data())) + ".guid");
        WriteTextViaEngine(p, c.text);

        // 失败前置快照（写路径自愈零出现断言基线）。
        const std::string before = ReadAllStd(p);
        const std::vector<std::string> namesBefore = ListNames(dir.path());

        const core::Result<Guid> r = ReadGuidMeta(p.string());
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetCorruptData); // D2 申请记法【待批码】锚定

        // 禁修复令行为级：文件逐字节不变 + 目录零新增（无写路径自愈产物）。
        CHECK(ReadAllStd(p) == before);
        CHECK(ListNames(dir.path()) == namesBefore);
    }

    // .guid 缺失：读失败透传 Core NotFound（缺失 ≠ 损坏两态区分）。
    {
        const core::Result<Guid> r = ReadGuidMeta((dir.path() / "missing.guid").string());
        REQUIRE(r.IsErr());
        CHECK(r.error == kExpectNotFoundCore);
    }
}

// =============================================================================
// t05 正常②③：清单解析正常面——合法清单（注释/空行/Tab 分词容忍）→ OpenManifest
//     Ok；ResolveAsset 全集命中（乱序注册 → guid 字典序冻结排序后二分全命中，
//     散文件 offset=0）；块表解析逐字段对账（3 块序号严格单调 + 单块资产）。
// =============================================================================
TEST_CASE("asset_ps.t05 清单解析正常面 全集命中 块表对账 字典序冻结") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    TestPrng prng(0xfeed'1234U);

    // 注册顺序 guid 乱序（C/B/A 序）——字典序冻结行为面。
    AssetFixture a = MakeAsset(prng, Guid{0xC000'0000'0000'0001ULL, 0x1111ULL}, "tex_a.ktex", 128, 0);
    AssetFixture b = MakeAsset(prng, Guid{0xA000'0000'0000'0002ULL, 0x2222ULL}, "mesh_b.kmesh", 300, 100);
    AssetFixture c = MakeAsset(prng, Guid{0xB000'0000'0000'0003ULL, 0x3333ULL}, "mat_c.kmat", 64, 64);
    const std::vector<AssetFixture> assets = {a, b, c}; // b.hi < c.hi < a.hi

    for (const AssetFixture& x : assets) {
        WriteBytesViaEngine(dir.path() / x.name, x.bytes.data(), x.bytes.size());
    }
    WriteTextViaEngine(dir.path() / "manifest.txt", MakeManifest(assets));

    const core::Result<ManifestHandle> opened = OpenManifest(dir.path().string());
    REQUIRE(opened.IsOk());
    ManifestHandle m = opened.value;
    REQUIRE(m.IsValid());

    // ResolveAsset 全集命中 + 字段对账（散文件形态 offset = 0——容器切换位）。
    for (const AssetFixture& x : assets) {
        const core::Result<AssetEntry> r = ResolveAsset(m, x.guid);
        REQUIRE(r.IsOk());
        CHECK(GuidEquals(r.value.guid, x.guid));
        CHECK(r.value.offset == 0);
        CHECK(r.value.length == x.bytes.size());
        CHECK(r.value.contentHash == x.hash);
    }

    // 块表解析对账（B：3 块序号严格单调；C：单块资产）。
    for (const AssetFixture& x : assets) {
        if (x.blocks.empty()) {
            continue;
        }
        const core::Result<BlockTable> bt = ResolveBlockTable(m, x.guid);
        REQUIRE(bt.IsOk());
        REQUIRE(bt.value.count == x.blocks.size());
        REQUIRE(bt.value.blocks != nullptr);
        for (u64 i = 0; i < bt.value.count; ++i) {
            const BlockEntry& e = bt.value.blocks[i];
            CAPTURE(x.name, i);
            CHECK(e.index == x.blocks[static_cast<std::size_t>(i)].index);
            CHECK(e.offset == x.blocks[static_cast<std::size_t>(i)].offset);
            CHECK(e.length == x.blocks[static_cast<std::size_t>(i)].length);
            CHECK(e.checksum == x.blocks[static_cast<std::size_t>(i)].checksum);
            CHECK(GuidEquals(e.asset, x.guid)); // D4：块所属资产归属字段
            if (i > 0) {
                CHECK(e.index > bt.value.blocks[i - 1].index); // 序号严格单调（详设 §4）
            }
        }
    }

    CloseManifest(m);
}

// =============================================================================
// t06 异常③ + 边界②：清单解析拒绝面——魔数头/format/version/分组序/index 单调/
//     块长越界/重复登记/未知行/字段形状——全部 InvalidParam 显式上抛；
//     version 超当前 → kErrorAssetVersionMismatch（不降级）。
//     （清单缺失/空 root 拒绝面归 t07；非分块请求块表归 t11。）
// =============================================================================
TEST_CASE("asset_ps.t06 清单解析拒绝面 版本不降级") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    // 32 hex 合法字型 + 形状合法的常量字段（解析层不校验 hash/checksum 与内容一致）。
    const std::string g1 = "0011223344556677889900aabbccddee";
    const std::string g2 = "0011223344556677889900aabbccddff";
    const std::string h16 = "0011223344556677";
    const std::string assetLine =
        std::string("asset ") + g1 + " file tex.bin offset 0 length 16 hash " + h16 + "\n";
    const std::string assetLine2 =
        std::string("asset ") + g2 + " file mesh.bin offset 0 length 64 hash " + h16 + "\n";
    const std::string block1 = std::string("block ") + g1 + " index 1 offset 0 length 8 checksum " + h16 + "\n";

    struct BadCase {
        std::string label;
        std::string text;
        core::ErrorCode code;
    };
    const std::vector<BadCase> bad = {
        {"首行魔数非法", "kasset-manifest v2\nformat 0x00020100\nversion 1\n", kErrorAssetInvalidParam},
        {"首行非清单魔数", "# ok\nkasset-manifestx v1\n", kErrorAssetInvalidParam},
        {"缺 format 行", "kasset-manifest v1\nversion 1\n", kErrorAssetInvalidParam},
        {"缺 version 行", "kasset-manifest v1\nformat 0x00020100\n" + assetLine, kErrorAssetInvalidParam},
        {"format schemaId 不匹配", "kasset-manifest v1\nformat 00020101\nversion 1\n", kErrorAssetInvalidParam},
        {"version 0 非法", ManifestHeader3("0"), kErrorAssetInvalidParam},
        {"version 2 超当前（不降级）", ManifestHeader3("2"), kErrorAssetVersionMismatch},
        {"空文件（头缺失）", "", kErrorAssetInvalidParam},
        {"block 先于资产行", ManifestHeader3() + block1, kErrorAssetInvalidParam},
        {"block 不紧跟资产行", ManifestHeader3() + assetLine + assetLine2 + block1, kErrorAssetInvalidParam},
        {"块序号单调破坏", ManifestHeader3() + assetLine + block1 +
            (std::string("block ") + g1 + " index 2 offset 8 length 8 checksum " + h16 + "\n") +
            (std::string("block ") + g1 + " index 2 offset 16 length 8 checksum " + h16 + "\n"),
         kErrorAssetInvalidParam},
        // 口径-2：首块 index 0 被「单调破坏」拒绝（实现 1 基锚定——AS-3 对齐项）。
        {"首块 index 0（口径-2）", ManifestHeader3() + assetLine +
            (std::string("block ") + g1 + " index 0 offset 0 length 8 checksum " + h16 + "\n"),
         kErrorAssetInvalidParam},
        {"块长 0（0 块拒绝——口径-3）", ManifestHeader3() + assetLine +
            (std::string("block ") + g1 + " index 1 offset 0 length 0 checksum " + h16 + "\n"),
         kErrorAssetInvalidParam},
        {"块长超 16MB 上限", ManifestHeader3() + assetLine +
            (std::string("block ") + g1 + " index 1 offset 0 length 16777217 checksum " + h16 + "\n"),
         kErrorAssetInvalidParam},
        {"块范围越界登记长度", ManifestHeader3() + assetLine +
            (std::string("block ") + g1 + " index 1 offset 8 length 16 checksum " + h16 + "\n"),
         kErrorAssetInvalidParam},
        {"asset Guid 重复登记", ManifestHeader3() + assetLine + assetLine, kErrorAssetInvalidParam},
        {"未知行", ManifestHeader3() + "future field x\n", kErrorAssetInvalidParam},
        {"asset 行 token 不足", ManifestHeader3() + "asset " + g1 + " file tex.bin offset 0 length 16\n",
         kErrorAssetInvalidParam},
        {"asset offset 非十进制", ManifestHeader3() + "asset " + g1 + " file tex.bin offset 0x10 length 16 hash " + h16 + "\n",
         kErrorAssetInvalidParam},
        {"hash 非 16 hex", ManifestHeader3() + "asset " + g1 + " file tex.bin offset 0 length 16 hash 12345\n",
         kErrorAssetInvalidParam},
        {"asset guid 非法", ManifestHeader3() + "asset zz11223344556677889900aabbccddee file t offset 0 length 1 hash " + h16 + "\n",
         kErrorAssetInvalidParam},
    };

    for (std::size_t i = 0; i < bad.size(); ++i) {
        const BadCase& c = bad[i];
        CAPTURE(c.label);
        WriteTextViaEngine(dir.path() / "manifest.txt", c.text);
        const core::Result<ManifestHandle> opened = OpenManifest(dir.path().string());
        REQUIRE(opened.IsErr());
        CHECK(opened.error == c.code);
    }
}

// =============================================================================
// t07 异常⑤ + 索引拒绝面：清单缺失 → OpenManifest 失败上抛（Init 失败链，不降级
//     ——Core NotFound 透传）；空 root → InvalidParam；空清单（零资产条目）放行
//     空包；未登记 Guid → 0x0005'0001 NotFound（空可选承载——NotFound 链）；
//     Null 句柄 → InvalidParam；CloseManifest 幂等（Null 句柄 no-op）。
// =============================================================================
TEST_CASE("asset_ps.t07 清单缺失 Init失败链 索引拒绝面 句柄幂等") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    // 清单缺失 → Init 失败链（Core NotFound 透传锚）。
    {
        const core::Result<ManifestHandle> r = OpenManifest(dir.path().string());
        REQUIRE(r.IsErr());
        CHECK(r.error == kExpectNotFoundCore);
    }

    // 空 root → InvalidParam。
    {
        const core::Result<ManifestHandle> r = OpenManifest("");
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetInvalidParam);
    }

    // 空清单（头三行零资产条目）→ 放行（空包——Init 编排侧裁决）；未登记 → NotFound。
    {
        WriteTextViaEngine(dir.path() / "manifest.txt", ManifestHeader3());
        const core::Result<ManifestHandle> opened = OpenManifest(dir.path().string());
        REQUIRE(opened.IsOk());
        ManifestHandle m = opened.value;
        const core::Result<AssetEntry> miss = ResolveAsset(m, Guid{0xdead'beefULL, 0u});
        REQUIRE(miss.IsErr());
        CHECK(miss.error == kErrorAssetNotFound);
        CloseManifest(m);
    }

    // 正常清单：Null 句柄 InvalidParam；界内/界外未登记 → NotFound。
    const std::string g1 = "0011223344556677889900aabbccddee";
    WriteTextViaEngine(dir.path() / "manifest.txt",
                       ManifestHeader3() + "asset " + g1 + " file tex.bin offset 0 length 16 hash 0011223344556677\n");
    {
        const core::Result<ManifestHandle> opened = OpenManifest(dir.path().string());
        REQUIRE(opened.IsOk());
        ManifestHandle m = opened.value;

        const core::Result<AssetEntry> nullH = ResolveAsset(ManifestHandle::Null(), Guid{0x1u, 0x2u});
        REQUIRE(nullH.IsErr());
        CHECK(nullH.error == kErrorAssetInvalidParam);

        const core::Result<AssetEntry> hit = ResolveAsset(m, GuidFromString(g1).value);
        REQUIRE(hit.IsOk());

        // 界内未登记（排序区间内的缺席值）+ 界外未登记 → NotFound。
        const core::Result<AssetEntry> missIn = ResolveAsset(m, Guid{0x1122'3344'5566'7788ULL, 0x9900'aabbULL});
        REQUIRE(missIn.IsErr());
        CHECK(missIn.error == kErrorAssetNotFound);
        const core::Result<AssetEntry> missOut = ResolveAsset(m, Guid{0xffff'ffff'ffff'ffffULL, 1u});
        REQUIRE(missOut.IsErr());
        CHECK(missOut.error == kErrorAssetNotFound);

        CloseManifest(m);
    }

    // CloseManifest 幂等：Null 句柄 no-op（不崩溃不副作用）。
    CloseManifest(ManifestHandle::Null());
}

// =============================================================================
// t08 正常④ + 异常②：ReadAssetBlob——整资产读出逐字节对账（一次性移交）；
//     内容篡改（同长翻转）→ CorruptData（hash 校验段）；实际长度与登记不符 →
//     CorruptData；文件缺失 → Core NotFound 透传；未登记 → NotFound；
//     Null 句柄 → InvalidParam；Asset tag 零残留（OwnedBuffer 移交后归还）。
// =============================================================================
TEST_CASE("asset_ps.t08 ReadAssetBlob 整读对账 hash校验 长度校验") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    TestPrng prng(0xa11ce'5bU);
    const u64 assetBase = AssetTagLiveBytes();

    AssetFixture a = MakeAsset(prng, Guid{0xD000'0000'0000'0001ULL, 0xa1a1ULL}, "tex_a.ktex", 128, 0);
    WriteBytesViaEngine(dir.path() / a.name, a.bytes.data(), a.bytes.size());
    WriteTextViaEngine(dir.path() / "manifest.txt", MakeManifest({a}));

    const core::Result<ManifestHandle> opened = OpenManifest(dir.path().string());
    REQUIRE(opened.IsOk());
    ManifestHandle m = opened.value;

    // 整资产读出逐字节对账。
    {
        core::Result<core::OwnedBuffer> blob = ReadAssetBlob(m, a.guid);
        REQUIRE(blob.IsOk());
        REQUIRE(BytesEqual(blob.value, a.bytes));
        CHECK(blob.value.tag == core::MemTag::Asset); // Tag=Asset（§3 所有权口径）
        blob.value.Free();
    }

    // 内容篡改（同长单字节翻转）→ CorruptData（hash 校验段——D2 待批码）。
    {
        std::vector<u8> corrupt = a.bytes;
        corrupt[64] = static_cast<u8>(corrupt[64] ^ 0x01u);
        WriteBytesViaEngine(dir.path() / a.name, corrupt.data(), corrupt.size());
        const core::Result<core::OwnedBuffer> r = ReadAssetBlob(m, a.guid);
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetCorruptData);
    }

    // 实际长度与清单登记不符 → CorruptData。
    {
        const std::vector<u8> truncated = MakeBytes(prng, 64);
        WriteBytesViaEngine(dir.path() / a.name, truncated.data(), truncated.size());
        const core::Result<core::OwnedBuffer> r = ReadAssetBlob(m, a.guid);
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetCorruptData);
    }

    // 资产文件缺失 → 读失败透传（Core NotFound，显式上抛不静默）。
    {
        std::error_code ec;
        fs::remove(dir.path() / a.name, ec);
        const core::Result<core::OwnedBuffer> r = ReadAssetBlob(m, a.guid);
        REQUIRE(r.IsErr());
        CHECK(r.error == kExpectNotFoundCore);
    }

    // 未登记 → NotFound；Null 句柄 → InvalidParam。
    {
        const core::Result<core::OwnedBuffer> miss = ReadAssetBlob(m, Guid{0x1u, 0x2u});
        REQUIRE(miss.IsErr());
        CHECK(miss.error == kErrorAssetNotFound);
        const core::Result<core::OwnedBuffer> nullH = ReadAssetBlob(ManifestHandle::Null(), a.guid);
        REQUIRE(nullH.IsErr());
        CHECK(nullH.error == kErrorAssetInvalidParam);
    }

    CloseManifest(m);
    CHECK(AssetTagLiveBytes() == assetBase); // Asset tag 零残留（移交缓冲全部归还）
}

// =============================================================================
// t09 正常④ + 异常②：ReadBlock——块切片逐字节对账（内存切片【D6】）；块描述
//     非法三态（0 块 / 超 16MB / 越界登记长度）→ InvalidParam；checksum 翻转 →
//     CorruptData（D2 待批码）；块范围越界实际文件 → CorruptData；asset 未登记 →
//     NotFound；Null 句柄 → InvalidParam；资产文件缺失 → 透传。
// =============================================================================
TEST_CASE("asset_ps.t09 ReadBlock 切片对账 checksum翻转 越界实际文件") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    TestPrng prng(0x5b10'c4c1U); // 确定性种子
    const u64 assetBase = AssetTagLiveBytes();

    // 分块资产（3 块 × 100B）+ 登记长度 > 实际文件的越界用例资产。
    AssetFixture b = MakeAsset(prng, Guid{0xE000'0000'0000'0002ULL, 0xb2b2ULL}, "mesh_b.kmesh", 300, 100);
    AssetFixture d = MakeAsset(prng, Guid{0xE000'0000'0000'0004ULL, 0xd4d4ULL}, "over_d.bin", 128, 0);
    d.declaredLength = 256; // 登记长度 256 > 实际文件 128（越界实际文件构造）
    WriteBytesViaEngine(dir.path() / b.name, b.bytes.data(), b.bytes.size());
    WriteBytesViaEngine(dir.path() / d.name, d.bytes.data(), d.bytes.size());
    WriteTextViaEngine(dir.path() / "manifest.txt", MakeManifest({b, d}));

    const core::Result<ManifestHandle> opened = OpenManifest(dir.path().string());
    REQUIRE(opened.IsOk());
    ManifestHandle m = opened.value;

    const core::Result<BlockTable> bt = ResolveBlockTable(m, b.guid);
    REQUIRE(bt.IsOk());
    REQUIRE(bt.value.count == 3);

    // 块切片逐字节对账（3 块全量）。
    for (u64 i = 0; i < bt.value.count; ++i) {
        core::Result<core::OwnedBuffer> r = ReadBlock(m, bt.value.blocks[i]);
        REQUIRE(r.IsOk());
        const BlockDesc& ref = b.blocks[static_cast<std::size_t>(i)];
        REQUIRE(r.value.size == ref.length);
        CHECK(std::memcmp(r.value.data, b.bytes.data() + ref.offset, ref.length) == 0);
        CHECK(r.value.tag == core::MemTag::Asset);
        r.value.Free();
    }

    // 块描述非法三态 → InvalidParam（0 块 / 超 16MB / 越界登记长度）。
    {
        BlockEntry bad = bt.value.blocks[0];
        bad.length = 0;
        const core::Result<core::OwnedBuffer> r0 = ReadBlock(m, bad);
        REQUIRE(r0.IsErr());
        CHECK(r0.error == kErrorAssetInvalidParam);

        BlockEntry big = bt.value.blocks[0];
        big.length = static_cast<u32>(kMaxBlockBytes) + 1u;
        const core::Result<core::OwnedBuffer> r1 = ReadBlock(m, big);
        REQUIRE(r1.IsErr());
        CHECK(r1.error == kErrorAssetInvalidParam);

        BlockEntry beyond = bt.value.blocks[2];
        beyond.offset = beyond.offset + 1; // offset+length > 登记长度（300）
        const core::Result<core::OwnedBuffer> r2 = ReadBlock(m, beyond);
        REQUIRE(r2.IsErr());
        CHECK(r2.error == kErrorAssetInvalidParam);
    }

    // checksum 翻转 → CorruptData（读后校验失败显式上抛——D2 待批码）。
    {
        BlockEntry flip = bt.value.blocks[1];
        flip.checksum ^= 0x1u;
        const core::Result<core::OwnedBuffer> r = ReadBlock(m, flip);
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetCorruptData);
    }

    // 块范围越界实际文件（登记 256 > 实际 128；块 0..200 ≤ 登记）→ CorruptData。
    {
        BlockEntry over;
        over.index = 1;
        over.offset = 0;
        over.length = 200;
        over.checksum = 0xdead'beef'cafe'babeULL;
        over.asset = d.guid;
        const core::Result<core::OwnedBuffer> r = ReadBlock(m, over);
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetCorruptData);
    }

    // asset 未登记 → NotFound；Null 句柄 → InvalidParam。
    {
        BlockEntry miss = bt.value.blocks[0];
        miss.asset = Guid{0x1u, 0x2u};
        const core::Result<core::OwnedBuffer> r = ReadBlock(m, miss);
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetNotFound);
        const core::Result<core::OwnedBuffer> nullH = ReadBlock(ManifestHandle::Null(), bt.value.blocks[0]);
        REQUIRE(nullH.IsErr());
        CHECK(nullH.error == kErrorAssetInvalidParam);
    }

    // 资产文件缺失 → 读失败透传（Core NotFound）。
    {
        std::error_code ec;
        fs::remove(dir.path() / b.name, ec);
        const core::Result<core::OwnedBuffer> r = ReadBlock(m, bt.value.blocks[0]);
        REQUIRE(r.IsErr());
        CHECK(r.error == kExpectNotFoundCore);
    }

    CloseManifest(m);
    CHECK(AssetTagLiveBytes() == assetBase);
}

// =============================================================================
// t10 边界①：块大小 16MB 对齐边界——恰满（length = kMaxBlockBytes 恰等于登记
//     长度）→ 合法读出；越界（kMaxBlockBytes + 1 直调 / 清单行 16777217）→
//     InvalidParam 拒绝（GPU-R05 单块 ≤16MB 上限）。
// =============================================================================
TEST_CASE("asset_ps.t10 块大小16MB边界 恰满越界") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    TestPrng prng(0x1000'0000U);

    const std::size_t kBig = static_cast<std::size_t>(kMaxBlockBytes); // 16MB 恰满
    AssetFixture a = MakeAsset(prng, Guid{0xF000'0000'0000'0001ULL, 0x1f1fULL}, "big_a.bin", kBig, kBig);
    REQUIRE(a.blocks.size() == 1);
    WriteBytesViaEngine(dir.path() / a.name, a.bytes.data(), a.bytes.size());
    WriteTextViaEngine(dir.path() / "manifest.txt", MakeManifest({a}));

    {
        const core::Result<ManifestHandle> opened = OpenManifest(dir.path().string());
        REQUIRE(opened.IsOk());
        ManifestHandle m = opened.value;

        // 恰满：块表 count = 1、length = 16MB；读出尺寸 + 首尾字节对账。
        const core::Result<BlockTable> bt = ResolveBlockTable(m, a.guid);
        REQUIRE(bt.IsOk());
        REQUIRE(bt.value.count == 1);
        CHECK(bt.value.blocks[0].length == kMaxBlockBytes);

        core::Result<core::OwnedBuffer> r = ReadBlock(m, bt.value.blocks[0]);
        REQUIRE(r.IsOk());
        CHECK(r.value.size == kBig);
        CHECK(r.value.data[0] == a.bytes[0]);
        CHECK(r.value.data[kBig - 1] == a.bytes[kBig - 1]);
        r.value.Free();
        CloseManifest(m);
    }

    // 越界①：直调 BlockEntry length = kMaxBlockBytes + 1 → InvalidParam。
    {
        const core::Result<ManifestHandle> opened = OpenManifest(dir.path().string());
        REQUIRE(opened.IsOk());
        ManifestHandle m = opened.value;
        const BlockDesc& d = a.blocks[0];
        BlockEntry big{d.index, d.offset, d.length, d.checksum, a.guid}; // 主会话直修：fixture BlockDesc→BlockEntry 逐字段构型
        big.length = static_cast<u32>(kMaxBlockBytes + 1u);
        const core::Result<core::OwnedBuffer> r = ReadBlock(m, big);
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetInvalidParam);
        CloseManifest(m);
    }

    // 越界②：清单块行 length 16777217 → 解析失败 InvalidParam。
    {
        WriteTextViaEngine(dir.path() / "manifest.txt",
                           ManifestHeader3() + AssetLine(a) +
                               (std::string("block ") + Guid32(a.guid) +
                                " index 1 offset 0 length 16777217 checksum " +
                                Hex16(a.blocks[0].checksum) + "\n"));
        const core::Result<ManifestHandle> opened = OpenManifest(dir.path().string());
        REQUIRE(opened.IsErr());
        CHECK(opened.error == kErrorAssetInvalidParam);
    }
}

// =============================================================================
// t11 异常④：非分块资产请求块表 → 0x0005'0009 NotChunked 具名失败【W-A2 决议 A
//     落定占用】；未登记 Guid → 0x0005'0001 NotFound（同函数两码区分——§7 注记
//     「失败原因链文本以非分块形态区分于 Guid 未登记」，文本经 Log 承载，行为级
//     = 具名码区分）；分块资产对照 → Ok（非全函数拒绝）；Null 句柄 → InvalidParam。
// =============================================================================
TEST_CASE("asset_ps.t11 非分块请求块表 NotChunked 两码区分") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    TestPrng prng(0x6c17'd1b2U);

    AssetFixture plain = MakeAsset(prng, Guid{0x1100'0000'0000'0001ULL, 0x1u}, "plain.bin", 64, 0);
    AssetFixture chunked = MakeAsset(prng, Guid{0x1100'0000'0000'0002ULL, 0x2u}, "chunked.bin", 32, 32);
    REQUIRE(chunked.blocks.size() == 1);
    WriteBytesViaEngine(dir.path() / plain.name, plain.bytes.data(), plain.bytes.size());
    WriteBytesViaEngine(dir.path() / chunked.name, chunked.bytes.data(), chunked.bytes.size());
    WriteTextViaEngine(dir.path() / "manifest.txt", MakeManifest({plain, chunked}));

    const core::Result<ManifestHandle> opened = OpenManifest(dir.path().string());
    REQUIRE(opened.IsOk());
    ManifestHandle m = opened.value;

    // 非分块 → NotChunked（0x0005'0009，W-A2 决议 A 终态）。
    {
        const core::Result<BlockTable> r = ResolveBlockTable(m, plain.guid);
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetNotChunked);
    }

    // 未登记 → NotFound（两码区分）。
    {
        const core::Result<BlockTable> r = ResolveBlockTable(m, Guid{0x1u, 0x1u});
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetNotFound);
    }

    // 分块对照 → Ok。
    {
        const core::Result<BlockTable> r = ResolveBlockTable(m, chunked.guid);
        REQUIRE(r.IsOk());
        CHECK(r.value.count == 1);
    }

    // Null 句柄 → InvalidParam。
    {
        const core::Result<BlockTable> r = ResolveBlockTable(ManifestHandle::Null(), plain.guid);
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetInvalidParam);
    }

    CloseManifest(m);
}

// =============================================================================
// t12 正常⑤ + 异常⑥（开发期）：Dev 扫描（清单在席）——meta 在席 → 元文件值；
//     meta 与清单不一致 → 采用元文件值（§8 显式偏差提示行为锚）；meta 缺失重建位
//     【DEF-1 锚定——见缺陷登记】；meta 缺失 + 资产缺失 → 重建数据源失败显式上抛；
//     meta 损坏 → CorruptData 上抛（§5 零静默降级）；清单零资产 → 空索引。
// =============================================================================
TEST_CASE("asset_ps.t12 Dev扫描清单在席 重建位 两态") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TestPrng prng(0x7712'3a1dU);

    SECTION("meta 在席 → 元文件值（WriteGuidMeta 固化产物被扫描消费）") {
        ScanFixture fx;
        AssetFixture a1 = MakeAsset(prng, Guid{0x2100'0000'0000'0001ULL, 0x1u}, "t1.ktex", 32, 0);
        AssetFixture a2 = MakeAsset(prng, Guid{0x2100'0000'0000'0002ULL, 0x2u}, "t2.ktex", 32, 0);
        WriteBytesViaEngine(fx.root() / a1.name, a1.bytes.data(), a1.bytes.size());
        WriteBytesViaEngine(fx.root() / a2.name, a2.bytes.data(), a2.bytes.size());
        WriteTextViaEngine(fx.root() / "manifest.txt", MakeManifest({a2, a1})); // 乱序注册
        REQUIRE(WriteGuidMeta((fx.root() / (a1.name + ".guid")).string(), a1.guid) == core::kErrorOk);
        REQUIRE(WriteGuidMeta((fx.root() / (a2.name + ".guid")).string(), a2.guid) == core::kErrorOk);

        core::Result<GuidIndex> r = ScanGuidRegistry(RegistryScanMode::Dev);
        REQUIRE(r.IsOk());
        REQUIRE(r.value.count == 2);
        // guid 字典序冻结：a1.hi < a2.hi → guids[0] = a1（与注册序无关）。
        CHECK(GuidEquals(r.value.guids[0], a1.guid));
        CHECK(GuidEquals(r.value.guids[1], a2.guid));
        r.value.Free();
    }

    SECTION("meta 与清单不一致 → 采用元文件值（偏差提示行为锚）") {
        ScanFixture fx;
        const Guid gManifest{0x2200'0000'0000'0001ULL, 0xau};
        const Guid gMeta{0x2200'0000'0000'0002ULL, 0xbu};
        AssetFixture a = MakeAsset(prng, gManifest, "t3.ktex", 32, 0);
        WriteBytesViaEngine(fx.root() / a.name, a.bytes.data(), a.bytes.size());
        WriteTextViaEngine(fx.root() / "manifest.txt", MakeManifest({a}));
        REQUIRE(WriteGuidMeta((fx.root() / (a.name + ".guid")).string(), gMeta) == core::kErrorOk);

        core::Result<GuidIndex> r = ScanGuidRegistry(RegistryScanMode::Dev);
        REQUIRE(r.IsOk());
        REQUIRE(r.value.count == 1);
        CHECK(GuidEquals(r.value.guids[0], gMeta)); // 采用元文件值（Warn 提示经 Log 承载）
        r.value.Free();
    }

    SECTION("meta 缺失重建位【DEF-1 返修验证——设计契约口径】") {
        ScanFixture fx;
        const std::vector<u8> bytes = MakeBytes(prng, 96);
        const Guid expected = GenerateGuidFromContent(
            std::span<const std::byte>(reinterpret_cast<const std::byte*>(bytes.data()), bytes.size()));
        AssetFixture a;
        a.guid = expected;
        a.name = "tex_r.ktex";
        a.bytes = bytes;
        a.hash = HashBytes(bytes.data(), bytes.size());
        WriteBytesViaEngine(fx.root() / a.name, a.bytes.data(), a.bytes.size());
        WriteTextViaEngine(fx.root() / "manifest.txt", MakeManifest({a}));
        // 前置：meta 缺失（重建位唯一触发条件——详设 §8）。
        REQUIRE_FALSE(fs::exists(fx.root() / (a.name + ".guid")));

        core::Result<GuidIndex> r = ScanGuidRegistry(RegistryScanMode::Dev);
        REQUIRE(r.IsOk());
        REQUIRE(r.value.count == 1);
        CHECK(GuidEquals(r.value.guids[0], expected)); // 重建 guid = 内容哈希 = 清单登记
        r.value.Free();

        // 设计契约断言（DEF-1 已返修验证，persistence.cpp:415-452 assetBuf 分离）：
        // ① 资产文件逐字节不变（§3 只读数据源——禁写穿透）。
        CHECK(ReadAllStd(fx.root() / a.name) ==
              std::string(a.bytes.begin(), a.bytes.end()));
        // ② <file>.guid 元文件产出且内容 = WriteGuidMeta 固化文本（扫描可消费）。
        REQUIRE(fs::exists(fx.root() / (a.name + ".guid")));
        CHECK(ReadAllStd(fx.root() / (a.name + ".guid")) == ExpectedGuidMetaText(expected));
        // ③ 再次扫描无 CorruptData（DEF-1 原自毁死循环链路消除——meta 在席分支直取）。
        core::Result<GuidIndex> rescan = ScanGuidRegistry(RegistryScanMode::Dev);
        REQUIRE(rescan.IsOk());
        REQUIRE(rescan.value.count == 1);
        CHECK(GuidEquals(rescan.value.guids[0], expected));
        rescan.value.Free();
    }

    SECTION("meta 缺失 + 资产缺失 → 重建数据源失败显式上抛（零静默降级）") {
        ScanFixture fx;
        const Guid g{0x2300'0000'0000'0001ULL, 0x1u};
        // 仅清单登记，资产文件与 .guid 均缺席 → 重建数据源（资产文件）读失败透传。
        AssetFixture a;
        a.guid = g;
        a.name = "gone.bin";
        a.bytes = MakeBytes(prng, 16);
        a.hash = HashBytes(a.bytes.data(), a.bytes.size());
        WriteTextViaEngine(fx.root() / "manifest.txt", MakeManifest({a}));

        const core::Result<GuidIndex> r = ScanGuidRegistry(RegistryScanMode::Dev);
        REQUIRE(r.IsErr());
        CHECK(r.error == kExpectNotFoundCore);
    }

    SECTION("meta 在席但校验位损坏 → CorruptData 上抛（§5 校验位不匹配行）") {
        ScanFixture fx;
        const Guid g{0x2400'0000'0000'0001ULL, 0x1u};
        AssetFixture a;
        a.guid = g;
        a.name = "corrupt.ktex";
        a.bytes = MakeBytes(prng, 16);
        a.hash = HashBytes(a.bytes.data(), a.bytes.size());
        WriteBytesViaEngine(fx.root() / a.name, a.bytes.data(), a.bytes.size());
        WriteTextViaEngine(fx.root() / "manifest.txt", MakeManifest({a}));
        // 校验位翻转的 meta（合法 hex 字型、值 ≠ 真值）。
        const std::string guidText = Guid32(g);
        WriteTextViaEngine(fx.root() / (a.name + ".guid"),
                           guidText + " " + Hex16(HashBytes(guidText.data(), guidText.size()) ^ 0x1u) + "\n");

        const core::Result<GuidIndex> r = ScanGuidRegistry(RegistryScanMode::Dev);
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetCorruptData);
    }

    SECTION("清单零资产 → 空索引合法 + Free 幂等") {
        ScanFixture fx;
        WriteTextViaEngine(fx.root() / "manifest.txt", ManifestHeader3());

        core::Result<GuidIndex> r = ScanGuidRegistry(RegistryScanMode::Dev);
        REQUIRE(r.IsOk());
        CHECK(r.value.count == 0);
        CHECK(r.value.guids == nullptr);
        r.value.Free();
        r.value.Free(); // Free 幂等（MemFree no-op + 置空）
        CHECK(r.value.guids == nullptr);
        CHECK(r.value.count == 0);
    }
}

// =============================================================================
// t13 正常⑤ + 异常⑥（发布期）+ 并发③：Shipping 扫描——清单为唯一真值（不重建
//     零产物）；清单缺失 → NotFound 不降级（§5 发布期口径）；GuidIndex 移交
//     独立缓冲（本叶零留存行为面）+ Free 幂等（即焚语义）。
// =============================================================================
TEST_CASE("asset_ps.t13 Shipping扫描 不重建 NotFound 移交即焚") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TestPrng prng(0x8812'3a1dU);

    SECTION("清单在席 + meta 缺失 → 清单值直取（零重建产物）") {
        ScanFixture fx;
        AssetFixture a1 = MakeAsset(prng, Guid{0x3100'0000'0000'0001ULL, 0x1u}, "s1.ktex", 32, 0);
        AssetFixture a2 = MakeAsset(prng, Guid{0x3100'0000'0000'0002ULL, 0x2u}, "s2.ktex", 32, 0);
        WriteBytesViaEngine(fx.root() / a1.name, a1.bytes.data(), a1.bytes.size());
        WriteBytesViaEngine(fx.root() / a2.name, a2.bytes.data(), a2.bytes.size());
        WriteTextViaEngine(fx.root() / "manifest.txt", MakeManifest({a2, a1}));

        const std::vector<std::string> namesBefore = ListNames(fx.root());
        core::Result<GuidIndex> r = ScanGuidRegistry(RegistryScanMode::Shipping);
        REQUIRE(r.IsOk());
        REQUIRE(r.value.count == 2);
        CHECK(GuidEquals(r.value.guids[0], a1.guid));
        CHECK(GuidEquals(r.value.guids[1], a2.guid));
        r.value.Free();

        // 零重建证据：目录条目集合不变（不写任何 .guid 产物——§5 发布期不重建）。
        CHECK(ListNames(fx.root()) == namesBefore);
    }

    SECTION("清单缺失 → NotFound（不降级，§5 发布期显式失败）") {
        ScanFixture fx; // 空注册区（无 manifest.txt）
        const core::Result<GuidIndex> r = ScanGuidRegistry(RegistryScanMode::Shipping);
        REQUIRE(r.IsErr());
        CHECK(r.error == kErrorAssetNotFound);
    }

    SECTION("GuidIndex 移交独立缓冲（零留存行为面）+ Free 幂等") {
        ScanFixture fx;
        AssetFixture a1 = MakeAsset(prng, Guid{0x3200'0000'0000'0001ULL, 0x1u}, "m1.ktex", 32, 0);
        AssetFixture a2 = MakeAsset(prng, Guid{0x3200'0000'0000'0002ULL, 0x2u}, "m2.ktex", 32, 0);
        WriteTextViaEngine(fx.root() / "manifest.txt", MakeManifest({a1, a2}));

        core::Result<GuidIndex> r1 = ScanGuidRegistry(RegistryScanMode::Shipping);
        REQUIRE(r1.IsOk());
        REQUIRE(r1.value.count == 2);
        core::Result<GuidIndex> r2 = ScanGuidRegistry(RegistryScanMode::Shipping);
        REQUIRE(r2.IsOk());
        REQUIRE(r2.value.count == 2);

        // 两次扫描独立缓冲（移交产物非共享驻留——本叶零留存的行为面佐证）。
        CHECK(r1.value.guids != r2.value.guids);
        CHECK(GuidEquals(r1.value.guids[0], r2.value.guids[0]));
        CHECK(GuidEquals(r1.value.guids[1], r2.value.guids[1]));

        r2.value.Free();
        r2.value.Free(); // 即焚/幂等
        CHECK(r2.value.guids == nullptr);
        CHECK(r2.value.count == 0);
        r1.value.Free();
    }
}

// =============================================================================
// t14 正常⑤（Dev 清单缺席）：纯 .guid 元文件枚举——.guid 文件消费、非 .guid 文件
//     跳过、以 .guid 结尾的子目录跳过（isDir 面）；产出 = 元文件 Guid 集合。
// =============================================================================
TEST_CASE("asset_ps.t14 Dev扫描清单缺席 纯元文件枚举") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    ScanFixture fx;

    const Guid g1{0x4100'0000'0000'0001ULL, 0x1u};
    const Guid g2{0x4100'0000'0000'0002ULL, 0x2u};
    const Guid g3{0x4100'0000'0000'0003ULL, 0x3u};
    WriteTextViaEngine(fx.root() / "m1.guid", ExpectedGuidMetaText(g1));
    WriteTextViaEngine(fx.root() / "m2.guid", ExpectedGuidMetaText(g2));
    WriteTextViaEngine(fx.root() / "m3.guid", ExpectedGuidMetaText(g3));
    WriteTextViaEngine(fx.root() / "readme.txt", "not a guid meta\n"); // 非 .guid 文件跳过
    std::error_code ec;
    fs::create_directory(fx.root() / "dir.guid", ec); // 目录名含 .guid 后缀跳过（isDir 面）

    core::Result<GuidIndex> r = ScanGuidRegistry(RegistryScanMode::Dev);
    REQUIRE(r.IsOk());
    REQUIRE(r.value.count == 3);

    std::vector<Guid> got(r.value.guids, r.value.guids + r.value.count);
    r.value.Free();
    std::sort(got.begin(), got.end(), [](Guid a, Guid b) {
        return a.hi != b.hi ? a.hi < b.hi : a.lo < b.lo;
    });
    std::vector<Guid> want = {g1, g2, g3};
    std::sort(want.begin(), want.end(), [](Guid a, Guid b) {
        return a.hi != b.hi ? a.hi < b.hi : a.lo < b.lo;
    });
    REQUIRE(got.size() == want.size());
    for (std::size_t i = 0; i < got.size(); ++i) {
        CHECK(GuidEquals(got[i], want[i]));
    }
}

// =============================================================================
// t15 并发①：多 IO 线程并发 ResolveAsset/ResolveBlockTable/ReadBlock/ReadAssetBlob
//     （ManifestHandle 开启后不可变 → 只读共享安全，详设 §2）——结果与单线程基线
//     逐一致（无撕裂）；worker 只记 atomic 标志（Catch2 断言非线程安全），join 后
//     主线程断言；steady_clock 截止（20s）超时置失败标志退出。TSAN 由全闸门承接。
//     （写面单线程断言 = trap 段 WriteGuidMeta 并发拒绝。）
// =============================================================================
TEST_CASE("asset_ps.t15 并发多IO线程只读共享 逐一致") {
    REQUIRE(EnsureHeapReady());
    TestPrng prng(0xc0ffee11U);

    AssetFixture a = MakeAsset(prng, Guid{0x5100'0000'0000'0001ULL, 0x1u}, "c_a.ktex", 256, 0);
    AssetFixture b = MakeAsset(prng, Guid{0x5100'0000'0000'0002ULL, 0x2u}, "c_b.kmesh", 256, 64);
    REQUIRE(b.blocks.size() == 4);
    TempDir dir;
    WriteBytesViaEngine(dir.path() / a.name, a.bytes.data(), a.bytes.size());
    WriteBytesViaEngine(dir.path() / b.name, b.bytes.data(), b.bytes.size());
    WriteTextViaEngine(dir.path() / "manifest.txt", MakeManifest({a, b}));

    const core::Result<ManifestHandle> opened = OpenManifest(dir.path().string());
    REQUIRE(opened.IsOk());
    ManifestHandle m = opened.value;

    // 单线程基线（主线程先行，worker 只读）。
    EnsureIOMarked();
    const core::Result<AssetEntry> baseEntry = ResolveAsset(m, a.guid);
    REQUIRE(baseEntry.IsOk());
    const core::Result<BlockTable> baseTable = ResolveBlockTable(m, b.guid);
    REQUIRE(baseTable.IsOk());
    std::vector<BlockEntry> baseBlocks(baseTable.value.blocks,
                                       baseTable.value.blocks + baseTable.value.count);
    core::Result<core::OwnedBuffer> baseBlockBuf = ReadBlock(m, baseBlocks[1]);
    REQUIRE(baseBlockBuf.IsOk());
    std::vector<u8> baseBlockBytes(baseBlockBuf.value.data,
                                   baseBlockBuf.value.data + baseBlockBuf.value.size);
    baseBlockBuf.value.Free();
    core::Result<core::OwnedBuffer> baseBlob = ReadAssetBlob(m, a.guid);
    REQUIRE(baseBlob.IsOk());
    std::vector<u8> baseBlobBytes(baseBlob.value.data, baseBlob.value.data + baseBlob.value.size);
    baseBlob.value.Free();

    std::atomic<bool> mismatch{false};
    std::atomic<bool> timed_out{false};

    std::vector<std::thread> workers;
    workers.reserve(kConcurrentThreads);
    for (int t = 0; t < kConcurrentThreads; ++t) {
        workers.emplace_back([&]() {
            core::platform_detail::MarkCurrentThreadAsIO(); // worker 各自登记 [IO]
            const auto deadline = Clock::now() + kConcurrentDeadline;
            for (int round = 0; round < kConcurrentRounds; ++round) {
                if (Clock::now() > deadline) {
                    timed_out.store(true, std::memory_order_relaxed);
                    return;
                }
                // ResolveAsset 只读共享。
                {
                    const core::Result<AssetEntry> r = ResolveAsset(m, a.guid);
                    if (r.IsErr() || !GuidEquals(r.value.guid, baseEntry.value.guid) ||
                        r.value.offset != baseEntry.value.offset ||
                        r.value.length != baseEntry.value.length ||
                        r.value.contentHash != baseEntry.value.contentHash) {
                        mismatch.store(true, std::memory_order_relaxed);
                        return;
                    }
                }
                // ResolveBlockTable 只读共享（驻留视图零解析）。
                {
                    const core::Result<BlockTable> r = ResolveBlockTable(m, b.guid);
                    if (r.IsErr() || r.value.count != baseBlocks.size()) {
                        mismatch.store(true, std::memory_order_relaxed);
                        return;
                    }
                    for (std::size_t i = 0; i < baseBlocks.size(); ++i) {
                        const BlockEntry& e = r.value.blocks[i];
                        if (e.index != baseBlocks[i].index || e.offset != baseBlocks[i].offset ||
                            e.length != baseBlocks[i].length ||
                            e.checksum != baseBlocks[i].checksum ||
                            !GuidEquals(e.asset, baseBlocks[i].asset)) {
                            mismatch.store(true, std::memory_order_relaxed);
                            return;
                        }
                    }
                }
                // ReadBlock 只读共享（整文件读 + 内存切片）。
                {
                    core::Result<core::OwnedBuffer> r = ReadBlock(m, baseBlocks[1]);
                    if (r.IsErr() || !BytesEqual(r.value, baseBlockBytes)) {
                        mismatch.store(true, std::memory_order_relaxed);
                        if (r.IsOk()) {
                            r.value.Free();
                        }
                        return;
                    }
                    r.value.Free();
                }
                // ReadAssetBlob 只读共享。
                {
                    core::Result<core::OwnedBuffer> r = ReadAssetBlob(m, a.guid);
                    if (r.IsErr() || !BytesEqual(r.value, baseBlobBytes)) {
                        mismatch.store(true, std::memory_order_relaxed);
                        if (r.IsOk()) {
                            r.value.Free();
                        }
                        return;
                    }
                    r.value.Free();
                }
            }
        });
    }
    for (std::thread& w : workers) {
        w.join();
    }

    CloseManifest(m);
    REQUIRE_FALSE(timed_out.load());
    REQUIRE_FALSE(mismatch.load());
}

// =============================================================================
// t16 边界③ + 性能①：10 万条目清单索引驻留——构建 + 开启耗时总预算（回归基准，
//     steady_clock 截止 25s 守卫）；二分 O(log n) 行为面（首/中/尾命中 + 界外
//     缺席）；ResolveAsset p99 < 1µs（详设 §6 热路径预算）。
// =============================================================================
TEST_CASE("asset_ps.t16 十万条目驻留 p99预算") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    constexpr u64 kEntries = 100000;
    const auto totalStart = Clock::now();

    // 清单构建（10 万条非分块登记；确定性 guid/名/hash）。
    std::string text;
    text.reserve(kEntries * 80);
    text += "kasset-manifest v1\nformat 0x00020100\nversion 1\n";
    for (u64 i = 0; i < kEntries; ++i) {
        const Guid g{0x0100'0000ULL + i, 0x9e37'79b9'7f4a'7c15ULL * (i + 1)};
        text += "asset ";
        text += Guid32(g);
        text += " file p" + std::to_string(i) + ".bin offset 0 length 16 hash " + Hex16(g.lo) + "\n";
    }
    WriteTextViaEngine(dir.path() / "manifest.txt", text);
    text.clear();
    text.shrink_to_fit();

    const core::Result<ManifestHandle> opened = OpenManifest(dir.path().string());
    REQUIRE(opened.IsOk());
    ManifestHandle m = opened.value;

    // 构建 + 开启总预算（回归基准；30s 逐用例预算内守卫 25s）。
    const auto buildElapsed = Clock::now() - totalStart;
    REQUIRE(std::chrono::duration_cast<std::chrono::milliseconds>(buildElapsed).count() < 25000);

    // 二分 O(log n) 行为面：首/中/尾命中 + 界外缺席。
    const auto guidOf = [](u64 i) {
        return Guid{0x0100'0000ULL + i, 0x9e37'79b9'7f4a'7c15ULL * (i + 1)};
    };
    for (const u64 i : {u64{0}, kEntries / 2, kEntries - 1}) {
        const core::Result<AssetEntry> r = ResolveAsset(m, guidOf(i));
        REQUIRE(r.IsOk());
        CHECK(GuidEquals(r.value.guid, guidOf(i)));
        CHECK(r.value.length == 16);
    }
    {
        const core::Result<AssetEntry> miss = ResolveAsset(m, Guid{0x0200'0000ULL, 0x1u});
        REQUIRE(miss.IsErr());
        CHECK(miss.error == kErrorAssetNotFound);
    }

    // p99 < 1µs（1 万次确定性查找；overhead = 每次两次 steady_clock 打点）。
    constexpr u64 kLookups = 10000;
    std::vector<u64> ns;
    ns.reserve(kLookups);
    for (u64 k = 0; k < kLookups; ++k) {
        const Guid g = guidOf((k * 7919u) % kEntries);
        const auto t0 = Clock::now();
        const core::Result<AssetEntry> r = ResolveAsset(m, g);
        const auto t1 = Clock::now();
        REQUIRE(r.IsOk());
        ns.push_back(static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()));
    }
    std::sort(ns.begin(), ns.end());
    const u64 p99 = ns[static_cast<std::size_t>(kLookups * 99 / 100) - 1];
    CHECK(p99 < 1000); // p99 < 1µs（详设 §6）

    CloseManifest(m);
}

// =============================================================================
// t17 性能①（扫描面）：扫描万级元文件耗时——Dev 清单缺席形态下 1 万个 .guid
//     元文件枚举（预算内完成性 + 计数对账 + 零重复）；steady_clock 截止 25s 守卫。
// =============================================================================
TEST_CASE("asset_ps.t17 万级元文件扫描 耗时预算") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    ScanFixture fx;

    constexpr u32 kFiles = 10000;
    const auto totalStart = Clock::now();

    // 1 万个合法 .guid 元文件（内容 = "<guid32> <chk16>\n"；guid 确定性唯一）。
    std::vector<Guid> want;
    want.reserve(kFiles);
    for (u32 i = 0; i < kFiles; ++i) {
        const Guid g{0x3000'0000ULL + i, 0x94d0'49bb'1331'11ebULL * (i + 1)};
        want.push_back(g);
        const std::string p = (fx.root() / ("g" + std::to_string(i) + ".guid")).string();
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        REQUIRE(out.is_open());
        out << ExpectedGuidMetaText(g);
    }

    core::Result<GuidIndex> r = ScanGuidRegistry(RegistryScanMode::Dev);
    REQUIRE(r.IsOk());
    REQUIRE(r.value.count == kFiles);

    // 集合对账（枚举序未冻结 → 多重集合比较）+ 零重复。
    std::vector<Guid> got(r.value.guids, r.value.guids + r.value.count);
    r.value.Free();
    std::sort(got.begin(), got.end(), [](Guid a, Guid b) {
        return a.hi != b.hi ? a.hi < b.hi : a.lo < b.lo;
    });
    for (std::size_t i = 1; i < got.size(); ++i) {
        CHECK_FALSE(GuidEquals(got[i - 1], got[i])); // 零重复
    }
    std::sort(want.begin(), want.end(), [](Guid a, Guid b) {
        return a.hi != b.hi ? a.hi < b.hi : a.lo < b.lo;
    });
    REQUIRE(got.size() == want.size());
    for (std::size_t i = 0; i < got.size(); ++i) {
        CHECK(GuidEquals(got[i], want[i]));
    }

    // 总预算（30s 逐用例预算内守卫 25s——详设 §8「扫描万级元文件耗时」回归面）。
    const auto elapsed = Clock::now() - totalStart;
    REQUIRE(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() < 25000);
}

// =============================================================================
// DEBUG 断言陷阱段（DEBUG-only，默认构建不编译）：
// 并发② 写面单线程断言（详设 §8 并发行：WriteGuidMeta 并发调用拒绝）——并发重叠
// 窗口触发 writeBusy KASSERT → std::abort()。验证方式：独立 TU
// -DASSET_PERSISTENCE_TEST_ASSERT_TRAP + 不定义 NDEBUG 编译，逐用例名过滤运行
// （abort 终止进程，退出码 134 / 信号 -6 = 通过）；RELEASE（NDEBUG）该断言剔除，
// 本段用例 3s 未触发并发重叠则 FAIL 收束。
// =============================================================================
#if defined(ASSET_PERSISTENCE_TEST_ASSERT_TRAP)

TEST_CASE("trap: asset_ps WriteGuidMeta 并发调用拒绝（§8 并发行）", "[asset_ps][trap]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    const Guid g{0xfeed'beef'dead'f00dULL, 0x0123'4567'89ab'cdefULL};
    const std::string path = (dir.path() / "w.guid").string();

    std::atomic<bool> stop{false};
    auto worker = [&]() {
        core::platform_detail::MarkCurrentThreadAsIO();
        while (!stop.load(std::memory_order_relaxed)) {
            (void)WriteGuidMeta(path, g); // 并发重叠 → writeBusy KASSERT → abort
        }
    };

    std::thread a(worker);
    std::thread b(worker);
    // 3s 截止：并发重叠窗口内必然触发断言终止；未触发（理论边界）则收束并 FAIL。
    const auto deadline = Clock::now() + std::chrono::seconds(3);
    while (Clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    stop.store(true, std::memory_order_relaxed);
    a.join();
    b.join();
    FAIL("不应到达：WriteGuidMeta 并发调用应触发写面单线程 KASSERT 终止");
}

#endif // ASSET_PERSISTENCE_TEST_ASSERT_TRAP
