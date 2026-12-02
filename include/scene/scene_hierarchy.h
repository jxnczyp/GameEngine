// =============================================================================
// Scene S-1 层级组织（hierarchy）· 契约头（scene_hierarchy.h）
// 详设路径：docs/scene/hierarchy_detailed_design.md（v1，已冻结落卷 2026-11-29）
//           —— 本头为权威契约的物理落点，逐条实现，不裁剪不改写
// 契约锚点：父详设 docs/scene_module_detailed_design.md §2.1（Payload 布局数值
//           唯一依据）/§3（数据模型：Hierarchy 邻接链 + RootSet 伪实体单例）；
//           docs/scene/split_L1.md §3 S-1 行（Payload 冻结布局唯一定义点）、
//           §4 依赖子图（模块内零依赖，业务轴最底层）、§5 特化禁令
// 冻结面：TransformPayload/HierarchyPayload POD 布局 v1-frozen【唯一定义点=本头，
//         禁止跨叶复述/重复定义（split_L1 §8.2 硬约束）】；组织 API 签名 v1-frozen。
//         布局变更 = ARB-D06 级破坏性变更。
// 错误码：SetParent 环 → InvalidParam（Core 通用段 0x0001_0002 镜像常量——先例
//         binser.hpp kErrorCoreInvalidParam / rahi_abi.h kErrorRhiInvalidParam；
//         Scene 段编号唯一定义点 = scene_errors.h，本叶零私增、零 Scene 段占用）。
// MemTag：本叶全路径零堆分配（depth 级联/级联遍历均为固定栈 + 纯指针改写，MEM-R05），
//         无自有常驻容器；Tag=Scene 口径唯一归属 S-4 transition（S-ARB-5，本叶无关）。
// 依赖：ECS（World/CommandBuffer/组件注册）、Math（Vec3/Quat/Mat4 POD 块拷贝
//       MEM-R08）、Core（Result/Span）；
//       禁止 Asset/Profiler/Renderer/RAHI/Physics/App 一切符号（详设 §1.2/§1.3）。
// 线程标注：SetParent/RegisterHierarchyComponents [Game]（结构变更经 CommandBuffer，
//           ECS-R04）；GetWorldTransform [Any 只读]；GetRootEntities [Any]。
// =============================================================================

#pragma once

#include "core/base_types.hpp"
#include "ecs/ecs.hpp"
#include "math/mat.hpp"
#include "math/quat.hpp"
#include "math/vec.hpp"

