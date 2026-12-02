// =============================================================================
// Asset/asset·guid 叶（AS-1 GUID 基元）· 单元测试（test_guid.cpp）
// 依据：docs/asset/guid_detailed_design.md §8 单元测试清单（权威，逐条覆盖）
// 被测面：include/asset/guid.hpp 公共契约（FixedStr16 / GuidToString /
//       GuidFromString / IsNull / GuidEquals / GenerateGuidFromContent /
//       kErrorGuidInvalidParam）+ Guid 唯一定义点 include/asset/asset.h（经承接）
// harness 风格：同构 tests/scene/test_prefab.cpp（Catch2 amalgamated 自带 main /
//       "asset_gd.tNN" 命名 / 用例 ↔ §8 清单映射头注 / 4 空格缩进）。
// 替身 TU 口径：无——本叶零外部依赖（纯函数面），单 TU 闭包。
// 随机性口径：测试数据一律经文件内确定性 splitmix64 PRNG 生成（可复现，不引入
//       <random>；被测叶幂等红线与测试随机源无关）。
//
// ============================ 运行说明（强制） ==============================
// 时间限制（强制）：全部执行经 tools/run_test.sh 限时；并发/轮询循环一律
//    steady_clock 截止时间退出，无无限阻塞等待；任何 TIMEOUT 视为测试失败：
//      tools/run_test.sh ./test_guid           # 整进程 60s
//      tools/run_test.sh ./test_guid --per-case # 逐用例 30s
// 压力规模（§8 明示 64MB/10 万）：为常量 kBigContentBytes / kHashSampleCount，
//    实测单遍量级（<1s/用例），在 30s 逐用例预算内，不设 [stress] 分档标签。
//
// ============================ 编译命令（主会话执行） =========================
// 单 TU 闭包（guid.cpp + core Log/Result 实现面；零第三方/零 math/零 RAHI）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_guid.cpp \
//     src/asset/guid.cpp src/core/*.cpp src/core/*/*.cpp \
//     -o test_guid
//
// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常①文本往返（随机 1 万 Guid 全往返一致）→ t03
// 正常②GenerateGuidFromContent 幂等（同输入两次逐字节相等）→ t04
// 正常③Null 常量值 = {0,0} → t02
// 正常④Equals/IsNull 基本语义 → t02
// 边界①空 content 生成（确定值且 ≠Null）→ t04
// 边界②1 字节 content → t04
// 边界③大 content（64MB span）生成 → t04
// 边界④FromString 大写输入规范化输出小写 → t05
// 边界⑤"000...0" 文本 ↔ Null 往返 → t05
// 异常①FromString 长度 31/33/0 → t05
// 异常②含非 hex 字符（g、空格、'-' 分隔符拒绝）→ t05
// 异常③Null 输入下全 API 安全（ToString(Null) 合法、生成器值域排除 Null）→
//   t02（ToString/IsNull/Equals 全面）+ t04（空 content ≠Null）+ t07（10 万
//   样本生成值 Null 碰撞率 = 0）
// 并发①同输入多线程并发 GenerateGuidFromContent / GuidToString 结果逐一致 →
//   t06（纯函数无共享态断言；worker 只记 atomic 标志，join 后断言——Catch2
//   断言非线程安全；steady_clock 截止 5s 纪律）
// 哈希质量①10 万合成 content Null 碰撞率=0、hi/lo 分布偏度抽检阈值内 → t07
// 哈希质量②域分隔验证（同 content 不同域标签结果不同）→ t07（域标签为实现
//   内部常量，公共面可观测代理 = hi≠lo 全样本成立 + 单字节扰动敏感性）
// 合规①零 RAHI/Math/Profiler/stb/tinygltf 符号引用扫描、零 IO/线程原语扫描 →
//   t01 承载 ABI static_assert 复核 + 错误码镜像；全仓符号 grep 归主会话闸门
//   （test_prefab t01 同口径，本测试 TU 不引入被测叶符号面之外的依赖）
// =============================================================================
#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_set>
#include <vector>

#include "core/binser.hpp" // kErrorCoreInvalidParam 唯一定义点（t01 镜像比对面）——主会话直修
#include "asset/guid.hpp"

