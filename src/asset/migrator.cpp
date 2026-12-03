// =============================================================================
// Asset/migrator 叶（AS-7 迁移器链）：实现
// 详设路径：docs/asset/migrator_detailed_design.md（v1.0 冻结，sha256 前 16 位
//           05dcb7ffafa78eed）；头文件契约注记见 include/asset/migrator.hpp
//           （含 D1~D5 承载偏差登记，此处不重复）。
// 数据模型（详设 §3 逐字）：MigratorRegistry = HashMap<(schemaId, fromVer),
//           {toVer, MigratorFn}>（键校验 toVer = fromVer+1）+ ChainCache =
//           per-(schemaId, fromVer) 链完整性位图（注册期一次性推导，运行期 O(1)）。
// 内存（MEM-R01）：注册表节点/缓存/键登记全量 Tag=Asset，容器绑定引擎 allocator
//           （core::HashMap/core::Vector）；产出缓冲 Tag=Asset（OwnedBuffer）。
// 线程：写面（注册/重推导）[Game] 初始化期单写者；冻结 release / 读取 acquire
//           栅栏承接 [IO]/[Any] 并发只读（TSAN §8 并发用例口径）；运行期零写。
// =============================================================================

#include "asset/migrator.hpp"
#include "core/containers.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstddef>
#include <new>

