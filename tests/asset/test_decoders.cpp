// =============================================================================
// Asset/decoders 叶（AS-6）单元测试（详设 docs/asset/decoders_detailed_design.md
// v1.0 §8 清单逐项镜像；合成样本对照 AS-9 vCurrent 布局常量——常量镜像自被测
// decoders.cpp internal 段与 decode_internal.hpp 注记，AS-9 asset_formats.h 未在
// include/ 登记，集成期对账）
// 契约锚点：详设 §2（DecodeResult 成功/失败双态 API-R04）/§5（失败上抛原始上下文，
//           不静默）/§6（直通 <50µs、吞吐 ≥300MB/s/线程）/§8 清单/§9 D-1（单钩子
//           flags 分支）/D-4（FixedStr256 截断保留头部）/D-5（meshlet 预留段透传）；
//           rules/engine_rules.yaml（API-R04/MEM-R01/THR-R04/DEP-R08）
// 被测面（只读禁改）：include/asset/decoders.hpp + src/asset/decoders.cpp +
//           src/asset/loaders/ktex_stb_loader.cpp（解码分支 stb 封装）
//
// 编译（主会话闸门口径，逐字）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/asset/test_decoders.cpp -o test_decoders
// 完整链接变体（需被测实现体与 Core 分配器编译单元参与链接）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_decoders.cpp \
//     src/asset/decoders.cpp src/asset/loaders/ktex_stb_loader.cpp \
//     src/core/*.cpp src/core/*/*.cpp -o test_decoders
// 运行（强制时间限制口径）：
//   bash tools/run_test.sh ./test_decoders             # 整进程限时 60s
//   bash tools/run_test.sh ./test_decoders --per-case  # 逐用例隔离限时 30s/用例
// 闸门（主会话执行）：
//   python3 tools/gate.py fast asset/decoders   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full asset/decoders   # 全闸门：DEBUG+RELEASE+trap 三态并行（收官）
// 压力分档：[stress] 用例规模 = STRESS_SCALE 常量（调试档 1 = 千级迭代量级）；
//           全量档 -DSTRESS_FULL 重编（等价 -DSTRESS_SCALE=10）。
// 返修注记（fast 第 1 轮，2026-12-01）：8 例失败全为样本构造缺陷，实现侧零返修项——
//   ① MakeSimpleSample 漏写 u64 8 对齐保留间隙（头 36B≠40B）殃及 kmat/kanim 六例；
//   ② kmesh 索引流 u8 字节流冒充 u16×6（6B≠12B）两例；③ 索引流越界负样本被
//   meshlet 段字节补偿致消息错配一例。已修：样本计数×元素大小一致性全文件复核，
//   索引流统一经 U16LeBytes 构造；另清 vector<bool> 跨线程位共享竞态与 3 处 unused。
// 执行序注记：全部用例自持状态（用例内自建样本自毁，零跨用例依赖、零声明序耦合），
//           Catch2 v3 默认随机序可直接运行，无需 --order decl。
// 时间限制注记：并发用例主线程以 steady_clock 截止时间（10s）轮询完成计数，超时
//           置失败退出；全用例经 tools/run_test.sh 限时运行，TIMEOUT 即失败。
// 清单条目落点对照（详设 §8）：
//   正常   → 用例 1/3/5/6（四格式合成样本 + errorCtx 成功态为空断言）
//   边界   → 用例 2（多 mip 块序）/4（0 索引极小网格）/7（恰满/差一字节）/
//            8（1x1 + 直通与解码分支产物一致）/13（NoDecompressFallback 分支位）
//   异常   → 用例 9（魔法数）/10（截断网格流三段越界 + 值域拒绝）/11（mip 元数据
//            越界）/12（非法 PNG + 尺寸不符）/14（D-4 截断）
//   并发   → 用例 18/19（多 IO 线程同实现体 + 结果逐一致；TSAN 由全闸门三态承接）
//   性能   → 用例 20（直通 <50µs）/21（吞吐 [stress]）；"scratch 内零外部堆分配
//            探针"为运行时插桩项（MemAlloc 拦截面），黑盒不可探——本文件全部用例
//            scratch 传 nullptr 且解码成功（§3"单遍直拷无临时"行为面佐证），
//            插桩探针归 gate/集成期 MemTag 统计，见交付报告
//   集成   → 用例 15（AS-7 版本前置条件）/16（AS-3 Hook 指针调用链 + 失败上传播）/
//            17（AS-5 cpuBlob 一次性移交链）
//   合规   → 静态扫描项（stb include 仅 src/asset/loaders/、tinygltf 零引用、
//            RAHI/AS-2/AS-3 私有头零 include、MemTag=Asset 全分配扫描）由
//            tools/gate.py 机读扫描承接，非运行时用例（详设 §8 合规行口径）
// =============================================================================

#include <catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "asset/decoders.hpp"

using namespace engine::asset;
namespace core = engine::core;

#if defined(STRESS_FULL) && !defined(STRESS_SCALE)
#define STRESS_SCALE 10 // 全量档（-DSTRESS_FULL 等价 -DSTRESS_SCALE=10）
#endif
#ifndef STRESS_SCALE
#define STRESS_SCALE 1 // 调试档（千级迭代量级；快闸门口径）
#endif

namespace {

// ---- AS-9 vCurrent 布局常量镜像（与被测 decoders.cpp internal 段逐字对齐）----
constexpr core::u32 kFourccKtex = 0x5845544Bu;   // 'KTEX' 小端字节序 K,T,E,X
constexpr core::u32 kFourccKmesh = 0x53454D4Bu;  // 'KMES'
constexpr core::u32 kFourccKmat = 0x54414D4Bu;   // 'KMAT'
constexpr core::u32 kFourccKanim = 0x494E414Bu;  // 'KANI'
constexpr core::u32 kSchemaKtex = 0x00020001u;
constexpr core::u32 kSchemaKmesh = 0x00020002u;
constexpr core::u32 kSchemaKmat = 0x00020003u;
constexpr core::u32 kSchemaKanim = 0x00020004u;
constexpr core::u32 kVersionCurrent = 0x00010000u; // 仅校验存在性（详设 §7）
constexpr core::u32 kKtexHeaderBytes = 48u;
constexpr core::u32 kKtexFlagPixelsReady = 1u << 0;
constexpr core::u32 kKmeshHeaderBytes = 56u;
constexpr core::u32 kSimpleHeaderBytes = 40u;

// ---- 字节流构建器（小端、字段连续无填充，MEM-R08 逐字段 memcpy）----------------
struct Blob {
    std::vector<core::u8> b;

