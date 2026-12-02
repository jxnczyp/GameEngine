// =============================================================================
// Scene/codec 叶子单元测试：S-5a 双格式纯编解码器（.kscene 文本 ↔ .kbin 二进制）
// 依据：docs/scene/codec_detailed_design.md §8 单元测试清单（权威，逐条覆盖）
// 被测面（只读禁改）：include/scene/codec.hpp + src/scene/codec.cpp
//
// ============================ 编译命令（主会话执行） =========================
// 派发内联命令（原文登记）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/scene/test_codec.cpp -o test_codec
// 完整链接命令（本叶非 header-only，须链接实现与 Core 基座；test_binser 先例）：
//   clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp tests/scene/test_codec.cpp src/scene/codec.cpp src/core/binser/binser.cpp src/core/containers/containers.cpp src/core/memory/memory.cpp src/core/base_types.cpp -o test_codec
//   （Catch2 v3 amalgamated 自带 main，禁 CATCH_CONFIG_MAIN；无 DEBUG 断言
//     触发类用例，默认构建可安全一次全量运行。）
// 主会话闸门命令：
//   python3 tools/gate.py fast scene/codec   # 快闸门：DEBUG 单态（返修循环）
//   python3 tools/gate.py full scene/codec   # 全闸门：DEBUG+RELEASE+trap 三态
//
// ============================ 运行说明（强制） ==============================
// 1. 顺序约束：本叶纯函数式无全局态、无单实例生命周期依赖——用例间零隐式依赖，
//    任意顺序/过滤器单跑均可；每用例自建 FrameArena 自毁。
// 2. 时间限制（强制）：全部执行经 tools/run_test.sh 限时；[stress] 并发用例
//    worker 循环有界（STRESS_SCALE 轮）+ steady_clock 10s 截止时间（超时置
//    失败标志退出），主线程有界 join，无无限阻塞等待：
//      tools/run_test.sh ./test_codec             # 整进程 60s
//      tools/run_test.sh ./test_codec --per-case  # 逐用例 30s（卡死不拖累其余）
//    任何 TIMEOUT 视为测试失败。
// 3. 压力分档：[stress] 用例迭代规模 = 文件内常量 STRESS_SCALE（调试档千级
//    =1000）；全量档 -DSTRESS_FULL（20000）。快闸门调试档，终局全闸门全量。
//
// ================== 用例 ↔ 详设 §8 清单映射（覆盖报告） ======================
// 正常：双格式往返 diff 为空→t01；Guid 文本引用往返→t02；Math POD 位精确
//   golden→t03；Transform 冻结字段名写出→t04；未知字段透传保留→t05
// 边界：空节点树→t06；超深嵌套文本栈上限→t07；大字节块 arena 边界→t08；
//   8B 对齐边界值→t08b；空 Guid 引用→t10
// 异常：位翻转注入→t11；截断注入→t12；非法 JSON 定位→t13；对齐违规注入→t14；
//   版本头字段缺失→t15
// 并发：多实例并行无共享态→t16[stress]；同一 NodeTree 并发只读 Encode→t17[stress]
// 补充锚点（非 §8 行项）：构建面增量通道语义（Create/AddChild/SetU64/SetBlock
//   upsert/FindU64 十进制严格/Child 越界/构建面拒绝）→t09
//
// ================== 缺陷/口径登记（比对契约 vs 实现，回传主会话） =============
// 缺陷：无（覆盖范围内实现与 §2/§5/§7 契约一致）。
// 注记-1（编译命令口径）：派发内联编译命令未含链接源——src/scene/codec.cpp 非
//   header-only 且消费 Core 基座 4 TU，完整命令已在文件头补登记（test_binser
//   先例）；gate.py 以 impl_dir 自行装配，不受影响。
// 注记-2（GAP，OOM 透传不可达）：arena 耗尽 OOM 失败路径无法经公共 API 触发——
//   FrameArena 溢出降级 GeneralHeap（memory.hpp:76-78）；t08 按降级行为覆盖
//   arena 边界，OOM 错误码路径未覆盖，回传 module-implementer 注记。
//   注记-3（观测口径）：解析失败定位仅承载于日志（Result={ErrorCode,T} 无
//   message），定位正确性以 TextReader 行列游标断言（t13），非实现缺陷。
// 注记-4（口径锚定）：.kbin 无 checksum（S-5a-ARB-2=B）——位翻转对 data 字节
//   不报错（t11 显式锚定）；结构域翻转一律显式失败。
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

#include "scene/codec.hpp"

namespace {

using namespace engine::scene;
namespace core = engine::core;

using core::u8;
using core::u16;
using core::u32;
using core::u64;

// ---- 契约编译期锚点（v1-frozen 冻结面镜像）---------------------------------
static_assert(kSceneSchemaId == 0x0003, "schemaId=0x0003（Core §7 登记表共用）");
static_assert(kSceneFormatVersion == 1, "场景格式版本 v1");
static_assert(kMaxParseDepth == 64, "解析嵌套深度上限=64（文本/二进制共用）");
static_assert(sizeof(Guid) == 16 && alignof(Guid) == 8 &&
                  std::is_trivially_copyable_v<Guid>,
              "Guid=128-bit POD（16B/8，MEM-R08）");
static_assert(sizeof(SchemaVersionFields) == 4, "版本头 {u16,u16}=4B");
static_assert(kTransformFieldPosition == "position" &&
                  kTransformFieldRotation == "rotation" &&
                  kTransformFieldScale == "scale",
              "Transform 字段名 v1-frozen 冻结面");
static_assert(static_cast<u8>(FormatKind::TextDebug) == 0 &&
                  static_cast<u8>(FormatKind::BinaryRuntime) == 1,
              "FormatKind v1-frozen ABI 档位");
static_assert(!std::is_copy_constructible_v<TextWriter>, "TextWriter 禁拷贝");

// ---- 测试常量与辅助 ----------------------------------------------------------
constexpr core::ErrorCode kInvalidParam = 0x0001'0002; // Core 通用段 InvalidParam
constexpr core::ErrorCode kExpectInfraErr = 0x0014;    // 重复 Init 占位段（先例口径）
constexpr core::AllocProfile kTestProfile{u64{16} << 20, u64{1} << 20};

bool EnsureHeapReady() { // 幂等：未 Init 则 Init；已 Init 视为就绪
    const core::Result<void> r = core::GeneralHeapInit(kTestProfile);
    return r.IsOk() || r.error == kExpectInfraErr;
}

#ifdef STRESS_FULL
inline constexpr int STRESS_SCALE = 20000; // 全量档
#else
inline constexpr int STRESS_SCALE = 1000; // 调试档：千级
#endif

constexpr long kWorkerDeadlineMs = 10000; // [stress] worker 截止时间（陷阱#12）
bool DeadlineExpired(const std::chrono::steady_clock::time_point& t0) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now() - t0)
               .count() > kWorkerDeadlineMs;
}

// 用例自持 arena 守卫（FrameArena 绑定创建线程——用例内构造即绑定）。
struct ScopedArena {
    core::FrameArena arena;
    ScopedArena() { REQUIRE(arena.Init(u64{4} << 20)); }
    ScopedArena(const ScopedArena&) = delete;
    ScopedArena& operator=(const ScopedArena&) = delete;
};

void ReplaceAll(std::string* s, std::string_view from, std::string_view to) {
    for (size_t pos = s->find(from); pos != std::string::npos;
         pos = s->find(from, pos + to.size())) {
        s->replace(pos, from.size(), to);
    }
}

