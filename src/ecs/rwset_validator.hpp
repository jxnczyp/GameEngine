// =============================================================================
// ECS-8 读写集校验器（rwset_validator）—— internal 叶头
// 详设路径：docs/ecs/rwset_validator_detailed_design.md（v1.2 冻结落卷 2026-11-29；
//           v1.2 修订批：启动期校验范围收窄至声明层——宪法 ECS-R05 v1.6 联动）
// 单一职责（ECS-R05 校验本体）：启动期声明层校验（引用组件 ID 已注册性 / 单例
//           纳入 / 闭包相交 → 串行组划分）、DEBUG 运行期读写一致性观测面、
//           M8 升级落点（ValidateParallelWrite，v1 不调用）
// 边界（拆分重点面，split_L1 §4）：纯「声明→结论」函数式校验层——不持有执行
//       状态、不持系统函数指针、不感知调度时序；ECS-9 单向消费结论（9→8 单向）
// 依赖：ECS-3（组件 ID 已注册性查询）；Core
// 线程：全部 [Game] 初始化期（运行期仅 DEBUG 观测面）；本叶无 [Any] 帧内面
// 特化禁令：禁止静默放行声明层违规（0003 强保证）；禁止持系统函数指针/执行
//       状态；禁止校验策略从 [AUTO] 降级为注释性检查（engine_rules.yaml ECS-R05）
// =============================================================================

#pragma once

#include "ecs/ecs_public_types.h"

#include "core/base_types.hpp"

namespace engine::ecs {

struct ConflictPair {
    SystemId a;
    SystemId b;
};

// ---- ValidationReport（结论值对象；ECS-9 消费后所有权结束——缓冲经
// ValidatorFreeReport 归还，报告缓冲 MemAlloc Tag=ECS）-------------------------
struct ValidationReport {
    core::Result<void> verdict; // 失败 = 0x0004_0003 WriterSetIncomplete（启动失败，不静默放行）
    u32 groupCount = 0;
    SystemId* flat = nullptr;  // 串行组成员扁平数组（组内 SystemId 连续）
    u32* groupBegin = nullptr; // 组边界索引（长度 groupCount + 1，半开区间）
    u32 flatCount = 0;
    ConflictPair* pairs = nullptr; // DEBUG 诊断（相交原因）
    u32 pairCount = 0;

    [[nodiscard]] bool IsOk() const noexcept { return verdict.IsOk(); }
};

// [Game] 初始化期；纯「声明→结论」——无副作用、无执行状态（详设 §2.1）
[[nodiscard]] ValidationReport ValidateStartup(Span<const SystemDecl> decls);
// [Game] 初始化期；单例访问必须纳入声明（父 §2.5 C6 裁决方向）
[[nodiscard]] core::Result<void> CheckSingletonCoverage(const SystemDecl& decl);
void ValidatorFreeReport(ValidationReport& report) noexcept;

// DEBUG 运行期观测面（ECS-9 随机顺序插桩点就地传入权威声明——本叶不持有、不
// 缓存任何声明副本，W2 口径）：访问未声明组件 → 可观测 + 断言（详设 §2.2）。
// RELEASE 编译期空操作（观测不产生帧内成本）。
#ifndef NDEBUG
void ObserveRwsetAccess(const SystemDecl& decl, ComponentId component, bool isWrite);
#else
inline void ObserveRwsetAccess(const SystemDecl&, ComponentId, bool) noexcept {}
#endif

// M8 升级落点（实施期义务②；E-ARB-5 方案 A）——签名预留 v1-evolving，v1 不调用；
// 升级仅扩展本校验器内部，不改 ECS-9 执行路径（9→8 单向消费接口不变）。
[[nodiscard]] ValidationReport ValidateParallelWrite(Span<const SystemDecl> decls);

} // namespace engine::ecs
