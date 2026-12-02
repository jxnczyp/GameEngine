// =============================================================================
// Asset/asset·importers 叶（AS-10 导入器：assetc 工具侧导入编排支撑库）· 单元测试
// 依据：docs/asset/importers_detailed_design.md §8 单元测试清单（派发提示词内联契约
//       原文为唯一真值，零再读纪律执行）。
// 被测面（只读禁改）：include/asset/importers.hpp 公共契约 + src/asset/importers.cpp
//       实现（831 业务行，叶内自足最小 glTF 2.0 解析器，IM-2 口径登记）。
// harness 风格：同构 tests/asset/test_persistence.cpp（Catch2 amalgamated 自带 main /
//       "asset_im.tNN" 命名 / 用例 ↔ §8 清单映射头注 / 4 空格缩进 / steady_clock 截止）。
// 替身 TU 口径：无——真值 TU 入链（importers.cpp + persistence.cpp + guid.cpp +
//       loaders/ktex_stb_loader.cpp + core 全量）；零替身段。
// 运行口径：
//   1. [IO] 标注（THR-R04）：全部触盘用例主线程经 platform_detail::MarkCurrentThreadAsIO
//      登记；并发 worker 各自登记；无轮询等待循环（worker 有界 + steady_clock 截止置
//      失败标志）。
//   2. fixture：/tmp 注册区 TempDir（pid+序号，RAII 清理，零仓库残留）。
//   3. 双模式兼容：用例全自持（零跨用例依赖；静态析构序坑核查：本 TU 无 bus 类静态、
//      fixture 无排空析构面）→ 整进程与 --per-case 均成立，无需 --order decl。
//   4. 时间限制：全部经 tools/run_test.sh 限时（整进程 60s / --per-case 30s），
//      并发/压测均有界 + 截止预算 kDeadlineSeconds；TIMEOUT 即失败。
//   5. trap 预期：本叶零 KASSERT trap 面——EXPECT_GUARDS importers = 0；本文件不定义
//      *_TEST_ASSERT_TRAP、无 trap 段（实现内 Debug 双跑 KASSERT 为幂等红线兜底，
//      无公开注入面，不构成 trap 用例）。
//   6. 压力分档（v1.10）：[stress] 用例迭代规模 = 文件内常量 STRESS_SCALE（调试档
//      1024 千级 / -DSTRESS_FULL 全量 20000）；大网格 kBigMeshVertices（调试档 65536 /
//      全量 1048577 = 详设"顶点>百万"全量承载）。
// 编译命令（自验真值闭包）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party -pthread \
//     tests/third_party/catch_amalgamated.cpp tests/asset/test_importers.cpp \
//     src/asset/importers.cpp src/asset/persistence.cpp src/asset/guid.cpp \
//     src/asset/loaders/ktex_stb_loader.cpp src/core/*.cpp src/core/*/*.cpp \
//     -o build/bin/test_importers
//   全量压力档：追加 -DSTRESS_FULL。
// 闸门（主会话执行，禁本 agent 自行运行）：
//   python3 tools/gate.py fast asset/importers / full asset/importers
// 【G-1 闭包缝登记（回报主会话）】leaf_graph asset/importers deps = [guid, persistence]
//   不含 src/asset/loaders/ktex_stb_loader.cpp；importers.cpp 经 decode_internal.hpp
//   直调 detail::DecodeKtexStbImage（唯一定义点在该 TU）→ 闸门闭包将链接失败
//   （undefined DecodeKtexStbImage）。建议 impl_extra 登记（asset/decoders 先例）。
//
// ====================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ==================
// 正常① 四格式全链经契约头回读 → t10(.kmesh)/t08(.kmat)/t09(.kanim，D6 翻转)/
//        t17(.ktex，D2 翻转：16B 契约头+解码核产物头尾随)；写盘+固化链 → t13
// 正常② GUID 生成/固化往返幂等 → t03；正常③ 离线决策对齐 → t18（IM-D1 返修翻转：
//        成功面元数据全链 mipCount=D4 公式/format/srgb/compressMode）
// 边界① 空 glTF 场景 → t05；边界② 单顶点极小样本 → t06；边界③ 大网格>百万定序 →
//        t24 [stress]；边界④ mip 链边界 → t18（D4 公式 4×4→3 级锚定）；边界⑤
//        诊断满载截断 → t16（IM-D5 裁定消解：truncated 恒 0 锚定）
// 异常① 非法源/截断具名诊断+零半成品 → t11+t12；异常② GUID 碰撞告警 → SKIP-1
//        （口径-1 归 assetc 编排侧，t03 供给基元）；异常③ 固化失败回滚 → t14
//        （口径-2 PIN，缺删除原语）+t15（写盘失败零残留）；异常④ 浮点非确定注入 →
//        SKIP-2（无注入面，t19/t22 外部承载）
// 并发① 多资产并行导入无共享可变态 → t20（TSAN 归全闸门）；并发② 同源并发双导逐一致 → t21
// 性能① 幂等压测 → t22 [stress]；性能② 10 万资产批量耗时报表 → t23 [stress]
// 集成 AS-1 → t03；AS-9 → t10/t13；AS-6 解码核链 → t17；AS-7 → t02/t01
// 合规 → 口径-5 静态扫描归主会话闸门；本 TU 承接 t25 MemTag=Asset 账面守恒
//
// ============ 缺陷登记处置状态（2026-12-02 返修落地，翻转面执行完毕） ============
// IM-D1（已返修·t18 翻转）：OfflineTextureDecide 按 AS-6 统一 ktex 产物布局解析
//   （width@0/height@4 + size≥32 + pixelFormat@8==0 + mip0 闭合校验），合法图像源
//   成功路径可达；mipCount = D4 契约公式。
// IM-D2（已返修·t17 翻转）：ImportTexture runtimeFormat 补封 VersionedAssetHeader
//   （16B 契约头 + 解码核 32B 产物头 + 像素区@48，四格式 AS-9 同构）。
// IM-D3（已返修·t12/t14/t16 翻转）：失败路径经 FailOutput 结构化承载——诊断体
//   （diagnosticCount/Diagnostics）+ guidMetaPath 路径交付随 Result 上抛。
// IM-D4（已返修·同步）：MipChainCount = floor(log2(max(w,h)))+1（NPOT 链长修正）。
// IM-D5（已消解·主会话裁定 a，2026-12-02）：诊断截断阈值服务于 assetc 长会话累计面
//   ——单次导入 Session::Add ≤2 次（每失败路径 Add 即 return false），truncated 恒
//   false 合法，契约不违背，不返修实现；t16 改为 diagnosticsTruncated 恒 0 锚定。
// IM-D6（已返修·t09 翻转）：clip 表双计头撤除——tableBytes = clip+samp+chan+names+
//   data 五段和（不含布局头），记录自 clipTable 起点 rel 0 排布，声明 offset 与实际
//   落点一致（clipCount/reserved 由 KanimLayout 契约头承载）。
// IM-D7（已收紧·t12 ⑰ 新增承载面）：accessor 越出 bufferView 声明长度现必失败
//   （宽松缓冲区全长放行撤除，对齐"写盘前全量校验"语义）。
// 口径-2 补注（D3 落地后更新）：固化失败路径 guidMetaPath 现实际承载已写主文件路径
//   （outPath+".guid" 定位面）——t14 断言翻转 guidMetaPathSize>0；"回滚删除主文件"
//   仍缺平台删除原语（实现头注缺陷候选②存续，主文件留存口径不变）。
// 口径-1：GUID 碰撞告警归 assetc 编排侧（实现头注缺陷候选①裁定），本叶零进程级状态
//   （SKIP-1，t03 供给比对基元）。
// 口径-2：固化失败"已写格式文件回滚删除"（详设 §5）缺平台删除原语（FileSystem 无
//   DeleteFileBlocking）→ 现行 = 具名错误码上抛 + 主文件留存 + guidMetaPath 承载
//   （D3 落地后承载面已可达）；平台原语增补后翻转留存断言。
// 口径-3：Kmat 48B 条目布局 / Kanim clipTable 段内布局（D6 修正后 = [ClipRec×N]
//   [SamplerRec×S][ChannelRec×C][names][data]，记录 rel 0 起排、offset 不含布局头）
//   = importers.cpp 头注惯例承载（AS-9 未登记，缺陷候选）——t08/t09 按该口径锚定。
// 口径-4：浮点非确定注入无公开面（SKIP-2）；Debug 双跑 diff 断言为实现体内 KASSERT
//   兜底（IM-3 方案 A），外部幂等观测由 t19/t22 承载。
// 口径-5：§8 合规项（tinygltf/stb include 扫描/运行时零入边/RAHI 零引用/确定性扫描/
//   MemTag 扫描）归主会话闸门静态扫描；本 TU 承接 t25 行为级账面守恒。
// 比对结论：IM-D1/D2/D3/D4/D6/D7 返修落地并完成测试翻转（IM-D5 经主会话裁定 a 消解
//   不返修）；返修后实现行为与冻结契约逐条一致（ImportSource 分流/EmitFirstVersion
//   Schema 登记表/GenerateAndSolidify 幂等/四格式契约头逐字段/写盘时序/零半成品/
//   诊断结构化承载/并发零共享可变态 对账通过）。
// =============================================================================

#include <catch_amalgamated.hpp>

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "asset/importers.hpp"
#include "asset/guid.hpp"
#include "asset/persistence.hpp"

namespace fs = std::filesystem;
using namespace engine::asset;
namespace core = engine::core;

