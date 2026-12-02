// =============================================================================
// ECS-5 Archetype 组织与迁移（archetype）—— internal 叶头
// 详设路径：docs/ecs/archetype_detailed_design.md（v1.1 冻结落卷 2026-11-29；
//           W1 已放行注记：维持 undo 日志默认，E-ARB-2 口径）
// 单一职责：typeMask 组件集管理、archetype 内 chunk 列表与实体行归属
//           （entitySparse：复用 ECS-2 稀疏集原语——split_L1 缺边补登边）、跨
//           archetype 迁移（O(组件数)，列数据拷贝 + 行交换）、批量同型迁移的
//           chunk 级摊还搬运、迁移路径 undo 记录上报入口（单向接口：本叶只
//           上报，不持日志、不知道回滚策略——回滚编排归 ECS-7）
// 依赖：ECS-3（size/align/ComponentIdSet 素材）、ECS-4（chunk 原语）、ECS-2
//       （WriteBackLocation 目录回写 + 稀疏集原语）
// 线程：迁移本体仅 [Game]（THR-R02 v2 结构面；同步点外迁移 DEBUG 断言——守卫
//       主责在 ECS-7，本叶第二道防线）；Match/Locate/FieldPtr [Any 只读]
// 禁令：禁止持有/执行 undo 日志与回滚策略；禁止组件字段语义解释（02 §1.4）
// =============================================================================

#pragma once

#include "ecs/ecs_public_types.h"

#include "chunk_store.hpp"
#include "component_registry.hpp"
#include "core/containers.hpp"
#include "entity_directory.hpp"

#include <atomic>
#include <bit> // std::countr_zero（ComponentIdSet 置位位迭代，迁移 O(组件数) 口径）

namespace engine::ecs {

// ---- ComponentIdSet：u16 全空间 65536 位定长位集（internal；F5-1 未落定取多字
// 候选口径——键域与 ECS-3 FNV-1a16 ComponentId（及 WorldSingletonId，F3-1 候选
// A 同池注册口径）全空间对齐，ECS-8 DeclIdSet 同键域先例；置位位迭代经
// ForEachSetBit 保持迁移路径 O(组件数) 预算）------------------------------------
struct ComponentIdSet {
    static constexpr u32 kWords = 1024; // 65536 位 / 64
    u64 words[kWords] = {};