    void U32(core::u32 v) {
        core::u8 tmp[4];
        std::memcpy(tmp, &v, 4);
        b.insert(b.end(), tmp, tmp + 4);
    }
    void U64(core::u64 v) {
        core::u8 tmp[8];
        std::memcpy(tmp, &v, 8);
        b.insert(b.end(), tmp, tmp + 8);
    }
    void Patch32(std::size_t at, core::u32 v) { std::memcpy(b.data() + at, &v, 4); }
    void Patch64(std::size_t at, core::u64 v) { std::memcpy(b.data() + at, &v, 8); }
    void Raw(const core::u8* p, std::size_t n) { b.insert(b.end(), p, p + n); }
    void Raw(const std::vector<core::u8>& v) { b.insert(b.end(), v.begin(), v.end()); }
    void Fill(std::size_t n, core::u8 val) { b.insert(b.end(), n, val); }
    std::size_t Size() const { return b.size(); }
};

DecodeContext MakeCtx(const std::vector<core::u8>& blob, core::u32 flagBits = 0) {
    DecodeContext ctx;
    ctx.blob = std::span<const core::u8>(blob.data(), blob.size());
    ctx.flags.bits = flagBits;
    ctx.scratch = nullptr; // v1 单遍直拷无临时（§3）——scratch 契约入口保留，nullptr 即成功
    return ctx;
}

// 成功断言 + 产物快照（Free 前拷出，AS-5 所有权链）。
std::vector<core::u8> ExpectOkAndCopy(DecodeResult&& r, std::string_view what) {
    INFO(what);
    REQUIRE(r.errorCtx.IsEmpty()); // 成功：errorCtx 空（API-R04 双态）
    REQUIRE(r.cpuBlob.data != nullptr);
    REQUIRE(r.cpuBlob.tag == core::MemTag::Asset); // MEM-R01：Tag=Asset
    std::vector<core::u8> copy(r.cpuBlob.data, r.cpuBlob.data + r.cpuBlob.size);
    r.cpuBlob.Free(); // 调用方归还（幂等，内存叶契约）
    return copy;
}

void ExpectFail(const DecodeResult& r, std::string_view what) {
    INFO(what);
    REQUIRE_FALSE(r.errorCtx.IsEmpty()); // 失败：原始上下文必填（API-R04 不静默）
    REQUIRE(r.cpuBlob.data == nullptr);  // 失败：cpuBlob 空
}

core::u32 ReadU32Of(const std::vector<core::u8>& v, std::size_t at) {
    core::u32 x;
    std::memcpy(&x, v.data() + at, 4);
    return x;
}
core::u64 ReadU64Of(const std::vector<core::u8>& v, std::size_t at) {
    core::u64 x;
    std::memcpy(&x, v.data() + at, 8);
    return x;
}

// ---- .ktex 合成样本（对照 AS-9：头 48B + mip 表 + 像素区）----------------------
struct KtexMip {
    core::u64 off;    // 相对表后像素区基址
    core::u64 size;
};

Blob MakeKtexPassthroughSample(core::u32 w, core::u32 h, core::u32 pixelFormat,
                               const std::vector<KtexMip>& mips,
                               const std::vector<core::u8>& pixelRegion, core::u32 texFlags) {
    Blob out;
    out.U32(kFourccKtex);
    out.U32(kSchemaKtex);
    out.U32(kVersionCurrent);
    out.U32(w);
    out.U32(h);
    out.U32(pixelFormat);
    out.U32(static_cast<core::u32>(mips.size()));
    out.U32(texFlags);
    const core::u64 payloadBytes = static_cast<core::u64>(mips.size()) * 16u + pixelRegion.size();
    out.U64(kKtexHeaderBytes); // payloadOffset
    out.U64(payloadBytes);     // payloadBytes
    for (const KtexMip& m : mips) {
        out.U64(m.off);
        out.U64(m.size);
    }
    out.Raw(pixelRegion);
    return out;
}

// ---- .kmesh 合成样本（头 56B + 顶点流 + 索引流 + meshlet 预留段）----------------
Blob MakeKmeshSample(core::u32 vertexCount, core::u32 vertexStride, core::u32 indexCount,
                     core::u32 indexFormat, const std::vector<core::u8>& vertices,
                     const std::vector<core::u8>& indices,
                     const std::vector<core::u8>& meshletMeta) {
    Blob out;
    out.U32(kFourccKmesh);
    out.U32(kSchemaKmesh);
    out.U32(kVersionCurrent);
    out.U32(vertexCount);
    out.U32(vertexStride);
    out.U32(indexCount);
    out.U32(indexFormat);
    out.U32(static_cast<core::u32>(meshletMeta.size()));
    const core::u64 vertexOff = kKmeshHeaderBytes;
    const core::u64 indexOff = vertexOff + vertices.size();
    const core::u64 meshletOff = indexOff + indices.size();
    out.U64(vertexOff);
    out.U64(indexOff);
    out.U64(meshletOff);
    out.Raw(vertices);
    out.Raw(indices);
    out.Raw(meshletMeta);
    return out;
}

// ---- .kmat/.kanim 合成样本（头 40B：count/reserved/块 off/bytes）----------------
// AS-9 布局：[12]count [16]reserved [24]off [32]bytes——u64 字段 8 对齐，
// 偏移 20..23 为保留间隙（4B 零填充），漏写即头 36B（fast 第 1 轮返修实证）。
Blob MakeSimpleSample(core::u32 fourcc, core::u32 schema, core::u32 count, core::u32 reserved,
                      const std::vector<core::u8>& block) {
    Blob out;
    out.U32(fourcc);
    out.U32(schema);
    out.U32(kVersionCurrent);
    out.U32(count);
    out.U32(reserved);
    out.Fill(4, 0x00); // 偏移 20..23 = 布局保留间隙（u64 8 对齐）
    out.U64(kSimpleHeaderBytes); // off @24
    out.U64(block.size());       // bytes @32
    out.Raw(block);
    return out;
}

// u16 索引序列 → 小端字节流（kmesh 索引流"计数×元素大小=字节数"一致性保障）。
std::vector<core::u8> U16LeBytes(std::initializer_list<core::u16> values) {
    std::vector<core::u8> out;
    out.reserve(values.size() * 2);
    for (const core::u16 v : values) {
        core::u8 tmp[2];
        std::memcpy(tmp, &v, 2);
        out.insert(out.end(), tmp, tmp + 2);
    }
    return out;
}

// ---- 最小 PNG 生成器（RGBA8、filter 0、zlib stored 块）——解码分支驱动用 ---------
core::u32 Crc32(const std::vector<core::u8>& d) {
    core::u32 c = 0xFFFFFFFFu;
    for (core::u8 byte : d) {
        c ^= byte;
        for (int k = 0; k < 8; ++k) {
            const core::u32 mask = 0u - (c & 1u);
            c = (c >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~c;
}

core::u32 Adler32(const std::vector<core::u8>& d) {
    core::u32 a = 1, bsum = 0;
    for (core::u8 byte : d) {
        a = (a + byte) % 65521u;
        bsum = (bsum + a) % 65521u;
    }
    return (bsum << 16) | a;
}

void AppendBe32(std::vector<core::u8>& v, core::u32 x) {
    v.push_back(static_cast<core::u8>(x >> 24));
    v.push_back(static_cast<core::u8>(x >> 16));
    v.push_back(static_cast<core::u8>(x >> 8));
    v.push_back(static_cast<core::u8>(x));
}

std::vector<core::u8> MakePngChunk(const char type[4], const std::vector<core::u8>& data) {
    std::vector<core::u8> chunk;
    AppendBe32(chunk, static_cast<core::u32>(data.size()));
    std::vector<core::u8> crcInput;
    crcInput.insert(crcInput.end(), type, type + 4);
    crcInput.insert(crcInput.end(), data.begin(), data.end());
    for (int i = 0; i < 4; ++i) { chunk.push_back(static_cast<core::u8>(type[i])); }
    chunk.insert(chunk.end(), data.begin(), data.end());
    AppendBe32(chunk, Crc32(crcInput));
    return chunk;
}

std::vector<core::u8> MakePngRgba(core::u32 w, core::u32 h, const std::vector<core::u8>& rgba) {
    // raw = 每行 {filter=0} + w*4 像素
    std::vector<core::u8> raw;
    for (core::u32 y = 0; y < h; ++y) {
        raw.push_back(0u);
        raw.insert(raw.end(), rgba.begin() + static_cast<std::ptrdiff_t>(y) * w * 4,
                   rgba.begin() + static_cast<std::ptrdiff_t>(y + 1) * w * 4);
    }
    // zlib（0x78 0x01 + stored deflate 块 + adler32）
    std::vector<core::u8> z;
    z.push_back(0x78u);
    z.push_back(0x01u);
    std::size_t pos = 0;
    do {
        const std::size_t len = (raw.size() - pos > 65535u) ? 65535u : raw.size() - pos;
        z.push_back((pos + len == raw.size()) ? 1u : 0u);
        z.push_back(static_cast<core::u8>(len & 0xFFu));
        z.push_back(static_cast<core::u8>(len >> 8));
        z.push_back(static_cast<core::u8>((~len) & 0xFFu));
        z.push_back(static_cast<core::u8>((~len >> 8) & 0xFFu));
        z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos),
                 raw.begin() + static_cast<std::ptrdiff_t>(pos + len));
        pos += len;
    } while (pos < raw.size());
    const core::u32 adler = Adler32(raw);
    z.push_back(static_cast<core::u8>(adler >> 24));
    z.push_back(static_cast<core::u8>(adler >> 16));
    z.push_back(static_cast<core::u8>(adler >> 8));
    z.push_back(static_cast<core::u8>(adler));

    std::vector<core::u8> ihdr;
    AppendBe32(ihdr, w);
    AppendBe32(ihdr, h);
    ihdr.push_back(8u);  // bit depth
    ihdr.push_back(6u);  // color type = RGBA
    ihdr.push_back(0u);  // compression
    ihdr.push_back(0u);  // filter
    ihdr.push_back(0u);  // interlace

    std::vector<core::u8> png = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    const auto ihdrChunk = MakePngChunk("IHDR", ihdr);
    const auto idatChunk = MakePngChunk("IDAT", z);
    const auto iendChunk = MakePngChunk("IEND", {});
    png.insert(png.end(), ihdrChunk.begin(), ihdrChunk.end());
    png.insert(png.end(), idatChunk.begin(), idatChunk.end());
    png.insert(png.end(), iendChunk.begin(), iendChunk.end());
    return png;
}

// 解码分支驱动样本：像素非就绪格式 + payload = stb 编码图像（PNG）。
Blob MakeKtexEncodedSample(core::u32 w, core::u32 h, const std::vector<core::u8>& png) {
    Blob out;
    out.U32(kFourccKtex);
    out.U32(kSchemaKtex);
    out.U32(kVersionCurrent);
    out.U32(w);
    out.U32(h);
    out.U32(0u); // pixelFormat = R8G8B8A8（解码分支固定产物）
    out.U32(0u); // mipCount 仅占位（解码分支固定产单 mip）
    out.U32(0u); // texFlags：像素块非就绪 → 走 stb 解码分支
    out.U64(kKtexHeaderBytes);
    out.U64(png.size());
    out.Raw(png);
    return out;
}

// ---- 计时辅助（steady_clock 截止时间口径，禁无限等待）---------------------------
double SecondsSince(const std::chrono::steady_clock::time_point& t0) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace

// =============================================================================
// 正常面（详设 §8 行 1：四格式合成样本解码正确 + errorCtx 成功态为空）
// =============================================================================

TEST_CASE("decoders/正常：ktex 直通分支合成样本字段逐一比对（像素就绪格式）",
          "[asset][decoders]") {
    // 4x2 RGBA8，单 mip；像素区内容已知。
    std::vector<core::u8> region(32);
    for (std::size_t i = 0; i < region.size(); ++i) {
        region[i] = static_cast<core::u8>(i * 7u + 1u);
    }
    const std::vector<KtexMip> mips = {{.off = 0, .size = 32}};
    const Blob sample = MakeKtexPassthroughSample(4, 2, 0, mips, region, kKtexFlagPixelsReady);
    DecodeResult r = DecodeKtexImpl(MakeCtx(sample.b));
    const std::vector<core::u8> out = ExpectOkAndCopy(std::move(r), "ktex 直通分支");

    REQUIRE(out.size() == 16 + 16 + 32); // 统一头 + 1 mip 表项 + 像素区
    REQUIRE(ReadU32Of(out, 0) == 4);     // width
    REQUIRE(ReadU32Of(out, 4) == 2);     // height
    REQUIRE(ReadU32Of(out, 8) == 0);     // pixelFormat = R8G8B8A8
    REQUIRE(ReadU32Of(out, 12) == 1);    // mipCount
    REQUIRE(ReadU64Of(out, 16) == 0);    // mip0 重定基偏移
    REQUIRE(ReadU64Of(out, 24) == 32);   // mip0 size
    REQUIRE(std::memcmp(out.data() + 32, region.data(), 32) == 0); // 像素块逐字节
}

TEST_CASE("decoders/正常：kmesh 顶点与索引流字段逐一比对 加 meshlet 预留段透传字节一致",
          "[asset][decoders]") {
    std::vector<core::u8> vertices(4 * 16); // 4 顶点 × stride 16
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        vertices[i] = static_cast<core::u8>(i + 0x40);
    }
    std::vector<core::u8> indices = U16LeBytes({0, 1, 2, 0, 2, 3}); // u16 × 6 = 12B
    std::vector<core::u8> meshlet = {0xDE, 0xAD, 0xBE, 0xEF, 0x11}; // 预留段（不解析，透传）
    const Blob sample =
        MakeKmeshSample(4, 16, 6, 0, vertices, indices, meshlet);
    DecodeResult r = DecodeKmeshImpl(MakeCtx(sample.b));
    const std::vector<core::u8> out = ExpectOkAndCopy(std::move(r), "kmesh");

    const core::u64 vBytes = 4 * 16, iBytes = 6 * 2, mBytes = 5;
    REQUIRE(out.size() == 40 + vBytes + iBytes + mBytes);
    REQUIRE(ReadU32Of(out, 0) == 4);      // vertexCount
    REQUIRE(ReadU32Of(out, 4) == 16);     // vertexStride
    REQUIRE(ReadU32Of(out, 8) == 6);      // indexCount
    REQUIRE(ReadU32Of(out, 12) == 0);     // indexFormat = u16
    REQUIRE(ReadU64Of(out, 16) == vBytes);
    REQUIRE(ReadU64Of(out, 24) == iBytes);
    REQUIRE(ReadU64Of(out, 32) == mBytes);
    REQUIRE(std::memcmp(out.data() + 40, vertices.data(), vertices.size()) == 0);
    REQUIRE(std::memcmp(out.data() + 40 + vBytes, indices.data(), indices.size()) == 0);
    // D-5：meshlet 预留段透传不解析——逐字节一致
    REQUIRE(std::memcmp(out.data() + 40 + vBytes + iBytes, meshlet.data(), meshlet.size()) == 0);
}

TEST_CASE("decoders/正常：kmat 材质参数块装载（count 透传 加 块透传）", "[asset][decoders]") {
    std::vector<core::u8> block = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
    const Blob sample = MakeSimpleSample(kFourccKmat, kSchemaKmat, 3, 0, block);
    DecodeResult r = DecodeKmatImpl(MakeCtx(sample.b));
    const std::vector<core::u8> out = ExpectOkAndCopy(std::move(r), "kmat");

    REQUIRE(out.size() == 12 + block.size());
    REQUIRE(ReadU32Of(out, 0) == 3);              // count
    REQUIRE(ReadU64Of(out, 4) == block.size());   // bytes
    REQUIRE(std::memcmp(out.data() + 12, block.data(), block.size()) == 0); // v1 透传
}

TEST_CASE("decoders/正常：kanim 关键轨道装载（count 透传 加 块透传）", "[asset][decoders]") {
    std::vector<core::u8> block(24);
    for (std::size_t i = 0; i < block.size(); ++i) {
        block[i] = static_cast<core::u8>(0x90 + i);
    }
    const Blob sample = MakeSimpleSample(kFourccKanim, kSchemaKanim, 5, 0, block);
    DecodeResult r = DecodeKanimImpl(MakeCtx(sample.b));
    const std::vector<core::u8> out = ExpectOkAndCopy(std::move(r), "kanim");

    REQUIRE(out.size() == 12 + block.size());
    REQUIRE(ReadU32Of(out, 0) == 5);
    REQUIRE(ReadU64Of(out, 4) == block.size());
    REQUIRE(std::memcmp(out.data() + 12, block.data(), block.size()) == 0);
}

// =============================================================================
// 边界面（详设 §8 行 2）
// =============================================================================

TEST_CASE("decoders/边界：多 mip 层级块序（存储序非块序 加 重定基偏移）", "[asset][decoders]") {
    // 3 mip，尺寸 {3,5,2}；存储布局刻意非 mip 序：mip2 在区首，mip0/mip1 随后。
    std::vector<core::u8> region(10);
    for (std::size_t i = 0; i < region.size(); ++i) {
        region[i] = static_cast<core::u8>(i + 1);
    }
    const std::vector<KtexMip> mips = {
        {.off = 2, .size = 3}, // mip0 @ [2,5)
        {.off = 5, .size = 5}, // mip1 @ [5,10)
        {.off = 0, .size = 2}, // mip2 @ [0,2)
    };
    const Blob sample = MakeKtexPassthroughSample(2, 2, 0, mips, region, kKtexFlagPixelsReady);
    DecodeResult r = DecodeKtexImpl(MakeCtx(sample.b));
    const std::vector<core::u8> out = ExpectOkAndCopy(std::move(r), "ktex 多 mip 块序");

    REQUIRE(ReadU32Of(out, 12) == 3);
    // 重定基：run 累计 {0,3,8}
    REQUIRE(ReadU64Of(out, 16) == 0);
    REQUIRE(ReadU64Of(out, 24) == 3);
    REQUIRE(ReadU64Of(out, 32) == 3);
    REQUIRE(ReadU64Of(out, 40) == 5);
    REQUIRE(ReadU64Of(out, 48) == 8);
    REQUIRE(ReadU64Of(out, 56) == 2);
    // 块序保持：产物像素区 = mip0 字节、mip1 字节、mip2 字节顺序拼接
    REQUIRE(std::memcmp(out.data() + 64, region.data() + 2, 3) == 0);      // mip0
    REQUIRE(std::memcmp(out.data() + 67, region.data() + 5, 5) == 0);      // mip1
    REQUIRE(std::memcmp(out.data() + 72, region.data() + 0, 2) == 0);      // mip2
}

TEST_CASE("decoders/边界：0 索引网格极小样本（索引流与 meshlet 段皆零）", "[asset][decoders]") {
    std::vector<core::u8> vertices(2 * 8); // 2 顶点 × stride 8
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        vertices[i] = static_cast<core::u8>(i);
    }
    const Blob sample = MakeKmeshSample(2, 8, 0, 0, vertices, {}, {});
    DecodeResult r = DecodeKmeshImpl(MakeCtx(sample.b));
    const std::vector<core::u8> out = ExpectOkAndCopy(std::move(r), "kmesh 0 索引");