namespace {

using core::u8;
using core::u16;
using core::u32;
using core::u64;
using Clock = std::chrono::steady_clock;

// 错误码预期别名（Core 段 NotFound 头面未登记常量——test_persistence 先例同口径）。
constexpr core::ErrorCode kExpectNotFoundCore = 0x0001'0005u;
constexpr core::ErrorCode kExpectMemoryInfra = 0x0014u;

// 压力分档常量（调试档默认千级，-DSTRESS_FULL 切全量档）。
#if defined(STRESS_FULL)
constexpr u64 STRESS_SCALE = 20000;
constexpr u32 kBigMeshVertices = 1048577; // 详设 §8"顶点>百万"全量承载
#else
constexpr u64 STRESS_SCALE = 1024;
constexpr u32 kBigMeshVertices = 65536;
#endif

// 并发/压测统一截止预算（steady_clock；超时置失败标志——任何 TIMEOUT 视为失败）。
constexpr double kDeadlineSeconds = 25.0;

bool EnsureHeapReady() {
    static bool s_ready = false;
    if (s_ready) {
        return true;
    }
    core::AllocProfile profile;
    profile.generalHeapBytes = u64{256} << 20; // 大网格全量档 3×17MB 峰值 + 批量驻留预算
    profile.emergencyReserveBytes = u64{16} << 20;
    const core::Result<void> r = core::GeneralHeapInit(profile);
    s_ready = r.IsOk() || r.error == kExpectMemoryInfra;
    return s_ready;
}

void EnsureIOMarked() {
    // THR-R04 登记入口：FileSystem 阻塞原语 DEBUG 违规断言前置。
    core::platform_detail::MarkCurrentThreadAsIO();
}

class TempDir {
public:
    TempDir() {
        static std::atomic<u32> seq{0};
        path_ = fs::temp_directory_path() /
                ("im_ut_" + std::to_string(static_cast<long>(::getpid())) + "_" +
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

// ---- 字节序读写 helper（LE 主机基线，逐字段 memcpy）--------------------------
void PushU16(std::vector<u8>& v, u16 x) {
    v.push_back(static_cast<u8>(x & 0xFF));
    v.push_back(static_cast<u8>((x >> 8) & 0xFF));
}
void PushU32(std::vector<u8>& v, u32 x) {
    for (int i = 0; i < 4; ++i) {
        v.push_back(static_cast<u8>((x >> (8 * i)) & 0xFF));
    }
}
void PushF32(std::vector<u8>& v, float x) {
    u32 bits = 0;
    std::memcpy(&bits, &x, 4);
    PushU32(v, bits);
}
void PatchU32(std::vector<u8>& v, std::size_t off, u32 x) {
    for (int i = 0; i < 4; ++i) {
        v[off + static_cast<std::size_t>(i)] = static_cast<u8>((x >> (8 * i)) & 0xFF);
    }
}
u32 RdU32(const u8* p, u64 off) {
    u32 v;
    std::memcpy(&v, p + off, 4);
    return v;
}
u64 RdU64(const u8* p, u64 off) {
    u64 v;
    std::memcpy(&v, p + off, 8);
    return v;
}
float RdF32(const u8* p, u64 off) {
    float v;
    std::memcpy(&v, p + off, 4);
    return v;
}
bool NearF32(float a, float b) { return std::fabs(a - b) < 1.0e-5f; }

struct OutView {
    const u8* d = nullptr;
    u64 n = 0;
    u32 U32(u64 off) const { return RdU32(d, off); }
    u64 U64(u64 off) const { return RdU64(d, off); }
    float F32(u64 off) const { return RdF32(d, off); }
};

// ---- base64 编码（标准表 + '=' 填充；glTF data: URI 用）----------------------
std::string B64Encode(const std::vector<u8>& bytes) {
    static const char* kTable =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    std::size_t i = 0;
    while (i + 3 <= bytes.size()) {
        const u32 n = (u32(bytes[i]) << 16) | (u32(bytes[i + 1]) << 8) | u32(bytes[i + 2]);
        out += kTable[(n >> 18) & 63];
        out += kTable[(n >> 12) & 63];
        out += kTable[(n >> 6) & 63];
        out += kTable[n & 63];
        i += 3;
    }
    const std::size_t rest = bytes.size() - i;
    if (rest == 1) {
        const u32 n = u32(bytes[i]) << 16;
        out += kTable[(n >> 18) & 63];
        out += kTable[(n >> 12) & 63];
        out += "==";
    } else if (rest == 2) {
        const u32 n = (u32(bytes[i]) << 16) | (u32(bytes[i + 1]) << 8);
        out += kTable[(n >> 18) & 63];
        out += kTable[(n >> 12) & 63];
        out += kTable[(n >> 6) & 63];
        out += '=';
    }
    return out;
}

std::string BytesAsString(const std::vector<u8>& v) {
    return std::string(reinterpret_cast<const char*>(v.data()), v.size());
}

// ---- 24bpp BMP 构造（stb 可解码；bottom-up 行序）------------------------------
// 颜色函数（top-down (x,y)）：R=(x*40+y*7+10)%256 G=(x*13+y*29+20)%256
// B=(x*57+y*5+100)%256 A=255；期望 RGBA 由 ExpectedRgba 同式产出。
u8 BmpChannel(int x, int y, int comp) {
    const int v = comp == 0 ? (x * 40 + y * 7 + 10)
                            : comp == 1 ? (x * 13 + y * 29 + 20) : (x * 57 + y * 5 + 100);
    return static_cast<u8>(v % 256);
}
std::vector<u8> ExpectedRgba(int w, int h) {
    std::vector<u8> px;
    px.reserve(std::size_t(w) * std::size_t(h) * 4);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            px.push_back(BmpChannel(x, y, 0));
            px.push_back(BmpChannel(x, y, 1));
            px.push_back(BmpChannel(x, y, 2));
            px.push_back(255);
        }
    }
    return px;
}
std::vector<u8> MakeBmp(int w, int h) {
    const std::size_t rowBytes = std::size_t(w) * 3;
    const std::size_t pad = (4 - rowBytes % 4) % 4;
    const std::size_t dataSize = (rowBytes + pad) * std::size_t(h);
    std::vector<u8> f;
    f.push_back('B');
    f.push_back('M');
    PushU32(f, u32(54 + dataSize));
    PushU16(f, 0);
    PushU16(f, 0);
    PushU32(f, 54);
    PushU32(f, 40); // BITMAPINFOHEADER
    PushU32(f, u32(w));
    PushU32(f, u32(h)); // 正高 = bottom-up
    PushU16(f, 1);
    PushU16(f, 24);
    PushU32(f, 0); // BI_RGB
    PushU32(f, u32(dataSize));
    PushU32(f, 0);
    PushU32(f, 0);
    PushU32(f, 0);
    PushU32(f, 0);
    for (int y = h - 1; y >= 0; --y) {
        for (int x = 0; x < w; ++x) {
            f.push_back(BmpChannel(x, y, 2)); // BGR
            f.push_back(BmpChannel(x, y, 1));
            f.push_back(BmpChannel(x, y, 0));
        }
        for (std::size_t k = 0; k < pad; ++k) {
            f.push_back(0);
        }
    }
    return f;
}

// ---- glTF JSON 构造（.gltf data:base64 URI / GLB 容器）------------------------
std::string DataUri(const std::vector<u8>& bytes) {
    return "data:application/octet-stream;base64," + B64Encode(bytes);
}

// 单 primitive kmesh 源（.gltf）：POSITION VEC3 f32 + 可选 indices（idxCount==0 = 非索引）
std::string MakeKmeshGltf(u32 vertexCount, const std::vector<u8>& pos, u32 idxCount,
                          u32 idxComp, const std::vector<u8>& idx) {
    std::vector<u8> all = pos;
    all.insert(all.end(), idx.begin(), idx.end());
    std::string j = "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"";
    j += DataUri(all);
    j += "\",\"byteLength\":" + std::to_string(all.size()) + "}],";
    j += "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":" + std::to_string(pos.size()) + "}";
    if (idxCount > 0) {
        j += ",{\"buffer\":0,\"byteOffset\":" + std::to_string(pos.size()) +
             ",\"byteLength\":" + std::to_string(idx.size()) + "}";
    }
    j += "],\"accessors\":[{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":" +
         std::to_string(vertexCount) + ",\"type\":\"VEC3\"}";
    if (idxCount > 0) {
        j += ",{\"bufferView\":1,\"byteOffset\":0,\"componentType\":" + std::to_string(idxComp) +
             ",\"count\":" + std::to_string(idxCount) + ",\"type\":\"SCALAR\"}";
    }
    j += "],\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}";
    if (idxCount > 0) {
        j += ",\"indices\":1";
    }
    j += "}]}]}";
    return j;
}

// 单 primitive kmesh 源 JSON（GLB 变体：buffer 0 = 内嵌 BIN 块，无 uri）
std::string MakeKmeshGlbJson(u32 vertexCount, u64 posLen, u32 idxCount, u32 idxComp, u64 idxLen) {
    std::string j = "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"byteLength\":" +
                    std::to_string(posLen + idxLen) + "}],";
    j += "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":" + std::to_string(posLen) + "},";
    j += "{\"buffer\":0,\"byteOffset\":" + std::to_string(posLen) + ",\"byteLength\":" + std::to_string(idxLen) + "}],";
    j += "\"accessors\":[{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":" +
         std::to_string(vertexCount) + ",\"type\":\"VEC3\"},";
    j += "{\"bufferView\":1,\"byteOffset\":0,\"componentType\":" + std::to_string(idxComp) +
         ",\"count\":" + std::to_string(idxCount) + ",\"type\":\"SCALAR\"}],";
    j += "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"indices\":1}]}]}";
    return j;
}

// GLB 容器封装：12B 头 + JSON 块（0x4E4F534A）+ 可选 BIN 块（0x004E4942）
std::vector<u8> MakeGlb(const std::string& json, const std::vector<u8>* bin) {
    std::vector<u8> f;
    const u32 total = u32(12 + 8 + json.size() + (bin != nullptr ? 8 + bin->size() : 0));
    PushU32(f, 0x46546C67u); // "glTF"
    PushU32(f, 2);
    PushU32(f, total);
    PushU32(f, u32(8 + json.size()));
    PushU32(f, 0x4E4F534Au); // "JSON"
    f.insert(f.end(), json.begin(), json.end());
    if (bin != nullptr) {
        PushU32(f, u32(8 + bin->size()));
        PushU32(f, 0x004E4942u); // "BIN\0"
        f.insert(f.end(), bin->begin(), bin->end());
    }
    return f;
}

// 单 clip kanim 源（.gltf）：times [0,0.5,1.0] SCALAR f32 + values VEC3 f32 ×3
std::string MakeKanimGltf(const char* pathExpr) {
    std::vector<u8> buf;
    PushF32(buf, 0.0f);
    PushF32(buf, 0.5f);
    PushF32(buf, 1.0f);
    for (int k = 1; k <= 9; ++k) {
        PushF32(buf, float(k));
    }
    std::string j = "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"";
    j += DataUri(buf);
    j += "\",\"byteLength\":" + std::to_string(buf.size()) + "}],";
    j += "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":12},";
    j += "{\"buffer\":0,\"byteOffset\":12,\"byteLength\":36}],";
    j += "\"accessors\":[{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":3,\"type\":\"SCALAR\"},";
    j += "{\"bufferView\":1,\"byteOffset\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],";
    j += "\"animations\":[{\"name\":\"walk\",\"samplers\":[{\"input\":0,\"output\":1}],";
    j += "\"channels\":[{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"";
    j += pathExpr;
    j += "\"}}]}]}";
    return j;
}

// ---- 源文件写盘 helper（引擎 [IO] 原语；失败即断言）--------------------------
void WriteSourceFile(const fs::path& p, const std::string& bytes) {
    const core::ErrorCode ec = core::FileSystem::WriteFileBlocking(
        p.string(), std::span<const u8>(reinterpret_cast<const u8*>(bytes.data()), bytes.size()));
    REQUIRE(ec == core::kErrorOk);
}