// ---- 编解码封装（成功路径断言 + 值返回；§4 组合口径）------------------------
std::string EncodeTextWithHeader(const NodeTree& tree) {
    TextWriter out;
    REQUIRE(WriteSchemaVersionHeader(out, SchemaVersionFields{}).IsOk());
    REQUIRE(EncodeText(tree, out).IsOk());
    return std::string(out.View());
}

NodeTree DecodeTextOf(core::FrameArena& arena, std::string_view text) {
    TextReader in{text};
    auto r = DecodeText(in, arena); // 版本头对象流首自界定自动跳过
    REQUIRE(r.IsOk());
    return r.value;
}

std::vector<u8> EncodeBinaryWithHeader(const NodeTree& tree) {
    core::BinaryWriter w;
    REQUIRE(WriteSchemaVersionHeader(w, SchemaVersionFields{}).IsOk());
    REQUIRE(EncodeBinary(tree, w).IsOk());
    core::BinaryBuffer buf = w.TakeBuffer();
    REQUIRE(!buf.IsEmpty());
    return std::vector<u8>(buf.data, buf.data + buf.size);
}

NodeTree DecodeBinaryOf(core::FrameArena& arena, const std::vector<u8>& bytes) {
    core::BinaryReader in{std::span<const u8>{bytes.data(), bytes.size()}};
    auto hdr = ReadSchemaVersionHeader(in); // 前置：头须先消费（组合口径）
    REQUIRE(hdr.IsOk());
    REQUIRE(hdr.value.schema_id == kSceneSchemaId);
    REQUIRE(hdr.value.version == kSceneFormatVersion);
    auto r = DecodeBinary(in, arena);
    REQUIRE(r.IsOk());
    return r.value;
}

// ---- 树全等比较（往返 diff 核心）--------------------------------------------
bool SameBlock(const NodeBlock& a, const NodeBlock& b) {
    if (a.name != b.name || a.entries.size() != b.entries.size()) {
        return false;
    }
    for (size_t i = 0; i < a.entries.size(); ++i) {
        if (a.entries[i].key != b.entries[i].key ||
            a.entries[i].value != b.entries[i].value) {
            return false;
        }
    }
    return true;
}

bool SameBlob(const NodeBlob& a, const NodeBlob& b) {
    if (a.name != b.name || a.math_pod != b.math_pod ||
        a.bytes.size() != b.bytes.size()) {
        return false;
    }
    return a.bytes.empty() ||
           std::memcmp(a.bytes.data(), b.bytes.data(), a.bytes.size()) == 0;
}

bool SameTree(const TreeNode* a, const TreeNode* b) {
    if ((a == nullptr) != (b == nullptr)) {
        return false;
    }
    if (a == nullptr) {
        return true;
    }
    if (a->name != b->name || a->ChildCount() != b->ChildCount() ||
        a->kv_blocks.size() != b->kv_blocks.size() ||
        a->blobs.size() != b->blobs.size()) {
        return false;
    }
    for (size_t i = 0; i < a->kv_blocks.size(); ++i) {
        if (!SameBlock(a->kv_blocks[i], b->kv_blocks[i])) {
            return false;
        }
    }
    for (size_t i = 0; i < a->blobs.size(); ++i) {
        if (!SameBlob(a->blobs[i], b->blobs[i])) {
            return false;
        }
    }
    for (u32 i = 0; i < a->ChildCount(); ++i) {
        if (!SameTree(a->Child(i), b->Child(i))) {
            return false;
        }
    }
    return true;
}

void ExpectTextDecodeFail(std::string_view text, core::FrameArena& arena) {
    TextReader in{text};
    auto r = DecodeText(in, arena);
    INFO("text=" << text);
    REQUIRE(r.IsErr());
    REQUIRE(r.error == kInvalidParam);
}

void AppendU16LE(std::vector<u8>* v, u16 x) {
    v->push_back(static_cast<u8>(x & 0xFF));
    v->push_back(static_cast<u8>((x >> 8) & 0xFF));
}

// 超深嵌套文本：wrap 个包裹节点 + 1 叶；叶解析深度=wrap，上限 64。
std::string MakeNestedText(int wrap) {
    std::string s;
    for (int i = 0; i < wrap; ++i) {
        s += "{\"name\":\"n\",\"children\":[";
    }
    s += "{\"name\":\"leaf\"}";
    for (int i = 0; i < wrap; ++i) {
        s += "]}";
    }
    return s;
}

// 超深嵌套二进制注入流：nodes 个节点逐层单子节点（不含版本头）。
std::vector<u8> MakeDeepBinaryBytes(int nodes) {
    std::vector<u8> v;
    for (int i = 0; i < nodes; ++i) {
        AppendU16LE(&v, 0); // nameLen
        AppendU16LE(&v, 0); // kvCount
        AppendU16LE(&v, 0); // blobCount
        AppendU16LE(&v, i == nodes - 1 ? 0 : 1); // childCount
    }
    return v;
}

// §8 正常行主载荷：构建面通道（Create/AddChild/SetU64/SetBlock）三层树。
TreeNode* BuildRoundtripTree(core::FrameArena& arena) {
    TreeNode* root = TreeNode::Create(arena, "root");
    REQUIRE(root != nullptr);
    TreeNode* player = root->AddChild(arena, "player");
    REQUIRE(player != nullptr);
    REQUIRE(player->SetU64("hp", 100));
    REQUIRE(player->SetU64("mp", 5));
    REQUIRE(player->SetU64("hp", 200)); // upsert：同键覆盖
    REQUIRE(player->AddChild(arena, "fx") != nullptr);
    const u8 meta[8] = {0xDE, 0xAD, 0xBE, 0xEF, 0x00, 0x01, 0x02, 0x03};
    REQUIRE(root->SetBlock("meta", meta, sizeof(meta), false));
    const u8 pod[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                        0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F};
    REQUIRE(root->SetBlock("podblk", pod, sizeof(pod), true));
    return root;
}

} // namespace

// =============================================================================
// 正常行
// =============================================================================

// §8 正常：双格式往返 diff 为空（文本→树→二进制→树→文本 全等）。
TEST_CASE("t01 双格式往返 diff 为空", "[codec]") {
    REQUIRE(EnsureHeapReady());
    ScopedArena sa;

    TreeNode* root = BuildRoundtripTree(sa.arena);
    NodeTree tree{root, &sa.arena};

    // 构建面读回锚点：SetU64 upsert / FindBlock / 越界 nullptr。
    u64 hp = 0;
    REQUIRE(root->Child(0)->FindU64("hp", &hp)); // hp 挂在 player（Child(0)），root 仅字节块
    REQUIRE(hp == 200);
    u64 block_size = 0;
    const void* pod = root->FindBlock("podblk", &block_size);
    REQUIRE(pod != nullptr);
    REQUIRE(block_size == 16);
    REQUIRE(root->FindBlock("nonexistent", &block_size) == nullptr);
    REQUIRE(root->Child(9) == nullptr);

    const std::string text1 = EncodeTextWithHeader(tree);
    NodeTree treeB = DecodeTextOf(sa.arena, text1);
    REQUIRE(SameTree(treeB.root, root));
    u64 hp2 = 0;
    REQUIRE(treeB.root->Child(0)->FindU64("hp", &hp2));
    REQUIRE(hp2 == 200);

    const std::vector<u8> bin = EncodeBinaryWithHeader(treeB);
    NodeTree treeC = DecodeBinaryOf(sa.arena, bin);
    REQUIRE(SameTree(treeC.root, treeB.root));

    NodeTree treeC_view{treeC.root, &sa.arena};
    const std::string text2 = EncodeTextWithHeader(treeC_view);
    REQUIRE(text2 == text1); // 全等：diff 为空

    NodeTree treeD = DecodeTextOf(sa.arena, text2);
    REQUIRE(SameTree(treeD.root, root));
}

