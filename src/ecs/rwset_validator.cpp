// =============================================================================
// ECS-8 读写集校验器（rwset_validator）—— 实现
// 详设：docs/ecs/rwset_validator_detailed_design.md（v1.2 冻结，ECS-R05 v1.6 联动）
// 启动期校验范围（v1.2 权威边界表，详设 §1.1）：
//   可验证（仅凭 SystemDecl）→ 0003 启动失败：①引用组件 ID 未注册（ECS-3 查证）；
//     ②声明读写集为空但声明了单例访问；③闭包相交 → 串行组划分；④声明结构非法
//   不可验证（访问级）→ DEBUG ObserveRwsetAccess 断言 + RELEASE 受限接口封闭
// 预算：ValidateStartup 启动期一次性 <10ms；O(系统数²) 两两相交（F8-1 候选口径）
// =============================================================================

#include "rwset_validator.hpp"

#include "component_registry.hpp" // ECS-3 IsRegistered 查证
#include "core/containers.hpp"
#include "core/memory.hpp"

namespace engine::ecs {

namespace {
// ---- 组件 ID 统一映射：单例与普通组件同池注册（F3-1 候选 A 口径）——WorldSingletonId
// 与 ComponentId 同为 FNV-1a16 分配的 u16 值，键域同构，无需偏移 ------------------
[[nodiscard]] inline u32 ComponentKey(ComponentId id) noexcept { return id; }
[[nodiscard]] inline u32 SingletonKey(WorldSingletonId id) noexcept { return id; }

// ---- 声明 ID 集合（定长位集；键域 = u16 ComponentId 全空间 65536 位）------------
struct DeclIdSet {
    static constexpr u32 kWords = 1024; // 65536 位 / 64
    u64 words[kWords] = {};

    void Set(u32 key) noexcept {
        if (key < kWords * 64) {
            words[key / 64] |= u64{1} << (key % 64);
        }
    }
    [[nodiscard]] bool Test(u32 key) const noexcept {
        return key < kWords * 64 && ((words[key / 64] >> (key % 64)) & 1u) != 0;
    }
    [[nodiscard]] bool Intersects(const DeclIdSet& other) const noexcept {
        for (u32 i = 0; i < kWords; ++i) {
            if ((words[i] & other.words[i]) != 0) {
                return true;
            }
        }
        return false;
    }
    [[nodiscard]] u32 Count() const noexcept {
        u32 n = 0;
        for (u64 w : words) {
            while (w != 0) {
                w &= w - 1;
                ++n;
            }
        }
        return n;
    }
};

struct DeclView { // 单系统的声明展开视图（校验中间态，调用期有效——本叶不持有）
    SystemId id;
    DeclIdSet read;
    DeclIdSet write;
};

void BuildDeclView(const SystemDecl& decl, DeclView& out) noexcept {
    out.id = decl.systemId;
    // 分配器复用语义安全：views 数组经 MemAlloc 可能拿到脏块（前面用例复用），
    // 位集必须先清零再置位——否则脏位导致 Intersects 恒真、组划分塌缩为单组。
    out.read = DeclIdSet{};
    out.write = DeclIdSet{};
    for (u64 i = 0; i < decl.read.count; ++i) {
        out.read.Set(ComponentKey(decl.read.data[i]));
    }
    for (u64 i = 0; i < decl.write.count; ++i) {
        out.write.Set(ComponentKey(decl.write.data[i]));
    }
    for (u64 i = 0; i < decl.singletonRead.count; ++i) {
        out.read.Set(SingletonKey(decl.singletonRead.data[i]));
        out.write.Set(SingletonKey(decl.singletonRead.data[i])); // 单例读并写域（读-写相交判定口径）
    }
    for (u64 i = 0; i < decl.singletonWrite.count; ++i) {
        out.write.Set(SingletonKey(decl.singletonWrite.data[i]));
    }
}

// ---- 并查集（串行组划分 = 冲突图连通分量，F8-2 当前默认口径）--------------------
struct DisjointSet {
    explicit DisjointSet(u32 n) : parent(core::MemTag::ECS, n), rank(core::MemTag::ECS, n) {
        // 契约修正：Vector(MemTag, cap) 只预留容量、size_=0（containers §2 冻结面），
        // 成员建立必须经 Push；构造期分配失败 → Push 失败 → size<n，
        // 由 IsValid()（Data()==nullptr 探针）拦截至 OOM 失败路径，不触碰非法索引。
        for (u32 i = 0; i < n; ++i) {
            parent.Push(i);
            rank.Push(u8{0});
        }
    }
    [[nodiscard]] bool IsValid() const noexcept {
        // const 只读：core::Vector 无 const Data()（containers.hpp v1.1 冻结面）——
        // const_cast 仅消解 const 性，本接口不改写（nullptr 探针语义不变）
        return const_cast<core::Vector<u32>&>(parent).Data() != nullptr &&
               const_cast<core::Vector<u8>&>(rank).Data() != nullptr;
    }
    [[nodiscard]] u32 Find(u32 x) noexcept {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]]; // 路径压缩
            x = parent[x];
        }
        return x;
    }
    void Union(u32 a, u32 b) noexcept {
        u32 ra = Find(a);
        u32 rb = Find(b);
        if (ra == rb) {
            return;
        }
        if (rank[ra] < rank[rb]) {
            parent[ra] = rb;
        } else if (rank[ra] > rank[rb]) {
            parent[rb] = ra;
        } else {
            parent[rb] = ra;
            ++rank[ra];
        }
    }
    core::Vector<u32> parent;
    core::Vector<u8> rank;
};