// 整进程文件字节读回（盘上真值对账；std 流面测试侧自持）
std::vector<u8> ReadWholeFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::vector<u8>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// ---- 失败链断言 helper（具名错误码 + 结构化诊断承载(D3 翻转) + 零半成品）--------
void RequireErr(const TempDir& dir, const std::string& srcName, const std::string& srcBytes,
                ImportTargetType type, core::ErrorCode expected) {
    const fs::path src = dir.path() / srcName;
    WriteSourceFile(src, srcBytes);
    const std::string outPath = (dir.path() / (srcName + ".out")).string();
    ImportDesc d;
    d.targetType = type;
    d.outputPath = outPath;
    const core::Result<ImportOutput> r = ImportSource(src.string(), d);
    REQUIRE(r.IsErr());
    if (expected != core::kErrorOk) {
        REQUIRE(r.error == expected);
    }
    // D3 翻转：失败路径结构化诊断体随 Result 上抛（IM-5 assetc UI 可编程消费面）
    REQUIRE(r.value.diagnosticCount >= 1u);
    REQUIRE(r.value.Diagnostics().size() == std::size_t(r.value.diagnosticCount));
    // IM-D5 裁定 a：单次导入恒不截断（truncated 恒 0 锚，不随返修翻转）
    REQUIRE(!r.value.diagnosticsTruncated);
    // 零半成品断言（详设 §5 写盘前全量校验）。
    REQUIRE(!fs::exists(outPath));
}

// 大网格源构造（GLB；顶点分量 = float(i*3+j)，索引 = uint32 恒等映射 i）
std::vector<u8> MakeBigMeshGlb(u32 vertexCount) {
    std::vector<u8> bin;
    bin.reserve(std::size_t(vertexCount) * 16);
    for (u32 i = 0; i < vertexCount; ++i) {
        for (u32 j = 0; j < 3; ++j) {
            PushF32(bin, float(i * 3 + j));
        }
    }
    for (u32 i = 0; i < vertexCount; ++i) {
        PushU32(bin, i);
    }
    const std::string json = MakeKmeshGlbJson(vertexCount, u64(vertexCount) * 12, vertexCount, 5125u,
                                              u64(vertexCount) * 4);
    return MakeGlb(json, &bin);
}

} // namespace

// =============================================================================
// t01 [Any] OfflineBudgetShareSuggest：登记值域 + 未知类型 0 兜底（详设 §2 离线建议）
// =============================================================================
TEST_CASE("asset_im.t01 OfflineBudgetShareSuggest 值域与未知类型兜底", "[importers]") {
    REQUIRE(EnsureHeapReady());
    REQUIRE(NearF32(OfflineBudgetShareSuggest(ImportTargetType::Ktex), 0.50f));
    REQUIRE(NearF32(OfflineBudgetShareSuggest(ImportTargetType::Kmesh), 0.30f));
    REQUIRE(NearF32(OfflineBudgetShareSuggest(ImportTargetType::Kmat), 0.10f));
    REQUIRE(NearF32(OfflineBudgetShareSuggest(ImportTargetType::Kanim), 0.10f));
    const auto bogus = static_cast<ImportTargetType>(200);
    REQUIRE(NearF32(OfflineBudgetShareSuggest(bogus), 0.0f));
}

// =============================================================================
// t02 集成④ AS-7：EmitFirstVersionSchema 四登记 schemaId 模板块 + 未知拒绝
// =============================================================================
TEST_CASE("asset_im.t02 EmitFirstVersionSchema 登记表与未知 schemaId 拒绝", "[importers]") {
    REQUIRE(EnsureHeapReady());
    struct Case {
        u32 schemaId;
        u32 magic;
        u32 version;
    };
    const Case cases[] = {
        {kKtexSchemaId, kKtexMagic, kKtexVersionCurrent},
        {kKmeshSchemaId, kKmeshMagic, kKmeshVersionCurrent},
        {kKmatSchemaId, kKmatMagic, kKmatVersionCurrent},
        {kKanimSchemaId, kKanimMagic, kKanimVersionCurrent},
    };
    for (const Case& c : cases) {
        core::Result<FirstVersionArtifact> r = EmitFirstVersionSchema(c.schemaId);
        REQUIRE(r.IsOk());
        REQUIRE(r.value.schemaId == c.schemaId);
        REQUIRE(r.value.version == c.version);
        REQUIRE(r.value.headerTemplate.size == sizeof(VersionedAssetHeader));
        REQUIRE(r.value.headerTemplate.tag == core::MemTag::Asset);
        REQUIRE(r.value.headerTemplate.data != nullptr);
        const u8* d = r.value.headerTemplate.data;
        REQUIRE(RdU32(d, 0) == c.magic);
        REQUIRE(RdU32(d, 4) == c.schemaId);
        REQUIRE(RdU32(d, 8) == c.version);
        REQUIRE(RdU32(d, 12) == 0u); // flags v1 = 0 保留（AS-9）
        r.value.headerTemplate.Free();
    }
    core::Result<FirstVersionArtifact> bad = EmitFirstVersionSchema(0x0002'9999u);
    REQUIRE(bad.IsErr());
    REQUIRE(bad.error == kErrorAssetInvalidParam);
}

// =============================================================================
// t03 正常②/集成①：GenerateAndSolidify 幂等 + ReadGuidMeta 回读 + 内容敏感 + 空 content
// =============================================================================
TEST_CASE("asset_im.t03 GenerateAndSolidify 幂等固化与内容哈希闭环", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    auto ToByteSpan = [](const std::string& s) {
        return std::span<const core::u8>(reinterpret_cast<const u8*>(s.data()), s.size());
    };

    const std::string contentA = "hello importers guid chain";
    const std::string pathA = (dir.path() / "a.guid").string();

    core::Result<Guid> g1 = GenerateAndSolidify(pathA, ToByteSpan(contentA));
    REQUIRE(g1.IsOk());
    REQUIRE(!IsNull(g1.value));

    // AS-9 固化桥：.guid 元文件回读一致（AS-1 文本规范）
    core::Result<Guid> back = ReadGuidMeta(pathA);
    REQUIRE(back.IsOk());
    REQUIRE(GuidEquals(back.value, g1.value));

    // AS-1 内容哈希闭环：GenerateAndSolidify == GenerateGuidFromContent
    const Guid direct = GenerateGuidFromContent(
        {reinterpret_cast<const std::byte*>(contentA.data()), contentA.size()});
    REQUIRE(GuidEquals(direct, g1.value));

    // 幂等红线：同 content 恒同 Guid（重复固化覆写后仍一致）
    core::Result<Guid> g2 = GenerateAndSolidify(pathA, ToByteSpan(contentA));
    REQUIRE(g2.IsOk());
    REQUIRE(GuidEquals(g2.value, g1.value));

    // 内容敏感：不同 content → 不同 Guid（碰撞告警比对基元，口径-1 供给面）
    const std::string contentB = "different content bytes";
    core::Result<Guid> g3 = GenerateAndSolidify(pathA, ToByteSpan(contentB));
    REQUIRE(g3.IsOk());
    REQUIRE(!GuidEquals(g3.value, g1.value));

    // 空 content 合法（产确定值）
    const std::string pathE = (dir.path() / "e.guid").string();
    core::Result<Guid> e1 = GenerateAndSolidify(pathE, std::span<const core::u8>());
    REQUIRE(e1.IsOk());
    core::Result<Guid> e2 = GenerateAndSolidify(pathE, std::span<const core::u8>());
    REQUIRE(e2.IsOk());
    REQUIRE(GuidEquals(e2.value, e1.value));
}

// =============================================================================
// t04 正常①：ImportSource 分流（Ktex→ImportTexture / 三 glTF 目标→ImportGltf /
//      非法 targetType → InvalidParam 具名拒绝）
// =============================================================================
TEST_CASE("asset_im.t04 ImportSource 目标类型分流与非法拒绝", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    // Ktex 分流 → ImportTexture（BMP 源解码成功面；D2 翻转：16B AS-9 契约头 + 32B
    // 解码核产物头 + 像素区）
    const std::vector<u8> bmp = MakeBmp(2, 2);
    WriteSourceFile(dir.path() / "tex.bmp", BytesAsString(bmp));
    ImportDesc texDesc; // targetType 默认 Ktex
    const core::Result<ImportOutput> rt = ImportSource((dir.path() / "tex.bmp").string(), texDesc);
    REQUIRE(rt.IsOk());
    REQUIRE(rt.value.runtimeFormat.size ==
            sizeof(VersionedAssetHeader) + 32 + u64(2) * 2 * 4);

    std::vector<u8> pos;
    PushF32(pos, 0.0f);
    PushF32(pos, 0.0f);
    PushF32(pos, 0.0f);
    WriteSourceFile(dir.path() / "m.gltf", MakeKmeshGltf(1, pos, 0, 5125u, {}));

    // Kmesh 分流 → ImportGltf
    ImportDesc meshDesc;
    meshDesc.targetType = ImportTargetType::Kmesh;
    const core::Result<ImportOutput> rm = ImportSource((dir.path() / "m.gltf").string(), meshDesc);
    REQUIRE(rm.IsOk());
    REQUIRE(RdU32(rm.value.runtimeFormat.data, 0) == kKmeshMagic);

    // Kmat 分流 → 空参数块成功（源无 materials = 0 材质合法）
    ImportDesc matDesc;
    matDesc.targetType = ImportTargetType::Kmat;
    const core::Result<ImportOutput> rmat = ImportSource((dir.path() / "m.gltf").string(), matDesc);
    REQUIRE(rmat.IsOk());
    REQUIRE(RdU32(rmat.value.runtimeFormat.data, 0) == kKmatMagic);

    // Kanim 分流 → 空 clip 表成功
    ImportDesc animDesc;
    animDesc.targetType = ImportTargetType::Kanim;
    const core::Result<ImportOutput> ra = ImportSource((dir.path() / "m.gltf").string(), animDesc);
    REQUIRE(ra.IsOk());
    REQUIRE(RdU32(ra.value.runtimeFormat.data, 0) == kKanimMagic);

    // 非法 targetType → InvalidParam 具名拒绝
    ImportDesc bad;
    bad.targetType = static_cast<ImportTargetType>(200);
    const core::Result<ImportOutput> rb = ImportSource((dir.path() / "m.gltf").string(), bad);
    REQUIRE(rb.IsErr());
    REQUIRE(rb.error == kErrorAssetInvalidParam);
}

// =============================================================================
// t05 边界①：空 glTF 场景（Kmat 空参数块 / Kanim 空 clip 表 成功；Kmesh 无 meshes 拒绝）
// =============================================================================
TEST_CASE("asset_im.t05 空 glTF 场景三目标极小样本", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    const std::string src = (dir.path() / "empty.gltf").string();
    WriteSourceFile(dir.path() / "empty.gltf", "{}");

    // Kmat：0 材质合法 → 仅 KmatLayout 头 32B，paramBlockLength = 0
    ImportDesc matDesc;
    matDesc.targetType = ImportTargetType::Kmat;
    const core::Result<ImportOutput> rmat = ImportSource(src, matDesc);
    REQUIRE(rmat.IsOk());
    REQUIRE(rmat.value.runtimeFormat.size == sizeof(KmatLayout));
    REQUIRE(rmat.value.diagnosticCount == 0u);
    {
        OutView v{rmat.value.runtimeFormat.data, rmat.value.runtimeFormat.size};
        REQUIRE(v.U32(0) == kKmatMagic);
        REQUIRE(v.U32(4) == kKmatSchemaId);
        REQUIRE(v.U32(8) == kKmatVersionCurrent);
        REQUIRE(v.U32(12) == 0u);
        REQUIRE(v.U64(16) == sizeof(KmatLayout));
        REQUIRE(v.U64(24) == 0u);
    }

    // Kanim：0 动画合法 → 仅 KanimLayout 头 40B（D6 翻转：clipTableLength = 五段和
    // = 0，无布局头）
    ImportDesc animDesc;
    animDesc.targetType = ImportTargetType::Kanim;
    const core::Result<ImportOutput> ranim = ImportSource(src, animDesc);
    REQUIRE(ranim.IsOk());
    REQUIRE(ranim.value.runtimeFormat.size == sizeof(KanimLayout));
    {
        OutView v{ranim.value.runtimeFormat.data, ranim.value.runtimeFormat.size};
        REQUIRE(v.U32(0) == kKanimMagic);
        REQUIRE(v.U32(4) == kKanimSchemaId);
        REQUIRE(v.U32(32) == 0u);
        REQUIRE(v.U64(16) == sizeof(KanimLayout));
        REQUIRE(v.U64(24) == 0u);
    }

    // Kmesh：无 meshes → CorruptData 具名拒绝
    ImportDesc meshDesc;
    meshDesc.targetType = ImportTargetType::Kmesh;
    const core::Result<ImportOutput> rmesh = ImportSource(src, meshDesc);
    REQUIRE(rmesh.IsErr());
    REQUIRE(rmesh.error == kErrorAssetCorruptData);
}

// =============================================================================
// t06 边界②：单顶点网格极小样本（非索引 → 顺序索引展开 [0]）
// =============================================================================
TEST_CASE("asset_im.t06 单顶点非索引网格顺序展开", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    std::vector<u8> pos;
    PushF32(pos, 1.5f);
    PushF32(pos, -2.0f);
    PushF32(pos, 3.25f);
    WriteSourceFile(dir.path() / "one.gltf", MakeKmeshGltf(1, pos, 0, 5125u, {}));

    ImportDesc d;
    d.targetType = ImportTargetType::Kmesh;
    const core::Result<ImportOutput> r = ImportSource((dir.path() / "one.gltf").string(), d);
    REQUIRE(r.IsOk());
    const core::OwnedBuffer& b = r.value.runtimeFormat;
    REQUIRE(b.size == sizeof(KmeshLayout) + 12 + 4);
    OutView v{b.data, b.size};
    REQUIRE(v.U32(0) == kKmeshMagic);
    REQUIRE(v.U32(4) == kKmeshSchemaId);
    REQUIRE(v.U32(8) == kKmeshVersionCurrent);
    REQUIRE(v.U64(16) == sizeof(KmeshLayout));
    REQUIRE(v.U64(24) == 12u);
    REQUIRE(v.U32(32) == 1u);
    REQUIRE(v.U32(36) == 12u);
    REQUIRE(v.U64(40) == sizeof(KmeshLayout) + 12);
    REQUIRE(v.U64(48) == 4u);
    REQUIRE(v.U32(56) == 1u);
    REQUIRE(v.U32(60) == 4u);
    REQUIRE(v.U64(64) == 0u);
    REQUIRE(std::memcmp(b.data + sizeof(KmeshLayout), pos.data(), 12) == 0);
    REQUIRE(v.U32(sizeof(KmeshLayout) + 12) == 0u);
}

// =============================================================================
// t07 边界②/正常①：双 primitive 混合索引（uint16+uint32）展开与 vertexBase 重基
// =============================================================================
TEST_CASE("asset_im.t07 双primitive混合索引展开重基", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    std::vector<u8> posA, posB, idxA, idxB;
    const float pa[3][3] = {{0.5f, -1.25f, 2.0f}, {1.0f, 2.0f, 3.0f}, {4.0f, 5.0f, 6.0f}};
    for (const auto& p : pa) {
        PushF32(posA, p[0]);
        PushF32(posA, p[1]);
        PushF32(posA, p[2]);
    }
    for (int k = 7; k <= 12; ++k) {
        PushF32(posB, float(k));
    }
    PushU16(idxA, 0);
    PushU16(idxA, 1);
    PushU16(idxA, 2);
    PushU32(idxB, 0);
    PushU32(idxB, 2);

    std::vector<u8> all = posA;
    all.insert(all.end(), posB.begin(), posB.end());
    all.insert(all.end(), idxA.begin(), idxA.end());
    all.insert(all.end(), idxB.begin(), idxB.end());

    std::string j = "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"";
    j += DataUri(all);
    j += "\",\"byteLength\":" + std::to_string(all.size()) + "}],";
    j += "\"bufferViews\":[";
    j += "{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},";
    j += "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":24},";
    j += "{\"buffer\":0,\"byteOffset\":60,\"byteLength\":6},";
    j += "{\"buffer\":0,\"byteOffset\":66,\"byteLength\":8}],";
    j += "\"accessors\":[";
    j += "{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},";
    j += "{\"bufferView\":1,\"byteOffset\":0,\"componentType\":5126,\"count\":2,\"type\":\"VEC3\"},";
    j += "{\"bufferView\":2,\"byteOffset\":0,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"},";
    j += "{\"bufferView\":3,\"byteOffset\":0,\"componentType\":5125,\"count\":2,\"type\":\"SCALAR\"}],";
    j += "\"meshes\":[{\"primitives\":[";
    j += "{\"attributes\":{\"POSITION\":0},\"indices\":2},";
    j += "{\"attributes\":{\"POSITION\":1},\"indices\":3}]}]}";
    WriteSourceFile(dir.path() / "two.gltf", j);

    ImportDesc d;
    d.targetType = ImportTargetType::Kmesh;
    const core::Result<ImportOutput> r = ImportSource((dir.path() / "two.gltf").string(), d);
    REQUIRE(r.IsOk());
    const core::OwnedBuffer& b = r.value.runtimeFormat;
    REQUIRE(b.size == sizeof(KmeshLayout) + 60 + 20);
    OutView v{b.data, b.size};
    REQUIRE(v.U32(32) == 5u); // vertexTotal = 3 + 2
    REQUIRE(v.U32(56) == 5u); // indexTotal = 3 + 2
    REQUIRE(std::memcmp(b.data + sizeof(KmeshLayout), posA.data(), 36) == 0);
    REQUIRE(std::memcmp(b.data + sizeof(KmeshLayout) + 36, posB.data(), 24) == 0);
    const u8* idxOut = b.data + sizeof(KmeshLayout) + 60;
    REQUIRE(RdU32(idxOut, 0) == 0u);
    REQUIRE(RdU32(idxOut, 4) == 1u);
    REQUIRE(RdU32(idxOut, 8) == 2u);
    REQUIRE(RdU32(idxOut, 12) == 3u); // primB 重基 vertexBase=3
    REQUIRE(RdU32(idxOut, 16) == 5u);
}

