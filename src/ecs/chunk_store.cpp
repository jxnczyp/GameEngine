// =============================================================================
// ECS-4 Chunk 存储与池化（chunk_store）—— 实现
// 详设：docs/ecs/chunk_store_detailed_design.md（v1 冻结）；split_L1 §3 ECS-4
// 预算：Alloc/Release O(1) <200ns；Field 列访问 O(1) 指针算术（父 §6）
// =============================================================================

#include "chunk_store.hpp"

namespace engine::ecs {

namespace {
// 布局占用核算：给定 maxRows，按 align 对齐逐列排布，返回总占用（payload 字节）。
// 列序：按 align 降序紧凑（实体契约列恒为第 0 列，align=4）。
u64 LayoutFootprint(const ColumnSpec* cols, u32 count, u32 maxRows) noexcept {
    u64 cursor = 0;
    for (u32 i = 0; i < count; ++i) {
        const u64 align = cols[i].align < 1 ? 1 : cols[i].align;
        cursor = (cursor + align - 1) / align * align; // 列起始对齐组件 align
        cursor += static_cast<u64>(cols[i].size) * maxRows;
    }
    return cursor;
}
} // namespace

core::Result<ChunkLayout> ComputeLayout(Span<const ColumnSpec> columns) {
    // 输入上限：组件列 ≤ 256（F5-1 位宽候选口径，typeMask 联动）
    if (columns.count > 256) {
        return core::MakeErr<ChunkLayout>(kErrorEcsInvalidComponentLayout, "列数超 256 上限");
    }
    // 实体契约列（第 0 列，8B align 4）+ 组件列按 align 降序（同 align 保持输入序，
    // 稳定排序手工实现——避免 <algorithm> 依赖最小化）
    ColumnSpec ordered[kMaxChunkColumns];
    u32 orderIdx[kMaxChunkColumns];
    ordered[0] = ColumnSpec{0xFFFFu, static_cast<u16>(sizeof(Entity)), static_cast<u16>(alignof(Entity))};
    orderIdx[0] = 0;
    u32 n = 1;
    for (u32 i = 0; i < static_cast<u32>(columns.count); ++i) {
        orderIdx[n] = i + 1;
        ordered[n++] = columns.data[i];
    }
    for (u32 i = 2; i < n; ++i) { // 插入排序（列数小，O(列²) 可忽略；初始化期一次性）
        ColumnSpec spec = ordered[i];
        u32 idx = orderIdx[i];
        u32 j = i;
        while (j > 1 && ordered[j - 1].align < spec.align) {
            ordered[j] = ordered[j - 1];
            orderIdx[j] = orderIdx[j - 1];
            --j;
        }
        ordered[j] = spec;
        orderIdx[j] = idx;
    }
    // maxRows 二分（LayoutFootprint 随 maxRows 单调）：最大适应 ≤ 16KB payload
    u32 lo = 0; // 恒不可行（0 表示连一行都放不下）
    u32 hi = kChunkPayloadBytes; // 行数上界（最小组件 1B 口径）
    while (lo < hi) {
        const u32 mid = lo + (hi - lo + 1) / 2;
        if (LayoutFootprint(ordered, n, mid) <= kChunkPayloadBytes) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    if (lo == 0) {
        // 总占用 >16KB：布局失败路径（详设 §5 不静默拆列——调用方 ECS-5 处理）
        return core::MakeErr<ChunkLayout>(kErrorEcsInvalidComponentLayout, "布局超 16KB 上限");
    }
    ChunkLayout layout;
    layout.columnCount = n;
    layout.maxRows = lo;
    u64 cursor = 0;
    for (u32 i = 0; i < n; ++i) {
        const u64 align = ordered[i].align < 1 ? 1 : ordered[i].align;
        cursor = (cursor + align - 1) / align * align;
        layout.offsets[i] = static_cast<u32>(cursor);
        layout.strides[i] = ordered[i].size; // isTag 零 size → 零 stride 退化
        layout.keys[i] = ordered[i].componentKey;
        cursor += static_cast<u64>(ordered[i].size) * lo;
    }
    return core::MakeOk(layout);
}

core::Result<void> ChunkPool::Init(u32 preallocChunks) {
    // 预分配口径（F4-2 未落定）：按需单块策略 + Init 种子空闲链（预算 <10ms 内）
    for (u32 i = 0; i < preallocChunks; ++i) {
        Chunk* c = pool_.Alloc();
        if (c == nullptr) {
            return core::MakeErr<void>(kErrorOutOfMemory, "chunk 池预分配");
        }
        pool_.Free(c); // 归还空闲链（不计 alive）
    }
    return core::MakeOk();
}

void ChunkPool::Shutdown() { /* PoolAllocator 析构统一归还（ECS-1 归零校验对账） */ }

Chunk* ChunkPool::Alloc(const ChunkLayout& layout) {
    Chunk* chunk = pool_.Alloc(); // O(1)；空闲耗尽内部扩容一轮，失败 nullptr（§5）
    if (chunk == nullptr) {
        return nullptr;
    }
    chunk->usedRows = 0;
    chunk->reserved = 0;
    chunk->layout = &layout;
    alive_.fetch_add(1, std::memory_order_relaxed);
    return chunk;
}

void ChunkPool::Release(Chunk* chunk) noexcept {
    if (chunk == nullptr) {
        return;
    }
    chunk->usedRows = 0;
    chunk->layout = nullptr;
    pool_.Free(chunk);
    alive_.fetch_sub(1, std::memory_order_relaxed);
}

} // namespace engine::ecs
