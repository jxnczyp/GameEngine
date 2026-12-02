// =============================================================================
// Scene S-3 Prefab（prefab）· 叶子实现（prefab.cpp）
// 权威契约 = docs/scene/prefab_detailed_design.md（v1.1，已冻结落卷）——逐节对账，
//           不裁剪不改写；公共契约头 = include/scene/prefab.hpp
// 职责：Prefab 资源形态的实例化与反向生成——扁平实例化（M6 口径）、从实体集创建
//       Prefab、嵌套深度防护。嵌套实例与覆盖 patch = S-ARB-2 挂起（禁提前实现，
//       S-ARB-2 冻结口径扫描面）。
// 线程：全部 [Game]（结构变更唯一合法通道 = CommandBuffer 入队，ECS-R04；flush 归
//       调用方——S-4 编排原子事务依赖该口径，S-2-ARB-1=A 已入队命令处置权归调用方）。
// 内存：序列化临时经 TextWriter + 瞬态 arena（Tag=Serialization，低频路径不受
//       MEM-R05 稳态约束，详设 §3 分配约束行）；本叶零常驻容器（MEM-R05）。
// M6 容器定案（返修单 #1 落定，v2）：Prefab 载荷 = 单文档包裹容器——版本头 + 包裹
//       树（根壳 "root"，每顶层成员一 "member" 子节点，其 "data" 字节块承载该成员
//       经 S-5b SerializeLevel 产出的标准 Scene 单文档原文）。约束来源：S-5a
//       DecodeText 严格 EOF（"根节点后存在尾随内容" 显式失败）——连续文档流不可
//       经 DeserializeLevel 逐文档消费，故以块承载成员文档、实例化侧逐块切片还原。
// 闸门注记：编译与测试由主会话执行（本叶不写测试，test-writer 按详设 §8 另派）。
// =============================================================================

#include "scene/prefab.hpp"

#include "asset/asset.h"
#include "scene/codec.hpp"

#include <string_view>

// =============================================================================
// 集成缝（Asset 门面跨模块契约缺口 · 交付报告偏差注记 ⑥，唯一接驳位）===============
// Asset 对外 API 签名唯一定义点 asset.h（AS-11 维护，v1-frozen 12 项）当前无：
//   缝 A. 句柄 → 解码产物（CPU-only Record.cpuBlob）读出通道；
//   缝 B. 运行时产出数据的注册入口（S-3-ARB-2=A「经 Asset 公共 API 注册调用」所需）。
// 两缝预期随 Asset 模块交付经 v1-evolving 只增通道/仲裁落定（句柄载荷类型 =
// engine::scene::LevelIR）；簇级编译验证在此显式暴露缺口——本声明段为叶内接驳位，
// 非对外契约新增，落定形态归 asset.h。
// =============================================================================
namespace engine::asset {

// 缝 A：Prefab 记录载荷读出（"Prefab" = CPU-only 直通类型，载荷 = 包裹容器文档
// 字节——docs/asset/gpu_assembly_detailed_design.md §5 T-1；[Any] 快照读语义）。
[[nodiscard]] core::Result<std::string_view> ReadPrefabRecordPayload(
    AssetHandle<engine::scene::LevelIR> handle);

// 缝 B：运行时 Prefab 数据注册（payload 所有权一次性移交 Asset Record——详设 §3
// 生命周期条目；返回 "Prefab" 资源句柄；[Game]）。
[[nodiscard]] core::Result<AssetHandle<engine::scene::LevelIR>> RegisterPrefabRecord(
    std::string_view payload);

} // namespace engine::asset