// =============================================================================
// t08 正常①：.kmat 全链——KmatLayout 契约头 + paramBlock 48B 条目逐字段（口径-3）
// =============================================================================
TEST_CASE("asset_im.t08 kmat契约头与参数块逐字段", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    const std::string j =
        "{\"asset\":{\"version\":\"2.0\"},\"materials\":["
        "{\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.25,0.5,0.75,0.125],"
        "\"metallicFactor\":0.5,\"roughnessFactor\":0.75},\"emissiveFactor\":[0.1,0.2,0.3]},"
        "{}]}";
    WriteSourceFile(dir.path() / "mat.gltf", j);

    ImportDesc d;
    d.targetType = ImportTargetType::Kmat;
    const core::Result<ImportOutput> r = ImportSource((dir.path() / "mat.gltf").string(), d);
    REQUIRE(r.IsOk());
    const core::OwnedBuffer& b = r.value.runtimeFormat;
    REQUIRE(b.size == sizeof(KmatLayout) + 2 * 48);
    OutView v{b.data, b.size};
    REQUIRE(v.U32(0) == kKmatMagic);
    REQUIRE(v.U32(4) == kKmatSchemaId);
    REQUIRE(v.U32(8) == kKmatVersionCurrent);
    REQUIRE(v.U32(12) == 0u);
    REQUIRE(v.U64(16) == sizeof(KmatLayout));
    REQUIRE(v.U64(24) == 2 * 48);

    const u64 e0 = sizeof(KmatLayout);
    REQUIRE(NearF32(v.F32(e0 + 0), 0.25f));
    REQUIRE(NearF32(v.F32(e0 + 4), 0.5f));
    REQUIRE(NearF32(v.F32(e0 + 8), 0.75f));
    REQUIRE(NearF32(v.F32(e0 + 12), 0.125f));
    REQUIRE(NearF32(v.F32(e0 + 16), 0.5f));
    REQUIRE(NearF32(v.F32(e0 + 20), 0.75f));
    REQUIRE(NearF32(v.F32(e0 + 24), 0.1f));
    REQUIRE(NearF32(v.F32(e0 + 28), 0.2f));
    REQUIRE(NearF32(v.F32(e0 + 32), 0.3f));
    REQUIRE(v.U32(e0 + 36) == 0u); // flags：纹理引用位 v1 未承载（实现头注登记）
    REQUIRE(v.U64(e0 + 40) == 0u); // reserved

    // 条目 1：glTF 2.0 规范默认值
    const u64 e1 = e0 + 48;
    REQUIRE(NearF32(v.F32(e1 + 0), 1.0f));
    REQUIRE(NearF32(v.F32(e1 + 4), 1.0f));
    REQUIRE(NearF32(v.F32(e1 + 8), 1.0f));
    REQUIRE(NearF32(v.F32(e1 + 12), 1.0f));
    REQUIRE(NearF32(v.F32(e1 + 16), 1.0f));
    REQUIRE(NearF32(v.F32(e1 + 20), 1.0f));
    REQUIRE(NearF32(v.F32(e1 + 24), 0.0f));
    REQUIRE(NearF32(v.F32(e1 + 28), 0.0f));
    REQUIRE(NearF32(v.F32(e1 + 32), 0.0f));
}

