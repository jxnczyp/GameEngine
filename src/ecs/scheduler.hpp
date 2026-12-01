// =============================================================================
// ECS-9 系统调度器（scheduler）—— internal 叶头
// 详设路径：docs/ecs/scheduler_detailed_design.md（v1.1 冻结落卷 2026-11-29；
//           W2 口径回填：本叶注册链 SystemDecl = 权威读写集声明源）
// 单一职责：系统注册与执行编排：RegisterSystem（[Game] 初始化期）、RunSystems
//           按 SystemStage 三阶段执行、组内 order 排序、消费 ECS-8 串行化结论、
//           调度开销 ≤10µs/帧（O(系统数)）
// 依赖：ECS-8（校验结论，单向消费 9→8）、ECS-6（QueryView 获取）、契约头
// 线程：RegisterSystem/Finalize [Game] 初始化期；RunSystems [Game]（App 驱动节拍）；
//       Update 回调内组件值按已声明读写集可并行写（M8 授权语义，v1 串行自然成立）
// 特化禁令：禁止绕过 ECS-8 执行未校验系统集（ECS-R05）；禁止修改 QueryDesc/读写集
//       声明（只消费）；禁止自行决定并行化开关（E-ARB-3 未决，接口不变）；
//       禁止 std::thread（THR-R06——本叶零线程创建）
// =============================================================================

#pragma once

#include "ecs/ecs_public_types.h"

#include "rwset_validator.hpp" // ValidationReport / ValidateStartup（ECS-9→ECS-8 单向消费）

#include "core/base_types.hpp"
#include "core/containers.hpp"
#include "core/runtime.hpp" // FrameTime

namespace engine::ecs {

class World;
class QueryRegistry;

// 权威声明副本自有存储（W2 口径：注册链持有 SystemDecl 权威副本——span 内容
// 深拷贝入注册链，调用方缓冲注册期后即失效安全）
inline constexpr u32 kMaxSystemDeclIds = 64;
inline constexpr u32 kMaxSingletonDeclIds = 16;

struct SystemEntry {
    SystemDesc desc;  // decl 内 span 重定向至下方自有存储（权威声明源宿主）
    SystemId id;
    u32 serialGroup = 0;
    u32 registerIndex = 0;
    u32 readCount = 0;
    u32 writeCount = 0;
    u32 singletonReadCount = 0;
    u32 singletonWriteCount = 0;
    ComponentId read[kMaxSystemDeclIds];
    ComponentId write[kMaxSystemDeclIds];
    WorldSingletonId singletonRead[kMaxSingletonDeclIds];
    WorldSingletonId singletonWrite[kMaxSingletonDeclIds];
};

class Scheduler {
public:
    core::Result<void> Init(QueryRegistry& queries);
    void Shutdown(); // 拒绝新系统执行置位 + 注册表清空（父 §4.4 编排段）

    // [Game] 初始化期；重名 → Result 失败（F9-4 未落定，取 ECS 段 DuplicateName 口径）
    [[nodiscard]] core::Result<SystemId> Register(const SystemDesc& desc);

    // [Game] ECS::Init 装配段：收集权威声明 → ECS-8 ValidateStartup → 固化执行序
    // （消费形态：初始化期固化执行序，F9-2 当前默认口径）；失败 = 启动失败（0003）
    [[nodiscard]] core::Result<void> FinalizeValidation();

    // [Game] 每帧由 App 驱动；阶段内按固化执行序（serialGroup → order → 注册序）
    // 逐系统：QueryView（ECS-6）→ Update；DEBUG 随机顺序暴露竞争（E-ARB-3 演进块）
    void Run(World& world, SystemStage stage, const core::FrameTime& frameTime);

    [[nodiscard]] u32 Count() const noexcept { return count_; }
    [[nodiscard]] const SystemEntry* Entries() const noexcept { return entries_; }

    Scheduler() noexcept = default;
    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

private:
    [[nodiscard]] core::Result<void> GrowIfNeeded();
    void BuildExecutionOrder(const ValidationReport& report);

    QueryRegistry* queries_ = nullptr;
    SystemEntry* entries_ = nullptr; // MemAlloc Tag=ECS（capacity 增长期扩容）
    u32 count_ = 0;
    u32 capacity_ = 0;
    u32* stageOrder_[3] = {nullptr, nullptr, nullptr}; // 执行序（系统索引，值语义）
    u32 stageCount_[3] = {0, 0, 0};
    u32 stageCap_[3] = {0, 0, 0};
    bool finalized_ = false;
    bool shutdown_ = false;
};

} // namespace engine::ecs
