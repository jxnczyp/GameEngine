// =============================================================================
// Asset/decoders 叶 · stb 封装编译单元
// DEP-R08（机读白名单）：stb include 仅限 src/asset/loaders/ ——本文件为运行时面
// 唯一 stb 落点；tinygltf 不在本叶（源解析仅 AS-10 导入侧，详设头部勘误注记 D-3）。
// stb 内部分配经自定义内存回调强制绑定 MemTag=Asset（MEM-R01，详设 §3/§5 违规扫描项
// 承接）；对齐契约 = 16（MemAlloc 契约）。线程：[IO]（stb 调用无跨调用可变态，多 IO
// 线程并发安全，详设 §8 并发用例）。文件 IO：STBI_NO_STDIO（本叶禁文件 IO，详设 §1.4）。
// =============================================================================
#define STBI_NO_STDIO          // 禁 stdio 路径（详设 §1.4）
#define STBI_FAILURE_USERMSG   // 失败原因可读化（API-R04 原始错误上下文）
#define STBI_MALLOC(sz) ::engine::asset::detail::StbAlloc(sz)
#define STBI_REALLOC_SIZED(p, oldsz, newsz) ::engine::asset::detail::StbRealloc(p, oldsz, newsz)
#define STBI_FREE(p) ::engine::asset::detail::StbFree(p)

#include "../decode_internal.hpp"
// 第三方 amalgamated 头（投放落点 = 本目录，DEP-R08 白名单内）
#define STB_IMAGE_IMPLEMENTATION // 实现定义单编译单元
#include "stb_image.h"

#include <cstring>

namespace engine::asset::detail {

// stb 自定义内存回调（decode_internal.hpp 声明面；Tag 记账无旁路，MEM-R01）。
void* StbAlloc(std::size_t bytes) noexcept {
    if (bytes == 0) {
        return nullptr;
    }
    return core::MemAlloc(static_cast<core::u64>(bytes), 16, core::MemTag::Asset);
}

void* StbRealloc(void* ptr, std::size_t oldBytes, std::size_t newBytes) noexcept {
    void* fresh = StbAlloc(newBytes);
    if (fresh != nullptr && ptr != nullptr) {
        const std::size_t moveBytes = (oldBytes < newBytes) ? oldBytes : newBytes;
        if (moveBytes != 0) {
            std::memcpy(fresh, ptr, moveBytes);
        }
    }
    StbFree(ptr);
    return fresh;
}

void StbFree(void* ptr) noexcept {
    core::MemFree(ptr); // nullptr 为合法 no-op（memory 叶契约）
}

// .ktex 解码分支主体：stb 编码图像 → R8G8B8A8 统一产物布局 = core::u32 width/height/
// pixelFormat/mipCount + 1 mip 表项 {core::u64 offset, core::u64 size} + 像素区（pixelFormat
// 值 0 = R8G8B8A8；解码分支固定产单 mip，直通分支 mip 表由 decoders.cpp 整理）。
DecodeResult DecodeKtexStbImage(std::span<const core::u8> encoded, core::u32 expectWidth,
                                core::u32 expectHeight) noexcept {
    if (encoded.size() > static_cast<std::size_t>(2147483647)) { // stb 入参为 int
        return MakeFail("ktex: 编码块超界（%llu 字节 > int 上限，stb 入参面）", Ull(encoded.size()));
    }
    int w = 0, h = 0, comp = 0;
    stbi_uc* pixels = stbi_load_from_memory(encoded.data(), static_cast<int>(encoded.size()),
                                            &w, &h, &comp, 4); // 4 = RGBA8
    if (pixels == nullptr) {
        // 原始 stb 错误上下文透传（API-R04 不静默，开发构建附加日志由 AS-11 侧补充）
        return MakeFail("ktex: stb 解码失败（%s；编码块 %llu 字节）", stbi_failure_reason(),
                        Ull(encoded.size()));
    }
    if ((expectWidth != 0u && static_cast<core::u32>(w) != expectWidth) ||
        (expectHeight != 0u && static_cast<core::u32>(h) != expectHeight)) {
        stbi_image_free(pixels);
        return MakeFail("ktex: 解码尺寸与元数据不符（dec=%dx%d expect=%ux%u）", w, h,
                        expectWidth, expectHeight);
    }
    const core::u64 pixelBytes = static_cast<core::u64>(w) * static_cast<core::u64>(h) * 4u;
    constexpr core::u64 kOutHeaderBytes = 32u; // 统一头 16B + 1 mip 表项 16B
    core::OwnedBuffer out = AllocAssetBuffer(kOutHeaderBytes + pixelBytes);
    if (out.data == nullptr) {
        stbi_image_free(pixels);
        // 资源不足归入解码失败上抛（详设 §5），不做降分辨率静默解码
        return MakeFail("ktex: cpuBlob 分配失败（%llu 字节）", Ull(kOutHeaderBytes + pixelBytes));
    }
    WriteU32(out.data, static_cast<core::u32>(w));
    WriteU32(out.data + 4, static_cast<core::u32>(h));
    WriteU32(out.data + 8, 0u);  // pixelFormat = R8G8B8A8（ktex 值域 0）
    WriteU32(out.data + 12, 1u); // 解码分支固定产单 mip
    WriteU64(out.data + 16, 0u); // mip0 重定基偏移（相对像素区基址）
    WriteU64(out.data + 24, pixelBytes);
    std::memcpy(out.data + kOutHeaderBytes, pixels, pixelBytes);
    stbi_image_free(pixels); // stb 内部块经 Tag 绑定回调归还（MEM-R01 守恒）
    DecodeResult r;
    r.cpuBlob = std::move(out); // 所有权一次性移交调用方（详设 §3）
    return r;
}

} // namespace engine::asset::detail