// =============================================================================
// t09 正常①：.kanim 全链——KanimLayout + clip 表段内布局全链（口径-3 惯例锚定；
// D6 返修翻转：tableBytes = 五段和无布局头，记录 rel 0 起排，声明 offset = 实际落点）
// =============================================================================
TEST_CASE("asset_im.t09 kanim契约头与clip表全链", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    WriteSourceFile(dir.path() / "anim.gltf", MakeKanimGltf("translation"));

    ImportDesc d;
    d.targetType = ImportTargetType::Kanim;
    const core::Result<ImportOutput> r = ImportSource((dir.path() / "anim.gltf").string(), d);
    REQUIRE(r.IsOk());
    const core::OwnedBuffer& b = r.value.runtimeFormat;
    // D6 新锚：tableBytes = 40(clip) + 32(samp) + 16(chan) + 4(names) + 48(data) = 140
    // （不含布局头）；total = 40 + 140 = 180
    REQUIRE(b.size == sizeof(KanimLayout) + 140);
    OutView v{b.data, b.size};
    REQUIRE(v.U32(0) == kKanimMagic);
    REQUIRE(v.U32(4) == kKanimSchemaId);
    REQUIRE(v.U32(8) == kKanimVersionCurrent);
    REQUIRE(v.U64(16) == sizeof(KanimLayout)); // clipTableOffset
    REQUIRE(v.U64(24) == 140u);                // clipTableLength（五段和）
    REQUIRE(v.U32(32) == 1u);                  // clipCount（契约头字段）

    const u64 t = sizeof(KanimLayout);
    // ClipRec@rel 0（声明 offset 与实际落点一致）
    REQUIRE(v.U32(t + 0) == 4u);           // nameLen = "walk"
    REQUIRE(v.U32(t + 4) == 1u);           // samplerCount
    REQUIRE(v.U32(t + 8) == 1u);           // channelCount
    REQUIRE(NearF32(v.F32(t + 12), 1.0f)); // duration = 末采样时刻
    REQUIRE(v.U64(t + 16) == 88u);         // nameOffset = clip+samp+chan = 88
    REQUIRE(v.U64(t + 24) == 40u);         // samplerOffset = clipBytes
    REQUIRE(v.U64(t + 32) == 72u);         // channelOffset = clip+samp
    // SamplerRec@rel 40
    REQUIRE(v.U32(t + 40) == 3u);          // timeCount
    REQUIRE(v.U32(t + 44) == 3u);          // valueComps
    REQUIRE(v.U32(t + 48) == 36u);         // valueBytes
    REQUIRE(v.U32(t + 52) == 0u);
    REQUIRE(v.U64(t + 56) == 92u);         // timesOffset = names(4)+clip+samp+chan
    REQUIRE(v.U64(t + 64) == 104u);        // valuesOffset = timesOffset + 12
    // ChannelRec@rel 72
    REQUIRE(v.U32(t + 72) == 0u);          // sampler
    REQUIRE(v.U32(t + 76) == 0u);          // node
    REQUIRE(v.U32(t + 80) == 0u);          // path = translation
    // 名字区@rel 88 + 数据区@rel 92/104（按声明 offset 落位，D6 自洽）
    REQUIRE(std::memcmp(b.data + t + 88, "walk", 4) == 0);
    REQUIRE(NearF32(v.F32(t + 92), 0.0f));
    REQUIRE(NearF32(v.F32(t + 96), 0.5f));
    REQUIRE(NearF32(v.F32(t + 100), 1.0f));
    for (int k = 1; k <= 9; ++k) {
        REQUIRE(NearF32(v.F32(t + 104 + u64(k - 1) * 4), float(k)));
    }
}

// =============================================================================
// t10 正常①/集成②：.kmesh 全链 KmeshLayout 契约头逐字段 + 数据面回读一致
// =============================================================================
TEST_CASE("asset_im.t10 kmesh契约头逐字段与数据面回读", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    std::vector<u8> pos;
    const float pv[3][3] = {{0.5f, -1.25f, 2.0f}, {1.0f, 2.0f, 3.0f}, {4.0f, 5.0f, 6.0f}};
    for (const auto& p : pv) {
        PushF32(pos, p[0]);
        PushF32(pos, p[1]);
        PushF32(pos, p[2]);
    }
    std::vector<u8> idx;
    PushU32(idx, 1);
    PushU32(idx, 0);
    PushU32(idx, 2);
    WriteSourceFile(dir.path() / "mesh.gltf", MakeKmeshGltf(3, pos, 3, 5125u, idx));

    ImportDesc d;
    d.targetType = ImportTargetType::Kmesh;
    const core::Result<ImportOutput> r = ImportSource((dir.path() / "mesh.gltf").string(), d);
    REQUIRE(r.IsOk());
    REQUIRE(r.value.diagnosticCount == 0u);
    const core::OwnedBuffer& b = r.value.runtimeFormat;
    REQUIRE(b.size == sizeof(KmeshLayout) + 36 + 12);
    OutView v{b.data, b.size};
    REQUIRE(v.U32(0) == kKmeshMagic);
    REQUIRE(v.U32(4) == kKmeshSchemaId);
    REQUIRE(v.U32(8) == kKmeshVersionCurrent);
    REQUIRE(v.U32(12) == 0u);
    REQUIRE(v.U64(16) == sizeof(KmeshLayout));
    REQUIRE(v.U64(24) == 36u);
    REQUIRE(v.U32(32) == 3u);
    REQUIRE(v.U32(36) == 12u);
    REQUIRE(v.U64(40) == sizeof(KmeshLayout) + 36);
    REQUIRE(v.U64(48) == 12u);
    REQUIRE(v.U32(56) == 3u);
    REQUIRE(v.U32(60) == 4u);
    REQUIRE(v.U64(64) == 0u);
    REQUIRE(std::memcmp(b.data + sizeof(KmeshLayout), pos.data(), 36) == 0);
    const u8* idxOut = b.data + sizeof(KmeshLayout) + 36;
    REQUIRE(RdU32(idxOut, 0) == 1u);
    REQUIRE(RdU32(idxOut, 4) == 0u);
    REQUIRE(RdU32(idxOut, 8) == 2u);
}

// =============================================================================
// t11 异常①：GLB 容器四败面 + 合法 GLB 成功
// =============================================================================
TEST_CASE("asset_im.t11 GLB容器合法与四类损坏具名拒绝", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    std::vector<u8> pos, idx;
    for (int k = 0; k < 3; ++k) {
        PushF32(pos, float(k));
        PushF32(pos, 0.0f);
        PushF32(pos, 0.0f);
    }
    PushU32(idx, 0);
    PushU32(idx, 1);
    PushU32(idx, 2);
    const std::string json = MakeKmeshGlbJson(3, pos.size(), 3, 5125u, idx.size());
    std::vector<u8> bin = pos;
    bin.insert(bin.end(), idx.begin(), idx.end());

    // 合法 GLB → 成功 + 契约头
    const std::vector<u8> okGlb = MakeGlb(json, &bin);
    WriteSourceFile(dir.path() / "ok.glb", BytesAsString(okGlb));
    ImportDesc d;
    d.targetType = ImportTargetType::Kmesh;
    const core::Result<ImportOutput> r = ImportSource((dir.path() / "ok.glb").string(), d);
    REQUIRE(r.IsOk());
    REQUIRE(RdU32(r.value.runtimeFormat.data, 0) == kKmeshMagic);

    // 损坏变体：各自独立文件（RequireErr 落零半成品断言）
    std::vector<u8> v1 = MakeGlb(json, &bin);
    PatchU32(v1, 4, 1u); // 版本非 2
    WriteSourceFile(dir.path() / "v1.glb", BytesAsString(v1));
    std::vector<u8> tot = MakeGlb(json, &bin);
    PatchU32(tot, 8, u32(okGlb.size() + 100)); // 总长越界
    WriteSourceFile(dir.path() / "tot.glb", BytesAsString(tot));
    std::vector<u8> chk = MakeGlb(json, &bin);
    PatchU32(chk, 12, u32(8 + json.size() + 100)); // JSON 块长越界
    WriteSourceFile(dir.path() / "chk.glb", BytesAsString(chk));
    const std::vector<u8> nojson = MakeGlb("{}", &bin); // 缺 JSON 块
    WriteSourceFile(dir.path() / "nojson.glb", BytesAsString(nojson));

    for (const char* name : {"v1.glb", "tot.glb", "chk.glb", "nojson.glb"}) {
        const fs::path p = dir.path() / name;
        ImportDesc dd;
        dd.targetType = ImportTargetType::Kmesh;
        const core::Result<ImportOutput> rb = ImportSource(p.string(), dd);
        REQUIRE(rb.IsErr());
        REQUIRE(rb.error == kErrorAssetCorruptData);
    }
}

// =============================================================================
// t12 异常①：非法源/截断 13 类具名拒绝 + outputPath 超长 + 零半成品 + PIN(IM-D3)
// =============================================================================
TEST_CASE("asset_im.t12 非法源具名诊断与零半成品", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    std::vector<u8> pos;
    for (int k = 0; k < 3; ++k) {
        PushF32(pos, float(k));
        PushF32(pos, 0.0f);
        PushF32(pos, 0.0f);
    }
    const std::string uri36 = DataUri(pos);

    // ① 截断 JSON ② 0 字节源 ③ 解析深度超限（>64）→ CorruptData
    RequireErr(dir, "trunc.gltf", "{\"asset\":", ImportTargetType::Kmesh, kErrorAssetCorruptData);
    RequireErr(dir, "zero.gltf", "", ImportTargetType::Kmesh, kErrorAssetCorruptData);
    RequireErr(dir, "deep.gltf", std::string(70, '['), ImportTargetType::Kmesh, kErrorAssetCorruptData);
    // ④ 外部 buffer URI ⑤ data URI 无 base64 段 → InvalidParam
    RequireErr(dir, "ext.gltf",
               "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"mesh.bin\",\"byteLength\":4}],"
               "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}]}",
               ImportTargetType::Kmesh, kErrorAssetInvalidParam);
    RequireErr(dir, "nouri.gltf",
               "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"data:text/plain,abc\",\"byteLength\":3}],"
               "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}]}",
               ImportTargetType::Kmesh, kErrorAssetInvalidParam);
    // ⑥ base64 非法字符 → CorruptData
    RequireErr(dir, "b64.gltf",
               "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"data:application/octet-stream;base64,@@@@\",\"byteLength\":1}],"
               "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}]}",
               ImportTargetType::Kmesh, kErrorAssetCorruptData);
    // ⑦ \\u 转义 v1 裁剪 → JSON 解析失败具名诊断
    RequireErr(dir, "esc.gltf",
               "{\"asset\":{\"version\":\"2.0\"},\"animations\":[{\"name\":\"a\\u0041b\",\"samplers\":[],\"channels\":[]}]}",
               ImportTargetType::Kanim, kErrorAssetCorruptData);
    // ⑧ POSITION 非 VEC3 float32（VEC2）⑨ count 0 ⑩ indices float32 ⑪ 数据越界 → CorruptData
    RequireErr(dir, "vec2.gltf",
               "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"" + uri36 + "\",\"byteLength\":36}],"
               "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36}],"
               "\"accessors\":[{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC2\"}],"
               "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}]}",
               ImportTargetType::Kmesh, kErrorAssetCorruptData);
    RequireErr(dir, "cnt0.gltf",
               "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"" + uri36 + "\",\"byteLength\":36}],"
               "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36}],"
               "\"accessors\":[{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":0,\"type\":\"VEC3\"}],"
               "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}]}",
               ImportTargetType::Kmesh, kErrorAssetCorruptData);
    RequireErr(dir, "idxf.gltf",
               "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"" + uri36 + "\",\"byteLength\":36}],"
               "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},"
               "{\"buffer\":0,\"byteOffset\":0,\"byteLength\":12}],"
               "\"accessors\":[{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
               "{\"bufferView\":1,\"byteOffset\":0,\"componentType\":5126,\"count\":3,\"type\":\"SCALAR\"}],"
               "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"indices\":1}]}]}",
               ImportTargetType::Kmesh, kErrorAssetCorruptData);
    RequireErr(dir, "oob.gltf",
               "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"" + uri36 + "\",\"byteLength\":36}],"
               "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36}],"
               "\"accessors\":[{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":300,\"type\":\"VEC3\"}],"
               "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}]}",
               ImportTargetType::Kmesh, kErrorAssetCorruptData);
    // ⑫ accessor type 不支持（MAT4）→ InvalidParam
    RequireErr(dir, "mat4.gltf",
               "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"" + uri36 + "\",\"byteLength\":36}],"
               "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36}],"
               "\"accessors\":[{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":1,\"type\":\"MAT4\"}],"
               "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}]}",
               ImportTargetType::Kmesh, kErrorAssetInvalidParam);
    // ⑬ glTF buffers 超上限（>4）→ InvalidParam
    {
        std::string j = "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[";
        for (int k = 0; k < 5; ++k) {
            if (k > 0) {
                j += ",";
            }
            j += "{\"uri\":\"data:application/octet-stream;base64,AA==\",\"byteLength\":1}";
        }
        j += "]}";
        RequireErr(dir, "buf5.gltf", j, ImportTargetType::Kmesh, kErrorAssetInvalidParam);
    }
    // ⑭ animation target.path 不支持 → InvalidParam
    RequireErr(dir, "bogus.gltf", MakeKanimGltf("bogus"), ImportTargetType::Kanim,
               kErrorAssetInvalidParam);
    // ⑮ 源文件缺失 → Core 段 NotFound 链上抛
    {
        ImportDesc d;
        d.targetType = ImportTargetType::Kmesh;
        const core::Result<ImportOutput> r =
            ImportSource((dir.path() / "missing.gltf").string(), d);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kExpectNotFoundCore);
    }
    // ⑯ outputPath 超长（.guid 元文件路径承载上限 384-5）→ InvalidParam
    {
        WriteSourceFile(dir.path() / "long.gltf", MakeKmeshGltf(1, pos, 0, 5125u, {}));
        const std::string longPath(dir.path().string().size() + 400, 'x');
        ImportDesc d;
        d.targetType = ImportTargetType::Kmesh;
        d.outputPath = longPath;
        const core::Result<ImportOutput> r = ImportSource((dir.path() / "long.gltf").string(), d);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorAssetInvalidParam);
        REQUIRE(r.value.diagnosticCount >= 1u); // D3 翻转：结构化诊断承载
        REQUIRE(!r.value.diagnosticsTruncated); // IM-D5 恒 0 锚
    }
    // ⑰ D7 收紧面：accessor 越出 bufferView 声明长度（数据落缓冲区全长内）→ CorruptData
    RequireErr(dir, "viewlen.gltf",
               "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"" + uri36 + "\",\"byteLength\":36}],"
               "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":12}],"
               "\"accessors\":[{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
               "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}]}",
               ImportTargetType::Kmesh, kErrorAssetCorruptData);
}