    REQUIRE(out.size() == 40 + 16); // 头 + 顶点流（索引/meshlet 零字节）
    REQUIRE(ReadU32Of(out, 8) == 0);     // indexCount = 0
    REQUIRE(ReadU64Of(out, 24) == 0);    // indexBytes = 0
    REQUIRE(ReadU64Of(out, 32) == 0);    // meshletBytes = 0
    REQUIRE(std::memcmp(out.data() + 40, vertices.data(), vertices.size()) == 0);
}

TEST_CASE("decoders/边界：blob 恰满成功与差一字节失败（头部与数据段双向）",
          "[asset][decoders]") {
    // kmat：恰 40B 头 + 空数据块 → 成功（count=0/bytes=0 合法）
    {
        const Blob sample = MakeSimpleSample(kFourccKmat, kSchemaKmat, 0, 0, {});
        REQUIRE(sample.Size() == kSimpleHeaderBytes);
        DecodeResult r = DecodeKmatImpl(MakeCtx(sample.b));
        const std::vector<core::u8> out = ExpectOkAndCopy(std::move(r), "kmat 恰满头");
        REQUIRE(out.size() == 12);
        REQUIRE(ReadU32Of(out, 0) == 0);
        REQUIRE(ReadU64Of(out, 4) == 0);
    }
    // kmat：差一字节（39B）→ 头部不足失败
    {
        Blob short38;
        short38.Fill(kSimpleHeaderBytes - 1, 0xAB);
        DecodeResult r = DecodeKmatImpl(MakeCtx(short38.b));
        ExpectFail(r, "kmat 头部差一字节");
        REQUIRE(r.errorCtx.View().find("头部不足") != std::string_view::npos);
    }
    // kmesh：顶点流恰达 blob 末尾 → 成功；少一字节 → 顶点流越界失败
    {
        std::vector<core::u8> vertices(8, 0x5A);
        Blob sample = MakeKmeshSample(1, 8, 0, 0, vertices, {}, {});
        DecodeResult r = DecodeKmeshImpl(MakeCtx(sample.b));
        const std::vector<core::u8> out = ExpectOkAndCopy(std::move(r), "kmesh 恰满");
        REQUIRE(out.size() == 40 + 8);

        sample.b.pop_back(); // 差一字节
        const DecodeResult r2 = DecodeKmeshImpl(MakeCtx(sample.b));
        ExpectFail(r2, "kmesh 顶点流差一字节");
        REQUIRE(r2.errorCtx.View().find("顶点流越界") != std::string_view::npos);
    }
}