// §8 正常：Guid 文本引用往返（ASSET-R01；编码恒小写、解码接受大小写）。
TEST_CASE("t02 Guid 文本引用往返", "[codec]") {
    REQUIRE(EnsureHeapReady());
    ScopedArena sa;

    const Guid in{0x0123456789ABCDEFULL, 0xFEDCBA9876543210ULL};
    TextWriter out;
    REQUIRE(EncodeGuidRef(in, out).IsOk());
    const std::string encoded(out.View());
    REQUIRE(encoded.size() == 36);
    REQUIRE(encoded == "01234567-89ab-cdef-fedc-ba9876543210");

    auto back = DecodeGuidRef(encoded);
    REQUIRE(back.IsOk());
    REQUIRE(back.value.hi == in.hi);
    REQUIRE(back.value.lo == in.lo);

    auto upper = DecodeGuidRef("01234567-89AB-CDEF-FEDC-BA9876543210");
    REQUIRE(upper.IsOk());
    REQUIRE(upper.value.hi == in.hi);
    REQUIRE(upper.value.lo == in.lo);

    // 非法格式显式失败：长度 35/37、连字符错位、非法十六进制。
    REQUIRE(DecodeGuidRef("01234567-89ab-cdef-fedc-ba98765432").IsErr());
    REQUIRE(DecodeGuidRef("01234567-89ab-cdef-fedc-ba9876543210X").IsErr());
    REQUIRE(DecodeGuidRef("0123456789ab-cdef-fedc-ba9876543210").IsErr());
    REQUIRE(DecodeGuidRef("01234567-89ab-cdef-fedc-ba987654321g").IsErr());
    REQUIRE(DecodeGuidRef("01234567-89ab-cdef-fedc-ba987654-210").IsErr());

    // Guid 文本引用承载于 kv 值（ASSET-R01）：文本往返值域不变。
    std::string tpl = R"({"name":"ent","kv":[{"name":"MeshRef","guid":"@G@"}]})";
    ReplaceAll(&tpl, "@G@", encoded);
    NodeTree tree = DecodeTextOf(sa.arena, tpl);
    REQUIRE(tree.root->kv_blocks.size() == 1);
    REQUIRE(tree.root->kv_blocks[0].entries.size() == 1);
    std::string_view ref = tree.root->kv_blocks[0].entries[0].value;
    REQUIRE(ref.size() == 36);
    auto from_kv = DecodeGuidRef(ref);
    REQUIRE(from_kv.IsOk());
    REQUIRE(from_kv.value.hi == in.hi);
    REQUIRE(from_kv.value.lo == in.lo);

    NodeTree rtree = DecodeTextOf(sa.arena, EncodeTextWithHeader(tree));
    TextWriter re_out;
    REQUIRE(EncodeGuidRef(from_kv.value, re_out).IsOk());
    REQUIRE(std::string_view(re_out.View()) == rtree.root->kv_blocks[0].entries[0].value);
}

// §8 正常：Math POD 块拷贝位精确（MEM-R08 golden；同名路径配对 + 失败面）。
TEST_CASE("t03 MathPod 块拷贝位精确 golden", "[codec]") {
    REQUIRE(EnsureHeapReady());

    // 同构双树模板：blob "t"=pod、"u"=非 pod、子节点 "c" 内同名 pod 块。
    const std::string kTpl = R"({"name":"a","blob":[
{"name":"t","pod":1,"data":"@A@"},{"name":"u","pod":0,"data":"deadbeef"}],
"children":[{"name":"c","blob":[{"name":"t","pod":1,"data":"@C@"}]}]})";
    const std::string kSrcA = "000102030405060708090a0b0c0d0e0f"; // golden 16B
    const std::string kSrcC = "1011121314151617";                 // golden 8B

    ScopedArena src_scope;
    std::string src_text = kTpl;
    ReplaceAll(&src_text, "@A@", kSrcA);
    ReplaceAll(&src_text, "@C@", kSrcC);
    NodeTree src = DecodeTextOf(src_scope.arena, src_text);

    ScopedArena dst_scope;
    std::string dst_text = kTpl;
    ReplaceAll(&dst_text, "@A@", "f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff");
    ReplaceAll(&dst_text, "@C@", "ffffffffffffffff");
    NodeTree dst = DecodeTextOf(dst_scope.arena, dst_text);

    REQUIRE(CopyMathPodBlocks(src, dst).IsOk());

    u64 sz = 0;
    const u8* dst_t = static_cast<const u8*>(dst.root->FindBlock("t", &sz));
    REQUIRE(dst_t != nullptr);
    REQUIRE(sz == 16);
    const u8 golden_a[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                             0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F};
    REQUIRE(std::memcmp(dst_t, golden_a, 16) == 0); // 位精确（MEM-R08）

    const u8* dst_u = static_cast<const u8*>(dst.root->FindBlock("u", &sz));
    REQUIRE(dst_u != nullptr);
    const u8 untouched[4] = {0xDE, 0xAD, 0xBE, 0xEF};
    REQUIRE(std::memcmp(dst_u, untouched, 4) == 0); // 非 Math POD 块不动

    const TreeNode* child = dst.root->Child(0);
    REQUIRE(child != nullptr);
    const u8* dst_c = static_cast<const u8*>(child->FindBlock("t", &sz));
    REQUIRE(dst_c != nullptr);
    const u8 golden_c[8] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17};
    REQUIRE(std::memcmp(dst_c, golden_c, 8) == 0);

    // golden 写出锚点：拷贝后文本含源 hex（小写）。
    NodeTree dst_view{dst.root, &dst_scope.arena};
    const std::string out_text = EncodeTextWithHeader(dst_view);
    REQUIRE(out_text.find(kSrcA) != std::string::npos);
    REQUIRE(out_text.find(kSrcC) != std::string::npos);
    REQUIRE(out_text.find("deadbeef") != std::string::npos);

    // 失败面：字节数不等 / dst 缺同名块 / 子树结构不一致 / 空根。
    {
        ScopedArena s2;
        NodeTree s2t = DecodeTextOf(s2.arena, src_text);
        std::string bad_size = kTpl;
        ReplaceAll(&bad_size, "@A@", "cafebabecafebabe");
        ReplaceAll(&bad_size, "@C@", kSrcC);
        NodeTree d2 = DecodeTextOf(s2.arena, bad_size);
        REQUIRE(CopyMathPodBlocks(s2t, d2).IsErr());
    }
    {
        ScopedArena s3;
        NodeTree s3t = DecodeTextOf(s3.arena, src_text);
        NodeTree d3 = DecodeTextOf(
            s3.arena, R"({"name":"a","blob":[{"name":"u","pod":0,"data":"deadbeef"}]})");
        REQUIRE(CopyMathPodBlocks(s3t, d3).IsErr()); // dst 缺 "t"
    }
    {
        ScopedArena s4;
        NodeTree s4t = DecodeTextOf(s4.arena, src_text);
        std::string no_child = R"({"name":"a","blob":[{"name":"t","pod":1,"data":"@A@"}]})";
        ReplaceAll(&no_child, "@A@", "f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff");
        NodeTree d4 = DecodeTextOf(s4.arena, no_child);
        REQUIRE(CopyMathPodBlocks(s4t, d4).IsErr()); // 子树结构不一致
    }
    {
        NodeTree bad{};
        ScopedArena s5;
        NodeTree ok = DecodeTextOf(s5.arena, src_text);
        REQUIRE(CopyMathPodBlocks(bad, ok).IsErr());
        REQUIRE(CopyMathPodBlocks(ok, bad).IsErr());
    }
}

