// =============================================================================
// ECS-3 组件注册表（component_registry）—— internal 叶头
// 详设路径：docs/ecs/component_registry_detailed_design.md（v1.1 冻结落卷 2026-11-29）
// 单一职责：ComponentId 分配（FNV-1a 截断 u16，碰撞 = 启动失败 0004，无探测/避让）、
//           ComponentDesc 校验、注册期静态校验入口（ECS-R02/R06）、序列化钩子类型
//           消费、单例组件注册（语义唯一归属本叶）
// 冻结面：ComponentId 注册制/分配算法/静态校验门槛/错误码 = v1-frozen（本叶唯一归属）
// 线程：注册仅 [Game] 初始化期（进程级一次性）；Describe/IsRegistered 只读 [Any]
// 禁令（split_L1 §5 特化）：禁止哈希碰撞静默避让/探测；禁止公共头 include Scene；
//           禁止注册表局部静态重复注册放行（ECS-R06——重复注册 = 0001 失败）；
//           禁止叶内复述契约头类型定义（WorldSingletonId 口径，违规 4 修正）
// 生命周期：进程级（父 §4.4 Shutdown 后保留至进程退出；F1-3 候选 A = 模块级
//           static 口径——静态存储零 Tag 记账，天然满足「保留」语义）
// =============================================================================

#pragma once

#include "ecs/ecs_public_types.h"

#include "core/base_types.hpp"

#include <string_view>
#include <thread>

namespace engine::ecs {

// 注册容量上限（internal 候选口径）：F3-3 未落定（ComponentId u16 空间与 ECS-5
// typeMask 256 位宽联动，合并 guardian 权衡工单）；超限注册 = 0002 非法布局失败面。
inline constexpr u32 kMaxRegisteredComponents = 2048;
inline constexpr u32 kRegistryNameBufferBytes = 64 * 1024;
// 单例伪实体表槽位数 = u16 id 全空间（FNV-1a16 哈希分布，id 不连续；槽位即查表）
inline constexpr u32 kSingletonEntitySlots = 65536;

class ComponentRegistry {
public:
    // 进程级唯一实例（F1-3 候选 A 口径；Shutdown 后保留至进程退出，父 §4.4）。
    // ECS-R06：重复注册经 name 查重 0001 失败——本静态为实例载体，非注册放行点。
    [[nodiscard]] static ComponentRegistry& Get() noexcept {
        static ComponentRegistry instance; // C++11 线程安全初始化；构造平凡
        return instance;
    }

    // [Game] 注册窗口（ECS::Init 开启 → ECS::Shutdown 冻结只读）。
    [[nodiscard]] core::Result<ComponentId> Register(const ComponentDesc& desc);
    // [Game] 单例组件注册（语义归属本叶；伪实体挂载变更归 ECS-7，详设 §2.5）。
    [[nodiscard]] core::Result<WorldSingletonId> RegisterSingleton(const ComponentDesc& desc);

    // [Any] 只读查询（Describe 返回指针指向本注册表静态稠密数组——注册后条目
    // 永不迁移，指针注册期后恒有效，详设 §3 唯一指针稳定性承诺）。
    [[nodiscard]] const ComponentInfo* Describe(ComponentId id) const noexcept;
    [[nodiscard]] bool IsRegistered(ComponentId id) const noexcept; // 供 ECS-8 已注册性校验
    [[nodiscard]] u32 RegisteredCount() const noexcept;
    [[nodiscard]] const ComponentSerializerHooks* Hooks(ComponentId id) const noexcept;

    void OpenRegistration() noexcept;   // ECS::Init 装配
    void FreezeRegistration() noexcept; // ECS::Shutdown 后冻结只读（F1-3 候选 B 口径）
    [[nodiscard]] bool RegistrationOpen() const noexcept;

    void ShutdownDebugCheck() noexcept; // DEBUG 钩子提供方存活校验口径（详设 §4.4）

    // ---- internal 协作面（注册公共路径，本叶内聚使用）----
    void DebugCheckOwner(const char* api) const noexcept;
    [[nodiscard]] core::Result<WorldSingletonId> CommitEntry(const ComponentDesc& desc, bool singleton,
                                                             ComponentId id) noexcept;

    ComponentRegistry(const ComponentRegistry&) = delete;
    ComponentRegistry& operator=(const ComponentRegistry&) = delete;

private:
    ComponentRegistry() = default;

    // 注册公共路径（Register/RegisterSingleton 同注册制，isSingleton 标志区分——
    // 详设 §2.5 单例注册制语义唯一归属本叶）。
    [[nodiscard]] core::Result<WorldSingletonId> RegisterImpl(const ComponentDesc& desc,
                                                              bool singleton);

    struct Entry {
        u32 nameOffset = 0;
        u16 size = 0;
        u16 align = 0;
        bool isTag = false;
        bool isSingleton = false;
        bool serializable = false;
    };

    [[nodiscard]] const char* NameAt(u32 slot) const noexcept { return &nameBuf_[entries_[slot].nameOffset]; }

    Entry entries_[kMaxRegisteredComponents] = {};
    ComponentInfo infos_[kMaxRegisteredComponents] = {}; // 公共 Describe 面（稳定指针）
    const ComponentSerializerHooks* hooks_[kMaxRegisteredComponents] = {};
    ComponentId ids_[kMaxRegisteredComponents] = {};     // 槽位 → 分配的 ComponentId
    u32 count_ = 0;
    bool occupied_[65536] = {}; // FNV-1a16 全空间碰撞检测位图（64KB 静态）
    char nameBuf_[kRegistryNameBufferBytes] = {};
    u32 nameLen_ = 0;
    bool open_ = false;
    std::thread::id owner_{};
};

} // namespace engine::ecs
