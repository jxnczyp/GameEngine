// =============================================================================
// ECS-5 Archetype 组织与迁移（archetype）—— 实现
// 详设：docs/ecs/archetype_detailed_design.md（v1.1 冻结，W1 注记）；split_L1 §3 ECS-5
// 预算：Add/Remove 迁移 <2µs/实体（O(组件数)）；Locate O(1)（稀疏集）；批量同型
//       迁移按批摊还（flush 总账 <2ms @1000 次，父 §6）
// =============================================================================

#include "archetype.hpp"

#include "core/memory.hpp"

#include <cstring>
#include <memory> // std::construct_at / std::destroy_at（MEM-R01：禁裸 new）

namespace engine::ecs {

core::Result<void> ArchetypeTable::Init(EntityDirectory& directory, ChunkPool& pool) {
    directory_ = &directory;
    pool_ = &pool;
    scratch_ = static_cast<u8*>(core::MemAlloc(16384, 64, core::MemTag::ECS));
    if (scratch_ == nullptr) {
        return core::MakeErr<void>(kErrorOutOfMemory, "archetype 迁移暂存");
    }
    batchCap_ = 4096;
    batchScratch_ = static_cast<u8*>(core::MemAlloc(batchCap_, 64, core::MemTag::ECS));
    if (batchScratch_ == nullptr) {
        return core::MakeErr<void>(kErrorOutOfMemory, "archetype 批次暂存");
    }
    // 首 archetype（空组件集）建立（详设 §4.1）
    if (CreateArchetype(ComponentIdSet{}) == nullptr) {
        return core::MakeErr<void>(kErrorOutOfMemory, "archetype 表初始化");
    }
    return core::MakeOk();
}

void ArchetypeTable::Shutdown() {
    for (u64 i = 0; i < table_.Size(); ++i) {
        Archetype* arch = table_[i];
        for (u64 c = 0; c < arch->chunks.Size(); ++c) {
            pool_->Release(arch->chunks[c]); // 逐 archetype 释放 chunk（详设 §4.5）
        }
        std::destroy_at(arch);
        core::MemFree(arch);
    }
    table_.Clear();
    totalChunks_.store(0, std::memory_order_relaxed);
    core::MemFree(scratch_);
    core::MemFree(batchScratch_);
    scratch_ = nullptr;
    batchScratch_ = nullptr;
}

void ArchetypeTable::SetUndoRecorder(UndoRecorder recorder, void* userData) noexcept {
    recorder_ = recorder; // ECS-1 装配注入（单向接口，详设 §2.4）
    recorderUser_ = userData;
}

Archetype* ArchetypeTable::CreateArchetype(const ComponentIdSet& mask) {
    void* mem = core::MemAlloc(sizeof(Archetype), 64, core::MemTag::ECS);
    if (mem == nullptr) {
        return nullptr;
    }
    auto* arch = std::construct_at(reinterpret_cast<Archetype*>(mem), 8u);
    arch->mask = mask;
    for (u32& idx : arch->columnIndexOf) {
        idx = Archetype::kInvalidColumnIndex;
    }
    // 布局计算（详设 §4.2 FindOrInsert：经 ECS-3 size/align 排列列布局）——置位位
    // 升序迭代（O(组件数)）；组件列上限 256（ECS-4 kMaxChunkColumns-1），超限按
    // 布局失败同出口处理（锚 7「列数超 256 上限 → 0002」联动口径）
    ColumnSpec specs[256];
    u32 n = 0;
    bool invalid = false; // 未注册组件 / 列数超上限（防御 specs 越界）
    mask.ForEachSetBit([&](ComponentId id) {
        if (invalid) {
            return;
        }
        if (n >= 256) {
            invalid = true; // 列数超 256 上限 → 布局失败面（不静默截断）
            return;
        }
        const ComponentInfo* info = ComponentRegistry::Get().Describe(id);
        KASSERT(info != nullptr, "archetype 含未注册组件（注册门槛兜底，ECS-R02）");
        if (info == nullptr) {
            invalid = true;
            return;
        }
        specs[n] = ColumnSpec{static_cast<u16>(id), info->size, info->align};
        ++n;
    });
    if (invalid) {
        std::destroy_at(arch);
        core::MemFree(arch);
        return nullptr;
    }
    auto layout = ComputeLayout(Span<const ColumnSpec>{specs, n});
    if (layout.IsErr()) {
        std::destroy_at(arch);
        core::MemFree(arch);
        return nullptr; // 布局 >16KB：无法成 archetype（调用方失败路径，详设 §5）
    }
    arch->layout = layout.value;
    // 列序号映射（列序 = ComputeLayout 排列；keys 回映射 ComponentId）
    for (u32 col = 0; col < arch->layout.columnCount; ++col) {
        const u16 key = arch->layout.keys[col];
        if (key != 0xFFFFu) {
            arch->columnIndexOf[key] = col;
        }
    }
    if (!table_.Push(arch)) {
        std::destroy_at(arch);
        core::MemFree(arch);
        return nullptr;
    }
    return arch;
}

Archetype* ArchetypeTable::FindOrInsert(const ComponentIdSet& mask) {
    if (const Archetype* found = Find(mask)) {
        return const_cast<Archetype*>(found);
    }
    return CreateArchetype(mask); // 幂等：查找/创建（详设 §8 测试行）
}

const Archetype* ArchetypeTable::Find(const ComponentIdSet& mask) const noexcept {
    for (u64 i = 0; i < table_.Size(); ++i) {
        // const 只读下标：core::Vector 无 const operator[]（containers.hpp v1.1
        // 冻结面）——const_cast 仅消解 const 性，值语义不变（[Any] 只读路径）
        const Archetype* arch = const_cast<core::Vector<Archetype*>&>(table_)[i];
        if (arch->mask == mask) {
            return arch;
        }
    }
    return nullptr;
}

void* ArchetypeTable::FieldPtr(const Archetype& arch, ComponentId component,
                               u32 packedRow) const noexcept {
    const u32 col = arch.columnIndexOf[component];
    if (col == Archetype::kInvalidColumnIndex) {
        return nullptr;
    }
    const ArchetypeLoc loc = DecodeLoc(arch, packedRow);
    return ChunkColumn(*loc.chunk, col) + static_cast<u64>(loc.row) * arch.layout.strides[col];
}

Chunk* ArchetypeTable::EnsureChunkWithSpace(Archetype& arch) {
    if (!arch.chunks.Empty()) {
        Chunk* last = arch.chunks[arch.chunks.Size() - 1];
        if (last->usedRows < arch.layout.maxRows) {
            return last; // O(1) 热点：尾块未满
        }
    }
    Chunk* chunk = pool_->Alloc(arch.layout); // chunk 满追加（O(1)，无失败路径除 OOM）
    if (chunk == nullptr) {
        return nullptr;
    }
    if (!arch.chunks.Push(chunk)) {
        pool_->Release(chunk);
        return nullptr;
    }
    totalChunks_.fetch_add(1, std::memory_order_relaxed);
    return chunk;
}

void ArchetypeTable::MoveRowWithinArchetype(Archetype& arch, Chunk* chunk, u32 dstRow,
                                            u32 srcRow) {
    if (dstRow == srcRow) {
        return;
    }
    // 行交换原语（批内复用，详设 §2.2 MoveRow）：逐列 memcpy + 实体列
    for (u32 col = 0; col < arch.layout.columnCount; ++col) {
        const u16 stride = arch.layout.strides[col];
        if (stride == 0) {
            continue; // isTag 零 stride 列无数据面
        }
        u8* base = ChunkColumn(*chunk, col);
        std::memmove(base + static_cast<u64>(dstRow) * stride, base + static_cast<u64>(srcRow) * stride,
                     stride);
    }
}

core::Result<DirectoryRecord> ArchetypeTable::AddColumn(Entity entity, ComponentId component,
                                                        const void* valueBytes) {
    CheckSyncPoint("AddColumn");
    DirectoryRecord* rec = directory_->Locate(entity);
    if (rec == nullptr) {
        return core::MakeErr<DirectoryRecord>(kErrorEcsNotFound, "AddColumn 悬垂实体");
    }
    Archetype* src = static_cast<Archetype*>(rec->owner);
    if (src == nullptr) {
        // DEF-4 惰性绑定兜底：record.owner 为空（未走创建期绑定路径的防御面，
        // ECS-R03 无崩溃口径）——视同空组件集 archetype 成员（哨兵行号 = 无物
        // 理行），先补绑再迁移（与 World::Create/CommitReserved 第三路 Bind 同口径）
        src = FindOrInsert(ComponentIdSet{});
        if (src == nullptr) {
            return core::MakeErr<DirectoryRecord>(kErrorOutOfMemory, "AddColumn 空组件集惰性绑定");
        }
        if (!directory_->Bind(entity, DirectoryRecord{src, kInvalidRow})) {
            return core::MakeErr<DirectoryRecord>(kErrorOutOfMemory, "AddColumn 空组件集目录绑定");
        }
    }
    // 哨兵行号（kInvalidRow）= 实体隶属空组件集 archetype 但尚无物理行（创建期
    // 惰性绑定口径——DEF-4）：首 Add 不回收源行，仅目标行分配 + 值拷入
    const bool srcNoRow = rec->row == kInvalidRow;
    if (!srcNoRow && src->columnIndexOf[component] != Archetype::kInvalidColumnIndex) {
        return core::MakeOk(*rec); // 幂等：已含该组件（v1-frozen Add 语义 no-op）
    }
    ComponentIdSet dstMask = src->mask;
    dstMask.Set(component);
    Archetype* dst = FindOrInsert(dstMask);
    Chunk* dstChunk = dst != nullptr ? EnsureChunkWithSpace(*dst) : nullptr;
    if (dst == nullptr || dstChunk == nullptr) {
        return core::MakeErr<DirectoryRecord>(kErrorOutOfMemory, "AddColumn 目标 archetype/chunk");
    }
    const DirectoryRecord before = *rec;
    // ---- 逐列拷贝 + 新值按值拷入（O(组件数)，详设 §4.2）----
    const u32 dstChunkIndex = static_cast<u32>(dst->chunks.Size()) - 1;
    const u32 dstRow = dstChunk->usedRows++;
    ++dst->totalRows;
    // 实体契约列（SOA 第 0 列）随新行写入：查询实体↔值对账（锚 9）与 swap-remove
    // 交换回填（moved = ents[lastRow] → 目录回写）均以该列为权威——缺写则列内为
    // 未初始化垃圾，回填时 moved.index 野值致 entitySparse.Add 越界/GrowSparse
    // 无界循环/目录 SlotAt 野指针解引用（SIGSEGV 根因面）
    ChunkEntities(*dstChunk)[dstRow] = entity;
    dstMask.ForEachSetBit([&](ComponentId id) { // O(组件数) 逐列拷贝（位域 = u16 全空间）
        const u32 dstCol = dst->columnIndexOf[id];
        const u16 stride = dst->layout.strides[dstCol];
        u8* dstPtr = ChunkColumn(*dstChunk, dstCol) + static_cast<u64>(dstRow) * stride;
        if (id == component) {
            if (stride > 0) {
                std::memcpy(dstPtr, valueBytes, stride);
            }
        } else {
            const u32 srcCol = src->columnIndexOf[id];
            const u16 srcStride = src->layout.strides[srcCol];
            const ArchetypeLoc srcLoc = DecodeLoc(*src, before.row);
            std::memcpy(dstPtr, ChunkColumn(*srcLoc.chunk, srcCol) + static_cast<u64>(srcLoc.row) * srcStride,
                        srcStride);
        }
    });
    // ---- 源行回收（哨兵路径跳过：源无物理行/无稀疏集项）----
    if (!srcNoRow) {
        const ArchetypeLoc srcLoc = DecodeLoc(*src, before.row);
        Chunk* srcChunk = srcLoc.chunk;
        const u32 srcChunkIndex = before.row >> 16;
        const u32 lastRow = --srcChunk->usedRows;
        --src->totalRows;
        if (srcLoc.row != lastRow) {
            MoveRowWithinArchetype(*src, srcChunk, srcLoc.row, lastRow);
            Span<Entity> ents = ChunkEntities(*srcChunk);
            const Entity moved = ents[lastRow];
            const u32 packed = PackRowLoc(srcChunkIndex, srcLoc.row);
            src->entitySparse.Add(moved.index, packed); // swap 回填行号更新
            directory_->Bind(moved, DirectoryRecord{src, packed}); // WriteBackLocation
        }
        src->entitySparse.Remove(entity.index);
    }
    // ---- 目录回写 + undo 记录上报（单向接口：不知道回滚策略）----
    const u32 newPacked = PackRowLoc(dstChunkIndex, dstRow);
    if (!dst->entitySparse.Add(entity.index, newPacked)) {
        return core::MakeErr<DirectoryRecord>(kErrorOutOfMemory, "AddColumn 稀疏集扩容");
    }
    directory_->Bind(entity, DirectoryRecord{dst, newPacked});
    Report(UndoRecord{UndoRecord::Kind::ColumnAdded, entity, component, before, 0, 0, 0}, nullptr,
           0);
    return core::MakeOk(DirectoryRecord{dst, newPacked});
}

core::Result<DirectoryRecord> ArchetypeTable::RemoveColumn(Entity entity, ComponentId component) {
    CheckSyncPoint("RemoveColumn");
    DirectoryRecord* rec = directory_->Locate(entity);
    if (rec == nullptr) {
        return core::MakeErr<DirectoryRecord>(kErrorEcsNotFound, "RemoveColumn 悬垂实体");
    }
    Archetype* src = static_cast<Archetype*>(rec->owner);
    const u32 srcCol = src->columnIndexOf[component];
    if (srcCol == Archetype::kInvalidColumnIndex) {
        return core::MakeOk(*rec); // 幂等：未含该组件（Remove 语义 no-op）
    }
    const u16 oldStride = src->layout.strides[srcCol];
    const ArchetypeLoc srcLoc = DecodeLoc(*src, rec->row);
    if (oldStride > 0) { // 撤销素材：旧值复制（ECS-7 池化缓冲接管，本叶只上报）
        std::memcpy(scratch_,
                    ChunkColumn(*srcLoc.chunk, srcCol) + static_cast<u64>(srcLoc.row) * oldStride,
                    oldStride);
    }
    const DirectoryRecord before = *rec;
    ComponentIdSet dstMask = src->mask;
    dstMask.Clear(component);
    if (dstMask.Count() == 0) {
        // DEF-4 哨兵口径：逆迁移至空组件集——目标无列无行，不分配物理行（空
        // archetype 永不占 chunk，锚 9 chunk 计数口径保持）；源行回收 + 空组件集
        // 哨兵重绑 = AddColumn 首 Add 的精确逆操作（undo ColumnAdded 回滚路径）
        const u32 srcChunkIndex = before.row >> 16;
        Chunk* srcChunk = srcLoc.chunk;
        const u32 lastRow = --srcChunk->usedRows;
        --src->totalRows;
        if (srcLoc.row != lastRow) {
            MoveRowWithinArchetype(*src, srcChunk, srcLoc.row, lastRow);
            const Entity moved = ChunkEntities(*srcChunk)[lastRow];
            const u32 packed = PackRowLoc(srcChunkIndex, srcLoc.row);
            src->entitySparse.Add(moved.index, packed);
            directory_->Bind(moved, DirectoryRecord{src, packed});
        }
        src->entitySparse.Remove(entity.index);
        Archetype* empty = FindOrInsert(ComponentIdSet{});
        if (empty == nullptr) {
            return core::MakeErr<DirectoryRecord>(kErrorOutOfMemory, "RemoveColumn 空组件集定位");
        }
        directory_->Bind(entity, DirectoryRecord{empty, kInvalidRow});
        Report(UndoRecord{UndoRecord::Kind::ColumnRemoved, entity, component, before, 0, 0, 0},
               oldStride > 0 ? scratch_ : nullptr, oldStride);
        return core::MakeOk(DirectoryRecord{empty, kInvalidRow});
    }
    Archetype* dst = FindOrInsert(dstMask);
    Chunk* dstChunk = dst != nullptr ? EnsureChunkWithSpace(*dst) : nullptr;
    if (dst == nullptr || dstChunk == nullptr) {
        return core::MakeErr<DirectoryRecord>(kErrorOutOfMemory, "RemoveColumn 目标 archetype/chunk");
    }
    const u32 dstChunkIndex = static_cast<u32>(dst->chunks.Size()) - 1;
    const u32 dstRow = dstChunk->usedRows++;
    ++dst->totalRows;
    ChunkEntities(*dstChunk)[dstRow] = entity; // 实体契约列随新行写入（同 AddColumn 口径）
    dstMask.ForEachSetBit([&](ComponentId id) { // O(组件数) 逐列保留拷贝（位域 = u16 全空间）
        const u32 dstCol = dst->columnIndexOf[id];
        const u16 stride = dst->layout.strides[dstCol];
        u8* dstPtr = ChunkColumn(*dstChunk, dstCol) + static_cast<u64>(dstRow) * stride;
        const u32 sCol = src->columnIndexOf[id];
        std::memcpy(dstPtr,
                    ChunkColumn(*srcLoc.chunk, sCol) + static_cast<u64>(srcLoc.row) * src->layout.strides[sCol],
                    stride);
    });
    const u32 srcChunkIndex = before.row >> 16;
    Chunk* srcChunk = srcLoc.chunk;
    const u32 lastRow = --srcChunk->usedRows;
    --src->totalRows;
    if (srcLoc.row != lastRow) {
        MoveRowWithinArchetype(*src, srcChunk, srcLoc.row, lastRow);
        const Entity moved = ChunkEntities(*srcChunk)[lastRow];
        const u32 packed = PackRowLoc(srcChunkIndex, srcLoc.row);
        src->entitySparse.Add(moved.index, packed);
        directory_->Bind(moved, DirectoryRecord{src, packed});
    }
    src->entitySparse.Remove(entity.index);
    const u32 newPacked = PackRowLoc(dstChunkIndex, dstRow);
    if (!dst->entitySparse.Add(entity.index, newPacked)) {
        return core::MakeErr<DirectoryRecord>(kErrorOutOfMemory, "RemoveColumn 稀疏集扩容");
    }
    directory_->Bind(entity, DirectoryRecord{dst, newPacked});
    Report(UndoRecord{UndoRecord::Kind::ColumnRemoved, entity, component, before, 0, 0, 0},
           oldStride > 0 ? scratch_ : nullptr, oldStride);
    return core::MakeOk(DirectoryRecord{dst, newPacked});
}

void ArchetypeTable::RemoveRow(Entity entity) {
    CheckSyncPoint("RemoveRow");
    DirectoryRecord* rec = directory_->Locate(entity);
    if (rec == nullptr) {
        return; // 死实体行清扫幂等（调用方已校验身份）
    }
    Archetype* src = static_cast<Archetype*>(rec->owner);
    if (src == nullptr || rec->row == kInvalidRow) {
        return; // DEF-4 哨兵行（空组件集成员无物理行）：无行可清扫（幂等）
    }
    const u32 srcChunkIndex = rec->row >> 16;
    const ArchetypeLoc srcLoc = DecodeLoc(*src, rec->row);
    Chunk* srcChunk = srcLoc.chunk;
    const u32 lastRow = --srcChunk->usedRows;
    --src->totalRows;
    if (srcLoc.row != lastRow) {
        MoveRowWithinArchetype(*src, srcChunk, srcLoc.row, lastRow);
        const Entity moved = ChunkEntities(*srcChunk)[lastRow];
        const u32 packed = PackRowLoc(srcChunkIndex, srcLoc.row);
        src->entitySparse.Add(moved.index, packed);
        directory_->Bind(moved, DirectoryRecord{src, packed});
    }
    src->entitySparse.Remove(entity.index);
}

bool ArchetypeTable::CaptureRow(Entity entity, u8* dst, u32 dstCap, u32* written) const noexcept {
    const DirectoryRecord* rec = directory_->Locate(entity);
    if (rec == nullptr || dst == nullptr || written == nullptr) {
        return false;
    }
    const Archetype* src = FromRecord(*rec);
    // DEF-4 哨兵口径：owner 空/哨兵行 = 无物理行（空组件集成员）——快照仅含
    // 零组件计数，不解码行位置（空 archetype 无 chunk，DecodeLoc 越界面）
    const bool hasRow = src != nullptr && rec->row != kInvalidRow;
    ArchetypeLoc srcLoc{};
    if (hasRow) {
        srcLoc = DecodeLoc(*src, rec->row);
    }
    u32 cursor = 0;
    auto put = [&](const void* data, u32 bytes) noexcept {
        if (cursor + bytes > dstCap) {
            return false;
        }
        std::memcpy(dst + cursor, data, bytes);
        cursor += bytes;
        return true;
    };
    u16 compCount = 0;
    if (hasRow) {
        src->mask.ForEachSetBit([&](ComponentId) { ++compCount; }); // 置位数 = 组件数
    }
    if (!put(&compCount, sizeof(compCount))) {
        return false;
    }
    bool captured = true;
    if (hasRow) {
        // 置位位升序迭代（u16 全空间键域）；uid = 组件 ComponentId（RestoreRow 逆迁移键）
        src->mask.ForEachSetBit([&](ComponentId id) {
            if (!captured) {
                return;
            }
            const u32 col = src->columnIndexOf[id];
            const u16 uid = static_cast<u16>(id);
            const u16 size = src->layout.strides[col];
            if (!put(&uid, sizeof(uid)) || !put(&size, sizeof(size))) {
                captured = false;
                return;
            }
            if (size > 0 &&
                !put(ChunkColumn(*srcLoc.chunk, col) + static_cast<u64>(srcLoc.row) * size, size)) {
                captured = false;
            }
        });
    }
    if (!captured) {
        return false;
    }
    *written = cursor;
    return true;
}

core::Result<void> ArchetypeTable::RestoreRow(Entity entity, const u8* src, u32 srcSize) {
    u32 cursor = 0;
    auto take = [&](void* out, u32 bytes) noexcept {
        if (cursor + bytes > srcSize) {
            return false;
        }
        std::memcpy(out, src + cursor, bytes);
        cursor += bytes;
        return true;
    };
    u16 compCount = 0;
    if (!take(&compCount, sizeof(compCount))) {
        return core::MakeErr<void>(kErrorEcsInvalidState, "RestoreRow 快照截断");
    }
    for (u16 i = 0; i < compCount; ++i) {
        u16 id = 0;
        u16 size = 0;
        if (!take(&id, sizeof(id)) || !take(&size, sizeof(size))) {
            return core::MakeErr<void>(kErrorEcsInvalidState, "RestoreRow 快照截断");
        }
        const void* value = src + cursor;
        if (cursor + size > srcSize) {
            return core::MakeErr<void>(kErrorEcsInvalidState, "RestoreRow 快照截断");
        }
        cursor += size;
        auto r = AddColumn(entity, static_cast<ComponentId>(id), value); // 逆迁移执行（同步点内）
        if (r.IsErr()) {
            return core::MakeErr<void>(r.error, "RestoreRow 逆迁移失败");
        }
    }
    return core::MakeOk();
}

core::Result<u32> ArchetypeTable::BatchAddColumn(Span<const Entity> entities, ComponentId component,
                                                 const u8* payloadBytes, u32 payloadStride) {
    CheckSyncPoint("BatchAddColumn");
    struct Pair { // 逆滚对表项：迁移前位置 + 实体（ECS-7 回滚编排消费）
        DirectoryRecord before;
        Entity entity;
    };
    const u32 n = static_cast<u32>(entities.count);
    const u32 pairSize = static_cast<u32>(sizeof(Pair));
    const u32 need = n * pairSize;
    if (need > batchCap_) { // 批次暂存扩容（增长期路径）
        core::MemFree(batchScratch_);
        batchCap_ = need * 2;
        batchScratch_ = static_cast<u8*>(core::MemAlloc(batchCap_, 64, core::MemTag::ECS));
        if (batchScratch_ == nullptr) {
            return core::MakeErr<u32>(kErrorOutOfMemory, "BatchAddColumn 批次暂存");
        }
    }
    u32 executed = 0;
    suspendReporting_ = true; // 批内逐实体记录抑制（批记录单条覆盖口径，详设 §5/F5-2）
    for (u32 i = 0; i < n; ++i) {
        DirectoryRecord before{};
        if (const DirectoryRecord* rec = directory_->Locate(entities[i])) {
            before = *rec; // 迁移前位置（逆滚素材）
        }
        // 幂等 no-op 跳过：已含组件实体不入批（防批回滚误移除既有组件——
        // ChunkBatchMoved 逆滚对全体对执行 RemoveColumn，口径自洽前提）
        if (before.owner != nullptr &&
            static_cast<const Archetype*>(before.owner)->columnIndexOf[component] !=
                Archetype::kInvalidColumnIndex) {
            continue;
        }
        auto r = AddColumn(entities[i], component, payloadBytes + i * payloadStride);
        if (r.IsErr()) {
            // 批次原子性（详设 §5）：整批内部逆滚，不上报记录
            for (u32 j = executed; j-- > 0;) {
                static_cast<void>(RemoveColumn(entities[j], component));
            }
            suspendReporting_ = false;
            return core::MakeErr<u32>(r.error, "BatchAddColumn 中途失败整批回滚");
        }
        auto* pair = reinterpret_cast<Pair*>(batchScratch_ + i * pairSize);
        pair->before = before;
        pair->entity = entities[i];
        executed = i + 1;
    }
    suspendReporting_ = false;
    Report(UndoRecord{UndoRecord::Kind::ChunkBatchMoved, Entity::Null(), component, {}, 0,
                      executed * pairSize, executed},
           batchScratch_, executed * pairSize);
    return core::MakeOk(executed);
}

void ArchetypeTable::CheckSyncPoint(const char* api) const noexcept {
#ifndef NDEBUG
    KASSERT(syncFlag_ != nullptr && *syncFlag_, "{} 必须在 [Game] 同步点 flush 内调用（ECS-R04 第二道防线）",
            api);
#endif
    (void)api;
}

} // namespace engine::ecs