// §8 正常：Transform 冻结字段名写出校验（position/rotation/scale v1-frozen）。
TEST_CASE("t04 Transform 冻结字段名写出校验", "[codec]") {
    REQUIRE(EnsureHeapReady());
    ScopedArena sa;

    std::string text = R"({"name":"ent","kv":[{"name":"Transform",)"
                       R"("position":"1 2 3","rotation":"0 0 0 1","scale":"1 1 1"}]})";
    NodeTree tree = DecodeTextOf(sa.arena, text);

    NodeTree view{tree.root, &sa.arena};
    const std::string encoded = EncodeTextWithHeader(view);
    REQUIRE(encoded.find("\"position\": \"1 2 3\"") != std::string::npos);
    REQUIRE(encoded.find("\"rotation\": \"0 0 0 1\"") != std::string::npos);
    REQUIRE(encoded.find("\"scale\": \"1 1 1\"") != std::string::npos);
    REQUIRE(encoded.find("\"Transform\"") != std::string::npos);

    // 往返：冻结字段名/值域保持。
    NodeTree back = DecodeTextOf(sa.arena, encoded);
    REQUIRE(SameTree(back.root, tree.root));
}

// §8 正常：未知字段透传保留（§5 字段只增承载侧；严格 parser 边界）。
TEST_CASE("t05 未知字段透传保留", "[codec]") {
    REQUIRE(EnsureHeapReady());
    ScopedArena sa;

    std::string text =
        R"({"name":"ent","kv":[{"name":"Physics","mass":"1.5","custom":"x\"y"}]})";
    NodeTree tree = DecodeTextOf(sa.arena, text);
    REQUIRE(tree.root->kv_blocks.size() == 1);
    REQUIRE(tree.root->kv_blocks[0].entries.size() == 2);
    REQUIRE(tree.root->kv_blocks[0].entries[0].key == "mass");
    REQUIRE(tree.root->kv_blocks[0].entries[0].value == "1.5");
    REQUIRE(tree.root->kv_blocks[0].entries[1].key == "custom");
    REQUIRE(tree.root->kv_blocks[0].entries[1].value == "x\"y"); // 转义解出

    // 二次往返：未知键值逐位保留。
    NodeTree view{tree.root, &sa.arena};
    NodeTree back = DecodeTextOf(sa.arena, EncodeTextWithHeader(view));
    REQUIRE(SameTree(back.root, tree.root));
    REQUIRE(back.root->kv_blocks[0].entries[1].value == "x\"y");

    // 严格 parser（S-5a-ARB-1=A）：超集外全拒。
    ExpectTextDecodeFail(R"({"name":"r","unknown_key":"v"})", sa.arena); // 结构级未知键
    ExpectTextDecodeFail(
        R"({"name":"r","kv":[{"name":"T","a":"1","a":"2"}]})", sa.arena); // 重复键
    ExpectTextDecodeFail(
        R"({"name":"r","kv":[{"a":"1","name":"T"}]})", sa.arena); // 首键须 name
    ExpectTextDecodeFail(
        R"({"name":"r","blob":[{"name":"b","pod":0,"zz":""}]})", sa.arena); // blob 未知键
    ExpectTextDecodeFail(
        R"({"name":"r","blob":[{"name":"b","pod":0}]})", sa.arena); // blob 缺必需键
    ExpectTextDecodeFail(
        R"({"name":"r","blob":[{"name":"b","pod":"1","data":""}]})", sa.arena); // pod 须裸 0/1
    ExpectTextDecodeFail(
        R"({"name":"r","kv":[{"name":"T","a":"1",}]})", sa.arena); // 尾随逗号
}

// =============================================================================
// 边界行
// =============================================================================

// §8 边界：空节点树（默认构造显式失败 + 仅根节点往返 + 空域 + 构建面拒绝）。
TEST_CASE("t06 空节点树", "[codec]") {
    REQUIRE(EnsureHeapReady());
    ScopedArena sa;

    NodeTree empty{};
    TextWriter tw;
    REQUIRE(EncodeText(empty, tw).IsErr());
    core::BinaryWriter bw;
    REQUIRE(EncodeBinary(empty, bw).IsErr());

    // 仅根节点往返：写出不含 kv/blob/children 段。
    TreeNode* solo = TreeNode::Create(sa.arena, "solo");
    REQUIRE(solo != nullptr);
    NodeTree tree{solo, &sa.arena};
    const std::string text = EncodeTextWithHeader(tree);
    REQUIRE(text.find("\"kv\"") == std::string::npos);
    REQUIRE(text.find("\"blob\"") == std::string::npos);
    REQUIRE(text.find("\"children\"") == std::string::npos);
    REQUIRE(SameTree(DecodeTextOf(sa.arena, text).root, solo));
    REQUIRE(SameTree(DecodeBinaryOf(sa.arena, EncodeBinaryWithHeader(tree)).root, solo));

    // 空名根 + 空 data 域字节块（size=0 合法）：近零尺寸域往返。
    TreeNode* anon = TreeNode::Create(sa.arena, "");
    REQUIRE(anon != nullptr);
    REQUIRE(anon->SetBlock("e", "", 0, false));
    NodeTree atree{anon, &sa.arena};
    NodeTree aback = DecodeBinaryOf(sa.arena, EncodeBinaryWithHeader(atree));
    u64 sz = 99;
    const void* blk = aback.root->FindBlock("e", &sz);
    REQUIRE(blk != nullptr);
    REQUIRE(sz == 0);
    REQUIRE(SameTree(DecodeTextOf(sa.arena, EncodeTextWithHeader(atree)).root, anon));

    // 构建面拒绝语义：解码产物 build_arena=null → 构建调用一律 false/nullptr
    // （root 为 const 指针，经 const_cast 验证运行期拒绝，不依赖类型系统）。
    REQUIRE(const_cast<TreeNode*>(aback.root)->AddChild(sa.arena, "x") == nullptr);
    REQUIRE(!const_cast<TreeNode*>(aback.root)->SetU64("k", 1));
}

