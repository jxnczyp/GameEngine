// =============================================================================
// Scene S-1 层级组织（hierarchy）· 叶子实现（hierarchy.cpp）
// 权威契约 = docs/scene/hierarchy_detailed_design.md（v1，已冻结落卷 2026-11-29）
//           —— 逐节对账，不裁剪不改写；公共契约头 = include/scene/scene_hierarchy.h
// 职责：Hierarchy 邻接链（parent/next/firstChild/depth）唯一维护者——SetParent
//       （环检测 O(深度)，失败零状态变更）、depth 级联（即时级联，S-1-ARB-3 倾向
//       A）、GetWorldTransform（O(depth) 实算，S-ARB-3 悬起口径=方案 B 基线，无
//       缓存）、RootSet 根集维护、悬垂自愈（跳过 + DEBUG 告警计数 + 重挂根）。
// 线程：SetParent/RepairDanglingHierarchy/RegisterHierarchyComponents [Game]
//       （结构变更唯一合法通道 = CommandBuffer，ECS-R04）；GetWorldTransform/
//       GetRootEntities [Any 只读]。
// 内存：全路径零堆分配（固定栈 + 纯指针改写 + 数值级联，MEM-R05）；无常驻容器
//       （数据面 = ECS 组件/单例存储；叶内状态仅一个 DEBUG 告警计数器 + QueryId）。
// 闸门注记：编译与测试由主会话执行（本叶不写测试，test-writer 按详设 §8 另派）。
// =============================================================================
// 编译命令（主会话闸门口径）：
// clang++ -std=c++20 -Iinclude -Itests/third_party tests/third_party/catch_amalgamated.cpp
//         tests/scene/test_scene_hierarchy.cpp src/scene/*.cpp src/ecs/*.cpp
//         src/core/*.cpp src/core/*/*.cpp -o test_scene_hierarchy
// （math 为 header-only 无源文件；ECS 公共门面 = include/ecs/ecs.hpp）
// =============================================================================

#include "scene/scene_hierarchy.h"

#include "hierarchy_internal.hpp"

#include <cstring>

