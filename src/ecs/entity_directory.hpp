// =============================================================================
// ECS-2 实体目录与代际句柄（entity_directory）—— internal 叶头
// 详设路径：docs/ecs/entity_directory_detailed_design.md（v1，已冻结落卷 2026-11-29）
// 单一职责：分页实体目录（页 64K 槽位，惰性分配）、槽位复用 + 代际递增、
//           Entity→位置记录 O(1) 定位、通用稀疏集原语（供 ECS-5 entitySparse 复用
//           ——split_L1 缺边补登边，2026-11-28）
// 线程：目录结构变更仅 [Game]（THR-R02 v2）；Locate/IsAlive 只读 [Any]（无锁读：
//       目录页只增不缩、复用链仅 [Game] 消费，详设 §2.3）
// 禁令（split_L1 §5）：禁止绕过代际校验的裸索引访问原语（ECS-R03 特化）；
//       禁止通用堆分配（MEM-R01：MemAlloc Tag=ECS）；internal 档外泄（API-R02）
// =============================================================================

#pragma once

#include "ecs/ecs_public_types.h"

#include "core/base_types.hpp"

#include <atomic>
#include <thread>

namespace engine::ecs {

// ---- DirectoryRecord：不透明位置记录（占位指针宽度 + row；指向类型由 ECS-5
// 填充/消费——本叶不解释，避免 ECS-2→ECS-5 语义依赖，详设 §1.2）----------------
struct DirectoryRecord {
    void* owner = nullptr; // = Archetype*（ECS-5 语义，不透明透传）
    u32 row = 0;           // 打包行号 = (chunkIndex << 16) | chunkLocalRow（ECS-5 编码）
};

inline constexpr u32 kInvalidRow = 0xFFFFFFFFu;

// ---- 通用稀疏集原语（稠密数组 + swap 回填；internal 档）------------------------
// key（Entity.index 或调用方键域）→ value（行号/调用方载荷）O(1) 映射；
// ECS-5 entitySparse 复用本原语（split_L1 §2 缺边补登记边 ECS-5→ECS-2）。
class SparseIndexSet {
public:
    explicit SparseIndexSet(u64 denseCapacity);
    ~SparseIndexSet();
    SparseIndexSet(const SparseIndexSet&) = delete;
    SparseIndexSet& operator=(const SparseIndexSet&) = delete;

    [[nodiscard]] bool IsValid() const noexcept { return sparse_ != nullptr; }
    bool Add(u32 key, u32 value);      // [Game] O(1)；已含 false（值以首次为准）
    bool Remove(u32 key);              // [Game] O(1) swap 回填
    [[nodiscard]] bool Contains(u32 key) const noexcept; // [Any 只读] O(1)
    [[nodiscard]] u32 At(u32 key) const noexcept; // O(1)；不存在 = kInvalidRow

private:
    bool GrowSparse(u32 key); // 键域扩容（新域全量 kSparseNull）；失败 false
    bool GrowDense();         // 稠密区扩容；失败 false 原缓冲不变

    static constexpr u32 kSparseNull = 0xFFFFFFFFu;

    u32* sparse_ = nullptr;    // 键→稠密位（MemAlloc Tag=ECS）
    u32 sparseCap_ = 0;
    u32* denseKeys_ = nullptr; // 稠密键数组（与值数组平行）
    u32* denseValues_ = nullptr;
    u64 denseCap_ = 0;
    u64 denseSize_ = 0;
};

// ---- 分页实体目录 --------------------------------------------------------------
// 页 64K 槽位，惰性分配（稳态零堆分配 MEM-R05；Init 预分配首页，详设 §4.1）；
// 复用链：销毁槽位入空闲复用链；代际递增收口 = Create 复用弹出（详设 §4.2），
// Destroy 不递增（详设 §4.3）——代际防悬垂由「复用单次递增 + gen 双向比对」保证。
class EntityDirectory {
public:
    EntityDirectory() noexcept : owner_(std::this_thread::get_id()) {}
    EntityDirectory(const EntityDirectory&) = delete;
    EntityDirectory& operator=(const EntityDirectory&) = delete;
    ~EntityDirectory() = default; // 显式 Shutdown 为契约路径（ECS-1 编排）

    [[nodiscard]] core::Result<void> Init(u32 expectedEntities); // 预分配首页 + 规模提示
    void Shutdown(); // 页内存归还池（Tag=ECS 归零校验由 ECS-1 对账，详设 §4.5）

    [[nodiscard]] Entity Create(); // [Game] O(1) 摊还
    // ---- ECS-7 占位 Entity 协作原语（ECS-7 §2.3 占位语义：flush 前 IsAlive=false，
    // 检测机制 F7-2 当前口径）----
    [[nodiscard]] Entity CreateReserved(); // [Game] 槽位预留（alive=false，不入复用链）
    bool CommitReserved(Entity entity);    // [Game] flush 时激活
    // ---- undo 回滚协作原语（ECS-7 编排；仅当槽位仍在复用链上可逆，冷路径 O(链)）----
    bool Resurrect(Entity entity); // [Game] 槽位复原（gen 不变）

    [[nodiscard]] core::ErrorCode Destroy(Entity entity); // [Game]；死实体/Null → NotFound
    [[nodiscard]] bool IsAlive(Entity entity) const noexcept;   // [Any]；Null → false
    [[nodiscard]] bool IsPending(Entity entity) const noexcept; // [Any] 占位槽位 → false

    // [Any 只读] O(1)；悬垂/Null/占位 → nullptr + DEBUG 告警（ECS-R03 无崩溃）
    [[nodiscard]] DirectoryRecord* Locate(Entity entity) noexcept;
    [[nodiscard]] const DirectoryRecord* Locate(Entity entity) const noexcept;

    // [Game] ECS-5 迁移完成后回写新位置（gen 校验失败 → false）
    bool Bind(Entity entity, const DirectoryRecord& record);

    [[nodiscard]] u64 AliveCount() const noexcept { return alive_.load(std::memory_order_relaxed); }
    // ECS-10 计数器句柄（只读引用；帧末快照消费，stats 详设 §3）
    [[nodiscard]] const std::atomic<u64>& AliveCountRef() const noexcept { return alive_; }

private:
    static constexpr u32 kPageSlots = 65536; // F2-1 未落定：冻结常量口径
    static constexpr u32 kFreeEnd = 0xFFFFFFFFu;

    struct Slot {
        DirectoryRecord record; // 16B（不透明位置记录）
        u32 gen = 0;            // 代际 0 保留给 Null 语义
        u32 nextFree = kFreeEnd;
        bool alive = false;
        bool pending = false;
    };
    static_assert(sizeof(Slot) == 32, "目录槽位布局 internal（紧凑 32B，页 = 2MB）");

    [[nodiscard]] Slot* SlotAt(u32 index) const noexcept {
        return &pages_[index / kPageSlots][index % kPageSlots];
    }
    bool EnsurePage(u32 pageIndex); // [Game] 惰性分配（OOM → false）

    void DebugCheckOwner(const char* api) const noexcept;

    Slot** pages_ = nullptr;   // 页表（MemAlloc Tag=ECS；只增不缩——[Any] 无锁读前提）
    u32 pageCount_ = 0;        // 已分配页数
    u32 pageCap_ = 0;          // 页表容量
    u32 slotCount_ = 0;        // 已用槽位空间（含空闲）
    u32 freeHead_ = kFreeEnd;  // 空闲复用链（仅 [Game] 消费）
    std::atomic<u64> alive_{0};
    std::thread::id owner_;    // 构造线程 = [Game] 主控（DEBUG 写侧断言）
};

} // namespace engine::ecs