    void Set(ComponentId id) noexcept {
        static_assert(kWords * 64 >= 65536,
                      "ComponentIdSet 位宽须覆盖 u16 全空间（编译期锚点，去运行期恒真比较）");
        words[id / 64] |= u64{1} << (id % 64); // ComponentId = u16，恒在位宽内
    }
    void Clear(ComponentId id) noexcept { words[id / 64] &= ~(u64{1} << (id % 64)); }
    [[nodiscard]] bool Test(ComponentId id) const noexcept {
        return ((words[id / 64] >> (id % 64)) & 1u) != 0;
    }
    // O(置位数) 升序迭代（迁移/快照路径的 O(组件数) 预算口径，详设 §1.1）
    template <typename F>
    void ForEachSetBit(F&& fn) const {
        for (u32 w = 0; w < kWords; ++w) {
            u64 bits = words[w];
            while (bits != 0) {
                const u32 bit = static_cast<u32>(std::countr_zero(bits));
                bits &= bits - 1;
                fn(static_cast<ComponentId>(w * 64 + bit));
            }
        }
    }
    [[nodiscard]] bool Intersects(const ComponentIdSet& other) const noexcept {
        for (u32 i = 0; i < kWords; ++i) {
            if ((words[i] & other.words[i]) != 0) {
                return true;
            }
        }
        return false;
    }
    [[nodiscard]] bool Contains(const ComponentIdSet& subset) const noexcept {
        for (u32 i = 0; i < kWords; ++i) {
            if ((subset.words[i] & ~words[i]) != 0) {
                return false;
            }
        }
        return true;
    }
    [[nodiscard]] u32 Count() const noexcept {
        u32 n = 0;
        for (u64 w : words) {
            while (w != 0) {
                w &= w - 1; // 位计数（迁移路径 O(组件数) 内联）
                ++n;
            }
        }
        return n;
    }
    friend bool operator==(const ComponentIdSet&, const ComponentIdSet&) = default;
};

// ---- 行号打包（internal）：(chunkIndex << 16) | chunkLocalRow —— 目录记录与
// entitySparse 共用编码（chunk 行数 ≤ maxRows ≤ 16384，16 位域自洽）------------
[[nodiscard]] inline u32 PackRowLoc(u32 chunkIndex, u32 row) noexcept {
    return (chunkIndex << 16) | row;
}
inline void UnpackRowLoc(u32 packed, u32* chunkIndex, u32* row) noexcept {
    *chunkIndex = packed >> 16;
    *row = packed & 0xFFFFu;
}

struct ArchetypeLoc {
    Chunk* chunk = nullptr;
    u32 row = 0;
};

// ---- UndoRecord（E-ARB-2 单向接口载体；payload 指向 ECS-7 池化缓冲，所有权在
// 消费侧——记录消费完归还池，ECS-5 §3 所有权边界）--------------------------------
struct UndoRecord {
    enum class Kind : u8 { ColumnAdded, ColumnRemoved, RowCaptured, ChunkBatchMoved };
    Kind kind;
    Entity entity;
    ComponentId component = 0;
    DirectoryRecord before; // 迁移前位置（ColumnAdded/Removed 共用）
    u32 payloadOffset = 0;  // ECS-7 池化缓冲内偏移
    u32 payloadSize = 0;
    u32 batchCount = 0; // ChunkBatchMoved 实体数（对表 = {Entity; DirectoryRecord}×N）
};
using UndoRecorder = void (*)(void* userData, const UndoRecord& record, const void* payload,
                              u32 payloadSize);

// ---- Archetype（internal 档布局，唯一归属本叶，父 §2.7）------------------------
struct Archetype {
    ComponentIdSet mask;
    core::Vector<Chunk*> chunks;
    SparseIndexSet entitySparse;   // key = Entity.index → 打包行号（ECS-2 原语复用）
    u32 columnIndexOf[65536];      // ComponentId（u16 全空间，FNV-1a16 哈希域）→ 列序号
                                   // （kInvalidColumnIndex = 无；容量 = 组件列上限 256 的
                                   // 键域覆盖，非列数上限——列数上限归 ECS-4 kMaxChunkColumns）
    ChunkLayout layout;
    u32 totalRows = 0;

    static constexpr u32 kInvalidColumnIndex = 0xFFFFFFFFu;

    explicit Archetype(u64 chunkListCapacity) noexcept
        : chunks(core::MemTag::ECS, chunkListCapacity), entitySparse(1024) {}
};

// ---- ArchetypeTable ------------------------------------------------------------
class ArchetypeTable {
public:
    core::Result<void> Init(EntityDirectory& directory, ChunkPool& pool);
    void Shutdown(); // 逐 archetype ReleaseChunk + 表清空 + Tag=ECS 归零素材（ECS-1 对账）

    // ---- 装配（ECS::Init 单向接口注入）----
    void SetUndoRecorder(UndoRecorder recorder, void* userData) noexcept;
    void AttachSyncFlag(const bool* executing) noexcept { syncFlag_ = executing; }

    // ---- 组织与定位（internal）----
    [[nodiscard]] Archetype* FindOrInsert(const ComponentIdSet& mask); // [Game]；OOM → nullptr
    [[nodiscard]] const Archetype* Find(const ComponentIdSet& mask) const noexcept;
    [[nodiscard]] u32 Count() const noexcept { return table_.Size(); }
    [[nodiscard]] u32 TotalChunkCount() const noexcept {
        return totalChunks_.load(std::memory_order_relaxed);
    }
    // ECS-10 计数器句柄（只读引用；chunkCount 快照消费，stats 详设 §3）
    [[nodiscard]] const std::atomic<u32>& TotalChunkCountRef() const noexcept { return totalChunks_; }
    [[nodiscard]] static const Archetype* FromRecord(const DirectoryRecord& rec) noexcept {
        return static_cast<const Archetype*>(rec.owner); // 不透明记录解译唯一入口
    }
    [[nodiscard]] static ArchetypeLoc DecodeLoc(const Archetype& arch, u32 packedRow) noexcept {
        u32 chunkIndex = 0;
        u32 row = 0;
        UnpackRowLoc(packedRow, &chunkIndex, &row);
        // const 只读下标：core::Vector 无 const operator[]（containers.hpp v1.1
        // 冻结面）——const_cast 仅消解 const 性，值语义不变（[Any] 只读路径）
        return ArchetypeLoc{const_cast<core::Vector<Chunk*>&>(arch.chunks)[chunkIndex], row};
    }
    // Get 热点第二跳：列指针（nullptr = 未含组件/悬垂；有效期 = 至下次结构变更 flush）
    [[nodiscard]] void* FieldPtr(const Archetype& arch, ComponentId component,
                                 u32 packedRow) const noexcept;