namespace engine::scene {
namespace {

// ---- 叶内常量（实现定案，随交付报告登记）--------------------------------------
// GetWorldTransform 支持深度上限 = 64（详设 §6 压测口径：64 层深链 golden）；
// 固定栈零堆分配；超限截断 + DEBUG 告警（不崩溃，深链属结构异常面）。
inline constexpr core::u32 kMaxTransformChainDepth = 64;
// depth 级联遍历防环护栏（SetParent 环检测保证无环，此项为防御性上限，理论不可达）。
inline constexpr core::u64 kCascadeGuardMax = 1u << 20;

// ---- serializer 钩子提供侧（详设 §4.1/§7：本叶仅提供组件类型与读写辅助，钩子
// 登记入 ECS 注册表；字段名冻结 position/rotation/scale、parent/next/firstChild/
// depth；静态存储进程生命周期承诺，ECS-3 §3）------------------------------------
constexpr ecs::FieldAccessor kTransformFields[] = {
    {"position", 0, 12, ecs::FieldKind::Vec3F},
    {"rotation", 16, 16, ecs::FieldKind::Vec4F}, // Quat = 4×f32 块（w=标量部）
    {"scale", 32, 12, ecs::FieldKind::Vec3F},
};
constexpr ecs::FieldAccessor kHierarchyFields[] = {
    {"parent", 0, 8, ecs::FieldKind::Entity},
    {"next", 8, 8, ecs::FieldKind::Entity},
    {"firstChild", 16, 8, ecs::FieldKind::Entity},
    {"depth", 24, 4, ecs::FieldKind::U32},
};
const ecs::ComponentSerializerHooks kTransformSerializer{
    3, ecs::Span<const ecs::FieldAccessor>{kTransformFields, 3}};
const ecs::ComponentSerializerHooks kHierarchySerializer{
    4, ecs::Span<const ecs::FieldAccessor>{kHierarchyFields, 4}};

// ---- 叶内状态（详设 §3「自有状态面为零」合规：仅 token/计数器，无常驻容器）----
ecs::QueryId g_hierarchyQuery{}; // 悬垂自愈扫描查询（RegisterHierarchyComponents 登记）
core::u32 g_danglingSkipCount = 0; // DEBUG 告警计数（S-6 聚合登记点，§5）

// ---- 悬垂告警计数（跳过路径统一汇聚点；Log Debug 级判定短路，不进帧热点）------
void DanglingSkipWarn(ecs::Entity handle, std::string_view where) noexcept {
    ++g_danglingSkipCount;
    core::Log(core::LogLevel::Debug, "scene.hierarchy",
              "悬垂父句柄跳过（index={} gen={} where={}）——自愈路径计数", handle.index,
              handle.gen, where);
}

// ---- RootSet 维护（值面操作；落盘一律经 CommandBuffer 单例命令）----------------

// O(根数) 保序移除（根集枚举序稳定——兄弟遍历序稳定用例的根集侧对应面）。
void RemoveRoot(RootSetPayload& roots, ecs::Entity e) noexcept {
    for (core::u32 i = 0; i < roots.count; ++i) {
        if (roots.roots[i] == e) {
            std::memmove(&roots.roots[i], &roots.roots[i + 1],
                         (roots.count - 1 - i) * sizeof(ecs::Entity));
            --roots.count;
            return;
        }
    }
}

[[nodiscard]] bool AppendRoot(RootSetPayload& roots, ecs::Entity e) noexcept {
    if (roots.count >= kRootSetCapacity) {
        return false; // 容量耗尽 = 显式失败（OOM 语义），不静默截断
    }
    roots.roots[roots.count++] = e;
    return true;
}

// ---- depth 级联（即时级联，S-1-ARB-3 倾向 A；O(子树)，零堆分配 MEM-R05）--------
// 值写通道前置声明（S1-DEF-2，定义见 SetParent 段后）
void WriteHierarchy(ecs::World& world, ecs::Entity e, const HierarchyPayload& h,
                    ecs::CommandBuffer& commands) noexcept;
void WriteRoots(ecs::World& world, const RootSetPayload& roots,
                ecs::CommandBuffer& commands) noexcept;
// 无栈子树遍历：子优先 → 兄弟次之 → 沿 parent 回溯（不越子树根）；全部值读取
// 为入队前快照（pre-flush 一致态），落盘经 CommandBuffer 入队。
void CascadeDepth(ecs::Entity subtreeRoot, const HierarchyPayload& rootNew, core::u32 delta,
                  ecs::World& world, ecs::CommandBuffer& commands) noexcept {
    if (!rootNew.firstChild.IsValid()) {
        return; // 无子树
    }
    ecs::Entity cur = rootNew.firstChild;
    core::u64 guard = 0;
    while (cur.IsValid()) {
        if (++guard > kCascadeGuardMax) {
            core::Log(core::LogLevel::Warn, "scene.hierarchy",
                      "depth 级联遍历超出护栏（{}）——结构异常防御截断", kCascadeGuardMax);
            break;
        }
        const HierarchyPayload* h = world.Get<HierarchyPayload>(cur);
        if (h == nullptr) {
            break; // 链断（组件缺失）：防御终止，自愈路径收敛
        }
        HierarchyPayload updated = *h;
        updated.depth = h->depth + delta; // u32 回绕算术即正确相对深度
        WriteHierarchy(world, cur, updated, commands);
        if (h->firstChild.IsValid()) {
            cur = h->firstChild;
            continue;
        }
        if (h->next.IsValid()) {
            cur = h->next;
            continue;
        }
        // 叶：沿 parent 回溯至最近一个带 next 的祖先（不越子树根——subtreeRoot
        // 的 next 在子树外，禁入）。
        ecs::Entity up = h->parent;
        bool advanced = false;
        while (up.IsValid() && up != subtreeRoot) {
            const HierarchyPayload* hu = world.Get<HierarchyPayload>(up);
            if (hu == nullptr) {
                break; // 链断：防御终止
            }
            if (hu->next.IsValid()) {
                cur = hu->next;
                advanced = true;
                break;
            }
            up = hu->parent;
        }
        if (!advanced) {
            cur = ecs::Entity::Null(); // 子树遍历完成
        }
    }
}

// ---- 值写通道（S1-DEF-2，联测暴露）------------------------------------------
// ECS CommandBuffer Add 为**结构变更**原语：对已持有该组件的实体 = v1-frozen
// no-op（archetype.cpp:196「幂等：已含该组件」）——链更新曾全程被静默丢弃
// （联测 4 用例红：RootSet 计数/邻接链/firstChild 全部不落盘）。ECS 契约的
// 既有组件值更新唯一合法通道 = GetMutable/GetSingleton 直写（[Game]，本叶
// 全部写入点均为 [Game] 线程契约）；组件/单例缺失时才经 CB 结构变更创建。
void WriteHierarchy(ecs::World& world, ecs::Entity e, const HierarchyPayload& h,
                    ecs::CommandBuffer& commands) noexcept {
    if (HierarchyPayload* dst = world.GetMutable<HierarchyPayload>(e); dst != nullptr) {
        *dst = h; // 既有组件：值直写（指针有效期=至下次结构变更 flush，本窗内无 flush）
    } else {
        commands.Add(e, h); // 组件缺失：结构变更创建（CB 合法通道）
    }
}
void WriteRoots(ecs::World& world, const RootSetPayload& roots,
                ecs::CommandBuffer& commands) noexcept {
    if (RootSetPayload* dst = world.GetSingleton<RootSetPayload>(); dst != nullptr) {
        *dst = roots; // 既有单例：值直写
    } else {
        commands.SingletonAdd(roots); // 单例缺失：结构变更挂载（SeedRootSet 前首写路径）
    }
}

} // namespace

// =============================================================================
// §2 公共 API
// =============================================================================

core::ErrorCode SetParent(ecs::Entity child, ecs::Entity parent,
                          ecs::CommandBuffer& commands) noexcept {
    ecs::World& world = ecs::ECS::GetWorld();
#ifndef NDEBUG
    KASSERT(child.IsValid(), "SetParent：child 须为有效句柄（RELEASE 显式返错不中断）");
#endif
    if (!child.IsValid() || !world.IsAlive(child)) {
        return kErrorSceneInvalidParam; // 悬垂/非法子实体：显式失败
    }
    if (parent == child) {
        return kErrorSceneInvalidParam; // 挂接至自身 = 单节点环（详设 §8 边界）
    }
    if (parent.IsValid() && !world.IsAlive(parent)) {
        return kErrorSceneInvalidParam; // 悬垂父句柄：显式失败（先于环检测快败）
    }

    // ---- 环检测 O(深度)：沿 parent 链上溯，命中 child 即闭环（详设 §2/§5）----
    if (parent.IsValid()) {
        ecs::Entity cursor = parent;
        while (cursor.IsValid()) {
            if (cursor == child) {
                return kErrorSceneInvalidParam; // 父链闭环 → 零状态变更
            }
            const HierarchyPayload* h = world.Get<HierarchyPayload>(cursor);
            if (h == nullptr) {
                break; // 链顶（无 Hierarchy 组件视为根）
            }
            if (h->parent.IsValid() && !world.IsAlive(h->parent)) {
                break; // 上游悬垂断链（读侧跳过语义，自愈路径收敛）
            }
            cursor = h->parent;
        }
    }

    // ---- 入队前快照：全部目标值由 pre-flush 一致态推导（失败零状态变更前提）----
    const HierarchyPayload* childOldPtr = world.Get<HierarchyPayload>(child);
    const HierarchyPayload oldH = childOldPtr != nullptr ? *childOldPtr : HierarchyPayload{};
    const bool oldParentAlive = oldH.parent.IsValid() && world.IsAlive(oldH.parent);

    RootSetPayload roots{};
    if (const RootSetPayload* rs = world.GetSingletonRead<RootSetPayload>(); rs != nullptr) {
        roots = *rs;
    }

    // 幂等：已是根再挂根 = 无操作（详设 §8 边界「根实体 SetParent(null) 脱离父」）
    if (!parent.IsValid() && !oldH.parent.IsValid()) {
        return core::kErrorOk;
    }
    // 容量预检（先于一切入队——失败路径零状态变更的顺序保证）
    if (!parent.IsValid() && oldH.parent.IsValid() && roots.count >= kRootSetCapacity) {
        return ecs::kErrorOutOfMemory; // RootSet 容量耗尽 → 显式 OOM（Core 段镜像）
    }

    // ---- ① 旧父链摘除（兄弟链为单链：首子命中 O(1)，否则 O(兄弟数) 定位前驱）----
    if (oldParentAlive) {
        const HierarchyPayload* opPtr = world.Get<HierarchyPayload>(oldH.parent);
        if (opPtr == nullptr) {
            DanglingSkipWarn(oldH.parent, "detach-missing-component"); // 结构异常防御
        } else if (opPtr->firstChild == child) {
            HierarchyPayload p = *opPtr;
            p.firstChild = oldH.next;
            WriteHierarchy(world, oldH.parent, p, commands);
        } else {
            ecs::Entity cur = opPtr->firstChild;
            bool found = false;
            while (cur.IsValid()) {
                const HierarchyPayload* s = world.Get<HierarchyPayload>(cur);
                if (s == nullptr) {
                    break; // 链断：防御终止（自愈路径收敛）
                }
                if (s->next == child) {
                    HierarchyPayload p = *s;
                    p.next = oldH.next;
                    WriteHierarchy(world, cur, p, commands);
                    found = true;
                    break;
                }
                cur = s->next;
            }
            if (!found) {
                DanglingSkipWarn(child, "detach-not-in-chain"); // 邻接链不一致：防御跳过
            }
        }
    } else if (oldH.parent.IsValid()) {
        // 旧父悬垂（外部销毁未收敛）：本就在根集外，摘除无操作（自愈已/将计数）
    } else {
        RemoveRoot(roots, child); // 旧位 = 根集：保序移除
    }

    // ---- ② 新父 firstChild 插入（尾插保序）/ 重挂根 ---------------------------
    // S1-DEF-3（联测裁定）：兄弟遍历序 = 插入序（详设 §8「兄弟遍历序稳定」取
    // 保序口径）——尾插沿既有链定位尾 O(兄弟数)（与摘除定位同量级，预算内）。
    // 原头插使遍历序 = 逆插入序，违反保序语义。
    HierarchyPayload newH = oldH;
    if (parent.IsValid()) {
        const HierarchyPayload* parentOld = world.Get<HierarchyPayload>(parent);
        HierarchyPayload parentH = parentOld != nullptr ? *parentOld : HierarchyPayload{};
        newH.parent = parent;
        newH.next = ecs::Entity::Null(); // 尾插：新兄弟恒为链尾
        newH.depth = (parentOld != nullptr ? parentOld->depth : 0) + 1;
        ecs::Entity tail = parentH.firstChild;
        ecs::Entity tailPrev = ecs::Entity::Null();
        while (tail.IsValid()) { // 链上实体均曾挂接（必有组件）；断链防御终止
            const HierarchyPayload* s = world.Get<HierarchyPayload>(tail);
            if (s == nullptr) {
                break;
            }
            tailPrev = tail;
            tail = s->next;
        }
        if (tailPrev.IsValid()) {
            HierarchyPayload tp = *world.Get<HierarchyPayload>(tailPrev);
            tp.next = child;
            WriteHierarchy(world, tailPrev, tp, commands);
        } else {
            parentH.firstChild = child; // 空链：新 child = 首子
        }
        WriteHierarchy(world, parent, parentH, commands);
    } else {
        newH.parent = ecs::Entity::Null();
        newH.next = ecs::Entity::Null();
        newH.depth = 0;
        const bool appended = AppendRoot(roots, child); // 容量已预检，恒成功
        if (!appended) {
            return ecs::kErrorOutOfMemory; // 防御分支（预检后不可达）
        }
    }
    WriteHierarchy(world, child, newH, commands);
    WriteRoots(world, roots, commands);

    // ---- ③ 子树 depth 级联更新（O(子树)；delta=0 时零遍历）--------------------
    const core::u32 delta = newH.depth - oldH.depth;
    if (delta != 0) {
        CascadeDepth(child, newH, delta, world, commands);
    }
    return core::kErrorOk;
}

math::Mat4 GetWorldTransform(ecs::Entity entity) noexcept {
    ecs::World& world = ecs::ECS::GetWorld();
    math::Mat4 worldMat = math::Mat4::Identity();
    if (!entity.IsValid() || !world.IsAlive(entity)) {
        return worldMat; // 悬垂/Null：单位阵中性值（不崩溃，详设 §5 当帧有效值语义）
    }
    // 上溯收集（固定栈，零堆分配 MEM-R05；O(depth) ≤ 64 压测口径，超限截断告警）
    ecs::Entity chain[kMaxTransformChainDepth];
    core::u32 n = 0;
    chain[n++] = entity;
    while (n < kMaxTransformChainDepth) {
        const HierarchyPayload* h = world.Get<HierarchyPayload>(chain[n - 1]);
        if (h == nullptr) {
            break; // 无 Hierarchy 组件 = 隐式根
        }
        const ecs::Entity p = h->parent;
        if (!p.IsValid()) {
            break; // 结构根
        }
        if (!world.IsAlive(p)) {
            DanglingSkipWarn(p, "world-transform"); // 悬垂：跳过 + DEBUG 告警计数
            break; // 该实体按根处理（惰性自愈的重挂前读侧语义）
        }
        chain[n++] = p;
    }
    if (n == kMaxTransformChainDepth) {
        const HierarchyPayload* h = world.Get<HierarchyPayload>(chain[n - 1]);
        if (h != nullptr && h->parent.IsValid()) {
            DanglingSkipWarn(h->parent, "world-transform-depth-clamp"); // >64 深链截断告警
        }
    }
    // 自顶向下累积：world = parent_world × local（列主序乘序，math::Mul 约定）
    for (core::u32 i = n; i-- > 0;) {
        const TransformPayload* t = world.Get<TransformPayload>(chain[i]);
        const math::Mat4 local =
            t != nullptr ? math::Transform(t->position, t->rotation, t->scale)
                         : math::Mat4::Identity(); // 缺 Transform = 恒等（结构合法态）
        worldMat = math::Mul(worldMat, local);
    }
    return worldMat;
}

ecs::Span<const ecs::Entity> GetRootEntities() noexcept {
    const ecs::World& world = ecs::ECS::GetWorld();
    const RootSetPayload* rs = world.GetSingletonRead<RootSetPayload>();
    if (rs == nullptr) {
        return {}; // 未注册/未初始化：空集（Null 全 API 安全口径）
    }
#ifndef NDEBUG
    for (core::u32 i = 0; i < rs->count; ++i) {
        if (!world.IsAlive(rs->roots[i])) {
            DanglingSkipWarn(rs->roots[i], "rootset-stale"); // 死根句柄：DEBUG 告警计数
        }
    }
#endif
    // 快照直返单例组件存储（有效期 = 至下次结构变更 flush；调用方帧域纪律见契约头）
    return ecs::Span<const ecs::Entity>{rs->roots, rs->count};
}

core::Result<void> RegisterHierarchyComponents() {
    ecs::World& world = ecs::ECS::GetWorld();
    // 组件类型 + serializer 钩子提供侧（钩子登记入 ECS 注册表——本叶不设独立注册
    // 表，详设 §4.1；重复注册 = ECS DuplicateName 显式失败，幂等由调用方保证）
    if (auto r = ecs::RegisterComponent<TransformPayload>("Scene.Transform", &kTransformSerializer);
        r.IsErr()) {
        return core::Result<void>{r.error};
    }
    if (auto r = ecs::RegisterComponent<HierarchyPayload>("Scene.Hierarchy", &kHierarchySerializer);
        r.IsErr()) {
        return core::Result<void>{r.error};
    }
    if (auto r = ecs::RegisterSingleton<RootSetPayload>("Scene.RootSet"); r.IsErr()) {
        return core::Result<void>{r.error};
    }
    // 层级遍历查询（悬垂自愈扫描入口；[Game] 初始化期注册窗口内）
    static constexpr ecs::ComponentId kHierarchyId = ecs::ComponentTraits<HierarchyPayload>::kId;
    const ecs::QueryDesc qdesc{.with = ecs::Span<const ecs::ComponentId>{&kHierarchyId, 1}};
    auto qr = world.RegisterQuery(qdesc); // if-init 作用域外取用 QueryId，独立声明
    if (qr.IsErr()) {
        return core::Result<void>{qr.error};
    }
    g_hierarchyQuery = qr.value;
    return core::MakeOk();
}

// =============================================================================
// §4/§5 悬垂结构自愈（内部实现单元；声明见 hierarchy_internal.hpp）
// =============================================================================

void RepairDanglingHierarchy(ecs::CommandBuffer& commands) {
    ecs::World& world = ecs::ECS::GetWorld();
    const void* state = ecs::detail::WorldAccess::State(world);
    if (state == nullptr || !g_hierarchyQuery.IsValid()) {
        return; // 未装配/未登记：空操作（幂等安全）
    }
    // WorldView 受限访问面（只读查询）+ 查询快照：遍历只读，与入队命令解耦
    // （快照有效性 = 构造时至下次 flush；本函数不 flush，遍历全程一致态）。
    const ecs::WorldView view = ecs::detail::WorldViewAccess::Make(reinterpret_cast<core::u64>(state));
    const ecs::QueryView qv = view.Query(g_hierarchyQuery);

    RootSetPayload roots{};
    if (const RootSetPayload* rs = world.GetSingletonRead<RootSetPayload>(); rs != nullptr) {
        roots = *rs;
    }

    qv.ForEachRead<HierarchyPayload>([&](ecs::Entity e, const HierarchyPayload& h) {
        if (!h.parent.IsValid()) {
            return; // 合法根（含未挂接态）
        }
        if (world.IsAlive(h.parent) && world.Has<HierarchyPayload>(h.parent)) {
            return; // 链完整
        }
        DanglingSkipWarn(h.parent, "repair"); // 悬垂：跳过 + DEBUG 告警计数
        if (roots.count >= kRootSetCapacity) {
            return; // 容量耗尽：保持跳过语义（显式降级，计数已记），不崩溃
        }
        // 子树重挂根：parent/next 清零、depth 归零、保留 firstChild、根集追加
        HierarchyPayload healed{};
        healed.firstChild = h.firstChild;
        const core::u32 delta = 0u - h.depth; // 子树级联增量（u32 回绕即相对深度）
        WriteHierarchy(world, e, healed, commands);
        roots.roots[roots.count++] = e;
        CascadeDepth(e, healed, delta, world, commands);
    });

    // 根集压实：清除外部销毁产生的死根句柄（保序；兄弟遍历序稳定根集侧对应面）
    core::u32 w = 0;
    for (core::u32 i = 0; i < roots.count; ++i) {
        if (world.IsAlive(roots.roots[i])) {
            roots.roots[w++] = roots.roots[i];
        } else {
            DanglingSkipWarn(roots.roots[i], "rootset-compact");
        }
    }
    roots.count = w;
    WriteRoots(world, roots, commands);
}

core::u32 DebugDanglingSkipCount() noexcept {
    return g_danglingSkipCount;
}

} // namespace engine::scene
