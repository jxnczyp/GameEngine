// =============================================================================
// Asset/asset·persistence 叶（AS-9 序列化/清单/块索引持久化面）：公共契约头
// 详设路径：docs/asset/persistence_detailed_design.md（v1.1，评审通过+冻结落卷
//           2026-11-29 批次 3；W-2/W-A2 决议已回填终态，归档
//           docs/arbitration_records/BATCH3-WA-EDGZ-20261129.md）
// 契约锚点：asset 模块详设 §7 全部（schemaId 0x0002 子格式表/版本兼容/GUID 稳定性）/
//           §2.2 LoadChunked 注记（块索引归本面——ST-ARB-4 增补落点）/
//           §4.1 GUID 注册表扫描两形态（Dev/Shipping 切换位）/ §8 GUID 行；
//           宪法 ASSET-R01（引用一律 Guid 文本）/ MEM-R01（MemTag=Asset）/
//           THR-R04（[IO] 读面）/ A-ARB-1（打包格式切换位在本叶内部，接口面零改动）
// 上游依赖（DAG 合法边内）：asset/asset.h（Guid 唯一承载——include 承接，ODR 纪律）/
//           asset/guid.hpp（AS-1 文本往返/内容哈希生成）/ core/base_types /
//           core/platform（FileSystem 阻塞原语/OwnedBuffer/Paths）；
//           零 Renderer/ECS/Scene/Physics/Editor/RAHI 符号（详设 §1.4 禁令）。
// 线程：全部读写面 [IO]（THR-R04，含 Init 扫描路径与只读索引面）；ManifestHandle
//       开启后不可变 → 多 IO 线程并发 Resolve/Read 安全（详设 §2 只读共享）；
//       写面（WriteGuidMeta）仅导入期/开发期工具单线程（DEBUG 并发拒绝断言，§8）。
// 所有权：ManifestState 归本叶（Init→Shutdown 生命周期，CloseManifest 编排销毁，
//       详设 §4 销毁行）；ReadAssetBlob/ReadBlock 产出 OwnedBuffer（Tag=Asset）
//       一次性移交调用方（内部指针禁止跨移交点缓存，详设 §3）；GuidIndex 移交后
//       本叶零留存。驻留/映射内存只读借用，禁止写穿透（§3）。
// 【承载偏差登记（编码期具象化，逐条登记于交付报告，非契约语义变更）】
//   D1 schema 布局承载落位：详设 §2 命名 asset_formats.h 为模块级契约头（schema
//      布局唯一来源）——本冻结批次按派发产物布局物理承载于本头；AS-7/AS-10 消费方
//      include "asset/persistence.hpp"；独立 asset_formats.h 拆分待主会话裁决。
//   D2 kErrorAssetCorruptData = 0x0005'000A 为申请记法（不占号——编号分配权在
//      Core §7 错误码登记表/guardian 闸门；W-2 NotChunked 先例同口径）：
//      checksum/校验位失败行在 0x0005 段既有码 0001~0009 中无适用语义。
//   D3 ManifestHandle 承载 = 清单全量驻留解析态（非文件映射：platform 冻结面无
//      映射原语，OS 直调违反 DEP-R03；读面经 FileSystem 整文件阻塞原语）。
//   D4 BlockEntry.asset 字段具象化增补（字段只增，本叶签名 v1-evolving/internal）：
//      散文件形态（A-ARB-1 默认表述）下 ReadBlock 需按块所属资产定位文件；
//      容器形态切换时 offset 语义改包内偏移，本字段保留（接口面零改动）。
//   D5 BlockTable = Manifest 驻留块表只读视图（PS-2 方案 A 全量驻留——详设 §3
//      「FrameArena/按 ticket 生命周期」表述按 PS-2 权衡登记收敛为视图借用，
//      生命周期 = ManifestHandle）。
//   D6 ReadBlock/ReadAssetBlob 读盘 = FileSystem 整文件阻塞原语（platform 冻结面
//      无偏移读原语；块切片在内存完成；吞吐优化待 platform 增补后内部切换，
//      接口面/调用方零改动——A-ARB-1 切换位同纪律）。
// =============================================================================
#pragma once