TEST_CASE("decoders/边界：1x1 纹理极小样本 加 直通分支与解码分支产物一致（D-1）",
          "[asset][decoders]") {
    const std::vector<core::u8> pixel = {0x12, 0x34, 0x56, 0x78}; // 1x1 RGBA8
    // 直通分支：像素就绪格式 + 单 mip 表项
    const Blob passSample =
        MakeKtexPassthroughSample(1, 1, 0, {{.off = 0, .size = 4}}, pixel, kKtexFlagPixelsReady);
    DecodeResult rp = DecodeKtexImpl(MakeCtx(passSample.b));
    const std::vector<core::u8> passOut = ExpectOkAndCopy(std::move(rp), "ktex 1x1 直通");

    // 解码分支：像素非就绪 + payload = 同像素内容的 PNG
    const std::vector<core::u8> png = MakePngRgba(1, 1, pixel);
    const Blob encSample = MakeKtexEncodedSample(1, 1, png);
    DecodeResult rd = DecodeKtexImpl(MakeCtx(encSample.b));
    const std::vector<core::u8> decOut = ExpectOkAndCopy(std::move(rd), "ktex 1x1 解码");

    // 两分支产物逐字节一致（统一头 + 1 mip 表项 + 像素区）
    REQUIRE(passOut.size() == 32 + 4);
    REQUIRE(decOut == passOut);
    REQUIRE(ReadU32Of(passOut, 8) == 0); // pixelFormat = R8G8B8A8
    REQUIRE(ReadU32Of(passOut, 12) == 1); // 解码分支固定产单 mip
    REQUIRE(std::memcmp(passOut.data() + 32, pixel.data(), 4) == 0);
}