namespace engine::asset {
namespace detail {

// scratch 容量（【D3】逐次链调用内建 FrameArena；溢出经 Core C-ARB-2 降级
// GeneralHeap 路径吸收，容量为常驻基块预算，非硬上限）。
inline constexpr core::u64 kMigratorScratchBytes = 1u << 20; // 1 MiB

// ---- 主索引键/值（详设 §3 逐字承载；布局 internal）------------------------------
struct MigratorKey {
    core::u32 schema_id = 0;
    core::u32 from_ver = 0;
};

[[nodiscard]] bool operator==(const MigratorKey& a, const MigratorKey& b) noexcept {
    return a.schema_id == b.schema_id && a.from_ver == b.from_ver;
}

struct MigratorEntry {
    core::u32 to_ver = 0; // 校验 = fromVer+1（不跳步结构保证）
    MigratorFn fn = nullptr;
};

// ---- 注册表状态（进程级单例承载【D2】；Tag=Asset 全量）--------------------------
struct MigratorState {
    core::HashMap<MigratorKey, MigratorEntry> table{core::MemTag::Asset, 64}; // [Game] 写 / 冻结后只读
    core::HashMap<MigratorKey, core::u8> chain_cache{core::MemTag::Asset, 64}; // 链完整性位图（0/1）
    core::Vector<MigratorKey> keys{core::MemTag::Asset, 64};                  // 键登记（重推导枚举面，无迭代器外泄）
    std::atomic<bool> frozen{false}; // release 写 / acquire 读（冻结栅栏）
    bool inited = false;             // [Game] Init 幂等守卫（单写者，无需原子）
};

// ---- 实例承载（M-DEF-1 返修，裁定方向 a）----------------------------------------
// 原形态 = 函数局部静态对象：隐式析构挂 __cxa_finalize——AssetShutdown 已释放
// arena 后静态析构期 MemFree(raw_) 读已释放内存 = heap-use-after-free 实证
// （ASAN × 子进程 full-cycle 路径；主进程路径被 atexit 先注册先析构序掩盖）。
// 收口形态：对齐静态存储 + 显式 placement new/destroy——生命周期闭环归编排面
// 单点（MigratorShutdown 显式析构 = 容器缓冲于堆存活期内全量归还），静态析构期
// 零 MemFree；再 Init 经访问器惰性重建（D-F3 解冻重建面协同——重建即重走
// 构造，与解冻语义零重入矛盾）；未收口即退出的路径遗留表缓冲 = 静态存储期
// 存活（无悬垂释放，非 UAF 形态）。
namespace {

alignas(MigratorState) std::byte g_migrator_storage[sizeof(MigratorState)]; // 对齐静态存储（internal linkage）
MigratorState* g_migrator_instance = nullptr; // nullptr = 未构造/已收口（重建走访问器惰性 placement new）

} // namespace

[[nodiscard]] MigratorState& MigratorRegistryState() noexcept {
    if (g_migrator_instance == nullptr) {
        g_migrator_instance = new (g_migrator_storage) MigratorState(); // 进程级存续（对齐 Scene S-5b 口径，详设 §3 逐字）
    }
    return *g_migrator_instance;
}

// ---- vCurrent 判定（M-4 方案 A：AS-9 常量唯一事实源【D1】）----------------------
// 未知 schemaId 返回 0（版本从 1 起，0 为非法哨兵）。
[[nodiscard]] core::u32 SchemaVersionCurrent(core::u32 schema_id) noexcept {
    switch (schema_id) {
        case kKtexSchemaId: return kKtexVersionCurrent;
        case kKmeshSchemaId: return kKmeshVersionCurrent;
        case kKmatSchemaId: return kKmatVersionCurrent;
        case kKanimSchemaId: return kKanimVersionCurrent;
        default: return 0; // 未知 schema（含 kManifestSchemaId——清单非迁移对象，详设 §1.2）
    }
}

// ---- 链位图重推导（详设 §4：注册落库后重推导，仍限初始化期）----------------------
// 对 schema_id 下全部已登记起点重算覆盖位（逐级前向不跳步查找）。O(登记数 × 链长)，
// 初始化期一次性，运行期查询 O(1) 直查位图。
void ReDeriveChain(MigratorState& state, core::u32 schema_id) {
    const core::u32 vcur = SchemaVersionCurrent(schema_id);
    for (core::u64 i = 0; i < state.keys.Size(); ++i) {
        const MigratorKey key = state.keys[i];
        if (key.schema_id != schema_id) {
            continue;
        }
        core::u8 covered = 1;
        for (core::u32 v = key.from_ver; v < vcur; ++v) {
            const MigratorKey level{schema_id, v};
            if (state.table.Find(level) == nullptr) {
                covered = 0;
                break;
            }
        }
        if (core::u8* slot = state.chain_cache.Find(key)) {
            *slot = covered; // 幂等覆盖（重注册路径）
        } else {
            (void)state.chain_cache.Insert(key, covered);
        }
    }
}

// ---- 注册落库实现（校验序 = 详设 §5 注册拒绝行）----------------------------------
core::ErrorCode RegisterMigratorStorageImpl(MigratorState& state, core::u32 schema_id,
                                            core::u32 from_ver, core::u32 to_ver, MigratorFn fn) {
    if (fn == nullptr) {
        core::Log(core::LogLevel::Warn, "asset.migrator",
                  "RegisterMigratorStorage 拒绝：fn 为空（schema={:#x}）", schema_id);
        return kErrorAssetInvalidParam;
    }
    if (SchemaVersionCurrent(schema_id) == 0) {
        core::Log(core::LogLevel::Warn, "asset.migrator",
                  "RegisterMigratorStorage 拒绝：未知 schemaId={:#x}", schema_id);
        return kErrorAssetInvalidParam;
    }
    if (to_ver != from_ver + 1u) { // 不跳步的结构保证（详设 §5 注册拒绝行）
        core::Log(core::LogLevel::Warn, "asset.migrator",
                  "RegisterMigratorStorage 拒绝：跳级注册（schema={:#x} from={} to={}）",
                  schema_id, from_ver, to_ver);
        return kErrorAssetInvalidParam;
    }
    if (to_ver > SchemaVersionCurrent(schema_id)) { // 含 fromVer ≥ vCurrent 形态
        core::Log(core::LogLevel::Warn, "asset.migrator",
                  "RegisterMigratorStorage 拒绝：toVer 超 vCurrent（schema={:#x} to={}）",
                  schema_id, to_ver);
        return kErrorAssetInvalidParam;
    }
    const MigratorKey key{schema_id, from_ver};
    if (MigratorEntry* existing = state.table.Find(key)) {
        existing->to_ver = to_ver; // 幂等覆盖同 (schemaId, fromVer) 旧项（详设 §2.9 逐字）
        existing->fn = fn;
        ReDeriveChain(state, schema_id);
        return core::kErrorOk;
    }
    if (!state.table.Insert(key, MigratorEntry{to_ver, fn})) {
        core::Log(core::LogLevel::Error, "asset.migrator",
                  "RegisterMigratorStorage 落库失败（OOM，schema={:#x} from={}）", schema_id, from_ver);
        return kErrorAssetOutOfMemory; // 原表不变（containers §5）
    }
    (void)state.keys.Push(key);
    ReDeriveChain(state, schema_id); // 链位图重推导（详设 §4 外部注册时序）
    return core::kErrorOk;
}

// ---- 内置迁移器落库（A-ARB-5 方案 B 正式实现项【D5】）----------------------------
// schema v1：各格式 vCurrent==1（persistence.hpp 逐字），无 fromVer→fromVer+1
// 合法级可落——内置集当前为空表；AS-9 版本级演进后于此逐级登记实现体（静态函数，
// 指针存活期 = 进程级，满足 §3 注册方契约）。v1→v3 合成用例走外部注册路径。
struct BuiltinSpec {
    core::u32 schema_id = 0;
    core::u32 from_ver = 0;
    MigratorFn fn = nullptr;
};

constexpr std::array<BuiltinSpec, 0> kBuiltinMigrators{}; // 【D5】v1 空集

void RegisterBuiltins(MigratorState& state) {
    for (const BuiltinSpec& spec : kBuiltinMigrators) {
        const core::ErrorCode ec =
            RegisterMigratorStorageImpl(state, spec.schema_id, spec.from_ver, spec.from_ver + 1u, spec.fn);
        if (ec != core::kErrorOk) {
            core::Log(core::LogLevel::Warn, "asset.migrator",
                      "内置迁移器落库失败（schema={:#x} from={} code={:#x}）", spec.schema_id,
                      spec.from_ver, ec);
        }
    }
}

// ---- 链覆盖判定实现（QueryChainComplete 逐级扫描口径）----------------------------
[[nodiscard]] bool ChainCoveredImpl(core::u32 schema_id, core::u32 from_ver, core::u32 to_ver) {
    const core::u32 vcur = SchemaVersionCurrent(schema_id);
    if (vcur == 0 || to_ver > vcur) {
        return false; // 未知 schema / 目标超 vCurrent
    }
    for (core::u32 v = from_ver; v < to_ver; ++v) {
        if (MigratorRegistryState().table.Find(MigratorKey{schema_id, v}) == nullptr) {
            return false;
        }
    }
    return true;
}

} // namespace detail

// std::hash 特化（registry.cpp GuidKey 先例同构；HashMap K 契约要求）。
} // namespace engine::asset