// =============================================================================
// t13 正常①/集成②：写盘成功链——格式文件 + .guid 固化 + guidMetaPath + 回读
// =============================================================================
TEST_CASE("asset_im.t13 写盘固化链与guid元文件回读", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    std::vector<u8> pos;
    PushF32(pos, 0.0f);
    PushF32(pos, 1.0f);
    PushF32(pos, 2.0f);
    WriteSourceFile(dir.path() / "ok.gltf", MakeKmeshGltf(1, pos, 0, 5125u, {}));

    const std::string outPath = (dir.path() / "out.kmesh").string();
    ImportDesc d;
    d.targetType = ImportTargetType::Kmesh;
    d.outputPath = outPath;
    const core::Result<ImportOutput> r = ImportSource((dir.path() / "ok.gltf").string(), d);
    REQUIRE(r.IsOk());
    REQUIRE(r.value.diagnosticCount == 0u);
    REQUIRE(!r.value.diagnosticsTruncated);

    // 格式文件逐字节 = runtimeFormat
    const std::vector<u8> onDisk = ReadWholeFile(dir.path() / "out.kmesh");
    REQUIRE(onDisk.size() == std::size_t(r.value.runtimeFormat.size));
    REQUIRE(std::memcmp(onDisk.data(), r.value.runtimeFormat.data, onDisk.size()) == 0);

    // guidMetaPath = outputPath + ".guid"（AS-9 固化落点）
    const std::string expectMeta = outPath + ".guid";
    REQUIRE(std::string_view(r.value.guidMetaPath, r.value.guidMetaPathSize) == expectMeta);

    // .guid 元文件回读 = 产出 Guid（幂等红线）
    const core::Result<Guid> back = ReadGuidMeta(expectMeta);
    REQUIRE(back.IsOk());
    REQUIRE(GuidEquals(back.value, r.value.guid));
    REQUIRE(!IsNull(r.value.guid));
}

// =============================================================================
// t14 异常③口径-2（PIN）：固化失败——.guid 落点为目录 → 具名上抛；主文件留存
// （契约 §5"已写格式文件回滚删除"缺平台删除原语——平台原语增补后翻转）
// =============================================================================
TEST_CASE("asset_im.t14 固化失败具名上抛与主文件留存口径", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    std::vector<u8> pos;
    PushF32(pos, 0.0f);
    PushF32(pos, 0.0f);
    PushF32(pos, 0.0f);
    WriteSourceFile(dir.path() / "solid.gltf", MakeKmeshGltf(1, pos, 0, 5125u, {}));

    const std::string outPath = (dir.path() / "out.kmesh").string();
    std::error_code ec;
    fs::create_directories(dir.path() / "out.kmesh.guid", ec); // 固化落点 = 目录 → 写必败
    REQUIRE(!ec);

    ImportDesc d;
    d.targetType = ImportTargetType::Kmesh;
    d.outputPath = outPath;
    const core::Result<ImportOutput> r = ImportSource((dir.path() / "solid.gltf").string(), d);
    REQUIRE(r.IsErr());
    REQUIRE(r.error != core::kErrorOk);

    // 口径-2 现行承载：主文件留存（无回滚删除原语）。
    REQUIRE(fs::exists(dir.path() / "out.kmesh")); // PIN：平台删除原语增补后翻转
    // D3 翻转：失败路径 guidMetaPath 承载已写主文件定位面（outPath+".guid"）
    REQUIRE(r.value.guidMetaPathSize > 0);
    const std::string expectMeta = outPath + ".guid";
    REQUIRE(std::string_view(r.value.guidMetaPath, r.value.guidMetaPathSize) == expectMeta);
    REQUIRE(r.value.diagnosticCount >= 1u); // 结构化诊断承载
    REQUIRE(!r.value.diagnosticsTruncated); // IM-D5 恒 0 锚
}

// =============================================================================
// t15 异常③：格式文件写盘失败 → 无主文件零残留（无 .guid 产出）
// =============================================================================
TEST_CASE("asset_im.t15 写盘失败零残留", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    std::vector<u8> pos;
    PushF32(pos, 0.0f);
    PushF32(pos, 0.0f);
    PushF32(pos, 0.0f);
    WriteSourceFile(dir.path() / "wfail.gltf", MakeKmeshGltf(1, pos, 0, 5125u, {}));

    const std::string outPath = (dir.path() / "nodir" / "x.kmesh").string();
    ImportDesc d;
    d.targetType = ImportTargetType::Kmesh;
    d.outputPath = outPath;
    const core::Result<ImportOutput> r = ImportSource((dir.path() / "wfail.gltf").string(), d);
    REQUIRE(r.IsErr());
    REQUIRE(!fs::exists(dir.path() / "nodir" / "x.kmesh"));
    REQUIRE(!fs::exists(dir.path() / "nodir" / "x.kmesh.guid"));
}

// =============================================================================
// t16 边界⑤：诊断缓冲结构不变量 + 截断位恒 0 锚定（IM-D5 主会话裁定 a 消解，
// 2026-12-02：截断阈值服务于 assetc 长会话累计面，单次导入 Add ≤2 恒 0 合法不返修）
// =============================================================================
TEST_CASE("asset_im.t16 诊断缓冲不变量与截断位口径", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    REQUIRE(kMaxImportDiagnostics == 16u);

    // 成功路径：零诊断 + 截断位 false
    std::vector<u8> pos;
    PushF32(pos, 0.0f);
    PushF32(pos, 0.0f);
    PushF32(pos, 0.0f);
    WriteSourceFile(dir.path() / "diag.gltf", MakeKmeshGltf(1, pos, 0, 5125u, {}));
    ImportDesc d;
    d.targetType = ImportTargetType::Kmesh;
    const core::Result<ImportOutput> ok = ImportSource((dir.path() / "diag.gltf").string(), d);
    REQUIRE(ok.IsOk());
    REQUIRE(ok.value.diagnosticCount == 0u);
    REQUIRE(!ok.value.diagnosticsTruncated);
    REQUIRE(ok.value.Diagnostics().empty());

    // 失败路径：结构化诊断体随 Result 上抛（D3 翻转）+ 截断位恒 0 锚
    // （IM-D5 裁定 a：单次导入诊断累积至多 2 次——截断阈值服务于 assetc 长会话累计面，
    // 单次导入恒 false 合法，不翻转）
    WriteSourceFile(dir.path() / "diag2.gltf",
                    "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"mesh.bin\",\"byteLength\":4}],"
                    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}]}");
    const core::Result<ImportOutput> bad = ImportSource((dir.path() / "diag2.gltf").string(), d);
    REQUIRE(bad.IsErr());
    REQUIRE(bad.value.diagnosticCount >= 1u);
    REQUIRE(bad.value.Diagnostics().size() == std::size_t(bad.value.diagnosticCount));
    REQUIRE(bad.value.Diagnostics()[0].code == kErrorAssetInvalidParam);
    REQUIRE(!bad.value.diagnosticsTruncated);
}