namespace engine::scene {
namespace {

// ---- 叶内常量（实现定案，随交付报告登记）----------------------------------------
// 嵌套深度防护硬上限（S-3-ARB-3=A 结构防护，不可配置——可配置随 S-6-ARB-3 预留字段
// 立项；64 通过 / 65 拒绝，详设 §6 压测口径）。
inline constexpr core::u32 kMaxPrefabDepth = 64;

// 归并/解码瞬态 arena（成员文档解码树 + 包裹树双份承载；镜像 level_ops
// kIrArenaBytes = 1MiB × 2——归并期成员树与包裹树共存）。
inline constexpr core::u64 kPrefabIrArenaBytes = core::u64{2} << 20;

// 包裹容器节点/块名（M6 容器定案 v2；"data" 键名镜像 codec 组件块键口径——该键名
// 常量为 S-5a/S-5b internal，未公开，本叶以字面量镜像并在此登记）。
inline constexpr std::string_view kContainerNodeMember = "member";
inline constexpr std::string_view kContainerKeyData = "data";
// 容器根壳专属标记键/值（codec #1 主会话直修接续）：0 member 容器（合法空 Prefab）
// 与裸 Scene 文档（有版本头但无 member 结构）结构上同为"有效头 + 0 member"——
// 根名判据不可用（两者根名同为 "root"）→ 根壳 SetU64 专属标记承载二分判据。
// codec §5 未知键透传保证旧消费兼容；非容器形态无标记 → InvalidParam 显式失败。
inline constexpr std::string_view kContainerKeyMagic = "prefab_container";
inline constexpr core::u64 kContainerMagicValue = 0x50524643; // 'PRFC'

// ---- 深度防护（结构性防护，非业务逻辑；递归栈上限 = 深度参数封顶 64+1 帧）--------
// 输入实体子树最大深度核验（HierarchyPayload 邻接链只读访问，S-1 冻结布局；悬垂子
// 引用经代际句柄语义防御终止，不崩溃）。
core::ErrorCode CheckPrefabDepth(ecs::World& world, ecs::Entity e, core::u32 depth) noexcept {
    if (depth > kMaxPrefabDepth) {
        return kErrorSceneInvalidParam; // 嵌套超深 → InvalidParam（详设 §2/§5）
    }
    const HierarchyPayload* h = world.Get<HierarchyPayload>(e);
    if (h == nullptr) {
        return core::kErrorOk; // 未挂接实体：子树终止
    }
    for (ecs::Entity c = h->firstChild; c.IsValid();) {
        const HierarchyPayload* hc = world.Get<HierarchyPayload>(c);
        const core::ErrorCode ec = CheckPrefabDepth(world, c, depth + 1);
        if (ec != core::kErrorOk) {
            return ec;
        }
        c = (hc != nullptr) ? hc->next : ecs::Entity::Null(); // 链断防御终止
    }
    return core::kErrorOk;
}

// ---- 顶层归并归约判定（返修单 #1 #2：scope=实体集 → 仅顶层实体产出成员文档）------
// e 的任一祖先 ∈ 输入集 → e 非顶层（随其顶层祖先文档一体携带——整链入集时仅链根
// 产出文档，避免同链多份重叠文档）。父链上行走步数 = 自身 depth（根 = 0；层级树
// 无环为 S-1 口径，步数上界防御终止）；O(n²) 线性扫描，零堆分配（MEM-R05）。
bool HasSpanAncestor(ecs::World& world, ecs::Entity e,
                     std::span<const ecs::Entity> entities) noexcept {
    const HierarchyPayload* h = world.Get<HierarchyPayload>(e);
    if (h == nullptr) {
        return false; // 未挂接实体：无祖先
    }
    core::u32 steps = h->depth; // 父链上界（自身 depth = 距根层数）
    ecs::Entity p = h->parent;
    while (p.IsValid() && steps > 0) {
        for (const ecs::Entity m : entities) {
            if (m == p) {
                return true;
            }
        }
        const HierarchyPayload* hp = world.Get<HierarchyPayload>(p);
        p = (hp != nullptr) ? hp->parent : ecs::Entity::Null();
        --steps;
    }
    return false;
}

// ---- 包裹容器构建（M6 容器定案 v2）------------------------------------------------
// 每顶层成员独立经 S-5b SerializeLevel 产出标准单文档 → "member" 子节点 "data"
// 字节块承载原文（SetBlock arena 拷贝，成员 Writer 即析构）→ 版本头 + EncodeText
// 单遍写出。成员级版本/迁移语义由成员文档自身承载（实例化侧逐块经 S-5b 链消费）；
// 序列化路径失败显式上抛（详设 §5，无静默降级）。
core::Result<void> BuildPrefabContainer(std::span<const ecs::Entity> topLevel,
                                        TextWriter& out) {
    core::FrameArena arena;
    if (!arena.Init(kPrefabIrArenaBytes)) {
        return core::MakeErr<void>(ecs::kErrorOutOfMemory, "归并瞬态 arena 初始化失败");
    }
    TreeNode* container = TreeNode::Create(arena, "root");
    if (container == nullptr) {
        arena.Shutdown();
        return core::MakeErr<void>(ecs::kErrorOutOfMemory, "包裹树根节点 arena 分配失败");
    }
    if (!container->SetU64(kContainerKeyMagic, kContainerMagicValue)) { // 容器根壳专属标记（0 member 二分判据）
        arena.Shutdown();
        return core::MakeErr<void>(ecs::kErrorOutOfMemory, "容器根壳标记写入失败");
    }
    for (const ecs::Entity member : topLevel) {
        TextWriter memberDoc{core::MemTag::Serialization};
        const core::Result<void> s = SerializeLevel(member, memberDoc, FormatKind::TextDebug);
        if (s.IsErr()) {
            arena.Shutdown();
            return s; // S-5b 序列化路径失败上抛（钩子缺失/编码失败，§5）
        }
        TreeNode* wrapper = container->AddChild(arena, kContainerNodeMember);
        const std::string_view bytes = memberDoc.View();
        if (wrapper == nullptr ||
            !wrapper->SetBlock(kContainerKeyData, bytes.data(),
                               static_cast<core::u64>(bytes.size()))) {
            arena.Shutdown();
            return core::MakeErr<void>(ecs::kErrorOutOfMemory,
                                       "成员文档块承载失败（arena 耗尽）");
        }
    }
    const core::Result<void> h = WriteSchemaVersionHeader(out, SchemaVersionFields{});
    if (h.IsErr()) {
        arena.Shutdown();
        return h; // 版本头写出失败透传（Core 段）
    }
    const core::Result<void> e = EncodeText(NodeTree{container, &arena}, out);
    if (e.IsErr()) {
        arena.Shutdown();
        return e; // 编码失败透传（S-5a 口径）
    }
    arena.Shutdown();
    return core::MakeOk();
}

} // namespace

// =============================================================================
// 扁平实例化（M6；时序 = 详设 §4 InstantiatePrefab 行）
// =============================================================================
core::Result<ecs::Entity> InstantiatePrefab(PrefabHandle prefab, TransformPayload rootTransform,
                                            ecs::CommandBuffer& commands) {
    // 句柄形状校验（深度代际校验归 Asset 侧——缝 A 读出语义承载）。
    if (!prefab.IsValid()) {
        return core::MakeErr<ecs::Entity>(kErrorSceneInvalidParam, "PrefabHandle 非法（Null）");
    }
    // ① LoadState 查询（[Any] O(1)）——未 Ready 即返，不阻塞等待（详设 §2/§5）。
    if (asset::GetLoadState(prefab) != asset::LoadState::Ready) {
        return core::MakeErr<ecs::Entity>(kErrorSceneNotReady,
                                          "Prefab 未 Ready（调用方轮询重试驱动，不阻塞等待）");
    }
    // ② Prefab 数据载荷读出（集成缝 A）。
    const core::Result<std::string_view> payload = asset::ReadPrefabRecordPayload(prefab);
    if (payload.IsErr()) {
        return core::Result<ecs::Entity>{payload.error}; // 记录读出失败透传（API-R04 不静默）
    }
    if (payload.value.empty()) {
        return core::MakeOk<ecs::Entity>(ecs::Entity::Null()); // 空 Prefab 边界：0 实体 0 命令
    }

    ecs::World& world = ecs::ECS::GetWorld();
    // ③ 根实体识别基准：RootSet 追加序差分（DispatchLevelIr 单例直写路径，S1-DEF-2
    // 口径）。前置：RootSet 单例已物化（装配态由 S-6 SceneInit/SeedRootSet 保证——
    // S-1 WriteRoots 注记口径）；未物化 = 编排前置缺失，显式失败不静默（交付报告
    // 偏差注记 ③）。
    const RootSetPayload* rs0 = world.GetSingletonRead<RootSetPayload>();
    if (rs0 == nullptr) {
        return core::MakeErr<ecs::Entity>(
            kErrorSceneInvalidParam,
            "RootSet 单例未物化（S-6 Init 编排前置缺失——SeedRootSet 口径，详设 §4 初始化行）");
    }
    const core::u32 rootsBefore = rs0->count;

    // ④ 包裹容器解码（M6 容器定案 v2：单文档；S-5a 严格 EOF 达成——容器恰一文档）。
    // 容器级 schema/版本校验镜像 S-5b DeserializeLevelCommon 口径（校验与迁移决策
    // 归 S-5b：版本旧于运行时 = 容器级迁移面未注册 → MigratorMissing 镜像；成员级
    // 版本/迁移由成员文档自身经 S-5b 链承载）。
    TextReader reader{payload.value};
    const core::Result<SchemaVersionFields> header = ReadSchemaVersionHeader(reader);
    if (header.IsErr()) {
        // 非空载荷但容器版本头缺失/格式不符 = 格式不符静默吞防护（返修单 #2，
        // API-R04 错误不静默）：区别于真空 Prefab（空载荷 → Ok(Null)），显式失败。
        return core::MakeErr<ecs::Entity>(kErrorSceneInvalidParam,
                                          "容器版本头缺失/格式不符（载荷非容器格式）");
    }
    if (header.value.schema_id != kSceneSchemaId) {
        return core::MakeErr<ecs::Entity>(kErrorSceneInvalidParam,
                                          "容器 schemaId 非 Scene 格式（0x0003）");
    }
    if (header.value.version > kSceneFormatVersion) {
        return core::MakeErr<ecs::Entity>(kErrorSceneVersionMismatch,
                                          "容器版本新于运行时（提示编辑器重存，详设 §5）");
    }
    if (header.value.version < kSceneFormatVersion) {
        return core::MakeErr<ecs::Entity>(kErrorSceneMigratorMissing,
                                          "容器版本迁移面未注册（S-5b 口径镜像）");
    }
    core::FrameArena arena;
    if (!arena.Init(kPrefabIrArenaBytes)) {
        return core::MakeErr<ecs::Entity>(ecs::kErrorOutOfMemory, "容器解码瞬态 arena 初始化失败");
    }
    const core::Result<NodeTree> container = DecodeText(reader, arena);
    if (container.IsErr()) {
        arena.Shutdown();
        return core::Result<ecs::Entity>{container.error}; // 损坏输入显式失败透传（S-5a 口径）
    }

    // ⑤ 逐成员还原：member 块切片 → 独立单文档 reader → S-5b DeserializeLevel 全链
    //（版本头校验/迁移链/共享分发器 = S-2 实例化核心同源实现单元——S-5b-ARB-4，交付
    // 报告偏差注记 ②）。切片隔离使每份成员文档对 DecodeText 严格 EOF 自洽（返修单
    // #1 根因消解）。未知子节点透传跳过（codec §5）。
    ecs::Entity root{};
    bool rootFound = false;
    core::u32 members = 0;
    for (TreeNode* const node : container.value.root->children) {
        if (node->Name() != kContainerNodeMember) {
            continue; // 未知节点保留透传
        }
        core::u64 blockSize = 0;
        const void* block = node->FindBlock(kContainerKeyData, &blockSize);
        if (block == nullptr || blockSize == 0) {
            arena.Shutdown();
            return core::MakeErr<ecs::Entity>(kErrorSceneInvalidParam,
                                              "成员文档块缺失/空（容器结构非法）");
        }
        ++members;
        TextReader memberReader{
            std::string_view{static_cast<const char*>(block), static_cast<std::size_t>(blockSize)}};
        const core::Result<core::u32> r = DeserializeLevel(memberReader, commands);
        if (r.IsErr()) {
            // 已入队命令处置权归调用方（S-2-ARB-1=A——S-4 同一 flush 原子事务 /
            // 编辑器路径整体丢弃；本叶不 flush、不回滚调用方缓冲）。
            arena.Shutdown();
            return core::Result<ecs::Entity>{r.error};
        }
        if (!rootFound) {
            const RootSetPayload* rs = world.GetSingletonRead<RootSetPayload>();
            if (rs != nullptr && rs->count > rootsBefore) {
                root = rs->roots[rootsBefore]; // span 首顶层实体对应的实例化根（追加序稳定）
                rootFound = true;
            }
        }
    }
    arena.Shutdown();
    if (members == 0) {
        // 合法空 Prefab 边界（返修单 #3 点一回退口径 + codec #1 二分判据加固）：
        // 0 member 形态需根壳专属标记（kContainerKeyMagic）方可判合法空 Prefab
        // （S-6 loader/手工构造场景，BuildPrefabContainer 产出侧同标记）→ Ok(Null)；
        // 无标记 = 裸 Scene 文档/非容器格式（有版本头但无容器结构，t05 防护用例）
        // → InvalidParam 显式失败（API-R04 不静默——裸文档静默吞返 0 实体会被
        // 编排层当成功）。真空 Prefab 另有空载荷 Ok(Null) 路径对称覆盖。
        core::u64 magicValue = 0;
        const bool hasMagic = container.value.root->FindU64(kContainerKeyMagic, &magicValue);
        if (!hasMagic || magicValue != kContainerMagicValue) {
            return core::MakeErr<ecs::Entity>(kErrorSceneInvalidParam,
                                              "容器 0 成员且根壳无容器标记（载荷非容器格式/半成品）");
        }
        return core::MakeOk<ecs::Entity>(ecs::Entity::Null());
    }
    if (!rootFound) {
        return core::MakeErr<ecs::Entity>(kErrorSceneInvalidParam,
                                          "实例化未产出根实体（成员文档结构异常）");
    }

    // ⑥ 根实体应用传入 TransformPayload（经 S-1 挂接规则：挂根/邻接链已由分发器按
    // 冻结布局重建）。数据自带变换先移除再写入：CB Add 对已持有组件 = 幂等 no-op
    //（S1-DEF-2 联测口径），RemoveColumn 未含组件 = no-op 幂等——覆盖序 Remove→Add
    // 于 flush 依序生效；结构变更全经 CB（ECS-R04）。
    commands.Remove<TransformPayload>(root);
    commands.Add(root, rootTransform);
    return core::MakeOk<ecs::Entity>(root);
}

// =============================================================================
// 反向生成（编辑器用；时序 = 详设 §4 CreatePrefabFromEntities 行）
// =============================================================================
core::Result<PrefabHandle> CreatePrefabFromEntities(std::span<const ecs::Entity> entities,
                                                    ecs::CommandBuffer& commands) {
    // 反向生成为只读序列化路径：无结构变更入队（commands 参数为 v1-frozen 签名承载，
    // M6 实现不消费——交付报告偏差注记 ⑧）。
    (void)commands;
    // ① 空集拒绝（详设 §8 边界用例）。
    if (entities.empty()) {
        return core::MakeErr<PrefabHandle>(kErrorSceneInvalidParam, "输入实体集为空（空集拒绝）");
    }
    ecs::World& world = ecs::ECS::GetWorld();
    // ② 代际校验：悬垂/非法实体 → 集合整体拒绝，不部分生成（详设 §5，不静默）。
    for (const ecs::Entity e : entities) {
        if (!e.IsValid() || !world.IsAlive(e)) {
            return core::MakeErr<PrefabHandle>(kErrorSceneInvalidParam,
                                               "输入实体集含悬垂/非法实体（集合整体拒绝）");
        }
    }
    // ③ 嵌套深度防护（S-3-ARB-3=A 硬上限）：>64 → InvalidParam + 告警（结构性防护，
    // 递归栈上限封顶，不崩溃；64 通过 / 65 拒绝——详设 §6 压测口径）。
    for (const ecs::Entity e : entities) {
        if (CheckPrefabDepth(world, e, 1) != core::kErrorOk) {
            core::Log(core::LogLevel::Warn, "scene.prefab",
                      "Prefab 嵌套深度超限（>{}）——InvalidParam（结构性防护）", kMaxPrefabDepth);
            return core::MakeErr<PrefabHandle>(kErrorSceneInvalidParam,
                                               "Prefab 嵌套深度超限（>64，结构性防护）");
        }
    }
    // ④ 顶层归并归约（M6 容器定案 v2 前置；scope=实体集 → 仅顶层实体产出成员文档）：
    // 去重（首次出现承载）+ 剔除「其他成员后代」（嵌套成员随其顶层祖先文档一体携带
    // ——整链入集仅链根产出文档，避免同链多份重叠文档/多根误挂）。顶层序 = span 序
    //（实例化返回根 = span 首顶层实体对应实例——追加序稳定）。归约面经瞬态 arena
    // 承载（详设 §3 分配约束：序列化路径临时经 arena；O(n²) 线性扫描零堆分配）。
    core::FrameArena reduceArena;
    if (!reduceArena.Init(kPrefabIrArenaBytes)) {
        return core::MakeErr<PrefabHandle>(ecs::kErrorOutOfMemory, "顶层归约瞬态 arena 初始化失败");
    }
    ecs::Entity* topLevel =
        static_cast<ecs::Entity*>(reduceArena.Alloc(sizeof(ecs::Entity) * entities.size(),
                                                    alignof(ecs::Entity)));
    if (topLevel == nullptr) {
        reduceArena.Shutdown();
        return core::MakeErr<PrefabHandle>(ecs::kErrorOutOfMemory, "顶层归约面 arena 分配失败");
    }
    core::u32 topLevelCount = 0;
    for (std::size_t i = 0; i < entities.size(); ++i) {
        const ecs::Entity e = entities[i];
        bool duplicate = false;
        for (std::size_t j = 0; j < i; ++j) {
            if (entities[j] == e) {
                duplicate = true; // 重复成员：首次出现承载
                break;
            }
        }
        if (duplicate || HasSpanAncestor(world, e, entities)) {
            continue;
        }
        topLevel[topLevelCount++] = e;
    }
    if (topLevelCount == 0) {
        reduceArena.Shutdown();
        return core::MakeErr<PrefabHandle>(kErrorSceneInvalidParam,
                                           "顶层归约空集（输入集结构异常）");
    }
    // ⑤ 经 S-5b 序列化路径产出 Prefab 数据（SerializeLevel 同链路，scope=实体集）：
    // 单文档包裹容器（M6 容器定案 v2；文本调试态 .kprefab，schemaId=0x0003 版本头
    // 先行写出——S-5a/S-5b 组合口径 §4）。失败显式上抛（钩子缺失/编码失败，§5）。
    TextWriter writer{core::MemTag::Serialization};
    const core::Result<void> built = BuildPrefabContainer(
        std::span<const ecs::Entity>{topLevel, topLevelCount}, writer);
    reduceArena.Shutdown();
    if (built.IsErr()) {
        return core::Result<PrefabHandle>{built.error}; // 序列化路径失败上抛
    }
    // ⑥ Asset 注册（集成缝 B，S-3-ARB-2=A）→ PrefabHandle；注册失败不产出半成品
    // 句柄（详设 §5；临时数据随注册语义移交/释放）。
    return asset::RegisterPrefabRecord(writer.View());
}

} // namespace engine::scene