namespace {

using engine::asset::FixedStr16;
using engine::asset::GenerateGuidFromContent;
using engine::asset::Guid;
using engine::asset::GuidEquals;
using engine::asset::GuidFromString;
using engine::asset::GuidToString;
using engine::asset::IsNull;
using engine::core::u64;

// ---- 确定性测试数据源（splitmix64；可复现，不含随机源依赖）-------------------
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

// 大 content 用例规模（§8 边界③明示 64MB）。
constexpr std::size_t kBigContentBytes = 64u * 1024u * 1024u;
// 哈希质量样本数（§8 明示 10 万合成 content）。
constexpr std::size_t kHashSampleCount = 100000;
// 并发用例参数：线程数 / 迭代轮数 / steady_clock 截止（时间纪律）。
constexpr int kConcurrentThreads = 4;
constexpr int kConcurrentRounds = 200;
constexpr auto kConcurrentDeadline = std::chrono::seconds(5);

// 确定性合成 content（长度 16..64 字节，载荷取自 PRNG）。
// 主会话直修：原 1..64 长度分布下 1 字节 content 值域仅 256 种，10 万样本期望
// 碰撞 ≈1560 次，t07「完全重复碰撞=0」断言数学上不可成立（真碰撞取证实证）。
// 哈希质量测试需值域充分（≥2^128 量级），短串行为面归 t04 边界用例（1 字节
// 逐值异异性已覆盖）。
std::vector<std::byte> MakeContent(TestPrng& prng) {
    const std::size_t len = 16 + static_cast<std::size_t>(prng.Next() % 49);
    std::vector<std::byte> bytes;
    bytes.reserve(len);
    for (std::size_t i = 0; i < len; ++i) {
        bytes.push_back(static_cast<std::byte>(prng.Next() & 0xFFu));
    }
    return bytes;
}

// 测试内 Guid 集合哈希（重复碰撞统计用）。
struct GuidHash {
    std::size_t operator()(const Guid& g) const noexcept {
        const u64 mix = g.hi * 0x9e37'79b9'7f4a'7c15ULL ^ g.lo;
        return static_cast<std::size_t>(mix);
    }
};

struct GuidEq {
    bool operator()(const Guid& a, const Guid& b) const noexcept {
        return GuidEquals(a, b);
    }
};

// "0" x 32 文本常量（Null 规范形式）。
constexpr std::string_view kZeroText = "00000000000000000000000000000000";

} // namespace