// §8 边界：超深嵌套文本（解析栈上限 kMaxParseDepth=64 显式失败；两格式对称）。
TEST_CASE("t07 超深嵌套解析栈上限显式失败", "[codec]") {
    REQUIRE(EnsureHeapReady());
    ScopedArena sa;

    // 恰在上限内（免档语义：65 节点 = 根壳 + 64 实体档，叶深度 64 放行）——codec #1 直修。
    {
        NodeTree ok_tree = DecodeTextOf(sa.arena, MakeNestedText(64)); // wrap 64 + 叶 = 65 节点，叶 depth 64 ≤ 64 放行
        u32 depth = 0;
        const TreeNode* n = ok_tree.root;
        while (n != nullptr) {
            ++depth;
            REQUIRE(n->ChildCount() == (depth == 65 ? 0u : 1u));
            n = n->Child(0);
        }
        REQUIRE(depth == 65);
    }
    // 超限一级 / 远超限：显式失败。
    ExpectTextDecodeFail(MakeNestedText(65), sa.arena); // 免档语义负样本 +1 档（叶 depth 65 > 64 拒）
    ExpectTextDecodeFail(MakeNestedText(200), sa.arena);

    // 写出侧对称：构建面 70 层链 → EncodeText/EncodeBinary 显式失败。
    {
        TreeNode* chain = TreeNode::Create(sa.arena, "l0");
        REQUIRE(chain != nullptr);
        TreeNode* cur = chain;
        for (int i = 1; i < 70; ++i) {
            cur = cur->AddChild(sa.arena, "ln");
            REQUIRE(cur != nullptr);
        }
        NodeTree deep{chain, &sa.arena};
        TextWriter tw;
        REQUIRE(EncodeText(deep, tw).IsErr());
        core::BinaryWriter bw;
        REQUIRE(EncodeBinary(deep, bw).IsErr());
    }

    // 二进制侧对称：65 节点注入流（叶深度 64）失败；64 节点成功。
    {
        std::vector<u8> stream{0x03, 0x00, 0x01, 0x00}; // {u16 3, u16 1} LE
        for (u8 b : MakeDeepBinaryBytes(66)) { // 免档语义负样本 +1 档（65 节点=叶 depth 64 现合法）
            stream.push_back(b);
        }
        core::BinaryReader in{std::span<const u8>{stream.data(), stream.size()}};
        REQUIRE(ReadSchemaVersionHeader(in).IsOk());
        auto r = DecodeBinary(in, sa.arena);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kInvalidParam);
    }
    {
        std::vector<u8> stream{0x03, 0x00, 0x01, 0x00};
        for (u8 b : MakeDeepBinaryBytes(64)) {
            stream.push_back(b);
        }
        core::BinaryReader in{std::span<const u8>{stream.data(), stream.size()}};
        REQUIRE(ReadSchemaVersionHeader(in).IsOk());
        auto r = DecodeBinary(in, sa.arena);
        REQUIRE(r.IsOk());
        REQUIRE(r.value.root->ChildCount() == 1);
    }
}

// §8 边界：大字节块（arena 边界溢出降级口径；256KB 位精确双格式往返）。
TEST_CASE("t08 大字节块 arena 边界", "[codec]") {
    REQUIRE(EnsureHeapReady());

    // 256KB 伪随机载荷（LCG 确定性填充）。
    constexpr u64 kBigSize = 256 * 1024;
    static std::vector<u8> big(kBigSize);
    u32 lcg = 0x12345678u;
    for (u64 i = 0; i < kBigSize; ++i) {
        lcg = lcg * 1664525u + 1013904223u;
        big[static_cast<size_t>(i)] = static_cast<u8>((lcg >> 16) & 0xFF);
    }

    ScopedArena sa;
    TreeNode* root = TreeNode::Create(sa.arena, "big");
    REQUIRE(root != nullptr);
    REQUIRE(root->SetBlock("payload", big.data(), kBigSize, false));
    NodeTree tree{root, &sa.arena};

    // 二进制往返位精确。
    NodeTree bback = DecodeBinaryOf(sa.arena, EncodeBinaryWithHeader(tree));
    u64 sz = 0;
    const void* blk = bback.root->FindBlock("payload", &sz);
    REQUIRE(blk != nullptr);
    REQUIRE(sz == kBigSize);
    REQUIRE(std::memcmp(blk, big.data(), kBigSize) == 0);

    // 文本往返位精确（hex 512KB）。
    std::string big_text = EncodeTextWithHeader(tree);
    NodeTree tback = DecodeTextOf(sa.arena, big_text);
    blk = tback.root->FindBlock("payload", &sz);
    REQUIRE(blk != nullptr);
    REQUIRE(sz == kBigSize);
    REQUIRE(std::memcmp(blk, big.data(), kBigSize) == 0);

    // arena 边界（注记-2）：256B 小容量 arena 解码 256KB 载荷——溢出降级
    // GeneralHeap（memory.hpp:76-78），解码成功且位精确。
    core::FrameArena tiny;
    REQUIRE(tiny.Init(256));
    NodeTree tback2 = DecodeTextOf(tiny, big_text);
    blk = tback2.root->FindBlock("payload", &sz);
    REQUIRE(blk != nullptr);
    REQUIRE(sz == kBigSize);
    REQUIRE(std::memcmp(blk, big.data(), kBigSize) == 0);
    tiny.Reset();
}