TEST_CASE("decoders/边界：NoDecompressFallback 分支位语义（就绪直通 与 非就绪拒绝）",
          "[asset][decoders]") {
    // 位命中 + 像素就绪格式：直通分支照常工作（flags 不改变头内 texFlags 判定）
    std::vector<core::u8> region(4, 0x77);
    const Blob ready = MakeKtexPassthroughSample(1, 1, 0, {{.off = 0, .size = 4}}, region,
                                                 kKtexFlagPixelsReady);
    {
        DecodeResult r = DecodeKtexImpl(MakeCtx(ready.b, LoadFlags::kNoDecompressFallback));
        ExpectOkAndCopy(std::move(r), "就绪 加 fallback 位");
    }
    // 位命中 + 像素非就绪：解码回退按位面禁用 → 失败上抛
    {
        std::vector<core::u8> png = MakePngRgba(1, 1, {1, 2, 3, 4});
        const Blob enc = MakeKtexEncodedSample(1, 1, png);
        const DecodeResult r = DecodeKtexImpl(MakeCtx(enc.b, LoadFlags::kNoDecompressFallback));
        ExpectFail(r, "非就绪 加 fallback 位");
        REQUIRE(r.errorCtx.View().find("NoDecompressFallback") != std::string_view::npos);
    }
    // LoadFlags::Has 语义自检
    LoadFlags flags;
    flags.bits = LoadFlags::kNoDecompressFallback;
    REQUIRE(flags.Has(LoadFlags::kNoDecompressFallback));
    REQUIRE_FALSE(flags.Has(1u << 3));
    flags.bits = 0;
    REQUIRE_FALSE(flags.Has(LoadFlags::kNoDecompressFallback));
}

// =============================================================================
// 异常面（详设 §8 行 3：失败 加 原始上下文非空，API-R04）
// =============================================================================

TEST_CASE("decoders/异常：魔法数不匹配（fourcc 错 与 schemaId 错，四格式全覆盖）",
          "[asset][decoders]") {
    // ktex：magic 错
    {
        Blob s = MakeKtexPassthroughSample(1, 1, 0, {{.off = 0, .size = 4}}, std::vector<core::u8>(4, 0),
                                           kKtexFlagPixelsReady);
        s.Patch32(0, 0x12345678u);
        ExpectFail(DecodeKtexImpl(MakeCtx(s.b)), "ktex magic 错");
        // 还原 magic、改 schemaId 错
        s.Patch32(0, kFourccKtex);
        s.Patch32(4, kSchemaKmesh);
        ExpectFail(DecodeKtexImpl(MakeCtx(s.b)), "ktex schema 错");
        REQUIRE(DecodeKtexImpl(MakeCtx(s.b)).errorCtx.View().find("魔法数不匹配") !=
                std::string_view::npos);
    }
    // kmesh/kmat/kanim：magic 错（各一格）
    {
        Blob s = MakeKmeshSample(0, 0, 0, 0, {}, {}, {});
        s.Patch32(0, kFourccKmat);
        ExpectFail(DecodeKmeshImpl(MakeCtx(s.b)), "kmesh magic 错");
    }
    {
        Blob s = MakeSimpleSample(kFourccKmat, kSchemaKmat, 0, 0, {});
        s.Patch32(0, kFourccKanim);
        ExpectFail(DecodeKmatImpl(MakeCtx(s.b)), "kmat magic 错");
    }
    {
        Blob s = MakeSimpleSample(kFourccKanim, kSchemaKanim, 0, 0, {});
        s.Patch32(4, kSchemaKtex);
        ExpectFail(DecodeKanimImpl(MakeCtx(s.b)), "kanim schema 错");
    }
    // 空 blob / 短头：头部不足
    {
        std::vector<core::u8> empty;
        const DecodeResult r = DecodeKtexImpl(MakeCtx(empty));
        ExpectFail(r, "空 blob");
        REQUIRE(r.errorCtx.View().find("头部不足") != std::string_view::npos);
    }
}