void FreeReportBuffers(ValidationReport& report) noexcept {
    core::MemFree(report.flat);
    core::MemFree(report.groupBegin);
    core::MemFree(report.pairs);
    report.flat = nullptr;
    report.groupBegin = nullptr;
    report.pairs = nullptr;
    report.groupCount = 0;
    report.flatCount = 0;
    report.pairCount = 0;
}
} // namespace

core::Result<void> CheckSingletonCoverage(const SystemDecl& decl) {
    // 单例访问必须纳入声明（父 §2.5 C6 裁决方向）：singletonRead/singletonWrite
    // 内部一致性——同单例不得同时声明读写（声明冲突 = 0003）。
    DeclIdSet readSingletons;
    DeclIdSet writeSingletons;
    for (u64 i = 0; i < decl.singletonRead.count; ++i) {
        readSingletons.Set(decl.singletonRead.data[i]);
    }
    for (u64 i = 0; i < decl.singletonWrite.count; ++i) {
        if (readSingletons.Test(decl.singletonWrite.data[i])) {
            return core::MakeErr<void>(kErrorEcsWriterSetIncomplete, "单例同声明读写（声明冲突）");
        }
        writeSingletons.Set(decl.singletonWrite.data[i]);
    }
    return core::MakeOk();
}

ValidationReport ValidateStartup(Span<const SystemDecl> decls) {
    ValidationReport report;
    report.verdict = core::MakeOk();
    const u32 n = static_cast<u32>(decls.count);
    if (n == 0) {
        return report; // 零系统：合法空结论（详设 §8 边界）
    }
    ComponentRegistry& registry = ComponentRegistry::Get();

    // ---- 声明层校验①④：结构非法（空 systemId）/ 引用未注册 ID → 0003 ------------
    for (u32 i = 0; i < n; ++i) {
        const SystemDecl& d = decls.data[i];
        if (!d.systemId.IsValid()) {
            report.verdict = core::MakeErr<void>(kErrorEcsWriterSetIncomplete, "空 systemId（声明结构非法）");
            return report;
        }
        for (u64 r = 0; r < d.read.count; ++r) {
            if (!registry.IsRegistered(d.read.data[r])) {
                report.verdict = core::MakeErr<void>(kErrorEcsWriterSetIncomplete, "read 引用未注册组件 ID");
                return report;
            }
        }
        for (u64 w = 0; w < d.write.count; ++w) {
            if (!registry.IsRegistered(d.write.data[w])) {
                report.verdict = core::MakeErr<void>(kErrorEcsWriterSetIncomplete, "write 引用未注册组件 ID");
                return report;
            }
        }
        // ---- 声明层校验②：读写集为空但声明了单例访问（单例漏纳入，v1.2 边界表）--
        const bool declaresSingletons = d.singletonRead.count > 0 || d.singletonWrite.count > 0;
        if (d.read.count == 0 && d.write.count == 0 && declaresSingletons) {
            report.verdict = core::MakeErr<void>(kErrorEcsWriterSetIncomplete,
                                                 "读写集为空但声明了单例访问（单例漏纳入）");
            return report;
        }
        if (CheckSingletonCoverage(d).IsErr()) {
            report.verdict = core::MakeErr<void>(kErrorEcsWriterSetIncomplete, "单例覆盖校验失败");
            return report;
        }
    }

    // ---- 声明展开 + 闭包相交（读写集闭包相交即串行——v1 串行规则：写∩(读∪写) ≠ ∅）--
    auto* views = static_cast<DeclView*>(core::MemAlloc(sizeof(DeclView) * n, 64, core::MemTag::ECS));
    if (views == nullptr) {
        report.verdict = core::MakeErr<void>(kErrorOutOfMemory, "校验中间态分配（无降级校验路径）");
        return report;
    }
    for (u32 i = 0; i < n; ++i) {
        BuildDeclView(decls.data[i], views[i]);
    }

    DisjointSet groups(n);
    if (!groups.IsValid()) {
        core::MemFree(views);
        report.verdict = core::MakeErr<void>(kErrorOutOfMemory, "并查集分配（无降级校验路径，详设 §5）");
        return report;
    }
    u32 pairCap = n * 2;
    auto* pairs = static_cast<ConflictPair*>(core::MemAlloc(sizeof(ConflictPair) * pairCap, 64,
                                                            core::MemTag::ECS));
    u32 pairCount = 0;
    if (pairs == nullptr) {
        core::MemFree(views);
        report.verdict = core::MakeErr<void>(kErrorOutOfMemory, "冲突对缓冲分配");
        return report;
    }
    for (u32 a = 0; a < n; ++a) {
        for (u32 b = a + 1; b < n; ++b) {
            const bool conflict = views[a].write.Intersects(views[b].read) ||
                                  views[a].write.Intersects(views[b].write) ||
                                  views[b].write.Intersects(views[a].read);
            if (!conflict) {
                continue;
            }
            groups.Union(a, b);
            if (pairCount < pairCap) { // 诊断信息全量收集（F8-5 候选口径：只报首个 vs 全量）
                pairs[pairCount++] = ConflictPair{views[a].id, views[b].id};
            }
        }
    }
    core::MemFree(views);

    // ---- 串行组输出：连通分量分组（组内按输入序稳定）----------------------------
    auto* groupOf = static_cast<u32*>(core::MemAlloc(sizeof(u32) * n, 64, core::MemTag::ECS));
    if (groupOf == nullptr) {
        core::MemFree(pairs);
        report.verdict = core::MakeErr<void>(kErrorOutOfMemory, "串行组划分缓冲分配");
        return report;
    }
    u32 groupCount = 0;
    for (u32 i = 0; i < n; ++i) { // 根 → 组号映射（O(n²)，系统规模数百内可忽略）
        const u32 root = groups.Find(i);
        bool found = false;
        for (u32 j = 0; j < groupCount; ++j) {
            if (groupOf[j] == root) {
                found = true;
                break;
            }
        }
        if (!found) {
            groupOf[groupCount++] = root;
        }
    }
    report.flat = static_cast<SystemId*>(core::MemAlloc(sizeof(SystemId) * n, 64, core::MemTag::ECS));
    report.groupBegin = static_cast<u32*>(core::MemAlloc(sizeof(u32) * (groupCount + 1), 64,
                                                         core::MemTag::ECS));
    if (report.flat == nullptr || report.groupBegin == nullptr) {
        core::MemFree(groupOf);
        core::MemFree(pairs);
        FreeReportBuffers(report);
        report.verdict = core::MakeErr<void>(kErrorOutOfMemory, "ValidationReport 缓冲分配");
        return report;
    }
    report.pairs = pairs;
    report.pairCount = pairCount;
    // 组内成员：按输入序追加（稳定序，F8-2 当前默认口径）
    report.groupBegin[0] = 0;
    for (u32 g = 0; g < groupCount; ++g) {
        u32 cursor = report.groupBegin[g];
        for (u32 i = 0; i < n; ++i) {
            if (groups.Find(i) == groupOf[g]) {
                report.flat[cursor++] = decls.data[i].systemId;
            }
        }
        report.groupBegin[g + 1] = cursor;
    }
    report.groupCount = groupCount;
    report.flatCount = n;
    core::MemFree(groupOf);
    return report;
}

