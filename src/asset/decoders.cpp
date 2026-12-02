// =============================================================================
// Asset/decoders 叶（AS-6）：内置资源类型 loader 钩子实现体
// 详设路径：docs/asset/decoders_detailed_design.md（v1.0，冻结落卷 2026-11-29）
// 契约锚点：详设 §2（实现体登记面，签名对齐 asset_type_hooks.h LoaderHooks）/§3
// （零自有状态、一次性所有权移交）/§4（[IO] 解码/直通/失败时序）/§5（失败表：不
// 静默上抛原始上下文）/§6（性能预算）/§7（布局唯一定义点 = AS-9，本叶按 vCurrent
// 读取，不做布局定义与版本判定）。线程：全部实现体 [IO]（THR-R04）；零共享可变
// 状态（多 IO 线程并发安全）。内存：cpuBlob 唯一堆分配点（Tag=Asset，对齐 16）；
// 解析全程无临时堆分配（scratch=FrameArena 契约入口保留，单遍直拷无临时；stb 内部
// 分配经 Tag 绑定回调，见 loaders/ktex_stb_loader.cpp）。
// =============================================================================
#include "asset/decoders.hpp"

#include "decode_internal.hpp"

#include <cstring>

namespace engine::asset {

// FixedStr256（D-4：截断保留头部语义段，"原因在前"）。
void FixedStr256::Set(std::string_view text) noexcept {
    const core::u32 n = (text.size() > 255u) ? 255u : static_cast<core::u32>(text.size());
    if (n != 0) { std::memcpy(chars, text.data(), n); }
    size = n;
}

namespace {

// 运行时格式 vCurrent 布局常量（internal 解析镜像）。布局唯一定义点 = AS-9
// asset_formats.h（详设 §7）——本叶按 vCurrent 读取、不做布局定义与版本判定，集成
// 期以 asset_formats.h 对账；全部小端、字段连续无填充。输入版本保证：进叶前迁移链
// （AS-7）已完成，version 字段仅校验存在性。
// 头部字段布局（偏移=字节）：前 12B 公共段 = fourcc + schemaId + version；ktex：
//   [12]width [16]height [20]pixelFormat(0=R8G8B8A8) [24]mipCount [28]flags(bit0=
//   像素块已就绪) [32/40]core::u64 payloadOffset/payloadBytes，payload = mipCount ×
//   {core::u64 offset, core::u64 sizeBytes} 表（offset 相对表后像素区）+ 像素块（块序=mip 层级
//   序）→ 头 48B；kmesh：[12]vertexCount [16]vertexStride [20]indexCount
//   [24]indexFormat(0=core::u16,1=core::u32) [28]meshletMetaSize [32/40/48]core::u64 三段流 offset
//   → 头 56B；kmat/kanim：[12]core::u32 count [16]core::u32 reserved [24/32]core::u64 块 off/bytes → 头 40B。
constexpr core::u32 kSchemaKtex = 0x00020001u, kFourccKtex = 0x5845544Bu;   // 'KTEX'
constexpr core::u32 kSchemaKmesh = 0x00020002u, kFourccKmesh = 0x53454D4Bu; // 'KMES'
constexpr core::u32 kSchemaKmat = 0x00020003u, kFourccKmat = 0x54414D4Bu;   // 'KMAT'
constexpr core::u32 kSchemaKanim = 0x00020004u, kFourccKanim = 0x494E414Bu; // 'KANI'
constexpr core::u32 kKtexHeaderBytes = 48u, kKtexFlagPixelsReady = 1u << 0;
constexpr core::u32 kKmeshHeaderBytes = 56u, kKmeshIndexFormatU32 = 1u;
constexpr core::u32 kSimpleHeaderBytes = 40u;

// 越界拒绝统一出口（原始上下文不静默，详设 §5：截断 → 失败上抛，不猜测补齐）。
DecodeResult FailRange(const char* what, const char* seg, core::u64 off, core::u64 bytes, core::u64 blobBytes) noexcept {
    return detail::MakeFail("%s: %s越界（off=%llu bytes=%llu blob=%llu）", what, seg,
                            detail::Ull(off), detail::Ull(bytes), detail::Ull(blobBytes));
}

// 公共头解析（前 12B = fourcc + schemaId + version；version 仅校验存在性，§7）。
// 成功返回 true 并置 *body = 公共段之后基址；失败装载 fail（API-R04 不静默）。
bool ParseCommonHeader(const DecodeContext& ctx, core::u32 expectMagic, core::u32 expectSchema,
                       const char* what, core::u32 headerBytes, const core::u8** body,
                       DecodeResult& fail) noexcept {
    if (ctx.blob.size() < headerBytes) {
        fail = detail::MakeFail("%s: 头部不足（blob=%llu < %u 字节）", what,
                                detail::Ull(ctx.blob.size()), headerBytes);
        return false;
    }
    const core::u8* p = ctx.blob.data();
    if (detail::ReadU32(p) != expectMagic || detail::ReadU32(p + 4) != expectSchema) {
        fail = detail::MakeFail("%s: 魔法数不匹配（magic=%#010x schemaId=%#010x）", what,
                                detail::ReadU32(p), detail::ReadU32(p + 4));
        return false;
    }
    *body = p;
    return true;
}

// .ktex 直通分支（像素块已就绪格式：mip 表校验 + 重定基重排拷贝，O(元数据)）。语义
// 联动详设 §2.2/§9 D-1：跳过 stb 解码主体；产物 = 统一头 + 重定基 mip 表 + 像素块
// 序拷贝（多 mip 层级块序保持，详设 §8 边界用例）。
DecodeResult DecodeKtexPassthrough(const DecodeContext& ctx, core::u32 width, core::u32 height,
                                   core::u32 pixelFormat, core::u32 mipCount, core::u64 payloadOffset,
                                   core::u64 payloadBytes) noexcept {
    if (mipCount == 0) { return detail::MakeFail("ktex: 直通分支 mipCount=0 非法"); }
    const core::u64 blobBytes = static_cast<core::u64>(ctx.blob.size());
    const core::u64 tableBytes = static_cast<core::u64>(mipCount) * 16u;
    if (payloadOffset > blobBytes || payloadBytes > blobBytes - payloadOffset ||
        payloadBytes < tableBytes) {
        return FailRange("ktex", "payload 区", payloadOffset, payloadBytes, blobBytes);
    }
    const core::u64 pixelAvail = payloadBytes - tableBytes;
    const core::u8* table = ctx.blob.data() + payloadOffset;
    core::u64 totalBytes = 0;
    for (core::u32 i = 0; i < mipCount; ++i) {
        const core::u64 off = detail::ReadU64(table + static_cast<core::u64>(i) * 16u);
        const core::u64 sz = detail::ReadU64(table + static_cast<core::u64>(i) * 16u + 8u);
        if (off > pixelAvail || sz > pixelAvail - off) { // mip 元数据越界读拒绝（§8）
            return detail::MakeFail("ktex: mip[%u] 元数据越界（off=%llu size=%llu avail=%llu）", i,
                                    detail::Ull(off), detail::Ull(sz), detail::Ull(pixelAvail));
        }
        totalBytes += sz;
    }
    const core::u64 headerBytes = 16u + tableBytes;
    core::OwnedBuffer out = detail::AllocAssetBuffer(headerBytes + totalBytes);
    if (out.data == nullptr) {
        return detail::MakeFail("ktex: cpuBlob 分配失败（%llu 字节；容量不足归入解码失败）",
                                detail::Ull(headerBytes + totalBytes));
    }
    detail::WriteU32(out.data, width); detail::WriteU32(out.data + 4, height);
    detail::WriteU32(out.data + 8, pixelFormat); detail::WriteU32(out.data + 12, mipCount);
    core::u8* pixels = out.data + headerBytes;
    core::u64 run = 0;
    for (core::u32 i = 0; i < mipCount; ++i) {
        const core::u64 off = detail::ReadU64(table + static_cast<core::u64>(i) * 16u);
        const core::u64 sz = detail::ReadU64(table + static_cast<core::u64>(i) * 16u + 8u);
        detail::WriteU64(out.data + 16u + static_cast<core::u64>(i) * 16u, run); // 重定基偏移
        detail::WriteU64(out.data + 16u + static_cast<core::u64>(i) * 16u + 8u, sz);
        if (sz != 0) { std::memcpy(pixels + run, table + tableBytes + off, sz); } // 块序保持
        run += sz;
    }
    return DecodeResult{.cpuBlob = std::move(out)}; // 所有权一次性移交调用方（详设 §3）
}

// .kmat/.kanim v1 基础解析位共用体：计数 + 单块校验 + 透传（详设 §1.2）。
DecodeResult DecodeSimpleBlock(const DecodeContext& ctx, core::u32 expectMagic,
                               core::u32 expectSchema, const char* what) noexcept {
    const core::u8* p = nullptr;
    DecodeResult fail;
    if (!ParseCommonHeader(ctx, expectMagic, expectSchema, what, kSimpleHeaderBytes, &p, fail)) {
        return fail;
    }
    const core::u32 count = detail::ReadU32(p + 12);
    const core::u64 off = detail::ReadU64(p + 24);
    const core::u64 bytes = detail::ReadU64(p + 32);
    const core::u64 blobBytes = static_cast<core::u64>(ctx.blob.size());
    if (off > blobBytes || bytes > blobBytes - off) {
        return FailRange(what, "数据块", off, bytes, blobBytes);
    }
    const core::u64 headerBytes = 12u;
    core::OwnedBuffer out = detail::AllocAssetBuffer(headerBytes + bytes);
    if (out.data == nullptr) {
        return detail::MakeFail("%s: cpuBlob 分配失败（%llu 字节）", what, detail::Ull(headerBytes + bytes));
    }
    detail::WriteU32(out.data, count);
    detail::WriteU64(out.data + 4, bytes);
    if (bytes != 0) { std::memcpy(out.data + headerBytes, ctx.blob.data() + off, bytes); } // v1 透传
    return DecodeResult{.cpuBlob = std::move(out)}; // 所有权一次性移交调用方（详设 §3）
}

} // namespace

// .ktex（0x0002_0001）：stb 解码路径 + 直通双分支（D-1 倾向 A：单钩子按 flags 分支）。
DecodeResult DecodeKtexImpl(const DecodeContext& ctx) noexcept {
    const core::u8* p = nullptr;
    DecodeResult fail;
    if (!ParseCommonHeader(ctx, kFourccKtex, kSchemaKtex, "ktex", kKtexHeaderBytes, &p, fail)) {
        return fail;
    }
    const core::u32 width = detail::ReadU32(p + 12), height = detail::ReadU32(p + 16);
    const core::u32 pixelFormat = detail::ReadU32(p + 20), mipCount = detail::ReadU32(p + 24);
    const core::u32 texFlags = detail::ReadU32(p + 28);
    const core::u64 payloadOffset = detail::ReadU64(p + 32), payloadBytes = detail::ReadU64(p + 40);
    if ((texFlags & kKtexFlagPixelsReady) != 0) {
        // 像素块已就绪格式：直通分支（跳过 stb 解码，仅元数据整理，详设 §6 <50µs）
        return DecodeKtexPassthrough(ctx, width, height, pixelFormat, mipCount,
                                     payloadOffset, payloadBytes);
    }
    if (ctx.flags.Has(LoadFlags::kNoDecompressFallback)) {
        return detail::MakeFail("ktex: NoDecompressFallback 命中但像素块非就绪格式（texFlags=%#010x），"
                                "解码回退按位面禁用（联动详设 §2.2）", texFlags);
    }
    const core::u64 blobBytes = static_cast<core::u64>(ctx.blob.size());
    if (payloadOffset > blobBytes || payloadBytes > blobBytes - payloadOffset) {
        return FailRange("ktex", "payload 区", payloadOffset, payloadBytes, blobBytes);
    }
    // 解码分支：stb 路径（封装层落 src/asset/loaders/，DEP-R08 唯一落点）
    return detail::DecodeKtexStbImage(
        ctx.blob.subspan(static_cast<std::size_t>(payloadOffset), static_cast<std::size_t>(payloadBytes)),
        width, height);
}

// .kmesh（0x0002_0002）：顶点/索引流抽取，O(顶点+索引数) 单遍无重排序（导入期已定序
// AS-10 幂等红线）；meshlet 元数据预留段透传不解析（D-5 倾向 A）。
DecodeResult DecodeKmeshImpl(const DecodeContext& ctx) noexcept {
    const core::u8* p = nullptr;
    DecodeResult fail;
    if (!ParseCommonHeader(ctx, kFourccKmesh, kSchemaKmesh, "kmesh", kKmeshHeaderBytes, &p, fail)) {
        return fail;
    }
    const core::u32 vertexCount = detail::ReadU32(p + 12), vertexStride = detail::ReadU32(p + 16);
    const core::u32 indexCount = detail::ReadU32(p + 20), indexFormat = detail::ReadU32(p + 24);
    const core::u32 meshletMetaSize = detail::ReadU32(p + 28);
    const core::u64 vertexOff = detail::ReadU64(p + 32), indexOff = detail::ReadU64(p + 40);
    const core::u64 meshletOff = detail::ReadU64(p + 48);
    if (indexFormat > kKmeshIndexFormatU32) { // 索引格式值域拒绝
        return detail::MakeFail("kmesh: 索引格式非法（indexFormat=%u，值域 {0=core::u16,1=core::u32}）", indexFormat);
    }
    if (vertexCount != 0 && vertexStride == 0) { // 步长非法拒绝
        return detail::MakeFail("kmesh: 顶点步长非法（vertexCount=%u 且 vertexStride=0）", vertexCount);
    }
    const core::u64 vertexBytes = static_cast<core::u64>(vertexCount) * vertexStride;
    const core::u64 indexBytes = static_cast<core::u64>(indexCount) * (indexFormat == kKmeshIndexFormatU32 ? 4u : 2u);
    const core::u64 meshletBytes = meshletMetaSize;
    const core::u64 blobBytes = static_cast<core::u64>(ctx.blob.size());
    // 三段流各自越界拒绝（截断网格流 → 失败上抛，不猜测补齐，详设 §5）
    if (vertexOff > blobBytes || vertexBytes > blobBytes - vertexOff) {
        return FailRange("kmesh", "顶点流", vertexOff, vertexBytes, blobBytes);
    }
    if (indexOff > blobBytes || indexBytes > blobBytes - indexOff) {
        return FailRange("kmesh", "索引流", indexOff, indexBytes, blobBytes);
    }
    if (meshletOff > blobBytes || meshletBytes > blobBytes - meshletOff) {
        return FailRange("kmesh", "meshlet 预留段", meshletOff, meshletBytes, blobBytes);
    }
    // 产物 = 头（4×core::u32 + 3×core::u64 = 40B）+ 顶点流 + 索引流 + meshlet 预留段（透传字节一致）
    const core::u64 headerBytes = 16u + 24u;
    const core::u64 outBytes = headerBytes + vertexBytes + indexBytes + meshletBytes;
    core::OwnedBuffer out = detail::AllocAssetBuffer(outBytes);
    if (out.data == nullptr) {
        return detail::MakeFail("kmesh: cpuBlob 分配失败（%llu 字节；容量不足归入解码失败）",
                                detail::Ull(outBytes));
    }
    detail::WriteU32(out.data, vertexCount); detail::WriteU32(out.data + 4, vertexStride);
    detail::WriteU32(out.data + 8, indexCount); detail::WriteU32(out.data + 12, indexFormat);
    detail::WriteU64(out.data + 16, vertexBytes); detail::WriteU64(out.data + 24, indexBytes);
    detail::WriteU64(out.data + 32, meshletBytes);
    core::u8* w = out.data + headerBytes;
    std::memcpy(w, ctx.blob.data() + vertexOff, vertexBytes);
    std::memcpy(w + vertexBytes, ctx.blob.data() + indexOff, indexBytes);
    std::memcpy(w + vertexBytes + indexBytes, ctx.blob.data() + meshletOff, meshletBytes);
    return DecodeResult{.cpuBlob = std::move(out)}; // 所有权一次性移交调用方（详设 §3）
}

// .kmat（0x0002_0003）：材质参数块装载（v1 基础解析位）。
DecodeResult DecodeKmatImpl(const DecodeContext& ctx) noexcept {
    return DecodeSimpleBlock(ctx, kFourccKmat, kSchemaKmat, "kmat");
}

// .kanim（0x0002_0004）：关键轨道装载（v1 基础解析位）。
DecodeResult DecodeKanimImpl(const DecodeContext& ctx) noexcept {
    return DecodeSimpleBlock(ctx, kFourccKanim, kSchemaKanim, "kanim");
}

} // namespace engine::asset
