// =============================================================================
// App APP-3 装配器（assembler）· 契约头 game_module_abi.h
//   （IGameModule ABI 面 + static_assert 编译期校验 + 静态注册表登记面）
// 详设路径：docs/app/assembler_detailed_design.md（v1.1，已冻结落卷 2026-11-29，
//           sha256 前 16 位 b0e210e5dbbc795a——本头为该详设 §2「契约头
//           game_module_abi.h」节的唯一全文定义点，AP-ARB-1：静态注册 = 当前默认，
//           无动态库加载器子块）。
// 契约锚点：详设 §2 全部（四方法 ABI 面/静态注册表登记面/编译期校验）；
//           rules/engine_rules.yaml（THR-R01 线程标注 / API-R01/R02/R04 /
//           DEP-R12 公共头零 src 引用）。
// ABI 档位：IGameModule v1-frozen（插件 ABI 面；游戏插件实现方 include）。
// 伪签名具象化注记（逐条登记于交付报告，非契约变更）：
//   - OnUpdate 形参 FrameTime → engine::core::FrameTime（core/runtime.hpp
//     v1-frozen 布局，trivially copyable 值类型）；
//   - RegisterComponents/RegisterSystems 返回 Result<void> → core::Result<void>
//     （错误码复用 Core 通用段 0x0001，详设 §2 P2-8 口径）；
//   - IGameModule 补 noexcept 虚析构（多态基类安全承载；工厂交付实例生命周期 =
//     进程静态期，App 不销毁插件实例——MEM-R01 无 raw delete 口径，见
//     RegisterGameModule 注）；App 侧退出期不做插件实例析构（静态析构序教训面：
//     bus 类静态先于含排空析构面的模块构造，退出期析构逆序 = 构造序）；
//   - RegisterGameModule 形参 fn() -> IGameModule* → using GameModuleFactory =
//     IGameModule* (*)() noexcept（静态注册表登记面，[静态初始化期] 单线程窗口
//     调用，进程级唯一）。
// 线程标注（THR-R01）：IGameModule 全部方法 [Game]；RegisterGameModule =
//     [静态初始化期]（主线程静态初始化窗口）。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "core/runtime.hpp"

#include <span>
#include <string_view>
#include <type_traits>

namespace engine::app {

// ---- 静态注册表容量（进程级唯一；溢出 = DEBUG 断言，详设 §8 插件类用例口径）----
inline constexpr core::u32 kMaxGameModules = 16;

// ---- §2 IGameModule（v1-frozen 插件 ABI 面）------------------------------------
class IGameModule {
public:
    virtual ~IGameModule() noexcept = default;  // 具象化注记（见头注）

    // [Game] 阶段 2 调用（仅声明登记）
    [[nodiscard]] virtual core::Result<void> RegisterComponents() = 0;

    // [Game] 阶段 2 调用（系统化逻辑走 RegisterSystems 受调度器读写集管理；
    // OnUpdate 仅承载非系统杂项，不重复驱动——P2-6）
    [[nodiscard]] virtual core::Result<void> RegisterSystems() = 0;

    // [Game] 每帧（RunSystems 之后）；由 APP-4 经运行态调用
    virtual void OnUpdate(const core::FrameTime& frameTime) = 0;

    // [Game] 关停逆序第一段调用
    virtual void OnShutdown() = 0;
};

// ---- static_assert 面：布局/签名/多态性编译期校验（详设 §2，AP-ARB-1）----------
static_assert(std::is_polymorphic_v<IGameModule>,
              "IGameModule 须多态（插件 ABI 面，虚分派承载）");
static_assert(std::has_virtual_destructor_v<IGameModule>,
              "IGameModule 须虚析构（工厂交付实例安全承载）");
static_assert(std::is_abstract_v<IGameModule>,
              "IGameModule 为接口：四方法纯虚（详设 §2 ABI 面）");

// ---- §2 静态注册表登记面（静态注册 = 当前默认；AP-ARB-1）------------------------
// 工厂返回实例 = 进程静态期承载（典型形态 = 函数内 static 单例地址）；App 不
// delete（MEM-R01 口径，见头注）。重复登记 / 溢出 = DEBUG 断言（开发期缺陷拦截）。
using GameModuleFactory = IGameModule* (*)() noexcept;
void RegisterGameModule(GameModuleFactory factory);  // [静态初始化期]

// ---- internal（非公开契约面；装配器阶段 2 消费）--------------------------------
namespace detail {

// 已登记工厂只读序列（进程级唯一；静态初始化期写定后只读冻结——装配阶段 2 读取）。
[[nodiscard]] std::span<const GameModuleFactory> RegisteredModuleFactories() noexcept;

}  // namespace detail

}  // namespace engine::app