namespace std {
template <>
struct hash<engine::asset::detail::MigratorKey> {
    std::size_t operator()(const engine::asset::detail::MigratorKey& k) const noexcept {
        // FNV-1a 64 双字混合（同源常量族，persistence.hpp hash 算法登记口径）；
        // 本特化落于 namespace std——engine::core 别名不可见，std::uint64_t 承载。
        std::uint64_t h = 0xCBF2'9CE4'8422'2325ull;
        const auto mix = [&h](std::uint32_t v) {
            h ^= v;
            h *= 0x0000'0100'0000'01B3ull;
            h ^= h >> 32;
            h *= 0x0000'0100'0000'01B3ull;
        };
        mix(k.schema_id);
        mix(k.from_ver);
        return static_cast<std::size_t>(h);
    }
};
} // namespace std

namespace engine::asset {

// ---- 生命周期编排（详设 §4 初始化/销毁两行具象化【D2】）--------------------------

void MigratorInit() {
    detail::MigratorState& state = detail::MigratorRegistryState();
    if (state.inited) {
        return; // 幂等（重复 Init no-op）
    }
    detail::RegisterBuiltins(state); // 内置迁移器落库（A-ARB-5 方案 B 正式实现项）
    // 链完整性自检：ChainCovered 全集扫描，缺口 = 启动期警告日志，非失败（详设 §4 逐字）。
    for (core::u64 i = 0; i < state.keys.Size(); ++i) {
        const detail::MigratorKey key = state.keys[i];
        const bool covered = detail::ChainCoveredImpl(key.schema_id, key.from_ver,
                                                      detail::SchemaVersionCurrent(key.schema_id));
        if (!covered) {
            core::Log(core::LogLevel::Warn, "asset.migrator",
                      "迁移链缺口：schema={:#x} from={}（启动期警告，非失败——详设 §4）",
                      key.schema_id, key.from_ver);
        }
    }
    state.frozen.store(true, std::memory_order_release); // 冻结（运行期只读栅栏）
    state.inited = true;
}

void MigratorShutdown() noexcept {
    if (detail::g_migrator_instance == nullptr) {
        return; // 幂等（未构造/已收口 no-op）
    }
    detail::MigratorState& state = *detail::g_migrator_instance;
    state.frozen.store(false, std::memory_order_release);
    state.table.Clear();      // 注册表节点归还引擎堆（Tag=Asset，进程级关停释放）
    state.chain_cache.Clear();
    state.keys.Clear();       // 键登记清空（Clear 保留缓冲；紧随显式析构整实例收口）
    state.inited = false;
    // M-DEF-1 方向 a：实例收口内聚于 Shutdown 单点——容器缓冲（HashMap 表 +
    // Vector 键登记，含 Clear 保留段）在本调用点（堆存活期内）经析构全量
    // MemFree 归还；此后静态存储零析构（placement new 形态无 __cxa_finalize
    // 钩子），悬垂 arena 指针路径结构性消除。调用时序契约 = AS-11 AssetShutdown
    // 编排（堆存活期内）——与既有清表时序同一单点，无新增编排面。
    state.~MigratorState();
    detail::g_migrator_instance = nullptr;
}

// ---- 注册落库（AS-11 RegisterMigrator 下发面）------------------------------------

core::ErrorCode RegisterMigratorStorage(core::u32 schema_id, core::u32 from_ver, core::u32 to_ver,
                                        MigratorFn fn) {
    detail::MigratorState& state = detail::MigratorRegistryState();
    if (state.frozen.load(std::memory_order_acquire)) {
        // 重注册仅初始化期（详设 §2.9 口径）：DEBUG 断言 + RELEASE 具名拒绝（不静默）。
        KASSERT(false, "RegisterMigratorStorage 于冻结后调用（重注册仅初始化期，详设 §2.9）");
        core::Log(core::LogLevel::Warn, "asset.migrator",
                  "RegisterMigratorStorage 拒绝：注册表已冻结（schema={:#x}）", schema_id);
        return kErrorAssetInvalidParam;
    }
    return detail::RegisterMigratorStorageImpl(state, schema_id, from_ver, to_ver, fn);
}

// ---- 链执行（AS-3 解码前 [IO] 调用位）--------------------------------------------

core::Result<core::OwnedBuffer> RunMigrationChain(core::u32 schema_id, core::u32 from_ver,
                                                  core::OwnedBuffer blob) {
    const core::u32 vcur = detail::SchemaVersionCurrent(schema_id);
    if (vcur == 0 || from_ver > vcur) {
        blob.Free(); // Err 路径入参缓冲由本叶释放（所有权已移交，防泄漏）
        return core::MakeErr<core::OwnedBuffer>(
            kErrorAssetMigratorMissing,
            "RunMigrationChain 链缺失：未知 schema 或版本超 vCurrent（无法迁移至当前版本）");
    }
    if (from_ver == vcur) {
        return core::MakeOk(std::move(blob)); // 直通零拷贝（重复加载不二次迁移）
    }

    detail::MigratorState& state = detail::MigratorRegistryState();
    core::FrameArena scratch; // 逐次调用内建 scratch【D3】；禁跨任务持有由生命周期满足
    if (!scratch.Init(detail::kMigratorScratchBytes)) {
        blob.Free();
        return core::MakeErr<core::OwnedBuffer>(
            kErrorAssetMigrationFailed, "RunMigrationChain scratch 初始化失败（资源不足归入执行失败）");
    }

    core::OwnedBuffer cur = std::move(blob);
    for (core::u32 v = from_ver; v < vcur; ++v) { // 逐级 vN→vN+1，不跳步（结构保证）
        const detail::MigratorEntry* entry = state.table.Find(detail::MigratorKey{schema_id, v});
        if (entry == nullptr) {
            cur.Free();
            char ctx[160]; // MakeErr ctx 预格式化（2 参签名，无格式化形参）
            std::snprintf(ctx, sizeof(ctx),
                          "RunMigrationChain 链缺失：相邻级未注册（schema=0x%x 缺 v%u->v%u）",
                          static_cast<unsigned>(schema_id), static_cast<unsigned>(v),
                          static_cast<unsigned>(v + 1u));
            return core::MakeErr<core::OwnedBuffer>(kErrorAssetMigratorMissing, ctx);
        }
        core::Result<core::OwnedBuffer> step =
            entry->fn(std::span<const core::u8>{cur.data, cur.size}, scratch);
#ifndef NDEBUG
        if (step.IsOk()) {
            KASSERT(step.value.tag == core::MemTag::Asset,
                    "MigratorFn 输出 Tag 契约违例（须 Tag=Asset，详设 §2 MigratorFn 行）");
        }
#endif
        if (step.IsErr()) {
            cur.Free();
            char ctx[192]; // MakeErr ctx 预格式化（2 参签名，无格式化形参）
            std::snprintf(ctx, sizeof(ctx),
                          "RunMigrationChain 执行失败（schema=0x%x 级 v%u->v%u 深层码=0x%x）",
                          static_cast<unsigned>(schema_id), static_cast<unsigned>(v),
                          static_cast<unsigned>(v + 1u), static_cast<unsigned>(step.error));
            return core::MakeErr<core::OwnedBuffer>(kErrorAssetMigrationFailed, ctx);
        }
        cur.Free();          // 旧级缓冲归还（M-1 方案 A：逐级新缓冲，一次性移交）
        cur = std::move(step.value);
        scratch.Reset();     // 级间 scratch 复位（中间临时不跨级持有，禁跨任务持有口径）
    }
    return core::MakeOk(std::move(cur)); // 终态 vCurrent 缓冲一次性移交调用链
}

// ---- 诊断面与 AS-3 快速判定位 ------------------------------------------------------

bool QueryChainComplete(core::u32 schema_id, core::u32 from_ver, core::u32 to_ver) {
    if (from_ver > to_ver) {
        return false; // 非法区间
    }
    return detail::ChainCoveredImpl(schema_id, from_ver, to_ver);
}

bool ChainCovered(core::u32 schema_id, core::u32 from_ver) noexcept {
    const core::u32 vcur = detail::SchemaVersionCurrent(schema_id);
    if (vcur == 0 || from_ver > vcur) {
        return false; // 缺省直达失败路径（AS-3 分流，详设 §2）
    }
    if (from_ver == vcur) {
        return true; // 直通语义（零二次迁移）
    }
    detail::MigratorState& state = detail::MigratorRegistryState(); // HashMap::Find 非只读面（只读并发安全由冻结栅栏承接）
    if (core::u8* bit = state.chain_cache.Find(detail::MigratorKey{schema_id, from_ver})) {
        return *bit != 0; // O(1) 位图查询（详设 §3 ChainCache）
    }
    return false; // 起点未登记 → 链缺失（缺省直达失败路径）
}

} // namespace engine::asset