#include "asset/guid.hpp"
#include "core/base_types.hpp"
#include "core/platform.hpp"

#include <span>
#include <string_view>

namespace engine::asset {

// ---- schemaId 子格式登记表 + vCurrent 常量（详设 §7 逐字；顶层 0x0002 = Core §7
//      权威，本叶禁改）-------------------------------------------------------------
inline constexpr core::u32 kKtexSchemaId = 0x0002'0001, kKtexVersionCurrent = 1;         // .ktex
inline constexpr core::u32 kKmeshSchemaId = 0x0002'0002, kKmeshVersionCurrent = 1;       // .kmesh
inline constexpr core::u32 kKmatSchemaId = 0x0002'0003, kKmatVersionCurrent = 1;         // .kmat
inline constexpr core::u32 kKanimSchemaId = 0x0002'0004, kKanimVersionCurrent = 1;       // .kanim
inline constexpr core::u32 kManifestSchemaId = 0x0002'0100, kManifestVersionCurrent = 1; // 资源清单（发布包索引）

// ---- 错误码（镜像常量；权威值序 = Core §7 分段登记表；scene_errors.h 唯一定义点
//      模式先例——AS-11 asset_errors.h 落位后本组降级为 include 承接引用面，禁止
//      两处真值；错误码零私增——NotChunked 为 W-A2 决议 A 已落定占用）----
inline constexpr core::ErrorCode kErrorAssetNotFound = 0x0005'0001;        // Guid 未登记
inline constexpr core::ErrorCode kErrorAssetVersionMismatch = 0x0005'0003; // 清单版本不支持
inline constexpr core::ErrorCode kErrorAssetNotChunked = 0x0005'0009;      // 非分块形态【W-A2 决议 A 已落定占用】
inline constexpr core::ErrorCode kErrorAssetCorruptData = 0x0005'000A;     // 申请记法【D2，不占号】
inline constexpr core::ErrorCode kErrorAssetInvalidParam = 0x0001'0002;    // Core 通用段镜像
inline constexpr core::ErrorCode kErrorAssetOutOfMemory = 0x0001'0001;     // Core 通用段镜像

// ---- checksum/hash 算法登记（单点，详设 §7）------------------------------------
// 资产 hash 与块 checksum 同源 = FNV-1a 64（与 AS-3 校验段/AS-1 guid 叶实现同一
// 常量族；算法/常量变更 = 校验一致性破坏，走仲裁）。Core 哈希原语落位后切换为
// 别名/转发（内部改动，接口面不变）。双段校验职责（PS-3 方案 A）：.guid 元文件 =
// 内容短摘要防误编辑；完整内容校验在 ReadAssetBlob hash 段。
[[nodiscard]] core::u64 AssetContentHash(std::span<const core::u8> bytes) noexcept; // [Any]

// ---- 子格式 schema 布局（v1-evolving：字段只增不改位宽、废弃字段保留编号——
//      演进原则守护锚 = 下方 static_assert v1 尺寸锚定；AS-7/AS-10 消费）--------
inline constexpr core::u32 kKtexMagic = 0x5845'544Bu, kKmeshMagic = 0x5345'4D4Bu; // "KTEX"/"KMES" 小端 fourcc
inline constexpr core::u32 kKmatMagic = 0x5441'4D4Bu, kKanimMagic = 0x494E'414Bu; // "KMAT"/"KANI"

struct VersionedAssetHeader { core::u32 magic = 0, schemaId = 0; core::u32 version = 0, flags = 0; };
// magic = 逐格式 fourcc；schemaId = Core §7 登记值；version 写出 = vXxxVersionCurrent；flags v1 = 0 保留
struct KtexMipMeta { // mipMeta[] 元素；pixelBlocks 载荷随后连续排布
    core::u32 mip = 0, width = 0, height = 0, reserved = 0;
    core::u64 dataOffset = 0, dataLength = 0;
};
struct KtexLayout { VersionedAssetHeader header; core::u32 mipCount = 0, reserved = 0; };
// KtexMipMeta mips[mipCount] 连续尾随 + pixelBlocks（变长段）
struct KmeshLayout {
    VersionedAssetHeader header;
    struct { core::u64 dataOffset = 0, byteLength = 0; core::u32 vertexCount = 0, stride = 0; } vertexStream;
    struct { core::u64 dataOffset = 0, byteLength = 0; core::u32 indexCount = 0, indexWidth = 0; } indexStream;
    core::u64 meshletReserved = 0; // 预留段，不解析（AS-6 D-5）
};
struct KmatLayout { VersionedAssetHeader header; core::u64 paramBlockOffset = 0, paramBlockLength = 0; };
struct KanimLayout { VersionedAssetHeader header; core::u64 clipTableOffset = 0, clipTableLength = 0; core::u32 clipCount = 0, reserved = 0; };
struct ManifestLayout { VersionedAssetHeader header; }; // 文本清单（PS-5 方案 A）登记锚：schemaId/version 以头行承载，
// 无二进制布局；本结构仅固定登记面占位（字段只增起点）

// v1 尺寸锚（字段只增不改位宽守护，详设 §7）。
// 主会话直修（锚值勘误）：KtexMipMeta 原 24 锚数学不成立（4×u32 + 2×u64 = 32B，
// 8 对齐无填充）且详设 §7 无 24 字面真值（:60 仅概要）——32 为字段语义真实承载。
static_assert(sizeof(VersionedAssetHeader) == 16 && sizeof(KtexLayout) == 24 && sizeof(KtexMipMeta) == 32 &&
                  sizeof(KmeshLayout) == 72 && sizeof(KmatLayout) == 32 && sizeof(KanimLayout) == 40,
              "子格式 schema 布局 v1 尺寸锚（字段只增不改位宽守护，详设 §7）");

// ---- GPU-R05 上传分块联动常量（§9 PS-4：块大小对齐单块 ≤16MB）------------------
inline constexpr core::u64 kMaxBlockBytes = 16u * 1024u * 1024u;

// ---- 包清单句柄（详设 §2/§3）--------------------------------------------------
namespace persistence_detail {
struct ManifestState; // 解析驻留态（internal；布局归实现文件，禁止外部写穿透）
} // namespace persistence_detail

struct ManifestHandle {
    persistence_detail::ManifestState* state = nullptr;