void ValidatorFreeReport(ValidationReport& report) noexcept {
    FreeReportBuffers(report);
    report.verdict = core::MakeOk();
}

ValidationReport ValidateParallelWrite(Span<const SystemDecl> decls) {
    // M8 升级落点（义务②，E-ARB-5 方案 A）：v1 不调用——实现先等于 ValidateStartup
    // 口径（写-写/写-读相交均入串行组；F8-3 当前倾向口径），升级仅扩展本叶内部。
    return ValidateStartup(decls);
}

#ifndef NDEBUG
void ObserveRwsetAccess(const SystemDecl& decl, ComponentId component, bool isWrite) {
    // DEBUG 运行期观测（v1.2 §2.2/§2.6）：访问未声明组件 → 可观测 + 断言。
    // 声明副本由调用侧（ECS-9 插桩点）就地传入——本叶不持有、不缓存（W2 口径）。
    bool declared = false;
    for (u64 i = 0; i < decl.read.count; ++i) {
        if (decl.read.data[i] == component) {
            declared = true;
            break;
        }
    }
    if (!declared) {
        for (u64 i = 0; i < decl.write.count; ++i) {
            if (decl.write.data[i] == component) {
                declared = true;
                break;
            }
        }
    }
    if (!declared) {
        core::Log(core::LogLevel::Error, "ecs.rwset",
                  "ObserveRwsetAccess：系统 {} 访问未声明组件 {}（write={}）——读写一致性违规（ECS-R05）",
                  decl.systemId.value, component, isWrite);
        core::detail::AssertFail(core::LogLevel::Error, "ObserveRwsetAccess", "declared", __FILE__,
                                 __LINE__, "运行期读写一致性观测命中（父 §2.5 第一条）");
    }
}
#endif

namespace detail {
// 契约头 detail 转发（定义落点归 ECS-8；调用方为契约头内联 ChunkView::FieldImpl——
// 该定义不引入 ECS-6 → ECS-8 文件级 include 边，链接期解析）
void ObserveRwsetAccessImpl(const SystemDecl& decl, ComponentId component, bool isWrite) noexcept {
    ObserveRwsetAccess(decl, component, isWrite);
}
} // namespace detail

} // namespace engine::ecs