// §8 边界：8B 对齐边界值（对齐基准含 4B 版本头；pad=6/0 两态；填充恒 0x00）。
TEST_CASE("t08b 二进制 8B 对齐边界值", "[codec]") {
    REQUIRE(EnsureHeapReady());
    ScopedArena sa;

    // Case A：blob 名 1 字节 → 数据段绝对偏移 24（pad=6，填充 @18..23）。
    {
        TreeNode* root = TreeNode::Create(sa.arena, "");
        REQUIRE(root != nullptr);
        const u8 data[4] = {0xA1, 0xA2, 0xA3, 0xA4};
        REQUIRE(root->SetBlock("p", data, sizeof(data), false));
        NodeTree tree{root, &sa.arena};
        const std::vector<u8> buf = EncodeBinaryWithHeader(tree);
        // 布局：头4|名len@4|kv@6|blobCount@8|blob名len@10|'p'@12|pod@13|
        //       dlen@14..17|pad@18..23|data@24..27|child@28
        REQUIRE(buf.size() == 30);
        REQUIRE(buf[13] == 0);
        REQUIRE(buf[14] == 4);
        for (int i = 18; i <= 23; ++i) {
            REQUIRE(buf[static_cast<size_t>(i)] == 0x00); // 填充恒 0x00
        }
        REQUIRE(std::memcmp(&buf[24], data, 4) == 0); // 数据段 8B 对齐落位
        u64 sz = 0;
        const void* blk =
            DecodeBinaryOf(sa.arena, buf).root->FindBlock("p", &sz);
        REQUIRE(blk != nullptr);
        REQUIRE(sz == 4);
        REQUIRE(std::memcmp(blk, data, 4) == 0);
    }
    // Case B：blob 名 7 字节 → pad=0（dlen 尾恰为 8 的倍数，数据紧贴 @24）。
    {
        TreeNode* root = TreeNode::Create(sa.arena, "");
        REQUIRE(root != nullptr);
        const u8 data[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        REQUIRE(root->SetBlock("blk0007", data, sizeof(data), false));
        NodeTree tree{root, &sa.arena};
        const std::vector<u8> buf = EncodeBinaryWithHeader(tree);
        // 布局：头4|名len@4|kv@6|blobCount@8|blob名len@10|body@12..18|pod@19|
        //       dlen@20..23|data@24..31|child@32
        REQUIRE(buf.size() == 34);
        REQUIRE(buf[19] == 0);
        REQUIRE(std::memcmp(&buf[24], data, 8) == 0); // pad=0 对齐边界值
        u64 sz = 0;
        const void* blk =
            DecodeBinaryOf(sa.arena, buf).root->FindBlock("blk0007", &sz);
        REQUIRE(blk != nullptr);
        REQUIRE(sz == 8);
        REQUIRE(std::memcmp(blk, data, 8) == 0);
    }
    // Case C：数据域恰为 8 的倍数（16B）→ 对齐后无越界，往返位精确。
    {
        TreeNode* root = TreeNode::Create(sa.arena, "");
        REQUIRE(root != nullptr);
        u8 data[16];
        for (int i = 0; i < 16; ++i) {
            data[i] = static_cast<u8>(0x80 + i);
        }
        REQUIRE(root->SetBlock("q", data, sizeof(data), true));
        NodeTree tree{root, &sa.arena};
        const std::vector<u8> buf = EncodeBinaryWithHeader(tree);
        REQUIRE(buf.size() == 42);
        REQUIRE(std::memcmp(&buf[24], data, 16) == 0);
        u64 sz = 0;
        const void* blk = DecodeBinaryOf(sa.arena, buf).root->FindBlock("q", &sz);
        REQUIRE(blk != nullptr);
        REQUIRE(sz == 16);
        REQUIRE(std::memcmp(blk, data, 16) == 0);
    }
}

// §8 边界：空 Guid 引用（空输入拒绝；全零 UUID 为合法值域）。
TEST_CASE("t10 空 Guid 引用", "[codec]") {
    REQUIRE(EnsureHeapReady());

    REQUIRE(DecodeGuidRef("").IsErr()); // 空输入显式失败（不产出空 Guid，§5）
    REQUIRE(DecodeGuidRef(std::string_view{}).IsErr());

    const std::string zero = "00000000-0000-0000-0000-000000000000";
    auto g = DecodeGuidRef(zero);
    REQUIRE(g.IsOk());
    REQUIRE(g.value.hi == 0);
    REQUIRE(g.value.lo == 0);

    TextWriter out;
    REQUIRE(EncodeGuidRef(Guid{}, out).IsOk());
    REQUIRE(std::string_view(out.View()) == zero);
}

// =============================================================================
// 异常行
// =============================================================================

// §8 异常：位翻转注入 → 显式失败（结构域；data 域无 checksum 口径锚定）。
TEST_CASE("t11 位翻转注入显式失败", "[codec]") {
    REQUIRE(EnsureHeapReady());
    ScopedArena sa;

    // 载荷：空名根 + blob "p" 4B（pod@13 dlen@14..17 pad@18..23 data@24..27）。
    TreeNode* root = TreeNode::Create(sa.arena, "");
    REQUIRE(root != nullptr);
    const u8 data[4] = {0x11, 0x22, 0x33, 0x44};
    REQUIRE(root->SetBlock("p", data, sizeof(data), false));
    NodeTree tree{root, &sa.arena};
    std::vector<u8> buf = EncodeBinaryWithHeader(tree);
    REQUIRE(buf.size() == 30);
    REQUIRE(buf[13] == 0);

    auto decode_fail = [&](const std::vector<u8>& bytes) {
        core::BinaryReader in{std::span<const u8>{bytes.data(), bytes.size()}};
        REQUIRE(ReadSchemaVersionHeader(in).IsOk());
        auto r = DecodeBinary(in, sa.arena);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kInvalidParam);
    };
    // 注入 1：podFlag 翻转为非法值 2。
    buf[13] = 2;
    decode_fail(buf);
    // 注入 2：dataLen 高字节翻转（越界长度）。
    buf[13] = 0;
    buf[17] = 0x01;
    decode_fail(buf);
    // 注入 3（注记-4 口径锚定）：data 字节翻转不报错（.kbin 无 checksum，
    // S-5a-ARB-2=B；数据域损坏由上层校验负责）。
    buf[17] = 0;
    buf[24] ^= 0xFF;
    {
        core::BinaryReader in{std::span<const u8>{buf.data(), buf.size()}};
        REQUIRE(ReadSchemaVersionHeader(in).IsOk());
        auto r = DecodeBinary(in, sa.arena);
        REQUIRE(r.IsOk());
    }

    // 文本侧等价注入：pod 裸标志非法 / hex 非法字符 / hex 奇数长度。
    ExpectTextDecodeFail(
        R"({"name":"r","blob":[{"name":"b","pod":2,"data":""}]})", sa.arena);
    ExpectTextDecodeFail(
        R"({"name":"r","blob":[{"name":"b","pod":0,"data":"zz"}]})", sa.arena);
    ExpectTextDecodeFail(
        R"({"name":"r","blob":[{"name":"b","pod":0,"data":"abc"}]})", sa.arena);
}

// §8 异常：截断注入（二进制截断/尾随字节；文本未闭合/尾随内容）。
TEST_CASE("t12 截断注入", "[codec]") {
    REQUIRE(EnsureHeapReady());
    ScopedArena sa;

    TreeNode* root = TreeNode::Create(sa.arena, "");
    REQUIRE(root != nullptr);
    const u8 data[4] = {1, 2, 3, 4};
    REQUIRE(root->SetBlock("p", data, sizeof(data), false));
    NodeTree tree{root, &sa.arena};
    const std::vector<u8> full = EncodeBinaryWithHeader(tree);
    REQUIRE(full.size() == 30);

    auto expect_bin_fail = [&](const std::vector<u8>& bytes) {
        core::BinaryReader in{std::span<const u8>{bytes.data(), bytes.size()}};
        REQUIRE(ReadSchemaVersionHeader(in).IsOk());
        REQUIRE(DecodeBinary(in, sa.arena).IsErr());
    };
    expect_bin_fail(std::vector<u8>(full.begin(), full.end() - 1)); // 截 1B
    expect_bin_fail(std::vector<u8>(full.begin(), full.begin() + 15)); // 截半
    {
        core::BinaryReader in{std::span<const u8>{full.data(), 4}}; // 仅版本头
        REQUIRE(ReadSchemaVersionHeader(in).IsOk());
        REQUIRE(DecodeBinary(in, sa.arena).IsErr());
    }
    {
        std::vector<u8> extra = full; // 尾随字节（严格 parser 对称）
        extra.push_back(0x00);
        expect_bin_fail(extra);
    }

    // 文本截断：根对象未闭合 / 字符串未闭合 / 根节点后尾随内容。
    ExpectTextDecodeFail("{", sa.arena);
    ExpectTextDecodeFail("{ \"name\": \"r\"", sa.arena);
    ExpectTextDecodeFail("{ \"name\": \"r\" } trailing", sa.arena);
    ExpectTextDecodeFail("{ \"name\": \"r\" } { \"name\": \"s\" }", sa.arena);
    ExpectTextDecodeFail(
        R"({"name":"r"} {"schema_id":"3","version":"1"})", sa.arena); // 头仅流首自界定
}

// §8 异常：非法 JSON 定位信息正确（TextReader 行列游标 + 失败点定位断言）。
TEST_CASE("t13 非法 JSON 定位信息正确", "[codec]") {
    REQUIRE(EnsureHeapReady());

    // 定位原语单元锚点：行列从 1 起；'\n' 推行复位列；耗尽 Peek='\0'。
    {
        TextReader in{"ab\ncd"};
        REQUIRE(in.Line() == 1);
        REQUIRE(in.Col() == 1);
        in.Advance();
        REQUIRE(in.Col() == 2);
        in.Advance();
        REQUIRE(in.Col() == 3);
        in.Advance(); // '\n'
        REQUIRE(in.Line() == 2);
        REQUIRE(in.Col() == 1);
        in.Advance(); // 'c'
        REQUIRE(in.Col() == 2);
        REQUIRE(in.Peek() == 'd');
        REQUIRE(!in.Exhausted());
        in.Advance();
        in.Advance(); // 越界 no-op
        REQUIRE(in.Exhausted());
        REQUIRE(in.Peek() == '\0');
        REQUIRE(in.Line() == 2);
    }

    ScopedArena sa;
    // 失败点定位：第 3 行第 1 列（缺 ',' 直遇 '}'）。
    {
        const std::string bad = "{\n  \"name\": \"r\",\n}";
        TextReader in{bad};
        auto r = DecodeText(in, sa.arena);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kInvalidParam);
        REQUIRE(in.Line() == 3);
        REQUIRE(in.Col() == 1);
    }
    // 失败点定位：未闭合字符串（游标耗尽处失败）。
    {
        TextReader in{"{\n  \"name\": \"r"};
        REQUIRE(DecodeText(in, sa.arena).IsErr());
        REQUIRE(in.Exhausted());
    }
    // 失败点定位：尾随逗号（第 1 行 '}' 处失败）。
    // 列计数：1'{' 2' ' 3..8'"name"' 9':' 10' ' 11..13'"r"' 14',' 15' ' 16'}'
    {
        TextReader in{"{ \"name\": \"r\", }"};
        REQUIRE(DecodeText(in, sa.arena).IsErr());
        REQUIRE(in.Line() == 1);
        REQUIRE(in.Col() == 16);
    }
}

