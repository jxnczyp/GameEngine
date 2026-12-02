// =============================================================================
// Asset/decoders 叶（AS-6）：内置资源类型 loader 钩子实现体（登记面）
// 详设路径：docs/asset/decoders_detailed_design.md（v1.0，评审通过+冻结落卷
//           2026-11-29 批次 3，含仲裁 W-A1/W-A2 与勘误注记 D-3 口径）
// 契约锚点：asset 模块详设 §2.3（loader Hook 契约）/§3.2 解码段/§5 解码失败行/§6 解码
//           吞吐/§8 合规行（stb 目录扫描）；rules/engine_rules.yaml（THR-R01 [IO]
//           标注 / THR-R04 IO 线程禁触 ECS/Renderer / MEM-R01 MemTag=Asset /
//           API-R04 失败不静默 / DEP-R08 stb 仅 src/asset/loaders/）。
// 签名对齐：模块级契约头 asset_type_hooks.h LoaderHooks 函数指针集（v1-evolving）；本叶
//           零对外签名定义权——本头为 AS-11 注册桥接消费的实现体登记面，DecodeContext/
//           DecodeResult 布局 = internal（随契约头演进对齐）。
// 上游依赖（DAG 合法边内）：Core（base_types：core::u8/core::u32/ErrorCode/MemTag；memory：
//           MemAlloc/FrameArena；platform：OwnedBuffer）；asset 模块内零出边（纯被调用
//           叶——仅经 Hook 指针被 AS-3 管线 [IO] 解码调度点调用）；asset_guid.h/
//           asset_formats.h 等模块级契约头不 include（输入由 AS-3 供入）。
// 线程：全部实现体 [IO]（THR-R04：产物 CPU 块经 AS-3 MPSC 装配消息交主线程）；零自有
//       状态、零共享可变态——多 IO 线程并发调用同一实现体安全（纯函数式）。
// 所有权：DecodeResult.cpuBlob 归调用方（AS-3 移交 Record 一次性所有权链，本叶不留存）；
//         输入 blob 只读借用（仅调用期有效，返回后禁解引用）；scratch FrameArena 由
//         AS-3 提供（禁跨任务持有其指针）。
// =============================================================================
#pragma once

#include "core/base_types.hpp"
#include "core/memory.hpp"
#include "core/platform.hpp"

#include <span>
#include <string_view>

namespace engine::asset {

// LoadFlags（语义联动 asset 模块详设 §2.2；位面 v1-evolving 只增）。
struct LoadFlags {
    core::u32 bits = 0;

    // 像素块已就绪格式跳过解码分支的调用方位面（ktex 直通路径联动，D-1 倾向 A）。
    static constexpr core::u32 kNoDecompressFallback = 1u << 0;

    [[nodiscard]] bool Has(core::u32 mask) const noexcept { return (bits & mask) == mask; }
};

// 错误上下文承载（详设 §9 D-4：对齐 FailureInfo，256 截断，保留头部语义段"原因在前"）。
struct FixedStr256 {
    char chars[256] = {};
    core::u32 size = 0;

    // [Any] 截断保留头部语义段；noexcept（免异常面，API-R04）。
    void Set(std::string_view text) noexcept;
    [[nodiscard]] std::string_view View() const noexcept { return std::string_view(chars, size); }
    [[nodiscard]] bool IsEmpty() const noexcept { return size == 0; }
    void Clear() noexcept { size = 0; chars[0] = '\0'; }
};

// DecodeContext（字段面对齐 asset_type_hooks.h v1-evolving；布局 internal）。
struct DecodeContext {
    std::span<const core::u8> blob;            // 只读借用：调用期内有效，返回后禁解引用
    LoadFlags flags;                     // AS-3 供入（NoDecompressFallback 分支位）
    core::FrameArena* scratch = nullptr; // AS-3 提供（帧/任务生命周期，禁跨任务持有）
};

// DecodeResult（详设 §2；布局 internal）：成功 = cpuBlob 必填 + errorCtx 空；
// 失败 = cpuBlob 空 + errorCtx 必填（API-R04 失败不静默——原始错误上下文产出，
// DecodeFailed 编号落账归 AS-11，本叶不私增编号）。
struct DecodeResult {
    core::OwnedBuffer cpuBlob; // Tag=Asset；成功时一次性移交调用方，失败时空
    FixedStr256 errorCtx;      // 原始错误上下文（失败必填，D-4 截断规则）
};

// 内置 loader 钩子实现体（签名对齐 asset_type_hooks.h LoaderHooks）：全部 [IO]
// 线程专用（THR-R04）、无内部共享可变状态（多 IO 线程并发安全）、失败 = errorCtx
// 原始上下文上抛（不静默返回空对象，详设 §5）。函数名 Impl 后缀对齐详设 §2 登记
// 面命名（API-R02 扫描模式为 "Impl*" 前缀，本命名不触禁）。

// [IO] .ktex（0x0002_0001）：stb 路纹理解码路径；flags 命中 NoDecompressFallback
// 且像素块已就绪格式时走直通分支（跳过 stb 解码，仅元数据整理，<50µs 详设 §6）。
// 吞吐预算 ≥300MB/s/线程（M4 验收）。
[[nodiscard]] DecodeResult DecodeKtexImpl(const DecodeContext& ctx) noexcept;

// [IO] .kmesh（0x0002_0002）：顶点/索引流抽取（O(顶点+索引数) 单遍、无重排序——
// 导入期已定序）；meshlet 元数据预留段透传不解析（§9 D-5 倾向 A）。
[[nodiscard]] DecodeResult DecodeKmeshImpl(const DecodeContext& ctx) noexcept;

// [IO] .kmat（0x0002_0003）：材质参数块装载（v1 基础解析位；解码体扩展随资源类型
// 在本叶增补实现文件，不新增叶子，详设 §1.2）。
[[nodiscard]] DecodeResult DecodeKmatImpl(const DecodeContext& ctx) noexcept;

// [IO] .kanim（0x0002_0004）：关键轨道装载（v1 基础解析位）。
[[nodiscard]] DecodeResult DecodeKanimImpl(const DecodeContext& ctx) noexcept;

} // namespace engine::asset