// =============================================================================
// t01 合规锚点：ABI static_assert 复核 + 错误码镜像（§8 合规项测试侧承载；
//     全仓符号 grep（零 RAHI/Math/Profiler/stb/tinygltf 引用、零文件 IO/线程
//     原语于被测叶）归主会话闸门扫描，本用例不重复）。
// =============================================================================
TEST_CASE("asset_gd.t01 合规锚点 ABI 与错误码镜像") {
    // Guid 16B POD 值语义（guid.hpp 头部 static_assert 镜像——双保险防头断言被删）。
    STATIC_REQUIRE(sizeof(Guid) == 16);
    STATIC_REQUIRE(alignof(Guid) == 8);
    STATIC_REQUIRE(std::is_trivially_copyable_v<Guid>);

    // FixedStr16 恰 32 字节文本载荷，无填充。
    STATIC_REQUIRE(sizeof(FixedStr16) == FixedStr16::kLength);
    STATIC_REQUIRE(FixedStr16::kLength == 32);
    STATIC_REQUIRE(std::is_trivially_copyable_v<FixedStr16>);

    // 错误码镜像：复用 Core 通用段 InvalidParam（0x0001_0002），不私增段。
    STATIC_REQUIRE(engine::asset::kErrorGuidInvalidParam == 0x0001'0002u);
    STATIC_REQUIRE(engine::asset::kErrorGuidInvalidParam ==
                   engine::core::kErrorCoreInvalidParam);

    // Null 常量契约镜像：{0, 0}。
    STATIC_REQUIRE(IsNull(Guid::Null()));
    STATIC_REQUIRE(GuidEquals(Guid::Null(), Guid{0, 0}));
}

// =============================================================================
// t02 正常③④ + 异常③(部分)：Null 常量值、Equals/IsNull 基本语义、Null 输入下
//     全 API 安全（ToString(Null) 合法出规范零文本）；附带 ToString 精确格式
//     锚（MSB 优先 32 小写 hex、前导零与 a-f 字型、v1-frozen 格式权威）。
// =============================================================================
TEST_CASE("asset_gd.t02 Null 语义 Equals ToString 精确格式") {
    // Null 常量值 = {0, 0}；IsNull/Equals 基本语义。
    REQUIRE(Guid::Null().hi == 0);
    REQUIRE(Guid::Null().lo == 0);
    REQUIRE(IsNull(Guid::Null()));
    REQUIRE(IsNull(Guid{0, 0}));
    REQUIRE_FALSE(IsNull(Guid{0, 1}));
    REQUIRE_FALSE(IsNull(Guid{1, 0}));
    REQUIRE(GuidEquals(Guid::Null(), Guid::Null())); // Null==Null 为真
    REQUIRE(GuidEquals(Guid{0x12, 0x34}, Guid{0x12, 0x34}));
    REQUIRE_FALSE(GuidEquals(Guid{0x12, 0x34}, Guid{0x12, 0x35}));
    REQUIRE_FALSE(GuidEquals(Guid{0x12, 0x34}, Guid{0x13, 0x34}));
    REQUIRE_FALSE(GuidEquals(Guid::Null(), Guid{0, 1}));

    // Null 输入下全 API 安全：ToString(Null) 合法 = 32 个 '0'（可往返规范形式）。
    const FixedStr16 null_text = GuidToString(Guid::Null());
    REQUIRE(null_text.View() == kZeroText);
    REQUIRE(null_text.size() == 32);
    REQUIRE(null_text.data() != nullptr);

    // ToString 精确格式锚：MSB 优先 hi→lo、小写 hex、前导零保留（v1-frozen）。
    const Guid g{0x0123'4567'89ab'cdefULL, 0x8899'aabb'ccdd'eeffULL};
    REQUIRE(GuidToString(g).View() == "0123456789abcdef8899aabbccddeeff");
    const Guid h{0xffff'ffff'ffff'ffffULL, 0xdead'beef'cafe'babeULL};
    REQUIRE(GuidToString(h).View() == "ffffffffffffffffdeadbeefcafebabe");
    const Guid z{0x0000'0000'0000'0001ULL, 0x0000'0000'0000'0000ULL};
    REQUIRE(GuidToString(z).View() == "00000000000000010000000000000000");
}

// =============================================================================
// t03 正常①：文本往返（随机 1 万 Guid 全往返一致）——FromString(ToString(g))
//     逐值还原，覆盖 hi/lo 全 128 位空间（确定性 PRNG 驱动，无随机源）。
// =============================================================================
TEST_CASE("asset_gd.t03 文本往返 1 万随机 Guid") {
    constexpr std::size_t kRoundTrips = 10000;
    TestPrng prng(0x0d15ea5eU); // 确定性种子，可复现
    for (std::size_t i = 0; i < kRoundTrips; ++i) {
        const Guid original{prng.Next(), prng.Next()};
        const FixedStr16 text = GuidToString(original);

        // 文本格式前置断言：32 小写 hex、无分隔符（ASSET-R01 格式权威）。
        REQUIRE(text.View().size() == 32);
        const auto parsed = GuidFromString(text.View());
        REQUIRE(parsed.IsOk());
        REQUIRE(GuidEquals(parsed.value, original));

        // 反向锚定：解析值回文本仍逐字节一致（往返闭环唯一规范形式）。
        REQUIRE(GuidToString(parsed.value).View() == text.View());
    }
}

// =============================================================================
// t04 正常② + 边界①②③ + 异常③(部分)：生成幂等、空 content、1 字节、大
//     content（64MB）、生成值域排除 Null。
// =============================================================================
TEST_CASE("asset_gd.t04 生成幂等 空 一字节 64MB 值域排除Null") {
    // 正常②幂等：同输入两次生成逐字节相等。
    {
        TestPrng prng(0xa11ce5bU);
        for (int i = 0; i < 32; ++i) {
            const std::vector<std::byte> content = MakeContent(prng);
            const Guid a = GenerateGuidFromContent(content);
            const Guid b = GenerateGuidFromContent(content);
            REQUIRE(GuidEquals(a, b));
            REQUIRE_FALSE(IsNull(a));
        }
    }

    // 边界①空 content：合法（产确定值）、幂等、且 ≠Null。
    {
        const std::span<const std::byte> empty;
        const Guid a = GenerateGuidFromContent(empty);
        const Guid b = GenerateGuidFromContent(empty);
        REQUIRE(GuidEquals(a, b));
        REQUIRE_FALSE(IsNull(a));
    }

    // 边界②1 字节 content：确定值、幂等、≠Null；不同字节值产生不同 Guid。
    {
        const std::byte one{0x2a};
        const Guid a = GenerateGuidFromContent(std::span(&one, 1));
        const Guid b = GenerateGuidFromContent(std::span(&one, 1));
        REQUIRE(GuidEquals(a, b));
        REQUIRE_FALSE(IsNull(a));

        const std::byte two{0x2b};
        const Guid c = GenerateGuidFromContent(std::span(&two, 1));
        REQUIRE_FALSE(GuidEquals(a, c));
    }

    // 边界③大 content（64MB span）：单遍 O(n) 完成、幂等、≠Null。
    {
        std::vector<std::byte> big(kBigContentBytes);
        TestPrng prng(0x641111U);
        for (std::size_t i = 0; i < big.size(); i += 8) {
            const u64 word = prng.Next();
            for (std::size_t j = 0; j < 8 && i + j < big.size(); ++j) {
                big[i + j] = static_cast<std::byte>((word >> (8 * j)) & 0xFFu);
            }
        }
        const Guid a = GenerateGuidFromContent(big);
        const Guid b = GenerateGuidFromContent(big);
        REQUIRE(GuidEquals(a, b));
        REQUIRE_FALSE(IsNull(a));

        // 大 content 首尾单字节扰动 → Guid 必变（64MB 级敏感性抽检）。
        std::vector<std::byte> big2 = big;
        big2[0] = std::byte{0xff};
        const Guid c = GenerateGuidFromContent(big2);
        REQUIRE_FALSE(GuidEquals(a, c));
        std::vector<std::byte> big3 = big;
        big3[big3.size() - 1] = std::byte{0xff};
        const Guid d = GenerateGuidFromContent(big3);
        REQUIRE_FALSE(GuidEquals(a, d));
    }
}

// =============================================================================
// t05 边界④⑤ + 异常①②：FromString 大写规范化、全 f 边界字型、"000...0" ↔
//     Null 往返；长度 31/33/0 拒绝、非 hex 字符（g/空格/'-' 分隔符）拒绝——
//     显式失败不静默返回 Null（§5，错误码 = Core InvalidParam 语义）。
// =============================================================================
TEST_CASE("asset_gd.t05 FromString 规范化 边界字型 非法输入拒绝") {
    // 边界④大写输入 → 输出统一小写规范化（值解析等价）。
    {
        constexpr std::string_view upper = "0123456789ABCDEFFEDCBA9876543210";
        const auto r = GuidFromString(upper);
        REQUIRE(r.IsOk());
        REQUIRE(r.value.hi == 0x0123'4567'89ab'cdefULL);
        REQUIRE(r.value.lo == 0xfedc'ba98'7654'3210ULL);

        // 解析值经 ToString 回出小写规范形式（规范化闭环）。
        REQUIRE(GuidToString(r.value).View() == "0123456789abcdeffedcba9876543210");

        // 混合大小写等价大写。
        const auto m = GuidFromString("0123456789AbCdEfFeDcBa9876543210");
        REQUIRE(m.IsOk());
        REQUIRE(GuidEquals(m.value, r.value));
    }

    // 全 'f' 边界字型：hi/lo 均为最大值。
    {
        const auto r = GuidFromString("ffffffffffffffffffffffffffffffff");
        REQUIRE(r.IsOk());
        REQUIRE(r.value.hi == 0xffff'ffff'ffff'ffffULL);
        REQUIRE(r.value.lo == 0xffff'ffff'ffff'ffffULL);
    }

    // 边界⑤"000...0" ↔ Null 往返：解析合法（不视为错误）、值为 Null、回文本规范。
    {
        const auto r = GuidFromString(kZeroText);
        REQUIRE(r.IsOk());
        REQUIRE(IsNull(r.value));
        REQUIRE(GuidEquals(r.value, Guid::Null()));
        REQUIRE(GuidToString(r.value).View() == kZeroText);
        // Null → ToString → FromString 闭环全等。
        const auto back = GuidFromString(GuidToString(Guid::Null()).View());
        REQUIRE(back.IsOk());
        REQUIRE(GuidEquals(back.value, Guid::Null()));
    }

    // 异常①长度拒绝：31 / 33 / 0（空串）——显式失败，错误码 InvalidParam，
    // 不静默返回 Null。
    {
        const auto r31 = GuidFromString("0000000000000000000000000000000"); // 31
        REQUIRE(r31.IsErr());
        REQUIRE(r31.error == engine::asset::kErrorGuidInvalidParam);

        const auto r33 = GuidFromString("000000000000000000000000000000000"); // 33
        REQUIRE(r33.IsErr());
        REQUIRE(r33.error == engine::asset::kErrorGuidInvalidParam);

        const auto r0 = GuidFromString("");
        REQUIRE(r0.IsErr());
        REQUIRE(r0.error == engine::asset::kErrorGuidInvalidParam);

        // 失败态值域 = Guid{}（不携带半解析结果，防误吞）。
        REQUIRE(IsNull(r31.value));
    }

    // 异常②非 hex 字符拒绝：字母越界（g）、空白、'-‘ 分隔符（G-2 口径 A：
    // 严格 32 hex，分组格式拒绝）；合法 31 位 + 1 个非 hex 同样拒绝。
    {
        const auto rg = GuidFromString("0000000000000000000000000000000g"); // 31+g? 32 位含 g
        REQUIRE(rg.IsErr());
        REQUIRE(rg.error == engine::asset::kErrorGuidInvalidParam);

        const auto rg2 = GuidFromString("g0000000000000000000000000000000"); // 首字符 g
        REQUIRE(rg2.IsErr());
        REQUIRE(rg2.error == engine::asset::kErrorGuidInvalidParam);

        const auto rsp = GuidFromString("00000000 00000000000000000000000"); // 32 位含空格
        REQUIRE(rsp.IsErr());
        REQUIRE(rsp.error == engine::asset::kErrorGuidInvalidParam);

        // '-' 分隔符（8-4-4-4-12 分组形式）拒绝——单一规范形式纪律。
        const auto rdash = GuidFromString("01234567-89ab-cdef-0123-456789abcdef");
        REQUIRE(rdash.IsErr());
        REQUIRE(rdash.error == engine::asset::kErrorGuidInvalidParam);

        // 合法形状但中间含非 hex（'z'）：逐位校验生效。
        const auto rz = GuidFromString("0123456789abcdefzedcba9876543210");
        REQUIRE(rz.IsErr());
        REQUIRE(rz.error == engine::asset::kErrorGuidInvalidParam);
    }
}

// =============================================================================
// t06 并发①：同输入多线程并发 GenerateGuidFromContent / GuidToString 结果逐
//     一致（纯函数无共享态断言；Catch2 断言非线程安全 → worker 只记 atomic
//     标志，join 后主线程断言）。
// 时间纪律：worker steady_clock 截止（5s）+ 超时置失败标志退出；join 有界。
// =============================================================================
TEST_CASE("asset_gd.t06 并发同输入结果逐一致") {
    // 预生成固定输入集 + 单线程参考值（主线程先行，worker 只读）。
    constexpr std::size_t kInputs = 16;
    std::vector<std::vector<std::byte>> inputs;
    std::vector<Guid> ref_guids;
    std::vector<FixedStr16> ref_texts;
    inputs.reserve(kInputs);
    {
        TestPrng prng(0xc0ffeeU);
        for (std::size_t i = 0; i < kInputs; ++i) {
            inputs.push_back(MakeContent(prng));
        }
    }
    for (const auto& content : inputs) {
        ref_guids.push_back(GenerateGuidFromContent(content));
    }
    for (const Guid g : ref_guids) {
        ref_texts.push_back(GuidToString(g));
    }

    std::atomic<bool> mismatch{false};
    std::atomic<bool> timed_out{false};

    std::vector<std::thread> workers;
    workers.reserve(kConcurrentThreads);
    for (int t = 0; t < kConcurrentThreads; ++t) {
        workers.emplace_back([&inputs, &ref_guids, &ref_texts, &mismatch, &timed_out]() {
            const auto deadline = std::chrono::steady_clock::now() + kConcurrentDeadline;
            for (int round = 0; round < kConcurrentRounds; ++round) {
                if (std::chrono::steady_clock::now() > deadline) {
                    timed_out.store(true, std::memory_order_relaxed);
                    return;
                }
                for (std::size_t i = 0; i < inputs.size(); ++i) {
                    const Guid g = GenerateGuidFromContent(inputs[i]);
                    if (!GuidEquals(g, ref_guids[i])) {
                        mismatch.store(true, std::memory_order_relaxed);
                        return;
                    }
                    if (GuidToString(g).View() != ref_texts[i].View()) {
                        mismatch.store(true, std::memory_order_relaxed);
                        return;
                    }
                }
            }
        });
    }
    for (std::thread& w : workers) {
        w.join();
    }

    REQUIRE_FALSE(timed_out.load());
    REQUIRE_FALSE(mismatch.load());
}

// =============================================================================
// t07 哈希质量①②：10 万合成 content —— Null 碰撞率 = 0（值域排除 Null 红线）、
//     完全重复碰撞 = 0、hi/lo 位分布偏度抽检阈值内、域分隔可观测代理（hi≠lo
//     全样本 + 单字节扰动敏感性）。
// =============================================================================
TEST_CASE("asset_gd.t07 哈希质量 Null碰撞 位偏度 域分隔") {
    constexpr double kBitLow = 0.47; // 偏度抽检阈值（n=1e5，p=0.5，±3σ 余量）
    constexpr double kBitHigh = 0.53;

    TestPrng prng(0xfa113bU); // 确定性种子，可复现
    std::unordered_set<Guid, GuidHash, GuidEq> seen;
    seen.reserve(kHashSampleCount);

    u64 ones_hi[64] = {};
    u64 ones_lo[64] = {};
    std::size_t hi_ne_lo = 0;

    for (std::size_t s = 0; s < kHashSampleCount; ++s) {
        const Guid g = GenerateGuidFromContent(MakeContent(prng));

        // Null 碰撞率 = 0（生成器值域排除 Null）。
        REQUIRE_FALSE(IsNull(g));

        // 完全重复碰撞 = 0（不同 content → 不同 Guid）。
        REQUIRE(seen.insert(g).second);

        // 位分布偏度抽检：全 128 位逐位计 1 占比。
        for (int b = 0; b < 64; ++b) {
            ones_hi[b] += (g.hi >> b) & 1u;
            ones_lo[b] += (g.lo >> b) & 1u;
        }

        // 域分隔代理：hi 与 lo 域标签不同 → 同 content 两域哈希不重合。
        if (g.hi != g.lo) {
            ++hi_ne_lo;
        }
    }

    REQUIRE(hi_ne_lo == kHashSampleCount); // 域分隔：hi≠lo 全样本成立

    for (int b = 0; b < 64; ++b) {
        const double f_hi = static_cast<double>(ones_hi[b]) /
                            static_cast<double>(kHashSampleCount);
        const double f_lo = static_cast<double>(ones_lo[b]) /
                            static_cast<double>(kHashSampleCount);
        REQUIRE(f_hi >= kBitLow);
        REQUIRE(f_hi <= kBitHigh);
        REQUIRE(f_lo >= kBitLow);
        REQUIRE(f_lo <= kBitHigh);
    }

    // 域分隔敏感性：单字节扰动必变 Guid（抽样验证，非穷举）。
    for (int i = 0; i < 64; ++i) {
        const std::vector<std::byte> base = MakeContent(prng);
        std::vector<std::byte> perturbed = base;
        perturbed[perturbed.size() / 2] =
            static_cast<std::byte>(static_cast<std::uint8_t>(perturbed[perturbed.size() / 2]) ^ 0x01u);
        REQUIRE_FALSE(GuidEquals(GenerateGuidFromContent(base),
                                 GenerateGuidFromContent(perturbed)));
    }
}