TEST_CASE("decoders/异常：截断网格流三段越界逐段拒绝 加 索引格式与步长值域拒绝",
          "[asset][decoders]") {
    std::vector<core::u8> vertices(16, 0x11);
    std::vector<core::u8> indices(4, 0x22);
    std::vector<core::u8> meshlet(4, 0x33);
    // 顶点流越界：vertexCount 声明 4×16 但流仅 16B
    {
        Blob s = MakeKmeshSample(2, 16, 2, 0, vertices, indices, meshlet);
        const DecodeResult r = DecodeKmeshImpl(MakeCtx(s.b));
        ExpectFail(r, "kmesh 顶点流越界");
        REQUIRE(r.errorCtx.View().find("顶点流越界") != std::string_view::npos);
    }
    // 索引流越界：indexCount 声明 4 条 u16（需 8B）但流仅 4B，且后继段零补偿
    //（meshlet 缺席——若 meshlet 有字节会前移补偿使越界不触发，fast 第 1 轮返修实证）
    {
        Blob s = MakeKmeshSample(1, 16, 4, 0, vertices, indices, {});
        const DecodeResult r = DecodeKmeshImpl(MakeCtx(s.b));
        ExpectFail(r, "kmesh 索引流越界");
        REQUIRE(r.errorCtx.View().find("索引流越界") != std::string_view::npos);
    }
    // meshlet 预留段越界：声明 8B 但流仅 4B
    {
        Blob s = MakeKmeshSample(1, 16, 2, 0, vertices, indices, meshlet);
        s.Patch32(28, 8u); // meshletMetaSize = 8
        const DecodeResult r = DecodeKmeshImpl(MakeCtx(s.b));
        ExpectFail(r, "kmesh meshlet 段越界");
        REQUIRE(r.errorCtx.View().find("meshlet") != std::string_view::npos);
    }
    // 索引格式值域拒绝：indexFormat=2
    {
        Blob s = MakeKmeshSample(1, 16, 2, 2, vertices, indices, meshlet);
        const DecodeResult r = DecodeKmeshImpl(MakeCtx(s.b));
        ExpectFail(r, "kmesh indexFormat 非法");
        REQUIRE(r.errorCtx.View().find("索引格式非法") != std::string_view::npos);
    }
    // 步长非法拒绝：vertexCount!=0 且 vertexStride=0
    {
        Blob s = MakeKmeshSample(4, 0, 2, 0, {}, indices, meshlet);
        const DecodeResult r = DecodeKmeshImpl(MakeCtx(s.b));
        ExpectFail(r, "kmesh vertexStride=0");
        REQUIRE(r.errorCtx.View().find("顶点步长非法") != std::string_view::npos);
    }
}

TEST_CASE("decoders/异常：mip 元数据越界读拒绝 与 payload 区越界拒绝", "[asset][decoders]") {
    std::vector<core::u8> region(8, 0x99);
    // mip[1] 元数据越界：off+size 超出像素可用区
    {
        const std::vector<KtexMip> mips = {{.off = 0, .size = 4}, {.off = 4, .size = 8}};
        const Blob s = MakeKtexPassthroughSample(1, 1, 0, mips, region, kKtexFlagPixelsReady);
        const DecodeResult r = DecodeKtexImpl(MakeCtx(s.b));
        ExpectFail(r, "mip1 元数据越界");
        REQUIRE(r.errorCtx.View().find("mip[1]") != std::string_view::npos);
        REQUIRE(r.errorCtx.View().find("元数据越界") != std::string_view::npos);
    }
    // mip[0] 单项越界
    {
        const std::vector<KtexMip> mips = {{.off = 100, .size = 1}};
        const Blob s = MakeKtexPassthroughSample(1, 1, 0, mips, region, kKtexFlagPixelsReady);
        ExpectFail(DecodeKtexImpl(MakeCtx(s.b)), "mip0 off 越界");
    }
    // 直通分支 mipCount=0 非法
    {
        const Blob s = MakeKtexPassthroughSample(1, 1, 0, {}, {}, kKtexFlagPixelsReady);
        const DecodeResult r = DecodeKtexImpl(MakeCtx(s.b));
        ExpectFail(r, "直通 mipCount=0");
        REQUIRE(r.errorCtx.View().find("mipCount=0") != std::string_view::npos);
    }
    // payload 区越界：payloadBytes 超出 blob
    {
        Blob s = MakeKtexPassthroughSample(1, 1, 0, {{.off = 0, .size = 4}}, region,
                                           kKtexFlagPixelsReady);
        s.Patch64(40, 4096u); // payloadBytes 抬高
        const DecodeResult r = DecodeKtexImpl(MakeCtx(s.b));
        ExpectFail(r, "payload 越界");
        REQUIRE(r.errorCtx.View().find("payload 区越界") != std::string_view::npos);
    }
    // kmat 数据块越界
    {
        Blob s = MakeSimpleSample(kFourccKmat, kSchemaKmat, 1, 0, {1, 2, 3, 4});
        s.Patch64(32, 4096u); // bytes 抬高
        const DecodeResult r = DecodeKmatImpl(MakeCtx(s.b));
        ExpectFail(r, "kmat 数据块越界");
        REQUIRE(r.errorCtx.View().find("数据块越界") != std::string_view::npos);
    }
}

TEST_CASE("decoders/异常：非法 PNG 失败上传播 与 解码尺寸与元数据不符拒绝",
          "[asset][decoders]") {
    // 非法 PNG：payload 非图像数据 → stb 解码失败，原始上下文透传非空
    {
        std::vector<core::u8> garbage(64, 0xA5);
        const Blob s = MakeKtexEncodedSample(1, 1, garbage);
        const DecodeResult r = DecodeKtexImpl(MakeCtx(s.b));
        ExpectFail(r, "非法 PNG");
        REQUIRE(r.errorCtx.View().find("stb 解码失败") != std::string_view::npos);
    }
    // 合法 PNG 但尺寸与头元数据不符
    {
        const std::vector<core::u8> png = MakePngRgba(2, 2, std::vector<core::u8>(16, 0x7F));
        const Blob s = MakeKtexEncodedSample(4, 4, png); // 头声明 4x4，实际 2x2
        const DecodeResult r = DecodeKtexImpl(MakeCtx(s.b));
        ExpectFail(r, "尺寸不符");
        REQUIRE(r.errorCtx.View().find("解码尺寸与元数据不符") != std::string_view::npos);
    }
}

TEST_CASE("decoders/异常：FixedStr256 截断保留头部语义段（D-4：原因在前）",
          "[asset][decoders]") {
    FixedStr256 s;
    REQUIRE(s.IsEmpty());
    // >255 字符：截断至 255，保留头部语义段
    std::string longText = "ROOT_CAUSE: ";
    longText += std::string(400, 'x');
    s.Set(longText);
    REQUIRE(s.size == 255);
    REQUIRE_FALSE(s.IsEmpty());
    REQUIRE(s.View().size() == 255);
    REQUIRE(s.View().substr(0, 12) == "ROOT_CAUSE: ");
    // 短文本往返 与 Clear
    s.Set("ktex: 短错误");
    REQUIRE(s.View() == "ktex: 短错误");
    s.Clear();
    REQUIRE(s.IsEmpty());
    REQUIRE(s.View().empty());
    // 零长 Set
    s.Set("");
    REQUIRE(s.IsEmpty());
}

// =============================================================================
// 集成面（详设 §8 行 6：AS-3 / AS-7 / AS-5）
// =============================================================================

