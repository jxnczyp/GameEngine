// =============================================================================
// Scene S-5b 序列化编排/迁移/快照（level_ops）· 叶子实现（level_ops.cpp）
// 权威契约 = docs/scene/level_ops_detailed_design.md（v1.1，已冻结落卷）——逐节对账，
//           不裁剪不改写；公共契约头 = include/scene/level_ops.hpp
// 职责：序列化的实体级编排者——SerializeLevel/DeserializeLevel 实体遍历与组件分发、
//       迁移器注册表与链式迁移执行（逐级不跳步）、Play 快照
//       （SnapshotWorld/RestoreWorld 单 CommandBuffer flush 原子事务）。
// 线程：全部 [Game]（结构变更唯一合法通道 = CommandBuffer 入队，ECS-R04；
//       迁移器注册 [Game] 初始化期，DEBUG 单线程断言）。
// 内存：解码/编码临时经瞬态 FrameArena（MEM-R02 用完即弃；溢出降级 GeneralHeap，
//       C-ARB-2）；迁移器注册表进程级存续（详设 §4.4 关停后保留，Tag=Scene）。
// IR 承载 = codec NodeTree v1.1（root 主指针 + arena 回指；构建面 = TreeNode 9 API
//       arena 承载增量构建；解码产物 build_arena=null 只读——Set*/AddChild 拒绝）。
//       叶内约定两侧自洽：实体="entity"、组件子节点="component"（kv 匿名块
//       {"id"=十进制} + 字节块 {"data"=POD 原始内存}）、根="root"；未知节点透传
//       跳过（codec §5）。版本头 = 双载体原语（文本/二进制对称，§4 组合口径）。
// 禁边：无任何向下游出边（S-5b→S-2 反向出边禁令维持）；共享分发器唯一归属本叶
//       （S-5b-ARB-4 方案 A，S-2 单向消费 DispatchLevelIr）。
// 闸门注记：编译与测试由主会话执行（本叶不写测试，test-writer 按详设 §8 另派）；
//       本版为簇 scene-B 返修第 2 轮（对齐 codec v1.1 构建面/双载体版本头契约）。
// =============================================================================

#include "scene/level_ops.hpp"

#include <cstdint>
#include <cstring>
#include <thread>

