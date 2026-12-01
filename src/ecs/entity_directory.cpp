// =============================================================================
// ECS-2 实体目录与代际句柄（entity_directory）—— 实现
// 详设：docs/ecs/entity_directory_detailed_design.md（v1 冻结）；split_L1 §3 ECS-2
// 预算：Create <200ns / Destroy 身份侧 <200ns / IsAlive+Locate <50ns（父 §6，O(1)）
// =============================================================================

#include "entity_directory.hpp"

#include "core/memory.hpp"

#include <cstring>

namespace engine::ecs {

// ---- SparseIndexSet ------------------------------------------------------------

SparseIndexSet::SparseIndexSet(u64 denseCapacity) {
    const u64 cap = denseCapacity < 16 ? 16 : denseCapacity;
    sparseCap_ = 1024; // 初始键域（按需增长）
    sparse_ = static_cast<u32*>(core::MemAlloc(sparseCap_ * sizeof(u32), 64, core::MemTag::ECS));
    denseKeys_ = static_cast<u32*>(core::MemAlloc(cap * sizeof(u32), 64, core::MemTag::ECS));
    denseValues_ = static_cast<u32*>(core::MemAlloc(cap * sizeof(u32), 64, core::MemTag::ECS));
    if (sparse_ == nullptr || denseKeys_ == nullptr || denseValues_ == nullptr) {
        return; // IsValid() = false（OOM 路径由调用方转 Result，详设 §5）
    }
    denseCap_ = cap;
    for (u32 i = 0; i < sparseCap_; ++i) {
        sparse_[i] = kSparseNull;
    }
}

SparseIndexSet::~SparseIndexSet() {
    core::MemFree(sparse_);
    core::MemFree(denseKeys_);
    core::MemFree(denseValues_);
}

bool SparseIndexSet::GrowSparse(u32 key) {
    u32 newCap = sparseCap_;
    while (key >= newCap) {
        newCap *= 2;
    }
    u32* next = static_cast<u32*>(core::MemAlloc(newCap * sizeof(u32), 64, core::MemTag::ECS));
    if (next == nullptr) {
        return false;
    }
    std::memcpy(next, sparse_, sparseCap_ * sizeof(u32));
    for (u32 i = sparseCap_; i < newCap; ++i) {
        next[i] = kSparseNull;
    }
    core::MemFree(sparse_);
    sparse_ = next;
    sparseCap_ = newCap;
    return true;
}

bool SparseIndexSet::GrowDense() {
    const u64 newCap = denseCap_ * 2;
    u32* keys = static_cast<u32*>(core::MemAlloc(newCap * sizeof(u32), 64, core::MemTag::ECS));
    u32* values = static_cast<u32*>(core::MemAlloc(newCap * sizeof(u32), 64, core::MemTag::ECS));
    if (keys == nullptr || values == nullptr) {
        core::MemFree(keys);
        core::MemFree(values);
        return false;
    }
    std::memcpy(keys, denseKeys_, denseSize_ * sizeof(u32));
    std::memcpy(values, denseValues_, denseSize_ * sizeof(u32));
    core::MemFree(denseKeys_);
    core::MemFree(denseValues_);
    denseKeys_ = keys;
    denseValues_ = values;
    denseCap_ = newCap;
    return true;
}

bool SparseIndexSet::Add(u32 key, u32 value) {
    if (!Contains(key)) {
        if (denseSize_ >= denseCap_ && !GrowDense()) {
            return false; // OOM：原状态不变（详设 §5）
        }
        if (key >= sparseCap_ && !GrowSparse(key)) {
            return false;
        }
        const u32 slot = static_cast<u32>(denseSize_++);
        denseKeys_[slot] = key;
        sparse_[key] = slot;
    }
    denseValues_[sparse_[key]] = value;
    return true;
}

bool SparseIndexSet::Remove(u32 key) {
    if (!Contains(key)) {
        return false;
    }
    const u32 slot = sparse_[key];
    const u32 last = static_cast<u32>(denseSize_ - 1);
    if (slot != last) { // swap 回填（F2-3 当前默认口径）
        const u32 movedKey = denseKeys_[last];
        denseKeys_[slot] = movedKey;
        denseValues_[slot] = denseValues_[last];
        sparse_[movedKey] = slot;
    }
    sparse_[key] = kSparseNull;
    --denseSize_;
    return true;
}

bool SparseIndexSet::Contains(u32 key) const noexcept {
    return key < sparseCap_ && sparse_[key] != kSparseNull;
}

u32 SparseIndexSet::At(u32 key) const noexcept {
    return Contains(key) ? denseValues_[sparse_[key]] : kInvalidRow;
}

// ---- EntityDirectory -----------------------------------------------------------

core::Result<void> EntityDirectory::Init(u32 /*expectedEntities*/) {
    // 预分配首页（详设 §4.1：预分配首目录页 + 复用链置空 + gen 基线 = 0）；
    // 规模增长期页惰性分配（§6 页数 = ceil(N/64K) 边界口径）。
    if (!EnsurePage(0)) {
        return core::MakeErr<void>(kErrorOutOfMemory, "entity_directory 首页分配");
    }
    return core::MakeOk();
}

void EntityDirectory::Shutdown() {
    for (u32 p = 0; p < pageCount_; ++p) {
        core::MemFree(pages_[p]); // 页内存归还（Tag=ECS 归零校验由 ECS-1 对账）
    }
    core::MemFree(pages_);
    pages_ = nullptr;
    pageCount_ = 0;
    pageCap_ = 0;
    slotCount_ = 0;
    freeHead_ = kFreeEnd;
    alive_.store(0, std::memory_order_relaxed);
}

bool EntityDirectory::EnsurePage(u32 pageIndex) {
    if (pageIndex < pageCount_) {
        return true;
    }
    if (pageIndex >= pageCap_) { // 页表扩容（增长期路径，稳态零分配）
        const u32 newCap = pageCap_ == 0 ? 8 : pageCap_ * 2;
        auto** next = static_cast<Slot**>(core::MemAlloc(newCap * sizeof(Slot*), 64, core::MemTag::ECS));
        if (next == nullptr) {
            return false;
        }
        std::memcpy(next, pages_, pageCount_ * sizeof(Slot*));
        core::MemFree(pages_);
        pages_ = next;
        pageCap_ = newCap;
    }
    for (u32 p = pageCount_; p <= pageIndex; ++p) {
        auto* page = static_cast<Slot*>(core::MemAlloc(sizeof(Slot) * kPageSlots, 64, core::MemTag::ECS));
        if (page == nullptr) {
            return false; // 部分页已挂表，Shutdown 统一回收
        }
        for (u32 i = 0; i < kPageSlots; ++i) {
            page[i] = Slot{}; // gen 基线 0；构造即清零（Slot 为平凡类型）
        }
        pages_[p] = page;
        ++pageCount_;
    }
    return true;
}

Entity EntityDirectory::Create() {
    DebugCheckOwner("Create");
    Entity out{};
    if (freeHead_ != kFreeEnd) { // 复用链弹出 + gen 递增（详设 §4.2）
        const u32 index = freeHead_;
        Slot* s = SlotAt(index);
        freeHead_ = s->nextFree;
        ++s->gen; // 代际递增：旧句柄自此失效
        s->alive = true;
        s->pending = false;
        s->record = DirectoryRecord{};
        out = Entity{index, s->gen};
    } else { // 追加新槽位（页满 → 惰性分配新页）
        const u32 index = slotCount_;
        if (!EnsurePage(index / kPageSlots)) {
            core::Log(core::LogLevel::Error, "ecs.directory", "目录页分配 OOM（slot={}）", index);
            return Entity::Null(); // OOM：Null 返回（错误不静默，API-R04）
        }
        Slot* s = SlotAt(index);
        s->gen = 1; // 代际 0 保留给 Null 语义
        s->alive = true;
        ++slotCount_;
        out = Entity{index, 1};
    }
    alive_.fetch_add(1, std::memory_order_relaxed);
    return out;
}

Entity EntityDirectory::CreateReserved() {
    DebugCheckOwner("CreateReserved");
    Entity e = Create(); // 槽位占用（不入复用链）
    if (!e.IsValid()) {
        return e;
    }
    SlotAt(e.index)->pending = true; // flush 前不可用（IsAlive=false 口径，ECS-7 §2.3）
    alive_.fetch_sub(1, std::memory_order_relaxed); // 不计入存活（占位语义）
    return e;
}

bool EntityDirectory::CommitReserved(Entity entity) {
    DebugCheckOwner("CommitReserved");
    if (!entity.IsValid() || entity.index >= slotCount_) {
        return false;
    }
    Slot* s = SlotAt(entity.index);
    if (!s->pending || s->gen != entity.gen) {
        return false;
    }
    s->pending = false;
    s->alive = true;
    alive_.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool EntityDirectory::Resurrect(Entity entity) {
    DebugCheckOwner("Resurrect");
    if (!entity.IsValid() || entity.index >= slotCount_) {
        return false;
    }
    Slot* s = SlotAt(entity.index);
    if (s->alive || s->gen != entity.gen) {
        return false;
    }
    // 从复用链摘除（undo 冷路径；仅当槽位未被复用时可逆——ECS-7 事务内时序保证）
    if (freeHead_ == entity.index) {
        freeHead_ = s->nextFree;
    } else {
        u32 prev = kFreeEnd;
        u32 cur = freeHead_;
        while (cur != kFreeEnd && cur != entity.index) {
            prev = cur;
            cur = SlotAt(cur)->nextFree;
        }
        if (cur == kFreeEnd) {
            return false; // 不在复用链（防御：Off 档不可破坏代际账本）
        }
        SlotAt(prev)->nextFree = s->nextFree;
    }
    s->nextFree = kFreeEnd;
    s->alive = true;
    alive_.fetch_add(1, std::memory_order_relaxed);
    return true;
}

core::ErrorCode EntityDirectory::Destroy(Entity entity) {
    DebugCheckOwner("Destroy");
    if (!entity.IsValid() || entity.index >= slotCount_) {
        return kErrorEcsNotFound; // Null/越界 → NotFound（无崩溃，ECS-R03）
    }
    Slot* s = SlotAt(entity.index);
    if (!s->alive || s->gen != entity.gen) {
        return kErrorEcsNotFound; // 死实体/代际不符 → NotFound（详设 §5）
    }
    s->record = DirectoryRecord{}; // 行数据回收归 ECS-5（经 ECS-7 迁移入口，§4.3）
    s->alive = false;
    s->pending = false;
    // 代际递增不在此：详设 §4.2 递增唯一收口 = Create 复用链弹出（++s->gen）；
    // §4.3 Destroy 仅清 record/alive/入复用链。此处再递增一次会导致 Destroy→
    // Create 复用 gen 跳变 +2（悬垂防护只需复用时的单次递增；旧句柄失活由
    // alive=false 保证，复用后由 gen 比对保证——见锚 3「e2.gen == e.gen + 1」）
    s->nextFree = freeHead_;
    freeHead_ = entity.index;
    alive_.fetch_sub(1, std::memory_order_relaxed);
    return kErrorOk;
}

bool EntityDirectory::IsAlive(Entity entity) const noexcept {
    if (!entity.IsValid() || entity.index >= slotCount_) {
        return false; // Null → false（详设 §2.1）
    }
    const Slot* s = SlotAt(entity.index);
    return s->alive && !s->pending && s->gen == entity.gen; // [Any] 无锁读
}

bool EntityDirectory::IsPending(Entity entity) const noexcept {
    if (!entity.IsValid() || entity.index >= slotCount_) {
        return false;
    }
    const Slot* s = SlotAt(entity.index);
    return s->pending && s->gen == entity.gen;
}

const DirectoryRecord* EntityDirectory::Locate(Entity entity) const noexcept {
    if (!entity.IsValid() || entity.index >= slotCount_) {
        return nullptr;
    }
    const Slot* s = SlotAt(entity.index);
    if (!s->alive || s->pending || s->gen != entity.gen) {
#ifndef NDEBUG
        core::Log(core::LogLevel::Warn, "ecs.directory", "悬垂 Entity 访问（index={} gen={}）——返回 nullptr",
                  entity.index, entity.gen);
#endif
        return nullptr; // 悬垂 → nullptr + DEBUG 告警（ECS-R03 无崩溃，详设 §4.4）
    }
    return &s->record;
}

DirectoryRecord* EntityDirectory::Locate(Entity entity) noexcept {
    return const_cast<DirectoryRecord*>(
        static_cast<const EntityDirectory*>(this)->Locate(entity));
}

bool EntityDirectory::Bind(Entity entity, const DirectoryRecord& record) {
    DebugCheckOwner("Bind");
    if (!entity.IsValid() || entity.index >= slotCount_) {
        return false;
    }
    Slot* s = SlotAt(entity.index);
    if (!s->alive || s->gen != entity.gen) {
        return false;
    }
    s->record = record; // ECS-5 迁移完成后回写新位置（WriteBackLocation，详设 §2.2）
    return true;
}

void EntityDirectory::DebugCheckOwner(const char* api) const noexcept {
#ifndef NDEBUG
    if (std::this_thread::get_id() != owner_) {
        core::detail::AssertFail(core::LogLevel::Error, "EntityDirectory", "owner-thread", __FILE__,
                                 __LINE__, "{} 必须在 [Game] 主控线程调用（THR-R02 v2）", api);
    }
#endif
    (void)api;
}

} // namespace engine::ecs