    // ---- 迁移执行（v1-frozen 行为语义：[Game] 同步点内，仅经 ECS-7 迁移入口）----
    [[nodiscard]] core::Result<DirectoryRecord> AddColumn(Entity entity, ComponentId component,
                                                          const void* valueBytes);
    [[nodiscard]] core::Result<DirectoryRecord> RemoveColumn(Entity entity, ComponentId component);
    void RemoveRow(Entity entity); // Destroy 行清扫（无目标迁移，无 undo 素材——快照归 CaptureRow）
    // ---- 撤销素材（ECS-7 编排驱动的逆迁移执行素材接口）----
    [[nodiscard]] bool CaptureRow(Entity entity, u8* dst, u32 dstCap, u32* written) const noexcept;
    [[nodiscard]] core::Result<void> RestoreRow(Entity entity, const u8* src, u32 srcSize);
    // ---- 批量同型迁移（flush 摊还执行侧：父 §6 口径；批次原子性——中途失败
    // 整批内部逆滚并返回失败，成功单条 ChunkBatchMoved 记录覆盖）------------------
    [[nodiscard]] core::Result<u32> BatchAddColumn(Span<const Entity> entities, ComponentId component,
                                                   const u8* payloadBytes, u32 payloadStride);

    // ---- 查询匹配（[Any 只读]：typeMask 包含/排除判定，chunk 集素材收集）---------
    template <typename F>
    void Match(const ComponentIdSet& withMask, const ComponentIdSet& withoutMask, F&& fn) const {
        for (u64 i = 0; i < table_.Size(); ++i) {
            // const 只读下标：core::Vector 无 const operator[]（containers.hpp v1.1
            // 冻结面）——const_cast 仅消解 const 性，值语义不变（[Any] 只读路径）
            const Archetype* arch = const_cast<core::Vector<Archetype*>&>(table_)[i];
            // DEF-ECS-1（scene S-1 联测暴露）：with 过滤语义 = arch 拥有 with 全部
            // 组件（arch.mask ⊇ withMask）——原 `withMask.Contains(arch->mask)` 方向
            // 反了（要求 arch ⊆ with：多组件 archetype 全漏匹配；单组件 archetype
            // 碰巧等价，tests/ecs 单组件用例未暴露）。without 排除语义不变。
            if (arch->mask.Contains(withMask) == false) {
                continue;
            }
            bool excluded = false;
            for (u32 w = 0; w < ComponentIdSet::kWords && !excluded; ++w) { // without ∩ mask ≠ ∅ → 排除
                excluded = (withoutMask.words[w] & arch->mask.words[w]) != 0;
            }
            if (!excluded) {
                fn(*arch);
            }
        }
    }

    ArchetypeTable() noexcept = default;
    ArchetypeTable(const ArchetypeTable&) = delete;
    ArchetypeTable& operator=(const ArchetypeTable&) = delete;

private:
    [[nodiscard]] Archetype* CreateArchetype(const ComponentIdSet& mask); // OOM → nullptr
    [[nodiscard]] Chunk* EnsureChunkWithSpace(Archetype& arch);          // OOM → nullptr
    void MoveRowWithinArchetype(Archetype& arch, Chunk* chunk, u32 dstRow, u32 srcRow);
    void Report(const UndoRecord& rec, const void* payload, u32 payloadSize) {
        if (recorder_ != nullptr && !suspendReporting_) {
            recorder_(recorderUser_, rec, payload, payloadSize);
        }
    }
    void CheckSyncPoint(const char* api) const noexcept;

    core::Vector<Archetype*> table_{core::MemTag::ECS, 64};
    EntityDirectory* directory_ = nullptr;
    ChunkPool* pool_ = nullptr;
    UndoRecorder recorder_ = nullptr;
    void* recorderUser_ = nullptr;
    const bool* syncFlag_ = nullptr;
    bool suspendReporting_ = false;
    std::atomic<u32> totalChunks_{0};
    u8* scratch_ = nullptr; // 单值迁移撤销素材暂存（16KB Tag=ECS）
    u8* batchScratch_ = nullptr;
    u32 batchCap_ = 0;
};

} // namespace engine::ecs