namespace engine::scene {
namespace {

// ---- 叶内常量（实现定案，随交付报告登记）--------------------------------------
// 瞬态 IR arena 容量（溢出降级 GeneralHeap Tag=PerFrame，C-ARB-2；序列化为低频
// 路径不受 MEM-R05 稳态零分配约束）。
inline constexpr core::u64 kIrArenaBytes = 1u << 20;
// 子树/IR 遍历深度护栏（超过 = 结构异常显式失败，不静默截断——codec §5 同口径；
// 解码侧 codec kMaxParseDepth=64 先行兜底，本护栏为构建/分发侧独立防线）。
inline constexpr core::u32 kMaxIrDepth = 256;

// ---- IR 节点命名约定（叶内两侧自洽；NodeTree 非实体语义，codec §3）-------------
inline constexpr std::string_view kNodeEntity = "entity";      // 实体节点（嵌套 = 层级）
inline constexpr std::string_view kNodeComponent = "component"; // 组件子节点
inline constexpr std::string_view kNodeRoot = "root";          // 树根节点名
inline constexpr std::string_view kKeyComponentId = "id";      // 组件节点 kv 键（十进制 u64）
inline constexpr std::string_view kKeyData = "data";           // 组件节点字节块名（POD 原始内存）

// ---- 结构组件排外面（层级/根集 = 结构数据：经冻结布局重建，不消费字节块）--------
// RootSet 为派生结构不参与序列化（scene_hierarchy.h §2 冻结面注记）。
bool IsStructuralComponent(ecs::ComponentId id) noexcept {
    return id == ecs::ComponentTraits<HierarchyPayload>::kId ||
           id == ecs::ComponentTraits<RootSetPayload>::kId;
}

// ---- 未序列化组件告警计数（丢数据显式化，详设 §5；清单经 Warn 日志通道承载）----
core::u32 g_unserializedSkipCount = 0;
void UnserializedWarn(core::u64 componentId, std::string_view where) noexcept {
    ++g_unserializedSkipCount;
    core::Log(core::LogLevel::Warn, "scene.level_ops",
              "未序列化组件跳过（componentId={} where={}）——丢数据显式化（详设 §5）",
              componentId, where);
}

// ---- 迁移器注册表（进程级存续，详设 §4.4；本叶唯一注册表，禁第二注册表）--------
core::u64 MigratorKey(core::u16 schemaId, core::u16 from, core::u16 to) noexcept {
    return (core::u64{schemaId} << 32) | (core::u64{from} << 16) | core::u64{to};
}

struct MigratorRegistry {
    core::HashMap<core::u64, MigrateFn> map{core::MemTag::Scene, 16}; // 装载因子 3/4 自动倍增
#ifndef NDEBUG
    std::thread::id owner{}; // 初始化期单线程断言（详设 §8 并发行）
    bool ownerSet = false;
#endif
};

MigratorRegistry& Registry() noexcept {
    static MigratorRegistry registry; // 函数局部 static：进程级存续（关停后保留）
    return registry;
}

// ---- 注册组件面收集（u16 全空间单次探测；只读探测面 = 公共 IsRegistered/Describe）
struct RegEntry {
    ecs::ComponentId id = 0;
    core::u32 size = 0;
    bool serializable = false;
};

core::u32 CollectRegistered(core::FrameArena& arena, RegEntry** outEntries) noexcept {
    *outEntries = nullptr;
    const core::u32 total = ecs::RegisteredCount();
    if (total == 0) {
        return 0;
    }
    RegEntry* entries = static_cast<RegEntry*>(arena.Alloc(sizeof(RegEntry) * total, alignof(RegEntry)));
    if (entries == nullptr) {
        return 0; // arena OOM：调用方以 total>0 && out==nullptr 判别
    }
    core::u32 n = 0;
    for (core::u32 v = 0; v <= 0xFFFFu && n < total; ++v) {
        const auto id = static_cast<ecs::ComponentId>(v);
        if (!ecs::IsRegistered(id)) {
            continue;
        }
        const ecs::ComponentInfo* info = ecs::Describe(id);
        if (info != nullptr) {
            entries[n++] = RegEntry{id, info->size, info->serializable};
        }
    }
    *outEntries = entries;
    return n;
}

// ---- 序列化子树构建（S-1 层级结构只读访问 → TreeNode 构建面，codec v1.1 §4）----
// 构建面 = codec 唯一通道：AddChild 返回 arena 主节点指针（别名稳定）；SetU64/
// SetBlock 失败 = arena 耗尽/非法宿主（透传调用方，§5 显式失败）。
struct SerializeFilter {
    const RegEntry* entries = nullptr;
    core::u32 count = 0;
};

// 深度先序：实体节点 = AddChild("entity")；组件 = 子节点 "component"（kv 匿名块
// {"id"=十进制} + 字节块 {"data"=POD 原始内存 arena 拷贝，MEM-R08——ECS-R02 注册期
// 门槛保证 trivially-copyable}）；子实体经 S-1 HierarchyPayload 邻接链递归嵌套。
core::ErrorCode SerializeEntitySubtree(ecs::World& world, ecs::Entity e, TreeNode* parentNode,
                                       core::FrameArena& arena, const SerializeFilter& filter,
                                       core::u32 depth) {
    if (depth > kMaxIrDepth) {
        core::Log(core::LogLevel::Error, "scene.level_ops",
                  "序列化子树深度超出护栏（{}）——结构异常显式失败", kMaxIrDepth);
        return kErrorSceneInvalidParam;
    }
    TreeNode* node = parentNode->AddChild(arena, kNodeEntity);
    if (node == nullptr) {
        return ecs::kErrorOutOfMemory;
    }
    for (core::u32 i = 0; i < filter.count; ++i) {
        const RegEntry& re = filter.entries[i];
        if (IsStructuralComponent(re.id)) {
            continue; // 结构组件经层级 API/冻结布局重建（根集亦为派生结构）
        }
        if (!ecs::WorldHasComponent(world, e, re.id)) {
            continue;
        }
        if (!re.serializable) {
            UnserializedWarn(re.id, "serialize"); // 钩子缺失：字段跳过 + Warn（不失败）
            continue;
        }
        const void* p = ecs::WorldFieldRead(world, e, re.id, re.size);
        if (p == nullptr) {
            continue; // 防御：Has/Read 窗口内不一致（理论不可达）
        }
        TreeNode* comp = node->AddChild(arena, kNodeComponent);
        if (comp == nullptr || !comp->SetU64(kKeyComponentId, re.id) ||
            (re.size > 0 && !comp->SetBlock(kKeyData, p, re.size))) {
            return ecs::kErrorOutOfMemory; // 构建面失败 = arena 耗尽/非法宿主（codec §5）
        }
    }
    const HierarchyPayload* h = world.Get<HierarchyPayload>(e);
    if (h == nullptr) {
        return core::kErrorOk; // 未挂接实体（无层级组件）：子树终止
    }
    for (ecs::Entity c = h->firstChild; c.IsValid();) {
        const HierarchyPayload* hc = world.Get<HierarchyPayload>(c);
        const core::ErrorCode ec = SerializeEntitySubtree(world, c, node, arena, filter, depth + 1);
        if (ec != core::kErrorOk) {
            return ec;
        }
        c = (hc != nullptr) ? hc->next : ecs::Entity::Null(); // 链断防御终止
    }
    return core::kErrorOk;
}

// 树根：TreeNode::Create 主指针 + NodeTree{root, &arena} 取视图；children = 根实体
// 子树序（构建完成后即可编码——codec §4 组合口径）。
core::Result<NodeTree> BuildLevelTree(ecs::World& world, const ecs::Entity* roots,
                                      core::u32 rootCount, core::FrameArena& arena,
                                      const SerializeFilter& filter) {
    TreeNode* rootNode = TreeNode::Create(arena, kNodeRoot);
    if (rootNode == nullptr) {
        return core::Result<NodeTree>{ecs::kErrorOutOfMemory};
    }
    for (core::u32 i = 0; i < rootCount; ++i) {
        if (!roots[i].IsValid() || !world.IsAlive(roots[i])) {
            return core::Result<NodeTree>{kErrorSceneInvalidParam}; // 悬垂根：显式失败
        }
        const core::ErrorCode ec = SerializeEntitySubtree(world, roots[i], rootNode, arena, filter, 0);
        if (ec != core::kErrorOk) {
            return core::Result<NodeTree>{ec};
        }
    }
    return core::MakeOk(NodeTree{rootNode, &arena});
}

// ---- IR 实体表收集（分发 Pass1：全树结构校验先于任何入队——不产出半截实体集）----
// parent/next/firstChild = 实体表索引（-1 = 无；core 无符号别名不含 i32，直接
// std::int32_t——交付报告登记）。arena 倍增承载（单遍收集，无计数预遍历）。
struct IrEntity {
    const TreeNode* node = nullptr;
    std::int32_t parent = -1;
    std::int32_t next = -1;
    std::int32_t firstChild = -1;
    core::u32 depth = 0;
};

// 组件子节点单遍行走（分发两遍式共享同一走树逻辑）：enqueue=false 仅校验 + 告警
// 计数（未注册 → 跳过 + Warn，不失败；id 非法/块长不匹配/结构组件入文 →
// InvalidParam 显式失败）；enqueue=true 入队（须已通过 Pass1——异常项防御性跳过）。
core::ErrorCode WalkComponents(const TreeNode& entityNode, bool enqueue,
                               ecs::CommandBuffer* commands, ecs::Entity handle,
                               const char* where) {
    for (TreeNode* const compPtr : entityNode.children) {
        const TreeNode& comp = *compPtr;
        if (comp.Name() != kNodeComponent) {
            continue; // 子实体节点/未知节点：本遍不消费（保留透传，codec §5）
        }
        core::u64 id = 0;
        if (!comp.FindU64(kKeyComponentId, &id) || id > 0xFFFFu) {
            return kErrorSceneInvalidParam; // 组件 id 非法/缺失（损坏输入显式失败）
        }
        const auto cid = static_cast<ecs::ComponentId>(id);
        if (IsStructuralComponent(cid)) {
            return kErrorSceneInvalidParam; // 结构组件禁入文件（序列化侧恒排除）
        }
        const ecs::ComponentInfo* info = ecs::IsRegistered(cid) ? ecs::Describe(cid) : nullptr;
        if (info == nullptr) {
            if (!enqueue) {
                UnserializedWarn(id, where); // serializer 钩子/类型缺失：跳过 + Warn
            }
            continue;
        }
        core::u64 blockSize = 0;
        const void* block = comp.FindBlock(kKeyData, &blockSize);
        const bool sizeOk = (info->size > 0) ? (block != nullptr && blockSize == info->size)
                                             : (block == nullptr); // tag 禁携带字节块
        if (!sizeOk) {
            return kErrorSceneInvalidParam; // 数据块缺失/块长不匹配 = 结构非法
        }
        if (enqueue) { // tag 组件（零尺寸）：仅结构存在性入队（值域为空）
            ecs::detail::CmdBufferAddImpl(*commands, handle, cid, block,
                                          static_cast<core::u32>(info->size));
        }
    }
    return core::kErrorOk;
}

core::ErrorCode CollectEntityNodes(const TreeNode& parent, std::int32_t parentIdx,
                                   core::u32 depth, core::FrameArena& arena, IrEntity** list,
                                   core::u32* count, core::u32* cap, const char* where) {
    if (depth > kMaxIrDepth) {
        core::Log(core::LogLevel::Error, "scene.level_ops",
                  "IR 嵌套深度超出护栏（{}）——结构异常显式失败", kMaxIrDepth);
        return kErrorSceneInvalidParam;
    }
    std::int32_t prev = -1;
    for (TreeNode* const childPtr : parent.children) {
        const TreeNode& child = *childPtr;
        if (child.Name() != kNodeEntity) {
            continue; // 未知节点保留透传
        }
        const core::ErrorCode vc = WalkComponents(child, false, nullptr, ecs::Entity::Null(), where);
        if (vc != core::kErrorOk) {
            return vc;
        }
        if (*count == *cap) { // arena 倍增扩容（旧表内容 memcpy 迁移，POD 块拷贝）
            const core::u32 nextCap = (*cap == 0) ? 64u : (*cap * 2);
            IrEntity* fresh = static_cast<IrEntity*>(arena.Alloc(sizeof(IrEntity) * nextCap, alignof(IrEntity)));
            if (fresh == nullptr) {
                return ecs::kErrorOutOfMemory;
            }
            if (*count > 0) {
                std::memcpy(fresh, *list, sizeof(IrEntity) * *count);
            }
            *list = fresh;
            *cap = nextCap;
        }
        const core::u32 idx = (*count)++;
        (*list)[idx] = IrEntity{&child, parentIdx, -1, -1, depth};
        if (prev >= 0) {
            (*list)[static_cast<core::u32>(prev)].next = static_cast<std::int32_t>(idx);
        } else if (parentIdx >= 0) {
            (*list)[static_cast<core::u32>(parentIdx)].firstChild = static_cast<std::int32_t>(idx);
        }
        prev = static_cast<std::int32_t>(idx);
        const core::ErrorCode cc = CollectEntityNodes(child, static_cast<std::int32_t>(idx),
                                                      depth + 1, arena, list, count, cap, where);
        if (cc != core::kErrorOk) {
            return cc;
        }
    }
    return core::kErrorOk;
}

} // namespace

// =============================================================================
// 迁移器注册（[Game] 初始化期；重复注册拒绝；DEBUG 单线程断言）
// =============================================================================
core::Result<void> RegisterMigrator(core::u16 schemaId, core::u16 fromVer, core::u16 toVer,
                                    MigrateFn fn) {
    MigratorRegistry& reg = Registry();
#ifndef NDEBUG
    if (!reg.ownerSet) {
        reg.owner = std::this_thread::get_id();
        reg.ownerSet = true;
    } else {
        KASSERT(std::this_thread::get_id() == reg.owner,
                "迁移器注册须于初始化期单线程执行（详设 §8 并发行）");
    }
#endif
    if (fn == nullptr || schemaId != kSceneSchemaId || fromVer >= toVer ||
        toVer != static_cast<core::u16>(fromVer + 1)) {
        // 逐级不跳步口径在注册面同约束（链式执行仅查询相邻级键——详设 §7）。
        return core::MakeErr<void>(kErrorSceneInvalidParam,
                                   "RegisterMigrator 参数非法（fn 空/schemaId 非 Scene 段/非相邻级）");
    }
    const core::u64 key = MigratorKey(schemaId, fromVer, toVer);
    if (reg.map.Find(key) != nullptr) {
        return core::MakeErr<void>(kErrorSceneInvalidParam,
                                   "迁移器重复注册同 (schemaId,fromVer,toVer)（详设 §8 拒绝语义）");
    }
    if (!reg.map.Insert(key, fn)) {
        return core::MakeErr<void>(ecs::kErrorOutOfMemory, "迁移器注册表插入失败（OOM）");
    }
    return core::MakeOk();
}

// =============================================================================
// 共享钩子分发器实现单元（S-5b-ARB-4 方案 A；S-2 经既有单向边消费）
// =============================================================================
core::Result<core::u32> DispatchLevelIr(const LevelIR& ir, ecs::CommandBuffer& commands) {
    if (ir.tree == nullptr || ir.tree->root == nullptr || ir.arena == nullptr) {
        return core::MakeErr<core::u32>(kErrorSceneInvalidParam, "LevelIR.tree/root/arena 为空");
    }
    if (ir.header.schemaId != kSceneSchemaId) {
        return core::MakeErr<core::u32>(kErrorSceneInvalidParam, "LevelIR.schemaId 非 Scene 格式");
    }
    ecs::World& world = ecs::ECS::GetWorld();
    core::FrameArena& arena = *ir.arena;

    // ---- Pass1：全树收集 + 结构校验（先于任何入队——不产出半截实体集，详设 §5）----
    IrEntity* list = nullptr;
    core::u32 count = 0;
    core::u32 cap = 0;
    const core::ErrorCode ec =
        CollectEntityNodes(*ir.tree->root, -1, 0, arena, &list, &count, &cap, "dispatch");
    if (ec != core::kErrorOk) {
        return core::Result<core::u32>{ec};
    }
    if (count == 0) {
        return core::MakeOk<core::u32>(0); // 空树（边界用例）
    }

    // ---- RootSet 容量预检（先于入队——挂根容量耗尽 = 显式 OOM，S-1 同口径）----
    core::u32 newRoots = 0;
    for (core::u32 i = 0; i < count; ++i) {
        newRoots += (list[i].parent < 0) ? 1u : 0u;
    }
    RootSetPayload roots{};
    if (const RootSetPayload* rs = world.GetSingletonRead<RootSetPayload>(); rs != nullptr) {
        roots = *rs;
    }
    if (roots.count + newRoots > kRootSetCapacity) {
        return core::MakeErr<core::u32>(ecs::kErrorOutOfMemory, "RootSet 容量耗尽（详设 §5 OOM 语义）");
    }

    // ---- Pass2：占位实体 + 组件字节块 + 层级/根集结构重建（全部经 CB 入队，ECS-R04）----
    ecs::Entity* handles = static_cast<ecs::Entity*>(arena.Alloc(sizeof(ecs::Entity) * count, alignof(ecs::Entity)));
    if (handles == nullptr) {
        return core::MakeErr<core::u32>(ecs::kErrorOutOfMemory, "实体句柄表 arena 分配失败");
    }
    for (core::u32 i = 0; i < count; ++i) {
        handles[i] = commands.CreateEntity(); // 占位句柄（flush 前不可用，ECS-7 §2.3）
    }
    for (core::u32 i = 0; i < count; ++i) {
        const IrEntity& ie = list[i];
        WalkComponents(*ie.node, true, &commands, handles[i], "dispatch");
        HierarchyPayload h{}; // S-1 冻结布局重建（邻接链/深度）
        h.parent = (ie.parent >= 0) ? handles[static_cast<core::u32>(ie.parent)] : ecs::Entity::Null();
        h.next = (ie.next >= 0) ? handles[static_cast<core::u32>(ie.next)] : ecs::Entity::Null();
        h.firstChild = (ie.firstChild >= 0) ? handles[static_cast<core::u32>(ie.firstChild)]
                                            : ecs::Entity::Null();
        h.depth = ie.depth;
        ecs::detail::CmdBufferAddImpl(commands, handles[i],
                                      ecs::ComponentTraits<HierarchyPayload>::kId, &h,
                                      sizeof(HierarchyPayload));
        if (ie.parent < 0) {
            roots.roots[roots.count++] = handles[i]; // 挂根（容量已预检）
        }
    }
    if (RootSetPayload* dst = world.GetSingleton<RootSetPayload>(); dst != nullptr) {
        *dst = roots; // 既有单例：值直写（S-1 WriteRoots 先例同口径——AddColumn 对已含列
                      // 幂等 no-op，SingletonAdd 通道会静默吞掉更新；占位句柄值在
                      // flush 后保持稳定，ECS-7 §2.3 值语义）
    } else {
        ecs::detail::CmdBufferSingletonAddImpl(commands, ecs::ComponentTraits<RootSetPayload>::kId,
                                               &roots, sizeof(RootSetPayload));
    }
    return core::MakeOk<core::u32>(count);
}

// =============================================================================
// 序列化（实体遍历 → 组件分发 → S-5a 单遍写出）
// =============================================================================
namespace {

// 公共主体：瞬态 arena 承载构建面；encode = 版本头先行写出 + S-5a 单遍编码
//（组合口径 §4：WriteSchemaVersionHeader → Encode*，双载体对称）。
template <typename EncodeFn>
core::Result<void> SerializeLevelCommon(ecs::Entity rootScope, FormatKind expectFormat,
                                        FormatKind format, EncodeFn&& encode) {
    if (format != expectFormat) {
        return core::MakeErr<void>(kErrorSceneInvalidParam, "Writer 形态与 FormatKind 不一致");
    }
    ecs::World& world = ecs::ECS::GetWorld();
    if (!rootScope.IsValid() || !world.IsAlive(rootScope)) {
        return core::MakeErr<void>(kErrorSceneInvalidParam, "rootScope 非法/悬垂（显式失败）");
    }
    core::FrameArena arena;
    if (!arena.Init(kIrArenaBytes)) {
        return core::MakeErr<void>(ecs::kErrorOutOfMemory, "序列化瞬态 arena 初始化失败");
    }
    RegEntry* entries = nullptr;
    const core::u32 regCount = CollectRegistered(arena, &entries);
    if (regCount == 0 && ecs::RegisteredCount() != 0) {
        arena.Shutdown();
        return core::MakeErr<void>(ecs::kErrorOutOfMemory, "注册组件面收集 arena 分配失败");
    }
    const core::Result<NodeTree> built =
        BuildLevelTree(world, &rootScope, 1, arena, SerializeFilter{entries, regCount});
    if (built.IsErr()) {
        arena.Shutdown();
        return core::Result<void>{built.error};
    }
    const core::Result<void> r = encode(built.value);
    arena.Shutdown();
    return r;
}

} // namespace

core::Result<void> SerializeLevel(ecs::Entity rootScope, TextWriter& writer, FormatKind format) {
    return SerializeLevelCommon(
        rootScope, FormatKind::TextDebug, format,
        [&writer](const NodeTree& t) -> core::Result<void> {
            const core::Result<void> hw =
                WriteSchemaVersionHeader(writer, SchemaVersionFields{kSceneSchemaId, kSceneFormatVersion});
            return hw.IsErr() ? hw : EncodeText(t, writer);
        });
}

core::Result<void> SerializeLevel(ecs::Entity rootScope, core::BinaryWriter& writer,
                                  FormatKind format) {
    return SerializeLevelCommon(
        rootScope, FormatKind::BinaryRuntime, format,
        [&writer](const NodeTree& t) -> core::Result<void> {
            const core::Result<void> hw =
                WriteSchemaVersionHeader(writer, SchemaVersionFields{kSceneSchemaId, kSceneFormatVersion});
            return hw.IsErr() ? hw : EncodeBinary(t, writer);
        });
}

// =============================================================================
// 反序列化（版本头校验 → 迁移链 → 解码 → 共享分发器）
// =============================================================================
namespace {

// 迁移链闭合预检（缺级 = MigratorMissing；先于解码——详设 §4 时序，文本/二进制
// 对称成立；CI 校验迁移链闭合使完整链下该路径对正常产物不可达，详设 §5）。
core::ErrorCode CheckMigrationChain(core::u16 fromVer) noexcept {
    for (core::u16 v = fromVer; v < kSceneFormatVersion; ++v) {
        const core::u64 key = MigratorKey(kSceneSchemaId, v, static_cast<core::u16>(v + 1));
        if (Registry().map.Find(key) == nullptr) {
            core::Log(core::LogLevel::Error, "scene.level_ops",
                      "迁移链缺失（v{}→v{}）——MigratorMissing 显式终态（不静默降级）", v, v + 1);
            return kErrorSceneMigratorMissing;
        }
    }
    return core::kErrorOk;
}

// 迁移链逐级应用（vN→vN+1 不跳步；失败码透传——原因链保留最深失败，详设 §5）。
core::ErrorCode ApplyMigrationChain(NodeTree& tree, core::FrameArena& arena, core::u16 fromVer) {
    for (core::u16 v = fromVer; v < kSceneFormatVersion; ++v) {
        const core::u64 key = MigratorKey(kSceneSchemaId, v, static_cast<core::u16>(v + 1));
        MigrateFn* fn = Registry().map.Find(key);
        if (fn == nullptr) {
            return kErrorSceneMigratorMissing; // 防御冗余（预检已覆盖）
        }
        const core::Result<void> r = (*fn)(tree, arena);
        if (r.IsErr()) {
            core::Log(core::LogLevel::Error, "scene.level_ops",
                      "迁移执行失败（v{}→v{}，code={:#x}）——原因链保留最深失败", v, v + 1, r.error);
            return r.error;
        }
    }
    return core::kErrorOk;
}

// 公共主体（文本/二进制对称）：版本头判定/迁移链在解码前完成（组合口径 §4）；
// 解码产物 + 分发经瞬态 arena（解码→迁移→钩子写入后即弃——IR 栈上中间产物语义，
// 详设 §3）。
template <typename DecodeFn>
core::Result<core::u32> DeserializeLevelCommon(SchemaVersionFields header, DecodeFn&& decode,
                                               ecs::CommandBuffer& commands) {
    if (header.schema_id != kSceneSchemaId) {
        return core::MakeErr<core::u32>(kErrorSceneInvalidParam, "schemaId 非 Scene 格式（0x0003）");
    }
    if (header.version > kSceneFormatVersion) {
        return core::MakeErr<core::u32>(kErrorSceneVersionMismatch,
                                        "文件版本新于运行时（提示编辑器重存，详设 §5）");
    }
    const core::ErrorCode chain = CheckMigrationChain(header.version);
    if (chain != core::kErrorOk) {
        return core::Result<core::u32>{chain};
    }
    core::FrameArena arena;
    if (!arena.Init(kIrArenaBytes)) {
        return core::MakeErr<core::u32>(ecs::kErrorOutOfMemory, "反序列化瞬态 arena 初始化失败");
    }
    core::Result<NodeTree> decoded = decode(arena);
    if (decoded.IsErr()) {
        arena.Shutdown();
        return core::Result<core::u32>{decoded.error}; // 损坏输入显式失败透传（S-5a 口径）
    }
    const core::ErrorCode migrated = ApplyMigrationChain(decoded.value, arena, header.version);
    if (migrated != core::kErrorOk) {
        arena.Shutdown();
        return core::Result<core::u32>{migrated};
    }
    const core::Result<core::u32> r = DispatchLevelIr(
        LevelIR{core::VersionedHeader{header.schema_id, header.version}, &decoded.value, &arena},
        commands);
    arena.Shutdown();
    return r;
}

} // namespace

core::Result<core::u32> DeserializeLevel(TextReader& reader, ecs::CommandBuffer& commands) {
    const core::Result<SchemaVersionFields> h = ReadSchemaVersionHeader(reader);
    if (h.IsErr()) {
        return core::Result<core::u32>{h.error}; // 版本头字段读取失败（Core 段透传）
    }
    return DeserializeLevelCommon(
        h.value, [&reader](core::FrameArena& a) { return DecodeText(reader, a); }, commands);
}

core::Result<core::u32> DeserializeLevel(core::BinaryReader& reader, ecs::CommandBuffer& commands) {
    const core::Result<SchemaVersionFields> h = ReadSchemaVersionHeader(reader);
    if (h.IsErr()) {
        return core::Result<core::u32>{h.error};
    }
    return DeserializeLevelCommon(
        h.value, [&reader](core::FrameArena& a) { return DecodeBinary(reader, a); }, commands);
}

// =============================================================================
// Play 快照（声明式集合，非模块特判；非持久化产物——禁跨版本承诺）
// =============================================================================
core::Result<void> SnapshotWorld(std::span<const ecs::ComponentId> serializableSet,
                                 core::BinaryWriter& writer) {
    ecs::World& world = ecs::ECS::GetWorld();
    core::FrameArena arena;
    if (!arena.Init(kIrArenaBytes)) {
        return core::MakeErr<void>(ecs::kErrorOutOfMemory, "快照瞬态 arena 初始化失败");
    }
    // 声明式集合 → 快照过滤面（结构组件恒排除——层级/根集经冻结布局重建）
    RegEntry* entries = nullptr;
    core::u32 n = 0;
    if (!serializableSet.empty()) {
        entries = static_cast<RegEntry*>(arena.Alloc(sizeof(RegEntry) * serializableSet.size(),
                                                     alignof(RegEntry)));
        if (entries == nullptr) {
            arena.Shutdown();
            return core::MakeErr<void>(ecs::kErrorOutOfMemory, "快照过滤面 arena 分配失败");
        }
        for (const ecs::ComponentId id : serializableSet) {
            if (IsStructuralComponent(id) || !ecs::IsRegistered(id)) {
                UnserializedWarn(id, "snapshot-set");
                continue;
            }
            const ecs::ComponentInfo* info = ecs::Describe(id);
            if (info != nullptr) {
                entries[n++] = RegEntry{id, info->size, true};
            }
        }
    } else {
        // 空集边界用例：全跳过 + 全量告警清单（详设 §8；S-5b-ARB-3 倾向 A 未落定前
        // 缺省语义不经本入口表达——空集显式传入仍为合法边界）
        const core::u32 m = CollectRegistered(arena, &entries);
        for (core::u32 i = 0; i < m; ++i) {
            if (!IsStructuralComponent(entries[i].id) && entries[i].serializable) {
                UnserializedWarn(entries[i].id, "snapshot-empty-set");
            }
        }
        entries = nullptr; // 空集 = 全跳过（清单仅告警，不参与过滤）
    }
    const ecs::Span<const ecs::Entity> rootSet = GetRootEntities(); // [Any] 根集快照（当帧有效）
    const core::Result<NodeTree> built =
        BuildLevelTree(world, rootSet.data, static_cast<core::u32>(rootSet.count), arena,
                       SerializeFilter{entries, n});
    if (built.IsErr()) {
        arena.Shutdown();
        return core::Result<void>{built.error};
    }
    const core::Result<void> hw =
        WriteSchemaVersionHeader(writer, SchemaVersionFields{kSceneSchemaId, kSceneFormatVersion});
    core::Result<void> r = hw.IsErr() ? hw : EncodeBinary(built.value, writer);
    arena.Shutdown();
    return r;
}

// =============================================================================
// Play 快照还原（单 CommandBuffer flush 原子事务——唯一路径；ECS §4.3 载体复用）
// =============================================================================
core::Result<void> RestoreWorld(core::BinaryReader& reader) {
    // 快照为非持久化产物：版本必须逐字相等（不执行迁移链——禁跨版本承诺，
    // split_L1 特化禁令；不等 → VersionMismatch 复用声明）。
    const core::Result<SchemaVersionFields> h = ReadSchemaVersionHeader(reader);
    if (h.IsErr()) {
        return core::Result<void>{h.error};
    }
    if (h.value.schema_id != kSceneSchemaId) {
        return core::MakeErr<void>(kErrorSceneInvalidParam, "快照 schemaId 非 Scene 格式");
    }
    if (h.value.version != kSceneFormatVersion) {
        return core::MakeErr<void>(kErrorSceneVersionMismatch,
                                   "快照版本不匹配（非持久化产物禁跨版本，详设 §7）");
    }
    core::FrameArena arena;
    if (!arena.Init(kIrArenaBytes)) {
        return core::MakeErr<void>(ecs::kErrorOutOfMemory, "快照还原瞬态 arena 初始化失败");
    }
    core::Result<NodeTree> decoded = DecodeBinary(reader, arena);
    if (decoded.IsErr()) {
        arena.Shutdown();
        return core::Result<void>{decoded.error}; // 损坏快照显式失败（未产出任何结构变更）
    }
    ecs::World& world = ecs::ECS::GetWorld();
    ecs::CommandBuffer commands = world.Commands();
    const core::Result<core::u32> dispatched = DispatchLevelIr(
        LevelIR{core::VersionedHeader{h.value.schema_id, h.value.version}, &decoded.value, &arena},
        commands);
    if (dispatched.IsErr()) {
        arena.Shutdown();
        return core::Result<void>{dispatched.error};
    }
    // 单次 flush 原子事务：OOM → undo 逆序回滚，World 保持 flush 前一致（ECS-7 §4.3
    // 事务级回滚载体；本叶不自建快照回滚机制——播放前状态保持，P1-5）。
    const core::Result<void> r = commands.Execute(world);
    arena.Shutdown();
    return r;
}

} // namespace engine::scene