namespace engine::scene {

// ---- 错误码（Core 通用段镜像，非 Scene 段编号——本叶零私增）--------------------
// SetParent 参数越界（自环/父链闭环/悬垂句柄）→ InvalidParam（详设 §2：不占用
// Scene 段编号；权威值序 = Core 通用段 0x0001'0002）。
inline constexpr core::ErrorCode kErrorSceneInvalidParam = 0x0001'0002;

// =============================================================================
// §2.1 Payload 布局（v1-frozen 唯一定义点；布局数值以父详设 §2.1 为准）
// =============================================================================

// TransformPayload：POD；布局 = 12B Vec3 + 4B pad + 16B Quat + 12B Vec3 =
// 44B→pad 48B；align 16（Quat 对齐，Math §2.1）；Math 类型块拷贝（MEM-R08）。
// 字段名冻结 position/rotation/scale（序列化呈现归 S-5a/S-5b，详设 §7）。
struct TransformPayload {
    math::Vec3 position;
    math::Quat rotation;
    math::Vec3 scale;
};
static_assert(sizeof(TransformPayload) == 48 && alignof(TransformPayload) == 16,
              "TransformPayload layout is v1-frozen: 48B/16（父详设 §2.1）");

// HierarchyPayload：邻接链结构；3×Entity(8B/align4) + 4B depth = 28B，align 4。
// 层级以 ECS 组件存储（Scene 注册 Hierarchy 组件），非独立场景图——查询/遍历经 ECS。
// 【冻结面偏差登记（S1-DEF-1，实现期修正）】父详设 §2.1/§3 注记 "28B→pad 32B"
// 为推导笔误：ecs::Entity = {u32 index, u32 gen} align 4（ECS 公共类型 v1-frozen
// static_assert 在案），28B 已是 4 的倍数——无尾随填充，sizeof=28。字段偏移
// 0/8/16/24 与字段序不变，块拷贝（MEM-R08）与序列化 8B 对齐写出口径均不受影响。
struct HierarchyPayload {
    ecs::Entity parent;     // Null = 根（或未挂接）
    ecs::Entity next;       // 同父兄弟链（尾 = Null）
    ecs::Entity firstChild; // 首子（叶 = Null）
    core::u32 depth;        // 根 = 0
};
static_assert(sizeof(HierarchyPayload) == 28 && alignof(HierarchyPayload) == 4,
              "HierarchyPayload layout is v1-frozen: 28B/4（S1-DEF-1 修正注记见上）");
static_assert(offsetof(HierarchyPayload, parent) == 0 && offsetof(HierarchyPayload, next) == 8 &&
                  offsetof(HierarchyPayload, firstChild) == 16 && offsetof(HierarchyPayload, depth) == 24,
              "HierarchyPayload 字段偏移冻结（块拷贝 MEM-R08 锚点）");

// ---- RootSet 根集单例（S-1-ARB-2 载体；数据模型详设 §3）------------------------
// 根集 = RootSet 挂 ECS 伪实体的单例组件（RegisterSingleton = ECS 伪实体挂载口径，
// 零新增 ECS 能力依赖——S-1-ARB-2 倾向 A 的等价落位，见交付报告登记）。
// 容量 v1 叶内自决（布局非冻结面）：1024 根 × 8B + 4B 计数 = 8196B ≤ ECS 单例
// 16384B 注册门槛；容量耗尽 = 显式失败（OOM 语义），不静默截断。
inline constexpr core::u32 kRootSetCapacity = 1024;

struct RootSetPayload {
    ecs::Entity roots[kRootSetCapacity];
    core::u32 count = 0;
};
static_assert(sizeof(RootSetPayload) <= 16384, "RootSet 单例须过 ECS 注册布局门槛");

// ---- ComponentTraits：组件类型 → 注册名编译期映射 ------------------------------
// 名须与注册名逐字一致（ECS-3）；特化落全局作用域（先例 = tests/ecs/test_ecs.cpp、
// tools/ecs_compile_check_tu.cpp——显式特化须在模板所属命名空间的 enclosing
// namespace 声明，跨模块类型轨唯一，见文件尾全局段）。

// =============================================================================
// §2 对外公开 API 契约（签名 v1-frozen）
// =============================================================================

// [Game]（经 CommandBuffer，ECS-R04）。
// 环检测 O(深度)——父链闭环 → kErrorSceneInvalidParam，不修改任何状态；
// parent = Entity::Null() = 脱离父（重挂根）；失败路径保证零状态变更
// （全部命令入队前完成校验与容量预检）。
[[nodiscard]] core::ErrorCode SetParent(ecs::Entity child, ecs::Entity parent,
                                        ecs::CommandBuffer& commands) noexcept;

// [Any 只读] O(depth) 链上累积；≤O(16) 典型，<100ns。
// 叶内实现定案（S-ARB-3 悬起期间口径 = O(depth) 实算，无缓存）：
// 支持深度上限 = 64（压测口径，固定栈零堆分配）；超限截断 + DEBUG 告警计数。
// 悬垂父引用：跳过 + DEBUG 告警计数（当帧有效值语义，不崩溃——代际句柄保证）。
[[nodiscard]] math::Mat4 GetWorldTransform(ecs::Entity entity) noexcept;

// [Any] 根集快照。有效期 = 当帧（不跨帧缓存——调用方 arena 语义纪律不变；
// 物理落点登记见交付报告：全局 Game 线程 FrameArena 无公共访问面，快照直返
// RootSet 单例组件存储，指针有效期 = 至下次结构变更 flush，帧内稳定）。
// 根集可能瞬时含外部销毁产生的死句柄（悬垂自愈清理前）——消费方按 ECS 代际
// 语义 IsAlive 过滤即安全；结构自愈（RepairDanglingHierarchy）负责收敛。
[[nodiscard]] ecs::Span<const ecs::Entity> GetRootEntities() noexcept;

// [Game] 初始化期（S-6 Init 编排桥接调用；组件注册窗口内）。
// 组件类型 + serializer 钩子提供侧：钩子登记入 ECS 注册表（本叶不设独立注册表，
// 详设 §4.1 口径）；同时登记层级遍历查询（悬垂自愈扫描入口）。
// Transform/Hierarchy 钩子字段名冻结（§7）；RootSet 为派生结构，不参与序列化。
[[nodiscard]] core::Result<void> RegisterHierarchyComponents();

} // namespace engine::scene

// =============================================================================
// ComponentTraits 特化（全局作用域——显式特化须在 ::engine::ecs 的 enclosing
// namespace 声明；宏展开为 ::engine::ecs::ComponentTraits 全限定特化，类型轨唯一）
// =============================================================================
ECS_COMPONENT_TRAITS(engine::scene::TransformPayload, "Scene.Transform")
ECS_COMPONENT_TRAITS(engine::scene::HierarchyPayload, "Scene.Hierarchy")
ECS_COMPONENT_TRAITS(engine::scene::RootSetPayload, "Scene.RootSet")
