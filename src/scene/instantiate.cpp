// =============================================================================
// Scene S-2 实例化（instantiate）· 叶子实现（instantiate.cpp）
// 权威契约 = docs/scene/instantiate_detailed_design.md（v1.1，已冻结落卷）——逐节
//           对账，不裁剪不改写；公共契约头 = include/scene/instantiate.hpp。
// 职责："编目数据 → 活实体"唯一执行者：Level 解码 IR → 实体/组件（钩子分发经
//           S-5b 共享分发器 DispatchLevelIr 单向消费——S-5b-ARB-4）、Level 实体
//           集销毁 + Asset §2.5 SubmitRefDeltas 批量引用结算（P1-6）。
// 线程：全部 [Game]（结构变更唯一合法通道 = CommandBuffer 入队，ECS-R04；
//       [Game] 单线程口径——无并发实例化入口，详设 §8 并发行）。
// 内存：IR 只读消费（归调用方/登记方 arena，本叶零拷贝零缓存）；会话登记与引用
//       池 = Tag=Scene 引擎容器（MEM-R01；实例化为关卡切换事件路径，非稳态帧路径，
//       MEM-R05 稳态零分配口径不受影响）；组件写入经分发器直入 CommandBuffer，
//       无中间堆实体（详设 §6）。
// 实现定案（偏差登记见交付报告）：① IR 供给缝 = src/scene/instantiate_internal.hpp
//       叶内实现缝（S-6 loader 侧对接，零新增对外公共 API）；② DestroyLevel 实体
//       集寻址 = S-1 RootSet 子树遍历（单活跃 Level 假设，§8 用例口径；S-2-ARB-3
//       倾向 A 调用方登记待 S-4/S-ARB-4 演进）；③ Guid 引用收集面 = IR 键值文本
//       规范形式（codec §2 ASSET-R01 承载位）——组件二进制 Payload 内句柄引用的
//       结算归 serializer 钩子链路（X08 零字段感知），当前 IR 形态下集合可为空
//      （往返 delta 对账 Δ=0 守恒不破坏）；④ 实例化 +1 批量提交 = §8 引用守恒
//       用例（实例化-销毁往返 delta 对账）的闭合所需。
// =============================================================================
#include "scene/instantiate.hpp"

#include "core/containers.hpp"
#include "instantiate_internal.hpp"  // 主会话直修：src 内部头相对路径（hierarchy_internal.hpp 先例同口径；src/scene/ 不在 include 根）

#include <cstdint>
#include <span>
#include <string_view>