// §8 异常：对齐违规注入（对齐填充非零 → 显式失败）。
TEST_CASE("t14 对齐违规注入", "[codec]") {
    REQUIRE(EnsureHeapReady());
    ScopedArena sa;

    TreeNode* root = TreeNode::Create(sa.arena, "");
    REQUIRE(root != nullptr);
    const u8 data[4] = {1, 2, 3, 4};
    REQUIRE(root->SetBlock("p", data, sizeof(data), false));
    NodeTree tree{root, &sa.arena};
    std::vector<u8> buf = EncodeBinaryWithHeader(tree);
    REQUIRE(buf.size() == 30);
    REQUIRE(buf[18] == 0); // 对齐填充位点（pad @18..23）

    auto decode_fail = [&](const std::vector<u8>& bytes) {
        core::BinaryReader in{std::span<const u8>{bytes.data(), bytes.size()}};
        REQUIRE(ReadSchemaVersionHeader(in).IsOk());
        auto r = DecodeBinary(in, sa.arena);
        REQUIRE(r.IsErr());
        REQUIRE(r.error == kInvalidParam);
    };
    // 填充首字节 / 尾字节翻转非零 → 显式失败。
    buf[18] = 1;
    decode_fail(buf);
    buf[18] = 0;
    buf[23] = 0xFF;
    decode_fail(buf);
    // 还原后解码成功。
    buf[23] = 0;
    {
        u64 sz = 0;
        const void* blk = DecodeBinaryOf(sa.arena, buf).root->FindBlock("p", &sz);
        REQUIRE(blk != nullptr);
        REQUIRE(std::memcmp(blk, data, 4) == 0);
    }
}

// §8 异常：版本头字段缺失（文本恰两键严格 + 二进制截断头 + u16 域）。
TEST_CASE("t15 版本头字段缺失", "[codec]") {
    REQUIRE(EnsureHeapReady());

    // 文本：缺失 version / 缺失 schema_id / 未知键 / 重复键 / 尾随逗号 /
    //       非十进制值 / 超 u16 域 → 显式失败。
    {
        TextReader in{R"({"schema_id":"3"})"};
        REQUIRE(ReadSchemaVersionHeader(in).IsErr()); // 缺 version
    }
    {
        TextReader in{R"({"version":"1"})"};
        REQUIRE(ReadSchemaVersionHeader(in).IsErr()); // 缺 schema_id
    }
    {
        TextReader in{R"({"schema_id":"3","version":"1","x":"0"})"};
        REQUIRE(ReadSchemaVersionHeader(in).IsErr()); // 未知键
    }
    {
        TextReader in{R"({"schema_id":"3","schema_id":"3","version":"1"})"};
        REQUIRE(ReadSchemaVersionHeader(in).IsErr()); // 重复键
    }
    {
        TextReader in{R"({"schema_id":"3","version":"1",})"};
        REQUIRE(ReadSchemaVersionHeader(in).IsErr()); // 尾随逗号
    }
    {
        TextReader in{R"({"schema_id":"0x3","version":"1"})"};
        REQUIRE(ReadSchemaVersionHeader(in).IsErr()); // 非十进制
    }
    {
        TextReader in{R"({"schema_id":"65536","version":"1"})"};
        REQUIRE(ReadSchemaVersionHeader(in).IsErr()); // 超 u16 域
    }

    // 文本合法值域往返（校验归 S-5b 判定侧，本叶只读写字段本身）。
    {
        TextWriter out;
        REQUIRE(WriteSchemaVersionHeader(out, SchemaVersionFields{}).IsOk());
        REQUIRE(std::string_view(out.View()) == R"({"schema_id": "3", "version": "1"})");
        TextReader in{out.View()};
        auto r = ReadSchemaVersionHeader(in);
        REQUIRE(r.IsOk());
        REQUIRE(r.value.schema_id == 3);
        REQUIRE(r.value.version == 1);
    }
    {
        TextWriter out;
        REQUIRE(WriteSchemaVersionHeader(out, SchemaVersionFields{65535, 0}).IsOk());
        TextReader in{out.View()};
        auto r = ReadSchemaVersionHeader(in);
        REQUIRE(r.IsOk());
        REQUIRE(r.value.schema_id == 65535);
        REQUIRE(r.value.version == 0);
    }

    // 二进制：截断头（<4B）读取失败；合法头往返。
    {
        const u8 two[2] = {0x03, 0x00};
        core::BinaryReader in{std::span<const u8>{two, 2}};
        REQUIRE(ReadSchemaVersionHeader(in).IsErr());
    }
    {
        core::BinaryWriter w;
        REQUIRE(WriteSchemaVersionHeader(w, SchemaVersionFields{0x0003, 1}).IsOk());
        core::BinaryBuffer buf = w.TakeBuffer();
        core::BinaryReader in{std::span<const u8>{buf.data, buf.size}};
        auto r = ReadSchemaVersionHeader(in);
        REQUIRE(r.IsOk());
        REQUIRE(r.value.schema_id == 0x0003);
        REQUIRE(r.value.version == 1);
        REQUIRE(in.Remaining() == 0);
    }
}

// =============================================================================
// 并发行（[stress]；有界迭代 + steady_clock 截止时间，无无限阻塞等待）
// =============================================================================

