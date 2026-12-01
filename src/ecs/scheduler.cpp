// =============================================================================
// ECS-9 系统调度器（scheduler）—— 实现
// 详设：docs/ecs/scheduler_detailed_design.md（v1.1 冻结，W2 口径）；split_L1 §3 ECS-9
// 预算：RunSystems 调度开销 <10µs/帧（O(系统数)，父 §6）
// =============================================================================

#include "scheduler.hpp"

#include "../include/ecs/ecs.hpp" // World / WorldAccess（公共门面转发）
#include "core/memory.hpp"
#include "query.hpp"
#include "rwset_validator.hpp"

#include <chrono>
#include <cstring>

namespace engine::ecs {

core::Result<void> Scheduler::Init(QueryRegistry& queries) {
    queries_ = &queries;
    return core::MakeOk();
}

core::Result<void> Scheduler::GrowIfNeeded() {
    if (count_ < capacity_) {
        return core::MakeOk();
    }
    const u32 newCap = capacity_ == 0 ? 32 : capacity_ * 2;
    auto* next = static_cast<SystemEntry*>(core::MemAlloc(sizeof(SystemEntry) * newCap, 64,
                                                          core::MemTag::ECS));
    if (next == nullptr) {
        return core::MakeErr<void>(kErrorOutOfMemory, "scheduler 注册表扩容");
    }
    if (entries_ != nullptr) {
        std::memcpy(next, entries_, sizeof(SystemEntry) * count_);
        core::MemFree(entries_);
    }
    entries_ = next;
    capacity_ = newCap;
    return core::MakeOk();
}

core::Result<SystemId> Scheduler::Register(const SystemDesc& desc) {
    if (finalized_) {
        KASSERT(false, "RegisterSystem 仅允许初始化期（F9-5 当前口径：v1 无运行期热插拔）");
        return core::MakeErr<SystemId>(kErrorEcsInvalidState, "注册期已过");
    }
    if (desc.name.empty() || desc.update == nullptr || !desc.query.IsValid()) {
        return core::MakeErr<SystemId>(kErrorEcsInvalidComponentLayout, "SystemDesc 结构非法");
    }
    for (u32 i = 0; i < count_; ++i) { // O(系统数) 查重（详设 §6）
        if (desc.name == entries_[i].desc.name) {
            return core::MakeErr<SystemId>(kErrorEcsDuplicateName, desc.name);
        }
    }
    if (desc.decl.read.count > kMaxSystemDeclIds || desc.decl.write.count > kMaxSystemDeclIds ||
        desc.decl.singletonRead.count > kMaxSingletonDeclIds ||
        desc.decl.singletonWrite.count > kMaxSingletonDeclIds) {
        return core::MakeErr<SystemId>(kErrorEcsInvalidComponentLayout, "SystemDecl 声明超容量上限");
    }
    if (GrowIfNeeded().IsErr()) {
        return core::MakeErr<SystemId>(kErrorOutOfMemory, "scheduler 注册表扩容");
    }
    SystemEntry& entry = entries_[count_];
    entry.desc = desc;
    entry.id = SystemId{count_ + 1}; // 0 保留无效
    entry.desc.decl.systemId = entry.id; // 权威声明源落位（W2：注册链持有权威副本）
    // span 内容深拷贝入注册链自有存储（权威副本所有权口径，详设 §3）
    entry.readCount = static_cast<u32>(desc.decl.read.count);
    entry.writeCount = static_cast<u32>(desc.decl.write.count);
    entry.singletonReadCount = static_cast<u32>(desc.decl.singletonRead.count);
    entry.singletonWriteCount = static_cast<u32>(desc.decl.singletonWrite.count);
    for (u32 i = 0; i < entry.readCount; ++i) {
        entry.read[i] = desc.decl.read.data[i];
    }
    for (u32 i = 0; i < entry.writeCount; ++i) {
        entry.write[i] = desc.decl.write.data[i];
    }
    for (u32 i = 0; i < entry.singletonReadCount; ++i) {
        entry.singletonRead[i] = desc.decl.singletonRead.data[i];
    }
    for (u32 i = 0; i < entry.singletonWriteCount; ++i) {
        entry.singletonWrite[i] = desc.decl.singletonWrite.data[i];
    }
    entry.desc.decl.read = Span<const ComponentId>{entry.read, entry.readCount};
    entry.desc.decl.write = Span<const ComponentId>{entry.write, entry.writeCount};
    entry.desc.decl.singletonRead = Span<const WorldSingletonId>{entry.singletonRead, entry.singletonReadCount};
    entry.desc.decl.singletonWrite = Span<const WorldSingletonId>{entry.singletonWrite, entry.singletonWriteCount};
    entry.serialGroup = 0;
    entry.registerIndex = count_;
    ++count_;
    // W2 口径：QueryDesc 读写集派生副本随注册链同步（一致性由注册链保证）
    queries_->SyncDerivedRw(desc.query, desc.decl.read, desc.decl.write);
    return core::MakeOk(entry.id);
}

core::Result<void> Scheduler::FinalizeValidation() {
    if (finalized_) {
        return core::MakeOk(); // 幂等：重复调用直接返回（DEF-1 绕行口径成 no-op）
    }
    if (count_ == 0) {
        return core::MakeOk(); // 零系统：合法空结论（详设 §8 边界）——DEF-1 口径：
                               // 不闩锁 finalized_（系统注册经门面发生于 ECS::Init
                               // 之后，Init 装配段此时恒为零系统；注册窗保持开放，
                               // 首次 RunSystems 惰性固化，见 Run）
    }
    // 收集权威 SystemDecl（值拷贝输入——校验期与调用方解耦，详设 §3）
    auto* decls = static_cast<SystemDecl*>(core::MemAlloc(sizeof(SystemDecl) * count_, 64,
                                                          core::MemTag::ECS));
    if (decls == nullptr) {
        return core::MakeErr<void>(kErrorOutOfMemory, "校验声明收集缓冲");
    }
    for (u32 i = 0; i < count_; ++i) {
        decls[i] = entries_[i].desc.decl;
    }
    ValidationReport report = ValidateStartup(Span<const SystemDecl>{decls, count_});
    core::MemFree(decls);
    if (!report.IsOk()) { // 0003 启动失败 = App 终止（不静默放行，详设 §5）
                          // （ValidationReport 结论判据 = verdict.IsOk()，经 IsOk() 消费）
        const core::ErrorCode code = report.verdict.error; // 先取码再释放报告
        core::Log(core::LogLevel::Error, "ecs.scheduler", "ECS-8 启动期读写集校验失败（code={:#x}）", code);
        ValidatorFreeReport(report);
        return core::MakeErr<void>(code, "ValidateStartup 失败");
    }
    BuildExecutionOrder(report); // 消费 serialGroups + 组内 order 固化执行序（§2.3）
    ValidatorFreeReport(report); // 结论消费完毕，所有权结束（详设 §3）
    finalized_ = true;
    return core::MakeOk();
}

void Scheduler::BuildExecutionOrder(const ValidationReport& report) {
    // SystemId → 注册索引映射（SystemId 值域 = 注册序 + 1，直接寻址）
    auto* indexOf = static_cast<u32*>(core::MemAlloc(sizeof(u32) * (count_ + 1), 64, core::MemTag::ECS));
    if (indexOf == nullptr) {
        core::Log(core::LogLevel::Error, "ecs.scheduler", "执行序构建 OOM——保持空执行序");
        return;
    }
    for (u32 i = 0; i < count_; ++i) {
        indexOf[entries_[i].id.value] = i;
        entries_[i].serialGroup = 0;
    }
    for (u32 g = 0; g < report.groupCount; ++g) { // 串行组编号（连通分量序）
        for (u32 f = report.groupBegin[g]; f < report.groupBegin[g + 1]; ++f) {
            const SystemId id = report.flat[f];
            if (id.value <= count_) {
                entries_[indexOf[id.value]].serialGroup = g;
            }
        }
    }
    // 阶段桶收集（写冲突系统串行执行 = 同组连续；组间按组号序，v1 串行实现）
    for (u32 stage = 0; stage < 3; ++stage) {
        stageCount_[stage] = 0;
    }
    for (u32 g = 0; g < report.groupCount; ++g) {
        for (u32 f = report.groupBegin[g]; f < report.groupBegin[g + 1]; ++f) {
            const SystemEntry& entry = entries_[indexOf[report.flat[f].value]];
            const u32 stage = static_cast<u32>(entry.desc.stage);
            stageCount_[stage] += 1;
        }
    }
    for (u32 stage = 0; stage < 3; ++stage) { // 执行序缓冲（初始化期一次性）
        stageCap_[stage] = stageCount_[stage] == 0 ? 1 : stageCount_[stage];
        core::MemFree(stageOrder_[stage]);
        stageOrder_[stage] = static_cast<u32*>(core::MemAlloc(sizeof(u32) * stageCap_[stage], 64,
                                                              core::MemTag::ECS));
        stageCount_[stage] = 0; // 复用为写入游标
    }
    for (u32 g = 0; g < report.groupCount; ++g) {
        for (u32 f = report.groupBegin[g]; f < report.groupBegin[g + 1]; ++f) {
            const SystemEntry& entry = entries_[indexOf[report.flat[f].value]];
            stageOrder_[static_cast<u32>(entry.desc.stage)][stageCount_[static_cast<u32>(entry.desc.stage)]++] =
                indexOf[report.flat[f].value];
        }
    }
    core::MemFree(indexOf);
    // 组内 order 排序（稳定插入排序：order 相同保持注册序，详设 §8 边界）
    for (u32 stage = 0; stage < 3; ++stage) {
        u32* order = stageOrder_[stage];
        const u32 n = stageCount_[stage];
        for (u32 i = 1; i < n; ++i) {
            const u32 key = order[i];
            u32 j = i;
            while (j > 0) {
                const SystemEntry& a = entries_[order[j - 1]];
                const SystemEntry& b = entries_[key];
                if (a.serialGroup < b.serialGroup ||
                    (a.serialGroup == b.serialGroup &&
                     (a.desc.order < b.desc.order ||
                      (a.desc.order == b.desc.order && a.registerIndex < b.registerIndex)))) {
                    break;
                }
                order[j] = order[j - 1];
                --j;
            }
            order[j] = key;
        }
    }
}

void Scheduler::Run(World& world, SystemStage stage, const core::FrameTime& frameTime) {
    if (shutdown_) {
        core::Log(core::LogLevel::Warn, "ecs.scheduler", "Shutdown 后 RunSystems 拒绝（空操作 + Warn）");
        return;
    }
    if (count_ == 0) {
        return; // 零系统世界：合法空执行（详设 §8 边界；未固化亦无需校验）
    }
    if (!finalized_) {
        // DEF-1：启动校验消费落位——系统注册经门面发生于 ECS::Init 之后（Init
        // 装配段零系统校验不闩锁），首次执行前同线程原子完成 ValidateStartup →
        // 固化执行序（ECS-R05 强保证维持：未校验系统集绝不执行，无旁路）
        if (auto r = FinalizeValidation(); r.IsErr()) {
            KASSERT(false, "ECS-8 启动校验失败（0003，code={:#x}）——拒绝执行未校验系统集",
                    r.error);
            return; // RELEASE：拒绝执行（0003 = 启动失败 App 终止口径，不静默放行）
        }
    }
    KASSERT(finalized_, "RunSystems 前必须完成 ECS-8 启动校验（ECS-R05 强保证）");
    const u32 stageIndex = static_cast<u32>(stage);
    const u32 n = stageCount_[stageIndex];
    if (n == 0) {
        return; // 零系统阶段（详设 §8 边界）
    }
    // DEBUG 随机执行顺序（暴露读写集竞争，E-ARB-3 演进块；帧序 + 阶段播种）
#ifndef NDEBUG
    u32* const order = stageOrder_[stageIndex];
    u32 seed = static_cast<u32>(frameTime.frameIndex * 2654435761u) ^ (stageIndex << 16) ^ 0x9E3779B9u;
    for (u32 i = n; i-- > 1;) {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5; // xorshift32（无 <random> 依赖）
        const u32 j = seed % (i + 1);
        const u32 tmp = order[i];
        order[i] = order[j];
        order[j] = tmp;
    }
#endif
    const u64 worldToken = reinterpret_cast<u64>(detail::WorldAccess::State(world));
    for (u32 i = 0; i < n; ++i) {
        SystemEntry& entry = entries_[stageOrder_[stageIndex][i]];
        // queryTimeNs 计时埋点（ECS-6 就近写入，ECS-10 只读消费）
        const auto t0 = std::chrono::steady_clock::now();
        QueryView view = queries_->Query(entry.desc.query);
        queries_->NoteQueryTimeNs(static_cast<u64>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0)
                .count()));
        detail::QueryViewAccess::SetObserveDecl(view, &entry.desc.decl); // DEBUG 观测插桩
        const WorldView worldView = detail::WorldViewAccess::Make(worldToken);
        entry.desc.update(worldView, view, frameTime); // [Game]；领域模块 Update
    }
}

void Scheduler::Shutdown() {
    shutdown_ = true; // 拒绝新系统执行（父 §4.4 编排段，ECS-1 编排）
    core::MemFree(entries_);
    entries_ = nullptr;
    count_ = 0;
    capacity_ = 0;
    for (u32 stage = 0; stage < 3; ++stage) {
        core::MemFree(stageOrder_[stage]);
        stageOrder_[stage] = nullptr;
        stageCount_[stage] = 0;
        stageCap_[stage] = 0;
    }
}

} // namespace engine::ecs
