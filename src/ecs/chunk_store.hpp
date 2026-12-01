// =============================================================================
// ECS-4 Chunk 存储与池化（chunk_store）—— internal 叶头
// 详设路径：docs/ecs/chunk_store_detailed_design.md（v1，已冻结落卷 2026-11-29）
// 单一职责：16KB/64B 对齐 chunk 分配与池化（MEM-R05 稳态零分配）、SOA-in-chunk
//           列布局（每组件一列、列起始对齐组件 align、stride 计算）、chunk 空间
//           管理与有效率告警线
// 冻结面：chunk=16KB + SOA-in-chunk（ECS-R01）唯一归属本叶——struct_assert 落点
// 关键边界（详设 §1.3）：本叶接收的列布局参数为纯数值（size/align 列表），
//           不 include ECS-3、不认识 ComponentId 语义（componentKey 不透明透传）
//           ——保持底座三叶互不依赖
// 线程：chunk 结构变更（分配/释放/追加行）仅 [Game]（THR-R02 v2 结构面）；
//       列只读访问 [Any]（不经本叶 API 授权，值写路径授权归声明侧）
// 禁令（split_L1 §5 特化）：chunk 大小偏离 16KB = 违规（ECS-R01 struct_assert，
//       调整走 ARB-D12 回归基准）；禁止对列指针有效性作承诺（归 ECS-7 同步点契约）
// =============================================================================

#pragma once

#include "ecs/ecs_public_types.h"

#include "core/memory.hpp"

#include <atomic>

namespace engine::ecs {

// ---- 常量（v1-frozen，ECS-R01；本叶为唯一断言/实现落点）----------------------
inline constexpr u32 kChunkSizeBytes = 16384;  // 16KB
inline constexpr u32 kChunkAlignBytes = 64;    // 缓存行对齐
inline constexpr u32 kMaxChunkColumns = 257;   // 实体契约列（第 0）+ 256 组件列
inline constexpr u32 kChunkPayloadBytes = kChunkSizeBytes - 32; // 头内嵌尾部（见 Chunk）
inline constexpr float kChunkEfficiencyWarnLine = 0.85f; // F4-1 未落定：冻结常量口径

// ---- 布局输入/输出（internal 档）----------------------------------------------
struct ColumnSpec {
    u16 componentKey; // 不透明标识透传（本叶不解释 ComponentId 语义）
    u16 size;
    u16 align;
};

struct ChunkLayout {
    u32 columnCount = 0;                            // 含第 0 实体契约列
    u32 maxRows = 0;
    u32 offsets[kMaxChunkColumns] = {};             // payload 内列起始（对齐到组件 align）
    u16 strides[kMaxChunkColumns] = {};             // = 组件 size（SOA 连续；isTag 零 stride）
    u16 keys[kMaxChunkColumns] = {};                // componentKey 透传（实体列 = 0xFFFF）
};

// ---- Chunk：16KB 存储块整体（头内嵌尾部；布局表指针归 Archetype 生命周期）------
struct Chunk {
    alignas(kChunkAlignBytes) u8 payload[kChunkPayloadBytes]; // 列数据区（64B 对齐基址）
    u32 usedRows = 0;      // 已用行数（结构面仅 [Game] 变更）
    u32 reserved = 0;
    const ChunkLayout* layout = nullptr; // 布局表由 Archetype 持有（先于 chunk 销毁）
};
static_assert(sizeof(Chunk) == kChunkSizeBytes,
              "ECS-R01 struct_assert：chunk 必须恰为 16KB（调整走 ARB-D12 回归基准）");
static_assert(alignof(Chunk) == kChunkAlignBytes, "ECS-R01：chunk 64B 对齐");

// ---- 布局计算（详设 §2.2）：列起始对齐组件 align；实体列计入；总占用 >16KB →
// Result 失败（不静默拆列/降级——调用方 ECS-5 拆分 archetype）--------------------
[[nodiscard]] core::Result<ChunkLayout> ComputeLayout(Span<const ColumnSpec> columns);

// ---- 列访问原语（ECS-6 ChunkView 底层消费面；O(1) 指针算术）-------------------
[[nodiscard]] inline u8* ChunkColumn(Chunk& chunk, u32 column) noexcept {
    return chunk.payload + chunk.layout->offsets[column];
}
[[nodiscard]] inline Span<Entity> ChunkEntities(Chunk& chunk) noexcept { // SOA 第 0 契约列
    return Span<Entity>{reinterpret_cast<Entity*>(chunk.payload + chunk.layout->offsets[0]),
                        chunk.usedRows};
}
[[nodiscard]] inline Span<const Entity> ChunkEntities(const Chunk& chunk) noexcept {
    return Span<const Entity>{
        reinterpret_cast<const Entity*>(chunk.payload + chunk.layout->offsets[0]), chunk.usedRows};
}
// 列字段访问：连续 span，stride = 组件 size（span.count = 行数，逐行取 data[r*stride]）
[[nodiscard]] inline u8* ChunkFieldBytes(Chunk& chunk, u32 column) noexcept {
    return chunk.payload + chunk.layout->offsets[column];
}
[[nodiscard]] inline u32 ChunkUsedRows(const Chunk& chunk) noexcept { return chunk.usedRows; }
[[nodiscard]] inline u32 ChunkCapacity(const Chunk& chunk) noexcept {
    return chunk.layout->maxRows;
}
[[nodiscard]] inline float ChunkEfficiency(const Chunk& chunk) noexcept { // 有效率告警线素材
    return chunk.layout->maxRows == 0 ? 0.0f
                                      : static_cast<float>(chunk.usedRows) /
                                            static_cast<float>(chunk.layout->maxRows);
}

// ---- Chunk 池（PoolAllocator 空闲链复用；Tag=ECS；OOM → nullptr 传播）----------
class ChunkPool {
public:
    core::Result<void> Init(u32 preallocChunks); // 预分配种子空闲链（F4-2 按需单块口径）
    void Shutdown();                             // 池销毁（归零校验数据源，ECS-1 对账）

    [[nodiscard]] Chunk* Alloc(const ChunkLayout& layout); // [Game] O(1)；OOM → nullptr
    void Release(Chunk* chunk) noexcept;                   // [Game] O(1)
    // 复用口径（详设 §2.2）：仅同型布局复用由调用方（ECS-5）保证，本叶复核 layout 非空。
    [[nodiscard]] u32 AliveCount() const noexcept { return alive_.load(std::memory_order_relaxed); }

    ChunkPool() noexcept = default;
    ChunkPool(const ChunkPool&) = delete;
    ChunkPool& operator=(const ChunkPool&) = delete;

private:
    core::PoolAllocator<Chunk> pool_{core::MemTag::ECS}; // 块级 Tag=ECS 记账
    std::atomic<u32> alive_{0};
};

} // namespace engine::ecs