TEST_CASE("decoders/集成：AS-3 Hook 指针调用链（四实现体经函数指针调用 加 失败上传播）",
          "[asset][decoders]") {
    using HookFn = DecodeResult (*)(const DecodeContext&) noexcept;
    const HookFn hooks[4] = {&DecodeKtexImpl, &DecodeKmeshImpl, &DecodeKmatImpl, &DecodeKanimImpl};

    // 成功链：每钩子经指针调用合法样本
    {
        std::vector<core::u8> region(4, 0x42);
        const Blob ktex =
            MakeKtexPassthroughSample(1, 1, 0, {{.off = 0, .size = 4}}, region, kKtexFlagPixelsReady);
        const Blob kmesh = MakeKmeshSample(1, 4, 1, 0, {1, 2, 3, 4}, U16LeBytes({0}), {});
        const Blob kmat = MakeSimpleSample(kFourccKmat, kSchemaKmat, 1, 0, {9, 9});
        const Blob kanim = MakeSimpleSample(kFourccKanim, kSchemaKanim, 2, 0, {7, 7, 7, 7});
        const std::vector<core::u8>* samples[4] = {&ktex.b, &kmesh.b, &kmat.b, &kanim.b};
        for (int i = 0; i < 4; ++i) {
            DecodeResult r = hooks[i](MakeCtx(*samples[i]));
            ExpectOkAndCopy(std::move(r), "Hook 指针成功链");
        }
    }
    // 失败链：垃圾输入（8B，短于任何头）经指针调用逐钩子失败上传播（errorCtx 非空）
    {
        std::vector<core::u8> garbage(8, 0x00);
        for (int i = 0; i < 4; ++i) {
            const DecodeResult r = hooks[i](MakeCtx(garbage));
            ExpectFail(r, "Hook 指针失败链");
        }
    }
}

TEST_CASE("decoders/集成：AS-7 输入已 vCurrent（本叶不做版本判定，version 仅校验存在性）",
          "[asset][decoders]") {
    const core::u32 versions[] = {0u, 1u, 0x00010000u, 0xDEADBEEFu, 0xFFFFFFFFu};
    for (const core::u32 version : versions) {
        std::vector<core::u8> vertices(8, 0x33);
        Blob s = MakeKmeshSample(1, 8, 0, 0, vertices, {}, {});
        s.Patch32(8, version); // version 字段任意值不拒绝
        DecodeResult r = DecodeKmeshImpl(MakeCtx(s.b));
        ExpectOkAndCopy(std::move(r), "AS-7 版本任意值");
    }
}

TEST_CASE("decoders/集成：AS-5 cpuBlob 一次性移交链（移动转移 加 深拷贝值语义 加 Free 幂等）",
          "[asset][decoders]") {
    std::vector<core::u8> block(16);
    for (std::size_t i = 0; i < block.size(); ++i) {
        block[i] = static_cast<core::u8>(0xE0 + i);
    }
    DecodeResult r = DecodeKmatImpl(MakeCtx(MakeSimpleSample(kFourccKmat, kSchemaKmat, 2, 0, block).b));
    REQUIRE(r.errorCtx.IsEmpty());

    // 移动转移：源归空，目标承接（一次性所有权链，不留存）
    core::OwnedBuffer owned = std::move(r.cpuBlob);
    REQUIRE(r.cpuBlob.data == nullptr);
    REQUIRE(owned.data != nullptr);
    REQUIRE(owned.size == 12 + block.size());
    REQUIRE(std::memcmp(owned.data + 12, block.data(), block.size()) == 0);

    // 深拷贝值语义：副本独立、逐字节一致
    core::OwnedBuffer copy = owned;
    REQUIRE(copy.data != owned.data);
    REQUIRE(copy.size == owned.size);
    REQUIRE(std::memcmp(copy.data, owned.data, owned.size) == 0);

    // Free 幂等
    copy.Free();
    copy.Free();
    owned.Free();
    owned.Free();
}

// =============================================================================
// 并发面（详设 §8 行 4：多 IO 线程并发同一实现体，零共享可变态，结果逐一致）
// =============================================================================