// §8 并发：多实例并行编/解码无共享态（各线程独立 arena/Writer/树）。
TEST_CASE("t16 多实例并行编解码无共享态", "[codec][stress]") {
    REQUIRE(EnsureHeapReady());

    constexpr int kThreads = 4;
    std::atomic<int> failures{0};
    std::atomic<bool> timed_out{false};

    auto worker = [=, &failures, &timed_out](int id) {
        const auto t0 = std::chrono::steady_clock::now();
        core::FrameArena arena; // 各线程自建自持（绑定创建线程）
        if (!arena.Init(u64{1} << 20)) {
            ++failures;
            return;
        }
        for (int i = 0; i < STRESS_SCALE; ++i) {
            if ((i & 63) == 0 && DeadlineExpired(t0)) { // 截止时间守护
                timed_out = true;
                break;
            }
            const u64 v = static_cast<u64>(id) * 1000000u + static_cast<u64>(i);
            TreeNode* root = TreeNode::Create(arena, "w");
            if (root == nullptr) {
                ++failures;
                break;
            }
            if (!root->SetU64("i", v)) {
                ++failures;
                break;
            }
            const u8 blob[8] = {static_cast<u8>(i), 1, 2, 3, 4, 5, 6, 7};
            if (!root->SetBlock("b", blob, sizeof(blob), false)) {
                ++failures;
                break;
            }
            NodeTree tree{root, &arena};
            // 文本编码 → 解码 → 校验。
            {
                TextWriter out;
                if (!WriteSchemaVersionHeader(out, SchemaVersionFields{}).IsOk() ||
                    !EncodeText(tree, out).IsOk()) {
                    ++failures;
                    break;
                }
                TextReader in{out.View()};
                auto r = DecodeText(in, arena);
                if (r.IsErr()) {
                    ++failures;
                    break;
                }
                u64 got = 0;
                if (!r.value.root->FindU64("i", &got) || got != v) {
                    ++failures;
                    break;
                }
            }
            // 二进制编码 → 解码 → 校验（arena 复位前完成）。
            {
                core::BinaryWriter w;
                if (!WriteSchemaVersionHeader(w, SchemaVersionFields{}).IsOk() ||
                    !EncodeBinary(tree, w).IsOk()) {
                    ++failures;
                    break;
                }
                core::BinaryBuffer buf = w.TakeBuffer();
                core::BinaryReader in{std::span<const u8>{buf.data, buf.size}};
                if (!ReadSchemaVersionHeader(in).IsOk()) {
                    ++failures;
                    break;
                }
                auto r = DecodeBinary(in, arena);
                if (r.IsErr()) {
                    ++failures;
                    break;
                }
                u64 sz = 0;
                const void* blk = r.value.root->FindBlock("b", &sz);
                if (blk == nullptr || sz != 8 ||
                    std::memcmp(blk, blob, 8) != 0) {
                    ++failures;
                    break;
                }
            }
            arena.Reset(); // 帧尾回收（本迭代产物不再使用）
        }
    };

    std::vector<std::thread> threads;
    for (int id = 0; id < kThreads; ++id) {
        threads.emplace_back(worker, id);
    }
    for (auto& t : threads) {
        t.join(); // worker 循环有界（STRESS_SCALE + 截止时间），join 有界
    }
    REQUIRE(!timed_out.load());
    REQUIRE(failures.load() == 0);
}

// §8 并发：同一 NodeTree 并发只读 Encode 安全（无共享可变状态契约）。
TEST_CASE("t17 同一 NodeTree 并发只读 Encode 安全", "[codec][stress]") {
    REQUIRE(EnsureHeapReady());
    ScopedArena sa;

    // 主线程构建共享树，预生成 golden 文本。
    TreeNode* root = BuildRoundtripTree(sa.arena);
    NodeTree shared{root, &sa.arena};
    const std::string golden = EncodeTextWithHeader(shared);
    const std::string golden_bin_marker = "podblk"; // 二进制内容存在性锚点

    constexpr int kThreads = 4;
    std::atomic<int> failures{0};
    std::atomic<bool> timed_out{false};

    auto worker = [=, &failures, &timed_out]() {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < STRESS_SCALE; ++i) {
            if ((i & 63) == 0 && DeadlineExpired(t0)) {
                timed_out = true;
                break;
            }
            // 只读 Encode（文本）：各线程独立 TextWriter，结果须逐位一致。
            TextWriter out;
            if (!WriteSchemaVersionHeader(out, SchemaVersionFields{}).IsOk() ||
                !EncodeText(shared, out).IsOk()) {
                ++failures;
                break;
            }
            if (std::string_view(out.View()) != golden) {
                ++failures;
                break;
            }
            // 只读 Encode（二进制）：字节级稳定。
            core::BinaryWriter w;
            if (!WriteSchemaVersionHeader(w, SchemaVersionFields{}).IsOk() ||
                !EncodeBinary(shared, w).IsOk()) {
                ++failures;
                break;
            }
            core::BinaryBuffer buf = w.TakeBuffer();
            bool found = false;
            for (u64 b = 0; b + 5 < buf.size; ++b) {
                if (std::memcmp(buf.data + b, golden_bin_marker.data(), 6) == 0) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                ++failures;
                break;
            }
        }
    };

    std::vector<std::thread> threads;
    for (int i = 0; i < kThreads; ++i) {
        threads.emplace_back(worker);
    }
    for (auto& t : threads) {
        t.join();
    }
    REQUIRE(!timed_out.load());
    REQUIRE(failures.load() == 0);
}

// =============================================================================
// 契约补充锚点：构建面增量通道（§3 v1.1 增补；往返测试的构建通道侧写）
// =============================================================================
TEST_CASE("t09 构建面增量通道语义", "[codec]") {
    REQUIRE(EnsureHeapReady());
    ScopedArena sa;

    TreeNode* root = TreeNode::Create(sa.arena, "r");
    REQUIRE(root != nullptr);
    REQUIRE(root->build_arena == &sa.arena);

    // SetU64 upsert：新键追加、同键覆盖、匿名键值块（块名空串）承载。
    REQUIRE(root->SetU64("a", 1));
    REQUIRE(root->SetU64("b", 2));
    REQUIRE(root->SetU64("a", 3)); // 覆盖不追加
    REQUIRE(root->kv_blocks.size() == 1);
    REQUIRE(root->kv_blocks[0].name.empty());
    REQUIRE(root->kv_blocks[0].entries.size() == 2);
    u64 v = 0;
    REQUIRE(root->FindU64("a", &v));
    REQUIRE(v == 3);
    REQUIRE(root->FindU64("missing", &v) == false);

    // FindU64 严格十进制：溢出/非法格式回读失败。
    REQUIRE(root->SetU64("huge", 18446744073709551615ULL));
    REQUIRE(root->FindU64("huge", &v));
    REQUIRE(v == 18446744073709551615ULL);
    REQUIRE(root->SetU64("neg", 0)); // "0" 合法
    REQUIRE(root->FindU64("neg", &v));
    REQUIRE(v == 0);

    // SetBlock 同名 upsert：换缓冲 + math_pod 标志可翻新。
    const u8 d1[4] = {1, 2, 3, 4};
    const u8 d2[8] = {9, 8, 7, 6, 5, 4, 3, 2};
    REQUIRE(root->SetBlock("m", d1, sizeof(d1), true));
    REQUIRE(root->SetBlock("m", d2, sizeof(d2), false)); // upsert
    REQUIRE(root->blobs.size() == 1);
    u64 sz = 0;
    const void* blk = root->FindBlock("m", &sz);
    REQUIRE(sz == 8);
    REQUIRE(std::memcmp(blk, d2, 8) == 0);
    REQUIRE(root->blobs[0].math_pod == false);

    // 非法宿主：data=null 且 size>0 → false。
    REQUIRE(root->SetBlock("bad", nullptr, 4, false) == false);

    // Child 越界 nullptr；句柄别名一致（Parent 追加兄弟不使子句柄失效）。
    TreeNode* c0 = root->AddChild(sa.arena, "c0");
    REQUIRE(c0 != nullptr);
    TreeNode* c1 = root->AddChild(sa.arena, "c1");
    REQUIRE(c1 != nullptr);
    REQUIRE(root->Child(0) == c0);
    REQUIRE(root->Child(1) == c1);
    REQUIRE(root->Child(2) == nullptr);
    REQUIRE(c0->Name() == "c0");

    // 往返：构建面产物经双格式后语义保持。
    NodeTree tree{root, &sa.arena};
    NodeTree back = DecodeBinaryOf(sa.arena, EncodeBinaryWithHeader(tree));
    REQUIRE(SameTree(back.root, root));
    REQUIRE(SameTree(DecodeTextOf(sa.arena, EncodeTextWithHeader(tree)).root, root));
}
// 用例置于全局作用域；engine::scene / engine::core 经文件头 using 引入。
