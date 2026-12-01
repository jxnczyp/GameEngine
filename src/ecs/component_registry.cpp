// =============================================================================
// ECS-3 组件注册表（component_registry）—— 实现
// 详设：docs/ecs/component_registry_detailed_design.md（v1.1 冻结）；split_L1 §3 ECS-3
// 注册序（详设 §4.2）：name 查重 → FNV-1a16 分配 → 碰撞检测（无避让，命中即失败）
//   → 静态校验门槛 → ComponentInfo 落表
// =============================================================================

#include "component_registry.hpp"

#include <cstring>

namespace engine::ecs {

core::Result<ComponentId> ComponentRegistry::Register(const ComponentDesc& desc) {
    const auto r = RegisterImpl(desc, false);
    return core::Result<ComponentId>{r.error, r.value};
}

core::Result<WorldSingletonId> ComponentRegistry::RegisterSingleton(const ComponentDesc& desc) {
    return RegisterImpl(desc, true);
}

core::Result<WorldSingletonId> ComponentRegistry::RegisterImpl(const ComponentDesc& desc,
                                                               bool singleton) {
    DebugCheckOwner("Register");
    if (!open_) {
        KASSERT(false, "组件注册须在 ECS::Init 后、ECS::Shutdown 前的 [Game] 初始化期窗口内");
        return core::MakeErr<WorldSingletonId>(kErrorEcsInvalidState, "注册窗口关闭");
    }
    if (desc.name.empty()) {
        return core::MakeErr<WorldSingletonId>(kErrorEcsInvalidComponentLayout, "空组件名");
    }
    // ---- 静态校验门槛（详设 §2.3，不通过 → 0002；ECS-R02/R06 校验入口）----
    // align ≤ 64 = chunk 64B 对齐承载门槛（ECS-4 复核口径，底座叶互不依赖——常量
    // 自明，不 include chunk_store）；isTag 零大小组件占零列（零 stride 退化口径）；
    // 单例须为值组件（size > 0）。
    const bool layoutOk =
        desc.isTag ? (!singleton && desc.size == 0 && desc.align <= 1)
                   : (desc.size > 0 && desc.size <= 16384 && desc.align >= 1 && desc.align <= 64 &&
                      (desc.align & (desc.align - 1)) == 0);
    if (!layoutOk) {
        return core::MakeErr<WorldSingletonId>(kErrorEcsInvalidComponentLayout, desc.name);
    }
    // 指针成员/虚表门槛：编译期 static_assert 由 RegisterComponent<T> 模板承担
    // （trivially copyable & destructible）；成员级裸指针/引用/智能指针/std::function
    // 禁止（ECS-R02）经钩子遍历契约 + 注册表字段审计扫描面保证（详设 §8 合规行）。
    for (u32 i = 0; i < count_; ++i) { // O(已注册数) 查重（详设 §6）
        if (desc.name == std::string_view(NameAt(i))) {
            KASSERT(false, "重复组件注册（{}）——0001 DuplicateName 快速反馈（ECS-R06 不静默放行）",
                    desc.name);
            return core::MakeErr<WorldSingletonId>(kErrorEcsDuplicateName, desc.name);
        }
    }
    if (count_ >= kMaxRegisteredComponents ||
        nameLen_ + desc.name.size() + 1 > kRegistryNameBufferBytes) {
        return core::MakeErr<WorldSingletonId>(kErrorEcsInvalidComponentLayout, "注册表容量耗尽");
    }
    // ---- ComponentId 分配（详设 §2.2 v1-frozen：FNV-1a 截断；碰撞 = 启动失败，
    // 无探测/避让——注册顺序无关的强稳定语义，父 §7 保证 #1）----
    const ComponentId id = detail::Fnv1a16(desc.name);
    if (occupied_[id]) {
        // 报警不静默：新组件撞哈希属工程错误，重命名即解决（详设 §5）
        return core::MakeErr<WorldSingletonId>(kErrorEcsDuplicateId, desc.name);
    }
    return CommitEntry(desc, singleton, id);
}

core::Result<WorldSingletonId> ComponentRegistry::CommitEntry(const ComponentDesc& desc,
                                                              bool singleton, ComponentId id) noexcept {
    Entry& e = entries_[count_];
    e.nameOffset = nameLen_;
    e.size = desc.size;
    e.align = desc.isTag ? 1 : desc.align;
    e.isTag = desc.isTag;
    e.isSingleton = singleton;
    e.serializable = desc.serializer != nullptr;
    std::memcpy(&nameBuf_[nameLen_], desc.name.data(), desc.name.size());
    nameBuf_[nameLen_ + desc.name.size()] = '\0';
    nameLen_ += static_cast<u32>(desc.name.size()) + 1;

    infos_[count_] = ComponentInfo{e.size, e.align, e.isTag, e.isSingleton, e.serializable};
    hooks_[count_] = desc.serializer;
    ids_[count_] = id;
    occupied_[id] = true;
    ++count_;
    return core::MakeOk<WorldSingletonId>(id);
}

const ComponentInfo* ComponentRegistry::Describe(ComponentId id) const noexcept {
    for (u32 i = 0; i < count_; ++i) {
        if (ids_[i] == id) {
            return &infos_[i]; // 静态稠密数组：指针注册期后恒有效（详设 §3）
        }
    }
    return nullptr;
}

bool ComponentRegistry::IsRegistered(ComponentId id) const noexcept { return occupied_[id]; }

u32 ComponentRegistry::RegisteredCount() const noexcept { return count_; }

const ComponentSerializerHooks* ComponentRegistry::Hooks(ComponentId id) const noexcept {
    for (u32 i = 0; i < count_; ++i) {
        if (ids_[i] == id) {
            return hooks_[i];
        }
    }
    return nullptr;
}

void ComponentRegistry::OpenRegistration() noexcept {
    open_ = true;
    owner_ = std::this_thread::get_id();
}

void ComponentRegistry::FreezeRegistration() noexcept { open_ = false; }

bool ComponentRegistry::RegistrationOpen() const noexcept { return open_; }

void ComponentRegistry::ShutdownDebugCheck() noexcept {
#ifndef NDEBUG
    core::Log(core::LogLevel::Debug, "ecs.registry",
              "注册表保留至进程退出（组件数={}，序列化钩子提供方进程级承诺）", count_);
#else
    (void)this;
#endif
}

void ComponentRegistry::DebugCheckOwner(const char* api) const noexcept {
#ifndef NDEBUG
    if (!open_ || std::this_thread::get_id() != owner_) {
        core::detail::AssertFail(core::LogLevel::Error, "ComponentRegistry", "owner-thread", __FILE__,
                                 __LINE__, "{} 必须在 [Game] 初始化期注册窗口调用", api);
    }
#endif
    (void)api;
}

} // namespace engine::ecs
