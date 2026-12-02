// =============================================================================
// Asset/asset（公共契约聚合头）：最小冻结契约面（scene-B 簇编译承载所需）
// 详设路径：docs/asset/asset_module_detailed_design.md §2.1/§2.2/§2.5（v1-frozen，
//           逐字承接；§2.5 SubmitRefDeltas 签名 = W-A1 决议 A，2026-11-29）
// 共享起点注记：本头为 Asset 模块公共门面的最小共享起点（scene-B 簇编译解锁先行
//           落位，防结构死锁），非完整门面——Load<T> 声明/注册面/生命周期面等
//           增量扩展随 asset-E facade 叶在此头上 v1-evolving 演进；后续变更须
//           主会话批准（codec.hpp 接口冻结纪律先例）。
// 上游依赖：Core（base_types：u64/u8 整型别名、Handle<T>）；本模块 asset_handle.h
//           （AssetHandle<T> 别名唯一声明点，本头经 include 承载聚合）。
// 线程标注：THR-R01 逐 API 标注（GetLoadState [Any]；SubmitRefDeltas [Game]）。
// 形态：零逻辑体（声明 + inline constexpr 常量除外）；禁实现任何 .cpp。
// =============================================================================
#pragma once

#include "asset/asset_handle.h"
#include "asset/decoders.hpp"

#include <cstdint>
#include <span>

namespace engine::asset {

// ---- §2.1 Guid（v1-frozen）---------------------------------------------------
// 16B 资源身份：导入期由内容哈希生成，.guid 元文件固化（导入器侧职责，运行期只读）。
struct Guid {
    core::u64 hi = 0;
    core::u64 lo = 0;

    // 空身份常量 {0, 0}。类内 constexpr 变量在自身类型未完整处非法，静态成员函数
    // 形式同 core::Handle::Null() 先例（2026-11-30 主会话编译验证口径）。
    static constexpr Guid Null() noexcept { return Guid{0, 0}; }
};

// ---- §2.1 AssetHandle<T>（v1-frozen）----------------------------------------
// 别名唯一声明点 = asset/asset_handle.h（AssetHandle<T> = core::Handle<T> 弱票据，
// Owner = Asset 注册表；用法契约注释见该头，本头不重复声明防两处真值）。

// ---- §2.2 LoadState（v1-frozen，05 §2.1 状态机）------------------------------
enum class LoadState : core::u8 {
    Unloaded = 0,
    Loading,
    Ready,
    Failed,
    Evicting,
};

// ---- §2.2 LoadFlags（v1-frozen，ASSET-R03）-----------------------------------
// 【主会话直修 2026-12-02，#M13 续二消歧仲裁】本头首版扩面曾以 enum class 重复
// 定义 LoadFlags——与 decoders.hpp:34 struct LoadFlags（AS-6 v1-frozen 2026-11-29，
// 其头注自证"语义联动详设 §2.2"= 详设 §2.2 LoadFlags 的模块内唯一定义点，位面
// v1-evolving 只增）同命名空间 tag 冲突（facade.cpp 首个双头 TU 实证）→ 撤回
// 本头重复定义，改经 include 承接：Load<T> 的 flags 形态 = struct LoadFlags{bits}
// （位面承载，None = 零值构造 LoadFlags{}；Pinned/Warmup/PriorityHigh 等位随
// asset-E 演进登记）。enum 形态偏离归档为详设字面 vs AS-6 承载形态的既有裁决。

// ---- §2.2 Load<T>（v1-frozen）------------------------------------------------
// 【主会话扩面誊录 2026-12-02，#M13 续一方案 (b)】按详设 §2.2 逐字签名：
// [Game] 立即返回，O(依赖图登记)；重复加载 = 返回同一句柄（引用计数+1）。
// 句柄可长期缓存；解引用经注册表代际校验；热重载不改变句柄（ASSET-R05）。
// 实现面（asset-B load_pipeline 等）随 Asset 模块波次落位——链接缺位为预期
// （scene-C 整编替身 TU 承接闭合，随 asset-D/E 落位消除，缺符号清单收档）。
template <typename T>
[[nodiscard]] AssetHandle<T> Load(Guid guid, LoadFlags flags);

// ---- §2.2 GetLoadState（v1-frozen）-------------------------------------------
// [Any] O(1)：注册表代际校验原子读面；未 Ready 即返语义由调用方轮询重试驱动
// （scene-B 时序口径，不阻塞等待）；热重载不改变句柄、只换内容版本（ASSET-R05）。
// T = 场景侧资源类型标记（如 scene::LevelResource/LevelIR——AssetHandle<T> 弱票据）。
template <typename T>
[[nodiscard]] LoadState GetLoadState(AssetHandle<T> handle) noexcept;

// ---- §2.5 批量引用结算（v1-frozen【W-A1 决议 A，2026-11-29】；ECS/Scene 协作契约）
// RefDelta：单资源引用计数增量项。delta 可为负——计数允许瞬时负值（下帧结算后
// 归正），仅 Ready 资源参与 LRU（§2.5 结算语义）。
struct RefDelta {
    Guid guid;
    std::int32_t delta = 0; // 详设计法 i32（core 无 i32 别名，std::int32_t 承载）
};

// [Game] 批量提交引用计数增量：同步点 S1/S2 前由 ECS（组件销毁）与 Scene（Level
// 卸载）批量提交——避免高频原子操作。结算语义：同帧同资源多 delta 合并。
// void 契约无失败态（P1-6 引用守恒，守恒校验兜底；失败路径不静默由调用方侧
// OOM 具名通道承接——scene-B SubmitRefBatch 先例）。
void SubmitRefDeltas(std::span<RefDelta> deltas) noexcept;

} // namespace engine::asset