namespace engine::scene {
namespace {

inline constexpr std::string_view kChannel = "scene.instantiate";
// 子树/IR 遍历深度护栏（超过 = 结构异常显式失败，不静默截断——level_ops
// kMaxIrDepth 同口径独立防线）。
inline constexpr core::u32 kMaxWalkDepth = 256;

// ---- 实例化会话登记（§3：登记数据生命周期 = Level 实体集存续期）----------------
// 引用池（追加式 Guid 集合，重复引用按次登记——Asset 侧同帧合并，往返守恒按次
// 对账）+ 会话表（key → 槽位索引 + 区间记录；swap-remove 复位槽位指针）。
struct SessionRange {
    core::u64 begin = 0;
    core::u64 end = 0;
};

struct SessionRec {
    core::u64 key = 0;
    core::u64 begin = 0;
    core::u64 end = 0;
};

struct InstantiateState {
    core::HashMap<core::u64, core::u32> index{core::MemTag::Scene, 16};
    core::Vector<SessionRec> sessions{core::MemTag::Scene, 16};
    core::Vector<asset::Guid> refPool{core::MemTag::Scene, 64};
};

InstantiateState& State() noexcept {
    static InstantiateState state; // [Game] 单线程口径（详设 §8 并发行）
    return state;
}

core::u64 SessionKey(LevelHandle level) noexcept {
    return (core::u64{level.index} << 32) | core::u64{level.generation};
}

SessionRec* FindSession(core::u64 key) noexcept {
    if (core::u32* slot = State().index.Find(key); slot != nullptr) {
        return &State().sessions[*slot];
    }
    return nullptr;
}

bool AppendSession(core::u64 key, SessionRange range) {
    InstantiateState& st = State();
    if (!st.sessions.Push(SessionRec{key, range.begin, range.end})) {
        return false;
    }
    const auto idx = static_cast<core::u32>(st.sessions.Size() - 1);
    if (!st.index.Insert(key, idx)) {
        st.sessions.Pop(); // 索引插入失败：回退槽位追加（会话状态零残留）
        return false;
    }
    return true;
}

void TruncatePool(core::u64 size) noexcept {
    while (State().refPool.Size() > size) {
        State().refPool.Pop();
    }
}

void RemoveSession(core::u64 key) noexcept {
    InstantiateState& st = State();
    core::u32* slot = st.index.Find(key);
    if (slot == nullptr) {
        return;
    }
    const core::u64 idx = *slot;
    const core::u64 last = st.sessions.Size() - 1;
    if (idx != last) {
        const SessionRec moved = st.sessions[last];
        st.sessions[idx] = moved; // swap-remove 语义（SessionRec POD 块拷贝）
        if (core::u32* movedSlot = st.index.Find(moved.key); movedSlot != nullptr) {
            *movedSlot = static_cast<core::u32>(idx);
        }
    }
    st.sessions.Pop();
    st.index.Remove(key);
    if (st.sessions.Empty()) {
        TruncatePool(0); // 全部会话已销毁：引用池整体回收（Tag=Scene 归零）
    }
    // 非末会话销毁：池内区间字节保留（存量上限 = 并发活跃会话引用总量，
    // 随末会话销毁整体回收——无迭代面的线性扫描代价规避，交付报告登记）。
}

void UndoSessionAppend(core::u64 key, SessionRange range) noexcept {
    SessionRec* rec = FindSession(key);
    if (rec == nullptr) {
        return;
    }
    if (rec->begin == range.begin && rec->end == range.end) {
        RemoveSession(key);
    } else if (rec->end == range.end) {
        rec->end = range.begin; // 追加合并会话：仅回退本次追加段
        TruncatePool(range.end);
    }
}

// ---- Asset §2.5 批量提交（[Game]；SubmitRefDeltas void 契约无失败态）------------
// 失败路径 = 本侧 OOM：不提交任何 delta（提交一半破坏守恒），错误经具名通道上报
// 不静默（§5"提交失败不静默"；S-2-ARB-2=A 调用方重试驱动——u32 销毁签名无错误
// 通道，refcount 守恒校验兜底 §8）。
core::ErrorCode SubmitRefBatch(SessionRange range, std::int32_t delta, std::string_view where) {
    core::Vector<asset::Guid>& pool = State().refPool;  // 主会话直修：core::Vector 无 const operator[]（containers.hpp:78 单一非 const 面），只读用法经局部非 const 引用承载
    const core::u64 n = range.end - range.begin;
    if (n == 0) {
        return core::kErrorOk;
    }
    core::Vector<asset::RefDelta> deltas{core::MemTag::Scene, 16};
    if (!deltas.Reserve(n)) {
        core::Log(core::LogLevel::Error, kChannel, "引用 delta 批量构建失败（OOM，where={}）", where);
        return ecs::kErrorOutOfMemory;
    }
    for (core::u64 i = range.begin; i < range.end; ++i) {
        if (!deltas.Push(asset::RefDelta{pool[i], delta})) {
            core::Log(core::LogLevel::Error, kChannel, "引用 delta 批量构建失败（OOM，where={}）", where);
            return ecs::kErrorOutOfMemory;
        }
    }
    asset::SubmitRefDeltas(std::span<asset::RefDelta>(deltas.Data(), static_cast<size_t>(deltas.Size())));
    return core::kErrorOk;
}

// ---- Guid 规范文本解析（8-4-4-4-12 连字符十六进制；解码接受大小写——codec §2
//      同口径叶内实现：S-5a 不在本叶允许依赖清单 §1.3，零函数依赖）----------------
bool HexDigit(char c, core::u32* out) noexcept {
    if (c >= '0' && c <= '9') {
        *out = static_cast<core::u32>(c - '0');
        return true;
    }
    if (c >= 'a' && c <= 'f') {
        *out = static_cast<core::u32>(c - 'a' + 10);
        return true;
    }
    if (c >= 'A' && c <= 'F') {
        *out = static_cast<core::u32>(c - 'A' + 10);
        return true;
    }
    return false;
}

bool ParseGuidText(std::string_view text, asset::Guid* out) noexcept {
    if (text.size() != 36) {
        return false;
    }
    constexpr core::u32 kDash0 = 8, kDash1 = 13, kDash2 = 18, kDash3 = 23;
    core::u64 hi = 0;
    core::u64 lo = 0;
    core::u32 nib = 0;
    for (core::u32 i = 0; i < 36; ++i) {
        if (i == kDash0 || i == kDash1 || i == kDash2 || i == kDash3) {
            if (text[i] != '-') {
                return false;
            }
            continue;
        }
        core::u32 v = 0;
        if (!HexDigit(text[i], &v)) {
            return false;
        }
        if (nib < 16) {
            hi = (hi << 4) | v;
        } else {
            lo = (lo << 4) | v;
        }
        ++nib;
    }
    *out = asset::Guid{hi, lo};
    return true;
}

// Guid 引用收集（先序 DFS）：键值文本值解析为规范 Guid 即登记（非 Guid 值跳过；
// 字节块不透明——X08 零字段感知）。arena 无关：直接追加引用池（重复引用按次保留）。
core::ErrorCode CollectGuidRefs(const TreeNode& node, core::u32 depth, core::Vector<asset::Guid>* out) {
    if (depth > kMaxWalkDepth) {
        core::Log(core::LogLevel::Error, kChannel, "IR 遍历深度超出护栏（{}）——结构异常显式失败", kMaxWalkDepth);
        return kErrorSceneInvalidParam;
    }
    for (const NodeBlock& block : node.kv_blocks) {
        for (const NodeKVEntry& entry : block.entries) {
            asset::Guid g{};
            if (ParseGuidText(entry.value, &g) && !out->Push(g)) {
                core::Log(core::LogLevel::Error, kChannel, "引用池追加失败（OOM）");
                return ecs::kErrorOutOfMemory;
            }
        }
    }
    for (const TreeNode* child : node.children) {
        const core::ErrorCode ec = CollectGuidRefs(*child, depth + 1, out);
        if (ec != core::kErrorOk) {
            return ec;
        }
    }
    return core::kErrorOk;
}

// ---- 销毁子树遍历（[Game] 入队期只读 World 读面 + CommandBuffer Destroy 入队）----
// 悬垂句柄（外部销毁残留）：跳过 + Warn（不崩溃——代际句柄保证，§5）；链断防御
// 终止（level_ops SerializeEntitySubtree 同构）。
core::u32 DestroySubtree(ecs::World& world, ecs::Entity entity, ecs::CommandBuffer& commands,
                         core::u32 depth) {
    if (depth > kMaxWalkDepth) {
        core::Log(core::LogLevel::Error, kChannel, "销毁子树深度超出护栏（{}）——截断防御", kMaxWalkDepth);
        return 0;
    }
    if (!entity.IsValid() || !world.IsAlive(entity)) {
        core::Log(core::LogLevel::Warn, kChannel, "销毁遍历遇悬垂实体句柄——跳过（代际语义不崩溃）");
        return 0;
    }
    core::u32 destroyed = 1;
    commands.Destroy(entity);
    const HierarchyPayload* h = world.Get<HierarchyPayload>(entity);
    if (h == nullptr) {
        return destroyed; // 无层级组件（防御——分发器构建实体恒挂 Hierarchy）
    }
    for (ecs::Entity child = h->firstChild; child.IsValid();) {
        destroyed += DestroySubtree(world, child, commands, depth + 1);
        const HierarchyPayload* hc = world.Get<HierarchyPayload>(child);
        child = (hc != nullptr) ? hc->next : ecs::Entity::Null();
    }
    return destroyed;
}

} // namespace

// =============================================================================
// IR 供给缝（叶内实现缝；声明 = src/scene/instantiate_internal.hpp，S-6 对接）
// =============================================================================
namespace {

core::HashMap<core::u64, LevelIR>& IrRegistry() noexcept {
    static core::HashMap<core::u64, LevelIR> registry{core::MemTag::Scene, 16};
    return registry;
}

} // namespace

void StoreLevelIr(LevelHandle level, const LevelIR& ir) {
    if (!level.IsValid() || ir.tree == nullptr || ir.tree->root == nullptr) {
        core::Log(core::LogLevel::Warn, kChannel, "StoreLevelIr 非法登记（句柄/IR 视图无效）——拒绝不静默");
        return;
    }
    const core::u64 key = SessionKey(level);
    if (LevelIR* existing = IrRegistry().Find(key); existing != nullptr) {
        *existing = ir; // 覆盖（资源热重载/重解码终态口径——句柄不变 ASSET-R05）
        return;
    }
    if (!IrRegistry().Insert(key, ir)) {
        core::Log(core::LogLevel::Error, kChannel, "IR 登记表插入失败（OOM）——登记丢失显式暴露");
    }
}

void DropLevelIr(LevelHandle level) noexcept {
    if (!level.IsValid()) {
        return;
    }
    IrRegistry().Remove(SessionKey(level));
}

const LevelIR* FindLevelIr(LevelHandle level) noexcept {
    if (!level.IsValid()) {
        return nullptr;
    }
    return IrRegistry().Find(SessionKey(level));
}

// =============================================================================
// §2 对外公开 API（v1-frozen 签名）
// =============================================================================

core::Result<core::u32> InstantiateLevel(LevelHandle level, ecs::CommandBuffer& commands) {
    if (!level.IsValid()) {
        return core::MakeErr<core::u32>(kErrorSceneInvalidParam,
                                        "InstantiateLevel：LevelHandle 非法（Null/悬垂票据）");
    }
    // LoadState 查询（[Any] O(1) 原子读面）：未 Ready 立即返回 NotReady，不阻塞
    // 等待（详设 §5——调用方 S-4 编排/编辑器重试驱动）。
    if (asset::GetLoadState(level) != asset::LoadState::Ready) {
        return core::MakeErr<core::u32>(kErrorSceneNotReady,
                                        "Level 资源未 Ready——NotReady 即返，不阻塞等待");
    }
    const LevelIR* ir = FindLevelIr(level);
    if (ir == nullptr) {
        return core::MakeErr<core::u32>(kErrorSceneInvalidParam,
                                        "Level 解码 IR 未登记（供给缝未挂接——S-6 loader 侧）");
    }
    // IR→实体构建核心（S-5b 共享分发器单向消费；失败 = 立即停止追加，已入队命令
    // 处置权归调用方——S-2-ARB-1 倾向 A）。
    const core::Result<core::u32> built = BuildEntitiesFromIR(*ir, commands);
    if (built.IsErr()) {
        return core::Result<core::u32>{built.error};
    }
    // Guid 引用收集 → 会话登记 → +1 批量提交（P1-6 引用守恒，§8 往返对账）。
    core::Vector<asset::Guid>& pool = State().refPool;
    const SessionRange range{pool.Size(), pool.Size()};
    const core::ErrorCode gc = CollectGuidRefs(*ir->tree->root, 0, &pool);
    if (gc != core::kErrorOk) {
        TruncatePool(range.begin); // 收集失败：池回滚（会话零残留）
        return core::Result<core::u32>{gc};
    }
    SessionRange collected{range.begin, pool.Size()};
    const core::u64 key = SessionKey(level);
    if (SessionRec* existing = FindSession(key); existing != nullptr) {
        existing->end = collected.end; // 多实例共存（§8 边界——本叶不设限）：区间追加合并
    } else if (!AppendSession(key, collected)) {
        TruncatePool(collected.end); // 会话登记失败：池回滚（命令处置权归调用方）
        return core::Result<core::u32>{ecs::kErrorOutOfMemory};
    }
    const core::ErrorCode sb = SubmitRefBatch(collected, 1, "instantiate");
    if (sb != core::kErrorOk) {
        UndoSessionAppend(key, collected); // 回滚会话登记与引用池区间
        return core::Result<core::u32>{sb};
    }
    return built;
}

core::u32 DestroyLevel(LevelHandle level, ecs::CommandBuffer& commands) {
    if (!level.IsValid()) {
        core::Log(core::LogLevel::Error, kChannel, "DestroyLevel：LevelHandle 非法——零处置返回");
        return 0;
    }
    SessionRec* rec = FindSession(SessionKey(level));
    if (rec == nullptr) {
        core::Log(core::LogLevel::Warn, kChannel,
                  "未登记实例化会话（未实例化/重复销毁）——零处置返回（§8 边界）");
        return 0;
    }
    const SessionRange range{rec->begin, rec->end};
    ecs::World& world = ecs::ECS::GetWorld();
    core::u32 destroyed = 0;
    const ecs::Span<const ecs::Entity> roots = GetRootEntities(); // [Any] 当帧根集快照
    for (core::u64 i = 0; i < roots.count; ++i) {
        destroyed += DestroySubtree(world, roots[i], commands, 0);
    }
    // 销毁同步点（P1-6）：登记 Guid 集合 -1 批量提交；失败经具名 Error 通道上报
    // 不静默（SubmitRefDeltas void 契约无失败态；守恒校验兜底 §8）。会话注销
    // 先于返回：重复销毁 = 零处置（§8 边界用例）。
    (void)SubmitRefBatch(range, -1, "destroy");
    RemoveSession(SessionKey(level));
    return destroyed;
}

core::Result<core::u32> BuildEntitiesFromIR(const LevelIR& ir, ecs::CommandBuffer& commands) {
    if (ir.tree == nullptr || ir.tree->root == nullptr) {
        return core::MakeErr<core::u32>(kErrorSceneInvalidParam, "LevelIR.tree/root 视图为空（结构非法）");
    }
    // S-5b 共享分发器（S-5b-ARB-4 落定——与 DeserializeLevel 同一实现单元，本叶
    // 单向消费，禁 S-5b→S-2 反向出边；arena/schemaId 校验在分发器入口）。
    return DispatchLevelIr(ir, commands);
}

} // namespace engine::scene