// =============================================================================
// t17 正常①/集成③：ImportTexture BMP 全链——AS-9 契约头封装回读 + expect 覆写位核对
// （D2 返修翻转：runtimeFormat = 16B VersionedAssetHeader + 解码核 32B 产物头 + 像素区）
// =============================================================================
TEST_CASE("asset_im.t17 ktex解码核布局回读与expect覆写位", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    const int w = 2, h = 3;
    WriteSourceFile(dir.path() / "tex.bmp", BytesAsString(MakeBmp(w, h)));

    // 基线：无覆写位（hasTextureDecide=false → expect 0,0 直通）
    ImportDesc base;
    base.targetType = ImportTargetType::Ktex;
    const core::Result<ImportOutput> r0 = ImportSource((dir.path() / "tex.bmp").string(), base);
    REQUIRE(r0.IsOk());
    REQUIRE(r0.value.diagnosticCount == 0u);
    const core::OwnedBuffer& b = r0.value.runtimeFormat;
    // D2 翻转布局：16B AS-9 VersionedAssetHeader（magic/schemaId/version/flags）+
    // 解码核统一产物 32B 头尾随（width@16/height@20/pixelFormat@24/mipCount@28/
    // mip0 offset@32/size@40）+ 像素区@48
    REQUIRE(b.size == sizeof(VersionedAssetHeader) + 32 + u64(w) * h * 4);
    OutView v{b.data, b.size};
    REQUIRE(v.U32(0) == kKtexMagic);
    REQUIRE(v.U32(4) == kKtexSchemaId);
    REQUIRE(v.U32(8) == kKtexVersionCurrent);
    REQUIRE(v.U32(12) == 0u); // flags
    REQUIRE(v.U32(16) == u32(w));
    REQUIRE(v.U32(20) == u32(h));
    REQUIRE(v.U32(24) == 0u);  // pixelFormat = R8G8B8A8
    REQUIRE(v.U32(28) == 1u);  // 解码分支固定单 mip
    REQUIRE(v.U64(32) == 0u);
    REQUIRE(v.U64(40) == u64(w) * h * 4);
    const std::vector<u8> expect = ExpectedRgba(w, h);
    REQUIRE(std::memcmp(b.data + 48, expect.data(), expect.size()) == 0);

    // 覆写位核对：expect 与解码一致 → 通过（且字节一致）
    ImportDesc match;
    match.targetType = ImportTargetType::Ktex;
    match.hasTextureDecide = true;
    match.textureDecide.width = u32(w);
    match.textureDecide.height = u32(h);
    const core::Result<ImportOutput> r1 = ImportSource((dir.path() / "tex.bmp").string(), match);
    REQUIRE(r1.IsOk());
    REQUIRE(r1.value.runtimeFormat.size == b.size);
    REQUIRE(std::memcmp(r1.value.runtimeFormat.data, b.data, std::size_t(b.size)) == 0);

    // 覆写位核对：expect 尺寸不符 → DecodeFailed 具名上抛
    ImportDesc mismatch;
    mismatch.targetType = ImportTargetType::Ktex;
    mismatch.hasTextureDecide = true;
    mismatch.textureDecide.width = 9;
    mismatch.textureDecide.height = 9;
    const core::Result<ImportOutput> r2 = ImportSource((dir.path() / "tex.bmp").string(), mismatch);
    REQUIRE(r2.IsErr());
    REQUIRE(r2.error == kErrorAssetDecodeFailed);
}

// =============================================================================
// t18 正常③/边界④（IM-D1 返修翻转）：OfflineTextureDecide 失败链 + 成功面元数据全链
// =============================================================================
TEST_CASE("asset_im.t18 OfflineTextureDecide失败链与元数据全链", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    // 缺文件 → Core 段 NotFound 链
    {
        const core::Result<TextureImportMeta> r =
            OfflineTextureDecide((dir.path() / "missing.bmp").string());
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kExpectNotFoundCore);
    }
    // 非图像内容 → 解码失败链具名上抛
    {
        WriteSourceFile(dir.path() / "junk.bin", "this is not an image at all");
        const core::Result<TextureImportMeta> r =
            OfflineTextureDecide((dir.path() / "junk.bin").string());
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kErrorAssetDecodeFailed);
    }
    // （截断 BMP 面不入链：stb 对像素区截断零填充补全语义属解码核内部行为，非本叶
    //   契约面；解码失败链已由 junk.bin 具名锚承载）
    // D1 翻转：合法 BMP → 成功 + 离线决策元数据对齐（mipCount = D4 契约公式
    // floor(log2(max))+1，4×4 → 3 级；format/srgb/compressMode v1 口径）
    {
        WriteSourceFile(dir.path() / "ok.bmp", BytesAsString(MakeBmp(4, 4)));
        const core::Result<TextureImportMeta> r =
            OfflineTextureDecide((dir.path() / "ok.bmp").string());
        REQUIRE(r.IsOk());
        REQUIRE(r.value.width == 4u);
        REQUIRE(r.value.height == 4u);
        REQUIRE(r.value.mipCount == 3u); // D4：floor(log2(4))+1 = 3
        REQUIRE(r.value.format == TexturePixelFormat::R8G8B8A8);
        REQUIRE(!r.value.srgb);
        REQUIRE(r.value.compressMode == 0u);
    }
    // D4 边界锚：2^n 尺寸与 NPOT 尺寸链长公式
    {
        WriteSourceFile(dir.path() / "pow2.bmp", BytesAsString(MakeBmp(8, 8)));
        const core::Result<TextureImportMeta> r =
            OfflineTextureDecide((dir.path() / "pow2.bmp").string());
        REQUIRE(r.IsOk());
        REQUIRE(r.value.mipCount == 4u); // floor(log2(8))+1 = 4
    }
    {
        WriteSourceFile(dir.path() / "npot.bmp", BytesAsString(MakeBmp(3, 3)));
        const core::Result<TextureImportMeta> r =
            OfflineTextureDecide((dir.path() / "npot.bmp").string());
        REQUIRE(r.IsOk());
        REQUIRE(r.value.mipCount == 2u); // floor(log2(3))+1 = 2（D4 修正锚）
    }
}

// =============================================================================
// t19 口径-4：幂等红线外观测——同源双导字节一致 + GUID/hash 稳定（GLB 与 .gltf 两形态）
// =============================================================================
TEST_CASE("asset_im.t19 同源双导幂等外观测两形态", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    ImportDesc d;
    d.targetType = ImportTargetType::Kmesh;

    std::vector<u8> pos;
    for (int k = 0; k < 8; ++k) {
        PushF32(pos, float(k) * 0.25f);
        PushF32(pos, -float(k));
        PushF32(pos, float(k * k));
    }
    std::vector<u8> idx;
    PushU32(idx, 7);
    PushU32(idx, 0);
    PushU32(idx, 3);

    // .gltf 形态：双导字节一致 + GUID/hash 稳定
    WriteSourceFile(dir.path() / "id1.gltf", MakeKmeshGltf(8, pos, 3, 5125u, idx));
    const core::Result<ImportOutput> a = ImportSource((dir.path() / "id1.gltf").string(), d);
    const core::Result<ImportOutput> b = ImportSource((dir.path() / "id1.gltf").string(), d);
    REQUIRE(a.IsOk());
    REQUIRE(b.IsOk());
    REQUIRE(a.value.runtimeFormat.size == b.value.runtimeFormat.size);
    REQUIRE(std::memcmp(a.value.runtimeFormat.data, b.value.runtimeFormat.data,
                        std::size_t(a.value.runtimeFormat.size)) == 0);
    REQUIRE(GuidEquals(a.value.guid, b.value.guid));
    const u64 hashA = AssetContentHash(std::span<const u8>(
        a.value.runtimeFormat.data, std::size_t(a.value.runtimeFormat.size)));
    const u64 hashB = AssetContentHash(std::span<const u8>(
        b.value.runtimeFormat.data, std::size_t(b.value.runtimeFormat.size)));
    REQUIRE(hashA == hashB);

    // GLB 形态：双导字节一致（同一源双形态产出互为参照不要求——容器封装不同）
    std::vector<u8> bin = pos;
    bin.insert(bin.end(), idx.begin(), idx.end());
    WriteSourceFile(dir.path() / "id2.glb",
                    BytesAsString(MakeGlb(MakeKmeshGlbJson(8, pos.size(), 3, 5125u, idx.size()), &bin)));
    const core::Result<ImportOutput> c = ImportSource((dir.path() / "id2.glb").string(), d);
    const core::Result<ImportOutput> e = ImportSource((dir.path() / "id2.glb").string(), d);
    REQUIRE(c.IsOk());
    REQUIRE(e.IsOk());
    REQUIRE(c.value.runtimeFormat.size == e.value.runtimeFormat.size);
    REQUIRE(std::memcmp(c.value.runtimeFormat.data, e.value.runtimeFormat.data,
                        std::size_t(c.value.runtimeFormat.size)) == 0);
    REQUIRE(GuidEquals(c.value.guid, e.value.guid));
}

// =============================================================================
// t20 并发①：多资产并行导入（工具侧编排）无共享可变态——6 worker × 4 源 × 3 轮
// （断言仅主线程收集；worker 内只置原子标志——Catch2 断言非线程安全）
// =============================================================================
TEST_CASE("asset_im.t20 多资产并行导入逐一致", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    ImportDesc d;
    d.targetType = ImportTargetType::Kmat;

    // 4 个互异源 + 串行基线
    constexpr u32 kSources = 4;
    std::vector<std::vector<u8>> baseline(kSources);
    std::vector<Guid> baseGuid(kSources);
    for (u32 i = 0; i < kSources; ++i) {
        const std::string j =
            "{\"materials\":[{\"pbrMetallicRoughness\":{\"metallicFactor\":" +
            std::to_string(i) + ",\"roughnessFactor\":0.5}}]}";
        WriteSourceFile(dir.path() / ("p" + std::to_string(i) + ".gltf"), j);
        const core::Result<ImportOutput> r =
            ImportSource((dir.path() / ("p" + std::to_string(i) + ".gltf")).string(), d);
        REQUIRE(r.IsOk());
        baseline[i].assign(r.value.runtimeFormat.data,
                           r.value.runtimeFormat.data + r.value.runtimeFormat.size);
        baseGuid[i] = r.value.guid;
    }

    // 6 worker × 4 源 × 3 轮：有界 + 截止检查，无共享可变态（各 worker 独立会话）
    constexpr u32 kWorkers = 6;
    constexpr u32 kRounds = 3;
    std::atomic<u32> failCount{0};
    std::atomic<bool> timedOut{false};
    const Clock::time_point start = Clock::now();
    std::vector<std::thread> workers;
    for (u32 w = 0; w < kWorkers; ++w) {
        workers.emplace_back([w, &dir, &d, &baseline, &baseGuid, &failCount, &timedOut, &start]() {
            core::platform_detail::MarkCurrentThreadAsIO(); // worker 侧 THR-R04 登记
            for (u32 round = 0; round < kRounds; ++round) {
                if (std::chrono::duration<double>(Clock::now() - start).count() >
                    kDeadlineSeconds) {
                    timedOut.store(true);
                    return;
                }
                for (u32 i = 0; i < kSources; ++i) {
                    const core::Result<ImportOutput> r = ImportSource(
                        (dir.path() / ("p" + std::to_string(i) + ".gltf")).string(), d);
                    if (r.IsErr() || r.value.runtimeFormat.size != baseline[i].size() ||
                        std::memcmp(r.value.runtimeFormat.data, baseline[i].data(),
                                    baseline[i].size()) != 0 ||
                        !GuidEquals(r.value.guid, baseGuid[i])) {
                        failCount.fetch_add(1);
                    }
                }
            }
        });
    }
    for (std::thread& t : workers) {
        t.join();
    }
    const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
    REQUIRE_FALSE(timedOut.load());
    REQUIRE(failCount.load() == 0u);
    REQUIRE(elapsed < kDeadlineSeconds);
}