    // [IO]（开启后只读共享——多 IO 线程并发 Resolve/Read 安全，详设 §2）
    [[nodiscard]] bool IsValid() const noexcept { return state != nullptr; }
    static constexpr ManifestHandle Null() noexcept { return ManifestHandle{}; }
};

// ---- 清单资产条目（GUID→{offset,length} 索引行，详设 §2）----------------------
struct AssetEntry {
    Guid guid{};
    core::u64 offset = 0, length = 0; // 散文件形态 offset = 0（容器切换位：包内偏移，接口面零改动）
    core::u64 contentHash = 0;        // AssetContentHash 登记值（ReadAssetBlob hash 校验段）
};

// ---- 块索引（LoadChunked 依赖面，ST-ARB-4 增补落点；§9 PS-2 方案 A 全量驻留）----
struct BlockEntry {
    core::u32 index = 0;    // 序号单调（渐进进度依据，详设 §2）
    core::u64 offset = 0;   // 散文件形态 = 资产文件内偏移【D4/D6 具象化】
    core::u32 length = 0;   // ≤ kMaxBlockBytes（GPU-R05）
    core::u64 checksum = 0; // AssetContentHash 同源登记值
    Guid asset{};           // 【D4 具象化增补】块所属资产（散文件寻址定位）
};
struct BlockTable { // Manifest 驻留块表只读视图【D5】；禁止写穿透（§3）
    const BlockEntry* blocks = nullptr;
    core::u64 count = 0;
};

// ---- Init 扫描产物（AS-11 编排消费，移交 AS-2 装配注册表数据面；§3 零留存）----
struct GuidIndex { Guid* guids = nullptr; core::u64 count = 0; void Free() noexcept; }; // Free: [Any] 经引擎堆归还（MemFree）；幂等

// ---- Init 扫描两形态（详设 §4.1：开发期 .guid 元文件扫描 / 发布期包清单索引）----
enum class RegistryScanMode : core::u8 { Dev = 0, Shipping = 1 };

// ---- .guid 元文件读写（文本形式经 AS-1 规范；校验位 = PS-3 方案 A 短摘要）------
// [IO] 校验位不匹配/文本损坏 → CorruptData 语义上抛；禁止静默修复/改写
// （详设 §7 禁令执行位——写路径自愈零出现）。
[[nodiscard]] core::Result<Guid> ReadGuidMeta(std::string_view path);
// [IO] 导入期（AS-10）/开发期扫描重建（详设 §8）写面；单线程契约（DEBUG 并发拒绝）。
[[nodiscard]] core::ErrorCode WriteGuidMeta(std::string_view path, Guid guid);

// ---- 包清单索引（A-ARB-1 散文件默认形态；清单缺失/损坏/版本不支持 → 失败上抛，
//      Init 失败不降级，详设 §5）--------------------------------------------------
// [IO]（结果不可变 → 只读共享；失败上抛具象化——详设伪签名 -> ManifestHandle 的
// 失败路径承载，§5 清单缺失行）。
[[nodiscard]] core::Result<ManifestHandle> OpenManifest(std::string_view root);
// [IO] Shutdown 编排销毁（详设 §4 销毁行具象化；幂等，Null 句柄 no-op）。
void CloseManifest(ManifestHandle manifest) noexcept;

// [IO·只读索引] O(log n)；未登记 → NotFound 上抛（详设 §2「空可选值 = NotFound 链」）。
[[nodiscard]] core::Result<AssetEntry> ResolveAsset(ManifestHandle manifest, Guid guid);

// [IO·只读索引] O(块数)（驻留视图零解析）；分块资产必有块表；非分块资产 →
// 0x0005'0009 NotChunked 具名失败上抛（W-A2 决议 A；失败原因链文本以"非分块形态"
// 区分于 Guid 未登记——详设 §7 注记）。
[[nodiscard]] core::Result<BlockTable> ResolveBlockTable(ManifestHandle manifest, Guid guid);

// [IO] 读后 checksum 校验，失败 → CorruptData 语义上抛（AS-3 分流，不静默）；
// 产出 OwnedBuffer（Tag=Asset）一次性移交。
[[nodiscard]] core::Result<core::OwnedBuffer> ReadBlock(ManifestHandle manifest, BlockEntry block);

// [IO] 整资产读出 + hash 校验，失败 → CorruptData 语义上抛；一次性移交。
[[nodiscard]] core::Result<core::OwnedBuffer> ReadAssetBlob(ManifestHandle manifest, Guid guid);

// [IO]（Init 期主线程编排内经本叶 [IO] 路径；扫描根 = core::Paths::AssetsRoot()
// 具象化）。Dev = .guid 元文件扫描（清单在席时含 §8 缺失重建显式提示路径；
// 清单缺席 = 纯元文件枚举）；Shipping = 包清单索引构建（不重建——§5 发布期
// NotFound 口径）。产出移交后本叶零留存。
[[nodiscard]] core::Result<GuidIndex> ScanGuidRegistry(RegistryScanMode mode);

} // namespace engine::asset
