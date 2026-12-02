// =============================================================================
// Asset/decoders 叶 internal 共享件（非公共头——src/ 实现细节头，DEP-R12 口径：
// include/ 公共头禁引 src/ 下头文件；本头仅被 src/asset/ 内编译单元 include）
// 承载：小端字段读写原语、失败上下文构造（API-R04/D-4）、Tag=Asset 分配原语、stb
// 封装层入口声明（实现落 src/asset/loaders/——DEP-R08 唯一 stb 落点）
// =============================================================================
#pragma once

#include "asset/decoders.hpp"

#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <span>

namespace engine::asset::detail {

// 小端字段读写（运行时格式小端、字段连续无填充；逐字段 memcpy 禁整体 cast，MEM-R08；
// LE 主机为引擎 v1 目标基线 arm64/x64，大端不在支持面）。
[[nodiscard]] inline core::u32 ReadU32(const core::u8* p) noexcept {
    core::u32 v; std::memcpy(&v, p, 4); return v;
}
[[nodiscard]] inline core::u64 ReadU64(const core::u8* p) noexcept {
    core::u64 v; std::memcpy(&v, p, 8); return v;
}
inline void WriteU32(core::u8* p, core::u32 v) noexcept { std::memcpy(p, &v, 4); }
inline void WriteU64(core::u8* p, core::u64 v) noexcept { std::memcpy(p, &v, 8); }

// %llu 形参适配（core::u64 → unsigned long long，MakeFail 实参降噪用）。
[[nodiscard]] inline unsigned long long Ull(core::u64 v) noexcept { return static_cast<unsigned long long>(v); }

// 失败上下文构造（API-R04 不静默；D-4 截断=保留头部语义段"原因在前"）。noexcept
// 面内禁异常路径：std::vsnprintf 免 std::format 异常面；格式化失败兜底保留原因标签
// （上下文永不静默为空）。
[[nodiscard]] inline DecodeResult MakeFail(const char* fmt, ...) noexcept {
    DecodeResult r;
    va_list args;
    va_start(args, fmt);
    const int n = std::vsnprintf(r.errorCtx.chars, sizeof(r.errorCtx.chars), fmt, args);
    va_end(args);
    if (n > 0) {
        r.errorCtx.size = (n > 255) ? 255u : static_cast<core::u32>(n);
    } else {
        r.errorCtx.Set(fmt);
    }
    return r;
}

// cpuBlob 分配原语（MEM-R01：Tag=Asset 强制；对齐契约=16）。bytes==0 → 空块合法
// （0 索引网格等极小样本）；失败 data=nullptr（不抛不 panic，资源不足归入解码失败上抛，
// 详设 §5——不做降分辨率静默解码）。
[[nodiscard]] inline core::OwnedBuffer AllocAssetBuffer(core::u64 bytes) noexcept {
    core::OwnedBuffer b;
    if (bytes == 0) {
        return b;
    }
    b.data = static_cast<core::u8*>(core::MemAlloc(bytes, 16, core::MemTag::Asset));
    if (b.data != nullptr) {
        b.size = bytes;
        b.tag = core::MemTag::Asset;
    }
    return b;
}

// stb 封装层入口（实现落 src/asset/loaders/ktex_stb_loader.cpp——DEP-R08 stb include
// 唯一白名单落点）。[IO] stb 编码图像 → R8G8B8A8 解码产物（统一 ktex 产物布局：头+mip
// 表+像素区）；expectWidth/expectHeight 非零时与解码结果核对（不符 = 失败上抛原始上下文）。
[[nodiscard]] DecodeResult DecodeKtexStbImage(std::span<const core::u8> encoded,
                                              core::u32 expectWidth, core::u32 expectHeight) noexcept;

// stb 自定义内存回调声明（绑定 MemTag=Asset，MEM-R01 违规扫描项承接）——必须先于
// stb_image.h include 可见（STBI_MALLOC/REALLOC_SIZED/FREE 宏展开引用）。
void* StbAlloc(std::size_t bytes) noexcept;
void* StbRealloc(void* ptr, std::size_t oldBytes, std::size_t newBytes) noexcept;
void StbFree(void* ptr) noexcept;

} // namespace engine::asset::detail