// =============================================================================
// t21 并发②：同源并发双导结果逐一致（8 worker 同源，字节/Guid 逐一致）
// =============================================================================
TEST_CASE("asset_im.t21 同源并发双导逐一致", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    ImportDesc d;
    d.targetType = ImportTargetType::Kmesh;

    std::vector<u8> pos;
    for (int k = 0; k < 16; ++k) {
        PushF32(pos, float(k));
        PushF32(pos, 1.0f);
        PushF32(pos, -1.0f);
    }
    std::vector<u8> idx;
    for (u32 k = 0; k < 16; ++k) {
        PushU32(idx, (k + 1) % 16);
    }
    WriteSourceFile(dir.path() / "same.gltf", MakeKmeshGltf(16, pos, 16, 5125u, idx));
    const fs::path src = dir.path() / "same.gltf";

    constexpr u32 kWorkers = 8;
    std::atomic<u32> failCount{0};
    std::atomic<bool> timedOut{false};
    const Clock::time_point start = Clock::now();
    std::vector<std::vector<u8>> results(kWorkers);
    std::vector<Guid> guids(kWorkers);
    std::vector<std::thread> workers;
    for (u32 w = 0; w < kWorkers; ++w) {
        workers.emplace_back([w, &src, &d, &results, &guids, &failCount, &timedOut, &start]() {
            core::platform_detail::MarkCurrentThreadAsIO();
            if (std::chrono::duration<double>(Clock::now() - start).count() > kDeadlineSeconds) {
                timedOut.store(true);
                return;
            }
            const core::Result<ImportOutput> r = ImportSource(src.string(), d);
            if (r.IsErr()) {
                failCount.fetch_add(1);
                return;
            }
            results[w].assign(r.value.runtimeFormat.data,
                              r.value.runtimeFormat.data + r.value.runtimeFormat.size);
            guids[w] = r.value.guid;
        });
    }
    for (std::thread& t : workers) {
        t.join();
    }
    const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
    REQUIRE_FALSE(timedOut.load());
    REQUIRE(failCount.load() == 0u);
    REQUIRE(elapsed < kDeadlineSeconds);
    for (u32 w = 1; w < kWorkers; ++w) {
        REQUIRE(results[w].size() == results[0].size());
        REQUIRE(std::memcmp(results[w].data(), results[0].data(), results[0].size()) == 0);
        REQUIRE(GuidEquals(guids[w], guids[0]));
    }
}

// =============================================================================
// t22 [stress] 性能①：导入器幂等压测（双导字节一致 + hash/GUID 稳定，进回归基准）
// =============================================================================
TEST_CASE("asset_im.t22 幂等压测双导稳定", "[stress][importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    ImportDesc d;
    d.targetType = ImportTargetType::Kmesh;

    std::vector<u8> pos;
    for (int k = 0; k < 4; ++k) {
        PushF32(pos, float(k));
        PushF32(pos, 2.0f);
        PushF32(pos, 3.0f);
    }
    WriteSourceFile(dir.path() / "stress.gltf", MakeKmeshGltf(4, pos, 0, 5125u, {}));
    const fs::path src = dir.path() / "stress.gltf";

    std::vector<u8> first;
    u64 firstHash = 0;
    Guid firstGuid{};
    const Clock::time_point start = Clock::now();
    u32 failCount = 0;
    bool timedOut = false;
    for (u64 it = 0; it < STRESS_SCALE; ++it) {
        const core::Result<ImportOutput> a = ImportSource(src.string(), d);
        const core::Result<ImportOutput> b = ImportSource(src.string(), d);
        if (a.IsErr() || b.IsErr()) {
            ++failCount;
            continue;
        }
        if (it == 0) {
            first.assign(a.value.runtimeFormat.data,
                         a.value.runtimeFormat.data + a.value.runtimeFormat.size);
            firstHash = AssetContentHash(std::span<const u8>(first.data(), first.size()));
            firstGuid = a.value.guid;
        } else if (a.value.runtimeFormat.size != first.size() ||
                   std::memcmp(a.value.runtimeFormat.data, first.data(), first.size()) != 0 ||
                   b.value.runtimeFormat.size != first.size() ||
                   std::memcmp(b.value.runtimeFormat.data, first.data(), first.size()) != 0 ||
                   AssetContentHash(std::span<const u8>(
                       b.value.runtimeFormat.data, std::size_t(b.value.runtimeFormat.size))) !=
                       firstHash ||
                   !GuidEquals(a.value.guid, firstGuid) || !GuidEquals(b.value.guid, firstGuid)) {
            ++failCount;
        }
        if (std::chrono::duration<double>(Clock::now() - start).count() > kDeadlineSeconds) {
            timedOut = true;
            break;
        }
    }
    const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
    UNSCOPED_INFO("iterations=" << STRESS_SCALE << " elapsed=" << elapsed << "s");
    REQUIRE_FALSE(timedOut);
    REQUIRE(failCount == 0u);
    REQUIRE(elapsed < kDeadlineSeconds);
}

// =============================================================================
// t23 [stress] 性能②：批量导入耗时报表（全量档 100000 资产，ms/资产报表 + 截止预算）
// =============================================================================
TEST_CASE("asset_im.t23 批量导入耗时报表", "[stress][importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    ImportDesc d;
    d.targetType = ImportTargetType::Kmat;

    // 内容互异：metallic = i%997（整数面 exact 解析），roughness = (i/997)%101
    const Clock::time_point start = Clock::now();
    u32 failCount = 0;
    bool timedOut = false;
    for (u64 i = 0; i < STRESS_SCALE; ++i) {
        const std::string j =
            "{\"materials\":[{\"pbrMetallicRoughness\":{\"metallicFactor\":" +
            std::to_string(i % 997) + ",\"roughnessFactor\":" + std::to_string((i / 997) % 101) +
            "}}]}";
        const std::string name = "b" + std::to_string(i) + ".gltf";
        WriteSourceFile(dir.path() / name, j);
        const core::Result<ImportOutput> r = ImportSource((dir.path() / name).string(), d);
        if (r.IsErr() || r.value.runtimeFormat.size != sizeof(KmatLayout) + 48 ||
            !NearF32(RdF32(r.value.runtimeFormat.data, sizeof(KmatLayout) + 16),
                     float(i % 997)) ||
            !NearF32(RdF32(r.value.runtimeFormat.data, sizeof(KmatLayout) + 20),
                     float((i / 997) % 101))) {
            ++failCount;
        }
        if (std::chrono::duration<double>(Clock::now() - start).count() > kDeadlineSeconds) {
            timedOut = true;
            break;
        }
    }
    const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
    UNSCOPED_INFO("assets=" << STRESS_SCALE << " elapsed=" << elapsed << "s"
                            << " per_asset_ms=" << (elapsed * 1000.0 / double(STRESS_SCALE)));
    REQUIRE_FALSE(timedOut);
    REQUIRE(failCount == 0u);
    REQUIRE(elapsed < kDeadlineSeconds);
}

// =============================================================================
// t24 [stress] 边界③：大网格定序稳定性（全量档 >百万顶点；顶点/索引流逐项对账）
// =============================================================================
TEST_CASE("asset_im.t24 大网格定序稳定性", "[stress][importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;
    ImportDesc d;
    d.targetType = ImportTargetType::Kmesh;

    const u32 n = kBigMeshVertices;
    WriteSourceFile(dir.path() / "big.glb", BytesAsString(MakeBigMeshGlb(n)));

    const Clock::time_point start = Clock::now();
    const core::Result<ImportOutput> r = ImportSource((dir.path() / "big.glb").string(), d);
    REQUIRE(r.IsOk());
    const core::OwnedBuffer& b = r.value.runtimeFormat;
    const u64 vertexBytes = u64(n) * 12;
    REQUIRE(b.size == sizeof(KmeshLayout) + vertexBytes + u64(n) * 4);
    OutView v{b.data, b.size};
    REQUIRE(v.U32(32) == n); // vertexCount
    REQUIRE(v.U32(56) == n); // indexCount
    // 顶点流逐分量对账（数组序定序：分量 = float(i*3+j)）
    const u8* vd = b.data + sizeof(KmeshLayout);
    u32 failCount = 0;
    for (u32 i = 0; i < n; i += 971) { // 全量抽稀步进（定序破坏必命中邻域）
        for (u32 j = 0; j < 3; ++j) {
            if (!NearF32(RdF32(vd, (u64(i) * 3 + j) * 4), float(i * 3 + j))) {
                ++failCount;
            }
        }
    }
    // 索引流逐项对账（恒等映射展开）
    const u8* id = vd + vertexBytes;
    for (u32 i = 0; i < n; i += 997) {
        if (RdU32(id, u64(i) * 4) != i) {
            ++failCount;
        }
    }
    const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
    UNSCOPED_INFO("vertices=" << n << " elapsed=" << elapsed << "s");
    REQUIRE(failCount == 0u);
    REQUIRE(elapsed < kDeadlineSeconds);
}

// =============================================================================
// t25 合规（口径-5 行为级）：MemTag=Asset 账面守恒——全链导入/解码零泄漏
// =============================================================================
TEST_CASE("asset_im.t25 MemTag Asset 账面守恒", "[importers]") {
    REQUIRE(EnsureHeapReady());
    EnsureIOMarked();
    TempDir dir;

    const u64 before = core::MemQueryStats(core::MemTag::Asset).liveBytes;

    std::vector<u8> pos;
    for (int k = 0; k < 3; ++k) {
        PushF32(pos, float(k));
        PushF32(pos, 0.0f);
        PushF32(pos, 0.0f);
    }
    WriteSourceFile(dir.path() / "l1.gltf", MakeKmeshGltf(3, pos, 0, 5125u, {}));
    WriteSourceFile(dir.path() / "l2.gltf",
                    "{\"materials\":[{\"pbrMetallicRoughness\":{\"metallicFactor\":0.5}}]}");
    WriteSourceFile(dir.path() / "l3.gltf", MakeKanimGltf("translation"));
    WriteSourceFile(dir.path() / "l4.bmp", BytesAsString(MakeBmp(3, 3)));

    ImportDesc mesh;
    mesh.targetType = ImportTargetType::Kmesh;
    ImportDesc mat;
    mat.targetType = ImportTargetType::Kmat;
    ImportDesc anim;
    anim.targetType = ImportTargetType::Kanim;
    ImportDesc tex;
    tex.targetType = ImportTargetType::Ktex;

    REQUIRE(ImportSource((dir.path() / "l1.gltf").string(), mesh).IsOk());
    REQUIRE(ImportSource((dir.path() / "l2.gltf").string(), mat).IsOk());
    REQUIRE(ImportSource((dir.path() / "l3.gltf").string(), anim).IsOk());
    REQUIRE(ImportSource((dir.path() / "l4.bmp").string(), tex).IsOk());
    REQUIRE(OfflineTextureDecide((dir.path() / "l4.bmp").string()).IsOk()); // D1 翻转后成功面入链

    const u64 after = core::MemQueryStats(core::MemTag::Asset).liveBytes;
    REQUIRE(after == before); // 全链产出移交析构归还，零残留（MEM-R01/OwnedBuffer 值语义）
}