TEST_CASE("decoders/并发：多 IO 线程并发调用同一实现体 加 并发解码结果逐一致（纯函数性）",
          "[asset][decoders][stress]") {
    constexpr core::u32 kThreads = 4;
    const core::u32 kRounds = 1000u * static_cast<core::u32>(STRESS_SCALE);

    // 共享只读样本（零共享可变态：实现体仅读输入）
    std::vector<core::u8> region(64);
    for (std::size_t i = 0; i < region.size(); ++i) {
        region[i] = static_cast<core::u8>(i * 3u + 5u);
    }
    const Blob ktexSample =
        MakeKtexPassthroughSample(4, 4, 0, {{.off = 0, .size = 64}}, region, kKtexFlagPixelsReady);
    std::vector<core::u8> vertices(32, 0x5C);
    std::vector<core::u8> indices = U16LeBytes({0, 1, 2, 1, 3, 2}); // u16 × 6 = 12B
    const Blob kmeshSample = MakeKmeshSample(2, 16, 6, 0, vertices, indices, {});
    const Blob kmatSample = MakeSimpleSample(kFourccKmat, kSchemaKmat, 4, 0, region);

    std::vector<std::vector<core::u8>> results(kThreads);
    // 独立 bool 元素（禁 vector<bool>：位压缩存储下相邻位同字共享，多线程写 = 数据竞态）
    bool failed[kThreads] = {};
    std::atomic<core::u32> done{0};
    std::atomic<bool> stop{false};

    // 各 worker 独占一个格式实现体（同函数多线程重入 + 跨格式并行）
    auto worker = [&](core::u32 id) {
        results[id].reserve(64 + 64);
        for (core::u32 round = 0; round < kRounds; ++round) {
            if (stop.load(std::memory_order_relaxed)) { break; }
            DecodeResult rk = DecodeKtexImpl(MakeCtx(ktexSample.b));
            DecodeResult rm = DecodeKmeshImpl(MakeCtx(kmeshSample.b));
            DecodeResult ra = DecodeKmatImpl(MakeCtx(kmatSample.b));
            if (rk.errorCtx.IsEmpty() && rm.errorCtx.IsEmpty() && ra.errorCtx.IsEmpty() &&
                round == 0) {
                results[id].assign(rk.cpuBlob.data, rk.cpuBlob.data + rk.cpuBlob.size);
                results[id].insert(results[id].end(), rm.cpuBlob.data,
                                   rm.cpuBlob.data + rm.cpuBlob.size);
                results[id].insert(results[id].end(), ra.cpuBlob.data,
                                   ra.cpuBlob.data + ra.cpuBlob.size);
            }
            if (!rk.errorCtx.IsEmpty() || !rm.errorCtx.IsEmpty() || !ra.errorCtx.IsEmpty()) {
                failed[id] = true;
                stop.store(true, std::memory_order_relaxed);
                break;
            }
            rk.cpuBlob.Free();
            rm.cpuBlob.Free();
            ra.cpuBlob.Free();
        }
        done.fetch_add(1, std::memory_order_relaxed);
    };

    std::vector<std::thread> threads;
    threads.reserve(kThreads);
    for (core::u32 t = 0; t < kThreads; ++t) {
        threads.emplace_back(worker, t); // 按值捕获 id（陷阱 8：禁引用捕获悬垂）
    }
    // steady_clock 截止时间轮询（10s），超时置失败退出，禁无限等待
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (done.load(std::memory_order_relaxed) < kThreads &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const bool finishedInTime = done.load(std::memory_order_relaxed) == kThreads;
    stop.store(true, std::memory_order_relaxed);
    for (std::thread& t : threads) {
        t.join(); // worker 迭代数有界，截止确认后 join 即返
    }
    REQUIRE(finishedInTime); // 截止时间内完成（TIMEOUT 即失败口径）
    for (core::u32 t = 0; t < kThreads; ++t) {
        INFO("worker " << t);
        REQUIRE_FALSE(failed[t]);
    }
    // 结果逐一致：各线程首拍快照逐字节相同（纯函数性断言）
    for (core::u32 t = 1; t < kThreads; ++t) {
        REQUIRE(results[t] == results[0]);
    }
    REQUIRE(results[0].size() == (16 + 16 + 64) + (40 + 32 + 12) + (12 + 64));
}

TEST_CASE("decoders/并发：多 IO 线程并发 stb 解码分支结果逐一致", "[asset][decoders][stress]") {
    constexpr core::u32 kThreads = 4;
    const core::u32 kRounds = 200u * static_cast<core::u32>(STRESS_SCALE);

    const std::vector<core::u8> pixel = {0xA1, 0xB2, 0xC3, 0xD4};
    const std::vector<core::u8> png = MakePngRgba(1, 1, pixel);
    const Blob sample = MakeKtexEncodedSample(1, 1, png);

    std::vector<std::vector<core::u8>> results(kThreads);
    std::atomic<core::u32> done{0};
    std::atomic<bool> stop{false};

    auto worker = [&](core::u32 id) {
        for (core::u32 round = 0; round < kRounds; ++round) {
            if (stop.load(std::memory_order_relaxed)) { break; }
            DecodeResult r = DecodeKtexImpl(MakeCtx(sample.b));
            if (!r.errorCtx.IsEmpty()) {
                stop.store(true, std::memory_order_relaxed);
                break;
            }
            if (round == 0) {
                results[id].assign(r.cpuBlob.data, r.cpuBlob.data + r.cpuBlob.size);
            }
            r.cpuBlob.Free();
        }
        done.fetch_add(1, std::memory_order_relaxed);
    };

    std::vector<std::thread> threads;
    threads.reserve(kThreads);
    for (core::u32 t = 0; t < kThreads; ++t) {
        threads.emplace_back(worker, t);
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (done.load(std::memory_order_relaxed) < kThreads &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const bool finishedInTime = done.load(std::memory_order_relaxed) == kThreads;
    stop.store(true, std::memory_order_relaxed);
    for (std::thread& t : threads) {
        t.join();
    }
    REQUIRE(finishedInTime);
    for (core::u32 t = 1; t < kThreads; ++t) {
        REQUIRE(results[t] == results[0]);
    }
    REQUIRE(results[0].size() == 32 + 4);
    REQUIRE(std::memcmp(results[0].data() + 32, pixel.data(), 4) == 0);
}

// =============================================================================
// 性能面（详设 §8 行 5 与 §6 预算）
// =============================================================================

TEST_CASE("decoders/性能：直通分支低于 50 微秒（元数据整理路径）", "[asset][decoders]") {
    // 256x256 RGBA8 单 mip（256KB 像素块）直通解码
    std::vector<core::u8> region(256 * 256 * 4, 0x3C);
    const Blob sample =
        MakeKtexPassthroughSample(256, 256, 0, {{.off = 0, .size = region.size()}}, region,
                                  kKtexFlagPixelsReady);
    const DecodeContext ctx = MakeCtx(sample.b);
    // 预热（含首拍分配/缓存效应），随后取 16 拍最小值
    double minSeconds = 1e9;
    for (int i = 0; i < 24; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        DecodeResult r = DecodeKtexImpl(ctx);
        const double elapsed = SecondsSince(t0);
        REQUIRE(r.errorCtx.IsEmpty());
        r.cpuBlob.Free();
        if (i >= 8 && elapsed < minSeconds) {
            minSeconds = elapsed;
        }
    }
    INFO("直通分支最小耗时 " << minSeconds * 1e6 << " 微秒");
    REQUIRE(minSeconds < 50e-6); // 详设 §6：直通 <50µs
}

TEST_CASE("decoders/性能：流拷贝吞吐不低于 300MB 每秒每线程（M4 验收回归）",
          "[asset][decoders][stress]") {
    // 32MiB 顶点流 kmesh（memcpy 主导路径），多拍累计吞吐
    constexpr std::size_t kStreamBytes = 32u * 1024u * 1024u;
    const core::u32 kVertexStride = 64;
    const core::u32 kVertexCount = static_cast<core::u32>(kStreamBytes / kVertexStride);
    std::vector<core::u8> vertices(kStreamBytes, 0x6A);
    const Blob sample = MakeKmeshSample(kVertexCount, kVertexStride, 0, 0, vertices, {}, {});

    const core::u32 kIters = 4u * static_cast<core::u32>(STRESS_SCALE);
    const auto t0 = std::chrono::steady_clock::now();
    for (core::u32 i = 0; i < kIters; ++i) {
        DecodeResult r = DecodeKmeshImpl(MakeCtx(sample.b));
        REQUIRE(r.errorCtx.IsEmpty());
        REQUIRE(r.cpuBlob.size == 40 + kStreamBytes);
        r.cpuBlob.Free();
    }
    const double seconds = SecondsSince(t0);
    const double mbPerSec =
        static_cast<double>(kStreamBytes) * static_cast<double>(kIters) / seconds / (1024.0 * 1024.0);
    INFO("吞吐 " << mbPerSec << " MB/s（单线程，" << kIters << " 拍，DEBUG 口径）");
    REQUIRE(seconds > 0.0);
    REQUIRE(mbPerSec >= 300.0); // ≥300MB/s/线程（详设 §6）
}

// =============================================================================
// 合规面注记（详设 §8 行 7：静态扫描项，非运行时用例——由 tools/gate.py 承接）：
//   DEP-R08：stb include 仅 src/asset/loaders/ 目录白名单（本叶唯一落点）；
//   D-3：tinygltf 符号零引用；RAHI/AS-2/AS-3 私有头零 include 扫描；
//   MEM-R01：MemTag=Asset 全分配扫描（含 stb 回调绑定 StbAlloc/StbRealloc/StbFree）。
// 运行时佐证：本文件全部 DecodeContext.scratch = nullptr 且解码成功（§3 单遍直拷
//   无临时堆分配的行为面印证）；MemTag=Asset 已于 ExpectOkAndCopy 断言。
// =============================================================================
